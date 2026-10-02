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
};

/// Кнопки, которые платформа отдаёт приложению: «назад» и кнопки
/// геймпада. Что они значат в игре, решает игра.
enum class Key : u8 {
    Back,
    Start,
    PadA, PadB, PadX, PadY,
    PadL1, PadR1, PadL2, PadR2,
    PadThumbL,
    /// Служебная клавиша разработчика (F3 на компьютере): окно отладки.
    Debug,
};

/// Стики геймпада как есть, без мёртвой зоны: -1..1, Y вниз — как у
/// устройства.
struct PadAxes {
    f32 lx = 0.f, ly = 0.f;
    f32 rx = 0.f, ry = 0.f;
};

} // namespace platform
