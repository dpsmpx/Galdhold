/**
 * @file voxel_model_renderer.h
 * @brief Рендер: воксельные модели из мелких вокселей, по экземпляру на вещь.
 */
#pragma once
#include "../core/types.h"
#include "../vk/vk_buffer.h"
#include "../vk/vk_context.h"
#include "../vk/vk_pipeline.h"
#include "../vk/vk_shader.h"
#include "instance_ring.h"
#include "mesh_table.h"
#include "voxel_model.h"
#include "../platform/assets.h"
#include <glm/glm.hpp>
#include <cstddef>
#include <utility>
#include <vector>

namespace render {

struct ModelLighting;

/// Экземпляр модели: где стоит, как повёрнута, во сколько раз
/// увеличена, чем подкрашена, насколько вспыхнула и какие источники
/// света её видят. 48 байт.
struct VoxelModelInstance {
    glm::vec3 pos;      ///< куда встаёт начало модели (низ, середина)
    f32       scale;
    glm::vec4 rot;      ///< кватернион (x, y, z, w)
    /// Множитель цвета — байты R, G, B, A, как их читает видеокарта.
    /// Присваивать через packInstanceColor().
    u32       tintGpu;
    /// Вспышка урона, 0..1: цвет ведётся к красному (255, 40, 40)
    /// ровно так, как его вела коробка существа. Не множителем:
    /// умножение тёмного волка на красный даёт почти чёрное, а
    /// вспышку обязано быть видно на любой шкуре.
    f32       flash;
    /// Какие точечные источники кадра светят модели: бит i — источник i
    /// камеры (Camera::setLights). Сквозь стены свет модели не светит
    /// (ROADMAP 3.5.10): маску ставит VoxelModelRenderer::upload по
    /// ModelLighting. По умолчанию — все.
    u32       lights = ~0u;
    f32       _pad = 0.f;
};
static_assert(sizeof(VoxelModelInstance) == 48);

/// Вершинный формат моделей: меш (привязка 0) и экземпляр (1).
/// Смещения набраны числами — и сверены с полями static_assert'ами
/// ниже: разъехавшиеся руками смещения и были исходной ошибкой у
/// рендеров BoxInstance.
static const vk::VertexBinding VOXMODEL_BINDINGS[2] = {
    { sizeof(VoxelModelVertex),   false },
    { sizeof(VoxelModelInstance), true  },
};
static const vk::VertexAttr VOXMODEL_ATTRS[9] = {
    { 0, 0, VK_FORMAT_R32G32B32_SFLOAT,    0  },   // inPos
    { 1, 0, VK_FORMAT_R8G8B8A8_UNORM,      12 },   // inColor
    { 2, 0, VK_FORMAT_R32G32B32_SFLOAT,    16 },   // inNormal
    { 3, 1, VK_FORMAT_R32G32B32_SFLOAT,    0  },   // iPos
    { 4, 1, VK_FORMAT_R32_SFLOAT,          12 },   // iScale
    { 5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16 },   // iRot
    { 6, 1, VK_FORMAT_R8G8B8A8_UNORM,      32 },   // iTint
    { 7, 1, VK_FORMAT_R32_SFLOAT,          36 },   // iFlash
    { 8, 1, VK_FORMAT_R32_UINT,            40 },   // iLights
};
static_assert(offsetof(VoxelModelVertex, pos)      ==  0);
static_assert(offsetof(VoxelModelVertex, colorGpu) == 12);
static_assert(offsetof(VoxelModelVertex, normal)   == 16);
static_assert(offsetof(VoxelModelInstance, pos)     ==  0);
static_assert(offsetof(VoxelModelInstance, scale)   == 12);
static_assert(offsetof(VoxelModelInstance, rot)     == 16);
static_assert(offsetof(VoxelModelInstance, tintGpu) == 32);
static_assert(offsetof(VoxelModelInstance, flash)   == 36);
static_assert(offsetof(VoxelModelInstance, lights)  == 40);
constexpr u32 VOXMODEL_BINDING_COUNT = 2;
constexpr u32 VOXMODEL_ATTR_COUNT    = 9;

/// Конвейер моделей для прохода сцены — общий у игры и tools/vkcheck:
/// освещение mob.frag, запись глубины, отсечение тыльных граней.
/// Встроенный, как floraPipelineDesc: vkcheck собирается без рендера
/// моделей, а описание ему нужно то же.
inline vk::PipelineDesc voxModelPipelineDesc(VkRenderPass rp, VkDescriptorSetLayout layout,
                                             VkFormat depth)
{
    vk::PipelineDesc d{};
    d.renderPass  = rp;
    d.descLayout  = layout;
    // Освещение — то же, что у существ: модели лежат на тех же
    // блоках и под тем же солнцем.
    d.vertName    = "shaders/voxmodel.vert.spv";
    d.fragName    = "shaders/mob.frag.spv";
    d.depthFormat = depth;
    d.cullMode    = VK_CULL_MODE_BACK_BIT;
    d.depthTest   = true;
    d.depthWrite  = true;
    d.blend       = false;
    d.bindings     = VOXMODEL_BINDINGS;
    d.bindingCount = VOXMODEL_BINDING_COUNT;
    d.attrs        = VOXMODEL_ATTRS;
    d.attrCount    = VOXMODEL_ATTR_COUNT;
    return d;
}

/// Модели с прозрачными вокселями — как прозрачный блок в мире
/// (ROADMAP 3.5.9): со смешиванием, и сквозь ближние грани видны
/// дальние. Два прохода: тыльные грани (`backFaces`), затем ближние
/// поверх них. Оба пишут глубину: вода и прозрачные блоки, нарисованные
/// позже, ложатся на модель только там, где они ближе, — а то
/// полупрозрачное, что за моделью, сквозь неё не видно (за ней видны
/// непрозрачное и небо). Цена записи глубины — эта; без неё вода за
/// моделью ложилась бы поверх неё, и модель тонула бы в любой глади.
inline vk::PipelineDesc voxModelBlendPipelineDesc(VkRenderPass rp, VkDescriptorSetLayout layout,
                                                  VkFormat depth, bool backFaces)
{
    vk::PipelineDesc d = voxModelPipelineDesc(rp, layout, depth);
    d.blend    = true;
    d.cullMode = backFaces ? VK_CULL_MODE_FRONT_BIT : VK_CULL_MODE_BACK_BIT;
    return d;
}

/// Обводка модели: «вывернутая оболочка» — те же меши, раздутые по
/// нормали на несколько пикселей экрана, рисуются задними гранями
/// ровным цветом поверх глубины модели, и снаружи силуэта остаётся
/// контур. Цвет — множитель копии экземпляра (markOutline): кого и
/// каким цветом обводить, решает потребитель.
inline vk::PipelineDesc voxOutlinePipelineDesc(VkRenderPass rp, VkDescriptorSetLayout layout,
                                               VkFormat depth)
{
    vk::PipelineDesc d = voxModelPipelineDesc(rp, layout, depth);
    d.vertName   = "shaders/voxmodel_outline.vert.spv";
    d.fragName   = "shaders/voxmodel_outline.frag.spv";
    // Маска источников света (последний вход) обводке ни к чему.
    d.attrCount  = VOXMODEL_ATTR_COUNT - 1;
    // Задние грани: передние раздутой оболочки закрыли бы саму модель.
    d.cullMode   = VK_CULL_MODE_FRONT_BIT;
    // Глубину пишет: небо и всё, что рисуется после моделей, проверяет
    // глубину, и контур на пустом небе иначе закрасило бы. Внутри
    // силуэта задние грани и так за моделью — их глубина не проходит.
    d.depthWrite = true;
    return d;
}

/// Рисует сложные воксельные модели — сотни мелких вокселей каждая.
///
/// Кубом-на-воксель такую модель рисовать нельзя: меч — полторы
/// сотни вокселей, склянка — две, и десяток предметов на земле
/// превратился бы в тысячи коробок. Здесь у каждой модели готовый
/// меш — только видимые грани, соседние одного цвета слиты, — и все
/// меши лежат в ОДНОМ буфере. Экземпляры сортируются по модели, и
/// каждая модель рисуется одним вызовом на все свои экземпляры.
/// Дальность, дальше которой сущности не рисуются (config::EntityDistance).
///
/// Только рисование: существо за пределом живёт, ходит и дерётся как
/// прежде, его просто не видно. Дальние мобы и так в несколько точек
/// размером, а стоят они как ближние — по вызову на модель части.
struct DrawRange {
    glm::vec3 eye{0.f};
    f32       maxDist = 0.f;   ///< 0 — без предела
    bool culls(const glm::vec3& p) const {
        if (maxDist <= 0.f) return false;
        const glm::vec3 d = p - eye;
        return d.x * d.x + d.y * d.y + d.z * d.z > maxDist * maxDist;
    }
};

class VoxelModelRenderer {
public:
    /// `outline` — собрать и конвейер обводки (markOutline): он нужен
    /// только тому, чьи модели обводят. `blended` — собрать конвейеры
    /// прозрачных моделей (renderBlended): без них прозрачная модель
    /// рисуется непрозрачной.
    bool init(vk::Context& ctx, const platform::Assets* mgr, VkDescriptorSetLayout descLayout,
              bool outline = false, bool blended = false);
    void destroy();

