/**
 * @file desktop_controls.cpp
 * @brief Управление: мышь и клавиатура на компьютере — что когда значит.
 */
#include "desktop_controls.h"
#include "../config/settings.h"
#include "../progression/abilities.h"
#include <algorithm>
#include <cmath>

namespace controls {

bool wantsMouseCapture(const CaptureInputs& in) {
    return in.inGame && in.hudOnly && !in.dead && !in.touchLast && !in.freeCursor;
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

bool padButtonsShown(bool blocked, bool touchLast, bool layoutEditor) {
    return !blocked && (touchLast || layoutEditor);
}

bool padSlotNeeded(u32 slot, const PadNeeds& n, bool layoutEditor) {
    if (layoutEditor) return true;
    auto knows = [&n](progression::Ability a) { return (n.abilities & a) != 0; };
    switch (slot) {
        case config::Btn_Block:    return knows(progression::ABILITY_GUARD);
        case config::Btn_Finisher: return knows(progression::ABILITY_FINISHER);
        case config::Btn_Dash:     return knows(progression::ABILITY_DASH);
        case config::Btn_Place:    return n.blockInHand;
        case config::Btn_UseItem:  return n.usableInHand;
        default:                   return true;
    }
}

i32 stickNavDir(f32 x, f32 y) {
    const f32 ax = x < 0.f ? -x : x, ay = y < 0.f ? -y : y;
    if (ax < STICK_NAV_THRESHOLD && ay < STICK_NAV_THRESHOLD) return NAV_NONE;
    if (ay >= ax) return y < 0.f ? 0 : 1;   // экранный Y вниз
    return x < 0.f ? 2 : 3;
}

Stick stickDeadZone(f32 x, f32 y) {
    const f32 len = std::sqrt(x * x + y * y);
    if (!(len > STICK_DEAD_ZONE)) return {};   // и NaN от платформы — ноль
    const f32 out = std::min((len - STICK_DEAD_ZONE) / (1.f - STICK_DEAD_ZONE), 1.f);
    return { x / len * out, y / len * out };
}

i32 MenuNavRepeat::update(i32 held, f32 dt) {
    if (held != dir) {
        dir = held;
        t = FIRST_S;
        return held;   // новая сторона (или отпустили) — шаг сразу
    }
    if (dir == NAV_NONE) return NAV_NONE;
    t -= dt;
    if (t > 0.f) return NAV_NONE;
    t += NEXT_S;
    if (t <= 0.f) t = NEXT_S;   // долгий кадр — один шаг, а не очередь
    return dir;
}

u32 cycleHotbar(u32 active, i32 steps, u32 count) {
    if (count == 0) return 0;
    const i32 c = (i32)count;
    i32 i = ((i32)(active % count) - steps) % c;
    if (i < 0) i += c;
    return (u32)i;
}

} // namespace controls
