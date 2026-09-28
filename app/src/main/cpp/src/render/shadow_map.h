/**
 * @file shadow_map.h
 * @brief Рендер: карта теней солнца — картинка глубины по слою на каскад.
 *
 * Без окна и без мира: только ресурсы Vulkan и проход глубины. Тем же
 * классом пользуется tools/vkcheck, чтобы проверять тени тем же кодом.
 *
 * Когда тени выключены, карта всё равно есть — одна точка в один
 * слой, залитая «светом». Шейдеры сцены объявляют её всегда (набор
 * дескрипторов один на всех), а читают только при включённых тенях:
 * ветка по cam.quality2.y одинакова для всех пикселей кадра и
 * выборки не делает вовсе.
 */
#pragma once
#include "../core/types.h"
#include "../vk/vk_pipeline.h"
#include <vulkan/vulkan.h>
#include <vector>

namespace render {

/// Формат глубины карты: D16, если его можно и рисовать, и читать с
/// фильтрацией (на мобильных GPU — почти всегда), иначе D32.
VkFormat shadowDepthFormat(VkPhysicalDevice phys, bool* linearFilter = nullptr);

class ShadowMap {
public:
    /// size — сторона карты, layers — число каскадов. size = layers = 1 —
    /// заглушка для выключенных теней.
    bool create(VkDevice dev, VkPhysicalDevice phys, u32 size, u32 layers);
    void destroy();
    bool valid() const { return image_ != VK_NULL_HANDLE; }

    /// Очистить все слои «светом» и перевести в чтение шейдером.
    /// Нужно один раз после создания: читать картинку в неопределённом
    /// состоянии нельзя, а заглушку никто никогда не рисует.
    void recordInit(VkCommandBuffer cmd) const;

    /// Проход глубины в слой layer: очистка, область во всю карту.
    void begin(VkCommandBuffer cmd, u32 layer) const;
    void end(VkCommandBuffer cmd) const;

    VkRenderPass renderPass() const { return rp_; }
    VkImageView  arrayView()  const { return arrayView_; }
    VkSampler    sampler()    const { return sampler_; }
    VkFormat     format()     const { return format_; }
    u32          size()       const { return size_; }
    u32          layers()     const { return layers_; }

private:
    VkDevice       dev_ = VK_NULL_HANDLE;
    VkImage        image_ = VK_NULL_HANDLE;
    VkDeviceMemory mem_ = VK_NULL_HANDLE;
    VkImageView    arrayView_ = VK_NULL_HANDLE;
    std::vector<VkImageView>   layerViews_;
    std::vector<VkFramebuffer> fbs_;
    VkRenderPass   rp_ = VK_NULL_HANDLE;
    VkSampler      sampler_ = VK_NULL_HANDLE;
    VkFormat       format_ = VK_FORMAT_UNDEFINED;
    u32            size_ = 0, layers_ = 0;
};

/// Конвейер глубины для ландшафта: формат вершин террейна, шейдер
/// shadow.vert, без фрагментного. Отсекаются ЛИЦЕВЫЕ грани — те, что
/// смотрят на солнце: в карту попадают тыльные, и освещённая грань
/// не затеняет сама себя («угри» на ровной земле).
vk::PipelineDesc shadowTerrainDesc(VkRenderPass rp, VkDescriptorSetLayout layout,
                                   VkFormat depth);
/// То же для растений: вершины и экземпляры как у flora.vert.
vk::PipelineDesc shadowFloraDesc(VkRenderPass rp, VkDescriptorSetLayout layout,
                                 VkFormat depth);
/// То же для воксельных моделей — мобов, жителей, предметов на земле:
/// вершины и экземпляры как у voxmodel.vert, шейдер voxmodel_shadow.vert.
vk::PipelineDesc shadowModelDesc(VkRenderPass rp, VkDescriptorSetLayout layout,
                                 VkFormat depth);

} // namespace render
