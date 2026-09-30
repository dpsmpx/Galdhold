/**
 * @file command_queue.h
 * @brief Команды участников на такты симуляции (DECISIONS Р3).
 *
 * Кадр движка идёт так:
 *
 *     ввод → команда → участник → симуляция (такт) → состояние → представление
 *
 * Симуляция не читает ввод сама: ни экранных кнопок, ни клавиатуры,
 * ни положения пальца. Она получает команды — что участник сделал на
 * таком-то такте — и исполняет их. Откуда команда пришла, ей всё
 * равно: от ввода на этом устройстве, из записи сценария или (на
 * этапе кооператива) от гостя по сети. Сетевого кода здесь нет —
 * только место, куда он потом положит команды.
 *
 * Что внутри команды, решает потребитель движка: у VoxelRPG это
 * player::PlayerCommand.
 */
#pragma once
#include "../core/types.h"
#include <vector>

namespace sim {

/// Номер участника: 0 — тот, кто держит мир, дальше — гости.
using ParticipantId = u32;
constexpr ParticipantId HOST_PARTICIPANT = 0;

template<typename Cmd>
class CommandQueue {
public:
    /// Команда участника `who` на такт `tick`.
    void push(u64 tick, ParticipantId who, const Cmd& cmd) {
        q_.push_back(Entry{ tick, who, cmd });
    }

    /// Исполнить команды такта `tick`: f(who, cmd) в порядке прихода.
    /// Опоздавшие — с номером такта меньше — исполняются тем же
    /// тактом, а не теряются: такт уже прошёл, и назад его не
    /// вернуть. Команды будущих тактов ждут своего.
    template<typename F>
    void drain(u64 tick, F&& f) {
        usize keep = 0;
        for (usize i = 0; i < q_.size(); ++i) {
            if (q_[i].tick <= tick) f(q_[i].who, q_[i].cmd);
            else                    q_[keep++] = q_[i];
        }
        q_.resize(keep);
    }

    usize pending() const { return q_.size(); }
    void  clear() { q_.clear(); }

private:
    struct Entry {
        u64           tick;
        ParticipantId who;
        Cmd           cmd;
    };
    std::vector<Entry> q_;
};

} // namespace sim
