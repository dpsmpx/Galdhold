// ============================================================
// tools/worldmap — карта мира по слоям и цифры генератора.
//
// Глазами генератор проверяют с высоты птичьего полёта: там видно,
// есть ли у мира крупные формы или это ровный шум, как лежат хребты,
// куда текут реки и где кончается один биом и начинается другой. Из
// кадра с земли этого не понять — туман съедает всё дальше трёхсот
// блоков.
//
// Та же генерация, что в игре (TerrainGenerator, гидрология), без
// рендера: колонка за колонкой, пиксель за пикселем.
//
//   ./tools/worldmap/run.sh --seed 1 --layer relief --out build/worldmap/s1
//   ./tools/worldmap/run.sh --seed 1 --layer all --stats
//
// Слои — по звеньям цепочки генерации; раскраска общая с игрой
// (world/gen_layers.h, экран «Слои мира»):
//   macro       крупный рельеф: высота, по которой течёт вода;
//   meso        средние формы: холмы, гребни, террасы (высота минус крупная);
//   height      итоговая высота;  slope — крутизна;
//   landform    тип рельефа;  region — характер области;
//   humidity, temperature — климат;  biome — биом;
//   water       реки, озёра, море;  basins — водосборы гидросети;
//   influence   близость воды (сырость);
//   vegetation  доля деревьев;  decor — густота мелочи (трава, цветы, камни);
//   relief      сводная карта: рельеф с отмывкой, цвет поверхности, вода.
// all — все подряд.
//
// --stats печатает цифры для сравнения до/после: распределение высот
// и уклонов, перепад высот по областям, доли биомов, резкость границ,
// доля воды, а также время генерации чанков (p50/p95/p99/худший) и
// растения в них: записей на чанк, память, виды.
// ============================================================
#include "world/terrain.h"
#include "world/features.h"
#include "world/gen_layers.h"
#include "world/flora.h"
#include "world/block_types.h"
#include "world/chunk.h"
#include "render/iso_png.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace world;

namespace {

struct Opts {
    u64 seed = 1;
    i32 cx = 0, cz = 0;        ///< центр карты, блоки
    i32 px = 1024;             ///< сторона картинки, пиксели
    i32 scale = 4;             ///< блоков на пиксель
    std::string layer = "relief";
    std::string out = "build/worldmap/map";
    bool stats = false;
    i32 chunks = 400;          ///< сколько чанков мерить в --stats
};

using Cell = GenLayerCell;

void writeLayer(const Opts& o, const TerrainGenerator& gen, const GenLayerGrid& g,
                GenLayer layer) {
    std::vector<u8> rgb;
    renderGenLayer(gen, g, layer, rgb);
    const std::string path = o.out + "_" + genLayerId(layer) + ".png";
    if (render::writePngFile(path.c_str(), rgb.data(), (u32)o.px, (u32)o.px))
        std::printf("worldmap: %s\n", path.c_str());
    else
        std::printf("worldmap: не записан %s\n", path.c_str());
}

f64 pct(std::vector<f64>& v, f64 q) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    return v[(usize)std::min<f64>((f64)v.size() - 1, q * (f64)(v.size() - 1))];
}

