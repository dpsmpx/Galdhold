/**
 * @file story_sites.cpp
 * @brief Мир: Чёрный лес и замок сюжета (story_sites.h).
 */
// Генерация мира одинакова бит в бит на любой платформе (DECISIONS Р2):
// строгая плавающая точка — до всех включений (core/det_math.h).
#include "../core/det_math.h"
STRICT_FP_BEGIN
#include "story_sites.h"
#include "features.h"
#include "slice.h"
#include "terrain.h"
#include "../core/log.h"
#include "../sim/keyed_random.h"

namespace world {

namespace {

/// Ячейка кольца по номеру: обход по периметру квадрата со стороной
/// 2·R+1, начиная с угла (−R, −R).
glm::ivec2 ringCell(i32 r, u32 k) {
    const i32 side = 2 * r;
    const i32 s = (i32)(k % (u32)(4 * side));
    if (s < side)     return { -r + s, -r };
    if (s < 2 * side) return { r, -r + (s - side) };
    if (s < 3 * side) return { r - (s - 2 * side), r };
    return { -r, r - (s - 3 * side) };
}

} // namespace

StoryBlight storyBlight(u64 worldSeed) {
    StoryBlight b;
    const u32 cells = (u32)(8 * STORY_BLIGHT_RING);
    b.cell = ringCell(STORY_BLIGHT_RING, (u32)(sim::mix64(worldSeed ^ 0xB116A7ull) % cells));
    b.center = { b.cell.x * SUPER_CHUNK_BLOCKS + SUPER_CHUNK_BLOCKS / 2,
                 b.cell.y * SUPER_CHUNK_BLOCKS + SUPER_CHUNK_BLOCKS / 2 };
    return b;
}

f32 storyBlightWeight(f32 d) {
    if (d >= STORY_BLIGHT_FADE) return 0.f;
    if (d <= STORY_BLIGHT_FULL) return STORY_BLIGHT_WEIGHT;
    const f32 t = (d - STORY_BLIGHT_FULL) / (STORY_BLIGHT_FADE - STORY_BLIGHT_FULL);
    // smoothstep: края пятна без ступеньки, как у околицы.
    return STORY_BLIGHT_WEIGHT * (1.f - t * t * (3.f - 2.f * t));
}

bool storyTargetsReady(u64 worldSeed) {
    if (!slicePlan(worldSeed).at(SliceRole::Watchtower).exists) return false;
    const TerrainGenerator terrain(worldSeed);
    const StoryBlight sb = storyBlight(worldSeed);
    return castleAt(sb.cell.x, sb.cell.y, worldSeed, &terrain).exists;
}

u64 storySeed(u64 worldSeed) {
    for (u32 k = 0; k < STORY_SEED_TRIES; ++k)
        if (storyTargetsReady(worldSeed + k)) {
            if (k) LOGI("Мир: в зерне %llu цель сюжета не встала — зерно %llu",
                        (unsigned long long)worldSeed, (unsigned long long)(worldSeed + k));
            return worldSeed + k;
        }
    LOGW("Мир: цели сюжета не встали ни в одном из %u зёрен от %llu",
         STORY_SEED_TRIES, (unsigned long long)worldSeed);
    return worldSeed;
}

} // namespace world
