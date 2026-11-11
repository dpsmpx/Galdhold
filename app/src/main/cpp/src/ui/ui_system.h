/**
 * @file ui_system.h
 * @brief Интерфейс: immediate-mode UI поверх Vulkan, HUD, меню.
 */
#pragma once
#include "../core/types.h"
#include "../vk/vk_context.h"
#include "ui_renderer.h"
#include "ui_context.h"
#include "drag_drop.h"
#include "scroll.h"
#include "text_entry.h"
#include "hud_layout.h"
#include "preview_atlas.h"
#include "control_icons.h"
#include "loading_screen.h"
#include "../player/player.h"
#include "../player/screen_action.h"
#include "../books/book.h"
#include "../map/known_map.h"
#include "../world/chunk_manager.h"
#include "../save/save_slot.h"
#include "../items/inventory.h"
#include "../crafting/crafting.h"
#include "../combat/focus.h"
#include "../config/localization.h"
#include "../config/settings.h"
#include "../input/touch.h"
#include "../controls/bindings.h"
#include "../platform/assets.h"
#include "../debug/debug_report.h"
#include <algorithm>
#include <functional>
#include <array>
#include <string>
#include <vector>
#include <utility>

namespace ui {

enum class Screen {
    Hud,
    PauseMenu,
    Inventory,
    Settings,
    SkillTree,
    Attributes,
    Dialogue,
    QuestLog,
    Reputation,
    SaveLoad,
    Crafting,
    Trade,
    Enchant,
    /// Список миров: открыть, выгрузить файлом, удалить.
    Worlds,
    /// Создание мира: название, зерно, и что из этого выйдет.
    NewWorld,
    /// Изометрический снимок мира: область, сторона, предпросмотр.
    IsoSnapshot,
    /// Главное меню: с него игра начинается и в него выходят из
    /// паузы. Фоном — тот же мир тем же рендером, камера облетает
    /// место, где стоит игрок.
    MainMenu,
    /// Раскладка интерфейса — поверх игры, с HUD как в игре: экранные
    /// кнопки, миникарта и служебная строка (ROADMAP 3.3.9).
    ButtonLayout,
    /// Презентация: ролик по отдельному миру (present/presentation.h).
    /// Открывается из главного меню и закрывается в него; мир под
    /// экраном — мир ролика, а не игрока.
    Presentation,
    /// Слои генерации мира: карта вокруг игрока по звеньям цепочки
    /// (world/gen_layers.h) — то, что на хосте рисует tools/worldmap.
    GenLayers,
    /// Правовая информация: чья программа, что игра делает с данными
    /// игрока и уведомления сторонних лицензий — тот же файл
    /// THIRD_PARTY_NOTICES.txt, что лежит в APK. Открывается из
    /// настроек, вкладка «Игра».
    Legal,
    /// Окно отладки: полноэкранная диагностика поверх идущей игры
    /// (ui/debug_window.cpp). Есть в любой сборке.
    Debug,
    /// Клавиши и кнопки: переназначение (К5, W4). Открывается из
    /// настроек, вкладка «Управление».
    InputBinds,
    /// Развёрнутая книга (books/book.h): из сумки — прочитать, с
    /// полки — перечитать.
    Book,
    /// Полка книг: кнопкой «Книги» из паузы (ROADMAP 3.3.9) — книги
    /// библиотеки участника, книги из сумки и всегда книга-гайд.
    Bookshelf,
    /// Карта крупно (ROADMAP 3.3.9): та же карта участника, что на
    /// миникарте, большим окном, север вверху. Клавиша M, на телефоне —
    /// касание миникарты мимо меток.
    Map,
    /// История журнала событий: раздел «События» в паузе (аудит
    /// AA-готовности, UXF-001; ответ автора 11 ноября 2026).
    EventLog,
};

/// Файл уведомлений сторонних лицензий в ассетах: сборка кладёт его из
/// app/src/main/legal в корень ассетов APK (app/build.gradle), а
/// tools/desktop/run.sh — в каталог ассетов компьютерной сборки.
constexpr const char* LEGAL_NOTICES_FILE = "THIRD_PARTY_NOTICES.txt";

/// Разделы меню паузы.
///
/// Список вынесен из drawPauseMenu, потому что это факт об игре, а не
/// деталь рисования: «достижим ли экран из меню» — единственный
/// способ туда попасть, и проверить его иначе не к чему обратиться.
/// Значок с очками считается на месте, при отрисовке: он зависит от
/// игрока, а список — нет.
///
/// В паузе только то, что нужно, пока игра стоит. Частое и
/// привязанное к месту живёт на главном экране: сумка — кнопкой
/// HUD, журнал — блоком текущего задания, ремесло — подсказкой у
/// станка и кнопкой в сумке, миры — в главном меню.
///
/// Разделы — подписанными кнопками: «атрибуты», «навыки» и
/// «репутация» значком не назвать так, чтобы их не путали. Действия,
/// у которых общепонятный значок есть, — продолжить, настройки,
/// сохранения, выход в меню, — стоят значками в строке заголовка
/// (PauseLayout), и в этом списке их нет.
enum class MenuGroup : u8 {
    Character,   ///< персонаж: сумка, атрибуты, навыки
    World,       ///< мир вокруг: журнал заданий, карта, репутация у фракций
    Library,     ///< библиотека: «Книги» — полка книг (ROADMAP 3.3.9);
                 ///< справка — книга-гайд на ней, своей кнопки у неё нет
};
constexpr u32 MENU_GROUPS = 3;

struct MenuEntry {
    config::StrKey label;
    Screen      target;
    MenuGroup   group;
};
const std::vector<MenuEntry>& menuEntries();

enum class SaveLoadMode : u8 { Save = 0, Load };

/// Какое из двух полей на экране создания мира сейчас набирают.
enum class WorldField : u8 { Name = 0, Seed };

/// Раскладка экрана создания мира.
///
/// Отдельно от рисования по той же причине, что и раскладка
/// клавиатуры: проверке нужна ровно та геометрия, по которой экран
/// ловит касания, а не её копия.
/// Раскладка разговора под его содержимое: панель, где имя, где
/// реплика и где каждый ответ.
///
/// В `choices` — только ответы, поместившиеся целиком; проверка
/// спрашивает ровно эту геометрию, по которой экран ловит касания.
struct DialogueLayout {
    Rect panel{0.f, 0.f, 0.f, 0.f};
    f32  textX = 0.f, textW = 0.f;
    f32  nameY = 0.f, textY = 0.f;
    u32  cols  = 1;
    std::vector<Rect> choices;
};

struct NewWorldLayout {
    Rect name{0.f, 0.f, 0.f, 0.f};
    Rect seed{0.f, 0.f, 0.f, 0.f};
    Rect random{0.f, 0.f, 0.f, 0.f};
    Rect create{0.f, 0.f, 0.f, 0.f};
    Rect keyboard{0.f, 0.f, 0.f, 0.f};
};
enum class SettingsTab : u8 { Input = 0, Ui, Audio, Game, Render, Count };

/// Раскладка паузы: где «продолжить», где «в меню», где подпись
/// каждой группы и кнопка каждого раздела.
///
/// Отдельно от рисования, как и остальные раскладки: проверка
/// спрашивает ровно ту геометрию, по которой пауза ловит касания.
/// Прямоугольники — без прокрутки: рисующий сдвигает их на неё сам.
/// Строк статистики в паузе: время в мире, смерти, ход сюжета.
constexpr u32 PAUSE_STATS = 3;

/// Сколько процентов основного сюжета пройдено: доля завершённых глав.
u32 pauseStoryPercent(u8 chaptersDone);

/// Время в мире словами игры: «3 ч 12 мин», «45 мин».
void formatPlaytime(u32 seconds, char* out, usize outSize);

struct PauseLayout {
    Rect area{0.f, 0.f, 0.f, 0.f};     ///< видимая область меню
    /// Значки в строке заголовка, справа налево: «продолжить» — на
    /// месте кнопки закрытия (закрыть паузу и значит продолжить), в
    /// главное меню, настройки, сохранения.
    Rect resume{0.f, 0.f, 0.f, 0.f};
    Rect toMenu{0.f, 0.f, 0.f, 0.f};
    Rect settings{0.f, 0.f, 0.f, 0.f};
    Rect saveLoad{0.f, 0.f, 0.f, 0.f};
    std::array<Rect, MENU_GROUPS> groupTitle{};
    std::vector<Rect> entries;           ///< по menuEntries()
    /// Статистика: подпись и строки. Не нажимается.
    Rect statsTitle{0.f, 0.f, 0.f, 0.f};
    Rect statsPanel{0.f, 0.f, 0.f, 0.f};
    std::array<Rect, PAUSE_STATS> stats{};
    /// Строка под заголовком: мир не стоит (решение автора 31 октября
    /// 2026, «Пауза» с предупреждением). Не нажимается.
    Rect warning{0.f, 0.f, 0.f, 0.f};
    /// Разделы и статистика стоят рядом; на узком экране — стопкой.
    bool columns = true;
    /// Высота всего содержимого — для прокрутки.
    f32 contentH = 0.f;
    /// Разделы и статистика целиком; пусто — не влезли и листаются.
    /// По нему подложка обжимает паузу (drawMenuBackdrop).
    Rect block{0.f, 0.f, 0.f, 0.f};
};

/// Полка книг: книга на полке — плитка со значком и названием, под
/// рядом плиток — доска.
struct BookshelfLayout {
    struct Slot {
        books::BookId id = books::BOOK_NONE;
        Rect          r{0.f, 0.f, 0.f, 0.f};
    };
    Rect panel{0.f, 0.f, 0.f, 0.f};    ///< подложка полки
    std::vector<Slot> books;
    std::vector<Rect> planks;          ///< доска под каждым рядом
};

/// Какие книги стоят на полке и в каком порядке: книга-гайд — всегда и
/// первой (справка доступна всегда, ROADMAP 3.3.5), дальше — прочитанные
/// (`shelf`, books::Library) и лежащие в сумке (`bag` — те же биты), по
/// номеру книги.
std::vector<books::BookId> shelfBooks(u32 shelf, u32 bag);

/// Раскладка развёрнутой книги: переплёт, страницы и листание.
///
/// На широком экране — разворот из двух страниц, на узком — одна
/// страница: строка книги уже двадцати знаков не читается.
struct BookLayout {
    Rect cover{0.f, 0.f, 0.f, 0.f};    ///< переплёт
    Rect page[2]{};                    ///< левая и правая; правой нет — нулевая
    bool twoPages = true;
    /// Строка шапки (название книги, глава) и подвала (номер страницы).
    f32  headH = 0.f, footH = 0.f;
    f32  pad = 0.f;                    ///< поля страницы
    Rect prev{0.f, 0.f, 0.f, 0.f};     ///< назад — в подвале левой страницы
    Rect next{0.f, 0.f, 0.f, 0.f};     ///< вперёд — в подвале правой
};

/// Раскладка главного меню: левая панель с названием и кнопками,
/// справа — открытый мир.
struct MainMenuLayout {
    Rect panel{0.f, 0.f, 0.f, 0.f};      ///< затемнённая полоса слева
    Rect title{0.f, 0.f, 0.f, 0.f};
    /// Продолжить, миры, презентация, настройки, выход — сверху вниз.
    static constexpr u32 BUTTONS = 5;
    std::array<Rect, BUTTONS> buttons{};
    /// Строка под «продолжить»: какой мир продолжится.
    Rect caption{0.f, 0.f, 0.f, 0.f};
    /// Правовая информация — тихая кнопка по ширине надписи внизу
    /// полосы, под столбцом.
    Rect legal{0.f, 0.f, 0.f, 0.f};
    /// Версия игры — мелко, в ряду правовой кнопки у правого края
    /// холста, над миром.
    Rect version{0.f, 0.f, 0.f, 0.f};
};

/// Раскладка экрана презентации: кинополосы, кнопки и место текста.
///
/// Мир ролика — главное на этом экране, поэтому всё, что поверх него,
/// прижато к краям: сверху полоса с номером кадра и кнопками, снизу —
/// полоса хода ролика, над ней — заголовок и рассказ.
struct PresentationLayout {
    Rect barTop{0.f, 0.f, 0.f, 0.f};
    Rect barBottom{0.f, 0.f, 0.f, 0.f};
    Rect close{0.f, 0.f, 0.f, 0.f};      ///< выйти в главное меню
    Rect next{0.f, 0.f, 0.f, 0.f};       ///< следующий кадр
    Rect stages{0.f, 0.f, 0.f, 0.f};     ///< открыть выбор этапа
    Rect chapter{0.f, 0.f, 0.f, 0.f};    ///< «3 / 12»
    Rect progress{0.f, 0.f, 0.f, 0.f};   ///< ход ролика
    /// Где рассказ: нижний край — над нижней полосой, высота — сколько
    /// ему можно занять (сам текст выбирает, сколько займёт).
    Rect text{0.f, 0.f, 0.f, 0.f};
    /// Середина экрана — для заголовка в начале и в конце ролика.
    Rect headline{0.f, 0.f, 0.f, 0.f};

    /// Выбор этапа: панель посередине и сетка кнопок, по кнопке на
    /// кадр ролика. Сетка — не ряд: двенадцать подписанных кнопок в
    /// строку на телефоне не помещаются.
    static constexpr u32 MAX_STAGES = 24;
    Rect stagePanel{0.f, 0.f, 0.f, 0.f};
    std::array<Rect, MAX_STAGES> stageCells{};
    u32 stageCount = 0;
};

/// Что показывает экран презентации. Заполняет движок из ролика
/// (present::Presentation) — интерфейс о ролике не знает ничего,
/// как не знает о торговле и о снимке мира.
struct PresentationView {
    bool  loading = true;
    f32   loadProgress = 0.f;
    u32   shot = 0;                 ///< идущий кадр (или тот, к которому летим)
    u32   shots = 1;
    /// По-английски, как в сценарии: переводит экран (config::tr).
    const char* title = nullptr;
    const char* body  = nullptr;
    f32   textAlpha = 0.f;          ///< 0..1 — текст проявляется и гаснет
    f32   progress = 0.f;           ///< доля ролика, 0..1
    /// Заголовок — посередине, крупно: так начинается и кончается ролик.
    bool  headline = false;
    /// Где начинаются кадры, доли ролика: отметки на полосе хода.
    static constexpr u32 MAX_MARKS = 24;
    std::array<f32, MAX_MARKS> marks{};
    u32   markCount = 0;
    /// Короткие имена этапов (по кадру; по-английски) — на кнопках
    /// выбора этапа. Их столько же, сколько отметок.
    std::array<const char*, MAX_MARKS> tags{};
};

/// Раскладка экрана настроек.
///
/// Вынесена из рисования по той же причине, что и раскладка создания
/// мира: проверке нужна ровно та геометрия, по которой экран ловит
/// касания. Копия правил проверяла бы копию, а расходятся они молча —
/// палец попадает мимо тумблера, и настройка не переключается.
/// Экран «Клавиши и кнопки» (К5, W4): строка на действие — имя,
/// клавиша, кнопка мыши, кнопка геймпада. Геометрия — отдельно от
/// рисования, как у настроек: проверке нужна та же, по которой ловится
/// касание.
struct BindsLayout {
    Rect resetBtn{0.f, 0.f, 0.f, 0.f};   ///< «По умолчанию» в строке заголовка
    Rect panel{0.f, 0.f, 0.f, 0.f};
    Rect head{0.f, 0.f, 0.f, 0.f};       ///< подписи колонок
    Rect view{0.f, 0.f, 0.f, 0.f};       ///< окно прокрутки строк
    Rect status{0.f, 0.f, 0.f, 0.f};     ///< «Нажмите клавишу», «Esc — отмена»
    f32  rowH = 0.f, rowGap = 0.f, scroll = 0.f;
    /// Колонки: имя, клавиша и кнопка мыши (на телефоне их нет), кнопка
    /// геймпада.
    f32  nameX = 0.f, nameW = 0.f, keyX = 0.f, keyW = 0.f, mouseX = 0.f, mouseW = 0.f,
         padX = 0.f, padW = 0.f;
    bool keys = true;
    Rect row(u32 i) const {
        return { view.x, view.y + (f32)i * (rowH + rowGap) - scroll, view.w, rowH };
    }
    Rect keyCell(u32 i) const { const Rect r = row(i); return { keyX, r.y, keyW, r.h }; }
    Rect mouseCell(u32 i) const { const Rect r = row(i); return { mouseX, r.y, mouseW, r.h }; }
    Rect padCell(u32 i) const { const Rect r = row(i); return { padX, r.y, padW, r.h }; }
    bool shown(const Rect& r) const {
        return r.y < view.y + view.h && r.y + r.h > view.y;
    }
    f32 contentHeight(u32 rows) const {
        return rows ? (f32)rows * (rowH + rowGap) - rowGap : 0.f;
    }
};

/// Подпись клавиши для игрока: буква и цифра — как на клавише,
/// стрелки — значками, остальное — словарём (StrKey::Key_*).
std::string keyLabel(platform::KeyCode k);
/// Подпись кнопки геймпада: A, B, X, Y, L1, R1, L2, R2, L3. Своими
/// словами, без знаков производителей.
const char* padLabel(platform::Key k);
/// Подпись кнопки мыши словарём: ЛКМ, ПКМ, СКМ, Мышь 4, Мышь 5.
const char* mouseLabel(platform::MouseButton b);
/// Что ждёт экран «Клавиши и кнопки»: клавишу, кнопку мыши или геймпада.
enum class BindColumn : u8 { Key, Mouse, Pad };

struct SettingsLayout {
    Rect panel{0.f, 0.f, 0.f, 0.f};
    f32  rowH   = 0.f;
    f32  rowGap = 0.f;
    f32  pad    = 0.f;
    f32  colW   = 0.f;
    f32  colGap = 0.f;
    u32  perCol = 1;
    Rect resetAll{0.f, 0.f, 0.f, 0.f};
    /// Где строки видны: панель без полей. Что не поместилось —
    /// листается (UiSystem::settingsScroll).
    Rect view{0.f, 0.f, 0.f, 0.f};
    f32  scroll = 0.f;

