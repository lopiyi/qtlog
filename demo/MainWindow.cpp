#include "MainWindow.h"

#include <chrono>
#include <mutex>
#include <thread>

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QComboBox>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QPlainTextEdit>
#include <QStatusBar>
#include <QTextDocument>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QToolBar>
#include <QVector>

#include "ChildWindow.h"
#include "LogWorker.h"
#include "qtlog/LogHub.h"
#include "qtlog/LogWindow.h"

struct MainWindow::LoggerRegistry {
    std::mutex mutex;
    QHash<QString, qtlog::WindowLogger> loggers;
    int tickCounter = 0;
};

MainWindow::MainWindow(bool autoLogEnabled, QWidget *parent)
    : QMainWindow(parent)
    , registry_(std::make_shared<LoggerRegistry>())
    , autoLogEnabled_(autoLogEnabled)
{
    setWindowTitle(tr("qtlog 示例：多窗口日志系统"));
    resize(1200, 780);

    mdi_ = new QMdiArea(this);
    mdi_->setViewMode(QMdiArea::SubWindowView);
    setCentralWidget(mdi_);

    buildUi();

    // 后台线程定时打日志：验证跨线程投递与多窗口并发写总日志文件
    auto registry = registry_;
    worker_ = new LogWorker([this, registry] { tickFromWorker(registry); });
    setAutoLogEnabled(autoLogEnabled_);

    ensureAllLogWindow();
    addChildWindow();
}

MainWindow::~MainWindow()
{
    if (worker_) {
        worker_->stop();
        delete worker_;
        worker_ = nullptr;
    }
}

