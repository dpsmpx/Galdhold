/**
 * @file android_window.cpp
 * @brief Платформа Android: окно ANativeWindow.
 */
#include "android_window.h"
#include "../../core/log.h"
#include <android/native_window.h>
#include <dlfcn.h>
#include <vector>

namespace platform {

i32 AndroidWindow::width() const {
    return window_ ? ANativeWindow_getWidth(window_) : 0;
}

i32 AndroidWindow::height() const {
    return window_ ? ANativeWindow_getHeight(window_) : 0;
}

void AndroidWindow::vulkanExtensions(std::vector<const char*>& out) const {
    out.push_back("VK_KHR_surface");
    out.push_back("VK_KHR_android_surface");
}

bool AndroidWindow::createSurface(VkInstance instance, VkSurfaceKHR* out) const {
    if (!window_) return false;
    VkAndroidSurfaceCreateInfoKHR ci{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
    ci.window = window_;
    const VkResult r = vkCreateAndroidSurfaceKHR(instance, &ci, nullptr, out);
    if (r != VK_SUCCESS) LOGE("vkCreateAndroidSurfaceKHR: %d", (int)r);
    return r == VK_SUCCESS;
}

bool AndroidWindow::requestFrameRate(f32 fps) const {
    if (!window_) return false;
    // Функция появилась в Android 11 (API 30), а игра идёт и на 7-м:
    // прямой вызов не дал бы загрузиться библиотеке на старых
    // телефонах. Ищем её сами.
    using SetFrameRate = int32_t (*)(ANativeWindow*, float, int8_t);
    static SetFrameRate fn = []() -> SetFrameRate {
        void* lib = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
        return lib ? (SetFrameRate)dlsym(lib, "ANativeWindow_setFrameRate") : nullptr;
    }();
    if (!fn) return false;
    // 0 — ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_DEFAULT.
    const int32_t r = fn(window_, fps, 0);
    if (r != 0) LOGW("Экран: частота %.0f не принята (%d)", (double)fps, (int)r);
    return r == 0;
}

} // namespace platform
