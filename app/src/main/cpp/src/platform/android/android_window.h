/**
 * @file android_window.h
 * @brief Платформа Android: окно ANativeWindow.
 */
#pragma once
#include "../window.h"
#include <vector>

struct ANativeWindow;

namespace platform {

/// Окно Android. Само окно принадлежит системе: оно приходит с
/// APP_CMD_INIT_WINDOW и уходит с APP_CMD_TERM_WINDOW.
class AndroidWindow final : public Window {
public:
    explicit AndroidWindow(ANativeWindow* w = nullptr) : window_(w) {}
    void reset(ANativeWindow* w) { window_ = w; }
    ANativeWindow* native() const { return window_; }

    i32  width() const override;
    i32  height() const override;
    void vulkanExtensions(std::vector<const char*>& out) const override;
    bool createSurface(VkInstance instance, VkSurfaceKHR* out) const override;
    /// ANativeWindow_setFrameRate — Android 11+; на старых — false.
    bool requestFrameRate(f32 fps) const override;
    /// Вырез камеры: его присылает Java (EngineActivity, слушатель
    /// отступов окна) — с API 35 окно всегда заходит под вырез.
    SafeArea safeArea() const override;
    /// Частота экрана: её присылает Java (EngineActivity) — наибольшая
    /// из режимов экрана при нынешнем разрешении.
    f32 refreshRate() const override;
    f32 thermalHeadroom() const override;

private:
    ANativeWindow* window_ = nullptr;
};

} // namespace platform
