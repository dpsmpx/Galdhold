/**
 * @file save_manager.cpp
 * @brief Сохранения: бинарный формат, сжатие, дельты мира, слоты.
 */
#include "save_manager.h"
#include "world_catalog.h"
#include "../world/world_spec.h"
#include "save_player.h"
#include "save_npc.h"
#include "save_inventory.h"
#include "../core/log.h"
#include "../config/localization.h"
#include "../ecs/components.h"
#include "../progression/progression.h"
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace save {

config::StrKey problemText(SaveStatus st, bool writing) {
    using config::StrKey;
    // Записанное не разобралось бы при загрузке — мир не записан,
    // прежнее сохранение цело (SAVE-004).
    if (writing) return st == SaveStatus::CorruptedData ? StrKey::Save_WriteUnreadable
                                                        : StrKey::Save_WriteFailed;
    switch (st) {
        case SaveStatus::FileNotFound:       return StrKey::Save_LoadNotFound;
        case SaveStatus::UnsupportedVersion: return StrKey::Save_LoadOtherVersion;
        case SaveStatus::ReadError:          return StrKey::Save_LoadReadError;
        case SaveStatus::BadMagic:
        case SaveStatus::CorruptedData:
        case SaveStatus::ChecksumMismatch:
        case SaveStatus::WriteError:
        case SaveStatus::Ok:                 break;
    }
    return StrKey::Save_LoadDamaged;
}

config::StrKey transferText(TransferStatus st) {
    using config::StrKey;
    switch (st) {
        case TransferStatus::NoSource:   return StrKey::Transfer_NoSource;
        case TransferStatus::NoTarget:   return StrKey::Transfer_NoTarget;
        case TransferStatus::ReadError:  return StrKey::Transfer_ReadError;
        case TransferStatus::WriteError: return StrKey::Transfer_WriteError;
        case TransferStatus::TooLarge:   return StrKey::Transfer_TooLarge;
        case TransferStatus::TargetBusy: return StrKey::Transfer_TargetBusy;
        case TransferStatus::OtherVersion: return StrKey::Transfer_OtherVersion;
        case TransferStatus::BadFile:
        case TransferStatus::Ok:         break;
    }
    return StrKey::Transfer_BadFile;
}

void SaveManager::init(const char* baseDir) {
    // Список слотов знает версию формата игры: мир другой версии
    // помечается в нём заранее, а не только при попытке открыть.
    slotMgr_.init(baseDir, SAVE_VERSION);
    initialized_ = true;
}

namespace {

/// Регион каталога — квадрат REGION_CHUNKS × REGION_CHUNKS чанков.
constexpr i32 REGION_SHIFT = 5;   // 32 чанка, 1024 блока
static_assert((1 << REGION_SHIFT) == REGION_CHUNKS, "регион — степень двойки");
/// Поселение — супер-чанк 8 × 8 чанков (npc::NpcSpawner).
constexpr i32 SETTLEMENT_SHIFT = 3;

std::string regionName(i32 rx, i32 rz) {
    char buf[48];
    std::snprintf(buf, sizeof(buf), "region_%d_%d", rx, rz);
    return buf;
}

bool parseRegion(const std::string& name, i32& rx, i32& rz) {
    char tail = 0;
    return std::sscanf(name.c_str(), "region_%d_%d%c", &rx, &rz, &tail) == 2 &&
           regionName(rx, rz) == name;
}

std::string participantName(sim::ParticipantId id) {
    return "participant_" + std::to_string(id);
}

constexpr const char* WORLD_PART = "world";

} // namespace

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

    std::vector<CatalogPart> parts;

    // ---- Мир целиком: время, тайники, боссы, предметы на земле ----
    {
        ByteWriter w;
        w.writeF32(day.rawTime());
        w.writeU32(day.day());
        serializeTreasures(w, treasures);
        serializeBosses(w, mobSpawner);
        serializeSprung(w, mobSpawner);
        serializeGarrisons(w, mobSpawner, registry);
        serializePickups(w, registry);
        parts.push_back({ WORLD_PART, std::move(w.data()) });
    }

    // ---- Участники: пока один — хозяин мира ----
    {
        ByteWriter w;
        serializePlayer(w, registry, playerEntity);
        parts.push_back({ participantName(sim::HOST_PARTICIPANT), std::move(w.data()) });
    }

    // ---- Регионы: правки вокселей и поселения, в которые вмешались ----
    //
    // Порядок регионов и содержимого — по координатам: одно и то же
    // состояние даёт одни и те же байты, и неизменный регион каталог
    // не переписывает.
    std::map<std::pair<i32, i32>, std::pair<std::vector<world::ChunkCoord>,
                                            std::vector<settlement::SettlementId>>> regions;
    for (const world::ChunkCoord& c : deltas.chunks())
        regions[{ c.x >> REGION_SHIFT, c.z >> REGION_SHIFT }].first.push_back(c);
    const settlement::Settlements& settlements = npcSpawner.settlements();
    for (settlement::SettlementId id : settlements.saved()) {
        const i32 shift = REGION_SHIFT - SETTLEMENT_SHIFT;
        regions[{ settlement::settlementX(id) >> shift, settlement::settlementZ(id) >> shift }]
            .second.push_back(id);
    }
    for (const auto& [r, content] : regions) {
        ByteWriter w;
        deltas.write(w, content.first);
        settlements.write(w, content.second);
        parts.push_back({ regionName(r.first, r.second), std::move(w.data()) });
    }

    SlotMeta meta{};
    meta.exists      = true;
    meta.version     = SAVE_VERSION;
    meta.profileId   = slot.profile();
    meta.slotId      = slot.slot();
    meta.seed        = worldSeed;
    meta.timestampMs = (u64)std::time(nullptr) * 1000ULL;
    meta.playtimeSec = playtimeSec;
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

    // Запись, которая себя не прочитает, — не запись (SAVE-004): части
    // разбираются тем же кодом, что у загрузки (checkParts), до того как
    // лечь на диск. Писатель и читатель разошлись или состояние вышло за
    // предел чтения — мир не пишется, прежнее сохранение цело, игроку —
    // слово. Целость на диске держат хеши и CRC при чтении и прошлое
    // поколение каталога.
    if (const SaveStatus chk = checkParts(parts); chk != SaveStatus::Ok) {
        LOGE("Save: %s — записанное не разобралось бы, мир не записан, прежнее цело",
             slot.path().c_str());
        return SaveStatus::CorruptedData;
    }

    // Каталог — движковый (world_catalog.h): неизменные части не
    // переписываются, манифест держит целостность.
    CatalogWriteStats stats;
    if (const SaveStatus st = writeCatalog(slot.path(), meta, parts, &stats);
        st != SaveStatus::Ok)
        return st;

    LOGI("Save OK: %s  частей %zu: записано %u (%zu байт), прежних %u, убрано файлов %u; "
         "delta_chunks=%zu mods=%zu",
         slot.path().c_str(), parts.size(), stats.written, stats.bytes, stats.kept,
         stats.removed, deltas.chunkCount(), deltas.totalMods());
    return SaveStatus::Ok;
}

