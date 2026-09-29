/**
 * @file block_outline.h
 * @brief Рендер: рамка вокруг блока под прицелом.
 */
#pragma once
#include "../core/types.h"
#include "../vk/vk_context.h"
#include "../vk/vk_buffer.h"
#include "../vk/vk_shader.h"
#include "../vk/vk_pipeline.h"
#include "outline_mesh.h"
#include "../platform/assets.h"
#include <glm/glm.hpp>

namespace render {

class BlockOutline {
public:
    bool init(vk::Context& ctx, const platform::Assets* mgr, VkDescriptorSetLayout descLayout);
    void destroy();

    void render(vk::Context& ctx, VkDescriptorSet uboSet, const OutlineTarget& t);

    /// Конвейер — для пересборки под проход сцены (MSAA).
    vk::GraphicsPipeline& pipeline() { return pipeline_; }
private:
    VkDevice             dev_ = VK_NULL_HANDLE;
    vk::ShaderCache      shaders_;
    vk::GraphicsPipeline pipeline_;
    vk::Buffer           vbo_;
    u32                  vertexCount_ = 0;
};

} // namespace render
