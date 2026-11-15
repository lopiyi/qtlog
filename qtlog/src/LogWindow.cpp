#include "qtlog/LogWindow.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFileInfo>
#include <QFileDialog>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPalette>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QTextStream>
#include <QToolButton>
#include <QVBoxLayout>

namespace qtlog {

namespace {

QColor defaultLevelColor(LogLevel level, const QPalette &palette)
{
    switch (level) {
    case LogLevel::Trace:    return QColor(0x9e, 0x9e, 0x9e);
    case LogLevel::Debug:    return QColor(0x00, 0x7f, 0x7f);
    case LogLevel::Info:     return palette.color(QPalette::Text);
    case LogLevel::Warn:     return QColor(0xb0, 0x6a, 0x00);
    case LogLevel::Error:    return QColor(0xc0, 0x39, 0x2b);
    case LogLevel::Critical: return QColor(0xd0, 0x20, 0x20);
    case LogLevel::Off:      return palette.color(QPalette::Text);
    }
    return palette.color(QPalette::Text);
}

} // namespace

LogWindow::LogWindow(QWidget *parent)
    : QWidget(parent)
{
    for (int i = 0; i <= static_cast<int>(LogLevel::Off); ++i) {
        levelColors_.insert(i, defaultLevelColor(LogLevel(i), palette()));
    }

    toolBar_ = new QWidget(this);
    auto *toolLayout = new QHBoxLayout(toolBar_);
    toolLayout->setContentsMargins(0, 0, 0, 0);
    toolLayout->setSpacing(4);

    toolLayout->addWidget(new QLabel(tr("级别≥"), toolBar_));

    levelCombo_ = new QComboBox(toolBar_);
    for (int i = 0; i <= static_cast<int>(LogLevel::Off); ++i) {
        levelCombo_->addItem(logLevelName(LogLevel(i)), i);
    }
    levelCombo_->setCurrentIndex(static_cast<int>(LogLevel::Trace));
    toolLayout->addWidget(levelCombo_);

    autoScrollBox_ = new QCheckBox(tr("自动滚动"), toolBar_);
    autoScrollBox_->setChecked(true);
    toolLayout->addWidget(autoScrollBox_);

    pauseButton_ = new QToolButton(toolBar_);
    pauseButton_->setText(tr("暂停"));
    pauseButton_->setCheckable(true);
    toolLayout->addWidget(pauseButton_);

    clearButton_ = new QToolButton(toolBar_);
    clearButton_->setText(tr("清空"));
    toolLayout->addWidget(clearButton_);

    saveButton_ = new QToolButton(toolBar_);
    saveButton_->setText(tr("另存为…"));
    toolLayout->addWidget(saveButton_);

    toolLayout->addStretch(1);

    edit_ = new QPlainTextEdit(this);
    edit_->setReadOnly(true);
    edit_->setUndoRedoEnabled(false);
    edit_->setLineWrapMode(QPlainTextEdit::NoWrap);
    edit_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    edit_->setMaximumBlockCount(maxMessages_);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(2, 2, 2, 2);
    layout->setSpacing(2);
    layout->addWidget(toolBar_);
    layout->addWidget(edit_, 1);

    connect(levelCombo_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
        setMinLevel(LogLevel(levelCombo_->itemData(index).toInt()));
    });
    connect(autoScrollBox_, &QCheckBox::toggled, this, [this](bool on) { setAutoScroll(on); });
    connect(pauseButton_, &QToolButton::toggled, this, &LogWindow::setPaused);
    connect(clearButton_, &QToolButton::clicked, this, &LogWindow::clearMessages);
    connect(saveButton_, &QToolButton::clicked, this, [this] {
        const QString fileName = QFileDialog::getSaveFileName(
            this, tr("保存日志"), QStringLiteral("log.txt"), tr("文本文件 (*.txt *.log)"));
        if (fileName.isEmpty()) {
            return;
        }
        if (!saveToFile(fileName)) {
            QMessageBox::warning(this, tr("保存失败"), tr("无法写入 %1").arg(fileName));
        }
    });
}

LogWindow::~LogWindow() = default;

void LogWindow::setMaxMessages(int count)
{
    maxMessages_ = count;
    if (edit_) {
        edit_->setMaximumBlockCount(count > 0 ? count : 0);
    }
    while (maxMessages_ > 0 && messages_.size() > maxMessages_) {
        messages_.removeFirst();
    }
}

void LogWindow::setMinLevel(LogLevel level)
{
    if (minLevel_ == level) {
        return;
    }
    minLevel_ = level;
    renderAll();
}

bool LogWindow::autoScroll() const
{
    return autoScrollBox_ ? autoScrollBox_->isChecked() : true;
}

void LogWindow::setAutoScroll(bool enabled)
{
    if (autoScrollBox_) {
        autoScrollBox_->setChecked(enabled);
    }
}

void LogWindow::setPaused(bool paused)
{
    if (paused_ == paused) {
        return;
    }
    paused_ = paused;
    if (pauseButton_) {
        pauseButton_->setChecked(paused);
    }
    if (!paused_) {
        renderAll(); // 恢复显示时把暂停期间攒下的日志补上
    }
}

void LogWindow::setToolBarVisible(bool visible)
{
    if (toolBar_) {
        toolBar_->setVisible(visible);
    }
}

void LogWindow::setShowSource(bool show)
{
    if (showSource_ == show) {
        return;
    }
    showSource_ = show;
    renderAll();
}

void LogWindow::setShowThread(bool show)
{
    if (showThread_ == show) {
        return;
    }
    showThread_ = show;
    renderAll();
}

