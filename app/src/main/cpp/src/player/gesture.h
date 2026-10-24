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
    /// Поза финишера (ROADMAP 3.4.1, раздел 8; решение автора 18 октября
    /// 2026): 1 — только что нажат, гаснет к 0 за FINISHER_POSE_S. Форма —
    /// номер combat::FinisherForm: по ней рендер выбирает движение.
    f32 finisher     = 0.f;
    u8  finisherForm = 0;
    /// Сколько ещё поза стоит на вершине замаха, секунд: миг остановки
    /// перед самым первым финишером (FIRST_FINISHER_HOLD_S).
    f32 finisherHold = 0.f;
};

/// Финишер: замах — столько секунд до удара (в нём свет Резонанса
/// стягивается к оружию), вся поза — столько.
constexpr f32 FINISHER_WINDUP_S = 0.15f;
constexpr f32 FINISHER_POSE_S   = 0.5f;
/// Самый первый финишер (ROADMAP 3.4.1, раздел 5, фаза 5; ответ автора
/// 24 октября 2026) — миг остановки на вершине замаха: удар ждёт
/// столько, рука занесена, свет стягивается гуще. Только у участника,
/// который бьёт, — мир не замирает.
constexpr f32 FIRST_FINISHER_HOLD_S = 0.2f;

/// Где рука в позе финишера, −1..1, как удар оружия (anim::AnimState::
/// attack): замах назад до −1, затем высвобождение до +1 и возврат.
/// `left` — остаток позы, 1..0; `flurry` — серия из трёх тычков вместо
/// одного удара (кинжал и кулак).
inline f32 finisherArm(f32 left, bool flurry) {
    if (left <= 0.f) return 0.f;
    const f32 p = 1.f - std::fmin(left, 1.f);
    const f32 w = FINISHER_WINDUP_S / FINISHER_POSE_S;
    if (p < w) return -p / w;
    const f32 q = (p - w) / (1.f - w);
    if (flurry) {
        // Три тычка: каждый — от себя и обратно, к концу слабее.
        const f32 jab = std::fabs(std::sin(q * 3.f * 3.14159265f));
        return -1.f + std::fmin(1.f, q * 6.f) + jab * (1.f - q * 0.5f);
    }
    if (q < 1.f / 3.f) return -1.f + 6.f * q;
    return 1.f - (q - 1.f / 3.f) * 1.5f;
}

/// Сколько длится жест сбора, секунд.
constexpr f32 GATHER_GESTURE_S = 0.4f;

/// Где рука на жесте: 0 — покой, 1 — вытянута. Туда и обратно за
/// время жеста; reach — остаток жеста, 1..0.
inline f32 gestureArm(f32 reach) {
    if (reach <= 0.f) return 0.f;
    return std::sin((1.f - std::fmin(reach, 1.f)) * 3.14159265f);
}

} // namespace player
