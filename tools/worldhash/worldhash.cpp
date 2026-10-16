// ============================================================
// tools/worldhash/worldhash.cpp — отпечаток генерации мира.
//
// Один ключ мира обязан давать один мир на каждой платформе: сохранение
// хранит правки поверх генерации по зерну (DECISIONS Р10), и выгрузка
// мира с телефона на компьютер — а позже кооператив (Р9) — легли бы на
// другую землю (DECISIONS Р2, «Один мир на всех платформах»). libm у
// glibc (Linux), MinGW (Windows) и bionic (Android) своя, а ARM64
// сливает a*b+c в FMA, поэтому генератор зовёт dmath:: вместо libm и
// собирается со строгой плавающей точкой (docs/WORLD_GENERATION.md §9б).
//
// Программа строит те же чанки той же генерацией, что игра
// (computeChunkColumns и generateChunkVoxels), и печатает хеш каждого:
// воксели, высоты поверхности, вода, уровень моря, растения; плюс срез
// у начала пути, точка появления и знак у неё (world/start_marker.h):
// знак — правка поверх генерации, но где полевой колодец, игра после
// загрузки считает заново, и ответ обязан совпасть с блоками в
// сохранении на любой платформе. tools/worldhash/run.sh собирает её одними флагами игры
// под Linux, Windows (Wine) и ARM64 (qemu) и сравнивает вывод
// построчно; его зовут шаг hostcheck «Один мир» и tools/windows/check.sh.
//
//   worldhash              — по зерну строка с хешем и итог
//   worldhash --chunks     — и хеш каждого чанка: где именно разошлось
//   worldhash --dump КАТ   — и воксели каждого чанка файлом в каталог:
//                            насколько разошлось (compare.py)
// ============================================================
#include "world/features.h"
#include "world/slice.h"
#include "world/spawn.h"
#include "world/start_marker.h"
#include "world/terrain.h"
#include "world/chunk.h"

#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

using namespace world;

namespace {

/// FNV-1a на 64 бита: тот же, что сверяет части сохранения.
struct Hash {
    u64 h = 0xCBF29CE484222325ull;
    void bytes(const void* p, usize n) {
        const u8* b = static_cast<const u8*>(p);
        for (usize i = 0; i < n; ++i) { h ^= b[i]; h *= 0x100000001B3ull; }
    }
    template <class T> void add(T v) { bytes(&v, sizeof(v)); }
};

/// Чанки: вокруг начала мира (деревня среза, дорога, река рядом) и
/// дальние — в минусе и за миллион блоков, где координаты велики.
struct Coord { i32 x, z; };
std::vector<Coord> chunkList() {
    std::vector<Coord> out;
    for (i32 z = -3; z <= 2; ++z)
        for (i32 x = -3; x <= 2; ++x) out.push_back({ x, z });
    for (const Coord c : { Coord{ 40, -7 }, Coord{ -125, 64 }, Coord{ 1000, 1000 },
                           Coord{ -31250, 31250 } })
        out.push_back(c);
    return out;
}

u64 chunkHash(const Chunk& c) {
    Hash h;
    static std::vector<u16> vox(CHUNK_VOL);   // воксели — из черновика или слоёв
    c.copyVoxels(vox.data());
    h.bytes(vox.data(), vox.size() * sizeof(vox[0]));
    h.bytes(c.surfaceY.data(), c.surfaceY.size() * sizeof(c.surfaceY[0]));
    h.bytes(c.waterFlow.data(), c.waterFlow.size());
    h.bytes(c.waterFlowY.data(), c.waterFlowY.size());
    h.add(c.seaLevel);
    h.add((u32)c.flora.size());
    // Поля по одному: байты выравнивания у записи не определены.
    for (const FloraInstance& f : c.flora) {
        h.add(f.lx); h.add(f.lz); h.add(f.y); h.add((u8)f.kind); h.add(f.variant);
        h.add(f.yaw); h.add(f.size); h.add(f.offset); h.add(f.trunk);
    }
    return h.h;
}

} // namespace

