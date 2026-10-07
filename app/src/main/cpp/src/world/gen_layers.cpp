/**
 * @file gen_layers.cpp
 * @brief Мир: слои генерации — карта с высоты по звеньям цепочки.
 */
// Генерация мира одинакова бит в бит на любой платформе (DECISIONS Р2):
// строгая плавающая точка — до всех включений (core/det_math.h).
#include "../core/det_math.h"
STRICT_FP_BEGIN
#include "gen_layers.h"
#include "biome.h"
#include "block_types.h"
#include "flora.h"
#include "landform.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <string>
#include <vector>

namespace world {

namespace {

struct LayerName { GenLayer layer; const char* id; const char* title; };
// Порядок — порядок GenLayer: экран листает слои по номеру.
constexpr LayerName NAMES[GEN_LAYER_COUNT] = {
    { GenLayer::Relief,      "relief",      "Relief" },
    { GenLayer::Height,      "height",      "Height" },
    { GenLayer::Macro,       "macro",       "Large landforms" },
    { GenLayer::Meso,        "meso",        "Hills and ridges" },
    { GenLayer::Slope,       "slope",       "Slope" },
    { GenLayer::Landform,    "landform",    "Landform" },
    { GenLayer::Region,      "region",      "Region" },
    { GenLayer::Humidity,    "humidity",    "Humidity" },
    { GenLayer::Temperature, "temperature", "Temperature" },
    { GenLayer::Biome,       "biome",       "Biome" },
    { GenLayer::Water,       "water",       "Water" },
    { GenLayer::Basins,      "basins",      "River basins" },
    { GenLayer::Influence,   "influence",   "Near water" },
    { GenLayer::Vegetation,  "vegetation",  "Trees" },
    { GenLayer::Decor,       "decor",       "Undergrowth" },
};

u8 clamp8(f32 v) { return (u8)std::clamp(v, 0.f, 255.f); }

void rgbOf(u32 c, f32& r, f32& g, f32& b) {
    r = (f32)((c >> 24) & 0xFF); g = (f32)((c >> 16) & 0xFF); b = (f32)((c >> 8) & 0xFF);
}

/// Зелёная шкала 0..1: от голой земли к чаще.
void greens(f32 v, u8* o) {
    v = std::clamp(v, 0.f, 1.f);
    o[0] = clamp8(236 - v * 206); o[1] = clamp8(232 - v * 112); o[2] = clamp8(210 - v * 180);
}

/// Цвет для числа в [-1, 1]: синий — ноль — красный.
void diverging(f32 v, u8* o) {
    v = std::clamp(v, -1.f, 1.f);
    if (v < 0.f) { o[0] = clamp8(255 + v * 200); o[1] = clamp8(255 + v * 140); o[2] = 255; }
    else         { o[0] = 255; o[1] = clamp8(255 - v * 140); o[2] = clamp8(255 - v * 200); }
}

void waterBlue(u8* o) { o[0] = 40; o[1] = 90; o[2] = 200; }

const u32 BIOME_RGB[BIOME_COUNT] = {
    0x2E5A9Cu, 0xE8D8A0u, 0x8CC66Au, 0x3E8C3Au, 0x4E7A5Au, 0xE0C878u,
    0xC0B060u, 0xE8F0F4u, 0x8A8A8Au, 0x5A7A4Au, 0x8A3A2Au, 0x4A3A3Au,
};

/// Спокойный цвет водосбора по его номеру: соседние бассейны
/// различимы, а карта не пестрит кислотой.
void basinColor(u32 basin, u8* o) {
    u32 h = basin * 2654435761u;
    h ^= h >> 15;
    o[0] = (u8)(120 + (h & 0x7F));
    o[1] = (u8)(120 + ((h >> 8) & 0x7F));
    o[2] = (u8)(120 + ((h >> 16) & 0x7F));
}

} // namespace

const char* genLayerId(GenLayer l) {
    return (u32)l < GEN_LAYER_COUNT ? NAMES[(u32)l].id : "?";
}

const char* genLayerTitle(GenLayer l) {
    return (u32)l < GEN_LAYER_COUNT ? NAMES[(u32)l].title : "?";
}

bool genLayerById(const std::string& id, GenLayer& out) {
    for (const LayerName& n : NAMES)
        if (id == n.id) { out = n.layer; return true; }
    return false;
}

const GenLayerCell& GenLayerGrid::at(i32 i, i32 j) const {
    i = std::clamp(i, 0, px - 1);
    j = std::clamp(j, 0, px - 1);
    return cells[(usize)j * (usize)px + (usize)i];
}

bool buildGenLayerGrid(const TerrainGenerator& gen, i32 cx, i32 cz, i32 px, i32 scale,
                       GenLayerGrid& out, const std::atomic<bool>* cancel,
                       std::atomic<i32>* rowsDone)
{
    out.px = std::max(1, px);
    out.scale = std::max(1, scale);
    out.cx = cx;
    out.cz = cz;
    out.cells.assign((usize)out.px * (usize)out.px, GenLayerCell{});
    for (i32 j = 0; j < out.px; ++j) {
        if (cancel && cancel->load(std::memory_order_relaxed)) return false;
        for (i32 i = 0; i < out.px; ++i) {
            GenLayerCell& c = out.cells[(usize)j * (usize)out.px + (usize)i];
            c.wx = out.worldX(i);
            c.wz = out.worldZ(j);
            c.col = gen.column(c.wx, c.wz);
            c.water = gen.hydrology().column(c.wx, c.wz, c.col.surface);
            c.ground = c.water.kind == hydro::ColumnWater::None ? c.col.surface
                                                                : c.water.surface;
        }
        if (rowsDone) rowsDone->store(j + 1, std::memory_order_relaxed);
    }
    return true;
}

bool genLayerWet(const GenLayerCell& c) {
    if (c.water.waterTop >= 0) return true;
    return c.ground <= TerrainGenerator::SEA_LEVEL;
}

void genLayerPixel(const TerrainGenerator& gen, const GenLayerGrid& g,
                   i32 i, i32 j, GenLayer layer, u8* p)
{
    const GenLayerCell& c = g.at(i, j);
    const f32 gx = (f32)(g.at(i + 1, j).ground - g.at(i - 1, j).ground) / (2.f * (f32)g.scale);
    const f32 gz = (f32)(g.at(i, j + 1).ground - g.at(i, j - 1).ground) / (2.f * (f32)g.scale);
    const f32 slope = std::sqrt(gx * gx + gz * gz);
    const bool wet = genLayerWet(c);

    switch (layer) {
        case GenLayer::Height: {
            const u8 v = clamp8((f32)c.ground * 2.f);
            p[0] = p[1] = p[2] = v;
            break;
        }
        case GenLayer::Macro: {
            const u8 v = clamp8(c.col.heightRoute * 2.f);
            p[0] = p[1] = p[2] = v;
            break;
        }
        case GenLayer::Meso:
            diverging(((f32)c.col.surface - c.col.heightRoute) / 24.f, p);
            break;
        case GenLayer::Influence:
            if (wet) { waterBlue(p); break; }
            {
                const f32 v = std::clamp(c.water.near, 0.f, 1.f);
                p[0] = clamp8(240 - v * 170); p[1] = clamp8(236 - v * 60); p[2] = clamp8(220 - v * 60);
            }
            break;
        case GenLayer::Vegetation:
            if (wet) waterBlue(p);
            else greens(floraTreeCover(gen, c.col, c.wx, c.wz, c.water.near) / 0.85f, p);
            break;
        case GenLayer::Decor:
            if (wet) waterBlue(p);
            else greens(floraDecorDensity(gen, c.col, c.wx, c.wz, c.water.near), p);
            break;
        case GenLayer::Biome: {
            const u32 rgb = BIOME_RGB[c.col.climate.biome];
            p[0] = (u8)(rgb >> 16); p[1] = (u8)(rgb >> 8); p[2] = (u8)rgb;
            break;
        }
        case GenLayer::Humidity:
            diverging(-c.col.climate.humidity, p);
            break;
        case GenLayer::Temperature:
            diverging(c.col.climate.temperature, p);
            break;
        case GenLayer::Slope: {
            const u8 v = clamp8(255.f - slope * 100.f);
            p[0] = p[1] = p[2] = v;
            break;
        }
        case GenLayer::Water:
            if (wet) waterBlue(p);
            else if (c.water.bank) { p[0] = 120; p[1] = 170; p[2] = 230; }
            else { const u8 v = clamp8(40.f + (f32)c.ground * 1.5f); p[0] = p[1] = p[2] = v; }
            break;
        case GenLayer::Basins: {
            // Водосбор узла грубой сетки гидрологии (Hydrology::node):
            // куда стечёт дождь, упавший здесь. Рельеф отмывкой — чтобы
            // было видно, что границы бассейнов идут по хребтам.
            if (wet) { waterBlue(p); break; }
            const hydro::NodeInfo n = gen.hydrology().node(c.wx >> hydro::NODE_SHIFT,
                                                           c.wz >> hydro::NODE_SHIFT);
            basinColor(n.basin, p);
            const f32 shade = std::clamp(1.f + (-gx - gz) * 0.45f, 0.55f, 1.3f);
            p[0] = clamp8((f32)p[0] * shade);
            p[1] = clamp8((f32)p[1] * shade);
            p[2] = clamp8((f32)p[2] * shade);
            break;
        }
        case GenLayer::Landform: {
            const u32 rgb = landformDebugColor(c.col.landform);
            p[0] = (u8)(rgb >> 16); p[1] = (u8)(rgb >> 8); p[2] = (u8)rgb;
            break;
        }
        case GenLayer::Region:
            diverging(c.col.climate.region * 2.f - 1.f, p);
            break;
        case GenLayer::Relief:
        default: {
            const BiomeDef& bd = gen.field().def(c.col.climate.biome);
            u32 top = blocks().get(bd.surfaceBlock).colorTop;
            if (c.col.climate.biome == Mountains && c.ground > TerrainGenerator::SNOW_LINE)
                top = blocks().get(SNOW).colorTop;
            f32 r, gg, b;
            rgbOf(top, r, gg, b);
            // Отмывка: свет с северо-запада, как на бумажных картах.
            const f32 shade = std::clamp(1.f + (-gx - gz) * 0.55f, 0.45f, 1.45f);
            const f32 alt = 0.85f + (f32)c.ground / 300.f;
            r *= shade * alt; gg *= shade * alt; b *= shade * alt;
            if (wet) {
                const f32 depth = (f32)std::max(0, (c.water.waterTop >= 0 ? c.water.waterTop
                                                                          : TerrainGenerator::SEA_LEVEL)
                                                   - c.ground);
                const f32 k = std::clamp(depth / 14.f, 0.f, 1.f);
                r = 70 - 40 * k; gg = 130 - 50 * k; b = 210 - 40 * k;
            }
            p[0] = clamp8(r); p[1] = clamp8(gg); p[2] = clamp8(b);
            break;
        }
    }
}

void renderGenLayer(const TerrainGenerator& gen, const GenLayerGrid& g,
                    GenLayer layer, std::vector<u8>& rgb)
{
    rgb.assign((usize)g.px * (usize)g.px * 3, 0);
    for (i32 j = 0; j < g.px; ++j)
        for (i32 i = 0; i < g.px; ++i)
            genLayerPixel(gen, g, i, j, layer, &rgb[((usize)j * (usize)g.px + (usize)i) * 3]);
}

} // namespace world
