/**
 * @file sim.cpp
 * @brief Полигон: симуляция — мир, два участника с телами, команды, такт.
 */
#include "sim.h"
#include "palette.h"
#include "core/log.h"
#include "ecs/components.h"
#include "ecs/interpolation.h"
#include "entity/beast_rig.h"
#include "entity/humanoid_rig.h"
#include "world/block.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#include <utility>

namespace polygon {

namespace {

/// Два тела — два разных скелета на одной физике: двуногий и
/// четвероногий. Цвета — меток старта.
entity::Rig rigFor(u32 i) {
    if (i == 0) {
        entity::HumanoidSpec h;
        h.bodyColor   = 0xB83A3AFFu;
        h.headColor   = 0xE0B894FFu;
        h.accentColor = 0x5A2020FFu;
        return entity::humanoidRig(h);
    }
    entity::BeastSpec b;
    b.bodyColor = 0x3F6FD8FFu;
    b.headColor = 0x5A86E0FFu;
    b.legColor  = 0x243C78FFu;
    return entity::beastRig(b);
}

} // namespace

glm::vec3 startPosition(WorldKind kind, u64 seed, u32 i) {
    const f32 x = (f32)(i == 0 ? RED_MARK_X : BLUE_MARK_X);
    if (kind == WorldKind::Hills) {
        auto src = makeWorld(kind, seed);
        const i32 top = src->surfaceHeight((i32)std::floor(x), 0);
        return { x, (f32)std::max(top, HILLS_SEA) + 1.f, 0.f };
    }
    return { x, (f32)FLOOR_Y, 0.f };
}

void Sim::start(WorldKind kind, u64 seed, i32 viewDistance) {
    stop();
    kind_ = kind;
    seed_ = seed;
    world_ = std::make_unique<world::VoxelWorld>(makeWorld(kind, seed), viewDistance);
    // Правки мира — в хранилище отклонений движка: построенный заново
    // чанк получает их снова, а сохранение пишет только их.
    deltas_.clearAll();
    deltas_.attach(*world_);
    clock_ = core::FixedStep{};
    tick_ = 0;
    edits_ = 0;
    unloadTimer_ = 0.f;

    bodies_.clear();
    bodies_.resize(PARTICIPANTS);
    for (u32 i = 0; i < PARTICIPANTS; ++i) {
        Body& b = bodies_[i];
        b.who = i;
        b.entity = reg_.create();
        b.rig = rigFor(i);
        b.gait.stride = b.rig.strideLength;
        // Коробка тела — по росту скелета: зверь ниже человека.
        b.ctl.box.height = i == 0 ? 1.8f : 1.2f;
        b.ctl.box.halfWidth = i == 0 ? 0.3f : 0.4f;
        reg_.add(b.entity, ecs::Transform{});
        place(i, startPosition(kind, seed, i), 0.f);
    }
    refreshViews();
    LOGI("полигон: мир %s (зерно %llu), участников %u", worldName(kind),
         (unsigned long long)seed, PARTICIPANTS);
}

void Sim::stop() {
    queue_.clear();
    for (Body& b : bodies_) reg_.destroy(b.entity);
    bodies_.clear();
    views_.clear();
    centers_.clear();
    world_.reset();
}

void Sim::place(u32 i, const glm::vec3& at, f32 yaw) {
    Body& b = bodies_[i];
    b.ctl.setPosition(at);
    b.prev = at;
    b.yaw = yaw;
    b.input = BodyCommand{};
    b.input.yaw = yaw;
    if (auto* tf = reg_.get<ecs::Transform>(b.entity)) tf->position = at;
}

void Sim::refreshViews() {
    views_.resize(bodies_.size());
    centers_.resize(bodies_.size());
    for (usize i = 0; i < bodies_.size(); ++i) {
        views_[i] = { bodies_[i].entity, bodies_[i].ctl.state().position };
        centers_[i] = views_[i].position;
    }
}

bool Sim::waitForGround(f32 timeoutSec) {
    using Clock = std::chrono::steady_clock;
    const auto until = Clock::now() + std::chrono::duration<f32>(timeoutSec);
    for (;;) {
        world_->update(std::span<const glm::vec3>(centers_));
        bool ready = true;
        for (const glm::vec3& c : centers_) {
            const i32 cx = (i32)std::floor(c.x / (f32)world::CHUNK_SIZE);
            const i32 cz = (i32)std::floor(c.z / (f32)world::CHUNK_SIZE);
            for (i32 dz = -1; dz <= 1 && ready; ++dz)
                for (i32 dx = -1; dx <= 1 && ready; ++dx) {
                    const auto ch = world_->findChunk(cx + dx, cz + dz);
                    ready = ch && ch->generated.load(std::memory_order_acquire);
                }
        }
        if (ready) return true;
        if (Clock::now() > until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

void Sim::push(sim::ParticipantId who, const BodyCommand& c, u64 tick) {
    queue_.push(tick ? tick : tick_ + 1, who, c);
}

u32 Sim::advance(f32 frameDt) {
    const u32 n = clock_.advance(frameDt);
    for (u32 i = 0; i < n; ++i) tick();
    return n;
}

void Sim::applyEdit(const BodyCommand& c) {
    const glm::ivec3 p = c.cell;
    const u16 was = world_->getVoxel(p.x, p.y, p.z);
    if (c.edit == BodyCommand::Edit::Place) {
        if (was != world::AIR || c.block == world::AIR) return;
        // В тело блок не ставится: застрявший участник — ошибка
        // симуляции, а не правка мира.
        for (const Body& b : bodies_) {
            const glm::vec3 lo = b.ctl.box.min(b.ctl.state().position);
            const glm::vec3 hi = b.ctl.box.max(b.ctl.state().position);
            if (p.x + 1 > lo.x && p.x < hi.x && p.y + 1 > lo.y && p.y < hi.y &&
                p.z + 1 > lo.z && p.z < hi.z)
                return;
        }
        world_->setVoxel(p.x, p.y, p.z, c.block);
        ++edits_;
    } else if (c.edit == BodyCommand::Edit::Break) {
        if (was == world::AIR || was == world::UNKNOWN) return;
        if (world::blocks().get(was).hardness < 0.f) return;
        world_->setVoxel(p.x, p.y, p.z, world::AIR);
        ++edits_;
    }
}

void Sim::tick() {
    const u64 now = ++tick_;
    queue_.drain(now, [&](sim::ParticipantId who, const BodyCommand& c) {
        if (who >= bodies_.size()) return;
        bodies_[who].input = c;
        if (c.edit != BodyCommand::Edit::None) applyEdit(c);
    });

    const f32 dt = clock_.step();
    for (Body& b : bodies_) {
        b.prev = b.ctl.state().position;
        const BodyCommand& in = b.input;
        physics::MoveInput mi;
        const f32 len = std::sqrt(in.move.x * in.move.x + in.move.y * in.move.y);
        mi.wishDir = len > 1.f ? in.move / len : in.move;
        mi.faceDir = { std::sin(in.yaw), std::cos(in.yaw) };
        mi.jumpPressed = in.jump;
        mi.jumpHeld    = in.jump;
        mi.sprint      = in.sprint;
        b.ctl.update(*world_, mi, dt);
        b.yaw = in.yaw;

        const glm::vec3 v = b.ctl.state().velocity;
        anim::advanceGait(b.gait, v, dt);
        b.anim.phase = b.gait.phase;
        b.anim.time += dt;
        b.anim.speedNorm = std::min(1.f, std::sqrt(v.x * v.x + v.z * v.z) / b.ctl.sprintSpeed);
        if (auto* tf = reg_.get<ecs::Transform>(b.entity)) tf->position = b.ctl.state().position;

        // Команда — на такт: движение держит тот, кто её шлёт.
        const f32 yaw = b.input.yaw;
        b.input = BodyCommand{};
        b.input.yaw = yaw;
    }
    refreshViews();
}

void Sim::stream(f32 dt) {
    world_->update(std::span<const glm::vec3>(centers_));
    unloadTimer_ += dt;
    if (unloadTimer_ < 2.f) return;
    unloadTimer_ = 0.f;
    auto doomed = world_->collectUnloadCandidates(std::span<const glm::vec3>(centers_));
    auto over = world_->collectOverBudget(std::span<const glm::vec3>(centers_));
    doomed.insert(doomed.end(), over.begin(), over.end());
    std::sort(doomed.begin(), doomed.end(), [](const world::ChunkCoord& a, const world::ChunkCoord& b) {
        return a.x != b.x ? a.x < b.x : a.z < b.z;
    });
    doomed.erase(std::unique(doomed.begin(), doomed.end()), doomed.end());
    if (doomed.empty()) return;
    if (onForget) for (const world::ChunkCoord& c : doomed) onForget(c);
    world_->removeChunks(doomed);
}

glm::vec3 Sim::smoothed(u32 i, f32 a) const {
    const Body& b = bodies_[i];
    return ecs::smoothPosition(b.prev, b.ctl.state().position, a);
}

} // namespace polygon