namespace {

/// Куда разбираются части сохранения: в живой мир или в черновик.
struct Into {
    ecs::Registry&            registry;
    ecs::Entity               player;
    WorldDeltaStore&          deltas;
    settlement::Settlements&  settlements;
    hazards::TreasureKeeper&  treasures;
    mobs::Spawner*            bosses;
    world::DayCycle*          day;
};

/// Разобрать все части сохранения. Один код и для черновика, и для
/// живого мира: черновик, который читал бы иначе, ничего бы не
/// доказывал.
SaveStatus readParts(const std::vector<CatalogPart>& parts, Into to) {
    const CatalogPart* worldPart = nullptr;
    const CatalogPart* hostPart  = nullptr;
    for (const CatalogPart& p : parts) {
        if (p.name == WORLD_PART) worldPart = &p;
        else if (p.name == participantName(sim::HOST_PARTICIPANT)) hostPart = &p;
    }
    if (!worldPart || !hostPart) {
        LOGE("Save: в каталоге нет мира или хозяина");
        return SaveStatus::CorruptedData;
    }

    {
        ByteReader br(worldPart->body);
        // Время суток — в том же порядке, что и при записи.
        f32 timeOfDay = 0.3f;
        u32 dayNumber = 0;
        if (!br.f32v(timeOfDay) || !br.u32v(dayNumber)) return SaveStatus::CorruptedData;
        if (to.day) to.day->setRaw(timeOfDay, dayNumber);
        if (!deserializeTreasures(br, to.treasures)) {
            LOGE("Save: treasure deserialize failed");
            return SaveStatus::CorruptedData;
        }
        if (!deserializeBosses(br, to.bosses)) {
            LOGE("Save: boss deserialize failed");
            return SaveStatus::CorruptedData;
        }
        if (!deserializeSprung(br, to.bosses)) {
            LOGE("Save: ambush and raid deserialize failed");
            return SaveStatus::CorruptedData;
        }
        if (!deserializeGarrisons(br, to.bosses, to.registry)) {
            LOGE("Save: cleared garrisons deserialize failed");
            return SaveStatus::CorruptedData;
        }
        if (!deserializePickups(br, to.registry)) {
            LOGE("Save: pickups deserialize failed");
            return SaveStatus::CorruptedData;
        }
    }
    {
        ByteReader br(hostPart->body);
        if (!deserializePlayer(br, to.registry, to.player)) {
            LOGE("Save: player deserialize failed");
            return SaveStatus::CorruptedData;
        }
    }

    // Регионы: правки и поселения — к прочитанному.
    to.deltas.clearAll();
    to.settlements.clear();
    for (const CatalogPart& p : parts) {
        if (&p == worldPart || &p == hostPart) continue;
        i32 rx = 0, rz = 0;
        if (!parseRegion(p.name, rx, rz)) {
            LOGE("Save: незнакомая часть «%s»", p.name.c_str());
            return SaveStatus::CorruptedData;
        }
        ByteReader br(p.body);
        if (!to.deltas.readMore(br)) {
            LOGE("Save: world delta deserialize failed (%s)", p.name.c_str());
            return SaveStatus::CorruptedData;
        }
        if (!to.settlements.readMore(br)) {
            LOGE("Save: settlements deserialize failed (%s)", p.name.c_str());
            return SaveStatus::CorruptedData;
        }
    }
    return SaveStatus::Ok;
}

} // namespace

