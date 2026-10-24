/**
 * @file autopilot.cpp
 * @brief Презентация: герой — игрок под автопилотом (DECISIONS Р22).
 */
#include "autopilot.h"
#include "scene.h"
#include "../world/chunk_manager.h"
#include "../world/block_types.h"
#include "../world/ai/pathfinding.h"
#include "../ecs/components.h"
#include "../ecs/registry.h"
#include "../items/inventory.h"
#include "../items/item_def.h"
#include "../crafting/recipe.h"
#include "../mobs/mob_ai.h"
#include "../mobs/mob_def.h"
#include "../player/player.h"
#include <algorithm>
#include <cmath>

namespace present {

namespace {

/// Ближе — уже на месте.
constexpr f32 ARRIVE = 0.6f;
/// Пришедший — на месте, пока не отошёл дальше этого: остановка с
/// шага на пару ладоней сносит его вперёд, и без запаса он то стоял
/// бы, то шёл, — ни смастерить, ни выложить.
constexpr f32 ARRIVE_LEAVE = 1.2f;
/// Ближе — сбавить шаг, как сбавляет игрок, подходя к месту.
constexpr f32 SLOW_FROM = 2.f;
/// Дальше — бегом.
constexpr f32 SPRINT_FROM = 8.f;
/// Столько стоять на месте, идя, — и прыгнуть: уступ или куст.
constexpr f32 STUCK_JUMP = 0.45f;
/// Достаёт ли рука блок: тот же предел, что у прицела игрока.
constexpr f32 REACH = 4.5f;
/// Сколько факелов ставит герой у колодца за ночь.
constexpr u32 NIGHT_TORCHES = 3;
/// Предметы на стол — рядком: шаг между ними и с какого расстояния от
/// середины столешницы герой бросает (брошенное ложится на 1,4 дальше).
constexpr f32 LAY_STEP = 0.8f;
constexpr f32 LAY_REACH = 1.2f;
/// Сколько тварей за кадр поединка и сколько ждать следующую: одну
/// герой одолевает за пару секунд, а поединок идёт весь кадр.
constexpr u32 DUEL_FOES = 3;
constexpr f32 DUEL_PAUSE = 1.5f;

/// Кирка из кадра «ремесло» — её рецепт и ищется.
constexpr u16 CRAFTED_TOOL = items::ITEM_FLINT_PICKAXE;

const crafting::Recipe* craftRecipe() {
    for (const crafting::Recipe& r : crafting::recipes().all())
        if (r.output.itemId == CRAFTED_TOOL) return &r;
    return nullptr;
}

/// Своё место у задачи: у кадра без места — нет.
bool placeOf(Beat b, const glm::vec3& well, glm::vec2& out) {
    switch (b) {
        case Beat::Mining:   out = MINE_STAND;  return true;
        case Beat::Crafting: out = CRAFT_STAND; return true;
        case Beat::Items:    out = itemsStand(); return true;
        case Beat::Combat:   out = DUEL_HERO;   return true;
        // У колодца, у края его площадки: факелы встают вокруг героя.
        case Beat::Night:    out = { well.x - 3.5f, well.z - 2.5f }; return true;
        default:             return false;
    }
}

u32 countOf(const items::Inventory& inv, u16 item) {
    u32 n = 0;
    for (const items::ItemStack& s : inv.slots)
        if (s.itemId == item) n += s.count;
    return n;
}

/// Положить в сумку, чего в ней не хватает до `want`.
void topUp(items::Inventory& inv, u16 item, u16 want) {
    const u32 have = countOf(inv, item);
    if (have < want) inv.addItem(item, (u16)(want - have));
}

/// Сколько штук в сумке, не считая пояса.
u32 inBag(const items::Inventory& inv, u16 item) {
    u32 n = 0;
    for (u32 i = 0; i < items::INV_HOTBAR_OFFSET; ++i)
        if (inv.at(i).itemId == item) n += inv.at(i).count;
    return n;
}

/// Тварь, что напала на героя: враждебная, в бою с ним и рядом.
ecs::Entity attackerOf(ecs::Registry& reg, const player::Player& hero) {
    constexpr f32 NEAR = 5.f;
    const glm::vec3 p = hero.controller.state().position;
    ecs::Entity best{};
    f32 bestD2 = NEAR * NEAR;
    auto& pool = reg.pool<mobs::MobAI>();
    for (usize i = 0; i < pool.size(); ++i) {
        const ecs::Entity e = pool.entityAt((u32)i);
        const mobs::MobAI* ai = pool.get(e);
        const auto* ag = reg.get<ecs::AIAgent>(e);
        const auto* tf = reg.get<ecs::Transform>(e);
        if (!ai || !ag || !tf || ai->target != hero.entity()) continue;
        if (ag->state != ecs::AIAgent::Chase && ag->state != ecs::AIAgent::Attack) continue;
        const glm::vec3 d = tf->position - p;
        const f32 d2 = d.x * d.x + d.z * d.z;
        if (d2 < bestD2) { bestD2 = d2; best = e; }
    }
    return best;
}

} // namespace

void Autopilot::restock(items::Inventory& inv) {
    for (u32 i = 0; i < BENCH_COUNT; ++i)
        if (inBag(inv, BENCH_ITEMS[i]) == 0) inv.addItem(BENCH_ITEMS[i], 1);
    if (const crafting::Recipe* r = craftRecipe())
        for (const crafting::RecipeIngredient& in : r->inputs) topUp(inv, in.itemId, in.count);
}

void Autopilot::equip(world::ChunkManager& world, ecs::Registry& reg, player::Player& hero) {
    auto* inv = reg.get<items::Inventory>(hero.entity());
    if (!inv) return;
    *inv = items::Inventory{};
    inv->hotbarSlot(SLOT_PICKAXE) = items::ItemStack{ items::ITEM_IRON_PICKAXE, 1 };
    inv->hotbarSlot(SLOT_SWORD)   = items::ItemStack{ items::ITEM_IRON_SWORD, 1 };
    inv->hotbarSlot(SLOT_TORCH)   = items::ItemStack{ items::ITEM_TORCH, 32 };
    restock(*inv);
    // Герой ролика — обученный боец: защита у него есть, иначе
    // «закрывается на замах» в поединке не случилось бы — блок
    // поднимается, только когда способность получена (Player::update).
    if (auto* ab = reg.get<progression::Abilities>(hero.entity()))
        ab->grant(progression::ABILITY_GUARD);
    // Меч — в руку, как касанием его ячейки на поясе.
    player::ScreenAction a;
    a.kind = player::ScreenActionKind::TapHotbar;
    a.slot = SLOT_SWORD;
    player::perform({ reg, world }, hero, a);
}

void Autopilot::begin(Beat beat) {
    beat_ = beat;
    sprint_ = true;
    arrived_ = false;
    crafted_ = false;
    laid_ = 0;
    spots_ = 0;
    torches_ = 0;
    timer_ = 0.f;
    foes_ = 0;
    calm_ = 0.f;
}

bool Autopilot::walkTo(world::ChunkManager& world, const player::Player& hero, glm::vec2 goal, f32 dt,
                       player::PlayerCommand& c) {
    const glm::vec3 p = hero.controller.state().position;
    const glm::vec2 d{ goal.x - p.x, goal.y - p.z };
    const f32 dist = std::sqrt(d.x * d.x + d.y * d.y);
    if (dist < (arrived_ ? ARRIVE_LEAVE : ARRIVE)) {
        arrived_ = true;
        stuck_ = 0.f;
        lastPos_ = p;
        path_.clear();
        return true;
    }
    arrived_ = false;

    // Путь — тем же поиском, что у жителей и тварей: прямая через дом
    // или куст упиралась бы в стену. Ищется заново, когда цель
    // сдвинулась, путь кончился или герой застрял.
    pathAge_ += dt;
    const bool moved = std::fabs(goal.x - pathGoal_.x) + std::fabs(goal.y - pathGoal_.y) > 1.5f;
    if (path_.empty() || moved || stuck_ > 1.2f || (pathAge_ > 2.f && pathIndex_ >= path_.size())) {
        pathGoal_ = goal;
        pathAge_ = 0.f;
        path_.clear();
        pathIndex_ = 0;
        world::ai::MoveParams mp;
        mp.bodyHeight = 1.8f;
        world::VoxelReader rd(world);
        const glm::ivec3 from{ (i32)std::floor(p.x), (i32)std::floor(p.y + 0.1f), (i32)std::floor(p.z) };
        // Цель — место, где можно стоять, ближе всего по высоте к герою.
        glm::ivec3 to{ (i32)std::floor(goal.x), from.y, (i32)std::floor(goal.y) };
        for (i32 k = 0; k <= 24; ++k) {
            const i32 y = from.y + ((k & 1) ? (k + 1) / 2 : -(k / 2));
            if (world::ai::isStandable(rd, to.x, y, to.z, mp)) { to.y = y; break; }
        }
        world::ai::PathResult r = world::ai::findPath(world, from, to, mp, 4000);
        if (r.ok && r.waypoints.size() > 1) {
            world::ai::smoothPath(world, r.waypoints, mp);
            path_ = std::move(r.waypoints);
            pathIndex_ = 1;
        }
    }
    // Путь — по серединам блоков, а место бывает и на углу блока: у
    // последней точки пути — к самому месту, иначе герой встал бы в
    // середину блока рядом и ждал бы, не дойдя.
    glm::vec3 target{ goal.x, p.y, goal.y };
    while (pathIndex_ < path_.size()) {
        const glm::vec3 wp = glm::vec3(path_[pathIndex_]) + glm::vec3(0.5f, 0.f, 0.5f);
        if (glm::length(glm::vec2(wp.x - p.x, wp.z - p.z)) < 0.5f) {
            if (pathIndex_ + 1 < path_.size()) {
                ++pathIndex_;
                continue;
            }
            break;   // последняя точка пройдена — к самому месту
        }
        target = wp;
        break;
    }

    const glm::vec2 t{ target.x - p.x, target.z - p.z };
    c.yaw = std::atan2(t.x, t.y);
    c.pitch = 0.f;
    c.move = { 0.f, std::clamp(dist / SLOW_FROM, 0.35f, 1.f) };
    // Бегом — далеко и с запасом сил, как бегает игрок: выдохшийся
    // герой не поднял бы ни меча, ни кирки (удар стоит выносливости).
    if (dist > SPRINT_FROM && sprint_) {
        const auto* st = hero.registryHandle() ? hero.registryHandle()->get<ecs::Stamina>(hero.entity()) : nullptr;
        if (st && st->current > 0.5f * st->max) c.held |= player::HOLD_SPRINT;
    }
    // Уступ на пути — прыжком, как прыгнул бы игрок.
    const bool stepUp = target.y > p.y + 0.5f && glm::length(t) < 1.6f;
    // Застрял — куст или край на пути: тоже прыжок, а там и новый путь.
    const glm::vec2 went{ p.x - lastPos_.x, p.z - lastPos_.z };
    if (std::sqrt(went.x * went.x + went.y * went.y) < 0.6f * dt) stuck_ += dt;
    else stuck_ = std::max(0.f, stuck_ - dt);
    lastPos_ = p;
    if (stepUp || (stuck_ > STUCK_JUMP && stuck_ < STUCK_JUMP + dt * 1.5f)) {
        c.pressed |= player::PRESS_JUMP;
        c.held |= player::HOLD_JUMP;
    }
    return false;
}

void Autopilot::aimAt(const player::Player& hero, const glm::vec3& at, player::PlayerCommand& c) {
    const glm::vec3 d = at - hero.aimOrigin();
    c.yaw = std::atan2(d.x, d.z);
    c.pitch = std::atan2(d.y, std::sqrt(d.x * d.x + d.z * d.z));
}

void Autopilot::select(const player::Player& hero, u32 slot, PilotOutput& out) {
    const auto* inv = hero.registryHandle() ? hero.registryHandle()->get<items::Inventory>(hero.entity()) : nullptr;
    if (!inv || inv->activeHotbar == slot) return;
    player::ScreenAction a;
    a.kind = player::ScreenActionKind::TapHotbar;
    a.slot = slot;
    out.actions.push_back(a);
}

void Autopilot::think(world::ChunkManager& world, ecs::Registry& reg, player::Player& hero,
                      Beat beat, f32 local, f32 dt, PilotOutput& out) {
    out = PilotOutput{};
    if (beat != beat_) begin(beat);

    // У кадра без своего места — к месту следующего: туда герою идти.
    glm::vec2 goal{ 0.f };
    Beat task = beat;
    for (u32 k = 0; k < (u32)Beat::Count && !placeOf(task, well_, goal); ++k)
        task = (Beat)(((u32)task + 1) % (u32)Beat::Count);
    // У стола место идёт вдоль него вместе с рядом предметов (lay).
    if (task == Beat::Items && beat == Beat::Items) goal.x += (f32)spots_ * LAY_STEP;

    // Поединок: с тварью, где бы она ни была, — не стоя на месте.
    if (task == Beat::Combat && beat == Beat::Combat) {
        duel(world, reg, hero, local, dt, out);
        return;
    }
    // Напали — отбиться, как отбился бы игрок: мир ролика живёт сам
    // (Р22), и волк из леса не ждёт кадра «Бой». Отбился — к делу.
    if (const ecs::Entity attacker = attackerOf(reg, hero); attacker.valid()) {
        select(hero, SLOT_SWORD, out);
        fight(world, reg, hero, attacker, dt, out);
        return;
    }
    if (!walkTo(world, hero, goal, dt, out.cmd)) return;
    if (task != beat) return;   // пришёл заранее — ждёт своего кадра

    switch (beat) {
        case Beat::Mining:   mine(world, hero, out); break;
        case Beat::Crafting: craft(hero, dt, out); break;
        case Beat::Items:    lay(hero, dt, out); break;
        case Beat::Night:    light(world, hero, dt, out); break;
        default: break;
    }
}

// ------------------------------------------------------------
// Добыча: кирка в руке, удар по руде, пока не разобьёт
// ------------------------------------------------------------

void Autopilot::mine(world::ChunkManager& world, player::Player& hero, PilotOutput& out) {
    select(hero, SLOT_PICKAXE, out);
    // Руда на грани скалы — ближняя к руке; кончилась — камень скалы.
    const glm::vec3 eye = hero.aimOrigin();
    glm::ivec3 best{ 0 };
    f32 bestScore = 1e9f;
    for (i32 z = ROCK_Z0; z <= ROCK_Z0 + 1; ++z)
        for (i32 y = ROCK_BASE; y <= ROCK_BASE + 4; ++y)
            for (i32 x = ROCK_X0; x <= ROCK_X1; ++x) {
                const u16 b = world.getVoxel(x, y, z);
                if (b != world::IRON_ORE && b != world::GOLD_ORE && b != world::STONE) continue;
                const f32 d = glm::length(glm::vec3(x + 0.5f, y + 0.5f, z + 0.5f) - eye);
                if (d > REACH) continue;
                const f32 score = d + (b == world::STONE ? 10.f : 0.f);
                if (score < bestScore) { bestScore = score; best = { x, y, z }; }
            }
    if (bestScore > 1e8f) return;
    aimAt(hero, glm::vec3(best) + glm::vec3(0.5f), out.cmd);
    out.cmd.held |= player::HOLD_BREAK;
}

// ------------------------------------------------------------
// Ремесло: кирка из сумки — тем же действием, что кнопкой рецепта
// ------------------------------------------------------------

void Autopilot::craft(player::Player& hero, f32 dt, PilotOutput& out) {
    timer_ += dt;
    auto* inv = hero.registryHandle() ? hero.registryHandle()->get<items::Inventory>(hero.entity()) : nullptr;
    if (!inv) return;
    // Взглянуть на руки: материалы — в сумке.
    out.cmd.pitch = -0.5f;
    out.cmd.yaw = 0.f;
    const crafting::Recipe* r = craftRecipe();
    if (!crafted_ && timer_ > 1.2f && r) {
        // Материалы — то, что герой принёс с собой (реквизит, restock);
        // в новом круге ролика — снова в сумке.
        restock(*inv);
        player::ScreenAction a;
        a.kind = player::ScreenActionKind::Craft;
        a.recipe = r->id;
        out.actions.push_back(a);
        crafted_ = true;
        timer_ = 0.f;
        return;
    }
    // Сделанное — в руку: на свободную ячейку пояса и выбрать её.
    if (crafted_ && timer_ > 0.4f) {
        for (u32 i = 0; i < items::INV_MAIN_SLOTS; ++i)
            if (inv->at(i).itemId == CRAFTED_TOOL) {
                player::ScreenAction m;
                m.kind = player::ScreenActionKind::MoveItem;
                m.slot = i;
                m.dst = (i32)(items::INV_HOTBAR_OFFSET + 3);
                out.actions.push_back(m);
                break;
            }
        if (inv->hotbarSlot(3).itemId == CRAFTED_TOOL) select(hero, 3, out);
    }
}

// ------------------------------------------------------------
// Предметы: выложить на стол из сумки — броском, как игрок
// ------------------------------------------------------------

void Autopilot::lay(player::Player& hero, f32 dt, PilotOutput& out) {
    auto* inv = hero.registryHandle() ? hero.registryHandle()->get<items::Inventory>(hero.entity()) : nullptr;
    if (!inv) return;
    // Бросок — от груди, а прицел третьего лица — от камеры над головой:
    // наведённый на стол сверху, он пускал брошенное вниз, в бок стола.
    // Поэтому — взгляд вровень (прицел от третьего лица и так чуть
    // приподнят), и вплотную к столу: брошенное тормозит и в воздухе и
    // летит от силы полтора блока.
    const glm::vec3 p = hero.controller.state().position;
    const f32 mid = (f32)benchSite().z + 0.5f;
    const f32 side = p.z > mid ? 1.f : -1.f;
    const f32 yaw = std::atan2(0.f, mid - p.z);
    out.cmd.yaw = yaw;
    out.cmd.pitch = 0.f;
    timer_ += dt;
    // Рядком вдоль стола: с каждым предметом — на шаг дальше, и камера,
    // проезжая вдоль стола, видит их по одному, а не кучей.
    const glm::vec2 to{ itemsStand().x + (f32)spots_ * LAY_STEP - p.x, mid + side * LAY_REACH - p.z };
    const f32 off = glm::length(to);
    // Срока «не дольше 2 с к месту» нет: с ним герой, упёршись в угол
    // дома у стола, бросал дальше и обходил угол, взгляд камеры уходил
    // в дом и рывком поднимался на крышу (полный прогон 16 октября
    // 2026). Теперь стол — на месте без построек (benchSite).
    if (off > 0.2f) {
        // Шаг в осях взгляда: вправо (−cos, sin), вперёд (sin, cos).
        const f32 cy = std::cos(yaw), sy = std::sin(yaw);
        const glm::vec2 m{ -to.x * cy + to.y * sy, to.x * sy + to.y * cy };
        out.cmd.move = m / off * std::clamp(off * 1.5f, 0.3f, 0.6f);
        return;
    }
    if (laid_ >= BENCH_COUNT || timer_ < 0.6f) return;
    timer_ = 0.f;
    // Подобранное в прошлом круге — снова в сумке (реквизит, restock).
    if (laid_ == 0) restock(*inv);
    // Следующий предмет, который есть в сумке, а не на поясе: орудия
    // пояса герой из рук не бросает, и место у стола за ними не
    // пропускается.
    while (laid_ < BENCH_COUNT) {
        const u16 item = BENCH_ITEMS[laid_++];
        for (u32 i = 0; i < items::INV_HOTBAR_OFFSET; ++i)
            if (inv->at(i).itemId == item) {
                player::ScreenAction a;
                a.kind = player::ScreenActionKind::DropItem;
                a.slot = i;
                out.actions.push_back(a);
                ++spots_;
                return;
            }
    }
}

// ------------------------------------------------------------
// Бой: тварь приходит сама, герой бьётся и закрывается
// ------------------------------------------------------------

void Autopilot::duel(world::ChunkManager& world, ecs::Registry& reg, player::Player& hero, f32 local, f32 dt,
                     PilotOutput& out) {
    select(hero, SLOT_SWORD, out);
    const bool alive = foe_.valid() && reg.alive(foe_) &&
                       !(reg.get<ecs::AIAgent>(foe_) && reg.get<ecs::AIAgent>(foe_)->state == ecs::AIAgent::Dead);
    // Позвать тварь, когда показ идёт и герой на месте: позванная
    // загодя, она доставалась страже деревни, пока он шёл. Не дошёл за
    // секунду показа — всё равно звать: бой нужен в кадре. Одолел —
    // через паузу следующую.
    if (!alive) {
        calm_ += dt;
        const glm::vec3 at = hero.controller.state().position;
        const bool there = glm::length(glm::vec2(at.x, at.z) - DUEL_HERO) < 3.f;
        if (local >= 0.f && (there || local > 1.f) && foes_ < DUEL_FOES && (foes_ == 0 || calm_ > DUEL_PAUSE)) {
            out.callFoe = true;
            out.foeAt = glm::vec3(DUEL_FOE.x, 0.f, DUEL_FOE.y);
            ++foes_;
            calm_ = 0.f;
        }
    }
    // К месту — бегом, как ко всякому месту; к твари — шагом: силы
    // нужны на удары.
    sprint_ = !alive;
    if (!alive) {
        walkTo(world, hero, DUEL_HERO, dt, out.cmd);
        return;
    }
    fight(world, reg, hero, foe_, dt, out);
}

void Autopilot::fight(world::ChunkManager& world, ecs::Registry& reg, player::Player& hero, ecs::Entity foe,
                      f32 dt, PilotOutput& out) {
    const auto* tf = reg.get<ecs::Transform>(foe);
    if (!tf) return;
    const glm::vec3 p = hero.controller.state().position;
    const glm::vec2 d{ tf->position.x - p.x, tf->position.z - p.z };
    const f32 dist = std::sqrt(d.x * d.x + d.y * d.y);
    if (dist > 2.2f) walkTo(world, hero, { tf->position.x, tf->position.z }, dt, out.cmd);
    // Взгляд — в середину тела твари из той точки, откуда идёт удар
    // (на 1,3 над ступнями, combat::updateCombat): удар ищет цель
    // конусом вдоль прицела, и прицел из точки камеры уводил бы его
    // мимо.
    {
        const auto* col = reg.get<ecs::Collider>(foe);
        const glm::vec3 center = tf->position + glm::vec3(0.f, col ? col->halfExtents.y : 0.9f, 0.f);
        const glm::vec3 d3 = center - (p + glm::vec3(0.f, 1.3f, 0.f));
        out.cmd.yaw = std::atan2(d3.x, d3.z);
        out.cmd.pitch = std::atan2(d3.y, std::sqrt(d3.x * d3.x + d3.z * d3.z));
    }
    // Тварь замахнулась — закрыться; иначе — бить, когда достаёт.
    const auto* ai = reg.get<mobs::MobAI>(foe);
    const bool threat = ai && ai->swing.windupLeft > 0.f && dist < 3.5f;
    timer_ += dt;
    if (threat) {
        out.cmd.held |= player::HOLD_BLOCK;
    } else if (dist < 2.8f && timer_ > 0.45f) {
        out.cmd.pressed |= player::PRESS_ATTACK;
        timer_ = 0.f;
    }
}

// ------------------------------------------------------------
// Ночь: факел в руке, факелы вокруг себя у колодца
// ------------------------------------------------------------

void Autopilot::light(world::ChunkManager& world, player::Player& hero, f32 dt, PilotOutput& out) {
    select(hero, SLOT_TORCH, out);
    timer_ += dt;
    if (torches_ >= NIGHT_TORCHES || timer_ < 1.4f) return;
    // Земля в двух шагах — справа, слева и впереди: факел встаёт на неё.
    static constexpr glm::ivec2 AROUND[NIGHT_TORCHES] = { { 2, 0 }, { -2, 0 }, { 0, 2 } };
    const glm::vec3 p = hero.controller.state().position;
    const glm::ivec2 o = AROUND[torches_];
    const i32 x = (i32)std::floor(p.x) + o.x, z = (i32)std::floor(p.z) + o.y;
    i32 y = (i32)std::floor(p.y) + 2;
    const auto& reg = world::blocks();
    while (y > (i32)std::floor(p.y) - 4 && !reg.isSolid(world.getVoxel(x, y, z))) --y;
    aimAt(hero, glm::vec3(x + 0.5f, (f32)y + 0.95f, z + 0.5f), out.cmd);
    // Прицел доворачивается такт, ставить — следующим.
    if (timer_ > 1.6f) {
        out.cmd.pressed |= player::PRESS_PLACE;
        ++torches_;
        timer_ = 0.f;
    }
}

} // namespace present
