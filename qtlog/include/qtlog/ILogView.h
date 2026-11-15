#pragma once

#include "qtlog/LogLevel.h"
#include "qtlog/LogMessage.h"
#include "qtlog/qtlog_export.h"

namespace qtlog {

/// 日志视图接口。
///
/// 任何控件（QWidget 子类）——甚至不是 QObject 的适配器——只要实现这几个方法，
/// 就能当日志视图用：由 LogHub 把日志投递给它，完全不需要继承 LogWindow。
///
/// 绑定方式：
/// @code
///   // 自己的控件
///   class TableLogView : public QTableWidget, public qtlog::ILogView { ... };
///
///   auto wlog = hub.createWindowLogger(&anotherView); // 创建窗口时就绑定（自动数字 id）
///   hub.setWindowView(wlog.windowId(), table);        // 替换/绑定视图
///   hub.addWindowView(wlog.windowId(), &thirdView);   // 同一日志再显示到一个窗口
/// @endcode
///
/// 线程：这些方法只在 GUI 线程被调用（LogHub 内部用队列连接投递，跨线程安全）。
///
/// 生命周期：
///   - 视图是 QObject（QWidget 都是）时，LogHub 用 QPointer 跟踪，控件销毁后自动解绑，
///     队列里还没处理的事件也会被一并丢弃，不需要手工善后；
///   - 视图不是 QObject 时，必须在销毁前显式解绑
///     （setWindowView(id, nullptr) / setAllLogView(nullptr)）。
class QTLOG_API ILogView {
public:
    virtual ~ILogView();

    /// 追加一条日志（只在 GUI 线程调用）
    virtual void appendMessage(const LogMessage &message) = 0;

    /// 清空已有显示
    virtual void clearView() = 0;

    /// LogHub::setViewMinLevel() 的统一入口（只影响显示，不影响落盘）
    virtual void setViewMinLevel(LogLevel level) = 0;

    /// LogHub::createLogWindow() 用来套用 LogConfig::maxViewMessages；不需要可忽略
    virtual void setMaxViewMessages(int count);
};

} // namespace qtlog
