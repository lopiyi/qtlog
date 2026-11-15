// 与 plugin_a 同构，用来验证“多个外挂 DLL 各自登记窗口”的效果
#include <qtlog/qtlog.h>

namespace {
int g_counter = 0;
} // namespace

extern "C" void multidll_plugin_b_run()
{
    qtlog::LogHub &hub = qtlog::LogHub::instance();

    static qtlog::WindowLogger logger = hub.createWindowLogger(nullptr);
    static const bool initialized = [&hub] {
        hub.setWindowDisplayName(logger.windowId(), QStringLiteral("PluginB"));
        return true;
    }();
    (void)initialized;

    ++g_counter;
    logger.info(QStringLiteral("PluginB: 广播 #%1（来自插件 DLL B）").arg(g_counter));
    logger.warn(QStringLiteral("PluginB: 警告 #%1（来自插件 DLL B）").arg(g_counter));
}
