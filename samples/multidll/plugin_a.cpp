// 插件里的日志写法与普通模块完全一样：拿 LogHub 单例，登记自己的窗口，写日志。
#include <qtlog/qtlog.h>

namespace {
int g_counter = 0;
} // namespace

extern "C" void multidll_plugin_a_run()
{
    qtlog::LogHub &hub = qtlog::LogHub::instance();

    // 插件 DLL 里静态持有日志句柄是安全的（句柄是值语义，内部 shared_ptr）
    static qtlog::WindowLogger logger = hub.createWindowLogger(nullptr);
    static const bool initialized = [&hub] {
        hub.setWindowDisplayName(logger.windowId(), QStringLiteral("PluginA"));
        return true;
    }();
    (void)initialized;

    ++g_counter;
    logger.info(QStringLiteral("PluginA: 广播 #%1（来自插件 DLL A）").arg(g_counter));
    logger.local().info(QStringLiteral("PluginA: 专属 #%1（只进本窗口文件）").arg(g_counter));
}
