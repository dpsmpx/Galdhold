/**
 * @file participants.h
 * @brief Участники глазами систем мира (DECISIONS Р3).
 *
 * Системы мира — появление существ, их ИИ, подгрузка чанков — живут
 * вокруг участников, а не вокруг одного игрока: рядом с каждым
 * участником идёт активная симуляция (L0). Сколько участников и кто
 * из них сидит за этим устройством, системам мира неважно: они
 * получают список — чья сущность и где она.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/entity.h"
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <span>
#include <vector>

namespace sim {

struct ParticipantView {
    /// Тело участника в мире. Невалидно — участник есть, но тела у
    /// него сейчас нет: мир вокруг него живёт, а напасть не на кого.
    ecs::Entity entity{};
    glm::vec3   position{ 0.f };
    /// Куда смотрит участник (взгляд камеры). Нулевой — неизвестно:
    /// тот, кто смотрит, не знает, кто у него за спиной (гоблин, роль
    /// stalker, нападает, только пока на него не смотрят).
    glm::vec3   look{ 0.f };
};

using Participants = std::span<const ParticipantView>;

/// Список из одного участника — для вызова в одно выражение:
/// `updateMobs(world, reg, sim::one({ player, pos }), dt)`. Временный
/// ParticipantView живёт до конца выражения, то есть дольше вызова.
inline Participants one(const ParticipantView& p) { return Participants(&p, 1); }

/// Ближайший к точке участник по горизонтали; nullptr — список пуст.
inline const ParticipantView* nearestParticipant(Participants who, const glm::vec3& at) {
    const ParticipantView* best = nullptr;
    f32 bestD2 = 0.f;
    for (const ParticipantView& p : who) {
        const f32 dx = p.position.x - at.x, dz = p.position.z - at.z;
        const f32 d2 = dx * dx + dz * dz;
        if (!best || d2 < bestD2) { best = &p; bestD2 = d2; }
    }
    return best;
}

/// Квадрат горизонтального расстояния до ближайшего участника;
/// бесконечность не нужна — пустой список даёт очень большое число.
inline f32 nearestParticipantDist2(Participants who, const glm::vec3& at) {
    f32 best = 3.0e38f;
    for (const ParticipantView& p : who) {
        const f32 dx = p.position.x - at.x, dz = p.position.z - at.z;
        best = std::min(best, dx * dx + dz * dz);
    }
    return best;
}

/// Ячейки сетки со стороной `cell` блоков вокруг всех участников:
/// своя и по `ring` соседних в каждую сторону, без повторов. Так
/// системы, что ищут постройки по супер-чанкам, обходят окрестности
/// всех участников, не проходя общие ячейки дважды.
inline std::vector<glm::ivec2> cellsAround(Participants who, f32 cell, i32 ring) {
    std::vector<glm::ivec2> out;
    for (const ParticipantView& p : who) {
        const i32 cx = (i32)std::floor(p.position.x / cell);
        const i32 cz = (i32)std::floor(p.position.z / cell);
        for (i32 dz = -ring; dz <= ring; ++dz)
            for (i32 dx = -ring; dx <= ring; ++dx) {
                const glm::ivec2 c{ cx + dx, cz + dz };
                if (std::find(out.begin(), out.end(), c) == out.end()) out.push_back(c);
            }
    }
    return out;
}

} // namespace sim
