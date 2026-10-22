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

f32 flat(const glm::vec3& a, const glm::ivec3& b) {
    const f32 dx = a.x - ((f32)b.x + 0.5f), dz = a.z - ((f32)b.z + 0.5f);
    return std::sqrt(dx * dx + dz * dz);
}

/// Сущность жителя в мире по ключу особи; пустая — он не вселён.
ecs::Entity residentEntity(ecs::Registry& reg, u64 key) {
    auto& pool = reg.pool<npc::NpcTag>();
    for (usize i = 0; i < pool.size(); ++i) {
        const ecs::Entity e = pool.entityAt((u32)i);
        if (pool.at((u32)i).persistKey == key) return e;
    }
    return {};
}

void releaseWorker(ecs::Registry& reg, ecs::Entity worker) {
    if (auto* ai = worker.valid() ? reg.get<npc::NpcAI>(worker) : nullptr) ai->holdAtWork = false;
}

} // namespace

u32 defendPackSize(QuestDifficulty d) {
    switch (d) {
        case QuestDifficulty::Trivial: return 2;
        case QuestDifficulty::Easy:    return 3;
        case QuestDifficulty::Normal:  return 4;
        case QuestDifficulty::Hard:    return 5;
        default:                       return 6;
    }
}

bool tickErrands(ecs::Registry& reg, world::ChunkManager& world,
                 const sim::ParticipantView& who, sim::Participants all, f32 dt) {
    auto* log = reg.get<QuestLog>(who.entity);
    if (!log) return false;
    auto* settlements = reg.service<settlement::Settlements>();
    bool changed = false;

    for (ecs::Entity qe : log->activeQuests) {
        Quest* q = reg.get<Quest>(qe);
        if (!q || q->state != QuestState::Active || q->partnerKey == 0) continue;
        const bool deliver = q->tmpl.type == QuestType::Deliver;
        if (!deliver && q->tmpl.type != QuestType::Defend) continue;

        // Житель умер — дела к нему больше нет. Живость — у поселения:
        // сущности может не быть, а смерть записана.
        const settlement::Settlement* home = settlements ? settlements->find(q->villageId) : nullptr;
        const settlement::Resident* r = home ? home->resident(q->partnerKey) : nullptr;
        const ecs::Entity worker = deliver ? ecs::Entity{} : residentEntity(reg, q->partnerKey);
        const ecs::Health* hp = worker.valid() ? reg.get<ecs::Health>(worker) : nullptr;
        if ((home && (!r || !r->alive)) || (hp && hp->current <= 0.f)) {
            q->state = QuestState::Failed;
            releaseWorker(reg, worker);
            changed = true;
            LOGI("Quest failed: %s — житель погиб", questTitle(*q).c_str());
            continue;
        }
        if (deliver) continue;

        auto* ai = worker.valid() ? reg.get<npc::NpcAI>(worker) : nullptr;
        const auto* wtf = worker.valid() ? reg.get<ecs::Transform>(worker) : nullptr;

        if (q->defendStage == DEFEND_WAITING) {
            // Стая выходит, когда участник у места, а работник там и за
            // делом: днём, в рабочие часы. Иначе ждём.
            if (!ai || !wtf || ai->state != npc::NpcAI::Work || ai->workPhase == npc::NpcAI::Homeward)
                continue;
            if (flat(who.position, q->tmpl.targetLocation) > (f32)DEFEND_RADIUS ||
                flat(wtf->position, q->tmpl.targetLocation) > WORKER_AT_SITE)
                continue;
            const u64 key = sim::randomKey(world.seed(), content::RAND_DEFEND_PACK, q->id, 0);
            u32 placed = 0;
            std::vector<ecs::Entity> pack;
            for (u32 t = 0; t < PACK_TRIES && placed == 0; ++t) {
                const f32 a = sim::rangeOf(sim::subKey(key, t * 2), 0.f, 6.2831853f);
                const f32 d = sim::rangeOf(sim::subKey(key, t * 2 + 1), PACK_FROM, PACK_TO);
                const glm::vec3 at = wtf->position + glm::vec3(std::cos(a) * d, 0.f, std::sin(a) * d);
                pack.clear();
                placed = mobs::spawnGroup(world, reg, q->tmpl.targetMobId, at, sim::subKey(key, 100 + t),
                                          defendPackSize(q->tmpl.difficulty),
                                          defendPackSize(q->tmpl.difficulty), all, 6.f, &pack);
            }
            if (placed == 0) continue;
            // Стая идёт на работника: на него и вышла.
            for (const ecs::Entity m : pack)
                if (auto* mai = reg.get<mobs::MobAI>(m)) {
                    mai->target = worker;
                    mai->targetCooldown = 1.5f;
                }
            q->defendStage = DEFEND_UNDER_ATTACK;
            q->defendTimer = (f32)std::max(1, q->tmpl.requiredCount);
            ai->holdAtWork = true;
            changed = true;
            LOGI("Defend: стая из %u вышла на работника (задание %u)", placed, q->id);
            continue;
        }

        // Бой: работник стоит, время идёт.
        if (ai) ai->holdAtWork = true;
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
    return changed;
}

} // namespace quests
