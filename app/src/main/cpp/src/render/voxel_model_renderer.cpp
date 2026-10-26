/**
 * @file voxel_model_renderer.cpp
 * @brief Рендер: воксельные модели из мелких вокселей, по экземпляру на вещь.
 */
#include "voxel_model_renderer.h"
#include "lights.h"
#include "../core/log.h"
#include <algorithm>
#include <utility>
#include <vector>

namespace render {

namespace {

/// Статичный буфер на видеокарте, заполненный через промежуточный.
bool uploadStatic(vk::Context& ctx, vk::Buffer& dst, vk::BufferUsage usage,
                  const void* data, u64 bytes)
{
    VkDevice dev = ctx.device();
    if (!dst.create(dev, ctx.physicalDevice(), bytes, usage, false)) return false;
    vk::Buffer staging;
    if (!staging.create(dev, ctx.physicalDevice(), bytes, vk::BufferUsage::Staging, true)) {
        dst.destroy();
        return false;
    }
    staging.write(data, bytes);
    ctx.submitOneShot([&](VkCommandBuffer cmd) {
        VkBufferCopy c{ 0, 0, bytes };
        vkCmdCopyBuffer(cmd, staging.handle(), dst.handle(), 1, &c);
    });
    staging.destroy();
    return true;
}

} // namespace

bool VoxelModelRenderer::init(vk::Context& ctx, const platform::Assets* mgr,
                              VkDescriptorSetLayout descLayout, bool outline, bool blended)
{
    dev_ = ctx.device();
    instances_.init(dev_, ctx.physicalDevice());
    shaders_.init(dev_, mgr);

    if (!pipeline_.create(dev_, shaders_,
                          voxModelPipelineDesc(ctx.renderPass(), descLayout, ctx.depthFormat())))
        return false;
    // Обводка — необязательна: не собралась — модели рисуются без неё.
    if (outline && !outlinePipeline_.create(dev_, shaders_,
                                 voxOutlinePipelineDesc(ctx.renderPass(), descLayout,
                                                        ctx.depthFormat())))
        LOGW("VoxelModelRenderer: конвейер обводки не собран");
    // Прозрачные — тоже: не собрались — модели рисуются непрозрачными.
    if (blended &&
        (!blendBack_.create(dev_, shaders_, voxModelBlendPipelineDesc(ctx.renderPass(), descLayout,
                                                                      ctx.depthFormat(), true)) ||
         !blendFront_.create(dev_, shaders_, voxModelBlendPipelineDesc(ctx.renderPass(), descLayout,
                                                                       ctx.depthFormat(), false))))
    {
        blendBack_.destroy();
        blendFront_.destroy();
        LOGW("VoxelModelRenderer: конвейеры прозрачных моделей не собраны");
    }

    pending_.reserve(256);
    sorted_.reserve(256);
    LOGI("VoxelModelRenderer готов");
    return true;
}

bool MeshTable::set(vk::Context& ctx, const std::vector<VoxelMesh>& meshes) {
    std::vector<VoxelModelVertex> verts;
    std::vector<u32> idx;
    gather(meshes, verts, idx);
    if (verts.empty()) return true;
    if (!uploadStatic(ctx, vbo_, vk::BufferUsage::Vertex, verts.data(),
                      (u64)verts.size() * sizeof(VoxelModelVertex)) ||
        !uploadStatic(ctx, ibo_, vk::BufferUsage::Index, idx.data(),
                      (u64)idx.size() * sizeof(u32)))
    {
        LOGE("MeshTable: меши моделей не загружены");
        ranges_.clear();
        return false;
    }
    LOGI("MeshTable: мешей %zu, вершин %zu, треугольников %zu",
         meshes.size(), verts.size(), idx.size() / 3);
    return true;
}

void VoxelModelRenderer::add(u32 model, const glm::vec3& pos, const glm::vec4& rot,
                             f32 scale, u32 tintRgba)
{
    VoxelModelInstance inst{};
    inst.pos = pos;
    inst.scale = scale;
    inst.rot = rot;
    inst.tintGpu = packInstanceColor(tintRgba);
    inst.flash = 0.f;
    pending_.push_back({ model, inst });
}

void VoxelModelRenderer::markOutline(usize from, u32 rgba) {
    const u32 tint = packInstanceColor(rgba);
    for (usize i = from; i < pending_.size(); ++i) {
        auto copy = pending_[i];
        copy.second.tintGpu = tint;
        copy.second.flash = 0.f;
        outlinePending_.push_back(copy);
    }
}

void VoxelModelRenderer::batch(std::vector<std::pair<u32, VoxelModelInstance>>& pending,
                               std::vector<VoxelModelInstance>& sorted,
                               std::vector<Draw>& draws)
{
    std::stable_sort(pending.begin(), pending.end(),
                     [](const auto& a, const auto& b) { return a.first < b.first; });
    sorted.clear();
    draws.clear();
    for (const auto& [model, inst] : pending) {
        if (draws.empty() || draws.back().model != model)
            draws.push_back({ model, (u32)sorted.size(), 0 });
        ++draws.back().count;
        sorted.push_back(inst);
    }
}

void VoxelModelRenderer::upload(vk::Context& ctx) {
    (void)ctx;
    // Модели без меша (номер вне таблицы) рисовать нечем.
    pending_.erase(std::remove_if(pending_.begin(), pending_.end(),
                                  [&](const auto& p) { return meshes_.empty(p.first); }),
                   pending_.end());
    // Свет — от тех источников, что видят модель: сквозь стены он не
    // светит (ROADMAP 3.5.10). Маска — по клетке над началом модели:
    // части одного существа почти всегда в одной-двух клетках.
    if (lighting_) {
        seen_.clear();
        for (auto& [model, inst] : pending_) {
            const glm::ivec3 cell = glm::ivec3(glm::floor(inst.pos + glm::vec3(0.f, 0.1f, 0.f)));
            auto it = std::find_if(seen_.begin(), seen_.end(),
                                   [&](const auto& s) { return s.first == cell; });
            if (it == seen_.end()) {
                seen_.push_back({ cell, lighting_->seen(glm::vec3(cell) + glm::vec3(0.5f)) });
                it = seen_.end() - 1;
            }
            inst.lights = it->second;
        }
    }
    batch(pending_, sorted_, draws_);
    instanceCount_ = (u32)sorted_.size();
    // Прозрачные модели — в свои вызовы, после неба (renderBlended).
    // Без их конвейеров они остаются среди непрозрачных. partition, а
    // не stable_partition: порядок вызовов не важен (вызов — модель), а
    // устойчивому нужен временный буфер на каждый кадр.
    blendDraws_.clear();
    blendInstanceCount_ = 0;
    if (blendBack_.valid() && blendFront_.valid()) {
        const auto split = std::partition(draws_.begin(), draws_.end(),
            [&](const Draw& d) { return !meshes_.translucent(d.model); });
        blendDraws_.assign(split, draws_.end());
        draws_.erase(split, draws_.end());
        for (const Draw& d : blendDraws_) blendInstanceCount_ += d.count;
    }
    outlinePending_.erase(std::remove_if(outlinePending_.begin(), outlinePending_.end(),
                                         [&](const auto& p) { return meshes_.empty(p.first); }),
                          outlinePending_.end());
    batch(outlinePending_, outlineSorted_, outlineDraws_);
    outlineCount_ = (u32)outlineSorted_.size();
    // Обводка — в том же буфере, за обычными экземплярами.
    for (Draw& d : outlineDraws_) d.firstInstance += instanceCount_;
    sorted_.insert(sorted_.end(), outlineSorted_.begin(), outlineSorted_.end());
    // Только тень — за обводкой.
    shadowPending_.erase(std::remove_if(shadowPending_.begin(), shadowPending_.end(),
                                        [&](const auto& p) { return meshes_.empty(p.first); }),
                         shadowPending_.end());
    batch(shadowPending_, shadowSorted_, shadowDraws_);
    shadowOnlyCount_ = (u32)shadowSorted_.size();
    for (Draw& d : shadowDraws_) d.firstInstance += instanceCount_ + outlineCount_;
    sorted_.insert(sorted_.end(), shadowSorted_.begin(), shadowSorted_.end());
    const u32 total = instanceCount_ + outlineCount_ + shadowOnlyCount_;
    if (total == 0) return;
    if (!instances_.write(sorted_.data(), (u64)total * sizeof(VoxelModelInstance))) {
        instanceCount_ = 0;
        outlineCount_ = 0;
        shadowOnlyCount_ = 0;
        draws_.clear();
        blendDraws_.clear();
        blendInstanceCount_ = 0;
        outlineDraws_.clear();
        shadowDraws_.clear();
    }
}

void VoxelModelRenderer::render(vk::Context& ctx, VkDescriptorSet set) {
    if (instanceCount_ == 0 || !instances_.handle() || !pipeline_.valid() || !meshes_.valid())
        return;
    VkCommandBuffer cmd = ctx.currentCmd();
    ctx.setFullViewport(cmd);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.handle());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            pipeline_.layout(), 0, 1, &set, 0, nullptr);
    meshes_.bind(cmd, instances_.handle());
    for (const Draw& d : draws_) meshes_.draw(cmd, d.model, d.count, d.firstInstance);
}

