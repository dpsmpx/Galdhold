/**
 * @file item_renderer.h
 * @brief Рендер: меширование чанков, отсечение, инстансинг, камера.
 */
#pragma once
#include "../core/types.h"
#include "../vk/vk_buffer.h"
#include "instance_ring.h"
#include "../vk/vk_pipeline.h"
#include "../vk/vk_shader.h"
#include "../vk/vk_context.h"
#include "../ecs/registry.h"
#include "mob_renderer.h"
#include "voxel_model_renderer.h"
#include "creature_models.h"
#include "../items/item_def.h"
#include "../items/item_pickup.h"
#include <android/asset_manager.h>
#include <glm/glm.hpp>
#include <vector>

namespace render {

/// Как лежит выпавший предмет: где начало его модели и как она
/// повёрнута. На земле — плашмя, со своим поворотом по месту; в
/// полёте — кувыркается вокруг своей середины.
struct ModelPose {
    glm::vec3 pos{0.f};
    glm::vec4 rot{0.f, 0.f, 0.f, 1.f};
};
ModelPose pickupPose(const items::ItemPickup& p, const glm::vec3& at, f32 modelHeight);

/// Сколько моделей рисовать на стопку: одна, две или три — горка
/// видна издалека, число всё равно покажет сумка.
u32 pickupCopies(u16 count);

class ItemRenderer {
public:
    bool init(vk::Context& ctx, AAssetManager* mgr, VkDescriptorSetLayout descLayout);
    void destroy();

    void rebuild(ecs::Registry& reg);
    void upload(vk::Context& ctx);
    /// set передаётся явно и привязывается своим layout'ом. Раньше
    /// дескрипторы брались те, что оставил после себя рендер чанков:
    /// Vulkan гарантирует их сохранность только при совместимых
    /// layout'ах, а совместимость ломается от любого расхождения —
    /// например от push-константы, которой у чанков теперь есть.
    void render(vk::Context& ctx, VkDescriptorSet set);

    u32 instanceCount() const { return models_.instanceCount(); }
    u32 drawCount() const { return models_.drawCount(); }
    /// Что будет нарисовано этим кадром — до upload.
    const ModelInstances& frame() const { return models_.pending(); }

    /// Номер меша площадки батута: сразу за моделями предметов.
    static constexpr u32 PAD_MODEL = items::ITEM_COUNT;

    /// Модели — для пересборки конвейера под проход сцены (MSAA).
    /// Дальность рисования (config::EntityDistance), до rebuild.
    void setDrawRange(const DrawRange& r) { range_ = r; }
    VoxelModelRenderer& modelRenderer() { return models_; }
private:
    /// Выпавшие предметы: у каждого своя воксельная модель, номер
    /// модели — номер предмета. Площадка батута — тоже модель, того
    /// же вокселя: коробкой она была последней нарисованной коробкой
    /// среди предметов.
    DrawRange          range_{};
    VoxelModelRenderer models_;
    std::vector<f32>   modelHeight_;
};

} // namespace render
