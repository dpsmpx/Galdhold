/**
 * @file errands.h
 * @brief Квесты: дело к жителю своей деревни — «доставь» и «защити».
 *
 * Решение автора 22 октября 2026. «Доставь» выдаёт и сдаёт разговор
 * (npc/dialogue.cpp, quests::turnsInWith); здесь — то, что идёт в мире
 * само, такт за тактом:
 *   - получатель «доставь» умер — задание провалено;
 *   - «защити»: участник пришёл к месту работы днём — работник выходит
 *     туда (даже если сегодня уже работал), и на него выходит стая (вид —
 *     Quest::tmpl.targetMobId, сколько — по сложности мира, не по
 *     настройкам: Р23); перебили — выходит следующая волна;
 *     продержаться requiredCount секунд, работник всё это время стоит
 *     на месте (npc::NpcAI::holdAtWork); работник погиб — задание
 *     провалено, и гибель настоящая: смерть жителя пишет поселению
 *     спавнер жителей, как всякую. Защитник ушёл от места или работника
 *     нет в мире (стая не сохраняется: загрузка посреди боя) — бой
 *     начнётся заново.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"
#include "../sim/participants.h"
#include "quest.h"
#include "quest_def.h"
#include <vector>

namespace world { class ChunkManager; }

namespace quests {

/// Сколько тварей в волне на работника — по сложности мира (Р23; пока
/// она одна — лёгкая), не больше стаи (mobs::GROUP_MAX). Сложность
/// задания меняет время и награду.
u32 defendPackSize();

/// Работника «защити» отпустить с места: поручение кончилось не боем —
/// раздатчик погиб (resolveGiverFate). Иначе он стоял бы у места
/// работы вечно.
void releaseErrandWorker(ecs::Registry& reg, const Quest& q);

/// Дела к жителям у участника `who` за такт. `all` — все участники:
/// стая не встаёт у другого на глазах. Погиб получатель или работник —
/// поручение проваливается (failQuest), название — в `lost`. true —
/// что-то изменилось.
bool tickErrands(ecs::Registry& reg, world::ChunkManager& world,
                 const sim::ParticipantView& who, sim::Participants all, f32 dt,
                 std::vector<LostQuest>* lost = nullptr);

} // namespace quests
