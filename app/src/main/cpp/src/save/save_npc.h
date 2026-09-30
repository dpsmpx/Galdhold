/**
 * @file save_npc.h
 * @brief Сохранения: бинарный формат, сжатие, дельты мира, слоты.
 */
#pragma once
#include "../core/types.h"
#include "../mobs/spawner.h"
#include "../npc/npc_spawner.h"
#include "../world/hazards.h"
#include "save_format.h"

namespace save {

/// Сохранение поселений (settlement::Settlements).
///
/// Позиция, здоровье и состояние FSM жителей не сохраняются: они
/// детерминированно вселяются заново из записей поселения, когда
/// участник подходит к деревне. Сама деревня — база из зерна плюс
/// отклонения, и сохраняются только отклонения: кто умер, что на
/// складе, до какого времени посчитано.
void serializeSettlements(ByteWriter& w, const npc::NpcSpawner& spawner);
/// Читает отклонения поселений и отдаёт их спавнеру.
/// @return false при повреждённых данных
bool deserializeSettlements(ByteReader& r, npc::NpcSpawner& spawner);

/// Вскрытые тайники.
///
/// Лежит рядом с убитыми NPC, потому что это то же самое: список
/// того, что в мире УЖЕ случилось и не должно случиться снова.
void serializeTreasures(ByteWriter& w, const hazards::TreasureKeeper& keeper);
bool deserializeTreasures(ByteReader& r, hazards::TreasureKeeper& keeper);

/// Побеждённые боссы — там же и по той же причине. Спавнер вправе
/// не передаваться (проверки, инструменты): тогда пишется пустой
/// список, а прочитанный выбрасывается.
void serializeBosses(ByteWriter& w, const mobs::Spawner* spawner);
bool deserializeBosses(ByteReader& r, mobs::Spawner* spawner);

} // namespace save
