#include "LogClock.h"

#include <atomic>

#include "qtlog/Testing.h"

namespace qtlog {
namespace detail {

namespace {

/// 0 表示未覆盖；否则为 QDate 的儒略日。原子读写，日志热路径无需加锁。
std::atomic<int> g_overrideJulianDay{0};

} // namespace

QDate currentDate()
{
    const int overridden = g_overrideJulianDay.load(std::memory_order_acquire);
    if (overridden != 0) {
        return QDate::fromJulianDay(overridden);
    }
    return QDate::currentDate();
}

void setCurrentDateForTesting(const QDate &date)
{
    g_overrideJulianDay.store(date.isValid() ? date.toJulianDay() : 0,
                              std::memory_order_release);
}

} // namespace detail

namespace testing {

void setCurrentDate(const QDate &date)
{
    detail::setCurrentDateForTesting(date);
}

QDate currentDate()
{
    return detail::currentDate();
}

} // namespace testing
} // namespace qtlog
