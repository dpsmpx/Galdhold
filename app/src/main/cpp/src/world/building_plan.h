/**
 * @file building_plan.h
 * @brief Генератор структур: план строения — данные, а не штамп
 *        (ROADMAP «Генераторы структур и дерево-данж», шаг 1).
 *
 * Строение описывает план: упорядоченный список простых действий в
 * мировых координатах — выровнять землю под прямоугольником, заполнить
 * коробку блоком. План строит чистая функция участка, ключа, рельефа и
 * уклада; в чанк его кладёт одна общая stampPlan — только свою часть и в
 * том порядке, в каком действия записаны (позднее перекрывает раннее).
 *
 * Отсюда и уникальность, и швы без разрывов: план не зависит от того,
 * какой чанк спрашивает, — у любого задетого чанка та же постройка, а
 * разнообразие живёт в функции плана, а не в штампе. Раньше каждый вид
 * постройки сам обходил свои клетки (stampHouse), и правило «та же
 * постройка у соседнего чанка» держала каждая функция отдельно.
 */
#pragma once
#include "../core/types.h"
#include "features.h"
#include "interiors.h"
#include <glm/glm.hpp>
#include <vector>

namespace world {

class TerrainGenerator;

/// Одно действие плана. Границы — включительно.
struct PlanOp {
    enum class Kind : u8 {
        /// Земля под прямоугольником [lo.x..hi.x] × [lo.z..hi.z] — на
        /// высоту lo.y: выше — воздух до прежней поверхности, ниже —
        /// подсыпка блоком `block` (0 — земля) от неё. Поверхность — после
        /// рек (FeatureContext::groundAt): та же, что видит соседний чанк.
        Level,
        /// Коробка lo..hi целиком одним блоком.
        Fill,
        /// Коробка lo..hi одним блоком — только там, где воздух: пол
        /// коридора подземелья под пещерой, а не поверх породы.
        FillAir,
        /// Коробка lo..hi блоком `block`, а в `altPct` клетках из
        /// ста — блоком `alt`: какие клетки — по их месту и `salt`
        /// (feat_util::hashXYZ). Кладка с мхом, пол со щебнем.
        Masonry,
    };
    Kind       kind  = Kind::Fill;
    glm::ivec3 lo{ 0 }, hi{ 0 };
    u16        block = 0;
    u16        alt = 0;
    u8         altPct = 0;
    u32        salt = 0;
};

/// Комната постройки и её назначение: план отдаёт её обстановке
/// (furnishRoom). Ключ комнаты — roomKey(ключ постройки, номер).
struct PlanRoom {
    Room    room;
    RoomUse use = RoomUse::Whole;
};

struct BuildingPlan {
    std::vector<PlanOp> ops;
    /// Высота пола нижней комнаты: на ней стоят вещи (furnishRoom).
    i32 floorY = 0;
    /// Комнаты по порядку: нижняя — первой. У дома в одну комнату — одна.
    std::vector<PlanRoom> rooms;
    /// Где над постройкой идёт дым: воздух над верхом трубы (3.3.4, шаг
    /// 7.4; villageChimneys).
    std::vector<glm::ivec3> smoke;

