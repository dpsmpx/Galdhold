/**
 * @file interiors.h
 * @brief Дом деревни изнутри: кто в каком доме живёт и что у него стоит.
 *
 * Одно правило «дом ↔ житель» на двоих (ROADMAP, «Наполнение
 * интерьеров», шаг 4): генератор мира ставит по нему вещи в доме,
 * поселение (settlement::baseline) — жителей в дома. Правило — код
 * генератора: оно не читает контент, и мир по зерну один и тот же,
 * загружен контент или нет (DECISIONS, Р2, Р8).
 *
 * Список жителей деревни (villageRoster) — тот же, по которому
 * поселение заводит записи жителей, в том же порядке: номер в списке —
 * номер жителя в базе (npc::npcPersistentKey). Хозяин дома
 * (houseOwners) — номер в этом списке. Дом обставляется по хозяину
 * (furnishPlan): у кузнеца — стойка с инструментом, бочка и ящик, у
 * знахаря — полка и травы на столе, у старосты — книги, у торговца —
 * товар; у всех — где спать. Обстановка берёт комнату (Room), а не
 * дом деревни: генератор структур заменят уникальными строениями, и
 * он позовёт её для своих комнат. Набор групп и места — по ключу постройки
 * (content::buildingIdentity): разные дома одного хозяина различаются
 * составом, а тот же мир — тот же дом.
 *
 * Вещь — блок world::PROP_* (block_types.h); что она такое и где ей
 * можно стоять — каталог content/props.toml (prop_catalog.h): что
 * генератор ставит вещь только туда, проверяют тесты, а сам генератор
 * каталог не читает.
 */
#pragma once
#include "features.h"
#include <vector>

namespace world {

/// Кто живёт в доме — его место в деревне.
enum class Household : u8 {
    Elder = 0,    ///< староста
    Trader,
    Smith,
    Healer,
    Guard,
    // Селяне — по ремеслу с рождения (settlerCraft).
    Farmer,
    Woodcutter,
    Miner,
    Hunter,
    /// Дом без хозяина — амбар деревни: ящики, бочки, мешки.
    Store,
    Count
};

const char* householdName(Household h);

/// Селянин ли это (а не староста, торговец, кузнец, лекарь, страж).
inline bool isSettler(Household h) { return h >= Household::Farmer && h <= Household::Hunter; }

/// Ремесло селянина с рождения: доли по укладу деревни, бросок — по
/// поселению (sx, sz) и номеру жителя.
Household settlerCraft(VillageStyle style, u64 worldSeed, i32 sx, i32 sz, u32 index);

/// Жители деревни в ячейке (sx, sz) по порядку: староста, торговцы,
/// кузнецы, лекарь, стража, селяне. Номер в списке — номер жителя в
/// базе поселения. Пусто — деревни нет.
void villageRoster(const VillageSite& v, i32 sx, i32 sz, u64 worldSeed,
                   std::vector<Household>& out);

/// Нет хозяина: дом — амбар, или дома на участке нет.
constexpr i32 NO_OWNER = -1;

/// Хозяин каждого участка — номер жителя в `roster` или NO_OWNER.
/// Дома раздаются по кругу с участка, выбранного зерном деревни:
/// сперва староста, торговцы, кузнецы, лекарь и селяне (по порядку
/// списка), потом стража; лишние дома — амбары, лишние жители — без
/// дома. Участок без дома — NO_OWNER.
void houseOwners(const VillagePlot plots[], u32 n, const std::vector<Household>& roster,
                 u32 villageSeed, i32 owner[VILLAGE_PLOTS_MAX]);

/// Что в доме по хозяину: роль хозяина или Store.
inline Household houseRole(const std::vector<Household>& roster, i32 owner) {
    return owner >= 0 && (usize)owner < roster.size() ? roster[(usize)owner] : Household::Store;
}

/// Вещь в доме: блок и клетка (мировые X, Z; Y — пол комнаты или над
/// столом).
struct PlacedProp {
    u16 block = AIR;
    i32 x = 0, y = 0, z = 0;
};

/// Не больше стольких вещей в комнате, мелочь на столах — тоже.
constexpr u32 HOUSE_PROPS_MAX = 16;

/// Наибольшая сторона комнаты в клетках пола.
constexpr i32 ROOM_MAX = 16;

/// Комната: прямоугольник пола внутри стен, клетка за дверью и
/// высота пола. Её отдаёт генератор постройки — сегодня дом деревни
/// (roomOf), а когда генератор структур заменят уникальными
/// строениями (ROADMAP, «Генераторы структур»), — он: обстановка от
/// того, как постройка сложена, не зависит. Вдоль сторон
/// прямоугольника — стены: к ним вещи становятся спиной.
struct Room {
    i32 x = 0, z = 0;          ///< клетка пола с меньшими X и Z
    i32 w = 0, d = 0;          ///< клеток пола по X и по Z, 2..ROOM_MAX
    i32 floorY = 0;            ///< высота, на которой стоят вещи
    i32 doorX = 0, doorZ = 0;  ///< клетка пола за дверью: всегда свободна
};

/// Комната дома деревни на участке `p`: пол внутри стен, клетка за
/// дверью (VillagePlot::doorX/doorZ — снаружи), пол на `floorY`.
Room roomOf(const VillagePlot& p, i32 floorY);

/// Обстановка комнаты: что и где. `key` — ключ постройки
/// (content::buildingIdentity). Чистая функция: та же комната — та же
/// обстановка у любого чанка, который её задевает.
u32 furnishPlan(const Room& room, Household role, VillageStyle style, u64 key,
                PlacedProp out[HOUSE_PROPS_MAX]);

/// Ключ дома на участке `plot` деревни в ячейке (sx, sz) —
/// content::buildingIdentity: от него и состав обстановки, и места.
u64 houseKey(u64 worldSeed, i32 sx, i32 sz, u32 plot);

/// Поставить обстановку в чанк — свою часть комнаты. Звать после стен
/// постройки (stampHouse): комната уже пустая.
void furnishRoom(Chunk& c, const Room& room, Household role, VillageStyle style, u64 key);

} // namespace world