void MainWindow::buildUi()
{
    // ---------------- 菜单 ----------------
    QMenu *windowMenu = menuBar()->addMenu(tr("窗口(&W)"));
    windowMenu->addAction(tr("新建窗口"), QKeySequence::New, this, &MainWindow::newChildWindow);
    windowMenu->addAction(tr("关闭当前窗口"), QKeySequence::Close, this, &MainWindow::closeCurrentWindow);
    windowMenu->addAction(tr("显示总日志窗口"), this, &MainWindow::showAllLogWindow);
    windowMenu->addSeparator();
    windowMenu->addAction(tr("退出"), QKeySequence::Quit, this, &QWidget::close);

    QMenu *logMenu = menuBar()->addMenu(tr("日志(&L)"));

    consoleAction_ = logMenu->addAction(tr("输出到控制台"));
    consoleAction_->setCheckable(true);
    consoleAction_->setShortcut(QKeySequence(QStringLiteral("Ctrl+K")));
    consoleAction_->setChecked(qtlog::LogHub::instance().isConsoleEnabled());
    connect(consoleAction_, &QAction::toggled, this, &MainWindow::onConsoleToggled);

    autoLogAction_ = logMenu->addAction(tr("自动测试日志（后台线程）"));
    autoLogAction_->setCheckable(true);
    autoLogAction_->setChecked(true);
    autoLogAction_->setShortcut(QKeySequence(QStringLiteral("Ctrl+L")));
    autoLogAction_->setToolTip(tr("后台线程每 250ms 换一个窗口打一条日志，用于演示跨线程与并发写盘"));
    connect(autoLogAction_, &QAction::toggled, this, &MainWindow::onAutoLogToggled);

    QMenu *levelMenu = logMenu->addMenu(tr("全局最低级别"));
    auto *levelGroup = new QActionGroup(this);
    for (int i = 0; i <= static_cast<int>(qtlog::LogLevel::Off); ++i) {
        const auto level = qtlog::LogLevel(i);
        QAction *action = levelMenu->addAction(qtlog::logLevelName(level));
        action->setCheckable(true);
        action->setChecked(level == qtlog::LogHub::instance().level());
        levelGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, i] { onLevelChanged(i); });
    }

    // ---- 各通道自己的级别（落盘 / 界面 / 控制台 可单独设置）----
    qtlog::LogHub &hub = qtlog::LogHub::instance();
    QMenu *channelMenu = logMenu->addMenu(tr("通道级别"));
    auto makeChannelMenu = [this](QMenu *parentMenu, const QString &title, qtlog::LogLevel current,
                                  void (qtlog::LogHub::*setter)(qtlog::LogLevel)) {
        QMenu *menu = parentMenu->addMenu(title);
        auto *group = new QActionGroup(menu);
        for (int i = 0; i <= static_cast<int>(qtlog::LogLevel::Off); ++i) {
            const auto level = qtlog::LogLevel(i);
            QAction *action = menu->addAction(qtlog::logLevelName(level));
            action->setCheckable(true);
            action->setChecked(level == current);
            group->addAction(action);
            connect(action, &QAction::triggered, this, [setter, level] {
                (qtlog::LogHub::instance().*setter)(level);
            });
        }
        return menu;
    };
    makeChannelMenu(channelMenu, tr("落盘 ≥"), hub.fileLevel(), &qtlog::LogHub::setFileLevel);
    makeChannelMenu(channelMenu, tr("界面 ≥"), hub.viewLevel(), &qtlog::LogHub::setViewLevel);
    makeChannelMenu(channelMenu, tr("控制台 ≥"), hub.consoleLevel(), &qtlog::LogHub::setConsoleLevel);
    QMenu *viewFilterMenu = channelMenu->addMenu(tr("界面显示过滤 ≥（视图内切换，不丢弃）"));
    for (int i = 0; i <= static_cast<int>(qtlog::LogLevel::Off); ++i) {
        const auto level = qtlog::LogLevel(i);
        QAction *action = viewFilterMenu->addAction(qtlog::logLevelName(level));
        connect(action, &QAction::triggered, this, [level] {
            qtlog::LogHub::instance().setViewMinLevel(level);
        });
    }

    // ---- 落盘策略 ----
    QMenu *flushMenu = logMenu->addMenu(tr("落盘策略"));
    QAction *flushEachAction = flushMenu->addAction(tr("每条日志立即落盘（实时）"));
    flushEachAction->setCheckable(true);
    flushEachAction->setChecked(hub.flushEachMessage());
    connect(flushEachAction, &QAction::toggled, this, [](bool enabled) {
        qtlog::LogHub::instance().setFlushEachMessage(enabled);
    });

    QMenu *intervalMenu = flushMenu->addMenu(tr("周期 flush"));
    auto *intervalGroup = new QActionGroup(intervalMenu);
    for (int seconds : {0, 1, 5, 30}) {
        QAction *action = intervalMenu->addAction(
            seconds == 0 ? tr("关闭") : tr("每 %1 秒").arg(seconds));
        action->setCheckable(true);
        action->setChecked(seconds == hub.flushIntervalSeconds());
        intervalGroup->addAction(action);
        connect(action, &QAction::triggered, this, [seconds] {
            qtlog::LogHub::instance().setFlushIntervalSeconds(seconds);
        });
    }

    QAction *asyncInfo = flushMenu->addAction(
        hub.isAsyncLogging() ? tr("写入模式：异步（线程池）")
                             : tr("写入模式：同步（用 --async-logging 切换）"));
    asyncInfo->setEnabled(false);

    logMenu->addSeparator();

    logMenu->addAction(tr("总日志窗口打印一条自己的日志"), this, [] {
        qtlog::LogHub::instance().allLogger().info(
            MainWindow::tr("all-window-self: 总日志窗口自己的日志（只出现一次，写入 ALL.log）"));
    });
    logMenu->addAction(tr("清空总日志视图"), this, [] {
        if (qtlog::LogWindow *view = qtlog::LogHub::instance().allLogWindow()) {
            view->clearMessages();
        }
    });
    logMenu->addAction(tr("立即 flush 全部日志"), this,
                       [] { qtlog::LogHub::instance().flushAll(); });

    // ---------------- 工具栏 ----------------
    QToolBar *toolBar = addToolBar(tr("主工具栏"));
    toolBar->addAction(tr("新建窗口"), this, &MainWindow::newChildWindow);
    toolBar->addAction(tr("关闭当前窗口"), this, &MainWindow::closeCurrentWindow);
    toolBar->addAction(tr("总日志窗口"), this, &MainWindow::showAllLogWindow);
    toolBar->addSeparator();
    toolBar->addWidget(new QLabel(tr("全局级别 "), toolBar));

    levelCombo_ = new QComboBox(toolBar);
    for (int i = 0; i <= static_cast<int>(qtlog::LogLevel::Off); ++i) {
        levelCombo_->addItem(qtlog::logLevelName(qtlog::LogLevel(i)), i);
    }
    levelCombo_->setCurrentIndex(static_cast<int>(qtlog::LogHub::instance().level()));
    connect(levelCombo_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
        onLevelChanged(levelCombo_->itemData(index).toInt());
    });
    toolBar->addWidget(levelCombo_);
    toolBar->addSeparator();
    toolBar->addAction(consoleAction_);
    toolBar->addAction(autoLogAction_);

    statusBar()->showMessage(tr("日志目录：%1").arg(qtlog::LogHub::instance().logDirectory()));
}

