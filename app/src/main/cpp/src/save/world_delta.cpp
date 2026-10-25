/**
 * @file world_delta.cpp
 * @brief Сохранения: бинарный формат, сжатие, дельты мира, слоты.
 */
#include "world_delta.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <shared_mutex>
#include <atomic>
#include <memory>
#include <mutex>
#include <utility>
#include <unordered_map>
#include <vector>
#include "../core/log.h"
#include "../world/block.h"

namespace save {

using namespace world;

namespace {

// Хранение блочных индексов внутри чанка.
// Должно совпадать с world::chunkIndex() из chunk.h.
inline u32 linearIndex(i32 lx, i32 ly, i32 lz) {
    return (u32)((ly * CHUNK_SIZE + lz) * CHUNK_SIZE + lx);
}

constexpr f64 NEVER = std::numeric_limits<f64>::infinity();

/// Предел правок растений чанка — один при записи и чтении: правка
/// сверх него не записывается, иначе сохранение не прочиталось бы.
constexpr usize FLORA_MODS_MAX = (usize)CHUNK_SIZE * CHUNK_SIZE * 4;

/// Правки растений одного места — по колонке, высоте и виду.
inline bool sameSpot(const FloraMod& m, u8 lx, u8 lz, i16 y, u8 kind) {
    return m.lx == lx && m.lz == lz && m.y == y && m.kind == kind;
}

/// Порядок записи правок растений: по месту, затем по виду.
inline bool floraBefore(const FloraMod& a, const FloraMod& b) {
    if (a.lz != b.lz) return a.lz < b.lz;
    if (a.lx != b.lx) return a.lx < b.lx;
    if (a.y != b.y) return a.y < b.y;
    return a.kind < b.kind;
}


} // namespace

void WorldDeltaStore::recordBlock(i32 wx, i32 wy, i32 wz, u16 newId, u16 oldId) {
    if (wy < 0 || wy >= CHUNK_SIZE_Y) return;

    i32 cx = wx >> 5;
    i32 cz = wz >> 5;
    i32 lx = wx - (cx << 5);
    i32 lz = wz - (cz << 5);

    u32 idx = linearIndex(lx, wy, lz);

    std::lock_guard lk(mtx_);
    const ChunkCoord key{cx, cz};
    auto it = deltas_.find(key);

    if (it != deltas_.end()) {
        auto& mods = it->second.mods;
        for (usize i = 0; i < mods.size(); ++i) {
            BlockMod& m = mods[i];
            if (m.index != idx) continue;
            m.block = newId;
            // Клетка вернулась к тому, что было по генерации: правки
            // больше нет, и в сохранении ей делать нечего.
            if (m.orig != UNKNOWN && m.orig == newId) {
                mods[i] = mods.back();
                mods.pop_back();
                if (it->second.empty()) deltas_.erase(it);
            }
            return;
        }
    }

    // Первая правка клетки: до неё в клетке стояло сгенерированное.
    // Поставили то же самое — это не изменение.
    if (oldId != UNKNOWN && oldId == newId) return;

    auto& d = it != deltas_.end() ? it->second : deltas_[key];
    d.coord = key;
    d.mods.push_back({ idx, newId, oldId });
}


bool WorldDeltaStore::recordFlora(i32 wx, i32 y, i32 wz, u8 kind, u8 variant, u8 oldVariant,
                                  f64 hold) {
    std::lock_guard lk(mtx_);
    const f64 until = clock_ + (std::isfinite(hold) && hold > 0.0 ? hold : 0.0);
    return recordFloraLocked(wx, y, wz, kind, variant, oldVariant, until);
}

bool WorldDeltaStore::recordFloraUntil(i32 wx, i32 y, i32 wz, u8 kind, u8 variant, u8 oldVariant,
                                       f64 until) {
    std::lock_guard lk(mtx_);
    return recordFloraLocked(wx, y, wz, kind, variant, oldVariant, std::isfinite(until) ? until : clock_);
}

bool WorldDeltaStore::recordFloraLocked(i32 wx, i32 y, i32 wz, u8 kind, u8 variant, u8 oldVariant,
                                        f64 until) {
    if (y < 0 || y >= CHUNK_SIZE_Y) return true;
    const i32 cx = wx >> 5, cz = wz >> 5;
    const u8 lx = (u8)(wx - (cx << 5)), lz = (u8)(wz - (cz << 5));

    // Срок уже вышел (сорвано в прошлые сутки долгого догона): растение
    // в мире отросло, а правка нужна лишь тому, кто держит такие
    // (setFloraKeep), — для суток, что ещё будут прожиты.
    const bool expired = until <= clock_;
    const bool held = expired && keep_ && keep_(wx, y, wz, kind);
    if (expired && !held) return true;

    const ChunkCoord key{ cx, cz };
    auto it = deltas_.find(key);
    if (it != deltas_.end()) {
        auto& fl = it->second.flora;
        for (usize i = 0; i < fl.size(); ++i) {
            FloraMod& m = fl[i];
            if (!sameSpot(m, lx, lz, (i16)y, kind)) continue;
            // Растение вернули к тому, что было по генерации, — правки
            // больше нет.
            if (m.origKnown && m.orig == variant) {
                fl[i] = fl.back();
                fl.pop_back();
                if (it->second.empty()) deltas_.erase(it);
                return true;
            }
            // Срок — от последней правки: обобранный куст срезали — он
            // отрастает как срезанный, с этой минуты.
            m.variant = variant;
            m.until = until;
            m.held = held;
            if (!held) nextDue_ = std::min(nextDue_, until);
            return true;
        }
    }
    // Первая правка места: до неё стояло сгенерированное.
    if (variant == oldVariant) return true;
    if (it != deltas_.end() && it->second.flora.size() >= FLORA_MODS_MAX) {
        LOGW("WorldDelta: предел правок растений чанка (%zu) — правка не записана",
             FLORA_MODS_MAX);
        return false;
    }

    auto& d = it != deltas_.end() ? it->second : deltas_[key];
    d.coord = key;
    FloraMod m;
    m.lx = lx; m.lz = lz; m.y = (i16)y; m.kind = kind;
    m.variant = variant;
    m.until = until;
    m.orig = oldVariant;
    m.origKnown = true;
    m.held = held;
    d.flora.push_back(m);
    if (!held) nextDue_ = std::min(nextDue_, until);
    return true;
}

void WorldDeltaStore::setFloraKeep(std::function<bool(i32, i32, i32, u8)> keep) {
    std::lock_guard lk(mtx_);
    keep_ = std::move(keep);
}

void WorldDeltaStore::releaseFlora(i32 wx, i32 y, i32 wz, u8 kind, f64 upTo) {
    if (y < 0 || y >= CHUNK_SIZE_Y) return;
    const i32 cx = wx >> 5, cz = wz >> 5;
    const u8 lx = (u8)(wx - (cx << 5)), lz = (u8)(wz - (cz << 5));
    std::lock_guard lk(mtx_);
    auto it = deltas_.find(ChunkCoord{ cx, cz });
    if (it == deltas_.end()) return;
    auto& fl = it->second.flora;
    for (usize i = 0; i < fl.size(); ++i) {
        const FloraMod& m = fl[i];
        if (!sameSpot(m, lx, lz, (i16)y, kind)) continue;
        // Только удерживаемую: ещё не отпущенная regrow правка с вышедшим
        // сроком должна дойти до него — построенный чанк ждёт растение.
        if (m.held && m.until <= upTo) {
            fl[i] = fl.back();
            fl.pop_back();
            if (it->second.empty()) deltas_.erase(it);
        }
        return;
    }
}

void WorldDeltaStore::setClock(f64 worldSeconds) {
    std::lock_guard lk(mtx_);
    clock_ = worldSeconds;
}

f64 WorldDeltaStore::clock() const {
    std::lock_guard lk(mtx_);
    return clock_;
}

bool WorldDeltaStore::floraModAt(i32 wx, i32 y, i32 wz, u8 kind, u8& variant, f64& until) const {
    if (y < 0 || y >= CHUNK_SIZE_Y) return false;
    const i32 cx = wx >> 5, cz = wz >> 5;
    const u8 lx = (u8)(wx - (cx << 5)), lz = (u8)(wz - (cz << 5));
    std::lock_guard lk(mtx_);
    auto it = deltas_.find(ChunkCoord{ cx, cz });
    if (it == deltas_.end()) return false;
    for (const FloraMod& m : it->second.flora)
        if (sameSpot(m, lx, lz, (i16)y, kind)) {
            variant = m.variant;
            until = m.until;
            return true;
        }
    return false;
}

bool WorldDeltaStore::blockModAt(i32 wx, i32 wy, i32 wz, u16& block) const {
    if (wy < 0 || wy >= CHUNK_SIZE_Y) return false;
    const i32 cx = wx >> 5, cz = wz >> 5;
    const u32 index = linearIndex(wx - (cx << 5), wy, wz - (cz << 5));
    std::lock_guard lk(mtx_);
    auto it = deltas_.find(ChunkCoord{ cx, cz });
    if (it == deltas_.end()) return false;
    for (const BlockMod& m : it->second.mods)
        if (m.index == index) {
            block = m.block;
            return true;
        }
    return false;
}

void WorldDeltaStore::updateNextDue() {
    nextDue_ = NEVER;
    for (const auto& [_, d] : deltas_)
        for (const FloraMod& m : d.flora)
            if (!m.held) nextDue_ = std::min(nextDue_, m.until);
}

void WorldDeltaStore::regrow(f64 now, std::vector<FloraRegrowth>& due) {
    due.clear();
    std::lock_guard lk(mtx_);
    clock_ = now;
    if (now < nextDue_) return;
    for (auto it = deltas_.begin(); it != deltas_.end();) {
        auto& fl = it->second.flora;
        for (usize i = 0; i < fl.size();) {
            FloraMod& m = fl[i];
            if (m.held || m.until > now) { ++i; continue; }
            // Чанк с загрузки не строился — и отросшее встанет из зерна.
            if (m.origKnown) {
                FloraRegrowth r;
                r.wx = it->first.x * CHUNK_SIZE + m.lx;
                r.wz = it->first.z * CHUNK_SIZE + m.lz;
                r.y = m.y;
                r.kind = m.kind;
                r.variant = m.orig;
                due.push_back(r);
            }
            // Держат — растение отросло, а правка остаётся до releaseFlora.
            if (keep_ && keep_(it->first.x * CHUNK_SIZE + m.lx, m.y, it->first.z * CHUNK_SIZE + m.lz, m.kind)) {
                m.held = true;
                ++i;
                continue;
            }
            fl[i] = fl.back();
            fl.pop_back();
        }
        if (it->second.empty()) it = deltas_.erase(it);
        else ++it;
    }
    updateNextDue();
    // Порядок — по месту, а не по обходу хеш-таблицы.
    std::sort(due.begin(), due.end(), [](const FloraRegrowth& a, const FloraRegrowth& b) {
        if (a.wx != b.wx) return a.wx < b.wx;
        if (a.wz != b.wz) return a.wz < b.wz;
        if (a.y != b.y) return a.y < b.y;
        return a.kind < b.kind;
    });
}

void WorldDeltaStore::clearAll() {
    std::lock_guard lk(mtx_);
    deltas_.clear();
    nextDue_ = NEVER;
}

void WorldDeltaStore::applyTo(world::ChunkCoord coord, world::Chunk& chunk) {
    std::lock_guard lk(mtx_);
    auto it = deltas_.find(coord);
    if (it == deltas_.end()) return;

    // Правки ложатся в черновик генерации (Chunk::draft): их зовут
    // источником правок, пока чанк ещё не сжат в слои.
    auto& mods = it->second.mods;
    world::Chunk::Draft* vox = mods.empty() ? nullptr : &chunk.draft();
    for (usize i = 0; i < mods.size();) {
        BlockMod& m = mods[i];
        u16& voxel = (*vox)[m.index];
        // Что здесь сгенерировал мир — теперь известно. Правка из
        // сохранения, совпавшая с ним, — не правка: например, мир
        // сохранили до того, как игрок вернул блок на место.
        if (m.orig == UNKNOWN) m.orig = voxel;
        if (m.block == m.orig) {
            mods[i] = mods.back();
            mods.pop_back();
            continue;
        }
        voxel = m.block;
        ++i;
    }

    // Растения: та же запись, что поставил генератор, — по месту и
    // виду. Её нет — генератор здесь больше не сажает, и правке
    // делать нечего.
    auto& fl = it->second.flora;
    for (usize i = 0; i < fl.size();) {
        FloraMod& m = fl[i];
        world::FloraInstance* inst = nullptr;
        for (world::FloraInstance& f : chunk.flora)
            if (sameSpot(m, f.lx, f.lz, f.y, (u8)f.kind)) { inst = &f; break; }
        if (inst && !m.origKnown) {
            m.orig = inst->variant;
            m.origKnown = true;
        }
        if (!inst || m.variant == m.orig) {
            fl[i] = fl.back();
            fl.pop_back();
            continue;
        }
        // Срок вышел — растение отросло, правку лишь держат.
        if (!m.held && m.until > clock_) inst->variant = m.variant;
        ++i;
    }
    if (it->second.empty()) deltas_.erase(it);
}

WorldDeltaStore::~WorldDeltaStore() {
    if (!anchor_) return;
    std::lock_guard lk(anchor_->m);
    anchor_->store = nullptr;
}

void WorldDeltaStore::attach(world::VoxelWorld& world) {
    if (!anchor_) {
        anchor_ = std::make_shared<Anchor>();
        anchor_->store = this;
    }
    const std::shared_ptr<Anchor> a = anchor_;
    world.setBlockModifyCallback([a](i32 wx, i32 wy, i32 wz, u16 newId, u16 oldId) {
        std::lock_guard lk(a->m);
        if (a->store) a->store->recordBlock(wx, wy, wz, newId, oldId);
    });
    world.setFloraModifyCallback([a](i32 wx, i32 y, i32 wz, world::FloraKind kind, u8 variant,
                                     u8 oldVariant, f64 hold) {
        std::lock_guard lk(a->m);
        return !a->store || a->store->recordFlora(wx, y, wz, (u8)kind, variant, oldVariant, hold);
    });
    world.setChunkDeltaSource([a](world::ChunkCoord c, world::Chunk& chunk) {
        std::lock_guard lk(a->m);
        if (a->store) a->store->applyTo(c, chunk);
    });
}

std::vector<world::ChunkCoord> WorldDeltaStore::chunks() const {
    std::vector<world::ChunkCoord> out;
    {
        std::lock_guard lk(mtx_);
        out.reserve(deltas_.size());
        for (const auto& [coord, delta] : deltas_) out.push_back(coord);
    }
    std::sort(out.begin(), out.end(), [](const ChunkCoord& a, const ChunkCoord& b) {
        return a.x != b.x ? a.x < b.x : a.z < b.z;
    });
    return out;
}

void WorldDeltaStore::write(ByteWriter& w) const {
    write(w, chunks());
}

void WorldDeltaStore::write(ByteWriter& w, const std::vector<world::ChunkCoord>& coords) const {
    std::lock_guard lk(mtx_);
    // Пустых чанков в хранилище не бывает: правка, вернувшая клетку к
    // исходному, удаляет себя, а с последней правкой уходит и чанк.
    u32 present = 0;
    for (const ChunkCoord& c : coords) present += deltas_.count(c) ? 1u : 0u;
    w.varU32(present);

    std::vector<BlockMod> mods;
    std::vector<FloraMod> flora;
    for (const ChunkCoord& c : coords) {
        auto it = deltas_.find(c);
        if (it == deltas_.end()) continue;
        w.writeI32(c.x);
        w.writeI32(c.z);
        mods = it->second.mods;
        std::sort(mods.begin(), mods.end(),
                  [](const BlockMod& a, const BlockMod& b) { return a.index < b.index; });
        w.varU32((u32)mods.size());
        for (const auto& m : mods) {
            w.varU32(m.index);
            w.writeU16(m.block);
        }
        // Растения — по месту; срок — время мира, когда отрастут.
        flora = it->second.flora;
        std::sort(flora.begin(), flora.end(), floraBefore);
        w.varU32((u32)flora.size());
        for (const auto& m : flora) {
            w.writeU8(m.lx);
            w.writeU8(m.lz);
            w.writeU16((u16)m.y);
            w.writeU8(m.kind);
            w.writeU8(m.variant);
            w.writeF64(m.until);
        }
    }
}

bool WorldDeltaStore::read(ByteReader& r) {
    clearAll();
    return readMore(r);
}

bool WorldDeltaStore::readMore(ByteReader& r) {
    std::unordered_map<world::ChunkCoord, ChunkDelta, world::ChunkCoordHash> parsed;

    u32 chunkCount = 0;
    if (!r.varU32v(chunkCount)) return false;
    if (chunkCount > 100000u) {
        LOGE("WorldDelta: слишком много чанков: %u", chunkCount);
        return false;
    }

    for (u32 i = 0; i < chunkCount; ++i) {
        ChunkDelta d;
        if (!r.i32v(d.coord.x)) return false;
        if (!r.i32v(d.coord.z)) return false;

        u32 modCount = 0;
        if (!r.varU32v(modCount)) return false;
        if (modCount > 200000u) {
            LOGE("WorldDelta: слишком много модификаций: %u", modCount);
            return false;
        }
        d.mods.reserve(modCount);

        for (u32 j = 0; j < modCount; ++j) {
            BlockMod m;
            if (!r.varU32v(m.index)) return false;
            if (m.index >= (u32)(CHUNK_SIZE_Y * CHUNK_SIZE * CHUNK_SIZE)) return false;
            if (!r.u16v(m.block))    return false;
            m.orig = UNKNOWN;
            d.mods.push_back(m);
        }

        u32 floraCount = 0;
        if (!r.varU32v(floraCount)) return false;
        if (floraCount > FLORA_MODS_MAX) {
            LOGE("WorldDelta: слишком много правок растений: %u", floraCount);
            return false;
        }
        d.flora.reserve(floraCount);
        for (u32 j = 0; j < floraCount; ++j) {
            FloraMod m;
            u16 y = 0;
            if (!r.u8v(m.lx) || !r.u8v(m.lz) || !r.u16v(y) || !r.u8v(m.kind) ||
                !r.u8v(m.variant) || !r.f64v(m.until))
                return false;
            m.y = (i16)y;
            if (m.lx >= CHUNK_SIZE || m.lz >= CHUNK_SIZE) return false;
            if (m.y < 0 || m.y >= CHUNK_SIZE_Y) return false;
            if (!std::isfinite(m.until)) return false;
            m.origKnown = false;
            d.flora.push_back(m);
        }
        if (!d.empty()) parsed[d.coord] = std::move(d);
    }
    std::lock_guard lk(mtx_);
    for (auto& [coord, d] : parsed) deltas_[coord] = std::move(d);
    updateNextDue();
    return true;
}

usize WorldDeltaStore::totalMods() const {
    std::lock_guard lk(mtx_);
    usize total = 0;
    for (const auto& [_, d] : deltas_) total += d.mods.size();
    return total;
}

usize WorldDeltaStore::totalFloraMods() const {
    std::lock_guard lk(mtx_);
    usize total = 0;
    for (const auto& [_, d] : deltas_) total += d.flora.size();
    return total;
}

usize WorldDeltaStore::chunkCount() const {
    std::lock_guard lk(mtx_);
    return deltas_.size();
}

} // namespace save
