/**
 * @file errands.cpp
 * @brief Квесты: дело к жителю своей деревни — «доставь» и «защити».
 */
#include "errands.h"
#include "quest.h"
#include "../content/random_streams.h"
#include "../ecs/components.h"
#include "../mobs/mob_ai.h"
#include "../mobs/spawner.h"
#include "../npc/npc_def.h"
#include "../settlement/settlement.h"
#include "../sim/keyed_random.h"
#include "../world/chunk_manager.h"
#include "../world/day_cycle.h"
#include "../content/stable_kinds.h"
#include "../ecs/stable_id.h"
#include "../core/log.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace quests {

namespace {

/// Стая выходит не ближе этого к работнику и не дальше — на глазах, но
/// не вплотную: добежать до неё участник успевает.
constexpr f32 PACK_FROM = 9.f, PACK_TO = 13.f;
/// Работник на месте — не дальше этого от места работы.
constexpr f32 WORKER_AT_SITE = 1.5f * (f32)DEFEND_RADIUS;
/// Сколько мест для стаи пробовать за такт: склон, вода, стена.
constexpr u32 PACK_TRIES = 6;
/// Стая — у работника, пока её твари не дальше этого от него.
constexpr f32 PACK_HOLD = 32.f;
/// Ушёл дальше этого от места — бой не засчитывается и начнётся заново.
constexpr f32 DEFEND_LEAVE = 3.f * (f32)DEFEND_RADIUS;

f32 flat(const glm::vec3& a, const glm::ivec3& b) {
    const f32 dx = a.x - ((f32)b.x + 0.5f), dz = a.z - ((f32)b.z + 0.5f);
    return std::sqrt(dx * dx + dz * dz);
}

/// Сущность жителя в мире по ключу особи; пустая — он не вселён.
ecs::Entity residentEntity(ecs::Registry& reg, u64 key) {
    return reg.byStableId(ecs::keyedStableId(content::STABLE_NPC, key));
}

/// Рабочие часы поселений (settlement::WORK_FROM–WORK_TO) — по их часам.
bool workHours(const settlement::Settlements& all) {
    const f64 day = (f64)world::DayCycle::DAY_LENGTH_SEC;
    const f64 tod = all.time() / day - std::floor(all.time() / day);
    return tod >= settlement::WORK_FROM && tod < settlement::WORK_TO;
}

/// Сколько тварей вида `mob` живо у работника.
u32 packAlive(ecs::Registry& reg, u16 mob, const glm::vec3& at) {
    u32 n = 0;
    auto& pool = reg.pool<mobs::MobTag>();
    for (usize i = 0; i < pool.size(); ++i) {
        if (pool.at((u32)i).id != mob) continue;
        const ecs::Entity e = pool.entityAt((u32)i);
        const auto* tf = reg.get<ecs::Transform>(e);
        const auto* hp = reg.get<ecs::Health>(e);
        if (!tf || !hp || hp->current <= 0.f) continue;
        const glm::vec3 d = tf->position - at;
        if (d.x * d.x + d.z * d.z <= PACK_HOLD * PACK_HOLD) ++n;
    }
    return n;
}

/// Стая на работника — волна. Ключ — задание и номер волны: та же волна
/// у того же задания выходит там же. Сколько поставлено.
u32 sendPack(ecs::Registry& reg, world::ChunkManager& world, sim::Participants all, const Quest& q,
             ecs::Entity worker, const glm::vec3& at, u32 wave) {
    const u64 key = sim::randomKey(world.seed(), content::RAND_DEFEND_PACK, q.id, wave);
    std::vector<ecs::Entity> pack;
    u32 placed = 0;
    for (u32 t = 0; t < PACK_TRIES && placed == 0; ++t) {
        const f32 a = sim::rangeOf(sim::subKey(key, t * 2), 0.f, 6.2831853f);
        const f32 d = sim::rangeOf(sim::subKey(key, t * 2 + 1), PACK_FROM, PACK_TO);
        pack.clear();
        placed = mobs::spawnGroup(world, reg, q.tmpl.targetMobId,
                                  at + glm::vec3(std::cos(a) * d, 0.f, std::sin(a) * d),
                                  sim::subKey(key, 100 + t), defendPackSize(), defendPackSize(), all,
                                  6.f, &pack);
    }
    // Стая идёт на работника: на него и вышла.
    for (const ecs::Entity m : pack)
        if (auto* mai = reg.get<mobs::MobAI>(m)) {
            mai->target = worker;
            mai->targetCooldown = 1.5f;
        }
    return placed;
}

void releaseWorker(ecs::Registry& reg, ecs::Entity worker) {
    if (auto* ai = worker.valid() ? reg.get<npc::NpcAI>(worker) : nullptr) ai->holdAtWork = false;
}

} // namespace

