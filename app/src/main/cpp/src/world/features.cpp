/**
 * @file features.cpp
 * @brief Мир: чанки, процедурная генерация, биомы, структуры, цикл суток.
 */
// Генерация мира одинакова бит в бит на любой платформе (DECISIONS Р2):
// строгая плавающая точка — до всех включений (core/det_math.h).
#include "../core/det_math.h"
STRICT_FP_BEGIN
#include "features.h"
#include "dungeon.h"
#include "earthworks.h"
#include "interiors.h"
#include "building_plan.h"
#include "../debug/game_metrics.h"
#include "flora.h"
#include "slice.h"
#include "story_sites.h"
#include "../sim/keyed_random.h"
#include <array>
#include <memory>
#include "../core/log.h"
#include <cmath>
#include <algorithm>
#include <limits>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace world {
using namespace feat_util;

/// Половина ширины дороги. Три блока: по двое разойтись, но не
/// проспект. Объявлена здесь, потому что её спрашивают и укладка
/// дороги, и отказ сажать деревья на ней.
constexpr i32 ROAD_HALF = 1;

namespace {

/// Стоит ли на этом месте постройка или дорога.
///
/// Определение ниже, рядом с раскладкой структур: она объявлена
/// дальше по тексту, а нужна здесь.
bool structureBlocks(i32 wx, i32 wz, u64 seed, const TerrainGenerator* terrain);
bool roadBlocks(i32 wx, i32 wz, u64 seed, const TerrainGenerator* terrain);
bool castleBlocks(i32 wx, i32 wz, u64 seed, const TerrainGenerator* terrain);
} // namespace

static bool castleCandidate(i32 superX, i32 superZ, u64 worldSeed,
                            i32& outX, i32& outZ);

// ============================================================
// CAVES
// ============================================================
void applyCaves(Chunk& chunk, const FeatureContext& ctx) {
    Chunk::Draft& vox = chunk.draft();
    const auto& terrain = *ctx.terrain;
    const i32 baseX = chunk.coord.x * CHUNK_SIZE;
    const i32 baseZ = chunk.coord.z * CHUNK_SIZE;

    // Поле плотности сэмплируется на решётке с шагом STEP и линейно
    // интерполируется. Прямая проверка каждого вокселя стоила пяти
    // выборок шума на воксель — около 200 тысяч на чанк.
    constexpr i32 STEP = 4;
    constexpr i32 GX   = CHUNK_SIZE   / STEP + 1;   // 9
    constexpr i32 GY   = CHUNK_SIZE_Y / STEP + 1;   // 33
    constexpr i32 GZ   = CHUNK_SIZE   / STEP + 1;   // 9

    static thread_local std::vector<TerrainGenerator::CaveDensity> grid;
    grid.resize((usize)GX * GY * GZ);

    for (i32 gx = 0; gx < GX; ++gx)
        for (i32 gy = 0; gy < GY; ++gy)
            for (i32 gz = 0; gz < GZ; ++gz)
                grid[(gx * GY + gy) * GZ + gz] = terrain.caveDensity(
                    (f32)(baseX + gx * STEP),
                    (f32)(gy * STEP),
                    (f32)(baseZ + gz * STEP));

    auto at = [&](i32 gx, i32 gy, i32 gz) -> const TerrainGenerator::CaveDensity& {
        return grid[(gx * GY + gy) * GZ + gz];
    };

    for (i32 x = 0; x < CHUNK_SIZE; ++x) {
        const i32 gx = x / STEP;
        const f32 tx = (f32)(x % STEP) / (f32)STEP;

        for (i32 z = 0; z < CHUNK_SIZE; ++z) {
            const i32 wx = baseX + x, wz = baseZ + z;
            const i32 surface = ctx.columnAt(x, z, wx, wz).surface;
            const i32 gz = z / STEP;
            const f32 tz = (f32)(z % STEP) / (f32)STEP;

            // Карвим только ниже поверхности - 1
            for (i32 y = 2; y < surface - 1 && y < CHUNK_SIZE_Y; ++y) {
                const u16 cur = vox[chunkIndex(x, y, z)];
                if (cur == AIR || cur == BEDROCK || cur == WATER) continue;

                const i32 gy = y / STEP;
                const f32 ty = (f32)(y % STEP) / (f32)STEP;

                // Трилинейная интерполяция обоих полей плотности.
                TerrainGenerator::CaveDensity d{0.f, 0.f};
                for (i32 i = 0; i < 8; ++i) {
                    const i32 dx = i & 1, dy = (i >> 1) & 1, dz = (i >> 2) & 1;
                    const f32 w = (dx ? tx : 1.f - tx)
                                * (dy ? ty : 1.f - ty)
                                * (dz ? tz : 1.f - tz);
                    if (w <= 0.f) continue;
                    const auto& g = at(gx + dx, gy + dy, gz + dz);
                    d.tunnel += g.tunnel * w;
                    d.hall   += g.hall   * w;
                }

                if (TerrainGenerator::isCaveAt(d, y))
                    vox[chunkIndex(x, y, z)] = AIR;
            }
        }
    }
}

// ============================================================
// ORES
// ============================================================
void applyOres(Chunk& chunk, const FeatureContext& ctx) {
    Chunk::Draft& vox = chunk.draft();
    // Обходятся жилы, а не воксели. Прежде каждый воксель камня
    // спрашивал 27 соседних клеток (TerrainGenerator::oreAt): в горном
    // чанке это миллионы хэшей, и такой чанк генерировался втрое дольше
    // обычного.
    //
    // Ответ тот же, что у oreAt, до вокселя: там из перекрывшихся жил
    // побеждает клетка, меньшая по (y, z, x), — здесь жилы кладутся от
    // большей к меньшей, и меньшая ложится последней.
    using Vein = TerrainGenerator::OreVein;
    constexpr i32 C = TerrainGenerator::ORE_CELL;
    const auto& terrain = *ctx.terrain;
    const i32 baseX = chunk.coord.x * CHUNK_SIZE;
    const i32 baseZ = chunk.coord.z * CHUNK_SIZE;

    i32 top = 0;   // выше surface - 4 руда не кладётся
    for (i32 x = 0; x < CHUNK_SIZE; ++x)
        for (i32 z = 0; z < CHUNK_SIZE; ++z)
            top = std::max(top, ctx.columnAt(x, z, baseX + x, baseZ + z).surface - 4);
    const i32 cx0 = (baseX >> 2) - 1, cx1 = ((baseX + CHUNK_SIZE - 1) >> 2) + 1;
    const i32 cz0 = (baseZ >> 2) - 1, cz1 = ((baseZ + CHUNK_SIZE - 1) >> 2) + 1;
    const i32 cy1 = std::min(top, CHUNK_SIZE_Y - 1) / C + 1;

    // Колонка столбика клеток (oreColumn) — по разу на столбик: биом и
    // глубина жилы — по ней. Своя колонка чанка — из готовой карты,
    // чужая — тем же запросом, что у соседа.
    constexpr i32 SPAN = CHUNK_SIZE / C + 2;
    static thread_local TerrainGenerator::Column cols[SPAN][SPAN];
    for (i32 vcz = cz0; vcz <= cz1; ++vcz)
        for (i32 vcx = cx0; vcx <= cx1; ++vcx) {
            const i32 wx = vcx * C + C / 2, wz = vcz * C + C / 2;
            cols[vcz - cz0][vcx - cx0] = ctx.columnAt(wx - baseX, wz - baseZ, wx, wz);
        }

    for (i32 vcy = cy1; vcy >= -1; --vcy)
        for (i32 vcz = cz1; vcz >= cz0; --vcz)
            for (i32 vcx = cx1; vcx >= cx0; --vcx) {
                Vein v;
                if (!terrain.oreVeinAt(vcx, vcy, vcz, cols[vcz - cz0][vcx - cx0], v)) continue;
                const f32 r2 = v.radius * v.radius;
                const i32 x0 = std::max(0, (i32)std::floor(v.center.x - v.radius) - baseX);
                const i32 x1 = std::min(CHUNK_SIZE - 1, (i32)std::ceil(v.center.x + v.radius) - baseX);
                const i32 z0 = std::max(0, (i32)std::floor(v.center.z - v.radius) - baseZ);
                const i32 z1 = std::min(CHUNK_SIZE - 1, (i32)std::ceil(v.center.z + v.radius) - baseZ);
                const i32 y0 = std::max(2, (i32)std::floor(v.center.y - v.radius));
                const i32 y1 = std::min(CHUNK_SIZE_Y - 1, (i32)std::ceil(v.center.y + v.radius));
                for (i32 x = x0; x <= x1; ++x)
                    for (i32 z = z0; z <= z1; ++z) {
                        const i32 limit = ctx.columnAt(x, z, baseX + x, baseZ + z).surface - 3;
                        for (i32 y = y0; y <= y1 && y < limit; ++y) {
                            const glm::vec3 d = glm::vec3((f32)(baseX + x) + 0.5f, (f32)y + 0.5f,
                                                          (f32)(baseZ + z) + 0.5f) - v.center;
                            if (glm::dot(d, d) >= r2) continue;
                            // Камень до руд — или руда соседней жилы,
                            // легшая раньше: до этого шага руды нет.
                            u16& cur = vox[chunkIndex(x, y, z)];
                            if (cur == STONE || cur == IRON_ORE || cur == GOLD_ORE) cur = v.kind;
                        }
                    }
            }
}

// ============================================================
// LIQUIDS — вода и лава
// ============================================================
void applyLiquids(Chunk& chunk, const FeatureContext& ctx) {
    Chunk::Draft& vox = chunk.draft();
    const i32 baseX = chunk.coord.x * CHUNK_SIZE;
    const i32 baseZ = chunk.coord.z * CHUNK_SIZE;

    for (i32 x = 0; x < CHUNK_SIZE; ++x) {
        for (i32 z = 0; z < CHUNK_SIZE; ++z) {
            const i32 wx = baseX + x, wz = baseZ + z;
            const i32 surface = ctx.columnAt(x, z, wx, wz).surface;

            // Вода: от текущей поверхности до SEA_LEVEL
            for (i32 y = surface; y <= TerrainGenerator::SEA_LEVEL; ++y) {
                if (y >= CHUNK_SIZE_Y) break;
                u16 cur = vox[chunkIndex(x, y, z)];
                if (cur == AIR) vox[chunkIndex(x, y, z)] = WATER;
            }

            // Лава: ниже y=8, только в пустотах
            for (i32 y = 2; y <= 8; ++y) {
                u16 cur = vox[chunkIndex(x, y, z)];
                if (cur == AIR) vox[chunkIndex(x, y, z)] = LAVA;
            }
        }
    }
}

// ============================================================
// РЕКИ
//
// Гидрология уже разложила сегменты русел по чанкам, поэтому здесь
// нет ни обхода сетей, ни трассировки: берутся только отрезки,
// задевающие этот чанк, и каждая колонка решается один раз тем же
// Hydrology::evaluate, что отвечает на точечные запросы. Поэтому
// дерево соседнего чанка, спросившее про эту колонку, получит тот же
// ответ, что и генерация здесь.
// ============================================================

i32 FeatureContext::groundAt(i32 lx, i32 lz, i32 wx, i32 wz, bool* wetOut, bool* lavaOut) const {
    if (lavaOut) *lavaOut = false;
    if (ground && (u32)lx < (u32)CHUNK_SIZE && (u32)lz < (u32)CHUNK_SIZE) {
        const usize k = (usize)lx * CHUNK_SIZE + lz;
        if (wetOut) *wetOut = wet && wet[k] != 0;
        return ground[k];
    }
    // Чужая колонка — точечным запросом, по тем же правилам, что карта
    // applyRivers: «мокро» здесь — вода гидросети, коса и берег; море
    // генерация знает своим уровнем. Для всего мира тот же вопрос с
    // морем — TerrainGenerator::groundHeight.
    const TerrainGenerator::Column col = columnAt(lx, lz, wx, wz);
    const i32 raw = col.surface;
    if (lavaOut) *lavaOut = col.lavaTop > 0;
    // Кратер вулкана applyRivers не трогает — и здесь ответ тот же.
    if (col.lavaTop > 0) {
        if (wetOut) *wetOut = false;
        return raw;
    }
    const hydro::ColumnWater r = terrain->hydrology().column(wx, wz, raw);
    if (wetOut) *wetOut = r.waterTop >= 0 || r.bank || r.bar;
    return r.kind == hydro::ColumnWater::None ? raw : r.surface;
}

void applyRivers(Chunk& chunk, const FeatureContext& ctx,
                 i16* groundOut, u8* wetOut, u8* nearOut)
{
    Chunk::Draft& vox = chunk.draft();
    const i32 bx0 = chunk.coord.x * CHUNK_SIZE;
    const i32 bz0 = chunk.coord.z * CHUNK_SIZE;

    for (i32 lx = 0; lx < CHUNK_SIZE; ++lx)
        for (i32 lz = 0; lz < CHUNK_SIZE; ++lz) {
            const usize k = (usize)lx * CHUNK_SIZE + lz;
            groundOut[k] = (i16)ctx.columnAt(lx, lz, bx0 + lx, bz0 + lz).surface;
            wetOut[k] = 0;
            nearOut[k] = 0;
        }
    if (!ctx.terrain) return;

    static thread_local hydro::ChunkView view;
    ctx.terrain->hydrology().chunkView(chunk.coord.x, chunk.coord.z, view);
    // Без рек — всё равно море: зал под сушей у берега.
    if (view.empty()) {
        sealCavesAtWater(chunk, ctx, groundOut);
        return;
    }

    const BiomeField& field = ctx.terrain->field();

    // Сегменты — по блокам 8x8 колонок: большая река с притоками
    // задевает чанк сотней отрезков, а колонку — от силы десятком.
    constexpr i32 SUB = 8;
    static thread_local std::vector<hydro::ChunkView::Seg> subSegs[(CHUNK_SIZE / SUB) * (CHUNK_SIZE / SUB)];
    for (i32 sx = 0; sx < CHUNK_SIZE / SUB; ++sx)
        for (i32 sz = 0; sz < CHUNK_SIZE / SUB; ++sz) {
            auto& list = subSegs[sx * (CHUNK_SIZE / SUB) + sz];
            list.clear();
            const f32 x0 = (f32)(bx0 + sx * SUB) + 0.5f, x1 = x0 + (f32)(SUB - 1);
            const f32 z0 = (f32)(bz0 + sz * SUB) + 0.5f, z1 = z0 + (f32)(SUB - 1);
            for (const auto& sg : view.segs)
                if (sg.x0 <= x1 && sg.x1 >= x0 && sg.z0 <= z1 && sg.z1 >= z0)
                    list.push_back(sg);
        }

    for (i32 lx = 0; lx < CHUNK_SIZE; ++lx)
        for (i32 lz = 0; lz < CHUNK_SIZE; ++lz) {
            const usize k = (usize)lx * CHUNK_SIZE + lz;
            const i32 wx = bx0 + lx, wz = bz0 + lz;
            const TerrainGenerator::Column col = ctx.columnAt(lx, lz, wx, wz);
            // Кратер вулкана налит лавой: воды в нём не бывает.
            if (col.lavaTop > 0) continue;

            const i32 raw = col.surface;
            const auto& list = subSegs[(lx / SUB) * (CHUNK_SIZE / SUB) + lz / SUB];
            const hydro::ColumnWater r = hydro::Hydrology::evaluate(
                view, wx, wz, raw, list.data(), list.size());
            nearOut[k] = (u8)std::lround(std::clamp(r.near, 0.f, 1.f) * 255.f);

            // Вода сырит берег: у реки сухая трава зеленеет, у большой
            // реки зеленеет и пустыня — полосой вдоль воды, как у
            // настоящих рек в степи. Кромка рваная, по хэшу колонки.
            if (r.near > 0.25f && r.kind != hydro::ColumnWater::Channel &&
                r.kind != hydro::ColumnWater::Lake) {
                const i32 ty = (r.kind == hydro::ColumnWater::None ? raw : r.surface) - 1;
                if (ty >= 1 && ty < CHUNK_SIZE_Y) {
                    u16& top = vox[chunkIndex(lx, ty, lz)];
                    const f32 j = (f32)(feat_util::hashXZ(wx, wz, ctx.seed ^ 0x6EE9ull) & 0xFFu) / 255.f;
                    if (top == DRY_GRASS && r.near > 0.25f + j * 0.3f) top = GRASS;
                    else if (top == SAND && col.climate.biome == Desert &&
                             r.near > 0.5f + j * 0.3f) top = GRASS;
                }
            }
            if (r.kind == hydro::ColumnWater::None) continue;

            const BiomeDef& biome = field.def(col.climate.biome);
            const bool snowy = col.climate.biome == Mountains &&
                               r.surface > TerrainGenerator::SNOW_LINE;
            const bool sandy = r.bar ||
                               (r.bank && (r.flags & (hydro::SF_SAND_BANK |
                                                      hydro::SF_DELTA)));
            const bool rocky = r.bank && (r.flags & hydro::SF_STONE_BED);

            auto set = [&](i32 y, u16 id) {
                if ((u32)y < (u32)CHUNK_SIZE_Y)
                    vox[chunkIndex(lx, y, lz)] = id;
            };

            if (r.kind == hydro::ColumnWater::Ground) {
                const i32 s = std::clamp(r.surface, 2, CHUNK_SIZE_Y - 2);
                // Что лежало сверху до реки — выбор surfaceFor: сухая
                // трава, щебень, снег. Долина наследует его.
                const u16 was = (raw >= 1 && raw <= CHUNK_SIZE_Y)
                              ? vox[chunkIndex(lx, raw - 1, lz)] : biome.surfaceBlock;
                // Врезанная долина: выше новой поверхности — воздух.
                for (i32 y = s; y < raw; ++y) set(y, AIR);
                // Береговой вал, коса, край озера: подсыпаем землю.
                for (i32 y = raw; y < s - 1; ++y) set(y, DIRT);
                if (s != raw || sandy || rocky) {
                    u16 top = was;
                    if (sandy) top = SAND;
                    // Берег горного потока — галька, а не скала.
                    else if (rocky) top = GRAVEL;
                    else if (snowy) top = SNOW;
                    // Дно горной долины — луг: вода намыла почву, и
                    // долина читается зелёной лентой среди скал.
                    else if (col.climate.biome == Mountains) top = GRASS;
                    else if (top == AIR || top == WATER || top == LAVA) top = biome.surfaceBlock;
                    set(s - 1, top);
                }
                groundOut[k] = (i16)s;
                wetOut[k] = (r.bank || r.bar) ? 1 : 0;
                continue;
            }

            // Русло или озеро: дно, вода до зеркала, воздух над ним.
            const i32 top = std::clamp(r.waterTop, 2, CHUNK_SIZE_Y - 3);
            const i32 bed = std::clamp(r.surface, 1, top);
            for (i32 y = raw; y < bed - 1; ++y) set(y, DIRT);
            for (i32 y = bed; y <= top; ++y) set(y, WATER);
            for (i32 y = top + 1; y < raw; ++y) set(y, AIR);

            u16 floor = DIRT;
            if (r.kind == hydro::ColumnWater::Channel) {
                if (r.flags & hydro::SF_STONE_BED) floor = GRAVEL;
                else if (r.flags & (hydro::SF_SAND_BANK | hydro::SF_DELTA)) floor = SAND;
            } else if (top - bed <= 0) {
                floor = SAND;   // мелководье у берега озера
            }
            set(bed - 1, floor);

            if (r.frozen) {
                set(top, ICE);
            } else {
                chunk.waterFlow[k] = r.flow;
                chunk.waterFlowY[k] = (u8)(top + 1);
            }
            groundOut[k] = (i16)bed;
            wetOut[k] = 1;
        }

    sealCavesAtWater(chunk, ctx, groundOut);
}

namespace {

/// Вода в колонке (wx, wz) на высоте y по правилам генерации — для
/// колонки соседнего чанка, которой здесь нет в вокселях: море
/// (applyLiquids — от поверхности до уровня моря) и русло или озеро
/// гидросети (applyRivers — от дна до зеркала). Тот же точечный ответ
/// получает генерация любого чанка: решение у шва — одно.
struct WaterSpan {
    i32 lo = 1, hi = 0;          ///< вода — в [lo, hi]; пусто, если hi < lo
};
WaterSpan waterSpanAt(const TerrainGenerator& terrain, i32 wx, i32 wz) {
    WaterSpan w;
    const TerrainGenerator::Column col = terrain.column(wx, wz);
    if (col.lavaTop > 0) return w;
    const i32 raw = col.surface;
    const hydro::ColumnWater r = terrain.hydrology().column(wx, wz, raw);
    constexpr i32 SEA = TerrainGenerator::SEA_LEVEL;
    if (r.kind == hydro::ColumnWater::Channel || r.kind == hydro::ColumnWater::Lake) {
        const i32 top = std::clamp(r.waterTop, 2, CHUNK_SIZE_Y - 3);
        const i32 bed = std::clamp(r.surface, 1, top);
        w.lo = bed;
        w.hi = r.frozen ? top - 1 : top;
        // Над руслом в низине — море, налитое раньше рек.
        if (raw <= SEA && SEA > w.hi) w.hi = SEA;
        return w;
    }
    if (raw > SEA) return w;
    // Море; подсыпанный рекой берег (Ground) закрывает его низ.
    w.lo = r.kind == hydro::ColumnWater::Ground ? std::max(raw, r.surface) : raw;
    w.hi = SEA;
    return w;
}

} // namespace

void sealCavesAtWater(Chunk& chunk, const FeatureContext& ctx, const i16* ground) {
    // Вода не граничит сбоку с пустотой пещеры (аудит AA-готовности,
    // WGEN-004). Пещеры выгрызены раньше воды: ход, вышедший к руслу,
    // и зал под сушей у моря оставляли у воды пустоту — вода стояла
    // вертикальной стенкой над провалом и не текла никогда. Такую
    // пустоту — ниже земли своей колонки, рядом с водой на той же высоте,
    // на любой высоте и через шов чанка — заделываем: ниже уровня моря
    // камнем, выше — землёй. Решает чанк, которому принадлежит пустота; воду соседа
    // за швом он узнаёт точечным ответом генерации (waterSpanAt) — тем
    // же, что видит соседний чанк. Пустота над землёй — не пещера: у
    // водопада и порога вода и должна стоять уступом.
    if (!ctx.terrain) return;
    Chunk::Draft& vox = chunk.draft();
    const i32 bx0 = chunk.coord.x * CHUNK_SIZE;
    const i32 bz0 = chunk.coord.z * CHUNK_SIZE;
    // Вода соседей за швом — сторона за стороной (точечный ответ
    // гидросети держит вид одного чанка), колонка у каждой клетки края, —
    // и только та сторона, у края которой есть пустота ниже земли: чанк
    // вдали от пещер и воды не платит ни одного точечного вопроса.
    WaterSpan edge[4][CHUNK_SIZE];
    bool edgeReady[4] = { false, false, false, false };
    auto edgeSpan = [&](i32 d, i32 i) -> const WaterSpan& {
        if (!edgeReady[d]) {
            edgeReady[d] = true;
            for (i32 k = 0; k < CHUNK_SIZE; ++k)
                edge[d][k] = d == 0 ? waterSpanAt(*ctx.terrain, bx0 + CHUNK_SIZE, bz0 + k)   // +x
                           : d == 1 ? waterSpanAt(*ctx.terrain, bx0 - 1, bz0 + k)            // −x
                           : d == 2 ? waterSpanAt(*ctx.terrain, bx0 + k, bz0 + CHUNK_SIZE)   // +z
                                    : waterSpanAt(*ctx.terrain, bx0 + k, bz0 - 1);           // −z
        }
        return edge[d][i];
    };
    static const i32 DX[4] = { 1, -1, 0, 0 }, DZ[4] = { 0, 0, 1, -1 };
    for (i32 lx = 0; lx < CHUNK_SIZE; ++lx)
        for (i32 lz = 0; lz < CHUNK_SIZE; ++lz) {
            const i32 g = std::min<i32>(ground[(usize)lx * CHUNK_SIZE + lz], CHUNK_SIZE_Y - 1);
            for (i32 y = 1; y < g; ++y) {
                u16& here = vox[chunkIndex(lx, y, lz)];
                if (here != AIR) continue;
                for (i32 d = 0; d < 4; ++d) {
                    const i32 nx = lx + DX[d], nz = lz + DZ[d];
                    bool water = false;
                    if ((u32)nx < (u32)CHUNK_SIZE && (u32)nz < (u32)CHUNK_SIZE) {
                        water = vox[chunkIndex(nx, y, nz)] == WATER;
                    } else {
                        const WaterSpan& w = edgeSpan(d, d < 2 ? lz : lx);
                        water = y >= w.lo && y <= w.hi;
                    }
                    if (!water) continue;
                    // Ниже уровня моря — камень, выше — земля: материал по
                    // высоте, и у шва он тот же с обеих сторон.
                    here = y <= TerrainGenerator::SEA_LEVEL ? STONE : DIRT;
                    break;
                }
            }
        }
}

// ============================================================
// STRUCTURES — через super-chunk grid 8×8 чанков
// ============================================================
namespace structs {

constexpr i32 SUPER_CHUNKS = 8;                 // чанков на сторону
constexpr i32 SUPER_BLOCKS = SUPER_CHUNKS * CHUNK_SIZE;  // 256 блоков

// Типы структур
enum Kind : u8 {
    None,
    Village,
    Dungeon,
    Ruin,
    Altar,
    TreeDungeon,   ///< подземелье внутри исполинского дерева
    Watchtower,    ///< сторожевая башня — ориентир (ставит только срез)
};

// Описание структуры: AABB в блоках, тип, seed
struct Layout {
    Kind kind = None;
    glm::ivec3 minBlock{0};
    glm::ivec3 maxBlock{0};
    u32  seed = 0;
};

// Ячейки сетки, в которых начинается игра.
//
// Перебор точки появления идёт по области 100x100 вокруг начала
// координат, а сторона ячейки — 256 блоков. Значит область задевает
// ровно четыре ячейки: те, что сходятся углами в нуле.
bool isHomeCell(i32 sx, i32 sz) {
    return (sx == 0 || sx == -1) && (sz == 0 || sz == -1);
}

/// Полуширина следа постройки по роду: по ней лес обходит постройку,
/// а генератор чанка решает, задевает ли она чанк.
///
/// Подземелье — 72: от зала до колодца входа (dungeonEntrance) — до
/// шестидесяти блоков, и ход с комнатами и ветвями раскладки
/// (dungeonLayout) лежит в этом следе вместе с площадкой колодца —
/// проверка держит ±72 (testDungeonLayout). При прежних 56 дальние
/// комнаты обрезались границей чанка, до которого генератор их не
/// доносил.
///
/// Дерево-подземелье — 30: развилка ветви кончается не дальше двадцати
/// трёх блоков от оси, и куща листвы на ней — ещё до пяти
/// (stampTreeDungeon).
/// Башня — 8: при прежних 6 нижняя ступень крыльца (+7 по X) не
/// ложилась в чанк, чей край проходил между ними.
i32 halfOf(Kind k) {
    switch (k) {
        case Village:     return 48;
        case Dungeon:     return 72;
        case TreeDungeon: return 30;
        case Watchtower:  return WATCHTOWER_HALF;
        default:          return 12;
    }
}

Layout makeLayout(Kind kind, i32 cx, i32 cz, u32 seed) {
    Layout L;
    L.kind = kind;
    const i32 half = halfOf(kind);
    L.minBlock = { cx - half, 4, cz - half };
    L.maxBlock = { cx + half, 80, cz + half };
    L.seed = seed;
    return L;
}

// Детерминированно выбираем структуру для super-chunk (sx, sz).
Layout layoutFor(i32 sx, i32 sz, u64 worldSeed) {
    Layout L;
    u32 h = hashXZ(sx, sz, worldSeed ^ 0x517);
    // Расположение внутри super-chunk: смещение от 0..100, размер ≤156
    u32 sel = h & 0xFF;

    // ---- Срез у начала пути (slice.h) ----
    //
    // Ячейки среза решает не жребий, а раскладка по рельефу: что в
    // ячейке стоит и где. Место, которого срез не нашёл на суше,
    // остаётся пустым — жребию его не отдают. Логово постройкой не
    // считается (стен нет, только приметы у середины), его отдаёт lairAt.
    if (inSliceArea(sx, sz)) {
        const SlicePlan& plan = slicePlan(worldSeed);
        const SliceRole role = plan.roleOf(sx, sz);
        if (role != SliceRole::Count) {
            const SliceSite& site = plan.at(role);
            if (!site.exists) return L;
            switch (role) {
                case SliceRole::StartVillage:
                case SliceRole::NextVillage:
                    return makeLayout(Village, site.center.x, site.center.z, h);
                case SliceRole::Ruin:
                    return makeLayout(Ruin, site.center.x, site.center.z, h);
                case SliceRole::Watchtower:
                    return makeLayout(Watchtower, site.center.x, site.center.z, h);
                case SliceRole::Dungeon:
                    return makeLayout(Dungeon, site.center.x, site.center.z, h);
                default:
                    return L;
            }
        }
    }

    // ---- Начало пути ----
    //
    // Околица — ячейки вокруг нуля, где ищется точка появления, —
    // пуста. Подземелье, руина, алтарь и дерево-подземелье — места,
    // куда ХОДЯТ, а не места, где просыпаются: в каждом из них твари,
    // и стоят они ровно там, где игрок делает первые шаги. Ближняя
    // ячейка (0, 0) — стартовая деревня, её ставит срез выше.
    if (isHomeCell(sx, sz)) return L;
    // Ячейка Чёрного леса сюжета — замку: другой постройки в ней нет
    // (story_sites.h).
    if (const StoryBlight sb = storyBlight(worldSeed); sb.cell.x == sx && sb.cell.y == sz)
        return L;
    // 20% деревня, 15% руины, 25% подземелье, 8% алтарь,
    // 9% дерево-подземелье, иначе пусто.
    if (sel < 51)       L.kind = Village;
    else if (sel < 90)  L.kind = Ruin;
    else if (sel < 154) L.kind = Dungeon;
    else if (sel < 174) L.kind = Altar;
    else if (sel < 197) L.kind = TreeDungeon;
    else return L;

    i32 baseX = sx * SUPER_BLOCKS;
    i32 baseZ = sz * SUPER_BLOCKS;
    i32 ox = (i32)((h >> 8) & 0x3F);     // 0..63
    i32 oz = (i32)((h >> 14) & 0x3F);

    i32 cx = baseX + ox + 32;            // центр
    i32 cz = baseZ + oz + 32;
    return makeLayout(L.kind, cx, cz, h);
}

// --- Примитивы ---
void box(Chunk& c, i32 wx0, i32 wy0, i32 wz0, i32 wx1, i32 wy1, i32 wz1,
         u16 block, bool overwrite = false)
{
    if (wx0 > wx1) std::swap(wx0, wx1);
    if (wy0 > wy1) std::swap(wy0, wy1);
    if (wz0 > wz1) std::swap(wz0, wz1);
    for (i32 y = wy0; y <= wy1; ++y)
        for (i32 z = wz0; z <= wz1; ++z)
            for (i32 x = wx0; x <= wx1; ++x)
                putWorld(c, x, y, z, block, overwrite);
}

void hollowBox(Chunk& c, i32 wx0, i32 wy0, i32 wz0, i32 wx1, i32 wy1, i32 wz1,
               u16 wall, u16 air = AIR)
{
    for (i32 y = wy0; y <= wy1; ++y)
        for (i32 z = wz0; z <= wz1; ++z)
            for (i32 x = wx0; x <= wx1; ++x) {
                bool edge = (x == wx0 || x == wx1 || z == wz0 || z == wz1 || y == wy0 || y == wy1);
                putWorld(c, x, y, z, edge ? wall : air, edge);
            }
}

void cylinder(Chunk& c, i32 cx, i32 cz, i32 y, i32 radius, u16 block, bool overwrite = true) {
    for (i32 dx = -radius; dx <= radius; ++dx)
        for (i32 dz = -radius; dz <= radius; ++dz) {
            if (dx*dx + dz*dz > radius*radius) continue;
            putWorld(c, cx + dx, y, cz + dz, block, overwrite);
        }
}

// --- Простые структуры ---

// Здесь жили buildWell(), buildHouse() и buildVillage() — остатки
// более раннего подхода к деревням. Их никто не вызывал: настоящая
// расстановка идёт через stampStructure(). buildVillage() состоял из
// одних заглушек и (void)-приведений, а buildHouse() считал позицию
// двери как rng % (w - 2) — при ширине дома в два блока это деление
// на ноль, то есть падение генератора мира на живом устройстве.

} // namespace structs

