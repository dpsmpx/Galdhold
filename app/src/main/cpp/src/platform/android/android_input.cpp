/**
 * @file android_input.cpp
 * @brief Платформа Android: события ввода системы — в события движка.
 */
#include "android_input.h"
#include <android/input.h>
#include <android/keycodes.h>

namespace platform {

bool androidTouch(i32 action, i32 pointerIdx, i32 pointerId,
                  f32 x, f32 y, f32 timeSec, TouchEvent& out)
{
    const i32 masked  = action & AMOTION_EVENT_ACTION_MASK;
    const i32 changed = (action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK)
                        >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
    out.pointerId = pointerId;
    out.x = x;
    out.y = y;
    out.timeSec = timeSec;

    switch (masked) {
        case AMOTION_EVENT_ACTION_DOWN:
        case AMOTION_EVENT_ACTION_POINTER_DOWN:
            // В событии перечислены все пальцы, но опустился только один.
            if (pointerIdx != changed) return false;
            out.phase = TouchPhase::Down;
            return true;

        case AMOTION_EVENT_ACTION_UP:
        case AMOTION_EVENT_ACTION_POINTER_UP:
            if (pointerIdx != changed) return false;
            out.phase = TouchPhase::Up;
            return true;

        case AMOTION_EVENT_ACTION_MOVE:
            // MOVE относится ко всем пальцам сразу.
            out.phase = TouchPhase::Move;
            return true;

        case AMOTION_EVENT_ACTION_CANCEL:
            out.phase = TouchPhase::Cancel;
            return true;

        default:
            return false;
    }
}

bool androidKey(i32 keyCode, Key& out) {
    switch (keyCode) {
        case AKEYCODE_BACK:          out = Key::Back;      return true;
        case AKEYCODE_BUTTON_START:  out = Key::Start;     return true;
        // Кнопка «выбор» (Select, View) — своей клавишей, как
        // SDL_GAMEPAD_BUTTON_BACK: в меню «назад», в игре — камера.
        case AKEYCODE_BUTTON_SELECT: out = Key::PadSelect; return true;
        case AKEYCODE_BUTTON_A:      out = Key::PadA;      return true;
        case AKEYCODE_BUTTON_B:      out = Key::PadB;      return true;
        case AKEYCODE_BUTTON_X:      out = Key::PadX;      return true;
        case AKEYCODE_BUTTON_Y:      out = Key::PadY;      return true;
        case AKEYCODE_BUTTON_L1:     out = Key::PadL1;     return true;
        case AKEYCODE_BUTTON_R1:     out = Key::PadR1;     return true;
        case AKEYCODE_BUTTON_L2:     out = Key::PadL2;     return true;
        case AKEYCODE_BUTTON_R2:     out = Key::PadR2;     return true;
        case AKEYCODE_BUTTON_THUMBL: out = Key::PadThumbL; return true;
        case AKEYCODE_BUTTON_THUMBR: out = Key::PadThumbR; return true;
        case AKEYCODE_DPAD_UP:       out = Key::PadUp;     return true;
        case AKEYCODE_DPAD_DOWN:     out = Key::PadDown;   return true;
        case AKEYCODE_DPAD_LEFT:     out = Key::PadLeft;   return true;
        case AKEYCODE_DPAD_RIGHT:    out = Key::PadRight;  return true;
        default:                     return false;
    }
}

} // namespace platform
