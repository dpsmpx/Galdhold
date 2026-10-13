/**
 * @file player_command.h
 * @brief Команда участника Galdhold на такт: что его руки делают в мире.
 *
 * Симуляция исполняет команды (sim/command_queue.h), а не читает ввод:
 * экранные кнопки, клавиатура и геймпад превращаются в команду один
 * раз за такт, в Engine::sampleLocalCommand. Команда — простые
 * данные: её можно записать, повторить и (на этапе кооператива)
 * передать по сети.
 */
#pragma once
#include "../core/types.h"
#include "player.h"
#include <glm/glm.hpp>

namespace player {

/// Что держат — состояние на такте.
enum CommandHold : u16 {
    HOLD_JUMP   = 1u << 0,
    HOLD_ATTACK = 1u << 1,
    HOLD_BLOCK  = 1u << 2,
    HOLD_BREAK  = 1u << 3,
    HOLD_SPRINT = 1u << 4,
};

/// Что нажали — событие, достающееся ровно одному такту.
enum CommandPress : u16 {
    PRESS_JUMP     = 1u << 0,
    PRESS_ATTACK   = 1u << 1,
    PRESS_FINISHER = 1u << 2,
    PRESS_INTERACT = 1u << 3,
    PRESS_DASH     = 1u << 4,
    PRESS_BLOCK    = 1u << 5,
    PRESS_BREAK    = 1u << 6,
    PRESS_PLACE    = 1u << 7,
    PRESS_USE_ITEM = 1u << 8,
};

struct PlayerCommand {
    /// Куда идти, [-1, 1], Y — вперёд.
    glm::vec2 move{ 0.f };
    /// Куда смотрит участник: от взгляда зависят и направление шага,
    /// и прицел.
    f32 yaw   = 0.f;
    f32 pitch = 0.f;
    /// Где у участника стоит камера от третьего лица, метров от опорной
    /// точки вдоль взгляда (render::Camera::thirdPersonBoom). Камера
    /// отходит от стены плавно, и прицел, поднятый по стреле, обязан
    /// подниматься по ЕЁ длине, а не по той, что хотела бы быть, — иначе
    /// луч прицела шёл мимо камеры и рамка вставала не на тот блок.
    /// Меньше нуля — не знаем (первое лицо, первый кадр).
    f32 cameraBoom = -1.f;
    u16 held    = 0;   ///< CommandHold
    u16 pressed = 0;   ///< CommandPress

    bool holds(CommandHold h) const    { return (held & h) != 0; }
    bool presses(CommandPress p) const { return (pressed & p) != 0; }
};

/// Команда в том виде, в каком её понимает Player::update.
///
/// Защита и добыча — удержание ИЛИ нажатие этого такта: касание и
/// первый опрос удержания приходятся на разные такты, и без «или»
/// защита вставала бы на такт позже касания — а окно парирования всего
/// двести двадцать миллисекунд.
inline PlayerInput toInput(const PlayerCommand& c) {
    PlayerInput in;
    in.moveAxis        = c.move;
    in.jumpPressed     = c.presses(PRESS_JUMP);
    in.jumpHeld        = c.holds(HOLD_JUMP);
    in.sprint          = c.holds(HOLD_SPRINT);
    in.attackPressed   = c.presses(PRESS_ATTACK);
    in.attackHeld      = c.holds(HOLD_ATTACK);
    in.finisherInput   = c.presses(PRESS_FINISHER);
    in.interactPressed = c.presses(PRESS_INTERACT);
    in.dashPressed     = c.presses(PRESS_DASH);
    in.blockHeld       = c.holds(HOLD_BLOCK) || c.presses(PRESS_BLOCK);
    in.cameraBoom      = c.cameraBoom;
    return in;
}

} // namespace player
