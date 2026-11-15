#pragma once

#include <QHash>
#include <QReadWriteLock>
#include <QString>

namespace qtlog {
namespace detail {

/// 窗口 id → 显示名。
///
/// 视图、窗口日志文件和总日志文件共用同一份映射：
/// UI 里的 `[来源]`、文件内容里的 `%n`、窗口日志的文件名都会用显示名；
/// logger 名（路由 id）保持不变，所以现有句柄和窗口管理接口不受影响。
///
/// 日志线程会并发读取，因此用读写锁保护。
class DisplayNameMap {
public:
    QString nameFor(const QString &windowId) const
    {
        QReadLocker locker(&lock_);
        return names_.value(windowId, windowId);
    }

    void setName(const QString &windowId, const QString &displayName)
    {
        QWriteLocker locker(&lock_);
        if (displayName.isEmpty()) {
            names_.remove(windowId);
        } else {
            names_.insert(windowId, displayName);
        }
    }

private:
    mutable QReadWriteLock lock_;
    QHash<QString, QString> names_;
};

} // namespace detail
} // namespace qtlog
