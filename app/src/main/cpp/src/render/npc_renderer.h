/**
 * @file npc_renderer.h
 * @brief Рендер: жители и игрок воксельными моделями, предмет в руке, метки.
 */
#pragma once
#include "../core/types.h"
#include "../vk/vk_context.h"
#include "../ecs/registry.h"
#include "creature_models.h"
#include "voxel_model_renderer.h"
#include "../entity/part_models.h"
#include "../platform/assets.h"
#include <glm/glm.hpp>
#include <vector>

namespace render {

/// Двуногие — жители и игрок — воксельными моделями того же вокселя,
/// что у предметов и мобов.
///
/// В руке рисуется модель самого предмета: меч стражника — тот же
/// «Iron Sword», что лежит на земле, воксель в воксель. Метки над
/// старостой и торговцем — воксельные «!» и монета, а не плоские
/// цветные коробки.
class NpcRenderer {
public:
    bool init(vk::Context& ctx, const platform::Assets* mgr, VkDescriptorSetLayout descLayout);
    void destroy();

    /// Меши: все облики жителей, игрок, метки, оружие. Без видеокарты.
    void buildModels();

    /// timeSec — монотонное время кадра: на нём идёт дыхание в покое.
    /// Фаза шага берётся из ecs::Gait, она идёт путём.
    /// showPlayer — рисовать ли игрока. От первого лица его модель
    /// закрывала бы обзор собственной грудью.
    /// alpha — доля между тактами симуляции (ecs/interpolation.h).
    void rebuild(ecs::Registry& reg, f32 timeSec, bool showPlayer, f32 alpha = 1.f);
    void upload(vk::Context& ctx);
    /// set передаётся явно и привязывается своим layout'ом.
    void render(vk::Context& ctx, VkDescriptorSet set);

    u32 instanceCount() const { return models_.instanceCount(); }
    u32 drawCount() const { return models_.drawCount(); }

    /// Что будет нарисовано этим кадром — до upload.
    const ModelInstances& frame() const { return models_.pending(); }
    const CreatureModels& models() const { return set_; }
    /// Меш модели предмета в руке; NONE — у предмета её нет.
    u32 heldMesh(u16 itemId) const {
        return itemId < heldMesh_.size() ? heldMesh_[itemId] : CreatureModels::NONE;
    }
    u32 markerMesh(entity::Marker m) const { return markerMesh_[(u32)m]; }

    /// Модели — для пересборки конвейера под проход сцены (MSAA).
    /// Дальность рисования (config::EntityDistance), до rebuild.
    void setDrawRange(const DrawRange& r) { range_ = r; }
    /// Житель под прицелом игрока — обвести цветом `rgba`
    /// (VoxelModelRenderer::markOutline); e невалидна — никого.
    void setOutline(ecs::Entity e, u32 rgba) { outlined_ = e; outlineColor_ = rgba; }
    void renderOutline(vk::Context& ctx, VkDescriptorSet set) { models_.renderOutline(ctx, set); }
    VoxelModelRenderer& modelRenderer() { return models_; }
private:
    ecs::Entity outlined_{};
    u32         outlineColor_ = 0;
    /// Игрок — такой же двуногий; своего конвейера ему не нужно.
    void appendPlayer(ecs::Registry& reg, f32 timeSec, f32 alpha);
    /// Оружие в руке — у всякого, у кого оно есть.
    void appendHeld(ecs::Registry& reg, ecs::Entity e, const entity::Rig& rig,
                    const entity::Pose& pose, const glm::vec3& root, f32 yaw, f32 flash);

    DrawRange          range_{};
    VoxelModelRenderer models_;
    CreatureModels     set_;
    std::vector<u32>   heldMesh_;
    u32                markerMesh_[(u32)entity::Marker::Count]{};
    bool               built_ = false;
};

} // namespace render
