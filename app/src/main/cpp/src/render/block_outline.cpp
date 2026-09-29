/**
 * @file block_outline.cpp
 * @brief Рендер: рамка вокруг блока под прицелом.
 *
 * Рамки как рамки здесь не было. Буфер держал 24 вершины — концы
 * двенадцати рёбер, пары для отрезков, — а конвейер у движка один на
 * всех и собирается треугольниками. Каждые три конца рёбер становились
 * треугольником: пять из восьми выходили вырожденными и пропадали, три
 * ложились чёрными клиньями поперёк граней блока. Это и был «старый
 * артефакт»: вместо рамки — три тёмных треугольника, меняющих форму с
 * каждым поворотом камеры.
 *
 * Теперь ребро — брусок из треугольников, а не отрезок: на телефоне
 * ширина линии больше пикселя не обязательна, и рамка из отрезков
 * была бы толщиной в пиксель на экране в 400 точек на дюйм.
 */
#include "block_outline.h"
#include "../core/log.h"
#include <vector>

namespace render {

bool BlockOutline::init(vk::Context& ctx, const platform::Assets* mgr, VkDescriptorSetLayout descLayout) {
    dev_ = ctx.device();
    shaders_.init(dev_, mgr);

    std::vector<OutlineVertex> verts;
    buildOutlineMesh(verts);
    vertexCount_ = (u32)verts.size();
    const u64 bytes = (u64)verts.size() * sizeof(OutlineVertex);
    if (!vbo_.create(dev_, ctx.physicalDevice(), bytes, vk::BufferUsage::Vertex, false)) return false;

    auto* s = new vk::Buffer();
    s->create(dev_, ctx.physicalDevice(), bytes, vk::BufferUsage::Staging, true);
    s->write(verts.data(), bytes);
    ctx.submitOneShot([&](VkCommandBuffer cmd){
        VkBufferCopy c{0, 0, bytes};
        vkCmdCopyBuffer(cmd, s->handle(), vbo_.handle(), 1, &c);
    });
    s->destroy(); delete s;

    const vk::PipelineDesc d = outlinePipelineDesc(ctx.renderPass(), descLayout,
                                                   ctx.depthFormat());
    if (!pipeline_.create(dev_, shaders_, d)) return false;

    LOGI("BlockOutline готов: %u вершин", vertexCount_);
    return true;
}

void BlockOutline::render(vk::Context& ctx, VkDescriptorSet uboSet,
                          const OutlineTarget& t)
{
    if (!t.visible || !pipeline_.valid() || vertexCount_ == 0) return;
    VkCommandBuffer cmd = ctx.currentCmd();

    const BlockOutlinePush pc = outlinePush(t);

    ctx.setFullViewport(cmd);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.handle());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            pipeline_.layout(), 0, 1, &uboSet, 0, nullptr);
    vkCmdPushConstants(cmd, pipeline_.layout(),
                       VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc), &pc);

    VkDeviceSize offs[] = { 0 };
    const VkBuffer vb = vbo_.handle();
    vkCmdBindVertexBuffers(cmd, 0, 1, &vb, offs);
    // Затемнение без набитого не рисуем: пустой куб поверх блока
    // стоил бы заполнения его граней впустую каждый кадр.
    const u32 first = t.shade.a > 0.f ? 0u : 36u;
    vkCmdDraw(cmd, vertexCount_ - first, 1, first, 0);
}

void BlockOutline::destroy() {
    vbo_.destroy();
    pipeline_.destroy();
    shaders_.destroyAll();
}

} // namespace render
