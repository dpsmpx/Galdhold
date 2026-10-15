/**
 * @file motion.cpp
 * @brief Тело в движении: куда смотрит, фаза шага и походка — из скорости.
 */
#include "motion.h"
#include "locomotion.h"
#include "../core/orientation.h"
#include "../ecs/components.h"
#include "../ecs/registry.h"
#include "../mobs/mob_ai.h"
#include "../mobs/mob_def.h"
#include "../npc/npc_def.h"
#include <algorithm>
#include <cmath>

namespace entity {

void advanceBodies(ecs::Registry& registry, f32 dt) {
    // Направление движения берётся из скорости, а модельный yaw
    // догоняет его с ограниченной угловой скоростью по кратчайшей
    // дуге. Рендер это состояние только ЧИТАЕТ — раньше он вычислял
    // угол сам, каждый кадр заново, и обнулял при остановке.
    auto& facings = registry.pool<ecs::Facing>();
    for (usize i = 0; i < facings.size(); ++i) {
        ecs::Entity fe = facings.entityAt((u32)i);
        auto* fc = facings.get(fe);
        auto* fv = registry.get<ecs::Velocity>(fe);
        if (!fc || !fv) continue;
        orient::advanceFacing(*fc, fv->linear, dt);

        // Фаза шага — здесь же и из той же скорости. Раньше её
        // двигал ИИ строчками `walkPhase += dt * 9.f`, своими
        // на каждое состояние: скорость и длина шага не были
        // связаны ничем, и ноги скользили.
        // Пятится — модель смотрит не туда, куда идёт тело (лучник лицом
        // к цели, разворот на месте): шаг — назад.
        if (auto* g = registry.get<ecs::Gait>(fe)) {
            const f32 sp = std::sqrt(fv->linear.x * fv->linear.x + fv->linear.z * fv->linear.z);
            const f32 along = fv->linear.x * std::sin(fc->yaw) + fv->linear.z * std::cos(fc->yaw);
            anim::advanceGait(*g, fv->linear, dt, along < -0.2f * sp);
        }

        // Состояние передвижения — оттуда же. Выбирается по
        // фактической скорости и признаку опоры, а не по
        // состоянию ИИ: преследовать можно и в падении.
        if (auto* lo = registry.get<ecs::Locomotion>(fe)) {
            const f32 sp = std::sqrt(fv->linear.x * fv->linear.x + fv->linear.z * fv->linear.z);
            f32 maxSp = 6.f;
            if (auto* mt = registry.get<mobs::MobTag>(fe))
                maxSp = std::max(0.5f, mobs::mobRegistry().get(mt->id).chaseSpeed);
            else if (auto* nt = registry.get<npc::NpcTag>(fe))
                maxSp = std::max(0.5f, npc::npcRegistry().get(nt->id).moveSpeed);
            anim::advanceLocomotion(*lo, std::min(1.f, sp / maxSp), fv->linear.y, lo->grounded, dt);
        }
    }
}

} // namespace entity
