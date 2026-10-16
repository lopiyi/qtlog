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
    QString loggerName;    ///< spdlog logger 名，例如 "W1" / "W1.local"
    QString text;          ///< 正文
    LogLevel level = LogLevel::Info;
    QDateTime time;
    qint64 threadId = 0;
    bool localOnly = false; ///< 是否专属日志（只在本窗口显示/落文件）
};

} // namespace qtlog

Q_DECLARE_METATYPE(qtlog::LogMessage)
