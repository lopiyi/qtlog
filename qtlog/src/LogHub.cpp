#include "qtlog/LogHub.h"

#include <memory>
#include <vector>

#include <QCoreApplication>
#include <QDate>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>

#include <chrono>
#include <algorithm>
#include <condition_variable>
#include <cstdlib>
#include <exception>
#include <functional>
#include <thread>
#include <atomic>

#include <spdlog/async.h>
#include <spdlog/details/thread_pool.h>
#include <spdlog/sinks/base_sink.h>
#include <spdlog/spdlog.h>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#endif

#include "AsyncDispatch.h"
#include "ChannelHandle.h"
#include "ConsoleSink.h"
#include "LogLevelMap.h"
#include "LogClock.h"
#include "PathUtil.h"
#include "QtLogSink.h"
#include "RollingFileSink.h"
#include "qtlog/LogWindow.h"

namespace qtlog {

namespace {

const QString kAllWindowId = QStringLiteral("ALL");

bool isReservedDeviceName(const QString &name)
{
    const QString upper = name.toUpper();
    if (upper == QLatin1String("CON") || upper == QLatin1String("PRN")
        || upper == QLatin1String("AUX") || upper == QLatin1String("NUL")) {
        return true;
    }
    if (upper.size() == 4
        && (upper.startsWith(QLatin1String("COM")) || upper.startsWith(QLatin1String("LPT")))
        && upper.at(3) >= QLatin1Char('1') && upper.at(3) <= QLatin1Char('9')) {
        return true;
    }
    return false;
}

QString cleanFileBase(const QString &raw)
{
    QString name;
    name.reserve(raw.size());
    for (const QChar ch : raw) {
        const ushort code = ch.unicode();
        if (code < 0x20 || code == 0x7f
            || ch == QLatin1Char('\\') || ch == QLatin1Char('/')
            || ch == QLatin1Char(':') || ch == QLatin1Char('*')
            || ch == QLatin1Char('?') || ch == QLatin1Char('"')
            || ch == QLatin1Char('<') || ch == QLatin1Char('>')
            || ch == QLatin1Char('|') || ch.isSpace()) {
            name.append(QLatin1Char('_'));
        } else {
            name.append(ch);
        }
    }
    // Windows 会丢掉结尾的点和空格，这里主动清掉，避免两个显示名映射到同一文件。
    while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' '))) {
        name.chop(1);
    }
    return name;
}

/// 把显示名清洗为日志文件基础名（不含扩展名/日期/滚动序号）。
/// 空名回退到 fallbackId；再空回退 "log"；Windows 设备保留名加 "_" 前缀；
/// 非法路径字符、控制字符和空白替换为 "_"；结尾点/空格去掉。
QString sanitizeForFileName(const QString &raw, const QString &fallbackId)
{
    QString name = cleanFileBase(raw);
    if (name.isEmpty()) {
        name = cleanFileBase(fallbackId);
    }
    if (name.isEmpty()) {
        name = QStringLiteral("log");
    }
    // 设备保留名判断忽略第一个点之后的部分（例如 "CON.txt" 也保留）。
    if (isReservedDeviceName(name.section(QLatin1Char('.'), 0, 0))) {
        name.prepend(QLatin1Char('_'));
    }
    return name;
}

QString baseNameKey(const QString &baseName)
{
    return baseName.toCaseFolded();
}

LogLevel maxLevel(LogLevel a, LogLevel b)
{
    return static_cast<int>(a) >= static_cast<int>(b) ? a : b;
}

/// 父级广播门槛闸门：只把达到累计门槛的消息转发给一个祖先通道的输出 sinks。
/// 每个源通道在创建时生成自己的闸门，绝不修改共享父级 sink 的 set_level。
class ThresholdSink : public spdlog::sinks::base_sink<std::mutex> {
public:
    ThresholdSink(std::vector<spdlog::sink_ptr> targets,
                  spdlog::level::level_enum threshold)
        : targets_(std::move(targets))
        , threshold_(threshold)
    {
    }

protected:
    void sink_it_(const spdlog::details::log_msg &msg) override
    {
        if (msg.level < threshold_) {
            return;
        }
        for (const auto &target : targets_) {
            // 父级门槛通过后，目标输出 sink 自己的 fileLevel/viewLevel/consoleLevel
            // 仍然必须生效；logger::sink_it_ 本来会做这一步，但这里直接转发绕过了它。
            if (target && target->should_log(msg.level)) {
                target->log(msg);
            }
        }
    }

    void flush_() override
    {
        for (const auto &target : targets_) {
            if (target) {
                target->flush();
            }
        }
    }

private:
    std::vector<spdlog::sink_ptr> targets_;
    spdlog::level::level_enum threshold_;
};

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

namespace {

/// 视图绑定槽：统一处理“任意 ILogView + 跨线程投递 + 生命周期”。
///
/// 一个窗口可以绑定多个视图（同一份日志显示在多个窗口），每个视图一个 ViewSlot。
/// 视图是 QObject 时用 QPointer 跟踪，销毁时自动从 sink 的视图计数里移除。
struct ViewSlot : public std::enable_shared_from_this<ViewSlot> {
    QPointer<QObject> object;                 ///< 视图的 QObject 部分（若是 QObject）
    ILogView *raw = nullptr;                  ///< 非 QObject 视图才用它
    QMetaObject::Connection connection;
    QMetaObject::Connection destroyedConnection;
    QtLogSink *sink_ = nullptr;
    bool counted = false;

    ~ViewSlot()
    {
        releaseCount();
    }

    ILogView *view() const
    {
        if (object) {
            return dynamic_cast<ILogView *>(object.data());
        }
        return raw; // object 已销毁（QPointer 变空）时这里也是 nullptr
    }

    void releaseCount()
    {
        if (counted && sink_) {
            sink_->removeView();
        }
        counted = false;
    }

