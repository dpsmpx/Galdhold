/**
 * @file scene_layer.h
 * @brief Слой сцены от потребителя движка: его модели в кадре движка.
 *
 * Кадр движка — ландшафт, растения, небо, вода, тени, сведение —
 * рисует render::RenderSystem. Что ещё стоит в мире — существа,
 * предметы, снаряды, свечение, — знает потребитель: у Galdhold одно, у
 * полигона другое. Он отдаёт это слоем, а кадр зовёт слой в своих
 * местах: непрозрачное — после ландшафта и до неба, прозрачные модели —
 * после неба и до воды, полупрозрачное — после воды, тени — в каждом
 * каскаде.
 */
#pragma once
#include "../core/types.h"
#include "../core/math.h"
#include "../ecs/registry.h"
#include "../platform/assets.h"
#include "../vk/vk_context.h"
#include "../vk/vk_pipeline.h"
#include "voxel_model_renderer.h"
#include <vector>

namespace render {

struct ModelLighting;

/// Что нужно слою, чтобы собрать экземпляры кадра.
struct SceneLayerFrame {
    ecs::Registry* registry = nullptr;
    /// Монотонное время кадра: дыхание, мерцание.
    f32 timeSec = 0.f;
    /// Доля между тактами симуляции (ecs/interpolation.h).
    f32 alpha = 1.f;
    /// Дальность рисования существ от камеры (config::EntityDistance).
    DrawRange range{};
    /// Камера в глазах: тело, чьими глазами она смотрит, слой рисует
    /// для вида от первого лица (у Galdhold — без головы, вещь в кадре).
    /// Чьё это тело, знает потребитель.
    bool cameraInEyes = false;
    /// Куда смотрит камера, радианы: поворот (как orient::yawFromDirection)
    /// и наклон, вверх — больше нуля.
    f32 eyeYaw = 0.f, eyePitch = 0.f;
    /// Какие источники света кадра видят модели (render/lights.h): слой
    /// отдаёт его своим VoxelModelRenderer (setLighting). nullptr — все.
    const ModelLighting* lighting = nullptr;
};

class SceneLayer {
public:
    virtual ~SceneLayer() = default;

    /// Конвейеры и буферы — под набор дескрипторов сцены.
    virtual bool init(vk::Context& ctx, const platform::Assets* assets,
                      VkDescriptorSetLayout layout) = 0;
    virtual void destroy() = 0;

    /// Экземпляры кадра — собрать и выгрузить. Зовётся в prepareFrame,
    /// до теней: тень рисуется по этому же кадру, а не по прошлому.
    virtual void prepare(vk::Context& ctx, const SceneLayerFrame& frame) = 0;

    /// Непрозрачное: после ландшафта, до неба. Возвращает число вызовов.
    virtual u32 renderOpaque(vk::Context& ctx, VkDescriptorSet ds,
                             const math::Frustum& frustum) = 0;
    /// Прозрачные модели: после неба, до воды — небо за
    /// ними уже есть, а вода перед ними ложится поверх. Возвращает число
    /// вызовов.
    virtual u32 renderBlended(vk::Context& ctx, VkDescriptorSet ds) = 0;
    /// Полупрозрачное: после неба и воды. Возвращает число вызовов.
    virtual u32 renderTransparent(vk::Context& ctx, VkDescriptorSet ds) = 0;
    /// Тени моделей в каскад `cascade` конвейером глубины кадра.
    /// Возвращает число экземпляров.
    virtual u32 renderShadow(VkCommandBuffer cmd, VkPipeline pipe, VkPipelineLayout layout,
                             VkDescriptorSet ds, u32 cascade) = 0;

    /// Конвейеры слоя, что рисуют в проход сцены: кадр пересобирает их
    /// вместе со своими, когда меняется MSAA.
    virtual void scenePipelines(std::vector<vk::GraphicsPipeline*>& out) = 0;
};

} // namespace render