    /// Загрузить меши. Номер модели — индекс в массиве.
    bool setModels(vk::Context& ctx, const std::vector<VoxelMesh>& meshes) {
        return meshes_.set(ctx, meshes);
    }
    u32  modelCount() const { return meshes_.count(); }

    /// Экземпляры кадра.
    void begin() { pending_.clear(); outlinePending_.clear(); shadowPending_.clear(); }
    /// Обвести экземпляры кадра с `from` до конца: копии уходят в
    /// обводку цветом `rgba` (R в старшем байте, как у add).
    void markOutline(usize from, u32 rgba);
    void add(u32 model, const glm::vec3& pos, const glm::vec4& rot, f32 scale, u32 tintRgba);
    /// Экземпляры кадра, собранные снаружи (существа, предмет в руке).
    std::vector<std::pair<u32, VoxelModelInstance>>& pending() { return pending_; }
    /// Что будет нарисовано этим кадром — до upload. Спрашивают
    /// проверки: «из чего нарисовано существо» иначе видно только на
    /// устройстве.
    const std::vector<std::pair<u32, VoxelModelInstance>>& pending() const { return pending_; }
    /// Экземпляры кадра, что бросают тень, но в кадре не видны: голова
    /// тела, чьими глазами смотрит камера, — её не видно, а тень у героя
    /// с головой.
    std::vector<std::pair<u32, VoxelModelInstance>>& shadowOnly() { return shadowPending_; }
    const std::vector<std::pair<u32, VoxelModelInstance>>& modelShadowOnly() const { return shadowPending_; }

