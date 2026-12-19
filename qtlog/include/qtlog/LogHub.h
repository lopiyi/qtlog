#pragma once

#include <memory>

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include "qtlog/ILogView.h"
#include "qtlog/LogConfig.h"
#include "qtlog/LogLevel.h"
#include "qtlog/LoggerOptions.h"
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
///   hub.setAllLogView(allLogView);          // 总日志视图（任意 ILogView；LogWindow 是最常用的实现）
///   auto wlog = hub.createWindowLogger(windowLogView); // 自动分配数字 id（"1"、"2"…）
///   wlog.info("广播日志");                   // → 本窗口 + 总窗口 + 两个文件 (+控制台)
///   wlog.local().info("专属日志");            // → 只有本窗口 + 本窗口文件
///   hub.destroyWindowLogger(wlog.windowId()); // 窗口销毁时调用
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

    // ---------------- 环形回放缓冲 ----------------
    /// 每个通道（总日志 + 每个窗口）保留的最近条数；视图销毁后重新绑定会回放。
    /// 0 = 关闭。日志文件不受影响，始终完整。
    void setReplayBufferSize(int count);
    int replayBufferSize() const;

    // ---------------- 运行时格式 ----------------
    /// 运行时修改文件行格式（spdlog pattern）；对已存在的窗口文件和总文件立即生效。
    /// 想显示源码位置可用 %s（文件名）/ %#（行号）/ %!（函数名）/ %@（文件:行）。
    void setFilePattern(const QString &pattern);
    QString filePattern() const;
    /// 运行时修改控制台行格式（spdlog pattern）
    void setConsolePattern(const QString &pattern);
    QString consolePattern() const;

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
    /// 按当前配置创建一个内置视图控件（应用 maxViewMessages 等）
    LogWindow *createLogWindow(QWidget *parent = nullptr);
    LogWindow *createAllLogWindow(QWidget *parent = nullptr);

    /// 绑定总日志视图 —— 任何 ILogView 实现都行（自己写的控件也能当视图）
    void setAllLogView(ILogView *view);
    ILogView *allLogView() const;
    /// 兼容写法：LogWindow 本身实现了 ILogView，直接传即可
    void setAllLogWindow(LogWindow *window);
    /// 当前总视图；绑定的不是 LogWindow（自定义视图）时返回 nullptr
    LogWindow *allLogWindow() const;

    WindowLogger allLogger();               ///< 总日志通道：不创建任何窗口也能用（会自动初始化）

    // ---------------- 每个窗口 ----------------
    /// 创建窗口日志通道，自动分配数字 id（"1"、"2"…，只递增；销毁后不复用）。
    /// id 固定不变，用于 logger 名/路由；显示名用 setWindowDisplayName() 随时改。
    WindowLogger createWindowLogger(ILogView *view);
    /// 替换该窗口的视图（只保留这一个）。要追加视图用 addWindowView()。
    void setWindowView(const QString &windowId, ILogView *view);
    /// 给同一个窗口日志通道再绑定一个视图：同一份日志可以显示在多个窗口。
    /// 新视图会先回放环形缓冲里的历史；文件仍然只有该窗口的一份。
    void addWindowView(const QString &windowId, ILogView *view);
    /// 解绑某个视图（不影响同一窗口的其它视图）
    void removeWindowView(const QString &windowId, ILogView *view);
    void destroyWindowLogger(const QString &windowId);
    bool hasWindowLogger(const QString &windowId) const;
    QStringList windowIds() const;

    // ---------------- 稳定 ID 多级日志通道 ----------------
    /// 创建或复用稳定 ID 通道。
    ///  - 首次创建：parentId 必须已存在；parentMinLevel 是向直接父级传播的最低级别；
    ///    displayName 决定可读文件名（清洗后），空则回退为 id。
    ///  - 相同 ID、父级、门槛、显示名重复获取：返回同一通道的有效句柄，复用写入器/文件/缓冲，
    ///    不重复发 windowLoggerCreated；view 非空且未绑定过时按 addWindowView 语义追加并回放。
    ///  - 相同 ID 但配置不一致、ID 非法、父级不存在/自挂载/循环、文件名冲突、打开文件失败：
    ///    返回无效句柄，error 给出原因；不修改旧通道，不留半注册状态。
    WindowLogger getOrCreateLogger(const LoggerOptions &options, QString *error = nullptr);
    /// 查询已创建的通道；不初始化、不分配资源。ALL 返回根通道句柄（已初始化时），未知 ID 返回无效句柄。
    WindowLogger logger(const QString &id) const;
    /// 直属父级 ID；根 ALL 与未知 ID 返回空字符串（可用 hasWindowLogger/logger 区分）。
    QString parentId(const QString &id) const;
    /// 只返回直接子级（按创建顺序）；根 ALL 返回全部顶层通道；未知 ID/叶子返回空列表。
    QStringList children(const QString &id) const;
    /// 可诊断失败的销毁入口：有子通道时拒绝（保留整棵树）；成功后稳定通道的旧句柄失效。
    /// ALL 根不能单独销毁（走 shutdown()）。
    bool tryDestroyWindowLogger(const QString &id, QString *error = nullptr);
    /// 安全改名（稳定 ID 通道必须走这条路径）：保留 ID、父级、句柄与视图；
    /// 当前活动文件同步改名，历史归档不改名；目标被其它通道占用或已有同名文件/归属不明时拒绝，
    /// 失败时原显示名、注册信息与 logFilePath 保持不变。displayName 为空表示恢复为 id。
    bool renameWindowLogger(const QString &id, const QString &displayName, QString *error = nullptr);

    // ---------------- 窗口显示名 ----------------
    /// 设置窗口显示名（默认等于窗口 id）。视图里的 [来源]、窗口日志文件名
    /// 和文件内容里的 %n 都会使用显示名；logger 名（路由 id）保持不变。
    /// 当前正在写的日志文件会改名到 <displayName>_<日期>.log，历史滚动文件保留原名；
    /// displayName 为空表示恢复 windowId。显示名不能与 ALL 或其它窗口的文件名冲突。
    void setWindowDisplayName(const QString &windowId, const QString &displayName);
    QString windowDisplayName(const QString &windowId) const;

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
    /// 内部使用：id 由 createWindowLogger(ILogView*) 自动分配，不对外暴露
    WindowLogger createWindowLogger(const QString &windowId, ILogView *view);
    WindowLogger createWindowLoggerLocked(const QString &windowId,
                                          ILogView *view,
                                          QVector<LogMessage> *replayOut);
    WindowLogger createEntryLocked(const LoggerOptions &options,
                                   bool stable,
                                   QVector<LogMessage> *replayOut,
                                   bool *created,
                                   QString *error);
    void retireEntry(const std::shared_ptr<WindowEntry> &entry);
    bool renameWindowLoggerInternal(const QString &id,
                                    const QString &displayName,
                                    bool strict,
                                    QString *error);
    QString filePathForLocked(const QString &windowId) const;

    std::unique_ptr<Impl> impl_;
};

} // namespace qtlog
