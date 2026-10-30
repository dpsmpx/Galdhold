/**
 * @file input.h
 * @brief Платформа: события ввода, одинаковые на всех платформах.
 */
#pragma once
#include "../core/types.h"

namespace platform {

/// Что случилось с пальцем (или с указателем мыши).
enum class TouchPhase : u8 {
    Down,     ///< коснулся
    Move,     ///< ведёт
    Up,       ///< отпустил
    Cancel,   ///< система забрала жест: все касания отменены
};

/// Касание в пикселях окна. pointerId живёт от Down до Up.
struct TouchEvent {
    TouchPhase phase = TouchPhase::Move;
    i32 pointerId = 0;
    f32 x = 0.f, y = 0.f;
    f32 timeSec = 0.f;
    /// Это не палец, а левая кнопка мыши (компьютер): так приложение
    /// знает, что играют мышью. По номеру не отличить — на телефоне
    /// номер 1 — второй палец.
    bool mouse = false;
};

/// Кнопки, которые платформа отдаёт приложению: «назад» и кнопки
/// геймпада. Что они значат в игре, решает игра.
enum class Key : u8 {
    Back,
    Start,
    PadA, PadB, PadX, PadY,
    PadL1, PadR1, PadL2, PadR2,
    PadThumbL,
    /// Нажатие правого стика (К5, W6): своего действия по умолчанию
    /// нет, игрок назначает его в «Клавишах и кнопках».
    PadThumbR,
    /// Служебная клавиша разработчика (F3 на компьютере): окно отладки.
    Debug,
    /// Крестовина: ходит по меню (К5, W6); что она значит в игре,
    /// решает игра. Не переназначается: меню без неё с геймпада не
    /// пройти.
    PadUp, PadDown, PadLeft, PadRight,
    /// Кнопка «выбор» геймпада (Select, View). Прежде приходила той же
    /// клавишей, что «Назад» системы; теперь своей (3.5.6, вся игра с
    /// геймпада — ответ автора 28 октября 2026): в меню она «назад», а
    /// в игре — камера, и жест «Назад» на телефоне камеру не трогает.
    PadSelect,
};

/// Стики геймпада как есть, без мёртвой зоны: -1..1, Y вниз — как у
/// устройства.
struct PadAxes {
    f32 lx = 0.f, ly = 0.f;
    f32 rx = 0.f, ry = 0.f;
};

/// Кнопки геймпада состоянием: из событий платформы — нажатия и
/// отпускания для приложения (App::onKey), каждое по разу. У кнопки
/// бывает два источника: сама кнопка и ось — курок выжат, крестовина
/// наклонена (на Android крестовина многих геймпадов — оси HAT, курки —
/// оси, а у иных курок присылает и кнопку, и ось разом). Нажата —
/// пока держит хоть один. emit(Key, bool down) зовётся на каждую смену.
/// Нажатое помнится и тогда, когда приложение ввод не берёт: иначе
/// отключение отпустило бы его второй раз.
struct PadButtons {
    u32 fromKey  = 0;   ///< держат кнопкой, бит на Key
    u32 fromAxis = 0;   ///< держат осью: курок, крестовина-HAT
    u32 held() const { return fromKey | fromAxis; }
    bool down(Key k) const { return (held() >> (u32)k) & 1u; }

    /// Курок нажат, когда выжат дальше PRESS, отпущен — когда ближе
    /// RELEASE: у порога ось дрожит, и одно нажатие не дробится на серию.
    static constexpr f32 TRIGGER_PRESS = 0.5f, TRIGGER_RELEASE = 0.35f;
    /// Крестовина-HAT присылает -1, 0 или 1; середина — порог.
    static constexpr f32 HAT_PRESS = 0.5f;

    template <class Emit> void button(Key k, bool isDown, Emit&& emit) {
        const u32 bit = 1u << (u32)k;
        set(isDown ? (fromKey | bit) : (fromKey & ~bit), fromAxis, emit);
    }
    /// Курок выжат на v (0..1).
    template <class Emit> void trigger(bool left, f32 v, Emit&& emit) {
        const u32 bit = 1u << (u32)(left ? Key::PadL2 : Key::PadR2);
        const bool was = fromAxis & bit;
        const bool now = was ? v > TRIGGER_RELEASE : v > TRIGGER_PRESS;
        set(fromKey, now ? (fromAxis | bit) : (fromAxis & ~bit), emit);
    }
    /// Крестовина осями: x вправо, y вниз, -1..1.
    template <class Emit> void hat(f32 x, f32 y, Emit&& emit) {
        constexpr u32 dirs = (1u << (u32)Key::PadUp) | (1u << (u32)Key::PadDown) |
                             (1u << (u32)Key::PadLeft) | (1u << (u32)Key::PadRight);
        u32 axis = fromAxis & ~dirs;
        if (y < -HAT_PRESS) axis |= 1u << (u32)Key::PadUp;
        if (y >  HAT_PRESS) axis |= 1u << (u32)Key::PadDown;
        if (x < -HAT_PRESS) axis |= 1u << (u32)Key::PadLeft;
        if (x >  HAT_PRESS) axis |= 1u << (u32)Key::PadRight;
        set(fromKey, axis, emit);
    }
    /// Геймпад отключился (сел, ушёл из Bluetooth): всё нажатое
    /// отпускается. Иначе нажатое осталось бы нажатым до
    /// переподключения.
    template <class Emit> void removed(Emit&& emit) { set(0u, 0u, emit); }

private:
    template <class Emit> void set(u32 key, u32 axis, Emit& emit) {
        const u32 was = held();
        fromKey = key;
        fromAxis = axis;
        const u32 diff = was ^ held();
        for (u32 b = 0; b < 32; ++b)
            if (diff & (1u << b)) emit((Key)b, ((held() >> b) & 1u) != 0);
    }
};
static_assert((u32)Key::PadRight < 32, "нажатые кнопки — по биту на Key");

/// Клавиша клавиатуры — по МЕСТУ на клавиатуре, а не по букве
/// раскладки: «W» — это клавиша, где на английской раскладке W, и на
/// русской она та же (там на ней «Ц»). По букве WASD на русской
/// раскладке не работали бы вовсе. Что клавиша значит в игре, решает
/// игра.
enum class KeyCode : u16 {
    Unknown = 0,
    A, B, C, D, E, F, G, H, I, J, K, L, M,
    N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    Escape, Tab, Enter, Backspace, Space, Delete,
    LShift, RShift, LCtrl, RCtrl, LAlt, RAlt,
    Up, Down, Left, Right,
    Count
};

/// Имя клавиши латиницей — для файла настроек и подсказок: «W»,
/// «Space», «LShift». Неизвестная — «?».
const char* keyCodeName(KeyCode k);
/// Обратно по имени; Unknown — такого имени нет.
KeyCode keyCodeByName(const char* name);

/// Кнопки мыши.
enum class MouseButton : u8 { Left, Right, Middle, X1, X2 };

} // namespace platform
