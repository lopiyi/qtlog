#include <qtlog/qtlog.h>

#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QLoggingCategory>
#include <QMainWindow>
#include <QPushButton>
#include <QStringList>
#include <QVBoxLayout>
#include <QWidget>

#include <cstdio>
#include <functional>

using namespace qtlog;

namespace {

const QString kFlowId = QStringLiteral("flow");
const QString kAId = QStringLiteral("flow.8a32bc16");
const QString kBId = QStringLiteral("flow.f610302a");
const QString kCameraId = QStringLiteral("camera");

struct Channels {
    WindowLogger flow;
    WindowLogger a;
    WindowLogger b;
    WindowLogger camera;
};

bool createChannels(LogHub &hub, Channels *channels)
{
    QString error;
    LoggerOptions flow;
    flow.id = kFlowId;
    flow.displayName = QStringLiteral("流程总日志");
    flow.parentId = QStringLiteral("ALL");
    channels->flow = hub.getOrCreateLogger(flow, &error);
    if (!channels->flow.isValid()) {
        std::fprintf(stderr, "create flow failed: %s\n", qPrintable(error));
        return false;
    }

    LoggerOptions a;
    a.id = kAId;
    a.displayName = QStringLiteral("流程_定位项目_Dry在线检出_8a32bc16");
    a.parentId = kFlowId;
    channels->a = hub.getOrCreateLogger(a, &error);
    if (!channels->a.isValid()) {
        std::fprintf(stderr, "create flow child A failed: %s\n", qPrintable(error));
        return false;
    }

    LoggerOptions b;
    b.id = kBId;
    b.displayName = QStringLiteral("流程_定位项目_Tray模板示教_f610302a");
    b.parentId = kFlowId;
    channels->b = hub.getOrCreateLogger(b, &error);
    if (!channels->b.isValid()) {
        std::fprintf(stderr, "create flow child B failed: %s\n", qPrintable(error));
        return false;
    }

    LoggerOptions camera;
    camera.id = kCameraId;
    camera.displayName = QStringLiteral("相机");
    camera.parentId = QStringLiteral("ALL");
    channels->camera = hub.getOrCreateLogger(camera, &error);
    if (!channels->camera.isValid()) {
        std::fprintf(stderr, "create camera failed: %s\n", qPrintable(error));
        return false;
    }
    return true;
}

void destroyChannels(LogHub &hub)
{
    // 叶到根释放：先子通道，再 flow，最后其它顶层通道。
    hub.tryDestroyWindowLogger(kAId);
    hub.tryDestroyWindowLogger(kBId);
    hub.tryDestroyWindowLogger(kCameraId);
    hub.tryDestroyWindowLogger(kFlowId);
    hub.shutdown();
}

/// 用于自动化/无人值守验证的分层示例：绑定/切换视图、广播/local/无关通道。
int runSelfTest(const QString &directory)
{
    LogHub &hub = LogHub::instance();
    LogConfig config;
    config.directory = directory;
    config.consoleEnabled = false;
    config.truncateOnStart = false;
    config.flushEachMessage = true;
    config.replayBufferSize = 100;
    hub.configure(config);
    if (!hub.initialize()) {
        std::fprintf(stderr, "selftest: initialize failed\n");
        return 2;
    }

    Channels channels;
    if (!createChannels(hub, &channels)) {
        destroyChannels(hub);
        return 3;
    }

    LogWindow view;
    view.setMaxMessages(100);

    // 视图 1：总览 ALL。
    hub.setAllLogView(&view);
    channels.a.info(QStringLiteral("selftest-A-broadcast"));
    QCoreApplication::processEvents();
    if (view.messages().isEmpty()) {
        std::fprintf(stderr, "selftest: ALL view replay/live delivery failed\n");
        destroyChannels(hub);
        return 4;
    }

    // 视图 2：切换到流程 A（不给 view 传 null，先显式解绑 ALL）。
    hub.setAllLogView(nullptr);
    hub.addWindowView(kAId, &view);
    view.clearMessages();
    channels.a.info(QStringLiteral("selftest-A-only"));
    channels.a.local().debug(QStringLiteral("selftest-A-local"));
    QCoreApplication::processEvents();
    bool sawAOnly = false;
    bool sawALocal = false;
    for (const LogMessage &message : view.messages()) {
        if (message.text == QStringLiteral("selftest-A-only")) {
            sawAOnly = true;
        }
        if (message.text == QStringLiteral("selftest-A-local") && message.localOnly) {
            sawALocal = true;
        }
    }
    if (!sawAOnly || !sawALocal) {
        std::fprintf(stderr, "selftest: flow A view failed (only=%d local=%d)\n",
                     sawAOnly ? 1 : 0, sawALocal ? 1 : 0);
        hub.removeWindowView(kAId, &view);
        destroyChannels(hub);
        return 5;
    }

    // 视图 3：切换到流程 B，确认看不到 A 的日志，再记录自己的日志。
    hub.removeWindowView(kAId, &view);
    hub.addWindowView(kBId, &view);
    view.clearMessages();
    QCoreApplication::processEvents();
    for (const LogMessage &message : view.messages()) {
        if (message.text.contains(QStringLiteral("selftest-A"))) {
            std::fprintf(stderr, "selftest: B view leaked A logs\n");
            hub.removeWindowView(kBId, &view);
            destroyChannels(hub);
            return 6;
        }
    }
    channels.b.info(QStringLiteral("selftest-B-broadcast"));
    QCoreApplication::processEvents();
    bool sawB = false;
    for (const LogMessage &message : view.messages()) {
        if (message.text == QStringLiteral("selftest-B-broadcast")) {
            sawB = true;
        }
    }
    if (!sawB) {
        std::fprintf(stderr, "selftest: flow B view failed\n");
        hub.removeWindowView(kBId, &view);
        destroyChannels(hub);
        return 7;
    }

    hub.removeWindowView(kBId, &view);
    const QStringList files = QDir(directory).entryList(QStringList() << QStringLiteral("*.log"),
                                                        QDir::Files, QDir::Name);
    std::printf("selftest OK: log directory = %s\n", qPrintable(directory));
    for (const QString &file : files) {
        std::printf("  %s\n", qPrintable(file));
    }
    destroyChannels(hub);
    return 0;
}

class SampleWindow : public QMainWindow {
public:
    explicit SampleWindow(const QString &directory)
        : logDirectory_(directory)
    {
        LogHub &hub = LogHub::instance();
        LogConfig config;
        config.directory = directory;
        config.consoleEnabled = false;
        config.truncateOnStart = false;
        config.flushEachMessage = true;
        hub.configure(config);
        if (!hub.initialize() || !createChannels(hub, &channels_)) {
            return;
        }
        setupUi();
        selectChannel(QStringLiteral("ALL"));
    }

