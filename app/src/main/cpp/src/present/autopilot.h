/**
 * @file autopilot.h
 * @brief Презентация: герой — игрок под автопилотом (DECISIONS Р22).
 *
 * Автопилот ничего не делает с миром сам: каждый такт он выдаёт ту же
 * команду, что ввод игрока (player::PlayerCommand) — куда идти, куда
 * смотреть, бить, прыгать, ставить блок, — и те же действия экранов
 * (player::ScreenAction): выбрать ячейку пояса, смастерить, выбросить.
 * Исполняет их игра — Player::updateWithHash, Player::mine,
 * Player::tryPlaceBlock, player::perform, — как у игрока. Что выйдет —
 * дойдёт ли герой, разобьёт ли руду, одолеет ли тварь, — решает игра,
 * а не ролик.
 *
 * Задача — по кадру сценария (Beat): у скалы — добыть руду, в поле —
 * смастерить кирку, у стола — выложить предметы, на поединке — биться с
 * тварью, ночью у колодца — поставить факелы. У кадра без своего места
 * герой уже идёт туда, где он нужен дальше.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/entity.h"
#include "../player/player_command.h"
#include "../player/screen_action.h"
#include "script.h"
#include <glm/glm.hpp>
#include <vector>

namespace ecs { class Registry; }
namespace world { class ChunkManager; }
namespace player { class Player; }

namespace present {

/// Что автопилот хочет на этом такте.
struct PilotOutput {
    player::PlayerCommand cmd;
    std::vector<player::ScreenAction> actions;
    /// Позвать тварь на поединок: где ей появиться. Мир ролика ставит
    /// её спавнером тварей (mobs::spawnMob), а дальше она живёт своим
    /// ИИ — идёт к герою и бьётся.
    bool callFoe = false;
    glm::vec3 foeAt{ 0.f };
};

/// Ячейки пояса героя.
enum : u32 { SLOT_PICKAXE = 0, SLOT_SWORD = 1, SLOT_TORCH = 2 };

class Autopilot {
public:
    /// Снарядить героя: кирка, меч и факелы на поясе, в сумке — то, что
    /// он выложит на стол, и материалы для кирки. Снаряжение — до
    /// ролика, а не по ходу: герой приходит в кадр с тем, что у него
    /// есть.
    static void equip(world::ChunkManager& world, ecs::Registry& reg, player::Player& hero);

    /// Где колодец деревни ролика — ночью герой ставит факелы у него.
    void setWell(const glm::vec3& well) { well_ = well; }

    /// Такт. `beat` — кадр сценария, `local` — секунд от начала его
    /// показа (меньше нуля — камера ещё летит к нему).
    void think(world::ChunkManager& world, ecs::Registry& reg, player::Player& hero,
               Beat beat, f32 local, f32 dt, PilotOutput& out);

    /// Тварь поединка, если позвана и жива.
    ecs::Entity foe() const { return foe_; }
    void setFoe(ecs::Entity e) { foe_ = e; }

private:
    /// Новая задача: сбросить то, что сделано для прежней.
    void begin(Beat beat);
    /// Идти к точке (x, z) путём, как ходят жители и твари
    /// (world::ai::findPath): дома, кусты и обрывы — в обход, уступ в
    /// блок — прыжком. Да — уже там.
    bool walkTo(world::ChunkManager& world, const player::Player& hero, glm::vec2 goal, f32 dt,
                player::PlayerCommand& c);
    /// Смотреть на точку мира.
    static void aimAt(const player::Player& hero, const glm::vec3& at, player::PlayerCommand& c);
    /// Выбрать ячейку пояса, как касанием кнопки пояса.
    static void select(const player::Player& hero, u32 slot, PilotOutput& out);

    /// Реквизит ролика (хвосты #181) — одно место, где сумка героя
    /// пополняется не его действием: что он выложит на стол (по копии в
    /// сумке, не на поясе) и материалы для кирки. Подготовка сцены, а не
    /// поступок героя, — поэтому прямо в сумку, а не командой.
    static void restock(items::Inventory& inv);

    void mine(world::ChunkManager& world, player::Player& hero, PilotOutput& out);
    void craft(player::Player& hero, f32 dt, PilotOutput& out);
    void lay(player::Player& hero, f32 dt, PilotOutput& out);
    void duel(world::ChunkManager& world, ecs::Registry& reg, player::Player& hero, f32 local, f32 dt,
              PilotOutput& out);
    /// Бой с тварью `foe`: подойти, смотреть в середину тела, на замах
    /// — закрыться, в досягаемости — бить. У поединка и у самообороны.
    void fight(world::ChunkManager& world, ecs::Registry& reg, player::Player& hero, ecs::Entity foe,
               f32 dt, PilotOutput& out);
    void light(world::ChunkManager& world, player::Player& hero, f32 dt, PilotOutput& out);

    Beat beat_ = Beat::Count;
    glm::vec3 well_{ 0.f };

    // Ход: путь до цели, застрял — прыгнуть и искать путь заново.
    std::vector<glm::ivec3> path_;
    u32 pathIndex_ = 0;
    glm::vec2 pathGoal_{ 1e9f };
    f32 pathAge_ = 0.f;
    glm::vec3 lastPos_{ 0.f };
    f32 stuck_ = 0.f;
    bool sprint_ = true;   ///< можно бежать (к твари поединка — нет)
    bool arrived_ = false; ///< уже на месте (walkTo, ARRIVE_LEAVE)

    // Что уже сделано в этой задаче.
    bool crafted_ = false;
    u32  laid_ = 0;        ///< сколько предметов стола перебрано
    u32  spots_ = 0;       ///< сколько выложено: место у стола — по ним
    u32  torches_ = 0;
    f32  timer_ = 0.f;
    u32  foes_ = 0;        ///< сколько тварей позвано на поединок
    f32  calm_ = 0.f;      ///< сколько поединок без твари
    ecs::Entity foe_{};
};

} // namespace present
