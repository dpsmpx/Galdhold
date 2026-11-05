/**
 * @file graphics.h
 * @brief Настройки графики: параметры, пресеты, ключи settings.cfg.
 *
 * Одна структура на всё, что игрок может поменять в разделе «Графика».
 * Здесь только данные и правила: какие значения допустимы, что ставит
 * каждый пресет, как значение пишется в файл. Что делает каждое
 * значение с кадром — там, где оно применяется (render/, main.cpp), и
 * сводно — в docs/GRAPHICS_SETTINGS.md.
 */
#pragma once
#include "../core/types.h"
#include <vector>

namespace config {

/// Предел кадров в секунду на выбор (GraphicsSettings::fpsLimit): без
/// предела, 30 и 60 (решение автора 30 октября 2026, Р15).
constexpr u32 FPS_LIMITS[] = { 0, 30, 60 };
constexpr u32 FPS_LIMIT_COUNT = sizeof(FPS_LIMITS) / sizeof(FPS_LIMITS[0]);
/// По умолчанию: телефон — 60, компьютер — без предела.
#if defined(__ANDROID__)
constexpr u32 FPS_LIMIT_DEFAULT = 60;
#else
constexpr u32 FPS_LIMIT_DEFAULT = 0;
#endif

/// Пресет. Low/Medium/High/Maximum — готовые наборы (LEVELS в
/// graphics.cpp). Maximum — особый режим для самых мощных устройств
/// (ROADMAP 3.5.1): снимает часть упрощений, которые обычные пресеты
/// держат, и выбирается только с подтверждением; автонастройка в него
/// не поднимает — она только снижает выбранное. Custom — ручной набор:
/// игрок поменял параметр, который входит в пресет. Пресета Auto нет:
/// замер не выбирает пресет, а снижает выбранный — это автонастройка
/// (GraphicsSettings::autoTune; решение автора 3 октября 2026).
enum class GraphicsPreset : u8 { Low = 0, Medium, High, Maximum, Custom, Count };

/// Уровень пресета. Совпадает с порядком Low/Medium/High/Maximum в
/// GraphicsPreset.
enum class QualityLevel : u8 { Low = 0, Medium, High, Maximum, Count };

enum class DynamicResolution : u8 { Off = 0, Balanced, Performance, Count };
enum class VegetationQuality : u8 { Off = 0, Low, Medium, High, Count };
enum class SkyQuality        : u8 { Low = 0, Medium, High, Count };
enum class ParticleQuality   : u8 { Off = 0, Low, Medium, High, Count };
enum class AoQuality         : u8 { Off = 0, Low, High, Count };
enum class LightQuality      : u8 { Off = 0, Low, High, Count };
enum class ShadowQuality     : u8 { Off = 0, Low, Medium, High, Count };
enum class AntiAliasing      : u8 { Off = 0, Fxaa, Msaa2, Msaa4, Count };
enum class EntityDistance    : u8 { Short = 0, Normal, Long, Count };
/// Full — без ступеней детальности: полная модель на любом расстоянии.
/// Одна настройка для «Максимума» (ROADMAP 3.5.1) и тумблера тяжёлой
/// нагрузки «Без упрощения вдали» (3.5.3): «Максимум» её ставит, в
/// списке «Детализации» она — третьим значением, а тяжёлая нагрузка
/// даёт её поверх выбранной (GraphicsSettings::objectDetailNow).
enum class ObjectDetail      : u8 { Low = 0, High, Full, Count };

/// Пределы числовых параметров.
constexpr f32 FOV_MIN = 50.f, FOV_MAX = 100.f, FOV_DEFAULT = 70.f;
constexpr i32 RENDER_SCALE_MIN = 50, RENDER_SCALE_MAX = 100, RENDER_SCALE_STEP = 5;
/// Дальность прорисовки, чанков. Ползунок — до предела этого
/// устройства (GraphicsSettings::viewDistanceMax): его ставит
/// мини-замер первого запуска, от VIEW_DISTANCE_SAFE до
/// VIEW_DISTANCE_MAX (решение автора 2 октября 2026, ROADMAP
/// «Настройки графики»). SAFE — прежний потолок ползунка, которого
/// держались все устройства до замера.
constexpr i32 VIEW_DISTANCE_MIN = 4, VIEW_DISTANCE_SAFE = 12, VIEW_DISTANCE_MAX = 32;
/// Потолок дальности тяжёлой нагрузки «Дальше предела» (ROADMAP 3.5.3),
/// чанков: на деле предел ниже — столько, сколько держит память
/// устройства (GraphicsSettings::viewDistanceFarLimit). Этот — только
/// страховка от числа, при котором один круг мира — десятки гигабайт.
constexpr i32 VIEW_DISTANCE_FAR_MAX = 64;
/// Во сколько раз «Дальше предела» отодвигает тени: ближние каскады те
/// же, растягивается последний (RenderSystem).
constexpr f32 SHADOW_FAR_SCALE = 2.f;
/// Во сколько раз «Растительность дальше» отодвигает край подлеска и
/// мелочи (render::FLORA_RANGES): кусты с 64 до 96 м, трава с 40 до 60.
constexpr f32 FLORA_FAR_SCALE = 1.5f;
/// Полная детальность растений и камней — до этого расстояния, метров
/// (блок — метр): дальше модель идёт ступенями проще. Ползунок «Полная
/// детальность до» (поручение автора 14 октября 2026: при обычных
/// максимальных настройках упрощение вдали портило картинку — первая
/// ступень у деревьев была в 22 м). BASE — прежнее расстояние, при нём
/// ступени — как были; DEFAULT — с первого запуска, дальше прежнего.
/// «Детализация объектов» — множитель поверх: «Низко» вдвое ближе.
constexpr i32 LOD_DISTANCE_MIN = 16, LOD_DISTANCE_MAX = 128, LOD_DISTANCE_STEP = 4;
constexpr i32 LOD_DISTANCE_BASE = 22, LOD_DISTANCE_DEFAULT = 48;
/// Яркость — кривая полутонов на выходе c + k·c·(1 − c), k = 2·(b − 1):
/// 1 — как есть. Небольшой
/// диапазон намеренно: чёрное остаётся чёрным, белое белым, цвета
/// материалов не трогаются, двигаются полутона.
constexpr f32 BRIGHTNESS_MIN = 0.80f, BRIGHTNESS_MAX = 1.20f, BRIGHTNESS_STEP = 0.05f;

struct GraphicsSettings {
    /// По умолчанию — High: с автонастройкой игра стремится к нему и
    /// снижает ровно столько, сколько не тянет устройство.
    GraphicsPreset preset = GraphicsPreset::High;

