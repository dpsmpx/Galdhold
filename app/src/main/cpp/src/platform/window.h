/**
 * @file window.h
 * @brief Платформа: окно, в которое рисует Vulkan.
 */
#pragma once
#include "../core/types.h"
#include <vulkan/vulkan.h>
#include <vector>

namespace platform {

/// Безопасная область окна: отступы от краёв в пикселях, под которыми
/// система прячет часть экрана — вырез камеры (на Android — безопасные
/// отступы DisplayCutout). Мир рисуется и под ними, интерфейс держится
/// внутри. Без выреза (компьютер, телефон без выреза) — нули.
struct SafeArea {
    i32 left = 0, top = 0, right = 0, bottom = 0;
    bool operator==(const SafeArea&) const = default;
};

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
    /// Частота экрана, на котором окно, Гц: наибольшая, какую он умеет
    /// при нынешнем разрешении, — а не та, что система дала сейчас (её
    /// меняет и сама просьба requestFrameRate). 0 — неизвестна (окна без
    /// экрана, платформа не сказала). Может смениться на ходу: окно
    /// перенесли на другой монитор, сменили режим экрана.
    virtual f32 refreshRate() const { return 0.f; }
    /// Запас по теплу устройства: 0 — холодное, 1 — сильный троттлинг,
    /// больше 1 — сверх него (Android 11+, PowerManager.getThermalHeadroom
    /// с прогнозом на 10 с). Меньше нуля — неизвестен (компьютер, старый
    /// Android, система не сказала).
    virtual f32 thermalHeadroom() const { return -1.f; }

    /// Захват курсора: курсор скрыт и не упирается в край окна, мышь
    /// присылает только приращения — так смотрят мышью. Без мыши
    /// (телефон) — ничего.
    virtual void setMouseCaptured(bool on) { (void)on; }
    virtual bool mouseCaptured() const { return false; }
    /// Принимать набранный с клавиатуры текст (App::onText) — на время
    /// поля ввода. Система может показать свой способ ввода.
    virtual void setTextInput(bool on) { (void)on; }

    /// Полный экран без рамки — во весь монитор, без смены режима
    /// экрана; или окно. Без окон (телефон) — ничего, false.
    virtual bool setFullscreen(bool on) { (void)on; return false; }
    virtual bool fullscreen() const { return false; }
    /// Размер окна в точках системы, а не в пикселях (на мониторе с
    /// масштабом 150 % окно 1280x720 — это 1920x1080 пикселей). false —
    /// окна нет или оно во весь экран.
    virtual bool windowedSize(i32& w, i32& h) const { (void)w; (void)h; return false; }
    /// Задать размер окна в точках и поставить его посередине экрана.
    virtual void setWindowedSize(i32 w, i32 h) { (void)w; (void)h; }

    /// Значок окна и панели задач: картинки RGBA8 по строкам сверху
    /// вниз, первая — для обычного масштаба, остальные — крупнее, для
    /// высокой плотности (система берёт подходящую). Без окон с
    /// значком (телефон) — ничего, false.
    struct IconImage { const u8* rgba = nullptr; i32 w = 0, h = 0; };
    virtual bool setIcon(const IconImage* images, u32 count) { (void)images; (void)count; return false; }

    /// Безопасная область (SafeArea). Меняется и без смены размера:
    /// поворот на 180° переносит вырез на другую сторону экрана, —
    /// поэтому её читают каждый кадр, а не только при смене размера.
    virtual SafeArea safeArea() const { return {}; }
};

} // namespace platform
