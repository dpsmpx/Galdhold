/**
 * @file box_instance.h
 * @brief Рендер: коробка-инстанс на единичном кубе и её вершинный формат.
 *
 * Одна коробка — положение, размер, цвет и поворот. Ею рисуются капли,
 * снежинки, осколки, вспышки и свечение; раньше формат жил в рендере
 * мобов, и всякий, кому нужна была коробка, тянул за собой мобов.
 */
#pragma once
#include "../core/types.h"
#include "../vk/vk_pipeline.h"
#include <glm/glm.hpp>
#include <cstddef>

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

struct BoxInstance {
    glm::vec3 pos;      ///< центр коробки в мире
    glm::vec3 size;
    /// Байты в порядке R,G,B,A — так, как их читает видеокарта.
    /// Присваивать только через packInstanceColor(). Имя нарочно не
    /// color: забытое место не соберётся, а не покрасится молча.
    u32       colorGpu;
    f32       _pad;     ///< выравнивание кватерниона на 16 байт
    glm::vec4 rot;      ///< кватернион (x, y, z, w)
};
static_assert(sizeof(BoxInstance) == 48);

/// ЕДИНСТВЕННОЕ объявление вершинного формата для BoxInstance.
///
/// Раньше эту таблицу дословно повторяли четыре рендера — мобы,
/// NPC, предметы и снаряды, — и смещения в ней были набраны руками.
/// Стоило формату инстанса измениться, как правку получал один
/// рендер из четырёх, а остальные продолжали читать чужие байты:
/// Vulkan такое не сообщает, картинка просто становится мусором.
/// Поэтому таблица существует в одном экземпляре, а её смещения
/// сверяются с полями структуры static_assert'ами ниже.
static const vk::VertexBinding BOX_BINDINGS[2] = {
    { 12,                  false },   // единичный куб: glm::vec3
    { sizeof(BoxInstance), true  },
};
static const vk::VertexAttr BOX_ATTRS[5] = {
    { 0, 0, VK_FORMAT_R32G32B32_SFLOAT,    0  },   // inPos (единичный куб)
    { 1, 1, VK_FORMAT_R32G32B32_SFLOAT,    0  },   // iPos
    { 2, 1, VK_FORMAT_R32G32B32_SFLOAT,    12 },   // iSize
    { 3, 1, VK_FORMAT_R8G8B8A8_UNORM,      24 },   // iColor
    { 4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 32 },   // iRot (кватернион)
};
// Числа выше обязаны совпадать с полями BoxInstance. Проверяет это
// компилятор, а не внимательность: разъехавшиеся руками смещения и
// были исходной ошибкой.
static_assert(offsetof(BoxInstance, pos)   ==  0);
static_assert(offsetof(BoxInstance, size)  == 12);
static_assert(offsetof(BoxInstance, colorGpu) == 24);
static_assert(offsetof(BoxInstance, rot)   == 32);
constexpr u32 BOX_BINDING_COUNT = 2;
constexpr u32 BOX_ATTR_COUNT    = 5;

/// Единичный куб: 24 вершины, по четыре на грань, в порядке
/// -Z, +Z, -X, +X, -Y, +Y. На нём рисуются капли, осколки и свечение
/// заклинаний (projectile.vert); существа и предметы — моделями.
struct CubeVertex { glm::vec3 pos; };
static_assert(sizeof(CubeVertex) == 12, "BOX_BINDINGS рассчитан на 12 байт");
extern const CubeVertex UNIT_CUBE_V[24];
extern const u32        UNIT_CUBE_I[36];

/// Конвейер полупрозрачного свечения на этом кубе: капли, снежинки,
/// осколки, вспышки, огоньки заклинаний. Смешивание, проверка глубины
/// без записи. Одно описание на игру (ProjectileRenderer) и на
/// tools/vkcheck — иначе инструмент проверял бы свой конвейер, а не
/// игровой.
vk::PipelineDesc glowPipelineDesc(VkRenderPass rp, VkDescriptorSetLayout layout,
                                  VkFormat depth);


} // namespace render