namespace {

/// Лес не растёт сквозь постройки.
///
/// Деревья кладутся ПОСЛЕ структур, и с прежней плотностью в полтора
/// дерева на чанк это почти не встречалось. С семью — дуб вырастает
/// посреди деревенской мостовой, и дорожка под ним пропадает.
///
/// Запас в четыре блока: крона шире ствола, и дерево вплотную к стене
/// накрывает крышу.
///
/// С рельефом — то, что встало: подземелье — по его входу (dungeonAt
/// берёт одну из раскладок), руина и алтарь, которым не нашлось земли,
/// места не занимают. Без рельефа — по сетке, как прежде.
bool structureBlocks(i32 wx, i32 wz, u64 seed, const TerrainGenerator* terrain) {
    constexpr i32 MARGIN = 4;
    const i32 sx = (i32)std::floor((f32)wx / (f32)structs::SUPER_BLOCKS);
    const i32 sz = (i32)std::floor((f32)wz / (f32)structs::SUPER_BLOCKS);
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            const structs::Layout L = structs::layoutFor(sx + dx, sz + dz, seed);
            if (L.kind == structs::None) continue;
            // Подземелье — под землёй: наверху у него только сторожка
            // входа. Лес над залами растёт, иначе над каждым четвёртым
            // участком мира стояла бы проплешина в полторы сотни блоков.
            if (L.kind == structs::Dungeon) {
                const glm::ivec3 hall{ (L.minBlock.x + L.maxBlock.x) / 2, 0,
                                       (L.minBlock.z + L.maxBlock.z) / 2 };
                glm::ivec2 door = dungeonEntrance(hall, L.seed);
                if (terrain) {
                    const DungeonSite d = dungeonAt(sx + dx, sz + dz, seed, *terrain);
                    if (!d.exists) continue;
                    door = dungeonEntrance(d.center, d.seed);
                }
                // Сторожка (±WALL_R) с крыльцом до +7 по X.
                if (wx >= door.x - 4 - MARGIN && wx <= door.x + 7 + MARGIN &&
                    std::abs(wz - door.y) <= 4 + MARGIN)
                    return true;
                continue;
            }
            if (wx < L.minBlock.x - MARGIN || wx > L.maxBlock.x + MARGIN) continue;
            if (wz < L.minBlock.z - MARGIN || wz > L.maxBlock.z + MARGIN) continue;
            // Земля решается после рамки: точка в рамке — редкость.
            if (terrain && L.kind == structs::Ruin && !ruinAt(sx + dx, sz + dz, seed, terrain).exists)
                continue;
            if (terrain && L.kind == structs::Altar &&
                !altarGroundFits(*terrain, (L.minBlock.x + L.maxBlock.x) / 2, (L.minBlock.z + L.maxBlock.z) / 2))
                continue;
            return true;
        }
    return false;
}

/// Лес не растёт сквозь замок.
///
/// structureBlocks смотрит на сетку структур, а замка в ней нет: он
/// решается своим хэшем и биомом. Без отдельной проверки Чёрный лес
/// с его четырнадцатью деревьями на чанк зарастил бы двор насквозь.
bool castleBlocks(i32 wx, i32 wz, u64 seed, const TerrainGenerator* terrain) {
    constexpr i32 KEEP = CASTLE_HALF + 4;
    const i32 sc0x = (i32)std::floor((f32)wx / (f32)structs::SUPER_BLOCKS);
    const i32 sc0z = (i32)std::floor((f32)wz / (f32)structs::SUPER_BLOCKS);
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            // Сперва дешёвое: где замок стоял бы и близко ли это.
            // Дорогой вопрос «а Чёрный ли тут лес» задаётся только
            // тем ячейкам, чей замок и правда накрыл бы эту точку.
            i32 cx = 0, cz = 0;
            if (!castleCandidate(sc0x + dx, sc0z + dz, seed, cx, cz)) continue;
            // Замок может сместиться от кандидата (см. castleAt), но
            // не дальше CASTLE_SHIFT: дальше — точно не накроет.
            if (std::abs(wx - cx) > KEEP + CASTLE_SHIFT ||
                std::abs(wz - cz) > KEEP + CASTLE_SHIFT) continue;
            const CastleSite site = castleAt(sc0x + dx, sc0z + dz, seed, terrain);
            if (!site.exists) continue;
            if (std::abs(wx - site.center.x) <= KEEP && std::abs(wz - site.center.z) <= KEEP)
                return true;
        }
    return false;
}

} // namespace

bool buildingNear(i32 wx, i32 wz, u64 worldSeed, const TerrainGenerator* terrain) {
    return structureBlocks(wx, wz, worldSeed, terrain) || roadBlocks(wx, wz, worldSeed, terrain) ||
           castleBlocks(wx, wz, worldSeed, terrain);
}

namespace {

/// Лес не растёт на дороге.
///
/// Дорога кладётся ДО деревьев, и дуб, выросший посреди неё, дорогу
/// не только закрывает — он ещё и обрывает путь, по которому ходят
/// посыльные.
bool roadBlocks(i32 wx, i32 wz, u64 seed, const TerrainGenerator* terrain) {
    // Три блока от оси — полотно шириной в три плюс блок с каждой
    // стороны. Этого хватает и стволу, и кроне: над дорогой ветви
    // проходят уже выше человеческого роста.
    constexpr f32 KEEP = (f32)ROAD_HALF + 2.f;

    auto nearSegment = [&](const glm::ivec3& a, const glm::ivec3& b) {
        const f32 ax = (f32)a.x, az = (f32)a.z;
        const f32 vx = (f32)(b.x - a.x), vz = (f32)(b.z - a.z);
        const f32 len2 = vx * vx + vz * vz;
        if (len2 < 1e-3f) return false;
        f32 t = (((f32)wx - ax) * vx + ((f32)wz - az) * vz) / len2;
        if (t < 0.f) t = 0.f;
        if (t > 1.f) t = 1.f;
        const f32 dx = (f32)wx - (ax + vx * t);
        const f32 dz = (f32)wz - (az + vz * t);
        return dx * dx + dz * dz <= KEEP * KEEP;
    };

    static thread_local std::vector<RoadLink> roads;
    roads.clear();
    roadsNear(wx, wz, (i32)KEEP + 1, seed, terrain, roads);
    for (const RoadLink& r : roads)
        for (usize k = 1; k < r.path.size(); ++k)
            if (nearSegment({ r.path[k - 1].x, 0, r.path[k - 1].y }, { r.path[k].x, 0, r.path[k].y }))
                return true;
    return false;
}

} // namespace

// ============================================================
// Реальная реализация stampStructure — с доступом к terrain
// ============================================================
namespace {

/// Цоколь колодца — не глубже этого, блоков: дальше под ним уже не
/// ямка, а обрыв, и такого места деревня не берёт (VILLAGE_CORE).
constexpr i32 WELL_FOOTING_MAX = 12;

void stampWell(Chunk& c, i32 wx, i32 wz, i32 wy) {
    for (i32 dx = -2; dx <= 2; ++dx)
        for (i32 dz = -2; dz <= 2; ++dz) {
            bool ring = (std::abs(dx) == 2 || std::abs(dz) == 2);
            for (i32 dy = -1; dy <= 2; ++dy)
                putWorld(c, wx + dx, wy + dy, wz + dz, ring ? STONE : AIR, true);
            // Цоколь: под колодцем — камень до земли. Площадку ровняет
            // колонка рельефа, но край пещеры или уступа оставлял под
            // ним пустоту, и колодец висел (замечание автора 23 октября
            // 2026). Своя колонка — своему чанку: соседний кладёт свою.
            const i32 lx = wx + dx - c.coord.x * CHUNK_SIZE, lz = wz + dz - c.coord.z * CHUNK_SIZE;
            if (lx < 0 || lx >= CHUNK_SIZE || lz < 0 || lz >= CHUNK_SIZE) continue;
            for (i32 y = wy - 2; y >= std::max(0, wy - 1 - WELL_FOOTING_MAX); --y) {
                if (blocks().get(getWorld(c, wx + dx, y, wz + dz)).isSolid) break;
                putWorld(c, wx + dx, y, wz + dz, STONE, true);
            }
        }
    putWorld(c, wx, wy, wz, WATER, true);
    for (i32 k = 0; k < 4; ++k) {
        i32 dx = (k & 1) ? 2 : -2;
        i32 dz = (k & 2) ? 2 : -2;
        putWorld(c, wx + dx, wy + 3, wz + dz, WOOD, true);
    }
    for (i32 dx = -2; dx <= 2; ++dx)
        for (i32 dz = -2; dz <= 2; ++dz)
            putWorld(c, wx + dx, wy + 4, wz + dz, WOOD, true);
}

/// Из чего сложен дом. Не украшение: уклад деревни видно с порога
/// именно по материалу стены и кровли. Сам дом — план строения
/// (world::housePlan, building_plan.h): одна укладка в чанк на все виды
/// построек.
using HouseKit = VillageMaterials;

// ============================================================
// Утварь деревни
// ============================================================
//
// Без неё деревня — шесть домов и колодец на пустой траве. Вещи,
// которые ставят вокруг себя живущие люди, и делают место обжитым:
// поленница у стены, стог, грядка, забор, фонарь у дороги.

/// Положить блок на поверхность, не тронув уже построенное.
///
/// Дорожки и утварь кладутся ДО домов, но рельеф под деревней ровняют
/// сами дома. Поэтому пишем только туда, где сейчас земля или трава:
/// иначе дорожка прорежет стену, а стог встанет в комнате.
void putOnGround(Chunk& c, const FeatureContext& ctx, i32 wx, i32 wz, u16 block) {
    // reliefHeight — первый ВОЗДУШНЫЙ блок над землёй: на нём стоят,
    // а сама земля лежит на блок ниже. Дорожка, положенная на
    // reliefHeight, висела бы над травой.
    //
    // Чужие колонки отбрасываем сразу: писать туда всё равно нельзя,
    // а высота стоила бы запроса к рельефу. Своя берётся после рек:
    // дорожка спускается в долину, а у воды обрывается.
    const i32 lx = wx - c.coord.x * CHUNK_SIZE;
    const i32 lz = wz - c.coord.z * CHUNK_SIZE;
    if ((u32)lx >= (u32)CHUNK_SIZE || (u32)lz >= (u32)CHUNK_SIZE) return;
    const i32 y = ctx.groundAt(lx, lz, wx, wz) - 1;
    if (y < 1) return;
    const u16 cur = getWorld(c, wx, y, wz);
    // Земля, а не постройка: щебень, сухая трава и снег — тоже земля,
    // и дорога через перевал или степь не должна рваться на них.
    if (cur != GRASS && cur != DIRT && cur != SAND && cur != DRY_GRASS &&
        cur != GRAVEL && cur != SNOW) return;
    putWorld(c, wx, y, wz, block, true);
}

/// Клетки дорожки от точки до точки по порядку — прямая, шириной в
/// блок. Наискось — лесенкой: где шаг идёт по диагонали, берётся и
/// угловая клетка, иначе камни касались бы только углами и дорожка
/// читалась бы пунктиром. Одна на укладку и на раскладку деревни,
/// которая проверяет, проходима ли дорожка.
template <class Fn>
void forEachPathCell(i32 x0, i32 z0, i32 x1, i32 z1, Fn&& fn) {
    const i32 dx = x1 - x0, dz = z1 - z0;
    const i32 steps = std::max(std::abs(dx), std::abs(dz));
    if (steps <= 0) { fn(x0, z0); return; }
    i32 px = x0, pz = z0;
    for (i32 i = 0; i <= steps; ++i) {
        const i32 x = x0 + dx * i / steps;
        const i32 z = z0 + dz * i / steps;
        if (x != px && z != pz) fn(x, pz);
        fn(x, z);
        px = x;
        pz = z;
    }
}

/// Шаг наружу из двери — поперёк фасада.
glm::ivec2 doorOut(const VillagePlot& p) {
    return { p.face == Facing::NegX ? -1 : p.face == Facing::PosX ? 1 : 0,
             p.face == Facing::NegZ ? -1 : p.face == Facing::PosZ ? 1 : 0 };
}

/// Клеток дорожки от двери на уровне пола: клетка перед дверью (кайма
/// фундамента) и мощёная площадка в два ряда (housePlan).
constexpr u32 DOOR_FLAT_CELLS = 3;

/// Клетки дорожки от двери до улицы по порядку: клетка перед дверью,
/// площадка, ещё шаг прямо с неё — и лесенкой (forEachPathCell) к улице.
/// Прямо — потому что крыльцо и навес стоят на стойках по углам, а
/// площадку ровняет дом: дорожка наискось от порога упиралась бы в
/// стойку или шла по площадке не на своей высоте.
template <class Fn>
void forEachDoorPathCell(const VillagePlot& p, Fn&& fn) {
    const glm::ivec2 n = doorOut(p), d{ p.doorX, p.doorZ };
    for (i32 k = 0; k <= (i32)DOOR_FLAT_CELLS; ++k) fn(d.x + n.x * k, d.y + n.y * k);
    const glm::ivec2 s = d + n * (i32)DOOR_FLAT_CELLS;
    bool first = true;
    forEachPathCell(s.x, s.y, p.streetX, p.streetZ, [&](i32 x, i32 z) {
        if (first) { first = false; return; }
        fn(x, z);
    });
}

/// Дорожка от двери лесенкой: от площадки (на высоте пола `floorY`) до
/// полосы своей улицы шаг вверх или вниз — не больше блока. Где дорожка
/// входит в полосу (`onStreet(x, z, высота)` — да), она кончается: дальше
/// улица, и сходит дорожка на неё ровно на её высоте. Земля — после рек,
/// точечно: та же у любого чанка. Высота клетки — ближе всего к земле, но
/// так, чтобы и до пола, и до улицы хватило шагов; ниже — подсыпка
/// камнем, выше — выемка. Дверь, обращённая в гору, иначе выходила бы в
/// яму со стеной в рост. `cell(x, z, высота)` — для каждой клетки между
/// площадкой и улицей. Ложь — не выйдет: вода или лава на пути, улица не
/// встретилась или перепад больше, чем шагов.
template <class OnStreet, class Fn>
bool gradePath(const FeatureContext& ctx, const VillagePlot& p, i32 floorY, OnStreet&& onStreet, Fn&& cell) {
    glm::ivec2 c[48];
    u32 n = 0;
    forEachDoorPathCell(p, [&](i32 x, i32 z) {
        if (n < 48) c[n++] = { x, z };
    });
    // Где дорожка входит в полосу улицы.
    i32 endY = 0;
    u32 end = n;
    for (u32 k = DOOR_FLAT_CELLS; k < n && end == n; ++k)
        if (onStreet(c[k].x, c[k].y, endY)) end = k;
    if (end == n) return false;
    i32 g[48];
    for (u32 k = DOOR_FLAT_CELLS; k < end; ++k) {
        bool wet = false, lava = false;
        g[k] = ctx.groundAt(-1, -1, c[k].x, c[k].y, &wet, &lava);
        if (wet || lava) return false;
    }
    // От пола до улицы — (end - DOOR_FLAT_CELLS + 1) шагов.
    if (std::abs(endY - floorY) > (i32)(end - DOOR_FLAT_CELLS) + 1) return false;
    i32 prev = floorY;
    for (u32 k = DOOR_FLAT_CELLS; k < end; ++k) {
        const i32 left = (i32)(end - k);
        const i32 lo = std::max(prev - 1, endY - left), hi = std::min(prev + 1, endY + left);
        const i32 y = std::clamp(g[k], lo, hi);
        cell(c[k].x, c[k].y, y);
        prev = y;
    }
    return true;
}

/// Земля под утварью двора, фонарём и вывеской — после рек, как у дома
/// и дорожки (stampGradedCell): по высоте до рек у дома на дне речной
/// долины стог, поленница и фонарь висели в воздухе, а на береговом
/// валу уходили в землю (аудит AA-готовности, WSTR-002). Точечный
/// ответ — тот же, что у соседнего чанка; своя колонка — из карты
/// чанка (applyRivers), чужая — точечным. false — сыро, лава или вещь
/// дальше своего размера от чанка: утварь всей деревни штампуется в
/// каждом её чанке, и за той, что сюда не дотянется, гидросеть не
/// спрашивают.
bool yardGround(const Chunk& c, const FeatureContext& ctx, i32 wx, i32 wz, i32& base) {
    constexpr i32 REACH = 4;   // самая длинная утварь — коновязь в четыре клетки
    const i32 lx = wx - c.coord.x * CHUNK_SIZE, lz = wz - c.coord.z * CHUNK_SIZE;
    if (lx < -REACH || lz < -REACH || lx >= CHUNK_SIZE + REACH || lz >= CHUNK_SIZE + REACH) return false;
    bool wet = false, lava = false;
    base = ctx.groundAt(lx, lz, wx, wz, &wet, &lava);
    return !wet && !lava;
}

/// Поленница: дрова вдоль стены.
void stampWoodpile(Chunk& c, const FeatureContext& ctx, i32 wx, i32 wz, bool alongX) {
    i32 base = 0;
    if (!yardGround(c, ctx, wx, wz, base)) return;
    for (i32 i = 0; i < 3; ++i) {
        const i32 x = wx + (alongX ? i : 0);
        const i32 z = wz + (alongX ? 0 : i);
        for (i32 y = 0; y < 2; ++y)
            putWorld(c, x, base + y, z, WOOD, true);
    }
}

/// Стог соломы.
void stampHaystack(Chunk& c, const FeatureContext& ctx, i32 wx, i32 wz) {
    i32 base = 0;
    if (!yardGround(c, ctx, wx, wz, base)) return;
    for (i32 dx = 0; dx < 2; ++dx)
        for (i32 dz = 0; dz < 2; ++dz)
            for (i32 y = 0; y < 2; ++y)
                putWorld(c, wx + dx, base + y, wz + dz, THATCH, true);
    putWorld(c, wx, base + 2, wz, THATCH, true);
}

/// Грядка: вскопанная земля с всходами.
void stampGarden(Chunk& c, const FeatureContext& ctx, i32 wx, i32 wz, u32 rng) {
    for (i32 dx = 0; dx < 3; ++dx)
        for (i32 dz = 0; dz < 3; ++dz) {
            const i32 x = wx + dx, z = wz + dz;
            i32 air = 0;
            if (!yardGround(c, ctx, x, z, air)) continue;
            const i32 ground = air - 1;
            if (ground < 1) continue;
            const u16 cur = getWorld(c, x, ground, z);
            if (cur != GRASS && cur != DIRT && cur != SAND) continue;
            putWorld(c, x, ground, z, DIRT, true);
            // Всходы через клетку — сплошная зелень читается кустом.
            if (((u32)(dx + dz * 3) ^ rng) & 1) continue;
            putWorld(c, x, ground + 1, z, LEAVES, true);
        }
}

/// Сушильня охотника: две стойки и жердь над ними — три в ряд.
void stampDryingRack(Chunk& c, const FeatureContext& ctx, i32 wx, i32 wz, bool alongX) {
    for (i32 i = 0; i < 3; ++i) {
        const i32 x = wx + (alongX ? i : 0), z = wz + (alongX ? 0 : i);
        i32 base = 0;
        if (!yardGround(c, ctx, x, z, base)) continue;
        if (i != 1) for (i32 y = 0; y < 2; ++y) putWorld(c, x, base + y, z, WOOD, true);
        putWorld(c, x, base + 2, z, PLANK, true);
    }
}

/// Коновязь: две стойки по краям и перекладина между ними — четыре в
/// ряд, перекладина на высоте пояса.
void stampHitchingRail(Chunk& c, const FeatureContext& ctx, i32 wx, i32 wz, bool alongX) {
    for (i32 i = 0; i < 4; ++i) {
        const i32 x = wx + (alongX ? i : 0), z = wz + (alongX ? 0 : i);
        i32 base = 0;
        if (!yardGround(c, ctx, x, z, base)) continue;
        if (i == 0 || i == 3) putWorld(c, x, base, z, WOOD, true);
        putWorld(c, x, base + 1, z, i == 0 || i == 3 ? WOOD : PLANK, true);
    }
}

/// Столб и доска на кронштейне в сторону (ax, az); base — первый воздух
/// над землёй у столба. Вывеска лавки и указатель у дороги — одно.
void stampSignPostAt(Chunk& c, i32 wx, i32 base, i32 wz, i32 ax, i32 az) {
    for (i32 y = 0; y < 3; ++y) putWorld(c, wx, base + y, wz, WOOD, true);
    putWorld(c, wx + ax, base + 2, wz + az, PLANK, true);
    putWorld(c, wx + ax, base + 1, wz + az, PLANK, true);
}

/// Вывеска: столб и доска на кронштейне в сторону (ax, az) — видно с
/// улицы, что в доме лавка или таверна.
void stampSignPost(Chunk& c, const FeatureContext& ctx, i32 wx, i32 wz, i32 ax, i32 az) {
    i32 base = 0;
    if (yardGround(c, ctx, wx, wz, base)) stampSignPostAt(c, wx, base, wz, ax, az);
}

/// Фонарный столб.
void stampLampPost(Chunk& c, const FeatureContext& ctx, i32 wx, i32 wz) {
    i32 base = 0;
    if (!yardGround(c, ctx, wx, wz, base)) return;
    for (i32 y = 0; y < 3; ++y)
        putWorld(c, wx, base + y, wz, WOOD, true);
    putWorld(c, wx, base + 3, wz, LANTERN, true);
}

/// Изгородь: столбы через клетку, а не сплошная стена.
void stampFence(Chunk& c, const FeatureContext& ctx,
                i32 x0, i32 z0, i32 x1, i32 z1)
{
    const i32 dx = x1 - x0, dz = z1 - z0;
    const i32 steps = std::max(std::abs(dx), std::abs(dz));
    if (steps <= 0) return;
    for (i32 i = 0; i <= steps; ++i) {
        const i32 x = x0 + dx * i / steps;
        const i32 z = z0 + dz * i / steps;
        i32 base = 0;
        if (!yardGround(c, ctx, x, z, base)) continue;
        const u16 ground = getWorld(c, x, base - 1, z);
        if (ground != GRASS && ground != DIRT && ground != SAND) continue;
        // Столб стоит НА земле, а не висит над ней.
        putWorld(c, x, base, z, WOOD, true);
        if (i % 2 == 0) putWorld(c, x, base + 1, z, WOOD, true);
    }
}

/// Набор материалов и мерки раскладки деревни по укладу.
///
/// Всё, чем деревни отличаются друг от друга ВНЕШНЕ, собрано в одном
/// месте: разложи это по коду стройки — и добавить пятый уклад можно
/// будет только вычитав всю функцию.
struct VillagePlan {
    HouseKit kit;
    i32  plaza;         ///< полуширина площади у колодца: на ней не строят
    u32  streets;       ///< улиц от площади, вместе с дорогами к соседям
    bool square;        ///< свои улицы — по сторонам света, а не вразброс
    u32  gapJitter;     ///< проход между соседями шире на 0..маска блоков
    u32  setbackJitter; ///< дом отступает от улицы дальше на 0..маска
    i32  extraHouses;   ///< домов больше или меньше обычного
};

VillagePlan villagePlanFor(VillageStyle st) {
    const VillageMaterials kit = villageMaterialsOf(st);
    switch (st) {
        // Тесно: ремесленники жмутся к мастерским, улиц четыре — крестом,
        // дом к дому.
        case VillageStyle::Stonemason: return { kit, 8, 4, true,  0x1, 0x0,  2 };
        // Застава: крест улиц по сторонам света, строй без зазоров.
        case VillageStyle::Garrison:   return { kit, 8, 4, true,  0x0, 0x0,  0 };
        // Лесной хутор: улицы вразброс, дома поодаль и не в линию.
        case VillageStyle::Woodland:   return { kit, 9, 3, false, 0x7, 0x3, -1 };
        // Хлебная: три улицы, между дворами простор.
        default:                       return { kit, 9, 3, false, 0x3, 0x1,  0 };
    }
}

/// Станки деревни — блоками у колодца, как ставит свои игрок: у
/// блока-станка есть модель (world::collectBlockModels), открывают его
/// тем же взглядом, что станок игрока (Player::interactWith), и стоит
/// он ровно там, где деревня. Прежде станки ставил отдельный спавнер
/// сущностями без модели — невидимыми, да ещё по своему хэшу места
/// деревни, разошедшемуся с генератором.
///
/// Верстак, наковальня, алхимический стол и алтарь зачарования — по
/// углам площади у колодца, за его кольцом; в половине деревень —
/// второй верстак рядом с первым. Алтарь — тем же путём: блок с
/// моделью, открывают его взглядом, и он не ломается. На воде и у самой воды станок не ставится.
template <class OnRoad>
void stampCraftYard(Chunk& c, const FeatureContext& ctx, i32 cx, i32 cz, u32 seed,
                    OnRoad&& onRoad) {
    struct Spot { i32 dx, dz; u16 block; };
    const Spot spots[] = {
        {  4,  3, WORKBENCH },
        { -4, -3, ANVIL },
        {  3, -4, ALCHEMY_TABLE },
        { -3,  4, ENCHANT_ALTAR },
        {  3,  4, WORKBENCH },
    };
    const i32 n = ((seed >> 24) & 1u) ? 5 : 4;
    const i32 bx0 = c.coord.x * CHUNK_SIZE, bz0 = c.coord.z * CHUNK_SIZE;
    // Станок не встаёт на полотно дороги из деревни: такой переходит на
    // следующее свободное место вокруг колодца — восемь в пяти блоках от
    // него и восемь в семи. Четверти поворота мало: места первых
    // четырёх станков — повороты друг друга, а у деревни на перекрёстке
    // три-четыре дороги закрывают и ближнее кольцо целиком. Рядом с
    // дорогой станку стоять можно — нельзя на ней.
    static const glm::ivec2 RING[16] = {
        { 4, 3 }, { -4, -3 }, { 3, -4 }, { -3, 4 }, { 3, 4 }, { -3, -4 }, { 4, -3 }, { -4, 3 },
        { 6, 4 }, { -6, -4 }, { 4, -6 }, { -4, 6 }, { 4, 6 }, { -4, -6 }, { 6, -4 }, { -6, 4 },
    };
    glm::ivec2 at[5];
    for (i32 i = 0; i < n; ++i) {
        at[i] = { spots[i].dx, spots[i].dz };
        for (i32 k = 0; k < 16; ++k) {
            const glm::ivec2 d = RING[(i + k) % 16];
            bool busy = onRoad((f32)(cx + d.x), (f32)(cz + d.y), (f32)(cx + d.x) + 1.f,
                               (f32)(cz + d.y) + 1.f, (f32)ROAD_HALF);
            for (i32 j = 0; j < i && !busy; ++j) busy = at[j] == d;
            if (!busy) { at[i] = d; break; }
        }
    }
    for (i32 i = 0; i < n; ++i) {
        const i32 wx = cx + at[i].x, wz = cz + at[i].y;
        const i32 lx = wx - bx0, lz = wz - bz0;
        if ((u32)lx >= (u32)CHUNK_SIZE || (u32)lz >= (u32)CHUNK_SIZE) continue;
        bool wet = false;
        const i32 top = ctx.groundAt(lx, lz, wx, wz, &wet);
        if (wet || top < 1 || top >= CHUNK_SIZE_Y) continue;
        putWorld(c, wx, top, wz, spots[i].block, true);
    }
}

/// Задевает ли отрезок от a к b прямоугольник [x0, x1] x [z0, z1],
/// расширенный на m (отсечение Лианга — Барски).
bool segmentTouchesRect(glm::vec2 a, glm::vec2 b, f32 x0, f32 z0, f32 x1, f32 z1, f32 m) {
    const f32 d[2] = { b.x - a.x, b.y - a.y };
    f32 t0 = 0.f, t1 = 1.f;
    const f32 pk[4] = { -d[0], d[0], -d[1], d[1] };
    const f32 qk[4] = { a.x - (x0 - m), (x1 + m) - a.x, a.y - (z0 - m), (z1 + m) - a.y };
    for (u32 k = 0; k < 4; ++k) {
        if (std::fabs(pk[k]) < 1e-6f) {
            if (qk[k] < 0.f) return false;
            continue;
        }
        const f32 t = qk[k] / pk[k];
        if (pk[k] < 0.f) t0 = std::max(t0, t);
        else             t1 = std::min(t1, t);
        if (t0 > t1) return false;
    }
    return true;
}

/// Задний двор участка — сторона, противоположная двери: там дрова,
/// стог, грядка и изгородь (утварь в stampVillage). Угол двора; сам
/// двор — пять на пять блоков от него.
glm::ivec2 yardCorner(const VillagePlot& p) {
    const i32 backX = (p.face == Facing::NegX) ? p.x + p.w + 1
                    : (p.face == Facing::PosX) ? p.x - 3 : p.x;
    const i32 backZ = (p.face == Facing::NegZ) ? p.z + p.d + 1
                    : (p.face == Facing::PosZ) ? p.z - 3 : p.z;
    return { backX, backZ };
}

/// Ось улицы: клетки через блок от колодца, первая — за оголовком.
constexpr i32 STREET_FROM = 3;
constexpr i32 STREET_AXIS_MAX = 96;
/// Насколько улица-лесенка отходит от земли — подсыпкой или выемкой.
/// Дальше — это уже не улица, а насыпь или траншея: там она кончается.
constexpr i32 STREET_GRADE_MAX = 3;

/// Раскладка деревни: участки и улицы — одна на всех, кто спрашивает.
struct VillageLayout {
    VillagePlot plots[VILLAGE_PLOTS_MAX];
    VillageStreet streets[VILLAGE_STREETS_MAX];
    u32 n = 0, nStreets = 0;
    /// Улица лесенкой: направление и высота (на ней стоят) клеток оси
    /// STREET_FROM..len.
    glm::vec2 dir[VILLAGE_STREETS_MAX]{};
    i16 axisY[VILLAGE_STREETS_MAX][STREET_AXIS_MAX]{};
    i32 len[VILLAGE_STREETS_MAX]{};
};
const VillageLayout& villageLayout(const VillageSite& v, const TerrainGenerator& terrain, u64 worldSeed);

/// Клетка оси улицы `k`: от середины колодца шагом в блок по `dir`.
glm::ivec2 streetCell(i32 cx, i32 cz, glm::vec2 dir, i32 k) {
    return { (i32)std::floor((f32)cx + 0.5f + dir.x * (f32)k), (i32)std::floor((f32)cz + 0.5f + dir.y * (f32)k) };
}

/// Положить клетку мощёного хода ровно на высоту `y` (на ней стоят):
/// выше — воздух в рост и до прежней земли (выемка), под ногами камень,
/// под ним — камень до твёрдого (подсыпка). Ровно — потому что клетку
/// кладут и улица, и дорожка от двери, и высота у неё — последнего, а
/// не наибольшего из них.
void stampGradedCell(Chunk& c, const FeatureContext& ctx, i32 x, i32 z, i32 y) {
    const i32 lx = x - c.coord.x * CHUNK_SIZE, lz = z - c.coord.z * CHUNK_SIZE;
    if ((u32)lx >= (u32)CHUNK_SIZE || (u32)lz >= (u32)CHUNK_SIZE) return;
    bool wet = false;
    const i32 g = ctx.groundAt(lx, lz, x, z, &wet);
    if (wet || y < 2 || y + 2 >= CHUNK_SIZE_Y) return;
    if (y == g && getWorld(c, x, y, z) == AIR) { putOnGround(c, ctx, x, z, STONE); return; }
    for (i32 yy = y; yy < std::max(g, y + 2); ++yy) putWorld(c, x, yy, z, AIR, true);
    putWorld(c, x, y - 1, z, STONE, true);
    for (i32 yy = y - 2; yy >= std::max(1, y - 12); --yy) {
        const u16 b = getWorld(c, x, yy, z);
        if (blocks().isSolid(b)) break;
        putWorld(c, x, yy, z, STONE, true);
    }
}

/// Высота улицы `w` (на ней стоят) в клетке (x, z): высота её оси там,
/// куда клетка проецируется. Высота — функция клетки, а не ряда, которым
/// клетку кладут: ряды наискось и соседние улицы у колодца ложатся одна
/// на другую, и клетка от разных рядов получала бы разную высоту, а
/// соседние клетки — ступени в два-три блока. Сосед по стороне
/// проецируется не дальше чем на блок — и выше или ниже не больше чем на
/// блок.
i32 streetYAt(const VillageLayout& L, u32 w, i32 cx, i32 cz, i32 x, i32 z) {
    const f32 proj = ((f32)(x - cx)) * L.dir[w].x + ((f32)(z - cz)) * L.dir[w].y;
    const i32 k = std::clamp((i32)std::lround(proj), STREET_FROM, std::max(STREET_FROM, L.len[w]));
    return L.axisY[w][k];
}

/// Клетки улицы в три блока на участке оси k0..k1: клетки оси (наискось
/// — с угловой) и по ряду с боков поперёк той оси мира, вдоль которой
/// улица идёт больше. Одни на укладку и на дорожки, которые в неё входят.
template <class Fn>
void forEachStreetCell(i32 cx, i32 cz, glm::vec2 dir, i32 k0, i32 k1, Fn&& fn) {
    const bool alongX = std::fabs(dir.x) >= std::fabs(dir.y);
    auto row = [&](glm::ivec2 q) {
        for (i32 k = -ROAD_HALF; k <= ROAD_HALF; ++k) fn(q.x + (alongX ? 0 : k), q.y + (alongX ? k : 0));
    };
    k0 = std::max(k0, STREET_FROM);
    glm::ivec2 prev = streetCell(cx, cz, dir, k0);
    for (i32 k = k0; k <= k1; ++k) {
        const glm::ivec2 q = streetCell(cx, cz, dir, k);
        if (q.x != prev.x && q.y != prev.y) row({ q.x, prev.y });
        row(q);
        prev = q;
    }
}

/// Улица в три блока лесенкой (forEachStreetCell). Клетку, к которой
/// ближе ось другой улицы, кладёт та улица.
void stampGradedStreet(Chunk& c, const FeatureContext& ctx, i32 cx, i32 cz, const VillageLayout& L, u32 w) {
    const glm::vec2 dir = L.dir[w];
    auto mine = [&](i32 x, i32 z) {
        const f32 rx = (f32)(x - cx), rz = (f32)(z - cz);
        const f32 own = std::fabs(rx * dir.y - rz * dir.x);
        for (u32 o = 0; o < L.nStreets; ++o) {
            if (o == w || L.len[o] < STREET_FROM) continue;
            const f32 along = rx * L.dir[o].x + rz * L.dir[o].y;
            if (along < (f32)STREET_FROM - 1.5f || along > (f32)L.len[o] + 1.5f) continue;
            const f32 d = std::fabs(rx * L.dir[o].y - rz * L.dir[o].x);
            if (d < own || (d == own && o < w)) return false;
        }
        return true;
    };
    forEachStreetCell(cx, cz, dir, STREET_FROM, L.len[w], [&](i32 x, i32 z) {
        if (mine(x, z)) stampGradedCell(c, ctx, x, z, streetYAt(L, w, cx, cz, x, z));
    });
}

void stampVillage(Chunk& c, const FeatureContext& ctx, const structs::Layout& L) {
    const i32 cx = (L.minBlock.x + L.maxBlock.x) / 2;
    const i32 cz = (L.minBlock.z + L.maxBlock.z) / 2;
    const i32 wy = ctx.terrain->reliefHeight(cx, cz);

    const u32 h = L.seed;

    // Раскладка домов и улиц считается ОДИН раз и переиспользуется:
    // дорожки, утварь и сами дома обязаны знать одни и те же места. Её
    // же спрашивает поселение — в каком доме кто живёт (villagePlots).
    VillageSite site;
    site.exists = true;
    site.seed = h;
    site.style = villageStyleOf(h, *ctx.terrain, cx, cz);
    site.center = { cx, wy, cz };
    VillagePlot plots[VILLAGE_PLOTS_MAX];
    const i32 plotCount = (i32)villagePlots(site, *ctx.terrain, ctx.seed, plots);
    VillageStreet streets[VILLAGE_STREETS_MAX];
    const i32 streetCount = (i32)villageStreets(site, *ctx.terrain, ctx.seed, streets);

    // Дороги к соседям и свои улицы: фонарь и станок на них не встают.
    std::vector<glm::vec2> roadTo;
    {
        const i32 sx = (i32)std::floor((f32)cx / (f32)structs::SUPER_BLOCKS);
        const i32 sz = (i32)std::floor((f32)cz / (f32)structs::SUPER_BLOCKS);
        static thread_local std::vector<RoadLink> mine;
        mine.clear();
        roadsFrom(sx, sz, ctx.seed, ctx.terrain, mine);
        // Дорога выходит из деревни прямо до первого излома
        // (ROAD_BEND_FROM_WELL — за деревней).
        for (const RoadLink& r : mine) {
            const glm::ivec2 far = r.leaving({ sx, sz });
            roadTo.push_back({ (f32)far.x + 0.5f, (f32)far.y + 0.5f });
        }
        for (i32 k = 0; k < streetCount; ++k)
            if (!streets[k].road && (streets[k].toX != cx || streets[k].toZ != cz))
                roadTo.push_back({ (f32)streets[k].toX + 0.5f, (f32)streets[k].toZ + 0.5f });
    }
    const glm::vec2 well{ (f32)cx + 0.5f, (f32)cz + 0.5f };
    constexpr f32 ROAD_CLEAR = (f32)ROAD_HALF + 1.f;
    auto onRoad = [&](f32 x0, f32 z0, f32 x1, f32 z1, f32 margin) {
        for (const glm::vec2& to : roadTo)
            if (segmentTouchesRect(well, to, x0, z0, x1, z1, margin)) return true;
        return false;
    };

    // ---- Улицы и дорожки ----
    //
    // Кладутся ПЕРВЫМИ: дома и колодец ставятся поверх и всегда
    // выигрывают. Иначе дорожка прорезала бы порог. Камень дороги к
    // соседу кладёт applyRoads — деревня только строится вдоль неё.
    {
        const VillageLayout& lay = villageLayout(site, *ctx.terrain, ctx.seed);
        for (u32 k = 0; k < lay.nStreets; ++k)
            if (lay.len[k] >= STREET_FROM) stampGradedStreet(c, ctx, cx, cz, lay, k);
    }
    // От двери — сперва два шага прямо, по мощёной площадке перед ней
    // (housePlan): крыльцо и навес стоят на стойках по углам, и дорожка
    // наискось от порога упиралась бы в стойку. Дальше — к улице. Клетки
    // всех дорожек запоминаются: фонарь на них не встаёт.
    static thread_local std::vector<glm::ivec2> walk;
    walk.clear();
    const i32 bx0 = c.coord.x * CHUNK_SIZE, bz0 = c.coord.z * CHUNK_SIZE;
    for (i32 i = 0; i < plotCount; ++i) {
        const VillagePlot& p = plots[i];
        if (!p.built) continue;
        forEachDoorPathCell(p, [&](i32 x, i32 z) { walk.push_back({ x, z }); });
        // Лесенка — только у чанка, которого дорожка касается: высоты
        // её клеток — точечные запросы к рельефу.
        const glm::ivec2 o = glm::ivec2{ p.doorX, p.doorZ } + doorOut(p) * (i32)DOOR_FLAT_CELLS;
        if (std::max(o.x, p.streetX) < bx0 || std::min(o.x, p.streetX) >= bx0 + CHUNK_SIZE ||
            std::max(o.y, p.streetZ) < bz0 || std::min(o.y, p.streetZ) >= bz0 + CHUNK_SIZE)
            continue;
        const VillageLayout& lay = villageLayout(site, *ctx.terrain, ctx.seed);
        const u32 w = (u32)p.street;
        auto onStreet = [&](i32 x, i32 z, i32& y) {
            const i32 k = (i32)std::lround((f32)(x - cx) * lay.dir[w].x + (f32)(z - cz) * lay.dir[w].y);
            bool hit = false;
            forEachStreetCell(cx, cz, lay.dir[w], k - 2, std::min(k + 2, lay.len[w]),
                              [&](i32 sx2, i32 sz2) { hit = hit || (sx2 == x && sz2 == z); });
            if (hit) y = streetYAt(lay, w, cx, cz, x, z);
            return hit;
        };
        gradePath(ctx, p, houseFloorY(ctx, p.x, p.z, p.w, p.d), onStreet,
                  [&](i32 x, i32 z, i32 y) { stampGradedCell(c, ctx, x, z, y); });
    }

    // Кто в каком доме живёт, решает то же правило, по которому
    // поселение заводит жителей (world/interiors.h): по нему и двор, и
    // обстановка — у кузнеца инструмент, у знахаря травы, у старосты
    // книги, лишний дом — амбар.
    const i32 sx = (i32)std::floor((f32)cx / (f32)structs::SUPER_BLOCKS);
    const i32 sz = (i32)std::floor((f32)cz / (f32)structs::SUPER_BLOCKS);
    static thread_local std::vector<Household> roster;
    villageRoster(site, sx, sz, ctx.seed, roster);
    i32 owner[VILLAGE_PLOTS_MAX];
    houseOwners(site, (u32)plotCount, roster, owner);

    // ---- Утварь ----
    //
    // Двор — по хозяину и укладу (yardOf, 3.2.5 шаг 7): дрова у того,
    // кто топит и рубит, грядка и стог у того, кто растит, сушильня у
    // охотника, коновязь у стражи и таверны. Прежде утварь шла жребием,
    // и по двору не было видно, чей он.
    for (i32 i = 0; i < plotCount; ++i) {
        if (!plots[i].built) continue;
        const VillagePlot& p = plots[i];
        const u32 rng = hashXZ(p.x, p.z, L.seed ^ 0x9D7u);

        // Сторона двора, противоположная двери, — задняя.
        const glm::ivec2 back = yardCorner(p);
        const YardKit yard = yardOf(houseRole(roster, owner[i]), site.style, rng);
        for (u32 k = 0; k < yard.count; ++k) {
            const YardPiece& y = yard.pieces[k];
            const i32 wx = back.x + y.u, wz = back.y + y.v;
            // Утварь не ложится на дорожку от двери — ни свою, ни
            // соседскую: задний угол двора бывает у чужого крыльца, и
            // поленница перегораживала соседу путь к колодцу.
            if (yardOnWalk(y, wx, wz, walk)) continue;
            switch (y.item) {
                case YardItem::Garden:       stampGarden(c, ctx, wx, wz, rng >> 5); break;
                case YardItem::Haystack:     stampHaystack(c, ctx, wx, wz); break;
                case YardItem::Woodpile:     stampWoodpile(c, ctx, wx, wz, y.alongX); break;
                case YardItem::DryingRack:   stampDryingRack(c, ctx, wx, wz, y.alongX); break;
                case YardItem::HitchingRail: stampHitchingRail(c, ctx, wx, wz, y.alongX); break;
                case YardItem::Fence:
                    stampFence(c, ctx, wx, wz, wx + 4, wz);
                    stampFence(c, ctx, wx, wz, wx, wz + 4);
                    break;
            }
        }

        // Фонарь — у дорожки от двери к улице, сбоку от неё, первым
        // свободным местом от третьего шага: не на дорожке — ни своей,
        // ни соседской, — не на мощёной площадке и не под свесом кровли
        // (там он стоял бы в тени дома, ради которой его туда и не
        // ставят), не на улице и не на дороге.
        //
        // Через один двор, чтобы деревня не превратилась в
        // иллюминацию.
        glm::ivec2 mine[48];
        u32 nMine = 0;
        forEachDoorPathCell(p, [&](i32 x, i32 z) {
            if (nMine < 48) mine[nMine++] = { x, z };
        });
        auto freeSpot = [&](glm::ivec2 q) {
            for (const glm::ivec2& w : walk)
                if (w == q) return false;
            for (i32 j = 0; j < plotCount; ++j) {
                const VillagePlot& b = plots[j];
                if (b.built && q.x >= b.x - 3 && q.x <= b.x + b.w + 2 && q.y >= b.z - 3 && q.y <= b.z + b.d + 2)
                    return false;
            }
            return !onRoad((f32)q.x, (f32)q.y, (f32)q.x + 1.f, (f32)q.y + 1.f, ROAD_CLEAR);
        };
        static constexpr glm::ivec2 SIDES[4] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
        glm::ivec2 lamp{ INT32_MIN, INT32_MIN };
        if ((rng >> 7) & 1u) {
            bool lit = false;
            for (u32 k = DOOR_FLAT_CELLS + 1; k < nMine && !lit; ++k)
                for (const glm::ivec2 side : SIDES)
                    if (!lit && freeSpot(mine[k] + side)) {
                        lamp = mine[k] + side;
                        stampLampPost(c, ctx, lamp.x, lamp.y);
                        lit = true;
                    }
        }
        // Вывеска лавки и таверны — у дорожки ближе к улице, чтобы её
        // видел идущий мимо: столб сбоку от дорожки, доска — дальше от
        // неё, над землёй, а не над проходом. Место фонаря занято.
        if (yard.sign) {
            bool hung = false;
            for (u32 k = nMine; k-- > DOOR_FLAT_CELLS + 1 && !hung;)
                for (const glm::ivec2 side : SIDES) {
                    const glm::ivec2 post = mine[k] + side, board = post + side;
                    if (hung || post == lamp || board == lamp || !freeSpot(post) || !freeSpot(board)) continue;
                    stampSignPost(c, ctx, post.x, post.y, side.x, side.y);
                    hung = true;
                }
        }
    }

    // ---- Колодец и дома ----
    stampWell(c, cx, cz, wy);
    stampCraftYard(c, ctx, cx, cz, h, onRoad);
    for (i32 i = 0; i < plotCount; ++i) {
        if (!plots[i].built) continue;
        const VillageHouse house = villageHouse(ctx, site, sx, sz, plots[i], (u32)i, roster, owner);
        stampPlan(c, ctx, house.plan);
        // Каждая комната — своему назначению: у дома в два этажа внизу и
        // наверху разное (BuildingPlan::rooms).
        for (u32 r = 0; r < (u32)house.plan.rooms.size(); ++r)
            furnishRoom(c, house.plan.rooms[r].room, house.role, site.style, roomKey(house.key, r),
                        house.plan.rooms[r].use);
    }
}

} // namespace