    /// Строки укладываются по колонкам, а не одним столбцом: вкладка
    /// «Управление» в один столбец не помещается на экран. Колонка
    /// при этом не уже SETTINGS_COL_MIN_DP: на 640x360 их выходило
    /// шесть по 80 точек, и подписи ложились на ползунки соседей.
    /// Что не влезло по высоте — листается.
    Rect row(u32 i) const {
        const u32 col = perCol ? (i / perCol) : 0u;
        const u32 r   = perCol ? (i % perCol) : i;
        return { panel.x + pad + (f32)col * (colW + colGap),
                 panel.y + pad + (f32)r * (rowH + rowGap) - scroll, colW, rowH };
    }
    /// Строка видна хоть частью. Вкладка обрезана по `view`
    /// (UiContext::setClip): край строки режется, а не ложится на
    /// вкладки или кнопку сброса. Раньше обрезки не было, и строка,
    /// вышедшая за панель хоть краем, не рисовалась вовсе — при
    /// прокрутке строки пропадали шагом.
    bool shown(const Rect& r) const {
        return r.y < view.y + view.h && r.y + r.h > view.y;
    }
    /// Строка видна целиком — до неё не надо докручивать.
    bool fullyShown(const Rect& r) const {
        return r.y >= view.y - 0.5f && r.y + r.h <= view.y + view.h + 0.5f;
    }
    /// Высота содержимого вкладки из `rows` строк.
    f32 contentHeight(u32 rows) const {
        const u32 n = rows < perCol ? rows : perCol;
        return n ? (f32)n * (rowH + rowGap) - rowGap : 0.f;
    }
};

/// Сколько строк рисует вкладка.
/// Строк на вкладке; desktop — на компьютере есть ещё «Полный экран».
u32 settingsRowCount(SettingsTab tab, bool desktop = false);

/// Строки вкладки «Графика» по порядку (ui/settings_graphics.cpp).
enum class GfxRow : u8 {
    // Основное
    Preset = 0, AutoTune, Fov, RenderScale, ViewDistance, Vsync, FpsLimit, Brightness, DynamicRes,
    // Мир
    Vegetation, VegetationAnim, FloraFar, Sky, Particles,
    // Свет и тени
    Ao, Lights, Shadows, ShadowFlora,
    // Изображение и объекты
    AntiAliasing, EntityDistance, ObjectDetail, LodDistance,
    // Тяжёлая нагрузка (ROADMAP 3.5.3): кнопка и строки под ней — они
    // видны, только пока кнопка включена (gfxRowShown)
    HeavyLoad, HeavyFarView, HeavyFullDetail, HeavyLiveWater, HeavyWideWorld, HeavyVoice,
    Count
};
constexpr u32 GFX_GROUPS = 5;
/// Видна ли строка вкладки «Графика» при этих настройках: строки под
/// кнопкой тяжёлой нагрузки — только при включённой.
bool gfxRowShown(GfxRow row, const config::GraphicsSettings& g);

/// Насколько строка вкладки «Графика» влияет на производительность
/// (ROADMAP 3.5.1): у строки квадратики — один зелёный (почти не
/// влияет), два оранжевых (заметно), три красных (сильно): числом, а
/// не одним цветом — красный и зелёный при дальтонизме не различить
/// (аудит новых экранов, Н5). None — квадратиков нет: строка цены не
/// имеет (яркость, синхронизация, динамическое разрешение) или сама
/// набор других (пресет, автонастройка, «позже»).
enum class GfxCost : u8 { None = 0, Low, Noticeable, High };
GfxCost gfxRowCost(GfxRow row);
/// Цвет квадратиков цены — один для строк и легенды.
UiColor gfxCostColor(GfxCost k);
u32 graphicsGroupCount();

/// Раскладка вкладки «Графика»: строк больше, чем у любой другой, и
/// они разбиты на группы с заголовками. Группа не рвётся между
/// колонками; что не влезло по высоте — листается, как у всех вкладок.
struct GraphicsTabLayout {
    Rect headers[GFX_GROUPS];
    Rect rows[(u32)GfxRow::Count];
    /// Квадратики цены у строки (gfxRowCost) — столбиком слева от неё,
    /// в отступе панели: строка не ужимается, и подписи остаются
    /// крупными. Пустой — квадратиков нет.
    Rect cost[(u32)GfxRow::Count];
    /// Сторона квадратика и зазор между ними.
    f32  pip = 0.f, pipGap = 0.f;
    f32  headerH  = 0.f;
    f32  contentH = 0.f;   ///< самая высокая колонка
    /// Плашка общей оценки производительности — над строками, не
    /// листается: её видно, пока игрок крутит любую настройку.
    Rect score{0.f, 0.f, 0.f, 0.f};
    /// Строка-легенда под плашкой: что значат квадратики (Н5).
    Rect legend{0.f, 0.f, 0.f, 0.f};
    /// Сколько высоты панели занимают плашка и легенда с отступами.
    f32  fixedH = 0.f;
    /// Где строки видны: панель без полей и без плашки.
    Rect view{0.f, 0.f, 0.f, 0.f};
};

/// Раскладка вкладки «Графика» по раскладке настроек: её же зовёт
/// `UiSystem::settingsLayout`, чтобы знать высоту самой высокой вкладки.
GraphicsTabLayout graphicsTabLayoutFor(const SettingsLayout& L);

/// Цвет ступени общей оценки производительности — один для окна
/// отладки и плашки вкладки «Графика» (docs/DEBUG_WINDOW.md, раздел 4).
UiColor perfGradeColor(dbg::Grade g);

/// Раскладка панели редактора кнопок: одна строка сверху по центру,
/// на узком экране — две.
struct ButtonLayoutUi {
    Rect panel{0.f, 0.f, 0.f, 0.f};
    Rect reset{0.f, 0.f, 0.f, 0.f};      ///< «Отменить правки» — к тому, что было
    Rect defaults{0.f, 0.f, 0.f, 0.f};   ///< «По умолчанию» — к штатной
    Rect minus{0.f, 0.f, 0.f, 0.f};      ///< размер выбранной меньше
    Rect value{0.f, 0.f, 0.f, 0.f};      ///< её размер, в процентах
    Rect plus{0.f, 0.f, 0.f, 0.f};       ///< больше
    Rect apply{0.f, 0.f, 0.f, 0.f};      ///< «Применить» — и в игру
    Rect hint{0.f, 0.f, 0.f, 0.f};       ///< подсказка: под панелью или в ней
    bool twoRows = false;
    bool hintAbove = false;              ///< панель над поясом — подсказка над ней
    /// Подсказка — в самой панели, слева от размера: под панелью она
    /// легла бы на экранные кнопки (docs/audits/UI_UX_AUDIT_V1.md, И12).
    bool hintInside = false;
};

struct TradeContext {
    u32 traderEntity = 0;
    u8  tab          = 0;
    i32 selectedIdx  = -1;
    u16 selCount     = 1;
};

struct EnchantContext {
    i32 selectedIdx = -1;
};

/// Подпись над поясом: имя того, что в ВЫБРАННОЙ ячейке, на языке
/// игрока. Пустая ячейка — в дело идёт то, что в руке, и подпись его;
/// пустые и ячейка, и рука — подписи нет (nullptr).
const char* hotbarCaption(const items::Inventory* inv,
                          const combat::EquippedWeapon& hand);

class UiSystem {
public:
    bool init(vk::Context& ctx, const platform::Assets* mgr);
    void destroy();

    void setScreenSize(i32 w, i32 h);

    /// Плотность экрана из AConfiguration_getDensity.
    ///
    /// До неё размеры считались от числа пикселей, и цель касания
    /// выходила 20..36 dp при норме 48: кнопка меню — 3.2 мм при
    /// подушечке пальца 8..10 мм.
    void setDensityDpi(i32 dpi);
    /// Безопасная область окна в пикселях (platform::Window::safeArea):
    /// вырез камеры. Зовётся каждый кадр — вырез переезжает и без смены
    /// размера; раскладка пересобирается, только когда он сменился.
    void setSafeInsets(const SafeInsets& si);
    /// Монитор (platform::Services::desktop): наведение мышью и прочее,
    /// что есть только на компьютере. Масштаб интерфейса от этого не
    /// зависит — он один на всех устройствах (Р16, theme::Metrics::fittedTo).
    void setDesktop(bool on) { desktop_ = on; rebuildLayout(); }
    bool desktop() const { return desktop_; }
    /// Видны ли на HUD круглые кнопки — играют пальцем (К5, W3).
    /// Пояс обходит их, только пока они видны (И15).
    void setPadOnHud(bool on) { padOnHud_ = on; layout_.setPadOnHud(on); }
    /// Последний ввод — геймпад: на HUD — подсказки крестовины.
    void setPadPlay(bool on) { padPlay_ = on; }
    /// Значки крестовины последнего кадра (drawPadPlayHints) — для проверок.
    const std::vector<Rect>& padHintRects() const { return padHintRects_; }

    /// Единственный источник геометрии: и отрисовка, и касание.
    const HudLayout& layout() const { return layout_; }
    /// Сколько раз раскладка пересобиралась: сменился — пора
    /// переставить то, что взяло из неё числа (кнопки TouchInput).
    u32 hudLayoutVersion() const { return hudLayoutVersion_; }

    /// Куда складывать всё, что вышло на экран буквами.
    /// См. UiContext::setTextSink. В игре не зовётся.
    void setTextSink(std::vector<std::string>* sink) { ui_.setTextSink(sink); }
    /// Где легла каждая строка и какие области нажимаются — для
    /// проверки «текст не вылезает из своей кнопки». В игре не зовётся.
    void setTextRunSink(std::vector<UiContext::TextRun>* sink) { ui_.setTextRunSink(sink); }
    std::vector<Rect> interactiveRects() const { return ui_.interactiveRects(); }
    /// Палец интерфейса сейчас нажат (UiContext::hasActivePointer).
    bool pointerDown() const { return ui_.hasActivePointer(); }
    // ---- Меню клавиатурой и геймпадом (К5, W6) ----
    //
    // Фокус ходит по тем же зонам, что ловят касание (UiContext):
    // отдельной разметки у экранов нет, и новый экран проходится с
    // геймпада сам. Стрелки и крестовина — к соседу, у ползунка и
    // выбора из списка влево-вправо — шаг значения; Enter, Пробел и A —
    // нажать; Esc и B — назад (onBackPressed); Tab и L1/R1 — вкладки.
    using NavDir = UiContext::NavDir;
    /// Меню ждёт навигации: открыт экран или главное меню, а не игра.
    bool menuNavActive() const;
    /// Сторона. Первое нажатие только показывает фокус — на главном
    /// месте экрана. false — сдвинуться некуда.
    bool navigate(NavDir d);
    /// Нажать то, что под фокусом.
    bool activateFocus();
    /// Соседняя вкладка (настройки, торговля); false — вкладок нет.
    bool cycleTab(int dir);
    /// Есть ли у экрана вкладки, которые листает cycleTab.
    bool hasTabs() const;
    /// Касание или мышь: фокус прячется до следующей клавиши.
    void pointerInput(bool mouse = false) {
        ui_.setFocusVisible(false);
        pressSource_ = mouse ? PressSource::Mouse : PressSource::Touch;
    }
    /// Чем ходят по меню: от этого подписи в полосе подсказок —
    /// кнопки геймпада или клавиши. Ставит main.cpp при каждом шаге.
    enum class NavSource : u8 { Keys, Pad };
    void noteNavSource(NavSource s) { navSource_ = s; }
    NavSource navSource() const { return navSource_; }
    /// Полоса подсказок кнопок в последнем кадре; пустая — не рисовалась.
    Rect navHintsRect() const { return navHintsRect_; }
    bool focusVisible() const { return ui_.focusVisible() && ui_.hasFocus(); }
    Rect focusRect() const { return ui_.focusRect(); }
    /// Для проверок: куда шагнёт фокус из зоны `from` этого кадра в
    /// сторону d, без прокрутки; false — некуда. Фокус не трогается.
    bool focusStep(Rect from, NavDir d, Rect& to);
    /// Какие зоны кадра фокус может взять (UiContext::focusable).
    std::vector<bool> interactiveFocusable() const {
        std::vector<bool> out;
        for (usize i = 0; i < ui_.interactiveCount(); ++i) out.push_back(ui_.focusable(i));
        return out;
    }

    /// Окно вопроса и его кнопки — по ширине открытого вопроса.
    f32  confirmNeedW() const;
    Rect confirmPanelRect() const { return layout_.confirmPanel(confirmNeedW()); }
    Rect confirmButtonRect(u32 i) const { return layout_.confirmButton(i, confirmNeedW()); }
    /// Подложка экрана меню в последнем кадре: во всю область или по
    /// содержимому (drawMenuBackdrop).
    Rect menuSheetRect() const { return menuSheet_; }
    /// Где строка состояния окна легла в последнем кадре (пусто — не
    /// рисовалась): для проверок раскладки.
    Rect windowStatusRect() const { return windowStatusRect_; }
    /// Что в строке заголовка этого кадра занято не-кнопками.
    const std::vector<Rect>& titleRowTaken() const { return titleRowTaken_; }
    std::vector<bool> interactiveClipped() const { return ui_.interactiveClipped(); }
    std::vector<bool> interactiveCovers() const { return ui_.interactiveCovers(); }
    /// Пикселей экрана на пиксель шрифта при ступени — как нарисует
    /// этот кадр.
    f32 glyphPx(f32 scale) const { return ui_.glyphPx(scale); }
    f32 textWidth(const std::string& s, f32 scale) const { return ui_.textWidth(s, scale); }

    /// Куда смотрит игрок, в радианах.
    ///
    /// Нужен отметкам урона: они показывают направление ОТНОСИТЕЛЬНО
    /// взгляда, и поворот головы обязан их поворачивать. Yaw живёт в
    /// игровом цикле, а не в игроке, поэтому передаётся сюда явно.
    void setViewYaw(f32 yaw) { viewYaw_ = yaw; }
    f32  viewYaw() const { return viewYaw_; }

    /// Насколько содержимое инвентаря выше отведённой ему области.
    /// Ноль — помещается целиком.
    f32 inventoryScrollMax() const { return invScroll.maxOffset; }
    /// Где кнопка «Сортировать» нарисована в последнем кадре сумки —
    /// в строке заголовка или под поясом (на экране — с учётом
    /// прокрутки). Нулевая ширина — в этом кадре её не видно.
    Rect inventorySortTarget() const { return invSortTarget_; }
    /// Карточка выбранного предмета и его ячейка в последнем кадре
    /// сумки (на экране, с прокруткой). Нулевая ширина — карточки нет.
    Rect inventoryCardRect() const { return invCard_; }
    /// Кнопки карточки предмета последнего кадра: подпись и где.
    struct CardButton { std::string label; Rect r; };
    const std::vector<CardButton>& inventoryCardButtons() const { return invCardButtons_; }
    /// Перенос с клавиатуры и геймпада (3.5.6): несут ли, откуда, сколько.
    bool padCarryOn() const { return padCarry_.on; }
    u32  padCarryFrom() const { return padCarry_.from; }
    u16  padCarryCount() const { return padCarry_.count; }
    /// Фокус — на зону r этого кадра, видимым (проверки и снимки:
    /// фокус там, куда его привели бы стрелки).
    void focusAt(const Rect& r) { ui_.setFocus(r); ui_.setFocusVisible(true); }
    /// Навыки: выбранный узел (номер SkillNodeId, -1 — нет), его
    /// карточка и кнопка «Изучить» в последнем кадре; ячейка узла по
    /// ветви и месту в ней — с прокруткой.
    i32 selectedSkill = -1;
    Rect skillCardRect() const { return skillCard_; }
    Rect skillLearnRect() const { return skillLearn_; }
    Rect skillNodeRect(u32 branch, u32 index) const;
    Rect inventorySelectedCell() const { return invSelCell_; }
    f32 inventoryScrollOffset() const { return invScroll.offset; }
    f32 questScrollMax() const { return questScroll.maxOffset; }
    f32 questScrollOffset() const { return questScroll.offset; }
    f32 tradeScrollMax() const { return tradeScroll.maxOffset; }
    f32 craftScrollMax() const { return craftScroll.maxOffset; }
    f32 craftScrollOffset() const { return craftScroll.offset; }
    void scrollCraftingTo(f32 o) {
        craftScroll.offset = o; craftScroll.velocity = 0.f;
        craftScroll.clampOffset();
    }
    void scrollWorldsTo(f32 o) {
        worldsScroll.offset = o; worldsScroll.velocity = 0.f;
        worldsScroll.clampOffset();
    }
    void scrollSavesTo(f32 o) {
        saveScroll.offset = o; saveScroll.velocity = 0.f;
        saveScroll.clampOffset();
    }
    void scrollQuestsTo(f32 o) {
        questScroll.offset = o; questScroll.velocity = 0.f;
        questScroll.clampOffset();
    }

