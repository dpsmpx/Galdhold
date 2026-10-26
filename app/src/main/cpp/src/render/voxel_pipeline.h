/**
 * @file voxel_pipeline.h
 * @brief Рендер: меширование чанков, отсечение, инстансинг, камера.
 */
#pragma once
#include "../core/types.h"
#include "../vk/vk_pipeline.h"

namespace render {

/// Описание конвейера террейна — одно на игру и на офлайн-проверку.
///
/// Вынесено из RenderSystem::init затем, что проверка графики
/// (tools/vkcheck) обязана собирать ТОТ ЖЕ конвейер: раскладка
/// вершины, отсечение граней, направление обхода, глубина,
/// смешивание — ровно те поля, расхождение в которых видно только на
/// устройстве. Пока числа жили внутри RenderSystem, повторить их без
/// всего движка было нечем, и проверка сверяла бы свою копию с самой
/// собой.
vk::PipelineDesc voxelPipelineDesc(VkRenderPass rp, VkDescriptorSetLayout layout,
                                   VkFormat depthFormat);

/// Превращает описание непрозрачного прохода в описание прохода воды.
void makeVoxelBlendDesc(vk::PipelineDesc& d);

/// Привязок вершин у прохода без света светильников — одна, геометрия
/// (VoxelVertex); у террейна — две, вторая — свет (VoxelLight).
constexpr u32 VOXEL_GEOMETRY_BINDINGS = 1;
/// Оставить в описании только геометрию: проходу тени свет ни к чему,
/// и второй поток он не привязывает.
void keepVoxelGeometryOnly(vk::PipelineDesc& d);

} // namespace render
