// ============================================================
// tools/hostcheck/tests_render.cpp — проверки Galdhold,
// отрисовка: освещение, небо, кадр, проходы, модели, шейдеры.
//
// Общее — tests_common.h, порядок запуска — tests_main.cpp.
// ============================================================
#include "tests_common.h"

void testGreedyMesh() {
    group("world::buildGreedyMesh");

    world::blocks();   // инициализация реестра блоков

    auto chunk = std::make_unique<world::Chunk>();
    chunk->coord = {0, 0, 0};
    world::ChunkNeighbors nb;
    std::vector<world::Quad> quads;

    // Пустой чанк — ни одного квада.
    u32 n = world::buildGreedyMesh(*chunk, nb, quads);
    check(n == 0 && quads.empty(), "пустой чанк не даёт геометрии");

    // Плоский слой камня: верх и низ должны слиться в один квад каждый,
    // плюс четыре боковых стенки.
    fillFlat(*chunk, 1, world::STONE);
    n = world::buildGreedyMesh(*chunk, nb, quads);
    check(n > 0, "сплошной слой даёт геометрию");
    // 32x32 верхних граней обязаны схлопнуться в одну. Низ у чанка
    // без соседей дробится: по краю у него «нет свода» над границей,
    // и открытость неба там другая. В настоящем мире соседи есть.
    usize topQuads = 0;
    for (const auto& q : quads) if (q.v0.face == 2) ++topQuads;
    check(topQuads == 1, "верхняя грань слита в один квад");
    check(n < 32, "грани слиты жадно (не по вокселю на грань)");

    f32 area = 0.f;
    for (const auto& q : quads) area += glm::length(q.du) * glm::length(q.dv);
    check(area >= 32.f * 32.f, "верхняя грань покрыта целиком");

    // Одиночный блок: ровно 6 граней.
    auto single = std::make_unique<world::Chunk>();
    single->draft()[world::chunkIndex(5, 5, 5)] = world::STONE;
    n = world::buildGreedyMesh(*single, nb, quads);
    check(n == 6, "у одиночного блока ровно 6 граней");

    // Два соседних блока вдоль X. Внутренние грани отсекаются (10 из 12),
    // а оставшиеся четыре боковые сливаются в квады шириной 2 — итого 6.
    auto pair = std::make_unique<world::Chunk>();
    pair->draft()[world::chunkIndex(5, 5, 5)] = world::STONE;
    pair->draft()[world::chunkIndex(6, 5, 5)] = world::STONE;
    n = world::buildGreedyMesh(*pair, nb, quads);
    check(n == 6, "внутренние грани отсекаются, внешние сливаются");

    int wide = 0;
    f32 pairArea = 0.f;
    for (const auto& q : quads) {
        const f32 w = glm::length(q.du), h = glm::length(q.dv);
        if (w * h > 1.5f) ++wide;
        pairArea += w * h;
    }
    check(wide == 4, "четыре грани слиты на два блока в ширину");
    check(pairArea == 10.f, "суммарная площадь равна 10 граням единичных блоков");

    // Детерминированность: тот же чанк — тот же меш.
    fillFlat(*chunk, 8, world::STONE);
    std::vector<world::Quad> first, again;
    world::buildGreedyMesh(*chunk, nb, first);
    world::buildGreedyMesh(*chunk, nb, again);
    check(!first.empty(), "на сплошном слое геометрия есть");
    check(again.size() == first.size(), "меширование детерминировано");

    // Меш не рождает геометрию в пустоте: ни один квад не уходит
    // выше поверхности, ни один не висит ниже дна, а верх остаётся
    // сплошным.
    auto slab = std::make_unique<world::Chunk>();
    constexpr i32 TOP = 40;
    for (i32 x = 0; x < world::CHUNK_SIZE; ++x)
        for (i32 z = 0; z < world::CHUNK_SIZE; ++z)
            for (i32 y = 0; y < TOP; ++y)
                slab->draft()[world::chunkIndex(x, y, z)] = world::STONE;

    {
        std::vector<world::Quad> lq;
        world::buildGreedyMesh(*slab, nb, lq);

        f32 maxY = 0.f, topArea = 0.f;
        bool inside = true;
        for (const auto& q : lq) {
            const f32 y0 = q.v0.pos.y;
            const f32 y1 = y0 + q.du.y + q.dv.y;
            maxY = std::max(maxY, std::max(y0, y1));
            if (y0 < 0.f || y1 > (f32)world::CHUNK_SIZE_Y) inside = false;
            if (q.v0.face == 2)
                topArea += glm::length(q.du) * glm::length(q.dv);
        }
        check(inside, "геометрия не выходит за чанк");
        check(maxY <= (f32)TOP, "ничего не висит выше поверхности");
        check(topArea >= (f32)(world::CHUNK_SIZE * world::CHUNK_SIZE),
              "верхняя поверхность сплошная");
    }
}

// ------------------------------------------------------------
// Затенение углов и упаковка вершины
// ------------------------------------------------------------
void testVoxelShading() {
    group("воксельное затенение и упаковка");

    world::blocks();
    world::ChunkNeighbors nb;
    std::vector<world::Quad> quads;

    // Ровная площадка без препятствий: все углы всех граней открыты.
    auto flat = std::make_unique<world::Chunk>();
    fillFlat(*flat, 1, world::STONE);
    world::buildGreedyMesh(*flat, nb, quads);
    bool allOpen = true;
    for (const auto& q : quads)
        if (q.v0.face == 2)
            for (u8 a : q.ao) if (a != 3) allOpen = false;
    check(allOpen, "на открытой плоскости углы не затенены");

    // Ступенька: у верхней грани нижнего уровня два угла упираются
    // в стенку — они обязаны потемнеть.
    auto step = std::make_unique<world::Chunk>();
    for (i32 x = 0; x < world::CHUNK_SIZE; ++x)
        for (i32 z = 0; z < world::CHUNK_SIZE; ++z)
            step->draft()[world::chunkIndex(x, 0, z)] = world::STONE;
    for (i32 z = 0; z < world::CHUNK_SIZE; ++z)
        step->draft()[world::chunkIndex(10, 1, z)] = world::STONE;
    world::buildGreedyMesh(*step, nb, quads);
    bool anyShaded = false;
    for (const auto& q : quads)
        if (q.v0.face == 2)
            for (u8 a : q.ao) if (a < 3) anyShaded = true;
    check(anyShaded, "у стены верхняя грань темнеет в углах");

    // Разное затенение обязано разрывать слияние: иначе тень от стены
    // растеклась бы по всей плоскости одним квадом.
    usize flatTop = 0, stepTop = 0;
    world::buildGreedyMesh(*flat, nb, quads);
    for (const auto& q : quads) if (q.v0.face == 2) ++flatTop;
    world::buildGreedyMesh(*step, nb, quads);
    for (const auto& q : quads) if (q.v0.face == 2) ++stepTop;
    check(stepTop > flatTop, "разное затенение не склеивается в один квад");

    // Упаковка вершины: всё достаётся обратно ровно так, как её
    // читает шейдер.
    bool packOk = true, tailFree = true, jitOk = true;
    for (u32 face = 0; face < 6; ++face) {
        const u32 jit = face % 4;
        const u32 p = render::packVoxelPos(32, 128, 31, face, face % 4,
                                           (face + 2) % 8, jit);
        packOk = packOk
              && ( p        & 63u)  == 32
              && ((p >>  6) & 255u) == 128
              && ((p >> 14) & 63u)  == 31
              && ((p >> 20) & 7u)   == face
              && ((p >> 23) & 3u)   == (face % 4)
              && ((p >> 25) & 7u)   == ((face + 2) % 8);
        // Класс крапчатости — биты 28..29, ровно там, где его ищет
        // voxel.vert. Соседние поля от него не страдают: всё, что
        // выше, обязано остаться нулём.
        if (((p >> 28) & 3u) != jit) jitOk = false;
        if ((p >> 30) != 0u) tailFree = false;
    }
    check(packOk, "упаковка вершины распаковывается обратно");
    check(jitOk, "класс крапчатости лежит в битах 28..29");
    check(tailFree, "старшие два бита вершины — только по просьбе");
    // Бит 30 — верхняя грань воды (её байты цвета везут толщу и
    // течение); 31 по-прежнему свободен.
    check((render::packVoxelPos(32, 128, 31, 2, 3, 7, 3, true) >> 30) == 1u,
          "верхняя грань воды — бит 30, бит 31 свободен");
    // Без класса вызов обязан давать те же биты, что и раньше: у
    // параметра значение по умолчанию, и мешеры, которые его не
    // передают, не имеют права начать красить.
    check((render::packVoxelPos(5, 9, 3, 2, 1, 4) >> 28) == 0u,
          "без класса старшие биты нулевые");
    check(sizeof(render::VoxelVertex) == 8, "вершина террейна весит 8 байт");

    // Геометрия из квадов: по четыре вершины и шесть индексов на квад,
    // и ни один индекс не выходит за пределы буфера.
    std::vector<render::VoxelVertex> verts;
    std::vector<u32> idx;
    world::buildGreedyMesh(*step, nb, quads);
    u32 opaqueIdx = 0;
    render::buildChunkVertices(*step, quads, verts, idx, opaqueIdx);
    check(verts.size() == quads.size() * 4, "на квад приходится четыре вершины");
    check(idx.size() == quads.size() * 6, "на квад приходится шесть индексов");
    u32 maxIdx = 0;
    for (u32 i : idx) if (i > maxIdx) maxIdx = i;
    check(idx.empty() || maxIdx < verts.size(), "индексы не выходят за буфер");

    // Цвет берётся из материала, а не из текстуры.
    bool colored = false;
    for (const auto& v : verts) if (v.r || v.g || v.b) colored = true;
    check(colored, "вершины несут цвет материала");
    check(opaqueIdx == idx.size(), "у камня нет полупрозрачной части");

    // Небо: открытый склон освещён полностью, пещера — нет.
    auto cave = std::make_unique<world::Chunk>();
    for (i32 x = 0; x < world::CHUNK_SIZE; ++x)
        for (i32 z = 0; z < world::CHUNK_SIZE; ++z)
            for (i32 y = 0; y < 40; ++y)
                cave->draft()[world::chunkIndex(x, y, z)] = world::STONE;
    // Полость в толще: её пол неба не видит.
    for (i32 x = 8; x < 24; ++x)
        for (i32 z = 8; z < 24; ++z)
            for (i32 y = 20; y < 24; ++y)
                cave->draft()[world::chunkIndex(x, y, z)] = world::AIR;
    world::buildGreedyMesh(*cave, nb, quads);
    bool openLit = false, caveDark = false;
    for (const auto& q : quads) {
        if (q.v0.face != 2) continue;
        const bool surface = q.v0.pos.y > 39.f;
        for (u8 v : q.sky) {
            if (surface && v == 7) openLit = true;
            if (!surface && v < 4) caveDark = true;
        }
    }
    check(openLit, "открытая поверхность видит небо полностью");
    check(caveDark, "пол пещеры неба почти не видит");

    // Вода уходит в хвост буфера: её рисуют отдельным проходом.
    auto lake = std::make_unique<world::Chunk>();
    for (i32 x = 0; x < world::CHUNK_SIZE; ++x)
        for (i32 z = 0; z < world::CHUNK_SIZE; ++z) {
            lake->draft()[world::chunkIndex(x, 0, z)] = world::STONE;
            lake->draft()[world::chunkIndex(x, 1, z)] = world::WATER;
        }
    world::buildGreedyMesh(*lake, nb, quads);
    render::buildChunkVertices(*lake, quads, verts, idx, opaqueIdx);
    check(opaqueIdx > 0, "непрозрачная часть озера не пуста");
    check(opaqueIdx < idx.size(), "вода вынесена в отдельный хвост буфера");

    // ---- Толща воды под углами верхней грани (живая вода) ----
    //
    // Дно уходит вглубь вдоль x: у x = 0 толща 1, дальше на блок за два
    // шага, у дальнего края 16. Мешер считает толщу только с живой
    // водой (world::setMeshWaterDepth): без неё грани воды сливаются,
    // как прежде.
    auto basin = std::make_unique<world::Chunk>();
    constexpr i32 LEVEL = 30;
    for (i32 x = 0; x < world::CHUNK_SIZE; ++x)
        for (i32 z = 0; z < world::CHUNK_SIZE; ++z) {
            const i32 floorY = LEVEL - 1 - x / 2;
            for (i32 y = 0; y <= floorY; ++y) basin->draft()[world::chunkIndex(x, y, z)] = world::STONE;
            for (i32 y = floorY + 1; y <= LEVEL; ++y) basin->draft()[world::chunkIndex(x, y, z)] = world::WATER;
            // Вода стоит: течение запечено нулём, мешер его не оценивает.
            basin->waterFlowY[(usize)x * world::CHUNK_SIZE + (usize)z] = (u8)(LEVEL + 1);
            basin->waterFlow[(usize)x * world::CHUNK_SIZE + (usize)z] = 0;
        }
    auto waterTops = [&](const std::vector<world::Quad>& qs) {
        std::vector<world::Quad> out;
        for (const auto& q : qs)
            if (q.v0.face == 2 && q.v0.block == world::WATER) out.push_back(q);
        return out;
    };
    const bool wasDepth = world::meshWaterDepth();
    world::setMeshWaterDepth(false);
    world::buildGreedyMesh(*basin, nb, quads);
    const auto flatTops = waterTops(quads);
    bool noDepth = true;
    for (const auto& q : flatTops)
        for (u8 d : q.waterDepth) noDepth = noDepth && d == 0;
    check(flatTops.size() == 1 && noDepth, "без живой воды — одна гладь, толщи нет");

    world::setMeshWaterDepth(true);
    world::buildGreedyMesh(*basin, nb, quads);
    const auto deepTops = waterTops(quads);
    // Толща в углу (x, z) — среднее прочитанных колонок вокруг: у края
    // чанка без соседа колонку за краем не прочесть, и в среднее она не
    // идёт (иначе угол чанка мельчал бы, как берег).
    bool rises = true, capped = true, cornersExact = true;
    u8 deepest = 0;
    for (const auto& q : deepTops) {
        const i32 x0 = (i32)q.v0.pos.x, x1 = x0 + (i32)q.du.x;
        for (i32 i = 0; i < 4; ++i) {
            const i32 gx = (i == 0 || i == 3) ? x0 : x1;
            const i32 z0 = (i32)q.v0.pos.z, z1 = z0 + (i32)q.dv.z;
            const i32 gz = (i == 0 || i == 1) ? z0 : z1;
            i32 sum = 0, read = 0;
            for (const glm::ivec2 c : { glm::ivec2(gx - 1, gz - 1), glm::ivec2(gx, gz - 1),
                                        glm::ivec2(gx - 1, gz), glm::ivec2(gx, gz) }) {
                if (c.x < 0 || c.x >= world::CHUNK_SIZE || c.y < 0 || c.y >= world::CHUNK_SIZE) continue;
                sum += std::min((i32)world::WATER_DEPTH_MAX, c.x / 2 + 1);
                ++read;
            }
            if (read == 0 || q.waterDepth[i] != (u8)((sum + read / 2) / read)) cornersExact = false;
            if (q.waterDepth[i] > world::WATER_DEPTH_MAX) capped = false;
            deepest = std::max(deepest, q.waterDepth[i]);
        }
        if (q.waterDepth[1] < q.waterDepth[0] || q.waterDepth[2] < q.waterDepth[3]) rises = false;
    }
    check(cornersExact, "толща в углу — среднее прочитанных колонок вокруг, берег — ноль");
    check(rises && deepest == world::WATER_DEPTH_MAX && capped,
          "толща растёт вглубь и не выходит за WATER_DEPTH_MAX");
    check(deepTops.size() > flatTops.size() && deepTops.size() < 200,
          "грани с разной толщей не сливаются, с одинаковой — сливаются");

    render::buildChunkVertices(*basin, quads, verts, idx, opaqueIdx);
    bool flagged = true, depthInRed = true, othersPlain = true;
    for (usize qi = 0, vi = 0; qi < quads.size(); ++qi, vi += 4) {
        const bool top = quads[qi].v0.face == 2 && quads[qi].v0.block == world::WATER;
        for (usize k = 0; k < 4; ++k) {
            const render::VoxelVertex& v = verts[vi + k];
            const bool bit = ((v.packed >> 30) & 1u) != 0u;
            if (top != bit) (top ? flagged : othersPlain) = false;
            if (top && v.r % render::WATER_DEPTH_STEP != 0) depthInRed = false;
        }
    }
    check(flagged && othersPlain, "бит верхней грани воды — у неё и только у неё");
    check(depthInRed, "толща — в красном байте, блоков × WATER_DEPTH_STEP");

    // Глубокое озеро с соседями по сторонам: сосед по диагонали не
    // загружен, и угол чанка не должен мельчать — иначе сверху сеткой
    // через чанк видны бледные пятна.
    {
        auto deep = std::make_unique<world::Chunk>();
        for (i32 x = 0; x < world::CHUNK_SIZE; ++x)
            for (i32 z = 0; z < world::CHUNK_SIZE; ++z) {
                deep->draft()[world::chunkIndex(x, 0, z)] = world::STONE;
                for (i32 y = 1; y <= 14; ++y) deep->draft()[world::chunkIndex(x, y, z)] = world::WATER;
                deep->waterFlowY[(usize)x * world::CHUNK_SIZE + (usize)z] = 15;
                deep->waterFlow[(usize)x * world::CHUNK_SIZE + (usize)z] = 0;
            }
        world::ChunkNeighbors around;
        around.nx = around.px = around.nz = around.pz = deep.get();
        world::buildGreedyMesh(*deep, around, quads);
        bool full = true;
        usize tops = 0;
        for (const auto& q : waterTops(quads)) {
            ++tops;
            for (u8 d : q.waterDepth) full = full && d == world::WATER_DEPTH_MAX;
        }
        check(tops > 0 && full, "глубокое озеро: углы чанка — во всю толщу, без пятен");
    }

    // Общий угол четырёх чанков на наклонном дне (проверяющий #183):
    // каждый из четырёх читает все четыре колонки вокруг угла — свою и
    // соседей, по диагонали тоже (ChunkNeighbors::nxnz), — и толща в
    // углу у всех одна. Прежде угловой сосед не читался, и каждый чанк
    // усреднял свои три колонки из четырёх — шов в доле блока мутности.
    {
        constexpr i32 S = world::CHUNK_SIZE;
        // Толща колонки (wx, wz): дно наклонено по обеим осям.
        auto depthOf = [](i32 wx, i32 wz) { return std::clamp(1 + (wx - 30) + 2 * (wz - 30), 1, 10); };
        std::unique_ptr<world::Chunk> grid[2][2];
        for (i32 cz = 0; cz < 2; ++cz)
            for (i32 cx = 0; cx < 2; ++cx) {
                auto c = std::make_unique<world::Chunk>();
                c->coord = { cx, 0, cz };
                for (i32 x = 0; x < S; ++x)
                    for (i32 z = 0; z < S; ++z) {
                        const i32 floorY = LEVEL - depthOf(cx * S + x, cz * S + z);
                        for (i32 y = 0; y <= floorY; ++y) c->draft()[world::chunkIndex(x, y, z)] = world::STONE;
                        for (i32 y = floorY + 1; y <= LEVEL; ++y) c->draft()[world::chunkIndex(x, y, z)] = world::WATER;
                        c->waterFlowY[(usize)x * S + (usize)z] = (u8)(LEVEL + 1);
                        c->waterFlow[(usize)x * S + (usize)z] = 0;
                    }
                grid[cz][cx] = std::move(c);
            }
        auto at = [&](i32 cx, i32 cz) -> const world::Chunk* {
            return cx >= 0 && cx < 2 && cz >= 0 && cz < 2 ? grid[cz][cx].get() : nullptr;
        };
        // Толща в мировом углу (S, S) у чанка (cx, cz); -1 — угла нет.
        auto cornerOf = [&](i32 cx, i32 cz, bool diagonal) {
            world::ChunkNeighbors n;
            n.nx = at(cx - 1, cz); n.px = at(cx + 1, cz);
            n.nz = at(cx, cz - 1); n.pz = at(cx, cz + 1);
            if (diagonal) {
                n.nxnz = at(cx - 1, cz - 1); n.pxnz = at(cx + 1, cz - 1);
                n.nxpz = at(cx - 1, cz + 1); n.pxpz = at(cx + 1, cz + 1);
            }
            std::vector<world::Quad> qs;
            world::buildGreedyMesh(*at(cx, cz), n, qs);
            const i32 gxW = S - cx * S, gzW = S - cz * S;   // угол в своих координатах
            for (const auto& q : waterTops(qs)) {
                const i32 x0 = (i32)q.v0.pos.x, x1 = x0 + (i32)q.du.x;
                const i32 z0 = (i32)q.v0.pos.z, z1 = z0 + (i32)q.dv.z;
                for (i32 i = 0; i < 4; ++i) {
                    const i32 gx = (i == 0 || i == 3) ? x0 : x1, gz = (i == 0 || i == 1) ? z0 : z1;
                    if (gx == gxW && gz == gzW) return (i32)q.waterDepth[i];
                }
            }
            return -1;
        };
        const i32 sum = depthOf(S - 1, S - 1) + depthOf(S, S - 1) + depthOf(S - 1, S) + depthOf(S, S);
        const i32 want = (sum + 2) / 4;
        i32 got[4], gotOld[4];
        for (i32 k = 0; k < 4; ++k) {
            got[k] = cornerOf(k & 1, k >> 1, true);
            gotOld[k] = cornerOf(k & 1, k >> 1, false);
        }
        char m[200];
        std::snprintf(m, sizeof(m), "угол четырёх чанков на наклонном дне: толща %d, %d, %d, %d при среднем "
                      "%d (без угловых соседей было %d, %d, %d, %d)", got[0], got[1], got[2], got[3], want,
                      gotOld[0], gotOld[1], gotOld[2], gotOld[3]);
        check(got[0] == want && got[1] == want && got[2] == want && got[3] == want &&
                  !(gotOld[0] == gotOld[1] && gotOld[1] == gotOld[2] && gotOld[2] == gotOld[3]), m);
    }
    world::setMeshWaterDepth(wasDepth);

    // Цвет верха воды шейдер берёт из буфера камеры, а туда он идёт из
    // реестра: совпадает с блоком, иначе верхняя грань разошлась бы с
    // боками. Своего цвета воды у шейдера движка нет (Р1).
    {
        const u32 c = world::blocks().get(world::WATER).color;
        const glm::vec4 want = glm::vec4((f32)((c >> 24) & 255u), (f32)((c >> 16) & 255u),
                                         (f32)((c >> 8) & 255u), (f32)(c & 255u)) / 255.f;
        render::CameraUbo u{};
        render::defaultGraphicsUbo(u);
        check(glm::length(u.water - want) < 1e-6f,
              "цвет и прозрачность воды в буфере камеры — как у блока воды");
    }
    const std::string vf = stripComments(readSource("app/src/main/cpp/shaders/voxel.frag"));
    if (!vf.empty()) {
        char div[48], murk[64];
        std::snprintf(div, sizeof div, "(255.0 / %u.0)", (u32)render::WATER_DEPTH_STEP);
        std::snprintf(murk, sizeof murk, "smoothstep(0.0, %u.0,", (u32)world::WATER_DEPTH_MAX);
        check(vf.find("cam.water.rgb") != std::string::npos &&
                  vf.find("cam.water.a") != std::string::npos &&
                  vf.find("58.0, 117.0, 188.0") == std::string::npos,
              "шейдер берёт цвет и прозрачность воды из буфера камеры, своего нет");
        check(vf.find("* step(0.0, float(V.y))") != std::string::npos,
              "из-под воды толща не глушит поверхность");
        check(vf.find(div) != std::string::npos && vf.find(murk) != std::string::npos,
              "шейдер читает толщу тем же шагом и прячет дно к WATER_DEPTH_MAX");
        check(vf.find("(vInfo & 32u) != 0u") != std::string::npos,
              "верхнюю грань воды шейдер узнаёт по биту, а не по цвету");
    }
    const std::string rs = readSource("app/src/main/cpp/src/render/render_system.cpp");
    check(rs.empty() || (rs.find("world::setMeshWaterDepth(g.liveWater());") != std::string::npos &&
                         rs.find("world.remeshAll(camera_.position());") != std::string::npos),
          "живая вода включает толщу в мешере и перемешивает загруженное");
}

void testVoxelColorIsPlaceIndependent() {
    group("шейдер: цвет грани — материал, грань и крапчатость блока");

    // Правило, которое здесь сторожится, ОДНО и звучит так: цвет
    // предсказуем и постоянен в пределах блока.
    //
    // Раньше правило формулировалось жёстче — «от места не зависит
    // ничего» — и сторожилось запретом на vWorldPos в строке альбедо.
    // Запрет был средством, а не целью: настоящая поломка, из-за
    // которой его завели, — это волна sin() по мировым координатам и
    // градиент по высоте, от которых один и тот же блок травы выходил
    // разным зелёным в разных концах ОДНОГО кадра, а на большом
    // квадрате оттенок ещё и тёк непрерывно.
    //
    // Крапчатость блоков считается из ЦЕЛЫХ координат вокселя, то
    // есть постоянна внутри блока и меняется строго с шагом сетки.
    // Поэтому проверка требует теперь не отсутствия координат, а
    // целочисленности: floor и ivec3 в подкраске — это и есть
    // разница между «оттенок у блока» и «градиент по поляне».
    const std::string f = readSource("app/src/main/cpp/shaders/voxel.frag");
    if (f.empty()) { check(true, "шейдер не найден, проверка пропущена"); return; }
    const std::string src = stripComments(f);

    // ---- 1. никакой волны по координатам ----
    check(src.find("fract(sin(") == std::string::npos, "шума через fract(sin()) нет");
    check(src.find("sin(") == std::string::npos,
          "тригонометрии по координатам в террейне нет");
    check(src.find("vWorldPos.y - 40.0") == std::string::npos,
          "градиента цвета по высоте нет");

    // ---- 2. альбедо: цвет материала с крапчатостью, грань, фаска ----
    const usize b = src.find("vec3 base = ");
    check(b != std::string::npos, "цвет материала с крапчатостью считается");
    if (b != std::string::npos) {
        const std::string line = src.substr(b, src.find(';', b) - b);
        check(line.find("vColor") != std::string::npos, "из цвета материала");
        check(line.find("blockTint") != std::string::npos, "и его крапчатости");
        check(line.find("clamp") != std::string::npos,
              "с ограничением: отклонение не имеет права вывести цвет за единицу");
    }

    const usize a = src.find("vec3 albedo = ");
    check(a != std::string::npos, "альбедо считается");
    if (a != std::string::npos) {
        const std::string line = src.substr(a, src.find(';', a) - a);
        check(line.find("base") != std::string::npos, "из него же");
        check(line.find("FACE_LIGHT") != std::string::npos,
              "и освещённости своей грани");
        // Место фрагмента в альбедо по-прежнему не входит напрямую:
        // всё, что зависит от координат, спрятано в blockTint, и там
        // округлено до клетки.
        for (const char* bad : { "vWorldPos", "sin(", "hash" }) {
            if (line.find(bad) != std::string::npos) {
                std::printf("       альбедо зависит от «%s» напрямую\n", bad);
                check(false, "и больше ни от чего");
                return;
            }
        }
        check(true, "и больше ни от чего");
    }

    // ---- 3. крапчатость постоянна внутри блока ----
    const usize t = src.find("float blockTint(");
    check(t != std::string::npos, "подкраска блока вынесена в отдельную функцию");
    if (t != std::string::npos) {
        const std::string body = src.substr(t, src.find("\n}", t) - t);
        // Главное. В хэш идут ЦЕЛЫЕ координаты клетки — иначе
        // оттенок потечёт по грани, и это снова будет градиент.
        check(body.find("floor(") != std::string::npos,
              "хэш берёт ЦЕЛУЮ клетку вокселя, а не позицию фрагмента");
        // И сводятся к 0..255 ещё во float: дальше ни одно целое не
        // выходит за восемь бит, и ширина целого у драйвера перестаёт
        // значить что бы то ни было. См. ниже, пункт 4.
        check(body.find("mod(cell.x, 256.0)") != std::string::npos,
              "и сводит её к 0..255 до перехода в целые");
        // Полшага против нормали: точки грани +X лежат ровно на целом
        // x, и без смещения floor отдал бы соседний блок. Тогда две
        // соседние грани одного куба красились бы по-разному.
        check(body.find("N * 0.5") != std::string::npos,
              "и смещается на полшага против нормали");
        // Класс 0 — материал не трогаем вовсе.
        check(body.find("if (cls == 0u) return 1.0;") != std::string::npos,
              "материал без крапчатости возвращается как есть");
        // Зерно мира — снаружи, а не из константы.
        check(body.find("seed") != std::string::npos,
              "зерно приходит аргументом, значит зависит от мира");
        // Умножается цвет в sRGB, ДО toLinear: перевод возводит в
        // квадрат, и проценты в названии обязаны значить проценты на
        // экране.
        check(src.find("toLinear(base)") != std::string::npos,
              "отклонение накладывается до перевода в линейное пространство");

        // ---- И ОГРАНИЧЕНО СВОИМ РАЗМАХОМ ----
        //
        // Ровно этой строки не хватило, и цена была видна на экране.
        // Хэш считался 32-битными вращениями, драйвер устройства
        // посчитал их по-своему, значение ушло далеко за [-1, 1) — и
        // блоки покрасились в чёрное и добела: множитель цвета от
        // 0.17 до 2.05 вместо 0.96..1.04. Ни одна проверка этого не
        // поймала, потому что на хосте программный Vulkan считает всё
        // в 32 битах и рисует правильную картинку.
        //
        // Вывод не «починить хэш», а «связать результат»: что бы ни
        // вернул хэш, цвет блока не имеет права уехать дальше размаха
        // своего класса. Это утверждение проверяемо здесь, а не на
        // устройстве.
        check(body.find("clamp(1.0 + j * amp, 1.0 - amp, 1.0 + amp)")
              != std::string::npos,
              "и результат ограничен размахом своего класса");
    }

    // ---- 4. хэш не зависит от ширины целого у драйвера ----
    //
    // Файл начинается с precision mediump int. Стандарт разрешает
    // драйверу сделать mediump int шестнадцатибитным И ОСОБО
    // оговаривает, что сдвиг на ширину типа и больше даёт
    // НЕОПРЕДЕЛЁННЫЙ результат.
    //
    // По бумаге это не должно было касаться хэша: highp int обязан
    // быть 32-битным, и локальные переменные были объявлены highp.
    // На устройстве не помогло — картинка это показала, а хост нет.
    // Поэтому проверяется не объявленная точность, а то, что от неё
    // ничего не зависит: ни сдвигов на 16 и больше, ни констант шире
    // шестнадцати бит, ни промежуточных значений за 65535.
    const usize h = src.find("uint jitterHash(");
    check(h != std::string::npos, "хэш крапчатости объявлен");
    if (h != std::string::npos) {
        const std::string body = src.substr(h, src.find("\n}", h) - h);
        check(body.find("float") == std::string::npos,
              "хэш целочисленный: float в нём — разные числа на разных драйверах");
    }

    // Сдвиги по всему шейдеру: ни одного на 16 и больше.
    {
        bool wide = false;
        for (usize i = 0; (i = src.find(">>", i)) != std::string::npos; ++i) {
            usize j = i + 2;
            while (j < src.size() && (src[j] == ' ' || src[j] == '\t')) ++j;
            usize k = j;
            while (k < src.size() && std::isdigit((unsigned char)src[k])) ++k;
            if (k == j) continue;
            const int n = std::atoi(src.substr(j, k - j).c_str());
            if (n >= 16) {
                std::printf("       сдвиг вправо на %d — не определён при 16-битном int\n", n);
                wide = true;
            }
        }
        for (usize i = 0; (i = src.find("<<", i)) != std::string::npos; ++i) {
            usize j = i + 2;
            while (j < src.size() && (src[j] == ' ' || src[j] == '\t')) ++j;
            usize k = j;
            while (k < src.size() && std::isdigit((unsigned char)src[k])) ++k;
            if (k == j) continue;
            const int n = std::atoi(src.substr(j, k - j).c_str());
            if (n >= 16) {
                std::printf("       сдвиг влево на %d — не определён при 16-битном int\n", n);
                wide = true;
            }
        }
        check(!wide, "в террейне нет сдвигов на 16 и больше");
    }

    // Шестнадцатеричных констант шире четырёх цифр быть не должно:
    // такая константа и есть «я рассчитываю на 32 бита».
    {
        bool wide = false;
        for (usize i = 0; (i = src.find("0x", i)) != std::string::npos; ++i) {
            usize k = i + 2;
            while (k < src.size() && std::isxdigit((unsigned char)src[k])) ++k;
            if (k - i - 2 > 4) {
                std::printf("       константа %s шире шестнадцати бит\n",
                            src.substr(i, k - i).c_str());
                wide = true;
            }
            i = k;
        }
        check(!wide, "и нет целых констант шире шестнадцати бит");
    }

    // ---- 5. размах один и тот же в шейдере и в C++ ----
    //
    // Число живёт в двух местах поневоле: GLSL не видит констант
    // C++. Значит его сверяет проверка — текстом, как и блок
    // CameraUbo.
    {
        const usize k = src.find("const float JITTER_STEP = ");
        check(k != std::string::npos, "шаг размаха объявлен в шейдере");
        if (k != std::string::npos) {
            const std::string v =
                src.substr(k + 26, src.find(';', k) - (k + 26));
            const f32 shaderStep = (f32)std::atof(v.c_str());
            check(std::fabs(shaderStep - world::COLOR_JITTER_STEP) < 1e-6f,
                  "и совпадает с world::COLOR_JITTER_STEP");
            // Небольшой — это требование задачи, а не вкус: на
            // ±10 % трава начинает рябить, и поляна снова читается
            // грязным пятном.
            check(shaderStep > 0.f && shaderStep * 3.f <= 0.08f,
                  "и он невелик: наибольший размах не больше 8 % цвета");
        }
    }

    // ---- 6. точность межстадийных переменных ----
    check(f.find("in highp vec2  vShade") != std::string::npos,
          "vShade объявлена highp в фрагментном шейдере");
    check(f.find("clamp(vShade, 0.0, 1.0)") != std::string::npos,
          "затенение ограничено своим договорным диапазоном");

    // ---- 7. зерно переводится в целое там, где точность есть ----
    //
    // Зерно — целое до 2^24. Фрагментный шейдер начинается с
    // precision mediump float, и поля блока формы в нём mediump, а
    // mediump float стандарт разрешает делать десятибитным по
    // мантиссе: от зерна остались бы старшие биты, и разные миры
    // получили бы одну крапчатость. Поэтому перевод живёт в
    // вершинном шейдере, который precision не объявляет вовсе.
    check(f.find("in flat highp uint vSeed;") != std::string::npos,
          "зерно приходит во фрагмент уже целым и highp");
    check(src.find("uint(cam.wind.w)") == std::string::npos,
          "и не переводится во фрагментном шейдере, где точность mediump");

    const std::string v = readSource("app/src/main/cpp/shaders/voxel.vert");
    check(!v.empty(), "вершинный шейдер прочитан");
    if (!v.empty()) {
        // По коду без комментариев: слово «precision» стоит и в
        // объяснении рядом, а проверяется объявление.
        check(stripComments(v).find("precision ") == std::string::npos,
              "вершинный шейдер точность не понижает — он весь highp");
        check(v.find("uint seed = uint(cam.wind.w);") != std::string::npos,
              "и именно он переводит зерно в целое");
        // Свёртка складывает ВСЕ биты зерна, а не берёт младшие: два
        // мира, различающиеся только старшими битами, обязаны
        // выглядеть по-разному.
        check(v.find("(seed ^ (seed / 1024u) ^ (seed / 1048576u)) & 1023u")
              != std::string::npos,
              "и сворачивает его целиком, а не берёт младшие биты");
        check(v.find("out flat uint vSeed;") != std::string::npos,
              "и отдаёт его плоско, без интерполяции");
        // Класс крапчатости распаковывается из тех же битов, в
        // которые его кладёт packVoxelPos.
        check(v.find("(inPacked >> 28) & 3u") != std::string::npos,
              "класс крапчатости читается из битов 28..29");
    }
}

// ------------------------------------------------------------
// Крапчатость блоков: одна и та же у одного мира, разная у разных
// ------------------------------------------------------------
//
// Само отклонение считает шейдер, и проверить его числами здесь
// нельзя — но можно проверить ВСЁ, что к нему ведёт: какие материалы
// его получают, как класс доезжает до вершины и как зерно мира
// попадает в блок формы. Саму картинку сверяет tools/hostcheck/hostcheck.sh
// настоящим кадром Vulkan: два кадра одного мира обязаны совпасть до
// пикселя, кадр с другим зерном — отличаться, но чуть-чуть.
void testBlockColorJitter() {
    group("цвет блоков: крапчатость от зерна мира");

    auto& reg = world::blocks();

    // ---- 1. крапчатость получает то, что в природе разнородно ----
    check(reg.get(world::GRASS).colorJitter  > 0, "трава крапчатая");
    check(reg.get(world::DIRT).colorJitter   > 0, "земля крапчатая");
    check(reg.get(world::LEAVES).colorJitter > 0, "листва крапчатая");

    // ---- 2. и НЕ получает всё остальное ----
    //
    // Это половина задачи, а не придирка: рябящая кладка, рябящий
    // наст и рябящее стекло выглядят браком, а не жизнью. Тёсаный
    // камень и доска — рукотворные, снег и песок однородны.
    bool restFlat = true;
    for (u16 id : { world::STONE, world::SAND, world::SNOW, world::ICE,
                    world::WATER, world::LAVA, world::PLANK, world::THATCH,
                    world::GLASS, world::BRICK, world::BEDROCK,
                    world::IRON_ORE, world::GOLD_ORE })
        if (reg.get(id).colorJitter != 0) {
            std::printf("       крапчатым оказался «%s»\n", reg.get(id).name);
            restFlat = false;
        }
    check(restFlat, "камень, песок, снег, кладка и руда — ровные");

    // Размах небольшой. Это требование задачи, а не вкус: на десяти
    // процентах трава начинает рябить, и поляна снова читается
    // грязным пятном — ровно тем, из-за чего подкраску отсюда
    // когда-то убирали.
    check(world::COLOR_JITTER_MAX > 0.f && world::COLOR_JITTER_MAX <= 0.08f,
          "наибольший размах не больше 8 % цвета");
    check(world::COLOR_JITTER_MAX ==
          world::COLOR_JITTER_STEP * 3.f, "и это ровно три шага");

    // ---- 3. класс доезжает до вершины ----
    //
    // Через настоящий мешер, а не через packVoxelPos: между реестром
    // блоков и вершиной лежит emitQuad, и молча потерять класс может
    // именно он.
    auto c = std::make_unique<world::Chunk>();
    c->coord = { 0, 0, 0 };
    for (i32 z = 0; z < world::CHUNK_SIZE; ++z)
        for (i32 x = 0; x < world::CHUNK_SIZE; ++x) {
            c->set(x, 0, z, world::STONE);
            c->set(x, 1, z, x < 16 ? world::GRASS : world::STONE);
        }

    std::vector<world::Quad> quads;
    world::ChunkNeighbors nb;
    world::buildGreedyMesh(*c, nb, quads);
    std::vector<render::VoxelVertex> verts;
    std::vector<u32> idx;
    u32 opaque = 0;
    render::buildChunkVertices(*c, quads, verts, idx, opaque);
    check(!verts.empty(), "меш построен");

    usize grassVerts = 0, stoneVerts = 0, wrong = 0;
    for (const auto& v : verts) {
        const u32 x   = v.packed & 63u;
        const u32 y   = (v.packed >> 6) & 255u;
        const u32 cls = (v.packed >> 28) & 3u;
        // Верхние грани травяного слоя: y = 2 — это верх блока на
        // высоте 1, и там, где x < 16, лежит трава.
        const bool grassTop = (y == 2 && x < 16);
        if (grassTop) {
            ++grassVerts;
            if (cls != reg.get(world::GRASS).colorJitter) ++wrong;
        } else if (y == 2 && x > 16) {
            ++stoneVerts;
            if (cls != 0u) ++wrong;
        }
    }
    check(grassVerts > 0 && stoneVerts > 0, "в меше есть и трава, и камень");
    check(wrong == 0, "у травы класс из реестра, у камня — ноль");

    // ---- 4. слияние квадов крапчатость НЕ ломает ----
    //
    // Главное ограничение всей задачи. Положи мешер готовый оттенок
    // в вершину — и квады с разным цветом перестали бы склеиваться:
    // поле из одного слитого квада распалось бы на тысячу отдельных.
    // Поэтому в вершину едет КЛАСС МАТЕРИАЛА, один на весь материал,
    // и слияние его не замечает.
    usize topQuads = 0;
    for (const auto& q : quads) if (q.v0.face == 2) ++topQuads;
    check(topQuads < 8,
          "верх чанка по-прежнему слит в считанные квады, а не в тысячу");

    // ---- 5. зерно мира доезжает до блока формы ----
    render::Camera cam;
    cam.setWorldSeed(0);
    const render::CameraUbo z = cam.toUbo(1.f);
    cam.setWorldSeed(0xDEADBEEFCAFEULL);
    const render::CameraUbo a = cam.toUbo(1.f);
    cam.setWorldSeed(0xDEADBEEFCAFEULL);
    const render::CameraUbo b = cam.toUbo(2.f);
    cam.setWorldSeed(0xDEADBEEFCAFDULL);
    const render::CameraUbo d = cam.toUbo(1.f);

    check(a.wind.w != z.wind.w, "зерно доезжает до CameraUbo");
    check(a.wind.w == b.wind.w,
          "одно зерно — одно значение, и время суток на него не влияет");
    check(a.wind.w != d.wind.w, "соседние зёрна дают разные значения");

    // Значение обязано доехать ЦЕЛЫМ: в шейдере из него делается
    // uint, и потеря младшего бита означала бы другую крапчатость.
    check((u64)(u32)a.wind.w == (0xDEADBEEFCAFEULL & 0xFFFFFFull),
          "и доезжает целым, без потери младших битов");

    // Двадцать четыре бита — ровно столько float держит целыми.
    // Двадцать пять уже не держит, и правило обязано резать раньше,
    // чем начнёт врать float.
    bool exact = true;
    for (u64 k = 0; k < 24; ++k) {
        const u64 seed = (1ull << k) | 1ull;
        const f32 v = render::tintSeedOf(seed);
        if ((u64)(u32)v != (seed & 0xFFFFFFull)) exact = false;
    }
    check(exact, "любое зерно переживает дорогу через float");

    // ---- 6. изометрический снимок красит тот же мир так же ----
    //
    // У снимка свой блок формы: свет в нём закреплён намеренно, чтобы
    // два снимка одного места совпадали. Крапчатость закреплять
    // нельзя — иначе на карте окажется земля, которой в мире нет.
    render::iso::Camera icam{};
    icam.width = 64; icam.height = 64;
    const render::CameraUbo s0 =
        render::IsoSnapshot::fixedLightUbo(icam, render::iso::View::North,
                                           render::tintSeedOf(0xDEADBEEFCAFEULL));
    check(s0.wind.w == a.wind.w,
          "снимок берёт то же зерно, что и игровой кадр");
    const render::CameraUbo s1 =
        render::IsoSnapshot::fixedLightUbo(icam, render::iso::View::South,
                                           render::tintSeedOf(0xDEADBEEFCAFEULL));
    check(s1.wind.w == s0.wind.w, "и не зависит от стороны обзора");

    // Зерно снимок берёт у МИРА, а не у запроса: иначе карта и мир
    // разошлись бы по цвету при первом же сохранении.
    const std::string iso = readSource("app/src/main/cpp/src/render/iso_snapshot.cpp");
    check(iso.find("tintSeed_ = tintSeedOf(world.seed())") != std::string::npos,
          "и снимается с мира, а не задаётся снаружи");
    check(iso.find("fixedLightUbo(cam_, req_.view, tintSeed_)") != std::string::npos,
          "и доезжает до блока формы каждого тайла");
}

// ------------------------------------------------------------
// Затенение грани задаётся ровно в одном месте
// ------------------------------------------------------------
//
// Раньше в двух: реестр блоков ставил верху цвет светлее бока, а бок
// светлее низа, и сверху шейдер добавлял полусферный свет (небо
// сверху, отражение земли снизу). Два независимых наклона одной и той
// же величины — подправить контраст граней было нельзя, не выясняя
// каждый раз, какая из двух половин сейчас видна.
void testFaceShadingHasSingleSource() {
    group("освещённость грани: один источник истины");

    const std::string f = stripComments(
        readSource("app/src/main/cpp/shaders/voxel.frag"));
    if (f.empty()) { check(true, "шейдер не найден, проверка пропущена"); return; }

    // ---- 1. таблица в шейдере есть, и в ней шесть чисел ----
    const usize t = f.find("FACE_LIGHT[6] = float[6](");
    check(t != std::string::npos, "таблица освещённости граней объявлена");
    if (t == std::string::npos) return;

    const usize open  = f.find('(', f.find("float[6]", t));
    const usize close = f.find(')', open);
    const std::string body = f.substr(open + 1, close - open - 1);
    f32 fl[6] = {0,0,0,0,0,0};
    int got = std::sscanf(body.c_str(), "%f , %f , %f , %f , %f , %f",
                          &fl[0], &fl[1], &fl[2], &fl[3], &fl[4], &fl[5]);
    check(got == 6, "в таблице ровно шесть значений");
    if (got != 6) return;

    // Верх ярче любого бока, низ темнее любого бока: без этого у куба
    // пропадает верхнее ребро и он читается плоским пятном.
    const f32 top = fl[2], bottom = fl[3];
    bool topBrightest = true, bottomDarkest = true;
    for (int i = 0; i < 6; ++i) {
        if (i != 2 && fl[i] >= top)    topBrightest  = false;
        if (i != 3 && fl[i] <= bottom) bottomDarkest = false;
    }
    check(topBrightest, "верхняя грань — самая светлая");
    check(bottomDarkest, "нижняя — самая тёмная");

    // Два боковых направления разведены. У куба в кадре видно самое
    // большее одну грань из каждой пары, и при равной освещённости
    // вертикальное ребро между ними исчезает.
    check(std::fabs(fl[0] - fl[4]) > 0.05f,
          "боковые направления различимы между собой");
    check(fl[0] == fl[1] && fl[4] == fl[5],
          "противоположные грани пары освещены одинаково");
    for (int i = 0; i < 6; ++i)
        if (fl[i] <= 0.f || fl[i] > 1.f) {
            check(false, "все множители лежат в (0, 1]");
            return;
        }
    check(true, "все множители лежат в (0, 1]");

    // ---- 2. полусферы в шейдере больше нет ----
    check(f.find("0.5 + 0.5 * N.y") == std::string::npos &&
          f.find("skyVis") == std::string::npos,
          "второго наклона по нормали в шейдере нет");

    // ---- 3. и в цвете граней тоже нет ----
    //
    // Каждый блок — одного цвета со всех сторон (поручение автора 17
    // октября 2026, ROADMAP 3.5.8): трава не коричневая сбоку, бревно
    // не светлое на торце. Цвет у блока один (BlockDef::color), и
    // мешер красит им все грани. Проверяется на деле: блок в пустом
    // чанке сшит мешером, и все вершины всех шести граней — одного
    // цвета. Грани различает только свет (FACE_LIGHT выше).
    world::blocks();
    {
        world::ChunkNeighbors none;
        std::vector<world::Quad> qs;
        std::vector<render::VoxelVertex> vs;
        std::vector<u32> ix;
        u32 opaque = 0;
        usize tested = 0;
        std::string bad;
        for (u16 id = 1; id < world::BLOCK_COUNT; ++id) {
            const world::BlockDef& d = world::blocks().get(id);
            // Невидимые рисует модель; у верхней грани воды байты цвета
            // везут толщу и течение.
            if (d.isInvisible || d.isLiquid()) continue;
            auto one = std::make_unique<world::Chunk>();
            one->draft()[world::chunkIndex(8, 40, 8)] = id;
            world::buildGreedyMesh(*one, none, qs);
            render::buildChunkVertices(*one, qs, vs, ix, opaque);
            std::set<u32> faces;
            bool same = !vs.empty();
            for (const world::Quad& q : qs) faces.insert(q.v0.face);
            for (const render::VoxelVertex& v : vs)
                if (v.r != vs[0].r || v.g != vs[0].g || v.b != vs[0].b) same = false;
            ++tested;
            if (!same || faces.size() != 6) bad += std::string(" ") + (d.name ? d.name : "?");
        }
        char msg[220];
        std::snprintf(msg, sizeof(msg), "у каждого из %zu видимых блоков все шесть граней одного цвета%s%s",
                      tested, bad.empty() ? "" : "; разные у:", bad.c_str());
        check(tested >= 20 && bad.empty(), msg);
    }

    // Предмет блока в сумке и на земле — ровно тот блок, что встанет в
    // мир (поручение автора 17 октября 2026: «предметы в инвентаре не
    // соответствуют поставленным блокам»): каждый воксель миниатюры —
    // цвет блока, без пятен и узоров, вместе с альфой — прозрачный блок
    // и предметом просвечивает (ROADMAP 3.5.9). Свою модель вместо
    // миниатюры имеют только блоки, которые и в мире рисует модель
    // (факел, станки, алтарь): у них значок и мир сверяет
    // placedBlockModel.
    {
        std::string bad;
        usize tested = 0;
        for (u16 item = 1; item < items::ITEM_MAX_DEFS; ++item) {
            const items::ItemDef& def = items::items().get(item);
            if (!def.name || def.category != items::ItemCategory::Block) continue;
            const world::BlockDef& blk = world::blocks().get(def.payload.blockId);
            if (blk.isInvisible) continue;
            const render::VoxelModel& m = items::itemModel(item);
            bool same = m.sx > 0 && m.sx == m.sy && m.sx == m.sz &&
                        m.solidCount() == m.cells.size() &&
                        render::meshVoxelModel(m).translucent == world::isSeeThrough(blk);
            for (u32 c : m.cells) same &= c == blk.color;
            ++tested;
            if (!same) bad += std::string(" ") + items::items().name(item);
        }
        char msg[220];
        std::snprintf(msg, sizeof(msg),
                      "предмет каждого из %zu блоков — тот же блок: куб его цвета и прозрачности%s%s",
                      tested, bad.empty() ? "" : "; не такой у:", bad.c_str());
        check(tested >= 10 && bad.empty(), msg);
    }

    // ---- 4. материалы различимы между собой ----
    //
    // Крапчатости, по которой руду отличали от породы, больше нет.
    // Если руда и камень совпали по цвету — жила в стене становится
    // невидимой, и никакой тест геометрии этого не поймает.
    auto lum = [](world::BlockColor c) {
        return 0.299f * (f32)((c >> 24) & 0xFF)
             + 0.587f * (f32)((c >> 16) & 0xFF)
             + 0.114f * (f32)((c >>  8) & 0xFF);
    };
    auto dist = [&](u16 a, u16 b) {
        const world::BlockColor x = world::blocks().get(a).color;
        const world::BlockColor y = world::blocks().get(b).color;
        const f32 dr = (f32)((i32)((x >> 24) & 0xFF) - (i32)((y >> 24) & 0xFF));
        const f32 dg = (f32)((i32)((x >> 16) & 0xFF) - (i32)((y >> 16) & 0xFF));
        const f32 db = (f32)((i32)((x >>  8) & 0xFF) - (i32)((y >>  8) & 0xFF));
        return std::sqrt(dr * dr + dg * dg + db * db);
    };
    // Руда в камне и снег на песке — те пары, что и правда стоят
    // рядом в мире.
    check(dist(world::IRON_ORE, world::STONE) > 30.f,
          "железная руда отличима от камня");
    check(dist(world::GOLD_ORE, world::STONE) > 30.f,
          "золотая руда отличима от камня");
    check(std::fabs(lum(world::blocks().get(world::GRASS).color) -
                    lum(world::blocks().get(world::DIRT).color)) > 20.f,
          "трава отличима от земли по светлоте, а не только по тону");
}


/// Число из объявления константы шейдера: «NAME = 1.5;» -> 1.5.
/// Проверки читают числа ИЗ ИСХОДНИКА, а не повторяют их у себя —
/// иначе проверка становится копией шейдера и правится вместе с ним.
static double shaderConst(const std::string& src, const char* name) {
    const usize len = std::strlen(name);
    for (usize at = src.find(name); at != std::string::npos; at = src.find(name, at + 1)) {
        usize e = at + len;
        while (e < src.size() && src[e] == ' ') ++e;
        if (e < src.size() && src[e] == '=') return std::strtod(src.c_str() + e + 1, nullptr);
    }
    return -1.0;
}


/// Небо: дорогих операций мало, а ветви — только по uniform.
///
/// Здесь записан самый дорого доставшийся урок неба.
///
/// Прежнее небо платило за диски и ореолы светил степенями — пять
/// `pow`, дающих ноль почти везде. Напрашивалось спрятать их под
/// ветвь по пикселю. На хосте это снимало 27% шейдера, на устройстве —
/// НОЛЬ: 8.57 -> 8.49 и 8.38 при разбросе замера 0.11 мс. А удаление
/// тех же членов БЕЗУСЛОВНО снимало 1.77 мс, то есть 21%. Драйвер
/// разворачивает короткую ветвь в предикаты: считает обе стороны и
/// выбирает. Пропустить работу условием по пикселю на этом GPU нельзя —
/// её можно только не делать.
///
/// Воксельное небо (светила из клеток, облака из столбов) степеней не
/// содержит вовсе: круг клетками — это сравнение квадрата радиуса.
/// Ветви остались только по uniform — условию, одинаковому для всего
/// кадра: ночью не считать солнца, днём — луны и звёзд, в ясную погоду —
/// облаков.
void testSkyPaysForMathNotBranches() {
    group("небо: дорогих операций мало, ветви только по uniform");

    const std::string f = readSource("app/src/main/cpp/shaders/sky.frag");
    if (f.empty()) { check(true, "sky.frag не найден, проверка пропущена"); return; }
    const std::string src = stripComments(f);
    const usize NONE = std::string::npos;
    const usize mainAt = src.find("void main");
    check(mainAt != NONE, "в шейдере есть main");
    if (mainAt == NONE) return;

    // ---- 1. Ветви — только по uniform ----
    //
    // Каждое условие в main — одно из известных: доля ночи, солнце над
    // горизонтом, облачность, радуга (все из cam.*) и номер яруса в
    // цикле с постоянным числом шагов. Новое условие по лучу или по
    // шуму — это ветвь по пикселю, и она здесь не пройдёт.
    // Уровень качества неба (cam.quality.x) — тоже uniform: skyQ
    // считается из него один раз, а ярус облаков сверх уровня
    // обрывает цикл постоянной длины.
    const char* uniformIfs[] = { "if (night > ", "if (above > ", "if (cloudAmt > ",
                                 "if (rb > ", "if (k == 0)", "if (skyQ >= ",
                                 "if (k >= layers)" };
    usize ifs = 0;
    bool allUniform = true;
    for (usize at = src.find("if (", mainAt); at != NONE; at = src.find("if (", at + 1)) {
        ++ifs;
        bool known = false;
        for (const char* u : uniformIfs)
            if (src.compare(at, std::strlen(u), u) == 0) known = true;
        if (!known) {
            std::printf("       ветвь не по uniform: %s\n",
                        src.substr(at, src.find('\n', at) - at).c_str());
            allUniform = false;
        }
    }
    check(ifs > 0 && allUniform, "все ветви неба — по uniform");
    for (const char* def : { "float night   = 1.0 - cam.skyColor.w;",
                             "float above   = cam.skyLinear.w;",
                             "float cloudAmt = cam.weather.x;",
                             "float rb = cam.weather.z;" })
        if (src.find(def) == NONE) {
            std::printf("       нет объявления: %s\n", def);
            check(false, "условия ветвей берутся из uniform");
            return;
        }
    check(true, "условия ветвей берутся из uniform");

    // ---- 2. Круги светил — без корня и без степени ----
    check(src.find("SUN_RADIUS * SUN_RADIUS") != NONE &&
          src.find("MOON_RADIUS * MOON_RADIUS") != NONE,
          "диски светил — сравнение квадрата радиуса");

    // ---- 3. Плавное — умножениями ----
    //
    // Шестая степень широкого сияния — три умножения. Обрезать её
    // нельзя (она заметна далеко от солнца), а считать через pow незачем.
    check(src.find("d2 * d2 * d2") != NONE, "широкое сияние — умножениями");
    check(src.find("toSun * toSun * toSun") != NONE, "полоса у горизонта — тоже");

    // ---- 4. Сколько дорогих операций осталось ----
    //
    // Это и есть цена прохода: ветвь её не уменьшает, поэтому
    // удешевить небо можно только уменьшив это число. Считается по
    // всему шейдеру, с функциями: exp — тёплая полоса у горизонта,
    // acos — радуга (под ветвью по uniform), sqrt — градиент к зениту,
    // перевод в sRGB и размер пикселя на слое облаков, normalize —
    // луч, полоса у горизонта (два) и ось светил.
    struct Op { const char* name; usize want; };
    const Op ops[] = {
        { "log2(", 0 }, { "exp2(", 0 }, { "exp(", 1 }, { "pow(", 0 }, { "powSafe(", 0 },
        { "sin(", 0 }, { "cos(", 0 }, { "acos(", 1 }, { "sqrt(", 3 }, { "normalize(", 4 },
        { "length(", 0 },
    };
    bool counted = true;
    for (const auto& op : ops) {
        usize n = 0;
        for (usize at = src.find(op.name); at != NONE; at = src.find(op.name, at + 1)) {
            // Имя, а не хвост другого: «cos(» внутри «acos(» не в счёт.
            if (at > 0 && (std::isalnum((unsigned char)src[at - 1]) || src[at - 1] == '_'))
                continue;
            ++n;
        }
        if (n != op.want) {
            std::printf("       «%s» в небе: %zu, ожидалось %zu\n", op.name, n, op.want);
            counted = false;
        }
    }
    check(counted, "дорогих операций в небе ровно столько, сколько измерено");
}


void testWorldSharesOneLightingModel() {
    group("шейдеры: мир освещён по одной модели");

    // Раньше здесь сверялось, что одна и та же формула написана
    // ДОСЛОВНО в трёх шейдерах. Теперь она написана в одном месте, на
    // процессоре, и это сильнее: сверять больше нечего, потому что
    // копий нет.
    //
    // Повод был не только архитектурный. Всё, что зависит только от
    // времени суток — цвет солнца по высоте, перевод цвета неба в
    // линейное пространство, нормировка оттенка рассеянного света с
    // делением, сила света, — пересчитывалось для КАЖДОГО фрагмента.
    // Замер (polygon --gpubench, полноэкранный проход настоящим
    // voxel.frag, 2306x1080): 6.12 -> 5.57 мс, 9% шейдера. На
    // устройстве математика фрагмента ландшафта была 5.99 мс из
    // 11.00 мс кадра.
    const std::string cam = readSource("app/src/main/cpp/src/render/camera.h");
    if (cam.empty()) { check(true, "camera.h не найден, проверка пропущена"); return; }
    const usize NONE = std::string::npos;

    // ---- 1. Формула живёт на процессоре ----
    check(cam.find("glm::vec3(1.00f, 0.52f, 0.26f)") != NONE,
          "цвет солнца по высоте считается в camera.h");
    check(cam.find("skyLin / skyMax") != NONE,
          "оттенок рассеянного света — там же");
    check(cam.find("glm::mix(0.14f, 0.60f, day)") != NONE,
          "и сила рассеянного света — там же");
    check(cam.find("u.sunLight") != NONE && cam.find("u.ambLight") != NONE &&
          cam.find("u.skyLinear") != NONE,
          "результат кладётся в CameraUbo");

    // ---- 2. В шейдерах её больше нет ----
    struct Src { const char* name; std::string text; };
    Src shaders[] = {
        { "voxel.frag", stripComments(readSource("app/src/main/cpp/shaders/voxel.frag")) },
        { "mob.frag",   stripComments(readSource("app/src/main/cpp/shaders/mob.frag"))   },
        { "sky.frag",   stripComments(readSource("app/src/main/cpp/shaders/sky.frag"))   },
    };
    for (const auto& f : shaders) {
        if (f.text.empty()) { check(true, "шейдеры не найдены, проверка пропущена"); return; }
        for (const char* dup : { "mix(vec3(1.00, 0.52, 0.26)",
                                 "smoothstep(-0.10, 0.06, cam.sunDir.y)",
                                 "skyLin / skyMax",
                                 "mix(0.14, 0.60" }) {
            if (f.text.find(dup) != NONE) {
                std::printf("       в %s осталась копия: «%s»\n", f.name, dup);
                check(false, "копий формулы света в шейдерах не осталось");
                return;
            }
        }
    }
    check(true, "копий формулы света в шейдерах не осталось");

    // ---- 3. Все четыре читают готовое ----
    for (const auto& f : shaders)
        if (f.text.find("cam.sunLight") == NONE) {
            std::printf("       %s не берёт готовый свет\n", f.name);
            check(false, "все четыре шейдера берут свет из CameraUbo");
            return;
        }
    check(true, "все четыре шейдера берут свет из CameraUbo");

    // ---- 4. Блок CameraUbo одинаков во ВСЕХ шейдерах ----
    //
    // Это не косметика: смещения полей считаются по порядку
    // объявления, и шейдер с устаревшим блоком молча читает чужие
    // байты. Компилятор такого не видит, слой проверки тоже —
    // размер набора дескрипторов сходится.
    const char* files[] = {
        "voxel.vert", "voxel.frag", "sky.frag",
        "mob.frag", "projectile.vert", "projectile.frag",
        "outline.vert", "voxmodel.vert", "flora.vert", "voxmodel_outline.vert",
    };
    std::string reference;
    const char* referenceName = nullptr;
    usize checked = 0;
    for (const char* n : files) {
        const std::string src =
            readSource((std::string("app/src/main/cpp/shaders/") + n).c_str());
        if (src.empty()) continue;
        const usize b = src.find("uniform CameraUbo");
        if (b == NONE) continue;
        const usize e = src.find("} cam;", b);
        if (e == NONE) continue;
        // Сверяем только объявления полей: комментарии внутри блока
        // различаться вправе.
        std::string decl;
        for (const std::string& line : splitLines(stripComments(src.substr(b, e - b)))) {
            const std::string t = trimmed(line);
            if (!t.empty() && t.find("uniform CameraUbo") == NONE) decl += t + "\n";
        }
        ++checked;
        if (!referenceName) { reference = decl; referenceName = n; continue; }
        if (decl != reference) {
            std::printf("       %s объявляет CameraUbo не так, как %s\n", n, referenceName);
            check(false, "блок CameraUbo одинаков во всех шейдерах");
            return;
        }
    }
    check(checked >= 8, "блок CameraUbo найден во всех шейдерах");
    check(true, "блок CameraUbo одинаков во всех шейдерах");

    // ---- 5. И совпадает с C++ по составу и порядку ----
    //
    // Сверяется ВЕСЬ список полей, а не горсть ожидаемых имён.
    // Проверка «все известные поля идут в том же порядке» пропускала
    // худший случай: новое поле, добавленное в C++ в СЕРЕДИНУ блока и
    // забытое в шейдерах. Относительный порядок известных имён при
    // этом не меняется, а смещения всех полей после него уезжают, и
    // каждый шейдер начинает читать чужие байты.
    auto fieldNames = [](const std::string& text) {
        std::vector<std::string> out;
        for (const std::string& line : splitLines(stripComments(text))) {
            const std::string t = trimmed(line);
            const usize semi = t.find(';');
            if (semi == std::string::npos || semi == 0) continue;
            const usize sp = t.find_last_of(" \t*&", semi - 1);
            if (sp == std::string::npos) continue;
            const std::string name = t.substr(sp + 1, semi - sp - 1);
            if (!name.empty()) out.push_back(name);
        }
        return out;
    };
    auto sameFields = [&](const std::vector<std::string>& a,
                          const std::vector<std::string>& b,
                          const char* whoA, const char* whoB) {
        for (usize i = 0; i < std::max(a.size(), b.size()); ++i) {
            const std::string x = i < a.size() ? a[i] : std::string("(нет)");
            const std::string y = i < b.size() ? b[i] : std::string("(нет)");
            if (x != y) {
                std::printf("       поле %zu: у %s «%s», у %s «%s»\n",
                            i, whoA, x.c_str(), whoB, y.c_str());
                return false;
            }
        }
        return true;
    };

    const usize st = cam.find("struct CameraUbo {");
    check(st != NONE, "структура CameraUbo объявлена в C++");
    if (st != NONE) {
        const std::string body = cam.substr(st, cam.find("\n};", st) - st);
        const std::vector<std::string> cppFields  = fieldNames(body);
        const std::vector<std::string> glslFields = fieldNames(reference);

        check(cppFields.size() >= 10, "в C++ объявлены все поля CameraUbo");
        check(sameFields(cppFields, glslFields, "C++", "шейдеров"),
              "состав и порядок CameraUbo совпадают у C++ и шейдеров");

        // Поля света должны быть на месте, а не просто совпадать: без
        // них негде хранить посчитанный раз в кадр свет.
        for (const char* f : { "sunLight", "ambLight", "skyLinear" })
            if (std::find(cppFields.begin(), cppFields.end(), f) == cppFields.end()) {
                std::printf("       поля «%s» нет\n", f);
                check(false, "поля посчитанного света объявлены");
                return;
            }
        check(true, "поля посчитанного света объявлены");

        // Замер полигона (polygon --gpubench) гоняет НАСТОЯЩИЕ шейдеры. Устаревшая
        // структура у него означает, что они читают чужие байты, и
        // мерить он будет мусор — молча, с правдоподобными числами.
        const std::string gb = readSource("polygon/src/gpubench.cpp");
        if (!gb.empty()) {
            const usize g = gb.find("struct CameraUbo {");
            check(g != NONE, "у gpubench есть своя копия CameraUbo");
            if (g != NONE) {
                const std::string gbody = gb.substr(g, gb.find("\n};", g) - g);
                check(sameFields(fieldNames(gbody), cppFields, "gpubench", "игры"),
                      "и она совпадает с игровой по составу и порядку");
            }
        }
    }
}

void testDebugCameraPinned() {
    group("камера: прибитая камера полигона и vkcheck");

    // Прибитую камеру (setDebugCamera) не должен двигать никто: ни
    // followTarget, ни ввод, ни покачивание головы. Ею ставят кадр
    // полигон и tools/vkcheck.
    render::Camera cam;
    cam.setDebugCamera({ 16.5f, 44.f, -18.f }, 0.f, -0.5f);
    const glm::vec3 eye0 = cam.position();
    const f32 yaw0 = cam.yaw(), pitch0 = cam.pitch();

    cam.setTargetPosition({ 1.f, 2.f, 3.f });
    cam.setYawPitch(1.234f, 0.5f);
    cam.setHeadBob(3.f, 0.4f);
    cam.setFirstPersonEye(1.7f);
    cam.setThirdPersonDistance(5.f);
    cam.setFirstPerson(false);

    check(cam.position() == eye0, "положение прибитой камеры не сдвинуть");
    check(cam.yaw() == yaw0 && cam.pitch() == pitch0,
          "поворот прибитой камеры не сбить");

    // followTarget — тот самый вызов, который раньше переписывал
    // отладочные значения обратно.
    {
        world::ChunkManager w(12648430, 2);
        cam.followTarget(w, glm::vec3(0.f, 0.f, 1.f));
    }
    check(cam.position() == eye0, "после followTarget камера на месте");
    check(cam.debugCamera(), "признак прибитой камеры держится");

    // Обычная камера обязана остаться подвижной.
    render::Camera live;
    live.setYawPitch(0.7f, -0.2f);
    check(live.yaw() == 0.7f, "обычную камеру по-прежнему можно повернуть");
    check(!live.debugCamera(), "обычная камера не помечена отладочной");

    // Заслон в самом followTarget поведением не проверить: остальные
    // заслоны уже обнулили всё, из чего она считает положение, и
    // снятие любого ОДНОГО заслона картинку не меняет. Это хорошо для
    // надёжности и плохо для проверки, поэтому наличие заслона
    // подтверждаем по исходнику.
    {
        const std::string ch = readSource("app/src/main/cpp/src/render/camera.h");
        const usize ft = ch.find("void followTarget(");
        check(ft != std::string::npos, "followTarget на месте");
        if (ft != std::string::npos)
            check(ch.substr(ft, 200).find("if (debugCamera_) return;") != std::string::npos,
                  "followTarget сама отказывается двигать прибитую камеру");
    }

    // Хост ставит камеру классом движка, а не собирает матрицу вида
    // рядом с ним.
    const std::string v = readSource("tools/vkcheck/vkcheck.cpp");
    if (!v.empty()) {
        check(v.find("cam.setDebugCamera(eye, yaw, pitch)") != std::string::npos,
              "хост ставит камеру классом движка");
        check(v.find("glm::lookAt(eye, eye + cam.forward()") == std::string::npos,
              "второго владельца камеры на хосте не осталось");
    }
}

void testDebugShadingWired() {
    group("рендер: отладочные виды террейна");

    // Три звена одной цепочки: настройка в файле, её передача в
    // камеру и разбор номера в шейдере. Рвётся любое — и вид молча
    // перестаёт включаться, а узнать об этом можно только собрав APK
    // и не увидев разницы на экране.
    const std::string set = readSource("app/src/main/cpp/src/config/settings.cpp");
    const std::string cam = readSource("app/src/main/cpp/src/render/camera.h");
    const std::string rs  = readSource("app/src/main/cpp/src/render/render_system.cpp");
    const std::string fr  = readSource("app/src/main/cpp/shaders/voxel.frag");
    if (set.empty() || cam.empty() || rs.empty() || fr.empty()) {
        check(true, "исходники не найдены, проверка пропущена");
        return;
    }

    check(set.find("\"debug_shading\"") != std::string::npos,
          "ключ debug_shading читается и пишется в settings.cfg");
    // Настройка обязана доходить до камеры. Выражение с тех пор
    // раздвоилось: пока идёт развёртка по проходам, вид задаёт она
    // (одна из её ступеней меряет ландшафт с ранним выходом из
    // фрагментного шейдера). Но вне развёртки источник по-прежнему
    // один — settings.cfg.
    {
        const usize d = rs.find("setDebugShading");
        check(d != std::string::npos, "система рендера ставит номер вида");
        if (d != std::string::npos) {
            const std::string w = rs.substr(d, 220);
            check(w.find("settings_->debugShading") != std::string::npos,
                  "и вне развёртки берёт его из настроек движка");
        }
    }
    check(cam.find("(f32)debugShading_") != std::string::npos,
          "камера кладёт номер в свободную компоненту screenSize.z");
    check(fr.find("cam.screenSize.z") != std::string::npos,
          "шейдер террейна разбирает номер из screenSize.z");
    check(fr.find("vShade.y") != std::string::npos && fr.find("vShade.x") != std::string::npos,
          "виды показывают открытость неба и затенение углов");

    // Ноль обязан остаться обычной картинкой, иначе игра всегда
    // рисует отладку.
    const usize dv = fr.find("bool debugView(");
    check(dv != std::string::npos, "разбор вида вынесен в отдельную функцию");
    if (dv != std::string::npos) {
        const std::string body = fr.substr(dv, 900);
        check(body.find("else return false;") != std::string::npos,
              "неизвестный номер (в том числе 0) оставляет обычный расчёт");
    }
}

// ------------------------------------------------------------
// Порядок проходов кадра
//
// Порядок, в котором рисуются проходы, — не вкусовщина: из него прямо
// следуют две вещи, и обе видны на экране или в журнале.
//
// 1. Небо закрывает ВЕСЬ экран. Пока оно рисовалось первым и с
//    выключенной проверкой глубины, его фрагментный шейдер считался
//    для каждого пикселя, включая те, которые потом закрывал
//    ландшафт. Кадр tools/vkcheck: 323777 пикселей геометрии из
//    504000, то есть закрыто 64%. Шейдер неба при этом в десять раз
//    дороже ровной заливки той же площади (polygon --gpubench на кадре
//    2306x1080: 8.08 мс против 0.78 мс). Журнал с устройства
//    подтверждает, что кадр упирается именно во фрагменты, а не в
//    геометрию: 1884 индекса в диагностической сборке и 154380 в
//    обычной дают одно и то же время рисования, 19 мс.
//
// 2. Вода НЕ пишет глубину — иначе смешивание не складывается. Пока
//    она рисовалась до мобов, NPC, предметов и травы, любая такая
//    сущность под водой проходила проверку глубины (вода её не
//    заняла) и оказывалась нарисованной ПОВЕРХ водной глади.
//
// Отсюда единственно верный порядок: всё непрозрачное, затем небо,
// затем полупрозрачное. Проверяется он по исходнику — кадр целиком на
// хосте не собрать, там нужен весь RenderSystem с Vulkan, — но
// проверяется именно как порядок, а не как наличие строк.
// ------------------------------------------------------------
// ------------------------------------------------------------
// Раскладка кадра по проходам: чем меряем
// ------------------------------------------------------------
//
// Журнал с устройства говорил «GPU 10.9 мс» и молчал о том, на что
// они ушли. Без этого числа по проходам любое решение об архитектуре
// рендера — догадка: диагностическая сцена с 1884 индексами и обычный
// мир со 154344 стоили одинаково, значит дело не в геометрии, а в чём
// именно — сказать было нечем.
//
// Проверяется не «время правильное» (его знает только устройство), а
// то, что измерительная обвязка не врёт: метки расставлены по всем
// проходам, в порядке перечисления, после самих проходов, и ни одна
// не теряется, когда проход выключен.
void testFrameGpuBreakdown() {
    group("рендер: замер кадра по проходам");

    const std::string ctxh = readSource("app/src/main/cpp/src/vk/vk_context.h");
    const std::string ctxc = readSource("app/src/main/cpp/src/vk/vk_context.cpp");
    const std::string rs   = readSource("app/src/main/cpp/src/render/render_system.cpp");
    if (ctxh.empty() || ctxc.empty() || rs.empty()) {
        check(true, "исходники не найдены, проверка пропущена");
        return;
    }
    const usize NONE = std::string::npos;

    // ---- 1. Порядок в перечислении ----
    const usize e0 = ctxh.find("enum class GpuPass");
    check(e0 != NONE, "проходы перечислены в vk::Context");
    if (e0 == NONE) return;
    const usize e1 = ctxh.find("};", e0);
    const std::string decl = stripComments(ctxh.substr(e0, e1 - e0));

    std::vector<std::string> passes;
    {
        // Имена между «{» и «Count».
        usize b = decl.find('{');
        std::string cur;
        for (usize i = b + 1; i < decl.size(); ++i) {
            const char c = decl[i];
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) { cur.push_back(c); continue; }
            if (!cur.empty()) {
                if (cur == "Count") break;
                passes.push_back(cur);
                cur.clear();
            }
            if (c == '=') {   // «Terrain = 0» — пропускаем число
                while (i < decl.size() && decl[i] != ',') ++i;
            }
        }
    }
    check(passes.size() >= 5, "проходов объявлено достаточно");
    if (passes.size() < 5) return;

    // ---- 2. Каждый проход размечен, ровно один раз, в том же порядке ----
    const usize body = rs.find("void RenderSystem::render(");
    const usize bodyEnd = body == NONE ? NONE : rs.find("\n}\n", body);
    check(body != NONE && bodyEnd != NONE, "RenderSystem::render на месте");
    if (body == NONE || bodyEnd == NONE) return;
    const std::string win = rs.substr(body, bodyEnd - body);

    usize prev = 0;
    for (const auto& name : passes) {
        const std::string mark = "markPass(Pass::" + name + ")";
        const usize at = win.find(mark);
        if (at == NONE) {
            std::printf("       проход «%s» не размечен\n", name.c_str());
            check(false, "у каждого прохода есть своя метка");
            return;
        }
        if (win.find(mark, at + 1) != NONE) {
            std::printf("       проход «%s» размечен дважды\n", name.c_str());
            check(false, "у каждого прохода есть своя метка");
            return;
        }
        if (at < prev) {
            std::printf("       проход «%s» размечен не по порядку\n", name.c_str());
            check(false, "метки идут в порядке перечисления");
            return;
        }
        prev = at;
    }
    check(true, "у каждого прохода есть своя метка");
    check(true, "метки идут в порядке перечисления");

    // ---- 3. Метка стоит ПОСЛЕ работы прохода ----
    //
    // Метка перед проходом измерила бы предыдущий, и вся раскладка
    // оказалась бы сдвинутой на один проход. Сверяем по паре, которую
    // ни с чем не спутать: небо — один вызов.
    const usize skyDraw = win.find("skybox_.render");
    const usize skyMark = win.find("markPass(Pass::Sky)");
    check(skyDraw != NONE && skyMark != NONE && skyDraw < skyMark,
          "метка ставится после команд прохода, а не до");

    // ---- 4. Каждый проход выключаем отдельно ----
    for (const auto& name : passes) {
        if (win.find("on(Pass::" + name + ")") == NONE) {
            std::printf("       проход «%s» нельзя выключить\n", name.c_str());
            check(false, "каждый проход можно выключить маской");
            return;
        }
    }
    check(true, "каждый проход можно выключить маской");

    // Выключение ландшафта не должно останавливать отбор: он ставит
    // чанкам целевой уровень и заказывает меши. Иначе выключённый
    // проход менял бы не цену рисования, а поведение всего потокового
    // конвейера, и разность времён была бы разностью разных миров.
    check(win.find("cullOnly(") != NONE,
          "с выключенным ландшафтом отбор всё равно идёт");

    // ---- 5. Пропущенная метка не теряет весь кадр ----
    //
    // Запрос, сброшенный vkCmdResetQueryPool и ни разу не записанный,
    // делает ВСЮ выборку «ещё не готовой»: вместе с проходом пропало
    // бы и время кадра целиком. Поэтому markPass дописывает пропуски,
    // а endFrame добивает хвост.
    const usize mp = ctxc.find("void Context::markPass(");
    check(mp != NONE, "markPass реализован");
    if (mp != NONE) {
        const std::string mpw = ctxc.substr(mp, ctxc.find("\n}\n", mp) - mp);
        check(mpw.find("while (passMarks_ <= want)") != NONE,
              "markPass дописывает пропущенные метки");
    }
    const usize ef = ctxc.find("void Context::endFrame(");
    check(ef != NONE, "endFrame реализован");
    if (ef != NONE) {
        const std::string efw = ctxc.substr(ef, ctxc.find("\n}\n", ef) - ef);
        check(efw.find("passMarks_ < GPU_PASSES") != NONE,
              "endFrame добивает хвост меток");
        // ...но только пока метки вообще ставятся. Сбрасывается и
        // читается ровно столько запросов, сколько записывается
        // (stampsUsed), и дописывать хвост при выключенных метках
        // значило бы писать в запрос, который никто не сбрасывал.
        check(efw.find("passTiming_ && passMarks_") != NONE,
              "и только когда метки включены");
    }

    // ---- 5а. Метки внутри прохода отключаемы и выключены ----
    //
    // На устройстве они стоили двух миллисекунд из одиннадцати: та же
    // диагностическая сцена шла 10.8..11.3 мс без них и 12.7..13.3 мс
    // с ними. Плиточный GPU откладывает фрагментную работу прохода
    // рендера целиком, и метка посреди прохода заставляет его эту
    // работу разорвать. Толку при этом ноль: весь кадр собирался в
    // первой метке, остальные показывали ноль.
    check(ctxh.find("void setPassTiming(bool on)") != NONE,
          "метки внутри прохода можно выключить");
    check(ctxc.find("if (!passTiming_ ||") != NONE,
          "и выключенные они ничего не пишут");
    // Отладка кадра — настройки движка (config/engine_settings.h).
    const std::string cfgh = readSource("app/src/main/cpp/src/config/engine_settings.h");
    if (!cfgh.empty()) {
        const usize g = cfgh.find("bool gpuPassTiming");
        check(g != NONE, "настройка меток по проходам есть");
        if (g != NONE) {
            const std::string line = cfgh.substr(g, cfgh.find(';', g) - g);
            check(line.find("false") != NONE, "и по умолчанию выключена");
        }
    }

    // ---- 5б. Развёртка меряет вычитанием, а не метками ----
    const std::string sw = readSource("app/src/main/cpp/src/render/pass_sweep.h");
    const std::string swc =
        readSource("app/src/main/cpp/src/render/pass_sweep.cpp");
    check(!sw.empty(), "развёртка по проходам есть");
    if (!sw.empty()) {
        // Маски ступеней — данные: их порядок, вложенность и то, что
        // подпись совпадает с проходом, сверяет engine_tests
        // (testPassSweepMasks). Здесь — только что маски пишутся через
        // passBit, а не числами: числа разъехались с проходами, когда
        // убрали проход травы, а текстовая проверка держала их такими.
        const usize st = sw.find("STEPS[] = {");
        check(st != NONE, "комбинации перечислены");
        if (st != NONE) {
            const std::string body = sw.substr(st, sw.find("\n    };", st) - st);
            check(body.find("{ 0x") == NONE,
                  "маски ступеней пишутся через passBit, а не числами");
        }
        check(sw.find("WARMUP_SEC") != NONE,
              "первые кадры после смены маски выбрасываются");

        // ---- Накопительный ярус ----
        //
        // Выключение проходов ПО ОДНОМУ на устройстве дало сумму
        // 1.76 мс при том, что выключение всего разом снимает 10.06.
        // Расхождение в восемь миллисекунд — изъян способа, а не шум:
        // небо рисуется последним и с проверкой глубины, поэтому
        // забирает себе ровно те пиксели, которые не закрыл ландшафт.
        // Убери ландшафт — кадр не подешевеет, и его цена окажется
        // невидимой.
        //
        // Лечится это накопительным ярусом: от пустого кадра вверх, по
        // проходу за шаг. Разность соседних строк — то, что добавил
        // очередной проход поверх уже нарисованного, и подменять там
        // некому.
        check(sw.find("CUMUL_FIRST") != NONE && sw.find("CUMUL_LAST") != NONE,
              "накопительный ярус в наборе размечен");

        // ---- Ландшафт разбит надвое ----
        //
        // Накопительная лестница показала: ландшафт стоит 8.43 мс из
        // 9.95 мс всего рисования, то есть 85%. Дальше вопрос один —
        // это растеризация или математика фрагмента, — и выключить
        // «освещение, но не рисование» нечем. Зато есть ранний выход
        // из voxel.frag по debug_shading: вид 1 отдаёт цвет вершины и
        // ничего больше. Разность двух ступеней с одной маской и есть
        // цена всей математики фрагмента.
        check(sw.find("u8          shading;") != NONE,
              "у ступени есть отладочный вид террейна");

        // Во время развёртки вид задаёт она, а не settings.cfg:
        // иначе ступень «без света» рисовала бы обычную картинку.
        const std::string rss =
            readSource("app/src/main/cpp/src/render/render_system.cpp");
        if (!rss.empty()) {
            const usize d = rss.find("setDebugShading");
            check(d != NONE, "отладочный вид ставится");
            if (d != NONE) {
                const std::string w = rss.substr(d, 200);
                check(w.find("passSweep_.active()") != NONE,
                      "и во время развёртки его задаёт она");
            }
        }

        // ---- Ярус «проход в одиночку» ----
        //
        // Накопительная разность верна, пока проходы складываются.
        // Замер 11.14 -> 9.89 показал, что не всегда: ландшафт
        // подешевел на 2.09 мс, а приписанная небу разность выросла на
        // 1.08 — при том, что sky.frag стал МЕНЬШЕ и делает на одно
        // умножение меньше. Дорожать ему было не с чего; значит
        // разность переложила часть стоимости на соседа и не сказала
        // об этом.
        //
        // Лечится третьим ярусом: проход рисуется ОДИН, поверх пустого
        // кадра. Закрывать его пикселям нечем, и цена — это просто
        // «сколько стало» минус «пустой кадр», без чужих разностей.
        check(sw.find("SOLO_FIRST") != NONE, "ярус «в одиночку» размечен");
        if (!swc.empty()) {
            // Одиночную ступень нельзя печатать формулой «опорное
            // минус эта строка»: она мерит не то, чего не хватает
            // кадру, а то, что стоит сам проход. Ярус выключения по
            // одному обязан останавливаться на SOLO_FIRST.
            const usize offLoop  = swc.find("i = CUMUL_LAST + 1");
            const usize soloLoop = swc.find("i = SOLO_FIRST");
            check(offLoop != NONE && soloLoop != NONE && offLoop < soloLoop,
                  "у одиночного яруса свой цикл печати");
            if (offLoop != NONE)
                check(swc.compare(offLoop, 40, "i = CUMUL_LAST + 1; i < SOLO_FIRST") == 0
                          || swc.find("i < SOLO_FIRST", offLoop) < swc.find(';', soloLoop),
                      "выключение по одному не захватывает одиночные ступени");
            if (soloLoop != NONE) {
                const std::string w = swc.substr(soloLoop, 300);
                check(w.find("- empty") != NONE,
                      "одиночная ступень считается от пустого кадра");
                check(w.find("base -") == NONE,
                      "а не разностью с опорным");
            }
        }

        // ---- Ярус «дальние первыми»: сколько экономит ранний тест ----
        //
        // Перекрытие ландшафта — главный оставшийся вопрос аудита, и
        // счётчика перекрытых фрагментов у нас не будет. Зато есть
        // способ увидеть ту же величину косвенно: нарисовать тот же
        // ландшафт от ДАЛЬНЕГО к ближнему. Картинка не изменится
        // (геометрия непрозрачная, тест глубины включён), а ранний
        // тест перестанет отбрасывать закрытые фрагменты — ближнее
        // рисуется последним. Разница и есть то, что он экономит.
        check(sw.find("ORDER_FIRST") != NONE, "ярус «дальние первыми» размечен");
        check(sw.find("u8          farFirst;") != NONE,
              "у ступени есть порядок непрозрачных чанков");
        if (!swc.empty()) {
            const usize orderLoop = swc.find("i = ORDER_FIRST");
            check(orderLoop != NONE, "у яруса свой цикл печати");
            if (orderLoop != NONE) {
                const std::string w = swc.substr(orderLoop, 400);
                check(w.find("CUMUL_FIRST + (i - ORDER_FIRST)") != NONE,
                      "печатается против своей пары, а не против опорного");
            }
            // Одиночный ярус не должен захватывать ступени порядка.
            check(swc.find("i = SOLO_FIRST; i < ORDER_FIRST") != NONE,
                  "ярус «в одиночку» останавливается на ORDER_FIRST");
        }
        {
            const std::string rs2 =
                readSource("app/src/main/cpp/src/render/render_system.cpp");
            const std::string cr =
                readSource("app/src/main/cpp/src/render/chunk_renderer.h");
            if (!rs2.empty())
                check(rs2.find("setFarFirst(passSweep_.farFirst())") != NONE,
                      "порядок задаёт только развёртка");
            if (!cr.empty())
                check(cr.find("bool farFirst_ = false;") != NONE,
                      "по умолчанию — от ближнего к дальнему");
        }

        // ---- Пустой кадр: нижний предел ----
        //
        // Первый замер на устройстве дал сумму всех проходов 1.5 мс
        // из 10.8 — девять миллисекунд ни на что. Без кадра, в
        // котором не нарисовано НИЧЕГО, нельзя отличить «рисование
        // дешёвое» от «мерим не рисование».
        // Сама ступень и её место — testPassSweepMasks в engine_tests.

        // ---- Чередование кругов ----
        //
        // Два круга подряд дали по одному проходу 0.56 и 1.36 мс.
        // Такой разброс — не выборочный шум на трёх сотнях кадров, а
        // нагрев телефона. Комбинации обязаны чередоваться и набирать
        // время по многу раз вперемешку.
        check(sw.find("ROUNDS") != NONE, "набор проходится несколько раз");
        const usize r = sw.find("ROUNDS = ");
        if (r != NONE) {
            int rounds = 0;
            if (std::sscanf(sw.c_str() + r + 9, "%d", &rounds) == 1)
                check(rounds >= 3, "кругов достаточно, чтобы размазать нагрев");
        }
        if (!swc.empty()) {
            // Шаг обязан меняться раньше круга: иначе это не
            // чередование, а те же блоки подряд.
            const usize inc = swc.find("++step_");
            const usize rnd = swc.find("++round_");
            check(inc != NONE && rnd != NONE && inc < rnd,
                  "комбинации чередуются, а не идут блоками подряд");
            // Накопители — по комбинации, а не одно общее число:
            // иначе круги не сложить.
            check(swc.find("sum_[step_]") != NONE,
                  "время копится по каждой комбинации отдельно");
        }
    }

    // ---- 5в. Автовыход по завершении замера ----
    //
    // Держать игру открытой после замера значит греть телефон и
    // портить следующий. Выход обязан идти ОБЫЧНЫМ путём — через
    // wantQuit: по дороге журнал копируется в буфер обмена, и руками
    // остаётся только запустить и подождать.
    if (!cfgh.empty()) {
        const usize e = cfgh.find("bool exitAfterSweep");
        check(e != NONE, "автовыход по завершении замера есть");
        if (e != NONE) {
            const std::string line = cfgh.substr(e, cfgh.find(';', e) - e);
            check(line.find("false") != NONE,
                  "и по умолчанию выключен: замер движка на телефоне — дело полигона");
        }
    }
    const std::string mainSrc = readSource("app/src/main/cpp/src/main.cpp");
    if (!mainSrc.empty()) {
        // Ищем именно ветку выхода, а не строку в журнале: имя
        // настройки встречается в файле дважды.
        const usize q = mainSrc.find("if (cfg::settingsConst().exitAfterSweep)");
        check(q != NONE, "цикл кадров смотрит на настройку автовыхода");
        if (q != NONE) {
            // Выход обязан идти через wantQuit, а не через
            // ANativeActivity_finish напрямую: иначе не отработает
            // leaveWindow, и журнал не попадёт в буфер обмена.
            const std::string w = mainSrc.substr(q, 400);
            check(w.find("wantQuit = true") != NONE,
                  "и выходит обычным путём, с копированием журнала");
            check(w.find("ANativeActivity_finish") == NONE,
                  "а не закрывает окно в обход onWindowTerm");
        }
        // Сам путь wantQuit обязан копировать журнал — иначе автовыход
        // отнимает у замера его результат.
        const usize term = mainSrc.find("void leaveWindow(bool deferSave");
        check(term != NONE, "уход из игры собран в leaveWindow");
        if (term != NONE) {
            const std::string tw = mainSrc.substr(term, 3000);
            check(tw.find("copyFileToClipboard") != NONE,
                  "на выходе журнал копируется в буфер обмена");
            const usize cp = tw.find("copyFileToClipboard");
            const usize guard = tw.rfind("crash::enabled()", cp);
            check(guard != NONE && cp - guard < 200,
                  "но только если журнал ведётся на момент выхода");
        }
    }
    // Пока идёт развёртка, маску задаёт она, а не настройка: два
    // источника на одно поле спорили бы, и замер сравнивал бы не то.
    check(win.find("passSweep_.active() ? passSweep_.mask()") != NONE,
          "во время развёртки маску задаёт она");

    // ---- 6. Пул рассчитан на все метки ----
    check(ctxh.find("STAMPS_PER_FRAME = 2 + GPU_PASSES") != NONE,
          "меток на кадр хватает на начало, конец и все проходы");
    check(ctxc.find("qi.queryCount = MAX_FRAMES * STAMPS_PER_FRAME") != NONE,
          "пул запросов создаётся под это число");

    // ---- 7. Маска по умолчанию — все проходы ----
    const std::string cfg = readSource("app/src/main/cpp/src/config/engine_settings.h");
    if (!cfg.empty()) {
        const usize m = cfg.find("renderPasses");
        check(m != NONE, "маска проходов есть в настройках");
        if (m != NONE) {
            const std::string line = cfg.substr(m, cfg.find(';', m) - m);
            check(line.find("0x3F") != NONE,
                  "и по умолчанию включены все шесть");
        }
    }
}

void testFramePassOrder() {
    group("рендер: порядок проходов кадра");

    const std::string rs = readSource("app/src/main/cpp/src/render/render_system.cpp");
    const std::string sb = readSource("app/src/main/cpp/src/render/skybox.cpp");
    if (rs.empty() || sb.empty()) {
        check(true, "исходники не найдены, проверка пропущена");
        return;
    }

    const usize body = rs.find("void RenderSystem::render(");
    check(body != std::string::npos, "RenderSystem::render на месте");
    if (body == std::string::npos) return;
    // Окно — до конца функции, а не «столько-то символов»: тело растёт
    // вместе с объяснениями в комментариях, и счёт символов протухает
    // молча, превращая проверку порядка в проверку «строка не найдена».
    const usize bodyEnd = rs.find("\n}\n", body);
    check(bodyEnd != std::string::npos, "конец RenderSystem::render найден");
    if (bodyEnd == std::string::npos) return;
    const std::string win = rs.substr(body, bodyEnd - body);

    auto at = [&](const char* what) { return win.find(what); };

    // Модели потребителя — существа, предметы, снаряды — кадр рисует
    // слоем сцены (render/scene_layer.h): непрозрачное слоя идёт тем же
    // местом, что шли они сами, свечение — тем же, что шло свечение.
    const usize opaque   = at("chunkRenderer_.renderOpaque");
    const usize models   = at("layer_->renderOpaque");
    const usize npc = models, mob = models, proj = models, item = models;
    const usize glow     = at("layer_->renderTransparent");
    const usize sky      = at("skybox_.render");
    const usize blended  = at("chunkRenderer_.renderBlended");
    const usize outline  = at("blockOutline_.render");
    const usize ui       = at("overlay_(ctx)");
    {
        // А внутри слоя Galdhold — все четыре рода моделей.
        const std::string el = readSource("app/src/main/cpp/src/render/entity_layer.cpp");
        const usize ro = el.find("u32 EntityLayer::renderOpaque(");
        const std::string body = ro == std::string::npos ? std::string()
                               : el.substr(ro, el.find("\n}\n", ro) - ro);
        check(body.find("npc_.render(") != std::string::npos &&
              body.find("mob_.render(") != std::string::npos &&
              body.find("proj_.renderOpaque(") != std::string::npos &&
              body.find("item_.render(") != std::string::npos,
              "слой Galdhold рисует жителей, мобов, снаряды и предметы непрозрачными");
    }

    const usize NONE = std::string::npos;
    check(opaque != NONE && sky != NONE && blended != NONE,
          "оба прохода ландшафта и небо на месте");
    if (opaque == NONE || sky == NONE || blended == NONE) return;

    // Непрозрачное — до неба.
    check(opaque < sky,  "ландшафт рисуется до неба");
    check(npc    < sky,  "NPC рисуются до неба");
    check(mob    < sky,  "мобы рисуются до неба");
    check(proj   < sky,  "снаряды рисуются до неба");
    check(item   < sky,  "предметы рисуются до неба");

    // Полупрозрачное — после неба, и после всего непрозрачного.
    check(sky < blended, "небо рисуется до воды");
    check(mob < blended && npc < blended && item < blended,
          "вода рисуется после непрозрачных сущностей");
    // Свечение (дождь, снег, осколки, огоньки заклинаний) — после
    // неба и воды. Оно не пишет глубину, и небо, нарисованное позже,
    // затирало капли на фоне неба: дождь шёл только на фоне земли.
    check(glow != NONE, "полупрозрачное свечение рисуется отдельно");
    check(sky < glow, "свечение рисуется после неба");
    check(blended < glow, "и после воды — вода не блёкнет над каплями");
    check(glow < outline, "контур блока — после свечения");
    check(blended < outline, "контур блока — после воды");
    check(outline < ui, "интерфейс рисуется последним");

    // Само небо: проверка глубины включена, запись выключена. Без
    // проверки порядок бессмыслен — небо затрёт собой всё, что
    // нарисовано раньше.
    // Окно — снова до конца функции, а не «столько-то байт». В первый
    // раз тут стояло 1600 байт, и проверка развалилась молча: объяснение
    // рядом с флагами написано кириллицей, а это два байта на букву, и
    // нужная строка оказалась на 1599-м.
    const usize pipe = sb.find("bool Skybox::init(");
    check(pipe != NONE, "описание конвейера неба на месте");
    if (pipe != NONE) {
        const usize pipeEnd = sb.find("\n}\n", pipe);
        const std::string pwin = sb.substr(pipe, pipeEnd == NONE ? 4000
                                                                 : pipeEnd - pipe);
        check(pwin.find("d.depthTest    = true;") != NONE,
              "у неба включена проверка глубины");
        check(pwin.find("d.depthWrite   = false;") != NONE,
              "и выключена запись глубины");
    }

    // Вершинный шейдер неба обязан класть z на дальнюю плоскость: при
    // обратной глубине это z = 0, и GREATER_OR_EQUAL пропускает небо
    // ровно там, где глубина осталась очищенной (в 0).
    const std::string skyVert = readSource("app/src/main/cpp/shaders/sky.vert");
    if (!skyVert.empty())
        check(skyVert.find("uv * 2.0 - 1.0, 0.0, 1.0") != NONE,
              "небо лежит на дальней плоскости (z = 0, обратная глубина)");

    // ---- Обратная глубина (проверяющий #177) ----
    //
    // С дальней плоскостью за кругом подгрузки мир рисуется дальше 512
    // блоков, и прямая глубина там давала шаг около блока: трава, край
    // воды и листва вдали мерцали. Обратная — ближняя плоскость 1,
    // дальняя 0 — отдаёт густые у нуля разряды float дальним
    // поверхностям. Проверка — расчётом глубины, как её запишет D32F:
    // две плоскости в четверти блока друг от друга вдали различимы.
    {
        render::Camera cam;
        cam.setAspect(2.f);
        cam.setFarPlane(4096.f);
        const glm::mat4 p = cam.projection();
        auto depth = [&](f32 d) {
            const glm::vec4 c = p * glm::vec4(0.f, 0.f, -d, 1.f);
            return (f32)(c.z / c.w);
        };
        const f32 nearD = depth(0.11f), farD = depth(4000.f);
        // Прежняя прямая глубина у тех же плоскостей — для сравнения.
        const glm::mat4 old = glm::perspective(glm::radians(70.f), 2.f, 0.1f, 4096.f);
        auto oldDepth = [&](f32 d) {
            const glm::vec4 c = old * glm::vec4(0.f, 0.f, -d, 1.f);
            return (f32)(c.z / c.w);
        };
        // С шагом в четверть блока от 512 до 2048: каждая следующая
        // плоскость дальше предыдущей и по глубине.
        u32 steps = 0, ordered = 0, oldOrdered = 0;
        for (f32 d = 512.f; d < 2048.f; d += 0.25f) {
            ++steps;
            ordered += depth(d) > depth(d + 0.25f) ? 1u : 0u;
            oldOrdered += oldDepth(d) < oldDepth(d + 0.25f) ? 1u : 0u;
        }
        check(nearD > farD && nearD > 0.9f && farD >= 0.f && farD < 0.001f,
              "обратная глубина: ближнее — к 1, дальнее — к 0");
        char m[200];
        std::snprintf(m, sizeof(m), "в 512–2048 блоках плоскости через четверть блока различимы и по порядку: "
                      "%u из %u (прямая глубина — %u)", ordered, steps, oldOrdered);
        check(ordered == steps && oldOrdered * 2 < steps, m);
    }
    const std::string pipeSrc = readSource("app/src/main/cpp/src/vk/vk_pipeline.cpp");
    const std::string pipeH = readSource("app/src/main/cpp/src/vk/vk_pipeline.h");
    const std::string ctxSrc = readSource("app/src/main/cpp/src/vk/vk_context.cpp");
    const std::string shadow = readSource("app/src/main/cpp/src/render/shadow_map.cpp");
    check(pipeSrc.find("dss.depthCompareOp   = d.depthCompare;") != NONE &&
              pipeH.find("VkCompareOp           depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;") != NONE,
          "конвейеры сцены сравнивают GREATER_OR_EQUAL");
    usize clearZero = 0;
    for (usize i = 0; (i = ctxSrc.find("depthStencil = { 0.0f, 0 }", i)) != NONE; ++i) ++clearZero;
    check(clearZero == 2 && ctxSrc.find("depthStencil = { 1.0f, 0 }") == NONE,
          "глубина сцены и итогового прохода очищается в 0");
    usize lessShadow = 0;
    for (usize i = 0; (i = shadow.find("d.depthCompare = VK_COMPARE_OP_LESS_OR_EQUAL;", i)) != NONE; ++i)
        ++lessShadow;
    check(lessShadow == 3 && shadow.find("clear.depthStencil = { 1.f, 0 };") != NONE,
          "карта теней — прямая глубина: три её конвейера LESS_OR_EQUAL, очистка в 1");
}

// ------------------------------------------------------------
// Настройки графики: пределы, пресеты, файл, производные величины
// ------------------------------------------------------------
void testGraphicsSettingsModel() {
    group("графика: пределы, пресеты, файл настроек");
    using namespace config;

    // ---- 1. По умолчанию — High с автонастройкой ----
    {
        const GraphicsSettings g{};
        check(g.preset == GraphicsPreset::High && matchesLevel(g, QualityLevel::High),
              "пресет по умолчанию — High, поля — ровно его");
        check(g.autoTune && g.tuneDepth == 0,
              "автонастройка по умолчанию включена и ничего не снимала");
        check(g.isValid(), "значения по умолчанию допустимы");
        check(g.fov == 70.f && g.renderScale == 100 && g.viewDistance == 7,
              "угол 70°, полное разрешение, дальность 7");
    }

    // ---- 2. Пределы ----
    {
        GraphicsSettings g;
        g.fov = 10.f; g.renderScale = 42; g.brightness = 3.f; g.viewDistance = 99;
        g.tuneDepth = -4;
        g.shadows = (ShadowQuality)77; g.antiAliasing = (AntiAliasing)200;
        check(!g.isValid(), "значения за пределами ловятся проверкой");
        g.clamp();
        check(g.fov == FOV_MIN && g.renderScale == RENDER_SCALE_MIN &&
              g.brightness == BRIGHTNESS_MAX && g.viewDistance == VIEW_DISTANCE_SAFE &&
              g.tuneDepth == 0,
              "числа прижаты к пределам; дальность без замера — до прежних 12");
        check(g.shadows == ShadowQuality::High && g.antiAliasing == AntiAliasing::Msaa4,
              "перечисления — к последнему допустимому");
        check(g.isValid(), "после прижатия всё допустимо");
        g.renderScale = 73; g.clamp();
        check(g.renderScale == 75, "разрешение — по сетке в 5%");
        g.fov = std::nanf(""); g.brightness = std::nanf(""); g.clamp();
        check(g.fov == FOV_DEFAULT && g.brightness == 1.f, "мусор вместо числа — к умолчанию");
    }

    // ---- 2а. Предел дальности — по мини-замеру первого запуска ----
    {
        GraphicsSettings g;
        check(g.viewDistanceLimit == 0 && g.viewDistanceMax() == VIEW_DISTANCE_SAFE,
              "без замера ползунок — до VIEW_DISTANCE_SAFE");
        g.viewDistanceLimit = 20; g.viewDistance = 99; g.clamp();
        check(g.viewDistanceMax() == 20 && g.viewDistance == 20,
              "замер дал 20 — ползунок и дальность до 20");
        g.viewDistanceLimit = 40; g.clamp();
        check(g.viewDistanceLimit == VIEW_DISTANCE_MAX && g.viewDistanceMax() == 32,
              "выше 32 — не бывает");
        g.viewDistance = 32;
        check(g.isValid(), "32 при пределе 32 допустимо");
        g.viewDistanceLimit = 5; g.clamp();
        check(g.viewDistanceLimit == VIEW_DISTANCE_SAFE && g.viewDistance == VIEW_DISTANCE_SAFE,
              "ниже прежних 12 замер не опускает");
        g.worldMemoryMb = -3; g.clamp();
        check(g.worldMemoryMb == 0, "потолок мира не отрицательный");
        GraphicsSettings h;
        h.viewDistanceLimit = 0; h.viewDistance = 16;
        check(!h.isValid(), "без замера 16 недопустимо");
    }

    // ---- 2б. «Дальше предела» (тяжёлая нагрузка) — до предела памяти ----
    {
        GraphicsSettings g;
        g.viewDistanceLimit = 20; g.worldMemoryMb = 600;
        g.viewDistanceFarLimit = 48; g.worldMemoryFarMb = 2400;
        check(g.heavyFarView && !g.farView() && g.viewDistanceMax() == 20 &&
                  g.worldMemoryMbNow() == 600,
              "кнопка выключена — тумблер не действует, пределы обычные");
        g.heavyLoad = true;
        check(g.farView() && g.viewDistanceMax() == 48 && g.worldMemoryMbNow() == 2400,
              "кнопка и тумблер — дальность и потолок мира до предела памяти");
        g.viewDistance = 99; g.clamp();
        check(g.viewDistance == 48 && g.isValid(), "дальность — не выше предела памяти");
        g.heavyFarView = false; g.clamp();
        check(g.viewDistanceMax() == 20 && g.viewDistance == 20 && g.worldMemoryMbNow() == 600,
              "тумблер выключен — обычные пределы");
        g.heavyFarView = true; g.viewDistance = 48;
        g.heavyLoad = false; g.clamp();
        check(g.heavyFarView && g.viewDistance == 20 && g.viewDistanceMax() == 20,
              "кнопка выключена — обычные пределы, выбор тумблера цел");
        g.heavyLoad = true; g.viewDistanceFarLimit = 12; g.clamp();
        check(g.viewDistanceMax() == 20, "предел памяти ниже обычного — обычный");
        g.viewDistanceFarLimit = 500; g.clamp();
        check(g.viewDistanceFarLimit == VIEW_DISTANCE_FAR_MAX && g.viewDistanceMax() == VIEW_DISTANCE_FAR_MAX,
              "выше VIEW_DISTANCE_FAR_MAX — не бывает");
        g.viewDistanceFarLimit = 0;
        check(g.viewDistanceMax() == 20, "замера по памяти не было — обычный предел");
        g.worldMemoryFarMb = -1; g.clamp();
        check(g.worldMemoryFarMb == 0, "потолок не отрицательный");
    }

    // ---- 2в. «Без упрощения вдали» — ObjectDetail::Full, общая с «Максимумом» ----
    {
        GraphicsSettings g;
        g.objectDetail = ObjectDetail::Low;
        check(g.heavyFullDetail && g.objectDetailNow() == ObjectDetail::Low,
              "кнопка выключена — выбранная детализация");
        g.heavyLoad = true;
        check(g.objectDetailNow() == ObjectDetail::Full && g.objectDetail == ObjectDetail::Low,
              "кнопка и тумблер — полная модель вдали, выбор игрока цел");
        g.heavyFullDetail = false;
        check(g.objectDetailNow() == ObjectDetail::Low, "тумблер выключен — выбранная");
        g.objectDetail = ObjectDetail::Full;
        g.clamp();
        check(g.isValid() && g.objectDetail == ObjectDetail::Full,
              "Full — третье значение «Детализации» в выборе игрока (с «Максимумом»)");
    }

    // ---- 2г. «Шире живой мир» — только под кнопкой; тумблер — в игровых настройках ----
    {
        Settings s;
        check(s.heavyWideWorld && !s.wideWorld(), "кнопка выключена — мир обычный");
        s.graphics.heavyLoad = true;
        check(s.wideWorld(), "кнопка и тумблер — шире");
        s.heavyWideWorld = false;
        check(!s.wideWorld(), "тумблер выключен — обычный");
    }

    // ---- 2д. «Живая вода» — только под кнопкой (решение автора 13 октября 2026) ----
    {
        GraphicsSettings g;
        check(g.heavyLiveWater && !g.liveWater(), "кнопка выключена — вода гладкая");
        g.heavyLoad = true;
        check(g.liveWater(), "кнопка и тумблер — рябь и волны");
        g.heavyLiveWater = false;
        check(!g.liveWater(), "тумблер выключен — гладь");
        applyQualityLevel(g, QualityLevel::High);
        check(!g.heavyLiveWater, "пресет тумблер не трогает — он личный");
    }

    // ---- 3. Пресеты ставят свои значения и честно дешевеют сверху вниз ----
    {
        GraphicsSettings lo, mid, hi;
        applyQualityLevel(lo,  QualityLevel::Low);
        applyQualityLevel(mid, QualityLevel::Medium);
        applyQualityLevel(hi,  QualityLevel::High);
        check(matchesLevel(lo, QualityLevel::Low) && matchesLevel(mid, QualityLevel::Medium) &&
              matchesLevel(hi, QualityLevel::High), "каждый уровень узнаёт свои значения");
        check(!matchesLevel(lo, QualityLevel::High), "и не узнаёт чужие");
        check(lo.renderScale < mid.renderScale && mid.renderScale <= hi.renderScale,
              "разрешение растёт от Low к High");
        check(lo.viewDistance < mid.viewDistance && mid.viewDistance <= hi.viewDistance,
              "дальность растёт от Low к High");
        check(shadowCascades(lo.shadows) <= shadowCascades(mid.shadows) &&
              shadowCascades(mid.shadows) <= shadowCascades(hi.shadows),
              "каскадов теней не меньше на уровне выше");
        check((u8)lo.vegetation < (u8)mid.vegetation && (u8)mid.vegetation <= (u8)hi.vegetation,
              "растительность гуще на уровне выше");
        check(hi.vegetation == VegetationQuality::High &&
              hi.sky == SkyQuality::High && hi.ao == AoQuality::High &&
              hi.lights == LightQuality::High && hi.particles == ParticleQuality::High,
              "High не хуже прежней картинки ни в чём");
        check(lo.shadows == ShadowQuality::Off && lo.antiAliasing == AntiAliasing::Off,
              "Low без теней и сглаживания");

        // Личное пресет не трогает.
        GraphicsSettings g;
        g.fov = 90.f; g.vsync = true; g.brightness = 1.1f;
        g.dynamicRes = DynamicResolution::Performance;
        applyQualityLevel(g, QualityLevel::Low);
        check(g.fov == 90.f && g.vsync && g.brightness == 1.1f &&
              g.dynamicRes == DynamicResolution::Performance,
              "угол, синхронизацию, яркость и динамическое разрешение пресет не трогает");

        g.preset = GraphicsPreset::High; g.autoTune = false; applyPreset(g);
        check(matchesLevel(g, QualityLevel::High) && !g.autoTune,
              "автонастройка — личная: пресет её не трогает");
        g.shadows = ShadowQuality::High; markCustom(g);
        check(g.preset == GraphicsPreset::Custom && g.shadows == ShadowQuality::High,
              "ручная правка — свой набор, значения остаются");
        applyPreset(g);
        check(g.shadows == ShadowQuality::High, "свой набор пресет не перезаписывает");
    }

    // ---- 4. Файл: каждое поле доходит целым ----
    const std::string path = "build/hostcheck/settings_gfx.cfg";
    {
        Settings s;
        GraphicsSettings& g = s.graphics;
        g.preset = GraphicsPreset::Custom;
        g.fov = 83.f; g.renderScale = 65; g.viewDistance = 11; g.vsync = true;
        g.brightness = 0.9f; g.dynamicRes = DynamicResolution::Balanced;
        g.vegetation = VegetationQuality::Low; g.vegetationAnim = false;
        g.sky = SkyQuality::Low;
        g.particles = ParticleQuality::Off; g.ao = AoQuality::Low;
        g.lights = LightQuality::Off; g.shadows = ShadowQuality::High;
        g.antiAliasing = AntiAliasing::Msaa4; g.entityDistance = EntityDistance::Short;
        g.objectDetail = ObjectDetail::Low; g.autoTune = false; g.tuneDepth = 3;
        g.floraFar = true; g.shadowFlora = true;
        g.viewDistanceLimit = 27; g.worldMemoryMb = 700;
        g.heavyFarView = false; g.heavyFullDetail = false; g.heavyLiveWater = false;
        s.heavyWideWorld = false;
        g.viewDistanceFarLimit = 41; g.worldMemoryFarMb = 1900;
        check(s.save(path), "настройки графики записаны");
        Settings back;
        check(back.load(path), "и прочитаны");
        const GraphicsSettings& b = back.graphics;
        check(b.preset == g.preset && std::fabs(b.fov - g.fov) < 1e-3f &&
              b.renderScale == g.renderScale && b.viewDistance == g.viewDistance &&
              b.vsync == g.vsync && std::fabs(b.brightness - g.brightness) < 1e-3f &&
              b.dynamicRes == g.dynamicRes && b.vegetation == g.vegetation &&
              b.vegetationAnim == g.vegetationAnim && b.sky == g.sky &&
              b.particles == g.particles && b.ao == g.ao && b.lights == g.lights &&
              b.shadows == g.shadows && b.antiAliasing == g.antiAliasing &&
              b.entityDistance == g.entityDistance && b.objectDetail == g.objectDetail &&
              b.floraFar && b.shadowFlora &&
              b.autoTune == g.autoTune && b.tuneDepth == g.tuneDepth &&
              b.viewDistanceLimit == g.viewDistanceLimit &&
              b.worldMemoryMb == g.worldMemoryMb && b.heavyFarView == g.heavyFarView &&
              b.heavyFullDetail == g.heavyFullDetail && !b.heavyLiveWater && !back.heavyWideWorld &&
              b.viewDistanceFarLimit == g.viewDistanceFarLimit &&
              b.worldMemoryFarMb == g.worldMemoryFarMb,
              "все параметры графики и итог замера пережили запись и чтение");
    }
    {
        // Пресет в файле прав: поля, разошедшиеся с ним (правка руками),
        // возвращаются к его значениям.
        std::FILE* f = std::fopen(path.c_str(), "wb");
        if (f) {
            std::fputs("graphics_preset=low\nshadows=high\nfov=95\n", f);
            std::fclose(f);
        }
        Settings s;
        s.load(path);
        check(s.graphics.preset == GraphicsPreset::Low &&
              matchesLevel(s.graphics, QualityLevel::Low),
              "выбранный пресет задаёт свои поля");
        check(s.graphics.fov == 95.f, "а личное остаётся из файла");
    }
    {
        // Неизвестное слово в значении — поле не меняется.
        std::FILE* f = std::fopen(path.c_str(), "wb");
        if (f) {
            std::fputs("graphics_preset=custom\nshadows=ultra\nsky=low\n", f);
            std::fclose(f);
        }
        Settings s;
        s.load(path);
        check(s.graphics.shadows == GraphicsSettings{}.shadows &&
              s.graphics.sky == SkyQuality::Low,
              "неизвестное значение пропускается, соседнее читается");
    }
    {
        // Первый запуск: файла нет — High с автонастройкой.
        std::remove(path.c_str());
        Settings s;
        check(!s.load(path), "файла нет");
        check(s.graphics.preset == GraphicsPreset::High && s.graphics.autoTune &&
              matchesLevel(s.graphics, QualityLevel::High),
              "первый запуск — High, автонастройка включена");
    }
    std::remove(path.c_str());

    // ---- 5. Ключи в файле — словами, туда и обратно ----
    {
        bool ok = true;
        auto roundTrip = [&ok](auto count, auto sample) {
            using E = decltype(sample);
            for (u32 i = 0; i < (u32)count; ++i) {
                E back = (E)0;
                if (!fromKey(toKey((E)i), back) || back != (E)i) ok = false;
            }
        };
        roundTrip(GraphicsPreset::Count, GraphicsPreset::Low);
        roundTrip(DynamicResolution::Count, DynamicResolution::Off);
        roundTrip(VegetationQuality::Count, VegetationQuality::Off);
        roundTrip(SkyQuality::Count, SkyQuality::Low);
        roundTrip(ParticleQuality::Count, ParticleQuality::Off);
        roundTrip(AoQuality::Count, AoQuality::Off);
        roundTrip(LightQuality::Count, LightQuality::Off);
        roundTrip(ShadowQuality::Count, ShadowQuality::Off);
        roundTrip(AntiAliasing::Count, AntiAliasing::Off);
        roundTrip(EntityDistance::Count, EntityDistance::Short);
        roundTrip(ObjectDetail::Count, ObjectDetail::Low);
        check(ok, "каждое значение каждого перечисления — слово и обратно");
        ShadowQuality q = ShadowQuality::Low;
        check(!fromKey("ultra", q) && q == ShadowQuality::Low, "чужое слово не разбирается");
    }

    // ---- 6. Производные величины ----
    {
        check(msaaSamples(AntiAliasing::Off) == 1 && msaaSamples(AntiAliasing::Fxaa) == 1 &&
              msaaSamples(AntiAliasing::Msaa2) == 2 && msaaSamples(AntiAliasing::Msaa4) == 4,
              "MSAA: 1, 1, 2, 4 отсчёта");
        GraphicsSettings g;
        g.antiAliasing = AntiAliasing::Off;
        check(!needsSceneTarget(g), "полное разрешение без сглаживания — сразу в кадр экрана");
        g.renderScale = 95;
        check(needsSceneTarget(g), "внутреннее разрешение — через промежуточный кадр");
        g.renderScale = 100; g.antiAliasing = AntiAliasing::Fxaa;
        check(needsSceneTarget(g), "FXAA — тоже");
        g.antiAliasing = AntiAliasing::Off; g.dynamicRes = DynamicResolution::Balanced;
        check(needsSceneTarget(g), "и динамическое разрешение");
        check(dynamicResMin(g) == 70, "Balanced опускается до 70%");
        g.dynamicRes = DynamicResolution::Performance;
        check(dynamicResMin(g) == 50, "Performance — до 50%");
        g.renderScale = 45; g.clamp();
        check(dynamicResMin(g) <= g.renderScale, "нижний предел не выше верхнего");
        check(lightBudget(LightQuality::Off) == 0 && lightBudget(LightQuality::Low) == 3 &&
              lightBudget(LightQuality::High) == 8, "источников света: 0, 3, 8");
        check(entityDrawDistance(EntityDistance::Short) < entityDrawDistance(EntityDistance::Normal) &&
              entityDrawDistance(EntityDistance::Long) == 0.f,
              "сущности: ближе, дальше, без предела");
        check(shadowCascades(ShadowQuality::Off) == 0 && shadowCascades(ShadowQuality::Low) == 1 &&
              shadowCascades(ShadowQuality::Medium) == 2 && shadowCascades(ShadowQuality::High) == 3,
              "каскадов теней: 0, 1, 2, 3");
        check(shadowMapSize(ShadowQuality::Low) == 512 && shadowMapSize(ShadowQuality::Medium) == 1024 &&
              shadowMapSize(ShadowQuality::High) == 2048, "карта теней: 512, 1024, 2048");
    }
}

// ------------------------------------------------------------
// «Максимум» (ROADMAP 3.5.1): особый пресет снимает упрощения, которые
// обычные держат, и ставит всё лучшее; High и лестница для High — как
// были; автонастройка «Максимум» только снижает.
// ------------------------------------------------------------
void testMaximumPreset() {
    group("графика: пресет «Максимум»");
    using namespace config;

    GraphicsSettings g;
    g.viewDistanceLimit = 20;   // мини-замер: предел устройства 20 чанков
    g.preset = GraphicsPreset::Maximum;
    applyPreset(g);
    check(g.antiAliasing == AntiAliasing::Msaa4 && g.shadows == ShadowQuality::High &&
              g.objectDetail == ObjectDetail::Full && g.floraFar && g.shadowFlora &&
              g.entityDistance == EntityDistance::Long && g.vegetation == VegetationQuality::High &&
              g.renderScale == 100,
          "MSAA 4x, тени High, полная детальность, растительность дальше, полные тени растений");
    check(g.viewDistance == 20 && g.isValid(), "дальность — до предела устройства (20 чанков)");
    check(matchesLevel(g, QualityLevel::Maximum) && !matchesLevel(g, QualityLevel::High),
          "«Максимум» узнаёт свои значения, High — не узнаёт");
    GraphicsSettings noBench;
    noBench.preset = GraphicsPreset::Maximum;
    applyPreset(noBench);
    check(noBench.viewDistance == VIEW_DISTANCE_SAFE, "замера не было — дальность до прежнего потолка (12)");

    GraphicsSettings hi;
    applyQualityLevel(hi, QualityLevel::High);
    check(!hi.floraFar && !hi.shadowFlora && hi.antiAliasing == AntiAliasing::Msaa2 &&
              hi.shadows == ShadowQuality::Medium && hi.objectDetail == ObjectDetail::High &&
              hi.viewDistance == 7,
          "High — как был: упрощения на месте");

    // Лестница: сперва снимается то, что «Максимум» добавил сверх High.
    const std::vector<TuneStep> ladder = tuneLadder(g);
    check(ladder.size() >= 3 && ladder[0].knob == TuneKnob::FloraFar &&
              ladder[1].knob == TuneKnob::ShadowFlora && ladder[2].knob == TuneKnob::ObjectDetail,
          "первые ступени «Максимума» — растительность вдали, тени растений, полная детальность");
    // У High ступеней «Максимума» нет — его лестница прежняя: сглаживание
    // и тени у High уже на пороге своих ступеней, и первыми снимаются
    // частицы.
    const std::vector<TuneStep> hiLadder = tuneLadder(hi);
    bool noMaxSteps = true;
    for (const TuneStep& s : hiLadder)
        noMaxSteps = noMaxSteps && s.knob != TuneKnob::FloraFar && s.knob != TuneKnob::ShadowFlora &&
                     !(s.knob == TuneKnob::ObjectDetail && s.cap == (i32)ObjectDetail::High) &&
                     !(s.knob == TuneKnob::ViewDistance && s.cap == VIEW_DISTANCE_SAFE);
    check(!hiLadder.empty() && hiLadder[0].knob == TuneKnob::Particles && noMaxSteps,
          "у High лестница — как прежде: ступеней «Максимума» нет, первыми — частицы");
    // Свои настройки с дальностью сверх 12 (ползунок — до предела
    // устройства): ступени «дальность → 12» у них нет, дальность снимается,
    // как прежде, ступенью «→ 10» (проверяющий PR #197).
    {
        GraphicsSettings own = hi;
        own.viewDistanceLimit = 20;
        own.viewDistance = 18;
        markCustom(own);
        bool safeStep = false, tenStep = false;
        for (const TuneStep& s : tuneLadder(own)) {
            safeStep = safeStep || (s.knob == TuneKnob::ViewDistance && s.cap == VIEW_DISTANCE_SAFE);
            tenStep = tenStep || (s.knob == TuneKnob::ViewDistance && s.cap == 10);
        }
        bool maxSafe = false;
        for (const TuneStep& s : ladder)
            maxSafe = maxSafe || (s.knob == TuneKnob::ViewDistance && s.cap == VIEW_DISTANCE_SAFE);
        check(!safeStep && tenStep && maxSafe,
              "дальность → 12 — ступень только «Максимума»; у своих настроек — прежняя «→ 10»");
        // Те же значения, но выбран «Максимум» — уже другая лестница:
        // автонастройка строит её заново (проверка повторного ревью PR #197).
        GraphicsSettings sameKnobs = g;
        markCustom(sameKnobs);
        check(sameQuality(sameKnobs, g) && !sameLadder(sameKnobs, g) && sameLadder(g, g),
              "свои настройки со значениями «Максимума» и сам «Максимум» — разные лестницы");
        const std::string rs = readSource("app/src/main/cpp/src/render/render_system.cpp");
        check(rs.find("config::sameLadder(gs, tunedFrom_)") != std::string::npos,
              "автонастройка перестраивает лестницу по sameLadder, а не по одним значениям");
    }
    bool neverUp = true;
    for (u32 d = 0; d <= (u32)ladder.size() + 2; ++d) {
        const GraphicsSettings t = tuned(g, d);
        neverUp = neverUp && t.preset == g.preset && t.viewDistance <= g.viewDistance &&
                  (u8)t.antiAliasing <= (u8)g.antiAliasing && (u8)t.shadows <= (u8)g.shadows &&
                  (u8)t.objectDetail <= (u8)g.objectDetail && (!t.floraFar || g.floraFar) &&
                  (!t.shadowFlora || g.shadowFlora);
    }
    for (u32 d = 0; d <= (u32)hiLadder.size(); ++d) {
        const GraphicsSettings t = tuned(hi, d);
        neverUp = neverUp && !t.floraFar && !t.shadowFlora && t.objectDetail != ObjectDetail::Full &&
                  t.antiAliasing != AntiAliasing::Msaa4 && t.shadows != ShadowQuality::High;
    }
    check(neverUp, "автонастройка только снижает: в «Максимум» она не поднимает");
    check(!sameQuality(tuned(g, 1), g) && sameQuality(tuned(g, 0), g),
          "ступень растительности вдали — уже другое качество (лестница перестраивается)");

    // Файл настроек: пресет и оба новых пункта переживают запись и чтение.
    {
        const std::string path = "build/hostcheck/settings_max.cfg";
        Settings s;
        s.graphics = g;
        check(s.save(path), "настройки записаны");
        Settings back;
        check(back.load(path) && back.graphics.preset == GraphicsPreset::Maximum &&
                  back.graphics.floraFar && back.graphics.shadowFlora &&
                  back.graphics.objectDetail == ObjectDetail::Full,
              "«Максимум», растительность дальше и полные тени растений — из файла");
        std::remove(path.c_str());
    }

    // Растения: подлесок и мелочь дальше; полные тени — той же ступенью.
    {
        const render::FloraQuality base = render::floraQuality(VegetationQuality::High, ObjectDetail::High);
        const render::FloraQuality far =
            render::floraQuality(VegetationQuality::High, ObjectDetail::High, LOD_DISTANCE_BASE, true);
        const render::FloraQuality offFar =
            render::floraQuality(VegetationQuality::Off, ObjectDetail::High, LOD_DISTANCE_BASE, true);
        constexpr u32 MED = (u32)world::FloraClass::Medium, SMALL = (u32)world::FloraClass::Small;
        check(far.range[MED] > base.range[MED] && far.range[SMALL] > base.range[SMALL] &&
                  far.range[(u32)world::FloraClass::Tree] == base.range[(u32)world::FloraClass::Tree],
              "растительность дальше: подлесок и мелочь — дальше, деревья — как были");
        check(offFar.range[MED] == 0.f && offFar.range[SMALL] == 0.f,
              "выключенная растительность дальше не появляется");

        std::vector<world::FloraInstance> list;
        auto add = [&](world::FloraKind k, u8 x, u8 z) {
            world::FloraInstance f{};
            f.kind = k; f.lx = x; f.lz = z; f.y = 64; f.variant = 0; f.size = 1;
            list.push_back(f);
        };
        for (u8 z = 0; z < 32; z += 4) add(world::FloraKind::Oak, 2, z);
        for (u8 z = 0; z < 32; z += 2) for (u8 x = 6; x < 14; x += 2) add(world::FloraKind::Bush, x, z);
        std::stable_sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
            return (u8)world::floraClass(a.kind) < (u8)world::floraClass(b.kind);
        });
        auto bushes = [&](const render::FloraQuality& q) {
            render::FloraBatch b;
            b.begin(glm::vec3(0.f, 66.f, 0.f), q);
            for (i32 cx = 0; cx < 4; ++cx)
                b.addChunk(glm::vec3((f32)cx * 32.f, 0.f, 0.f), list);
            b.finish(nullptr);
            return (u32)b.instances().size();
        };
        const u32 nNear = bushes(base), nFar = bushes(far);
        char m[160];
        std::snprintf(m, sizeof(m), "в кадре растений: обычно %u, дальше %u", nNear, nFar);
        check(nFar > nNear, m);

        auto shadowCoarse = [&](bool same) {
            render::FloraBatch b;
            b.beginShadow(glm::vec3(0.f, 66.f, 0.f), 200.f,
                          render::floraQuality(VegetationQuality::High, ObjectDetail::Full,
                                               LOD_DISTANCE_BASE, false, same));
            b.addChunk(glm::vec3(0.f), list);
            b.finish(nullptr);
            u32 coarse = 0;
            for (const auto& dr : b.draws()) if (dr.mesh % render::FLORA_LODS > 0) coarse += dr.count;
            return coarse;
        };
        check(shadowCoarse(false) > 0 && shadowCoarse(true) == 0,
              "полные тени растений: карта теней — той же ступенью, без грубых");
    }
}

// ------------------------------------------------------------
// Каждая настройка графики меняет нагрузку или обещанный вид
// ------------------------------------------------------------
void testGraphicsSettingsEffects() {
    group("графика: каждая настройка меняет то, что обещает");
    using namespace config;

    // ---- 1. Растительность: густота и дальность, деревья — всегда ----
    {
        // Искусственный чанк: деревья, кусты и трава рядами на
        // расстоянии от 2 до 60 блоков от камеры.
        std::vector<world::FloraInstance> list;
        auto add = [&](world::FloraKind k, u8 x, u8 z) {
            world::FloraInstance f{};
            f.kind = k; f.lx = x; f.lz = z; f.y = 64; f.variant = 0; f.size = 1;
            list.push_back(f);
        };
        for (u8 z = 0; z < 32; z += 4) add(world::FloraKind::Oak, 2, z);
        for (u8 z = 0; z < 32; ++z) for (u8 x = 6; x < 14; x += 2) add(world::FloraKind::Bush, x, z);
        for (u8 z = 0; z < 32; ++z) for (u8 x = 14; x < 32; ++x) add(world::FloraKind::Grass, x, z);
        std::stable_sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
            return (u8)world::floraClass(a.kind) < (u8)world::floraClass(b.kind);
        });
        auto count = [&](VegetationQuality v, ObjectDetail d, u32* trees, u32* coarse) {
            render::FloraBatch b;
            b.begin(glm::vec3(0.f, 66.f, 0.f), render::floraQuality(v, d));
            for (i32 cx = 0; cx < 2; ++cx)
                for (i32 cz = 0; cz < 2; ++cz)
                    b.addChunk(glm::vec3((f32)cx * 32.f, 0.f, (f32)cz * 32.f), list);
            b.finish(nullptr);
            if (trees) {
                *trees = 0;
                for (const auto& dr : b.draws()) {
                    const u32 model = dr.mesh / render::FLORA_LODS;
                    if (model < render::floraModelIndex(world::FloraKind::Bush, 0, 0)) *trees += dr.count;
                }
            }
            if (coarse) {
                *coarse = 0;
                for (const auto& dr : b.draws()) if (dr.mesh % render::FLORA_LODS > 0) *coarse += dr.count;
            }
            return (u32)b.instances().size();
        };
        u32 tHigh = 0, tOff = 0, cHigh = 0, cLow = 0;
        const u32 high = count(VegetationQuality::High, ObjectDetail::High, &tHigh, &cHigh);
        const u32 med  = count(VegetationQuality::Medium, ObjectDetail::High, nullptr, nullptr);
        const u32 low  = count(VegetationQuality::Low, ObjectDetail::High, nullptr, nullptr);
        const u32 off  = count(VegetationQuality::Off, ObjectDetail::High, &tOff, nullptr);
        count(VegetationQuality::High, ObjectDetail::Low, nullptr, &cLow);
        u32 cFull = 1;
        const u32 full = count(VegetationQuality::High, ObjectDetail::Full, nullptr, &cFull);
        char m[200];
        std::snprintf(m, sizeof(m), "растений в кадре: High %u, Medium %u, Low %u, Off %u", high, med, low, off);
        check(high > med && med > low && low > off, m);
        check(off == tOff && tOff == tHigh && tHigh > 0,
              "Off оставляет только деревья — все, что были: у них ствол в сетке мира");
        std::snprintf(m, sizeof(m), "детали Low: грубых ступеней %u против %u", cLow, cHigh);
        check(cLow > cHigh, m);
        std::snprintf(m, sizeof(m), "детали Full: грубых ступеней %u (у High %u), растений столько же",
                      cFull, cHigh);
        check(cFull == 0 && cHigh > 0 && full == high, m);
        // Одинаковые настройки — одинаковый набор: прореживание по
        // месту, а не по случаю.
        check(count(VegetationQuality::Low, ObjectDetail::High, nullptr, nullptr) == low,
              "прореживание стабильно: тот же набор при той же настройке");
    }

    // ---- 2. Частицы и погода: плотность и дальность ----
    {
        std::vector<world::Drop> drops;
        for (i32 i = 0; i < 400; ++i) {
            world::Drop d;
            d.pos = glm::vec3((f32)(i % 20) - 10.f, 70.f + (f32)(i / 20) * 0.5f, (f32)(i % 7) * 3.f);
            d.vel = glm::vec3(0.f, -26.f, 0.f);
            d.alive = true;
            drops.push_back(d);
        }
        const glm::vec3 eye(0.f, 70.f, -1.f);
        std::vector<render::BoxInstance> hi, lo;
        render::precipInstances(drops, 0.f, eye, hi, render::particleBudget(ParticleQuality::High));
        render::precipInstances(drops, 0.f, eye, lo, render::particleBudget(ParticleQuality::Low));
        char m[160];
        std::snprintf(m, sizeof(m), "капель в кадре: High %zu, Low %zu (дальше 12 блоков — нет)",
                      hi.size(), lo.size());
        check(lo.size() < hi.size(), m);
        check(render::particleBudget(ParticleQuality::Off).precipDensity == 0.f &&
              render::particleBudget(ParticleQuality::High).precipDensity == 1.f,
              "Off — ни одной капли, High — все");

        world::Particles pool;
        world::Burst b{};
        b.origin = { 0.f, 70.f, 4.f };
        b.count = 64; b.speed = 1.f; b.size = 0.1f; b.life = 5.f; b.color = 0xFFFFFFFFu;
        pool.emit(b);
        std::vector<render::BoxInstance> dh, dl, doff;
        render::particleInstances(pool, eye, dh, render::particleBudget(ParticleQuality::High));
        render::particleInstances(pool, eye, dl, render::particleBudget(ParticleQuality::Low));
        render::particleInstances(pool, eye, doff, render::particleBudget(ParticleQuality::Off));
        std::snprintf(m, sizeof(m), "осколков: High %zu, Low %zu, Off %zu", dh.size(), dl.size(), doff.size());
        check(dh.size() > dl.size() && dl.size() > 0 && doff.empty(), m);

        // Погода от этого не меняется: плотность — только у частиц.
        world::Precipitation pr;
        pr.setDensity(0.f);
        check(pr.density() == 0.f && world::Precipitation::targetCount(1.f, 0.f) > 0,
              "плотность частиц не трогает силу осадков");
    }

    // ---- 3. Дальность существ — только рисование ----
    {
        render::DrawRange r;
        r.eye = glm::vec3(0.f);
        r.maxDist = entityDrawDistance(EntityDistance::Short);
        check(r.culls(glm::vec3(40.f, 0.f, 0.f)) && !r.culls(glm::vec3(20.f, 0.f, 0.f)),
              "Short: в 40 блоках не рисуется, в 20 — рисуется");
        r.maxDist = entityDrawDistance(EntityDistance::Long);
        check(!r.culls(glm::vec3(900.f, 0.f, 0.f)), "Long — без предела");
    }

    // ---- 4. Внутреннее разрешение: сцена меньше, кадр прежний ----
    {
        const VkExtent2D full{ 2400, 1080 };
        const VkExtent2D s50 = vk::SceneTarget::scaled(full, 50);
        const VkExtent2D s85 = vk::SceneTarget::scaled(full, 85);
        check(s50.width == 1200 && s50.height == 540, "50% от 2400x1080 — 1200x540");
        check(s85.width == 2040 && s85.height == 918, "85% — 2040x918");
        const VkExtent2D s100 = vk::SceneTarget::scaled(full, 100);
        check(s100.width == full.width && s100.height == full.height, "100% — родное");
        // Сведение берёт ровно занятую часть картинки и не цепляет край.
        const render::CompositePush p = render::compositePush(s50, s85, true);
        check(std::fabs(p.uv[0] - 1200.f / 2040.f) < 1e-5f && std::fabs(p.uv[1] - 540.f / 918.f) < 1e-5f,
              "сведение растягивает занятую часть картинки на весь экран");
        check(p.uv[2] < p.uv[0] && p.uv[3] < p.uv[1] && p.texel[2] == 1.f,
              "выборка не выходит за занятое; FXAA включён");
    }

    // ---- 5. Настройки — в буфер камеры ----
    {
        GraphicsSettings g;
        g.sky = SkyQuality::Low; g.ao = AoQuality::Off;
        g.brightness = 1.15f; g.vegetationAnim = false; g.shadows = ShadowQuality::Medium;
        render::CameraUbo u{};
        render::defaultGraphicsUbo(u);
        check(u.quality == glm::vec4(2.f, 0.f, 2.f, 1.f) && u.quality2.y == 0.f,
              "по умолчанию — полное качество, гладкая вода и без теней");
        render::ShadowSetup none;
        render::applyGraphicsUbo(u, g, none, 0);
        check(u.quality.x == 0.f && u.quality.y == 0.f && u.quality.z == 0.f &&
              std::fabs(u.quality.w - 1.15f) < 1e-6f && u.quality2.x == 0.f,
              "небо, углы, яркость и ветер доходят до шейдеров, вода без кнопки — гладь");
        g.heavyLoad = true;
        render::applyGraphicsUbo(u, g, none, 0);
        check(u.quality.y == 1.f, "живая вода под кнопкой доходит до шейдера");
        g.heavyLoad = false;
        check(u.quality2.y == 0.f, "без каскадов шейдер карту не читает");
        render::ShadowView v;
        v.eye = glm::vec3(0.f, 70.f, 0.f);
        const render::ShadowSetup sh = render::computeShadowCascades(
            v, glm::vec3(0.3f, 0.9f, 0.2f), shadowCascades(g.shadows), shadowDistance(g.shadows),
            shadowMapSize(g.shadows));
        render::applyGraphicsUbo(u, g, sh, shadowMapSize(g.shadows));
        check(u.quality2.y == 2.f && u.quality2.z == 4.f &&
              std::fabs(u.quality2.w - 1.f / 1024.f) < 1e-9f,
              "Medium: два каскада, четыре выборки, карта 1024");
        check(u.shadowSplits.x > 0.f && u.shadowSplits.y == shadowDistance(g.shadows) &&
              u.shadowSplits.w < u.shadowSplits.y && u.shadowBias.x > 0.f,
              "границы, угасание и сдвиг глубины на месте");
    }

    // ---- 6. Угол обзора доходит до проекции ----
    {
        render::Camera cam;
        cam.setAspect(2.f);
        cam.setFov(90.f);
        const glm::mat4 p = cam.projection();
        check(std::fabs(std::fabs(p[1][1]) - 1.f) < 1e-5f, "90° по вертикали — масштаб 1");
        cam.setFov(50.f);
        const glm::mat4 q = cam.projection();
        check(std::fabs(q[1][1]) > std::fabs(p[1][1]), "уже угол — крупнее картинка");
    }

    // ---- 7. Ограничитель кадров: ровная сетка, после паузы — заново ----
    {
        const f64 per = 1.0 / 30.0;
        check(core::FramePacer::nextDeadline(0.0, 5.0, per) == 5.0, "первый кадр — сразу");
        check(std::fabs(core::FramePacer::nextDeadline(5.0, 5.01, per) - (5.0 + per)) < 1e-12,
              "следующий — ровно через период, а не от «сейчас»");
        check(core::FramePacer::nextDeadline(5.0, 6.0, per) == 6.0,
              "после паузы сетка начинается заново, а не догоняет пачкой");
    }

    // ---- 8. Порядок и пути по исходникам ----
    {
        const std::string rs = readSource("app/src/main/cpp/src/render/render_system.cpp");
        const std::string vf = readSource("app/src/main/cpp/shaders/voxel.frag");
        const std::string mf = readSource("app/src/main/cpp/shaders/mob.frag");
        const std::string sf = readSource("app/src/main/cpp/shaders/sky.frag");
        const std::string fv = readSource("app/src/main/cpp/shaders/flora.vert");
        if (rs.empty() || vf.empty() || sf.empty() || fv.empty() || mf.empty()) {
            check(true, "исходники не найдены, проверка пропущена");
            return;
        }
        const usize body = rs.find("void RenderSystem::render(");
        const usize shadows = rs.find("renderShadows(ctx, ds)", body);
        const usize scene = rs.find("ctx.beginScenePass();", body);
        const usize fin = rs.find("ctx.beginFinalPass();", body);
        const usize comp = rs.find("composite_.draw(", body);
        const usize ui = rs.find("overlay_(ctx)", body);
        check(shadows != std::string::npos && scene != std::string::npos && shadows < scene,
              "карта теней рисуется до прохода сцены");
        check(fin != std::string::npos && scene < fin && fin < comp && comp < ui,
              "сведение и интерфейс — после сцены, интерфейс последним");
        check(rs.find("if (lightBudget == 0) {") != std::string::npos &&
              rs.find("camera_.setLights(nullptr, 0);") != std::string::npos,
              "свет Off: ни перебора блоков, ни цикла в шейдере");
        check(vf.find("sunShadow(") != std::string::npos && mf.find("sunShadow(") != std::string::npos,
              "тень солнца читают и ландшафт, и растения с существами");
        check(vf.find("cam.quality.z") != std::string::npos && vf.find("cam.quality.y") != std::string::npos,
              "ландшафт читает затенение углов и живую воду");
        check(sf.find("int skyQ = int(cam.quality.x + 0.5);") != std::string::npos &&
              sf.find("int layers = skyQ >= 2 ? CLOUD_LAYERS : 1;") != std::string::npos,
              "небо: уровни и ярусы облаков по качеству");
        check(fv.find("cam.quality2.x") != std::string::npos, "ветер в растениях выключается настройкой");
    }
}

namespace {

// ------------------------------------------------------------
// Вода на огрублённых уровнях
// ------------------------------------------------------------


/// Карта верхних граней: для каждого столбца — есть ли над ним
/// водяная грань и есть ли твёрдая.
struct TopMap {
    bool water[world::CHUNK_SIZE][world::CHUNK_SIZE] = {};
    bool solid[world::CHUNK_SIZE][world::CHUNK_SIZE] = {};
    i32 waterCells = 0, solidCells = 0;
};

TopMap topFaces(const std::vector<world::Quad>& quads) {
    TopMap m;
    for (const auto& q : quads) {
        if (q.v0.face != 2) continue;          // только грани вверх
        const glm::vec3 p1 = q.v0.pos + q.du + q.dv;
        const i32 x0 = (i32)std::floor(std::min(q.v0.pos.x, p1.x));
        const i32 x1 = (i32)std::floor(std::max(q.v0.pos.x, p1.x));
        const i32 z0 = (i32)std::floor(std::min(q.v0.pos.z, p1.z));
        const i32 z1 = (i32)std::floor(std::max(q.v0.pos.z, p1.z));
        for (i32 z = z0; z < z1; ++z)
            for (i32 x = x0; x < x1; ++x) {
                if ((u32)x >= (u32)world::CHUNK_SIZE ||
                    (u32)z >= (u32)world::CHUNK_SIZE) continue;
                if (q.v0.block == world::WATER) m.water[x][z] = true;
                else                            m.solid[x][z] = true;
            }
    }
    for (i32 z = 0; z < world::CHUNK_SIZE; ++z)
        for (i32 x = 0; x < world::CHUNK_SIZE; ++x) {
            if (m.water[x][z]) ++m.waterCells;
            if (m.solid[x][z]) ++m.solidCells;
        }
    return m;
}

} // namespace

// ------------------------------------------------------------
// Порядок смешивания воды
// ------------------------------------------------------------
// ------------------------------------------------------------
// Живая вода вдали от начала мира и в долгой игре (проверяющий #183)
// ------------------------------------------------------------
//
// Шум ряби и струй брал аргументом мировые координаты и время, и во
// float в ста тысячах блоков от начала или после суток игры рябь пошла
// бы ступеньками. Теперь шейдер берёт точку от начала отсчёта у
// камеры, а большое считает процессор в double (render/live_water.h).
// Проверка — тем же расчётом, что у шейдера, во float: аргумент шума
// в далёкой точке после суток игры совпадает с точным по модулю
// периода — при двух разных началах отсчёта, то есть узор не прыгает,
// когда начало отсчёта переезжает.
void testLiveWaterFarAndLong() {
    group("живая вода: вдали от начала и после суток игры шум точен и не прыгает");
    using namespace render;
    using namespace render::water;

    // Расстояние двух чисел по модулю периода шума.
    auto off = [](f64 a, f64 b) {
        f64 d = std::fmod(a - b, PERIOD);
        if (d < 0.0) d += PERIOD;
        return std::min(d, PERIOD - d);
    };

    const glm::dvec2 p{ 123456.37, -98765.81 };   // точка на воде, далеко
    WaterClock clock;
    for (i32 i = 0; i < 90000; ++i) clock.advance({ 3.f, -1.5f }, 1.f);   // сутки с лишним
    const f64 t = clock.time;

    f64 worst = 0.0;
    for (const glm::ivec2 origin : { waterOrigin((f32)p.x, (f32)p.y),
                                     waterOrigin((f32)p.x + 40.f, (f32)p.y - 70.f) }) {
        const LiveWaterUbo u = liveWaterUbo(origin, clock);
        // Точка от начала отсчёта — так её даёт voxel.vert: разность целых
        // плюс доля внутри блока, во float.
        const glm::vec2 r{ (f32)(p.x - (f64)origin.x), (f32)(p.y - (f64)origin.y) };

        // Рябь: R·(r·K) + постоянная против R·(p·K − снос).
        auto ripple = [&](f32 cs, f32 sn, f32 k, const glm::dvec2& drift, f32 cx, f32 cy) {
            const glm::vec2 a{ r.x * k, r.y * k };
            const f32 sx = cs * a.x - sn * a.y + cx, sy = sn * a.x + cs * a.y + cy;
            const f64 ex = (f64)cs * (p.x * (f64)k - drift.x) - (f64)sn * (p.y * (f64)k - drift.y);
            const f64 ey = (f64)sn * (p.x * (f64)k - drift.x) + (f64)cs * (p.y * (f64)k - drift.y);
            worst = std::max(worst, std::max(off(sx, ex), off(sy, ey)));
        };
        ripple(R1C, R1S, K1, clock.ripple1, u.ripple.x, u.ripple.y);
        ripple(R2C, R2S, K2, clock.ripple2, u.ripple.z, u.ripple.w);

        // Струя на косом течении, k = 5: вдоль — dot(r, dir)·A1 + начало
        // отсчёта − (u + k²·v) против (dot(p, dir) − скорость·t)·A1.
        const glm::vec2 dir{ -DIAG, DIAG }, side{ -dir.y, dir.x };
        const i32 k = 5;
        auto along = [&](const glm::vec2& v, const glm::vec4& o) {
            auto sgn = [](f32 x) { return x > 0.f ? 1.f : x < 0.f ? -1.f : 0.f; };
            return sgn(v.x) * (std::fabs(v.x) > 0.9f ? o.x : o.z) + sgn(v.y) * (std::fabs(v.y) > 0.9f ? o.y : o.w);
        };
        const f32 k2 = (f32)(k * k);
        const f32 s1x = (r.x * dir.x + r.y * dir.y) * A1 + along(dir, u.axis[0]) - (u.flow.x + k2 * u.flow.y);
        const f32 s1y = (r.x * side.x + r.y * side.y) * B1 + along(side, u.axis[1]);
        const f64 speed = (f64)FLOW_BASE + (f64)FLOW_GAIN * (f64)(k * k) / 49.0;
        const f64 e1x = (p.x * (f64)dir.x + p.y * (f64)dir.y - speed * t) * (f64)A1;
        const f64 e1y = (p.x * (f64)side.x + p.y * (f64)side.y) * (f64)B1;
        worst = std::max(worst, std::max(off(s1x, e1x), off(s1y, e1y)));

        // Бурление на прямом течении, k = 7.
        const glm::vec2 d2{ 0.f, -1.f }, s2{ 1.f, 0.f };
        const i32 kk = 7;
        const f32 c1x = (r.x * d2.x + r.y * d2.y) * CA + along(d2, u.axis[4]) -
                        (u.churn.x + (f32)(kk * kk) * u.churn.y) - 31.f;
        const f32 c1y = (r.x * s2.x + r.y * s2.y) * CB + along(s2, u.axis[5]) + 9.f + u.churn.z;
        const f64 sp7 = (f64)FLOW_BASE + (f64)FLOW_GAIN * 49.0 / 49.0;
        const f64 ec1x = (p.x * (f64)d2.x + p.y * (f64)d2.y - sp7 * t) * (f64)CA - 31.0 + (f64)CHURN_X * t;
        const f64 ec1y = (p.x * (f64)s2.x + p.y * (f64)s2.y) * (f64)CB + 9.0 + (f64)CHURN_Y * t;
        worst = std::max(worst, std::max(off(c1x, ec1x), off(c1y, ec1y)));
    }
    char m[320];
    std::snprintf(m, sizeof(m), "в 160 тыс. блоков от начала после %.0f с: аргумент шума отходит от точного "
                  "на %.5f доли узла при двух началах отсчёта", t, worst);
    check(worst < 2e-3, m);

    // Прежний расчёт во float у той же точки — для сравнения: он и был
    // долгом.
    {
        const f32 old = (f32)p.x * K2 - 3.f * (f32)t * (1.1f + 0.18f * 3.354f);
        const f64 exact = p.x * (f64)K2 - 3.0 * t * (1.1 + 0.18 * 3.354);
        std::snprintf(m, sizeof(m), "прежний расчёт во float отходил на %.3f доли узла", off(old, exact));
        check(off(old, exact) > 1e-2, m);
    }

    // Числа шейдера — те же, что у процессора: текстом, как шаг
    // крапчатости.
    const std::string src = readSource("app/src/main/cpp/shaders/voxel.frag");
    check(!src.empty(), "voxel.frag прочитан");
    auto value = [&](const char* name) {
        const std::string key = std::string("const highp float ") + name + " = ";
        const usize i = src.find(key);
        return i == std::string::npos ? -1.0 : std::atof(src.substr(i + key.size(), 16).c_str());
    };
    const struct { const char* name; f32 v; } NUMS[] = {
        { "WATER_K1", K1 }, { "WATER_K2", K2 }, { "WATER_A1", A1 }, { "WATER_B1", B1 },
        { "WATER_A2", A2 }, { "WATER_B2", B2 }, { "WATER_CA", CA }, { "WATER_CB", CB },
        { "WATER_DIAG", DIAG },
    };
    bool same = true;
    for (const auto& n : NUMS)
        if (std::fabs(value(n.name) - (f64)n.v) > 1e-6) {
            std::printf("       %s в шейдере — %g, в C++ — %g\n", n.name, value(n.name), (f64)n.v);
            same = false;
        }
    char r1[96], r2[96];
    std::snprintf(r1, sizeof(r1), "WATER_R1 = mat2(%.2f, %.2f, %.2f, %.2f)", R1C, R1S, -R1S, R1C);
    std::snprintf(r2, sizeof(r2), "WATER_R2 = mat2(%.2f, %.2f, %.2f, %.2f)", R2C, R2S, -R2S, R2C);
    same = same && src.find(r1) != std::string::npos && src.find(r2) != std::string::npos;
    check(same, "числа шума в voxel.frag — те же, что в render/live_water.h");
    // И шейдер больше не тянет в шум мировые координаты и время.
    check(src.find("liveWater(vWaterPos,") != std::string::npos && src.find("cam.wind.z") == std::string::npos,
          "шум берёт точку от начала отсчёта, а не мировую, и не берёт время кадра");
}

void testWaterSortedByWaterCenter() {
    group("вода: порядок смешивания считается по самой воде");

    world::blocks();
    world::ChunkNeighbors nb;
    std::vector<world::Quad> quads;
    std::vector<render::VoxelVertex> verts;
    std::vector<u32> idx;
    u32 opaqueIdx = 0;

    auto lake = std::make_unique<world::Chunk>();
    for (i32 z = 0; z < world::CHUNK_SIZE; ++z)
        for (i32 x = 0; x < world::CHUNK_SIZE; ++x) {
            for (i32 y = 0; y <= 27; ++y)
                lake->setUnlocked(x, y, z, world::STONE);
            for (i32 y = 28; y <= 31; ++y)
                lake->setUnlocked(x, y, z, world::WATER);
        }
    world::buildGreedyMesh(*lake, nb, quads);

    glm::vec3 center{ -1.f, -1.f, -1.f };
    render::buildChunkVertices(*lake, quads, verts, idx, opaqueIdx, &center);
    check(opaqueIdx < idx.size(), "полупрозрачная часть у озера есть");
    check(center.y > 27.f && center.y < 33.f,
          "центр прозрачной геометрии — на уровне воды");
    check(std::abs(center.y - (f32)world::CHUNK_SIZE_Y * 0.5f) > 20.f,
          "и это не середина чанка по высоте");

    // Чанк без воды центра не даёт — сортировать нечего.
    auto rock = std::make_unique<world::Chunk>();
    for (i32 z = 0; z < world::CHUNK_SIZE; ++z)
        for (i32 x = 0; x < world::CHUNK_SIZE; ++x)
            for (i32 y = 0; y <= 20; ++y)
                rock->setUnlocked(x, y, z, world::STONE);
    world::buildGreedyMesh(*rock, nb, quads);
    glm::vec3 none{ 5.f, 5.f, 5.f };
    render::buildChunkVertices(*rock, quads, verts, idx, opaqueIdx, &none);
    check(opaqueIdx == idx.size(), "у камня полупрозрачной части нет");
    check(none == glm::vec3(0.f), "и центр прозрачной геометрии не задан");

    // Рендер обязан сортировать отдельный список именно по нему.
    const std::string crc = readSource("app/src/main/cpp/src/render/chunk_renderer.cpp");
    const std::string crh = readSource("app/src/main/cpp/src/render/chunk_renderer.h");
    if (crc.empty() || crh.empty()) {
        check(true, "исходники не найдены, проверка пропущена");
        return;
    }
    check(crh.find("glm::vec3 blendCenter") != std::string::npos,
          "меш хранит центр своей прозрачной геометрии");
    check(crc.find("chosen->blendCenter") != std::string::npos,
          "расстояние для смешивания меряется до воды");
    const usize s = crc.find("std::sort(blended_.begin()");
    check(s != std::string::npos, "список прозрачного сортируется отдельно");
    if (s != std::string::npos) {
        const std::string win = crc.substr(s, 200);
        check(win.find("a.distSq > b.distSq") != std::string::npos,
              "от дальнего к ближнему");
    }
}

namespace {

// ------------------------------------------------------------
// Неопределённая математика в шейдерах
// ------------------------------------------------------------


/// Содержимое всех шейдеров проекта, по именам.
std::vector<std::pair<std::string, std::string>> allShaders() {
    static const char* names[] = {
        "voxel.vert", "voxel.frag", "sky.vert", "sky.frag",
        "mob.frag",
        "outline.vert", "outline.frag", "projectile.vert", "projectile.frag",
        "ui.vert", "ui.frag", "voxmodel.vert", "flora.vert",
    };
    std::vector<std::pair<std::string, std::string>> out;
    for (const char* n : names) {
        std::string path = std::string("app/src/main/cpp/shaders/") + n;
        std::string src  = readSource(path.c_str());
        if (!src.empty()) out.push_back({ n, std::move(src) });
    }
    return out;
}

} // namespace

void testShadersAvoidUndefinedMath() {
    group("шейдеры: неопределённых операций нет");

    const auto shaders = allShaders();
    check(shaders.size() >= 12, "исходники шейдеров найдены");
    if (shaders.empty()) return;

    // ---- 1. pow() с нулевым основанием ----
    //
    // pow(x, k) всюду считается как exp2(k * log2(x)). При x = 0 это
    // log2(0) = -inf, и что вернёт драйвер — его дело: на программном
    // Vulkan ноль, на устройстве вышел NaN. Основания здесь обнуляются
    // постоянно — max(dot(N, солнце), 0.0) равен нулю для любой грани,
    // отвёрнутой от солнца, — поэтому либо основание подпирается снизу
    // через max(), либо степень раскладывается умножениями.
    usize bare = 0;
    std::string bareWhere;
    for (const auto& [name, raw] : shaders) {
        const std::string src = stripComments(raw);
        for (usize i = src.find("pow("); i != std::string::npos;
             i = src.find("pow(", i + 1)) {
            // powSafe(...) и собственные pow2/pow4/pow8/pow64 — не вызовы pow.
            if (i >= 4 && src.compare(i - 4, 4, "Safe") == 0) continue;
            const char before = i > 0 ? src[i - 1] : ' ';
            if (before == 'w' || (before >= '0' && before <= '9')) continue;
            // Внутри самого powSafe вызов законен: там основание и
            // подпирается.
            const usize lineStart = src.rfind('\n', i);
            const std::string line =
                src.substr(lineStart + 1, src.find('\n', i) - lineStart - 1);
            if (line.find("float powSafe") != std::string::npos) continue;
            if (src.compare(i + 4, 4, "max(") == 0) continue;
            ++bare;
            if (bareWhere.empty()) bareWhere = name + ": " + line;
        }
    }
    check(bare == 0, "ни один pow() не берёт основание, которое бывает нулём");
    if (bare) std::printf("       первый такой: %s\n", bareWhere.c_str());

    // Террейн — самый горячий шейдер и единственный, объявленный
    // mediump. Там pow не должно быть вовсе: в половинной точности
    // логарифм уводит результат в денормалы задолго до нуля.
    for (const auto& [name, raw] : shaders) {
        if (name != "voxel.frag") continue;
        const std::string src = stripComments(raw);
        check(src.find("pow(") == std::string::npos,
              "в voxel.frag pow не вызывается вовсе");
        check(src.find("pow8(sunAmt)") != std::string::npos,
              "восьмая степень для тумана считается умножениями");
        check(src.find("pow64(") != std::string::npos,
              "и блик на воде — тоже");
    }

    // ---- 2. smoothstep с перевёрнутыми краями ----
    //
    // По спецификации результат не определён при edge0 >= edge1.
    // Обычная реализация считает то, что задумано, но полагаться на
    // это нельзя.
    usize flipped = 0;
    std::string flippedWhere;
    for (const auto& [name, raw] : shaders) {
        const std::string src = stripComments(raw);
        for (usize i = src.find("smoothstep("); i != std::string::npos;
             i = src.find("smoothstep(", i + 1)) {
            const usize a = i + 11;
            const usize comma = src.find(',', a);
            if (comma == std::string::npos) continue;
            const usize comma2 = src.find(',', comma + 1);
            if (comma2 == std::string::npos) continue;
            const std::string e0 = src.substr(a, comma - a);
            const std::string e1 = src.substr(comma + 1, comma2 - comma - 1);
            // Только числовые края: с выражениями порядок не проверить.
            char* end0 = nullptr; char* end1 = nullptr;
            const double v0 = std::strtod(e0.c_str(), &end0);
            const double v1 = std::strtod(e1.c_str(), &end1);
            bool num0 = end0 && *end0 == '\0' && !e0.empty();
            bool num1 = end1 && *end1 == '\0' && !e1.empty();
            // strtod остановится на пробеле — обрежем его.
            auto trimmed = [](const std::string& t) {
                usize b = t.find_first_not_of(" \t");
                usize e = t.find_last_not_of(" \t");
                return b == std::string::npos ? std::string() : t.substr(b, e - b + 1);
            };
            const std::string t0 = trimmed(e0), t1 = trimmed(e1);
            double d0 = 0, d1 = 0;
            num0 = !t0.empty() && (std::sscanf(t0.c_str(), "%lf", &d0) == 1)
                   && t0.find_first_not_of("-+.0123456789eE") == std::string::npos;
            num1 = !t1.empty() && (std::sscanf(t1.c_str(), "%lf", &d1) == 1)
                   && t1.find_first_not_of("-+.0123456789eE") == std::string::npos;
            (void)v0; (void)v1;
            if (num0 && num1 && d0 >= d1) {
                ++flipped;
                if (flippedWhere.empty())
                    flippedWhere = name + ": smoothstep(" + t0 + ", " + t1 + ", ...)";
            }
        }
    }
    check(flipped == 0, "ни одного smoothstep с edge0 >= edge1");
    if (flipped) std::printf("       первый такой: %s\n", flippedWhere.c_str());

    // ---- 3. Туман террейна считается в полной точности ----
    //
    // Именно здесь одна ошибка красит в свой цвет всю дальнюю половину
    // кадра: цвет тумана подставляется всюду, где fogAmt перестал быть
    // нулём, то есть сразу за началом тумана и до края мира.
    const std::string vf = readSource("app/src/main/cpp/shaders/voxel.frag");
    if (!vf.empty()) {
        check(vf.find("highp float dist") != std::string::npos,
              "расстояние до фрагмента — highp");
        check(vf.find("highp float fogAmt") != std::string::npos,
              "доля тумана — highp");
        check(vf.find("highp float sunAmt") != std::string::npos,
              "и подмешивание солнечного оттенка — тоже");
        const usize m = vf.find("sunMix");
        check(m != std::string::npos, "вес солнечного оттенка вынесен отдельно");
        if (m != std::string::npos) {
            const std::string line = vf.substr(m, vf.find(';', m) - m);
            check(line.find("clamp(") != std::string::npos,
                  "и ограничен своим диапазоном");
        }
        const usize o = vf.find("outColor = vec4(clamp(");
        check(o != std::string::npos,
              "итоговый цвет террейна ограничен [0,1]");
    }
}

// ------------------------------------------------------------
// У игрока есть модель.
//
// Её не было вовсе. Камера по умолчанию стоит в пяти с половиной
// метрах позади и на метр выше — то есть игра третьего лица, — а
// показывать там было нечего: ни одного рендера, который рисовал бы
// игрока, в проекте не существовало.
// ------------------------------------------------------------
void testPlayerHasModel() {
    group("игрок: модель есть и живёт по общим правилам");

    const entity::Rig& rig = player::rig();
    check(rig.count > 0, "оснастка игрока построена");
    if (rig.count == 0) return;

    // ---- Рост модели совпадает с ростом коллайдера ----
    //
    // Иначе игрок протискивается там, где визуально не пролезает, и
    // наоборот — застревает в проёме, который выглядит свободным.
    {
        entity::Pose rest;
        entity::ResolvedPart p[entity::MAX_PARTS];
        const u8 n = entity::resolve(rig, rest, glm::vec3(0.f), 0.f,
                                     p, entity::MAX_PARTS);
        f32 top = 0.f;
        for (u8 i = 0; i < n; ++i)
            top = std::max(top, p[i].center.y + p[i].size.y * 0.5f);

        // Коллайдер задан полувысотой 0.90 — значит рост 1.80. Модель
        // собрана из вокселей в 1/32 блока, и 1.80 на их решётку не
        // ложится: рост совпадает с точностью до полувокселя.
        check(std::fabs(top - 1.80f) <= render::MODEL_VOXEL * 0.5f + 1e-4f,
              "рост модели совпадает с высотой коллайдера");
        check(std::fabs(entity::lowestPoint(rig, rest, 0.f)) < 1e-3f,
              "и подошва стоит на опоре");
    }

    // ---- Игрок не особый случай ----
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(10.f, 64.f, 10.f));
        const ecs::Entity e = pl.entity();

        auto* fc = reg.get<ecs::Facing>(e);
        auto* gt = reg.get<ecs::Gait>(e);
        check(fc != nullptr,
              "поворот игрока — тот же компонент, что у мобов и NPC");
        check(gt != nullptr,
              "и фаза шага тоже: своего способа ходить у игрока нет");
        if (gt) {
            check(std::fabs(gt->stride - rig.strideLength) < 1e-4f,
                  "длина шага взята из его собственной оснастки");
        }

        // Тот же общий проход, что и для всех остальных, обязан
        // двигать игрока: если он его не видит, игрок останется
        // смотреть на север и не шагнёт ни разу.
        if (fc && gt) {
            auto* v = reg.get<ecs::Velocity>(e);
            check(v != nullptr, "и скорость, по которой всё это считается");
            if (v) {
                v->linear = glm::vec3(3.f, 0.f, 0.f);   // строго на восток
                for (int i = 0; i < 120; ++i) {
                    orient::advanceFacing(*fc, v->linear, 1.f / 60.f);
                    anim::advanceGait(*gt, v->linear, 1.f / 60.f);
                }
                const f32 east = orient::yawFromDirection(1.f, 0.f);
                check(std::fabs(orient::angleDelta(fc->yaw, east)) < 1e-3f,
                      "идёт на восток — и смотрит на восток");
                check(gt->phase > 0.f, "и переставляет ноги, пока идёт");
            }
        }
    }
}

// ------------------------------------------------------------
// Существа ходят, забираются на блоки и спрыгивают с них.
//
// Двигались они каждый своей копией «коллизии»: проба одного
// вертикального столбца в центре тела. Ширина тела принималась
// параметром и не использовалась НИ РАЗУ — волк радиусом в полблока
// входил в стену дома по плечи. Потолка не было: прыгнув, существо
// уезжало сквозь перекрытие. Опорой считался блок под центром ступней,
// то есть тварь объявлялась стоящей, пока падала сквозь его верхнюю
// половину, — скорость обнулялась, и она зависала над землёй. Ступени
// не было вовсе: любая грядка останавливала стаю насмерть.
// ------------------------------------------------------------
// ------------------------------------------------------------
// Защитники деревни и правда защищают деревню.
//
// Стояла пара несостыковок, из-за которых «бой» был невозможен в
// принципе. Тварь знала ровно одну цель — игрока: волк, забежавший в
// деревню, проходил сквозь жителей насквозь и не получал сдачи.
// Стража искала врага только в Idle и Wander: войдя в бой, она не
// видела ни второго волка, ни того, что первый давно мёртв, и стояла
// над трупом до конца времён. Бежала она по прямой и утыкалась в угол
// первого же дома. Оружия у неё не было вовсе — «урон 7» из воздуха.
// ------------------------------------------------------------
// ------------------------------------------------------------
// Свет: факелы и фонари освещают мир на самом деле.
//
// У BlockDef с самого начала были isEmissive, emitsLight и
// lightLevel; фонарь объявлен с уровнем 13, и деревни ставят его в
// дома. Спрашивать эти поля было НЕКОМУ: ни один шейдер, ни один
// расчёт освещения к ним не обращался. Ночью и в пещере фонарь
// светил ровно столько же, сколько булыжник, — то есть никак.
// ------------------------------------------------------------
void testTorchesLightTheDark() {
    group("свет: факелы и фонари");

    world::blocks();
    items::items();

    char m[220];

    // ---- 1. Факел есть и устроен как факел ----
    {
        const world::BlockDef& t = world::blocks().get(world::TORCH);
        check(t.emitsLight && t.lightLevel > 0, "факел светит");
        check(!t.isSolid && !t.hasCollision,
              "и сквозь него ходят: поставленный в узком ходе он его не запирает");
        check(t.isTransparent, "мешер не склеивает его грани с соседями");
        check(t.hardness < 0.3f, "ломается с одного касания");

        const world::BlockDef& l = world::blocks().get(world::LANTERN);
        check(l.emitsLight && l.lightLevel > 0, "фонарь светит тоже");
        check(!world::blocks().get(world::STONE).emitsLight,
              "а камень — нет");
    }

    // ---- 2. Источник выводится из определения блока ----
    {
        const render::PointLight t =
            render::LightField::lightOfBlock(world::TORCH, { 10, 20, 30 });
        check(t.power > 0.f, "у факела есть яркость");
        std::snprintf(m, sizeof(m), "светит на %.0f блоков", (double)t.radius);
        check(t.radius > 10.f && t.radius <= 16.f, m);
        check(std::fabs(t.pos.x - 10.5f) < 1e-4f &&
              std::fabs(t.pos.y - 20.5f) < 1e-4f &&
              std::fabs(t.pos.z - 30.5f) < 1e-4f,
              "и из центра блока, а не из угла");

        // Цвет — своего же пламени, а не белый.
        std::snprintf(m, sizeof(m), "цвет пламени тёплый: %.2f %.2f %.2f",
                      (double)t.color.r, (double)t.color.g, (double)t.color.b);
        check(t.color.r > t.color.g && t.color.g > t.color.b, m);

        const render::PointLight s =
            render::LightField::lightOfBlock(world::STONE, { 0, 0, 0 });
        check(s.power == 0.f, "камень источником не считается");
        const render::PointLight a =
            render::LightField::lightOfBlock(world::AIR, { 0, 0, 0 });
        check(a.power == 0.f, "и воздух тоже");
    }

    // ---- 3. Факел в руке ----
    {
        const glm::vec3 feet{ 5.f, 64.f, -3.f };
        const render::PointLight h =
            render::LightField::heldLight(world::TORCH, feet);
        check(h.power > 0.f, "несомый факел светит");
        std::snprintf(m, sizeof(m), "из руки, а не из ступней: %.2f над опорой",
                      (double)(h.pos.y - feet.y));
        check(h.pos.y > feet.y + 1.f, m);
        const render::PointLight ground =
            render::LightField::lightOfBlock(world::TORCH, { 0, 0, 0 });
        check(h.power < ground.power, "и чуть слабее вкопанного");

        check(render::LightField::heldLight(world::STONE, feet).power == 0.f,
              "булыжник в руке не светит");
        check(render::LightField::heldLight(world::AIR, feet).power == 0.f,
              "и пустая рука тоже");
    }

    // ---- 4. Обход мира находит светильники ----
    jobs::gJobs.start(2);
    {
        constexpr u64 SEED = 0x11FEu;
        world::ChunkManager world(SEED, 2);
        // Площадка — в околице (ячейка сетки −1, −1): там не бывает ни
        // деревни, ни логова. У самого начала координат с шага 3.11
        // всегда стоит стартовая деревня (world/slice.h), и её фонари
        // попадали бы в обход.
        constexpr i32 OX = -128, OZ = -128;
        bool ready = false;
        for (int i = 0; i < 900 * SLOW_BUILD && !ready; ++i) {
            world.update({ (f32)OX + 8.f, 70.f, (f32)OZ + 8.f });
            ready = world.isReadyAt(OX + 8, OZ + 8) && world.pendingJobs() == 0;
            if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        check(ready, "мир построен");
        if (!ready) { jobs::gJobs.stop(); return; }

        const i32 F = world.generator().surfaceHeight(OX + 8, OZ + 8) + 6;
        for (i32 z = -40; z <= 40; ++z)
            for (i32 x = -40; x <= 40; ++x) {
                world.setVoxel(OX + x, F - 1, OZ + z, world::STONE);
                for (i32 y = F; y < F + 6; ++y) world.setVoxel(OX + x, y, OZ + z, world::AIR);
            }

        const glm::vec3 at{ (f32)OX + 8.5f, (f32)F, (f32)OZ + 8.5f };
        render::LightField lf;

        lf.scan(world, at, 1.f);
        check(lf.blockLightCount() == 0, "на пустой площадке источников нет");

        // ---- 4а. Свет в сетке: правка у света перестраивает соседей ----
        //
        // Свет доходит на LIGHT_MARGIN блоков: факел в 11 блоках от края
        // чанка светит и в соседний, и его сетка — заново. Камень там,
        // куда свет не доходит, — только свой чанк (и соседи у края).
        {
            auto settle = [&]() {
                for (int i = 0; i < 2000 * SLOW_BUILD && world.pendingJobs() > 0; ++i)
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
            };
            settle();
            const i32 tx = OX + 10, tz = OZ + 8;
            const i32 cx = tx >> 5, cz = tz >> 5;
            const std::shared_ptr<world::Chunk> own = world.findChunk(cx, cz);
            const std::shared_ptr<world::Chunk> west = world.findChunk(cx - 1, cz);
            check(own && west, "чанк площадки и его сосед с запада построены");
            if (own && west) {
                check(!own->lightNearY(F),
                      "на высоте площадки свет не доходит: правка в ней соседей не трогает");
                u64 before = west->meshSeq.load();
                world.setVoxel(tx, F, tz, world::STONE);
                world.setVoxel(tx, F, tz, world::AIR);
                check(west->meshSeq.load() == before,
                      "камень в середине чанка без света — сетка соседа прежняя");

                before = west->meshSeq.load();
                world.setVoxel(tx, F, tz, world::TORCH);
                check(west->meshSeq.load() > before,
                      "факел в 11 блоках от края — сосед перестраивается");
                settle();
                check(own->lightNearY(F) && west->lightNearY(F),
                      "и после меша свет у обоих чанков есть");
                // Ниже площадки поле может доходить до лавы в пещере —
                // высоты поля одни на все его источники; выше — нет.
                check(!own->lightNearY(F + world::LIGHT_MAX + 2),
                      "но только на высотах света: выше них правка соседей не трогает");

                before = west->meshSeq.load();
                world.setVoxel(tx + 2, F, tz, world::STONE);
                check(west->meshSeq.load() > before,
                      "камень у света — тоже: свет обходит его иначе");
                world.setVoxel(tx + 2, F, tz, world::AIR);

                before = west->meshSeq.load();
                world.setVoxel(tx, F, tz, world::AIR);
                check(west->meshSeq.load() > before, "сломанный факел — сосед гаснет заново");
                settle();
                check(!own->lightNearY(F), "и света у площадки снова нет");
            }

            // Существа: точечный свет, но сквозь стены — нет.
            {
                const render::PointLight torchLight =
                    render::LightField::lightOfBlock(world::TORCH, { tx, F, tz });
                render::ModelLighting ml;
                ml.world = &world;
                ml.lights = &torchLight;
                ml.count = 1;
                const glm::vec3 at{ (f32)tx + 4.5f, (f32)F + 0.5f, (f32)tz + 0.5f };
                check(ml.seen(at) == 1u, "модель на открытом месте факел видит");
                world.setVoxel(tx + 2, F, tz, world::STONE);
                check(ml.seen(at) == 0u, "за камнем — нет: сквозь стену свет не светит");
                world.setVoxel(tx + 2, F, tz, world::AIR);
                const glm::vec3 far{ (f32)tx + 30.5f, (f32)F + 0.5f, (f32)tz + 0.5f };
                check(ml.seen(far) == 0u, "и дальше радиуса — не светит");
                render::ModelLighting none;
                check(none.seen(at) == ~0u, "без мира и источников — все биты");
                settle();
            }

            // Источники не блоком: тот же список — ничего не стоит.
            const world::LightSeed fire{ { tx, F, tz }, world::FireField::LIGHT_FUEL,
                                         world::FireField::LIGHT_COLOR };
            check(world.setLightSources({ fire }), "огонь мира — новый список");
            check(!world.setLightSources({ fire }), "тот же список — без перестройки");
            std::vector<world::LightSeed> near;
            world.lightSourcesNear({ cx - 1, cz }, near);
            check(near.size() == 1 && near[0] == fire, "до поля соседа он доходит");
            world.lightSourcesNear({ cx + 2, cz }, near);
            check(near.empty(), "а до чанка за два — нет");
            check(world.setLightSources({}), "погас — список пуст");
            settle();
        }

        // Три факела рядом и один далеко за радиусом обхода.
        world.setVoxel(OX + 10, F, OZ + 8, world::TORCH);
        world.setVoxel(OX + 6,  F, OZ + 8, world::TORCH);
        world.setVoxel(OX + 8,  F, OZ + 12, world::TORCH);
        const i32 farX = 8 + render::LightField::SCAN_RADIUS_XZ + 6;
        world.setVoxel(OX + farX, F, OZ + 8, world::TORCH);

        lf.clear();
        lf.scan(world, at, 1.f);
        std::snprintf(m, sizeof(m), "обход нашёл %zu факела из трёх ближних",
                      lf.blockLightCount());
        check(lf.blockLightCount() == 3, m);

        // ---- 5. На GPU уезжают БЛИЖНИЕ ----
        {
            render::PointLight got[render::MAX_GPU_LIGHTS];
            const u32 n = lf.nearest(at, got, render::MAX_GPU_LIGHTS);
            check(n == 3, "все три попали в список");
            f32 prev = -1.f;
            bool sorted = true;
            for (u32 i = 0; i < n; ++i) {
                const f32 d = glm::length(got[i].pos - at);
                if (d < prev - 1e-3f) sorted = false;
                prev = d;
            }
            check(sorted, "и идут от ближнего к дальнему");

            // Больше, чем влезает, не уедет.
            for (i32 k = 0; k < 12; ++k)
                world.setVoxel(OX + 4 + k % 6, F + (k / 6), OZ + 6, world::TORCH);
            lf.clear();
            lf.scan(world, at, 1.f);
            const u32 n2 = lf.nearest(at, got, render::MAX_GPU_LIGHTS);
            std::snprintf(m, sizeof(m), "из %zu источников на GPU уехало %u",
                          lf.blockLightCount(), n2);
            check(lf.blockLightCount() > render::MAX_GPU_LIGHTS &&
                  n2 == render::MAX_GPU_LIGHTS, m);
        }

        // ---- 6. Огонь в руке важнее стены факелов позади ----
        {
            render::PointLight hand =
                render::LightField::heldLight(world::TORCH, at);
            hand.pos = at + glm::vec3(0.f, 1.25f, 0.f);
            lf.beginFrame();
            lf.addTransient(hand);

            render::PointLight got[render::MAX_GPU_LIGHTS];
            const u32 n = lf.nearest(at + glm::vec3(30.f, 0.f, 0.f),
                                     got, render::MAX_GPU_LIGHTS);
            check(n > 0 && glm::length(got[0].pos - hand.pos) < 1e-3f,
                  "подвижный огонь идёт первым, даже если он не ближайший");
            lf.beginFrame();
            check(lf.transientCount() == 0, "и живёт ровно один кадр");
        }
    }
    jobs::gJobs.stop();

    // ---- 7. Источники доезжают до шейдера ----
    {
        render::Camera cam;
        render::PointLight l[2];
        l[0] = render::LightField::lightOfBlock(world::TORCH, { 1, 2, 3 });
        l[1] = render::LightField::lightOfBlock(world::LANTERN, { 9, 9, 9 });
        cam.setLights(l, 2);
        check(cam.lightCount() == 2, "камера приняла два источника");

        const render::CameraUbo u = cam.toUbo(4.0f);
        check((i32)(u.lightInfo.x + 0.5f) == 2, "и сказала шейдеру, сколько их");
        check(std::fabs(u.lightPos[0].w - l[0].radius) < 1e-4f,
              "радиус гашения уехал в w позиции");
        check(u.lightColor[1].w > 0.f, "второй источник тоже светит");
        check(u.lightColor[2].w == 0.f && u.lightPos[2].w == 0.f,
              "а лишние слоты погашены, а не оставлены с мусором");

        // Цвет переводится в линейное — там же, где цвет неба.
        std::snprintf(m, sizeof(m), "цвет линейный: %.2f против %.2f в sRGB",
                      (double)u.lightColor[0].g, (double)l[0].color.g);
        check(u.lightColor[0].g < l[0].color.g - 0.02f, m);

        // Мерцание: яркость гуляет, но остаётся яркостью.
        f32 lo = 1e9f, hi = -1e9f;
        for (int k = 0; k < 60; ++k) {
            const render::CameraUbo t = cam.toUbo((f32)k * 0.05f);
            lo = std::min(lo, t.lightColor[0].w);
            hi = std::max(hi, t.lightColor[0].w);
        }
        std::snprintf(m, sizeof(m), "пламя дрожит: яркость гуляет %.3f..%.3f",
                      (double)lo, (double)hi);
        check(hi > lo && lo > l[0].power * 0.75f && hi <= l[0].power * 1.01f, m);
    }

    // ---- 8. Шейдеры и правда складывают этот свет ----
    //
    // Существа берут весь список; террейн — только несомые, первые
    // lightInfo.y: свет блоков и огня мира у него — в сетке (vLight,
    // ROADMAP 3.5.10).
    {
        const std::string vox = readSource("app/src/main/cpp/shaders/voxel.frag");
        const std::string mob = readSource("app/src/main/cpp/shaders/mob.frag");
        check(!vox.empty() && !mob.empty(), "шейдеры прочитались");
        for (const auto& [name, src, count] :
             { std::tuple<const char*, const std::string&, const char*>{ "террейн", vox, "cam.lightInfo.y" },
               std::tuple<const char*, const std::string&, const char*>{ "существа", mob, "cam.lightInfo.x" } })
        {
            std::snprintf(m, sizeof(m), "%s: точечные источники считаются (%s)", name, count);
            check(src.find(count) != std::string::npos &&
                  src.find("cam.lightPos[i]") != std::string::npos, m);
            std::snprintf(m, sizeof(m), "%s: и попадают в итоговый цвет", name);
            check(src.find("+ torch)") != std::string::npos, m);
        }
        check(vox.find("cam.lightInfo.x") == std::string::npos,
              "террейн не берёт светильники точечными поверх сетки");
        check(vox.find("vec3 torch = pointLights(vWorldPos, N, ao) + baked * ao;") != std::string::npos,
              "террейн: свет сетки — вместе с несомым, под затенением углов");
    }

    // ---- 9. Факел можно взять с собой ----
    {
        const items::ItemDef& d = items::items().get(items::ITEM_TORCH);
        check(d.category == items::ItemCategory::Block,
              "факел — ставящийся предмет");
        check(d.payload.blockId == world::TORCH, "и ставит именно факел");
        check(d.maxStack >= 32, "и носится пачкой");
        check(items::items().blockToItem(world::TORCH) == items::ITEM_TORCH,
              "сломанный факел возвращается предметом");

        // Крафт без станции: темнота застаёт в пещере, а не в деревне.
        const auto& all = crafting::recipes().all();
        bool inField = false;
        for (const auto& r : all)
            if (r.output.itemId == items::ITEM_TORCH &&
                r.station == crafting::StationType::None && r.output.count > 1)
                inField = true;
        check(inField, "и крафтится в поле, пачкой, без верстака");
    }
}

// ------------------------------------------------------------
// Свет в сетке чанка (ROADMAP 3.5.10): светильники видны на всей
// дальности прорисовки. Поле — заливка по воздуху от источника, на
// блок слабее; стены свет держат; угол квада — свет клеток у угла.
// ------------------------------------------------------------
void testBakedLight() {
    group("свет в сетке: светильники видны на всей дальности");

    world::blocks();
    char m[220];
    const u8 TL = world::blockLight(world::blocks().get(world::TORCH));
    check(TL > 10 && TL <= world::LIGHT_MAX, "факел — светильник уровня больше десяти");
    check(world::blockLight(world::blocks().get(world::STONE)) == 0, "камень не светит");

    const std::span<const world::LightSeed> none{};
    world::ChunkNeighbors nb;

    // Пол из камня по y < 10, факел над ним в середине чанка.
    auto floorWithTorch = [&](i32 tx, i32 tz) {
        auto c = std::make_unique<world::Chunk>();
        c->coord = { 0, 0, 0 };
        fillFlat(*c, 10, world::STONE);
        if (tx >= 0) c->draft()[world::chunkIndex(tx, 10, tz)] = world::TORCH;
        return c;
    };

    // ---- 1. Заливка: на блок слабее, в камне — нет ----
    {
        auto c = floorWithTorch(16, 16);
        world::ChunkLight f;
        check(f.compute(*c, nb, c->draftData(), none) && f.seeds() == 1,
              "факел — единственный источник поля");
        std::snprintf(m, sizeof(m), "у факела уровень %u, рядом — %u и %u, в пяти блоках — %u",
                      f.level(16, 10, 16), f.level(17, 10, 16), f.level(16, 11, 16),
                      f.level(21, 10, 16));
        check(f.level(16, 10, 16) == TL && f.level(17, 10, 16) == TL - 1 &&
              f.level(16, 11, 16) == TL - 1 && f.level(21, 10, 16) == TL - 5, m);
        check(f.level(16, 9, 16) == 0, "в камне пола света нет");
        check(f.level(16 + TL, 10, 16) == 0, "дальше уровня свет не доходит");

        // Цвет — пламени, тёплый; слабее — по каналам в той же доле.
        const world::CornerLight a = f.cell(16, 10, 16), b = f.cell(21, 10, 16);
        const u32 ar = a & 0xFFu, ab = (a >> 16) & 0xFFu, br = b & 0xFFu;
        std::snprintf(m, sizeof(m), "свет тёплый: красный %u, синий %u", ar, ab);
        check(ar > ab, m);
        const f32 want = (f32)ar * (f32)(TL - 5) / (f32)TL;
        std::snprintf(m, sizeof(m), "в пяти блоках красный %u, ждали %.1f", br, (double)want);
        check(std::fabs((f32)br - want) <= 1.f, m);

        world::ChunkLight dark;
        auto empty = floorWithTorch(-1, 0);
        check(!dark.compute(*empty, nb, empty->draftData(), none) && !dark.lit(),
              "без светильников поле не освещено");
        check(dark.cell(16, 10, 16) == 0, "и света в нём нет");
    }

    // ---- 2. Стены держат свет, щель пропускает ----
    {
        auto c = floorWithTorch(16, 16);
        // Комната 5×5 изнутри, стены и свод — камень.
        for (i32 y = 10; y <= 14; ++y)
            for (i32 z = 13; z <= 19; ++z)
                for (i32 x = 13; x <= 19; ++x) {
                    const bool wall = x == 13 || x == 19 || z == 13 || z == 19 || y == 14;
                    if (wall) c->draft()[world::chunkIndex(x, y, z)] = world::STONE;
                }
        world::ChunkLight f;
        f.compute(*c, nb, c->draftData(), none);
        check(f.level(18, 10, 16) == TL - 2, "внутри комнаты светло");
        check(f.level(21, 10, 16) == 0, "за стеной — темно: свет сквозь неё не идёт");

        c->draft()[world::chunkIndex(19, 10, 16)] = world::AIR;   // щель
        f.compute(*c, nb, c->draftData(), none);
        check(f.level(21, 10, 16) == TL - 5, "щель в стене свет пропускает");
        check(f.level(21, 10, 18) == TL - 7, "и за угол он заходит, слабея по пути");
    }

    // ---- 2а. Угол грани: между двумя стенами углом свет не просачивается ----
    {
        // Пол освещён; клетка (20, 10, 20) отгорожена со всех сторон —
        // стенами (21, 10, 20) и (20, 10, 21), стенами по x = 19 и z = 19 и
        // сводом, а диагональная клетка (21, 10, 21) светлая.
        auto c = floorWithTorch(24, 24);
        c->draft()[world::chunkIndex(21, 10, 20)] = world::STONE;
        c->draft()[world::chunkIndex(20, 10, 21)] = world::STONE;
        c->draft()[world::chunkIndex(20, 11, 20)] = world::STONE;   // и свод над ней
        for (i32 z = 10; z <= 30; ++z) c->draft()[world::chunkIndex(19, 10, z)] = world::STONE;
        for (i32 x = 10; x <= 30; ++x) c->draft()[world::chunkIndex(x, 10, 19)] = world::STONE;
        world::ChunkLight f;
        f.compute(*c, nb, c->draftData(), none);
        check(f.level(20, 10, 20) == 0 && f.level(21, 10, 21) > 0,
              "клетка за стенами углом тёмная, диагональная — светлая");
        // Верх пола под клеткой (20, 10, 20): клетка перед гранью — она,
        // оси грани — X и Z. Угол +X+Z смотрит на две стены и диагональ.
        const i32 n[3] = { 20, 10, 20 };
        world::CornerLight out[4];
        f.face(n, 0, 2, out);
        check(out[2] == 0, "угол у двух стен свет диагонали не берёт");
    }

    // ---- 3. Свет заходит в соседний чанк ----
    {
        auto a = floorWithTorch(31, 16);
        auto b = floorWithTorch(-1, 0);
        b->coord = { 1, 0, 0 };
        world::ChunkNeighbors nbB;
        nbB.nx = a.get();
        world::ChunkLight f;
        check(f.compute(*b, nbB, b->draftData(), none), "факел соседа — источник и этого поля");
        std::snprintf(m, sizeof(m), "за границей чанка: %u у края, %u в кайме",
                      f.level(0, 10, 16), f.level(-1, 10, 16));
        check(f.level(0, 10, 16) == TL - 1 && f.level(-1, 10, 16) == TL, m);

        world::ChunkLight alone;
        alone.compute(*a, nb, a->draftData(), none);
        check(alone.level(32, 10, 16) == 0,
              "соседа нет — его клетки свет не пропускают: когда он встанет, чанк перестроится");
    }

    // ---- 4. Источник не блоком — огонь мира ----
    {
        auto c = floorWithTorch(-1, 0);
        const world::LightSeed fire[1] = { { { 8, 10, 8 }, world::FireField::LIGHT_FUEL,
                                             world::FireField::LIGHT_COLOR } };
        world::ChunkLight f;
        check(f.compute(*c, nb, c->draftData(), fire) && f.level(8, 10, 8) == world::FireField::LIGHT_FUEL,
              "огонь мира светит в поле своим уровнем");
        const world::LightSeed far[1] = { { { 8 + 32 + world::LIGHT_MARGIN, 10, 8 }, 15,
                                            world::FireField::LIGHT_COLOR } };
        check(!f.compute(*c, nb, c->draftData(), far), "дальше каймы — до чанка не достаёт");
    }

    // ---- 5. Сетка: свет в углах, квады с разным светом не сливаются ----
    {
        auto flat = floorWithTorch(-1, 0);
        std::vector<world::Quad> quads;
        world::MeshLightIo io;
        world::buildGreedyMesh(*flat, nb, quads, &io);
        usize topFlat = 0;
        for (const auto& q : quads) if (q.v0.face == 2) ++topFlat;
        check(io.seeds == 0, "у пола без светильников источников нет");

        auto lit = floorWithTorch(16, 16);
        world::buildGreedyMesh(*lit, nb, quads, &io);
        check(io.seeds == 1, "мешер нашёл факел");
        usize topLit = 0, bright = 0, darkFar = 0;
        for (const auto& q : quads) {
            if (q.v0.face != 2 || q.v0.pos.y != 10.f) continue;
            ++topLit;
            const bool any = (q.light[0] | q.light[1] | q.light[2] | q.light[3]) != 0;
            const f32 cx = q.v0.pos.x + 0.5f * (q.du.x + q.dv.x);
            const f32 cz = q.v0.pos.z + 0.5f * (q.du.z + q.dv.z);
            if (any && std::fabs(cx - 16.5f) < 2.f && std::fabs(cz - 16.5f) < 2.f) ++bright;
            // Квад, что накрывает угловую клетку (0, 0): до неё от факела
            // 32 блока пути — темно.
            const f32 x0 = std::min(q.v0.pos.x, q.v0.pos.x + q.du.x + q.dv.x);
            const f32 x1 = std::max(q.v0.pos.x, q.v0.pos.x + q.du.x + q.dv.x);
            const f32 z0 = std::min(q.v0.pos.z, q.v0.pos.z + q.du.z + q.dv.z);
            const f32 z1 = std::max(q.v0.pos.z, q.v0.pos.z + q.du.z + q.dv.z);
            if (!any && x0 < 0.5f && x1 > 0.5f && z0 < 0.5f && z1 > 0.5f) ++darkFar;
        }
        std::snprintf(m, sizeof(m), "верх пола: %zu квад без света, %zu со светом", topFlat, topLit);
        check(topFlat == 1 && topLit > topFlat, m);
        check(bright > 0, "у факела пол освещён");
        check(darkFar > 0, "а у дальнего края — нет");

        // Поток вершины — только у освещённых квадов, и они лежат подряд
        // (LitRange); у чанка без света потока нет.
        std::vector<render::VoxelVertex> verts;
        std::vector<render::VoxelLight> vl;
        std::vector<u32> idx;
        u32 opaque = 0;
        render::LitRange lr;
        render::buildChunkVertices(*lit, quads, verts, idx, opaque, nullptr, &vl, &lr);
        check(sizeof(render::VoxelLight) == 4, "свет вершины — 4 байта");
        std::snprintf(m, sizeof(m), "поток света — %zu вершин из %zu: только освещённые квады",
                      vl.size(), verts.size());
        check(!vl.empty() && vl.size() < verts.size(), m);
        const bool rangeOk = !lr.empty() && lr.endIndex <= idx.size() &&
                             (lr.endIndex - lr.firstIndex) / 6 * 4 == vl.size() &&
                             lr.firstVertex == idx[lr.firstIndex] && lr.endIndex <= opaque;
        check(rangeOk, "освещённые квады подряд: их индексы и вершины потока сходятся");
        bool eachLit = rangeOk;
        for (u32 i = lr.firstIndex; rangeOk && i < lr.endIndex; i += 6) {
            const u32 b = idx[i] - lr.firstVertex;
            u32 any = 0;
            for (u32 k = 0; k < 4; ++k) any |= (u32)vl[b + k].r | vl[b + k].g | vl[b + k].b;
            eachLit &= any != 0;
        }
        check(eachLit, "и у каждого из них свет есть");
        usize litQuads = 0;
        for (const auto& q : quads) litQuads += (q.light[0] | q.light[1] | q.light[2] | q.light[3]) != 0;
        check(litQuads * 6 == (usize)(lr.endIndex - lr.firstIndex),
              "а вне куска освещённых квадов нет");

        // Полупрозрачное со светом — вода у факела: кусок света переходит
        // через границу непрозрачной части и продолжается в начале
        // полупрозрачной.
        {
            auto pond = floorWithTorch(16, 16);
            for (i32 z = 15; z <= 17; ++z)
                for (i32 x = 18; x <= 20; ++x) pond->draft()[world::chunkIndex(x, 10, z)] = world::WATER;
            std::vector<world::Quad> pq;
            world::buildGreedyMesh(*pond, nb, pq);
            std::vector<render::VoxelVertex> pv;
            std::vector<render::VoxelLight> pl;
            std::vector<u32> pi;
            u32 pOpaque = 0;
            render::LitRange pr;
            render::buildChunkVertices(*pond, pq, pv, pi, pOpaque, nullptr, &pl, &pr);
            std::snprintf(m, sizeof(m), "вода у факела в куске света: индексы %u..%u, непрозрачных %u из %zu",
                          pr.firstIndex, pr.endIndex, pOpaque, pi.size());
            check(pr.firstIndex < pOpaque && pr.endIndex > pOpaque && pr.endIndex <= pi.size(), m);
            check((pr.endIndex - pr.firstIndex) / 6 * 4 == pl.size(),
                  "и поток света — ровно его вершины");
        }

        // Куски вызова отрисовки (ChunkRenderer::drawMesh).
        {
            render::LitPiece pc[3];
            render::LitRange r;
            r.firstIndex = 60; r.endIndex = 120; r.firstVertex = 40;
            u32 n = render::litPieces(0, 90, r, pc);   // непрозрачное: 0..90, свет 60..
            check(n == 2 && !pc[0].lit && pc[0].first == 0 && pc[0].count == 60 &&
                  pc[1].lit && pc[1].first == 60 && pc[1].count == 30,
                  "непрозрачное: кусок без света, затем со светом");
            n = render::litPieces(90, 60, r, pc);      // полупрозрачное: 90..150
            check(n == 2 && pc[0].lit && pc[0].first == 90 && pc[0].count == 30 &&
                  !pc[1].lit && pc[1].first == 120 && pc[1].count == 30,
                  "полупрозрачное: кусок со светом, затем без");
            n = render::litPieces(0, 200, r, pc);
            check(n == 3 && !pc[0].lit && pc[1].lit && !pc[2].lit &&
                  pc[0].count + pc[1].count + pc[2].count == 200, "весь меш — три куска без пропусков");
            n = render::litPieces(0, 90, render::LitRange{}, pc);
            check(n == 1 && !pc[0].lit && pc[0].count == 90, "без света — один вызов, как прежде");
            check(render::litPieces(5, 0, r, pc) == 0, "пусто — ни одного");
        }
        world::buildGreedyMesh(*flat, nb, quads);
        render::buildChunkVertices(*flat, quads, verts, idx, opaque, nullptr, &vl);
        check(vl.empty(), "у чанка без света потока нет: рендер берёт общий нулевой");

        // «Источники света: Off» — мешер свет не считает.
        world::setMeshLight(false);
        world::buildGreedyMesh(*lit, nb, quads, &io);
        bool anyLight = false;
        for (const auto& q : quads) anyLight |= (q.light[0] | q.light[1] | q.light[2] | q.light[3]) != 0;
        world::setMeshLight(true);
        check(io.seeds == 0 && !anyLight, "свет выключен — в сетке его нет");
    }

    // ---- 5а. Растения — свет из сетки (ответ автора 26 октября 2026) ----
    {
        auto c = floorWithTorch(16, 16);
        std::vector<world::FloraInstance> plants(2);
        plants[0].lx = 18; plants[0].lz = 16; plants[0].y = 10; plants[0].kind = world::FloraKind::Grass;
        plants[1].lx = 1;  plants[1].lz = 1;  plants[1].y = 10; plants[1].kind = world::FloraKind::Grass;
        std::vector<world::CornerLight> fl;
        std::vector<world::Quad> quads;
        world::MeshLightIo io;
        io.flora = plants;
        io.floraLight = &fl;
        world::buildGreedyMesh(*c, nb, quads, &io);
        check(fl.size() == plants.size(), "у каждого растения свой свет");
        check(fl.size() == 2 && fl[0] != 0 && fl[1] == 0,
              "трава у факела освещена, в дальнем углу — нет");

        auto dark = floorWithTorch(-1, 0);
        world::buildGreedyMesh(*dark, nb, quads, &io);
        check(fl.empty(), "у чанка без света списка нет");

        // Свет доезжает до экземпляра на видеокарте.
        render::FloraBatch b;
        b.beginOrtho(32.f);
        const std::vector<world::CornerLight> two = { 0x00102030u, 0u };
        b.addChunk({ 0.f, 0.f, 0.f }, plants, &two);
        b.finish(nullptr);
        bool got = false;
        for (const auto& inst : b.instances()) got |= inst.light == 0x00102030u;
        check(got, "экземпляр растения несёт свет своей клетки");
        check(sizeof(render::FloraGpuInstance) == 20 &&
              render::FLORA_ATTR_COUNT == 6 && render::FLORA_ATTRS[5].location == 5 &&
              render::FLORA_ATTRS[5].offset == offsetof(render::FloraGpuInstance, light),
              "конвейер растений читает свет пятым входом");

        const std::string fv = readSource("app/src/main/cpp/shaders/flora.vert");
        const std::string mf = readSource("app/src/main/cpp/shaders/mob.frag");
        check(fv.find("layout(location = 5) in vec4 iLight;") != std::string::npos &&
              fv.find("vBaked  = iLight.rgb * fade;") != std::string::npos,
              "растения гасят свет сетки за дальностью света, как земля");
        check(fv.find("(1u << carried) - 1u") != std::string::npos,
              "из точечных растениям — только несомые");
        check(mf.find("pointLights(vWorldPos, N, 1.0) + vBaked * vBaked") != std::string::npos &&
              mf.find("(vLights & (1u << uint(i))) == 0u") != std::string::npos,
              "mob.frag: свет сетки плюс точечные — по маске");
    }

    // ---- 5б. Существа: точечный свет, но не сквозь стены ----
    {
        check(render::VOXMODEL_ATTR_COUNT == 9 && render::VOXMODEL_ATTRS[8].location == 8 &&
              render::VOXMODEL_ATTRS[8].format == VK_FORMAT_R32_UINT &&
              render::VOXMODEL_ATTRS[8].offset == offsetof(render::VoxelModelInstance, lights),
              "у экземпляра модели — маска видимых источников");
        render::VoxelModelInstance inst{};
        check(inst.lights == ~0u, "по умолчанию светят все: старые пути не темнеют");
        const std::string vm = readSource("app/src/main/cpp/src/render/voxel_model_renderer.cpp");
        const std::string rs = readSource("app/src/main/cpp/src/render/render_system.cpp");
        check(vm.find("lighting_->seen(") != std::string::npos &&
              rs.find("lf.lighting      = &modelLighting_;") != std::string::npos,
              "маску ставит рендер моделей по источникам кадра");
    }

    // ---- 6. Дальность света — по «Детализации объектов» ----
    {
        using config::LightQuality; using config::ObjectDetail;
        check(config::meshLightRange(LightQuality::Off, ObjectDetail::Full) == 0.f,
              "«Источники света: Off» — света в сетке нет");
        check(config::meshLightRange(LightQuality::High, ObjectDetail::Low) == 4.f * world::CHUNK_SIZE,
              "детализация Low — четыре чанка");
        check(config::meshLightRange(LightQuality::Low, ObjectDetail::High) >= 1.0e5f &&
              config::meshLightRange(LightQuality::High, ObjectDetail::Full) >= 1.0e5f,
              "High и «Полная» — вся дальность прорисовки");
        check(config::meshLightRange(LightQuality::Low, ObjectDetail::Low) ==
              config::meshLightRange(LightQuality::High, ObjectDetail::Low),
              "Low и High источников — одна дальность: они про несомый свет");

        render::Camera cam;
        render::PointLight l[2];
        l[0] = render::LightField::heldLight(world::TORCH, { 0.f, 64.f, 0.f });
        l[1] = render::LightField::lightOfBlock(world::LANTERN, { 9, 9, 9 });
        cam.setLights(l, 2, 1);
        cam.setMeshLightRange(128.f, config::MESH_LIGHT_FADE);
        const render::CameraUbo u = cam.toUbo(1.f);
        check((i32)(u.lightInfo.x + 0.5f) == 2 && (i32)(u.lightInfo.y + 0.5f) == 1,
              "шейдеру — сколько всего и сколько из них несомых");
        check(u.lightInfo.z == 128.f && u.lightInfo.w == config::MESH_LIGHT_FADE,
              "и дальность света сетки с шириной, на которой он гаснет");

        render::LightField lf;
        render::PointLight spot = l[1];
        spot.inMesh = true;
        lf.addTransient(l[0]);
        lf.addTransient(spot);
        render::PointLight got[render::MAX_GPU_LIGHTS];
        const u32 n = lf.nearest({ 0.f, 64.f, 0.f }, got, render::MAX_GPU_LIGHTS);
        check(n == 2 && lf.carriedIn(n) == 1 && lf.transientCount() == 1,
              "огонь в сетке — не несомый: моделям светит, террейну — из сетки");
    }

    // ---- 7. Шейдеры: поток света доходит до фрагмента ----
    {
        const std::string vv = readSource("app/src/main/cpp/shaders/voxel.vert");
        const std::string vf = readSource("app/src/main/cpp/shaders/voxel.frag");
        check(vv.find("layout(location = 2) in vec4 inLight;") != std::string::npos &&
              vv.find("layout(location = 6) out vec3 vLight;") != std::string::npos,
              "вершинный шейдер берёт свет вторым потоком");
        check(vv.find("smoothstep(cam.lightInfo.z - cam.lightInfo.w, cam.lightInfo.z, far)") !=
              std::string::npos, "и гасит его за дальностью света");
        check(vf.find("layout(location = 6) in highp vec3  vLight;") != std::string::npos &&
              vf.find("vec3(vLight * vLight)") != std::string::npos,
              "фрагментный возводит его в квадрат — обратно в линейную яркость");
        const vk::PipelineDesc d = render::voxelPipelineDesc(VK_NULL_HANDLE, VK_NULL_HANDLE,
                                                             VK_FORMAT_D32_SFLOAT);
        check(d.bindingCount == 2 && d.attrCount == 3 && d.attrs[2].location == 2 &&
              d.attrs[2].binding == 1 && d.bindings[1].stride == sizeof(render::VoxelLight),
              "конвейер террейна: свет — второй привязкой, входом 2");
        vk::PipelineDesc s = d;
        render::keepVoxelGeometryOnly(s);
        check(s.bindingCount == render::VOXEL_GEOMETRY_BINDINGS && s.attrCount == 2,
              "тени берут только геометрию");
    }
}

namespace {

// ------------------------------------------------------------
// Витрина: все модели проекта разом.
//
// Модели живут в разных местах — мобы в своём реестре, NPC в своём,
// игрок отдельно. Посмотреть на них ВМЕСТЕ было негде, а ошибка вида
// «у этого ноги короче туловища» видна только рядом с остальными:
// поодиночке она выглядит замыслом.

// ------------------------------------------------------------
// Ходьба никуда не телепортирует
//
// Самая заметная беда в игре: игрока дёргало вбок почти на целый блок
// за кадр, а иногда забрасывало на крышу дома. Все прежние проверки
// управления при этом проходили — они смотрели ТОЛЬКО на высоту
// подъёма на ступень, на ровном полигоне, на 60 кадрах в секунду.
// Ни одна не мерила смещение по горизонтали и ни одна не выходила на
// настоящий рельеф.
//
// Причин было две, и они складывались в цепочку.
//
// 1. `moveAxis` выбирал препятствием КРАЙНИЙ твёрдый блок из всех,
//    что задевает коробка, не проверяя, впереди ли он по ходу. Плюс
//    рамка перебора была расширена на EPS по ВСЕМ осям, поэтому в
//    горизонтальное движение попадал слой пола под ногами — а пол
//    твёрдый в каждом столбце. Игрока приставляло к дальней грани
//    собственного пола, то есть отбрасывало назад на блок.
// 2. Отброшенный назад игрок оказывался внутри геометрии;
//    спасательный подъём выталкивал его вверх, а `snapDown` —
//    функция «притянуть к земле» — ставила его на ВЕРХ того блока, в
//    котором он застрял. Почти целый блок вверх за кадр. Кадр за
//    кадром это и есть подъём по стене дома до конька.
//
// Замер на настоящем рельефе, сорок секунд ходьбы: было 11–12 рывков
// вбок за прогон, худший −1.098 блока за кадр; стало ноль на всех
// частотах кадров.
//
// Проверяется ИНВАРИАНТ, а не отдельный случай: разрешение
// столкновений вправе укоротить шаг, но не развернуть его.

// ------------------------------------------------------------
// Изометрия снимка: строгая, а не «похожая на»
//
// Изометрия — это не «вид под углом». Это ровно одно возвышение
// камеры, при котором три оси мира дают на картинке три направления,
// попарно разнесённые на 120°, и единичные отрезки всех трёх осей
// получают ОДИНАКОВУЮ длину. Отсюда и название: iso-metric.
//
// Проверяется именно это свойство, а не то, что картинка «выглядит
// изометрично»: подобранный на глаз угол проходит любой осмотр и
// проваливает счёт.


// ------------------------------------------------------------
// Превью миров: PNG читается обратно, атлас собирается, лишние
// файлы убираются.
//
// Превью лежат на диске PNG — их открывает и галерея, — а показать их
// игра может, только прочитав обратно. Читает она своим разборщиком,
// и проверять его надо на всём, что допускает стандарт для нашего
// формата: пять фильтров строки, а не три, которые пишет encodePng.
// ------------------------------------------------------------


/// Собрать PNG руками: заданные фильтры по строкам. encodePng
/// Average и Paeth не пишет, а читать их разборщик обязан.
std::vector<u8> handPng(const std::vector<u8>& rgb, u32 w, u32 h,
                        const std::vector<u8>& filters) {
    const usize stride = (usize)w * 3;
    std::vector<u8> raw;
    for (u32 y = 0; y < h; ++y) {
        const u8 f = filters[y % filters.size()];
        raw.push_back(f);
        const u8* cur = &rgb[stride * y];
        const u8* up = y ? &rgb[stride * (y - 1)] : nullptr;
        for (usize i = 0; i < stride; ++i) {
            const int a = i >= 3 ? cur[i - 3] : 0;
            const int b = up ? up[i] : 0;
            const int c = (up && i >= 3) ? up[i - 3] : 0;
            int pred = 0;
            switch (f) {
                case 1: pred = a; break;
                case 2: pred = b; break;
                case 3: pred = (a + b) / 2; break;
                case 4: {
                    const int pp = a + b - c;
                    const int pa = std::abs(pp - a), pb = std::abs(pp - b),
                              pc = std::abs(pp - c);
                    pred = (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
                    break;
                }
                default: break;
            }
            raw.push_back((u8)(cur[i] - pred));
        }
    }
    const std::vector<u8> z = save::zcompress(raw, 6);
    std::vector<u8> out = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    auto be = [&](u32 v) {
        out.push_back((u8)(v >> 24)); out.push_back((u8)(v >> 16));
        out.push_back((u8)(v >> 8));  out.push_back((u8)v);
    };
    auto chunk = [&](const char* type, const std::vector<u8>& d) {
        be((u32)d.size());
        const usize from = out.size();
        out.insert(out.end(), type, type + 4);
        out.insert(out.end(), d.begin(), d.end());
        be(save::crc32_compute(&out[from], 4 + d.size()));
    };
    std::vector<u8> ihdr = { (u8)(w >> 24), (u8)(w >> 16), (u8)(w >> 8), (u8)w,
                             (u8)(h >> 24), (u8)(h >> 16), (u8)(h >> 8), (u8)h,
                             8, 2, 0, 0, 0 };
    chunk("IHDR", ihdr);
    chunk("IDAT", z);
    chunk("IEND", {});
    return out;
}

} // namespace

void testWorldPreviewFiles() {
    group("превью миров: PNG обратно, атлас, уборка");

    // ---- 1. Разбор PNG: все пять фильтров ----
    const u32 W = 53, H = 31;
    std::vector<u8> src((usize)W * H * 3);
    for (u32 y = 0; y < H; ++y)
        for (u32 x = 0; x < W; ++x) {
            u8* px = &src[((usize)y * W + x) * 3];
            px[0] = (u8)(x * 5 + y);
            px[1] = (u8)((x ^ y) * 9);
            px[2] = (u8)(((x / 4) + (y / 4)) % 2 ? 30 : 210);
        }
    {
        std::vector<u8> rgb; u32 w = 0, h = 0;
        const std::vector<u8> png = render::encodePng(src.data(), W, H);
        check(render::decodePng(png, rgb, w, h) && w == W && h == H && rgb == src,
              "что пишет encodePng, то и читается — до байта");

        const std::vector<u8> all5 = handPng(src, W, H, { 0, 1, 2, 3, 4 });
        rgb.clear();
        check(render::decodePng(all5, rgb, w, h) && rgb == src,
              "все пять фильтров строки снимаются верно");

        // Порча: перевёрнутый байт данных — контрольная сумма не
        // сходится, и файл не принимается за целый.
        std::vector<u8> bad = png;
        bad[bad.size() / 2] ^= 0x5A;
        check(!render::decodePng(bad, rgb, w, h), "испорченный файл отвергается");
        std::vector<u8> cut(png.begin(), png.begin() + (long)(png.size() / 2));
        check(!render::decodePng(cut, rgb, w, h), "оборванный файл отвергается");
        check(!render::decodePng({ 1, 2, 3 }, rgb, w, h), "не PNG отвергается");
    }

    // ---- 2. Запись на диск через временный файл ----
    {
        const std::string path = "build/hostcheck/preview_rt.png";
        std::remove(path.c_str());
        check(render::writePngFile(path.c_str(), src.data(), W, H),
              "превью записалось");
        std::vector<u8> rgb; u32 w = 0, h = 0;
        check(render::readPngFile(path.c_str(), rgb, w, h) && rgb == src,
              "и читается с диска тем же");
        FILE* tmp = std::fopen((path + ".tmp").c_str(), "rb");
        check(tmp == nullptr, "временного файла после записи не осталось");
        if (tmp) std::fclose(tmp);
        std::remove(path.c_str());
        check(!render::readPngFile(path.c_str(), rgb, w, h),
              "нет файла — нет картинки, без падения");
    }

    // ---- 3. Атлас ----
    {
        check(ui::buildPreviewAtlas({}, 3).width == 0, "пустой список — пустой атлас");
        std::vector<ui::PreviewImage> none(9);
        const ui::PreviewAtlas empty = ui::buildPreviewAtlas(none, 3);
        check(empty.width == 0 && empty.cells.size() == 9 && !empty.cells[0].has,
              "девять миров без превью — атласа нет, ячейки пусты");

        // Большой снимок уменьшается, маленький не растягивается.
        const u32 BW = 800, BH = 400, SW = 100, SH = 60;
        std::vector<u8> big((usize)BW * BH * 3, 0), small((usize)SW * SH * 3, 0);
        for (usize i = 0; i < big.size(); i += 3) { big[i] = 200; big[i + 1] = 40; big[i + 2] = 10; }
        for (usize i = 0; i < small.size(); i += 3) { small[i] = 10; small[i + 1] = 180; small[i + 2] = 90; }
        std::vector<ui::PreviewImage> imgs(5);
        imgs[0] = { big.data(), BW, BH };
        imgs[3] = { small.data(), SW, SH };
        const ui::PreviewAtlas a = ui::buildPreviewAtlas(imgs, 3);
        check(a.width > 0 && a.rgba.size() == (usize)a.width * a.height * 4,
              "атлас собран");
        const ui::PreviewCell& cb = a.cells[0];
        const ui::PreviewCell& cs = a.cells[3];
        check(cb.has && cs.has && !a.cells[1].has, "ячейки помечены по наличию снимка");
        check(cb.w <= ui::PreviewAtlas::CELL_W && cb.h <= ui::PreviewAtlas::CELL_H,
              "большой снимок вписан в ячейку");
        check(std::fabs(cb.aspect - (f32)BW / (f32)BH) < 0.03f,
              "и пропорции его сохранены");
        check(cs.w == SW && cs.h == SH, "маленький не растянут");

        bool uvOk = true;
        for (const auto& c : a.cells) {
            if (!c.has) continue;
            if (!(c.u0 >= 0.f && c.u1 <= 1.f && c.v0 >= 0.f && c.v1 <= 1.f &&
                  c.u0 < c.u1 && c.v0 < c.v1)) uvOk = false;
        }
        check(uvOk, "текстурные координаты внутри атласа");

        // Цвет в середине ячейки — цвет снимка; поле — фон.
        auto at = [&](f32 u, f32 v) {
            const u32 x = std::min(a.width - 1, (u32)(u * (f32)a.width));
            const u32 y = std::min(a.height - 1, (u32)(v * (f32)a.height));
            return &a.rgba[((usize)y * a.width + x) * 4];
        };
        const u8* mid = at((cb.u0 + cb.u1) * 0.5f, (cb.v0 + cb.v1) * 0.5f);
        check(mid[0] == 200 && mid[1] == 40 && mid[2] == 10,
              "середина ячейки — цвет снимка");
        const u8* corner = &a.rgba[0];
        check(corner[0] == ui::PreviewAtlas::BG_R && corner[1] == ui::PreviewAtlas::BG_G &&
              corner[2] == ui::PreviewAtlas::BG_B, "поле между ячейками — цвет фона снимка");
    }

    // ---- 4. Файл превью — по зерну, лишние убираются ----
    {
        const std::string dir = "build/hostcheck/previews";
        ::mkdir("build/hostcheck", 0755);
        ::mkdir(dir.c_str(), 0755);
        const u64 KEEP = 0x1234ABCDull, GONE = 0xFEEDull;
        const std::string pk = save::worldPreviewPath(dir, KEEP);
        const std::string pg = save::worldPreviewPath(dir, GONE);
        check(pk == dir + "/world_000000001234abcd.png", "имя файла — зерно в 16 hex");
        const std::string other = dir + "/world_notmine.png";
        for (const auto& f : { pk, pg, other }) {
            FILE* fp = std::fopen(f.c_str(), "wb");
            if (fp) { std::fputc('x', fp); std::fclose(fp); }
        }
        const u32 removed = save::prunePreviews(dir, { KEEP });
        auto exists = [](const std::string& f) {
            FILE* fp = std::fopen(f.c_str(), "rb");
            if (fp) std::fclose(fp);
            return fp != nullptr;
        };
        check(removed == 1 && exists(pk) && !exists(pg),
              "превью мира, которого нет в слотах, удаляется, нужное — нет");
        check(exists(other), "чужие файлы не трогаются, даже похожие");
        std::remove(pk.c_str());
        std::remove(other.c_str());
    }
}


// ------------------------------------------------------------
// Снимок: растения мира — те же, что в игре, и в кадре целиком.
// ------------------------------------------------------------
void testIsoSnapshotShowsNature() {
    group("снимок: растения мира, обрезка по коробке");
    char m[220];

    // ---- 1. Ступень детальности при ортографии ----
    //
    // Блок везде одного размера: ступень — по размеру вокселя в
    // пикселях. Мельче полутора пикселей воксель не различить.
    {
        using world::FloraKind;
        bool ok = true, monotone = true;
        for (u32 k = 0; k < (u32)FloraKind::Count; ++k) {
            u32 prev = 0;
            for (f32 ppb : { 32.f, 16.f, 12.f, 8.f, 4.f, 2.f, 1.f }) {
                const u32 lod = render::FloraBatch::orthoLod((FloraKind)k, ppb);
                if (lod >= render::FLORA_LODS) ok = false;
                if (lod < prev) monotone = false;
                prev = lod;
                const f32 px = render::floraVoxelSize((FloraKind)k) * ppb * (f32)(1u << lod);
                if (lod + 1 < render::FLORA_LODS &&
                    px < render::FloraBatch::ORTHO_MIN_VOXEL_PX) ok = false;
            }
        }
        check(ok, "ступень не мельче полутора пикселей на воксель, пока есть куда огрублять");
        check(monotone, "чем мельче масштаб, тем грубее ступень");
        std::snprintf(m, sizeof(m), "на обычных 12 пикселях на блок трава — ступень %u, дерево — %u",
                      render::FloraBatch::orthoLod(world::FloraKind::Grass, 12.f),
                      render::FloraBatch::orthoLod(world::FloraKind::Oak, 12.f));
        check(render::FloraBatch::orthoLod(world::FloraKind::Grass, 12.f) == 0 &&
              render::FloraBatch::orthoLod(world::FloraKind::Oak, 12.f) == 0, m);
    }

    // ---- 2. Дальности нет: рисуется всё, что дали ----
    {
        world::FloraInstance grass{};
        grass.kind = world::FloraKind::Grass;
        grass.lx = 4; grass.lz = 4; grass.y = 60;
        std::vector<world::FloraInstance> list(1, grass);
        const glm::vec3 far{ 5000.f, 0.f, 5000.f };

        render::FloraBatch game;
        game.begin(glm::vec3(0.f));
        game.addChunk(far, list);
        game.finish(nullptr);
        render::FloraBatch ortho;
        ortho.beginOrtho(12.f);
        ortho.addChunk(far, list);
        ortho.finish(nullptr);
        check(game.instances().empty(), "в игре трава за сорок блоков не рисуется");
        check(ortho.instances().size() == 1, "на снимке — рисуется, где бы ни стояла");
        if (!ortho.instances().empty()) {
            const glm::vec3 base = render::FloraBatch::basePosition(far, grass);
            check(ortho.instances()[0].pos == base,
                  "и стоит там же, где её поставила бы игра");
        }
    }

    // ---- 3. Габариты моделей ----
    {
        const std::vector<render::VoxelMesh> meshes = render::buildFloraMeshes();
        const std::vector<render::FloraExtent> ext = render::floraExtents(meshes);
        bool all = ext.size() == render::floraModelCount();
        for (const auto& e : ext)
            if (!(e.height > 0.f && e.radius > 0.f)) all = false;
        check(all, "у каждой модели растения есть высота и радиус");
        const f32 oak = ext[render::floraModelIndex(world::FloraKind::Oak, 0)].height;
        const f32 grass = ext[render::floraModelIndex(world::FloraKind::Grass, 0)].height;
        std::snprintf(m, sizeof(m), "дуб выше травы: %.1f против %.2f блока", (double)oak, (double)grass);
        check(oak > grass * 4.f && oak > 3.f, m);
    }

    // ---- 4. Обрезка меша по коробке ----
    //
    // Чанк (0, 0), область x 10..20, z 5..15, дно на 30.
    {
        const render::iso::Area area{ 10, 5, 10 };   // x0, z0, сторона
        auto quad = [](u8 face, glm::vec3 pos, glm::vec3 du, glm::vec3 dv) {
            world::Quad q{};
            q.v0.face = face; q.v0.pos = pos; q.du = du; q.dv = dv;
            for (int i = 0; i < 4; ++i) { q.ao[i] = (u8)i; q.sky[i] = (u8)(7 - i); }
            return q;
        };
        std::vector<world::Quad> qs = {
            quad(2, { 0, 40, 0 }, { 32, 0, 0 }, { 0, 0, 32 }),   // верх на весь чанк
            quad(0, { 5, 40, 8 }, { 0, 1, 0 }, { 0, 0, 1 }),     // +X клетки 4 — вне
            quad(1, { 12, 0, 8 }, { 0, 50, 0 }, { 0, 0, 1 }),    // -X, до самого низа
            quad(2, { 12, 40, 8 }, { 2, 0, 0 }, { 0, 0, 3 }),    // целиком внутри
            quad(2, { 12, 20, 8 }, { 2, 0, 0 }, { 0, 0, 3 }),    // ниже дна
        };
        const world::Quad inside = qs[3];
        render::IsoSnapshot::clipQuadsToBox(area, 30, { 0, 0 }, qs);
        std::snprintf(m, sizeof(m), "за коробкой отброшено %zu граней из 5", 5 - qs.size());
        check(qs.size() == 3, m);
        if (qs.size() == 3) {
            const world::Quad& top = qs[0];
            check(top.v0.pos == glm::vec3(10, 40, 5) && top.du == glm::vec3(10, 0, 0) &&
                  top.dv == glm::vec3(0, 0, 10),
                  "грань на весь чанк сужена ровно до области");
            check(top.ao[1] == 1 && top.sky[2] == 5,
                  "затенение углов у обрезанной грани прежнее");
            const world::Quad& side = qs[1];
            check(side.v0.pos.y == 30.f && side.du.y == 20.f,
                  "бок до самого низа обрезан по дну коробки");
            check(std::memcmp(&qs[2], &inside, sizeof(world::Quad)) == 0,
                  "грань внутри коробки не тронута");
        }
    }
}

// ------------------------------------------------------------
void testShowcaseHoldsEveryModel() {
    group("витрина: все модели проекта разом");

    entity::ShowcaseSlot slots[entity::SHOWCASE_MAX];
    const u8 n = entity::buildShowcase(slots, entity::SHOWCASE_MAX, 1.2f, 0.7f);

    char m[200];
    std::snprintf(m, sizeof(m), "на витрине моделей: %u", (unsigned)n);
    check(n >= 1u + (npc::NPC_COUNT - 1) + (mobs::MOB_COUNT - 1), m);

    // ---- Витрина детерминированна ----
    //
    // Ни времени, ни случайности, ни зерна мира. Иначе два прогона
    // дают разное, и сравнивать нечего.
    {
        entity::ShowcaseSlot a[entity::SHOWCASE_MAX], b[entity::SHOWCASE_MAX];
        const u8 na = entity::buildShowcase(a, entity::SHOWCASE_MAX, 1.2f, 0.7f);
        const u8 nb = entity::buildShowcase(b, entity::SHOWCASE_MAX, 1.2f, 0.7f);
        bool same = (na == nb);
        for (u8 i = 0; i < na && same; ++i)
            same = (a[i].rig == b[i].rig) && (a[i].pos == b[i].pos);
        check(same, "два прогона дают одну и ту же витрину");
    }

    // ---- Ни одна модель не сломана ----
    int notGrounded = 0, tooTall = 0, noParts = 0, overlapRow = 0, nan = 0;
    for (u8 i = 0; i < n; ++i) {
        const entity::Rig& rig = *slots[i].rig;
        entity::Pose pose;
        anim::poseFor(rig, pose, slots[i].state);

        entity::ResolvedPart parts[entity::MAX_PARTS];
        const u8 cnt = entity::resolve(rig, pose, slots[i].pos, slots[i].yaw,
                                       parts, entity::MAX_PARTS);
        if (cnt == 0) { ++noParts; continue; }

        f32 lo = parts[0].center.y, hi = lo, wide = 0.f;
        for (u8 k = 0; k < cnt; ++k) {
            const auto& p = parts[k];
            if (!std::isfinite(p.center.x) || !std::isfinite(p.center.y) ||
                !std::isfinite(p.center.z) || !std::isfinite(p.size.y)) ++nan;
            lo = std::min(lo, p.center.y - p.size.y * 0.5f);
            hi = std::max(hi, p.center.y + p.size.y * 0.5f);
            wide = std::max(wide,
                std::fabs(p.center.x - slots[i].pos.x) + p.size.x * 0.5f);
        }

        // В движении подошва отрывается от земли — это шаг, а не
        // парение. Но полметра под землёй или над ней — уже беда.
        if (lo < -0.35f || lo > 0.35f) {
            ++notGrounded;
            std::snprintf(m, sizeof(m), "%s: подошва на %.2f", slots[i].name, lo);
            check(false, m);
        }
        // Витрина не должна превращаться в кучу: соседи стоят через
        // четыре метра.
        if (wide > 2.f) {
            ++overlapRow;
            std::snprintf(m, sizeof(m), "%s: шире соседского места (%.2f)",
                          slots[i].name, wide);
            check(false, m);
        }
        if (hi - lo > 6.f) ++tooTall;
    }
    check(noParts == 0, "у каждой модели есть хоть одна коробка");
    check(nan == 0, "в позах нет не-чисел");
    check(notGrounded == 0, "все модели стоят на земле");
    check(overlapRow == 0, "и не налезают на соседей");
    check(tooTall == 0, "и ни одна не выше шести метров");

    // ---- Походка ложится на все скелеты ----
    //
    // Одна и та же локомоция обслуживает двуногих и четвероногих. Если
    // на каком-то скелете она не даёт движения — значит роли частей
    // этого скелета она не знает, и существо идёт, не шевелясь.
    {
        int frozen = 0;
        for (u8 i = 0; i < n; ++i) {
            const entity::Rig& rig = *slots[i].rig;
            anim::AnimState still; still.phase = 1.2f; still.speedNorm = 0.f;
            anim::AnimState moving; moving.phase = 1.2f; moving.speedNorm = 1.f;

            entity::Pose a, b;
            anim::poseFor(rig, a, still);
            anim::poseFor(rig, b, moving);

            // Смотрим на БЁДРА, а не на что попало. Корпус
            // покачивается на ходу и сам по себе, и первая версия
            // этой проверки принимала его качание за походку: мутация
            // «бёдра не качаются» её пережила.
            f32 worst = 0.f;
            bool hasLegs = false;
            for (u8 k = 0; k < rig.count; ++k) {
                if (!anim::isUpperLimb(rig.parts[k].role)) continue;
                hasLegs = true;
                for (int c = 0; c < 3; ++c)
                    worst = std::max(worst, std::fabs(a.euler[k][c] - b.euler[k][c]));
            }
            if (hasLegs && worst < 0.05f) {
                ++frozen;
                std::snprintf(m, sizeof(m), "%s: на ходу не шевелится", slots[i].name);
                check(false, m);
            }
        }
        check(frozen == 0, "походка оживляет каждый скелет с ногами");
    }
}

// ------------------------------------------------------------
// Цена моделей в коробках.
//
// Оснастка сделала существо дороже: вместо плоского списка из шести
// коробок у него теперь иерархия из полутора десятков, и каждая
// коробка — инстанс. Это прямая цена кадра, и она обязана быть
// НАЗВАНА, а не обнаружена на устройстве.
// ------------------------------------------------------------
void testEntityInstanceBudget() {
    group("цена: сколько коробок стоит сущность");

    char m[220];

    // ---- Ни одна модель не переполняет оснастку ----
    {
        int over = 0;
        u8 worst = 0;
        const char* worstName = "?";
        for (u16 id = 1; id < mobs::MOB_COUNT; ++id) {
            const entity::Rig& r = mobs::rigFor(id);
            if (r.count > entity::MAX_PARTS) ++over;
            if (r.count > worst) { worst = r.count; worstName = mobs::mobRegistry().get(id).name; }
        }
        for (u16 id = 1; id < npc::NPC_COUNT; ++id) {
            const entity::Rig& r = npc::rigFor(id, 0u);
            if (r.count > entity::MAX_PARTS) ++over;
            if (r.count > worst) { worst = r.count; worstName = npc::npcRegistry().get(id).name; }
        }
        std::snprintf(m, sizeof(m), "самая сложная модель — %s, частей %u из %u",
                      worstName, (unsigned)worst, (unsigned)entity::MAX_PARTS);
        check(over == 0, m);
        // Запас нужен: без него следующая примета упрётся в предел и
        // будет молча отброшена rig.add().
        check(worst <= entity::MAX_PARTS - 2, "и до предела остаётся запас");
    }

    // ---- Цена сцены ----
    //
    // Полсотни существ в поле зрения — обычная нагрузка боя у деревни.
    {
        const u32 showcase = entity::showcaseBoxCount(1.2f, 1.f);
        entity::ShowcaseSlot slots[entity::SHOWCASE_MAX];
        const u8 n = entity::buildShowcase(slots, entity::SHOWCASE_MAX, 1.2f, 1.f);
        const f32 perEntity = n ? (f32)showcase / (f32)n : 0.f;

        const u32 fifty = (u32)(perEntity * 50.f);
        std::snprintf(m, sizeof(m),
                      "витрина: %u коробок на %u моделей — %.1f на сущность, "
                      "%u на полсотни",
                      showcase, (unsigned)n, (double)perEntity, fifty);
        check(true, m);

        // Один инстансный вызов рисует их все, и коробка стоит 48
        // байт. Полсотни существ — это единицы килобайт на кадр;
        // бюджет назван, чтобы следующее усложнение моделей упёрлось
        // в проверку, а не в кадр на устройстве.
        check(perEntity <= 20.f, "на сущность уходит не больше двадцати коробок");
        check(fifty * sizeof(render::BoxInstance) <= 64u * 1024u,
              "полсотни существ укладываются в 64 КБ инстанс-буфера");
    }

    // ---- Опора выводится, а не задаётся руками ----
    //
    // Сейчас все сборщики кладут ступни ровно в ноль, и groundOffset у
    // всех видов нулевой. Это не повод считать его украшением: он и
    // есть то, что делает «подошва на опоре» верным ПО ПОСТРОЕНИЮ, а
    // не по внимательности автора очередной модели. Проверяем на
    // оснастке, собранной нарочно неправильно — с коробкой ниже нуля.
    {
        entity::Rig sunk;
        entity::Part root;
        root.parent = -1; root.role = entity::PartRole::Root; root.visible = false;
        const u8 iRoot = sunk.add(root);

        entity::Part body;
        body.parent    = (i8)iRoot;
        body.role      = entity::PartRole::Torso;
        body.pivot     = glm::vec3(0.f, -0.6f, 0.f);   // закопан
        body.boxOffset = glm::vec3(0.f);
        body.size      = glm::vec3(1.f);
        sunk.add(body);

        check(entity::lowestPoint(sunk, sunk.rest, 0.f) < -1.f,
              "нарочно закопанная оснастка и правда под землёй");

        sunk.groundOffset = -entity::lowestPoint(sunk, sunk.rest, 0.f);
        check(std::fabs(entity::lowestPoint(sunk, sunk.rest, 0.f)) < 1e-4f,
              "а после вывода groundOffset садится на опору");
    }

    // ---- Поза не аллоцирует ----
    //
    // Сборка позы идёт каждый кадр на каждое существо. Куча здесь —
    // это кадровые заикания, которые на устройстве ищут неделями.
    {
        const entity::Rig& rig = mobs::rigFor(mobs::MOB_WOLF);
        check(sizeof(entity::Pose) <= 16u * entity::MAX_PARTS,
              "поза — простой массив углов, без косвенности");
        check(sizeof(entity::ResolvedPart) <= 64u,
              "разрешённая часть влезает в кэш-линию");
        check(rig.count > 0, "оснастка волка построена");
    }
}

// ------------------------------------------------------------
// Деревня: дом — это дом, а не коробка с кустом на крыше.
//
// Прежний дом был коробкой из WOOD с плоской нашлёпкой из LEAVES
// сверху и лужей ЛАВЫ посередине вместо очага. Дверь всегда стояла в
// стене -Z независимо от того, где центр деревни, поэтому у половины
// домов вход смотрел в поле. Окон не было вовсе.
// ------------------------------------------------------------
// Порядок каналов цвета у инстансных коробок
// ------------------------------------------------------------
void testInstanceColorByteOrder() {
    group("инстансы: цвет доходит до видеокарты в своём порядке");

    // Атрибут объявлен VK_FORMAT_R8G8B8A8_UNORM. Такой формат берёт
    // четыре байта В ПОРЯДКЕ ПАМЯТИ, а не разряды слова. Значит
    // проверять надо именно память, а не число.
    render::BoxInstance inst{};
    inst.colorGpu = render::packInstanceColor(0xF2D3B0FFu);   // тон кожи

    u8 bytes[4];
    std::memcpy(bytes, &inst.colorGpu, 4);
    check(bytes[0] == 0xF2, "первый байт — красный");
    check(bytes[1] == 0xD3, "второй — зелёный");
    check(bytes[2] == 0xB0, "третий — синий");
    check(bytes[3] == 0xFF, "четвёртый — альфа");

    // Тот же тон без упаковки лёг бы в память задом наперёд, и
    // шейдер прочёл бы ярко-розовое вместо кожи. Проверка не на
    // реализацию, а на то, что упаковка вообще что-то меняет.
    u32 raw = 0xF2D3B0FFu;
    u8 rawBytes[4];
    std::memcpy(rawBytes, &raw, 4);
    check(rawBytes[0] != 0xF2 || rawBytes[3] != 0xFF,
          "без упаковки порядок байтов был бы другим");

    // Непрозрачное остаётся непрозрачным: раньше альфа приходила из
    // байта R, и у снарядов со смешиванием она выходила произвольной.
    for (u32 c : { 0x000000FFu, 0xFFFFFFFFu, 0x60D060FFu, 0x4090FFFFu }) {
        u8 b4[4];
        const u32 packed = render::packInstanceColor(c);
        std::memcpy(b4, &packed, 4);
        if (b4[3] != 0xFF) { check(false, "альфа непрозрачного цвета уцелела"); break; }
        if (c == 0x4090FFFFu) check(true, "альфа непрозрачного цвета уцелела");
    }

    // Полупрозрачность снаряда доходит как задумана.
    const u32 fade = render::packInstanceColor(0x80C0FF40u);
    u8 fb[4];
    std::memcpy(fb, &fade, 4);
    check(fb[3] == 0x40, "полупрозрачность снаряда доходит как задумана");

    // Обратное преобразование ничего не теряет.
    const u32 back = render::packInstanceColor(render::packInstanceColor(0x123456A5u));
    check(back == 0x123456A5u, "упаковка обратима сама себе");

    // ---- Исходники ----
    //
    // Поле называется colorGpu нарочно: забытое место присваивания не
    // соберётся. Проверка стережёт и это имя, и формат атрибута — на
    // нём держится вся раскладка байтов.
    const std::string h = readSource("app/src/main/cpp/src/render/box_instance.h");
    if (!h.empty()) {
        check(h.find("u32       colorGpu;") != std::string::npos,
              "поле инстанса называется colorGpu");
        check(h.find("VK_FORMAT_R8G8B8A8_UNORM") != std::string::npos,
              "атрибут цвета читает байты в порядке памяти");
        check(h.find("static_assert(offsetof(BoxInstance, colorGpu) == 24);")
              != std::string::npos, "смещение цвета сверяется компилятором");
    }
    usize raws = 0;
    for (const char* f : { "app/src/main/cpp/src/render/mob_renderer.cpp",
                           "app/src/main/cpp/src/render/npc_renderer.cpp",
                           "app/src/main/cpp/src/render/item_renderer.cpp",
                           "app/src/main/cpp/src/render/projectile_renderer.cpp" }) {
        const std::string s = readSource(f);
        for (usize i = s.find("inst.color"); i != std::string::npos;
             i = s.find("inst.color", i + 1))
            if (s.compare(i, 14, "inst.colorGpu ") != 0 &&
                s.compare(i, 13, "inst.colorGpu") != 0) ++raws;
    }
    check(raws == 0, "цвет инстанса нигде не присваивается в обход упаковки");
}

// ------------------------------------------------------------
// Динамическое состояние задают все проходы
// ------------------------------------------------------------
void testEveryPassSetsViewport() {
    group("проходы: вьюпорт и ножницы задаёт каждый, кто рисует");

    // Вьюпорт и ножницы объявлены динамическим состоянием у каждого
    // конвейера. Динамическое состояние НЕ наследуется между
    // командными буферами и не имеет значения по умолчанию: рисовать,
    // не задав его в этом буфере, — неопределённое поведение.
    //
    // Задавали его не все: трава, вода и контур блока пользовались
    // тем, что оставил предыдущий проход. Держалось это на их
    // порядке, а выключатель проходов (render_passes) сделал порядок
    // непостоянным — сняв ландшафт, сущности и небо, оставшиеся
    // рисовали вовсе без вьюпорта. Слоя проверки на устройстве нет,
    // сказать об этом было некому.
    static const char* files[] = {
        "app/src/main/cpp/src/render/chunk_renderer.cpp",
        "app/src/main/cpp/src/render/voxel_model_renderer.cpp",
        "app/src/main/cpp/src/render/mob_renderer.cpp",
        "app/src/main/cpp/src/render/npc_renderer.cpp",
        "app/src/main/cpp/src/render/item_renderer.cpp",
        "app/src/main/cpp/src/render/projectile_renderer.cpp",
        "app/src/main/cpp/src/render/block_outline.cpp",
        "app/src/main/cpp/src/render/skybox.cpp",
        "app/src/main/cpp/src/ui/ui_renderer.cpp",
    };

    usize draws = 0, missing = 0;
    std::string firstBad;
    for (const char* f : files) {
        const std::string src = readSource(f);
        if (src.empty()) continue;
        // Тела функций верхнего уровня: между закрывающими скобками в
        // первой колонке. Грубо, но для этих файлов ровно так и есть.
        usize from = 0;
        while (from < src.size()) {
            usize end = src.find("\n}\n", from);
            const std::string body =
                src.substr(from, (end == std::string::npos ? src.size() : end) - from);
            from = (end == std::string::npos) ? src.size() : end + 3;

            // Точка входа прохода — та, которой передали контекст и
            // которая привязывает свой конвейер. Внутренние помощники
            // вроде ChunkRenderer::drawMesh рисуют по чужому
            // командному буферу и уже привязанным конвейером: вьюпорт
            // за них задал позвавший.
            if (body.find("vkCmdBindPipeline") == std::string::npos) continue;
            if (body.find("vk::Context& ctx") == std::string::npos) continue;
            ++draws;
            if (body.find("setFullViewport") != std::string::npos) continue;
            ++missing;
            if (firstBad.empty()) {
                const usize s = body.rfind("\nvoid ");
                firstBad = std::string(f) + ": " +
                           (s == std::string::npos ? std::string("?")
                                                   : body.substr(s + 1, 60));
            }
        }
    }

    // Существа, жители и предметы своих конвейеров больше не держат —
    // их рисует VoxelModelRenderer, он в списке и считается один раз.
    check(draws >= 7, "проходы, которые рисуют, найдены");
    if (draws < 7) std::printf("       найдено только %zu\n", draws);
    check(missing == 0, "каждый из них задаёт вьюпорт и ножницы сам");
    if (missing) std::printf("       первый без вьюпорта: %s\n", firstBad.c_str());

    // Определение одно на всех: семь дословных копий этого блока и
    // были тем, из-за чего три прохода про него забыли.
    const std::string h = readSource("app/src/main/cpp/src/vk/vk_context.h");
    if (!h.empty())
        check(h.find("void setFullViewport(VkCommandBuffer cmd) const")
              != std::string::npos, "и берёт его из одного определения");
    usize copies = 0;
    for (const char* f : files) {
        const std::string src = readSource(f);
        if (src.find("vkCmdSetViewport") != std::string::npos) ++copies;
    }
    check(copies == 0, "своих копий vkCmdSetViewport у проходов не осталось");
}

// ------------------------------------------------------------
// Предмет прозрачного блока просвечивает (ROADMAP 3.5.9).
//
// Лёд в сумке и на земле был непрозрачным кубом: модель строилась без
// альфы, значок рисовался без неё, конвейер моделей — без смешивания.
// Ответ автора 17 октября 2026: «Просвечивают, как в мире». Прозрачный
// блок в мире рисуется без отбрасывания тыльных граней — сквозь ближние
// видны дальние; так же теперь и предмет.
// ------------------------------------------------------------
void testSeeThroughBlockItems() {
    group("предметы: прозрачный блок просвечивает и предметом");
    const usize NONE = std::string::npos;

    // ---- 1. Меш знает, что он прозрачный ----
    auto cube = [](u32 rgba) {
        render::VoxelModel m;
        m.resize(10, 10, 10);
        for (u32& c : m.cells) c = rgba;
        return m;
    };
    const render::VoxelModel glassy = cube(0x80C0E06Eu), solid = cube(0x80C0E0FFu);
    check(render::meshVoxelModel(glassy).translucent && !render::meshVoxelModel(solid).translucent,
          "меш с альфой вокселей меньше единицы — прозрачный, без неё — нет");

    // ---- 2. Значок просвечивает двумя слоями, контур — только по краю ----
    constexpr u32 S = 32;
    std::vector<u8> a(S * S * 4), b(S * S * 4);
    render::renderVoxelIcon(glassy, S, a.data(), S * 4);
    render::renderVoxelIcon(solid, S, b.data(), S * 4);
    const usize mid = ((usize)(S / 2) * S + S / 2) * 4;
    const f32 one = 110.f / 255.f;
    const f32 two = 255.f * (1.f - (1.f - one) * (1.f - one));   // ближний слой над дальним
    char m[200];
    std::snprintf(m, sizeof(m), "значок прозрачного куба просвечивает двумя слоями: альфа %u при %.0f, "
                  "у непрозрачного — %u", (unsigned)a[mid + 3], two, (unsigned)b[mid + 3]);
    check(std::fabs((f32)a[mid + 3] - two) <= 3.f && b[mid + 3] == 255, m);
    // Тёмная кайма — по силуэту: внутри прозрачного куба её нет. Иначе
    // каждая его точка (альфа меньше единицы) считалась бы краем.
    bool inner = true;
    for (u32 y = S / 2 - 4; y <= S / 2 + 4; ++y)
        for (u32 x = S / 2 - 4; x <= S / 2 + 4; ++x) {
            const usize k = ((usize)y * S + x) * 4;
            if (a[k + 3] == 0 || a[k] + a[k + 1] + a[k + 2] < 200) inner = false;
        }
    check(inner, "кайма значка — по силуэту, а не по прозрачности: внутри куба её нет");

    // Лёд — так же: значок его предмета просвечивает.
    {
        const world::BlockDef& ice = world::blocks().get(world::ICE);
        const render::VoxelModel& md = items::itemModel(items::ITEM_ICE);
        std::vector<u8> px(S * S * 4);
        render::renderVoxelIcon(md, S, px.data(), S * 4);
        check(world::isSeeThrough(ice) && px[mid + 3] > 0 && px[mid + 3] < 255,
              "значок льда просвечивает, как лёд в мире");
    }

    // ---- 3. На земле — свои конвейеры: тыльные грани, затем ближние ----
    const vk::PipelineDesc base = render::voxModelPipelineDesc(VK_NULL_HANDLE, VK_NULL_HANDLE,
                                                               VK_FORMAT_D32_SFLOAT);
    const vk::PipelineDesc back = render::voxModelBlendPipelineDesc(VK_NULL_HANDLE, VK_NULL_HANDLE,
                                                                    VK_FORMAT_D32_SFLOAT, true);
    const vk::PipelineDesc front = render::voxModelBlendPipelineDesc(VK_NULL_HANDLE, VK_NULL_HANDLE,
                                                                     VK_FORMAT_D32_SFLOAT, false);
    check(back.blend && front.blend && back.depthWrite && front.depthWrite &&
          back.cullMode == VK_CULL_MODE_FRONT_BIT && front.cullMode == VK_CULL_MODE_BACK_BIT &&
          !std::strcmp(back.vertName, base.vertName) && !std::strcmp(back.fragName, base.fragName) &&
          back.attrCount == base.attrCount && back.bindingCount == base.bindingCount,
          "прозрачная модель — те же шейдеры и вершины, со смешиванием: тыльные грани, затем ближние");

    // ---- 4. Порядок и разбор вызовов ----
    const std::string rs = readSource("app/src/main/cpp/src/render/render_system.cpp");
    const usize sky = rs.find("skybox_.render(ctx, ds)"), mdl = rs.find("layer_->renderBlended(ctx, ds)"),
                water = rs.find("chunkRenderer_.renderBlended(");
    check(sky != NONE && mdl != NONE && water != NONE && sky < mdl && mdl < water,
          "прозрачные модели — после неба и до воды");
    const std::string vr = readSource("app/src/main/cpp/src/render/voxel_model_renderer.cpp");
    const usize up = vr.find("void VoxelModelRenderer::upload(");
    const usize sh = vr.find("void VoxelModelRenderer::renderShadow(");
    const std::string shadow = sh == NONE ? std::string() : vr.substr(sh, vr.find("\n}\n", sh) - sh);
    check(up != NONE && vr.find("meshes_.translucent(d.model)", up) != NONE &&
          shadow.find("draws_") != NONE && shadow.find("blendDraws_") == NONE,
          "прозрачные меши — в свои вызовы; тени не бросают, как прозрачный блок");
    const std::string el = readSource("app/src/main/cpp/src/render/entity_layer.cpp");
    const std::string ir = readSource("app/src/main/cpp/src/render/item_renderer.cpp");
    check(el.find("item_.modelRenderer().blendBackPipeline()") != NONE &&
          el.find("item_.modelRenderer().blendFrontPipeline()") != NONE &&
          ir.find("models_.init(ctx, mgr, descLayout, false, true)") != NONE,
          "предметы на земле собирают конвейеры прозрачных и пересобирают их под MSAA");
    const std::string vk = readSource("tools/vkcheck/vkcheck.cpp");
    check(vk.find("render::voxModelBlendPipelineDesc(") != NONE,
          "vkcheck собирает и рисует прозрачные модели теми же конвейерами, со слоем проверки");
}

// ------------------------------------------------------------
// Предметы — воксельные модели: на земле и на значке.
//
// Выпавший меч рисовался цветным кубиком, а значок в сумке был
// квадратом цвета редкости: по нему нельзя было отличить меч от
// топора и зелье здоровья от зелья маны. Теперь у каждого предмета
// модель из мелких вокселей: на земле она рисуется своим мешем, а
// значок — это та же модель, отрисованная на прозрачном фоне.
// ------------------------------------------------------------
void testItemVoxelModels() {
    group("предметы: воксельные модели и значки");

    world::blocks();
    items::items();
    char m[220];

    std::vector<u16> ids;
    for (u16 id = 1; id < items::ITEM_COUNT; ++id)
        if (items::items().get(id).name) ids.push_back(id);

    // ---- 1. У каждого предмета своя модель ----
    {
        u32 missing = 0, tooBig = 0, empty = 0;
        const char* firstBad = nullptr;
        for (u16 id : ids) {
            const render::VoxelModel& md = items::itemModel(id);
            if (!items::hasOwnModel(id)) { ++missing; if (!firstBad) firstBad = items::items().get(id).name; }
            if (md.solidCount() == 0) ++empty;
            const i32 longest = std::max({ md.sx, md.sy, md.sz });
            const f32 world = (f32)longest * md.voxelSize;
            // Станок ставится блоком и стоит в мире этой же моделью —
            // он размером с блок, а не с ладонь.
            const items::ItemDef& d = items::items().get(id);
            const bool station = d.category == items::ItemCategory::Block &&
                                 world::isModelBlock(d.payload.blockId);
            // Вещь интерьера — предмет той модели и того размера, каким
            // стоит в мире (свой предмет, решение автора 22 октября 2026):
            // свеча мала, мешок — с полблока.
            const bool prop = station && world::isPropBlock(d.payload.blockId);
            if (prop) {
                if (longest > 32 || world > 1.f || world < 0.1f) ++tooBig;
            } else if (station) {
                if (longest > 32 || world > 1.f || world < 0.7f) ++tooBig;
            } else if (longest > 16 || world > 0.6f || world < 0.1f) ++tooBig;
        }
        std::snprintf(m, sizeof(m), "своя модель у всех %zu предметов%s%s", ids.size(),
                      firstBad ? ", а нет у: " : "", firstBad ? firstBad : "");
        check(missing == 0, m);
        check(empty == 0, "и ни одна не пуста");
        check(tooBig == 0, "размером с ладонь: до шестнадцати вокселей, 0.1..0.6 блока; "
                           "станок и алтарь — с блок, вещь интерьера — как стоит в мире");
    }

    // ---- 2. Меш: только видимые грани, слитые, наружу ----
    {
        render::VoxelModel cube;
        cube.resize(2, 2, 2);
        for (u32& c : cube.cells) c = 0x808080FFu;
        const render::VoxelMesh mc = render::meshVoxelModel(cube);
        check(mc.quadCount() == 6, "кубик 2×2×2 одного цвета — шесть граней, по одной на сторону");

        render::VoxelModel two;
        two.resize(2, 1, 1);
        two.set(0, 0, 0, 0xFF0000FFu);
        two.set(1, 0, 0, 0x00FF00FFu);
        const render::VoxelMesh mt = render::meshVoxelModel(two);
        check(mt.quadCount() == 10, "разные цвета не сливаются, а грань между ними не строится");
        check(std::fabs(mc.boundsMin.y) < 1e-6f &&
              std::fabs(mc.boundsMin.x + mc.boundsMax.x) < 1e-6f,
              "модель стоит на нуле и отцентрована");

        u32 inward = 0, open = 0, tris = 0;
        for (u16 id : ids) {
            const render::VoxelMesh mesh = render::meshVoxelModel(items::itemModel(id));
            glm::vec3 signedArea{ 0.f };
            for (usize t = 0; t + 2 < mesh.indices.size(); t += 3) {
                const auto& a = mesh.vertices[mesh.indices[t]];
                const auto& b = mesh.vertices[mesh.indices[t + 1]];
                const auto& c = mesh.vertices[mesh.indices[t + 2]];
                const glm::vec3 n = glm::cross(b.pos - a.pos, c.pos - a.pos);
                if (glm::dot(n, a.normal) <= 0.f) ++inward;
                signedArea += n;
                ++tris;
            }
            // Замкнутая поверхность: площади граней по каждой оси в
            // сумме со знаком дают ноль — дыр нет.
            if (glm::length(signedArea) > 1e-4f) ++open;
        }
        std::snprintf(m, sizeof(m), "треугольников во всех моделях %u, вывернутых %u", tris, inward);
        check(inward == 0, m);
        check(open == 0, "поверхность каждой модели замкнута");
    }

    // ---- 3. Значок: модель на прозрачном фоне ----
    {
        constexpr u32 S = ui::ICON_SIZE;
        std::vector<u8> px(S * S * 4);
        std::vector<u64> hashes;
        u32 dirtyCorners = 0, thin = 0, small = 0, noOutline = 0;
        for (u16 id : ids) {
            render::renderVoxelIcon(items::itemModel(id), S, px.data(), S * 4);
            auto alpha = [&](u32 x, u32 y) { return px[(y * S + x) * 4 + 3]; };
            if (alpha(0, 0) || alpha(S - 1, 0) || alpha(0, S - 1) || alpha(S - 1, S - 1))
                ++dirtyCorners;
            u32 opaque = 0, dark = 0;
            u32 x0 = S, x1 = 0, y0 = S, y1 = 0;
            u64 h = 1469598103934665603ull;
            for (u32 y = 0; y < S; ++y)
                for (u32 x = 0; x < S; ++x) {
                    const u8* p = &px[(y * S + x) * 4];
                    for (int k = 0; k < 4; ++k) h = (h ^ p[k]) * 1099511628211ull;
                    if (p[3] < 128) continue;
                    ++opaque;
                    if (p[0] < 40 && p[1] < 40 && p[2] < 40) ++dark;
                    x0 = std::min(x0, x); x1 = std::max(x1, x);
                    y0 = std::min(y0, y); y1 = std::max(y1, y);
                }
            hashes.push_back(h);
            if (opaque < S * S / 12) ++thin;
            if (opaque == 0 || std::max(x1 - x0, y1 - y0) < S * 7 / 10) ++small;
            if (dark == 0) ++noOutline;
        }
        check(dirtyCorners == 0, "фон значка прозрачный");
        check(thin == 0, "модель занимает значок, а не теряется в нём");
        check(small == 0, "и растянута почти во всю клетку");
        check(noOutline == 0, "у каждого значка тёмный контур по силуэту");
        std::sort(hashes.begin(), hashes.end());
        check(std::adjacent_find(hashes.begin(), hashes.end()) == hashes.end(),
              "двух одинаковых значков нет: зелье здоровья не спутать с зельем маны");
    }

    // ---- 4. Атлас интерфейса: шрифт на месте, значки в своих клетках ----
    {
        const ui::UiAtlasData a = ui::buildUiAtlas();
        check(a.width == ui::UI_ATLAS_W && a.height == ui::UI_ATLAS_H,
              "атлас объявленного размера");
        check(ids.size() <= ui::ICON_CAPACITY, "значкам хватает места в атласе");

        std::vector<i32> slots;
        u32 empty = 0, outOfRegion = 0;
        for (u16 id : ids) {
            const i32 slot = ui::itemIconSlot(id);
            slots.push_back(slot);
            float uv[4];
            if (!ui::itemIconUv(id, uv)) { ++empty; continue; }
            if (uv[1] * (f32)a.height < (f32)ui::FONT_REGION_H - 0.01f || uv[3] > 1.f) ++outOfRegion;
            // В клетке значка есть непрозрачное.
            const u32 cx = (u32)(((uv[0] + uv[2]) * 0.5f) * (f32)a.width);
            u32 opaque = 0;
            const u32 top = (u32)(uv[1] * (f32)a.height);
            for (u32 y = top; y < top + ui::ICON_SIZE; ++y)
                opaque += a.pixels[((usize)y * a.width + cx) * 4 + 3] > 0 ? 1u : 0u;
            if (opaque == 0) ++empty;
        }
        std::sort(slots.begin(), slots.end());
        check(slots.front() >= 0 && std::adjacent_find(slots.begin(), slots.end()) == slots.end(),
              "у каждого предмета своя клетка");
        check(empty == 0, "и в ней нарисован значок");
        check(outOfRegion == 0, "значки не залезают на шрифт");
        check(ui::itemIconSlot(0) < 0, "у пустого номера значка нет");

        // Шрифт не тронут: белый пиксель заливки и буква «A» на месте.
        const u32 wx = (u32)(a.whiteU * (f32)a.width), wy = (u32)(a.whiteV * (f32)a.height);
        check(a.pixels[((usize)wy * a.width + wx) * 4 + 3] == 255, "белый пиксель заливки цел");
        float g[4];
        a.glyphUv('A', g);
        u32 lit = 0;
        for (u32 y = (u32)(g[1] * (f32)a.height); y < (u32)(g[3] * (f32)a.height); ++y)
            for (u32 x = (u32)(g[0] * (f32)a.width); x < (u32)(g[2] * (f32)a.width); ++x)
                lit += a.pixels[((usize)y * a.width + x) * 4 + 3] ? 1u : 0u;
        check(lit > 5, "и буквы читаются из того же атласа");
    }

    // ---- 5. Значок доходит до кадра ----
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0x5150Bull, 1);
        const config::Settings saved = config::settingsConst();
        config::settings() = config::Settings{};
        if (auto* inv = pl.inventory()) {
            inv->clearAll();
            inv->hotbarSlot(0) = items::ItemStack{ items::ITEM_POTION_MANA_SMALL, 1, {} };
        }
        ui::UiSystem sys;
        sys.setDensityDpi(320);
        sys.setScreenSize(1280, 720);
        sys.screen = ui::Screen::Hud;
        sys.tickUi(1.f / 60.f);
        sys.buildFrame(pl, wd, 60.f);
        float uv[4];
        ui::itemIconUv(items::ITEM_POTION_MANA_SMALL, uv);
        u32 hits = 0;
        for (const ui::UiVertex& v : sys.frameVertices())
            if (std::fabs(v.uv.x - uv[0]) < 1e-6f || std::fabs(v.uv.x - uv[2]) < 1e-6f)
                if (v.uv.y >= uv[1] - 1e-6f && v.uv.y <= uv[3] + 1e-6f) ++hits;
        check(hits >= 6, "значок зелья в поясе рисуется из атласа");
        config::settings() = saved;
    }

    // ---- 6. Рендер моделей: по вызову на модель ----
    {
        std::vector<std::pair<u32, render::VoxelModelInstance>> pend;
        const u32 order[] = { 3, 1, 3, 2, 1 };
        for (u32 k = 0; k < 5; ++k) {
            render::VoxelModelInstance inst{};
            inst.pos = glm::vec3((f32)k, 0.f, 0.f);
            pend.push_back({ order[k], inst });
        }
        std::vector<render::VoxelModelInstance> sorted;
        std::vector<render::VoxelModelRenderer::Draw> draws;
        render::VoxelModelRenderer::batch(pend, sorted, draws);
        check(draws.size() == 3, "пять экземпляров трёх моделей — три вызова");
        bool ok = sorted.size() == 5;
        u32 next = 0;
        for (const auto& d : draws) {
            ok &= d.firstInstance == next;
            for (u32 i = 0; i < d.count; ++i)
                ok &= order[(u32)sorted[d.firstInstance + i].pos.x] == d.model;
            next += d.count;
        }
        check(ok, "экземпляры каждого вызова — его модели, подряд");
    }

    // ---- 7. Как лежит выпавшее ----
    //
    // Плашмя, но не на земле: парит на ладонь над ней и медленно
    // поворачивается — иначе предмет не отличить от мелочи мира.
    {
        items::ItemPickup p{};
        p.onGround = true;
        const glm::vec3 at{ 10.3f, 40.f, -7.6f };
        const render::ModelPose g = render::pickupPose(p, at, 0.1f, 1.0f);
        check(std::fabs(g.rot.x) < 1e-6f && std::fabs(g.rot.z) < 1e-6f,
              "на земле лежит плашмя: поворот только вокруг вертикали");
        check(g.pos.y >= at.y + render::PICKUP_HOVER - render::PICKUP_BOB - 1e-4f &&
              g.pos.y <= at.y + render::PICKUP_HOVER + render::PICKUP_BOB + 1e-4f,
              "и парит над землёй на ладонь, покачиваясь");
        const render::ModelPose g2 = render::pickupPose(p, at, 0.1f, 1.0f);
        check(g2.rot == g.rot && g2.pos == g.pos, "в один и тот же миг — одна и та же поза");
        const render::ModelPose g3 = render::pickupPose(p, at, 0.1f, 1.5f);
        check(g3.rot != g.rot, "а со временем медленно поворачивается");

        p.onGround = false;
        p.lifeRemaining = 123.4f;
        const render::ModelPose f = render::pickupPose(p, at, 0.2f);
        const glm::vec3 mid{ 0.f, 0.1f, 0.f };
        check(glm::length(f.pos + orient::qrot(f.rot, mid) - (at + mid)) < 1e-4f,
              "в полёте кувыркается вокруг своей середины");
        check(render::pickupCopies(1) == 1 && render::pickupCopies(2) == 2 &&
              render::pickupCopies(40) == 3, "стопка лежит горкой из двух-трёх моделей");
    }
}

// ------------------------------------------------------------
// Все предметы — из мелких вокселей, и в мире они те же.
//
// Значок факела — палка с паклей и пламенем из мелких вокселей, а
// поставленный факел рисовался мешером чанка гранями во весь блок:
// крупный оранжевый куб. Игрок видел в сумке одно, а в мире другое.
// Теперь блок TORCH для мешера невидим, и в мире стоит модель
// предмета — та же, из которой отрисован значок.
// ------------------------------------------------------------
void testModelsAreVoxelsEverywhere() {
    group("модели: из мелких вокселей, в сумке и в мире одни");

    world::blocks();
    items::items();
    char m[240];

    std::vector<u16> ids;
    for (u16 id = 1; id < items::ITEM_COUNT; ++id)
        if (items::items().get(id).name) ids.push_back(id);

    // ---- 1. Ни одного предмета-кубика, кроме самих блоков ----
    //
    // Блок, что в мире рисуется гранями, в сумке — тот же блок: куб
    // одного цвета (ROADMAP 3.5.8; что цвет — ровно цвет блока, сверяет
    // проверка миниатюр). Всё остальное — и блоки, что стоят в мире
    // моделью (факел, станки, мелкие вещи убранства — у них свой
    // предмет с моделью самой вещи, DECISIONS.md, 22 октября 2026), — из
    // мелких вокселей с оттенками и не коробка вовсе.
    {
        std::string boxes, plain;
        for (u16 id : ids) {
            const render::VoxelModel& md = items::itemModel(id);
            usize n = 0;
            std::vector<u32> colors;
            glm::ivec3 lo(1 << 20), hi(-1);
            for (i32 y = 0; y < md.sy; ++y)
                for (i32 z = 0; z < md.sz; ++z)
                    for (i32 x = 0; x < md.sx; ++x) {
                        if (!md.solid(x, y, z)) continue;
                        ++n;
                        colors.push_back(md.at(x, y, z));
                        lo = glm::min(lo, glm::ivec3(x, y, z));
                        hi = glm::max(hi, glm::ivec3(x, y, z));
                    }
            std::sort(colors.begin(), colors.end());
            colors.erase(std::unique(colors.begin(), colors.end()), colors.end());
            const glm::ivec3 ext = hi - lo + 1;
            const bool solidBox = n == (usize)ext.x * ext.y * ext.z;
            const items::ItemDef& d = items::items().get(id);
            const bool cube = d.category == items::ItemCategory::Block &&
                              items::placedModelItem(d.payload.blockId) == items::ITEM_NONE &&
                              !world::isPropBlock(d.payload.blockId);
            const char* name = d.name;
            if (solidBox != cube) { boxes += " "; boxes += name; }
            if (cube && (std::min({ ext.x, ext.y, ext.z }) < 8 || colors.size() != 1)) {
                plain += " "; plain += name;
            }
            // У вещи убранства в сумке — модель, что стоит в мире, а там
            // оттенков нарочно мало: ровная ткань и дерево сливают грани.
            const usize shades = d.category == items::ItemCategory::Block &&
                                 world::isPropBlock(d.payload.blockId) ? 2 : 4;
            if (!cube && (n < 12 || colors.size() < shades)) { plain += " "; plain += name; }
        }
        std::snprintf(m, sizeof(m), "коробка — только блок, и блок — коробка; не так у:%s",
                      boxes.empty() ? " никого" : boxes.c_str());
        check(boxes.empty(), m);
        std::snprintf(m, sizeof(m),
                      "блок — куб одного цвета, прочие модели — много вокселей и оттенков%s%s",
                      plain.empty() ? "" : "; не так у:", plain.c_str());
        check(plain.empty(), m);
    }

    // ---- 2. Значок в атласе — отрисованная модель, байт в байт ----
    {
        const ui::UiAtlasData a = ui::buildUiAtlas();
        constexpr u32 S = ui::ICON_SIZE;
        std::vector<u8> px(S * S * 4);
        u32 differ = 0;
        for (u16 id : ids) {
            float uv[4];
            if (!ui::itemIconUv(id, uv)) { ++differ; continue; }
            render::renderVoxelIcon(items::itemModel(id), S, px.data(), S * 4);
            const u32 x0 = (u32)std::lround(uv[0] * (f32)a.width);
            const u32 y0 = (u32)std::lround(uv[1] * (f32)a.height);
            for (u32 y = 0; y < S; ++y)
                if (std::memcmp(&a.pixels[((usize)(y0 + y) * a.width + x0) * 4],
                                &px[(usize)y * S * 4], S * 4) != 0) { ++differ; break; }
        }
        std::snprintf(m, sizeof(m), "значок каждого из %zu предметов — его модель (расхождений %u)",
                      ids.size(), differ);
        check(differ == 0, m);
    }

    // ---- 3. Факел в мире — модель предмета, а не куб ----
    {
        const world::BlockDef& t = world::blocks().get(world::TORCH);
        check(t.isInvisible, "мешер чанка факел не рисует");

        auto chunk = std::make_unique<world::Chunk>();
        world::ChunkNeighbors nb;
        std::vector<world::Quad> quads;
        for (i32 z = 0; z < world::CHUNK_SIZE; ++z)
            for (i32 x = 0; x < world::CHUNK_SIZE; ++x)
                chunk->draft()[world::chunkIndex(x, 10, z)] = world::STONE;
        // Геометрия — без света в сетке: свет факела дробит пол на квады
        // (ROADMAP 3.5.10, testBakedLight), а граней он не добавляет.
        world::setMeshLight(false);
        const u32 bare = world::buildGreedyMesh(*chunk, nb, quads);
        chunk->draft()[world::chunkIndex(7, 11, 9)] = world::TORCH;
        const u32 lit = world::buildGreedyMesh(*chunk, nb, quads);
        world::setMeshLight(true);
        std::snprintf(m, sizeof(m), "квадов без факела %u, с факелом %u", bare, lit);
        check(bare == lit, m);
        world::buildGreedyMesh(*chunk, nb, quads);
        bool torchFace = false;
        for (const auto& q : quads) torchFace |= q.v0.block == world::TORCH;
        check(!torchFace, "и со светом ни одной грани факела в сетке нет");

        std::vector<world::FloraInstance> placed;
        auto voxel = [&](i32 x, i32 y, i32 z) -> u16 {
            return chunk->inBounds(x, y, z) ? chunk->atIndex(world::chunkIndex(x, y, z))
                                            : world::AIR;
        };
        world::collectBlockModels(voxel, placed);
        check(placed.size() == 1 && placed[0].kind == world::FloraKind::Torch &&
              placed[0].lx == 7 && placed[0].y == 11 && placed[0].lz == 9 &&
              placed[0].variant == 0,
              "вместо граней — запись модели на месте факела, на полу");
        check(!placed.empty() && world::floraStillStands(placed[0], voxel),
              "стоит, пока стоит блок");
        chunk->draft()[world::chunkIndex(7, 11, 9)] = world::AIR;
        check(!placed.empty() && !world::floraStillStands(placed[0], voxel),
              "и пропадает вместе с ним");

        // Модель — ровно модель предмета, того же вокселя.
        const render::VoxelModel& item = items::itemModel(items::ITEM_TORCH);
        const render::VoxelModel w = render::buildFloraModel(world::FloraKind::Torch, 0, 0);
        check(w.sx == item.sx && w.sy == item.sy && w.sz == item.sz && w.cells == item.cells &&
              w.voxelSize == render::MODEL_VOXEL,
              "в мире стоит та же модель, что на значке, тем же вокселем");
        const f32 h = (f32)item.sy * item.voxelSize, wd = (f32)item.sx * item.voxelSize;
        std::snprintf(m, sizeof(m), "факел %.2f блока высотой и %.2f шириной — не блок",
                      (double)h, (double)wd);
        check(h >= 0.4f && h <= 0.6f && wd <= 0.25f, m);
        u32 coarse = 0;
        for (u32 lod = 1; lod < render::FLORA_LODS; ++lod)
            coarse += render::buildFloraModel(world::FloraKind::Torch, 0, lod).solidCount() > 0;
        check(coarse == render::FLORA_LODS - 1, "издалека факел не пропадает ни на одной ступени");

        // Поставленное не гаснет с настройкой травы.
        check(world::floraClass(world::FloraKind::Torch) == world::FloraClass::Tree &&
              render::floraSway(world::FloraKind::Torch) == 0.f,
              "факел — классом деревьев и не качается на ветру");
        render::FloraBatch batch;
        batch.begin(glm::vec3(8.f, 12.f, 8.f),
                    render::floraQuality(config::VegetationQuality::Off, config::ObjectDetail::Low));
        world::FloraInstance f = placed.empty() ? world::FloraInstance{} : placed[0];
        batch.addChunk(glm::vec3(0.f), { f });
        batch.finish(nullptr);
        check(batch.instances().size() == 1, "растительность выключена — факел всё равно стоит");
        if (!batch.instances().empty()) {
            const glm::vec3 p = batch.instances()[0].pos;
            check(std::fabs(p.x - 7.5f) < 1e-4f && std::fabs(p.z - 9.5f) < 1e-4f &&
                  std::fabs(p.y - 11.f) < 1e-4f,
                  "серединой на середине блока, низом на полу");
        }
    }

    // ---- 3б. Факел у стены — на стене, в скобе ----
    //
    // Блок TORCH ориентации не хранит, и факел, поставленный на боковую
    // грань стены, стоял посреди пустого блока, в воздухе. Теперь опору дают соседи (world::torchWall): пол — стоит,
    // нет пола, но есть стена — висит на ней в железной скобе; сам
    // факел тот же, воксель в воксель.
    {
        // Опора по соседям: пол первым, стены — по порядку четвертей.
        std::set<std::tuple<i32, i32, i32>> solidAt;
        auto solid = [&](i32 x, i32 y, i32 z) { return solidAt.count({ x, y, z }) > 0; };
        static const i32 SIDE[4][2] = { { 0, -1 }, { -1, 0 }, { 0, 1 }, { 1, 0 } };
        bool sides = true;
        for (i32 q = 0; q < 4; ++q) {
            solidAt = { { SIDE[q][0], 0, SIDE[q][1] } };
            sides &= world::torchWall(solid, 0, 0, 0) == q;
        }
        check(sides, "стена с −Z, −X, +Z, +X — четверти 0, 1, 2, 3");
        solidAt = { { 0, -1, 0 }, { 1, 0, 0 } };
        const bool floor = world::torchWall(solid, 0, 0, 0) == world::TORCH_ON_FLOOR;
        solidAt = { { 1, 0, 0 }, { 0, 0, 1 } };
        const bool corner = world::torchWall(solid, 0, 0, 0) == 2;
        solidAt = { { 0, 1, 0 } };
        const bool air = world::torchWall(solid, 0, 0, 0) == world::TORCH_ON_FLOOR;
        check(floor && corner && air,
              "пол важнее стены, в углу — первая стена по порядку, без опоры — стоит");

        // Стена — в соседнем чанке: запись читает соседа (sampleVoxel),
        // а пока соседа нет, стоит на месте.
        auto here = std::make_unique<world::Chunk>();
        auto east = std::make_unique<world::Chunk>();
        here->draft()[world::chunkIndex(world::CHUNK_SIZE - 1, 40, 5)] = world::TORCH;
        east->draft()[world::chunkIndex(0, 40, 5)] = world::STONE;
        world::ChunkNeighbors nb;
        auto collect = [&](const world::ChunkNeighbors& n) {
            std::vector<world::FloraInstance> out;
            world::collectBlockModels(
                [&](i32 x, i32 y, i32 z) { return world::sampleVoxel(*here, n, x, y, z); }, out);
            return out;
        };
        const auto alone = collect(nb);
        nb.px = east.get();
        const auto hung = collect(nb);
        check(alone.size() == 1 && alone[0].variant == 0,
              "соседа ещё нет — его блок не опора, факел стоит");
        check(hung.size() == 1 && hung[0].variant == world::TORCH_ON_WALL &&
              world::floraQuarter(hung[0]) == 3 && hung[0].offset == 0x88,
              "стена в соседнем чанке — висит на ней, повёрнут к +X");

        // Модель: факел тот же, воксель в воксель, и скоба у стены.
        const render::VoxelModel& torch = items::itemModel(items::ITEM_TORCH);
        const render::VoxelModel& wall = items::wallTorchModel();
        const render::VoxelModel w0 =
            render::buildFloraModel(world::FloraKind::Torch, world::TORCH_ON_WALL, 0);
        check(w0.cells == wall.cells && w0.voxelSize == render::MODEL_VOXEL,
              "в мире на стене — эта модель, тем же вокселем");
        // Где в ней факел: сдвиг, при котором все его воксели на месте.
        i32 lift = -1, off = -1;
        for (i32 dy = 0; dy + torch.sy <= wall.sy && lift < 0; ++dy)
            for (i32 dz = 0; dz + torch.sz <= wall.sz && lift < 0; ++dz) {
                bool same = wall.sx == torch.sx;
                for (i32 y = 0; y < torch.sy && same; ++y)
                    for (i32 z = 0; z < torch.sz && same; ++z)
                        for (i32 x = 0; x < torch.sx && same; ++x)
                            if (torch.solid(x, y, z))
                                same = wall.at(x, y + dy, z + dz) == torch.at(x, y, z);
                if (same) { lift = dy; off = dz; }
            }
        check(lift > 0 && off > 0, "факел на стене — тот же факел, воксель в воксель, поднятый над полом");
        // Скоба: всё, что не факел, — железо, касается стены (z = 0) и
        // связано с древком: ни одного висящего в воздухе вокселя.
        usize bracket = 0, atWall = 0;
        std::set<std::tuple<i32, i32, i32>> vox;
        for (i32 y = 0; y < wall.sy; ++y)
            for (i32 z = 0; z < wall.sz; ++z)
                for (i32 x = 0; x < wall.sx; ++x) {
                    if (!wall.solid(x, y, z)) continue;
                    vox.insert({ x, y, z });
                    const bool ofTorch = lift >= 0 && y >= lift && z >= off && z < off + torch.sz &&
                                         torch.solid(x, y - lift, z - off);
                    if (!ofTorch) ++bracket;
                    if (z == 0) ++atWall;
                }
        std::set<std::tuple<i32, i32, i32>> seen;
        std::vector<std::tuple<i32, i32, i32>> todo;
        for (const auto& v : vox) if (std::get<2>(v) == 0) { todo.push_back(v); seen.insert(v); break; }
        while (!todo.empty()) {
            const auto [x, y, z] = todo.back();
            todo.pop_back();
            for (const auto& d : { std::tuple{ 1, 0, 0 }, std::tuple{ -1, 0, 0 }, std::tuple{ 0, 1, 0 },
                                   std::tuple{ 0, -1, 0 }, std::tuple{ 0, 0, 1 }, std::tuple{ 0, 0, -1 } }) {
                const std::tuple<i32, i32, i32> n{ x + std::get<0>(d), y + std::get<1>(d),
                                                   z + std::get<2>(d) };
                if (vox.count(n) && seen.insert(n).second) todo.push_back(n);
            }
        }
        std::snprintf(m, sizeof(m), "скоба: %zu вокселей, у стены %zu; от стены до пламени связано "
                      "%zu из %zu", bracket, atWall, seen.size(), vox.size());
        check(bracket >= 12 && atWall >= 8 && seen.size() == vox.size(), m);
        // Сетка — во всю глубину блока и чётной ширины: стоит серединой
        // на середине, и стена — ровно грань блока.
        check(wall.sz * wall.voxelSize == 1.f && wall.sx % 2 == 0 &&
              render::floraHalfWidth(world::FloraKind::Torch, world::TORCH_ON_WALL, 0) <= 0.5f,
              "сетка во всю глубину блока: скоба касается стены гранью блока");

        // Поворот как в flora.vert (четверть — байт q·64 из 255): плита
        // скобы — у той стены, что назвал torchWall, на её грани.
        bool turned = true;
        for (i32 q = 0; q < 4; ++q) {
            const f32 yaw = (f32)(q * 64) / 255.f * 6.2831853f;
            const f32 c = std::cos(yaw), sn = std::sin(yaw);
            const glm::vec2 plate{ 0.f, -0.5f + 0.5f * wall.voxelSize };
            const glm::vec2 p{ c * plate.x + sn * plate.y, -sn * plate.x + c * plate.y };
            turned &= std::fabs(p.x - 0.5f * (f32)SIDE[q][0]) < 0.03f &&
                      std::fabs(p.y - 0.5f * (f32)SIDE[q][1]) < 0.03f;
        }
        check(turned, "повёрнутая моделью, скоба приходит к своей стене");

        // Рамка цели — у той же стены.
        bool boxes = true;
        for (i32 q = 0; q < 4; ++q) {
            glm::vec3 lo, hi;
            boxes &= items::placedModelBox(world::TORCH, q, lo, hi) && lo.y > 0.f && hi.y < 1.f &&
                     lo.x >= -1e-4f && lo.z >= -1e-4f && hi.x <= 1.f + 1e-4f && hi.z <= 1.f + 1e-4f;
            const f32 nearWall = SIDE[q][0] < 0 ? lo.x : SIDE[q][0] > 0 ? 1.f - hi.x
                               : SIDE[q][1] < 0 ? lo.z : 1.f - hi.z;
            const f32 far = SIDE[q][0] < 0 ? hi.x : SIDE[q][0] > 0 ? 1.f - lo.x
                          : SIDE[q][1] < 0 ? hi.z : 1.f - lo.z;
            boxes &= std::fabs(nearWall) < 1e-4f && far < 0.5f;
        }
        check(boxes, "рамка цели висящего факела — у его стены и над полом");
        const std::string el = readSource("app/src/main/cpp/src/render/entity_layer.cpp");
        check(el.find("torchWall(") != std::string::npos &&
              el.find("placedModelBox(hit.blockType, wall") != std::string::npos,
              "рамка под прицелом спрашивает стену");

        // Сборка кадра: на середине блока, без сдвига, со своей четвертью.
        render::FloraBatch batch;
        batch.begin(glm::vec3(8.f, 42.f, 8.f),
                    render::floraQuality(config::VegetationQuality::High, config::ObjectDetail::High));
        if (!hung.empty()) batch.addChunk(glm::vec3(0.f), { hung[0] });
        batch.finish(nullptr);
        check(batch.instances().size() == 1 &&
              std::fabs(batch.instances()[0].pos.x - ((f32)world::CHUNK_SIZE - 0.5f)) < 1e-4f &&
              std::fabs(batch.instances()[0].pos.z - 5.5f) < 1e-4f &&
              (batch.instances()[0].params & 0xFFu) == 3u << 6,
              "в кадре — на середине своего блока, четверть поворота — к стене");
    }

    // ---- 4. Рамка цели — по модели, а не вокруг пустого куба ----
    {
        glm::vec3 lo, hi;
        check(items::placedModelBox(world::TORCH, world::TORCH_ON_FLOOR, lo, hi), "у факела своя коробка");
        check(lo.y == 0.f && hi.y < 0.7f && hi.x - lo.x < 0.3f &&
              std::fabs((lo.x + hi.x) * 0.5f - 0.5f) < 1e-4f &&
              std::fabs((lo.z + hi.z) * 0.5f - 0.5f) < 1e-4f,
              "коробка факела на полу — палка посреди блока");
        check(!items::placedModelBox(world::STONE, world::TORCH_ON_FLOOR, lo, hi), "у камня — весь блок");
        const std::string src = readSource("app/src/main/cpp/src/render/entity_layer.cpp");
        check(src.find("placedModelBox(hit.blockType") != std::string::npos,
              "рамка под прицелом берёт коробку модели");
    }

    // ---- 5. В руке — то, что выбрано на поясе ----
    //
    // Факел из ячейки пояса светил из руки, а самого факела в ней не
    // было; кирки, которой бьют камень, — тоже.
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.5f, 64.f, 0.5f));
        auto* inv = pl.inventory();
        check(inv != nullptr, "сумка есть");
        if (!inv) return;
        inv->clearAll();
        inv->activeHotbar = 0;
        inv->hotbarSlot(0) = items::ItemStack{ items::ITEM_TORCH, 4, {} };
        inv->hotbarSlot(1) = items::ItemStack{ items::ITEM_STONE_PICKAXE, 1, {} };
        inv->hotbarSlot(2) = items::ItemStack{ items::ITEM_STONE, 8, {} };

        render::NpcRenderer nr;
        nr.buildModels();
        auto held = [&](u16 item) {
            nr.rebuild(reg, 0.f, true);
            const u32 mesh = nr.heldMesh(item);
            u32 n = 0;
            for (const auto& [msh, inst] : nr.frame()) n += msh == mesh ? 1u : 0u;
            return mesh != render::CreatureModels::NONE ? n : 0u;
        };
        check(held(items::ITEM_TORCH) == 1, "факел с пояса — в руке");
        {
            // И держат его за древко, у кисти.
            const auto* tf = reg.get<ecs::Transform>(pl.entity());
            const auto* fc = reg.get<ecs::Facing>(pl.entity());
            const auto* gt = reg.get<ecs::Gait>(pl.entity());
            anim::AnimState st;
            st.phase = gt ? gt->phase : 0.f;
            entity::Pose pose;
            anim::poseFor(player::rig(), pose, st);
            const entity::Grip grip = entity::resolveGrip(player::rig(), pose, tf->position,
                                                          fc ? fc->yaw : 0.f);
            const u32 mesh = nr.heldMesh(items::ITEM_TORCH);
            f32 err = 1e9f;
            for (const auto& [msh, inst] : nr.frame()) {
                if (msh != mesh) continue;
                const glm::quat q(inst.rot.w, inst.rot.x, inst.rot.y, inst.rot.z);
                const glm::vec3 at = inst.pos +
                    q * render::gripPoint(items::itemModel(items::ITEM_TORCH), true);
                err = std::min(err, glm::length(at - grip.pos));
            }
            std::snprintf(m, sizeof(m), "древко факела у кисти (%.4f блока)", (double)err);
            check(err < 1e-3f, m);
        }
        inv->activeHotbar = 1;
        check(held(items::ITEM_STONE_PICKAXE) == 1, "кирка с пояса — в руке");
        inv->activeHotbar = 2;
        u32 any = 0;
        nr.rebuild(reg, 0.f, true);
        for (u16 id : { (u16)items::ITEM_TORCH, (u16)items::ITEM_STONE_PICKAXE, (u16)items::ITEM_STONE })
            for (const auto& [msh, inst] : nr.frame())
                any += (nr.heldMesh(id) != render::CreatureModels::NONE && msh == nr.heldMesh(id)) ? 1u : 0u;
        check(any == 0 && nr.heldMesh(items::ITEM_STONE) == render::CreatureModels::NONE,
              "камень не держат в руке — его ставят");
        inv->activeHotbar = 0;
        if (auto* eq = reg.get<combat::EquippedWeapon>(pl.entity()))
            eq->weaponId = combat::WEAPON_IRON_SWORD;
        const u16 sword = items::items().itemForWeapon(combat::WEAPON_IRON_SWORD);
        check(held(sword) == 1 && held(items::ITEM_TORCH) == 0,
              "с мечом в руке — меч, а не выбранное на поясе");
    }
}

// ------------------------------------------------------------
// Тело героя от первого лица (решение автора 23 октября 2026): без
// головы, вещь в руке — внизу кадра при любом наклоне взгляда, жест
// сбора и финишер видны, глядя под ноги — грудь и ноги. Вещь — в
// правой руке: модель двуногого больше не зеркальна.
// ------------------------------------------------------------
void testFirstPersonBody() {
    group("render: тело от первого лица — без головы, вещь в кадре");
    char m[240];

    // ---- 1. Правая рука — справа ----
    //
    // Модель смотрит в +Z, правая сторона тела — −X. Камера за спиной
    // (тоже смотрит в +Z) видит правую руку справа: её «вправо» — −X.
    {
        const entity::Rig& rg = player::rig();
        entity::Pose pose;
        anim::poseFor(rg, pose, anim::AnimState{});
        const entity::Grip g = entity::resolveGrip(rg, pose, glm::vec3(0.f), 0.f);
        const glm::vec3 camRight{ -1.f, 0.f, 0.f };   // Camera::right() при yaw 0
        std::snprintf(m, sizeof(m), "вещь — в правой руке: кисть на %.2f блока вправо от середины",
                      (double)glm::dot(g.pos, camRight));
        check(g.valid && glm::dot(g.pos, camRight) > 0.2f, m);
    }

    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.5f, 64.f, 0.5f));
    const ecs::Entity me = pl.entity();
    auto* inv = pl.inventory();
    auto* eq = reg.get<combat::EquippedWeapon>(me);
    check(inv && eq, "сумка и рука есть");
    if (!inv || !eq) return;
    inv->clearAll();
    inv->activeHotbar = 0;

    render::NpcRenderer nr;
    nr.buildModels();
    const entity::Rig& rg = player::rig();
    u32 visible = 0;
    for (u8 i = 0; i < rg.count; ++i) visible += rg.parts[i].visible ? 1u : 0u;

    // Кадр камеры в глазах: положение — как у Camera от первого лица.
    const glm::vec3 feet = reg.get<ecs::Transform>(me)->position;
    const glm::vec3 eye = feet + glm::vec3(0.f, pl.firstPersonEye, 0.f);
    auto clip = [&](f32 yaw, f32 pitch, f32 aspect) {
        const glm::vec3 f{ std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw) };
        return glm::perspective(glm::radians(70.f), aspect, 0.1f, 500.f) *
               glm::lookAt(eye, eye + f, glm::vec3(0.f, 1.f, 0.f));
    };
    auto ndc = [](const glm::mat4& vp, const glm::vec3& w) {
        const glm::vec4 c = vp * glm::vec4(w, 1.f);
        return glm::vec3(c.x / c.w, c.y / c.w, c.w);   // x вправо, y вверх; z — глубина
    };
    auto frameOf = [&](f32 yaw, f32 pitch) {
        nr.setEyes({ true, me, yaw, pitch });
        nr.rebuild(reg, 0.f, true);
    };

    // ---- 2. Голова — только в тени, вещь — внизу справа ----
    const u16 sword = items::items().itemForWeapon(combat::WEAPON_IRON_SWORD);
    struct Held { u16 item; u16 weapon; const char* name; };
    const Held helds[] = {
        { sword,                     combat::WEAPON_IRON_SWORD, "меч"   },
        { items::ITEM_TORCH,         combat::WEAPON_NONE,       "факел" },
        { items::ITEM_STONE_PICKAXE, combat::WEAPON_NONE,       "кирка" },
    };
    for (const Held& h : helds) {
        eq->weaponId = h.weapon;
        inv->hotbarSlot(0) = h.weapon == combat::WEAPON_NONE ? items::ItemStack{ h.item, 1, {} } : items::ItemStack{};
        const u32 mesh = nr.heldMesh(h.item);
        const render::VoxelModel& model = items::itemModel(h.item);
        u32 shown = 0, cases = 0, offCenter = 0, low = 0, right = 0;
        f32 worstY = -9.f;
        bool headless = true;
        for (f32 yaw : { 0.f, 2.3f })
            for (f32 pitch = -1.45f; pitch <= 1.41f; pitch += 0.29f) {
                frameOf(yaw, pitch);
                u32 body = 0;
                const render::VoxelModelInstance* held = nullptr;
                for (const auto& [msh, inst] : nr.frame()) {
                    if (msh == mesh) held = &inst;
                    else ++body;
                }
                headless = headless && body == visible - 1 && nr.shadowOnly().size() == 1;
                if (!held) { headless = false; continue; }
                // Вещь — отрезок от хвата к дальнему концу модели.
                const glm::quat q(held->rot.w, held->rot.x, held->rot.y, held->rot.z);
                const f32 vs = model.voxelSize;
                const glm::vec3 grip = held->pos + q * render::gripPoint(model, items::heldUpright(h.item));
                glm::vec3 far = grip;
                for (int c = 0; c < 8; ++c) {
                    const glm::vec3 corner{ ((c & 1) ? 0.5f : -0.5f) * (f32)model.sx * vs,
                                            ((c & 2) ? 1.f : 0.f) * (f32)model.sy * vs,
                                            ((c & 4) ? 0.5f : -0.5f) * (f32)model.sz * vs };
                    const glm::vec3 w = held->pos + q * corner;
                    if (glm::length(w - grip) > glm::length(far - grip)) far = w;
                }
                for (f32 aspect : { 16.f / 9.f, 4.f / 3.f, 2.2f }) {
                    const glm::mat4 vp = clip(yaw, pitch, aspect);
                    bool in = false, centered = false, high = false, left = false;
                    for (int k = 0; k <= 16; ++k) {
                        const glm::vec3 a = ndc(vp, glm::mix(grip, far, (f32)k / 16.f));
                        if (a.z < 0.1f || std::fabs(a.x) > 1.f || std::fabs(a.y) > 1.f) continue;
                        in = true;
                        centered = centered || glm::length(glm::vec2(a)) < 0.15f;
                        high = high || a.y > 0.f;
                        left = left || a.x < 0.f;
                        worstY = std::max(worstY, a.y);
                    }
                    ++cases;
                    shown += in ? 1u : 0u;
                    offCenter += in && !centered ? 1u : 0u;
                    low += in && !high ? 1u : 0u;
                    right += in && !left ? 1u : 0u;
                }
            }
        std::snprintf(m, sizeof(m), "%s: в кадре %u из %u (наклон −83°…+81°, три экрана); прицел свободен %u, "
                      "в нижней половине %u (выше всего %.2f), справа %u", h.name, shown, cases, offCenter, low,
                      (double)worstY, right);
        check(shown == cases && offCenter == cases && low == cases && right == cases, m);
        std::snprintf(m, sizeof(m), "%s: голова своего тела — не в кадре, а в тени", h.name);
        check(headless, m);
    }

    // ---- 3. Под ногами — грудь и ноги, камера не внутри тела ----
    {
        eq->weaponId = combat::WEAPON_IRON_SWORD;
        const f32 pitch = -1.4f;
        frameOf(0.f, pitch);
        const glm::mat4 vp = clip(0.f, pitch, 16.f / 9.f);
        const glm::vec3 back = -render::firstPersonBack(pitch) * glm::vec3(0.f, 0.f, 1.f);
        entity::Pose pose;
        anim::AnimState st;
        st.hold = 1.f;
        st.holdAt = render::firstPersonReach(pitch);
        anim::poseFor(rg, pose, st);
        entity::ResolvedPart parts[entity::MAX_PARTS];
        const u8 n = entity::resolve(rg, pose, feet + back, 0.f, parts, entity::MAX_PARTS);
        bool chest = false, legs = false;
        f32 nearest = 9.f;
        u8 w = 0;
        for (u8 i = 0; i < rg.count && w < n; ++i) {
            if (!rg.parts[i].visible) continue;
            const entity::ResolvedPart& p = parts[w++];
            const entity::PartRole r = rg.parts[i].role;
            if (r == entity::PartRole::Head) continue;
            const glm::vec3 l = glm::inverse(p.rot) * (eye - p.center);
            nearest = std::min(nearest, glm::length(l - glm::clamp(l, -p.size * 0.5f, p.size * 0.5f)));
            // Грудь — середина передней грани торса; ноги — низ голени.
            const glm::vec3 probe = r == entity::PartRole::Torso
                ? p.center + p.rot * glm::vec3(0.f, 0.f, p.size.z * 0.5f)
                : p.center - p.rot * glm::vec3(0.f, p.size.y * 0.5f, 0.f);
            const glm::vec3 a = ndc(vp, probe);
            const bool inFrame = a.z > 0.1f && std::fabs(a.x) < 1.f && std::fabs(a.y) < 1.f;
            if (r == entity::PartRole::Torso) chest = inFrame;
            if (r == entity::PartRole::LowerLegFL || r == entity::PartRole::LowerLegFR) legs = legs || inFrame;
        }
        std::snprintf(m, sizeof(m), "глядя под ноги, в кадре грудь и ноги; до ближней части тела %.2f блока",
                      (double)nearest);
        check(chest && legs && nearest > 0.15f, m);
    }

    // ---- 4. Удары, защита, жест сбора и финишер — в кадре ----
    //
    // От первого лица их ведёт кисть (render::firstPersonReach): удар
    // проходит через кадр, и ни кисть, ни вещь не подходят к камере
    // ближе её ближней плоскости.
    {
        auto* g = reg.get<player::Gesture>(me);
        auto* ws = reg.get<combat::WeaponState>(me);
        check(g && ws, "у игрока есть жест и замах");
        if (g && ws) {
            const f32 pitch = -0.5f;
            const glm::mat4 vp = clip(0.f, pitch, 16.f / 9.f);
            auto inFrame = [&](const glm::vec3& w) {
                const glm::vec3 a = ndc(vp, w);
                return a.z > 0.1f && std::fabs(a.x) < 1.f && std::fabs(a.y) < 1.f;
            };
            // Пустая рука: кисть — нижний конец предплечья, третья часть
            // кадра (торс, плечо, предплечье; голова — в тени).
            eq->weaponId = combat::WEAPON_NONE;
            inv->hotbarSlot(0) = items::ItemStack{};
            auto hand = [&]() {
                frameOf(0.f, pitch);
                return nr.frame().size() >= 3 && inFrame(nr.frame()[2].second.pos);
            };
            const bool idle = hand();
            g->reach = 0.5f;                       // середина жеста — рука вытянута
            const bool gather = hand();
            g->reach = 0.f;
            ws->swingAnim = 1.f;                   // кулак прошёл сквозь цель
            const bool punch = hand();
            ws->swingAnim = 0.f;
            check(!idle && gather && punch,
                  "пустая рука в покое опущена, на жесте сбора и ударе кулаком — в кадре");

            // Меч: удар, финишер и защита.
            eq->weaponId = combat::WEAPON_IRON_SWORD;
            const u32 mesh = nr.heldMesh(sword);
            const render::VoxelModel& model = items::itemModel(sword);
            u32 seen = 0, samples = 0, tooClose = 0;
            auto look = [&]() {
                frameOf(0.f, pitch);
                for (const auto& [msh, inst] : nr.frame()) {
                    if (msh != mesh) continue;
                    const glm::quat q(inst.rot.w, inst.rot.x, inst.rot.y, inst.rot.z);
                    const glm::vec3 grip = inst.pos + q * render::gripPoint(model, false);
                    const glm::vec3 tip = inst.pos + q * glm::vec3(0.5f * (f32)model.sx * model.voxelSize, 0.f, 0.f);
                    bool any = false;
                    for (int k = 0; k <= 8; ++k) {
                        const glm::vec3 w = glm::mix(grip, tip, (f32)k / 8.f);
                        any = any || inFrame(w);
                        tooClose += glm::length(w - eye) < 0.12f ? 1u : 0u;
                    }
                    ++samples;
                    seen += any ? 1u : 0u;
                    return any;
                }
                ++samples;
                return false;
            };
            bool strike = true;
            for (f32 a = -1.f; a <= 1.001f; a += 0.25f) {
                ws->swingAnim = a;
                const bool in = look();
                if (a > 0.f) strike = strike && in;
            }
            ws->swingAnim = 0.f;
            g->finisherForm = (u8)combat::FinisherForm::Sweep;
            for (f32 left = 1.f; left > 0.f; left -= 0.1f) {
                g->finisher = left;
                look();
            }
            g->finisher = 0.f;
            auto* gs = reg.get<combat::GuardState>(me);
            if (gs) gs->pose = 1.f;
            const bool guard = gs && look();
            if (gs) gs->pose = 0.f;
            std::snprintf(m, sizeof(m), "меч: в ударе, финишере и защите в кадре %u из %u положений, удар — весь; "
                          "ближе 0,12 блока к камере — %u", seen, samples, tooClose);
            check(strike && guard && seen * 10 >= samples * 7 && tooClose == 0, m);
        }
    }

    // ---- 5. Чужое тело — с головой (Р3); камера снаружи — своё тоже ----
    {
        player::Player other;
        other.init(reg, glm::vec3(4.5f, 64.f, 0.5f));
        frameOf(0.f, 0.f);
        const usize firstPersonFrame = nr.frame().size();
        nr.setEyes({ false, me, 0.f, 0.f });
        nr.rebuild(reg, 0.f, true);
        const usize outside = nr.frame().size();
        nr.setEyes({ true, ecs::Entity{}, 0.f, 0.f });
        nr.rebuild(reg, 0.f, true);
        const usize debugCam = nr.frame().size();
        std::snprintf(m, sizeof(m), "в глазах: своё без головы, второй участник целиком (%zu частей); "
                      "снаружи — оба целиком (%zu); прибитая камера — никого (%zu)",
                      firstPersonFrame, outside, debugCam);
        check(firstPersonFrame + 1 == outside && nr.shadowOnly().empty() && debugCam == 0, m);
    }
}

// ------------------------------------------------------------
// Сборка кадра растений: по мешам, по дальности, со ступенями.
//
// Проверяется без видеокарты: FloraBatch — ровно то, что рендер
// кладёт в буфер экземпляров и в вызовы отрисовки.
// ------------------------------------------------------------
void testFloraBatch() {
    group("растения: сборка кадра — по мешам, по дальности, со ступенями");

    using world::FloraKind;
    auto rec = [](FloraKind k, u8 lx, u8 lz, u8 yaw = 77) {
        world::FloraInstance f;
        f.kind = k; f.lx = lx; f.lz = lz; f.y = 64; f.yaw = yaw; f.size = 1;
        f.trunk = world::floraIsTree(k) ? 3 : 0;
        return f;
    };
    // Чанк с деревом, кустом и травой — в порядке классов, как их
    // кладёт генерация.
    const std::vector<world::FloraInstance> list = {
        rec(FloraKind::Oak, 2, 2), rec(FloraKind::Bush, 6, 6), rec(FloraKind::Grass, 10, 10),
    };
    render::FloraBatch batch;
    batch.begin({ 0.f, 70.f, 0.f });
    batch.addChunk({ 0.f, 0.f, 0.f }, list);        // рядом: всё видно
    batch.addChunk({ 64.f, 0.f, 0.f }, list);       // 66..74 блока: трава и куст уже нет
    batch.addChunk({ 320.f, 0.f, 0.f }, list);      // у горизонта: одно дерево
    batch.finish(nullptr);

    const auto& inst = batch.instances();
    const auto& draws = batch.draws();
    check(inst.size() == 5, "видно пять: три рядом, по дереву в дальних чанках");
    usize sum = 0;
    bool contiguous = true;
    u32 next = 0;
    for (const auto& d : draws) {
        sum += d.count;
        contiguous = contiguous && d.first == next;
        next = d.first + d.count;
    }
    check(sum == inst.size() && contiguous, "каждый экземпляр — ровно в одном вызове, подряд");

    std::set<u32> lods;
    for (const auto& d : draws)
        if (d.mesh / render::FLORA_LODS == render::floraModelIndex(FloraKind::Oak, 0))
            lods.insert(d.mesh % render::FLORA_LODS);
    check(lods == std::set<u32>{ 0u, 2u, 3u }, "дерево рядом — первая ступень, дальше — грубее");

    // Всё стоит в сетке: поворот — четверть оборота, и не только у
    // деревьев — трава и кусты тоже (запись с поворотом 77 из 256).
    bool quarter = true;
    for (const auto& g : inst) quarter = quarter && (g.params & 0x3Fu) == 0u;
    check(quarter, "и дерево, и куст, и трава повёрнуты на четверть оборота, а не вкось");

    // У границы дальности трава вырастает, а не выскакивает.
    render::FloraBatch edge;
    edge.begin({ 0.f, 70.f, 0.f });
    edge.addChunk({ 0.f, 0.f, 0.f }, { rec(FloraKind::Grass, 5, 0) });
    edge.addChunk({ 32.f, 0.f, 0.f }, { rec(FloraKind::Grass, 6, 0) });   // 38.5 блока
    edge.finish(nullptr);
    const auto& e = edge.instances();
    check(e.size() == 2, "обе травинки в пределах дальности");
    if (e.size() == 2) {
        const u32 s0 = (e[0].params >> 8) & 0xFFu, s1 = (e[1].params >> 8) & 0xFFu;
        const u32 nearS = e[0].pos.x < e[1].pos.x ? s0 : s1, farS = e[0].pos.x < e[1].pos.x ? s1 : s0;
        check(farS < nearS / 2, "у края дальности трава меньше — вырастает из земли");
    }
}

// ------------------------------------------------------------
// Меш накрывает землю на всю высоту чанка
//
// Эта проверка была написана про огрублённые уровни детализации:
// именно на них крыша мира проваливалась под поверхность, и по
// картинке это выглядело как дыра в земле вдали. Уровней больше нет,
// но проверять надо ровно то же самое — что меш накрывает КАЖДУЮ
// колонку чанка и накрывает её на настоящей высоте.
//
// Высоты здесь разбросаны по всей толще, от низины до почти потолка.
// Ровная земля на тридцатом уровне такую ошибку не ловит: мешер,
// которому урезали высоту разбора, на ней отработает как ни в чём не
// бывало, а горы срежет.
// ------------------------------------------------------------
void testMeshCoversGround() {
    group("world: меш накрывает землю на всю высоту чанка");

    world::blocks();
    auto chunk = std::make_unique<world::Chunk>();
    chunk->coord = {0, 0, 0};

    // Ступени и склоны по всей толще мира: у ровной земли нет тех
    // уступов, на которых меширование и спотыкается.
    std::vector<i32> surf((usize)world::CHUNK_SIZE * world::CHUNK_SIZE, -1);
    for (i32 z = 0; z < world::CHUNK_SIZE; ++z)
        for (i32 x = 0; x < world::CHUNK_SIZE; ++x) {
            const i32 h = 20 + (x * 3) + ((z / 4) % 7) + ((x + z) % 3);
            const i32 top = h < world::CHUNK_SIZE_Y - 2
                          ? h : world::CHUNK_SIZE_Y - 2;
            for (i32 y = 0; y <= top; ++y)
                chunk->setUnlocked(x, y, z,
                                   y == top ? world::GRASS : world::STONE);
            surf[(usize)z * world::CHUNK_SIZE + x] = top;
        }

    // Проверка имеет смысл, только если рельеф и правда достаёт до
    // верхней половины мира: иначе урезанный по высоте разбор её
    // пройдёт, ничего не заметив.
    i32 highest = 0;
    for (i32 v : surf) if (v > highest) highest = v;
    check(highest > world::CHUNK_SIZE_Y / 2 + 8,
          "рельеф достаёт до верхней половины мира");

    world::ChunkNeighbors nb;
    std::vector<world::Quad> quads;
    world::buildGreedyMesh(*chunk, nb, quads);

    std::vector<i32> cover((usize)world::CHUNK_SIZE * world::CHUNK_SIZE, -1);
    for (const auto& q : quads) {
        if (q.v0.face != 2) continue;             // только верхние грани
        const i32 x0 = (i32)q.v0.pos.x, z0 = (i32)q.v0.pos.z;
        const i32 y  = (i32)q.v0.pos.y;
        const i32 wx = (i32)(q.du.x + q.dv.x);
        const i32 wz = (i32)(q.du.z + q.dv.z);
        for (i32 z = z0; z < z0 + (wz ? wz : 1); ++z)
            for (i32 x = x0; x < x0 + (wx ? wx : 1); ++x) {
                if ((u32)x >= (u32)world::CHUNK_SIZE ||
                    (u32)z >= (u32)world::CHUNK_SIZE) continue;
                i32& cv = cover[(usize)z * world::CHUNK_SIZE + x];
                if (y > cv) cv = y;
            }
    }

    int uncovered = 0, sunken = 0;
    for (usize i = 0; i < cover.size(); ++i) {
        if (cover[i] < 0) { ++uncovered; continue; }
        if (cover[i] < surf[i] + 1) ++sunken;
    }
    char msg[160];
    std::snprintf(msg, sizeof(msg),
                  "все %zu колонок накрыты сверху (без крыши %d)",
                  cover.size(), uncovered);
    check(uncovered == 0, msg);
    std::snprintf(msg, sizeof(msg),
                  "крыша не проваливается под поверхность (провалов %d)",
                  sunken);
    check(sunken == 0, msg);
}

// ------------------------------------------------------------
// Обход граней чанка смотрит наружу.
//
// check_winding.py стережёт таблицы кубов мобов и предметов, а
// геометрию мира строит мешер — и его обход не проверял никто. Цена
// ошибки здесь ровно та же и даже хуже: при отсечении задних граней
// отсекаются наружные, и мир виден изнутри. Именно этим и оказалась
// поломка графики, только пришла она с другой стороны — из
// объявления конвейера.
//
// Требование то же, что к кубам: нормаль, посчитанная по обходу
// первого треугольника квада, обязана совпадать по направлению с
// нормалью его грани.
// ------------------------------------------------------------
void testMeshWindingFacesOutward() {
    group("render: обход граней чанка смотрит наружу");

    world::blocks();
    auto chunk = std::make_unique<world::Chunk>();
    chunk->coord = {0, 0, 0};
    // Одинокий блок в воздухе: у него видны все шесть граней сразу.
    chunk->setUnlocked(16, 40, 16, world::STONE);

    world::ChunkNeighbors nb;
    std::vector<world::Quad> quads;
    world::buildGreedyMesh(*chunk, nb, quads);

    std::vector<render::VoxelVertex> verts;
    std::vector<u32> idx;
    u32 opaque = 0;
    render::buildChunkVertices(*chunk, quads, verts, idx, opaque);
    check(opaque == 36, "у одинокого блока шесть граней, тридцать шесть индексов");

    auto posOf = [&](u32 i) {
        const u32 p = verts[i].packed;
        return glm::vec3((f32)(p & 63u), (f32)((p >> 6) & 255u), (f32)((p >> 14) & 63u));
    };

    bool seen[6] = {};
    int inward = 0;
    for (u32 t = 0; t * 3 + 2 < opaque; ++t) {
        const u32 ia = idx[t*3], ib = idx[t*3+1], ic = idx[t*3+2];
        const u32 face = (verts[ia].packed >> 20) & 7u;
        if (face > 5) { ++inward; continue; }
        seen[face] = true;
        const glm::vec3 n = glm::cross(posOf(ib) - posOf(ia), posOf(ic) - posOf(ia));
        if (glm::dot(n, glm::vec3(render::FACE_NORMAL[face])) <= 0.f) ++inward;
    }
    check(inward == 0, "ни один треугольник не намотан внутрь");
    bool all = true;
    for (bool s2 : seen) all = all && s2;
    check(all, "все шесть граней построены");

    // И конвейер объявляет ту сторону, которая из этого следует.
    const std::string pipe = readSource("app/src/main/cpp/src/vk/vk_pipeline.h");
    if (!pipe.empty()) {
        check(pipe.find("frontFace  = VK_FRONT_FACE_COUNTER_CLOCKWISE") != std::string::npos,
              "конвейер считает лицевой грань, обойдённую против часовой стрелки");
    }
    const std::string rs = readSource("app/src/main/cpp/src/render/mob_renderer.cpp");
    if (!rs.empty())
        check(rs.find("VK_FRONT_FACE_CLOCKWISE") == std::string::npos,
              "рендереры не переопределяют сторону по-своему");
}



// ------------------------------------------------------------
// Упаковка вершины отводит под координаты 6, 8 и 6 бит. Если
// меширование когда-нибудь выдаст координату больше, она молча
// обрежется по модулю — геометрия уедет внутрь чанка, и на экране
// это будет выглядеть как «кривая отрисовка», а не как ошибка.
// Проверяем на настоящем рельефе, на всех уровнях детализации.
// ------------------------------------------------------------
void testMeshFitsPacking() {
    group("геометрия влезает в упаковку вершины");

    world::blocks();
    world::ChunkManager mgr(4242, 1);
    world::ChunkNeighbors nb;
    std::vector<world::Quad> quads;
    std::vector<render::VoxelVertex> verts;
    std::vector<u32> idx;

    auto chunk = std::make_unique<world::Chunk>();
    chunk->coord = { 3, 0, -5 };
    std::vector<world::TerrainGenerator::Column> cols;
    world::computeChunkColumns(mgr.generator(), 3, -5, cols);
    world::generateChunkVoxels(*chunk, mgr.generator(), cols.data(), 4242);

    bool allFit = true, anyGeometry = false, sharedPattern = true, darkCut = true;
    {
        world::buildGreedyMesh(*chunk, nb, quads);
        u32 opaque = 0;
        render::buildChunkVertices(*chunk, quads, verts, idx, opaque);
        if (!verts.empty()) anyGeometry = true;
        for (const auto& v : verts) {
            const u32 x = v.packed & 63u;
            const u32 y = (v.packed >> 6) & 255u;
            const u32 z = (v.packed >> 14) & 63u;
            if ((i32)x > world::CHUNK_SIZE || (i32)z > world::CHUNK_SIZE ||
                (i32)y > world::CHUNK_SIZE_Y)
                allFit = false;
        }
        // Общий буфер индексов (ChunkRenderer) верен, только пока у
        // каждого квада индексы — QUAD_INDEX_PATTERN от его первой
        // вершины; разрез выбирают порядком вершин — и он тот же, что
        // до общей таблицы: сумма затенения на диагонали 0–2 не меньше,
        // чем на 1–3.
        sharedPattern = verts.size() == idx.size() / 6 * 4;
        for (usize q = 0; q * 6 < idx.size() && sharedPattern; ++q)
            for (u32 k = 0; k < 6; ++k)
                if (idx[q * 6 + k] != (u32)q * 4 + render::QUAD_INDEX_PATTERN[k]) sharedPattern = false;
        auto aoOf = [&](usize i) { return (verts[i].packed >> 23) & 3u; };
        for (usize b = 0; b + 3 < verts.size(); b += 4)
            if (aoOf(b) + aoOf(b + 2) < aoOf(b + 1) + aoOf(b + 3)) darkCut = false;
    }
    check(anyGeometry, "на настоящем рельефе геометрия строится");
    check(allFit, "ни одна координата не выходит за отведённые биты");
    check(sharedPattern, "индексы каждого квада — общий узор от его первой вершины");
    check(darkCut, "разрез квада — порядком вершин, по прежнему правилу затенения");

    // Сами пределы должны оставаться достижимыми: если чанк вырастет,
    // эта проверка обязана упасть здесь, а не на устройстве.
    check(world::CHUNK_SIZE   <= 63,  "сторона чанка влезает в шесть бит");
    check(world::CHUNK_SIZE_Y <= 255, "высота чанка влезает в восемь бит");
}


// ------------------------------------------------------------
// Облака-массы на процессоре: двойник математики sky.frag (3.5.7).
//
// Шейдер на хосте не запустить по точке, а свойства масс — числами
// проверяемые: из любого пикселя зона даёт одну и ту же массу (иначе
// на границе выборки шов), охват неба растёт с облачностью, масса
// рождается малой. Двойник повторяет cloudMass, massDensity и
// cloudSlide; числа облика берёт из самого шейдера. Правка формулы в
// шейдере — правка и здесь.
// ------------------------------------------------------------
namespace {
struct CloudTwin {
    f32 cell, zone, reach, place, wander, life, slide, full, deck, deckFrom, edge;

    static f32 fr(f32 x) { return x - std::floor(x); }
    static f32 hash21(glm::vec2 p) {
        glm::vec2 q{ fr(p.x * 0.1031f), fr(p.y * 0.1030f) };
        const f32 d = q.x * (q.y + 33.33f) + q.y * (q.x + 33.33f);
        q += glm::vec2(d);
        return fr((q.x + q.y) * q.x);
    }
    struct Mass { glm::vec2 c, ax; f32 ia, ib, egg; };
    Mass mass(glm::vec2 z, f32 shift, f32 present, f32 size, f32 t) const {
        const f32 lf = t / life + glm::dot(z, glm::vec2(0.7548777f, 0.5698403f));
        const f32 gen = std::floor(lf), age = lf - gen;
        const f32 h = hash21(z + gen * glm::vec2(57.f, 113.f));
        const glm::vec4 r{ fr(h * 17.13f), fr(h * 37.71f), fr(h * 61.97f), fr(h * 89.3f) };
        const f32 a = (0.55f + 0.45f * r.z) * size * glm::clamp((present - h) / 0.15f, 0.f, 1.f) *
                      glm::clamp(age * 5.f, 0.f, 1.f) * glm::clamp(4.f - age * 4.f, 0.f, 1.f);
        glm::vec2 v{ r.x * 1.6f - 0.8f, r.y * 1.6f - 0.8f };
        v += glm::sign(v) * 0.2f;
        Mass m;
        m.ax = v;
        m.ia = 1.f / std::max(a * a * glm::dot(v, v), 1e-12f);
        m.ib = m.ia * glm::mix(3.3f, 1.23f, r.w);
        m.egg = (r.w - 0.5f) * 0.9f / size;
        m.c = (z + glm::vec2(0.5f) + v * (place + wander * (age - 0.5f))) * zone;
        m.c.x += shift;
        return m;
    }
    static f32 density(const Mass& m, glm::vec2 q) {
        const glm::vec2 d = q - m.c;
        const f32 al = glm::dot(d, m.ax), ac = glm::dot(d, glm::vec2(-m.ax.y, m.ax.x));
        return 1.f - al * al * m.ia - ac * ac * m.ib * std::max(1.f + m.egg * al, 0.25f);
    }
    f32 slideOf(f32 r, f32 t) const { return (fr(r * 0.6180340f) - 0.5f) * (2.f * slide / cell) * t; }
    /// Плотность клетки cell нижнего яруса (без полога и края), выборка
    /// масс — по точке mid; всё в клетках облака.
    f32 n(glm::vec2 cellPos, glm::vec2 mid, f32 amt, f32 t) const {
        const f32 fu = std::min(amt / full, 1.f);
        const f32 present = glm::mix(0.45f, 1.f, fu),
                  size = glm::mix(0.75f, 1.f, fu) * reach * zone * glm::smoothstep(0.01f, 0.12f, amt);
        const f32 zy = std::floor(mid.y / zone - 0.5f);
        const f32 s0 = slideOf(zy, t), s1 = slideOf(zy + 1.f, t);
        const f32 zx0 = std::floor((mid.x - s0) / zone - 0.5f), zx1 = std::floor((mid.x - s1) / zone - 0.5f);
        const glm::vec2 q = cellPos + glm::vec2(0.5f);
        return std::max(std::max(density(mass({ zx0, zy }, s0, present, size, t), q),
                                 density(mass({ zx0 + 1.f, zy }, s0, present, size, t), q)),
                        std::max(density(mass({ zx1, zy + 1.f }, s1, present, size, t), q),
                                 density(mass({ zx1 + 1.f, zy + 1.f }, s1, present, size, t), q)));
    }
    f32 cover(f32 amt, f32 t) const {
        // Полог — как в шейдере: решётка value-шума с порогом по облачности.
        auto lattice = [](glm::vec2 m) {
            const glm::vec2 i = glm::floor(m);
            glm::vec2 f = m - i;
            f = f * f * (3.f - 2.f * f);
            const f32 a = hash21(i), b = hash21(i + glm::vec2(1, 0)), c = hash21(i + glm::vec2(0, 1)),
                      d = hash21(i + glm::vec2(1, 1));
            return glm::mix(glm::mix(a, b, f.x), glm::mix(c, d, f.x), f.y);
        };
        u32 all = 0, hit = 0;
        for (i32 y = 0; y < 160; ++y)
            for (i32 x = 0; x < 160; ++x) {
                const glm::vec2 c{ (f32)(x * 2 + 1000), (f32)(y * 2 - 500) };
                f32 v = n(c, c + glm::vec2(0.5f), amt, t);
                if (amt > deckFrom) {
                    const f32 thr = glm::mix(1.1f, 0.15f, glm::smoothstep(deckFrom, 1.f, amt));
                    v = std::max(v, lattice((c + glm::vec2(0.5f)) / deck) - thr);
                }
                v += (hash21(c) - 0.5f) * edge;
                ++all;
                hit += v >= 0.f;
            }
        return (f32)hit / (f32)all;
    }
};
} // namespace

void testCloudMassesTwin() {
    group("небо: облака-массы — без швов, охват растёт с облачностью");
    const std::string src = stripComments(readSource("app/src/main/cpp/shaders/sky.frag"));
    check(!src.empty(), "sky.frag прочитан");
    if (src.empty()) return;
    CloudTwin tw{ (f32)shaderConst(src, "CLOUD_CELL"),   (f32)shaderConst(src, "CLOUD_ZONE"),
                  (f32)shaderConst(src, "CLOUD_REACH"),  (f32)shaderConst(src, "CLOUD_PLACE"),
                  (f32)shaderConst(src, "CLOUD_WANDER"), (f32)shaderConst(src, "CLOUD_LIFE"),
                  (f32)shaderConst(src, "CLOUD_SLIDE"),  (f32)shaderConst(src, "CLOUD_FULL"),
                  (f32)shaderConst(src, "CLOUD_DECK"),   (f32)shaderConst(src, "CLOUD_DECK_FROM"),
                  (f32)shaderConst(src, "CLOUD_EDGE") };
    const f32 spare = (f32)shaderConst(src, "CLOUD_SPARE") * tw.zone;
    char m[200];

    // ---- 1. Шва нет: выборка по середине с любым сдвигом в пределах
    // запаса даёт клетке ту же видимую плотность ----
    //
    // Видимую: вне масс плотность отрицательна, и её значение от выборки
    // зависит, но на экране там пусто. Площадь — тысячи масс: редкий
    // случай (масса с почти нулевым путём) на сотне не попадается.
    u32 seams = 0, tried = 0;
    auto seen = [](f32 v) { return std::max(v, -0.1f); };
    for (f32 t : { 37.f, 1000.f, 5000.f })
        for (i32 y = -300; y < 300; y += 2)
            for (i32 x = -300; x < 300; x += 2) {
                const glm::vec2 c{ (f32)x, (f32)y }, cc = c + glm::vec2(0.5f);
                const f32 a = seen(tw.n(c, cc, 0.5f, t));
                for (glm::vec2 o : { glm::vec2(1, 0), glm::vec2(0, -1), glm::vec2(0.7f, 0.7f),
                                     glm::vec2(-0.7f, 0.7f) }) {
                    ++tried;
                    if (std::fabs(seen(tw.n(c, cc + o * (spare * 0.99f), 0.5f, t)) - a) > 1e-4f) ++seams;
                }
            }
    std::snprintf(m, sizeof(m), "шва на границах выборки нет: расхождений %u из %u", seams, tried);
    check(seams == 0, m);

    // ---- 2. Охват растёт с облачностью ----
    const f32 cv[] = { tw.cover(0.1f, 1000.f), tw.cover(0.4f, 1000.f), tw.cover(0.7f, 1000.f),
                       tw.cover(1.0f, 1000.f) };
    std::snprintf(m, sizeof(m), "под облаками при облачности 0.1 / 0.4 / 0.7 / 1.0: %.2f / %.2f / %.2f / %.2f",
                  (double)cv[0], (double)cv[1], (double)cv[2], (double)cv[3]);
    check(cv[0] < cv[1] && cv[1] < cv[2] && cv[2] < cv[3] && cv[0] <= 0.2f && cv[1] >= 0.15f &&
              cv[3] >= 0.9f, m);

    // ---- 3. Масса рождается малой и растёт; полосы — с разной скоростью ----
    const glm::vec2 z{ 3.f, -2.f };
    const f32 base = glm::dot(z, glm::vec2(0.7548777f, 0.5698403f));
    const f32 born = (std::ceil(base) - base) * tw.life;   // миг, когда возраст — ноль
    // Зона занята при любом хэше (порог 2), чтобы мерить только возраст.
    const auto atBirth = tw.mass(z, 0.f, 2.f, 10.f, born + 0.01f);
    const auto grown = tw.mass(z, 0.f, 2.f, 10.f, born + tw.life * 0.5f);
    check(atBirth.ia > 1e3f && grown.ia < 1.f, "масса рождается малой и вырастает");
    // Пустая зона: ни в середине несостоявшейся массы, ни в сотой доле
    // клетки от неё плотности нет — иначе вдали, где поле гладкое по
    // самой точке, мигали бы одиночные пиксели облака в ясном небе.
    const auto absent = tw.mass(z, 0.f, -1.f, 10.f, born + tw.life * 0.5f);
    check(CloudTwin::density(absent, absent.c + glm::vec2(0.01f, 0.f)) < -1.f,
          "у пустой зоны нет точки плотности в середине массы");
    check(std::fabs(tw.slideOf(4.f, 100.f) - tw.slideOf(5.f, 100.f)) > 0.1f,
          "соседние полосы масс скользят с разной скоростью");
}

// ------------------------------------------------------------
// Облака — отдельные массы из клеток мира, столбы в ярусы, свет
// ступенями.
//
// Прежние облака были мягким шумом: форма без края и один тон на весь
// полог. Теперь облако собрано из клеток мира, как и всё остальное:
// у него ступенчатый край, плоский низ, бок и три тона граней. И это
// отдельная масса со своим местом, формой, путём и сроком жизни, а не
// участок одного поля, которое ветер сносит целиком (ROADMAP 3.5.7).
// ------------------------------------------------------------
void testCloudsAreNotOneColour() {
    group("небо: облака — отдельные массы из клеток мира, ярусы, свет ступенями");

    const std::string raw = readSource("app/src/main/cpp/shaders/sky.frag");
    check(!raw.empty(), "sky.frag прочитан");
    if (raw.empty()) return;
    const std::string src = stripComments(raw);
    const usize NONE = std::string::npos;
    const usize mainAt = src.find("void main");

    // ---- 1. Клетки — в мире, а не на экране ----
    //
    // Точка берётся на слое облаков в МИРОВЫХ координатах, с ветром;
    // клетка — пол от неё. Пикселизация экрана дала бы ступени, которые
    // плывут при повороте и зависят от разрешения.
    check(src.find("vec2 pBase = cam.cameraPos.xz + dir.xz * ((CLOUD_BASE - cam.cameraPos.y) * invUp) - drift;") != NONE &&
              src.find("vec2 p = pBase + stepXZ * float(k);") != NONE,
          "точка на слое — в мировых координатах, со сносом ветром");
    check(src.find("vec2 cell = floor(p * (1.0 / CLOUD_CELL));") != NONE,
          "клетка облака — пол от мировой точки");
    const double cellSize = shaderConst(src, "CLOUD_CELL");
    check(cellSize >= 6.0 && cellSize <= 16.0, "клетка облака — от 6 до 16 блоков");

    // ---- 2. Высота — ярусами, без марша по лучу ----
    const double layers = shaderConst(src, "CLOUD_LAYERS");
    check(layers >= 2.0 && layers <= 3.0,
          "ярусов два-три: объём есть, а проб луча — единицы");
    check(src.find("for (int k = 0; k < CLOUD_LAYERS; ++k)") != NONE,
          "луч пробует ровно столько ярусов, цикл постоянной длины");
    check(src.find("step(float(k) * CLOUD_TIER, n)") != NONE,
          "ярус выше требует плотнее клетку — столбы разной высоты");

    // ---- 3. Свет — три тона, а не заливка ----
    //
    // Числа тонов читаются из исходника; проверяется, что их три и
    // что они различимы, а не их точные значения.
    const double under = shaderConst(src, "CLOUD_UNDER");
    const double lit   = shaderConst(src, "CLOUD_LIT");
    const double shade = shaderConst(src, "CLOUD_SHADE");
    char m[176];
    std::snprintf(m, sizeof(m), "бок к солнцу %.2f > бок от солнца %.2f > низ %.2f, с шагом от 0.1",
                  lit, shade, under);
    check(lit - shade >= 0.1 && shade - under >= 0.1, m);
    check(src.find("dot(nrm, cam.sunDir.xz)") != NONE,
          "бок светлый или тёмный — по стороне к солнцу");
    check(src.find("CLOUD_CORE * step(") != NONE,
          "плотное ядро темнее ступенью, а не градиентом");

    // ---- 4. Вдали ступень не мерцает ----
    //
    // Клетка в пару пикселей мерцает при каждом движении; там облако
    // переходит в то же поле, но гладкое. Мерило — пиксель на слое.
    check(src.find("dFdx(pBase)") != NONE && src.find("CLOUD_FAR_PX") != NONE,
          "дальние клетки сглаживаются по размеру пикселя на слое");
    // Решётка полога у середины клетки и у самой точки одна (CLOUD_DECK
    // целое) — на этом держится то, что гладкое поле хэшей не просит;
    // массы для него — те же, что у нижнего яруса.
    const double deck = shaderConst(src, "CLOUD_DECK");
    check(deck >= 2.0 && deck == std::floor(deck), "решётка полога — целое число клеток");
    check(src.find("massDensity(m0, qp)") != NONE,
          "дальнее поле — те же массы по самой точке, без новых хэшей");

    // ---- 4б. Массы — отдельные, по ключу ----
    //
    // Масса — своя у каждой зоны неба и у каждого поколения: ключ —
    // зона и поколение, хэш один, общей изменяемой случайности нет
    // (DECISIONS Р3 — для мира; небу хватает того же правила).
    const usize cm = src.find("CloudMass cloudMass(");
    const usize cmEnd = cm == NONE ? NONE : src.find("\n}\n", cm);
    const std::string massFn = cm == NONE || cmEnd == NONE ? std::string() : src.substr(cm, cmEnd - cm);
    usize massHashes = 0;
    for (usize i = massFn.find("hash21("); i != NONE; i = massFn.find("hash21(", i + 1)) ++massHashes;
    check(massHashes == 1 && massFn.find("hash21(z + gen * vec2(") != NONE &&
              massFn.find("cam.wind.z * (1.0 / CLOUD_LIFE)") != NONE,
          "масса — по ключу «зона и поколение», один хэш; возраст — по времени");
    // Масса видна выборкой четырёх ближних зон, посчитанной один раз на
    // пиксель по середине между ярусами, поэтому не выходит за зону от
    // своей середины с запасом CLOUD_SPARE — по каждой оси: полуось с
    // уширением к концу (не больше 6 % сверх неё) и место на своём пути
    // (составляющая пути — не больше 1) вместе — не больше 1 − запас.
    // Иначе на границе выборки шов; на деле — testCloudMassesTwin.
    const double reach = shaderConst(src, "CLOUD_REACH"), place = shaderConst(src, "CLOUD_PLACE"),
                 wander = shaderConst(src, "CLOUD_WANDER"), spare = shaderConst(src, "CLOUD_SPARE");
    const double extent = reach * 1.06 + place + wander * 0.5;
    std::snprintf(m, sizeof(m), "масса не выходит за выборку 2×2 зон: %.3f зоны при запасе %.2f",
                  extent, spare);
    check(reach > 0.3 && wander > 0.0 && spare > 0.0 && extent <= 1.0 - spare, m);
    // Запас — на полшага между точками ярусов: при взгляде от 9° над
    // горизонтом его хватает.
    const double zone = shaderConst(src, "CLOUD_ZONE"), step = shaderConst(src, "CLOUD_STEP");
    const double halfStep9 = step / std::tan(9.0 * 3.14159265 / 180.0) * 0.5;
    std::snprintf(m, sizeof(m), "запас %.1f блока — на полшага ярусов от 9°: %.1f",
                  spare * zone * cellSize, halfStep9);
    check(spare * zone * cellSize >= halfStep9, m);
    usize masses = 0;
    for (usize i = src.find("cloudMass(vec2(", mainAt); i != NONE; i = src.find("cloudMass(vec2(", i + 1))
        ++masses;
    const usize loopAt = src.find("for (int k = 0; k < CLOUD_LAYERS; ++k)", mainAt);
    check(masses == 4 && loopAt != NONE && src.find("cloudMass(vec2(", loopAt) == NONE,
          "точку видят массы четырёх ближних зон — посчитанные один раз на пиксель, до ярусов");
    // Полосы зон скользят каждая со своей скоростью — массы плывут в
    // одну сторону, но не строем.
    check(src.find("float sh0 = cloudSlide(zy), sh1 = cloudSlide(zy + 1.0);") != NONE &&
              shaderConst(src, "CLOUD_SLIDE") > 0.0,
          "у каждой полосы масс — своя скорость");
    // Снос ветром — накопленный (Camera::driftClouds), а не «ветер ×
    // время»: иначе смена ветра переставляла бы всё небо разом.
    check(src.find("vec2  drift = cam.clouds.xy;") != NONE &&
              src.find("cam.wind.xy * cam.wind.z") == NONE,
          "облака сносит накопленный снос, а не «ветер × время»");
    {
        render::Camera c;
        c.setWeather(0.5f, 0.f, 0.f, 0.f, glm::vec2(2.f, 1.f));
        c.driftClouds(0.5f);
        c.driftClouds(0.5f);
        const glm::vec2 before = c.cloudDrift();
        // Ветер сменился — облака плывут дальше от того же места.
        c.setWeather(0.5f, 0.f, 0.f, 0.f, glm::vec2(-6.f, 3.f));
        c.driftClouds(0.25f);
        check(glm::distance(before, glm::vec2(2.f, 1.f)) < 1e-5f &&
                  glm::distance(c.cloudDrift(), glm::vec2(0.5f, 1.75f)) < 1e-5f &&
                  c.toUbo(100.f).clouds == glm::vec4(0.5f, 1.75f, 0.f, 0.f),
              "снос копится по кадрам и при смене ветра не прыгает");
    }

    // ---- 5. Ночью облако тёмное ----
    const double night = shaderConst(src, "CLOUD_NIGHT");
    check(night > 0.0 && night < 0.5 && src.find("mix(CLOUD_NIGHT, 1.0, above)") != NONE,
          "без солнца облако светит меньше половины дневного");

    // ---- 6. Цена: хэшей на пиксель ----
    //
    // Ярус — четыре массы по хэшу и хэш клетки; дальнее поле массы берёт
    // у нижнего яруса. Полог — четыре угла решётки один раз на пиксель и
    // только при ненастье (ветвь по погоде). Замер (polygon --gpubench):
    // третий ярус стоил 2.5 мс на полном экране lavapipe при почти
    // неразличимой картинке.
    usize corners = 0, cellHashes = 0;
    for (usize i = src.find("latticeCorners(", mainAt); i != NONE; i = src.find("latticeCorners(", i + 1))
        ++corners;
    const usize cloudsAt = src.find("float cloudAmt");
    for (usize i = src.find("hash21(", cloudsAt); i != NONE; i = src.find("hash21(", i + 1))
        ++cellHashes;
    // Хэшей мало, но масса дороже прежнего шума по счёту действий:
    // цена неба с облаками — в 1,3–1,6 раза выше (ROADMAP 3.5.7,
    // docs/ARCHITECTURE.md §9.2.1 — таблица gpubench).
    const usize L = (usize)(layers > 0 ? layers : 0);
    const usize fair = masses * massHashes + L * cellHashes;
    const usize overcast = fair + corners * 4;
    std::snprintf(m, sizeof(m), "хэшей облаков на пиксель неба: %zu, при ненастье %zu", fair, overcast);
    check(corners == 1 && cellHashes == 1 && fair <= 6 && overcast <= 10 &&
              src.find("if (cloudAmt > CLOUD_DECK_FROM)") != NONE, m);
}


// ------------------------------------------------------------
// Светила и звёзды — клетки в мировых направлениях.
//
// Солнце, луна и звёзды — ступенчатые, но ступень считается по лучу,
// а не по пикселю экрана: поворот камеры клеток не двигает, а
// разрешение меняет только число пикселей в клетке.
// ------------------------------------------------------------
void testSkyObjectsAreCells() {
    group("небо: светила и звёзды — клетки в направлениях, не на экране");

    const std::string raw = readSource("app/src/main/cpp/shaders/sky.frag");
    check(!raw.empty(), "sky.frag прочитан");
    if (raw.empty()) return;
    const std::string src = stripComments(raw);
    const usize NONE = std::string::npos;

    // ---- 1. Экран нужен только для луча ----
    usize frag = 0;
    for (usize i = src.find("gl_FragCoord"); i != NONE; i = src.find("gl_FragCoord", i + 1)) ++frag;
    check(frag == 1, "gl_FragCoord читается один раз — чтобы найти луч");

    // ---- 2. Круг клетками: решает середина клетки ----
    check(src.find("floor(p) + 0.5") != NONE,
          "клетка светила решает по своей середине — ступенчатый круг, не квадрат");
    check(src.find("bodyCell(frame, SUN_CELL)") != NONE,
          "солнце — в своих клетках");
    // Луна напротив солнца: её плоскость — та же с обратным знаком, оси
    // считаются один раз.
    check(src.find("bodyCell(vec3(-frame.x, frame.y, -frame.z), MOON_CELL)") != NONE,
          "луна — в клетках той же плоскости, развёрнутой к ней");
    check(src.find("float mare") != NONE && src.find("float crater") != NONE,
          "у луны есть рисунок: моря и кратер");

    // ---- 3. Звёзды ----
    check(src.find("dir.xz * (STAR_GRID / s)") != NONE,
          "звёзды — на сетке направлений (стереографическая проекция)");
    check(src.find("STAR_CHANCE * s * s") != NONE,
          "шанс звезды поправлен на размер клетки — звёзд по небу поровну");
    check(src.find("/ fw + 0.5, 0.0, 1.0)") != NONE,
          "край звезды — долей пикселя: точка не мигает 1x1 / 1x2");

    // ---- 4. Облик — в одном месте ----
    //
    // Все числа формы — константы в начале шейдера, до первой функции.
    const usize firstFn = src.find("vec3 toLinear(");
    bool central = firstFn != NONE;
    for (const char* c : { "SUN_CELL", "SUN_RADIUS", "MOON_CELL", "MOON_RADIUS",
                           "STAR_GRID", "STAR_CHANCE", "CLOUD_BASE", "CLOUD_CELL",
                           "CLOUD_LAYERS", "CLOUD_UNDER" }) {
        const usize at = src.find(c);
        if (at == NONE || at > firstFn) {
            std::printf("       %s объявлена не в начале шейдера\n", c);
            central = false;
        }
    }
    check(central, "числа облика неба собраны в начале шейдера");
}

// ------------------------------------------------------------
// Тени существ и вещей.
//
// Проход теней рисовал ландшафт и растения, а мобы, жители и
// предметы на земле стояли на солнце без тени — казалось, что они
// парят. Теперь у воксельных моделей свой конвейер глубины.
// ------------------------------------------------------------
void testCreatureShadows() {
    group("тени: мобы, жители и предметы отбрасывают тень");

    const vk::PipelineDesc d = render::shadowModelDesc(VK_NULL_HANDLE, VK_NULL_HANDLE,
                                                       VK_FORMAT_D32_SFLOAT);
    const vk::PipelineDesc m = render::voxModelPipelineDesc(VK_NULL_HANDLE, VK_NULL_HANDLE,
                                                            VK_FORMAT_D32_SFLOAT);
    check(d.vertName && std::strcmp(d.vertName, "shaders/voxmodel_shadow.vert.spv") == 0 &&
          d.fragName == nullptr && d.depthOnly && d.cullMode == VK_CULL_MODE_FRONT_BIT &&
          d.pushConstantSize == 16 && d.pushConstantStage == VK_SHADER_STAGE_VERTEX_BIT,
          "конвейер глубины: свой вершинный шейдер, без фрагментного, каскад в постоянной");
    // По содержимому, а не по адресу: таблицы форматов — static const
    // в заголовке, и у каждого файла своя копия.
    // Входы тени — начало входов сцены: маску света (последний вход,
    // ROADMAP 3.5.10) тень не читает, буферы те же.
    bool sameLayout = d.bindingCount == m.bindingCount && d.attrCount + 1 == m.attrCount &&
                      d.bindings && d.attrs && m.bindings && m.attrs;
    for (u32 i = 0; sameLayout && i < d.bindingCount; ++i)
        sameLayout = d.bindings[i].stride == m.bindings[i].stride &&
                     d.bindings[i].perInstance == m.bindings[i].perInstance;
    for (u32 i = 0; sameLayout && i < d.attrCount; ++i)
        sameLayout = d.attrs[i].location == m.attrs[i].location &&
                     d.attrs[i].binding == m.attrs[i].binding &&
                     d.attrs[i].format == m.attrs[i].format &&
                     d.attrs[i].offset == m.attrs[i].offset;
    check(sameLayout, "вершины и экземпляры — те же, что в проходе сцены: буферы общие");

    const std::string shader = readSource("app/src/main/cpp/shaders/voxmodel_shadow.vert");
    check(shader.find("cam.shadowMat[") != std::string::npos &&
          shader.find("qrot(iRot, inPos * iScale)") != std::string::npos,
          "шейдер ставит модель так же, как voxmodel.vert, и смотрит глазами солнца");

    const std::string rs = readSource("app/src/main/cpp/src/render/render_system.cpp");
    const std::string el = readSource("app/src/main/cpp/src/render/entity_layer.cpp");
    const usize at = rs.find("void RenderSystem::renderShadows(");
    const usize end = rs.find("\n}", at);
    const std::string body = at == std::string::npos ? std::string() : rs.substr(at, end - at);
    check(body.find("layer_->renderShadow(") != std::string::npos,
          "в каждом каскаде кадр зовёт тени слоя");
    const usize lat = el.find("u32 EntityLayer::renderShadow(");
    const std::string lbody = lat == std::string::npos ? std::string()
                            : el.substr(lat, el.find("\n}", lat) - lat);
    check(lbody.find("mob_.modelRenderer().renderShadow(") != std::string::npos &&
          lbody.find("npc_.modelRenderer().renderShadow(") != std::string::npos &&
          lbody.find("item_.modelRenderer().renderShadow(") != std::string::npos,
          "слой Galdhold рисует в каскад мобов, жителей с игроком и предметы на земле");
    // Экземпляры выгружаются в prepareFrame — до прохода теней, иначе
    // тень рисовалась бы по прошлому кадру.
    const usize up = rs.find("layer_->prepare(ctx, lf);");
    const usize sh = rs.find("renderShadows(ctx, ds);");
    check(up != std::string::npos && sh != std::string::npos && up < sh,
          "экземпляры кадра выгружены раньше, чем рисуются тени");
    check(el.find("mob_.upload(ctx);") != std::string::npos,
          "и слой в prepare действительно выгружает их");
}

void testCreaturesShareTheItemVoxel() {
    group("существа: тот же воксель, что у предметов");

    world::blocks();
    items::items();
    char m[220];
    const f32 VS = render::MODEL_VOXEL;

    // ---- 1. Один воксель на всех ----
    {
        u32 itemsOff = 0, partsOff = 0, parts = 0, markersOff = 0;
        for (u16 id = 1; id < items::ITEM_COUNT; ++id)
            if (items::items().get(id).name && items::itemModel(id).voxelSize != VS) ++itemsOff;
        for (const entity::Rig* r : allRigs())
            for (u8 i = 0; i < r->count; ++i) {
                if (!r->parts[i].visible) continue;
                ++parts;
                if (entity::partModel(*r, i).voxelSize != VS) ++partsOff;
            }
        for (u32 k = 0; k < (u32)entity::Marker::Count; ++k)
            if (entity::markerModel((entity::Marker)k).voxelSize != VS) ++markersOff;
        std::snprintf(m, sizeof(m), "воксель 1/%.0f блока у предметов, у %u частей существ и у меток",
                      (double)(1.f / VS), parts);
        check(itemsOff == 0 && partsOff == 0 && markersOff == 0, m);
        check(parts > 100, "частей много: мобы, все облики жителей и игрок");
    }

    // ---- 2. Части в целых вокселях, углы на решётке ----
    {
        u32 frac = 0, offGrid = 0, dimsOff = 0;
        const char* bad = nullptr;
        for (const entity::Rig* r : allRigs()) {
            glm::vec3 piv[entity::MAX_PARTS];
            for (u8 i = 0; i < r->count; ++i) {
                const entity::Part& p = r->parts[i];
                const glm::vec3 base = (p.parent >= 0) ? piv[p.parent] : glm::vec3(0.f);
                piv[i] = base + p.pivot;
                if (!p.visible) continue;
                const glm::vec3 n = p.size / VS;
                if (!nearInt(n.x) || !nearInt(n.y) || !nearInt(n.z)) { ++frac; if (!bad) bad = "размер"; }
                const glm::vec3 lo = (piv[i] + p.boxOffset - p.size * 0.5f) / VS;
                if (!nearInt(lo.x) || !nearInt(lo.y) || !nearInt(lo.z)) ++offGrid;
                const render::VoxelModel md = entity::partModel(*r, i);
                if (std::fabs((f32)md.sx * VS - p.size.x) > 1e-4f ||
                    std::fabs((f32)md.sy * VS - p.size.y) > 1e-4f ||
                    std::fabs((f32)md.sz * VS - p.size.z) > 1e-4f) ++dimsOff;
            }
        }
        check(frac == 0, "каждая часть — целое число вокселей по каждой оси");
        check(offGrid == 0, "углы коробок в покое лежат на решётке вокселя: тело — одна сетка");
        check(dimsOff == 0, "модель части ровно той величины, что коробка оснастки");
    }

    // ---- 3. Что нарисовано ----
    {
        // Лицо: два глаза, а не один во весь лоб, — между зрачками кожа.
        u32 faces = 0, oneEye = 0, noEye = 0;
        for (const entity::Rig* r : allRigs()) {
            if (r->look.face != entity::Face::Human) continue;
            for (u8 i = 0; i < r->count; ++i) {
                if (r->parts[i].role != entity::PartRole::Head) continue;
                ++faces;
                const render::VoxelModel h = entity::partModel(*r, i);
                if (frontCount(h, r->look.eye) < 2) { ++noEye; continue; }
                // Ряд глаз: ищем ряд с зрачками и считаем отдельные куски.
                bool split = false;
                for (i32 y = 0; y < h.sy && !split; ++y) {
                    i32 runs = 0; bool in = false;
                    for (i32 x = 0; x < h.sx; ++x) {
                        const bool eye = h.at(x, y, h.sz - 1) == (r->look.eye | 0xFFu);
                        if (eye && !in) ++runs;
                        in = eye;
                    }
                    if (runs >= 2) split = true;
                }
                if (!split) ++oneEye;
            }
        }
        std::snprintf(m, sizeof(m), "лиц у двуногих %u: без глаз %u, с одним глазом %u",
                      faces, noEye, oneEye);
        check(faces > 100 && noEye == 0 && oneEye == 0, m);

        // Звери: глаза по обоим бокам головы.
        u32 beasts = 0, blind = 0;
        for (u16 id = 1; id < mobs::MOB_COUNT; ++id) {
            const entity::Rig& r = mobs::rigFor(id);
            if (r.look.face != entity::Face::Beast && r.look.face != entity::Face::Bird) continue;
            for (u8 i = 0; i < r.count; ++i) {
                if (r.parts[i].role != entity::PartRole::Head) continue;
                ++beasts;
                const render::VoxelModel h = entity::partModel(r, i);
                bool left = false, right = false;
                for (i32 y = 0; y < h.sy; ++y)
                    for (i32 z = 0; z < h.sz; ++z) {
                        left  |= h.at(0, y, z) == (r.look.eye | 0xFFu);
                        right |= h.at(h.sx - 1, y, z) == (r.look.eye | 0xFFu);
                    }
                if (!left || !right) ++blind;
            }
        }
        std::snprintf(m, sizeof(m), "у %u зверей и птиц глаза с обеих сторон головы", beasts);
        check(beasts >= 5 && blind == 0, m);

        // Ноги и руки: копыта, сапоги, лапы — внизу голени; кисти — внизу
        // предплечья.
        u32 feet = 0, bare = 0, hands = 0, stumps = 0;
        for (const entity::Rig* r : allRigs())
            for (u8 i = 0; i < r->count; ++i) {
                const entity::Part& p = r->parts[i];
                const bool leg = p.role == entity::PartRole::LowerLegFL ||
                                 p.role == entity::PartRole::LowerLegFR ||
                                 p.role == entity::PartRole::LowerLegBL ||
                                 p.role == entity::PartRole::LowerLegBR;
                const bool arm = p.role == entity::PartRole::LowerArmL ||
                                 p.role == entity::PartRole::LowerArmR;
                if (!(leg && r->look.feet != entity::Feet::Plain) && !(arm && r->look.hands)) continue;
                const render::VoxelModel md = entity::partModel(*r, i);
                const u32 bottom = md.at(md.sx / 2, 0, md.sz / 2);
                if (leg) { ++feet; if (bottom == (p.color | 0xFFu)) ++bare; }
                if (arm) { ++hands; if (bottom != (r->look.hands | 0xFFu)) ++stumps; }
            }
        std::snprintf(m, sizeof(m), "голеней с обувью или копытом %u, босых %u; предплечий с кистью %u, без %u",
                      feet, bare, hands, stumps);
        check(feet > 0 && bare == 0 && hands > 0 && stumps == 0, m);
    }

    // ---- 4. Меши: наружу и замкнуты, и не дороже бюджета ----
    {
        render::NpcRenderer npcR;
        npcR.buildModels();
        render::MobRenderer mobR;
        mobR.buildModels();
        u32 inward = 0, open = 0;
        usize quads = 0, bytes = 0;
        for (const auto* set : { &npcR.models(), &mobR.models() })
            for (const render::VoxelMesh& mesh : set->meshes()) {
                glm::vec3 area{ 0.f };
                for (usize t = 0; t + 2 < mesh.indices.size(); t += 3) {
                    const auto& a = mesh.vertices[mesh.indices[t]];
                    const auto& b = mesh.vertices[mesh.indices[t + 1]];
                    const auto& c = mesh.vertices[mesh.indices[t + 2]];
                    const glm::vec3 n = glm::cross(b.pos - a.pos, c.pos - a.pos);
                    if (glm::dot(n, a.normal) <= 0.f) ++inward;
                    area += n;
                }
                if (glm::length(area) > 1e-4f) ++open;
                quads += mesh.quadCount();
                bytes += mesh.vertices.size() * sizeof(render::VoxelModelVertex) +
                         mesh.indices.size() * sizeof(u32);
            }
        const usize meshes = npcR.models().meshes().size() + mobR.models().meshes().size();
        std::snprintf(m, sizeof(m), "мешей %zu, квадов %zu, %.1f МБ на видеокарте; вывернутых граней %u",
                      meshes, quads, (double)bytes / (1024.0 * 1024.0), inward);
        check(inward == 0 && open == 0, m);
        check(bytes < 16u * 1024u * 1024u, "все облики всех существ — меньше 16 МБ");

        // Одно существо в кадре — не дороже тысячи квадов: деревня из
        // десятка жителей не должна стоить больше, чем лес за ней.
        usize worst = 0;
        const char* worstName = "";
        auto cost = [&](const render::CreatureModels& set, const entity::Rig& r, const char* name) {
            usize q = 0;
            u8 k = 0;
            for (u8 i = 0; i < r.count; ++i) {
                if (!r.parts[i].visible) continue;
                const u32 id = set.partMesh(r, k++);
                if (id != render::CreatureModels::NONE) q += set.meshes()[id].quadCount();
            }
            if (q > worst) { worst = q; worstName = name; }
        };
        for (u16 id = 1; id < mobs::MOB_COUNT; ++id)
            cost(mobR.models(), mobs::rigFor(id), mobs::mobRegistry().get(id).name);
        for (u16 id = 1; id < npc::NPC_COUNT; ++id)
            for (u8 v = 0; v < npc::NPC_VARIANTS; ++v)
                cost(npcR.models(), npc::rigForVariant(id, v), npc::npcRegistry().get(id).name);
        cost(npcR.models(), player::rig(), "Player");
        std::snprintf(m, sizeof(m), "самое дорогое существо — %s, %zu квадов", worstName, worst);
        check(worst > 0 && worst <= 1000, m);
    }
}

/// Нижняя точка всех экземпляров кадра в мире — по вершинам мешей.
f32 lowestPoint(const render::ModelInstances& frame,
                const std::vector<render::VoxelMesh>& meshes,
                u32 skipA = render::CreatureModels::NONE,
                u32 skipB = render::CreatureModels::NONE,
                u32 skipC = render::CreatureModels::NONE) {
    f32 low = 1e9f;
    for (const auto& [mesh, inst] : frame) {
        if (mesh >= meshes.size() || mesh == skipA || mesh == skipB || mesh == skipC)
            continue;
        const glm::quat q(inst.rot.w, inst.rot.x, inst.rot.y, inst.rot.z);
        for (const auto& v : meshes[mesh].vertices)
            low = std::min(low, (inst.pos + q * (v.pos * inst.scale)).y);
    }
    return low;
}

void testCreaturesReachTheFrame() {
    group("существа: в кадр уходят воксельные модели");

    world::blocks();
    items::items();
    jobs::gJobs.start(2);
    char m[220];

    world::ChunkManager wd(0x7E5E1ull, 2);
    i32 F = 0;
    const bool ok = flatArena(wd, F);
    check(ok, "площадка построена");
    if (!ok) { jobs::gJobs.stop(); return; }

    ecs::Registry reg;

    // ---- Моб: по экземпляру на видимую часть, вспышка доходит ----
    {
        const ecs::Entity sheep = mobs::spawnMob(wd, reg, mobs::MOB_SHEEP,
                                                 glm::vec3(2.5f, (f32)F, 2.5f));
        check(sheep.valid(), "овца поставлена");
        render::MobRenderer mr;
        mr.buildModels();
        mr.rebuild(reg, 0.f);
        const entity::Rig& rig = mobs::rigFor(mobs::MOB_SHEEP);
        u32 visible = 0;
        for (u8 i = 0; i < rig.count; ++i) visible += rig.parts[i].visible ? 1u : 0u;
        std::snprintf(m, sizeof(m), "частей овцы %u, моделей в кадре %zu", visible, mr.frame().size());
        check(mr.frame().size() == visible, m);
        bool meshesOk = true;
        for (const auto& [mesh, inst] : mr.frame())
            meshesOk &= mesh < mr.models().meshes().size() && inst.flash == 0.f;
        check(meshesOk, "каждая — меш из таблицы моделей, без вспышки");

        // Копыта на земле. Модель части стоит на своём Y = 0, а
        // оснастка знает середину коробки: забудь опустить экземпляр
        // на полвысоты — и овца висит над травой на полноги.
        const f32 low = lowestPoint(mr.frame(), mr.models().meshes());
        const f32 foot = reg.get<ecs::Transform>(sheep)->position.y;
        std::snprintf(m, sizeof(m), "нижняя точка овцы %.3f, земля под ней %.3f",
                      (double)low, (double)foot);
        check(std::fabs(low - foot) <= render::MODEL_VOXEL, m);

        if (auto* ai = reg.get<mobs::MobAI>(sheep)) ai->damageFlash = 0.125f;
        mr.rebuild(reg, 0.f);
        bool flashed = !mr.frame().empty();
        for (const auto& [mesh, inst] : mr.frame()) flashed &= std::fabs(inst.flash - 0.5f) < 1e-4f;
        check(flashed, "удар — и все части вспыхивают вполсилы на половине срока вспышки");
        reg.destroy(sheep);
    }

    // ---- Враждебные двуногие — с оружием в руке ----
    //
    // Бандит, скелет и страж замахивались пустыми руками: у мобов не
    // было оружия вовсе. Теперь вид знает своё (MobDef::weaponId), и
    // модель предмета стоит у кисти, у великана — крупнее.
    {
        const u16 armed[] = { mobs::MOB_SKELETON, mobs::MOB_GOBLIN, mobs::MOB_BANDIT,
                              mobs::MOB_WITCH, mobs::MOB_BOSS_WARDEN, mobs::MOB_BOSS_HOLLOW };
        render::MobRenderer mr;
        mr.buildModels();
        bool known = true;
        for (u16 id : armed)
            known &= mobs::mobRegistry().get(id).weaponId != 0 &&
                     mr.weaponMesh(id) != render::CreatureModels::NONE;
        check(known, "у каждого вооружённого двуногого есть своё оружие и его модель");
        check(mr.weaponMesh(mobs::MOB_WOLF) == render::CreatureModels::NONE &&
              mr.weaponMesh(mobs::MOB_SHEEP) == render::CreatureModels::NONE,
              "у зверя оружия нет");

        const ecs::Entity sk = mobs::spawnMob(wd, reg, mobs::MOB_SKELETON,
                                              glm::vec3(2.5f, (f32)F, 2.5f));
        check(sk.valid(), "скелет поставлен");
        mr.rebuild(reg, 0.f);
        const entity::Rig& rig = mobs::rigFor(mobs::MOB_SKELETON);
        u32 visible = 0;
        for (u8 i = 0; i < rig.count; ++i) visible += rig.parts[i].visible ? 1u : 0u;
        u32 held = 0;
        for (const auto& [mesh, inst] : mr.frame())
            held += mesh == mr.weaponMesh(mobs::MOB_SKELETON) ? 1u : 0u;
        std::snprintf(m, sizeof(m), "у скелета %u частей и оружие: в кадре %zu моделей, оружия %u",
                      visible, mr.frame().size(), held);
        check(held == 1 && mr.frame().size() == visible + 1, m);
        reg.destroy(sk);
        check(render::MobRenderer::heldScale(mobs::mobRegistry().get(mobs::MOB_BOSS_WARDEN).bodyHeight) > 1.5f &&
              render::MobRenderer::heldScale(mobs::mobRegistry().get(mobs::MOB_BANDIT).bodyHeight) == 1.f,
              "секира стража крупнее меча разбойника — по росту");
    }

    // ---- Жители: меч стражника у кисти, метки над старостой и торговцем ----
    {
        const ecs::Entity guard = npc::spawnNpc(wd, reg, npc::NPC_GUARD,
                                                glm::vec3(2.5f, (f32)F, 2.5f), 0x60A2Dull);
        const ecs::Entity plain = npc::spawnNpc(wd, reg, npc::NPC_VILLAGER,
                                                glm::vec3(6.5f, (f32)F, 2.5f), 0x9111Aull);
        const ecs::Entity elder = npc::spawnNpc(wd, reg, npc::NPC_QUEST_GIVER,
                                                glm::vec3(10.5f, (f32)F, 2.5f), 0xE1DE7ull);
        const ecs::Entity trader = npc::spawnNpc(wd, reg, npc::NPC_TRADER,
                                                 glm::vec3(14.5f, (f32)F, 2.5f), 0x7AADEull);
        check(guard.valid() && plain.valid() && elder.valid() && trader.valid(),
              "стражник, селянин, староста и торговец поставлены");

        render::NpcRenderer nr;
        nr.buildModels();
        nr.rebuild(reg, 0.f, false);

        const u16 swordItem = items::items().itemForWeapon(
            npc::npcRegistry().get(npc::NPC_GUARD).weaponId);
        const u32 swordMesh = nr.heldMesh(swordItem);
        check(swordItem != items::ITEM_NONE && swordMesh != render::CreatureModels::NONE,
              "у оружия стражника есть предмет, а у предмета — модель в руке");

        // Где кисть стражника в этом кадре.
        const auto* tf = reg.get<ecs::Transform>(guard);
        const auto* fc = reg.get<ecs::Facing>(guard);
        const auto* look = reg.get<ecs::Appearance>(guard);
        const entity::Rig& gr = npc::rigFor(npc::NPC_GUARD, look ? look->seed : 0u);
        entity::Pose pose;
        anim::AnimState st;
        anim::poseFor(gr, pose, st);
        const entity::Grip grip = entity::resolveGrip(gr, pose, tf->position, fc ? fc->yaw : 0.f);

        u32 swords = 0;
        f32 gripErr = 1e9f;
        for (const auto& [mesh, inst] : nr.frame()) {
            if (mesh != swordMesh) continue;
            ++swords;
            const glm::quat q(inst.rot.w, inst.rot.x, inst.rot.y, inst.rot.z);
            const glm::vec3 handle = inst.pos + q * render::gripPoint(items::itemModel(swordItem));
            gripErr = std::min(gripErr, glm::length(handle - grip.pos));
        }
        std::snprintf(m, sizeof(m), "мечей в кадре %u, рукоять от кисти в %.4f блока", swords, (double)gripErr);
        check(swords == 1, m);
        check(gripErr < 1e-3f, "меч в руке — у кисти, а не где-то рядом");

        u32 quest = 0, coin = 0;
        for (const auto& [mesh, inst] : nr.frame()) {
            quest += mesh == nr.markerMesh(entity::Marker::Quest);
            coin  += mesh == nr.markerMesh(entity::Marker::Trade);
        }
        check(quest == 1, "над старостой — воксельный «!»");
        check(coin == 1, "над торговцем — воксельная монета");

        // Ступни жителей — на земле (меч и метки не в счёт).
        const f32 low = lowestPoint(nr.frame(), nr.models().meshes(), swordMesh,
                                    nr.markerMesh(entity::Marker::Quest),
                                    nr.markerMesh(entity::Marker::Trade));
        std::snprintf(m, sizeof(m), "нижняя точка жителей %.3f, земля %.3f",
                      (double)low, (double)tf->position.y);
        check(std::fabs(low - tf->position.y) <= render::MODEL_VOXEL, m);

        // Игрок: в руке то, что надето, — только когда его видно.
        // Начинает он с пустыми руками — меч надеваем сами.
        player::Player pl;
        pl.init(reg, glm::vec3(18.5f, (f32)F, 6.5f));
        reg.get<combat::EquippedWeapon>(pl.entity())->weaponId = combat::WEAPON_IRON_SWORD;
        nr.rebuild(reg, 0.f, true);
        u32 withPlayer = 0;
        for (const auto& [mesh, inst] : nr.frame()) withPlayer += mesh == swordMesh;
        nr.rebuild(reg, 0.f, false);
        u32 without = 0;
        for (const auto& [mesh, inst] : nr.frame()) without += mesh == swordMesh;
        std::snprintf(m, sizeof(m), "мечей в кадре: с игроком %u, без него %u", withPlayer, without);
        check(withPlayer == without + 1, m);
    }

    jobs::gJobs.stop();
}

void testFlyingThingsAreModels() {
    group("снаряды и печать вихря: то, что летит и лежит, — воксельные модели");

    world::blocks();
    items::items();

    auto shot = [](u16 weapon, bool spell, u16 item) {
        combat::Projectile p{};
        p.weaponId = weapon;
        p.isSpell  = spell;
        p.itemId   = item;
        p.velocity = glm::vec3(3.f, 1.f, 5.f);
        p.lifeRemaining = 1.3f;
        return p;
    };
    const u16 knife = items::items().itemForWeapon(combat::WEAPON_THROWING_KNIFE);
    check(render::projectileMesh(shot(combat::WEAPON_HUNTING_BOW, false, 0)) == render::PROJ_MESH_ARROW,
          "из лука летит стрела");
    check(render::projectileMesh(shot(combat::WEAPON_HEAVY_CROSSBOW, false, 0)) == render::PROJ_MESH_BOLT,
          "из арбалета — болт");
    check(knife != items::ITEM_NONE &&
          render::projectileMesh(shot(combat::WEAPON_THROWING_KNIFE, false, 0)) ==
              render::PROJ_MESH_ITEMS + knife,
          "метательный нож летит своей моделью");
    check(render::projectileMesh(shot(0, false, items::ITEM_IRON_DART)) ==
              render::PROJ_MESH_ITEMS + items::ITEM_IRON_DART,
          "дротик — своей");
    check(render::projectileMesh(shot(combat::WEAPON_FIRE_STAFF, true, 0)) == render::PROJ_MESH_NONE,
          "а заклинание по-прежнему светится");

    // Середина модели — в точке снаряда, нос — по скорости.
    {
        const combat::Projectile a = shot(combat::WEAPON_HUNTING_BOW, false, 0);
        const render::VoxelModel am = items::arrowModel(false);
        const f32 h = (f32)am.sy * am.voxelSize;
        glm::vec3 pos; glm::vec4 rot;
        const glm::vec3 at{ 10.f, 40.f, -3.f };
        render::projectilePose(a, at, render::PROJ_MESH_ARROW, h, pos, rot);
        const glm::vec3 mid = pos + orient::qrot(rot, glm::vec3(0.f, h * 0.5f, 0.f));
        const glm::vec3 nose = orient::qrot(rot, glm::vec3(0.f, 0.f, 1.f));
        check(glm::length(mid - at) < 1e-4f, "стрела стоит серединой в точке снаряда");
        check(glm::dot(nose, glm::normalize(a.velocity)) > 0.999f, "и смотрит остриём по полёту");
    }

    const f32 VS = render::MODEL_VOXEL;
    check(items::arrowModel(false).voxelSize == VS && items::arrowModel(true).voxelSize == VS &&
          items::gustSealPadModel().voxelSize == VS,
          "стрела, болт и печать — того же вокселя, что предметы");
    {
        const render::VoxelModel pad = items::gustSealPadModel();
        const items::GustSeal tr{};
        check(std::fabs((f32)pad.sx * VS - tr.radius * 2.f) <= VS &&
              std::fabs((f32)pad.sy * VS - items::GUST_SEAL_H) <= VS,
              "диск печати ровно того размера, в котором она подбрасывает");
    }

    // Брошенная печать доходит до кадра моделью.
    {
        ecs::Registry reg;
        const ecs::Entity e = reg.create();
        ecs::Transform tf; tf.position = glm::vec3(3.5f, 40.f, 3.5f);
        reg.add(e, tf);
        reg.add(e, items::GustSeal{});
        render::ItemRenderer ir;
        ir.rebuild(reg);
        u32 pads = 0;
        for (const auto& [mesh, inst] : ir.frame()) pads += mesh == render::ItemRenderer::PAD_MODEL;
        check(pads == 1, "брошенная печать в кадре — моделью диска");
    }
}

void testCreatureFlashReachesTheShader() {
    group("существа: вспышка урона доходит до цвета");
    const std::string vs = readSource("app/src/main/cpp/shaders/voxmodel.vert");
    check(!vs.empty(), "шейдер моделей прочитан");
    check(vs.find("in float iFlash") != std::string::npos, "вспышка — вход экземпляра");
    // Всё присваивание цвета целиком, без пробелов: вход, объявленный
    // и не прочитанный, вспышки не даёт — а объявление и красная
    // константа в тексте остаются и без него.
    std::string expr;
    const usize at = vs.find("vColor    =");
    if (at != std::string::npos) {
        const usize end = vs.find(';', at);
        for (usize i = vs.find('=', at) + 1; i < end && i < vs.size(); ++i)
            if (vs[i] != ' ' && vs[i] != '\n') expr += vs[i];
    }
    check(expr == "mix(inColor*iTint,vec4(1.0,40.0/255.0,40.0/255.0,1.0),"
                  "clamp(iFlash,0.0,1.0))",
          "и ведёт цвет к (255, 40, 40) долей вспышки, как вела коробка");
    if (expr.find("iFlash") == std::string::npos)
        std::printf("       цвет считается как: %s\n", expr.c_str());
}

// ------------------------------------------------------------
// Обводка существа под прицелом (решение автора 13 октября 2026):
// «вывернутая оболочка» — копии экземпляров цели, раздутые по нормали,
// задними гранями ровным цветом поверх глубины модели. Кадром на
// lavapipe её не снять без мира с жителем под прицелом — проверяется,
// что каждое звено на месте и стоит в нужном порядке.
// ------------------------------------------------------------
void testCreatureOutline() {
    group("обводка: существо под прицелом — по силуэту, цвет по тому, кто он");
    constexpr usize NONE = std::string::npos;

    // Шейдер движка: раздувает по нормали на пиксели экрана, цвет —
    // множитель копии экземпляра; своих цветов игры в нём нет (Р1).
    const std::string vs = readSource("app/src/main/cpp/shaders/voxmodel_outline.vert");
    check(!vs.empty() && vs.find("in vec3 inNormal") != NONE && vs.find("in vec4 iTint") != NONE &&
          vs.find("OUTLINE_PX") != NONE && vs.find("cam.screenSize") != NONE &&
          vs.find("vColor = vec4(iTint.rgb, 1.0);") != NONE,
          "оболочка раздвигается по нормали на пиксели экрана, цвет — множитель экземпляра");
    check(vs.find("242.0") == NONE && vs.find("iFlash") == NONE,
          "цветов игры и меток вида в шейдере движка нет");
    const std::string vh = readSource("app/src/main/cpp/src/render/voxel_model_renderer.h");
    check(vh.find("OutlineKind") == NONE && vh.find("void markOutline(usize from, u32 rgba);") != NONE,
          "движок обводит цветом, а кого и каким — решает игра");

    // Кого каким цветом: житель — ровно цветом акцента интерфейса.
    using OK = render::OutlineKind;
    const u32 friendC = render::outlineColor(OK::Friend), enemyC = render::outlineColor(OK::Enemy),
              neutralC = render::outlineColor(OK::Neutral);
    check(friendC == ui::theme::Accent && enemyC != friendC && neutralC != friendC &&
          neutralC != enemyC && (friendC & 0xFFu) == 0xFFu && (enemyC & 0xFFu) == 0xFFu &&
          (neutralC & 0xFFu) == 0xFFu,
          "житель — цветом акцента, враг и прочие — своими, все непрозрачные");

    // Конвейер: задние грани и запись глубины — небо, что рисуется
    // после существ, не закрашивает контур на пустом небе.
    const usize od = vh.find("voxOutlinePipelineDesc(");
    const std::string desc = od == NONE ? std::string() : vh.substr(od, vh.find("\n}\n", od) - od);
    check(desc.find("VK_CULL_MODE_FRONT_BIT") != NONE && desc.find("depthWrite = true") != NONE &&
          desc.find("voxmodel_outline.vert.spv") != NONE,
          "оболочка — задними гранями и пишет глубину: небо её не стирает");
    const std::string rs = readSource("app/src/main/cpp/src/render/render_system.cpp");
    const usize ents = rs.find("layer_->renderOpaque(ctx, ds, fr)"), sky = rs.find("skybox_.render(ctx, ds)");
    check(ents != NONE && sky != NONE && ents < sky,
          "небо — после существ: потому обводке и нужна глубина");

    // Порядок: обводка — после моделей существ (их глубина прячет
    // задние грани), конвейеры — в пересборке под MSAA, и только у
    // тех, кого обводят.
    const std::string el = readSource("app/src/main/cpp/src/render/entity_layer.cpp");
    const usize npcAt = el.find("npc_.render(ctx, ds);"), mobAt = el.find("mob_.render(ctx, ds, frustum);");
    const usize npcOl = el.find("npc_.renderOutline(ctx, ds);"), mobOl = el.find("mob_.renderOutline(ctx, ds);");
    check(npcAt != NONE && mobAt != NONE && npcOl != NONE && mobOl != NONE &&
          npcOl > npcAt && npcOl > mobAt && mobOl > npcAt && mobOl > mobAt,
          "обводка рисуется после моделей жителей и тварей");
    check(el.find("&mob_.modelRenderer().outlinePipeline()") != NONE &&
          el.find("&npc_.modelRenderer().outlinePipeline()") != NONE,
          "конвейеры обводки пересобираются вместе с проходом сцены");
    const std::string nr = readSource("app/src/main/cpp/src/render/npc_renderer.cpp");
    const std::string mr = readSource("app/src/main/cpp/src/render/mob_renderer.cpp");
    const std::string ir = readSource("app/src/main/cpp/src/render/item_renderer.cpp");
    check(nr.find("models_.init(ctx, mgr, descLayout, /*outline=*/true)") != NONE &&
          mr.find("models_.init(ctx, mgr, descLayout, /*outline=*/true)") != NONE &&
          ir.find("/*outline=*/true") == NONE,
          "конвейер обводки собирают только жители и твари");
    // В тень обводка не идёт: тень — по обычным вызовам.
    const std::string vc = readSource("app/src/main/cpp/src/render/voxel_model_renderer.cpp");
    const usize sh = vc.find("::renderShadow(");
    const std::string shadow = sh == NONE ? std::string() : vc.substr(sh, vc.find("\n}\n", sh) - sh);
    check(!shadow.empty() && shadow.find("outlineDraws_") == NONE,
          "в карту теней обводка не попадает");

    // Кого обводить: житель — свой, враг — враг, прочее — нейтральное;
    // только если существо на луче первым (за кустом цель — куст), и
    // тогда рамки у блока за ним нет.
    const std::string mc = readSource("app/src/main/cpp/src/main.cpp");
    check(mc.find("registry.get<npc::NpcTag>(look.entity) ? render::OutlineKind::Friend") != NONE &&
          mc.find("registry.get<ecs::EnemyTag>(look.entity) ? render::OutlineKind::Enemy") != NONE &&
          mc.find(": render::OutlineKind::Neutral;") != NONE,
          "житель — свой, враг — враг, прочие — нейтральные");
    check(mc.find("(!hit.hit || look.entityDist < hit.distance)") != NONE &&
          mc.find("if (beingFirst && aimFrame)") != NONE &&
          mc.find("beingFirst ? physics::RayHit{} : hit") != NONE,
          "обводится существо, первое на луче, и рамки у блока за ним нет");
}

// ------------------------------------------------------------
// Слой проверки Vulkan на компьютере игрока — только по просьбе
// (WINDOWS_PRODUCT_AUDIT.md, Н7). Выбор — движковая
// vk::wantValidation (проверка движка testValidationOnRequest); здесь —
// что игра на компьютере ставит «по просьбе», а прогон без окна —
// нет: на нём стоит проверка «0 ошибок слоя».
// ------------------------------------------------------------
void testDesktopValidationOnRequest() {
    group("vk: игра на компьютере просит слой проверки только по переменной");
    const std::string m = readSource("app/src/main/cpp/src/main.cpp");
    const usize at = m.find("vk.setValidation(services_.desktop() ? vk::Validation::OnRequest");
    check(at != std::string::npos, "на компьютере — Validation::OnRequest");
    check(at != std::string::npos && at < m.find("if (!vk.init(w))", at),
          "и до создания контекста");
    check(m.find("Validation::IfPresent") != std::string::npos,
          "телефон и прогон без окна — как прежде");
}

// ------------------------------------------------------------
// Окно перенесли на монитор с другим масштабом (WINDOWS_PRODUCT_AUDIT.md,
// Н13): плотность читалась один раз при создании окна, и интерфейс
// оставался прежнего размера. Теперь её перечитывает каждое изменение
// окна — SDL шлёт его и на смену масштаба.
// ------------------------------------------------------------
void testDensityFollowsMonitor() {
    group("компьютер: другой масштаб монитора — интерфейс перечитывает плотность");
    const std::string m = readSource("app/src/main/cpp/src/main.cpp");
    const usize at = m.find("void onWindowResized() override {");
    const std::string body = at != std::string::npos ? m.substr(at, 2200) : "";
    check(body.find("services_.densityDpi()") != std::string::npos &&
              body.find("ui->setDensityDpi(dpi)") != std::string::npos,
          "onWindowResized перечитывает плотность экрана");
}

// ------------------------------------------------------------
// Потеря устройства Vulkan (WINDOWS_PRODUCT_AUDIT.md, Н14). Само
// восстановление гоняет шаг hostcheck «Потеря устройства Vulkan»
// (прогон игры без окна, --lose-device-at); здесь — что его не обойти:
// контекст ловит потерю на каждом пути кадра, а кадр игры начинается с
// восстановления.
// ------------------------------------------------------------
void testDeviceLossIsHandled() {
    group("vk: потеря устройства — поймана на каждом пути кадра и чинится сборкой заново");
    const std::string c = readSource("app/src/main/cpp/src/vk/vk_context.cpp");
    for (const char* where : { "\"забор кадра\"", "\"взятие картинки\"", "\"забор картинки\"",
                               "\"отправка кадра\"", "\"показ\"" }) {
        char msg[128];
        std::snprintf(msg, sizeof(msg), "контекст ловит потерю: %s", where);
        check(c.find(where) != std::string::npos, msg);
    }
    const usize bf = c.find("bool Context::beginFrame() {");
    check(bf != std::string::npos &&
              c.find("if (deviceLost_) return false;", bf) < c.find("vkAcquireNextImageKHR", bf),
          "на потерянном устройстве кадр не начинается");
    const usize rs = c.find("void Context::onResize() {");
    check(rs != std::string::npos && c.find("if (deviceLost_) return;", rs) < c.find("destroySwapchain", rs),
          "и цепочка не пересоздаётся каждый кадр");

    const std::string m = readSource("app/src/main/cpp/src/main.cpp");
    // Сообщение окна пересобирает цепочку, только если окно и правда
    // стало другим (vk::Context::onWindowChanged, testSwapchainFitsSurface):
    // Android шлёт его и тому же окну.
    {
        const usize ow = m.find("void onWindowResized() override {");
        const std::string body = ow != std::string::npos ? m.substr(ow, 1400) : "";
        check(body.find("vk.onWindowChanged(") != std::string::npos &&
                  body.find("vk.onResize()") == std::string::npos,
              "сообщение окна — onWindowChanged, а не пересборка всегда");
    }
    const usize fr = m.find("void frame() override {");
    check(fr != std::string::npos &&
              m.find("if (vk.deviceLost()) { recoverFromDeviceLoss(); return; }", fr) <
                  m.find("bootFrame()", fr),
          "кадр игры начинается с восстановления");
    const usize rc = m.find("void recoverFromDeviceLoss() {");
    const std::string body = rc != std::string::npos ? m.substr(rc, 900) : "";
    check(body.find("shutdownAll();") != std::string::npos &&
              body.find("onWindowInit();") != std::string::npos &&
              body.find("Start_DeviceLost") != std::string::npos,
          "восстановление — мир в слот, всё заново; MAX_DEVICE_LOSSES-я — слова игроку");
    check(m.find("if (preview && !vk.deviceLost()) renderWorldPreview();") != std::string::npos,
          "на потерянном устройстве превью мира не снимается");

    // Крюк проверки (--lose-device-at) — только в сборке без окна для
    // hostcheck: в выпуске скрытых отладочных входов нет (план защиты,
    // шаг 2.6). Ни APK, ни программа Windows с окном его не получают.
    const std::string dk = readSource("tools/desktop/CMakeLists.txt");
    const usize sdlIf = dk.find("if(VOXEL_DESKTOP_SDL)\n    target_link_libraries(voxel_engine PUBLIC SDL3::SDL3-static)");
    const usize elseAt = sdlIf != std::string::npos ? dk.find("else()", sdlIf) : std::string::npos;
    const usize hook = dk.find("target_compile_definitions(voxel_engine PUBLIC VOXEL_NO_SDL VOXEL_TEST_HOOKS)");
    const usize endIf = elseAt != std::string::npos ? dk.find("endif()", elseAt) : std::string::npos;
    usize defs = 0;
    for (usize at = dk.find("VOXEL_TEST_HOOKS)"); at != std::string::npos; at = dk.find("VOXEL_TEST_HOOKS)", at + 1))
        ++defs;
    check(hook != std::string::npos && elseAt < hook && hook < endIf && defs == 1,
          "VOXEL_TEST_HOOKS — только в ветке без SDL (сборка для проверок)");
    check(readSource("app/src/main/cpp/CMakeLists.txt").find("VOXEL_TEST_HOOKS") == std::string::npos &&
              readSource("polygon/CMakeLists.txt").find("VOXEL_TEST_HOOKS") == std::string::npos,
          "в APK игры и полигона крюков проверки нет");
}

// ------------------------------------------------------------
// Вторая копия игры на компьютере (WINDOWS_PRODUCT_AUDIT.md, Н15):
// окна не открывает, а говорит словами на языке игрока и выходит.
// ------------------------------------------------------------
void testSecondCopySaysSo() {
    group("компьютер: вторая копия игры — словами, без окна");
    const std::string m = readSource("app/src/main/cpp/src/main.cpp");
    check(m.find("platform.init(\"Galdhold\", 1280, 720, \"\", \"Galdhold\", INSTANCE_LOCK)") !=
              std::string::npos,
          "игра на компьютере просит замок одной копии");
    const usize at = m.find("if (platform.alreadyRunning()) {");
    const std::string body = at != std::string::npos ? m.substr(at, 900) : "";
    check(body.find("Start_AlreadyRunning") != std::string::npos &&
              body.find("setLanguage") != std::string::npos &&
              body.find("crash::init(\"Galdhold\", nullptr") != std::string::npos,
          "вторая копия говорит на языке игрока и не трогает журнал первой");
}

// ------------------------------------------------------------
// Журнал в буфер обмена при уходе — только на телефоне: там это способ
// достать файл из каталога данных. На компьютере сворачивание — каждый
// Alt+Tab, и журнал затирал бы игроку буфер (WINDOWS_PRODUCT_AUDIT.md,
// Р17); там файл на виду, а в буфер его кладёт кнопка окна отладки.
// ------------------------------------------------------------
void testLogClipboardOnlyOnPhone() {
    group("журнал: в буфер обмена при уходе — только на телефоне");
    const std::string m = readSource("app/src/main/cpp/src/main.cpp");
    const usize at = m.find("void leaveWindow(bool deferSave = false) {");
    const std::string body = at != std::string::npos ? m.substr(at, 3200) : "";
    const usize copy = body.find("platform::copyFileToClipboard(services_, crash::logPath())");
    const usize guard = body.find("crash::enabled() && !services_.desktop()");
    check(copy != std::string::npos && guard != std::string::npos && guard < copy,
          "уход из окна на компьютере буфер обмена не трогает");
    check(m.find("ui->onCopyLogs = [this]() { copyLogsToClipboard(); };") != std::string::npos,
          "кнопка окна отладки кладёт журнал в буфер на любой платформе");
}

// ------------------------------------------------------------
// «Полная детальность до» (поручение автора 14 октября 2026): где
// кончается полная модель растений и камней — ползунком, с первого
// запуска дальше прежних 22 м; «Детализация объектов» — множитель поверх.
// ------------------------------------------------------------
void testLodDistanceSetting() {
    group("графика: «Полная детальность до» — ползунок, с первого запуска дальше");

    const config::GraphicsSettings def{};
    check(def.lodDistance == config::LOD_DISTANCE_DEFAULT &&
          config::LOD_DISTANCE_DEFAULT > config::LOD_DISTANCE_BASE,
          "с первого запуска полная детальность дальше прежней");
    check(def.isValid(), "умолчания проходят проверку");

    using config::VegetationQuality; using config::ObjectDetail;
    const f32 base = render::floraQuality(VegetationQuality::High, ObjectDetail::High,
                                          config::LOD_DISTANCE_BASE).lodScale;
    check(std::fabs(base - 1.f) < 1e-6f, "при прежнем расстоянии ступени стоят, где стояли");
    const f32 far = render::floraQuality(VegetationQuality::High, ObjectDetail::High,
                                         config::LOD_DISTANCE_DEFAULT).lodScale;
    check(std::fabs(far - (f32)config::LOD_DISTANCE_DEFAULT / (f32)config::LOD_DISTANCE_BASE) < 1e-5f,
          "ползунок отодвигает ступени пропорционально");
    // «Низко» — прежняя близкая дальность при любом дальнем ползунке:
    // её ставит и ступень лестницы автонастройки, и страж 30 кадров (Р15)
    // снимает цену растений вдали, как до ползунка.
    const f32 lowOld = render::floraQuality(VegetationQuality::High, ObjectDetail::Low,
                                            config::LOD_DISTANCE_BASE).lodScale;
    bool lowCapped = std::fabs(lowOld - 0.5f) < 1e-6f;
    for (i32 d = config::LOD_DISTANCE_BASE; d <= config::LOD_DISTANCE_MAX; d += config::LOD_DISTANCE_STEP)
        lowCapped = lowCapped && render::floraQuality(VegetationQuality::High, ObjectDetail::Low, d)
                                     .lodScale <= lowOld + 1e-6f;
    check(lowCapped, "«Низко» при дальнем ползунке — не дальше прежнего «Низко»");
    const f32 lowNear = render::floraQuality(VegetationQuality::High, ObjectDetail::Low,
                                             config::LOD_DISTANCE_MIN).lodScale;
    check(std::fabs(lowNear - 0.5f * (f32)config::LOD_DISTANCE_MIN / (f32)config::LOD_DISTANCE_BASE) < 1e-6f,
          "ближний ползунок «Низко» не отодвигает");
    {
        // Лестница автонастройки доходит до «Низко» и при 128 м.
        config::GraphicsSettings chosen;
        chosen.lodDistance = config::LOD_DISTANCE_MAX;
        const auto ladder = config::tuneLadder(chosen);
        const config::GraphicsSettings bottom = config::tuned(chosen, ladder, (u32)ladder.size());
        const f32 sc = render::floraQuality(bottom.vegetation, bottom.objectDetailNow(),
                                            bottom.lodDistance).lodScale;
        check(bottom.lodDistance == config::LOD_DISTANCE_MAX && sc <= 0.5f + 1e-6f,
              "на дне лестницы ползунок цел, а растения вдали — как прежнее «Низко»");
    }
    check(render::floraQuality(VegetationQuality::High, ObjectDetail::Full,
                               config::LOD_DISTANCE_MIN).lodScale == render::FloraQuality::LOD_OFF,
          "без упрощения вдали ползунок не возвращает ступеней");

    {
        // Пресет и правка параметра пресета ползунок не трогают.
        config::GraphicsSettings p;
        p.lodDistance = 96;
        bool kept = true;
        for (const config::QualityLevel lv : { config::QualityLevel::Low, config::QualityLevel::Medium,
                                               config::QualityLevel::High }) {
            config::applyQualityLevel(p, lv);
            kept = kept && p.lodDistance == 96;
        }
        config::markCustom(p);
        kept = kept && p.lodDistance == 96;
        check(kept, "пресеты и «Своё» ползунок не меняют — выбор игрока остаётся");
    }

    config::GraphicsSettings g;
    g.lodDistance = 1000; g.clamp();
    const bool hi = g.lodDistance == config::LOD_DISTANCE_MAX;
    g.lodDistance = 3; g.clamp();
    const bool lo = g.lodDistance == config::LOD_DISTANCE_MIN;
    g.lodDistance = 49; g.clamp();
    check(hi && lo && g.lodDistance % config::LOD_DISTANCE_STEP == 0 && g.isValid(),
          "из файла — в пределах и по сетке шага");

    config::Settings st;
    st.graphics.lodDistance = 72;
    const std::string path = "build/hostcheck/settings_lod.cfg";
    check(st.save(path), "настройки записаны");
    config::Settings back;
    back.load(path);
    check(back.graphics.lodDistance == 72, "расстояние пережило перезапуск");
    std::remove(path.c_str());

    const std::string rs = readSource("app/src/main/cpp/src/render/render_system.cpp");
    check(rs.find("g.objectDetailNow(), g.lodDistance") != std::string::npos,
          "кадр берёт ступени по ползунку");
}

// ------------------------------------------------------------
// Рамка цели — опцией (3.3.5, постановка автора: «визуальное
// обозначение блока или сущности, на которую смотрит игрок, сделай
// опцией, по умолчанию включённой»). Выключенная прячет рамку прицела,
// но набитое на блоке под ударом видно всегда: иначе добыча шла бы
// вслепую.
// ------------------------------------------------------------
void testTargetOutlineOption() {
    group("рамка цели — опцией: без удара прячется, набитое при добыче видно всегда");
    world::blocks();
    items::items();
    world::ChunkManager wd(0x51A87ULL, 1);
    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.5f, 64.f, 0.5f));
    physics::RayHit hit;
    hit.hit       = true;
    hit.block     = glm::ivec3(3, 60, 3);
    hit.blockType = world::STONE;
    check(render::aimOutline(wd, hit, &pl, true).visible, "включена — рамка у блока под прицелом");
    check(!render::aimOutline(wd, hit, &pl, false).visible, "выключена — рамки прицела нет");
    pl.mining.block     = hit.block;
    pl.mining.blockType = hit.blockType;
    pl.mining.progress  = 0.4f;
    pl.mining.active    = true;
    check(render::aimOutline(wd, hit, &pl, false).visible,
          "но блок под ударом виден и с выключенной: набитое показывается");
}
