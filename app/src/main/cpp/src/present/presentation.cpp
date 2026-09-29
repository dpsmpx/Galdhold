/**
 * @file presentation.cpp
 * @brief Презентация: ролик по отдельному миру — сцена, герой, камера.
 */
#include "presentation.h"
#include "../world/chunk.h"
#include "../world/block_types.h"
#include "../world/particles.h"
#include "../ecs/components.h"
#include "../combat/components.h"
#include "../combat/guard.h"
#include "../entity/creature_info.h"
#include "../items/inventory.h"
#include "../items/item_pickup.h"
#include "../mobs/mob_ai.h"
#include "../mobs/spawner.h"
#include "../npc/npc_def.h"
#include "../npc/npc_spawner.h"
#include "../core/orientation.h"
#include <algorithm>
#include <cmath>
#include <memory>

namespace present {

namespace {

constexpr f32 TAU = 6.2831853f;

/// Сколько ждать, пока доделаются задачи мира (меши, реки), когда
/// ближний круг уже построен. Дальние чанки могут строиться и
/// дольше — ждать их незачем: они в тумане.
constexpr f32 LOAD_JOBS_MAX_S = 3.f;

/// Земля в столбце мира ролика — по общему правилу сцены (groundIn).
i32 groundOf(world::ChunkManager& w, i32 x, i32 z) {
    world::VoxelReader rd(w);
    const i32 s = rd.surfaceAt(x, z);
    return groundIn([&rd](i32 vx, i32 vy, i32 vz) { return rd.at(vx, vy, vz); }, s, x, z);
}

/// Поставить сущность так, как стоит актёр: место, взгляд, шаг.
///
/// Скорость пишется, хотя никто её не интегрирует: по ней рендер
/// выбирает долю шага в позе (ходьба, бег, стояние).
void placeBody(ecs::Registry& reg, ecs::Entity e, const Actor& a) {
    if (auto* tf = reg.get<ecs::Transform>(e)) tf->position = a.pos;
    if (auto* fc = reg.get<ecs::Facing>(e)) { fc->yaw = a.yaw; fc->moveYaw = a.yaw; }
    if (auto* v = reg.get<ecs::Velocity>(e)) v->linear = orient::forward(a.yaw) * a.speed;
    if (auto* g = reg.get<ecs::Gait>(e))
        g->phase = a.walked / std::max(0.1f, g->stride) * TAU;
}

} // namespace

Presentation::Presentation(i32 viewDistance)
    : world_(std::make_unique<world::ChunkManager>(SCENE_SEED, viewDistance))
{
    // Правки сцены неизменны и живут столько, сколько их держит
    // источник: задачи генерации могут доигрывать и в деструкторе
    // мира, а поля ролика к тому времени уже разрушены.
    auto edits = std::make_shared<const Edits>(buildEdits());
    world_->setChunkDeltaSource([edits](world::ChunkCoord c, world::Chunk& ch) {
        applyEdits(*edits, c, ch);
    });

    // Герой — настоящий игрок в своём реестре: та же модель, та же
    // сумка, та же рука с тем же факелом. Стоит у скалы, пока мир
    // строится.
    hero_.init(reg_, glm::vec3(CENTER_X, 60.f, CENTER_Z));
    precip_.reset();
    world::particles().reset();
    now_ = sample(0.f);
}

Presentation::~Presentation() = default;

void Presentation::forgetAll(const ForgetFn& forget) const {
    if (!forget || !world_) return;
    for (const auto& c : world_->loadedCoords()) forget(c);
}

void Presentation::update(f32 dt) {
    world_->update(glm::vec3(CENTER_X, 64.f, CENTER_Z));

    if (loading_) {
        updateLoading(dt);
        now_ = sample(0.f);
        return;
    }

    // Долгий кадр (приложение сворачивали, система притормозила) не
    // должен проматывать ролик: пропущенное — пропущено, и события,
    // которые в него попали, лучше не показывать, чем показать разом.
    const f32 step = std::clamp(dt, 0.f, 0.1f);
    const f32 total = totalDuration();
    f32 to = t_ + step;
    if (to >= total) {
        // Конец круга: досмотреть события до конца, затем — с начала.
        events_.clear();
        scene_.events(t_, total, events_);
        for (const Event& e : events_) fire(e);
        to -= total;
        t_ = 0.f;
        world::particles().reset();
    }
    advance(t_, to, true);

    precip_.update(*world_, now_.eye, now_.rain, 0.f, glm::vec2(WIND_X, WIND_Z), step);
    world::particles().update(*world_, now_.eye, step);
}

void Presentation::updateLoading(f32 dt) {
    const i32 ccx = (i32)std::floor(CENTER_X / (f32)world::CHUNK_SIZE);
    const i32 ccz = (i32)std::floor(CENTER_Z / (f32)world::CHUNK_SIZE);
    // Не дальше круга, который мир строит сам: при малой дальности
    // прорисовки чанков за ней не будет никогда.
    const i32 R = std::min(LOAD_RADIUS_CHUNKS, std::max(1, world_->viewDistance()));
    u32 total = 0, ready = 0;
    for (i32 dz = -R; dz <= R; ++dz)
        for (i32 dx = -R; dx <= R; ++dx) {
            if (dx * dx + dz * dz > R * R) continue;
            ++total;
            if (world_->isReadyAt((ccx + dx) * world::CHUNK_SIZE, (ccz + dz) * world::CHUNK_SIZE))
                ++ready;
        }

    // Три ступени: построен ближний круг, доделаны его меши, меши
    // уехали в видеопамять. Полоса делится между ними так, чтобы
    // долгая первая ступень и занимала большую часть.
    if (ready < total) {
        waited_ = 0.f;
        grace_ = 0.f;
        loadProgress_ = 0.85f * (f32)ready / (f32)std::max(1u, total);
        return;
    }
    waited_ += dt;
    if (world_->pendingJobs() != 0 && waited_ < LOAD_JOBS_MAX_S) {
        loadProgress_ = 0.85f + 0.1f * std::min(1.f, waited_ / LOAD_JOBS_MAX_S);
        return;
    }
    grace_ += dt;
    loadProgress_ = 0.95f + 0.05f * std::min(1.f, grace_ / LOAD_GRACE_S);
    if (grace_ < LOAD_GRACE_S) return;

    loading_ = false;
    loadProgress_ = 1.f;
    world::ChunkManager* w = world_.get();
    scene_.init([w](i32 x, i32 z) { return groundOf(*w, x, z); });
    seek(0.f);
}

void Presentation::seek(f32 t) {
    if (!scene_.ready()) return;
    const f32 total = totalDuration();
    t = std::fmod(std::max(t, 0.f), total);
    t_ = t;
    // Осколки прежнего места к новому отношения не имеют.
    world::particles().reset();
    precip_.reset();
    advance(t, t, false);
}

void Presentation::next() {
    if (loading_ || !scene_.ready()) return;
    // Идёт переход — встаём туда, куда летели; идёт кадр — на
    // следующий.
    const u32 target = now_.transition ? now_.shot : (now_.shot + 1) % shotCount();
    seek(shotStart(target));
}

void Presentation::go(u32 shot) {
    if (loading_ || !scene_.ready()) return;
    seek(shotStart(shot % shotCount()));
}

void Presentation::advance(f32 from, f32 to, bool fireEvents) {
    t_ = to;
    now_ = sample(t_);
    applyTimedVoxels();
    syncActors();

    if (fireEvents) {
        events_.clear();
        scene_.events(from, to, events_);
        for (const Event& e : events_) fire(e);
    }

    // Добыча: рамка и её стук берутся из того же player::Mining, что
    // и в игре (render::RenderSystem::prepareFrame).
    const MiningView m = scene_.mining(t_);
    player::Mining& pm = hero_.mining;
    pm.active    = m.active;
    pm.block     = m.block;
    pm.blockType = m.blockType;
    pm.progress  = m.progress;
    pm.hitTimer  = m.hitTimer;
    hero_.mineRefused = 0.f;
}

void Presentation::applyTimedVoxels() {
    for (const TimedVoxel& tv : scene_.timed()) {
        if (!world_->isReadyAt(tv.pos.x, tv.pos.z)) continue;
        const u16 want = tv.at(t_);
        const u16 have = world_->getVoxel(tv.pos.x, tv.pos.y, tv.pos.z);
        if (have == want) continue;
        world_->setVoxel(tv.pos.x, tv.pos.y, tv.pos.z, want);
        if (want == world::TORCH || have == world::TORCH) lightsChanged_ = true;
    }
}

physics::RayHit Presentation::target() const {
    physics::RayHit h;
    const MiningView m = scene_.mining(t_);
    if (loading_ || !m.active) return h;
    h.hit = true;
    h.block = m.block;
    h.blockType = m.blockType;
    h.normal = { 0, 0, -1 };
    return h;
}

// ------------------------------------------------------------
// Актёры
// ------------------------------------------------------------

void Presentation::syncActors() {
    scene_.actors(t_, actors_);
    for (auto& [key, p] : puppets_) p.seen = false;

    for (const Actor& a : actors_) {
        if (a.kind == ActorKind::Hero) syncHero(a);
        else                           syncPuppet(a);
    }

    // Кого в этот момент нет — нет и сущности: скелет после гибели,
    // руда, долетевшая до руки.
    for (auto it = puppets_.begin(); it != puppets_.end();) {
        if (it->second.seen) { ++it; continue; }
        if (reg_.alive(it->second.e)) reg_.destroy(it->second.e);
        it = puppets_.erase(it);
    }
}

void Presentation::syncHero(const Actor& a) {
    const ecs::Entity e = hero_.entity();
    hero_.controller.setPosition(a.pos);
    placeBody(reg_, e, a);
    if (auto* ws = reg_.get<combat::WeaponState>(e)) ws->swingAnim = a.attack;
    if (auto* g = reg_.get<combat::GuardState>(e)) { g->pose = a.guard; g->up = a.guard > 0.5f; }
    if (auto* eq = reg_.get<combat::EquippedWeapon>(e)) eq->weaponId = a.weapon;
    // В руке — выбранная ячейка пояса: так рендер берёт кирку и факел
    // у игрока (render::NpcRenderer::appendHeld), и так же факел в
    // руке светит (render::LightField::heldLight).
    if (auto* inv = reg_.get<items::Inventory>(e)) {
        inv->activeHotbar = 0;
        items::ItemStack& s = inv->hotbarSlot(0);
        s = items::ItemStack{};
        if (a.held != items::ITEM_NONE) { s.itemId = a.held; s.count = 1; }
    }
}

ecs::Entity Presentation::spawnPuppet(const Actor& a) {
    switch (a.kind) {
        case ActorKind::Mob:
            if (!world_->isReadyAt((i32)std::floor(a.pos.x), (i32)std::floor(a.pos.z))) return {};
            return mobs::spawnMob(*world_, reg_, a.type, a.pos);
        case ActorKind::Npc:
            if (!world_->isReadyAt((i32)std::floor(a.pos.x), (i32)std::floor(a.pos.z))) return {};
            return npc::spawnNpc(*world_, reg_, a.type, a.pos, (u64)a.seed);
        case ActorKind::Pickup: {
            items::ItemStack st;
            st.itemId = a.type;
            st.count  = (u16)std::max<u32>(1u, a.count);
            return items::spawnPickup(reg_, a.pos, st);
        }
        case ActorKind::Hero:
            break;
    }
    return {};
}

void Presentation::syncPuppet(const Actor& a) {
    auto it = puppets_.find(a.key);
    if (it != puppets_.end() &&
        (it->second.kind != a.kind || it->second.type != a.type || !reg_.alive(it->second.e))) {
        if (reg_.alive(it->second.e)) reg_.destroy(it->second.e);
        puppets_.erase(it);
        it = puppets_.end();
    }
    if (it == puppets_.end()) {
        // Место ещё не построено — сущность появится кадром позже.
        const ecs::Entity e = spawnPuppet(a);
        if (!e.valid()) return;
        it = puppets_.emplace(a.key, Puppet{ e, a.kind, a.type, true }).first;
    }
    it->second.seen = true;
    const ecs::Entity e = it->second.e;
    placeBody(reg_, e, a);

    switch (a.kind) {
        case ActorKind::Mob:
            if (auto* ai = reg_.get<mobs::MobAI>(e)) {
                ai->deathTimer = a.death;
                // Рендер гасит вспышку за четверть секунды (damageFlash / 0.25).
                ai->damageFlash = a.flash * 0.25f;
                ai->swing.windupLeft  = a.swingLeft;
                ai->swing.windupTotal = a.swingTotal;
                ai->swing.follow      = a.swingFollow;
            }
            break;
        case ActorKind::Npc:
            if (auto* ai = reg_.get<npc::NpcAI>(e)) {
                ai->damageFlash = 0.f;
                ai->swing = combat::SwingState{};
            }
            break;
        case ActorKind::Pickup:
            if (auto* p = reg_.get<items::ItemPickup>(e)) {
                // Лежит и парит: так рендер покачивает его и кружит
                // искры редкости. Не истлевает и не мигает.
                p->onGround = true;
                p->velocity = glm::vec3(0.f);
                p->lifeRemaining = p->lifeTime;
                p->stack.count = (u16)std::max<u32>(1u, a.count);
            }
            break;
        case ActorKind::Hero:
            break;
    }
}

// ------------------------------------------------------------
// События
// ------------------------------------------------------------

void Presentation::fire(const Event& e) {
    switch (e.kind) {
        case Event::Kind::Chip:
            world::blockChipBurst(e.block, e.blockType, glm::ivec3(e.dir));
            break;
        case Event::Kind::Break:
            world::blockBreakBurst(e.block, e.blockType);
            break;
        case Event::Kind::Wound:
        case Event::Kind::Death: {
            u32 color = 0xD8D2C0FFu;
            auto it = puppets_.find(e.actor);
            if (it != puppets_.end() && reg_.alive(it->second.e))
                color = entity::creatureColor(reg_, it->second.e);
            if (e.kind == Event::Kind::Wound)
                world::woundBurst(e.pos, e.dir, color, 0.3f, false);
            else
                world::deathBurst(e.pos, color);
            break;
        }
        case Event::Kind::Pop: {
            // Искры: вещь собралась, факел зажёгся.
            world::Burst b;
            b.origin  = e.pos;
            b.dir     = glm::vec3(0.f, 1.f, 0.f);
            b.count   = 14;
            b.speed   = 2.6f;
            b.spread  = 0.9f;
            b.size    = 0.05f;
            b.life    = 0.7f;
            b.gravity = 4.f;
            b.color   = 0xFFD66BFFu;
            b.color2  = 0xFFF4C8FFu;
            world::particles().emit(b);
            break;
        }
    }
}

} // namespace present
