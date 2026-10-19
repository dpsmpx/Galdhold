/**
 * @file known_map.h
 * @brief Карта участника: исследованная земля и открытые места (ROADMAP 3.3.9).
 *
 * Миникарта показывает только то, что игрок знает (решение автора
 * 19 октября 2026): землю там, где он прошёл, и места, к которым он
 * подходил или о которых узнал из задания. Секретов на ней нет: клад
 * под руиной не отмечается никогда — отмечается сама руина, у
 * подземелья — вход на поверхности, а не зал под землёй; существ,
 * жителей и предметов карта не знает вовсе.
 *
 * Знание — компонент участника (KnownMap), а не общий слой мира: у
 * каждого участника своё, и в кооперативе один не узнает за другого.
 * Пополняется на полусекундной доле такта (explore) и пишется в
 * сохранение участника.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/entity.h"
#include <glm/glm.hpp>
#include <unordered_map>
#include <vector>

namespace ecs { class Registry; }
namespace world { class ChunkManager; class TerrainGenerator; }
namespace save { class ByteWriter; class ByteReader; }

namespace map {

/// Ячейка карты — квадрат CELL × CELL блоков: одна точка миникарты.
constexpr i32 CELL = 4;
/// Плитка хранения — TILE_CELLS × TILE_CELLS ячеек.
constexpr i32 TILE_CELLS = 32;
constexpr i32 TILE_LEN   = TILE_CELLS * TILE_CELLS;
/// Сколько земли вокруг себя игрок открывает, блоков.
constexpr i32 REVEAL_RADIUS = 48;
/// Ближе этого к месту — место открыто, блоков (ответ автора: «около 48»).
constexpr i32 DISCOVER_RADIUS = 48;
/// Цель задания и место — одно, если между ними не больше, блоков.
constexpr i32 QUEST_MATCH_RADIUS = 32;

/// Что за место. Номер пишется в сохранение: новые — в конец.
enum class PlaceKind : u8 {
    Village = 0,
    Dungeon,       ///< подземелье: отмечен вход
    TreeDungeon,   ///< дерево-подземелье: отмечено подножие
    Lair,          ///< логово (вид — Place::detail, world::LairKind)
    Castle,        ///< замок Чёрного леса
    Watchtower,    ///< сторожевая башня — ориентир
    Ruin,          ///< руина (клад под ней — секрет и не отмечается)
    Count
};

/// Подсветка метки (поручение автора: «квестовая, враждебная/данж,
/// дружелюбная/деревня и т. д.»).
enum class PlaceCategory : u8 { Quest = 0, Hostile, Friendly, Landmark, Count };
PlaceCategory categoryOf(PlaceKind k);

/// Место мира, как его знает сетка построек.
struct Place {
    PlaceKind  kind = PlaceKind::Village;
    u8         detail = 0;     ///< уклад деревни, вид логова
    glm::ivec3 at{ 0 };        ///< где метка: на поверхности
};

/// Места в ячейке сетки построек (sx, sz) — то, что видно глазами.
/// Считается из зерна; одна ячейка спрашивается многократно, поэтому
/// ответ запоминается (на поток и мир).
const std::vector<Place>& placesIn(i32 sx, i32 sz, u64 seed,
                                   const world::TerrainGenerator& terrain);

/// Как участник узнал о месте — биты.
constexpr u8 KNOWN_SEEN = 1;   ///< подходил сам
constexpr u8 KNOWN_TOLD = 2;   ///< узнал из задания

struct KnownPlace {
    Place place;
    u8    how = 0;
};

/// Что участник знает о мире (компонент ECS).
struct KnownMap {
    /// Исследованная земля по плиткам: цвет ячейки (RGB565), 0 — не
    /// видел. Ключ — tileKey.
    std::unordered_map<u64, std::vector<u16>> tiles;
    /// Открытые места — в том порядке, в каком открывались.
    std::vector<KnownPlace> places;
    /// Рамка исследованной земли в ячейках, края включительно: карта
    /// крупно не уходит за неё (решение автора 19 октября 2026). Не
    /// пишется в сохранение — её пополняет setCell и считает read.
    struct Bounds {
        bool any = false;
        i32  cx0 = 0, cz0 = 0, cx1 = 0, cz1 = 0;
    };
    Bounds bounds;

    static u64 tileKey(i32 tx, i32 tz) {
        return ((u64)(u32)tx << 32) | (u64)(u32)tz;
    }
    /// Цвет ячейки (cx, cz) — в ячейках карты; 0 — не видел.
    u16  cell(i32 cx, i32 cz) const;
    void setCell(i32 cx, i32 cz, u16 color);
    /// Это место участник знает (вид и точка метки совпали).
    const KnownPlace* find(const Place& p) const;
    /// Узнать о месте; true — узнал что-то новое.
    bool learn(const Place& p, u8 how);
};

/// Ячейка карты, в которой лежит блок.
inline i32 cellOf(i32 block) { return block >= 0 ? block / CELL : -((-block - 1) / CELL) - 1; }

/// Цвет ячейки карты по верхнему блоку колонки и его высоте: RGB565,
/// ноль не выдаётся (он значит «не видел»).
u16 mapColor(u16 blockId, i32 y);

/// Доля такта: открыть землю вокруг ног участника (не под землёй),
/// места не дальше DISCOVER_RADIUS и места целей его заданий.
/// Возвращает true, если узнал новое место.
bool explore(ecs::Registry& reg, ecs::Entity participant,
             const world::ChunkManager& world, const glm::vec3& feet);

/// Место — цель одного из заданий участника (подсветка «задание»).
bool isQuestTarget(ecs::Registry& reg, ecs::Entity participant, const Place& p);

void write(save::ByteWriter& w, const KnownMap& m);
bool read(save::ByteReader& r, KnownMap& m);

} // namespace map