SaveStatus checkParts(const std::vector<CatalogPart>& parts) {
    ecs::Registry scratch;
    const ecs::Entity who = scratch.create();
    WorldDeltaStore deltas;
    settlement::Settlements settlements;
    hazards::TreasureKeeper treasures;
    world::DayCycle day;
    return readParts(parts, Into{ scratch, who, deltas, settlements, treasures, nullptr, &day });
}

SaveStatus SaveManager::read(const SaveSlot& slot, LoadedSave& out) const {
    out = LoadedSave{};
    if (!initialized_) return SaveStatus::ReadError;

    // Весь каталог — до того, как трогать мир: часть, не сошедшаяся с
    // манифестом, отменяет загрузку целиком. Черновик: те же разборщики,
    // что и при загрузке, — часть, которая сошлась с манифестом, но не
    // разбирается (ошибка записи прошлой версии, правка на диске),
    // отбивается здесь, пока живой мир цел.
    auto readGen = [&](bool previous) {
        SaveStatus st = readCatalog(slot.path(), SAVE_VERSION, out.meta, out.parts,
                                    CATALOG_MAX_BYTES, previous);
        if (st == SaveStatus::Ok) st = checkParts(out.parts);
        if (st != SaveStatus::Ok) out.parts.clear();
        return st;
    };
    const SaveStatus st = readGen(false);
    if (st == SaveStatus::Ok) return st;
    LOGW("Save: %s не открывается — %s", slot.path().c_str(), statusString(st));

    // Повреждено — открыть прошлое поколение, если оно цело (SAVE-004).
    // Пропавшая часть или манифест при живом прошлом — тоже повреждение;
    // у пустого слота прошлого нет. Другая версия — не повреждение:
    // прошлое у неё того же формата.
    const bool damaged = st == SaveStatus::CorruptedData || st == SaveStatus::ChecksumMismatch ||
                         st == SaveStatus::BadMagic || st == SaveStatus::ReadError ||
                         st == SaveStatus::FileNotFound;
    if (!damaged || !catalogHasPrevious(slot.path())) return st;
    // Прошлое — того же мира, что текущий манифест, если тот читается:
    // обрыв записи поверх слота другого мира мог оставить прошлым чужой
    // мир, и открыть его вместо своего было бы подменой (проверяющий,
    // 1 ноября 2026).
    SlotMeta cur, prev;
    if (readCatalogMeta(slot.path(), cur) && readCatalogMeta(slot.path(), prev, true) && cur.seed != prev.seed)
        return st;
    if (readGen(true) != SaveStatus::Ok) {
        LOGW("Save: %s — и прошлое поколение не открывается", slot.path().c_str());
        out = LoadedSave{};
        return st;
    }
    LOGW("Save: %s — открыто прошлое поколение", slot.path().c_str());
    out.previous = true;
    return SaveStatus::Ok;
}

