/**
 * @file dungeon.cpp
 * @brief Мир: подземелье под землёй — раскладка по зерну и её блоки
 *        (ROADMAP 3.2.10).
 */
// Генерация мира одинакова бит в бит на любой платформе (DECISIONS Р2):
// строгая плавающая точка — до всех включений (core/det_math.h). Сама
// раскладка — в целых числах.
#include "../core/det_math.h"
STRICT_FP_BEGIN
#include "dungeon.h"
#include "block_types.h"
#include "building_plan.h"
#include "features.h"
#include <algorithm>
#include <cstdlib>

namespace world {

namespace {

/// Бросок раскладки: 0..n−1 по зерну подземелья и номеру броска.
/// Свой хэш, а не общий генератор: раскладка — функция зерна, и
/// порядок вопросов к ней ответов не меняет.
u32 roll(u32 seed, u32 what, u32 n) {
    if (n == 0) return 0;
    u64 h = ((u64)seed << 32) ^ ((u64)what * 0x9E3779B97F4A7C15ull);
    h ^= h >> 30; h *= 0xBF58476D1CE4E5B9ull;
    h ^= h >> 27; h *= 0x94D049BB133111EBull;
    h ^= h >> 31;
    return (u32)(h % n);
}

i32 isqrt(i64 v) {
    if (v <= 0) return 0;
    i64 r = 0;
    while ((r + 1) * (r + 1) <= v) ++r;
    return (i32)r;
}

i32 sgn(i32 v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }

/// След постройки на плане — со стенами, границы включительно.
struct Rect {
    i32 x0, z0, x1, z1;
};

Rect wallsOf(const DungeonRoom& r) {
    return { r.c.x - r.hx - 1, r.c.y - r.hz - 1, r.c.x + r.hx + 1, r.c.y + r.hz + 1 };
}

bool apart(const Rect& a, const Rect& b, i32 gap) {
    return a.x1 + gap < b.x0 || b.x1 + gap < a.x0 || a.z1 + gap < b.z0 || b.z1 + gap < a.z0;
}

/// Пол и высота комнаты по назначению. Склеп и обвал — длинные,
/// темница — квадрат под клетки, святилище — выше прочих.
struct UseShape {
    i32 hx, hz, height;
};
constexpr UseShape SHAPE[(u32)DungeonRoomUse::Count] = {
    { 4, 3, 5 },   // склеп
    { 3, 3, 5 },   // караульня
    { 4, 4, 5 },   // темница
    { 3, 3, 5 },   // кладовая
    { 3, 4, 6 },   // святилище
    { 4, 3, 5 },   // обвал
    { 2, 2, 4 },   // тупик ветви
};

constexpr i32 HALL_WALL = DUNGEON_HALL_HALF + 1;   ///< стена зала от середины
constexpr i32 PAD_WALL  = 4;                       ///< площадка колодца: dungeon::WALL_R

void addPath(DungeonLayout& L, glm::ivec2 a, glm::ivec2 b) {
    if (a == b || L.pathCount >= DUNGEON_PATHS_MAX) return;
    L.paths[L.pathCount++] = { a, b };
}

/// Ход от P к Q с изломом в `corner`; возвращает, откуда в Q входят —
/// шаг от середины Q к началу последнего отрезка.
glm::ivec2 link(DungeonLayout& L, glm::ivec2 p, glm::ivec2 corner, glm::ivec2 q) {
    addPath(L, p, corner);
    addPath(L, corner, q);
    const glm::ivec2 from = corner == q ? p : corner;
    return { sgn(from.x - q.x), sgn(from.y - q.y) };
}

/// Длина последнего отрезка, входящего в Q (от излома или от P).
i32 lastLeg(glm::ivec2 p, glm::ivec2 corner, glm::ivec2 q) {
    const glm::ivec2 from = corner == q ? p : corner;
    return std::abs(from.x - q.x) + std::abs(from.y - q.y);
}

/// Полуширина комнаты вдоль шага `dir` (по оси).
i32 halfAlong(const DungeonRoom& r, glm::ivec2 dir) { return dir.x != 0 ? r.hx : r.hz; }

bool inRect(i32 x, i32 z, i32 x0, i32 z0, i32 x1, i32 z1) {
    return x >= x0 && x <= x1 && z >= z0 && z <= z1;
}

/// Клетка — на полосе хода: в три клетки шириной вдоль какого-нибудь
/// отрезка. Мебели здесь не место: по ней ходят.
bool onStripe(const DungeonLayout& L, i32 x, i32 z) {
    for (u32 i = 0; i < L.pathCount; ++i) {
        const DungeonPath& q = L.paths[i];
        const i32 x0 = std::min(q.a.x, q.b.x), x1 = std::max(q.a.x, q.b.x);
        const i32 z0 = std::min(q.a.y, q.b.y), z1 = std::max(q.a.y, q.b.y);
        if (inRect(x, z, x0 - (x0 == x1 ? 1 : 0), z0 - (z0 == z1 ? 1 : 0),
                   x1 + (x0 == x1 ? 1 : 0), z1 + (z0 == z1 ? 1 : 0)))
            return true;
    }
    return false;
}

/// Клетка — на оси какого-нибудь отрезка хода: по ней идут, и ни
/// лавы, ни щебня на ней нет. Ход, прошедший через комнату не по её
/// середине (излом у стены), иначе шёл бы вдоль канавы или сквозь
/// горку обвала.
bool onAxis(const DungeonLayout& L, i32 x, i32 z) {
    for (u32 i = 0; i < L.pathCount; ++i) {
        const DungeonPath& q = L.paths[i];
        if (inRect(x, z, std::min(q.a.x, q.b.x), std::min(q.a.y, q.b.y),
                   std::max(q.a.x, q.b.x), std::max(q.a.y, q.b.y)))
            return true;
    }
    return false;
}

/// Клетка пола — канава лавы комнаты.
bool lavaFloor(const DungeonLayout& L, i32 x, i32 z) {
    if (onAxis(L, x, z)) return false;
    for (u32 i = 0; i < L.roomCount; ++i) {
        const DungeonRoom& r = L.rooms[i];
        if (!r.lava) continue;
        const glm::ivec2 d{ x - r.c.x, z - r.c.y };
        const i32 t = d.x * r.in.x + d.y * r.in.y;
        const i32 s = r.in.x != 0 ? d.y : d.x;
        if ((t == 2 || t == 3) && s != 0 && std::abs(s) <= (r.in.x != 0 ? r.hz : r.hx))
            return true;
    }
    return false;
}

} // namespace

u32 dungeonHallTrench(const DungeonLayout& L, glm::ivec2 out[DUNGEON_TRENCH_CELLS]) {
    u32 n = 0;
    for (i32 s : { -1, 1 })
        for (i32 t = -DUNGEON_HALL_HALF + 1; t <= DUNGEON_HALL_HALF - 1; ++t)
            out[n++] = L.gateAlongX ? glm::ivec2{ L.hall.x + t, L.hall.y + s * DUNGEON_HALL_HALF }
                                    : glm::ivec2{ L.hall.x + s * DUNGEON_HALL_HALF, L.hall.y + t };
    return n;
}

const char* dungeonRoomUseName(DungeonRoomUse u) {
    switch (u) {
        case DungeonRoomUse::Crypt:     return "crypt";
        case DungeonRoomUse::Guard:     return "guard room";
        case DungeonRoomUse::Prison:    return "prison";
        case DungeonRoomUse::Storage:   return "storage";
        case DungeonRoomUse::Shrine:    return "shrine";
        case DungeonRoomUse::Collapsed: return "collapsed";
        case DungeonRoomUse::Cache:     return "cache";
        default:                        return "?";
    }
}

DungeonLayout dungeonLayout(i32 cx, i32 cz, u32 seed) {
    DungeonLayout L;
    L.floorY = dungeonFloorY(seed);
    L.hall = { cx, cz };
    L.entrance = dungeonEntrance({ cx, L.floorY, cz }, seed);

    const glm::ivec2 H = L.hall, E = L.entrance;
    const glm::ivec2 D = E - H;
    const i32 dist = std::max(1, isqrt((i64)D.x * D.x + (i64)D.y * D.y));
    const bool xMajor = std::abs(D.x) >= std::abs(D.y);
    // Комнаты отходят от прямой зал — колодец поперёк главной оси хода.
    const glm::ivec2 perp = xMajor ? glm::ivec2{ 0, 1 } : glm::ivec2{ 1, 0 };

    // ---- Назначения: перестановка по зерну, все разные ----
    DungeonRoomUse order[6] = { DungeonRoomUse::Crypt, DungeonRoomUse::Guard,
                                DungeonRoomUse::Prison, DungeonRoomUse::Storage,
                                DungeonRoomUse::Shrine, DungeonRoomUse::Collapsed };
    for (u32 i = 5; i > 0; --i) std::swap(order[i], order[roll(seed, 10 + i, i + 1)]);

    // ---- Комнаты на ходу: от зала к колодцу ----
    const Rect hallRect{ H.x - HALL_WALL, H.y - HALL_WALL, H.x + HALL_WALL, H.y + HALL_WALL };
    const Rect padRect{ E.x - PAD_WALL, E.y - PAD_WALL, E.x + PAD_WALL, E.y + PAD_WALL };
    const u32 want = dist >= 50 ? 3u : 2u;
    const i32 from = 17, to = dist - 12;
    const i32 side = roll(seed, 1, 2) ? 1 : -1;
    u32 mainRooms = 0;
    for (u32 k = 0; k < want; ++k) {
        DungeonRoom r;
        r.use = order[k];
        const UseShape& sh = SHAPE[(u32)r.use];
        r.hx = sh.hx; r.hz = sh.hz; r.height = sh.height;
        if (roll(seed, 20 + k, 2)) std::swap(r.hx, r.hz);
        // Отходит от прямой хода по очереди в одну и в другую сторону;
        // не встала — пробует другую сторону и прямую, сдвигаясь к
        // колодцу.
        const i32 off = side * ((k % 2) ? -1 : 1) * (3 + (i32)roll(seed, 30 + k, 4));
        const i32 start = want == 1 ? from : from + (to - from) * (i32)k / (i32)(want - 1);
        // Не встала и так — ужимается до 7 × 7 и пробует с бо́льшим
        // отступом: короткому подземелью по диагонали иначе хватало бы
        // места на одну комнату.
        bool placed = false;
        for (u32 tryShape = 0; tryShape < 2 && !placed; ++tryShape) {
            if (tryShape == 1) { r.hx = std::min(r.hx, 3); r.hz = std::min(r.hz, 3); }
            const i32 far = off + (off > 0 ? 5 : -5);
            for (i32 o : { off, -off, far, -far, 0 })
                for (i32 a = start; a <= to && !placed; a += 2) {
                    r.c = { H.x + (D.x * a + sgn(D.x) * dist / 2) / dist + perp.x * o,
                            H.y + (D.y * a + sgn(D.y) * dist / 2) / dist + perp.y * o };
                    const Rect w = wallsOf(r);
                    bool ok = apart(w, hallRect, 2) && apart(w, padRect, 2);
                    for (u32 j = 0; j < L.roomCount && ok; ++j) ok = apart(w, wallsOf(L.rooms[j]), 2);
                    placed = ok;
                }
        }
        if (!placed) continue;
        L.rooms[L.roomCount++] = r;
        ++mainRooms;
    }

    // ---- Ход: от колодца через комнаты к залу ----
    //
    // Строится от колодца: «откуда входят» в комнату — сторона колодца,
    // с неё и приходит игрок (мост через лаву, ловушка перед проёмом).
    glm::ivec2 prev = E;
    for (i32 k = (i32)mainRooms - 1; k >= 0; --k) {
        DungeonRoom& r = L.rooms[k];
        const glm::ivec2 corner = roll(seed, 40 + (u32)k, 2) ? glm::ivec2{ r.c.x, prev.y }
                                                              : glm::ivec2{ prev.x, r.c.y };
        r.in = link(L, prev, corner, r.c);
        const i32 halfIn = halfAlong(r, r.in);
        if (lastLeg(prev, corner, r.c) >= halfIn + 4 && L.trapCount < DUNGEON_TRAPS_MAX)
            L.traps[L.trapCount++] = { r.c.x + r.in.x * (halfIn + 3), L.floorY,
                                       r.c.y + r.in.y * (halfIn + 3) };
        prev = r.c;
    }
    // В зал — последним отрезком по большей оси: он выходит из зала
    // посреди стены, там и ворота.
    {
        const glm::ivec2 d = prev - H;
        L.gateAlongX = std::abs(d.x) >= std::abs(d.y);
        L.gateSide = L.gateAlongX ? (d.x >= 0 ? 1 : -1) : (d.y >= 0 ? 1 : -1);
        const glm::ivec2 corner = L.gateAlongX ? glm::ivec2{ prev.x, H.y } : glm::ivec2{ H.x, prev.y };
        const glm::ivec2 in = link(L, prev, corner, H);
        if (L.trapCount < DUNGEON_TRAPS_MAX && lastLeg(prev, corner, H) >= HALL_WALL + 4)
            L.traps[L.trapCount++] = { H.x + in.x * (HALL_WALL + 3), L.floorY,
                                       H.y + in.y * (HALL_WALL + 3) };
    }

    // ---- Колонны зала: по углам, одна бывает обрушена ----
    {
        constexpr i32 O[4][2] = { { 3, 3 }, { -4, 3 }, { 3, -4 }, { -4, -4 } };
        const bool fallen = roll(seed, 70, 10) < 4;
        const u32 gone = fallen ? roll(seed, 71, 4) : 4u;
        for (u32 i = 0; i < 4; ++i) {
            const glm::ivec2 at{ H.x + O[i][0], H.y + O[i][1] };
            if (i == gone) {
                L.rubble = true;
                L.rubbleAt = at;
                continue;
            }
            L.pillars[L.pillarCount++] = at;
        }
    }

    // ---- Лава поперёк хода в одной комнате ----
    //
    // Не в каждом подземелье: в трёх из четырёх — тогда мост через неё
    // запоминается, а не становится обязательной частью каждого хода.
    if (mainRooms > 0 && roll(seed, 61, 4) != 0) {
        u32 k = roll(seed, 60, mainRooms);
        if (L.rooms[k].use == DungeonRoomUse::Prison) k = (k + 1) % mainRooms;
        if (L.rooms[k].use != DungeonRoomUse::Prison && halfAlong(L.rooms[k], L.rooms[k].in) >= 3)
            L.rooms[k].lava = true;
    }

    // ---- Ветви: тупик с тайником в стороне от хода ----
    const u32 branches = mainRooms == 0 ? 0u : 1u + roll(seed, 50, 2);
    for (u32 b = 0; b < branches && L.roomCount < DUNGEON_ROOMS_MAX; ++b) {
        const u32 hostAt = (roll(seed, 51, mainRooms) + b) % mainRooms;
        const DungeonRoom host = L.rooms[hostAt];
        // Наружу от прямой хода: туда, куда комната уже отошла (комнаты
        // отходят по очереди в одну и в другую сторону).
        const i32 out = ((hostAt % 2) ? -side : side);
        const glm::ivec2 dir{ perp.x * out, perp.y * out };
        DungeonRoom c;
        c.use = DungeonRoomUse::Cache;
        c.hx = SHAPE[(u32)c.use].hx; c.hz = SHAPE[(u32)c.use].hz;
        c.height = SHAPE[(u32)c.use].height;
        const i32 reach = halfAlong(host, dir) + 10;
        c.c = host.c + dir * reach;
        c.in = -dir;
        const Rect w = wallsOf(c);
        bool ok = apart(w, hallRect, 2) && apart(w, padRect, 2);
        for (u32 j = 0; j < L.roomCount && ok; ++j) ok = apart(w, wallsOf(L.rooms[j]), 2);
        if (!ok) continue;
        L.rooms[L.roomCount++] = c;
        addPath(L, host.c, c.c);
        if (L.trapCount < DUNGEON_TRAPS_MAX) {
            const glm::ivec2 t = host.c + dir * (halfAlong(host, dir) + 4);
            L.traps[L.trapCount++] = { t.x, L.floorY, t.y };
        }
        if (L.cacheCount < DUNGEON_CACHES_MAX) L.caches[L.cacheCount++] = { c.c.x, L.floorY, c.c.y };
    }
    return L;
}

bool dungeonHollow(const DungeonLayout& L, i32 x, i32 y, i32 z) {
    const i32 y0 = L.floorY;
    if (y < y0) return false;
    // Зал, кроме колонн.
    if (y < y0 + DUNGEON_HALL_HEIGHT &&
        inRect(x, z, L.hall.x - DUNGEON_HALL_HALF, L.hall.y - DUNGEON_HALL_HALF,
               L.hall.x + DUNGEON_HALL_HALF, L.hall.y + DUNGEON_HALL_HALF)) {
        for (u32 i = 0; i < L.pillarCount; ++i)
            if (inRect(x, z, L.pillars[i].x, L.pillars[i].y, L.pillars[i].x + 1, L.pillars[i].y + 1))
                return false;
        return true;
    }
    for (u32 i = 0; i < L.roomCount; ++i) {
        const DungeonRoom& r = L.rooms[i];
        if (y < y0 + r.height && inRect(x, z, r.c.x - r.hx, r.c.y - r.hz, r.c.x + r.hx, r.c.y + r.hz))
            return true;
    }
    if (y < y0 + DUNGEON_PATH_HEIGHT)
        for (u32 i = 0; i < L.pathCount; ++i) {
            const DungeonPath& p = L.paths[i];
            const i32 x0 = std::min(p.a.x, p.b.x), x1 = std::max(p.a.x, p.b.x);
            const i32 z0 = std::min(p.a.y, p.b.y), z1 = std::max(p.a.y, p.b.y);
            if (inRect(x, z, x0 - (x0 == x1 ? 1 : 0), z0 - (z0 == z1 ? 1 : 0),
                       x1 + (x0 == x1 ? 1 : 0), z1 + (z0 == z1 ? 1 : 0)))
                return true;
        }
    return false;
}

void dungeonBlocks(BuildingPlan& p, const DungeonLayout& L, u32 seed) {
    const i32 y0 = L.floorY;
    const glm::ivec2 H = L.hall;
    const u32 salt = seed ^ 0xD0C5u;
    // Кладка: тёмная, в каждой седьмой клетке — мох; пол — со щебнем.
    auto wall = [&](glm::ivec3 lo, glm::ivec3 hi) {
        p.masonry(lo, hi, DUNGEON_BRICK, MOSSY_BRICK, 15, salt);
    };
    auto floor = [&](glm::ivec3 lo, glm::ivec3 hi) {
        p.masonry(lo, hi, DUNGEON_BRICK, GRAVEL, 10, salt ^ 0x5EEDu);
    };
    auto pathRect = [](const DungeonPath& q, i32 grow, i32& x0, i32& z0, i32& x1, i32& z1) {
        x0 = std::min(q.a.x, q.b.x) - grow; x1 = std::max(q.a.x, q.b.x) + grow;
        z0 = std::min(q.a.y, q.b.y) - grow; z1 = std::max(q.a.y, q.b.y) + grow;
    };

    // ---- 1. Оболочки: всё сплошь кладкой — потом вырезается ----
    //
    // Сперва оболочки всех частей, потом пустоты: стена поздней комнаты
    // иначе перекрывала бы уже прорезанный ход — так прежнее
    // подземелье и было цепочкой замурованных отрезков.
    wall({ H.x - HALL_WALL, y0 - 1, H.y - HALL_WALL },
         { H.x + HALL_WALL, y0 + DUNGEON_HALL_HEIGHT, H.y + HALL_WALL });
    for (u32 i = 0; i < L.roomCount; ++i) {
        const DungeonRoom& r = L.rooms[i];
        wall({ r.c.x - r.hx - 1, y0 - 1, r.c.y - r.hz - 1 },
             { r.c.x + r.hx + 1, y0 + r.height, r.c.y + r.hz + 1 });
    }
    for (u32 i = 0; i < L.pathCount; ++i) {
        i32 x0, z0, x1, z1;
        pathRect(L.paths[i], 2, x0, z0, x1, z1);
        wall({ x0, y0 - 1, z0 }, { x1, y0 + DUNGEON_PATH_HEIGHT, z1 });
    }

    // ---- 2. Пустоты и полы ----
    p.fill({ H.x - DUNGEON_HALL_HALF, y0, H.y - DUNGEON_HALL_HALF },
           { H.x + DUNGEON_HALL_HALF, y0 + DUNGEON_HALL_HEIGHT - 1, H.y + DUNGEON_HALL_HALF }, AIR);
    floor({ H.x - DUNGEON_HALL_HALF, y0 - 1, H.y - DUNGEON_HALL_HALF },
          { H.x + DUNGEON_HALL_HALF, y0 - 1, H.y + DUNGEON_HALL_HALF });
    for (u32 i = 0; i < L.roomCount; ++i) {
        const DungeonRoom& r = L.rooms[i];
        p.fill({ r.c.x - r.hx, y0, r.c.y - r.hz }, { r.c.x + r.hx, y0 + r.height - 1, r.c.y + r.hz }, AIR);
        floor({ r.c.x - r.hx, y0 - 1, r.c.y - r.hz }, { r.c.x + r.hx, y0 - 1, r.c.y + r.hz });
    }
    for (u32 i = 0; i < L.pathCount; ++i) {
        const DungeonPath& q = L.paths[i];
        const bool alongX = q.a.y == q.b.y;
        i32 x0, z0, x1, z1;
        pathRect(q, 0, x0, z0, x1, z1);
        if (alongX) { z0 -= 1; z1 += 1; } else { x0 -= 1; x1 += 1; }
        p.fill({ x0, y0, z0 }, { x1, y0 + DUNGEON_PATH_HEIGHT - 1, z1 }, AIR);
        floor({ x0, y0 - 1, z0 }, { x1, y0 - 1, z1 });
    }

    // ---- 3. Зал босса: колонны, щебень обрушенной, лава, решётка ----
    for (u32 i = 0; i < L.pillarCount; ++i) {
        const glm::ivec2 c = L.pillars[i];
        p.masonry({ c.x, y0, c.y }, { c.x + 1, y0 + DUNGEON_HALL_HEIGHT - 1, c.y + 1 },
                  DUNGEON_BRICK, MOSSY_BRICK, 25, salt ^ 0xC01Fu);
    }
    if (L.rubble) {
        const glm::ivec2 c = L.rubbleAt;
        p.fill({ c.x - 1, y0, c.y - 1 }, { c.x + 2, y0, c.y + 2 }, GRAVEL);
        p.fill({ c.x, y0 + 1, c.y }, { c.x + 1, y0 + 1, c.y + 1 }, DUNGEON_BRICK);
        p.put({ c.x + 1, y0 + 2, c.y }, MOSSY_BRICK);
        // Огрызок колонны под сводом.
        p.fill({ c.x, y0 + DUNGEON_HALL_HEIGHT - 2, c.y },
               { c.x + 1, y0 + DUNGEON_HALL_HEIGHT - 1, c.y + 1 }, DUNGEON_BRICK);
    }
    // Канавы лавы — вдоль стен, параллельных входу: ворота в них не
    // упираются, а бой у стены опасен.
    {
        glm::ivec2 trench[DUNGEON_TRENCH_CELLS];
        const u32 n = dungeonHallTrench(L, trench);
        for (u32 i = 0; i < n; ++i) {
            p.put({ trench[i].x, y0 - 1, trench[i].y }, LAVA);
            p.put({ trench[i].x, y0 - 2, trench[i].y }, STONE);
        }
    }
    // Решётка над воротами: зубья в верхнем ряду проёма, под ними
    // проходят и герой, и хозяин зала.
    for (i32 t = -1; t <= 1; ++t) {
        const glm::ivec2 g = L.gateAlongX ? glm::ivec2{ H.x + L.gateSide * HALL_WALL, H.y + t }
                                          : glm::ivec2{ H.x + t, H.y + L.gateSide * HALL_WALL };
        p.put({ g.x, y0 + DUNGEON_PATH_HEIGHT - 1, g.y }, PROP_IRON_BARS);
    }

    // ---- 4. Лава поперёк хода в комнате ----
    for (u32 i = 0; i < L.roomCount; ++i) {
        const DungeonRoom& r = L.rooms[i];
        if (!r.lava) continue;
        const glm::ivec2 across{ r.in.y != 0 ? 1 : 0, r.in.x != 0 ? 1 : 0 };
        const i32 halfAcross = halfAlong(r, across);
        for (i32 t = 2; t <= 3; ++t)
            for (i32 s = -halfAcross; s <= halfAcross; ++s) {
                if (s == 0) continue;   // мост — клетка на оси хода
                const glm::ivec2 c = r.c + r.in * t + across * s;
                // Мост и там, где канаву пересекает другой ход.
                if (onAxis(L, c.x, c.y)) continue;
                p.put({ c.x, y0 - 1, c.y }, LAVA);
                p.put({ c.x, y0 - 2, c.y }, STONE);
            }
    }

    // ---- 5. Обвал: щебень по углам и провал свода ----
    for (u32 i = 0; i < L.roomCount; ++i) {
        const DungeonRoom& r = L.rooms[i];
        if (r.use != DungeonRoomUse::Collapsed) continue;
        // Щебень — не на полосе хода: ход, прошедший комнату у стены,
        // иначе упирался бы в горку.
        auto rubble = [&](i32 x, i32 y, i32 z, u16 b) {
            if (!onStripe(L, x, z)) p.put({ x, y, z }, b);
        };
        for (i32 sx : { -1, 1 })
            for (i32 sz : { -1, 1 }) {
                const i32 x = r.c.x + sx * (r.hx - 1), z = r.c.y + sz * (r.hz - 1);
                for (i32 dz = 0; dz <= 1; ++dz)
                    for (i32 dx = 0; dx <= 1; ++dx) rubble(x + sx * dx, y0, z + sz * dz, GRAVEL);
                if (roll(seed, 80 + i * 4 + (u32)(sx + 1) + (u32)(sz + 1) / 2, 2))
                    rubble(x + sx, y0 + 1, z + sz, STONE);
            }
        // Свод просел в одном углу: щель вверх, под ней — горка.
        const i32 qx = roll(seed, 90 + i, 2) ? 1 : -1, qz = roll(seed, 91 + i, 2) ? 1 : -1;
        const i32 x = r.c.x + qx * (r.hx - 1), z = r.c.y + qz * (r.hz - 1);
        p.fill({ std::min(x, x - qx), y0 + r.height, std::min(z, z - qz) },
               { std::max(x, x - qx), y0 + r.height + 1, std::max(z, z - qz) }, AIR);
        for (i32 dz = 0; dz <= 1; ++dz)
            for (i32 dx = 0; dx <= 1; ++dx) rubble(x - qx * dx, y0, z - qz * dz, GRAVEL);
        rubble(x, y0 + 1, z, STONE);
    }

    // ---- 6. Крепь ходов: стойки и перекладина через шесть шагов ----
    //
    // Деревянная рама в кладке — тот же ход, но читается рукотворным:
    // кто-то его копал и держал свод. Только там, где стена и свод
    // целы: проём соседнего хода рама не перекрывает.
    for (u32 i = 0; i < L.pathCount; ++i) {
        const DungeonPath& q = L.paths[i];
        const glm::ivec2 step{ sgn(q.b.x - q.a.x), sgn(q.b.y - q.a.y) };
        const glm::ivec2 side{ step.y != 0 ? 1 : 0, step.x != 0 ? 1 : 0 };
        const i32 len = std::abs(q.b.x - q.a.x) + std::abs(q.b.y - q.a.y);
        for (i32 t = 3; t <= len - 3; t += 6) {
            const glm::ivec2 c = q.a + step * t;
            if (dungeonHollow(L, c.x + side.x * 2, y0, c.y + side.y * 2) ||
                dungeonHollow(L, c.x - side.x * 2, y0, c.y - side.y * 2))
                continue;
            bool roofed = true;
            for (i32 s = -2; s <= 2 && roofed; ++s)
                roofed = !dungeonHollow(L, c.x + side.x * s, y0 + DUNGEON_PATH_HEIGHT, c.y + side.y * s);
            if (!roofed) continue;
            for (i32 s : { -2, 2 })
                p.fill({ c.x + side.x * s, y0, c.y + side.y * s },
                       { c.x + side.x * s, y0 + DUNGEON_PATH_HEIGHT - 1, c.y + side.y * s }, WOOD);
            p.fill({ c.x - side.x * 2, y0 + DUNGEON_PATH_HEIGHT, c.y - side.y * 2 },
                   { c.x + side.x * 2, y0 + DUNGEON_PATH_HEIGHT, c.y + side.y * 2 }, WOOD);
        }
    }

    // ---- 7. Свет: редкие факелы ----
    //
    // Подземелью темно и должно быть темно: факел в ходе — через
    // одиннадцать шагов, по очереди у левой и правой стены; в склепе,
    // обвале и тупике света нет вовсе. Свет зала — лава канав и факелы
    // у ворот.
    auto torch = [&](i32 x, i32 y, i32 z, i32 wx, i32 wz) {
        // Факел ставится, только если рядом стена, а клетка — пустота.
        if (!dungeonHollow(L, x, y, z) || dungeonHollow(L, wx, y, wz)) return;
        p.put({ x, y, z }, TORCH);
    };
    for (u32 i = 0; i < L.pathCount; ++i) {
        const DungeonPath& q = L.paths[i];
        const glm::ivec2 step{ sgn(q.b.x - q.a.x), sgn(q.b.y - q.a.y) };
        const glm::ivec2 side{ step.y != 0 ? 1 : 0, step.x != 0 ? 1 : 0 };
        const i32 len = std::abs(q.b.x - q.a.x) + std::abs(q.b.y - q.a.y);
        for (i32 t = 5, n = 0; t <= len - 4; t += 11, ++n) {
            const i32 s = (n + i) % 2 ? 1 : -1;
            const glm::ivec2 c = q.a + step * t;
            torch(c.x + side.x * s, y0 + 2, c.y + side.y * s,
                  c.x + side.x * s * 2, c.y + side.y * s * 2);
        }
    }
    for (u32 i = 0; i < L.roomCount; ++i) {
        const DungeonRoom& r = L.rooms[i];
        const u32 lights = r.use == DungeonRoomUse::Guard   ? 2u
                         : r.use == DungeonRoomUse::Prison  ? 1u
                         : r.use == DungeonRoomUse::Storage ? 1u : 0u;
        // У стен поперёк входа, в двух шагах от середины — не в проёме.
        const glm::ivec2 across{ r.in.y != 0 ? 1 : 0, r.in.x != 0 ? 1 : 0 };
        const i32 ha = halfAlong(r, across);
        for (u32 k = 0; k < lights; ++k) {
            const i32 s = k == 0 ? 1 : -1;
            const glm::ivec2 c = r.c + across * (s * ha) + r.in * 2;
            torch(c.x, y0 + 2, c.y, c.x + across.x * s, c.y + across.y * s);
        }
    }
    {
        const glm::ivec2 in = L.gateAlongX ? glm::ivec2{ L.gateSide, 0 } : glm::ivec2{ 0, L.gateSide };
        const glm::ivec2 across{ in.y != 0 ? 1 : 0, in.x != 0 ? 1 : 0 };
        for (i32 s : { -3, 3 }) {
            const glm::ivec2 c = H + in * DUNGEON_HALL_HALF + across * s;
            torch(c.x, y0 + 3, c.y, c.x + in.x, c.y + in.y);
            const glm::ivec2 f = H - in * DUNGEON_HALL_HALF + across * s;
            torch(f.x, y0 + 3, f.y, f.x - in.x, f.y - in.y);
        }
    }

    dungeonFurnish(p, L, seed);
}

void dungeonFurnish(BuildingPlan& p, const DungeonLayout& L, u32 seed) {
    const i32 y0 = L.floorY;
    // Вещь встаёт только на свободный пол: пустота раскладки, не полоса
    // хода, не канава лавы, не ловушка. Мелочь под сводом (паутина) —
    // где угодно в пустоте.
    auto freeFloor = [&](i32 x, i32 z) {
        if (!dungeonHollow(L, x, y0, z) || onStripe(L, x, z) || lavaFloor(L, x, z)) return false;
        for (u32 i = 0; i < L.trapCount; ++i)
            if (L.traps[i].x == x && L.traps[i].z == z) return false;
        return true;
    };
    auto place = [&](glm::ivec2 c, u16 block) {
        if (freeFloor(c.x, c.y)) p.put({ c.x, y0, c.y }, block);
    };
    auto hang = [&](glm::ivec2 c, i32 y, u16 block) {
        if (dungeonHollow(L, c.x, y, c.y)) p.put({ c.x, y, c.y }, block);
    };

    for (u32 i = 0; i < L.roomCount; ++i) {
        const DungeonRoom& r = L.rooms[i];
        // Оси комнаты: `in` — к проёму со стороны колодца, `across` —
        // поперёк; «задняя» стена — напротив проёма.
        const glm::ivec2 in = r.in;
        const glm::ivec2 across{ in.y != 0 ? 1 : 0, in.x != 0 ? 1 : 0 };
        const i32 hi = halfAlong(r, in), ha = halfAlong(r, across);
        auto at = [&](i32 t, i32 s) { return r.c + in * t + across * s; };
        const u32 k = 200 + i * 16;
        const i32 top = y0 + r.height - 1;
        // Паутина под сводом в углах — у всех, кроме караульни и
        // святилища: там за комнатой следят.
        const bool webs = r.use != DungeonRoomUse::Guard && r.use != DungeonRoomUse::Shrine;
        if (webs)
            for (i32 t : { -hi, hi })
                for (i32 s : { -ha, ha })
                    if (roll(seed, k + (u32)(t > 0) * 2 + (u32)(s > 0), 3) != 0) hang(at(t, s), top, PROP_COBWEB);

        switch (r.use) {
            case DungeonRoomUse::Crypt:
                // Гробы вдоль боковых стен, через клетку; кости между.
                for (i32 s : { -ha, ha })
                    for (i32 t = -hi + 1; t <= hi - 1; t += 2) place(at(t, s), PROP_COFFIN);
                place(at(-hi, 0), PROP_COFFIN);
                place(at(-hi + 1, (i32)roll(seed, k + 5, 3) - 1), PROP_BONES);
                place(at(0, roll(seed, k + 6, 2) ? 2 : -2), PROP_BONES);
                place(at(-hi, -ha), PROP_COBWEB);
                break;
            case DungeonRoomUse::Guard:
                // Стол со скамьями у стены, стойка с оружием, бочка и
                // ящик в углах.
                place(at(-hi, -2), PROP_TOOL_RACK);
                place(at(-hi, ha), PROP_BARREL);
                place(at(-hi, -ha), PROP_CRATE);
                place(at(0, ha), PROP_TABLE);
                place(at(1, ha), PROP_BENCH);
                place(at(-1, ha), PROP_BENCH);
                place(at(hi, -ha), PROP_BARREL);
                break;
            case DungeonRoomUse::Prison: {
                // Клетки у дальней боковой стены: решётка в ряд, в
                // проходе хода — открытая дверь. Внутри — цепи, кости,
                // ведро.
                const i32 side = roll(seed, k + 7, 2) ? 1 : -1;
                if (ha >= 4) {
                    for (i32 t = -hi; t <= hi; ++t) place(at(t, side * (ha - 2)), PROP_IRON_BARS);
                    // Перегородка между клетками.
                    place(at(0, side * (ha - 1)), PROP_IRON_BARS);
                    place(at(0, side * ha), PROP_IRON_BARS);
                }
                place(at(-2, side * ha), PROP_CHAIN);
                place(at(2, side * ha), PROP_CHAIN);
                place(at(-hi, side * (ha - 1)), PROP_BONES);
                place(at(hi, side * ha), PROP_BUCKET);
                place(at(-hi, -side * ha), PROP_CHAIN);
                break;
            }
            case DungeonRoomUse::Storage:
                // Запасы, брошенные давно: ящики, бочки и мешки по углам
                // и вдоль задней стены.
                place(at(-hi, -ha), PROP_CRATE);
                place(at(-hi, -ha + 1), PROP_CRATE);
                place(at(-hi + 1, -ha), PROP_SACK);
                place(at(-hi, ha), PROP_BARREL);
                place(at(-hi, ha - 1), PROP_BARREL);
                place(at(hi, ha), PROP_SACK);
                place(at(hi, -ha), PROP_CRATE);
                place(at(0, ha), PROP_BARREL);
                break;
            case DungeonRoomUse::Shrine:
                // Стол у задней стены с книгами, свечи по углам — свет
                // святилища; скамьи перед столом.
                place(at(-hi, 2), PROP_TABLE);
                if (freeFloor(at(-hi, 2).x, at(-hi, 2).y)) {
                    const glm::ivec2 c = at(-hi, 2);
                    p.put({ c.x, y0 + 1, c.y }, PROP_BOOKS);
                }
                for (i32 t : { -hi, hi })
                    for (i32 s : { -ha, ha }) place(at(t, s), PROP_CANDLE);
                place(at(-hi + 2, 2), PROP_BENCH);
                place(at(-hi + 2, -2), PROP_BENCH);
                break;
            case DungeonRoomUse::Collapsed:
                // Под обвалом — те, кого он застал.
                place(at(0, ha), PROP_BONES);
                place(at(-1, -ha), PROP_BONES);
                // Паутина — под сводом над горкой угла, а не на щебне.
                hang(at(hi, ha), y0 + r.height - 1, PROP_COBWEB);
                break;
            case DungeonRoomUse::Cache:
                // Тайник: сундук у задней стены, кости того, кто не
                // донёс, паутина на входе.
                place(at(-hi, 0), PROP_CHEST);
                place(at(-hi, -ha), PROP_BONES);
                place(at(-1, ha), PROP_COBWEB);
                hang(at(hi, -1), y0 + 2, PROP_COBWEB);
                break;
            default:
                break;
        }
    }

    // ---- Зал: цепи на дальней стене, кости у колонн, паутина ----
    {
        const glm::ivec2 in = L.gateAlongX ? glm::ivec2{ L.gateSide, 0 } : glm::ivec2{ 0, L.gateSide };
        const glm::ivec2 across{ in.y != 0 ? 1 : 0, in.x != 0 ? 1 : 0 };
        const glm::ivec2 H = L.hall;
        const i32 h = DUNGEON_HALL_HALF;
        for (i32 s : { -5, -2, 2, 5 }) place(H - in * h + across * s, PROP_CHAIN);
        for (u32 i = 0; i < L.pillarCount; ++i)
            if (roll(seed, 300 + i, 2))
                place(L.pillars[i] + glm::ivec2{ (i32)roll(seed, 310 + i, 2) * 3 - 1, 0 }, PROP_BONES);
        for (i32 t : { -h, h })
            for (i32 s : { -h, h }) hang(H + in * t + across * s, y0 + DUNGEON_HALL_HEIGHT - 1, PROP_COBWEB);
    }

    // ---- Ходы: паутина под сводом через тринадцать шагов ----
    for (u32 i = 0; i < L.pathCount; ++i) {
        const DungeonPath& q = L.paths[i];
        const glm::ivec2 step{ sgn(q.b.x - q.a.x), sgn(q.b.y - q.a.y) };
        const glm::ivec2 side{ step.y != 0 ? 1 : 0, step.x != 0 ? 1 : 0 };
        const i32 len = std::abs(q.b.x - q.a.x) + std::abs(q.b.y - q.a.y);
        for (i32 t = 8, n = 0; t <= len - 4; t += 13, ++n) {
            const glm::ivec2 c = q.a + step * t + side * ((n + i) % 2 ? 1 : -1);
            hang(c, y0 + DUNGEON_PATH_HEIGHT - 1, PROP_COBWEB);
        }
    }
}

} // namespace world
