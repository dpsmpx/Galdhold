/**
 * @file scene.cpp
 * @brief Презентация: сцена — отдельный мир, площадки и актёры по времени.
 */
#include "scene.h"
#include "../world/chunk.h"
#include "../world/chunk_manager.h"
#include "../world/block_types.h"
#include "../items/item_def.h"
#include "../mobs/mob_def.h"
#include "../npc/npc_def.h"
#include "../combat/weapon.h"
#include "../combat/swing.h"
#include "../core/orientation.h"
#include "../player/player.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace present {

namespace {

f32 smooth(f32 s) { s = std::clamp(s, 0.f, 1.f); return s * s * (3.f - 2.f * s); }
f32 clamp01(f32 v) { return std::clamp(v, 0.f, 1.f); }

f32 beatStart(Beat b) { return shotStart((u32)b); }
f32 beatHold(Beat b)  { return shots()[(u32)b].hold; }
/// Перелёт камеры после кадра и перед ним, секунды.
f32 flightAfter(Beat b) { return transitionAfter((u32)b); }
f32 flightInto(Beat b)  { return transitionAfter(((u32)b + shotCount() - 1) % shotCount()); }
/// Секунд от начала показа кадра `b` (отрицательное — до него).
f32 local(Beat b, f32 t) { return t - beatStart(b); }

f32 yawTo(const glm::vec2& from, const glm::vec2& to) {
    return orient::yawFromDirection(to.x - from.x, to.y - from.y);
}

// ------------------------------------------------------------
// Площадки. Координаты — мировые (x, z); высоту даёт init().
// ------------------------------------------------------------

/// Где стоит герой у скалы: в полутора блоках от грани.
constexpr glm::vec2 MINE_STAND{ 16.5f, -1.6f };
/// Какой блок он добывает: железная руда на уровне груди.
constexpr glm::ivec3 MINE_BLOCK{ 16, ROCK_BASE + 2, ROCK_Z0 };

/// Ремесло в поле: середина, где сойдутся палки и кремень.
constexpr glm::vec2 CRAFT_C{ 29.5f, -0.5f };
constexpr glm::vec2 CRAFT_STAND{ 29.5f, -2.7f };

/// Герой у стола предметов — сбоку, чтобы не заслонять стол.
constexpr glm::vec2 ITEMS_STAND{ 54.3f, 1.9f };

/// Бой: герой и скелет лицом к лицу.
constexpr glm::vec2 DUEL_HERO{ 72.4f, 11.5f };
constexpr glm::vec2 DUEL_FOE{ 75.4f, 11.5f };

/// Ночь: герой с факелом у колодца.
constexpr glm::vec2 WELL_STAND{ 40.2f, 47.9f };
/// Факелы вокруг колодца — зажигаются по очереди.
constexpr glm::ivec2 NIGHT_TORCHES[] = { { 39, 47 }, { 47, 47 }, { 47, 55 }, { 39, 55 } };

// ---- Добыча ----
constexpr f32 MINE_BEGIN = 1.0f;    ///< первый удар, секунд от начала кадра
constexpr f32 MINE_BREAK = 4.2f;    ///< блок разбит
/// Удар за ударом — с тем же шагом, что у игрока: по нему рамка
/// блока отбивает стук (render::outlineStyle).
constexpr f32 MINE_PERIOD = player::MINE_HIT_PERIOD;
/// Руда долетела до руки — герой идёт к месту ремесла. Шагом: весь
/// остаток кадра и переход.
constexpr f32 MINE_LEAVE = 6.5f;

// ---- Ремесло ----
constexpr f32 CRAFT_GATHER = 2.6f;  ///< материалы поднимаются
constexpr f32 CRAFT_MERGE  = 3.8f;  ///< сошлись: готова кирка
constexpr f32 CRAFT_FLY    = 5.2f;  ///< кирка летит в руку
constexpr f32 CRAFT_TAKEN  = 5.8f;
/// С киркой в руке — к столу предметов; приходит, когда камера уже
/// едет вдоль стола.
constexpr f32 CRAFT_LEAVE  = 6.4f;
constexpr f32 ITEMS_ARRIVE = 3.0f;

// ---- Бой: удары героя и скелета, секунд от начала кадра ----
constexpr f32 HERO_HITS[] = { 2.35f, 3.45f, 6.3f, 6.9f, 7.6f };
constexpr f32 HERO_WINDUP = 0.2f;
constexpr f32 HERO_FOLLOW = 0.3f;
constexpr f32 FOE_HITS[]  = { 1.45f, 5.05f };
constexpr f32 FOE_WINDUP  = 0.55f;
constexpr f32 FOE_DEATH   = 7.6f;   ///< последний удар героя — смертельный
/// Скелет приходит к поединку сам, а не стоит там с начала ролика.
constexpr glm::vec2 FOE_FROM{ 88.f, 12.5f };
constexpr f32 FOE_ARRIVE  = -7.5f;  ///< выходит (до начала кадра)
constexpr f32 FOE_READY   = -0.3f;  ///< на месте
constexpr f32 DEATH_LEN   = 1.55f;  ///< mobs: тело исчезает к 1.6 с

/// Стопки на столе предметов — от первых орудий до зелий и еды.
constexpr u16 BENCH_ITEMS[] = {
    items::ITEM_FLINT_PICKAXE, items::ITEM_STONE_PICKAXE, items::ITEM_IRON_PICKAXE,
    items::ITEM_STONE_AXE,     items::ITEM_IRON_SHOVEL,   items::ITEM_IRON_SWORD,
    items::ITEM_HUNTING_BOW,   items::ITEM_FIRE_STAFF,    items::ITEM_POTION_HEALTH_SMALL,
    items::ITEM_POTION_MANA_SMALL, items::ITEM_APPLE,     items::ITEM_BREAD,
    items::ITEM_GOLD_INGOT,
};
constexpr u32 BENCH_COUNT = (u32)(sizeof(BENCH_ITEMS) / sizeof(BENCH_ITEMS[0]));

// ---- Номера актёров ----
//
// Постоянные: по ним движок сопоставляет актёра со своей сущностью.
// Сотни — по родам, чтобы номера не пересекались.
constexpr u32 KEY_HERO      = 1;
constexpr u32 KEY_NPC       = 100;
constexpr u32 KEY_MOB       = 200;
constexpr u32 KEY_FOE       = 290;
constexpr u32 KEY_BENCH     = 300;
constexpr u32 KEY_ORE       = 400;
constexpr u32 KEY_MATERIALS = 410;
constexpr u32 KEY_CRAFTED   = 420;
constexpr u32 KEY_BONE      = 430;

/// Ходьба по кругу с остановками: `walk` секунд идёт, остальное до
/// `period` стоит. Путь, положение и направление — одним расчётом.
struct Loop {
    glm::vec2 c;      ///< середина круга
    f32 r;            ///< радиус
    f32 speed;        ///< м/с, знак — направление обхода
    f32 phase;        ///< сдвиг по времени, секунды
    f32 period, walk; ///< ритм «идёт — стоит»
};

struct LoopPose { glm::vec2 p; f32 yaw; f32 walked; f32 speed; };

LoopPose onLoop(const Loop& L, f32 t) {
    const f32 tt = t + L.phase;
    const f32 n = std::floor(tt / L.period);
    const f32 inCycle = tt - n * L.period;
    const bool moving = inCycle < L.walk;
    const f32 walkedTime = n * L.walk + std::min(inCycle, L.walk);
    const f32 dist = std::fabs(L.speed) * walkedTime;
    const f32 ang = (L.speed >= 0.f ? 1.f : -1.f) * dist / std::max(L.r, 0.1f);
    LoopPose out;
    out.p = L.c + glm::vec2(std::cos(ang), std::sin(ang)) * L.r;
    const glm::vec2 tangent = glm::vec2(-std::sin(ang), std::cos(ang)) * (L.speed >= 0.f ? 1.f : -1.f);
    out.yaw = orient::yawFromDirection(tangent.x, tangent.y);
    out.walked = dist;
    out.speed = moving ? std::fabs(L.speed) : 0.f;
    return out;
}

/// Пасущееся стадо и хищники на краю луга. Сдвиги фаз разведены,
/// чтобы стадо не шагало строем.
struct Grazer { u16 mob; Loop loop; };
const Grazer HERD[] = {
    { mobs::MOB_SHEEP,   { { 63.f, -6.f },  2.2f,  0.55f, 0.0f, 7.f, 4.5f } },
    { mobs::MOB_SHEEP,   { { 66.5f, -8.5f }, 1.8f, -0.50f, 2.3f, 6.f, 3.5f } },
    { mobs::MOB_SHEEP,   { { 61.f, -2.5f },  1.5f,  0.50f, 4.1f, 8.f, 4.0f } },
    { mobs::MOB_COW,     { { 69.f, -2.f },   2.5f,  0.50f, 1.2f, 9.f, 5.0f } },
    { mobs::MOB_COW,     { { 71.5f, -7.f },  2.0f, -0.45f, 5.5f, 8.f, 4.0f } },
    { mobs::MOB_CHICKEN, { { 64.f, -1.f },   1.0f,  0.70f, 0.7f, 3.f, 1.6f } },
    { mobs::MOB_CHICKEN, { { 65.2f, 0.6f },  0.8f, -0.65f, 1.9f, 3.5f, 1.8f } },
    { mobs::MOB_CHICKEN, { { 62.6f, 0.4f },  0.9f,  0.60f, 2.6f, 2.8f, 1.4f } },
    { mobs::MOB_WOLF,    { { 75.f, -12.f },  4.0f,  1.40f, 0.0f, 10.f, 7.0f } },
    { mobs::MOB_BOAR,    { { 58.f, -12.f },  3.0f, -0.90f, 3.0f, 9.f, 6.0f } },
};

/// Жители у колодца: двое прогуливаются, стражник обходит площадь,
/// староста и торговец стоят на своих местах.
struct Walker { u16 type; u32 seed; Loop loop; };
const Walker STROLLERS[] = {
    { npc::NPC_VILLAGER, 0x5EEDA1u, { { WELL_X, WELL_Z }, 5.2f, -1.1f, 0.0f, 9.f, 6.5f } },
    { npc::NPC_VILLAGER, 0x5EEDB7u, { { WELL_X, WELL_Z }, 6.6f,  1.0f, 4.0f, 10.f, 7.0f } },
    { npc::NPC_GUARD,    0x5EEDC3u, { { WELL_X, WELL_Z }, 8.5f,  1.3f, 1.5f, 11.f, 8.5f } },
};
struct Stander { u16 type; u32 seed; glm::vec2 p; };
const Stander STANDERS[] = {
    { npc::NPC_QUEST_GIVER, 0x5EEDD5u, { 46.8f, 48.4f } },
    { npc::NPC_TRADER,      0x5EEDE9u, { 38.2f, 53.6f } },
};

/// Удар героя: замах к −1 и проводка к +1 (как у combat::SwingState).
f32 heroSwing(const f32* hits, u32 n, f32 L, f32 windup, f32 follow) {
    for (u32 i = 0; i < n; ++i) {
        const f32 h = hits[i];
        if (L >= h - windup && L < h) {
            const f32 left = (h - L) / windup;
            return -(1.f - left * left);
        }
        if (L >= h && L < h + follow) return 1.f - (L - h) / follow;
    }
    return 0.f;
}

f32 flashAfter(const f32* hits, u32 n, f32 L) {
    f32 f = 0.f;
    for (u32 i = 0; i < n; ++i)
        if (L >= hits[i] && L < hits[i] + 0.25f) f = std::max(f, 1.f - (L - hits[i]) / 0.25f);
    return f;
}

/// Ход между площадками: ровно в переход камеры, с разгоном и
/// торможением. Путь — от него фаза шага.
struct Walk { glm::vec2 p; f32 walked; f32 speed; f32 yaw; };
Walk walkBetween(glm::vec2 a, glm::vec2 b, f32 s01, f32 T) {
    const f32 u = smooth(s01);
    const f32 len = glm::length(b - a);
    Walk w;
    w.p = glm::mix(a, b, u);
    w.walked = len * u;
    // Производная smoothstep: 6s(1−s).
    w.speed = len * 6.f * s01 * (1.f - s01) / T;
    w.yaw = yawTo(a, b);
    return w;
}

/// Предмет в полёте от `a` к `b`: подскок дугой.
glm::vec3 flight(const glm::vec3& a, const glm::vec3& b, f32 s01, f32 hop) {
    const f32 u = smooth(s01);
    glm::vec3 p = glm::mix(a, b, u);
    p.y += hop * 4.f * s01 * (1.f - s01);
    return p;
}

} // namespace