void printStats(const Opts& o, const TerrainGenerator& gen, const GenLayerGrid& g) {
    const std::vector<Cell>& cells = g.cells;
    const i32 n = o.px;
    std::vector<f64> hs, slopes;
    hs.reserve(cells.size()); slopes.reserve(cells.size());
    u32 biomeCount[BIOME_COUNT] = {};
    u32 edges = 0, pairs = 0, wet = 0, river = 0, steep2 = 0, steep4 = 0;
    for (i32 j = 0; j < n; ++j)
        for (i32 i = 0; i < n; ++i) {
            const Cell& c = cells[(usize)j * n + i];
            hs.push_back(c.ground);
            ++biomeCount[c.col.climate.biome];
            if (genLayerWet(c)) ++wet;
            if (c.water.kind == hydro::ColumnWater::Channel) ++river;
            if (i + 1 < n) {
                const Cell& r = cells[(usize)j * n + i + 1];
                ++pairs;
                if (r.col.climate.biome != c.col.climate.biome) ++edges;
                const f64 s = std::fabs((f64)(r.ground - c.ground)) / o.scale;
                slopes.push_back(s);
                if (s >= 2.0) ++steep2;
                if (s >= 4.0) ++steep4;
            }
        }
    const f64 N = (f64)cells.size();
    std::printf("\n== seed %llu, область %d блоков, шаг %d ==\n",
                (unsigned long long)o.seed, n * o.scale, o.scale);
    std::printf("высота земли      p5 %.0f  p50 %.0f  p95 %.0f  max %.0f\n",
                pct(hs, 0.05), pct(hs, 0.5), pct(hs, 0.95), pct(hs, 1.0));
    std::printf("уклон, блок/блок  p50 %.2f  p90 %.2f  p99 %.2f;  >=2: %.1f%%  >=4: %.2f%%\n",
                pct(slopes, 0.5), pct(slopes, 0.9), pct(slopes, 0.99),
                100.0 * steep2 / std::max<u32>(1, pairs), 100.0 * steep4 / std::max<u32>(1, pairs));

    // Перепад высот в окнах 256 блоков: насколько разный характер у
    // областей. Ровный шум даёт узкое распределение — все окна похожи.
    {
        const i32 w = std::max(1, 256 / o.scale);
        std::vector<f64> reliefs;
        for (i32 j0 = 0; j0 + w <= n; j0 += w)
            for (i32 i0 = 0; i0 + w <= n; i0 += w) {
                i32 lo = 1 << 30, hi = -(1 << 30);
                for (i32 j = j0; j < j0 + w; ++j)
                    for (i32 i = i0; i < i0 + w; ++i) {
                        const i32 g = cells[(usize)j * n + i].ground;
                        lo = std::min(lo, g); hi = std::max(hi, g);
                    }
                reliefs.push_back(hi - lo);
            }
        std::printf("перепад в окне 256  p10 %.0f  p50 %.0f  p90 %.0f  max %.0f  (окон %zu)\n",
                    pct(reliefs, 0.1), pct(reliefs, 0.5), pct(reliefs, 0.9),
                    pct(reliefs, 1.0), reliefs.size());
    }
    std::printf("вода %.1f%%, из неё русла %.2f%% площади\n", 100.0 * wet / N, 100.0 * river / N);
    std::printf("граница биомов: %.2f%% соседних пар (на шаг %d)\n",
                100.0 * edges / std::max<u32>(1, pairs), o.scale);
    std::printf("биомы:");
    for (u32 b = 0; b < BIOME_COUNT; ++b)
        if (biomeCount[b]) std::printf(" %s %.1f%%", gen.field().def((BiomeId)b).name,
                                       100.0 * biomeCount[b] / N);
    std::printf("\n");

    // ---- Генерация чанков ----
    if (o.chunks <= 0) return;
    auto chunk = std::make_unique<Chunk>();
    std::vector<TerrainGenerator::Column> cols;
    std::vector<f64> msCols, msGen;
    std::vector<f64> perChunk;
    usize kinds[(usize)FloraKind::Count] = {};
    u64 state = o.seed * 0x9E3779B97F4A7C15ull + 7;
    auto rnd = [&]() { state ^= state << 13; state ^= state >> 7; state ^= state << 17; return state; };
    const i32 half = n * o.scale / 2 / CHUNK_SIZE;
    // Прогрев: плитки гидросети считаются один раз на 2000 блоков, и в
    // стоимость чанка они войти не должны. Греются те же плитки, что
    // игра строит заранее в фоне (TerrainSource::prefetch): вокруг чанка
    // с запасом MAX_REACH + PREFETCH_MARGIN. Одной своей плитки мало:
    // место подземелья или деревни в соседней ячейке судится по воде
    // своей плитки, и её постройка — сотня миллисекунд — ложилась в
    // чанк, которого игра так не ждёт.
    constexpr i32 WARM = hydro::MAX_REACH + hydro::PREFETCH_MARGIN;
    for (i32 k = 0; k < o.chunks; ++k) {
        const i32 ccx = o.cx / CHUNK_SIZE + (i32)(rnd() % (u64)(2 * half + 1)) - half;
        const i32 ccz = o.cz / CHUNK_SIZE + (i32)(rnd() % (u64)(2 * half + 1)) - half;
        const i32 bx = ccx * CHUNK_SIZE, bz = ccz * CHUNK_SIZE;
        for (i32 tz = hydro::tileOfBlock(bz - WARM); tz <= hydro::tileOfBlock(bz + CHUNK_SIZE - 1 + WARM); ++tz)
            for (i32 tx = hydro::tileOfBlock(bx - WARM); tx <= hydro::tileOfBlock(bx + CHUNK_SIZE - 1 + WARM); ++tx)
                gen.hydrology().tile(tx, tz);
    }
    state = o.seed * 0x9E3779B97F4A7C15ull + 7;
    for (i32 k = 0; k < o.chunks; ++k) {
        const i32 ccx = o.cx / CHUNK_SIZE + (i32)(rnd() % (u64)(2 * half + 1)) - half;
        const i32 ccz = o.cz / CHUNK_SIZE + (i32)(rnd() % (u64)(2 * half + 1)) - half;
        chunk->coord = { ccx, 0, ccz };
        const auto t0 = std::chrono::steady_clock::now();
        computeChunkColumns(gen, ccx, ccz, cols);
        const auto t1 = std::chrono::steady_clock::now();
        generateChunkVoxels(*chunk, gen, cols.data(), o.seed);
        const auto t2 = std::chrono::steady_clock::now();
        msCols.push_back(std::chrono::duration<f64, std::milli>(t1 - t0).count());
        msGen.push_back(std::chrono::duration<f64, std::milli>(t2 - t0).count());
        perChunk.push_back((f64)chunk->flora.size());
        for (const auto& f : chunk->flora) ++kinds[(usize)f.kind];
    }
    std::printf("чанк: колонки p50 %.2f мс; целиком p50 %.2f  p95 %.2f  p99 %.2f  худший %.2f мс (%d чанков)\n",
                pct(msCols, 0.5), pct(msGen, 0.5), pct(msGen, 0.95), pct(msGen, 0.99),
                pct(msGen, 1.0), o.chunks);
    f64 sum = 0.0;
    for (f64 v : perChunk) sum += v;
    std::printf("растения: на чанк p50 %.0f  p95 %.0f  max %.0f, в среднем %.0f (%.2f КБ записей)\n",
                pct(perChunk, 0.5), pct(perChunk, 0.95), pct(perChunk, 1.0),
                sum / (f64)o.chunks, sum / (f64)o.chunks * sizeof(FloraInstance) / 1024.0);
    static const char* NAMES[] = { "дуб", "берёза", "ель", "акация", "пальма", "сухостой", "кактус",
                                   "куст", "сухой куст", "папоротник", "трава", "высокая трава",
                                   "цветы", "тростник", "галька", "камень", "бревно", "пень", "грибы",
                                   "факел", "станок", "ягодный куст" };
    static_assert(sizeof(NAMES) / sizeof(NAMES[0]) == (usize)FloraKind::Count);
    std::printf("растения по видам:");
    for (usize k = 0; k < (usize)FloraKind::Count; ++k)
        if (kinds[k]) std::printf(" %s %.1f%%", NAMES[k], 100.0 * (f64)kinds[k] / std::max(1.0, sum));
    std::printf("\n");
}

} // namespace