    void level(i32 x0, i32 z0, i32 x1, i32 z1, i32 y, u16 under = 0) {
        ops.push_back({ PlanOp::Kind::Level, { x0, y, z0 }, { x1, y, z1 }, under });
    }
    void fill(const glm::ivec3& lo, const glm::ivec3& hi, u16 block) {
        ops.push_back({ PlanOp::Kind::Fill, lo, hi, block });
    }
    void put(const glm::ivec3& at, u16 block) { fill(at, at, block); }
    void fillAir(const glm::ivec3& lo, const glm::ivec3& hi, u16 block) {
        ops.push_back({ PlanOp::Kind::FillAir, lo, hi, block });
    }
    /// Коробка блоком `block` с вкраплениями `alt` — `pct` клеток из ста.
    void masonry(const glm::ivec3& lo, const glm::ivec3& hi, u16 block, u16 alt, u8 pct, u32 salt) {
        ops.push_back({ PlanOp::Kind::Masonry, lo, hi, block, alt, pct, salt });
    }
    /// Кольцо шириной в блок — стороны квадрата полуширины r вокруг
    /// (cx, cz) на высотах y0..y1.
    void ring(i32 cx, i32 cz, i32 r, i32 y0, i32 y1, u16 block) {
        fill({ cx - r, y0, cz - r }, { cx + r, y1, cz - r }, block);
        fill({ cx - r, y0, cz + r }, { cx + r, y1, cz + r }, block);
        fill({ cx - r, y0, cz - r + 1 }, { cx - r, y1, cz + r - 1 }, block);
        fill({ cx + r, y0, cz - r + 1 }, { cx + r, y1, cz + r - 1 }, block);
    }
};

/// Форма кровли.
enum class RoofForm : u8 {
    Gable,    ///< двускат с закрытыми фронтонами
    Hip,      ///< вальма: скаты на все четыре стороны
    LeanTo,   ///< односкат: низ над дверью, верх над задней стеной
    Flat,     ///< плоская с зубчатым парапетом — караульня
};

/// Что роль хозяина и ключ дома решают об облике: форма, высота,
/// пристройки, проёмы, материалы, этажи. Дом в один этаж — одна
/// комната во весь участок внутри стен.
struct HouseShape {
    i32      wallH = 4;            ///< стены, блоков
    RoofForm roofForm = RoofForm::Gable;
    bool     ridgeAlongLong = true; ///< конёк двуската — вдоль длинной стороны
    i32      plinthRows = 0;       ///< рядов каменного цоколя в стене
    bool     porch    = false;     ///< крыльцо со стойками перед дверью
    bool     awning   = false;     ///< навес во всю переднюю стену
    bool     canopy   = false;     ///< козырёк над дверью
    bool     forge    = false;     ///< навес горна сбоку от двери
    i32      chimney  = 0;         ///< ширина трубы у боковой стены; 0 — нет
    bool     chimneyLeft = false;  ///< у какой боковой стены
    i32      doorWidth = 1;        ///< проём, блоков
    i32      frontWindows = 1;     ///< окон в передней стене
    bool     windows  = true;      ///< окна в стенах (у амбара — нет)
    bool     gableVent = false;    ///< слуховое окно во фронтоне
    /// Второй этаж с лестницей — если участок позволяет (housePlan):
    /// внутри не меньше четырёх клеток вдоль фасада и трёх вглубь.
    bool     upperFloor = false;
    bool     stairLeft  = false;   ///< лестница поднимается от левой стены
    RoomUse  groundUse  = RoomUse::Whole;   ///< нижняя комната при двух этажах
    RoomUse  upperUse   = RoomUse::Whole;   ///< верхняя комната
    u16      wall = 0, post = 0, roof = 0;
    u16      trim = 0;             ///< навесы, крыльцо, плоская кровля
    u16      stone = 0;            ///< цоколь, труба, парапет
};

/// Облик дома по роли хозяина и ключу. Чистая функция: тот же ключ —
/// тот же облик; два дома одной роли различаются формой, а не сдвигом.
HouseShape houseShape(Household role, u64 key, const VillageMaterials& kit);

/// Дом деревни на участке: угол (wx, wz) со стенами, размер w × d, дверь
/// в стене `face`, место двери — от `rng` (как у участка, villagePlots),
/// облик — от роли хозяина и ключа дома (houseShape). Каменный цоколь
/// фундамента, стены и угловые стойки уклада, окна, кровля со свесом,
/// фонарь под потолком (docs/VILLAGE_STYLE_GUIDE.md, §2). Второй этаж —
/// настил над нижним в три блока высотой и лестница вдоль задней стены
/// (§2.8); комнаты — в BuildingPlan::rooms.
BuildingPlan housePlan(const FeatureContext& ctx, i32 wx, i32 wz, i32 w, i32 d, u32 rng,
                       Facing face, const HouseShape& shape);

/// Дом деревни на участке `plot` раскладки (villagePlots): хозяин,
/// ключ дома и план. Одно правило для генератора, проверок и замеров —
/// прежде его повторяли четыре места. `roster`, `owner` — из
/// villageRoster и houseOwners той же деревни; (sx, sz) — её ячейка.
struct VillageHouse {
    Household    role = Household::Farmer;
    u64          key = 0;
    BuildingPlan plan;
};
VillageHouse villageHouse(const FeatureContext& ctx, const VillageSite& v, i32 sx, i32 sz,
                          const VillagePlot& plot, u32 index,
                          const std::vector<Household>& roster, const i32 owner[]);

/// Утварь заднего двора и вывеска у дорожки — по хозяину и укладу
/// (3.2.5, шаг 7; docs/VILLAGE_STYLE_GUIDE.md §3.3). Двор — пять на пять
/// клеток от угла (yardCorner): u, v — клетка вещи от угла, вещи не
/// налезают друг на друга и не выходят за двор.
enum class YardItem : u8 {
    Garden,        ///< грядка 3 × 3: вскопанная земля со всходами
    Haystack,      ///< стог 2 × 2
    Woodpile,      ///< поленница 3 в ряд, в два яруса
    DryingRack,    ///< сушильня: две стойки и жердь, 3 в ряд
    HitchingRail,  ///< коновязь: две стойки и перекладина, 4 в ряд
    Fence,         ///< изгородь по двум сторонам двора
};
struct YardPiece {
    YardItem item = YardItem::Fence;
    i32      u = 0, v = 0;
    bool     alongX = true;   ///< ряд вдоль X двора (иначе вдоль Z)
};
struct YardKit {
    YardPiece pieces[4];
    u32       count = 0;
    bool      sign = false;   ///< вывеска у дорожки от двери: лавка, таверна
};

/// Ложится ли утварь двора хоть одной клеткой на дорожку `walk` (клетки
/// дорожек от дверей деревни): тогда её не ставят — ни на свою дорожку,
/// ни на соседскую. След — как у укладки: грядка 3×3, стог 2×2,
/// поленница и сушильня — три клетки вдоль оси, коновязь — четыре,
/// забор — угол по пять.
bool yardOnWalk(const YardPiece& y, i32 wx, i32 wz, const std::vector<glm::ivec2>& walk);
YardKit yardOf(Household role, VillageStyle style, u32 rng);

/// Над какими трубами деревни ячейки (sx, sz) идёт дым (3.3.4, шаг 7.4;
/// решение автора 21 октября 2026): воздух над верхом трубы каждого
/// дома — тем же планом, что дом строит (villageHouse). Деревни нет —
/// пусто. Память на поток и мир: план дома считается один раз.
const std::vector<glm::ivec3>& villageChimneys(i32 sx, i32 sz, u64 worldSeed,
                                               const TerrainGenerator& terrain);

/// Пол дома на участке: земля после рек в его середине. Одна на план
/// дома и раскладку деревни, которая по нему выбирает место.
i32 houseFloorY(const FeatureContext& ctx, i32 wx, i32 wz, i32 w, i32 d);

/// Постройки вне деревни — тем же планом (3.2.5, шаг 9): сторожевая
/// башня среза, руина, алтарь, подземелье с колодцем входа и сторожкой.
/// Те же блоки, что прежде клали их штампы, — теперь данными, одной
/// укладкой stampPlan. (cx, cz) — середина постройки (Layout), seed —
/// её зерно. Замок и дерево-данж — своими штампами: их форма — функция
/// клетки (castle::column, treedung::Shape), а не набор коробок.
BuildingPlan watchtowerPlan(const TerrainGenerator& terrain, i32 cx, i32 cz);
/// `sign` — знак Резонанса в задней стене (ROADMAP 3.4.1, разделы 3, 15,
/// 18; решение автора 18 октября 2026): только у руины среза, с кладом.
BuildingPlan ruinPlan(const TerrainGenerator& terrain, i32 cx, i32 cz, u32 seed, bool sign = false);

/// Знак Резонанса на руине среза: кладка 5x5 в середине задней стены
/// (+Z), тёмные линии от углов сходятся к блестящей середине — тот же
/// мотив «сходящихся следов», что у света Резонанса в бою.
constexpr i32 RUIN_SIGN_HALF = 2;
BuildingPlan altarPlan(const TerrainGenerator& terrain, i32 cx, i32 cz);
BuildingPlan dungeonPlan(const TerrainGenerator& terrain, i32 cx, i32 cz, u32 seed);

/// Положить в чанк свою часть плана.
void stampPlan(Chunk& c, const FeatureContext& ctx, const BuildingPlan& plan);

} // namespace world
