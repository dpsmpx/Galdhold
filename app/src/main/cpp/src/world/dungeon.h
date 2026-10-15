/**
 * @file dungeon.h
 * @brief Мир: подземелье под землёй — раскладка по зерну (ROADMAP 3.2.10).
 *
 * Одна раскладка на всех, кому подземелье нужно: генератор кладёт по
 * ней блоки (dungeonPlan), ловушки встают в её коридорах
 * (hazards::trapPointsNear), гарнизон — в её комнатах, босс
 * таранит её колонны, тайники ветвей высыпаются по ней же. Своих копий
 * расчёта ни у кого нет: копия однажды расходится молча.
 *
 * Раскладка — чистая функция середины зала и зерна подземелья
 * (DungeonSite::seed): тот же мир — то же подземелье на любой
 * платформе (DECISIONS, Р2). Она не читает содержимое игры (Р8): что
 * где лежит, решает код генератора.
 *
 * Устройство (слово автора 15 октября 2026: «красивым, страшным и
 * опасным, а не просто нагромождением коробок из камней. Но не
 * переусердствуй!»):
 *  - зал босса — 15 × 15 пола и десять блоков до свода, колонны 2 × 2
 *    (три-четыре: одна бывает обрушена давно), канавы лавы вдоль двух
 *    стен, решётка над входом;
 *  - ход от колодца входа к залу — коридорами по осям с изломами,
 *    через две-три комнаты по назначению (склеп, караульня, темница,
 *    кладовая, святилище, обвал), все разные;
 *  - одна-две ветви в сторону — тупик с тайником и ловушкой;
 *  - в одной комнате канава лавы поперёк хода и мост в клетку.
 * Колодец входа — прежний (dungeonEntrance): по нему срез выбирает
 * место подземелья.
 */
#pragma once
#include "../core/types.h"
#include <glm/glm.hpp>

namespace world {

struct BuildingPlan;

/// Назначение комнаты подземелья.
enum class DungeonRoomUse : u8 {
    Crypt = 0,   ///< склеп: гробы в нишах, кости, паутина; без света
    Guard,       ///< караульня: скамьи, бочки, стойка; факелы
    Prison,      ///< темница: клетки за решёткой, цепи
    Storage,     ///< кладовая: ящики, мешки, бочки
    Shrine,      ///< святилище: свечи, книги
    Collapsed,   ///< обвал: щебень, камни, провал свода
    Cache,       ///< тупик ветви: тайник
    Count
};

/// Комната: пол — прямоугольник вокруг середины, по осям мира.
struct DungeonRoom {
    glm::ivec2     c{ 0 };    ///< середина пола (мировые X, Z)
    i32            hx = 3;    ///< полуширина пола по X (без стен)
    i32            hz = 3;    ///< по Z
    i32            height = 5;   ///< воздух от пола до свода
    DungeonRoomUse use = DungeonRoomUse::Crypt;
    /// Откуда в комнату входят со стороны колодца — единичный шаг по
    /// оси от середины к входному проёму.
    glm::ivec2     in{ 0 };
    /// Канава лавы поперёк входного хода, мост — клетка на его оси.
    bool           lava = false;
};

/// Отрезок коридора по оси: от `a` до `b` включительно, ширина — три
/// клетки, высота — четыре.
struct DungeonPath {
    glm::ivec2 a{ 0 }, b{ 0 };
};

constexpr u32 DUNGEON_ROOMS_MAX   = 6;
constexpr u32 DUNGEON_PATHS_MAX   = 16;
constexpr u32 DUNGEON_TRAPS_MAX   = 6;
constexpr u32 DUNGEON_PILLARS_MAX = 4;
constexpr u32 DUNGEON_CACHES_MAX  = 2;

/// Числа зала босса.
constexpr i32 DUNGEON_HALL_HALF   = 7;    ///< полуширина пола: 15 × 15
constexpr i32 DUNGEON_HALL_HEIGHT = 10;   ///< воздух от пола до свода
constexpr i32 DUNGEON_PATH_HEIGHT = 4;

struct DungeonLayout {
    i32        floorY = 0;      ///< пол ходов, комнат и зала: на нём стоят
    glm::ivec2 hall{ 0 };       ///< середина зала босса
    /// Ход входит в зал вдоль X (иначе вдоль Z), с той стороны, куда
    /// указывает gateSide (+1 или −1).
    bool       gateAlongX = true;
    i32        gateSide = 1;
    /// Колонны зала: угол 2 × 2 с меньшими X, Z.
    u32        pillarCount = 0;
    glm::ivec2 pillars[DUNGEON_PILLARS_MAX];
    /// Обрушенная колонна: где лежит её щебень (pillarCount < 4).
    bool       rubble = false;
    glm::ivec2 rubbleAt{ 0 };
    glm::ivec2 entrance{ 0 };   ///< середина площадки под колодцем входа
    /// Комнаты: сперва по ходу от зала к колодцу, потом тупики ветвей.
    u32        roomCount = 0;
    DungeonRoom rooms[DUNGEON_ROOMS_MAX];
    u32        pathCount = 0;
    DungeonPath paths[DUNGEON_PATHS_MAX];
    /// Ловушки — на полу коридора за два шага до проёма комнаты и зала
    /// со стороны колодца и посреди хода ветви.
    u32        trapCount = 0;
    glm::ivec3 traps[DUNGEON_TRAPS_MAX];
    /// Тайники в тупиках ветвей — середина пола.
    u32        cacheCount = 0;
    glm::ivec3 caches[DUNGEON_CACHES_MAX];
};

/// Раскладка подземелья с залом в (cx, cz) и зерном `seed`.
DungeonLayout dungeonLayout(i32 cx, i32 cz, u32 seed);

/// Высота пола подземелья по его зерну: глубина 10–17.
inline i32 dungeonFloorY(u32 seed) { return 10 + (i32)(seed % 8u); }

/// Внутри ли клетка (x, y, z) пустоты подземелья: зала, комнаты,
/// коридора. Колонны и стены — не пустота.
bool dungeonHollow(const DungeonLayout& L, i32 x, i32 y, i32 z);

/// Блоки подземелья — стены, пол, своды, колонны, лава, решётка, свет
/// и обстановка комнат — в план. Колодец входа кладёт dungeonPlan.
void dungeonBlocks(BuildingPlan& p, const DungeonLayout& L, u32 seed);

const char* dungeonRoomUseName(DungeonRoomUse u);

} // namespace world
