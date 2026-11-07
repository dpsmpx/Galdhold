/**
 * @file slice.cpp
 * @brief Мир: срез у начала пути — что стоит вокруг стартовой деревни.
 */
// Генерация мира одинакова бит в бит на любой платформе (DECISIONS Р2):
// строгая плавающая точка — до всех включений (core/det_math.h).
#include "../core/det_math.h"
STRICT_FP_BEGIN
#include "slice.h"
#include "earthworks.h"
#include "features.h"
#include "terrain.h"
#include <algorithm>
#include <cstdlib>
#include <mutex>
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

const char* sliceDirName(SliceDir d) {
    switch (d) {
        case SliceDir::East:  return "восток";
        case SliceDir::South: return "юг";
        case SliceDir::West:  return "запад";
        case SliceDir::North: return "север";
        default:              return "?";
    }
}

glm::ivec2 sliceDirStep(SliceDir d) {
    switch (d) {
        case SliceDir::East:  return {  1,  0 };
        case SliceDir::South: return {  0,  1 };
        case SliceDir::West:  return { -1,  0 };
        case SliceDir::North: return {  0, -1 };
        default:              return {  1,  0 };
    }
}

bool SlicePlan::complete() const { return found() == (u32)SliceRole::Count; }

u32 SlicePlan::found() const {
    u32 n = 0;
    for (const SliceSite& s : sites) n += s.exists ? 1u : 0u;
    return n;
}

