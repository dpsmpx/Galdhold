/**
 * @file window.h
 * @brief Платформа: окно, в которое рисует Vulkan.
 */
#pragma once
#include "../core/types.h"
#include <vulkan/vulkan.h>
#include <vector>

namespace platform {

/// Окно, в которое рисует движок. Его даёт платформа: на Android —
/// ANativeWindow, на компьютере — окно SDL. Vulkan-контекст знает о нём
/// только то, что здесь: размер, нужные расширения и как создать
/// поверхность.
class Window {
public:
    virtual ~Window() = default;

    /// Размер окна в пикселях.
    virtual i32 width() const = 0;
    virtual i32 height() const = 0;

    /// Расширения экземпляра Vulkan, без которых поверхность в этом
    /// окне не создать (VK_KHR_surface и платформенное).
    virtual void vulkanExtensions(std::vector<const char*>& out) const = 0;
    /// Создать поверхность Vulkan в этом окне.
    virtual bool createSurface(VkInstance instance, VkSurfaceKHR* out) const = 0;

    /// Попросить у экрана частоту обновления; 0 — без предпочтения.
    /// false — платформа так не умеет или экран не согласился.
    virtual bool requestFrameRate(f32 fps) const { (void)fps; return false; }

    /// Захват курсора: курсор скрыт и не упирается в край окна, мышь
    /// присылает только приращения — так смотрят мышью. Без мыши
    /// (телефон) — ничего.
    virtual void setMouseCaptured(bool on) { (void)on; }
    virtual bool mouseCaptured() const { return false; }
    /// Принимать набранный с клавиатуры текст (App::onText) — на время
    /// поля ввода. Система может показать свой способ ввода.
    virtual void setTextInput(bool on) { (void)on; }
};

} // namespace platform
