/**
 * @file npc_ai.h
 * @brief NPC: роли, диалоги с ветвлением, поведение жителей.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"
#include "../world/chunk_manager.h"
#include "npc_def.h"
#include "../sim/participants.h"
#include "../world/day_cycle.h"

namespace npc {

/// Обновление всех NPC: FSM, физика, реакции на игрока и врагов.
///
/// Правила:
///   - Guard: атакует врагов в радиусе; ведёт себя как стражник.
///   - QuestGiver / Trader / Blacksmith / Healer: Idle / Wander,
///     останавливаются при диалоге.
///   - Villager: Idle / Wander, убегают от врагов.
///   - Все NPC: при получении урона переходят в Flee/Combat.
///
/// `who` — участники: стража видит врагом любого из них, кто в ссоре
/// с её фракцией, а житель бежит от ближайшего.
///
/// `day` — часы мира: по ним житель решает, работать ему, отдыхать
/// или спать (`npc::daypartOf`). Без них деревня жила одними
/// приказами поселения и ночью бродила по улицам, потому что вне
/// рабочих часов приказа просто нет.
void updateNpcs(world::ChunkManager& world,
                ecs::Registry& reg,
                sim::Participants who,
                const world::DayCycle& day,
                f32 dt);

/// Найти ближайшего NPC, доступного для взаимодействия.
/// Возвращает 0, если рядом нет никого.
ecs::Entity findInteractableNpc(ecs::Registry& reg,
                                const glm::vec3& playerPos,
                                f32 maxDist);

} // namespace npc
