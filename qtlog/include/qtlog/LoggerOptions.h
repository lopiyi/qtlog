#pragma once

#include <QString>

#include "qtlog/LogLevel.h"

namespace qtlog {

class ILogView;

/// 创建/获取一个稳定 ID 日志通道时使用的选项。
///
/// id 由调用方提供并在单个 LogHub 内保持唯一、稳定；displayName 只用于可读的
/// 视图来源和日志文件名，不会改变路由身份。parentId 指向直属父通道（根为 "ALL"），
/// parentMinLevel 是从本通道向直接父级传播的最低级别。
struct LoggerOptions {
    QString id;                                  ///< 持久身份（必填，不能是空白/ALL/以 .local 结尾）
    QString displayName;                         ///< 人类可读名称；空则回退为 id
    QString parentId = QStringLiteral("ALL");    ///< 直属父通道 ID；默认挂到根 ALL
    LogLevel parentMinLevel = LogLevel::Trace;   ///< 向父级传播的最低级别；Off = 不向上传播
    ILogView *view = nullptr;                    ///< 可选的初始视图；nullptr 表示只落盘/只缓冲
};

} // namespace qtlog
