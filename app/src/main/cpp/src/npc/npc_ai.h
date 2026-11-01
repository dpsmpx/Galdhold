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

/// Сколько секунд защитник гонится за участником, ударившим жителя у
/// него на глазах (NPC-008): тревога — дело минуты, а не суток; дальше
/// говорит отметка «напал» у поселения (settlement::ASSAULT_MARK_DAYS).
constexpr f32 ASSAULT_ALERT_S = 30.f;

/// Обновление всех NPC: FSM, физика, реакции на игрока и врагов.
///
/// Правила:
///   - Guard: атакует врагов в радиусе; ведёт себя как стражник.
///   - QuestGiver / Trader / Blacksmith / Healer: Idle / Wander,
///     останавливаются при диалоге.
///   - Villager: Idle / Wander, убегают от врагов.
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

/// Говорит ли с жителем хоть один участник (ActiveDialogue: active и
/// npcEntity — он). Одна правда о разговоре — у участника, а не флагом
/// у жителя (аудит AA-готовности, NPC-001).
bool inDialogue(ecs::Registry& reg, sim::Participants who, ecs::Entity npc);

/// Житель уходит из мира — деспавн, переезд, гибель, — и предложенные им
/// и не взятые задания уходят вместе с ним. Иначе они лежали бы в
/// реестре ничьими и держали свою причину занятой (ROADMAP 3.2.1, шаг 9:
/// одна причина — одно поручение): у нового раздатчика поручения о той
/// же беде не было бы до перезагрузки. Главы сюжета остаются — их ведёт
/// сюжет, а не раздатчик (quests::offerNextChapter).
void forgetOffers(ecs::Registry& reg, ecs::Entity npc);

} // namespace npc
