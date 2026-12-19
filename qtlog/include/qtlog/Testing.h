#pragma once

#include <QDate>

#include "qtlog/qtlog_export.h"

namespace qtlog {
namespace testing {

/// 仅供自动化测试：覆盖库内日志滚动/命名使用的“当前日期”。
///
/// 传入有效日期后，RollingFileSink 的跨日判断、日期文件名和 LogHub::logFilePath
/// 的预测路径都会使用该日期；传入 QDate()（无效日期）恢复系统日期。
/// 生产代码不应调用本接口；它不会改变系统时钟，只替换库内日期来源。
QTLOG_API void setCurrentDate(const QDate &date);

/// 仅供自动化测试：返回库内当前生效的日期（覆盖值或系统日期）。
QTLOG_API QDate currentDate();

} // namespace testing
} // namespace qtlog
