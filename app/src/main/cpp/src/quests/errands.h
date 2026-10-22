/**
 * @file errands.h
 * @brief Квесты: дело к жителю своей деревни — «доставь» и «защити».
 *
 * Решение автора 22 октября 2026. «Доставь» выдаёт и сдаёт разговор
 * (npc/dialogue.cpp, quests::turnsInWith); здесь — то, что идёт в мире
 * само, такт за тактом:
 *   - получатель «доставь» умер — задание провалено;
 *   - «защити»: участник пришёл к месту работы, работник на месте и за
 *     делом — на него выходит стая (вид — Quest::tmpl.targetMobId,
 *     сколько — по сложности задания, не по настройкам: Р23);
 *     продержаться requiredCount секунд, работник всё это время стоит
 *     на месте (npc::NpcAI::holdAtWork); работник погиб — задание
 *     провалено, и гибель настоящая: смерть жителя пишет поселению
 *     спавнер жителей, как всякую.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"
#include "../sim/participants.h"
#include "quest_def.h"

namespace world { class ChunkManager; }

namespace quests {

/// Сколько тварей выходит на работника — по сложности задания: от двух,
/// не больше стаи (mobs::GROUP_MAX).
u32 defendPackSize(QuestDifficulty d);

/// Дела к жителям у участника `who` за такт. `all` — все участники:
/// стая не встаёт у другого на глазах. true — что-то изменилось.
bool tickErrands(ecs::Registry& reg, world::ChunkManager& world,
                 const sim::ParticipantView& who, sim::Participants all, f32 dt);

} // namespace quests
