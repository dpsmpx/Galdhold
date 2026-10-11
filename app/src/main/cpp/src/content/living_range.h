/**
 * @file living_range.h
 * @brief Круг живого мира вокруг участников при тяжёлой нагрузке
 *        «Шире живой мир» (ROADMAP 3.5.3).
 *
 * Одна величина на оба спавнера — тварей (mobs::Spawner) и жителей
 * (npc::NpcSpawner): во сколько раз шире круг, в котором они появляются
 * и живут. Включает её настройка устройства (cfg::Settings::wideWorld),
 * спавнерам она приходит через setWide.
 */
#pragma once
#include "../core/types.h"

namespace content {

constexpr u32 WIDE_WORLD_SCALE = 2;

} // namespace content
