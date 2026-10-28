/**
 * @file known_map.cpp
 * @brief Карта участника: исследованная земля и открытые места (ROADMAP 3.3.9).
 */
#include "known_map.h"
#include "../ecs/registry.h"
#include "../quests/quest.h"
#include "../save/save_format.h"
#include "../sim/keyed_random.h"
#include "../world/block.h"
#include "../world/chunk_manager.h"
#include "../world/features.h"
#include "../world/terrain.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace map {

PlaceCategory categoryOf(PlaceKind k) {
    switch (k) {
        case PlaceKind::Village:     return PlaceCategory::Friendly;
        case PlaceKind::Dungeon:
        case PlaceKind::TreeDungeon:
        case PlaceKind::Lair:
        case PlaceKind::Castle:      return PlaceCategory::Hostile;
        case PlaceKind::Watchtower:
        case PlaceKind::Ruin:
        case PlaceKind::Count:       break;
    }
    return PlaceCategory::Landmark;
}

const char* placeName(const Place& p) {
    switch (p.kind) {
        case PlaceKind::Village:     return "Village";
        case PlaceKind::Dungeon:     return "Dungeon";
        case PlaceKind::TreeDungeon: return "Tree dungeon";
        case PlaceKind::Castle:      return "Castle";
        case PlaceKind::Watchtower:  return "Watchtower";
        case PlaceKind::Lair:
            switch ((world::LairKind)p.detail) {
                case world::LairKind::Wolves:    return "Wolf den";
                case world::LairKind::Skeletons: return "Bone field";
                case world::LairKind::Goblins:   return "Goblin camp";
                case world::LairKind::Slimes:    return "Slime bog";
                case world::LairKind::None:      break;
            }
            return "Lair";
        case PlaceKind::Ruin:
        case PlaceKind::Count:       break;
    }
    return "Ruin";
}

const char* compassDir(f32 dx, f32 dz) {
    // По часовой от севера (−Z); восьмая часть круга — π/4.
    static const char* const DIRS[8] = {
        "to the north", "to the north-east", "to the east", "to the south-east",
        "to the south", "to the south-west", "to the west", "to the north-west",
    };
    const f32 ang = std::atan2(dx, -dz);
    const i32 k = ((i32)std::lround(ang / 0.785398163f) % 8 + 8) % 8;
    return DIRS[k];
}

glm::vec2 areaCenter(const Place& p) {
    // Ключ — вид и точка места: у всех участников и в каждом запуске одна
    // и та же середина: случайность по ключу, без общего генератора.
    const u64 h = sim::mix64(((u64)(u32)p.at.x << 32 | (u64)(u32)p.at.z) ^
                             ((u64)p.kind * 0x9E3779B97F4A7C15ull));
    const f32 a = (f32)(h & 0xFFFFu) / 65536.f * 6.2831853f;
    const f32 t = (f32)((h >> 16) & 0xFFFFu) / 65535.f;
    const f32 d = (f32)AREA_RADIUS * (AREA_SHIFT_MIN + (AREA_SHIFT_MAX - AREA_SHIFT_MIN) * t);
    return { (f32)p.at.x + 0.5f + std::cos(a) * d, (f32)p.at.z + 0.5f + std::sin(a) * d };
}

namespace {

i32 floorDiv(i32 a, i32 b) { return a >= 0 ? a / b : -((-a - 1) / b) - 1; }

/// Ячейки сетки построек, которые надо спросить о местах в квадрате
/// ±reach от (x, z). С запасом в полклетки: замок и логово отходят от
/// середины своей клетки.
template <class Fn>
void forCells(i32 x, i32 z, i32 reach, Fn&& fn) {
    const i32 S = world::SUPER_CHUNK_BLOCKS;
    const i32 pad = reach + S / 2;
    for (i32 sz = floorDiv(z - pad, S); sz <= floorDiv(z + pad, S); ++sz)
        for (i32 sx = floorDiv(x - pad, S); sx <= floorDiv(x + pad, S); ++sx)
            fn(sx, sz);
}

f32 flatDist2(const glm::ivec3& a, f32 x, f32 z) {
    const f32 dx = (f32)a.x + 0.5f - x, dz = (f32)a.z + 0.5f - z;
    return dx * dx + dz * dz;
}

/// Дело к жителю — точка, а не место карты: дом получателя, место
/// работы у деревни. Ближайшим местом была бы сама деревня: цель
/// говорила бы «где-то здесь» тому, кто в ней стоит, а деревня горела бы
/// целью задания.
bool errandPoint(const quests::Quest& q) {
    return q.tmpl.type == quests::QuestType::Deliver || q.tmpl.type == quests::QuestType::Defend;
}

/// Цель задания — место в мире: дойти, отстоять, откопать под руиной;
/// и «перебить» там, где у задания есть место, — главы сюжета (логово,
/// подземелье, звери у деревни, quests/story.cpp). У обычного
/// «перебить» места нет: targetLocation остаётся нулём, а у настоящего
/// места высота поверхности больше нуля.
/// То же у взятого задания: подсветка и «узнал из задания» — только у
/// своих, а не у предложенных.
bool placeGoal(const quests::Quest& q) {
    return q.state == quests::QuestState::Active && questHasPlace(q) && !errandPoint(q);
}

bool samePlace(const Place& a, const Place& b) {
    return a.kind == b.kind && a.at.x == b.at.x && a.at.z == b.at.z;
}

} // namespace