u32 defendPackSize() {
    // Сложность мира — лёгкая, другой пока нет: выбор появится при
    // создании мира (Р23). Сложность задания меняет время и награду.
    return std::min<u32>(3u, mobs::GROUP_MAX);
}

bool tickErrands(ecs::Registry& reg, world::ChunkManager& world,
                 const sim::ParticipantView& who, sim::Participants all, f32 dt,
                 std::vector<LostQuest>* lost) {
    auto* log = reg.get<QuestLog>(who.entity);
    if (!log) return false;
    // Только читает — константно: неконстантный find доводит начатый
    // догон региона до конца сразу, мимо предела такта (SIM-001), а
    // поручению хватит записи, которая догонит время в свой черёд.
    const settlement::Settlements* settlements = reg.service<settlement::Settlements>();
    bool changed = false;
    // Проваленные уходят из журнала после обхода: обход идёт по нему.
    std::vector<ecs::Entity> failed;

    for (ecs::Entity qe : log->activeQuests) {
        Quest* q = reg.get<Quest>(qe);
        if (!q || q->state != QuestState::Active || q->partnerKey == 0) continue;
        const bool deliver = q->tmpl.type == QuestType::Deliver;
        if (!deliver && q->tmpl.type != QuestType::Defend) continue;

        // Житель умер — дела к нему больше нет. Живость — у поселения:
        // сущности может не быть, а смерть записана. Ушёл к соседям — не
        // умер (INTEG-002, б; решение автора 2 ноября 2026): поручение идёт
        // за ним — место дела переезжает к его новому дому, а пока он в
        // пути, задание ждёт.
        const settlement::Settlement* home = settlements ? settlements->find(q->villageId) : nullptr;
        const settlement::Resident* r = nullptr;
        if (home) {
            const settlement::Settlements::Whereabouts w = settlements->whereabouts(q->villageId, q->partnerKey);
            if (w.onRoad) {
                // В пути — ждём; бой у прежнего места — не в счёт.
                if (!deliver && q->defendStage != DEFEND_WAITING) {
                    q->defendStage = DEFEND_WAITING;
                    q->defendTimer = 0.f;
                    q->progress = 0;
                    releaseWorker(reg, residentEntity(reg, q->partnerKey));
                    changed = true;
                }
                continue;
            }
            r = w.resident;
            if (r) {
                // Цель — там, где он живёт сейчас, и когда вернулся домой:
                // «доставь» — к его дому, «защити» — к месту его ремесла у
                // той деревни (своего места там нет — к дому). Дома это
                // то же место, что дало задание.
                glm::vec3 place = r->home;
                const settlement::Settlement* now = settlements->find(w.at);
                const settlement::SiteKind kind = settlement::professions().get(r->job).site;
                if (!deliver && now && kind != settlement::SiteKind::None)
                    if (const settlement::Site* site = now->siteOf(kind)) place = site->at;
                const glm::ivec3 at{ (i32)std::floor(place.x), (i32)std::floor(place.y),
                                     (i32)std::floor(place.z) };
                if (q->tmpl.targetLocation != at) {
                    q->tmpl.targetLocation = at;
                    if (!deliver) {
                        // Бой у прежнего места не досчитывается у нового.
                        q->defendStage = DEFEND_WAITING;
                        q->defendTimer = 0.f;
                        q->progress = 0;
                        releaseWorker(reg, residentEntity(reg, q->partnerKey));
                    }
                    changed = true;
                    LOGI("Errand: житель задания %u переехал — дело идёт за ним", q->id);
                }
            }
        }
        const ecs::Entity worker = deliver ? ecs::Entity{} : residentEntity(reg, q->partnerKey);
        const ecs::Health* hp = worker.valid() ? reg.get<ecs::Health>(worker) : nullptr;
        if ((home && (!r || !r->alive)) || (hp && hp->current <= 0.f)) {
            releaseWorker(reg, worker);
            changed = true;
            LOGI("Quest failed: %s — житель погиб", questTitle(*q).c_str());
            failed.push_back(qe);
            continue;
        }
        if (deliver) continue;

        auto* ai = worker.valid() ? reg.get<npc::NpcAI>(worker) : nullptr;
        const auto* wtf = worker.valid() ? reg.get<ecs::Transform>(worker) : nullptr;
        const f32 fromSite = flat(who.position, q->tmpl.targetLocation);

        if (q->defendStage == DEFEND_WAITING) {
            if (!ai || !wtf || !settlements || fromSite > (f32)DEFEND_RADIUS) continue;
            // Защитник пришёл днём — работник выходит на место, даже
            // если сегодня уже работал: он ждал прикрытия. Ночью — ждём.
            if (ai->state != npc::NpcAI::Work || ai->workPhase == npc::NpcAI::Homeward) {
                if (!workHours(*settlements) || ai->state == npc::NpcAI::Flee ||
                    ai->state == npc::NpcAI::Dead)
                    continue;
                ai->state = npc::NpcAI::Work;
                ai->workPhase = npc::NpcAI::ToSite;
                // Работа на месте задания, а не сбор у колодца (3.4.14,
                // шаг 8): нёс сорванное домой — понесёт после.
                ai->gathering = false;
                ai->workSpot = glm::vec3((f32)q->tmpl.targetLocation.x + 0.5f, wtf->position.y,
                                         (f32)q->tmpl.targetLocation.z + 0.5f);
                ai->stateTime = 0.f;
                ai->repathCooldown = 0.f;
                changed = true;
                continue;
            }
            // Стая выходит, когда работник на месте.
            if (flat(wtf->position, q->tmpl.targetLocation) > WORKER_AT_SITE) continue;
            const u32 placed = sendPack(reg, world, all, *q, worker, wtf->position, 0);
            if (placed == 0) continue;
            q->defendStage = DEFEND_UNDER_ATTACK;
            q->defendTimer = (f32)std::max(1, q->tmpl.requiredCount);
            ai->holdAtWork = true;
            changed = true;
            LOGI("Defend: стая из %u вышла на работника (задание %u)", placed, q->id);
            continue;
        }

        // Бой засчитывается, пока защитник у места и работник в мире.
        // Ушёл далеко или работника нет (загрузка, ушёл из памяти) —
        // бой начнётся заново: стая не сохраняется, и задание иначе
        // досчитывалось бы без неё.
        if (!ai || !wtf || fromSite > DEFEND_LEAVE) {
            q->defendStage = DEFEND_WAITING;
            q->defendTimer = 0.f;
            q->progress = 0;
            releaseWorker(reg, worker);
            changed = true;
            continue;
        }
        ai->holdAtWork = true;
        // Стаи у работника нет (перебили, разошлась, загрузка посреди
        // боя) — выходит следующая волна: держаться отведённое время.
        if (packAlive(reg, q->tmpl.targetMobId, wtf->position) == 0) {
            const u32 wave = (u32)std::max(1, q->progress + 1);
            sendPack(reg, world, all, *q, worker, wtf->position, wave);
        }
        q->defendTimer = std::max(0.f, q->defendTimer - dt);
        const i32 held = q->tmpl.requiredCount - (i32)std::ceil(q->defendTimer);
        if (held != q->progress) { q->progress = held; changed = true; }
        if (q->defendTimer <= 0.f) {
            q->progress = q->tmpl.requiredCount;
            q->state = QuestState::Completed;
            releaseWorker(reg, worker);
            changed = true;
        }
    }
    for (const ecs::Entity qe : failed) failQuest(reg, *log, qe, LostWhy::PartnerDied, lost);
    return changed;
}

void releaseErrandWorker(ecs::Registry& reg, const Quest& q) {
    if (q.tmpl.type != QuestType::Defend || q.partnerKey == 0) return;
    releaseWorker(reg, residentEntity(reg, q.partnerKey));
}

} // namespace quests
