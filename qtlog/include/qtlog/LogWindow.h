#pragma once

#include <QColor>
#include <QHash>
#include <QVector>
#include <QWidget>

#include "qtlog/ILogView.h"
#include "qtlog/LogLevel.h"
#include "qtlog/LogMessage.h"
#include "qtlog/qtlog_export.h"

class QCheckBox;
class QComboBox;
class QPlainTextEdit;
class QToolButton;

namespace qtlog {

/// 日志视图控件。
///
/// 它是一个普通的 QWidget，可以放进任何地方：MDI 子窗口、QDockWidget、布局、独立窗口。
/// 它只负责显示，日志路由由 LogHub 决定（见 LogHub::setAllLogView / createWindowLogger）。
///
/// 同时它也是 ILogView 的默认实现：不想用这个控件时，自己实现 ILogView 交给 LogHub 即可。
class QTLOG_API LogWindow : public QWidget, public ILogView {
    Q_OBJECT

public:
    explicit LogWindow(QWidget *parent = nullptr);
    ~LogWindow() override;

    QPlainTextEdit *textEdit() const { return edit_; }

    /// 当前保留的日志（受 maxMessages 限制）
    QVector<LogMessage> messages() const { return messages_; }

    int maxMessages() const { return maxMessages_; }
    void setMaxMessages(int count);              ///< <=0 表示不限制

    LogLevel minLevel() const { return minLevel_; }
    void setMinLevel(LogLevel level);            ///< 视图过滤（只影响显示）

    bool autoScroll() const;
    void setAutoScroll(bool enabled);

    bool isPaused() const { return paused_; }
    void setPaused(bool paused);                 ///< 暂停显示（内部仍会记录）

    void setToolBarVisible(bool visible);
    void setShowSource(bool show);               ///< 是否显示 [W1] 前缀
    void setShowThread(bool show);               ///< 是否显示线程 id
    bool showFileLine() const { return showFileLine_; }
    void setShowFileLine(bool show);             ///< 是否显示源码 文件:行（默认关）
    bool showFunction() const { return showFunction_; }
    void setShowFunction(bool show);             ///< 是否显示源码函数名（默认关）

    /// LogHub::setWindowDisplayName 用来把已显示的历史消息换成新的来源名。
    void refreshSourceName(const QString &windowId, const QString &displayName);
    /// 列对齐：级别名与来源窗口名是否补齐到 8 宽（默认关 = `[INFO]` `[W1]` 的紧凑写法）。
    /// 打开后 `[INFO    ] [W1      ]`，正文起始列一致，便于按列扫读。
    bool alignColumns() const { return alignColumns_; }
    void setAlignColumns(bool align);

    void setLevelColor(LogLevel level, const QColor &color);
    QColor levelColor(LogLevel level) const;

    QString timestampFormat() const { return timestampFormat_; }
    void setTimestampFormat(const QString &format);

    void clearMessages();
    bool saveToFile(const QString &fileName) const;

    // ---------------- ILogView（LogWindow 是默认实现）----------------
    void clearView() override;
    void setViewMinLevel(LogLevel level) override;
    void setMaxViewMessages(int count) override;

public slots:
    void appendMessage(const qtlog::LogMessage &message) override;

private:
    void renderAll();
    void appendRendered(const LogMessage &message);
    QString composePlainText(const LogMessage &message) const; ///< 界面与另存为共用的行组装
    QString composeHtml(const LogMessage &message) const;

    QPlainTextEdit *edit_ = nullptr;
    QWidget *toolBar_ = nullptr;
    QComboBox *levelCombo_ = nullptr;
    QCheckBox *autoScrollBox_ = nullptr;
    QToolButton *pauseButton_ = nullptr;
    QToolButton *clearButton_ = nullptr;
    QToolButton *saveButton_ = nullptr;

    QVector<LogMessage> messages_;
    QHash<int, QColor> levelColors_;
    int maxMessages_ = 5000;
    LogLevel minLevel_ = LogLevel::Trace;
    bool paused_ = false;
    bool showSource_ = true;
    bool showThread_ = false;
    bool showFileLine_ = false;
    bool showFunction_ = false;
    bool alignColumns_ = false;
    QString timestampFormat_ = QStringLiteral("HH:mm:ss.zzz");
};

} // namespace qtlog
