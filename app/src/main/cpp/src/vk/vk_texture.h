/**
 * @file vk_texture.h
 * @brief Тонкая обёртка над Vulkan: контекст, буферы, текстуры, пайплайны.
 */
#pragma once
#include "../core/types.h"
#include <vulkan/vulkan.h>

namespace vk {

class Texture2D {
public:
    bool create(VkDevice dev, VkPhysicalDevice phys, VkQueue queue, u32 queueFamily,
                u32 width, u32 height, VkFormat format,
                const void* pixels, u64 byteSize,
                VkFilter filter = VK_FILTER_NEAREST,
                VkSamplerAddressMode addr = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                bool generateMips = false);

    void destroy();

    /// Здесь был ещё метод upload() — замена пикселей готовой
    /// текстуры. Его никто не вызывал, а память промежуточного буфера
    /// он выделял, привязывал и отображал без единой проверки; удалён,
    /// чтобы не вызвал. Новые пиксели — новой текстурой через create().

    VkImage     image()      const { return image_; }
    VkImageView view()       const { return view_; }
    VkSampler   sampler()    const { return sampler_; }
    u32         width()      const { return width_; }
    u32         height()     const { return height_; }
    u32         mipLevels()  const { return mipLevels_; }
    VkFormat    format()     const { return format_; }

    /// Сжатый ли формат (BC, ETC2, ASTC). Для таких нельзя строить
    /// мипы на устройстве и нельзя считать размер как width*height*bpp.
    static bool isCompressedFormat(VkFormat fmt);

private:
    static u32 mipCount(u32 w, u32 h);

    VkDevice       dev_ = VK_NULL_HANDLE;
    VkImage        image_ = VK_NULL_HANDLE;
    VkDeviceMemory mem_   = VK_NULL_HANDLE;
    VkImageView    view_  = VK_NULL_HANDLE;
    VkSampler      sampler_ = VK_NULL_HANDLE;
    u32 width_ = 0, height_ = 0, mipLevels_ = 1;
    VkFormat format_ = VK_FORMAT_UNDEFINED;
};

} // namespace vk
