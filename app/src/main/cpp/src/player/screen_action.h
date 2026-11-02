/**
 * @file screen_action.h
 * @brief Действие участника из экрана интерфейса — командой на такт.
 *
 * Движение, бой и добыча идут командами (player_command.h), а экраны
 * меняли мир прямо из обработчиков касаний: пили эликсир, продавали,
 * ковали, отвечали жителю. Теперь экран только говорит, ЧТО сделать,
 * — действием (ScreenAction), — а делает такт, исполняя очередь
 * (sim::CommandQueue) за участника, от чьего имени оно пришло
 * (DECISIONS Р3). Цели — устойчивыми номерами (ecs/stable_id.h):
 * торговец и собеседник называются так, чтобы их узнал и другой
 * участник, и сохранение.
 *
 * Итог (ScreenOutcome) возвращается интерфейсу того участника, чьё
 * это было действие: звук, строка состояния, уведомление.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"
#include "../ecs/stable_id.h"
#include <array>
#include <glm/glm.hpp>
#include <string>

namespace world { class ChunkManager; }

namespace player {

class Player;

enum class ScreenActionKind : u8 {
    UseItem,          ///< slot: ячейка
    EquipHotbar,      ///< slot: ячейка пояса (сквозной номер)
    TapHotbar,        ///< slot: номер на поясе, 0..8
    MoveItem,         ///< slot → dst: кнопка «в пояс» и т. п.
    DragItem,         ///< slot → dst, count: перенос пальцем
    DropItem,         ///< slot
    SortBag,
    Craft,            ///< recipe
    Repair,           ///< dst: ячейка (−1 — в руке)
    Enchant,          ///< recipe
    TradeBuy,         ///< target — торговец, item, count
    TradeSell,        ///< target — торговец, item, count, dst — ячейка (−1 — первая такая)
    DialogueChoice,   ///< target — собеседник, slot — номер выбора, dst — узел
    CloseDialogue,
    SpendAttributes,  ///< attrs — сколько очков в каждую из четырёх
    UnlockSkill,      ///< recipe — узел древа
    AddMarker,        ///< at, text, color — своя метка на карте (3.3.11)
    EditMarker,       ///< marker, text, color
    RemoveMarker,     ///< marker
};

struct ScreenAction {
    ScreenActionKind kind = ScreenActionKind::UseItem;
    u32 slot   = 0;
    i32 dst    = -1;
    u32 recipe = 0;
    u16 item   = 0;
    u16 count  = 0;
    u64 target = ecs::NO_STABLE_ID;
    std::array<i8, 4> attrs{};
    /// Метки на карте (map::Marker): номер, колонка, название, цвет.
    u32 marker = 0;
    glm::ivec2 at{ 0 };
    std::string text;
    u8 color = 0;
};

/// Что вышло. result — код своего вида: items::UseResult,
/// crafting::CraftStatus, trade::TradeResult, world::EnchantResult;
/// для AddMarker — номер новой метки + 1 (0 — не вышло); для
/// остального — 1, если получилось.
struct ScreenOutcome {
    ScreenActionKind kind = ScreenActionKind::UseItem;
    i32  result = 0;
    u16  itemId = 0;              ///< что было в ячейке до действия
    bool dialogueGoesOn = true;   ///< разговор продолжается
    i32  spent = 0;               ///< вложено очков характеристик
    /// Где идёт дело — оттуда и звук (ROADMAP 3.3.8): станок, алтарь,
    /// торговец; без них — сам участник.
    glm::vec3 at{ 0.f };
    /// Ремесло: блок станка, которым сделано (WORKBENCH, ANVIL,
    /// ALCHEMY_TABLE); AIR — руками.
    u16  station = 0;
    /// Что делали руками или как латали (crafting::Work) — так и звучит.
    u8   work = 0;
};

/// Мир, в котором исполняется действие.
struct ActionScene {
    ecs::Registry&        reg;
    world::ChunkManager&  world;
};

/// Исполнить действие за участника `actor`. Всё проверяется заново:
/// действие пришло из экрана такт назад, и мир мог измениться —
/// торговец уйти, узел разговора смениться, очки кончиться.
ScreenOutcome perform(ActionScene scene, Player& actor, const ScreenAction& a);

} // namespace player
