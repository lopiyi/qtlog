#include "qtlog/LogHub.h"

#include <memory>
#include <vector>

#include <QCoreApplication>
#include <QDate>
#include <QDebug>
#include <QDir>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>

#include <cstdlib>
#include <exception>
#include <atomic>

#include <spdlog/async.h>
#include <spdlog/spdlog.h>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#endif

#include "ConsoleSink.h"
#include "LogLevelMap.h"
#include "PathUtil.h"
#include "QtLogSink.h"
#include "RollingFileSink.h"
#include "qtlog/LogWindow.h"

namespace qtlog {

namespace {

const QString kAllWindowId = QStringLiteral("ALL");

QString sanitizeForFileName(const QString &id)
{
    QString name = id;
    static const QRegularExpression invalid(QStringLiteral(R"([\\/:*?"<>|\s])"));
    name.replace(invalid, QLatin1String("_"));
    if (name.isEmpty()) {
        name = QStringLiteral("window");
    }
    return name;
}

QString resolvedDirectory(const LogConfig &config)
{
    const QString base = config.directory.isEmpty()
                             ? QCoreApplication::applicationDirPath() + QStringLiteral("/logs")
                             : config.directory;
    return QDir(base).absolutePath();
}

/// 由 LogConfig 生成文件 sink 的选项（追加 / 日期名 / 大小与行数滚动 / 历史个数）
detail::RollingFileSink::Options fileOptionsFor(const LogConfig &config,
                                                const QString &directory,
                                                const QString &baseName)
{
    detail::RollingFileSink::Options options;
    options.directory = directory;
    options.baseName = baseName;
    options.truncate = config.truncateOnStart;
    options.dateInName = config.dateInFileName;
    options.maxBytes = config.maxFileSize;
    options.maxLines = config.maxFileLines;
    options.maxHistory = config.maxHistoryFiles;
    return options;
}

namespace {

#ifdef _WIN32
LONG WINAPI qtlogUnhandledExceptionFilter(EXCEPTION_POINTERS *exceptionInfo)
{
    Q_UNUSED(exceptionInfo);
    LogHub::instance().flushOnCrash(QStringLiteral("unhandled exception (访问冲突/异常)"));
    // 交回系统：保持原生行为（WER 仍可生成 dump），不吞掉异常
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

void qtlogTerminateHandler()
{
    LogHub::instance().flushOnCrash(QStringLiteral("std::terminate (未捕获的 C++ 异常)"));
    std::abort();
}

} // namespace

/// 按配置创建同步或异步 logger
std::shared_ptr<spdlog::logger> createLoggerInstance(const std::string &name,
                                                     const std::vector<spdlog::sink_ptr> &sinks,
                                                     const LogConfig &config)
{
    if (config.asyncLogging) {
        return std::make_shared<spdlog::async_logger>(name, sinks.begin(), sinks.end(),
                                                      spdlog::thread_pool(),
                                                      spdlog::async_overflow_policy::block);
    }
    return std::make_shared<spdlog::logger>(name, sinks.begin(), sinks.end());
}

void applyLevelAndFlush(const std::shared_ptr<spdlog::logger> &logger,
                        const LogConfig &config,
                        LogLevel level)
{
    logger->set_level(detail::toSpdlog(level));
    // 落盘策略：每条日志都 flush（默认）；关掉时交给周期 flush / 退出时 flush
    logger->flush_on(config.flushEachMessage ? spdlog::level::trace : spdlog::level::off);
}

} // namespace

/// 一个窗口对应的全部 spdlog 对象
struct LogHub::WindowEntry {
    QString id;
    QString fileName;
    std::shared_ptr<detail::RollingFileSink> fileSink;
    std::shared_ptr<QtLogSink> viewSink;
    std::shared_ptr<spdlog::logger> broadcast; ///< 广播：本窗口 + 总窗口 + 两个文件 (+控制台)
    std::shared_ptr<spdlog::logger> local;     ///< 专属：本窗口 + 本窗口文件
    QPointer<LogWindow> view;                  ///< 绑定的日志视图（可空）
    QMetaObject::Connection viewConnection;
};

struct LogHub::Impl {
    LogConfig config;
    QString directory;
    bool initialized = false;
    LogLevel level = LogLevel::Trace;
    bool consoleEnabled = false;
    QMutex mutex;

