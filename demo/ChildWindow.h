#pragma once

#include <QWidget>

#include "qtlog/qtlog.h"

class QComboBox;
class QLineEdit;

/// 业务窗口示例：自己的日志视图 + 手写日志输入 + 快捷测试按钮。
class ChildWindow : public QWidget {
    Q_OBJECT

public:
    explicit ChildWindow(const QString &windowId, QWidget *parent = nullptr);
    ~ChildWindow() override;

    QString windowId() const { return id_; }
    qtlog::WindowLogger logger() const { return logger_; }
    qtlog::LogWindow *logView() const { return logView_; }

private:
    void sendManual(bool localOnly);

    QString id_;
    qtlog::WindowLogger logger_;
    qtlog::LogWindow *logView_ = nullptr;
    QLineEdit *input_ = nullptr;
    QComboBox *inputLevel_ = nullptr;
    int counter_ = 0;
};
