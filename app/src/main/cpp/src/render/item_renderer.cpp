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
#include "../ecs/interpolation.h"
#include "../core/orientation.h"
#include "../core/log.h"
#include <cstring>
#include <cmath>
#include <vector>

namespace render {

// Вершинный формат и геометрия куба — общие для всех рендеров
// BoxInstance, см. BOX_ATTRS в box_instance.h.

ModelPose pickupPose(const items::ItemPickup& p, const glm::vec3& at, f32 modelHeight,
                     f32 timeSec) {
    // Поворот по месту: соседние предметы лежат вразнобой, а один и
    // тот же — всегда одинаково.
    const f32 yaw = at.x * 1.7f + at.z * 2.3f;
    ModelPose pose;
    if (p.onGround) {
        // Парит и покачивается, фаза — по месту: горсть рядом не
        // качается в такт, как на пружинках.
        const f32 bob = std::sin(timeSec * 2.4f + yaw) * PICKUP_BOB;
        pose.rot = orient::yawQuat(yaw + timeSec * 0.9f);
        pose.pos = at + glm::vec3(0.f, PICKUP_HOVER + bob, 0.f);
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

void pickupGlints(ecs::Registry& reg, f32 timeSec, const glm::vec3& eye,
                  std::vector<BoxInstance>& out, f32 alpha, f32 maxDist)
{
    auto& pool = reg.pool<items::ItemPickup>();
    for (usize i = 0; i < pool.size(); ++i) {
        const ecs::Entity e = pool.entityAt((u32)i);
        const auto* p  = pool.get(e);
        const auto* tf = reg.get<ecs::Transform>(e);
        if (!p || !tf || p->stack.empty()) continue;
        const glm::vec3 at = ecs::drawPosition(reg, e, *tf, alpha);
        const glm::vec3 d = at - eye;
        if (glm::dot(d, d) > maxDist * maxDist) continue;
        if (p->lifeRemaining < 5.f && std::sin(p->blinkTimer * 3.14159f) < 0.f) continue;

        // Цвет — редкости; у обычного — тёплый белый: серая искра
        // (цвет обычного в сумке) на свету не видна.
        u32 c = items::rarityColor(items::items().rarity(p->stack.itemId));
        if (items::items().rarity(p->stack.itemId) == items::ItemRarity::Common)
            c = 0xFFF0B8FFu;
        const f32 phase = at.x * 1.3f + at.z * 0.7f;
        for (u32 k = 0; k < 2; ++k) {
            const f32 a = timeSec * 1.6f + phase + (f32)k * 3.14159f;
            // Мерцание: каждая искра то вспыхивает, то почти гаснет.
            const f32 tw = 0.5f + 0.5f * std::sin(timeSec * 3.1f + phase * 2.f + (f32)k * 2.1f);
            BoxInstance inst{};
            inst.pos = at + glm::vec3(std::cos(a) * 0.24f,
                                      0.30f + 0.08f * std::sin(a * 1.3f),
                                      std::sin(a) * 0.24f);
            inst.size = glm::vec3(0.035f + 0.025f * tw);
            const u32 alpha = (u32)(90.f + 150.f * tw);
            inst.colorGpu = packInstanceColor((c & 0xFFFFFF00u) | alpha);
            inst.rot = orient::yawQuat(a);
            out.push_back(inst);
        }
    }
}

u32 pickupCopies(u16 count) {
    return count >= 16 ? 3u : (count >= 2 ? 2u : 1u);
}

std::vector<VoxelMesh> ItemRenderer::buildModels() {
    // Номер модели — номер предмета; у пустых номеров меш пустой, и
    // рисовать их нечем.
    std::vector<VoxelMesh> meshes(PAD_MODEL + 1);
    modelHeight_.assign(PAD_MODEL + 1, 0.f);
    meshes[PAD_MODEL] = meshVoxelModel(items::gustSealPadModel());
    for (u16 id = 1; id < items::ITEM_COUNT; ++id) {
        if (!items::items().get(id).name) continue;
        meshes[id] = meshVoxelModel(items::itemModel(id));
        modelHeight_[id] = meshes[id].boundsMax.y - meshes[id].boundsMin.y;
    }
    return meshes;
}

bool ItemRenderer::init(vk::Context& ctx, const platform::Assets* mgr, VkDescriptorSetLayout descLayout) {
    // Модели всех предметов — один раз, одним буфером.
    // Предмет прозрачного блока (лёд) просвечивает, как блок в мире.
    if (!models_.init(ctx, mgr, descLayout, false, true)) return false;
    if (!models_.setModels(ctx, buildModels())) return false;

    LOGI("ItemRenderer готов");
    return true;
}

void ItemRenderer::rebuild(ecs::Registry& reg, f32 timeSec, f32 alpha) {
    models_.begin();

    auto& pool = reg.pool<items::ItemPickup>();
    for (usize i = 0; i < pool.size(); ++i) {
        ecs::Entity e = pool.entityAt((u32)i);
        auto* p  = pool.get(e);
        auto* tf = reg.get<ecs::Transform>(e);
        if (!p || !tf) continue;
        const glm::vec3 at = ecs::drawPosition(reg, e, *tf, alpha);
        if (range_.culls(at)) continue;
        if (p->stack.empty()) continue;
        const u16 id = p->stack.itemId;
        if (id >= modelHeight_.size()) continue;

        // Перед тем как истлеть, предмет мигает — кадрами, в которые
        // его нет: модель не гаснет плавно, она есть или её нет.
        if (p->lifeRemaining < 5.f && std::sin(p->blinkTimer * 3.14159f) < 0.f) continue;

        const ModelPose pose = pickupPose(*p, at, modelHeight_[id], timeSec);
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

    // ---- Брошенные печати вихря ----
    //
    // Рисуются здесь же: это такая же лежащая в мире модель, и
    // заводить ради неё отдельный конвейер не за чем. Диск низкий и
    // широкий — по нему и видно, что это не предмет, который можно
    // подобрать.
    {
        auto& seals = reg.pool<items::GustSeal>();
        for (usize i = 0; i < seals.size(); ++i) {
            const ecs::Entity e = seals.entityAt((u32)i);
            auto* t  = seals.get(e);
            auto* tf = reg.get<ecs::Transform>(e);
            if (!t || !tf) continue;

            // Руна гаснет миганием — как и подбираемое: кадрами, в
            // которые печати нет.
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
