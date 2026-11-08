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
#include "../entity/motion.h"
#include "../mobs/mob_ai.h"
#include "../mobs/mob_def.h"
#include "../mobs/spawner.h"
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

Presentation::Presentation(i32 viewDistance) {
    // Мир ролика — сеанс, как мир игрока: своё зерно, чанки сцены с её
    // правками, спавнеры и их службы (WorldSession::populate). Правок
    // игрока у сцены нет: правки сцены неизменны и живут столько, сколько
    // их держит источник, — задачи генерации могут доигрывать и в
    // деструкторе мира, а поля ролика к тому времени уже разрушены.
    session_.worldSeed = SCENE_SEED;
    session_.world = std::make_unique<world::ChunkManager>(SCENE_SEED, viewDistance);
    auto edits = std::make_shared<const Edits>(buildEdits());
    session_.world->setChunkDeltaSource([edits](world::ChunkCoord c, world::Chunk& ch) {
        applyEdits(*edits, c, ch);
    });
    session_.populate();
    world::ChunkManager& wd = *session_.world;
    // Небо и дождь ролика — из сценария (Sample::rain): погода сеанса не
    // считается, огонь гаснет от дождя кадра (WorldSession::rainOverride).
    session_.weather.init(SCENE_SEED);
    // Первая цель — дело участника игры, не героя ролика: задание ролику
    // ни к чему, а номер задания общий на процесс (quests::nextQuestId).
    session_.firstStepsDone_ = true;

    // Колодец деревни ролика — по генератору, как его видит спавнер
    // жителей: ночью герой ставит факелы у него.
    {
        const i32 sx = (i32)std::floor(CENTER_X / (f32)world::SUPER_CHUNK_BLOCKS);
        const i32 sz = (i32)std::floor(CENTER_Z / (f32)world::SUPER_CHUNK_BLOCKS);
        const world::VillageSite v = world::villageAt(sx, sz, SCENE_SEED, &wd.generator());
        well_ = v.exists ? glm::vec3(v.center) + glm::vec3(0.5f, 0.f, 0.5f)
                         : glm::vec3(CENTER_X, 0.f, CENTER_Z);
        pilot_.setWell(well_);
    }

    // Герой — настоящий игрок в реестре сеанса: та же модель, та же
    // сумка, та же рука с тем же факелом. Стоит у скалы, пока мир
    // строится, и снаряжён до начала показа.
    hero_.init(session_.registry, glm::vec3(MINE_STAND.x, 60.f, MINE_STAND.y));
    Autopilot::equip(wd, session_.registry, hero_);
    who_.resize(2);
    who_[0].body = &hero_;
    who_[1].place = true;
    precip_.reset();
    world::particles().reset();
    now_ = sample(0.f);
    session_.dayCycle.reset(now_.timeOfDay);
    session_.rainOverride = std::clamp(now_.rain, 0.f, 1.f);
}

Presentation::~Presentation() = default;

void Presentation::forgetAll(const ForgetFn& forget) const {
    if (!forget || !session_.world) return;
    for (const auto& c : session_.world->loadedCoords()) forget(c);
}

void Presentation::update(f32 dt) {
    world::ChunkManager& wd = *session_.world;
    wd.update(glm::vec3(CENTER_X, 64.f, CENTER_Z));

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
    session_.dayCycle.reset(now_.timeOfDay, session_.dayCycle.day());
    session_.rainOverride = std::clamp(now_.rain, 0.f, 1.f);

    // Живой мир — тактом, как в игре (правило «симуляция —
    // фиксированным тактом», Р22 «тем же тактом»): прежде ИИ, физика,
    // бой и автопилот шли шагом кадра до 0,1 с.
    const u32 n = sim_.advance(step);
    for (u32 k = 0; k < n; ++k) tick(sim_.ticks() - n + k + 1, sim_.step());

    // Взгляд, фаза шага и походка — из скорости, шагом кадра после
    // тактов, как в игре (Engine::presentFrame).
    entity::advanceBodies(session_.registry, step);

    precip_.update(wd, now_.eye, now_.rain, 0.f, glm::vec2(WIND_X, WIND_Z), step);
    world::particles().update(wd, now_.eye, step);
}