int main(int argc, char** argv) {
    // Среда — как у телефона: денормалы не сбрасываются в ноль. С
    // FTZ/DAZ (crtfastmath при компоновке с -ffast-math) отпечаток
    // мерил бы не тот мир, что у игрока.
    {
        volatile f32 tiny = 1.0e-39f;          // денормал float
        volatile f32 half = tiny * 0.5f;
        if (!(tiny > 0.f) || !(half > 0.f)) {
            std::fprintf(stderr, "worldhash: денормалы сбрасываются в ноль (FTZ/DAZ) — "
                                 "среда не та, что у телефона; компоновать без -ffast-math\n");
            return 2;
        }
    }
    const bool perChunk = argc > 1 && std::strcmp(argv[1], "--chunks") == 0;
    const char* dumpDir = argc > 2 && std::strcmp(argv[1], "--dump") == 0 ? argv[2] : nullptr;
    const u64 SEEDS[] = { 1ull, 0x5150Bull, 0x600DBEEFull, 0xC0FFEE1234567890ull };
    const std::vector<Coord> coords = chunkList();

    Hash all;
    std::vector<TerrainGenerator::Column> cols;
    for (const u64 seed : SEEDS) {
        TerrainGenerator gen(seed);
        Hash world;
        for (const Coord c : coords) {
            auto chunk = std::make_unique<Chunk>();   // мьютекс: не присваивается
            chunk->coord = { c.x, 0, c.z };
            computeChunkColumns(gen, c.x, c.z, cols);
            generateChunkVoxels(*chunk, gen, cols.data(), seed);
            const u64 ch = chunkHash(*chunk);
            if (dumpDir) {
                char path[512];
                std::snprintf(path, sizeof(path), "%s/%016llx_%d_%d.vox", dumpDir,
                              (unsigned long long)seed, c.x, c.z);
                if (std::FILE* f = std::fopen(path, "wb")) {
                    std::vector<u16> vox(CHUNK_VOL);
                    chunk->copyVoxels(vox.data());
                    std::fwrite(vox.data(), sizeof(vox[0]), vox.size(), f);
                    std::fclose(f);
                }
            }
            world.add(ch);
            if (perChunk)
                std::printf("зерно %016llx чанк %d %d: %016llx\n", (unsigned long long)seed,
                            c.x, c.z, (unsigned long long)ch);
        }
        // Срез у начала пути — где стоят деревня, руина, логово.
        const SlicePlan& sl = slicePlan(seed);
        world.add((u8)sl.dir);
        for (const SliceSite& s : sl.sites) {
            world.add((u8)s.exists);
            world.add(s.center.x); world.add(s.center.y); world.add(s.center.z);
        }
        // Точка появления и знак у неё — тем же путём, что игра.
        {
            SpawnVoxelProbe probe(gen, seed);
            const StartPoint sp = startPointOf(gen, seed, probe);
            world.add(sp.spawn.x); world.add(sp.spawn.y); world.add(sp.spawn.z);
            const StartMarker& m = sp.marker;
            world.add((u8)m.kind);
            world.add(m.at.x); world.add(m.at.y); world.add(m.at.z);
            world.add(m.respawn.x); world.add(m.respawn.y); world.add(m.respawn.z);
            world.add((u32)m.blocks.size());
            for (const MarkerBlock& b : m.blocks) {
                world.add(b.x); world.add(b.y); world.add(b.z); world.add(b.block); world.add(b.was);
            }
        }
        std::printf("зерно %016llx: %016llx\n", (unsigned long long)seed,
                    (unsigned long long)world.h);
        all.add(world.h);
    }
    std::printf("итог: %016llx (зёрен %zu, чанков на зерно %zu)\n",
                (unsigned long long)all.h, sizeof(SEEDS) / sizeof(SEEDS[0]), coords.size());
    return 0;
}
