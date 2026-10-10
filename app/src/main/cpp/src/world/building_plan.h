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
#include <glm/glm.hpp>
#include <vector>

namespace world {

class TerrainGenerator;

/// Одно действие плана. Границы — включительно.
struct PlanOp {
    enum class Kind : u8 {
        /// Земля под прямоугольником [lo.x..hi.x] × [lo.z..hi.z] — на
        /// высоту lo.y: выше — воздух до прежней поверхности, ниже —
        /// земля от неё. Рельеф спрашивается у генератора, а не у чанка:
        /// так соседний чанк выравнивает так же.
        Level,
        /// Коробка lo..hi целиком одним блоком.
        Fill,
    };
    Kind       kind  = Kind::Fill;
    glm::ivec3 lo{ 0 }, hi{ 0 };
    u16        block = 0;
};

struct BuildingPlan {
    std::vector<PlanOp> ops;
    /// Высота пола основной комнаты: на ней стоят вещи (furnishRoom).
    i32 floorY = 0;

    void level(i32 x0, i32 z0, i32 x1, i32 z1, i32 y) {
        ops.push_back({ PlanOp::Kind::Level, { x0, y, z0 }, { x1, y, z1 }, 0 });
    }
    void fill(const glm::ivec3& lo, const glm::ivec3& hi, u16 block) {
        ops.push_back({ PlanOp::Kind::Fill, lo, hi, block });
    }
    void put(const glm::ivec3& at, u16 block) { fill(at, at, block); }
};

/// Дом деревни на участке: угол (wx, wz) со стенами, размер w × d, дверь
/// в стене `face`, место двери — от `rng`, материалы — уклад деревни.
/// Каменный цоколь, стены из доски, угловые стойки, окно на стену,
/// двускатная кровля со свесом вдоль длинной стороны, фонарь под
/// коньком (docs/VILLAGE_STYLE_GUIDE.md, §2).
BuildingPlan housePlan(const TerrainGenerator& terrain, i32 wx, i32 wz, i32 w, i32 d, u32 rng,
                       Facing face, const VillageMaterials& kit);

/// Положить в чанк свою часть плана.
void stampPlan(Chunk& c, const TerrainGenerator& terrain, const BuildingPlan& plan);

} // namespace world
