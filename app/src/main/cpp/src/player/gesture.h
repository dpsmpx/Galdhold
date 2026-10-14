/**
 * @file gesture.h
 * @brief Игрок: жест рукой без оружия — потянуться и сорвать.
 */
#pragma once
#include "../core/types.h"
#include <cmath>

namespace player {

/// Жест рукой (ROADMAP 3.4.14, шаг 5): сорвал ягоды, цветок, траву —
/// рука тянется вперёд и возвращается. Ставит такт
/// (Player::pickPlant), гасит он же, читает рендер — как замах оружия
/// (combat::WeaponState::swingAnim). Компонент сущности игрока.
struct Gesture {
    f32 reach = 0.f;   ///< 1 — только что потянулся; гаснет к 0 за GATHER_GESTURE_S
};

/// Сколько длится жест сбора, секунд.
constexpr f32 GATHER_GESTURE_S = 0.4f;

/// Где рука на жесте: 0 — покой, 1 — вытянута. Туда и обратно за
/// время жеста; reach — остаток жеста, 1..0.
inline f32 gestureArm(f32 reach) {
    if (reach <= 0.f) return 0.f;
    return std::sin((1.f - std::fmin(reach, 1.f)) * 3.14159265f);
}

} // namespace player
