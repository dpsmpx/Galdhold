/**
 * @file gather.h
 * @brief Сбор жителями в свободное время (ROADMAP 3.4.14, шаг 8): мир,
 *        в котором рвут, — настоящие растения у колодца деревни.
 *
 * Решение автора 25 октября 2026: записи зарослей нет — правда в самих
 * растениях. Каждые сутки поселения жители рвут настоящие растения у
 * колодца, правки ложатся в хранилище мира и там, где чанки не
 * построены; какой куст — по ключу суток; рядом с игроком житель рвёт
 * те же. Поселение видит мир только через GatherWorld: запись остаётся
 * данными (Р3), а как мир устроен — знает игра (npc/gather_world).
 */
#pragma once
#include "../core/types.h"
#include "../world/flora_kinds.h"
#include <glm/glm.hpp>
#include <vector>

namespace world { class TerrainGenerator; }

namespace settlement {

struct Settlement;

/// Растение у колодца, которое рвут жители: место, вид и вариант по
/// генерации — каким оно стоит спелым.
struct GatherPlant {
    glm::ivec3       cell{ 0 };
    world::FloraKind kind{};
    u8               variant = 0;
};

/// Порядок растений у колодца — по клетке, затем по виду: в одной
/// клетке генератор ставит и подлесок, и траву или цветы. Один на
/// всех, кто их сортирует и ищет (GatherWorld::plantsOf, gatherQueue,
/// Settlements::gatherPick): ровня в std::sort иначе зависела бы от
/// библиотеки.
inline bool gatherPlantBefore(const GatherPlant& a, const GatherPlant& b) {
    if (a.cell.x != b.cell.x) return a.cell.x < b.cell.x;
    if (a.cell.y != b.cell.y) return a.cell.y < b.cell.y;
    if (a.cell.z != b.cell.z) return a.cell.z < b.cell.z;
    return a.kind < b.kind;
}

/// Мир для сбора: растения у колодца и их правки.
class GatherWorld {
public:
    virtual ~GatherWorld() = default;
    /// Растения у колодца деревни, которые рвут (gatherYield), по
    /// генерации, в порядке gatherPlantBefore. nullptr — мира нет или
    /// рвать нечего: сбора нет.
    virtual const std::vector<GatherPlant>* plantsOf(const Settlement& s) = 0;
    /// Спелое ли растение в час мира t: стоит (земля под ним цела,
    /// место не занято) и не сорвано к этому часу.
    virtual bool ripeAt(const GatherPlant& p, f64 t) = 0;
    /// Сорвать: правка мира — растение сорвано до часа `until` (и в
    /// непостроенном чанке). false — правка не легла.
    virtual bool pick(const GatherPlant& p, f64 until) = 0;
    /// Поселение прожило сутки до часа `t`: о спелости раньше него оно
    /// больше не спросит, и память мира о сорванном, отросшем к `t`, ему
    /// не нужна.
    virtual void settle(const Settlement& s, f64 t) { (void)s; (void)t; }
    /// Растения у колодца, посчитанные заранее (wellPlants в заготовке
    /// региона, Settlements::prefetch) для этого рельефа и зерна: plantsOf
    /// их уже не считает. Мир другой или растения деревни уже посчитаны —
    /// ничего.
    virtual void adopt(const world::TerrainGenerator& terrain, u64 worldSeed, const Settlement& s,
                       std::vector<GatherPlant>&& plants) {
        (void)terrain; (void)worldSeed; (void)s; (void)plants;
    }
};

/// У колодца ли клетка: середина клетки от середины колодца не дальше
/// радиуса сбора. Одно правило у wellPlants и у хранилища мира
/// (npc::WorldGather::keeps).
bool nearWell(i32 x, i32 z, const glm::ivec3& well, f32 radius);

/// Растения у колодца поселения, которые рвут жители, — по генерации, в
/// порядке gatherPlantBefore. Чанки вокруг колодца строятся отдельно,
/// мимо мира, тем же путём, что строит их TerrainSource::generate, и без
/// правок: растение — каким его ставит генератор при любом порядке
/// загрузки. Чистая функция рельефа и зерна, поэтому её зовёт и
/// заготовка региона в рабочем потоке (Settlements::prefetch): на
/// главном потоке постройка этих чанков была почти всей ценой первого
/// вопроса к деревне (аудит AA-готовности, SIM-001, INTEG-010).
void wellPlants(const world::TerrainGenerator& terrain, u64 worldSeed, const Settlement& s,
                std::vector<GatherPlant>& out);

/// Час сбора суток `day` (номер, который закроет полночь): утро —
/// посреди от рассвета до начала работы.
f64 gatherTime(u64 day);

/// Что растение даёт в руки и на склад, сорванное жителем: ягоды куста
/// (`[villagers] berries_per_bush`), цветок его цвета, волокно. false —
/// растение не из тех, что рвут, или не спелое.
bool gatherYield(world::FloraKind kind, u8 variant, u16& item, u32& count);

/// Порядок растений в сутки `day`: ключ суток поселения по месту
/// (content::RAND_GATHER_PLANT). Меньше — раньше.
u64 gatherPlantKey(const Settlement& s, u64 day, const glm::ivec3& cell);

/// Растения у колодца, спелые в час t, в порядке ключа суток `day`.
void gatherQueue(const Settlement& s, GatherWorld& w, u64 day, f64 t,
                 std::vector<const GatherPlant*>& out);

/// Срок, до которого сорванное жителем в сутки `day` растение стоит
/// сорванным: час t плюс отрастание вида, ±разброс по ключу места и
/// суток (content::RAND_REGROW).
f64 gatherRegrowUntil(const Settlement& s, u64 day, const GatherPlant& p, f64 t);

} // namespace settlement
