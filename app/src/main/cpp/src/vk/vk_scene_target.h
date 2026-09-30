/**
 * @file vk_scene_target.h
 * @brief Тонкая обёртка над Vulkan: промежуточный кадр сцены.
 *
 * Сцена рисуется не прямо в кадр экрана, а в свою картинку, когда
 * нужно хоть что-то из этого:
 *   - внутреннее разрешение ниже экранного (Render Scale);
 *   - динамическое разрешение — рисуется ЧАСТЬ картинки, а сама
 *     картинка не пересоздаётся каждые полсекунды;
 *   - MSAA: цветное и глубина с N отсчётами живут только на плитке
 *     (TRANSIENT, память по возможности LAZILY_ALLOCATED) и
 *     сводятся в картинку в конце того же прохода;
 *   - FXAA: ему нужна готовая картинка сцены на входе.
 * Потом кадр сводится на экран (render/composite.h), и поверх него
 * рисуется интерфейс — в родном разрешении.
 *
 * Без окна и без цепочки показа: тем же классом пользуется
 * tools/vkcheck, чтобы проверять MSAA и внутреннее разрешение тем же
 * кодом, что и игра.
 */
#pragma once
#include "../core/types.h"
#include <vulkan/vulkan.h>

namespace vk {

/// Проход сцены: цвет и глубина с samples отсчётами; при samples > 1 —
/// ещё сведение (resolve) в однократную картинку. Картинка, которую
/// потом читают, в конце прохода в SHADER_READ_ONLY_OPTIMAL.
///
/// При samples == 1 проход совместим с проходом кадра экрана
/// (createVoxelRenderPass тех же форматов): те же вложения, те же
/// отсчёты. Конвейеры сцены поэтому пересоздаются только при смене
/// числа отсчётов, а не при включении промежуточного кадра.
bool createSceneRenderPass(VkDevice dev, VkFormat color, VkFormat depth,
                           u32 samples, VkRenderPass* out);

/// Тип памяти под картинку: первый, у которого есть все props;
/// UINT32_MAX — такого нет.
u32 imageMemoryType(VkPhysicalDevice phys, u32 typeBits, VkMemoryPropertyFlags props);

/// Сколько отсчётов устройство даёт и цвету, и глубине: запрошенное;
/// 2x, которого нет, — 4x (его спецификация требует от всех); иначе 1.
u32 supportedSamples(VkPhysicalDevice phys, u32 requested);

class SceneTarget {
public:
    /// full — размер кадра экрана; maxScalePct — наибольший масштаб,
    /// которым будут рисовать (под него выделяется картинка).
    bool create(VkDevice dev, VkPhysicalDevice phys, VkFormat color, VkFormat depth,
                VkExtent2D full, u32 maxScalePct, u32 samples);
    void destroy();
    bool valid() const { return fb_ != VK_NULL_HANDLE; }

    VkRenderPass  renderPass()  const { return rp_; }
    VkFramebuffer framebuffer() const { return fb_; }
    VkImage       colorImage()  const { return color_.img; }
    VkImageView   colorView()   const { return color_.view; }
    VkSampler     sampler()     const { return sampler_; }
    u32           samples()     const { return samples_; }
    u32           maxScale()    const { return maxScale_; }
    VkExtent2D    fullExtent()  const { return full_; }
    VkExtent2D    allocExtent() const { return alloc_; }
    /// Сколько точек рисовать при масштабе pct (не больше выделенного).
    VkExtent2D    extentFor(u32 pct) const;

    /// Размер при масштабе, одним правилом для игры и тестов.
    static VkExtent2D scaled(VkExtent2D full, u32 pct);

    /// Номер этой картинки: растёт с каждым create() во всём
    /// процессе, 0 — картинки нет.
    ///
    /// Кто держит дескриптор на картинку, сверяется по нему, а не по
    /// VkImageView. Номер уничтоженного объекта Vulkan драйвер вправе
    /// выдать новому, и на Mali-G57 (Tecno Spark Go 2) так и
    /// случилось: после смены разрешения новый view получил номер
    /// старого, сведение решило, что картинка та же, и продолжило
    /// читать освобождённую память по размерам прежней — на экране
    /// сцена в углу, рядом обрывки старых кадров и мусор.
    u64           generation()  const { return gen_; }

private:
    struct Image {
        VkImage        img  = VK_NULL_HANDLE;
        VkDeviceMemory mem  = VK_NULL_HANDLE;
        VkImageView    view = VK_NULL_HANDLE;
    };
    bool makeImage(Image& out, VkFormat fmt, VkImageUsageFlags usage,
                   VkImageAspectFlags aspect, u32 samples, bool transient);
    void freeImage(Image& im);

    VkDevice         dev_  = VK_NULL_HANDLE;
    VkPhysicalDevice phys_ = VK_NULL_HANDLE;
    Image            color_;     ///< однократная, её читают
    Image            msColor_;   ///< N отсчётов, только на плитке
    Image            depth_;
    VkRenderPass     rp_ = VK_NULL_HANDLE;
    VkFramebuffer    fb_ = VK_NULL_HANDLE;
    VkSampler        sampler_ = VK_NULL_HANDLE;
    VkExtent2D       full_{}, alloc_{};
    u32              samples_ = 1, maxScale_ = 100;
    u64              gen_ = 0;
};

} // namespace vk
