/**
 * @file save_player.cpp
 * @brief Сохранения: бинарный формат, сжатие, дельты мира, слоты.
 */
#include "save_player.h"
#include "../combat/guard.h"
#include "save_inventory.h"
#include "../core/log.h"
#include "../ecs/components.h"
#include "../combat/components.h"
#include "../progression/progression.h"
#include "../progression/skill_tree.h"
#include "../progression/abilities.h"
#include "../books/book.h"
#include "../map/known_map.h"
#include "../quests/quest.h"
#include "../quests/story.h"
#include "../factions/faction.h"
#include "../settlement/profession.h"
#include <glm/glm.hpp>
#include <algorithm>
#include <cstdio>
#include <string>

namespace save {

using namespace ecs;

namespace {

void writeQuat(ByteWriter& w, const glm::quat& q) {
    w.writeF32(q.x); w.writeF32(q.y); w.writeF32(q.z); w.writeF32(q.w);
}
void readQuat(ByteReader& r, glm::quat& q) {
    r.f32v(q.x); r.f32v(q.y); r.f32v(q.z); r.f32v(q.w);
}

void writeVec3(ByteWriter& w, const glm::vec3& v) {
    w.writeF32(v.x); w.writeF32(v.y); w.writeF32(v.z);
}
void readVec3(ByteReader& r, glm::vec3& v) {
    r.f32v(v.x); r.f32v(v.y); r.f32v(v.z);
}

/// Задание целиком, одним куском.
///
/// Раньше запись задания была выписана в двух местах — для активных
/// и для истории — и эти два места уже разошлись: у активных писался
/// весь шаблон, у истории только номер, состояние и название
/// строкой. Разошлись они и в другом: ни там, ни там не сохранялось,
/// что задание СЮЖЕТНОЕ. После загрузки глава становилась обычным
/// поручением, и сдача её не двигала цепочку — игрок проходил одну и
/// ту же главу столько раз, сколько раз загружался.
///
/// Текста здесь нет вовсе: название и описание задание больше не
/// хранит, а собирает при показе. Сохранение от этого перестало
/// зависеть от языка — загруженный в русской игре английский сейв
/// показывает русский журнал.
void writeQuest(ByteWriter& w, const quests::Quest& q) {
    w.writeU32(q.id);
    w.writeU8((u8)q.tmpl.type);
    w.writeU8((u8)q.tmpl.difficulty);
    w.writeU16(q.tmpl.targetMobId);
    w.writeU16(q.tmpl.targetBlockId);
    w.writeU16(q.tmpl.targetItemId);
    w.writeI32(q.tmpl.targetLocation.x);
    w.writeI32(q.tmpl.targetLocation.y);
    w.writeI32(q.tmpl.targetLocation.z);
    w.writeI32(q.tmpl.targetRadius);
    w.writeI32(q.tmpl.requiredCount);
    w.writeU8((u8)q.tmpl.giverFaction);

    w.writeU8((u8)q.state);
    w.writeI32(q.progress);
    w.writeU64(q.giverId);
    w.writeU64(q.ownerId);

    w.writeU8((u8)q.textSource);
    w.writeU8(q.storyChapter);

    w.writeU64(q.rewards.xp);
    w.writeU32(q.rewards.gold);
    w.writeU16(q.rewards.itemBlockId);
    w.writeU8(q.rewards.itemCount);
    w.writeI32(q.rewards.reputationDelta);
    w.writeU8((u8)q.rewards.reputationFaction);
    w.writeU8(q.rewards.ability);

    // Дело к жителю — «доставь» и «защити» (3.2.8): кто он и где бой.
    w.writeU64(q.villageId);
    w.writeU64(q.partnerKey);
    w.writeU8(q.partnerJob);
    w.writeU8(q.defendStage);
    w.writeF32(q.defendTimer);
    // Причина поручения (3.2.1, шаг 9): рассказ и ответ при сдаче.
    w.writeU8((u8)q.cause);
    w.writeU64(q.causeKey);
}

bool readQuest(ByteReader& r, quests::Quest& q) {
    if (!r.u32v(q.id)) return false;
    u8 typeU = 0, diffU = 0;
    r.u8v(typeU);
    r.u8v(diffU);
    if (typeU >= (u8)quests::QuestType::Count ||
        diffU >= (u8)quests::QuestDifficulty::Count) return false;
    q.tmpl.type = (quests::QuestType)typeU;
    q.tmpl.difficulty = (quests::QuestDifficulty)diffU;
    r.u16v(q.tmpl.targetMobId);
    r.u16v(q.tmpl.targetBlockId);
    r.u16v(q.tmpl.targetItemId);
    r.i32v(q.tmpl.targetLocation.x);
    r.i32v(q.tmpl.targetLocation.y);
    r.i32v(q.tmpl.targetLocation.z);
    r.i32v(q.tmpl.targetRadius);
    r.i32v(q.tmpl.requiredCount);
    u8 giverFaction = 0;
    r.u8v(giverFaction);
    q.tmpl.giverFaction = (factions::FactionId)giverFaction;

    u8 stateU = 0;
    if (!r.u8v(stateU)) return false;
    if (stateU > (u8)quests::QuestState::Abandoned) return false;
    q.state = (quests::QuestState)stateU;
    r.i32v(q.progress);
    if (!r.u64v(q.giverId)) return false;
    if (!r.u64v(q.ownerId)) return false;
    quests::ensureQuestIdAbove(q.id);

    u8 srcU = 0;
    r.u8v(srcU);
    // Чужое число в поле источника текста означало бы обращение к
    // главе, которой нет: лучше обычное поручение, чем выход за
    // край таблицы.
    q.textSource = (srcU <= (u8)quests::QuestTextSource::FirstStepWood)
                 ? (quests::QuestTextSource)srcU
                 : quests::QuestTextSource::Generated;
    r.u8v(q.storyChapter);

    r.u64v(q.rewards.xp);
    r.u32v(q.rewards.gold);
    r.u16v(q.rewards.itemBlockId);
    r.u8v(q.rewards.itemCount);
    r.i32v(q.rewards.reputationDelta);
    u8 rewardFaction = 0;
    if (!r.u8v(rewardFaction)) return false;
    q.rewards.reputationFaction = (factions::FactionId)rewardFaction;
    if (!r.u8v(q.rewards.ability)) return false;
    if (q.rewards.ability & ~progression::ABILITY_ALL) return false;

    if (!r.u64v(q.villageId) || !r.u64v(q.partnerKey)) return false;
    if (!r.u8v(q.partnerJob) || q.partnerJob >= (u8)settlement::Profession::Count) return false;
    if (!r.u8v(q.defendStage) || q.defendStage > quests::DEFEND_UNDER_ATTACK) return false;
    if (!r.f32v(q.defendTimer) || !(q.defendTimer >= 0.f && q.defendTimer < 1.0e6f)) return false;
    u8 causeU = 0;
    if (!r.u8v(causeU) || causeU >= (u8)quests::QuestCause::Count) return false;
    q.cause = (quests::QuestCause)causeU;
    if (!r.u64v(q.causeKey)) return false;
    return true;
}

// Валидация атрибутов: от progression::ATTR_MIN до ATTR_MAX.
void clampAttributes(ecs::Attributes& a) {
    constexpr i32 MIN_V = progression::ATTR_MIN;
    constexpr i32 MAX_V = progression::ATTR_MAX;
    a.strength     = std::clamp(a.strength,     MIN_V, MAX_V);
    a.agility      = std::clamp(a.agility,      MIN_V, MAX_V);
    a.intelligence = std::clamp(a.intelligence, MIN_V, MAX_V);
    a.endurance    = std::clamp(a.endurance,    MIN_V, MAX_V);
}

} // namespace

void serializePlayer(ByteWriter& w, ecs::Registry& reg, ecs::Entity player) {
    // ---------------- Transform ----------------
    if (auto* tf = reg.get<Transform>(player)) {
        w.writeU8(1);
        writeVec3(w, tf->position);
        writeQuat(w, tf->rotation);
        writeVec3(w, tf->scale);
    } else {
        w.writeU8(0);
    }

    if (auto* h = reg.get<Health>(player)) {
        w.writeU8(1);
        w.writeF32(h->current); w.writeF32(h->max); w.writeF32(h->regen);
    } else w.writeU8(0);

    if (auto* m = reg.get<Mana>(player)) {
        w.writeU8(1);
        w.writeF32(m->current); w.writeF32(m->max); w.writeF32(m->regen);
    } else w.writeU8(0);

    if (auto* s = reg.get<Stamina>(player)) {
        w.writeU8(1);
        w.writeF32(s->current); w.writeF32(s->max); w.writeF32(s->regen);
    } else w.writeU8(0);

    if (auto* a = reg.get<Attributes>(player)) {
        w.writeU8(1);
        w.writeI32(a->strength);
        w.writeI32(a->agility);
        w.writeI32(a->intelligence);
        w.writeI32(a->endurance);
    } else w.writeU8(0);

    if (auto* p = reg.get<progression::Progression>(player)) {
        w.writeU8(1);
        w.writeU64(p->xp);
        w.writeU32(p->level);
        w.writeI32(p->availableAttrPoints);
        w.writeU32(p->pendingLevelUps);
    } else w.writeU8(0);

    if (auto* t = reg.get<progression::SkillTree>(player)) {
        w.writeU8(1);
        // Очки не пишутся: их считает уровень (syncSkillPoints), а
        // второе место для того же самого разошлось бы с ним.
        const u16 n = (u16)progression::SkillNodeId::Count;
        w.varU32((u32)n);
        for (u16 i = 0; i < n; ++i) {
            w.writeU8(t->ranks[i]);
        }
    } else w.writeU8(0);

    if (auto* eq = reg.get<combat::EquippedWeapon>(player)) {
        w.writeU8(1);
        w.writeU16(eq->weaponId);
        w.writeU8((u8)eq->enchant.id);
        w.writeU8(eq->enchant.level);
        w.writeU16(eq->wear);
    } else w.writeU8(0);

    if (auto* cmb = reg.get<combat::Combatant>(player)) {
        w.writeU8(1);
        w.writeU32(cmb->faction);
        w.writeF32(cmb->knockbackResist);
        w.writeF32(cmb->radius);
        w.writeF32(cmb->height);
        w.writeF32(cmb->resistance.physical);
        w.writeF32(cmb->resistance.fire);
        w.writeF32(cmb->resistance.frost);
        w.writeF32(cmb->resistance.lightning);
        w.writeF32(cmb->resistance.poison);
        w.writeF32(cmb->resistance.arcane);
    } else w.writeU8(0);

    if (auto* rs = reg.get<combat::ResonanceState>(player)) {
        w.writeU8(1);
        w.writeF32(rs->value);
        w.writeI32(rs->stack);
    } else w.writeU8(0);

    if (auto* ql = reg.get<quests::QuestLog>(player)) {
        w.writeU8(1);
        // Считаем сначала, пишем потом. Внизу цикл пропускает записи,
        // у которых не нашлось компонента квеста, — а число уже
        // объявлено. Читатель верит числу и вычитывает столько
        // записей, сколько обещано: не найдя их, он уходит в данные
        // истории, репутации и всего, что записано следом. Сейв
        // разъезжается целиком, и виновата одна пропущенная запись.
        // Предел — тот же, что у чтения (quests::ACTIVE_QUESTS_MAX):
        // журнал его и так не переходит, а записанное сверх него не
        // прочиталось бы (SAVE-003).
        u32 activeCount = 0;
        for (auto qe : ql->activeQuests)
            if (reg.get<quests::Quest>(qe) && activeCount < quests::ACTIVE_QUESTS_MAX) ++activeCount;

        w.varU32(activeCount);
        u32 written = 0;
        for (auto qe : ql->activeQuests) {
            auto* q = reg.get<quests::Quest>(qe);
            if (!q || written >= activeCount) continue;
            writeQuest(w, *q);
            ++written;
        }

        // История пишется тем же кодом, что и активные задания: это
        // те же задания, только сданные. Прежде у неё был свой,
        // укороченный формат — номер, состояние и название строкой,
        // — то есть второе место, где можно разойтись с первым.
        w.varU32((u32)ql->history.size());
        for (const auto& h : ql->history) writeQuest(w, h);
    } else w.writeU8(0);

    if (auto* rep = reg.get<factions::Reputation>(player)) {
        w.writeU8(1);
        const u8 n = (u8)factions::FactionId::Count;
        w.writeU8(n);
        for (u8 i = 0; i < n; ++i) {
            w.writeI32(rep->values[i]);
        }
    } else w.writeU8(0);

    // Точка возвращения. Без неё смерть после загрузки уносила бы к
    // месту первого появления, а не к последнему тронутому колодцу.
    if (auto* rp = reg.get<ecs::Respawn>(player)) {
        w.writeU8(1);
        writeVec3(w, rp->point);
        w.writeU8(rp->set ? 1 : 0);
    } else w.writeU8(0);

    // Сюжетная глава. Без неё загрузившийся игрок начинал бы
    // цепочку заново — и первая глава вела бы его в деревню, из
    // которой он вышел десять глав назад.
    if (auto* sp = reg.get<quests::StoryProgress>(player)) {
        w.writeU8(1);
        w.writeU8(sp->chapter);
        w.varU32(sp->activeId);
    } else w.writeU8(0);

    // Счёт смертей — статистика мира в паузе.
    {
        const auto* dc = reg.get<ecs::DeathCount>(player);
        w.varU32(dc ? dc->value : 0u);
    }

    // Полученные способности и первое проявление Резонанса. Без них
    // загрузка отнимала бы выданное стражем и главами, и всплеск
    // случался бы снова.
    {
        const auto* ab = reg.get<progression::Abilities>(player);
        w.writeU8(ab ? ab->known : 0u);
        // Байт Резонанса: бит 0 — проявился, бит 1 — кузнец объяснил,
        // бит 2 — первый настоящий финишер уже был (3.4.1, фаза 5).
        w.writeU8((ab && ab->resonanceAwoken ? 1u : 0u) | (ab && ab->resonanceTaught ? 2u : 0u) |
                  (ab && ab->firstFinisherDone ? 4u : 0u));
    }

    // Библиотека: прочитанные книги — значками в паузе. Без неё
    // загрузка отнимала бы купленную книгу рецептов.
    {
        const auto* lib = reg.get<books::Library>(player);
        w.varU32(lib ? lib->shelf : 0u);
    }

    // Карта: открытые места и исследованная земля (ROADMAP 3.3.9). Без
    // неё загрузка стирала бы с миникарты всё пройденное.
    {
        const auto* km = reg.get<map::KnownMap>(player);
        map::write(w, km ? *km : map::KnownMap{});
    }

    serializeInventory(w, reg, player);
}

bool deserializePlayer(ByteReader& r, ecs::Registry& reg, ecs::Entity player) {
    {
        u8 has = 0;
        if (!r.u8v(has)) return false;
        if (has) {
            auto* tf = reg.get<Transform>(player);
            if (!tf) {
                Transform t;
                reg.add(player, t);
                tf = reg.get<Transform>(player);
            }
            if (!tf) return false;
            readVec3(r, tf->position);
            readQuat(r, tf->rotation);
            readVec3(r, tf->scale);
        }
    }

    {
        u8 has = 0;
        if (!r.u8v(has)) return false;
        if (has) {
            auto* h = reg.get<Health>(player);
            if (!h) { Health tmp; reg.add(player, tmp); h = reg.get<Health>(player); }
            if (h) { r.f32v(h->current); r.f32v(h->max); r.f32v(h->regen); }
        }
    }
    {
        u8 has = 0;
        if (!r.u8v(has)) return false;
        if (has) {
            auto* m = reg.get<Mana>(player);
            if (!m) { Mana tmp; reg.add(player, tmp); m = reg.get<Mana>(player); }
            if (m) { r.f32v(m->current); r.f32v(m->max); r.f32v(m->regen); }
        }
    }
    {
        u8 has = 0;
        if (!r.u8v(has)) return false;
        if (has) {
            auto* s = reg.get<Stamina>(player);
            if (!s) { Stamina tmp; reg.add(player, tmp); s = reg.get<Stamina>(player); }
            if (s) { r.f32v(s->current); r.f32v(s->max); r.f32v(s->regen); }
        }
    }

    {
        u8 has = 0;
        if (!r.u8v(has)) return false;
        if (has) {
            auto* a = reg.get<Attributes>(player);
            if (!a) { Attributes tmp; reg.add(player, tmp); a = reg.get<Attributes>(player); }
            if (a) {
                r.i32v(a->strength);
                r.i32v(a->agility);
                r.i32v(a->intelligence);
                r.i32v(a->endurance);
                // Phase 15: валидация
                clampAttributes(*a);
            }
        }
    }

    {
        u8 has = 0;
        if (!r.u8v(has)) return false;
        if (has) {
            auto* p = reg.get<progression::Progression>(player);
            if (!p) {
                progression::Progression tmp;
                reg.add(player, tmp);
                p = reg.get<progression::Progression>(player);
            }
            if (p) {
                r.u64v(p->xp);
                r.u32v(p->level);
                r.i32v(p->availableAttrPoints);
                r.u32v(p->pendingLevelUps);
                // Phase 15: валидация уровня
                if (p->level < 1) p->level = 1;
                if (p->level > progression::MAX_LEVEL) p->level = progression::MAX_LEVEL;
                // Каждое очко уровня либо вложено, либо свободно — третьего
                // не бывает. Свободные выводятся из уровня и вложенного,
                // а не верятся на слово: иначе испорченный сейв давал бы
                // очки из ничего.
                if (const auto* a = reg.get<ecs::Attributes>(player))
                    p->availableAttrPoints = std::max(0,
                        progression::totalAttributePointsFromLevel(p->level) -
                        progression::spentAttributePoints(*a));
                p->derivedDirty = true;
            }
        }
    }

    {
        u8 has = 0;
        if (!r.u8v(has)) return false;
        if (has) {
            auto* t = reg.get<progression::SkillTree>(player);
            if (!t) {
                progression::SkillTree tmp;
                reg.add(player, tmp);
                t = reg.get<progression::SkillTree>(player);
            }
            if (t) {
                u32 n = 0;
                if (!r.varU32v(n)) return false;
                if (n > (u32)progression::SkillNodeId::Count) return false;
                for (u32 i = 0; i < n; ++i) {
                    u8 rank = 0;
                    if (!r.u8v(rank)) return false;
                    t->ranks[i] = rank;
                }
            }
        }
    }

    {
        u8 has = 0;
        if (!r.u8v(has)) return false;
        if (has) {
            auto* eq = reg.get<combat::EquippedWeapon>(player);
            if (!eq) {
                combat::EquippedWeapon tmp;
                reg.add(player, tmp);
                eq = reg.get<combat::EquippedWeapon>(player);
            }
            if (eq) {
                r.u16v(eq->weaponId);
                u8 enchId = 0, enchLvl = 0;
                r.u8v(enchId);
                r.u8v(enchLvl);
                r.u16v(eq->wear);
                eq->enchant.id = (combat::EnchantmentId)enchId;
                eq->enchant.level = enchLvl;
            }
        }
    }

    {
        u8 has = 0;
        if (!r.u8v(has)) return false;
        if (has) {
            auto* cmb = reg.get<combat::Combatant>(player);
            if (!cmb) {
                combat::Combatant tmp;
                reg.add(player, tmp);
                cmb = reg.get<combat::Combatant>(player);
            }
            if (cmb) {
                r.u32v(cmb->faction);
                r.f32v(cmb->knockbackResist);
                r.f32v(cmb->radius);
                r.f32v(cmb->height);
                r.f32v(cmb->resistance.physical);
                r.f32v(cmb->resistance.fire);
                r.f32v(cmb->resistance.frost);
                r.f32v(cmb->resistance.lightning);
                r.f32v(cmb->resistance.poison);
                r.f32v(cmb->resistance.arcane);
            }
        }
    }

    {
        u8 has = 0;
        if (!r.u8v(has)) return false;
        if (has) {
            auto* rs = reg.get<combat::ResonanceState>(player);
            if (!rs) {
                combat::ResonanceState tmp;
                reg.add(player, tmp);
                rs = reg.get<combat::ResonanceState>(player);
            }
            if (rs) {
                r.f32v(rs->value);
                r.i32v(rs->stack);
                // Оружие загруженного героя ещё не видели: первая встреча
                // фазы не стоит (COMBAT-002).
                rs->weaponOf = combat::ResonanceState::WEAPON_UNSEEN;
            }
        }
    }

    {
        u8 has = 0;
        if (!r.u8v(has)) return false;
        if (has) {
            auto* ql = reg.get<quests::QuestLog>(player);
            if (!ql) {
                quests::QuestLog tmp;
                reg.add(player, tmp);
                ql = reg.get<quests::QuestLog>(player);
            }
            if (ql) {
                ql->activeQuests.clear();

                u32 activeCount = 0;
                if (!r.varU32v(activeCount)) return false;
                if (activeCount > quests::ACTIVE_QUESTS_MAX) return false;

                for (u32 i = 0; i < activeCount; ++i) {
                    quests::Quest q{};
                    if (!readQuest(r, q)) return false;

                    ecs::Entity qe = reg.create();
                    reg.add(qe, q);
                    reg.add(qe, ecs::Kind{ ecs::EntityKind::Item });
                    ql->activeQuests.push_back(qe);
                }

                ql->history.clear();
                u32 historyCount = 0;
                if (!r.varU32v(historyCount)) return false;
                if (historyCount > 256) return false;

                for (u32 i = 0; i < historyCount; ++i) {
                    quests::Quest h{};
                    if (!readQuest(r, h)) return false;
                    ql->history.push_back(h);
                }
            }
        }
    }

    {
        u8 has = 0;
        if (!r.u8v(has)) return false;
        if (has) {
            auto* rep = reg.get<factions::Reputation>(player);
            if (!rep) {
                factions::Reputation tmp;
                reg.add(player, tmp);
                rep = reg.get<factions::Reputation>(player);
            }
            if (rep) {
                u8 n = 0;
                if (!r.u8v(n)) return false;
                if (n > (u8)factions::FactionId::Count) return false;
                for (u8 i = 0; i < n; ++i) {
                    r.i32v(rep->values[i]);
                }
            }
        }
    }

    {
        u8 has = 0;
        if (!r.u8v(has)) return false;
        if (has) {
            glm::vec3 pt{0};
            u8 set = 0;
            readVec3(r, pt);
            if (!r.u8v(set)) return false;
            auto* rp = reg.get<ecs::Respawn>(player);
            if (!rp) {
                reg.add(player, ecs::Respawn{});
                rp = reg.get<ecs::Respawn>(player);
            }
            if (rp) { rp->point = pt; rp->set = (set != 0); }
        }
    }

    {
        u8 has = 0;
        if (!r.u8v(has)) return false;
        if (has) {
            u8 chapter = 0; u32 activeId = 0;
            if (!r.u8v(chapter)) return false;
            if (!r.varU32v(activeId)) return false;
            auto* sp = reg.get<quests::StoryProgress>(player);
            if (!sp) {
                reg.add(player, quests::StoryProgress{});
                sp = reg.get<quests::StoryProgress>(player);
            }
            if (sp) { sp->chapter = chapter; sp->activeId = activeId; }
        }
    }

    {
        u32 deaths = 0;
        if (!r.varU32v(deaths)) return false;
        auto* dc = reg.get<ecs::DeathCount>(player);
        if (!dc) {
            reg.add(player, ecs::DeathCount{});
            dc = reg.get<ecs::DeathCount>(player);
        }
        if (dc) dc->value = deaths;
    }

    {
        u8 known = 0, awoken = 0;
        if (!r.u8v(known) || !r.u8v(awoken)) return false;
        if (known & ~progression::ABILITY_ALL) return false;
        if (awoken & ~7u) return false;
        auto* ab = reg.get<progression::Abilities>(player);
        if (!ab) {
            reg.add(player, progression::Abilities{});
            ab = reg.get<progression::Abilities>(player);
        }
        // Сказанное до загрузки не повторяется: свежих нет.
        if (ab) {
            *ab = progression::Abilities{};
            ab->known           = known;
            ab->resonanceAwoken = (awoken & 1u) != 0;
            ab->resonanceTaught = (awoken & 2u) != 0;
            ab->firstFinisherDone = (awoken & 4u) != 0;
        }
    }

    {
        u32 shelf = 0;
        if (!r.varU32v(shelf)) return false;
        if (shelf & ~books::LIBRARY_ALL) return false;
        if (!reg.get<books::Library>(player)) reg.add(player, books::Library{});
        if (auto* lib = reg.get<books::Library>(player)) lib->shelf = shelf;
    }

    {
        map::KnownMap km;
        if (!map::read(r, km)) return false;
        if (auto* cur = reg.get<map::KnownMap>(player)) *cur = std::move(km);
        else reg.add(player, std::move(km));
    }

    if (!deserializeInventory(r, reg, player)) return false;

    // ---- Мимолётное состояние боя ----
    //
    // Заголовок обещал, что фаза атаки сбрасывается в Idle, а
    // статусы «сгорают при сохранении». Написано это было только в
    // комментарии: в сейв они и правда не идут, но и НЕ СБРАСЫВАЮТСЯ
    // — читаем-то мы в ту же самую живую сущность, и всё, что на ней
    // висело до загрузки, остаётся на ней после.
    //
    // Пока игрока нечем было оглушить, это не замечалось. С
    // пробитием защиты — оглушение на игроке появилось, и загрузка в
    // этот момент оставляла бы его стоять столбом в новом мире.
    // Заодно уходят догорающий яд и занесённая рука.
    if (auto* ws = reg.get<combat::WeaponState>(player)) *ws = {};
    if (auto* se = reg.get<combat::StatusEffects>(player)) *se = {};
    if (auto* g  = reg.get<combat::GuardState>(player))  *g  = {};

    // ---- Записан в паузе смерти — возвращение ждёт (SAVE-006) ----
    //
    // Цена смерти берётся в миг гибели (Player::tickDeath): узелок с
    // половиной золота, опыт, счёт смертей — всё это уже в сохранении.
    // Возвращение к колодцу — через DEATH_DELAY, и запись в этом окне
    // (автосохранение, сворачивание, выход) несла здоровье не выше нуля:
    // загрузка убивала героя второй раз — сгорал первый узелок, с
    // остатка снималась ещё половина. Теперь такое сохранение читается
    // как вернувшийся: у точки возвращения, полосы полны, второй цены
    // нет. Живую игру запись не трогает — экран смерти идёт как шёл.
    if (auto* h = reg.get<Health>(player); h && h->current <= 0.f) {
        h->current = h->max;
        if (auto* m = reg.get<Mana>(player))    m->current = m->max;
        if (auto* st = reg.get<Stamina>(player)) st->current = st->max;
        if (auto* fg = reg.get<ecs::Fatigue>(player)) *fg = ecs::Fatigue{};
        if (auto* br = reg.get<ecs::Breath>(player)) {
            br->current = br->max;
            br->chokeTimer = 0.f;
        }
        reg.remove<combat::Slain>(player);
        const auto* rp = reg.get<ecs::Respawn>(player);
        if (auto* tf = reg.get<Transform>(player); tf && rp && rp->set) tf->position = rp->point;
    }

    return r.ok();
}

} // namespace save