    ~SampleWindow() override
    {
        if (channels_.flow.isValid()) {
            detachCurrentView();
            destroyChannels(LogHub::instance());
        }
    }

protected:
    void closeEvent(QCloseEvent *event) override
    {
        detachCurrentView();
        destroyChannels(LogHub::instance());
        channels_ = Channels();
        QMainWindow::closeEvent(event);
    }

private:
    void setupUi()
    {
        auto *central = new QWidget(this);
        auto *layout = new QVBoxLayout(central);

        auto *top = new QHBoxLayout;
        top->addWidget(new QLabel(QStringLiteral("查看的日志通道："), central));
        selector_ = new QComboBox(central);
        selector_->addItem(QStringLiteral("总日志 ALL"), QStringLiteral("ALL"));
        selector_->addItem(QStringLiteral("流程总日志 flow"), kFlowId);
        selector_->addItem(QStringLiteral("流程 A / Dry在线检出"), kAId);
        selector_->addItem(QStringLiteral("流程 B / Tray模板示教"), kBId);
        selector_->addItem(QStringLiteral("相机 camera（无关通道）"), kCameraId);
        top->addWidget(selector_, 1);
        layout->addLayout(top);

        auto *buttons = new QHBoxLayout;
        auto addButton = [this, buttons, central](const QString &text, const std::function<void()> &action) {
            auto *button = new QPushButton(text, central);
            QObject::connect(button, &QPushButton::clicked, this, [action]() { action(); });
            buttons->addWidget(button);
        };
        addButton(QStringLiteral("流程 A 普通日志"), [this]() {
            channels_.a.info(QStringLiteral("模板匹配得分 0.965"));
        });
        addButton(QStringLiteral("流程 A 私有调试"), [this]() {
            channels_.a.local().debug(QStringLiteral("中间计算结果（只进 A 的文件和视图）"));
        });
        addButton(QStringLiteral("流程 B 普通日志"), [this]() {
            channels_.b.info(QStringLiteral("Tray 模板示教完成"));
        });
        addButton(QStringLiteral("流程公共日志"), [this]() {
            channels_.flow.info(QStringLiteral("项目加载完成"));
        });
        addButton(QStringLiteral("相机日志"), [this]() {
            channels_.camera.info(QStringLiteral("采集线程启动"));
        });
        layout->addLayout(buttons);

        view_ = hub().createLogWindow(central);
        view_->setShowFileLine(true);
        layout->addWidget(view_, 1);
        setCentralWidget(central);
        resize(980, 620);
        setWindowTitle(QStringLiteral("qtlog 多级日志挂载示例 - %1").arg(logDirectory_));

        QObject::connect(selector_,
                         static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
                         [this](int index) {
                             selectChannel(selector_->itemData(index).toString());
                         });
    }

    static LogHub &hub() { return LogHub::instance(); }

    void detachCurrentView()
    {
        if (!view_ || currentChannel_.isEmpty()) {
            return;
        }
        if (currentChannel_ == QLatin1String("ALL")) {
            hub().setAllLogView(nullptr);
        } else {
            hub().removeWindowView(currentChannel_, view_);
        }
        currentChannel_.clear();
    }

    void selectChannel(const QString &channel)
    {
        if (!view_ || channel == currentChannel_) {
            return;
        }
        detachCurrentView();
        if (channel == QLatin1String("ALL")) {
            hub().setAllLogView(view_);
        } else {
            hub().addWindowView(channel, view_);
        }
        currentChannel_ = channel;
    }

    QString logDirectory_;
    Channels channels_;
    QComboBox *selector_ = nullptr;
    LogWindow *view_ = nullptr;
    QString currentChannel_;
};

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const QStringList args = app.arguments();
    QString logDirectory;
    QString selfTestDirectory;
    for (int i = 1; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--log-dir") && i + 1 < args.size()) {
            logDirectory = args.at(++i);
        } else if (args.at(i) == QLatin1String("--selftest") && i + 1 < args.size()) {
            selfTestDirectory = args.at(++i);
        }
    }
    if (logDirectory.isEmpty()) {
        logDirectory = QCoreApplication::applicationDirPath() + QStringLiteral("/hierarchy-logs");
    }
    if (!selfTestDirectory.isEmpty()) {
        return runSelfTest(selfTestDirectory);
    }

    SampleWindow window(logDirectory);
    window.show();
    return app.exec();
}
