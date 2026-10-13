/**
 * @file mob_renderer.h
 * @brief Рендер: мобы воксельными моделями.
 */
#pragma once
#include "../core/types.h"
#include "../core/math.h"
#include "../vk/vk_buffer.h"
#include "box_instance.h"
#include "instance_ring.h"
#include "../vk/vk_pipeline.h"
#include "../vk/vk_shader.h"
#include "../vk/vk_context.h"
#include "../ecs/registry.h"
#include "creature_models.h"
#include "voxel_model.h"
#include "voxel_model_renderer.h"
#include "../platform/assets.h"
#include <glm/glm.hpp>
#include <cmath>
#include <cstddef>
#include <vector>

namespace render {

/// Мобы — воксельными моделями того же вокселя, что у предметов.
///
/// Раньше каждая часть скелета была цветной коробкой произвольного
/// размера, и овца рядом с мечом на земле выглядела вставленной из
/// другой игры. Теперь часть — модель из вокселей (entity::partModel),
/// меши всех видов лежат в одном буфере, и каждая модель рисуется
/// одним вызовом на все свои экземпляры.
class MobRenderer {
public:
    bool init(vk::Context& ctx, const platform::Assets* mgr, VkDescriptorSetLayout descLayout);
    void destroy();

    /// Меши всех видов. Без видеокарты: их же спрашивают проверки.
    void buildModels();

    /// Экземпляры кадра из ECS. timeSec — монотонное время кадра: на
    /// нём идёт дыхание в покое. Фаза шага берётся из ecs::Gait, она
    /// идёт путём. alpha — доля между тактами симуляции
    /// (ecs/interpolation.h); 1 — положения последнего такта.
    void rebuild(ecs::Registry& reg, f32 timeSec, f32 alpha = 1.f);

    /// Загружает инстансы в GPU. Вызывается 1 раз за кадр.
    void upload(vk::Context& ctx);

    /// set передаётся явно и привязывается своим layout'ом.
    void render(vk::Context& ctx, VkDescriptorSet set, const math::Frustum& frustum);

    u32 instanceCount() const { return models_.instanceCount(); }
    u32 drawCount() const { return models_.drawCount(); }

    /// Что будет нарисовано этим кадром — до upload.
    const ModelInstances& frame() const { return models_.pending(); }
    const CreatureModels& models() const { return set_; }

    /// Модели — для пересборки конвейера под проход сцены (MSAA).
    /// Дальность рисования (config::EntityDistance), до rebuild.
    void setDrawRange(const DrawRange& r) { range_ = r; }
    /// Существо под прицелом игрока — обвести цветом `rgba`
    /// (VoxelModelRenderer::markOutline); e невалидна — никого.
    void setOutline(ecs::Entity e, u32 rgba) { outlined_ = e; outlineColor_ = rgba; }
    void renderOutline(vk::Context& ctx, VkDescriptorSet set) { models_.renderOutline(ctx, set); }
    VoxelModelRenderer& modelRenderer() { return models_; }

    /// Меш того, что вид держит в руке (MobDef::weaponId), или NONE.
    u32 weaponMesh(u16 mobId) const {
        return mobId < weaponMesh_.size() ? weaponMesh_[mobId] : CreatureModels::NONE;
    }
    /// Во сколько раз оружие в руке вида крупнее обычного: по росту,
    /// рядом с человеком — один.
    static f32 heldScale(f32 bodyHeight);
private:
    ecs::Entity outlined_{};
    u32         outlineColor_ = 0;
    DrawRange          range_{};
    VoxelModelRenderer models_;
    CreatureModels     set_;
    std::vector<u32>   weaponMesh_;
    bool               built_ = false;
};

} // namespace render
