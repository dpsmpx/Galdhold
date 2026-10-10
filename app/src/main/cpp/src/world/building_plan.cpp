/**
 * @file building_plan.cpp
 * @brief Генератор структур: план строения и его укладка в чанк.
 */
// Генерация мира одинакова бит в бит на любой платформе (DECISIONS Р2):
// строгая плавающая точка — до всех включений (core/det_math.h).
#include "../core/det_math.h"
STRICT_FP_BEGIN
#include "building_plan.h"
#include "block_types.h"
#include "terrain.h"
#include <algorithm>

namespace world {
using namespace feat_util;

BuildingPlan housePlan(const TerrainGenerator& terrain, i32 wx, i32 wz, i32 w, i32 d, u32 rng,
                       Facing face, const VillageMaterials& kit)
{
    BuildingPlan plan;
    // Дом меньше четырёх блоков по стороне — это не дом, а будка: в
    // нём не разместить ни двери, ни окна.
    if (w < 4) w = 4;
    if (d < 4) d = 4;

    const i32 centerX = wx + w / 2, centerZ = wz + d / 2;
    const i32 surf = terrain.surfaceHeight(centerX, centerZ);
    plan.floorY = surf;

    // Выровнять землю под домом и на шаг вокруг; под всем — каменный
    // фундамент, он же пол.
    plan.level(wx - 1, wz - 1, wx + w, wz + d, surf);
    plan.fill({ wx - 1, surf - 1, wz - 1 }, { wx + w, surf - 1, wz + d }, STONE);

    constexpr i32 WALL_H = 4;
    const i32 top = surf + WALL_H - 1;

    // Стены: поле из материала уклада, внутри — воздух.
    plan.fill({ wx, surf, wz },         { wx + w - 1, top, wz },         kit.wall);
    plan.fill({ wx, surf, wz + d - 1 }, { wx + w - 1, top, wz + d - 1 }, kit.wall);
    plan.fill({ wx, surf, wz },         { wx, top, wz + d - 1 },         kit.wall);
    plan.fill({ wx + w - 1, surf, wz }, { wx + w - 1, top, wz + d - 1 }, kit.wall);
    plan.fill({ wx + 1, surf, wz + 1 }, { wx + w - 2, top, wz + d - 2 }, AIR);

    // Угловые стойки из бревна: они и держат силуэт. Без них стена —
    // однотонная плоскость.
    for (const i32 x : { wx, wx + w - 1 })
        for (const i32 z : { wz, wz + d - 1 })
            plan.fill({ x, surf, z }, { x, top, z }, kit.post);

    // Дверь — в стене, обращённой к центру деревни, проём в два блока.
    // Раньше она всегда была в -Z, и у половины домов вход смотрел в
    // поле. Угол занят стойкой — дверь туда не встаёт.
    const i32 doorX = wx + 1 + (i32)(rng % (u32)(w - 2));
    const i32 doorZ = wz + 1 + (i32)((rng >> 8) % (u32)(d - 2));
    glm::ivec2 door{ 0 };
    switch (face) {
        case Facing::NegZ: door = { doorX, wz };         break;
        case Facing::PosZ: door = { doorX, wz + d - 1 }; break;
        case Facing::NegX: door = { wx, doorZ };         break;
        case Facing::PosX: door = { wx + w - 1, doorZ }; break;
    }
    plan.fill({ door.x, surf, door.y }, { door.x, surf + 1, door.y }, AIR);

    // Окна — по одному на стену, на уровне глаз, ближе к середине.
    const i32 eye = surf + 2;
    plan.put({ wx,         eye, wz + d / 2 }, GLASS);
    plan.put({ wx + w - 1, eye, wz + d / 2 }, GLASS);
    plan.put({ wx + w / 2, eye, wz },         GLASS);
    plan.put({ wx + w / 2, eye, wz + d - 1 }, GLASS);

    // Двускатная кровля вдоль длинной стороны, со свесом в один блок.
    //
    // Плоская нашлёпка сверху читалась кустом, а не крышей: именно
    // скат и делает дом домом.
    //
    // Скаты обязаны СОЙТИСЬ. Пока каждый уровень просто сдвигался
    // внутрь на блок, при нечётной ширине они останавливались, не
    // встретившись, и вдоль всего конька оставалась щель: дом стоял с
    // открытым верхом. Поэтому уровень, на котором стороны сошлись,
    // закрывается целиком. Под скатом — воздух, иначе чердак зальётся
    // соломой.
    const bool alongZ = (w <= d);
    const i32 span = alongZ ? w : d;
    // Ряд кровли на уровне y от t0 до t1 поперёк конька, на всю длину
    // дома со свесом.
    auto row = [&](i32 y, i32 t0, i32 t1, u16 block) {
        if (alongZ) plan.fill({ wx + t0, y, wz - 1 }, { wx + t1, y, wz + d }, block);
        else        plan.fill({ wx - 1, y, wz + t0 }, { wx + w, y, wz + t1 }, block);
    };
    for (i32 lvl = 0; ; ++lvl) {
        const i32 y = surf + WALL_H + lvl;
        const i32 lo = lvl - 1, hi = span - lvl;          // -1 даёт свес
        if (lo >= hi - 1) { row(y, lo, hi, kit.roof); break; }
        row(y, lo, lo, kit.roof);
        row(y, hi, hi, kit.roof);
        if (lo + 1 <= hi - 1) row(y, lo + 1, hi - 1, AIR);
    }

    // Фонарь под потолком. Раньше здесь лежала лужа ЛАВЫ.
    plan.put({ centerX, top, centerZ }, LANTERN);
    return plan;
}

void stampPlan(Chunk& c, const TerrainGenerator& terrain, const BuildingPlan& plan) {
    // Только своя часть: план обходится в пересечении с чанком, а
    // соседний чанк положит свою.
    const i32 bx0 = c.coord.x * CHUNK_SIZE, bx1 = bx0 + CHUNK_SIZE - 1;
    const i32 bz0 = c.coord.z * CHUNK_SIZE, bz1 = bz0 + CHUNK_SIZE - 1;
    for (const PlanOp& op : plan.ops) {
        const i32 x0 = std::max(op.lo.x, bx0), x1 = std::min(op.hi.x, bx1);
        const i32 z0 = std::max(op.lo.z, bz0), z1 = std::min(op.hi.z, bz1);
        if (x0 > x1 || z0 > z1) continue;
        switch (op.kind) {
            case PlanOp::Kind::Level: {
                const i32 y = op.lo.y;
                for (i32 z = z0; z <= z1; ++z)
                    for (i32 x = x0; x <= x1; ++x) {
                        const i32 sh = terrain.surfaceHeight(x, z);
                        for (i32 yy = y; yy < sh; ++yy) putWorld(c, x, yy, z, AIR, true);
                        for (i32 yy = sh; yy < y; ++yy) putWorld(c, x, yy, z, DIRT, true);
                    }
                break;
            }
            case PlanOp::Kind::Fill:
                for (i32 y = op.lo.y; y <= op.hi.y; ++y)
                    for (i32 z = z0; z <= z1; ++z)
                        for (i32 x = x0; x <= x1; ++x) putWorld(c, x, y, z, op.block, true);
                break;
        }
    }
}

} // namespace world
