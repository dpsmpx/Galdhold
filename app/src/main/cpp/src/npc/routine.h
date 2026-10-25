/**
 * @file routine.h
 * @brief Распорядок дня жителя: когда он спит, работает и отдыхает.
 */
#pragma once
#include "../core/types.h"
#include "../settlement/settlement.h"
#include "../world/day_cycle.h"
#include <cmath>
#include <glm/glm.hpp>

namespace npc {

/// Чем житель занят в это время суток.
enum class Daypart : u8 {
    Sleep = 0,   ///< ночь: дома
    Morning,     ///< рассвело, до работы: у своего дома
    Work,        ///< рабочие часы: на месте своей профессии
    Evening,     ///< отработал, до темноты: у колодца, на миру
};

/// Распорядок по времени суток.
///
/// Ни одной новой границы: все четыре уже заданы в игре и значат то
/// же, что значили. Рассвет и закат — свет (`world::DayCycle`),
/// начало и конец работ — приказы поселения
/// (`settlement::WORK_FROM`/`WORK_TO`, по ним же считает догон).
/// Распорядок только связывает их в сутки.
///
/// Это важно не для красоты: заведи распорядок свои числа — и житель
/// уходил бы с поля, когда догон ещё считает его работающим, или
/// ложился спать при свете дня. Расхождение такого рода не видно в
/// коде и видно в игре.
inline Daypart daypartOf(f32 timeOfDay) {
    const f32 t = timeOfDay - std::floor(timeOfDay);
    if (t <  world::DayCycle::DAWN)      return Daypart::Sleep;
    if (t <  settlement::WORK_FROM)      return Daypart::Morning;
    if (t <  settlement::WORK_TO)        return Daypart::Work;
    if (t <  world::DayCycle::DUSK)      return Daypart::Evening;
    return Daypart::Sleep;
}

/// Сколько суток деревня настороже после гибели жителя.
///
/// Двое: в тот же день и на следующий. Меньше — игрок, вернувшийся
/// наутро, не застанет ничего; больше — деревня живёт в тревоге
/// дольше, чем помнит о причине, и разница между «спокойно» и
/// «беда» перестаёт читаться.
constexpr u64 ALARM_DAYS = settlement::ALARM_DAYS;

/// Кольцо вокруг колодца, по которому расходятся пришедшие на вечер:
/// у колодца не толпятся, но и не стоят по краям площади.
constexpr f32 REST_RING_MIN = 2.f;
constexpr f32 REST_RING_MAX = 5.f;

/// Сколько житель добирается до места вечернего сбора и до дома,
/// прежде чем останется там, где стоит. Вечер и ночь короткие: идти
/// через полдеревни дольше, чем они длятся, не должно никому, а
/// топтаться в стене до утра — тем более.
constexpr f32 REST_GIVE_UP  = 45.f;
constexpr f32 SLEEP_GIVE_UP = 60.f;
/// Дома — это у своего места, а не в нём: жителя ставит на порог
/// спавнер, и своё место он знает с точностью до шага.
constexpr f32 SLEEP_ARRIVE  = 1.2f;

/// На сколько житель держится от того, кого не выносит.
///
/// Шесть метров — чуть больше, чем расстояние разговора: игрок с
/// плохой славой подходит и видит, что от него отступают, но его не
/// убегают через всю деревню.
constexpr f32 SHUN_DISTANCE = 6.f;

/// На сколько блоков пост стражи уходит к краю деревни за ступень
/// угрозы (settlement::Situation::threatLevel, 0..3). Под угрозой
/// стража держит околицу, а не бродит у своего места: это видно
/// издали (ROADMAP, «Уникальность мест и встреч», шаг 3).
constexpr f32 GUARD_POST_STEP = 3.f;

/// Пост стражника: его место дома (home), сдвинутое от колодца (well)
/// наружу на GUARD_POST_STEP за ступень угрозы. Без угрозы — дом.
inline glm::vec3 guardPost(const glm::vec3& home, const glm::vec3& well, u8 threatLevel) {
    if (threatLevel == 0) return home;
    glm::vec3 out = home - well;
    out.y = 0.f;
    const f32 len = std::sqrt(out.x * out.x + out.z * out.z);
    if (len < 1e-3f) return home;
    return home + out / len * (GUARD_POST_STEP * (f32)(threatLevel > 3 ? 3 : threatLevel));
}

} // namespace npc
