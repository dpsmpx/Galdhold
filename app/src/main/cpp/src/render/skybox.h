/**
 * @file skybox.h
 * @brief Рендер: небо — полноэкранный проход после непрозрачного.
 */
#pragma once
#include "../core/types.h"
#include "../vk/vk_pipeline.h"
#include "../vk/vk_shader.h"
#include "../vk/vk_context.h"
#include "../platform/assets.h"

namespace render {

/// Skybox — полноэкранный треугольник на дальней плоскости,
/// рисуется ПОСЛЕ всей непрозрачной геометрии и ДО полупрозрачной.
///
/// Проверка глубины включена, запись выключена: небо ложится только
/// туда, где ландшафта нет, а закрытые им пиксели отбрасываются до
/// фрагментного шейдера. Раньше небо шло первым и без проверки
/// глубины — тогда его шейдер считался для всего экрана, а ландшафт
/// закрашивал две трети посчитанного.
class Skybox {
public:
    bool init(vk::Context& ctx, const platform::Assets* mgr, VkDescriptorSetLayout descLayout);
    void destroy();
    /// set привязывается своим layout'ом. Когда небо рисовалось
    /// первым в кадре, оно не привязывало дескрипторы вовсе: шейдер
    /// читал матрицы из набора, оставшегося от интерфейса прошлого
    /// кадра, с несовместимым layout'ом.
    void render(vk::Context& ctx, VkDescriptorSet set);

    /// Конвейер — для пересборки под проход сцены (MSAA).
    vk::GraphicsPipeline& pipeline() { return pipeline_; }
private:
    VkDevice              dev_ = VK_NULL_HANDLE;
    vk::ShaderCache       shaders_;
    vk::GraphicsPipeline  pipeline_;
};

} // namespace render
