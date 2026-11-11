// ============================================================
// tools/hostcheck/tests_world.cpp — проверки Galdhold,
// мир: рельеф, чанки, потоковая загрузка, флора, погода, постройки.
//
// Общее — tests_common.h, порядок запуска — tests_main.cpp.
// ============================================================
#include "tests_common.h"
#include "world/earthworks.h"
#include "world/dungeon.h"
#include "map/known_map.h"
#include "map/place_words.h"
#include "world/story_sites.h"
#include <algorithm>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

// ------------------------------------------------------------
// Генерация ландшафта поверх шума
// ------------------------------------------------------------
void testTerrain() {
    group("world::TerrainGenerator");

    world::TerrainGenerator gen(0xC0FFEE);

    bool inRange = true, varies = false;
    const i32 first = gen.reliefHeight(0, 0);
    for (i32 x = -200; x <= 200; x += 7) {
        for (i32 z = -200; z <= 200; z += 11) {
            const i32 h = gen.reliefHeight(x, z);
            if (h < 1 || h > 127) inRange = false;
            if (h != first) varies = true;
        }
    }
    check(inRange, "высота поверхности в пределах мира");
    check(varies, "рельеф не плоский");

    // Дно моря не ложится на нижний блок мира: впадины сжимаются к
    // SEA_FLOOR_MIN. Смотрится и земля после рек (groundAt) — русло
    // в море не прорезает дно глубже. Нескольких миров и широкой
    // округи хватает, чтобы встретить открытый океан.
    {
        i32 lowest = 999, oceanCols = 0;
        for (const u64 seed : { 0xC0FFEEull, 1ull, 712ull, 0x71A6Eull }) {
            const world::TerrainGenerator g(seed);
            const world::FeatureContext fc{ &g, seed };
            for (i32 x = -3000; x <= 3000; x += 53)
                for (i32 z = -3000; z <= 3000; z += 59) {
                    // Дно моря — природа: площадки построек его не правят.
                    const i32 h = std::min(g.naturalSurfaceHeight(x, z), fc.groundAt(-1, -1, x, z));
                    lowest = std::min(lowest, h);
                    oceanCols += h < world::TerrainGenerator::SEA_LEVEL - 8;
                }
        }
        char om[160];
        std::snprintf(om, sizeof(om), "дно глубже восьми блоков — в %d столбцах, самое низкое — %d (не ниже %d)",
                      oceanCols, lowest, world::TerrainGenerator::SEA_FLOOR_MIN);
        check(oceanCols > 0 && lowest >= world::TerrainGenerator::SEA_FLOOR_MIN, om);
    }

    check(gen.reliefHeight(42, -17) == gen.reliefHeight(42, -17),
          "высота детерминирована");

    world::TerrainGenerator same(0xC0FFEE);
    check(same.reliefHeight(42, -17) == gen.reliefHeight(42, -17),
          "тот же seed — тот же мир");

    std::set<int> biomes;
    for (i32 x = -800; x <= 800; x += 37)
        for (i32 z = -800; z <= 800; z += 41)
            biomes.insert((int)gen.biomeAt(x, z));
    check(biomes.size() >= 3, "встречается несколько биомов");

    bool caveFound = false;
    for (i32 y = 4; y < 40 && !caveFound; ++y)
        for (i32 x = 0; x < 120 && !caveFound; ++x)
            if (gen.isCave(x, y, x / 3)) caveFound = true;
    check(caveFound, "пещеры генерируются");

    // Руда: генерация чанка обходит жилы (applyOres), а точечный
    // запрос oreAt — воксели; ответ обязан совпадать до вокселя, и
    // oreAt здесь эталон. Прежде это правило жило только в
    // комментарии, а сам oreAt не звал никто.
    {
        u32 ore = 0, mismatch = 0;
        for (i32 c = 0; c < 6; ++c) {
            auto ch = std::make_unique<world::Chunk>();
            ch->coord = { c * 7 - 20, 0, c * 5 - 13 };
            ch->draft().fill(world::STONE);
            world::FeatureContext ctx{ &gen, 0xC0FFEEull };
            world::applyOres(*ch, ctx);
            const i32 bx = ch->coord.x * world::CHUNK_SIZE, bz = ch->coord.z * world::CHUNK_SIZE;
            for (i32 x = 0; x < world::CHUNK_SIZE; ++x)
                for (i32 z = 0; z < world::CHUNK_SIZE; ++z) {
                    // Выше поверхности-3 руда не кладётся, ниже 2 — тоже.
                    const i32 limit = gen.column(bx + x, bz + z).surface - 3;
                    for (i32 y = 2; y < limit && y < world::CHUNK_SIZE_Y; ++y) {
                        const u16 got = ch->atIndex(world::chunkIndex(x, y, z));
                        if (got != world::STONE) ++ore;
                        if (got != gen.oreAt(bx + x, y, bz + z)) ++mismatch;
                    }
                }
        }
        char m[160];
        std::snprintf(m, sizeof(m), "руда чанка совпадает с точечным запросом до вокселя "
                      "(руды %u, расхождений %u)", ore, mismatch);
        check(ore > 0 && mismatch == 0, m);
    }
}

// ------------------------------------------------------------
// Рельеф по масштабам (landform.h): регион → формы → мелочь.
//
// Проверяется не «похоже ли на горы», а свойства, которые ломаются
// тихо: детерминизм между экземплярами генератора, совпадение
// точечного запроса с генерацией чанка (крупные поля берутся по
// решётке, и две дороги к ним обязаны сходиться до бита), отсутствие
// швов по границам чанков, разнообразие форм и отсутствие искажений
// вдали от начала мира.
// ------------------------------------------------------------
void testLandformHierarchy() {
    group("рельеф: масштабы, детерминизм, швы, разнообразие");
    world::blocks();

    // ---- 1. Детерминизм и здравость на всём мире ----
    {
        world::TerrainGenerator a(0x1A7DF0ull), b(0x1A7DF0ull);
        u64 st = 0x9E3779B97F4A7C15ull;
        auto rnd = [&]() { st ^= st << 13; st ^= st >> 7; st ^= st << 17; return st; };
        bool same = true, finite = true, inRange = true, routeOk = true;
        for (i32 k = 0; k < 3000; ++k) {
            const i32 x = (i32)(rnd() % 400001ull) - 200000;
            const i32 z = (i32)(rnd() % 400001ull) - 200000;
            // Природная колонка: на всём мире — природа; правленая под
            // постройки в случайной дальней точке строила бы гидросеть
            // округи ради площадки деревни (earthworks.h). Её детерминизм
            // — ниже, у начала мира.
            const auto ca = a.naturalColumn(x, z), cb = b.naturalColumn(x, z);
            if (ca.surface != cb.surface || ca.heightF != cb.heightF ||
                ca.heightRoute != cb.heightRoute || ca.landform != cb.landform ||
                ca.climate.biome != cb.climate.biome) same = false;
            if (!std::isfinite(ca.heightF) || !std::isfinite(ca.heightRoute) ||
                !std::isfinite(ca.ridge)) finite = false;
            if (ca.surface < 1 || ca.surface > 124) inRange = false;
            if (ca.surface > world::TerrainGenerator::SEA_LEVEL &&
                ca.heightRoute <= (f32)world::TerrainGenerator::SEA_LEVEL) routeOk = false;
        }
        check(same, "два генератора одного зерна совпадают до бита на всём мире");
        // Колонка с правкой под постройки — те же два генератора у
        // начала мира, где деревни и строения и стоят.
        // Проверка не пустая, только если правка и правда попалась:
        // считаются точки, где правленая земля отошла от природной.
        bool shapedSame = true;
        u32 shaped = 0;
        for (i32 k = 0; k < 400; ++k) {
            const i32 x = (i32)(rnd() % 2001ull) - 1000;
            const i32 z = (i32)(rnd() % 2001ull) - 1000;
            const auto ca = a.column(x, z), cb = b.column(x, z);
            shapedSame = shapedSame && ca.surface == cb.surface && ca.heightF == cb.heightF &&
                         ca.climate.biome == cb.climate.biome;
            if (ca.surface != a.naturalColumn(x, z).surface) ++shaped;
        }
        char sm[128];
        std::snprintf(sm, sizeof(sm), "и с правкой под постройки — у начала мира "
                      "(правленых точек %u из 400)", shaped);
        check(shapedSame && shaped > 0, sm);
        check(finite, "ни NaN, ни бесконечностей в высотах");
        check(inRange, "высота в пределах мира");
        check(routeOk, "суша для стока всегда выше моря");
    }

    // ---- 2. Точечный запрос = генерация чанка (решётка крупных полей) ----
    {
        world::TerrainGenerator gen(0x5EA11ull);
        const i32 pts[5][2] = { { 0, 0 }, { -1, -1 }, { 37, -210 }, { -4100, 3333 }, { 51234, -76543 } };
        bool same = true;
        std::vector<world::TerrainGenerator::Column> cols;
        for (const auto& p : pts) {
            world::computeChunkColumns(gen, p[0], p[1], cols);
            for (i32 x = 0; x < world::CHUNK_SIZE; ++x)
                for (i32 z = 0; z < world::CHUNK_SIZE; ++z) {
                    const auto c = gen.column(p[0] * 32 + x, p[1] * 32 + z);
                    const auto& d = cols[(usize)x * world::CHUNK_SIZE + z];
                    if (c.heightF != d.heightF || c.surface != d.surface ||
                        c.climate.biome != d.climate.biome) same = false;
                }
        }
        check(same, "колонка точечным запросом совпадает с колонкой чанка до бита");
    }

    // ---- 3. Швы: граница чанка ничем не отличается от середины ----
    //
    // Точно, а не статистикой: у каждой колонки есть ответ, не
    // зависящий от чанка, — naturalSurface() по мировым координатам.
    // Чанк считает крутизну по кайме соседей; одностороннее окно на
    // краю дало бы на границе свой материал. Сравниваются все колонки
    // без рек (реки проверяет rivercheck) — и на границе, и в
    // середине: построек и дорог на границе не больше, чем внутри.
    {
        const u64 SEEDM = 0x5EA11ull;
        world::TerrainGenerator gen(SEEDM);
        auto ch = std::make_unique<world::Chunk>();
        std::vector<world::TerrainGenerator::Column> cols;
        i64 nEdge = 0, badEdge = 0, nIn = 0, badIn = 0;
        const i32 starts[6][2] = { { 10, 20 }, { -300, 150 }, { 900, -700 },
                                   { 40, -90 }, { -1200, -400 }, { 2500, 1800 } };
        for (const auto& st : starts)
            for (i32 i = 0; i < 6; ++i) {
                ch->coord = { st[0] + i, 0, st[1] };
                world::computeChunkColumns(gen, ch->coord.x, ch->coord.z, cols);
                world::generateChunkVoxels(*ch, gen, cols.data(), SEEDM);
                for (i32 x = 0; x < 32; ++x)
                    for (i32 z = 0; z < 32; ++z) {
                        const auto& c = cols[(usize)x * 32 + z];
                        const i32 wx = ch->coord.x * 32 + x, wz = ch->coord.z * 32 + z;
                        if (c.surface <= world::TerrainGenerator::SEA_LEVEL + 1) continue;
                        if (gen.hydrology().column(wx, wz, c.surface).kind !=
                            world::hydro::ColumnWater::None) continue;
                        const u16 top = ch->atIndex(world::chunkIndex(x, c.surface - 1, z));
                        const bool edge = x == 0 || x == 31 || z == 0 || z == 31;
                        const bool bad = top != world::naturalSurface(gen, wx, wz, SEEDM).top;
                        (edge ? nEdge : nIn)++;
                        if (bad) (edge ? badEdge : badIn)++;
                    }
            }
        const f64 re = (f64)badEdge / (f64)std::max<i64>(1, nEdge);
        const f64 ri = (f64)badIn / (f64)std::max<i64>(1, nIn);
        char m[200];
        std::snprintf(m, sizeof(m), "материал не тот, что по мировым координатам: на границе %.2f%% из %lld, внутри %.2f%% из %lld",
                      100.0 * re, (long long)nEdge, 100.0 * ri, (long long)nIn);
        check(true, m);
        check(re <= ri + 0.005,
              "на границе чанка материал поверхности тот же, что дала бы любая другая сборка");
        check(ri < 0.03, "и внутри он почти всюду природный: дороги и постройки — редкость");
    }

    // ---- 4. Разнообразие форм и областей ----
    //
    // По природной колонке: форма рельефа — природа, а правленая под
    // постройки колонка в каждой из двухсот тысяч точек искала бы
    // площадки построек округи с их гидросетью (earthworks.h).
    {
        world::TerrainGenerator gen(0xF0A3ull);
        u32 forms[(u32)world::Landform::Count] = {};
        u32 n = 0;
        for (i32 x = -24000; x <= 24000; x += 97)
            for (i32 z = -24000; z <= 24000; z += 101) {
                ++forms[(u32)gen.naturalColumn(x, z).landform];
                ++n;
            }
        std::string list;
        u32 missing = 0;
        for (u32 f = 0; f < (u32)world::Landform::Count; ++f) {
            char b[48];
            std::snprintf(b, sizeof(b), " %s %.1f%%", world::landformName((world::Landform)f),
                          100.0 * forms[f] / n);
            list += b;
            if (forms[f] * 1000 < n * 2) ++missing;   // меньше 0.2 %
        }
        check(true, ("формы:" + list).c_str());
        check(missing == 0, "есть все формы рельефа: от низин до высокогорья");
        const f64 mount = (f64)(forms[(u32)world::Landform::Mountains] +
                                forms[(u32)world::Landform::Peaks]) / n;
        check(mount > 0.02 && mount < 0.25, "горная страна есть, но мир не из одних гор");

        // Области разные: перепад высот в окне 256 блоков у одних
        // областей мал (равнина), у других велик (горы, холмы).
        std::vector<i32> relief;
        for (i32 wx = -16000; wx < 16000; wx += 1024)
            for (i32 wz = -16000; wz < 16000; wz += 1024) {
                i32 lo = 999, hi = -999;
                for (i32 x = 0; x < 256; x += 8)
                    for (i32 z = 0; z < 256; z += 8) {
                        const i32 h = gen.naturalSurfaceHeight(wx + x, wz + z);
                        if (h <= world::TerrainGenerator::SEA_LEVEL) continue;
                        lo = std::min(lo, h); hi = std::max(hi, h);
                    }
                if (hi > lo) relief.push_back(hi - lo);
            }
        std::sort(relief.begin(), relief.end());
        const i32 p10 = relief[relief.size() / 10], p90 = relief[relief.size() * 9 / 10];
        char m[120];
        std::snprintf(m, sizeof(m), "перепад в окне 256 по суше: p10 %d, p90 %d", p10, p90);
        check(true, m);
        check(p90 >= p10 * 3, "области разного характера: ровные и изрезанные");
    }

    // ---- 5. Вдали от начала мира узор не искажён ----
    //
    // Направление хребтов меняется от области к области. Поворот
    // мировых координат на меняющийся угол сжимал бы узор тем
    // сильнее, чем дальше от начала; здесь — сравнение крутизны гор у
    // начала и в сотне тысяч блоков от него.
    {
        world::TerrainGenerator gen(0x77AA1ull);
        auto steep = [&](i32 cx, i32 cz) {
            std::vector<f32> g;
            for (i32 x = cx - 12000; x <= cx + 12000; x += 53)
                for (i32 z = cz - 12000; z <= cz + 12000; z += 59) {
                    // Крутизна гор — природа: природная колонка (earthworks.h).
                    const auto c = gen.naturalColumn(x, z);
                    if (c.landform != world::Landform::Mountains &&
                        c.landform != world::Landform::Peaks) continue;
                    const f32 dx = gen.naturalColumn(x + 2, z).heightF - gen.naturalColumn(x - 2, z).heightF;
                    const f32 dz = gen.naturalColumn(x, z + 2).heightF - gen.naturalColumn(x, z - 2).heightF;
                    g.push_back(std::sqrt(dx * dx + dz * dz) * 0.25f);
                }
            std::sort(g.begin(), g.end());
            return g.empty() ? 0.f : g[g.size() * 9 / 10];
        };
        const f32 near = steep(0, 0), far = steep(150000, -120000);
        char m[120];
        std::snprintf(m, sizeof(m), "крутизна гор (p90): у начала %.2f, вдали %.2f", near, far);
        check(true, m);
        check(near > 0.3f && far > 0.3f, "горы крутые и там и там");
        check(far < near * 1.6f && far > near / 1.6f, "вдали узор не сжат и не растянут");
    }
}

// ------------------------------------------------------------
// Стык четырёх чанков вокруг начала координат
// ------------------------------------------------------------
//
// Отрицательные координаты — классическое место ошибки: маска и сдвиг
// ведут себя там не так, как деление, и чанк (-1,-1) легко получает
// не тех соседей. Снаружи это выглядит как шов на ровном поле ровно
// по нулевой линии — либо щель, либо двойная стенка внутри земли.
//
// Проверяем то, что видно: на стыке двух сплошных чанков внутренних
// граней нет вовсе, а верхняя поверхность всех четырёх покрыта ровно
// один раз — без дыр и без наложений.
void testChunkSeamAcrossOrigin() {
    group("меш: стык чанков через начало координат");

    world::blocks();

    // Четыре чанка вокруг нуля, все с одинаковым плоским рельефом.
    struct Cell { i32 cx, cz; std::unique_ptr<world::Chunk> c; };
    Cell cells[4] = {
        { -1, -1, std::make_unique<world::Chunk>() },
        { -1,  0, std::make_unique<world::Chunk>() },
        {  0, -1, std::make_unique<world::Chunk>() },
        {  0,  0, std::make_unique<world::Chunk>() },
    };
    for (auto& cell : cells) {
        cell.c->coord = { cell.cx, 0, cell.cz };
        fillFlat(*cell.c, 20, world::STONE);
    }
    auto find = [&](i32 cx, i32 cz) -> const world::Chunk* {
        for (const auto& cell : cells)
            if (cell.cx == cx && cell.cz == cz) return cell.c.get();
        return nullptr;
    };

    // Собираем все четыре меша, каждый — со своими настоящими соседями.
    std::vector<world::Quad> quads;
    f64 topArea = 0.0;
    usize innerFaces = 0;
    i32 badX = 0, badZ = 0; u8 badFace = 0;
    for (const auto& cell : cells) {
        world::ChunkNeighbors nb;
        nb.nx = find(cell.cx - 1, cell.cz);
        nb.px = find(cell.cx + 1, cell.cz);
        nb.nz = find(cell.cx, cell.cz - 1);
        nb.pz = find(cell.cx, cell.cz + 1);
        world::buildGreedyMesh(*cell.c, nb, quads);

        for (const auto& q : quads) {
            const f32 w = glm::length(q.du), h = glm::length(q.dv);
            if (q.v0.face == 2) topArea += (f64)(w * h);

            // Грань, смотрящая в существующего соседа, который в этом
            // месте сплошной, — это стенка внутри земли. Её быть не
            // должно ни на одной из четырёх границ.
            const bool atNegX = (q.v0.face == 1 && q.v0.pos.x == 0.f);
            const bool atPosX = (q.v0.face == 0 && q.v0.pos.x == (f32)world::CHUNK_SIZE);
            const bool atNegZ = (q.v0.face == 5 && q.v0.pos.z == 0.f);
            const bool atPosZ = (q.v0.face == 4 && q.v0.pos.z == (f32)world::CHUNK_SIZE);
            const bool haveNb = (atNegX && nb.nx) || (atPosX && nb.px)
                             || (atNegZ && nb.nz) || (atPosZ && nb.pz);
            // Выше рельефа стенка законна: там у соседа воздух.
            const f32 y0 = q.v0.pos.y;
            if (haveNb && y0 < 20.f) {
                if (!innerFaces) { badX = cell.cx; badZ = cell.cz; badFace = q.v0.face; }
                ++innerFaces;
            }
        }
    }
    if (innerFaces)
        std::printf("       первая: чанк %d,%d грань %u; всего %zu\n",
                    badX, badZ, (unsigned)badFace, innerFaces);
    check(innerFaces == 0, "на стыке сплошных чанков внутренних граней нет");

    const f64 want = 4.0 * (f64)world::CHUNK_SIZE * (f64)world::CHUNK_SIZE;
    check(topArea == want, "верх четырёх чанков покрыт ровно один раз");

    // Тот же стык, но у одного соседа его нет. Тогда грань на границе
    // строить НЕЛЬЗЯ: иначе по краю ещё не загруженного чанка встаёт
    // стена во всю толщу земли, и игрок смотрит в чёрный клин.
    {
        world::ChunkNeighbors lone;
        lone.px = find(0, -1);      // сосед только с одной стороны
        world::buildGreedyMesh(*cells[0].c, lone, quads);
        usize wall = 0;
        for (const auto& q : quads)
            if (q.v0.face == 1 && q.v0.pos.x == 0.f && q.v0.pos.y < 20.f) ++wall;
        check(wall == 0, "по неизвестному соседу стена не строится");
    }

    // Свет на стыке считается по СОСЕДУ, а не по краю своего чанка.
    //
    // Открытость неба берётся из карты верхних непрозрачных клеток, и
    // у этой карты есть рамка в одну клетку шириной — ровно затем,
    // чтобы угол грани на самой границе чанка видел, что стоит по ту
    // сторону. Без рамки стена соседа для нас не существует, её тень
    // не ложится, и по краю каждого чанка идёт светлая кайма в один
    // блок — сетка из швов по всему миру.
    //
    // Проверяется сравнением: одна и та же геометрия, собранная
    // внутри чанка и через границу, обязана дать один и тот же свет.
    {
        constexpr i32 N   = world::CHUNK_SIZE;
        constexpr i32 GND = 20;
        constexpr i32 TOP = 40;

        // Наименьшая открытость неба среди верхних граней, накрывающих
        // колонку: именно её и съедает тень стены.
        auto skyAtColumn = [](const std::vector<world::Quad>& qs,
                              i32 wantX, i32 wantZ) -> int {
            int lowest = 8;
            for (const auto& q : qs) {
                if (q.v0.face != 2) continue;
                const i32 x0 = (i32)q.v0.pos.x, z0 = (i32)q.v0.pos.z;
                const i32 wx = (i32)(q.du.x + q.dv.x);
                const i32 wz = (i32)(q.du.z + q.dv.z);
                if (wantX < x0 || wantX >= x0 + (wx ? wx : 1)) continue;
                if (wantZ < z0 || wantZ >= z0 + (wz ? wz : 1)) continue;
                for (u8 v : q.sky) if ((int)(v & 7) < lowest) lowest = (int)(v & 7);
            }
            return lowest;
        };

        // Внутри одного чанка: стена на x = 0, смотрим колонку x = 1.
        auto inner = std::make_unique<world::Chunk>();
        inner->coord = { 0, 0, 0 };
        fillFlat(*inner, GND, world::STONE);
        for (i32 z = 0; z < N; ++z)
            for (i32 y = GND; y < TOP; ++y)
                inner->setUnlocked(0, y, z, world::STONE);
        world::ChunkNeighbors none;
        world::buildGreedyMesh(*inner, none, quads);
        const int innerSky = skyAtColumn(quads, 1, N / 2);

        // Через границу: стена — последняя колонка соседа слева,
        // смотрим колонку x = 0 своего чанка. Геометрия та же.
        auto west = std::make_unique<world::Chunk>();
        west->coord = { -1, 0, 0 };
        fillFlat(*west, GND, world::STONE);
        for (i32 z = 0; z < N; ++z)
            for (i32 y = GND; y < TOP; ++y)
                west->setUnlocked(N - 1, y, z, world::STONE);
        auto east = std::make_unique<world::Chunk>();
        east->coord = { 0, 0, 0 };
        fillFlat(*east, GND, world::STONE);
        world::ChunkNeighbors seamNb;
        seamNb.nx = west.get();
        world::buildGreedyMesh(*east, seamNb, quads);
        const int seamSky = skyAtColumn(quads, 0, N / 2);

        char msg[160];
        std::snprintf(msg, sizeof(msg),
                      "стена внутри чанка и правда затеняет землю (небо %d из 7)",
                      innerSky);
        check(innerSky < 7, msg);
        std::snprintf(msg, sizeof(msg),
                      "стена соседа затеняет так же, как своя (%d против %d)",
                      seamSky, innerSky);
        check(seamSky == innerSky, msg);
    }
}


// ------------------------------------------------------------
// Синхронизация прохода рендера.
//
// Буфер глубины в движке ОДИН на всю цепочку показа, а кадров в
// работе два. Значит порядок доступа к нему держится исключительно
// на зависимости подпрохода от VK_SUBPASS_EXTERNAL — а она была
// неполной сразу трижды: не ждала позднюю стадию тестов глубины
// (именно на ней глубина дописывается), не делала прошлые записи
// доступными (нулевой srcAccessMask) и не упоминала чтений, хотя
// тест глубины читает. На экране это выглядело как «видно сквозь
// блоки»: глубина одного кадра проверялась против остатков другого.
// ------------------------------------------------------------
void testUnknownNeighborIsNotAir() {
    group("мешер: незагруженный сосед — не воздух");

    world::blocks();

    // Столбик у самой границы чанка: его грань на стыке решается по
    // соседнему чанку.
    auto make = [] {
        auto c = std::make_unique<world::Chunk>();
        c->coord = { 0, 0, 0 };
        for (i32 y = 0; y < 34; ++y)
            for (i32 z = 0; z < world::CHUNK_SIZE; ++z)
                for (i32 x = 0; x < world::CHUNK_SIZE; ++x)
                    c->setUnlocked(x, y, z, world::STONE);
        return c;
    };

    // Сколько граней смотрит в сторону отсутствующего соседа (+X).
    auto facesTowardPlusX = [](const std::vector<world::Quad>& qs) {
        usize n = 0;
        for (const auto& q : qs)
            if (q.v0.face == 0 && q.v0.pos.x >= (f32)world::CHUNK_SIZE) ++n;
        return n;
    };

    std::vector<world::Quad> quads;

    // 1. Соседа нет — состояние неизвестно, грань строить нельзя.
    {
        auto c = make();
        world::ChunkNeighbors nb;   // все указатели пустые
        world::buildGreedyMesh(*c, nb, quads);
        check(facesTowardPlusX(quads) == 0,
              "без соседа наружная грань на стыке не строится");
        check(!quads.empty(), "остальной чанк при этом мешируется");
    }

    // 2. Сосед есть и там воздух — грань открыта.
    auto air = std::make_unique<world::Chunk>();
    air->coord = { 1, 0, 0 };
    {
        auto c = make();
        world::ChunkNeighbors nb;
        nb.px = air.get();
        world::buildGreedyMesh(*c, nb, quads);
        check(facesTowardPlusX(quads) > 0,
              "сосед есть и пуст — грань на стыке появляется");
    }

    // 3. Сосед есть и он сплошной — грань закрыта.
    auto solid = std::make_unique<world::Chunk>();
    solid->coord = { 1, 0, 0 };
    for (i32 y = 0; y < 34; ++y)
        for (i32 z = 0; z < world::CHUNK_SIZE; ++z)
            for (i32 x = 0; x < world::CHUNK_SIZE; ++x)
                solid->setUnlocked(x, y, z, world::STONE);
    {
        auto c = make();
        world::ChunkNeighbors nb;
        nb.px = solid.get();
        world::buildGreedyMesh(*c, nb, quads);
        check(facesTowardPlusX(quads) == 0,
              "сосед есть и сплошной — грань на стыке закрыта");
    }

    // Сам источник: отсутствующий сосед обязан отдаваться отдельным
    // значением, а не воздухом.
    {
        auto c = make();
        world::ChunkNeighbors nb;
        check(world::sampleVoxel(*c, nb, world::CHUNK_SIZE, 10, 0) == world::UNKNOWN,
              "за границей без соседа читается UNKNOWN, а не AIR");
        nb.px = air.get();
        check(world::sampleVoxel(*c, nb, world::CHUNK_SIZE, 10, 0) == world::AIR,
              "с пустым соседом читается настоящий AIR");
        check(world::UNKNOWN != world::AIR, "UNKNOWN и AIR — разные значения");
    }

    // То же на огрублённом уровне: там объём строится отдельно, и
    // неизвестность обязана дожить до мешера.
    {
        auto c = make();
        world::ChunkNeighbors nb;
        world::buildGreedyMesh(*c, nb, quads);
        check(facesTowardPlusX(quads) == 0,
              "стык без соседа пуст");
    }
}

void testNeighborArrivalTriggersRemesh() {
    group("мир: появление соседа перестраивает границу");

    // Механизм: задача генерации ставит в очередь меширование не
    // только своего чанка, но и четырёх соседей по сторонам, а соседей
    // по диагонали — когда их угол больше некому перестроить
    // (testStreamedMeshesMatchFresh). Без этого чанк, смешированный без
    // соседа, навсегда остался бы с дырой на стыке — ровно то, ради
    // чего UNKNOWN и вводился.
    const std::string cm = readSource("app/src/main/cpp/src/world/voxel_world.cpp");
    if (cm.empty()) { check(true, "исходник не найден, проверка пропущена"); return; }

    const usize gen = cm.find("c->generated.store(true");
    check(gen != std::string::npos, "чанк помечается сгенерированным");
    if (gen == std::string::npos) return;

    const std::string after = cm.substr(gen, 2200);
    check(after.find("enqueueMesh(ctx->coord)") != std::string::npos,
          "свой чанк ставится на меширование");
    usize n = 0;
    for (const char* d : { "enqueueMesh({ cx - 1, cz })", "enqueueMesh({ cx + 1, cz })",
                           "enqueueMesh({ cx, cz - 1 })", "enqueueMesh({ cx, cz + 1 })" })
        if (after.find(d) != std::string::npos) ++n;
    check(n == 4, "и все четыре соседа по сторонам — тоже");
    check(after.find("enqueueMesh({ cx + dx, cz + dz })") != std::string::npos,
          "и соседи по диагонали — их угол");

    // Поведение: тот же чанк, смешированный без соседа и с соседом,
    // обязан дать разное число граней на стыке.
    world::blocks();
    auto c = std::make_unique<world::Chunk>();
    c->coord = { 0, 0, 0 };
    for (i32 y = 0; y < 34; ++y)
        for (i32 z = 0; z < world::CHUNK_SIZE; ++z)
            for (i32 x = 0; x < world::CHUNK_SIZE; ++x)
                c->setUnlocked(x, y, z, world::STONE);

    std::vector<world::Quad> quads;
    world::ChunkNeighbors none;
    world::buildGreedyMesh(*c, none, quads);
    const usize without = quads.size();

    auto air = std::make_unique<world::Chunk>();
    air->coord = { 1, 0, 0 };
    world::ChunkNeighbors with;
    with.px = air.get();
    world::buildGreedyMesh(*c, with, quads);
    check(quads.size() > without,
          "после появления соседа граница добирает грани");
}

// ------------------------------------------------------------
// Начало пути: где игрок появляется впервые
// ------------------------------------------------------------
//
// Это была настоящая поломка, и видно её было только глазами.
//
// Зерно мира перемешивало таблицу перестановок шума, но НЕ смещало
// точку выборки. У симплекс-шума в узле решётки вклад этого узла
// равен нулю по построению, а решётка у всех миров стояла началом в
// нуле — значит sample3D(0,0,0) == 0 при любом зерне. Все шесть
// климатических полей читались в начале координат нулём, а «хребет»
// ставится по узкой полосе ВОКРУГ НУЛЯ шума и получал ровно единицу.
//
// Замер до правки: восемь зёрен из восьми давали в точке (0,0)
// uplift 1.000, высоту 78 и биом Mountains. Игрок появлялся на
// гребне максимального хребта в КАЖДОМ мире.
//
// Смещение решётки это чинит, но начало пути после него достаётся
// жребию: по тремстам зёрнам вышло 34 % океана, 8 % гор, 5 % Чёрного
// леса, 1.7 % вулкана. Поэтому климат у начала координат ещё и
// подтягивается к пригодному для жизни — см. HOME_WEIGHT в biome.h.
void testHomeIsLivable() {
    group("начало пути: игрок просыпается там, где живётся");

    // ---- 1. Шум больше не прибит к началу координат ----
    {
        bool allZero = true, allSame = true;
        f32 first = 0.f;
        for (u64 k = 0; k < 16; ++k) {
            const world::SimplexNoise n(k * 2654435761ull + 17ull);
            const f32 v = n.sample3D(0.f, 0.f, 0.f);
            if (std::fabs(v) > 1e-6f) allZero = false;
            if (k == 0) first = v;
            else if (std::fabs(v - first) > 1e-6f) allSame = false;
        }
        check(!allZero, "шум в начале координат не ноль");
        check(!allSame, "и у разных зёрен он разный");
    }

    // ---- 2. Подтяжка околицы сходит на нет, а не обрывается ----
    {
        check(world::homeWeight(0.f) == world::HOME_WEIGHT,
              "в самом начале подтяжка полная");
        check(world::homeWeight(world::HOME_FULL_RADIUS) == world::HOME_WEIGHT,
              "и держится до конца ближнего круга");
        check(world::homeWeight(world::HOME_FADE_RADIUS) == 0.f,
              "за дальним кругом её нет вовсе");
        check(world::homeWeight(world::HOME_FADE_RADIUS + 1000.f) == 0.f,
              "и дальше тоже");
        // Монотонно и без ступеньки: иначе околица видна кольцом.
        f32 prev = world::HOME_WEIGHT + 1.f;
        bool monotone = true, smooth = true;
        for (f32 d = 0.f; d <= world::HOME_FADE_RADIUS + 64.f; d += 4.f) {
            const f32 w = world::homeWeight(d);
            if (w > prev + 1e-6f) monotone = false;
            if (prev <= world::HOME_WEIGHT && prev - w > 0.02f) smooth = false;
            prev = w;
        }
        check(monotone, "подтяжка только убывает");
        check(smooth, "и убывает плавно, без ступеньки");
    }

    // ---- 3. Место появления пригодно для жизни. Во ВСЕХ мирах ----
    //
    // Проверяется не «часто», а «всегда»: безопасность начала — это
    // свойство генерации, и держаться оно обязано на построении, а
    // не на вероятности.
    constexpr i32 WORLDS = 48;
    i32 homeKinds[(u32)world::HomeKind::Count] = {};
    i32 villages = 0, notFound = 0, badBiome = 0, tooHigh = 0, lairs = 0;
    i32 minSurf = 1000, maxSurf = -1000;

    for (i32 k = 0; k < WORLDS; ++k) {
        const u64 seed = (u64)(k + 1) * 6364136223846793005ull + 1442695040888963407ull;
        world::TerrainGenerator gen(seed);

        const world::SpawnSearch r = world::findSpawn(gen, seed, 0, 0);
        if (!r.found) { ++notFound; continue; }

        const auto col = gen.column(r.point.x, r.point.z);
        const world::BiomeId b = col.climate.biome;
        if (b != world::Plains && b != world::Forest &&
            b != world::Savanna && b != world::Taiga) {
            ++badBiome;
            std::printf("       зерно %llu: появление в биоме %d\n",
                        (unsigned long long)seed, (int)b);
        }
        if (col.surface > 70) ++tooHigh;
        minSurf = std::min(minSurf, col.surface);
        maxSurf = std::max(maxSurf, col.surface);

        // Логово рядом с точкой появления — это стая волков в поле.
        if (world::lairCovering(r.point.x, r.point.z, seed, &gen).exists) ++lairs;

        // Какая околица досталась миру и стоит ли рядом деревня.
        world::BiomeField bf(seed);
        homeKinds[(u32)bf.home()]++;
        if (world::villageAt(0, 0, seed, &gen).exists) ++villages;
    }

    char m[220];
    std::snprintf(m, sizeof(m),
                  "миров %d: не нашлось места %d, опасный биом %d, "
                  "выше 70 блоков %d, логово рядом %d; высота %d..%d",
                  WORLDS, notFound, badBiome, tooHigh, lairs, minSurf, maxSurf);
    check(true, m);

    check(notFound == 0, "место находится в каждом мире");
    check(badBiome == 0, "и всегда в пригодном для жизни биоме");
    check(tooHigh == 0, "и никогда на вершине");
    check(lairs == 0, "и никогда в логове");
    check(minSurf > world::TerrainGenerator::SEA_LEVEL + 1,
          "и всегда над водой");

    // ---- 4. Но не одинаково: миры отличаются друг от друга ----
    //
    // Безопасно — не значит «одно и то же поле в каждом мире».
    // Околиц четыре, и встречаться обязаны все.
    std::snprintf(m, sizeof(m), "околицы: поле %d, лес %d, редколесье %d, сосняк %d",
                  homeKinds[0], homeKinds[1], homeKinds[2], homeKinds[3]);
    check(true, m);
    bool allKinds = true;
    for (i32 n : homeKinds) if (n == 0) allKinds = false;
    check(allKinds, "все четыре околицы попадаются");

    // Стартовая деревня — часть среза у начала пути (world/slice.h): с
    // шага 3.11 игра начинается у деревни всегда, а не в половине миров.
    std::snprintf(m, sizeof(m), "деревня у начала пути в %d мирах из %d",
                  villages, WORLDS);
    check(villages == WORLDS, m);

    // ---- 5. В ближних ячейках сетки нет ничего опасного ----
    //
    // Подземелье, руина, алтарь и дерево-подземелье — места, куда
    // ходят, а не места, где просыпаются.
    i32 dungeons = 0, sinks = 0, nearLairs = 0;
    for (i32 k = 0; k < WORLDS; ++k) {
        const u64 seed = (u64)(k + 1) * 1099511628211ull + 14695981039346656037ull;
        world::TerrainGenerator gen(seed);
        for (i32 sx = -1; sx <= 0; ++sx)
            for (i32 sz = -1; sz <= 0; ++sz) {
                if (world::dungeonAt(sx, sz, seed, gen).exists) ++dungeons;
                if (world::sinkholeAt(sx, sz, seed, &gen).exists) ++sinks;
                if (world::lairAt(sx, sz, seed, &gen).exists) ++nearLairs;
            }
    }
    std::snprintf(m, sizeof(m),
                  "в ближних ячейках %d миров: подземелий %d, провалов %d, логовищ %d",
                  WORLDS, dungeons, sinks, nearLairs);
    check(true, m);
    check(dungeons == 0, "подземелий у начала пути нет");
    check(sinks == 0, "провалов тоже");
    check(nearLairs == 0, "и логовищ");
}

// ------------------------------------------------------------
// Срез у начала пути (этап 3, шаг 3.11; world/slice.h)
// ------------------------------------------------------------
//
// Вокруг стартовой деревни в КАЖДОМ мире: соседняя деревня с дорогой,
// сторожевая башня, руина с кладом, логово, подземелье с боссом и
// входом. Проверяется по раскладке — и по вокселям: на башню можно
// подняться, в подземелье — спуститься до зала босса. Цепочка заданий
// ведёт по срезу по порядку.
namespace slicecheck {

/// Воксели мира без менеджера чанков: чанк строится, когда спросили.
struct Voxels {
    const world::TerrainGenerator& gen;
    u64 seed;
    std::map<std::pair<i32, i32>, std::unique_ptr<world::Chunk>> chunks;
    std::vector<world::TerrainGenerator::Column> cols;

    u16 at(i32 x, i32 y, i32 z) {
        if (y < 0 || y >= world::CHUNK_SIZE_Y) return world::AIR;
        const i32 cx = (i32)std::floor((f32)x / (f32)world::CHUNK_SIZE);
        const i32 cz = (i32)std::floor((f32)z / (f32)world::CHUNK_SIZE);
        auto& c = chunks[{ cx, cz }];
        if (!c) {
            c = std::make_unique<world::Chunk>();
            c->coord = { cx, 0, cz };
            world::computeChunkColumns(gen, cx, cz, cols);
            world::generateChunkVoxels(*c, gen, cols.data(), seed);
        }
        return c->at(x - cx * world::CHUNK_SIZE, y, z - cz * world::CHUNK_SIZE);
    }
    bool solid(i32 x, i32 y, i32 z) { return world::blocks().get(at(x, y, z)).isSolid; }
    bool open(i32 x, i32 y, i32 z) {
        const u16 b = at(x, y, z);
        return !world::blocks().get(b).isSolid && b != world::LAVA;
    }
    bool stand(i32 x, i32 y, i32 z) { return solid(x, y - 1, z) && open(x, y, z) && open(x, y + 1, z); }
};

/// Дойти пешком: шаг вверх на блок (над головой — третий блок), спуск
/// не глубже трёх. Перебор — в квадрате box вокруг c.
template <class Goal>
bool walk(Voxels& v, glm::ivec3 from, const Goal& goal, i32 box, glm::ivec3 c) {
    std::set<std::tuple<i32, i32, i32>> seen{ { from.x, from.y, from.z } };
    std::deque<glm::ivec3> q{ from };
    static const i32 D[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
    while (!q.empty() && seen.size() < 200000) {
        const glm::ivec3 p = q.front();
        q.pop_front();
        if (goal(p)) return true;
        for (const auto& d : D) {
            const i32 nx = p.x + d[0], nz = p.z + d[1];
            if (std::abs(nx - c.x) > box || std::abs(nz - c.z) > box) continue;
            for (i32 ny = p.y + 1; ny >= p.y - 3; --ny) {
                if (ny > p.y && !v.open(p.x, p.y + 2, p.z)) continue;
                if (!v.stand(nx, ny, nz)) {
                    if (ny <= p.y && !v.open(nx, ny, nz)) break;
                    continue;
                }
                if (seen.insert({ nx, ny, nz }).second) q.push_back({ nx, ny, nz });
                break;
            }
        }
    }
    return false;
}

u16 lairMob(world::LairKind k) {
    switch (k) {
        case world::LairKind::Wolves:    return mobs::MOB_WOLF;
        case world::LairKind::Skeletons: return mobs::MOB_SKELETON;
        case world::LairKind::Goblins:   return mobs::MOB_GOBLIN;
        case world::LairKind::Slimes:    return mobs::MOB_SLIME;
        default:                         return mobs::MOB_NONE;
    }
}

i64 dist2(const glm::ivec3& a, const glm::ivec3& b) {
    const i64 dx = a.x - b.x, dz = a.z - b.z;
    return dx * dx + dz * dz;
}

} // namespace slicecheck

void testSliceAroundStartVillage() {
    group("срез у начала пути: деревня, дорога, башня, руина, логово, подземелье");
    using namespace slicecheck;
    using world::SliceRole;
    world::blocks();
    mobs::mobRegistry();

    // ---- 1. Раскладка: всё на месте во всех мирах ----
    //
    // Зёрна — своим рядом, не тем, по которому раскладку подбирали.
    // Срез не складывается только там, где ему не на чем стоять:
    // стартовая деревня на островке, и суши в области среза меньше
    // пятой части (у сложившихся — от 0,21, у несложившихся — до 0,19
    // по 364 мирам). Такой мир срезу прощается, любой другой — нет.
    constexpr i32 WORLDS = 64;
    i32 complete = 0, islands = 0, roads = 0, sites = 0, apart = 0, close = 0, kinds3 = 0;
    i32 cellsOk = 0, homeEmpty = 0;
    i32 dirs[(u32)world::SliceDir::Count] = {};
    std::set<u16> lairKinds;
    for (i32 k = 0; k < WORLDS; ++k) {
        const u64 seed = (u64)(k + 3) * 0xD1342543DE82EF95ull + 0x2545F4914F6CDD1Dull;
        world::TerrainGenerator gen(seed);
        const world::SlicePlan& p = world::slicePlan(seed);
        ++dirs[(u32)p.dir];
        i32 land = 0, probes = 0;
        for (i32 z = -512; z < 768; z += 32)
            for (i32 x = -512; x < 768; x += 32, ++probes)
                land += gen.reliefHeight(x + 16, z + 16) >= world::TerrainGenerator::SEA_LEVEL + 2;
        if (p.complete()) ++complete;
        else if (land * 5 < probes) ++islands;

        // Роли — каждая в своей ячейке: стартовая деревня в (0, 0),
        // соседняя — шагом дороги дальше, у прочих ячейка своя, не
        // общая с другой ролью. В околице — только деревни и башня.
        const glm::ivec2 a = world::sliceDirStep(p.dir);
        bool inCells = p.at(SliceRole::StartVillage).cell == glm::ivec2{ 0, 0 } &&
                       p.at(SliceRole::NextVillage).cell == a;
        for (u32 r = 0; r < (u32)SliceRole::Count; ++r) {
            const glm::ivec2 c = p.sites[r].cell;
            inCells &= world::inSliceArea(c.x, c.y) &&
                       world::sliceRoleAt(c.x, c.y, seed) == (SliceRole)r;
            const bool home = (c.x == 0 || c.x == -1) && (c.y == 0 || c.y == -1);
            if (home)
                inCells &= (SliceRole)r == SliceRole::StartVillage ||
                           (SliceRole)r == SliceRole::NextVillage ||
                           (SliceRole)r == SliceRole::Watchtower;
        }
        if (inCells) ++cellsOk;
        bool empty = true;
        for (const glm::ivec2 h : { glm::ivec2{ -1, -1 }, glm::ivec2{ -1, 0 }, glm::ivec2{ 0, -1 } }) {
            empty &= !world::dungeonAt(h.x, h.y, seed, gen).exists &&
                     !world::lairAt(h.x, h.y, seed, &gen).exists &&
                     !world::treasureAt(h.x, h.y, seed, &gen).exists;
            if (world::villageAt(h.x, h.y, seed, &gen).exists) empty &= h == a;
        }
        if (empty) ++homeEmpty;

        // Места — те, что отдают запросы мира: деревни, башня, клад,
        // логово, подземелье со входом на суше.
        const auto& sv = p.at(SliceRole::StartVillage);
        const auto& nv = p.at(SliceRole::NextVillage);
        const auto& tw = p.at(SliceRole::Watchtower);
        const auto& ru = p.at(SliceRole::Ruin);
        const auto& lr = p.at(SliceRole::Lair);
        const auto& dg = p.at(SliceRole::Dungeon);
        const auto v0 = world::villageAt(0, 0, seed, &gen);
        const auto v1 = world::villageAt(nv.cell.x, nv.cell.y, seed, &gen);
        const auto t  = world::watchtowerAt(tw.cell.x, tw.cell.y, seed, &gen);
        const auto tr = world::treasureAt(ru.cell.x, ru.cell.y, seed, &gen);
        const auto l  = world::lairAt(lr.cell.x, lr.cell.y, seed, &gen);
        const auto d  = world::dungeonAt(dg.cell.x, dg.cell.y, seed, gen);
        const glm::ivec2 door = d.exists ? world::dungeonEntrance(d.center, d.seed) : glm::ivec2{ 0 };
        if (v0.exists && v1.exists && t.exists && tr.exists && l.exists && d.exists &&
            world::dungeonEntranceFits(gen, door.x, door.y))
            ++sites;

        // Дорога между деревнями — у каждого целого среза (на островке
        // её может не быть): у стартовой деревни есть дорога к соседней
        // (RoadLink с путём). Путь — не прямая между колодцами: реку
        // шире моста дорога обходит, и где пройдёт река, решает
        // гидрология всего региона. Камень и мосты на пути — по вокселям,
        // ниже (раздел 1б, 12 миров): buildingNear читает тот же путь и
        // сам себя не проверяет (проверяющий PR #218).
        if (v0.exists && v1.exists) {
            std::vector<world::RoadLink> links;
            world::roadsFrom(0, 0, seed, &gen, links);
            bool road = false;
            for (const world::RoadLink& r : links)
                road = road || ((r.a == nv.cell || r.b == nv.cell) && r.path.size() >= 2);
            if (road && p.complete()) ++roads;
        }

        // Места не налезают друг на друга: логово не накрывает ни
        // деревню, ни руину, башня — не на дороге и не в деревне.
        if (l.exists && sv.exists && nv.exists && ru.exists && tw.exists) {
            const i64 lrad = (i64)l.radius;
            bool ok = true;
            for (const auto* o : { &sv, &nv }) ok &= dist2(l.center, o->center) > (lrad + 48) * (lrad + 48);
            ok &= dist2(l.center, ru.center) > (lrad + 12) * (lrad + 12);
            ok &= dist2(tw.center, sv.center) > 60 * 60 && dist2(tw.center, nv.center) > 60 * 60;
            if (ok) ++apart;
        }
        // Компактно: всё в пределах восьмисот блоков от стартовой деревни.
        bool near = sv.exists;
        for (const auto& s2 : p.sites) near &= s2.exists && dist2(s2.center, sv.center) < 800LL * 800;
        if (near) ++close;

        // Враги: в срезе — не меньше трёх враждебных видов: звери
        // логова, босс подземелья и ночные твари земли среза.
        std::set<u16> hostile;
        if (l.exists) { hostile.insert(lairMob(l.kind)); lairKinds.insert(lairMob(l.kind)); }
        if (d.exists) hostile.insert(mobs::bossForDungeon(d.seed, d.slice));
        for (const auto* s2 : { &sv, &nv, &tw, &ru })
            for (u32 r = 0; r < 64; ++r) {
                const u16 id = mobs::mobIdForBiome(gen.biomeAt(s2->center.x, s2->center.z), true,
                                                   r * 1031u);
                if (id != mobs::MOB_NONE && mobs::mobRegistry().get(id).hostile) hostile.insert(id);
            }
        if (hostile.size() >= 3 && p.complete()) ++kinds3;
    }
    char m[240];
    std::snprintf(m, sizeof(m), "миров %d: срез целиком %d, на островке %d; на восток %d, на юг %d, "
                  "на запад %d, на север %d", WORLDS, complete, islands, dirs[0], dirs[1], dirs[2],
                  dirs[3]);
    check(complete + islands == WORLDS && islands <= WORLDS / 16, m);
    std::snprintf(m, sizeof(m), "роли — в своих ячейках %d, околица без подземелий, логов и кладов %d",
                  cellsOk, homeEmpty);
    check(cellsOk == WORLDS && homeEmpty == WORLDS, m);
    check(dirs[0] > 0 && dirs[1] > 0 && dirs[2] > 0 && dirs[3] > 0,
          "дорога ведёт во все четыре стороны");
    std::snprintf(m, sizeof(m), "места стоят в мире: %d, дорога между деревнями: %d, "
                  "не налезают друг на друга: %d, в пределах 800 блоков: %d (из %d целых)",
                  sites, roads, apart, close, complete);
    // Дорога — у каждого целого среза: на островке её нет по
    // определению (их — не больше шестнадцатой доли, выше).
    check(sites == complete && roads == complete && apart >= complete && close == complete, m);
    std::snprintf(m, sizeof(m), "не меньше трёх враждебных видов в срезе: %d из %d; родов логова %zu",
                  kinds3, complete, lairKinds.size());
    check(kinds3 == complete && lairKinds.size() >= 3, m);

    // ---- 1б. Дорога проходима: по вокселям между колодцами ----
    //
    // Дорога идёт от колодца прямо, а дома стоят кольцом: дом, двор,
    // фонарь или станок на её линии перегораживали путь — камень под
    // ними не ложится, и «дорога» кончалась стеной. Под линией дороги
    // нет ничего построенного; мощёно всё, над водой — настил моста:
    // брода нет, широкую воду дорога обходит (RoadLink::path).
    {
        constexpr i32 ROADS = 12;
        i32 clear = 0, pavedAll = 0;
        for (i32 k = 0; k < ROADS; ++k) {
            const u64 seed = (u64)(k + 3) * 0xD1342543DE82EF95ull + 0x2545F4914F6CDD1Dull;
            world::TerrainGenerator gen(seed);
            const world::SlicePlan& p = world::slicePlan(seed);
            const glm::ivec2 nc = p.at(SliceRole::NextVillage).cell;
            const auto v0 = world::villageAt(0, 0, seed, &gen);
            const auto v1 = world::villageAt(nc.x, nc.y, seed, &gen);
            if (!v0.exists || !v1.exists) continue;
            Voxels v{ gen, seed, {}, {} };
            const glm::ivec3 a = v0.center, b = v1.center;
            std::vector<world::RoadLink> from;
            world::roadsFrom(0, 0, seed, &gen, from);
            std::vector<glm::ivec2> path;
            for (const world::RoadLink& r : from)
                if (r.a == nc || r.b == nc) path = r.path;
            if (path.size() < 2) continue;
            i32 built = 0, paved = 0, wet = 0, points = 0;
            for (usize sg = 1; sg < path.size(); ++sg)
            for (i32 i = 0, dx = path[sg].x - path[sg - 1].x, dz = path[sg].y - path[sg - 1].y,
                     steps = std::max(1, std::max(std::abs(dx), std::abs(dz)));
                 i <= steps; ++i) {
                const i32 x = path[sg - 1].x + dx * i / steps, z = path[sg - 1].y + dz * i / steps;
                // Сам колодец — начало дороги, а не преграда на ней.
                if (dist2({ x, 0, z }, a) < 16 || dist2({ x, 0, z }, b) < 16) continue;
                ++points;
                const i32 s = gen.reliefHeight(x, z);
                // Доска над водой — настил моста (3.3.4, шаг 7.3): это
                // дорога, а не постройка поперёк неё.
                auto deck = [&](i32 y) {
                    if (v.at(x, y, z) != world::PLANK) return false;
                    for (i32 yy = y - 1; yy >= y - 12; --yy)
                        if (v.at(x, yy, z) == world::WATER) return true;
                    return false;
                };
                bool here = false;
                for (i32 y = s - 8; y <= s + 12 && !here; ++y) {
                    switch (v.at(x, y, z)) {
                        case world::PLANK:
                            here = !deck(y);
                            break;
                        case world::WOOD: case world::LEAVES:
                        case world::THATCH: case world::GLASS: case world::LANTERN:
                        case world::BRICK: case world::TORCH: case world::TRUNK:
                        case world::WORKBENCH: case world::ANVIL: case world::ALCHEMY_TABLE:
                        case world::ENCHANT_ALTAR:
                            here = true;
                            break;
                        default:
                            break;
                    }
                }
                built += here ? 1 : 0;
                i32 g = s + 12;
                while (g > 0 && !v.solid(x, g, z) && v.at(x, g, z) != world::WATER) --g;
                paved += v.at(x, g, z) == world::STONE || deck(g) ? 1 : 0;
                wet   += v.at(x, g, z) == world::WATER ? 1 : 0;
            }
            if (built == 0) ++clear;
            if (points > 0 && paved == points && wet == 0) ++pavedAll;
        }
        std::snprintf(m, sizeof(m), "дорога от колодца до колодца: ничего поперёк в %d из %d, "
                      "мощена, над водой — мост, в %d", clear, ROADS, pavedAll);
        check(clear == ROADS && pavedAll == ROADS, m);
    }

    // ---- 2. Одно и то же зерно — один и тот же срез ----
    {
        const u64 seed = 0x5117CE;
        const world::SlicePlan a = world::slicePlan(seed);
        world::slicePlan(seed + 1);
        world::slicePlan(seed + 2);   // вытеснить из памяти
        const world::SlicePlan& b = world::slicePlan(seed);
        bool same = a.dir == b.dir;
        for (u32 r = 0; r < (u32)SliceRole::Count; ++r)
            same &= a.sites[r].exists == b.sites[r].exists && a.sites[r].center == b.sites[r].center;
        check(same, "срез — чистая функция зерна: посчитанный заново тот же");
    }

    // ---- 3. По вокселям: на башню поднимаются, в подземелье спускаются ----
    i32 towers = 0, dungeons = 0, lanterns = 0;
    constexpr i32 WALKED = 4;
    for (i32 k = 0; k < WALKED; ++k) {
        const u64 seed = (u64)(k + 11) * 0x9E3779B97F4A7C15ull + 7;
        world::TerrainGenerator gen(seed);
        const world::SlicePlan& p = world::slicePlan(seed);
        Voxels v{ gen, seed, {}, {} };

        const glm::ivec3 tc = p.at(SliceRole::Watchtower).center;
        const i32 top = tc.y + world::WATCHTOWER_HEIGHT - 1;
        // С крыльца у двери (стена +X) — на площадку.
        if (walk(v, { tc.x + 7, tc.y - 1, tc.z - 3 },
                 [&](glm::ivec3 q) {
                     return q.y == top + 1 && std::abs(q.x - tc.x) <= 3 && std::abs(q.z - tc.z) <= 3;
                 }, 10, tc))
            ++towers;
        if (v.at(tc.x, top + 2, tc.z) == world::LANTERN) ++lanterns;

        const auto d = world::dungeonAt(p.at(SliceRole::Dungeon).cell.x,
                                        p.at(SliceRole::Dungeon).cell.y, seed, gen);
        const glm::ivec2 door = world::dungeonEntrance(d.center, d.seed);
        const i32 g = gen.reliefHeight(door.x, door.y);
        const glm::ivec3 mid{ (door.x + d.center.x) / 2, 0, (door.y + d.center.z) / 2 };
        // С крыльца сторожки — в зал босса.
        if (walk(v, { door.x + 7, g - 1, door.y - 3 },
                 [&](glm::ivec3 q) {
                     return std::abs(q.x - d.center.x) <= 3 && std::abs(q.z - d.center.z) <= 3 &&
                            q.y <= d.center.y + 1;
                 }, 90, mid))
            ++dungeons;
    }
    std::snprintf(m, sizeof(m), "пешком по вокселям: на площадку башни %d из %d, с фонарём %d; "
                  "от сторожки до зала босса %d из %d", towers, WALKED, lanterns, dungeons, WALKED);
    check(towers == WALKED && lanterns == WALKED && dungeons == WALKED, m);

    // ---- 4. Цепочка ведёт по срезу по порядку ----
    i32 chains = 0;
    for (i32 k = 0; k < 3; ++k) {
        const u64 seed = (u64)(k + 21) * 0x2545F4914F6CDD1Dull + 5;
        world::ChunkManager world(seed, 1);
        const auto& gen = world.generator();
        const world::SlicePlan& p = world::slicePlan(seed);
        const glm::ivec3 home = p.at(SliceRole::StartVillage).center;
        ecs::Registry reg;
        const ecs::Entity player = reg.create();
        reg.add(player, ecs::Transform{});
        reg.add(player, quests::QuestLog{});

        bool ok = true;
        auto next = [&]() -> const quests::Quest* {
            const ecs::Entity e = quests::offerStoryChapter(reg, world, player, home);
            const quests::Quest* q = e.valid() ? reg.get<quests::Quest>(e) : nullptr;
            if (q) quests::completeStoryChapter(reg, player, q->id);
            return q;
        };
        const quests::Quest* q1 = next();
        ok &= q1 && q1->tmpl.targetLocation == p.at(SliceRole::NextVillage).center;
        const quests::Quest* q2 = next();
        const glm::ivec3 tc = p.at(SliceRole::Watchtower).center;
        ok &= q2 && q2->tmpl.targetLocation ==
                        glm::ivec3(tc.x, tc.y + world::WATCHTOWER_HEIGHT, tc.z);
        const quests::Quest* q3 = next();
        const auto tr = world::treasureAt(p.at(SliceRole::Ruin).cell.x,
                                          p.at(SliceRole::Ruin).cell.y, seed, &gen);
        ok &= q3 && q3->tmpl.type == quests::QuestType::Treasure && q3->tmpl.targetLocation == tr.center;
        const quests::Quest* q4 = next();
        const auto l = world::lairAt(p.at(SliceRole::Lair).cell.x, p.at(SliceRole::Lair).cell.y,
                                     seed, &gen);
        ok &= q4 && q4->tmpl.targetLocation == l.center && q4->tmpl.targetMobId == lairMob(l.kind);
        const quests::Quest* q5 = next();
        const auto d = world::dungeonAt(p.at(SliceRole::Dungeon).cell.x,
                                        p.at(SliceRole::Dungeon).cell.y, seed, gen);
        // Глава 5 ведёт к Полому Владыке в любом мире (ROADMAP 3.2.10,
        // шаг 9): подземелье среза помечено, и босс по пометке тот же.
        ok &= q5 && d.slice && q5->tmpl.targetLocation == d.center &&
              q5->tmpl.targetMobId == mobs::bossForDungeon(d.seed, d.slice) &&
              q5->tmpl.targetMobId == mobs::MOB_BOSS_HOLLOW && q5->tmpl.requiredCount == 1 &&
              mobs::mobRegistry().get(q5->tmpl.targetMobId).isBoss;
        if (ok) ++chains;
    }
    std::snprintf(m, sizeof(m), "главы 1–5 от стартовой деревни: соседи, башня, клад под руиной, "
                  "логово, Полый Владыка в подземелье среза — по срезу в %d мирах из 3", chains);
    check(chains == 3, m);

    // Вне среза хозяин — по зерну, как был: пометки среза там нет, и
    // встречаются оба (шаг 9 не делает Владыкой каждого).
    {
        std::set<u16> outside;
        i32 marked = 0, found = 0;
        const world::TerrainGenerator d00dGen(0xD00Du);
        for (i32 sz = -12; sz <= 12; ++sz)
            for (i32 sx = -12; sx <= 12; ++sx) {
                if (world::inSliceArea(sx, sz)) continue;
                const auto d = world::dungeonAt(sx, sz, 0xD00Du, d00dGen);
                if (!d.exists) continue;
                ++found;
                marked += d.slice;
                outside.insert(mobs::bossForDungeon(d.seed, d.slice));
            }
        std::snprintf(m, sizeof(m), "вне среза: подземелий %d, помечено срезом %d, видов хозяев %zu",
                      found, marked, outside.size());
        check(found > 0 && marked == 0 && outside.size() == 2, m);
    }

    // ---- 5. Побеждённого босса глава не заказывает ----
    {
        const u64 seed = 0xB055;
        world::ChunkManager world(seed, 1);
        const world::SlicePlan& p = world::slicePlan(seed);
        const glm::ivec2 dc = p.at(SliceRole::Dungeon).cell;
        mobs::Spawner sp;
        sp.setDefeatedBosses({ mobs::Spawner::siteKey(dc.x, dc.y) });
        ecs::Registry reg;
        reg.setService<mobs::Spawner>(&sp);
        const ecs::Entity player = reg.create();
        reg.add(player, ecs::Transform{});
        reg.add(player, quests::QuestLog{});
        // Пятая по счёту с нуля — подземелье: нулевая — нужда (С3).
        reg.add(player, quests::StoryProgress{ 5, 0 });
        check(quests::storyChapter(5).goal == quests::StoryGoal::Dungeon, "глава номер 5 — подземелье");
        const ecs::Entity e = quests::offerStoryChapter(reg, world, player,
                                                        p.at(SliceRole::StartVillage).center);
        const quests::Quest* q = e.valid() ? reg.get<quests::Quest>(e) : nullptr;
        check(!q || q->tmpl.targetLocation != world::dungeonAt(dc.x, dc.y, seed, world.generator()).center,
              "босс среза побеждён — глава ведёт к другому подземелью или ждёт");
        reg.setService<mobs::Spawner>(nullptr);
    }
}

// ------------------------------------------------------------
// Потоковая загрузка: бюджет на кадр и порядок от ближнего
//
// Чанк — это четверть мегабайта вокселей, и дорого в нём не
// выделение памяти (четыре микросекунды), а первое касание страниц:
// их обнуляет ядро. Замер: двести созданных и УДЕРЖАННЫХ чанков —
// шестнадцать с половиной миллисекунд; двести созданных и тут же
// отпущенных — одна, потому что аллокатор отдаёт тот же блок.
//
// update() заводил весь недостающий круг разом, и на старте и после
// любого рывка это был ровно такой провал: долгая сессия
// (tools/soak) показывала пик world.update в 19-21 мс на каждом
// перемещении, и ни на чём другом.
//
// Проверяется не время — оно на разных машинах разное, — а два
// свойства, из которых оно следует: за кадр заводится не больше
// бюджета, и заводится всегда ближнее.
// ------------------------------------------------------------
void testChunkStreamingIsBudgeted() {
    group("мир: потоковая загрузка по бюджету, от ближнего к дальнему");

    world::blocks();
    const i32 VD = 8;
    world::ChunkManager mgr(0xA1B2C3D4ULL, VD);

    // Один кадр на пустом мире.
    mgr.update({ 4.f, 70.f, 4.f });
    const usize afterOne = mgr.loadedChunks();

    check(afterOne > 0, "за первый кадр что-то заводится");
    check(afterOne <= 16,
          "за кадр заводится горстка чанков, а не весь круг");
    // Круг радиусом 8 — это больше двух сотен чанков. Если бы бюджета
    // не было, первый же кадр завёл бы их все.
    check(afterOne < 100, "весь круг за один кадр не заводится");

    check(mgr.findChunk(0, 0) != nullptr,
          "чанк под игроком заведён в первом же кадре");

    // Главное свойство: всё заведённое ближе всего незаведённого.
    // Именно оно означает «мир нарастает вокруг игрока», и именно оно
    // ломается, если обход вернуть к растровому.
    {
        i32 worstCreated = -1, bestMissing = 1 << 30;
        for (i32 dz = -VD; dz <= VD; ++dz)
            for (i32 dx = -VD; dx <= VD; ++dx) {
                const i32 d2 = dx * dx + dz * dz;
                if (d2 > VD * VD) continue;
                const bool have = mgr.findChunk(dx, dz) != nullptr;
                if (have) { if (d2 > worstCreated) worstCreated = d2; }
                else      { if (d2 < bestMissing)  bestMissing  = d2; }
            }
        check(worstCreated >= 0, "хоть один чанк заведён");
        check(worstCreated <= bestMissing,
              "самый дальний заведённый не дальше самого ближнего незаведённого");
    }

    // За много кадров круг наполняется целиком — бюджет откладывает
    // работу, а не отменяет её.
    for (int i = 0; i < 400; ++i) mgr.update({ 4.f, 70.f, 4.f });
    {
        usize inCircle = 0, have = 0;
        for (i32 dz = -VD; dz <= VD; ++dz)
            for (i32 dx = -VD; dx <= VD; ++dx) {
                if (dx * dx + dz * dz > VD * VD) continue;
                ++inCircle;
                if (mgr.findChunk(dx, dz)) ++have;
            }
        check(have == inCircle, "за несколько кадров круг наполняется весь");
        check(inCircle > 150, "круг и правда большой (иначе проверка ни о чём)");
    }

    // Установившийся режим: заводить нечего, и update() ничего не
    // создаёт. Иначе бюджет превратился бы в вечную подкачку.
    const usize settled = mgr.loadedChunks();
    mgr.update({ 4.f, 70.f, 4.f });
    check(mgr.loadedChunks() == settled,
          "на месте update() ничего не заводит заново");
}

// ------------------------------------------------------------
// Высота поверхности берётся из чанка, а не считается заново
//
// TerrainGenerator::reliefHeight — это полный расчёт колонки: все
// шумовые поля биома плюс три октавы рельефа. Замер: полмикросекунды
// на колонку. Миникарта звала его шестнадцать тысяч раз за проход
// (7.8 мс из 7.85 мс всего прохода), трава — шестьсот раз за
// пересборку. Оба раза — для местности, уже лежащей в памяти.
//
// Теперь генерация складывает высоты в Chunk::surfaceY, а
// VoxelReader::surfaceAt отдаёт их. Ценность этого держится целиком
// на одном: отданное число обязано СОВПАДАТЬ с тем, что вернул бы
// генератор. Иначе трава разъедется с рельефом.
// ------------------------------------------------------------
void testSurfaceHeightCacheMatchesGenerator() {
    group("мир: высота поверхности из чанка равна высоте от генератора");

    world::blocks();
    jobs::gJobs.start(2);
    {
        world::ChunkManager mgr(0x5A17ULL, 2);

        bool ready = loadUntilReady(mgr, { 8.f, 70.f, 8.f }, 8, 8) && mgr.isReadyAt(40, 40);
        check(ready, "чанки сгенерированы");

        if (ready) {
            world::VoxelReader rd(mgr);
            // Весь чанк (0,0) и кусок соседнего: переход через границу
            // чанка — там, где индексация проще всего перепутать.
            usize checked = 0, mismatch = 0;
            i32 firstBadX = 0, firstBadZ = 0, gotBad = 0, wantBad = 0;
            for (i32 wz = 0; wz < world::CHUNK_SIZE + 8; ++wz)
                for (i32 wx = 0; wx < world::CHUNK_SIZE + 8; ++wx) {
                    const i32 got  = rd.surfaceAt(wx, wz);
                    const i32 want = mgr.generator().reliefHeight(wx, wz);
                    ++checked;
                    if (got != want) {
                        if (!mismatch) {
                            firstBadX = wx; firstBadZ = wz;
                            gotBad = got; wantBad = want;
                        }
                        ++mismatch;
                    }
                }
            if (mismatch)
                std::printf("    (первое расхождение: %d,%d — из чанка %d, "
                            "от генератора %d; всего %zu из %zu)\n",
                            firstBadX, firstBadZ, gotBad, wantBad,
                            mismatch, checked);
            check(checked > 1500, "проверено достаточно колонок");
            check(mismatch == 0, "высота из чанка совпадает с высотой генератора");

            // Отрицательные координаты: маска и сдвиг там ведут себя
            // иначе, чем деление, и это классическое место ошибки.
            usize negMismatch = 0;
            for (i32 wz = -40; wz < -8; ++wz)
                for (i32 wx = -40; wx < -8; ++wx)
                    if (rd.surfaceAt(wx, wz) != mgr.generator().reliefHeight(wx, wz))
                        ++negMismatch;
            check(negMismatch == 0,
                  "и на отрицательных координатах тоже");

            // Незагруженный чанк: запасной путь обязан дать то же
            // самое, просто медленнее.
            const i32 farX = 100000, farZ = -70000;
            check(mgr.findChunk(farX >> 5, farZ >> 5) == nullptr,
                  "дальний чанк и правда не загружен");
            check(rd.surfaceAt(farX, farZ) ==
                      mgr.generator().reliefHeight(farX, farZ),
                  "для незагруженного чанка считает генератор");
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Задача, пережившая свой мир
//
// ChunkManager раздаёт фоновым задачам сырой указатель на себя, а
// деструктор дожидается этих задач. Дождаться он умеет только пока
// планировщик крутится — и ровно два пути ведут мимо:
//
//   * планировщик остановили раньше мира: очередь никто не разберёт,
//     счётчик не сдвинется, деструктор пишет в журнал и идёт дальше;
//   * задачи не уложились в пять секунд: то же самое.
//
// На обоих в очереди оставались задачи с указателем на освобождённую
// память, и первый же запуск планировщика их выполнял. В приложении
// это не стреляло только потому, что порядок вызовов выверен вручную
// (releaseWorld строго до jobs::gJobs.stop()) — то есть держалось на
// комментарии, а не на устройстве кода. В проверках воспроизводилось
// падением в десяти прогонах из десяти.
//
// Утверждение здесь — «процесс дожил до конца». Это честно: у
// обращения к освобождённой памяти нет другого наблюдаемого следа.
// Чтобы оно не было пустым, память между смертью мира и запуском
// планировщика намеренно занимается и портится: тогда обращение по
// старому указателю почти наверняка попадёт в чужое и упадёт.
// ------------------------------------------------------------
void testJobsOutlivingTheirWorldAreSafe() {
    group("мир: задачи, пережившие свой мир, ничего не трогают");

    world::blocks();
    // Планировщик остановлен: это и есть тот самый порядок.
    check(!jobs::gJobs.running(), "планировщик остановлен");

    std::vector<std::shared_ptr<world::Chunk>> kept;
    usize queued = 0;

    for (int round = 0; round < 3; ++round) {
        {
            world::ChunkManager mgr(0xFEEDULL + (u64)round, 4);
            // Много кадров — много заведённых чанков и, значит, много
            // задач генерации, которым никогда не суждено выполниться
            // при жизни этого мира.
            for (int i = 0; i < 60; ++i) mgr.update({ 0.f, 70.f, 0.f });
            queued += mgr.pendingJobs();
            // Держим чанк живым за пределами мира: если задача мёртвого
            // мира всё-таки отработает, она его сгенерирует.
            if (auto c = mgr.findChunk(0, 0)) kept.push_back(c);
        }   // мир разрушен, задачи остались в очереди

        // Занимаем и портим освободившуюся память, чтобы обращение по
        // старому указателю попало в чужое, а не в случайно уцелевшее.
        {
            std::vector<std::vector<u8>> rubble;
            for (int i = 0; i < 64; ++i) rubble.emplace_back(64 * 1024, (u8)0xA5);
            volatile u8 sink = 0;
            for (const auto& r : rubble) sink = (u8)(sink ^ r[0]);
            (void)sink;
        }
    }

    check(queued > 0, "задачи и правда остались неразобранными");
    check(!kept.empty(), "чанки мёртвых миров удержаны");

    // А теперь запускаем планировщик: очередь разбирается.
    jobs::gJobs.start(3);
    for (int i = 0; i < 100 && jobs::gJobs.running(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    jobs::gJobs.stop();

    check(true, "очередь разобрана, процесс жив");

    usize generated = 0;
    for (const auto& c : kept)
        if (c->generated.load(std::memory_order_acquire)) ++generated;
    check(generated == 0,
          "задача мёртвого мира не сгенерировала его чанк");
}

// ------------------------------------------------------------
// Очередь готовых мешей не теряет чанков
//
// Пока уровней детализации было четыре, рендер сам заказывал меш,
// которого у него нет: каждый кадр отбор смотрел, какой уровень нужен
// чанку, какой лежит в видеопамяти, и разницу заказывал заново. Это
// заодно было и страховкой. Если меш забрали из очереди, но выгрузить
// не смогли — не открылся пакет передачи, кончился staging-пул на
// пике загрузки мира, не создался буфер, — потеря исправлялась сама
// на следующем кадре, и никто про неё не знал.
//
// Уровней больше нет, и заказывать «недостающий уровень» рендеру
// нечего: о чанке он узнаёт ТОЛЬКО из очереди готовых мешей, и ровно
// один раз. Значит, забрать меш и не выгрузить — теперь навсегда: на
// его месте останется дыра в ландшафте до следующей правки блока по
// соседству, то есть, скорее всего, до конца сессии.
//
// Проверяется путь возврата: неудавшуюся выгрузку можно отдать
// обратно в очередь, и она приедет снова.
// ------------------------------------------------------------
void testMeshQueueLosesNothing() {
    group("мир: очередь мешей не теряет чанков");

    world::blocks();
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    world::ChunkManager mgr(0x9E3779B9ULL, 2);

    // Забираем всё, что успевает построиться. Меширование идёт в
    // фоне, поэтому пустая очередь означает не «всё приехало», а
    // «ещё считают»: между пустыми выборками ждём.
    //
    // Пока не приехало ничего, ждём дольше: первый чанк у точки
    // появления сперва ждёт плитку гидросети — водосборы на две
    // тысячи блоков вокруг, — и первые десятки миллисекунд очередь
    // законно пуста. Медленная сборка (SLOW_BUILD) ждёт дольше.
    std::vector<world::MeshReady> first;
    int idle = 0;
    for (int spin = 0; spin < 4000 * SLOW_BUILD && idle < (first.empty() ? 3000 : 50) * SLOW_BUILD; ++spin) {
        mgr.update({ 0.f, 70.f, 0.f });
        auto batch = mgr.pollMeshesReady();
        if (batch.empty()) {
            ++idle;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        idle = 0;
        for (auto& m : batch) first.push_back(std::move(m));
    }
    check(!first.empty(), "меши доезжают до очереди");
    check(mgr.pollMeshesReady().empty(), "очередь исчерпана");
    if (first.empty()) return;

    // Один и тот же чанк мог приехать несколько раз: соседи
    // достраиваются и заказывают перестройку. Считаем чанки, а не
    // записи.
    std::vector<std::shared_ptr<world::Chunk>> uniq;
    for (auto& m : first) {
        bool seen = false;
        for (auto& u : uniq) if (u == m.chunk) { seen = true; break; }
        if (!seen) uniq.push_back(m.chunk);
    }

    usize withQuads = 0;
    for (auto& c : uniq) {
        std::lock_guard lk(c->meshMutex);
        if (c->mesh.built) ++withQuads;
    }
    check(withQuads > 0, "у забранных мешей есть квады");

    // Главное: меш, который не удалось выгрузить, возвращается в
    // очередь. Иначе на его месте останется дыра до конца сессии.
    for (auto& c : uniq) mgr.requeueMesh(c);
    auto again = mgr.pollMeshesReady();
    check(again.size() == withQuads,
          "возвращённые меши приезжают снова, все до одного");
    if (again.empty()) return;

    // Дважды вернуть один и тот же меш — это одна запись в очереди, а
    // не две: иначе рендер выгрузит его вторично и потратит на это
    // целый слот кадрового бюджета.
    for (auto& m : again) mgr.requeueMesh(m.chunk);
    for (auto& m : again) mgr.requeueMesh(m.chunk);
    auto third = mgr.pollMeshesReady();
    check(third.size() == again.size(), "повторный возврат не двоит очередь");
    if (third.empty()) return;

    // Чанк без квадов возвращать нечего: если бы возврат этого не
    // проверял, рендер получал бы его каждый кадр, не мог бы выгрузить
    // (выгружать нечего) и возвращал бы обратно — бесконечный круг на
    // ровном месте.
    auto probe = third.front().chunk;
    {
        std::lock_guard lk(probe->meshMutex);
        probe->mesh.built = false;
    }
    mgr.requeueMesh(probe);
    auto afterEmpty = mgr.pollMeshesReady();
    usize probeSeen = 0;
    for (auto& m : afterEmpty) if (m.chunk == probe) ++probeSeen;
    check(probeSeen == 0, "чанк без квадов в очередь не возвращается");

    // Выгруженный чанк — тем более: его буферы рендер уже отпустил, а
    // сам чанк вот-вот исчезнет.
    auto gone = third.back().chunk;
    {
        std::lock_guard lk(gone->meshMutex);
        gone->mesh.built = true;
    }
    mgr.removeChunks({ world::ChunkCoord{ gone->coord.x, gone->coord.z } });
    mgr.requeueMesh(gone);
    auto afterRemoved = mgr.pollMeshesReady();
    usize goneSeen = 0;
    for (auto& m : afterRemoved) if (m.chunk == gone) ++goneSeen;
    check(goneSeen == 0, "выгруженный чанк в очередь не возвращается");

    // И пустой указатель не роняет процесс: очередь чистят и из
    // обработчика нехватки памяти, где чанк мог уже уйти.
    mgr.requeueMesh(nullptr);
    check(true, "пустой чанк возврат переживает");
}

// ------------------------------------------------------------
// Нехватка памяти: миру есть что отдать
//
// Чанк — четверть мегабайта вокселей; в круге дальности их полторы
// сотни, то есть под сорок мегабайт, и это ещё без мешей в
// видеопамяти. APP_CMD_LOW_MEMORY при этом не делал НИЧЕГО, кроме
// записи в журнал: система просила память, мир не отдавал ничего, и
// выбор сводился к тому, что система убивала процесс целиком.
//
// Проверяется механизм, на который опирается обработчик: выгрузка
// умеет работать по заданному радиусу, а не только по обычному кругу.

// ------------------------------------------------------------
// Мир не выходит за потолок памяти
//
// Сколько мегабайт занимает загруженный мир, раньше не спрашивал
// никто: объём определялся ТОЛЬКО дальностью прорисовки. При
// дальности 12 круг держит около 450 чанков — 115 МБ одних вокселей;
// на планшете дальность больше, и предела не было вовсе. Система
// узнаёт об этом раньше игры и сообщает единственным доступным ей
// способом — APP_CMD_LOW_MEMORY, а следом снятием процесса.
//
// Теперь потолок есть, и мир держится под ним сам.
// ------------------------------------------------------------
void testWorldStaysWithinMemoryBudget() {
    group("мир: потолок памяти соблюдается");

    world::blocks();
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);

    // На чанк потолок закладывает сам чанк и воксели с запасом: они
    // лежат по слоям палитрой (VoxelLayers), в среднем ~14 КБ, а не
    // сырыми 256 КБ (ROADMAP «Глубокая оптимизация памяти»).
    const usize per = world::ChunkManager::CHUNK_BYTES;
    char m[220];
    std::snprintf(m, sizeof(m), "на чанк в потолок закладывается %zu КБ", per >> 10);
    check(per > 32u * 1024u && per < 128u * 1024u &&
          per == sizeof(world::Chunk) + world::ChunkManager::CHUNK_VOXEL_PLAN_BYTES, m);

    std::snprintf(m, sizeof(m), "потолок по умолчанию: %zu МБ",
                  world::ChunkManager::DEFAULT_MEMORY_BUDGET >> 20);
    check(world::ChunkManager::DEFAULT_MEMORY_BUDGET == 512ull * 1024 * 1024, m);

    {
        world::ChunkManager mgr(0xB0DEULL, 8);
        check(mgr.memoryBudget() == world::ChunkManager::DEFAULT_MEMORY_BUDGET,
              "менеджер берёт потолок по умолчанию");
        std::snprintf(m, sizeof(m), "в 512 МБ помещается чанков: %zu",
                      mgr.chunkCapacity());
        check(mgr.chunkCapacity() > 1500, m);
    }

    // Тесный потолок: круг заведомо больше того, что в него влезает.
    {
        const i32 VD = 6;
        world::ChunkManager mgr(0xB0DEULL, VD);
        const usize cap = 40;
        mgr.setMemoryBudget(cap * per);
        check(mgr.chunkCapacity() == cap, "потолок пересчитан в число чанков");

        const glm::vec3 pos{ 0.f, 70.f, 0.f };
        usize peak = 0;
        for (int i = 0; i < 400; ++i) {
            mgr.update(pos);
            auto over = mgr.collectOverBudget(pos);
            if (!over.empty()) mgr.removeChunks(over);
            peak = std::max(peak, mgr.loadedChunks());
        }

        std::snprintf(m, sizeof(m),
                      "круг без потолка держал бы больше: загружено %zu при вместимости %zu",
                      mgr.loadedChunks(), cap);
        check(mgr.loadedChunks() <= cap, m);
        std::snprintf(m, sizeof(m), "за весь прогон не превысили потолок (пик %zu)", peak);
        check(peak <= cap, m);
        std::snprintf(m, sizeof(m), "занято %zu КБ при потолке %zu КБ",
                      mgr.residentBytes() >> 10, mgr.memoryBudget() >> 10);
        check(mgr.residentBytes() <= mgr.memoryBudget(), m);
        // Занятое — по настоящим вокселям (Chunk::residentVoxelBytes), и
        // в среднем оно меньше заложенного: потолок считает с запасом.
        // Чанки — построенными: ждать, пока подгрузка идёт (правило
        // loadUntilReady), выгружая сверх потолка, как игра.
        {
            u64 done = jobs::gJobs.jobsDone();
            usize inFlight = mgr.pendingJobs();
            for (int still = 0, total = 0;
                 mgr.pendingJobs() > 0 && still < 2000 * SLOW_BUILD && total < 24000 * SLOW_BUILD; ++total) {
                mgr.update(pos);
                auto over = mgr.collectOverBudget(pos);
                if (!over.empty()) mgr.removeChunks(over);
                const u64 d = jobs::gJobs.jobsDone();
                const usize f = mgr.pendingJobs();
                if (d != done || f != inFlight) { done = d; inFlight = f; still = 0; }
                else ++still;
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        }
        if (mgr.loadedChunks() > 0) {
            const usize avg = mgr.residentBytes() / mgr.loadedChunks();
            std::snprintf(m, sizeof(m), "чанк мира в среднем %zu КБ при заложенных %zu КБ",
                          avg >> 10, per >> 10);
            check(avg > sizeof(world::Chunk) && avg <= per, m);
        }

        // Выгоняются ДАЛЬНИЕ, а не случайные: под игроком мир обязан
        // остаться, иначе он провалится сквозь него.
        auto under = mgr.findChunk(0, 0);
        check(under != nullptr, "чанк под игроком не выгружен");

        // И то, что осталось, ближе того, что выгнали.
        i32 worstKept = 0;
        {
            for (i32 dz = -VD - 2; dz <= VD + 2; ++dz)
                for (i32 dx = -VD - 2; dx <= VD + 2; ++dx)
                    if (mgr.findChunk(dx, dz))
                        worstKept = std::max(worstKept, dx * dx + dz * dz);
        }
        // Всё оставшееся лежит в круге радиуса, который вмещает `cap`
        // клеток: площадь круга радиуса r — pi*r^2.
        const i32 limit = (i32)((f32)cap / 3.14159f) + 3;
        std::snprintf(m, sizeof(m),
                      "оставлены ближние: дальний из оставшихся на %d (предел %d)",
                      worstKept, limit);
        check(worstKept <= limit, m);
    }

    // Потолок выше круга ничего не выгоняет: он потолок, а не квота.
    {
        world::ChunkManager mgr(0xB0DEULL, 4);
        for (int i = 0; i < 400; ++i) mgr.update({ 0.f, 70.f, 0.f });
        const usize before = mgr.loadedChunks();
        check(before > 20, "круг наполнен");
        check(mgr.collectOverBudget({ 0.f, 70.f, 0.f }).empty(),
              "при просторном потолке выгонять нечего");
        check(mgr.loadedChunks() == before, "и ничего не выгнано");
    }
}

// ------------------------------------------------------------
void testUnloadAcceptsTighterRadius() {
    group("мир: выгрузку можно попросить о радиусе потеснее");

    world::blocks();
    const i32 VD = 6;
    world::ChunkManager mgr(0xDEADBEEFULL, VD);
    for (int i = 0; i < 400; ++i) mgr.update({ 0.f, 70.f, 0.f });

    const usize full = mgr.loadedChunks();
    check(full > 80, "круг наполнен");

    // Обычный круг с гистерезисом ничего не выбрасывает: всё в нём.
    check(mgr.collectUnloadCandidates({ 0.f, 70.f, 0.f }).empty(),
          "по обычному радиусу выгружать нечего");

    // А по тесному — выбрасывает всё, что дальше него.
    constexpr i32 KEEP = 3;
    auto doomed = mgr.collectUnloadCandidates({ 0.f, 70.f, 0.f }, KEEP);
    check(!doomed.empty(), "по тесному радиусу есть что выгрузить");
    mgr.removeChunks(doomed);

    const usize left = mgr.loadedChunks();
    check(left < full, "чанков стало меньше");
    check(left + doomed.size() == full, "выгружено ровно столько, сколько названо");

    // Ближний круг цел: игрок не должен провалиться сквозь мир из-за
    // того, что системе не хватило памяти.
    usize nearMissing = 0, tooFarLeft = 0;
    for (i32 dz = -KEEP; dz <= KEEP; ++dz)
        for (i32 dx = -KEEP; dx <= KEEP; ++dx)
            if (dx * dx + dz * dz <= KEEP * KEEP && !mgr.findChunk(dx, dz))
                ++nearMissing;
    for (i32 dz = -VD - 2; dz <= VD + 2; ++dz)
        for (i32 dx = -VD - 2; dx <= VD + 2; ++dx)
            if (dx * dx + dz * dz > KEEP * KEEP && mgr.findChunk(dx, dz))
                ++tooFarLeft;
    check(nearMissing == 0, "ближний круг вокруг игрока остался целым");
    check(tooFarLeft == 0, "всё, что дальше тесного радиуса, выгружено");

    // И потоковая загрузка возвращает мир обратно.
    for (int i = 0; i < 400; ++i) mgr.update({ 0.f, 70.f, 0.f });
    check(mgr.loadedChunks() == full, "круг восстанавливается сам");
}

// ------------------------------------------------------------
// Лес из мелких растений: рощи, подлесок, стволы.
//
// Деревья больше не блоки: в чанке лежат короткие записи о растениях
// (world/flora_types.h), а в сетке мира — только невидимые стволы, на
// которых держатся столкновения и рубка. Проверяется то, что видит
// игрок: лес густой, под ним подлесок и трава, каждый ствол стоит на
// земле и целиком, и ни одно дерево не растёт вплотную к другому —
// даже через границу чанков.
// ------------------------------------------------------------
void testForestGroves() {
    group("лес: рощи, подлесок и стволы — из мелких растений");

    world::blocks();
    constexpr u64 SEED = 0xF04E57;
    world::TerrainGenerator gen(SEED);

    // Чанк глубоко в лесу: и он, и восемь соседей — лес.
    i32 fcx = 0, fcz = 0;
    bool found = false;
    for (i32 r = 0; r < 80 && !found; ++r)
        for (i32 a = -r; a <= r && !found; ++a)
            for (i32 b = -r; b <= r && !found; ++b) {
                if (std::max(std::abs(a), std::abs(b)) != r) continue;
                bool all = true;
                for (i32 k = -1; k <= 1 && all; ++k)
                    for (i32 l = -1; l <= 1 && all; ++l)
                        all = gen.biomeAt((a + k) * 32 + 16, (b + l) * 32 + 16) == world::Forest;
                if (!all) continue;
                fcx = a; fcz = b; found = true;
            }
    check(found, "лесной чанк нашёлся");
    if (!found) return;

    std::map<std::pair<i32, i32>, std::unique_ptr<world::Chunk>> chunks;
    std::vector<world::TerrainGenerator::Column> cols;
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            auto ch = std::make_unique<world::Chunk>();
            ch->coord = { fcx + dx, 0, fcz + dz };
            world::computeChunkColumns(gen, fcx + dx, fcz + dz, cols);
            world::generateChunkVoxels(*ch, gen, cols.data(), SEED);
            chunks.emplace(std::make_pair(fcx + dx, fcz + dz), std::move(ch));
        }
    const world::Chunk& mid = *chunks[{ fcx, fcz }];

    // ---- Состав ----
    usize trees = 0, under = 0, grass = 0;
    for (const auto& f : mid.flora) {
        if (world::floraIsTree(f.kind)) ++trees;
        else if (f.kind == world::FloraKind::Bush || f.kind == world::FloraKind::Fern) ++under;
        else if (f.kind == world::FloraKind::Grass || f.kind == world::FloraKind::TallGrass ||
                 f.kind == world::FloraKind::Flowers) ++grass;
    }
    std::printf("       чанк (%d,%d): записей %zu — деревьев %zu, подлеска %zu, травы %zu\n",
                fcx, fcz, mid.flora.size(), trees, under, grass);
    // Густоту меряем площадкой три на три: один чанк вправе прийтись
    // на прогалину — рощи и поляны для того и заведены.
    usize treesAround = 0;
    for (const auto& [key, ch] : chunks)
        for (const auto& f : ch->flora) treesAround += world::floraIsTree(f.kind) ? 1u : 0u;
    check(treesAround >= 9 * 10, "лес густой: в среднем больше десяти деревьев на чанк");
    check(under > 0, "под деревьями подлесок");
    check(grass > 0, "и трава на прогалинах");

    // ---- Стволы: целиком, на земле, ровно по записи ----
    int bad = 0;
    usize trunkSum = 0, trunkVoxels = 0;
    for (const auto& f : mid.flora) {
        if (!world::floraIsTree(f.kind)) continue;
        trunkSum += f.trunk;
        const u16 core = f.kind == world::FloraKind::Cactus ? world::CACTUS_CORE : world::TRUNK;
        for (i32 k = 0; k < f.trunk; ++k)
            if (mid.at(f.lx, f.y + k, f.lz) != core) ++bad;
        if (mid.at(f.lx, f.y + f.trunk, f.lz) == core) ++bad;   // ствол выше записи
        if (!world::floraGroundOk(f.kind, mid.at(f.lx, f.y - 1, f.lz))) ++bad;
    }
    for (i32 y = 0; y < world::CHUNK_SIZE_Y; ++y)
        for (i32 z = 0; z < world::CHUNK_SIZE; ++z)
            for (i32 x = 0; x < world::CHUNK_SIZE; ++x) {
                const u16 b = mid.at(x, y, z);
                if (b == world::TRUNK || b == world::CACTUS_CORE) ++trunkVoxels;
            }
    check(bad == 0, "каждый ствол стоит на земле и целиком");
    check(trunkVoxels == trunkSum, "и в сетке мира нет ничьих стволов");

    // ---- Стволы не вплотную — и через шов ----
    std::vector<glm::ivec2> pos;
    for (const auto& [key, ch] : chunks)
        for (const auto& f : ch->flora)
            if (world::floraIsTree(f.kind))
                pos.push_back({ key.first * 32 + f.lx, key.second * 32 + f.lz });
    int tooClose = 0;
    for (usize i = 0; i < pos.size(); ++i)
        for (usize j = i + 1; j < pos.size(); ++j)
            if (std::max(std::abs(pos[i].x - pos[j].x), std::abs(pos[i].y - pos[j].y)) < 2) ++tooClose;
    {
        char m[120];
        std::snprintf(m, sizeof(m), "деревьев на площадке 3x3 чанка: %zu", pos.size());
        check(true, m);
    }
    check(tooClose == 0, "стволы не стоят вплотную — и через границу чанков тоже");

    // ---- Рощи и поляны ----
    //
    // Лес не ровный газон из деревьев: медленное поле рощ даёт и чащи,
    // и прогалины. Меряем его по длинной прямой через весь лес.
    usize dense = 0, open = 0, total = 0;
    for (i32 t = 0; t < 4000; t += 8) {
        const f32 g = world::floraGrove(gen, fcx * 32 + t, fcz * 32 + t / 3);
        ++total;
        if (g > 0.7f) ++dense;
        if (g < 0.3f) ++open;
    }
    {
        char m[120];
        std::snprintf(m, sizeof(m), "чащ %.0f%%, прогалин %.0f%%",
                      100.0 * (f64)dense / (f64)total, 100.0 * (f64)open / (f64)total);
        check(true, m);
    }
    check(dense * 10 > total && open * 10 > total, "лес рощами: есть и чащи, и прогалины");

    // ---- Деревья разного роста ----
    //
    // Рост — ступенью размера (world::FLORA_SIZE_SCALE), под которую
    // модель собрана тем же вокселем: растянутое дерево вышло бы из
    // сетки. Ступеней три, и встречаются все.
    std::set<u8> sizes;
    for (const auto& [key, ch] : chunks)
        for (const auto& f : ch->flora)
            if (world::floraIsTree(f.kind)) sizes.insert(f.size);
    check(sizes.size() == world::FLORA_SIZES, "деревья разного роста: все ступени размера");
}

/// Проверка одного отрезка дороги в мире с данным зерном.
///
/// Считает, сколько точек середины пути вымощено и сколько заросло,
/// и складывает в переданные счётчики. Одного зерна мало: дорога,
/// прошедшая через равнину, не скажет ничего про дорогу через лес, а
/// расчищает полотно как раз лес.
void measureRoad(u64 SEED, int& sampledOut, int& pavedOut, int& woodedOut,
                 int& midOut, int& wideOut)
{
    world::ChunkManager mgr(SEED, 1);
    const RoadPair pair = findRoadPair(mgr.generator(), SEED);
    if (!pair.found) return;

    // Генерируем только те чанки, по которым идёт отрезок, с запасом
    // в один чанк поперёк: класть дорогу целиком незачем, проверяем
    // середину пути.
    const glm::ivec3 A = pair.a.center, B = pair.b.center;
    std::map<std::pair<i32, i32>, std::unique_ptr<world::Chunk>> gencache;
    std::vector<world::TerrainGenerator::Column> cols;
    auto chunkAt = [&](i32 cx, i32 cz) -> world::Chunk* {
        auto key = std::make_pair(cx, cz);
        auto it = gencache.find(key);
        if (it != gencache.end()) return it->second.get();
        auto ch = std::make_unique<world::Chunk>();
        ch->coord = { cx, 0, cz };
        world::computeChunkColumns(mgr.generator(), cx, cz, cols);
        world::generateChunkVoxels(*ch, mgr.generator(), cols.data(), SEED);
        world::Chunk* raw = ch.get();
        gencache.emplace(key, std::move(ch));
        return raw;
    };
    auto blockAt = [&](i32 wx, i32 wy, i32 wz) -> u16 {
        const i32 cx = (i32)std::floor((f32)wx / world::CHUNK_SIZE);
        const i32 cz = (i32)std::floor((f32)wz / world::CHUNK_SIZE);
        world::Chunk* c = chunkAt(cx, cz);
        const i32 lx = wx - cx * world::CHUNK_SIZE;
        const i32 lz = wz - cz * world::CHUNK_SIZE;
        if (!c->inBounds(lx, wy, lz)) return world::AIR;
        return c->at(lx, wy, lz);
    };
    // Блок полотна — тот, на который putOnGround кладёт камень:
    // reliefHeight − 1. Искать «первый сверху» нельзя, над дорогой
    // свисают кроны.
    auto surfaceBlock = [&](i32 wx, i32 wz) -> u16 {
        const i32 y = mgr.generator().reliefHeight(wx, wz) - 1;
        if (y < 1) return world::AIR;
        return blockAt(wx, y, wz);
    };

    // ---- 1. Дорога идёт ----
    //
    // Смотрим середину пути: у самой деревни камень лежит и без
    // дороги — там своя мостовая.
    const i32 dxs = B.x - A.x, dzs = B.z - A.z;
    const i32 steps = std::max(std::abs(dxs), std::abs(dzs));
    if (steps < 100) return;

    int sampled = 0, paved = 0, wooded = 0;
    for (i32 i = steps * 15 / 100; i <= steps * 85 / 100; ++i) {
        const i32 x = A.x + dxs * i / steps;
        const i32 z = A.z + dzs * i / steps;
        ++sampled;
        // Высоту полотна спрашиваем у рельефа, а не ищем сверху:
        // «первый блок сверху» над дорогой — это крона соседнего
        // дуба, и по ней о дороге судить нельзя.
        const i32 roadY = mgr.generator().reliefHeight(x, z) - 1;
        if (roadY < 1) continue;
        if (blockAt(x, roadY, z) == world::STONE) ++paved;
        // Дерево на полотне дорогу не украшает, а обрывает: по стволу
        // не пройти. Смотрим ровно то, во что упрётся идущий, — три
        // блока над камнем.
        for (i32 y = roadY + 1; y <= roadY + 3; ++y) {
            const u16 b = blockAt(x, y, z);
            if (b == world::WOOD || b == world::LEAVES || b == world::CACTUS) {
                ++wooded;
                break;
            }
        }
    }
    sampledOut += sampled;
    pavedOut   += paved;
    woodedOut  += wooded;

    // ---- 2. Полотно шириной в три блока ----
    //
    // Ширина — это не украшение: посыльный идёт по прямой между
    // колодцами, а не по клетке, и на дорожке в один блок он бы с неё
    // сходил.
    const bool alongX = std::abs(dxs) >= std::abs(dzs);
    for (i32 i = steps * 4 / 10; i <= steps * 6 / 10; ++i) {
        const i32 x = A.x + dxs * i / steps;
        const i32 z = A.z + dzs * i / steps;
        if (surfaceBlock(x, z) != world::STONE) continue;
        ++midOut;
        int w = 0;
        for (i32 k = -1; k <= 1; ++k)
            if (surfaceBlock(alongX ? x : x + k, alongX ? z + k : z)
                == world::STONE) ++w;
        if (w == 3) ++wideOut;
    }
}

void testRoadConnectsVillages() {
    group("дороги: камень от деревни до деревни, и лес на неё не лезет");

    world::blocks();

    // Три зерна, а не одно: дорога через равнину о расчистке полотна
    // не скажет ничего — зарастает она в лесу.
    const u64 seeds[3] = { 0x2A0D, 0xF04E57, 4242 };
    int sampled = 0, paved = 0, wooded = 0, midpoints = 0, wide = 0;
    for (u64 sd : seeds)
        measureRoad(sd, sampled, paved, wooded, midpoints, wide);

    {
        char m[180];
        std::snprintf(m, sizeof(m),
                      "три мира: точек %d, мощёных %d, заросших %d, "
                      "замеров ширины %d из них полных %d",
                      sampled, paved, wooded, midpoints, wide);
        check(true, m);
    }
    check(sampled > 300, "есть что мерить");
    check(paved * 10 >= sampled * 7,
          "дорога вымощена почти на всём протяжении");
    check(wooded == 0, "и ни одно дерево не выросло на ней");
    check(midpoints > 30, "мощёных точек хватает для замера ширины");
    check(wide * 10 >= midpoints * 8, "полотно шириной в три блока");

    // ---- Дорога не строится дважды ----
    //
    // Отрезки кладутся только на восток и на юг. Обратного отрезка
    // (с запада или с севера) быть не должно — иначе на перекрёстках
    // дорог оказалось бы вдвое больше нужного.
    {
        constexpr u64 SEED = 0x2A0D;
        world::ChunkManager mgr(SEED, 1);
        const RoadPair pair = findRoadPair(mgr.generator(), SEED);
        check(pair.found, "деревни-соседки нашлись");
        if (!pair.found) return;
        check(pair.a.center.y > 0 && pair.b.center.y > 0,
              "у обеих известна высота колодца");
        const i32 sxA = (i32)std::floor((f32)pair.a.center.x / 256.f);
        const i32 szA = (i32)std::floor((f32)pair.a.center.z / 256.f);
        int outgoing = 0;
        if (world::villageAt(sxA + 1, szA, SEED, &mgr.generator()).exists) ++outgoing;
        if (world::villageAt(sxA, szA + 1, SEED, &mgr.generator()).exists) ++outgoing;
        check(outgoing >= 1, "из деревни выходит хотя бы одна дорога вперёд");
    }
}

// ------------------------------------------------------------
void testFallsTrapsAndAmbushes() {
    group("опасности: обрыв, ловушка и засада");

    world::blocks();
    items::items();
    mobs::mobRegistry();

    jobs::gJobs.start(2);
    {
        constexpr u64 SEED = 0xDEAD11;
        world::ChunkManager world(SEED, 2);
        bool ready = loadUntilReady(world, { 8.f, 70.f, 8.f }, 8, 8);
        check(ready, "мир построен");
        if (!ready) { jobs::gJobs.stop(); return; }

        // ---- 1. Падать больно, но не с крыльца ----
        //
        // Урона от падения не было вовсе: с любой высоты игрок
        // приземлялся целым, и пропасть работала лифтом вниз.
        const i32 surf = world.generator().reliefHeight(8, 8) + 4;
        for (i32 z = -6; z <= 10; ++z)
            for (i32 x = -6; x <= 10; ++x) {
                world.setVoxel(x, surf - 1, z, world::STONE);
                for (i32 y = surf; y < surf + 60; ++y)
                    world.setVoxel(x, y, z, world::AIR);
            }

        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(4.5f, (f32)surf, 4.5f));
        auto* hp = reg.get<ecs::Health>(pl.entity());
        check(hp != nullptr, "здоровье есть");
        if (!hp) { jobs::gJobs.stop(); return; }

        auto drop = [&](f32 blocks) {
            hp->current = hp->max;
            hp->invulnTime = 0.f;
            pl.controller.setPosition({ 4.5f, (f32)surf + blocks, 4.5f });
            f32 taken = 0.f;
            for (int i = 0; i < 60 * 8; ++i) {
                pl.update(world, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
                if (pl.lastFallDamage > 0.f) taken = pl.lastFallDamage;
                if (pl.controller.state().onGround && i > 4) break;
            }
            return taken;
        };

        const f32 small = drop(3.f);
        const f32 big   = drop(14.f);
        {
            char m[140];
            std::snprintf(m, sizeof(m),
                          "с трёх блоков снято %.0f, с четырнадцати — %.0f",
                          (double)small, (double)big);
            check(true, m);
        }
        check(small < 0.01f, "с трёх блоков спрыгивают безнаказанно");
        check(big > 30.f, "а с четырнадцати — это уже обрыв");
        check(big < hp->max, "но не смерть на месте с одной высоты");

        // Вода ловит: прыжок в воду с обрыва — это спасение, а не
        // тот же удар о землю.
        //
        // Глубокая вода и мелкая — разные случаи, и проверять надо
        // оба. Вода гасит нырок по глубине: в глубокой игрок
        // останавливается, не дойдя до дна, а в мелкой бьётся о дно
        // с тем, что вода не успела погасить. Раньше скорость в воде
        // резалась разом, и лужа по колено ловила падение с любой
        // высоты.
        {
            for (i32 z = -6; z <= 10; ++z)
                for (i32 x = -6; x <= 10; ++x)
                    for (i32 y = surf; y < surf + 4; ++y)
                        world.setVoxel(x, y, z, world::WATER);
            check(drop(14.f) < 0.01f, "падение в глубокую воду не ранит");

            for (i32 z = -6; z <= 10; ++z)
                for (i32 x = -6; x <= 10; ++x)
                    for (i32 y = surf; y < surf + 4; ++y)
                        world.setVoxel(x, y, z, y == surf ? world::WATER
                                                          : world::AIR);
            const f32 puddle = drop(14.f);
            {
                char m[140];
                std::snprintf(m, sizeof(m),
                              "в лужу по колено с четырнадцати — %.0f (о камень %.0f)",
                              (double)puddle, (double)big);
                check(true, m);
            }
            check(puddle > 5.f && puddle < big * 0.6f,
                  "лужа по колено смягчает удар о дно, но не отменяет");

            // И главное: нырнувший ВЫХОДИТ НА БЕРЕГ, то есть
            // приземляется. Без сброса высоты в воде ему засчитали
            // бы падение, случившееся минуту назад.
            // Берег: ровная плита подальше на восток, чтобы
            // выплывший вышел на неё, а не на первый же природный
            // уступ — уступ мерил бы себя, а не прежнее падение.
            //
            // Уровень берега — вровень с водой, а не на дне озера:
            // иначе выход из воды сам по себе был бы шагом вниз на
            // пять блоков, и мерили бы мы его.
            for (i32 z = -6; z <= 10; ++z)
                for (i32 x = 3; x <= 48; ++x) {
                    for (i32 y = surf - 1; y <= surf + 3; ++y)
                        world.setVoxel(x, y, z, world::STONE);
                    for (i32 y = surf + 4; y < surf + 24; ++y)
                        world.setVoxel(x, y, z, world::AIR);
                }
            for (i32 z = -6; z <= 10; ++z)
                for (i32 x = -6; x <= 2; ++x)
                    for (i32 y = surf; y < surf + 5; ++y)
                        world.setVoxel(x, y, z, world::WATER);
            hp->current = hp->max;
            hp->invulnTime = 0.f;
            pl.controller.setPosition({ 0.5f, (f32)surf + 20.f, 4.5f });
            f32 ashore = 0.f;
            {
                player::PlayerInput swimOut;
                // При нулевом рыскании «вправо» — это -X, поэтому к
                // берегу на востоке гребут влево. Ось джойстика, а
                // не сторона света.
                swimOut.moveAxis = { -1.f, 0.f };
                bool wasWet = false;
                for (int i = 0; i < 60 * 12; ++i) {
                    // Сперва просто падаем, потом гребём к берегу.
                    pl.update(world, i < 120 ? player::PlayerInput{} : swimOut,
                              1.f / 60.f, 0.f, 0.f);
                    if (pl.lastFallDamage > 0.f) ashore = pl.lastFallDamage;
                    const auto& st = pl.controller.state();
                    if (st.inWater) wasWet = true;
                    // Как только выбрался на сушу — довольно: дальше
                    // начинается настоящий рельеф с настоящими
                    // уступами, и мерить он будет уже их.
                    if (wasWet && !st.inWater && st.onGround) break;
                }
                check(wasWet, "в воду он и правда попал");
            }
            {
                char m[140];
                std::snprintf(m, sizeof(m),
                              "выйдя на берег после ныряния, получил %.0f (x=%.1f)",
                              (double)ashore,
                              (double)pl.controller.state().position.x);
                check(true, m);
            }
            check(ashore < 0.01f,
                  "вышедшему из воды не засчитывают прежнее падение");

            for (i32 z = -6; z <= 10; ++z)
                for (i32 x = -6; x <= 10; ++x)
                    for (i32 y = surf; y < surf + 5; ++y)
                        world.setVoxel(x, y, z, world::AIR);
        }

        // ---- 2. Ловушка бьёт того, кто наступил ----
        {
            ecs::Registry treg;
            player::Player tp;
            tp.init(treg, glm::vec3(100.5f, 64.f, 100.5f));
            auto* thp = treg.get<ecs::Health>(tp.entity());
            check(thp != nullptr, "здоровье у наступившего есть");
            if (thp) {
                const ecs::Entity t = treg.create();
                ecs::Transform tf;
                tf.position = { 100.5f, 64.f, 100.5f };
                treg.add(t, tf);
                treg.add(t, hazards::Trap{});
                treg.add(t, hazards::TrapTag{ 7 });

                const f32 before = thp->current;
                const f32 hit = hazards::tickTraps(treg, tp.entity(),
                                                   tf.position, 1.f / 60.f);
                check(hit > 0.f, "ловушка сработала");
                check(thp->current < before, "и сняла здоровье");

                // Второй раз подряд — нет: она разряжена.
                thp->invulnTime = 0.f;
                const f32 again = hazards::tickTraps(treg, tp.entity(),
                                                     tf.position, 1.f / 60.f);
                check(again < 0.01f, "разряженная ловушка не бьёт");

                // Мимо не бьёт даже взведённая.
                if (auto* tr = treg.get<hazards::Trap>(t)) tr->armed = true;
                thp->invulnTime = 0.f;
                const f32 miss = hazards::tickTraps(
                    treg, tp.entity(), tf.position + glm::vec3(6.f, 0.f, 0.f),
                    1.f / 60.f);
                check(miss < 0.01f, "а того, кто прошёл стороной, не задевает");
            }
        }

        // ---- 3. Ловушки стоят там, где строят, а не где попало ----
        {
            std::vector<hazards::TrapPoint> pts;
            // Ищем подземелье и смотрим, что у него есть ловушки.
            world::DungeonSite d;
            for (i32 sz = -6; sz <= 6 && !d.exists; ++sz)
                for (i32 sx = -6; sx <= 6 && !d.exists; ++sx)
                    d = world::dungeonAt(sx, sz, SEED, world.generator());
            check(d.exists, "подземелье для разбора найдено");
            if (d.exists) {
                hazards::trapPointsNear(
                    { (f32)d.center.x, (f32)d.center.y, (f32)d.center.z },
                    SEED, world.generator(), pts);
                // Ловушки — из раскладки подземелья (world::dungeonLayout,
                // ROADMAP 3.2.10): каждая её ловушка заведена, и все — на
                // полу хода, а не в стене.
                const world::DungeonLayout L = world::dungeonLayout(d.center.x, d.center.z, d.seed);
                int mine = 0, floor = 0;
                for (u32 i = 0; i < L.trapCount; ++i) {
                    for (const auto& p : pts) if (p.pos == L.traps[i]) { ++mine; break; }
                    floor += world::dungeonHollow(L, L.traps[i].x, L.traps[i].y, L.traps[i].z);
                }
                char m[160];
                std::snprintf(m, sizeof(m), "у подземелья ловушек %u, заведено %d, на полу хода %d",
                              L.trapCount, mine, floor);
                check(L.trapCount >= 2 && mine == (int)L.trapCount && floor == (int)L.trapCount, m);
            }

            // А в чистом поле — ни одной.
            hazards::trapPointsNear({ 4000.f, 64.f, 4000.f }, SEED,
                                    world.generator(), pts);
            bool bare = true;
            for (i32 sz = 14; sz <= 16 && bare; ++sz)
                for (i32 sx = 14; sx <= 16 && bare; ++sx)
                    if (world::dungeonAt(sx, sz, SEED, world.generator()).exists ||
                        world::castleAt(sx, sz, SEED, &world.generator()).exists)
                        bare = false;
            if (bare) check(pts.empty(), "в чистом поле ловушек нет");
            else check(true, "рядом с той точкой есть постройка — проверка пропущена");
        }

        // ---- 4. Засада выходит разом ----
        {
            // Ищем пару соседних деревень — там же, где applyRoads
            // кладёт дорогу.
            world::VillageSite a, b;
            for (i32 sz = -10; sz <= 10 && !b.exists; ++sz)
                for (i32 sx = -10; sx <= 10 && !b.exists; ++sx) {
                    const auto v = world::villageAt(sx, sz, SEED, &world.generator());
                    if (!v.exists) continue;
                    const auto e = world::villageAt(sx + 1, sz, SEED, &world.generator());
                    if (e.exists) { a = v; b = e; }
                }
            check(b.exists, "дорога между деревнями найдена");
            if (b.exists) {
                // Засада стоит где-то на трети-двух третях пути.
                // Идём по дороге и смотрим, нарвёмся ли.
                world::ChunkManager w2(SEED, 3);
                ecs::Registry areg;
                mobs::Spawner sp;
                world::DayCycle day;
                day.reset(0.5f);

                int sprung = 0;
                for (int k = 30; k <= 70 && sprung == 0; k += 2) {
                    const f32 t = (f32)k / 100.f;
                    const glm::vec3 p{
                        (f32)a.center.x + ((f32)b.center.x - (f32)a.center.x) * t,
                        (f32)a.center.y,
                        (f32)a.center.z + ((f32)b.center.z - (f32)a.center.z) * t };
                    bool ok = loadUntilReady(w2, p, (i32)p.x, (i32)p.z);
                    if (!ok) continue;
                    const u32 before = (u32)areg.pool<mobs::MobTag>().size();
                    for (int i = 0; i < 60; ++i)
                        sp.update(w2, nextTick(areg), sim::one({ ecs::Entity{}, p }), day, SEED, 1.f / 60.f);
                    const u32 after = (u32)areg.pool<mobs::MobTag>().size();
                    if (sp.sprungAmbushCount() > 0) {
                        sprung = (int)(after - before);
                        char m[140];
                        std::snprintf(m, sizeof(m),
                                      "на дороге нарвались: вышло разом %d", sprung);
                        check(true, m);
                    }
                }
                check(sprung >= 2, "засада выходит группой, а не по одному");

                // Второй раз то же место не стреляет.
                const u32 was = sp.sprungAmbushCount();
                const glm::vec3 mid{
                    (f32)(a.center.x + b.center.x) * 0.5f,
                    (f32)a.center.y,
                    (f32)(a.center.z + b.center.z) * 0.5f };
                for (int i = 0; i < 300; ++i)
                    sp.update(w2, nextTick(areg), sim::one({ ecs::Entity{}, mid }), day, SEED, 1.f / 60.f);
                check(sp.sprungAmbushCount() == was,
                      "и второй раз в том же месте не повторяется");
            }
        }

        // ---- 5. Провал: дыра до самого низа ----
        {
            world::SinkholeSite s;
            for (i32 sz = -10; sz <= 10 && !s.exists; ++sz)
                for (i32 sx = -10; sx <= 10 && !s.exists; ++sx)
                    s = world::sinkholeAt(sx, sz, SEED, &world.generator());
            check(s.exists, "провал в мире найден");
            if (s.exists) {
                check(s.radius >= 5, "устье шириной с обрыв, а не с колодец");
                const i32 cxc = (i32)std::floor((f32)s.center.x / world::CHUNK_SIZE);
                const i32 czc = (i32)std::floor((f32)s.center.z / world::CHUNK_SIZE);
                world::Chunk ch;
                ch.coord = { cxc, 0, czc };
                std::vector<world::TerrainGenerator::Column> cols;
                world::computeChunkColumns(world.generator(), cxc, czc, cols);
                world::generateChunkVoxels(ch, world.generator(), cols.data(), SEED);
                const i32 lx = s.center.x - cxc * world::CHUNK_SIZE;
                const i32 lz = s.center.z - czc * world::CHUNK_SIZE;
                check(ch.inBounds(lx, s.center.y, lz), "середина провала в чанке");
                if (ch.inBounds(lx, s.center.y, lz)) {
                    int air = 0;
                    for (i32 y = s.bottom; y <= s.center.y; ++y)
                        if (ch.at(lx, y, lz) == world::AIR) ++air;
                    const i32 depth = s.center.y - s.bottom + 1;
                    char m[140];
                    std::snprintf(m, sizeof(m), "в устье пусто на %d из %d блоков",
                                  air, depth);
                    check(true, m);
                    check(air * 10 >= depth * 9, "провал пуст до самого дна");
                    check(depth > (i32)player::FALL_SAFE_BLOCKS * 3,
                          "и глубок настолько, что падение в него ранит");
                    check(ch.at(lx, s.bottom - 1, lz) == world::STONE,
                          "а дно каменное — сквозь него не проваливаются");
                }
            }
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Тело у границы непостроенного чанка (аудит AA-готовности, WRT-004,
// хвост проверяющего: «чанк по ходу движения»). Центр твари — на
// построенном чанке, а коробка задевает соседний, которого ещё нет:
// мир отвечает за него «камнем до потолка», и спасение из блока
// поднимало тварь на три блока в секунду. Теперь тело ждёт, пока
// построены все чанки, которых оно может коснуться.
// ------------------------------------------------------------
void testBodyWaitsForNeighbourChunk() {
    group("мир: тварь у границы непостроенного чанка ждёт, а не всплывает");
    world::blocks();
    mobs::mobRegistry();
    constexpr u64 SEED = 0x5EED5u;

    jobs::gJobs.start(2);
    world::ChunkManager world(SEED, 1);
    const glm::vec3 centre{ 16.f, 70.f, 16.f };
    check(loadUntilReady(world, centre, 16, 16), "мир у начала построен");
    // Граница: последний построенный чанк по x и за ним — непостроенный.
    i32 border = 0;
    for (i32 cx = 0; cx < 16 && border == 0; ++cx)
        if (!world.isReadyAt(cx * world::CHUNK_SIZE + 1, 16)) border = cx * world::CHUNK_SIZE;
    check(border > 0 && world.isReadyAt(border - 1, 16) && !world.isReadyAt(border + 1, 16),
          "у края построенного — непостроенный соседний чанк");
    if (border <= 0) { jobs::gJobs.stop(); return; }

    const auto& def = mobs::mobRegistry().get(mobs::MOB_WOLF);
    ecs::Registry reg;
    const ecs::Entity w = reg.create();
    ecs::Transform tf;
    tf.position = { (f32)border - 0.15f, (f32)world.generator().reliefHeight(border - 1, 16) + 1.f, 16.5f };
    reg.add(w, tf);
    reg.add(w, ecs::Velocity{});
    reg.add(w, ecs::Health{ def.maxHealth, def.maxHealth, 0.f, 0.f });
    reg.add(w, ecs::Kind{ ecs::EntityKind::Mob });
    reg.add(w, ecs::EnemyTag{});
    reg.add(w, mobs::MobTag{ mobs::MOB_WOLF });
    reg.add(w, mobs::MobAI{});
    reg.add(w, ecs::AIAgent{});
    reg.add(w, combat::StatusEffects{});
    const f32 y0 = tf.position.y;
    f32 yMax = y0;
    for (int i = 0; i < 60 * 3; ++i) {
        mobs::updateMobs(world, reg, sim::one({ ecs::Entity{}, centre }), 1.f / 60.f);
        yMax = std::max(yMax, reg.get<ecs::Transform>(w)->position.y);
    }
    char m[160];
    std::snprintf(m, sizeof(m), "волк у границы (x = %.2f): высота %.1f, наибольшая за 3 с — %.1f",
                  (double)((f32)border - 0.15f), (double)y0, (double)yMax);
    check(yMax <= y0 + 0.5f, m);
    check(!world.isReadyAround((f32)border - 0.15f, 16.5f, world::ChunkManager::BODY_READY_MARGIN) &&
              world.isReadyAround(16.f, 16.f, world::ChunkManager::BODY_READY_MARGIN),
          "готово вокруг — только там, где построены все чанки, которых коснётся тело");
    jobs::gJobs.stop();
}

void testSwampsAndWitches() {
    group("болота и ведьмы: стоячая вода, отрава и самолечение");

    world::blocks();
    items::items();
    mobs::mobRegistry();

    constexpr u64 SEED = 0x5A4A9;

    // ---- 1. На болоте стоит вода ----
    //
    // Болото было болотом только по имени: та же трава, тот же
    // рельеф, разве что суше на два блока.
    {
        world::ChunkManager mgr(SEED, 1);
        const auto& gen = mgr.generator();

        // Ищется СЕРЕДИНА болота, а не первая его колонка.
        //
        // Раньше брали первую попавшуюся: она почти всегда на кромке,
        // и чанк вокруг неё наполовину не болото. Проверка держалась
        // на том, что у прежнего шума кромка в этом месте приходилась
        // удачно, — то есть на совпадении, а не на свойстве мира.
        i32 swx = 0, swz = 0;
        bool found = false;
        auto swampAt = [&](i32 x, i32 z) {
            return gen.biomeAt(x, z) == world::Swamp;
        };
        for (i32 z = -3000; z <= 3000 && !found; z += 32)
            for (i32 x = -3000; x <= 3000 && !found; x += 32) {
                if (!swampAt(x, z)) continue;
                if (!swampAt(x - 32, z) || !swampAt(x + 32, z) ||
                    !swampAt(x, z - 32) || !swampAt(x, z + 32)) continue;
                swx = x; swz = z; found = true;
            }
        check(found, "болото в мире нашлось");
        if (!found) return;

        auto waterIn = [&](i32 wx, i32 wz, int& water, int& surface) {
            const i32 cx = (i32)std::floor((f32)wx / world::CHUNK_SIZE);
            const i32 cz = (i32)std::floor((f32)wz / world::CHUNK_SIZE);
            world::Chunk ch;
            ch.coord = { cx, 0, cz };
            std::vector<world::TerrainGenerator::Column> cols;
            world::computeChunkColumns(gen, cx, cz, cols);
            world::generateChunkVoxels(ch, gen, cols.data(), SEED);
            water = surface = 0;
            for (i32 lz = 0; lz < world::CHUNK_SIZE; ++lz)
                for (i32 lx = 0; lx < world::CHUNK_SIZE; ++lx) {
                    ++surface;
                    const i32 top = gen.reliefHeight(cx * world::CHUNK_SIZE + lx,
                                                      cz * world::CHUNK_SIZE + lz);
                    if (top < 1 || top >= world::CHUNK_SIZE_Y) continue;
                    if (ch.at(lx, top - 1, lz) == world::WATER) ++water;
                }
        };

        int water = 0, surface = 0;
        waterIn(swx, swz, water, surface);
        {
            char m[140];
            std::snprintf(m, sizeof(m),
                          "в чанке болота колонок с водой %d из %d",
                          water, surface);
            check(true, m);
        }
        check(water > 50, "на болоте стоит вода");
        check(water < surface, "но болото не сплошное озеро — по нему ходят");

        // А на равнине её нет: бочаги — свойство болота, а не всего
        // мира.
        // И равнина тоже берётся серединой: у кромки равнины с
        // болотом воды столько же, сколько на болоте.
        i32 plx = 0, plz = 0;
        bool plain = false;
        auto plainAt = [&](i32 x, i32 z) {
            return gen.biomeAt(x, z) == world::Plains;
        };
        for (i32 z = -3000; z <= 3000 && !plain; z += 32)
            for (i32 x = -3000; x <= 3000 && !plain; x += 32) {
                if (!plainAt(x, z)) continue;
                if (!plainAt(x - 32, z) || !plainAt(x + 32, z) ||
                    !plainAt(x, z - 32) || !plainAt(x, z + 32)) continue;
                plx = x; plz = z; plain = true;
            }
        if (plain) {
            int pw = 0, ps = 0;
            waterIn(plx, plz, pw, ps);
            char m[140];
            std::snprintf(m, sizeof(m), "в чанке равнины колонок с водой %d из %d",
                          pw, ps);
            check(true, m);
            check(pw * 4 < water, "на равнине воды заметно меньше, чем на болоте");
        }
    }

    // ---- 2. Ведьма водится на болоте ----
    {
        int witches = 0, others = 0;
        for (u32 rng = 0; rng < 600; ++rng) {
            const u16 id = mobs::mobIdForBiome(world::Swamp, true,
                                               rng * 2654435761u);
            if (id == mobs::MOB_WITCH) ++witches; else ++others;
        }
        char m[120];
        std::snprintf(m, sizeof(m), "на болоте из 600 бросков ведьм %d", witches);
        check(true, m);
        check(witches > 50, "ведьмы на болоте водятся");
        check(others > 0, "но не одни они");

        // И только там: ведьма — примета болота.
        int elsewhere = 0;
        const world::BiomeId dry[4] = { world::Plains, world::Forest,
                                        world::Desert, world::Taiga };
        for (world::BiomeId b : dry)
            for (u32 rng = 0; rng < 300; ++rng)
                if (mobs::mobIdForBiome(b, true, rng * 2654435761u)
                    == mobs::MOB_WITCH) ++elsewhere;
        check(elsewhere == 0, "и нигде больше");
    }

    // ---- 3. Удар ведьмы травит ----
    {
        const auto& def = mobs::mobRegistry().get(mobs::MOB_WITCH);
        check(def.name != nullptr, "у ведьмы есть имя");
        check(def.hostile, "и она враждебна");
        check(def.poisonTime > 0.f && def.poisonDps > 0.f,
              "её удар травит");
        check(def.healPeriod > 0.f && def.healAmount > 0.f,
              "и она залечивается");

        // Отрава доходит до цели через общий расчёт урона.
        ecs::Registry reg;
        const ecs::Entity victim = reg.create();
        reg.add(victim, ecs::Health{ 100.f, 100.f, 0.f, 0.f });
        reg.add(victim, combat::StatusEffects{});

        combat::DamageInstance dmg{};
        dmg.amount     = def.attackDamage;
        dmg.type       = combat::DamageType::Poison;
        dmg.poisonDps  = def.poisonDps;
        dmg.poisonTime = def.poisonTime;
        dmg.targetEntity = (u32)victim;
        combat::applyDamage(reg, victim, dmg);

        auto* se = reg.get<combat::StatusEffects>(victim);
        auto* hp = reg.get<ecs::Health>(victim);
        check(se && se->poisonTime > 0.f, "цель отравлена");
        if (!se || !hp) return;

        const f32 afterHit = hp->current;
        check(afterHit < 100.f, "и удар сам по себе ранит");

        // Отрава идёт ПОСЛЕ удара: в этом её смысл — отбежать
        // недостаточно.
        for (int i = 0; i < 60 * 3; ++i)
            combat::tickStatuses(reg, 1.f / 60.f);
        {
            char m[140];
            std::snprintf(m, sizeof(m),
                          "после удара %.1f, через три секунды отравы %.1f",
                          (double)afterHit, (double)hp->current);
            check(true, m);
        }
        check(hp->current < afterHit - 3.f,
              "отрава продолжает травить после удара");
    }

    // ---- 4. Ведьма залечивается, и только когда ей плохо ----
    {
        jobs::gJobs.start(2);
        world::ChunkManager world(SEED, 1);
        ecs::Registry reg;
        // Над непостроенным чанком тварь не шагает и не думает
        // (WRT-004, COMBAT-007): землю под ведьмой строим.
        check(loadUntilReady(world, { 4.5f, 64.f, 4.5f }, 4, 4),
              "земля под ведьмой построена");

        const auto& def = mobs::mobRegistry().get(mobs::MOB_WITCH);
        const ecs::Entity w = reg.create();
        ecs::Transform tf;
        tf.position = { 4.5f, 64.f, 4.5f };
        reg.add(w, tf);
        reg.add(w, ecs::Velocity{});
        reg.add(w, ecs::Health{ def.maxHealth, def.maxHealth, 0.f, 0.f });
        reg.add(w, ecs::Kind{ ecs::EntityKind::Mob });
        reg.add(w, ecs::EnemyTag{});
        reg.add(w, mobs::MobTag{ mobs::MOB_WITCH });
        reg.add(w, mobs::MobAI{});
        reg.add(w, ecs::AIAgent{});
        reg.add(w, combat::StatusEffects{});

        auto* hp = reg.get<ecs::Health>(w);
        check(hp != nullptr, "у ведьмы есть здоровье");
        if (!hp) { jobs::gJobs.stop(); return; }

        // Поцарапанной она не лечится: лечение начинается, только
        // когда ей и правда плохо. Иначе полоска стояла бы полной
        // весь бой, и убить её было бы нельзя вовсе.
        //
        // Берём ПОЧТИ полное здоровье, а не полное: у полной лечение
        // упёрлось бы в потолок и по итогу ничего не изменило — такая
        // проверка прошла бы и без всякого условия.
        hp->current = def.maxHealth * 0.9f;
        const f32 scratched = hp->current;
        for (int i = 0; i < 60 * 20; ++i)
            mobs::updateMobs(world, reg, sim::one({ ecs::Entity{}, { 200.f, 64.f, 200.f } }),
                             1.f / 60.f);
        {
            char m[140];
            std::snprintf(m, sizeof(m),
                          "поцарапанная ведьма за двадцать секунд: %.1f -> %.1f",
                          (double)scratched, (double)hp->current);
            check(true, m);
        }
        check(std::fabs(hp->current - scratched) < 0.01f,
              "поцарапанная ведьма не лечится");

        // А израненная — лечится.
        hp->current = def.maxHealth * 0.3f;
        const f32 hurt = hp->current;
        for (int i = 0; i < 60 * 20; ++i)
            mobs::updateMobs(world, reg, sim::one({ ecs::Entity{}, { 200.f, 64.f, 200.f } }),
                             1.f / 60.f);
        {
            char m[140];
            std::snprintf(m, sizeof(m),
                          "израненная ведьма за двадцать секунд: %.1f -> %.1f из %.1f",
                          (double)hurt, (double)hp->current, (double)hp->max);
            check(true, m);
        }
        check(hp->current > hurt + def.healAmount * 0.9f,
              "израненная ведьма залечивается");
        check(hp->current <= hp->max + 0.01f, "но не сверх своего запаса");

        // Обычный моб не лечится: способность у неё, а не у всех.
        const ecs::Entity g = reg.create();
        ecs::Transform gtf;
        gtf.position = { 9.5f, 64.f, 9.5f };
        reg.add(g, gtf);
        reg.add(g, ecs::Velocity{});
        reg.add(g, ecs::Health{ 20.f, 40.f, 0.f, 0.f });
        reg.add(g, ecs::Kind{ ecs::EntityKind::Mob });
        reg.add(g, ecs::EnemyTag{});
        reg.add(g, mobs::MobTag{ mobs::MOB_GOBLIN });
        reg.add(g, mobs::MobAI{});
        reg.add(g, ecs::AIAgent{});
        reg.add(g, combat::StatusEffects{});
        auto* ghp = reg.get<ecs::Health>(g);
        const f32 gWas = ghp ? ghp->current : 0.f;
        for (int i = 0; i < 60 * 20; ++i)
            mobs::updateMobs(world, reg, sim::one({ ecs::Entity{}, { 200.f, 64.f, 200.f } }),
                             1.f / 60.f);
        if (ghp) check(ghp->current <= gWas + 0.01f,
                       "а гоблин так не умеет");

        jobs::gJobs.stop();
    }
}

// ------------------------------------------------------------
void testSpawnSearchFindsGoodGround() {
    group("точка появления: перебор области и проверка каждой точки");

    world::blocks();

    // ---- 1. В обычных мирах точка находится, и она пригодна ----
    //
    // Прежде игрок ставился в (4,4) без единой проверки: в половине
    // миров это море, в четверти — склон горы.
    {
        const u64 seeds[6] = { 0x5A4E0u, 1u, 0xC0FFEEu, 0x1234567u, 99u, 0xDEADBEEFu };
        i32 ok = 0;
        for (u64 sd : seeds) {
            world::TerrainGenerator gen(sd);
            const world::SpawnSearch s = world::findSpawn(gen, sd, 0, 0);
            char m[160];
            if (!s.found) {
                std::snprintf(m, sizeof(m),
                              "сид %llu: не нашлось за %d точек",
                              (unsigned long long)sd, s.tried);
                check(false, m);
                continue;
            }
            ++ok;

            // Точка обязана лежать в заявленной области.
            check(std::abs(s.point.x) <= world::SPAWN_HALF_EXTENT &&
                  std::abs(s.point.z) <= world::SPAWN_HALF_EXTENT,
                  "найденная точка внутри области 100x100");

            // И обязана быть годной по тем же правилам, по которым
            // её выбрали: иначе перебор нашёл что-то своё.
            i32 y = 0;
            const world::SpawnReject why =
                world::spawnPointCheck(gen, sd, s.point.x, s.point.z, y);
            std::snprintf(m, sizeof(m), "сид %llu: точка (%d,%d,%d) годна (%s)",
                          (unsigned long long)sd, s.point.x, s.point.y, s.point.z,
                          world::spawnRejectName(why));
            check(why == world::SpawnReject::Ok, m);
            check(y == s.point.y, "и высота та же, что вернул перебор");

            // Суша, а не море, и не под потолком мира.
            check(s.point.y > world::TerrainGenerator::SEA_LEVEL + 1,
                  "ноги выше уровня моря");

            // Ровно: игрок не появляется в стене.
            for (i32 i = 0; i < 4; ++i) {
                static const i32 dx[4] = { 4, -4, 0, 0 };
                static const i32 dz[4] = { 0, 0, 4, -4 };
                const i32 h = gen.reliefHeight(s.point.x + dx[i], s.point.z + dz[i]);
                check(std::abs(h - s.point.y) <= 4, "вокруг не обрыв");
            }

            const world::BiomeId b = gen.biomeAt(s.point.x, s.point.z);
            check(b != world::Ocean && b != world::Volcanic && b != world::Blight,
                  "биом пригоден для жизни");
        }
        check(ok == 6, "точка нашлась во всех шести мирах");
    }

    // ---- 2. Перебор идёт кольцами: ближняя точка раньше дальней ----
    //
    // Порядок обхода — не мелочь: строчный обход находит точку в углу
    // области и уводит игрока за пятьдесят блоков от того места, куда
    // целились.
    {
        const u64 sd = 0xC0FFEEu;
        world::TerrainGenerator gen(sd);
        const world::SpawnSearch s = world::findSpawn(gen, sd, 0, 0);
        check(s.found, "точка нашлась");
        if (s.found) {
            // Всё, что ближе к центру по кольцевой метрике, обязано
            // быть отвергнутым — иначе перебор прошёл мимо.
            const i32 ring = std::max(std::abs(s.point.x), std::abs(s.point.z))
                             / world::SPAWN_STEP;
            i32 closerGood = 0;
            for (i32 j = -ring; j <= ring; ++j)
                for (i32 i = -ring; i <= ring; ++i) {
                    if (std::max(std::abs(i), std::abs(j)) >= ring) continue;
                    i32 y = 0;
                    if (world::spawnPointCheck(gen, sd, i * world::SPAWN_STEP,
                                               j * world::SPAWN_STEP, y)
                        == world::SpawnReject::Ok) ++closerGood;
                }
            char m[140];
            std::snprintf(m, sizeof(m),
                          "внутри кольца %d годных точек не осталось (%d)",
                          ring, closerGood);
            check(closerGood == 0, m);
        }
    }

    // ---- 3. Отказы объяснены, а не просто посчитаны ----
    //
    // Разбивка по причинам — единственный способ понять, отчего в
    // мире не нашлось места: «нигде» без причины это тупик.
    {
        const u64 sd = 0x51A3Fu;
        world::TerrainGenerator gen(sd);
        // Середина океана: там перебор обязан пройти всю область и
        // отвергнуть каждую точку как воду.
        i32 ox = 0, oz = 0;
        bool sea = false;
        world::SpawnSearch s;
        for (i32 z = -4000; z <= 4000 && !sea; z += 128)
            for (i32 x = -4000; x <= 4000 && !sea; x += 128) {
                // Дешёвое сито: где и в середине суша, перебирать
                // нечего. Океан признаётся океаном только самим
                // перебором — «на глаз, через каждые тридцать два
                // блока» оставляет между пробами островок.
                if (gen.reliefHeight(x, z) > world::TerrainGenerator::SEA_LEVEL)
                    continue;
                const world::SpawnSearch t = world::findSpawn(gen, sd, x, z);
                if (t.found) continue;
                ox = x; oz = z; s = t; sea = true;
            }
        check(sea, "нашлась открытая вода шире области перебора");
        if (sea) {
            check(!s.found, "посреди океана точка не находится");
            check(s.tried > 600, "и перебраны все точки области, а не первая");
            check(s.rejected[(u32)world::SpawnReject::UnderWater] > 0,
                  "причина названа: вода");
            check(s.rejected[(u32)world::SpawnReject::Ok] == 0,
                  "и ни одна точка не засчитана годной");

            // Запасной вариант всё равно обязан дать место: игрок
            // должен куда-то встать даже в мире из одной воды.
            const glm::vec3 p = world::spawnPositionOrFallback(gen, sd, ox, oz);
            check(p.y >= (f32)world::TerrainGenerator::SEA_LEVEL,
                  "запасная точка на уровне моря, а не на дне");
            check(std::abs(p.x - ((f32)ox + 0.5f)) < 0.01f &&
                  std::abs(p.z - ((f32)oz + 0.5f)) < 0.01f,
                  "и ровно в середине области");
        }
    }

    // ---- 4. Проверка и вправду отсеивает плохие точки ----
    //
    // Без этого перебор мог бы возвращать первую попавшуюся: раз
    // отказов не бывает, то и проверки как будто нет.
    {
        i32 counts[(u32)world::SpawnReject::Count] = {};
        i32 total = 0;
        // Два мира, а не один: редкие причины — провал, логово —
        // в одном отдельно взятом мире могут не встретиться вовсе,
        // и проверка «причина работает» выродилась бы в «повезло».
        //
        // Область — полторы тысячи блоков в каждую сторону: ближние
        // ячейки занимает срез у начала пути (world/slice.h), а в его
        // ячейках провалов нет. В ±512 их не осталось ни одного, в
        // ±1024 шагом 32 — один, на одной точке; здесь их семь при
        // том же числе точек, что у ±1024 шагом 16.
        for (u64 sd : { 0x5EED1ull, 0xC0FFEEull }) {
            world::TerrainGenerator gen(sd);
            for (i32 z = -1536; z <= 1536; z += 24)
                for (i32 x = -1536; x <= 1536; x += 24) {
                    i32 y = 0;
                    counts[(u32)world::spawnPointCheck(gen, sd, x, z, y)] += 1;
                    ++total;
                }
        }
        check(counts[(u32)world::SpawnReject::Ok] > 0, "годные точки есть");
        check(counts[(u32)world::SpawnReject::Ok] < total,
              "но годна не каждая — проверка что-то да отсеивает");

        char m[260];
        std::snprintf(m, sizeof(m),
                      "из %d точек: годных %d, вода %d, круто %d, биом %d, "
                      "пещера %d, постройка %d, провал %d, логово %d",
                      total,
                      counts[(u32)world::SpawnReject::Ok],
                      counts[(u32)world::SpawnReject::UnderWater],
                      counts[(u32)world::SpawnReject::Steep],
                      counts[(u32)world::SpawnReject::BadBiome],
                      counts[(u32)world::SpawnReject::Cave],
                      counts[(u32)world::SpawnReject::Structure],
                      counts[(u32)world::SpawnReject::Sinkhole],
                      counts[(u32)world::SpawnReject::Lair]);
        check(true, m);

        // Каждая причина обязана СРАБАТЫВАТЬ. Причина, которая не
        // встречается никогда, — это ветка, которой нет: её удалят
        // при первой же уборке, и никто не заметит разницы.
        check(counts[(u32)world::SpawnReject::UnderWater] > 0, "вода отсеивается");
        check(counts[(u32)world::SpawnReject::Steep] > 0, "обрывы отсеиваются");
        check(counts[(u32)world::SpawnReject::BadBiome] > 0, "дурные биомы отсеиваются");
        check(counts[(u32)world::SpawnReject::Cave] > 0, "пустота под ногами отсеивается");
        check(counts[(u32)world::SpawnReject::Structure] > 0, "постройки отсеиваются");
        check(counts[(u32)world::SpawnReject::Sinkhole] > 0, "провалы отсеиваются");
        check(counts[(u32)world::SpawnReject::Lair] > 0, "логова отсеиваются");
    }

    // ---- 4б. Про потолок мира спрашивать незачем ----
    //
    // Проверки «не под самым потолком» здесь нет намеренно: генератор
    // не строит гор выше сотни, а мир высотой в сто двадцать восемь.
    // Ветка, которая не срабатывает ни разу, — это не страховка, а
    // непроверенный код. Если рельеф когда-нибудь подрастёт, упадёт
    // эта проверка — и тогда страховку придётся писать по-настоящему.
    {
        i32 highest = 0;
        for (u64 sd : { 1ull, 0xC0FFEEull, 42ull }) {
            world::TerrainGenerator gen(sd);
            for (i32 z = -2000; z <= 2000; z += 64)
                for (i32 x = -2000; x <= 2000; x += 64)
                    highest = std::max(highest, gen.reliefHeight(x, z));
        }
        char m[140];
        std::snprintf(m, sizeof(m),
                      "самая высокая гора — %d, потолок мира — %d",
                      highest, (i32)world::CHUNK_SIZE_Y);
        check(true, m);
        check(highest + 2 < world::CHUNK_SIZE_Y,
              "голова игрока помещается на любой вершине");
    }

    // ---- 5. Точка не висит в воздухе и не утоплена в земле ----
    //
    // Самое обидное: точка «годная», а игрок появляется по пояс в
    // камне или падает с высоты. Проверяем по настоящим вокселям
    // чанка, а не по высоте из генератора.
    {
        // Шесть миров, а не один: дерево на месте появления —
        // случайность, и на одном мире её можно не застать.
        i32 clean = 0, blockedSeen = 0, built = 0;
        for (u64 sd : { 0xC0FFEEull, 1ull, 42ull, 7ull, 0x5EED1ull, 99ull }) {
            world::TerrainGenerator gen(sd);
            world::SpawnVoxelProbe probe(gen, sd);
            const glm::vec3 p = world::spawnPositionOrFallback(
                gen, sd, 0, 0,
                [&probe](i32 wx, i32 wy, i32 wz) {
                    return probe.standable(wx, wy, wz);
                });
            built += (i32)probe.chunksBuilt();

            const i32 bx = (i32)std::floor(p.x), bz = (i32)std::floor(p.z);
            const i32 by = (i32)std::floor(p.y);

            world::Chunk ch;
            ch.coord = { bx >> 5, 0, bz >> 5 };
            std::vector<world::TerrainGenerator::Column> cols;
            world::computeChunkColumns(gen, ch.coord.x, ch.coord.z, cols);
            world::generateChunkVoxels(ch, gen, cols.data(), sd);

            const i32 lx = bx & 31, lz = bz & 31;
            const bool floor  = world::blocks().get(ch.at(lx, by - 1, lz)).isSolid;
            const bool feet   = !world::blocks().get(ch.at(lx, by,     lz)).isSolid;
            const bool head   = !world::blocks().get(ch.at(lx, by + 1, lz)).isSolid;
            if (floor && feet && head) ++clean;
            else {
                char m[160];
                std::snprintf(m, sizeof(m),
                              "сид %llu: пол %d, ноги %s, голова %s",
                              (unsigned long long)sd, (int)floor,
                              world::blocks().get(ch.at(lx, by, lz)).name,
                              world::blocks().get(ch.at(lx, by + 1, lz)).name);
                check(false, m);
            }

            // Сколько точек отвергла именно проверка вокселями.
            world::SpawnVoxelProbe p2(gen, sd);
            const world::SpawnSearch s2 = world::findSpawn(
                gen, sd, 0, 0, world::SPAWN_HALF_EXTENT,
                [&p2](i32 wx, i32 wy, i32 wz) { return p2.standable(wx, wy, wz); });
            blockedSeen += s2.rejected[(u32)world::SpawnReject::Blocked];
        }
        char m[180];
        std::snprintf(m, sizeof(m),
                      "чистых мест %d из 6; точек отвергнуто по вокселям %d; "
                      "чанков построено %d",
                      clean, blockedSeen, built);
        check(true, m);
        check(clean == 6, "во всех шести мирах на месте появления пусто");

        // Проверка обязана СРАБАТЫВАТЬ: если она не отвергает точку
        // в стволе, то её как будто и нет. Деревья теперь занимают по
        // одному столбцу, и перебор натыкается на них редко, — поэтому
        // ставим пробу прямо в ствол.
        {
            constexpr u64 SD = 0xF04E57ull;
            world::TerrainGenerator g(SD);
            world::SpawnVoxelProbe pr(g, SD);
            std::vector<world::TerrainGenerator::Column> cc;
            bool tried = false, rejected = false;
            for (i32 cx = 0; cx < 40 && !tried; ++cx) {
                world::Chunk ch;
                ch.coord = { cx, 0, 3 };
                world::computeChunkColumns(g, cx, 3, cc);
                world::generateChunkVoxels(ch, g, cc.data(), SD);
                for (const auto& f : ch.flora) {
                    if (!world::floraIsTree(f.kind)) continue;
                    tried = true;
                    rejected = !pr.standable(cx * 32 + f.lx, f.y, 3 * 32 + f.lz);
                    break;
                }
            }
            check(tried, "дерево для пробы нашлось");
            check(rejected, "и точку в стволе дерева она отсеивает");
        }
        (void)blockedSeen;

        // И стоить она обязана недорого: чанк весит четверть
        // мегабайта, и строить их десятками ради одного места было бы
        // хуже, чем появиться в кроне.
        check(built <= 24, "а чанков на это уходят единицы");
    }
}

// ------------------------------------------------------------
void testWeatherCyclonesAndSeasons() {
    group("погода: циклоны, тучи, осадки, радуга");

    world::blocks();
    constexpr u64 SEED = 0xC0FFEEull;
    world::TerrainGenerator gen(SEED);
    world::WeatherField field(SEED);

    // ---- 1. Погода выводится, а не хранится ----
    //
    // Один и тот же вопрос обязан давать один и тот же ответ: иначе
    // погоду пришлось бы сохранять вместе с миром, восстанавливать
    // при загрузке и догонять после паузы.
    {
        const f64 t = 1200.0 * 3.7;
        const auto a = field.at(gen, 120, -340, t);
        const auto b = field.at(gen, 120, -340, t);
        check(a.cloud == b.cloud && a.precip == b.precip &&
              a.pressure == b.pressure && a.sky == b.sky,
              "два одинаковых вопроса — один ответ");

        world::WeatherField same(SEED);
        const auto c = same.at(gen, 120, -340, t);
        check(c.cloud == a.cloud && c.precip == a.precip,
              "и у другого поля с тем же зерном — тот же");

        world::WeatherField other(SEED ^ 0x9999ull);
        i32 differ = 0;
        for (i32 k = 0; k < 40; ++k) {
            const f64 tk = 1200.0 * (f64)k * 0.5;
            if (std::fabs(other.at(gen, 120, -340, tk).cloud -
                          field.at(gen, 120, -340, tk).cloud) > 0.02f) ++differ;
        }
        check(differ > 25, "а в другом мире погода своя");
    }

    // ---- 2. Циклоны рождаются, крепнут, слабеют и уходят ----
    //
    // Без этого «циклон» — просто множитель дождя: он включается и
    // выключается, и назвать его циклоном не за что.
    {
        i32 seen = 0, moved = 0, tooOld = 0;
        f32 maxStrength = 0.f, minRadius = 1e9f, maxRadius = 0.f;
        for (f64 t = 0; t < 1200.0 * 30; t += 300.0) {
            world::Cyclone c[world::CYCLONE_MAX_NEAR];
            const u32 n = field.cyclonesNear(t, 0, 0, c, world::CYCLONE_MAX_NEAR);
            for (u32 i = 0; i < n; ++i) {
                ++seen;
                maxStrength = std::max(maxStrength, c[i].strength);
                minRadius = std::min(minRadius, c[i].radius);
                maxRadius = std::max(maxRadius, c[i].radius);
                if (c[i].age < 0.f || c[i].age > 1.f) ++tooOld;
                const f32 sp = std::sqrt(c[i].drift.x * c[i].drift.x +
                                         c[i].drift.y * c[i].drift.y);
                if (sp > 0.01f) ++moved;
            }
        }
        char m[160];
        std::snprintf(m, sizeof(m), "циклонов над одной точкой за 30 дней: %d", seen);
        check(seen > 30, m);
        check(tooOld == 0, "и ни один не живёт дольше отмеренного");
        check(moved == seen, "и каждый куда-то едет, а не висит");
        check(maxStrength > 0.7f, "самые глубокие доходят до полной силы");

        // Циклон обязан РОЖДАТЬСЯ и УХОДИТЬ, а не появляться сразу в
        // полной силе: иначе дождь включается рубильником, и за
        // минуту небо переворачивается.
        {
            f32 atBirth = 1.f, atPeak = 0.f, atDeath = 1.f;
            i32 looked = 0;
            for (f64 t = 0; t < 1200.0 * 60; t += 60.0) {
                world::Cyclone cc[world::CYCLONE_MAX_NEAR];
                const u32 k = field.cyclonesNear(t, 0, 0, cc, world::CYCLONE_MAX_NEAR);
                for (u32 i = 0; i < k; ++i) {
                    ++looked;
                    if (cc[i].age < 0.06f) atBirth = std::min(atBirth, cc[i].strength);
                    if (cc[i].age > 0.40f && cc[i].age < 0.60f)
                        atPeak = std::max(atPeak, cc[i].strength);
                    if (cc[i].age > 0.96f) atDeath = std::min(atDeath, cc[i].strength);
                }
            }
            char e[160];
            std::snprintf(e, sizeof(e),
                          "сила циклона: при рождении %.2f, в разгар %.2f, "
                          "на излёте %.2f (%d замеров)",
                          (double)atBirth, (double)atPeak, (double)atDeath, looked);
            check(true, e);
            check(atBirth < 0.25f, "рождается слабым");
            check(atPeak  > 0.70f, "в разгар доходит до полной силы");
            check(atDeath < 0.25f, "и уходит, слабея, а не обрывается");
        }
        std::snprintf(m, sizeof(m), "радиус от %.0f до %.0f блоков",
                      (double)minRadius, (double)maxRadius);
        check(true, m);
        check(minRadius > 1000.f && maxRadius < 6000.f,
              "и размер у них соразмерен миру");

        // Один и тот же циклон обязан ДВИГАТЬСЯ: сравниваем ближайший
        // к нам через час.
        auto nearest = [&](f64 t) {
            world::Cyclone c[world::CYCLONE_MAX_NEAR];
            const u32 n = field.cyclonesNear(t, 0, 0, c, world::CYCLONE_MAX_NEAR);
            f32 best = 1e9f; glm::vec2 at{0.f}; bool any = false;
            for (u32 i = 0; i < n; ++i) {
                const f32 d = glm::length(c[i].center);
                if (d < best) { best = d; at = c[i].center; any = true; }
            }
            return std::make_pair(any, at);
        };
        i32 shifts = 0, looks = 0;
        for (f64 t = 0; t < 1200.0 * 20; t += 1200.0) {
            const auto a = nearest(t), b = nearest(t + 600.0);
            if (!a.first || !b.first) continue;
            ++looks;
            if (glm::length(a.second - b.second) > 50.f) ++shifts;
        }
        check(looks > 5 && shifts > looks / 2,
              "за десять минут циклоны заметно смещаются");
    }

    // ---- 3. Погода — местная ----
    //
    // Погода, одинаковая на всей карте, — это не погода, а переменная.
    // С холма должно быть видно, что за рекой ещё светит солнце.
    {
        i32 differ = 0, same = 0;
        for (f64 t = 0; t < 1200.0 * 10; t += 600.0) {
            const auto a = field.at(gen, 0, 0, t);
            const auto b = field.at(gen, 30000, 0, t);
            if (std::fabs(a.cloud - b.cloud) > 0.15f) ++differ;
            const auto c = field.at(gen, 40, 0, t);
            if (std::fabs(a.cloud - c.cloud) < 0.02f) ++same;
        }
        check(differ > 5, "в тридцати тысячах блоков погода другая");
        check(same > 15, "а в сорока — та же самая");
    }

    // ---- 4. Меняется медленно ----
    //
    // «В своё время, но не слишком часто»: погода, мигающая раз в
    // минуту, — это мигание, а не погода.
    {
        f32 worstMinute = 0.f, worstHour = 0.f;
        for (f64 t = 0; t < 1200.0 * 20; t += 60.0) {
            const f32 a = field.at(gen, 0, 0, t).cloud;
            worstMinute = std::max(worstMinute,
                                   std::fabs(field.at(gen, 0, 0, t + 60.0).cloud - a));
            worstHour = std::max(worstHour,
                                 std::fabs(field.at(gen, 0, 0, t + 3600.0).cloud - a));
        }
        char m[160];
        std::snprintf(m, sizeof(m),
                      "за минуту облачность меняется не больше чем на %.2f, "
                      "за час — на %.2f",
                      (double)worstMinute, (double)worstHour);
        check(true, m);
        // Пятая часть шкалы за минуту — и это ХУДШАЯ минута за
        // двадцать дней: от ясного неба до пасмурного при таком
        // темпе всё равно пять минут.
        check(worstMinute < 0.20f, "за минуту небо не переворачивается");
        check(worstHour > 0.35f, "но за час погода всё же меняется");
    }

    // ---- 5. Все состояния бывают, и в разумных долях ----
    {
        long hist[(u32)world::Sky::Count] = {};
        long n = 0, heavy = 0;
        for (i32 px = -200000; px <= 200000; px += 40000)
            for (i32 pz = -80000; pz <= 80000; pz += 40000)
                for (f64 t = 0; t < 1200.0 * 12; t += 60.0) {
                    const auto s = field.at(gen, px, pz, t);
                    hist[(u32)s.sky]++; ++n;
                    if (s.precip > 0.5f) ++heavy;
                }
        char m[240];
        std::snprintf(m, sizeof(m),
                      "из %ld: ясно %.0f%%, перем %.0f%%, облачно %.0f%%, "
                      "пасмурно %.0f%%, дождь %.0f%%, снег %.1f%%, шторм %.1f%%",
                      n,
                      100.0 * (double)hist[0] / (double)n,
                      100.0 * (double)hist[1] / (double)n,
                      100.0 * (double)hist[2] / (double)n,
                      100.0 * (double)hist[3] / (double)n,
                      100.0 * (double)hist[4] / (double)n,
                      100.0 * (double)hist[5] / (double)n,
                      100.0 * (double)hist[6] / (double)n);
        check(true, m);
        for (u32 i = 0; i < (u32)world::Sky::Count; ++i) {
            char w[96];
            std::snprintf(w, sizeof(w), "состояние «%s» в мире бывает",
                          world::skyName((world::Sky)i));
            check(hist[i] > 0, w);
        }
        // Ясная погода обязана быть самой частой: игра про то, чтобы
        // ходить по миру, а не пережидать дождь.
        for (u32 i = 1; i < (u32)world::Sky::Count; ++i)
            if (hist[i] >= hist[0]) {
                check(false, "ясная погода — самая частая");
                break;
            }
        check(hist[0] * 100 > n * 25, "и занимает не меньше четверти времени");
        check(heavy * 100 < n * 15, "а сильный дождь — редкость");
    }

    // ---- 6. Снег идёт там, где холодно, и только там ----
    {
        i32 snowyCold = 0, coldPlaces = 0;
        i32 warmPlaces = 0, snowyWarm = 0;
        i32 snowy = 0, total = 0;
        f64 tempSnowy = 0.0, tempDry = 0.0;

        // Сетка, а не линия: вдоль одной прямой жаркие биомы могут и
        // не попасться вовсе.
        //
        // Шаг НЕ круглый, и это важнее, чем кажется. Шум обращается в
        // ноль в узлах своей решётки, и обход с шагом, кратным её
        // периоду, попадает в узлы каждый раз: климат выходит ровно
        // нулевым на всей карте, пустынь и тундр «не находится», а
        // виновата при этом выборка, а не мир. На шаге 5000 эта
        // проверка показывала мир без единой пустыни; на 2111 —
        // пустыни 1.2%, тундры 4.9%.
        //
        // Колонка — природная: климат мира на сотни тысяч блоков не
        // зависит от построек, а правленая колонка в каждой точке
        // строила бы гидросеть округи ради площадки деревни (earthworks)
        // — семьдесят тысяч плиток, часы прогона.
        for (i32 px = -400000; px <= 400000; px += 2111)
        for (i32 pz = -200000; pz <= 200000; pz += 2111) {
            const auto col = gen.naturalColumn(px, pz);
            const bool sn = world::WeatherField::snowsAt(col);
            const world::BiomeId b = col.climate.biome;
            ++total;
            if (sn) { ++snowy; tempSnowy += col.climate.temperature; }
            else tempDry += col.climate.temperature;

            if (b == world::Tundra || b == world::Taiga) {
                ++coldPlaces; if (sn) ++snowyCold;
            }
            if (b == world::Desert || b == world::Savanna || b == world::Volcanic) {
                ++warmPlaces; if (sn) ++snowyWarm;
            }
        }
        char m[200];
        std::snprintf(m, sizeof(m),
                      "из %d мест снежных %d (%.1f%%); холодных биомов %d, "
                      "снежных среди них %d; жарких %d, снежных среди них %d",
                      total, snowy, 100.0 * snowy / total,
                      coldPlaces, snowyCold, warmPlaces, snowyWarm);
        check(true, m);

        check(coldPlaces * 100 > total * 5, "холодных биомов в мире хватает");
        check(snowyCold * 4 > coldPlaces * 3, "в тундре и тайге идёт снег");
        check(snowyWarm == 0, "а в пустыне, саванне и на вулкане — никогда");

        // Снег — не везде и не нигде: и то и другое означало бы, что
        // правило ни на что не смотрит.
        check(snowy * 100 > total * 3,  "снежные места в мире есть");
        check(snowy * 100 < total * 65, "но не весь мир");

        // И снежные места ДЕЙСТВИТЕЛЬНО холоднее остальных — по тому
        // самому числу, по которому биом решает, тундра он или тайга.
        const f64 avgSnowy = tempSnowy / (f64)std::max(1, snowy);
        const f64 avgDry   = tempDry / (f64)std::max(1, total - snowy);
        std::snprintf(m, sizeof(m),
                      "средняя температура: где снег %.2f, где нет %.2f",
                      avgSnowy, avgDry);
        check(true, m);
        check(avgSnowy < avgDry - 0.2, "где идёт снег — там и холоднее");
    }

    // ---- 7. Радуга: после дождя, на низком солнце ----
    {
        i32 moments = 0, badSun = 0, inSnow = 0, inDownpour = 0;
        i32 brightUnderClouds = 0;
        f32 best = 0.f;
        for (i32 px = -100000; px <= 100000; px += 20000)
            for (f64 t = 0; t < 1200.0 * 10; t += 30.0) {
                const f64 tod = std::fmod(t / 1200.0, 1.0);
                const f32 elev = (f32)(-std::cos(tod * 6.283185307));
                const f32 rb = field.rainbowAt(gen, px, 0, t, elev);
                if (rb <= 0.05f) continue;
                ++moments;
                best = std::max(best, rb);
                if (elev <= 0.f || elev > 0.55f) ++badSun;
                const auto s = field.at(gen, px, 0, t);
                if (s.snow) ++inSnow;
                if (s.precip > 0.6f) ++inDownpour;
                // Дождь кончился, солнце низко — и всё равно сплошная
                // туча: радуги в такой момент быть не должно, и
                // проверять это нужно, потому что сами по себе эти
                // моменты частые — две трети всех подходящих.
                if (rb > 0.40f && s.cloud > 0.80f) ++brightUnderClouds;
            }
        char m[160];
        std::snprintf(m, sizeof(m), "радуга встретилась %d раз, ярчайшая %.2f",
                      moments, (double)best);
        check(true, m);
        check(moments > 0, "радуга в мире бывает");
        check(badSun == 0, "и только когда солнце низко");
        check(inSnow == 0, "и никогда по снегу");
        check(inDownpour == 0, "и никогда в ливень");
        check(brightUnderClouds == 0,
              "и яркой — только когда небо расчистилось");

        // Ночью её нет вовсе — ни при каком дожде.
        i32 atNight = 0;
        for (f64 t = 0; t < 1200.0 * 10; t += 30.0) {
            const f64 tod = std::fmod(t / 1200.0, 1.0);
            if (tod > 0.1 && tod < 0.9) continue;      // только глухая ночь
            const f32 elev = (f32)(-std::cos(tod * 6.283185307));
            if (field.rainbowAt(gen, 0, 0, t, elev) > 0.01f) ++atNight;
        }
        check(atNight == 0, "и ночью её не бывает");
    }

    // ---- 8. Сглаживание: шаг в сторону не переключает снег ----
    {
        world::Weather w;
        w.init(SEED);
        const glm::vec3 pos{ 0.f, 40.f, 0.f };
        w.snap(gen, pos, 1200.0 * 4);
        const f32 c0 = w.cloud();

        // Мгновенный скачок поля не даёт скачка на экране.
        w.update(gen, glm::vec3{ 300000.f, 40.f, 0.f }, 1200.0 * 4 + 0.02, 0.3f, 0.02f);
        check(std::fabs(w.cloud() - c0) < 0.05f,
              "за один кадр облачность не прыгает");

        // А за полминуты — догоняет.
        for (i32 i = 0; i < 1500; ++i)
            w.update(gen, glm::vec3{ 300000.f, 40.f, 0.f },
                     1200.0 * 4 + 0.02 * (f64)i, 0.3f, 0.02f);
        const f32 target = field.at(gen, 300000, 0, 1200.0 * 4 + 30.0).cloud;
        char m[140];
        std::snprintf(m, sizeof(m), "за полминуты догнала: %.2f против %.2f",
                      (double)w.cloud(), (double)target);
        check(true, m);
        check(std::fabs(w.cloud() - target) < 0.2f, "но догоняет за полминуты");

        // Тучи гасят свет — по этому пасмурность и узнают.
        //
        // Спрашиваем то, что ДОЕЗЖАЕТ до шейдера, а не отдельную
        // функцию рядом. Здесь стояла проверка Weather::lightScale()
        // — числа, которое считалось правильно и не читалось никем:
        // свет под тучами гасит render::Camera, у себя и по-своему.
        // Проверка держала мёртвый код живым, а настоящий путь не
        // трогала вовсе.
        {
            render::Camera cam;
            cam.setSunDir(glm::vec3(0.2f, 0.9f, 0.3f));
            cam.setSky(glm::vec3(0.45f, 0.65f, 0.95f), 1.f, 0.5f);

            cam.setWeather(0.f, 0.f, 0.f, 0.f, glm::vec2(0.f));
            const f32 clear = cam.toUbo(0.f).sunLight.w;
            cam.setWeather(1.f, 0.6f, 0.f, 0.f, glm::vec2(0.f));
            const f32 overcast = cam.toUbo(0.f).sunLight.w;

            std::snprintf(m, sizeof(m), "солнце: ясно %.2f, пасмурно %.2f",
                          (double)clear, (double)overcast);
            check(true, m);
            check(overcast < clear * 0.5f, "тучи гасят солнце больше чем вдвое");
            check(overcast > 0.f, "но не до ночи: тень слабеет, свет остаётся");
        }
    }

    // ---- 9. Ветер в циклоне закручен ----
    //
    // По этому циклон и узнают с земли: ветер не просто дует от
    // середины, он идёт ВОКРУГ неё, и пока середина проходит мимо,
    // он поворачивает.
    //
    // Смотрим только туда, где циклон ОДИН. Там, где их несколько,
    // ветры складываются, и «вокруг чьей середины» — вопрос без
    // ответа.
    {
        f64 sumTangent = 0.0, sumRadial = 0.0;
        i32 n = 0;
        f64 innerWind = 0.0, outerWind = 0.0;
        i32 weighed = 0;
        for (f64 t = 0; t < 1200.0 * 60 && n < 400; t += 600.0) {
            world::Cyclone c[world::CYCLONE_MAX_NEAR];
            const u32 k = field.cyclonesNear(t, 0, 0, c, world::CYCLONE_MAX_NEAR);
            for (u32 i = 0; i < k; ++i) {
                if (c[i].strength < 0.6f) continue;

                // Заодно: у середины ветер сильнее, чем за краем.
                // Мерим по самому циклону, не требуя одиночества, —
                // иначе на редких совпадениях мерить оказалось бы
                // нечего вовсе.
                innerWind += glm::length(field.at(gen,
                    (i32)c[i].center.x + 100, (i32)c[i].center.y, t).wind);
                outerWind += glm::length(field.at(gen,
                    (i32)(c[i].center.x + c[i].radius * 4.f),
                    (i32)c[i].center.y, t).wind);
                ++weighed;

                for (i32 a = 0; a < 8; ++a) {
                    const f32 ang = (f32)a * 0.7853981f;
                    const i32 x = (i32)(c[i].center.x + std::cos(ang) * c[i].radius * 0.5f);
                    const i32 z = (i32)(c[i].center.y + std::sin(ang) * c[i].radius * 0.5f);

                    world::Cyclone here[world::CYCLONE_MAX_NEAR];
                    if (field.cyclonesNear(t, x, z, here, world::CYCLONE_MAX_NEAR) != 1)
                        continue;

                    const glm::vec2 w = field.at(gen, x, z, t).wind;
                    if (glm::length(w) < 0.01f) continue;
                    const glm::vec2 rad = glm::normalize(
                        glm::vec2{ (f32)x - c[i].center.x, (f32)z - c[i].center.y });
                    const glm::vec2 tan{ -rad.y, rad.x };
                    const glm::vec2 wn = glm::normalize(w);
                    sumRadial  += std::fabs(glm::dot(rad, wn));
                    sumTangent += std::fabs(glm::dot(tan, wn));
                    ++n;

                }
            }
        }
        char m[180];
        std::snprintf(m, sizeof(m),
                      "в одиночном циклоне ветер поперёк радиуса на %.2f, "
                      "вдоль — на %.2f (%d замеров)",
                      n ? sumTangent / n : 0.0, n ? sumRadial / n : 0.0, n);
        check(true, m);
        check(n > 50, "одиночных циклонов для замера хватило");
        check(n > 0 && sumTangent / n > 0.70,
              "ветер идёт ВОКРУГ середины");
        check(n > 0 && sumRadial / n < 0.60,
              "а не от неё и не к ней");
        char w[160];
        std::snprintf(w, sizeof(w),
                      "ветер у середины %.1f, за краем %.1f (%d циклонов)",
                      weighed ? innerWind / weighed : 0.0,
                      weighed ? outerWind / weighed : 0.0, weighed);
        check(true, w);
        check(weighed > 10 && innerWind > outerWind * 2.0,
              "и у середины он вдвое сильнее, чем вдали от неё");
    }
}

// ------------------------------------------------------------
void testRainAndSnowParticles() {
    group("осадки: капли падают, снег кружит, под крышей сухо");

    world::blocks();
    items::items();

    // ---- 1. Сколько частиц при какой погоде ----
    {
        check(world::Precipitation::targetCount(0.f, 0.f) == 0,
              "в ясную погоду частиц нет вовсе");
        const u32 light = world::Precipitation::targetCount(0.25f, 0.f);
        const u32 heavy = world::Precipitation::targetCount(1.0f, 0.f);
        check(light > 0 && light < heavy, "морось реже ливня");
        check(heavy <= world::Precipitation::MAX_DROPS, "и потолок не пробит");

        // Снежинка крупная и падает медленно: при том же числе её в
        // воздухе видно куда больше, поэтому их берётся меньше.
        const u32 snow = world::Precipitation::targetCount(1.0f, 1.0f);
        check(snow > 0 && snow < heavy, "снега в воздухе меньше, чем дождя");
    }

    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    {
        constexpr u64 SEED = 0x5A17Fu;
        world::ChunkManager mgr(SEED, 2);
        bool ready = loadUntilReady(mgr, { 8.f, 70.f, 8.f }, 8, 8);
        check(ready, "мир построен");
        if (!ready) { jobs::gJobs.stop(); return; }

        // Земля — по вокселям, а не по высоте генератора: река
        // врезает долину, и там генератор отвечает выше настоящей
        // земли. Глаз, поставленный на ту высоту, висел бы над склоном.
        i32 ground = mgr.generator().reliefHeight(8, 8);
        while (ground > 1 && !world::blocks().isSolid(mgr.getVoxel(8, ground - 1, 8)))
            --ground;
        const glm::vec3 eye{ 8.5f, (f32)ground + 1.6f, 8.5f };

        // ---- 2. Дождь идёт: частицы появляются и падают ----
        {
            world::Precipitation p;
            for (i32 i = 0; i < 40; ++i)
                p.update(mgr, eye, 1.f, 0.f, glm::vec2{ 0.f }, 1.f / 60.f);

            const u32 want = world::Precipitation::targetCount(1.f, 0.f);
            char m[140];
            std::snprintf(m, sizeof(m), "живых капель %u при цели %u",
                          p.liveCount(), want);
            check(true, m);
            check(p.liveCount() * 10 > want * 7,
                  "за сорок кадров небо наполнилось каплями");

            // Все живые — в круге вокруг игрока и выше земли.
            i32 outside = 0, underground = 0;
            for (const auto& d : p.drops()) {
                if (!d.alive) continue;
                const f32 dx = d.pos.x - eye.x, dz = d.pos.z - eye.z;
                if (dx * dx + dz * dz >
                    (world::Precipitation::RADIUS * 1.6f) *
                    (world::Precipitation::RADIUS * 1.6f)) ++outside;
                if (d.pos.y < d.killY - 0.001f) ++underground;
            }
            check(outside == 0, "и все они рядом с игроком");
            check(underground == 0, "и ни одна не ушла под землю");

            // Падают ВНИЗ.
            //
            // Каждая капля в отдельности, а не средняя высота: средняя
            // зависит от рельефа. В речной долине капли чаще гибнут о
            // склоны и рождаются заново выше, и среднее за кадр может
            // подрасти, хотя падает каждая. Смотрим только на те, что
            // за кадр погибнуть не могут: до земли и до нижней границы
            // им дальше блока.
            std::vector<std::pair<usize, f32>> falling;
            for (usize i = 0; i < p.drops().size(); ++i) {
                const auto& d = p.drops()[i];
                if (!d.alive) continue;
                if (d.pos.y - d.killY > 1.f &&
                    d.pos.y - (eye.y - world::Precipitation::FALL_DEPTH) > 1.f)
                    falling.push_back({ i, d.pos.y });
            }
            p.update(mgr, eye, 1.f, 0.f, glm::vec2{ 0.f }, 1.f / 60.f);
            i32 down = 0;
            for (const auto& [i, y] : falling)
                if (p.drops()[i].alive && p.drops()[i].pos.y < y) ++down;
            check(!falling.empty() && down == (i32)falling.size(),
                  "и за кадр опускаются");
        }

        // ---- 3. Снег падает медленнее дождя ----
        {
            world::Precipitation rain, snow;
            for (i32 i = 0; i < 30; ++i) {
                rain.update(mgr, eye, 1.f, 0.f, glm::vec2{ 0.f }, 1.f / 60.f);
                snow.update(mgr, eye, 1.f, 1.f, glm::vec2{ 0.f }, 1.f / 60.f);
            }
            f32 rv = 0.f, sv = 0.f; i32 rn = 0, sn = 0;
            for (const auto& d : rain.drops()) if (d.alive) { rv += -d.vel.y; ++rn; }
            for (const auto& d : snow.drops()) if (d.alive) { sv += -d.vel.y; ++sn; }
            char m[140];
            std::snprintf(m, sizeof(m), "капля падает со скоростью %.1f, снежинка — %.1f",
                          rn ? (double)(rv / rn) : 0.0, sn ? (double)(sv / sn) : 0.0);
            check(true, m);
            check(rn > 0 && sn > 0 && rv / rn > (sv / sn) * 4.f,
                  "снег падает в разы медленнее дождя");
        }

        // ---- 4. Ветер сносит ----
        {
            world::Precipitation calm, windy;
            const glm::vec2 wind{ 20.f, 0.f };
            for (i32 i = 0; i < 30; ++i) {
                calm.update(mgr, eye, 1.f, 1.f, glm::vec2{ 0.f }, 1.f / 60.f);
                windy.update(mgr, eye, 1.f, 1.f, wind, 1.f / 60.f);
            }
            f32 cx = 0.f, wx = 0.f; i32 cn = 0, wn = 0;
            for (const auto& d : calm.drops())  if (d.alive) { cx += d.pos.x - eye.x; ++cn; }
            for (const auto& d : windy.drops()) if (d.alive) { wx += d.pos.x - eye.x; ++wn; }
            check(cn > 0 && wn > 0 && wx / wn > cx / cn + 0.5f,
                  "по ветру снег сносит в сторону");
        }

        // ---- 5. Под крышей сухо ----
        //
        // Это единственное, ради чего вообще считается высота, на
        // которой капля кончается. Дождь, идущий сквозь крышу, —
        // первое, что замечают в доме.
        {
            const i32 roofY = ground + 6;
            for (i32 dx = -6; dx <= 6; ++dx)
                for (i32 dz = -6; dz <= 6; ++dz)
                    mgr.setVoxel(8 + dx, roofY, 8 + dz, world::STONE);

            world::Precipitation p;
            const glm::vec3 inside{ 8.5f, (f32)ground + 1.6f, 8.5f };
            for (i32 i = 0; i < 90; ++i)
                p.update(mgr, inside, 1.f, 0.f, glm::vec2{ 0.f }, 1.f / 60.f);

            i32 under = 0, above = 0;
            for (const auto& d : p.drops()) {
                if (!d.alive) continue;
                const f32 dx = d.pos.x - inside.x, dz = d.pos.z - inside.z;
                const bool overHouse = std::fabs(dx) <= 6.f && std::fabs(dz) <= 6.f;
                if (!overHouse) continue;
                if (d.pos.y < (f32)roofY) ++under; else ++above;
            }
            char m[140];
            std::snprintf(m, sizeof(m),
                          "над крышей капель %d, под крышей %d", above, under);
            check(true, m);
            check(above > 0, "над крышей дождь идёт");
            check(under == 0, "а под крышей — ни капли");

            // Крышу убираем: дальше она мешает.
            for (i32 dx = -6; dx <= 6; ++dx)
                for (i32 dz = -6; dz <= 6; ++dz)
                    mgr.setVoxel(8 + dx, roofY, 8 + dz, world::AIR);
        }

        // ---- 6. Под каменным сводом осадков нет ----
        //
        // Своду даётся запас шире, чем радиус, в котором рождаются
        // капли: иначе «под землёй» означало бы лишь «над игроком
        // камень», а соседняя колонка в трёх шагах могла быть
        // открыта небу — и дождь шёл бы честно, просто не там.
        {
            const i32 ceil = ground + 4;
            const i32 span = (i32)world::Precipitation::RADIUS + 6;
            for (i32 dx = -span; dx <= span; ++dx)
                for (i32 dz = -span; dz <= span; ++dz)
                    mgr.setVoxel(8 + dx, ceil, 8 + dz, world::STONE);

            world::Precipitation p;
            const glm::vec3 under{ 8.5f, (f32)ground + 1.6f, 8.5f };
            for (i32 i = 0; i < 60; ++i)
                p.update(mgr, under, 1.f, 0.f, glm::vec2{ 0.f }, 1.f / 60.f);
            // Считаем только то, что НИЖЕ свода. Выше него небо
            // открыто, и дождь там идёт по праву — он стучит по
            // своду сверху, а не капает под ним.
            i32 below = 0, above = 0;
            for (const auto& d : p.drops()) {
                if (!d.alive) continue;
                if (d.pos.y < (f32)ceil) ++below; else ++above;
            }
            char m[140];
            std::snprintf(m, sizeof(m),
                          "над сводом капель %d, под сводом %d", above, below);
            check(true, m);
            check(above > 0, "по своду дождь стучит");
            check(below == 0, "а под ним не капает ни разу");

            for (i32 dx = -span; dx <= span; ++dx)
                for (i32 dz = -span; dz <= span; ++dz)
                    mgr.setVoxel(8 + dx, ceil, 8 + dz, world::AIR);
        }

        // ---- 6b. На воду капля ложится, а не идёт до дна ----
        //
        // Вода не твёрдая, и капли пролетали её насквозь. Пока
        // полупрозрачное рисовалось до воды, вода их хотя бы
        // тонировала; теперь свечение идёт после воды, и дождь под
        // гладью был бы виден как над сушей.
        {
            const i32 surf = ground + 2;
            const i32 span = (i32)world::Precipitation::RADIUS + 6;
            for (i32 dx = -span; dx <= span; ++dx)
                for (i32 dz = -span; dz <= span; ++dz)
                    mgr.setVoxel(8 + dx, surf, 8 + dz, world::WATER);

            world::Precipitation p;
            const glm::vec3 above{ 8.5f, (f32)surf + 2.6f, 8.5f };
            for (i32 i = 0; i < 60; ++i)
                p.update(mgr, above, 1.f, 0.f, glm::vec2{ 0.f }, 1.f / 60.f);
            i32 under = 0, over = 0;
            for (const auto& d : p.drops()) {
                if (!d.alive) continue;
                if (d.pos.y < (f32)(surf + 1) - 0.001f) ++under; else ++over;
            }
            check(over > 0, "над водой дождь идёт");
            check(under == 0, "и кончается на глади, а не на дне");

            for (i32 dx = -span; dx <= span; ++dx)
                for (i32 dz = -span; dz <= span; ++dz)
                    mgr.setVoxel(8 + dx, surf, 8 + dz, world::AIR);
        }

        // ---- 7. Ясная погода гасит всё разом ----
        {
            world::Precipitation p;
            for (i32 i = 0; i < 40; ++i)
                p.update(mgr, eye, 1.f, 0.f, glm::vec2{ 0.f }, 1.f / 60.f);
            check(p.liveCount() > 0, "дождь шёл");
            p.update(mgr, eye, 0.f, 0.f, glm::vec2{ 0.f }, 1.f / 60.f);
            check(p.liveCount() == 0, "и кончился весь сразу");
        }

        // ---- 8. Инстансы: капля летит вдоль своего падения ----
        {
            world::Precipitation p;
            for (i32 i = 0; i < 40; ++i)
                p.update(mgr, eye, 1.f, 0.f, glm::vec2{ 0.f }, 1.f / 60.f);

            // Глаз для инстансов — далеко вверху: у самого глаза капли
            // гаснут, а здесь проверяется, что вдали не пропала ни одна.
            const glm::vec3 far = eye + glm::vec3(0.f, 500.f, 0.f);
            std::vector<render::BoxInstance> inst;
            render::precipInstances(p, 0.f, far, inst);
            check(inst.size() == p.liveCount(),
                  "инстансов ровно столько, сколько живых капель");
            check(!inst.empty(), "и они есть");
            if (!inst.empty()) {
                // Капля вытянута: иначе дождь идёт кубиками.
                check(inst[0].size.z > inst[0].size.x * 5.f,
                      "капля вытянута вдоль полёта");

                // И повёрнута ВДОЛЬ скорости: местная ось Z обязана
                // смотреть туда же, куда капля летит.
                // Тот же поворот, что делает вершинный шейдер.
                const glm::vec3 fwd = orient::qrot(inst[0].rot, glm::vec3(0, 0, 1));
                check(fwd.y < -0.9f, "и смотрит вниз, куда и падает");
            }

            std::vector<render::BoxInstance> snowInst;
            world::Precipitation s;
            for (i32 i = 0; i < 40; ++i)
                s.update(mgr, eye, 1.f, 1.f, glm::vec2{ 0.f }, 1.f / 60.f);
            render::precipInstances(s, 1.f, far, snowInst);
            check(!snowInst.empty(), "снежинки тоже становятся инстансами");
            if (!snowInst.empty() && !inst.empty()) {
                check(snowInst[0].size.x > inst[0].size.x * 2.f,
                      "снежинка крупнее капли");
                check(snowInst[0].size.z < snowInst[0].size.x * 2.f,
                      "и не вытянута: она не летит, а кружит");
            }

            // ---- 9. У самого глаза капля не рисуется, чуть дальше — гаснет ----
            //
            // Вытянутая полупрозрачная капля в ладони от камеры
            // закрывала полэкрана мутной полосой.
            const world::Drop* d0 = nullptr;
            for (const auto& d : p.drops())
                if (d.alive) { d0 = &d; break; }
            check(d0 != nullptr, "есть живая капля для проверки у глаза");
            if (d0) {
                const auto countNear = [&](const glm::vec3& at, f32 r) {
                    u32 n = 0;
                    for (const auto& d : p.drops())
                        if (d.alive && glm::length(d.pos - at) <= r) ++n;
                    return n;
                };
                std::vector<render::BoxInstance> nearInst;
                render::precipInstances(p, 0.f, d0->pos, nearInst);
                check(nearInst.size() ==
                          p.liveCount() - countNear(d0->pos, render::PRECIP_NEAR_HIDE),
                      "капля у самого глаза не рисуется, остальные — да");

                // Глаз на середине полосы угасания: альфа около половины.
                const f32 mid = 0.5f * (render::PRECIP_NEAR_HIDE +
                                        render::PRECIP_NEAR_FULL);
                const glm::vec3 at = d0->pos + glm::vec3(mid, 0.f, 0.f);
                render::precipInstances(p, 0.f, at, nearInst);
                u32 fullA = 0;
                for (const auto& i : inst) fullA = std::max(fullA, i.colorGpu >> 24);
                bool found = false;
                u32 midA = 0;
                for (const auto& i : nearInst)
                    if (glm::length(i.pos - d0->pos) < 1e-4f) {
                        found = true; midA = i.colorGpu >> 24;
                    }
                char m[120];
                std::snprintf(m, sizeof(m),
                              "на середине угасания альфа %u из %u", midA, fullA);
                check(found && fullA > 0 && midA * 10 > fullA * 3 &&
                          midA * 10 < fullA * 7, m);
            }
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
void testMountainsAndVolcanoes() {
    group("горы и вулканы: хребты, снеговая линия, жерло");
    // Обзоры по сотням тысяч колонок — по природной колонке
    // (naturalColumn): горы, вулканы и биомы — природа, а правленая
    // под постройки колонка в каждой точке искала бы площадки построек
    // округи с их гидросетью — часы прогона (earthworks.h).

    world::blocks();
    constexpr u64 SEED = 0xC0FFEEull;
    world::TerrainGenerator gen(SEED);

    // ---- 1. Горы и вулканы вообще есть ----
    //
    // Их не было. Гора требовала СОВПАДЕНИЯ трёх хвостов сразу —
    // высокого пика, низкой эрозии и высокого континента, — а три
    // колокола в своих хвостах не сходятся: на семидесяти тысячах
    // колонок не нашлось ни одной выше восьмидесяти двух.
    {
        long hist[world::BIOME_COUNT] = {};
        long n = 0;
        // Шаг не круглый: на кратном периоду решётки шума весь
        // климат выходит нулевым (см. проверку погоды).
        for (i32 x = -400000; x <= 400000; x += 2111)
            for (i32 z = -200000; z <= 200000; z += 2111) {
                hist[(u32)gen.naturalColumn(x, z).climate.biome]++;
                ++n;
            }
        char m[220];
        std::snprintf(m, sizeof(m),
                      "из %ld колонок: горы %.1f%%, вулканы %.2f%%, "
                      "океан %.0f%%, равнины %.0f%%, лес %.0f%%",
                      n,
                      100.0 * hist[world::Mountains] / n,
                      100.0 * hist[world::Volcanic] / n,
                      100.0 * hist[world::Ocean] / n,
                      100.0 * hist[world::Plains] / n,
                      100.0 * hist[world::Forest] / n);
        check(true, m);

        check(hist[world::Mountains] * 100 > n * 2,  "горы в мире есть");
        check(hist[world::Mountains] * 100 < n * 20, "но мир не из одних гор");
        check(hist[world::Volcanic] * 1000 > n,      "вулканы тоже есть");
        check(hist[world::Volcanic] * 100 < n * 4,   "и они редки");

        // Ни один биом не пропал: пустыня и тундра были на грани и
        // раньше, и поднять горы за их счёт было бы плохой сделкой.
        for (u32 i = 0; i < world::BIOME_COUNT; ++i) {
            char w[120];
            std::snprintf(w, sizeof(w), "биом %s в мире встречается",
                          gen.field().def((world::BiomeId)i).name);
            check(hist[i] > 0, w);
        }
    }

    // ---- 2. Горы высокие ----
    {
        i32 highest = 0, aboveSnow = 0, mountains = 0;
        for (i32 x = -60000; x <= 60000; x += 97)
            for (i32 z = -30000; z <= 30000; z += 97) {
                const auto c = gen.naturalColumn(x, z);
                if (c.climate.biome != world::Mountains) continue;
                ++mountains;
                highest = std::max(highest, c.surface);
                if (c.surface > world::TerrainGenerator::SNOW_LINE) ++aboveSnow;
            }
        char m[180];
        std::snprintf(m, sizeof(m),
                      "горных колонок %d, самая высокая %d, выше снеговой "
                      "линии %d", mountains, highest, aboveSnow);
        check(true, m);
        check(highest > 100, "вершины поднимаются выше сотни");
        check(aboveSnow * 100 > mountains, "и снеговой линии достигает не одна");
    }

    // ---- 3. Вершины разной высоты, а не столовые горы ----
    //
    // Жёсткое обрезание по потолку мира срезало бы все вершины в
    // одну ровную площадку: гора, упёршаяся в потолок, — это уже не
    // гора, а плато.
    {
        i32 atCeiling = 0, peaks = 0;
        std::map<i32, i32> tops;
        for (i32 x = -60000; x <= 60000; x += 89)
            for (i32 z = -30000; z <= 30000; z += 89) {
                const i32 h = gen.naturalSurfaceHeight(x, z);
                if (h < 95) continue;
                ++peaks;
                tops[h]++;
                if (h >= world::CHUNK_SIZE_Y - 4) ++atCeiling;
            }
        char m[160];
        std::snprintf(m, sizeof(m),
                      "вершин выше 95: %d, разных высот среди них %zu, "
                      "упёршихся в потолок %d",
                      peaks, tops.size(), atCeiling);
        check(true, m);
        check(peaks > 20, "высокие вершины есть");
        check(tops.size() > 8, "и они разной высоты");
        check(atCeiling == 0, "и ни одна не срезана потолком мира");
    }

    // ---- 4. Хребет, а не купол ----
    //
    // Горы должны идти ЦЕПЬЮ: вдоль хребта высоко, поперёк — обрыв.
    // Круглый холм посреди равнины читается как курган.
    {
        i32 found = 0, ridgeLike = 0;
        for (i32 x = -60000; x <= 60000 && found < 40; x += 311)
            for (i32 z = -30000; z <= 30000 && found < 40; z += 311) {
                const auto c = gen.naturalColumn(x, z);
                if (c.climate.biome != world::Mountains) continue;
                if (c.surface < 80) continue;
                ++found;

                // Ищем направление, вдоль которого высоко держится
                // дольше всего, и поперечное ему.
                i32 best = 0, worst = 9999;
                for (i32 a = 0; a < 4; ++a) {
                    static const i32 dx[4] = { 1, 1, 0, -1 };
                    static const i32 dz[4] = { 0, 1, 1,  1 };
                    i32 run = 0;
                    for (i32 k = 1; k <= 12; ++k) {
                        const i32 h = gen.naturalSurfaceHeight(x + dx[a] * k * 20,
                                                        z + dz[a] * k * 20);
                        if (h < c.surface - 25) break;
                        ++run;
                    }
                    best  = std::max(best, run);
                    worst = std::min(worst, run);
                }
                if (best >= worst + 3) ++ridgeLike;
            }
        char m[160];
        std::snprintf(m, sizeof(m),
                      "высоких точек осмотрено %d, вытянутых в хребет %d",
                      found, ridgeLike);
        check(true, m);
        check(found > 10, "высокие горы нашлись");
        check(ridgeLike * 2 > found, "и большинство из них — хребты, а не купола");
    }

    // ---- 5. Снег на вершинах, лава в жерле ----
    //
    // По настоящим вокселям: высота и биом — это ещё не картинка.
    {
        // Ищем САМЫЙ ВЫСОКИЙ вулкан с жерлом, а не первый попавшийся.
        //
        // Утверждение проверки — «вулкан это гора, а не лужа», и оно
        // про вулканы вообще. Первый попавшийся может оказаться
        // низким краем поля поднятия, и тогда проверка меряет не то
        // свойство, о котором говорит: раньше она держалась на том,
        // что первым в обходе попадался высокий.
        i32 vx = 0, vz = 0; bool haveV = false; i32 bestTop = -1;
        for (i32 x = -200000; x <= 200000; x += 211)
            for (i32 z = -100000; z <= 100000; z += 211) {
                const auto c = gen.naturalColumn(x, z);
                if (c.climate.biome != world::Volcanic || c.lavaTop <= 0) continue;
                if (c.lavaTop <= bestTop) continue;
                bestTop = c.lavaTop; vx = x; vz = z; haveV = true;
            }
        check(haveV, "вулкан с жерлом нашёлся");
        if (haveV) {
            world::Chunk ch;
            ch.coord = { vx >> 5, 0, vz >> 5 };
            std::vector<world::TerrainGenerator::Column> cols;
            world::computeChunkColumns(gen, ch.coord.x, ch.coord.z, cols);
            world::generateChunkVoxels(ch, gen, cols.data(), SEED);

            const auto c = gen.column(vx, vz);
            const i32 lx = vx & 31, lz = vz & 31;
            i32 lava = 0;
            for (i32 y = c.surface; y <= c.lavaTop; ++y)
                if (ch.at(lx, y, lz) == world::LAVA) ++lava;
            char m[160];
            std::snprintf(m, sizeof(m),
                          "жерло на высоте %d..%d, лавы в колонке %d блоков",
                          c.surface, c.lavaTop, lava);
            check(true, m);
            check(lava > 0, "в жерле стоит лава");
            // Меряется уровень ЛАВЫ, а не дно жерла: дно срезано на
            // глубину кратера, и по нему высота вулкана не видна.
            check(c.lavaTop > 60, "и стоит она высоко, а не в низине");
        }

        // Ищем заснеженную вершину.
        i32 sx = 0, sz = 0; bool haveS = false;
        for (i32 x = -200000; x <= 200000 && !haveS; x += 211)
            for (i32 z = -100000; z <= 100000 && !haveS; z += 211) {
                const auto c = gen.naturalColumn(x, z);
                if (c.climate.biome == world::Mountains &&
                    c.surface > world::TerrainGenerator::SNOW_LINE + 2) {
                    sx = x; sz = z; haveS = true;
                }
            }
        check(haveS, "заснеженная вершина нашлась");
        if (haveS) {
            world::Chunk ch;
            ch.coord = { sx >> 5, 0, sz >> 5 };
            std::vector<world::TerrainGenerator::Column> cols;
            world::computeChunkColumns(gen, ch.coord.x, ch.coord.z, cols);
            world::generateChunkVoxels(ch, gen, cols.data(), SEED);

            const auto c = gen.column(sx, sz);
            const i32 lx = sx & 31, lz = sz & 31;
            const u16 top = ch.at(lx, c.surface - 1, lz);
            char m[160];
            std::snprintf(m, sizeof(m), "на вершине %d лежит %s",
                          c.surface, world::blocks().get(top).name);
            check(true, m);
            check(top == world::SNOW, "вершина под снегом, а не голый камень");

            // А у подножия снега быть не должно — иначе это не
            // снеговая линия, а покраска всей горы.
            i32 lowStone = 0, checked = 0;
            for (i32 d = -14; d <= 14; ++d) {
                const auto n = gen.column(sx + d, sz);
                if (n.climate.biome != world::Mountains) continue;
                if (n.surface > world::TerrainGenerator::SNOW_LINE) continue;
                ++checked;
                const i32 nx = (sx + d) & 31;
                if (ch.coord.x != ((sx + d) >> 5)) continue;
                if (ch.at(nx, n.surface - 1, lz) != world::SNOW) ++lowStone;
            }
            if (checked > 0)
                check(lowStone > 0, "а ниже линии — камень, а не снег");
            else
                check(true, "подножия в этом чанке не оказалось");
        }
    }
}

// ------------------------------------------------------------
// Модели растений: мелкие воксели, ствол на оси, крона у дерева.
//
// Растение строится формами в блоках и пересчитывается в сетку для
// каждой ступени детальности. Проверки держат то, ради чего это
// затевалось: воксель растения в разы мельче блока, трава ниже
// колена, дерево выше человека, но не башня; ствол стоит на оси — на
// нём держится невидимый блок ствола; дальняя ступень дешевле
// ближней и той же высоты — иначе лес у горизонта мигал бы при смене
// ступени.
// ------------------------------------------------------------
void testFloraModels() {
    group("растения: модели из мелких вокселей, мельче блока");

    world::blocks();
    using world::FloraKind;

    const auto t0 = std::chrono::steady_clock::now();
    const std::vector<render::VoxelMesh> meshes = render::buildFloraMeshes();
    const f64 ms = std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - t0).count();
    {
        char m[120];
        std::snprintf(m, sizeof(m), "моделей %u, мешей %zu, собраны за %.1f мс",
                      render::floraModelCount(), meshes.size(), ms);
        check(true, m);
    }
    check(meshes.size() == render::floraModelCount() * render::FLORA_LODS,
          "мешей по числу моделей и ступеней");
    check(ms < 500.0, "все модели собираются быстро — это делается при старте");

    int empty = 0, coarse = 0, badHeight = 0, offAxis = 0, heavy = 0, lodJump = 0;
    usize quadsByLod[render::FLORA_LODS] = {};
    for (u32 k = 0; k < (u32)FloraKind::Count; ++k)
        for (u8 v = 0; v < world::FLORA_VARIANTS[k]; ++v) {
            const FloraKind kind = (FloraKind)k;
            const bool tree = world::floraIsTree(kind);
            const u32 idx = render::floraModelIndex(kind, v);
            const render::VoxelModel m0 = render::buildFloraModel(kind, v, 0);
            if (meshes[idx * render::FLORA_LODS].indices.empty()) ++empty;
            if (m0.voxelSize > 0.25f + 1e-6f) ++coarse;
            const f32 h = (f32)m0.sy * m0.voxelSize;
            if (tree && kind != FloraKind::Cactus && (h < 3.f || h > 8.5f)) ++badHeight;
            if ((kind == FloraKind::Grass || kind == FloraKind::Flowers ||
                 kind == FloraKind::Pebbles || kind == FloraKind::Mushroom) && h > 1.f) ++badHeight;
            const usize near = meshes[idx * render::FLORA_LODS].quadCount();
            const usize far = meshes[idx * render::FLORA_LODS + render::FLORA_LODS - 1].quadCount();
            if (near > 700 || (tree && far > 80)) {
                if (heavy++ < 6) std::printf("       тяжёлая: вид %u, вариант %u — квадов %zu, у горизонта %zu\n",
                                          k, (unsigned)v, near, far);
            }
            for (u32 l = 0; l < render::FLORA_LODS; ++l)
                quadsByLod[l] += meshes[idx * render::FLORA_LODS + l].quadCount();
            if (!tree) continue;
            for (u32 l = 0; l < render::FLORA_LODS; ++l) {
                const render::VoxelModel m = render::buildFloraModel(kind, v, l);
                // Сетка чётная, ось — стык четырёх средних столбцов: ствол
                // стоит на всех четырёх, посередине блока.
                const i32 cx = m.sx / 2, cz = m.sz / 2;
                if (m.sx % 2 != 0 || !m.solid(cx - 1, 0, cz - 1) || !m.solid(cx, 0, cz - 1) ||
                    !m.solid(cx - 1, 0, cz) || !m.solid(cx, 0, cz)) ++offAxis;
                const f32 hl = (f32)m.sy * m.voxelSize;
                if (std::abs(hl - h) > 2.f * m.voxelSize + 0.3f) ++lodJump;
            }
        }
    {
        char m[200];
        std::snprintf(m, sizeof(m), "квадов на все модели по ступеням: %zu, %zu, %zu, %zu",
                      quadsByLod[0], quadsByLod[1], quadsByLod[2], quadsByLod[3]);
        check(true, m);
    }
    check(empty == 0, "у каждого вида и варианта модель есть");
    check(coarse == 0, "воксель растения — четверть блока и мельче");
    check(badHeight == 0, "дерево выше человека, но не башня; трава и цветы ниже блока");
    check(offAxis == 0, "ствол дерева стоит на оси модели на каждой ступени");
    check(lodJump == 0, "ступени одной высоты — лес не прыгает при смене ступени");
    check(heavy == 0, "модель не дороже бюджета: вблизи до 700 квадов, у горизонта до 80");
    bool falling = true;
    for (u32 l = 1; l < render::FLORA_LODS; ++l) falling = falling && quadsByLod[l] < quadsByLod[l - 1];
    check(falling, "каждая следующая ступень дешевле предыдущей");

    // ---- Крона у живого дерева — наверху и шире ствола ----
    int noCrown = 0;
    for (FloraKind kind : { FloraKind::Oak, FloraKind::Birch, FloraKind::Pine, FloraKind::Acacia,
                            FloraKind::Palm })
        for (u8 v = 0; v < world::FLORA_VARIANTS[(u32)kind]; ++v) {
            const render::VoxelModel m = render::buildFloraModel(kind, v, 0);
            i32 widestY = 0, widest = 0;
            for (i32 y = 0; y < m.sy; ++y) {
                i32 lo = m.sx, hi = -1;
                for (i32 z = 0; z < m.sz; ++z)
                    for (i32 x = 0; x < m.sx; ++x)
                        if (m.solid(x, y, z)) { lo = std::min(lo, x); hi = std::max(hi, x); }
                if (hi - lo + 1 > widest) { widest = hi - lo + 1; widestY = y; }
            }
            // Ель шире всего у земли — лапы нижнего яруса; её крона
            // начинается над человеком, а не у корней.
            const bool pine = kind == FloraKind::Pine;
            const f32 at = (f32)widestY * m.voxelSize;
            // Берёза узкая — крона под два блока; остальные шире.
            if ((f32)widest * m.voxelSize < 1.75f || (!pine && at < 1.8f) || (pine && at < 0.9f)) {
                ++noCrown;
                std::printf("       вид %u, вариант %u: крона %.2f блока на высоте %.2f\n",
                            (u32)kind, (u32)v, (f64)((f32)widest * m.voxelSize), (f64)at);
            }
        }
    check(noCrown == 0, "у живого дерева крона шире ствола в разы и выше головы");

    // ---- Сухое дерево — с ветвями, а не столб ----
    int bare = 0;
    for (u8 v = 0; v < world::FLORA_VARIANTS[(u32)FloraKind::DeadTree]; ++v) {
        const render::VoxelModel m = render::buildFloraModel(FloraKind::DeadTree, v, 0);
        const i32 c = m.sx / 2;
        i32 reach = 0;
        for (i32 y = (i32)(1.4f / m.voxelSize); y < m.sy; ++y)
            for (i32 z = 0; z < m.sz; ++z)
                for (i32 x = 0; x < m.sx; ++x)
                    if (m.solid(x, y, z)) reach = std::max(reach, std::max(std::abs(x - c), std::abs(z - c)));
        if ((f32)reach * m.voxelSize < 0.6f) ++bare;
    }
    check(bare == 0, "сухое дерево с ветвями, а не столб");

    // ---- Варианты различаются ----
    int twins = 0;
    for (u32 k = 0; k < (u32)FloraKind::Count; ++k)
        if (world::FLORA_VARIANTS[k] > 1 &&
            render::buildFloraModel((FloraKind)k, 0, 0).cells ==
            render::buildFloraModel((FloraKind)k, 1, 0).cells) ++twins;
    check(twins == 0, "варианты вида — разные модели, а не копии");
}

// ------------------------------------------------------------
// Растения: детерминизм и отсутствие шва по границе чанка.
//
// Решение о растении зависит только от мировых координат: клетки
// размещения мировые, крутизна считается по кайме соседей, вода — по
// гидрологии, а не по соседнему чанку в памяти. Значит, тот же чанк
// даёт те же растения байт в байт, в каком бы порядке ни строился
// мир, и колонка на краю чанка ничем не отличается от колонки в
// середине. Второе меряется статистикой: по сотне чанков записей в
// крайних столбцах столько же, сколько во внутренних той же фазы
// сетки (клетки деревьев — четыре блока, и фаза у столбцов разная).
// ------------------------------------------------------------
void testFloraDeterministicAndSeamless() {
    group("растения: одинаковы при любом порядке и без шва по границе чанка");

    world::blocks();
    constexpr u64 SEED = 0x5EA35ull;
    world::TerrainGenerator gen(SEED);
    std::vector<world::TerrainGenerator::Column> cols;
    auto build = [&](const world::TerrainGenerator& g, i32 cx, i32 cz) {
        auto ch = std::make_unique<world::Chunk>();
        ch->coord = { cx, 0, cz };
        world::computeChunkColumns(g, cx, cz, cols);
        world::generateChunkVoxels(*ch, g, cols.data(), SEED);
        return ch;
    };
    auto same = [](const world::Chunk& a, const world::Chunk& b) {
        return a.flora.size() == b.flora.size() &&
               (a.flora.empty() ||
                std::memcmp(a.flora.data(), b.flora.data(),
                            a.flora.size() * sizeof(world::FloraInstance)) == 0) &&
               sameVoxels(a, b);
    };

    const auto a = build(gen, 3, -2);
    build(gen, 40, 17);
    build(gen, -9, 5);
    const auto b = build(gen, 3, -2);
    world::TerrainGenerator gen2(SEED);
    const auto c = build(gen2, 3, -2);
    check(!a->flora.empty(), "в пробном чанке есть растения");
    check(same(*a, *b), "тот же чанк — те же растения и стволы, байт в байт");
    check(same(*a, *c), "и в другом экземпляре генератора — тоже");

    // ---- Шов ----
    std::array<u64, world::CHUNK_SIZE> byX{}, byZ{};
    usize chunksSeen = 0;
    for (i32 cz = -6; cz < 6; ++cz)
        for (i32 cx = -6; cx < 6; ++cx) {
            const auto ch = build(gen, cx, cz);
            ++chunksSeen;
            for (const auto& f : ch->flora) { ++byX[f.lx]; ++byZ[f.lz]; }
        }
    auto ratio = [](const std::array<u64, world::CHUNK_SIZE>& h, i32 edge) {
        const i32 phase = edge & 3;
        f64 sum = 0.0;
        i32 n = 0;
        for (i32 x = 4; x < world::CHUNK_SIZE - 4; ++x)
            if ((x & 3) == phase) { sum += (f64)h[(usize)x]; ++n; }
        const f64 mean = n ? sum / n : 0.0;
        return mean > 0.0 ? (f64)h[(usize)edge] / mean : 0.0;
    };
    const f64 r[4] = { ratio(byX, 0), ratio(byX, world::CHUNK_SIZE - 1),
                       ratio(byZ, 0), ratio(byZ, world::CHUNK_SIZE - 1) };
    {
        char m[200];
        std::snprintf(m, sizeof(m), "чанков %zu; край к середине: x0 %.2f, x31 %.2f, z0 %.2f, z31 %.2f",
                      chunksSeen, r[0], r[1], r[2], r[3]);
        check(true, m);
    }
    bool ok = true;
    for (f64 v : r) ok = ok && v > 0.75 && v < 1.33;
    check(ok, "у границы чанка растений столько же, сколько в середине");
}

// ------------------------------------------------------------
// Растения по всему миру: не висят, не тонут, не растут в стенах.
//
// Сотня с лишним чанков трёх миров, разбросанных на десятки тысяч
// блоков: каждая запись сверяется с вокселями — так же, как это
// делает меширование перед показом. Заодно считается, сколько
// записей лежит в чанке: десять байт на растение, и память под них
// обязана оставаться сотнями байт на чанк, а не мегабайтами.
// ------------------------------------------------------------
void testFloraSaneAcrossTheWorld() {
    group("растения: не висят, не тонут и не растут в постройках — по всему миру");

    world::blocks();
    usize chunks = 0, records = 0, maxPer = 0;
    int floating = 0, badGround = 0, inBuilding = 0, unsorted = 0;
    std::array<usize, (usize)world::FloraKind::Count> kinds{};
    std::vector<world::TerrainGenerator::Column> cols;
    for (u64 seed : { 1ull, 777ull, 4242ull }) {
        world::TerrainGenerator gen(seed);
        for (i32 i = 0; i < 40; ++i) {
            const i32 cx = -620 + (i % 8) * 157 + (i32)(seed % 13);
            const i32 cz = -500 + (i / 8) * 211 - (i32)(seed % 7);
            world::Chunk ch;
            ch.coord = { cx, 0, cz };
            world::computeChunkColumns(gen, cx, cz, cols);
            world::generateChunkVoxels(ch, gen, cols.data(), seed);
            ++chunks;
            records += ch.flora.size();
            maxPer = std::max(maxPer, ch.flora.size());
            auto voxel = [&](i32 x, i32 y, i32 z) -> u16 {
                return (u32)y < (u32)world::CHUNK_SIZE_Y ? ch.at(x, y, z) : world::AIR;
            };
            u8 prevClass = 0;
            for (const auto& f : ch.flora) {
                ++kinds[(usize)f.kind];
                if (!world::floraStillStands(f, voxel)) ++floating;
                if (!world::floraGroundOk(f.kind, voxel(f.lx, f.y - 1, f.lz))) ++badGround;
                if (world::floraIsTree(f.kind) &&
                    world::buildingNear(cx * 32 + f.lx, cz * 32 + f.lz, seed, &gen)) ++inBuilding;
                const u8 cls = (u8)world::floraClass(f.kind);
                if (cls < prevClass) ++unsorted;
                prevClass = cls;
            }
        }
    }
    usize kindsSeen = 0;
    for (usize n : kinds) kindsSeen += n ? 1u : 0u;
    {
        char m[220];
        std::snprintf(m, sizeof(m), "чанков %zu, записей %zu (в среднем %.0f, до %zu на чанк, "
                      "%.1f КБ на чанк), видов встретилось %zu из %u",
                      chunks, records, (f64)records / (f64)chunks, maxPer,
                      (f64)records * sizeof(world::FloraInstance) / 1024.0 / (f64)chunks,
                      kindsSeen, (u32)world::FloraKind::Count);
        check(true, m);
    }
    check(floating == 0, "ни одно растение не висит и не стоит внутри блока или воды");
    check(badGround == 0, "каждое стоит на своей земле: кактус на песке, трава на траве");
    check(inBuilding == 0, "в постройках и на дорогах деревья не растут");
    check(unsorted == 0, "записи в чанке лежат по классам: мелочь дальних чанков отбрасывается разом");
    check(maxPer < 1200, "записей в чанке — сотни, а не тысячи");
    // Факел — не растение: его не сажает генерация, его ставят.
    check(kindsSeen + 2 >= (usize)world::FloraKind::Torch, "в мире встречается почти всё разнообразие видов");
}

// ------------------------------------------------------------
// Растения в сетке мира.
//
// Трава, кусты, камни и деревья стоят в сетке земли, а не где
// придётся. Раньше мелочь сдвигалась внутри блока на любую долю,
// поворачивалась на любой угол и тянулась в 0.5..1.3 раза, а сетка
// модели нечётной ширины держала все грани на полвокселя мимо сетки
// земли. Проверяется главное свойство — каждая грань каждого
// поставленного растения лежит на сетке мира шагом в воксель
// растения, — и то, из чего оно следует.
// ------------------------------------------------------------
void testFloraOnTheGrid() {
    group("растения в сетке: грани на сетке мира, мелочь в своём блоке");

    world::blocks();
    using world::FloraKind;
    char m[220];

    // ---- 1. Модели: чётная сетка, один воксель на вид ----
    const std::vector<render::VoxelMesh> meshes = render::buildFloraMeshes();
    u32 odd = 0, voxel = 0, spans = 0;
    for (u32 k = 0; k < (u32)FloraKind::Count; ++k) {
        const FloraKind kind = (FloraKind)k;
        f32 widest = 0.f;
        for (u8 v = 0; v < world::FLORA_VARIANTS[k]; ++v)
            for (u8 sz = 0; sz < world::floraSizeCount(kind); ++sz) {
                const render::VoxelModel md = render::buildFloraModel(kind, v, 0, sz);
                if (md.sx % 2 != 0 || md.sz % 2 != 0) ++odd;
                if (std::fabs(md.voxelSize - render::floraVoxelSize(kind)) > 1e-6f) ++voxel;
                widest = std::max(widest, render::floraHalfWidth(kind, v, sz));
            }
        // Шире блока — ровно те виды, что так и помечены: их ставят
        // только на ровное.
        if (!world::floraIsTree(kind) &&
            (widest > 0.5f + 1e-4f) != world::floraSpansNeighbours(kind)) {
            ++spans;
            std::snprintf(m, sizeof(m), "вид %u: полуширина %.3f, а помечен %s", k,
                          (double)widest, world::floraSpansNeighbours(kind) ? "широким" : "узким");
            check(false, m);
        }
    }
    check(odd == 0, "сетка каждой модели чётной ширины: ось — стык вокселей");
    check(voxel == 0, "у всех ступеней размера и вариантов вида один воксель");
    check(spans == 0, "что шире блока, то и помечено широким");

    // ---- 2. Мир: каждая грань на сетке, мелочь в своём блоке ----
    usize records = 0, facesChecked = 0;
    u32 offGrid = 0, outOfBlock = 0, skew = 0, sizes = 0, wideOnSlope = 0;
    std::vector<world::TerrainGenerator::Column> cols;
    for (u64 seed : { 1ull, 777ull }) {
        world::TerrainGenerator gen(seed);
        for (i32 i = 0; i < 16; ++i) {
            const i32 cx = -300 + (i % 4) * 173 + (i32)(seed % 11);
            const i32 cz = -250 + (i / 4) * 191;
            world::Chunk ch;
            ch.coord = { cx, 0, cz };
            world::computeChunkColumns(gen, cx, cz, cols);
            world::generateChunkVoxels(ch, gen, cols.data(), seed);
            const glm::vec3 origin((f32)(cx * world::CHUNK_SIZE), 0.f, (f32)(cz * world::CHUNK_SIZE));
            for (const world::FloraInstance& f : ch.flora) {
                ++records;
                if ((f.yaw & 0x3Fu) != 0u) ++skew;
                if (world::floraIsTree(f.kind) ? f.size >= world::FLORA_SIZES : f.size != 0) ++sizes;
                const f32 vs = render::floraVoxelSize(f.kind);
                const glm::vec3 b = render::FloraBatch::basePosition(origin, f);
                const f32 bx = origin.x + (f32)f.lx, bz = origin.z + (f32)f.lz;
                // Мелочь уже блока — целиком в своём блоке.
                const f32 hw = render::floraHalfWidth(f.kind, f.variant, f.size);
                if (hw <= 0.5f + 1e-4f &&
                    (b.x - hw < bx - 1e-4f || b.x + hw > bx + 1.f + 1e-4f ||
                     b.z - hw < bz - 1e-4f || b.z + hw > bz + 1.f + 1e-4f)) ++outOfBlock;
                // Широкая — только на ровном: соседи на той же высоте.
                if (world::floraSpansNeighbours(f.kind) && !world::floraIsTree(f.kind) &&
                    f.lx > 0 && f.lz > 0 && f.lx + 1 < world::CHUNK_SIZE && f.lz + 1 < world::CHUNK_SIZE) {
                    static const i32 DX[4] = { 1, -1, 0, 0 }, DZ[4] = { 0, 0, 1, -1 };
                    for (i32 d = 0; d < 4; ++d) {
                        const i32 nx = f.lx + DX[d], nz = f.lz + DZ[d];
                        const bool floor = world::blocks().get(ch.at(nx, f.y - 1, nz)).isSolid;
                        const bool open  = ch.at(nx, f.y, nz) == world::AIR;
                        if (!floor || !open) { ++wideOnSlope; break; }
                    }
                }
                // Грани первой ступени — на сетке мира шагом в воксель.
                const render::VoxelMesh& mesh =
                    meshes[render::floraModelIndex(f) * render::FLORA_LODS];
                const u32 q = world::floraQuarter(f);
                bool bad = false;
                for (const render::VoxelModelVertex& vtx : mesh.vertices) {
                    glm::vec3 p = vtx.pos;
                    for (u32 t = 0; t < q; ++t) p = glm::vec3(p.z, p.y, -p.x);
                    p += b;
                    for (f32 c : { p.x, p.y, p.z }) {
                        const f32 cell = c / vs;
                        if (std::fabs(cell - std::round(cell)) > 1e-3f) bad = true;
                    }
                    ++facesChecked;
                }
                if (bad) ++offGrid;
            }
        }
    }
    std::snprintf(m, sizeof(m), "растений %zu, вершин проверено %zu", records, facesChecked);
    check(records > 500, m);
    std::snprintf(m, sizeof(m), "растений с гранями мимо сетки: %u", offGrid);
    check(offGrid == 0, m);
    std::snprintf(m, sizeof(m), "мелочи, вылезшей из своего блока: %u", outOfBlock);
    check(outOfBlock == 0, m);
    std::snprintf(m, sizeof(m), "повёрнутых не на четверть оборота: %u", skew);
    check(skew == 0, m);
    check(sizes == 0, "ступень размера — только у деревьев, и в пределах");
    std::snprintf(m, sizeof(m), "широких растений не на ровном: %u", wideOnSlope);
    check(wideOnSlope == 0, m);

    // ---- 3. Шейдер: размер экземпляра ровно единица ----
    //
    // Байт размера — доля FLORA_MAX_SCALE; единица должна
    // представляться им точно, иначе воксели чуть разъедутся.
    {
        world::FloraInstance f;
        f.kind = FloraKind::Grass; f.lx = 3; f.lz = 3; f.y = 64;
        render::FloraBatch batch;
        batch.begin({ 3.f, 70.f, 3.f });
        batch.addChunk({ 0.f, 0.f, 0.f }, { f });
        batch.finish(nullptr);
        const bool one = batch.instances().size() == 1 &&
            std::fabs((f32)((batch.instances()[0].params >> 8) & 0xFFu) / 255.f *
                      render::FLORA_MAX_SCALE - 1.f) < 1e-6f;
        check(one, "вблизи экземпляр не растянут: размер ровно 1");
    }
}

// ------------------------------------------------------------
// Цели сюжета — в каждом мире (аудит AA-готовности, LOOP-001;
// решение автора 31 октября 2026).
//
// Главы «Чёрный лес» и «Замок» ищут цель в мире, и в трети миров её
// не было: замер по ста зёрнам — без леса в 1400 блоках 11, без замка
// в 3200 — 20. Глава не выдавалась, сюжет вставал молча. Теперь пятно
// порчи и замок в нём ставит генератор, а мир, где цель всё же не
// встала, получает следующее зерно (world::storySeed).
// ------------------------------------------------------------
void testStoryTargetsInEveryWorld() {
    group("мир: башня, Чёрный лес и замок сюжета — в каждом мире");
    world::blocks();
    constexpr int N = 8;
    int ready = 0, ring = 0, near = 0, pure = 0;
    for (int i = 0; i < N; ++i) {
        const u64 typed = 0x5EED0000ull + (u64)i * 7919ull;
        const u64 seed = world::storySeed(typed);
        pure += world::storySeed(typed) == seed;
        const world::StoryBlight sb = world::storyBlight(seed);
        ring += std::max(std::abs(sb.cell.x), std::abs(sb.cell.y)) == world::STORY_BLIGHT_RING &&
                !world::inSliceArea(sb.cell.x, sb.cell.y);
        world::TerrainGenerator gen(seed);
        const world::CastleSite c = world::castleAt(sb.cell.x, sb.cell.y, seed, &gen);
        const bool inBlight = c.exists && gen.biomeAt(c.center.x, c.center.z) == world::Blight;
        ready += world::storyTargetsReady(seed) && inBlight;
        // Глава «Чёрный лес» ищет порчу в 1400 блоках от старосты
        // стартовой деревни, «Замок» — в 3200 (quests/story.cpp).
        const world::SliceSite& home = world::slicePlan(seed).at(world::SliceRole::StartVillage);
        const f32 dx = (f32)(c.center.x - home.center.x), dz = (f32)(c.center.z - home.center.z);
        near += home.exists && c.exists && std::sqrt(dx * dx + dz * dz) < 1360.f;
    }
    char m[160];
    std::snprintf(m, sizeof(m), "башня среза и замок в Чёрном лесу встали: %d из %d миров", ready, N);
    check(ready == N, m);
    check(ring == N, "ячейка Чёрного леса сюжета — на кольце за срезом");
    check(near == N, "Чёрный лес сюжета — в досягаемости главы от стартовой деревни");
    check(pure == N, "зерно мира с целями — чистая функция набранного зерна");
}

// ------------------------------------------------------------
// Память раскладки среза и деревень — общая для потоков (LOOP-001,
// «Хвост целей сюжета»).
//
// Раскладку среза прежде считал каждый поток сам — главный и каждый
// рабочий, по 340 мс на хосте, — а деревни главный поток считал
// заново за рабочими: первая цель сюжета спрашивает 7×7 ячеек, и такт
// с ней стоил 63 мс. Теперь второй поток берёт посчитанное первым.
// Ответ обязан быть тем же: спросивший первым, взявший из общей
// памяти и спросивший без рельефа (свой ключ) сходятся с главным.
// ------------------------------------------------------------
void testWorldMemosShared() {
    group("мир: раскладка среза и деревни — общая память потоков, тот же ответ");
    world::blocks();
    constexpr u64 SEED = 0x5EED0000ull + 3ull * 7919ull;
    const world::TerrainGenerator gen(SEED);
    constexpr i32 R = 2;
    constexpr usize CELLS = (2 * R + 1) * (2 * R + 1);

    struct Answer {
        world::SlicePlan plan;
        std::vector<world::VillageSite> withTerrain, bare;
    };
    // Новый поток — с пустой памятью своего потока: его ответ — либо
    // свой счёт, либо общая память, а не прежний ответ этого потока.
    auto ask = [&](Answer& out) {
        out.plan = world::slicePlan(SEED);
        for (i32 z = -R; z <= R; ++z)
            for (i32 x = -R; x <= R; ++x) {
                out.withTerrain.push_back(world::villageAt(x, z, SEED, &gen));
                out.bare.push_back(world::villageAt(x, z, SEED, nullptr));
            }
    };
    Answer first, second, here;
    { std::thread a([&] { ask(first); }); a.join(); }
    { std::thread b([&] { ask(second); }); b.join(); }
    ask(here);

    auto samePlan = [](const world::SlicePlan& l, const world::SlicePlan& r) {
        if (l.worldSeed != r.worldSeed || l.dir != r.dir) return false;
        for (u32 i = 0; i < (u32)world::SliceRole::Count; ++i)
            if (l.sites[i].exists != r.sites[i].exists || l.sites[i].cell != r.sites[i].cell ||
                l.sites[i].center != r.sites[i].center) return false;
        return true;
    };
    auto sameVillage = [](const world::VillageSite& l, const world::VillageSite& r) {
        return l.exists == r.exists && l.center == r.center && l.seed == r.seed &&
               l.style == r.style && std::memcmp(l.belt, r.belt, sizeof(l.belt)) == 0;
    };
    auto sameVillages = [&](const std::vector<world::VillageSite>& l,
                            const std::vector<world::VillageSite>& r) {
        if (l.size() != CELLS || r.size() != CELLS) return false;
        for (usize i = 0; i < CELLS; ++i)
            if (!sameVillage(l[i], r[i])) return false;
        return true;
    };
    check(samePlan(first.plan, second.plan) && samePlan(second.plan, here.plan),
          "раскладка среза у трёх потоков одна");
    check(sameVillages(first.withTerrain, second.withTerrain) &&
          sameVillages(second.withTerrain, here.withTerrain),
          "деревни с рельефом у трёх потоков одни");
    check(sameVillages(first.bare, second.bare) && sameVillages(second.bare, here.bare),
          "деревни без рельефа — свой ключ, у трёх потоков одни");
    int villages = 0, differ = 0;
    for (usize i = 0; i < CELLS; ++i) {
        villages += here.withTerrain[i].exists;
        differ += here.withTerrain[i].exists && !sameVillage(here.withTerrain[i], here.bare[i]);
    }
    char m[160];
    std::snprintf(m, sizeof(m), "деревень в %zu ячейках вокруг начала: %d, с поясом рельефа: %d",
                  CELLS, villages, differ);
    check(villages > 0, m);
    check(differ > 0, "ответ с рельефом не подменён ответом без него");
}

void testBlightForestAndCastles() {
    group("Чёрный лес: густая нечистая земля и замок посреди неё");

    world::blocks();
    items::items();
    mobs::mobRegistry();

    constexpr u64 SEED = 0xB1167;
    world::ChunkManager mgr(SEED, 1);
    const auto& gen = mgr.generator();

    // ---- 1. Такая земля в мире есть, и её немного ----
    i32 bx = 0, bz = 0;
    int blight = 0, probes = 0;
    for (i32 z = -2000; z <= 2000; z += 64)
        for (i32 x = -2000; x <= 2000; x += 64) {
            ++probes;
            // Биом — по природной колонке: площадки построек его не решают.
            if (gen.naturalColumn(x, z).climate.biome != world::Blight) continue;
            ++blight;
            if (bx == 0 && bz == 0) { bx = x; bz = z; }
        }
    {
        char m[140];
        std::snprintf(m, sizeof(m), "замеров %d, из них Чёрный лес %d",
                      probes, blight);
        check(true, m);
    }
    check(blight > 20, "Чёрный лес в мире есть");
    check(blight * 4 < probes, "но занимает он меньшей части суши");
    check(bx != 0 || bz != 0, "точка Чёрного леса найдена");

    // ---- 2. Лес там гуще обычного, и он мёртвый ----
    {
        const world::BiomeDef& bl = gen.field().def(world::Blight);
        const world::FloraProfile& fb = world::floraProfile(world::Blight);
        // Обычный лес считается по влажности; сырее всего — 0.52.
        check(fb.cover > 0.52f, "в Чёрном лесу деревьев больше, чем в обычном");
        check(fb.tree == world::FloraKind::DeadTree && fb.tree2 == world::FloraKind::DeadTree,
              "и деревья в нём сухие");
        check(bl.surfaceBlock != world::GRASS,
              "трава там не растёт");
    }

    // Считаем настоящие стволы в чанке Чёрного леса: таблица — это
    // намерение, а проверять надо мир.
    {
        auto treesIn = [&](i32 wx, i32 wz) {
            const i32 cx = (i32)std::floor((f32)wx / world::CHUNK_SIZE);
            const i32 cz = (i32)std::floor((f32)wz / world::CHUNK_SIZE);
            world::Chunk ch;
            ch.coord = { cx, 0, cz };
            std::vector<world::TerrainGenerator::Column> cols;
            world::computeChunkColumns(gen, cx, cz, cols);
            world::generateChunkVoxels(ch, gen, cols.data(), SEED);
            int n = 0;
            for (const auto& f : ch.flora)
                if (f.kind == world::FloraKind::DeadTree) ++n;
            return n;
        };
        const int inBlight = treesIn(bx, bz);
        char m[140];
        std::snprintf(m, sizeof(m), "сухих деревьев в чанке Чёрного леса: %d", inBlight);
        check(true, m);
        // Клеток 4x4 в чанке — 64; при доле 0.62 и рощах — три-четыре
        // десятка. Пустой или редкий чанк означал бы, что плотность из
        // таблицы до расстановки не дошла.
        check(inBlight > 20, "Чёрный лес и правда густой");
    }

    // ---- 3. Там водятся только чудовища ----
    {
        int peaceful = 0, hostile = 0;
        for (u32 rng = 0; rng < 400; ++rng) {
            const u16 id = mobs::mobIdForBiome(world::Blight, false,
                                               rng * 2654435761u);
            if (id == mobs::MOB_NONE) continue;
            if (mobs::mobRegistry().get(id).hostile) ++hostile; else ++peaceful;
        }
        char m[120];
        std::snprintf(m, sizeof(m), "днём в Чёрном лесу: враждебных %d, мирных %d",
                      hostile, peaceful);
        check(true, m);
        check(hostile > 0, "чудовища там водятся");
        check(peaceful == 0, "а мирной скотины нет вовсе — даже днём");
    }

    // ---- 4. Замок стоит, и стоит он в Чёрном лесу ----
    world::CastleSite castle;
    i32 csx = 0, csz = 0;
    int castles = 0, cells = 0, outsideBlight = 0;
    for (i32 sz = -20; sz <= 20; ++sz)
        for (i32 sx = -20; sx <= 20; ++sx) {
            ++cells;
            const world::CastleSite c = world::castleAt(sx, sz, SEED, &gen);
            if (!c.exists) continue;
            ++castles;
            if (gen.biomeAt(c.center.x, c.center.z) != world::Blight)
                ++outsideBlight;
            if (!castle.exists) { castle = c; csx = sx; csz = sz; }
        }
    {
        char m[150];
        std::snprintf(m, sizeof(m),
                      "ячеек %d, замков %d, из них вне Чёрного леса %d",
                      cells, castles, outsideBlight);
        check(true, m);
    }
    check(castles > 0, "замки в мире есть");
    check(outsideBlight == 0, "и ни один не стоит вне Чёрного леса");
    check(castles * 20 < cells, "замок — редкость, а не забор вдоль дороги");
    check(castle.exists, "замок для разбора найден");
    if (!castle.exists) return;
    check(!world::villageAt(csx, csz, SEED, &gen).exists,
          "и не делит ячейку с деревней");

    // ---- 5. Замок построен, а не насыпан ----
    std::map<std::pair<i32, i32>, std::unique_ptr<world::Chunk>> cache;
    std::vector<world::TerrainGenerator::Column> cols;
    auto blockAt = [&](i32 wx, i32 wy, i32 wz) -> u16 {
        const i32 cx = (i32)std::floor((f32)wx / world::CHUNK_SIZE);
        const i32 cz = (i32)std::floor((f32)wz / world::CHUNK_SIZE);
        auto key = std::make_pair(cx, cz);
        auto it = cache.find(key);
        if (it == cache.end()) {
            auto ch = std::make_unique<world::Chunk>();
            ch->coord = { cx, 0, cz };
            world::computeChunkColumns(gen, cx, cz, cols);
            world::generateChunkVoxels(*ch, gen, cols.data(), SEED);
            it = cache.emplace(key, std::move(ch)).first;
        }
        const i32 lx = wx - cx * world::CHUNK_SIZE;
        const i32 lz = wz - cz * world::CHUNK_SIZE;
        if (!it->second->inBounds(lx, wy, lz)) return world::AIR;
        return it->second->at(lx, wy, lz);
    };

    const i32 CX = castle.center.x, CZ = castle.center.z, BY = castle.center.y;
    const i32 H = world::CASTLE_HALF;

    // Стена: по всему кольцу камень на высоте пояса. Проверяем
    // четыре стороны, кроме самих ворот.
    {
        // Угол кольца занимает башня, а не стена: там перемычку
        // держит её оболочка, и мерить в углу надо не стену.
        const i32 T = world::CASTLE_HALF - 4;
        auto inTower = [&](i32 wx, i32 wz) {
            return std::abs(std::abs(wx - CX) - T) <= 5 &&
                   std::abs(std::abs(wz - CZ) - T) <= 5;
        };
        int wall = 0, holes = 0;
        for (i32 d = -H + 2; d <= H - 2; ++d) {
            const i32 probe[4][2] = {
                { CX + d, CZ - H }, { CX + d, CZ + H },
                { CX - H, CZ + d }, { CX + H, CZ + d },
            };
            for (int i = 0; i < 4; ++i) {
                // Ворота в южной стене — там дыра по замыслу.
                if (i == 1 && std::abs(probe[i][0] - CX) <= 2) continue;
                if (inTower(probe[i][0], probe[i][1])) continue;
                if (blockAt(probe[i][0], BY + 3, probe[i][1]) == world::STONE) ++wall;
                else ++holes;
            }
        }
        char m[140];
        std::snprintf(m, sizeof(m), "кольцо стены: камня %d, дыр %d", wall, holes);
        check(true, m);
        check(wall > 150, "стена стоит по всему кольцу");
        check(holes == 0, "и без единой дыры");
    }

    // Ворота: сквозной проход в стене, а не глухая кладка.
    {
        bool open = true;
        for (i32 y = BY; y < BY + 4; ++y)
            if (blockAt(CX, y, CZ + H) != world::AIR ||
                blockAt(CX, y, CZ + H - 1) != world::AIR) open = false;
        check(open, "ворота прорезаны насквозь");
    }

    // Башни: выше стены, и стоят по углам.
    {
        int tall = 0;
        const i32 T = world::CASTLE_HALF - 4;
        const i32 corner[4][2] = { { CX - T, CZ - T }, { CX + T, CZ - T },
                                   { CX - T, CZ + T }, { CX + T, CZ + T } };
        for (const auto& c : corner) {
            // Стена кончается на BY+10; башня обязана быть выше.
            for (i32 dx = -5; dx <= 5; ++dx)
                for (i32 dz = -5; dz <= 5; ++dz)
                    if (blockAt(c[0] + dx, BY + 14, c[1] + dz) == world::STONE) {
                        ++tall; dx = 6; break;
                    }
        }
        check(tall == 4, "все четыре башни выше стены");
    }

    // Донжон: стены, перекрытия и дверь.
    {
        // Стену донжона меряем не одной точкой: через одну колонку в
        // ней прорезаны бойницы, и попасть проверкой ровно в бойницу
        // значило бы проверять случай, а не постройку.
        int high = 0, gaps = 0;
        for (i32 d = -8; d <= 8; ++d) {
            if (blockAt(CX + d, BY + 20, CZ - 9) == world::STONE) ++high;
            else ++gaps;
        }
        char km[120];
        std::snprintf(km, sizeof(km), "стена донжона на высоте 20: камня %d, проёмов %d",
                      high, gaps);
        check(true, km);
        check(high > gaps, "донжон поднимается выше башен");
        check(gaps > 0, "и в нём прорезаны бойницы");
        int floors = 0;
        for (i32 y = BY + 1; y < BY + 22; ++y)
            if (blockAt(CX, y, CZ) == world::PLANK) ++floors;
        check(floors >= 2, "внутри донжона есть перекрытия");
        bool door = true;
        for (i32 y = BY; y < BY + 3; ++y)
            if (blockAt(CX, y, CZ + 9) != world::AIR) door = false;
        check(door, "и дверь, через которую входят");
    }

    // Двор ровный и пустой: башня, стена и донжон — постройки, а всё
    // между ними должно быть проходимо.
    {
        int blocked = 0, open = 0;
        for (i32 dx = -20; dx <= 20; ++dx)
            for (i32 dz = 12; dz <= 20; ++dz) {
                if (std::abs(dx) <= 9 && std::abs(dz) <= 9) continue;
                if (blockAt(CX + dx, BY + 1, CZ + dz) == world::AIR) ++open;
                else ++blocked;
            }
        char m[120];
        std::snprintf(m, sizeof(m), "двор: свободно %d, занято %d", open, blocked);
        check(true, m);
        check(open > blocked * 4, "двор проходим, а не зарос");
    }
}

// ------------------------------------------------------------
void testTreeDungeonIsClimbable() {
    group("дерево-подземелье: по нему можно подняться");

    world::blocks();
    constexpr u64 SEED = 0x7E4D;
    world::ChunkManager mgr(SEED, 1);
    const auto& gen = mgr.generator();

    // Ищем деревья-подземелья там же, где их ищет спавнер боссов.
    std::vector<world::DungeonSite> trees;
    for (i32 r = 0; r < 24 && trees.size() < 6; ++r)
        for (i32 a = -r; a <= r && trees.size() < 6; ++a)
            for (i32 b = -r; b <= r && trees.size() < 6; ++b) {
                if (std::max(std::abs(a), std::abs(b)) != r) continue;
                const world::DungeonSite t = world::treeDungeonAt(a, b, SEED, &gen);
                if (t.exists) trees.push_back(t);
            }
    check(!trees.empty(), "дерево-подземелье нашлось");
    if (trees.empty()) return;

    // У каждого дерева своё: высота зала — от облика дерева.
    {
        std::vector<i32> heights;
        for (const auto& t : trees) {
            const i32 h = t.center.y - gen.reliefHeight(t.center.x, t.center.z);
            if (std::find(heights.begin(), heights.end(), h) == heights.end()) heights.push_back(h);
        }
        char m[120];
        std::snprintf(m, sizeof(m), "деревьев %zu, разных высот зала %zu", trees.size(), heights.size());
        check(true, m);
        check(trees.size() < 3 || heights.size() >= 3, "деревья не одинаковые: у каждого своя высота");
    }

    // Подъём, вход, выход на ветвь, пандус снаружи и ширина — у первых
    // трёх деревьев, а не у одного: облик у каждого свой.
    auto climbTree = [&](const world::DungeonSite& site) {
        const i32 cx = site.center.x, cz = site.center.z;
        const i32 ground = gen.reliefHeight(cx, cz);

        // ---- Строим все задетые чанки ----
        //
        // Дерево с ветвями и кроной — до 30 блоков от оси (halfOf).
        constexpr i32 REACH = 32;
        std::map<std::pair<i32, i32>, std::unique_ptr<world::Chunk>> chunks;
        std::vector<world::TerrainGenerator::Column> cols;
        const i32 c0x = (cx - REACH) >> 5, c1x = (cx + REACH) >> 5;
        const i32 c0z = (cz - REACH) >> 5, c1z = (cz + REACH) >> 5;
        for (i32 ccz = c0z; ccz <= c1z; ++ccz)
            for (i32 ccx = c0x; ccx <= c1x; ++ccx) {
                auto ch = std::make_unique<world::Chunk>();
                ch->coord = { ccx, 0, ccz };
                world::computeChunkColumns(gen, ccx, ccz, cols);
                world::generateChunkVoxels(*ch, gen, cols.data(), SEED);
                chunks.emplace(std::make_pair(ccx, ccz), std::move(ch));
            }

        auto at = [&](i32 wx, i32 wy, i32 wz) -> u16 {
            if (wy < 0 || wy >= world::CHUNK_SIZE_Y) return world::AIR;
            const i32 ccx = wx >> 5, ccz = wz >> 5;
            auto it = chunks.find({ ccx, ccz });
            if (it == chunks.end()) return world::UNKNOWN;
            return it->second->atIndex(world::chunkIndex(wx - ccx * 32, wy,
                                                       wz - ccz * 32));
        };
        auto solid = [&](i32 wx, i32 wy, i32 wz) { return world::blocks().isSolid(at(wx, wy, wz)); };

        // ---- Тот же мир — то же дерево ----
        //
        // Чанк с осью дерева, построенный заново, — блок в блок прежний:
        // облик — от зерна дерева, а не от того, кто и когда спрашивает.
        {
            auto again = std::make_unique<world::Chunk>();
            again->coord = { cx >> 5, 0, cz >> 5 };
            world::computeChunkColumns(gen, cx >> 5, cz >> 5, cols);
            world::generateChunkVoxels(*again, gen, cols.data(), SEED);
            const auto& first = chunks.at({ cx >> 5, cz >> 5 });
            check(sameVoxels(*again, *first), "чанк дерева, построенный заново, — тот же");
        }

        // ---- Ствол есть, и он полый ----
        {
            int wall = 0;
            const i32 dir[4][2] = { { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 } };
            for (const auto& d : dir)
                if (at(cx + d[0] * 7, ground + 12, cz + d[1] * 7) == world::WOOD) ++wall;
            check(wall == 4, "стена ствола на месте со всех сторон");
        }
        check(at(cx, ground + 4, cz) == world::AIR, "внутри пусто");

        // ---- Вход ----
        //
        // Сторона входа у каждого дерева своя: проём ищем по четырём.
        {
            bool entrance = false;
            const i32 dir[4][2] = { { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 } };
            for (const auto& d : dir) {
                bool open = true;
                for (i32 t = 1; t <= 13 && open; ++t)
                    for (i32 y = ground; y <= ground + 2; ++y)
                        if (solid(cx + d[0] * t, y, cz + d[1] * t)) open = false;
                if (open) entrance = true;
            }
            check(entrance, "вход прорезан насквозь через стену");
        }

        // ---- Подъём ----
        //
        // Обход клеток, где можно стоять (твёрдое под ногами, два свободных
        // над ним), шагом на соседа по стороне вверх, вниз или вровень — с
        // запасом над головой: тело — два блока, на подъём — три.
        const i32 Y0 = ground - 2, Y1 = site.center.y + 10;
        const i32 SX = 2 * REACH + 1, SY = Y1 - Y0 + 1;
        auto stand = [&](i32 x, i32 y, i32 z) {
            return solid(x, y - 1, z) && !solid(x, y, z) && !solid(x, y + 1, z);
        };
        auto walk = [&](bool lowOutside) {
            std::vector<u8> seen((usize)SX * SX * SY, 0);
            std::vector<glm::ivec3> q;
            auto idx = [&](i32 x, i32 y, i32 z) {
                return ((usize)(y - Y0) * SX + (usize)(z - cz + REACH)) * SX + (usize)(x - cx + REACH);
            };
            const glm::ivec3 start{ cx, ground, cz };
            if (!stand(start.x, start.y, start.z)) return seen;
            seen[idx(start.x, start.y, start.z)] = 1;
            q.push_back(start);
            for (usize head = 0; head < q.size(); ++head) {
                const glm::ivec3 p = q[head];
                const i32 dir[4][2] = { { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 } };
                for (const auto& d : dir)
                    for (i32 dy = -1; dy <= 1; ++dy) {
                        const glm::ivec3 n{ p.x + d[0], p.y + dy, p.z + d[1] };
                        if (std::abs(n.x - cx) > REACH || std::abs(n.z - cz) > REACH) continue;
                        if (n.y <= Y0 || n.y + 2 > Y1) continue;
                        // Снаружи у земли не ходим: выход на ветвь должен
                        // начаться изнутри, а не с корней.
                        if (!lowOutside) {
                            const i32 ox = n.x - cx, oz = n.z - cz;
                            if (ox * ox + oz * oz > 13 * 13 && n.y < ground + 12) continue;
                        }
                        if (seen[idx(n.x, n.y, n.z)] || !stand(n.x, n.y, n.z)) continue;
                        if (dy > 0 && solid(p.x, p.y + 2, p.z)) continue;          // голова при подъёме
                        if (dy < 0 && solid(n.x, n.y + 2, n.z)) continue;          // и при спуске
                        seen[idx(n.x, n.y, n.z)] = 1;
                        q.push_back(n);
                    }
            }
            return seen;
        };
        auto reached = [&](const std::vector<u8>& seen, i32 x, i32 y, i32 z) {
            if (seen.empty() || y <= Y0 || y > Y1) return false;
            return seen[((usize)(y - Y0) * SX + (usize)(z - cz + REACH)) * SX + (usize)(x - cx + REACH)] != 0;
        };

        const i32 topDy = site.center.y - 1 - ground;   // пол верхнего зала
        check(topDy > 30, "зал наверху, а не у земли");
        check(stand(cx, ground, cz), "у подножия шахты есть пол");

        const std::vector<u8> all = walk(true);
        check(reached(all, cx, site.center.y, cz), "подъём непрерывен от земли до верхнего зала");
        {
            bool outside = false;
            for (i32 z = cz - REACH; z <= cz + REACH && !outside; ++z)
                for (i32 x = cx - REACH; x <= cx + REACH && !outside; ++x) {
                    const i32 ox = x - cx, oz = z - cz;
                    if (ox * ox + oz * oz < 16 * 16) continue;
                    for (i32 y = ground - 2; y <= ground + 2 && !outside; ++y)
                        if (reached(all, x, y, z)) outside = true;
                }
            check(outside, "и из шахты выходят наружу через вход");
        }
        {
            const std::vector<u8> inner = walk(false);
            i32 best = -1;
            for (i32 y = ground + 12; y <= Y1; ++y)
                for (i32 z = cz - REACH; z <= cz + REACH; ++z)
                    for (i32 x = cx - REACH; x <= cx + REACH; ++x) {
                        const i32 ox = x - cx, oz = z - cz;
                        // Снаружи ствола: он не шире 11 блоков от оси.
                        if (ox * ox + oz * oz >= 12 * 12 && reached(inner, x, y, z)) best = std::max(best, y - ground);
                    }
            char m[120];
            std::snprintf(m, sizeof(m), "с яруса на ветвь: выше всего снаружи ствола — %d над землёй", best);
            check(true, m);
            check(best >= 12, "с яруса окно выводит на ветвь");
        }

        // ---- Ширина ----
        //
        // На каждой высоте подъёма — две клетки шахты рядом, где можно
        // стоять: подъём не уже двух блоков.
        {
            i32 narrow = -1;
            for (i32 dy = 0; dy < topDy && narrow < 0; ++dy) {
                bool pair = false;
                for (i32 dz = -7; dz <= 7 && !pair; ++dz)
                    for (i32 dx = -7; dx <= 7 && !pair; ++dx) {
                        if (dx * dx + dz * dz > 49) continue;
                        if (!stand(cx + dx, ground + dy + 1, cz + dz)) continue;
                        if (stand(cx + dx + 1, ground + dy + 1, cz + dz) ||
                            stand(cx + dx, ground + dy + 1, cz + dz + 1)) pair = true;
                    }
                if (!pair) narrow = dy;
            }
            if (narrow >= 0) std::printf("       подъём уже двух клеток на высоте %d над землёй\n", narrow);
            check(narrow < 0, "подъём шириной не меньше двух клеток");
        }

        // ---- Верхний зал ----
        check(at(cx, site.center.y, cz) == world::AIR ||
              at(cx, site.center.y, cz) == world::LANTERN,
              "в зале есть куда встать");
        check(solid(cx, site.center.y - 1, cz), "и под ногами пол, а не пустота");
        check(at(cx, site.center.y + 3, cz) == world::AIR, "и потолок не на голове");

        // ---- Пандус-ветвь снаружи ----
        //
        // От окна нижнего яруса к окну верхнего — обходом клеток вне
        // шахты (дальше 6,2 от оси; шахта не шире 6): только снаружи.
        const world::TreeDungeonLayout lay = world::treeDungeonLayout(site.seed);
        if (lay.rampTo > lay.rampFrom) {
            auto nearAngle = [&](i32 x, i32 z, f32 a) {
                const i32 ox = x - cx, oz = z - cz;
                const f32 r2 = (f32)(ox * ox + oz * oz);
                if (r2 < 6.5f * 6.5f || r2 > 11.5f * 11.5f) return false;
                f32 d = std::atan2((f32)oz, (f32)ox) - a;
                while (d > 3.1415927f) d -= 6.2831853f;
                while (d < -3.1415927f) d += 6.2831853f;
                return std::fabs(d) < 0.3f;
            };
            std::vector<u8> seen((usize)SX * SX * SY, 0);
            std::vector<glm::ivec3> q;
            auto idx = [&](i32 x, i32 y, i32 z) {
                return ((usize)(y - Y0) * SX + (usize)(z - cz + REACH)) * SX + (usize)(x - cx + REACH);
            };
            const i32 yFrom = ground + lay.rampFrom + 1, yTo = ground + lay.rampTo + 1;
            for (i32 z = cz - 12; z <= cz + 12; ++z)
                for (i32 x = cx - 12; x <= cx + 12; ++x)
                    if (nearAngle(x, z, lay.rampAngleFrom) && stand(x, yFrom, z)) {
                        seen[idx(x, yFrom, z)] = 1;
                        q.push_back({ x, yFrom, z });
                    }
            bool top = false;
            for (usize head = 0; head < q.size() && !top; ++head) {
                const glm::ivec3 p = q[head];
                if (p.y == yTo && nearAngle(p.x, p.z, lay.rampAngleTo)) top = true;
                const i32 dir[4][2] = { { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 } };
                for (const auto& d : dir)
                    for (i32 dy = -1; dy <= 1; ++dy) {
                        const glm::ivec3 n{ p.x + d[0], p.y + dy, p.z + d[1] };
                        const i32 ox = n.x - cx, oz = n.z - cz;
                        if (ox * ox + oz * oz <= 38 || std::abs(ox) > REACH || std::abs(oz) > REACH) continue;
                        if (n.y <= Y0 || n.y + 2 > Y1 || seen[idx(n.x, n.y, n.z)]) continue;
                        if (!stand(n.x, n.y, n.z)) continue;
                        if (dy > 0 && solid(p.x, p.y + 2, p.z)) continue;
                        if (dy < 0 && solid(n.x, n.y + 2, n.z)) continue;
                        seen[idx(n.x, n.y, n.z)] = 1;
                        q.push_back(n);
                    }
            }
            char m[160];
            std::snprintf(m, sizeof(m), "пандус-ветвь снаружи: с яруса %d на ярус %d, %s", lay.rampFrom,
                          lay.rampTo, top ? "пройден" : "не пройден");
            check(!q.empty() && top, m);
        }
    };
    for (usize i = 0; i < trees.size() && i < 3; ++i) climbTree(trees[i]);
}

// ------------------------------------------------------------
void testDesertGrowsCactus() {
    group("мир: кактус сделан из кактуса");

    world::blocks();
    items::items();

    check(world::blocks().get(world::CACTUS).isSolid,
          "блок кактуса есть в реестре и он твёрдый");
    check(items::items().blockToItem(world::CACTUS) == items::ITEM_CACTUS,
          "и у него есть предмет: сломанный кактус не пропадает");

    // Чанк строится целиком и на месте, той же функцией, что и в игре:
    // планировщик задач для этого не нужен, а результат детерминирован
    // по (seed, координате чанка).
    //
    // Кактус теперь — модель из мелких вокселей, а в сетке мира от
    // него стоит невидимый столб CACTUS_CORE: на нём столкновение и
    // добыча. Кактусы в пустыне редки (доля клеток 0.035, рощами), и
    // полтора десятка пустынных чанков ничего не докажут — поэтому
    // обход идёт по сотням.
    constexpr u64 SEED = 0xCAC705ULL;
    world::ChunkManager mgr(SEED, 1);
    const auto& gen = mgr.generator();

    constexpr usize WANT_CHUNKS = 80;
    usize desertChunks = 0, withCactus = 0, cactusVoxels = 0, cactusModels = 0;
    std::vector<world::TerrainGenerator::Column> cols;

    for (i32 cz = -64; cz <= 64 && desertChunks < WANT_CHUNKS; ++cz) {
        for (i32 cx = -64; cx <= 64 && desertChunks < WANT_CHUNKS; ++cx) {
            const i32 midX = cx * world::CHUNK_SIZE + world::CHUNK_SIZE / 2;
            const i32 midZ = cz * world::CHUNK_SIZE + world::CHUNK_SIZE / 2;
            if (gen.biomeAt(midX, midZ) != world::Desert) continue;
            ++desertChunks;

            auto chunk = std::make_unique<world::Chunk>();
            chunk->coord = { cx, 0, cz };
            world::computeChunkColumns(gen, cx, cz, cols);
            world::generateChunkVoxels(*chunk, gen, cols.data(), SEED);

            usize here = 0;
            for (const auto& f : chunk->flora) {
                if (f.kind != world::FloraKind::Cactus) continue;
                ++here;
                ++cactusModels;
                for (i32 k = 0; k < f.trunk; ++k)
                    if (chunk->at(f.lx, f.y + k, f.lz) == world::CACTUS_CORE) ++cactusVoxels;
            }
            if (here) ++withCactus;
        }
    }

    std::printf("       пустынных чанков %zu, с кактусом %zu, кактусов %zu, блоков стебля %zu\n",
                desertChunks, withCactus, cactusModels, cactusVoxels);
    check(desertChunks == WANT_CHUNKS, "пустынные чанки нашлись");
    check(cactusModels > 0, "в пустыне вырос кактус");
    // Стебель — кактус, а не дерево: столб CACTUS_CORE, из которого
    // выходит кактус, а не древесина.
    check(cactusVoxels >= cactusModels, "и стебель у него из кактуса");
    check(items::items().blockToItem(world::CACTUS_CORE) == items::ITEM_CACTUS,
          "срубленный, он даёт кактус");
    check(withCactus >= 2, "и не в одном-единственном чанке на весь обход");
}

// ------------------------------------------------------------
// Дорога обходит широкую воду (решение автора 22 октября 2026)
// ------------------------------------------------------------
//
// Мост кладётся только через русло не длиннее ROAD_BRIDGE_MAX, и дорога
// через озеро или широкую реку уходила в воду бродом. Теперь путь
// дороги — ломаная (RoadLink::path): прямая остаётся прямой, пока каждая
// её переправа — мост; иначе изломы уводят её к узкому месту или вокруг
// озера. Изломы — на суше, за деревней, в своих ячейках.
void testRoadsAroundWideWater() {
    group("дорога обходит широкую воду: без брода, изломы на суше, за деревней, в своих ячейках");

    world::blocks();
    u32 roads = 0, straight = 0, straightKept = 0, wide = 0, around = 0, fordless = 0, bends = 0,
        bendsDry = 0, bendsFar = 0, inCells = 0, ends = 0;
    const i64 keep2 = (i64)world::ROAD_BEND_FROM_WELL * world::ROAD_BEND_FROM_WELL;
    for (u64 seed : { 0x71A6Eull, 12648430ull, 4242ull, 777ull }) {
        world::TerrainGenerator gen(seed);
        std::set<std::pair<std::pair<i32, i32>, std::pair<i32, i32>>> seen;
        auto look = [&](const world::RoadLink& r, i32 x0, i32 z0, i32 x1, i32 z1) {
            if (!seen.insert({ { r.a.x, r.a.y }, { r.b.x, r.b.y } }).second) return;
            ++roads;
            const glm::ivec2 from{ r.from.x, r.from.z }, to{ r.to.x, r.to.z };
            if (r.path.size() >= 2 && r.path.front() == from && r.path.back() == to) ++ends;
            bool all = r.path.size() >= 2;
            for (usize k = 1; all && k < r.path.size(); ++k)
                all = world::roadSegmentBridged(gen, r.path[k - 1], r.path[k]);
            if (all) ++fordless;
            if (world::roadSegmentBridged(gen, from, to)) {
                ++straight;
                if (r.path.size() == 2) ++straightKept;
            } else {
                ++wide;
                if (all && r.path.size() > 2) ++around;
            }
            bool inside = true;
            for (usize k = 0; k < r.path.size(); ++k) {
                const glm::ivec2 p = r.path[k];
                inside = inside && p.x >= x0 && p.x <= x1 && p.y >= z0 && p.y <= z1;
                if (k == 0 || k + 1 == r.path.size()) continue;
                ++bends;
                if (world::roadWaterTop(gen, gen.column(p.x, p.y), p.x, p.y) < 0) ++bendsDry;
                const i64 fa = (i64)(p.x - from.x) * (p.x - from.x) + (i64)(p.y - from.y) * (p.y - from.y);
                const i64 fb = (i64)(p.x - to.x) * (p.x - to.x) + (i64)(p.y - to.y) * (p.y - to.y);
                if (fa >= keep2 && fb >= keep2) ++bendsFar;
            }
            if (inside) ++inCells;
        };
        constexpr i32 B = world::SUPER_CHUNK_BLOCKS;
        for (i32 rz = -3; rz <= 3; ++rz)
            for (i32 rx = -3; rx <= 3; ++rx) {
                const i32 x0 = world::regionFirstCell(rx), z0 = world::regionFirstCell(rz);
                for (const world::RoadLink& r : world::regionRoads(rx, rz, seed, &gen))
                    look(r, x0 * B, z0 * B, (x0 + world::REGION_CELLS) * B - 1, (z0 + world::REGION_CELLS) * B - 1);
                // Дороги через границу региона — в пределах двух ячеек.
                for (i32 sx = x0; sx < x0 + world::REGION_CELLS; ++sx)
                    for (i32 sz = z0; sz < z0 + world::REGION_CELLS; ++sz) {
                        std::vector<world::RoadLink> from;
                        world::roadsFrom(sx, sz, seed, &gen, from);
                        for (const world::RoadLink& r : from)
                            if (!r.inRegion)
                                look(r, std::min(r.a.x, r.b.x) * B, std::min(r.a.y, r.b.y) * B,
                                     (std::max(r.a.x, r.b.x) + 1) * B - 1, (std::max(r.a.y, r.b.y) + 1) * B - 1);
                    }
            }
    }
    char m[320];
    std::snprintf(m, sizeof(m), "дорог %u: концы — колодцы %u, без брода %u; прямых с мостами %u, из них "
                  "прямыми и остались %u; прямая ушла бы в воду шире моста у %u, обходят её %u", roads, ends,
                  fordless, straight, straightKept, wide, around);
    check(roads > 100 && ends == roads && fordless == roads && straightKept == straight && wide > 0 &&
              around == wide, m);
    std::snprintf(m, sizeof(m), "изломов %u: на суше %u, дальше %d блоков от колодцев %u; путь в своих "
                  "ячейках у %u дорог из %u", bends, bendsDry, world::ROAD_BEND_FROM_WELL, bendsFar,
                  inCells, roads);
    check(bends > 0 && bendsDry == bends && bendsFar == bends && inCells == roads, m);

    // Путник в мире идёт по изломам (NpcAI::road): доля пути — точка на
    // ломаной, первый излом впереди — тот, до которого ещё не дошли.
    {
        const std::vector<glm::vec3> path{ { 0.f, 5.f, 0.f }, { 100.f, 5.f, 0.f }, { 100.f, 5.f, 100.f },
                                           { 200.f, 5.f, 100.f } };
        std::vector<glm::vec3> bendsAt;
        const glm::vec3 mid = settlement::alongRoad(path, 0.5f);
        const u32 n0 = settlement::roadBends(path, 0.f, bendsAt);
        const u32 nMid = settlement::roadBends(path, 0.5f, bendsAt);
        const u32 nEnd = settlement::roadBends(path, 1.f, bendsAt);
        check(glm::length(mid - glm::vec3(100.f, 5.f, 50.f)) < 0.01f && bendsAt.size() == 2 && n0 == 0 &&
                  nMid == 1 && nEnd == 2 && settlement::alongRoad(path, 1.f) == path.back(),
              "доля пути — точка на ломаной; первый излом впереди — по пройденному");
    }
}

// ------------------------------------------------------------
// Дороги региона (этап 4, шаг 4.3)
// ------------------------------------------------------------
//
// Деревня — в каждой пятой ячейке, и дорог между соседними ячейками
// выходило 0,83 на регион при трёх деревнях. Теперь деревни региона
// связаны остовом по расстоянию между колодцами, а прежние дороги — на
// месте (world::regionRoads). Одно правило — для камня, улицы под
// дорогой, обхода леса, посыльных и обмена.
void testRegionRoads() {
    group("дороги региона: каждая деревня связана, прежние дороги на месте, камень по вокселям");

    world::blocks();
    using slicecheck::Voxels;
    using slicecheck::dist2;

    // ---- 1. Связность и прежние дороги ----
    //
    // Пути без брода нет — нет и дороги (решение автора 23 октября
    // 2026): деревни, которые разделила вода, остов связывает через
    // другие, а где нельзя — между частями сети прямая уходит в воду
    // шире моста.
    i32 regions = 0, connected = 0, adjacentKept = 0, adjacent = 0, added = 0, crossOk = 0, cross = 0;
    i32 apartByWater = 0, apartDry = 0, adjacentWet = 0, crossWet = 0;
    bool same = true;
    for (u64 seed : { 0x71A6Eull, 12648430ull, 0xC0FFEEull }) {
        world::TerrainGenerator gen(seed), gen2(seed);
        for (i32 rz = -3; rz <= 3; ++rz)
            for (i32 rx = -3; rx <= 3; ++rx) {
                std::vector<glm::ivec2> vs;
                const i32 x0 = world::regionFirstCell(rx), z0 = world::regionFirstCell(rz);
                for (i32 sx = x0; sx < x0 + world::REGION_CELLS; ++sx)
                    for (i32 sz = z0; sz < z0 + world::REGION_CELLS; ++sz)
                        if (world::villageAt(sx, sz, seed, &gen).exists) vs.push_back({ sx, sz });
                if (vs.size() < 2) continue;
                ++regions;
                const std::vector<world::RoadLink> roads = world::regionRoads(rx, rz, seed, &gen);
                // Тот же мир в другом сеансе — та же сеть, в том же порядке.
                const std::vector<world::RoadLink>& again = world::regionRoads(rx, rz, seed, &gen2);
                same = same && again.size() == roads.size();
                for (usize i = 0; same && i < roads.size(); ++i)
                    same = roads[i].a == again[i].a && roads[i].b == again[i].b &&
                           roads[i].from == again[i].from && roads[i].to == again[i].to &&
                           roads[i].path == again[i].path;

                std::map<std::pair<i32, i32>, i32> comp;
                for (usize i = 0; i < vs.size(); ++i) comp[{ vs[i].x, vs[i].y }] = (i32)i;
                std::vector<i32> parent(vs.size());
                for (usize i = 0; i < parent.size(); ++i) parent[i] = (i32)i;
                auto find = [&](i32 x) {
                    while (parent[x] != x) x = parent[x] = parent[parent[x]];
                    return x;
                };
                bool inside = true;
                for (const world::RoadLink& r : roads) {
                    const auto ia = comp.find({ r.a.x, r.a.y }), ib = comp.find({ r.b.x, r.b.y });
                    inside = inside && r.inRegion && ia != comp.end() && ib != comp.end();
                    if (ia != comp.end() && ib != comp.end()) parent[find(ia->second)] = find(ib->second);
                    if (std::abs(r.a.x - r.b.x) + std::abs(r.a.y - r.b.y) != 1) ++added;
                }
                bool one = inside;
                for (usize i = 1; i < vs.size(); ++i) one = one && find((i32)i) == find(0);
                if (one) ++connected;
                else if (inside) {
                    bool wet = true;
                    for (usize i = 0; i < vs.size(); ++i)
                        for (usize j = i + 1; j < vs.size(); ++j)
                            if (find((i32)i) != find((i32)j)) {
                                const glm::ivec3 ci = world::villageAt(vs[i].x, vs[i].y, seed, &gen).center;
                                const glm::ivec3 cj = world::villageAt(vs[j].x, vs[j].y, seed, &gen).center;
                                wet = wet && !world::roadSegmentBridged(gen, { ci.x, ci.z }, { cj.x, cj.z });
                            }
                    ++(wet ? apartByWater : apartDry);
                }
                // Дороги соседних ячеек: внутри региона — в сети,
                // через границу — у roadsFrom, без обмена.
                for (usize i = 0; i < vs.size(); ++i)
                    for (usize j = i + 1; j < vs.size(); ++j) {
                        const glm::ivec2 d = vs[i] - vs[j];
                        if (std::abs(d.x) + std::abs(d.y) != 1) continue;
                        ++adjacent;
                        bool kept = false;
                        for (const world::RoadLink& r : roads)
                            if ((r.a == vs[i] && r.b == vs[j]) || (r.a == vs[j] && r.b == vs[i])) {
                                kept = true;
                                break;
                            }
                        if (kept) ++adjacentKept;
                        else {
                            const glm::ivec3 ci = world::villageAt(vs[i].x, vs[i].y, seed, &gen).center;
                            const glm::ivec3 cj = world::villageAt(vs[j].x, vs[j].y, seed, &gen).center;
                            if (!world::roadSegmentBridged(gen, { ci.x, ci.z }, { cj.x, cj.z })) ++adjacentWet;
                        }
                    }
                for (const glm::ivec2 v : vs) {
                    static const i32 SIDE[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
                    for (const auto& sd : SIDE) {
                        const glm::ivec2 n{ v.x + sd[0], v.y + sd[1] };
                        if (world::regionOfCell(n.x) == rx && world::regionOfCell(n.y) == rz) continue;
                        if (!world::villageAt(n.x, n.y, seed, &gen).exists) continue;
                        ++cross;
                        std::vector<world::RoadLink> from;
                        world::roadsFrom(v.x, v.y, seed, &gen, from);
                        bool found = false;
                        for (const world::RoadLink& r : from)
                            if (!r.inRegion && (r.a == n || r.b == n)) { found = true; break; }
                        if (found) ++crossOk;
                        else {
                            const glm::ivec3 ca = world::villageAt(v.x, v.y, seed, &gen).center;
                            const glm::ivec3 cb = world::villageAt(n.x, n.y, seed, &gen).center;
                            if (!world::roadSegmentBridged(gen, { ca.x, ca.z }, { cb.x, cb.z })) ++crossWet;
                        }
                    }
                }
            }
    }
    char m[320];
    std::snprintf(m, sizeof(m), "регионов с двумя деревнями и больше %d: связаны целиком %d, "
                  "разделены водой %d, разделены сушей %d; новых дорог %d, дорог соседних ячеек на "
                  "месте %d из %d (нет — за водой без обхода: %d)", regions, connected, apartByWater,
                  apartDry, added, adjacentKept, adjacent, adjacentWet);
    check(regions > 50 && apartDry == 0 && connected + apartByWater == regions && connected * 10 >= regions * 9 &&
              adjacentKept + adjacentWet == adjacent && added > regions / 2, m);
    std::snprintf(m, sizeof(m), "дороги через границу регионов на месте и без обмена: %d из %d "
                  "(нет — за водой без обхода: %d)", crossOk, cross, crossWet);
    check(crossOk + crossWet == cross && crossOk * 10 >= cross * 9 && cross > 0, m);
    check(same, "та же сеть в другом сеансе — в том же порядке");

    // ---- 2. Новые дороги — камень по вокселям, деревня их не загораживает ----
    //
    // Длинная дорога проходит и сквозь чужую постройку — руину, сторожку
    // подземелья — как и прежние; а вот дом, двор, фонарь и станок
    // деревни на конце дороги стоять на ней не должны.
    {
        constexpr u64 SEED = 0x71A6E;
        world::TerrainGenerator gen(SEED);
        i32 roads = 0, villageClear = 0, pavedAll = 0;
        for (i32 rz = -1; rz <= 1 && roads < 10; ++rz)
            for (i32 rx = -1; rx <= 1 && roads < 10; ++rx)
                for (const world::RoadLink& r : world::regionRoads(rx, rz, SEED, &gen)) {
                    if (std::abs(r.a.x - r.b.x) + std::abs(r.a.y - r.b.y) == 1 || roads >= 10) continue;
                    ++roads;
                    Voxels v{ gen, SEED, {}, {} };
                    const glm::ivec3 a = r.from, b = r.to;
                    i32 inVillage = 0, paved = 0, wet = 0, points = 0;
                    // По ломаной пути: где прямая ушла бы в широкую воду,
                    // дорога её обходит (RoadLink::path).
                    for (usize sg = 1; sg < r.path.size(); ++sg)
                    for (i32 i = 0, dx = r.path[sg].x - r.path[sg - 1].x, dz = r.path[sg].y - r.path[sg - 1].y,
                             steps = std::max(1, std::max(std::abs(dx), std::abs(dz)));
                         i <= steps; ++i) {
                        const i32 x = r.path[sg - 1].x + dx * i / steps, z = r.path[sg - 1].y + dz * i / steps;
                        const i64 da = dist2({ x, 0, z }, a), db = dist2({ x, 0, z }, b);
                        if (da < 16 || db < 16) continue;
                        ++points;
                        const i32 s = gen.reliefHeight(x, z);
                        bool here = false;
                        for (i32 y = s - 8; y <= s + 12 && !here; ++y) {
                            switch (v.at(x, y, z)) {
                                case world::WOOD: case world::LEAVES: case world::PLANK:
                                case world::THATCH: case world::GLASS: case world::LANTERN:
                                case world::BRICK: case world::TORCH: case world::TRUNK:
                                case world::WORKBENCH: case world::ANVIL: case world::ALCHEMY_TABLE:
                                case world::ENCHANT_ALTAR:
                                    here = true;
                                    break;
                                default:
                                    break;
                            }
                        }
                        // Деревня — в 60 блоках от своего колодца.
                        if (here && (da < 60 * 60 || db < 60 * 60)) ++inVillage;
                        i32 g = s + 12;
                        while (g > 0 && !v.solid(x, g, z) && v.at(x, g, z) != world::WATER) --g;
                        // Настил моста (3.3.4, шаг 7.3) — тоже дорога.
                        paved += v.at(x, g, z) == world::STONE || v.at(x, g, z) == world::PLANK ? 1 : 0;
                        wet   += v.at(x, g, z) == world::WATER ? 1 : 0;
                    }
                    if (inVillage == 0) ++villageClear;
                    // Брода нет: над водой — настил моста.
                    if (points > 0 && paved * 100 >= points * 90 && wet == 0) ++pavedAll;
                }
        std::snprintf(m, sizeof(m), "новых дорог по вокселям %d: деревня на конце не загораживает %d, "
                      "мощено девять десятых и больше, в воде ни шага — %d", roads, villageClear, pavedAll);
        check(roads >= 6 && villageClear == roads && pavedAll == roads, m);
    }

    // Указатели у выходов дорог из деревень (3.3.4, шаг 7.1; решение
    // автора 21 октября 2026): столб с доской сбоку от дороги, доска —
    // вдоль дороги к деревне на другом конце; в воде указателя нет.
    // Подпись под прицелом находит его по колонке — и столба, и доски.
    {
        constexpr u64 SEED = 0x71A6E;
        world::TerrainGenerator gen(SEED);
        Voxels v{ gen, SEED, {}, {} };
        u32 signs = 0, standing = 0, wet = 0, pointing = 0, found = 0, beside = 0;
        for (i32 rz = -1; rz <= 1 && signs < 16; ++rz)
            for (i32 rx = -1; rx <= 1 && signs < 16; ++rx)
                for (const world::RoadLink& r : world::regionRoads(rx, rz, SEED, &gen)) {
                    world::RoadSign s[2];
                    const u32 n = world::roadSigns(r, s);
                    for (u32 i = 0; i < n && signs < 16; ++i) {
                        ++signs;
                        const glm::ivec2 p = s[i].post, b = p + s[i].step;
                        const i32 g = gen.reliefHeight(p.x, p.y);
                        // В воде и у самой воды указатель не ставится
                        // (FeatureContext::groundAt: русло, берег, коса).
                        const auto hc = gen.hydrology().column(p.x, p.y, gen.column(p.x, p.y).surface);
                        if (hc.waterTop >= 0 || hc.bank || hc.bar) ++wet;
                        for (i32 y = g - 8; y <= g + 8; ++y)
                            if (v.at(p.x, y, p.y) == world::WOOD && v.at(p.x, y + 1, p.y) == world::WOOD &&
                                v.at(p.x, y + 2, p.y) == world::WOOD && v.at(b.x, y + 1, b.y) == world::PLANK &&
                                v.at(b.x, y + 2, b.y) == world::PLANK && !v.solid(p.x, y + 3, p.y)) {
                                ++standing;
                                break;
                            }
                        // Доска — вдоль дороги к первому излому от своей
                        // деревни (у прямой — к колодцу на другом конце).
                        const bool fromA = s[i].toWell == r.to;
                        const glm::ivec3 here = fromA ? r.from : r.to;
                        const glm::ivec2 next = r.leaving(fromA ? r.a : r.b);
                        const glm::ivec2 to{ next.x - p.x, next.y - p.y };
                        if (s[i].step.x * to.x + s[i].step.y * to.y > 0) ++pointing;
                        world::RoadSign a{}, c{};
                        if (world::roadSignAt(p.x, p.y, SEED, &gen, a) && world::roadSignAt(b.x, b.y, SEED, &gen, c) &&
                            a.post == p && c.post == p && a.toWell == s[i].toWell)
                            ++found;
                        // Не на дороге: до её оси по поперечной — больше
                        // полуширины.
                        const i32 ddx = next.x - here.x, ddz = next.y - here.z;
                        const bool alongX = std::abs(ddx) >= std::abs(ddz);
                        const i32 steps = std::max(std::abs(ddx), std::abs(ddz));
                        const i32 k = alongX ? std::abs(p.x - here.x) : std::abs(p.y - here.z);
                        const i32 axis = alongX ? here.z + ddz * k / steps : here.x + ddx * k / steps;
                        if (std::abs((alongX ? p.y : p.x) - axis) > 1) ++beside;
                    }
                }
        std::snprintf(m, sizeof(m), "указателей %u: стоят %u, у воды %u, доска к своей деревне %u, "
                      "находятся по колонке %u, сбоку от дороги %u", signs, standing, wet, pointing, found,
                      beside);
        check(signs >= 8 && pointing == signs && found == signs && beside == signs &&
                  standing + wet == signs && standing * 2 >= signs, m);
    }

    // Мосты (3.3.4, шаг 7.3; решение автора 21 октября 2026): дорога не
    // обрывается у воды — над каждым шагом через русло не длиннее
    // ROAD_BRIDGE_MAX, у которого суша по обе стороны, лежит настил выше
    // воды.
    {
        constexpr u64 SEED = 0x71A6E;
        world::TerrainGenerator gen(SEED);
        Voxels v{ gen, SEED, {}, {} };
        auto waterTop = [&](i32 x, i32 z) { return world::roadWaterTop(gen, gen.column(x, z), x, z); };
        u32 bridges = 0, decked = 0, steps = 0;
        for (i32 rz = -2; rz <= 2 && bridges < 6; ++rz)
            for (i32 rx = -2; rx <= 2 && bridges < 6; ++rx)
                for (const world::RoadLink& r : world::regionRoads(rx, rz, SEED, &gen))
                for (usize sg = 1; sg < r.path.size(); ++sg) {
                    const glm::ivec2 p0 = r.path[sg - 1];
                    const i32 dx = r.path[sg].x - p0.x, dz = r.path[sg].y - p0.y;
                    const i32 n = std::max(std::abs(dx), std::abs(dz));
                    if (n <= 0) continue;
                    auto at = [&](i32 i) { return glm::ivec2(p0.x + dx * i / n, p0.y + dz * i / n); };
                    for (i32 i = 1; i < n && bridges < 6; ) {
                        if (waterTop(at(i).x, at(i).y) < 0) { ++i; continue; }
                        i32 j = i;
                        while (j < n && waterTop(at(j).x, at(j).y) >= 0) ++j;
                        const i32 first = i, last = j - 1;
                        i = j;
                        if (last >= n - 1 || last - first + 1 > world::ROAD_BRIDGE_MAX) continue;
                        ++bridges;
                        bool all = true;
                        for (i32 k = first; k <= last; ++k) {
                            const glm::ivec2 p = at(k);
                            const i32 w = waterTop(p.x, p.y);
                            bool deck = false;
                            for (i32 y = w + 1; y <= w + 14 && !deck; ++y)
                                deck = v.at(p.x, y, p.y) == world::PLANK;
                            ++steps;
                            all = all && deck;
                        }
                        if (all) ++decked;
                    }
                }
        std::snprintf(m, sizeof(m), "мостов %u (шагов над водой %u): настил выше воды на всех — %u",
                      bridges, steps, decked);
        check(bridges >= 1 && decked == bridges, m);
    }

    // Дым над деревней (3.3.4, шаг 7.4): трубы — те, что построены
    // (villageChimneys — план того же дома), под точкой дыма — верх
    // трубы, над ней — воздух.
    {
        constexpr u64 SEED = 0x71A6E;
        world::TerrainGenerator gen(SEED);
        Voxels v{ gen, SEED, {}, {} };
        u32 villages = 0, chimneys = 0, real = 0;
        for (i32 sz = -3; sz <= 3 && villages < 4; ++sz)
            for (i32 sx = -3; sx <= 3 && villages < 4; ++sx) {
                if (!world::villageAt(sx, sz, SEED, &gen).exists) continue;
                ++villages;
                for (const glm::ivec3& c : world::villageChimneys(sx, sz, SEED, gen)) {
                    ++chimneys;
                    if (v.solid(c.x, c.y - 1, c.z) && v.solid(c.x, c.y - 2, c.z) &&
                        v.at(c.x, c.y, c.z) == world::AIR)
                        ++real;
                }
            }
        std::snprintf(m, sizeof(m), "деревень %u, труб %u, над настоящей трубой %u", villages, chimneys, real);
        check(villages >= 2 && chimneys >= villages && real == chimneys, m);
        check(&world::villageChimneys(0, 0, SEED, gen) == &world::villageChimneys(0, 0, SEED, gen),
              "трубы деревни считаются один раз (память на поток)");
    }

    // Приметы логова (3.3.4, шаг 7.2; решение автора 21 октября 2026):
    // в середине — разрытая земля, вытоптанная трава и кости, и ничего не
    // растёт. На костяном поле костей больше.
    {
        constexpr u64 SEED = 0x71A6E;
        world::TerrainGenerator gen(SEED);
        Voxels v{ gen, SEED, {}, {} };
        u32 lairs = 0, marked = 0, plantsInCore = 0;
        u32 bonesOf[2] = { 0, 0 }, coreOf[2] = { 0, 0 };   // [0] — прочие, [1] — костяное поле
        std::vector<world::LairSite> seen;
        // Логов — восемь и хотя бы одно костяное поле среди них: сравнение
        // костей не должно молча пропускаться.
        auto enough = [&] { return lairs >= 8 && coreOf[0] > 0 && coreOf[1] > 0; };
        for (i32 sz = -12; sz <= 12 && !enough(); ++sz)
            for (i32 sx = -12; sx <= 12 && !enough(); ++sx) {
                const world::LairSite l = world::lairAt(sx, sz, SEED, &gen);
                if (!l.exists) continue;
                if (lairs >= 8 && (l.kind == world::LairKind::Skeletons) == (coreOf[1] > 0)) continue;
                ++lairs;
                seen.push_back(l);
                const u32 k = l.kind == world::LairKind::Skeletons ? 1u : 0u;
                u32 dug = 0, trampled = 0, bones = 0;
                const i32 R = world::LAIR_SIGN_RADIUS;
                for (i32 x = l.center.x - R; x <= l.center.x + R; ++x)
                    for (i32 z = l.center.z - R; z <= l.center.z + R; ++z) {
                        if (!world::inLairCore(l, x, z)) continue;
                        const i32 g0 = gen.reliefHeight(x, z);
                        for (i32 y = g0 + 6; y >= g0 - 8; --y) {
                            const u16 b = v.at(x, y, z);
                            if (b == world::AIR || b == world::PROP_BONES) {
                                if (b == world::PROP_BONES) ++bones;
                                continue;
                            }
                            dug += b == world::DIRT ? 1u : 0u;
                            trampled += b == world::DRY_GRASS ? 1u : 0u;
                            ++coreOf[k];
                            break;
                        }
                    }
                bonesOf[k] += bones;
                if (dug > 0 && trampled > 0 && bones > 0) ++marked;
            }
        for (const auto& [cc, ch] : v.chunks)
            for (const world::FloraInstance& f : ch->flora) {
                const i32 x = cc.first * world::CHUNK_SIZE + f.lx, z = cc.second * world::CHUNK_SIZE + f.lz;
                for (const world::LairSite& l : seen)
                    if (world::inLairCore(l, x, z)) ++plantsInCore;
            }
        std::snprintf(m, sizeof(m), "логов %u: с приметами (разрыто, вытоптано, кости) %u; растений в "
                      "серединах %u; костей на сотню колонок — прочие %u, костяное поле %u",
                      lairs, marked, plantsInCore, coreOf[0] ? bonesOf[0] * 100 / coreOf[0] : 0,
                      coreOf[1] ? bonesOf[1] * 100 / coreOf[1] : 0);
        check(lairs >= 3 && marked == lairs && plantsInCore == 0, m);
        check(coreOf[0] > 0 && coreOf[1] > 0 && bonesOf[1] * coreOf[0] > bonesOf[0] * coreOf[1],
              "на костяном поле костей больше");

        // Вид логова — свой по месту в трёх случаях из четырёх (решение
        // автора 22 октября 2026): волки — лес, тайга, равнина, тундра;
        // слизни — болото и берег; кости — пустыня, вулкан, Чёрный лес;
        // гоблины — горы и саванна. По хэшу совпадало бы около четверти.
        int fits = 0, total = 0;
        for (i32 sz = -10; sz <= 10; ++sz)
            for (i32 sx = -10; sx <= 10; ++sx) {
                const world::LairSite l = world::lairAt(sx, sz, SEED, &gen);
                if (!l.exists) continue;
                ++total;
                const world::BiomeId b = gen.naturalColumn(l.center.x, l.center.z).climate.biome;
                const world::LairKind want =
                    (b == world::Forest || b == world::Taiga || b == world::Plains || b == world::Tundra)
                        ? world::LairKind::Wolves
                    : (b == world::Swamp || b == world::Beach || b == world::Ocean) ? world::LairKind::Slimes
                    : (b == world::Desert || b == world::Volcanic || b == world::Blight)
                        ? world::LairKind::Skeletons
                        : world::LairKind::Goblins;
                fits += l.kind == want;
            }
        std::snprintf(m, sizeof(m), "вид логова по месту — у %d из %d (по хэшу было бы около четверти)",
                      fits, total);
        check(total > 20 && fits * 10 >= total * 6, m);
    }
}

// ------------------------------------------------------------
void testVillagesDifferFromEachOther() {
    group("деревни: разный уклад, разный облик, разные жители");

    world::blocks();
    items::items();
    npc::npcRegistry();

    constexpr u64 SEED = 0x71A6E;
    world::ChunkManager mgr(SEED, 1);
    const auto& gen = mgr.generator();

    // ---- 1. Укладов правда несколько, и они встречаются все ----
    //
    // Деревни были одинаковы до блока. Проверять «у этой деревни
    // уклад X» бесполезно: так прошла бы и та версия, где уклад один
    // и тот же у всех.
    int seen[(u8)world::VillageStyle::Count] = {};
    int villages = 0;
    world::VillageSite samples[(u8)world::VillageStyle::Count];
    for (i32 sz = -14; sz <= 14; ++sz)
        for (i32 sx = -14; sx <= 14; ++sx) {
            const auto v = world::villageAt(sx, sz, SEED, &gen);
            if (!v.exists) continue;
            ++villages;
            const u8 st = (u8)v.style;
            if (st < (u8)world::VillageStyle::Count) {
                if (seen[st] == 0) samples[st] = v;
                ++seen[st];
            }
        }
    {
        char m[180];
        std::snprintf(m, sizeof(m),
                      "деревень %d: хлебных %d, каменных %d, сторожевых %d, лесных %d",
                      villages, seen[0], seen[1], seen[2], seen[3]);
        check(true, m);
    }
    check(villages > 20, "деревень в округе хватает");
    int kinds = 0;
    for (u8 i = 0; i < (u8)world::VillageStyle::Count; ++i)
        if (seen[i] > 0) ++kinds;
    check(kinds == (int)world::VillageStyle::Count,
          "встречаются все уклады, а не один на весь мир");
    // И ни один не съедает всё: перекос в девять десятых означал бы,
    // что уклад считается почти всегда одинаково.
    for (u8 i = 0; i < (u8)world::VillageStyle::Count; ++i)
        check(seen[i] * 10 < villages * 9, "и ни один не вытеснил прочие");
    // Уклад — свой по месту в трёх случаях из четырёх (решение автора
    // 22 октября 2026): лесная — в лесу, тайге, болоте; каменная — в
    // горах, пустыне, тундре; хлебная — на равнине, в саванне, у берега;
    // сторожевая — у Чёрного леса и вулкана. По одному хэшу совпадало
    // бы около четверти.
    {
        int fits = 0, total = 0;
        for (i32 sz = -14; sz <= 14; ++sz)
            for (i32 sx = -14; sx <= 14; ++sx) {
                const auto v = world::villageAt(sx, sz, SEED, &gen);
                if (!v.exists) continue;
                ++total;
                auto b = [&](i32 dx, i32 dz) {
                    return gen.naturalColumn(v.center.x + dx, v.center.z + dz).climate.biome;
                };
                bool grim = false;
                for (const glm::ivec2 o : { glm::ivec2(0), glm::ivec2(128, 0), glm::ivec2(-128, 0),
                                            glm::ivec2(0, 128), glm::ivec2(0, -128) })
                    grim |= b(o.x, o.y) == world::Blight || b(o.x, o.y) == world::Volcanic;
                const world::BiomeId here = b(0, 0);
                const world::VillageStyle want =
                    grim ? world::VillageStyle::Garrison
                    : (here == world::Forest || here == world::Taiga || here == world::Swamp)
                        ? world::VillageStyle::Woodland
                    : (here == world::Mountains || here == world::Desert || here == world::Tundra)
                        ? world::VillageStyle::Stonemason
                        : world::VillageStyle::Farmstead;
                fits += v.style == want;
            }
        char m[160];
        std::snprintf(m, sizeof(m), "уклад по месту — у %d деревень из %d (по хэшу было бы около четверти)",
                      fits, total);
        check(total > 20 && fits * 10 >= total * 6, m);
    }

    // ---- 2. Уклад — один и тот же при каждом запросе ----
    //
    // Генератор чанка и спавнер жителей спрашивают его порознь. Если
    // ответ хоть раз разойдётся, жители встанут в деревне чужого
    // уклада — а увидеть это можно только так.
    {
        const auto again = world::villageAt(
            (i32)std::floor((f32)samples[0].center.x / 256.f),
            (i32)std::floor((f32)samples[0].center.z / 256.f), SEED, &gen);
        check(again.exists && again.style == samples[0].style,
              "повторный запрос отдаёт тот же уклад");
        check(world::villageStyleOf(samples[0].seed, gen, samples[0].center.x, samples[0].center.z) ==
                  samples[0].style,
              "и считается он одной функцией — из зерна деревни и места");
    }

    // ---- 3. Материалы у укладов разные ----
    {
        int distinctWalls = 0;
        u16 walls[(u8)world::VillageStyle::Count];
        for (u8 i = 0; i < (u8)world::VillageStyle::Count; ++i) {
            const auto kit = world::villageMaterialsOf((world::VillageStyle)i);
            walls[i] = kit.wall;
            // Стена не должна совпадать с породой: каменную деревню
            // иначе не отличить от скалы, в которую она упирается.
            check(kit.wall != world::STONE && kit.wall != world::DIRT,
                  "стена деревни сложена не из породы");
            check(kit.roof != world::AIR, "и кровля из чего-то есть");
        }
        for (u8 i = 0; i < (u8)world::VillageStyle::Count; ++i) {
            bool uniq = true;
            for (u8 j = 0; j < i; ++j) if (walls[j] == walls[i]) uniq = false;
            if (uniq) ++distinctWalls;
        }
        check(distinctWalls >= 2, "стены у укладов не из одного материала");
    }

    // ---- 4. Облик деревни и правда разный ----
    //
    // Считаем блоки стен двух деревень разного уклада: у каменной в
    // стенах кладка, у хлебной доска, и перепутать их нельзя.
    auto countIn = [&](const world::VillageSite& v, u16 block) {
        constexpr i32 VR = 44;
        const i32 c0x = (i32)std::floor((f32)(v.center.x - VR) / world::CHUNK_SIZE);
        const i32 c1x = (i32)std::floor((f32)(v.center.x + VR) / world::CHUNK_SIZE);
        const i32 c0z = (i32)std::floor((f32)(v.center.z - VR) / world::CHUNK_SIZE);
        const i32 c1z = (i32)std::floor((f32)(v.center.z + VR) / world::CHUNK_SIZE);
        std::vector<world::TerrainGenerator::Column> cols;
        int n = 0;
        for (i32 cx = c0x; cx <= c1x; ++cx)
            for (i32 cz = c0z; cz <= c1z; ++cz) {
                world::Chunk ch;
                ch.coord = { cx, 0, cz };
                world::computeChunkColumns(gen, cx, cz, cols);
                world::generateChunkVoxels(ch, gen, cols.data(), SEED);
                for (i32 y = 0; y < world::CHUNK_SIZE_Y; ++y)
                    for (i32 z = 0; z < world::CHUNK_SIZE; ++z)
                        for (i32 x = 0; x < world::CHUNK_SIZE; ++x)
                            if (ch.at(x, y, z) == block) ++n;
            }
        return n;
    };

    {
        const auto& farm  = samples[(u8)world::VillageStyle::Farmstead];
        const auto& stone = samples[(u8)world::VillageStyle::Stonemason];
        const int brickInStone = countIn(stone, world::BRICK);
        const int brickInFarm  = countIn(farm,  world::BRICK);
        char m[160];
        std::snprintf(m, sizeof(m), "кладки: в каменной %d, в хлебной %d",
                      brickInStone, brickInFarm);
        check(true, m);
        check(brickInStone > 100, "каменная деревня и правда сложена из кладки");
        check(brickInFarm == 0, "а в хлебной кладки нет вовсе");
    }

    // ---- 5. Жители разные ----
    {
        auto roster = [&](const world::VillageSite& v, int& guards,
                          int& smiths, int& healers, int& total) {
            guards = smiths = healers = total = 0;
            const i32 sx = (i32)std::floor((f32)v.center.x / 256.f);
            const i32 sz = (i32)std::floor((f32)v.center.z / 256.f);
            std::vector<npc::NpcSpec> specs;
            std::vector<u64> keys;
            if (!npc::generateVillageNpcs(mgr, sx, sz, SEED, specs, keys)) return;
            total = (int)specs.size();
            for (const auto& s : specs) {
                const auto role = npc::npcRegistry().get(s.typeId).role;
                if (role == npc::NpcRole::Guard)      ++guards;
                if (role == npc::NpcRole::Blacksmith) ++smiths;
                if (role == npc::NpcRole::Healer)     ++healers;
            }
        };

        int g1, s1, h1, t1, g2, s2, h2, t2;
        roster(samples[(u8)world::VillageStyle::Garrison], g1, s1, h1, t1);
        roster(samples[(u8)world::VillageStyle::Woodland], g2, s2, h2, t2);
        char m[190];
        std::snprintf(m, sizeof(m),
                      "сторожевая: всего %d, стражи %d, кузнецов %d, лекарей %d; "
                      "лесная: всего %d, стражи %d, кузнецов %d, лекарей %d",
                      t1, g1, s1, h1, t2, g2, s2, h2);
        check(true, m);
        check(t1 > 0 && t2 > 0, "жители расставлены в обеих");
        check(g1 > g2, "в сторожевой стражи больше, чем в лесной");
        check(h2 == 0, "в лесном хуторе лекаря нет");
        check(s2 == 0, "и кузни тоже");

        int g3, s3, h3, t3;
        roster(samples[(u8)world::VillageStyle::Stonemason], g3, s3, h3, t3);
        check(s3 >= 2, "в каменной деревне две кузни");
    }

    // ---- 6. Уклад у деревни есть имя ----
    {
        const char* prev = world::villageStyleName(world::VillageStyle::Farmstead);
        int named = 1;
        for (u8 i = 1; i < (u8)world::VillageStyle::Count; ++i) {
            const char* n = world::villageStyleName((world::VillageStyle)i);
            check(n != nullptr && n[0] != '\0', "у уклада есть имя");
            if (std::strcmp(n, prev) != 0) ++named;
            prev = n;
        }
        check(named == (int)world::VillageStyle::Count,
              "и все имена разные");
    }
}

// ------------------------------------------------------------
// План строения (ROADMAP «Генераторы структур и дерево-данж», шаги 1–2):
// постройка — данные, а укладка в чанк — одна на все виды. Постройка
// на стыке чанков у каждого из них выходит своей частью того же целого,
// тот же ключ — тот же план, кровля дома закрывает его целиком.
// ------------------------------------------------------------
namespace {
// Целое — действия плана по порядку, без деления на чанки.
std::map<std::tuple<i32, i32, i32>, u16> planBlocks(const world::BuildingPlan& p,
                                                    const world::TerrainGenerator& gen) {
    std::map<std::tuple<i32, i32, i32>, u16> whole;
    for (const world::PlanOp& op : p.ops)
        for (i32 z = op.lo.z; z <= op.hi.z; ++z)
            for (i32 x = op.lo.x; x <= op.hi.x; ++x) {
                if (op.kind == world::PlanOp::Kind::Level) {
                    const i32 sh = gen.reliefHeight(x, z);
                    for (i32 y = op.lo.y; y < sh; ++y) whole[{ x, y, z }] = world::AIR;
                    for (i32 y = sh; y < op.lo.y; ++y) whole[{ x, y, z }] = world::DIRT;
                } else if (op.kind == world::PlanOp::Kind::FillAir) {
                    // Только в воздух — как stampPlan (put без перезаписи).
                    for (i32 y = op.lo.y; y <= op.hi.y; ++y) {
                        const auto it = whole.find({ x, y, z });
                        if (it == whole.end() || it->second == world::AIR) whole[{ x, y, z }] = op.block;
                    }
                } else if (op.kind == world::PlanOp::Kind::Masonry) {
                    // Кладка: какие клетки другим блоком — по их месту.
                    for (i32 y = op.lo.y; y <= op.hi.y; ++y)
                        whole[{ x, y, z }] = world::feat_util::hashXYZ(x, y, z, op.salt) % 100u < op.altPct
                                               ? op.alt : op.block;
                } else {
                    for (i32 y = op.lo.y; y <= op.hi.y; ++y) whole[{ x, y, z }] = op.block;
                }
            }
    return whole;
}
u16 blockOf(const std::map<std::tuple<i32, i32, i32>, u16>& m, i32 x, i32 y, i32 z) {
    const auto it = m.find({ x, y, z });
    return it == m.end() ? (u16)world::AIR : it->second;
}
// Каждый задетый чанк кладёт свою часть того же целого (stampPlan в
// пустой чанк): сколько блоков сверено, сколько разошлось и сколько
// чанков задето по X и Z.
struct SeamCount { usize matched = 0, wrong = 0; i32 chunksX = 0, chunksZ = 0; };
SeamCount planSeams(const world::BuildingPlan& plan, const world::TerrainGenerator& gen,
                    const world::FeatureContext& fc) {
    SeamCount n;
    const auto all = planBlocks(plan, gen);
    glm::ivec3 lo{ INT32_MAX }, hi{ INT32_MIN };
    for (const world::PlanOp& op : plan.ops) { lo = glm::min(lo, op.lo); hi = glm::max(hi, op.hi); }
    const i32 cx0 = (i32)std::floor((f32)lo.x / world::CHUNK_SIZE), cx1 = (i32)std::floor((f32)hi.x / world::CHUNK_SIZE);
    const i32 cz0 = (i32)std::floor((f32)lo.z / world::CHUNK_SIZE), cz1 = (i32)std::floor((f32)hi.z / world::CHUNK_SIZE);
    n.chunksX = cx1 - cx0 + 1;
    n.chunksZ = cz1 - cz0 + 1;
    for (i32 cz = cz0; cz <= cz1; ++cz)
        for (i32 cx = cx0; cx <= cx1; ++cx) {
            auto c = std::make_unique<world::Chunk>();
            c->coord = { cx, 0, cz };
            world::stampPlan(*c, fc, plan);
            for (const auto& [at, block] : all) {
                const auto [x, y, z] = at;
                if ((i32)std::floor((f32)x / world::CHUNK_SIZE) != cx ||
                    (i32)std::floor((f32)z / world::CHUNK_SIZE) != cz) continue;
                if (y < 0 || y >= world::CHUNK_SIZE_Y) continue;
                ++n.matched;
                if (world::feat_util::getWorld(*c, x, y, z) != block) ++n.wrong;
            }
        }
    return n;
}
bool samePlan(const world::BuildingPlan& a, const world::BuildingPlan& b) {
    if (a.ops.size() != b.ops.size() || a.floorY != b.floorY) return false;
    for (usize i = 0; i < a.ops.size(); ++i)
        if (a.ops[i].kind != b.ops[i].kind || a.ops[i].lo != b.ops[i].lo ||
            a.ops[i].hi != b.ops[i].hi || a.ops[i].block != b.ops[i].block) return false;
    return true;
}
} // namespace

void testBuildingPlan() {
    group("структуры: план строения — швы чанков, ключ, кровля");
    world::blocks();
    const world::TerrainGenerator gen(4242);
    const world::FeatureContext fc{ &gen, 4242 };
    const world::VillageMaterials kit = world::villageMaterialsOf(world::VillageStyle(0));
    // Угол участка — у стыка четырёх чанков (x = 32, z = 64).
    const i32 wx = 28, wz = 61, w = 9, d = 7;
    const world::HouseShape shape = world::houseShape(world::Household::Farmer, 0x51u, kit);
    const world::BuildingPlan a = world::housePlan(fc, wx, wz, w, d, 12345u, world::Facing::PosZ, shape);
    const world::BuildingPlan b = world::housePlan(fc, wx, wz, w, d, 12345u, world::Facing::PosZ, shape);
    check(samePlan(a, b) && !a.ops.empty(), "тот же участок и ключ — тот же план");

    // Швы чанков — у дома в один этаж и в два (настил, лестница, проём
    // над ней, верхние окна; проверяющий шага 5): каждый чанк кладёт
    // свою часть того же целого.
    char m[160];
    auto seams = [&](const world::BuildingPlan& plan, const char* what) {
        const SeamCount n = planSeams(plan, gen, fc);
        std::snprintf(m, sizeof(m), "%s: дом задевает четыре чанка, каждый кладёт свою часть "
                      "целого — блоков %zu, расхождений %zu", what, n.matched, n.wrong);
        check(n.chunksX > 1 && n.chunksZ > 1 && n.matched > 500 && n.wrong == 0, m);
    };
    seams(a, "дом в один этаж");
    const world::BuildingPlan two = world::housePlan(fc, wx, wz, w, d, 12345u, world::Facing::PosZ,
                                                     world::houseShape(world::Household::Elder, 0x51u, kit));
    check(two.rooms.size() == 2, "дом старосты на участке 9 × 7 — в два этажа");
    seams(two, "дом в два этажа");
    const auto whole = planBlocks(a, gen);

    // Кровля закрывает дом: над каждой клеткой внутри стен верхний блок
    // плана — кровля, а не воздух под открытым небом.
    bool covered = true;
    for (i32 z = wz; z < wz + d; ++z)
        for (i32 x = wx; x < wx + w; ++x) {
            i32 top = INT32_MIN; u16 block = world::AIR;
            for (const auto& [at, bl] : whole) {
                const auto [px, py, pz] = at;
                if (px == x && pz == z && bl != world::AIR && py > top) { top = py; block = bl; }
            }
            if (block != kit.roof) covered = false;
        }
    check(covered, "над каждой клеткой дома — кровля: скаты сошлись");
}

// ------------------------------------------------------------
// Постройки вне деревни — планом (3.2.5, шаг 9): башня, руина, алтарь,
// подземелье с колодцем и сторожкой. План — функция места и зерна; на
// стыке чанков каждый кладёт свою часть того же целого.
// ------------------------------------------------------------
void testStructurePlans() {
    group("структуры: башня, руина, алтарь и подземелье — планом");
    world::blocks();
    const world::TerrainGenerator gen(4242);
    const world::FeatureContext fc{ &gen, 4242 };
    char m[200];
    // Середина — у стыка четырёх чанков (x = 32, z = 64).
    const i32 cx = 32, cz = 64;
    struct Case { const char* what; world::BuildingPlan a, b; };
    Case cases[] = {
        { "сторожевая башня", world::watchtowerPlan(gen, cx, cz), world::watchtowerPlan(gen, cx, cz) },
        { "руина", world::ruinPlan(gen, cx, cz, 0x5EEDu), world::ruinPlan(gen, cx, cz, 0x5EEDu) },
        { "алтарь", world::altarPlan(gen, cx, cz), world::altarPlan(gen, cx, cz) },
        { "подземелье", world::dungeonPlan(gen, cx, cz, 0xD0u), world::dungeonPlan(gen, cx, cz, 0xD0u) },
    };
    for (const Case& c : cases) {
        std::snprintf(m, sizeof(m), "%s: то же место и зерно — тот же план (%zu действий)", c.what,
                      c.a.ops.size());
        check(!c.a.ops.empty() && samePlan(c.a, c.b), m);
        const SeamCount n = planSeams(c.a, gen, fc);
        std::snprintf(m, sizeof(m), "%s: задето чанков %d × %d, каждый кладёт свою часть — "
                      "блоков %zu, расхождений %zu", c.what, n.chunksX, n.chunksZ, n.matched, n.wrong);
        check(n.chunksX > 1 && n.chunksZ > 1 && n.matched > 0 && n.wrong == 0, m);
    }

    // Башня: фонарь над площадкой, дверь у первой ступени, крыльцо —
    // в следе постройки (halfOf: до него доходит чанк, где оно лежит).
    {
        const auto whole = planBlocks(cases[0].a, gen);
        const i32 g = gen.reliefHeight(cx, cz);
        const i32 top = g + world::WATCHTOWER_HEIGHT - 1;
        check(blockOf(whole, cx, top + 2, cz) == world::LANTERN, "у башни фонарь над площадкой");
        bool door = true;
        for (i32 y = g; y <= g + 2; ++y)
            door &= blockOf(whole, cx + 4, y, cz - 3) == world::AIR &&
                    blockOf(whole, cx + 4, y, cz - 2) == world::AIR;
        check(door, "и дверь в три блока у первой ступени");
        i32 reach = 0;
        for (const world::PlanOp& op : cases[0].a.ops)
            reach = std::max({ reach, std::abs(op.lo.x - cx), std::abs(op.hi.x - cx),
                               std::abs(op.lo.z - cz), std::abs(op.hi.z - cz) });
        std::snprintf(m, sizeof(m), "башня с крыльцом — до %d блоков от середины, след — %d", reach,
                      world::WATCHTOWER_HALF);
        check(reach <= world::WATCHTOWER_HALF, m);
    }
    // Руины разных зёрен — разные.
    check(!samePlan(world::ruinPlan(gen, cx, cz, 1u), world::ruinPlan(gen, cx, cz, 2u)),
          "руины разных зёрен различаются");
}

// ------------------------------------------------------------
// Знак Резонанса на руине среза (ROADMAP 3.4.1, разделы 3, 15, 18;
// решение автора 18 октября 2026): в задней стене — кладка 5x5, от
// углов к середине — базальт, в середине — золотая жила; у руины без
// знака его нет, и знак — у одной руины мира, той, что в срезе.
// ------------------------------------------------------------
void testRuinResonanceSign() {
    group("руина среза: знак Резонанса в задней стене");
    world::blocks();
    const world::TerrainGenerator gen(4242);
    const i32 cx = 32, cz = 64;
    auto count = [](const std::map<std::tuple<i32, i32, i32>, u16>& m, u16 b) {
        u32 n = 0;
        for (const auto& kv : m) n += kv.second == b ? 1u : 0u;
        return n;
    };
    // Широкая (бит 3 зерна — 1, задняя стена в cz + 4) и длинная (бит 3 —
    // 0, стена в cz + 5).
    for (const u32 seed : { 0x5EEDu, 0x5EE5u }) {
        const auto signed_ = planBlocks(world::ruinPlan(gen, cx, cz, seed, true), gen);
        const auto plain   = planBlocks(world::ruinPlan(gen, cx, cz, seed, false), gen);
        // Середина знака — золотая жила, вокруг по диагоналям — базальт.
        bool centred = false;
        for (const auto& kv : signed_) {
            if (kv.second != world::GOLD_ORE) continue;
            const auto [x, y, z] = kv.first;
            centred = x == cx && blockOf(signed_, x - 1, y - 1, z) == world::BASALT &&
                      blockOf(signed_, x + 1, y + 1, z) == world::BASALT &&
                      blockOf(signed_, x - 2, y + 2, z) == world::BASALT &&
                      blockOf(signed_, x + 2, y - 2, z) == world::BASALT &&
                      blockOf(signed_, x, y + 1, z) == world::BRICK;
        }
        char m[160];
        std::snprintf(m, sizeof(m), "зерно %#x: жила %u, базальта %u — линии сходятся к середине стены",
                      seed, count(signed_, world::GOLD_ORE), count(signed_, world::BASALT));
        check(count(signed_, world::GOLD_ORE) == 1 && count(signed_, world::BASALT) == 8 && centred, m);
        check(count(plain, world::GOLD_ORE) == 0 && count(plain, world::BASALT) == 0,
              "у руины без знака его нет");
        // На склоне: ни один ряд рисунка не уходит в грунт, и над знаком
        // прежней стены нет (проверяющий PR #197).
        bool aboveGround = true, clearAbove = true;
        for (const auto& kv : signed_) {
            if (kv.second != world::GOLD_ORE) continue;
            const auto [x, y, z] = kv.first;
            for (i32 dx = -world::RUIN_SIGN_HALF; dx <= world::RUIN_SIGN_HALF; ++dx) {
                aboveGround = aboveGround && y - world::RUIN_SIGN_HALF >= gen.reliefHeight(x + dx, z);
                for (i32 yy = y + world::RUIN_SIGN_HALF + 1; yy <= y + world::RUIN_SIGN_HALF + 6; ++yy)
                    clearAbove = clearAbove && blockOf(signed_, x + dx, yy, z) == world::AIR;
            }
        }
        check(aboveGround && clearAbove, "знак — от самой высокой земли под ним: целиком над грунтом, над ним пусто");
    }
    // Склон: место, где земля под задней стеной различается по высоте, —
    // для каждого вида руины в её собственной задней стене.
    {
        bool ok = true;
        u32 slopes = 0;
        for (const u32 seed : { 0x5EEDu, 0x5EE5u }) {
            const i32 hz = ((seed >> 3) & 1u) ? 4 : 5;
            i32 sx = cx;
            bool found = false;
            for (i32 tx = 0; tx < 4096 && !found; tx += 7) {
                i32 lo = 1 << 20, hi = -(1 << 20);
                for (i32 dx = -world::RUIN_SIGN_HALF; dx <= world::RUIN_SIGN_HALF; ++dx) {
                    const i32 hgt = gen.reliefHeight(tx + dx, cz + hz);
                    lo = std::min(lo, hgt);
                    hi = std::max(hi, hgt);
                }
                if (hi - lo >= 2) { sx = tx; found = true; }
            }
            if (!found) { ok = false; continue; }
            ++slopes;
            const auto m = planBlocks(world::ruinPlan(gen, sx, cz, seed, true), gen);
            u32 golds = 0;
            for (const auto& kv : m) {
                if (kv.second != world::GOLD_ORE) continue;
                ++golds;
                const auto [x, y, z] = kv.first;
                ok = ok && z == cz + hz;
                for (i32 dx = -world::RUIN_SIGN_HALF; dx <= world::RUIN_SIGN_HALF; ++dx) {
                    ok = ok && y - world::RUIN_SIGN_HALF >= gen.reliefHeight(x + dx, z);
                    for (i32 yy = y + world::RUIN_SIGN_HALF + 1; yy <= y + world::RUIN_SIGN_HALF + 6; ++yy)
                        ok = ok && blockOf(m, x + dx, yy, z) == world::AIR;
                }
            }
            ok = ok && golds == 1;
        }
        check(ok && slopes == 2,
              "и на склоне (перепад под стеной от 2 блоков) знак целиком над грунтом, над ним пусто");
    }
    const std::string src = readSource("app/src/main/cpp/src/world/features.cpp");
    check(src.find("slicePlan(ctx.seed).at(SliceRole::Ruin)") != std::string::npos &&
              src.find("ruinPlan(*ctx.terrain, cx, cz, L.seed, sign)") != std::string::npos,
          "знак — у руины среза: укладка спрашивает срез");
}

// ------------------------------------------------------------
// Дом по роли (шаг 2): облик — от хозяина и ключа дома. Два дома одной
// роли различаются формой; кузня, лавка, караульня, амбар и дом старосты
// узнаются снаружи; комната внутри та же, дверь проходима, фронтоны
// двуската закрыты.
// ------------------------------------------------------------
void testHouseShapesByRole() {
    group("структуры: дом по роли — облик снаружи, различия по ключу");
    world::blocks();
    const world::TerrainGenerator gen(4242);
    const world::FeatureContext fc{ &gen, 4242 };
    const world::VillageMaterials kit = world::villageMaterialsOf(world::VillageStyle(0));
    using world::Household;
    const i32 wx = 100, wz = 100, w = 7, d = 6;
    const world::Facing face = world::Facing::NegZ;      // фасад — стена z = wz
    const u32 rng = 7u;
    const i32 doorA = 1 + (i32)(rng % (u32)(w - 2));     // как в housePlan
    auto planOf = [&](Household r, u64 key) {
        return world::housePlan(fc, wx, wz, w, d, rng, face, world::houseShape(r, key, kit));
    };

    // Различия по ключу — у каждой роли.
    bool allVary = true;
    for (u32 r = 0; r < (u32)Household::Count; ++r) {
        const world::BuildingPlan first = planOf((Household)r, 0);
        bool varies = false;
        for (u64 k = 1; k < 64 && !varies; ++k)
            varies = !samePlan(first, planOf((Household)r, k * 0x9E3779B97F4A7C15ull));
        if (!varies) allVary = false;
    }
    check(allVary, "у каждой роли два дома различаются планом");

    // Общее для всех: комнаты плана пусты, дверь проходима.
    bool roomsClear = true, doorsOpen = true;
    for (u32 r = 0; r < (u32)Household::Count; ++r)
        for (u64 k : { 0ull, 0x1234567ull, 0xDEADBEEFull }) {
            const world::BuildingPlan p = planOf((Household)r, k);
            const auto m = planBlocks(p, gen);
            const i32 f = p.floorY;
            if (p.rooms.empty()) roomsClear = false;
            for (const world::PlanRoom& pr : p.rooms)
                for (i32 z = pr.room.z; z < pr.room.z + pr.room.d; ++z)
                    for (i32 x = pr.room.x; x < pr.room.x + pr.room.w; ++x)
                        for (i32 y = pr.room.floorY; y < pr.room.floorY + 2; ++y)
                            if (blockOf(m, x, y, z) != world::AIR) roomsClear = false;
            for (i32 y = f; y < f + 2; ++y)
                if (blockOf(m, wx + doorA, y, wz) != world::AIR) doorsOpen = false;
        }
    check(roomsClear, "комнаты плана пусты — обстановка встанет в каждую");
    check(doorsOpen, "дверь в два блока проходима у дома любой роли");

    auto count = [](const std::map<std::tuple<i32, i32, i32>, u16>& m, auto&& pred) {
        usize n = 0;
        for (const auto& [at, b] : m) if (pred(at, b)) ++n;
        return n;
    };

    // Амбар: ворота в три блока, в стенах окон нет.
    {
        const world::BuildingPlan p = planOf(Household::Store, 0);
        const auto m = planBlocks(p, gen);
        i32 gate = 0;
        for (i32 x = wx + 1; x < wx + w - 1; ++x)
            if (blockOf(m, x, p.floorY, wz) == world::AIR) ++gate;
        const usize wallGlass = count(m, [&](auto at, u16 b) {
            const auto [x, y, z] = at;
            return b == world::GLASS && y == p.floorY + 2;
        });
        check(gate == 3 && wallGlass == 0, "амбар: ворота в три блока, окон в стенах нет");
    }
    // Общие постройки (3.2.5, шаг 3): таверна выше любого жилого дома и
    // с широким входом, склад — ворота в три блока без окон и каменный
    // цоколь, мастерская — широкие двери под навесом.
    {
        auto doorGap = [&](const world::BuildingPlan& p, const std::map<std::tuple<i32, i32, i32>, u16>& m) {
            i32 gap = 0;
            for (i32 x = wx + 1; x < wx + w - 1; ++x)
                if (blockOf(m, x, p.floorY, wz) == world::AIR) ++gap;
            return gap;
        };
        // Высота стен — по плану, а не по облику: дом в два этажа выше
        // своего wallH. Верх — угловая стойка у фасада.
        auto wallTop = [&](Household r, u64 k) {
            const auto mm = planBlocks(planOf(r, k), gen);
            const u16 post = world::houseShape(r, k, kit).post;
            i32 t = INT32_MIN;
            for (const auto& [at, b] : mm)
                if (b == post && std::get<0>(at) == wx && std::get<2>(at) == wz) t = std::max(t, std::get<1>(at));
            return t;
        };
        bool tavernTall = true, tavernDoor = true, storeOk = true, shopOk = true;
        for (u64 k : { 0ull, 0x1234567ull, 0xDEADBEEFull, 0x9E3779B97F4A7C15ull }) {
            const i32 tv = wallTop(Household::Tavern, k);
            for (u32 r = 0; r < (u32)Household::Store; ++r)
                if (wallTop((Household)r, k) > tv) tavernTall = false;
            const world::BuildingPlan pt = planOf(Household::Tavern, k);
            if (doorGap(pt, planBlocks(pt, gen)) != 2) tavernDoor = false;

            const world::BuildingPlan pw = planOf(Household::Warehouse, k);
            const auto mw = planBlocks(pw, gen);
            const usize glass = count(mw, [&](auto at, u16 b) {
                return b == world::GLASS && std::get<1>(at) == pw.floorY + 2;
            });
            if (doorGap(pw, mw) != 3 || glass != 0 || blockOf(mw, wx, pw.floorY, wz + d - 1) != world::STONE)
                storeOk = false;

            const world::HouseShape ws = world::houseShape(Household::Workshop, k, kit);
            const world::BuildingPlan pm = planOf(Household::Workshop, k);
            if (!ws.awning || doorGap(pm, planBlocks(pm, gen)) != 2) shopOk = false;
        }
        check(tavernTall && tavernDoor, "таверна: не ниже любого жилого дома, вход в два блока");
        check(storeOk, "склад: ворота в три блока, окон нет, каменный цоколь");
        check(shopOk, "мастерская: навес во всю стену, двери в два блока");
    }
    // Караульня: плоская кровля и зубцы — парапет с промежутками.
    {
        const world::BuildingPlan p = planOf(Household::Guard, 0);
        const auto m = planBlocks(p, gen);
        const world::HouseShape sh = world::houseShape(Household::Guard, 0, kit);
        const i32 roofY = p.floorY + sh.wallH;
        const usize deck = count(m, [&](auto at, u16 b) { return std::get<1>(at) == roofY && b == sh.trim; });
        const usize teeth = count(m, [&](auto at, u16 b) { return std::get<1>(at) == roofY + 1 && b == sh.stone; });
        const usize perim = (usize)(2 * (w + d) - 4);
        check(deck == (usize)(w * d) && teeth > perim / 3 && teeth < perim,
              "караульня: плоский настил и зубчатый парапет");
        check(count(m, [&](auto, u16 b) { return b == kit.roof; }) == 0, "у караульни нет скатной кровли");
    }
    // Староста: крыльцо на стойках перед дверью.
    {
        const auto m = planBlocks(planOf(Household::Elder, 0), gen);
        const world::HouseShape sh = world::houseShape(Household::Elder, 0, kit);
        const usize posts = count(m, [&](auto at, u16 b) { return std::get<2>(at) == wz - 2 && b == sh.post; });
        check(posts >= 4, "дом старосты: крыльцо на стойках");
    }
    // Кузня: труба выше кровли.
    {
        const auto m = planBlocks(planOf(Household::Smith, 0), gen);
        const world::HouseShape sh = world::houseShape(Household::Smith, 0, kit);
        i32 roofTop = INT32_MIN, stackTop = INT32_MIN;
        for (const auto& [at, b] : m) {
            if (b == kit.roof) roofTop = std::max(roofTop, std::get<1>(at));
            if (b == sh.stone && (std::get<0>(at) == wx - 1 || std::get<0>(at) == wx + w))
                stackTop = std::max(stackTop, std::get<1>(at));
        }
        check(stackTop > roofTop, "кузня: труба выше кровли");
    }
    // Двускат: фронтоны закрыты — между верхом стены и скатом в торце нет
    // дыры на чердак.
    {
        bool closed = true;
        for (u64 k = 0; k < 16; ++k) {
            const world::HouseShape sh = world::houseShape(Household::Farmer, k * 0x9E3779B97F4A7C15ull, kit);
            if (sh.roofForm != world::RoofForm::Gable) continue;
            const world::BuildingPlan p = planOf(Household::Farmer, k * 0x9E3779B97F4A7C15ull);
            const auto m = planBlocks(p, gen);
            const bool ridgeZ = sh.ridgeAlongLong ? (w <= d) : (w > d);
            const i32 y0 = p.floorY + sh.wallH;
            for (const i32 e : { 0, 1 }) {
                const i32 span = ridgeZ ? w : d;
                for (i32 t = 0; t < span; ++t) {
                    const i32 x = ridgeZ ? wx + t : (e ? wx + w - 1 : wx);
                    const i32 z = ridgeZ ? (e ? wz + d - 1 : wz) : wz + t;
                    for (i32 y = y0; y < y0 + span; ++y) {
                        const u16 bl = blockOf(m, x, y, z);
                        if (bl == kit.roof) break;
                        if (bl == world::AIR) { closed = false; break; }
                    }
                }
            }
        }
        check(closed, "фронтоны двуската закрыты стеной");
    }
}

// ------------------------------------------------------------
// Комнаты и второй этаж (ROADMAP «Генераторы структур», шаг 5): у
// старосты, таверны и склада на просторном участке — два этажа, лестница
// вдоль задней стены, своя комната на каждом. От двери шагами игрока
// (на блок вверх — над головой ещё блок) доходят до каждой комнаты, а в
// комнатах плана — пол и воздух; на тесном участке дом в один этаж. На
// все четыре стороны света и разные размеры участка.
// ------------------------------------------------------------
namespace {
// Твёрдое ли: блок плана, а вне плана — рельеф.
bool solidIn(const std::map<std::tuple<i32, i32, i32>, u16>& m, const world::TerrainGenerator& gen,
             i32 x, i32 y, i32 z) {
    const auto it = m.find({ x, y, z });
    if (it != m.end()) return world::blocks().isSolid(it->second);
    return y < gen.reliefHeight(x, z);
}
// Можно ли стоять: под ногами твёрдое, тело — два блока воздуха.
bool standIn(const std::map<std::tuple<i32, i32, i32>, u16>& m, const world::TerrainGenerator& gen,
             i32 x, i32 y, i32 z) {
    return solidIn(m, gen, x, y - 1, z) && !solidIn(m, gen, x, y, z) && !solidIn(m, gen, x, y + 1, z);
}
} // namespace

void testTwoStoreyHouses() {
    group("структуры: комнаты и второй этаж — лестница, проход к каждой комнате");
    world::blocks();
    const world::TerrainGenerator gen(4242);
    const world::FeatureContext fc{ &gen, 4242 };
    const world::VillageMaterials kit = world::villageMaterialsOf(world::VillageStyle(0));
    using world::Household;

    int houses = 0, twoFloor = 0, single = 0, badRooms = 0, unreachable = 0, badUse = 0;
    int lanterns = 0;
    std::string firstBad;
    const Household roles[] = { Household::Elder, Household::Tavern, Household::Warehouse, Household::Farmer };
    const world::Facing faces[] = { world::Facing::NegZ, world::Facing::PosZ, world::Facing::NegX,
                                    world::Facing::PosX };
    for (const Household role : roles)
        for (const world::Facing face : faces)
            for (i32 w = 5; w <= 10; ++w)
                for (i32 d = 5; d <= 10; d += 2)
                    for (u64 k : { 0x11ull, 0xABCDEFull }) {
                        const i32 wx = 200 + w * 3, wz = -40 + d * 5;
                        const u32 rng = 0x9E37u + (u32)(w * 31 + d);
                        const world::HouseShape sh = world::houseShape(role, k, kit);
                        const world::BuildingPlan p = world::housePlan(fc, wx, wz, w, d, rng, face, sh);
                        const auto m = planBlocks(p, gen);
                        ++houses;
                        const bool alongX = face == world::Facing::NegZ || face == world::Facing::PosZ;
                        const i32 W = alongX ? w : d, D = alongX ? d : w;
                        const bool wantTwo = sh.upperFloor && W >= 6 && D >= 5;
                        if (wantTwo != (p.rooms.size() == 2)) {
                            ++badRooms;
                            if (firstBad.empty()) firstBad = "этажей не столько, сколько позволяет участок";
                            continue;
                        }
                        if (p.rooms.size() == 2) {
                            ++twoFloor;
                            if (p.rooms[1].room.floorY != p.floorY + 4 || p.rooms[0].use != sh.groundUse ||
                                p.rooms[1].use != sh.upperUse || !p.rooms[0].room.exit)
                                ++badUse;
                        } else {
                            ++single;
                            if (p.rooms.size() != 1 || p.rooms[0].use != world::RoomUse::Whole) ++badUse;
                        }
                        // Фонарь на каждом этаже: над полом каждой комнаты,
                        // ниже пола следующей.
                        bool lit = true;
                        for (usize r = 0; r < p.rooms.size(); ++r) {
                            const i32 lo = p.rooms[r].room.floorY;
                            const i32 hi = r + 1 < p.rooms.size() ? p.rooms[r + 1].room.floorY : INT32_MAX;
                            bool any = false;
                            for (const auto& [at, b] : m)
                                any |= b == world::LANTERN && std::get<1>(at) >= lo && std::get<1>(at) < hi;
                            lit &= any;
                        }
                        if (lit) ++lanterns;

                        // В комнатах — пол и воздух в два блока.
                        bool roomsOk = true;
                        for (const world::PlanRoom& pr : p.rooms)
                            for (i32 z = pr.room.z; z < pr.room.z + pr.room.d; ++z)
                                for (i32 x = pr.room.x; x < pr.room.x + pr.room.w; ++x)
                                    roomsOk = roomsOk && standIn(m, gen, x, pr.room.floorY, z);
                        if (!roomsOk) {
                            ++badRooms;
                            if (firstBad.empty()) firstBad = "в комнате не встать";
                            continue;
                        }

                        // Шагами от клетки за дверью: к соседу по стороне на
                        // тот же уровень, на блок вверх (над головой — ещё
                        // блок для прыжка) или вниз на 1..3.
                        const world::Room& r0 = p.rooms[0].room;
                        std::set<std::tuple<i32, i32, i32>> seen;
                        std::vector<std::tuple<i32, i32, i32>> q{ { r0.doorX, r0.floorY, r0.doorZ } };
                        seen.insert(q[0]);
                        const i32 x0 = wx - 3, x1 = wx + w + 2, z0 = wz - 3, z1 = wz + d + 2;
                        for (usize h = 0; h < q.size(); ++h) {
                            const auto [x, y, z] = q[h];
                            constexpr i32 SIDE[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
                            for (const auto& sd : SIDE) {
                                const i32 nx = x + sd[0], nz = z + sd[1];
                                if (nx < x0 || nx > x1 || nz < z0 || nz > z1) continue;
                                auto tryAt = [&](i32 ny) {
                                    if (!standIn(m, gen, nx, ny, nz)) return false;
                                    const auto key = std::make_tuple(nx, ny, nz);
                                    if (seen.insert(key).second) q.push_back(key);
                                    return true;
                                };
                                if (tryAt(y)) continue;
                                if (!solidIn(m, gen, x, y + 2, z) && tryAt(y + 1)) continue;
                                if (solidIn(m, gen, nx, y, nz) || solidIn(m, gen, nx, y + 1, nz)) continue;
                                for (i32 dn = 1; dn <= 3; ++dn)
                                    if (tryAt(y - dn)) break;
                            }
                        }
                        for (const world::PlanRoom& pr : p.rooms) {
                            const bool door = seen.count({ pr.room.doorX, pr.room.floorY, pr.room.doorZ }) > 0;
                            const bool exit = !pr.room.exit ||
                                              seen.count({ pr.room.exitX, pr.room.floorY, pr.room.exitZ }) > 0;
                            if (!door || !exit) {
                                ++unreachable;
                                if (firstBad.empty())
                                    firstBad = std::string("не дойти до комнаты: ") + world::householdName(role);
                                break;
                            }
                        }
                    }
    char m[220];
    std::snprintf(m, sizeof(m), "домов %d: в два этажа %d, в один %d — у старосты, таверны и склада по участку",
                  houses, twoFloor, single);
    check(twoFloor > 50 && single > 50, m);
    std::snprintf(m, sizeof(m), "в каждой комнате плана — пол и воздух (не так: %d; первое: %s)", badRooms,
                  firstBad.empty() ? "нет" : firstBad.c_str());
    check(badRooms == 0, m);
    check(badUse == 0, "назначение комнат — по облику: внизу и наверху своё, у лестницы — второй проход");
    std::snprintf(m, sizeof(m), "от двери шагами игрока — до каждой комнаты и к лестнице (не дошли: %d)",
                  unreachable);
    check(unreachable == 0, m);
    check(lanterns == houses, "фонарь — на каждом этаже");

    // Обстановка наверху: у старосты спальня — кровать там, внизу её
    // нет, книги внизу; у таверны наверху постояльцы; у склада — запасы.
    // На все четыре стороны света.
    {
        int elderOk = 0, tavernOk = 0, loftOk = 0, n = 0;
        for (u64 k = 1; k <= 24; ++k) {
            const u64 key = k * 0x9E3779B97F4A7C15ull;
            const world::Facing face = faces[k % 4];
            auto planOf = [&](Household role) {
                return world::housePlan(fc, 300, 300, 8, 8, 0x51u, face, world::houseShape(role, key, kit));
            };
            auto countIn = [&](const world::BuildingPlan& p, u32 i, Household role, u16 block) {
                world::PlacedProp out[world::HOUSE_PROPS_MAX];
                const u32 np = world::furnishPlan(p.rooms[i].room, role, world::VillageStyle::Farmstead,
                                                  world::roomKey(key, i), out, p.rooms[i].use);
                u32 c = 0;
                for (u32 j = 0; j < np; ++j) c += out[j].block == block;
                return c;
            };
            const auto e = planOf(Household::Elder), t = planOf(Household::Tavern), s2 = planOf(Household::Warehouse);
            if (e.rooms.size() != 2 || t.rooms.size() != 2 || s2.rooms.size() != 2) continue;
            ++n;
            elderOk += countIn(e, 0, Household::Elder, world::PROP_BED) == 0 &&
                       countIn(e, 1, Household::Elder, world::PROP_BED) == 1 &&
                       countIn(e, 0, Household::Elder, world::PROP_BOOKS) == 1;
            tavernOk += countIn(t, 1, Household::Tavern, world::PROP_BED) >= 2 &&
                        countIn(t, 0, Household::Tavern, world::PROP_BED) == 0;
            loftOk += countIn(s2, 1, Household::Warehouse, world::PROP_CRATE) +
                              countIn(s2, 1, Household::Warehouse, world::PROP_BARREL) >= 2 &&
                      countIn(s2, 1, Household::Warehouse, world::PROP_BED) == 0;
        }
        std::snprintf(m, sizeof(m),
                      "обставлен и верх (из %d): староста спит наверху %d, у таверны постояльцы %d, склад в два яруса %d",
                      n, elderOk, tavernOk, loftOk);
        check(n > 0 && elderOk == n && tavernOk == n && loftOk == n, m);
    }
}

// ------------------------------------------------------------
namespace {
/// Дойти от клетки `from` (на ней стоят) до колодца `well` шагами
/// игрока по мостовой: под ногами камень или настил `deck`, на уровне
/// ног и головы — не твёрдое и не вода; шаг — к соседу по стороне,
/// вверх или вниз не больше блока, вверх — с запасом над головой. Дошёл
/// до колодца — за его оголовком в два блока уже улица. Поиск — в окне
/// `reach` вокруг колодца.
bool pavedWalkToWell(const std::function<u16(i32, i32, i32)>& blockAt, glm::ivec3 from,
                     glm::ivec3 well, i32 reach, u16 deck) {
    auto standable = [&](i32 x, i32 y, i32 z) {
        if (std::abs(x - well.x) > reach || std::abs(z - well.z) > reach) return false;
        if (y < 2 || y + 1 >= world::CHUNK_SIZE_Y) return false;
        const u16 under = blockAt(x, y - 1, z);
        if (under != world::STONE && under != deck) return false;
        for (const i32 yy : { y, y + 1 }) {
            const u16 b = blockAt(x, yy, z);
            if (b == world::UNKNOWN || b == world::WATER || world::blocks().isSolid(b)) return false;
        }
        return true;
    };
    auto key = [](i32 x, i32 y, i32 z) {
        return ((u64)(u32)(x & 0xFFFFF) << 28) | ((u64)(u32)(z & 0xFFFFF) << 8) | (u64)(u32)(y & 0xFF);
    };
    if (!standable(from.x, from.y, from.z)) return false;
    std::unordered_set<u64> seen{ key(from.x, from.y, from.z) };
    std::vector<glm::ivec3> todo{ from };
    while (!todo.empty()) {
        const glm::ivec3 q = todo.back();
        todo.pop_back();
        if (std::max(std::abs(q.x - well.x), std::abs(q.z - well.z)) <= 4) return true;
        const i32 dx[4] = { 1, -1, 0, 0 }, dz[4] = { 0, 0, 1, -1 };
        for (int k = 0; k < 4; ++k)
            for (i32 dy = -1; dy <= 1; ++dy) {
                const i32 nx = q.x + dx[k], ny = q.y + dy, nz = q.z + dz[k];
                if (!standable(nx, ny, nz)) continue;
                if (dy > 0 && world::blocks().isSolid(blockAt(q.x, q.y + 2, q.z))) continue;
                if (!seen.insert(key(nx, ny, nz)).second) continue;
                todo.push_back({ nx, ny, nz });
            }
    }
    return false;
}
} // namespace

// Двор по хозяину и укладу (3.2.5, шаг 7): дрова у того, кто топит и
// рубит, грядка и стог у того, кто растит, сушильня у охотника, коновязь
// у стражи и таверны, вывеска у лавки и таверны. Прежде утварь шла
// жребием, и по двору не было видно, чей он.
void testYardsByRole() {
    group("деревня: двор и наружные детали — по хозяину и укладу");
    using namespace world;
    char m[200];

    // ---- Правило: что у кого, в своём дворе и без наложений ----
    struct Want { Household role; YardItem item; };
    const Want want[] = {
        { Household::Farmer, YardItem::Garden },       { Household::Farmer, YardItem::Haystack },
        { Household::Woodcutter, YardItem::Woodpile }, { Household::Hunter, YardItem::DryingRack },
        { Household::Healer, YardItem::Garden },       { Household::Smith, YardItem::Woodpile },
        { Household::Guard, YardItem::HitchingRail },  { Household::Elder, YardItem::Garden },
        { Household::Store, YardItem::Haystack },      { Household::Tavern, YardItem::HitchingRail },
        { Household::Workshop, YardItem::Woodpile },
    };
    auto footprint = [](const YardPiece& y, std::vector<glm::ivec2>& out) {
        auto row = [&](i32 n) { for (i32 i = 0; i < n; ++i) out.push_back(y.alongX ? glm::ivec2{ y.u + i, y.v } : glm::ivec2{ y.u, y.v + i }); };
        switch (y.item) {
            case YardItem::Garden:   for (i32 a = 0; a < 3; ++a) for (i32 b = 0; b < 3; ++b) out.push_back({ y.u + a, y.v + b }); break;
            case YardItem::Haystack: for (i32 a = 0; a < 2; ++a) for (i32 b = 0; b < 2; ++b) out.push_back({ y.u + a, y.v + b }); break;
            case YardItem::Woodpile: case YardItem::DryingRack: row(3); break;
            case YardItem::HitchingRail: row(4); break;
            case YardItem::Fence:
                for (i32 i = 0; i <= 4; ++i) { out.push_back({ y.u + i, y.v }); if (i) out.push_back({ y.u, y.v + i }); }
                break;
        }
    };
    bool fits = true, apart = true, found = true;
    for (u32 r = 0; r < (u32)Household::Count; ++r)
        for (u32 st = 0; st < 4; ++st)
            for (u32 rng : { 0u, 8u, 0x1234u, 0xFFFFFFFFu }) {
                const YardKit k = yardOf((Household)r, (VillageStyle)st, rng);
                std::vector<glm::ivec2> cells;
                for (u32 i = 0; i < k.count; ++i) footprint(k.pieces[i], cells);
                for (const glm::ivec2& c : cells) if (c.x < 0 || c.y < 0 || c.x > 4 || c.y > 4) fits = false;
                for (usize a = 0; a < cells.size(); ++a)
                    for (usize b = a + 1; b < cells.size(); ++b) if (cells[a] == cells[b]) apart = false;
            }
    for (const Want& w : want)
        for (u32 st = 0; st < 4; ++st) {
            const YardKit k = yardOf(w.role, (VillageStyle)st, 0x55u);
            bool has = false;
            for (u32 i = 0; i < k.count; ++i) has = has || k.pieces[i].item == w.item;
            if (!has) found = false;
        }
    check(fits, "утварь двора — в его пяти на пять клетках");
    check(apart, "вещи двора не налезают друг на друга");
    check(found, "у каждого хозяина — своё: грядка и стог, дрова, сушильня, коновязь");
    check(yardOf(Household::Trader, VillageStyle::Farmstead, 1).sign &&
              yardOf(Household::Tavern, VillageStyle::Garrison, 2).sign &&
              !yardOf(Household::Farmer, VillageStyle::Farmstead, 3).sign,
          "вывеска — у лавки и таверны, у прочих нет");

    // ---- В мире: двор стоит там, где его ставит правило ----
    blocks();
    constexpr u64 SEED = 4242;
    TerrainGenerator gen(SEED);
    const FeatureContext fc{ &gen, SEED };
    i32 yards = 0, matched = 0, racks = 0, rails = 0, grounded = 0, standing = 0;
    i32 valleyYards = 0, valleyMatched = 0;
    std::unordered_map<u64, std::unique_ptr<Chunk>> chunks;
    std::vector<TerrainGenerator::Column> cols;
    auto blockAt = [&](i32 x, i32 y, i32 z) -> u16 {
        const i32 chx = (i32)std::floor((f32)x / (f32)CHUNK_SIZE);
        const i32 chz = (i32)std::floor((f32)z / (f32)CHUNK_SIZE);
        const u64 key = ((u64)(u32)chx << 32) | (u32)chz;
        auto it = chunks.find(key);
        if (it == chunks.end()) {
            auto ch = std::make_unique<Chunk>();
            ch->coord = { chx, 0, chz };
            computeChunkColumns(gen, chx, chz, cols);
            generateChunkVoxels(*ch, gen, cols.data(), SEED);
            it = chunks.emplace(key, std::move(ch)).first;
        }
        const i32 lx = x - chx * CHUNK_SIZE, lz = z - chz * CHUNK_SIZE;
        if (!it->second->inBounds(lx, y, lz)) return AIR;
        return it->second->at(lx, y, lz);
    };
    for (i32 r = 0, villages = 0; r < 8 && villages < 3; ++r)
        for (i32 sz = -r; sz <= r && villages < 3; ++sz)
            for (i32 sx = -r; sx <= r && villages < 3; ++sx) {
                if (std::max(std::abs(sx), std::abs(sz)) != r) continue;
                const VillageSite v = villageAt(sx, sz, SEED, &gen);
                if (!v.exists) continue;
                ++villages;
                VillagePlot plots[VILLAGE_PLOTS_MAX];
                const u32 n = villagePlots(v, gen, SEED, plots);
                std::vector<Household> roster;
                villageRoster(v, sx, sz, SEED, roster);
                i32 owner[VILLAGE_PLOTS_MAX];
                houseOwners(v, n, roster, owner);
                for (u32 i = 0; i < n; ++i) {
                    const VillagePlot& p = plots[i];
                    if (!p.built) continue;
                    // Двор — за домом, угол — как у генератора (lotOf).
                    const i32 bx = p.face == Facing::NegX ? p.x + p.w + 1 : p.face == Facing::PosX ? p.x - 3 : p.x;
                    const i32 bz = p.face == Facing::NegZ ? p.z + p.d + 1 : p.face == Facing::PosZ ? p.z - 3 : p.z;
                    const u32 rng = feat_util::hashXZ(p.x, p.z, v.seed ^ 0x9D7u);
                    const YardKit k = yardOf(houseRole(roster, owner[i]), v.style, rng);
                    if (k.count == 0) continue;
                    ++yards;
                    // Первая вещь двора — по своему признаку в вокселях.
                    const YardPiece& y = k.pieces[0];
                    const i32 wx = bx + y.u, wz = bz + y.v;
                    // Земля — после рек, как её видит генерация двора
                    // (WSTR-002): у дома на дне долины утварь — там же, а
                    // не на высоте до рек.
                    bool wet = false, lava = false;
                    const i32 g = fc.groundAt(-1, -1, wx, wz, &wet, &lava);
                    if (wet || lava) { --yards; continue; }   // у воды утвари нет
                    bool ok = false;
                    switch (y.item) {
                        case YardItem::Garden:
                            for (i32 a = 0; a < 3 && !ok; ++a)
                                for (i32 b = 0; b < 3 && !ok; ++b) {
                                    const i32 gg = fc.groundAt(-1, -1, wx + a, wz + b);
                                    ok = blockAt(wx + a, gg - 1, wz + b) == DIRT && blockAt(wx + a, gg, wz + b) == LEAVES;
                                }
                            break;
                        case YardItem::Haystack: ok = blockAt(wx, g, wz) == THATCH; break;
                        case YardItem::Woodpile: ok = blockAt(wx, g, wz) == WOOD && blockAt(wx, g + 1, wz) == WOOD; break;
                        case YardItem::DryingRack:
                            ok = blockAt(wx, g + 1, wz) == WOOD && blockAt(wx, g + 2, wz) == PLANK;
                            racks += ok;
                            break;
                        case YardItem::HitchingRail:
                            ok = blockAt(wx, g, wz) == WOOD && blockAt(wx, g + 1, wz) == WOOD;
                            rails += ok;
                            break;
                        case YardItem::Fence: ok = true; break;   // изгородь ставится не на всякой земле
                    }
                    matched += ok;
                    // Двор в речной долине (земля после рек ниже рельефа
                    // больше чем на блок): утварь — там, на земле. Прежде она
                    // вставала на высоту до рек и висела; допуск в десятую
                    // часть дворов её прятал.
                    if (y.item != YardItem::Fence && gen.reliefHeight(wx, wz) - g > 1) {
                        ++valleyYards;
                        valleyMatched += ok ? 1 : 0;
                    }
                    // Стоит на твёрдом, а не висит: под ней не воздух и не вода.
                    if (ok && y.item != YardItem::Fence) {
                        const u16 under = blockAt(wx, g - 1, wz);
                        grounded += under != AIR && under != WATER ? 1 : 0;
                        ++standing;
                    }
                }
            }
    std::snprintf(m, sizeof(m), "дворов %d: первая вещь двора стоит в мире у %d (сушилен %d, коновязей %d), "
                  "на твёрдом %d из %d; в речной долине %d из %d", yards, matched, racks, rails, grounded, standing,
                  valleyMatched, valleyYards);
    check(yards > 10 && matched * 10 >= yards * 9 && grounded == standing && valleyMatched == valleyYards, m);
}

void testVillageHousesAreBuildings() {
    group("деревня: дом построен, а не насыпан");

    world::blocks();
    constexpr u64 SEED = 4242;
    world::ChunkManager mgr(SEED, 1);

    // Находим настоящую деревню — ту же, что найдёт спавнер NPC.
    world::VillageSite site;
    i32 sx = 0, sz = 0;
    for (i32 r = 0; r < 12 && !site.exists; ++r)
        for (i32 a = -r; a <= r && !site.exists; ++a)
            for (i32 b = -r; b <= r && !site.exists; ++b) {
                if (std::max(std::abs(a), std::abs(b)) != r) continue;
                const auto s2 = world::villageAt(a, b, SEED, &mgr.generator());
                if (s2.exists) { site = s2; sx = a; sz = b; }
            }
    if (!site.exists) { check(false, "деревня не нашлась ни в одном супер-чанке"); return; }
    check(true, "деревня найдена по общей раскладке");
    // И ВСЕ деревни на суше, а не только найденная.
    //
    // Размещение структур смотрит только на хэш и про рельеф не знает
    // ничего, поэтому деревни исправно вырастали в океане: дома по
    // колено в воде, дорожки на дне, жители посреди моря. Проверять
    // одну найденную мало — она-то как раз сухая.
    {
        int villages = 0, drowned = 0;
        // Диапазон широкий намеренно: деревня на пятачке суши
        // посреди залива — случай редкий, и на двух десятках
        // супер-чанков он просто не встречается.
        for (i32 a = -25; a <= 25; ++a)
            for (i32 b = -25; b <= 25; ++b) {
                const auto v = world::villageAt(a, b, SEED, &mgr.generator());
                if (!v.exists) continue;
                ++villages;
                const i32 minLand = world::TerrainGenerator::SEA_LEVEL + 2;
                if (mgr.generator().reliefHeight(v.center.x, v.center.z) < minLand) {
                    ++drowned;
                    continue;
                }
                // Мало сухого колодца: дома стоят на кольце радиусом
                // до 36, и деревня на пятачке суши посреди залива —
                // это всё та же деревня в море.
                int wet = 0;
                const i32 probe[8][2] = {
                    { 36, 0 }, { -36, 0 }, { 0, 36 }, { 0, -36 },
                    { 26, 26 }, { 26, -26 }, { -26, 26 }, { -26, -26 },
                };
                for (const auto& q : probe)
                    if (mgr.generator().reliefHeight(v.center.x + q[0],
                                                      v.center.z + q[1]) < minLand)
                        ++wet;
                if (wet > 2) ++drowned;
            }
        char vm[140];
        std::snprintf(vm, sizeof(vm), "деревень в округе %d, из них в воде %d",
                      villages, drowned);
        check(villages > 5, vm);
        check(drowned == 0, "ни одна деревня не стоит в море");
    }
    (void)sx; (void)sz;

    // Радиус осмотра. Дома с дворами стоят в следе деревни — до 46
    // блоков от колодца по каждой оси (villagePlots), плюс свес кровли:
    // окна в ±40 когда-то не хватало, и до проверки дверей доходил
    // один дом из десяти.
    constexpr i32 VR = 56;

    // Генерируем чанки вокруг колодца с запасом на целые чанки.
    const i32 c0x = (i32)std::floor((f32)(site.center.x - VR) / world::CHUNK_SIZE) - 1;
    const i32 c1x = (i32)std::floor((f32)(site.center.x + VR) / world::CHUNK_SIZE) + 1;
    const i32 c0z = (i32)std::floor((f32)(site.center.z - VR) / world::CHUNK_SIZE) - 1;
    const i32 c1z = (i32)std::floor((f32)(site.center.z + VR) / world::CHUNK_SIZE) + 1;

    struct Col { i32 cx, cz; std::unique_ptr<world::Chunk> ch; };
    std::vector<Col> world_;
    std::vector<world::TerrainGenerator::Column> cols;
    for (i32 cx = c0x; cx <= c1x; ++cx)
        for (i32 cz = c0z; cz <= c1z; ++cz) {
            auto ch = std::make_unique<world::Chunk>();
            ch->coord = { cx, 0, cz };
            world::computeChunkColumns(mgr.generator(), cx, cz, cols);
            world::generateChunkVoxels(*ch, mgr.generator(), cols.data(), SEED);
            world_.push_back({ cx, cz, std::move(ch) });
        }

    auto blockAt = [&](i32 wx, i32 wy, i32 wz) -> u16 {
        const i32 cx = (i32)std::floor((f32)wx / world::CHUNK_SIZE);
        const i32 cz = (i32)std::floor((f32)wz / world::CHUNK_SIZE);
        for (const auto& e : world_)
            if (e.cx == cx && e.cz == cz) {
                const i32 lx = wx - cx * world::CHUNK_SIZE;
                const i32 lz = wz - cz * world::CHUNK_SIZE;
                if (!e.ch->inBounds(lx, wy, lz)) return world::AIR;
                return e.ch->at(lx, wy, lz);
            }
        return world::UNKNOWN;
    };

    // ---- 0. Станки и алтарь деревни — блоками у колодца ----
    //
    // Их ставили сущностями без модели отдельные системы, да ещё по
    // своему хэшу места деревни: станка и алтаря не было видно, а
    // «верстак рядом» подсказывал в пустом месте. Теперь это блоки с
    // моделью, и стоят они у колодца настоящей деревни.
    {
        int bench = 0, anvil = 0, alchemy = 0, altar = 0, floating = 0;
        for (i32 wx = site.center.x - 6; wx <= site.center.x + 6; ++wx)
            for (i32 wz = site.center.z - 6; wz <= site.center.z + 6; ++wz)
                for (i32 y = 1; y < world::CHUNK_SIZE_Y; ++y) {
                    const u16 b = blockAt(wx, y, wz);
                    if (!world::isModelBlock(b)) continue;
                    bench   += b == world::WORKBENCH;
                    anvil   += b == world::ANVIL;
                    alchemy += b == world::ALCHEMY_TABLE;
                    altar   += b == world::ENCHANT_ALTAR;
                    if (!world::blocks().isSolid(blockAt(wx, y - 1, wz))) ++floating;
                }
        char sm[160];
        std::snprintf(sm, sizeof(sm), "у колодца: верстаков %d, наковален %d, алхимических столов %d, "
                      "алтарей %d", bench, anvil, alchemy, altar);
        check(bench >= 1 && anvil == 1 && alchemy == 1 && altar == 1, sm);
        check(floating == 0, "станки и алтарь стоят на земле, а не висят");
        check(crafting::stationOfBlock(world::ANVIL) == crafting::StationType::Anvil,
              "и открывают свои рецепты, как поставленные игроком");
    }

    // ---- 1. Материалы дома ----
    //
    // Материалы спрашиваем у мира: укладов четыре, и доска с соломой
    // — только один из них. Зашить их в проверку значило бы
    // проверять одну деревню из четырёх, а про остальные врать.
    const world::VillageMaterials kit = world::villageMaterialsOf(site.style);
    {
        char sm[120];
        std::snprintf(sm, sizeof(sm), "уклад деревни: %s",
                      world::villageStyleName(site.style));
        check(true, sm);
    }
    int thatch = 0, plank = 0, glass = 0, lantern = 0, lavaInVillage = 0;
    i32 yLo = 200, yHi = 0;
    for (i32 wx = site.center.x - VR; wx <= site.center.x + VR; ++wx)
        for (i32 wz = site.center.z - VR; wz <= site.center.z + VR; ++wz)
            for (i32 y = 0; y < world::CHUNK_SIZE_Y; ++y) {
                const u16 b = blockAt(wx, y, wz);
                if (b == kit.roof)  { ++thatch;  yLo = std::min(yLo, y); yHi = std::max(yHi, y); }
                else if (b == kit.wall)   ++plank;
                else if (b == world::GLASS)   ++glass;
                else if (b == world::LANTERN) ++lantern;
                else if (b == world::LAVA) {
                    // Природная лава рядом с деревней — дело мира.
                    // Лава В ДОМЕ — та, у которой рядом стена из
                    // доски: именно она и лежала вместо очага.
                    bool indoors = false;
                    for (i32 ox = -3; ox <= 3 && !indoors; ++ox)
                        for (i32 oz = -3; oz <= 3 && !indoors; ++oz)
                            if (blockAt(wx + ox, y, wz + oz) == kit.wall)
                                indoors = true;
                    if (indoors) ++lavaInVillage;
                }
            }

    {
        char dm[200];
        std::snprintf(dm, sizeof(dm),
                      "деревня разобрана: стен %d, кровли %d, стекла %d, фонарей %d",
                      plank, thatch, glass, lantern);
        check(true, dm);
    }
    check(plank   > 0, "у дома есть стены из материала уклада");
    check(thatch  > 0, "и кровля из него же");
    check(glass   > 0, "в домах есть окна");
    check(lantern > 0, "и фонарь вместо лужи лавы");
    check(lavaInVillage == 0, "лавы в домах нет");

    // ---- 2. Кровля двускатная, а не плоская ----
    //
    // Считать солому по уровням НЕЛЬЗЯ: дома стоят на разной высоте,
    // и уровни разных домов складываются в кашу. Первая версия этой
    // проверки так и делала — и пережила мутацию «крыша снова
    // плоская».
    //
    // Смотрим на ОДИН дом: собираем связные пятна соломы и в каждом
    // сравниваем высоту конька с высотой свеса. У ската разница есть,
    // у плиты все столбцы одной высоты.
    {
        check(yHi > yLo + 1, "кровля занимает несколько уровней по высоте");

        const i32 x0 = site.center.x - VR, x1 = site.center.x + VR;
        const i32 z0 = site.center.z - VR, z1 = site.center.z + VR;
        const i32 w = x1 - x0 + 1, d = z1 - z0 + 1;

        // Верх соломы в каждом столбце; -1 — соломы нет.
        std::vector<i32> top((usize)w * d, -1);
        for (i32 x = x0; x <= x1; ++x)
            for (i32 z = z0; z <= z1; ++z)
                for (i32 y = yHi; y >= yLo; --y)
                    if (blockAt(x, y, z) == kit.roof) {
                        top[(usize)(x - x0) * d + (z - z0)] = y;
                        break;
                    }

        std::vector<bool> seen((usize)w * d, false);
        int roofs = 0, pitched = 0;
        for (i32 ix = 0; ix < w; ++ix)
            for (i32 iz = 0; iz < d; ++iz) {
                const usize s0 = (usize)ix * d + iz;
                if (seen[s0] || top[s0] < 0) continue;

                // Волна по связному пятну соломы — это один дом.
                std::vector<usize> stack{ s0 };
                seen[s0] = true;
                i32 lo = top[s0], hi = top[s0], cells = 0;
                while (!stack.empty()) {
                    const usize cur = stack.back(); stack.pop_back();
                    ++cells;
                    lo = std::min(lo, top[cur]);
                    hi = std::max(hi, top[cur]);
                    const i32 cxi = (i32)(cur / (usize)d), czi = (i32)(cur % (usize)d);
                    const i32 dx[4] = { 1, -1, 0, 0 }, dz[4] = { 0, 0, 1, -1 };
                    for (int k = 0; k < 4; ++k) {
                        const i32 nx = cxi + dx[k], nz = czi + dz[k];
                        if (nx < 0 || nz < 0 || nx >= w || nz >= d) continue;
                        const usize ns = (usize)nx * d + nz;
                        if (seen[ns] || top[ns] < 0) continue;
                        seen[ns] = true;
                        stack.push_back(ns);
                    }
                }
                if (cells < 12) continue;      // не крыша, а обрывок
                ++roofs;
                if (hi - lo >= 2) ++pitched;
            }

        check(roofs > 0, "крыши нашлись");
        check(pitched == roofs,
              "у каждой крыши есть конёк и свес — это скат, а не плита");
    }

    // Двери, найденные при разборе стен, — их же потом проходят
    // дорожками.
    std::vector<glm::ivec3> doorCells;

    // ---- 3. В дом можно войти ----
    //
    // Ищем проёмы: воздух в стене из доски на уровне земли. Дверь
    // высотой в два блока — иначе в неё не пройти.
    {
        int doors = 0;
        for (i32 wx = site.center.x - VR; wx <= site.center.x + VR; ++wx)
            for (i32 wz = site.center.z - VR; wz <= site.center.z + VR; ++wz)
                for (i32 y = 1; y < world::CHUNK_SIZE_Y - 3; ++y) {
                    if (blockAt(wx, y, wz) != world::AIR) continue;
                    if (blockAt(wx, y + 1, wz) != world::AIR) continue;
                    if (blockAt(wx, y - 1, wz) != world::STONE) continue;
                    // По бокам — доска: значит это проём в стене.
                    auto wall = [&](i32 bx, i32 by, i32 bz) {
                        const u16 b = blockAt(bx, by, bz);
                        // Косяком бывает и угловая стойка из бревна.
                        return b == kit.wall || b == kit.post;
                    };
                    const bool jambX = wall(wx-1, y, wz) && wall(wx+1, y, wz);
                    const bool jambZ = wall(wx, y, wz-1) && wall(wx, y, wz+1);
                    if (!jambX && !jambZ) continue;
                    // Над проёмом — перемычка: стена продолжается над
                    // дверью. Щель между углом дома и стойкой навеса или
                    // столбом изгороди сверху открыта — это не дверь.
                    if (blockAt(wx, y + 2, wz) == world::AIR) continue;
                    // Дверь принадлежит ДОМУ, а над домом кровля.
                    // Просвет между столбами изгороди на каменной
                    // дорожке выглядел ровно так же.
                    bool roofed = false;
                    for (i32 yy = y + 1; yy < world::CHUNK_SIZE_Y; ++yy)
                        if (blockAt(wx, yy, wz) == kit.roof) { roofed = true; break; }
                    if (roofed) ++doors;
                }
        char dm2[120];
        std::snprintf(dm2, sizeof(dm2), "дверных проёмов в два блока: %d", doors);
        check(doors > 0, dm2);

        // И смотрят они НА ДЕРЕВНЮ. Раньше дверь всегда была в стене
        // -Z, и у половины домов вход выходил в поле.
        //
        // Двери — по раскладке (villagePlots), а не по косякам в
        // вокселях: косяк бывает каменным (цоколь кузни, склада,
        // караульни), проём — шириной в два-три блока (таверна, амбар),
        // и поиск по косякам из стены уклада их не видел: проверялись
        // восемь домов из одиннадцати. Воксели подтверждают, что проём
        // на месте и в него можно войти.
        int facingWell = 0, facingAway = 0, shut = 0, houses = 0;
        doorCells.clear();
        world::VillagePlot plots[world::VILLAGE_PLOTS_MAX];
        const u32 np = world::villagePlots(site, mgr.generator(), SEED, plots);
        const world::FeatureContext fc{ &mgr.generator(), SEED };
        for (u32 i = 0; i < np; ++i) {
            const world::VillagePlot& p = plots[i];
            if (!p.built) continue;
            ++houses;
            const i32 nx = p.face == world::Facing::NegX ? -1 : p.face == world::Facing::PosX ? 1 : 0;
            const i32 nz = p.face == world::Facing::NegZ ? -1 : p.face == world::Facing::PosZ ? 1 : 0;
            const i32 floorY = world::houseFloorY(fc, p.x, p.z, p.w, p.d);
            // Проём — в стене, за клеткой перед дверью.
            const i32 jx = p.doorX - nx, jz = p.doorZ - nz;
            if (blockAt(jx, floorY, jz) != world::AIR || blockAt(jx, floorY + 1, jz) != world::AIR) ++shut;
            // Наружу из двери — к своей улице (точка выхода на неё), а не
            // в поле. Улица идёт от колодца, так дверь смотрит в деревню.
            const i32 dot = nx * (p.streetX - p.doorX) + nz * (p.streetZ - p.doorZ);
            if (dot > 0) ++facingWell; else ++facingAway;
            doorCells.push_back({ p.doorX, floorY, p.doorZ });
        }
        char dm[160];
        std::snprintf(dm, sizeof(dm), "домов %d: двери к улице %d, от неё и поперёк %d, проём закрыт %d",
                      houses, facingWell, facingAway, shut);
        check(houses > 0 && shut == 0, dm);
        check(facingAway == 0, "дверь каждого дома смотрит в деревню — к своей улице");
    }

    // ---- 4. Дом не заливает соломой изнутри ----
    //
    // Скат кладётся слоями, и если не вычищать пространство под ним,
    // чердак оказывается сплошным. Фонарь под коньком — свидетель:
    // он обязан стоять в воздухе, а не в толще соломы.
    {
        int buried = 0, checked = 0;
        for (i32 wx = site.center.x - VR; wx <= site.center.x + VR; ++wx)
            for (i32 wz = site.center.z - VR; wz <= site.center.z + VR; ++wz)
                for (i32 y = 1; y < world::CHUNK_SIZE_Y - 1; ++y) {
                    if (blockAt(wx, y, wz) != world::LANTERN) continue;
                    // Уличный фонарь стоит на столбе, и под ним дерево —
                    // это не завал. Домовой отличается кровлей над ним.
                    bool roofed = false;
                    for (i32 yy = y + 1; yy < world::CHUNK_SIZE_Y; ++yy)
                        if (blockAt(wx, yy, wz) == kit.roof) { roofed = true; break; }
                    if (!roofed) continue;
                    ++checked;
                    // Под фонарём — внутренность дома, она обязана быть
                    // проходимой.
                    if (blockAt(wx, y - 1, wz) != world::AIR) ++buried;
                }
        check(checked > 0, "фонари нашлись");
        check(buried == 0, "под фонарём — жилое пространство, а не завал");
    }

    // ---- 4б. Кровля не дырявая ----
    //
    // Скаты обязаны сойтись. Пока каждый уровень просто сдвигался
    // внутрь на блок, при ширине в пять они останавливались, не
    // встретившись, и вдоль всего конька оставалась щель: дом стоял с
    // открытым верхом. Проверка это и нашла.
    //
    // Смотрим сверху: над каждым фонарём в доме обязана быть кровля.
    // Фонарь висит под коньком, то есть ровно там, где щель и была.
    {
        int roofed = 0, open_ = 0;
        for (i32 wx = site.center.x - VR; wx <= site.center.x + VR; ++wx)
            for (i32 wz = site.center.z - VR; wz <= site.center.z + VR; ++wz)
                for (i32 y = 1; y < world::CHUNK_SIZE_Y - 1; ++y) {
                    if (blockAt(wx, y, wz) != world::LANTERN) continue;
                    // Уличный фонарь стоит на столбе из дерева.
                    if (blockAt(wx, y - 1, wz) == kit.post) continue;
                    bool cover = false;
                    for (i32 yy = y + 1; yy < world::CHUNK_SIZE_Y; ++yy)
                        if (blockAt(wx, yy, wz) == kit.roof) { cover = true; break; }
                    if (cover) ++roofed; else ++open_;
                }
        check(roofed > 0, "дома под кровлей");
        check(open_ == 0, "и ни одного с щелью по коньку");
    }

    // ---- 4в. Деревня обжита ----
    //
    // Шесть домов и колодец на пустой траве — это не деревня, а
    // макет. Обжитой её делают вещи, которые ставят вокруг себя
    // живущие люди: дорожка, поленница, стог, грядка, изгородь,
    // фонарь у дороги.
    {
        int streetLamps = 0, hay = 0, garden = 0;
        for (i32 wx = site.center.x - VR; wx <= site.center.x + VR; ++wx)
            for (i32 wz = site.center.z - VR; wz <= site.center.z + VR; ++wz)
                for (i32 y = 1; y < world::CHUNK_SIZE_Y - 1; ++y) {
                    const u16 b = blockAt(wx, y, wz);
                    if (b == world::LANTERN && blockAt(wx, y - 1, wz) == world::WOOD)
                        ++streetLamps;
                    // Стог — солома под открытым небом, а не кровля.
                    if (b == world::THATCH) {
                        bool sky = true;
                        for (i32 yy = y + 1; yy < world::CHUNK_SIZE_Y; ++yy)
                            if (blockAt(wx, yy, wz) != world::AIR) { sky = false; break; }
                        if (sky && blockAt(wx, y - 1, wz) == world::THATCH) ++hay;
                    }
                    // Всходы на вскопанной земле.
                    if (b == world::LEAVES && blockAt(wx, y - 1, wz) == world::DIRT)
                        ++garden;
                }
        // Дорожка проверяется СВЯЗНОСТЬЮ, а не количеством камня на
        // поверхности: камень выходит наружу и сам по себе — на
        // склонах и осыпях, — и первая версия проверки пережила
        // мутацию «дорожек нет», насчитав восемьдесят пять природных
        // блоков.
        //
        // От каждой двери идём шагами игрока по камню: клетка
        // проходима, если под ногами камень, а на уровне ног и головы
        // — не твёрдое и не вода; шаг — к соседу по стороне, вверх или
        // вниз не больше блока. Дошли до колодца (за оголовком в два
        // блока — улица) — дверь связана с деревней мостовой. Прежде
        // мерилась прямая от двери к колодцу; дома стоят вдоль улиц, и
        // путь идёт по улице, а не по прямой. Настил крыльца перед
        // дверью — тоже пол, а не трава (HouseShape::trim).
        const u16 deck = kit.roof == world::PLANK ? world::WOOD : world::PLANK;
        auto reachesWell = [&](const glm::ivec3& from) {
            return pavedWalkToWell(blockAt, from, site.center, VR, deck);
        };
        int doorsWalked = 0, doorsLinked = 0;
        for (const auto& dpos : doorCells) {
            ++doorsWalked;
            if (reachesWell(dpos)) ++doorsLinked;
        }
        char pm[180];
        std::snprintf(pm, sizeof(pm),
                      "дорожки: от %d дверей из %d до колодца по мостовой; фонарей %d, стогов %d, всходов %d",
                      doorsLinked, doorsWalked, streetLamps, hay, garden);
        check(true, pm);
        check(doorsWalked > 0, "от дверей до колодца есть что мерить");
        check(doorsLinked == doorsWalked, "от каждой двери до колодца — мостовой, а не по траве");
        check(streetLamps > 0, "у дороги стоят фонари");
        check(hay + garden > 0, "во дворах есть утварь: стога и грядки");
    }

    // ---- 5. Жители появляются В деревне ----
    //
    // Спавнер раскладку деревни СПРАШИВАЕТ у генератора, а не
    // повторяет его правила у себя. Пока повторял, расхождение было
    // бы молчаливым: сдвинутый порог — и жители стоят в чистом поле.
    //
    // Житель встаёт только в построенный чанк: деревню — построить.
    {
        const bool ownJobs = !jobs::gJobs.running();
        if (ownJobs) jobs::gJobs.start(2);
        world::ChunkManager live(SEED, 2);
        if (!loadAroundWell(live, site)) { if (ownJobs) jobs::gJobs.stop(); return; }
        ecs::Registry reg;
        npc::NpcSpawner sp;
        const glm::vec3 at{ (f32)site.center.x, 64.f, (f32)site.center.z };
        // Спавнер копит свой таймер по 1/60 за вызов и просыпается
        // раз в 0.75 с. Один вызов не делает ничего.
        for (int i = 0; i < 60; ++i) sp.update(live, reg, sim::one({ ecs::Entity{}, at }), SEED);

        auto& pool = reg.pool<npc::NpcTag>();
        int far = 0, total = 0;
        for (usize i = 0; i < pool.size(); ++i) {
            const ecs::Entity e = pool.entityAt((u32)i);
            const auto* tf = reg.get<ecs::Transform>(e);
            if (!tf) continue;
            ++total;
            const f32 dx = tf->position.x - (f32)site.center.x;
            const f32 dz = tf->position.z - (f32)site.center.z;
            if (std::sqrt(dx * dx + dz * dz) > 48.f) ++far;
        }
        check(total > 0, "жители появились");
        check(far == 0, "и все — внутри той деревни, которую построил генератор");
        if (ownJobs) jobs::gJobs.stop();
    }
}

// ------------------------------------------------------------
// Мир отвечает на запрос вокселя честно
//
// Чанк попадает в карту сразу, а генерируется в фоне, и до конца
// генерации его воксели — нули. Если выдавать их за воздух, всё, что
// опирается на мир, шагает в пустоту: игрок проваливался сквозь землю
// на старте и падал бесконечно, потому что ниже нулевой отметки тоже
// был «воздух».
// ------------------------------------------------------------
void testWorldQueries() {
    group("world::ChunkManager::getVoxel");

    world::ChunkManager mgr(12345, 2);

    check(mgr.getVoxel(0, -1, 0) != world::AIR,
          "ниже мира не воздух — провалиться некуда");
    check(mgr.getVoxel(0, -500, 0) != world::AIR,
          "глубоко под миром тоже не воздух");
    check(mgr.getVoxel(1'000'000, 32, 1'000'000) != world::AIR,
          "незагруженный чанк не выдаётся за воздух");
    check(mgr.getVoxel(0, world::CHUNK_SIZE_Y, 0) == world::AIR,
          "выше мира воздух");
    check(mgr.getVoxel(0, world::CHUNK_SIZE_Y + 100, 0) == world::AIR,
          "высоко над миром тоже воздух");

    auto& reg = world::blocks();
    check(reg.isSolid(mgr.getVoxel(0, -1, 0)),
          "то, что ниже мира, твёрдое — на нём можно стоять");
    check(reg.isSolid(mgr.getVoxel(1'000'000, 32, 1'000'000)),
          "незагруженный чанк считается твёрдым");
}


// ------------------------------------------------------------
// Курсор чтения вокселей обязан отвечать ровно то же, что
// ChunkManager::getVoxel. Он ускоряет чтение вдесятеро, и вся его
// ценность держится на том, что правила краёв мира, незагруженных
// чанков и перехода через границу чанка у него те же самые.
// ------------------------------------------------------------
void testVoxelReader() {
    group("world::VoxelReader");

    world::blocks();
    world::ChunkManager mgr(777, 2);

    // Набор точек, задевающий все особые случаи: над миром, под миром,
    // далеко за пределами загруженного, и проход через границы чанков
    // по обеим осям, включая отрицательные координаты.
    const i32 pts[][3] = {
        { 0, 0, 0 }, { 0, -1, 0 }, { 0, -500, 0 },
        { 0, world::CHUNK_SIZE_Y, 0 }, { 0, world::CHUNK_SIZE_Y + 50, 0 },
        { 31, 40, 31 }, { 32, 40, 32 }, { 33, 40, 33 },
        { -1, 40, -1 }, { -32, 40, -32 }, { -33, 40, -33 },
        { 1'000'000, 32, 1'000'000 }, { -1'000'000, 32, -1'000'000 },
    };

    bool same = true;
    {
        world::VoxelReader rd(mgr);
        for (const auto& p : pts)
            if (rd.at(p[0], p[1], p[2]) != mgr.getVoxel(p[0], p[1], p[2])) same = false;
    }
    check(same, "ответ совпадает с getVoxel в особых точках");

    // Длинный проход по нескольким чанкам подряд: именно здесь курсор
    // переоткрывает чанк, и именно здесь легче всего разойтись.
    bool sameRun = true;
    {
        world::VoxelReader rd(mgr);
        for (i32 x = -70; x <= 70; x += 7)
            for (i32 z = -70; z <= 70; z += 7)
                for (i32 y = 0; y < world::CHUNK_SIZE_Y; y += 17)
                    if (rd.at(x, y, z) != mgr.getVoxel(x, y, z)) sameRun = false;
    }
    check(sameRun, "ответ совпадает при переходах через границы чанков");

    // Два курсора подряд по одним и тем же точкам дают одно и то же:
    // состояние курсора не должно влиять на ответ.
    bool stable = true;
    {
        world::VoxelReader a(mgr), b(mgr);
        for (i32 y = 0; y < world::CHUNK_SIZE_Y; y += 5) {
            (void)b.at(999, y, 999);          // уводим второй курсор в другой чанк
            if (a.at(4, y, 4) != b.at(4, y, 4)) stable = false;
        }
    }
    check(stable, "ответ не зависит от истории обращений курсора");

    // isSolid — та же таблица блоков, что у мира.
    bool solidSame = true;
    {
        world::VoxelReader rd(mgr);
        auto& reg = world::blocks();
        for (i32 y = -2; y < world::CHUNK_SIZE_Y + 2; y += 11)
            if (rd.isSolid(5, y, 5) != reg.isSolid(mgr.getVoxel(5, y, 5))) solidSame = false;
    }
    check(solidSame, "isSolid согласован с таблицей блоков");
}

// ------------------------------------------------------------
// Курсор отпускает замок сам, как только поток лезет в менеджер
//
// Курсор держит разделяемый замок вокселей чанка между чтениями.
// Раньше отпустить его перед обращением к менеджеру был обязан
// вызывающий (release()), и забытый вызов давал порядок замков
// «воксели → карта чанков», обратный обычному, а запись блока в чанк
// под курсором — самоблокировку: уникальный замок записи ждал
// разделяемого, который держит этот же поток. Теперь захват карты
// чанков сперва отпускает курсоры своего потока.
//
// Самоблокировка проверяется в отдельном потоке со сторожем: если
// она вернётся, повиснет поток, а не весь прогон.
// ------------------------------------------------------------
void testVoxelReaderLetsGo() {
    group("world::VoxelReader: замок отпускается сам");

    world::blocks();
    const bool ownJobs = !jobs::gJobs.running();
    if (ownJobs) jobs::gJobs.start(2);
    {
        world::ChunkManager mgr(0x10C4ULL, 1);
        bool ready = loadUntilReady(mgr, { 5.f, 70.f, 5.f }, 5, 5);
        check(ready, "чанк под курсором построен");

        using world::VoxelReader;
        {
            VoxelReader rd(mgr);
            (void)rd.at(5, 40, 5);
            check(VoxelReader::heldOnThread() == 1, "курсор держит замок чанка");
            (void)mgr.getVoxel(5, 40, 5);
            check(VoxelReader::heldOnThread() == 0,
                  "обращение к менеджеру отпустило курсор");
            check(rd.at(5, 40, 5) == mgr.getVoxel(5, 40, 5),
                  "и курсор читает дальше, открыв чанк заново");

            VoxelReader other(mgr);
            (void)rd.at(5, 40, 5);
            (void)other.at(5, 41, 5);
            check(VoxelReader::heldOnThread() == 1,
                  "второй курсор, открывая чанк, отпустил первый");
        }
        check(VoxelReader::heldOnThread() == 0, "разрушенные курсоры вышли из списка");

        // Запись в чанк под курсором тем же потоком.
        const i32 y = world::CHUNK_SIZE_Y - 2;
        std::atomic<bool> done{false};
        u16 seen = 0;
        std::thread writer([&] {
            VoxelReader rd(mgr);
            (void)rd.at(5, y, 5);
            mgr.setVoxel(5, y, 5, world::STONE);
            seen = rd.at(5, y, 5);
            done.store(true);
        });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!done.load() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (!done.load()) {
            check(false, "запись в чанк под курсором не повисла");
            // Поток держит замки мира навсегда: ни разрушить мир, ни
            // дождаться потока нельзя. Итог — и выход.
            std::fflush(stdout);
            std::_Exit(summary());
        }
        writer.join();
        check(true, "запись в чанк под курсором не повисла");
        check(seen == world::STONE, "курсор видит записанный блок");
    }
    if (ownJobs) jobs::gJobs.stop();
}


/// Гидросеть: граф стока, накопление, сшивка плиток и воксели русла.
///
/// Проверяются свойства, а не картинка: вода не поднимается вниз по
/// течению, сток после слияния не меньше суммы притоков, ребро,
/// ушедшее в соседнюю плитку, продолжается там из той же точки на
/// той же высоте, и вода в чанке не выливается на сушу.
void testRivers() {
    group("реки: водосборы, накопление стока, сшивка плиток, русла в чанке");
    namespace hy = world::hydro;

    constexpr u64 SEED = 0xC0FFEEull;
    world::TerrainGenerator gen(SEED);
    const auto& hydro = gen.hydrology();

    // Плитки 2x2 вокруг начала координат: у них общий угол, и через
    // него проходят все четыре шва.
    std::map<std::pair<i32, i32>, std::shared_ptr<const hy::Tile>> tiles;
    for (i32 tz = -1; tz <= 0; ++tz)
        for (i32 tx = -1; tx <= 0; ++tx)
            tiles[{ tx, tz }] = hydro.tile(tx, tz);

    auto tileOfNode = [](i32 n) { return hy::tileOfNode(n); };

    i32 paths = 0, mouths = 0, crossSeam = 0, seamBroken = 0;
    i32 levelRises = 0, flowDrops = 0, confluences = 0, narrowAfter = 0;
    i32 lakeNodes = 0, deltaArms = 0, braided = 0, waterfalls = 0;
    u8 maxOrder = 0;
    f32 maxFlow = 0.f;

    for (const auto& [key, T] : tiles) {
        // Сколько речного стока приходит в каждый узел ядра.
        std::map<std::pair<i32, i32>, std::pair<f32, i32>> inflow;
        for (const auto& p : T->paths) {
            if (p.kind == hy::PATH_DELTA) { ++deltaArms; continue; }
            ++paths;
            maxOrder = std::max(maxOrder, p.order);
            maxFlow = std::max(maxFlow, p.flow);
            if (p.mouth) ++mouths;

            for (u32 s = 1; s < p.count; ++s) {
                const auto& a = T->samples[p.first + s - 1];
                const auto& b = T->samples[p.first + s];
                if (b.waterY > a.waterY) ++levelRises;
                if (b.flags & hy::SF_PLUNGE) ++waterfalls;
                if (b.braid > 0.5f) ++braided;
            }
            if (!p.mouth) {
                auto& in = inflow[{ p.toI, p.toJ }];
                in.first += p.flow;
                in.second += 1;
            }

            // Продолжение ребра: путь из узла-приёмника, в своей
            // плитке или в соседней.
            if (p.mouth) continue;
            const auto owner = tiles.find({ tileOfNode(p.toI), tileOfNode(p.toJ) });
            if (owner == tiles.end()) continue;
            const hy::Tile& U = *owner->second;
            if (&U != T.get()) ++crossSeam;
            const hy::Path* next = nullptr;
            for (const auto& q : U.paths)
                if (q.kind == hy::PATH_RIVER && q.fromI == p.toI && q.fromJ == p.toJ) {
                    next = &q;
                    break;
                }
            if (!next) { ++seamBroken; continue; }
            if (next->flow + 1e-3f < p.flow) ++flowDrops;
            const auto& end = T->samples[p.first + p.count - 1];
            const auto& start = U.samples[next->first];
            if (std::fabs(end.x - start.x) > 0.01f || std::fabs(end.z - start.z) > 0.01f ||
                end.waterY != start.waterY)
                ++seamBroken;
        }

        for (const auto& [node, in] : inflow) {
            if (in.second < 2) continue;
            for (const auto& q : T->paths) {
                if (q.kind != hy::PATH_RIVER || q.fromI != node.first ||
                    q.fromJ != node.second) continue;
                ++confluences;
                if (q.flow + 1e-3f < in.first) ++flowDrops;
                // После слияния русло не уже самого широкого притока.
                const f32 hwOut = hy::halfWidthForFlow(q.flow);
                f32 hwIn = 0.f;
                for (const auto& p : T->paths)
                    if (p.kind == hy::PATH_RIVER && !p.mouth &&
                        p.toI == node.first && p.toJ == node.second)
                        hwIn = std::max(hwIn, hy::halfWidthForFlow(p.flow));
                if (hwOut + 1e-4f < hwIn) ++narrowAfter;
            }
        }
        for (u8 f : T->nodeFlags) if (f & hy::NF_LAKE) ++lakeNodes;
    }

    {
        char m[240];
        std::snprintf(m, sizeof(m),
                      "рёбер %d, устьев %d, через швы %d, слияний %d, узлов озёр %d, "
                      "рукавов дельт %d, порядок до %u, наибольший сток %.0f",
                      paths, mouths, crossSeam, confluences, lakeNodes, deltaArms,
                      (unsigned)maxOrder, maxFlow);
        check(true, m);
    }
    check(paths > 200, "у мира есть речная сеть, а не пара рек");
    check(mouths > 5, "реки доходят до моря");
    check(maxOrder >= 3, "притоки ветвятся: есть реки третьего порядка и выше");
    check(maxFlow > 20.f * hy::RIVER_FLOW, "сток копится: большие реки на порядок полноводнее ручьёв");
    check(levelRises == 0, "уровень воды нигде не поднимается вниз по течению");
    check(crossSeam > 0, "проверка видела рёбра, переходящие в соседнюю плитку");
    check(seamBroken == 0, "ребро продолжается в соседней плитке из той же точки на той же высоте");
    check(confluences > 20, "реки сливаются");
    check(flowDrops == 0, "после слияния сток не меньше суммы притоков");
    check(narrowAfter == 0, "после слияния русло не уже притока");
    check(lakeNodes > 0, "во впадинах на реках стоят озёра");

    // ---- детерминированность и кэш ----
    {
        world::TerrainGenerator again(SEED);
        const auto a = hydro.tile(0, 0);
        const auto b = again.hydrology().tile(0, 0);
        bool same = a->samples.size() == b->samples.size() &&
                    a->paths.size() == b->paths.size();
        for (usize i = 0; same && i < a->samples.size(); ++i)
            same = a->samples[i].x == b->samples[i].x &&
                   a->samples[i].z == b->samples[i].z &&
                   a->samples[i].waterY == b->samples[i].waterY &&
                   a->samples[i].flow == b->samples[i].flow;
        check(same, "та же плитка в другом генераторе того же мира совпадает до бита");
        const u32 built = hydro.tilesBuilt();
        (void)hydro.tile(0, 0);
        check(hydro.tilesBuilt() == built, "повторный запрос плитки берёт её из кэша");
    }

    // ---- русло в чанке ----
    //
    // Берём чанки, через которые идут речные рёбра, и проверяем
    // воксели: вода есть, течение запечено, на сушу не выливается.
    i32 riverChunks = 0, waterTops = 0, baked = 0, moving = 0, leaks = 0;
    i32 pointMismatch = 0;
    {
        const auto T = tiles[{ 0, 0 }];
        // Чанки — вразброс по всей сети, а не первые десять рёбер
        // списка: те лежат рядом, на одной реке, и доля стоячей воды
        // по ним — жребий одного озера, а не свойство сети.
        std::vector<std::pair<i32, i32>> all;
        for (const auto& p : T->paths) {
            if (p.kind != hy::PATH_RIVER || p.flow < 60.f || p.mouth) continue;
            const auto& mid = T->samples[p.first + p.count / 2];
            all.push_back({ (i32)std::floor(mid.x / 32.f), (i32)std::floor(mid.z / 32.f) });
        }
        std::set<std::pair<i32, i32>> wanted;
        const usize stride = std::max<usize>(1, all.size() / 40);
        for (usize i = 0; i < all.size() && wanted.size() < 40; i += stride)
            wanted.insert(all[i]);
        auto chunk = std::make_unique<world::Chunk>();
        std::vector<world::TerrainGenerator::Column> cols;
        for (const auto& [cx, cz] : wanted) {
            chunk->coord = { cx, 0, cz };
            world::computeChunkColumns(gen, cx, cz, cols);
            world::generateChunkVoxels(*chunk, gen, cols.data(), SEED);
            ++riverChunks;
            for (i32 x = 0; x < world::CHUNK_SIZE; ++x)
                for (i32 z = 0; z < world::CHUNK_SIZE; ++z) {
                    const usize k = (usize)x * world::CHUNK_SIZE + z;
                    // Верх воды: крона над рекой — не земля и не вода.
                    i32 top = -1;
                    for (i32 y = world::CHUNK_SIZE_Y - 2; y > 0; --y) {
                        const u16 id = chunk->atIndex(world::chunkIndex(x, y, z));
                        if (id == world::AIR || id == world::LEAVES || id == world::WOOD)
                            continue;
                        if (id == world::WATER) top = y;
                        break;
                    }
                    const i32 wx = cx * 32 + x, wz = cz * 32 + z;
                    const auto r = hydro.column(wx, wz, cols[k].surface);
                    // Постройки ставятся после рек и вправе закрыть
                    // воду своим полом — это не расхождение. Расхождение —
                    // пустота или нетронутый грунт там, где запрос
                    // обещал воду, или вода выше обещанного.
                    if (r.waterTop >= 0 && !r.frozen &&
                        cols[k].surface > world::TerrainGenerator::SEA_LEVEL &&
                        cols[k].lavaTop <= 0) {
                        const u16 at = chunk->atIndex(world::chunkIndex(x, r.waterTop, z));
                        const u16 above = chunk->atIndex(world::chunkIndex(x, r.waterTop + 1, z));
                        if (at == world::AIR || at == world::DIRT || at == world::GRASS ||
                            at == world::SAND || above == world::WATER)
                            ++pointMismatch;
                    }
                    if (top < 0 || top <= world::TerrainGenerator::SEA_LEVEL) continue;
                    ++waterTops;
                    if (chunk->waterFlowY[k] == top + 1) {
                        ++baked;
                        if ((chunk->waterFlow[k] >> 3) & 7) ++moving;
                    }
                    // Вода выливается на сушу: рядом на той же высоте
                    // пусто, а под пустотой — твёрдая земля. Лёд — не
                    // суша, а зеркало той же реки, замёрзшее блоком ниже:
                    // уступ воды над ним — тот же порог, что над водой
                    // (прежде заделка берега клала на такой лёд землю —
                    // sealCavesAtWater над землёй не строит, WGEN-004).
                    const i32 dx[4] = { 1, -1, 0, 0 }, dz[4] = { 0, 0, 1, -1 };
                    for (i32 d = 0; d < 4; ++d) {
                        const i32 nx = x + dx[d], nz = z + dz[d];
                        if ((u32)nx >= 32u || (u32)nz >= 32u) continue;
                        if (chunk->atIndex(world::chunkIndex(nx, top, nz)) != world::AIR) continue;
                        const u16 below = chunk->atIndex(world::chunkIndex(nx, top - 1, nz));
                        if (below != world::AIR && below != world::WATER && below != world::ICE) ++leaks;
                    }
                }
        }
    }
    {
        char m[200];
        std::snprintf(m, sizeof(m), "речных чанков %d, водных колонок %d, запечено %d, "
                      "с течением %d, утечек %d", riverChunks, waterTops, baked, moving, leaks);
        check(true, m);
    }
    check(riverChunks > 0 && waterTops > 100, "в речных чанках есть вода");
    check(baked == waterTops, "течение каждой водной колонки запечено генерацией");
    check(moving > waterTops / 2, "речная вода течёт, а не стоит");
    check(leaks == 0, "вода русла нигде не выливается на сушу");
    check(pointMismatch == 0, "точечный запрос гидрологии совпадает с генерацией чанка");
}

// ------------------------------------------------------------
// Слои генерации мира — в игре, а не только на хосте.
//
// Карта по звеньям генератора была одной утилитой tools/worldmap, и
// на устройстве её не было вовсе. Раскраска теперь общая
// (world/gen_layers.h), worldmap зовёт её же, а в игре есть экран.
// ------------------------------------------------------------
void testGenLayers() {
    group("слои генерации: общая раскраска, экран в игре");
    world::blocks();
    char m[200];

    // ---- 1. Имена и словарь ----
    //
    // Перевод сверяется на русском, выставленном здесь же: проверка
    // не должна зависеть от того, какая шла перед ней.
    const config::Language lang = config::L().language();
    config::L().setLanguage(config::Language::Russian);
    u32 badName = 0;
    for (u32 l = 0; l < world::GEN_LAYER_COUNT; ++l) {
        const auto layer = (world::GenLayer)l;
        world::GenLayer back{};
        const char* title = world::genLayerTitle(layer);
        if (!world::genLayerById(world::genLayerId(layer), back) || back != layer ||
            std::strcmp(config::tr(title), title) == 0) ++badName;
    }
    config::L().setLanguage(lang);
    std::snprintf(m, sizeof(m), "у всех %u слоёв имя для командной строки и русское название",
                  world::GEN_LAYER_COUNT);
    check(badName == 0, m);
    world::GenLayer none{};
    check(!world::genLayerById("nonsense", none), "неизвестный слой не находится");

    // ---- 2. Карта: считается, красится, детерминирована ----
    world::TerrainGenerator gen(0x6E1A7E5ull);
    world::GenLayerGrid g;
    const bool built = world::buildGenLayerGrid(gen, 0, 0, 48, 16, g);
    check(built && g.cells.size() == 48u * 48u && g.worldX(24) == 0 && g.worldZ(0) == -384,
          "сетка 48×48 с шагом 16 вокруг центра");
    u32 flat = 0;
    const char* flatName = nullptr;
    for (u32 l = 0; l < world::GEN_LAYER_COUNT; ++l) {
        std::vector<u8> rgb;
        world::renderGenLayer(gen, g, (world::GenLayer)l, rgb);
        std::set<u32> colors;
        for (usize i = 0; i + 2 < rgb.size(); i += 3)
            colors.insert((u32)rgb[i] << 16 | (u32)rgb[i + 1] << 8 | rgb[i + 2]);
        if (rgb.size() != 48u * 48u * 3u || colors.size() < 3) {
            ++flat;
            if (!flatName) flatName = world::genLayerId((world::GenLayer)l);
        }
    }
    std::snprintf(m, sizeof(m), "каждый слой — картинка, а не заливка%s%s",
                  flatName ? ": однотонный " : "", flatName ? flatName : "");
    check(flat == 0, m);
    {
        world::TerrainGenerator gen2(0x6E1A7E5ull);
        world::GenLayerGrid g2;
        world::buildGenLayerGrid(gen2, 0, 0, 48, 16, g2);
        std::vector<u8> a, b;
        world::renderGenLayer(gen, g, world::GenLayer::Basins, a);
        world::renderGenLayer(gen2, g2, world::GenLayer::Basins, b);
        check(a == b, "тот же сид — та же карта (водосборы берутся из гидросети)");
    }
    {
        std::atomic<bool> cancel{ true };
        std::atomic<i32> rows{ 0 };
        world::GenLayerGrid g3;
        check(!world::buildGenLayerGrid(gen, 0, 0, 64, 8, g3, &cancel, &rows) && rows.load() == 0,
              "отменённый расчёт бросается сразу");
    }

    // ---- 3. worldmap зовёт ту же раскраску, своей копии у него нет ----
    {
        const std::string wm = readSource("tools/worldmap/worldmap.cpp");
        check(!wm.empty() && wm.find("renderGenLayer(") != std::string::npos &&
              wm.find("void layerPixel(") == std::string::npos,
              "tools/worldmap рисует слои общей раскраской");
    }

    // ---- 4. Экран: из настроек, слой, масштаб, «вокруг меня» ----
    {
        UiRig rig(2400, 1080, 420);
        rig.sys.enterGame();
        rig.sys.openScreen(ui::Screen::Settings);
        rig.sys.openScreen(ui::Screen::GenLayers);
        rig.frame();
        const auto L = rig.sys.genLayersLayout();
        const ui::Rect area = rig.sys.layout().menuArea();
        auto inside = [&](const ui::Rect& r) {
            return r.w > 0.f && r.h > 0.f && r.x >= area.x - 0.5f && r.y >= area.y - 0.5f &&
                   r.x + r.w <= area.x + area.w + 0.5f && r.y + r.h <= area.y + area.h + 0.5f;
        };
        bool ok = inside(L.map) && std::fabs(L.map.w - L.map.h) < 0.5f && inside(L.prev) &&
                  inside(L.next) && inside(L.around);
        for (const auto& r : L.scales) ok = ok && inside(r) && !rectsOverlap(r, L.map);
        check(ok && !rectsOverlap(L.map, L.prev) && !rectsOverlap(L.map, L.around),
              "карта — квадрат, кнопки рядом с ней и в пределах экрана");
        // Столбец кнопок не шире 400 dp, карта с ним — блоком по
        // середине: «вокруг меня» на 550 dp было полем под два слова.
        const f32 mid = std::fabs(L.panel.x + L.panel.w * 0.5f - (area.x + area.w * 0.5f));
        check(L.around.w <= rig.sys.layout().dp(ui::UiSystem::GEN_CONTROLS_MAX_W_DP) + 0.5f &&
                  mid <= rig.sys.layout().dp(2.f) && inside(L.panel),
              "столбец кнопок не шире 400 dp, блок с картой по середине");

        rig.tap([&] { return rig.sys.genLayersLayout().next; });
        check(rig.sys.genView.layer == 1, "«>» — следующий слой");
        rig.tap([&] { return rig.sys.genLayersLayout().prev; });
        rig.tap([&] { return rig.sys.genLayersLayout().prev; });
        check(rig.sys.genView.layer == world::GEN_LAYER_COUNT - 1,
              "«<» с первого — на последний");
        rig.tap([&] { return rig.sys.genLayersLayout().scales[3]; });
        check(rig.sys.genView.scaleIdx == 3, "масштаб выбирается кнопкой");
        const u32 before = rig.sys.genView.recenter;
        rig.tap([&] { return rig.sys.genLayersLayout().around; });
        check(rig.sys.genView.recenter == before + 1, "«вокруг меня» просит пересчёт");
        rig.sys.onBackPressed();
        check(rig.sys.screen == ui::Screen::Settings, "и экран закрывается в настройки");

        // На бюджетном экране — тоже целиком.
        UiRig small(1280, 720, 320);
        small.sys.enterGame();
        small.sys.openScreen(ui::Screen::Settings);
        small.sys.openScreen(ui::Screen::GenLayers);
        small.frame();
        const auto S = small.sys.genLayersLayout();
        const ui::Rect sa = small.sys.layout().menuArea();
        check(S.around.y + S.around.h <= sa.y + sa.h + 0.5f &&
              S.around.h + 0.5f >= small.sys.layout().dp(ui::theme::TOUCH_MIN_DP),
              "1280x720: все ряды помещаются, кнопки не мельче пальца");
    }

    // ---- 5. Игра считает карту в фоне и кладёт её в гнездо ----
    {
        const std::string mainSrc = readSource("app/src/main/cpp/src/main.cpp");
        const usize t = mainSrc.find("void tickGenLayers()");
        check(t != std::string::npos &&
              mainSrc.find("jobs::gJobs.submit(&runGenLayerJob", t) != std::string::npos &&
              mainSrc.find("setGenLayerImage(genLayerTex.view()", t) != std::string::npos,
              "игра считает карту задачей в фоне и показывает её на экране");
    }
}

// ------------------------------------------------------------
// Вещи интерьеров: каталог и блоки-модели (ROADMAP, «Наполнение
// интерьеров», шаги 1 и 2).
//
// Вещь — блок в сетке мира, невидимый для мешера: рисует её модель
// записью чанка, как станок, без сущности. Каталог (content/props.toml)
// говорит, что вещь такое: мебель или мелочь, где может стоять и о чём
// говорит. Столкновение — у блока: мир один, загружено содержимое или
// нет; каталог с ним сверяется.
// ------------------------------------------------------------
// ------------------------------------------------------------
// Подземелье — раскладкой по зерну (ROADMAP 3.2.10, шаг 3; слово автора
// 15 октября 2026: «не просто нагромождением коробок из камней»).
// Прежде — прямой коридор и одинаковые комнаты 7 × 7 через каждые
// десять шагов с лавой посреди пола.
void testDungeonLayout() {
    group("подземелье: раскладка по зерну — комнаты по назначению, ветви, зал с колоннами");
    using namespace world;
    char m[220];

    auto same = [](const DungeonLayout& a, const DungeonLayout& b) {
        bool ok = a.floorY == b.floorY && a.hall == b.hall && a.entrance == b.entrance &&
                  a.roomCount == b.roomCount && a.pathCount == b.pathCount &&
                  a.trapCount == b.trapCount && a.pillarCount == b.pillarCount &&
                  a.gateAlongX == b.gateAlongX && a.gateSide == b.gateSide;
        for (u32 i = 0; ok && i < a.roomCount; ++i)
            ok = a.rooms[i].c == b.rooms[i].c && a.rooms[i].use == b.rooms[i].use &&
                 a.rooms[i].lava == b.rooms[i].lava;
        for (u32 i = 0; ok && i < a.trapCount; ++i) ok = a.traps[i] == b.traps[i];
        return ok;
    };

    i32 det = 0, entrance = 0, reach = 0, distinct = 0, onFloor = 0, inside = 0, apartOk = 0;
    i32 twoRooms = 0, lava = 0, branches = 0;
    std::set<std::string> sequences;
    constexpr i32 N = 300;
    for (i32 k = 0; k < N; ++k) {
        const u32 seed = (u32)(k + 1) * 2654435761u ^ 0x7E57u;
        const i32 cx = 300 * (k % 17) - 2000, cz = -250 * (k % 13) + 1500;
        const DungeonLayout L = dungeonLayout(cx, cz, seed);
        det += same(L, dungeonLayout(cx, cz, seed));
        entrance += L.entrance == dungeonEntrance({ cx, L.floorY, cz }, seed) &&
                    L.floorY == dungeonFloorY(seed);

        // От колодца до зала — по пустоте раскладки.
        {
            std::set<std::pair<i32, i32>> seen{ { L.entrance.x, L.entrance.y } };
            std::deque<std::pair<i32, i32>> q{ { L.entrance.x, L.entrance.y } };
            bool ok = false;
            while (!q.empty() && !ok) {
                const auto [x, z] = q.front();
                q.pop_front();
                ok = x == L.hall.x && z == L.hall.y;
                static const i32 D4[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
                for (const auto& d : D4) {
                    const i32 nx = x + d[0], nz = z + d[1];
                    if (std::abs(nx - cx) > 80 || std::abs(nz - cz) > 80) continue;
                    if (!dungeonHollow(L, nx, L.floorY, nz)) continue;
                    if (seen.insert({ nx, nz }).second) q.push_back({ nx, nz });
                }
            }
            reach += ok;
        }

        // Назначения на ходу — разные; последовательности по мирам — разные.
        std::string seq;
        bool uniq = true;
        u32 mainRooms = 0;
        bool hasLava = false;
        for (u32 i = 0; i < L.roomCount; ++i) {
            if (L.rooms[i].use == DungeonRoomUse::Cache) continue;
            ++mainRooms;
            hasLava |= L.rooms[i].lava;
            for (u32 j = 0; j < i; ++j) uniq &= L.rooms[j].use != L.rooms[i].use;
            seq += (char)('a' + (int)L.rooms[i].use);
        }
        distinct += uniq;
        sequences.insert(seq);
        twoRooms += mainRooms >= 2;
        lava += hasLava;
        branches += L.cacheCount > 0;

        // Ловушки и тайники — на полу хода.
        bool floor = true;
        for (u32 i = 0; i < L.trapCount; ++i)
            floor &= L.traps[i].y == L.floorY && dungeonHollow(L, L.traps[i].x, L.floorY, L.traps[i].z);
        for (u32 i = 0; i < L.cacheCount; ++i)
            floor &= dungeonHollow(L, L.caches[i].x, L.floorY, L.caches[i].z);
        onFloor += floor;

        // Всё — в следе подземелья (±72 от зала: structs::halfOf), и
        // комнаты не налезают ни на зал, ни друг на друга.
        bool in = true, ap = true;
        for (u32 i = 0; i < L.roomCount; ++i) {
            const DungeonRoom& r = L.rooms[i];
            in &= std::abs(r.c.x - cx) + r.hx + 1 <= 72 && std::abs(r.c.y - cz) + r.hz + 1 <= 72;
            const i32 hw = DUNGEON_HALL_HALF + 1;
            ap &= std::abs(r.c.x - cx) > hw + r.hx + 1 || std::abs(r.c.y - cz) > hw + r.hz + 1;
            for (u32 j = 0; j < i; ++j) {
                const DungeonRoom& o = L.rooms[j];
                ap &= std::abs(r.c.x - o.c.x) > r.hx + o.hx + 2 ||
                      std::abs(r.c.y - o.c.y) > r.hz + o.hz + 2;
            }
        }
        inside += in;
        apartOk += ap;
    }
    std::snprintf(m, sizeof(m), "%d миров: тот же — то же %d, вход прежний %d, от колодца до зала %d",
                  N, det, entrance, reach);
    check(det == N && entrance == N && reach == N, m);
    std::snprintf(m, sizeof(m), "назначения разные %d из %d, последовательностей %zu; "
                  "две комнаты и больше %d, лава %d, ветвь %d",
                  distinct, N, sequences.size(), twoRooms, lava, branches);
    check(distinct == N && sequences.size() >= 60, m);
    check(twoRooms * 100 >= N * 90, "на ходу — не меньше двух комнат почти всегда");
    check(lava * 100 >= N * 55 && lava * 100 <= N * 90, "лава поперёк хода — не в каждом подземелье");
    check(branches * 100 >= N * 95, "ветвь с тайником — почти в каждом");
    std::snprintf(m, sizeof(m), "ловушки и тайники на полу хода %d, в следе ±72 %d, комнаты врозь %d",
                  onFloor, inside, apartOk);
    check(onFloor == N && inside == N && apartOk == N, m);

    // ---- По вокселям плана: колонны, лава зала, мост, ворота ----
    {
        // План без рельефа: Fill и Masonry, ровно как stampPlan.
        i32 ok = 0, bridged = 0, lavaRooms = 0;
        for (i32 k = 0; k < 40; ++k) {
            const u32 seed = (u32)(k + 7) * 0x9E3779B1u;
            const DungeonLayout L = dungeonLayout(0, 0, seed);
            BuildingPlan p;
            dungeonBlocks(p, L, seed);
            std::map<std::tuple<i32, i32, i32>, u16> vox;
            for (const PlanOp& op : p.ops)
                for (i32 y = op.lo.y; y <= op.hi.y; ++y)
                    for (i32 z = op.lo.z; z <= op.hi.z; ++z)
                        for (i32 x = op.lo.x; x <= op.hi.x; ++x) {
                            u16 b = op.block;
                            if (op.kind == PlanOp::Kind::Masonry &&
                                feat_util::hashXYZ(x, y, z, op.salt) % 100u < op.altPct)
                                b = op.alt;
                            if (op.kind == PlanOp::Kind::FillAir && vox.count({ x, y, z })) continue;
                            vox[{ x, y, z }] = b;
                        }
            auto at = [&](i32 x, i32 y, i32 z) {
                const auto it = vox.find({ x, y, z });
                return it == vox.end() ? (u16)UNKNOWN : it->second;
            };
            const i32 y0 = L.floorY;
            bool good = blocks().get(at(0, y0 - 1, 0)).isSolid && at(0, y0, 0) == AIR &&
                        at(0, y0 + DUNGEON_HALL_HEIGHT - 1, 0) == AIR;
            for (u32 i = 0; i < L.pillarCount; ++i)
                good &= blocks().get(at(L.pillars[i].x, y0 + 4, L.pillars[i].y)).isSolid;
            // Канавы лавы — у двух стен, параллельных входу.
            const i32 lx = L.gateAlongX ? 0 : DUNGEON_HALL_HALF, lz = L.gateAlongX ? DUNGEON_HALL_HALF : 0;
            good &= at(lx, y0 - 1, lz) == LAVA && at(-lx, y0 - 1, -lz) == LAVA;
            // Решётка — в верхнем ряду ворот, под ней — проход.
            const i32 gx = L.gateAlongX ? L.gateSide * (DUNGEON_HALL_HALF + 1) : 0;
            const i32 gz = L.gateAlongX ? 0 : L.gateSide * (DUNGEON_HALL_HALF + 1);
            good &= at(gx, y0 + DUNGEON_PATH_HEIGHT - 1, gz) == PROP_GRATE &&
                    at(gx, y0, gz) == AIR && at(gx, y0 + 2, gz) == AIR;
            ok += good;
            for (u32 i = 0; i < L.roomCount; ++i) {
                const DungeonRoom& r = L.rooms[i];
                if (!r.lava) continue;
                ++lavaRooms;
                const glm::ivec2 across{ r.in.y != 0 ? 1 : 0, r.in.x != 0 ? 1 : 0 };
                const glm::ivec2 bridge = r.c + r.in * 2, side = bridge + across;
                bridged += blocks().get(at(bridge.x, y0 - 1, bridge.y)).isSolid &&
                           at(side.x, y0 - 1, side.y) == LAVA;
            }
        }
        std::snprintf(m, sizeof(m), "по вокселям: зал с колоннами, лавой и воротами %d из 40; "
                      "мост через лаву %d из %d", ok, bridged, lavaRooms);
        check(ok == 40 && bridged == lavaRooms && lavaRooms > 0, m);
    }

    // ---- Обстановка: у каждого назначения — свои вещи, ход свободен ----
    {
        // Знак назначения: без него комната — та же коробка.
        auto signOf = [](DungeonRoomUse u) -> u16 {
            switch (u) {
                case DungeonRoomUse::Crypt:   return PROP_COFFIN;
                case DungeonRoomUse::Guard:   return PROP_TOOL_RACK;
                case DungeonRoomUse::Prison:  return PROP_GRATE;
                case DungeonRoomUse::Storage: return PROP_CRATE;
                case DungeonRoomUse::Shrine:  return PROP_CANDLE;
                case DungeonRoomUse::Collapsed: return GRAVEL;
                case DungeonRoomUse::Cache:   return PROP_CHEST;
                default: return AIR;
            }
        };
        i32 rooms = 0, signed_ = 0, blocked = 0;
        for (i32 k = 0; k < 60; ++k) {
            const u32 seed = (u32)(k + 3) * 0x85EBCA6Bu;
            const DungeonLayout L = dungeonLayout(0, 0, seed);
            BuildingPlan p;
            dungeonBlocks(p, L, seed);
            std::map<std::tuple<i32, i32, i32>, u16> vox;
            for (const PlanOp& op : p.ops)
                for (i32 y = op.lo.y; y <= op.hi.y; ++y)
                    for (i32 z = op.lo.z; z <= op.hi.z; ++z)
                        for (i32 x = op.lo.x; x <= op.hi.x; ++x) vox[{ x, y, z }] = op.block;
            for (u32 i = 0; i < L.roomCount; ++i) {
                const DungeonRoom& r = L.rooms[i];
                ++rooms;
                bool has = false;
                for (i32 z = r.c.y - r.hz; z <= r.c.y + r.hz && !has; ++z)
                    for (i32 x = r.c.x - r.hx; x <= r.c.x + r.hx && !has; ++x) {
                        const auto it = vox.find({ x, L.floorY, z });
                        has = it != vox.end() && it->second == signOf(r.use);
                    }
                signed_ += has;
            }
            // Ось каждого отрезка хода на полу — без мебели и без лавы.
            for (u32 i = 0; i < L.pathCount; ++i) {
                const DungeonPath& q = L.paths[i];
                const glm::ivec2 step{ (q.b.x > q.a.x) - (q.b.x < q.a.x), (q.b.y > q.a.y) - (q.b.y < q.a.y) };
                for (glm::ivec2 c = q.a;; c += step) {
                    const auto it = vox.find({ c.x, L.floorY, c.y });
                    const auto fl = vox.find({ c.x, L.floorY - 1, c.y });
                    const bool wall = it != vox.end() && it->second != AIR &&
                                      blocks().get(it->second).isSolid;
                    const bool hot = fl != vox.end() && fl->second == LAVA;
                    blocked += wall || hot;
                    if (c == q.b) break;
                }
            }
        }
        std::snprintf(m, sizeof(m), "комнат со своим знаком %d из %d; клеток оси хода под мебелью или "
                      "над лавой %d", signed_, rooms, blocked);
        check(signed_ * 100 >= rooms * 95 && blocked == 0, m);
    }

    // ---- Тайник ветви высыпается один раз ----
    {
        constexpr u64 SEED = 0xD0C5ull;
        world::ChunkManager mgr(SEED, 1);
        world::DungeonSite d;
        DungeonLayout L;
        for (i32 sz = -8; sz <= 8 && !L.cacheCount; ++sz)
            for (i32 sx = -8; sx <= 8 && !L.cacheCount; ++sx) {
                d = world::dungeonAt(sx, sz, SEED, mgr.generator());
                if (d.exists) L = dungeonLayout(d.center.x, d.center.z, d.seed);
            }
        check(L.cacheCount > 0, "подземелье с тайником найдено");
        if (L.cacheCount > 0) {
            ecs::Registry reg;
            hazards::TreasureKeeper keeper;
            const glm::vec3 at{ (f32)L.caches[0].x + 0.5f, (f32)L.caches[0].y, (f32)L.caches[0].z + 0.5f };
            const u32 far = keeper.update(mgr, reg, sim::one({ ecs::Entity{}, at + glm::vec3(6.f, 0.f, 0.f) }), SEED);
            const u32 first = keeper.update(mgr, reg, sim::one({ ecs::Entity{}, at }), SEED);
            const u32 again = keeper.update(mgr, reg, sim::one({ ecs::Entity{}, at }), SEED);
            std::snprintf(m, sizeof(m), "в шести шагах — %u, у тайника — %u предметов, второй раз — %u",
                          far, first, again);
            check(far == 0 && first >= 2 && again == 0 && keeper.openedCount() == 1, m);

            // Участников двое (Р3): открывает дошедший, весть — ему; то же
            // место — то же содержимое (content/treasures.toml, бросок по
            // ключу места).
            ecs::Registry reg2;
            const ecs::Entity near = reg2.create(), away = reg2.create();
            const sim::ParticipantView two[] = { { away, at + glm::vec3(6.f, 0.f, 0.f) }, { near, at } };
            hazards::TreasureKeeper k2;
            std::vector<hazards::TreasureFind> found;
            const u32 again2 = k2.update(mgr, reg2, sim::Participants(two), SEED, &found);
            check(again2 == first && found.size() == 1 && found[0].by == near && found[0].items == first,
                  "из двоих открывает дошедший, весть — ему, содержимое то же");
        }
    }
}

// ------------------------------------------------------------
// Где лежат предметы с историей среза (ROADMAP 3.2.11): фонарь
// смотрителя — в кладе под руиной среза, и только там; нож пропавшего
// охотника — на его костях посреди логова среза, один раз на мир.
void testStoryItemPlaces() {
    group("предметы с историей: фонарь в кладе руины среза, нож на костях у логова");
    char m[200];
    world::blocks();
    items::items();

    auto countOf = [](ecs::Registry& reg, u16 id, bool* waits = nullptr) {
        u32 n = 0;
        auto& pool = reg.pool<items::ItemPickup>();
        for (usize i = 0; i < pool.size(); ++i)
            if (const auto* p = pool.get(pool.entityAt((u32)i)); p && p->stack.itemId == id) {
                ++n;
                if (waits) *waits = p->waits;
            }
        return n;
    };

    u64 seed = 0;
    for (i32 k = 0; k < 16 && !seed; ++k) {
        const u64 s = (u64)(k + 3) * 0xD1342543DE82EF95ull + 0x2545F4914F6CDD1Dull;
        const world::SlicePlan& p = world::slicePlan(s);
        if (p.at(world::SliceRole::Ruin).exists && p.at(world::SliceRole::Lair).exists) seed = s;
    }
    check(seed != 0, "мир с руиной и логовом среза нашёлся");
    if (!seed) return;
    const world::SlicePlan& plan = world::slicePlan(seed);
    world::ChunkManager mgr(seed, 2);
    const auto& gen = mgr.generator();

    // ---- Фонарь — в кладе руины среза ----
    {
        const glm::ivec2 c = plan.at(world::SliceRole::Ruin).cell;
        const world::TreasureSite t = world::treasureAt(c.x, c.y, seed, &gen);
        check(t.exists, "под руиной среза есть клад");
        if (t.exists) {
            ecs::Registry reg;
            hazards::TreasureKeeper keeper;
            const glm::vec3 inside{ (f32)t.center.x + 0.5f, (f32)t.center.y, (f32)t.center.z + 0.5f };
            const u32 spilled = keeper.update(mgr, reg, sim::one({ ecs::Entity{}, inside }), seed);
            bool lanternWaits = false;
            std::snprintf(m, sizeof(m), "в кладе руины среза стопок %u, фонарей %u",
                          spilled, countOf(reg, items::ITEM_KEEPER_LANTERN, &lanternWaits));
            check(spilled >= 4 && countOf(reg, items::ITEM_KEEPER_LANTERN) == 1, m);
            check(lanternWaits, "фонарь ждёт, пока его подберут: второго в мире нет");
        }
    }
    {
        world::TreasureSite other;
        for (i32 sx = 3; sx < 40 && !other.exists; ++sx)
            other = world::treasureAt(sx, 5, seed, &gen);
        check(other.exists, "клад вне среза нашёлся");
        if (other.exists) {
            ecs::Registry reg;
            hazards::TreasureKeeper keeper;
            const glm::vec3 inside{ (f32)other.center.x + 0.5f, (f32)other.center.y,
                                    (f32)other.center.z + 0.5f };
            const u32 spilled = keeper.update(mgr, reg, sim::one({ ecs::Entity{}, inside }), seed);
            check(spilled >= 3 && countOf(reg, items::ITEM_KEEPER_LANTERN) == 0,
                  "в прочих кладах фонаря нет: он один на мир");
        }
    }

    // ---- Нож — на костях охотника посреди логова среза ----
    const glm::ivec2 lc = plan.at(world::SliceRole::Lair).cell;
    const world::LairSite lair = world::lairAt(lc.x, lc.y, seed, &gen);
    check(lair.exists, "логово среза стоит");
    if (!lair.exists) return;
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    const glm::vec3 mid{ (f32)lair.center.x + 0.5f, (f32)gen.reliefHeight(lair.center.x, lair.center.z),
                         (f32)lair.center.z + 0.5f };
    bool ready = loadUntilReady(mgr, mid, lair.center.x, lair.center.z);
    check(ready, "логово построено");
    if (!ready) { jobs::gJobs.stop(); return; }

    ecs::Registry reg;
    hazards::TreasureKeeper keeper;
    const glm::ivec3 spot = hazards::TreasureKeeper::remainsSpot(mgr, lair.center.x, lair.center.z);
    check(spot.y > 0, "кости есть куда положить");
    const glm::vec3 far  = mid + glm::vec3(40.f, 0.f, 0.f);
    const glm::vec3 near = mid + glm::vec3(12.f, 0.f, 0.f);
    keeper.update(mgr, reg, sim::one({ ecs::Entity{}, far }), seed);
    const u32 knivesFar = countOf(reg, items::ITEM_HUNTER_KNIFE);
    keeper.update(mgr, reg, sim::one({ ecs::Entity{}, near }), seed);
    bool waits = false;
    const u32 knivesNear = countOf(reg, items::ITEM_HUNTER_KNIFE, &waits);
    const u16 bones = mgr.getVoxel(spot.x, spot.y, spot.z);
    keeper.update(mgr, reg, sim::one({ ecs::Entity{}, near }), seed);
    const u32 knivesAgain = countOf(reg, items::ITEM_HUNTER_KNIFE);
    std::snprintf(m, sizeof(m), "ножей: в 40 блоках — %u, в 12 — %u, второй раз — %u; на месте — «%s»",
                  knivesFar, knivesNear, knivesAgain, world::blockKey(bones));
    check(knivesFar == 0 && knivesNear == 1 && knivesAgain == 1 && waits && bones == world::PROP_BONES, m);

    // После загрузки останки не появляются снова.
    hazards::TreasureKeeper k2;
    k2.setOpenedKeys(keeper.openedKeys());
    ecs::Registry reg2;
    k2.update(mgr, reg2, sim::one({ ecs::Entity{}, near }), seed);
    check(countOf(reg2, items::ITEM_HUNTER_KNIFE) == 0, "вскрытые останки после загрузки пусты");
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Блоки подземелья (ROADMAP 3.2.10, шаг 2): своя кладка, решётка,
// цепи, паутина, кости, гроб и застывшая лава — каждый с именем,
// цветом по правилу светлоты, добычей и моделью.
void testDungeonBlocks() {
    group("блоки подземелья: кладка, решётка, паутина, кости, гроб, застывшая лава");
    using namespace world;
    char m[200];
    blocks();
    items::items();

    auto lum = [](BlockColor c) {
        const u32 r = (c >> 24) & 255u, g = (c >> 16) & 255u, b = (c >> 8) & 255u;
        return (r * 3u + g * 6u + b) / 10u;
    };

    // ---- Ключи и реестр ----
    const u16 all[] = { DUNGEON_BRICK, MOSSY_BRICK, BASALT, PROP_GRATE, PROP_CHAIN,
                        PROP_COBWEB, PROP_BONES, PROP_COFFIN };
    for (u16 b : all) {
        std::snprintf(m, sizeof(m), "«%s» — ключ туда и обратно, имя есть", blockKey(b));
        check(blockByKey(blockKey(b)) == b && blocks().get(b).name && blocks().get(b).name[0], m);
    }
    check(isPropBlock(PROP_GRATE) && isPropBlock(PROP_COFFIN) && !isPropBlock(DUNGEON_BRICK),
          "решётка, цепи, паутина, кости и гроб — вещи; кладка — блок");
    check(blocks().get(PROP_GRATE).isSolid && blocks().get(PROP_COFFIN).isSolid,
          "решётка и гроб твёрдые: сквозь решётку не пройти");
    check(!blocks().get(PROP_CHAIN).isSolid && !blocks().get(PROP_COBWEB).isSolid &&
          !blocks().get(PROP_BONES).isSolid, "цепи, паутина и кости — сквозные");

    // ---- Светлота: кладка подземелья — не скала и не деревенский кирпич ----
    {
        const u32 dark = lum(blocks().get(DUNGEON_BRICK).color);
        std::snprintf(m, sizeof(m), "тёмная кладка %u: темнее камня %u и кирпича %u, светлее коренной %u",
                      dark, lum(blocks().get(STONE).color), lum(blocks().get(BRICK).color),
                      lum(blocks().get(BEDROCK).color));
        check(dark + 20 < lum(blocks().get(STONE).color) &&
              dark + 20 < lum(blocks().get(BRICK).color) &&
              dark > lum(blocks().get(BEDROCK).color) + 10, m);
        check(lum(blocks().get(BASALT).color) < dark,
              "застывшая лава темнее кладки — видно, что это не стена");
    }

    // ---- На чём рождаются ----
    check(blocks().get(DUNGEON_BRICK).footing == Footing::Built &&
          blocks().get(MOSSY_BRICK).footing == Footing::Built,
          "на кладке подземелья рождаются только под сводом");
    check(blocks().get(BASALT).footing == Footing::Ground, "застывшая лава — земля");

    // ---- Добыча: не из воздуха и не в воздух ----
    {
        const items::ItemRegistry& ir = items::items();
        check(ir.blockToItem(DUNGEON_BRICK) == items::ITEM_DUNGEON_BRICK &&
              ir.blockToItem(MOSSY_BRICK) == items::ITEM_MOSSY_BRICK,
              "кладка разбирается своей кладкой — что добыл, то и поставишь");
        check(ir.blockToItem(BASALT) == items::ITEM_BASALT, "застывшая лава колется ею же");
        check(ir.blockToItem(PROP_GRATE) == items::ITEM_IRON_INGOT, "решётка — железным слитком");
        check(ir.blockToItem(PROP_BONES) == items::ITEM_BONE, "кости — костью");
        check(ir.blockToItem(PROP_COFFIN) == items::ITEM_WOOD, "гроб — деревом");
        check(ir.blockToItem(PROP_COBWEB) == items::ITEM_NONE,
              "паутина рвётся без добычи — своя нить, а не нить соседних игр");
        check(items::harvestSeconds(PROP_GRATE, items::ITEM_NONE) < 0.f &&
              items::harvestSeconds(PROP_GRATE, items::ITEM_FLINT_PICKAXE) < 0.f &&
              items::harvestSeconds(PROP_GRATE, items::ITEM_STONE_PICKAXE) > 0.f,
              "решётку не взять рукой и кремнём, каменной киркой — можно");
        check(items::harvestSeconds(PROP_COBWEB, items::ITEM_NONE) >= 0.f, "паутину рвут рукой");
    }

    // ---- Модели ----
    for (u16 b = PROP_GRATE; b <= PROP_COFFIN; ++b) {
        std::snprintf(m, sizeof(m), "у «%s» есть модель", blockKey(b));
        const auto& cells = items::propModel(b).cells;
        check(std::any_of(cells.begin(), cells.end(), [](u32 c) { return c != 0u; }), m);
    }

    // ---- Решётка — плоскостью вдоль ряда ----
    {
        // Ряд вдоль X между стенами, ряд вдоль Z и одиночная.
        auto alongX = [](i32 x, i32, i32 z) -> u16 {
            if (z != 0) return AIR;
            return x == -1 || x == 3 ? STONE : (x >= 0 && x <= 2 ? PROP_GRATE : AIR);
        };
        auto alongZ = [](i32 x, i32, i32 z) -> u16 {
            if (x != 0) return AIR;
            return z == -1 || z == 3 ? STONE : (z >= 0 && z <= 2 ? PROP_GRATE : AIR);
        };
        check(propQuarter(alongX, PROP_GRATE, 1, 0, 0) == 0 &&
              propQuarter(alongX, PROP_GRATE, 0, 0, 0) == 0, "ряд вдоль X — решётка вдоль X");
        check(propQuarter(alongZ, PROP_GRATE, 0, 0, 1) == 1 &&
              propQuarter(alongZ, PROP_GRATE, 0, 0, 2) == 1, "ряд вдоль Z — решётка вдоль Z");
    }
}

void testPropCatalog() {
    group("вещи интерьеров: каталог props.toml, модель, поворот, добыча");
    using namespace world;
    char m[192];

    // ---- Каталог прочитан: каждая вещь, и всё у неё есть ----
    {
        int bad = 0;
        for (u16 b = PROP_TABLE; b <= PROP_LAST; ++b) {
            const PropDef& d = props().get(b);
            const bool furniture = d.category == PropCategory::Furniture;
            const bool ok = d.name[0] && d.places && d.meanings &&
                            furniture == (blocks().get(b).isSolid != 0) &&
                            d.solid == furniture &&
                            propByKey(propKey(b)) == b && blockByKey(blockKey(b)) == b;
            if (!ok) {
                ++bad;
                std::snprintf(m, sizeof(m), "вещь «%s» (%u) описана не целиком", propKey(b), (unsigned)b);
                check(false, m);
            }
        }
        std::snprintf(m, sizeof(m), "описана каждая из %u вещей: имя, место, смысл, мебель твёрдая",
                      (unsigned)PROP_COUNT);
        check(bad == 0, m);
        check(!props().get(STONE).name[0] && propByKey("stone") == AIR && !propKey(STONE)[0],
              "не вещь — пустая запись");
        check(props().get(PROP_BOOKS).places == PLACE_TABLE &&
              props().get(PROP_SHELF).places == PLACE_WALL &&
              (props().get(PROP_HEARTH).meanings & MEAN_KITCHEN) &&
              (props().get(PROP_TOOL_RACK).meanings & MEAN_FORGE),
              "книги — на столе, полка — у стены, очаг — кухня, стойка — кузня");
    }

    // ---- Ошибки файла: чужая вещь, забытая, неверное место, мебель-мелочь ----
    {
        struct Mem : platform::Assets {
            std::string text;
            bool read(const char*, std::vector<u8>& out) const override {
                out.assign(text.begin(), text.end());
                return true;
            }
        } mem;
        mem.text = "[throne]\nname = \"Throne\"\n"
                   "[table]\nname = \"Table\"\ncategory = \"furniture\"\nplace = [\"ceiling\"]\n"
                   "meaning = [\"home\"]\n"
                   "[sack]\nname = \"Sack\"\ncategory = \"furniture\"\nplace = [\"floor\"]\n"
                   "meaning = [\"store\"]\nweight = 3\n";
        data::Errors err;
        check(!PropRegistry::load(mem, err), "файл с ошибками не проходит");
        bool foreign = false, forgotten = false, place = false, kind = false, field = false;
        for (const std::string& e : err.list()) {
            foreign   |= e.find("throne") != std::string::npos;
            forgotten |= e.find("[chair] не описана") != std::string::npos;
            place     |= e.find("ceiling") != std::string::npos;
            kind      |= e.find("сквозной") != std::string::npos;
            field     |= e.find("weight") != std::string::npos;
        }
        check(foreign && forgotten, "названы и чужая вещь, и забытая");
        check(place, "место не из перечня — ошибка с его именем");
        check(kind, "сквозную вещь мебелью не назвать: столкновение решает блок");
        check(field, "незнакомое поле — ошибка");
        check(blocks().get(PROP_SACK).isSolid == 0, "и файл блок не переделал");

        // Вернуть настоящий каталог: реестр общий для всех проверок.
        const platform::DirAssets gameData({ "app/src/main/data" });
        data::Errors again;
        check(PropRegistry::load(gameData, again), "настоящий файл читается снова");
    }

    // ---- Модель: у каждой вещи — своя, в пределах блока ----
    {
        const i32 full = (i32)std::lround(1.f / render::MODEL_VOXEL);
        int empty = 0, tooBig = 0;
        for (u16 b = PROP_TABLE; b <= PROP_LAST; ++b) {
            const render::VoxelModel& md = items::propModel(b);
            u32 n = 0;
            for (i32 y = 0; y < md.sy; ++y)
                for (i32 z = 0; z < md.sz; ++z)
                    for (i32 x = 0; x < md.sx; ++x) n += md.solid(x, y, z) ? 1u : 0u;
            if (n == 0) ++empty;
            if (md.sx > full || md.sy > full || md.sz > full) ++tooBig;
            if (&items::placedBlockModel(b, -1) != &md) ++empty;
        }
        check(empty == 0, "у каждой вещи — непустая модель, и рисуется именно она");
        check(tooBig == 0, "модель вещи — в пределах своего блока");
        check(items::propModel(PROP_TABLE).sy == full,
              "стол — во всю высоту блока: мелочь в блоке над ним стоит на столешнице");
        const render::VoxelModel& shelf = items::propModel(PROP_SHELF);
        bool backAtWall = false, frontEmpty = true;
        for (i32 y = 0; y < shelf.sy; ++y)
            for (i32 x = 0; x < shelf.sx; ++x) {
                backAtWall |= shelf.solid(x, y, 0);
                frontEmpty &= !shelf.solid(x, y, shelf.sz - 1);
            }
        check(shelf.sz == full && backAtWall && frontEmpty,
              "полка — спиной у края −Z сетки во всю глубину блока: стоит у стены, а не посреди");
        check(items::propModel(STONE).sx == 0, "не вещь — пустая модель");

        glm::vec3 lo, hi;
        check(items::placedModelBox(PROP_CHEST, -1, lo, hi) && hi.y > 0.f && hi.y <= 1.f,
              "рамка цели вещи — по её модели, в пределах блока");
    }

    // ---- Запись чанка: вещь — модель со своим вариантом и поворотом ----
    {
        int bad = 0;
        for (u16 b = PROP_TABLE; b <= PROP_LAST; ++b) {
            const u8 v = stationVariantOf(b);
            if (stationBlockOf(v) != b || v >= FLORA_VARIANTS[(u32)FloraKind::Station]) ++bad;
        }
        for (u8 v = 0; v < 4; ++v)
            if (stationVariantOf(stationBlockOf(v)) != v) ++bad;
        check(bad == 0, "вариант записи ↔ блок: станки, алтарь и каждая вещь — туда и обратно");

        // Комната 8×8 в чанке: стены по краю, стол посередине, стул к
        // нему с +X, полка у стены −Z, сундук у стены +X.
        static u16 grid[CHUNK_SIZE][CHUNK_SIZE_Y][CHUNK_SIZE];
        std::memset(grid, 0, sizeof(grid));
        for (i32 z = 0; z < 8; ++z)
            for (i32 x = 0; x < 8; ++x)
                for (i32 y = 1; y <= 4; ++y)
                    if (x == 0 || z == 0 || x == 7 || z == 7) grid[x][y][z] = STONE;
        for (i32 z = 0; z < 8; ++z)
            for (i32 x = 0; x < 8; ++x) grid[x][0][z] = STONE;
        grid[3][1][3] = PROP_TABLE;
        grid[4][1][3] = PROP_CHAIR;
        grid[3][2][3] = PROP_BOOKS;
        grid[3][1][1] = PROP_SHELF;
        grid[6][1][5] = PROP_CHEST;
        auto voxel = [&](i32 x, i32 y, i32 z) -> u16 {
            if (x < 0 || z < 0 || x >= CHUNK_SIZE || z >= CHUNK_SIZE) return UNKNOWN;
            if (y < 0 || y >= CHUNK_SIZE_Y) return AIR;
            return grid[x][y][z];
        };
        std::vector<FloraInstance> out;
        collectBlockModels(voxel, out);
        auto find = [&](u16 b) -> const FloraInstance* {
            for (const FloraInstance& f : out)
                if (f.kind == FloraKind::Station && stationBlockOf(f.variant) == b) return &f;
            return nullptr;
        };
        const FloraInstance* chair = find(PROP_CHAIR);
        const FloraInstance* shelf = find(PROP_SHELF);
        const FloraInstance* chest = find(PROP_CHEST);
        const FloraInstance* books = find(PROP_BOOKS);
        check(out.size() == 5 && chair && shelf && chest && books && find(PROP_TABLE),
              "каждая вещь — одна запись модели в чанке, без сущности");
        // Четверть: 0 — спиной в −Z, 1 — в −X, 2 — в +Z, 3 — в +X.
        // Стол у стула с −X: спинка — в +X (четверть 3), лицом к столу.
        check(chair && chair->yaw == (3u << 6), "стул — лицом к соседнему столу");
        check(shelf && shelf->yaw == 0, "полка — спиной к стене −Z");
        check(chest && chest->yaw == (3u << 6), "сундук — спиной к стене +X");
        check(books && books->y == 2, "книги — в блоке над столом");

        // Стол убран — запись стула пересобирается и смотрит на стену.
        grid[3][1][3] = AIR;
        out.clear();
        collectBlockModels(voxel, out);
        chair = find(PROP_CHAIR);
        check(chair && chair->yaw != (3u << 6), "без стола стул поворачивается по стенам");
        grid[3][1][3] = PROP_TABLE;
    }

    // ---- Добыча: мебель разбирается материалом, мелочь — ничем ----
    {
        std::vector<items::ItemStack> drop;
        items::harvestDrops(PROP_TABLE, 1, drop, 1);
        const bool wood = drop.size() == 1 && drop[0].itemId == items::ITEM_WOOD;
        drop.clear();
        items::harvestDrops(PROP_HEARTH, 1, drop, 1);
        const bool stone = drop.size() == 1 && drop[0].itemId == items::ITEM_STONE;
        drop.clear();
        items::harvestDrops(PROP_CANDLE, 1, drop, 1);
        // Мелкая вещь — своим предметом (решение автора 22 октября 2026).
        check(wood && stone && drop.size() == 1 && drop[0].itemId == items::ITEM_PROP_CANDLE,
              "стол разбирается деревом, очаг — камнем, свеча — свечой");
        check(harvestOf(PROP_TABLE).tool == Tool::Axe && harvestOf(PROP_HEARTH).tool == Tool::Pickaxe &&
              harvestOf(PROP_BOOKS).tool == Tool::None,
              "мебель — топором, очаг — киркой, мелочь — рукой");
        check(blocks().get(PROP_CANDLE).lightLevel > 0 && blocks().get(PROP_CANDLE).isSolid == 0,
              "свеча светит и сквозная");
    }
}

// ------------------------------------------------------------
// Обстановка домов деревни и хозяин дома (ROADMAP, «Наполнение
// интерьеров», шаги 3 и 4).
//
// Дом обставляется группами вещей по хозяину: у кузнеца — инструмент,
// у старосты — книги, у торговца — товар, лишний дом — амбар. Хозяина
// дома знают по одному правилу и генератор, и поселение. Проверяется:
// тот же мир — та же обстановка; вещи не пересекаются, не закрывают
// дверь, к каждой мебели есть проход; место вещи — по каталогу;
// число вещей ограничено; дома одного хозяина различаются составом.
// ------------------------------------------------------------

/// Комната во весь участок дома деревни — для проверок обстановки одной
/// комнатой: пол внутри стен, клетка за дверью. У генератора комнаты —
/// из плана дома (world::villageHouse); прежде это была world::roomOf,
/// которую звали только проверки (проверяющий шага 5).
static world::Room roomOfPlot(const world::VillagePlot& p, i32 floorY) {
    world::Room r;
    r.x = p.x + 1;
    r.z = p.z + 1;
    r.w = p.w - 2;
    r.d = p.d - 2;
    r.floorY = floorY;
    switch (p.face) {
        case world::Facing::NegZ: r.doorX = p.doorX;       r.doorZ = r.z;           break;
        case world::Facing::PosZ: r.doorX = p.doorX;       r.doorZ = r.z + r.d - 1; break;
        case world::Facing::NegX: r.doorX = r.x;           r.doorZ = p.doorZ;       break;
        default:                  r.doorX = r.x + r.w - 1; r.doorZ = p.doorZ;       break;
    }
    return r;
}
void testHouseInteriors() {
    group("интерьеры: обстановка по хозяину, проход, места по каталогу, хозяин дома");
    using namespace world;
    world::blocks();
    items::items();
    npc::npcRegistry();
    char m[256];

    constexpr u64 SEED = 0x71A6E;
    TerrainGenerator gen(SEED);
    struct Cell { i32 sx, sz; VillageSite v; };
    std::vector<Cell> cells;
    for (i32 sz = -14; sz <= 14; ++sz)
        for (i32 sx = -14; sx <= 14; ++sx) {
            const VillageSite v = villageAt(sx, sz, SEED, &gen);
            if (v.exists) cells.push_back({ sx, sz, v });
        }
    check(cells.size() > 20, "деревень в округе хватает");

    int houses = 0, foreignSign = 0, overlap = 0, doorBlocked = 0, unreachable = 0, badPlace = 0;
    int tooMany = 0, noBed = 0, noSign = 0, storeBed = 0, outside = 0, floating = 0;
    u32 maxProps = 0, totalProps = 0;
    u32 perRole[(u32)Household::Count] = {};
    // Состав дома — множество вещей; разных составов у хозяина.
    std::vector<std::vector<u32>> mixes((u32)Household::Count);
    std::string firstBad;

    // Знак хозяина: вещь, по которой видно, чей дом. У каждого — свой.
    auto signOf = [](Household h) -> u16 {
        switch (h) {
            case Household::Elder:      return PROP_BOOKS;
            case Household::Trader:     return PROP_CRATE;
            case Household::Smith:      return PROP_TOOL_RACK;
            case Household::Healer:     return PROP_HERBS;
            case Household::Guard:      return PROP_BENCH;
            case Household::Tavern:     return PROP_BENCH;      // скамьи застолья
            case Household::Workshop:   return PROP_TOOL_RACK;  // верстак
            case Household::Warehouse:  return PROP_CRATE;
            case Household::Farmer:     return PROP_SHEAF;
            case Household::Woodcutter: return PROP_LOG_STACK;
            case Household::Miner:      return PROP_ORE_BASKET;
            case Household::Hunter:     return PROP_PELTS;
            default:                    return PROP_BARREL;   // амбар
        }
    };
    // Знаки ремёсел, которых в чужом доме не бывает: по ним хозяина
    // узнают наверняка. Книги, ящик и бочка бывают и у других.
    auto exclusive = [](u16 b) {
        return b == PROP_TOOL_RACK || b == PROP_HERBS || b == PROP_BENCH || b == PROP_SHEAF ||
               b == PROP_LOG_STACK || b == PROP_ORE_BASKET || b == PROP_PELTS;
    };
    {
        // Хозяева общих построек своего дома не получают (houseOwners):
        // знак — у их постройки, а не у них.
        bool distinct = true;
        for (u32 a = 0; a < (u32)Household::Store; ++a)
            for (u32 b = a + 1; b < (u32)Household::Store; ++b)
                if (!isKeeper((Household)a) && !isKeeper((Household)b))
                    distinct &= signOf((Household)a) != signOf((Household)b);
        check(distinct, "знаки хозяев попарно разные: кузнец, знахарь, староста и селяне каждого ремесла");
    }

    int countOff = 0, housesOverlap = 0;
    for (const Cell& cell : cells) {
        VillagePlot plots[VILLAGE_PLOTS_MAX];
        const u32 n = villagePlots(cell.v, gen, SEED, plots);
        if (n != villagePlotCount(cell.v)) ++countOff;
        // Построенные дома не налезают друг на друга вместе с каймой
        // фундамента: иначе стены второго затирают вещи первого.
        for (u32 j = 0; j < n; ++j)
            for (u32 i = 0; i < j; ++i) {
                const VillagePlot& a = plots[i];
                const VillagePlot& b = plots[j];
                if (!a.built || !b.built) continue;
                if (!(a.x + a.w < b.x - 1 || b.x + b.w < a.x - 1 || a.z + a.d < b.z - 1 || b.z + b.d < a.z - 1))
                    ++housesOverlap;
            }
        std::vector<Household> roster;
        villageRoster(cell.v, cell.sx, cell.sz, SEED, roster);
        i32 owner[VILLAGE_PLOTS_MAX];
        houseOwners(cell.v, n, roster, owner);
        for (u32 i = 0; i < n; ++i) {
            const VillagePlot& p = plots[i];
            if (!p.built) continue;   // участок без дома: хозяин живёт, как без дома
            ++houses;
            // Комнаты — из плана дома тем же правилом, что у генератора
            // (villageHouse): у дома в два этажа их две, у задней стороны —
            // лестница (Room::open), у нижней — клетка перед ней (Room::exit).
            const VillageHouse vh = villageHouse(FeatureContext{ &gen, SEED }, cell.v, cell.sx, cell.sz,
                                                 p, i, roster, owner);
            const Household role = vh.role;
            ++perRole[(u32)role];
            const u64 key = vh.key;
            const BuildingPlan& house = vh.plan;
            bool bed = false, hallBed = false, sign = false;
            u32 houseProps = 0, mix = 0;
            u32 count[PROP_COUNT] = {};
            for (u32 r = 0; r < (u32)house.rooms.size(); ++r) {
                const Room& room = house.rooms[r].room;
                const RoomUse use = house.rooms[r].use;
                const i32 floorY = room.floorY;
                PlacedProp a[HOUSE_PROPS_MAX];
                const u32 na = furnishPlan(room, role, cell.v.style, roomKey(key, r), a, use);
                for (u32 k = 0; k < na; ++k)
                    if (exclusive(a[k].block) && a[k].block != signOf(role)) ++foreignSign;
                houseProps += na;
                if (na > HOUSE_PROPS_MAX) ++tooMany;

                // Сетка комнаты: что на полу, что над ним.
                const i32 W = room.w, D = room.d, x0 = room.x, z0 = room.z;
                u16 floor[8][8] = {}, top[8][8] = {};
                bool clash = false, out = W > 8 || D > 8;
                u32 floorUsed = 0;
                for (u32 k = 0; k < na && !out; ++k) {
                    const i32 u = a[k].x - x0, v = a[k].z - z0;
                    if (u < 0 || v < 0 || u >= W || v >= D || (a[k].y != floorY && a[k].y != floorY + 1)) {
                        out = true;
                        continue;
                    }
                    u16& slot = a[k].y == floorY ? floor[u][v] : top[u][v];
                    if (slot != AIR) clash = true;
                    slot = a[k].block;
                    if (a[k].y == floorY) ++floorUsed;
                }
                for (u32 k = 0; k < na; ++k)
                    if (isPropBlock(a[k].block)) ++count[a[k].block - PROP_TABLE];
                if (out) { ++outside; continue; }
                if (clash) ++overlap;

                // Клетка за дверью: у нижней — у стены с проёмом, напротив
                // него; у каждой — свободна, как и клетка у лестницы.
                const i32 du = room.doorX - x0, dv = room.doorZ - z0;
                const bool atDoor = r > 0 ||
                                    (p.face == Facing::NegZ && dv == 0 && room.doorX == p.doorX) ||
                                    (p.face == Facing::PosZ && dv == D - 1 && room.doorX == p.doorX) ||
                                    (p.face == Facing::NegX && du == 0 && room.doorZ == p.doorZ) ||
                                    (p.face == Facing::PosX && du == W - 1 && room.doorZ == p.doorZ);
                if (!atDoor || du < 0 || dv < 0 || du >= W || dv >= D) { ++doorBlocked; continue; }
                if (floor[du][dv] != AIR) ++doorBlocked;
                const i32 eu = room.exit ? room.exitX - x0 : du, ev = room.exit ? room.exitZ - z0 : dv;
                if (eu < 0 || ev < 0 || eu >= W || ev >= D || floor[eu][ev] != AIR) { ++doorBlocked; continue; }

                // Проход от двери: по пустому полу и мелочи — до соседа
                // каждой мебели и до клетки у лестницы.
                bool seen[8][8] = {};
                std::vector<std::pair<i32, i32>> q{ { du, dv } };
                seen[du][dv] = true;
                constexpr i32 SIDE[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
                for (usize h = 0; h < q.size(); ++h)
                    for (const auto& sd : SIDE) {
                        const i32 uu = q[h].first + sd[0], vv = q[h].second + sd[1];
                        if (uu < 0 || vv < 0 || uu >= W || vv >= D || seen[uu][vv]) continue;
                        if (blocks().get(floor[uu][vv]).isSolid) continue;
                        seen[uu][vv] = true;
                        q.push_back({ uu, vv });
                    }
                bool reach = seen[eu][ev];
                for (i32 u = 0; u < W; ++u)
                    for (i32 v = 0; v < D; ++v) {
                        if (!blocks().get(floor[u][v]).isSolid) continue;
                        bool any = false;
                        for (const auto& sd : SIDE) {
                            const i32 uu = u + sd[0], vv = v + sd[1];
                            any |= uu >= 0 && vv >= 0 && uu < W && vv < D && seen[uu][vv];
                        }
                        reach &= any;
                    }
                if (!reach) ++unreachable;

                // Место — по каталогу: на столе, у стены, в углу, на полу.
                // Сторона без стены (лестница) — не стена.
                for (u32 k = 0; k < na; ++k) {
                    const i32 u = a[k].x - x0, v = a[k].z - z0;
                    u8 here = 0;
                    if (a[k].y == floorY + 1) {
                        if (floor[u][v] == PROP_TABLE) here |= PLACE_TABLE;
                        else ++floating;
                    } else {
                        const u32 walls = (u == 0 && !(room.open & ROOM_OPEN_NEG_X)) +
                                          (u == W - 1 && !(room.open & ROOM_OPEN_POS_X)) +
                                          (v == 0 && !(room.open & ROOM_OPEN_NEG_Z)) +
                                          (v == D - 1 && !(room.open & ROOM_OPEN_POS_Z));
                        here |= PLACE_FLOOR;
                        if (walls > 0) here |= PLACE_WALL;
                        if (walls > 1) here |= PLACE_CORNER;
                    }
                    if (!(props().get(a[k].block).places & here)) {
                        ++badPlace;
                        if (firstBad.empty()) firstBad = std::string(propKey(a[k].block)) + " у " + householdName(role);
                    }
                }

                for (u32 k = 0; k < na; ++k) {
                    bed |= a[k].block == PROP_BED;
                    // Постояльцы таверны спят наверху — это не жильё.
                    hallBed |= a[k].block == PROP_BED && use != RoomUse::Lodging;
                    sign |= a[k].block == signOf(role);
                }
                const bool storage = role == Household::Store || role == Household::Warehouse || use == RoomUse::Loft;
                if (!storage && floorUsed > (u32)(W * D) / 2u) ++tooMany;
            }
            maxProps = std::max(maxProps, houseProps);
            totalProps += houseProps;
            // Состав — сколько вещей каждого вида в доме, без порядка и мест.
            for (u32 k = 0; k < PROP_COUNT; ++k) mix = mix * 7u + count[k];
            // Где спят (решение автора 13 октября 2026): в жилом доме —
            // хозяин, в мастерской — мастер, у верстака; трактирщик —
            // наверху таверны, с постояльцами, а в общем зале не спит
            // никто; в амбаре и складе не живут.
            if (role == Household::Store || role == Household::Warehouse) storeBed += bed ? 1 : 0;
            else if (role == Household::Tavern) { storeBed += hallBed ? 1 : 0; if (!bed) ++noBed; }
            else if (!bed) ++noBed;
            if (!sign && noSign++ < 6)
                std::printf("       без знака: %s, комнат %zu, вещей %u\n", householdName(role), house.rooms.size(),
                            houseProps);
            auto& list = mixes[(u32)role];
            if (std::find(list.begin(), list.end(), mix) == list.end()) list.push_back(mix);
        }
    }

    std::snprintf(m, sizeof(m), "домов %d, вещей %u (в доме до %u, в среднем %.1f)", houses, totalProps,
                  maxProps, houses ? (f64)totalProps / houses : 0.0);
    check(houses > 100, m);
    check(foreignSign == 0, "знак ремесла — только в доме своего ремесла");
    check(countOff == 0, "число участков без рельефа (villagePlotCount) — то же, что у раскладки");
    check(housesOverlap == 0, "построенные дома деревни не налезают друг на друга");
    check(overlap == 0 && outside == 0, "вещи не пересекаются и стоят в комнате");
    check(doorBlocked == 0, "клетка за дверью свободна");
    check(unreachable == 0, "от двери есть проход к каждой мебели");
    check(floating == 0, "мелочь над полом — только на столе");
    std::snprintf(m, sizeof(m), "место каждой вещи — из разрешённых каталогом (первая не там: %s)",
                  firstBad.empty() ? "нет" : firstBad.c_str());
    check(badPlace == 0, m);
    check(tooMany == 0, "вещей не больше предела, пол занят не больше чем наполовину (кроме амбара и склада)");
    std::snprintf(m, sizeof(m), "где спать — в каждом жилом доме, мастерской и наверху таверны (нет — %d); "
                  "в зале таверны, амбаре и складе — нет (есть — %d)", noBed, storeBed);
    check(noBed == 0 && storeBed == 0, m);
    std::snprintf(m, sizeof(m), "по обстановке видно хозяина: знак ремесла есть (без знака — %d)", noSign);
    check(noSign == 0, m);
    std::string roles;
    int sameMix = 0;
    for (u32 r = 0; r < (u32)Household::Count; ++r) {
        if (perRole[r] == 0) continue;
        roles += std::string(" ") + householdName((Household)r) + " " + std::to_string(perRole[r]) + "/" +
                 std::to_string(mixes[r].size());
        if (perRole[r] >= 4 && mixes[r].size() < 2) ++sameMix;
    }
    check(true, ("домов и разных составов по хозяину:" + roles).c_str());
    check(sameMix == 0, "дома одного хозяина различаются составом, а не сдвигом");
    check(perRole[(u32)Household::Elder] > 0 && perRole[(u32)Household::Smith] > 0 &&
          perRole[(u32)Household::Healer] > 0 && perRole[(u32)Household::Trader] > 0,
          "есть дома старосты, кузнеца, знахаря, торговца");
    check(perRole[(u32)Household::Tavern] > 0 && perRole[(u32)Household::Workshop] > 0 &&
          perRole[(u32)Household::Warehouse] > 0,
          "построены таверны, мастерские и склады (3.2.5, шаг 3)");

    // ---- Общие постройки: список деревни, участки, жильё жителей ----
    //
    // Склад и таверна — в каждой деревне, мастерская — в каменной и
    // лесной всегда; у каждой общей постройки свой участок, жителей
    // туда не селят, и жилых участков не меньше, чем было до них.
    // Хозяева (3.2.6, решение автора 13 октября 2026): у таверны —
    // трактирщик, у мастерской — мастер, сверх прежних жителей и в
    // конце списка; живут они в своей постройке, жилого участка не
    // получают; у склада хозяина нет.
    {
        int noBasics = 0, noCraftShop = 0, hallClash = 0, settled = 0, fewerHomes = 0, hallsSeen = 0;
        int keeperClash = 0, keeperHomed = 0, keeperOrder = 0, keepersSeen = 0;
        for (const Cell& cell : cells) {
            Household halls[VILLAGE_HALLS_MAX];
            const u32 nh = villageHalls(cell.v, halls);
            bool wh = false, tv = false, ws = false;
            for (u32 k = 0; k < nh; ++k) {
                wh |= halls[k] == Household::Warehouse;
                tv |= halls[k] == Household::Tavern;
                ws |= halls[k] == Household::Workshop;
            }
            if (!wh || !tv) ++noBasics;
            if ((cell.v.style == VillageStyle::Stonemason || cell.v.style == VillageStyle::Woodland) && !ws)
                ++noCraftShop;
            const u32 n = villagePlotCount(cell.v);
            std::vector<Household> roster;
            villageRoster(cell.v, cell.sx, cell.sz, SEED, roster);
            i32 owner[VILLAGE_PLOTS_MAX];
            houseOwners(cell.v, n, roster, owner);
            u32 hallPlots = 0, homes = 0;
            for (u32 i = 0; i < n; ++i) {
                const Household hall = hallAtPlot(cell.v, n, i);
                if (isHall(hall)) {
                    ++hallPlots;
                    if (houseRole(roster, owner[i]) != hall) ++hallClash;
                    if (owner[i] >= 0) ++settled;
                } else if (owner[i] >= 0) {
                    ++homes;
                }
            }
            hallsSeen += (int)hallPlots;
            if (hallPlots != nh) ++hallClash;
            u32 residents = 0;
            for (Household h : roster) residents += isKeeper(h) ? 0u : 1u;
            if (homes < std::min<u32>(n - nh, residents)) ++fewerHomes;

            // Хозяева: по одному на таверну и мастерскую, в конце списка,
            // живут на участке своей постройки и только там.
            u32 wantKeepers = 0;
            for (u32 k = 0; k < nh; ++k) wantKeepers += keeperOf(halls[k]) != Household::Count ? 1u : 0u;
            u32 keepers = 0;
            bool tail = true;
            for (usize k = 0; k < roster.size(); ++k) {
                if (!isKeeper(roster[k])) { if (keepers > 0) tail = false; continue; }
                ++keepers;
                const i32 plot = hallKeeperPlot(cell.v, n, roster, (u32)k);
                if (plot < 0 || keeperOf(hallAtPlot(cell.v, n, (u32)plot)) != roster[k]) ++keeperClash;
                for (u32 i = 0; i < n; ++i) if (owner[i] == (i32)k) ++keeperHomed;
            }
            if (!tail) ++keeperOrder;
            if (keepers != wantKeepers) ++keeperClash;
            keepersSeen += (int)keepers;
        }
        check(noBasics == 0, "склад и таверна — в каждой деревне");
        check(noCraftShop == 0, "мастерская — в каждой каменной и лесной деревне");
        std::snprintf(m, sizeof(m), "у каждой общей постройки свой участок и её вид (участков %d)", hallsSeen);
        check(hallClash == 0 && hallsSeen > 0, m);
        check(settled == 0, "в общие постройки жителей не селят");
        check(fewerHomes == 0, "жилых участков — по-прежнему на всех, кому хватало");
        std::snprintf(m, sizeof(m), "у таверны — трактирщик, у мастерской — мастер, у склада никого "
                      "(хозяев %d)", keepersSeen);
        check(keeperClash == 0 && keepersSeen > 0, m);
        check(keeperHomed == 0, "хозяину жилого участка не дают: он живёт в своей постройке");
        check(keeperOrder == 0, "хозяева — в конце списка: номера прежних жителей не сдвигаются");
    }

    // Мастер спит в мастерской, у верстака (3.2.6); трактирщик — наверху
    // таверны, в комнате постояльцев (проверка комнат выше).
    {
        VillagePlot p;
        p.x = 0; p.z = 0; p.w = 8; p.d = 8; p.face = Facing::NegZ; p.doorX = 3; p.doorZ = -1;
        p.built = true;
        int shopBeds = 0, shops = 0;
        for (u64 key = 1; key <= 40; ++key) {
            PlacedProp a[HOUSE_PROPS_MAX];
            const u32 na = furnishPlan(roomOfPlot(p, 64), Household::Workshop, VillageStyle::Stonemason, key, a);
            bool bed = false, bench = false;
            for (u32 k = 0; k < na; ++k) {
                bed |= a[k].block == PROP_BED;
                bench |= a[k].block == PROP_TOOL_RACK;
            }
            shops += bench ? 1 : 0;
            shopBeds += bed && bench ? 1 : 0;
        }
        std::snprintf(m, sizeof(m), "в мастерской — верстак и кровать мастера (%d из %d)", shopBeds, shops);
        check(shops > 0 && shopBeds == shops, m);
    }

    // ---- Амбар и уклад: дом без хозяина, любимое уклада ----
    {
        VillagePlot p;
        p.x = 0; p.z = 0; p.w = 8; p.d = 8; p.face = Facing::NegZ; p.doorX = 3; p.doorZ = -1;
        p.built = true;
        PlacedProp a[HOUSE_PROPS_MAX];
        const u32 na = furnishPlan(roomOfPlot(p, 64), Household::Store, VillageStyle::Farmstead, 77, a);
        bool bed = false, goods = false;
        for (u32 k = 0; k < na; ++k) {
            bed |= a[k].block == PROP_BED;
            goods |= a[k].block == PROP_CRATE || a[k].block == PROP_BARREL;
        }
        check(na >= 4 && goods && !bed, "амбар — товар и запасы, без кровати");

        // Лесная деревня тянет к очагу: у селянина он есть чаще, чем в
        // хлебной.
        int hearthWood = 0, hearthFarm = 0;
        for (u64 key = 1; key <= 200; ++key) {
            PlacedProp b[HOUSE_PROPS_MAX];
            const u32 nw = furnishPlan(roomOfPlot(p, 64), Household::Hunter, VillageStyle::Woodland, key, b);
            for (u32 k = 0; k < nw; ++k) hearthWood += b[k].block == PROP_HEARTH;
            const u32 nf = furnishPlan(roomOfPlot(p, 64), Household::Hunter, VillageStyle::Farmstead, key, b);
            for (u32 k = 0; k < nf; ++k) hearthFarm += b[k].block == PROP_HEARTH;
        }
        std::snprintf(m, sizeof(m), "уклад тянет к своему: очаг у охотника в лесной %d из 200, в хлебной %d",
                      hearthWood, hearthFarm);
        check(hearthWood == 200 && hearthFarm < hearthWood, m);

        // Та же комната, тот же хозяин — состав решает ключ дома: разные
        // ключи дают разные наборы групп, а не тот же набор со сдвигом.
        int sameForAll = 0;
        for (u32 r = 0; r < (u32)Household::Count; ++r) {
            std::vector<u32> sets;
            for (u64 key = 1; key <= 64; ++key) {
                PlacedProp b[HOUSE_PROPS_MAX];
                const u32 nb = furnishPlan(roomOfPlot(p, 64), (Household)r, VillageStyle::Stonemason, key, b);
                u32 count[PROP_COUNT] = {};
                for (u32 k = 0; k < nb; ++k) ++count[b[k].block - PROP_TABLE];
                u32 mix = 0;
                for (u32 k = 0; k < PROP_COUNT; ++k) mix = mix * 7u + count[k];
                if (std::find(sets.begin(), sets.end(), mix) == sets.end()) sets.push_back(mix);
            }
            if (sets.size() < 2) {
                ++sameForAll;
                std::printf("       один состав на все ключи: %s\n", householdName((Household)r));
            }
        }
        check(sameForAll == 0, "та же комната и тот же хозяин: разные ключи дома — разные наборы групп");
    }

    // ---- Крайние комнаты: 2 x 2, 16 x 16, дверь в углу ----
    //
    // Room объявляет комнату до ROOM_MAX по стороне: её отдаст будущий
    // генератор строений. План не выходит из комнаты, клетку за дверью
    // не занимает, к мебели есть проход, вещей не больше предела.
    {
        int bad = 0;
        struct Edge { i32 w, d, du, dv; };
        const Edge EDGES[] = { { 2, 2, 0, 0 }, { 2, 2, 1, 1 }, { 16, 16, 0, 0 }, { 16, 16, 8, 15 },
                               { 3, 16, 0, 7 }, { 16, 2, 15, 1 }, { 17, 4, 0, 0 } };
        for (const Edge& e : EDGES)
            for (u32 r = 0; r < (u32)Household::Count; ++r)
                for (u64 key = 1; key <= 8; ++key) {
                    Room room;
                    room.x = 100; room.z = -50; room.w = e.w; room.d = e.d; room.floorY = 70;
                    room.doorX = room.x + e.du; room.doorZ = room.z + e.dv;
                    PlacedProp a[HOUSE_PROPS_MAX];
                    const u32 na = furnishPlan(room, (Household)r, VillageStyle::Farmstead, key, a);
                    if (e.w > ROOM_MAX) { bad += na != 0; continue; }   // больше предела — пусто
                    if (na > HOUSE_PROPS_MAX) { ++bad; continue; }
                    std::vector<u16> floor((usize)(e.w * e.d), AIR);
                    for (u32 k = 0; k < na; ++k) {
                        const i32 u = a[k].x - room.x, v = a[k].z - room.z;
                        if (u < 0 || v < 0 || u >= e.w || v >= e.d) { ++bad; continue; }
                        if (a[k].y == room.floorY) floor[(usize)(u * e.d + v)] = a[k].block;
                        else if (a[k].y != room.floorY + 1) ++bad;
                    }
                    if (floor[(usize)(e.du * e.d + e.dv)] != AIR) ++bad;
                    // Проход от двери к каждой мебели.
                    std::vector<char> seen((usize)(e.w * e.d), 0);
                    std::vector<std::pair<i32, i32>> q{ { e.du, e.dv } };
                    seen[(usize)(e.du * e.d + e.dv)] = 1;
                    constexpr i32 SIDE[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
                    for (usize h = 0; h < q.size(); ++h)
                        for (const auto& sd : SIDE) {
                            const i32 u = q[h].first + sd[0], v = q[h].second + sd[1];
                            if (u < 0 || v < 0 || u >= e.w || v >= e.d || seen[(usize)(u * e.d + v)]) continue;
                            if (propIsFurniture(floor[(usize)(u * e.d + v)])) continue;
                            seen[(usize)(u * e.d + v)] = 1;
                            q.push_back({ u, v });
                        }
                    for (i32 u = 0; u < e.w; ++u)
                        for (i32 v = 0; v < e.d; ++v) {
                            if (!propIsFurniture(floor[(usize)(u * e.d + v)])) continue;
                            bool any = false;
                            for (const auto& sd : SIDE) {
                                const i32 uu = u + sd[0], vv = v + sd[1];
                                any |= uu >= 0 && vv >= 0 && uu < e.w && vv < e.d && seen[(usize)(uu * e.d + vv)];
                            }
                            if (!any) ++bad;
                        }
                }
        check(bad == 0, "крайние комнаты (2 x 2, 16 x 16, дверь в углу, больше предела): план в комнате, "
                        "дверь свободна, проход есть");
    }

    // ---- Хозяин дома: поселение и генератор сходятся ----
    {
        int mismatch = 0, typeOff = 0, converted = 0, idOff = 0, villages = 0, extraFarmers = 0;
        // Цена базы с раскладкой домов: новый рельеф того же мира — его
        // гидросеть и память участков пусты, как у другого сеанса.
        {
            TerrainGenerator cold(SEED ^ 0x5EEDull);
            const auto t0 = std::chrono::steady_clock::now();
            int n = 0;
            for (const Cell& cell : cells) {
                settlement::Settlement s;
                n += settlement::baseline(cold, cell.sx, cell.sz, SEED ^ 0x5EEDull, s) ? 1 : 0;
            }
            const f64 ms = std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - t0).count();
            // Из них — раскладка участков (вода и дороги точечно) на
            // своём холодном рельефе: сколько добавил шаг 4.
            // Первая раскладка на холодном рельефе платит за гидросеть
            // вокруг деревни — её всё равно строит генерация чанков
            // деревни. Своя цена раскладки — повторная, с другим зерном
            // деревни (мимо памяти участков) на том же, уже прогретом
            // месте.
            TerrainGenerator cold2(SEED ^ 0x5EEEull);
            f64 msFirst = 0.0, msAgain = 0.0;
            int np = 0;
            for (const Cell& cell : cells) {
                VillageSite v = villageAt(cell.sx, cell.sz, SEED ^ 0x5EEEull, &cold2);
                if (!v.exists) continue;
                VillagePlot plots[VILLAGE_PLOTS_MAX];
                const auto t1 = std::chrono::steady_clock::now();
                villagePlots(v, cold2, SEED ^ 0x5EEEull, plots);
                const auto t2 = std::chrono::steady_clock::now();
                // Другое зерно — с тем же числом участков: от числа
                // зависит радиус кольца (общие постройки, 3.2.5, шаг 3),
                // и с другим числом раскладка легла бы на непрогретое
                // кольцо и снова платила бы за гидросеть.
                const u32 nSame = villagePlotCount(v);
                const auto seed0 = v.seed;
                for (u32 t = 1; t < 64; ++t) {
                    v.seed = seed0 ^ (t << 8);
                    if (villagePlotCount(v) == nSame) break;
                }
                villagePlots(v, cold2, SEED ^ 0x5EEEull, plots);
                const auto t3 = std::chrono::steady_clock::now();
                msFirst += std::chrono::duration<f64, std::milli>(t2 - t1).count();
                msAgain += std::chrono::duration<f64, std::milli>(t3 - t2).count();
                ++np;
            }
            std::snprintf(m, sizeof(m), "база поселения без прогретой памяти: %.2f мс на деревню (%d); раскладка "
                          "участков — первая %.2f мс (гидросеть вокруг), своя цена %.3f мс",
                          n ? ms / n : 0.0, n, np ? msFirst / np : 0.0, np ? msAgain / np : 0.0);
            check(true, m);
            check(np == 0 || msAgain / np < 5.0, "своя цена раскладки участков — меньше 5 мс на деревню");
        }
        for (const Cell& cell : cells) {
            settlement::Settlement s;
            if (!settlement::baseline(gen, cell.sx, cell.sz, SEED, s)) continue;
            ++villages;
            if (settlement::settlementId(cell.sx, cell.sz) !=
                (((u64)(u32)cell.sx << 32) | (u64)(u32)cell.sz)) ++idOff;
            VillagePlot plots[VILLAGE_PLOTS_MAX];
            const u32 n = villagePlots(cell.v, gen, SEED, plots);
            std::vector<Household> roster;
            villageRoster(cell.v, cell.sx, cell.sz, SEED, roster);
            i32 owner[VILLAGE_PLOTS_MAX];
            houseOwners(cell.v, n, roster, owner);
            if (s.residents.size() < roster.size()) { ++typeOff; continue; }
            for (usize k = 0; k < roster.size(); ++k) {
                const settlement::Resident& r = s.residents[k];
                const bool villager = r.npcType == npc::NPC_VILLAGER;
                if (villager != isSettler(roster[k])) ++typeOff;
                if (r.house != settlement::NO_HOUSE) {
                    // Хозяин общей постройки живёт в ней (решение автора
                    // 13 октября 2026): его участок — таверны или мастерской.
                    if (isKeeper(roster[k])) {
                        if ((i32)r.house != hallKeeperPlot(cell.v, n, roster, (u32)k)) ++mismatch;
                    } else if (r.house >= n || owner[r.house] != (i32)k) {
                        ++mismatch;
                    }
                    // Хозяин дома своего ремесла не меняет: дом обставлен по нему.
                    const Household role = roster[k];
                    const bool jobOk =
                        (role == Household::Farmer && r.job == settlement::Profession::Farmer) ||
                        (role == Household::Woodcutter && r.job == settlement::Profession::Woodcutter) ||
                        (role == Household::Miner && r.job == settlement::Profession::Miner) ||
                        (role == Household::Hunter && r.job == settlement::Profession::Hunter) ||
                        !isSettler(role);
                    if (!jobOk) ++converted;
                }
            }
            for (u32 i = 0; i < n; ++i)
                if (owner[i] >= 0 && (usize)owner[i] < s.residents.size() &&
                    s.residents[(usize)owner[i]].house != i) ++mismatch;
            // Земледельцы сверх списка — без дома.
            for (usize k = roster.size(); k < s.residents.size(); ++k) {
                ++extraFarmers;
                if (s.residents[k].house != settlement::NO_HOUSE ||
                    s.residents[k].job != settlement::Profession::Farmer) ++mismatch;
            }
        }
        std::snprintf(m, sizeof(m), "поселение и генератор: у %d деревень те же хозяева домов", villages);
        check(villages > 20 && mismatch == 0, m);
        check(typeOff == 0 && idOff == 0, "жители базы — по списку генератора, в том же порядке");
        check(converted == 0, "хозяин дома не переучивается в земледельцы: дом обставлен по его ремеслу");
        std::snprintf(m, sizeof(m), "земледельцев без дома сверх списка — на %d деревень: %d", villages,
                      extraFarmers);
        check(true, m);
    }

    // ---- В мире: вещи стоят в чанках деревни там, где их план ----
    //
    // По деревне каждого уклада: тот же план видит любой чанк, который
    // дом задевает, и генерация чанков его не затирает.
    int stylesSeen = 0, planned = 0, found = 0;
    for (u32 st = 0; st < (u32)VillageStyle::Count; ++st) {
        const Cell* pick = nullptr;
        for (const Cell& c : cells)
            if ((u32)c.v.style == st) { pick = &c; break; }
        if (!pick) continue;
        ++stylesSeen;
        const Cell& cell = *pick;
        VillagePlot plots[VILLAGE_PLOTS_MAX];
        const u32 n = villagePlots(cell.v, gen, SEED, plots);
        std::vector<Household> roster;
        villageRoster(cell.v, cell.sx, cell.sz, SEED, roster);
        i32 owner[VILLAGE_PLOTS_MAX];
        houseOwners(cell.v, n, roster, owner);
        std::vector<world::TerrainGenerator::Column> cols;
        for (u32 i = 0; i < n; ++i) {
            const VillagePlot& p = plots[i];
            if (!p.built) continue;
            // Комнаты — из плана дома тем же правилом, что у генератора
            // (villageHouse): у дома в два этажа их две, и обставлены они
            // по-своему.
            const VillageHouse vh = villageHouse(FeatureContext{ &gen, SEED }, cell.v, cell.sx, cell.sz,
                                                 p, i, roster, owner);
            const Household role = vh.role;
            const u64 key = vh.key;
            const BuildingPlan& house = vh.plan;
            for (u32 r = 0; r < (u32)house.rooms.size(); ++r) {
                PlacedProp pl[HOUSE_PROPS_MAX];
                const u32 np = furnishPlan(house.rooms[r].room, role, cell.v.style, roomKey(key, r), pl,
                                           house.rooms[r].use);
                for (u32 k = 0; k < np; ++k) {
                    ++planned;
                    const i32 chx = (i32)std::floor((f32)pl[k].x / (f32)CHUNK_SIZE);
                    const i32 chz = (i32)std::floor((f32)pl[k].z / (f32)CHUNK_SIZE);
                    auto ch = std::make_unique<Chunk>();
                    ch->coord = { chx, 0, chz };
                    world::computeChunkColumns(gen, chx, chz, cols);
                    world::generateChunkVoxels(*ch, gen, cols.data(), SEED);
                    if (ch->at(pl[k].x - chx * CHUNK_SIZE, pl[k].y, pl[k].z - chz * CHUNK_SIZE) == pl[k].block) ++found;
                }
            }
        }
    }
    std::snprintf(m, sizeof(m), "в чанках деревень %d укладов стоят все %d вещей плана (нашлось %d)",
                  stylesSeen, planned, found);
    check(stylesSeen == (int)VillageStyle::Count && planned > 0 && found == planned, m);
}

// ------------------------------------------------------------
// Знак начала пути (ROADMAP, «Знак начала пути», шаг 4).
//
// Межа со стартовой деревней, полевой колодец без неё; знак есть в
// каждом мире, не перекрывает ноги и дорогу, не меняет точку
// появления, и колодец — колодец: вода в кольце, в которой не утечь.
// ------------------------------------------------------------
void testVillageStreetsFollowTerrain() {
    group("деревня: дома вдоль улиц, место по рельефу");
    using namespace world;
    char m[256];

    constexpr u64 SEED = 0x71A6E;
    TerrainGenerator gen(SEED);
    const FeatureContext fc{ &gen, SEED };
    int villages = 0, plotsAll = 0, built = 0, badFace = 0, offStreet = 0;
    int onPlaza = 0, outside = 0, roadThrough = 0, fewStreets = 0, roadNotStreet = 0;
    int bothSides = 0, hallsAll = 0, hallsBuilt = 0, hallsWithoutRoom = 0, emptyVillages = 0;
    // По вокселям — у каждой десятой деревни: чанки строятся честно, как
    // в игре, и смотрится то, что получилось, а не формула раскладки.
    int sampled = 0, sampledHouses = 0, hanging = 0, dirtFace = 0, walked = 0, linked = 0;
    std::vector<world::TerrainGenerator::Column> cols;
    for (i32 sz = -14; sz <= 14; ++sz)
        for (i32 sx = -14; sx <= 14; ++sx) {
            const VillageSite v = villageAt(sx, sz, SEED, &gen);
            if (!v.exists) continue;
            ++villages;
            VillagePlot plots[VILLAGE_PLOTS_MAX];
            const u32 n = villagePlots(v, gen, SEED, plots);
            VillageStreet streets[VILLAGE_STREETS_MAX];
            const u32 ns = villageStreets(v, gen, SEED, streets);
            const i32 cx = v.center.x, cz = v.center.z;

            // Общие постройки получают место первыми (villagePlots), а без
            // места им уступает жилой дом: таверна или склад без дома — только
            // там, где не встал ни один жилой.
            {
                int homes = 0, missing = 0, any = 0;
                for (u32 i = 0; i < n; ++i) {
                    any += plots[i].built;
                    if (isHall(hallAtPlot(v, n, i))) {
                        ++hallsAll;
                        hallsBuilt += plots[i].built;
                        missing += !plots[i].built;
                    } else homes += plots[i].built;
                }
                if (missing > 0 && homes > 0) hallsWithoutRoom += missing;
                if (any <= 1) ++emptyVillages;
            }

            // Улиц не меньше трёх, и каждая дорога к соседу — улица.
            if (ns < 3) ++fewStreets;
            std::vector<RoadLink> roads;
            roadsFrom(sx, sz, SEED, &gen, roads);
            std::vector<glm::vec2> roadEnds;
            for (const RoadLink& r : roads) {
                // Улица — вдоль выхода дороги: до первого излома.
                const glm::ivec2 far = r.leaving({ sx, sz });
                roadEnds.push_back({ (f32)far.x + 0.5f, (f32)far.y + 0.5f });
                const glm::vec2 dir = glm::normalize(roadEnds.back() - glm::vec2{ (f32)cx + 0.5f, (f32)cz + 0.5f });
                bool along = false;
                for (u32 k = 0; k < ns; ++k) {
                    const glm::vec2 d{ (f32)(streets[k].toX - cx), (f32)(streets[k].toZ - cz) };
                    if (glm::length(d) > 0.5f && glm::dot(glm::normalize(d), dir) > 0.87f) along = true;
                }
                if (!along) ++roadNotStreet;
            }

            int left = 0, right = 0;
            for (u32 i = 0; i < n; ++i) {
                ++plotsAll;
                const VillagePlot& p = plots[i];
                if (!p.built) continue;
                ++built;
                // Дверь смотрит на улицу: точка выхода на улицу — перед
                // дверью, а не за домом, и недалеко.
                const i32 nx = p.face == Facing::NegX ? -1 : p.face == Facing::PosX ? 1 : 0;
                const i32 nz = p.face == Facing::NegZ ? -1 : p.face == Facing::PosZ ? 1 : 0;
                const i32 fx = p.streetX - p.doorX, fz = p.streetZ - p.doorZ;
                if (nx * fx + nz * fz <= 0 || std::max(std::abs(fx), std::abs(fz)) > 12) ++badFace;
                // Точка выхода — на оси одной из улиц.
                bool onAxis = false;
                for (u32 k = 0; k < ns && !onAxis; ++k) {
                    const glm::vec2 a{ (f32)streets[k].fromX, (f32)streets[k].fromZ };
                    const glm::vec2 b{ (f32)streets[k].toX, (f32)streets[k].toZ };
                    const glm::vec2 q{ (f32)p.streetX, (f32)p.streetZ };
                    const f32 len2 = glm::dot(b - a, b - a);
                    if (len2 < 1.f) continue;
                    const f32 t = std::clamp(glm::dot(q - a, b - a) / len2, 0.f, 1.f);
                    if (glm::length(a + (b - a) * t - q) <= 1.5f) onAxis = true;
                    // По обе стороны улицы — знак поперечной составляющей.
                    if (glm::length(a + (b - a) * t - q) <= 1.5f) {
                        const glm::vec2 c{ (f32)p.x + 0.5f * (f32)p.w - a.x, (f32)p.z + 0.5f * (f32)p.d - a.y };
                        ((b.x - a.x) * c.y - (b.y - a.y) * c.x > 0.f ? left : right)++;
                    }
                }
                if (!onAxis) ++offStreet;
                // Площадь у колодца пуста; дом — в следе деревни.
                if (p.x + p.w >= cx - 7 && p.x - 1 <= cx + 7 && p.z + p.d >= cz - 7 && p.z - 1 <= cz + 7)
                    ++onPlaza;
                if (p.x - 1 < cx - 46 || p.x + p.w > cx + 46 || p.z - 1 < cz - 46 || p.z + p.d > cz + 46)
                    ++outside;
                // Дорога к соседу не идёт сквозь дом с каймой.
                for (const glm::vec2& end : roadEnds) {
                    const glm::vec2 a{ (f32)cx + 0.5f, (f32)cz + 0.5f };
                    for (f32 t = 0.f; t <= 60.f; t += 0.5f) {
                        const glm::vec2 q = a + glm::normalize(end - a) * t;
                        if (q.x >= (f32)(p.x - 1) && q.x < (f32)(p.x + p.w + 1) &&
                            q.y >= (f32)(p.z - 1) && q.y < (f32)(p.z + p.d + 1)) { ++roadThrough; break; }
                    }
                }
            }
            if (left > 0 && right > 0) ++bothSides;

            // Каждая девятая: деревень над рекой больше нет (VILLAGE_CORE),
            // и выборка — не меньше восьми.
            if ((villages - 1) % 9 != 0) continue;
            // ---- Воксели деревни ----
            ++sampled;
            std::unordered_map<u64, std::unique_ptr<Chunk>> chunks;
            auto blockAt = [&](i32 x, i32 y, i32 z) -> u16 {
                const i32 chx = (i32)std::floor((f32)x / (f32)CHUNK_SIZE);
                const i32 chz = (i32)std::floor((f32)z / (f32)CHUNK_SIZE);
                const u64 k = ((u64)(u32)chx << 32) | (u32)chz;
                auto it = chunks.find(k);
                if (it == chunks.end()) {
                    auto ch = std::make_unique<Chunk>();
                    ch->coord = { chx, 0, chz };
                    computeChunkColumns(gen, chx, chz, cols);
                    generateChunkVoxels(*ch, gen, cols.data(), SEED);
                    it = chunks.emplace(k, std::move(ch)).first;
                }
                const i32 lx = x - chx * CHUNK_SIZE, lz = z - chz * CHUNK_SIZE;
                if (!it->second->inBounds(lx, y, lz)) return AIR;
                return it->second->at(lx, y, lz);
            };
            const VillageMaterials kit = villageMaterialsOf(v.style);
            const u16 deck = kit.roof == PLANK ? WOOD : PLANK;
            for (u32 i = 0; i < n; ++i) {
                const VillagePlot& p = plots[i];
                if (!p.built) continue;
                ++sampledHouses;
                const i32 floorY = houseFloorY(fc, p.x, p.z, p.w, p.d);
                // Кайма фундамента: под ней не воздух (дом не висит над
                // долиной), а её бок, открытый вниз к земле соседа, — там,
                // где выше прежней земли (подсыпка), камень цоколя, а не
                // земляная насыпь.
                bool hangs = false, dirt = false;
                for (i32 x = p.x - 1; x <= p.x + p.w; ++x)
                    for (i32 z = p.z - 1; z <= p.z + p.d; ++z) {
                        const bool rim = x == p.x - 1 || x == p.x + p.w || z == p.z - 1 || z == p.z + p.d;
                        if (!rim) continue;
                        const u16 below = blockAt(x, floorY - 2, z);
                        if (below == AIR || below == WATER) hangs = true;
                        const i32 ox = x < p.x ? -1 : x >= p.x + p.w ? 1 : 0;
                        const i32 oz = z < p.z ? -1 : z >= p.z + p.d ? 1 : 0;
                        for (const glm::ivec2 o : { glm::ivec2{ ox, 0 }, glm::ivec2{ 0, oz } }) {
                            if (o == glm::ivec2{ 0, 0 }) continue;
                            i32 yn = floorY + 4;
                            while (yn > floorY - 24 && !blocks().isSolid(blockAt(x + o.x, yn, z + o.y))) --yn;
                            const i32 was = fc.groundAt(-1, -1, x, z);
                            for (i32 y = std::max(yn + 1, was); y <= floorY - 1; ++y) {
                                const u16 b = blockAt(x, y, z);
                                if (b == DIRT || b == GRASS) dirt = true;
                            }
                        }
                    }
                hanging += hangs;
                dirtFace += dirt;
                ++walked;
                if (pavedWalkToWell(blockAt, { p.doorX, floorY, p.doorZ }, v.center, 56, deck)) ++linked;
            }
        }
    std::snprintf(m, sizeof(m), "деревень %d: участков %d, с домом %d", villages, plotsAll, built);
    check(villages > 20, m);
    check(built * 10 >= plotsAll * 8, "дом нашёл место у улицы у восьми участков из десяти и больше");
    check(badFace == 0, "дверь каждого дома — к своей улице, дорожка от неё недлинная");
    check(offStreet == 0, "дорожка от двери выходит на ось улицы");
    std::snprintf(m, sizeof(m), "общие постройки с домом: %d из %d; без дома при стоящем жилом — %d",
                  hallsBuilt, hallsAll, hallsWithoutRoom);
    check(hallsWithoutRoom == 0, m);
    std::snprintf(m, sizeof(m), "деревень, где рельеф не дал места больше чем одному дому: %d из %d",
                  emptyVillages, villages);
    // Площадка ровная (earthworks.h): рельеф места дому не отнимает.
    check(emptyVillages == 0, m);
    std::snprintf(m, sizeof(m), "по вокселям %d деревень, %d домов: висят над пустотой %d, земля на боку цоколя %d",
                  sampled, sampledHouses, hanging, dirtFace);
    check(sampled >= 8 && hanging == 0 && dirtFace == 0, m);
    std::snprintf(m, sizeof(m), "от двери до колодца по мостовой шагами в блок: %d домов из %d", linked, walked);
    check(walked > 50 && linked == walked, m);
    check(onPlaza == 0 && outside == 0, "площадь у колодца пуста, дома — в следе деревни");
    check(roadThrough == 0, "дорога к соседу не проходит сквозь дом");
    check(fewStreets == 0 && roadNotStreet == 0, "улиц не меньше трёх, каждая дорога к соседу — улица");
    std::snprintf(m, sizeof(m), "дома по обе стороны улиц — в %d деревнях из %d", bothSides, villages);
    check(bothSides * 10 >= villages * 9, m);
}

// Рельеф под деревней (правило автора 12 октября 2026, earthworks.h):
// след ровный, без холмов; переход пологий — без отвеса и ступени, —
// и сходит на прежнюю землю; деревня — не на круче и не на уступе.
// ------------------------------------------------------------
// Площадки строений вне деревни (проверяющий перед вливанием #183):
// у сторожевой башни, сторожки подземелья и дерева-подземелья середина
// ровная, а переход к округе без отвесов — правленая земля круче
// природной не больше чем на блок за шаг (правило автора 12 октября
// 2026: «нормальный переход высоты»).
// ------------------------------------------------------------
void testSitePadsFitTheLand() {
    group("строения вне деревни: ровная площадка и пологий переход");
    using namespace world;
    char m[256];
    int pads = 0, bumpy = 0, steep = 0, worstExcess = 0;
    for (u64 seed : { 0x71A6EULL, 0x5150BULL, 0xB055ULL }) {
        TerrainGenerator gen(seed);
        for (i32 sz = -8; sz <= 8; ++sz)
            for (i32 sx = -8; sx <= 8; ++sx) {
                const SitePad p = sitePadAt(sx, sz, seed, gen);
                if (!p.exists) continue;
                ++pads;
                const i32 cx = p.center.x, cz = p.center.z, level = p.center.y;
                bool bump = false;
                const i32 flat = SITE_PAD_HALF - SITE_PAD_CORNER;
                for (i32 dz = -flat; dz <= flat; ++dz)
                    for (i32 dx = -flat; dx <= flat; ++dx)
                        if (gen.reliefHeight(cx + dx, cz + dz) != level) bump = true;
                bumpy += bump;
                bool tooSteep = false;
                for (i32 k = 0; k < 16; ++k) {
                    const f32 a = (f32)k * 0.39269908f;
                    const f32 ux = std::cos(a), uz = std::sin(a);
                    i32 prevS = 0, prevN = 0;
                    for (i32 r = SITE_PAD_HALF - 1; r <= SITE_PAD_HALF + SITE_PAD_BELT + 4; ++r) {
                        const i32 x = cx + (i32)std::lround(ux * (f32)r);
                        const i32 z = cz + (i32)std::lround(uz * (f32)r);
                        const i32 sh = gen.reliefHeight(x, z), n = gen.naturalSurfaceHeight(x, z);
                        if (r > SITE_PAD_HALF - 1) {
                            const i32 step = std::abs(sh - prevS), nat = std::abs(n - prevN);
                            worstExcess = std::max(worstExcess, step - nat);
                            if (step > std::max(nat, 1) + 1) tooSteep = true;
                        }
                        prevS = sh;
                        prevN = n;
                    }
                }
                steep += tooSteep;
            }
    }
    std::snprintf(m, sizeof(m), "площадок %d: с бугром внутри %d, с отвесом в переходе %d "
                  "(круче природы худшее — на %d)", pads, bumpy, steep, worstExcess);
    check(pads > 5 && bumpy == 0 && steep == 0, m);
}

void testVillagePadFitsTheLand() {
    group("деревня: ровная площадка и пологий переход к округе");
    using namespace world;
    char m[256];

    int villages = 0, bumpy = 0, steep = 0, seamless = 0, offBelt = 0, onCliff = 0;
    int worstStep = 0, worstExcess = 0, worstDrop = 0;
    for (u64 seed : { 0x71A6EULL, 0x5150BULL }) {
        TerrainGenerator gen(seed);
        for (i32 sz = -10; sz <= 10; ++sz)
            for (i32 sx = -10; sx <= 10; ++sx) {
                const VillageSite v = villageAt(sx, sz, seed, &gen);
                if (!v.exists) continue;
                ++villages;
                const i32 cx = v.center.x, cz = v.center.z, level = v.center.y;
                // Площадка: каждая колонка следа — на её высоте.
                bool bump = false;
                i32 drop = 0;
                // Шагом 2: холм шире двух блоков.
                for (i32 dz = -(PAD_HALF - 2); dz <= PAD_HALF - 2; dz += 2)
                    for (i32 dx = -(PAD_HALF - 2); dx <= PAD_HALF - 2; dx += 2) {
                        const i32 inner = PAD_HALF - PAD_CORNER;
                        const i32 ox = std::max(std::abs(dx) - inner, 0), oz = std::max(std::abs(dz) - inner, 0);
                        if (ox * ox + oz * oz >= (PAD_CORNER - 1) * (PAD_CORNER - 1)) continue;
                        if (gen.reliefHeight(cx + dx, cz + dz) != level) bump = true;
                        if (((dx | dz) & 3) == 0)
                            drop = std::max(drop, std::abs(gen.naturalSurfaceHeight(cx + dx, cz + dz) - level));
                    }
                bumpy += bump;
                worstDrop = std::max(worstDrop, drop);
                // Природная земля следа — у площадки: не круча и не уступ.
                // Место решают пробы шагом 8, здесь — шагом 4: между
                // пробами земля может отойти чуть дальше, но не горой.
                if (drop > PAD_DROP_MAX + 4) ++onCliff;
                // Переход — лучами от колодца на восемь сторон и вдоль
                // каждого шаг за шагом: правленая земля круче природной
                // не больше чем на блок за шаг, а за поясом — прежняя.
                bool tooSteep = false, belt = true;
                for (i32 k = 0; k < 16; ++k) {
                    const f32 a = (f32)k * 0.39269908f;
                    const f32 ux = std::cos(a), uz = std::sin(a);
                    i32 prevS = 0, prevN = 0;
                    for (i32 r = 30; r <= PAD_REACH + 8; ++r) {
                        const i32 x = cx + (i32)std::lround(ux * (f32)r);
                        const i32 z = cz + (i32)std::lround(uz * (f32)r);
                        const i32 s = gen.reliefHeight(x, z), n = gen.naturalSurfaceHeight(x, z);
                        if (r > 30) {
                            const i32 step = std::abs(s - prevS), nat = std::abs(n - prevN);
                            worstStep = std::max(worstStep, step);
                            worstExcess = std::max(worstExcess, step - nat);
                            if (step > std::max(nat, 1) + 1) tooSteep = true;
                        }
                        // За поясом — природная земля, если до колонки
                        // не дотягивается соседняя деревня.
                        if (r >= PAD_REACH + 2 && std::max(std::abs(x - cx), std::abs(z - cz)) >= PAD_REACH) {
                            bool other = false;
                            const i32 c0x = (i32)std::floor((f32)(x - PAD_REACH) / (f32)SUPER_CHUNK_BLOCKS);
                            const i32 c0z = (i32)std::floor((f32)(z - PAD_REACH) / (f32)SUPER_CHUNK_BLOCKS);
                            for (i32 qz = c0z; qz <= c0z + 1; ++qz)
                                for (i32 qx = c0x; qx <= c0x + 1; ++qx) {
                                    if (qx == sx && qz == sz) continue;
                                    const VillageSite o = villageAt(qx, qz, seed, &gen);
                                    if (o.exists && std::abs(x - o.center.x) < PAD_REACH &&
                                        std::abs(z - o.center.z) < PAD_REACH) other = true;
                                }
                            if (!other && s != n) belt = false;
                        }
                        prevS = s;
                        prevN = n;
                    }
                }
                steep += tooSteep;
                offBelt += !belt;
            }
        // Швы чанков: колонка — чистая функция места. Чанк, собранный
        // целиком, и вопрос точкой из нового генератора в обратном
        // порядке видят одну землю — у площадки и в поясе тоже.
        {
            const VillageSite v = [&] {
                for (i32 s = 0; s < 16; ++s)
                    for (i32 sx = -s; sx <= s; ++sx)
                        for (i32 sz : { -s, s }) {
                            const VillageSite w = villageAt(sx, sz, seed, &gen);
                            if (w.exists) return w;
                        }
                return VillageSite{};
            }();
            if (v.exists) {
                TerrainGenerator fresh(seed);
                std::vector<TerrainGenerator::Column> cols;
                bool same = true;
                const i32 ch0x = (i32)std::floor((f32)(v.center.x - PAD_REACH) / (f32)CHUNK_SIZE);
                const i32 chz = (i32)std::floor((f32)(v.center.z + PAD_HALF) / (f32)CHUNK_SIZE);
                for (i32 chx = ch0x + 12; chx >= ch0x; --chx) {
                    computeChunkColumns(gen, chx, chz, cols);
                    for (i32 lz = CHUNK_SIZE - 1; lz >= 0; --lz)
                        for (i32 lx = CHUNK_SIZE - 1; lx >= 0; --lx) {
                            const i32 x = chx * CHUNK_SIZE + lx, z = chz * CHUNK_SIZE + lz;
                            if (cols[(usize)lx * CHUNK_SIZE + lz].surface != fresh.reliefHeight(x, z)) same = false;
                        }
                }
                seamless += same;
            }
        }
    }
    std::snprintf(m, sizeof(m), "деревень %d; наибольший отход природной земли следа от площадки %d",
                  villages, worstDrop);
    check(villages > 40, m);
    std::snprintf(m, sizeof(m), "холм или яма внутри следа деревни: %d из %d", bumpy, villages);
    check(bumpy == 0, m);
    std::snprintf(m, sizeof(m), "деревня на круче или уступе: %d из %d", onCliff, villages);
    check(onCliff == 0, m);
    std::snprintf(m, sizeof(m), "переход круче природы больше чем на блок за шаг: %d из %d "
                  "(наибольший шаг %d, сверх природного %d)", steep, villages, worstStep, worstExcess);
    check(steep == 0, m);
    std::snprintf(m, sizeof(m), "за поясом — прежняя земля: отошла у %d из %d", offBelt, villages);
    check(offBelt == 0, m);
    check(seamless == 2, "чанк и вопрос точкой из нового генератора видят одну землю у деревни");
}

void testStartMarker() {
    group("знак начала пути");
    world::blocks();

    using world::StartMarker;
    using world::StartMarkerKind;
    auto isSolid = [](u16 b) { return b != world::UNKNOWN && world::blocks().get(b).isSolid; };

    i32 worlds = 0, marked = 0, cairns = 0, villages = 0, wells = 0, wellTries = 0;
    i32 feetOk = 0, roadOk = 0, sameOk = 0, wellOk = 0, materialWood = 0, wasOk = 0;
    for (u64 sd = 1; sd <= 16; ++sd) {
        const u64 seed = sd * 0x9E3779B97F4A7C15ull;
        world::TerrainGenerator gen(seed);
        world::SpawnVoxelProbe probe(gen, seed);
        const world::SpawnSearch found = world::findSpawn(
            gen, seed, 0, 0, world::SPAWN_HALF_EXTENT,
            [&probe](i32 x, i32 y, i32 z) { return probe.standable(x, y, z); });
        if (!found.found) continue;
        ++worlds;
        // Точка и знак — тем же путём, что в игре (game::WorldSession::build).
        const world::StartPoint start = world::startPointOf(gen, seed, probe);
        const glm::vec3 spawn = start.spawn;
        check(spawn == glm::vec3((f32)found.point.x + 0.5f, (f32)found.point.y, (f32)found.point.z + 0.5f),
              "точка появления у игры — та, что нашёл перебор");
        const world::MarkerVoxel vox = [&probe](i32 x, i32 y, i32 z) { return probe.block(x, y, z); };

        const world::SliceSite& sv = world::slicePlan(seed).at(world::SliceRole::StartVillage);
        const StartMarker& m = start.marker;
        if (m.kind != StartMarkerKind::None) ++marked;
        if (sv.exists) {
            ++villages;
            if (m.kind == StartMarkerKind::Cairn) ++cairns;
        }

        // Знак — поверх настоящих вокселей.
        auto over = [&](const StartMarker& mk) {
            return [&mk, &probe](i32 x, i32 y, i32 z) -> u16 {
                for (const world::MarkerBlock& b : mk.blocks)
                    if (b.x == x && b.y == y && b.z == z) return b.block;
                return probe.block(x, y, z);
            };
        };
        const i32 fx = found.point.x, fy = found.point.y, fz = found.point.z;
        auto ov = over(m);
        if (isSolid(ov(fx, fy - 1, fz)) && !isSolid(ov(fx, fy, fz)) && !isSolid(ov(fx, fy + 1, fz)))
            ++feetOk;
        bool road = false, near = false, wasRight = true;
        for (const world::MarkerBlock& b : m.blocks) {
            if (std::max(std::abs(b.x - fx), std::abs(b.z - fz)) < 2) near = true;
            if (world::buildingNear(b.x, b.z, seed, &gen)) road = true;
            if (b.was != probe.block(b.x, b.y, b.z)) wasRight = false;
        }
        if (!near && !road) ++roadOk;
        if (wasRight) ++wasOk;

        // Точка та же: знак ставится после неё, и тот же мир даёт тот
        // же знак — заново, с чистыми вокселями.
        {
            world::SpawnVoxelProbe p2(gen, seed);
            const world::StartPoint again = world::startPointOf(gen, seed, p2);
            const StartMarker& m2 = again.marker;
            bool same = again.spawn == spawn && m2.kind == m.kind &&
                        m2.at == m.at && m2.blocks.size() == m.blocks.size();
            for (usize i = 0; same && i < m.blocks.size(); ++i)
                same = m2.blocks[i].x == m.blocks[i].x && m2.blocks[i].y == m.blocks[i].y &&
                       m2.blocks[i].z == m.blocks[i].z && m2.blocks[i].block == m.blocks[i].block;
            if (same) ++sameOk;
        }
        if (m.kind == StartMarkerKind::Cairn)
            for (const world::MarkerBlock& b : m.blocks)
                if (b.block == world::WOOD) { ++materialWood; break; }

        // Без стартовой деревни — колодец. Мир без неё редок, поэтому
        // колодец спрашивается у каждого мира: план не смотрит, есть
        // ли деревня на самом деле, ему её передают.
        const StartMarker w = world::startMarkerPlan(gen, seed, spawn, nullptr, vox);
        ++wellTries;
        if (w.kind != StartMarkerKind::FieldWell) continue;
        ++wells;
        auto wv = over(w);
        const glm::ivec3 c = w.at;
        bool ok = wv(c.x, c.y, c.z) == world::WATER && wv(c.x, c.y - 1, c.z) == world::WATER;
        // Кольцо: вода не утекает ни на уровне земли, ни под ней.
        for (i32 k = 0; k < 4; ++k) {
            static const i32 dx[4] = { 1, -1, 0, 0 }, dz[4] = { 0, 0, 1, -1 };
            ok = ok && isSolid(wv(c.x + dx[k], c.y, c.z + dz[k])) &&
                 isSolid(wv(c.x + dx[k], c.y - 1, c.z + dz[k]));
        }
        ok = ok && isSolid(wv(c.x, c.y - 2, c.z));
        for (i32 dz = -1; dz <= 1; ++dz)
            for (i32 dx = -1; dx <= 1; ++dx)
                if (dx != 0 || dz != 0) ok = ok && wv(c.x + dx, c.y, c.z + dz) == world::STONE;
        i32 torches = 0;
        for (const world::MarkerBlock& b : w.blocks) torches += b.block == world::TORCH;
        ok = ok && torches == 1;
        // Возвращает на сушу у кольца, где можно стоять, и оттуда
        // колодец «тронут»; из точки появления — ещё нет.
        const i32 rx = (i32)std::floor(w.respawn.x), ry = (i32)std::floor(w.respawn.y),
                  rz = (i32)std::floor(w.respawn.z);
        ok = ok && isSolid(wv(rx, ry - 1, rz)) && wv(rx, ry, rz) == world::AIR && wv(rx, ry + 1, rz) == world::AIR;
        auto dist = [&c](f32 x, f32 z) {
            const f32 ddx = (f32)c.x + 0.5f - x, ddz = (f32)c.z + 0.5f - z;
            return std::sqrt(ddx * ddx + ddz * ddz);
        };
        ok = ok && dist(w.respawn.x, w.respawn.z) <= player::FIELD_WELL_TOUCH_DIST;
        ok = ok && dist(spawn.x, spawn.z) > player::FIELD_WELL_TOUCH_DIST;
        if (ok) ++wellOk;
        else {
            char m2[120];
            std::snprintf(m2, sizeof(m2), "зерно %llu: колодец в (%d, %d, %d) собран не так",
                          (unsigned long long)seed, c.x, c.y, c.z);
            check(false, m2);
        }
    }

    char m[400];
    std::snprintf(m, sizeof(m),
                  "миров %d: со знаком %d, ноги свободны %d, не у ног и не на дороге %d, "
                  "тот же знак заново %d; деревня у %d — межа у %d (из дерева %d); "
                  "колодец без деревни встал в %d из %d, собран верно %d",
                  worlds, marked, feetOk, roadOk, sameOk, villages, cairns, materialWood, wells,
                  wellTries, wellOk);
    check(true, m);
    check(worlds >= 12, "точка появления нашлась почти во всех мирах");
    check(marked == worlds, "знак есть в каждом мире");
    check(feetOk == worlds, "знак не перекрывает ноги");
    check(roadOk == worlds, "знак не у самых ног и не на дороге и постройке");
    check(wasOk == worlds, "что было в клетке до знака, записано верно");
    check(sameOk == worlds, "точка появления та же, и знак тот же при новом открытии мира");
    check(cairns == villages, "со стартовой деревней — межа");
    check(wells * 4 >= wellTries * 3, "без деревни колодец встаёт хотя бы в трёх мирах из четырёх");
    check(wellOk == wells, "и всякий раз это колодец: вода в кольце, факел, место возвращения");

    // Межа — со стороны деревни: на её стороне от ног, а не за спиной.
    {
        i32 toward = 0, total = 0;
        for (u64 sd = 1; sd <= 16; ++sd) {
            const u64 seed = sd * 0x9E3779B97F4A7C15ull;
            const world::SliceSite& sv = world::slicePlan(seed).at(world::SliceRole::StartVillage);
            if (!sv.exists) continue;
            world::TerrainGenerator gen(seed);
            world::SpawnVoxelProbe probe(gen, seed);
            const world::StartPoint start = world::startPointOf(gen, seed, probe);
            const glm::vec3 spawn = start.spawn;
            const StartMarker& mk = start.marker;
            if (mk.kind != StartMarkerKind::Cairn) continue;
            ++total;
            const f32 vx = (f32)sv.center.x - spawn.x, vz = (f32)sv.center.z - spawn.z;
            const f32 mx = (f32)mk.at.x + 0.5f - spawn.x, mz = (f32)mk.at.z + 0.5f - spawn.z;
            if (vx * mx + vz * mz > 0.f) ++toward;
        }
        std::snprintf(m, sizeof(m), "межа на стороне деревни в %d мирах из %d", toward, total);
        check(total > 0 && toward == total, m);
    }
}

// ------------------------------------------------------------
// Подсказка у знака начала пути (ROADMAP 3.2.4, шаг 3): у межи —
// «вернёт сюда», у нетронутого полевого колодца — «подойди»; нашёл
// колодец деревни, тронул полевой или ушёл от знака — молчит.
// ------------------------------------------------------------
void testStartHint() {
    group("знак начала пути: подсказка у знака");

    world::StartMarker cairn;
    cairn.kind = world::StartMarkerKind::Cairn;
    cairn.at   = { 10, 40, -6 };
    const glm::vec3 start{ 13.5f, 40.f, -2.5f };   // по диагонали — 3 и 4 блока
    check(world::startHintFor(cairn, start, start) == world::StartHint::ReturnHere,
          "у межи, точка возвращения — начало пути: «вернёт сюда»");
    check(world::startHintFor(cairn, start, start + glm::vec3(20.f, 0.f, 0.f)) ==
              world::StartHint::None,
          "ушёл от межи — молчит");
    const glm::vec3 villageWell{ 70.5f, 41.f, 40.5f };
    check(world::startHintFor(cairn, villageWell, start) == world::StartHint::None,
          "колодец деревни найден — молчит и у межи");

    world::StartMarker well;
    well.kind    = world::StartMarkerKind::FieldWell;
    well.at      = { 0, 40, 0 };
    well.respawn = { 0.5f, 40.f, 2.5f };
    const glm::vec3 wellStart{ 0.5f, 40.f, 4.5f };
    check(world::startHintFor(well, wellStart, wellStart) == world::StartHint::TouchWell,
          "полевой колодец не тронут: «подойди»");
    check(world::startHintFor(well, well.respawn, wellStart) == world::StartHint::None,
          "тронут — точка возвращения у кольца, молчит");
    check(world::startHintFor(world::StartMarker{}, start, start) == world::StartHint::None,
          "знака нет — нечего и говорить");

    // Журнал говорит её словами, у обеих — перевод.
    const std::string src = readSource("app/src/main/cpp/src/main.cpp");
    const std::string ru  = readSource("app/src/main/data/content/lang/ru.toml");
    const char* lines[] = { "Until you find a well, death brings you back here.",
                            "Touch the well: death will bring you back to it." };
    bool said = src.find("pendingStartHint") != std::string::npos;
    for (const char* l : lines)
        said = said && src.find(std::string("cfg::tr(\"") + l + "\")") != std::string::npos &&
               ru.find(std::string("\"") + l + "\" = ") != std::string::npos;
    check(said, "журнал показывает подсказку, у обеих строк есть перевод");
}

// ------------------------------------------------------------
// Карта участника (ROADMAP 3.3.9): только то, что игрок знает.
//
// Решение автора 19 октября 2026: земля — только исследованная, места —
// к которым подходил или о которых узнал из задания; секретов нет: клад
// под руиной не отмечается, у подземелья — вход, запечатанное не видно.
// ------------------------------------------------------------
void testKnownMap() {
    group("карта участника: исследованное, открытые места, без секретов");
    world::blocks();
    items::items();
    jobs::gJobs.start(2);
    constexpr u64 SEED = 0xDEED18ull;
    world::ChunkManager wd(SEED, 2);
    const world::TerrainGenerator& gen = wd.generator();

    // ---- 1. Места — на поверхности; тайников и залов нет ----
    {
        u32 places = 0, ruins = 0, dungeons = 0;
        bool surfaceOnly = true, ruinsOverTreasure = true, doorNotHall = true, sealedHidden = true;
        for (i32 sz = -6; sz <= 6; ++sz)
            for (i32 sx = -6; sx <= 6; ++sx) {
                bool cellDungeon = false;
                for (const map::Place& p : map::placesIn(sx, sz, SEED, gen)) {
                    ++places;
                    // Площадка деревни или замка срезает склон на несколько
                    // блоков; зал подземелья и камера клада — много ниже.
                    if (p.at.y < gen.reliefHeight(p.at.x, p.at.z) - 12) surfaceOnly = false;
                    if (p.kind == map::PlaceKind::Ruin) {
                        ++ruins;
                        // Метка — у развалин на поверхности; клад, если
                        // он есть, — под ней, а не сама метка.
                        const auto r = world::ruinAt(sx, sz, SEED, &gen);
                        const auto t = world::treasureAt(sx, sz, SEED, &gen);
                        if (!r.exists || r.center.x != p.at.x || r.center.z != p.at.z ||
                            (t.exists && p.at.y <= t.center.y))
                            ruinsOverTreasure = false;
                    }
                    if (p.kind == map::PlaceKind::Dungeon) {
                        ++dungeons;
                        cellDungeon = true;
                        const auto d = world::dungeonAt(sx, sz, SEED, gen);
                        if (p.at.y <= d.center.y) doorNotHall = false;
                    }
                }
                // Подземелье есть только со входом (dungeonAt перебирает
                // раскладки): встало — вход на суше; не встало — и на карте
                // его нет.
                const auto d = world::dungeonAt(sx, sz, SEED, gen);
                if (d.exists) {
                    const glm::ivec2 door = world::dungeonEntrance(d.center, d.seed);
                    if (!world::dungeonEntranceFits(gen, door.x, door.y)) sealedHidden = false;
                } else if (cellDungeon) {
                    sealedHidden = false;
                }
            }
        char m[160];
        std::snprintf(m, sizeof(m), "мест вокруг начала: %u (руин %u, подземелий %u)",
                      places, ruins, dungeons);
        check(places > 0, m);
        check(surfaceOnly, "каждая метка — на поверхности: под землёй карта ничего не знает");
        check(ruinsOverTreasure, "руина отмечена по развалинам, на поверхности, а не камера клада");
        check(doorNotHall, "у подземелья отмечен вход наверху, а не зал");
        check(sealedHidden, "подземелье есть только со входом на суше, и только такое — на карте");
        // Ответ из памяти — тот же.
        check(&map::placesIn(0, 0, SEED, gen) == &map::placesIn(0, 0, SEED, gen),
              "места клетки считаются один раз");
    }

    // ---- 1б. Метка не выдаёт клад ----
    //
    // Клад встаёт не под каждую руину (treasureGroundFits): над низкой
    // землёй его нет. Отмечалась бы только руина с кладом — и по
    // метке было бы видно, где копать. Руина без клада обязана быть
    // на карте так же.
    {
        bool found = false, marked = false;
        i32 at = 0;
        for (i32 r = 0; r <= 64 && !found; ++r)
            for (i32 sz = -r; sz <= r && !found; ++sz)
                for (i32 sx = -r; sx <= r && !found; ++sx) {
                    if (std::max(std::abs(sx), std::abs(sz)) != r) continue;
                    if (!world::ruinAt(sx, sz, SEED, &gen).exists) continue;
                    if (world::treasureAt(sx, sz, SEED, &gen).exists) continue;
                    found = true;
                    at = std::max(std::abs(sx), std::abs(sz));
                    for (const map::Place& p : map::placesIn(sx, sz, SEED, gen))
                        marked |= p.kind == map::PlaceKind::Ruin;
                }
        char m[160];
        std::snprintf(m, sizeof(m), "руина без клада нашлась (в %d ячейках от начала)", at);
        check(found, m);
        check(marked, "и отмечена на карте, как руина с кладом: метка не выдаёт клад");
    }

    // ---- 2. Знание о месте ----
    {
        map::KnownMap km;
        const map::Place p{ map::PlaceKind::Village, 0, { 10, 64, 20 } };
        const bool first = km.learn(p, map::KNOWN_TOLD);
        const bool again = km.learn(p, map::KNOWN_TOLD);
        const bool seen  = km.learn(p, map::KNOWN_SEEN);
        check(first && !again && seen && km.find(p) &&
                  km.find(p)->how == (map::KNOWN_SEEN | map::KNOWN_TOLD) && km.places.size() == 1,
              "место узнаётся раз, способы узнать копятся");
        check(map::categoryOf(map::PlaceKind::Village) == map::PlaceCategory::Friendly &&
                  map::categoryOf(map::PlaceKind::Dungeon) == map::PlaceCategory::Hostile &&
                  map::categoryOf(map::PlaceKind::Lair) == map::PlaceCategory::Hostile &&
                  map::categoryOf(map::PlaceKind::Watchtower) == map::PlaceCategory::Landmark &&
                  map::categoryOf(map::PlaceKind::Ruin) == map::PlaceCategory::Landmark,
              "категории: деревня — дружелюбное, подземелье и логово — враждебное, башня и руина — ориентир");
        check(map::mapColor(world::AIR, 0) != 0, "цвет ячейки не бывает нулём — ноль значит «не видел»");
    }

    // ---- 2б. Узнанное, но не виденное, — областью (шаг 10) ----
    //
    // Середина круга сдвинута от места по его ключу: место — внутри, но
    // не в середине, иначе середина выдала бы точку. Подошёл — метка.
    {
        const map::Place p{ map::PlaceKind::Watchtower, 0, { 300, 70, -140 } };
        const glm::vec2 c = map::areaCenter(p);
        const f32 R = (f32)map::AREA_RADIUS;
        const f32 d = glm::length(c - glm::vec2(300.5f, -139.5f));
        char m[160];
        std::snprintf(m, sizeof(m), "середина области — в %.1f блоках от места (круг — %.0f)",
                      (double)d, (double)R);
        check(d >= map::AREA_SHIFT_MIN * R - 0.01f && d <= map::AREA_SHIFT_MAX * R + 0.01f, m);
        check(c == map::areaCenter(p), "и та же при каждом вызове");
        // Сдвиг — во все стороны, а не в одну: по восьми румбам.
        u32 octants = 0;
        for (i32 i = 0; i < 64; ++i) {
            const map::Place q{ map::PlaceKind::Ruin, 0, { i * 97 - 3000, 64, i * 53 + 700 } };
            const glm::vec2 dq = map::areaCenter(q) - glm::vec2((f32)q.at.x + 0.5f, (f32)q.at.z + 0.5f);
            const i32 k = ((i32)std::lround(std::atan2(dq.y, dq.x) / 0.785398163f) % 8 + 8) % 8;
            octants |= 1u << k;
        }
        u32 sides = 0;
        for (u32 b = 0; b < 8; ++b) sides += (octants >> b) & 1u;
        check(sides >= 6, "сдвиг середины — в разные стороны");

        map::KnownMap km;
        km.learn(p, map::KNOWN_HEARD, npc::NPC_VILLAGER);
        const map::KnownPlace* k = km.find(p);
        check(k && k->areaOnly() && k->toldBy == npc::NPC_VILLAGER,
              "рассказанное жителем — областью, и помнится, кто рассказал");
        km.learn(p, map::KNOWN_TOLD);
        km.learn(p, map::KNOWN_HEARD, npc::NPC_GUARD);
        k = km.find(p);
        check(k && k->areaOnly() && k->toldBy == npc::NPC_VILLAGER,
              "из задания — тоже область; помнится первый рассказавший");
        km.learn(p, map::KNOWN_SEEN);
        check(km.find(p) && !km.find(p)->areaOnly(), "подошёл сам — уже метка");
        check(km.learn(map::Place{ map::PlaceKind::Ruin, 0, { 1, 2, 3 } }, map::KNOWN_TOLD, npc::NPC_VILLAGER) &&
                  km.find(map::Place{ map::PlaceKind::Ruin, 0, { 1, 2, 3 } })->toldBy == 0,
              "кто рассказал — только у рассказанного, у задания — никто");
    }

    // ---- 3. У колодца: земля вокруг и сама деревня ----
    world::VillageSite site{};
    for (i32 sz = -3; sz <= 3 && !site.exists; ++sz)
        for (i32 sx = -3; sx <= 3 && !site.exists; ++sx) {
            const auto v = world::villageAt(sx, sz, SEED, &gen);
            if (v.exists) site = v;
        }
    check(site.exists, "деревня в мире нашлась");
    if (!site.exists || !loadAroundWell(wd, site)) { jobs::gJobs.stop(); return; }

    ecs::Registry reg;
    const ecs::Entity pe = reg.create();
    const glm::vec3 feet{ (f32)site.center.x + 3.5f, (f32)site.center.y + 0.1f, (f32)site.center.z + 0.5f };
    const bool learned = map::explore(reg, pe, wd, feet);
    const auto* km = reg.get<map::KnownMap>(pe);
    check(km != nullptr, "знание — компонент участника");
    if (!km) { jobs::gJobs.stop(); return; }
    const map::Place village{ map::PlaceKind::Village, (u8)site.style, site.center };
    const auto* kv = km->find(village);
    check(learned && kv && (kv->how & map::KNOWN_SEEN), "деревня, у колодца которой стоишь, — открыта");
    {
        const i32 cx = map::cellOf((i32)feet.x), cz = map::cellOf((i32)feet.z);
        const i32 far = map::cellOf((i32)feet.x + map::REVEAL_RADIUS + map::CELL * 3);
        check(km->cell(cx, cz) != 0, "земля под ногами — на карте");
        check(km->cell(far, cz) == 0, "дальше радиуса обзора — пусто");
    }

    // ---- 4. Задание называет место — оно на карте, хоть там и не был ----
    {
        map::Place target{};
        bool found = false;
        for (i32 sz = -6; sz <= 6 && !found; ++sz)
            for (i32 sx = -6; sx <= 6 && !found; ++sx)
                for (const map::Place& p : map::placesIn(sx, sz, SEED, gen)) {
                    const f32 dx = (f32)p.at.x - feet.x, dz = (f32)p.at.z - feet.z;
                    if (dx * dx + dz * dz < 200.f * 200.f) continue;
                    target = p;
                    found = true;
                    break;
                }
        check(found, "место вдали от колодца нашлось");
        if (found) {
            check(!reg.get<map::KnownMap>(pe)->find(target), "до задания о нём ничего не известно");
            reg.add(pe, quests::QuestLog{});
            const ecs::Entity qe = reg.create();
            quests::Quest q;
            q.tmpl.type = quests::QuestType::Explore;
            q.tmpl.targetLocation = target.at + glm::ivec3(3, 0, -2);
            q.state = quests::QuestState::Active;
            reg.add(qe, q);
            reg.get<quests::QuestLog>(pe)->addActive(qe);
            map::explore(reg, pe, wd, feet);
            const auto* kt = reg.get<map::KnownMap>(pe)->find(target);
            check(kt && kt->how == map::KNOWN_TOLD, "задание открыло место, а «видел» не поставило");
            check(map::isQuestTarget(reg, pe, target) && !map::isQuestTarget(reg, pe, village),
                  "место задания подсвечено как цель, деревня — нет");

            // «Перебить» с местом — главы сюжета: логово, подземелье,
            // звери у деревни. Их текст места не называет, и без карты
            // искать его негде. У обычного «перебить» места нет — и на
            // карту оно ничего не кладёт.
            ecs::Registry r3;
            const ecs::Entity p3 = r3.create();
            r3.add(p3, quests::QuestLog{});
            const ecs::Entity ke = r3.create();
            quests::Quest kill;
            kill.tmpl.type = quests::QuestType::Kill;
            kill.tmpl.requiredCount = 4;
            kill.state = quests::QuestState::Active;
            r3.add(ke, kill);
            r3.get<quests::QuestLog>(p3)->addActive(ke);
            map::explore(r3, p3, wd, feet);
            const auto* k3 = r3.get<map::KnownMap>(p3);
            check(k3 && !k3->find(target) && !map::isQuestTarget(r3, p3, target),
                  "«перебить» без места на карту ничего не кладёт");
            r3.get<quests::Quest>(ke)->tmpl.targetLocation = target.at;
            map::explore(r3, p3, wd, feet);
            const auto* kk = r3.get<map::KnownMap>(p3)->find(target);
            check(kk && kk->how == map::KNOWN_TOLD && map::isQuestTarget(r3, p3, target),
                  "«перебить» с местом (глава сюжета) — место открыто и подсвечено как цель");
        }
    }

    // ---- 4б. Где место задания — словами, без координат (3.3.4, 6.1) ----
    //
    // Решение автора 21 октября 2026: задание говорит, как житель, —
    // название, сторона, даль, ориентир рядом и примета. Цифр нет ни
    // одной: координаты выдавали точку, которую карта прячет. Пока
    // места не видел, сторона и даль — до середины его области, а в
    // области сторона не называется: иначе строка работала бы компасом.
    {
        map::Place target{};
        bool found = false;
        for (i32 sz = -6; sz <= 6 && !found; ++sz)
            for (i32 sx = -6; sx <= 6 && !found; ++sx)
                for (const map::Place& p : map::placesIn(sx, sz, SEED, gen)) {
                    const f32 dx = (f32)p.at.x - feet.x, dz = (f32)p.at.z - feet.z;
                    if (dx * dx + dz * dz < 300.f * 300.f) continue;
                    target = p;
                    found = true;
                    break;
                }
        check(found, "место вдали нашлось");
        if (found) {
            quests::Quest q;
            q.tmpl.type = quests::QuestType::Explore;
            q.tmpl.targetLocation = target.at + glm::ivec3(3, 0, -2);
            map::Place got{};
            check(map::questPlace(q, SEED, gen, got) && got.kind == target.kind && got.at == target.at,
                  "место задания — то, что стоит у его цели, и предложенное, и взятое");
            quests::Quest none = q;
            none.tmpl.type = quests::QuestType::Collect;
            check(!map::questPlace(none, SEED, gen, got) &&
                      map::questWay(none, nullptr, feet, SEED, gen).empty(),
                  "у «принеси» места нет — и слов о нём тоже");

            map::KnownMap km;
            km.learn(target, map::KNOWN_TOLD);
            const std::string way = map::questWay(q, &km, feet, SEED, gen);
            const glm::vec2 c = map::areaCenter(target);
            const f32 cdx = c.x - feet.x, cdz = c.y - feet.z;
            check(way.find(config::tr(map::placeName(target))) != std::string::npos &&
                      way.find(config::tr(map::compassDir(cdx, cdz))) != std::string::npos &&
                      way.find(config::tr(map::distanceWord(std::sqrt(cdx * cdx + cdz * cdz)))) !=
                          std::string::npos,
                  "слова — название, сторона и даль до середины области");
            check(*map::placeSign(target.kind) &&
                      way.find(config::tr(map::placeSign(target.kind))) != std::string::npos,
                  "и примета, по которой место узнать (content/places.toml)");
            map::Place mark{};
            check(!map::landmarkNear(target, SEED, gen, mark) ||
                      way.find(config::tr(map::placeNear(mark.kind))) != std::string::npos,
                  "ориентир рядом назван, если он есть");
            check(std::none_of(way.begin(), way.end(), [](char ch) { return ch >= '0' && ch <= '9'; }),
                  "ни одной цифры: координат нет");
            for (u8 k = 0; k < (u8)map::PlaceKind::Count; ++k)
                check(*map::placeNear((map::PlaceKind)k) && *map::placeSign((map::PlaceKind)k),
                      "у каждого вида места — «рядом с …» и примета");

            // Не видел: направление — к середине области; в области — нет.
            check(map::headingPoint(target, &km) == c, "не видел — идти к середине области");
            const glm::vec3 inArea{ c.x + 5.f, feet.y, c.y - 5.f };
            check(!*map::placeHeading(target, &km, inArea), "в области сторона не называется");
            // Увидел — к самому месту; у него — «вы здесь».
            km.learn(target, map::KNOWN_SEEN);
            const glm::vec2 at{ (f32)target.at.x + 0.5f, (f32)target.at.z + 0.5f };
            check(map::headingPoint(target, &km) == at, "увидел — к самому месту");
            const glm::vec3 east{ at.x + 100.f, feet.y, at.y };
            check(std::string(map::placeHeading(target, &km, east)) == map::compassDir(-100.f, 0.f),
                  "стоя восточнее, — «к западу»");
            check(!*map::placeHeading(target, &km, glm::vec3(at.x + 2.f, feet.y, at.y)),
                  "у самого места сторона не называется");
        }
    }

    // ---- 4в. Житель рассказывает о месте поблизости (шаг 11) ----
    //
    // «Что тут поблизости?» — у всякого жителя деревни. Ответ — ближайшее
    // место, которого участник не знает и не видит отсюда; оно — на карте
    // областью, со слов жителя. Ещё раз — следующее: рассказанное не
    // повторяется. Тайников среди мест нет вовсе (placesIn).
    {
        ecs::Registry r4;
        const ecs::Entity pl = r4.create();
        r4.add(pl, ecs::Transform{ feet });
        r4.add(pl, npc::ActiveDialogue{});
        r4.add(pl, factions::Reputation{});
        const ecs::Entity guy = r4.create();
        r4.add(guy, ecs::Transform{ feet });
        npc::NpcTag tag;
        tag.id = npc::NPC_VILLAGER;
        tag.home = 1;
        r4.add(guy, tag);
        const bool started = npc::startDialogue(r4, wd, (u32)pl, (u32)guy,
                                                npc::npcRegistry().get(npc::NPC_VILLAGER).dialogueRoot);
        auto* dlg = r4.get<npc::ActiveDialogue>(pl);
        npc::DialogueChoice ask{};
        bool hasAsk = false;
        if (started && dlg)
            if (const auto* root = dlg->findNode(dlg->currentNodeId))
                for (const npc::DialogueChoice& c : root->choices)
                    if (c.action == npc::DialogueAction::AskAround) { ask = c; hasAsk = true; }
        check(hasAsk, "у жителя деревни — «Что тут поблизости?»");
        const glm::ivec3 here{ (i32)feet.x, (i32)feet.y, (i32)feet.z };
        map::Place expect{};
        const bool any = map::nearestUntold(nullptr, SEED, gen, here, expect);
        check(any, "поблизости есть о чём рассказать");
        if (hasAsk && any && dlg) {
            npc::applyChoice(r4, wd, *dlg, ask);
            const map::KnownMap* km = r4.get<map::KnownMap>(pl);
            const map::KnownPlace* k = km ? km->find(expect) : nullptr;
            check(dlg->currentNodeId == npc::TALE_NODE && k && k->how == map::KNOWN_HEARD &&
                      k->toldBy == npc::NPC_VILLAGER && k->areaOnly(),
                  "житель назвал ближайшее неизвестное место — на карте областью, со слов жителя");
            const npc::DialogueNode* tale = dlg->findNode(npc::TALE_NODE);
            check(tale && tale->text.find(config::tr(map::placeName(expect))) != std::string::npos,
                  "в рассказе — что за место");
            const f32 dx = (f32)(expect.at.x - here.x), dz = (f32)(expect.at.z - here.z);
            check(dx * dx + dz * dz > (f32)(map::DISCOVER_RADIUS * map::DISCOVER_RADIUS) &&
                      dx * dx + dz * dz <= (f32)(map::TALE_RADIUS * map::TALE_RADIUS),
                  "рассказ — не о том, что видно отсюда, и не о дальнем крае мира");
            map::Place next{};
            const bool more = map::nearestUntold(km, SEED, gen, here, next);
            npc::DialogueChoice again{};
            bool hasAgain = false;
            if (tale)
                for (const npc::DialogueChoice& c : tale->choices)
                    if (c.action == npc::DialogueAction::AskAround) { again = c; hasAgain = true; }
            check(hasAgain, "после рассказа — «А ещё что-нибудь?»");
            if (hasAgain) npc::applyChoice(r4, wd, *dlg, again);
            km = r4.get<map::KnownMap>(pl);
            check(!more || (km && km->find(next) && !(next.kind == expect.kind && next.at == expect.at) &&
                            km->places.size() == 2),
                  "ещё раз — следующее место; рассказанное не повторяется");
        }
    }

    // ---- 5. Под землёй карта не открывается ----
    {
        ecs::Registry r2;
        const ecs::Entity p2 = r2.create();
        const glm::vec3 deep{ feet.x, 4.f, feet.z };
        // Точка у коренной породы под колодцем — под землёй всегда; не
        // так — проверка ниже не говорила бы ничего, и молча.
        check(wd.underground(deep), "точка в глубине под колодцем — под землёй");
        if (wd.underground(deep)) {
            map::explore(r2, p2, wd, deep);
            const auto* k2 = r2.get<map::KnownMap>(p2);
            check(k2 && k2->tiles.empty(), "в глубине под землёй земля на карте не открывается");
        }
    }

    // ---- 6. Сохранение ----
    {
        // Рассказанное жителем — с тем, кто рассказал.
        reg.get<map::KnownMap>(pe)->learn(map::Place{ map::PlaceKind::Castle, 0, { -900, 70, 400 } },
                                          map::KNOWN_HEARD, npc::NPC_GUARD);
        const map::KnownMap& src = *reg.get<map::KnownMap>(pe);
        save::ByteWriter w;
        map::write(w, src);
        save::ByteReader r(w.data());
        map::KnownMap back;
        bool same = map::read(r, back) && back.places.size() == src.places.size() &&
                    back.tiles.size() == src.tiles.size();
        for (usize i = 0; same && i < src.places.size(); ++i)
            same = back.places[i].place.kind == src.places[i].place.kind &&
                   back.places[i].place.at == src.places[i].place.at &&
                   back.places[i].how == src.places[i].how &&
                   back.places[i].toldBy == src.places[i].toldBy;
        for (const auto& [key, t] : src.tiles) {
            const auto it = back.tiles.find(key);
            same = same && it != back.tiles.end() && it->second == t;
        }
        check(same, "карта переживает сохранение: места, способ узнать, кто рассказал и каждая ячейка");
        // Рамка исследованного (предел карты крупно) — та же после
        // чтения, хоть и не пишется; и в ней — каждая открытая ячейка.
        bool framed = src.bounds.any && back.bounds.any &&
                      back.bounds.cx0 == src.bounds.cx0 && back.bounds.cz0 == src.bounds.cz0 &&
                      back.bounds.cx1 == src.bounds.cx1 && back.bounds.cz1 == src.bounds.cz1;
        for (i32 cz = src.bounds.cz0 - 2; framed && cz <= src.bounds.cz1 + 2; ++cz)
            for (i32 cx = src.bounds.cx0 - 2; cx <= src.bounds.cx1 + 2; ++cx) {
                const bool in = cx >= src.bounds.cx0 && cx <= src.bounds.cx1 &&
                                cz >= src.bounds.cz0 && cz <= src.bounds.cz1;
                if (src.cell(cx, cz) && !in) framed = false;
            }
        check(framed, "рамка исследованного обнимает каждую открытую ячейку и переживает сохранение");
        // Серии — короче сырых ячеек: неоткрытое идёт длинными кусками.
        char m[160];
        std::snprintf(m, sizeof(m), "плиток %zu — %zu байт (сырых было бы %zu)",
                      src.tiles.size(), w.data().size(),
                      src.tiles.size() * (usize)map::TILE_LEN * 2u);
        check(w.data().size() < src.tiles.size() * (usize)map::TILE_LEN * 2u + 64u, m);
        // Обрезанный файл не читается молча.
        std::vector<u8> cut(w.data().begin(), w.data().end() - 3);
        save::ByteReader rc(cut);
        map::KnownMap bad;
        check(!map::read(rc, bad), "обрезанная карта — ошибка чтения");
        // Плитка дальше настоящей карты — из подобранного файла: не
        // читается (ячейка и рамка на экране карты считались бы
        // переполнением знакового). Край допустимого — читается.
        auto oneTile = [](i32 tx, i32 tz) {
            save::ByteWriter bw;
            bw.varU32(0);                       // мест нет
            bw.varU32(1);                       // одна плитка
            bw.writeI32(tx);
            bw.writeI32(tz);
            bw.varU32((u32)map::TILE_LEN);      // одна серия на всю плитку
            bw.writeU16(1);
            bw.varU32(0);                       // своих меток нет (3.3.11)
            bw.varU32(0);
            save::ByteReader br(bw.data());
            map::KnownMap km;
            return map::read(br, km);
        };
        check(!oneTile(INT32_MAX, 0) && !oneTile(0, INT32_MIN) && !oneTile(map::TILE_MAX + 1, 0) &&
                  !oneTile(0, map::TILE_MIN - 1) && oneTile(map::TILE_MAX, map::TILE_MIN) && oneTile(-1, 2),
              "плитка карты за пределом настоящей карты — ошибка чтения, край — читается");
    }

    // ---- 7. Свои метки (3.3.11): номера, удаление, сохранение ----
    {
        map::KnownMap km;
        u32 n0 = 9, n1 = 9, n2 = 9, n3 = 9;
        const bool made = km.addMarker({ 10, -20 }, "", 0, &n0) &&
                          km.addMarker({ 300, 40 }, "  Шахта  ", 3, &n1) &&
                          km.addMarker({ -5, 7 }, "Брод", 6, &n2);
        check(made && n0 == 0 && n1 == 1 && n2 == 2, "номера меток — по порядку созданных, с нуля");
        check(km.marker(1) && km.marker(1)->name == "Шахта", "название — без пробелов по краям");
        km.removeMarker(1);
        const bool after = km.addMarker({ 1, 1 }, "", 0, &n3);
        check(after && n3 == 3 && !km.marker(1) && km.marker(2) && km.markers.size() == 3,
              "удаление номеров не сдвигает: следующая — номер 3, номер 2 на месте");
        check(!km.addMarker({ 0, 0 }, "", (u8)map::MARKER_COLORS) && !km.editMarker(0, "x", (u8)map::MARKER_COLORS) &&
                  !km.editMarker(77, "x", 1) && !km.addMarker({ map::MARKER_COORD_MAX + 1, 0 }, "", 0),
              "цвет вне палитры, чужой номер и место за картой — отказ");
        check(km.editMarker(2, "Старый брод", 5) && km.marker(2)->name == "Старый брод" && km.marker(2)->color == 5,
              "правка меняет название и цвет");
        // Длинное название обрезается по символу, а не по байту.
        km.editMarker(0, "Ооооооооооооооооооооооочень длинное", 0);
        const std::string& cut = km.marker(0)->name;
        check(cut.size() <= map::MARKER_NAME_MAX && cut.size() % 2 == 0 && map::cleanMarkerName(cut) == cut,
              "длинное название — в пределах, по границе символа");
        {
            map::KnownMap many;
            u32 ok = 0;
            for (u32 i = 0; i < map::MARKERS_MAX + 5; ++i) ok += many.addMarker({ (i32)i, 0 }, "", 0) ? 1u : 0u;
            check(ok == map::MARKERS_MAX, "меток не больше предела");
        }
        save::ByteWriter w;
        map::write(w, km);
        save::ByteReader r(w.data());
        map::KnownMap back;
        bool same = map::read(r, back) && back.nextMarker == km.nextMarker && back.markers.size() == km.markers.size();
        for (usize i = 0; same && i < km.markers.size(); ++i)
            same = back.markers[i].number == km.markers[i].number && back.markers[i].name == km.markers[i].name &&
                   back.markers[i].color == km.markers[i].color && back.markers[i].at == km.markers[i].at;
        check(same, "метки переживают сохранение: номера, следующий номер, названия, цвета, места");
        // Подобранный файл: цвет вне палитры, номер не меньше следующего,
        // номера не по возрастанию — ошибка чтения.
        auto withMarkers = [](u32 next, std::initializer_list<std::pair<u32, u8>> ms, i32 x = 0) {
            save::ByteWriter bw;
            bw.varU32(0);
            bw.varU32(0);
            bw.varU32(next);
            bw.varU32((u32)ms.size());
            for (const auto& [num, col] : ms) {
                bw.varU32(num);
                bw.str("");
                bw.writeU8(col);
                bw.writeI32(x);
                bw.writeI32(0);
            }
            save::ByteReader br(bw.data());
            map::KnownMap out;
            return map::read(br, out);
        };
        check(withMarkers(3, { { 0, 0 }, { 2, 7 } }) && !withMarkers(3, { { 0, (u8)map::MARKER_COLORS } }) &&
                  !withMarkers(2, { { 2, 0 } }) && !withMarkers(5, { { 3, 0 }, { 1, 0 } }),
              "метки из подобранного файла — ошибка чтения, свои — читаются");
        // Самое отрицательное i32: модуль его не определён, и проверка
        // через std::abs его пропускала (находка проверяющего).
        check(!withMarkers(1, { { 0, 0 } }, INT32_MIN) && !withMarkers(1, { { 0, 0 } }, -map::MARKER_COORD_MAX - 1) &&
                  withMarkers(1, { { 0, 0 } }, -map::MARKER_COORD_MAX) &&
                  !km.addMarker({ INT32_MIN, 0 }, "", 0) && !km.addMarker({ 0, INT32_MIN }, "", 0),
              "место за картой с отрицательной стороны — отказ и в файле, и в команде");
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Места построек по земле (решение автора 22 октября 2026; аудит
// связности, §3.2): руина и алтарь — на суше, а суша — и не в воде
// гидросети (озеро, русло выше моря), не только выше моря; утварь двора
// — не на дорожке от двери.
// ------------------------------------------------------------
void testPlacesStandOnLand() {
    group("постройки по земле: руина и алтарь не в озере и не в русле, утварь не на дорожке");
    world::blocks();
    constexpr u64 SEED = 0xC0FFEEull;
    world::TerrainGenerator gen(SEED);
    const auto& hydro = gen.hydrology();
    constexpr i32 SEA = world::TerrainGenerator::SEA_LEVEL;

    // Вода гидросети выше моря: на ней — ни руины, ни алтаря.
    u32 wet = 0, wetRuin = 0, wetAltar = 0;
    for (i32 r = 0; r <= 300 && wet < 24; ++r)
        for (i32 dz = -r; dz <= r && wet < 24; ++dz)
            for (i32 dx = -r; dx <= r && wet < 24; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                const i32 x = dx * 16, z = dz * 16;
                const i32 g = gen.naturalSurfaceHeight(x, z);
                if (g < SEA + 2 || hydro.column(x, z, g).waterTop < 0) continue;
                ++wet;
                wetRuin  += world::ruinGroundFits(gen, x, z) ? 1u : 0u;
                wetAltar += world::altarGroundFits(gen, x, z) ? 1u : 0u;
            }
    char m[200];
    std::snprintf(m, sizeof(m), "вода гидросети выше моря: точек %u, руина встала бы на %u, алтарь — на %u",
                  wet, wetRuin, wetAltar);
    check(wet >= 8 && wetRuin == 0 && wetAltar == 0, m);

    // Вставшие руины — на суше: середина не в воде.
    u32 ruins = 0, dryRuins = 0;
    for (i32 sz = -10; sz <= 10; ++sz)
        for (i32 sx = -10; sx <= 10; ++sx) {
            const world::RuinSite rs = world::ruinAt(sx, sz, SEED, &gen);
            if (!rs.exists) continue;
            ++ruins;
            const i32 g = gen.naturalSurfaceHeight(rs.center.x, rs.center.z);
            if (g >= SEA + 2 && hydro.column(rs.center.x, rs.center.z, g).waterTop < 0) ++dryRuins;
        }
    std::snprintf(m, sizeof(m), "руин в 21×21 ячейках: %u, на суше %u", ruins, dryRuins);
    check(ruins > 0 && dryRuins == ruins, m);

    // Долина, которую река срезала ниже природной земли (WSTR-001): не
    // суша для строения, хоть воды в ней и нет. Прежде строение вставало
    // на прежнюю высоту над врезкой — стены висели над склоном.
    u32 valley = 0, valleyRuin = 0, valleyAltar = 0, valleyTower = 0;
    for (i32 r = 0; r <= 300 && valley < 24; ++r)
        for (i32 dz = -r; dz <= r && valley < 24; ++dz)
            for (i32 dx = -r; dx <= r && valley < 24; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                const i32 x = dx * 16, z = dz * 16;
                const i32 g = gen.naturalSurfaceHeight(x, z);
                if (g < SEA + 2) continue;
                const auto w = hydro.column(x, z, g);
                if (w.waterTop >= 0 || w.surface >= g - 1) continue;
                ++valley;
                valleyRuin  += world::ruinGroundFits(gen, x, z) ? 1u : 0u;
                valleyAltar += world::altarGroundFits(gen, x, z) ? 1u : 0u;
                valleyTower += world::watchtowerGroundFits(gen, x, z) ? 1u : 0u;
            }
    std::snprintf(m, sizeof(m), "долина без воды: точек %u, руина встала бы на %u, алтарь — на %u, башня — на %u",
                  valley, valleyRuin, valleyAltar, valleyTower);
    check(valley >= 8 && valleyRuin == 0 && valleyAltar == 0 && valleyTower == 0, m);

    // Строения вне деревень трёх зёрен: под серединой и углами земля
    // после рек — та же, что у плана (высота до рек, не дальше блока), и
    // сухая. Земля после рек — тот же точечный ответ, что у генерации
    // (FeatureContext::groundAt).
    {
        u32 stood = 0, off = 0;
        char where[96] = "";
        constexpr i32 WALL_R = 4;   // полуширина башни и сторожки (dungeon::WALL_R, features.cpp)
        for (const u64 seed : { SEED, u64{ 0x5EED1 }, u64{ 0x1234ABCD } }) {
            world::TerrainGenerator g2(seed);
            auto fits = [&](const char* what, i32 x, i32 z, i32 reach) {
                static const i32 C[5][2] = { { 0, 0 }, { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 } };
                for (const auto& q : C) {
                    const i32 px = x + q[0] * reach, pz = z + q[1] * reach;
                    const auto col = g2.column(px, pz);
                    const auto w = g2.hydrology().column(px, pz, col.surface);
                    const i32 after = w.kind == world::hydro::ColumnWater::None ? col.surface : w.surface;
                    if (col.lavaTop > 0) continue;
                    if (w.waterTop >= 0 || std::abs(after - col.surface) > 1) {
                        if (off++ == 0)
                            std::snprintf(where, sizeof(where), "%s у (%d, %d), зерно %llx", what, px, pz,
                                          (unsigned long long)seed);
                        return;
                    }
                }
                ++stood;
            };
            for (i32 sz = -6; sz <= 6; ++sz)
                for (i32 sx = -6; sx <= 6; ++sx) {
                    if (const auto t = world::watchtowerAt(sx, sz, seed, &g2); t.exists)
                        fits("башня", t.center.x, t.center.z, WALL_R);
                    if (const auto r = world::ruinAt(sx, sz, seed, &g2); r.exists) fits("руина", r.center.x, r.center.z, 7);
                    if (const auto d = world::dungeonAt(sx, sz, seed, g2); d.exists) {
                        const glm::ivec2 door = world::dungeonEntrance(d.center, d.seed);
                        fits("вход подземелья", door.x, door.y, WALL_R);
                    }
                    if (const auto d = world::treeDungeonAt(sx, sz, seed, &g2); d.exists)
                        fits("дерево-подземелье", d.center.x, d.center.z, 7);
                }
        }
        std::snprintf(m, sizeof(m), "строений вне деревень трёх зёрен: на земле после рек %u, над долиной или в воде "
                      "%u%s%s", stood, off, off ? " — первое: " : "", where);
        check(stood > 0 && off == 0, m);
    }

    // Утварь двора — не на дорожке: след каждой вещи.
    using world::YardItem;
    const std::vector<glm::ivec2> walk{ { 2, 0 }, { 0, 4 } };
    check(world::yardOnWalk({ YardItem::Woodpile, 0, 0, true }, 0, 0, walk) &&
          !world::yardOnWalk({ YardItem::Woodpile, 0, 0, true }, 0, 1, walk) &&
          world::yardOnWalk({ YardItem::HitchingRail, 0, 0, false }, 0, 1, walk) &&
          !world::yardOnWalk({ YardItem::Haystack, 0, 0, true }, 3, 0, walk) &&
          world::yardOnWalk({ YardItem::Garden, 0, 0, true }, 0, 2, walk) &&
          world::yardOnWalk({ YardItem::Fence, 0, 0, true }, 0, 0, walk),
          "след утвари на дорожке узнаётся: поленница, коновязь, грядка, забор — да, мимо — нет");
}

// ------------------------------------------------------------
// Места угодий и жителей — на земле после рек (аудит AA-готовности,
// WGEN-002). Высота до рек (reliefHeight) не знает долин: угодье у
// реки висело над долиной, житель появлялся в воздухе и падал на дно,
// а дом и работа оставались точками в воздухе. Теперь — groundHeight,
// а мокрое место сдвигается: угодье — на другую сторону, житель — к
// колодцу.
// ------------------------------------------------------------
void testVillagePlacesOnGround() {
    group("деревня: места угодий и жителей — на земле после рек и не в воде (WGEN-002)");
    world::blocks();
    items::items();
    npc::npcRegistry();
    // Каждое место — не мокрое по генератору; места у врезки реки (земля
    // после рек ниже рельефа больше чем на блок) — ещё и по вокселям: на
    // твёрдом и не в воде. Прежде точка там стояла на высоте до рек — в
    // воздухе над долиной. Деревни — пока таких мест не наберётся.
    u32 points = 0, wet = 0, hanging = 0, cut = 0, villages = 0;
    char first[160] = "";
    for (const u64 seed : { 0x71A6Eull, 0xC0FFEEull, 0x5EED1ull }) {
        world::TerrainGenerator gen(seed);
        slicecheck::Voxels v{ gen, seed, {}, {} };
        u32 here = 0;
        for (i32 r = 0; r <= 8 && here < 40 && (here < 6 || cut < 3); ++r)
            for (i32 sz = -r; sz <= r && here < 40 && (here < 6 || cut < 3); ++sz)
                for (i32 sx = -r; sx <= r && here < 40 && (here < 6 || cut < 3); ++sx) {
                    if (std::max(std::abs(sx), std::abs(sz)) != r) continue;
                    settlement::Settlement s;
                    if (!settlement::baseline(gen, sx, sz, seed, s)) continue;
                    ++here;
                    auto probe = [&](const glm::vec3& p, const char* what) {
                        ++points;
                        const i32 x = (i32)std::floor(p.x), y = (i32)std::floor(p.y), z = (i32)std::floor(p.z);
                        bool w = false;
                        const i32 g = gen.groundHeight(x, z, &w);
                        bool bad = w || y != g;
                        bool air = false;
                        if (gen.reliefHeight(x, z) - g > 1) {
                            ++cut;
                            bad = bad || v.at(x, y, z) == world::WATER;
                            air = !bad && !v.solid(x, y - 1, z);
                        }
                        wet += bad ? 1u : 0u;
                        hanging += air ? 1u : 0u;
                        if ((bad || air) && !first[0])
                            std::snprintf(first, sizeof(first), " — первое: %s у (%d, %d, %d), зерно %llx, %s", what,
                                          x, y, z, (unsigned long long)seed, bad ? "мокро" : "под ногами пусто");
                    };
                    for (const settlement::Site& st : s.sites) probe(st.at, "угодье");
                    for (const settlement::Resident& rs : s.residents) probe(rs.home, "житель");
                }
        villages += here;
    }
    char m[320];
    std::snprintf(m, sizeof(m), "деревень %u, мест %u (у врезки реки %u): мокрых %u, над пустотой %u%s",
                  villages, points, cut, wet, hanging, first);
    check(villages >= 12 && points > 100 && cut > 0 && wet == 0 && hanging == 0, m);
}

// ------------------------------------------------------------
// Вода не стоит стенкой в пещеру (аудит AA-готовности, WGEN-004).
// Пещеры выгрызены раньше воды: зал под сушей у моря и ход, вышедший к
// руслу, оставляли рядом с водой пустоту — вода стояла вертикальной
// стенкой и не текла никогда. Прежняя проверка смотрела только уровень
// зеркала, пустоту над твёрдым и свой чанк — ровно то, что чинила
// заделка. Здесь — каждая клетка воды у берегов и рек, на всех высотах
// и через шов чанка: сбоку от неё нет пустоты ниже земли соседа.
// ------------------------------------------------------------
void testWaterNoWallsIntoCaves() {
    group("вода не стоит стенкой в пещеру: у моря и у рек, на всех высотах и через шов (WGEN-004)");
    world::blocks();
    constexpr i32 SEA = world::TerrainGenerator::SEA_LEVEL;
    u32 coastChunks = 0, riverChunks = 0, faces = 0, walls = 0;
    char first[160] = "";
    for (const u64 seed : { 0xC0FFEEull, 0x5EED1ull, 0x71A6Eull }) {
        world::TerrainGenerator gen(seed);
        slicecheck::Voxels v{ gen, seed, {}, {} };
        u32 coast = 0, river = 0;
        for (i32 r = 0; r <= 48 && (coast < 16 || river < 16); ++r)
            for (i32 cz = -r; cz <= r && (coast < 16 || river < 16); ++cz)
                for (i32 cx = -r; cx <= r && (coast < 16 || river < 16); ++cx) {
                    if (std::max(std::abs(cx), std::abs(cz)) != r || ((cx + cz) & 3) != 0) continue;
                    // Чанк у берега моря или у реки — по колонкам в узлах
                    // через 8 блоков.
                    bool land = false, sea = false, wet = false;
                    for (i32 a = 0; a < 32; a += 8)
                        for (i32 b = 0; b < 32; b += 8) {
                            const i32 x = cx * 32 + a, z = cz * 32 + b;
                            const i32 s = gen.reliefHeight(x, z);
                            (s <= SEA ? sea : land) = true;
                            if (s > SEA && gen.hydrology().column(x, z, s).waterTop >= 0) wet = true;
                        }
                    const bool isCoast = land && sea && coast < 16;
                    const bool isRiver = !isCoast && wet && river < 16;
                    if (!isCoast && !isRiver) continue;
                    (isCoast ? coast : river) += 1;
                    v.at(cx * 32, 1, cz * 32);   // чанк построен
                    const world::Chunk& ch = *v.chunks[{ cx, cz }];
                    for (i32 x = 0; x < 32; ++x)
                        for (i32 z = 0; z < 32; ++z) {
                            const i32 wx = cx * 32 + x, wz = cz * 32 + z;
                            for (i32 y = 2; y < world::CHUNK_SIZE_Y - 2; ++y) {
                                if (ch.at(x, y, z) != world::WATER) continue;
                                static const i32 D[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
                                for (const auto& d : D) {
                                    const i32 nx = wx + d[0], nz = wz + d[1];
                                    if (v.at(nx, y, nz) != world::AIR) continue;
                                    ++faces;
                                    if (y >= gen.groundHeight(nx, nz)) continue;   // над землёй — уступ, не пещера
                                    if (walls++ == 0)
                                        std::snprintf(first, sizeof(first), " — первая: (%d, %d, %d) у (%d, %d), зерно %llx",
                                                      wx, y, wz, nx, nz, (unsigned long long)seed);
                                }
                            }
                        }
                }
        coastChunks += coast;
        riverChunks += river;
    }
    char m[320];
    std::snprintf(m, sizeof(m), "чанков у моря %u, у рек %u: граней воды у пустоты %u, из них в пещеру %u%s",
                  coastChunks, riverChunks, faces, walls, first);
    check(coastChunks >= 24 && riverChunks >= 24 && walls == 0, m);
}

// ------------------------------------------------------------
// Лёд в тундре (решение автора 22 октября 2026; аудит связности, §4):
// реки и озёра тундры сверху замерзают — по полю таблицы биомов
// (BiomeDef::waterTop), а не по имени биома в гидросети; у прочих
// биомов вода открыта, у вулкана тоже. Моря в тундре не бывает: ниже
// уровня моря биом — океан.
// ------------------------------------------------------------
void testTundraWaterFreezes() {
    group("лёд в тундре: реки и озёра сверху замерзают, у прочих — открыты");
    world::blocks();
    constexpr u64 SEED = 0xC0FFEEull;
    world::TerrainGenerator gen(SEED);
    slicecheck::Voxels v{ gen, SEED, {}, {} };
    const auto& hydro = gen.hydrology();

    bool table = gen.field().waterFreezes(world::Tundra);
    for (u32 b = 0; b < world::BIOME_COUNT; ++b)
        if (b != world::Tundra && gen.field().waterFreezes((world::BiomeId)b)) table = false;
    check(table, "замерзает только тундра; у вулкана — вода, а не лава");

    // Вода гидросети: в тундре и вне её — ближайшая к началу по спирали
    // шагом в 16 блоков, до шести тысяч блоков.
    glm::ivec3 cold{ 0, -1, 0 }, open{ 0, -1, 0 };
    for (i32 r = 0; r <= 375 && (cold.y < 0 || open.y < 0); ++r)
        for (i32 dz = -r; dz <= r; ++dz)
            for (i32 dx = -r; dx <= r; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                const i32 x = dx * 16, z = dz * 16;
                const auto col = gen.naturalColumn(x, z);
                const bool tundra = col.climate.biome == world::Tundra;
                if (col.surface <= world::TerrainGenerator::SEA_LEVEL || (tundra ? cold.y : open.y) >= 0)
                    continue;
                const auto w = hydro.column(x, z, col.surface);
                if (w.waterTop < 0) continue;
                (tundra ? cold : open) = { x, w.waterTop, z };
            }
    char m[200];
    std::snprintf(m, sizeof(m), "вода тундры — (%d, %d), открытая — (%d, %d)",
                  cold.x, cold.z, open.x, open.z);
    check(cold.y >= 0 && open.y >= 0, m);
    if (cold.y >= 0) {
        const auto col = gen.naturalColumn(cold.x, cold.z);
        const auto w = hydro.column(cold.x, cold.z, col.surface);
        const u16 top = v.at(cold.x, cold.y, cold.z);
        std::snprintf(m, sizeof(m), "в тундре вода сверху — лёд (%u), гидросеть: замёрзла — %s",
                      (unsigned)top, w.frozen ? "да" : "нет");
        check(w.frozen && top == world::ICE, m);
    }
    if (open.y >= 0) {
        const auto col = gen.naturalColumn(open.x, open.z);
        const auto w = hydro.column(open.x, open.z, col.surface);
        check(!w.frozen, "вне тундры река или озеро не замерзает");
    }
}

// ------------------------------------------------------------
// Руда по биому и глубине (решение автора 22 октября 2026; аудит
// связности, §3.1): жила — по глубине под землёй, а не по высоте мира
// (в горах руда есть и в склонах выше 80-го блока); вид и густота — по
// биому одной таблицей с заданиями (world::oreProfile, oreCommonIn);
// руды меньше прежнего — «одной жилы хватает на всё».
// ------------------------------------------------------------
void testOreByBiomeAndDepth() {
    group("руда: по биому и глубине, реже прежнего; задания — по той же таблице");
    world::blocks();
    constexpr u64 SEED = 0xC0FFEEull;
    world::TerrainGenerator gen(SEED);
    slicecheck::Voxels v{ gen, SEED, {}, {} };

    // Место биома: квадрат 64x64, весь в одном биоме (по углам и
    // середине) и не ниже minTop посередине — ближайший к началу по
    // спирали шагом в 64 блока.
    auto findBiome = [&](world::BiomeId b, glm::ivec2& out, i32 minTop = 0) {
        for (i32 r = 0; r <= 64; ++r)
            for (i32 dz = -r; dz <= r; ++dz)
                for (i32 dx = -r; dx <= r; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                    const i32 x = dx * 64, z = dz * 64;
                    bool all = true;
                    for (const glm::ivec2 o : { glm::ivec2(0), glm::ivec2(63, 0), glm::ivec2(0, 63),
                                                glm::ivec2(63, 63), glm::ivec2(32, 32) })
                        all = all && gen.biomeAt(x + o.x, z + o.y) == b;
                    if (all && gen.column(x + 32, z + 32).surface >= minTop) { out = { x, z }; return true; }
                }
        return false;
    };
    struct Count { u32 rock = 0, iron = 0, gold = 0, goldShallow = 0, high = 0; };
    auto scan = [&](glm::ivec2 at) {
        Count c;
        for (i32 x = at.x; x < at.x + 64; ++x)
            for (i32 z = at.y; z < at.y + 64; ++z) {
                const i32 s = gen.column(x, z).surface;
                for (i32 y = 2; y < s - 3 && y < world::CHUNK_SIZE_Y; ++y) {
                    const u16 b = v.at(x, y, z);
                    if (b != world::STONE && b != world::IRON_ORE && b != world::GOLD_ORE) continue;
                    ++c.rock;
                    if (b == world::STONE) continue;
                    c.iron += b == world::IRON_ORE ? 1u : 0u;
                    c.gold += b == world::GOLD_ORE ? 1u : 0u;
                    c.high += y > 80 ? 1u : 0u;
                    // Середина жилы с золотом — не мельче ORE_DEEP, радиус
                    // не больше двух блоков.
                    c.goldShallow += b == world::GOLD_ORE && s - y < world::ORE_DEEP - 3 ? 1u : 0u;
                }
            }
        return c;
    };
    char m[220];
    auto share = [](const Count& c) { return c.rock ? (f64)(c.iron + c.gold) / (f64)c.rock : 0.0; };

    glm::ivec2 mt{}, pl{}, sw{};
    const bool hasMt = findBiome(world::Mountains, mt, 110);
    const bool hasPl = findBiome(world::Plains, pl) || findBiome(world::Forest, pl);
    const bool hasSw = findBiome(world::Swamp, sw);
    check(hasMt && hasPl, "горы выше 110-го блока и равнина (лес) нашлись");
    if (hasMt) {
        const Count c = scan(mt);
        std::snprintf(m, sizeof(m), "горы: руды выше 80-го блока %u, золота %u, железа %u, доля %.2f%%",
                      c.high, c.gold, c.iron, share(c) * 100.0);
        check(c.high > 0 && c.gold > 0 && c.iron > 0 && share(c) < 0.04, m);
    }
    Count plain{};
    if (hasPl) {
        plain = scan(pl);
        std::snprintf(m, sizeof(m), "равнина: железа %u, золота у поверхности %u, доля %.2f%% (было около 6%%)",
                      plain.iron, plain.goldShallow, share(plain) * 100.0);
        check(plain.iron > 0 && plain.goldShallow == 0 && share(plain) < 0.03, m);
    }
    if (hasSw && hasPl) {
        const Count c = scan(sw);
        std::snprintf(m, sizeof(m), "болото беднее равнины: %.2f%% против %.2f%%", share(c) * 100.0,
                      share(plain) * 100.0);
        check(share(c) < share(plain), m);
    }

    // Задания просят ту руду, что здесь правда лежит: золото — в горах,
    // пустыне и у вулкана, не на равнине и в болоте.
    check(world::oreCommonIn(world::Mountains, world::GOLD_ORE) &&
              world::oreCommonIn(world::Desert, world::GOLD_ORE) &&
              world::oreCommonIn(world::Plains, world::IRON_ORE) &&
              !world::oreCommonIn(world::Plains, world::GOLD_ORE) &&
              !world::oreCommonIn(world::Swamp, world::IRON_ORE),
          "руда заданий — по таблице генератора");
}
// ------------------------------------------------------------
// Подгрузка: меш чанка — как построенный заново со всеми соседями
// ------------------------------------------------------------
//
// Угол чанка читает соседа по диагонали (ChunkNeighbors::nxnz): там
// затенение углов, небо на стыке и толща воды. Задача генерации
// перестраивает соседа по диагонали, только когда оба общих соседа по
// сторонам уже есть, — иначе угол перестроит появление недостающего.
// Проверка: после подгрузки меш каждого чанка с полным окружением
// совпадает с мешем, построенным заново, — ни один угол не устарел.
void testStreamedMeshesMatchFresh() {
    group("подгрузка: меш чанка со всеми соседями — как построенный заново");
    world::blocks();
    // Свой планировщик — свой и останов, после мира: проверка задач,
    // переживших мир, ждёт его остановленным.
    const bool ownJobs = !jobs::gJobs.running();
    if (ownJobs) jobs::gJobs.start(4);
    const bool wasDepth = world::meshWaterDepth();
    world::setMeshWaterDepth(true);
    {
        world::ChunkManager mgr(0x9E3779B9ULL, 6);
        u64 taken = 0;
        int idle = 0;
        for (int spin = 0; spin < 60000 * SLOW_BUILD && idle < (taken == 0 ? 5000 : 400) * SLOW_BUILD; ++spin) {
            mgr.update({ 0.f, 70.f, 0.f });
            const auto batch = mgr.pollMeshesReady();
            if (batch.empty()) {
                ++idle;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
            idle = 0;
            taken += batch.size();
        }
        for (int w = 0; w < 20000 * SLOW_BUILD && mgr.pendingJobs() > 0; ++w) {
            mgr.pollMeshesReady();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        mgr.pollMeshesReady();

        u32 full = 0, same = 0;
        for (i32 cz = -8; cz <= 8; ++cz)
            for (i32 cx = -8; cx <= 8; ++cx) {
                const auto c = mgr.findChunk(cx, cz);
                if (!c || !c->generated.load() || !c->mesh.built) continue;
                std::shared_ptr<world::Chunk> n[3][3];
                bool all = true;
                for (i32 dz = -1; dz <= 1; ++dz)
                    for (i32 dx = -1; dx <= 1; ++dx) {
                        n[dz + 1][dx + 1] = mgr.findChunk(cx + dx, cz + dz);
                        all = all && n[dz + 1][dx + 1] && n[dz + 1][dx + 1]->generated.load();
                    }
                if (!all) continue;
                ++full;
                world::ChunkNeighbors nb;
                nb.nx = n[1][0].get(); nb.px = n[1][2].get(); nb.nz = n[0][1].get(); nb.pz = n[2][1].get();
                nb.nxnz = n[0][0].get(); nb.pxnz = n[0][2].get(); nb.nxpz = n[2][0].get(); nb.pxpz = n[2][2].get();
                std::vector<world::Quad> q;
                world::buildGreedyMesh(*c, nb, q);
                // По полям: байты выравнивания у квада не заданы.
                bool eq = q.size() == c->mesh.quads.size();
                for (usize i = 0; eq && i < q.size(); ++i) {
                    const world::Quad &a = q[i], &b = c->mesh.quads[i];
                    eq = a.v0.pos == b.v0.pos && a.v0.block == b.v0.block && a.v0.face == b.v0.face &&
                         a.du == b.du && a.dv == b.dv && a.waterFlow == b.waterFlow &&
                         std::memcmp(a.sky, b.sky, 4) == 0 && std::memcmp(a.ao, b.ao, 4) == 0 &&
                         std::memcmp(a.waterDepth, b.waterDepth, 4) == 0;
                }
                same += eq ? 1u : 0u;
            }
        char m[200];
        std::snprintf(m, sizeof(m), "чанков с полным окружением %u, меш как заново у %u (мешей за подгрузку "
                      "%llu на %zu чанков)", full, same, (unsigned long long)taken, (size_t)mgr.loadedChunks());
        check(full >= 40 && same == full, m);
    }
    world::setMeshWaterDepth(wasDepth);
    if (ownJobs) jobs::gJobs.stop();
}
// ------------------------------------------------------------
// Колодец деревни стоит на земле (замечание автора 23 октября 2026)
// ------------------------------------------------------------
//
// Площадку деревни ровняет колонка рельефа, а река режет землю после
// неё: русло в нескольких блоках от колодца срезало долиной площадь, и
// колодец повис над обрывом (мир 20260920, стартовая деревня). Теперь
// ядро деревни (VILLAGE_CORE) не встаёт ни на воду, ни в долину.
// Проверка — по вокселям: у колодца каждой деревни, и стартовой среза
// тоже, земля площади на уровне площадки, под стенками колодца — не
// пустота.
void testVillageWellOnGround() {
    group("колодец деревни стоит на земле: площадь у колодца на уровне площадки");
    world::blocks();
    u32 villages = 0, flat = 0, held = 0, starts = 0, startOk = 0;
    i32 worstDrop = 0;
    for (u64 seed : { 20260920ull, 0x71A6Eull, 12648430ull, 4242ull }) {
        world::TerrainGenerator gen(seed);
        slicecheck::Voxels vx{ gen, seed, {}, {} };
        auto groundTop = [&](i32 x, i32 z, i32 from) {
            for (i32 y = from + 12; y >= from - 16; --y)
                if (vx.solid(x, y, z)) return y;
            return from - 17;
        };
        for (i32 sz = -2; sz <= 2; ++sz)
            for (i32 sx = -2; sx <= 2; ++sx) {
                const world::VillageSite v = world::villageAt(sx, sz, seed, &gen);
                if (!v.exists) continue;
                ++villages;
                const bool start = sx == 0 && sz == 0;
                starts += start ? 1u : 0u;
                // Площадь: кольцо в 4–6 блоках от колодца.
                i32 drop = 0;
                for (const glm::ivec2 d : { glm::ivec2(5, 0), glm::ivec2(-5, 0), glm::ivec2(0, 5), glm::ivec2(0, -5),
                                            glm::ivec2(4, 4), glm::ivec2(-4, 4), glm::ivec2(4, -4), glm::ivec2(-4, -4) })
                    drop = std::max(drop, std::abs(groundTop(v.center.x + d.x, v.center.z + d.y, v.center.y) -
                                                   (v.center.y - 1)));
                worstDrop = std::max(worstDrop, drop);
                if (drop <= 2) ++flat;
                // Под колодцем — земля или его цоколь: весь след сплошной
                // от уровня площадки на три блока вниз.
                bool solidBelow = true;
                for (i32 dz = -2; dz <= 2; ++dz)
                    for (i32 dx = -2; dx <= 2; ++dx) {
                        for (i32 y = v.center.y - 3; y <= v.center.y - 2 + (std::abs(dx) == 2 || std::abs(dz) == 2); ++y)
                            solidBelow = solidBelow && vx.solid(v.center.x + dx, y, v.center.z + dz);
                    }
                if (solidBelow) ++held;
                if (start && drop <= 2 && solidBelow) ++startOk;
            }
    }
    char m[240];
    std::snprintf(m, sizeof(m), "деревень %u: площадь у колодца ровная у %u (худший отход %d), под стенками "
                  "колодца земля у %u; стартовых %u, в порядке %u", villages, flat, worstDrop, held, starts, startOk);
    check(villages >= 8 && flat == villages && held == villages && startOk == starts, m);
}
