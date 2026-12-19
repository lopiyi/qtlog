#include <qtlog/qtlog.h>
#include <qtlog/Testing.h>

#include <QApplication>
#include <QDate>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSet>
#include <QSignalSpy>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QVector>

#include <atomic>
#include <cstdio>
#include <functional>
#include <memory>
#include <thread>
#include <vector>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#endif

using namespace qtlog;

namespace {

QString readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return QString();
    }
    return QString::fromUtf8(file.readAll());
}

int countLines(const QString &path)
{
    return readFile(path).count(QLatin1Char('\n'));
}

QStringList logFiles(const QString &directory)
{
    return QDir(directory).entryList(QStringList() << QStringLiteral("*.log"),
                                     QDir::Files, QDir::Name);
}

bool waitFor(const std::function<bool()> &predicate, int timeoutMs = 5000)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (predicate()) {
            return true;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        QTest::qWait(5);
    }
    return predicate();
}

WindowLogger makeLogger(LogHub &hub,
                        const QString &id,
                        const QString &displayName,
                        const QString &parentId = QStringLiteral("ALL"),
                        LogLevel parentMinLevel = LogLevel::Trace,
                        ILogView *view = nullptr,
                        QString *error = nullptr)
{
    LoggerOptions options;
    options.id = id;
    options.displayName = displayName;
    options.parentId = parentId;
    options.parentMinLevel = parentMinLevel;
    options.view = view;
    return hub.getOrCreateLogger(options, error);
}

LoggerOptions optionsForExisting(const QString &id, const QString &displayName)
{
    LoggerOptions options;
    options.id = id;
    options.displayName = displayName;
    options.parentId = QStringLiteral("ALL");
    options.parentMinLevel = LogLevel::Trace;
    return options;
}

