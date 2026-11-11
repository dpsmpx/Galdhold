/**
 * @file localization.h
 * @brief Настройки, локализация, счётчик игрового времени.
 */
#pragma once
#include "../core/types.h"
#include "settings.h"
#include "../i18n/dictionary.h"
#include <string>
#include <unordered_map>
#include <vector>

namespace platform { class Assets; }
namespace data { class Errors; }

namespace config {

/// Ключ локализации. Все ключи собраны в одном enum, чтобы
/// компилятор ловил опечатки.
enum class StrKey : u16 {
    None = 0,

    // --- Общие ---
    Ok, Cancel, Yes, No, Back, Close, Save, Load, Delete, Reset, Apply,
    Volume, Sensitivity, Language_, Enabled, Disabled,

    // --- Меню ---
    Menu_NewGame, Menu_Continue, Menu_Settings, Menu_Quit, Menu_QuitAsk, Menu_QuitYes,
    Menu_Pause, Menu_PauseWorldGoesOn, Menu_Resume, Menu_Inventory, Menu_Skills,
    Menu_Attributes, Menu_Quests, Menu_Reputation, Menu_SaveLoad,
    Menu_Crafting, Menu_Trade, Menu_Worlds,
    // Главное меню и выход в него; группы паузы.
    Menu_MainMenu, Menu_Play, Menu_GameTitle,
    Menu_GroupCharacter, Menu_GroupWorld, Menu_GroupStats,
    // Группа «Библиотека» паузы: кнопка «Книги» — полка книг (ROADMAP
    // 3.3.9; справки отдельной кнопкой нет — она книга на полке).
    Menu_GroupLibrary, Menu_Books,
    // История журнала событий — раздел паузы (UXF-001).
    Menu_Events, Events_Empty,
    // Оглавление книги — первый разворот книги с главами.
    Book_Contents,
    // Презентация: кнопка в главном меню и её экран.
    Menu_Presentation, Present_Loading, Present_Next, Present_Stages,

    // --- Миры ---
    // Мир перестал быть один: его создают, выбирают из списка,
    // удаляют и уносят файлом в другую программу.
    World_Title, World_New, World_Create, World_Open, World_Empty,
    World_Name, World_Seed, World_RandomSeed, World_Current,
    World_Export, World_Import, World_DeleteAsk,

    // --- HUD ---
    Hud_Health, Hud_Mana, Hud_Stamina, Hud_Gold, Hud_Xp, Hud_Level,
    Hud_Resonance, Hud_FinisherReady, Hud_ActiveQuests, Hud_Air,

    // --- Инвентарь ---
    Inv_Title, Inv_Use, Inv_Drop, Inv_Sort,
    Inv_Equipped, Inv_Hotbar, Inv_Hint_Tap, Inv_Hint_LongTap,
    Inv_Wear, Inv_TakeOff,

    // --- Крафт ---
    Craft_Title, Craft_Workbench, Craft_Anvil, Craft_Alchemy,
    Craft_ByHand,
    Craft_Ingredients, Craft_Required, Craft_Button, Craft_Select,

    // --- Торговля ---
    Trade_Title, Trade_Buy, Trade_Sell, Trade_Price, Trade_NothingToBuy,

    // --- Квесты ---
    Quest_Title, Quest_Active, Quest_Completed, Quest_None,
    Quest_Rewards,

    // --- Репутация ---
    // Названия тиров здесь были — и не звались никем: экран
    // репутации всегда показывал то, что вернёт factions::tierName.
    // Два места на одни и те же семь слов, и разойтись они могли
    // молча. Слова остались там, где живут остальные имена
    // содержимого, — в словаре.
    Rep_Title,

    // --- Настройки ---
    Settings_Title, Settings_Input, Settings_Ui, Settings_Audio,
    Settings_Game, Settings_Render, Settings_ResetAll,
    Settings_CameraSens, Settings_InvertX, Settings_InvertY,
    Settings_JoystickLeft,
    Settings_JoystickRadius, Settings_JoystickDeadzone,
    Settings_JoystickOpacity, Settings_ButtonScale, Settings_ButtonOpacity,
    Settings_ButtonLayout, Settings_LayoutHint, Settings_ResetLayout, Layout_UndoChanges,
    Layout_LeaveAsk, Layout_Leave,
    Settings_LayoutSize,
    Settings_UiScale, Settings_UiOpacity, Settings_ShowFps, Settings_Minimap, Map_North, Map_Title,
    Map_Markers, Map_MarkersHint, Map_MarkerNew, Map_MarkerCreate, Map_MarkerSave, Map_MarkerDelete,
    Settings_ShowCoordinates, Settings_ShowTargetOutline, Settings_Fullscreen,
    Settings_Master, Settings_Music, Settings_Sfx,
    Settings_Language, Settings_Autosave, Settings_AutosaveInterval,
    Settings_Logging, Settings_CameraShake,
    Settings_ViewDistance,

