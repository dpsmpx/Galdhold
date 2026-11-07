// ============================================================
// tools/bench/bench.cpp — замеры горячих участков Galdhold на хосте,
// без устройства и без Vulkan: генерация рельефа игры и её музыка.
//
// Замеры движка — чанк, мешер, сборка вершин, чтение мира, поиск
// пути, микшер — живут в полигоне движка (polygon/run.sh --bench,
// DECISIONS Р5): они от рельефа игры не зависят.
//
// Смысл: до сих пор решения о производительности принимались по
// одной сводке с телефона и по рассуждению «здесь наверняка дорого».
// Дважды это было верно (A* и остановка GPU), но проверить заранее
// было нечем. Здесь считаются те же функции, что крутятся в кадре,
// и видно, сколько стоит каждая.
//
// Числа с хоста нельзя переносить на телефон один в один: там другой
// процессор и другая память. Но соотношения переносятся, а именно
// они и нужны, чтобы выбрать, что чинить следующим.
//
//   ./tools/bench/run.sh            — все замеры
//   ./tools/bench/run.sh генерация  — только по подстроке в названии
// ============================================================
#include "audio/audio_engine.h"
#include "audio/sound_registry.h"
#include "platform/audio_output.h"
#include "world/block_types.h"
#include "world/building_plan.h"
#include "world/chunk.h"
#include "world/features.h"
#include "world/flora.h"
#include "world/interiors.h"
#include "world/slice.h"
#include "world/story_sites.h"
#include "world/terrain.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

std::string g_filter;

/// Один замер: повторяем, пока не накопится хотя бы minMs, и
/// сообщаем время одного повтора. Разброс берём как разницу между
/// лучшим и медианным прогоном — если она велика, числу верить нельзя.
struct Result {
    double bestUs = 0.0;
    double medUs  = 0.0;
    u64    unitsPerRun = 1;
};

template<typename F>
Result measure(F&& body, int runs = 7, int itersPerRun = 0) {
    // Калибровка: сколько повторов набирают хотя бы 20 мс.
    if (itersPerRun <= 0) {
        itersPerRun = 1;
        for (;;) {
            const auto t0 = Clock::now();
            for (int i = 0; i < itersPerRun; ++i) body();
            const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            if (ms >= 20.0 || itersPerRun >= (1 << 22)) break;
            itersPerRun *= 2;
        }
    }

    std::vector<double> times;
    times.reserve((usize)runs);
    for (int r = 0; r < runs; ++r) {
        const auto t0 = Clock::now();
        for (int i = 0; i < itersPerRun; ++i) body();
        const double us = std::chrono::duration<double, std::micro>(Clock::now() - t0).count();
        times.push_back(us / (double)itersPerRun);
    }
    std::sort(times.begin(), times.end());
    Result r;
    r.bestUs = times.front();
    r.medUs  = times[times.size() / 2];
    return r;
}

/// Ширина строки в знаках, а не в байтах: printf выравнивает по
/// байтам, а кириллица весит по два — колонки разъезжались.
usize displayWidth(const char* s) {
    usize n = 0;
    for (const unsigned char* p = (const unsigned char*)s; *p; ++p)
        if ((*p & 0xC0) != 0x80) ++n;
    return n;
}

void report(const char* name, const Result& r, const char* unit, double units) {
    const double spread = r.medUs > 0.0 ? (r.medUs - r.bestUs) / r.medUs * 100.0 : 0.0;
    constexpr usize COL = 38;
    const usize w = displayWidth(name);
    std::printf("  %s%*s %9.2f мкс  (разброс %4.1f%%)",
                name, (int)(w < COL ? COL - w : 1), "", r.medUs, spread);
    if (units > 0.0 && unit)
        std::printf("   %.1f нс / %s", r.medUs * 1000.0 / units, unit);
    std::printf("\n");
}

bool wanted(const char* name) {
    return g_filter.empty() || std::string(name).find(g_filter) != std::string::npos;
}

template<typename F>
void bench(const char* name, F&& body, const char* unit = nullptr, double units = 0.0) {
    if (!wanted(name)) return;
    body();                       // прогрев: первый проход платит за кэш и аллокации
    report(name, measure(body), unit, units);
}

} // namespace