// ============================================================
// Правки мира
// ============================================================

i32 groundIn(const VoxelFn& voxel, i32 surface, i32 x, i32 z) {
    const auto& reg = world::blocks();
    const i32 top = std::min(world::CHUNK_SIZE_Y - 1, surface + GROUND_REACH);
    for (i32 y = top; y > 0; --y)
        if (reg.isSolid(voxel(x, y, z))) return y;
    return surface;
}

Edits buildEdits() {
    using namespace world;
    Edits e;

    // ---- Скала с рудой ----
    //
    // Слоями, сужаясь кверху, с руд­ными гнёздами на грани к герою.
    // Под каждым столбцом скала досыпается камнем до земли: луг здесь
    // гуляет на блок, и без досыпки край скалы висел бы в воздухе.
    auto put = [&](i32 x, i32 y, i32 z, u16 b) { e.blocks.push_back({ x, y, z, b, Edit::Mode::At }); };
    auto rock = [&](i32 x, i32 z, i32 top) {
        e.blocks.push_back({ x, top, z, STONE, Edit::Mode::FillTo });
    };
    for (i32 z = ROCK_Z0; z <= ROCK_Z1; ++z)
        for (i32 x = ROCK_X0; x <= ROCK_X1; ++x) {
            const bool edgeX = x == ROCK_X0 || x == ROCK_X1;
            const bool back  = z == ROCK_Z1;
            i32 top = ROCK_BASE + 2;
            if (edgeX) top = ROCK_BASE + 1;
            if (!edgeX && z >= ROCK_Z0 + 1 && z <= ROCK_Z1 - 1) top = ROCK_BASE + 3;
            if (x == 16 && z == 2) top = ROCK_BASE + 4;
            if (edgeX && back) continue;   // скруглённые задние углы
            rock(x, z, top);
        }
    // Руда: железо на уровне груди (его и добывают), железо и золото
    // пониже и сбоку — чтобы жила читалась жилой, а не одним блоком.
    put(MINE_BLOCK.x, MINE_BLOCK.y, MINE_BLOCK.z, IRON_ORE);
    put(15, ROCK_BASE + 1, ROCK_Z0, IRON_ORE);
    put(17, ROCK_BASE + 1, ROCK_Z0, GOLD_ORE);
    put(16, ROCK_BASE + 3, ROCK_Z0 + 1, IRON_ORE);
    // Осыпь щебня у подножия: оттуда кремень.
    for (const glm::ivec2 g2 : { glm::ivec2{ 13, 1 }, glm::ivec2{ 19, 2 }, glm::ivec2{ 13, 3 },
                                 glm::ivec2{ 19, 0 } })
        e.blocks.push_back({ g2.x, 0, g2.y, GRAVEL, Edit::Mode::Top });

    // ---- Стол предметов ----
    //
    // Столешница из досок на ножках из бревна. Предметы парят над
    // ней — так они лежат в игре.
    for (i32 x = BENCH_X0; x <= BENCH_X1; ++x) {
        put(x, BENCH_Y, BENCH_Z, PLANK);
        if (x == BENCH_X0 || x == BENCH_X1 || x == (BENCH_X0 + BENCH_X1) / 2)
            e.blocks.push_back({ x, BENCH_Y - 1, BENCH_Z, WOOD, Edit::Mode::FillTo });
    }

    // ---- Расчистки ----
    //
    // Площадки на лугу: дерево посреди стада или за спиной героя
    // закрывало бы кадр. Деревня и лес не расчищаются — их и
    // показывают.
    e.clearings.push_back({ 7, -9, 25, 7 });      // скала
    e.clearings.push_back({ 24, -7, 35, 4 });     // ремесло
    e.clearings.push_back({ 37, -7, 57, 8 });     // стол предметов
    e.clearings.push_back({ 54, -16, 82, 6 });    // луг со стадом
    e.clearings.push_back({ 66, 5, 80, 17 });     // поединок
    return e;
}

