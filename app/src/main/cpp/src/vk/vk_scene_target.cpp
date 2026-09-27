/**
 * @file vk_scene_target.cpp
 * @brief Тонкая обёртка над Vulkan: промежуточный кадр сцены.
 */
#include "vk_scene_target.h"
#include "../core/log.h"
#include <algorithm>
#include <cstdint>

namespace vk {

namespace {

VkSampleCountFlagBits bits(u32 samples) {
    return samples >= 4 ? VK_SAMPLE_COUNT_4_BIT
         : samples >= 2 ? VK_SAMPLE_COUNT_2_BIT : VK_SAMPLE_COUNT_1_BIT;
}

} // namespace

u32 imageMemoryType(VkPhysicalDevice phys, u32 typeBits, VkMemoryPropertyFlags props) {
    VkPhysicalDeviceMemoryProperties mp{};
    vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    for (u32 i = 0; i < mp.memoryTypeCount; ++i)
        if ((typeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props)
            return i;
    return UINT32_MAX;
}

u32 supportedSamples(VkPhysicalDevice phys, u32 requested) {
    VkPhysicalDeviceProperties p{};
    vkGetPhysicalDeviceProperties(phys, &p);
    const VkSampleCountFlags ok = p.limits.framebufferColorSampleCounts &
                                  p.limits.framebufferDepthSampleCounts;
    requested = std::min(requested, 4u);
    if (requested <= 1) return 1;
    if (ok & bits(requested)) return requested;
    // 2x есть не у всех (программный lavapipe, часть драйверов), а 4x
    // спецификация требует от каждого устройства: игрок, выбравший
    // сглаживание, получит его, а не молчаливый отказ.
    if (requested == 2 && (ok & VK_SAMPLE_COUNT_4_BIT)) return 4;
    return 1;
}

bool createSceneRenderPass(VkDevice dev, VkFormat colorFmt, VkFormat depthFmt,
                           u32 samples, VkRenderPass* out)
{
    const bool ms = samples > 1;
    VkAttachmentDescription att[3] = {};
    // 0 — цвет: при MSAA многократный и выбрасывается после сведения.
    att[0].format         = colorFmt;
    att[0].samples        = bits(samples);
    att[0].loadOp         = VK_ATTACHMENT_LOAD_OP_CLEAR;
    att[0].storeOp        = ms ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
    att[0].stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att[0].initialLayout  = VK_IMAGE_LAYOUT_UNDEFINED;
    att[0].finalLayout    = ms ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
                               : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    // 1 — глубина: нужна только внутри прохода.
    att[1].format         = depthFmt;
    att[1].samples        = bits(samples);
    att[1].loadOp         = VK_ATTACHMENT_LOAD_OP_CLEAR;
    att[1].storeOp        = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att[1].stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att[1].initialLayout  = VK_IMAGE_LAYOUT_UNDEFINED;
    att[1].finalLayout    = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    // 2 — сведённый цвет (только при MSAA).
    att[2].format         = colorFmt;
    att[2].samples        = VK_SAMPLE_COUNT_1_BIT;
    att[2].loadOp         = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att[2].storeOp        = VK_ATTACHMENT_STORE_OP_STORE;
    att[2].stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att[2].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att[2].initialLayout  = VK_IMAGE_LAYOUT_UNDEFINED;
    att[2].finalLayout    = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAttachmentReference depthRef{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkAttachmentReference resolveRef{2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};

    VkSubpassDescription sub{};
    sub.pipelineBindPoint       = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount    = 1;
    sub.pColorAttachments       = &colorRef;
    sub.pResolveAttachments     = ms ? &resolveRef : nullptr;
    sub.pDepthStencilAttachment = &depthRef;

    // Вход: прошлый кадр мог ещё читать картинку при сведении на экран
    // (фрагментный шейдер) — писать в неё можно только после.
    // Выход: сведение на экран читает её фрагментным шейдером.
    VkSubpassDependency dep[2] = {};
    dep[0].srcSubpass    = VK_SUBPASS_EXTERNAL;
    dep[0].dstSubpass    = 0;
    dep[0].srcStageMask  = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                           VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                           VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                           VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dep[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                           VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dep[0].dstStageMask  = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                           VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                           VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dep[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                           VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                           VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                           VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    dep[1].srcSubpass    = 0;
    dep[1].dstSubpass    = VK_SUBPASS_EXTERNAL;
    dep[1].srcStageMask  = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep[1].dstStageMask  = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dep[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    VkRenderPassCreateInfo ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    ci.attachmentCount = ms ? 3u : 2u;
    ci.pAttachments    = att;
    ci.subpassCount    = 1;
    ci.pSubpasses      = &sub;
    ci.dependencyCount = 2;
    ci.pDependencies   = dep;
    if (vkCreateRenderPass(dev, &ci, nullptr, out) != VK_SUCCESS) {
        LOGE("SceneTarget: проход сцены не создан (отсчётов %u)", samples);
        return false;
    }
    return true;
}

VkExtent2D SceneTarget::scaled(VkExtent2D full, u32 pct) {
    pct = std::clamp(pct, 10u, 100u);
    // Округление к ближнему, но не меньше точки: 50% от 1081 — 541.
    return { std::max(1u, (full.width  * pct + 50u) / 100u),
             std::max(1u, (full.height * pct + 50u) / 100u) };
}

VkExtent2D SceneTarget::extentFor(u32 pct) const {
    const VkExtent2D e = scaled(full_, std::min(pct, maxScale_));
    return { std::min(e.width, alloc_.width), std::min(e.height, alloc_.height) };
}

bool SceneTarget::makeImage(Image& out, VkFormat fmt, VkImageUsageFlags usage,
                            VkImageAspectFlags aspect, u32 samples, bool transient)
{
    VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ici.imageType     = VK_IMAGE_TYPE_2D;
    ici.format        = fmt;
    ici.extent        = { alloc_.width, alloc_.height, 1 };
    ici.mipLevels     = 1;
    ici.arrayLayers   = 1;
    ici.samples       = bits(samples);
    ici.tiling        = VK_IMAGE_TILING_OPTIMAL;
    ici.usage         = usage | (transient ? VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT : 0u);
    ici.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(dev_, &ici, nullptr, &out.img) != VK_SUCCESS) return false;

    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(dev_, out.img, &req);
    // Вложение, живущее только на плитке, памяти может не занимать
    // вовсе: так и просим, если устройство это умеет.
    u32 type = UINT32_MAX;
    if (transient)
        type = imageMemoryType(phys_, req.memoryTypeBits,
                                      VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT);
    if (type == UINT32_MAX)
        type = imageMemoryType(phys_, req.memoryTypeBits,
                                      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type == UINT32_MAX) return false;
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize  = req.size;
    ai.memoryTypeIndex = type;
    if (vkAllocateMemory(dev_, &ai, nullptr, &out.mem) != VK_SUCCESS) return false;
    vkBindImageMemory(dev_, out.img, out.mem, 0);

    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image    = out.img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format   = fmt;
    vi.subresourceRange.aspectMask = aspect;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 1;
    return vkCreateImageView(dev_, &vi, nullptr, &out.view) == VK_SUCCESS;
}

void SceneTarget::freeImage(Image& im) {
    if (im.view) vkDestroyImageView(dev_, im.view, nullptr);
    if (im.img)  vkDestroyImage(dev_, im.img, nullptr);
    if (im.mem)  vkFreeMemory(dev_, im.mem, nullptr);
    im = Image{};
}

bool SceneTarget::create(VkDevice dev, VkPhysicalDevice phys, VkFormat color, VkFormat depth,
                         VkExtent2D full, u32 maxScalePct, u32 samples)
{
    destroy();
    dev_ = dev;
    phys_ = phys;
    full_ = full;
    maxScale_ = std::clamp(maxScalePct, 10u, 100u);
    samples_ = supportedSamples(phys, std::max(1u, samples));
    alloc_ = scaled(full, maxScale_);

    const bool ms = samples_ > 1;
    bool ok = makeImage(color_, color,
                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                        VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                        VK_IMAGE_ASPECT_COLOR_BIT, 1, false);
    if (ok && ms)
        ok = makeImage(msColor_, color, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, samples_, true);
    if (ok)
        ok = makeImage(depth_, depth, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                       VK_IMAGE_ASPECT_DEPTH_BIT, samples_, true);
    if (ok) ok = createSceneRenderPass(dev, color, depth, samples_, &rp_);
    if (ok) {
        VkImageView views[3] = { ms ? msColor_.view : color_.view, depth_.view, color_.view };
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass      = rp_;
        fi.attachmentCount = ms ? 3u : 2u;
        fi.pAttachments    = views;
        fi.width           = alloc_.width;
        fi.height          = alloc_.height;
        fi.layers          = 1;
        ok = vkCreateFramebuffer(dev, &fi, nullptr, &fb_) == VK_SUCCESS;
    }
    if (ok) {
        // Растяжение до экрана — билинейное; край — прижат, чтобы
        // выборка у края не заворачивала на противоположную сторону.
        VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.magFilter    = VK_FILTER_LINEAR;
        si.minFilter    = VK_FILTER_LINEAR;
        si.mipmapMode   = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        si.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.maxLod       = 0.f;
        ok = vkCreateSampler(dev, &si, nullptr, &sampler_) == VK_SUCCESS;
    }
    if (!ok) {
        LOGE("SceneTarget: не создан (%ux%u, отсчётов %u)", alloc_.width, alloc_.height, samples_);
        destroy();
        return false;
    }
    LOGI("SceneTarget: картинка сцены %ux%u (до %u%% от %ux%u), отсчётов %u",
         alloc_.width, alloc_.height, maxScale_, full.width, full.height, samples_);
    return true;
}

void SceneTarget::destroy() {
    if (!dev_) return;
    if (sampler_) vkDestroySampler(dev_, sampler_, nullptr);
    if (fb_) vkDestroyFramebuffer(dev_, fb_, nullptr);
    if (rp_) vkDestroyRenderPass(dev_, rp_, nullptr);
    sampler_ = VK_NULL_HANDLE;
    fb_ = VK_NULL_HANDLE;
    rp_ = VK_NULL_HANDLE;
    freeImage(color_);
    freeImage(msColor_);
    freeImage(depth_);
}

} // namespace vk
