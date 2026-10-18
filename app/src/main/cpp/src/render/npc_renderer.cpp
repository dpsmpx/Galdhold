/**
 * @file npc_renderer.cpp
 * @brief Рендер: жители и игрок воксельными моделями, предмет в руке, метки.
 */
#include "npc_renderer.h"
#include "mob_renderer.h"
#include "../npc/npc_def.h"
#include "../npc/npc_ai.h"
#include "../ecs/components.h"
#include "../ecs/interpolation.h"
#include "../core/orientation.h"
#include "../entity/rig.h"
#include "../npc/npc_rig.h"
#include "../player/gesture.h"
#include "../player/player_rig.h"
#include "../combat/components.h"
#include "../combat/guard.h"
#include "../combat/weapon.h"
#include "../entity/locomotion.h"
#include "../items/item_def.h"
#include "../items/inventory.h"
#include "../items/item_models.h"
#include "../core/log.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace render {

void NpcRenderer::buildModels() {
    if (built_) return;

    // Все облики всех жителей — сразу. Строить меш посреди кадра,
    // когда облик впервые попался на глаза, значило бы грузить буфер
    // видеокарты на ходу.
    for (u16 id = 1; id < npc::NPC_COUNT; ++id)
        for (u8 v = 0; v < npc::NPC_VARIANTS; ++v)
            set_.addRig(npc::rigForVariant(id, v));
    set_.addRig(player::rig());

    for (u32 k = 0; k < (u32)entity::Marker::Count; ++k)
        markerMesh_[k] = set_.addModel(entity::markerModel((entity::Marker)k));

    // В руке — модели самих предметов: оружие, инструменты и факел.
    heldMesh_.assign(items::ITEM_COUNT, CreatureModels::NONE);
    for (u16 id = 1; id < items::ITEM_COUNT; ++id)
        if (items::items().get(id).name && items::heldInHand(id))
            heldMesh_[id] = set_.addModel(items::itemModel(id));

    built_ = true;
}

bool NpcRenderer::init(vk::Context& ctx, const platform::Assets* mgr, VkDescriptorSetLayout descLayout) {
    buildModels();
    if (!models_.init(ctx, mgr, descLayout, /*outline=*/true)) return false;
    if (!models_.setModels(ctx, set_.meshes())) return false;
    LOGI("NpcRenderer готов: мешей %zu", set_.meshes().size());
    return true;
}

void NpcRenderer::appendHeld(ecs::Registry& reg, ecs::Entity e, const entity::Rig& rig,
                             const entity::Pose& pose, const glm::vec3& root, f32 yaw,
                             f32 flash)
{
    const auto* eq = reg.get<combat::EquippedWeapon>(e);
    u16 item = eq ? items::items().itemForWeapon(eq->weaponId) : 0;
    // Кулак: в руке то, что выбрано на поясе, если это держат в руке —
    // кирка, топор, лопата, факел. Факел из ячейки пояса и раньше
    // светил из руки (LightField::heldLight), только самого факела в
    // ней видно не было, как и кирки, которой игрок бьёт камень.
    if (!eq || eq->weaponId == combat::WEAPON_NONE) {
        if (const auto* inv = reg.get<items::Inventory>(e)) {
            const items::ItemStack& s = inv->hotbarSlot(inv->activeHotbar);
            if (!s.empty() && heldMesh(s.itemId) != CreatureModels::NONE) item = s.itemId;
        }
    }
    const u32 mesh = heldMesh(item);
    if (mesh == CreatureModels::NONE) return;
    placeHeld(mesh, items::itemModel(item), entity::resolveGrip(rig, pose, root, yaw),
              flash, models_.pending(), items::heldUpright(item));
}