namespace {

/// Прямоугольник клеток, границы включительно.
struct CellBox { i32 x0, z0, x1, z1; };

bool overlaps(const CellBox& a, const CellBox& b) {
    return !(a.x1 < b.x0 || b.x1 < a.x0 || a.z1 < b.z0 || b.z1 < a.z0);
}

/// Участок целиком: дом с каймой фундамента и задний двор.
CellBox lotOf(const VillagePlot& p) {
    const glm::ivec2 y = yardCorner(p);
    return { std::min(p.x - 1, y.x), std::min(p.z - 1, y.y),
             std::max(p.x + p.w, y.x + 4), std::max(p.z + p.d, y.y + 4) };
}

/// Угол между двумя направлениями, 0..π.
f32 angleGap(f32 a, f32 b) {
    constexpr f32 PI2 = 6.2831853f;
    const f32 d = std::fabs(a - b);
    return std::min(d, PI2 - d);
}

/// Склон под домом: перепад земли по углам каймы и середине, при
/// котором дом ещё садится на цоколь (housePlan) — выше это уже не
/// цоколь, а стена.
constexpr i32 HOUSE_SLOPE_MAX = 4;
/// Насколько пол дома выше или ниже колодца: деревня — на одном
/// месте, а не по уступам горы.
constexpr i32 HOUSE_RISE_MAX = 16;
/// Сколько мест у улиц пробует участок, прежде чем остаться без дома.
constexpr u32 PLOT_TRIES = 64;

void villageLayoutUncached(const VillageSite& v, const TerrainGenerator& terrain, u64 worldSeed,
                           VillageLayout& out) {
    constexpr f32 PI2 = 6.2831853f;
    const u32 h = v.seed;
    const i32 cx = v.center.x, cz = v.center.z;
    const VillagePlan plan = villagePlanFor(v.style);
    const i32 plotCount = (i32)villagePlotCount(v);
    // Деревня целиком — в своём следе (structs::halfOf): дальше него
    // генератор её не строит, и дом на краю вышел бы обрезанным.
    const i32 reach = structs::halfOf(structs::Village) - 2;
    const glm::vec2 well{ (f32)cx + 0.5f, (f32)cz + 0.5f };
    // Запас — полотно дороги (ROAD_HALF) и ещё блок: вплотную к
    // обочине тоже ничего не стоит.
    constexpr f32 ROAD_CLEAR = (f32)ROAD_HALF + 1.f;

    // ---- Улицы ----
    //
    // Первые — дороги к соседним деревням (roadsFrom, те же, что кладёт
    // applyRoads, и те, что начинаются у соседа, — они всё равно идут
    // через эту деревню): дорога входит в деревню улицей, и дома встают
    // вдоль неё. При кольце дом вставал на дорогу поперёк, и участок
    // приходилось бросать. Остальные улицы — в самые широкие промежутки
    // между проложенными: деревня растёт во все стороны, а не в одну.
    struct Way { f32 angle; glm::vec2 dir, end; bool road; };
    Way ways[VILLAGE_STREETS_MAX];
    u32 nWays = 0;
    std::vector<glm::vec2> roadEnds;
    {
        const i32 sx = (i32)std::floor((f32)cx / (f32)structs::SUPER_BLOCKS);
        const i32 sz = (i32)std::floor((f32)cz / (f32)structs::SUPER_BLOCKS);
        std::vector<RoadLink> mine;
        roadsFrom(sx, sz, worldSeed, &terrain, mine);
        for (const RoadLink& r : mine) {
            const glm::ivec2 far = r.leaving({ sx, sz });
            const glm::vec2 end{ (f32)far.x + 0.5f, (f32)far.y + 0.5f };
            roadEnds.push_back(end);
            f32 a = dmath::atan2(end.y - well.y, end.x - well.x);
            if (a < 0.f) a += PI2;
            // Две дороги почти в одну сторону — одна улица.
            bool same = false;
            for (u32 k = 0; k < nWays; ++k) same = same || angleGap(ways[k].angle, a) < 0.5f;
            if (!same && nWays < VILLAGE_STREETS_MAX)
                ways[nWays++] = { a, { dmath::cos(a), dmath::sin(a) }, end, true };
        }
    }
    // Улицы уклада, а за ними — запасные: на них строятся, только когда
    // у своих улиц места кончились (крутой склон, вода, край следа).
    // Запасная улица без домов не прокладывается и никому не мешает.
    const u32 nMain = std::min<u32>(VILLAGE_STREETS_MAX, std::max(nWays, plan.streets));
    while (nWays < VILLAGE_STREETS_MAX) {
        f32 a = 0.f;
        if (nWays == 0) {
            a = plan.square ? (f32)((h >> 3) & 3u) * (PI2 / 4.f)
                            : (f32)(h & 0xFFFFu) / 65536.f * PI2;
        } else {
            f32 sorted[VILLAGE_STREETS_MAX];
            for (u32 k = 0; k < nWays; ++k) sorted[k] = ways[k].angle;
            std::sort(sorted, sorted + nWays);
            f32 from = sorted[nWays - 1], gap = sorted[0] + PI2 - sorted[nWays - 1];
            for (u32 k = 1; k < nWays; ++k)
                if (sorted[k] - sorted[k - 1] > gap) { gap = sorted[k] - sorted[k - 1]; from = sorted[k - 1]; }
            a = from + gap * 0.5f;
            if (plan.square) {
                // По сторонам света, если эта сторона ещё свободна.
                const f32 snapped = std::round(a / (PI2 / 4.f)) * (PI2 / 4.f);
                bool free = true;
                for (u32 k = 0; k < nWays; ++k) free = free && angleGap(ways[k].angle, snapped) >= 0.5f;
                if (free) a = snapped;
            } else {
                // Не ровно посередине: улицы вразброс, а не звездой.
                const f32 j = (f32)((h >> (5 + nWays * 3)) & 7u) / 7.f - 0.5f;
                a += j * gap / 3.f;
            }
        }
        while (a >= PI2) a -= PI2;
        while (a < 0.f) a += PI2;
        const glm::vec2 dir{ dmath::cos(a), dmath::sin(a) };
        ways[nWays++] = { a, dir, well + dir * (f32)(2 * reach), false };
    }

    // ---- Участки ----
    //
    // Фронт застройки — сторона улицы: от края площади наружу. Участки
    // встают по очереди на фронты по кругу — деревня растёт по всем
    // улицам сразу, ближние к площади места занимаются первыми. Место
    // не подошло — фронт сдвигается дальше по улице.
    struct Front { u32 way; f32 side, t; };
    Front fronts[VILLAGE_STREETS_MAX * 2];
    u32 nFronts = 0;
    for (u32 side = 0; side < 2; ++side)          // улицы уклада — первыми
        for (u32 w = 0; w < nMain; ++w) fronts[nFronts++] = { w, side ? -1.f : 1.f, (f32)plan.plaza };
    const u32 nMainFronts = nFronts;
    for (u32 side = 0; side < 2; ++side)
        for (u32 w = nMain; w < nWays; ++w) fronts[nFronts++] = { w, side ? -1.f : 1.f, (f32)plan.plaza };
    f32 wayLen[VILLAGE_STREETS_MAX] = {};

    // Высоты — земля после рек (groundAt), точечно: долину, которую
    // прорезала река, генератор рельефа не видит, и дом на её склоне
    // висел бы над воздухом.
    const FeatureContext ctx{ &terrain, worldSeed };
    // Мокро — вода, берег, коса или кратер с лавой: там не строят и не
    // мостят.
    auto ground = [&](i32 x, i32 z, bool* wet = nullptr) {
        bool w = false, lava = false;
        const i32 g = ctx.groundAt(-1, -1, x, z, &w, &lava);
        if (wet) *wet = w || lava;
        return g;
    };
    const i32 wellY = ground(cx, cz);
    const CellBox plaza{ cx - plan.plaza, cz - plan.plaza, cx + plan.plaza, cz + plan.plaza };

    // Улица лесенкой от колодца до клетки оси `k`: шаг по высоте не
    // больше блока, от земли — не дальше STREET_GRADE_MAX, без воды.
    // Иначе от дома на её дальнем конце до колодца не дойти. Ось
    // меряется по требованию и запоминается; первая клетка — по земле.
    struct Axis { i32 known = 0, okTo = STREET_FROM - 1; bool broken = false; };
    Axis axes[VILLAGE_STREETS_MAX];
    auto streetReach = [&](u32 w, i32 need) {
        Axis& A = axes[w];
        need = std::min(STREET_AXIS_MAX - 1, need);
        if (A.known < STREET_FROM) A.known = STREET_FROM;
        while (!A.broken && A.known <= need) {
            const i32 k = A.known++;
            bool wet = false;
            const glm::ivec2 q = streetCell(cx, cz, ways[w].dir, k);
            const i32 g = ground(q.x, q.y, &wet);
            const i32 y = k == STREET_FROM ? g : std::clamp(g, out.axisY[w][k - 1] - 1, out.axisY[w][k - 1] + 1);
            if (wet || std::abs(y - g) > STREET_GRADE_MAX) { A.broken = true; break; }
            out.axisY[w][k] = (i16)y;
            A.okTo = k;
        }
        return A.okTo >= need;
    };

    // Общие постройки (таверна, склад, мастерская) — первыми: им
    // достаются ближние к площади места, и место у них есть всегда,
    // пока оно есть хоть у кого-то. Иначе таверна или склад оставались
    // без дома у каждой четвёртой деревни.
    i32 order[VILLAGE_PLOTS_MAX];
    i32 nOrder = 0;
    for (i32 pass = 0; pass < 2; ++pass)
        for (i32 i = 0; i < plotCount; ++i)
            if (isHall(hallAtPlot(v, (u32)plotCount, (u32)i)) == (pass == 0)) order[nOrder++] = i;
    for (i32 i = 0; i < plotCount; ++i) out.plots[i] = VillagePlot{};

    // Участок `i` (по очереди `q`) — на место у улицы. `fromStart` —
    // искать и в промежутках уже застроенных фронтов, от площади.
    auto placePlot = [&](i32 q, i32 i, bool fromStart) -> bool {
        VillagePlot& p = out.plots[i];
        p = VillagePlot{};
        // Общая постройка просторнее дома: в зале таверны — несколько
        // столов, на складе — ряды ящиков.
        const bool hall = isHall(hallAtPlot(v, (u32)plotCount, (u32)i));
        const i32 base = hall ? 7 : 5;
        p.w = base + (i32)((h >> i) & 3);
        p.d = base + (i32)((h >> (i + 3)) & 3);
        const u32 rng = h + (u32)i * 31u;
        const u32 jit = hashXZ(i, (i32)(h & 0x7FFFFFFFu), 0x57EE7ull);
        // От оси улицы до стены: полотно, полоса травы, площадка перед
        // дверью и порог.
        const f32 setback = (f32)(ROAD_HALF + 6) + (f32)(jit & plan.setbackJitter);
        // Между каймами соседей — проход не уже блока.
        const f32 gap = 3.f + (f32)((jit >> 4) & plan.gapJitter);

        // Место у фронта f: 1 — дом встал, 0 — не здесь, -1 — улица
        // кончилась, дальше след деревни.
        auto tryAt = [&](const Front& f) -> i32 {
            const Way& way = ways[f.way];
            const glm::vec2 u = way.dir, n{ -u.y, u.x };
            const f32 hx = 0.5f * (f32)p.w, hz = 0.5f * (f32)p.d;
            // Половина дома вдоль улицы и поперёк неё: улица бывает и
            // наискось, а дом стоит по осям мира.
            const f32 g = hx * std::fabs(u.x) + hz * std::fabs(u.y);
            const f32 e = hx * std::fabs(n.x) + hz * std::fabs(n.y);
            const glm::vec2 c = well + u * (f.t + g) + n * (f.side * (setback + e));
            if (std::max(std::fabs(c.x - well.x), std::fabs(c.y - well.y)) > (f32)reach) return -1;
            p.x = (i32)std::floor(c.x - hx + 0.5f);
            p.z = (i32)std::floor(c.y - hz + 0.5f);

            // Дом стоит к улице лицом: дверь в той стене, что смотрит на
            // неё прямее. Улица ровно наискось — к ней обращены две стены
            // поровну, и дверь — в той, что смотрит к колодцу. Перевес к
            // колодцу больше этого уводил дверь у дальних домов от улицы
            // за дом, на десяток блоков от неё.
            const glm::vec2 front = n * -f.side;
            static constexpr Facing FACES[4] = { Facing::NegX, Facing::PosX, Facing::NegZ, Facing::PosZ };
            static constexpr f32 AX[4][2] = { { -1.f, 0.f }, { 1.f, 0.f }, { 0.f, -1.f }, { 0.f, 1.f } };
            f32 best = -1e9f;
            for (u32 k = 0; k < 4; ++k) {
                const f32 score = AX[k][0] * front.x + AX[k][1] * front.y - 0.05f * (AX[k][0] * u.x + AX[k][1] * u.y);
                if (score > best) { best = score; p.face = FACES[k]; }
            }
            const i32 dX = p.x + 1 + (i32)(rng % (u32)(p.w > 2 ? p.w - 2 : 1));
            const i32 dZ = p.z + 1 + (i32)((rng >> 8) % (u32)(p.d > 2 ? p.d - 2 : 1));
            switch (p.face) {
                case Facing::NegZ: p.doorX = dX;           p.doorZ = p.z - 1;       break;
                case Facing::PosZ: p.doorX = dX;           p.doorZ = p.z + p.d;     break;
                case Facing::NegX: p.doorX = p.x - 1;      p.doorZ = dZ;            break;
                default:           p.doorX = p.x + p.w;    p.doorZ = dZ;            break;
            }
            // Дорожка от двери — на клетку оси улицы напротив неё.
            const i32 foot = std::max(STREET_FROM, (i32)std::lround(
                ((f32)p.doorX + 0.5f - well.x) * u.x + ((f32)p.doorZ + 0.5f - well.y) * u.y));
            const f32 along = (f32)foot;
            {
                const glm::ivec2 q = streetCell(cx, cz, u, foot);
                p.streetX = q.x;
                p.streetZ = q.y;
            }

            const CellBox lot = lotOf(p);
            if (lot.x0 < cx - reach || lot.x1 > cx + reach || lot.z0 < cz - reach || lot.z1 > cz + reach)
                return 0;
            // Площадь у колодца не застраивается: там станки и простор.
            if (overlaps(lot, plaza)) return 0;
            // Ни дом, ни двор не стоят на чужой улице или дороге. Своя
            // улица идёт перед фасадом, и отступ от неё задан выше.
            const f32 x0 = (f32)lot.x0, z0 = (f32)lot.z0, x1 = (f32)lot.x1 + 1.f, z1 = (f32)lot.z1 + 1.f;
            // Своя улица — там, докуда она уже застроена.
            for (u32 k = 0; k < nWays; ++k)
                if (k != f.way && !ways[k].road && wayLen[k] > 0.f &&
                    segmentTouchesRect(well, well + ways[k].dir * (wayLen[k] + 1.f), x0, z0, x1, z1, ROAD_CLEAR))
                    return 0;
            for (const glm::vec2& end : roadEnds)
                if (!(way.road && end == way.end) && segmentTouchesRect(well, end, x0, z0, x1, z1, ROAD_CLEAR))
                    return 0;
            // Соседи не налезают: дом ровняет землю и кладёт фундамент на
            // блок вокруг себя, за ним — двор. Иначе стены второго
            // затирали бы вещи первого и проход к ним.
            for (i32 j = 0; j < plotCount; ++j)
                if (j != i && out.plots[j].built && overlaps(lot, lotOf(out.plots[j]))) return 0;
            // И улица, дотянутая до этого дома, не идёт сквозь чужой
            // участок: она растёт вслед за домами.
            if (!way.road && along + 1.f > wayLen[f.way])
                for (i32 j = 0; j < plotCount; ++j) {
                    if (j == i || !out.plots[j].built) continue;
                    const CellBox o = lotOf(out.plots[j]);
                    if (segmentTouchesRect(well, well + u * (along + 1.f), (f32)o.x0, (f32)o.z0, (f32)o.x1 + 1.f,
                                           (f32)o.z1 + 1.f, (f32)ROAD_HALF + 0.5f))
                        return 0;
                }

            // ---- Рельеф ----
            //
            // Пол дома — по земле в его середине (housePlan): высокий
            // край срезается, под низким встаёт каменный цоколь. Круче
            // HOUSE_SLOPE_MAX это уже не цоколь, а стена в рост — место
            // ищется дальше по улице.
            const i32 mid = houseFloorY(ctx, p.x, p.z, p.w, p.d);
            if (std::abs(mid - wellY) > HOUSE_RISE_MAX) return 0;
            const i32 corner[4] = {
                ground(p.x - 1, p.z - 1),   ground(p.x + p.w, p.z - 1),
                ground(p.x - 1, p.z + p.d), ground(p.x + p.w, p.z + p.d),
            };
            for (const i32 y : corner)
                if (std::abs(y - mid) > HOUSE_SLOPE_MAX) return 0;

            // От двери до колодца — шагами в блок: дорожка от площадки
            // перед дверью (на уровне пола) идёт к улице лесенкой
            // (gradePath), а дальше — по улице. Перепад больше, чем
            // шагов до улицы, или вода на пути — место не годится.
            // Дорожка входит в полосу своей улицы — на её высоте, той же,
            // что положит укладка (streetYAt): по проекции клетки на ось.
            if (!streetReach(f.way, foot + 2)) return 0;
            p.street = (i32)f.way;
            auto onStreet = [&](i32 x, i32 z, i32& y) {
                const i32 k = (i32)std::lround((f32)(x - cx) * u.x + (f32)(z - cz) * u.y);
                bool hit = false;
                forEachStreetCell(cx, cz, u, k - 2, std::min(k + 2, foot + 2),
                                  [&](i32 sx2, i32 sz2) { hit = hit || (sx2 == x && sz2 == z); });
                if (hit) y = out.axisY[f.way][std::clamp(k, STREET_FROM, foot + 2)];
                return hit;
            };
            if (!gradePath(ctx, p, mid, onStreet, [](i32, i32, i32) {})) return 0;
            p.streetY = out.axisY[f.way][foot];

            // Деревня часто стоит у реки, и место может прийтись на
            // русло или озеро. Дом выравнивает землю под собой и засыпал
            // бы реку, поэтому на воде и у самой воды дом не ставится —
            // место ищется дальше. Решение берётся из гидросети, а не из
            // вокселей: его обязан одинаково принять каждый чанк, который
            // задевает деревня. Колонки спрашиваются точечно (контекст
            // без карты чанка) — и поселение, которое строит не чанк,
            // получает тот же ответ.
            //
            // Участок с отступом в блок обходится через колонку: сухая
            // полоса у воды — самое узкое, что бывает, — шире двух
            // блоков, и через неё шаг не перешагнёт. Последний ряд
            // берётся всегда.
            for (i32 dz = -1; dz <= p.d; dz += (dz + 2 >= p.d ? 1 : 2))
                for (i32 dx = -1; dx <= p.w; dx += (dx + 2 >= p.w ? 1 : 2)) {
                    bool wet = false;
                    (void)ground(p.x + dx, p.z + dz, &wet);
                    if (wet) return 0;
                }
            wayLen[f.way] = std::max(wayLen[f.way], along + 1.f);
            return 1;
        };

        // Место ищется по фронтам по кругу, от того, докуда фронт уже
        // застроен; не подошло — шаг дальше по улице. Неудача одного
        // участка фронт не двигает: меньшему дому место там ещё найдётся.
        auto placeOn = [&](u32 first, u32 count) {
            u32 tries = 0;
            for (u32 k = 0; k < count && !p.built && tries < PLOT_TRIES; ++k) {
                Front& f = fronts[first + ((u32)q + k + h % count) % count];
                Front probe = f;
                if (fromStart) probe.t = (f32)plan.plaza;
                while (!p.built && tries < PLOT_TRIES) {
                    ++tries;
                    const i32 r = tryAt(probe);
                    if (r < 0) break;
                    if (r > 0) {
                        p.built = true;
                        const glm::vec2 u = ways[f.way].dir;
                        f.t = std::max(f.t, probe.t + 2.f * (0.5f * (f32)p.w * std::fabs(u.x) +
                                                             0.5f * (f32)p.d * std::fabs(u.y)) + gap);
                    } else probe.t += 2.f;
                }
            }
        };
        placeOn(0, nMainFronts);
        if (!p.built && nFronts > nMainFronts) placeOn(nMainFronts, nFronts - nMainFronts);
        // Общей постройке не нашлось места — она скромнее, но стоит:
        // таверна и склад нужны деревне больше простора в них.
        for (i32 shrink = 0; shrink < 2 && !p.built && hall; ++shrink) {
            p.w = std::max(5, p.w - 2);
            p.d = std::max(5, p.d - 2);
            placeOn(0, nMainFronts);
            if (!p.built && nFronts > nMainFronts) placeOn(nMainFronts, nFronts - nMainFronts);
        }
        return p.built;
    };
    for (i32 q = 0; q < plotCount; ++q) placePlot(q, order[q], false);

    // Таверна или склад без места, а жилой дом стоит: общая постройка
    // деревне нужнее — её место освобождается, а жилой дом ищет себе
    // другое (не нашёл — живёт, как без дома). Освобождается последний
    // поставленный жилой дом, за ним — предпоследний, не больше четырёх.
    for (i32 q = 0; q < plotCount; ++q) {
        const i32 i = order[q];
        if (out.plots[i].built || !isHall(hallAtPlot(v, (u32)plotCount, (u32)i))) continue;
        i32 freed = 0;
        for (i32 r = plotCount - 1; r >= 0 && !out.plots[i].built && freed < 4; --r) {
            const i32 j = order[r];
            if (!out.plots[j].built || isHall(hallAtPlot(v, (u32)plotCount, (u32)j))) continue;
            ++freed;
            const VillagePlot keep = out.plots[j];
            out.plots[j].built = false;
            if (placePlot(q, i, true)) placePlot(r, j, true);
            else out.plots[j] = keep;
        }
    }
    out.n = (u32)plotCount;

    out.nStreets = nWays;
    for (u32 k = 0; k < nWays; ++k) {
        VillageStreet& s = out.streets[k];
        s.fromX = cx;
        s.fromZ = cz;
        s.road = ways[k].road;
        // Своя улица — до последней дорожки от двери; дорога — до соседа.
        // Лесенкой улица идёт до последней дорожки и у дороги.
        out.dir[k] = ways[k].dir;
        out.len[k] = wayLen[k] > 0.f ? std::min(axes[k].okTo, (i32)wayLen[k] + 2) : 0;
        const glm::vec2 to = s.road ? ways[k].end : well + ways[k].dir * wayLen[k];
        s.toX = (i32)std::floor(to.x);
        s.toZ = (i32)std::floor(to.y);
    }
}

/// Раскладка деревни из памяти потока: деревню задевают десятки
/// чанков, а у каждого места — до тридцати точечных запросов к
/// гидросети. Ключ — деревня, мир и зерно рельефа, как у villageAt.
/// Ссылка живёт до следующего вопроса о другой деревне.
const VillageLayout& villageLayout(const VillageSite& v, const TerrainGenerator& terrain, u64 worldSeed) {
    struct Memo {
        u64 worldSeed = 0, terrainSeed = 0;
        i32 cx = 0, cz = 0;
        u32 seed = 0;
        bool valid = false;
        VillageLayout layout;
    };
    static thread_local Memo memo[64];
    Memo& m = memo[hashXZ(v.center.x, v.center.z, 0x9107ull) & 63u];
    if (!(m.valid && m.cx == v.center.x && m.cz == v.center.z && m.seed == v.seed &&
          m.worldSeed == worldSeed && m.terrainSeed == terrain.seed())) {
        villageLayoutUncached(v, terrain, worldSeed, m.layout);
        m.cx = v.center.x; m.cz = v.center.z; m.seed = v.seed;
        m.worldSeed = worldSeed; m.terrainSeed = terrain.seed();
        m.valid = true;
    }
    return m.layout;
}

} // namespace