    QHash<QString, std::shared_ptr<WindowEntry>> windows;

    std::shared_ptr<spdlog::logger> allLogger;
    std::shared_ptr<detail::RollingFileSink> allFileSink;
    std::shared_ptr<QtLogSink> allViewSink;
    std::shared_ptr<detail::ConsoleSink> consoleSink;
    QPointer<LogWindow> allView;
    QMetaObject::Connection allViewConnection;
    QTimer *flushTimer = nullptr;
    bool crashHandlerInstalled = false;
};

// ---------------------------------------------------------------- 生命周期

LogHub &LogHub::instance()
{
    // 故意做成“永不析构”的堆对象：
    // C++ 静态析构顺序无法保证 —— spdlog 的 logger 注册表、Qt 的全局对象都可能先于本对象销毁，
    // 那时再在析构里 flush/drop logger/emit 信号就会访问已销毁的全局状态而崩溃。
    // 日志是每条都实时落盘的，文件句柄交给操作系统回收，因此不析构没有任何副作用。
    static LogHub *hub = new LogHub();
    return *hub;
}

LogHub::LogHub(QObject *parent)
    : QObject(parent)
    , impl_(std::make_unique<Impl>())
{
}

LogHub::~LogHub()
{
    // 通常不会被调用（见 instance()）；万一被 delete，也只在已初始化时清理
    shutdown();
}

void LogHub::configure(const LogConfig &config)
{
    QMutexLocker lock(&impl_->mutex);
    if (impl_->initialized) {
        qWarning("qtlog: configure() 必须在 initialize() 之前调用，本次调用被忽略。");
        return;
    }
    impl_->config = config;
    impl_->level = config.level;
    impl_->consoleEnabled = config.consoleEnabled;
}

const LogConfig &LogHub::config() const
{
    return impl_->config;
}

bool LogHub::isInitialized() const
{
    QMutexLocker lock(&impl_->mutex);
    return impl_->initialized;
}

bool LogHub::initialize()
{
    QMutexLocker lock(&impl_->mutex);
    return initializeLocked();
}

bool LogHub::initializeLocked()
{
    if (impl_->initialized) {
        return true;
    }

    // 跨线程投递 LogMessage 需要注册元类型
    qRegisterMetaType<qtlog::LogMessage>("qtlog::LogMessage");

    impl_->directory = resolvedDirectory(impl_->config);
    if (!QDir().mkpath(impl_->directory)) {
        qWarning().noquote() << "qtlog: 无法创建日志目录" << impl_->directory;
    }

    // 异步模式：先建线程池，再创建 logger
    if (impl_->config.asyncLogging) {
        spdlog::init_thread_pool(static_cast<size_t>(qMax(1, impl_->config.asyncQueueSize)),
                                 static_cast<size_t>(qMax(1, impl_->config.asyncThreadCount)));
    }

    try {
        impl_->allFileSink = std::make_shared<detail::RollingFileSink>(
            fileOptionsFor(impl_->config, impl_->directory, kAllWindowId), impl_->config.filePattern);
    } catch (const spdlog::spdlog_ex &ex) {
        qWarning().noquote() << "qtlog: 打开总日志文件失败：" << QString::fromUtf8(ex.what());
        return false;
    }
    impl_->allFileSink->set_level(detail::toSpdlog(impl_->config.fileLevel));

    impl_->allViewSink = std::make_shared<QtLogSink>(kAllWindowId);
    impl_->allViewSink->set_level(detail::toSpdlog(impl_->config.viewLevel));
    impl_->consoleSink = std::make_shared<detail::ConsoleSink>(impl_->config.colorizeConsole);
    impl_->consoleSink->set_pattern(impl_->config.consolePattern.toStdString());
    impl_->consoleSink->set_level(detail::toSpdlog(impl_->config.consoleLevel));
    impl_->consoleSink->setEnabled(impl_->config.consoleEnabled);
    if (impl_->config.consoleEnabled) {
        detail::ConsoleSink::attachConsole();
    }

    std::vector<spdlog::sink_ptr> sinks{impl_->allFileSink, impl_->allViewSink, impl_->consoleSink};
    impl_->allLogger = createLoggerInstance(kAllWindowId.toStdString(), sinks, impl_->config);
    applyLevelAndFlush(impl_->allLogger, impl_->config, impl_->level);
    spdlog::register_logger(impl_->allLogger);

    // 周期性 flush（可选，配合异步模式尤其有用）
    if (impl_->config.flushIntervalSeconds > 0) {
        if (!impl_->flushTimer) {
            impl_->flushTimer = new QTimer(this);
            QObject::connect(impl_->flushTimer, &QTimer::timeout, this, &LogHub::flushAll);
        }
        impl_->flushTimer->start(impl_->config.flushIntervalSeconds * 1000);
    }

    impl_->initialized = true;
    return true;
}

void LogHub::shutdown()
{
    QStringList destroyedWindows;
    {
        QMutexLocker lock(&impl_->mutex);
        if (!impl_->initialized) {
            return;
        }

        destroyedWindows = impl_->windows.keys();
        for (const QString &id : destroyedWindows) {
            destroyWindowLoggerLocked(id);
        }

        if (impl_->allViewConnection) {
            QObject::disconnect(impl_->allViewConnection);
        }
        impl_->allViewConnection = {};
        impl_->allView = nullptr;
        if (impl_->flushTimer) {
            impl_->flushTimer->stop();
        }

        if (impl_->allLogger) {
            impl_->allLogger->flush();
            spdlog::drop(impl_->allLogger->name());
        }
        impl_->allLogger.reset();
        impl_->allFileSink.reset();
        impl_->allViewSink.reset();
        impl_->consoleSink.reset();
        impl_->windows.clear();
        impl_->initialized = false;
    }

    for (const QString &id : destroyedWindows) {
        emit windowLoggerDestroyed(id);
    }
    // 注意：不调用 spdlog::shutdown()，避免影响使用本库的项目的其它 logger
}

// ---------------------------------------------------------------- 全局设置

void LogHub::setLevel(LogLevel level)
{
    QMutexLocker lock(&impl_->mutex);
    impl_->level = level;
    impl_->config.level = level;

    const auto spdLevel = detail::toSpdlog(level);
    if (impl_->allLogger) {
        impl_->allLogger->set_level(spdLevel);
    }
    for (const auto &entry : impl_->windows) {
        if (entry->broadcast) {
            entry->broadcast->set_level(spdLevel);
        }
        if (entry->local) {
            entry->local->set_level(spdLevel);
        }
    }
}

LogLevel LogHub::level() const
{
    QMutexLocker lock(&impl_->mutex);
    return impl_->level;
}

void LogHub::setConsoleEnabled(bool enabled)
{
    {
        QMutexLocker lock(&impl_->mutex);
        impl_->consoleEnabled = enabled;
        impl_->config.consoleEnabled = enabled;
        if (impl_->consoleSink) {
            impl_->consoleSink->setEnabled(enabled);
        }
        if (enabled) {
            detail::ConsoleSink::attachConsole();
        } else {
            detail::ConsoleSink::detachConsole();
        }
    }
    emit consoleEnabledChanged(enabled);
}

bool LogHub::isConsoleEnabled() const
{
    QMutexLocker lock(&impl_->mutex);
    return impl_->consoleEnabled;
}

bool LogHub::isConsoleAttached()
{
    return detail::ConsoleSink::isConsoleAttached();
}

void LogHub::flushAll()
{
    QMutexLocker lock(&impl_->mutex);
    if (impl_->allLogger) {
        impl_->allLogger->flush();
    }
    for (const auto &entry : impl_->windows) {
        if (entry->broadcast) {
            entry->broadcast->flush();
        }
        if (entry->local) {
            entry->local->flush();
        }
    }
}

// ---------------------------------------------------------------- 各通道级别

void LogHub::setFileLevel(LogLevel level)
{
    QMutexLocker lock(&impl_->mutex);
    impl_->config.fileLevel = level;
    const auto spdLevel = detail::toSpdlog(level);
    if (impl_->allFileSink) {
        impl_->allFileSink->set_level(spdLevel);
    }
    for (const auto &entry : impl_->windows) {
        if (entry->fileSink) {
            entry->fileSink->set_level(spdLevel);
        }
    }
}

LogLevel LogHub::fileLevel() const
{
    QMutexLocker lock(&impl_->mutex);
    return impl_->config.fileLevel;
}

void LogHub::setViewLevel(LogLevel level)
{
    QMutexLocker lock(&impl_->mutex);
    impl_->config.viewLevel = level;
    const auto spdLevel = detail::toSpdlog(level);
    if (impl_->allViewSink) {
        impl_->allViewSink->set_level(spdLevel);
    }
    for (const auto &entry : impl_->windows) {
        if (entry->viewSink) {
            entry->viewSink->set_level(spdLevel);
        }
    }
}

LogLevel LogHub::viewLevel() const
{
    QMutexLocker lock(&impl_->mutex);
    return impl_->config.viewLevel;
}

void LogHub::setConsoleLevel(LogLevel level)
{
    QMutexLocker lock(&impl_->mutex);
    impl_->config.consoleLevel = level;
    if (impl_->consoleSink) {
        impl_->consoleSink->set_level(detail::toSpdlog(level));
    }
}

LogLevel LogHub::consoleLevel() const
{
    QMutexLocker lock(&impl_->mutex);
    return impl_->config.consoleLevel;
}

void LogHub::setViewMinLevel(LogLevel level)
{
    QMutexLocker lock(&impl_->mutex);
    if (impl_->allView) {
        impl_->allView->setMinLevel(level);
    }
    for (const auto &entry : impl_->windows) {
        if (entry->view) {
            entry->view->setMinLevel(level);
        }
    }
}

// ---------------------------------------------------------------- 落盘策略

void LogHub::setFlushEachMessage(bool enabled)
{
    QMutexLocker lock(&impl_->mutex);
    impl_->config.flushEachMessage = enabled;
    const auto flushLevel = enabled ? spdlog::level::trace : spdlog::level::off;
    if (impl_->allLogger) {
        impl_->allLogger->flush_on(flushLevel);
    }
    for (const auto &entry : impl_->windows) {
        if (entry->broadcast) {
            entry->broadcast->flush_on(flushLevel);
        }
        if (entry->local) {
            entry->local->flush_on(flushLevel);
        }
    }
}

bool LogHub::flushEachMessage() const
{
    QMutexLocker lock(&impl_->mutex);
    return impl_->config.flushEachMessage;
}

void LogHub::setFlushIntervalSeconds(int seconds)
{
    QMutexLocker lock(&impl_->mutex);
    impl_->config.flushIntervalSeconds = qMax(0, seconds);
    if (!impl_->flushTimer) {
        return;
    }
    if (impl_->config.flushIntervalSeconds > 0) {
        impl_->flushTimer->start(impl_->config.flushIntervalSeconds * 1000);
    } else {
        impl_->flushTimer->stop();
    }
}

int LogHub::flushIntervalSeconds() const
{
    QMutexLocker lock(&impl_->mutex);
    return impl_->config.flushIntervalSeconds;
}

bool LogHub::isAsyncLogging() const
{
    QMutexLocker lock(&impl_->mutex);
    return impl_->config.asyncLogging;
}

// ---------------------------------------------------------------- 崩溃兜底

void LogHub::installCrashHandler()
{
    {
        QMutexLocker lock(&impl_->mutex);
        if (impl_->crashHandlerInstalled) {
            return;
        }
        impl_->crashHandlerInstalled = true;
    }
#ifdef _WIN32
    ::SetUnhandledExceptionFilter(&qtlogUnhandledExceptionFilter);
#endif
    std::set_terminate(&qtlogTerminateHandler);
}

bool LogHub::isCrashHandlerInstalled() const
{
    QMutexLocker lock(&impl_->mutex);
    return impl_->crashHandlerInstalled;
}

void LogHub::flushOnCrash(const QString &reason)
{
    static std::atomic<bool> inCrash{false};
    if (inCrash.exchange(true)) {
        return; // 崩溃处理自身再崩：直接放弃，避免递归
    }

    // 崩溃线程可能正持有内部锁，这里只尝试一下，拿不到就放弃 —— 绝不能把进程卡死
    if (!impl_->mutex.tryLock(80)) {
        return;
    }

    try {
        const QByteArray utf8 = QStringLiteral("!!! CRASH: %1").arg(reason).toUtf8();
        const auto payload =
            spdlog::string_view_t(utf8.constData(), static_cast<size_t>(utf8.size()));
        const auto level = detail::toSpdlog(LogLevel::Critical);

        if (impl_->allLogger) {
            impl_->allLogger->log(level, payload);
            impl_->allLogger->flush();
        }
        for (const auto &entry : impl_->windows) {
            if (entry->broadcast) {
                entry->broadcast->log(level, payload);
                entry->broadcast->flush();
            }
            if (entry->local) {
                entry->local->flush(); // 专属通道也刷出去（不写崩溃信息）
            }
        }
    } catch (...) {
        // 崩溃路径上吞掉一切
    }

    impl_->mutex.unlock();
}

// ---------------------------------------------------------------- 总日志

LogWindow *LogHub::createLogWindow(QWidget *parent)
{
    auto *view = new LogWindow(parent);
    QMutexLocker lock(&impl_->mutex);
    view->setMaxMessages(impl_->config.maxViewMessages);
    return view;
}

LogWindow *LogHub::createAllLogWindow(QWidget *parent)
{
    LogWindow *view = createLogWindow(parent);
    setAllLogWindow(view);
    return view;
}

void LogHub::setAllLogWindow(LogWindow *window)
{
    QMutexLocker lock(&impl_->mutex);
    if (!initializeLocked()) {
        return;
    }
    if (impl_->allViewConnection) {
        QObject::disconnect(impl_->allViewConnection);
    }
    impl_->allViewConnection = {};
    impl_->allView = window;
    impl_->allViewSink->setActive(window != nullptr);
    if (window) {
        impl_->allViewConnection =
            QObject::connect(impl_->allViewSink.get(), &QtLogSink::messageLogged,
                             window, &LogWindow::appendMessage, Qt::QueuedConnection);
    }
}

LogWindow *LogHub::allLogWindow() const
{
    QMutexLocker lock(&impl_->mutex);
    return impl_->allView.data();
}

WindowLogger LogHub::allLogger()
{
    QMutexLocker lock(&impl_->mutex);
    // 没创建任何窗口、甚至没显式 initialize 也能直接用：这里自动初始化
    if (!impl_->initialized && !initializeLocked()) {
        return WindowLogger();
    }
    if (!impl_->allLogger) {
        return WindowLogger();
    }
    return WindowLogger(impl_->allLogger, impl_->allLogger, kAllWindowId, false);
}

// ---------------------------------------------------------------- 每个窗口

WindowLogger LogHub::createWindowLogger(const QString &windowId, LogWindow *view)
{
    WindowLogger result;
    {
        QMutexLocker lock(&impl_->mutex);
        if (!initializeLocked()) {
            return WindowLogger();
        }
        result = createWindowLoggerLocked(windowId, view);
    }
    // 信号在锁外发出，避免使用者在槽里回调本类时死锁
    if (result.isValid()) {
        emit windowLoggerCreated(windowId);
    }
    return result;
}

WindowLogger LogHub::createWindowLoggerLocked(const QString &windowId, LogWindow *view)
{
    if (windowId.isEmpty()) {
        qWarning("qtlog: 窗口 id 不能为空。");
        return WindowLogger();
    }
    if (impl_->windows.contains(windowId)) {
        // 同 id 重复创建：先摘掉旧的（已发出的句柄仍然可用，只是不再被中枢管理）
        destroyWindowLoggerLocked(windowId);
    }

    auto entry = std::make_shared<WindowEntry>();
    entry->id = windowId;
    entry->fileName = sanitizeForFileName(windowId) + QStringLiteral(".log");

    try {
        entry->fileSink = std::make_shared<detail::RollingFileSink>(
            fileOptionsFor(impl_->config, impl_->directory, sanitizeForFileName(windowId)),
            impl_->config.filePattern);
    } catch (const spdlog::spdlog_ex &ex) {
        qWarning().noquote() << "qtlog: 打开窗口日志文件失败：" << QString::fromUtf8(ex.what());
        return WindowLogger();
    }
    entry->viewSink = std::make_shared<QtLogSink>(windowId);
    entry->fileSink->set_level(detail::toSpdlog(impl_->config.fileLevel));
    entry->viewSink->set_level(detail::toSpdlog(impl_->config.viewLevel));

    const std::string loggerName = windowId.toStdString();

    // 广播：本窗口文件 / 本窗口视图 / 总文件 / 总视图 / 控制台
    std::vector<spdlog::sink_ptr> broadcastSinks{
        entry->fileSink, entry->viewSink, impl_->allFileSink, impl_->allViewSink, impl_->consoleSink};
    // 专属：本窗口文件 / 本窗口视图
    std::vector<spdlog::sink_ptr> localSinks{entry->fileSink, entry->viewSink};

    entry->broadcast = createLoggerInstance(loggerName, broadcastSinks, impl_->config);
    entry->local = createLoggerInstance(loggerName + ".local", localSinks, impl_->config);
    applyLevelAndFlush(entry->broadcast, impl_->config, impl_->level);
    applyLevelAndFlush(entry->local, impl_->config, impl_->level);

    spdlog::register_logger(entry->broadcast);
    spdlog::register_logger(entry->local);

    impl_->windows.insert(windowId, entry);
    entry->viewSink->setActive(view != nullptr);
    if (view) {
        entry->view = view;
        entry->viewConnection =
            QObject::connect(entry->viewSink.get(), &QtLogSink::messageLogged,
                             view, &LogWindow::appendMessage, Qt::QueuedConnection);
    }

    return WindowLogger(entry->broadcast, entry->local, windowId, false);
}

void LogHub::setWindowView(const QString &windowId, LogWindow *view)
{
    QMutexLocker lock(&impl_->mutex);
    const auto it = impl_->windows.find(windowId);
    if (it == impl_->windows.end()) {
        return;
    }
    const auto &entry = it.value();
    if (entry->viewConnection) {
        QObject::disconnect(entry->viewConnection);
    }
    entry->viewConnection = {};
    entry->view = view;
    entry->viewSink->setActive(view != nullptr);
    if (view) {
        entry->viewConnection =
            QObject::connect(entry->viewSink.get(), &QtLogSink::messageLogged,
                             view, &LogWindow::appendMessage, Qt::QueuedConnection);
    }
}

void LogHub::destroyWindowLogger(const QString &windowId)
{
    bool removed = false;
    {
        QMutexLocker lock(&impl_->mutex);
        removed = destroyWindowLoggerLocked(windowId);
    }
    if (removed) {
        emit windowLoggerDestroyed(windowId);
    }
}

bool LogHub::destroyWindowLoggerLocked(const QString &windowId)
{
    const auto it = impl_->windows.find(windowId);
    if (it == impl_->windows.end()) {
        return false;
    }
    const auto entry = it.value();
    impl_->windows.erase(it);

    if (entry->viewConnection) {
        QObject::disconnect(entry->viewConnection);
    }
    if (entry->broadcast) {
        entry->broadcast->flush();
        spdlog::drop(entry->broadcast->name());
    }
    if (entry->local) {
        entry->local->flush();
        spdlog::drop(entry->local->name());
    }
    return true;
}

bool LogHub::hasWindowLogger(const QString &windowId) const
{
    QMutexLocker lock(&impl_->mutex);
    return impl_->windows.contains(windowId);
}

QStringList LogHub::windowIds() const
{
    QMutexLocker lock(&impl_->mutex);
    return impl_->windows.keys();
}

// ---------------------------------------------------------------- 文件

QString LogHub::logDirectory() const
{
    QMutexLocker lock(&impl_->mutex);
    return impl_->directory.isEmpty() ? resolvedDirectory(impl_->config) : impl_->directory;
}

QString LogHub::logFilePath(const QString &windowId) const
{
    QMutexLocker lock(&impl_->mutex);
    if (windowId == kAllWindowId && impl_->allFileSink) {
        return impl_->allFileSink->currentFilePath();
    }
    const auto it = impl_->windows.constFind(windowId);
    if (it != impl_->windows.constEnd() && it.value()->fileSink) {
        return it.value()->fileSink->currentFilePath();
    }
    return filePathForLocked(windowId); // 还没创建：按今天的日期预测
}

QString LogHub::filePathForLocked(const QString &windowId) const
{
    const QString dir =
        impl_->directory.isEmpty() ? resolvedDirectory(impl_->config) : impl_->directory;
    return detail::RollingFileSink::predictFilePath(
        fileOptionsFor(impl_->config, dir, sanitizeForFileName(windowId)), QDate::currentDate());
}

qint64 LogHub::logFileBytes() const
{
    QMutexLocker lock(&impl_->mutex);
    qint64 total = 0;
    if (impl_->allFileSink) {
        total += impl_->allFileSink->bytesInCurrentFile();
    }
    for (const auto &entry : impl_->windows) {
        if (entry->fileSink) {
            total += entry->fileSink->bytesInCurrentFile();
        }
    }
    return total;
}

} // namespace qtlog
