/**
 * @file desktop_controls.cpp
 * @brief Управление: мышь и клавиатура на компьютере — что когда значит.
 */
#include "desktop_controls.h"
#include <cmath>

namespace controls {

bool wantsMouseCapture(const CaptureInputs& in) {
    return in.inGame && in.hudOnly && !in.dead && !in.touchLast;
}

LeftClick leftClickAction(bool enemyInReach, bool blockAimed) {
    if (enemyInReach) return LeftClick::Attack;
    return blockAimed ? LeftClick::Break : LeftClick::Attack;
}

i32 WheelSteps::take(f32 dy) {
    // Повернули обратно — остаток прежней стороны не в счёт: иначе он
    // съедал бы первый щелчок назад.
    if (acc * dy < 0.f) acc = 0.f;
    acc += dy;
    const i32 n = (i32)std::trunc(acc);
    acc -= (f32)n;
    return n;
}

KeyAction keyAction(platform::KeyCode k) {
    using K = platform::KeyCode;
    KeyAction a;
    if (k >= K::Num1 && k <= K::Num9) {
        a.kind = KeyAction::Hotbar;
        a.index = (u32)k - (u32)K::Num1;
    } else if (k == K::I || k == K::Tab) {
        a.kind = KeyAction::Inventory;
    } else if (k == K::J) {
        a.kind = KeyAction::Quests;
    }
    return a;
}

bool padButtonsShown(bool blocked, bool touchLast, bool layoutEditor) {
    return !blocked && (touchLast || layoutEditor);
}

u32 cycleHotbar(u32 active, i32 steps, u32 count) {
    if (count == 0) return 0;
    const i32 c = (i32)count;
    i32 i = ((i32)(active % count) - steps) % c;
    if (i < 0) i += c;
    return (u32)i;
}

} // namespace controls
