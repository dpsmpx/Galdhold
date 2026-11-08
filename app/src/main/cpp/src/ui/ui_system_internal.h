/**
 * @file ui_system_internal.h
 * @brief Интерфейс: общее для файлов UiSystem — заголовки и
 * сокращения имён. Только для ui_system*.cpp.
 */
#pragma once
#include "ui_system.h"
#include "game_atlas.h"
#include "hud_layout.h"
#include "slider.h"
#include "hud_resources.h"
#include "font_data.h"
#include "../combat/weapon.h"
#include "../combat/resonance.h"
#include "../combat/enchantment.h"
#include "../combat/components.h"
#include "../combat/hurt_marks.h"
#include "../progression/progression.h"
#include "../progression/skill_tree.h"
#include "../quests/quest.h"
#include "../quests/quest_def.h"
#include "../quests/story.h"
#include "../npc/dialogue.h"
#include "../npc/npc_def.h"
#include "../factions/faction.h"
#include "../items/item_def.h"
#include "item_stats.h"
#include "../items/item_use.h"
#include "../items/item_pickup.h"
#include "../items/tools.h"
#include "../trade/trade.h"
#include "../world/enchant_altar.h"
#include "../world/gen_layers.h"
#include "../world/world_spec.h"
#include "../config/settings.h"
#include "../config/localization.h"
#include "../audio/audio_events.h"
#include "../ecs/components.h"
#include "../core/log.h"
#include "../platform/assets.h"
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <functional>
#include <string>
#include <vector>

namespace ui {

using namespace progression;
namespace cfg = config;
using cfg::StrKey;
using cfg::T;

} // namespace ui
