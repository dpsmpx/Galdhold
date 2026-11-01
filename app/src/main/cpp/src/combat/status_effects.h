/**
 * @file status_effects.h
 * @brief Бой: урон, оружие, зачарования, система «Резонанс», статусы.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"
#include "../world/chunk_manager.h"
#include "damage.h"
#include "components.h"

namespace combat {

/// Наложить статусы из DamageInstance на StatusEffects.
/// Если у цели нет StatusEffects — ничего не делает (создание
/// компонента — это ответственность интеграции).
void applyStatuses(StatusEffects& se, const DamageInstance& dmg);

/// Как прошёл удар — бьющему, у которого за основным идёт добавочный:
/// отбитый парированием или увернувшийся удар добавочного не несёт, а
/// дошедший до защиты решил её за обоих.
struct DamageOutcome {
    /// Дошёл до защиты и уворота: его не остановили неуязвимость цели
    /// или её гибель. Только тогда защиту за добавочный решил он.
    bool guarded = false;
    bool parried = false;
    bool dodged  = false;
};

/// Применить весь боевой пакет к цели: урон + статусы.
/// Возвращает фактически нанесённый урон (после сопротивлений);
/// `outcome`, если дан, — как прошёл удар (DamageOutcome).
///
/// Функция НЕ модифицирует Velocity/AIAgent — она только
/// уменьшает Health и наполняет StatusEffects. Движение
/// учитывает статусы в собственных апдейтах (Phase 15).
f32 applyDamage(ecs::Registry& reg,
                ecs::Entity target,
                const DamageInstance& dmg,
                DamageOutcome* outcome = nullptr);

/// Покадровое обновление статусов: DoT (burn, poison),
/// уменьшение таймеров, визуальная вспышка.
void tickStatuses(ecs::Registry& reg, f32 dt);

} // namespace combat