bool questHasPlace(const quests::Quest& q) {
    const auto t = q.tmpl.type;
    if (t == quests::QuestType::Kill) return q.tmpl.targetLocation != glm::ivec3(0);
    return t == quests::QuestType::Explore || t == quests::QuestType::Defend ||
           t == quests::QuestType::Deliver || t == quests::QuestType::Treasure;
}

const std::vector<Place>& placesIn(i32 sx, i32 sz, u64 seed,
                                   const world::TerrainGenerator& terrain) {
    // Места — чистая функция зерна и клетки, а клетки вокруг игрока
    // спрашиваются дважды в секунду: ответ помнится. На поток — как
    // раскладка среза (slice.h).
    struct Cache {
        u64 seed = 0;
        std::unordered_map<u64, std::vector<Place>> cells;
    };
    thread_local Cache cache;
    if (cache.seed != seed || cache.cells.size() > 4096) { cache.cells.clear(); cache.seed = seed; }
    const u64 key = KnownMap::tileKey(sx, sz);
    if (auto it = cache.cells.find(key); it != cache.cells.end()) return it->second;

    std::vector<Place> out;
    auto surface = [&](i32 x, i32 z) { return glm::ivec3{ x, terrain.surfaceHeight(x, z), z }; };
    if (const auto v = world::villageAt(sx, sz, seed, &terrain); v.exists)
        out.push_back({ PlaceKind::Village, (u8)v.style, v.center });
    // У подземелья наверху — только вход (подземелье без входа на суше
    // не строится вовсе, dungeonAt).
    if (const auto d = world::dungeonAt(sx, sz, seed, terrain); d.exists) {
        const glm::ivec2 door = world::dungeonEntrance(d.center, d.seed);
        out.push_back({ PlaceKind::Dungeon, 0, surface(door.x, door.y) });
    }
    if (const auto t = world::treeDungeonAt(sx, sz, seed, &terrain); t.exists)
        out.push_back({ PlaceKind::TreeDungeon, 0, surface(t.center.x, t.center.z) });
    if (const auto w = world::watchtowerAt(sx, sz, seed, &terrain); w.exists)
        out.push_back({ PlaceKind::Watchtower, 0, w.center });
    if (const auto l = world::lairAt(sx, sz, seed, &terrain); l.exists)
        out.push_back({ PlaceKind::Lair, (u8)l.kind, surface(l.center.x, l.center.z) });
    if (const auto c = world::castleAt(sx, sz, seed, &terrain); c.exists)
        out.push_back({ PlaceKind::Castle, 0, c.center });
    // Руина — каждая, с кладом под ней или без: метка по развалинам, а
    // не по кладу, иначе по метке видно, у какой руины камера есть.
    // Камера — секрет, о ней знает только тот, кто помнит развалины.
    if (const auto r = world::ruinAt(sx, sz, seed, &terrain); r.exists)
        out.push_back({ PlaceKind::Ruin, 0, r.center });
    return cache.cells.emplace(key, std::move(out)).first->second;
}

// ============================================================
// KnownMap
// ============================================================

u16 KnownMap::cell(i32 cx, i32 cz) const {
    const auto it = tiles.find(tileKey(floorDiv(cx, TILE_CELLS), floorDiv(cz, TILE_CELLS)));
    if (it == tiles.end()) return 0;
    const i32 lx = cx - floorDiv(cx, TILE_CELLS) * TILE_CELLS;
    const i32 lz = cz - floorDiv(cz, TILE_CELLS) * TILE_CELLS;
    return it->second[(usize)(lz * TILE_CELLS + lx)];
}