    // --- Раздел «Графика» (config/graphics.h) ---
    Gfx_GroupGeneral,
    Gfx_GroupWorld,
    Gfx_GroupLighting,
    Gfx_GroupImage,
    Gfx_GroupHeavy,
    Gfx_Preset,
    Gfx_Fov,
    Gfx_RenderScale,
    Gfx_Vsync,
    Gfx_FpsLimit,
    Gfx_NoLimit,
    Gfx_Brightness,
    Gfx_DynamicRes,
    Gfx_Vegetation,
    Gfx_VegetationAnim,
    Gfx_Sky,
    Gfx_Particles,
    Gfx_Ao,
    Gfx_Lights,
    Gfx_Shadows,
    Gfx_AntiAliasing,
    Gfx_EntityDistance,
    Gfx_ObjectDetail,
    Gfx_LodDistance,
    Gfx_LodEverywhere,   ///< ползунок «Полная детальность до» при «Без упрощения вдали»
    Gfx_Low,
    Gfx_Medium,
    Gfx_High,
    Gfx_Custom,
    Gfx_Maximum,
    Gfx_Full,
    Gfx_FloraFar,
    Gfx_ShadowFlora,
    Gfx_MaxConfirm,
    Gfx_Off,
    Gfx_Balanced,
    Gfx_Performance,
    Gfx_Short,
    Gfx_Normal,
    Gfx_Long,
    Gfx_AutoTune,
    Notif_GraphicsLowered,
    Notif_GraphicsRaised,
    Gfx_FrameFloor,
    Notif_GraphicsFloor,
    Notif_VsyncHighRate,
    Gfx_HeavyLoad,
    Gfx_HeavyLoadOn,
    Gfx_HeavyConfirm,
    Gfx_HeavyAllow,
    Gfx_HeavyNoFloor,
    Gfx_HeavyFarView,
    Gfx_HeavyFullDetail,
    Gfx_HeavyLiveWater,
    Gfx_HeavyWideWorld,
    Gfx_HeavyVoice,
    Gfx_Later,
    Gfx_AaFast,
    Gfx_Aa2x,
    Gfx_Aa4x,
    Gfx_PerfScore,
    Gfx_PerfMeasuring,
    Gfx_PerfExcellent,
    Gfx_PerfGood,
    Gfx_PerfNormal,
    Gfx_PerfBad,
    Gfx_PerfCritical,
    Gfx_CostTitle,
    Gfx_CostLow,
    Gfx_CostNoticeable,
    Gfx_CostHigh,

    // --- Изометрический снимок мира ---
    Iso_Title, Iso_Open, Iso_Size, Iso_View, Iso_Preview,
    Iso_Done, Iso_North, Iso_East, Iso_South, Iso_West,
    Iso_Center, Iso_Preparing, Iso_Rendering, Iso_Saving,
    Iso_Saved, Iso_PreviewWait,
    Iso_ErrMemory, Iso_ErrGeneration, Iso_ErrTarget, Iso_ErrSave,

    // --- Слои генерации мира ---
    GenL_Title, GenL_Open, GenL_Around, GenL_Scale, GenL_Busy,

    // --- Правовая информация ---
    Legal_Title, Legal_Open, Legal_Copyright, Legal_Rights,
    Legal_PrivacyHead, Legal_Privacy, Legal_ThirdParty, Legal_NoNotices,

    // --- Окно отладки (подписи внутри окна — английские, см. debug_report.h) ---
    Debug_Open,

    // --- Уведомления ---
    Notif_LevelUp, Notif_Crafted, Notif_Saved, Notif_Loaded,
    Notif_Deleted, Notif_RepGained, Notif_Loading,
    Notif_Died, Notif_Respawned, Notif_WellBound,
    // Логова: игрок должен понять, почему вокруг вдруг одни
    // волки, — иначе это читается как поломка спавна.
    Notif_LairWolves, Notif_LairSkeletons,
    Notif_LairGoblins, Notif_LairSlimes,
    Notif_Fall, Notif_Trap, Notif_Treasure,
    // Деревни разные, и разницу игрок должен узнавать словами,
    // а не только глазом: уклад виден по домам, но чем деревня
    // живёт — только по рассказу.
    Notif_VillageFarmstead, Notif_VillageStonemason,
    Notif_VillageGarrison,  Notif_VillageWoodland,
    Notif_Drowning,
    // Парирование иначе не найти: блок объясняет себя сам —
    // подставил и цел, — а вот что защита, поднятая в последний
    // миг, ОТБИВАЕТ удар, по одной кнопке не угадать никак.
    Hint_Parry,