u32 villagePlotCount(const VillageSite& v) {
    if (!v.exists) return 0;
    // Дома жителей и общие постройки деревни (villageHalls).
    Household halls[VILLAGE_HALLS_MAX];
    const i32 count = std::max(4, 6 + (i32)(v.seed % 5) + villagePlanFor(v.style).extraHouses) +
                      (i32)villageHalls(v, halls);
    return (u32)std::min(count, (i32)VILLAGE_PLOTS_MAX);
}

u32 villagePlots(const VillageSite& v, const TerrainGenerator& terrain, u64 worldSeed,
                 VillagePlot out[VILLAGE_PLOTS_MAX]) {
    if (!v.exists) return 0;
    const VillageLayout& L = villageLayout(v, terrain, worldSeed);
    for (u32 i = 0; i < L.n; ++i) out[i] = L.plots[i];
    return L.n;
}

u32 villageStreets(const VillageSite& v, const TerrainGenerator& terrain, u64 worldSeed,
                   VillageStreet out[VILLAGE_STREETS_MAX]) {
    if (!v.exists) return 0;
    const VillageLayout& L = villageLayout(v, terrain, worldSeed);
    for (u32 i = 0; i < L.nStreets; ++i) out[i] = L.streets[i];
    return L.nStreets;
}

// ============================================================
// Подземелье: коридор с комнатами и спуск к нему
// ============================================================
void dungeonCorridor(u32 seed, f32& dx, f32& dz, i32& length) {
    const f32 angle = (f32)(seed & 0xFFFF) / 65535.f * 6.28318f;
    dx = dmath::cos(angle);
    dz = dmath::sin(angle);
    length = 40 + (i32)(seed % 20);
}

namespace dungeon {

/// Лестница спуска — по квадратному кольцу радиусом 3 вокруг
/// сплошного столба: соседние ступени — соседи по стороне, иначе тело
/// шириной 0.8 между ними не проходит. Стена колодца — радиус 4.
constexpr i32 STAIR_R  = 3;
constexpr i32 RING_LEN = 8 * STAIR_R;
constexpr i32 WALL_R   = 4;

inline void ringCell(i32 k, i32& dx, i32& dz) {
    const i32 R = STAIR_R, side = 2 * R;
    k = ((k % RING_LEN) + RING_LEN) % RING_LEN;
    if      (k < side)     { dx =  R;                dz = -R + k; }
    else if (k < 2 * side) { dx =  R - (k - side);   dz =  R; }
    else if (k < 3 * side) { dx = -R;                dz =  R - (k - 2 * side); }
    else                   { dx = -R + (k - 3 * side); dz = -R; }
}

/// Коридор из зала: world::dungeonCorridor.
inline void corridor(u32 seed, f32& dx, f32& dz, i32& length) {
    dungeonCorridor(seed, dx, dz, length);
}

} // namespace dungeon

/// Крыльцо перед дверью в стене +X (проход — клетки z = −3 и −2 от
/// середины): две ступени вниз от порога, расчищенные сверху. Земля
/// у двери бывает и на три блока ниже порога, а шагнуть вверх можно
/// только на один — без крыльца в дверь с низкой стороны не войти.
/// threshold — уровень, на котором стоят в двери (первый воздух).
static void porchPlan(BuildingPlan& p, i32 cx, i32 cz, i32 threshold) {
    // Две ступени: у двери (ox 5–6) — на блок ниже порога, дальше — на два.
    for (i32 step = 0; step < 2; ++step) {
        const i32 xa = cx + (step == 0 ? 5 : 7), xb = cx + (step == 0 ? 6 : 7);
        const i32 floor = threshold - 1 - step;   // верх ступени
        p.fill({ xa, floor - 4, cz - 3 }, { xb, floor, cz - 2 }, STONE);
        p.fill({ xa, floor + 1, cz - 3 }, { xb, floor + 3, cz - 2 }, AIR);
    }
}

glm::ivec2 dungeonEntrance(const glm::ivec3& hall, u32 seed) {
    f32 dx, dz;
    i32 length;
    dungeon::corridor(seed, dx, dz, length);
    // За концом коридора на три блока: площадка внизу колодца
    // (радиус WALL_R) заходит на последний шаг коридора и соединяется
    // с ним.
    const f32 reach = (f32)(length + 3);
    return { hall.x + (i32)std::lround(dx * reach), hall.z + (i32)std::lround(dz * reach) };
}

/// Подход к двери (стена +X, проход z = −3…−2): за крыльцом земля
/// не выше порога на два блока и не ниже на три — крыльцо поднимает
/// на две ступени, а шагнуть можно на одну.
///
/// Эти правила места — по природной земле (earthworks.h): их
/// спрашивает и срез у начала пути, пока раскладывает деревни, а
/// правленая земля спрашивала бы о деревнях его самого.
static bool approachFits(const TerrainGenerator& terrain, i32 x, i32 z, i32 g) {
    for (i32 ox = 6; ox <= 9; ++ox) {
        const i32 h = terrain.naturalSurfaceHeight(x + ox, z - 3);
        if (h > g + 2 || h < g - 3) return false;
    }
    return true;
}

namespace {
/// Суша: выше моря, не в озере и не в русле гидросети и не в долине,
/// которую река срезала ниже природной земли больше чем на блок, — то
/// же, что не пускает ядро деревни (villagePadFit). Только по уровню
/// моря озёра и реки выше него проходили бы за сушу, а без долины
/// строение вставало на прежнюю высоту над врезкой (аудит
/// AA-готовности, WSTR-001): стены висели над склоном, камера клада
/// торчала из него коробом. `g` — природная высота (naturalSurfaceHeight).
bool dryGround(const TerrainGenerator& terrain, i32 x, i32 z, i32 g) {
    if (g < TerrainGenerator::SEA_LEVEL + 2) return false;
    const hydro::ColumnWater w = terrain.hydrology().column(x, z, g);
    return w.waterTop < 0 && w.surface >= g - 1;
}
} // namespace

bool dungeonEntranceFits(const TerrainGenerator& terrain, i32 x, i32 z) {
    // Суша — и не в реке (dryGround): вход, пришедшийся в русло выше
    // моря, прорезал бы его сухой канавой подхода.
    const i32 g = terrain.naturalSurfaceHeight(x, z);
    if (!dryGround(terrain, x, z, g)) return false;
    using dungeon::WALL_R;
    static const i32 C[4][2] = { { WALL_R, WALL_R }, { WALL_R, -WALL_R },
                                 { -WALL_R, WALL_R }, { -WALL_R, -WALL_R } };
    for (const auto& q : C) {
        const i32 h = terrain.naturalSurfaceHeight(x + q[0], z + q[1]);
        if (std::abs(h - g) > 3 || !dryGround(terrain, x + q[0], z + q[1], h)) return false;
    }
    return approachFits(terrain, x, z, g) && sitePadGroundFits(terrain, x, z, g);
}

bool ruinGroundFits(const TerrainGenerator& terrain, i32 x, i32 z) {
    constexpr i32 REACH = 7, SLOPE = 4;
    const i32 g = terrain.naturalSurfaceHeight(x, z);
    if (!dryGround(terrain, x, z, g)) return false;
    static const i32 C[4][2] = { { REACH, 0 }, { -REACH, 0 }, { 0, REACH }, { 0, -REACH } };
    for (const auto& q : C) {
        const i32 h = terrain.naturalSurfaceHeight(x + q[0], z + q[1]);
        if (std::abs(h - g) > SLOPE || !dryGround(terrain, x + q[0], z + q[1], h)) return false;
    }
    // Углы — тоже не в воде и не над долиной (WSTR-001): русло, прошедшее
    // наискось мимо середин сторон, оставляло угол руины над врезкой.
    // Уклон по углам не меряется — руина и на склоне руина.
    static const i32 D[4][2] = { { REACH, REACH }, { REACH, -REACH }, { -REACH, REACH }, { -REACH, -REACH } };
    for (const auto& q : D)
        if (!dryGround(terrain, x + q[0], z + q[1], terrain.naturalSurfaceHeight(x + q[0], z + q[1]))) return false;
    return true;
}

bool altarGroundFits(const TerrainGenerator& terrain, i32 x, i32 z) {
    const i32 g = terrain.naturalSurfaceHeight(x, z);
    if (!dryGround(terrain, x, z, g)) return false;
    static const i32 C[4][2] = { { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 } };
    for (const auto& q : C)
        if (std::abs(terrain.naturalSurfaceHeight(x + q[0], z + q[1]) - g) > 1) return false;
    return true;
}

bool watchtowerGroundFits(const TerrainGenerator& terrain, i32 x, i32 z) {
    const i32 g = terrain.naturalSurfaceHeight(x, z);
    // Суша, не русло и не долина — как у руины и алтаря (WSTR-001):
    // без этого башня вставала в реку или над врезкой.
    if (!dryGround(terrain, x, z, g)) return false;
    if (g + WATCHTOWER_HEIGHT + 4 >= CHUNK_SIZE_Y) return false;
    using dungeon::WALL_R;
    static const i32 C[4][2] = { { WALL_R, WALL_R }, { WALL_R, -WALL_R },
                                 { -WALL_R, WALL_R }, { -WALL_R, -WALL_R } };
    for (const auto& q : C) {
        const i32 h = terrain.naturalSurfaceHeight(x + q[0], z + q[1]);
        if (std::abs(h - g) > 2 || !dryGround(terrain, x + q[0], z + q[1], h)) return false;
    }
    return approachFits(terrain, x, z, g) && sitePadGroundFits(terrain, x, z, g);
}

WatchtowerSite watchtowerAt(i32 superX, i32 superZ, u64 worldSeed,
                            const TerrainGenerator* terrain) {
    WatchtowerSite site;
    const structs::Layout L = structs::layoutFor(superX, superZ, worldSeed);
    if (L.kind != structs::Watchtower) return site;
    site.exists = true;
    const i32 cx = (L.minBlock.x + L.maxBlock.x) / 2;
    const i32 cz = (L.minBlock.z + L.maxBlock.z) / 2;
    site.center = { cx, terrain ? terrain->reliefHeight(cx, cz) : 0, cz };
    return site;
}