void KnownMap::setCell(i32 cx, i32 cz, u16 color) {
    auto& t = tiles[tileKey(floorDiv(cx, TILE_CELLS), floorDiv(cz, TILE_CELLS))];
    if (t.empty()) t.assign(TILE_LEN, 0);
    const i32 lx = cx - floorDiv(cx, TILE_CELLS) * TILE_CELLS;
    const i32 lz = cz - floorDiv(cz, TILE_CELLS) * TILE_CELLS;
    t[(usize)(lz * TILE_CELLS + lx)] = color;
    if (!color) return;
    if (!bounds.any) {
        bounds = Bounds{ true, cx, cz, cx, cz };
        return;
    }
    bounds.cx0 = std::min(bounds.cx0, cx);
    bounds.cz0 = std::min(bounds.cz0, cz);
    bounds.cx1 = std::max(bounds.cx1, cx);
    bounds.cz1 = std::max(bounds.cz1, cz);
}

const KnownPlace* KnownMap::find(const Place& p) const {
    for (const KnownPlace& k : places)
        if (k.place.kind == p.kind && k.place.at.x == p.at.x && k.place.at.z == p.at.z) return &k;
    return nullptr;
}

bool KnownMap::learn(const Place& p, u8 how, u16 toldBy) {
    const u16 by = (how & KNOWN_HEARD) ? toldBy : (u16)0;
    for (KnownPlace& k : places) {
        if (k.place.kind != p.kind || k.place.at.x != p.at.x || k.place.at.z != p.at.z) continue;
        if ((k.how | how) == k.how) return false;
        k.how |= how;
        if (k.toldBy == 0) k.toldBy = by;
        return true;
    }
    places.push_back({ p, how, by });
    return true;
}

u16 mapColor(u16 blockId, i32 y) {
    const world::BlockColor c = world::blocks().get(blockId).color;
    // Выше — светлее: по одной точке на ячейку холм иначе не отличить
    // от низины того же цвета.
    const f32 k = 0.72f + 0.28f * std::clamp((f32)(y - 24) / 72.f, 0.f, 1.f);
    const u32 r = (u32)std::lround((f32)((c >> 24) & 0xFFu) * k);
    const u32 g = (u32)std::lround((f32)((c >> 16) & 0xFFu) * k);
    const u32 b = (u32)std::lround((f32)((c >> 8) & 0xFFu) * k);
    const u16 v = (u16)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    return v ? v : 1u;   // ноль — «не видел»
}

// ============================================================
// Доля такта
// ============================================================

bool explore(ecs::Registry& reg, ecs::Entity pe, const world::ChunkManager& world,
             const glm::vec3& feet) {
    auto* km = reg.get<KnownMap>(pe);
    if (!km) {
        reg.add(pe, KnownMap{});
        km = reg.get<KnownMap>(pe);
        if (!km) return false;
    }
    const i32 fx = (i32)std::floor(feet.x), fz = (i32)std::floor(feet.z);

    // ---- Земля ----
    //
    // Из-под земли поверхности не видно: в пещере и подземелье карта не
    // открывается. Открытая ячейка не пересчитывается, пока игрок не
    // окажется совсем рядом: карта — то, что он видел, а вблизи он
    // видит и свои стройки.
    if (!world.underground(feet)) {
        const f32 r2 = (f32)(REVEAL_RADIUS * REVEAL_RADIUS);
        const f32 near2 = (f32)(CELL * CELL * 9);
        for (i32 cz = cellOf(fz - REVEAL_RADIUS); cz <= cellOf(fz + REVEAL_RADIUS); ++cz)
            for (i32 cx = cellOf(fx - REVEAL_RADIUS); cx <= cellOf(fx + REVEAL_RADIUS); ++cx) {
                const i32 bx = cx * CELL + CELL / 2, bz = cz * CELL + CELL / 2;
                const f32 dx = (f32)bx + 0.5f - feet.x, dz = (f32)bz + 0.5f - feet.z;
                const f32 d2 = dx * dx + dz * dz;
                if (d2 > r2) continue;
                if (km->cell(cx, cz) && d2 > near2) continue;
                if (!world.isReadyAt(bx, bz)) continue;
                for (i32 y = world::CHUNK_SIZE_Y - 1; y >= 0; --y) {
                    const u16 id = world.getVoxel(bx, y, bz);
                    if (id == world::AIR) continue;
                    km->setCell(cx, cz, mapColor(id, y));
                    break;
                }
            }
    }

    // ---- Места рядом ----
    bool learned = false;
    const u64 seed = world.seed();
    const world::TerrainGenerator& gen = world.generator();
    forCells(fx, fz, DISCOVER_RADIUS, [&](i32 sx, i32 sz) {
        for (const Place& p : placesIn(sx, sz, seed, gen)) {
            // Логово — область, а не точка: открыто у её края.
            const f32 reach = (f32)DISCOVER_RADIUS + (p.kind == PlaceKind::Lair ? 16.f : 0.f);
            if (flatDist2(p.at, feet.x, feet.z) <= reach * reach)
                learned |= km->learn(p, KNOWN_SEEN);
        }
    });

    // ---- Места заданий ----
    //
    // Задание называет место — житель сказал, куда идти: оно на карте
    // и до того, как игрок туда дошёл (ответ автора 19 октября 2026).
    if (const auto* log = reg.get<quests::QuestLog>(pe)) {
        for (ecs::Entity qe : log->activeQuests) {
            const auto* q = reg.get<quests::Quest>(qe);
            if (!q || !placeGoal(*q)) continue;
            const glm::ivec3 t = q->tmpl.targetLocation;
            forCells(t.x, t.z, QUEST_MATCH_RADIUS, [&](i32 sx, i32 sz) {
                for (const Place& p : placesIn(sx, sz, seed, gen))
                    if (flatDist2(p.at, (f32)t.x + 0.5f, (f32)t.z + 0.5f) <=
                        (f32)(QUEST_MATCH_RADIUS * QUEST_MATCH_RADIUS))
                        learned |= km->learn(p, KNOWN_TOLD);
            });
        }
    }
    return learned;
}

