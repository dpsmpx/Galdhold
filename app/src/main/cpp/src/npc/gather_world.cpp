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
#include <mutex>
#include <vector>

namespace npc {

namespace {

/// У колодца ли клетка — одно правило у collect и keeps: середина
/// клетки от середины колодца не дальше радиуса сбора.
bool nearWell(i32 x, i32 z, const glm::ivec3& well, f32 radius) {
    const f32 wx = (f32)well.x + 0.5f, wz = (f32)well.z + 0.5f;
    const f32 dx = (f32)x + 0.5f - wx, dz = (f32)z + 0.5f - wz;
    return dx * dx + dz * dz <= radius * radius;
}

/// Виды, что рвут жители (settlement::gatherYield).
bool gatheredKind(world::FloraKind k) {
    switch (k) {
        case world::FloraKind::BerryBush:
        case world::FloraKind::Flowers:
        case world::FloraKind::Grass:
        case world::FloraKind::TallGrass:
        case world::FloraKind::Fern:
            return true;
        default:
            return false;
    }
}

} // namespace

WorldGather::WorldGather() : anchor_(std::make_shared<Anchor>()) {
    anchor_->self = this;
}

WorldGather::~WorldGather() {
    std::lock_guard lk(anchor_->m);
    anchor_->self = nullptr;
}

void WorldGather::attach(world::ChunkManager* world, save::WorldDeltaStore* store) {
    if (world == world_ && store == store_) return;
    plants_.clear();
    wells_.clear();
    pending_.clear();
    world_ = world;
    store_ = store;
    if (!store) return;
    // Правки растений у колодцев держатся и после срока, пока поселение
    // не проживёт сутки до него (settle).
    store->setFloraKeep([a = anchor_](i32 wx, i32 y, i32 wz, u8 kind) {
        (void)y;
        std::lock_guard lk(a->m);
        return a->self && a->self->keeps(wx, wz, kind);
    });
}

bool WorldGather::keeps(i32 wx, i32 wz, u8 kind) const {
    if (!gatheredKind((world::FloraKind)kind)) return false;
    const f32 radius = items::gathering().villagers.radius;
    for (const auto& [id, well] : wells_)
        if (nearWell(wx, wz, well, radius)) return true;
    if (!world_) return false;
    // Деревня, чьих растений в этом сеансе ещё не считали (загрузка,
    // регион ещё не спрошен), — по генератору. Колодец в своём
    // супер-чанке, радиус меньше его: хватает соседних.
    static_assert(world::SUPER_CHUNK_BLOCKS == 256, "супер-чанк — сдвиг на 8");
    const i32 sx = wx >> 8, sz = wz >> 8;
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            const world::VillageSite v = world::villageAt(sx + dx, sz + dz, world_->seed(), &world_->generator());
            if (v.exists && nearWell(wx, wz, v.center, radius)) return true;
        }
    return false;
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
                if (!nearWell(c.x, c.z, s.site.center, radius)) continue;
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
        wells_[s.id] = s.site.center;
    }
    // Рвать нечего — и сбора нет: сутки остаются обычными.
    return it->second.empty() ? nullptr : &it->second;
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
    // Сорвано до часа позже t — не спело; правку с вышедшим сроком
    // хранилище держит (keeps), пока поселение не проживёт сутки до него.
    return !(store_->floraModAt(c.x, c.y, c.z, (u8)p.kind, variant, until) && until > t);
}

bool WorldGather::pick(const settlement::GatherPlant& p, f64 until) {
    if (!world_ || !store_) return false;
    const glm::ivec3& c = p.cell;
    const u8 after = items::plantAfterPick(p.kind, p.variant);
    // Правка — со сроком часом мира, а не задержкой: тот же при любых
    // часах. Срок вышел раньше «сейчас» (долгий догон) — правку держит
    // хранилище (keeps): следующие сутки догона растения ещё не видят.
    if (!store_->recordFloraUntil(c.x, c.y, c.z, (u8)p.kind, after, p.variant, until)) return false;
    if (!(until > store_->clock())) return true;   // в мире оно уже отросло
    // Построенный чанк — запись растения сразу; непостроенный получит
    // правку, когда встанет (WorldDeltaStore::applyTo). Строящийся мог
    // пройти applyTo раньше правки — его догонит update.
    if (!world_->restoreFlora(c.x, c.y, c.z, p.kind, after) && world_->findChunk(c.x >> 5, c.z >> 5))
        pending_.push_back(p);
    return true;
}

void WorldGather::update() {
    if (!world_ || !store_ || pending_.empty()) return;
    const f64 now = store_->clock();
    usize kept = 0;
    for (const settlement::GatherPlant& p : pending_) {
        const glm::ivec3& c = p.cell;
        u8 variant = 0;
        f64 until = 0.0;
        // Отросло — в мире растение и так стоит.
        if (!store_->floraModAt(c.x, c.y, c.z, (u8)p.kind, variant, until) || !(until > now)) continue;
        if (world_->isReadyAt(c.x, c.z)) {
            world_->restoreFlora(c.x, c.y, c.z, p.kind, variant);
            continue;
        }
        // Выгружен — правку наложит постройка.
        if (!world_->findChunk(c.x >> 5, c.z >> 5)) continue;
        pending_[kept++] = p;
    }
    pending_.resize(kept);
}

void WorldGather::settle(const settlement::Settlement& s, f64 t) {
    if (!store_) return;
    const auto it = plants_.find(s.id);
    if (it == plants_.end()) return;
    for (const settlement::GatherPlant& p : it->second)
        store_->releaseFlora(p.cell.x, p.cell.y, p.cell.z, (u8)p.kind, t);
}

} // namespace npc
