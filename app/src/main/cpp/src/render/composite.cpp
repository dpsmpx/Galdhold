/**
 * @file composite.cpp
 * @brief Рендер: сведение кадра сцены на экран — растяжение и FXAA.
 */
#include "composite.h"
#include "../core/log.h"
#include <algorithm>

namespace render {

CompositePush compositePush(VkExtent2D scene, VkExtent2D alloc, bool fxaa) {
    CompositePush p{};
    const f32 aw = (f32)std::max(1u, alloc.width), ah = (f32)std::max(1u, alloc.height);
    const f32 sw = (f32)std::min(scene.width, alloc.width);
    const f32 sh = (f32)std::min(scene.height, alloc.height);
    p.uv[0] = sw / aw;
    p.uv[1] = sh / ah;
    // Центр последнего занятого текселя: дальше билинейная выборка
    // смешала бы край сцены с тем, что лежит в картинке за ним.
    p.uv[2] = (sw - 0.5f) / aw;
    p.uv[3] = (sh - 0.5f) / ah;
    p.texel[0] = 1.f / aw;
    p.texel[1] = 1.f / ah;
    p.texel[2] = fxaa ? 1.f : 0.f;
    p.texel[3] = 0.f;
    return p;
}

bool CompositePass::init(VkDevice dev, vk::ShaderCache& shaders, VkRenderPass rp,
                         VkFormat depth)
{
    dev_ = dev;
    VkDescriptorSetLayoutBinding b{};
    b.binding         = 0;
    b.descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    b.descriptorCount = 1;
    b.stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo lci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    lci.bindingCount = 1;
    lci.pBindings    = &b;
    if (vkCreateDescriptorSetLayout(dev, &lci, nullptr, &layout_) != VK_SUCCESS) return false;

    VkDescriptorPoolSize ps{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 };
    VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pci.maxSets       = 1;
    pci.poolSizeCount = 1;
    pci.pPoolSizes    = &ps;
    if (vkCreateDescriptorPool(dev, &pci, nullptr, &pool_) != VK_SUCCESS) return false;
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool     = pool_;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts        = &layout_;
    if (vkAllocateDescriptorSets(dev, &ai, &set_) != VK_SUCCESS) return false;

    vk::PipelineDesc d{};
    d.renderPass        = rp;
    d.descLayout        = layout_;
    d.vertName          = "shaders/composite.vert.spv";
    d.fragName          = "shaders/composite.frag.spv";
    d.depthFormat       = depth;
    d.cullMode          = VK_CULL_MODE_NONE;
    d.depthTest         = false;
    d.depthWrite        = false;
    d.blend             = false;
    d.pushConstantSize  = sizeof(CompositePush);
    d.pushConstantStage = VK_SHADER_STAGE_FRAGMENT_BIT;
    if (!pipe_.create(dev, shaders, d)) return false;
    return true;
}

void CompositePass::bindScene(VkImageView view, VkSampler sampler) {
    if (!set_ || !view || !sampler) return;
    VkDescriptorImageInfo ii{};
    ii.sampler     = sampler;
    ii.imageView   = view;
    ii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet          = set_;
    w.dstBinding      = 0;
    w.descriptorCount = 1;
    w.descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo      = &ii;
    vkUpdateDescriptorSets(dev_, 1, &w, 0, nullptr);
}

void CompositePass::draw(VkCommandBuffer cmd, VkExtent2D screen, VkExtent2D scene,
                         VkExtent2D alloc, bool fxaa)
{
    if (!valid()) return;
    VkViewport vp{};
    vp.width    = (f32)screen.width;
    vp.height   = (f32)screen.height;
    vp.maxDepth = 1.f;
    vkCmdSetViewport(cmd, 0, 1, &vp);
    VkRect2D sc{};
    sc.extent = screen;
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_.handle());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_.layout(),
                            0, 1, &set_, 0, nullptr);
    const CompositePush p = compositePush(scene, alloc, fxaa);
    vkCmdPushConstants(cmd, pipe_.layout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(p), &p);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}

void CompositePass::destroy() {
    pipe_.destroy();
    if (dev_) {
        if (pool_) vkDestroyDescriptorPool(dev_, pool_, nullptr);
        if (layout_) vkDestroyDescriptorSetLayout(dev_, layout_, nullptr);
    }
    pool_ = VK_NULL_HANDLE;
    layout_ = VK_NULL_HANDLE;
    set_ = VK_NULL_HANDLE;
}

} // namespace render
