/**
 * @file known_map.h
 * @brief Карта участника: исследованная земля и открытые места (ROADMAP 3.3.9).
 *
 * Миникарта показывает только то, что игрок знает (решение автора
 * 19 октября 2026): землю там, где он прошёл, и места, к которым он
 * подходил или о которых узнал — из задания или со слов жителя. Место,
 * о котором только узнал, — областью, а не меткой (решение автора
 * 21 октября 2026): кругом около AREA_RADIUS, середина которого сдвинута
 * от места (areaCenter). Секретов на ней нет: клад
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
#include <cstdint>
#include <glm/glm.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace ecs { class Registry; }
namespace quests { struct Quest; }
namespace world { class ChunkManager; class TerrainGenerator; }
namespace save { class ByteWriter; class ByteReader; }

namespace map {

/// Ячейка карты — квадрат CELL × CELL блоков: одна точка миникарты.
constexpr i32 CELL = 4;
/// Плитка хранения — TILE_CELLS × TILE_CELLS ячеек.
constexpr i32 TILE_CELLS = 32;
constexpr i32 TILE_LEN   = TILE_CELLS * TILE_CELLS;
/// Пределы плитки при чтении сохранения: дальше — не своя карта, а
/// подобранный файл. Ячейка — из блока i32 (cellOf), предел — с запасом
/// вдвое: ячейка × CELL и край рамки + 1 считаются в i32 без
/// переполнения — и в чтении, и на экране карты (аудит ИБ, Б9).
constexpr i32 TILE_MAX = (INT32_MAX / 2) / (CELL * TILE_CELLS);
constexpr i32 TILE_MIN = -TILE_MAX - 1;
/// Сколько земли вокруг себя игрок открывает, блоков.
constexpr i32 REVEAL_RADIUS = 48;
/// Ближе этого к месту — место открыто, блоков (ответ автора: «около 48»).
constexpr i32 DISCOVER_RADIUS = 48;
/// Цель задания и место — одно, если между ними не больше, блоков.
constexpr i32 QUEST_MATCH_RADIUS = 32;
/// Область места, о котором только узнал: радиус круга, блоков (ответ
/// автора: «около 64»).
constexpr i32 AREA_RADIUS = 64;
/// Середина области — не дальше и не ближе этих долей радиуса от самого
/// места: место всегда внутри круга, но не в его середине.
constexpr f32 AREA_SHIFT_MIN = 0.2f;
constexpr f32 AREA_SHIFT_MAX = 0.6f;
/// О каких местах жители рассказывают: не дальше этого от себя, блоков.
constexpr i32 TALE_RADIUS = 640;
/// Ориентир для места — другое место не дальше этого от него, блоков
/// («у сторожевой башни», place_words.h).
constexpr i32 LANDMARK_RADIUS = 128;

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

/// Название места — английский текст, он же ключ перевода (cfg::tr).
const char* placeName(const Place& p);

/// Сторона света от точки к точке (dx, dz — к месту): «to the north» и
/// т. д. — ключ перевода; север — к −Z, восток — к +X (slice.h).
const char* compassDir(f32 dx, f32 dz);

/// Середина области места, о котором только узнал (x, z): сдвиг от места
/// по его ключу (вид и точка) — одна и та же у всех и в каждом запуске.
glm::vec2 areaCenter(const Place& p);

/// Места в ячейке сетки построек (sx, sz) — то, что видно глазами.
/// Считается из зерна; одна ячейка спрашивается многократно, поэтому
/// ответ запоминается (на поток и мир).
const std::vector<Place>& placesIn(i32 sx, i32 sz, u64 seed,
                                   const world::TerrainGenerator& terrain);

/// Как участник узнал о месте — биты.
constexpr u8 KNOWN_SEEN  = 1;   ///< подходил сам
constexpr u8 KNOWN_TOLD  = 2;   ///< узнал из задания
constexpr u8 KNOWN_HEARD = 4;   ///< рассказал житель (KnownPlace::toldBy)
constexpr u8 KNOWN_ALL   = KNOWN_SEEN | KNOWN_TOLD | KNOWN_HEARD;

struct KnownPlace {
    Place place;
    u8    how = 0;
    /// Кто рассказал (KNOWN_HEARD): вид жителя, npc::NpcDef; 0 — никто.
    u16   toldBy = 0;
    /// Сам не видел — на карте областью, а не меткой.
    bool areaOnly() const { return (how & KNOWN_SEEN) == 0; }
};

// ---- Метки игрока (ROADMAP 3.3.11, поручение автора 25 октября 2026) ----
//
// Свои метки игрока на карте: название, цвет из палитры восьми, место.
// Номер — по порядку созданных, с нуля; удаление номеров не сдвигает
// (KnownMap::nextMarker помнит следующий). Название пусто — на экране
// стандартное «М<номер>» (буква — из таблицы строк). У каждого игрока
// свой набор в мире: метки — в его KnownMap и в сохранении участника.

/// Цветов в палитре меток; первый — белый, стандартный (ответ автора).
constexpr u32 MARKER_COLORS = 8;
/// Пределы при создании и чтении сохранения: дальше — не своя карта, а
/// подобранный файл.
constexpr u32 MARKERS_MAX = 256;
/// Название — не длиннее, байт UTF-8: столько же, сколько вмещает поле
/// ввода (ui::TextEntry::CAP).
constexpr u32 MARKER_NAME_MAX = 31;
/// Колонка метки — в пределах настоящей карты, блоков (как TILE_MAX).
constexpr i32 MARKER_COORD_MAX = TILE_MAX * TILE_CELLS * CELL;

struct Marker {
    u32 number = 0;          ///< по порядку созданных, с нуля
    std::string name;        ///< пусто — стандартное «М<номер>»
    u8 color = 0;            ///< номер в палитре, 0 — белый
    glm::ivec2 at{ 0 };      ///< колонка (x, z), блоки
};

/// Название в пределах: не длиннее MARKER_NAME_MAX байт (по границе
/// символа UTF-8), без управляющих символов, без пробелов по краям.
std::string cleanMarkerName(const std::string& s);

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
    /// Узнать о месте; true — узнал что-то новое. toldBy — кто рассказал
    /// (с KNOWN_HEARD): помнится первый рассказавший.
    bool learn(const Place& p, u8 how, u16 toldBy = 0);

    /// Свои метки — по возрастанию номера.
    std::vector<Marker> markers;
    /// Номер следующей метки: удаление его не меняет.
    u32 nextMarker = 0;
    const Marker* marker(u32 number) const;
    /// Новая метка; false — меток уже MARKERS_MAX, цвет вне палитры или
    /// место вне карты. Номер — в *number.
    bool addMarker(glm::ivec2 at, const std::string& name, u8 color, u32* number = nullptr);
    /// Новое название и цвет; false — такой метки нет или цвет вне палитры.
    bool editMarker(u32 number, const std::string& name, u8 color);
    bool removeMarker(u32 number);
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
/// То же — само задание (подпись «из задания …»); nullptr — не цель.
const quests::Quest* questFor(ecs::Registry& reg, ecs::Entity participant, const Place& p);

/// У задания есть место, куда идти: дойти, отстоять, откопать под
/// руиной; «перебить» — только с местом (главы сюжета). У «принеси» и
/// «отнеси» места нет: несут раздатчику.
bool questHasPlace(const quests::Quest& q);

/// Место — цель задания: ближайшее из placesIn к его цели не дальше
/// QUEST_MATCH_RADIUS, взято задание или только предложено. false — у
/// задания нет места или там ничего не стоит.
bool questPlace(const quests::Quest& q, u64 seed, const world::TerrainGenerator& terrain,
                Place& out);

/// Ориентир для места p: ближайшее другое место не дальше
/// LANDMARK_RADIUS. false — рядом ничего нет.
bool landmarkNear(const Place& p, u64 seed, const world::TerrainGenerator& terrain, Place& out);

/// Бит вида места в маске видов (nearestUntold).
constexpr u32 placeBit(PlaceKind k) { return 1u << (u32)k; }
constexpr u32 ALL_PLACE_KINDS = (1u << (u32)PlaceKind::Count) - 1u;

/// О чём житель в from расскажет: ближайшее место не дальше TALE_RADIUS,
/// которого участник не знает (km; nullptr — не знает ничего) и которое
/// не видно отсюда само (дальше DISCOVER_RADIUS). Тайников среди мест
/// нет вовсе (placesIn). false — рассказать нечего. Куда звать на
/// разведку (3.3.4, шаг 6.2) — то же с другими границами: дальше
/// minR и не дальше maxR, блоков. `kinds` — какие виды мест годятся
/// (маска placeBit); `except` — место, которое не в счёт (своя деревня
/// жителя).
bool nearestUntold(const KnownMap* km, u64 seed, const world::TerrainGenerator& terrain,
                   const glm::ivec3& from, Place& out,
                   i32 minR = DISCOVER_RADIUS, i32 maxR = TALE_RADIUS,
                   u32 kinds = ALL_PLACE_KINDS, const Place* except = nullptr);

void write(save::ByteWriter& w, const KnownMap& m);
bool read(save::ByteReader& r, KnownMap& m);

} // namespace map
