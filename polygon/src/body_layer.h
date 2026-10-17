/**
 * @file body_layer.h
 * @brief Полигон: тела участников в кадре движка — слой сцены.
 *
 * Ландшафт, небо, воду и тени рисует render::RenderSystem; что ещё
 * стоит в мире, отдаёт слой потребителя (render/scene_layer.h). У
 * полигона это два тела: части скелета движка — воксельные модели
 * движка (entity/part_models.h), поза — походка движка
 * (entity/locomotion.h). Ни мобов, ни жителей, ни предметов.
 */
#pragma once
#include "sim.h"
#include "render/creature_models.h"
#include "render/scene_layer.h"
#include "render/voxel_model_renderer.h"

namespace polygon {

class BodyLayer final : public render::SceneLayer {
public:
    void attach(const Sim* sim) { sim_ = sim; }

    bool init(vk::Context& ctx, const platform::Assets* assets,
              VkDescriptorSetLayout layout) override;
    void destroy() override;
    void prepare(vk::Context& ctx, const render::SceneLayerFrame& frame) override;
    u32  renderOpaque(vk::Context& ctx, VkDescriptorSet ds, const math::Frustum& frustum) override;
    u32  renderBlended(vk::Context&, VkDescriptorSet) override { return 0; }
    u32  renderTransparent(vk::Context&, VkDescriptorSet) override { return 0; }
    u32  renderShadow(VkCommandBuffer cmd, VkPipeline pipe, VkPipelineLayout layout,
                      VkDescriptorSet ds, u32 cascade) override;
    void scenePipelines(std::vector<vk::GraphicsPipeline*>& out) override;

    /// Сколько частей тел ушло в кадр — для проверок.
    u32 instances() const { return renderer_.instanceCount(); }

private:
    const Sim*                 sim_ = nullptr;
    render::VoxelModelRenderer renderer_;
    render::CreatureModels     models_;
    /// Копии скелетов: CreatureModels помнит меши по адресу скелета, а
    /// тела симуляции пересоздаются с каждым новым миром.
    entity::Rig                rigs_[Sim::PARTICIPANTS];
    u32                        rigCount_ = 0;
    bool                       ready_ = false;
};

} // namespace polygon
