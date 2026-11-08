/**
 * @file mob_renderer.cpp
 * @brief Рендер: мобы воксельными моделями; общий формат коробок-инстансов.
 */
#include "mob_renderer.h"
#include "../combat/guard.h"
#include "../combat/components.h"
#include "../mobs/mob_def.h"
#include "../mobs/mob_ai.h"
#include "../ecs/components.h"
#include "../ecs/interpolation.h"
#include "../core/orientation.h"
#include "../entity/rig.h"
#include "../entity/mob_rigs.h"
#include "../entity/locomotion.h"
#include "../items/item_def.h"
#include "../items/item_models.h"
#include "../core/log.h"
#include <cstring>
#include <cmath>
#include <algorithm>

namespace render {

void MobRenderer::buildModels() {
    if (built_) return;
    for (u16 id = 1; id < mobs::MOB_COUNT; ++id)
        set_.addRig(mobs::rigFor(id));
    // Оружие в руке — модель самого предмета, та же, что у игрока.
    weaponMesh_.assign(mobs::MOB_COUNT, CreatureModels::NONE);
    for (u16 id = 1; id < mobs::MOB_COUNT; ++id) {
        const u16 w = mobs::mobRegistry().get(id).weaponId;
        const u16 item = w ? items::items().itemForWeapon(w) : items::ITEM_NONE;
        if (item != items::ITEM_NONE) weaponMesh_[id] = set_.addModel(items::itemModel(item));
    }
    built_ = true;
}

f32 MobRenderer::heldScale(f32 bodyHeight) {
    return std::clamp(bodyHeight / 1.8f, 1.f, 2.2f);
}

bool MobRenderer::init(vk::Context& ctx, const platform::Assets* mgr, VkDescriptorSetLayout descLayout) {
    buildModels();
    if (!models_.init(ctx, mgr, descLayout, /*outline=*/true)) return false;
    if (!models_.setModels(ctx, set_.meshes())) return false;
    LOGI("MobRenderer готов: мешей частей %zu", set_.meshes().size());
    return true;
}

void MobRenderer::rebuild(ecs::Registry& reg, f32 timeSec, f32 alpha) {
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
        const glm::vec3 at = ecs::drawPosition(reg, e, *tf, alpha);
        if (range_.culls(at)) continue;

        const mobs::MobDef& def = mobs::mobRegistry().get(tag->id);
        if (tag->id == mobs::MOB_NONE) continue;

        // Поворот БЕРЁТСЯ из состояния сущности, а не вычисляется
        // здесь. Прежний код считал его из мгновенной скорости в
        // локальную переменную и обнулял при остановке — отсюда
        // мгновенный разворот на север, стоило существу встать.
        const glm::vec2 velXZ { vel->linear.x, vel->linear.z };
        const auto* fc = reg.get<ecs::Facing>(e);
        const f32 yaw = fc ? ecs::drawYaw(reg, e, *fc, alpha) : orient::yawFromDirection(velXZ.x, velXZ.y);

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
        // Поднятая защита фехтовальщика видна на модели: по ней игрок
        // и понимает, что бить в лоб бесполезно (3.2.7).
        if (const auto* g = reg.get<combat::GuardState>(e)) st.guard = g->pose;
        // Подготовка роли видна на модели (3.2.7): таран роет землю —
        // голова ходит вниз и назад, как перед ударом; отравительница
        // готовит лечение — руки подняты, как в начале заклинания.
        if (!dying && ai->rolePhase == mobs::RolePhase::ChargePrep)
            st.attack = mobs::chargePrepAttack(timeSec);
        if (!dying && ai->healPrep > 0.f) {
            st.attack      = -0.9f;
            st.attackShape = anim::AttackShape::Cast;
        }
        st.death     = dying ? ai->deathTimer : 0.f;
        // Состояния, по которым игрок решает (ART-006): спит ли хозяин
        // зала, оглушена ли тварь, откуда пришёл удар.
        if (!dying) {
            const auto* bf = reg.get<mobs::BossFight>(e);
            st.sleep = bf && bf->asleep ? 1.f : 0.f;
            const auto* se = reg.get<combat::StatusEffects>(e);
            if (se && se->stunTime > 0.f) st.stun = std::min(1.f, se->stunTime / 0.25f);
            if (ai->damageFlash > 0.f) {
                // damageFlash ставится на HIT_FLASH_S и убывает: доля
                // отшатывания — от полной к нулю.
                st.hit = ai->damageFlash / mobs::HIT_FLASH_S;
                // Откуда — от ударившего, в осях модели (обратный
                // поворот на её yaw и смещение оснастки). Удар без
                // источника (лава, ловушка) — без направления.
                if (se && se->flashFromSource && se->lastAttacker != 0) {
                    if (const auto* atf = reg.get<ecs::Transform>(reg.fromId(se->lastAttacker))) {
                        const glm::vec3 d = orient::rotateY(atf->position - at, -(yaw + rig.modelYawOffset));
                        const f32 len = std::sqrt(d.x * d.x + d.z * d.z);
                        if (len > 1e-3f) st.hitDir = { d.x / len, d.z / len };
                    }
                }
            }
        }

        entity::Pose pose;
        anim::poseFor(rig, pose, st);

        // Вспышка при получении урона: четверть секунды к красному.
        const f32 flash = ai->damageFlash > 0.f ? ai->damageFlash / 0.25f : 0.f;
        const usize first = out.size();
        placeCreature(set_, rig, pose, at, yaw, flash, out);
        if (const u32 wm = weaponMesh(tag->id); wm != CreatureModels::NONE) {
            const u16 item = items::items().itemForWeapon(def.weaponId);
            placeHeld(wm, items::itemModel(item), entity::resolveGrip(rig, pose, at, yaw),
                      flash, out, items::heldUpright(item), heldScale(def.bodyHeight));
        }
        // Под прицелом — обвести (решение автора 13 октября 2026).
        if (e == outlined_) models_.markOutline(first, outlineColor_);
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