namespace {

void stampDungeon(Chunk& c, const FeatureContext& ctx, const DungeonSite& d) {
    // Вариант раскладки — тот, чей вход встаёт (dungeonAt).
    stampPlan(c, ctx, dungeonPlan(*ctx.terrain, d.center.x, d.center.z, d.seed));
}

// ============================================================
// Подземелье внутри исполинского дерева
// ============================================================
//
// Исполинское дерево (3.2.5, шаг 8): ствол неровного сечения —
// лопасти коры по кругу, которые медленно поворачиваются с высотой, —
// с корнями, уходящими в землю, и наплывами; ветви от середины ствола
// вверх и в стороны, с изгибом и развилкой; листва — неровные кущи из
// сплюснутых лопастей на концах ветвей и кроной-кольцом над вершиной,
// не шары. Внутри — круглая шахта, ярусы разной высоты и лестница
// по стене шириной в две клетки, наверху — зал босса. С верхних ярусов
// окна выводят на ветви: их верх — пандус наружу, в крону. У каждого
// дерева всё своё — высота, толщина, кора, ярусы, крутизна лестницы,
// корни, ветви и сторона входа — от зерна дерева (treedung::shapeOf).
//
// Лестница — винт по углу, а не дорожка клеток. Клетка у стены шахты
// (кольцо шириной BAND) — ступень на высоте, которую даёт её угол:
// оборот делится на `turn` долей, и доля — номер ступени в обороте.
// Отдельного блока-лестницы в игре нет, подъём делает контроллер на
// блок за шаг, а по диагонали тело между двумя углами не проходит.
// Соседние по стороне клетки кольца отличаются по углу меньше доли,
// пока turn не больше пятнадцати при шахте от 4.6 блока, — значит, и
// по высоте не больше чем на блок, и подъём непрерывен; в каждой доле
// — не меньше двух клеток, соседних по стороне: ширина в две. Одна
// клетка занята ступенями через оборот, то есть через turn блоков
// высоты: запас над головой есть по построению. Ярусы над лестницей
// прорезаны по трём ступеням под их уровнем.
namespace treedung {

constexpr i32 TOP_ROOM    = 7;    ///< высота верхнего зала
constexpr i32 HEIGHT_MIN  = 40;   ///< ствол над землёй — от
constexpr i32 HEIGHT_SPAN = 12;   ///< …и ещё до стольких блоков
constexpr i32 HEIGHT_MAX  = HEIGHT_MIN + HEIGHT_SPAN - 1;
constexpr i32 WALL        = 2;    ///< тоньше всего стена ствола
constexpr f32 BAND        = 2.2f; ///< кольцо лестницы у стены шахты
constexpr i32 TRUNK_R     = 13;   ///< ствол с корой и раздачей у земли — не дальше
constexpr i32 TIERS_MAX   = 6;
constexpr u32 BALCONIES_MAX = 3;
constexpr f32 TWO_PI      = 6.2831853f;

/// Облик дерева — от его зерна: тот же для генератора и тех, кто
/// спрашивает зал (treeDungeonAt).
struct Shape {
    i32 height = HEIGHT_MIN;
    f32 sBase = 5.7f, sTop = 4.8f;        ///< радиус шахты у земли и у вершины
    f32 barkA = 0.f, barkB = 0.f;         ///< лопасти коры: 3 и 5 по кругу
    f32 ph1 = 0.f, ph2 = 0.f, twist = 0.f;
    i32 turn = 14;                        ///< ступеней на оборот лестницы
    f32 th0 = 0.f;                        ///< угол первой ступени
    i32 tiers[TIERS_MAX] = {};            ///< ярусы — высота пола над землёй
    u32 nTiers = 0;
    i32 door = 0;                         ///< сторона входа: +X, +Z, −X, −Z
    /// Пандус-ветвь снаружи ствола — с яруса rampFrom на ярус rampTo
    /// (высоты над землёй; равны — пандуса нет): от окна на угле rampA
    /// дугой на rampDelta радиан (знак — направление) к окну верхнего.
    i32 rampFrom = 0, rampTo = 0;
    f32 rampA = 0.f, rampDelta = 0.f;
    u32 seed = 0;
};

/// k-й бросок зерна дерева, 0..1.
inline f32 roll(u32 seed, i32 k) {
    return (f32)(feat_util::hashXZ(k, 0x7AEE, seed) & 0xFFFFu) / 65535.f;
}

/// Сторона входа — единичный шаг по сетке.
inline glm::ivec2 doorDir(i32 door) {
    static const glm::ivec2 D[4] = { { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 } };
    return D[door & 3];
}

/// Угол окна с яруса на высоте T на ветвь: там, где ступени ближе всего
/// к середине между оборотами, — у проёма ни ступени на уровне ног.
inline f32 balconyAngle(const Shape& s, i32 T) {
    const i32 slot = ((T + s.turn / 2) % s.turn + s.turn) % s.turn;
    return s.th0 + ((f32)slot + 0.5f) * TWO_PI / (f32)s.turn;
}

inline Shape shapeOf(u32 seed) {
    Shape s;
    s.seed   = seed;
    s.height = HEIGHT_MIN + std::min((i32)(roll(seed, 1) * (f32)HEIGHT_SPAN), HEIGHT_SPAN - 1);
    s.sBase  = 5.4f + roll(seed, 2) * 0.6f;
    s.sTop   = 4.6f + roll(seed, 3) * 0.4f;
    s.barkA  = 0.4f + roll(seed, 4) * 0.4f;
    s.barkB  = 0.2f + roll(seed, 5) * 0.2f;
    s.ph1    = roll(seed, 6) * TWO_PI;
    s.ph2    = roll(seed, 7) * TWO_PI;
    s.twist  = (roll(seed, 8) - 0.5f) * 0.08f;
    s.door   = std::min((i32)(roll(seed, 9) * 4.f), 3);
    s.turn   = 13 + std::min((i32)(roll(seed, 12) * 3.f), 2);
    // Первая ступень — на четверть оборота от входа: до проёма лестница
    // доходит на трёх четвертях оборота, выше него.
    const glm::ivec2 d = doorDir(s.door);
    s.th0 = dmath::atan2((f32)d.y, (f32)d.x) + 0.25f * TWO_PI;
    // Ярусы разной высоты: первый — над входом, дальше через 7–11
    // блоков, последний — не ближе шести к залу.
    const i32 topDy = s.height - TOP_ROOM;
    i32 at = 8 + std::min((i32)(roll(seed, 10) * 3.f), 2);
    for (i32 k = 0; s.nTiers < (u32)TIERS_MAX && at <= topDy - 6; ++k) {
        s.tiers[s.nTiers++] = at;
        at += 7 + std::min((i32)(roll(seed, 13 + k) * 5.f), 4);
    }
    // Пандус-ветвь — между двумя верхними ярусами, от окна к окну (у
    // окна ступени внутри — на полоборота в стороне, balconyAngle). Дуга
    // — та из двух, что короче, но не круче ступени на клетку у ствола:
    // по 0,16 радиана на блок подъёма.
    if (s.nTiers >= 2) {
        s.rampFrom = s.tiers[s.nTiers - 2];
        s.rampTo   = s.tiers[s.nTiers - 1];
        s.rampA    = balconyAngle(s, s.rampFrom);
        f32 ccw = balconyAngle(s, s.rampTo) - s.rampA;
        while (ccw < 0.f) ccw += TWO_PI;
        while (ccw >= TWO_PI) ccw -= TWO_PI;
        const f32 cw = TWO_PI - ccw, least = 0.16f * (f32)(s.rampTo - s.rampFrom);
        if (ccw >= least && (ccw <= cw || cw < least)) s.rampDelta = ccw;
        else                                          s.rampDelta = -cw;
    }
    return s;
}

/// Высота пола верхнего зала над землёй — там же стоит босс.
inline i32 topFloorDy(const Shape& s) { return s.height - TOP_ROOM; }

/// Радиус шахты на высоте dy над землёй: сужается к вершине.
inline f32 shaftR(const Shape& s, i32 dy) {
    const f32 t = std::clamp((f32)dy / (f32)s.height, 0.f, 1.f);
    return s.sBase + (s.sTop - s.sBase) * t;
}

inline bool inShaft(const Shape& s, i32 dy, i32 dx, i32 dz) {
    const f32 r = shaftR(s, dy);
    return (f32)(dx * dx + dz * dz) <= r * r;
}

/// Наружный радиус ствола на высоте dy в сторону ang: шахта, стена и
/// кора лопастями, которые поворачиваются с высотой; у земли — раздача
/// к корням.
inline f32 outerR(const Shape& s, i32 dy, f32 ang) {
    dy = std::max(dy, 0);
    const f32 a = ang + s.twist * (f32)dy;
    const f32 bark = s.barkA * (1.f + dmath::sin(3.f * a + s.ph1)) +
                     s.barkB * (1.f + dmath::sin(5.f * a + s.ph2));
    const f32 flare = dy < 4 ? (f32)(4 - dy) * 0.45f : 0.f;
    return shaftR(s, dy) + (f32)WALL + 0.5f + bark + flare;
}

inline f32 angleOf(i32 dx, i32 dz) { return dmath::atan2((f32)dz, (f32)dx); }

/// Номер ступени в обороте у клетки (dx, dz): её доля оборота от угла
/// первой ступени.
inline i32 stairSlot(const Shape& s, i32 dx, i32 dz) {
    f32 f = angleOf(dx, dz) - s.th0;
    while (f < 0.f) f += TWO_PI;
    while (f >= TWO_PI) f -= TWO_PI;
    return std::clamp((i32)(f * (f32)s.turn / TWO_PI), 0, s.turn - 1);
}

/// Ступень ли клетка (dx, dz) на высоте k над землёй (блок — на g + k).
/// Ступени — от земли до пола зала.
inline bool isStep(const Shape& s, i32 slot, i32 k, i32 dx, i32 dz) {
    if (k < 0 || k >= topFloorDy(s)) return false;
    if ((k - slot) % s.turn != 0) return false;
    const f32 r = shaftR(s, k), d2 = (f32)(dx * dx + dz * dz);
    return d2 <= r * r && d2 > (r - BAND) * (r - BAND);
}

/// Проём в перекрытии на высоте dy над землёй: над ступенями на один,
/// два и три блока ниже — и по клетке вокруг, под тело шириной 0.6, —
/// чтобы поднимающийся не упёрся головой. Правило одно на все ярусы и
/// пол зала.
inline bool floorHole(const Shape& s, i32 dy, i32 dx, i32 dz) {
    for (i32 oz = -1; oz <= 1; ++oz)
        for (i32 ox = -1; ox <= 1; ++ox) {
            const i32 slot = stairSlot(s, dx + ox, dz + oz);
            for (i32 k = dy - 3; k <= dy - 1; ++k)
                if (isStep(s, slot, k, dx + ox, dz + oz)) return true;
        }
    return false;
}

/// Годится ли высота земли под дерево (часть siteFits).
inline bool groundFits(i32 ground) {
    return ground >= 6 && ground <= CHUNK_SIZE_Y - HEIGHT_MAX - 16;
}

/// Встанет ли дерево здесь (treeDungeonSiteFits): высота, суша, и
/// природная земля вокруг — такая, какую площадка с поясом берёт без
/// отвеса (earthworks: ±SITE_PAD_HALF ровно, дальше пояс). Иначе ствол
/// стоял бы на вырезанной полке, а проём двери упирался в склон.
inline bool siteFits(const TerrainGenerator& terrain, i32 x, i32 z) {
    const i32 g = terrain.naturalSurfaceHeight(x, z);
    // Суша, не русло и не долина (dryGround, WSTR-001): ствол над врезкой
    // висел бы корнями в воздухе.
    if (!groundFits(g) || !dryGround(terrain, x, z, g)) return false;
    static const i32 D[8][2] = { { 1, 0 }, { 1, 1 }, { 0, 1 }, { -1, 1 },
                                 { -1, 0 }, { -1, -1 }, { 0, -1 }, { 1, -1 } };
    for (const auto& d : D) {
        // Диагональ — те же блоки по прямой: шаг по ней длиннее в √2.
        // Строже общего правила пояса (sitePadGroundFits, ±8): у дерева
        // корни и раздача ствола ложатся на природную землю у площадки,
        // и дорожка от двери сходит ступенями — им нужен склон положе.
        const bool diag = d[0] != 0 && d[1] != 0;
        const i32 near = diag ? 7 : SITE_PAD_HALF;
        const i32 far = diag ? 17 : SITE_PAD_HALF + SITE_PAD_BELT + 2;
        const i32 nx = x + d[0] * near, nz = z + d[1] * near;
        const i32 hn = terrain.naturalSurfaceHeight(nx, nz);
        if (std::abs(hn - g) > 3 || !dryGround(terrain, nx, nz, hn)) return false;
        if (std::abs(terrain.naturalSurfaceHeight(x + d[0] * far, z + d[1] * far) - g) > 6) return false;
    }
    return sitePadGroundFits(terrain, x, z, g);
}

} // namespace treedung

void stampTreeDungeon(Chunk& c, const FeatureContext& ctx, const structs::Layout& L) {
    using namespace treedung;

    const i32 cx = (L.minBlock.x + L.maxBlock.x) / 2;
    const i32 cz = (L.minBlock.z + L.maxBlock.z) / 2;
    if (!siteFits(*ctx.terrain, cx, cz)) return;
    const i32 g = ctx.terrain->reliefHeight(cx, cz);
    const Shape sh = shapeOf(L.seed);
    const i32 H = sh.height, topDy = topFloorDy(sh);

    // Только свой чанк: дерево шире него, и каждый задетый чанк кладёт
    // свою часть того же целого — тем же порядком действий.
    const i32 bx0 = c.coord.x * CHUNK_SIZE, bx1 = bx0 + CHUNK_SIZE - 1;
    const i32 bz0 = c.coord.z * CHUNK_SIZE, bz1 = bz0 + CHUNK_SIZE - 1;
    const i32 reach = structs::halfOf(structs::TreeDungeon);
    if (cx + reach < bx0 || cx - reach > bx1 || cz + reach < bz0 || cz - reach > bz1) return;
    auto mine = [&](i32 x, i32 z) { return x >= bx0 && x <= bx1 && z >= bz0 && z <= bz1; };
    auto put = [&](i32 x, i32 y, i32 z, u16 b, bool over) {
        if (mine(x, z)) putWorld(c, x, y, z, b, over);
    };
    const i32 x0 = std::max(cx - TRUNK_R, bx0), x1 = std::min(cx + TRUNK_R, bx1);
    const i32 z0 = std::max(cz - TRUNK_R, bz0), z1 = std::min(cz + TRUNK_R, bz1);

    // Шар древесины вне шахты и зала: у корней, наплывов и ветвей —
    // чтобы они не заросли их изнутри.
    // Зал — внутри коры на ВСЕЙ своей высоте: кора выше поворачивается и
    // сужается, и радиус по одному полу выводил воздух зала к небу.
    auto inHall = [&](i32 dy, i32 dx, i32 dz) {
        if (dy < topDy || dy >= H) return false;
        const f32 ang = angleOf(dx, dz);
        f32 rh = outerR(sh, topDy, ang);
        for (i32 y = topDy + 1; y <= H; ++y) rh = std::min(rh, outerR(sh, y, ang));
        rh -= 1.f;
        return (f32)(dx * dx + dz * dz) <= rh * rh;
    };
    auto woodBall = [&](f32 px, f32 py, f32 pz, f32 r, bool over) {
        const i32 ri = (i32)std::ceil(r);
        const i32 fx = (i32)std::floor(px), fy = (i32)std::floor(py), fz = (i32)std::floor(pz);
        for (i32 y = fy - ri; y <= fy + ri; ++y)
            for (i32 z = fz - ri; z <= fz + ri; ++z)
                for (i32 x = fx - ri; x <= fx + ri; ++x) {
                    if (!mine(x, z)) continue;
                    const f32 ddx = (f32)x + 0.5f - px, ddy = (f32)y + 0.5f - py, ddz = (f32)z + 0.5f - pz;
                    if (ddx * ddx + ddy * ddy + ddz * ddz > r * r) continue;
                    const i32 dy = y - g;
                    if (dy >= -1 && dy < H && inShaft(sh, dy, x - cx, z - cz)) continue;
                    if (inHall(dy, x - cx, z - cz)) continue;
                    putWorld(c, x, y, z, WOOD, over);
                }
    };
    const glm::ivec2 dd = doorDir(sh.door);
    const f32 doorAng = dmath::atan2((f32)dd.y, (f32)dd.x);

    // ---- Корни ----
    //
    // Четыре–шесть корней веером от раздачи ствола: у самой земли
    // поверх неё, дальше уходят вглубь. Между корнями — вход: ни один
    // не ложится поперёк дороги к двери.
    const i32 nRoots = 4 + std::min((i32)(roll(sh.seed, 30) * 3.f), 2);
    for (i32 i = 0; i < nRoots; ++i) {
        const f32 a = doorAng + ((f32)i + 0.35f + roll(sh.seed, 31 + i) * 0.3f) * TWO_PI / (f32)nRoots;
        const f32 len = 6.f + roll(sh.seed, 40 + i) * 4.f;
        const f32 r0 = outerR(sh, 0, a) - 1.f;
        for (f32 t = 0.f; t <= len; t += 0.7f) {
            const f32 k = t / len, rr = r0 + t;
            const f32 px = (f32)cx + 0.5f + rr * dmath::cos(a), pz = (f32)cz + 0.5f + rr * dmath::sin(a);
            // По земле: на спуске пояса корень ложится на склон, а не
            // висит над ним.
            const i32 land = ctx.terrain->reliefHeight((i32)std::floor(px), (i32)std::floor(pz));
            const f32 py = std::min((f32)g + 1.5f - k * 3.5f, (f32)land + 0.5f);
            woodBall(px, py, pz, 1.6f - 0.8f * k, true);
        }
    }

    // ---- Ствол ----
    for (i32 wz = z0; wz <= z1; ++wz)
        for (i32 wx = x0; wx <= x1; ++wx) {
            const i32 dx = wx - cx, dz = wz - cz;
            const f32 d2 = (f32)(dx * dx + dz * dz);
            const f32 ang = angleOf(dx, dz);
            // Под стволом — до своей земли: на склоне он не висит.
            const i32 local = ctx.terrain->reliefHeight(wx, wz);
            for (i32 y = std::min(local, g) - 1; y <= g + H; ++y) {
                const i32 dy = y - g;
                const f32 ro = outerR(sh, dy, ang);
                if (d2 > ro * ro) continue;
                u16 b = WOOD;
                if (dy >= -1 && dy < H && inShaft(sh, dy, dx, dz))
                    b = dy < 0 ? PLANK : AIR;   // пол шахты — доски
                putWorld(c, wx, y, wz, b, true);
            }
        }

    // ---- Наплывы коры ----
    //
    // Выше проёма входа: наплыв над дверью не опускается ниже её
    // притолоки.
    const i32 nBurls = 3 + std::min((i32)(roll(sh.seed, 50) * 3.f), 2);
    for (i32 i = 0; i < nBurls; ++i) {
        const f32 a = roll(sh.seed, 51 + i) * TWO_PI;
        const i32 dy = 6 + (i32)(roll(sh.seed, 60 + i) * (f32)(H - 16));
        const f32 rr = outerR(sh, dy, a) + 0.3f;
        woodBall((f32)cx + 0.5f + rr * dmath::cos(a), (f32)(g + dy) + 0.5f, (f32)cz + 0.5f + rr * dmath::sin(a),
                 1.6f + roll(sh.seed, 70 + i) * 1.0f, false);
    }

    // ---- Вход ----
    //
    // Проём в три блока высотой и три шириной — от середины шахты
    // наружу, через всю стену, кору и раздачу, с полом из досок, где
    // земля ниже. Режется до лестницы: ступени у проёма — выше него.
    // За стволом — дорожка ступенями по склону пояса, пока не сойдётся с
    // землёй: шаг на блок вверх или вниз, без стенки у конца проёма.
    {
        const glm::ivec2 n{ -dd.y, dd.x };
        i32 floor = g;   // первый воздух дорожки
        for (i32 t = 0; t <= TRUNK_R + 12; ++t) {
            if (t > TRUNK_R + 1) {
                const i32 land = ctx.terrain->reliefHeight(cx + dd.x * t, cz + dd.y * t);
                if (land == floor) break;
                floor += land > floor ? 1 : -1;
            }
            for (i32 w = -1; w <= 1; ++w) {
                const i32 x = cx + dd.x * t + n.x * w, z = cz + dd.y * t + n.y * w;
                for (i32 y = floor; y <= floor + 2; ++y) put(x, y, z, AIR, true);
                put(x, floor - 1, z, t > TRUNK_R + 1 ? DIRT : PLANK, t > TRUNK_R + 1);
            }
        }
    }

    // ---- Ярусы ----
    for (u32 ti = 0; ti < sh.nTiers; ++ti) {
        const i32 T = sh.tiers[ti];
        for (i32 wz = z0; wz <= z1; ++wz)
            for (i32 wx = x0; wx <= x1; ++wx) {
                const i32 dx = wx - cx, dz = wz - cz;
                if (!inShaft(sh, T, dx, dz) || floorHole(sh, T, dx, dz)) continue;
                putWorld(c, wx, g + T, wz, PLANK, true);
            }
    }

    // ---- Верхний зал ----
    //
    // Шире шахты — стена в блок: здесь стоит босс, и драться в колодце
    // негде. Пол — с тем же проёмом над лестницей, что у ярусов.
    const i32 fy = g + topDy;
    for (i32 wz = z0; wz <= z1; ++wz)
        for (i32 wx = x0; wx <= x1; ++wx) {
            const i32 dx = wx - cx, dz = wz - cz;
            if (!inHall(topDy, dx, dz)) continue;
            for (i32 y = fy; y < fy + TOP_ROOM; ++y) putWorld(c, wx, y, wz, AIR, true);
            if (!floorHole(sh, topDy - 1, dx, dz)) putWorld(c, wx, fy - 1, wz, PLANK, true);
        }
    // Фонарь — под потолком зала: на высоте головы посреди арены в
    // него упирались и игрок, и босс.
    put(cx, fy + TOP_ROOM - 1, cz, LANTERN, true);

    // ---- Лестница ----
    for (i32 wz = z0; wz <= z1; ++wz)
        for (i32 wx = x0; wx <= x1; ++wx) {
            const i32 dx = wx - cx, dz = wz - cz;
            const f32 r = shaftR(sh, 0);
            if ((f32)(dx * dx + dz * dz) > r * r) continue;
            const i32 slot = stairSlot(sh, dx, dz);
            for (i32 k = slot; k < topDy; k += sh.turn)
                if (isStep(sh, slot, k, dx, dz)) putWorld(c, wx, g + k, wz, PLANK, true);
        }
    // Свет по оси шахты: без него не видно ни ярусов, ни проёмов.
    for (i32 dy = 6; dy < topDy - 1; dy += 6) put(cx, g + dy, cz, LANTERN, true);

    // ---- Ветви и крона ----
    //
    // Листва — не шары (автор, 13 октября 2026: «сделай ему листву не
    // сферической»): куща — несколько сплюснутых лопастей своей величины
    // и сдвига, крайние ниже — свисают; порог у каждой клетки свой, и
    // край рваный. Листва не затирает древесину и не лезет в шахту и зал.
    // ring — крона: средняя лопасть сверху и кольцо свисающих вокруг,
    // чтобы вершина ствола была закрыта со всех сторон.
    auto foliage = [&](f32 px, f32 py, f32 pz, f32 size, i32 salt, bool ring = false) {
        struct Lobe { f32 x, y, z, r, ry; };
        Lobe lobes[10];
        const i32 n = ring ? 8 + std::min((i32)(roll(sh.seed, salt) * 3.f), 2)
                           : 4 + std::min((i32)(roll(sh.seed, salt) * 6.f), 5);
        for (i32 j = 0; j < n; ++j) {
            f32 ang, d, r, y;
            if (ring && j == 0) {
                ang = 0.f; d = 0.f;
                r = size * 0.45f;
                y = py + size * 0.2f;
            } else if (ring) {
                // Кущи кольца — врозь и вразнобой по высоте: крона из
                // отдельных купин, а не купол.
                ang = ((f32)(j - 1) + (roll(sh.seed, salt + 1 + j) - 0.5f) * 0.6f) * TWO_PI / (f32)(n - 1);
                d = size * (0.55f + 0.25f * roll(sh.seed, salt + 11 + j));
                r = size * (0.3f + 0.15f * roll(sh.seed, salt + 21 + j));
                y = py - size * (0.05f + 0.3f * roll(sh.seed, salt + 31 + j)) + ((j & 1) ? size * 0.15f : 0.f);
            } else {
                ang = roll(sh.seed, salt + 1 + j) * TWO_PI;
                d = size * (0.2f + 0.5f * roll(sh.seed, salt + 11 + j));
                r = size * (0.42f + 0.28f * roll(sh.seed, salt + 21 + j));
                y = py + size * (roll(sh.seed, salt + 31 + j) - 0.35f) * 0.5f - d * 0.2f;
            }
            // Крона — полог: лопасти площе, чем у кущ на ветвях.
            const f32 flat = ring ? 0.5f : 0.6f;
            lobes[j] = { px + d * dmath::cos(ang), y, pz + d * dmath::sin(ang), r,
                         r * (flat + 0.25f * roll(sh.seed, salt + 41 + j)) };
        }
        const i32 ext = (i32)std::ceil(size * 1.5f) + 1;
        const i32 fx = (i32)std::floor(px), fy = (i32)std::floor(py), fz = (i32)std::floor(pz);
        for (i32 y = fy - ext; y <= fy + ext; ++y)
            for (i32 z = fz - ext; z <= fz + ext; ++z)
                for (i32 x = fx - ext; x <= fx + ext; ++x) {
                    if (!mine(x, z)) continue;
                    const i32 dy = y - g;
                    if (dy >= -1 && dy < H && inShaft(sh, dy, x - cx, z - cz)) continue;
                    if (inHall(dy, x - cx, z - cz)) continue;
                    f32 best = 1e9f;
                    for (i32 j = 0; j < n; ++j) {
                        const f32 qx = ((f32)x + 0.5f - lobes[j].x) / lobes[j].r;
                        const f32 qy = ((f32)y + 0.5f - lobes[j].y) / lobes[j].ry;
                        const f32 qz = ((f32)z + 0.5f - lobes[j].z) / lobes[j].r;
                        best = std::min(best, qx * qx + qy * qy + qz * qz);
                    }
                    // Рваный край: середина кущи сплошная, у края клетка то
                    // выступает, то пропадает.
                    const f32 jit = (f32)(hashXYZ(x, y, z, sh.seed ^ (u32)salt) & 255u) / 255.f;
                    if (best <= 0.78f + 0.45f * jit) putWorld(c, x, y, z, LEAVES, false);
                }
    };
    // Палка древесины от точки к точке, тоньше к концу.
    auto limb = [&](glm::vec3 from, glm::vec3 to, f32 r0, f32 r1) {
        const f32 len = glm::length(to - from);
        const i32 n = std::max(1, (i32)std::ceil(len / 0.5f));
        for (i32 k = 0; k <= n; ++k) {
            const f32 t = (f32)k / (f32)n;
            const glm::vec3 q = from + (to - from) * t;
            woodBall(q.x, q.y, q.z, r0 + (r1 - r0) * t, true);
        }
    };

    // Окна — с ярусов верхней половины, сверху вниз; нет таких — с
    // верхнего яруса: выход на ветвь есть у каждого дерева. Ветвь окна —
    // прямой пологий пандус наружу (по нему ходят), прочие — с изгибом
    // вверх и развилкой, на концах развилки — кущи, на середине — пучок.
    i32 balconyT[BALCONIES_MAX] = {};
    u32 nBalconies = 0;
    for (u32 ti = sh.nTiers; ti-- > 0 && nBalconies < BALCONIES_MAX;)
        if (sh.tiers[ti] * 2 >= H || nBalconies == 0) balconyT[nBalconies++] = sh.tiers[ti];
    const i32 nBranches = std::max(7 + std::min((i32)(roll(sh.seed, 80) * 4.f), 3), (i32)nBalconies);
    for (i32 i = 0; i < nBranches; ++i) {
        const f32 leafSize = 2.6f + roll(sh.seed, 120 + i) * 1.0f;
        if ((u32)i < nBalconies) {
            // Верх ветви у ствола — вровень с ярусом: центр на полтора
            // блока ниже его пола, толщина — полтора.
            const f32 a = balconyAngle(sh, balconyT[i]);
            const i32 dy0 = balconyT[i] - 1;
            const f32 rise = 0.25f + roll(sh.seed, 110 + i) * 0.25f;
            const f32 len = 9.f + roll(sh.seed, 100 + i) * 2.f;
            const f32 r0 = outerR(sh, dy0, a) - 0.5f;
            const glm::vec3 dir{ dmath::cos(a), 0.f, dmath::sin(a) };
            const glm::vec3 base = glm::vec3((f32)cx + 0.5f, (f32)(g + dy0) + 0.5f, (f32)cz + 0.5f) +
                                   dir * r0;
            const glm::vec3 end = base + dir * len + glm::vec3(0.f, len * rise, 0.f);
            limb(base, end, 1.5f, 0.8f);
            // Куща — за концом пандуса и выше: выход на ветвь не закрывает.
            const glm::vec3 crown = end + dir * 2.f;
            foliage(crown.x, crown.y + 1.5f, crown.z, leafSize * 0.85f, 400 + i * 50);
            continue;
        }
        f32 a = (f32)i * TWO_PI / (f32)nBranches + (roll(sh.seed, 81 + i) - 0.5f) * 0.8f;
        // Не над пандусом окна: его куща закрыла бы выход на ветвь.
        for (u32 b = 0; b < nBalconies; ++b) {
            f32 da = a - balconyAngle(sh, balconyT[b]);
            while (da > 3.1415927f) da -= TWO_PI;
            while (da < -3.1415927f) da += TWO_PI;
            if (std::fabs(da) < 0.6f) a += da >= 0.f ? 0.6f - da : -0.6f - da;
        }
        const i32 dy0 = (i32)((0.45f + roll(sh.seed, 90 + i) * 0.45f) * (f32)H);
        const f32 rise = 0.25f + roll(sh.seed, 110 + i) * 0.45f;
        const f32 bend = 0.02f + roll(sh.seed, 130 + i) * 0.04f;    // изгиб вверх к концу
        const f32 len = 6.f + roll(sh.seed, 100 + i) * 2.5f;
        const f32 r0 = outerR(sh, dy0, a) - 0.5f;
        const glm::vec3 dir{ dmath::cos(a), 0.f, dmath::sin(a) };
        const glm::vec3 base = glm::vec3((f32)cx + 0.5f, (f32)(g + dy0) + 0.5f, (f32)cz + 0.5f) +
                               dir * r0;
        auto along = [&](f32 t) { return base + dir * t + glm::vec3(0.f, t * rise + t * t * bend, 0.f); };
        glm::vec3 prev = along(0.f);
        for (i32 k = 1; k <= 4; ++k) {
            const glm::vec3 q = along(len * (f32)k / 4.f);
            limb(prev, q, 1.5f - 0.15f * (f32)(k - 1), 1.5f - 0.15f * (f32)k);
            prev = q;
        }
        const glm::vec3 fork = prev;
        // Пучок на середине — не у каждой ветви.
        if (roll(sh.seed, 140 + i) < 0.6f) {
            const glm::vec3 mid = along(len * 0.55f);
            foliage(mid.x, mid.y + 1.2f, mid.z, 1.6f + roll(sh.seed, 150 + i) * 0.5f, 600 + i * 50);
        }
        // Развилка: два сука в стороны и выше, на каждом — куща.
        for (i32 sgn = -1; sgn <= 1; sgn += 2) {
            const f32 ta = a + (f32)sgn * (0.35f + 0.35f * roll(sh.seed, 160 + i * 2 + (sgn > 0)));
            const f32 tl = 2.5f + roll(sh.seed, 170 + i * 2 + (sgn > 0)) * 1.5f;
            const glm::vec3 tip = fork + glm::vec3(dmath::cos(ta), 0.f, dmath::sin(ta)) * tl +
                                  glm::vec3(0.f, tl * (rise + 0.35f), 0.f);
            limb(fork, tip, 0.9f, 0.55f);
            foliage(tip.x, tip.y + 0.8f, tip.z, leafSize * (sgn > 0 ? 1.f : 0.85f),
                    800 + i * 50 + (sgn > 0 ? 25 : 0));
        }
    }
    // Крона над крышей зала — большая куща, свисающая через край ствола.
    foliage((f32)cx + 0.5f, (f32)(g + H) + 2.5f, (f32)cz + 0.5f, 9.f + roll(sh.seed, 190) * 1.5f, 1000,
            true);
    // Под купинами — подстилка листвы по всей крыше ствола, верхний слой
    // рваный: между купинами не светится голая крыша.
    for (i32 wz = z0; wz <= z1; ++wz)
        for (i32 wx = x0; wx <= x1; ++wx) {
            const i32 dx = wx - cx, dz = wz - cz;
            const f32 ro = outerR(sh, H, angleOf(dx, dz));
            if ((f32)(dx * dx + dz * dz) > ro * ro) continue;
            putWorld(c, wx, g + H + 1, wz, LEAVES, false);
            if ((hashXYZ(wx, g + H + 2, wz, sh.seed ^ 0x1EAFu) & 3u) != 0u)
                putWorld(c, wx, g + H + 2, wz, LEAVES, false);
        }

    // ---- Пандус-ветвь снаружи ----
    //
    // Второй путь наверх (шаг 8: «пандусы … по стенке и через ветви»):
    // толстая ветвь обвивает ствол снаружи от окна яруса rampFrom к окну
    // яруса rampTo, шириной в две клетки. Высота клетки — по её доле дуги,
    // как ступени лестницы внутри: соседи по стороне — не больше чем на
    // блок. Над пандусом — три блока воздуха: сквозь листву и ветви.
    if (sh.rampTo > sh.rampFrom) {
        const i32 RR = TRUNK_R + 2;
        const i32 rx0 = std::max(cx - RR, bx0), rx1 = std::min(cx + RR, bx1);
        const i32 rz0 = std::max(cz - RR, bz0), rz1 = std::min(cz + RR, bz1);
        const i32 rise = sh.rampTo - sh.rampFrom;
        const f32 span = std::fabs(sh.rampDelta);
        for (i32 wz = rz0; wz <= rz1; ++wz)
            for (i32 wx = rx0; wx <= rx1; ++wx) {
                const i32 dx = wx - cx, dz = wz - cz;
                const f32 ang = angleOf(dx, dz);
                f32 f = sh.rampDelta > 0.f ? ang - sh.rampA : sh.rampA - ang;
                while (f < 0.f) f += TWO_PI;
                while (f >= TWO_PI) f -= TWO_PI;
                if (f > span) continue;
                const i32 k = sh.rampFrom + std::min(rise, (i32)(f / span * (f32)(rise + 1)));
                const f32 ro = outerR(sh, k, ang);
                const f32 r = std::sqrt((f32)(dx * dx + dz * dz));
                if (r <= ro + 0.2f || r > ro + 2.3f) continue;
                putWorld(c, wx, g + k - 1, wz, WOOD, true);
                putWorld(c, wx, g + k, wz, WOOD, true);
                for (i32 y = g + k + 1; y <= g + k + 3; ++y) {
                    const f32 oy = outerR(sh, y - g, ang);
                    if (r > oy) putWorld(c, wx, y, wz, AIR, true);
                }
            }
    }

    // ---- Окна на ветви ----
    //
    // Проём в два блока шириной и три высотой через стену и кору над
    // полом яруса — после ветвей: древесину ветви в стене он вырезает,
    // а пандус снаружи остаётся. Шахту окно не трогает: лестница цела.
    // Окна — у ветвей-пандусов ярусов и у обоих концов пандуса-ветви.
    struct Window { i32 T; f32 a; };
    Window windows[BALCONIES_MAX + 2];
    u32 nWindows = 0;
    for (u32 i = 0; i < nBalconies; ++i) windows[nWindows++] = { balconyT[i], balconyAngle(sh, balconyT[i]) };
    if (sh.rampTo > sh.rampFrom) {
        windows[nWindows++] = { sh.rampFrom, sh.rampA };
        windows[nWindows++] = { sh.rampTo, sh.rampA + sh.rampDelta };
    }
    for (u32 i = 0; i < nWindows; ++i) {
        const f32 a = windows[i].a;
        const f32 ca = dmath::cos(a), sa = dmath::sin(a);
        for (i32 wz = z0; wz <= z1; ++wz)
            for (i32 wx = x0; wx <= x1; ++wx) {
                const i32 dx = wx - cx, dz = wz - cz;
                const f32 along = (f32)dx * ca + (f32)dz * sa;
                const f32 across = -(f32)dx * sa + (f32)dz * ca;
                if (along <= 0.f || std::fabs(across) > 1.f) continue;
                for (i32 y = g + windows[i].T + 1; y <= g + windows[i].T + 3; ++y) {
                    const i32 dy = y - g;
                    if (inShaft(sh, dy, dx, dz)) continue;
                    if ((f32)(dx * dx + dz * dz) > (outerR(sh, dy, angleOf(dx, dz)) + 0.5f) *
                                                    (outerR(sh, dy, angleOf(dx, dz)) + 0.5f))
                        continue;
                    putWorld(c, wx, y, wz, AIR, true);
                }
            }
    }
}

// Сторожевая башня, руина и алтарь — планом (watchtowerPlan, ruinPlan,
// altarPlan ниже): здесь только укладка.
void stampWatchtower(Chunk& c, const FeatureContext& ctx, const structs::Layout& L) {
    const i32 cx = (L.minBlock.x + L.maxBlock.x) / 2;
    const i32 cz = (L.minBlock.z + L.maxBlock.z) / 2;
    stampPlan(c, ctx, watchtowerPlan(*ctx.terrain, cx, cz));
}

void stampRuin(Chunk& c, const FeatureContext& ctx, const structs::Layout& L) {
    const i32 cx = (L.minBlock.x + L.maxBlock.x) / 2;
    const i32 cz = (L.minBlock.z + L.maxBlock.z) / 2;
    // Знак Резонанса — у одной руины в мире: той, что в срезе, с кладом.
    const SliceSite& slice = slicePlan(ctx.seed).at(SliceRole::Ruin);
    const bool sign = slice.exists && std::abs(slice.center.x - cx) <= 1 &&
                      std::abs(slice.center.z - cz) <= 1;
    stampPlan(c, ctx, ruinPlan(*ctx.terrain, cx, cz, L.seed, sign));
}

void stampAltar(Chunk& c, const FeatureContext& ctx, const structs::Layout& L) {
    const i32 cx = (L.minBlock.x + L.maxBlock.x) / 2;
    const i32 cz = (L.minBlock.z + L.maxBlock.z) / 2;
    stampPlan(c, ctx, altarPlan(*ctx.terrain, cx, cz));
}

} // namespace

// ============================================================
// Постройки вне деревни — планом (3.2.5, шаг 9)
// ============================================================
//
// Те же блоки, что прежде клали их штампы колонка за колонкой, —
// теперь коробками плана в том же порядке: где коробки перекрываются,
// позднее перекрывает раннее, как и раньше перекрывала поздняя запись.

// Квадратная башня 9x9 в тридцать блоков: стена в кладку, внутри —
// лестница по кольцу вокруг сплошного столба (тот же обход, что у
// спуска в подземелье), наверху площадка с зубцами и фонарь на
// столбе — видно издалека и ночью. Дверь у первой ступени.
BuildingPlan watchtowerPlan(const TerrainGenerator& terrain, i32 cx, i32 cz) {
    using dungeon::WALL_R;
    using dungeon::STAIR_R;
    BuildingPlan p;
    const i32 g = terrain.reliefHeight(cx, cz);             // первый воздух
    const i32 top = g + WATCHTOWER_HEIGHT - 1;               // пол площадки
    p.floorY = g;
    if (top + 4 >= CHUNK_SIZE_Y) return p;

    // Фундамент: на склоне башня не висит в воздухе.
    p.fill({ cx - WALL_R, g - 5, cz - WALL_R }, { cx + WALL_R, g - 1, cz + WALL_R }, STONE);
    // Ствол: стена в кладку, кольцо лестницы пустое, середина — столб.
    p.fill({ cx - WALL_R, g, cz - WALL_R }, { cx + WALL_R, top - 1, cz + WALL_R }, BRICK);
    p.fill({ cx - STAIR_R, g, cz - STAIR_R }, { cx + STAIR_R, top - 1, cz + STAIR_R }, AIR);
    p.fill({ cx - STAIR_R + 1, g, cz - STAIR_R + 1 }, { cx + STAIR_R - 1, top - 1, cz + STAIR_R - 1 },
           STONE);
    // Дверь в три блока: шаг с порога на первую ступень — вверх, и
    // голове нужен третий.
    p.fill({ cx + WALL_R, g, cz - 3 }, { cx + WALL_R, std::min(g + 2, top - 1), cz - 2 }, AIR);
    // Бойницы: проём в стене через каждые шесть блоков, по середине
    // каждой стороны — свет внутрь и вид с лестницы.
    for (i32 y = g + 3; y < top; y += 6) {
        p.put({ cx + WALL_R, y, cz }, AIR);
        p.put({ cx - WALL_R, y, cz }, AIR);
        p.put({ cx, y, cz + WALL_R }, AIR);
        p.put({ cx, y, cz - WALL_R }, AIR);
    }
    // Площадка и зубцы.
    p.fill({ cx - WALL_R, top, cz - WALL_R }, { cx + WALL_R, top, cz + WALL_R }, BRICK);
    p.fill({ cx - WALL_R, top + 1, cz - WALL_R }, { cx + WALL_R, top + 4, cz + WALL_R }, AIR);
    for (i32 ox = -WALL_R; ox <= WALL_R; ++ox)
        for (i32 oz = -WALL_R; oz <= WALL_R; ++oz)
            if (std::max(std::abs(ox), std::abs(oz)) == WALL_R && ((ox + oz) & 1) == 0)
                p.put({ cx + ox, top + 1, cz + oz }, BRICK);
    // Ступени: первая — над землёй у двери, последняя — вровень с
    // площадкой. Над тремя ступенями перед ней площадка вырезана, иначе
    // поднимающийся упирается в неё головой (то же правило, что у
    // ярусов дерева, treedung::floorHole).
    const i32 steps = top - g + 1;
    for (i32 k = 0; k < steps; ++k) {
        i32 sx, sz;
        dungeon::ringCell(k, sx, sz);
        p.put({ cx + sx, g + k, cz + sz }, PLANK);
    }
    for (i32 j = 1; j <= 3; ++j) {
        i32 sx, sz;
        dungeon::ringCell(steps - 1 - j, sx, sz);
        p.put({ cx + sx, top, cz + sz }, AIR);
    }
    // Свет внутри — фонарь в столбе через каждые восемь блоков, и
    // фонарь на столбе над площадкой: тот самый огонь, по которому
    // башню находят ночью.
    for (i32 y = g + 4; y < top; y += 8) p.put({ cx + 2, y, cz }, LANTERN);
    porchPlan(p, cx, cz, g);
    p.put({ cx, top + 1, cz }, BRICK);
    p.put({ cx, top + 2, cz }, LANTERN);
    return p;
}

// Руина — остатки дома, а не россыпь камней.
//
// Прежде на её месте лежали случайные камни в круге радиусом шесть: с
// дороги это читалось как скалы, и рассказ «клад замурован под
// руинами» вёл к месту, которое руиной никто бы не назвал. Теперь —
// стены по периметру 11x9 из тёсаного камня вперемешку с простым,
// высотой от основания до четырёх блоков: где-то обвалились совсем,
// углы держатся выше всего. Проём на месте двери, внутри щебень, вокруг
// — упавшие камни.
BuildingPlan ruinPlan(const TerrainGenerator& terrain, i32 cx, i32 cz, u32 seed, bool sign) {
    BuildingPlan p;
    const u32 h = seed;
    // Вдоль какой оси дом длиннее — от хэша, чтобы руины не были
    // одинаковы.
    const bool wide = (h >> 3) & 1u;
    const i32 hx = wide ? 5 : 4, hz = wide ? 4 : 5;
    p.floorY = terrain.reliefHeight(cx, cz);
    for (i32 dx = -hx - 3; dx <= hx + 3; ++dx)
        for (i32 dz = -hz - 3; dz <= hz + 3; ++dz) {
            const i32 wx = cx + dx, wz = cz + dz;
            const u32 r = hashXYZ(wx, 0, wz, h);
            const i32 s = terrain.reliefHeight(wx, wz);
            const bool inside = std::abs(dx) < hx && std::abs(dz) < hz;
            const bool wall = !inside && std::abs(dx) <= hx && std::abs(dz) <= hz;
            if (wall) {
                const bool corner = std::abs(dx) == hx && std::abs(dz) == hz;
                i32 height = corner ? 3 + (i32)(r % 3u) : (i32)(r % 5u);
                // Проём двери — посередине стороны −Z.
                if (dz == -hz && std::abs(dx) <= 1) height = 0;
                for (i32 y = 0; y < height; ++y) {
                    const u32 k = hashXYZ(wx, y, wz, h ^ 0xB71Cu);
                    p.put({ wx, s + y, wz }, (k & 3u) == 0u ? STONE : BRICK);
                }
            } else if (inside) {
                // Пол дома зарос, местами щебень.
                if ((r & 3u) == 0u) p.put({ wx, s - 1, wz }, GRAVEL);
            } else if ((r & 15u) == 0u) {
                // Упавшие камни снаружи.
                p.put({ wx, s, wz }, (r & 16u) ? BRICK : STONE);
            }
        }
    // Знак Резонанса — середина задней стены цела в пять блоков: кладка,
    // от углов к середине — базальт, в середине — золотая жила. Читается
    // с порога: дверь — напротив, в стене −Z.
    if (sign) {
        const i32 R = RUIN_SIGN_HALF;
        // Рисунок — от одного основания, иначе на склоне он ломается по
        // столбцам: от самой высокой земли под ним, чтобы ни один ряд не
        // ушёл в грунт, а прежняя стена (до четырёх блоков над своей
        // землёй) не торчала над знаком; где земля ниже — под ним кладка.
        i32 s0 = terrain.reliefHeight(cx, cz + hz);
        for (i32 dx = -R; dx <= R; ++dx) s0 = std::max(s0, terrain.reliefHeight(cx + dx, cz + hz));
        for (i32 dx = -R; dx <= R; ++dx) {
            const i32 wx = cx + dx, wz = cz + hz;
            const i32 s = s0;
            for (i32 y = terrain.reliefHeight(wx, wz); y < s0; ++y) p.put({ wx, y, wz }, BRICK);
            for (i32 y = 0; y <= 2 * R; ++y) {
                const i32 dy = y - R;
                u16 b = BRICK;
                if (dx == 0 && dy == 0)                 b = GOLD_ORE;
                else if (std::abs(dx) == std::abs(dy)) b = BASALT;
                p.put({ wx, s + y, wz }, b);
            }
        }
    }
    return p;
}

// Алтарь: каменная площадка 3x3, колонна и «кристалл» над ней.
BuildingPlan altarPlan(const TerrainGenerator& terrain, i32 cx, i32 cz) {
    BuildingPlan p;
    const i32 wy = terrain.reliefHeight(cx, cz);
    p.floorY = wy;
    p.fill({ cx - 1, wy, cz - 1 }, { cx + 1, wy, cz + 1 }, STONE);
    p.fill({ cx - 1, wy + 1, cz - 1 }, { cx + 1, wy + 2, cz + 1 }, AIR);
    p.fill({ cx, wy + 1, cz }, { cx, wy + 2, cz }, STONE);
    p.put({ cx, wy + 3, cz }, LAVA);
    return p;
}

// Подземелье: зал босса, комнаты и ходы на глубине 10–17 блоков по
// раскладке (world/dungeon.h, ROADMAP 3.2.10), вход — колодец с
// винтовой лестницей и сторожка над ним.
BuildingPlan dungeonPlan(const TerrainGenerator& terrain, i32 cx, i32 cz, u32 seed) {
    BuildingPlan p;
    const DungeonLayout layout = dungeonLayout(cx, cz, seed);
    const i32 y0 = layout.floorY;
    // Площадка под колодцем — высотой с прежние залы: лестница
    // спускается в неё последними витками.
    const i32 y1 = y0 + 8;
    p.floorY = y0;
    dungeonBlocks(p, layout, seed);

    // ---- Вход: колодец с винтовой лестницей и сторожка над ним ----
    //
    // Без него подземелье было замурованным: зал с боссом в десяти
    // блоках над коренной породой и ни одного хода наверх. Там, где
    // вход пришёлся бы в воду или на обрыв, подземелье остаётся
    // прежним — запечатанным; у подземелья среза вход есть всегда (по
    // нему срез и выбирает место, slice.cpp).
    const glm::ivec2 door = dungeonEntrance({ cx, y0, cz }, seed);
    if (!dungeonEntranceFits(terrain, door.x, door.y)) return p;
    using dungeon::WALL_R;
    using dungeon::STAIR_R;
    const i32 g = terrain.reliefHeight(door.x, door.y);   // первый воздух
    const i32 ex = door.x, ez = door.y;
    // Площадка внизу: открыта во всю ширину колодца, к ней выходит
    // коридор.
    p.fill({ ex - WALL_R, y0 - 1, ez - WALL_R }, { ex + WALL_R, y0 - 1, ez + WALL_R }, STONE);
    p.fill({ ex - WALL_R, y0, ez - WALL_R }, { ex + WALL_R, y1 + 1, ez + WALL_R }, AIR);
    // Колодец: стена, кольцо лестницы, сплошной столб.
    if (y1 + 2 <= g - 1) {
        p.fill({ ex - WALL_R, y1 + 2, ez - WALL_R }, { ex + WALL_R, g - 1, ez + WALL_R }, BRICK);
        p.fill({ ex - STAIR_R, y1 + 2, ez - STAIR_R }, { ex + STAIR_R, g - 1, ez + STAIR_R }, AIR);
        p.fill({ ex - STAIR_R + 1, y1 + 2, ez - STAIR_R + 1 },
               { ex + STAIR_R - 1, g - 1, ez + STAIR_R - 1 }, STONE);
    }
    // Над землёй — сторожка: невысокая кладка с проходом и столбы по
    // углам с факелами, видно издалека.
    p.fill({ ex - WALL_R, g, ez - WALL_R }, { ex + WALL_R, g + 3, ez + WALL_R }, AIR);
    p.ring(ex, ez, WALL_R, g, g + 1, BRICK);
    p.fill({ ex + WALL_R, g, ez - 3 }, { ex + WALL_R, g + 1, ez - 2 }, AIR);   // проход
    for (i32 sx : { -WALL_R, WALL_R })
        for (i32 sz : { -WALL_R, WALL_R }) {
            p.put({ ex + sx, g + 2, ez + sz }, BRICK);
            p.put({ ex + sx, g + 3, ez + sz }, TORCH);
        }
    // Под проходом — твёрдое: стена ниже земли продолжает кладку, и
    // порог не проваливается.
    p.ring(ex, ez, WALL_R, g - 1, g - 1, BRICK);
    // Ступени: первая — вровень с землёй у прохода (ringCell(0) — рядом
    // с ним), каждая следующая — на блок ниже, до пола площадки.
    for (i32 k = 0; g - 1 - k >= y0; ++k) {
        i32 sx, sz;
        dungeon::ringCell(k, sx, sz);
        p.put({ ex + sx, g - 1 - k, ez + sz }, PLANK);
    }
    porchPlan(p, ex, ez, g);
    // Свет: фонарь на столбе у входа и по столбу вниз — в колодце
    // темно, и в темноте заводятся твари.
    p.put({ ex, g, ez }, STONE);
    p.put({ ex, g + 1, ez }, LANTERN);
    for (i32 y = g - 8; y > y1 + 2; y -= 8) p.put({ ex + 2, y, ez }, LANTERN);
    return p;
}