void NpcRenderer::rebuild(ecs::Registry& reg, f32 timeSec, bool showPlayer, f32 alpha) {
    models_.begin();
    ModelInstances& out = models_.pending();

    auto& pool = reg.pool<npc::NpcAI>();
    for (usize i = 0; i < pool.size(); ++i) {
        ecs::Entity e = pool.entityAt((u32)i);
        auto* ai   = pool.get(e);
        auto* tf   = reg.get<ecs::Transform>(e);
        auto* tag  = reg.get<npc::NpcTag>(e);
        auto* vel  = reg.get<ecs::Velocity>(e);
        auto* hp   = reg.get<ecs::Health>(e);
        if (!ai || !tf || !tag || !vel || !hp) continue;
        const glm::vec3 at = ecs::drawPosition(reg, e, *tf, alpha);
        if (range_.culls(at)) continue;

        const npc::NpcDef& def = npc::npcRegistry().get(tag->id);
        if (tag->id == npc::NPC_NONE) continue;

        // Поворот БЕРЁТСЯ из состояния сущности, а не вычисляется
        // здесь. Прежний код считал его из мгновенной скорости в
        // локальную переменную и обнулял при остановке — отсюда
        // мгновенный разворот на север, стоило NPC встать.
        glm::vec2 velXZ { vel->linear.x, vel->linear.z };
        const auto* fc = reg.get<ecs::Facing>(e);
        const f32 yaw = fc ? ecs::drawYaw(reg, e, *fc, alpha) : orient::yawFromDirection(velXZ.x, velXZ.y);
        const f32 speedNorm = glm::min(1.f, glm::length(velXZ) /
                                              std::max(0.1f, def.moveSpeed));

        // Облик особи, а не вида: шесть селян в деревне обязаны
        // отличаться друг от друга не только координатами.
        const auto* look = reg.get<ecs::Appearance>(e);
        const entity::Rig& rig = npc::rigFor(tag->id, look ? look->seed : 0u);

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
        st.death     = (ai->state == npc::NpcAI::Dead) ? ai->deathTimer : 0.f;
        // Замах жителя. Раньше st.attack здесь не выставлялся вовсе:
        // стражник рубил волка, не шевельнув рукой.
        st.attack      = (st.death > 0.f) ? 0.f : ai->swing.pose();
        st.attackShape = combat::weapons().get(def.weaponId).shape;

        entity::Pose pose;
        anim::poseFor(rig, pose, st);

        // Смерть: тело ещё и оседает — заваливание задаёт поза.
        const f32 deathSink = (ai->state == npc::NpcAI::Dead)
                            ? std::min(0.8f, ai->deathTimer * 0.5f) : 0.f;
        const glm::vec3 root = at - glm::vec3(0.f, deathSink, 0.f);

        const f32 flash = ai->damageFlash > 0.f ? ai->damageFlash / 0.15f : 0.f;
        const usize first = out.size();
        placeCreature(set_, rig, pose, root, yaw, flash, out);
        appendHeld(reg, e, rig, pose, root, yaw, flash);
        // Под прицелом — обвести; метка над головой — нет.
        if (e == outlined_) models_.markOutline(first, outlineColor_);

        // ---- Метка над головой ----
        //
        // Не часть тела: она не поворачивается вместе с суставами и
        // не участвует в анимации, поэтому в оснастке ей не место.
        if (ai->state != npc::NpcAI::Dead) {
            const bool quest  = (def.role == npc::NpcRole::QuestGiver);
            const bool trader = (def.role == npc::NpcRole::Trader);
            if (quest || trader) {
                VoxelModelInstance inst{};
                inst.pos   = at + glm::vec3(0.f, def.bodyHeight + 0.2f, 0.f);
                inst.scale = 1.f;
                inst.rot   = orient::yawQuat(yaw);
                inst.tintGpu = packInstanceColor(0xFFFFFFFFu);
                inst.flash = 0.f;
                out.push_back({ markerMesh(quest ? entity::Marker::Quest
                                                 : entity::Marker::Trade), inst });
            }
        }
    }

    if (showPlayer) appendPlayer(reg, timeSec, alpha);
}

