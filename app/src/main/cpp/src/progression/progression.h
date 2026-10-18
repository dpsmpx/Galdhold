/**
 * @file progression.h
 * @brief Прогрессия: опыт, уровни, атрибуты, Древо Познания.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/components.h"
#include "../ecs/registry.h"
#include "attributes.h"
#include "skill_tree.h"

namespace progression {

/// Прогрессия: опыт, уровень, очки, кэш производных.
constexpr u32 MAX_LEVEL = 100;

/// Сколько секунд без урона, прежде чем здоровье начнёт отрастать.
///
/// Отрастание шло всегда, и посреди драки тоже: полтора в секунду
/// против двух с половиной от волка — и первый же зверь убивал
/// стоящего столбом игрока больше минуты. Бой должен решаться боем,
/// а лечиться посреди него — зельем и едой, а не ожиданием.
constexpr f32 HEALTH_REGEN_DELAY = 6.f;

/// Сколько очков навыков даётся за уровень
constexpr i32 SKILL_POINTS_PER_LEVEL = 1;

/// Формула опыта. Используется UI и логикой.
///   xpForLevel(n) — сколько XP нужно, чтобы перейти с (n-1) на n.
///   xpTotalForLevel(n) — сколько XP суммарно нужно для достижения n.
u64 xpForLevel(u32 level);
/// Суммарный опыт, необходимый для достижения уровня.
/// @param level целевой уровень, 1..MAX_LEVEL
/// @return накопленный опыт с первого уровня
u64 xpTotalForLevel(u32 level);

/// Компонент прогрессии.
struct Progression {
    u64 xp                = 0;      // текущий суммарный опыт
    u32 level             = 1;
    i32 availableAttrPoints = 0;    // очки атрибутов (не навыков)
    u32 pendingLevelUps    = 0;     // для всплывающего уведомления

    /// Кэш производных (пересчитывается при изменении)
    DerivedStats derived{};
    bool derivedDirty = true;
    /// Отпечаток надетого (items::Inventory::equipmentSignature) на
    /// момент последнего пересчёта: надели, сняли, сломали — другой.
    u32 equipSig = 0;
    /// Отпечаток рангов дерева навыков: выучил, сбросил, загрузил —
    /// производные пересчитываются (проверка починок аудита связности:
    /// выученный навык не действовал до следующего пересчёта).
    u32 treeSig = 0;

    /// Возвращает true, если в результате добавления XP подняли уровень.
    /// levelUpsOut — сколько уровней получено за один вызов.
    bool addXP(u64 amount, u32& levelUpsOut);

    /// Пересчитать производные
    void recalc(const ecs::Attributes& attr, const SkillTree& tree);

    /// Полный XP внутри текущего уровня
    u64 xpWithinLevel() const {
        u64 base = xpTotalForLevel(level);
        return (xp > base) ? (xp - base) : 0;
    }
    u64 xpForNextLevel() const {
        return xpForLevel(level + 1);
    }
    f32 levelProgress() const {
        u64 need = xpForNextLevel();
        if (need == 0) return 1.f;
        u64 have = xpWithinLevel();
        f32 p = (f32)have / (f32)need;
        if (p < 0.f) p = 0.f;
        if (p > 1.f) p = 1.f;
        return p;
    }
};

/// Точка входа: обработка смерти врага — награда XP.

/// Начислить награду за убийство моба.
/// attacker должен иметь Progression.
void rewardKillXP(ecs::Registry& reg,
                          ecs::Entity attacker,
                          u64 xpReward);

/// Обновление всех прогрессий на кадр:
///   - пересчёт производных, если derivedDirty
///   - health/mana/stamina clamped к max
///   - регенерация ресурсов
///   - тик статусов (вынесено отдельно, см. combat)
void tickProgression(ecs::Registry& reg, f32 dt);

/// Очки навыков — от уровня: SKILL_POINTS_PER_LEVEL за каждый после
/// первого, свободно — заработанное минус вложенное в узлы. Прежде очки
/// не начислял никто, и дерево навыков было недоступно (аудит связности;
/// решение автора 18 октября 2026 — одно за уровень и за уже набранные:
/// старый персонаж получает свои очки с первым тактом).
void syncSkillPoints(SkillTree& tree, u32 level);

/// Прибавить надетое к производным. Потолки защиты и уворота — те
/// же, что у Древа (computeDerived): броня не делает неуязвимым.
void applyEquipment(DerivedStats& d, const items::EquipBonus& worn);

/// Производные — быстрый доступ через кэш компонента.
const DerivedStats& derivedOf(ecs::Registry& reg, ecs::Entity e);

/// Забыть вложенное в атрибуты: все четыре строки — в ноль, каждое
/// очко возвращается свободным. Единственная дорога назад — эликсир
/// забвения (items::ItemDef::forgetsAttributes); кнопки «убавить» у
/// вложенного очка нет.
/// @return сколько очков вернулось; 0 — забывать было нечего
i32 forgetAttributes(ecs::Registry& reg, ecs::Entity e);

} // namespace progression