// ============================================================
// Публичный запрос подземелий: та же детерминированная раскладка,
// что использует applyStructures, но без генерации вокселей.
// ============================================================
bool treeDungeonSiteFits(const TerrainGenerator& terrain, i32 x, i32 z) {
    return treedung::siteFits(terrain, x, z);
}

TreeDungeonLayout treeDungeonLayout(u32 seed) {
    const treedung::Shape sh = treedung::shapeOf(seed);
    TreeDungeonLayout l;
    l.hallDy        = treedung::topFloorDy(sh);
    l.rampFrom      = sh.rampFrom;
    l.rampTo        = sh.rampTo;
    l.rampAngleFrom = sh.rampA;
    l.rampAngleTo   = sh.rampA + sh.rampDelta;
    return l;
}

f32 treeTrunkRadius(u32 seed, i32 dy, f32 ang) {
    return treedung::outerR(treedung::shapeOf(seed), dy, ang);
}

bool insideTreeTrunk(u32 seed, i32 dy, i32 dx, i32 dz) {
    const treedung::Shape sh = treedung::shapeOf(seed);
    // Ниже земли у оси — корни и подвал: подземелье и так (underground);
    // выше вершины ствола — крона, не зал.
    if (dy < -1 || dy > sh.height) return false;
    const f32 r = treedung::outerR(sh, dy, treedung::angleOf(dx, dz));
    return (f32)(dx * dx + dz * dz) <= r * r;
}

DungeonSite treeDungeonAt(i32 superX, i32 superZ, u64 worldSeed,
                          const TerrainGenerator* terrain)
{
    DungeonSite site;
    const structs::Layout L = structs::layoutFor(superX, superZ, worldSeed);
    if (L.kind != structs::TreeDungeon) return site;

    const i32 cx = (L.minBlock.x + L.maxBlock.x) / 2;
    const i32 cz = (L.minBlock.z + L.maxBlock.z) / 2;
    site.seed = L.seed;
    if (!terrain) {
        // Только место по сетке: площадке под деревом (earthworks)
        // рельеф ещё не известен, она судит природную землю сама.
        site.exists = true;
        site.center = { cx, 0, cz };
        return site;
    }
    // Тот же отказ, что и в stampTreeDungeon: дерева здесь не выросло,
    // значит и зала нет. Две копии условия разошлись бы молча, поэтому
    // условие — одно (treeDungeonSiteFits).
    if (!treeDungeonSiteFits(*terrain, cx, cz)) return site;
    const i32 ground = terrain->reliefHeight(cx, cz);

    site.exists = true;
    // Пол зала лежит блоком НИЖЕ отметки: стоят на нём, а не в нём.
    // Высота зала — от облика дерева: у каждого своя.
    site.center = { cx, ground + treedung::topFloorDy(treedung::shapeOf(L.seed)), cz };
    return site;
}

namespace {

/// Зерно k-го варианта раскладки подземелья: нулевой — зерно ячейки,
/// прочие — от него по ключу (Р7: без общего генератора).
u32 dungeonVariantSeed(u32 seed, u32 k) {
    return k == 0 ? seed : (u32)sim::mix64(((u64)seed << 8) ^ (u64)k ^ 0xD06E0ull);
}

DungeonSite dungeonAtUncached(i32 superX, i32 superZ, u64 worldSeed, const TerrainGenerator& terrain) {
    DungeonSite site;
    const structs::Layout L = structs::layoutFor(superX, superZ, worldSeed);
    if (L.kind != structs::Dungeon) return site;
    const i32 cx = (L.minBlock.x + L.maxBlock.x) / 2;
    const i32 cz = (L.minBlock.z + L.maxBlock.z) / 2;
    for (u32 k = 0; k < DUNGEON_VARIANTS; ++k) {
        const u32 seed = dungeonVariantSeed(L.seed, k);
        // Зал босса — пол раскладки подземелья (dungeonLayout).
        const glm::ivec3 hall{ cx, dungeonFloorY(seed), cz };
        const glm::ivec2 door = dungeonEntrance(hall, seed);
        if (!dungeonEntranceFits(terrain, door.x, door.y)) continue;
        site.exists = true;
        site.seed   = seed;
        site.slice  = inSliceArea(superX, superZ)
                   && slicePlan(worldSeed).roleOf(superX, superZ) == SliceRole::Dungeon;
        site.center = hall;
        return site;
    }
    return site;
}

} // namespace

DungeonSite dungeonAt(i32 superX, i32 superZ, u64 worldSeed, const TerrainGenerator& terrain) {
    // Память на поток, как у villageAt: подземелье спрашивают спавнер,
    // ловушки и сюжет каждый такт, а вход — десяток выборок рельефа на
    // вариант.
    struct Memo {
        u64 worldSeed = 0, terrainSeed = 0;
        i32 sx = 0, sz = 0;
        bool valid = false;
        DungeonSite site;
    };
    static thread_local Memo memo[256];
    Memo& m = memo[hashXZ(superX, superZ, 0xD06E1ull) & 255u];
    if (m.valid && m.sx == superX && m.sz == superZ && m.worldSeed == worldSeed &&
        m.terrainSeed == terrain.seed())
        return m.site;
    m.site = dungeonAtUncached(superX, superZ, worldSeed, terrain);
    m.worldSeed = worldSeed;
    m.terrainSeed = terrain.seed();
    m.sx = superX;
    m.sz = superZ;
    m.valid = true;
    return m.site;
}

const char* villageStyleName(VillageStyle s) {
    switch (s) {
        case VillageStyle::Farmstead:  return "Farmstead";
        case VillageStyle::Stonemason: return "Stonemason village";
        case VillageStyle::Garrison:   return "Garrison";
        case VillageStyle::Woodland:   return "Woodland hamlet";
        default:                       return "Village";
    }
}

VillageMaterials villageMaterialsOf(VillageStyle s) {
    switch (s) {
        // Каменная: тёсаная кладка, кровля из доски.
        case VillageStyle::Stonemason: return { BRICK, WOOD,  PLANK };
        // Сторожевая: кладка и кладка, без единой доски в стене.
        case VillageStyle::Garrison:   return { BRICK, BRICK, PLANK };
        // Лесная: бревенчатые стены под соломой.
        case VillageStyle::Woodland:   return { WOOD,  WOOD,  THATCH };
        // Хлебная: доска и солома.
        default:                       return { PLANK, WOOD,  THATCH };
    }
}

namespace {

/// Уклад по одному зерну — четвёртая деревня из четырёх и деревня,
/// которую спросили без генератора.
VillageStyle villageStyleBySeed(u32 villageSeed) {
    // Сдвиг на шестнадцать: младшие биты того же хэша уже разобраны
    // раскладкой (размер, смещение, число домов). Взять их ещё раз
    // значило бы связать уклад с размером деревни намертво.
    return (VillageStyle)((villageSeed >> 16) % (u32)VillageStyle::Count);
}

} // namespace

VillageStyle villageStyleOf(u32 villageSeed, const TerrainGenerator& terrain, i32 cx, i32 cz) {
    // Старшие биты — свой уклад или любой: младшие у раскладки, 16–17 —
    // у уклада по зерну.
    if (((villageSeed >> 28) & 3u) == 0u) return villageStyleBySeed(villageSeed);
    auto biome = [&](i32 x, i32 z) { return terrain.naturalColumn(x, z).climate.biome; };
    constexpr i32 NEAR = 128;
    for (const glm::ivec2 o : { glm::ivec2(0), glm::ivec2(NEAR, 0), glm::ivec2(-NEAR, 0),
                                glm::ivec2(0, NEAR), glm::ivec2(0, -NEAR) }) {
        const BiomeId b = biome(cx + o.x, cz + o.y);
        if (b == Blight || b == Volcanic) return VillageStyle::Garrison;
    }
    switch (biome(cx, cz)) {
        case Forest:
        case Taiga:
        case Swamp:     return VillageStyle::Woodland;
        case Mountains:
        case Desert:
        case Tundra:    return VillageStyle::Stonemason;
        default:        return VillageStyle::Farmstead;
    }
}

namespace {

VillageSite villageAtUncached(i32 superX, i32 superZ, u64 worldSeed,
                              const TerrainGenerator* terrain);

/// Второй уровень памяти деревень — общий для потоков. Рабочие потоки
/// считают деревни вокруг каждого чанка, а главный поток прежде считал
/// те же ячейки заново: первая цель сюжета спрашивает 7×7 ячеек вокруг
/// участника, и такт с ней стоил 63 мс на хосте (`soak`, LOOP-001).
/// Ответ тот же — деревня чистая функция ключа; считают вне замка,
/// чтобы поток не ждал чужой долгой деревни. Предел — только цена:
/// переполненная память забывается целиком и наполняется заново.
struct VillageKey {
    u64  worldSeed = 0, terrainSeed = 0;
    i32  sx = 0, sz = 0;
    bool withTerrain = false;
    bool operator==(const VillageKey& o) const {
        return worldSeed == o.worldSeed && terrainSeed == o.terrainSeed && sx == o.sx &&
               sz == o.sz && withTerrain == o.withTerrain;
    }
};

struct VillageKeyHash {
    usize operator()(const VillageKey& k) const {
        u64 h = k.worldSeed * 0x9E3779B97F4A7C15ull ^ k.terrainSeed;
        h ^= (u64)(u32)k.sx * 0xC2B2AE3D27D4EB4Full;
        h ^= (u64)(u32)k.sz * 0x165667B19E3779F9ull;
        return (usize)(h ^ (h >> 29) ^ (k.withTerrain ? 0x5bd1e995ull : 0ull));
    }
};

constexpr usize SHARED_VILLAGES_MAX = 8192;

struct SharedVillages {
    std::mutex mu;
    std::unordered_map<VillageKey, VillageSite, VillageKeyHash> sites;
};

SharedVillages& sharedVillages() {
    static SharedVillages s;
    return s;
}

VillageSite villageAtShared(i32 superX, i32 superZ, u64 worldSeed,
                            const TerrainGenerator* terrain) {
    const VillageKey key{ worldSeed, terrain ? terrain->seed() : 0, superX, superZ,
                          terrain != nullptr };
    SharedVillages& sv = sharedVillages();
    {
        const std::lock_guard<std::mutex> lock(sv.mu);
        const auto it = sv.sites.find(key);
        if (it != sv.sites.end()) return it->second;
    }
    const VillageSite site = villageAtUncached(superX, superZ, worldSeed, terrain);
    const std::lock_guard<std::mutex> lock(sv.mu);
    if (sv.sites.size() >= SHARED_VILLAGES_MAX) sv.sites.clear();
    sv.sites.emplace(key, site);
    return site;
}

} // namespace

VillageSite villageAt(i32 superX, i32 superZ, u64 worldSeed,
                      const TerrainGenerator* terrain) {
    // Память на поток.
    //
    // Деревня — чистая функция клетки и мира, а спрашивают её одни и
    // те же десятки раз на чанк: каждое дерево и каждый куст
    // сверяется с дорогами, а дороги — это двадцать пять клеток
    // вокруг и по три деревни на клетку. У каждой деревни — девять
    // выборок рельефа. Замер: семьдесят процентов цены чанка уходило
    // сюда, на одни и те же ответы.
    //
    // Ключ — клетка, зерно мира и зерно генератора: рельеф полностью
    // задаётся своим зерном, поэтому пересозданный генератор того же
    // мира отвечает так же. Промах — к общей памяти потоков
    // (villageAtShared), и только потом — счёт.
    struct Memo {
        u64 worldSeed = 0, terrainSeed = 0;
        i32 sx = 0, sz = 0;
        bool withTerrain = false, valid = false;
        VillageSite site;
    };
    static thread_local Memo memo[512];
    const u64 tSeed = terrain ? terrain->seed() : 0;
    const u32 slot = hashXZ(superX, superZ, 0x51A6E5ULL) & 511u;
    Memo& m = memo[slot];
    if (m.valid && m.sx == superX && m.sz == superZ && m.worldSeed == worldSeed &&
        m.withTerrain == (terrain != nullptr) && m.terrainSeed == tSeed)
        return m.site;

    const VillageSite site = villageAtShared(superX, superZ, worldSeed, terrain);
    m.worldSeed = worldSeed;
    m.terrainSeed = tSeed;
    m.sx = superX;
    m.sz = superZ;
    m.withTerrain = terrain != nullptr;
    m.valid = true;
    m.site = site;
    return site;
}

namespace {

VillageSite villageAtUncached(i32 superX, i32 superZ, u64 worldSeed,
                              const TerrainGenerator* terrain) {
    VillageSite site;
    const structs::Layout L = structs::layoutFor(superX, superZ, worldSeed);
    if (L.kind != structs::Village) return site;

    const i32 cx = (L.minBlock.x + L.maxBlock.x) / 2;
    const i32 cz = (L.minBlock.z + L.maxBlock.z) / 2;

    // Деревня строится на суше и не на круче (villagePadFit,
    // earthworks.h): по природной земле — площадку под неё ровняет
    // сама колонка рельефа, и та спрашивает деревню.
    VillagePadFit pad;
    if (terrain) {
        pad = villagePadFit(*terrain, cx, cz, L.seed);
        if (!pad.ok) return site;
        std::copy(std::begin(pad.belt), std::end(pad.belt), std::begin(site.belt));
    }

    site.exists = true;
    site.seed   = L.seed;
    site.style  = terrain ? villageStyleOf(L.seed, *terrain, cx, cz) : villageStyleBySeed(L.seed);
    // Колодец ставится ровно в середину раскладки — там же, где его
    // рисует stampVillage, на высоту площадки: внутри следа деревни
    // земля ровно на ней.
    //
    // Высота раньше отдавалась нулём, и спрашивающий не мог узнать,
    // где колодец стоит: точка возрождения по такому ответу ушла бы
    // под мир. Без генератора её не узнать, поэтому нуль остаётся
    // только когда его не передали.
    site.center = { cx, terrain ? pad.level : 0, cz };
    return site;
}

} // namespace

// Раскладка структур смотрит только на хэш, поэтому деревни исправно
// вырастали в океане: дома по колено в воде, дорожки на дне, жители
// посреди моря. Проверяется не только центр — кольцо домов радиусом
// до 36 не должно уходить под воду, — а с 12 октября 2026 ещё и
// крутизна: площадка не на круче и не на уступе (earthworks.h).
bool villageGroundFits(const TerrainGenerator& terrain, i32 cx, i32 cz) {
    return villagePadFit(terrain, cx, cz, 0).ok;
}

// ============================================================
// Болотные бочаги
// ============================================================
//
// Болото было болотом только по имени: та же трава, тот же рельеф,
// разве что суше на два блока и деревья сухие. Стоячая вода — то
// единственное, по чему болото узнают с первого взгляда.
void applySwampPools(Chunk& chunk, const FeatureContext& ctx) {
    const auto& terrain = *ctx.terrain;
    const i32 bx0 = chunk.coord.x * CHUNK_SIZE;
    const i32 bz0 = chunk.coord.z * CHUNK_SIZE;

    // Дёшево: биом спрашивается ОДИН раз на чанк, по его середине.
    // Побочный эффект тут в пользу — бочаги кончаются на границе
    // чанка, и берег выходит рваным, как ему и положено.
    const i32 midX = bx0 + CHUNK_SIZE / 2;
    const i32 midZ = bz0 + CHUNK_SIZE / 2;
    if (terrain.biomeAt(midX, midZ) != Swamp) return;

    for (i32 lz = 0; lz < CHUNK_SIZE; ++lz)
        for (i32 lx = 0; lx < CHUNK_SIZE; ++lx) {
            const i32 wx = bx0 + lx, wz = bz0 + lz;

            // Пятна воды, а не рябь по всему болоту: хэш по клетке
            // четыре на четыре даёт бочаги, по которым можно обойти.
            const u32 h = hashXZ(wx >> 2, wz >> 2, ctx.seed ^ 0x5A4A6);
            if ((h & 0xFF) >= 96) continue;

            bool wet = false;
            const i32 top = ctx.groundAt(lx, lz, wx, wz, &wet);
            if (wet) continue;
            if (top <= TerrainGenerator::SEA_LEVEL) continue;
            if (top >= CHUNK_SIZE_Y - 4) continue;
            // Бочаги льются после построек и дорог, а земля здесь —
            // до них: под домом, вставшим на клетку бочага, вода
            // заливала пол и нижний ряд стен. Колонку, где постройка
            // или дорога сменили землю или то, что на ней, бочаг
            // обходит.
            if (ctx.bare) {
                const usize k = ((usize)lx * CHUNK_SIZE + lz) * 2;
                if (chunk.at(lx, top - 1, lz) != ctx.bare[k] || chunk.at(lx, top, lz) != ctx.bare[k + 1])
                    continue;
            }

            // Бочаг в один-два блока глубиной. Глубже — это уже
            // озеро, и в него придётся плыть, а по болоту ходят.
            const i32 depth = 1 + (i32)((h >> 8) & 1);
            for (i32 d = 0; d < depth; ++d)
                put(chunk, lx, top - 1 - d, lz, WATER);
            // Дно илистое: под водой болота не камень.
            put(chunk, lx, top - 1 - depth, lz, DIRT);
        }
}

// ============================================================
// Тайники под руинами
// ============================================================
namespace treasure {

constexpr i32 DEPTH    = 6;   ///< на сколько ниже поверхности
constexpr i32 HALF     = 2;   ///< полкамеры: 5x5
constexpr i32 HEIGHT   = 3;

} // namespace treasure

bool treasureGroundFits(i32 surface) {
    if (surface < TerrainGenerator::SEA_LEVEL + 4) return false;
    // Камера целиком должна помещаться выше коренной породы.
    return surface - treasure::DEPTH - treasure::HEIGHT >= 4;
}

TreasureSite treasureAt(i32 superX, i32 superZ, u64 worldSeed,
                        const TerrainGenerator* terrain)
{
    TreasureSite site;
    if (!terrain) return site;

    // Клад лежит под руинами. Не потому, что так красивее, а потому
    // что клад в чистом поле не находят: его находят по рассказу, а
    // рассказывают про место, у которого есть имя.
    const structs::Layout L = structs::layoutFor(superX, superZ, worldSeed);
    if (L.kind != structs::Ruin) return site;

    const i32 cx = (L.minBlock.x + L.maxBlock.x) / 2;
    const i32 cz = (L.minBlock.z + L.maxBlock.z) / 2;
    // Только под стоящей руиной: без неё клад лежал бы в чистом поле.
    if (!ruinGroundFits(*terrain, cx, cz)) return site;
    const i32 top = terrain->reliefHeight(cx, cz);
    if (!treasureGroundFits(top)) return site;

    site.exists = true;
    site.seed   = L.seed;
    site.center = { cx, top - treasure::DEPTH, cz };
    return site;
}

RuinSite ruinAt(i32 superX, i32 superZ, u64 worldSeed,
                const TerrainGenerator* terrain)
{
    RuinSite site;
    if (!terrain) return site;
    const structs::Layout L = structs::layoutFor(superX, superZ, worldSeed);
    if (L.kind != structs::Ruin) return site;
    // Та же середина, что у stampRuin и treasureAt.
    const i32 cx = (L.minBlock.x + L.maxBlock.x) / 2;
    const i32 cz = (L.minBlock.z + L.maxBlock.z) / 2;
    if (!ruinGroundFits(*terrain, cx, cz)) return site;
    site.exists = true;
    site.center = { cx, terrain->reliefHeight(cx, cz), cz };
    return site;
}

TreasureSite nearestTreasure(const glm::ivec3& from, u64 worldSeed,
                             const TerrainGenerator* terrain,
                             i32 maxBlocks)
{
    TreasureSite best;
    i64 bestD2 = (i64)maxBlocks * maxBlocks;

    const i32 reach = maxBlocks / structs::SUPER_BLOCKS + 1;
    const i32 sc0x = (i32)std::floor((f32)from.x / (f32)structs::SUPER_BLOCKS);
    const i32 sc0z = (i32)std::floor((f32)from.z / (f32)structs::SUPER_BLOCKS);

    for (i32 dz = -reach; dz <= reach; ++dz)
        for (i32 dx = -reach; dx <= reach; ++dx) {
            const TreasureSite t = treasureAt(sc0x + dx, sc0z + dz,
                                              worldSeed, terrain);
            if (!t.exists) continue;
            const i64 ddx = t.center.x - from.x;
            const i64 ddz = t.center.z - from.z;
            const i64 d2 = ddx * ddx + ddz * ddz;
            if (d2 < bestD2) { bestD2 = d2; best = t; }
        }
    return best;
}

/// Камера тайника в своём чанке.
///
/// Замурована намеренно: ни хода, ни лестницы. Единственный способ
/// попасть внутрь — разобрать землю сверху, и ровно это делает клад
/// кладом, а не комнатой с сундуком.
static void applyTreasures(Chunk& c, const FeatureContext& ctx) {
    const i32 bx0 = c.coord.x * CHUNK_SIZE;
    const i32 bz0 = c.coord.z * CHUNK_SIZE;
    const i32 sc0x = (i32)std::floor((f32)bx0 / (f32)structs::SUPER_BLOCKS);
    const i32 sc0z = (i32)std::floor((f32)bz0 / (f32)structs::SUPER_BLOCKS);

    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            const TreasureSite t = treasureAt(sc0x + dx, sc0z + dz,
                                              ctx.seed, ctx.terrain);
            if (!t.exists) continue;
            const i32 reach = treasure::HALF + 1;
            if (bx0 + CHUNK_SIZE - 1 < t.center.x - reach ||
                bx0 > t.center.x + reach) continue;
            if (bz0 + CHUNK_SIZE - 1 < t.center.z - reach ||
                bz0 > t.center.z + reach) continue;

            const i32 y0 = t.center.y;
            const i32 y1 = y0 + treasure::HEIGHT - 1;
            for (i32 wz = t.center.z - reach; wz <= t.center.z + reach; ++wz)
                for (i32 wx = t.center.x - reach; wx <= t.center.x + reach; ++wx) {
                    const bool wall = std::abs(wx - t.center.x) > treasure::HALF ||
                                      std::abs(wz - t.center.z) > treasure::HALF;
                    for (i32 y = y0 - 1; y <= y1 + 1; ++y) {
                        const bool cap = (y < y0 || y > y1);
                        putWorld(c, wx, y, wz, (wall || cap) ? STONE : AIR, true);
                    }
                }

            // Золотая жила по углам пола: она и видна, и означает
            // «здесь копали не зря».
            const i32 g = treasure::HALF - 1;
            putWorld(c, t.center.x - g, y0, t.center.z - g, GOLD_ORE, true);
            putWorld(c, t.center.x + g, y0, t.center.z - g, GOLD_ORE, true);
            putWorld(c, t.center.x - g, y0, t.center.z + g, GOLD_ORE, true);
            putWorld(c, t.center.x + g, y0, t.center.z + g, GOLD_ORE, true);
            // Фонарь посередине: камера без света — чёрный куб.
            putWorld(c, t.center.x, y1, t.center.z, LANTERN, true);
        }
}

// ============================================================
// Провалы
// ============================================================
// ============================================================
//
// Обрыв, в который падают. Отвесные стены, дно глубоко внизу и
// каменный венец по краю: без венца дыра в траве читается как
// ошибка генератора, а не как место.
namespace {

/// Где провал БЫЛ БЫ — по одним хэшам, без запросов к рельефу.
/// Та же причина, что и у замка: спрашивают часто, а рельеф дорог.
bool sinkholeCandidate(i32 superX, i32 superZ, u64 worldSeed,
                       i32& outX, i32& outZ, i32& outR)
{
    // Провал живёт в своей ячейке и не делит её со структурой:
    // яма посреди деревни — это не опасность, это поломка. И не в
    // срезе: его ячейки уже заняты, в том числе логовом.
    if (structs::layoutFor(superX, superZ, worldSeed).kind != structs::None)
        return false;
    if (sliceRoleAt(superX, superZ, worldSeed) != SliceRole::Count) return false;

    const u32 h = hashXZ(superX, superZ, worldSeed ^ 0x5140);
    if ((h & 0xFF) >= 110) return false;

    outX = superX * structs::SUPER_BLOCKS + 40 + (i32)((h >> 8)  & 0x7F);
    outZ = superZ * structs::SUPER_BLOCKS + 40 + (i32)((h >> 15) & 0x7F);
    // Радиус 5..10: уже пяти — колодец, шире десяти — котлован, и
    // по краю его уже обходят, а не падают.
    outR = 5 + (i32)((h >> 23) & 0x5);
    return true;
}

} // namespace

SinkholeSite sinkholeAt(i32 superX, i32 superZ, u64 worldSeed,
                        const TerrainGenerator* terrain)
{
    SinkholeSite site;
    if (!terrain) return site;

    i32 cx = 0, cz = 0, r = 0;
    if (!sinkholeCandidate(superX, superZ, worldSeed, cx, cz, r)) return site;

    // Не в начале пути. Провал блоков почти не ставит — он вырезает
    // их, — поэтому с краю он не виден до последнего шага, а дно у
    // него на двадцати блоках над коренной породой. Первая же
    // пробежка от точки появления не должна кончаться падением.
    if (structs::isHomeCell(superX, superZ)) return site;

    const i32 wy = terrain->reliefHeight(cx, cz);
    // На суше и повыше моря: провал в океане — это просто океан.
    if (wy < TerrainGenerator::SEA_LEVEL + 8) return site;

    site.exists = true;
    site.center = { cx, wy, cz };
    site.radius = r;
    // Дно на двадцати блоках над коренной породой: глубже — и падение
    // убивает всегда, мельче — и это яма, а не обрыв.
    site.bottom = 20;
    return site;
}

/// Провалы своего чанка: колонка за колонкой, как и замок.
static void applySinkholes(Chunk& c, const FeatureContext& ctx) {
    const i32 bx0 = c.coord.x * CHUNK_SIZE;
    const i32 bz0 = c.coord.z * CHUNK_SIZE;
    const i32 sc0x = (i32)std::floor((f32)bx0 / (f32)structs::SUPER_BLOCKS);
    const i32 sc0z = (i32)std::floor((f32)bz0 / (f32)structs::SUPER_BLOCKS);

    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            i32 px = 0, pz = 0, pr = 0;
            if (!sinkholeCandidate(sc0x + dx, sc0z + dz, ctx.seed, px, pz, pr))
                continue;
            // Задевает ли провал этот чанк? Венец шире устья на блок.
            const i32 reach = pr + 1;
            if (bx0 + CHUNK_SIZE - 1 < px - reach || bx0 > px + reach) continue;
            if (bz0 + CHUNK_SIZE - 1 < pz - reach || bz0 > pz + reach) continue;

            const SinkholeSite s = sinkholeAt(sc0x + dx, sc0z + dz, ctx.seed,
                                              ctx.terrain);
            if (!s.exists) continue;

            for (i32 lz = 0; lz < CHUNK_SIZE; ++lz)
                for (i32 lx = 0; lx < CHUNK_SIZE; ++lx) {
                    const i32 wx = bx0 + lx, wz = bz0 + lz;
                    const i32 ddx = wx - s.center.x, ddz = wz - s.center.z;
                    const i32 d2 = ddx * ddx + ddz * ddz;
                    const i32 rr = s.radius * s.radius;
                    if (d2 > (s.radius + 1) * (s.radius + 1)) continue;

                    // Высоту берём из УЖЕ ПОСЧИТАННЫХ колонок чанка,
                    // а не спрашиваем генератор заново: своя колонка
                    // лежит рядом и стоит ноль, а запрос к рельефу —
                    // семьсот наносекунд, и на три сотни колонок
                    // устья это четверть миллисекунды на чанк.
                    const i32 top = ctx.columnAt(lx, lz, wx, wz).surface;
                    if (d2 <= rr) {
                        // Устье: вниз до дна — пусто.
                        for (i32 y = s.bottom; y <= top + 2; ++y)
                            putWorld(c, wx, y, wz, AIR, true);
                        // Дно каменное: провалиться сквозь него в
                        // пещеру — уже не обрыв, а дыра в мире.
                        putWorld(c, wx, s.bottom - 1, wz, STONE, true);
                    } else {
                        // Венец.
                        putWorld(c, wx, top - 1, wz, STONE, true);
                    }
                }
        }
}

// ============================================================
// Замки Чёрного леса
// ============================================================
// ============================================================
//
// Огромная постройка, а не домик: стена в семьдесят блоков по
// стороне, четыре угловые башни и донжон посередине.
//
// Строится ПО КОЛОНКАМ своего чанка, а не обходом всего замка. Обход
// всего — это сто тысяч записей на каждый из чанков, которые замок
// задевает, и почти все мимо: putWorld их отбросит, но перебрать
// успеет. Колонка своего чанка даёт ровно 32x32 и ни одной лишней.
namespace castle {

constexpr i32 HALF      = CASTLE_HALF;  ///< внешний край кольца стен
constexpr i32 WALL_H    = 9;    ///< высота стены над двором
constexpr i32 TOWER_R   = 5;    ///< полбашни (11x11)
constexpr i32 TOWER_OFF = HALF - 4;  ///< где стоят башни от середины
constexpr i32 TOWER_H   = 17;
constexpr i32 KEEP_HALF = 9;    ///< полдонжона (19x19)
constexpr i32 KEEP_H    = 22;
constexpr i32 FLOOR_STEP = 6;   ///< этаж донжона через столько блоков
constexpr i32 GATE_HALF = 2;    ///< полширины ворот
constexpr i32 GATE_H    = 6;

inline i32 cheb(i32 a, i32 b) { return std::max(std::abs(a), std::abs(b)); }

/// Одна колонка замка. dx, dz — смещение от середины донжона.
void column(Chunk& c, i32 wx, i32 wz, i32 dx, i32 dz, i32 base) {
    const i32 m = cheb(dx, dz);
    if (m > HALF) return;

    // ---- Площадка ----
    //
    // Замок стоит на ровном, иначе стена уходит в склон и ворота
    // оказываются под землёй. Три блока основания вниз и чистое небо
    // вверх на всю высоту донжона.
    for (i32 y = base - 3; y < base; ++y) putWorld(c, wx, y, wz, STONE, true);
    for (i32 y = base; y <= base + KEEP_H + 3; ++y) putWorld(c, wx, y, wz, AIR, true);

    // ---- Донжон ----
    if (m <= KEEP_HALF) {
        const bool wall = (cheb(dx, dz) == KEEP_HALF);
        if (wall) {
            for (i32 y = base; y <= base + KEEP_H; ++y)
                putWorld(c, wx, y, wz, STONE, true);
            // Бойницы: каждая четвёртая колонка, начиная со второго
            // этажа. Через одну — это уже не бойницы, а колоннада:
            // половина стены исчезает.
            if (((wx + wz) & 3) == 0) {
                for (i32 f = FLOOR_STEP; f < KEEP_H; f += FLOOR_STEP)
                    putWorld(c, wx, base + f + 2, wz, AIR, true);
            }
        } else {
            // Перекрытия. Лестницы внутри нет намеренно: донжон
            // пустой, и подниматься в нём пока некуда — пол на
            // каждом этаже держит крышу и делит объём.
            for (i32 f = FLOOR_STEP; f < KEEP_H; f += FLOOR_STEP)
                putWorld(c, wx, base + f, wz, PLANK, true);
            putWorld(c, wx, base + KEEP_H, wz, STONE, true);
            // Фонарь в каждом углу первого этажа: внутри донжона
            // иначе не видно ничего.
            if (std::abs(dx) == KEEP_HALF - 1 && std::abs(dz) == KEEP_HALF - 1)
                putWorld(c, wx, base + 1, wz, LANTERN, true);
        }
        return;
    }

    // ---- Башни ----
    const i32 tdx = std::abs(dx) - TOWER_OFF;
    const i32 tdz = std::abs(dz) - TOWER_OFF;
    if (std::abs(tdx) <= TOWER_R && std::abs(tdz) <= TOWER_R) {
        const bool shell = (cheb(tdx, tdz) == TOWER_R);
        if (shell) {
            for (i32 y = base; y <= base + TOWER_H; ++y)
                putWorld(c, wx, y, wz, STONE, true);
            if (((wx + wz) & 1) == 0)
                putWorld(c, wx, base + TOWER_H + 1, wz, STONE, true);
        } else {
            putWorld(c, wx, base + TOWER_H, wz, STONE, true);
            if (tdx == 0 && tdz == 0)
                putWorld(c, wx, base + 1, wz, LANTERN, true);
        }
        return;
    }

    // ---- Стена ----
    if (m >= HALF - 1) {
        for (i32 y = base; y <= base + WALL_H; ++y)
            putWorld(c, wx, y, wz, STONE, true);
        // Зубцы: через один. Стена без них читается как забор.
        if (((wx + wz) & 1) == 0)
            putWorld(c, wx, base + WALL_H + 1, wz, STONE, true);
        return;
    }

    // ---- Двор ----
    putWorld(c, wx, base - 1, wz, STONE, true);
}

/// Ворота прорезаются ПОСЛЕ стены.
///
/// Тот же урок, что и с лестницей в дереве: проход, прорезанный до
/// стены, стена и закладывает обратно.
void gate(Chunk& c, i32 wx, i32 wz, i32 dx, i32 dz, i32 base) {
    if (std::abs(dx) > GATE_HALF) return;
    if (dz < HALF - 1 || dz > HALF) return;
    for (i32 y = base; y < base + GATE_H; ++y)
        putWorld(c, wx, y, wz, AIR, true);
}

/// Дверь донжона — тоже после его стен.
void keepDoor(Chunk& c, i32 wx, i32 wz, i32 dx, i32 dz, i32 base) {
    if (std::abs(dx) > 1 || dz != KEEP_HALF) return;
    for (i32 y = base; y < base + 3; ++y)
        putWorld(c, wx, y, wz, AIR, true);
}

} // namespace castle

