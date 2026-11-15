#pragma once

#include <QWidget>

#include "qtlog/qtlog.h"

class QCheckBox;
class QComboBox;
class QLineEdit;
class QPushButton;
class QVBoxLayout;

/// 业务窗口示例：自己的日志视图 + 手写日志输入 + 快捷测试按钮。
class ChildWindow : public QWidget {
    Q_OBJECT

public:
    explicit ChildWindow(QWidget *parent = nullptr);
    ~ChildWindow() override;

    QString windowId() const { return id_; }
    qtlog::WindowLogger logger() const { return logger_; }
    qtlog::LogWindow *logView() const { return logView_; }

    /// 销毁并重建本窗口的日志视图（验证环形缓冲回放）
    void rebuildLogView();

private:
    void sendManual(bool localOnly);

    QString id_;
    qtlog::WindowLogger logger_;
    qtlog::LogWindow *logView_ = nullptr;
    QVBoxLayout *layout_ = nullptr;
    QCheckBox *showSourceBox_ = nullptr;
    QCheckBox *showFileLineBox_ = nullptr;
    QCheckBox *showFunctionBox_ = nullptr;
    QPushButton *rebuildViewButton_ = nullptr;
    QLineEdit *displayNameEdit_ = nullptr;
    QPushButton *renameButton_ = nullptr;
    QLineEdit *input_ = nullptr;
    QComboBox *inputLevel_ = nullptr;
    int counter_ = 0;
};