void VoxelModelRenderer::renderBlended(vk::Context& ctx, VkDescriptorSet set) {
    if (blendDraws_.empty() || !instances_.handle() || !blendBack_.valid() ||
        !blendFront_.valid() || !meshes_.valid())
        return;
    VkCommandBuffer cmd = ctx.currentCmd();
    ctx.setFullViewport(cmd);
    // Сперва тыльные грани, потом ближние поверх них.
    for (vk::GraphicsPipeline* p : { &blendBack_, &blendFront_ }) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p->handle());
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                p->layout(), 0, 1, &set, 0, nullptr);
        meshes_.bind(cmd, instances_.handle());
        for (const Draw& d : blendDraws_) meshes_.draw(cmd, d.model, d.count, d.firstInstance);
    }
}

void VoxelModelRenderer::renderOutline(vk::Context& ctx, VkDescriptorSet set) {
    if (outlineCount_ == 0 || !instances_.handle() || !outlinePipeline_.valid() ||
        !meshes_.valid())
        return;
    VkCommandBuffer cmd = ctx.currentCmd();
    ctx.setFullViewport(cmd);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, outlinePipeline_.handle());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            outlinePipeline_.layout(), 0, 1, &set, 0, nullptr);
    meshes_.bind(cmd, instances_.handle());
    for (const Draw& d : outlineDraws_) meshes_.draw(cmd, d.model, d.count, d.firstInstance);
}

void VoxelModelRenderer::renderShadow(VkCommandBuffer cmd, VkPipeline pipe,
                                      VkPipelineLayout layout, VkDescriptorSet set,
                                      u32 cascade) const
{
    if (instanceCount_ + shadowOnlyCount_ == 0 || !instances_.handle() || !pipe || !meshes_.valid())
        return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set,
                            0, nullptr);
    const glm::vec4 push((f32)cascade, 0.f, 0.f, 0.f);
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
    meshes_.bind(cmd, instances_.handle());
    for (const Draw& d : draws_) meshes_.draw(cmd, d.model, d.count, d.firstInstance);
    for (const Draw& d : shadowDraws_) meshes_.draw(cmd, d.model, d.count, d.firstInstance);
}

void VoxelModelRenderer::destroy() {
    meshes_.destroy();
    instances_.destroy();
    outlinePipeline_.destroy();
    blendBack_.destroy();
    blendFront_.destroy();
    pipeline_.destroy();
    shaders_.destroyAll();
    dev_ = VK_NULL_HANDLE;
}

} // namespace render
