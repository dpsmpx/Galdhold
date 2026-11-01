/**
 * @file damage.h
 * @brief Бой: урон, оружие, зачарования, система «Резонанс», статусы.
 */
#pragma once
#include "../core/types.h"

namespace combat {

/// Типы урона. Каждое оружие наносит один основной тип и может
/// подмешивать вторичный (через зачарование).
enum class DamageType : u8 {
    Physical = 0,
    Fire,
    Frost,
    Lightning,   ///< магия грозы: урон и оглушение
    Poison,
    Arcane,
    Count
};

/// Один "инстанс" урона. Всё, что нужно для расчёта попадания:
/// сколько, какого типа, крит или нет, какие статусы наложить.
struct DamageInstance {
    f32        amount       = 0.f;
    DamageType type         = DamageType::Physical;
    bool       isCritical   = false;
    f32        criticalMult = 1.5f;

    u32        sourceEntity = 0;
    u32        targetEntity = 0;

    /// Статусы (влияют на цель после применения урона)
    f32 burnTime     = 0.f;   // Fire: цель горит N секунд
    /// Сила горения, урон/с. Ноль — десятая доля удара, как было
    /// всегда. Струе огня этого мало: её удар дробится на частые
    /// тики по полтора урона, и десятая доля такого тика — это
    /// пламя, которое не жжёт.
    f32 burnDps      = 0.f;
    f32 slowAmount   = 0.f;   // Frost: 0..1, замедление
    f32 slowDuration = 0.f;
    f32 stunDuration = 0.f;   // Lightning: полная остановка
    f32 poisonDps    = 0.f;   // Poison: урон в секунду
    f32 poisonTime   = 0.f;

    /// Удар, который защита не держит (бросок кабана): поднятая
    /// спереди защита падает, защитник оглушён, урон проходит целиком —
    /// как при пробитии (combat::resolveGuard). Ответ на такой удар —
    /// уйти с его линии, а не закрыться.
    bool breaksGuard = false;

    /// Добавочный удар того же удара — зачарования (COMBAT-013): идёт
    /// следом за попавшим основным. Неуязвимость, которую тот только что
    /// поставил, его не держит, а защиту и уворот второй раз не катят —
    /// их уже решил основной; броня второй раз не тупится, второго
    /// звука боли нет. Без этого «Мороз» и «Молния» упирались в
    /// неуязвимость после основного и не действовали вовсе.
    bool followUp = false;

    /// Защиту и уворот уже решил основной удар, хотя он и не ранил
    /// (дошёл до защиты — DamageOutcome::guarded, — но урон снят блоком
    /// или сопротивлением): второй раз щит не поднимается, выносливость
    /// не списывается и кость уворота не катится. Неуязвимость — по
    /// общим правилам (поджог и яд проходят). Ставит бьющий у
    /// добавочного удара (combat_controller); у followUp это и так.
    bool defended = false;

    /// Для отладки/логов
    const char* sourceName = nullptr;
};

/// Сопротивление цели. Значения 0..0.9 (нельзя обнулить урон полностью).
struct DamageResistance {
    f32 physical = 0.f;
    f32 fire     = 0.f;
    f32 frost    = 0.f;
    f32 lightning = 0.f;
    f32 poison   = 0.f;
    f32 arcane   = 0.f;

    f32 get(DamageType t) const {
        switch (t) {
            case DamageType::Physical: return physical;
            case DamageType::Fire:     return fire;
            case DamageType::Frost:    return frost;
            case DamageType::Lightning: return lightning;
            case DamageType::Poison:   return poison;
            case DamageType::Arcane:   return arcane;
            default:                   return 0.f;
        }
    }
};

/// Финальный расчёт: amount * (1 + crit) * (1 - resistance).
/// Клипуется в [0, ∞) — не даём отрицательного урона.
f32 computeFinalDamage(const DamageInstance& dmg, const DamageResistance& res);

/// Сбылось ли с вероятностью critChance — крит, уклонение.
///
/// Решает ключ (sim/keyed_random.h), а не общий генератор: одно и то
/// же решение в один и тот же такт одинаково при любом порядке
/// обхода и у любого, кто его считает. Ключ собирает вызывающий:
/// sim::entityKey(reg, content::RAND_CRIT, атакующий, цель).
bool rollCritical(f32 critChance, u64 key);

} // namespace combat
