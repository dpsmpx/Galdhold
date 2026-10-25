/**
 * @file gather_world.cpp
 * @brief Мир, в котором жители рвут: растения у колодца по генерации,
 *        спелость и правки — по хранилищу мира (ROADMAP 3.4.14, шаг 8).
 */
#include "gather_world.h"
#include "../items/gathering.h"
#include "../save/world_delta.h"
#include "../world/block_types.h"
#include "../world/chunk.h"
#include "../world/chunk_manager.h"
#include "../world/features.h"
#include "../world/flora.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace npc {

void WorldGather::attach(world::ChunkManager* world, save::WorldDeltaStore* store) {
    if (world != world_ || store != store_) {
        plants_.clear();
        gone_.clear();
    }
    world_ = world;
    store_ = store;
}

void WorldGather::collect(const world::ChunkManager& world, const settlement::Settlement& s,
                          std::vector<settlement::GatherPlant>& out) {
    out.clear();
    const f32 radius = items::gathering().villagers.radius;
    const f32 wx = (f32)s.site.center.x + 0.5f, wz = (f32)s.site.center.z + 0.5f;
    const i32 x0 = (i32)std::floor(wx - radius) >> 5, x1 = (i32)std::floor(wx + radius) >> 5;
    const i32 z0 = (i32)std::floor(wz - radius) >> 5, z1 = (i32)std::floor(wz + radius) >> 5;
    // Чанк — отдельный, мимо мира: тем же путём, что строит его
    // TerrainSource::generate, без правок. Растение здесь — каким его
    // ставит генератор при любом порядке загрузки.
    std::vector<world::TerrainGenerator::Column> cols;
    for (i32 cz = z0; cz <= z1; ++cz)
        for (i32 cx = x0; cx <= x1; ++cx) {
            auto chunk = std::make_unique<world::Chunk>();
            chunk->coord = { cx, 0, cz };
            world::computeChunkColumns(world.generator(), cx, cz, cols);
            world::generateChunkVoxels(*chunk, world.generator(), cols.data(), world.seed());
            const i32 bx = cx * world::CHUNK_SIZE, bz = cz * world::CHUNK_SIZE;
            for (const world::FloraInstance& f : chunk->flora) {
                u16 item = 0;
                u32 count = 0;
                if (!settlement::gatherYield(f.kind, f.variant, item, count)) continue;
                const glm::ivec3 c{ bx + f.lx, f.y, bz + f.lz };
                const f32 dx = (f32)c.x + 0.5f - wx, dz = (f32)c.z + 0.5f - wz;
                if (dx * dx + dz * dz > radius * radius) continue;
                out.push_back({ c, f.kind, f.variant });
            }
        }
    std::sort(out.begin(), out.end(), [](const settlement::GatherPlant& a, const settlement::GatherPlant& b) {
        const glm::ivec3 &ca = a.cell, &cb = b.cell;
        return ca.x != cb.x ? ca.x < cb.x : ca.y != cb.y ? ca.y < cb.y : ca.z < cb.z;
    });
}

const std::vector<settlement::GatherPlant>* WorldGather::plantsOf(const settlement::Settlement& s) {
    if (!world_ || !store_) return nullptr;
    auto it = plants_.find(s.id);
    if (it == plants_.end()) {
        std::vector<settlement::GatherPlant> v;
        collect(*world_, s, v);
        it = plants_.emplace(s.id, std::move(v)).first;
    }
    // Рвать нечего — и сбора нет: сутки остаются обычными.
    return it->second.empty() ? nullptr : &it->second;
}

void WorldGather::syncGone() {
    const f64 now = store_->clock();
    if (now != goneClock_) {
        gone_.clear();
        goneClock_ = now;
    }
}

bool WorldGather::ripeAt(const settlement::GatherPlant& p, f64 t) {
    if (!store_) return false;
    const glm::ivec3& c = p.cell;
    // Земля под растением и его место — правки блоков, и в непостроенном
    // чанке: вскопанное и застроенное не стоит (world::floraStillStands).
    u16 b = 0;
    if (store_->blockModAt(c.x, c.y - 1, c.z, b) && !world::floraGroundOk(p.kind, b)) return false;
    if (store_->blockModAt(c.x, c.y, c.z, b) && b != world::AIR) return false;
    u8 variant = 0;
    f64 until = 0.0;
    if (store_->floraModAt(c.x, c.y, c.z, (u8)p.kind, variant, until) && until > t) return false;
    syncGone();
    if (auto g = gone_.find({ c.x, c.y, c.z }); g != gone_.end()) {
        if (g->second > t) return false;
        gone_.erase(g);
    }
    return true;
}

bool WorldGather::pick(const settlement::GatherPlant& p, f64 until) {
    if (!world_ || !store_) return false;
    const glm::ivec3& c = p.cell;
    const u8 after = items::plantAfterPick(p.kind, p.variant);
    const f64 hold = until - store_->clock();
    // Отросло раньше «сейчас» (долгий догон): правке держать нечего, а
    // следующим суткам догона растение ещё сорвано.
    if (!(hold > 0.0)) {
        syncGone();
        gone_[{ c.x, c.y, c.z }] = until;
        return true;
    }
    // Чанк построен — правкой записи (о ней узнаёт хранилище и меш);
    // нет — прямо в хранилище: правка ляжет на чанк, когда он встанет.
    if (world_->isReadyAt(c.x, c.z)) {
        u8 was = 0;
        return world_->editFlora(c.x, c.y, c.z, p.kind, after, hold, &was);
    }
    return store_->recordFlora(c.x, c.y, c.z, (u8)p.kind, after, p.variant, hold);
}

} // namespace npc
