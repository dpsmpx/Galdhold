/**
 * @file mob_renderer.h
 * @brief Рендер: мобы воксельными моделями; общий формат коробок-инстансов.
 */
#pragma once
#include "../core/types.h"
#include "../core/math.h"
#include "../vk/vk_buffer.h"
#include "instance_ring.h"
#include "../vk/vk_pipeline.h"
#include "../vk/vk_shader.h"
#include "../vk/vk_context.h"
#include "../ecs/registry.h"
#include "creature_models.h"
#include "voxel_model.h"
#include "voxel_model_renderer.h"
#include <android/asset_manager.h>
#include <glm/glm.hpp>
#include <cmath>
#include <cstddef>
#include <vector>

namespace render {

/// Формат инстанса: pos (12) + size (12) + color (4) + _pad (4)
/// + кватернион (16) = 48. Одна коробка сущности.
///
/// Раньше здесь был один угол `yaw` на всю коробку — и этого хватало
/// ровно до тех пор, пока части не понадобилось ВРАЩАТЬ. Повёрнутую
/// конечность такой формат выразить не может, поэтому анимация и
/// сдвигала ногу параллельно себе вместо качания в суставе.
///
/// Теперь кватернион: 32 → 48 байт на коробку. При полусотне сущностей
/// по дюжине частей это 600 коробок, то есть 28 КБ вместо 19 — цена
/// пренебрежимая, а качание в суставе становится возможным.
// Цвет в инстанс — через packInstanceColor (render/voxel_model.h):
// видеокарта читает байты R, G, B, A в порядке памяти.

struct MobInstance {
    glm::vec3 pos;      ///< центр коробки в мире
    glm::vec3 size;
    /// Байты в порядке R,G,B,A — так, как их читает видеокарта.
    /// Присваивать только через packInstanceColor(). Имя нарочно не
    /// color: забытое место не соберётся, а не покрасится молча.
    u32       colorGpu;
    f32       _pad;     ///< выравнивание кватерниона на 16 байт
    glm::vec4 rot;      ///< кватернион (x, y, z, w)
};
static_assert(sizeof(MobInstance) == 48);

/// ЕДИНСТВЕННОЕ объявление вершинного формата для MobInstance.
///
/// Раньше эту таблицу дословно повторяли четыре рендера — мобы,
/// NPC, предметы и снаряды, — и смещения в ней были набраны руками.
/// Стоило формату инстанса измениться, как правку получал один
/// рендер из четырёх, а остальные продолжали читать чужие байты:
/// Vulkan такое не сообщает, картинка просто становится мусором.
/// Поэтому таблица существует в одном экземпляре, а её смещения
/// сверяются с полями структуры static_assert'ами ниже.
static const vk::VertexBinding MOB_BINDINGS[2] = {
    { 12,                  false },   // единичный куб: glm::vec3
    { sizeof(MobInstance), true  },
};
static const vk::VertexAttr MOB_ATTRS[5] = {
    { 0, 0, VK_FORMAT_R32G32B32_SFLOAT,    0  },   // inPos (единичный куб)
    { 1, 1, VK_FORMAT_R32G32B32_SFLOAT,    0  },   // iPos
    { 2, 1, VK_FORMAT_R32G32B32_SFLOAT,    12 },   // iSize
    { 3, 1, VK_FORMAT_R8G8B8A8_UNORM,      24 },   // iColor
    { 4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 32 },   // iRot (кватернион)
};
// Числа выше обязаны совпадать с полями MobInstance. Проверяет это
// компилятор, а не внимательность: разъехавшиеся руками смещения и
// были исходной ошибкой.
static_assert(offsetof(MobInstance, pos)   ==  0);
static_assert(offsetof(MobInstance, size)  == 12);
static_assert(offsetof(MobInstance, colorGpu) == 24);
static_assert(offsetof(MobInstance, rot)   == 32);
constexpr u32 MOB_BINDING_COUNT = 2;
constexpr u32 MOB_ATTR_COUNT    = 5;

/// Единичный куб: 24 вершины, по четыре на грань, в порядке
/// -Z, +Z, -X, +X, -Y, +Y. На нём рисуются капли, осколки и свечение
/// заклинаний (projectile.vert); существа и предметы — моделями.
struct CubeVertex { glm::vec3 pos; };
static_assert(sizeof(CubeVertex) == 12, "MOB_BINDINGS рассчитан на 12 байт");
extern const CubeVertex MOB_CUBE_V[24];
extern const u32        MOB_CUBE_I[36];

/// Конвейер полупрозрачного свечения на этом кубе: капли, снежинки,
/// осколки, вспышки, огоньки заклинаний. Смешивание, проверка глубины
/// без записи. Одно описание на игру (ProjectileRenderer) и на
/// tools/vkcheck — иначе инструмент проверял бы свой конвейер, а не
/// игровой.
vk::PipelineDesc glowPipelineDesc(VkRenderPass rp, VkDescriptorSetLayout layout,
                                  VkFormat depth);

/// Мобы — воксельными моделями того же вокселя, что у предметов.
///
/// Раньше каждая часть скелета была цветной коробкой произвольного
/// размера, и овца рядом с мечом на земле выглядела вставленной из
/// другой игры. Теперь часть — модель из вокселей (entity::partModel),
/// меши всех видов лежат в одном буфере, и каждая модель рисуется
/// одним вызовом на все свои экземпляры.
class MobRenderer {
public:
    bool init(vk::Context& ctx, AAssetManager* mgr, VkDescriptorSetLayout descLayout);
    void destroy();

    /// Меши всех видов. Без видеокарты: их же спрашивают проверки.
    void buildModels();

    /// Экземпляры кадра из ECS. timeSec — монотонное время кадра: на
    /// нём идёт дыхание в покое. Фаза шага берётся из ecs::Gait, она
    /// идёт путём.
    void rebuild(ecs::Registry& reg, f32 timeSec);

    /// Загружает инстансы в GPU. Вызывается 1 раз за кадр.
    void upload(vk::Context& ctx);

    /// set передаётся явно и привязывается своим layout'ом.
    void render(vk::Context& ctx, VkDescriptorSet set, const math::Frustum& frustum);

    u32 instanceCount() const { return models_.instanceCount(); }
    u32 drawCount() const { return models_.drawCount(); }

    /// Что будет нарисовано этим кадром — до upload.
    const ModelInstances& frame() const { return models_.pending(); }
    const CreatureModels& models() const { return set_; }

    /// Модели — для пересборки конвейера под проход сцены (MSAA).
    /// Дальность рисования (config::EntityDistance), до rebuild.
    void setDrawRange(const DrawRange& r) { range_ = r; }
    VoxelModelRenderer& modelRenderer() { return models_; }

    /// Меш того, что вид держит в руке (MobDef::weaponId), или NONE.
    u32 weaponMesh(u16 mobId) const {
        return mobId < weaponMesh_.size() ? weaponMesh_[mobId] : CreatureModels::NONE;
    }
    /// Во сколько раз оружие в руке вида крупнее обычного: по росту,
    /// рядом с человеком — один.
    static f32 heldScale(f32 bodyHeight);
private:
    DrawRange          range_{};
    VoxelModelRenderer models_;
    CreatureModels     set_;
    std::vector<u32>   weaponMesh_;
    bool               built_ = false;
};

} // namespace render