void MainWindow::setAutoLogEnabled(bool enabled)
{
    autoLogEnabled_ = enabled;
    if (autoLogAction_) {
        const QSignalBlocker blocker(autoLogAction_); // 避免回环触发
        autoLogAction_->setChecked(enabled);
    }
    if (!worker_) {
        return;
    }
    if (enabled) {
        worker_->start(250);
    } else {
        worker_->stop();
    }
}

void MainWindow::onAutoLogToggled(bool enabled)
{
    setAutoLogEnabled(enabled);
}

// ---------------------------------------------------------------- 子窗口

void MainWindow::newChildWindow()
{
    addChildWindow();
}

QMdiSubWindow *MainWindow::addChildWindow()
{
    const QString id = QStringLiteral("W%1").arg(nextId_++);
    auto *child = new ChildWindow(id, this);
    {
        std::lock_guard<std::mutex> lock(registry_->mutex);
        registry_->loggers.insert(id, child->logger());
    }

    QMdiSubWindow *sub = mdi_->addSubWindow(child);
    sub->setAttribute(Qt::WA_DeleteOnClose, true);
    sub->resize(620, 400);
    sub->show();

    // 子窗口关闭（被销毁）时从中枢里注销日志通道。
    // 注意：这个回调触发时 MainWindow 的普通成员可能已经析构，所以只使用 lambda 自己持有的 registry。
    const auto registry = registry_;
    connect(sub, &QObject::destroyed, this, [id, registry] {
        {
            std::lock_guard<std::mutex> lock(registry->mutex);
            registry->loggers.remove(id);
        }
        qtlog::LogHub::instance().allLogger().info(MainWindow::tr("[%1] 窗口已关闭").arg(id));
    });

    return sub;
}

void MainWindow::closeCurrentWindow()
{
    if (QMdiSubWindow *sub = mdi_->currentSubWindow()) {
        sub->close();
    }
}

QMdiSubWindow *MainWindow::ensureAllLogWindow()
{
    if (allLogSub_) {
        return allLogSub_;
    }

    // 用中枢提供的工厂创建视图（会应用 LogConfig::maxViewMessages 等配置）
    qtlog::LogWindow *view = qtlog::LogHub::instance().createAllLogWindow(this);

    allLogSub_ = mdi_->addSubWindow(view);
    allLogSub_->setWindowTitle(tr("总日志窗口（所有窗口的广播日志 + 全局日志）"));
    allLogSub_->setAttribute(Qt::WA_DeleteOnClose, false); // 关闭只是隐藏，连接保持
    allLogSub_->resize(720, 440);
    allLogSub_->show();
    return allLogSub_;
}

void MainWindow::showAllLogWindow()
{
    QMdiSubWindow *sub = ensureAllLogWindow();
    sub->show();
    sub->raise();
    mdi_->setActiveSubWindow(sub);
}

// ---------------------------------------------------------------- 全局开关

void MainWindow::onConsoleToggled(bool enabled)
{
    qtlog::LogHub &hub = qtlog::LogHub::instance();
    hub.setConsoleEnabled(enabled);
    hub.allLogger().info(tr("控制台输出已%1").arg(enabled ? tr("打开") : tr("关闭")));
    statusBar()->showMessage(tr("控制台输出：%1").arg(enabled ? tr("开") : tr("关")), 3000);
}

void MainWindow::onLevelChanged(int levelValue)
{
    const auto level = qtlog::LogLevel(levelValue);
    qtlog::LogHub::instance().setLevel(level);

    if (levelCombo_ && levelCombo_->currentData().toInt() != levelValue) {
        levelCombo_->setCurrentIndex(levelCombo_->findData(levelValue));
    }
    statusBar()->showMessage(tr("全局最低级别：%1").arg(qtlog::logLevelName(level)), 3000);
}

// ---------------------------------------------------------------- 后台线程

void MainWindow::tickFromWorker(const std::shared_ptr<LoggerRegistry> &registry)
{
    QVector<qtlog::WindowLogger> loggers;
    int index = 0;
    {
        std::lock_guard<std::mutex> lock(registry->mutex);
        if (registry->loggers.isEmpty()) {
            return;
        }
        index = ++registry->tickCounter;
        loggers.reserve(registry->loggers.size());
        for (auto it = registry->loggers.constBegin(); it != registry->loggers.constEnd(); ++it) {
            loggers.append(it.value());
        }
    }

    // 每个窗口各打一条（周期 250ms），而不是每 250ms 只挑一个窗口打
    const quintptr tid = reinterpret_cast<quintptr>(QThread::currentThreadId());
    for (int i = 0; i < loggers.size(); ++i) {
        const qtlog::WindowLogger &logger = loggers.at(i);
        if (!logger.isValid()) {
            continue;
        }
        const int seq = index + i;
        const QString message =
            QStringLiteral("worker tick #%1 (tid=%2)").arg(seq).arg(tid);
        switch (seq % 5) {
        case 0: logger.trace(message + QStringLiteral(" trace")); break;
        case 1: logger.debug(message + QStringLiteral(" debug")); break;
        case 2: logger.info(message + QStringLiteral(" info")); break;
        case 3: logger.warn(message + QStringLiteral(" warn")); break;
        default: logger.error(message + QStringLiteral(" error")); break;
        }
    }
}

