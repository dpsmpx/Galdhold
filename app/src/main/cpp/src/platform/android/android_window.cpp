/**
 * @file android_window.cpp
 * @brief Платформа Android: окно ANativeWindow.
 */
#include "android_window.h"
#include "../../core/log.h"
#include <android/native_window.h>
#include <dlfcn.h>
#include <jni.h>
#include <atomic>
#include <vector>

namespace platform {

namespace {

/// Безопасная область: пишет поток интерфейса Java, читает поток игры.
/// Четыре числа приходят вместе, но читаются по одному; смесь старых и
/// новых живёт один кадр — следующий перестроит раскладку по новым.
std::atomic<i32> gSafeLeft{0}, gSafeTop{0}, gSafeRight{0}, gSafeBottom{0};
/// Частота экрана, Гц; 0 — Java ещё не прислала.
std::atomic<f32> gRefreshHz{0.f};
/// Запас по теплу (PERF-011); меньше нуля — Java не прислала.
std::atomic<f32> gThermalHeadroom{-1.f};

} // namespace

f32 AndroidWindow::refreshRate() const {
    return gRefreshHz.load(std::memory_order_relaxed);
}

f32 AndroidWindow::thermalHeadroom() const {
    return gThermalHeadroom.load(std::memory_order_relaxed);
}

SafeArea AndroidWindow::safeArea() const {
    return { gSafeLeft.load(std::memory_order_relaxed), gSafeTop.load(std::memory_order_relaxed),
             gSafeRight.load(std::memory_order_relaxed), gSafeBottom.load(std::memory_order_relaxed) };
}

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

/// Вырез камеры от активности движка (EngineActivity.nativeSafeInsets):
/// безопасные отступы в пикселях окна. С API 35 окно игры всегда заходит
/// под вырез, и без них кнопки у края оказывались под камерой.
extern "C" JNIEXPORT void JNICALL
Java_voxel_engine_EngineActivity_nativeSafeInsets(JNIEnv*, jclass,
                                                  jint left, jint top, jint right, jint bottom) {
    using namespace platform;
    gSafeLeft.store(left, std::memory_order_relaxed);
    gSafeTop.store(top, std::memory_order_relaxed);
    gSafeRight.store(right, std::memory_order_relaxed);
    gSafeBottom.store(bottom, std::memory_order_relaxed);
}

/// Частота экрана от активности движка (EngineActivity.nativeScreenRefresh):
/// наибольшая, какую экран умеет при нынешнем разрешении. По ней игра
/// ставит цель частоты кадров (config::framePacing, Р15).
extern "C" JNIEXPORT void JNICALL
Java_voxel_engine_EngineActivity_nativeScreenRefresh(JNIEnv*, jclass, jfloat hz) {
    platform::gRefreshHz.store(hz > 0.f ? (f32)hz : 0.f, std::memory_order_relaxed);
}

/// Запас по теплу от активности движка (EngineActivity.nativeThermalHeadroom,
/// Android 11+, раз в 10 с): по нему игра заранее опускает предел кадров
/// (config::thermalFpsCap, PERF-011). NaN и минус — «неизвестен».
extern "C" JNIEXPORT void JNICALL
Java_voxel_engine_EngineActivity_nativeThermalHeadroom(JNIEnv*, jclass, jfloat headroom) {
    platform::gThermalHeadroom.store(headroom >= 0.f ? (f32)headroom : -1.f,
                                     std::memory_order_relaxed);
}
