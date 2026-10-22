/**
 * @file save_npc.cpp
 * @brief Сохранения: бинарный формат, сжатие, дельты мира, слоты.
 */
#include "save_npc.h"
#include "../core/log.h"

#include <utility>
#include <vector>

namespace save {

/// Разумный потолок на чтении. Не ограничение игры, а защита от
/// битого файла: ключей ровно столько, сколько тайников вскрыто и
/// боссов побеждено.
static constexpr u32 MAX_KEYS = 200000;

namespace {

/// Список ключей: число и сами ключи. Один формат на всё, что в мире
/// уже случилось: вскрытые тайники, побеждённые боссы.
void writeKeys(ByteWriter& w, const std::vector<u64>& keys) {
    w.varU32((u32)keys.size());
    for (u64 k : keys) w.writeU64(k);
}

bool readKeys(ByteReader& r, std::vector<u64>& keys) {
    u32 count = 0;
    if (!r.varU32v(count)) return false;
    if (count > MAX_KEYS) return false;
    keys.clear();
    keys.reserve(count);
    for (u32 i = 0; i < count; ++i) {
        u64 k = 0;
        if (!r.u64v(k)) return false;
        keys.push_back(k);
    }
    return true;
}

} // namespace

void serializeTreasures(ByteWriter& w, const hazards::TreasureKeeper& keeper) {
    writeKeys(w, keeper.openedKeys());
}

bool deserializeTreasures(ByteReader& r, hazards::TreasureKeeper& keeper) {
    std::vector<u64> keys;
    if (!readKeys(r, keys)) return false;
    keeper.setOpenedKeys(std::move(keys));
    return true;
}

void serializeBosses(ByteWriter& w, const mobs::Spawner* spawner) {
    static const std::vector<u64> none;
    writeKeys(w, spawner ? spawner->defeatedBosses() : none);
}

bool deserializeBosses(ByteReader& r, mobs::Spawner* spawner) {
    std::vector<u64> keys;
    if (!readKeys(r, keys)) return false;
    if (spawner) spawner->setDefeatedBosses(std::move(keys));
    return true;
}

void serializeSprung(ByteWriter& w, const mobs::Spawner* spawner) {
    writeKeys(w, spawner ? spawner->sprungKeys() : std::vector<u64>{});
}

bool deserializeSprung(ByteReader& r, mobs::Spawner* spawner) {
    std::vector<u64> keys;
    if (!readKeys(r, keys)) return false;
    if (spawner) spawner->setSprungKeys(std::move(keys));
    return true;
}

void serializeGarrisons(ByteWriter& w, const mobs::Spawner* spawner, const ecs::Registry& reg) {
    writeKeys(w, spawner ? spawner->clearedGarrisons(reg) : std::vector<u64>{});
    // Павшие по местам: место и маска его сидений.
    const std::vector<std::pair<u64, u64>> slain =
        spawner ? spawner->slainGarrisonSeats(reg) : std::vector<std::pair<u64, u64>>{};
    w.varU32((u32)slain.size());
    for (const auto& [place, mask] : slain) {
        w.writeU64(place);
        w.writeU64(mask);
    }
}

bool deserializeGarrisons(ByteReader& r, mobs::Spawner* spawner, ecs::Registry& reg) {
    std::vector<u64> keys;
    if (!readKeys(r, keys)) return false;
    u32 count = 0;
    if (!r.varU32v(count) || count > MAX_KEYS) return false;
    std::vector<std::pair<u64, u64>> slain;
    slain.reserve(count);
    for (u32 i = 0; i < count; ++i) {
        u64 place = 0, mask = 0;
        if (!r.u64v(place) || !r.u64v(mask)) return false;
        slain.emplace_back(place, mask);
    }
    if (spawner) spawner->setGarrisons(std::move(keys), std::move(slain), reg);
    return true;
}

} // namespace save
