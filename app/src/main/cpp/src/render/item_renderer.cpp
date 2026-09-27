/**
 * @file item_renderer.cpp
 * @brief Рендер: меширование чанков, отсечение, инстансинг, камера.
 */
#include "item_renderer.h"
#include "../items/throwable.h"
#include "../items/item_pickup.h"
#include "../items/item_def.h"
#include "../items/item_models.h"
#include "../ecs/components.h"
#include "../core/orientation.h"
#include "../core/log.h"
#include <cstring>
#include <cmath>
#include <vector>

namespace render {

// Вершинный формат и геометрия куба — общие для всех рендеров
// MobInstance, см. MOB_ATTRS в mob_renderer.h.

ModelPose pickupPose(const items::ItemPickup& p, const glm::vec3& at, f32 modelHeight) {
    // Поворот по месту: соседние предметы лежат вразнобой, а один и
    // тот же — всегда одинаково, кадр за кадром.
    const f32 yaw = at.x * 1.7f + at.z * 2.3f;
    ModelPose pose;
    if (p.onGround) {
        pose.rot = orient::yawQuat(yaw);
        // На волосок над землёй: иначе нижняя грань спорит с верхом
        // блока за один и тот же пиксель.
        pose.pos = at + glm::vec3(0.f, 0.004f, 0.f);
        return pose;
    }
    // В полёте кувыркается — вокруг своей середины, а не вокруг
    // точки, на которой лежал бы.
    const f32 angle = p.lifeRemaining * 7.f;
    pose.rot = orient::qmul(orient::yawQuat(yaw),
                            orient::axisQuat(glm::vec3(1.f, 0.35f, 0.6f), angle));
    const glm::vec3 mid{ 0.f, modelHeight * 0.5f, 0.f };
    pose.pos = at + mid - orient::qrot(pose.rot, mid);
    return pose;
}

u32 pickupCopies(u16 count) {
    return count >= 16 ? 3u : (count >= 2 ? 2u : 1u);
}

bool ItemRenderer::init(vk::Context& ctx, AAssetManager* mgr, VkDescriptorSetLayout descLayout) {
    // Модели всех предметов — один раз, одним буфером. Номер модели —
    // номер предмета; у пустых номеров меш пустой, и рисовать их нечем.
    if (!models_.init(ctx, mgr, descLayout)) return false;
    std::vector<VoxelMesh> meshes(PAD_MODEL + 1);
    modelHeight_.assign(PAD_MODEL + 1, 0.f);
    meshes[PAD_MODEL] = meshVoxelModel(items::trampolinePadModel());
    for (u16 id = 1; id < items::ITEM_COUNT; ++id) {
        if (!items::items().get(id).name) continue;
        meshes[id] = meshVoxelModel(items::itemModel(id));
        modelHeight_[id] = meshes[id].boundsMax.y - meshes[id].boundsMin.y;
    }
    if (!models_.setModels(ctx, meshes)) return false;

    LOGI("ItemRenderer готов");
    return true;
}

void ItemRenderer::rebuild(ecs::Registry& reg) {
    models_.begin();

    auto& pool = reg.pool<items::ItemPickup>();
    for (usize i = 0; i < pool.size(); ++i) {
        ecs::Entity e = pool.entityAt((u32)i);
        auto* p  = pool.get(e);
        auto* tf = reg.get<ecs::Transform>(e);
        if (!p || !tf) continue;
        if (range_.culls(tf->position)) continue;
        if (p->stack.empty()) continue;
        const u16 id = p->stack.itemId;
        if (id >= modelHeight_.size()) continue;

        // Перед тем как истлеть, предмет мигает. Модели рисуются без
        // смешивания, так что мигание — это кадры, в которые его нет.
        if (p->lifeRemaining < 5.f && std::sin(p->blinkTimer * 3.14159f) < 0.f) continue;

        const ModelPose pose = pickupPose(*p, tf->position, modelHeight_[id]);
        models_.add(id, pose.pos, pose.rot, 1.f, 0xFFFFFFFFu);

        // Стопка — горкой: ещё одна-две модели рядом, со своим
        // поворотом, чуть выше.
        const u32 copies = pickupCopies(p->stack.count);
        for (u32 k = 1; k < copies; ++k) {
            const glm::vec4 turn = orient::yawQuat(0.9f * (f32)k);
            const glm::vec4 rot = orient::qmul(pose.rot, turn);
            const glm::vec3 off = orient::qrot(pose.rot,
                glm::vec3(0.07f * (f32)k, 0.012f * (f32)k, -0.05f * (f32)k));
            models_.add(id, pose.pos + off, rot, 1.f, 0xFFFFFFFFu);
        }
    }

    // ---- Брошенные батуты ----
    //
    // Рисуются здесь же: это такая же лежащая в мире коробка, и
    // заводить ради неё отдельный конвейер не за чем. Площадка
    // низкая и широкая — по ней и видно, что это не предмет, который
    // можно подобрать.
    {
        auto& tramps = reg.pool<items::Trampoline>();
        for (usize i = 0; i < tramps.size(); ++i) {
            const ecs::Entity e = tramps.entityAt((u32)i);
            auto* t  = tramps.get(e);
            auto* tf = reg.get<ecs::Transform>(e);
            if (!t || !tf) continue;

            // Мигает перед тем, как исчезнуть, — как и подбираемое:
            // кадрами, в которые его нет.
            if (t->lifeRemaining < 5.f && std::sin(t->lifeRemaining * 8.f) < 0.f) continue;

            models_.add(PAD_MODEL, tf->position, orient::yawQuat(0.f), 1.f, 0xFFFFFFFFu);
        }
    }
}

void ItemRenderer::upload(vk::Context& ctx) {
    models_.upload(ctx);
}

void ItemRenderer::render(vk::Context& ctx, VkDescriptorSet set) {
    models_.render(ctx, set);
}

void ItemRenderer::destroy() {
    models_.destroy();
}

} // namespace render