void applyEdits(const Edits& e, const world::ChunkCoord& coord, world::Chunk& chunk) {
    using namespace world;
    const i32 bx = coord.x * CHUNK_SIZE, bz = coord.z * CHUNK_SIZE;

    for (const Clearing& c : e.clearings) {
        const i32 x0 = std::max(c.x0, bx), x1 = std::min(c.x1, bx + CHUNK_SIZE - 1);
        const i32 z0 = std::max(c.z0, bz), z1 = std::min(c.z1, bz + CHUNK_SIZE - 1);
        for (i32 z = z0; z <= z1; ++z)
            for (i32 x = x0; x <= x1; ++x)
                for (i32 y = 1; y < CHUNK_SIZE_Y; ++y) {
                    u16& v = chunk.voxels[chunkIndex(x - bx, y, z - bz)];
                    if (v == TRUNK || v == CACTUS_CORE) v = AIR;
                }
    }
    const auto& reg = blocks();
    for (const Edit& ed : e.blocks) {
        if (ed.x < bx || ed.x >= bx + CHUNK_SIZE || ed.z < bz || ed.z >= bz + CHUNK_SIZE) continue;
        const i32 lx = ed.x - bx, lz = ed.z - bz;
        if (ed.mode == Edit::Mode::At) {
            if (ed.y <= 0 || ed.y >= CHUNK_SIZE_Y) continue;
            chunk.voxels[chunkIndex(lx, ed.y, lz)] = ed.block;
            continue;
        }
        // Верх столбца — по самим вокселям: первый твёрдый сверху.
        i32 top = CHUNK_SIZE_Y - 1;
        while (top > 0 && !reg.isSolid(chunk.voxels[chunkIndex(lx, top, lz)])) --top;
        if (ed.mode == Edit::Mode::Top) {
            if (top > 0) chunk.voxels[chunkIndex(lx, top, lz)] = ed.block;
        } else {
            for (i32 y = top + 1; y <= ed.y && y < CHUNK_SIZE_Y; ++y)
                chunk.voxels[chunkIndex(lx, y, lz)] = ed.block;
        }
    }
}

