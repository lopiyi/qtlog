#pragma once

#include <memory>

#include <QObject>
#include <QString>
#include <QStringList>

#include "qtlog/LogConfig.h"
#include "qtlog/LogLevel.h"
#include "qtlog/WindowLogger.h"
#include "qtlog/qtlog_export.h"

class QWidget;

namespace qtlog {

class LogWindow;

/// 日志中枢（全局单例）。
///
/// 最简用法：
/// @code
///   auto &hub = qtlog::LogHub::instance();
///   hub.initialize();                       // 幂等；也可省略（首次使用时自动初始化）
///
///   hub.setAllLogWindow(allLogView);        // 总日志视图（任意 LogWindow 都能当视图）
///   auto wlog = hub.createWindowLogger("W1", windowLogView);
///   wlog.info("广播日志");                   // → 本窗口 + 总窗口 + 两个文件 (+控制台)
///   wlog.local().info("专属日志");            // → 只有本窗口 + 本窗口文件
///   hub.destroyWindowLogger("W1");          // 窗口销毁时调用
/// @endcode
///
/// 线程约定：窗口管理类接口（createWindowLogger / destroyWindowLogger /
/// setAllLogWindow / setLevel / setConsoleEnabled）请在 GUI 线程调用；
/// WindowLogger 的日志方法可以在任意线程调用（内部通过 Qt 队列投递到 GUI 线程渲染）。
class QTLOG_API LogHub : public QObject {
    Q_OBJECT

public:
    static LogHub &instance();

    // ---------------- 配置与生命周期 ----------------
    void configure(const LogConfig &config);      ///< 必须在 initialize() 之前调用
    const LogConfig &config() const;
    bool isInitialized() const;
    bool initialize();                            ///< 幂等；返回是否可用
    void shutdown();

    // ---------------- 全局设置 ----------------
    void setLevel(LogLevel level);                ///< 全局最低级别（logger 级总闸）
    LogLevel level() const;

    // ---------------- 各通道自己的级别（可单独设置）----------------
    void setFileLevel(LogLevel level);            ///< 落盘（窗口文件 + 总文件）
    LogLevel fileLevel() const;
    void setViewLevel(LogLevel level);            ///< UI 视图（低于它的日志不投递给界面）
    LogLevel viewLevel() const;
    void setConsoleLevel(LogLevel level);         ///< 控制台
    LogLevel consoleLevel() const;
    /// 统一设置所有已注册视图的“显示过滤”：日志仍会保留在视图里，只是不显示（可随时切换查看）
    void setViewMinLevel(LogLevel level);

    // ---------------- 落盘策略 ----------------
    void setFlushEachMessage(bool enabled);       ///< 每条日志立即落盘
    bool flushEachMessage() const;
    void setFlushIntervalSeconds(int seconds);    ///< 周期 flush（秒），0 = 关闭
    int flushIntervalSeconds() const;
    bool isAsyncLogging() const;                  ///< 是否异步写入（初始化时决定，不可运行时切换）

    // ---------------- 崩溃兜底 ----------------
    /// 安装崩溃处理器：进程未处理异常（访问冲突等）/未捕获的 C++ 异常发生时，
    /// 尽力把日志刷到磁盘并写一条 critical 记录。内部用 tryLock，拿不到锁就放弃，不会卡死进程。
    /// 注意：只对“进程还有一口气”的崩溃有效；断电这种场景需要 fsync（本库不做）。
    void installCrashHandler();
    bool isCrashHandlerInstalled() const;
    /// 崩溃路径下刷盘 + 记录（一般不用自己调；可在自己的 crash handler 里调用）
    void flushOnCrash(const QString &reason);
    void setConsoleEnabled(bool enabled);         ///< 运行时开关控制台输出
    bool isConsoleEnabled() const;
    /// 当前进程是否已有可用控制台（供 UI 显示用）
    static bool isConsoleAttached();
    void flushAll();

    // ---------------- 总日志 ----------------
    /// 按当前配置创建一个日志视图控件（应用 maxViewMessages 等）
    LogWindow *createLogWindow(QWidget *parent = nullptr);
    LogWindow *createAllLogWindow(QWidget *parent = nullptr);
    void setAllLogWindow(LogWindow *window);
    LogWindow *allLogWindow() const;
    WindowLogger allLogger();               ///< 总日志通道：不创建任何窗口也能用（会自动初始化）

    // ---------------- 每个窗口 ----------------
    WindowLogger createWindowLogger(const QString &windowId, LogWindow *view = nullptr);
    void setWindowView(const QString &windowId, LogWindow *view);
    void destroyWindowLogger(const QString &windowId);
    bool hasWindowLogger(const QString &windowId) const;
    QStringList windowIds() const;

    // ---------------- 文件 ----------------
    QString logDirectory() const;
    QString logFilePath(const QString &windowId) const;
    /// 当前所有日志文件已写入的字节数合计（不含滚动历史文件）
    qint64 logFileBytes() const;

signals:
    void windowLoggerCreated(const QString &windowId);
    void windowLoggerDestroyed(const QString &windowId);
    void consoleEnabledChanged(bool enabled);

private:
    explicit LogHub(QObject *parent = nullptr);
    ~LogHub() override;
    LogHub(const LogHub &) = delete;
    LogHub &operator=(const LogHub &) = delete;

    struct Impl;
    struct WindowEntry;

    bool initializeLocked();
    WindowLogger createWindowLoggerLocked(const QString &windowId, LogWindow *view);
    bool destroyWindowLoggerLocked(const QString &windowId);
    QString filePathForLocked(const QString &windowId) const;

    std::unique_ptr<Impl> impl_;
};

} // namespace qtlog