void Presentation::updateLoading(f32 dt) {
    const i32 ccx = (i32)std::floor(CENTER_X / (f32)world::CHUNK_SIZE);
    const i32 ccz = (i32)std::floor(CENTER_Z / (f32)world::CHUNK_SIZE);
    // Не дальше круга, который мир строит сам: при малой дальности
    // прорисовки чанков за ней не будет никогда.
    world::ChunkManager& wd = *session_.world;
    const i32 R = std::min(LOAD_RADIUS_CHUNKS, std::max(1, wd.viewDistance()));
    u32 total = 0, ready = 0;
    for (i32 dz = -R; dz <= R; ++dz)
        for (i32 dx = -R; dx <= R; ++dx) {
            if (dx * dx + dz * dz > R * R) continue;
            ++total;
            if (wd.isReadyAt((ccx + dx) * world::CHUNK_SIZE, (ccz + dz) * world::CHUNK_SIZE))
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
    if (wd.pendingJobs() != 0 && waited_ < LOAD_JOBS_MAX_S) {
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
    director_.frame(*session_.world, session_.registry, cast, dt, now_);
}

physics::RayHit Presentation::target() const {
    if (loading_ || !mining_) return physics::RayHit{};
    return hero_.mineTarget(*session_.world);
}

// ------------------------------------------------------------
// Такт живого мира
// ------------------------------------------------------------

void Presentation::tick(u64 tick, f32 dt) {
    world::ChunkManager& wd = *session_.world;
    // Команда героя — от автопилота, как игроку — от его пальцев. Пока
    // чанк под героем не построен, мир о нём ничего не знает: команды
    // нет, тело ждёт землю, как ждёт игрок на старте (сеанс сам не даст
    // ему шагнуть).
    plan_ = PilotOutput{};
    const glm::vec3 pos = hero_.controller.state().position;
    if (wd.isReadyAt((i32)std::floor(pos.x), (i32)std::floor(pos.z))) {
        const Beat beat = shots()[now_.shot % shotCount()].beat;
        pilot_.think(wd, session_.registry, hero_, beat, now_.local, dt, plan_);
    }
    const player::PlayerCommand& c = plan_.cmd;
    mining_ = c.holds(player::HOLD_BREAK) || c.presses(player::PRESS_BREAK);

    // Участники — герой и место кадра сценария: мир живёт и там, где
    // идёт кадр, даже если героя в нём нет. У места тела нет — напасть
    // там не на кого, но жители и твари вокруг него есть. Место — по
    // сценарию, а не по глазу режиссёра (Director сглаживает камеру и
    // уводит её за живой целью): спавн от сглаживания не зависит.
    who_[0].command = c;
    who_[0].actions = plan_.actions;
    who_[1].at = scriptLook_;

    // Такт мира — тот же, что у мира игрока: тело героя, его добыча и
    // установка, действия экранов, затем мир вокруг участников.
    session_.tick(tick, dt, who_, report_);
    // Звук и осколки такта — ролику: у него окно (RC-01).
    game::playCues(report_);

    // Факел встал или пропал — рендеру пересобрать светильники.
    const game::ParticipantReport& r = report_.participants[0];
    if (r.placed == world::TORCH || (r.mine.broke && r.mine.blockType == world::TORCH))
        lightsChanged_ = true;
    if (plan_.callFoe) callFoe(plan_.foeAt);
}

void Presentation::callFoe(const glm::vec3& at) {
    // Тварь ставит спавнер тварей, как ставит он её в игре; дальше она
    // живёт своим ИИ: видит героя, идёт к нему и бьётся.
    const i32 x = (i32)std::floor(at.x), z = (i32)std::floor(at.z);
    world::ChunkManager& wd = *session_.world;
    if (!wd.isReadyAt(x, z)) return;
    // Земля после рек (WGEN-002): поверхность чанка — рельеф до рек, и у
    // реки тварь появлялась бы в воздухе над долиной.
    const i32 y = wd.generator().groundHeight(x, z);
    // Разбойник, а не скелет: скелет с ролей тварей (3.2.7) — лучник,
    // держится вдали и отходит, и «закрывается на замах» из кадра
    // пропадало бы; у разбойника замах вблизи и защита спереди
    // (решение автора 14 октября 2026).
    const ecs::Entity e = mobs::spawnMob(wd, session_.registry, mobs::MOB_BANDIT,
                                         glm::vec3(at.x, (f32)y + 0.1f, at.z));
    pilot_.setFoe(e);
}

} // namespace present