    /// Какие источники света видят модели кадра (ModelLighting): маска
    /// у каждого экземпляра ставится в upload. nullptr — светят все.
    void setLighting(const ModelLighting* l) { lighting_ = l; }
    void upload(vk::Context& ctx);
    /// Непрозрачные модели — после ландшафта, до неба.
    void render(vk::Context& ctx, VkDescriptorSet set);
    /// Прозрачные модели — после неба, до воды (SceneLayer::renderBlended):
    /// за ними уже есть небо, а вода перед ними ложится поверх.
    void renderBlended(vk::Context& ctx, VkDescriptorSet set);
    /// Сколько вызовов у прозрачных моделей этого кадра: по два на
    /// модель — тыльные грани и ближние.
    u32 blendedDrawCount() const { return 2u * (u32)blendDraws_.size(); }
    /// Обводка — после всех моделей прохода: её задние грани прячет
    /// глубина самой модели, и виден только контур.
    void renderOutline(vk::Context& ctx, VkDescriptorSet set);
    /// Сколько экземпляров обводки в этом кадре.
    u32 outlineCount() const { return outlineCount_; }
    /// Тень: те же экземпляры кадра — в слой `cascade` карты теней
    /// (render/shadow_map.h, shadowModelDesc). Экземпляры выгружены в
    /// prepareFrame, до прохода теней, и годятся обоим проходам.
    void renderShadow(VkCommandBuffer cmd, VkPipeline pipe, VkPipelineLayout layout,
                      VkDescriptorSet set, u32 cascade) const;

    u32 instanceCount() const { return instanceCount_; }
    /// Экземпляры, что бросают тень: прозрачные — нет, «только тень» —
    /// да (renderShadow).
    u32 shadowInstanceCount() const { return instanceCount_ - blendInstanceCount_ + shadowOnlyCount_; }
    u32 drawCount() const { return (u32)draws_.size(); }

    /// Разложить экземпляры по моделям: одна запись — один вызов
    /// отрисовки. Отдельно от upload, чтобы проверять без GPU.
    struct Draw { u32 model = 0, firstInstance = 0, count = 0; };
    static void batch(std::vector<std::pair<u32, VoxelModelInstance>>& pending,
                      std::vector<VoxelModelInstance>& sorted,
                      std::vector<Draw>& draws);

    /// Конвейер — для пересборки под проход сцены (MSAA).
    vk::GraphicsPipeline& pipeline() { return pipeline_; }
    vk::GraphicsPipeline& outlinePipeline() { return outlinePipeline_; }
    vk::GraphicsPipeline& blendBackPipeline() { return blendBack_; }
    vk::GraphicsPipeline& blendFrontPipeline() { return blendFront_; }
private:
    VkDevice             dev_ = VK_NULL_HANDLE;
    vk::ShaderCache      shaders_;
    vk::GraphicsPipeline pipeline_;
    vk::GraphicsPipeline outlinePipeline_;
    vk::GraphicsPipeline blendBack_;
    vk::GraphicsPipeline blendFront_;
    MeshTable            meshes_;
    InstanceRing         instances_;

    std::vector<std::pair<u32, VoxelModelInstance>> pending_;
    std::vector<VoxelModelInstance> sorted_;
    std::vector<Draw> draws_;
    /// Прозрачные модели: те же экземпляры, свои вызовы; в тень не идут.
    std::vector<Draw> blendDraws_;
    u32 blendInstanceCount_ = 0;
    u32 instanceCount_ = 0;
    /// Обводка: свои экземпляры и вызовы — в том же буфере, за
    /// обычными; в тень не идут.
    std::vector<std::pair<u32, VoxelModelInstance>> outlinePending_;
    std::vector<VoxelModelInstance> outlineSorted_;
    std::vector<Draw> outlineDraws_;
    u32 outlineCount_ = 0;
    /// Только тень (shadowOnly): свои экземпляры и вызовы — в том же
    /// буфере, за обводкой; в проход сцены не идут.
    std::vector<std::pair<u32, VoxelModelInstance>> shadowPending_;
    std::vector<VoxelModelInstance> shadowSorted_;
    std::vector<Draw> shadowDraws_;
    u32 shadowOnlyCount_ = 0;
    /// Источники кадра для масок света и маски по клеткам за кадр: части
    /// одного существа стоят в одной-двух клетках.
    const ModelLighting* lighting_ = nullptr;
    std::vector<std::pair<glm::ivec3, u32>> seen_;
};

} // namespace render
