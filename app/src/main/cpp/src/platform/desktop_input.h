/**
 * @file desktop_input.h
 * @brief Платформа компьютера: состояние геймпада и клавиатуры как стиков
 *        и размер окна — чистой логикой, без SDL.
 *
 * Вынесено из platform/sdl, чтобы проверяться без окна и без SDL
 * (tools/hostcheck/engine_tests.cpp): здесь то, что ломается только на
 * компьютере игрока (docs/audits/WINDOWS_PRODUCT_AUDIT.md, Н9, Н10).
 */
#pragma once
#include "input.h"
#include <vector>

namespace platform {

/// Стики компьютера: геймпад и клавиатура складываются. SDL присылает
/// оси только при изменении, а игра берёт взгляд приращениями, —
/// поэтому ненулевые стики отдаются каждый кадр. Курки — кнопки.
/// Нажатые кнопки геймпада помнятся: отключившийся геймпад (сел, ушёл
/// из Bluetooth) их не отпустит, и без этого персонаж шёл бы, камера
/// крутилась, а курок «держал» защиту до переподключения (Н9).
struct PadState {
    PadAxes pad;                       ///< геймпад
    bool w = false, a = false, s = false, d = false;
    bool up = false, dn = false, left = false, right = false;
    bool l2 = false, r2 = false;       ///< курки как кнопки
    u32  held = 0;                     ///< нажатые кнопки геймпада, бит на Key

    PadAxes sum() const {
        PadAxes o = pad;
        o.lx += (d ? 1.f : 0.f) - (a ? 1.f : 0.f);
        o.ly += (s ? 1.f : 0.f) - (w ? 1.f : 0.f);
        o.rx += (right ? 1.f : 0.f) - (left ? 1.f : 0.f);
        o.ry += (dn ? 1.f : 0.f) - (up ? 1.f : 0.f);
        auto clamp1 = [](f32 v) { return v < -1.f ? -1.f : (v > 1.f ? 1.f : v); };
        o.lx = clamp1(o.lx); o.ly = clamp1(o.ly);
        o.rx = clamp1(o.rx); o.ry = clamp1(o.ry);
        return o;
    }
    bool moving() const {
        const PadAxes o = sum();
        return o.lx != 0.f || o.ly != 0.f || o.rx != 0.f || o.ry != 0.f;
    }
    /// Клавиша стика; true — это была она.
    bool key(KeyCode k, bool pressed) {
        switch (k) {
            case KeyCode::W:     w = pressed;     return true;
            case KeyCode::A:     a = pressed;     return true;
            case KeyCode::S:     s = pressed;     return true;
            case KeyCode::D:     d = pressed;     return true;
            case KeyCode::Up:    up = pressed;    return true;
            case KeyCode::Down:  dn = pressed;    return true;
            case KeyCode::Left:  left = pressed;  return true;
            case KeyCode::Right: right = pressed; return true;
            default: return false;
        }
    }
    /// Кнопка геймпада нажата или отпущена — запомнить.
    void button(Key k, bool down) {
        const u32 bit = 1u << (u32)k;
        held = down ? (held | bit) : (held & ~bit);
    }
    /// Курок выжат на v (0..1): нажат, когда выжат наполовину. true —
    /// состояние сменилось, и его надо отдать приложению (onKey).
    bool trigger(bool leftTrigger, f32 v) {
        bool& was = leftTrigger ? l2 : r2;
        const bool now = v > 0.5f;
        if (now == was) return false;
        was = now;
        button(leftTrigger ? Key::PadL2 : Key::PadR2, now);
        return true;
    }
    /// Геймпад отключился: оси — в ноль, курки и кнопки отпущены. В
    /// release — кнопки, которые были нажаты: приложению их отпустить
    /// (onKey(k, false)). Клавиатура не трогается — она на месте.
    void padRemoved(std::vector<Key>& release) {
        release.clear();
        for (u32 k = 0; k < 32; ++k)
            if (held & (1u << k)) release.push_back((Key)k);
        held = 0;
        l2 = r2 = false;
        pad = PadAxes{};
    }
};
static_assert((u32)Key::PadRight < 32, "нажатые кнопки — по биту на Key");

/// Размер окна, который встаёт на экран: сохранённый в настройках (или
/// приехавший облаком Steam с другого компьютера) бывает больше рабочей
/// области — на ноутбуке 1366×768 окно 1280×720 с рамкой уходило низом
/// под панель задач (Н10). area — рабочая область экрана без панели
/// задач, frame — рамка окна (заголовок и края) по ширине и высоте;
/// размер не меньше min и не больше того, что влезает с рамкой.
/// Площадь 0 (экран неизвестен) — размер не меняется, кроме минимума.
struct WindowFit { i32 w = 0, h = 0; };
inline WindowFit fitWindow(i32 w, i32 h, i32 areaW, i32 areaH, i32 frameW, i32 frameH,
                           i32 minW, i32 minH) {
    WindowFit out{ w, h };
    if (areaW > 0 && areaH > 0) {
        const i32 maxW = areaW - (frameW > 0 ? frameW : 0);
        const i32 maxH = areaH - (frameH > 0 ? frameH : 0);
        if (out.w > maxW) out.w = maxW;
        if (out.h > maxH) out.h = maxH;
    }
    if (out.w < minW) out.w = minW;
    if (out.h < minH) out.h = minH;
    return out;
}

/// Наименьшее окно: опорный холст интерфейса (960×540, Р16) влезает в
/// него в масштабе две трети — меньше подписи уже не читаются.
constexpr i32 MIN_WINDOW_W = 640;
constexpr i32 MIN_WINDOW_H = 360;

} // namespace platform
