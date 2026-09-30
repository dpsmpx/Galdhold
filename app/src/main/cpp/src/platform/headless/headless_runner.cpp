/**
 * @file headless_runner.cpp
 * @brief Платформа без окна: для CI и автоматических прогонов.
 */
#include "headless_runner.h"
#include "../../core/job_system.h"
#include "../../core/log.h"
#include <vector>

namespace platform {

void NoWindow::vulkanExtensions(std::vector<const char*>& out) const {
    if (!drawing()) return;
    out.push_back(VK_KHR_SURFACE_EXTENSION_NAME);
    out.push_back(VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME);
}

bool NoWindow::createSurface(VkInstance instance, VkSurfaceKHR* out) const {
    if (!drawing()) return false;
    // Функция расширения: загрузчик её не экспортирует, берём у экземпляра.
    auto create = (PFN_vkCreateHeadlessSurfaceEXT)vkGetInstanceProcAddr(
        instance, "vkCreateHeadlessSurfaceEXT");
    if (!create) {
        LOGE("без окна: драйвер не умеет поверхность без экрана (VK_EXT_headless_surface)");
        return false;
    }
    VkHeadlessSurfaceCreateInfoEXT ci{VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT};
    return create(instance, &ci, nullptr, out) == VK_SUCCESS;
}

u32 runHeadless(HeadlessPlatform& platform, App& a, u32 maxFrames) {
    const bool ownJobs = !jobs::gJobs.running();
    if (ownJobs) jobs::gJobs.start();

    const bool drawing = platform.window.drawing();
    if (drawing) {
        a.onWindowInit();
        a.onFocus(true);
    }

    u32 frames = 0;
    while (frames < maxFrames && !a.wantsQuit() && a.wantsFrames()) {
        a.frame();
        ++frames;
    }
    if (drawing) a.onWindowTerm();
    a.shutdown();

    if (ownJobs) jobs::gJobs.stop();
    return frames;
}

} // namespace platform
