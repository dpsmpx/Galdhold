/**
 * @file item_renderer.h
 * @brief Рендер: меширование чанков, отсечение, инстансинг, камера.
 */
#pragma once
#include "../core/types.h"
#include "../vk/vk_buffer.h"
#include "instance_ring.h"
#include "../vk/vk_pipeline.h"
#include "../vk/vk_shader.h"
#include "../vk/vk_context.h"
#include "../ecs/registry.h"
#include "mob_renderer.h"
#include "voxel_model_renderer.h"
#include "creature_models.h"
#include "../items/item_def.h"
#include "../items/item_pickup.h"
#include "../platform/assets.h"
#include <glm/glm.hpp>
#include <vector>

namespace render {

/// Как лежит выпавший предмет: где начало его модели и как она
/// повёрнута. На земле — плашмя, но не на самой земле: парит на
/// ладонь над ней, покачиваясь и медленно поворачиваясь (`timeSec` —
/// время кадра). В полёте — кувыркается вокруг своей середины.
///
/// Плашмя на земле предмет был неотличим от мелочи, которой мир и
/// так усыпан: камешек, цветок, щепка. Парящее и вертящееся читается
/// сразу — «это можно взять».
struct ModelPose {
    glm::vec3 pos{0.f};
    glm::vec4 rot{0.f, 0.f, 0.f, 1.f};
};
ModelPose pickupPose(const items::ItemPickup& p, const glm::vec3& at, f32 modelHeight,
                     f32 timeSec = 0.f);

/// На сколько парит лежащий предмет: середина покачивания и размах.
constexpr f32 PICKUP_HOVER = 0.10f;
constexpr f32 PICKUP_BOB   = 0.035f;

/// Искры над подбираемым: две светящиеся точки цвета редкости кружат
/// над каждым лежащим предметом, мерцая. Идут в общий поток частиц
/// (ProjectileRenderer::setParticles) и дописываются в `out` — свой
/// конвейер ради двух кубиков на предмет не нужен.
///
/// Только ближе `maxDist`: искра за тридцать блоков — пиксель, и
/// рисовать её незачем. Мигающий перед исчезновением предмет искрит
/// вместе с ним.
///
/// alpha — доля между тактами симуляции (ecs/interpolation.h): искры
/// идут за предметом, а не за его положением на прошлом такте.
void pickupGlints(ecs::Registry& reg, f32 timeSec, const glm::vec3& eye,
                  std::vector<BoxInstance>& out, f32 alpha = 1.f,
                  f32 maxDist = 28.f);

/// Сколько моделей рисовать на стопку: одна, две или три — горка
/// видна издалека, число всё равно покажет сумка.
u32 pickupCopies(u16 count);

class ItemRenderer {
public:
    bool init(vk::Context& ctx, const platform::Assets* mgr, VkDescriptorSetLayout descLayout);
    void destroy();

    /// Меши всех предметов, номер меша — номер предмета, последним —
    /// диск печати вихря (PAD_MODEL). Без видеокарты: init выгружает их,
    /// а кадр живого мира ролика для vkcheck (tools/presentstate)
    /// пишет их в файл.
    std::vector<VoxelMesh> buildModels();

    /// alpha — доля между тактами симуляции (ecs/interpolation.h).
    void rebuild(ecs::Registry& reg, f32 timeSec = 0.f, f32 alpha = 1.f);
    void upload(vk::Context& ctx);
    /// set передаётся явно и привязывается своим layout'ом. Раньше
    /// дескрипторы брались те, что оставил после себя рендер чанков:
    /// Vulkan гарантирует их сохранность только при совместимых
    /// layout'ах, а совместимость ломается от любого расхождения —
    /// например от push-константы, которой у чанков теперь есть.
    void render(vk::Context& ctx, VkDescriptorSet set);
    /// Прозрачные предметы (лёд) — после неба, до воды.
    void renderBlended(vk::Context& ctx, VkDescriptorSet set) { models_.renderBlended(ctx, set); }

    u32 instanceCount() const { return models_.instanceCount(); }
    u32 drawCount() const { return models_.drawCount(); }
    u32 blendedDrawCount() const { return models_.blendedDrawCount(); }
    /// Что будет нарисовано этим кадром — до upload.
    const ModelInstances& frame() const { return models_.pending(); }

    /// Номер меша диска печати вихря: сразу за моделями предметов.
    static constexpr u32 PAD_MODEL = items::ITEM_COUNT;

    /// Модели — для пересборки конвейера под проход сцены (MSAA).
    /// Дальность рисования (config::EntityDistance), до rebuild.
    void setDrawRange(const DrawRange& r) { range_ = r; }
    VoxelModelRenderer& modelRenderer() { return models_; }
private:
    /// Выпавшие предметы: у каждого своя воксельная модель, номер
    /// модели — номер предмета. Диск печати вихря — тоже модель, того
    /// же вокселя: коробкой он был последней нарисованной коробкой
    /// среди предметов.
    DrawRange          range_{};
    VoxelModelRenderer models_;
    std::vector<f32>   modelHeight_;
};

} // namespace render
