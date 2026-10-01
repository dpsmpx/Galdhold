/**
 * @file slice.cpp
 * @brief Мир: срез у начала пути — что стоит вокруг стартовой деревни.
 */
#include "slice.h"
#include "features.h"
#include "terrain.h"
#include <algorithm>
#include <cstdlib>
#include <vector>

namespace world {

const char* sliceRoleName(SliceRole r) {
    switch (r) {
        case SliceRole::StartVillage: return "стартовая деревня";
        case SliceRole::NextVillage:  return "соседняя деревня";
        case SliceRole::Watchtower:   return "сторожевая башня";
        case SliceRole::Ruin:         return "руина";
        case SliceRole::Lair:         return "логово";
        case SliceRole::Dungeon:      return "подземелье";
        default:                      return "?";
    }
}

bool SlicePlan::complete() const { return found() == (u32)SliceRole::Count; }

u32 SlicePlan::found() const {
    u32 n = 0;
    for (const SliceSite& s : sites) n += s.exists ? 1u : 0u;
    return n;
}

namespace {

/// Ячейка роли при дороге на восток; на юг — то же, отражённое по
/// диагонали (x и z меняются местами). Околица — ячейки −1 по любой
/// оси — остаётся пустой: там просыпаются, а не ходят.
glm::ivec2 eastCell(SliceRole r) {
    switch (r) {
        case SliceRole::StartVillage: return { 0,  0 };
        case SliceRole::NextVillage:  return { 1,  0 };
        case SliceRole::Watchtower:   return { 1, -1 };
        case SliceRole::Ruin:         return { 0,  1 };
        case SliceRole::Lair:         return { 1,  1 };
        case SliceRole::Dungeon:      return { 2,  0 };
        default:                      return { 0,  0 };
    }
}

glm::ivec2 cellOf(SliceRole r, bool east) {
    const glm::ivec2 c = eastCell(r);
    return east ? c : glm::ivec2{ c.y, c.x };
}

/// Кандидат: точка ячейки в мировых координатах и его очередь.
struct Candidate {
    i32 x = 0, z = 0;
    i64 order = 0;
};

/// Узлы сетки шагом step в квадрате [lo, hi] от угла ячейки — по
/// осям «вдоль дороги» и «поперёк». Ось вдоль дороги — X при дороге
/// на восток и Z при дороге на юг: так раскладка отражается целиком.
std::vector<Candidate> gridIn(glm::ivec2 cell, bool east, i32 alongLo, i32 alongHi,
                              i32 acrossLo, i32 acrossHi, i32 step) {
    std::vector<Candidate> out;
    const i32 bx = cell.x * SUPER_CHUNK_BLOCKS, bz = cell.y * SUPER_CHUNK_BLOCKS;
    for (i32 a = alongLo; a <= alongHi; a += step)
        for (i32 c = acrossLo; c <= acrossHi; c += step) {
            Candidate k;
            k.x = bx + (east ? a : c);
            k.z = bz + (east ? c : a);
            out.push_back(k);
        }
    return out;
}

/// Очередь по близости к точке; равные — по хэшу, чтобы миры не
/// выбирали одно и то же место при одинаковом рельефе.
void orderByDistance(std::vector<Candidate>& v, i32 tx, i32 tz, u64 seed, u32 salt) {
    for (Candidate& k : v) {
        const i64 dx = k.x - tx, dz = k.z - tz;
        k.order = (dx * dx + dz * dz) * 64 +
                  (i64)(feat_util::hashXZ(k.x, k.z, seed ^ salt) & 63u);
    }
    std::stable_sort(v.begin(), v.end(),
                     [](const Candidate& a, const Candidate& b) { return a.order < b.order; });
}

void orderByHash(std::vector<Candidate>& v, u64 seed, u32 salt) {
    for (Candidate& k : v) k.order = (i64)feat_util::hashXZ(k.x, k.z, seed ^ salt);
    std::stable_sort(v.begin(), v.end(),
                     [](const Candidate& a, const Candidate& b) { return a.order < b.order; });
}

/// Первый кандидат, на котором место встаёт.
template <class Fits>
SliceSite firstFit(const std::vector<Candidate>& v, glm::ivec2 cell,
                   const TerrainGenerator& gen, Fits fits) {
    SliceSite s;
    s.cell = cell;
    for (const Candidate& k : v) {
        if (!fits(k.x, k.z)) continue;
        s.exists = true;
        s.center = { k.x, gen.surfaceHeight(k.x, k.z), k.z };
        return s;
    }
    return s;
}

/// Логово стоит на суше: середина и шесть из восьми точек на полпути
/// к краю. Иначе половина логова в воде, и звери стоят в озере.
bool lairGroundFits(const TerrainGenerator& gen, i32 x, i32 z) {
    const i32 dry = TerrainGenerator::SEA_LEVEL + 2;
    if (gen.surfaceHeight(x, z) < dry) return false;
    static const i32 P[8][2] = { { 24, 0 }, { -24, 0 }, { 0, 24 }, { 0, -24 },
                                 { 17, 17 }, { 17, -17 }, { -17, 17 }, { -17, -17 } };
    i32 wet = 0;
    for (const auto& p : P) wet += gen.surfaceHeight(x + p[0], z + p[1]) < dry ? 1 : 0;
    return wet <= 2;
}

/// Хэш ячейки — тот же, что даёт ей сетка построек (features.cpp,
/// layoutFor): от него у подземелья глубина, направление коридора и
/// вход, и срез обязан спрашивать про ТОТ вход, который будет вырезан.
u32 cellSeed(glm::ivec2 cell, u64 worldSeed) {
    return feat_util::hashXZ(cell.x, cell.y, worldSeed ^ 0x517);
}

SlicePlan planFor(u64 seed, const TerrainGenerator& gen, bool east) {
    SlicePlan p;
    p.worldSeed = seed;
    p.east = east;
    auto site = [&](SliceRole r) -> SliceSite& { return p.sites[(u32)r]; };

    // ---- Стартовая деревня: как можно ближе к месту появления ----
    //
    // Перебор точки появления идёт вокруг начала координат, и деревня
    // должна быть видна с первых шагов. Прежде её место бралось из
    // [32, 95] по каждой оси — здесь те же края и чуть дальше, ближние
    // первыми.
    {
        const glm::ivec2 cell = cellOf(SliceRole::StartVillage, east);
        auto v = gridIn(cell, east, 32, 128, 32, 128, 16);
        orderByDistance(v, 0, 0, seed, 0x51C1);
        site(SliceRole::StartVillage) = firstFit(v, cell, gen, [&](i32 x, i32 z) {
            return villageGroundFits(gen, x, z);
        });
    }
    const SliceSite& home = site(SliceRole::StartVillage);
    // Ось «вдоль дороги» в мировых координатах.
    const glm::ivec2 along = east ? glm::ivec2{ 1, 0 } : glm::ivec2{ 0, 1 };
    const glm::ivec3 start = home.exists ? home.center
                                         : glm::ivec3{ 64, 0, 64 };

    // ---- Соседняя деревня: в ячейке за стартовой, дорога прямая ----
    {
        const glm::ivec2 cell = cellOf(SliceRole::NextVillage, east);
        auto v = gridIn(cell, east, 24, 200, 24, 200, 16);
        orderByDistance(v, start.x + along.x * SUPER_CHUNK_BLOCKS,
                        start.z + along.y * SUPER_CHUNK_BLOCKS, seed, 0x51C2);
        site(SliceRole::NextVillage) = firstFit(v, cell, gen, [&](i32 x, i32 z) {
            return villageGroundFits(gen, x, z);
        });
    }

    // ---- Башня: у дороги, со стороны околицы, на самом высоком ----
    //
    // Ориентир — то, что видно. Поэтому из годных мест берётся самое
    // высокое, а ищется оно в полосе ячейки, обращённой к дороге: не
    // дальше ста блоков от её края, за которым стоят обе деревни.
    {
        const glm::ivec2 cell = cellOf(SliceRole::Watchtower, east);
        // Ячейка башни лежит перед ячейками деревень поперёк дороги
        // (z = −1 при дороге на восток), и её край к дороге — дальний
        // от угла: 256 − 100 … 256 − 24.
        auto v = gridIn(cell, east, 16, 224, SUPER_CHUNK_BLOCKS - 100,
                        SUPER_CHUNK_BLOCKS - 24, 12);
        orderByHash(v, seed, 0x51C3);
        SliceSite best;
        best.cell = cell;
        i32 bestH = -1;
        // Не в следе деревень: полуширина деревни 48, башни — 6, и ещё
        // десять блоков, чтобы башня не встала вплотную к крайнему дому.
        auto clearOf = [&](SliceRole r, i32 x, i32 z) {
            const SliceSite& vs = site(r);
            if (!vs.exists) return true;
            const i64 dx = x - vs.center.x, dz = z - vs.center.z;
            return dx * dx + dz * dz >= 64LL * 64LL;
        };
        for (const Candidate& k : v) {
            if (!clearOf(SliceRole::StartVillage, k.x, k.z) ||
                !clearOf(SliceRole::NextVillage, k.x, k.z)) continue;
            if (!watchtowerGroundFits(gen, k.x, k.z)) continue;
            const i32 h = gen.surfaceHeight(k.x, k.z);
            if (h <= bestH) continue;
            bestH = h;
            best.exists = true;
            best.center = { k.x, h, k.z };
        }
        site(SliceRole::Watchtower) = best;
    }

    // ---- Руина: под ней клад, к ней ведёт рассказ ----
    {
        const glm::ivec2 cell = cellOf(SliceRole::Ruin, east);
        auto v = gridIn(cell, east, 24, 216, 24, 216, 16);
        orderByHash(v, seed, 0x51C4);
        site(SliceRole::Ruin) = firstFit(v, cell, gen, [&](i32 x, i32 z) {
            return treasureGroundFits(gen.surfaceHeight(x, z)) &&
                   gen.surfaceHeight(x + 7, z) >= TerrainGenerator::SEA_LEVEL + 2 &&
                   gen.surfaceHeight(x - 7, z) >= TerrainGenerator::SEA_LEVEL + 2 &&
                   gen.surfaceHeight(x, z + 7) >= TerrainGenerator::SEA_LEVEL + 2 &&
                   gen.surfaceHeight(x, z - 7) >= TerrainGenerator::SEA_LEVEL + 2;
        });
    }

    // ---- Логово: целиком в своей ячейке, на суше ----
    //
    // Середина — не ближе 72 блоков к краю ячейки: радиус логова до 71,
    // и иначе оно накрыло бы соседнюю ячейку — деревню или руину.
    {
        const glm::ivec2 cell = cellOf(SliceRole::Lair, east);
        auto v = gridIn(cell, east, 72, 184, 72, 184, 16);
        orderByHash(v, seed, 0x51C5);
        site(SliceRole::Lair) = firstFit(v, cell, gen, [&](i32 x, i32 z) {
            return lairGroundFits(gen, x, z);
        });
    }

    // ---- Подземелье: за соседней деревней, вход — на суше ----
    //
    // Зал глубоко и рельефа не касается; на суше обязан быть вход —
    // колодец у дальнего конца коридора (dungeonEntrance).
    {
        const glm::ivec2 cell = cellOf(SliceRole::Dungeon, east);
        const u32 hs = cellSeed(cell, seed);
        auto v = gridIn(cell, east, 72, 184, 72, 184, 16);
        orderByHash(v, seed, 0x51C6);
        SliceSite s;
        s.cell = cell;
        for (const Candidate& k : v) {
            const glm::ivec3 hall{ k.x, 10 + (i32)(hs % 8u), k.z };
            const glm::ivec2 door = dungeonEntrance(hall, hs);
            if (!dungeonEntranceFits(gen, door.x, door.y)) continue;
            s.exists = true;
            s.center = hall;
            break;
        }
        site(SliceRole::Dungeon) = s;
    }
    return p;
}

SlicePlan computePlan(u64 seed) {
    const TerrainGenerator gen(seed);
    // Направление — от зерна; отражённое — только если в своём чего-то
    // нет, а там нашлось больше.
    const bool prefer = (feat_util::hashXZ(0, 0, seed ^ 0x51CEULL) & 1u) == 0u;
    SlicePlan a = planFor(seed, gen, prefer);
    if (a.complete()) return a;
    SlicePlan b = planFor(seed, gen, !prefer);
    return b.found() > a.found() ? b : a;
}

} // namespace

SliceRole SlicePlan::roleOf(i32 sx, i32 sz) const {
    for (u32 r = 0; r < (u32)SliceRole::Count; ++r)
        if (cellOf((SliceRole)r, east) == glm::ivec2{ sx, sz }) return (SliceRole)r;
    return SliceRole::Count;
}

const SlicePlan& slicePlan(u64 worldSeed) {
    // Память на поток: генератор чанков спрашивает срез из нескольких
    // потоков сразу, а раскладка — чистая функция зерна. Двух записей
    // хватает: миров в процессе обычно один, у проверок — два подряд.
    struct Memo {
        bool      valid = false;
        SlicePlan plan;
    };
    static thread_local Memo memo[2];
    static thread_local u32 next = 0;
    for (const Memo& m : memo)
        if (m.valid && m.plan.worldSeed == worldSeed) return m.plan;
    Memo& m = memo[next];
    next = (next + 1) % 2;
    m.plan = computePlan(worldSeed);
    m.valid = true;
    return m.plan;
}

SliceRole sliceRoleAt(i32 sx, i32 sz, u64 worldSeed) {
    if (!inSliceArea(sx, sz)) return SliceRole::Count;
    return slicePlan(worldSeed).roleOf(sx, sz);
}

} // namespace world
