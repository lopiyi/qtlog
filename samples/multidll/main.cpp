// 多 DLL 场景验证程序：主程序 + 两个插件 DLL 都写日志。
//
// 关键观测点（结果写到 <log-dir>/multidll-result.txt）：
//   registeredWindows —— 主程序看到的已登记窗口
//     * qtlog 编成动态库：MainExe,PluginA,PluginB（三者共享同一个 LogHub）
//     * qtlog 编成静态库：只有 MainExe（每个模块各有一份 LogHub 副本）
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <QTimer>

#include <qtlog/qtlog.h>

extern "C" void multidll_plugin_a_run();
extern "C" void multidll_plugin_b_run();

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    const QString logDir =
        QDir::fromNativeSeparators(QString::fromLocal8Bit(qgetenv("MULTIDLL_LOG_DIR")));

    qtlog::LogConfig config;
    config.directory = logDir;
    config.truncateOnStart = true;

    // 测试钩子：便于演示“多个 LogHub 副本各写同名文件时的滚动冲突”
    const QByteArray maxBytes = qgetenv("MULTIDLL_MAX_BYTES");
    if (!maxBytes.isEmpty()) {
        config.maxFileSize = maxBytes.toLongLong();
    }
    const int burst = qgetenv("MULTIDLL_BURST").toInt();

    qtlog::LogHub &hub = qtlog::LogHub::instance();
    hub.configure(config);
    if (!hub.initialize()) {
        return 2;
    }
    hub.setAllLogWindow(hub.createAllLogWindow());

    auto mainLogger = hub.createWindowLogger(nullptr);
    hub.setWindowDisplayName(mainLogger.windowId(), QStringLiteral("MainExe"));
    mainLogger.info(QStringLiteral("MainExe: 主程序开始"));

    multidll_plugin_a_run();
    multidll_plugin_b_run();
    multidll_plugin_a_run();

    for (int i = 0; i < burst; ++i) {
        mainLogger.info(QStringLiteral("MainExe: 批量日志 #%1").arg(i));
    }

    mainLogger.info(QStringLiteral("MainExe: 主程序结束"));

    QFile result(QDir(logDir).filePath(QStringLiteral("multidll-result.txt")));
    if (result.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        QTextStream out(&result);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
        out.setCodec("UTF-8"); // Qt5 默认本地编码（中文 Windows 为 GBK）
#endif
#ifdef QTLOG_SHARED
        out << "qtlogLink=shared-dll\n";
#else
        out << "qtlogLink=static-lib\n";
#endif
        out << "registeredWindows=" << hub.windowIds().join(QLatin1Char(',')) << '\n';
        out << "windowCount=" << hub.windowIds().size() << '\n';
        out << "logFileBytes=" << hub.logFileBytes() << '\n';
    }

    QTimer::singleShot(300, &app, &QCoreApplication::quit);
    return app.exec();
}