    // ---- личные: пресет их не трогает ----
    f32               fov            = FOV_DEFAULT;       ///< по вертикали, градусы
    /// Вертикальная синхронизация (Р15): включена — кадр идёт с частотой
    /// экрана, выключена — без предела, а цель автонастройки — половина
    /// частоты экрана, но не ниже 60 (framePacing). Выключена по
    /// умолчанию: цель 60 кадров на экранах 60–120 Гц, и автонастройка не
    /// снижает графику ради частоты, которой игрок не просил.
    bool              vsync          = false;
    /// Предел кадров в секунду (Р15, решение автора 30 октября 2026): 0 —
    /// без предела, иначе одно из FPS_LIMITS. Действует при любом
    /// положении синхронизации, и цель автонастройки не выше него. На
    /// телефоне по умолчанию 60 — без предела он всё время на полной
    /// нагрузке, греется, и троттлинг потом снимает графику до конца
    /// сессии; на компьютере — без предела.
    u32               fpsLimit       = FPS_LIMIT_DEFAULT;
    f32               brightness     = 1.f;
    DynamicResolution dynamicRes     = DynamicResolution::Off;
    /// Полная детальность растений и камней до стольких метров
    /// (LOD_DISTANCE_*). Пресет её не трогает и в «Своё» не переводит.
    /// «Детализация объектов: низкая» — у пресета Low и на ступени
    /// лестницы автонастройки — возвращает прежнюю близкую дальность
    /// (половина LOD_DISTANCE_BASE, не дальше ползунка,
    /// render::floraQuality): дальний ползунок не мешает стражу 30
    /// кадров (Р15).
    i32               lodDistance    = LOD_DISTANCE_DEFAULT;
    /// Автонастройка: держать цель частоты кадров (framePacing), снижая
    /// выбранную графику по лестнице tuneLadder — сперва то, что глаз
    /// почти не видит. Выбор игрока при этом не меняется: снижение
    /// действует поверх него и уходит, когда кадр снова в бюджете.
    /// Обязательна в игре, для игрока — переключатель, по умолчанию
    /// включён (решение автора 3 октября 2026).
    bool              autoTune       = true;
    /// «Разрешить тяжёлую нагрузку» (ROADMAP 3.5.3, исключение Р15):
    /// крайние настройки, которые могут критически снизить частоту, но
    /// раскрывают всё. Пока включена, страж 30 кадров и пределы лестницы
    /// не действуют; автонастройка тоже молчит — держится ровно выбранное
    /// (решение автора 12 октября 2026, Р15). Личная, по умолчанию
    /// выключена, включается с подтверждением. Предел памяти устройства
    /// остаётся.
    bool              heavyLoad      = false;
    /// Тумблеры под кнопкой: действуют, только пока она включена, а
    /// выключение кнопки их выбор не стирает. Включены по умолчанию:
    /// кнопка «включает экстремальные настройки», тумблер — снять одну.
    /// «Дальше предела»: дальность прорисовки — до предела памяти
    /// устройства (viewDistanceFarLimit) вместо обычного, тени дальше
    /// (SHADOW_FAR_SCALE).
    bool              heavyFarView   = true;
    /// «Без упрощения вдали»: растения и камни — полной моделью на любом
    /// расстоянии (ObjectDetail::Full поверх выбранной детализации).
    bool              heavyFullDetail = true;
    /// «Живая вода»: рябь и волны по течению — у быстрой реки бегущие
    /// струи и пена, у стоячей воды и моря лёгкая рябь от ветра
    /// (решение автора 13 октября 2026, Р15). Без неё вода — гладь с
    /// бликом солнца и отражением неба.
    bool              heavyLiveWater = true;
    // «Шире живой мир» — симуляция игры, а не картинка: его тумблер —
    // в игровых настройках (cfg::Settings::heavyWideWorld).

