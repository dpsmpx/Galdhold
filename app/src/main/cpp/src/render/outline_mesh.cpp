/**
 * @file outline_mesh.cpp
 * @brief Рендер: геометрия и цвета рамки блока под прицелом.
 */
#include "outline_mesh.h"
#include "mob_renderer.h"
#include <vector>

namespace render {

namespace {

/// Коробка из единичного куба (MOB_CUBE_V, ±0.5 по осям): по каждой
/// оси вершина получает угол `cornerOf(axis, v)` и сдвиг
/// `offsetOf(axis, v)`. Оба растут вместе с координатой вершины,
/// поэтому обход граней куба — наружу, против часовой стрелки —
/// переходит к коробке как есть.
template<typename Corner, typename Offset>
void emitBox(std::vector<OutlineVertex>& out, const glm::vec4& layer,
             Corner cornerOf, Offset offsetOf)
{
    for (u32 i = 0; i < 36; ++i) {
        const glm::vec3 v = MOB_CUBE_V[MOB_CUBE_I[i]].pos;
        OutlineVertex o;
        for (int a = 0; a < 3; ++a) {
            o.corner[a] = cornerOf(a, v[a]);
            o.offset[a] = offsetOf(a, v[a]);
        }
        o.layer = layer;
        out.push_back(o);
    }
}

/// Двенадцать рёбер толщиной `w`. Ребро вдоль оси `along` стоит на
/// углах (c1, c2) по двум другим осям.
void emitEdges(std::vector<OutlineVertex>& out, const glm::vec4& layer, f32 w) {
    const f32 e = OUTLINE_EXPAND;
    for (int along = 0; along < 3; ++along)
        for (int c1 = 0; c1 < 2; ++c1)
            for (int c2 = 0; c2 < 2; ++c2) {
                // Вдоль X — во всю длину с углами; прочие укорочены на
                // толщину и углы не накрывают.
                const f32 ends = along == 0 ? (e + w * 0.5f) : (e - w * 0.5f);
                int k = 0;
                int fixedCorner[3] = { 0, 0, 0 };
                for (int a = 0; a < 3; ++a)
                    if (a != along) fixedCorner[a] = (k++ == 0) ? c1 : c2;

                emitBox(out, layer,
                    [&](int a, f32 v) -> f32 {
                        if (a == along) return v > 0.f ? 1.f : 0.f;
                        return (f32)fixedCorner[a];
                    },
                    [&](int a, f32 v) -> f32 {
                        if (a == along) return v > 0.f ? ends : -ends;
                        const f32 side = fixedCorner[a] ? e : -e;
                        return side + v * w;
                    });
            }
}

} // namespace

void buildOutlineMesh(std::vector<OutlineVertex>& out) {
    out.clear();
    out.reserve(36 * 25);
    // Затемнение: весь куб чуть шире блока.
    emitBox(out, glm::vec4(0.f, 0.f, 1.f, 0.f),
            [](int, f32 v) -> f32 { return v > 0.f ? 1.f : 0.f; },
            [](int, f32 v) -> f32 {
                return v > 0.f ? OUTLINE_SHADE_EXPAND : -OUTLINE_SHADE_EXPAND;
            });
    emitEdges(out, glm::vec4(1.f, 0.f, 0.f, 0.f), OUTLINE_HALO_W);
    emitEdges(out, glm::vec4(0.f, 1.f, 0.f, 0.f), OUTLINE_CORE_W);
}

void outlineStyle(OutlineTarget& t, f32 progress, bool active, f32 refused, f32 pulse) {
    const glm::vec4 haloIdle{ 1.00f, 1.00f, 1.00f, 0.30f };
    const glm::vec4 coreIdle{ 0.04f, 0.05f, 0.07f, 0.88f };
    // Цвет акцента интерфейса (theme::Accent): удар по блоку и полоса
    // под прицелом — одно и то же, и цвет у них один.
    const glm::vec4 coreWork{ 0.95f, 0.70f, 0.24f, 0.95f };
    const glm::vec4 coreNo  { 0.86f, 0.24f, 0.22f, 0.95f };

    t.halo  = haloIdle;
    t.core  = coreIdle;
    t.shade = glm::vec4(0.f);

    if (progress > 0.f) {
        const f32 p = glm::clamp(progress, 0.f, 1.f);
        const glm::vec4 work = active ? coreWork
                                      : glm::mix(coreIdle, coreWork, 0.5f);
        t.core = work;
        // Стук — вспышкой светлее; ореол на стуке тоже вспыхивает.
        const f32 k = glm::clamp(pulse, 0.f, 1.f);
        t.core = glm::mix(t.core, glm::vec4(1.f, 0.93f, 0.72f, 1.f), k * 0.6f);
        t.halo.a = haloIdle.a + 0.25f * k;
        // Блок темнеет по мере набитого: трещин у вокселя нет, а
        // «уже почти» должно быть видно и без полосы под прицелом.
        t.shade = glm::vec4(0.06f, 0.04f, 0.02f, 0.08f + 0.42f * p);
    }
    if (refused > 0.f) {
        const f32 r = glm::clamp(refused, 0.f, 1.f);
        t.core   = glm::mix(t.core, coreNo, r);
        t.halo   = glm::mix(t.halo, glm::vec4(1.f, 0.62f, 0.60f, 0.40f), r);
    }
}

BlockOutlinePush outlinePush(const OutlineTarget& t) {
    BlockOutlinePush pc{};
    pc.pos   = glm::vec4(glm::vec3(t.min), 1.f);
    pc.size  = glm::vec4(glm::vec3(t.size), 0.f);
    pc.halo  = t.halo;
    pc.core  = t.core;
    pc.shade = t.shade;
    return pc;
}

vk::PipelineDesc outlinePipelineDesc(VkRenderPass rp, VkDescriptorSetLayout layout,
                                     VkFormat depth)
{
    vk::PipelineDesc d{};
    d.renderPass  = rp;
    d.descLayout  = layout;
    d.vertName    = "shaders/outline.vert.spv";
    d.fragName    = "shaders/outline.frag.spv";
    d.depthFormat = depth;
    // Бруски замкнуты и намотаны наружу: задние грани отсекаются, и
    // каждый пиксель ребра смешивается ровно раз.
    d.cullMode    = VK_CULL_MODE_BACK_BIT;
    d.depthTest   = true;
    d.depthWrite  = false;
    d.blend       = true;
    d.bindings     = OUTLINE_BINDINGS;
    d.bindingCount = 1;
    d.attrs        = OUTLINE_ATTRS;
    d.attrCount    = 3;
    d.pushConstantSize  = sizeof(BlockOutlinePush);
    d.pushConstantStage = VK_SHADER_STAGE_VERTEX_BIT;
    return d;
}

} // namespace render