// ============================================================
// Сцена во времени
// ============================================================

void Scene::init(const GroundFn& ground) {
    ground_ = ground;
    heights_.clear();
    mineTarget_ = MINE_BLOCK;
    timed_.clear();

    const f32 total = totalDuration();
    // Руда стоит до удара, который её разбивает, и возвращается с
    // началом нового круга: ролик по кругу — тот же ролик.
    timed_.push_back({ MINE_BLOCK, world::AIR, world::IRON_ORE, 0.f,
                       beatStart(Beat::Mining) + MINE_BREAK });
    // Ночные факелы зажигаются по одному, пока камера подлетает, и
    // гаснут, когда она улетает.
    const f32 night = beatStart(Beat::Night);
    for (u32 i = 0; i < 4; ++i) {
        const glm::ivec2 p = NIGHT_TORCHES[i];
        const i32 g = ground ? ground(p.x, p.y) : 51;
        timed_.push_back({ { p.x, g + 1, p.y }, world::AIR, world::TORCH,
                           night + 0.6f + 0.5f * (f32)i,
                           std::min(total, night + beatHold(Beat::Night) + flightAfter(Beat::Night) * 0.5f) });
    }
    ready_ = true;
}

f32 Scene::footY(f32 x, f32 z) const {
    if (!ground_) return 51.f;
    const i32 ix = (i32)std::floor(x), iz = (i32)std::floor(z);
    const u64 key = ((u64)(u32)ix << 32) | (u32)iz;
    auto it = heights_.find(key);
    if (it != heights_.end()) return (f32)(it->second + 1);
    const i32 g = ground_(ix, iz);
    // Неизвестное (−1: чанка ещё нет) не запоминаем — спросим снова.
    if (g >= 0) heights_.emplace(key, g);
    return (f32)(g + 1);
}

