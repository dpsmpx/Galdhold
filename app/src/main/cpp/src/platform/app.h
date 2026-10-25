/**
 * @file app.h
 * @brief Платформа: приложение, которое она запускает, и что она ему даёт.
 */
#pragma once
#include "assets.h"
#include "audio_output.h"
#include "input.h"
#include "services.h"
#include "window.h"

namespace platform {

/// Что платформа даёт приложению. Объекты живут дольше приложения;
/// окно действительно между onWindowInit и onWindowTerm.
struct Host {
    Window&       window;
    Services&     services;
    const Assets& assets;
    AudioOutput&  audio;
};

/// Приложение поверх платформы: игра, полигон. Платформа крутит цикл —
/// разбирает события системы и ввода и, пока приложение просит, зовёт
/// frame(); всё содержательное решает приложение.
class App {
public:
    virtual ~App() = default;

    // ---- Окно и жизнь приложения ----
    /// Окно появилось (Host::window готово).
    virtual void onWindowInit() = 0;
    /// Окно ушло: свернули, выключили экран.
    virtual void onWindowTerm() = 0;
    /// Окно сменило размер или повернулось.
    virtual void onWindowResized() = 0;
    virtual void onFocus(bool gained) = 0;
    /// Системе не хватает памяти: отдать, что можно.
    virtual void onLowMemory() = 0;

    // ---- Ввод ----
    /// Готово ли приложение принимать ввод; нет — события не трогаются.
    virtual bool acceptsInput() const = 0;
    virtual void onTouch(const TouchEvent& e) = 0;
    virtual void onPadAxes(const PadAxes& a) = 0;
    /// false — кнопка не нужна, пусть её обработает система.
    virtual bool onKey(Key k, bool down) = 0;
    /// Геймпад отключился (сел, ушёл из Bluetooth). Нажатое на нём
    /// платформа уже отпустила (onKey(k, false)), стики — в нуле
    /// (onPadAxes); здесь — что делать дальше (например, пауза).
    virtual void onPadRemoved() {}

    // ---- Клавиатура, мышь и набор текста (компьютер) ----
    //
    // Платформа без них (телефон) их не зовёт. Приложение, которому они
    // не нужны, их не переопределяет: тогда платформа ведёт себя как
    // раньше — клавиатура как геймпад (onKey, onPadAxes), левая кнопка
    // мыши как палец (onTouch).
    /// Клавиша по месту. true — приложение её взяло, и как кнопка
    /// геймпада она уже не придёт.
    virtual bool onKeyboard(KeyCode k, bool down) { (void)k; (void)down; return false; }
    /// Кнопка мыши в пикселях окна. true — взято; иначе левая кнопка
    /// придёт касанием.
    virtual bool onMouseButton(MouseButton b, bool down, f32 x, f32 y) {
        (void)b; (void)down; (void)x; (void)y; return false;
    }
    /// Курсор: положение в пикселях окна и приращение. В захвате
    /// (Window::setMouseCaptured) значимо только приращение.
    virtual void onMouseMove(f32 x, f32 y, f32 dx, f32 dy) {
        (void)x; (void)y; (void)dx; (void)dy;
    }
    /// Колесо: щелчков, вперёд (от себя) — больше нуля.
    virtual void onMouseWheel(f32 dy) { (void)dy; }
    /// Набранный текст, UTF-8 (пока окно принимает текст:
    /// Window::setTextInput).
    virtual void onText(const char* utf8) { (void)utf8; }

    // ---- Кадр ----
    /// Рисовать ли сейчас: окно есть и приложение на переднем плане.
    virtual bool wantsFrames() const = 0;
    virtual void frame() = 0;
    /// Приложение решило выйти само (кнопка «Выход»).
    virtual bool wantsQuit() const = 0;
    /// Последнее перед выходом: сохранить и разобрать всё.
    virtual void shutdown() = 0;
};

} // namespace platform