    /// Прокрутить инвентарь на заданное смещение. Больше края не
    /// уедет: `Scroll` ограничивает сам.
    void scrollInventoryTo(f32 offset) {
        invScroll.offset = offset;
        invScroll.velocity = 0.f;   // поставить — значит остановить
        invScroll.clampOffset();
    }

    /// Цвет слоя HUD с учётом настройки прозрачности.
    ///
    /// Слайдер `uiOpacity` двигался и сохранялся, но не читался
    /// нигде — ровно то, что §10 задания запрещает оставлять. Он
    /// про HUD поверх мира: меню остаются непрозрачными, иначе
    /// текст поверх движущейся сцены не прочесть.
    UiColor hudTint(UiColor c) const {
        const u32 a = c & 0xFFu;
        const f32 k = config::settingsConst().uiOpacity;
        const f32 v = (f32)a * (k < 0.f ? 0.f : (k > 1.f ? 1.f : k));
        return withAlpha(c, (u8)(v + 0.5f));
    }

    /// Поворот вывода — тот же, что у камеры.
    void setSurfaceRotation(u32 degrees) { renderer_.setSurfaceRotation(degrees); }

    u32 lastVertices() const { return renderer_.lastVertices(); }

    /// Треугольники собранного кадра.
    ///
    /// Кадр строится целиком на процессоре (см. buildFrame), но
    /// посмотреть на него до сих пор было нельзя: наружу торчало
    /// только ЧИСЛО вершин. А интерфейс — единственная часть игры,
    /// которую проверки щупают насквозь и при этом ни разу не видели.
    ///
    /// Отсюда их берёт `tools/uishot` и рисует настоящую картинку
    /// программным растеризатором, без Vulkan и без устройства.
    const std::vector<UiVertex>& frameVertices() const {
        return renderer_.pendingVertices();
    }
    /// Отрезки кадра: какие вершины рисуются какой картинкой.
    const std::vector<UiRenderer::Run>& frameRuns() const {
        return renderer_.pendingRuns();
    }
    u32 lastDrawn()    const { return renderer_.lastDrawn(); }
    u32 lastDrawCalls() const { return renderer_.lastDrawCalls(); }

    /// Экранное управление рисуется по состоянию TouchInput: кнопки
    /// и джойстик заведены там, а до сих пор не рисовались нигде —
    /// игрок видел пустой экран и искал кнопки наугад.
    void attachTouch(const input::TouchInput* t) { touch_ = t; }
    /// Пояс быстрых слотов на экране, в пикселях: джойстику туда
    /// нельзя (input::TouchInput::setJoystickKeepOut).
    Rect hotbarArea() const { return layout_.hotbar(); }

    // ---- Кнопки HUD объясняют себя (docs/audits/UI_UX_AUDIT_V1.md, И19) ----
    /// Номера кнопок с подсказкой: круглые — по config::ButtonSlot, за
    /// ними две кнопки навигации. Тот же номер — бит в
    /// Settings::hudHintsSeen.
    static constexpr u32 HUD_HINT_MENU  = config::Settings::BUTTON_SLOTS;
    static constexpr u32 HUD_HINT_BAG   = HUD_HINT_MENU + 1;
    static constexpr u32 HUD_HINT_COUNT = HUD_HINT_BAG + 1;
    /// Сколько держать палец на кнопке (или курсор над ней), чтобы
    /// появилось её имя.
    static constexpr f32 HUD_LABEL_HOLD_S = 0.45f;
    /// Одноразовая подсказка: пауза перед первой, сколько висит каждая
    /// и пауза между ними. По одной: двенадцать сразу закрыли бы мир.
    static constexpr f32 HUD_HINT_FIRST_S = 2.0f;
    static constexpr f32 HUD_HINT_SHOW_S  = 4.5f;
    static constexpr f32 HUD_HINT_GAP_S   = 1.0f;
    /// Пузырь подсказки не шире этого.
    static constexpr f32 HUD_BUBBLE_W_DP  = 240.f;
    /// Отметились ли новые показанные подсказки: игре — сохранить
    /// настройки, чтобы подсказка не вернулась после перезапуска.
    bool takeHudHintsChanged() {
        const bool c = hudHintsChanged_;
        hudHintsChanged_ = false;
        return c;
    }
    /// Чья одноразовая подсказка сейчас на экране; -1 — ничья.
    i32  hudHintShown() const { return hudHintCur_; }
    /// Чьё имя показано по удержанию; -1 — ничьё.
    i32  hudLabelShown() const { return hudLabelCur_; }
    /// Пузырь подсказки или имени, что на экране, — для проверок.
    Rect hudHintRect() const { return hudHintRect_; }
    /// Где кнопка подсказки i сейчас: круглая — по TouchInput (с
    /// раскладкой игрока), навигации — по HudLayout. false — её нет
    /// на экране (спрятана: играют не пальцем, или под меню).
    bool hudButtonBox(u32 i, Rect& out) const;

    // ---- Клавиши и кнопки (К5, W4) ----
    /// Ждёт ли экран клавишу (кнопку мыши, геймпада) для действия.
    bool bindCaptureActive() const {
        return bindCapture_.active && screen == Screen::InputBinds;
    }
    BindColumn bindCaptureColumn() const { return bindCapture_.column; }
    controls::Action bindCaptureAction() const { return bindCapture_.action; }
    /// Начать ждать: следующая клавиша (кнопка) встанет на действие.
    void startBindCapture(controls::Action a, BindColumn column);
    /// Клавиша, пока экран ждёт: Esc — отмена, закреплённая — отказ с
    /// подписью. true — клавишу взял экран, игре она не идёт.
    bool captureKey(platform::KeyCode k);
    /// То же для кнопки геймпада: «Назад» — отмена, Start — отказ.
    bool capturePad(platform::Key k);
    /// То же для кнопки мыши: встаёт любая, и левая тоже. Отмена — Esc.
    bool captureMouse(platform::MouseButton b);
    /// Строки экрана — действия, которые на этом устройстве можно
    /// переназначить: на компьютере все, на телефоне — с кнопкой
    /// геймпада (клавиатуры там почти не бывает).
    std::vector<controls::Action> bindRows() const;
    /// Чем сделать действие на устройстве, которым играют сейчас
    /// (navSource): кнопка геймпада, а с клавиатурой — кнопка мыши или
    /// клавиша; пусто — ничем. Подсказка, где экранных кнопок нет.
    std::string controlLabel(controls::Action a) const;
    BindsLayout bindsLayout() const;
    Scroll bindsScroll;

    /// Касание от input::TouchInput. true — касание интерфейса: тогда
    /// его ход и отпускание тоже придут сюда. Взято нажимаемой зоной
    /// или легло на окно списка, которому есть что листать.
    bool routeTouch(i32 id, float px, float py, int phase);
    /// Точка — на окне списка, которому есть что листать (по спискам
    /// последнего кадра).
    bool overScrollView(float px, float py) const;

    /// Построить кадр: все вершины интерфейса и все области касания.
    ///
    /// Вулкан здесь не участвует ни разу — интерфейс целиком строится
    /// на процессоре. Поэтому кадр можно собрать и разобрать без
    /// устройства, чем и занимаются проверки в tools/hostcheck: до
    /// сих пор единственный вход был через render(), а он требовал
    /// контекст, которого на хосте нет.
    void buildFrame(player::Player& player,
                    world::ChunkManager& world,
                    f32 fps);

    /// Построить кадр и отправить его на видеокарту.
    void render(vk::Context& ctx,
                player::Player& player,
                world::ChunkManager& world,
                f32 fps);

    // ---- Экран загрузки (ui/loading_screen.h) ----
    //
    // Пока он на месте, он закрывает собой всё и забирает касания: под
    // ним либо кадр без мира (этапы запуска), либо меню, мир которого
    // ещё догружается.
    LoadingScreen bootScreen;
    /// Кадр запуска: один экран загрузки, без игрока и мира — их ещё
    /// нет. Построить (снимки и проверки) и построить с отправкой.
    void buildBootFrame();
    void renderBoot(vk::Context& ctx);

    Screen screen = Screen::Hud;
    /// Как в настройках по умолчанию: выключен (config::Settings).
    bool showFps = false;

    /// ---- SaveLoad ----
    SaveLoadMode saveLoadMode = SaveLoadMode::Save;
    std::array<std::array<save::SlotMeta, 3>, 3> slotMeta{};
    void refreshSlotMeta(save::SaveSlotManager& mgr);
    /// Слот, в котором живёт открытый мир (`home_` игры); -1 — своего
    /// слота у мира ещё нет. Ставит игра, когда мир переезжает.
    i32 homeProfile = -1;
    i32 homeSlot    = -1;
    /// Касание слота на экране сохранения. Слоты те же, что у экрана
    /// миров, поэтому чужой мир не затирается и не подменяет открытый
    /// молча (docs/audits/UI_UX_AUDIT_V1.md, И1):
    /// * сохранить — в свой или пустой слот сразу, в слот другого
    ///   мира — с вопросом, который называет этот мир;
    /// * загрузить другой мир — сперва открытый сохраняется в свой
    ///   слот, как при выходе в меню; свой слот («вернуться к
    ///   сохранению») — с вопросом: несохранённое пропадёт.
    void saveSlotTapped(u32 profile, u32 slot);
    /// Сказать, почему мир слота не откроется (другая версия или
    /// повреждён), — до попытки, без загрузки.
    void tellUnopenable(const save::SlotMeta& meta);
    /// Карточка слота на экране сохранения, с прокруткой. Одна на
    /// рисование и касание: столбцов три, на узком экране меньше.
    /// Высота карточки сохранения, dp: по её строкам, не меньше
    /// HudLayout::SAVE_CARD_H_DP.
    f32 saveCardHeightDp() const;
    Rect saveCardRect(u32 profile, u32 slot) const;
    /// Карточка мира на экране миров, с прокруткой: три столбца, на
    /// узком экране меньше; рост — как при трёх рядах.
    Rect worldCardRect(u32 profile, u32 slot) const;

    // ---- Crafting ----
    /// Станок: на HUD — под прицелом и в досягаемости (кладётся снаружи
    /// раз в кадр, Player::lookTarget); в окне ремесла — тот, у которого
    /// оно открыто (openCrafting).
    crafting::StationType nearbyStation = crafting::StationType::None;
    /// Выбранная клетка сетки ремесла: сперва починка, за ней рецепты.
    /// Выбор держится за вещью (craftPick_), а не за номером: сделали
    /// последнее — клетка ушла, и выбор не перескакивает на соседа.
    i32 selectedRecipeIdx = -1;
    /// Сетка ремесла последнего кадра: клетка каждой вещи (на экране,
    /// с прокруткой) и сколько их.
    Rect craftCell(u32 i) const { return i < craftCells_.size() ? craftCells_[i] : Rect{}; }
    u32  craftCellCount() const { return (u32)craftCells_.size(); }
    /// Кнопка книги рецептов в последнем кадре ремесла; нулевая — книги нет.
    Rect craftBookButton() const { return craftBook_; }

    /// ---- Trade ----
    TradeContext tradeCtx{};

    /// ---- Статистика в паузе ----
    ///
    /// Время в мире кладёт снаружи движок: счётчик живёт там, рядом
    /// с сохранением. Смерти и сюжет интерфейс читает у игрока сам.
    u32 worldPlaytimeSec = 0;

    /// ---- Атрибуты: черновик распределения ----
    ///
    /// Сколько очков положено в каждую строку в этот заход, но ещё не
    /// вложено. «−» снимает только отсюда: вложенное очко назад не
    /// вынимается, иначе персонажа перестраивали бы нажатием кнопки.
    /// Уйти с экрана, не нажав «Применить», — черновик забыт.
    std::array<i32, 4> attrDraft{};
    /// Вложить черновик. Возвращает, сколько очков вложено.
    /// Вложить черновик характеристик — действием; черновик забыт.
    void commitAttrDraft();
    /// «Применить» в строке заголовка атрибутов.
    Rect attrApplyButton() const {
        return layout_.titleAction(MODE_BUTTON_W_DP);
    }

    /// ---- Enchant ----
    EnchantContext enchantCtx{};
    /// Алтарь под прицелом и в досягаемости (Player::lookTarget) —
    /// кладётся снаружи раз в кадр, как `nearbyStation`.
    bool nearbyAltar = false;
    /// Житель под прицелом и в досягаемости — его имя; пусто — никого.
    /// Подсказка «Говорить» (решение автора 13 октября 2026).
    std::string lookTalk;
    /// Житель под прицелом не станет говорить (npc::talkRefusal,
    /// UXF-008): вместо «Поговорить» — подпись без нажатия, имя и
    /// причина («Не станет говорить: Враждебны»). Пусто — не так.
    std::string lookTalkName, lookTalkRefused;
    /// Растение под прицелом, которое рвут рукой, — что с него будет
    /// (ягоды, цветок, волокно); пусто — нечего. Подсказка «Сорвать»
    /// (ROADMAP 3.4.14).
    std::string lookGather;
    /// Указатель у дороги под прицелом — куда он и далеко ли («К деревне
    /// — неблизко»); пусто — не он. Подпись без нажатия (3.3.4, шаг 7.1).
    std::string lookSign;

    /// ---- Полоса цели ----
    ///
    /// Кладётся сюда снаружи, раз в кадр, — тем же порядком, что и
    /// `nearbyStation`. Интерфейс не спрашивает реестр сам: ему не
    /// положено знать ни о мобах, ни о фазах босса, ни о том, кто
    /// кого ударил. Ему положено это НАРИСОВАТЬ.
    combat::FocusView target{};

    /// Выбранное задание в журнале, -1 — ничего.
    i32 selectedQuest = -1;

    /// Выбранная ячейка инвентаря, -1 — ничего.
    ///
    /// Раньше тап по предмету ОДНОВРЕМЕННО использовал его и начинал
    /// перенос: зелье выпивалось и бралось в руку одним касанием.
    /// Теперь тап только выбирает, а действия — кнопками справа.
    i32 selectedInvSlot = -1;

    /// ---- Drag & drop ----
    ///
    /// Перенос предмета пальцем. Тап по-прежнему ВЫБИРАЕТ: перенос
    /// начинается только после того, как палец сдвинулся дальше
    /// порога или простоял на месте дольше долгого тапа. Иначе одно
    /// касание значило бы сразу два действия — ровно то, от чего
    /// инвентарь в своё время и уходил.
    ///
    /// Предмет НЕ вынимается из сумки на время переноса: в drag
    /// лежит только «что несём и откуда», а сама перекладка
    /// происходит одним движением при отпускании. Вынимать было бы
    /// проще, но тогда любой выход из экрана посреди переноса — а
    /// его делает drag.clear() — терял бы предмет.
    DragDrop drag{};

    /// ---- Настройки ----
    SettingsTab settingsTab = SettingsTab::Input;

    /// ---- Создание мира ----
    ///
    /// Два поля и клавиатура живут в интерфейсе, а не в движке:
    /// набор — это про экран. Наружу уходит один раз и уже готовым:
    /// имя и то, что игрок набрал в поле зерна.
    WorldField newWorldField = WorldField::Name;
    KeyPage    keyPage       = KeyPage::Cyrillic;
    /// Экранная клавиатура на экране. Игра открывает экран со
    /// спрятанной (openNewWorld) — решение автора 3 октября 2026:
    /// появляется она по нажатию на поле касанием или кнопкой A, а
    /// мышь и клавиатура компьютера её не открывают — там печатают
    /// клавишами. «Назад» сначала прячет её. Проверки, ставящие экран
    /// напрямую, видят её — им нужны её клавиши.
    bool       newWorldKeyboard = true;
    TextEntry  newWorldName;
    TextEntry  newWorldSeed;