MiningView Scene::mining(f32 t) const {
    MiningView m;
    const f32 L = local(Beat::Mining, std::fmod(std::max(t, 0.f), totalDuration()));
    if (L < MINE_BEGIN || L >= MINE_BREAK) return m;
    m.active = true;
    m.block = mineTarget_;
    m.blockType = world::IRON_ORE;
    m.progress = clamp01((L - MINE_BEGIN) / (MINE_BREAK - MINE_BEGIN));
    // player::Mining::hitTimer: сколько осталось до следующего удара.
    const f32 since = std::fmod(L - MINE_BEGIN, MINE_PERIOD);
    m.hitTimer = MINE_PERIOD - since;
    return m;
}

void Scene::events(f32 t0, f32 t1, std::vector<Event>& out) const {
    if (!(t1 > t0)) return;
    auto crossed = [&](f32 at) { return at > t0 && at <= t1; };
    const f32 M = beatStart(Beat::Mining);

    // ---- Добыча: крошка с каждого удара, щепа при сломе ----
    for (f32 h = MINE_BEGIN; h < MINE_BREAK - 1e-3f; h += MINE_PERIOD)
        if (crossed(M + h)) {
            Event e; e.kind = Event::Kind::Chip; e.block = mineTarget_;
            e.blockType = world::IRON_ORE; e.dir = { 0.f, 0.f, -1.f };
            out.push_back(e);
        }
    if (crossed(M + MINE_BREAK)) {
        Event e; e.kind = Event::Kind::Break; e.block = mineTarget_;
        e.blockType = world::IRON_ORE;
        out.push_back(e);
    }

    // ---- Ремесло: вспышка там, где сошлись материалы ----
    const f32 C = beatStart(Beat::Crafting);
    if (crossed(C + CRAFT_MERGE)) {
        Event e; e.kind = Event::Kind::Pop;
        e.pos = { CRAFT_C.x, footY(CRAFT_C.x, CRAFT_C.y) + 0.8f, CRAFT_C.y };
        out.push_back(e);
    }

    // ---- Бой: раны и гибель скелета ----
    const f32 K = beatStart(Beat::Combat);
    for (f32 h : HERO_HITS)
        if (crossed(K + h)) {
            Event e; e.kind = h >= FOE_DEATH ? Event::Kind::Death : Event::Kind::Wound;
            e.pos = { DUEL_FOE.x, footY(DUEL_FOE.x, DUEL_FOE.y) + 1.1f, DUEL_FOE.y };
            e.dir = { 1.f, 0.35f, 0.f };
            e.actor = KEY_FOE;
            out.push_back(e);
        }

    // ---- Ночь: искры, когда загорается факел ----
    for (const TimedVoxel& tv : timed_)
        if (tv.during == world::TORCH && crossed(tv.from)) {
            Event e; e.kind = Event::Kind::Pop;
            e.pos = glm::vec3(tv.pos) + glm::vec3(0.5f, 0.45f, 0.5f);
            out.push_back(e);
        }
}