    // ---- входят в пресет ----
    //
    // Значения по умолчанию — уровень High (matchesLevel).
    i32               renderScale    = 100;               ///< % от экрана, шаг 5
    i32               viewDistance   = 7;                 ///< чанков
    VegetationQuality vegetation     = VegetationQuality::High;
    bool              vegetationAnim = true;
    SkyQuality        sky            = SkyQuality::High;
    ParticleQuality   particles      = ParticleQuality::High;
    AoQuality         ao             = AoQuality::High;
    LightQuality      lights         = LightQuality::High;
    ShadowQuality     shadows        = ShadowQuality::Medium;
    AntiAliasing      antiAliasing   = AntiAliasing::Msaa2;
    EntityDistance    entityDistance = EntityDistance::Long;
    ObjectDetail      objectDetail   = ObjectDetail::High;
    /// «Растительность дальше» (ROADMAP 3.5.1): подлесок и мелочь видны
    /// в FLORA_FAR_SCALE раз дальше — снимает их обрыв вдали
    /// (render::floraQuality). Ставит «Максимум».
    bool              floraFar       = false;
    /// «Полные тени растений»: карта теней — той же ступенью
    /// детальности, что кадр, а не на ступень грубее (render::FloraBatch).
    /// Ставит «Максимум».
    bool              shadowFlora    = false;

    /// Сколько ступеней лестницы автонастройка сейчас держит снятыми;
    /// 0 — выбранная графика как есть. Помнится между запусками:
    /// следующий начинает с неё, а не заново. Игрок поменял параметр
    /// пресета — снова с нуля.
    i32               tuneDepth      = 0;