// ---------------------------------------------------------------- 自检

void MainWindow::startSelfTest(int seconds)
{
    ensureAllLogWindow();
    while (nextId_ <= 3) {
        addChildWindow(); // 保证 3 个业务窗口
    }

    // 确定性的标记日志：广播 vs 专属，便于脚本核对路由
    QHash<QString, qtlog::WindowLogger> loggers;
    {
        std::lock_guard<std::mutex> lock(registry_->mutex);
        loggers = registry_->loggers;
    }
    for (auto it = loggers.constBegin(); it != loggers.constEnd(); ++it) {
        it.value().info(QStringLiteral("selftest-broadcast-%1").arg(it.key()));
        it.value().local().info(QStringLiteral("selftest-local-%1").arg(it.key()));
    }
    qtlog::LogHub::instance().allLogger().info(QStringLiteral("selftest-all-window-self"));

    // 关闭一个窗口：验证动态销毁时的注销与文件句柄释放
    QTimer::singleShot(700, this, [this] {
        if (QMdiSubWindow *sub = findSubWindowFor(QStringLiteral("W3"))) {
            sub->close(); // WA_DeleteOnClose，关闭即销毁
        }
    });
    QTimer::singleShot(1600, this, &MainWindow::writeSelfTestReport);

    if (seconds > 0) {
        QTimer::singleShot(seconds * 1000, QApplication::instance(), &QCoreApplication::quit);
    }
}

QMdiSubWindow *MainWindow::findSubWindowFor(const QString &windowId) const
{
    const QList<QMdiSubWindow *> subs = mdi_->subWindowList();
    for (QMdiSubWindow *sub : subs) {
        if (auto *child = qobject_cast<ChildWindow *>(sub->widget())) {
            if (child->windowId() == windowId) {
                return sub;
            }
        }
    }
    return nullptr;
}

/// 把视图层的结果写进日志目录，便于自动化核对（GUI 子系统下 stdout 通常不可用）
void MainWindow::writeSelfTestReport() const
{
    qtlog::LogHub &hub = qtlog::LogHub::instance();

    QString report;
    QTextStream out(&report);
    out << "registeredWindows=" << hub.windowIds().join(QLatin1Char(',')) << '\n';
    out << "consoleEnabled=" << (hub.isConsoleEnabled() ? "true" : "false") << '\n';
    out << "consoleAttached=" << (qtlog::LogHub::isConsoleAttached() ? "true" : "false") << '\n';
    out << "level=" << qtlog::logLevelName(hub.level())
        << " fileLevel=" << qtlog::logLevelName(hub.fileLevel())
        << " viewLevel=" << qtlog::logLevelName(hub.viewLevel())
        << " consoleLevel=" << qtlog::logLevelName(hub.consoleLevel()) << '\n';
    out << "asyncLogging=" << (hub.isAsyncLogging() ? "true" : "false")
        << " flushEachMessage=" << (hub.flushEachMessage() ? "true" : "false")
        << " flushIntervalSeconds=" << hub.flushIntervalSeconds() << '\n';

    if (qtlog::LogWindow *allView = hub.allLogWindow()) {
        bool hasLocalOnly = false;
        const QVector<qtlog::LogMessage> messages = allView->messages();
        for (const qtlog::LogMessage &message : messages) {
            if (message.localOnly) {
                hasLocalOnly = true;
            }
        }
        out << "allView.messages=" << messages.size() << '\n';
        out << "allView.hasLocalOnly=" << (hasLocalOnly ? "true" : "false") << '\n';
    }

    out << "windowViews:\n";
    const QList<QMdiSubWindow *> subs = mdi_->subWindowList();
    for (QMdiSubWindow *sub : subs) {
        auto *child = qobject_cast<ChildWindow *>(sub->widget());
        if (!child || !child->logView()) {
            continue;
        }
        bool hasLocalOnly = false;
        const QVector<qtlog::LogMessage> messages = child->logView()->messages();
        for (const qtlog::LogMessage &message : messages) {
            if (message.localOnly) {
                hasLocalOnly = true;
            }
        }
        out << "  " << child->windowId() << ": messages=" << messages.size()
            << " hasLocalOnly=" << (hasLocalOnly ? "true" : "false") << '\n';
    }
    out.flush();

    const QString path = hub.logDirectory() + QStringLiteral("/selftest-views.txt");
    QFile file(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        file.write(report.toUtf8());
        file.close();
    }

    // 顺便导出总视图的 HTML，便于核对“按级别着色”
    if (qtlog::LogWindow *allView = hub.allLogWindow()) {
        QFile htmlView(hub.logDirectory() + QStringLiteral("/selftest-allview.html"));
        if (htmlView.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            htmlView.write(allView->textEdit()->document()->toHtml().toUtf8());
        }
    }
}

