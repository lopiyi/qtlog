#include "qtlog/ILogView.h"

#include <QtGlobal>

// 析构与默认实现都放在这里（不在头文件内联）：
// 这样 vtable / type_info 只在 qtlog.dll 里生成一份，跨 DLL 的 dynamic_cast 才可靠。

namespace qtlog {

ILogView::~ILogView() = default;

void ILogView::setMaxViewMessages(int count)
{
    Q_UNUSED(count);
}

} // namespace qtlog