    /// Зерно мира, в котором игрок сейчас: в списке он помечен.
    u64 currentWorldSeed = 0;
    /// Его название — главное меню говорит, что именно продолжится.
    std::string currentWorldName;
    /// Версия игры, ГГГГ.ММ.ДД.N (CLAUDE.md, «Версия игры»): главное
    /// меню пишет её мелко внизу полосы. Пусто — не пишет.
    std::string gameVersion;

    /// Превью миров по слотам: где в атласе картинка слота. Атлас
    /// строит и загружает движок (ui/preview_atlas.h), сюда приходит
    /// только разметка.
    std::array<std::array<PreviewCell, 3>, 3> worldPreview{};
    /// Атлас превью миров. Владеет им вызывающий.
    void setWorldPreviewImage(VkImageView view, VkSampler sampler);

    /// Раскладки — ровно те, по которым экраны рисуют и ловят касания.
    PauseLayout pauseLayout() const;
    /// `shelf` и `bag` — как у shelfBooks.
    BookshelfLayout bookshelfLayout(u32 shelf, u32 bag) const;
    BookLayout bookLayout() const;
    MainMenuLayout mainMenuLayout() const;
    PresentationLayout presentationLayout() const;
    /// Сетки сумки — ровно те, по которым она рисуется и ловит
    /// касания, при нулевой прокрутке (HudLayout::invLayout).
    HudLayout::InvLayout inventoryLayout() const;
    /// Кнопка ремесла в строке заголовка сумки.
    Rect inventoryCraftButton() const {
        return layout_.titleAction(MODE_BUTTON_W_DP);
    }
    /// «Сортировать» — левее ремесла, в той же строке заголовка, и не
    /// на заголовке: ширина — сколько осталось между ними, не больше
    /// SORT_BUTTON_W_DP. Не осталось и цели касания — ширина ноль: на
    /// 640x360 при плотном экране строка занята заголовком и ремеслом
    /// целиком, и кнопка встаёт последней строкой прокручиваемого
    /// столбца, под поясом (inventorySortTarget).
    Rect inventorySortButton() const {
        const Rect c = inventoryCraftButton();
        const Rect t = layout_.menuTitle();
        const f32 gap = layout_.dp(theme::SPACE_M_DP);
        const char* ttl = config::L().get(config::StrKey::Inv_Title);
        const f32 titleEnd = t.x + ui_.textWidth(ttl, ui_.fitScale(ttl, t.w, theme::TEXT_TITLE));
        const f32 room = c.x - gap - (titleEnd + gap);
        // Не уже цели касания и не уже подписи, читаемой мелкой
        // ступенью: «Сортировать» в квадрате 48 dp сжалась бы в точки.
        const char* lbl = config::L().get(config::StrKey::Inv_Sort);
        const f32 need = std::max(layout_.dp(theme::TOUCH_MIN_DP),
                                  ui_.textWidth(lbl, theme::TEXT_LABEL) +
                                      layout_.dp(theme::SPACE_S_DP) * 2.f);
        f32 w = std::max(need, std::min(room, layout_.dp(SORT_BUTTON_W_DP)));
        if (w > room) w = 0.f;
        return { c.x - gap - w, c.y, w, c.h };
    }
    /// «Новый мир» в строке заголовка экрана миров.
    Rect worldsNewButton() const {
        return layout_.titleAction(MODE_BUTTON_W_DP);
    }
    /// Прокрутка паузы — проверке, чтобы докрутить до ряда, как палец.
    Scroll& pauseScrolling() { return pauseScroll; }
    /// Блок текущего задания на HUD — он же вход в журнал. Не ниже
    /// цели касания: блок стал кнопкой. Шире столбца — по строке цели
    /// последнего кадра (drawQuestTracker, аудит новых экранов, Н4).
    Rect questTrackerRect() const {
        Rect r = layout_.questTracker();
        const f32 minH = layout_.dp(theme::TOUCH_MIN_DP);
        if (r.h < minH) r.h = minH;
        if (questTrackerW_ > r.w) {
            if (layout_.mirrored()) r.x -= questTrackerW_ - r.w;
            r.w = questTrackerW_;
        }
        return r;
    }

    /// Геометрия экрана создания мира — та же, по которой он рисует.
    NewWorldLayout newWorldLayout() const;
    /// Раскладка разговора: реплика `text`, `choiceCount` ответов, есть
    /// ли строка с именем собеседника.
    DialogueLayout dialogueLayout(const std::string& text, u32 choiceCount,
                                  bool hasName) const;
    /// То же при заданной ширине панели.
    DialogueLayout dialogueLayoutAt(f32 panelW, const std::string& text, u32 choiceCount,
                                    bool hasName) const;
    SettingsLayout settingsLayout() const;
    /// Раскладка редактора кнопок — та, по которой он рисует.
    ButtonLayoutUi buttonLayoutUi() const;
    /// Прокручиваемый список кадра: его окно и, если содержимое
    /// скрыто и полоса нарисована, — её дорожка.
    struct ScrollMark {
        Scroll* scroll = nullptr;
        Rect view{};
        Rect track{};
    };
    /// Списки, отмеченные в последнем кадре (feedScrollDrag).
    const std::vector<ScrollMark>& scrollMarks() const { return scrollMarks_; }

    /// Появление экрана меню: 120 мс затухания и масштаба 0.96 -> 1.0
    /// (дизайн-система, §10; docs/audits/UI_UX_AUDIT_V1.md, И14).
    /// Касания с первого кадра ловятся на итоговых местах: ввод
    /// анимации не ждёт. Выключено — экран сразу в покое (проверки и
    /// снимки смотрят на покой).
    bool openMotion = true;
    /// Сколько секунд открыт текущий экран.
    f32 screenAge() const { return motionAge_; }
    /// Задевает ли прямоугольник видимую экранную кнопку (её круг
    /// касания, расширенный на gap).
    bool overTouchButtons(const Rect& r, f32 gap = 0.f) const;
    /// Полоса band, ужатая с боков до экранных кнопок на её высоте:
    /// кнопка правее середины полосы обрезает её справа, левее —
    /// слева, с зазором gap. Без экранного управления — band как есть.
    Rect clearOfTouchButtons(const Rect& band, f32 gap) const;
    /// Прямоугольник вкладки настроек.
    Rect settingsTabRect(u32 index) const;
    /// Раскладка вкладки «Графика» и место одной её строки (GfxRow).
    GraphicsTabLayout graphicsTabLayout() const;
    Rect graphicsRowRect(u32 row) const;
    /// Ширина кнопки «сбросить всё».
    static constexpr f32 RESET_W_DP = 220.f;
    /// Колонка настроек не уже этого: подпись, дорожка и число.
    static constexpr f32 SETTINGS_COL_MIN_DP = 180.f;
    /// И не шире: на планшете в одну колонку строка тянулась на
    /// 1300 dp — «Язык» у левого края, «Русский» у правого.
    static constexpr f32 SETTINGS_COL_MAX_DP = 440.f;
    f32 settingsScrollMax() const { return settingsScroll.maxOffset; }
    f32 settingsScrollOffset() const { return settingsScroll.offset; }

    /// Общая оценка производительности для плашки вкладки «Графика» —
    /// та же, что в окне отладки (dbg::perfScore). Нужна, пока вкладка
    /// открыта: тогда main.cpp раз в секунду кладёт её сюда.
    bool perfScoreWanted() const {
        return screen == Screen::Settings && settingsTab == SettingsTab::Render;
    }
    void setPerfScore(dbg::PerfScore score) { perfScore_ = std::move(score); }

    // ---- Окно отладки (ui/debug_window.cpp) ----
    //
    // Данные приходят готовыми: main.cpp раз в секунду, пока окно
    // открыто, собирает строки (debug/debug_report.h) и кладёт их сюда.

    /// Открыть окно отладки — в любой сборке, выпуск тоже.
    void openDebugWindow();
    bool debugWindowOpen() const { return screen == Screen::Debug; }
    dbg::Tab debugTab() const { return debugTab_; }
    void setDebugTab(dbg::Tab t) { debugTab_ = t; }
    /// Шапка, общая оценка и страницы вкладок — из одного снимка.
    void setDebugReport(std::vector<dbg::Row> header, dbg::PerfScore score,
                        std::array<dbg::Page, dbg::TAB_COUNT> pages);
    /// Где окно нарисовало общую оценку в последнем кадре — для проверок.
    Rect debugScoreRect() const { return debugScoreRect_; }
    /// «Copy logs»: кладёт журнал в буфер обмена — дело платформы,
    /// поэтому колбэк ставит main.cpp. Итог — noteLogsCopied.
    std::function<void()> onCopyLogs;
    void noteLogsCopied(bool ok);
    /// Модель вкладки «Журнал» — для проверок.
    dbg::LogView& debugLogView() { return debugLog_; }
    /// Где окно отладки нарисовало вкладку, закрытие, область страницы
    /// и кнопку журнала в последнем кадре — для проверок касаний.
    Rect debugTabRect(dbg::Tab t) const { return debugTabRects_[(u32)t]; }
    Rect debugCloseRect() const { return debugCloseRect_; }
    Rect debugContentRect() const { return debugContentRect_; }
    Rect debugButtonRect(const std::string& label) const {
        for (const auto& b : debugButtonRects_) if (b.first == label) return b.second;
        return Rect{};
    }

    /// Уведомления сторонних лицензий для экрана «Правовая информация» —
    /// файл LEGAL_NOTICES_FILE из ассетов. init() читает его сам;
    /// проверки и uishot, у которых нет устройства, — через этот вызов.
    void loadLegalNotices(const platform::Assets& assets);
    const std::string& legalNotices() const { return legalNotices_; }
    f32 legalScrollMax() const { return legalScroll.maxOffset; }
    void scrollLegalTo(f32 o) {
        legalScroll.offset = o; legalScroll.velocity = 0.f;
        legalScroll.clampOffset();
    }
    void scrollSettingsTo(f32 o) {
        settingsScroll.offset = o; settingsScroll.velocity = 0.f;
        settingsScroll.clampOffset();
    }

    /// Поле, которое сейчас набирают: название метки, пока открыт её
    /// редактор, иначе — поле экрана нового мира.
    TextEntry& activeField() {
        if (markerEdit_.on) return markerEdit_.name;
        return newWorldField == WorldField::Name ? newWorldName : newWorldSeed;
    }

    // ---- Клавиатура компьютера в полях ввода (К5, W3) ----
    /// Набирают ли сейчас текст: тогда буквы — в поле, а не в игру.
    bool textEntryActive() const {
        return screen == Screen::NewWorld || (screen == Screen::Map && markerEdit_.on);
    }
    /// Набранный текст (UTF-8) — в поле, которое набирают; то, что
    /// не рисуется или не влезает, поле само отбрасывает.
    void typeText(const char* utf8);
    /// Служебные клавиши поля: Backspace — стереть, Tab — к другому
    /// полю, Enter — «Создать». true — клавиша взята.
    bool typeKey(platform::KeyCode k);

    // ---- Наведение мыши (К5, W3) ----
    void setHover(f32 x, f32 y) { ui_.setHover(x, y); hoverX_ = x; hoverY_ = y; hoverOn_ = true; }
    void clearHover()           { ui_.clearHover(); hoverOn_ = false; }
    /// Колесо мыши в меню: листает список под курсором (отмеченный в
    /// прошлом кадре, feedScrollDrag). false — под курсором списка нет.
    bool wheelScroll(f32 dy);

    /// Подготовить экран создания: пустое имя и пустое зерно.
    void openNewWorld() {
        newWorldName.clear();
        newWorldSeed.clear();
        newWorldField = WorldField::Name;
        newWorldKeyboard = false;
        openScreen(Screen::NewWorld);
    }

    /// ---- Коллбэки ----
    std::function<void(u32 profile, u32 slot)> onSaveRequested;
    std::function<void(u32 profile, u32 slot)> onLoadRequested;
    std::function<void(u32 profile, u32 slot)> onDeleteRequested;
    /// Действие игрока из экрана: съесть, надеть, переложить, сковать,
    /// продать, ответить жителю, вложить очки… Экран только говорит,
    /// что сделать: игра ставит действие командой участника на
    /// ближайший такт (player/screen_action.h) и возвращает итог в
    /// showOutcome. Без игры — в проверках и снимках интерфейса —
    /// действие исполняется сразу, тем же player::perform.
    std::function<void(const player::ScreenAction&)> onAction;
    std::function<void()>                      onSettingsChanged;
    /// Создать мир. seedText — то, что игрок НАБРАЛ, а не число:
    /// «12345» и «Долина» разбираются одинаково и в одном месте,
    /// а интерфейсу знать это правило незачем.
    std::function<void(const char* name, const char* seedText)> onCreateWorld;
    /// Выгрузить мир одним файлом наружу и забрать такой файл обратно.
    std::function<void(u32 profile, u32 slot)> onExportRequested;
    std::function<void(u32 profile, u32 slot)> onImportRequested;

    /// Подтверждение необратимого действия.
    ///
    /// Выход из игры срабатывал сразу, без вопроса: несохранённый
    /// прогресс терялся молча. То же относится к удалению и
    /// перезаписи сохранения.
    struct Confirm {
        bool active = false;
        /// Копия: вопрос бывает собран на кадр — «заменить мир «…»?».
        std::string question;
        const char* yesLabel = nullptr;
        std::function<void()> onYes;
    };
    Confirm confirm{};

    void askConfirm(const char* question, const char* yesLabel,
                    std::function<void()> onYes) {
        confirm.active = true;
        confirm.question = question ? question : "";
        confirm.yesLabel = yesLabel;
        confirm.onYes = std::move(onYes);
    }

    // ============================================================
    // Журнал событий (3.3.5)
    // ============================================================
    //
    // Прежде важное шло крупно по центру, рядовое — стопкой над поясом,
    // и видно было два сообщения. Решение автора 16 октября 2026: всё —
    // в журнал сбоку, над джойстиком (HudLayout::journal), строкой на
    // событие, вид — тоном строки (theme::noticeColor). Нижняя строка
    // стоит на месте: новое встаёт на неё, старое уезжает вверх. Таймер
    // общий (theme::JOURNAL_TIMER_S): новое заводит его заново, истёк —
    // уходит верхняя строка, и таймер заводится для оставшихся.
    struct Notice {
        std::string       text;
        theme::NoticeKind kind = theme::NoticeKind::Info;
        f32 age  = 0.f;    ///< с появления: строка проявляется
        /// Уходит: сколько секунд уже (вверх и в прозрачность за
        /// theme::ANIM_TOAST_OUT_S); < 0 — стоит.
        f32 out  = -1.f;
        /// Насколько строка ниже своего места, в точках экрана: под
        /// новой строкой она поднимается не скачком, а за доли секунды.
        f32 lag  = 0.f;
        bool leaving() const { return out >= 0.f; }
    };

    /// Метка тона у края строки журнала.
    static constexpr f32 JOURNAL_MARK_DP = 3.f;

    /// Записать событие в журнал. Тот же текст, пока он на экране, —
    /// не новая строка: прежняя встаёт вниз свежей.
    void notify(const std::string& text,
                theme::NoticeKind kind = theme::NoticeKind::Info);

    /// Строки журнала сверху вниз: старшая первой, новое — последним.
    /// Уходящие (Notice::leaving) — тоже здесь, пока не растаяли.
    const std::vector<Notice>& notices() const { return notices_; }
    /// Сколько осталось общего таймера, 0..1 (рисуется полоской).
    f32 journalTimer01() const { return journalTimer_ / theme::JOURNAL_TIMER_S; }
    /// Сколько строк журнала стоит (без уходящих).
    u32 journalStaying() const;

    // ---- История журнала (аудит AA-готовности, UXF-001) ----
    //
    // Строка журнала живёт секунды, и сказанное в драке или под окном
    // второго шанса не имело: цена смерти, где лежит узелок, подсказка,
    // которую дают один раз. Ответ автора 11 ноября 2026: история —
    // разделом «События» в паузе, HUD прежний. Всё, что прошло через
    // notify, остаётся здесь — последние JOURNAL_HISTORY_MAX событий
    // мира, пока он открыт; в запись мира не идёт.
    struct PastNotice {
        std::string       text;
        theme::NoticeKind kind = theme::NoticeKind::Info;
        u32 atSec = 0;   ///< время в мире (worldPlaytimeSec), когда сказано
        u32 times = 1;   ///< подряд одно и то же — одна строка со счётом
    };
    static constexpr u32 JOURNAL_HISTORY_MAX = 64;
    /// От старых к новым.
    const std::vector<PastNotice>& journalHistory() const { return history_; }
    /// Другой мир — другая история.
    void clearJournalHistory() { history_.clear(); eventScroll.offset = 0.f; }
    /// Строка истории не шире этого — и по середине (как у «Правовой
    /// информации»: строка во весь монитор не читается).
    static constexpr f32 EVENTS_MAX_W_DP = 640.f;
    /// Где история легла в последнем кадре и сколько её строк видно
    /// целиком — для проверок.
    Rect eventLogView() const { return eventLogView_; }
    u32  eventLogShown() const { return eventLogShown_; }
    Scroll& eventScrolling() { return eventScroll; }

