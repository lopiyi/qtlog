#pragma once

#include <QDateTime>
#include <QMetaType>
#include <QString>

#include "qtlog/LogLevel.h"

namespace qtlog {

/// 一条日志（已从 spdlog 的 log_msg 转成 Qt 友好的形式）。
/// 通过信号槽跨线程投递，因此必须是可拷贝的值类型。
struct LogMessage {
    QString windowId;      ///< 来源窗口 id；总日志窗口自己的日志为 "ALL"
    QString sourceName;    ///< UI 显示名（默认等于 windowId，可用 LogHub::setWindowDisplayName 改）
    QString loggerName;    ///< spdlog logger 名，例如 "W1" / "W1.local"
    QString text;          ///< 正文
    LogLevel level = LogLevel::Info;
    QDateTime time;
    qint64 threadId = 0;
    bool localOnly = false; ///< 是否专属日志（只在本窗口显示/落文件）

    // ---------------- 源码位置（由 QTLOG_INFO 等宏填充）----------------
    QString sourceFile;      ///< 源码文件（来自 __FILE__；未用宏记录时为空）
    QString sourceFunction;  ///< 函数名（来自 __func__；未用宏记录时为空）
    int sourceLine = 0;      ///< 源码行号；0 = 未知
    quint64 sequence = 0;    ///< 同一视图通道内的序号（环形缓冲回放去重用）
};

} // namespace qtlog

Q_DECLARE_METATYPE(qtlog::LogMessage)
