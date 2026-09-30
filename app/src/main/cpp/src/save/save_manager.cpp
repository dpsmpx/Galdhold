/**
 * @file save_manager.cpp
 * @brief Сохранения: бинарный формат, сжатие, дельты мира, слоты.
 */
#include "save_manager.h"
#include "../world/world_spec.h"
#include "save_player.h"
#include "save_npc.h"
#include "save_inventory.h"
#include "../core/log.h"
#include "../ecs/components.h"
#include "../progression/progression.h"
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

namespace save {

void SaveManager::init(const char* baseDir) {
    slotMgr_.init(baseDir);
    initialized_ = true;
}

SaveStatus SaveManager::save(const SaveSlot& slot,
                             world::ChunkManager& world,
                             ecs::Registry& registry,
                             ecs::Entity playerEntity,
                             const WorldDeltaStore& deltas,
                             u64 worldSeed,
                             u32 playtimeSec,
                             const world::DayCycle& day,
                             const npc::NpcSpawner& npcSpawner,
                             const hazards::TreasureKeeper& treasures,
                             const char* worldName,
                             const mobs::Spawner* mobSpawner)
{
    if (!initialized_) return SaveStatus::WriteError;
    // Воксели не сохраняются: мир восстанавливается из зерна, а
    // изменения игрока — из дельт. Ссылка нужна ради seed в шапке.
    (void)world;

    ByteWriter body;
    body.reserve(256 * 1024);

    // Время суток идёт первым: короткое поле фиксированного размера,
    // его удобно читать, не разбирая остальное тело.
    body.writeF32(day.rawTime());
    body.writeU32(day.day());

    serializePlayer(body, registry, playerEntity);
    deltas.write(body);
    serializeSettlements(body, npcSpawner);
    serializeTreasures(body, treasures);
    serializeBosses(body, mobSpawner);
    serializePickups(body, registry);

    // Файл — движковый (save_file.h): заголовок, сжатие, сумма,
    // атомарная запись. Здесь — только то, что в нём лежит.
    SaveFileHeader head;
    head.version     = SAVE_VERSION;
    head.profile     = slot.profile();
    head.slot        = slot.slot();
    head.seed        = worldSeed;
    head.timestampMs = (u64)std::time(nullptr) * 1000ULL;
    head.playtimeSec = playtimeSec;
    const std::string path = slot.dataPath();
    u32 checksum = 0;
    if (const SaveStatus st = writeSaveFile(path, head, body.data(), &checksum);
        st != SaveStatus::Ok)
        return st;

    SlotMeta meta{};
    meta.exists       = true;
    meta.version      = SAVE_VERSION;
    meta.profileId    = slot.profile();
    meta.slotId       = slot.slot();
    meta.seed         = worldSeed;
    meta.timestampMs  = head.timestampMs;
    meta.playtimeSec  = playtimeSec;
    meta.slotChecksum = checksum;

    if (auto* prog = registry.get<progression::Progression>(playerEntity)) {
        meta.playerLevel = prog->level;
    }
    // Имя мира даёт игрок. Своего здесь нет и быть не может: до
    // списка миров имя было одно на всех — «World» и хвост зерна, —
    // и девять слотов в меню различались только этим хвостом.
    if (worldName && worldName[0] != '\0')
        std::snprintf(meta.worldName, sizeof(meta.worldName), "%s", worldName);
    else
        world::defaultWorldName(meta.worldName, sizeof(meta.worldName), worldSeed);
    std::snprintf(meta.playerName, sizeof(meta.playerName), "Adventurer");

    if (!slot.writeMeta(meta)) return SaveStatus::WriteError;

    LOGI("Save OK: %s  body=%zu  delta_chunks=%zu  mods=%zu",
         path.c_str(), body.size(), deltas.chunkCount(), deltas.totalMods());

    return SaveStatus::Ok;
}

SaveStatus SaveManager::load(const SaveSlot& slot,
                             world::ChunkManager& world,
                             ecs::Registry& registry,
                             ecs::Entity playerEntity,
                             WorldDeltaStore& deltas,
                             u64* outSeed,
                             u32* outPlaytimeSec,
                             world::DayCycle* outDay,
                             npc::NpcSpawner& npcSpawner,
                             hazards::TreasureKeeper& treasures,
                             mobs::Spawner* mobSpawner)
{
    if (!initialized_) return SaveStatus::ReadError;

    const std::string path = slot.dataPath();
    SaveFileHeader head;
    std::vector<u8> body;
    if (const SaveStatus st = readSaveFile(path, SAVE_VERSION, head, body);
        st != SaveStatus::Ok)
        return st;
    const u64 seed     = head.seed;
    const u32 playtime = head.playtimeSec;

    // ============================================================
    // Phase 15: проверка seed
    // Если seed из сейва не совпадает с seed мира — сейв непригоден.
    // ============================================================
    if (world.seed() != seed) {
        LOGE("Save: seed mismatch (file=%llX world=%llX)",
             (unsigned long long)seed,
             (unsigned long long)world.seed());
        return SaveStatus::CorruptedData;
    }

    ByteReader br(body);

    // Время суток — в том же порядке, что и при записи.
    f32 timeOfDay = 0.3f;
    u32 dayNumber = 0;
    if (!br.f32v(timeOfDay) || !br.u32v(dayNumber)) {
        return SaveStatus::CorruptedData;
    }
    if (outDay) outDay->setRaw(timeOfDay, dayNumber);

    if (!deserializePlayer(br, registry, playerEntity)) {
        LOGE("Save: player deserialize failed");
        return SaveStatus::CorruptedData;
    }

    if (!deltas.read(br)) {
        LOGE("Save: world delta deserialize failed");
        return SaveStatus::CorruptedData;
    }

    if (!deserializeSettlements(br, npcSpawner)) {
        LOGE("Save: npc deserialize failed");
        return SaveStatus::CorruptedData;
    }

    if (!deserializeTreasures(br, treasures)) {
        LOGE("Save: treasure deserialize failed");
        return SaveStatus::CorruptedData;
    }

    if (!deserializeBosses(br, mobSpawner)) {
        LOGE("Save: boss deserialize failed");
        return SaveStatus::CorruptedData;
    }

    if (!deserializePickups(br, registry)) {
        LOGE("Save: pickups deserialize failed");
        return SaveStatus::CorruptedData;
    }

    // Правки сохранения — в мир. Изменённые чанки НЕ строятся здесь
    // все разом, где бы они ни лежали: каждый получит свои правки,
    // когда до него дойдёт генерация. Заново строятся только те, что
    // уже в памяти, — в их вокселях лежат правки прежней сессии, и
    // тех в загруженном сейве может не быть.
    deltas.attach(world);
    world.regenerateLoaded();

    if (outSeed)        *outSeed = seed;
    if (outPlaytimeSec) *outPlaytimeSec = playtime;

    LOGI("Load OK: %s  seed=%llX  playtime=%us  delta_chunks=%zu  mods=%zu",
         path.c_str(),
         (unsigned long long)seed, playtime,
         deltas.chunkCount(), deltas.totalMods());

    return SaveStatus::Ok;
}

SaveStatus SaveManager::peekMeta(const SaveSlot& slot, SlotMeta& out) const {
    if (slot.readMeta(out)) {
        out.exists = true;
        return SaveStatus::Ok;
    }
    return SaveStatus::FileNotFound;
}

} // namespace save