/// Где БЫЛ БЫ замок этой ячейки — по одним только хэшам.
///
/// Вынесено отдельно, потому что цена у двух половин разная на два
/// порядка: хэш стоит наносекунды, а «какой тут биом» — полный
/// пересчёт шума. Лес спрашивает про замок для каждого дерева и
/// каждого куста, девять ячеек на каждое: без дешёвой половины это
/// полторы тысячи запросов биома на чанк.
static bool castleCandidate(i32 superX, i32 superZ, u64 worldSeed,
                            i32& outX, i32& outZ)
{
    // Замок сюжета — в каждом мире, в середине его Чёрного леса
    // (story_sites.h, LOOP-001).
    if (const StoryBlight sb = storyBlight(worldSeed); sb.cell.x == superX && sb.cell.y == superZ) {
        outX = sb.center.x;
        outZ = sb.center.y;
        return true;
    }
    // Только пустые ячейки: рядом с деревней замок читался бы как её
    // часть, а он ничей. И не в срезе: замок в логове среза спорил бы
    // с ним за одно место.
    if (structs::layoutFor(superX, superZ, worldSeed).kind != structs::None)
        return false;
    if (sliceRoleAt(superX, superZ, worldSeed) != SliceRole::Count) return false;

    // Свой хэш — не тот, по которому решается логово: иначе замок и
    // логово никогда бы не встретились в одной ячейке, а должны бы.
    const u32 h = hashXZ(superX, superZ, worldSeed ^ 0xCA57);
    if ((h & 0xFF) >= 96) return false;

    // Середина ячейки с небольшим сдвигом: замок шириной в семьдесят
    // блоков, к краю ячейки его прижимать нельзя — он полезет в
    // соседнюю, где может стоять деревня.
    outX = superX * structs::SUPER_BLOCKS + 128 + (i32)((h >> 8)  & 0x1F) - 16;
    outZ = superZ * structs::SUPER_BLOCKS + 128 + (i32)((h >> 14) & 0x1F) - 16;
    return true;
}

CastleSite castleAt(i32 superX, i32 superZ, u64 worldSeed,
                    const TerrainGenerator* terrain)
{
    CastleSite site;
    if (!terrain) return site;

    i32 cx = 0, cz = 0;
    if (!castleCandidate(superX, superZ, worldSeed, cx, cz)) return site;

    // Замок стоит в Чёрном лесу, и только в нём. Пробуем несколько
    // мест в середине ячейки, а не одно: одна точка попадала в лес
    // по совпадению, и замок был в одном клочке порчи из двух-трёх —
    // при том, что порча сама по себе редкость. Порядок проб
    // неизменен, и все, кто спрашивает (лес, спавн, поиск), получают
    // одно и то же место.
    static const i32 TRY[5][2] = { { 0, 0 }, { 48, 32 }, { -40, 44 }, { 36, -46 }, { -46, -38 } };
    static_assert(48 <= CASTLE_SHIFT && 46 <= CASTLE_SHIFT, "смещение в пределах CASTLE_SHIFT");
    for (const auto& t : TRY) {
        const i32 x = cx + t[0], z = cz + t[1];
        const TerrainGenerator::Column col = terrain->column(x, z);
        if (col.climate.biome != Blight) continue;
        if (col.surface < TerrainGenerator::SEA_LEVEL + 3) continue;
        site.exists = true;
        site.center = { x, col.surface, z };
        return site;
    }
    return site;
}

// ============================================================
// Логова: области, где водится один-единственный вид
// ============================================================

LairSite lairAt(i32 superX, i32 superZ, u64 worldSeed,
                const TerrainGenerator* terrain)
{
    LairSite lair;
    if (!terrain) return lair;

    // Логово среза стоит там, где его поставил срез (slice.h); прочие
    // ячейки среза — не для логова.
    const SliceRole role = sliceRoleAt(superX, superZ, worldSeed);
    if (role != SliceRole::Count && role != SliceRole::Lair) return lair;

    // Только пустые ячейки сетки. Логово на деревне означало бы, что
    // деревня перестала быть местом, куда возвращаются.
    if (structs::layoutFor(superX, superZ, worldSeed).kind != structs::None)
        return lair;

    // И не в начале пути. Стен у логова нет, поэтому перебор точки
    // появления видит вокруг чистое поле — а в поле стая волков, и
    // первое, что узнаёт игрок о мире, это экран смерти.
    if (structs::isHomeCell(superX, superZ)) return lair;

    // Свой хэш, не структурный: иначе «пусто» и «логово» решались бы
    // одним числом, и всякая пустая ячейка стала бы логовом.
    const u32 h = hashXZ(superX, superZ, worldSeed ^ 0x1A12);

    i32 cx, cz;
    if (role == SliceRole::Lair) {
        // Место — от среза, род и радиус — от того же хэша, что у всех.
        const SliceSite& s = slicePlan(worldSeed).at(role);
        if (!s.exists) return lair;
        cx = s.center.x;
        cz = s.center.z;
    } else {
        // Логово — в каждой третьей пустой ячейке. Чаще — и мир
        // станет сплошным логовом; реже — игрок не встретит ни одного.
        if ((h & 0xFF) >= 85) return lair;
        const i32 baseX = superX * structs::SUPER_BLOCKS;
        const i32 baseZ = superZ * structs::SUPER_BLOCKS;
        cx = baseX + 64 + (i32)((h >> 8)  & 0x7F);   // 64..191
        cz = baseZ + 64 + (i32)((h >> 15) & 0x7F);
    }

    // Радиус 40..71. Меньше — логово проскакивается на бегу и не
    // читается как место; больше — оно накрывает соседнюю ячейку, и
    // два логова начинают спорить за одну точку.
    const f32 radius = 40.f + (f32)((h >> 22) & 0x1F);

    const i32 wy = terrain->reliefHeight(cx, cz);
    if (wy < TerrainGenerator::SEA_LEVEL + 2) return lair;

    lair.exists = true;
    lair.center = { cx, wy, cz };
    lair.radius = radius;
    // Вид — свой по месту в трёх случаях из четырёх (решение автора
    // 22 октября 2026; аудит связности, §3.2): волки — лес, тайга,
    // равнина, тундра; слизни — болото и берег; кости — пустыня, вулкан,
    // Чёрный лес; гоблины — горы и саванна. Четвёртое — любое, по
    // хэшу. Свой бросок, не из h: его биты уже у места и радиуса.
    if ((hashXZ(superX, superZ, worldSeed ^ 0x1A13) & 3u) != 0u) {
        switch (terrain->naturalColumn(cx, cz).climate.biome) {
            case Forest: case Taiga: case Plains: case Tundra:
                lair.kind = LairKind::Wolves;    break;
            case Swamp: case Beach: case Ocean:
                lair.kind = LairKind::Slimes;    break;
            case Desert: case Volcanic: case Blight:
                lair.kind = LairKind::Skeletons; break;
            default:
                lair.kind = LairKind::Goblins;   break;
        }
        return lair;
    }
    switch ((h >> 27) & 0x3) {
        case 0:  lair.kind = LairKind::Wolves;    break;
        case 1:  lair.kind = LairKind::Skeletons; break;
        case 2:  lair.kind = LairKind::Goblins;   break;
        default: lair.kind = LairKind::Slimes;    break;
    }
    return lair;
}

LairSite lairCovering(i32 wx, i32 wz, u64 worldSeed,
                      const TerrainGenerator* terrain)
{
    const i32 sc0x = (i32)std::floor((f32)wx / (f32)structs::SUPER_BLOCKS);
    const i32 sc0z = (i32)std::floor((f32)wz / (f32)structs::SUPER_BLOCKS);

    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            const LairSite l = lairAt(sc0x + dx, sc0z + dz, worldSeed, terrain);
            if (!l.exists) continue;
            const f32 ddx = (f32)(wx - l.center.x);
            const f32 ddz = (f32)(wz - l.center.z);
            if (ddx * ddx + ddz * ddz <= l.radius * l.radius) return l;
        }
    return LairSite{};
}

u32 lairsTouching(i32 x0, i32 z0, i32 size, u64 worldSeed, const TerrainGenerator* terrain,
                  LairSite* out, u32 max)
{
    const i32 S = structs::SUPER_BLOCKS;
    // Середина логова — не ближе 64 к краю своей ячейки (lairAt), но у
    // среза — где угодно: ячейки берутся с запасом в радиус примет.
    auto cellOf = [](i32 v) { return v >= 0 ? v / S : -((-v - 1) / S) - 1; };
    const i32 sx0 = cellOf(x0 - LAIR_SIGN_RADIUS), sx1 = cellOf(x0 + size + LAIR_SIGN_RADIUS);
    const i32 sz0 = cellOf(z0 - LAIR_SIGN_RADIUS), sz1 = cellOf(z0 + size + LAIR_SIGN_RADIUS);
    u32 n = 0;
    for (i32 sz = sz0; sz <= sz1; ++sz)
        for (i32 sx = sx0; sx <= sx1; ++sx) {
            const LairSite l = lairAt(sx, sz, worldSeed, terrain);
            if (!l.exists || n >= max) continue;
            const i32 cx = std::clamp(l.center.x, x0, x0 + size - 1);
            const i32 cz = std::clamp(l.center.z, z0, z0 + size - 1);
            if (inLairCore(l, cx, cz)) out[n++] = l;
        }
    return n;
}

void applyLairSigns(Chunk& chunk, const FeatureContext& ctx) {
    if (!ctx.terrain) return;
    const i32 bx = chunk.coord.x * CHUNK_SIZE, bz = chunk.coord.z * CHUNK_SIZE;
    LairSite lairs[4];
    const u32 n = lairsTouching(bx, bz, CHUNK_SIZE, ctx.seed, ctx.terrain, lairs, 4);
    for (u32 i = 0; i < n; ++i) {
        const LairSite& l = lairs[i];
        // Костяное поле — костями и усеяно; прочие — объедками у лёжки.
        const u32 bonesPerMille = l.kind == LairKind::Skeletons ? 110u : 45u;
        const u64 salt = ctx.seed ^ 0x1A125167ull;
        for (i32 lx = 0; lx < CHUNK_SIZE; ++lx)
            for (i32 lz = 0; lz < CHUNK_SIZE; ++lz) {
                const i32 wx = bx + lx, wz = bz + lz;
                if (!inLairCore(l, wx, wz)) continue;
                bool wet = false;
                const i32 g = ctx.groundAt(lx, lz, wx, wz, &wet);
                if (wet || g < 2 || g >= CHUNK_SIZE_Y) continue;
                const u16 top = chunk.at(lx, g - 1, lz);
                // Только по земле: дорога, постройка, камень — как были.
                if (top != GRASS && top != DRY_GRASS && top != DIRT && top != SNOW) continue;
                // Разрыто — пятнами по два блока, а не сыпью.
                const bool dug = hashXZ(wx >> 1, wz >> 1, salt) % 100u < 32u;
                put(chunk, lx, g - 1, lz, dug ? DIRT : DRY_GRASS);
                if (hashXZ(wx, wz, salt ^ 0xB0E5ull) % 1000u < bonesPerMille)
                    put(chunk, lx, g, lz, PROP_BONES, false);
            }
    }
}

bool structureCovers(i32 wx, i32 wz, u64 worldSeed,
                     const TerrainGenerator* terrain)
{
    if (structureBlocks(wx, wz, worldSeed, terrain)) return true;
    return castleBlocks(wx, wz, worldSeed, terrain);
}

// ============================================================
// Сеть дорог: остов региона и дороги соседних ячеек
// ============================================================

f32 RoadLink::length() const {
    f32 sum = 0.f;
    for (usize i = 1; i < path.size(); ++i) {
        const f32 dx = (f32)(path[i].x - path[i - 1].x), dz = (f32)(path[i].y - path[i - 1].y);
        sum += std::sqrt(dx * dx + dz * dz);
    }
    return sum;
}

glm::ivec2 RoadLink::leaving(glm::ivec2 cell) const {
    if (path.size() < 2) return cell == a ? glm::ivec2(to.x, to.z) : glm::ivec2(from.x, from.z);
    return cell == a ? path[1] : path[path.size() - 2];
}

i32 roadWaterTop(const TerrainGenerator& terrain, const TerrainGenerator::Column& col, i32 wx, i32 wz) {
    if (col.lavaTop > 0) return -1;
    if (col.surface <= TerrainGenerator::SEA_LEVEL) return TerrainGenerator::SEA_LEVEL;
    return terrain.hydrology().column(wx, wz, col.surface).waterTop;
}

bool roadSegmentBridged(const TerrainGenerator& terrain, glm::ivec2 a, glm::ivec2 b) {
    const i32 dx = b.x - a.x, dz = b.y - a.y;
    const i32 steps = std::max(std::abs(dx), std::abs(dz));
    i32 run = 0;
    for (i32 i = 0; i <= steps; ++i) {
        const i32 x = steps > 0 ? a.x + dx * i / steps : a.x;
        const i32 z = steps > 0 ? a.y + dz * i / steps : a.y;
        if (roadWaterTop(terrain, terrain.column(x, z), x, z) < 0) { run = 0; continue; }
        if (i == 0 || i == steps || ++run > ROAD_BRIDGE_MAX) return false;
    }
    return true;
}

namespace {

// ---- Путь дороги в обход широкой воды (решение автора 22 октября 2026) ----
//
// Прямая от колодца до колодца остаётся прямой, пока каждая её
// переправа — мост (roadSegmentBridged). Иначе путь ищется по грубой
// сетке гидрологии (узлы через hydro::NODE блоков): узел моря, озера и
// реки шире ROAD_RIVER_NARROW закрыт, узел узкой реки открыт с наценкой
// за мост. Найденный путь выпрямляется: от точки — к самому дальнему
// узлу пути, к которому прямая не задевает закрытого узла; изломы — на
// сухих узлах дальше ROAD_BEND_FROM_WELL от колодцев. Каждый отрезок
// проверяется по блокам; не прошёл — делится узлом пути посередине.
// Обхода без брода нет и в своих ячейках — дороги нет (решение автора
// 23 октября 2026): сеть региона связывает деревни через другие дороги,
// а отрезанная морем или широкой рекой остаётся без этой.

/// Река не шире этого — узел пути через неё открыт: по узлу русло меряет
/// сток, а дорога пересекает его наискось, и запас до моста нужен.
constexpr f32 ROAD_RIVER_NARROW = 16.f;

enum class RoadNode : u8 { Open, River, Closed };

struct RoadGrid {
    const hydro::Hydrology* h = nullptr;
    i32 i0 = 0, j0 = 0, w = 0, d = 0;   ///< узлы окна: [i0, i0+w) × [j0, j0+d)
    std::vector<u8> memo;               ///< 0 — не спрошен, иначе RoadNode + 1

    bool inside(i32 i, i32 j) const { return i >= i0 && j >= j0 && i < i0 + w && j < j0 + d; }
    RoadNode at(i32 i, i32 j) {
        if (!inside(i, j)) return RoadNode::Closed;
        u8& m = memo[(usize)((j - j0) * w + (i - i0))];
        if (m == 0) {
            const hydro::NodeInfo n = h->node(i, j);
            RoadNode r = RoadNode::Open;
            if ((n.flags & (hydro::NF_SEA | hydro::NF_LAKE)) || n.lakeLevel >= 0) r = RoadNode::Closed;
            else if (n.flags & hydro::NF_RIVER)
                r = 2.f * hydro::halfWidthForFlow(n.flow) > ROAD_RIVER_NARROW ? RoadNode::Closed : RoadNode::River;
            m = (u8)((u8)r + 1u);
        }
        return (RoadNode)(m - 1u);
    }
    /// Прямая не задевает закрытого узла: ближайший узел — по пробам
    /// через четверть узла.
    bool lineClear(glm::ivec2 a, glm::ivec2 b) {
        const i32 dx = b.x - a.x, dz = b.y - a.y;
        const i32 n = std::max(1, std::max(std::abs(dx), std::abs(dz)) / (hydro::NODE / 4));
        for (i32 k = 0; k <= n; ++k) {
            const i32 x = a.x + dx * k / n, z = a.y + dz * k / n;
            const i32 i = (x + hydro::NODE / 2) >> hydro::NODE_SHIFT;
            const i32 j = (z + hydro::NODE / 2) >> hydro::NODE_SHIFT;
            if (at(i, j) == RoadNode::Closed) return false;
        }
        return true;
    }
};

/// Путь по узлам от узла s к узлу g (A*, восемь соседей, без среза
/// угла у закрытого узла). Цены целые — один мир на всех платформах
/// (Р2): шаг 10, наискось 14, через узкую реку +40, у закрытого узла
/// +10 — дорога держится от воды подальше. Пусто — пути нет.
std::vector<glm::ivec2> roadNodePath(RoadGrid& g, glm::ivec2 s, glm::ivec2 t) {
    const usize n = (usize)g.w * (usize)g.d;
    auto idx = [&](i32 i, i32 j) { return (usize)((j - g.j0) * g.w + (i - g.i0)); };
    std::vector<i32> cost(n, std::numeric_limits<i32>::max());
    std::vector<i32> from(n, -1);
    std::vector<u8> done(n, 0);
    auto heur = [&](i32 i, i32 j) {
        const i32 dx = std::abs(i - t.x), dz = std::abs(j - t.y);
        return 10 * std::max(dx, dz) + 4 * std::min(dx, dz);
    };
    struct Q { i32 f, c; u32 k; };
    auto later = [](const Q& a, const Q& b) {
        return a.f != b.f ? a.f > b.f : a.c != b.c ? a.c < b.c : a.k > b.k;
    };
    std::vector<Q> open;
    const usize sk = idx(s.x, s.y);
    cost[sk] = 0;
    open.push_back({ heur(s.x, s.y), 0, (u32)sk });
    static const i32 DIR[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 },
                                   { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 } };
    while (!open.empty()) {
        std::pop_heap(open.begin(), open.end(), later);
        const Q q = open.back();
        open.pop_back();
        if (done[q.k]) continue;
        done[q.k] = 1;
        const i32 ci = g.i0 + (i32)(q.k % (u32)g.w), cj = g.j0 + (i32)(q.k / (u32)g.w);
        if (ci == t.x && cj == t.y) break;
        for (const auto& dd : DIR) {
            const i32 ni = ci + dd[0], nj = cj + dd[1];
            if (!g.inside(ni, nj)) continue;
            const RoadNode r = g.at(ni, nj);
            const bool goal = ni == t.x && nj == t.y;
            if (r == RoadNode::Closed && !goal) continue;
            const bool diag = dd[0] != 0 && dd[1] != 0;
            if (diag && (g.at(ci + dd[0], cj) == RoadNode::Closed || g.at(ci, cj + dd[1]) == RoadNode::Closed))
                continue;
            i32 step = diag ? 14 : 10;
            if (r == RoadNode::River) step += 40;
            for (const auto& ee : DIR)
                if (g.at(ni + ee[0], nj + ee[1]) == RoadNode::Closed) { step += 10; break; }
            const usize nk = idx(ni, nj);
            if (q.c + step >= cost[nk]) continue;
            cost[nk] = q.c + step;
            from[nk] = (i32)q.k;
            open.push_back({ cost[nk] + heur(ni, nj), cost[nk], (u32)nk });
            std::push_heap(open.begin(), open.end(), later);
        }
    }
    std::vector<glm::ivec2> out;
    const usize tk = idx(t.x, t.y);
    if (from[tk] < 0 && tk != sk) return out;
    for (i32 k = (i32)tk; k >= 0; k = from[(usize)k])
        out.push_back({ g.i0 + k % g.w, g.j0 + k / g.w });
    std::reverse(out.begin(), out.end());
    return out;
}

/// Путь дороги from → to в окне [x0, x1] × [z0, z1] (блоки, включительно).
/// Пусто — пути без брода нет, дороги нет.
std::vector<glm::ivec2> routeRoad(const TerrainGenerator* terrain, glm::ivec3 from3, glm::ivec3 to3,
                                  i32 x0, i32 z0, i32 x1, i32 z1) {
    const glm::ivec2 from{ from3.x, from3.z }, to{ to3.x, to3.z };
    std::vector<glm::ivec2> straight{ from, to };
    // Без рельефа воды не знаем: дорога — прямая.
    if (!terrain) return straight;
    // Прямая остаётся прямой, если каждая её переправа — мост. Судит
    // только проверка по блокам: узел узкой реки открыт, а наискось и
    // на излучине её русло бывает шире моста.
    if (roadSegmentBridged(*terrain, from, to)) return straight;
    // Окно — узлы внутри ячеек, с полотном дороги в запасе.
    constexpr i32 PAD = ROAD_HALF + 2;
    RoadGrid g;
    g.h = &terrain->hydrology();
    g.i0 = (x0 + PAD + hydro::NODE - 1) >> hydro::NODE_SHIFT;
    g.j0 = (z0 + PAD + hydro::NODE - 1) >> hydro::NODE_SHIFT;
    g.w = std::max(0, ((x1 - PAD) >> hydro::NODE_SHIFT) - g.i0 + 1);
    g.d = std::max(0, ((z1 - PAD) >> hydro::NODE_SHIFT) - g.j0 + 1);
    if (g.w < 2 || g.d < 2) return {};
    g.memo.assign((usize)g.w * (usize)g.d, 0);

    auto nodeOf = [&](glm::ivec2 p) {
        return glm::ivec2(std::clamp((p.x + hydro::NODE / 2) >> hydro::NODE_SHIFT, g.i0, g.i0 + g.w - 1),
                          std::clamp((p.y + hydro::NODE / 2) >> hydro::NODE_SHIFT, g.j0, g.j0 + g.d - 1));
    };
    const std::vector<glm::ivec2> nodes = roadNodePath(g, nodeOf(from), nodeOf(to));
    if (nodes.size() < 2) return {};

    // Точки пути: колодцы на концах, узлы между ними — в блоках.
    std::vector<glm::ivec2> pts;
    pts.push_back(from);
    for (usize k = 1; k + 1 < nodes.size(); ++k) pts.push_back(nodes[k] * hydro::NODE);
    pts.push_back(to);
    const i64 keep2 = (i64)ROAD_BEND_FROM_WELL * ROAD_BEND_FROM_WELL;
    auto far = [&](glm::ivec2 p, glm::ivec2 q) {
        const i64 dx = p.x - q.x, dz = p.y - q.y;
        return dx * dx + dz * dz >= keep2;
    };
    auto bend = [&](usize k) {
        const glm::ivec2 nd = nodes[k];
        return g.at(nd.x, nd.y) == RoadNode::Open && far(pts[k], from) && far(pts[k], to);
    };

    // Выпрямление: от точки — к самому дальнему узлу, видному прямо.
    std::vector<usize> keepIdx{ 0 };
    for (usize cur = 0; cur + 1 < pts.size();) {
        usize next = cur + 1;
        for (usize j = pts.size() - 1; j > cur + 1; --j) {
            if (j + 1 != pts.size() && !bend(j)) continue;
            if (g.lineClear(pts[cur], pts[j])) { next = j; break; }
        }
        keepIdx.push_back(next);
        cur = next;
    }

    // Проверка по блокам: отрезок с бродом делится изломом поближе к
    // середине. Делить нечем — отрезок остаётся, и дороги нет.
    std::vector<usize> out{ keepIdx.front() };
    for (usize k = 1; k < keepIdx.size(); ++k) {
        std::vector<usize> stack{ keepIdx[k] };
        while (!stack.empty()) {
            const usize lo = out.back(), hi = stack.back();
            if (hi - lo >= 2 && !roadSegmentBridged(*terrain, pts[lo], pts[hi])) {
                const usize half = (lo + hi) / 2;
                usize mid = 0;
                for (usize dm = 0; dm < hi - lo && mid == 0; ++dm) {
                    if (half + dm < hi && bend(half + dm)) mid = half + dm;
                    else if (dm < half - lo && bend(half - dm)) mid = half - dm;
                }
                if (mid != 0) {
                    stack.push_back(mid);
                    continue;
                }
            }
            out.push_back(hi);
            stack.pop_back();
        }
    }
    std::vector<glm::ivec2> path;
    path.reserve(out.size());
    for (const usize k : out) path.push_back(pts[k]);
    for (usize k = 1; k < path.size(); ++k)
        if (!roadSegmentBridged(*terrain, path[k - 1], path[k])) return {};
    return path;
}

/// Дороги региона — заново, без памяти.
std::vector<RoadLink> regionRoadsUncached(i32 rx, i32 rz, u64 worldSeed,
                                          const TerrainGenerator* terrain) {
    struct V { glm::ivec2 cell; glm::ivec3 c; };
    std::vector<V> vs;
    const i32 x0 = regionFirstCell(rx), z0 = regionFirstCell(rz);
    // По x, затем по z: тот же порядок, в котором ячейка a < b.
    for (i32 sx = x0; sx < x0 + REGION_CELLS; ++sx)
        for (i32 sz = z0; sz < z0 + REGION_CELLS; ++sz) {
            const VillageSite v = villageAt(sx, sz, worldSeed, terrain);
            if (v.exists) vs.push_back({ { sx, sz }, v.center });
        }

    // Рёбра по длине; равные — по порядку деревень: тот же мир — та же
    // сеть, в каком бы порядке ни спрашивали.
    struct E { i64 d2; u32 i, j; bool adjacent; };
    std::vector<E> es;
    for (u32 i = 0; i < vs.size(); ++i)
        for (u32 j = i + 1; j < vs.size(); ++j) {
            const i64 dx = vs[i].c.x - vs[j].c.x, dz = vs[i].c.z - vs[j].c.z;
            const glm::ivec2 d = vs[i].cell - vs[j].cell;
            es.push_back({ dx * dx + dz * dz, i, j, std::abs(d.x) + std::abs(d.y) == 1 });
        }
    std::sort(es.begin(), es.end(), [](const E& a, const E& b) {
        return a.d2 != b.d2 ? a.d2 < b.d2 : a.i != b.i ? a.i < b.i : a.j < b.j;
    });

    // Остов (Краскал) — и все дороги соседних ячеек, как были. Ребро
    // без пути (море или широкая река без обхода в регионе) — не
    // дорога: остов связывает его деревни следующими рёбрами, а
    // отрезанная водой деревня остаётся без этой дороги (решение автора
    // 23 октября 2026).
    std::vector<u32> parent(vs.size());
    for (u32 i = 0; i < parent.size(); ++i) parent[i] = i;
    auto root = [&](u32 x) {
        while (parent[x] != x) x = parent[x] = parent[parent[x]];
        return x;
    };
    std::vector<RoadLink> out;
    for (const E& e : es) {
        const u32 a = root(e.i), b = root(e.j);
        const bool joins = a != b;
        if (!joins && !e.adjacent) continue;
        RoadLink r;
        r.a = vs[e.i].cell;
        r.b = vs[e.j].cell;
        r.from = vs[e.i].c;
        r.to = vs[e.j].c;
        r.inRegion = true;
        // В пределах своего региона: так дорогу находит roadsNear.
        r.path = routeRoad(terrain, r.from, r.to, x0 * SUPER_CHUNK_BLOCKS, z0 * SUPER_CHUNK_BLOCKS,
                           (x0 + REGION_CELLS) * SUPER_CHUNK_BLOCKS - 1,
                           (z0 + REGION_CELLS) * SUPER_CHUNK_BLOCKS - 1);
        if (r.path.empty()) continue;
        if (joins) parent[a] = b;
        out.push_back(std::move(r));
    }
    return out;
}

/// Дорога через границу регионов: деревни соседних по стороне ячеек.
/// Путь — в пределах этих двух ячеек. Память на поток, как у дорог
/// региона: спрашивают на каждый чанк, а путь в обход воды не даром.
bool crossRoad(glm::ivec2 a, glm::ivec2 b, u64 worldSeed, const TerrainGenerator* terrain,
               RoadLink& out) {
    if (regionOfCell(a.x) == regionOfCell(b.x) && regionOfCell(a.y) == regionOfCell(b.y))
        return false;
    struct Memo {
        u64 worldSeed = 0, terrainSeed = 0;
        glm::ivec2 a{ 0 }, b{ 0 };
        bool withTerrain = false, valid = false, exists = false;
        RoadLink road;
    };
    static thread_local Memo memo[128];
    const u64 tSeed = terrain ? terrain->seed() : 0;
    Memo& m = memo[hashXZ(a.x * 3 + b.x, a.y * 5 + b.y, 0xC205ULL) & 127u];
    if (m.valid && m.a == a && m.b == b && m.worldSeed == worldSeed &&
        m.withTerrain == (terrain != nullptr) && m.terrainSeed == tSeed) {
        if (m.exists) out = m.road;
        return m.exists;
    }
    m.valid = true;
    m.a = a;
    m.b = b;
    m.worldSeed = worldSeed;
    m.terrainSeed = tSeed;
    m.withTerrain = terrain != nullptr;
    m.exists = false;
    const VillageSite va = villageAt(a.x, a.y, worldSeed, terrain);
    if (!va.exists) return false;
    const VillageSite vb = villageAt(b.x, b.y, worldSeed, terrain);
    if (!vb.exists) return false;
    m.road.a = a;
    m.road.b = b;
    m.road.from = va.center;
    m.road.to = vb.center;
    m.road.inRegion = false;
    m.road.path = routeRoad(terrain, va.center, vb.center, std::min(a.x, b.x) * SUPER_CHUNK_BLOCKS,
                            std::min(a.y, b.y) * SUPER_CHUNK_BLOCKS,
                            (std::max(a.x, b.x) + 1) * SUPER_CHUNK_BLOCKS - 1,
                            (std::max(a.y, b.y) + 1) * SUPER_CHUNK_BLOCKS - 1);
    // Пути без брода в двух ячейках нет — дороги нет.
    if (m.road.path.empty()) return false;
    m.exists = true;
    out = m.road;
    return true;
}

} // namespace

const std::vector<RoadLink>& regionRoads(i32 rx, i32 rz, u64 worldSeed,
                                         const TerrainGenerator* terrain) {
    // Память на поток, как у villageAt: спрашивают на каждое дерево.
    // Ссылка живёт до следующего вопроса на этом потоке.
    struct Memo {
        u64 worldSeed = 0, terrainSeed = 0;
        i32 rx = 0, rz = 0;
        bool withTerrain = false, valid = false;
        std::vector<RoadLink> roads;
    };
    static thread_local Memo memo[64];
    const u64 tSeed = terrain ? terrain->seed() : 0;
    Memo& m = memo[hashXZ(rx, rz, 0x40AD5ULL) & 63u];
    if (m.valid && m.rx == rx && m.rz == rz && m.worldSeed == worldSeed &&
        m.withTerrain == (terrain != nullptr) && m.terrainSeed == tSeed)
        return m.roads;
    m.roads = regionRoadsUncached(rx, rz, worldSeed, terrain);
    m.worldSeed = worldSeed;
    m.terrainSeed = tSeed;
    m.rx = rx;
    m.rz = rz;
    m.withTerrain = terrain != nullptr;
    m.valid = true;
    return m.roads;
}