    /// Автонастройка сама сменила графику: коротко сказать игроку, что
    /// картинка стала проще (delta > 0) или вернулась ближе к выбранной
    /// (delta < 0) — не сама по себе. Одно направление — не чаще раза в
    /// AUTOTUNE_NOTICE_GAP_S: при спуске по лестнице решения идут каждые
    /// несколько секунд, и экран засыпало бы одним и тем же. now —
    /// секунды (dbg::now).
    void noteAutoTune(i32 delta, f64 now);
    static constexpr f64 AUTOTUNE_NOTICE_GAP_S = 20.0;
    /// Страж 30 кадров (Р15) упростил кадр: сказать игроку, почему
    /// картинка стала проще, хотя автонастройка, может быть, и
    /// выключена. Не чаще раза в AUTOTUNE_NOTICE_GAP_S.
    void noteFrameFloor(f64 now);
    /// Игрок включил синхронизацию на экране чаще 60 Гц при включённой
    /// автонастройке (config::vsyncLowersGraphics): сказать, что графика
    /// снизится ради частоты экрана (решение автора 12 октября 2026, Р15).
    void noteVsyncHighRate();
    /// Сколько ступеней держит снятыми страж 30 кадров — для плашки
    /// вкладки «Графика»; задаёт main из RenderSystem каждый кадр.
    void setFrameFloorDepth(u32 depth) { frameFloorDepth_ = depth; }

    // ============================================================
    // Подобранное
    // ============================================================
    //
    // Подбор был заметен только звуком: предмет исчезал с земли, и
    // что именно и сколько легло в сумку, узнавали, открыв её. Теперь
    // над поясом строкой — значок и «+3 Камень» на каждый вид.
    // Одинаковое подряд складывается в одну запись, а не множится.
    struct PickupLine {
        u16 itemId   = 0;
        u32 count    = 0;
        f32 timeLeft = 0.f;
        f32 age      = 0.f;
    };
    /// Сколько строка висит после последнего пополнения.
    static constexpr f32 PICKUP_LINE_S = 2.6f;
    /// Сколько видов показывается сразу.
    static constexpr u32 PICKUP_LINES_MAX = 4;
    void notePickup(u16 itemId, u32 count);
    /// Рядом лежит добытое, а в сумке нет места (UXF-009): знак у кнопки
    /// сумки, пока так. Ставит игра по отчёту такта.
    void setBagFull(bool full) { bagFull_ = full; }
    bool bagFull() const { return bagFull_; }
private:
    bool bagFull_ = false;
public:
    const std::vector<PickupLine>& pickupFeed() const { return pickups_; }
    /// Где лента подобранного легла в последнем кадре (пусто — не
    /// рисовалась) и сколько строк в неё вошло.
    Rect pickupFeedRect() const { return pickupFeedRect_; }
    u32  pickupFeedShown() const { return pickupFeedShown_; }

    /// ---- Утилиты ----
    /// Прежнее имя: рядовая строка журнала.
    void setStatus(const std::string& msg) {
        notify(msg);
    }
    void drawLoadingOverlay();
    /// Лежит ли под точкой видимая круглая кнопка.
    bool padButtonAt(float px, float py) const;
    /// Джойстик и экранные кнопки. Только поверх чистого HUD: под
    /// открытым меню управление не работает, рисовать его незачем.
    void drawTouchControls();
    /// Подсказки кнопок HUD (И19): часы и рисование — после кнопок.
    void drawHudHints();
    /// Пузырь с именем и пояснением у кнопки `box`: место — сбоку
    /// или над ней, где он не ложится на соседние кнопки и полосы.
    Rect drawHudBubble(const Rect& box, bool round, const std::string& name,
                       const std::string& tip);
    void tickUi(f32 dt);

    /// Отнято ли управление: ввод и круглые кнопки гаснут, музыка
    /// стихает. Мир под меню живёт дальше — кроме главного меню, где
    /// игры нет вовсе (см. main.cpp, updateMainMenu).
    ///
    /// Списком «где управление есть», а не «где его нет»: оно есть
    /// только под чистым HUD и под разговором. Список экранов без
    /// управления однажды забыл снимок мира — под ним работали
    /// джойстик и кнопки, которых не видно, — а новый экран, не
    /// вписанный никуда, заберёт управление, а не оставит его под
    /// меню.
    bool paused() const {
        if (atMainMenu) return true;
        return screen != Screen::Hud && screen != Screen::Dialogue;
    }

    bool dialogueOpen() const { return screen == Screen::Dialogue; }

    /// Видны ли круглые кнопки управления: там, где ими играют (HUD,
    /// разговор), и в редакторе их раскладки. Редактор открывается из
    /// настроек — поверх паузы или главного меню, где кнопки прячутся,
    /// — а расставлять он может только видимые: прежде он открывался
    /// пустым (сообщил автор, 2 октября 2026). Управления в редакторе
    /// при этом нет — его держит paused().
    bool padButtonsWanted() const {
        return screen == Screen::ButtonLayout || !paused();
    }

    /// Виден ли HUD под этим экраном.
    ///
    /// Один список на два вопроса: звать ли `drawHud` и обходить ли
    /// раскладке столбец ресурсов. Пока ответов было два, они
    /// расходились — экран создания мира отступал от столбца,
    /// которого под ним нет.
    ///
    /// Под остальными HUD рисуется намеренно: `paused()` гасит
    /// только ввод и музыку, мир продолжает жить, и полоса здоровья
    /// нужна игроку ровно тогда, когда он копается в сумке.
    static bool hudVisibleUnder(Screen s) {
        switch (s) {
            case Screen::Settings:
            case Screen::Worlds:
            case Screen::NewWorld:
            case Screen::IsoSnapshot:
            case Screen::GenLayers:
            case Screen::Legal:
            case Screen::Debug:
            case Screen::InputBinds:
            case Screen::MainMenu:
            case Screen::Presentation:
                return false;
            default:
                return true;
        }
    }

    // ---- Экран загрузки (ТЗ 4.6) ----
    /// Доля готовности мира вокруг игрока, 0..1. Пока меньше единицы,
    /// поверх HUD показывается прогресс-бар: чанки подгружаются
    /// асинхронно, и без индикатора игрок видит пустоту без объяснения.
    f32  loadProgress = 1.f;
    /// Что именно грузится — строка под полосой.
    const char* loadLabel = nullptr;

    bool loading() const { return loadProgress < 0.999f; }

    // ---- Изометрический снимок мира ----
    //
    // Интерфейс не владеет ни Vulkan, ни миром: он показывает
    // состояние и зовёт обратно. Ровно так же устроены торговля,
    // зачарование и создание мира.
    struct IsoUi {
        /// Что выбрал игрок.
        i32 size = 100;            ///< сторона области в БЛОКАХ
        u32 view = 0;              ///< 0 север, 1 восток, 2 юг, 3 запад

        /// Что происходит. Значения совпадают с render::IsoStage.
        u8  stage = 0;             ///< 0 Idle, 1 Preparing, 2 Meshing,
                                   ///< 3 Rendering, 4 Ready, 5 Failed
        f32 progress = 0.f;
        /// Совпадает с render::IsoError.
        u8  error = 0;
        /// Идёт финальный снимок (а не предпросмотр).
        bool capturing = false;

        /// Центр области — блок, в котором стоит игрок.
        i32 centerX = 0, centerZ = 0;
        /// Размер готовой картинки, пикселей.
        u32 outW = 0, outH = 0;
        /// Куда сохранили. Пусто — ещё не сохраняли.
        std::string savedPath;
    };
    IsoUi iso;

    /// Строки кадра смерти (UXF-002) — на языке игрока, сверху вниз:
    /// заголовок, причина (если известна), цена, пропавший узелок, куда
    /// вернёт.
    static std::vector<std::string> deathLines(const player::DeathNote& n);
    /// Почему житель не станет говорить — словами (UXF-008); пусто — станет.
    static std::string talkRefusalText(npc::TalkRefusal r, factions::ReputationTier tier);

    /// Игрок сменил размер или сторону: пересобрать предпросмотр.
    std::function<void()> onIsoParamsChanged;
    /// «Готово»: снять в полном разрешении и сохранить.
    std::function<void()> onIsoCapture;
    /// «Отмена» или уход с экрана.
    std::function<void()> onIsoCancel;

    /// Картинка предпросмотра. Владеет ею вызывающий: интерфейс
    /// только ссылается на неё, пока она показана.
    void setPreviewImage(VkImageView view, VkSampler sampler);

    // ---- Слои генерации мира ----
    //
    // Экран выбирает слой и масштаб; карту считает игра в фоне
    // (main.cpp, tickGenLayers) и кладёт в гнездо ImageSlot::GenLayers.
    // Экран сам ничего не считает: у него нет генератора, и держать
    // второй такой же ради отладочного вида было бы дорого.
    /// Блоков на пиксель — ступенями: 256 пикселей по стороне дают
    /// от 512 до 4096 блоков.
    static constexpr i32 GEN_SCALES[] = { 2, 4, 8, 16 };
    static constexpr u32 GEN_SCALE_COUNT = 4;
    struct GenLayerView {
        // ---- выбор игрока ----
        u32 layer    = 0;     ///< world::GenLayer
        u32 scaleIdx = 1;     ///< GEN_SCALES
        /// Растёт на каждое «вокруг меня»: игра пересчитывает карту с
        /// центром там, где игрок стоит сейчас.
        u32 recenter = 0;
        // ---- от игры ----
        bool busy = false;    ///< карта считается
        f32  progress = 0.f;  ///< 0..1
        bool ready = false;   ///< картинка лежит в гнезде
        i32  cx = 0, cz = 0;  ///< центр посчитанной карты, блоки
        i32  px = 0;          ///< её сторона, пиксели
        i32  scale = 1;       ///< блоков на пиксель
        f32  playerX = 0.f, playerZ = 0.f;   ///< где игрок сейчас
    };
    GenLayerView genView;
    void setGenLayerImage(VkImageView view, VkSampler sampler);

    /// Раскладка экрана — та же, по которой он рисует (проверкам).
    struct GenLayersLayout {
        Rect map;                                   ///< квадрат карты
        Rect prev, name, next;                      ///< ряд выбора слоя
        Rect info;                                  ///< строка: масштаб, охват
        std::array<Rect, GEN_SCALE_COUNT> scales;   ///< блоков на пиксель
        Rect around;                                ///< «вокруг меня»
        Rect panel;                                 ///< панель вокруг карты и кнопок
    };
    GenLayersLayout genLayersLayout() const;
    /// Столбец кнопок слоёв не шире: «2», «4», «8», «16» и «вокруг
    /// меня» на планшете тянулись на 550 dp.
    static constexpr f32 GEN_CONTROLS_MAX_W_DP = 400.f;
    /// Текст правовой информации не шире: строка — до девяноста знаков.
    static constexpr f32 LEGAL_MAX_W_DP = 760.f;

    // ---- Презентация ----
    //
    // Ролик ведёт движок: он видит, что открыт экран презентации, и
    // строит её мир; экран закрыт — мир ролика уходит. Интерфейсу
    // остаётся показать, что ему дали, и сказать про «Далее».
    PresentationView presentation;
    /// Открыт выбор этапа (сетка поверх ролика).
    bool presentationPicker = false;
    /// «Далее»: следующий кадр ролика.
    std::function<void()> onPresentationNext;
    /// Выбран этап: перейти к кадру с этим номером.
    std::function<void(u32 shot)> onPresentationGoto;

    // ---- Раскладка интерфейса (ТЗ 5.2; ROADMAP 3.3.9) ----
    //
    // Открывается сразу поверх игры: игрок видит HUD таким, каким он
    // будет, тащит кнопки, миникарту и служебную строку пальцем или
    // мышью и меняет размер выбранного. Пока экран открыт, раскладка
    // живёт в черновике, а не в настройках: в settings.cfg она
    // попадает только по «Применить», и после этого игрок сразу
    // возвращается в игру. Крестик и «назад» — отказ: с правками —
    // после вопроса (layoutLeave).
    struct ButtonLayoutDraft {
        std::array<f32, config::Settings::BUTTON_SLOTS> offX{};
        std::array<f32, config::Settings::BUTTON_SLOTS> offY{};
        std::array<f32, config::Settings::BUTTON_SLOTS> size{};
        /// Элементы HUD (cfg::HudItemSlot): сдвиг в точках холста и
        /// размер — как HudLayout::ItemPlace.
        std::array<f32, config::Settings::HUD_ITEMS> hudX{};
        std::array<f32, config::Settings::HUD_ITEMS> hudY{};
        std::array<f32, config::Settings::HUD_ITEMS> hudSize{};
        /// Штатная раскладка: все на своих местах, размер — единица.
        ButtonLayoutDraft() { size.fill(1.f); hudSize.fill(1.f); }
    };
    ButtonLayoutDraft layoutEdit{};
    /// Какой раскладка была, когда редактор открыли, — для «Отменить правки».
    ButtonLayoutDraft layoutOrig{};
    /// Выбранная кнопка: слот раскладки и её номер во вводе.
    i32 layoutSelSlot = -1;
    u32 layoutSelId   = 0;
    /// Выбранный элемент HUD (cfg::HudItemSlot); −1 — не элемент. Выбран
    /// или он, или кнопка.
    i32 layoutSelHud  = -1;
    /// Растёт, когда черновик поменяли кнопки редактора (сброс,
    /// по умолчанию, размер), — ввод по нему узнаёт, что пора взять
    /// раскладку из черновика. Перетаскивание его не трогает: ввод
    /// сам двигал кнопку и уже знает, где она.
    u32 layoutVersion = 0;

    /// Открыть редактор с раскладкой из настроек.
    void openButtonLayout();
    /// Ввод сообщает: кнопку слота `slot` (номер `id`) отпустили
    /// здесь. Она же становится выбранной.
    void layoutPicked(u32 slot, u32 id, f32 offX, f32 offY);
    /// «Применить»: черновик — в настройки (и в settings.cfg через
    /// onSettingsChanged), и сразу обратно в игру.
    void layoutApply();
    /// «Отменить правки»: черновик — таким, каким редактор открыли.
    void layoutRevert();
    /// «По умолчанию»: все кнопки на штатных местах и штатного размера.
    void layoutDefaults();
    /// Выйти без «Применить» — крестиком в правом верхнем углу, на месте
    /// кнопки меню HUD (общее место крестика здесь занимает служебная
    /// строка), или «назад» (GAPUI-001): черновик не менялся — сразу; менялся —
    /// вопрос, правки пропадут. Прежде единственный видимый выход был
    /// «Применить», а «назад» молча выбрасывал перетаскивание.
    void layoutLeave();
    /// Черновик отличается от раскладки, с которой редактор открыли.
    bool layoutChanged() const;
    /// Взят ли элемент HUD с клавиатуры или геймпада (3.5.6): тогда
    /// стрелки и крестовина двигают его, а не фокус; A или «назад» —
    /// положить.
    bool layoutGrabbed() const { return layoutGrab_; }
    /// Сдвинуть выбранный элемент HUD на шаг LAYOUT_NUDGE_DP.
    void layoutNudge(NavDir d);
    static constexpr f32 LAYOUT_NUDGE_DP = 8.f;
    /// Элемент HUD `item` (cfg::HudItemSlot) — выбранным: «−» и «+»
    /// меняют его размер.
    void layoutSelectHud(u32 item);
    /// Где стоит элемент HUD на экране раскладки — по черновику.
    Rect layoutHudItem(u32 item) const { return layout_.item(item); }

    // ---- Карта (ROADMAP 3.3.9) — для проверок ----
    /// Метки миникарты и карты крупно последнего кадра: место и где на
    /// экране.
    /// area — место, о котором только узнал: область, а не метка (3.3.9,
    /// шаг 10); x, y — середина области или точка у края.
    struct MapMarkView { map::Place place; bool quest = false; f32 x = 0.f, y = 0.f; bool area = false; };
    std::vector<MapMarkView> mapMarks(bool big) const;
    /// Выбранная метка: есть ли, показано ли описание, какое место.
    bool mapPickOn() const       { return mapPick_.on; }
    bool mapPickDetails() const  { return mapPick_.details; }
    map::Place mapPickPlace() const { return mapPick_.place; }
    /// Область карты крупно и её кнопки масштаба.
    Rect mapScreenArea() const;
    Rect mapZoomButton(bool in) const;
    /// Карта крупно: блоков от середины до верхнего края, предел
    /// отдаления и что под серединой — как в последнем кадре.
    f32       mapRange() const    { return mapRangeNow(); }
    f32       mapRangeMax() const { return mapRangeMax_; }
    glm::vec2 mapOrigin() const   { return mapOrigin_; }
    /// Колесо мыши над картой крупно: масштаб к точке под курсором.
    /// false — курсор не над ней.
    bool mapWheel(f32 dy);

