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
    /// Крестовина: ходит по меню (К5, W6). Не переназначается — в игре
    /// у неё действия нет, а меню без неё с геймпада не пройти.
    PadUp, PadDown, PadLeft, PadRight,
};

/// Стики геймпада как есть, без мёртвой зоны: -1..1, Y вниз — как у
/// устройства.
struct PadAxes {
    f32 lx = 0.f, ly = 0.f;
    f32 rx = 0.f, ry = 0.f;
};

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
