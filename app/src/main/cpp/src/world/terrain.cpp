/**
 * @file terrain.cpp
 * @brief Мир: чанки, процедурная генерация, биомы, структуры, цикл суток.
 */
// Генерация мира одинакова бит в бит на любой платформе (DECISIONS Р2):
// строгая плавающая точка — до всех включений (core/det_math.h).
#include "../core/det_math.h"
STRICT_FP_BEGIN
#include "terrain.h"
#include "block_types.h"
#include "earthworks.h"
#include "chunk.h"
#include "hydrology.h"
#include <algorithm>
#include <cmath>
#include <memory>

namespace world {

TerrainGenerator::TerrainGenerator(u64 seed)
    : biome_(seed),
      landform_(seed ^ 0xA55A),
      cavesA_(seed ^ 0xC0DE),
      cavesB_(seed ^ 0xBEEF),
      flora_(seed ^ 0xF10A),
      seed_(seed),
      hydro_(std::make_unique<hydro::Hydrology>(*this, seed))
{}

TerrainGenerator::~TerrainGenerator() = default;


TerrainGenerator::Column TerrainGenerator::column(i32 x, i32 z) const {
    return columnOf(x, z, true);
}

TerrainGenerator::Column TerrainGenerator::naturalColumn(i32 x, i32 z) const {
    return columnOf(x, z, false);
}

TerrainGenerator::Column TerrainGenerator::columnOf(i32 x, i32 z, bool shaped) const {
    Column col;

    // Шумовые поля не зависят от высоты — считаем их один раз.
    col.climate = biome_.fields(x, z);

    // Высота складывается масштабами — регион, формы, мелочь (см.
    // landform.h), а не суммой шумов одного веса.
    MacroFields mf;
    mf.continent = col.climate.continent;
    mf.humidity  = col.climate.humidity;
    mf.erosion   = col.climate.erosion;
    mf.peaks     = col.climate.peaks;
    mf.mountain  = col.climate.uplift;
    mf.hills     = col.climate.hills;
    mf.plateau   = col.climate.plateau;
    mf.basin     = col.climate.basin;
    mf.region    = col.climate.region;
    mf.orient    = col.climate.orient;
    const LandformSample ls = landform_.sample(mf, x, z);
    f32 h = ls.height;
    col.landform = ls.form;
    col.ridge = ls.ridge;

    // Мягкий потолок вместо жёсткого обрезания.
    //
    // Хребты доходят до полутора сотен, а мир высотой сто двадцать
    // восемь: обрезание по линейке делало из вершин столовые горы —
    // ровные площадки ровно по потолку. Здесь верх сжимается и к
    // потолку только стремится, поэтому вершины разной высоты.
    //
    // Сжатие экспонентой, а не дробью: дробь прижимала всё выше
    // сотни к ста десяти, и вершины выходили столами под снегом.
    auto ceilingOf = [](f32 v) {
        if (v > 100.f) v = 100.f + 22.f * (1.f - dmath::exp(-(v - 100.f) / 22.f));
        return std::clamp(v, 1.f, 124.f);
    };
    // Мягкое дно — так же, как потолок. Впадины рельефа уходили до
    // первого блока, и дно глубокого моря лежало прямо на нижнем
    // блоке мира. Ниже FLOOR_SOFT глубина сжимается экспонентой к
    // SEA_FLOOR_MIN: дно и глубже, и мельче, но не на краю мира.
    auto floorOf = [](f32 v) {
        constexpr f32 FLOOR_SOFT = 12.f, FLOOR_MIN = (f32)SEA_FLOOR_MIN;
        if (v < FLOOR_SOFT)
            v = FLOOR_MIN + (FLOOR_SOFT - FLOOR_MIN) * dmath::exp(-(FLOOR_SOFT - v) / (FLOOR_SOFT - FLOOR_MIN));
        return v;
    };
    h = ceilingOf(floorOf(h));
    col.heightRoute = ceilingOf(floorOf(ls.route));
    // Суша для стока — всегда выше моря. Гидросеть решает, где море,
    // по настоящей высоте, а заливает впадины — по этой; узел суши у
    // берега с высотой стока ниже уровня моря получал тот же уровень
    // заливки, что и море, не находил, куда стечь, и река обрывалась
    // в шаге от устья.
    if ((i32)h > SEA_LEVEL)
        col.heightRoute = std::max(col.heightRoute, (f32)SEA_LEVEL + 0.5f);
    // Рельеф под постройками (earthworks.h): площадка деревни и
    // переход от неё. Только высота поверхности — сток гидросети
    // (heightRoute) остаётся природным: реки не знают о деревнях.
    if (shaped) h = shapeForStructures(*this, x, z, h);
    col.surface = (i32)h;
    col.heightF = h;

    // Биом уточняется уже по фактической высоте.
    biome_.classify(col.climate, col.surface);

    // Кратер: у вулкана срезана верхушка, и в ней стоит лава.
    // Именно по нему вулкан и отличают от горы — не цветом камня.
    if (col.climate.biome == Volcanic && col.climate.uplift > 0.80f) {
        const f32 k = (col.climate.uplift - 0.80f) / 0.20f;
        const i32 depth = (i32)(k * 15.f);
        if (depth >= 3) {
            const i32 rim = col.surface;
            col.surface -= depth;
            if (col.surface < 2) col.surface = 2;
            col.heightF = (f32)col.surface;
            col.heightRoute = std::min(col.heightRoute, col.heightF);
            // Лава не вровень с краем: полный до краёв кратер
            // читается как лужа, а не как жерло.
            col.lavaTop = rim - 3;
            if (col.lavaTop <= col.surface) col.lavaTop = 0;
        }
    }
    return col;
}

i32 TerrainGenerator::reliefHeight(i32 x, i32 z) const {
    return column(x, z).surface;
}

namespace {
/// Земля после рек и верх воды над ней (-1 — воды нет): одно правило
/// для groundHeight и standHeight.
i32 groundAndWater(const TerrainGenerator& t, i32 x, i32 z, bool* wet, bool* lava, i32& waterTop) {
    const TerrainGenerator::Column col = t.column(x, z);
    if (lava) *lava = col.lavaTop > 0;
    waterTop = -1;
    // Кратер вулкана реки не трогают (applyRivers) — и здесь ответ тот же.
    if (col.lavaTop > 0) {
        if (wet) *wet = false;
        return col.surface;
    }
    const hydro::ColumnWater r = t.hydrology().column(x, z, col.surface);
    const i32 ground = r.kind == hydro::ColumnWater::None ? col.surface : r.surface;
    waterTop = r.waterTop;
    // Море — налито до своего уровня над всем, что ниже (applyLiquids).
    if (ground <= TerrainGenerator::SEA_LEVEL)
        waterTop = std::max(waterTop, (i32)TerrainGenerator::SEA_LEVEL);
    if (wet) *wet = waterTop >= ground || r.bank || r.bar;
    return ground;
}
} // namespace

i32 TerrainGenerator::groundHeight(i32 x, i32 z, bool* wet, bool* lava) const {
    i32 water = -1;
    return groundAndWater(*this, x, z, wet, lava, water);
}

i32 TerrainGenerator::standHeight(i32 x, i32 z) const {
    i32 water = -1;
    const i32 ground = groundAndWater(*this, x, z, nullptr, nullptr, water);
    return std::max(ground, water + 1);
}

i32 TerrainGenerator::naturalSurfaceHeight(i32 x, i32 z) const {
    return naturalColumn(x, z).surface;
}

BiomeId TerrainGenerator::biomeAt(i32 x, i32 z) const {
    return column(x, z).climate.biome;
}


TerrainGenerator::CaveDensity
TerrainGenerator::caveDensity(f32 x, f32 y, f32 z) const {
    // Две ridged-поверхности: туннель там, где обе близки к единице.
    // По вертикали шум сжат в 1.6 раза — ходы получаются пологими.
    constexpr f32 SCALE = 1.f / 48.f;
    const f32 sx = x * SCALE, sy = y * SCALE * 1.6f, sz = z * SCALE;

    CaveDensity d;
    const f32 a = cavesA_.sample3D(sx, sy, sz);
    const f32 b = cavesB_.sample3D(sx, sy, sz);
    d.tunnel = std::min(1.f - std::fabs(a), 1.f - std::fabs(b));
    d.hall   = cavesA_.fbm3D(x * 0.008f, y * 0.015f, z * 0.008f, 3);
    return d;
}

bool TerrainGenerator::isCave(i32 x, i32 y, i32 z) const {
    return isCaveAt(caveDensity((f32)x, (f32)y, (f32)z), y);
}

bool TerrainGenerator::oreVeinAt(i32 vcx, i32 vcy, i32 vcz, const Column& col, OreVein& out) const {
    constexpr i32 CELL = ORE_CELL;
    // Глубина середины клетки под землёй: жилы — в толще, а не по
    // высоте мира. Прежде выше 80-го блока руды не было вовсе, и гора
    // была пустой до самого подножия (аудит связности, §3.1).
    const i32 depth = col.surface - (vcy * CELL + CELL / 2);
    if (depth < 4) return false;
    const OreProfile& prof = oreProfile(col.climate.biome);

    // Детерминированный хэш
    u64 h64 = (u64)(u32)vcx * 0x9E3779B97F4A7C15ULL;
    h64 ^= (u64)(u32)vcy * 0xC4CEB9FE1A85EC53ULL;
    h64 ^= (u64)(u32)vcz * 0xFF51AFD7ED558CCDULL;
    h64 ^= seed_ ^ 0x0AE5ULL;
    h64 ^= h64 >> 33; h64 *= 0xFF51AFD7ED558CCDULL;
    h64 ^= h64 >> 33;
    const u32 h = (u32)h64;

    // Жила — в density клетках из 256: реже прежних 31 (решение автора
    // 22 октября 2026: «одной жилы хватает на всё»).
    if ((h & 0xFF) >= prof.density) return false;
    // Золото — восьмыми по биому, глубже — больше.
    const u32 gold = depth >= ORE_DEEP ? prof.goldDeep : prof.goldShallow;
    out.kind = ((h >> 8) & 7) < gold ? GOLD_ORE : IRON_ORE;
    // Центр жилы внутри ячейки, радиус 1.25..2: мельче прежних 1.5..2.5,
    // жила — горсть руды, а не запас на всю игру.
    out.center = { (f32)(vcx * CELL) + (f32)(h & 0xF) / 16.f * (f32)CELL,
                   (f32)(vcy * CELL) + (f32)((h >> 8) & 0xF) / 16.f * (f32)CELL,
                   (f32)(vcz * CELL) + (f32)((h >> 16) & 0xF) / 16.f * (f32)CELL };
    out.radius = 1.25f + (f32)((h >> 24) & 0xFF) / 255.f * 0.75f;
    return true;
}

u16 TerrainGenerator::oreAt(i32 x, i32 y, i32 z) const {
    const i32 cx = x >> 2, cy = y >> 2, cz = z >> 2;
    const glm::vec3 p = { (f32)x + 0.5f, (f32)y + 0.5f, (f32)z + 0.5f };
    // 3x3x3 клетки-соседа: жила может заходить в текущую. Колонка — одна
    // на столбик клеток.
    Column cols[3][3];
    for (i32 ddz = -1; ddz <= 1; ++ddz)
        for (i32 ddx = -1; ddx <= 1; ++ddx) cols[ddz + 1][ddx + 1] = oreColumn(cx + ddx, cz + ddz);
    for (i32 ddy = -1; ddy <= 1; ++ddy)
        for (i32 ddz = -1; ddz <= 1; ++ddz)
            for (i32 ddx = -1; ddx <= 1; ++ddx) {
                OreVein v;
                if (!oreVeinAt(cx + ddx, cy + ddy, cz + ddz, cols[ddz + 1][ddx + 1], v)) continue;
                const glm::vec3 d = p - v.center;
                if (glm::dot(d, d) < v.radius * v.radius) return v.kind;
            }
    return STONE;
}

const OreProfile& oreProfile(BiomeId b) {
    // Горы — богаче всех, железо и золото; пустыня и вулкан — золото;
    // равнины, леса и холодные края — железо; болото, берег, море и
    // Чёрный лес — руды мало (решение автора 22 октября 2026).
    static const OreProfile RICH_MOUNTAIN{ 26, 3, 4 };
    static const OreProfile GOLD_LAND{ 18, 4, 6 };
    static const OreProfile IRON_LAND{ 20, 0, 2 };
    static const OreProfile POOR{ 8, 0, 2 };
    switch (b) {
        case Mountains: return RICH_MOUNTAIN;
        case Desert:
        case Volcanic:  return GOLD_LAND;
        case Plains:
        case Forest:
        case Taiga:
        case Tundra:
        case Savanna:   return IRON_LAND;
        case Ocean:
        case Beach:
        case Swamp:
        case Blight:
        case BIOME_COUNT: break;
    }
    return POOR;
}

bool oreCommonIn(BiomeId b, u16 ore) {
    const OreProfile& p = oreProfile(b);
    if (p.density < 16) return false;
    const u32 eighths = ore == GOLD_ORE ? p.goldShallow : ore == IRON_ORE ? 8u - p.goldShallow : 0u;
    return eighths >= 2;
}

} // namespace world