    // ---- Свои метки на карте (ROADMAP 3.3.11) — для проверок ----
    /// Метка игрока, как её нарисовали в последнем кадре: номер, где на
    /// экране; rim — на ободе миникарты (метка за её краем).
    struct PlayerMarkView { u32 number = 0; f32 x = 0.f, y = 0.f; f32 r = 0.f; bool rim = false; };
    std::vector<PlayerMarkView> playerMarks(bool big) const;
    /// Режим меток на карте крупно: кнопка «Метки» выделяет их и
    /// включает создание и правку касанием (ответ автора 27 октября).
    bool mapMarkersMode() const { return mapMarkers_; }
    Rect mapMarkersButton() const;
    /// Подсказка «нажмите в любое место…» была на экране в последнем кадре.
    bool mapMarkersHintShown() const { return mapMarkersHint_; }
    /// Редактор метки: открыт ли, новая ли метка, чья (номер), где.
    bool markerEditorOn() const { return markerEdit_.on; }
    bool markerEditorCreates() const { return markerEdit_.create; }
    u32  markerEditorNumber() const { return markerEdit_.number; }
    glm::ivec2 markerEditorAt() const { return markerEdit_.at; }
    u8   markerEditorColor() const { return markerEdit_.color; }
    /// Поля и кнопки редактора — где они в последнем кадре.
    struct MarkerEditLayout {
        Rect panel, name, ok, remove, cancel, keyboard;
        std::array<Rect, map::MARKER_COLORS> colors{};
        bool keyboardShown = false;
    };
    MarkerEditLayout markerEditLayout() const;
    /// Стандартное название метки: «М<номер>» (буква — из таблицы строк).
    static std::string markerDefaultName(u32 number);
    /// Название метки на экране: своё или стандартное.
    static std::string markerTitle(const map::Marker& m);
    /// Стики на карте крупно (3.5.6): x, y — левый (вправо, вперёд) ведёт
    /// карту, zoom — правый по вертикали (вниз — дальше), к середине.
    void mapStick(f32 x, f32 y, f32 zoom, f32 dt);
    /// Размер выбранной кнопки на шаг больше (`dir` > 0) или меньше.
    void layoutResize(i32 dir);
    static constexpr f32 LAYOUT_SIZE_STEP = 0.1f;

    /// Откуда пришли: экраны под текущим, ближний — последним.
    ///
    /// Раньше «откуда» было одно поле, и цепочка из трёх экранов его
    /// теряла: пауза → миры → новый мир → «закрыть» → «закрыть»
    /// приводило обратно в «новый мир», а настройки, открытые из
    /// главного меню, закрывались бы в игру, которой ещё нет.
    ///
    /// Глубина ограничена: глубже четырёх экранов в игре не бывает,
    /// а при переполнении забывается самый дальний — «назад» всё
    /// равно приведёт на основу (см. baseScreen).
    static constexpr u32 NAV_DEPTH = 6;
    std::array<Screen, NAV_DEPTH> navStack{};
    u32 navDepth = 0;

    /// Игра не идёт: основа навигации — главное меню, а не HUD.
    ///
    /// Отдельно от `screen`, потому что из главного меню открываются
    /// настройки, миры и снимок — те же экраны, что и из паузы, и
    /// куда они закрываются, решает именно это.
    bool atMainMenu = false;

    /// Куда ведёт «назад», когда идти больше некуда.
    Screen baseScreen() const {
        return atMainMenu ? Screen::MainMenu : Screen::Hud;
    }

    /// Откуда открыт текущий экран; основа — если ниоткуда.
    Screen previousScreen() const {
        return navDepth ? navStack[navDepth - 1] : baseScreen();
    }

    /// Открыть экран, запомнив, откуда.
    ///
    /// Экран, уже лежащий в стопке, не кладётся второй раз: стопка
    /// срезается до него. Иначе «новый мир → миры» копил бы
    /// бесконечную цепочку одних и тех же двух экранов.
    void openScreen(Screen s) {
        if (s == screen) return;
        // Черновик атрибутов живёт один заход на экран.
        if (s == Screen::Attributes) attrDraft = {};
        // Карта крупно открывается на игроке; масштаб помнится.
        if (s == Screen::Map) { mapCamSet_ = false; mapGesture_ = MapGesture{}; }
        for (u32 i = 0; i < navDepth; ++i) {
            if (navStack[i] == s) { navDepth = i; screen = s; return; }
        }
        if (navDepth == NAV_DEPTH) {
            for (u32 i = 1; i < NAV_DEPTH; ++i) navStack[i - 1] = navStack[i];
            --navDepth;
        }
        navStack[navDepth++] = screen;
        screen = s;
    }

    /// Закрыть экран туда, откуда пришли, — как «Назад».
    void closeToPrevious() {
        screen = previousScreen();
        if (navDepth) --navDepth;
    }

    /// Встать на экран, забыв, откуда пришли: «продолжить», вход в
    /// мир, выход в главное меню, конец разговора.
    void resetTo(Screen s) {
        navDepth = 0;
        screen = s;
    }

    /// Войти в игру: основа — HUD, стопка пуста.
    void enterGame() {
        atMainMenu = false;
        resetTo(Screen::Hud);
    }

    /// Выйти в главное меню.
    void enterMainMenu() {
        atMainMenu = true;
        drag.clear();
        resetTo(Screen::MainMenu);
    }

    /// Аппаратная кнопка «Назад»: закрывает текущий экран, а не игру.
    /// Из HUD открывает паузу — так же, как это делают все Android-игры.
    void onBackPressed() {
        // Открытое подтверждение «Назад» отменяет — и только его.
        if (confirm.active) { confirm = Confirm{}; return; }
        // Ждали клавишу — «назад» отменяет ожидание, а не экран.
        if (bindCaptureActive()) { bindCapture_ = BindCapture{}; return; }

        switch (screen) {
            case Screen::Hud:
                openScreen(Screen::PauseMenu);
                break;
            case Screen::PauseMenu:
                resetTo(Screen::Hud);
                break;
            case Screen::MainMenu:
                // С корня «назад» уходит из игры — как у любого
                // приложения, но с вопросом: палец промахивается.
                askQuit();
                break;
            case Screen::Presentation:
                // Открытый выбор этапа закрывается первым — ролик
                // остаётся на экране.
                if (presentationPicker) presentationPicker = false;
                else closeToPrevious();
                break;
            case Screen::NewWorld:
                // Открытая клавиатура прячется первой — экран остаётся.
                if (newWorldKeyboard) newWorldKeyboard = false;
                else closeToPrevious();
                break;
            case Screen::ButtonLayout:
                // Взятый с геймпада элемент кладётся первым.
                if (layoutGrab_) layoutGrab_ = false;
                else layoutLeave();
                break;
            case Screen::Inventory:
                // Несомое с геймпада кладётся обратно первым.
                if (padCarry_.on) padCarry_.on = false;
                else closeToPrevious();
                break;
            case Screen::Map:
                // Редактор метки закрывается первым, а перед ним — его
                // клавиатура; карта остаётся.
                if (markerEdit_.on && markerEdit_.keyboard) markerEdit_.keyboard = false;
                else if (markerEdit_.on) markerEditorClose();
                else {
                    mapMarkers_ = false;
                    markerPick_ = -1;
                    closeToPrevious();
                }
                break;
            case Screen::Dialogue:
                // Диалог закрывается действием, чтобы житель вышел из
                // состояния Talk.
                closeDialogue();
                resetTo(Screen::Hud);
                break;
            default:
                closeToPrevious();
                break;
        }
    }

    /// Выход из приложения — с вопросом.
    void askQuit();
    /// Подтверждения с вопросом (GAPUI-002): зачаровать рецептом idx —
    /// имя, цена и состав; выбросить вещь из ячейки — что и сколько.
    void askEnchant(i32 idx);
    void askDrop(u32 slot, const items::ItemStack& st);

    /// Кнопка Start на геймпаде.
    void togglePause() {
        // В главном меню игры нет — и ставить на паузу нечего.
        if (atMainMenu) return;
        if (screen == Screen::Hud) openScreen(Screen::PauseMenu);
        else if (screen == Screen::PauseMenu) resetTo(Screen::Hud);
    }

    /// Итог действия участника этого устройства (onAction): звук,
    /// строка состояния, уведомление, закрытый разговор.
    void showOutcome(player::Player& actor, const player::ScreenOutcome& o);

    std::function<void()> onSave;
    std::function<void()> onQuit;
    /// Главное меню: войти в открытый мир.
    std::function<void()> onContinue;
    /// Пауза: сохранить мир, снять превью и выйти в главное меню.
    std::function<void()> onExitToMenu;
    /// Нажать «взаимодействие» — касанием подсказки «Говорить» под
    /// прицелом. Назначает игра; без игры (проверки) — не назначено.
    std::function<void()> onInteract;

    void setDialogueActive(bool active) {
        if (active) screen = Screen::Dialogue;
        else if (screen == Screen::Dialogue) resetTo(Screen::Hud);
    }

    void openInventory() { openScreen(Screen::Inventory); drag.clear(); }
    void openCrafting(crafting::StationType st) {
        nearbyStation = st;
        selectedRecipeIdx = -1;
        craftPick_ = 0;
        openScreen(Screen::Crafting);
    }
    void openTrade(u32 traderEntity) {
        tradeCtx.traderEntity = traderEntity;
        tradeCtx.tab = 0;
        tradeCtx.selectedIdx = -1;
        tradeCtx.selCount = 1;
        openScreen(Screen::Trade);
    }
    void openEnchant() {
        enchantCtx.selectedIdx = -1;
        openScreen(Screen::Enchant);
    }
    /// Открыть книгу на первом развороте. Собирается заново при каждом
    /// открытии: язык и реестры могли смениться. Открытая книга
    /// шелестит страницами (ROADMAP 3.3.8).
    void openBook(books::BookId id);
    /// Книга с полки (ROADMAP 3.3.9). Прочитана — открыть; в сумке
    /// (`bagSlot`) — прочитать командой участника, как «Читать» в сумке:
    /// книга уйдёт в библиотеку и откроется. Нет ни там, ни там —
    /// просто открыть: так стоит на полке книга-гайд, справка доступна
    /// всегда.
    void openShelfBook(books::BookId id, bool onShelf, i32 bagSlot);
    books::BookId openBookId() const { return openBook_.id; }
    /// Разворот, на котором открыта книга, и сколько их — по раскладке
    /// последнего кадра книги.
    u32 bookSpread() const { return bookSpread_; }
    u32 bookSpreadCount() const;
    /// Страницы книги после раскладки последнего кадра: строки каждой.
    u32 bookPageCount() const { return (u32)bookPages_.size(); }
    /// Перелистнуть на `d` разворотов (назад — меньше нуля).
    void turnBookPage(i32 d);
    /// Страница, с которой начинается глава `chapter` (номер с нуля),
    /// по раскладке последнего кадра книги; нет такой главы — 0.
    u32 bookChapterPage(u32 chapter) const {
        return chapter < bookChapterPage_.size() ? bookChapterPage_[chapter] : 0u;
    }
    /// Строка главы `chapter` в оглавлении, если она на открытом
    /// развороте, — по последнему кадру; иначе нулевой прямоугольник.
    Rect bookContentsEntry(u32 chapter) const;

    /// Настройки сменили не из меню — развёртка настроек в проверках
    /// (ROADMAP 4.2): тот же путь, что у строки меню.
    void settingsChangedOutside() { notifySettingsChanged(); }

private:
    const input::TouchInput* touch_ = nullptr;

    void drawHud(player::Player& player,
                 world::ChunkManager& world, f32 fps);
    void drawXpBar(player::Player& player);
    void drawTargetBar();
    void drawResonanceBar(player::Player& player);
    void drawStatusIcons(player::Player& player);
    // ---- Карта (ROADMAP 3.3.9; ui_system_map.cpp) ----
    /// Как мир ложится на экран: точка мира под серединой, масштаб и
    /// базис «вперёд — вверх» (у миникарты — взгляд игрока, у карты
    /// крупно — север).
    struct MapView {
        glm::vec2 origin{ 0.f };     ///< мир (x, z) под серединой
        glm::vec2 center{ 0.f };     ///< середина на экране
        f32       scale = 1.f;       ///< точек экрана на блок
        glm::vec2 fw{ 0.f, -1.f };   ///< мир: что вверху экрана
        glm::vec2 right{ 1.f, 0.f }; ///< мир: что справа
        glm::vec2 toScreen(f32 wx, f32 wz) const {
            const glm::vec2 d{ wx - origin.x, wz - origin.y };
            return center + glm::vec2(glm::dot(d, right), -glm::dot(d, fw)) * scale;
        }
    };
    /// Исследованная земля: ряды ячеек одного цвета — по
    /// четырёхугольнику. `circle` — круг радиуса `rangeZ` блоков,
    /// иначе прямоугольник ±rangeX × ±rangeZ (только без поворота).
    void drawMapTerrain(const map::KnownMap& km, const MapView& v,
                        f32 rangeX, f32 rangeZ, bool circle, f32 alpha);
    /// Область места, о котором только узнал (3.3.9, шаг 10): круг
    /// радиуса `r` точек — залитый (`fill`) и с контуром; с `clipR` > 0
    /// контур — только внутри круга (clipC, clipR): так на миникарте, у
    /// которой обрезки нет.
    void drawMapArea(f32 x, f32 y, f32 r, UiColor c, bool fill,
                     glm::vec2 clipC = glm::vec2(0.f), f32 clipR = 0.f);
    /// Метка места с тёмной обводкой; `s` — полуразмах. Вид места — и
    /// цветом, и формой (§9 дизайн-системы; аудит AA-готовности,
    /// UXF-005): враждебное — «✕», цель задания — ромб, дружественное —
    /// квадрат, ориентир — треугольник. Круг — у своих меток игрока.
    void drawMapMark(f32 x, f32 y, f32 s, map::PlaceCategory cat);
    /// Миникарта на HUD — в своём месте раскладки (HudLayout::minimap).
    void drawMinimap(player::Player& player);
    /// Подсказка «использовать»: отпирает ремесло и зачарование.
    void drawInteractPrompt();
    void drawHudResources(player::Player& player);

    /// Фон и заголовок полноэкранного экрана — одним вызовом.
    ///
    /// Единственное место, где они появляются. До этого каждый экран
    /// рисовал их сам, и семь из десяти — сырыми числами мимо темы и
    /// раскладки: `rect(0, 0, screenW_, screenH_, rgba(10, 5, 30,
    /// 235))` и заголовок по доле ширины. Отсюда и разнобой фонов, и
    /// заголовки, лежащие на полосах HUD.
    ///
    /// `fit` — содержимое экрана, когда его мало: подложка обжимает
    /// его (`HudLayout::menuSheetAround`), а не ложится во всю область.
    void drawMenuBackdrop(const char* title, const Rect* fit = nullptr);

    void drawPauseMenu(player::Player& player);
    void drawInventory(player::Player& player);
    void drawHotbar(player::Player& player);
    /// Прицел и под ним — удар по блоку: полоса набитого и значок
    /// того, чем бьют.
    void drawCrosshair(player::Player& player);
    /// Подобранное над поясом (HudLayout::pickupRow).
    void drawPickupFeed();
    /// Одна сетка ячеек: сумка, экипировка и пояс рисуются ею же.
    ///
    /// `clip` — что из неё видно: ячейки целиком вне этого
    /// прямоугольника не рисуются и касаний не ловят. Пустой
    /// прямоугольник (нулевой высоты) означает «видно всё».
    void drawSlotGrid(player::Player& player, const HudLayout::CellGrid& g,
                      u32 firstSlot, u32 count, Rect clip = {});

    /// Прокрутка пальцем внутри области.
    ///
    /// `Scroll` умеет `beginDrag`/`updateDrag`/`endDrag` с самого
    /// своего появления — и не звал их НИКТО: списки ремесла,
    /// журнала и торговли листались одними кнопками «вверх» и
    /// «вниз». Написанный и неподключённый жест — ровно та болезнь,
    /// которую в этом проекте уже лечили у квестовых уведомлений и
    /// у эликсиров.
    ///
    /// `blocked` — не начинать прокрутку с этого касания: в
    /// инвентаре палец, опущенный на занятую ячейку, несёт предмет,
    /// а не листает. Начатую прокрутку это не прерывает.
    ///
    /// Заодно отмечает список для полосы прокрутки: её рисует
    /// drawScrollbars после всего экрана, одним видом для всех.
    void feedScrollDrag(Scroll& sc, const Rect& area, bool blocked = false);
    /// Полосы прокрутки у отмеченных в этом кадре списков, где скрыто
    /// содержимое (docs/audits/UI_UX_AUDIT_V1.md, И18, И26).
    void drawScrollbars();
    /// Обводка того, что под свободным курсором мыши (К5, W3).
    void drawHoverMark();
    /// Что за предмет и что с ним можно сделать.
    void drawItemDetails(player::Player& player, const Rect& cell, const Rect& view);
    /// Карточка у ячейки — сумка и навыки: сбоку и не поверх ячейки
    /// (ячейка в левой половине области — карточка справа, в правой —
    /// слева; где тесно — с просторной стороны), по высоте от верха
    /// ячейки и целиком в области. Сперва сторона и ширина, потом —
    /// по известной высоте — прямоугольник.
    struct SideCard { bool right = true; f32 w = 0.f; };
    SideCard sideCardWidth(const Rect& cell, const Rect& area, f32 wantW) const;
    Rect sideCardRect(const Rect& cell, const Rect& area, const SideCard& s, f32 h) const;
    void drawSkillCard(progression::SkillTree& tree, const Rect& cell, const Rect& area);
    /// Ширина карточки навыка: описание в три-четыре строки.
    static constexpr f32 SKILL_CARD_W_DP = 300.f;
    void drawSkillTreeScreen(player::Player& player);
    void drawAttributesScreen(player::Player& player);
    /// Кнопка «+»/«−» одного вида на всю игру.
    void drawStepper(const Rect& r, const char* label,
                     bool pressed, bool enabled);

