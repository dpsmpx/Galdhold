/**
 * @file presentation.cpp
 * @brief Презентация: ролик по отдельному миру — живой мир, герой, камера.
 */
#include "presentation.h"
#include "../world/chunk.h"
#include "../world/block_types.h"
#include "../world/features.h"
#include "../world/particles.h"
#include "../ecs/components.h"
#include "../ecs/interpolation.h"
#include "../combat/projectile.h"
#include "../combat/status_effects.h"
#include "../entity/motion.h"
#include "../items/item_pickup.h"
#include "../mobs/mob_ai.h"
#include "../mobs/mob_def.h"
#include "../mobs/spawner.h"
#include "../npc/npc_ai.h"
#include "../npc/npc_spawner.h"
#include "../progression/progression.h"
#include "../player/player_command.h"
#include "../player/screen_action.h"
#include <algorithm>
#include <cmath>
#include <memory>

namespace present {

namespace {

/// Сколько ждать, пока доделаются задачи мира (меши, реки), когда
/// ближний круг уже построен. Дальние чанки могут строиться и
/// дольше — ждать их незачем: они в тумане.
constexpr f32 LOAD_JOBS_MAX_S = 3.f;

} // namespace

Presentation::Presentation(i32 viewDistance)
    : world_(std::make_unique<world::ChunkManager>(SCENE_SEED, viewDistance)),
      spawner_(std::make_unique<mobs::Spawner>()),
      npcSpawner_(std::make_unique<npc::NpcSpawner>())
{
    // Правки сцены неизменны и живут столько, сколько их держит
    // источник: задачи генерации могут доигрывать и в деструкторе
    // мира, а поля ролика к тому времени уже разрушены.
    auto edits = std::make_shared<const Edits>(buildEdits());
    world_->setChunkDeltaSource([edits](world::ChunkCoord c, world::Chunk& ch) {
        applyEdits(*edits, c, ch);
    });
    reg_.setService<mobs::Spawner>(spawner_.get());

    // Колодец деревни ролика — по генератору, как его видит спавнер
    // жителей: ночью герой ставит факелы у него.
    {
        const i32 sx = (i32)std::floor(CENTER_X / (f32)world::SUPER_CHUNK_BLOCKS);
        const i32 sz = (i32)std::floor(CENTER_Z / (f32)world::SUPER_CHUNK_BLOCKS);
        const world::VillageSite v = world::villageAt(sx, sz, SCENE_SEED, &world_->generator());
        well_ = v.exists ? glm::vec3(v.center) + glm::vec3(0.5f, 0.f, 0.5f)
                         : glm::vec3(CENTER_X, 0.f, CENTER_Z);
        pilot_.setWell(well_);
    }

    // Герой — настоящий игрок в своём реестре: та же модель, та же
    // сумка, та же рука с тем же факелом. Стоит у скалы, пока мир
    // строится, и снаряжён до начала показа.
    hero_.init(reg_, glm::vec3(MINE_STAND.x, 60.f, MINE_STAND.y));
    Autopilot::equip(*world_, reg_, hero_);
    precip_.reset();
    world::particles().reset();
    now_ = sample(0.f);
    day_.reset(now_.timeOfDay);
}

Presentation::~Presentation() {
    reg_.setService<mobs::Spawner>(nullptr);
}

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

    // Долгий кадр (приложение сворачивали, система притормозила) ролик
    // проживает шагом не длиннее MAX_STEP_S, а камера не проматывает:
    // пропущенное — пропущено.
    const f32 step = std::clamp(dt, 0.f, MAX_STEP_S);
    clock_ += step;
    t_ += step;
    const f32 total = totalDuration();
    if (t_ >= total) t_ -= total;
    frame(step);

    // Сутки ролика — под кадр: сценарий переводит часы мира, а
    // жители и твари живут по ним, как в игре — ночью спят, в темноте
    // выходят враждебные.
    day_.reset(now_.timeOfDay, day_.day());

    // Живой мир — тактом, как в игре (правило «симуляция —
    // фиксированным тактом», Р22 «тем же тактом»): прежде ИИ, физика,
    // бой и автопилот шли шагом кадра до 0,1 с.
    const u32 n = sim_.advance(step);
    for (u32 k = 0; k < n; ++k) {
        reg_.sim() = { SCENE_SEED, sim_.ticks() - n + k + 1 };
        ecs::rememberPositions(reg_);
        tick(sim_.step());
    }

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
    t_ = 0.f;
    // Камера встаёт на место сразу: перелёт, если его позовут до
    // первого кадра, начнётся отсюда.
    frame(0.f);
}

void Presentation::next() {
    if (loading_) return;
    // Идёт кадр или перелёт к нему — дальше на один: «Далее» в
    // перелёте не останавливает камеру, а отправляет к следующему.
    go((now_.shot + 1) % shotCount());
}

void Presentation::go(u32 shot) {
    if (loading_) return;
    // Время сценария — в начало перелёта к кадру (на тысячную внутрь:
    // сложение в shotStart не обязано попасть точно в конец прежнего
    // показа): камера летит туда с того места, где стоит, а не встаёт
    // скачком.
    const u32 n = shotCount();
    shot %= n;
    t_ = shotStart(shot) - transitionAfter((shot + n - 1) % n) + 1e-3f;
    if (t_ < 0.f) t_ += totalDuration();
    director_.retarget();
    frame(0.f);
}