void Scene::actors(f32 t, std::vector<Actor>& out) const {
    out.clear();
    const f32 total = totalDuration();
    t = std::fmod(std::max(t, 0.f), total);

    auto feet = [&](glm::vec2 p) { return glm::vec3(p.x, footY(p.x, p.y), p.y); };

    // ================= Герой =================
    {
        Actor h;
        h.kind = ActorKind::Hero;
        h.key = KEY_HERO;
        h.weapon = combat::WEAPON_NONE;

        const f32 M = beatStart(Beat::Mining);
        const f32 C = beatStart(Beat::Crafting);
        const f32 I = beatStart(Beat::Items), Ih = beatHold(Beat::Items);
        const f32 K = beatStart(Beat::Combat), Kh = beatHold(Beat::Combat);
        const f32 N = beatStart(Beat::Night);
        // Пройденный путь копится от площадки к площадке: фаза шага не
        // прыгает, когда герой трогается с места.
        const f32 leg1 = glm::length(CRAFT_STAND - MINE_STAND);
        const f32 leg2 = leg1 + glm::length(ITEMS_STAND - CRAFT_STAND);
        const f32 leg3 = leg2 + glm::length(DUEL_HERO - ITEMS_STAND);

        glm::vec2 p = MINE_STAND;
        h.yaw = yawTo(MINE_STAND, { MINE_STAND.x, (f32)ROCK_Z0 + 0.5f });
        h.held = items::ITEM_STONE_PICKAXE;

        if (t < M + MINE_LEAVE) {
            // У скалы: бьёт руду.
            const f32 L = t - M;
            if (L >= MINE_BEGIN && L < MINE_BREAK) {
                const f32 u = std::fmod(L - MINE_BEGIN, MINE_PERIOD) / MINE_PERIOD;
                h.attack = u < 0.45f ? -(1.f - (1.f - u / 0.45f) * (1.f - u / 0.45f))
                                     : 1.f - (u - 0.45f) / 0.55f;
            }
        } else if (t < C) {
            // К ремеслу — с пустыми руками: оно показывает, с чего
            // начинают, а начинают ни с чем.
            const f32 a = M + MINE_LEAVE, b = C;
            const Walk w = walkBetween(MINE_STAND, CRAFT_STAND, (t - a) / (b - a), b - a);
            p = w.p; h.walked = w.walked; h.speed = w.speed; h.yaw = w.yaw;
            h.held = items::ITEM_NONE;
        } else if (t < C + CRAFT_LEAVE) {
            p = CRAFT_STAND;
            h.walked = leg1;
            h.yaw = yawTo(CRAFT_STAND, CRAFT_C);
            h.held = (t - C) >= CRAFT_TAKEN ? items::ITEM_FLINT_PICKAXE : items::ITEM_NONE;
        } else if (t < I + ITEMS_ARRIVE) {
            const f32 a = C + CRAFT_LEAVE, b = I + ITEMS_ARRIVE;
            const Walk w = walkBetween(CRAFT_STAND, ITEMS_STAND, (t - a) / (b - a), b - a);
            p = w.p; h.walked = w.walked + leg1;
            h.speed = w.speed; h.yaw = w.yaw;
            h.held = items::ITEM_FLINT_PICKAXE;
        } else if (t < I + Ih + flightAfter(Beat::Items) * 0.5f) {
            p = ITEMS_STAND;
            h.walked = leg2;
            h.yaw = yawTo(ITEMS_STAND, { 46.f, (f32)BENCH_Z + 0.5f });
            h.held = items::ITEM_FLINT_PICKAXE;
        } else if (t < K - flightInto(Beat::Combat) * 0.5f) {
            // Через луг к поединку — за спиной у стада. На полпути
            // кирка сменяется мечом.
            const f32 a = I + Ih + flightAfter(Beat::Items) * 0.5f;
            const f32 b = K - flightInto(Beat::Combat) * 0.5f;
            const Walk w = walkBetween(ITEMS_STAND, DUEL_HERO, (t - a) / (b - a), b - a);
            p = w.p; h.walked = w.walked + leg2; h.speed = w.speed; h.yaw = w.yaw;
            const bool armed = (t - a) > (b - a) * 0.5f;
            h.weapon = armed ? combat::WEAPON_IRON_SWORD : combat::WEAPON_NONE;
            h.held = armed ? items::ITEM_NONE : items::ITEM_FLINT_PICKAXE;
        } else if (t < K + Kh) {
            // Поединок со скелетом.
            const f32 L = t - K;
            p = DUEL_HERO;
            // Уклон в сторону от второго удара скелета — и обратно.
            if (L >= 4.75f && L < 6.0f) {
                const f32 out01 = smooth((L - 4.75f) / 0.25f);
                const f32 back01 = smooth((L - 5.6f) / 0.4f);
                p.y += 1.4f * (out01 - back01);
                h.walked = leg3 + 1.4f * (out01 + back01);
                h.speed = (L < 5.0f || L >= 5.6f) ? 4.f : 0.f;
            }
            h.weapon = combat::WEAPON_IRON_SWORD;
            h.held = items::ITEM_NONE;
            h.attack = heroSwing(HERO_HITS, 5, L, HERO_WINDUP, HERO_FOLLOW);
            // Защита поднята навстречу первому удару скелета.
            h.guard = smooth((L - 1.0f) / 0.2f) - smooth((L - 1.7f) / 0.2f);
            if (h.walked == 0.f) h.walked = leg3 + (L >= 6.0f ? 2.8f : 0.f);
            glm::vec2 foe = DUEL_FOE;
            h.yaw = yawTo(p, foe);
        } else if (t < N - flightInto(Beat::Night) * 0.5f) {
            // Бегом к колодцу, пока идёт дождь: к ночи герой там. Меч —
            // в ножны, в руку — факел.
            const f32 a = K + Kh, b = N - flightInto(Beat::Night) * 0.5f;
            const Walk w = walkBetween(DUEL_HERO, WELL_STAND, (t - a) / (b - a), b - a);
            p = w.p; h.walked = w.walked + leg3 + 2.8f; h.speed = w.speed; h.yaw = w.yaw;
            const bool lit = (t - a) > (b - a) * 0.3f;
            h.weapon = lit ? combat::WEAPON_NONE : combat::WEAPON_IRON_SWORD;
            h.held = lit ? items::ITEM_TORCH : items::ITEM_NONE;
        } else {
            // Ночь и дальше: у колодца с факелом.
            p = WELL_STAND;
            h.yaw = yawTo(WELL_STAND, { WELL_X, WELL_Z });
            h.held = items::ITEM_TORCH;
        }
        h.pos = feet(p);
        out.push_back(h);
    }

    // ================= Жители =================
    u32 k = 0;
    for (const Walker& w : STROLLERS) {
        const LoopPose lp = onLoop(w.loop, t);
        Actor a;
        a.kind = ActorKind::Npc;
        a.key = KEY_NPC + k++;
        a.type = w.type;
        a.seed = w.seed;
        a.pos = feet(lp.p);
        a.yaw = lp.yaw;
        a.walked = lp.walked;
        a.speed = lp.speed;
        out.push_back(a);
    }
    for (const Stander& s : STANDERS) {
        Actor a;
        a.kind = ActorKind::Npc;
        a.key = KEY_NPC + k++;
        a.type = s.type;
        a.seed = s.seed;
        a.pos = feet(s.p);
        a.yaw = yawTo(s.p, { WELL_X, WELL_Z });
        out.push_back(a);
    }

    // ================= Стадо =================
    k = 0;
    for (const Grazer& g : HERD) {
        const LoopPose lp = onLoop(g.loop, t);
        Actor a;
        a.kind = ActorKind::Mob;
        a.key = KEY_MOB + k++;
        a.type = g.mob;
        a.pos = feet(lp.p);
        a.yaw = lp.yaw;
        a.walked = lp.walked;
        a.speed = lp.speed;
        out.push_back(a);
    }

    // ================= Скелет на поединке =================
    {
        const f32 K = beatStart(Beat::Combat);
        const f32 L = t - K;
        if (L >= FOE_ARRIVE && L < FOE_DEATH + DEATH_LEN) {
            Actor a;
            a.kind = ActorKind::Mob;
            a.key = KEY_FOE;
            a.type = mobs::MOB_SKELETON;
            f32 x = DUEL_FOE.x;
            f32 z = DUEL_FOE.y;
            // Приходит с востока, из-за края луга.
            if (L < FOE_READY) {
                const f32 u = smooth((L - FOE_ARRIVE) / (FOE_READY - FOE_ARRIVE));
                x = glm::mix(FOE_FROM.x, DUEL_FOE.x, u);
                z = glm::mix(FOE_FROM.y, DUEL_FOE.y, u);
            }
            // Подходит, отшатывается от парирования, отлетает от ударов.
            x -= 0.6f * smooth(L / 0.8f);
            x += 0.35f * smooth((L - FOE_HITS[0]) / 0.25f);
            for (f32 hh : HERO_HITS) x += 0.35f * smooth((L - hh) / 0.25f);
            x -= 0.9f * smooth((L - 3.8f) / 0.5f);    // снова сходится
            x -= 0.7f * smooth((L - 5.8f) / 0.4f);
            const glm::vec2 p{ x, z };
            a.pos = feet(p);
            a.walked = glm::length(p - FOE_FROM);
            if (L < FOE_READY) {
                const f32 s01 = (L - FOE_ARRIVE) / (FOE_READY - FOE_ARRIVE);
                a.speed = glm::length(DUEL_FOE - FOE_FROM) * 6.f * s01 * (1.f - s01)
                        / (FOE_READY - FOE_ARRIVE);
            }
            // Смотрит на героя.
            glm::vec2 hero = DUEL_HERO;
            if (L >= 4.75f && L < 6.0f)
                hero.y += 1.4f * (smooth((L - 4.75f) / 0.25f) - smooth((L - 5.6f) / 0.4f));
            a.yaw = yawTo(p, hero);
            // Замах — полями SwingState: рендер берёт позу из них.
            for (f32 fh : FOE_HITS) {
                if (L >= fh - FOE_WINDUP && L < fh) {
                    a.swingTotal = FOE_WINDUP;
                    a.swingLeft = fh - L;
                } else if (L >= fh && L < fh + combat::SWING_FOLLOW_TIME) {
                    a.swingFollow = 1.f - (L - fh) / combat::SWING_FOLLOW_TIME;
                }
            }
            a.flash = flashAfter(HERO_HITS, 5, L);
            if (L >= FOE_DEATH) { a.death = std::max(0.001f, L - FOE_DEATH); a.swingLeft = 0.f; a.swingFollow = 0.f; }
            out.push_back(a);
        }
    }

    // ================= Стол предметов =================
    for (u32 i = 0; i < BENCH_COUNT; ++i) {
        Actor a;
        a.kind = ActorKind::Pickup;
        a.key = KEY_BENCH + i;
        a.type = BENCH_ITEMS[i];
        a.pos = { (f32)BENCH_X0 + 0.5f + (f32)i, (f32)BENCH_Y + 1.f, (f32)BENCH_Z + 0.5f };
        a.yaw = (f32)i * 0.9f;
        out.push_back(a);
    }

    // ================= Добытая руда =================
    {
        const f32 L = t - beatStart(Beat::Mining);
        const glm::vec3 from = glm::vec3(mineTarget_) + glm::vec3(0.5f, 0.2f, 0.5f);
        const glm::vec3 hover = from + glm::vec3(0.f, 0.2f, -0.7f);
        const glm::vec3 hand = feet(MINE_STAND) + glm::vec3(0.f, 1.0f, 0.f);
        if (L >= MINE_BREAK && L < MINE_BREAK + 1.5f) {
            Actor a;
            a.kind = ActorKind::Pickup;
            a.key = KEY_ORE;
            a.type = items::ITEM_IRON_ORE;
            const f32 s = L - MINE_BREAK;
            if (s < 0.5f)       a.pos = flight(from, hover, s / 0.5f, 0.7f);
            else if (s < 1.0f)  a.pos = hover;
            else                a.pos = flight(hover, hand, (s - 1.0f) / 0.5f, 0.2f);
            out.push_back(a);
        }
    }

    // ================= Ремесло =================
    {
        const f32 C = beatStart(Beat::Crafting);
        const f32 L = t - C;
        const glm::vec3 c = feet(CRAFT_C);
        struct Mat { u16 item; glm::vec2 off; };
        static const Mat MATS[] = {
            { items::ITEM_STICK,  { -0.8f,  0.3f } },
            { items::ITEM_STICK,  {  0.8f,  0.2f } },
            { items::ITEM_FLINT,  { -0.5f, -0.6f } },
            { items::ITEM_FLINT,  {  0.5f, -0.7f } },
            { items::ITEM_LEAVES, {  0.0f,  0.8f } },
        };
        if (L >= -flightInto(Beat::Crafting) && L < CRAFT_MERGE) {
            u32 i = 0;
            for (const Mat& m : MATS) {
                Actor a;
                a.kind = ActorKind::Pickup;
                a.key = KEY_MATERIALS + i++;
                a.type = m.item;
                glm::vec3 p = c + glm::vec3(m.off.x, 0.f, m.off.y);
                if (L >= CRAFT_GATHER) {
                    // Поднимаются и сходятся по спирали к середине.
                    const f32 s = smooth((L - CRAFT_GATHER) / (CRAFT_MERGE - CRAFT_GATHER));
                    const f32 ang = s * 2.4f;
                    const glm::vec2 r = glm::vec2(m.off.x * std::cos(ang) - m.off.y * std::sin(ang),
                                                  m.off.x * std::sin(ang) + m.off.y * std::cos(ang))
                                        * (1.f - s);
                    p = c + glm::vec3(r.x, 0.8f * s, r.y);
                }
                a.pos = p;
                out.push_back(a);
            }
        }
        if (L >= CRAFT_MERGE && L < CRAFT_TAKEN) {
            Actor a;
            a.kind = ActorKind::Pickup;
            a.key = KEY_CRAFTED;
            a.type = items::ITEM_FLINT_PICKAXE;
            const glm::vec3 up = c + glm::vec3(0.f, 0.8f, 0.f);
            const glm::vec3 hand = feet(CRAFT_STAND) + glm::vec3(0.f, 1.0f, 0.f);
            a.pos = L < CRAFT_FLY ? up : flight(up, hand, (L - CRAFT_FLY) / (CRAFT_TAKEN - CRAFT_FLY), 0.3f);
            out.push_back(a);
        }
    }

    // ================= Кость со скелета =================
    {
        const f32 L = t - beatStart(Beat::Combat);
        const f32 dropAt = FOE_DEATH + 0.4f;
        if (L >= dropAt && L < dropAt + 1.6f) {
            Actor a;
            a.kind = ActorKind::Pickup;
            a.key = KEY_BONE;
            a.type = items::ITEM_BONE;
            // Где упал скелет: после всех отлётов.
            glm::vec2 fp = DUEL_FOE;
            fp.x += -0.6f + 0.35f + 0.35f * 5.f - 0.9f - 0.7f;
            const glm::vec3 from = feet(fp) + glm::vec3(0.f, 0.9f, 0.f);
            const glm::vec3 rest = feet(fp) + glm::vec3(-0.3f, 0.f, 0.f);
            const glm::vec3 hand = feet(DUEL_HERO) + glm::vec3(0.f, 1.0f, 0.f);
            const f32 s = L - dropAt;
            if (s < 0.5f)      a.pos = flight(from, rest, s / 0.5f, 0.5f);
            else if (s < 1.1f) a.pos = rest;
            else               a.pos = flight(rest, hand, (s - 1.1f) / 0.5f, 0.2f);
            out.push_back(a);
        }
    }
}

} // namespace present
