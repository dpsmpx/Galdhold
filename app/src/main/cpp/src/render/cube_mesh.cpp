/**
 * @file cube_mesh.cpp
 * @brief Рендер: единичный куб для инстансов-коробок (BoxInstance).
 *
 * Отдельным файлом, а не внутри рендера мобов: куб нужен и тем, у кого
 * нет ни мира, ни реестра, — tools/vkcheck рисует на нём капли тем же
 * конвейером, что и игра.
 */
#include "box_instance.h"

namespace render {

// Единичный куб: 24 вершины, по четыре на грань, в порядке
// -Z, +Z, -X, +X, -Y, +Y. На нём рисуются капли, осколки и свечение
// заклинаний; существа и предметы — воксельными моделями.
const CubeVertex UNIT_CUBE_V[24] = {
    // -Z
    {{-0.5f,-0.5f,-0.5f}},{{ 0.5f,-0.5f,-0.5f}},{{ 0.5f, 0.5f,-0.5f}},{{-0.5f, 0.5f,-0.5f}},
    // +Z
    {{-0.5f,-0.5f, 0.5f}},{{ 0.5f,-0.5f, 0.5f}},{{ 0.5f, 0.5f, 0.5f}},{{-0.5f, 0.5f, 0.5f}},
    // -X
    {{-0.5f,-0.5f,-0.5f}},{{-0.5f, 0.5f,-0.5f}},{{-0.5f, 0.5f, 0.5f}},{{-0.5f,-0.5f, 0.5f}},
    // +X
    {{ 0.5f,-0.5f,-0.5f}},{{ 0.5f, 0.5f,-0.5f}},{{ 0.5f, 0.5f, 0.5f}},{{ 0.5f,-0.5f, 0.5f}},
    // -Y
    {{-0.5f,-0.5f,-0.5f}},{{ 0.5f,-0.5f,-0.5f}},{{ 0.5f,-0.5f, 0.5f}},{{-0.5f,-0.5f, 0.5f}},
    // +Y
    {{-0.5f, 0.5f,-0.5f}},{{ 0.5f, 0.5f,-0.5f}},{{ 0.5f, 0.5f, 0.5f}},{{-0.5f, 0.5f, 0.5f}},
};
// Все грани обходятся против часовой стрелки при взгляде СНАРУЖИ.
// Раньше -Z, -X и +Y были намотаны наоборот, и при отсечении
// задних граней половина каждого куба просвечивала насквозь.
const u32 UNIT_CUBE_I[36] = {
     0, 2, 1,   0, 3, 2,     // -Z
     4, 5, 6,   4, 6, 7,     // +Z
     8,10, 9,   8,11,10,     // -X
    12,13,14,  12,14,15,     // +X
    16,17,18,  16,18,19,     // -Y
    20,22,21,  20,23,22,     // +Y
};

vk::PipelineDesc glowPipelineDesc(VkRenderPass rp, VkDescriptorSetLayout layout,
                                  VkFormat depth)
{
    vk::PipelineDesc d{};
    d.renderPass   = rp;
    d.descLayout   = layout;
    d.vertName     = "shaders/projectile.vert.spv";
    d.fragName     = "shaders/projectile.frag.spv";
    d.depthFormat  = depth;
    d.cullMode     = VK_CULL_MODE_NONE;
    d.depthTest    = true;
    d.depthWrite   = false;
    d.blend        = true;
    d.bindings     = BOX_BINDINGS;
    d.bindingCount = BOX_BINDING_COUNT;
    d.attrs        = BOX_ATTRS;
    d.attrCount    = BOX_ATTR_COUNT;
    d.pushConstantSize  = sizeof(GlowPush);
    d.pushConstantStage = VK_SHADER_STAGE_FRAGMENT_BIT;
    return d;
}

} // namespace render
