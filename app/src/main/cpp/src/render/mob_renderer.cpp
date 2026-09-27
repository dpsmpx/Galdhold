/**
 * @file mob_renderer.cpp
 * @brief Рендер: мобы воксельными моделями; общий формат коробок-инстансов.
 */
#include "mob_renderer.h"
#include "../mobs/mob_def.h"
#include "../mobs/mob_ai.h"
#include "../ecs/components.h"
#include "../core/orientation.h"
#include "../entity/rig.h"
#include "../entity/mob_rigs.h"
#include "../entity/locomotion.h"
#include "../core/log.h"
#include <cstring>
#include <cmath>
#include <algorithm>

namespace render {

// Единичный куб: 24 вершины, по четыре на грань, в порядке
// -Z, +Z, -X, +X, -Y, +Y. На нём рисуются капли, осколки и свечение
// заклинаний; существа и предметы — воксельными моделями.
const CubeVertex MOB_CUBE_V[24] = {
    // -Z
    {{-0.5f,-0.5f,-0.5f}},{{ 0.5f,-0.5f,-0.5f}},{{ 0.5f, 0.5f,-0.5f}},{{-0.5f, 0.5f,-0.5f}},
    // +Z
    {{-0.5f,-0.5f, 0.5f}},{{ 0.5f,-0.5f, 0.5f}},{{ 0.5f, 0.5f, 0.5f}},{{-0.5f, 0.5f, 0.5f}},
    // -X
    {{-0.5f,-0.5f,-0.5f}},{{-0.5f, 0.5f,-0.5f}},{{-0.5f, 0.5f, 0.5f}},{{-0.5f,-0.5f, 0.5f}},
    // +X
    {{ 0.5f,-0.5f,-0.5f}},{{ 0.5f, 0.5f,-0.5f}},{{ 0.5f, 0.5f, 0.5f}},{{ 0.5f,-0.5f, 0.5f}},
    // -Y
    {{-0.5f,-0.5f,-0.5f}},{{ 0.5f,-0.5f,-0.5f}},{{ 0.5f,-0.5f, 0.5f}},{{-0.5f,-0.5f, 0.5f}},
    // +Y
    {{-0.5f, 0.5f,-0.5f}},{{ 0.5f, 0.5f,-0.5f}},{{ 0.5f, 0.5f, 0.5f}},{{-0.5f, 0.5f, 0.5f}},
};
// Все грани обходятся против часовой стрелки при взгляде СНАРУЖИ.
// Раньше -Z, -X и +Y были намотаны наоборот, и при отсечении
// задних граней половина каждого куба просвечивала насквозь.
const u32 MOB_CUBE_I[36] = {
     0, 2, 1,   0, 3, 2,     // -Z
     4, 5, 6,   4, 6, 7,     // +Z
     8,10, 9,   8,11,10,     // -X
    12,13,14,  12,14,15,     // +X
    16,17,18,  16,18,19,     // -Y
    20,22,21,  20,23,22,     // +Y
};

void MobRenderer::buildModels() {
    if (built_) return;
    for (u16 id = 1; id < mobs::MOB_COUNT; ++id)
        set_.addRig(mobs::rigFor(id));
    built_ = true;
}

bool MobRenderer::init(vk::Context& ctx, AAssetManager* mgr, VkDescriptorSetLayout descLayout) {
    buildModels();
    if (!models_.init(ctx, mgr, descLayout)) return false;
    if (!models_.setModels(ctx, set_.meshes())) return false;
    LOGI("MobRenderer готов: мешей частей %zu", set_.meshes().size());
    return true;
}

void MobRenderer::rebuild(ecs::Registry& reg, f32 timeSec) {
    models_.begin();
    ModelInstances& out = models_.pending();

    auto& pool = reg.pool<mobs::MobAI>();
    for (usize i = 0; i < pool.size(); ++i) {
        ecs::Entity e = pool.entityAt((u32)i);
        auto* ai   = pool.get(e);
        auto* tf   = reg.get<ecs::Transform>(e);
        auto* tag  = reg.get<mobs::MobTag>(e);
        auto* vel  = reg.get<ecs::Velocity>(e);
        auto* hp   = reg.get<ecs::Health>(e);
        if (!ai || !tf || !tag || !vel || !hp) continue;

        const mobs::MobDef& def = mobs::mobRegistry().get(tag->id);
        if (tag->id == mobs::MOB_NONE) continue;

        // Поворот БЕРЁТСЯ из состояния сущности, а не вычисляется
        // здесь. Прежний код считал его из мгновенной скорости в
        // локальную переменную и обнулял при остановке — отсюда
        // мгновенный разворот на север, стоило существу встать.
        const glm::vec2 velXZ { vel->linear.x, vel->linear.z };
        const auto* fc = reg.get<ecs::Facing>(e);
        const f32 yaw = fc ? fc->yaw : orient::yawFromDirection(velXZ.x, velXZ.y);

        const f32 speedNorm = glm::min(1.f, glm::length(velXZ) / std::max(0.1f, def.chaseSpeed));
        const bool dying = (ai->deathTimer > 0.f);

        // Определение вида даёт иерархию, анимация — позу, а сборка
        // в мировые части живёт в entity::resolve. Рендер не знает,
        // что такое «нога»: он ставит модель туда, где часть.
        const entity::Rig& rig = mobs::rigFor(tag->id);

        anim::AnimState st;
        // Фаза шага — состояние сущности, посчитанное ПУТЁМ, а не
        // множителем ко времени в ИИ.
        const auto* gt = reg.get<ecs::Gait>(e);
        st.phase     = gt ? gt->phase : 0.f;
        st.time      = timeSec;

        // Прыжок, падение и приземление — состояние сущности, не
        // догадка рендера по вертикальной скорости.
        if (const auto* lo = reg.get<ecs::Locomotion>(e)) {
            st.air  = lo->air;
            st.land = lo->land;
            st.rise = lo->rise;
        }
        st.speedNorm = speedNorm;
        // Замах и удар — одно знаковое число: −1 рука (пасть, корпус)
        // отведена, +1 прошла сквозь цель. Дугу выбирает вид: зверь
        // бросается, двуногий рубит.
        st.attack      = dying ? 0.f : ai->swing.pose();
        st.attackShape = def.attackShape;
        st.death     = dying ? ai->deathTimer : 0.f;

        entity::Pose pose;
        anim::poseFor(rig, pose, st);

        // Вспышка при получении урона: четверть секунды к красному.
        const f32 flash = ai->damageFlash > 0.f ? ai->damageFlash / 0.25f : 0.f;
        placeCreature(set_, rig, pose, tf->position, yaw, flash, out);
    }
}

void MobRenderer::upload(vk::Context& ctx) {
    models_.upload(ctx);
}

void MobRenderer::render(vk::Context& ctx, VkDescriptorSet set, const math::Frustum&) {
    models_.render(ctx, set);
}

void MobRenderer::destroy() {
    models_.destroy();
}

} // namespace render