const quests::Quest* questFor(ecs::Registry& reg, ecs::Entity pe, const Place& p) {
    const auto* log = reg.get<quests::QuestLog>(pe);
    if (!log) return nullptr;
    for (ecs::Entity qe : log->activeQuests) {
        const auto* q = reg.get<quests::Quest>(qe);
        if (!q || !placeGoal(*q)) continue;
        const glm::ivec3 t = q->tmpl.targetLocation;
        if (flatDist2(p.at, (f32)t.x + 0.5f, (f32)t.z + 0.5f) <=
            (f32)(QUEST_MATCH_RADIUS * QUEST_MATCH_RADIUS))
            return q;
    }
    return nullptr;
}

bool isQuestTarget(ecs::Registry& reg, ecs::Entity pe, const Place& p) {
    return questFor(reg, pe, p) != nullptr;
}

bool questPlace(const quests::Quest& q, u64 seed, const world::TerrainGenerator& terrain,
                Place& out) {
    if (!questHasPlace(q) || errandPoint(q)) return false;
    const glm::ivec3 t = q.tmpl.targetLocation;
    const f32 x = (f32)t.x + 0.5f, z = (f32)t.z + 0.5f;
    f32 best = (f32)(QUEST_MATCH_RADIUS * QUEST_MATCH_RADIUS);
    bool found = false;
    forCells(t.x, t.z, QUEST_MATCH_RADIUS, [&](i32 sx, i32 sz) {
        for (const Place& p : placesIn(sx, sz, seed, terrain)) {
            const f32 d2 = flatDist2(p.at, x, z);
            if (d2 > best || (found && d2 == best)) continue;
            best = d2;
            out = p;
            found = true;
        }
    });
    return found;
}

bool landmarkNear(const Place& p, u64 seed, const world::TerrainGenerator& terrain, Place& out) {
    const f32 x = (f32)p.at.x + 0.5f, z = (f32)p.at.z + 0.5f;
    f32 best = (f32)(LANDMARK_RADIUS * LANDMARK_RADIUS);
    bool found = false;
    forCells(p.at.x, p.at.z, LANDMARK_RADIUS, [&](i32 sx, i32 sz) {
        for (const Place& o : placesIn(sx, sz, seed, terrain)) {
            if (samePlace(o, p)) continue;
            const f32 d2 = flatDist2(o.at, x, z);
            if (d2 > best || (found && d2 == best)) continue;
            best = d2;
            out = o;
            found = true;
        }
    });
    return found;
}