int main(int argc, char** argv) {
    world::registerBlockTypes();   // блоки игры — до первого мира
    if (argc > 1) g_filter = argv[1];

    std::printf("bench: горячие участки Galdhold (хост, %s)\n\n",
#if defined(__OPTIMIZE__)
                "с оптимизацией"
#else
                "БЕЗ оптимизации — числа не показательны"
#endif
    );

    world::blocks();
    const u64 seed = 20260913ull;
    world::TerrainGenerator gen(seed);

    // ---- Генерация ----
    std::printf("генерация мира\n");
    std::vector<world::TerrainGenerator::Column> cols;
    auto scratch = std::make_unique<world::Chunk>();
    scratch->coord = { 7, 0, -3 };

    bench("колонки чанка (32x32)",
          [&] { world::computeChunkColumns(gen, 7, -3, cols); },
          "колонка", 32.0 * 32.0);

    world::computeChunkColumns(gen, 7, -3, cols);
    bench("генерация чанка целиком",
          [&] { world::generateChunkVoxels(*scratch, gen, cols.data(), seed); },
          "воксель", (double)world::CHUNK_SIZE * world::CHUNK_SIZE * world::CHUNK_SIZE_Y);

    // ---- Деревня: чанк с домами и их обстановкой ----
    //
    // Дома обставлены вещами (world/interiors.h): цена — план обстановки
    // в каждом чанке, который дом задевает, и записи моделей в чанке
    // (collectBlockModels) — без сущностей. Чанк — тот, где колодец
    // первой деревни у начала мира.
    {
        world::VillageSite site;
        i32 vx = 0, vz = 0;
        for (i32 r = 0; r < 12 && !site.exists; ++r)
            for (i32 sz = -r; sz <= r && !site.exists; ++sz)
                for (i32 sx = -r; sx <= r && !site.exists; ++sx) {
                    site = world::villageAt(sx, sz, seed, &gen);
                    vx = sx; vz = sz;
                }
        if (site.exists) {
            const i32 cx = (i32)std::floor((f32)site.center.x / (f32)world::CHUNK_SIZE);
            const i32 cz = (i32)std::floor((f32)site.center.z / (f32)world::CHUNK_SIZE);
            auto village = std::make_unique<world::Chunk>();
            village->coord = { cx, 0, cz };
            world::computeChunkColumns(gen, cx, cz, cols);
            bench("генерация чанка деревни",
                  [&] { world::generateChunkVoxels(*village, gen, cols.data(), seed); },
                  "воксель", (double)world::CHUNK_SIZE * world::CHUNK_SIZE * world::CHUNK_SIZE_Y);

            world::VillagePlot plots[world::VILLAGE_PLOTS_MAX];
            const u32 n = world::villagePlots(site, gen, seed, plots);
            std::vector<world::Household> roster;
            world::villageRoster(site, vx, vz, seed, roster);
            i32 owner[world::VILLAGE_PLOTS_MAX];
            world::houseOwners(site, n, roster, owner);
            // Комнаты — из плана дома, как у генератора (stampVillage): у
            // дома в два этажа их две. План строится до замера: меряется
            // обстановка.
            struct HouseRooms { world::Household role; u64 key; std::vector<world::PlanRoom> rooms; };
            std::vector<HouseRooms> houses;
            const world::FeatureContext fctx{ &gen, seed };
            for (u32 i = 0; i < n; ++i) {
                if (!plots[i].built) continue;
                const world::VillageHouse h = world::villageHouse(fctx, site, vx, vz, plots[i], i, roster, owner);
                houses.push_back({ h.role, h.key, h.plan.rooms });
            }
            u32 built = 0, props = 0;
            auto furnishAll = [&] {
                built = 0; props = 0;
                for (const HouseRooms& h : houses) {
                    for (u32 r = 0; r < (u32)h.rooms.size(); ++r) {
                        world::PlacedProp out[world::HOUSE_PROPS_MAX];
                        props += world::furnishPlan(h.rooms[r].room, h.role, site.style, world::roomKey(h.key, r), out,
                                                    h.rooms[r].use);
                    }
                    ++built;
                }
            };
            furnishAll();   // делитель «на дом» — до замера
            bench("обстановка всех домов деревни (план)", furnishAll, "дом", (double)std::max(1u, built));

            std::vector<world::FloraInstance> models;
            const world::Chunk& vc = *village;
            auto voxel = [&](i32 x, i32 y, i32 z) -> u16 {
                if (x < 0 || z < 0 || x >= world::CHUNK_SIZE || z >= world::CHUNK_SIZE) return world::UNKNOWN;
                if (y < 0 || y >= world::CHUNK_SIZE_Y) return world::AIR;
                return vc.at(x, y, z);
            };
            auto collect = [&] {
                models.clear();
                world::collectBlockModels(voxel, models);
            };
            collect();
            bench("записи моделей чанка деревни", collect, "запись", (double)std::max<usize>(1, models.size()));
            std::printf("    деревня: домов %u, вещей %u; записей моделей в чанке колодца %zu\n",
                        built, props, models.size());
        }
    }

    // ---- Цели сюжета при создании мира ----
    //
    // world::storySeed проверяет новое зерно: встали ли башня среза и
    // замок Чёрного леса (LOOP-001). Цена — постройка рельефа (поля и
    // гидрология), раскладка среза и замок; зерно в каждом повторе
    // новое — раскладку среза помнят поток и процесс (slice.cpp).
    {
        std::printf("\nцели сюжета (свежее зерно на повтор)\n");
        u64 next = 7000000ull;
        bench("рельеф: TerrainGenerator(зерно)",
              [&] { world::TerrainGenerator g(next++); (void)g; });
        bench("раскладка среза: slicePlan",
              [&] { (void)world::slicePlan(next++); });
        bench("замок сюжета: рельеф и castleAt",
              [&] {
                  const u64 s = next++;
                  const world::TerrainGenerator g(s);
                  const world::StoryBlight sb = world::storyBlight(s);
                  (void)world::castleAt(sb.cell.x, sb.cell.y, s, &g);
              });
        bench("storySeed: зерно, где цели встали",
              [&] { (void)world::storySeed(next++); });
    }

    // ---- Звук ----
    // mixInto крутится на потоке реального времени: буфер надо отдать
    // до срока, иначе в динамике будет щелчок.
    std::printf("\nзвук\n");
    {
        const auto t0 = Clock::now();
        audio::SoundRegistry::instance().init(48000);
        std::printf("    (генерация звуков при запуске: %.0f мс)\n",
                    std::chrono::duration<double, std::milli>(Clock::now() - t0).count());

        // Микшер встаёт только на выводе, который есть: без него init
        // отказывает, play не берёт голоса, и замер мерил пустой цикл.
        // Этот вывод никуда не играет — кадры тянет сам замер.
        struct BenchOutput final : platform::AudioOutput {
            bool available() const override { return true; }
            bool open(u32, Fill, Lost, void*) override { return open_ = true; }
            u32  sampleRate() const override { return 48000; }
            bool start() override { return true; }
            void close() override { open_ = false; }
            bool isOpen() const override { return open_; }
            bool open_ = false;
        } out;
        audio::registerSoundBank();   // банк игры — движку, как на старте игры
        audio::AudioEngine snd;
        snd.setOutput(&out);
        snd.init(48000);
        snd.setMasterVolume(1.f);
        snd.setSfxVolume(1.f);
        constexpr u32 AFRAMES = 256;
        std::vector<f32> abuf((usize)AFRAMES * 2);

        // Четыре музыкальные петли, как в игре: слышна одна.
        audio::VoiceHandle music[4];
        const audio::SoundId tracks[4] = {
            audio::SOUND_MUSIC_EXPLORE, audio::SOUND_MUSIC_COMBAT,
            audio::SOUND_MUSIC_DUNGEON, audio::SOUND_MUSIC_BIOME_FOREST };
        for (int i = 0; i < 4; ++i) {
            music[i] = snd.play(tracks[i], i == 0 ? 1.f : 0.f, true);
            snd.setVoiceIsMusic(music[i], true);
        }
        snd.setMusicVolume(1.f);
        snd.update(0.016f, {});
        bench("mixInto: музыка (слышна одна из четырёх дорожек)",
              [&] { snd.mixInto(abuf.data(), AFRAMES); },
              "кадр", (double)AFRAMES);

        for (int i = 0; i < 4; ++i) snd.setVoiceGain(music[i], 1.f);
        snd.update(0.016f, {});
        bench("mixInto: музыка (слышны все четыре дорожки)",
              [&] { snd.mixInto(abuf.data(), AFRAMES); },
              "кадр", (double)AFRAMES);
        snd.shutdown();
        snd.setOutput(nullptr);
    }

    std::printf("\n");
    return 0;
}
