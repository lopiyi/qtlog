#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>

#include <chrono>
#include <thread>

#include "MainWindow.h"
#include "qtlog/qtlog.h"

namespace {

/// 自检摘要写到日志目录里，方便脚本/CI 读取（GUI 子系统下 stdout 通常不可用）
void writeSelfTestSummary(const QString &logDirectory, const QStringList &windowIds)
{
    QFile file(QDir(logDirectory).filePath(QStringLiteral("selftest-summary.txt")));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        return;
    }
    QTextStream out(&file);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    out.setCodec("UTF-8"); // Qt5 默认本地编码（中文 Windows 为 GBK）
#endif
    out << "logDirectory=" << logDirectory << '\n';
    out << "windows=" << windowIds.join(QLatin1Char(',')) << '\n';
    out << "files:\n";
    const QFileInfoList files =
        QDir(logDirectory).entryInfoList({QStringLiteral("*.log")}, QDir::Files, QDir::Name);
    qint64 total = 0;
    for (const QFileInfo &info : files) {
        out << "  " << info.fileName() << ' ' << info.size() << '\n';
        total += info.size();
    }
    out << "totalLogBytes=" << total << '\n';
}

} // namespace

/// --headless：完全不需要窗口/视图，只用文件（+控制台）记录日志。
/// 适合后台服务、算法进程、单元测试等场景。
int runHeadless(qtlog::LogHub &hub)
{
    // ① 全局日志通道：不创建任何窗口也能写
    hub.allLogger().info(QStringLiteral("headless: 只写总日志，没有任何窗口"));

    // ② 需要区分来源时，登记“逻辑窗口”——视图传 nullptr 即可（只落盘，不显示）
    auto vision = hub.createWindowLogger(nullptr);
    hub.setWindowDisplayName(vision.windowId(), QStringLiteral("Vision"));
    vision.info(QStringLiteral("headless: 逻辑模块 Vision（无视图）"));
    vision.warn(QStringLiteral("headless: 警告示例"));
    vision.local().info(QStringLiteral("headless: Vision 专属日志（不进总文件）"));

    // ③ 后台线程同样可以写（跨线程投递是库内部的事）
    std::thread background([vision] {
        for (int i = 0; i < 5; ++i) {
            vision.info(QStringLiteral("headless: 后台线程 #%1").arg(i));
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    });
    background.join();

    hub.flushAll();

    QFile summary(QDir(hub.logDirectory()).filePath(QStringLiteral("headless-summary.txt")));
    if (summary.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        QTextStream out(&summary);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
        out.setCodec("UTF-8"); // Qt5 默认本地编码（中文 Windows 为 GBK）
#endif
        out << "logDirectory=" << hub.logDirectory() << '\n';
        out << "createdWindows=0\n";
        out << "logFilePath(ALL)=" << hub.logFilePath(QStringLiteral("ALL")) << '\n';
        out << "logFilePath(Vision)=" << hub.logFilePath(vision.windowId()) << '\n';
        out << "registeredWindows=" << hub.windowIds().join(QLatin1Char(',')) << '\n';
    }
    return 0;
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("qtlog-demo"));
    QApplication::setApplicationVersion(QStringLiteral("1.1.0"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Qt6 + spdlog 多窗口日志系统示例"));
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption selfTestOption(QStringLiteral("selftest"),
                                      QStringLiteral("自检：自动创建窗口并打标记日志，N 秒后退出（0 = 不自动退出）"),
                                      QStringLiteral("seconds"), QStringLiteral("8"));
    QCommandLineOption logDirOption(QStringLiteral("log-dir"), QStringLiteral("日志目录（默认 <exe>/logs）"),
                                    QStringLiteral("path"));
    QCommandLineOption consoleOption(QStringLiteral("console"), QStringLiteral("启动时就输出到控制台"));
    QCommandLineOption noAutoLogOption(QStringLiteral("no-auto-log"),
                                       QStringLiteral("启动时不开启“后台线程自动打日志”（界面上可随时切换）"));
    QCommandLineOption maxLinesOption(QStringLiteral("max-file-lines"),
                                      QStringLiteral("单个日志文件最大行数，超过自动滚动（0 = 不限）"),
                                      QStringLiteral("lines"), QStringLiteral("0"));
    QCommandLineOption maxSizeOption(QStringLiteral("max-file-size"),
                                     QStringLiteral("单个日志文件最大字节数，超过自动滚动（0 = 不限）"),
                                     QStringLiteral("bytes"), QStringLiteral("0"));
    QCommandLineOption keepHistoryOption(QStringLiteral("keep-history"),
                                         QStringLiteral("滚动后保留的历史文件个数"),
                                         QStringLiteral("count"), QStringLiteral("5"));
    QCommandLineOption truncateOption(QStringLiteral("truncate"),
                                      QStringLiteral("启动时清空已有日志（默认是续写）"));
    QCommandLineOption noDateOption(QStringLiteral("no-date-in-name"),
                                    QStringLiteral("日志文件名不带日期"));
    QCommandLineOption fileLevelOption(QStringLiteral("file-level"),
                                       QStringLiteral("落盘最低级别：trace/debug/info/warn/error/critical/off"),
                                       QStringLiteral("level"));
    QCommandLineOption viewLevelOption(QStringLiteral("view-level"),
                                       QStringLiteral("界面最低级别（低于它的日志不投递给界面）"),
                                       QStringLiteral("level"));
    QCommandLineOption consoleLevelOption(QStringLiteral("console-level"),
                                          QStringLiteral("控制台最低级别"), QStringLiteral("level"));
    QCommandLineOption asyncOption(QStringLiteral("async-logging"),
                                   QStringLiteral("异步写盘（spdlog async_logger + 线程池）"));
    QCommandLineOption asyncQueueOption(QStringLiteral("async-queue-size"),
                                        QStringLiteral("异步队列容量"), QStringLiteral("n"),
                                        QStringLiteral("8192"));
    QCommandLineOption asyncThreadsOption(QStringLiteral("async-threads"),
                                          QStringLiteral("异步后台线程数"), QStringLiteral("n"),
                                          QStringLiteral("1"));
    QCommandLineOption flushIntervalOption(QStringLiteral("flush-interval"),
                                           QStringLiteral("周期 flush 间隔（秒），0 = 关闭"),
                                           QStringLiteral("seconds"));
    QCommandLineOption noFlushEachOption(QStringLiteral("no-flush-each-message"),
                                         QStringLiteral("取消“每条日志立即落盘”（配合 --flush-interval 用）"));
    QCommandLineOption benchOption(QStringLiteral("bench"),
                                   QStringLiteral("吞吐压测：每线程写 N 条日志后退出，结果写 bench-result.txt"),
                                   QStringLiteral("lines-per-thread"));
    QCommandLineOption benchThreadsOption(QStringLiteral("bench-threads"),
                                          QStringLiteral("压测线程数"), QStringLiteral("n"),
                                          QStringLiteral("4"));
    QCommandLineOption crashTestOption(QStringLiteral("crash-test"),
                                       QStringLiteral("故意触发崩溃，用于验证崩溃兜底写盘"));
    QCommandLineOption noCrashHandlerOption(QStringLiteral("no-crash-handler"),
                                            QStringLiteral("不安装崩溃处理器"));
    QCommandLineOption headlessOption(QStringLiteral("headless"),
                                      QStringLiteral("零窗口模式：不创建任何窗口/视图，只用文件(+控制台)记日志，跑完即退出"));

    parser.addOption(selfTestOption);
    parser.addOption(logDirOption);
    parser.addOption(consoleOption);
    parser.addOption(noAutoLogOption);
    parser.addOption(maxLinesOption);
    parser.addOption(maxSizeOption);
    parser.addOption(keepHistoryOption);
    parser.addOption(truncateOption);
    parser.addOption(noDateOption);
    parser.addOption(fileLevelOption);
    parser.addOption(viewLevelOption);
    parser.addOption(consoleLevelOption);
    parser.addOption(asyncOption);
    parser.addOption(asyncQueueOption);
    parser.addOption(asyncThreadsOption);
    parser.addOption(flushIntervalOption);
    parser.addOption(noFlushEachOption);
    parser.addOption(benchOption);
    parser.addOption(benchThreadsOption);
    parser.addOption(crashTestOption);
    parser.addOption(noCrashHandlerOption);
    parser.addOption(headlessOption);
    parser.process(app);

    qtlog::LogConfig config;
    if (parser.isSet(logDirOption)) {
        config.directory = parser.value(logDirOption);
    }
    config.consoleEnabled = parser.isSet(consoleOption);

    if (parser.isSet(maxLinesOption)) {
        config.maxFileLines = parser.value(maxLinesOption).toInt();
    }
    if (parser.isSet(maxSizeOption)) {
        config.maxFileSize = parser.value(maxSizeOption).toLongLong();
    }
    if (parser.isSet(keepHistoryOption)) {
        config.maxHistoryFiles = parser.value(keepHistoryOption).toInt();
    }
    config.truncateOnStart = parser.isSet(truncateOption);
    config.dateInFileName = !parser.isSet(noDateOption);

    const auto readLevel = [&parser](const QCommandLineOption &option, qtlog::LogLevel fallback) {
        if (!parser.isSet(option)) {
            return fallback;
        }
        bool ok = false;
        const auto level = qtlog::logLevelFromName(parser.value(option), &ok);
        return ok ? level : fallback;
    };
    config.fileLevel = readLevel(fileLevelOption, config.fileLevel);
    config.viewLevel = readLevel(viewLevelOption, config.viewLevel);
    config.consoleLevel = readLevel(consoleLevelOption, config.consoleLevel);

    config.asyncLogging = parser.isSet(asyncOption);
    config.asyncQueueSize = parser.value(asyncQueueOption).toInt();
    config.asyncThreadCount = parser.value(asyncThreadsOption).toInt();
    config.flushEachMessage = !parser.isSet(noFlushEachOption);
    if (parser.isSet(flushIntervalOption)) {
        config.flushIntervalSeconds = parser.value(flushIntervalOption).toInt();
    }

    qtlog::LogHub &hub = qtlog::LogHub::instance();
    hub.configure(config);

    // 崩溃兜底：未处理异常/未捕获异常时尽量把日志刷出去
    if (!parser.isSet(noCrashHandlerOption)) {
        hub.installCrashHandler();
    }

    if (parser.isSet(headlessOption)) {
        // 故意不调用 initialize()：验证“连初始化都不用调”也能写日志
        return runHeadless(hub);
    }

    if (!hub.initialize()) {
        return 2;
    }

    if (parser.isSet(crashTestOption)) {
        // 故意崩溃：验证崩溃前已写日志是否都落盘、崩溃标记是否写进日志
        auto testLogger = hub.createWindowLogger(nullptr);
        hub.setWindowDisplayName(testLogger.windowId(), QStringLiteral("CrashTest"));
        for (int i = 0; i < 5; ++i) {
            testLogger.info(QStringLiteral("crash-test line %1").arg(i));
        }
        hub.allLogger().critical(QStringLiteral("intentional crash right after this line"));
        volatile int *badPointer = nullptr;
        *badPointer = 1; // 触发访问冲突
        return 3;        // 不会走到这里
    }

    int result = 0;
    {
        MainWindow window(!parser.isSet(noAutoLogOption));
        window.show();
        if (parser.isSet(selfTestOption)) {
            window.startSelfTest(parser.value(selfTestOption).toInt());
        }
        if (parser.isSet(benchOption)) {
            window.runBenchmark(parser.value(benchOption).toInt(),
                                parser.value(benchThreadsOption).toInt());
        }
        result = app.exec();
    }

    // 窗口已全部销毁，这里再关掉中枢
    const QString logDirectory = hub.logDirectory();
    const QStringList windowIds = hub.windowIds();
    hub.shutdown();

    if (parser.isSet(selfTestOption)) {
        writeSelfTestSummary(logDirectory, windowIds);
    }
    return result;
}
