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
};

} // namespace platform
