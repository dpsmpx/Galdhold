/**
 * @file interiors.cpp
 * @brief Дом деревни изнутри: жители, хозяева домов, обстановка (interiors.h).
 */
// Генерация мира одинакова бит в бит на любой платформе (DECISIONS Р2):
// строгая плавающая точка — до всех включений (core/det_math.h).
#include "../core/det_math.h"
STRICT_FP_BEGIN
#include "interiors.h"
#include "block_types.h"
#include "slice.h"
#include "../content/identity.h"
#include "../content/random_streams.h"
#include "../sim/keyed_random.h"
#include <utility>
#include <vector>

namespace world {
using namespace feat_util;

const char* householdName(Household h) {
    switch (h) {
        case Household::Elder:      return "elder";
        case Household::Trader:     return "trader";
        case Household::Smith:      return "smith";
        case Household::Healer:     return "healer";
        case Household::Guard:      return "guard";
        case Household::Farmer:     return "farmer";
        case Household::Woodcutter: return "woodcutter";
        case Household::Miner:      return "miner";
        case Household::Hunter:     return "hunter";
        case Household::Innkeeper:  return "innkeeper";
        case Household::Master:     return "master";
        case Household::Store:      return "store";
        case Household::Tavern:     return "tavern";
        case Household::Workshop:   return "workshop";
        case Household::Warehouse:  return "warehouse";
        default:                    return "?";
    }
}

Household settlerCraft(VillageStyle style, u64 worldSeed, i32 sx, i32 sz, u32 index) {
    // Доли в процентах: земледелец, лесоруб, рудокоп, охотник.
    static constexpr u8 SHARES[(u32)VillageStyle::Count][4] = {
        { 60, 15, 10, 15 },   // хлебная
        { 20, 20, 50, 10 },   // каменная
        { 35, 20, 15, 30 },   // сторожевая
        { 20, 45,  0, 35 },   // лесная
    };
    const u8* sh = SHARES[(u32)style < (u32)VillageStyle::Count ? (u32)style : 0u];
    // Номер поселения — settlement::settlementId(sx, sz): поселение
    // старше генератора по слоям, и номер здесь выписан тем же
    // правилом (сверяет проверка).
    const u64 id = ((u64)(u32)sx << 32) | (u64)(u32)sz;
    const u32 roll = sim::belowOf(sim::randomKey(worldSeed, content::RAND_SETTLER_JOB, id, 0, index), 100);
    static constexpr Household JOBS[4] = {
        Household::Farmer, Household::Woodcutter, Household::Miner, Household::Hunter };
    u32 acc = 0;
    for (u32 i = 0; i < 4; ++i) {
        acc += sh[i];
        if (roll < acc) return JOBS[i];
    }
    return Household::Farmer;
}

void villageRoster(const VillageSite& v, i32 sx, i32 sz, u64 worldSeed,
                   std::vector<Household>& out) {
    out.clear();
    if (!v.exists) return;
    const u32 h = v.seed;
    const VillageStyle style = v.style;

    // Старейшина у колодца — есть везде: без него некому выдавать
    // задания, а сюжет идёт через него.
    out.push_back(Household::Elder);
    // Торговцы. В ремесленной их больше: там есть чем торговать.
    out.push_back(Household::Trader);
    if (style == VillageStyle::Stonemason || ((h >> 20) & 1)) out.push_back(Household::Trader);
    // Стартовая деревня среза — с кузнецом и лекарем при любом укладе
    // (решение автора 22 октября 2026): урок Резонанса, починка и лечение
    // в первые минуты есть у всех, а уклад по месту делает её лесной
    // чаще прежнего.
    const bool start = inSliceArea(sx, sz) &&
                       slicePlan(worldSeed).roleOf(sx, sz) == SliceRole::StartVillage;
    // Кузнец. В ремесленной — двое: она тем и живёт. В лесной его нет
    // вовсе — до кузни оттуда ходят к соседям.
    if (style != VillageStyle::Woodland || start) out.push_back(Household::Smith);
    if (style == VillageStyle::Stonemason) out.push_back(Household::Smith);
    // Лекарь. В сторожевой он нужнее прочего, в лесной его нет.
    if (style != VillageStyle::Woodland || start) out.push_back(Household::Healer);
    // Стража. В сторожевой её вдвое: деревню держат как заставу.
    i32 guards = 3 + (i32)((h >> 22) & 0x3);
    if (style == VillageStyle::Garrison) guards *= 2;
    else if (style == VillageStyle::Woodland) guards = 1 + (guards / 2);
    for (i32 i = 0; i < guards; ++i) out.push_back(Household::Guard);
    // Селяне. В хлебной их больше всех: она тем и живёт.
    i32 villagers = 3 + (i32)((h >> 26) & 0x3);
    if (style == VillageStyle::Farmstead) villagers += 3;
    for (i32 i = 0; i < villagers; ++i)
        out.push_back(settlerCraft(style, worldSeed, sx, sz, (u32)out.size()));
    // Хозяева общих построек — сверх прежних жителей и в конце списка
    // (решение автора 13 октября 2026): у каждой таверны и мастерской
    // свой хозяин, склад — общий.
    Household halls[VILLAGE_HALLS_MAX];
    const u32 nh = villageHalls(v, halls);
    for (u32 i = 0; i < nh; ++i)
        if (keeperOf(halls[i]) != Household::Count) out.push_back(keeperOf(halls[i]));
}

u32 villageHalls(const VillageSite& v, Household out[VILLAGE_HALLS_MAX]) {
    if (!v.exists) return 0;
    u32 n = 0;
    // Склад — у каждой деревни: с него торгуют и шлют караваны
    // (settlement/). Таверна — тоже: деревня — узел дорог, и путнику
    // есть где сесть.
    out[n++] = Household::Warehouse;
    out[n++] = Household::Tavern;
    // Мастерская: каменная и лесная живут ремеслом, у остальных — через
    // одну. Бит — от перемешанного зерна: младшие биты зерна уже
    // решают размеры участков.
    const bool crafts = v.style == VillageStyle::Stonemason || v.style == VillageStyle::Woodland;
    if (crafts || (((v.seed * 0x9E3779B9u) >> 29) & 1u)) out[n++] = Household::Workshop;
    return n;
}

Household hallAtPlot(const VillageSite& v, u32 n, u32 plot) {
    Household halls[VILLAGE_HALLS_MAX];
    const u32 nh = villageHalls(v, halls);
    if (nh == 0 || n < nh || plot >= n) return Household::Count;
    // Через равные промежутки: при шаге n / nh участки k·шаг (k < nh)
    // не совпадают по модулю n — общие постройки не встают на один.
    const u32 step = n / nh;
    const u32 start = ((v.seed * 0x85EBCA6Bu) >> 16) % n;
    for (u32 k = 0; k < nh; ++k)
        if ((start + k * step) % n == plot) return halls[k];
    return Household::Count;
}

void houseOwners(const VillageSite& v, u32 n, const std::vector<Household>& roster,
                 i32 owner[VILLAGE_PLOTS_MAX]) {
    if (n > VILLAGE_PLOTS_MAX) n = VILLAGE_PLOTS_MAX;
    for (u32 i = 0; i < n; ++i) owner[i] = NO_OWNER;
    if (n == 0) return;
    // Общие постройки — первыми: их участки решает деревня, а не
    // список жителей (раскладка знает их размер без списка).
    for (u32 i = 0; i < n; ++i) {
        const Household hall = hallAtPlot(v, n, i);
        if (isHall(hall)) owner[i] = hallOwner(hall);
    }
    // Очередь на дом: сперва те, кто живёт хозяйством, по порядку
    // списка, потом стража — она и так ночует на посту.
    i32 queue[VILLAGE_PLOTS_MAX];
    u32 q = 0;
    for (u32 pass = 0; pass < 2; ++pass)
        for (usize k = 0; k < roster.size() && q < VILLAGE_PLOTS_MAX; ++k)
            if (!isKeeper(roster[k]) && (roster[k] == Household::Guard) == (pass == 1))
                queue[q++] = (i32)k;
    // Староста не всегда в доме «на востоке»: круг начинается с
    // участка по зерну деревни.
    const u32 start = (v.seed >> 3) % n;
    u32 next = 0;
    for (u32 j = 0; j < n; ++j) {
        const u32 i = (start + j) % n;
        if (owner[i] == NO_OWNER && next < q) owner[i] = queue[next++];
    }
}

i32 hallKeeperPlot(const VillageSite& v, u32 n, const std::vector<Household>& roster,
                   u32 keeper) {
    if (keeper >= roster.size() || !isKeeper(roster[keeper])) return -1;
    if (n > VILLAGE_PLOTS_MAX) n = VILLAGE_PLOTS_MAX;
    for (u32 i = 0; i < n; ++i)
        if (keeperOf(hallAtPlot(v, n, i)) == roster[keeper]) return (i32)i;
    return -1;
}

// ============================================================
// Обстановка
// ============================================================
//
// Комната — сетка W x D клеток пола внутри стен (у домов деревни — от
// 4 x 2 до 8 x 8 по плану дома, у комнаты вообще — до ROOM_MAX). Вещи ставятся группами — «где спать», «где есть»,
// «рабочее место» — и каждая группа ставится целиком или не ставится
// вовсе: стол без стула для еды, стул без стола — россыпь, а не
// обстановка. После группы — проверка прохода: от двери до каждой
// мебели есть путь по свободному полу (мелочь проходима). Не прошла —
// группа снимается и пробует следующее место.
//
// Поворот вещи не хранится: его дают соседи (world::propQuarter) —
// стул повернётся к столу, полка и кровать — спиной к стене. Поэтому
// у стены ставится то, что у стены стоит.

namespace {

/// Где ставить вещь группы.
enum class Spot : u8 {
    Wall,      ///< клетка у стены
    Corner,    ///< угол комнаты; нет свободного — у стены
    Center,    ///< посреди комнаты; нет — у стены
    Near,      ///< рядом с вещью-опорой группы
    NearWall,  ///< рядом с опорой и у стены
    OnTable,   ///< на столе-опоре, в блоке над ним
};

struct Step {
    u16  block;
    Spot spot;
    i8   anchor;      ///< номер шага-опоры в группе; −1 — нет
    bool required;
};

enum class Group : u8 {
    Sleep, Meal, Study, Hearth, Pantry, Forge, Herbs, Goods,
    FarmTools, WoodTools, MineTools, HuntTools, GuardKit, Feast, Workbench, Count
};

constexpr u32 STEPS_MAX = 4;
struct GroupDef {
    u8   n;
    Step s[STEPS_MAX];
};

/// Группы вещей — правило генератора (DECISIONS, Р8): по ним мир и
/// строится. Первый шаг — опора: для неё перебираются места.
constexpr GroupDef GROUPS[] = {
    // Где спать: кровать у стены, сундук рядом с ней.
    { 2, { { PROP_BED, Spot::Wall, -1, true }, { PROP_CHEST, Spot::NearWall, 0, false } } },
    // Где есть: стол, стул к нему, посуда на столе.
    { 3, { { PROP_TABLE, Spot::Center, -1, true }, { PROP_CHAIR, Spot::Near, 0, true },
           { PROP_DISHES, Spot::OnTable, 0, false } } },
    // Где читать: стол, стул, книги; полка у стены.
    { 4, { { PROP_TABLE, Spot::Center, -1, true }, { PROP_CHAIR, Spot::Near, 0, true },
           { PROP_BOOKS, Spot::OnTable, 0, true }, { PROP_SHELF, Spot::Wall, -1, false } } },
    // Очаг в углу, ведро рядом.
    { 2, { { PROP_HEARTH, Spot::Corner, -1, true }, { PROP_BUCKET, Spot::Near, 0, false } } },
    // Кладовая: бочка в углу, мешок рядом.
    { 2, { { PROP_BARREL, Spot::Corner, -1, true }, { PROP_SACK, Spot::Near, 0, false } } },
    // Кузнец: стойка с инструментом и бочка для закалки рядом, ящик.
    { 3, { { PROP_TOOL_RACK, Spot::Wall, -1, true }, { PROP_BARREL, Spot::NearWall, 0, true },
           { PROP_CRATE, Spot::Corner, -1, false } } },
    // Знахарь: полка со склянками, травы сохнут на столе.
    { 3, { { PROP_SHELF, Spot::Wall, -1, true }, { PROP_TABLE, Spot::Center, -1, true },
           { PROP_HERBS, Spot::OnTable, 1, true } } },
    // Товар: ящики, мешок, бочка.
    { 4, { { PROP_CRATE, Spot::Corner, -1, true }, { PROP_CRATE, Spot::NearWall, 0, false },
           { PROP_SACK, Spot::Wall, -1, false }, { PROP_BARREL, Spot::Corner, -1, false } } },
    // Земледелец: сноп в углу, мешок зерна рядом, ведро.
    { 3, { { PROP_SHEAF, Spot::Corner, -1, true }, { PROP_SACK, Spot::Near, 0, false },
           { PROP_BUCKET, Spot::Wall, -1, false } } },
    // Лесоруб: поленья у стены, ящик.
    { 2, { { PROP_LOG_STACK, Spot::Wall, -1, true }, { PROP_CRATE, Spot::Corner, -1, false } } },
    // Рудокоп: корзина с рудой в углу, ящик, бочка.
    { 3, { { PROP_ORE_BASKET, Spot::Corner, -1, true }, { PROP_CRATE, Spot::NearWall, 0, false },
           { PROP_BARREL, Spot::Corner, -1, false } } },
    // Охотник: шкура на распорке у стены, бочка солонины, мешок.
    { 3, { { PROP_PELTS, Spot::Wall, -1, true }, { PROP_BARREL, Spot::Corner, -1, false },
           { PROP_SACK, Spot::Near, 1, false } } },
    // Страж: лавка у стены, сундук в углу.
    { 2, { { PROP_BENCH, Spot::Wall, -1, true }, { PROP_CHEST, Spot::Corner, -1, false } } },
    // Застолье таверны: стол посреди зала, скамья к нему, стул напротив,
    // посуда на столе.
    { 4, { { PROP_TABLE, Spot::Center, -1, true }, { PROP_BENCH, Spot::Near, 0, true },
           { PROP_CHAIR, Spot::Near, 0, false }, { PROP_DISHES, Spot::OnTable, 0, false } } },
    // Верстак мастерской: стойка с инструментом у стены, стол-верстак,
    // ящик заготовок в углу.
    { 3, { { PROP_TOOL_RACK, Spot::Wall, -1, true }, { PROP_TABLE, Spot::Center, -1, true },
           { PROP_CRATE, Spot::Corner, -1, false } } },
};
static_assert(sizeof(GROUPS) / sizeof(GROUPS[0]) == (usize)Group::Count, "по группе на каждый Group");

/// Таблица групп не ломает планировщик: опора — первая вещь без
/// опоры; шаг «рядом» и «на столе» ссылается на поставленный раньше
/// шаг; «на столе» — на стол; все вещи — вещи интерьеров.
constexpr bool groupsValid() {
    for (const GroupDef& g : GROUPS) {
        if (g.n < 1 || g.n > STEPS_MAX || g.s[0].anchor != -1 || !g.s[0].required) return false;
        if (g.s[0].spot == Spot::Near || g.s[0].spot == Spot::NearWall || g.s[0].spot == Spot::OnTable)
            return false;
        for (u32 i = 0; i < g.n; ++i) {
            const Step& st = g.s[i];
            if (!isPropBlock(st.block)) return false;
            const bool needsAnchor = st.spot == Spot::Near || st.spot == Spot::NearWall ||
                                     st.spot == Spot::OnTable;
            if (needsAnchor && (st.anchor < 0 || (u32)st.anchor >= i)) return false;
            if (st.anchor >= (i8)i) return false;
            if (st.spot == Spot::OnTable && g.s[(u32)st.anchor].block != PROP_TABLE) return false;
        }
    }
    return true;
}
static_assert(groupsValid(), "таблица групп интерьеров");

/// Что в доме по хозяину: обязательные группы и из чего добрать.
/// Обязательные ставятся по порядку: где спать, рабочее место — по
/// ним видно, чей дом, — потом остальное; в тесной комнате до стола у
/// селянина может и не дойти.
struct RolePlan {
    Group base[3];
    u8    nBase;
    Group pool[3];
    u8    nPool;
};

constexpr RolePlan ROLE_PLANS[] = {
    /* Elder      */ { { Group::Sleep, Group::Study }, 2, { Group::Hearth, Group::Meal, Group::Pantry }, 3 },
    /* Trader     */ { { Group::Sleep, Group::Goods }, 2, { Group::Meal, Group::Hearth, Group::Pantry }, 3 },
    /* Smith      */ { { Group::Sleep, Group::Forge }, 2, { Group::Meal, Group::Hearth, Group::Pantry }, 3 },
    /* Healer     */ { { Group::Sleep, Group::Herbs }, 2, { Group::Hearth, Group::Meal, Group::Study }, 3 },
    /* Guard      */ { { Group::Sleep, Group::GuardKit }, 2, { Group::Meal, Group::Pantry }, 2 },
    /* Farmer     */ { { Group::Sleep, Group::FarmTools, Group::Meal }, 3, { Group::Hearth, Group::Pantry }, 2 },
    /* Woodcutter */ { { Group::Sleep, Group::WoodTools, Group::Meal }, 3, { Group::Hearth, Group::Pantry }, 2 },
    /* Miner      */ { { Group::Sleep, Group::MineTools, Group::Meal }, 3, { Group::Hearth, Group::Pantry }, 2 },
    /* Hunter     */ { { Group::Sleep, Group::HuntTools, Group::Meal }, 3, { Group::Hearth, Group::Pantry }, 2 },
    // Хозяева общих построек живут в них и своего дома не получают
    // (houseOwners); планы — на случай, если дом всё же их.
    /* Innkeeper  */ { { Group::Sleep, Group::Feast }, 2, { Group::Hearth, Group::Pantry }, 2 },
    /* Master     */ { { Group::Sleep, Group::Workbench }, 2, { Group::Meal, Group::Pantry }, 2 },
    /* Store      */ { { Group::Goods, Group::Pantry }, 2, { Group::Goods, Group::Pantry }, 2 },
    // Общие постройки. Трактирщик спит наверху, в комнате постояльцев
    // (LODGING_PLAN); мастер — в самой мастерской, у верстака
    // (решение автора 13 октября 2026). В складе не живут.
    /* Tavern     */ { { Group::Feast, Group::Hearth }, 2, { Group::Feast, Group::Pantry, Group::Meal }, 3 },
    /* Workshop   */ { { Group::Workbench, Group::Sleep, Group::Goods }, 3, { Group::Pantry, Group::Hearth, Group::Meal }, 3 },
    /* Warehouse  */ { { Group::Goods, Group::Pantry, Group::Goods }, 3, { Group::Goods, Group::Pantry }, 2 },
};
static_assert(sizeof(ROLE_PLANS) / sizeof(ROLE_PLANS[0]) == (usize)Household::Count,
              "по плану на каждого хозяина, в порядке Household");

/// Комнаты многокомнатной постройки (RoomUse) — свои планы. Нижняя
/// комната, когда спят наверху (Day), берёт план хозяина без «где
/// спать» (planFor).
constexpr RolePlan BEDROOM_PLAN = { { Group::Sleep }, 1, { Group::Study, Group::Pantry }, 2 };
constexpr RolePlan LODGING_PLAN = { { Group::Sleep, Group::Sleep }, 2, { Group::Sleep, Group::Meal }, 2 };
constexpr RolePlan LOFT_PLAN    = { { Group::Goods, Group::Pantry }, 2, { Group::Goods, Group::Pantry }, 2 };

/// План комнаты по хозяину и назначению.
RolePlan planFor(Household role, RoomUse use) {
    const u32 r = (u32)role < (u32)Household::Count ? (u32)role : (u32)Household::Store;
    switch (use) {
        case RoomUse::Bedroom: return BEDROOM_PLAN;
        case RoomUse::Lodging: return LODGING_PLAN;
        case RoomUse::Loft:    return LOFT_PLAN;
        case RoomUse::Day: {
            // Кровать — наверху: внизу то, по чему видно хозяина, и
            // остальное.
            RolePlan p = ROLE_PLANS[r];
            u8 n = 0;
            for (u8 i = 0; i < p.nBase; ++i)
                if (p.base[i] != Group::Sleep) p.base[n++] = p.base[i];
            p.nBase = n;
            return p;
        }
        case RoomUse::Whole:
        default:               return ROLE_PLANS[r];
    }
}

/// Уклад тянет к своему: хлебная деревня запасливее, в каменной больше
/// читают, сторожевая ест за общим столом, в лесной всегда горит очаг.
constexpr Group STYLE_FAVOURITE[] = {
    Group::Pantry, Group::Study, Group::Meal, Group::Hearth,
};
static_assert(sizeof(STYLE_FAVOURITE) / sizeof(STYLE_FAVOURITE[0]) == (usize)VillageStyle::Count,
              "по любимой группе на каждый уклад");

constexpr i32 GRID = ROOM_MAX;

struct Planner {
    i32 W = 0, D = 0;                 ///< клеток пола по X и Z
    i32 doorU = 0, doorV = 0;         ///< клетка за дверью: всегда свободна
    /// Клетка у лестницы (Room::exit): тоже свободна, и к ней от двери
    /// есть путь. Нет второго прохода — она же дверь.
    i32 exitU = 0, exitV = 0;
    u8  open = 0;                     ///< стороны без стены (Room::open)
    u16 cell[GRID][GRID] = {};        ///< что стоит на полу; AIR — пусто
    bool topped[GRID][GRID] = {};     ///< на столе уже что-то лежит
    PlacedProp* out = nullptr;
    u32 n = 0;
    i32 x0 = 0, z0 = 0, y = 0;        ///< мир клетки (0, 0) и высота пола
    u32 floorUsed = 0;
    u32 floorMax = 0;