// ---------------------------------------------------------------- 吞吐压测

void MainWindow::runBenchmark(int linesPerThread, int threadCount)
{
    setAutoLogEnabled(false); // 去掉后台干扰
    qtlog::LogHub &hub = qtlog::LogHub::instance();
    hub.setViewLevel(qtlog::LogLevel::Off); // 只测落盘：不要把日志投递到界面

    while (nextId_ <= 4) {
        addChildWindow();
    }

    QVector<qtlog::WindowLogger> loggers;
    {
        std::lock_guard<std::mutex> lock(registry_->mutex);
        for (auto it = registry_->loggers.constBegin(); it != registry_->loggers.constEnd(); ++it) {
            loggers.append(it.value());
        }
    }
    if (loggers.isEmpty()) {
        qWarning("bench: 没有可用窗口");
        QTimer::singleShot(0, QApplication::instance(), &QCoreApplication::quit);
        return;
    }

    const int threads = qMax(1, threadCount);
    const qint64 total = static_cast<qint64>(threads) * static_cast<qint64>(qMax(0, linesPerThread));

    const auto wallStart = std::chrono::steady_clock::now();
    std::vector<std::thread> pool;
    pool.reserve(static_cast<size_t>(threads));
    for (int t = 0; t < threads; ++t) {
        pool.emplace_back([loggers, t, linesPerThread] {
            const qtlog::WindowLogger logger = loggers.at(t % loggers.size());
            for (int i = 0; i < linesPerThread; ++i) {
                if ((i & 7) == 0) {
                    logger.debug(QStringLiteral("bench #%1-%2 debug frame").arg(t).arg(i));
                } else {
                    logger.info(QStringLiteral("bench #%1-%2 检测结果 OK score=0.98 elapsed=3.2ms")
                                    .arg(t)
                                    .arg(i));
                }
            }
        });
    }
    for (auto &worker : pool) {
        worker.join();
    }
    const auto enqueueMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now() - wallStart)
                               .count();

    // 异步模式下必须等后台线程真正写完，否则数字不可比
    const auto flushStart = std::chrono::steady_clock::now();
    hub.flushAll();
    const auto flushMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - flushStart)
                             .count();

    const qint64 totalMs = enqueueMs + flushMs;
    // 用 sink 内部计数统计写入量：Windows 上“目录项里的文件大小”对仍在写的文件会延迟更新
    const qint64 bytes = hub.logFileBytes();

    QString report;
    QTextStream out(&report);
    out << "asyncLogging=" << (hub.isAsyncLogging() ? "true" : "false") << '\n';
    out << "flushEachMessage=" << (hub.flushEachMessage() ? "true" : "false")
        << " flushIntervalSeconds=" << hub.flushIntervalSeconds() << '\n';
    out << "fileLevel=" << qtlog::logLevelName(hub.fileLevel())
        << " windowCount=" << loggers.size() << '\n';
    out << "threads=" << threads << " linesPerThread=" << linesPerThread << " totalLines=" << total
        << '\n';
    out << "enqueueMs=" << enqueueMs << " flushMs=" << flushMs << " totalMs=" << totalMs << '\n';
    out << "linesPerSecond=" << (totalMs > 0 ? total * 1000 / totalMs : 0) << '\n';
    out << "microsecondsPerLine="
        << (total > 0 ? static_cast<double>(totalMs) * 1000.0 / static_cast<double>(total) : 0.0)
        << '\n';
    out << "logBytes=" << bytes << " bytesPerLine=" << (total > 0 ? bytes / total : 0) << '\n';
    out.flush();

    QFile file(hub.logDirectory() + QStringLiteral("/bench-result.txt"));
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        file.write(report.toUtf8());
    }

    QTimer::singleShot(0, QApplication::instance(), &QCoreApplication::quit);
}
