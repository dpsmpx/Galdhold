/**
 * @file shadow_map.cpp
 * @brief Рендер: карта теней солнца — картинка глубины по слою на каскад.
 */
#include "shadow_map.h"
#include "flora_pipeline.h"
#include "voxel_model_renderer.h"
#include "voxel_pipeline.h"
#include "../vk/vk_scene_target.h"
#include "../core/log.h"
#include <algorithm>
#include <cstdint>

namespace render {

VkFormat shadowDepthFormat(VkPhysicalDevice phys, bool* linearFilter) {
    const VkFormat candidates[] = { VK_FORMAT_D16_UNORM, VK_FORMAT_D32_SFLOAT };
    for (VkFormat f : candidates) {
        VkFormatProperties p{};
        vkGetPhysicalDeviceFormatProperties(phys, f, &p);
        const VkFormatFeatureFlags need = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT |
                                          VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        if ((p.optimalTilingFeatures & need) != need) continue;
        if (linearFilter)
            *linearFilter = (p.optimalTilingFeatures &
                             VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0;
        return f;
    }
    return VK_FORMAT_UNDEFINED;
}

bool ShadowMap::create(VkDevice dev, VkPhysicalDevice phys, u32 size, u32 layers) {
    destroy();
    dev_ = dev;
    size_ = std::max(1u, size);
    layers_ = std::max(1u, layers);
    bool linear = false;
    format_ = shadowDepthFormat(phys, &linear);
    if (format_ == VK_FORMAT_UNDEFINED) {
        LOGE("ShadowMap: нет формата глубины, который можно читать");
        return false;
    }

    VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ici.imageType     = VK_IMAGE_TYPE_2D;
    ici.format        = format_;
    ici.extent        = { size_, size_, 1 };
    ici.mipLevels     = 1;
    ici.arrayLayers   = layers_;
    ici.samples       = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling        = VK_IMAGE_TILING_OPTIMAL;
    ici.usage         = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                        VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    ici.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(dev, &ici, nullptr, &image_) != VK_SUCCESS) return false;
    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(dev, image_, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize  = req.size;
    ai.memoryTypeIndex = vk::imageMemoryType(phys, req.memoryTypeBits,
                                             VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX ||
        vkAllocateMemory(dev, &ai, nullptr, &mem_) != VK_SUCCESS) { destroy(); return false; }
    vkBindImageMemory(dev, image_, mem_, 0);

    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image    = image_;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    vi.format   = format_;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = layers_;
    if (vkCreateImageView(dev, &vi, nullptr, &arrayView_) != VK_SUCCESS) { destroy(); return false; }

    // Проход глубины: очистка, запись, в конце — в чтение шейдером.
    VkAttachmentDescription a{};
    a.format         = format_;
    a.samples        = VK_SAMPLE_COUNT_1_BIT;
    a.loadOp         = VK_ATTACHMENT_LOAD_OP_CLEAR;
    a.storeOp        = VK_ATTACHMENT_STORE_OP_STORE;
    a.stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    a.initialLayout  = VK_IMAGE_LAYOUT_UNDEFINED;
    a.finalLayout    = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint       = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.pDepthStencilAttachment = &ref;
    // Вход: прошлый кадр мог ещё читать этот слой при освещении.
    // Выход: освещение читает его фрагментным шейдером.
    VkSubpassDependency dep[2] = {};
    dep[0].srcSubpass    = VK_SUBPASS_EXTERNAL;
    dep[0].dstSubpass    = 0;
    dep[0].srcStageMask  = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dep[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    dep[0].dstStageMask  = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                           VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dep[0].dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                           VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dep[1].srcSubpass    = 0;
    dep[1].dstSubpass    = VK_SUBPASS_EXTERNAL;
    dep[1].srcStageMask  = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                           VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dep[1].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dep[1].dstStageMask  = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dep[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    VkRenderPassCreateInfo rci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rci.attachmentCount = 1;
    rci.pAttachments    = &a;
    rci.subpassCount    = 1;
    rci.pSubpasses      = &sub;
    rci.dependencyCount = 2;
    rci.pDependencies   = dep;
    if (vkCreateRenderPass(dev, &rci, nullptr, &rp_) != VK_SUCCESS) { destroy(); return false; }

    layerViews_.assign(layers_, VK_NULL_HANDLE);
    fbs_.assign(layers_, VK_NULL_HANDLE);
    for (u32 i = 0; i < layers_; ++i) {
        VkImageViewCreateInfo lv = vi;
        lv.viewType = VK_IMAGE_VIEW_TYPE_2D;
        lv.subresourceRange.baseArrayLayer = i;
        lv.subresourceRange.layerCount = 1;
        if (vkCreateImageView(dev, &lv, nullptr, &layerViews_[i]) != VK_SUCCESS) { destroy(); return false; }
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass      = rp_;
        fi.attachmentCount = 1;
        fi.pAttachments    = &layerViews_[i];
        fi.width = fi.height = size_;
        fi.layers          = 1;
        if (vkCreateFramebuffer(dev, &fi, nullptr, &fbs_[i]) != VK_SUCCESS) { destroy(); return false; }
    }

    // Сравнивающая выборка: железо само сравнивает глубину и, при
    // линейной фильтрации, усредняет четыре соседа — мягкий край тени
    // за одну выборку.
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter     = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    si.minFilter     = si.magFilter;
    si.mipmapMode    = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU  = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    si.addressModeV  = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    si.addressModeW  = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.borderColor   = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;   // за краем — свет
    si.compareEnable = VK_TRUE;
    si.compareOp     = VK_COMPARE_OP_LESS_OR_EQUAL;
    si.maxLod        = 0.f;
    if (vkCreateSampler(dev, &si, nullptr, &sampler_) != VK_SUCCESS) { destroy(); return false; }
    if (size_ > 1)
        LOGI("ShadowMap: %ux%u, каскадов %u, формат %d%s", size_, size_, layers_,
             (int)format_, linear ? ", фильтрация" : "");
    return true;
}

void ShadowMap::recordInit(VkCommandBuffer cmd) const {
    if (!image_) return;
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image_;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    b.subresourceRange.levelCount = 1;
    b.subresourceRange.layerCount = layers_;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &b);
    const VkClearDepthStencilValue one{ 1.f, 0 };
    vkCmdClearDepthStencilImage(cmd, image_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &one, 1,
                                &b.subresourceRange);
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &b);
}

void ShadowMap::begin(VkCommandBuffer cmd, u32 layer) const {
    VkClearValue clear{};
    clear.depthStencil = { 1.f, 0 };
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    bi.renderPass        = rp_;
    bi.framebuffer       = fbs_[std::min(layer, layers_ - 1)];
    bi.renderArea.extent = { size_, size_ };
    bi.clearValueCount   = 1;
    bi.pClearValues      = &clear;
    vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vp{};
    vp.width = vp.height = (f32)size_;
    vp.maxDepth = 1.f;
    vkCmdSetViewport(cmd, 0, 1, &vp);
    VkRect2D sc{};
    sc.extent = { size_, size_ };
    vkCmdSetScissor(cmd, 0, 1, &sc);
}

void ShadowMap::end(VkCommandBuffer cmd) const { vkCmdEndRenderPass(cmd); }

void ShadowMap::destroy() {
    if (!dev_) return;
    if (sampler_) vkDestroySampler(dev_, sampler_, nullptr);
    for (VkFramebuffer f : fbs_) if (f) vkDestroyFramebuffer(dev_, f, nullptr);
    for (VkImageView v : layerViews_) if (v) vkDestroyImageView(dev_, v, nullptr);
    if (rp_) vkDestroyRenderPass(dev_, rp_, nullptr);
    if (arrayView_) vkDestroyImageView(dev_, arrayView_, nullptr);
    if (image_) vkDestroyImage(dev_, image_, nullptr);
    if (mem_) vkFreeMemory(dev_, mem_, nullptr);
    fbs_.clear();
    layerViews_.clear();
    sampler_ = VK_NULL_HANDLE;
    rp_ = VK_NULL_HANDLE;
    arrayView_ = VK_NULL_HANDLE;
    image_ = VK_NULL_HANDLE;
    mem_ = VK_NULL_HANDLE;
    size_ = layers_ = 0;
}

vk::PipelineDesc shadowTerrainDesc(VkRenderPass rp, VkDescriptorSetLayout layout, VkFormat depth) {
    vk::PipelineDesc d = voxelPipelineDesc(rp, layout, depth);
    keepVoxelGeometryOnly(d);   // тени свет светильников ни к чему
    d.vertName  = "shaders/shadow.vert.spv";
    d.fragName  = nullptr;
    d.depthOnly = true;
    // Глубина карты теней — прямая (очистка в 1): ортография, и
    // точность у неё по всей глубине одна (vk::PipelineDesc::depthCompare).
    d.depthCompare = VK_COMPARE_OP_LESS_OR_EQUAL;
    d.cullMode  = VK_CULL_MODE_FRONT_BIT;
    return d;
}

vk::PipelineDesc shadowFloraDesc(VkRenderPass rp, VkDescriptorSetLayout layout, VkFormat depth) {
    vk::PipelineDesc d = floraPipelineDesc(rp, layout, depth);
    d.vertName  = "shaders/flora_shadow.vert.spv";
    d.fragName  = nullptr;
    // Свет растения (последний вход) тени ни к чему: привязка та же,
    // входом меньше — иначе слой проверки предупреждает о лишнем.
    d.attrCount = FLORA_ATTR_COUNT - 1;
    d.depthOnly = true;
    d.depthCompare = VK_COMPARE_OP_LESS_OR_EQUAL;
    d.cullMode  = VK_CULL_MODE_FRONT_BIT;
    // Номер каскада — постоянной: тот же поток экземпляров рисуется в
    // каждый слой, меняется только матрица.
    d.pushConstantSize  = 16;
    d.pushConstantStage = VK_SHADER_STAGE_VERTEX_BIT;
    return d;
}

vk::PipelineDesc shadowModelDesc(VkRenderPass rp, VkDescriptorSetLayout layout, VkFormat depth) {
    vk::PipelineDesc d = voxModelPipelineDesc(rp, layout, depth);
    d.vertName  = "shaders/voxmodel_shadow.vert.spv";
    d.fragName  = nullptr;
    // Маска источников света (последний вход) тени ни к чему.
    d.attrCount = VOXMODEL_ATTR_COUNT - 1;
    d.depthOnly = true;
    d.depthCompare = VK_COMPARE_OP_LESS_OR_EQUAL;
    d.cullMode  = VK_CULL_MODE_FRONT_BIT;
    d.pushConstantSize  = 16;
    d.pushConstantStage = VK_SHADER_STAGE_VERTEX_BIT;
    return d;
}

} // namespace render
