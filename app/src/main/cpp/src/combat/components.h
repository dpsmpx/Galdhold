/**
 * @file components.h
 * @brief Бой: урон, оружие, зачарования, система «Резонанс», статусы.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"
#include "damage.h"
#include "weapon.h"
#include "enchantment.h"
#include "resonance.h"
#include <glm/glm.hpp>

namespace combat {

/// Павший: умер — и это у любого существа одно (аудит AA-готовности,
/// INTEG-004, S1). Прежде «умереть можно один раз» держалось на
/// ecs::AIAgent::Dead, а AIAgent есть только у тварей: житель, убитый
/// огнём или ядом, «умирал» каждый такт горения, и за каждый такт
/// снова падала репутация — до −27 300 за одно убийство; по телу
/// жителя проходили и обычные удары. Ставит combat::killTarget, снимает
/// возрождение игрока; тело твари и жителя уходит с отметкой.
struct Slain {};

/// Кто последним ударил жителя и ответила ли на это деревня (аудит
/// AA-готовности, NPC-008). Ставит applyDamage — только жителям
/// (npc::NpcTag), читает и гасит ИИ жителя (npc::updateNpcs): бой ничего
/// не знает о деревне, а деревня — о том, чем ударили.
struct HitBy {
    u32  source = 0;
    bool fresh  = false;
};

/// Combatant — добавляется всем, кто может получать урон.
struct Combatant {
    DamageResistance resistance{};
    f32 knockbackResist = 0.f;
    u32 faction         = 0;
    f32 radius          = 0.5f;
    f32 height          = 1.8f;
};

/// Экипированное оружие.
struct EquippedWeapon {
    u16         weaponId = 0;
    Enchantment enchant{};
    /// Износ оружия в руке — тот же, что у предмета в сумке
    /// (items::ItemStack::wear): надетое уходит из сумки и живёт здесь,
    /// и износ обязан ехать вместе с ним туда и обратно.
    u16         wear = 0;
};

/// Машина состояний атаки.
struct WeaponState {
    enum Phase : u8 {
        Idle = 0,
        Windup,
        Active,
        Recovery,
    };

    Phase       phase      = Idle;
    f32         phaseTime  = 0.f;

    /// Где рука на дуге удара: −1 отведена в замахе, 0 покой,
    /// +1 прошла сквозь цель. См. anim::AnimState::attack.
    ///
    /// Знаковое. Раньше было 0..1 и означало «рука вперёд»: на
    /// замахе она шла ВПЕРЁД, на возврате — назад, то есть удар
    /// проигрывался задом наперёд и не предупреждал ни о чём.
    f32         swingAnim  = 0.f;
    glm::vec3   swingDir{ 0.f, 0.f, 1.f };

    bool        inputConsumed = false;

    /// Струя (AttackStyle::Stream): идёт ли она в этот кадр, сколько
    /// накопилось до следующего тика урона и сколько частиц пламени
    /// задолжал кадр — их выпускается дробное число за кадр.
    bool        streaming   = false;
    f32         streamTick  = 0.f;
    f32         streamFx    = 0.f;
    f32         streamSound = 0.f;
};

/// Отдых после оглушения (решение автора 31 октября 2026, COMBAT-013):
/// столько секунд после конца оглушения цель не оглушается снова — ни
/// из какого источника. Иначе «Молния III» (0,6 с на удар при замахе
/// раз в ~0,45 с) держала бы в оглушении любую тварь и хозяина зала.
constexpr f32 STUN_REST_S = 2.f;

/// Статусные эффекты.
struct StatusEffects {
    f32 burnTime    = 0.f;
    f32 burnDps     = 0.f;

    f32 slowTime    = 0.f;
    f32 slowAmount  = 0.f;

    f32 stunTime    = 0.f;
    /// Сколько ещё отдыхает после оглушения (STUN_REST_S).
    f32 stunRest    = 0.f;

    f32 poisonTime  = 0.f;
    f32 poisonDps   = 0.f;

    f32 flashTimer  = 0.f;
    /// Вспышку зажёг удар с источником (у ожога лавой и ловушки его
    /// нет): только тогда модель отшатывается от lastAttacker (ART-006),
    /// а не от того, кто бил когда-то прежде.
    bool flashFromSource = false;

    /// Сколько до следующего ожога лавой (hazards::burnInLava): пока
    /// тело в лаве, ожог — раз в LavaRules::interval, а не каждый такт.
    f32 lavaHurt    = 0.f;

    /// Phase 9: последний, кто нанёс урон — для награды XP
    /// при смерти от DoT (burn/poison).
    u32 lastAttacker = 0;
    /// Сколько получено ударов, у которых есть кто ударил: вспышку дают
    /// и лава с ловушками, а память удара твари (mobs::updateMobs) от
    /// них оживать не должна.
    u32 hitsBySource = 0;
    /// Последний удар — кто (0 — никто: лава, ловушка, падение) и какого
    /// вида. По ним экран смерти называет причину (UXF-002): бьющего —
    /// если он был, иначе вид урона, не выдумывая бьющего.
    u32        lastHitSource = 0;
    DamageType lastHitType   = DamageType::Physical;

    bool stunned()   const { return stunTime > 0.f; }
    /// Оглушить на `seconds` — единственный путь оглушения: только цель,
    /// которая не оглушена и не отдыхает после оглушения. Удар по
    /// оглушённому его не продлевает — цепочка рвётся.
    /// @return оглушило ли
    bool stun(f32 seconds) {
        if (seconds <= 0.f || stunTime > 0.f || stunRest > 0.f) return false;
        stunTime = seconds;
        return true;
    }
    f32  speedMult() const {
        if (stunned()) return 0.f;
        f32 s = 1.f - slowAmount;
        return s < 0.f ? 0.f : s;
    }
};

/// Фракции.
struct Faction {
    static constexpr u32 Player  = 1;
    static constexpr u32 Hostile = 2;
    static constexpr u32 Passive = 3;
    static constexpr u32 NPC     = 4;

    static u32 of(ecs::Registry& reg, ecs::Entity e);
    static bool hostileTo(u32 a, u32 b) { return a != 0 && b != 0 && a != b; }
};

} // namespace combat