    // --- Кнопки HUD объясняют себя (UI_UX_AUDIT_V1, И19) ---
    // Имя — подпись по долгому нажатию; пояснение — одноразовая
    // подсказка у кнопки. Порядок — как cfg::ButtonSlot, затем две
    // кнопки навигации (UiSystem::HUD_HINT_*).
    HudBtn_Attack, HudBtn_Finisher, HudBtn_Jump, HudBtn_Break, HudBtn_Place,
    HudBtn_Interact, HudBtn_UseItem, HudBtn_Camera, HudBtn_Dash, HudBtn_Block,
    HudBtn_Menu, HudBtn_Bag,
    HudTip_Attack, HudTip_Finisher, HudTip_Jump, HudTip_Break, HudTip_Place,
    HudTip_Interact, HudTip_UseItem, HudTip_Camera, HudTip_Dash, HudTip_Block,
    HudTip_Menu, HudTip_Bag,

    // --- Клавиши и кнопки (К5, W4) ---
    Binds_Title, Binds_Action, Binds_Key, Binds_Pad,
    Binds_PressKey, Binds_PressPad, Binds_CancelKey, Binds_CancelPad,
    Binds_Reserved, Binds_ResetAsk, Binds_Mouse, Binds_PressMouse,
    // Названия клавиш, у которых на клавише не буква и не цифра.
    // Надписи, напечатанные на самой клавише (Shift, Ctrl, Alt, Tab,
    // Enter, Del), остаются латиницей и на русском экране — решение
    // автора 3 октября 2026 (ROADMAP/Версия 1.md, раздел 2, «Языки»).
    Key_Space, Key_Backspace, Key_Delete, Key_Tab, Key_Enter,
    Key_LShift, Key_RShift, Key_LCtrl, Key_RCtrl, Key_LAlt, Key_RAlt,
    // Кнопки мыши: левая, правая, средняя, боковые.
    Mouse_Left, Mouse_Right, Mouse_Middle, Mouse_X1, Mouse_X2,
    // Подсказки кнопок в меню (К5, W6): «назад» — общее Back.
    Hint_Select, Hint_Tabs, Hint_Adjust,
    // Экранная клавиатура спрятана — как набрать имя мира.
    World_TapToType, World_TypeOnKeys, World_SelectToType,

    // --- Подсказка взаимодействия ---
    // Её не было вовсе, и это стоило игроку трёх экранов: близость
    // станка и алтаря считалась каждый кадр, а показать было нечем.
    Hud_Use, Hud_Talk, Hud_Gather, Ench_Altar,

    // --- Уведомления про миры ---
    Notif_WorldCreated, Notif_WorldDeleted, World_SlotsFull, World_Replace,
    Notif_Exported, Notif_ExportFailed,
    Notif_Imported, Notif_ImportFailed, Notif_ImportBusy,
    // Мир не открылся или не записался — словами игрока и с тем, что
    // делать, а не «Corrupted data» строкой статуса (DECISIONS Р19,
    // docs/direction/SAVE_COMPATIBILITY.md, 1.1).
    Save_LoadNotFound, Save_LoadOtherVersion, Save_LoadDamaged,
    Save_LoadReadError, Save_WriteFailed, Save_NoFreeSlot,
    Save_WriteUnreadable, Save_LoadPrevious,
    World_Damaged, World_OtherVersion,
    Save_LastOtherVersion, Save_LastDamaged,
    // Почему мир не выгрузился в файл или не загрузился из него.
    Transfer_NoSource, Transfer_NoTarget, Transfer_ReadError,
    Transfer_WriteError, Transfer_BadFile, Transfer_TooLarge, Transfer_TargetBusy,
    Transfer_OtherVersion,

    // --- Запуск ---
    // Без видеокарты с Vulkan 1.1 игре нечем рисовать: окно оставалось
    // чёрным, и игрок не знал почему.
    Start_NoVulkan,
    // Видеокарта сбросилась несколько раз за запуск — графику не собрать.
    Start_DeviceLost,
    // Вторая копия игры на компьютере.
    Start_AlreadyRunning,