namespace {

/// Оси раскладки: a — шаг вдоль дороги, p — поперёк, в сторону руины
/// и логова. Поперёк — всегда к +X или +Z: ячейки −1 вокруг начала
/// координат — околица, где ищется точка появления, и руине с
/// логовом там не место. Башня — по другую сторону дороги.
struct Axes {
    glm::ivec2 a{ 1, 0 }, p{ 0, 1 };
    bool alongX = true;
};

Axes axesOf(SliceDir d) {
    Axes x;
    x.a = sliceDirStep(d);
    x.alongX = x.a.x != 0;
    x.p = x.alongX ? glm::ivec2{ 0, 1 } : glm::ivec2{ 1, 0 };
    return x;
}

/// Основная ячейка роли.
glm::ivec2 primaryCell(SliceRole r, const Axes& x) {
    const glm::ivec2 a = x.a, p = x.p;
    switch (r) {
        case SliceRole::NextVillage: return a;
        case SliceRole::Watchtower:  return a - p;   // у дороги, напротив руины
        case SliceRole::Ruin:        return p;       // у стартовой деревни
        case SliceRole::Lair:        return a + p;
        case SliceRole::Dungeon:     return 2 * a;   // за соседней деревней
        default:                     return { 0, 0 };
    }
}

/// Околица — четыре ячейки, что сходятся углами в начале координат:
/// там ищется точка появления (features.cpp, isHomeCell).
bool homeCell(glm::ivec2 c) { return (c.x == 0 || c.x == -1) && (c.y == 0 || c.y == -1); }

constexpr u32 MAX_CELLS = 26;

/// Ячейки роли по порядку: основная, затем запасные.
///
/// Деревням запасных нет: дорога между ними прямая, и перебирается
/// её направление целиком (computePlan). Башне — одна, у подземелья:
/// башня ищет место в полосе ячейки, обращённой к дороге, и полоса
/// есть только у ячеек вдоль неё. Руине, логову и подземелью —
/// ближайшие к основной свободные ячейки среза: не в околице, не
/// основные для других ролей и не дальше двух ячеек от стартовой
/// деревни (по сумме — трёх, иначе срез расползается за восемьсот
/// блоков). Ближайшие — потому что суша у начала бывает с одной
/// стороны: в мире, где за стартовой деревней море, руина встаёт по
/// другую руку, а не пропадает.
u32 cellsOf(SliceRole r, const Axes& x, glm::ivec2 out[MAX_CELLS]) {
    const glm::ivec2 a = x.a, p = x.p;
    u32 n = 0;
    out[n++] = primaryCell(r, x);
    if (r == SliceRole::StartVillage || r == SliceRole::NextVillage) return n;
    if (r == SliceRole::Watchtower) {
        out[n++] = 2 * a - p;
        return n;
    }
    struct Near { glm::ivec2 c; i32 d2; };
    Near near[25];
    u32 m = 0;
    for (i32 z = -2; z <= 2; ++z)
        for (i32 xx = -2; xx <= 2; ++xx) {
            const glm::ivec2 c{ xx, z };
            if (homeCell(c) || std::abs(xx) + std::abs(z) > 3) continue;
            bool primary = false;
            for (u32 q = 0; q < (u32)SliceRole::Count; ++q)
                primary |= primaryCell((SliceRole)q, x) == c;
            if (primary) continue;
            const glm::ivec2 d = c - out[0];
            near[m++] = { c, d.x * d.x + d.y * d.y };
        }
    std::stable_sort(near, near + m, [](const Near& l, const Near& r2) { return l.d2 < r2.d2; });
    for (u32 i = 0; i < m && n < MAX_CELLS; ++i) out[n++] = near[i].c;
    return n;
}

/// Кандидат: точка ячейки в мировых координатах и его очередь.
struct Candidate {
    i32 x = 0, z = 0;
    i64 order = 0;
};

/// Узлы сетки шагом step в квадрате [lo, hi] от угла ячейки — по
/// осям «вдоль дороги» и «поперёк». Ось вдоль дороги — X при дороге
/// на восток и запад и Z при дороге на юг и север: так раскладка
/// поворачивается целиком.
std::vector<Candidate> gridIn(glm::ivec2 cell, bool alongX, i32 alongLo, i32 alongHi,
                              i32 acrossLo, i32 acrossHi, i32 step) {
    std::vector<Candidate> out;
    const i32 bx = cell.x * SUPER_CHUNK_BLOCKS, bz = cell.y * SUPER_CHUNK_BLOCKS;
    for (i32 a = alongLo; a <= alongHi; a += step)
        for (i32 c = acrossLo; c <= acrossHi; c += step) {
            Candidate k;
            k.x = bx + (alongX ? a : c);
            k.z = bz + (alongX ? c : a);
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
        s.center = { k.x, gen.naturalSurfaceHeight(k.x, k.z), k.z };
        return s;
    }
    return s;
}

/// Деревня среза — на высоте своей площадки (earthworks.h): внутри
/// следа земля ровно на ней, и колодец там же, где его ставит
/// villageAt.
SliceSite onPad(SliceSite s, const TerrainGenerator& gen) {
    if (s.exists) s.center.y = villagePadFit(gen, s.center.x, s.center.z, 0).level;
    return s;
}

/// Логово стоит на суше: середина и шесть из восьми точек на полпути
/// к краю. Иначе половина логова в воде, и звери стоят в озере.
bool lairGroundFits(const TerrainGenerator& gen, i32 x, i32 z) {
    const i32 dry = TerrainGenerator::SEA_LEVEL + 2;
    if (gen.naturalSurfaceHeight(x, z) < dry) return false;
    static const i32 P[8][2] = { { 24, 0 }, { -24, 0 }, { 0, 24 }, { 0, -24 },
                                 { 17, 17 }, { 17, -17 }, { -17, 17 }, { -17, -17 } };
    i32 wet = 0;
    for (const auto& p : P) wet += gen.naturalSurfaceHeight(x + p[0], z + p[1]) < dry ? 1 : 0;
    return wet <= 2;
}

/// Хэш ячейки — тот же, что даёт ей сетка построек (features.cpp,
/// layoutFor): от него у подземелья глубина, направление коридора и
/// вход, и срез обязан спрашивать про ТОТ вход, который будет вырезан.
u32 cellSeed(glm::ivec2 cell, u64 worldSeed) {
    return feat_util::hashXZ(cell.x, cell.y, worldSeed ^ 0x517);
}

/// Место роли в одной ячейке.
SliceSite siteIn(SliceRole r, glm::ivec2 cell, const Axes& x, const SlicePlan& p,
                 const TerrainGenerator& gen, u64 seed) {
    auto placed = [&](SliceRole q) -> const SliceSite& { return p.sites[(u32)q]; };
    switch (r) {
        // ---- Стартовая деревня: как можно ближе к месту появления ----
        //
        // Перебор точки появления идёт вокруг начала координат, и
        // деревня должна быть видна с первых шагов. Прежде её место
        // бралось из [32, 95] по каждой оси — здесь те же края и чуть
        // дальше, ближние первыми.
        case SliceRole::StartVillage: {
            auto v = gridIn(cell, x.alongX, 32, 128, 32, 128, 16);
            orderByDistance(v, 0, 0, seed, 0x51C1);
            const auto fits = [&](i32 cx, i32 cz) { return villageGroundFits(gen, cx, cz); };
            SliceSite s = firstFit(v, cell, gen, fits);
            // Ближние места все у воды, на круче или у русла (ядро
            // деревни — не на нём, VILLAGE_CORE) — дальше по ячейке,
            // ближние первыми. Миры, где место нашлось, — те же.
            if (!s.exists) {
                auto w = gridIn(cell, x.alongX, 16, 224, 16, 224, 16);
                orderByDistance(w, 0, 0, seed, 0x51C1);
                s = firstFit(w, cell, gen, fits);
            }
            return onPad(s, gen);
        }

        // ---- Соседняя деревня: в ячейке за стартовой, дорога прямая ----
        case SliceRole::NextVillage: {
            const SliceSite& home = placed(SliceRole::StartVillage);
            const glm::ivec3 start = home.exists ? home.center : glm::ivec3{ 64, 0, 64 };
            auto v = gridIn(cell, x.alongX, 24, 200, 24, 200, 16);
            orderByDistance(v, start.x + x.a.x * SUPER_CHUNK_BLOCKS,
                            start.z + x.a.y * SUPER_CHUNK_BLOCKS, seed, 0x51C2);
            return onPad(firstFit(v, cell, gen, [&](i32 cx, i32 cz) {
                return villageGroundFits(gen, cx, cz);
            }), gen);
        }

        // ---- Башня: у дороги, на самом высоком ----
        //
        // Ориентир — то, что видно. Поэтому из годных мест берётся самое
        // высокое, а ищется оно в полосе ячейки, обращённой к дороге: не
        // дальше ста блоков от её края, за которым стоят деревни. Ячейка
        // башни — по отрицательную сторону дороги (поперёк −1), и её
        // край к дороге — дальний от угла: 256 − 100 … 256 − 24.
        case SliceRole::Watchtower: {
            auto v = gridIn(cell, x.alongX, 16, 224, SUPER_CHUNK_BLOCKS - 100,
                            SUPER_CHUNK_BLOCKS - 24, 12);
            orderByHash(v, seed, 0x51C3);
            SliceSite best;
            best.cell = cell;
            i32 bestH = -1;
            // Не у деревень: вне их площадки и пояса перехода
            // (earthworks.h) — ориентир стоит на природной земле, по
            // которой его и выбирают, а не на склоне, правленом под
            // деревню.
            auto clearOf = [&](SliceRole q, i32 cx, i32 cz) {
                const SliceSite& vs = placed(q);
                if (!vs.exists) return true;
                return std::max(std::abs(cx - vs.center.x), std::abs(cz - vs.center.z)) >=
                       PAD_REACH + SITE_PAD_HALF;
            };
            for (const Candidate& k : v) {
                if (!clearOf(SliceRole::StartVillage, k.x, k.z) ||
                    !clearOf(SliceRole::NextVillage, k.x, k.z)) continue;
                if (!watchtowerGroundFits(gen, k.x, k.z)) continue;
                const i32 h = gen.naturalSurfaceHeight(k.x, k.z);
                if (h <= bestH) continue;
                bestH = h;
                best.exists = true;
                best.center = { k.x, h, k.z };
            }
            return best;
        }

        // ---- Руина: под ней клад, к ней ведёт рассказ ----
        case SliceRole::Ruin: {
            auto v = gridIn(cell, x.alongX, 24, 216, 24, 216, 16);
            orderByHash(v, seed, 0x51C4);
            // Правило руины — то же, что у руины вне среза (ruinGroundFits),
            // и под ней обязан встать клад.
            return firstFit(v, cell, gen, [&](i32 cx, i32 cz) {
                return treasureGroundFits(gen.naturalSurfaceHeight(cx, cz)) && ruinGroundFits(gen, cx, cz);
            });
        }

        // ---- Логово: целиком в своей ячейке, на суше ----
        //
        // Середина — не ближе 72 блоков к краю ячейки: радиус логова до
        // 71, и иначе оно накрыло бы соседнюю ячейку — деревню или руину.
        case SliceRole::Lair: {
            auto v = gridIn(cell, x.alongX, 72, 184, 72, 184, 16);
            orderByHash(v, seed, 0x51C5);
            return firstFit(v, cell, gen, [&](i32 cx, i32 cz) {
                return lairGroundFits(gen, cx, cz);
            });
        }

        // ---- Подземелье: за соседней деревней, вход — на суше ----
        //
        // Зал глубоко и рельефа не касается; на суше обязан быть вход —
        // колодец у дальнего конца коридора (dungeonEntrance).
        case SliceRole::Dungeon: {
            const u32 hs = cellSeed(cell, seed);
            auto v = gridIn(cell, x.alongX, 72, 184, 72, 184, 16);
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
            return s;
        }
        default:
            return {};
    }
}

SlicePlan planFor(u64 seed, const TerrainGenerator& gen, SliceDir dir) {
    SlicePlan p;
    p.worldSeed = seed;
    p.dir = dir;
    const Axes x = axesOf(dir);

    // Занятые ячейки: запасная ячейка одной роли может оказаться
    // запасной и у другой, а стоять в ячейке может только одно.
    glm::ivec2 taken[(u32)SliceRole::Count];
    u32 takenN = 0;
    auto isTaken = [&](glm::ivec2 c) {
        for (u32 i = 0; i < takenN; ++i) if (taken[i] == c) return true;
        return false;
    };
    // Основные ячейки всех ролей заняты сразу: запасная не отбирает
    // чужую основную, даже если та роль ещё не искала место.
    auto isPrimary = [&](glm::ivec2 c, u32 self) {
        for (u32 r = 0; r < (u32)SliceRole::Count; ++r)
            if (r != self && primaryCell((SliceRole)r, x) == c) return true;
        return false;
    };

    // Порядок — тот, в котором роли опираются друг на друга: башня
    // сторонится деревень, руина и логово ищутся после башни.
    for (u32 r = 0; r < (u32)SliceRole::Count; ++r) {
        glm::ivec2 cells[MAX_CELLS];
        const u32 n = cellsOf((SliceRole)r, x, cells);
        SliceSite s;
        s.cell = cells[0];
        for (u32 i = 0; i < n && !s.exists; ++i) {
            if (isTaken(cells[i]) || (i > 0 && isPrimary(cells[i], r))) continue;
            s = siteIn((SliceRole)r, cells[i], x, p, gen, seed);
        }
        if (!s.exists) s.cell = cells[0];   // ячейка роли остаётся пустой
        p.sites[r] = s;
        taken[takenN++] = s.cell;
    }
    return p;
}

SlicePlan computePlan(u64 seed) {
    const TerrainGenerator gen(seed);
    // Направление — от зерна; другие — только если в своём чего-то нет,
    // и берётся то, где нашлось больше.
    const u32 first = feat_util::hashXZ(0, 0, seed ^ 0x51CEULL) & 3u;
    SlicePlan best;
    for (u32 k = 0; k < (u32)SliceDir::Count; ++k) {
        const SliceDir d = (SliceDir)((first + k) & 3u);
        SlicePlan p = planFor(seed, gen, d);
        if (p.complete()) return p;
        if (k == 0 || p.found() > best.found()) best = p;
    }
    return best;
}

} // namespace