    /// Вес кнопки: главное действие экрана выделено рамкой акцента,
    /// остальные — обычной рамкой. Третьего вида нет: кнопка, которая
    /// выглядит иначе, должна и значить иное.
    enum class ButtonTone : u8 { Normal, Primary };
    /// Штриховка недоступной плашки r со срезом cutDp.
    void hatchDisabled(const Rect& r, f32 cutDp);
    /// Кнопка с подписью — одного вида на всю игру. Возвращает, нажата
    /// ли она в этом кадре. Выключенная не зовёт `onTap` и видна
    /// приглушённой; касание по ней всё равно поглощается.
    bool drawButton(const Rect& r, const char* label, ButtonTone tone,
                    bool enabled, std::function<void()> onTap);
    /// Та же кнопка со значком вместо подписи: пиксельный значок
    /// кнопок управления, целым числом пикселей экрана на пиксель.
    bool drawIconButton(const Rect& r, ControlIcon icon, ButtonTone tone,
                        bool enabled, std::function<void()> onTap);


    void drawDialogueScreen(player::Player& player,
                            world::ChunkManager& world);
    void drawQuestLogScreen(player::Player& player);
    /// Текущая цель на HUD: что делать прямо сейчас.
    void drawQuestTracker(player::Player& player);
    /// Подпись указателя под прицелом (lookSign) — без нажатия.
    void drawSignCaption();
    /// Подпись на месте подсказки взаимодействия, без нажатия: сверху —
    /// `head`, снизу — `body` (указатель у дороги, отказ разговора).
    void drawPromptCaption(const char* head, const std::string& body);
    /// Строка цели на HUD после названия: счёт и сторона к месту
    /// (3.3.4, шаг 6); нечего сказать — пусто.
    std::string questTrackerLine(player::Player& player, const quests::Quest& q) const;
    /// Отметки по краю экрана: откуда игрока бьют.
    void drawHurtMarks(player::Player& player);
    /// Указатель на оставленное там, где игрок пал.
    void drawLostGoldMark(player::Player& player);
    /// Подробности выбранного задания: цель, прогресс, награда.
    void drawQuestDetails(player::Player& player);
    void drawReputationScreen(player::Player& player);
    void drawEventLogScreen();
    /// Метка вида события у края строки журнала: тоном и формой (§9,
    /// UXF-005) — рядовое тонкой полосой, хорошее двойной, опасное
    /// вдвое толще. Одна у журнала на HUD и у его истории.
    void drawNoticeMark(f32 x, f32 y, f32 w, f32 h, theme::NoticeKind kind, u8 alpha, bool right);

    void drawSaveLoadScreen(player::Player& player);
    void drawWorldsScreen();
    /// Главное меню поверх открытого мира.
    void drawMainMenu();
    /// Презентация: текст и кнопки поверх мира ролика.
    void drawPresentation();
    void drawNewWorldScreen();
    void drawIsoSnapshotScreen();
    void drawGenLayersScreen();
    void drawLegalScreen();
    void drawInputBindsScreen();
    void drawBookScreen();
    void drawBookshelfScreen(player::Player& player);
    void drawMapScreen(player::Player& player);
    /// Разложить открытую книгу на страницы ширины `w` и высоты `h`
    /// (поле текста страницы): каждая глава — с новой страницы, запись
    /// не рвётся между страницами. У книги с главами впереди —
    /// оглавление: строка на главу с номером её страницы, где тесно —
    /// в две колонки.
    void paginateBook(f32 w, f32 h);
    struct BindCapture {
        bool active = false;
        BindColumn column = BindColumn::Key;
        controls::Action action = controls::Action::Count;
        /// Сколько ещё показывать «эта занята игрой».
        f32 deniedT = 0.f;
    };
    BindCapture bindCapture_;
    static constexpr f32 BINDS_RESET_W_DP = 160.f;
    /// Ячейка клавиши не уже этого: «Левый Shift» и «Нажмите клавишу».
    static constexpr f32 BINDS_CELL_MIN_DP = 120.f;
    /// И не шире: в ячейке одна клавиша — «W», «A», «L1». На мониторе
    /// она была 210 dp, на телефоне — 290.
    static constexpr f32 BINDS_CELL_MAX_DP = 180.f;
    static constexpr f32 BINDS_DENIED_S = 2.f;
    void drawDebugScreen();
    void drawDebugPage(const Rect& area);
    void drawDebugLogs(const Rect& area);
    /// Экранная клавиатура. Область — то, что от экрана осталось.
    void drawKeyboard(Rect area);
    void drawCraftingScreen(player::Player& player);
    void drawTradeScreen(player::Player& player);
    void drawEnchantScreen(player::Player& player);
    void drawSettingsScreen(player::Player& player);
    void drawGraphicsTab(std::vector<Rect>& sliderRows);
    /// Плашка общей оценки над строками вкладки «Графика».
    void drawGraphicsScore(const Rect& r);
    /// Легенда цены под плашкой оценки: «Нагрузка: ▪ слабая ▪▪ заметная
    /// ▪▪▪ сильная» — квадратиками тех же цветов, что у строк.
    void drawGraphicsCostLegend(const GraphicsTabLayout& G);
    /// Шкала ступени общей оценки: пять делений, закрашено по ступени
    /// (отлично — все, критично — одно). Возвращает ширину.
    f32 drawPerfMeter(f32 x, f32 y, f32 cell, dbg::Grade g, UiColor tone);
    /// Редактор раскладки: рамки кнопок, панель и подсказка.
    void drawButtonLayoutEditor();
    /// Места элементов HUD — в раскладку: на экране раскладки — из
    /// черновика, иначе — из настроек. Зовётся каждым кадром: элементов
    /// два, и раскладку ради них не пересобирать.
    void syncHudItems();
    /// Элемент HUD, который сейчас тащат на экране раскладки: какой,
    /// где его взяли относительно левого верхнего угла.
    struct HudDrag {
        bool active = false;
        u32  item = 0;
        f32  grabX = 0.f, grabY = 0.f;
    };
    HudDrag hudDrag_{};
    /// Элемент HUD взят с клавиатуры или геймпада (layoutGrabbed).
    bool layoutGrab_ = false;
    /// Метка карты, как её нарисовали в этом кадре: для касаний и
    /// наведения (шаги 5–6 ROADMAP 3.3.9).
    struct MapMarkHit {
        map::Place place;
        u8         how = 0;
        bool       quest = false;
        glm::vec2  at{ 0.f };
        f32        r = 0.f;
        /// Область места, о котором только узнал (at — её середина, r —
        /// радиус на экране); касание внутри круга — её, если рядом нет
        /// метки.
        bool       area = false;
        u16        toldBy = 0;   ///< кто рассказал (KnownPlace::toldBy)
    };
    std::vector<MapMarkHit> minimapMarks_;
    std::vector<MapMarkHit> bigMapMarks_;
    /// Выбранная метка: касанием (подпись, второе касание —
    /// описание) или щелчком (сразу описание). Гаснет сама.
    struct MapPick {
        bool       on = false;
        bool       details = false;
        bool       big = false;          ///< на карте крупно, а не на миникарте
        map::Place place;
        f32        age = 0.f;
    };
    MapPick mapPick_{};
    /// Карта крупно: что под серединой (мир x, z) и сколько блоков от
    /// середины до верхнего края, как его выбрал игрок. Открыли заново —
    /// середина на игроке (mapCamSet_), масштаб помнится. На экране —
    /// mapRangeNow(): не дальше mapRangeMax_, рамки исследованного
    /// (решение автора 19 октября 2026).
    glm::vec2 mapOrigin_{ 0.f };
    f32       mapRange_ = 128.f;
    f32       mapRangeMax_ = 128.f;
    bool      mapCamSet_ = false;
    f32  mapRangeNow() const;
    /// Точек экрана на блок на карте крупно.
    f32  mapScale() const;
    /// Пальцы и мышь на карте крупно: один ведёт карту, два — ещё и
    /// щиплют. Повели дальше касания — это не нажатие метки.
    struct MapGesture {
        i32       id[2] = { -1, -1 };
        glm::vec2 at[2]{};
        glm::vec2 start{ 0.f };
        bool      moved = false;
    };
    MapGesture mapGesture_{};
    /// Касание на карте крупно (phase — как у routeTouch); true — оно
    /// карты: ведение или щипок.
    bool mapGestureTouch(i32 id, f32 px, f32 py, int phase);
    /// Приблизить (k < 1) или отдалить (k > 1) карту крупно, не сдвигая
    /// точку экрана (x, y).
    void mapZoomAt(f32 k, f32 x, f32 y);
    /// Сдвинуть карту крупно за пальцем на (dx, dy) точек экрана.
    void mapPan(f32 dx, f32 dy);
    /// Держать карту крупно в рамке исследованного: край окна не выходит
    /// за неё, отдаление — пока она не поместится вся.
    void clampMapCam(const map::KnownMap* km, const glm::vec2& feet);
    /// Касание или щелчок по карте в (x, y): метка рядом — подпись, по
    /// ней же второй раз — описание; мимо меток на миникарте — карта
    /// крупно.
    void mapTap(bool big, f32 x, f32 y, bool click);
    /// Ближайшая к (x, y) метка в пределах досягаемости пальца.
    const MapMarkHit* mapMarkAt(const std::vector<MapMarkHit>& marks, f32 x, f32 y) const;
    /// Подпись над меткой и описание места.
    void drawMapInfo(player::Player& player, const std::vector<MapMarkHit>& marks,
                     bool big, const Rect& bounds);
    /// Куда игрок смотрел по горизонтали в последний раз: глядя прямо
    /// вниз или вверх, направления нет — миникарта держит прежнее.
    glm::vec2 mapHeading_{ 0.f, -1.f };

    // ---- Свои метки (ROADMAP 3.3.11) ----
    bool mapMarkers_ = false;
    bool mapMarkersHint_ = false;
    std::vector<PlayerMarkView> minimapPlayerMarks_, bigMapPlayerMarks_;
    /// Метка, чью подпись показывают вне режима меток (касание или
    /// наведение мыши); -1 — никакой.
    i64 markerPick_ = -1;
    /// Редактор: новая метка в `at` или правка метки `number`. Название
    /// набирается полем ввода — экранной клавиатурой игры или клавишами
    /// компьютера (textEntryActive), как имя мира.
    struct MarkerEditor {
        bool on = false;
        bool create = true;
        u32 number = 0;
        glm::ivec2 at{ 0 };
        u8 color = 0;
        TextEntry name;
        bool keyboard = false;
    };
    MarkerEditor markerEdit_{};
    /// Метка игрока под (x, y) на карте крупно — в пределах пальца; -1 — нет.
    i64 playerMarkAt(f32 x, f32 y) const;
    /// Открыть редактор: новой метки в колонке at или правки метки number.
    void openMarkerCreate(glm::ivec2 at);
    void openMarkerEdit(const map::Marker& m);
    /// «Создать» / «Сохранить»: действием участника (Р3).
    void markerEditorConfirm();
    void markerEditorRemove();
    void markerEditorClose() { markerEdit_.on = false; markerEdit_.keyboard = false; }
    /// Знак метки игрока: кружок её цвета в тёмной кайме.
    void drawPlayerMarker(f32 x, f32 y, f32 r, UiColor c);
    /// Метки игрока на карте крупно и на миникарте.
    void drawBigMapPlayerMarks(const map::KnownMap* km, const MapView& v, const Rect& area);
    /// edge — край земли миникарты от середины, rimR — где на ободе
    /// стоит север, northR — его радиус (метка — чуть меньше).
    void drawMinimapPlayerMarks(const map::KnownMap* km, const MapView& v, f32 cx, f32 cy,
                                f32 edge, f32 rimR, f32 northR);
    void drawMarkerEditor();
    /// Сказать игре, что настройки поменялись.
    ///
    /// Раньше это был лямбда-объект на стеке drawSettingsScreen, и
    /// обработчики тумблеров захватывали его ПО ССЫЛКЕ. Но обработчик
    /// живёт дольше кадра: UiContext копирует его при нажатии и
    /// вызывает при отпускании — через пять-семь кадров, когда кадр,
    /// создавший лямбду, давно свёрнут. Нажатие на любой тумблер
    /// читало мёртвый стек и роняло игру. Метод класса живёт столько
    /// же, сколько сам UiSystem, и захватывать его не нужно вовсе.
    /// Раскладка пересобирается здесь же: масштаб интерфейса и
    /// зеркало берутся из настроек, а пересобиралась она только при
    /// смене размера экрана — ползунок масштаба не менял ничего до
    /// перезапуска.
    void notifySettingsChanged() {
        rebuildLayout();
        if (onSettingsChanged) onSettingsChanged();
    }

    /// Журнал событий (3.3.5): слой HUD — над миром и HUD, под окнами
    /// экранов (решение автора 16 октября 2026): окна он не перекрывает.
    void drawJournal();
    /// Строка состояния окна (поручение автора 16 октября 2026): журнал
    /// под окном не виден, и последнее его событие окно показывает само —
    /// в строке заголовка, между заголовком и кнопками справа; в главном
    /// меню — в ряду версии. Тон — по виду события, как в журнале.
    void drawWindowStatus();
    /// Служебная строка HUD: частота кадров, координаты.
    void drawDebugLine(u32 line, const char* text, f32 scale, UiColor c);
    /// Кнопка закрытия одного вида на всю игру — в общем месте
    /// (layout_.closeButton(), Р16) или, где оно занято, — в своём.
    void drawCloseButton(std::function<void()> onClose);
    void drawCloseButtonAt(const Rect& r, std::function<void()> onClose);
    /// Правый край текста в строке заголовка — левее кнопки закрытия.
    f32 titleTextRight() const {
        return layout_.closeButton().x - layout_.dp(theme::SPACE_M_DP);
    }
    /// Модальное подтверждение поверх всего.
    void drawConfirm();

    /// ---- Помощники ----
    void drawItemIcon(items::ItemStack& stack, float x, float y, float size,
                      bool selected);
    void drawDragOverlay();

    /// ---- Перенос предмета пальцем ----
    /// Замечает начало переноса и завершает его при отпускании.
    /// Зовётся из экрана инвентаря, после всех сеток ячеек.
    void updateSlotDrag(items::Inventory& inv);

    /// Ячейка, на которой палец задержался перед началом переноса.
    i32       dragPressSlot_ = -1;
    glm::vec2 dragPressPos_{0.f, 0.f};
    f32       dragPressTime_ = 0.f;
    /// Был ли палец на экране в прошлом кадре: отпускание — это
    /// переход true → false, отдельного события интерфейс не даёт.
    bool      dragPointerWas_ = false;
    /// Ячейка под пальцем в момент отпускания; -1, если мимо всех.
    i32       dragDropSlot_ = -1;
    /// Шаг времени последнего кадра — для порога долгого тапа.
    f32       uiDt_ = 0.f;

    UiRenderer renderer_;
    UiContext  ui_;
    HudLayout  layout_;
    i32        screenW_ = 1080;
    i32        screenH_ = 1920;
    i32        densityDpi_ = 0;      ///< 0 — система не сообщила
    SafeInsets safe_{};              ///< вырез камеры: setSafeInsets
    bool       desktop_ = false;     ///< монитор: setDesktop
    bool       padOnHud_ = true;     ///< круглые кнопки на HUD: setPadOnHud
    bool       padPlay_ = false;     ///< играют геймпадом: setPadPlay
    std::vector<Rect> padHintRects_; ///< значки крестовины кадра

    /// Подсказки кнопок HUD (И19).
    f32        hudHold_[HUD_HINT_COUNT] = {};
    bool       navPressed_[2] = {};  ///< меню и сумка: нажаты в этом кадре
    i32        hudHintCur_ = -1;
    i32        hudLabelCur_ = -1;
    f32        hudHintT_ = 0.f;      ///< сколько висит текущая
    f32        hudHintWait_ = HUD_HINT_FIRST_S;
    Rect       hudHintRect_{};
    bool       hudHintsChanged_ = false;
    void       rebuildLayout();
    u32        hudLayoutVersion_ = 0;
    VkDevice   dev_ = VK_NULL_HANDLE;