int main(int argc, char** argv) {
    world::registerBlockTypes();   // блоки игры — до первого мира
    Opts o;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> const char* { return (i + 1 < argc) ? argv[++i] : "0"; };
        if      (a == "--seed")   o.seed = (u64)std::strtoull(next(), nullptr, 10);
        else if (a == "--center") { o.cx = std::atoi(next()); o.cz = std::atoi(next()); }
        else if (a == "--px")     o.px = std::max(16, std::atoi(next()));
        else if (a == "--scale")  o.scale = std::max(1, std::atoi(next()));
        else if (a == "--layer")  o.layer = next();
        else if (a == "--out")    o.out = next();
        else if (a == "--stats")  o.stats = true;
        else if (a == "--chunks") o.chunks = std::atoi(next());
        else { std::printf("worldmap: неизвестный ключ %s\n", a.c_str()); return 2; }
    }
    blocks();
    TerrainGenerator gen(o.seed);
    GenLayerGrid grid;
    const auto t0 = std::chrono::steady_clock::now();
    buildGenLayerGrid(gen, o.cx, o.cz, o.px, o.scale, grid);
    const f64 ms = std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("worldmap: %d x %d колонок за %.0f мс (с гидросетью)\n", o.px, o.px, ms);

    if (o.layer == "all") {
        for (u32 l = 0; l < GEN_LAYER_COUNT; ++l) writeLayer(o, gen, grid, (GenLayer)l);
    } else if (o.layer != "none") {
        GenLayer l;
        if (!genLayerById(o.layer, l)) {
            std::printf("worldmap: нет слоя «%s»\n", o.layer.c_str());
            return 2;
        }
        writeLayer(o, gen, grid, l);
    }
    if (o.stats) printStats(o, gen, grid);
    return 0;
}