void roadsFrom(i32 sx, i32 sz, u64 worldSeed, const TerrainGenerator* terrain,
               std::vector<RoadLink>& out) {
    const glm::ivec2 cell{ sx, sz };
    for (const RoadLink& r : regionRoads(regionOfCell(sx), regionOfCell(sz), worldSeed, terrain))
        if (r.a == cell || r.b == cell) out.push_back(r);
    static const i32 SIDE[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
    for (const auto& d : SIDE) {
        const glm::ivec2 n{ sx + d[0], sz + d[1] };
        const bool first = n.x > sx || n.y > sz;   // a — меньшая ячейка
        RoadLink r;
        if (crossRoad(first ? cell : n, first ? n : cell, worldSeed, terrain, r)) out.push_back(r);
    }
}

void roadsNear(i32 wx, i32 wz, i32 margin, u64 worldSeed, const TerrainGenerator* terrain,
               std::vector<RoadLink>& out) {
    const i32 cx0 = (i32)std::floor((f32)(wx - margin) / (f32)SUPER_CHUNK_BLOCKS);
    const i32 cx1 = (i32)std::floor((f32)(wx + margin) / (f32)SUPER_CHUNK_BLOCKS);
    const i32 cz0 = (i32)std::floor((f32)(wz - margin) / (f32)SUPER_CHUNK_BLOCKS);
    const i32 cz1 = (i32)std::floor((f32)(wz + margin) / (f32)SUPER_CHUNK_BLOCKS);
    // Дороги региона лежат внутри него: колодцы — в его ячейках, а
    // квадрат выпуклый.
    for (i32 rz = regionOfCell(cz0); rz <= regionOfCell(cz1); ++rz)
        for (i32 rx = regionOfCell(cx0); rx <= regionOfCell(cx1); ++rx) {
            const std::vector<RoadLink>& rr = regionRoads(rx, rz, worldSeed, terrain);
            out.insert(out.end(), rr.begin(), rr.end());
        }
    // Дорога через границу лежит в двух соседних ячейках: хватает ячеек
    // рядом с точкой и их соседей на восток и юг.
    for (i32 sz = cz0 - 1; sz <= cz1; ++sz)
        for (i32 sx = cx0 - 1; sx <= cx1; ++sx) {
            RoadLink r;
            if (sx >= cx0 && crossRoad({ sx, sz }, { sx, sz + 1 }, worldSeed, terrain, r))
                out.push_back(r);
            if (sz >= cz0 && crossRoad({ sx, sz }, { sx + 1, sz }, worldSeed, terrain, r))
                out.push_back(r);
        }
}

// ============================================================
// Дороги между деревнями
// ============================================================
//
// Соединяются только СОСЕДНИЕ по сетке super-chunk деревни и только в
// сторону +X и +Z. Иначе каждый отрезок строился бы дважды — с обоих
// концов, — а на перекрёстках дорог оказалось бы вдвое больше, чем
// нужно, чтобы куда-то дойти.
//
// Дорога кладётся на поверхность тем же putOnGround, что и деревенские
// дорожки: он сам находит землю и сам отказывается класть камень на
// камень или в воду. Через воду — мост (3.3.4, шаг 7.3; решение автора
// 21 октября 2026): прежде дорога обрывалась у реки (аудит связности,
// §3.3). Через ущелье моста нет: дорога идёт по склону.
namespace {

/// Верхний блок воды в колонке; -1 — воды нет (roadWaterTop: русло,
/// озеро и море). Чужая колонка — тем же запросом, что сделает генерация
/// её чанка: настил моста на границе чанков сходится.
i32 waterTopAt(const FeatureContext& ctx, i32 lx, i32 lz, i32 wx, i32 wz) {
    return roadWaterTop(*ctx.terrain, ctx.columnAt(lx, lz, wx, wz), wx, wz);
}

/// Мосты дороги a → b в своём чанке: каждый отрезок над водой не длиннее
/// ROAD_BRIDGE_MAX, у которого по обе стороны суша, — настил из досок от
/// берега к берегу, высота — от одного берега к другому по прямой, но
/// не ниже блока над водой; по краям через два шага — столбики перил.
/// Шаги — те же, что у укладки (stampRoad), целыми (Р2).
void stampBridges(Chunk& c, const FeatureContext& ctx, const glm::ivec3& a, const glm::ivec3& b,
                  i32 bx0, i32 bx1, i32 bz0, i32 bz1) {
    const i32 dx = b.x - a.x, dz = b.z - a.z;
    const i32 steps = std::max(std::abs(dx), std::abs(dz));
    if (steps <= 0) return;
    const bool alongX = std::abs(dx) >= std::abs(dz);
    const i32 cx0 = c.coord.x * CHUNK_SIZE, cz0 = c.coord.z * CHUNK_SIZE;
    auto at = [&](i32 i) { return glm::ivec2(a.x + dx * i / steps, a.z + dz * i / steps); };
    // Шаги дороги в пределах чанка — и запас на мост, что начинается за
    // его краем.
    i32 lo = steps + 1, hi = -1;
    for (i32 i = 0; i <= steps; ++i) {
        const glm::ivec2 p = at(i);
        if (p.x < bx0 || p.x > bx1 || p.y < bz0 || p.y > bz1) continue;
        lo = std::min(lo, i);
        hi = std::max(hi, i);
    }
    if (hi < 0) return;
    lo = std::max(0, lo - ROAD_BRIDGE_MAX - 1);
    hi = std::min(steps, hi + ROAD_BRIDGE_MAX + 1);
    static thread_local std::vector<i32> water;
    water.assign((usize)(hi - lo + 1), -1);
    for (i32 i = lo; i <= hi; ++i) {
        const glm::ivec2 p = at(i);
        water[(usize)(i - lo)] = waterTopAt(ctx, p.x - cx0, p.y - cz0, p.x, p.y);
    }
    auto groundTop = [&](i32 i) {
        const glm::ivec2 p = at(i);
        return ctx.groundAt(p.x - cx0, p.y - cz0, p.x, p.y) - 1;
    };
    // Настил и перила — только в воздух и в воду. Берег вровень с
    // настилом остаётся землёй (и мостовой другой дороги, что идёт
    // здесь поперёк). Русло, которое уже засыпала постройка (деревня
    // кладёт под участок землю, building_plan), моста не получает:
    // настил над её землёй встал бы поперёк улицы. Своя колонка — по
    // земле до построек (ctx.bare); чужую кладёт её чанк, и ответ у
    // него тот же.
    auto place = [&](i32 wx, i32 wy, i32 wz, u16 block) {
        const i32 lx = wx - cx0, lz = wz - cz0;
        if ((u32)lx >= (u32)CHUNK_SIZE || (u32)lz >= (u32)CHUNK_SIZE) return;
        if (ctx.bare && ctx.ground) {
            const usize k = (usize)lx * CHUNK_SIZE + lz;
            const i32 g = ctx.ground[k];
            if (ctx.bare[k * 2 + 1] == WATER && (u32)g < (u32)CHUNK_SIZE_Y && c.at(lx, g, lz) != WATER)
                return;
        }
        const u16 cur = getWorld(c, wx, wy, wz);
        if (cur == AIR || cur == WATER) putWorld(c, wx, wy, wz, block, true);
    };
    for (i32 i = lo; i <= hi; ) {
        if (water[(usize)(i - lo)] < 0) { ++i; continue; }
        i32 j = i;
        i32 top = -1;
        while (j <= hi && water[(usize)(j - lo)] >= 0) top = std::max(top, water[(usize)(j++ - lo)]);
        const i32 first = i, last = j - 1;
        i = j;
        // Берег с обеих сторон — в просмотренном, и мост не длиннее
        // предела; иначе брод, как было.
        if (first <= lo || last >= hi || last - first + 1 > ROAD_BRIDGE_MAX) continue;
        const i32 ga = groundTop(first - 1), gb = groundTop(last + 1);
        const i32 span = last - first + 2;
        for (i32 k = first; k <= last; ++k) {
            const i32 deck = std::max(ga + (gb - ga) * (k - first + 1) / span, top + 1);
            const glm::ivec2 p = at(k);
            for (i32 w = -ROAD_HALF; w <= ROAD_HALF; ++w)
                place(alongX ? p.x : p.x + w, deck, alongX ? p.y + w : p.y, PLANK);
            if ((k - first) % 3 == 0)
                for (const i32 w : { -ROAD_HALF - 1, ROAD_HALF + 1 })
                    place(alongX ? p.x : p.x + w, deck + 1, alongX ? p.y + w : p.y, WOOD);
        }
    }
}

void stampRoad(Chunk& c, const FeatureContext& ctx,
               const glm::ivec3& a, const glm::ivec3& b,
               i32 bx0, i32 bx1, i32 bz0, i32 bz1)
{
    const i32 dx = b.x - a.x, dz = b.z - a.z;
    const i32 steps = std::max(std::abs(dx), std::abs(dz));
    if (steps <= 0) return;

    // Поперёк направления: вдоль X ширина идёт по Z, и наоборот.
    const bool alongX = std::abs(dx) >= std::abs(dz);

    for (i32 i = 0; i <= steps; ++i) {
        const i32 x = a.x + dx * i / steps;
        const i32 z = a.z + dz * i / steps;
        // Шаги вне своего чанка пропускаем сразу: отрезок бывает
        // длиной в полтысячи блоков, а класть из него нужно
        // тридцать два.
        if (x < bx0 || x > bx1 || z < bz0 || z > bz1) continue;
        for (i32 w = -ROAD_HALF; w <= ROAD_HALF; ++w)
            putOnGround(c, ctx, alongX ? x : x + w,
                                alongX ? z + w : z, STONE);
    }
}

/// Указатель — в своём чанке: столб или доска, что сюда попадают.
/// Высота — земля у столба после рек (groundAt отвечает о чужой колонке
/// так же, как ответит генерация соседа): доска в соседнем чанке висит
/// на той же высоте, что столб здесь. В воде указатель не ставится.
void stampRoadSign(Chunk& c, const FeatureContext& ctx, const RoadSign& s) {
    const i32 x0 = c.coord.x * CHUNK_SIZE, z0 = c.coord.z * CHUNK_SIZE;
    auto mine = [&](glm::ivec2 p) {
        return p.x >= x0 && p.x < x0 + CHUNK_SIZE && p.y >= z0 && p.y < z0 + CHUNK_SIZE;
    };
    if (!mine(s.post) && !mine(s.post + s.step)) return;
    bool wet = false;
    const i32 base = ctx.groundAt(s.post.x - x0, s.post.y - z0, s.post.x, s.post.y, &wet);
    if (wet || base < 1) return;
    stampSignPostAt(c, s.post.x, base, s.post.y, s.step.x, s.step.y);
}

} // namespace

u32 roadSigns(const RoadLink& r, RoadSign out[2]) {
    if (r.path.size() < 2) return 0;
    // Короткая дорога: указатели двух концов встали бы друг у друга.
    i32 total = 0;
    for (usize k = 1; k < r.path.size(); ++k)
        total += std::max(std::abs(r.path[k].x - r.path[k - 1].x), std::abs(r.path[k].y - r.path[k - 1].y));
    if (total < ROAD_SIGN_FROM_WELL * 2 + 8) return 0;
    // Сбоку, а не на дороге: за её край и ещё на блок.
    constexpr i32 SIDE = ROAD_HALF + 2;
    u32 n = 0;
    for (const bool atTo : { false, true }) {
        const glm::ivec3 here = atTo ? r.to : r.from;
        const glm::ivec3 there = atTo ? r.from : r.to;
        // Вдоль отрезка от колодца до первого излома: излом — дальше
        // указателя (ROAD_BEND_FROM_WELL).
        const glm::ivec2 next = r.leaving(atTo ? r.b : r.a);
        const i32 ddx = next.x - here.x, ddz = next.y - here.z;
        const i32 steps = std::max(std::abs(ddx), std::abs(ddz));
        if (steps <= ROAD_SIGN_FROM_WELL) continue;
        const bool alongX = std::abs(ddx) >= std::abs(ddz);
        // Та же прямая, что у укладки (stampRoad), — целыми, как она:
        // один мир на всех платформах (Р2).
        const i32 x = here.x + ddx * ROAD_SIGN_FROM_WELL / steps;
        const i32 z = here.z + ddz * ROAD_SIGN_FROM_WELL / steps;
        // Справа по ходу от деревни: у двух дорог из одной деревни
        // столбы не сходятся. Север — к −Z, восток — к +X.
        RoadSign s;
        s.post = alongX ? glm::ivec2(x, z + (ddx > 0 ? SIDE : -SIDE))
                        : glm::ivec2(x + (ddz > 0 ? -SIDE : SIDE), z);
        s.step = alongX ? glm::ivec2(ddx > 0 ? 1 : -1, 0) : glm::ivec2(0, ddz > 0 ? 1 : -1);
        s.toWell = there;
        s.toCell = atTo ? r.a : r.b;
        out[n++] = s;
    }
    return n;
}

bool roadSignAt(i32 x, i32 z, u64 worldSeed, const TerrainGenerator* terrain, RoadSign& out) {
    static thread_local std::vector<RoadLink> roads;
    roads.clear();
    roadsNear(x, z, ROAD_HALF + 4, worldSeed, terrain, roads);
    const glm::ivec2 at{ x, z };
    for (const RoadLink& r : roads) {
        RoadSign s[2];
        const u32 n = roadSigns(r, s);
        for (u32 i = 0; i < n; ++i)
            if (s[i].post == at || s[i].post + s[i].step == at) { out = s[i]; return true; }
    }
    return false;
}

void applyRoads(Chunk& chunk, const FeatureContext& ctx) {
    const i32 bx0 = chunk.coord.x * CHUNK_SIZE - 2;
    const i32 bx1 = bx0 + CHUNK_SIZE + 3;
    const i32 bz0 = chunk.coord.z * CHUNK_SIZE - 2;
    const i32 bz1 = bz0 + CHUNK_SIZE + 3;

    // Дороги, которые могут задеть чанк: его регион, соседние и дороги
    // через их границы (roadsNear). Отрезок бывает длиной в тысячу
    // блоков и пересекает чанк, начинаясь и кончаясь далеко от него.
    static thread_local std::vector<RoadLink> roads;
    roads.clear();
    roadsNear(chunk.coord.x * CHUNK_SIZE + CHUNK_SIZE / 2, chunk.coord.z * CHUNK_SIZE + CHUNK_SIZE / 2,
              CHUNK_SIZE, ctx.seed, ctx.terrain, roads);
    for (const RoadLink& r : roads)
        for (usize k = 1; k < r.path.size(); ++k) {
            const glm::ivec3 a{ r.path[k - 1].x, 0, r.path[k - 1].y }, b{ r.path[k].x, 0, r.path[k].y };
            stampRoad(chunk, ctx, a, b, bx0, bx1, bz0, bz1);
            stampBridges(chunk, ctx, a, b, bx0, bx1, bz0, bz1);
            // Излом: квадрат во всю ширину, чтобы на повороте полотно
            // не разошлось углом.
            if (k + 1 < r.path.size())
                for (i32 dz = -ROAD_HALF; dz <= ROAD_HALF; ++dz)
                    for (i32 dx = -ROAD_HALF; dx <= ROAD_HALF; ++dx) {
                        const i32 x = b.x + dx, z = b.z + dz;
                        if (x >= bx0 && x <= bx1 && z >= bz0 && z <= bz1) putOnGround(chunk, ctx, x, z, STONE);
                    }
        }
    // Указатели у выходов дорог из деревень (3.3.4, шаг 7.1).
    for (const RoadLink& r : roads) {
        RoadSign signs[2];
        const u32 n = roadSigns(r, signs);
        for (u32 i = 0; i < n; ++i) stampRoadSign(chunk, ctx, signs[i]);
    }
}

/// Замок в своём чанке: 32x32 колонки, ни одной лишней.
static void stampCastle(Chunk& c, const FeatureContext& ctx,
                        const CastleSite& site)
{
    const i32 bx0 = c.coord.x * CHUNK_SIZE;
    const i32 bz0 = c.coord.z * CHUNK_SIZE;
    // Чанк вне следа замка — выходим, не перебирая колонки.
    if (bx0 + CHUNK_SIZE - 1 < site.center.x - castle::HALF ||
        bx0 > site.center.x + castle::HALF ||
        bz0 + CHUNK_SIZE - 1 < site.center.z - castle::HALF ||
        bz0 > site.center.z + castle::HALF) return;

    const i32 base = site.center.y;
    (void)ctx;

    for (i32 lz = 0; lz < CHUNK_SIZE; ++lz)
        for (i32 lx = 0; lx < CHUNK_SIZE; ++lx) {
            const i32 wx = bx0 + lx, wz = bz0 + lz;
            castle::column(c, wx, wz, wx - site.center.x, wz - site.center.z,
                           base);
        }

    // Проёмы — последними, по той же причине, что и лестница в
    // дереве: прорезанное до стены стена закладывает обратно.
    for (i32 lz = 0; lz < CHUNK_SIZE; ++lz)
        for (i32 lx = 0; lx < CHUNK_SIZE; ++lx) {
            const i32 wx = bx0 + lx, wz = bz0 + lz;
            const i32 dx = wx - site.center.x, dz = wz - site.center.z;
            castle::gate(c, wx, wz, dx, dz, base);
            castle::keepDoor(c, wx, wz, dx, dz, base);
        }
}

void applyStructures(Chunk& chunk, const FeatureContext& ctx) {
    // Чанк → диапазон super-chunk'ов
    i32 cx = chunk.coord.x, cz = chunk.coord.z;
    i32 scxMin = (cx / structs::SUPER_CHUNKS) - 2;
    i32 scxMax = (cx / structs::SUPER_CHUNKS) + 2;
    i32 sczMin = (cz / structs::SUPER_CHUNKS) - 2;
    i32 sczMax = (cz / structs::SUPER_CHUNKS) + 2;

    // AABB чанка в блоках
    glm::ivec3 cmin{ cx * CHUNK_SIZE, 0, cz * CHUNK_SIZE };
    glm::ivec3 cmax{ cmin.x + CHUNK_SIZE - 1, CHUNK_SIZE_Y - 1, cmin.z + CHUNK_SIZE - 1 };

    for (i32 sz = sczMin; sz <= sczMax; ++sz) {
        for (i32 sx = scxMin; sx <= scxMax; ++sx) {
            auto L = structs::layoutFor(sx, sz, ctx.seed);

            // Замок живёт в ПУСТОЙ ячейке, поэтому спрашивается до
            // проверки на None: в сетке структур его нет, он решается
            // своим хэшем и биомом.
            if (L.kind == structs::None) {
                const CastleSite cs = castleAt(sx, sz, ctx.seed, ctx.terrain);
                if (cs.exists) stampCastle(chunk, ctx, cs);
                continue;
            }

            // Пересечение AABB структуры с AABB чанка?
            if (L.maxBlock.x < cmin.x || L.minBlock.x > cmax.x) continue;
            if (L.maxBlock.z < cmin.z || L.minBlock.z > cmax.z) continue;

            switch (L.kind) {
                case structs::Village:
                    // Тем же правилом, что и villageAt: деревня,
                    // признанная утонувшей, не строится вовсе.
                    if (villageAt(sx, sz, ctx.seed, ctx.terrain).exists)
                        stampVillage(chunk, ctx, L);
                    break;
                case structs::Dungeon:
                    // Только с входом на суше (dungeonAt): замурованного
                    // подземелья больше нет.
                    if (const DungeonSite d = dungeonAt(sx, sz, ctx.seed, *ctx.terrain); d.exists)
                        stampDungeon(chunk, ctx, d);
                    break;
                case structs::TreeDungeon:
                    stampTreeDungeon(chunk, ctx, L); break;
                case structs::Ruin:
                    // Суша и пологий склон (ruinGroundFits) — тем же
                    // правилом, что ruinAt, клад и карта.
                    if (ruinAt(sx, sz, ctx.seed, ctx.terrain).exists) stampRuin(chunk, ctx, L);
                    break;
                case structs::Watchtower: stampWatchtower(chunk, ctx, L); break;
                case structs::Altar:
                    if (altarGroundFits(*ctx.terrain, (L.minBlock.x + L.maxBlock.x) / 2,
                                        (L.minBlock.z + L.maxBlock.z) / 2))
                        stampAltar(chunk, ctx, L);
                    break;
                default: break;
            }
        }
    }
}

// ============================================================
// Генерация чанка целиком. Одно место на весь проект: слои рельефа
// и порядок фич больше нигде не выписаны.
// ============================================================
void computeChunkColumns(const TerrainGenerator& terrain, i32 chunkX, i32 chunkZ,
                         std::vector<TerrainGenerator::Column>& out)
{
    out.resize((usize)CHUNK_SIZE * CHUNK_SIZE);
    const i32 baseX = chunkX * CHUNK_SIZE;
    const i32 baseZ = chunkZ * CHUNK_SIZE;
    for (i32 x = 0; x < CHUNK_SIZE; ++x)
        for (i32 z = 0; z < CHUNK_SIZE; ++z)
            out[(usize)x * CHUNK_SIZE + z] = terrain.column(baseX + x, baseZ + z);
}

namespace {

inline f32 smooth01(f32 a, f32 b, f32 x) {
    const f32 t = std::clamp((x - a) / (b - a), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

/// Чем покрыта земля — по биому, высоте и крутизне.
///
/// Раньше поверхность знала только биом: горы были камнем от подножия
/// до вершины, а равнина — травой даже на отвесном уступе. Горная
/// страна читалась каменным полем в изолиниях, а обрыв — зелёной
/// лестницей. Теперь скала выходит там, где крутизна не держит почву,
/// щебень лежит у скал и в высокогорье, снег — на вершинах, но не на
/// отвесах, а сухая трава переходит в живую по влажности.
///
/// j — дрожание 0..1 из хэша колонки: границы материалов рваные, а не
/// по линейке, и одинаковые у любого, кто строит эту колонку.
SurfaceSpec surfaceFor(const BiomeDef& bd, const TerrainGenerator::Column& col,
                       i32 slope, f32 j)
{
    SurfaceSpec s{ bd.surfaceBlock, bd.subsurfaceBlock };
    const i32 y = col.surface - 1;
    const bool cliff = slope >= 3;
    switch (col.climate.biome) {
        case Mountains: {
            const f32 snowLine = (f32)TerrainGenerator::SNOW_LINE - 3.f + j * 6.f;
            // Снег держится на всём, кроме отвеса у самой линии: по
            // снеговой шапке вершину узнают издали, и голые уступы в
            // ней читались бы проплешинами.
            if ((f32)y >= snowLine && (slope < 5 || (f32)y >= snowLine + 8.f)) {
                s = { SNOW, STONE };
            } else if (cliff || col.ridge > 0.62f + j * 0.12f) {
                s = { STONE, STONE };
            } else if ((f32)y > 74.f + j * 8.f) {
                // Высокогорье: луг вперемешку с осыпями.
                s = { j < 0.45f ? GRAVEL : GRASS, STONE };
            } else if (slope == 2 && j < 0.35f) {
                s = { GRAVEL, DIRT };
            } else {
                s = { GRASS, DIRT };
            }
            break;
        }
        case Volcanic:
            s = { (slope < 2 && j < 0.3f) ? GRAVEL : STONE, STONE };
            break;
        case Tundra:
            if (cliff) s = { STONE, STONE };
            break;
        case Desert:
        case Beach:
            if (cliff) s = { STONE, STONE };
            break;
        case Savanna:
            s = { DRY_GRASS, DIRT };
            if (cliff) s = { j < 0.3f ? GRAVEL : STONE, STONE };
            break;
        case Ocean:
            // Дно: глубже — щебень пятнами, у берега песок.
            if (y < 14 && j < 0.5f) s = { GRAVEL, GRAVEL };
            break;
        default:
            if (cliff) {
                s = { j < 0.25f ? GRAVEL : STONE, STONE };
            } else if (bd.surfaceBlock == GRASS) {
                // Сухой край: трава выгорает пятнами, и равнина
                // переходит в саванну, а не упирается в неё стеной.
                const f32 dry = smooth01(-0.02f, -0.30f, col.climate.humidity) *
                                smooth01(0.0f, 0.25f, col.climate.temperature);
                if (j < dry * 0.85f) s.top = DRY_GRASS;
            }
            break;
    }
    return s;
}

/// Дрожание материала колонки: одно на всех, кто её строит.
inline f32 surfaceJitter(i32 wx, i32 wz, u64 seed) {
    return (f32)(feat_util::hashXZ(wx, wz, seed ^ 0x5F0C1ull) & 0xFFu) / 255.f;
}

} // namespace

SurfaceSpec naturalSurface(const TerrainGenerator& terrain, i32 wx, i32 wz, u64 seed) {
    const TerrainGenerator::Column col = terrain.column(wx, wz);
    const i32 h0 = col.surface;
    const i32 slope = std::max(
        std::max(std::abs(terrain.reliefHeight(wx + 1, wz) - h0),
                 std::abs(terrain.reliefHeight(wx - 1, wz) - h0)),
        std::max(std::abs(terrain.reliefHeight(wx, wz + 1) - h0),
                 std::abs(terrain.reliefHeight(wx, wz - 1) - h0)));
    return surfaceFor(terrain.field().def(col.climate.biome), col, slope,
                      surfaceJitter(wx, wz, seed));
}

/// Секундомер фаз генерации для окна отладки: каждая отметка кладёт
/// время с прошлой в замер своей фазы. Одно чтение часов на фазу.
namespace {
struct PhaseClock {
    f64 t = dbg::now();
    void lap(u32 id) {
        const f64 n = dbg::now();
        dbg::metrics().add(id, (f32)((n - t) * 1000.0));
        t = n;
    }
};
} // namespace

void generateChunkVoxels(Chunk& chunk, const TerrainGenerator& terrain,
                         const TerrainGenerator::Column* columns, u64 seed)
{
    PhaseClock clk;
    // Генерация пишет весь чанк — в черновик, сырые u16; в слои с
    // палитрой его сожмёт тот, кто генерацию заказал (Chunk::pack).
    Chunk::Draft& vox = chunk.draft();
    chunk.waterFlow.fill(0);
    chunk.waterFlowY.fill(0);
    chunk.seaLevel = (i16)TerrainGenerator::SEA_LEVEL;

    // Высоты с каймой в один блок: крутизна на краю чанка считается
    // по настоящим соседям, ровно так же, как её посчитает соседний
    // чанк, — иначе материал склона менялся бы по шву.
    constexpr i32 PW = CHUNK_SIZE + 2;
    static thread_local std::array<i16, PW * PW> padded;
    auto P = [&](i32 x, i32 z) -> i16& { return padded[(usize)(x + 1) * PW + (usize)(z + 1)]; };
    const i32 bx = chunk.coord.x * CHUNK_SIZE, bz = chunk.coord.z * CHUNK_SIZE;
    for (i32 x = 0; x < CHUNK_SIZE; ++x)
        for (i32 z = 0; z < CHUNK_SIZE; ++z)
            P(x, z) = (i16)columns[(usize)x * CHUNK_SIZE + z].surface;
    for (i32 i = 0; i < CHUNK_SIZE; ++i) {
        P(-1, i)         = (i16)terrain.reliefHeight(bx - 1, bz + i);
        P(CHUNK_SIZE, i) = (i16)terrain.reliefHeight(bx + CHUNK_SIZE, bz + i);
        P(i, -1)         = (i16)terrain.reliefHeight(bx + i, bz - 1);
        P(i, CHUNK_SIZE) = (i16)terrain.reliefHeight(bx + i, bz + CHUNK_SIZE);
    }

    for (i32 x = 0; x < CHUNK_SIZE; ++x) {
        for (i32 z = 0; z < CHUNK_SIZE; ++z) {
            const auto& col = columns[(usize)x * CHUNK_SIZE + z];
            const i32 surface = col.surface;
            const BiomeDef& biome = terrain.field().def(col.climate.biome);

            const i32 h0 = P(x, z);
            const i32 slope = std::max(std::max(std::abs(P(x + 1, z) - h0), std::abs(P(x - 1, z) - h0)),
                                       std::max(std::abs(P(x, z + 1) - h0), std::abs(P(x, z - 1) - h0)));
            const SurfaceSpec ss = surfaceFor(biome, col, slope, surfaceJitter(bx + x, bz + z, seed));
            // На отвесе почвы нет: скала выходит сразу под верхним блоком.
            const i32 soil = slope >= 3 ? 1 : 4;

            for (i32 y = 0; y < CHUNK_SIZE_Y; ++y) {
                u16 id = AIR;
                if (y == 0) {
                    id = BEDROCK;
                } else if (y < surface - soil) {
                    id = biome.stoneBlock;
                } else if (y < surface - 1) {
                    id = ss.sub;
                } else if (y < surface) {
                    id = ss.top;
                } else if (col.lavaTop > 0 && y <= col.lavaTop) {
                    // Кратер вулкана. Наливается здесь, а не в
                    // applyLiquids: та знает только про уровень моря,
                    // а жерло стоит много выше него.
                    id = LAVA;
                }
                vox[chunkIndex(x, y, z)] = id;
            }
        }
    }
    clk.lap(dbg::GenTerrainMs);

    // Порядок важен: пещеры выгрызают толщу, руды садятся в оставшийся
    // камень, жидкости заливают пустоты, структуры и деревья — сверху.
    FeatureContext fctx{ &terrain, seed, columns };
    applyCaves(chunk, fctx);
    clk.lap(dbg::GenCavesMs);
    applyOres(chunk, fctx);
    clk.lap(dbg::GenOresMs);
    applyLiquids(chunk, fctx);
    clk.lap(dbg::GenLiquidsMs);
    // Реки — до построек и деревьев: те садятся уже на землю после
    // рек, а не повисают над вырезанной долиной.
    static thread_local std::array<i16, CHUNK_SIZE * CHUNK_SIZE> ground;
    static thread_local std::array<u8,  CHUNK_SIZE * CHUNK_SIZE> wet;
    static thread_local std::array<u8,  CHUNK_SIZE * CHUNK_SIZE> nearW;
    applyRivers(chunk, fctx, ground.data(), wet.data(), nearW.data());
    clk.lap(dbg::GenRiversMs);
    fctx.ground = ground.data();
    fctx.wet = wet.data();
    fctx.near = nearW.data();
    // Земля до построек — для бочагов: они льются позже и по ней
    // узнают колонки, занятые домом или дорогой.
    static thread_local std::array<u16, CHUNK_SIZE * CHUNK_SIZE * 2> bare;
    for (i32 x = 0; x < CHUNK_SIZE; ++x)
        for (i32 z = 0; z < CHUNK_SIZE; ++z) {
            const usize k = (usize)x * CHUNK_SIZE + z;
            const i32 g = ground[k];
            bare[k * 2]     = (u32)(g - 1) < (u32)CHUNK_SIZE_Y ? chunk.at(x, g - 1, z) : AIR;
            bare[k * 2 + 1] = (u32)g < (u32)CHUNK_SIZE_Y ? chunk.at(x, g, z) : AIR;
        }
    fctx.bare = bare.data();
    applyStructures(chunk, fctx);
    clk.lap(dbg::GenStructuresMs);
    // Дороги ПОСЛЕ построек: они идут от деревни к деревне, и
    // деревенская мостовая должна остаться сверху, а не под ними.
    applyRoads(chunk, fctx);
    // Приметы логова — тоже до растений: в его середине они не растут.
    applyLairSigns(chunk, fctx);
    clk.lap(dbg::GenRoadsMs);
    // Бочаги — до растений, тайников и провалов: те выгрызают землю,
    // и вода, налитая после них, повисла бы над ямой.
    applySwampPools(chunk, fctx);
    clk.lap(dbg::GenPoolsMs);
    // Растения — на готовую землю: после рек, построек, дорог и
    // бочагов, чтобы обойти всё это, а не прорасти сквозь.
    fctx.padded = padded.data();
    placeFlora(chunk, fctx);
    clk.lap(dbg::GenFloraMs);
    // Тайник — под землёй, до провалов: провал, попавший на руины,
    // вскроет камеру сверху, и это честно.
    applyTreasures(chunk, fctx);
    clk.lap(dbg::GenTreasuresMs);
    // Провал — последним: он выгрызает всё, что над ним поставили.
    applySinkholes(chunk, fctx);
    // Что провал оставил без земли — убираем вместе со стволом:
    // дерево не висит над ямой.
    pruneFlora(chunk);

    // Стоячая вода — море, лужи, бочаги — течения не имеет. Запекаем
    // это сразу: иначе мешер оценивал бы течение каждой грани моря по
    // соседям при каждой пересборке. Реки запекли своё сами.
    for (i32 x = 0; x < CHUNK_SIZE; ++x)
        for (i32 z = 0; z < CHUNK_SIZE; ++z) {
            const usize k = (usize)x * CHUNK_SIZE + z;
            if (chunk.waterFlowY[k] != 0) continue;
            for (i32 y = CHUNK_SIZE_Y - 1; y > 0; --y) {
                const u16 id = vox[chunkIndex(x, y, z)];
                if (id == AIR) continue;
                if (id == WATER) chunk.waterFlowY[k] = (u8)(y + 1);
                break;
            }
        }
    clk.lap(dbg::GenSinkholesMs);
}

} // namespace world
