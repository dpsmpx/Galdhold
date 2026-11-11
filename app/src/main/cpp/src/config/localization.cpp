/**
 * @file localization.cpp
 * @brief Настройки, локализация, счётчик игрового времени.
 */
#include "localization.h"
#include "../core/log.h"
#include "../data/toml.h"
#include <cstdarg>
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

namespace config {

// ============================================================
// Английская таблица
// ============================================================
namespace en {

static const char* EN[STR_KEY_COUNT] = {
    /* None */              "?",

    /* Ok */                "OK",
    /* Cancel */            "Cancel",
    /* Yes */               "Yes",
    /* No */                "No",
    /* Back */              "Back",
    /* Close */             "Close",
    /* Save */              "Save",
    /* Load */              "Load",
    /* Delete */            "Delete",
    /* Reset */             "Reset",
    /* Apply */             "Apply",
    /* Volume */            "Volume",
    /* Sensitivity */       "Sensitivity",
    /* Language_ */         "Language",
    /* Enabled */           "Enabled",
    /* Disabled */          "Disabled",

    /* Menu_NewGame */      "New Game",
    /* Menu_Continue */     "Continue",
    /* Menu_Settings */     "Settings",
    /* Menu_Quit */         "Quit",
    /* Menu_QuitAsk */      "Quit the game?",
    /* Menu_QuitYes */      "Quit",
    /* Menu_Pause */        "PAUSED",
    /* Menu_PauseWorldGoesOn */ "Not paused: danger goes on",
    /* Menu_Resume */       "RESUME",
    /* Menu_Inventory */    "BAG",
    /* Menu_Skills */       "SKILLS",
    /* Menu_Attributes */   "ATTRIBUTES",
    /* Menu_Quests */       "QUEST LOG",
    /* Menu_Reputation */   "REPUTATION",
    /* Menu_SaveLoad */     "SAVE / LOAD",
    /* Menu_Crafting */     "CRAFTING",
    /* Menu_Trade */        "TRADE",
    /* Menu_Worlds */       "WORLDS",
    /* Menu_MainMenu */     "MAIN MENU",
    /* Menu_Play */         "PLAY",
    /* Menu_GameTitle */    "GALDHOLD",
    /* Menu_GroupCharacter */ "CHARACTER",
    /* Menu_GroupWorld */   "WORLD",
    /* Menu_GroupStats */   "STATISTICS",
    /* Menu_GroupLibrary */ "LIBRARY",
    /* Menu_Books */        "BOOKS",
    /* Menu_Events */       "EVENTS",
    /* Events_Empty */      "Nothing has happened yet",
    /* Book_Contents */     "Contents",
    /* Menu_Presentation */ "Presentation",
    /* Present_Loading */   "Building the scene...",
    /* Present_Next */      "NEXT",
    /* Present_Stages */    "STAGES",

    /* World_Title */       "WORLDS",
    /* World_New */         "NEW WORLD",
    /* World_Create */      "CREATE",
    /* World_Open */        "OPEN",
    /* World_Empty */       "Empty",
    /* World_Name */        "NAME",
    /* World_Seed */        "SEED",
    /* World_RandomSeed */  "RANDOM",
    /* World_Current */     "CURRENT",
    /* World_Export */      "EXPORT",
    /* World_Import */      "IMPORT",
    /* World_DeleteAsk */   "Delete this world?",

    /* Hud_Health */        "HEALTH",
    /* Hud_Mana */          "MANA",
    /* Hud_Stamina */       "STAMINA",
    /* Hud_Gold */          "Gold",
    /* Hud_Xp */            "XP",
    /* Hud_Level */         "LV",
    /* Hud_Resonance */     "RESONANCE",
    /* Hud_FinisherReady */ "FINISHER READY!",
    /* Hud_ActiveQuests */  "Active quests",
    /* Hud_Air */           "Air",

    /* Inv_Title */         "BAG",
    /* Inv_Use */           "Use",
    /* Inv_Drop */          "Drop",
    /* Inv_Sort */          "Sort",
    /* Inv_Equipped */      "EQUIPPED",
    /* Inv_Hotbar */        "BELT",
    /* Inv_Hint_Tap */      "Tap to use",
    /* Inv_Hint_LongTap */  "Long tap to drop",
    /* Inv_Wear */          "Wear",
    /* Inv_TakeOff */       "Take off",

    /* Craft_Title */       "CRAFTING",
    /* Craft_Workbench */   "Workbench",
    /* Craft_Anvil */       "Anvil",
    /* Craft_Alchemy */     "Alchemy Table",
    /* Craft_ByHand */      "By hand",
    /* Craft_Ingredients */ "Ingredients",
    /* Craft_Required */    "Required",
    /* Craft_Button */      "CRAFT",
    /* Craft_Select */      "Select a recipe",

    /* Trade_Title */       "TRADE",
    /* Trade_Buy */         "BUY",
    /* Trade_Sell */        "SELL",
    /* Trade_Price */       "Price",
    /* Trade_NothingToBuy */ "Nothing for sale",

    /* Quest_Title */       "QUEST LOG",
    /* Quest_Active */      "Active Quests",
    /* Quest_Completed */   "Completed",
    /* Quest_None */        "No active quests.",
    /* Quest_Rewards */    "Rewards",

    /* Rep_Title */         "REPUTATION",

    /* Settings_Title */    "SETTINGS",
    /* Settings_Input */    "Input",
    /* Settings_Ui */       "UI",
    /* Settings_Audio */    "Audio",
    /* Settings_Game */     "Game",
    /* Settings_Render */   "Graphics",
    /* Settings_ResetAll */ "Reset to defaults",
    /* Settings_CameraSens */"Camera Sensitivity",
    /* Settings_InvertX */  "Invert X",
    /* Settings_InvertY */  "Invert Y",
    /* Settings_JoystickLeft */"Joystick Left Side",
    /* Settings_JoystickRadius */"Joystick Radius",
    /* Settings_JoystickDeadzone */"Joystick Deadzone",
    /* Settings_JoystickOpacity */"Joystick Opacity",
    /* Settings_ButtonScale */   "Button Size",
    /* Settings_ButtonOpacity */ "Button Opacity",
    /* Settings_ButtonLayout */  "Interface Layout",
    /* Settings_LayoutHint */    "Drag a button or a panel to move it. Tap it to change its size",
    /* Settings_ResetLayout */   "Defaults",
    /* Layout_UndoChanges */     "Undo changes",
    /* Layout_LeaveAsk */        "Leave without applying? The new layout will be lost",
    /* Layout_Leave */           "Leave",
    /* Settings_LayoutSize */    "Size",
    /* Settings_UiScale */  "UI Scale",
    /* Settings_UiOpacity */"UI Opacity",
    /* Settings_ShowFps */  "Show FPS",
    /* Settings_Minimap */  "Minimap",
    /* Map_North */         "N",
    /* Map_Title */         "MAP",
    /* Map_Markers */       "Markers",
    /* Map_MarkersHint */   "Tap anywhere to add your marker",
    /* Map_MarkerNew */     "New marker",
    /* Map_MarkerCreate */  "Create",
    /* Map_MarkerSave */    "Save",
    /* Map_MarkerDelete */  "Delete",
    /* Settings_ShowCoordinates */"Show coordinates",
    /* Settings_ShowTargetOutline */"Highlight target",
    /* Settings_Fullscreen */ "Fullscreen",
    /* Settings_Master */   "Master Volume",
    /* Settings_Music */    "Music Volume",
    /* Settings_Sfx */      "SFX Volume",
    /* Settings_Language */ "Language",
    /* Settings_Autosave */ "Autosave",
    /* Settings_AutosaveInterval */"Autosave Interval",
    /* Settings_Logging */   "Write Log File",
    /* Settings_CameraShake */ "Camera Shake",
    /* Settings_ViewDistance */"View Distance",
    /* Gfx_GroupGeneral */ "General",
    /* Gfx_GroupWorld */ "World",
    /* Gfx_GroupLighting */ "Lighting",
    /* Gfx_GroupImage */ "Image & objects",
    /* Gfx_GroupHeavy */ "Heavy load",
    /* Gfx_Preset */ "Graphics Preset",
    /* Gfx_Fov */ "Field of View",
    /* Gfx_RenderScale */ "Render Scale",
    /* Gfx_Vsync */ "Vertical Sync",
    /* Gfx_FpsLimit */ "Frame Limit",
    /* Gfx_NoLimit */ "None",
    /* Gfx_Brightness */ "Brightness",
    /* Gfx_DynamicRes */ "Dynamic Resolution",
    /* Gfx_Vegetation */ "Vegetation",
    /* Gfx_VegetationAnim */ "Vegetation Animation",
    /* Gfx_Sky */ "Sky",
    /* Gfx_Particles */ "Particles & Weather",
    /* Gfx_Ao */ "Ambient Occlusion",
    /* Gfx_Lights */ "Dynamic Lights",
    /* Gfx_Shadows */ "Shadows",
    /* Gfx_AntiAliasing */ "Anti-Aliasing",
    /* Gfx_EntityDistance */ "Entity Distance",
    /* Gfx_ObjectDetail */ "Object Detail",
    /* Gfx_LodDistance */ "Full detail up to",
    /* Gfx_LodEverywhere */ "everywhere",
    /* Gfx_Low */ "Low",
    /* Gfx_Medium */ "Medium",
    /* Gfx_High */ "High",
    /* Gfx_Custom */ "Custom",
    /* Gfx_Maximum */ "Maximum",
    /* Gfx_Full */ "Full",
    /* Gfx_FloraFar */ "Farther Vegetation",
    /* Gfx_ShadowFlora */ "Full Plant Shadows",
    /* Gfx_MaxConfirm */ "Maximum is only for the most powerful devices: performance will drop noticeably.",
    /* Gfx_Off */ "Off",
    /* Gfx_Balanced */ "Balanced",
    /* Gfx_Performance */ "Performance",
    /* Gfx_Short */ "Short",
    /* Gfx_Normal */ "Normal",
    /* Gfx_Long */ "Long",
    /* Gfx_AutoTune */ "Auto-tune",
    /* Notif_GraphicsLowered */ "Auto-tune: graphics lowered",
    /* Notif_GraphicsRaised */ "Auto-tune: graphics raised",
    /* Gfx_FrameFloor */ "30 FPS floor",
    /* Notif_GraphicsFloor */ "Under 30 FPS: graphics lowered",
    /* Notif_VsyncHighRate */ "Vsync above 60 Hz: graphics will drop to keep the screen rate",
    /* Gfx_HeavyLoad */ "Allow heavy load",
    /* Gfx_HeavyLoadOn */ "Heavy load allowed",
    /* Gfx_HeavyConfirm */ "Extreme settings may critically reduce performance. Allow?",
    /* Gfx_HeavyAllow */ "Allow",
    /* Gfx_HeavyNoFloor */ "30 FPS floor off",
    /* Gfx_HeavyFarView */ "Past view limit",
    /* Gfx_HeavyFullDetail */ "Full detail far away",
    /* Gfx_HeavyLiveWater */ "Living water",
    /* Gfx_HeavyWideWorld */ "Wider living world",
    /* Gfx_HeavyVoice */ "Speech synthesis",
    /* Gfx_Later */ "later",
    /* Gfx_AaFast */ "FXAA",
    /* Gfx_Aa2x */ "MSAA 2x",
    /* Gfx_Aa4x */ "MSAA 4x",
    /* Gfx_PerfScore */ "Performance",
    /* Gfx_PerfMeasuring */ "measuring...",
    /* Gfx_PerfExcellent */ "Excellent",
    /* Gfx_PerfGood */ "Good",
    /* Gfx_PerfNormal */ "Fair",
    /* Gfx_PerfBad */ "Poor",
    /* Gfx_PerfCritical */ "Critical",
    /* Gfx_CostTitle */ "Load:",
    /* Gfx_CostLow */ "low",
    /* Gfx_CostNoticeable */ "noticeable",
    /* Gfx_CostHigh */ "high",
    /* Iso_Title */         "ISOMETRIC WORLD MAP",
    /* Iso_Open */          "Isometric world map",
    /* Iso_Size */          "Area size",
    /* Iso_View */          "Viewing side",
    /* Iso_Preview */       "Preview",
    /* Iso_Done */          "Done",
    /* Iso_North */         "North",
    /* Iso_East */          "East",
    /* Iso_South */         "South",
    /* Iso_West */          "West",
    /* Iso_Center */        "Centre",
    /* Iso_Preparing */     "Preparing terrain...",
    /* Iso_Rendering */     "Rendering map...",
    /* Iso_Saving */        "Saving...",
    /* Iso_Saved */         "Map saved",
    /* Iso_PreviewWait */   "Preview is being prepared",
    /* Iso_ErrMemory */     "Not enough memory",
    /* Iso_ErrGeneration */ "World did not finish generating",
    /* Iso_ErrTarget */     "Render target error",
    /* Iso_ErrSave */       "Could not save the file",
    /* GenL_Title */        "WORLD GENERATION LAYERS",
    /* GenL_Open */         "World generation layers",
    /* GenL_Around */       "Around me",
    /* GenL_Scale */        "Blocks per pixel",
    /* GenL_Busy */         "Computing",

    /* Legal_Title */       "LEGAL INFORMATION",
    /* Legal_Open */        "Legal information",
    /* Legal_Copyright */   "Galdhold. Copyright (c) 2026 dpsmpx. All rights reserved.",
    /* Legal_Rights */      "Proprietary software. Rights not expressly granted are reserved by the copyright holder.",
    /* Legal_PrivacyHead */ "Your data",
    /* Legal_Privacy */     "The game does not collect or send personal data: it has no network access. Saves, settings, the log and the crash report stay on your device; the log can be turned off in Settings.",
    /* Legal_ThirdParty */  "Third-party components and their licenses",
    /* Legal_NoNotices */   "The notices file is missing from this build.",

    /* Debug_Open */        "Debug window",

    /* Notif_LevelUp */     "New level",
    /* Notif_Crafted */     "Crafted!",
    /* Notif_Saved */       "Saved",
    /* Notif_Loaded */      "Loaded",
    /* Notif_Deleted */     "Deleted",
    /* Notif_RepGained */   "Reputation changed",
    /* Notif_Loading */     "Generating world...",
    /* Notif_Died */        "You died",
    /* Notif_Respawned */   "Back at the well",
    /* Notif_WellBound */   "Well remembered",
    /* Notif_LairWolves */    "A wolf den — only wolves roam here",
    /* Notif_LairSkeletons */ "Bone fields — only skeletons roam here",
    /* Notif_LairGoblins */   "A goblin camp — only goblins roam here",
    /* Notif_LairSlimes */    "A slime bog — only slimes roam here",
    /* Notif_Fall */          "A hard landing",
    /* Notif_Trap */          "A trap!",
    /* Notif_Treasure */      "A cache, and it is yours",
    /* Notif_VillageFarmstead */  "A farmstead: bread, and plenty of folk",
    /* Notif_VillageStonemason */ "A stonemason village: two forges, and trade",
    /* Notif_VillageGarrison */   "A garrison: stone walls and twice the guard",
    /* Notif_VillageWoodland */   "A woodland hamlet: no forge, no healer",
    /* Notif_Drowning */          "Out of air!",
    /* Hint_Parry */             "Raise the guard at the last moment to parry",

    /* HudBtn_Attack */     "Attack",
    /* HudBtn_Finisher */   "Finisher",
    /* HudBtn_Jump */       "Jump",
    /* HudBtn_Break */      "Mine",
    /* HudBtn_Place */      "Place block",
    /* HudBtn_Interact */   "Interact",
    /* HudBtn_UseItem */    "Use item",
    /* HudBtn_Camera */     "Camera",
    /* HudBtn_Dash */       "Dash",
    /* HudBtn_Block */      "Guard",
    /* HudBtn_Menu */       "Menu",
    /* HudBtn_Bag */        "Bag",
    /* HudTip_Attack */     "Strike what is in front of you",
    /* HudTip_Finisher */   "Spend resonance on a heavy blow",
    /* HudTip_Jump */       "Jump; hold in water to swim up",
    /* HudTip_Break */      "Hold to break the block in your sight",
    /* HudTip_Place */      "Place the block from the selected belt cell",
    /* HudTip_Interact */   "Talk, open or take what you look at",
    /* HudTip_UseItem */    "Use the item in the selected belt cell",
    /* HudTip_Camera */     "Switch between first and third person",
    /* HudTip_Dash */       "A quick dash where you are heading",
    /* HudTip_Block */      "Hold to guard; at the last moment, to parry",
    /* HudTip_Menu */       "Pause, saves and settings",
    /* HudTip_Bag */        "Your things and equipment",

    /* Binds_Title */       "Keys and buttons",
    /* Binds_Action */      "Action",
    /* Binds_Key */         "Key",
    /* Binds_Pad */         "Gamepad",
    /* Binds_PressKey */    "Press a key",
    /* Binds_PressPad */    "Press a button",
    /* Binds_CancelKey */   "Esc — cancel",
    /* Binds_CancelPad */   "Back — cancel",
    /* Binds_Reserved */    "This one is reserved by the game",
    /* Binds_ResetAsk */    "Restore default keys and buttons?",
    /* Binds_Mouse */       "Mouse",
    /* Binds_PressMouse */  "Press a mouse button",
    /* Key_Space */         "Space",
    /* Key_Backspace */     "Backspace",
    /* Key_Delete */        "Delete",
    /* Key_Tab */           "Tab",
    /* Key_Enter */         "Enter",
    /* Key_LShift */        "Left Shift",
    /* Key_RShift */        "Right Shift",
    /* Key_LCtrl */         "Left Ctrl",
    /* Key_RCtrl */         "Right Ctrl",
    /* Key_LAlt */          "Left Alt",
    /* Key_RAlt */          "Right Alt",
    /* Mouse_Left */        "LMB",
    /* Mouse_Right */       "RMB",
    /* Mouse_Middle */      "MMB",
    /* Mouse_X1 */          "Mouse 4",
    /* Mouse_X2 */          "Mouse 5",
    /* Hint_Select */       "Select",
    /* Hint_Tabs */         "Tabs",
    /* Hint_Adjust */       "Change",
    /* World_TapToType */   "Tap a field to type",
    /* World_TypeOnKeys */  "Type on the keyboard",
    /* World_SelectToType */ "Select a field to type",

    /* Hud_Use */           "USE",
    /* Hud_Talk */          "TALK",
    /* Hud_Gather */        "GATHER",
    /* Ench_Altar */        "Enchant Altar",

    /* Notif_WorldCreated */  "World created",
    /* Notif_WorldDeleted */  "World deleted",
    /* World_SlotsFull */     "All slots are taken: the new world will replace the autosave slot (P3 S3).",
    /* World_Replace */       "REPLACE",
    /* Notif_Exported */      "World exported",
    /* Notif_ExportFailed */  "Export failed",
    /* Notif_Imported */      "World imported",
    /* Notif_ImportFailed */  "Import failed",
    /* Notif_ImportBusy */    "The chosen file is still being copied — wait for it",
    /* Save_LoadNotFound */   "The world was not found: its slot is empty.",
    /* Save_LoadOtherVersion */ "This world was saved by another version of the game, "
                              "and this version cannot open it. Its files were not changed.",
    /* Save_LoadDamaged */    "The world is damaged and cannot be opened. "
                              "Its files were not changed.",
    /* Save_LoadReadError */  "The world could not be read from storage. "
                              "Its files were not changed.",
    /* Save_WriteFailed */    "The world was not saved: writing to storage failed. "
                              "Check that there is free space.",
    /* Save_NoFreeSlot */     "The world was not saved: all slots are taken. "
                              "Delete a world you do not need on the Worlds screen: "
                              "the game never writes over a taken slot by itself.",
    /* Save_WriteUnreadable */ "The world was not saved: the save would not read back. "
                              "Nothing on disk was changed.",
    /* Save_LoadPrevious */   "The last save of this world was damaged: the save "
                              "before it was opened.",
    /* World_Damaged */       "Damaged world",
    /* World_OtherVersion */  "Another game version",
    /* Save_LastOtherVersion */ "The last world did not open: it was saved by another "
                              "version of the game. It stays in the list of worlds, "
                              "its files were not changed.",
    /* Save_LastDamaged */    "The last world did not open: it is damaged. It stays in "
                              "the list of worlds, its files were not changed.",
    /* Transfer_NoSource */   "the slot is empty",
    /* Transfer_NoTarget */   "the shared folder is not available",
    /* Transfer_ReadError */  "the file could not be read",
    /* Transfer_WriteError */ "the file could not be written; check free space",
    /* Transfer_BadFile */    "this is not a Galdhold world file",
    /* Transfer_TooLarge */   "the world file is too large",
    /* Transfer_TargetBusy */ "the slot already holds a world",
    /* Transfer_OtherVersion */ "the world is from another version of the game",

    /* Start_NoVulkan */    "The game needs a graphics card with Vulkan 1.1 support, "
                            "and none was found.\n\n"
                            "Update the graphics card driver and start the game again. "
                            "If that does not help, this computer's graphics card "
                            "cannot run the game.",
    /* Start_DeviceLost */  "The graphics card stopped responding: its driver has "
                            "reset several times since the game started.\n\n"
                            "Update the graphics card driver and start the game again.",
    /* Start_AlreadyRunning */ "Galdhold is already running. Switch to its window: "
                            "two copies would overwrite each other's settings and worlds.",

    /* Boot_Graphics */     "Graphics",
    /* Boot_World */        "World",
    /* Boot_Shaders */      "Shaders",
    /* Boot_Sounds */       "Sounds",
    /* Boot_SavedGame */    "Saved game",
    /* Boot_Surroundings */ "Surroundings",
    /* Boot_Tip */          "Tip",
    /* Tip_Parry */         "Raise your guard at the last moment before a hit to parry it.",
    /* Tip_Momentum */      "Hits without a pause build power; a full meter gives "
                            "a strike at everyone around you.",
    /* Tip_Well */          "Walk up to a village well: after death you will return to it.",
    /* Tip_Gold */          "Your gold stays where you fall. Die again before you "
                            "pick it up, and it is gone.",
    /* Tip_Mining */        "Hold to mine. Hard blocks will not give way to bare "
                            "hands — make a tool.",
    /* Tip_FirstTools */    "Sticks break off tree crowns, flint comes from gravel: "
                            "the first tools start with them.",
    /* Tip_Wear */          "Tools and armour wear out. Repair them before they break.",
    /* Tip_Prices */        "Villages trade from their own stores: what is scarce costs more.",
    /* Tip_Caravans */      "Caravans carry real goods from village to village along the roads.",
    /* Tip_Routine */       "Villagers keep a routine: work by day, the well in the "
                            "evening, home at night.",
    /* Tip_Stamina */       "Sprinting and dashing use stamina — keep some for a dodge.",
    /* Tip_Lairs */         "A lair belongs to one kind of beast: near a wolf den, "
                            "expect only wolves.",
};

} // namespace en

// ============================================================
// Русская таблица
// ============================================================
namespace ru {

static const char* RU[STR_KEY_COUNT] = {
    /* None */              "?",

    /* Ok */                "ОК",
    /* Cancel */            "Отмена",
    /* Yes */               "Да",
    /* No */                "Нет",
    /* Back */              "Назад",
    /* Close */             "Закрыть",
    /* Save */              "Сохранить",
    /* Load */              "Загрузить",
    /* Delete */            "Удалить",
    /* Reset */             "Сбросить",
    /* Apply */             "Применить",
    /* Volume */            "Громкость",
    /* Sensitivity */       "Чувствительность",
    /* Language_ */         "Язык",
    /* Enabled */           "Включено",
    /* Disabled */          "Отключено",

    /* Menu_NewGame */      "Новая игра",
    /* Menu_Continue */     "Продолжить",
    /* Menu_Settings */     "Настройки",
    /* Menu_Quit */         "Выход",
    /* Menu_QuitAsk */      "Выйти из игры?",
    /* Menu_QuitYes */      "Выйти",
    /* Menu_Pause */        "ПАУЗА",
    /* Menu_PauseWorldGoesOn */ "Мир не стоит: в бою опасно",
    /* Menu_Resume */       "ПРОДОЛЖИТЬ",
    /* Menu_Inventory */    "СУМКА",
    /* Menu_Skills */       "НАВЫКИ",
    /* Menu_Attributes */   "АТРИБУТЫ",
    /* Menu_Quests */       "ЖУРНАЛ",
    /* Menu_Reputation */   "РЕПУТАЦИЯ",
    /* Menu_SaveLoad */     "СОХР / ЗАГР",
    /* Menu_Crafting */     "РЕМЕСЛО",
    /* Menu_Trade */        "ТОРГОВЛЯ",
    /* Menu_Worlds */       "МИРЫ",
    /* Menu_MainMenu */     "В МЕНЮ",
    /* Menu_Play */         "ИГРАТЬ",
    /* Menu_GameTitle */    "GALDHOLD",
    /* Menu_GroupCharacter */ "ПЕРСОНАЖ",
    /* Menu_GroupWorld */   "МИР",
    /* Menu_GroupStats */   "СТАТИСТИКА",
    /* Menu_GroupLibrary */ "БИБЛИОТЕКА",
    /* Menu_Books */        "КНИГИ",
    /* Menu_Events */       "СОБЫТИЯ",
    /* Events_Empty */      "Пока ничего не случилось",
    /* Book_Contents */     "Содержание",
    /* Menu_Presentation */ "Презентация",
    /* Present_Loading */   "Строим сцену...",
    /* Present_Next */      "ДАЛЕЕ",
    /* Present_Stages */    "ЭТАПЫ",

    /* World_Title */       "МИРЫ",
    /* World_New */         "НОВЫЙ МИР",
    /* World_Create */      "СОЗДАТЬ",
    /* World_Open */        "ОТКРЫТЬ",
    /* World_Empty */       "Пусто",
    /* World_Name */        "НАЗВАНИЕ",
    /* World_Seed */        "ЗЕРНО",
    /* World_RandomSeed */  "СЛУЧАЙНО",
    /* World_Current */     "ТЕКУЩИЙ",
    /* World_Export */      "В ФАЙЛ",
    /* World_Import */      "ИЗ ФАЙЛА",
    /* World_DeleteAsk */   "Удалить этот мир?",

    /* Hud_Health */        "ЗДОРОВЬЕ",
    /* Hud_Mana */          "МАНА",
    /* Hud_Stamina */       "ВЫНОСЛИВОСТЬ",
    /* Hud_Gold */          "Золото",
    /* Hud_Xp */            "ОПЫТ",
    /* Hud_Level */         "УР",
    /* Hud_Resonance */     "РЕЗОНАНС",
    /* Hud_FinisherReady */ "ДОБИВАНИЕ ГОТОВО!",
    /* Hud_ActiveQuests */  "Активные задания",
    /* Hud_Air */           "Воздух",

    /* Inv_Title */         "СУМКА",
    /* Inv_Use */           "Использовать",
    /* Inv_Drop */          "Выбросить",
    /* Inv_Sort */          "Сортировать",
    /* Inv_Equipped */      "ЭКИПИРОВАНО",
    /* Inv_Hotbar */        "ПОЯС",
    /* Inv_Hint_Tap */      "Тап — использовать",
    /* Inv_Hint_LongTap */  "Долгий тап — выбросить",
    /* Inv_Wear */          "Надеть",
    /* Inv_TakeOff */       "Снять",

    /* Craft_Title */       "РЕМЕСЛО",
    /* Craft_Workbench */   "Верстак",
    /* Craft_Anvil */       "Наковальня",
    /* Craft_Alchemy */     "Алхимический стол",
    /* Craft_ByHand */      "На ходу",
    /* Craft_Ingredients */ "Ингредиенты",
    /* Craft_Required */    "Требуется",
    /* Craft_Button */      "СОЗДАТЬ",
    /* Craft_Select */      "Выбери рецепт",

    /* Trade_Title */       "ТОРГОВЛЯ",
    /* Trade_Buy */         "КУПИТЬ",
    /* Trade_Sell */        "ПРОДАТЬ",
    /* Trade_Price */       "Цена",
    /* Trade_NothingToBuy */ "Торговать нечем",

    /* Quest_Title */       "ЖУРНАЛ ЗАДАНИЙ",
    /* Quest_Active */      "Активные",
    /* Quest_Completed */   "Завершённые",
    /* Quest_None */        "Нет активных заданий.",
    /* Quest_Rewards */    "Награда",

    /* Rep_Title */         "РЕПУТАЦИЯ",

    /* Settings_Title */    "НАСТРОЙКИ",
    /* Settings_Input */    "Управление",
    /* Settings_Ui */       "Интерфейс",
    /* Settings_Audio */    "Аудио",
    /* Settings_Game */     "Игра",
    /* Settings_Render */   "Графика",
    /* Settings_ResetAll */ "Сбросить всё",
    /* Settings_CameraSens */"Чувствительность камеры",
    /* Settings_InvertX */  "Инверсия по X",
    /* Settings_InvertY */  "Инверсия по Y",
    /* Settings_JoystickLeft */"Джойстик слева",
    /* Settings_JoystickRadius */"Радиус джойстика",
    /* Settings_JoystickDeadzone */"Мёртвая зона джойстика",
    /* Settings_JoystickOpacity */"Видимость джойстика",
    /* Settings_ButtonScale */   "Размер кнопок",
    /* Settings_ButtonOpacity */ "Видимость кнопок",
    /* Settings_ButtonLayout */  "Раскладка интерфейса",
    /* Settings_LayoutHint */    "Перетащи кнопку или панель. Коснись, чтобы изменить размер",
    /* Settings_ResetLayout */   "По умолчанию",
    /* Layout_UndoChanges */     "Отменить правки",
    /* Layout_LeaveAsk */        "Выйти без применения? Новая раскладка пропадёт",
    /* Layout_Leave */           "Выйти",
    /* Settings_LayoutSize */    "Размер",
    /* Settings_UiScale */  "Масштаб интерфейса",
    /* Settings_UiOpacity */"Видимость интерфейса",
    /* Settings_ShowFps */  "Счётчик кадров",
    /* Settings_Minimap */  "Миникарта",
    /* Map_North */         "С",
    /* Map_Title */         "КАРТА",
    /* Map_Markers */       "Метки",
    /* Map_MarkersHint */   "Нажми в любое место для добавления своей метки",
    /* Map_MarkerNew */     "Новая метка",
    /* Map_MarkerCreate */  "Создать",
    /* Map_MarkerSave */    "Сохранить",
    /* Map_MarkerDelete */  "Удалить",
    /* Settings_ShowCoordinates */"Показывать координаты",
    /* Settings_ShowTargetOutline */"Рамка цели",
    /* Settings_Fullscreen */ "Полный экран",
    /* Settings_Master */   "Общая громкость",
    /* Settings_Music */    "Музыка",
    /* Settings_Sfx */      "Звуки",
    /* Settings_Language */ "Язык",
    /* Settings_Autosave */ "Автосохранение",
    /* Settings_AutosaveInterval */"Интервал автосохранения",
    /* Settings_Logging */   "Журнал отладки",
    /* Settings_CameraShake */ "Тряска камеры",
    /* Settings_ViewDistance */"Дальность прорисовки",
    /* Gfx_GroupGeneral */ "Основное",
    /* Gfx_GroupWorld */ "Мир",
    /* Gfx_GroupLighting */ "Свет и тени",
    /* Gfx_GroupImage */ "Изображение и объекты",
    /* Gfx_GroupHeavy */ "Тяжёлая нагрузка",
    /* Gfx_Preset */ "Пресет графики",
    /* Gfx_Fov */ "Угол обзора",
    /* Gfx_RenderScale */ "Разрешение",
    /* Gfx_Vsync */ "Вертикальная синхронизация",
    /* Gfx_FpsLimit */ "Предел кадров",
    /* Gfx_NoLimit */ "Нет",
    /* Gfx_Brightness */ "Яркость",
    /* Gfx_DynamicRes */ "Динамическое разрешение",
    /* Gfx_Vegetation */ "Растительность",
    /* Gfx_VegetationAnim */ "Анимация растений",
    /* Gfx_Sky */ "Небо",
    /* Gfx_Particles */ "Частицы и погода",
    /* Gfx_Ao */ "Затенение углов",
    /* Gfx_Lights */ "Источники света",
    /* Gfx_Shadows */ "Тени",
    /* Gfx_AntiAliasing */ "Сглаживание",
    /* Gfx_EntityDistance */ "Дальность существ",
    /* Gfx_ObjectDetail */ "Детализация объектов",
    /* Gfx_LodDistance */ "Полная детальность до",
    /* Gfx_LodEverywhere */ "везде",
    /* Gfx_Low */ "Низко",
    /* Gfx_Medium */ "Средне",
    /* Gfx_High */ "Высоко",
    /* Gfx_Custom */ "Своё",
    /* Gfx_Maximum */ "Максимум",
    /* Gfx_Full */ "Полная",
    /* Gfx_FloraFar */ "Растительность дальше",
    /* Gfx_ShadowFlora */ "Полные тени растений",
    /* Gfx_MaxConfirm */ "«Максимум» — лишь для самых мощных устройств: производительность заметно упадёт.",
    /* Gfx_Off */ "Выкл",
    /* Gfx_Balanced */ "Баланс",
    /* Gfx_Performance */ "Скорость",
    /* Gfx_Short */ "Близко",
    /* Gfx_Normal */ "Обычно",
    /* Gfx_Long */ "Далеко",
    /* Gfx_AutoTune */ "Автонастройка",
    /* Notif_GraphicsLowered */ "Автонастройка: графика упрощена",
    /* Notif_GraphicsRaised */ "Автонастройка: графика улучшена",
    /* Gfx_FrameFloor */ "Порог 30 кадров",
    /* Notif_GraphicsFloor */ "Меньше 30 кадров: графика упрощена",
    /* Notif_VsyncHighRate */ "Синхронизация выше 60 Гц: графика снизится ради частоты экрана",
    /* Gfx_HeavyLoad */ "Разрешить тяжёлую нагрузку",
    /* Gfx_HeavyLoadOn */ "Тяжёлая нагрузка разрешена",
    /* Gfx_HeavyConfirm */ "Крайние настройки могут критически снизить производительность. Разрешить?",
    /* Gfx_HeavyAllow */ "Разрешить",
    /* Gfx_HeavyNoFloor */ "Порог 30 кадров снят",
    /* Gfx_HeavyFarView */ "Дальше предела",
    /* Gfx_HeavyFullDetail */ "Без упрощения вдали",
    /* Gfx_HeavyLiveWater */ "Живая вода",
    /* Gfx_HeavyWideWorld */ "Шире живой мир",
    /* Gfx_HeavyVoice */ "Синтез речи",
    /* Gfx_Later */ "позже",
    /* Gfx_AaFast */ "Быстрое",
    /* Gfx_Aa2x */ "2-кратное",
    /* Gfx_Aa4x */ "4-кратное",
    /* Gfx_PerfScore */ "Производительность",
    /* Gfx_PerfMeasuring */ "идёт замер",
    /* Gfx_PerfExcellent */ "Отлично",
    /* Gfx_PerfGood */ "Хорошо",
    /* Gfx_PerfNormal */ "Нормально",
    /* Gfx_PerfBad */ "Плохо",
    /* Gfx_PerfCritical */ "Критично",
    /* Gfx_CostTitle */ "Нагрузка:",
    /* Gfx_CostLow */ "слабая",
    /* Gfx_CostNoticeable */ "заметная",
    /* Gfx_CostHigh */ "сильная",
    /* Iso_Title */         "ИЗОМЕТРИЧЕСКИЙ СНИМОК МИРА",
    /* Iso_Open */          "Изометрический снимок мира",
    /* Iso_Size */          "Размер области",
    /* Iso_View */          "Сторона обзора",
    /* Iso_Preview */       "Предпросмотр",
    /* Iso_Done */          "Готово",
    /* Iso_North */         "Север",
    /* Iso_East */          "Восток",
    /* Iso_South */         "Юг",
    /* Iso_West */          "Запад",
    /* Iso_Center */        "Центр",
    /* Iso_Preparing */     "Подготавливаем территорию...",
    /* Iso_Rendering */     "Рендер карты...",
    /* Iso_Saving */        "Сохранение...",
    /* Iso_Saved */         "Карта сохранена",
    /* Iso_PreviewWait */   "Предпросмотр готовится",
    /* Iso_ErrMemory */     "Не хватило памяти",
    /* Iso_ErrGeneration */ "Мир не догенерировался",
    /* Iso_ErrTarget */     "Ошибка цели рендера",
    /* Iso_ErrSave */       "Не удалось сохранить файл",
    /* GenL_Title */        "СЛОИ ГЕНЕРАЦИИ МИРА",
    /* GenL_Open */         "Слои генерации мира",
    /* GenL_Around */       "Вокруг меня",
    /* GenL_Scale */        "Блоков на пиксель",
    /* GenL_Busy */         "Считается",

    /* Legal_Title */       "ПРАВОВАЯ ИНФОРМАЦИЯ",
    /* Legal_Open */        "Правовая информация",
    /* Legal_Copyright */   "Galdhold. Copyright (c) 2026 dpsmpx. Все права защищены.",
    /* Legal_Rights */      "Проприетарная программа. Права, прямо не предоставленные, сохраняются за правообладателем.",
    /* Legal_PrivacyHead */ "Твои данные",
    /* Legal_Privacy */     "Игра не собирает и не передаёт персональные данные: доступа к сети у неё нет. Сохранения, настройки, журнал и отчёт о падении остаются на устройстве; журнал можно выключить в настройках.",
    /* Legal_ThirdParty */  "Сторонние компоненты и их лицензии",
    /* Legal_NoNotices */   "В этой сборке нет файла уведомлений.",

    /* Debug_Open */        "Окно отладки",

    /* Notif_LevelUp */     "Новый уровень",
    /* Notif_Crafted */     "Создано!",
    /* Notif_Saved */       "Сохранено",
    /* Notif_Loaded */      "Загружено",
    /* Notif_Deleted */     "Удалено",
    /* Notif_RepGained */   "Репутация изменена",
    /* Notif_Loading */     "Генерация мира...",
    /* Notif_Died */        "Смерть настигла тебя",
    /* Notif_Respawned */   "Снова у колодца",
    /* Notif_WellBound */   "Колодец запомнен",
    /* Notif_LairWolves */    "Волчье логово — тут водятся одни волки",
    /* Notif_LairSkeletons */ "Костяное поле — тут водятся одни скелеты",
    /* Notif_LairGoblins */   "Гоблинская стоянка — тут одни гоблины",
    /* Notif_LairSlimes */    "Слизневая топь — тут водятся одни слизни",
    /* Notif_Fall */          "Тяжёлое приземление",
    /* Notif_Trap */          "Ловушка!",
    /* Notif_Treasure */      "Тайник — и он твой",
    /* Notif_VillageFarmstead */  "Хлебная деревня: хлеб и много народу",
    /* Notif_VillageStonemason */ "Каменная деревня: две кузни и торг",
    /* Notif_VillageGarrison */   "Сторожевая: кладка и двойная стража",
    /* Notif_VillageWoodland */   "Лесной хутор: ни кузни, ни лекаря",
    /* Notif_Drowning */          "Нечем дышать!",
    /* Hint_Parry */             "Поднять защиту в последний миг — отбить удар",

    /* HudBtn_Attack */     "Удар",
    /* HudBtn_Finisher */   "Добивание",
    /* HudBtn_Jump */       "Прыжок",
    /* HudBtn_Break */      "Добыча",
    /* HudBtn_Place */      "Поставить блок",
    /* HudBtn_Interact */   "Действие",
    /* HudBtn_UseItem */    "Предмет",
    /* HudBtn_Camera */     "Камера",
    /* HudBtn_Dash */       "Рывок",
    /* HudBtn_Block */      "Защита",
    /* HudBtn_Menu */       "Меню",
    /* HudBtn_Bag */        "Сумка",
    /* HudTip_Attack */     "Ударить то, что перед тобой",
    /* HudTip_Finisher */   "Потратить резонанс на сильный удар",
    /* HudTip_Jump */       "Прыгнуть; в воде — держать, чтобы всплыть",
    /* HudTip_Break */      "Держать — добыть блок под прицелом",
    /* HudTip_Place */      "Поставить блок из выбранной ячейки пояса",
    /* HudTip_Interact */   "Поговорить, открыть или взять то, на что смотришь",
    /* HudTip_UseItem */    "Применить предмет из выбранной ячейки пояса",
    /* HudTip_Camera */     "Вид от первого или от третьего лица",
    /* HudTip_Dash */       "Быстрый рывок туда, куда идёшь",
    /* HudTip_Block */      "Держать — защищаться; в последний миг — отбить удар",
    /* HudTip_Menu */       "Пауза, сохранения и настройки",
    /* HudTip_Bag */        "Вещи и снаряжение",

    /* Binds_Title */       "Клавиши и кнопки",
    /* Binds_Action */      "Действие",
    /* Binds_Key */         "Клавиша",
    /* Binds_Pad */         "Геймпад",
    /* Binds_PressKey */    "Нажми клавишу",
    /* Binds_PressPad */    "Нажми кнопку",
    /* Binds_CancelKey */   "Esc — отмена",
    /* Binds_CancelPad */   "Назад — отмена",
    /* Binds_Reserved */    "Эта занята игрой",
    /* Binds_ResetAsk */    "Вернуть клавиши и кнопки по умолчанию?",
    /* Binds_Mouse */       "Мышь",
    /* Binds_PressMouse */  "Нажми кнопку мыши",
    /* Key_Space */         "Пробел",
    /* Key_Backspace */     "Стереть",
    /* Key_Delete */        "Del",
    /* Key_Tab */           "Tab",
    /* Key_Enter */         "Enter",
    /* Key_LShift */        "Левый Shift",
    /* Key_RShift */        "Правый Shift",
    /* Key_LCtrl */         "Левый Ctrl",
    /* Key_RCtrl */         "Правый Ctrl",
    /* Key_LAlt */          "Левый Alt",
    /* Key_RAlt */          "Правый Alt",
    /* Mouse_Left */        "ЛКМ",
    /* Mouse_Right */       "ПКМ",
    /* Mouse_Middle */      "СКМ",
    /* Mouse_X1 */          "Мышь 4",
    /* Mouse_X2 */          "Мышь 5",
    /* Hint_Select */       "Выбрать",
    /* Hint_Tabs */         "Вкладки",
    /* Hint_Adjust */       "Изменить",
    /* World_TapToType */   "Нажми на поле, чтобы набрать",
    /* World_TypeOnKeys */  "Печатай на клавиатуре",
    /* World_SelectToType */ "Выбери поле, чтобы набрать",

    /* Hud_Use */           "ИСПОЛЬЗОВАТЬ",
    /* Hud_Talk */          "ГОВОРИТЬ",
    /* Hud_Gather */        "СОРВАТЬ",
    /* Ench_Altar */        "Алтарь зачарования",

    /* Notif_WorldCreated */  "Мир создан",
    /* Notif_WorldDeleted */  "Мир удалён",
    /* World_SlotsFull */     "Свободных слотов нет: новый мир займёт слот автосохранения (П3 С3).",
    /* World_Replace */       "ЗАМЕНИТЬ",
    /* Notif_Exported */      "Мир выгружен",
    /* Notif_ExportFailed */  "Выгрузить не вышло",
    /* Notif_Imported */      "Мир загружен",
    /* Notif_ImportFailed */  "Загрузить не вышло",
    /* Notif_ImportBusy */    "Выбранный файл ещё копируется — дождись его",
    /* Save_LoadNotFound */   "Мир не найден: слот пуст.",
    /* Save_LoadOtherVersion */ "Этот мир сохранён другой версией игры, и эта версия "
                              "его не открывает. Файлы мира не тронуты.",
    /* Save_LoadDamaged */    "Мир повреждён и не открывается. Файлы мира не тронуты.",
    /* Save_LoadReadError */  "Мир не прочитался с диска. Файлы мира не тронуты.",
    /* Save_WriteFailed */    "Мир не сохранился: запись на диск не удалась. "
                              "Проверь, есть ли свободное место.",
    /* Save_NoFreeSlot */     "Мир не сохранён: свободных слотов нет. Удали "
                              "ненужный мир на экране миров — занятый слот игра "
                              "сама не переписывает.",
    /* Save_WriteUnreadable */ "Мир не сохранился: записанное не прочиталось бы. "
                              "На диске ничего не изменилось.",
    /* Save_LoadPrevious */   "Последнее сохранение мира повреждено — открыто "
                              "предыдущее.",
    /* World_Damaged */       "Повреждённый мир",
    /* World_OtherVersion */  "Другая версия игры",
    /* Save_LastOtherVersion */ "Прошлый мир не открылся: он сохранён другой версией "
                              "игры. Он остался в списке миров, файлы не тронуты.",
    /* Save_LastDamaged */    "Прошлый мир не открылся: он повреждён. Он остался в "
                              "списке миров, файлы не тронуты.",
    /* Transfer_NoSource */   "слот пуст",
    /* Transfer_NoTarget */   "общая папка недоступна",
    /* Transfer_ReadError */  "файл не прочитался",
    /* Transfer_WriteError */ "файл не записался — проверь свободное место",
    /* Transfer_BadFile */    "это не файл мира Galdhold",
    /* Transfer_TooLarge */   "файл мира слишком большой",
    /* Transfer_TargetBusy */ "в слоте уже есть мир",
    /* Transfer_OtherVersion */ "мир из другой версии игры",

    /* Start_NoVulkan */    "Игре нужна видеокарта с поддержкой Vulkan 1.1, "
                            "а такой не нашлось.\n\n"
                            "Обнови драйвер видеокарты и запусти игру снова. "
                            "Если не поможет — видеокарта этого компьютера "
                            "игру не поддерживает.",
    /* Start_DeviceLost */  "Видеокарта перестала отвечать: её драйвер сбросился "
                            "уже несколько раз с запуска игры.\n\n"
                            "Обнови драйвер видеокарты и запусти игру снова.",
    /* Start_AlreadyRunning */ "Galdhold уже запущен. Переключись на его окно: "
                            "две копии затирали бы друг другу настройки и миры.",

    /* Boot_Graphics */     "Графика",
    /* Boot_World */        "Мир",
    /* Boot_Shaders */      "Шейдеры",
    /* Boot_Sounds */       "Звуки",
    /* Boot_SavedGame */    "Сохранение",
    /* Boot_Surroundings */ "Окрестности",
    /* Boot_Tip */          "Совет",
    /* Tip_Parry */         "Подними защиту в последний миг перед ударом — и отобьёшь его.",
    /* Tip_Momentum */      "Удары без передышки копят силу; полная шкала даёт "
                            "удар по всем вокруг.",
    /* Tip_Well */          "Подойди к колодцу деревни — после смерти вернёшься к нему.",
    /* Tip_Gold */          "Золото остаётся на месте гибели. Погибнешь снова, "
                            "не забрав его, — пропадёт.",
    /* Tip_Mining */        "Добывают удержанием. Твёрдые блоки голыми руками "
                            "не взять — нужен инструмент.",
    /* Tip_FirstTools */    "Ветки ломаются с крон деревьев, кремень — из щебня: "
                            "с них начинаются первые инструменты.",
    /* Tip_Wear */          "Инструменты и броня изнашиваются — чини их, пока не сломались.",
    /* Tip_Prices */        "Деревни торгуют своими запасами: чего мало, то и дороже.",
    /* Tip_Caravans */      "Караваны везут настоящий груз от деревни к деревне по дорогам.",
    /* Tip_Routine */       "У жителей свой распорядок: днём работа, вечером колодец, "
                            "ночью дом.",
    /* Tip_Stamina */       "Бег и рывок тратят выносливость — оставь немного на увёртку.",
    /* Tip_Lairs */         "Логово принадлежит одной породе зверей: у волчьего — "
                            "только волки.",
};

} // namespace ru

// ============================================================
// Localization
// ============================================================
Localization::Localization() {
    std::copy(std::begin(en::EN), std::end(en::EN), table_);
    current_ = Language::English;

    // Регистрируем текстовые имена для отладки.
    byName_["Ok"]   = en::EN[(u16)StrKey::Ok];
    byName_["Save"] = en::EN[(u16)StrKey::Save];
    byName_["Load"] = en::EN[(u16)StrKey::Load];
}

Localization& Localization::instance() {
    static Localization inst;
    return inst;
}

void Localization::buildEnglish() {
    std::copy(std::begin(en::EN), std::end(en::EN), table_);
}

void Localization::buildRussian() {
    std::copy(std::begin(ru::RU), std::end(ru::RU), table_);
}

void Localization::setLanguage(Language l) {
    if (l == current_) return;
    current_ = l;

    switch (l) {
        case Language::Russian: buildRussian(); break;
        case Language::English:
        default:                buildEnglish(); break;
    }

    // Словарь содержимого строится здесь же, а не при первом
    // обращении: смена языка — редкое событие, а tr() зовётся
    // десятками раз за кадр, и проверять «а построен ли словарь»
    // на каждом вызове незачем.
    rebuildContent();

    LOGI("Localization: язык установлен %s", languageCode(l));
}

namespace {

std::vector<ContentPair>& pairsOf(Language l) {
    static std::vector<ContentPair> byLanguage[(usize)Language::Count];
    return byLanguage[(usize)l < (usize)Language::Count ? (usize)l : 0];
}

} // namespace

void Localization::rebuildContent() {
    content_.clear();
    const std::vector<ContentPair>& pairs = pairsOf(current_);
    if (current_ == Language::English || pairs.empty()) return;
    // Словарь хранит указатель на перевод: строки живут в pairsOf и
    // не меняются до следующей загрузки, а она перестраивает словарь.
    content_.reserve(pairs.size() * 2);
    for (const ContentPair& p : pairs) content_.add(p.en.c_str(), p.tr.c_str());
}

bool loadContentTranslations(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    for (u8 i = 0; i < (u8)Language::Count; ++i) {
        const Language l = (Language)i;
        if (l == Language::English) continue;
        const std::string path = std::string("content/lang/") + languageCode(l) + ".toml";
        std::vector<ContentPair>& pairs = pairsOf(l);
        pairs.clear();
        data::Document doc;
        if (!doc.load(assets, path.c_str(), err)) continue;
        data::Table root = doc.root();
        const std::vector<std::string> keys = root.keys();
        pairs.reserve(keys.size());
        for (const std::string& k : keys) pairs.push_back({ k, root.string(k, err) });
        LOGI("Localization: из %s — %zu строк", doc.name().c_str(), pairs.size());
    }
    Localization::instance().rebuildContent();
    return err.count() == before;
}

const std::vector<ContentPair>& contentTranslations(Language l) { return pairsOf(l); }

// Таблицы индексируются StrKey напрямую: если забыть строку при
// добавлении ключа, ошибка вылезет здесь, а не пустой надписью в игре.
static_assert(sizeof(en::EN) / sizeof(en::EN[0]) == STR_KEY_COUNT,
              "В английской таблице не столько строк, сколько ключей StrKey");
static_assert(sizeof(ru::RU) / sizeof(ru::RU[0]) == STR_KEY_COUNT,
              "В русской таблице не столько строк, сколько ключей StrKey");

const char* Localization::get(StrKey k) const {
    u16 i = (u16)k;
    if (i >= STR_KEY_COUNT) return "?";
    const char* s = table_[i];
    return s ? s : "?";
}

const char* Localization::format(StrKey k, ...) {
    const char* tmpl = get(k);
    if (!tmpl) return "";

    char* target = (bufToggle_ == 0) ? buf1_ : buf2_;
    bufToggle_ = 1 - bufToggle_;

    va_list args;
    va_start(args, k);
    std::vsnprintf(target, 256, tmpl, args);
    va_end(args);

    return target;
}

const char* Localization::translate(const char* englishText) const {
    return content_.translate(englishText);
}

const char* tr(const char* englishText) {
    return Localization::instance().translate(englishText);
}

std::string lowercase(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (usize i = 0; i < s.size(); ++i) {
        const u8 c = (u8)s[i];
        if (c >= 'A' && c <= 'Z') { out += (char)(c + 32); continue; }
        // Кириллица: А–П (D0 90–9F) → а–п (D0 B0–BF), Р–Я (D0 A0–AF) →
        // р–я (D1 80–8F), Ё (D0 81) → ё (D1 91).
        if (c == 0xD0 && i + 1 < s.size()) {
            const u8 d = (u8)s[i + 1];
            if (d >= 0x90 && d <= 0x9F) { out += (char)0xD0; out += (char)(d + 0x20); ++i; continue; }
            if (d >= 0xA0 && d <= 0xAF) { out += (char)0xD1; out += (char)(d - 0x20); ++i; continue; }
            if (d == 0x81)              { out += (char)0xD1; out += (char)0x91;       ++i; continue; }
        }
        out += (char)c;
    }
    return out;
}

const char* trf(const char* englishText, ...) {
    const char* tmpl = tr(englishText);

    // Двойной буфер движка: вызывающий вправе держать две готовые
    // строки разом — скажем, название задания и его описание.
    va_list args;
    va_start(args, englishText);
    const char* out = i18n::formatRotating(tmpl, args);
    va_end(args);
    return out;
}

} // namespace config