    // --- Экран загрузки (ui/loading_screen.h) ---
    // Этапы — словами игрока, а не именами подсистем; советы — то, что
    // в игре правда сейчас: каждый сверен с кодом.
    Boot_Graphics, Boot_World, Boot_Shaders, Boot_Sounds,
    Boot_SavedGame, Boot_Surroundings, Boot_Tip,
    Tip_Parry, Tip_Momentum, Tip_Well, Tip_Gold, Tip_Mining,
    Tip_FirstTools, Tip_Wear, Tip_Prices, Tip_Caravans, Tip_Routine,
    Tip_Stamina, Tip_Lairs,

    Count
};

constexpr u16 STR_KEY_COUNT = (u16)StrKey::Count;

/// Система локализации. Хранит таблицу строк для текущего языка.
/// Инициализируется при старте, переключается в настройках.
class Localization {
public:
    static Localization& instance();

    /// Установить язык.
    void setLanguage(Language l);
    Language language() const { return current_; }

    /// Получить строку.
    const char* get(StrKey k) const;

    /// Для отладочной/динамической подстановки: format "HP: %d/%d".
    /// Возвращает результат в internal-буфере (не потокобезопасно).
    const char* format(StrKey k, ...);

    /// Перестроить словарь содержимого текущего языка — после того
    /// как перечитаны файлы перевода (loadContentTranslations).
    void rebuildContent();

private:
    Localization();
    void buildEnglish();
    void buildRussian();

    Language current_ = Language::English;
    const char* table_[STR_KEY_COUNT] = {};

    // Двойной буфер — чтобы UI мог держать 2 строки одновременно.
    mutable char buf1_[256] = {};
    mutable char buf2_[256] = {};
    mutable int  bufToggle_ = 0;

    std::unordered_map<std::string, const char*> byName_;

    /// Словарь содержимого текущего языка (механизм — движковый,
    /// i18n/dictionary.h). Пуст на английском — тогда tr() возвращает
    /// аргумент, не заглядывая в него.
    i18n::Dictionary content_;

public:
    /// Перевод строки содержимого. См. свободную функцию tr().
    const char* translate(const char* englishText) const;
};

inline Localization& L() { return Localization::instance(); }

/// Пара «английский текст — перевод» из словаря содержимого.
struct ContentPair {
    std::string en;
    std::string tr;
};

/// Словари содержимого из файлов content/lang/<код языка>.toml
/// (DECISIONS Р8): ключ — английский текст, значение — перевод. У
/// английского файла нет — он и есть ключ. Файлы заменяют всё
/// прежнее, и словарь текущего языка тут же перестраивается.
bool loadContentTranslations(const platform::Assets& assets, data::Errors& err);

/// Пары словаря языка в порядке файла (для проверок).
const std::vector<ContentPair>& contentTranslations(Language l);

/// Перевод текста, объявленного ВМЕСТЕ С СОДЕРЖИМЫМ.
///
/// Таблица StrKey держит обвязку интерфейса: кнопки, заголовки,
/// уведомления — то, что код зовёт по имени ключа. Имя предмета,
/// реплика жителя и шаблон названия задания устроены иначе: они
/// объявлены там же, где само содержимое, и кодом по имени не
/// зовутся ни разу. Заводить им ключ в общем перечислении значило
/// бы разорвать описание предмета надвое ради номера, которым никто
/// не пользуется.
///
/// Поэтому ключом служит сам английский текст. Одинаковый текст в
/// разных реестрах переводится один раз: «Iron Sword» объявлен и
/// предметом, и оружием, и рецептом, а строка в словаре одна.
///
/// Неизвестная строка возвращается КАК ЕСТЬ. Пропуск в словаре
/// оставляет игрока с английским словом — плохо, но это слово, а не
/// пустое место и не «?». Что пропусков нет, проверяется перебором
/// самих реестров, а не поиском по исходнику.
///
/// На английском языке не стоит ничего: возврат аргумента без
/// единого обращения к таблице.
const char* tr(const char* englishText);

/// Перевести и подставить. Буфер общий с format(), двойной.
const char* trf(const char* englishText, ...);

/// Строчными буквами — латиница и кириллица (UTF-8): имя предмета
/// внутри фразы («идёт за камень»), а не с заглавной, как в заголовке.
/// Прочее остаётся как есть.
std::string lowercase(const std::string& s);

/// Удобная короткая форма.
inline const char* T(StrKey k) { return Localization::instance().get(k); }

} // namespace config
