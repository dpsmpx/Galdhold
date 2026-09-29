/**
 * @file flora_renderer.h
 * @brief Рендер: растения и мелкие природные вещи — экземплярами общих моделей.
 *
 * Сборка кадра — render/flora_batch.h; здесь конвейер, меши в
 * видеопамяти и вызовы отрисовки.
 */
#pragma once
#include "../core/types.h"
#include "../vk/vk_context.h"
#include "../vk/vk_pipeline.h"
#include "../vk/vk_shader.h"
#include "flora_batch.h"
#include "flora_pipeline.h"
#include "instance_ring.h"
#include "voxel_model_renderer.h"
#include "../platform/assets.h"
#include <glm/glm.hpp>
#include <cstddef>
#include <vector>

namespace render {

class ChunkRenderer;

class FloraRenderer {
public:
    bool init(vk::Context& ctx, const platform::Assets* mgr, VkDescriptorSetLayout descLayout);
    void destroy();

    /// Собрать экземпляры видимых чанков и нарисовать. Зовётся сразу
    /// после непрозрачного ландшафта: список видимого готовит он.
    void render(vk::Context& ctx, VkDescriptorSet set, const ChunkRenderer& chunks,
                const glm::vec3& cameraPos);

    /// Качество растительности и детализация (config/graphics.h).
    /// Растительность Off и тени Off сборку не отменяют целиком: деревья
    /// рисуются всегда (у них есть ствол в сетке мира).
    void setQuality(const FloraQuality& q) { quality_ = q; }

    /// Карта теней: деревья и подлесок ближе range блоков к камере —
    /// одна сборка на кадр, а рисуется она в каждый каскад.
    /// Собрать — до прохода теней (пишет буфер экземпляров).
    void prepareShadow(const ChunkRenderer& chunks, const glm::vec3& cameraPos, f32 range);
    /// Нарисовать собранное в каскад cascade (проход карты уже открыт).
    void renderShadow(VkCommandBuffer cmd, VkPipeline pipe, VkPipelineLayout layout,
                      VkDescriptorSet set, u32 cascade);
    u32 shadowInstanceCount() const { return (u32)shadowBatch_.instances().size(); }
    u32 shadowDrawCount() const { return (u32)shadowBatch_.draws().size(); }

    u32 instanceCount() const { return (u32)batch_.instances().size(); }
    u32 drawCount() const { return (u32)batch_.draws().size(); }
    u32 quadCount() const { return batch_.quads(); }

    /// Конвейер — для пересборки под проход сцены (MSAA).
    vk::GraphicsPipeline& pipeline() { return pipeline_; }
private:
    VkDevice             dev_ = VK_NULL_HANDLE;
    vk::ShaderCache      shaders_;
    vk::GraphicsPipeline pipeline_;
    MeshTable            meshes_;
    std::vector<u32>     meshQuads_;
    InstanceRing         instances_;
    FloraBatch           batch_;
    FloraQuality         quality_{};
    InstanceRing         shadowInstances_;
    FloraBatch           shadowBatch_;
    bool                 shadowReady_ = false;
};

} // namespace render