    void detach()
    {
        if (connection) {
            QObject::disconnect(connection);
        }
        if (destroyedConnection) {
            QObject::disconnect(destroyedConnection);
        }
        connection = {};
        destroyedConnection = {};
        releaseCount();
        sink_ = nullptr;
        object = nullptr;
        raw = nullptr;
    }

    /// 视图销毁时由 destroyed 信号调用（QPointer 不会自动减少 sink 的视图计数）
    void markViewDestroyed()
    {
        if (connection) {
            QObject::disconnect(connection);
        }
        connection = {};
        destroyedConnection = {};
        releaseCount();
        sink_ = nullptr;
        object = nullptr;
        raw = nullptr;
    }

    /// 绑定视图并返回需要回放的历史快照（不在这里调用视图，避免持有中枢锁调用用户代码）。
    /// view == nullptr 表示只解绑。relay 供非 QObject 视图当作投递中转。
    QVector<LogMessage> attach(QtLogSink *sink, ILogView *view, QObject *relay)
    {
        detach();

        QVector<LogMessage> snapshot;
        if (!view) {
            return snapshot;
        }

        object = dynamic_cast<QObject *>(view);
        raw = object ? nullptr : view;
        this->sink_ = sink;
        sink->addView();
        counted = true;

        // 视图销毁时减少 sink 的视图计数（否则其它视图还在时会被误判为无视图）
        if (object) {
            std::weak_ptr<ViewSlot> weak = weak_from_this();
            destroyedConnection = QObject::connect(
                object.data(), &QObject::destroyed, sink,
                [weak]() {
                    if (auto slot = weak.lock()) {
                        slot->markViewDestroyed();
                    }
                });
        }

        // 连接上下文决定 lambda 在哪个线程执行：
        // QObject 视图 → 视图自己的线程（GUI）；非 QObject → GUI 线程的中转对象
        QObject *context = object ? object.data() : relay;
        ILogView *target = view;
        auto lastReplayed = std::make_shared<quint64>(0);
        connection = QObject::connect(
            sink, &QtLogSink::messageLogged, context,
            [target, lastReplayed](const LogMessage &message) {
                // 连接之后才入队的消息可能也出现在回放快照里，按序号跳过
                if (message.sequence != 0 && message.sequence <= *lastReplayed) {
                    return;
                }
                target->appendMessage(message);
            },
            Qt::QueuedConnection);

        // 先连接、再取快照：连接之前 emit 的消息不会进队列；连接之后 emit 的消息
        // 如果已进快照，会被 lastReplayed 判重跳过。快照由调用方在释放中枢锁后回放。
        snapshot = sink->recentMessages();
        for (const LogMessage &message : snapshot) {
            if (message.sequence > *lastReplayed) {
                *lastReplayed = message.sequence;
            }
        }
        return snapshot;
    }
};

void replaySnapshot(ILogView *view, const QVector<LogMessage> &snapshot)
{
    if (!view) {
        return;
    }
    for (const LogMessage &message : snapshot) {
        view->appendMessage(message);
    }
}

} // namespace

/// 一个窗口对应的全部 spdlog 对象
struct LogHub::WindowEntry {
    QString id;
    QString displayName;                 ///< 当前有效显示名（非空）
    QString baseName;                    ///< 清洗后的文件基础名（不含日期/扩展名）
    QString parentId = QStringLiteral("ALL");
    LogLevel parentMinLevel = LogLevel::Trace;
    bool stable = false;                 ///< 是否由 getOrCreateLogger 创建的稳定 ID 通道
    std::shared_ptr<detail::ChannelHandle> handle;
    std::shared_ptr<detail::RollingFileSink> fileSink;
    std::shared_ptr<QtLogSink> viewSink;
    std::shared_ptr<spdlog::logger> broadcast; ///< 源 logger：本通道 + 父链目标 (+ALL/控制台)
    std::shared_ptr<spdlog::logger> local;     ///< 专属源 logger：只有本通道文件 + 视图
    QVector<std::shared_ptr<ViewSlot>> views;  ///< 绑定的日志视图（可多个，可空）
    QVector<QString> children;                 ///< 直接子通道 ID（创建顺序）
};

struct LogHub::Impl {
    LogConfig config;
    QString directory;
    bool initialized = false;
    LogLevel level = LogLevel::Trace;
    bool consoleEnabled = false;
    QMutex mutex;

    QHash<QString, std::shared_ptr<WindowEntry>> windows;
    QVector<QString> rootChildren;              ///< 直接挂在 ALL 下的通道 ID
    QSet<QString> openedBaseKeys;               ///< 本进程已首次打开的稳定通道文件（控制 truncateOnStart）

    /// 窗口 id → UI 显示名，所有 QtLogSink 共享（只影响视图，不影响落盘）
    std::shared_ptr<detail::DisplayNameMap> displayNames =
        std::make_shared<detail::DisplayNameMap>();

    /// 自动分配的数字 id：只递增，销毁后不复用
    quint64 nextWindowSerial = 1;

    std::shared_ptr<spdlog::logger> allLogger;
    std::shared_ptr<spdlog::logger> allLocalLogger;
    std::shared_ptr<detail::ChannelHandle> allHandle;
    std::shared_ptr<detail::RollingFileSink> allFileSink;
    std::shared_ptr<QtLogSink> allViewSink;
    std::shared_ptr<detail::ConsoleSink> consoleSink;
    std::shared_ptr<detail::AsyncDispatchService> asyncService;
    /// 供旧通道/ALL 使用的 spdlog 全局线程池。由永不析构的 LogHub 单例额外持有，
    /// 避免 DLL 卸载时在 loader lock 下 join 工作线程导致进程退出卡住。
    std::shared_ptr<spdlog::details::thread_pool> spdlogPool;
    std::shared_ptr<ViewSlot> allView = std::make_shared<ViewSlot>();
    QTimer *flushTimer = nullptr;
    bool crashHandlerInstalled = false;