bool nearestUntold(const KnownMap* km, u64 seed, const world::TerrainGenerator& terrain,
                   const glm::ivec3& from, Place& out, i32 minR, i32 maxR,
                   u32 kinds, const Place* except) {
    const f32 x = (f32)from.x + 0.5f, z = (f32)from.z + 0.5f;
    const f32 reach2 = (f32)maxR * (f32)maxR;
    const f32 seen2  = (f32)minR * (f32)minR;
    f32 best = reach2;
    bool found = false;
    forCells(from.x, from.z, maxR, [&](i32 sx, i32 sz) {
        for (const Place& p : placesIn(sx, sz, seed, terrain)) {
            const f32 d2 = flatDist2(p.at, x, z);
            // Своё поселение и всё, что видно отсюда, — не рассказ.
            if (d2 <= seen2 || d2 > best) continue;
            if ((kinds & placeBit(p.kind)) == 0 || (except && samePlace(p, *except))) continue;
            if (km && km->find(p)) continue;
            best = d2;
            out = p;
            found = true;
        }
    });
    return found;
}

// ============================================================
// Сохранение
// ============================================================
//
// Места — подряд; плитки — по ключу (порядок unordered_map от запуска к
// запуску разный, а одинаковое знание должно писаться одинаково), каждая
// — сериями одинаковых ячеек: неоткрытое и вода идут длинными кусками.

std::string cleanMarkerName(const std::string& s) {
    std::string out;
    for (usize i = 0; i < s.size();) {
        const u8 c = (u8)s[i];
        // Длина символа по первому байту; битый — пропускается.
        const usize len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        if (len == 0 || i + len > s.size()) { ++i; continue; }
        bool whole = true;
        for (usize k = 1; k < len; ++k) whole = whole && ((u8)s[i + k] >> 6) == 2;
        if (!whole) { ++i; continue; }
        if (len == 1 && (c < 0x20 || c == 0x7F)) { ++i; continue; }
        if (out.size() + len > MARKER_NAME_MAX) break;
        out.append(s, i, len);
        i += len;
    }
    const usize b = out.find_first_not_of(' ');
    if (b == std::string::npos) return {};
    return out.substr(b, out.find_last_not_of(' ') - b + 1);
}

namespace {
// Колонка в пределах карты. Без std::abs: модуль INT32_MIN не
// определён (на деле — отрицательный), и такая метка из подобранного
// файла или чужой команды прошла бы проверку (находка проверяющего).
bool markerCoordOk(glm::ivec2 at) {
    return at.x >= -MARKER_COORD_MAX && at.x <= MARKER_COORD_MAX &&
           at.y >= -MARKER_COORD_MAX && at.y <= MARKER_COORD_MAX;
}
} // namespace

const Marker* KnownMap::marker(u32 number) const {
    for (const Marker& m : markers)
        if (m.number == number) return &m;
    return nullptr;
}

bool KnownMap::addMarker(glm::ivec2 at, const std::string& name, u8 color, u32* number) {
    if (markers.size() >= MARKERS_MAX || color >= MARKER_COLORS || nextMarker == UINT32_MAX) return false;
    if (!markerCoordOk(at)) return false;
    Marker m;
    m.number = nextMarker++;
    m.name = cleanMarkerName(name);
    m.color = color;
    m.at = at;
    markers.push_back(std::move(m));
    if (number) *number = markers.back().number;
    return true;
}

bool KnownMap::editMarker(u32 number, const std::string& name, u8 color) {
    if (color >= MARKER_COLORS) return false;
    for (Marker& m : markers)
        if (m.number == number) {
            m.name = cleanMarkerName(name);
            m.color = color;
            return true;
        }
    return false;
}

bool KnownMap::removeMarker(u32 number) {
    for (usize i = 0; i < markers.size(); ++i)
        if (markers[i].number == number) {
            markers.erase(markers.begin() + (std::ptrdiff_t)i);
            return true;
        }
    return false;
}

void write(save::ByteWriter& w, const KnownMap& m) {
    w.varU32((u32)m.places.size());
    for (const KnownPlace& k : m.places) {
        w.writeU8((u8)k.place.kind);
        w.writeU8(k.place.detail);
        w.writeI32(k.place.at.x);
        w.writeI32(k.place.at.y);
        w.writeI32(k.place.at.z);
        w.writeU8(k.how);
        w.writeU16(k.toldBy);
    }
    std::vector<u64> keys;
    keys.reserve(m.tiles.size());
    for (const auto& [key, t] : m.tiles)
        if (t.size() == (usize)TILE_LEN) keys.push_back(key);
    std::sort(keys.begin(), keys.end());
    w.varU32((u32)keys.size());
    for (u64 key : keys) {
        const std::vector<u16>& t = m.tiles.at(key);
        w.writeI32((i32)(u32)(key >> 32));
        w.writeI32((i32)(u32)key);
        for (usize i = 0; i < t.size();) {
            usize j = i + 1;
            while (j < t.size() && t[j] == t[i]) ++j;
            w.varU32((u32)(j - i));
            w.writeU16(t[i]);
            i = j;
        }
    }
    // Свои метки (3.3.11).
    w.varU32(m.nextMarker);
    w.varU32((u32)m.markers.size());
    for (const Marker& mk : m.markers) {
        w.varU32(mk.number);
        w.str(mk.name);
        w.writeU8(mk.color);
        w.writeI32(mk.at.x);
        w.writeI32(mk.at.y);
    }
}

