#include "ChildWindow.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "qtlog/LogWindow.h"

ChildWindow::ChildWindow(QWidget *parent)
    : QWidget(parent)
{
    qtlog::LogHub &hub = qtlog::LogHub::instance();
    logView_ = hub.createLogWindow(this);

    // 内部 id 由库自动分配（数字、只递增）；显示名单独设置，可随时改名
    logger_ = hub.createWindowLogger(logView_);
    id_ = logger_.windowId();
    const QString displayName = QStringLiteral("W%1").arg(id_);
    hub.setWindowDisplayName(id_, displayName);
    setWindowTitle(QStringLiteral("窗口 %1").arg(displayName));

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
            QTLOG_LOG(logger_, level, QStringLiteral("broadcast #%1 (%2)").arg(++counter_).arg(text));
        });
        quickLayout->addWidget(button);
    }

    auto *localQuick = new QPushButton(tr("专属日志"), quickRow);
    localQuick->setToolTip(tr("只写入本窗口的视图和本窗口的日志文件，不会出现在总日志窗口里"));
    connect(localQuick, &QPushButton::clicked, this, [this] {
        QTLOG_INFO(logger_.local(), QStringLiteral("local-only #%1 (只在本窗口)").arg(++counter_));
    });
    quickLayout->addWidget(localQuick);
    quickLayout->addStretch(1);

    // ---------------- 源码位置 / 视图重建 ----------------
    auto *sourceRow = new QWidget(this);
    auto *sourceLayout = new QHBoxLayout(sourceRow);
    sourceLayout->setContentsMargins(0, 0, 0, 0);
    sourceLayout->setSpacing(4);
    sourceLayout->addWidget(new QLabel(tr("显示"), sourceRow));

    showSourceBox_ = new QCheckBox(tr("窗口名"), sourceRow);
    showSourceBox_->setChecked(true); // 默认保留 [W1] 前缀
    sourceLayout->addWidget(showSourceBox_);

    showFileLineBox_ = new QCheckBox(tr("文件:行"), sourceRow);
    showFileLineBox_->setChecked(true); // demo 默认展示，便于直接看到效果
    sourceLayout->addWidget(showFileLineBox_);

    showFunctionBox_ = new QCheckBox(tr("函数"), sourceRow);
    sourceLayout->addWidget(showFunctionBox_);

    rebuildViewButton_ = new QPushButton(tr("重建视图（验证回放）"), sourceRow);
    rebuildViewButton_->setToolTip(tr("销毁当前日志视图再重建，验证环形缓冲会回放最近日志"));
    sourceLayout->addWidget(rebuildViewButton_);
    sourceLayout->addStretch(1);

    connect(showSourceBox_, &QCheckBox::toggled, this, [this](bool on) {
        if (logView_) {
            logView_->setShowSource(on);
        }
    });
    connect(showFileLineBox_, &QCheckBox::toggled, this, [this](bool on) {
        if (logView_) {
            logView_->setShowFileLine(on);
        }
    });
    connect(showFunctionBox_, &QCheckBox::toggled, this, [this](bool on) {
        if (logView_) {
            logView_->setShowFunction(on);
        }
    });
    connect(rebuildViewButton_, &QPushButton::clicked, this, &ChildWindow::rebuildLogView);

    auto *hint = new QLabel(
        tr("广播日志 → 本窗口 + 总窗口 + <窗口名>_<日期>.log + ALL_<日期>.log；"
           "专属日志 → 只有本窗口 + <窗口名>_<日期>.log（改名后文件名跟着变）"),
        this);
    hint->setWordWrap(true);

    layout_ = new QVBoxLayout(this);
    layout_->setContentsMargins(4, 4, 4, 4);
    layout_->setSpacing(4);
    layout_->addWidget(logView_, 1);
    layout_->addWidget(manualRow);
    layout_->addWidget(quickRow);
    layout_->addWidget(sourceRow);

    auto *renameRow = new QWidget(this);
    auto *renameLayout = new QHBoxLayout(renameRow);
    renameLayout->setContentsMargins(0, 0, 0, 0);
    renameLayout->setSpacing(4);
    renameLayout->addWidget(new QLabel(tr("窗口显示名"), renameRow));
    displayNameEdit_ = new QLineEdit(renameRow);
    displayNameEdit_->setText(displayName);
    displayNameEdit_->setPlaceholderText(tr("UI 显示名（文件名跟着变）"));
    displayNameEdit_->setMaximumWidth(160);
    renameLayout->addWidget(displayNameEdit_);
    renameButton_ = new QPushButton(tr("应用改名"), renameRow);
    renameLayout->addWidget(renameButton_);
    renameLayout->addStretch(1);
    layout_->addWidget(renameRow);

    connect(renameButton_, &QPushButton::clicked, this, [this] {
        const QString name = displayNameEdit_->text().trimmed();
        qtlog::LogHub::instance().setWindowDisplayName(id_, name);
        const QString currentName = qtlog::LogHub::instance().windowDisplayName(id_);
        QTLOG_INFO(logger_, QStringLiteral("窗口显示名已改为 %1（日志文件也切换为 %1_<日期>.log）")
                               .arg(currentName));
    });

    layout_->addWidget(hint);

    logView_->setShowSource(showSourceBox_->isChecked());
    logView_->setShowFileLine(showFileLineBox_->isChecked());
    logView_->setShowFunction(showFunctionBox_->isChecked());

    // 窗口自己的日志：一条广播、一条专属
    QTLOG_INFO(logger_, QStringLiteral("窗口创建完成（广播日志）"));
    QTLOG_INFO(logger_.local(), QStringLiteral("窗口创建完成（专属日志，只在本窗口）"));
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
        QTLOG_LOG(logger_.local(), level, text);
    } else {
        QTLOG_LOG(logger_, level, text);
    }
    input_->clear();
    input_->setFocus();
}

void ChildWindow::rebuildLogView()
{
    if (!layout_) {
        return;
    }

    // 销毁旧视图：LogHub 用 QPointer 自动解绑；窗口 logger 和日志文件保持不变
    layout_->removeWidget(logView_);
    delete logView_;
    logView_ = nullptr;

    logView_ = qtlog::LogHub::instance().createLogWindow(this);
    logView_->setShowSource(showSourceBox_ && showSourceBox_->isChecked());
    logView_->setShowFileLine(showFileLineBox_ && showFileLineBox_->isChecked());
    logView_->setShowFunction(showFunctionBox_ && showFunctionBox_->isChecked());
    layout_->insertWidget(0, logView_, 1);

    // 重新绑定：用 addWindowView 追加，保留用户通过菜单给同一日志开的其它视图
    qtlog::LogHub::instance().addWindowView(id_, logView_);
    QTLOG_INFO(logger_, QStringLiteral("日志视图已销毁并重建（应回放最近日志）"));
}