int appendChildMain()
{
    const QString directory = qEnvironmentVariable("QTLOG_CHILD_DIR");
    const QString id = qEnvironmentVariable("QTLOG_CHILD_ID");
    const QString display = qEnvironmentVariable("QTLOG_CHILD_DISPLAY");
    const QString marker = qEnvironmentVariable("QTLOG_CHILD_MARKER");

    LogHub &hub = LogHub::instance();
    LogConfig config;
    config.directory = directory;
    config.consoleEnabled = false;
    config.truncateOnStart = false;
    config.flushEachMessage = true;
    hub.configure(config);
    if (!hub.initialize()) {
        std::fprintf(stderr, "child: initialize failed\n");
        return 2;
    }
    QString error;
    WindowLogger flow = makeLogger(hub, QStringLiteral("flow"), QStringLiteral("流程总日志"),
                                   QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    if (!flow.isValid()) {
        std::fprintf(stderr, "child: flow: %s\n", qPrintable(error));
        return 3;
    }
    WindowLogger child = makeLogger(hub, id, display, QStringLiteral("flow"),
                                    LogLevel::Trace, nullptr, &error);
    if (!child.isValid()) {
        std::fprintf(stderr, "child: child: %s\n", qPrintable(error));
        return 4;
    }
    child.info(marker);
    hub.flushAll();
    hub.shutdown();
    return 0;
}

int consoleChildMain()
{
    const QString directory = qEnvironmentVariable("QTLOG_CHILD_DIR");
    const QString prefix = qEnvironmentVariable("QTLOG_CHILD_PREFIX");

    LogHub &hub = LogHub::instance();
    LogConfig config;
    config.directory = directory;
    config.consoleEnabled = true;
    config.consoleLevel = LogLevel::Trace;
    config.fileLevel = LogLevel::Trace;
    config.truncateOnStart = false;
    config.flushEachMessage = true;
    hub.configure(config);
    if (!hub.initialize()) {
        std::fprintf(stderr, "console child: initialize failed\n");
        return 2;
    }
    QString error;
    WindowLogger flow = makeLogger(hub, QStringLiteral("flow"), QStringLiteral("流程总日志"),
                                   QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    WindowLogger a = makeLogger(hub, QStringLiteral("flow.A"), QStringLiteral("流程_A"),
                                QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
    WindowLogger b = makeLogger(hub, QStringLiteral("flow.B"), QStringLiteral("流程_B"),
                                QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
    WindowLogger camera = makeLogger(hub, QStringLiteral("camera"), QStringLiteral("相机"),
                                     QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    if (!flow.isValid() || !a.isValid() || !b.isValid() || !camera.isValid()) {
        std::fprintf(stderr, "console child: create failed: %s\n", qPrintable(error));
        return 3;
    }
    a.info(prefix + QStringLiteral("_A_INFO"));
    b.info(prefix + QStringLiteral("_B_INFO"));
    a.local().info(prefix + QStringLiteral("_A_LOCAL"));
    b.local().info(prefix + QStringLiteral("_B_LOCAL"));
    flow.info(prefix + QStringLiteral("_FLOW_INFO"));
    flow.local().info(prefix + QStringLiteral("_FLOW_LOCAL"));
    hub.allLogger().info(prefix + QStringLiteral("_ALL_INFO"));
    hub.flushAll();
    hub.shutdown();
    return 0;
}

QString p0Marker(const QString &prefix, int channel, int index)
{
    return QStringLiteral("%1_C%2_%3_END").arg(prefix).arg(channel).arg(index);
}

int p0SaturationChildMain()
{
    const QString directory = qEnvironmentVariable("QTLOG_CHILD_DIR");
    const QString prefix = qEnvironmentVariable("QTLOG_CHILD_PREFIX");
    const int capacity = qMax(1, qEnvironmentVariableIntValue("QTLOG_CHILD_CAPACITY"));
    const int consumers = qMax(1, qEnvironmentVariableIntValue("QTLOG_CHILD_CONSUMERS"));

    LogHub &hub = LogHub::instance();
    LogConfig config;
    config.directory = directory;
    config.consoleEnabled = false;
    config.truncateOnStart = false;
    config.asyncLogging = true;
    config.asyncQueueSize = capacity;
    config.asyncThreadCount = consumers;
    config.flushEachMessage = false;
    hub.configure(config);
    if (!hub.initialize()) {
        std::fprintf(stderr, "p0 child: initialize failed\n");
        return 2;
    }

    QString error;
    QVector<WindowLogger> channels;
    channels.reserve(6);
    for (int i = 0; i < 6; ++i) {
        WindowLogger channel = makeLogger(hub, QStringLiteral("res.%1").arg(i),
                                          QStringLiteral("ResCh%1").arg(i),
                                          QStringLiteral("ALL"), LogLevel::Trace, nullptr,
                                          &error);
        if (!channel.isValid()) {
            std::fprintf(stderr, "p0 child: create failed: %s\n", qPrintable(error));
            return 3;
        }
        channels.append(channel);
    }

    std::atomic<int> ready{0};
    std::atomic<bool> go{false};
    std::vector<std::thread> producers;
    for (int i = 0; i < 6; ++i) {
        WindowLogger handle = channels.at(i);
        producers.emplace_back([&, i, handle]() {
            ready.fetch_add(1, std::memory_order_release);
            while (!go.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            for (int j = 0; j < 500; ++j) {
                handle.info(p0Marker(prefix, i, j));
            }
        });
    }
    while (ready.load(std::memory_order_acquire) < 6) {
        std::this_thread::yield();
    }
    go.store(true, std::memory_order_release);
    for (std::thread &thread : producers) {
        thread.join();
    }
    hub.flushAll();
    hub.shutdown();
    return 0;
}

int p1ConsoleChildMain()
{
    const QString directory = qEnvironmentVariable("QTLOG_CHILD_DIR");
    const QString prefix = qEnvironmentVariable("QTLOG_CHILD_PREFIX");
    const bool asyncMode = qEnvironmentVariableIntValue("QTLOG_CHILD_ASYNC") != 0;

    LogHub &hub = LogHub::instance();
    LogConfig config;
    config.directory = directory;
    config.consoleEnabled = true;
    config.consoleLevel = LogLevel::Off;
    config.fileLevel = LogLevel::Trace;
    config.viewLevel = LogLevel::Trace;
    config.truncateOnStart = false;
    config.asyncLogging = asyncMode;
    config.asyncQueueSize = 64;
    config.asyncThreadCount = 1;
    config.flushEachMessage = true;
    hub.configure(config);
    if (!hub.initialize()) {
        std::fprintf(stderr, "p1 console child: initialize failed\n");
        return 2;
    }

    QString error;
    WindowLogger flow = makeLogger(hub, QStringLiteral("flow"), QStringLiteral("流程总日志"),
                                   QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    WindowLogger a = makeLogger(hub, QStringLiteral("flow.A"), QStringLiteral("流程_A"),
                                QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
    if (!flow.isValid() || !a.isValid()) {
        std::fprintf(stderr, "p1 console child: create failed: %s\n", qPrintable(error));
        return 3;
    }

    a.info(prefix + QStringLiteral("_OFF_INFO"));
    a.warn(prefix + QStringLiteral("_OFF_WARN"));
    a.local().info(prefix + QStringLiteral("_OFF_LOCAL_INFO"));
    a.local().warn(prefix + QStringLiteral("_OFF_LOCAL_WARN"));

    // 异步模式下先等这 4 条已落到文件（说明已处理完），再改控制台门槛；
    // 避免把“修改前入队、修改后才处理”的消息混进本次控制台门槛验证。
    const QString aPath = hub.logFilePath(QStringLiteral("flow.A"));
    if (!waitFor([&]() {
            const QString text = readFile(aPath);
            return text.contains(prefix + QStringLiteral("_OFF_INFO"))
                   && text.contains(prefix + QStringLiteral("_OFF_WARN"))
                   && text.contains(prefix + QStringLiteral("_OFF_LOCAL_INFO"))
                   && text.contains(prefix + QStringLiteral("_OFF_LOCAL_WARN"));
        }, 5000)) {
        std::fprintf(stderr, "p1 console child: OFF messages were not processed in time\n");
        return 4;
    }

    hub.setConsoleLevel(LogLevel::Warn);

    a.info(prefix + QStringLiteral("_ON_INFO"));
    a.warn(prefix + QStringLiteral("_ON_WARN"));
    a.local().info(prefix + QStringLiteral("_ON_LOCAL_INFO"));
    a.local().warn(prefix + QStringLiteral("_ON_LOCAL_WARN"));
    hub.allLogger().info(prefix + QStringLiteral("_ALL_INFO"));
    hub.allLogger().warn(prefix + QStringLiteral("_ALL_WARN"));

    hub.flushAll();
    hub.shutdown();
    return 0;
}

QString currentUserPrincipal()
{
    QProcess process;
    process.start(QStringLiteral("whoami"),
                  QStringList() << QStringLiteral("/user") << QStringLiteral("/fo")
                                << QStringLiteral("csv") << QStringLiteral("/nh"));
    if (process.waitForStarted(3000) && process.waitForFinished(5000)
        && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0) {
        const QString line = QString::fromLocal8Bit(process.readAllStandardOutput()).trimmed();
        const QStringList fields = line.split(QLatin1Char(','));
        if (!fields.isEmpty()) {
            QString sid = fields.last().trimmed();
            sid.remove(QLatin1Char('"'));
            if (sid.startsWith(QLatin1String("S-"))) {
                return QStringLiteral("*") + sid;
            }
        }
    }
    return qEnvironmentVariable("USERNAME");
}

int runIcacls(const QStringList &arguments, QString *output = nullptr)
{
    QProcess process;
    process.start(QStringLiteral("icacls"), arguments);
    if (!process.waitForStarted(3000)) {
        return -1;
    }
    if (!process.waitForFinished(10000)) {
        process.kill();
        process.waitForFinished(3000);
        return -2;
    }
    if (output) {
        *output = QString::fromLocal8Bit(process.readAllStandardOutput())
                  + QString::fromLocal8Bit(process.readAllStandardError());
    }
    return process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -3;
}

struct AclDenyGuard {
    QString path;
    QString principal;
    bool active = false;

    ~AclDenyGuard() { restore(); }

    void restore()
    {
        if (active && !path.isEmpty() && !principal.isEmpty()) {
            runIcacls(QStringList() << path << QStringLiteral("/remove:d") << principal);
            active = false;
        }
    }
};

} // namespace

class RecordingView : public QObject, public ILogView {
public:
    using QObject::QObject;

    void appendMessage(const LogMessage &message) override
    {
        messages.append(message);
        appendThreads.append(QThread::currentThread());
    }

    void clearView() override
    {
        messages.clear();
        appendThreads.clear();
    }

    void setViewMinLevel(LogLevel) override {}

    int countText(const QString &text) const
    {
        int count = 0;
        for (const LogMessage &message : messages) {
            if (message.text == text) {
                ++count;
            }
        }
        return count;
    }

    QVector<LogMessage> messages;
    QVector<QThread *> appendThreads;
};

class MultiLevelTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void t01_legacyApi();
    void t02_deliveryMatrix();
    void t03_deepHierarchy();
    void t04_parentThresholdsAndFilters();
    void t05_getOrCreateReuse();
    void t06_viewsAndReplay();
    void t07_reloadAndCrossProcessAppend();
    void t08_namesAndSafeRename();
    void t09_invalidOperations();
    void t10_lifecycleConcurrency();
    void t11_rotationAndDateSwitch();
    void t12_concurrentSyncAsync();
    void t13_asyncQueueSaturation();
    void t14_filterForwarding();
    void t15_runtimeFilterChanges();
    void t16_consoleFiltering();
    void t17_crossMidnightRollover();
    void t18_realAclDenial();

private:
    bool reinitHub(const LogConfig &config);
    LogConfig defaultConfig() const;
    QString directory() const;

    std::unique_ptr<QTemporaryDir> temp_;
};

LogConfig MultiLevelTests::defaultConfig() const
{
    LogConfig config;
    config.consoleEnabled = false;
    config.truncateOnStart = false;
    config.dateInFileName = true;
    config.maxFileSize = 8 * 1024 * 1024;
    config.maxFileLines = 0;
    config.maxHistoryFiles = 5;
    config.flushEachMessage = true;
    config.asyncLogging = false;
    config.fileLevel = LogLevel::Trace;
    config.viewLevel = LogLevel::Trace;
    config.consoleLevel = LogLevel::Trace;
    config.replayBufferSize = 200;
    config.maxViewMessages = 1000;
    return config;
}

QString MultiLevelTests::directory() const
{
    return temp_ ? temp_->path() : QString();
}

bool MultiLevelTests::reinitHub(const LogConfig &config)
{
    LogHub &hub = LogHub::instance();
    hub.shutdown();
    QCoreApplication::processEvents();

    temp_ = std::make_unique<QTemporaryDir>();
    if (!temp_->isValid()) {
        // 某些受限环境中系统临时目录不可写，退回测试可执行文件旁的可写目录。
        temp_ = std::make_unique<QTemporaryDir>(
            QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("qtlog-ml-XXXXXX")));
    }
    if (!temp_->isValid()) {
        qWarning().noquote() << "qtlog test: QTemporaryDir is not valid, tempPath ="
                             << QDir::tempPath();
        return false;
    }
    LogConfig actual = config;
    actual.directory = temp_->path();
    hub.configure(actual);
    const bool ok = hub.initialize();
    if (!ok) {
        qWarning().noquote() << "qtlog test: initialize failed, directory =" << actual.directory;
    }
    return ok;
}

void MultiLevelTests::initTestCase()
{
    qRegisterMetaType<qtlog::LogMessage>("qtlog::LogMessage");
}

void MultiLevelTests::init()
{
    testing::setCurrentDate(QDate()); // 每个用例都从真实系统日期开始
    QVERIFY(reinitHub(defaultConfig()));
}

void MultiLevelTests::cleanup()
{
    LogHub::instance().shutdown();
    QCoreApplication::processEvents();
    testing::setCurrentDate(QDate());
    temp_.reset();
}

void MultiLevelTests::t01_legacyApi()
{
    LogHub &hub = LogHub::instance();
    auto *view = new RecordingView;
    WindowLogger wlog = hub.createWindowLogger(view);
    QVERIFY(wlog.isValid());
    QVERIFY(!wlog.windowId().isEmpty());
    bool numeric = false;
    wlog.windowId().toULongLong(&numeric);
    QVERIFY(numeric);

    wlog.info(QStringLiteral("T01_BROADCAST"));
    wlog.local().info(QStringLiteral("T01_LOCAL"));
    QVERIFY(waitFor([&]() { return view->messages.size() >= 2; }, 2000));
    hub.flushAll();

    const QString own = readFile(hub.logFilePath(wlog.windowId()));
    QCOMPARE(own.count(QStringLiteral("T01_BROADCAST")), 1);
    QCOMPARE(own.count(QStringLiteral("T01_LOCAL")), 1);
    const QString all = readFile(hub.logFilePath(QStringLiteral("ALL")));
    QCOMPARE(all.count(QStringLiteral("T01_BROADCAST")), 1);
    QCOMPARE(all.count(QStringLiteral("T01_LOCAL")), 0);
    QCOMPARE(view->countText(QStringLiteral("T01_BROADCAST")), 1);
    QCOMPARE(view->countText(QStringLiteral("T01_LOCAL")), 1);

    // 兼容旧细节：local() 句柄的 setLevel 只调整专属 logger，不影响广播级别；flush 也只刷专属。
    wlog.local().setLevel(LogLevel::Error);
    wlog.local().info(QStringLiteral("T01_LOCAL_REJECTED"));
    wlog.info(QStringLiteral("T01_BROADCAST_AFTER_LOCAL_LEVEL"));
    wlog.local().flush();
    hub.flushAll();
    const QString ownAfter = readFile(hub.logFilePath(wlog.windowId()));
    QCOMPARE(ownAfter.count(QStringLiteral("T01_LOCAL_REJECTED")), 0);
    QCOMPARE(ownAfter.count(QStringLiteral("T01_BROADCAST_AFTER_LOCAL_LEVEL")), 1);
    QCOMPARE(readFile(hub.logFilePath(QStringLiteral("ALL")))
                 .count(QStringLiteral("T01_BROADCAST_AFTER_LOCAL_LEVEL")),
             1);
    wlog.local().setLevel(LogLevel::Trace);

    hub.destroyWindowLogger(wlog.windowId());
    QVERIFY(!hub.hasWindowLogger(wlog.windowId()));
    delete view;
}

void MultiLevelTests::t02_deliveryMatrix()
{
    LogHub &hub = LogHub::instance();
    const QString prefix = QStringLiteral("T02_%1").arg(QCoreApplication::applicationPid());
    const QString aInfo = prefix + QStringLiteral("_A_INFO");
    const QString bInfo = prefix + QStringLiteral("_B_INFO");
    const QString aLocal = prefix + QStringLiteral("_A_LOCAL");
    const QString bLocal = prefix + QStringLiteral("_B_LOCAL");
    const QString flowInfo = prefix + QStringLiteral("_FLOW_INFO");
    const QString flowLocal = prefix + QStringLiteral("_FLOW_LOCAL");
    const QString allInfo = prefix + QStringLiteral("_ALL_INFO");

    QString error;
    WindowLogger flow = makeLogger(hub, QStringLiteral("flow"), QStringLiteral("流程总日志"),
                                   QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    WindowLogger a = makeLogger(hub, QStringLiteral("flow.A"), QStringLiteral("流程_A"),
                                QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
    WindowLogger b = makeLogger(hub, QStringLiteral("flow.B"), QStringLiteral("流程_B"),
                                QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
    WindowLogger camera = makeLogger(hub, QStringLiteral("camera"), QStringLiteral("相机"),
                                     QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    QVERIFY2(flow.isValid() && a.isValid() && b.isValid() && camera.isValid(),
             qPrintable(error));

    a.info(aInfo);
    b.info(bInfo);
    a.local().info(aLocal);
    b.local().info(bLocal);
    flow.info(flowInfo);
    flow.local().info(flowLocal);
    hub.allLogger().info(allInfo);
    hub.flushAll();

    const QStringList markers{aInfo, bInfo, aLocal, bLocal, flowInfo, flowLocal, allInfo};
    auto expect = [&](const QString &id, const QVector<int> &counts) {
        const QString text = readFile(hub.logFilePath(id));
        for (int i = 0; i < markers.size(); ++i) {
            QCOMPARE(text.count(markers.at(i)), counts.at(i));
        }
    };
    expect(QStringLiteral("flow.A"), {1, 0, 1, 0, 0, 0, 0});
    expect(QStringLiteral("flow.B"), {0, 1, 0, 1, 0, 0, 0});
    expect(QStringLiteral("flow"), {1, 1, 0, 0, 1, 1, 0});
    expect(QStringLiteral("ALL"), {1, 1, 0, 0, 1, 0, 1});
    expect(QStringLiteral("camera"), {0, 0, 0, 0, 0, 0, 0});

    // 控制台单独用一个子进程（stdout 重定向到文件）核对：只有到达 ALL 的 4 条输出一次。
    const QString consoleDir = QDir(directory()).filePath(QStringLiteral("console"));
    QVERIFY(QDir().mkpath(consoleDir));
    const QString stdoutPath = QDir(directory()).filePath(QStringLiteral("console-stdout.txt"));
    const QString stderrPath = QDir(directory()).filePath(QStringLiteral("console-stderr.txt"));

    QProcess process;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
    env.insert(QStringLiteral("QTLOG_TEST_CHILD_MODE"), QStringLiteral("console"));
    env.insert(QStringLiteral("QTLOG_CHILD_DIR"), consoleDir);
    env.insert(QStringLiteral("QTLOG_CHILD_PREFIX"), prefix);
    process.setProcessEnvironment(env);
    process.setProgram(QCoreApplication::applicationFilePath());
    process.setStandardOutputFile(stdoutPath, QIODevice::Truncate);
    process.setStandardErrorFile(stderrPath, QIODevice::Truncate);
    process.start();
    QVERIFY(process.waitForStarted(5000));
    QVERIFY(process.waitForFinished(20000));
    QVERIFY2(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0,
             qPrintable(readFile(stderrPath)));

    const QString consoleText = readFile(stdoutPath);
    QCOMPARE(consoleText.count(aInfo), 1);
    QCOMPARE(consoleText.count(bInfo), 1);
    QCOMPARE(consoleText.count(aLocal), 0);
    QCOMPARE(consoleText.count(bLocal), 0);
    QCOMPARE(consoleText.count(flowInfo), 1);
    QCOMPARE(consoleText.count(flowLocal), 0);
    QCOMPARE(consoleText.count(allInfo), 1);
    int total = 0;
    for (const QString &marker : markers) {
        total += consoleText.count(marker);
    }
    QCOMPARE(total, 4);
}

void MultiLevelTests::t03_deepHierarchy()
{
    LogHub &hub = LogHub::instance();
    hub.setFilePattern(QStringLiteral("[%Y-%m-%d %H:%M:%S.%e] [%l] [%n] (%s:%#) [%!] %v"));

    QString error;
    WindowLogger flow = makeLogger(hub, QStringLiteral("flow"), QStringLiteral("流程总日志"),
                                   QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    WindowLogger a = makeLogger(hub, QStringLiteral("flow.A"), QStringLiteral("流程_A"),
                                QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
    WindowLogger c = makeLogger(hub, QStringLiteral("flow.A.C"), QStringLiteral("流程_C"),
                                QStringLiteral("flow.A"), LogLevel::Trace, nullptr, &error);
    WindowLogger camera = makeLogger(hub, QStringLiteral("camera"), QStringLiteral("相机"),
                                     QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    QVERIFY2(flow.isValid() && a.isValid() && c.isValid() && camera.isValid(), qPrintable(error));

    auto *allView = new RecordingView;
    auto *flowView = new RecordingView;
    auto *aView = new RecordingView;
    auto *cView = new RecordingView;
    hub.setAllLogView(allView);
    hub.addWindowView(QStringLiteral("flow"), flowView);
    hub.addWindowView(QStringLiteral("flow.A"), aView);
    hub.addWindowView(QStringLiteral("flow.A.C"), cView);

    const QString marker = QStringLiteral("T03_SAME_TEXT_TWICE");
    const int expectedLine = __LINE__ + 1;
    QTLOG_INFO(c, marker);
    QTLOG_INFO(c, marker);
    hub.flushAll();

    auto checkViews = [&](RecordingView *view) {
        QCOMPARE(view->messages.size(), 2);
        for (int index = 0; index < view->messages.size(); ++index) {
            const LogMessage &message = view->messages.at(index);
            QCOMPARE(message.text, marker);
            QCOMPARE(message.windowId, QStringLiteral("flow.A.C"));
            QCOMPARE(message.sourceName, QStringLiteral("流程_C"));
            QVERIFY(message.time.isValid());
            QVERIFY(message.threadId != 0);
            QVERIFY(message.sourceFile.endsWith(QStringLiteral("test_multilevel.cpp")));
            QCOMPARE(message.sourceLine, expectedLine + index);
            QCOMPARE(message.sourceFunction, QStringLiteral("t03_deepHierarchy"));
        }
    };
    QVERIFY(waitFor([&]() { return allView->messages.size() >= 2; }, 2000));
    checkViews(allView);
    checkViews(flowView);
    checkViews(aView);
    checkViews(cView);

    for (const QString &id : {QStringLiteral("flow.A.C"), QStringLiteral("flow.A"),
                              QStringLiteral("flow"), QStringLiteral("ALL")}) {
        const QString text = readFile(hub.logFilePath(id));
        QCOMPARE(text.count(marker), 2);
        QCOMPARE(text.count(QStringLiteral("[流程_C]")), 2);
        QVERIFY(text.contains(QStringLiteral("test_multilevel.cpp:%1").arg(expectedLine)));
        QVERIFY(text.contains(QStringLiteral("test_multilevel.cpp:%1").arg(expectedLine + 1)));
        QVERIFY(text.contains(QStringLiteral("[t03_deepHierarchy]")));
    }
    QCOMPARE(readFile(hub.logFilePath(QStringLiteral("camera"))).count(marker), 0);

    delete allView;
    delete flowView;
    delete aView;
    delete cView;
}

void MultiLevelTests::t04_parentThresholdsAndFilters()
{
    LogHub &hub = LogHub::instance();
    QString error;
    // A -> flow: Info；flow -> ALL: Warn；B -> flow: Trace；off -> flow: Off。
    WindowLogger flow = makeLogger(hub, QStringLiteral("flow"), QStringLiteral("流程总日志"),
                                   QStringLiteral("ALL"), LogLevel::Warn, nullptr, &error);
    WindowLogger a = makeLogger(hub, QStringLiteral("flow.A"), QStringLiteral("流程_A"),
                                QStringLiteral("flow"), LogLevel::Info, nullptr, &error);
    WindowLogger b = makeLogger(hub, QStringLiteral("flow.B"), QStringLiteral("流程_B"),
                                QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
    WindowLogger off = makeLogger(hub, QStringLiteral("flow.off"), QStringLiteral("流程_Off"),
                                  QStringLiteral("flow"), LogLevel::Off, nullptr, &error);
    WindowLogger v = makeLogger(hub, QStringLiteral("flow.v"), QStringLiteral("流程_View"),
                                QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
    QVERIFY2(flow.isValid() && a.isValid() && b.isValid() && off.isValid() && v.isValid(),
             qPrintable(error));

    const QStringList aMarkers{
        QStringLiteral("T04_A_TRACE"), QStringLiteral("T04_A_DEBUG"),
        QStringLiteral("T04_A_INFO"), QStringLiteral("T04_A_WARN"),
        QStringLiteral("T04_A_ERROR"), QStringLiteral("T04_A_CRITICAL")};
    a.trace(aMarkers.at(0));
    a.debug(aMarkers.at(1));
    a.info(aMarkers.at(2));
    a.warn(aMarkers.at(3));
    a.error(aMarkers.at(4));
    a.critical(aMarkers.at(5));

    const QStringList bMarkers{QStringLiteral("T04_B_TRACE"), QStringLiteral("T04_B_DEBUG"),
                               QStringLiteral("T04_B_INFO"), QStringLiteral("T04_B_WARN")};
    b.trace(bMarkers.at(0));
    b.debug(bMarkers.at(1));
    b.info(bMarkers.at(2));
    b.warn(bMarkers.at(3));

    off.warn(QStringLiteral("T04_OFF_WARN"));
    off.error(QStringLiteral("T04_OFF_ERROR"));
    hub.flushAll();

    const QString aFile = readFile(hub.logFilePath(QStringLiteral("flow.A")));
    for (const QString &marker : aMarkers) {
        QCOMPARE(aFile.count(marker), 1);
    }
    const QString flowFile = readFile(hub.logFilePath(QStringLiteral("flow")));
    QCOMPARE(flowFile.count(aMarkers.at(0)), 0);
    QCOMPARE(flowFile.count(aMarkers.at(1)), 0);
    QCOMPARE(flowFile.count(aMarkers.at(2)), 1);
    QCOMPARE(flowFile.count(aMarkers.at(3)), 1);
    QCOMPARE(flowFile.count(aMarkers.at(4)), 1);
    QCOMPARE(flowFile.count(aMarkers.at(5)), 1);
    for (const QString &marker : bMarkers) {
        QCOMPARE(flowFile.count(marker), 1); // B -> flow 为 Trace
    }
    QCOMPARE(flowFile.count(QStringLiteral("T04_OFF_WARN")), 0);
    QCOMPARE(flowFile.count(QStringLiteral("T04_OFF_ERROR")), 0);

    const QString allFile = readFile(hub.logFilePath(QStringLiteral("ALL")));
    QCOMPARE(allFile.count(aMarkers.at(0)), 0);
    QCOMPARE(allFile.count(aMarkers.at(1)), 0);
    QCOMPARE(allFile.count(aMarkers.at(2)), 0);
    QCOMPARE(allFile.count(aMarkers.at(3)), 1);
    QCOMPARE(allFile.count(aMarkers.at(4)), 1);
    QCOMPARE(allFile.count(aMarkers.at(5)), 1);
    QCOMPARE(allFile.count(bMarkers.at(0)), 0);
    QCOMPARE(allFile.count(bMarkers.at(1)), 0);
    QCOMPARE(allFile.count(bMarkers.at(2)), 0);
    QCOMPARE(allFile.count(bMarkers.at(3)), 1);
    QCOMPARE(allFile.count(QStringLiteral("T04_OFF_WARN")), 0);
    QCOMPARE(allFile.count(QStringLiteral("T04_OFF_ERROR")), 0);
    const QString offFile = readFile(hub.logFilePath(QStringLiteral("flow.off")));
    QCOMPARE(offFile.count(QStringLiteral("T04_OFF_WARN")), 1);
    QCOMPARE(offFile.count(QStringLiteral("T04_OFF_ERROR")), 1);

    // 视图门槛只影响视图，不影响文件。
    auto *view = new RecordingView;
    hub.setViewLevel(LogLevel::Warn);
    hub.addWindowView(QStringLiteral("flow.v"), view);
    v.info(QStringLiteral("T04_V_INFO"));
    v.warn(QStringLiteral("T04_V_WARN"));
    hub.flushAll();
    QVERIFY(waitFor([&]() { return view->messages.size() >= 1; }, 2000));
    const QString vFile = readFile(hub.logFilePath(QStringLiteral("flow.v")));
    QCOMPARE(vFile.count(QStringLiteral("T04_V_INFO")), 1);
    QCOMPARE(vFile.count(QStringLiteral("T04_V_WARN")), 1);
    QCOMPARE(view->countText(QStringLiteral("T04_V_INFO")), 0);
    QCOMPARE(view->countText(QStringLiteral("T04_V_WARN")), 1);
    hub.setViewLevel(LogLevel::Trace);
    delete view;

    // 祖先自身主动写日志时的 logger 级别，不能过滤下游来信。
    flow.setLevel(LogLevel::Error);
    a.info(QStringLiteral("T04_A_TO_FLOW_LEVEL_ERR"));
    hub.flushAll();
    QCOMPARE(readFile(hub.logFilePath(QStringLiteral("flow")))
                 .count(QStringLiteral("T04_A_TO_FLOW_LEVEL_ERR")),
             1);
    QCOMPARE(readFile(hub.logFilePath(QStringLiteral("ALL")))
                 .count(QStringLiteral("T04_A_TO_FLOW_LEVEL_ERR")),
             0);
    flow.setLevel(LogLevel::Trace);
}

void MultiLevelTests::t05_getOrCreateReuse()
{
    LogHub &hub = LogHub::instance();
    QSignalSpy createdSpy(&hub, &LogHub::windowLoggerCreated);
    QSignalSpy destroyedSpy(&hub, &LogHub::windowLoggerDestroyed);

    LoggerOptions options;
    options.id = QStringLiteral("reuse");
    options.displayName = QStringLiteral("复用");
    options.parentId = QStringLiteral("ALL");
    QString error;
    WindowLogger first = hub.getOrCreateLogger(options, &error);
    QVERIFY2(first.isValid(), qPrintable(error));
    QCOMPARE(createdSpy.count(), 1);

    WindowLogger current = first;
    for (int i = 0; i < 100; ++i) {
        QString loopError;
        current = hub.getOrCreateLogger(options, &loopError);
        QVERIFY2(current.isValid(), qPrintable(loopError));
        QCOMPARE(current.windowId(), first.windowId());
        QCOMPARE(createdSpy.count(), 1);
        QCOMPARE(destroyedSpy.count(), 0);
    }
    QVERIFY(first.isValid());
    QVERIFY(current.isValid());

    for (int i = 0; i < 10; ++i) {
        first.info(QStringLiteral("T05_OLD_%1").arg(i));
        current.info(QStringLiteral("T05_NEW_%1").arg(i));
    }
    hub.flushAll();
    const QString ownPath = hub.logFilePath(QStringLiteral("reuse"));
    const QString text = readFile(ownPath);
    for (int i = 0; i < 10; ++i) {
        QCOMPARE(text.count(QStringLiteral("T05_OLD_%1").arg(i)), 1);
        QCOMPARE(text.count(QStringLiteral("T05_NEW_%1").arg(i)), 1);
    }

    const QStringList files = logFiles(hub.logDirectory());
    QCOMPARE(files.size(), 2);
    const QString date = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
    QVERIFY(files.contains(QStringLiteral("ALL_%1.log").arg(date)));
    QVERIFY(files.contains(QStringLiteral("复用_%1.log").arg(date)));
    QCOMPARE(createdSpy.count(), 1);
    QCOMPARE(destroyedSpy.count(), 0);
}

void MultiLevelTests::t06_viewsAndReplay()
{
    LogConfig config = defaultConfig();
    config.replayBufferSize = 3;
    QVERIFY(reinitHub(config));
    LogHub &hub = LogHub::instance();
    QString error;
    WindowLogger channel = makeLogger(hub, QStringLiteral("rv"), QStringLiteral("回放"),
                                      QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    QVERIFY2(channel.isValid(), qPrintable(error));

    for (int i = 1; i <= 5; ++i) {
        channel.info(QStringLiteral("T06_R%1").arg(i));
    }
    hub.flushAll();
    const QString path = hub.logFilePath(QStringLiteral("rv"));
    QCOMPARE(readFile(path).count(QStringLiteral("T06_R")), 5);

    auto *v1 = new RecordingView;
    auto *v2 = new RecordingView;
    hub.addWindowView(QStringLiteral("rv"), v1);
    hub.addWindowView(QStringLiteral("rv"), v2);
    QVERIFY(waitFor([&]() { return v1->messages.size() == 3 && v2->messages.size() == 3; }, 2000));
    for (RecordingView *view : {v1, v2}) {
        QCOMPARE(view->messages.at(0).text, QStringLiteral("T06_R3"));
        QCOMPARE(view->messages.at(1).text, QStringLiteral("T06_R4"));
        QCOMPARE(view->messages.at(2).text, QStringLiteral("T06_R5"));
    }
    hub.addWindowView(QStringLiteral("rv"), v1); // 重复绑定
    QTest::qWait(20);
    QCOMPARE(v1->messages.size(), 3);
    QCOMPARE(readFile(path).count(QStringLiteral("T06_R")), 5); // 回放不落盘

    hub.removeWindowView(QStringLiteral("rv"), v1);
    auto *v3 = new RecordingView;
    hub.addWindowView(QStringLiteral("rv"), v3);
    QVERIFY(waitFor([&]() { return v3->messages.size() == 3; }, 2000));
    QCOMPARE(v3->messages.at(0).text, QStringLiteral("T06_R3"));

    delete v2; // QObject 视图销毁：槽自动断开，后续写入不能访问悬空指针
    QCoreApplication::processEvents();
    channel.info(QStringLiteral("T06_R6"));
    channel.info(QStringLiteral("T06_R7"));
    hub.flushAll();
    QVERIFY(waitFor([&]() { return v3->messages.size() == 5; }, 2000));
    QCOMPARE(v1->messages.size(), 3);
    QCOMPARE(v3->countText(QStringLiteral("T06_R6")), 1);
    QCOMPARE(v3->countText(QStringLiteral("T06_R7")), 1);
    QCOMPARE(readFile(path).count(QStringLiteral("T06_R")), 7);

    auto *v4 = new RecordingView;
    hub.addWindowView(QStringLiteral("rv"), v4);
    QVERIFY(waitFor([&]() { return v4->messages.size() == 3; }, 2000));
    QCOMPARE(v4->messages.at(0).text, QStringLiteral("T06_R5"));
    QCOMPARE(v4->messages.at(1).text, QStringLiteral("T06_R6"));
    QCOMPARE(v4->messages.at(2).text, QStringLiteral("T06_R7"));
    QCOMPARE(readFile(path).count(QStringLiteral("T06_R")), 7); // 再次回放仍不落盘

    delete v1;
    delete v3;
    delete v4;
}

void MultiLevelTests::t07_reloadAndCrossProcessAppend()
{
    LogHub &hub = LogHub::instance();
    QString error;
    WindowLogger flow = makeLogger(hub, QStringLiteral("flow"), QStringLiteral("流程总日志"),
                                   QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    WindowLogger item = makeLogger(hub, QStringLiteral("flow.A"),
                                   QStringLiteral("流程_定位项目_Dry在线检出_8a32bc16"),
                                   QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
    QVERIFY2(flow.isValid() && item.isValid(), qPrintable(error));

    item.info(QStringLiteral("T07_RELOAD_0_END"));
    const QStringList beforeReload = logFiles(directory());
    for (int i = 1; i <= 10; ++i) {
        QVERIFY2(hub.tryDestroyWindowLogger(QStringLiteral("flow.A"), &error),
                 qPrintable(error));
        QString loopError;
        item = makeLogger(hub, QStringLiteral("flow.A"),
                          QStringLiteral("流程_定位项目_Dry在线检出_8a32bc16"),
                          QStringLiteral("flow"), LogLevel::Trace, nullptr, &loopError);
        QVERIFY2(item.isValid(), qPrintable(loopError));
        item.info(QStringLiteral("T07_RELOAD_%1_END").arg(i));
    }
    hub.flushAll();
    const QStringList afterReload = logFiles(directory());
    QCOMPARE(afterReload, beforeReload);

    const QString itemPath = hub.logFilePath(QStringLiteral("flow.A"));
    QVERIFY(itemPath.contains(QStringLiteral("流程_定位项目_Dry在线检出_8a32bc16_")));
    QString reloadText = readFile(itemPath);
    for (int i = 0; i <= 10; ++i) {
        QCOMPARE(reloadText.count(QStringLiteral("T07_RELOAD_%1_END").arg(i)), 1);
    }

    // 顺序：父进程先关闭文件，再启动第二个进程写同一目录/稳定 ID。
    hub.shutdown();
    const QStringList beforeChild = logFiles(directory());
    const QString stdoutPath = QDir(directory()).filePath(QStringLiteral("append-child-out.txt"));
    const QString stderrPath = QDir(directory()).filePath(QStringLiteral("append-child-err.txt"));

    QProcess process;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
    env.insert(QStringLiteral("QTLOG_TEST_CHILD_MODE"), QStringLiteral("append"));
    env.insert(QStringLiteral("QTLOG_CHILD_DIR"), directory());
    env.insert(QStringLiteral("QTLOG_CHILD_ID"), QStringLiteral("flow.A"));
    env.insert(QStringLiteral("QTLOG_CHILD_DISPLAY"),
               QStringLiteral("流程_定位项目_Dry在线检出_8a32bc16"));
    env.insert(QStringLiteral("QTLOG_CHILD_MARKER"), QStringLiteral("T07_CHILD_PROCESS"));
    process.setProcessEnvironment(env);
    process.setProgram(QCoreApplication::applicationFilePath());
    process.setStandardOutputFile(stdoutPath, QIODevice::Truncate);
    process.setStandardErrorFile(stderrPath, QIODevice::Truncate);
    process.start();
    QVERIFY(process.waitForStarted(5000));
    QVERIFY(process.waitForFinished(20000));
    QVERIFY2(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0,
             qPrintable(readFile(stderrPath)));

    QCOMPARE(logFiles(directory()), beforeChild);
    reloadText = readFile(itemPath);
    QCOMPARE(reloadText.count(QStringLiteral("T07_CHILD_PROCESS")), 1);
    for (int i = 0; i <= 10; ++i) {
        QCOMPARE(reloadText.count(QStringLiteral("T07_RELOAD_%1_END").arg(i)), 1);
    }
}

void MultiLevelTests::t08_namesAndSafeRename()
{
    LogHub &hub = LogHub::instance();
    QString error;
    WindowLogger foo = makeLogger(hub, QStringLiteral("foo"), QStringLiteral("FooLog"),
                                  QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    WindowLogger bar = makeLogger(hub, QStringLiteral("bar"), QStringLiteral("BarLog"),
                                  QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    QVERIFY2(foo.isValid() && bar.isValid(), qPrintable(error));
    auto *fooView = new RecordingView;
    hub.addWindowView(QStringLiteral("foo"), fooView);
    foo.info(QStringLiteral("T08_FOO_BEFORE"));
    hub.flushAll();
    const QString oldFooPath = hub.logFilePath(QStringLiteral("foo"));

    QVERIFY2(hub.renameWindowLogger(QStringLiteral("foo"), QStringLiteral("NewFoo"), &error),
             qPrintable(error));
    const QString newFooPath = hub.logFilePath(QStringLiteral("foo"));
    QVERIFY(newFooPath != oldFooPath);
    QVERIFY(!QFileInfo::exists(oldFooPath));
    QVERIFY(QFileInfo::exists(newFooPath));
    QCOMPARE(hub.windowDisplayName(QStringLiteral("foo")), QStringLiteral("NewFoo"));
    QVERIFY(foo.isValid());
    foo.info(QStringLiteral("T08_FOO_AFTER"));
    hub.flushAll();
    QString text = readFile(newFooPath);
    QCOMPARE(text.count(QStringLiteral("T08_FOO_BEFORE")), 1);
    QCOMPARE(text.count(QStringLiteral("T08_FOO_AFTER")), 1);
    QVERIFY(waitFor([&]() {
        return fooView->countText(QStringLiteral("T08_FOO_AFTER")) == 1;
    }, 2000));
    QCOMPARE(fooView->messages.last().sourceName, QStringLiteral("NewFoo"));

    // 与其它通道基名大小写碰撞：拒绝，旧配置/旧文件不变。
    QVERIFY(!hub.renameWindowLogger(QStringLiteral("foo"), QStringLiteral("barlog"), &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(hub.windowDisplayName(QStringLiteral("foo")), QStringLiteral("NewFoo"));
    QCOMPARE(hub.logFilePath(QStringLiteral("foo")), newFooPath);
    foo.info(QStringLiteral("T08_FOO_AFTER_REJECT"));
    hub.flushAll();
    QCOMPARE(readFile(newFooPath).count(QStringLiteral("T08_FOO_AFTER_REJECT")), 1);
    QCOMPARE(readFile(hub.logFilePath(QStringLiteral("bar")))
                 .count(QStringLiteral("T08_FOO_AFTER_REJECT")),
             0);

    // 目标已有归属不明的文件：拒绝，不覆盖、不混写。
    const QString occupiedPath = QDir(directory()).filePath(
        QStringLiteral("occupied_%1.log").arg(QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"))));
    {
        QFile occupied(occupiedPath);
        QVERIFY(occupied.open(QIODevice::WriteOnly | QIODevice::Truncate));
        occupied.write("T08_OCCUPIED_CONTENT\n");
    }
    QVERIFY(!hub.renameWindowLogger(QStringLiteral("foo"), QStringLiteral("occupied"), &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(readFile(occupiedPath), QStringLiteral("T08_OCCUPIED_CONTENT\n"));
    QCOMPARE(hub.windowDisplayName(QStringLiteral("foo")), QStringLiteral("NewFoo"));
    QCOMPARE(hub.logFilePath(QStringLiteral("foo")), newFooPath);

    // 非法字符清洗成安全文件名。
    const QString illegalDisplay = QStringLiteral("流程/定位:测试*?");
    QVERIFY2(hub.renameWindowLogger(QStringLiteral("foo"), illegalDisplay, &error),
             qPrintable(error));
    const QString sanitizedPath = hub.logFilePath(QStringLiteral("foo"));
    const QString sanitizedFile = QFileInfo(sanitizedPath).fileName();
    QVERIFY(sanitizedFile.startsWith(QStringLiteral("流程_定位_测试__")));
    QVERIFY(!sanitizedFile.contains(QLatin1Char('/')));
    QVERIFY(QFileInfo::exists(sanitizedPath));
    QVERIFY(!QDir(directory()).exists(QStringLiteral("流程")));

    // 不同活动 ID 使用相同基名（不区分大小写）创建：拒绝。
    WindowLogger case1 = makeLogger(hub, QStringLiteral("case1"), QStringLiteral("CaseName"),
                                    QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    QVERIFY2(case1.isValid(), qPrintable(error));
    WindowLogger conflict = makeLogger(hub, QStringLiteral("case2"), QStringLiteral("casename"),
                                       QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    QVERIFY(!conflict.isValid());
    QVERIFY(!error.isEmpty());
    QVERIFY(!hub.hasWindowLogger(QStringLiteral("case2")));
    int caseFiles = 0;
    for (const QString &file : logFiles(directory())) {
        if (file.toCaseFolded().startsWith(QStringLiteral("casename_"))) {
            ++caseFiles;
        }
    }
    QCOMPARE(caseFiles, 1);

    // Windows 设备保留名、结尾点、空显示名回退。
    WindowLogger con = makeLogger(hub, QStringLiteral("con"), QStringLiteral("CON"),
                                  QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    WindowLogger condot = makeLogger(hub, QStringLiteral("condot"), QStringLiteral("CON.txt"),
                                     QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    WindowLogger com1 = makeLogger(hub, QStringLiteral("com1"), QStringLiteral("com1"),
                                   QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    WindowLogger trail = makeLogger(hub, QStringLiteral("trail"), QStringLiteral("Trail."),
                                    QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    WindowLogger blank = makeLogger(hub, QStringLiteral("blank.id"), QString(),
                                    QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    QVERIFY2(con.isValid() && condot.isValid() && com1.isValid()
                 && trail.isValid() && blank.isValid(),
             qPrintable(error));
    QVERIFY(QFileInfo(hub.logFilePath(QStringLiteral("con"))).fileName().startsWith(QStringLiteral("_CON")));
    QVERIFY(QFileInfo(hub.logFilePath(QStringLiteral("condot"))).fileName().startsWith(QStringLiteral("_CON.txt")));
    QVERIFY(QFileInfo(hub.logFilePath(QStringLiteral("com1"))).fileName().startsWith(QStringLiteral("_com1")));
    QVERIFY(QFileInfo(hub.logFilePath(QStringLiteral("trail"))).fileName().startsWith(QStringLiteral("Trail_")));
    QVERIFY(QFileInfo(hub.logFilePath(QStringLiteral("blank.id"))).fileName().startsWith(QStringLiteral("blank.id_")));
    WindowLogger dots = makeLogger(hub, QStringLiteral("dots"), QStringLiteral("..."),
                                   QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    QVERIFY2(dots.isValid(), qPrintable(error));
    QVERIFY(QFileInfo(hub.logFilePath(QStringLiteral("dots"))).fileName().startsWith(QStringLiteral("dots_")));
    WindowLogger allDisplay = makeLogger(hub, QStringLiteral("allname"), QStringLiteral("ALL"),
                                         QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    QVERIFY(!allDisplay.isValid());
    QVERIFY(!error.isEmpty());
    QVERIFY(!hub.hasWindowLogger(QStringLiteral("allname")));

    // 模拟目标/旧文件被占用导致改名失败：旧路径保持可写，显示名与路径不变。
    WindowLogger fail = makeLogger(hub, QStringLiteral("fail"), QStringLiteral("FailOld"),
                                   QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    QVERIFY2(fail.isValid(), qPrintable(error));
    fail.info(QStringLiteral("T08_FAIL_BEFORE"));
    hub.flushAll();
    const QString failOldPath = hub.logFilePath(QStringLiteral("fail"));
    bool renameFailed = false;
    bool displayKept = false;
    bool pathKept = false;
    bool afterWritten = false;
#ifdef _WIN32
    HANDLE lock = CreateFileW(reinterpret_cast<LPCWSTR>(failOldPath.utf16()),
                              GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    QVERIFY2(lock != INVALID_HANDLE_VALUE,
             qPrintable(QStringLiteral("CreateFileW failed: %1, path=%2")
                            .arg(GetLastError()).arg(failOldPath)));
    QString renameError;
    renameFailed = !hub.renameWindowLogger(QStringLiteral("fail"), QStringLiteral("FailNew"),
                                           &renameError) && !renameError.isEmpty();
    displayKept = hub.windowDisplayName(QStringLiteral("fail")) == QStringLiteral("FailOld");
    pathKept = hub.logFilePath(QStringLiteral("fail")) == failOldPath;
    CloseHandle(lock);
    fail.info(QStringLiteral("T08_FAIL_AFTER"));
    hub.flushAll();
    afterWritten = readFile(failOldPath).contains(QStringLiteral("T08_FAIL_AFTER"));
#else
    QSKIP("占用/权限失败路径仅在 Windows 上模拟");
#endif
    QVERIFY(renameFailed);
    QVERIFY(displayKept);
    QVERIFY(pathKept);
    QVERIFY(afterWritten);

    // 历史滚动文件在改名后保留旧名；当前活动文件同步改名。
    LogConfig historyConfig = defaultConfig();
    historyConfig.maxFileLines = 2;
    historyConfig.maxHistoryFiles = 5;
    QVERIFY(reinitHub(historyConfig));
    LogHub &h2 = LogHub::instance();
    WindowLogger hist = makeLogger(h2, QStringLiteral("hist"), QStringLiteral("HistOld"),
                                   QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    QVERIFY2(hist.isValid(), qPrintable(error));
    hist.info(QStringLiteral("T08_H1"));
    hist.info(QStringLiteral("T08_H2"));
    hist.info(QStringLiteral("T08_H3"));
    h2.flushAll();
    const QString date = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
    const QString oldArchive = QDir(directory()).filePath(
        QStringLiteral("HistOld_%1.1.log").arg(date));
    QVERIFY(QFileInfo::exists(oldArchive));
    QVERIFY2(h2.renameWindowLogger(QStringLiteral("hist"), QStringLiteral("HistNew"), &error),
             qPrintable(error));
    QVERIFY(QFileInfo::exists(oldArchive));
    QVERIFY(!QFileInfo::exists(QDir(directory()).filePath(
        QStringLiteral("HistNew_%1.1.log").arg(date))));
    const QString histNewPath = h2.logFilePath(QStringLiteral("hist"));
    QVERIFY(histNewPath.contains(QStringLiteral("HistNew_%1.log").arg(date)));
    hist.info(QStringLiteral("T08_H4"));
    h2.flushAll();
    const QString histText = readFile(histNewPath);
    QVERIFY(histText.contains(QStringLiteral("T08_H3")));
    QVERIFY(histText.contains(QStringLiteral("T08_H4")));
    QVERIFY(!histText.contains(QStringLiteral("T08_H1")));
    delete fooView;
}

void MultiLevelTests::t09_invalidOperations()
{
    LogHub &hub = LogHub::instance();
    QString error;

    QVERIFY(!makeLogger(hub, QString(), QStringLiteral("x"), QStringLiteral("ALL"),
                        LogLevel::Trace, nullptr, &error).isValid());
    QVERIFY(!error.isEmpty());
    QVERIFY(!makeLogger(hub, QStringLiteral("   "), QStringLiteral("x"), QStringLiteral("ALL"),
                        LogLevel::Trace, nullptr, &error).isValid());
    QVERIFY(!makeLogger(hub, QStringLiteral("ALL"), QString(), QStringLiteral("ALL"),
                        LogLevel::Trace, nullptr, &error).isValid());
    QVERIFY(!makeLogger(hub, QStringLiteral("all"), QString(), QStringLiteral("ALL"),
                        LogLevel::Trace, nullptr, &error).isValid());
    QVERIFY(!makeLogger(hub, QStringLiteral("x.local"), QString(), QStringLiteral("ALL"),
                        LogLevel::Trace, nullptr, &error).isValid());

    QVERIFY(!makeLogger(hub, QStringLiteral("orphan"), QStringLiteral("Orphan"),
                        QStringLiteral("missing.parent"), LogLevel::Trace, nullptr, &error).isValid());
    QVERIFY(!error.isEmpty());
    QVERIFY(!hub.hasWindowLogger(QStringLiteral("orphan")));
    QVERIFY(logFiles(directory()).isEmpty()
            || !logFiles(directory()).join(QStringLiteral(" ")).contains(QStringLiteral("Orphan")));

    QVERIFY(!makeLogger(hub, QStringLiteral("self"), QStringLiteral("Self"),
                        QStringLiteral("self"), LogLevel::Trace, nullptr, &error).isValid());
    QVERIFY(!hub.hasWindowLogger(QStringLiteral("self")));

    WindowLogger flow = makeLogger(hub, QStringLiteral("flow"), QStringLiteral("流程总日志"),
                                   QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    WindowLogger a = makeLogger(hub, QStringLiteral("flow.A"), QStringLiteral("流程_A"),
                                QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
    WindowLogger keep = makeLogger(hub, QStringLiteral("flow.keep"), QStringLiteral("流程_Keep"),
                                   QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
    QVERIFY2(flow.isValid() && a.isValid() && keep.isValid(), qPrintable(error));

    QCOMPARE(hub.parentId(QStringLiteral("flow")), QStringLiteral("ALL"));
    QCOMPARE(hub.parentId(QStringLiteral("flow.A")), QStringLiteral("flow"));
    QCOMPARE(hub.parentId(QStringLiteral("ALL")), QString());
    QCOMPARE(hub.parentId(QStringLiteral("unknown")), QString());
    QCOMPARE(hub.children(QStringLiteral("flow")),
             QStringList({QStringLiteral("flow.A"), QStringLiteral("flow.keep")}));
    QVERIFY(hub.children(QStringLiteral("flow.A")).isEmpty());
    QVERIFY(hub.children(QStringLiteral("ALL")).contains(QStringLiteral("flow")));
    QVERIFY(hub.children(QStringLiteral("unknown")).isEmpty());
    QVERIFY(hub.logger(QStringLiteral("flow")).isValid());
    QVERIFY(!hub.logger(QStringLiteral("unknown")).isValid());
    QVERIFY(hub.logger(QStringLiteral("ALL")).isValid());
    QVERIFY(hub.hasWindowLogger(QStringLiteral("ALL")));
    QVERIFY(!hub.hasWindowLogger(QStringLiteral("unknown")));

    // 有子通道时拒绝销毁，保留整棵树。
    QVERIFY(!hub.tryDestroyWindowLogger(QStringLiteral("flow"), &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(hub.hasWindowLogger(QStringLiteral("flow")));
    QVERIFY(!hub.tryDestroyWindowLogger(QStringLiteral("ALL"), &error));
    QVERIFY(hub.hasWindowLogger(QStringLiteral("ALL")));

    // 同 ID 改挂到后代/其它父级：拒绝，旧配置不变，不隐式销毁旧记录。
    LoggerOptions reparent = optionsForExisting(flow.windowId(), QStringLiteral("流程总日志"));
    reparent.parentId = QStringLiteral("flow.A");
    WindowLogger rejected = hub.getOrCreateLogger(reparent, &error);
    QVERIFY(!rejected.isValid());
    QVERIFY(!error.isEmpty());
    QCOMPARE(hub.parentId(QStringLiteral("flow")), QStringLiteral("ALL"));
    QVERIFY(flow.isValid());

    LoggerOptions changeKeep = optionsForExisting(QStringLiteral("flow.keep"), QStringLiteral("流程_Keep"));
    changeKeep.parentId = QStringLiteral("ALL");
    QVERIFY(!hub.getOrCreateLogger(changeKeep, &error).isValid());
    QCOMPARE(hub.parentId(QStringLiteral("flow.keep")), QStringLiteral("flow"));
    keep.info(QStringLiteral("T09_KEEP_ALIVE"));
    hub.flushAll();
    QCOMPARE(readFile(hub.logFilePath(QStringLiteral("flow.keep")))
                 .count(QStringLiteral("T09_KEEP_ALIVE")),
             1);

    // 叶到根正常释放。
    QVERIFY2(hub.tryDestroyWindowLogger(QStringLiteral("flow.keep"), &error), qPrintable(error));
    QVERIFY2(hub.tryDestroyWindowLogger(QStringLiteral("flow.A"), &error), qPrintable(error));
    QVERIFY2(hub.tryDestroyWindowLogger(QStringLiteral("flow"), &error), qPrintable(error));
    QVERIFY(!hub.hasWindowLogger(QStringLiteral("flow")));
    QVERIFY(!hub.logger(QStringLiteral("flow")).isValid());
    QVERIFY(hub.children(QStringLiteral("ALL")).isEmpty());

    // 旧数字通道与稳定 ID 共用命名空间：不得覆盖。
    WindowLogger legacy = hub.createWindowLogger(nullptr);
    QVERIFY(legacy.isValid());
    const QString legacyId = legacy.windowId();
    LoggerOptions occupy = optionsForExisting(legacyId, QStringLiteral("冲突"));
    QVERIFY(!hub.getOrCreateLogger(occupy, &error).isValid());
    QVERIFY(!error.isEmpty());
    QVERIFY(hub.hasWindowLogger(legacyId));
    legacy.info(QStringLiteral("T09_LEGACY_STILL_WORKS"));
    hub.flushAll();
    QCOMPARE(readFile(hub.logFilePath(legacyId)).count(QStringLiteral("T09_LEGACY_STILL_WORKS")), 1);
    hub.destroyWindowLogger(legacyId);
}

void MultiLevelTests::t10_lifecycleConcurrency()
{
    for (bool asyncMode : {false, true}) {
        LogConfig config = defaultConfig();
        config.asyncLogging = asyncMode;
        config.asyncQueueSize = 100000;
        config.asyncThreadCount = 2;
        config.flushEachMessage = true;
        QVERIFY(reinitHub(config));
        LogHub &hub = LogHub::instance();
        hub.setFilePattern(QStringLiteral("[%n] (%s:%#) [%!] %v"));

        QString error;
        WindowLogger flow = makeLogger(hub, QStringLiteral("flow"), QStringLiteral("流程总日志"),
                                       QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
        WindowLogger a = makeLogger(hub, QStringLiteral("flow.A"), QStringLiteral("流程_A"),
                                    QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
        WindowLogger b = makeLogger(hub, QStringLiteral("flow.B"), QStringLiteral("流程_B"),
                                    QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
        QVERIFY2(flow.isValid() && a.isValid() && b.isValid(), qPrintable(error));
        WindowLogger oldA = a;

        const QString prefix = QStringLiteral("T10_%1").arg(asyncMode ? QStringLiteral("ASYNC")
                                                                      : QStringLiteral("SYNC"));
        QVector<QString> markers;
        markers.reserve(400);
        for (int tid = 0; tid < 4; ++tid) {
            for (int i = 0; i < 100; ++i) {
                markers.append(QStringLiteral("%1_%2_%3_END").arg(prefix).arg(tid).arg(i));
            }
        }

        std::atomic<bool> go{false};
        std::vector<std::thread> threads;
        for (int tid = 0; tid < 4; ++tid) {
            threads.emplace_back([&, tid]() {
                WindowLogger handle = (tid < 2) ? a : b;
                while (!go.load()) {
                    std::this_thread::yield();
                }
                for (int i = 0; i < 100; ++i) {
                    handle.info(markers.at(tid * 100 + i));
                }
            });
        }
        go.store(true);
        for (std::thread &thread : threads) {
            thread.join();
        }

        const QString aPath = hub.logFilePath(QStringLiteral("flow.A"));
        const QString bPath = hub.logFilePath(QStringLiteral("flow.B"));
        const QString flowPath = hub.logFilePath(QStringLiteral("flow"));
        const QString allPath = hub.logFilePath(QStringLiteral("ALL"));

        QVERIFY2(hub.tryDestroyWindowLogger(QStringLiteral("flow.A"), &error), qPrintable(error));
        QVERIFY(!oldA.isValid());
        WindowLogger newA = makeLogger(hub, QStringLiteral("flow.A"), QStringLiteral("流程_A"),
                                       QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
        QVERIFY2(newA.isValid(), qPrintable(error));
        QCOMPARE(hub.logFilePath(QStringLiteral("flow.A")), aPath);

        oldA.info(QStringLiteral("T10_STALE_MARKER"));
        newA.info(QStringLiteral("T10_NEW_MARKER"));
        const int sourceLine = __LINE__ + 1;
        QTLOG_INFO(newA, QStringLiteral("T10_SOURCE_LOCATION"));
        b.info(QStringLiteral("T10_B_AFTER"));
        flow.info(QStringLiteral("T10_FLOW_AFTER"));

        hub.shutdown();

        const QString aText = readFile(aPath);
        const QString bText = readFile(bPath);
        const QString flowText = readFile(flowPath);
        const QString allText = readFile(allPath);
        for (int i = 0; i < markers.size(); ++i) {
            const QString &marker = markers.at(i);
            if (i < 200) {
                QCOMPARE(aText.count(marker), 1);
                QCOMPARE(bText.count(marker), 0);
            } else {
                QCOMPARE(bText.count(marker), 1);
                QCOMPARE(aText.count(marker), 0);
            }
            QCOMPARE(flowText.count(marker), 1);
            QCOMPARE(allText.count(marker), 1);
        }
        QCOMPARE(aText.count(QStringLiteral("T10_STALE_MARKER")), 0);
        QCOMPARE(flowText.count(QStringLiteral("T10_STALE_MARKER")), 0);
        QCOMPARE(allText.count(QStringLiteral("T10_STALE_MARKER")), 0);
        QCOMPARE(aText.count(QStringLiteral("T10_NEW_MARKER")), 1);
        QCOMPARE(flowText.count(QStringLiteral("T10_NEW_MARKER")), 1);
        QCOMPARE(allText.count(QStringLiteral("T10_NEW_MARKER")), 1);
        QVERIFY(aText.contains(QStringLiteral("T10_SOURCE_LOCATION")));
        QVERIFY(aText.contains(QStringLiteral("test_multilevel.cpp:%1").arg(sourceLine)));
        QVERIFY(aText.contains(QStringLiteral("[t10_lifecycleConcurrency]")));
        QCOMPARE(bText.count(QStringLiteral("T10_B_AFTER")), 1);
        QCOMPARE(flowText.count(QStringLiteral("T10_B_AFTER")), 1);
        QCOMPARE(allText.count(QStringLiteral("T10_B_AFTER")), 1);
        QCOMPARE(flowText.count(QStringLiteral("T10_FLOW_AFTER")), 1);
        QCOMPARE(allText.count(QStringLiteral("T10_FLOW_AFTER")), 1);
    }
}

void MultiLevelTests::t11_rotationAndDateSwitch()
{
    LogConfig config = defaultConfig();
    config.maxFileLines = 5;
    config.maxHistoryFiles = 2;
    QVERIFY(reinitHub(config));
    LogHub &hub = LogHub::instance();

    QString error;
    WindowLogger flow = makeLogger(hub, QStringLiteral("flow"), QStringLiteral("流程总日志"),
                                   QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    WindowLogger rot = makeLogger(hub, QStringLiteral("flow.rot"), QStringLiteral("Rot"),
                                  QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
    QVERIFY2(flow.isValid() && rot.isValid(), qPrintable(error));

    for (int i = 1; i <= 15; ++i) {
        rot.info(QStringLiteral("T11_ROT_%1").arg(i));
    }
    hub.flushAll();

    const QString date = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
    for (const QString &base : {QStringLiteral("Rot"), QStringLiteral("流程总日志"),
                                QStringLiteral("ALL")}) {
        const QStringList files = logFiles(directory()).filter(base + QLatin1Char('_'));
        QVERIFY2(files.contains(QStringLiteral("%1_%2.log").arg(base, date)), qPrintable(base));
        QVERIFY2(files.contains(QStringLiteral("%1_%2.1.log").arg(base, date)), qPrintable(base));
        QVERIFY2(files.contains(QStringLiteral("%1_%2.2.log").arg(base, date)), qPrintable(base));
        QVERIFY2(!files.contains(QStringLiteral("%1_%2.3.log").arg(base, date)), qPrintable(base));
        int lines = 0;
        for (const QString &name : files) {
            lines += countLines(QDir(directory()).filePath(name));
        }
        QCOMPARE(lines, 15); // 每级独立轮转，20 行上限保留 2 个历史
    }

    rot.info(QStringLiteral("T11_ROT_16"));
    hub.flushAll();
    {
        const QStringList files = logFiles(directory()).filter(QStringLiteral("Rot_"));
        int lines = 0;
        for (const QString &name : files) {
            lines += countLines(QDir(directory()).filePath(name));
        }
        QCOMPARE(lines, 11); // 第 16 条触发淘汰最旧历史
        QVERIFY(!files.contains(QStringLiteral("Rot_%1.3.log").arg(date)));
    }

    // 重载不额外产生未触发规则的归档。
    WindowLogger reload = makeLogger(hub, QStringLiteral("reload"), QStringLiteral("Reload"),
                                     QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    QVERIFY2(reload.isValid(), qPrintable(error));
    reload.info(QStringLiteral("T11_RELOAD_1"));
    reload.info(QStringLiteral("T11_RELOAD_2"));
    hub.flushAll();
    QCOMPARE(logFiles(directory()).filter(QStringLiteral("Reload")).size(), 1);
    QVERIFY2(hub.tryDestroyWindowLogger(QStringLiteral("reload"), &error), qPrintable(error));
    reload = makeLogger(hub, QStringLiteral("reload"), QStringLiteral("Reload"),
                        QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    QVERIFY2(reload.isValid(), qPrintable(error));
    reload.info(QStringLiteral("T11_RELOAD_3"));
    hub.flushAll();
    QCOMPARE(logFiles(directory()).filter(QStringLiteral("Reload")).size(), 1);
    QCOMPARE(readFile(hub.logFilePath(QStringLiteral("reload"))).count(QStringLiteral("T11_RELOAD_")), 3);

    // dateInFileName = false：同一基名持续追加，滚动/历史按无日期规则。
    LogConfig noDateConfig = defaultConfig();
    noDateConfig.dateInFileName = false;
    noDateConfig.maxFileLines = 3;
    noDateConfig.maxHistoryFiles = 2;
    QVERIFY(reinitHub(noDateConfig));
    LogHub &h2 = LogHub::instance();
    WindowLogger noDate = makeLogger(h2, QStringLiteral("nd"), QStringLiteral("NoDate"),
                                     QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    QVERIFY2(noDate.isValid(), qPrintable(error));
    for (int i = 1; i <= 7; ++i) {
        noDate.info(QStringLiteral("T11_ND_%1").arg(i));
    }
    h2.flushAll();
    const QString ndPath = h2.logFilePath(QStringLiteral("nd"));
    QCOMPARE(QFileInfo(ndPath).fileName(), QStringLiteral("NoDate.log"));
    const QStringList ndFiles = logFiles(directory()).filter(QStringLiteral("NoDate"));
    QVERIFY(ndFiles.contains(QStringLiteral("NoDate.log")));
    QVERIFY(ndFiles.contains(QStringLiteral("NoDate.1.log")));
    QVERIFY(ndFiles.contains(QStringLiteral("NoDate.2.log")));
    int ndLines = 0;
    for (const QString &name : ndFiles) {
        QVERIFY(!name.contains(QStringLiteral("202")));
        ndLines += countLines(QDir(directory()).filePath(name));
    }
    QCOMPARE(ndLines, 7);
}

void MultiLevelTests::t12_concurrentSyncAsync()
{
    for (bool asyncMode : {false, true}) {
        LogConfig config = defaultConfig();
        config.asyncLogging = asyncMode;
        config.asyncQueueSize = 100000;
        config.asyncThreadCount = 2;
        config.flushEachMessage = true;
        config.replayBufferSize = 1000;
        QVERIFY(reinitHub(config));
        LogHub &hub = LogHub::instance();

        QString error;
        WindowLogger flow = makeLogger(hub, QStringLiteral("flow"), QStringLiteral("流程总日志"),
                                       QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
        WindowLogger a = makeLogger(hub, QStringLiteral("flow.A"), QStringLiteral("流程_A"),
                                    QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
        WindowLogger b = makeLogger(hub, QStringLiteral("flow.B"), QStringLiteral("流程_B"),
                                    QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
        WindowLogger camera = makeLogger(hub, QStringLiteral("camera"), QStringLiteral("相机"),
                                         QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
        QVERIFY2(flow.isValid() && a.isValid() && b.isValid() && camera.isValid(),
                 qPrintable(error));

        const QString prefix = QStringLiteral("T12_%1").arg(asyncMode ? QStringLiteral("ASYNC")
                                                                      : QStringLiteral("SYNC"));
        QVector<QString> aMarkers;
        QVector<QString> bMarkers;
        for (int tid = 0; tid < 4; ++tid) {
            for (int i = 0; i < 100; ++i) {
                const QString marker = QStringLiteral("%1_T%2_%3_END").arg(prefix).arg(tid).arg(i);
                if (tid < 2) {
                    aMarkers.append(marker);
                } else {
                    bMarkers.append(marker);
                }
            }
        }
        QCOMPARE(aMarkers.size(), 200);
        QCOMPARE(bMarkers.size(), 200);

        auto *view = new RecordingView;
        const QThread *guiThread = QThread::currentThread();
        std::atomic<bool> go{false};
        std::vector<std::thread> threads;
        for (int tid = 0; tid < 4; ++tid) {
            threads.emplace_back([&, tid]() {
                WindowLogger handle = (tid < 2) ? a : b;
                while (!go.load()) {
                    std::this_thread::yield();
                }
                for (int i = 0; i < 100; ++i) {
                    handle.info(QStringLiteral("%1_T%2_%3_END").arg(prefix).arg(tid).arg(i));
                }
            });
        }
        go.store(true);
        for (int round = 0; round < 20; ++round) {
            hub.addWindowView(QStringLiteral("flow.A"), view);
            QCoreApplication::processEvents();
            QTest::qWait(1);
            hub.removeWindowView(QStringLiteral("flow.A"), view);
            hub.addWindowView(QStringLiteral("flow.B"), view);
            QCoreApplication::processEvents();
            QTest::qWait(1);
            hub.removeWindowView(QStringLiteral("flow.B"), view);
        }
        for (std::thread &thread : threads) {
            thread.join();
        }

        QVERIFY(!view->messages.isEmpty());
        for (QThread *thread : view->appendThreads) {
            QVERIFY(thread == guiThread);
        }
        delete view;

        const QString aPath = hub.logFilePath(QStringLiteral("flow.A"));
        const QString bPath = hub.logFilePath(QStringLiteral("flow.B"));
        const QString flowPath = hub.logFilePath(QStringLiteral("flow"));
        const QString allPath = hub.logFilePath(QStringLiteral("ALL"));
        const QString cameraPath = hub.logFilePath(QStringLiteral("camera"));

        hub.flushAll();
        const bool completed = waitFor([&]() {
            return readFile(aPath).count(prefix) == 200
                   && readFile(bPath).count(prefix) == 200
                   && readFile(flowPath).count(prefix) == 400
                   && readFile(allPath).count(prefix) == 400;
        }, 15000);
        QVERIFY2(completed, qPrintable(QStringLiteral("async=%1").arg(asyncMode)));
        hub.shutdown();

        const QString aText = readFile(aPath);
        const QString bText = readFile(bPath);
        const QString flowText = readFile(flowPath);
        const QString allText = readFile(allPath);
        const QString cameraText = readFile(cameraPath);
        QCOMPARE(aText.count(prefix), 200);
        QCOMPARE(bText.count(prefix), 200);
        QCOMPARE(flowText.count(prefix), 400);
        QCOMPARE(allText.count(prefix), 400);
        QCOMPARE(cameraText.count(prefix), 0);
        for (const QString &marker : aMarkers) {
            QCOMPARE(aText.count(marker), 1);
            QCOMPARE(flowText.count(marker), 1);
            QCOMPARE(allText.count(marker), 1);
            QCOMPARE(bText.count(marker), 0);
            QCOMPARE(cameraText.count(marker), 0);
        }
        for (const QString &marker : bMarkers) {
            QCOMPARE(bText.count(marker), 1);
            QCOMPARE(flowText.count(marker), 1);
            QCOMPARE(allText.count(marker), 1);
            QCOMPARE(aText.count(marker), 0);
            QCOMPARE(cameraText.count(marker), 0);
        }
    }
}

void MultiLevelTests::t13_asyncQueueSaturation()
{
    // 公开 API 端到端：容量 1 / 2 / 常规容量，单/多消费者，6 通道 × 500 条。
    // 每个组合用独立子进程 + 有界等待看门狗；死锁时杀掉子进程并失败，不卡住整个回归。
    for (int capacity : {1, 2, 8192}) {
        for (int consumers : {1, 2}) {
            const QString subdir = QDir(directory()).filePath(
                QStringLiteral("p0-cap%1-t%2").arg(capacity).arg(consumers));
            QVERIFY(QDir().mkpath(subdir));
            const QString prefix = QStringLiteral("P0_CAP%1_T%2").arg(capacity).arg(consumers);
            const QString stdoutPath = QDir(subdir).filePath(QStringLiteral("child-out.txt"));
            const QString stderrPath = QDir(subdir).filePath(QStringLiteral("child-err.txt"));

            QProcess process;
            QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
            env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
            env.insert(QStringLiteral("QTLOG_TEST_CHILD_MODE"), QStringLiteral("p0-saturation"));
            env.insert(QStringLiteral("QTLOG_CHILD_DIR"), subdir);
            env.insert(QStringLiteral("QTLOG_CHILD_PREFIX"), prefix);
            env.insert(QStringLiteral("QTLOG_CHILD_CAPACITY"), QString::number(capacity));
            env.insert(QStringLiteral("QTLOG_CHILD_CONSUMERS"), QString::number(consumers));
            process.setProcessEnvironment(env);
            process.setProgram(QCoreApplication::applicationFilePath());
            process.setStandardOutputFile(stdoutPath, QIODevice::Truncate);
            process.setStandardErrorFile(stderrPath, QIODevice::Truncate);
            process.start();
            QVERIFY(process.waitForStarted(5000));
            if (!process.waitForFinished(20000)) {
                process.kill();
                process.waitForFinished(5000);
                QFAIL(qPrintable(QStringLiteral("P0 child timeout: capacity=%1 consumers=%2")
                                     .arg(capacity).arg(consumers)));
            }
            QVERIFY2(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0,
                     qPrintable(QStringLiteral("capacity=%1 consumers=%2 exit=%3 stderr=%4")
                                    .arg(capacity).arg(consumers)
                                    .arg(process.exitCode()).arg(readFile(stderrPath))));

            const QString date = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
            auto parseMarkers = [&](const QString &path) {
                QSet<QString> markers;
                for (const QString &rawLine : readFile(path).split(QLatin1Char('\n'))) {
                    const QString line = rawLine.trimmed();
                    if (line.isEmpty()) {
                        continue;
                    }
                    const int at = line.indexOf(prefix);
                    if (at >= 0) {
                        markers.insert(line.mid(at));
                    }
                }
                return markers;
            };

            QSet<QString> expectedAll;
            QVector<QSet<QString>> expectedChannels(6);
            for (int channel = 0; channel < 6; ++channel) {
                for (int i = 0; i < 500; ++i) {
                    const QString marker = p0Marker(prefix, channel, i);
                    expectedAll.insert(marker);
                    expectedChannels[channel].insert(marker);
                }
            }

            const QString allPath = QDir(subdir).filePath(
                QStringLiteral("ALL_%1.log").arg(date));
            const QString allText = readFile(allPath);
            QCOMPARE(allText.count(prefix), 3000); // 无重复、无遗漏
            QCOMPARE(parseMarkers(allPath), expectedAll);

            for (int channel = 0; channel < 6; ++channel) {
                const QString path = QDir(subdir).filePath(
                    QStringLiteral("ResCh%1_%2.log").arg(channel).arg(date));
                const QString text = readFile(path);
                QCOMPARE(text.count(prefix), 500);
                QCOMPARE(parseMarkers(path), expectedChannels.at(channel));
            }
            QCOMPARE(logFiles(subdir).size(), 7);
        }
    }
}

void MultiLevelTests::t14_filterForwarding()
{
    // P1：文件/视图各自过滤；父级门槛通过后仍不得绕过目标 sink 的级别。
    for (bool asyncMode : {false, true}) {
        for (bool gateInfo : {false, true}) {
            for (int pair = 0; pair < 3; ++pair) {
                const LogLevel fileLevel = (pair == 2) ? LogLevel::Trace : LogLevel::Warn;
                const LogLevel viewLevel = (pair == 1) ? LogLevel::Trace : LogLevel::Warn;
                LogConfig config = defaultConfig();
                config.asyncLogging = asyncMode;
                config.asyncQueueSize = 100000;
                config.asyncThreadCount = 2;
                config.fileLevel = fileLevel;
                config.viewLevel = viewLevel;
                config.consoleEnabled = false;
                config.flushEachMessage = true;
                QVERIFY(reinitHub(config));
                LogHub &hub = LogHub::instance();

                QString error;
                WindowLogger flow = makeLogger(hub, QStringLiteral("flow"),
                                               QStringLiteral("流程总日志"),
                                               QStringLiteral("ALL"), LogLevel::Trace,
                                               nullptr, &error);
                WindowLogger a = makeLogger(hub, QStringLiteral("flow.A"),
                                            QStringLiteral("流程_A"),
                                            QStringLiteral("flow"),
                                            gateInfo ? LogLevel::Info : LogLevel::Trace,
                                            nullptr, &error);
                QVERIFY2(flow.isValid() && a.isValid(), qPrintable(error));

                const bool fileInfo = static_cast<int>(fileLevel)
                                      <= static_cast<int>(LogLevel::Info);
                const bool viewInfo = static_cast<int>(viewLevel)
                                      <= static_cast<int>(LogLevel::Info);
                const QString tag = QStringLiteral("P1_%1_%2_%3")
                                        .arg(asyncMode ? QStringLiteral("ASYNC")
                                                       : QStringLiteral("SYNC"))
                                        .arg(gateInfo ? QStringLiteral("GATEINFO")
                                                      : QStringLiteral("GATETRACE"))
                                        .arg(pair);
                const QString mInfo = tag + QStringLiteral("_INFO_END");
                const QString mWarn = tag + QStringLiteral("_WARN_END");
                const QString mLocalInfo = tag + QStringLiteral("_LOCAL_INFO_END");
                const QString mLocalWarn = tag + QStringLiteral("_LOCAL_WARN_END");

                auto *av = new RecordingView;
                auto *fv = new RecordingView;
                auto *tv = new RecordingView;
                hub.addWindowView(QStringLiteral("flow.A"), av);
                hub.addWindowView(QStringLiteral("flow"), fv);
                hub.setAllLogView(tv);

                const QString aPath = hub.logFilePath(QStringLiteral("flow.A"));
                const QString flowPath = hub.logFilePath(QStringLiteral("flow"));
                const QString allPath = hub.logFilePath(QStringLiteral("ALL"));

                a.info(mInfo);
                a.warn(mWarn);
                a.local().info(mLocalInfo);
                a.local().warn(mLocalWarn);
                hub.flushAll();

                const int expectedAViewSize = (viewInfo ? 2 : 0) + 2;
                const int expectedParentViewSize = viewInfo ? 2 : 1;
                QVERIFY2(waitFor([&]() {
                    return av->messages.size() == expectedAViewSize
                           && fv->messages.size() == expectedParentViewSize
                           && tv->messages.size() == expectedParentViewSize;
                }, 5000), qPrintable(tag));

                hub.shutdown(); // 异步完成屏障
                QCoreApplication::processEvents();

                const QString aText = readFile(aPath);
                const QString flowText = readFile(flowPath);
                const QString allText = readFile(allPath);
                const int fileInfoCount = fileInfo ? 1 : 0;
                QCOMPARE(aText.count(mInfo), fileInfoCount);
                QCOMPARE(flowText.count(mInfo), fileInfoCount);
                QCOMPARE(allText.count(mInfo), fileInfoCount);
                QCOMPARE(aText.count(mWarn), 1);
                QCOMPARE(flowText.count(mWarn), 1);
                QCOMPARE(allText.count(mWarn), 1);
                QCOMPARE(aText.count(mLocalInfo), fileInfoCount);
                QCOMPARE(flowText.count(mLocalInfo), 0);
                QCOMPARE(allText.count(mLocalInfo), 0);
                QCOMPARE(aText.count(mLocalWarn), 1);
                QCOMPARE(flowText.count(mLocalWarn), 0);
                QCOMPARE(allText.count(mLocalWarn), 0);

                const int viewInfoCount = viewInfo ? 1 : 0;
                QCOMPARE(av->countText(mInfo), viewInfoCount);
                QCOMPARE(av->countText(mWarn), 1);
                QCOMPARE(av->countText(mLocalInfo), viewInfoCount);
                QCOMPARE(av->countText(mLocalWarn), 1);
                QCOMPARE(fv->countText(mInfo), viewInfoCount);
                QCOMPARE(fv->countText(mWarn), 1);
                QCOMPARE(fv->countText(mLocalInfo), 0);
                QCOMPARE(fv->countText(mLocalWarn), 0);
                QCOMPARE(tv->countText(mInfo), viewInfoCount);
                QCOMPARE(tv->countText(mWarn), 1);
                QCOMPARE(tv->countText(mLocalInfo), 0);
                QCOMPARE(tv->countText(mLocalWarn), 0);

                delete av;
                delete fv;
                delete tv;
            }
        }
    }
}

void MultiLevelTests::t15_runtimeFilterChanges()
{
    for (bool asyncMode : {false, true}) {
        LogConfig config = defaultConfig();
        config.asyncLogging = asyncMode;
        config.asyncQueueSize = 100000;
        config.asyncThreadCount = 1; // 单消费者保证运行中步骤严格有序
        config.fileLevel = LogLevel::Trace;
        config.viewLevel = LogLevel::Trace;
        config.consoleEnabled = false;
        config.flushEachMessage = true;
        QVERIFY(reinitHub(config));
        LogHub &hub = LogHub::instance();

        QString error;
        WindowLogger flow = makeLogger(hub, QStringLiteral("flow"),
                                       QStringLiteral("流程总日志"),
                                       QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
        WindowLogger a = makeLogger(hub, QStringLiteral("flow.A"), QStringLiteral("流程_A"),
                                    QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
        QVERIFY2(flow.isValid() && a.isValid(), qPrintable(error));
        auto *av = new RecordingView;
        auto *fv = new RecordingView;
        auto *tv = new RecordingView;
        hub.addWindowView(QStringLiteral("flow.A"), av);
        hub.addWindowView(QStringLiteral("flow"), fv);
        hub.setAllLogView(tv);
        const QString aPath = hub.logFilePath(QStringLiteral("flow.A"));
        const QString flowPath = hub.logFilePath(QStringLiteral("flow"));
        const QString allPath = hub.logFilePath(QStringLiteral("ALL"));

        const QString tag = asyncMode ? QStringLiteral("P1RT_ASYNC") : QStringLiteral("P1RT_SYNC");
        const QString m1 = tag + QStringLiteral("_M1_END");
        const QString m2 = tag + QStringLiteral("_M2_END");
        const QString m3 = tag + QStringLiteral("_M3_END");
        const QString m3w = tag + QStringLiteral("_M3W_END");
        const QString m4 = tag + QStringLiteral("_M4_END");
        const QString m4w = tag + QStringLiteral("_M4W_END");
        const QString m5 = tag + QStringLiteral("_M5_END");

        auto waitEverywhere = [&](const QString &marker) {
            return waitFor([&]() {
                return readFile(aPath).contains(marker)
                       && readFile(flowPath).contains(marker)
                       && readFile(allPath).contains(marker)
                       && av->countText(marker) == 1
                       && fv->countText(marker) == 1
                       && tv->countText(marker) == 1;
            }, 5000);
        };
        auto waitViews = [&](const QString &marker) {
            return waitFor([&]() {
                return av->countText(marker) == 1
                       && fv->countText(marker) == 1
                       && tv->countText(marker) == 1;
            }, 5000);
        };
        auto waitFiles = [&](const QString &marker) {
            return waitFor([&]() {
                return readFile(aPath).contains(marker)
                       && readFile(flowPath).contains(marker)
                       && readFile(allPath).contains(marker);
            }, 5000);
        };

        // 初始 Trace/Trace：Info 同时进入文件和视图。
        a.info(m1);
        hub.flushAll();
        QVERIFY2(waitEverywhere(m1), qPrintable(tag + QStringLiteral(" step1")));

        // 运行时只提高文件门槛：文件过滤 Info，视图仍收到（沿允许的父级路径继续传播）。
        hub.setFileLevel(LogLevel::Warn);
        a.info(m2);
        hub.flushAll();
        QVERIFY2(waitViews(m2), qPrintable(tag + QStringLiteral(" step2")));
        QCOMPARE(readFile(aPath).count(m2), 0);
        QCOMPARE(readFile(flowPath).count(m2), 0);
        QCOMPARE(readFile(allPath).count(m2), 0);

        // 再提高视图门槛：Info 两边都不输出；Warn 仍正常上行。
        hub.setViewLevel(LogLevel::Warn);
        a.info(m3);
        a.warn(m3w);
        hub.flushAll();
        QVERIFY2(waitEverywhere(m3w), qPrintable(tag + QStringLiteral(" step3")));
        QCOMPARE(av->countText(m3), 0);
        QCOMPARE(fv->countText(m3), 0);
        QCOMPARE(tv->countText(m3), 0);
        QCOMPARE(readFile(aPath).count(m3), 0);
        QCOMPARE(readFile(flowPath).count(m3), 0);
        QCOMPARE(readFile(allPath).count(m3), 0);

        // 运行时恢复文件门槛：文件重新写入 Info，视图仍按 Warn 过滤。
        hub.setFileLevel(LogLevel::Trace);
        a.info(m4);
        a.warn(m4w);
        hub.flushAll();
        QVERIFY2(waitFiles(m4) && waitEverywhere(m4w),
                 qPrintable(tag + QStringLiteral(" step4")));
        QCOMPARE(av->countText(m4), 0);
        QCOMPARE(fv->countText(m4), 0);
        QCOMPARE(tv->countText(m4), 0);
        QCOMPARE(readFile(aPath).count(m4), 1);
        QCOMPARE(readFile(flowPath).count(m4), 1);
        QCOMPARE(readFile(allPath).count(m4), 1);

        // 运行时恢复视图门槛：Info 文件和视图都恢复。
        hub.setViewLevel(LogLevel::Trace);
        a.info(m5);
        hub.flushAll();
        QVERIFY2(waitEverywhere(m5), qPrintable(tag + QStringLiteral(" step5")));

        hub.shutdown();
        delete av;
        delete fv;
        delete tv;
    }
}

void MultiLevelTests::t16_consoleFiltering()
{
    // P1：控制台门槛为 Off 时完全静默；运行时改 Warn 后仅 Warn 输出；local 永不进控制台。
    for (int asyncMode = 0; asyncMode < 2; ++asyncMode) {
        const QString childDir = QDir(directory()).filePath(
            QStringLiteral("p1-console-%1").arg(asyncMode));
        QVERIFY(QDir().mkpath(childDir));
        const QString prefix = asyncMode ? QStringLiteral("P1CON_ASYNC")
                                         : QStringLiteral("P1CON_SYNC");
        const QString stdoutPath = QDir(directory()).filePath(
            QStringLiteral("p1-console-%1-out.txt").arg(asyncMode));
        const QString stderrPath = QDir(directory()).filePath(
            QStringLiteral("p1-console-%1-err.txt").arg(asyncMode));

        QProcess process;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        env.insert(QStringLiteral("QTLOG_TEST_CHILD_MODE"), QStringLiteral("p1-console"));
        env.insert(QStringLiteral("QTLOG_CHILD_DIR"), childDir);
        env.insert(QStringLiteral("QTLOG_CHILD_PREFIX"), prefix);
        env.insert(QStringLiteral("QTLOG_CHILD_ASYNC"), QString::number(asyncMode));
        process.setProcessEnvironment(env);
        process.setProgram(QCoreApplication::applicationFilePath());
        process.setStandardOutputFile(stdoutPath, QIODevice::Truncate);
        process.setStandardErrorFile(stderrPath, QIODevice::Truncate);
        process.start();
        QVERIFY(process.waitForStarted(5000));
        if (!process.waitForFinished(20000)) {
            process.kill();
            process.waitForFinished(5000);
            QFAIL(qPrintable(QStringLiteral("P1 console child timeout: async=%1").arg(asyncMode)));
        }
        QVERIFY2(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0,
                 qPrintable(QStringLiteral("async=%1 exit=%2 stderr=%3")
                                .arg(asyncMode).arg(process.exitCode())
                                .arg(readFile(stderrPath))));

        const QString consoleText = readFile(stdoutPath);
        QCOMPARE(consoleText.count(prefix + QStringLiteral("_OFF_INFO")), 0);
        QCOMPARE(consoleText.count(prefix + QStringLiteral("_OFF_WARN")), 0);
        QCOMPARE(consoleText.count(prefix + QStringLiteral("_OFF_LOCAL_INFO")), 0);
        QCOMPARE(consoleText.count(prefix + QStringLiteral("_OFF_LOCAL_WARN")), 0);
        QCOMPARE(consoleText.count(prefix + QStringLiteral("_ON_INFO")), 0);
        QCOMPARE(consoleText.count(prefix + QStringLiteral("_ON_WARN")), 1);
        QCOMPARE(consoleText.count(prefix + QStringLiteral("_ON_LOCAL_INFO")), 0);
        QCOMPARE(consoleText.count(prefix + QStringLiteral("_ON_LOCAL_WARN")), 0);
        QCOMPARE(consoleText.count(prefix + QStringLiteral("_ALL_INFO")), 0);
        QCOMPARE(consoleText.count(prefix + QStringLiteral("_ALL_WARN")), 1);
    }
}

void MultiLevelTests::t17_crossMidnightRollover()
{
    // 用库内可注入日期确定性地驱动真实的“运行中跨日”分支（不修改系统时钟）。
    const QDate day1(2027, 1, 31);
    const QDate day2 = day1.addDays(1);
    const QString d1 = day1.toString(QStringLiteral("yyyy-MM-dd"));
    const QString d2 = day2.toString(QStringLiteral("yyyy-MM-dd"));
    testing::setCurrentDate(day1);

    LogConfig config = defaultConfig();
    config.dateInFileName = true;
    config.maxFileLines = 0;
    config.maxHistoryFiles = 5;
    QVERIFY(reinitHub(config));
    LogHub &hub = LogHub::instance();
    QString error;
    WindowLogger flow = makeLogger(hub, QStringLiteral("flow"), QStringLiteral("流程总日志"),
                                   QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    WindowLogger a = makeLogger(hub, QStringLiteral("flow.A"), QStringLiteral("流程_A"),
                                QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
    QVERIFY2(flow.isValid() && a.isValid(), qPrintable(error));

    const QString m1 = QStringLiteral("T17_D1_BROADCAST_END");
    const QString m2 = QStringLiteral("T17_D2_BROADCAST_END");
    a.info(m1);
    hub.flushAll();

    const QString aD1 = hub.logFilePath(QStringLiteral("flow.A"));
    const QString flowD1 = hub.logFilePath(QStringLiteral("flow"));
    const QString allD1 = hub.logFilePath(QStringLiteral("ALL"));
    QVERIFY(QFileInfo(aD1).fileName().endsWith(QStringLiteral("_%1.log").arg(d1)));
    QVERIFY(QFileInfo(flowD1).fileName().endsWith(QStringLiteral("_%1.log").arg(d1)));
    QVERIFY(QFileInfo(allD1).fileName().endsWith(QStringLiteral("_%1.log").arg(d1)));
    QVERIFY(readFile(aD1).contains(m1));
    QVERIFY(readFile(flowD1).contains(m1));
    QVERIFY(readFile(allD1).contains(m1));

    // 模拟跨过午夜：下一次写入时每个层级都应切到新日期文件，旧文件保留。
    testing::setCurrentDate(day2);
    a.info(m2);
    hub.flushAll();

    const QString aD2 = hub.logFilePath(QStringLiteral("flow.A"));
    const QString flowD2 = hub.logFilePath(QStringLiteral("flow"));
    const QString allD2 = hub.logFilePath(QStringLiteral("ALL"));
    QVERIFY(aD2 != aD1);
    QVERIFY(flowD2 != flowD1);
    QVERIFY(allD2 != allD1);
    QVERIFY(QFileInfo(aD2).fileName().endsWith(QStringLiteral("_%1.log").arg(d2)));
    QVERIFY(QFileInfo(flowD2).fileName().endsWith(QStringLiteral("_%1.log").arg(d2)));
    QVERIFY(QFileInfo(allD2).fileName().endsWith(QStringLiteral("_%1.log").arg(d2)));
    QVERIFY(QFileInfo::exists(aD1));
    QVERIFY(QFileInfo::exists(flowD1));
    QVERIFY(QFileInfo::exists(allD1));
    QVERIFY(readFile(aD1).contains(m1));
    QVERIFY(!readFile(aD1).contains(m2));
    QVERIFY(readFile(flowD1).contains(m1));
    QVERIFY(!readFile(flowD1).contains(m2));
    QVERIFY(readFile(allD1).contains(m1));
    QVERIFY(!readFile(allD1).contains(m2));
    QVERIFY(readFile(aD2).contains(m2));
    QVERIFY(!readFile(aD2).contains(m1));
    QVERIFY(readFile(flowD2).contains(m2));
    QVERIFY(!readFile(flowD2).contains(m1));
    QVERIFY(readFile(allD2).contains(m2));
    QVERIFY(!readFile(allD2).contains(m1));

    // dateInFileName = false：跨日不换文件名，继续追加到同一个基名文件。
    testing::setCurrentDate(day1);
    LogConfig noDateConfig = defaultConfig();
    noDateConfig.dateInFileName = false;
    QVERIFY(reinitHub(noDateConfig));
    LogHub &h2 = LogHub::instance();
    WindowLogger noDateFlow = makeLogger(h2, QStringLiteral("flow"),
                                         QStringLiteral("NoDateFlow"),
                                         QStringLiteral("ALL"), LogLevel::Trace, nullptr,
                                         &error);
    WindowLogger noDateA = makeLogger(h2, QStringLiteral("flow.A"),
                                      QStringLiteral("NoDateA"),
                                      QStringLiteral("flow"), LogLevel::Trace, nullptr, &error);
    QVERIFY2(noDateFlow.isValid() && noDateA.isValid(), qPrintable(error));
    const QString m3 = QStringLiteral("T17_NODATE_D1_END");
    const QString m4 = QStringLiteral("T17_NODATE_D2_END");
    noDateA.info(m3);
    h2.flushAll();
    const QString noDateAPath = h2.logFilePath(QStringLiteral("flow.A"));
    const QString noDateFlowPath = h2.logFilePath(QStringLiteral("flow"));
    const QString noDateAllPath = h2.logFilePath(QStringLiteral("ALL"));
    testing::setCurrentDate(day2);
    noDateA.info(m4);
    h2.flushAll();
    QCOMPARE(h2.logFilePath(QStringLiteral("flow.A")), noDateAPath);
    QCOMPARE(h2.logFilePath(QStringLiteral("flow")), noDateFlowPath);
    QCOMPARE(h2.logFilePath(QStringLiteral("ALL")), noDateAllPath);
    QCOMPARE(QFileInfo(noDateAPath).fileName(), QStringLiteral("NoDateA.log"));
    QCOMPARE(QFileInfo(noDateFlowPath).fileName(), QStringLiteral("NoDateFlow.log"));
    QCOMPARE(QFileInfo(noDateAllPath).fileName(), QStringLiteral("ALL.log"));
    const QString noDateText = readFile(noDateAPath);
    QCOMPARE(noDateText.count(m3), 1);
    QCOMPARE(noDateText.count(m4), 1);
    QCOMPARE(logFiles(directory()).filter(QStringLiteral("NoDateA")).size(), 1);

    testing::setCurrentDate(QDate());
}

void MultiLevelTests::t18_realAclDenial()
{
#ifndef _WIN32
    QSKIP("ACL deny test uses Windows icacls and is only available on Windows");
#else
    const QString principal = currentUserPrincipal();
    QVERIFY2(!principal.isEmpty(), "cannot determine current user principal for icacls");

    LogConfig config = defaultConfig();
    QVERIFY(reinitHub(config));
    LogHub &hub = LogHub::instance();
    QString error;
    WindowLogger acl = makeLogger(hub, QStringLiteral("acl"), QStringLiteral("AclOld"),
                                  QStringLiteral("ALL"), LogLevel::Trace, nullptr, &error);
    QVERIFY2(acl.isValid(), qPrintable(error));
    acl.info(QStringLiteral("T18_ACL_BEFORE_END"));
    hub.flushAll();
    const QString oldPath = hub.logFilePath(QStringLiteral("acl"));
    QVERIFY(QFileInfo::exists(oldPath));

    // 真实 ACL：拒绝当前用户对该文件的写/删除权限，改名必须失败且不得覆盖/混写。
    AclDenyGuard fileGuard;
    fileGuard.path = oldPath;
    fileGuard.principal = principal;
    QString icaclsOutput;
    int rc = runIcacls(QStringList() << oldPath << QStringLiteral("/deny")
                                     << principal + QStringLiteral(":(W,D)"), &icaclsOutput);
    QVERIFY2(rc == 0, qPrintable(QStringLiteral("icacls file deny failed: %1").arg(icaclsOutput)));
    fileGuard.active = true;

    const bool renamed = hub.renameWindowLogger(QStringLiteral("acl"), QStringLiteral("AclNew"),
                                                &error);
    QVERIFY(!renamed);
    QVERIFY(!error.isEmpty());
    QCOMPARE(hub.windowDisplayName(QStringLiteral("acl")), QStringLiteral("AclOld"));
    QCOMPARE(hub.logFilePath(QStringLiteral("acl")), oldPath);
    QVERIFY(!logFiles(directory()).join(QStringLiteral(" ")).contains(QStringLiteral("AclNew")));

    // 恢复 ACL 后旧路径必须继续可写（库内的临时打开失败不能把通道永久写死）。
    fileGuard.restore();
    acl.info(QStringLiteral("T18_ACL_AFTER_END"));
    hub.flushAll();
    const QString afterText = readFile(oldPath);
    QVERIFY(afterText.contains(QStringLiteral("T18_ACL_BEFORE_END")));
    QVERIFY(afterText.contains(QStringLiteral("T18_ACL_AFTER_END")));
    QCOMPARE(afterText.count(QStringLiteral("T18_ACL_AFTER_END")), 1);
    QVERIFY2(hub.tryDestroyWindowLogger(QStringLiteral("acl"), &error), qPrintable(error));
    hub.shutdown();

    // 真实 ACL：拒绝当前用户对日志目录的写/删除权限，初始化必须明确失败且不留半初始化状态；
    // 恢复权限后同一个 LogHub 应能重新初始化并正常写日志。
    LogConfig dirConfig = defaultConfig();
    dirConfig.directory = directory();
    AclDenyGuard dirGuard;
    dirGuard.path = directory();
    dirGuard.principal = principal;
    rc = runIcacls(QStringList() << directory() << QStringLiteral("/deny")
                                 << principal + QStringLiteral(":(OI)(CI)(W,D)"),
                   &icaclsOutput);
    QVERIFY2(rc == 0, qPrintable(QStringLiteral("icacls directory deny failed: %1").arg(icaclsOutput)));
    dirGuard.active = true;

    hub.configure(dirConfig);
    const bool initializedWhileDenied = hub.initialize();
    QVERIFY2(!initializedWhileDenied, "initialize must fail while log directory is ACL-denied");
    QVERIFY(!hub.isInitialized());

    dirGuard.restore();
    QVERIFY2(hub.initialize(), "initialize must succeed after ACL permissions are restored");
    hub.allLogger().info(QStringLiteral("T18_ACL_DIR_RESTORED_END"));
    hub.flushAll();
    hub.shutdown();
    const QString allPath = QDir(directory()).filePath(
        QStringLiteral("ALL_%1.log").arg(QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"))));
    QVERIFY(readFile(allPath).contains(QStringLiteral("T18_ACL_DIR_RESTORED_END")));
#endif
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const QString mode = qEnvironmentVariable("QTLOG_TEST_CHILD_MODE");
    if (mode == QLatin1String("append")) {
        return appendChildMain();
    }
    if (mode == QLatin1String("console")) {
        return consoleChildMain();
    }
    if (mode == QLatin1String("p0-saturation")) {
        return p0SaturationChildMain();
    }
    if (mode == QLatin1String("p1-console")) {
        return p1ConsoleChildMain();
    }
    MultiLevelTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "test_multilevel.moc"
