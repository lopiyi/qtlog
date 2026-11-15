#pragma once

#include <memory>

#include <QMainWindow>
#include <QStringList>

#include "qtlog/qtlog.h"

class QAction;
class QComboBox;
class QMdiArea;
class QMdiSubWindow;
class LogWorker;

/// 示例主窗口：QMdiArea + 几个子窗口 + 一个总日志窗口。
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(bool autoLogEnabled = true, QWidget *parent = nullptr);
    ~MainWindow() override;

    /// 开关“后台线程自动打日志”
    void setAutoLogEnabled(bool enabled);
    bool isAutoLogEnabled() const { return autoLogEnabled_; }

    /// --selftest 用：自动建窗口、打标记日志，seconds 秒后退出
    void startSelfTest(int seconds);

    /// --bench 用：多线程压测日志吞吐，结果写到 <日志目录>/bench-result.txt
    void runBenchmark(int linesPerThread, int threadCount);

private slots:
    void newChildWindow();
    void closeCurrentWindow();
    void openViewForCurrentWindow();
    void showAllLogWindow();
    void rebuildAllLogWindow();
    void onConsoleToggled(bool enabled);
    void onLevelChanged(int levelValue);
    void onAutoLogToggled(bool enabled);

private:
    /// 供后台线程取用的窗口日志句柄表。
    ///
    /// 用 shared_ptr 持有它是有意为之：MDI 子窗口是在 QMainWindow **基类**析构阶段才被
    /// 销毁的，那时 MainWindow 的普通成员已经析构完，子窗口的 destroyed 回调里只能访问
    /// 由 lambda 自己持有的对象。
    struct LoggerRegistry;

    QMdiSubWindow *addChildWindow();
    int childWindowCount() const;
    QMdiSubWindow *ensureAllLogWindow();
    QMdiSubWindow *findSubWindowFor(const QString &windowId) const;
    void writeSelfTestReport();
    void buildUi();
    void tickFromWorker(const std::shared_ptr<LoggerRegistry> &registry); ///< 在后台线程执行

    QMdiArea *mdi_ = nullptr;
    QComboBox *levelCombo_ = nullptr;
    QAction *consoleAction_ = nullptr;
    QAction *allLogSourceAction_ = nullptr;
    QAction *autoLogAction_ = nullptr;
    QMdiSubWindow *allLogSub_ = nullptr;
    LogWorker *worker_ = nullptr;

    std::shared_ptr<LoggerRegistry> registry_;
    bool autoLogEnabled_ = true;
};