    /// Скролл
    /// Ширина кнопки режима в строке заголовка экрана сохранений.
    static constexpr f32 MODE_BUTTON_W_DP = 160.f;
    static constexpr f32 SORT_BUTTON_W_DP = 96.f;
    Rect invSortTarget_{};
    Rect invCard_{};
    std::vector<CardButton> invCardButtons_;
    /// Перенос с клавиатуры и геймпада (3.5.6; ответ автора 28 октября
    /// 2026 — вся игра с геймпада): «Переложить» и «Разделить» в
    /// карточке берут вещь целиком или половину; следующая ячейка,
    /// нажатая фокусом, — куда положить (тем же DragItem, что палец);
    /// «назад» — отмена. Из сумки вещь не вынута, как и у пальца.
    struct PadCarry { bool on = false; u32 from = 0; u16 count = 0; };
    PadCarry padCarry_{};
    Rect skillCard_{};
    Rect skillLearn_{};
    Rect invSelCell_{};
    /// Карточка не уже этого: имя предмета и ряд из трёх кнопок.
    static constexpr f32 INV_CARD_MIN_W_DP = 240.f;

    // ---- Действия (player/screen_action.h) ----
    /// Чьи действия и в каком мире — с последнего кадра. Нужны, когда
    /// игры нет (onAction не назначен) и действие исполняется сразу.
    player::Player*      actor_ = nullptr;
    world::ChunkManager* world_ = nullptr;
    void act(const player::ScreenAction& a);
    void closeDialogue();
    /// Сделка с торговцем открытого экрана — по его устойчивому номеру.
    player::ScreenAction tradeAction(player::ScreenActionKind kind, u16 itemId, u16 count) const;

    /// Пауза прокручивается целиком: на узком экране группы встают
    /// стопкой и в высоту не помещаются.
    Scroll pauseScroll;
    /// Уже столбца пауза в столбцы не раскладывается.
    static constexpr f32 PAUSE_MIN_COL_DP = 200.f;
    /// Шире столбец паузы не растёт: кнопка во всю ширину планшета
    /// не читается лучше, а пустое место — не беда.
    static constexpr f32 PAUSE_MAX_COL_DP = 380.f;
    /// Окно превью в карточке мира: ширина к высоте. Снимок области
    /// 64x64 в изометрии чуть шире, чем выше.
    static constexpr f32 WORLD_PREVIEW_ASPECT = 1.35f;
    /// Строка, укороченная до ширины: с «..» на конце, по буквам.
    std::string fitText(const std::string& text, f32 maxW, f32 scale) const;
    /// Главное меню: ширина столбца кнопок, крупность названия,
    /// плотность левой полосы и ширина её спада к миру.
    static constexpr f32 MAIN_MENU_BUTTON_W_DP = 280.f;
    static constexpr f32 MAIN_MENU_TITLE_SCALE = 6.f;
    static constexpr u8  MAIN_MENU_PANEL_ALPHA = 196;
    static constexpr f32 MAIN_MENU_FADE_DP     = 72.f;
    /// Значок на круглой кнопке и на кнопке навигации — такая доля
    /// её поперечника, не больше.
    static constexpr f32 PAD_ICON_FRACTION = 0.62f;
    /// Доля значка в кнопке меню со значком: та же, что у кнопок
    /// управления, — значок один и тот же рисунок везде.
    static constexpr f32 ICON_BUTTON_FRACTION = 0.62f;
    static constexpr f32 NAV_ICON_FRACTION = 0.66f;
    /// Подложка блока задания: заметна как кнопка, но тише полос.
    static constexpr u8 QUEST_BLOCK_ALPHA = 128;

    /// Ряд фракции на экране репутации: название, отношение и
    /// полоса.
    static constexpr f32 REP_ROW_H_DP = 64.f;
    /// Ряд фракции не шире: имя слева и полоса справа — рядом.
    static constexpr f32 REP_ROW_MAX_W_DP = 560.f;
    /// Уже ряд не бывает: имя фракции, отношение и полоса в строку.
    static constexpr f32 REP_ROW_MIN_W_DP = 280.f;

    /// Ширина подписи «очки навыков» в строке заголовка.
    static constexpr f32 POINTS_LABEL_W_DP = 200.f;

    /// Столбцы древа навыков. Восемь узлов в столбце не
    /// помещаются в высоту бюджетного экрана.
    Scroll skillScroll;

    Scroll craftScroll;
    /// Карточки сохранений. Девять штук в полный рост на
    /// бюджетный экран не помещаются.
    Scroll saveScroll;
    Scroll worldsScroll;
    /// Список рецептов алтаря. Он длиннее экрана: шестнадцать
    /// ступеней, а помещается пять-шесть.
    Scroll enchantScroll;
    Scroll questScroll;
    /// Подробности задания: рассказ с причиной (3.2.1, шаг 9), путь
    /// словами и награда не всегда встают в панель — на телефоне
    /// стоймя награда уходила под её край. Выбрано другое задание —
    /// с начала (questDetailOf_).
    Scroll questDetailScroll;
    i32    questDetailOf_ = -1;
    Scroll settingsScroll;
    Scroll tradeScroll;
    /// Правовая информация: уведомления лицензий — сотни строк.
    Scroll legalScroll;

    // ---- Окно отладки (ui/debug_window.cpp) ----
    dbg::Tab debugTab_ = dbg::Tab::Overview;
    std::vector<dbg::Row> debugHeader_;
    dbg::PerfScore debugScore_;
    Rect debugScoreRect_{};
    /// Оценка для плашки вкладки «Графика» (setPerfScore).
    dbg::PerfScore perfScore_;
    /// Когда последний раз сказали «упрощена» и «улучшена» (noteAutoTune).
    f64 tuneNoticeAt_[2] = { -1e9, -1e9 };
    /// Когда последний раз сказали «меньше 30 кадров» (noteFrameFloor).
    f64 floorNoticeAt_ = -1e9;
    u32 frameFloorDepth_ = 0;
    std::array<dbg::Page, dbg::TAB_COUNT> debugPages_{};
    u64 debugReportSeq_ = 0;
    dbg::LogView debugLog_;
    Scroll debugScroll_[dbg::TAB_COUNT];
    Scroll debugLogScroll_;
    /// Строки журнала после переноса — пересобираются, когда меняется
    /// видимый список (LogView::version) или ширина.
    struct DebugLogLine { std::string text; UiColor color; };
    std::vector<DebugLogLine> debugLogLines_;
    u64 debugLogVersion_ = 0;
    f32 debugLogWrapW_ = -1.f, debugLogWrapGlyph_ = -1.f;
    f64 debugCopiedAt_ = -1.0;
    bool debugCopyOk_ = false;
    std::array<Rect, dbg::TAB_COUNT> debugTabRects_{};
    Rect debugCloseRect_{}, debugContentRect_{};
    std::vector<std::pair<std::string, Rect>> debugButtonRects_;
    /// Открытая книга и её раскладка: страницы — строки из слов и
    /// значков, на своих местах. Раскладывается заново, когда меняется
    /// размер страницы или букв.
    struct BookTok { std::string text; u16 icon = 0; };
    struct BookLine {
        std::vector<BookTok> toks;
        f32 x = 0.f, y = 0.f;      ///< от левого верхнего угла поля текста
        f32 h = 0.f;               ///< шаг строки: со значком — выше
        f32 scale = 0.f;
        UiColor color = 0;
        u16 bigIcon = 0;           ///< значок записи слева
        f32 bigIconS = 0.f;
    };
    /// Строка оглавления: касание открывает разворот с главой.
    struct BookJump {
        f32 x = 0.f, y = 0.f, w = 0.f, h = 0.f;   ///< как у BookLine
        u32 chapter = 0;           ///< какая глава, с нуля
        u32 page = 0;              ///< её первая страница
    };
    struct BookPage {
        std::string chapter;       ///< заголовок главы — в шапку страницы
        std::vector<BookLine> lines;
        std::vector<BookJump> jumps;   ///< у страниц оглавления
    };
    /// Что выбрано в сетке ремесла: 0 — ничего; рецепт — его номер;
    /// починка — CRAFT_PICK_REPAIR | (ячейка + 2).
    static constexpr u32 CRAFT_PICK_REPAIR = 0x80000000u;
    u32 craftPick_ = 0;
    std::vector<Rect> craftCells_;
    Rect craftBook_{};
    books::Book openBook_;
    std::vector<BookPage> bookPages_;
    std::vector<u32> bookChapterPage_;   ///< первая страница каждой главы
    /// Строки оглавления на развороте последнего кадра: глава и где.
    std::vector<std::pair<u32, Rect>> bookJumpRects_;
    u32 bookSpread_ = 0;
    f32 bookPagedW_ = -1.f, bookPagedH_ = -1.f, bookPagedGlyph_ = -1.f;
    /// Текст уведомлений (loadLegalNotices) и его строки после
    /// переноса. Переносится не каждый кадр, а когда меняются ширина,
    /// размер букв или язык: файл — почти сорок килобайт.
    std::string legalNotices_;
    struct LegalLine { std::string text; f32 scale; UiColor color; };
    std::vector<LegalLine> legalLines_;
    f32 legalWrapW_ = -1.f;
    f32 legalWrapGlyph_ = 0.f;
    u32 legalWrapLang_ = ~0u;
    /// Сумка, экипировка и пояс не помещаются на узкий экран все
    /// сразу: 27 + 6 + 9 ячеек требуют около 320 точек при 232
    /// доступных. Раскладкой это не решается — только прокруткой.
    Scroll invScroll;

    /// Куда смотрит игрок. Выставляет игровой цикл каждым кадром.
    f32 viewYaw_ = 0.f;

    /// Строки журнала событий сверху вниз (Notice); общий таймер — ниже.
    std::vector<Notice> notices_;
    std::vector<PastNotice> history_;
    Scroll eventScroll;
    Rect eventLogView_{};
    u32  eventLogShown_ = 0;
    f32 journalTimer_ = 0.f;
    /// Высота строки журнала на экране: текст с переносом и поля.
    f32 journalEntryH(const std::string& text) const;
    /// Полоса журнала на экране: раскладка (HudLayout::journal), низ —
    /// над экранными кнопками своей стороны.
    Rect journalArea() const;
    /// Что не помещается в журнал — старшие строки уходят.
    void trimJournal();
    std::vector<PickupLine> pickups_;
    std::vector<ScrollMark> scrollMarks_;
    f32  hoverX_ = 0.f, hoverY_ = 0.f;
    bool hoverOn_ = false;
    /// Появление экрана: какой экран был в прошлом кадре, сколько
    /// открыт и где в кадре начались затемнение, лист и содержимое меню.
    Screen motionScreen_ = Screen::Hud;
    f32    motionAge_ = 1.f;
    static constexpr usize MOTION_NONE = (usize)-1;
    usize  motionScrimFrom_ = MOTION_NONE;
    usize  motionFrom_ = MOTION_NONE;
    usize  motionContentFrom_ = MOTION_NONE;
    /// Экран открыт с другого экрана, где мир уже был затемнён:
    /// затемнение и лист остаются как были, проявляется только
    /// содержимое.
    bool   motionBackdropHeld_ = false;
    /// В этом кадре мир затемнён во весь экран — листом меню, своим
    /// затемнением экрана (новый мир, снимок мира, разговор) или окном
    /// вопроса (drawScreenScrim). По нему следующий экран знает, что
    /// затемнение уже стоит.
    bool   scrimDrawn_ = false;
    void   drawScreenScrim(u8 alpha);
    void applyOpenMotion();
    /// Подложка экрана меню, нарисованная в этом кадре (пусто — без неё).
    Rect menuSheet_{};
    /// Правый край текста заголовка окна в этом кадре (drawMenuBackdrop);
    /// < 0 — заголовка не было.
    f32  titleTextRight_ = -1.f;
    Rect windowStatusRect_{};
    /// Не-кнопки в строке заголовка этого кадра (золото сумки, очки
    /// навыков и характеристик): строка состояния их обходит, как кнопки.
    std::vector<Rect> titleRowTaken_;
    void takeTitleRow(const Rect& r) { titleRowTaken_.push_back(r); }
    /// Место строки состояния у окна без строки заголовка (разговор —
    /// ряд имени собеседника); пусто — строка заголовка или ряд версии.
    Rect statusBand_{};
    /// Строка состояния уже этого — не рисуется: тесно.
    static constexpr f32 WINDOW_STATUS_MIN_W_DP = 96.f;
    /// Фокус: для какого экрана он выставлен; сменился экран (или
    /// открылся вопрос) — фокус заново, с главного места.
    Screen focusScreen_ = Screen::Hud;
    bool   focusMainMenu_ = false, focusConfirm_ = false;
    /// Сдвиг, отложенный до кадра после прокрутки: за краем списка
    /// соседа ещё нет, он появится, когда список подвинется.
    i32    pendingNav_ = -1;
    void   pickDefaultFocus();
    void   updateFocus();
    void   scrollFocusIntoView();
    bool   scrollUnderFocus(NavDir d);
    void   drawFocusRing();
    /// Полоса подсказок внизу: что нажать, чтобы выбрать, вернуться,
    /// листать вкладки и менять значение (К5, W6).
    void   drawNavHints();
    /// Значок крестовины в квадрате box: крест контуром, стороны из lit
    /// (DPAD_*) — закрашены.
    static constexpr u8 DPAD_UP = 1, DPAD_DOWN = 2, DPAD_LEFT = 4, DPAD_RIGHT = 8;
    void   drawDpadGlyph(f32 x, f32 y, f32 box, u8 lit, UiColor on, UiColor off);
    /// Крестовина в игре, пока играют геймпадом (решение автора
    /// 25 октября 2026): ←/→ — у пояса, ↓ — у кнопки сумки, ↑ — у
    /// миникарты.
    void   drawPadPlayHints();
    NavSource navSource_ = NavSource::Pad;
    /// Чем нажали последнюю зону: от этого зависит, открыть ли
    /// экранную клавиатуру по нажатию на поле.
    enum class PressSource : u8 { Touch, Mouse, Keys, Pad };
    PressSource pressSource_ = PressSource::Touch;
    Rect   navHintsRect_{};
    Rect pickupFeedRect_{};
    /// Ширина блока цели в последнем кадре; 0 — в ширину столбца.
    f32 questTrackerW_ = 0.f;
    u32  pickupFeedShown_ = 0;

    /// Кэш для HUD (чтобы не дёргать ECS каждый кадр)
    f32 cachedHpPct = 1.f;
public:
    /// Ниже этой доли здоровья — «опасно» (UXF-003).
    static constexpr f32 LOW_HP = 0.3f;
    /// Насколько сильно сказать «здоровья мало», 0..1: 0 — не ниже
    /// LOW_HP; у самого порога уже заметно, к нулю — сильнее. Ступень по
    /// здоровью, а не движение во времени: непрерывного движения на HUD
    /// нет (UI_DESIGN_SYSTEM.md §10).
    static f32 lowHealthLevel(f32 hpPct) {
        if (!(hpPct < LOW_HP)) return 0.f;
        const f32 k = (LOW_HP - (hpPct < 0.f ? 0.f : hpPct)) / LOW_HP;
        return 0.4f + 0.6f * (k > 1.f ? 1.f : k);
    }
    /// Сердце при малом здоровье (UXF-003): удар раз в столько секунд у
    /// порога LOW_HP, к нулю здоровья — чаще (до HEART_FAST_S). Звук —
    /// третий признак после рамки полосы и краёв экрана, не цветом.
    static constexpr f32 HEART_SLOW_S = 1.05f;
    static constexpr f32 HEART_FAST_S = 0.62f;
    /// Сколько ударов сердца сыграно (проверки).
    u32 heartbeatsPlayed() const { return heartbeats_; }
private:
    f32 heartTimer_ = 0.f;
    u32 heartbeats_ = 0;
    /// Края экрана темнеют при малом здоровье (UXF-003): признак не цветом
    /// полосы, а светлотой всего кадра, свободный центр не тронут.
    void drawLowHealthEdges();
    /// Кадр смерти (аудит AA-готовности, UXF-002): пока тело мёртвое —
    /// затемнение и по центру «смерть настигла», причина, цена и куда
    /// вернёт (player::DeathNote). Мир идёт: слой — только слова.
    void drawDeathLayer(const player::Player& player);

    f32 cachedMpPct = 1.f;
    f32 cachedSpPct = 1.f;
    /// Потолок выносливости: утомление отрезает хвост полоски.
    f32 cachedSpCeil = 1.f;
    /// Воздух. Полоска показывается только когда он убывает.
    f32 cachedAirPct = 1.f;
};

} // namespace ui
