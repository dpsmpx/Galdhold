/**
 * @file sim.h
 * @brief Полигон: симуляция — мир, два участника с телами, команды, такт.
 *
 * Кадр движка идёт так (DECISIONS Р3, Р7):
 *
 *     ввод → команда → участник → симуляция (такт) → состояние → представление
 *
 * У полигона нет ни боя, ни здоровья, ни сумки: участник — это тело
 * (физика персонажа движка и скелет движка) и то, что он может
 * сделать с миром, — поставить и убрать блок. Участников двое, и мир
 * подгружается вокруг обоих: так ловится допущение «игрок один».
 *
 * Команды приходят очередью sim::CommandQueue на такт, откуда бы они
 * ни взялись: из клавиатуры, из сценария автоматического режима или
 * (потом) из сети. Правки мира пишутся в хранилище отклонений движка
 * (save::WorldDeltaStore) — его и сохраняет полигон.
 */
#pragma once
#include "worlds.h"
#include "core/fixed_step.h"
#include "ecs/registry.h"
#include "entity/locomotion.h"
#include "entity/rig.h"
#include "physics/character_controller.h"
#include "save/world_delta.h"
#include "sim/command_queue.h"
#include "sim/participants.h"
#include "world/voxel_world.h"
#include <functional>
#include <memory>
#include <vector>

namespace polygon {

/// Что участник делает на такте.
struct BodyCommand {
    glm::vec2 move{ 0.f };   ///< куда идти в плоскости XZ, длина до 1
    f32       yaw = 0.f;     ///< куда смотреть, радианы: вперёд — (sin, cos), 0 — к +Z
    bool      jump   = false;
    bool      sprint = false;

    enum class Edit : u8 { None, Place, Break };
    Edit       edit = Edit::None;
    glm::ivec3 cell{ 0 };    ///< какую клетку
    u16        block = 0;    ///< что ставить
};

/// Шаг походки — то, что просит entity::advanceGait.
struct Gait {
    f32 phase  = 0.f;
    f32 stride = 1.6f;
};

/// Тело участника.
struct Body {
    sim::ParticipantId           who = 0;
    ecs::Entity                  entity{};
    physics::CharacterController ctl;
    entity::Rig                  rig;
    Gait                         gait;
    anim::AnimState              anim;
    f32                          yaw = 0.f;
    glm::vec3                    prev{ 0.f };   ///< положение на прошлом такте
    BodyCommand                  input;         ///< команда этого такта
};

class Sim {
public:
    static constexpr u32 PARTICIPANTS = 2;

    /// Мир и два тела на метках старта. viewDistance — в чанках.
    void start(WorldKind kind, u64 seed, i32 viewDistance);
    void stop();
    bool running() const { return world_ != nullptr; }

    /// Подгрузить мир вокруг участников и дождаться, пока чанки под
    /// ними построятся: без них тело стоит в «неизвестном», а мир
    /// отвечает там границей. Возвращает, дождались ли за timeoutSec.
    bool waitForGround(f32 timeoutSec);

    /// Команда участника на такт `tick`; 0 — на ближайший.
    void push(sim::ParticipantId who, const BodyCommand& c, u64 tick = 0);

    /// Время кадра — часам такта; выполнить, сколько набралось.
    u32 advance(f32 frameDt);
    /// Один такт.
    void tick();

    /// Подгрузка и выгрузка мира вокруг участников. Зовётся каждый
    /// кадр; выгруженные чанки называются onForget — их меши держит
    /// рендер.
    void stream(f32 dt);
    std::function<void(world::ChunkCoord)> onForget;

    world::VoxelWorld&       world()       { return *world_; }
    ecs::Registry&           registry()    { return reg_; }
    save::WorldDeltaStore&   deltas()      { return deltas_; }
    const save::WorldDeltaStore& deltas() const { return deltas_; }
    std::vector<Body>&       bodies()      { return bodies_; }
    const std::vector<Body>& bodies() const { return bodies_; }
    sim::Participants        participants() const { return sim::Participants(views_); }

    WorldKind kind() const { return kind_; }
    u64       seed() const { return seed_; }
    /// Сколько тактов исполнено (свой счёт: часы отсчитывают такты
    /// пачкой на кадр, а команды обязаны видеть каждый).
    u64       ticks() const { return tick_; }
    f32       alpha() const { return clock_.alpha(); }
    f32       step() const  { return clock_.step(); }
    /// Сколько правок мира исполнено командами.
    u32       edits() const { return edits_; }

    /// Где стоит тело на такте (без сглаживания) и между тактами.
    glm::vec3 position(u32 i) const { return bodies_[i].ctl.state().position; }
    glm::vec3 smoothed(u32 i, f32 alpha) const;

    /// Поставить тело (загрузка сохранения, сценарий).
    void place(u32 i, const glm::vec3& at, f32 yaw);

private:
    void applyEdit(const BodyCommand& c);
    void refreshViews();

    std::unique_ptr<world::VoxelWorld> world_;
    ecs::Registry                      reg_;
    save::WorldDeltaStore              deltas_;
    std::vector<Body>                  bodies_;
    std::vector<sim::ParticipantView>  views_;
    std::vector<glm::vec3>             centers_;
    sim::CommandQueue<BodyCommand>     queue_;
    core::FixedStep                    clock_;
    WorldKind                          kind_ = WorldKind::Plaza;
    u64                                seed_ = 0;
    f32                                unloadTimer_ = 0.f;
    u32                                edits_ = 0;
    u64                                tick_ = 0;
};

/// Где встаёт участник i на старте: у своей метки, на полу.
glm::vec3 startPosition(WorldKind kind, u64 seed, u32 i);

} // namespace polygon
