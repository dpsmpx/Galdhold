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

namespace config {

/// Пресет. Low/Medium/High — готовые наборы (graphicsPresetTable).
/// Auto — один из них, выбранный замером (render/auto_quality.h), и
/// выбор этот может меняться, пока игра меряет. Custom — ручной
/// набор: игрок поменял параметр, который входит в пресет.
enum class GraphicsPreset : u8 { Auto = 0, Low, Medium, High, Custom, Count };

/// Уровень, который Auto выбрал бы или выбрал. Совпадает с порядком
/// Low/Medium/High в GraphicsPreset.
enum class QualityLevel : u8 { Low = 0, Medium, High, Count };

enum class FrameRate : u8 {
    Auto = 0,   ///< вертикальная синхронизация, частота экрана по умолчанию
    Fps30, Fps40, Fps45, Fps60, Fps90, Fps120,
    Unlimited,  ///< без синхронизации и без программного ограничения
    Count
};

enum class DynamicResolution : u8 { Off = 0, Balanced, Performance, Count };
enum class VegetationQuality : u8 { Off = 0, Low, Medium, High, Count };
enum class WaterQuality      : u8 { Low = 0, Medium, High, Count };
enum class SkyQuality        : u8 { Low = 0, Medium, High, Count };
enum class ParticleQuality   : u8 { Off = 0, Low, Medium, High, Count };
enum class AoQuality         : u8 { Off = 0, Low, High, Count };
enum class LightQuality      : u8 { Off = 0, Low, High, Count };
enum class ShadowQuality     : u8 { Off = 0, Low, Medium, High, Count };
enum class AntiAliasing      : u8 { Off = 0, Fxaa, Msaa2, Msaa4, Count };
enum class EntityDistance    : u8 { Short = 0, Normal, Long, Count };
enum class ObjectDetail      : u8 { Low = 0, High, Count };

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
/// Яркость — кривая полутонов на выходе c + k·c·(1 − c), k = 2·(b − 1):
/// 1 — как есть. Небольшой
/// диапазон намеренно: чёрное остаётся чёрным, белое белым, цвета
/// материалов не трогаются, двигаются полутона.
constexpr f32 BRIGHTNESS_MIN = 0.80f, BRIGHTNESS_MAX = 1.20f, BRIGHTNESS_STEP = 0.05f;

struct GraphicsSettings {
    GraphicsPreset preset = GraphicsPreset::Auto;

    // ---- личные: пресет их не трогает ----
    f32               fov            = FOV_DEFAULT;       ///< по вертикали, градусы
    FrameRate         frameRate      = FrameRate::Auto;
    f32               brightness     = 1.f;
    DynamicResolution dynamicRes     = DynamicResolution::Off;

    // ---- входят в пресет ----
    //
    // Значения по умолчанию — то, как игра рисовала до появления этого
    // раздела. Старый settings.cfg без ключа graphics_preset читается
    // как Custom с этими значениями, и картинка у такого игрока не
    // меняется.
    i32               renderScale    = 100;               ///< % от экрана, шаг 5
    i32               viewDistance   = 7;                 ///< чанков
    VegetationQuality vegetation     = VegetationQuality::High;
    bool              vegetationAnim = true;
    WaterQuality      water          = WaterQuality::High;
    SkyQuality        sky            = SkyQuality::High;
    ParticleQuality   particles      = ParticleQuality::High;
    AoQuality         ao             = AoQuality::High;
    LightQuality      lights         = LightQuality::High;
    ShadowQuality     shadows        = ShadowQuality::Off;
    AntiAliasing      antiAliasing   = AntiAliasing::Off;
    EntityDistance    entityDistance = EntityDistance::Long;
    ObjectDetail      objectDetail   = ObjectDetail::High;

    /// Уровень, на котором Auto остановился в прошлый раз; -1 — ещё
    /// не мерил. Следующий запуск начинает с него, а не заново.
    i32               autoLevel      = -1;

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

    /// Предел ползунка дальности сейчас.
    i32 viewDistanceMax() const;

    void clamp();
    bool isValid() const;

    /// Уровень, чьи значения сейчас действуют при Auto. Пока замера
    /// не было — Medium: с него и шаг вверх, и шаг вниз короткие.
    QualityLevel autoResolved() const;
};

/// Значения пресета — те поля GraphicsSettings, что в него входят.
void applyQualityLevel(GraphicsSettings& g, QualityLevel level);
/// Применить выбранный пресет (Auto — на уровне autoResolved()).
/// Custom не трогает ничего.
void applyPreset(GraphicsSettings& g);
/// Совпадают ли поля пресета с уровнем level.
bool matchesLevel(const GraphicsSettings& g, QualityLevel level);
/// Игрок поменял параметр пресета руками: набор становится Custom.
/// Личные параметры (FOV, частота кадров, яркость, динамическое
/// разрешение) этого не делают — их вызывающий сюда не шлёт.
void markCustom(GraphicsSettings& g);

// ---- производные величины: одно правило на игру и на тесты ----

/// Ограничение частоты кадров, кадров в секунду; 0 — без
/// программного ограничения (Auto и Unlimited).
u32  frameRateCap(FrameRate f);
/// Нужна ли вертикальная синхронизация (FIFO). Без неё — только Unlimited.
bool frameRateVsync(FrameRate f);
/// Какую частоту просить у экрана (ANativeWindow_setFrameRate); 0 —
/// не просить, решает система.
f32  frameRateHint(FrameRate f);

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
/// Дальность, дальше которой сущности не рисуются, блоков; 0 — без предела.
f32  entityDrawDistance(EntityDistance e);
/// Каскадов теней и сторона карты одного каскада.
u32  shadowCascades(ShadowQuality q);
u32  shadowMapSize(ShadowQuality q);
/// Дальность теней от камеры, блоков.
f32  shadowDistance(ShadowQuality q);

// ---- текст для settings.cfg и для меню ----

const char* toKey(GraphicsPreset v);
const char* toKey(FrameRate v);
const char* toKey(DynamicResolution v);
const char* toKey(VegetationQuality v);
const char* toKey(WaterQuality v);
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
bool fromKey(const char* s, FrameRate& out);
bool fromKey(const char* s, DynamicResolution& out);
bool fromKey(const char* s, VegetationQuality& out);
bool fromKey(const char* s, WaterQuality& out);
bool fromKey(const char* s, SkyQuality& out);
bool fromKey(const char* s, ParticleQuality& out);
bool fromKey(const char* s, AoQuality& out);
bool fromKey(const char* s, LightQuality& out);
bool fromKey(const char* s, ShadowQuality& out);
bool fromKey(const char* s, AntiAliasing& out);
bool fromKey(const char* s, EntityDistance& out);
bool fromKey(const char* s, ObjectDetail& out);

} // namespace config
