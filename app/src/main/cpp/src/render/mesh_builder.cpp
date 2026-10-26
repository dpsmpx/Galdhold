/**
 * @file mesh_builder.cpp
 * @brief Рендер: меширование чанков, отсечение, инстансинг, камера.
 */
#include "mesh_builder.h"
#include "../world/block.h"

#include <algorithm>
#include <vector>

namespace render {

namespace {

// Порядок обхода вершин квада для каждой грани, чтобы лицевая
// сторона была CCW при взгляде снаружи. p0=origin, p1=+du,
// p2=+du+dv, p3=+dv.
constexpr u8 WINDING[6][4] = {
    {3, 0, 1, 2},  // +X
    {2, 1, 0, 3},  // -X
    {1, 0, 3, 2},  // +Y
    {2, 3, 0, 1},  // -Y
    {0, 1, 2, 3},  // +Z
    {3, 2, 1, 0},  // -Z
};

/// Полупрозрачна ли грань. Смотрим не на флаг блока, а на альфу
/// самого цвета: листва и лава помечены прозрачными, чтобы мешер не
/// склеивал их грани, но рисуются они непрозрачными — гонять их через
/// проход со смешиванием незачем.
inline bool faceIsBlended(const world::BlockDef& def) {
    return (def.color & 0xFFu) < 255u;
}

/// Выкладывает один квад: четыре вершины и шесть индексов.
void emitQuad(const world::Quad& q, const world::BlockDef& def,
              std::vector<VoxelVertex>& verts, std::vector<u32>& idx,
              std::vector<VoxelLight>* light, bool forceOpaque = false)
{
    const u32 rgba = def.color;   // один со всех сторон (ROADMAP 3.5.8)
    const u8 cr = (u8)(rgba >> 24), cg = (u8)(rgba >> 16);
    const u8 cb = (u8)(rgba >>  8);
    const bool waterTop = def.liquid == world::Liquid::Water && q.v0.face == 2 && !forceOpaque;
    // У верхней грани воды байты цвета везут своё (mesh_builder.h, бит
    // 30): a — течение, r — толща под углом; цвет и прозрачность воды
    // шейдер берёт из CameraUbo::water, и вершина остаётся в 8 байтах.
    const u8 ca = forceOpaque ? (u8)255
                              : (waterTop ? q.waterFlow : (u8)(rgba));

    const glm::vec3 corners[4] = {
        q.v0.pos,
        q.v0.pos + q.du,
        q.v0.pos + q.du + q.dv,
        q.v0.pos + q.dv,
    };

    const u32 base = (u32)verts.size();
    const u8* w    = WINDING[q.v0.face];

    // Разрез квада по диагонали. Если затенение углов несимметрично,
    // разрез выбирается по нему: диагональ — между углами с большей
    // суммой (затенение 3 — открытый угол, chunk.cpp, cornerAo), так
    // было и до общей таблицы индексов. Иначе интерполяция легла бы
    // поперёк квада по-разному на соседних гранях.
    //
    // Индексы при этом у каждого квада одни и те же — (0, 1, 2), (0, 2, 3)
    // от его первой вершины: другой разрез — это вершины, выложенные со
    // сдвигом на одну по кругу (те же треугольники, тот же обход). Так
    // индексы всех чанков — один общий буфер (QUAD_INDEX_PATTERN,
    // ChunkRenderer), и видеопамять под меш — одни вершины.
    const bool shift = q.ao[w[0]] + q.ao[w[2]] <= q.ao[w[1]] + q.ao[w[3]];
    for (int k = 0; k < 4; ++k) {
        const u8 c = w[(k + (shift ? 1 : 0)) & 3];
        const glm::vec3& p = corners[c];
        const u8 r = waterTop ? (u8)(std::min(q.waterDepth[c], world::WATER_DEPTH_MAX) *
                                     WATER_DEPTH_STEP)
                              : cr;
        verts.push_back({
            packVoxelPos((u32)p.x, (u32)p.y, (u32)p.z,
                         q.v0.face, q.ao[c], q.sky[c], def.colorJitter, waterTop),
            r, cg, cb, ca });
        if (light) {
            const u32 l = q.light[c];
            light->push_back({ (u8)l, (u8)(l >> 8), (u8)(l >> 16), 0 });
        }
    }
    for (const u32 i : QUAD_INDEX_PATTERN) idx.push_back(base + i);
}

} // namespace

void buildChunkVertices(const world::Chunk& chunk,
                        const std::vector<world::Quad>& quads,
                        std::vector<VoxelVertex>& outVerts,
                        std::vector<u32>& outIndices,
                        u32& outOpaqueIndices,
                        glm::vec3* outBlendCenter,
                        std::vector<VoxelLight>* outLight,
                        LitRange* outLit)
{
    (void)chunk;   // позиции локальные: смещение чанка добавляет шейдер
    // Прозрачное смешивается всегда: уровней детализации, на дальних
    // из которых вода рисовалась непрозрачной, больше нет.
    constexpr bool blendAllowed = true;
    if (outBlendCenter) *outBlendCenter = glm::vec3(0.f);
    outVerts.clear();
    outIndices.clear();
    outVerts.reserve(quads.size() * 4);
    outIndices.reserve(quads.size() * 6);
    if (outLight) outLight->clear();
    auto lit = [](const world::Quad& q) {
        return (q.light[0] | q.light[1] | q.light[2] | q.light[3]) != 0;
    };

    auto& reg = world::blocks();

    // Четыре прохода по одному списку: непрозрачное без света и со
    // светом, полупрозрачное со светом и без. Порядок в буфере и есть
    // порядок отрисовки; освещённые квады — подряд (LitRange): свет едет
    // только у них.
    for (int withLight = 0; withLight < 2; ++withLight) {
        if (withLight) {
            if (outLit) {
                outLit->firstIndex = (u32)outIndices.size();
                outLit->firstVertex = (u32)outVerts.size();
            }
        }
        for (const auto& q : quads) {
            if (lit(q) != (withLight != 0)) continue;
            const world::BlockDef& def = reg.get(q.v0.block);
            const bool blended = faceIsBlended(def);
            if (blended && blendAllowed) continue;
            emitQuad(q, def, outVerts, outIndices, withLight ? outLight : nullptr, blended);
        }
    }
    outOpaqueIndices = (u32)outIndices.size();
    if (outLit) outLit->endIndex = outOpaqueIndices;
    if (!blendAllowed) return;   // полупрозрачного хвоста на огрублённых нет

    glm::dvec3 blendSum(0.0);
    f64 blendArea = 0.0;
    for (int pass = 0; pass < 2; ++pass)
    for (const auto& q : quads) {
        // Сначала освещённые — они продолжают освещённый кусок.
        if (lit(q) != (pass == 0)) continue;
        const world::BlockDef& def = reg.get(q.v0.block);
        if (!faceIsBlended(def)) continue;
        emitQuad(q, def, outVerts, outIndices, pass == 0 ? outLight : nullptr);
        if (pass == 0 && outLit) outLit->endIndex = (u32)outIndices.size();
        // Взвешиваем площадью: слитый greedy-квад в сотню блоков
        // должен значить больше одинокого квада на краю пруда.
        const glm::vec3 c = q.v0.pos + (q.du + q.dv) * 0.5f;
        const f64 area = (f64)glm::length(glm::cross(q.du, q.dv));
        const f64 w = area > 0.0 ? area : 1.0;
        blendSum += glm::dvec3(c) * w;
        blendArea += w;
    }
    if (outBlendCenter && blendArea > 0.0)
        *outBlendCenter = glm::vec3(blendSum / blendArea);
}

} // namespace render