SliceRole SlicePlan::roleOf(i32 sx, i32 sz) const {
    for (u32 r = 0; r < (u32)SliceRole::Count; ++r)
        if (sites[r].cell == glm::ivec2{ sx, sz }) return (SliceRole)r;
    return SliceRole::Count;
}

namespace {

/// Раскладка — одна на процесс. Считает её первый спросивший поток, под
/// замком, а остальные ждут его ответа: прежде каждый рабочий поток и
/// главный считали её сами — четыре раза по 340 мс на хосте при
/// создании мира, почти всё — постройка гидрологии своего рельефа
/// (`tools/bench`, «раскладка среза»). Ответ тот же: раскладка —
/// чистая функция зерна. Четыре записи — миры процесса и проверок.
SlicePlan sharedPlan(u64 worldSeed) {
    static std::mutex mu;
    static SlicePlan plans[4];
    static bool      valid[4] = {};
    static u32       next = 0;
    const std::lock_guard<std::mutex> lock(mu);
    for (u32 i = 0; i < 4; ++i)
        if (valid[i] && plans[i].worldSeed == worldSeed) return plans[i];
    const SlicePlan p = computePlan(worldSeed);
    plans[next] = p;
    valid[next] = true;
    next = (next + 1) % 4;
    return p;
}

} // namespace

const SlicePlan& slicePlan(u64 worldSeed) {
    // Память на поток — без замка: генератор чанков спрашивает срез на
    // каждом чанке из нескольких потоков сразу. Двух записей хватает:
    // миров в процессе обычно один, у проверок — два подряд. Промах —
    // к общей раскладке процесса (sharedPlan).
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
    m.plan = sharedPlan(worldSeed);
    m.valid = true;
    return m.plan;
}

SliceRole sliceRoleAt(i32 sx, i32 sz, u64 worldSeed) {
    if (!inSliceArea(sx, sz)) return SliceRole::Count;
    return slicePlan(worldSeed).roleOf(sx, sz);
}

} // namespace world
