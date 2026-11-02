/**
 * @file presentation.h
 * @brief Презентация: ролик по отдельному миру — живой мир, герой, камера.
 *
 * Презентационный режим открывается из главного меню и показывает
 * игру игрокам, которые в неё ещё не играли: одна большая сцена,
 * камера облетает её место за местом, у каждого места — заголовок и
 * пара строк о том, что здесь видно (script.h).
 *
 * Мир ролика — свой, не мир игрока: свой ChunkManager с постоянным
 * зерном (scene.h::SCENE_SEED), свой реестр сущностей и свой герой.
 * В мир игрока ролик не пишет ничего, и после выхода из него от
 * ролика не остаётся ни чанка, ни сущности, ни осколка.
 *
 * Мир ролика живёт тем же тактом, что мир игрока (DECISIONS Р22): это
 * свой сеанс мира (game::WorldSession) и его такт — спавнеры тварей,
 * ловушек и жителей, их ИИ и распорядок дня, физика, лежащие предметы,
 * снаряды, раны, огонь, походка; копии такта у ролика нет (аудит
 * AA-готовности, ARCH-004). Герой — настоящий игрок,
 * которого ведёт автопилот (autopilot.h) командами игрока. Сценарий
 * ведёт небо и текст, а камера держит его рисунок на живой цели кадра
 * (director.h); время мира идёт только вперёд.
 *
 * Модуль не знает ни о видеокарте, ни об интерфейсе: камеру по
 * `now()` ставит main.cpp, текст рисует ui::UiSystem.
 */
#pragma once
#include "../core/types.h"
#include "../core/fixed_step.h"
#include "../ecs/registry.h"
#include "../game/world_session.h"
#include "../player/player.h"
#include "../sim/participants.h"
#include "../world/chunk_manager.h"
#include "../world/day_cycle.h"
#include "../world/precipitation.h"
#include "../physics/raycast.h"
#include "autopilot.h"
#include "director.h"
#include "scene.h"
#include "script.h"
#include <glm/glm.hpp>
#include <functional>
#include <memory>
#include <vector>

namespace present {

/// Сколько чанков вокруг середины должно быть готово до начала (но
/// не больше дальности прорисовки): дальше — в тумане, их можно
/// догрузить по ходу первого кадра.
constexpr i32 LOAD_RADIUS_CHUNKS = 5;
/// После того как всё построено, меши ещё уезжают в видеопамять по
/// нескольку за кадр — столько ждём, чтобы ролик не начался с дыр.
constexpr f32 LOAD_GRACE_S = 0.8f;
/// Самый длинный шаг кадра: долгий кадр (приложение сворачивали) ролик
/// проживает не одним скачком, а не дольше этого.
constexpr f32 MAX_STEP_S = 0.1f;

class Presentation {
public:
    /// Забыть меш чанка: у мира ролика и мира игрока координаты одни,
    /// и рендер обязан узнать, что чанк ушёл.
    using ForgetFn = std::function<void(const world::ChunkCoord&)>;

    /// Построить мир ролика. `viewDistance` — дальность из настроек.
    explicit Presentation(i32 viewDistance);
    ~Presentation();

    Presentation(const Presentation&) = delete;
    Presentation& operator=(const Presentation&) = delete;

    /// Кадр ролика. Пока мир строится — только подгрузка; потом мир
    /// живёт такт за тактом, а камера идёт по сценарию за живой целью
    /// кадра. Осколки и дождь — вокруг камеры ролика (`now().eye`).
    void update(f32 dt);

    /// Следующий кадр сценария — кнопкой «Далее»: камера летит туда
    /// с того места, где стоит, а в перелёте — к кадру за тем, к
    /// которому летела. Мир не перематывается — он живёт дальше.
    void next();

    /// К кадру `shot` — кнопкой выбора этапа: камера летит к нему
    /// перелётом, как от кадра к кадру. Как и «Далее», переводит
    /// камеру и задачу героя, а не время мира.
    void go(u32 shot);

