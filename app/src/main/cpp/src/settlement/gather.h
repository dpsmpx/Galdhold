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

namespace settlement {

struct Settlement;

/// Растение у колодца, которое рвут жители: место, вид и вариант по
/// генерации — каким оно стоит спелым.
struct GatherPlant {
    glm::ivec3       cell{ 0 };
    world::FloraKind kind{};
    u8               variant = 0;
};

/// Мир для сбора: растения у колодца и их правки.
class GatherWorld {
public:
    virtual ~GatherWorld() = default;
    /// Растения у колодца деревни, которые рвут (gatherYield), по
    /// генерации, в порядке клеток. nullptr — мира нет: сбора нет.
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
};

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