    bool inside(i32 u, i32 v) const { return u >= 0 && v >= 0 && u < W && v < D; }
    bool freeAt(i32 u, i32 v) const {
        return inside(u, v) && cell[u][v] == AIR && !(u == doorU && v == doorV) &&
               !(u == exitU && v == exitV);
    }
    /// Сколько стен у клетки: сторона без стены (Room::open) — не стена.
    u32 walls(i32 u, i32 v) const {
        return (u == 0 && !(open & ROOM_OPEN_NEG_X) ? 1u : 0u) + (u == W - 1 && !(open & ROOM_OPEN_POS_X) ? 1u : 0u) +
               (v == 0 && !(open & ROOM_OPEN_NEG_Z) ? 1u : 0u) + (v == D - 1 && !(open & ROOM_OPEN_POS_Z) ? 1u : 0u);
    }
    /// Клетка у стены. Клетка за дверью — у стены с проёмом — в
    /// кандидаты не попадает вовсе (freeAt), а её соседи вдоль той же
    /// стены стоят у сплошной стены.
    bool byWall(i32 u, i32 v) const { return walls(u, v) > 0; }

    /// Проход: от клетки за дверью по полу, где пусто или мелочь, — до
    /// соседа каждой мебели.
    bool passable() const {
        bool seen[GRID][GRID] = {};
        i32 qu[GRID * GRID], qv[GRID * GRID];
        i32 head = 0, tail = 0;
        seen[doorU][doorV] = true;
        qu[tail] = doorU; qv[tail] = doorV; ++tail;
        constexpr i32 SIDE[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
        while (head < tail) {
            const i32 u = qu[head], v = qv[head];
            ++head;
            for (const auto& s : SIDE) {
                const i32 a = u + s[0], b = v + s[1];
                if (!inside(a, b) || seen[a][b] || propIsFurniture(cell[a][b])) continue;
                seen[a][b] = true;
                qu[tail] = a; qv[tail] = b; ++tail;
            }
        }
        if (!seen[exitU][exitV]) return false;   // к лестнице не пройти
        for (i32 u = 0; u < W; ++u)
            for (i32 v = 0; v < D; ++v) {
                if (!propIsFurniture(cell[u][v])) continue;
                bool reach = false;
                for (const auto& s : SIDE) {
                    const i32 a = u + s[0], b = v + s[1];
                    reach |= inside(a, b) && seen[a][b];
                }
                if (!reach) return false;
            }
        return true;
    }
};

/// Клетки-кандидаты места, каждый набор — по кругу с `turn`: угол —
/// четыре угла, середина — внутренние клетки, а за ними — весь
/// периметр (обход: −Z слева направо, +X, +Z справа налево, −X). Не
/// встала группа ни в одном углу — пусть встанет у стены.
u32 candidates(const Planner& pl, Spot spot, u32 turn, i32 cu[], i32 cv[]) {
    u32 m = 0;
    i32 au[GRID * GRID], av[GRID * GRID];
    u32 k = 0;
    // Только у стены: клетки у стороны без стены (лестница) — не
    // «у стены» и не угол, а в середину (внутренние клетки) не входят:
    // туда не встаёт ничего — это проход вдоль лестницы.
    auto add = [&](i32 u, i32 v, bool wallOnly = true) {
        if (!pl.freeAt(u, v)) return;
        if (wallOnly && !pl.byWall(u, v)) return;
        for (u32 i = 0; i < m + k; ++i)
            if ((i < m ? cu[i] : au[i - m]) == u && (i < m ? cv[i] : av[i - m]) == v) return;
        au[k] = u; av[k] = v; ++k;
    };
    auto flush = [&]() {
        for (u32 i = 0; i < k; ++i) {
            const u32 j = (i + turn) % k;
            cu[m + i] = au[j]; cv[m + i] = av[j];
        }
        m += k;
        k = 0;
    };
    if (spot == Spot::Corner) {
        for (const auto& c : { std::pair<i32, i32>{ 0, 0 }, { pl.W - 1, 0 }, { pl.W - 1, pl.D - 1 }, { 0, pl.D - 1 } })
            if (pl.walls(c.first, c.second) >= 2) add(c.first, c.second);
        flush();
    } else if (spot == Spot::Center) {
        for (i32 v = 1; v < pl.D - 1; ++v)
            for (i32 u = 1; u < pl.W - 1; ++u) add(u, v, false);
        flush();
    }
    for (i32 u = 0; u < pl.W; ++u) add(u, 0);
    for (i32 v = 1; v < pl.D; ++v) add(pl.W - 1, v);
    for (i32 u = pl.W - 2; u >= 0; --u) add(u, pl.D - 1);
    for (i32 v = pl.D - 2; v >= 1; --v) add(0, v);
    flush();
    return m;
}

void put(Planner& pl, u16 block, i32 u, i32 v, bool onTable) {
    PlacedProp& p = pl.out[pl.n++];
    p.block = block;
    p.x = pl.x0 + u;
    p.z = pl.z0 + v;
    p.y = pl.y + (onTable ? 1 : 0);
    if (onTable) {
        pl.topped[u][v] = true;
    } else {
        pl.cell[u][v] = block;
        ++pl.floorUsed;
    }
}

/// Поставить группу целиком: опору — на первое место из кандидатов,
/// где встаёт вся группа. Каждая вещь берёт первое место, где проход
/// от двери остаётся; необязательной места нет — её нет, обязательной
/// — группа пробует следующее место опоры. Не вышло нигде — ничего.
bool placeGroup(Planner& pl, Group g, u64 key, u32 what) {
    const GroupDef& def = GROUPS[(u32)g];
    i32 cu[GRID * GRID], cv[GRID * GRID];
    const u32 turn = (u32)(content::aspectOf(key, content::RAND_ID_INTERIOR, 1u + what) & 0xFFFFu);
    const u32 m = candidates(pl, def.s[0].spot, turn, cu, cv);

    for (u32 c = 0; c < m; ++c) {
        if (pl.n >= HOUSE_PROPS_MAX || pl.floorUsed >= pl.floorMax) return false;
        // Снимок: группа ставится целиком или откатывается.
        const Planner before = pl;
        i32 at[STEPS_MAX][2] = {};
        bool placed[STEPS_MAX] = {};
        put(pl, def.s[0].block, cu[c], cv[c], false);
        if (!pl.passable()) { pl = before; continue; }
        at[0][0] = cu[c]; at[0][1] = cv[c]; placed[0] = true;

        bool ok = true;
        for (u32 i = 1; i < def.n && ok; ++i) {
            const Step& st = def.s[i];
            if (st.anchor >= 0 && !placed[(u32)st.anchor]) { ok = !st.required; continue; }
            if (pl.n >= HOUSE_PROPS_MAX) { ok = !st.required; continue; }
            if (st.spot == Spot::OnTable) {
                const i32 u = at[st.anchor][0], v = at[st.anchor][1];
                if (pl.cell[u][v] == PROP_TABLE && !pl.topped[u][v]) {
                    put(pl, st.block, u, v, true);
                    at[i][0] = u; at[i][1] = v; placed[i] = true;
                }
            } else if (pl.floorUsed < pl.floorMax) {
                i32 su[GRID * GRID], sv[GRID * GRID];
                u32 k = 0;
                if (st.spot == Spot::Near || st.spot == Spot::NearWall) {
                    constexpr i32 SIDE[4][2] = { { 0, -1 }, { -1, 0 }, { 0, 1 }, { 1, 0 } };
                    const i32 au = at[st.anchor][0], av = at[st.anchor][1];
                    for (u32 q = 0; q < 4; ++q) {
                        const auto& s = SIDE[(q + turn + i) & 3u];
                        const i32 u = au + s[0], v = av + s[1];
                        if (!pl.freeAt(u, v)) continue;
                        if (st.spot == Spot::NearWall && !pl.byWall(u, v)) continue;
                        su[k] = u; sv[k] = v; ++k;
                    }
                } else {
                    k = candidates(pl, st.spot, turn + i * 7u, su, sv);
                }
                for (u32 j = 0; j < k && !placed[i]; ++j) {
                    const Planner step = pl;
                    put(pl, st.block, su[j], sv[j], false);
                    if (pl.passable()) { at[i][0] = su[j]; at[i][1] = sv[j]; placed[i] = true; }
                    else pl = step;
                }
            }
            if (!placed[i] && st.required) ok = false;
        }
        if (ok) return true;
        pl = before;
    }
    return false;
}

} // namespace

u32 furnishPlan(const Room& room, Household role, VillageStyle style, u64 key,
                PlacedProp out[HOUSE_PROPS_MAX], RoomUse use) {
    Planner pl;
    pl.W = room.w;
    pl.D = room.d;
    if (pl.W < 2 || pl.D < 2 || pl.W > GRID || pl.D > GRID) return 0;
    pl.x0 = room.x;
    pl.z0 = room.z;
    pl.y = room.floorY;
    pl.out = out;
    // Пол занят не больше чем наполовину: дом, а не склад, — кроме
    // амбара и склада, где и держат добро.
    const u32 cells = (u32)(pl.W * pl.D);
    const bool storage = role == Household::Store || role == Household::Warehouse || use == RoomUse::Loft;
    pl.floorMax = storage ? cells - 2u : cells / 2u;
    pl.doorU = room.doorX - room.x;
    pl.doorV = room.doorZ - room.z;
    if (!pl.inside(pl.doorU, pl.doorV)) return 0;
    pl.open = room.open;
    pl.exitU = room.exit ? room.exitX - room.x : pl.doorU;
    pl.exitV = room.exit ? room.exitZ - room.z : pl.doorV;
    if (!pl.inside(pl.exitU, pl.exitV)) return 0;

    const RolePlan plan = planFor(role, use);
    u32 what = 0;
    for (u32 i = 0; i < plan.nBase; ++i) placeGroup(pl, plan.base[i], key, what++);

    // Добор: одна-две группы из запаса, любимая укладом — первой, если
    // она в запасе; прочие — по ключу дома. Это и делает два дома
    // кузнецов разными по составу, а не по сдвигу сундука.
    const u64 roll = content::aspectOf(key, content::RAND_ID_INTERIOR, 0);
    const u32 extras = 1u + (u32)(roll & 1u);
    Group order[4];
    u32 nOrder = 0;
    const Group fav = STYLE_FAVOURITE[(u32)style < (u32)VillageStyle::Count ? (u32)style : 0u];
    bool favFirst = false;
    for (u32 i = 0; i < plan.nPool && !favFirst; ++i)
        if (plan.pool[i] == fav) { order[nOrder++] = fav; favFirst = true; }
    const u32 shift = plan.nPool ? (u32)(roll >> 8) % plan.nPool : 0u;
    for (u32 i = 0; i < plan.nPool; ++i) {
        const Group g = plan.pool[(i + shift) % plan.nPool];
        if (!(favFirst && g == fav)) order[nOrder++] = g;
    }
    u32 taken = 0;
    for (u32 i = 0; i < nOrder && taken < extras; ++i)
        if (placeGroup(pl, order[i], key, what++)) ++taken;
    return pl.n;
}

u64 roomKey(u64 building, u32 index) {
    return index == 0 ? building : content::identityKey(building, content::ID_ROOM, index);
}

u64 houseKey(u64 worldSeed, i32 sx, i32 sz, u32 plot) {
    const u64 id = ((u64)(u32)sx << 32) | (u64)(u32)sz;   // settlement::settlementId
    return content::buildingIdentity(worldSeed, id, plot);
}

void furnishRoom(Chunk& c, const Room& room, Household role, VillageStyle style, u64 key, RoomUse use) {
    PlacedProp props[HOUSE_PROPS_MAX];
    const u32 n = furnishPlan(room, role, style, key, props, use);
    for (u32 i = 0; i < n; ++i) putWorld(c, props[i].x, props[i].y, props[i].z, props[i].block, true);
}

} // namespace world