void Presentation::frame(f32 dt) {
    now_ = sample(t_);
    scriptLook_ = now_.look;
    const Cast cast{ hero_.controller.state().position, pilot_.foe() };
    director_.frame(*world_, reg_, cast, dt, now_);
}

physics::RayHit Presentation::target() const {
    if (loading_ || !mining_) return physics::RayHit{};
    return hero_.mineTarget(*world_);
}

// ------------------------------------------------------------
// Такт живого мира
// ------------------------------------------------------------

void Presentation::tick(f32 dt) {
    steerHero(dt);

    // ---- Мир вокруг участников — порядком игры (game/world_session.cpp) ----
    //
    // Участники — герой и место кадра сценария: мир живёт и там, где
    // идёт кадр, даже если героя в нём нет. У места тела нет — напасть
    // там не на кого, но жители и твари вокруг него есть. Место — по
    // сценарию, а не по глазу режиссёра (Director сглаживает камеру и
    // уводит её за живой целью): спавн от сглаживания не зависит.
    participants_.clear();
    participants_.push_back({ hero_.entity(), hero_.controller.state().position, hero_.lookDir() });
    participants_.push_back({ ecs::Entity{}, scriptLook_ });
    const sim::Participants who(participants_.data(), participants_.size());

    spawner_->update(*world_, reg_, who, day_, SCENE_SEED, dt);
    mobs::updateMobs(*world_, reg_, who, dt);
    npcSpawner_->settlements().setTime(day_.worldSeconds());
    npcSpawner_->update(*world_, reg_, who, SCENE_SEED, dt);
    npc::updateNpcs(*world_, reg_, who, day_, dt);
    items::updatePickups(*world_, reg_, who, dt, nullptr);
    combat::updateProjectiles(*world_, reg_, dt);
    combat::updateHitFx(reg_, dt);
    combat::tickStatuses(reg_, dt);
    // Здоровье, выносливость и мана отрастают, как у игрока.
    progression::tickProgression(reg_, dt);
    // Взгляд, фаза шага и походка — из скорости, тем же проходом, что
    // в игре.
    entity::advanceBodies(reg_, dt);
}

void Presentation::steerHero(f32 dt) {
    mining_ = false;
    // Пока чанк под героем не построен, мир о нём ничего не знает: всё
    // вокруг считается камнем, и столкновения вытолкнули бы героя
    // вверх. Ждём, как ждёт игрок на старте.
    const glm::vec3 pos = hero_.controller.state().position;
    if (!world_->isReadyAt((i32)std::floor(pos.x), (i32)std::floor(pos.z))) return;

    const Beat beat = shots()[now_.shot % shotCount()].beat;
    pilot_.think(*world_, reg_, hero_, beat, now_.local, dt, plan_);
    const player::PlayerCommand& c = plan_.cmd;

    // Дальше — то же, что делает игра с командой игрока
    // (game::WorldSession, stepBody).
    // Хеш стареет раз в такт, как в игре: без этого он перестроился бы
    // один раз, когда твари ещё не было, и удар её не находил бы.
    hash_.tick();
    hash_.ensureFresh(reg_);
    hero_.updateWithHash(*world_, &hash_, player::toInput(c), dt, c.yaw, c.pitch);

    if (c.presses(player::PRESS_PLACE)) {
        const u16 blockId = hero_.selectedBlock();
        if (blockId != 0 && hero_.tryPlaceBlock(*world_, blockId) && blockId == world::TORCH)
            lightsChanged_ = true;
    }
    {
        const bool pressed = c.presses(player::PRESS_BREAK);
        const bool held = c.holds(player::HOLD_BREAK) || pressed;
        mining_ = held;
        const player::MineEvents me = hero_.mine(*world_, pressed, held, dt);
        if (me.broke) world::blockBreakBurst(me.block, me.blockType);
        else if (me.hit) world::blockChipBurst(me.block, me.blockType, me.face);
        if (me.broke && me.blockType == world::TORCH) lightsChanged_ = true;
    }
    for (const player::ScreenAction& a : plan_.actions) player::perform({ reg_, *world_ }, hero_, a);
    if (plan_.callFoe) callFoe(plan_.foeAt);
}

void Presentation::callFoe(const glm::vec3& at) {
    // Тварь ставит спавнер тварей, как ставит он её в игре; дальше она
    // живёт своим ИИ: видит героя, идёт к нему и бьётся.
    const i32 x = (i32)std::floor(at.x), z = (i32)std::floor(at.z);
    if (!world_->isReadyAt(x, z)) return;
    world::VoxelReader rd(*world_);
    const i32 y = rd.surfaceAt(x, z);
    // Разбойник, а не скелет: скелет с ролей тварей (3.2.7) — лучник,
    // держится вдали и отходит, и «закрывается на замах» из кадра
    // пропадало бы; у разбойника замах вблизи и защита спереди
    // (решение автора 14 октября 2026).
    const ecs::Entity e = mobs::spawnMob(*world_, reg_, mobs::MOB_BANDIT, glm::vec3(at.x, (f32)y + 0.1f, at.z));
    pilot_.setFoe(e);
}

} // namespace present
