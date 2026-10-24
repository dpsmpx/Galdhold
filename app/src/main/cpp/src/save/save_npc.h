/**
 * @file save_npc.h
 * @brief Сохранения: бинарный формат, сжатие, дельты мира, слоты.
 */
#pragma once
#include "../core/types.h"
#include "../mobs/spawner.h"
#include "../world/hazards.h"
#include "save_format.h"

namespace save {

/// Вскрытые тайники.
///
/// Список того, что в мире УЖЕ случилось и не должно случиться
/// снова.
void serializeTreasures(ByteWriter& w, const hazards::TreasureKeeper& keeper);
bool deserializeTreasures(ByteReader& r, hazards::TreasureKeeper& keeper);

/// Побеждённые боссы — там же и по той же причине. Спавнер вправе
/// не передаваться (проверки, инструменты): тогда пишется пустой
/// список, а прочитанный выбрасывается.
void serializeBosses(ByteWriter& w, const mobs::Spawner* spawner);
bool deserializeBosses(ByteReader& r, mobs::Spawner* spawner);
/// Сработавшие засады и нападение на стартовую деревню
/// (Spawner::sprungKeys): без них после загрузки они случались бы снова.
void serializeSprung(ByteWriter& w, const mobs::Spawner* spawner);
bool deserializeSprung(ByteReader& r, mobs::Spawner* spawner);
/// Вычищенные гарнизоны (Spawner::clearedGarrisons) и павшие по местам
/// (Spawner::slainGarrisonSeats): без них после загрузки комнаты
/// подземелья, дерево-данж и замок заполнялись снова. Чтение убирает из
/// реестра тварей, которых сохранение знает павшими (Spawner::setGarrisons).
void serializeGarrisons(ByteWriter& w, const mobs::Spawner* spawner, const ecs::Registry& reg);
bool deserializeGarrisons(ByteReader& r, mobs::Spawner* spawner, ecs::Registry& reg);

} // namespace save