bool SaveManager::promotePrevious(const SaveSlot& slot) const {
    return initialized_ && promotePreviousCatalog(slot.path());
}

SaveStatus SaveManager::apply(const LoadedSave& in,
                              world::ChunkManager& world,
                              ecs::Registry& registry,
                              ecs::Entity playerEntity,
                              WorldDeltaStore& deltas,
                              u64* outSeed,
                              u32* outPlaytimeSec,
                              world::DayCycle* outDay,
                              npc::NpcSpawner& npcSpawner,
                              hazards::TreasureKeeper& treasures,
                              mobs::Spawner* mobSpawner) const
{
    if (!initialized_) return SaveStatus::ReadError;
    const SlotMeta& meta = in.meta;

    // ============================================================
    // Phase 15: проверка seed
    // Если seed из сейва не совпадает с seed мира — сейв непригоден.
    // ============================================================
    if (world.seed() != meta.seed) {
        LOGE("Save: seed mismatch (file=%llX world=%llX)",
             (unsigned long long)meta.seed,
             (unsigned long long)world.seed());
        return SaveStatus::CorruptedData;
    }

    if (const SaveStatus st = readParts(in.parts,
            Into{ registry, playerEntity, deltas, npcSpawner.settlements(),
                  treasures, mobSpawner, outDay });
        st != SaveStatus::Ok)
        return st;

    // Часы хранилища — те, что в сохранении, до того, как чанки
    // заново строятся: правка растения с вышедшим к ним сроком на чанк
    // не ложится (WorldDeltaStore::applyTo), и по чужим часам прежней
    // сессии растение встало бы не тем.
    if (outDay) deltas.setClock(outDay->worldSeconds());

    // Правки сохранения — в мир. Изменённые чанки НЕ строятся здесь
    // все разом, где бы они ни лежали: каждый получит свои правки,
    // когда до него дойдёт генерация. Заново строятся только те, что
    // уже в памяти, — в их вокселях лежат правки прежней сессии, и
    // тех в загруженном сейве может не быть.
    deltas.attach(world);
    world.regenerateLoaded();

    if (outSeed)        *outSeed = meta.seed;
    if (outPlaytimeSec) *outPlaytimeSec = meta.playtimeSec;

    LOGI("Load OK: seed=%llX  playtime=%us  частей %zu  delta_chunks=%zu  mods=%zu",
         (unsigned long long)meta.seed, meta.playtimeSec, in.parts.size(),
         deltas.chunkCount(), deltas.totalMods());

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
    LoadedSave in;
    if (const SaveStatus st = read(slot, in); st != SaveStatus::Ok) return st;
    return apply(in, world, registry, playerEntity, deltas, outSeed, outPlaytimeSec,
                 outDay, npcSpawner, treasures, mobSpawner);
}

SaveStatus SaveManager::peekMeta(const SaveSlot& slot, SlotMeta& out) const {
    if (slot.readMeta(out)) {
        out.exists = true;
        return SaveStatus::Ok;
    }
    return SaveStatus::FileNotFound;
}

} // namespace save
