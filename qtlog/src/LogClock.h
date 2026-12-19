#pragma once

#include <QDate>

namespace qtlog {
namespace detail {

/// 库内统一的“当前日期”来源。默认读取系统日期；自动化测试可通过
/// qtlog::testing::setCurrentDate 覆盖，以确定性地驱动跨午夜切换。
QDate currentDate();

/// 传入无效 QDate 恢复系统日期。
void setCurrentDateForTesting(const QDate &date);

} // namespace detail
} // namespace qtlog