bool read(save::ByteReader& r, KnownMap& m) {
    m = KnownMap{};
    u32 n = 0;
    if (!r.varU32v(n) || n > 100000u) return false;
    m.places.reserve(n);
    for (u32 i = 0; i < n; ++i) {
        u8 kind = 0, detail = 0, how = 0;
        u16 toldBy = 0;
        glm::ivec3 at{ 0 };
        if (!r.u8v(kind) || !r.u8v(detail) || !r.i32v(at.x) || !r.i32v(at.y) ||
            !r.i32v(at.z) || !r.u8v(how) || !r.u16v(toldBy))
            return false;
        if (kind >= (u8)PlaceKind::Count || how == 0 || (how & ~KNOWN_ALL))
            return false;
        m.places.push_back({ Place{ (PlaceKind)kind, detail, at }, how, toldBy });
    }
    u32 tiles = 0;
    if (!r.varU32v(tiles) || tiles > (1u << 20)) return false;
    for (u32 i = 0; i < tiles; ++i) {
        i32 tx = 0, tz = 0;
        if (!r.i32v(tx) || !r.i32v(tz)) return false;
        // Плитка — в пределах настоящей карты (TILE_MIN..TILE_MAX): иначе
        // tx * TILE_CELLS ниже, а дальше рамка × CELL на экране карты
        // переполняются (нашёл фаззинг аудита ИБ: подобранная координата
        // из файла).
        if (tx < TILE_MIN || tx > TILE_MAX || tz < TILE_MIN || tz > TILE_MAX) return false;
        std::vector<u16> t;
        t.reserve(TILE_LEN);
        while (t.size() < (usize)TILE_LEN) {
            u32 run = 0;
            u16 v = 0;
            if (!r.varU32v(run) || !r.u16v(v)) return false;
            if (run == 0 || t.size() + run > (usize)TILE_LEN) return false;
            t.insert(t.end(), run, v);
        }
        // Рамка — по ячейкам плитки, как их пополнял бы setCell.
        for (i32 i = 0; i < TILE_LEN; ++i) {
            if (!t[(usize)i]) continue;
            const i32 cx = tx * TILE_CELLS + i % TILE_CELLS, cz = tz * TILE_CELLS + i / TILE_CELLS;
            if (!m.bounds.any) { m.bounds = KnownMap::Bounds{ true, cx, cz, cx, cz }; continue; }
            m.bounds.cx0 = std::min(m.bounds.cx0, cx);
            m.bounds.cz0 = std::min(m.bounds.cz0, cz);
            m.bounds.cx1 = std::max(m.bounds.cx1, cx);
            m.bounds.cz1 = std::max(m.bounds.cz1, cz);
        }
        if (!m.tiles.emplace(KnownMap::tileKey(tx, tz), std::move(t)).second) return false;
    }
    // Свои метки: номера по возрастанию и меньше следующего, название и
    // цвет — в пределах, что ставит addMarker.
    u32 markers = 0;
    if (!r.varU32v(m.nextMarker) || !r.varU32v(markers) || markers > MARKERS_MAX) return false;
    m.markers.reserve(markers);
    for (u32 i = 0; i < markers; ++i) {
        Marker mk;
        if (!r.varU32v(mk.number) || !r.strv(mk.name) || !r.u8v(mk.color) || !r.i32v(mk.at.x) ||
            !r.i32v(mk.at.y))
            return false;
        if (mk.number >= m.nextMarker || (!m.markers.empty() && mk.number <= m.markers.back().number))
            return false;
        if (mk.color >= MARKER_COLORS || mk.name.size() > MARKER_NAME_MAX || cleanMarkerName(mk.name) != mk.name)
            return false;
        if (!markerCoordOk(mk.at)) return false;
        m.markers.push_back(std::move(mk));
    }
    return r.ok();
}

} // namespace map
