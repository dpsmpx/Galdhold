/**
 * @file composite.h
 * @brief Рендер: сведение кадра сцены на экран — растяжение и FXAA.
 *
 * Сцена, нарисованная в свою картинку (vk::SceneTarget), кладётся на
 * экран полноэкранным треугольником: билинейно растягивается до
 * родного разрешения и, если выбрано, проходит FXAA. Интерфейс
 * рисуется после, уже в родном разрешении.
 *
 * Без окна: тот же класс берёт tools/vkcheck.
 */
#pragma once
#include "../core/types.h"
#include "../vk/vk_pipeline.h"
#include "../vk/vk_shader.h"
#include <vulkan/vulkan.h>

namespace render {

/// Что уходит в push-константы композита. Одно правило для игры и
/// для проверок: доля картинки, занятая сценой, предел выборки (чтобы
/// билинейная выборка у края не цепляла незанятое) и тексель.
struct CompositePush {
    f32 uv[4];     ///< xy — доля картинки; zw — наибольшая координата выборки
    f32 texel[4];  ///< xy — размер текселя картинки; z — FXAA (0/1)
};
static_assert(sizeof(CompositePush) == 32);

CompositePush compositePush(VkExtent2D scene, VkExtent2D alloc, bool fxaa);

class CompositePass {
public:
    /// rp — проход кадра экрана (или совместимый с ним).
    bool init(VkDevice dev, vk::ShaderCache& shaders, VkRenderPass rp, VkFormat depth);
    void destroy();
    /// Картинка сцены пересоздана — дескриптор на новую. Звать только
    /// когда GPU её не читает (после ожидания простоя).
    void bindScene(VkImageView view, VkSampler sampler);
    /// Полноэкранный треугольник; область вывода — весь кадр экрана.
    void draw(VkCommandBuffer cmd, VkExtent2D screen, VkExtent2D scene,
              VkExtent2D alloc, bool fxaa);
    bool valid() const { return pipe_.valid() && set_ != VK_NULL_HANDLE; }

private:
    VkDevice              dev_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkDescriptorSet       set_ = VK_NULL_HANDLE;
    vk::GraphicsPipeline  pipe_;
};

} // namespace render
