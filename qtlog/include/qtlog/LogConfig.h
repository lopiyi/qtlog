#pragma once

#include <QString>

#include "qtlog/LogLevel.h"

namespace qtlog {

/// 日志中枢的配置。请在 LogHub::initialize() 之前通过 LogHub::configure() 设置。
struct LogConfig {
    /// 日志目录；留空则用 <可执行文件目录>/logs
    QString directory;

    /// 文件里的行格式（spdlog pattern，纯文本，不带颜色）
    /// 默认紧凑不对齐；想让级别/来源列对齐就写成 `[%-8l] [%-8n]`（补到 8 宽，正文起始列一致）
    QString filePattern = QStringLiteral("[%Y-%m-%d %H:%M:%S.%e] [%l] [%n] %v");

    /// 控制台里的行格式
    QString consolePattern = QStringLiteral("[%H:%M:%S.%e] [%l] [%n] %v");

    /// 全局最低级别（logger 级的“总闸”，低于它的日志任何通道都拿不到）
    LogLevel level = LogLevel::Trace;

    // ---------------- 各通道自己的最低级别（sink 级过滤，可单独设置）----------------
    /// 落盘（窗口文件 + 总文件）
    LogLevel fileLevel = LogLevel::Trace;
    /// UI 视图（低于它的日志根本不会送到界面）
    LogLevel viewLevel = LogLevel::Trace;
    /// 控制台
    LogLevel consoleLevel = LogLevel::Trace;

    /// 是否输出到控制台（GUI 程序默认没有控制台，打开时会动态创建）
    bool consoleEnabled = false;

    /// 控制台是否使用颜色
    bool colorizeConsole = true;

    /// 启动时清空已有的日志文件（false = 续写/追加，默认）
    bool truncateOnStart = false;

    /// 文件名带日期：`<窗口id>_yyyy-MM-dd.log`，跨天自动切换到新日期的文件
    bool dateInFileName = true;

    /// 单个日志文件大小上限（字节），0 = 不限
    qint64 maxFileSize = 8 * 1024 * 1024;

    /// 单个日志文件行数上限，0 = 不限（按“条”统计）
    int maxFileLines = 0;

    /// 滚动后保留的历史文件个数（不含当前文件），0 = 不留历史
    int maxHistoryFiles = 5;

    /// 每条日志都立即 flush 到磁盘（实时写盘，默认开启）
    bool flushEachMessage = true;

    /// 周期性 flush 的间隔（秒），0 = 关闭。可与 flushEachMessage 叠加使用
    int flushIntervalSeconds = 0;

    // ---------------- 写入模式 ----------------
    /// true = 异步写盘（spdlog async_logger + 线程池），适合高频日志；
    /// 需在 initialize() 之前配置，运行中无法切换；异步下“每条 flush”只是请求后台尽快写。
    bool asyncLogging = false;
    /// 异步队列容量
    int asyncQueueSize = 8192;
    /// 异步后台线程数
    int asyncThreadCount = 1;

    /// 每个日志视图保留的最大条数，<=0 表示不限制
    int maxViewMessages = 5000;

    /// 每个日志通道（总日志 + 每个窗口）保留的最近条数，用于视图销毁后重新绑定时的回放。
    /// 0 = 关闭环形缓冲（不占额外内存）；日志文件不受影响，始终完整。
    int replayBufferSize = 2000;
};

} // namespace qtlog
