/**
 * @file bench.cpp
 * @brief Полигон: замеры горячих участков кадра движка на хосте.
 *
 * Те же функции, что крутятся в кадре, — но движковые: чанк, мешер,
 * сборка вершин, чтение мира, поиск пути, микшер звука. Мир — холмы
 * полигона, звуки — его банк: игры в замере нет, и он не зависит от
 * того, как устроен её рельеф. Замеры генерации рельефа и музыки
 * Galdhold остались у игры (tools/bench).
 *
 * Числа с хоста нельзя переносить на телефон один в один: там другой
 * процессор и другая память. Переносятся соотношения — по ним и
 * выбирают, что чинить следующим.
 *
 *   polygon/run.sh --bench            — все замеры
 *   polygon/run.sh --bench меш        — только по подстроке в названии
 */
#include "bench.h"
#include "palette.h"
#include "sound.h"
#include "worlds.h"
#include "audio/audio_engine.h"
#include "core/job_system.h"
#include "render/mesh_builder.h"
#include "world/ai/pathfinding.h"
#include "world/chunk.h"
#include "world/voxel_world.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <shared_mutex>
#include <string>
#include <thread>
#include <vector>

namespace polygon {

namespace {

using Clock = std::chrono::steady_clock;

std::string gFilter;

struct Result {
    double bestUs = 0.0;
    double medUs  = 0.0;
};

/// Повторяем, пока не наберётся 20 мс, и сообщаем время одного повтора.
/// Разброс — разница лучшего и медианного прогона: велика — числу не
/// верить.
template<typename F>
Result measure(F&& body, int runs = 7) {
    int iters = 1;
    for (;;) {
        const auto t0 = Clock::now();
        for (int i = 0; i < iters; ++i) body();
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        if (ms >= 20.0 || iters >= (1 << 22)) break;
        iters *= 2;
    }
    std::vector<double> times;
    for (int r = 0; r < runs; ++r) {
        const auto t0 = Clock::now();
        for (int i = 0; i < iters; ++i) body();
        times.push_back(std::chrono::duration<double, std::micro>(Clock::now() - t0).count() /
                        (double)iters);
    }
    std::sort(times.begin(), times.end());
    return { times.front(), times[times.size() / 2] };
}

/// Ширина в знаках: printf выравнивает по байтам, кириллица — по два.
usize displayWidth(const char* s) {
    usize n = 0;
    for (const unsigned char* p = (const unsigned char*)s; *p; ++p)
        if ((*p & 0xC0) != 0x80) ++n;
    return n;
}

void report(const char* name, const Result& r, const char* unit, double units) {
    const double spread = r.medUs > 0.0 ? (r.medUs - r.bestUs) / r.medUs * 100.0 : 0.0;
    constexpr usize COL = 40;
    const usize w = displayWidth(name);
    std::printf("  %s%*s %9.2f мкс  (разброс %4.1f%%)",
                name, (int)(w < COL ? COL - w : 1), "", r.medUs, spread);
    if (units > 0.0 && unit) std::printf("   %.1f нс / %s", r.medUs * 1000.0 / units, unit);
    std::printf("\n");
}

bool wanted(const char* name) {
    return gFilter.empty() || std::string(name).find(gFilter) != std::string::npos;
}

template<typename F>
void bench(const char* name, F&& body, const char* unit = nullptr, double units = 0.0) {
    if (!wanted(name)) return;
    body();   // прогрев: первый проход платит за кэш и выделения
    report(name, measure(body), unit, units);
}

} // namespace

int runBench(const char* filter) {
    gFilter = filter ? filter : "";
    std::printf("polygon --bench: горячие участки кадра движка (хост, %s)\n\n",
#if defined(__OPTIMIZE__)
                "с оптимизацией"
#else
                "БЕЗ оптимизации — числа не показательны"
#endif
    );

    constexpr u64 SEED = 20260913ull;
    const auto source = makeWorld(WorldKind::Hills, SEED);

    // ---- Чанк ----
    std::printf("чанк\n");
    std::printf("  (sizeof(Chunk) = %.0f КБ)\n", (double)sizeof(world::Chunk) / 1024.0);
    bench("создание пустого чанка", [&] {
        auto c = std::make_shared<world::Chunk>();
        c->coord.x = (i32)(usize)c.get();   // чтобы создание не выбросили
    });
    auto scratch = std::make_unique<world::Chunk>();
    scratch->coord = { 7, 0, -3 };
    // Как в задаче генерации мира: в черновик (Chunk::draft).
    bench("генерация чанка холмов полигона", [&] { scratch->draft(); source->generate(*scratch); },
          "воксель", (double)world::CHUNK_SIZE * world::CHUNK_SIZE * world::CHUNK_SIZE_Y);
    // Задача генерации мира сжимает черновик в слои (Chunk::pack); здесь
    // — черновик из слоёв и обратно: сжатие и та развёртка, с которой
    // начинается следующая генерация.
    bench("черновик чанка — в слои и обратно", [&] { scratch->draft(); scratch->pack(); },
          "воксель", (double)world::CHUNK_SIZE * world::CHUNK_SIZE * world::CHUNK_SIZE_Y);
    std::printf("  (воксели чанка в слоях: %.1f КБ)\n", (double)scratch->voxelBytes() / 1024.0);

    // Как в мире: сгенерированный чанк сжат в слои, мешер читает их.
    auto makeChunk = [&](i32 cx, i32 cz) {
        auto c = std::make_shared<world::Chunk>();
        c->coord = { cx, 0, cz };
        c->draft();
        source->generate(*c);
        c->pack();
        c->generated.store(true);
        return c;
    };
    auto center = makeChunk(0, 0);
    auto nx = makeChunk(-1, 0), px = makeChunk(1, 0);
    auto nz = makeChunk(0, -1), pz = makeChunk(0, 1);
    auto nxnz = makeChunk(-1, -1), pxnz = makeChunk(1, -1);
    auto nxpz = makeChunk(-1, 1), pxpz = makeChunk(1, 1);
    world::ChunkNeighbors nb{};
    nb.nx = nx.get(); nb.px = px.get(); nb.nz = nz.get(); nb.pz = pz.get();
    nb.nxnz = nxnz.get(); nb.pxnz = pxnz.get(); nb.nxpz = nxpz.get(); nb.pxpz = pxpz.get();

    // ---- Меширование ----
    std::printf("\nмеширование и вершины\n");
    std::vector<world::Quad> quads;
    bench("жадный меш чанка", [&] { world::buildGreedyMesh(*center, nb, quads); });
    world::buildGreedyMesh(*center, nb, quads);
    std::vector<render::VoxelVertex> verts;
    std::vector<u32> idx;
    u32 opaque = 0;
    bench("сборка вершин из квадов",
          [&] { render::buildChunkVertices(*center, quads, verts, idx, opaque); },
          "квад", (double)quads.size());
    std::printf("    (квадов %zu, вершин %zu, индексов %zu)\n", quads.size(), verts.size(), idx.size());

    // ---- Чтение мира и поиск пути ----
    // Чанки строит планировщик задач: без него getVoxel уйдёт по
    // короткому пути «ещё не построен» и покажет не ту работу.
    std::printf("\nчтение мира\n");
    const bool ownJobs = !jobs::gJobs.running();
    if (ownJobs) jobs::gJobs.start(4);
    {
        world::VoxelWorld w(makeWorld(WorldKind::Hills, SEED), 3);
        const glm::vec3 at{ 8.f, 40.f, 8.f };
        for (int i = 0; i < 900; ++i) {
            w.update(at);
            bool ready = true;
            for (i32 dz = -2; dz <= 2 && ready; ++dz)
                for (i32 dx = -2; dx <= 2 && ready; ++dx) {
                    const auto c = w.findChunk(dx, dz);
                    ready = c && c->generated.load();
                }
            if (ready) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        std::printf("    (чанков в памяти: %zu)\n", w.loadedChunks());

        volatile u32 sink = 0;
        const i32 top = world::CHUNK_SIZE_Y;
        bench("getVoxel: столб до потолка мира", [&] {
            u32 s = 0;
            for (i32 y = 0; y < top; ++y) s += w.getVoxel(8, y, 8);
            sink = s;
        }, "воксель", (double)top);
        bench("getVoxel: куб 16x16x16 (как у физики)", [&] {
            u32 s = 0;
            for (i32 x = 0; x < 16; ++x)
                for (i32 y = 16; y < 32; ++y)
                    for (i32 z = 0; z < 16; ++z) s += w.getVoxel(x, y, z);
            sink = s;
        }, "воксель", 16.0 * 16.0 * 16.0);
        bench("VoxelReader: столб до потолка мира", [&] {
            u32 s = 0;
            world::VoxelReader rd(w);
            for (i32 y = 0; y < top; ++y) s += rd.at(8, y, 8);
            sink = s;
        }, "воксель", (double)top);
        bench("VoxelReader: куб 16x16x16", [&] {
            u32 s = 0;
            world::VoxelReader rd(w);
            for (i32 x = 0; x < 16; ++x)
                for (i32 y = 16; y < 32; ++y)
                    for (i32 z = 0; z < 16; ++z) s += rd.at(x, y, z);
            sink = s;
        }, "воксель", 16.0 * 16.0 * 16.0);
        // Сколько из этого — замки и поиск чанка, а не само чтение.
        if (auto chunk = w.findChunk(0, 0)) {
            bench("прямое чтение столба (замок один раз)", [&] {
                u32 s = 0;
                std::shared_lock lk(chunk->voxelMutex);
                for (i32 y = 0; y < top; ++y) s += chunk->atIndex(world::chunkIndex(8, y, 8));
                sink = s;
            }, "воксель", (double)top);
        }

        // Главный потребитель чтения вокселей: один поиск — тысячи.
        std::printf("\nпоиск пути\n");
        const world::WorldSource& src = w.source();
        const glm::ivec3 from{ 8, src.surfaceHeight(8, 8) + 1, 8 };
        world::ai::MoveParams mp;
        for (int dist : { 8, 24 }) {
            const glm::ivec3 to{ 8 + dist, src.surfaceHeight(8 + dist, 8 + dist) + 1, 8 + dist };
            char name[64];
            std::snprintf(name, sizeof(name), "A* на %d блоков", dist);
            if (!wanted(name)) continue;
            const auto res = world::ai::findPath(w, from, to, mp, 2000);
            report(name, measure([&] {
                sink = (u32)world::ai::findPath(w, from, to, mp, 2000).waypoints.size();
            }), nullptr, 0.0);
            std::printf("    (путь найден: %s, точек %zu)\n", res.ok ? "да" : "нет",
                        res.waypoints.size());
        }
        (void)sink;
    }
    // Мир разрушен — теперь можно останавливать планировщик: деструктор
    // мира ждёт фоновых задач.
    if (ownJobs) jobs::gJobs.stop();

    // ---- Звук ----
    // mixInto крутится на потоке реального времени: буфер надо отдать
    // до срока, иначе щелчок в динамике.
    std::printf("\nзвук\n");
    {
        installSounds();
        CaptureOutput out;
        audio::AudioEngine snd;
        snd.setOutput(&out);
        snd.init(48000);
        snd.setMasterVolume(1.f);
        snd.setSfxVolume(1.f);
        constexpr u32 FRAMES = 256;
        std::vector<f32> buf((usize)FRAMES * 2);
        for (int i = 0; i < 4; ++i) snd.play(SOUND_HUM, 1.f, true);
        snd.update(0.016f, {});
        bench("mixInto: четыре петли", [&] { snd.mixInto(buf.data(), FRAMES); },
              "кадр", (double)FRAMES);
        for (int i = 0; i < 28; ++i) snd.play(SOUND_HUM, 0.5f, true);
        snd.update(0.016f, {});
        bench("mixInto: тридцать две петли", [&] { snd.mixInto(buf.data(), FRAMES); },
              "кадр", (double)FRAMES);
        snd.shutdown();
        snd.setOutput(nullptr);
    }
    std::printf("\n");
    return 0;
}

} // namespace polygon