    // ---- мини-замер первого запуска: не настройка, а память игры ----
    //
    // Пишется один раз, когда замера ещё не было, и дальше только
    // читается: предел ползунка не прыгает от запуска к запуску.
    /// Предел ползунка дальности на этом устройстве, чанков; 0 — замера
    /// ещё не было (тогда предел — VIEW_DISTANCE_SAFE).
    i32               viewDistanceLimit = 0;
    /// Потолок памяти мира под этот предел, МБ (VoxelWorld::
    /// setMemoryBudget); 0 — по умолчанию мира.
    i32               worldMemoryMb  = 0;
    /// Предел «Дальше предела» — только по памяти устройства, без
    /// скорости подгрузки (world::RangeVerdict::farLimit), и потолок
    /// мира под него, МБ; 0 — замера ещё не было.
    i32               viewDistanceFarLimit = 0;
    i32               worldMemoryFarMb     = 0;

    /// Действует ли сейчас «Дальше предела»: тумблер и кнопка.
    bool farView() const { return heavyLoad && heavyFarView; }
    /// Детализация объектов сейчас: «Без упрощения вдали» — Full, иначе
    /// выбранная.
    ObjectDetail objectDetailNow() const {
        return heavyLoad && heavyFullDetail ? ObjectDetail::Full : objectDetail;
    }
    /// Действует ли сейчас «Живая вода»: тумблер и кнопка.
    bool liveWater() const { return heavyLoad && heavyLiveWater; }
    /// Предел ползунка дальности сейчас.
    i32 viewDistanceMax() const;
    /// Потолок памяти мира сейчас, МБ; 0 — по умолчанию мира.
    i32 worldMemoryMbNow() const;

