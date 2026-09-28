/**
 * @file presentation.h
 * @brief Презентация: ролик по отдельному миру — сцена, герой, камера.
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
 * Всё, что в кадре движется, выводится из одного числа — времени
 * ролика: кто где стоит, какой блок уже добыт, где рука в замахе.
 * ИИ, физика, спавнеры и бой здесь не работают вовсе, поэтому ролик
 * при каждом запуске одинаков и не зависит от частоты кадров.
 *
 * Модуль не знает ни о видеокарте, ни об интерфейсе: камеру по
 * `now()` ставит main.cpp, текст рисует ui::UiSystem.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"
#include "../player/player.h"
#include "../world/chunk_manager.h"
#include "../world/precipitation.h"
#include "../physics/raycast.h"
#include "scene.h"
#include "script.h"
#include <glm/glm.hpp>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

namespace present {

/// Сколько чанков вокруг середины должно быть готово до начала (но
/// не больше дальности прорисовки): дальше — в тумане, их можно
/// догрузить по ходу первого кадра.
constexpr i32 LOAD_RADIUS_CHUNKS = 5;
/// После того как всё построено, меши ещё уезжают в видеопамять по
/// нескольку за кадр — столько ждём, чтобы ролик не начался с дыр.
constexpr f32 LOAD_GRACE_S = 0.8f;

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

    /// Кадр ролика. Пока мир строится — только подгрузка; потом время
    /// идёт, и сцена, герой и события догоняют его. Осколки и дождь
    /// живут вокруг камеры ролика — `now().eye`.
    void update(f32 dt);

    /// Следующий кадр ролика — кнопкой «Далее». Переход обрывается,
    /// и камера сразу стоит на следующем месте.
    void next();

    /// Сразу к кадру `shot` — кнопкой выбора этапа. Как и «Далее»,
    /// без перелёта: камера встаёт на начало показа этого кадра.
    void go(u32 shot);

    /// Встать на момент `t` ролика: сцена, воксели и актёры — ровно
    /// такие, как в этот момент. Для проверок и перемотки.
    void seek(f32 t);

    /// Выгрузить из рендера все чанки ролика — перед тем как ролик
    /// уничтожат.
    void forgetAll(const ForgetFn& forget) const;

    bool loading() const { return loading_; }
    /// Доля готовности мира, 0..1.
    f32  loadProgress() const { return loadProgress_; }
    /// Время ролика, секунды от начала круга.
    f32  time() const { return t_; }
    /// Камера, небо и текст в этот момент.
    const Sample& now() const { return now_; }
    const Scene& scene() const { return scene_; }

    /// Изменился ли светящийся блок (факел зажёгся или погас) с
    /// прошлого вопроса. Рендер тогда пересобирает список светильников
    /// сразу, а не по своему таймеру: иначе факел загорался бы с
    /// опозданием до секунды.
    bool takeLightsChanged() {
        const bool c = lightsChanged_;
        lightsChanged_ = false;
        return c;
    }

    world::ChunkManager&  world()    { return *world_; }
    ecs::Registry&        registry() { return reg_; }
    player::Player&       hero()     { return hero_; }
    world::Precipitation& precip()   { return precip_; }

    /// Блок, по которому бьёт герой, — для рамки (или пусто).
    physics::RayHit target() const;


private:
    void updateLoading(f32 dt);
    /// Время перешло от `from` к `to` (оба в пределах круга): события
    /// между ними, воксели, актёры, добыча.
    void advance(f32 from, f32 to, bool fireEvents);
    void applyTimedVoxels();
    void syncActors();
    void syncHero(const Actor& a);
    void syncPuppet(const Actor& a);
    ecs::Entity spawnPuppet(const Actor& a);
    void fire(const Event& e);

    std::unique_ptr<world::ChunkManager> world_;
    ecs::Registry          reg_;
    player::Player         hero_;
    world::Precipitation   precip_;
    Scene                  scene_;

    bool loading_ = true;
    f32  loadProgress_ = 0.f;
    f32  waited_ = 0.f;   ///< ближний круг построен столько секунд
    f32  grace_ = 0.f;    ///< задачи мира доделаны столько секунд
    f32  t_ = 0.f;
    Sample now_{};
    bool lightsChanged_ = false;

    /// Номер актёра → его сущность.
    struct Puppet {
        ecs::Entity e;
        ActorKind   kind;
        u16         type;
        bool        seen;   ///< есть в этом кадре
    };
    std::unordered_map<u32, Puppet> puppets_;
    std::vector<Actor> actors_;
    std::vector<Event> events_;
};

} // namespace present