// Игрок рисуется ЗДЕСЬ, а не отдельным рендером.
//
// Он такой же двуногий, как селянин, и модели у него из того же
// вокселя, поэтому свой конвейер, свой буфер и свой вызов отрисовки
// ему не нужны — это была бы лишняя цена за отсутствующее отличие.
void NpcRenderer::appendPlayer(ecs::Registry& reg, f32 timeSec, f32 alpha) {
    auto& pool = reg.pool<ecs::PlayerTag>();
    for (usize i = 0; i < pool.size(); ++i) {
        const ecs::Entity e = pool.entityAt((u32)i);
        const auto* tf = reg.get<ecs::Transform>(e);
        const auto* vel = reg.get<ecs::Velocity>(e);
        if (!tf || !vel) continue;
        const glm::vec3 at = ecs::drawPosition(reg, e, *tf, alpha);

        const auto* fc = reg.get<ecs::Facing>(e);
        const auto* gt = reg.get<ecs::Gait>(e);
        const auto* ws = reg.get<combat::WeaponState>(e);

        const glm::vec2 velXZ { vel->linear.x, vel->linear.z };
        const f32 yaw = fc ? ecs::drawYaw(reg, e, *fc, alpha) : orient::yawFromDirection(velXZ.x, velXZ.y);

        // Нормируем по скорости бега: на спринте шаг обязан быть
        // шире, чем на шаге, — иначе обе скорости выглядят одинаково.
        const f32 speedNorm = glm::min(1.f, glm::length(velXZ) / 7.5f);

        const entity::Rig& rg = player::rig();

        anim::AnimState st;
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
        // Знаковое: −1 рука отведена в замахе, +1 прошла сквозь цель.
        // clamp к [0,1] здесь срезал бы ровно ту половину дуги,
        // которая и предупреждает об ударе.
        st.attack    = ws ? glm::clamp(ws->swingAnim, -1.f, 1.f) : 0.f;
        // Дуга — из оружия в руке. Меч рубит поперёк, топор сверху,
        // копьё колет: десять классов оружия перестали быть одним
        // движением с разными числами.
        if (const auto* eq = reg.get<combat::EquippedWeapon>(e))
            st.attackShape = combat::weapons().get(eq->weaponId).shape;
        // Сорвал рукой — рука тянется вперёд и назад, тем же движением,
        // что укол кинжалом, но без замаха (player::Gesture). Удар,
        // если идёт, важнее.
        if (const auto* g = reg.get<player::Gesture>(e); g && g->reach > 0.f && st.attack == 0.f) {
            st.attack      = player::gestureArm(g->reach) * 0.8f;
            st.attackShape = anim::AttackShape::Stab;
        }
        // Поза финишера (ROADMAP 3.4.1, раздел 8) важнее обычного удара:
        // замах и высвобождение — движением своей формы. Всплеск у
        // стрелкового и магического — жестом заклинателя.
        if (const auto* g = reg.get<player::Gesture>(e); g && g->finisher > 0.f) {
            const auto form = (combat::FinisherForm)g->finisherForm;
            st.attack = player::finisherArm(g->finisher, form == combat::FinisherForm::Flurry);
            switch (form) {
                case combat::FinisherForm::Sweep:  st.attackShape = anim::AttackShape::Slash;  break;
                case combat::FinisherForm::Smash:  st.attackShape = anim::AttackShape::Chop;   break;
                case combat::FinisherForm::Lance:  st.attackShape = anim::AttackShape::Thrust; break;
                case combat::FinisherForm::Flurry: st.attackShape = anim::AttackShape::Stab;   break;
                default:                           st.attackShape = anim::AttackShape::Cast;   break;
            }
        }
        // Поднятая защита видна на модели: в третьем лице это
        // единственное, по чему игрок понимает, что она и правда
        // поднята, — и единственное, по чему это видит тварь.
        if (const auto* g = reg.get<combat::GuardState>(e))
            st.guard = g->pose;

        entity::Pose pose;
        anim::poseFor(rg, pose, st);

        placeCreature(set_, rg, pose, at, yaw, 0.f, models_.pending());
        // В руке — то, что надето: игрок видит свой меч так же, как
        // меч стражника. Раньше в руке игрока не было ничего.
        appendHeld(reg, e, rg, pose, at, yaw, 0.f);
    }
}

void NpcRenderer::upload(vk::Context& ctx) {
    models_.upload(ctx);
}

void NpcRenderer::render(vk::Context& ctx, VkDescriptorSet set) {
    models_.render(ctx, set);
}

void NpcRenderer::destroy() {
    models_.destroy();
}

} // namespace render