    void clamp();
    bool isValid() const;
};

// ---- автонастройка: лестница снижения ----
//
// Ступень снижает один параметр пресета до потолка. Порядок —
// от того, что глаз почти не видит, к заметному, по замеру заметности
// в четырёх сценах (render::LadderLook, ROADMAP 3.5.2); дальность
// прорисовки и существ — в конце (tuneKnobIsSight). Цену ступеней даёт
// развёртка цены на устройствах (render::LadderSweep, TODO.md).

enum class TuneKnob : u8 {
    AntiAliasing, Shadows, Particles, RenderScale, Vegetation, Sky,
    EntityDistance, ObjectDetail, Ao, Lights, VegetationAnim, ViewDistance,
    FloraFar, ShadowFlora, Count
};

/// Что лестница не опускает никогда (решение автора 3 октября 2026,
/// DECISIONS.md, Р15): ниже — уже не «графика проще», а игра хуже —
/// врага не видно издали, картинка мылится, мир кончается у порога.
/// Личные параметры (угол обзора, яркость, вертикальная синхронизация,
/// динамическое разрешение) лестница не трогает вовсе. Выбранное игроком ниже этих
/// пределов она не поднимает: это его выбор.
constexpr i32            TUNE_MIN_RENDER_SCALE    = 60;
constexpr i32            TUNE_MIN_VIEW_DISTANCE   = 6;
constexpr EntityDistance TUNE_MIN_ENTITY_DISTANCE = EntityDistance::Normal;

struct TuneStep {
    TuneKnob knob;
    i32      cap;    ///< значение не выше этого (перечисление — номером)
    /// Ступень только для пресета «Максимум»: у своих настроек её нет,
    /// их лестница — прежняя (ROADMAP 3.5.1; проверяющий PR #197).
    bool     maximumOnly = false;
};

/// Лестница для выбранных настроек: только ступени, которые что-то
/// снижают. Пустая — снижать нечего.
std::vector<TuneStep> tuneLadder(const GraphicsSettings& chosen);
/// Выбранные настройки, сниженные на первые depth ступеней лестницы.
/// Личные параметры не трогаются.
GraphicsSettings tuned(const GraphicsSettings& chosen, u32 depth);
/// То же по готовой лестнице этих настроек — без её постройки (кадр
/// рендера).
GraphicsSettings tuned(const GraphicsSettings& chosen, const std::vector<TuneStep>& ladder,
                       u32 depth);
/// Совпадают ли параметры пресета (то, что снижает автонастройка).
bool sameQuality(const GraphicsSettings& a, const GraphicsSettings& b);
/// Та же ли лестница: те же параметры и тот же род пресета — у
/// «Максимума» свои ступени (TuneStep::maximumOnly), и выбор «Максимума»
/// при тех же значениях — уже другая лестница.
bool sameLadder(const GraphicsSettings& a, const GraphicsSettings& b);
/// Имя параметра для журнала.
const char* tuneKnobName(TuneKnob k);
/// Параметр о том, что игрок видит в игре, а не о виде картинки:
/// дальность прорисовки и существ. Их ступени — в конце лестницы при
/// любой заметности (ответ автора 24 октября 2026), и развёртка
/// заметности их с другими не сравнивает.
bool tuneKnobIsSight(TuneKnob k);

/// Значения пресета — те поля GraphicsSettings, что в него входят.
void applyQualityLevel(GraphicsSettings& g, QualityLevel level);
/// Применить выбранный пресет. Custom не трогает ничего.
void applyPreset(GraphicsSettings& g);
/// Совпадают ли поля пресета с уровнем level.
bool matchesLevel(const GraphicsSettings& g, QualityLevel level);
/// Игрок поменял параметр пресета руками: набор становится Custom.
/// Личные параметры (FOV, вертикальная синхронизация, яркость,
/// динамическое разрешение) этого не делают — их вызывающий сюда не шлёт.
void markCustom(GraphicsSettings& g);

// ---- производные величины: одно правило на игру и на тесты ----

/// Частота экрана, если платформа её не сообщила, Гц.
constexpr f32 REFRESH_DEFAULT_HZ = 60.f;
/// Ниже этого цель автонастройки без синхронизации не опускается (Р15),
/// кадров в секунду.
constexpr f32 VSYNC_OFF_MIN_FPS = 60.f;

/// Как идёт кадр — одно правило для игры, полигона и тестов (Р15).
/// fpsLimit — GraphicsSettings::fpsLimit (0 — без предела): потолок и
/// программного предела, и цели автонастройки, и просьбы к экрану.
struct FramePacing {
    /// Режим показа ждёт экран (FIFO). Без синхронизации — показ без
    /// ожидания (vk::Context::setVsync) и без предела частоты.
    bool vsync = false;
    /// Цель, кадров в секунду: по ней бюджет кадра автонастройки и
    /// динамического разрешения.
    f32  targetFps = 60.f;
    /// Программный предел, кадров в секунду; 0 — без него (с
    /// синхронизацией частоту держит экран, без неё — сколько выйдет).
    u32  capFps = 0;
    /// Какую частоту просить у экрана (ANativeWindow_setFrameRate); 0 —
    /// не просить, решает система.
    f32  hintHz = 0.f;
};
/// Синхронизация включена — частота экрана; выключена — без предела, а
/// цель автонастройки — половина частоты экрана, но не ниже
/// VSYNC_OFF_MIN_FPS (120 Гц — 60, 144 — 72, 240 — 120, 60 — 60).
/// refreshHz — наибольшая частота, какую экран умеет
/// (platform::Window::refreshRate); 0 — неизвестна, считается
/// REFRESH_DEFAULT_HZ.
FramePacing framePacing(bool vsync, f32 refreshHz, u32 fpsLimit = 0);

/// Предел кадров по запасу тепла (PERF-011, ответ автора 5 ноября 2026):
/// `headroom` — platform::Window::thermalHeadroom (1 — сильный
/// троттлинг; меньше нуля — неизвестен), `current` — предел, что стоит
/// сейчас. Близко к перегреву — THERMAL_WARM_FPS, ещё ближе —
/// THERMAL_HOT_FPS (не ниже 30, Р15); остыл — 0, без предела. Снимается
/// предел на THERMAL_COOL_GAP ниже порога, на котором встал: у порога он
/// не дёргается туда-обратно. Баланс не трогается (Р23) — только кадр.
u32 thermalFpsCap(f32 headroom, u32 current);
constexpr f32 THERMAL_WARM = 0.80f;
constexpr f32 THERMAL_HOT = 0.90f;
constexpr f32 THERMAL_COOL_GAP = 0.10f;
constexpr u32 THERMAL_WARM_FPS = 45;
constexpr u32 THERMAL_HOT_FPS = 30;

/// Сказать ли игроку, что графика будет снижена ради частоты экрана
/// (решение автора 12 октября 2026, Р15): синхронизацию только что
/// включили (`before` — без неё, `after` — с ней), цель выше
/// VSYNC_OFF_MIN_FPS — экран чаще 60 Гц, — и автонастройка будет её
/// держать (включена, тяжёлая нагрузка снята). На экране 120 Гц слабый
/// телефон ради 120 кадров отдаёт всю лестницу.
bool vsyncLowersGraphics(const FramePacing& before, const FramePacing& after,
                         const GraphicsSettings& g);

/// Сколько отсчётов MSAA просит сглаживание: 1, 2 или 4.
u32  msaaSamples(AntiAliasing a);
/// Нужен ли промежуточный кадр сцены (внутреннее разрешение, FXAA,
/// динамическое разрешение, MSAA). Без него сцена рисуется прямо в
/// кадр экрана, как раньше.
bool needsSceneTarget(const GraphicsSettings& g);
/// Нижний предел динамического разрешения, %; не выше renderScale.
i32  dynamicResMin(const GraphicsSettings& g);

/// Сколько точечных источников света идёт в шейдер.
u32  lightBudget(LightQuality q);
/// Дальность света светильников в сетке чанков (ROADMAP 3.5.10), блоков
/// от камеры по горизонтали: по «Детализации объектов» — Low — 4 чанка,
/// High и Full — вся дальность прорисовки (MESH_LIGHT_ALL); «Источники
/// света: Off» — 0, света нет. Ширина, на которой он за ней гаснет, —
/// MESH_LIGHT_FADE.
f32  meshLightRange(LightQuality q, ObjectDetail d);
constexpr f32 MESH_LIGHT_LOW  = 4.f * 32.f;   ///< 4 чанка (world::CHUNK_SIZE)
constexpr f32 MESH_LIGHT_ALL  = 1.0e6f;
constexpr f32 MESH_LIGHT_FADE = 32.f;
/// Дальность, дальше которой сущности не рисуются, блоков; 0 — без предела.
f32  entityDrawDistance(EntityDistance e);
/// Каскадов теней и сторона карты одного каскада.
u32  shadowCascades(ShadowQuality q);
u32  shadowMapSize(ShadowQuality q);
/// Дальность теней от камеры, блоков.
f32  shadowDistance(ShadowQuality q);

// ---- текст для settings.cfg и для меню ----

const char* toKey(GraphicsPreset v);
const char* toKey(DynamicResolution v);
const char* toKey(VegetationQuality v);
const char* toKey(SkyQuality v);
const char* toKey(ParticleQuality v);
const char* toKey(AoQuality v);
const char* toKey(LightQuality v);
const char* toKey(ShadowQuality v);
const char* toKey(AntiAliasing v);
const char* toKey(EntityDistance v);
const char* toKey(ObjectDetail v);

/// Разбор значения из файла; неизвестное — false, поле не меняется.
bool fromKey(const char* s, GraphicsPreset& out);
bool fromKey(const char* s, DynamicResolution& out);
bool fromKey(const char* s, VegetationQuality& out);
bool fromKey(const char* s, SkyQuality& out);
bool fromKey(const char* s, ParticleQuality& out);
bool fromKey(const char* s, AoQuality& out);
bool fromKey(const char* s, LightQuality& out);
bool fromKey(const char* s, ShadowQuality& out);
bool fromKey(const char* s, AntiAliasing& out);
bool fromKey(const char* s, EntityDistance& out);
bool fromKey(const char* s, ObjectDetail& out);

} // namespace config