void LogWindow::setShowFileLine(bool show)
{
    if (showFileLine_ == show) {
        return;
    }
    showFileLine_ = show;
    renderAll();
}

void LogWindow::setShowFunction(bool show)
{
    if (showFunction_ == show) {
        return;
    }
    showFunction_ = show;
    renderAll();
}

void LogWindow::refreshSourceName(const QString &windowId, const QString &displayName)
{
    const QString name = displayName.isEmpty() ? windowId : displayName;
    bool changed = false;
    for (LogMessage &message : messages_) {
        if (message.windowId == windowId) {
            message.sourceName = name;
            changed = true;
        }
    }
    if (changed) {
        renderAll();
    }
}

void LogWindow::setLevelColor(LogLevel level, const QColor &color)
{
    levelColors_.insert(static_cast<int>(level), color);
    renderAll();
}

QColor LogWindow::levelColor(LogLevel level) const
{
    return levelColors_.value(static_cast<int>(level), palette().color(QPalette::Text));
}

void LogWindow::setTimestampFormat(const QString &format)
{
    if (timestampFormat_ == format) {
        return;
    }
    timestampFormat_ = format;
    renderAll();
}

void LogWindow::setAlignColumns(bool align)
{
    if (alignColumns_ == align) {
        return;
    }
    alignColumns_ = align;
    renderAll();
}

void LogWindow::clearMessages()
{
    messages_.clear();
    if (edit_) {
        edit_->clear();
    }
}

void LogWindow::clearView()
{
    clearMessages();
}

void LogWindow::setViewMinLevel(LogLevel level)
{
    setMinLevel(level);
}

void LogWindow::setMaxViewMessages(int count)
{
    setMaxMessages(count);
}

bool LogWindow::saveToFile(const QString &fileName) const
{
    QFile file(fileName);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
        return false;
    }
    QTextStream stream(&file);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    stream.setCodec("UTF-8"); // Qt5 默认本地编码（中文 Windows 为 GBK）
#endif
    for (const LogMessage &message : messages_) {
        // 与界面显示用同一套组装逻辑；导出的是纯文本，把不换行空格换回普通空格
        QString line = composePlainText(message);
        line.replace(QChar(0x00A0), QLatin1Char(' '));
        stream << line << '\n';
    }
    stream.flush();
    return true;
}

QString LogWindow::composePlainText(const LogMessage &message) const
{
    QString text;
    text.reserve(message.text.size() + 64);
    text += message.time.toString(timestampFormat_);
    text += QLatin1Char(' ');
    // 填充用不换行空格(U+00A0)：QTextDocument 渲染 HTML 会把连续普通空格折叠，
    // 那样界面里 [INFO    ] 会退化成 [INFO ]，列全歪（文件日志是纯文本，不受影响）
    const QChar padChar(0x00A0);
    const QString levelName = logLevelName(message.level);
    text += alignColumns_ ? levelName.leftJustified(8, padChar) : levelName;
    const QString sourceName = message.sourceName.isEmpty() ? message.windowId : message.sourceName;
    if (showSource_ && !sourceName.isEmpty()) {
        // 来源窗口名也补到 8，否则 [W1] 与 [PluginA] 会把正文起始列顶歪
        text += QStringLiteral(" [")
                + (alignColumns_ ? sourceName.leftJustified(8, padChar) : sourceName)
                + QLatin1Char(']');
    }
    if (showFileLine_ && !message.sourceFile.isEmpty()) {
        // 只显示文件名（spdlog 的 __FILE__ 通常是完整路径，界面里太长）
        QString location = QFileInfo(message.sourceFile).fileName();
        if (message.sourceLine > 0) {
            location += QStringLiteral(":%1").arg(message.sourceLine);
        }
        text += QStringLiteral(" (%1)").arg(location);
    }
    if (showFunction_ && !message.sourceFunction.isEmpty()) {
        text += QStringLiteral(" [%1]").arg(message.sourceFunction);
    }
    if (message.localOnly) {
        text += QLatin1String(" (private)");
    }
    if (showThread_) {
        text += QStringLiteral(" (tid:%1)").arg(message.threadId);
    }
    text += QLatin1Char(' ');
    text += message.text;
    return text;
}

void LogWindow::appendMessage(const qtlog::LogMessage &message)
{
    messages_.append(message);
    while (maxMessages_ > 0 && messages_.size() > maxMessages_) {
        messages_.removeFirst();
    }

    if (paused_ || message.level < minLevel_) {
        return;
    }
    appendRendered(message);
}

void LogWindow::renderAll()
{
    if (!edit_) {
        return;
    }
    edit_->clear();
    for (const LogMessage &message : messages_) {
        if (message.level < minLevel_) {
            continue;
        }
        edit_->appendHtml(composeHtml(message));
    }
    if (autoScroll()) {
        QScrollBar *bar = edit_->verticalScrollBar();
        bar->setValue(bar->maximum());
    }
}

void LogWindow::appendRendered(const LogMessage &message)
{
    if (!edit_) {
        return;
    }
    edit_->appendHtml(composeHtml(message));
    if (autoScroll()) {
        QScrollBar *bar = edit_->verticalScrollBar();
        bar->setValue(bar->maximum());
    }
}

QString LogWindow::composeHtml(const LogMessage &message) const
{
    // 行组装统一走 composePlainText（界面、另存为共用同一套格式，避免两处不一致）
    QString html = composePlainText(message).toHtmlEscaped();
    html.replace(QLatin1Char('\n'), QLatin1String("<br/>"));

    return QStringLiteral("<span style=\"color:") + levelColor(message.level).name() + QLatin1String("\">")
           + html + QLatin1String("</span>");
}

} // namespace qtlog
