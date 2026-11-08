/**
 * @file combat_controller.cpp
 * @brief Бой: урон, оружие, зачарования, система «Резонанс», статусы.
 */
#include "combat_controller.h"
#include "status_effects.h"
#include "projectile.h"
#include "spells.h"
#include "../ecs/components.h"
#include "../progression/progression.h"
#include "../progression/resource_regen.h"
#include "../core/log.h"
#include "../sim/entity_key.h"
#include "../content/random_streams.h"
#include <cmath>
#include <algorithm>
#include <vector>

namespace combat {

namespace {

void enterPhase(WeaponState& st, WeaponState::Phase p) {
    st.phase = p;
    st.phaseTime = 0.f;
}

bool tryConsumeAttackCost(ecs::Registry& reg,
                          ecs::Entity e,
                          const WeaponDef& def)
{
    const f32 manaMult = progression::manaCostMult(reg, e);
    const f32 stamMult = progression::staminaCostMult(reg, e);

    const f32 manaCost = def.manaCost * manaMult;
    const f32 stamCost = def.staminaCost * stamMult;

    if (manaCost > 0.f) {
        auto* m = reg.get<ecs::Mana>(e);
        if (!m || m->current < manaCost) return false;
    }
    if (stamCost > 0.f) {
        auto* s = reg.get<ecs::Stamina>(e);
        if (!s || s->current < stamCost) return false;
    }

    if (manaCost > 0.f) progression::consumeMana(reg, e, manaCost);
    // Долгая драка выматывает сама собой: consumeStamina копит
    // утомление из потраченного, и отдельного правила для боя не
    // нужно.
    if (stamCost > 0.f) progression::consumeStamina(reg, e, stamCost);

    return true;
}

/// Цель бьющего ещё не заметила: её ИИ в покое или на обходе, а не в
/// погоне, ударе или бегстве. Без ИИ (герой, чучело) — заметила всегда.
bool unawareOf(ecs::Registry& reg, ecs::Entity target) {
    const auto* agent = reg.get<ecs::AIAgent>(target);
    return agent && (agent->state == ecs::AIAgent::Idle || agent->state == ecs::AIAgent::Patrol);
}

f32 applyHits(ecs::Registry& reg,
              ecs::Entity attacker,
              u32 attackerFaction,
              const std::vector<HitTarget>& hits,
              const WeaponDef& def,
              const EnchantResult& enchResult,
              f32 damageMult,
              f32 knockbackMult,
              f32 critChance,
              f32 critMult,
              CombatAction& out)
{
    f32 total = 0.f;
    i32 count = 0;

    for (const HitTarget& h : hits) {
        // Крит берётся НАСЧИТАННЫЙ, а не «голый» из таблицы оружия.
        // Здесь стояло def.critChance/def.critMult — то есть бонусы
        // Древа (critChanceBonus, critDamageBonus) и ступени
        // Резонанса (critBonus) в ближнем бою и в АоЕ не участвовали
        // вовсе: очки в них уходили впустую, а накопленный резонанс
        // прибавлял только урон и скорость.
        //
        // Основа удара — ЗАЧАРОВАННАЯ. Раньше следующей строкой шло
        // `enchThis.primary = d`, где d — незачарованная база: и
        // Sharpness, единственное зачарование, которое усиливает сам
        // удар, в ближнем бою не делало ничего.
        EnchantResult enchThis = enchResult;
        DamageInstance& d = enchThis.primary;
        d.amount *= damageMult;
        // Крит по каждой цели свой: ключ — атакующий, такт и цель.
        d.isCritical   = rollCritical(critChance,
                                      sim::entityKey(reg, content::RAND_CRIT, attacker,
                                                     reg.stableId(h.entity)));
        d.criticalMult = critMult;
        d.sourceEntity = (u32)attacker;
        d.targetEntity = (u32)h.entity;
        // Удар из засады (WeaponDef::ambushMult — нож охотника, ROADMAP
        // 3.2.11): кто бьющего ещё не заметил — в покое или на обходе,
        // — получает удар во столько раз сильнее; виден как крит.
        if (def.ambushMult > 1.f && unawareOf(reg, h.entity)) {
            d.isCritical   = true;
            d.criticalMult = std::max(d.criticalMult, def.ambushMult);
            out.didAmbush  = true;
        }

        DamageOutcome mainOutcome;
        const f32 dmgMain = applyDamage(reg, h.entity, enchThis.primary, &mainOutcome);
        total += dmgMain;

        // Отбитый парированием или пролетевший мимо удар добавочного не
        // несёт: защиту и уворот решает основной, один раз
        // (проверяющий, 31 октября 2026).
        if (!mainOutcome.parried && !mainOutcome.dodged &&
            (enchThis.secondary.amount > 0.f ||
            enchThis.secondary.burnTime > 0.f ||
            enchThis.secondary.poisonTime > 0.f ||
            enchThis.secondary.slowDuration > 0.f ||
            enchThis.secondary.stunDuration > 0.f))
        {
            // Попал основной — добавочный идёт следом, мимо его
            // неуязвимости (COMBAT-013). Не ранил — по общим правилам
            // неуязвимости (поджог и яд проходят её): дошёл основной до
            // защиты — второй раз её не решают; остановила его
            // неуязвимость раньше защиты — добавочный решает защиту и
            // уворот сам, один раз (проверяющий, 1 ноября 2026).
            // Кто бьёт — и у добавочного: добив цель, он даёт опыт, счёт
            // задания и репутацию бьющему, как основной (проверяющий,
            // 31 октября 2026).
            DamageInstance sec = enchThis.secondary;
            sec.sourceEntity = (u32)attacker;
            sec.targetEntity = (u32)h.entity;
            sec.followUp = dmgMain > 0.f;
            sec.defended = mainOutcome.guarded;
            // В итог — только основной: прибавку Резонанса решает он, как
            // у снаряда (COMBAT-002), а добавочный, прошедший
            // неуязвимость поджогом, удара не делает.
            applyDamage(reg, h.entity, sec);
        }

        if (enchResult.lifestealFraction > 0.f && dmgMain > 0.f) {
            auto* ah = reg.get<ecs::Health>(attacker);
            if (ah) {
                ah->current = std::min(ah->max,
                    ah->current + dmgMain * enchResult.lifestealFraction);
            }
        }

        auto* v = reg.get<ecs::Velocity>(h.entity);
        if (v && def.knockback > 0.f) {
            auto* cb = reg.get<Combatant>(h.entity);
            f32 resist = cb ? cb->knockbackResist : 0.f;
            f32 impulse = def.knockback * knockbackMult * (1.f - std::min(0.9f, resist));

            auto* atf = reg.get<ecs::Transform>(attacker);
            if (atf) {
                glm::vec3 kd = h.center - atf->position;
                kd.y = 0.f;
                f32 len = glm::length(kd);
                if (len > 0.01f) kd /= len;
                v->linear += kd * impulse;
                v->linear.y += 0.4f * impulse;
            }
        }

        if (count == 0) out.hitPoint = h.center;
        ++count;
    }

    out.hitCount = count;
    return total;
}

} // namespace

void updateCombat(world::ChunkManager& world,
                  ecs::Registry& reg,
                  const SpatialHash* hash,
                  ecs::Entity entity,
                  const glm::vec3& origin,
                  const glm::vec3& aimDir,
                  const CombatInput& in,
                  f32 dt,
                  CombatAction& out)
{
    out = CombatAction{};

    auto* weapon = reg.get<EquippedWeapon>(entity);
    auto* wstate = reg.get<WeaponState>(entity);
    auto* res    = reg.get<ResonanceState>(entity);

    if (!weapon || !wstate) return;
    // Пустая рука (WEAPON_NONE) — тоже оружие: кулак.
    if (weapon->weaponId >= WEAPON_MAX_DEFS) return;

    const WeaponDef& def = weapons().get(weapon->weaponId);

    const auto& derived = progression::derivedOf(reg, entity);

    if (res) {
        res->holdBonus = derived.resonanceHold;
        res->update(dt);
        res->holdWeapon(weapon->weaponId);
    }

    DamageInstance base{};
    base.amount = def.baseDamage;
    base.type   = def.damageType;
    base.sourceName = def.name;

    EnchantResult enchResult = applyEnchantment(base, weapon->enchant);
    if (derived.enchantPowerMult != 1.f) {
        enchResult.secondary.amount *= derived.enchantPowerMult;
        enchResult.secondary.poisonDps *= derived.enchantPowerMult;
        enchResult.lifestealFraction *= derived.enchantPowerMult;
    }

    const f32 resonanceSpeed = res ? res->bonuses().speedMult : 1.f;
    const f32 speedMult = derived.attackSpeedMult *
                          resonanceSpeed *
                          enchResult.attackSpeedMult;

    const f32 windupDur   = def.windupTime   / std::max(0.2f, speedMult);
    const f32 recoveryDur = def.recoveryTime / std::max(0.2f, speedMult);

    f32 damageMult = 1.f;
    if (def.style == AttackStyle::Melee || def.style == AttackStyle::Ranged) {
        damageMult *= derived.meleeDamageMult;
    } else if (def.style == AttackStyle::Magic || def.style == AttackStyle::AoE ||
               def.style == AttackStyle::Stream) {
        damageMult *= derived.magicDamageMult;
    }
    if (res) damageMult *= res->bonuses().damageMult;

    const f32 critChance = std::min(1.f,
        def.critChance + derived.critChanceBonus + (res ? res->bonuses().critBonus : 0.f));
    const f32 critMult = def.critMult + derived.critDamageBonus;

    const f32 reachMult = (res ? res->bonuses().rangeMult : 1.f) * derived.rangeMult;
    const f32 knockbackMult = derived.knockbackMult;

    bool stunned = false;
    if (auto* se = reg.get<StatusEffects>(entity)) {
        stunned = se->stunned();
    }

    // Заклинание Древа бьёт, только пока выучено: руну в руке
    // держать можно и после сброса навыка — до ближайшей сверки
    // сумки, — а колдовать ею нельзя.
    const bool treeSpell = isTreeSpell(weapon->weaponId);
    const u8   spellLvl  = treeSpell ? spellRank(reg, entity, weapon->weaponId) : 1;

    if (def.style == AttackStyle::Stream) {
        if (wstate->phase != WeaponState::Idle) enterPhase(*wstate, WeaponState::Idle);
        updateFlameStream(world, reg, hash, entity, def, spellLvl,
                          origin, aimDir, in.attackPressed || in.attackHeld,
                          stunned, damageMult, reachMult, dt, *wstate, out);
        return;
    }
    wstate->streaming = false;

    switch (wstate->phase) {

    case WeaponState::Idle: {
        // Рука возвращается к покою С ЛЮБОЙ стороны дуги: после
        // оборванного замаха она отведена назад (swingAnim < 0),
        // после удара — вынесена вперёд.
        {
            const f32 step = dt * 4.f;
            if (wstate->swingAnim >  step)      wstate->swingAnim -= step;
            else if (wstate->swingAnim < -step) wstate->swingAnim += step;
            else                                wstate->swingAnim = 0.f;
        }
        wstate->inputConsumed = false;

        if (stunned) break;

        const bool wants = in.attackPressed || in.attackHeld;
        if (wants && spellLvl > 0) {
            if (!tryConsumeAttackCost(reg, entity, def)) break;
            enterPhase(*wstate, WeaponState::Windup);
            wstate->swingDir = aimDir;
            wstate->inputConsumed = true;
        }
        break;
    }

    case WeaponState::Windup: {
        wstate->phaseTime += dt;
        // Замах ОТВОДИТ руку: знак отрицательный. Раньше рука на
        // замахе шла вперёд и на возврате — назад, то есть удар
        // выглядел проигранным задом наперёд, и предупреждения о
        // нём не было вовсе.
        //
        // С замедлением: рука быстро уходит назад и там ЖДЁТ. Это
        // ожидание и есть телеграф — по равномерному отводу момент
        // удара не прочитать, по «отвёл и держит» прочитать можно.
        {
            const f32 t = std::min(1.f, wstate->phaseTime /
                                        std::max(0.01f, windupDur));
            const f32 left = 1.f - t;
            wstate->swingAnim = -(1.f - left * left);
        }

        if (wstate->phaseTime >= windupDur) {
            if (def.style == AttackStyle::Melee) {
                std::vector<HitTarget> hits;
                meleeConeHits(world, reg, hash, origin, aimDir,
                              def.reach * reachMult,
                              def.coneAngle,
                              Faction::of(reg, entity),
                              entity,
                              hits);

                if (!hits.empty()) {
                    const f32 dealt = applyHits(reg, entity, Faction::of(reg, entity),
                                                hits, def, enchResult,
                                                damageMult, knockbackMult,
                                                critChance, critMult, out);
                    out.didMeleeHit = true;
                    // Прибавка — когда удар что-то сделал (COMBAT-002).
                    if (res) {
                        if (dealt > 0.f) res->onHit(false, derived.resonanceGainMult);
                        else             res->onMiss();
                    }
                } else {
                    if (res) res->onMiss();
                }
            }
            else if (def.style == AttackStyle::Magic && treeSpell) {
                // Ледяные иглы: залп веером, каждая игла — из маны,
                // заплаченной за бросок.
                const u32 n = castIceNeedles(reg, entity, weapon->weaponId,
                                             weapon->enchant, spellLvl,
                                             origin, aimDir, damageMult,
                                             critChance, critMult);
                out.didCastSpell = n > 0;
            }
            else if (def.style == AttackStyle::Ranged ||
                     def.style == AttackStyle::Magic)
            {
                ProjectileSpawnParams params{};
                params.weaponId      = weapon->weaponId;
                params.origin        = origin + aimDir * 0.6f;
                params.direction     = aimDir;
                params.ownerEntity   = entity;
                params.ownerFaction  = Faction::of(reg, entity);

                params.damage        = base;
                params.damage.amount *= damageMult;
                params.damage.sourceEntity = (u32)entity;
                params.damage.isCritical   = rollCritical(
                    critChance, sim::entityKey(reg, content::RAND_CRIT, entity));
                params.damage.criticalMult = critMult;

                EnchantResult er = applyEnchantment(params.damage, weapon->enchant);
                params.damage    = er.primary;
                params.secondary = er.secondary;
                params.lifesteal = er.lifestealFraction;

                params.speed       = def.projectileSpeed;
                params.gravity     = def.projectileGravity;
                params.lifeTime    = 4.0f;
                params.colorRGBA   = 0xFFFFFFFF;
                params.scale       = 0.15f;

                if (def.style == AttackStyle::Magic) {
                    if (def.damageType == DamageType::Fire)   params.colorRGBA = 0xFF8030FF;
                    if (def.damageType == DamageType::Frost)  params.colorRGBA = 0x80D0FFFF;
                    if (def.damageType == DamageType::Arcane) params.colorRGBA = 0xC080FFFF;
                    params.scale = 0.22f;
                    params.isSpell = true;
                } else {
                    params.colorRGBA = 0xC0A080FF;
                }

                ecs::Entity projE = spawnProjectile(reg, params);
                if (projE.valid()) {
                    out.didShoot = (def.style == AttackStyle::Ranged);
                    out.didCastSpell = (def.style == AttackStyle::Magic);
                }
            }
            else if (def.style == AttackStyle::AoE) {
                std::vector<HitTarget> hits;
                sphereHits(world, reg, hash, origin,
                           def.reach * reachMult,
                           Faction::of(reg, entity),
                           entity,
                           hits);
                if (!hits.empty()) {
                    const f32 dealt = applyHits(reg, entity, Faction::of(reg, entity),
                                                hits, def, enchResult,
                                                damageMult, knockbackMult,
                                                critChance, critMult, out);
                    if (res) {
                        if (dealt > 0.f) res->onHit(false, derived.resonanceGainMult);
                        else             res->onMiss();
                    }
                } else {
                    if (res) res->onMiss();
                }
                out.didCastSpell = true;
            }
            else if (def.style == AttackStyle::Buff) {
                out.didCastSpell = true;
            }

            // Рука проносится СКВОЗЬ цель в тот же кадр, в который
            // приходит урон. Иначе один кадр модель ещё держит руку
            // отведённой, когда попадание уже состоялось.
            enterPhase(*wstate, WeaponState::Active);
            wstate->swingAnim = 1.f;
        }
        break;
    }

    case WeaponState::Active: {
        wstate->phaseTime += dt;
        wstate->swingAnim = 1.f;   // рука прошла сквозь цель
        if (wstate->phaseTime >= ATTACK_ACTIVE_S) {
            enterPhase(*wstate, WeaponState::Recovery);
        }
        break;
    }

    case WeaponState::Recovery: {
        wstate->phaseTime += dt;
        f32 t = wstate->phaseTime / std::max(0.01f, recoveryDur);
        wstate->swingAnim = std::max(0.f, 1.f - t);

        if (wstate->phaseTime >= recoveryDur) {
            enterPhase(*wstate, WeaponState::Idle);
        }

        break;
    }

    } // switch
}

bool tryStartAttack(ecs::Registry& reg, ecs::Entity entity) {
    auto* wstate = reg.get<WeaponState>(entity);
    if (!wstate) return false;
    if (wstate->phase != WeaponState::Idle) return false;
    auto* weapon = reg.get<EquippedWeapon>(entity);
    if (!weapon) return false;
    enterPhase(*wstate, WeaponState::Windup);
    return true;
}

} // namespace combat