    /// 非 QObject 视图的投递中转对象：懒创建，跟随 GUI 线程
    QObject *viewRelay = nullptr;

    QObject *relay()
    {
        if (!viewRelay) {
            viewRelay = new QObject();
            if (QCoreApplication *app = QCoreApplication::instance()) {
                if (viewRelay->thread() != app->thread()) {
                    viewRelay->moveToThread(app->thread());
                }
            }
        }
        return viewRelay;
    }

    ~Impl()
    {
        delete viewRelay;
    }

    void appendChildLocked(const QString &parent, const QString &child)
    {
        if (parent == kAllWindowId) {
            rootChildren.append(child);
            return;
        }
        const auto it = windows.find(parent);
        if (it != windows.end() && it.value()) {
            it.value()->children.append(child);
        }
    }

    void removeChildLocked(const QString &parent, const QString &child)
    {
        if (parent == kAllWindowId) {
            rootChildren.removeAll(child);
            return;
        }
        const auto it = windows.find(parent);
        if (it != windows.end() && it.value()) {
            it.value()->children.removeAll(child);
        }
    }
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
        impl_->spdlogPool = spdlog::thread_pool();
        // 稳定 ID 通道自己的分发器：按源消息一次性投递给全部目标 sink，
        // 并支持“按通道等待已接收的异步消息排空”。
        impl_->asyncService = std::make_shared<detail::AsyncDispatchService>(
            qMax(1, impl_->config.asyncQueueSize), qMax(1, impl_->config.asyncThreadCount));
    }

    impl_->rootChildren.clear();
    impl_->openedBaseKeys.clear();

    try {
        impl_->allFileSink = std::make_shared<detail::RollingFileSink>(
            fileOptionsFor(impl_->config, impl_->directory, kAllWindowId),
            impl_->config.filePattern,
            impl_->displayNames);
    } catch (const spdlog::spdlog_ex &ex) {
        qWarning().noquote() << "qtlog: 打开总日志文件失败：" << QString::fromUtf8(ex.what());
        if (impl_->asyncService) {
            impl_->asyncService->stop();
            impl_->asyncService.reset();
        }
        return false;
    }
    impl_->allFileSink->set_level(detail::toSpdlog(impl_->config.fileLevel));

    impl_->allViewSink = std::make_shared<QtLogSink>(kAllWindowId, impl_->displayNames);
    impl_->allViewSink->set_level(detail::toSpdlog(impl_->config.viewLevel));
    impl_->allViewSink->setReplayBufferSize(impl_->config.replayBufferSize);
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

    // ALL 的专属日志：只有 ALL 文件 + ALL 视图，不向控制台/别处传播。
    std::vector<spdlog::sink_ptr> localSinks{impl_->allFileSink, impl_->allViewSink};
    impl_->allLocalLogger = createLoggerInstance(QStringLiteral("ALL.local").toStdString(),
                                                 localSinks, impl_->config);
    applyLevelAndFlush(impl_->allLocalLogger, impl_->config, impl_->level);

    bool allRegistered = false;
    try {
        spdlog::register_logger(impl_->allLogger);
        allRegistered = true;
        spdlog::register_logger(impl_->allLocalLogger);
    } catch (const std::exception &ex) {
        qWarning().noquote() << "qtlog: 注册总日志 logger 失败：" << QString::fromUtf8(ex.what());
        if (allRegistered) {
            spdlog::drop(impl_->allLogger->name());
        }
        impl_->allLogger.reset();
        impl_->allLocalLogger.reset();
        impl_->allFileSink.reset();
        impl_->allViewSink.reset();
        impl_->consoleSink.reset();
        if (impl_->asyncService) {
            impl_->asyncService->stop();
            impl_->asyncService.reset();
        }
        return false;
    }

    impl_->allHandle = std::make_shared<detail::ChannelHandle>();
    impl_->allHandle->stable = false; // 根通道沿用兼容生命周期（旧 allLogger() 句柄不因 shutdown 失效）
    impl_->allHandle->alive.store(true, std::memory_order_release);
    impl_->allHandle->broadcast = impl_->allLogger;
    impl_->allHandle->local = impl_->allLocalLogger;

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
    QVector<std::shared_ptr<WindowEntry>> entries;
    QStringList destroyedWindows;
    std::shared_ptr<detail::AsyncDispatchService> asyncService;
    {
        QMutexLocker lock(&impl_->mutex);
        if (!impl_->initialized) {
            return;
        }

        if (impl_->flushTimer) {
            impl_->flushTimer->stop();
        }

        // 按深度从叶到根收集通道：父通道总是先于子通道创建，子通道会持有父级 sink。
        QVector<QPair<int, std::shared_ptr<WindowEntry>>> ordered;
        ordered.reserve(impl_->windows.size());
        for (const auto &entry : impl_->windows) {
            int depth = 0;
            QString cur = entry->id;
            QSet<QString> visited;
            while (cur != kAllWindowId && !visited.contains(cur)) {
                visited.insert(cur);
                const auto it = impl_->windows.constFind(cur);
                if (it == impl_->windows.constEnd() || !it.value()) {
                    break;
                }
                ++depth;
                cur = it.value()->parentId;
            }
            ordered.append(qMakePair(depth, entry));
        }
        std::stable_sort(ordered.begin(), ordered.end(),
                         [](const QPair<int, std::shared_ptr<WindowEntry>> &a,
                            const QPair<int, std::shared_ptr<WindowEntry>> &b) {
                             return a.first > b.first;
                         });
        for (const auto &item : ordered) {
            entries.append(item.second);
            destroyedWindows.append(item.second->id);
        }
        impl_->windows.clear();
        impl_->rootChildren.clear();
        asyncService = impl_->asyncService;
        impl_->asyncService.reset();
    }

    // 先按叶到根逐个失效/排空/刷盘/释放，再释放 ALL。
    for (const auto &entry : entries) {
        retireEntry(entry);
    }
    if (asyncService) {
        asyncService->stop();
    }

    {
        QMutexLocker lock(&impl_->mutex);
        impl_->allView->detach();
        if (impl_->allLogger) {
            impl_->allLogger->flush();
            spdlog::drop(impl_->allLogger->name());
        }
        if (impl_->allLocalLogger) {
            impl_->allLocalLogger->flush();
            spdlog::drop(impl_->allLocalLogger->name());
        }
        impl_->allLogger.reset();
        impl_->allLocalLogger.reset();
        impl_->allHandle.reset();
        impl_->allFileSink.reset();
        impl_->allViewSink.reset();
        impl_->consoleSink.reset();
        impl_->windows.clear();
        impl_->rootChildren.clear();
        impl_->openedBaseKeys.clear();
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
    if (impl_->allLocalLogger) {
        impl_->allLocalLogger->set_level(spdLevel);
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
    if (impl_->allLocalLogger) {
        impl_->allLocalLogger->flush();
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
    QVector<ILogView *> views;
    {
        QMutexLocker lock(&impl_->mutex);
        if (ILogView *view = impl_->allView->view()) {
            views.append(view);
        }
        for (const auto &entry : impl_->windows) {
            for (const auto &slot : entry->views) {
                if (ILogView *view = slot ? slot->view() : nullptr) {
                    views.append(view);
                }
            }
        }
    }
    // 不持中枢锁调用视图方法，避免视图回调中枢时自锁。
    for (ILogView *view : views) {
        view->setViewMinLevel(level);
    }
}

// ---------------------------------------------------------------- 运行时格式

void LogHub::setFilePattern(const QString &pattern)
{
    QMutexLocker lock(&impl_->mutex);
    impl_->config.filePattern = pattern;
    const std::string p = pattern.toUtf8().toStdString();
    if (impl_->allFileSink) {
        impl_->allFileSink->set_pattern(p);
    }
    for (const auto &entry : impl_->windows) {
        if (entry->fileSink) {
            entry->fileSink->set_pattern(p);
        }
    }
}

QString LogHub::filePattern() const
{
    QMutexLocker lock(&impl_->mutex);
    return impl_->config.filePattern;
}

void LogHub::setConsolePattern(const QString &pattern)
{
    QMutexLocker lock(&impl_->mutex);
    impl_->config.consolePattern = pattern;
    if (impl_->consoleSink) {
        impl_->consoleSink->set_pattern(pattern.toUtf8().toStdString());
    }
}

QString LogHub::consolePattern() const
{
    QMutexLocker lock(&impl_->mutex);
    return impl_->config.consolePattern;
}

void LogHub::setReplayBufferSize(int count)
{
    QMutexLocker lock(&impl_->mutex);
    const int limit = qMax(0, count);
    impl_->config.replayBufferSize = limit;
    if (impl_->allViewSink) {
        impl_->allViewSink->setReplayBufferSize(limit);
    }
    for (const auto &entry : impl_->windows) {
        if (entry->viewSink) {
            entry->viewSink->setReplayBufferSize(limit);
        }
    }
}

int LogHub::replayBufferSize() const
{
    QMutexLocker lock(&impl_->mutex);
    return impl_->config.replayBufferSize;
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
    if (impl_->allLocalLogger) {
        impl_->allLocalLogger->flush_on(flushLevel);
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
        if (impl_->allLocalLogger) {
            impl_->allLocalLogger->flush();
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
    view->setMaxViewMessages(impl_->config.maxViewMessages);
    return view;
}

LogWindow *LogHub::createAllLogWindow(QWidget *parent)
{
    LogWindow *view = createLogWindow(parent);
    setAllLogView(view);
    return view;
}

void LogHub::setAllLogView(ILogView *view)
{
    QVector<LogMessage> replay;
    {
        QMutexLocker lock(&impl_->mutex);
        if (!initializeLocked()) {
            return;
        }
        replay = impl_->allView->attach(impl_->allViewSink.get(), view, impl_->relay());
    }
    replaySnapshot(view, replay);
}

void LogHub::setAllLogWindow(LogWindow *window)
{
    // LogWindow 实现了 ILogView，直接转交（保留旧名字，老代码不用改）
    setAllLogView(window);
}

ILogView *LogHub::allLogView() const
{
    QMutexLocker lock(&impl_->mutex);
    return impl_->allView->view();
}

LogWindow *LogHub::allLogWindow() const
{
    // 绑定的若不是 LogWindow（自定义 ILogView），这里自然返回 nullptr
    return dynamic_cast<LogWindow *>(allLogView());
}

WindowLogger LogHub::allLogger()
{
    QMutexLocker lock(&impl_->mutex);
    // 没创建任何窗口、甚至没显式 initialize 也能直接用：这里自动初始化
    if (!impl_->initialized && !initializeLocked()) {
        return WindowLogger();
    }
    if (!impl_->allHandle) {
        return WindowLogger();
    }
    return WindowLogger(impl_->allHandle, kAllWindowId, false);
}

// ---------------------------------------------------------------- 每个窗口

WindowLogger LogHub::createWindowLogger(ILogView *view)
{
    QString id;
    {
        QMutexLocker lock(&impl_->mutex);
        // 跳过被手动 id 或其它通道文件基础名占用的数字；序号本身只递增，销毁后不复用
        for (;;) {
            id = QString::number(impl_->nextWindowSerial++);
            if (id.compare(kAllWindowId, Qt::CaseInsensitive) == 0) {
                continue;
            }
            bool conflict = impl_->windows.contains(id);
            if (!conflict) {
                for (const auto &entry : impl_->windows) {
                    if (entry->baseName.compare(id, Qt::CaseInsensitive) == 0) {
                        conflict = true;
                        break;
                    }
                }
            }
            if (!conflict) {
                break;
            }
        }
    }
    return createWindowLogger(id, view);
}

WindowLogger LogHub::createWindowLogger(const QString &windowId, ILogView *view)
{
    WindowLogger result;
    QVector<LogMessage> replay;
    {
        QMutexLocker lock(&impl_->mutex);
        if (!initializeLocked()) {
            return WindowLogger();
        }
        result = createWindowLoggerLocked(windowId, view, &replay);
    }
    // 回放不在中枢锁内调用用户视图代码。
    replaySnapshot(view, replay);
    // 信号在锁外发出，避免使用者在槽里回调本类时死锁
    if (result.isValid()) {
        emit windowLoggerCreated(windowId);
    }
    return result;
}

WindowLogger LogHub::createWindowLoggerLocked(const QString &windowId,
                                              ILogView *view,
                                              QVector<LogMessage> *replayOut)
{
    LoggerOptions options;
    options.id = windowId;
    options.displayName = impl_->displayNames->nameFor(windowId);
    options.parentId = kAllWindowId;
    options.parentMinLevel = LogLevel::Trace;
    options.view = view;
    bool created = false;
    QString error;
    WindowLogger result = createEntryLocked(options, false, replayOut, &created, &error);
    if (!result.isValid() && !error.isEmpty()) {
        qWarning().noquote() << "qtlog:" << error;
    }
    return result;
}

WindowLogger LogHub::createEntryLocked(const LoggerOptions &options,
                                       bool stable,
                                       QVector<LogMessage> *replayOut,
                                       bool *created,
                                       QString *error)
{
    if (replayOut) {
        replayOut->clear();
    }
    if (created) {
        *created = false;
    }
    auto fail = [error](const QString &message) {
        if (error) {
            *error = message;
        }
        return WindowLogger();
    };

    const QString id = options.id;
    if (id.isEmpty() || id.trimmed().isEmpty()) {
        return fail(QStringLiteral("日志通道 ID 不能为空"));
    }
    if (id.compare(kAllWindowId, Qt::CaseInsensitive) == 0) {
        return fail(QStringLiteral("ID \"ALL\" 是保留根通道，不能作为窗口通道创建"));
    }
    if (stable && id.endsWith(QLatin1String(".local"), Qt::CaseInsensitive)) {
        return fail(QStringLiteral("日志通道 ID 不能以 .local 结尾（内部专属日志后缀）"));
    }

    if (impl_->windows.contains(id)) {
        if (!stable) {
            return fail(QStringLiteral("窗口 ID 已存在：%1").arg(id));
        }
        const auto existing = impl_->windows.value(id);
        if (!existing || !existing->stable) {
            return fail(QStringLiteral("ID %1 已被旧式窗口通道占用，不能覆盖").arg(id));
        }
        const QString effectiveName = options.displayName.isEmpty() ? id : options.displayName;
        if (existing->parentId != options.parentId) {
            return fail(QStringLiteral("通道 %1 已挂载到父级 %2，不能改挂到 %3")
                            .arg(id, existing->parentId, options.parentId));
        }
        if (existing->parentMinLevel != options.parentMinLevel) {
            return fail(QStringLiteral("通道 %1 已使用不同的父级广播门槛，不能覆盖旧配置").arg(id));
        }
        if (existing->displayName != effectiveName) {
            return fail(QStringLiteral("通道 %1 的显示名与已有配置不一致；改名请使用 renameWindowLogger()").arg(id));
        }
        // 相同配置：复用同一通道；新视图按 addWindowView 语义追加并回放（重复绑定不重复投递）。
        if (options.view) {
            bool alreadyBound = false;
            for (const auto &slot : existing->views) {
                if (slot && slot->view() == options.view) {
                    alreadyBound = true;
                    break;
                }
            }
            if (!alreadyBound) {
                auto slot = std::make_shared<ViewSlot>();
                const QVector<LogMessage> snapshot =
                    slot->attach(existing->viewSink.get(), options.view, impl_->relay());
                existing->views.append(slot);
                if (replayOut) {
                    *replayOut = snapshot;
                }
            }
        }
        return WindowLogger(existing->handle, id, false);
    }

    const QString parentId = stable ? options.parentId : kAllWindowId;
    if (stable) {
        if (parentId.isEmpty()) {
            return fail(QStringLiteral("父通道 ID 不能为空"));
        }
        if (parentId == id) {
            return fail(QStringLiteral("不能把通道 %1 挂到自己下面").arg(id));
        }
        if (parentId != kAllWindowId && !impl_->windows.contains(parentId)) {
            return fail(QStringLiteral("父通道不存在：%1").arg(parentId));
        }
        // 防御性环检查（父级创建后不可改挂，正常不会形成环）。
        QString cursor = parentId;
        QSet<QString> visited;
        while (cursor != kAllWindowId && !cursor.isEmpty() && !visited.contains(cursor)) {
            if (cursor == id) {
                return fail(QStringLiteral("父级关系形成循环：%1").arg(id));
            }
            visited.insert(cursor);
            const auto parentIt = impl_->windows.constFind(cursor);
            if (parentIt == impl_->windows.constEnd() || !parentIt.value()) {
                break;
            }
            cursor = parentIt.value()->parentId;
        }
    }

    QString effectiveName;
    if (stable) {
        effectiveName = options.displayName.isEmpty() ? id : options.displayName;
    } else {
        effectiveName = impl_->displayNames->nameFor(id);
        if (effectiveName.isEmpty()) {
            effectiveName = id;
        }
    }
    const QString baseName = sanitizeForFileName(effectiveName, id);
    if (baseName.compare(kAllWindowId, Qt::CaseInsensitive) == 0) {
        return fail(QStringLiteral("显示名/文件基础名不能与总日志 ALL 冲突"));
    }
    // 不同活动通道的基名冲突必须明确报错，禁止共用同一文件。
    for (const auto &other : impl_->windows) {
        if (other->id == id) {
            continue;
        }
        if (other->baseName.compare(baseName, Qt::CaseInsensitive) == 0) {
            return fail(QStringLiteral("文件基础名 %1 已被活动通道 %2 占用").arg(baseName, other->id));
        }
    }

    auto entry = std::make_shared<WindowEntry>();
    entry->id = id;
    entry->displayName = effectiveName;
    entry->baseName = baseName;
    entry->parentId = parentId;
    entry->parentMinLevel = stable ? options.parentMinLevel : LogLevel::Trace;
    entry->stable = stable;

    // 稳定通道：truncateOnStart 只在本次进程生命周期内首次打开该基名时生效；
    // 销毁后同 ID 重建、项目重载都按续写处理（不是进程重启）。
    const QString baseKey = impl_->directory + QLatin1Char('|') + baseNameKey(baseName);
    detail::RollingFileSink::Options fileOptions =
        fileOptionsFor(impl_->config, impl_->directory, baseName);
    if (stable) {
        fileOptions.truncate = impl_->config.truncateOnStart
                               && !impl_->openedBaseKeys.contains(baseKey);
    }
    try {
        entry->fileSink = std::make_shared<detail::RollingFileSink>(
            fileOptions, impl_->config.filePattern, impl_->displayNames);
    } catch (const std::exception &ex) {
        return fail(QStringLiteral("打开日志文件失败：%1").arg(QString::fromUtf8(ex.what())));
    }
    entry->viewSink = std::make_shared<QtLogSink>(id, impl_->displayNames);
    entry->fileSink->set_level(detail::toSpdlog(impl_->config.fileLevel));
    entry->viewSink->set_level(detail::toSpdlog(impl_->config.viewLevel));
    entry->viewSink->setReplayBufferSize(impl_->config.replayBufferSize);

    // 广播目标：本通道文件/视图 → 父级文件/视图 → … → ALL 文件/视图/控制台。
    // 每级使用“从源到该级的沿途最大门槛”，且只由源 logger 投递一次。
    std::vector<spdlog::sink_ptr> broadcastSinks;
    broadcastSinks.push_back(entry->fileSink);
    broadcastSinks.push_back(entry->viewSink);

    auto appendGated = [&broadcastSinks](LogLevel threshold, std::vector<spdlog::sink_ptr> targets) {
        if (threshold == LogLevel::Off) {
            return; // 任何真实日志级别都达不到 Off：整段被门槛挡住
        }
        if (threshold == LogLevel::Trace) {
            for (const auto &target : targets) {
                if (target) {
                    broadcastSinks.push_back(target);
                }
            }
            return;
        }
        broadcastSinks.push_back(std::make_shared<ThresholdSink>(
            std::move(targets), detail::toSpdlog(threshold)));
    };

    LogLevel cumulative = entry->parentMinLevel;
    QString cursor = parentId;
    for (;;) {
        if (cursor == kAllWindowId) {
            appendGated(cumulative,
                        {impl_->allFileSink, impl_->allViewSink, impl_->consoleSink});
            break;
        }
        const auto parentIt = impl_->windows.constFind(cursor);
        if (parentIt == impl_->windows.constEnd() || !parentIt.value()) {
            // 理论上不会发生（父级存在且不可换父）；失败时不留下半注册状态。
            return fail(QStringLiteral("父通道在创建过程中丢失：%1").arg(cursor));
        }
        const auto &parentEntry = parentIt.value();
        appendGated(cumulative, {parentEntry->fileSink, parentEntry->viewSink});
        cumulative = maxLevel(cumulative, parentEntry->parentMinLevel);
        cursor = parentEntry->parentId;
    }

    // 专属日志：只有本通道文件 + 本通道视图，不向祖先/控制台传播。
    std::vector<spdlog::sink_ptr> localSinks{entry->fileSink, entry->viewSink};

    const std::string loggerName = id.toStdString();
    if (stable) {
        // 稳定通道总是同步 logger：异步由自己的 AsyncDispatchService 完成，
        // 这样一次日志只入一次队，并且能按通道排空已接收消息。
        entry->broadcast = std::make_shared<spdlog::logger>(
            loggerName, broadcastSinks.begin(), broadcastSinks.end());
        entry->local = std::make_shared<spdlog::logger>(
            loggerName + ".local", localSinks.begin(), localSinks.end());
    } else {
        entry->broadcast = createLoggerInstance(loggerName, broadcastSinks, impl_->config);
        entry->local = createLoggerInstance(loggerName + ".local", localSinks, impl_->config);
    }
    applyLevelAndFlush(entry->broadcast, impl_->config, impl_->level);
    applyLevelAndFlush(entry->local, impl_->config, impl_->level);

    bool broadcastRegistered = false;
    try {
        spdlog::register_logger(entry->broadcast);
        broadcastRegistered = true;
        spdlog::register_logger(entry->local);
    } catch (const std::exception &ex) {
        if (broadcastRegistered) {
            spdlog::drop(entry->broadcast->name());
        }
        return fail(QStringLiteral("注册日志 logger 失败：%1").arg(QString::fromUtf8(ex.what())));
    }

    auto handle = std::make_shared<detail::ChannelHandle>();
    handle->stable = stable;
    handle->alive.store(true, std::memory_order_release);
    handle->broadcast = entry->broadcast;
    handle->local = entry->local;
    if (stable && impl_->config.asyncLogging) {
        handle->asyncService = impl_->asyncService;
    }
    entry->handle = handle;

    impl_->windows.insert(id, entry);
    impl_->appendChildLocked(parentId, id);
    if (stable) {
        impl_->displayNames->setName(id, effectiveName == id ? QString() : effectiveName);
        impl_->openedBaseKeys.insert(baseKey);
    }
    if (created) {
        *created = true;
    }

    if (options.view) {
        auto slot = std::make_shared<ViewSlot>();
        const QVector<LogMessage> snapshot =
            slot->attach(entry->viewSink.get(), options.view, impl_->relay());
        entry->views.append(slot);
        if (replayOut) {
            *replayOut = snapshot;
        }
    }
    return WindowLogger(handle, id, false);
}

WindowLogger LogHub::getOrCreateLogger(const LoggerOptions &options, QString *error)
{
    if (error) {
        error->clear();
    }
    WindowLogger result;
    QVector<LogMessage> replay;
    bool created = false;
    QString failure;
    {
        QMutexLocker lock(&impl_->mutex);
        if (!impl_->initialized && !initializeLocked()) {
            failure = QStringLiteral("日志中枢未初始化或打开总日志文件失败");
        } else {
            result = createEntryLocked(options, true, &replay, &created, &failure);
        }
    }
    replaySnapshot(options.view, replay);
    if (result.isValid() && created) {
        emit windowLoggerCreated(options.id);
    }
    if (error) {
        *error = failure;
    }
    return result;
}

void LogHub::setWindowView(const QString &windowId, ILogView *view)
{
    QVector<LogMessage> replay;
    {
        QMutexLocker lock(&impl_->mutex);
        const auto it = impl_->windows.find(windowId);
        if (it == impl_->windows.end()) {
            return;
        }
        const auto &entry = it.value();
        for (const auto &slot : entry->views) {
            if (slot) {
                slot->detach();
            }
        }
        entry->views.clear();

        if (view) {
            auto slot = std::make_shared<ViewSlot>();
            replay = slot->attach(entry->viewSink.get(), view, impl_->relay());
            entry->views.append(slot);
        }
    }
    replaySnapshot(view, replay);
}

void LogHub::addWindowView(const QString &windowId, ILogView *view)
{
    if (!view) {
        return;
    }

    QVector<LogMessage> replay;
    {
        QMutexLocker lock(&impl_->mutex);
        const auto it = impl_->windows.find(windowId);
        if (it == impl_->windows.end()) {
            return;
        }
        const auto &entry = it.value();
        for (const auto &slot : entry->views) {
            if (slot && slot->view() == view) {
                return; // 已经绑定过
            }
        }

        auto slot = std::make_shared<ViewSlot>();
        replay = slot->attach(entry->viewSink.get(), view, impl_->relay());
        entry->views.append(slot);
    }
    replaySnapshot(view, replay);
}

void LogHub::removeWindowView(const QString &windowId, ILogView *view)
{
    QMutexLocker lock(&impl_->mutex);
    const auto it = impl_->windows.find(windowId);
    if (it == impl_->windows.end()) {
        return;
    }
    const auto &entry = it.value();
    for (int i = 0; i < static_cast<int>(entry->views.size()); ++i) {
        if (entry->views.at(i) && entry->views.at(i)->view() == view) {
            entry->views.at(i)->detach();
            entry->views.removeAt(i);
            return;
        }
    }
}

void LogHub::destroyWindowLogger(const QString &windowId)
{
    QString error;
    if (!tryDestroyWindowLogger(windowId, &error) && !error.isEmpty()) {
        qWarning().noquote() << "qtlog: 销毁窗口日志通道" << windowId << "失败：" << error;
    }
}

bool LogHub::tryDestroyWindowLogger(const QString &windowId, QString *error)
{
    if (error) {
        error->clear();
    }
    if (windowId == kAllWindowId) {
        if (error) {
            *error = QStringLiteral("ALL 是根通道，不能单独销毁；退出请使用 shutdown()");
        }
        return false;
    }

    std::shared_ptr<WindowEntry> entry;
    {
        QMutexLocker lock(&impl_->mutex);
        const auto it = impl_->windows.find(windowId);
        if (it == impl_->windows.end()) {
            if (error) {
                *error = QStringLiteral("未找到日志通道：%1").arg(windowId);
            }
            return false;
        }
        entry = it.value();
        if (!entry->children.isEmpty()) {
            if (error) {
                QStringList childIds;
                for (const QString &child : entry->children) {
                    childIds.append(child);
                }
                *error = QStringLiteral("通道 %1 仍有子通道（%2），不能销毁；请先释放子通道")
                             .arg(windowId, childIds.join(QStringLiteral(", ")));
            }
            return false;
        }
        impl_->removeChildLocked(entry->parentId, windowId);
        impl_->windows.erase(it);
    }

    retireEntry(entry);
    emit windowLoggerDestroyed(windowId);
    return true;
}

void LogHub::retireEntry(const std::shared_ptr<WindowEntry> &entry)
{
    if (!entry) {
        return;
    }

    if (entry->stable && entry->handle) {
        // 先让旧句柄失效（与在途同步写入互斥），再等待已接收的异步任务全部处理完。
        {
            std::lock_guard<std::mutex> lock(entry->handle->writeMutex);
            entry->handle->alive.store(false, std::memory_order_release);
        }
        entry->handle->waitDrained();
    }

    for (const auto &slot : entry->views) {
        if (slot) {
            slot->detach();
        }
    }
    entry->views.clear();
    if (entry->broadcast) {
        entry->broadcast->flush();
        spdlog::drop(entry->broadcast->name());
    }
    if (entry->local) {
        entry->local->flush();
        spdlog::drop(entry->local->name());
    }

    if (entry->stable && entry->handle) {
        // 释放旧句柄持有的 logger/sink 引用，确保销毁后立即重建同 ID 时只有一个写入器，
        // 旧文件句柄也随最后一个 sink 引用释放而关闭。
        std::lock_guard<std::mutex> lock(entry->handle->writeMutex);
        entry->handle->broadcast.reset();
        entry->handle->local.reset();
        entry->handle->asyncService.reset();
    }
    if (entry->stable) {
        entry->broadcast.reset();
        entry->local.reset();
    }
}

bool LogHub::hasWindowLogger(const QString &windowId) const
{
    QMutexLocker lock(&impl_->mutex);
    if (windowId == kAllWindowId) {
        return impl_->initialized;
    }
    return impl_->windows.contains(windowId);
}

WindowLogger LogHub::logger(const QString &id) const
{
    QMutexLocker lock(&impl_->mutex);
    if (!impl_->initialized) {
        return WindowLogger();
    }
    if (id == kAllWindowId) {
        if (impl_->allHandle) {
            return WindowLogger(impl_->allHandle, kAllWindowId, false);
        }
        return WindowLogger();
    }
    const auto it = impl_->windows.constFind(id);
    if (it != impl_->windows.constEnd() && it.value()) {
        return WindowLogger(it.value()->handle, id, false);
    }
    return WindowLogger();
}

QString LogHub::parentId(const QString &id) const
{
    QMutexLocker lock(&impl_->mutex);
    if (id == kAllWindowId) {
        return QString(); // 根没有父级
    }
    const auto it = impl_->windows.constFind(id);
    if (it != impl_->windows.constEnd() && it.value()) {
        return it.value()->parentId;
    }
    return QString();
}

QStringList LogHub::children(const QString &id) const
{
    QMutexLocker lock(&impl_->mutex);
    if (id == kAllWindowId) {
        QStringList list;
        for (const QString &child : impl_->rootChildren) {
            list.append(child);
        }
        return list;
    }
    const auto it = impl_->windows.constFind(id);
    if (it != impl_->windows.constEnd() && it.value()) {
        QStringList list;
        for (const QString &child : it.value()->children) {
            list.append(child);
        }
        return list;
    }
    return QStringList();
}

QStringList LogHub::windowIds() const
{
    QMutexLocker lock(&impl_->mutex);
    return impl_->windows.keys();
}

void LogHub::setWindowDisplayName(const QString &windowId, const QString &displayName)
{
    if (windowId.isEmpty()) {
        return;
    }

    QString error;
    // 稳定 ID 通道在内部强制走严格改名，保证失败时显示名/路径一致；旧通道保留兼容行为。
    if (!renameWindowLoggerInternal(windowId, displayName, false, &error) && !error.isEmpty()) {
        qWarning().noquote() << "qtlog: 改名失败：" << error;
    }
}

bool LogHub::renameWindowLogger(const QString &windowId,
                                const QString &displayName,
                                QString *error)
{
    return renameWindowLoggerInternal(windowId, displayName, true, error);
}

bool LogHub::renameWindowLoggerInternal(const QString &windowId,
                                        const QString &displayName,
                                        bool strict,
                                        QString *error)
{
    if (error) {
        error->clear();
    }
    auto fail = [error](const QString &message) {
        if (error) {
            *error = message;
        }
        return false;
    };

    if (windowId.isEmpty()) {
        return fail(QStringLiteral("日志通道 ID 不能为空"));
    }
    if (windowId == kAllWindowId) {
        return fail(QStringLiteral("ALL 是根通道，不支持改名"));
    }

    const QString effectiveName = displayName.isEmpty() ? windowId : displayName;
    const QString newBaseName = sanitizeForFileName(effectiveName, windowId);
    if (newBaseName.compare(kAllWindowId, Qt::CaseInsensitive) == 0) {
        return fail(QStringLiteral("显示名/文件基础名不能与总日志 ALL 冲突"));
    }

    QVector<QPointer<LogWindow>> refreshViews;
    {
        QMutexLocker lock(&impl_->mutex);
        const auto it = impl_->windows.find(windowId);
        if (it == impl_->windows.end()) {
            return fail(QStringLiteral("未找到日志通道：%1").arg(windowId));
        }
        const auto &entry = it.value();

        if (newBaseName != entry->baseName) {
            for (const auto &other : impl_->windows) {
                if (other->id == windowId) {
                    continue;
                }
                if (other->baseName.compare(newBaseName, Qt::CaseInsensitive) == 0) {
                    return fail(QStringLiteral("显示名 %1 与通道 %2 的日志文件名冲突")
                                    .arg(displayName, other->id));
                }
            }
            if (!entry->fileSink) {
                return fail(QStringLiteral("通道 %1 没有可改名的日志文件").arg(windowId));
            }
            if (strict || entry->stable) {
                QString renameError;
                if (!entry->fileSink->trySetBaseName(newBaseName, &renameError)) {
                    return fail(renameError);
                }
            } else {
                // 旧通道兼容行为：目标已存在时旧文件保留、新日志写入新名字文件。
                entry->fileSink->setBaseName(newBaseName);
            }
            entry->baseName = newBaseName;
        }

        entry->displayName = effectiveName;
        impl_->displayNames->setName(windowId, effectiveName == windowId ? QString() : effectiveName);

        if (auto *view = dynamic_cast<LogWindow *>(impl_->allView->view())) {
            refreshViews.append(QPointer<LogWindow>(view));
        }
        for (const auto &e : impl_->windows) {
            for (const auto &slot : e->views) {
                if (auto *view = slot ? dynamic_cast<LogWindow *>(slot->view()) : nullptr) {
                    refreshViews.append(QPointer<LogWindow>(view));
                }
            }
        }
    }

    // 不持中枢锁刷新已绑定的内置视图。
    for (const QPointer<LogWindow> &view : refreshViews) {
        if (view) {
            view->refreshSourceName(windowId, effectiveName);
        }
    }
    return true;
}

QString LogHub::windowDisplayName(const QString &windowId) const
{
    return impl_->displayNames->nameFor(windowId);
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
        fileOptionsFor(impl_->config, dir,
                       sanitizeForFileName(impl_->displayNames->nameFor(windowId), windowId)),
        detail::currentDate());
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