    /// Выгрузить из рендера все чанки ролика — перед тем как ролик
    /// уничтожат.
    void forgetAll(const ForgetFn& forget) const;

    bool loading() const { return loading_; }
    /// Доля готовности мира, 0..1.
    f32  loadProgress() const { return loadProgress_; }
    /// Время сценария: секунды от начала его круга (камера, текст).
    f32  time() const { return t_; }
    /// Время мира ролика: секунды с начала показа, только вперёд —
    /// вода, трава и искры качаются по нему.
    f32  worldTime() const { return clock_; }
    /// Доля такта сверх выполненных — рисование смешивает прошлое и
    /// нынешнее положение тел (ecs/interpolation.h), как в игре.
    f32  drawAlpha() const { return sim_.alpha(); }
    /// Камера, небо и текст в этот момент.
    const Sample& now() const { return now_; }

    /// Изменился ли светящийся блок (факел встал или пропал) с
    /// прошлого вопроса. Рендер тогда пересобирает список светильников
    /// сразу, а не по своему таймеру.
    bool takeLightsChanged() {
        const bool c = lightsChanged_;
        lightsChanged_ = false;
        return c;
    }

    world::ChunkManager&  world()    { return *session_.world; }
    ecs::Registry&        registry() { return session_.registry; }
    player::Player&       hero()     { return hero_; }
    world::Precipitation& precip()   { return precip_; }
    const world::DayCycle& day() const { return session_.dayCycle; }
    /// Сеанс мира ролика — тот же, что у мира игрока, свой экземпляр.
    const game::WorldSession& session() const { return session_; }
    /// Где колодец деревни ролика (по генератору, world::villageAt).
    glm::vec3 well() const { return well_; }
    /// Тварь поединка, если позвана и ещё есть.
    ecs::Entity foe() const { return pilot_.foe(); }
    /// Камера ролика: есть ли у кадра живая цель и где она.
    const Director& director() const { return director_; }

    /// Блок под прицелом героя, когда он его бьёт, — для рамки.
    physics::RayHit target() const;

private:
    void updateLoading(f32 dt);
    /// Такт живого мира: команда автопилота герою, затем такт сеанса —
    /// тот же, что у мира игрока (game::WorldSession::tick).
    void tick(u64 tick, f32 dt);
    void callFoe(const glm::vec3& at);
    /// Камера по сценарию и живой цели кадра.
    void frame(f32 dt);

    /// Мир ролика: реестр, чанки сцены, спавнеры, сутки, огонь — сеанс,
    /// как у мира игрока. Герой держит его реестр и объявлен после.
    game::WorldSession     session_;
    player::Player         hero_;
    world::Precipitation   precip_;
    Autopilot              pilot_;
    Director               director_;
    PilotOutput            plan_;
    /// Участники такта: герой с командой автопилота и место кадра.
    std::vector<game::TickParticipant> who_;
    game::TickReport       report_;
    glm::vec3              well_{ 0.f };

    bool loading_ = true;
    f32  loadProgress_ = 0.f;
    f32  waited_ = 0.f;   ///< ближний круг построен столько секунд
    f32  grace_ = 0.f;    ///< задачи мира доделаны столько секунд
    f32  t_ = 0.f;
    f32  clock_ = 0.f;
    /// Такт живого мира ролика (Р7, Р22): ИИ, физика, бой и автопилот
    /// — ровными тактами, как в игре; камера и сценарий — шагом кадра.
    core::FixedStep sim_;
    /// Место кадра сценария — второй участник мира: там живут жители и
    /// твари, даже если героя нет. По сценарию, а не по глазу
    /// режиссёра: сглаживание камеры спавном не правит.
    glm::vec3 scriptLook_{ 0.f };
    Sample now_{};
    bool lightsChanged_ = false;
    bool mining_ = false;   ///< герой бьёт блок в этом такте
};

} // namespace present
