/**
 * @file android_input.h
 * @brief Платформа Android: события ввода системы — в события движка.
 */
#pragma once
#include "../input.h"

namespace platform {

/// Одно касание MotionEvent в событие движка. action — сырое
/// AMotionEvent_getAction, pointerIdx — индекс касания в событии.
/// false — это касание в событии ни при чём: при DOWN и UP в событии
/// перечислены все пальцы, а опустился или поднялся один.
bool androidTouch(i32 action, i32 pointerIdx, i32 pointerId,
                  f32 x, f32 y, f32 timeSec, TouchEvent& out);

/// Код клавиши Android в кнопку движка. false — такой кнопки движок
/// не знает, и она остаётся системе.
bool androidKey(i32 keyCode, Key& out);

} // namespace platform
