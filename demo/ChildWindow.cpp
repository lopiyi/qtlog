#include "ChildWindow.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "qtlog/LogWindow.h"

ChildWindow::ChildWindow(const QString &windowId, QWidget *parent)
    : QWidget(parent)
    , id_(windowId)
{
    setWindowTitle(QStringLiteral("窗口 %1").arg(id_));

    logView_ = qtlog::LogHub::instance().createLogWindow(this);

    // 关键一步：登记本窗口的日志通道，并绑定本窗口的日志视图
    logger_ = qtlog::LogHub::instance().createWindowLogger(id_, logView_);

    // ---------------- 手写日志 ----------------
    auto *manualRow = new QWidget(this);
    auto *manualLayout = new QHBoxLayout(manualRow);
    manualLayout->setContentsMargins(0, 0, 0, 0);
    manualLayout->setSpacing(4);

    manualLayout->addWidget(new QLabel(tr("手写日志"), manualRow));

    input_ = new QLineEdit(manualRow);
    input_->setPlaceholderText(tr("输入内容后回车 / 点“广播” / 点“专属”"));
    manualLayout->addWidget(input_, 1);

    inputLevel_ = new QComboBox(manualRow);
    for (int i = 0; i <= static_cast<int>(qtlog::LogLevel::Critical); ++i) {
        inputLevel_->addItem(qtlog::logLevelName(qtlog::LogLevel(i)), i);
    }
    inputLevel_->setCurrentIndex(static_cast<int>(qtlog::LogLevel::Info));
    manualLayout->addWidget(inputLevel_);

    auto *sendBroadcast = new QPushButton(tr("广播"), manualRow);
    auto *sendLocal = new QPushButton(tr("专属"), manualRow);
    manualLayout->addWidget(sendBroadcast);
    manualLayout->addWidget(sendLocal);

    connect(input_, &QLineEdit::returnPressed, this, [this] { sendManual(false); });
    connect(sendBroadcast, &QPushButton::clicked, this, [this] { sendManual(false); });
    connect(sendLocal, &QPushButton::clicked, this, [this] { sendManual(true); });

    // ---------------- 快捷测试按钮 ----------------
    auto *quickRow = new QWidget(this);
    auto *quickLayout = new QHBoxLayout(quickRow);
    quickLayout->setContentsMargins(0, 0, 0, 0);
    quickLayout->setSpacing(4);
    quickLayout->addWidget(new QLabel(tr("快捷"), quickRow));

    const struct {
        const char *text;
        qtlog::LogLevel level;
    } levelButtons[] = {
        {"Trace", qtlog::LogLevel::Trace},   {"Debug", qtlog::LogLevel::Debug},
        {"Info", qtlog::LogLevel::Info},     {"Warn", qtlog::LogLevel::Warn},
        {"Error", qtlog::LogLevel::Error},   {"Critical", qtlog::LogLevel::Critical},
    };

    for (const auto &item : levelButtons) {
        const QString text = QLatin1String(item.text);
        const qtlog::LogLevel level = item.level;
        auto *button = new QPushButton(text, quickRow);
        button->setToolTip(tr("广播一条 %1 级别日志").arg(text));
        connect(button, &QPushButton::clicked, this, [this, level, text] {
            logger_.log(level, QStringLiteral("broadcast #%1 (%2)").arg(++counter_).arg(text));
        });
        quickLayout->addWidget(button);
    }

    auto *localQuick = new QPushButton(tr("专属日志"), quickRow);
    localQuick->setToolTip(tr("只写入本窗口的视图和本窗口的日志文件，不会出现在总日志窗口里"));
    connect(localQuick, &QPushButton::clicked, this, [this] {
        logger_.local().info(QStringLiteral("local-only #%1 (只在本窗口)").arg(++counter_));
    });
    quickLayout->addWidget(localQuick);
    quickLayout->addStretch(1);

    auto *hint = new QLabel(
        tr("广播日志 → 本窗口 + 总窗口 + <窗口>_<日期>.log + ALL_<日期>.log；"
           "专属日志 → 只有本窗口 + <窗口>_<日期>.log"),
        this);
    hint->setWordWrap(true);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(4);
    layout->addWidget(logView_, 1);
    layout->addWidget(manualRow);
    layout->addWidget(quickRow);
    layout->addWidget(hint);

    // 窗口自己的日志：一条广播、一条专属
    logger_.info(QStringLiteral("窗口创建完成（广播日志）"));
    logger_.local().info(QStringLiteral("窗口创建完成（专属日志，只在本窗口）"));
}

ChildWindow::~ChildWindow()
{
    // 窗口销毁时注销日志通道，释放文件句柄
    qtlog::LogHub::instance().destroyWindowLogger(id_);
}

void ChildWindow::sendManual(bool localOnly)
{
    const QString text = input_->text().trimmed();
    if (text.isEmpty()) {
        return;
    }
    const auto level = qtlog::LogLevel(inputLevel_->currentData().toInt());
    if (localOnly) {
        logger_.local().log(level, text);
    } else {
        logger_.log(level, text);
    }
    input_->clear();
    input_->setFocus();
}
