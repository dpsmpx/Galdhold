/**
 * @file mesh_builder.h
 * @brief Рендер: меширование чанков, отсечение, инстансинг, камера.
 */
#pragma once
#include "../core/types.h"
#include "../world/chunk.h"
#include <vector>
#include <glm/glm.hpp>

namespace render {

/// Формат вершины террейна. Должен совпадать с kVoxelAttrs в
/// render_system.cpp и с входами shaders/voxel.vert.
///
/// Восемь байт вместо тридцати двух. Текстур у мира нет, значит нет
/// ни UV, ни координат тайла; позиция внутри чанка укладывается в
/// биты, а мировую даёт push-константа со смещением чанка. Для
/// террейна это самые горячие данные в игре, и вчетверо меньший
/// трафик по шине — самая дешёвая производительность, какая здесь
/// есть.
///
///   биты  0..5   x внутри чанка, 0..32
///   биты  6..13  y, 0..128
///   биты 14..19  z, 0..32
///   биты 20..22  индекс грани, 0..5
///   биты 23..24  затенение угла, 0..3
///   биты 25..27  открытость неба, 0..7
///   биты 28..29  класс крапчатости, 0..3
///   бит  30      верхняя грань воды: её цвет и прозрачность шейдер
///                берёт из CameraUbo::water (из реестра блоков), и
///                байты цвета вершины везут другое — r — толщу воды под
///                углом, a — течение
///   бит  31      свободен
///
/// В битах 28..31 лежали «размах крапчатости» и «подкрашивать по
/// местности» — оба сначала перестали читаться шейдером, а поле
/// осталось: мешер его собирал, вершинный шейдер распаковывал и
/// передавал дальше, и вся цепочка выглядела рабочей.
///
/// Крапчатость вернулась — и на этот раз её читают. Разница с тем,
/// что убирали, в одном: сюда едет НОМЕР КЛАССА материала, а сам
/// оттенок шейдер берёт из координат вокселя и зерна мира. То есть
/// значение в этих битах — свойство блока, а не его места, и для
/// одного материала оно всюду одинаково. Подкраски «по местности»,
/// от которой один и тот же блок травы выходил разным зелёным в
/// разных концах кадра, здесь по-прежнему нет: отклонение
/// РАВНОМЕРНО по миру и не зависит ни от биома, ни от высоты.
struct VoxelVertex {
    u32 packed;      // 4
    u8  r, g, b, a;  // 4 — цвет материала; у верхней грани воды r — толща, a — течение
};                   // = 8

/// Толща воды в байте r верхней грани воды: блоков × WATER_DEPTH_STEP,
/// до world::WATER_DEPTH_MAX. Шейдер делит обратно (voxel.frag).
constexpr u8 WATER_DEPTH_STEP = 25;
static_assert(world::WATER_DEPTH_MAX * WATER_DEPTH_STEP <= 255, "толща — в байте");

/// Documents the 8-bit flow payload used by top-water vertex alpha:
/// direction 0..7, speed 0..7, turbulence 0..3.
constexpr u8 WATER_FLOW_DIR_MASK = 0x07;
constexpr u8 WATER_FLOW_SPEED_MASK = 0x38;
constexpr u8 WATER_FLOW_TURB_MASK = 0xC0;


static_assert(sizeof(VoxelVertex) == 8, "VoxelVertex должен быть 8 байт");

/// Свет светильников у вершины — вторым потоком (ROADMAP 3.5.10): r, g,
/// b — корень из линейной яркости (world::CornerLight), шейдер возводит
/// в квадрат; a не читается. Отдельно от VoxelVertex, а не в ней: свет
/// есть у немногих квадов — у деревни, у лавы в пещере, — и вершина
/// остальных не растёт ни на байт. Свет едет только у освещённых квадов
/// (LitRange); прочие рисуются с общим буфером нулей (ChunkRenderer).
struct VoxelLight {
    u8 r, g, b, a;
};
static_assert(sizeof(VoxelLight) == 4, "VoxelLight — 4 байта");

/// Освещённые квады меша лежат подряд: в конце непрозрачной части и в
/// начале полупрозрачной. Индексы [firstIndex, endIndex) — их; поток
/// света (outLight) — только их вершины, первая — вершина firstVertex.
/// Рисуются они отдельным вызовом: вершины привязаны со сдвигом
/// firstVertex, а индексы сдвинуты назад на столько же (vertexOffset).
/// Пусто (firstIndex == endIndex) — света у меша нет. Замер vkcheck
/// 26 октября 2026 (225 чанков окрестности): свет есть у 211 чанков —
/// лава в пещерах почти в каждом, — но лишь у 23 % вершин; поток на
/// весь освещённый чанк стоил бы около 3,7 МБ к 8 МБ вершин, на
/// освещённые квады — 0,9.
struct LitRange {
    u32 firstIndex = 0, endIndex = 0;
    u32 firstVertex = 0;
    bool empty() const { return firstIndex == endIndex; }
};

/// Кусок вызова отрисовки меша: индексы [first, first + count) и со
/// своим потоком света или с буфером нулей.
struct LitPiece { u32 first = 0, count = 0; bool lit = false; };

/// Разбить индексы [first, first + count) на куски без света, со светом
/// и снова без (ChunkRenderer::drawMesh). Пустые куски не пишутся.
/// Возвращает, сколько записал: от 0 до 3.
inline u32 litPieces(u32 first, u32 count, const LitRange& r, LitPiece out[3]) {
    const u32 end = first + count;
    u32 n = 0;
    auto put = [&](u32 from, u32 to, bool lit) {
        if (to > from) out[n++] = { from, to - from, lit };
    };
    if (r.empty()) { put(first, end, false); return n; }
    const u32 a = r.firstIndex < first ? first : (r.firstIndex > end ? end : r.firstIndex);
    const u32 c = r.endIndex   < first ? first : (r.endIndex   > end ? end : r.endIndex);
    put(first, a, false);
    put(a, c, true);
    put(c, end, false);
    return n;
}

/// Индексы квада от его первой вершины — одни у всех квадов меша
/// чанка: разрез по диагонали выбирают порядком вершин (emitQuad), а не
/// индексами. Поэтому индексы всех чанков — один общий буфер
/// (ChunkRenderer), и меш в видеопамяти — одни вершины.
constexpr u32 QUAD_INDEX_PATTERN[6] = { 0, 1, 2, 0, 2, 3 };

/// Сборка упакованной позиции. Вынесена, чтобы тест проверял ровно
/// то же выражение, что и мешер.
constexpr u32 packVoxelPos(u32 x, u32 y, u32 z, u32 face,
                           u32 ao, u32 sky, u32 jitter = 0, bool waterTop = false) {
    return (x & 63u) | ((y & 255u) << 6) | ((z & 63u) << 14)
         | ((face & 7u) << 20) | ((ao & 3u) << 23)
         | ((sky & 7u) << 25) | ((jitter & 3u) << 28)
         | ((waterTop ? 1u : 0u) << 30);
}

/// Push-константа отрисовки чанка: мировое смещение его начала.
/// Позиции вершин локальные, мировые собираются в вершинном шейдере.
struct ChunkPush {
    glm::vec4 chunkOrigin;
};
static_assert(sizeof(ChunkPush) == 16, "push-константа должна быть 16 байт");

/// Нормали граней в порядке world::FACES: +X, -X, +Y, -Y, +Z, -Z.
/// Шейдер держит такую же таблицу — здесь она для CPU-проверок.
constexpr glm::ivec3 FACE_NORMAL[6] = {
    { 1, 0, 0}, {-1, 0, 0}, {0,  1, 0}, {0, -1, 0}, {0, 0,  1}, {0, 0, -1},
};

/// Порядок квадов: непрозрачные без света, непрозрачные со светом,
/// полупрозрачные со светом, полупрозрачные без. outLight — свет
/// вершин освещённых квадов по порядку (LitRange в outLit); пустой, если
/// света нет ни у одного квада.
void buildChunkVertices(const world::Chunk& chunk,
                        const std::vector<world::Quad>& quads,
                        std::vector<VoxelVertex>& outVerts,
                        std::vector<u32>& outIndices,
                        u32& outOpaqueIndices,
                        glm::vec3* outBlendCenter = nullptr,
                        std::vector<VoxelLight>* outLight = nullptr,
                        LitRange* outLit = nullptr);

} // namespace render
