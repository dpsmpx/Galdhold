/**
 * @file identity.h
 * @brief Ключи идентичности Galdhold: иерархия «мир → регион →
 * поселение → постройка → комната», «… → житель» и «мир → существо»,
 * «мир → встреча».
 *
 * «Одинаковый облик ≠ одинаковая игра» (ROADMAP, «Уникальность мест и
 * встреч»): у двух деревень одного стиля, двух волков, двух боссов
 * одного вида — разные обстоятельства, роль и поведение. Профиль вещи —
 * не запись, а функция её ключа: бросок sim::randomKey по ключу вещи и
 * аспекту (что решаем — поток content::RandomStream). В сохранении
 * ничего не прибавляется: профиль считается заново из того же ключа у
 * любого, кто его спрашивает, в любом порядке и после загрузки.
 *
 * Ключ ребёнка выводится из ключа родителя (identityKey): профиль
 * ребёнка может читать профиль родителя — суровый край даёт деревне
 * больше стражи, — но связь одна, эта функция, а не второй генератор.
 * Номера уровней — навсегда за своим уровнем, как потоки: сдвинь их, и
 * та же деревня получит другой профиль.
 *
 * Откуда номера вещей — из уже существующих ключей, новых не заводится:
 * регион — world::regionOfCell, поселение — settlement::SettlementId,
 * постройка — номер дома в базе поселения, житель —
 * npc::npcPersistentKey, существо — ключ решения о его появлении,
 * встреча с боссом — ключ места подземелья (mobs::Spawner::siteKey).
 * Цепочка «регион → поселение → постройка» — через родителя; житель,
 * существо и встреча — от мира: их номера уже уникальны в мире.
 */
#pragma once
#include "../core/types.h"
#include "random_streams.h"
#include "../settlement/event.h"
#include "../sim/keyed_random.h"
#include "../world/region.h"

namespace content {

/// Уровень иерархии — «поток» связи родителя с ребёнком.
enum IdentityLevel : u32 {
    ID_REGION     = 1,   ///< номер — regionId(rx, rz)
    ID_SETTLEMENT = 2,   ///< номер — SettlementId
    ID_BUILDING   = 3,   ///< номер — номер дома в поселении
    ID_RESIDENT   = 4,   ///< номер — постоянный ключ жителя
    ID_CREATURE   = 5,   ///< номер — ключ появления существа
    ID_ENCOUNTER  = 6,   ///< номер — ключ места встречи (подземелья)
    ID_ROOM       = 7,   ///< номер — комната в постройке (world::roomKey)
};

/// Ключ ребёнка: из ключа родителя, уровня и номера ребёнка на уровне.
/// Такт не участвует — профиль вещи от времени не зависит; что с ней
/// случилось, решают обстоятельства, а не профиль.
constexpr u64 identityKey(u64 parent, IdentityLevel level, u64 id) {
    return sim::randomKey(parent, IDENTITY_STREAM_BASE | (u32)level, id, 0);
}

/// Бросок аспекта профиля: что решаем (поток) и, если бросков у аспекта
/// несколько, — какой по счёту. Тот же ключ — тот же ответ.
constexpr u64 aspectOf(u64 identity, u32 stream, u64 what = 0) {
    return sim::randomKey(identity, stream, 0, 0, what);
}

/// Корень — мир: всё остальное выводится из его зерна.
constexpr u64 worldIdentity(u64 seed) { return sim::mix64(seed ^ 0x1D1D1D1D1D1D1D1Dull); }

constexpr u64 regionIdentity(u64 seed, i32 rx, i32 rz) {
    return identityKey(worldIdentity(seed), ID_REGION, ((u64)(u32)rx << 32) | (u64)(u32)rz);
}

/// Поселение — ребёнок своего региона.
constexpr u64 settlementIdentity(u64 seed, settlement::SettlementId id) {
    const i32 sx = (i32)(u32)(id >> 32), sz = (i32)(u32)id;
    return identityKey(regionIdentity(seed, world::regionOfCell(sx), world::regionOfCell(sz)),
                       ID_SETTLEMENT, id);
}

/// Постройка — номер дома в поселении.
constexpr u64 buildingIdentity(u64 seed, settlement::SettlementId id, u32 house) {
    return identityKey(settlementIdentity(seed, id), ID_BUILDING, house);
}

/// Житель — по постоянному ключу (npc::npcPersistentKey): ключ уже
/// несёт родное поселение и номер, а родитель здесь — мир, а не
/// поселение, где житель живёт сейчас. Пришлый от соседа (шаг 4.7) —
/// тот же человек с тем же профилем; что ему велит новое поселение,
/// читается из профиля поселения отдельно.
constexpr u64 residentIdentity(u64 seed, u64 residentKey) {
    return identityKey(worldIdentity(seed), ID_RESIDENT, residentKey);
}

/// Существо — от мира по ключу решения о появлении: ни регион, ни чанк
/// в ключе не нужны — они уже в ключе появления.
constexpr u64 creatureIdentity(u64 seed, u64 spawnKey) {
    return identityKey(worldIdentity(seed), ID_CREATURE, spawnKey);
}

/// Встреча — место подземелья: тот же босс в том же подземелье — тот же
/// бой у любого участника и после загрузки.
constexpr u64 encounterIdentity(u64 seed, u64 siteKey) {
    return identityKey(worldIdentity(seed), ID_ENCOUNTER, siteKey);
}

} // namespace content
