/**
 * @file graphics.cpp
 * @brief Настройки графики: параметры, пресеты, ключи settings.cfg.
 */
#include "graphics.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace config {

namespace {

template <typename E>
E clampEnum(E v) {
    return (u8)v < (u8)E::Count ? v : (E)((u8)E::Count - 1);
}

/// Таблица «значение — ключ в файле». Ключи — строчные слова, а не
/// номера: файл правят руками (docs/archive/audits/RENDER_AUDIT.md), и
/// «shadows=medium» читается, а «shadows=2» — нет.
template <typename E, usize N>
const char* keyOf(E v, const char* const (&names)[N]) {
    static_assert(N == (usize)E::Count, "ключей столько же, сколько значений");
    return (usize)v < N ? names[(usize)v] : names[0];
}

template <typename E, usize N>
bool parse(const char* s, E& out, const char* const (&names)[N]) {
    if (!s) return false;
    for (usize i = 0; i < N; ++i)
        if (std::strcmp(s, names[i]) == 0) { out = (E)i; return true; }
    return false;
}

const char* const PRESET_KEYS[]  = { "auto", "low", "medium", "high", "custom" };
const char* const FPS_KEYS[]     = { "auto", "30", "40", "45", "60", "90", "120", "unlimited" };
const char* const DYNRES_KEYS[]  = { "off", "balanced", "performance" };
const char* const Q4_KEYS[]      = { "off", "low", "medium", "high" };
const char* const Q3_KEYS[]      = { "low", "medium", "high" };
const char* const OLH_KEYS[]     = { "off", "low", "high" };
const char* const AA_KEYS[]      = { "off", "fxaa", "msaa2", "msaa4" };
const char* const DIST_KEYS[]    = { "short", "normal", "long" };
const char* const DETAIL_KEYS[]  = { "low", "high" };

/// Что ставит каждый уровень. Строки — поля GraphicsSettings, входящие
/// в пресет; личные (FOV, частота, яркость, динамическое разрешение)
/// сюда не входят.
///
/// High — не «всё на максимум»: MSAA 4x, тени High и полная
/// дальность остаются ручным выбором. High — это то, как игра
/// рисовала до этого раздела, плюс сглаживание и тени среднего
/// уровня, которые стоят на плиточном GPU умеренно.
struct LevelValues {
    i32               renderScale;
    i32               viewDistance;
    VegetationQuality vegetation;
    bool              vegetationAnim;
    WaterQuality      water;
    SkyQuality        sky;
    ParticleQuality   particles;
    AoQuality         ao;
    LightQuality      lights;
    ShadowQuality     shadows;
    AntiAliasing      antiAliasing;
    EntityDistance    entityDistance;
    ObjectDetail      objectDetail;
};

constexpr LevelValues LEVELS[(u32)QualityLevel::Count] = {
    // Low: всё, что дорого на слабом GPU, выключено или урезано.
    { 70, 4, VegetationQuality::Low, false, WaterQuality::Low, SkyQuality::Low,
      ParticleQuality::Low, AoQuality::Low, LightQuality::Low, ShadowQuality::Off,
      AntiAliasing::Off, EntityDistance::Short, ObjectDetail::Low },
    // Medium
    { 85, 6, VegetationQuality::Medium, true, WaterQuality::Medium, SkyQuality::Medium,
      ParticleQuality::Medium, AoQuality::High, LightQuality::High, ShadowQuality::Low,
      AntiAliasing::Fxaa, EntityDistance::Normal, ObjectDetail::High },
    // High
    { 100, 7, VegetationQuality::High, true, WaterQuality::High, SkyQuality::High,
      ParticleQuality::High, AoQuality::High, LightQuality::High, ShadowQuality::Medium,
      AntiAliasing::Msaa2, EntityDistance::Long, ObjectDetail::High },
};

} // namespace

void GraphicsSettings::clamp() {
    preset       = clampEnum(preset);
    frameRate    = clampEnum(frameRate);
    dynamicRes   = clampEnum(dynamicRes);
    vegetation   = clampEnum(vegetation);
    water        = clampEnum(water);
    sky          = clampEnum(sky);
    particles    = clampEnum(particles);
    ao           = clampEnum(ao);
    lights       = clampEnum(lights);
    shadows      = clampEnum(shadows);
    antiAliasing = clampEnum(antiAliasing);
    entityDistance = clampEnum(entityDistance);
    objectDetail = clampEnum(objectDetail);

    // NaN сравнения не проходит и сквозь std::clamp проскакивает как
    // есть — поле с мусором из файла возвращается к умолчанию.
    if (!(fov == fov)) fov = FOV_DEFAULT;
    fov = std::clamp(fov, FOV_MIN, FOV_MAX);
    if (!(brightness == brightness)) brightness = 1.f;
    brightness = std::clamp(brightness, BRIGHTNESS_MIN, BRIGHTNESS_MAX);

    // Внутреннее разрешение — только по сетке шага: 73% ничем не лучше
    // 75%, а сравнивать замеры по разным точкам сетки неудобно.
    renderScale = std::clamp(renderScale, RENDER_SCALE_MIN, RENDER_SCALE_MAX);
    renderScale = (renderScale + RENDER_SCALE_STEP / 2) / RENDER_SCALE_STEP * RENDER_SCALE_STEP;
    renderScale = std::clamp(renderScale, RENDER_SCALE_MIN, RENDER_SCALE_MAX);

    if (viewDistanceLimit != 0)
        viewDistanceLimit = std::clamp(viewDistanceLimit, VIEW_DISTANCE_SAFE, VIEW_DISTANCE_MAX);
    worldMemoryMb = std::max(worldMemoryMb, 0);
    viewDistance = std::clamp(viewDistance, VIEW_DISTANCE_MIN, viewDistanceMax());
    autoLevel    = std::clamp(autoLevel, -1, (i32)QualityLevel::Count - 1);
}

i32 GraphicsSettings::viewDistanceMax() const {
    return viewDistanceLimit > 0 ? std::clamp(viewDistanceLimit, VIEW_DISTANCE_SAFE, VIEW_DISTANCE_MAX)
                                 : VIEW_DISTANCE_SAFE;
}

bool GraphicsSettings::isValid() const {
    if ((u8)preset >= (u8)GraphicsPreset::Count) return false;
    if ((u8)frameRate >= (u8)FrameRate::Count) return false;
    if ((u8)dynamicRes >= (u8)DynamicResolution::Count) return false;
    if ((u8)vegetation >= (u8)VegetationQuality::Count) return false;
    if ((u8)water >= (u8)WaterQuality::Count) return false;
    if ((u8)sky >= (u8)SkyQuality::Count) return false;
    if ((u8)particles >= (u8)ParticleQuality::Count) return false;
    if ((u8)ao >= (u8)AoQuality::Count) return false;
    if ((u8)lights >= (u8)LightQuality::Count) return false;
    if ((u8)shadows >= (u8)ShadowQuality::Count) return false;
    if ((u8)antiAliasing >= (u8)AntiAliasing::Count) return false;
    if ((u8)entityDistance >= (u8)EntityDistance::Count) return false;
    if ((u8)objectDetail >= (u8)ObjectDetail::Count) return false;
    if (!(fov >= FOV_MIN && fov <= FOV_MAX)) return false;
    if (!(brightness >= BRIGHTNESS_MIN && brightness <= BRIGHTNESS_MAX)) return false;
    if (renderScale < RENDER_SCALE_MIN || renderScale > RENDER_SCALE_MAX) return false;
    if (renderScale % RENDER_SCALE_STEP != 0) return false;
    if (viewDistance < VIEW_DISTANCE_MIN || viewDistance > viewDistanceMax()) return false;
    if (viewDistanceLimit != 0 &&
        (viewDistanceLimit < VIEW_DISTANCE_SAFE || viewDistanceLimit > VIEW_DISTANCE_MAX)) return false;
    if (worldMemoryMb < 0) return false;
    if (autoLevel < -1 || autoLevel >= (i32)QualityLevel::Count) return false;
    return true;
}

QualityLevel GraphicsSettings::autoResolved() const {
    return autoLevel < 0 ? QualityLevel::Medium : (QualityLevel)autoLevel;
}

void applyQualityLevel(GraphicsSettings& g, QualityLevel level) {
    const LevelValues& v = LEVELS[(u32)clampEnum(level)];
    g.renderScale    = v.renderScale;
    g.viewDistance   = v.viewDistance;
    g.vegetation     = v.vegetation;
    g.vegetationAnim = v.vegetationAnim;
    g.water          = v.water;
    g.sky            = v.sky;
    g.particles      = v.particles;
    g.ao             = v.ao;
    g.lights         = v.lights;
    g.shadows        = v.shadows;
    g.antiAliasing   = v.antiAliasing;
    g.entityDistance = v.entityDistance;
    g.objectDetail   = v.objectDetail;
}

void applyPreset(GraphicsSettings& g) {
    switch (g.preset) {
        case GraphicsPreset::Low:    applyQualityLevel(g, QualityLevel::Low);    break;
        case GraphicsPreset::Medium: applyQualityLevel(g, QualityLevel::Medium); break;
        case GraphicsPreset::High:   applyQualityLevel(g, QualityLevel::High);   break;
        case GraphicsPreset::Auto:   applyQualityLevel(g, g.autoResolved());     break;
        default: break;
    }
}

bool matchesLevel(const GraphicsSettings& g, QualityLevel level) {
    const LevelValues& v = LEVELS[(u32)clampEnum(level)];
    return g.renderScale == v.renderScale && g.viewDistance == v.viewDistance &&
           g.vegetation == v.vegetation && g.vegetationAnim == v.vegetationAnim &&
           g.water == v.water && g.sky == v.sky && g.particles == v.particles &&
           g.ao == v.ao && g.lights == v.lights && g.shadows == v.shadows &&
           g.antiAliasing == v.antiAliasing && g.entityDistance == v.entityDistance &&
           g.objectDetail == v.objectDetail;
}

void markCustom(GraphicsSettings& g) { g.preset = GraphicsPreset::Custom; }

u32 frameRateCap(FrameRate f) {
    switch (f) {
        case FrameRate::Fps30:  return 30;
        case FrameRate::Fps40:  return 40;
        case FrameRate::Fps45:  return 45;
        case FrameRate::Fps60:  return 60;
        case FrameRate::Fps90:  return 90;
        case FrameRate::Fps120: return 120;
        default:                return 0;
    }
}

bool frameRateVsync(FrameRate f) { return f != FrameRate::Unlimited; }

f32 frameRateHint(FrameRate f) {
    // Экран на 120 Гц по умолчанию отдаёт приложению 60: без просьбы
    // 90 и 120 кадров не будет, как ни снимай ограничение у себя.
    // Меньшие пределы экрану не заказываются — их держит программное
    // ограничение, а экран остаётся на своей частоте.
    switch (f) {
        case FrameRate::Fps90:     return 90.f;
        case FrameRate::Fps120:    return 120.f;
        case FrameRate::Unlimited: return 120.f;
        default:                   return 0.f;
    }
}

u32 msaaSamples(AntiAliasing a) {
    switch (a) {
        case AntiAliasing::Msaa2: return 2;
        case AntiAliasing::Msaa4: return 4;
        default:                  return 1;
    }
}

bool needsSceneTarget(const GraphicsSettings& g) {
    return g.renderScale < 100 || g.antiAliasing != AntiAliasing::Off ||
           g.dynamicRes != DynamicResolution::Off;
}

i32 dynamicResMin(const GraphicsSettings& g) {
    const i32 floor = g.dynamicRes == DynamicResolution::Performance ? 50
                    : g.dynamicRes == DynamicResolution::Balanced    ? 70
                    : g.renderScale;
    return std::min(floor, g.renderScale);
}

u32 lightBudget(LightQuality q) {
    switch (q) {
        case LightQuality::Off: return 0;
        case LightQuality::Low: return 3;
        default:                return 8;   // MAX_GPU_LIGHTS
    }
}

f32 entityDrawDistance(EntityDistance e) {
    switch (e) {
        case EntityDistance::Short:  return 32.f;
        case EntityDistance::Normal: return 64.f;
        default:                     return 0.f;
    }
}

u32 shadowCascades(ShadowQuality q) {
    switch (q) {
        case ShadowQuality::Low:    return 1;
        case ShadowQuality::Medium: return 2;
        case ShadowQuality::High:   return 3;
        default:                    return 0;
    }
}

u32 shadowMapSize(ShadowQuality q) {
    switch (q) {
        case ShadowQuality::Low:    return 512;
        case ShadowQuality::Medium: return 1024;
        case ShadowQuality::High:   return 2048;
        default:                    return 0;
    }
}

f32 shadowDistance(ShadowQuality q) {
    switch (q) {
        case ShadowQuality::Low:    return 40.f;
        case ShadowQuality::Medium: return 64.f;
        case ShadowQuality::High:   return 96.f;
        default:                    return 0.f;
    }
}

const char* toKey(GraphicsPreset v)    { return keyOf(v, PRESET_KEYS); }
const char* toKey(FrameRate v)         { return keyOf(v, FPS_KEYS); }
const char* toKey(DynamicResolution v) { return keyOf(v, DYNRES_KEYS); }
const char* toKey(VegetationQuality v) { return keyOf(v, Q4_KEYS); }
const char* toKey(WaterQuality v)      { return keyOf(v, Q3_KEYS); }
const char* toKey(SkyQuality v)        { return keyOf(v, Q3_KEYS); }
const char* toKey(ParticleQuality v)   { return keyOf(v, Q4_KEYS); }
const char* toKey(AoQuality v)         { return keyOf(v, OLH_KEYS); }
const char* toKey(LightQuality v)      { return keyOf(v, OLH_KEYS); }
const char* toKey(ShadowQuality v)     { return keyOf(v, Q4_KEYS); }
const char* toKey(AntiAliasing v)      { return keyOf(v, AA_KEYS); }
const char* toKey(EntityDistance v)    { return keyOf(v, DIST_KEYS); }
const char* toKey(ObjectDetail v)      { return keyOf(v, DETAIL_KEYS); }

bool fromKey(const char* s, GraphicsPreset& o)    { return parse(s, o, PRESET_KEYS); }
bool fromKey(const char* s, FrameRate& o)         { return parse(s, o, FPS_KEYS); }
bool fromKey(const char* s, DynamicResolution& o) { return parse(s, o, DYNRES_KEYS); }
bool fromKey(const char* s, VegetationQuality& o) { return parse(s, o, Q4_KEYS); }
bool fromKey(const char* s, WaterQuality& o)      { return parse(s, o, Q3_KEYS); }
bool fromKey(const char* s, SkyQuality& o)        { return parse(s, o, Q3_KEYS); }
bool fromKey(const char* s, ParticleQuality& o)   { return parse(s, o, Q4_KEYS); }
bool fromKey(const char* s, AoQuality& o)         { return parse(s, o, OLH_KEYS); }
bool fromKey(const char* s, LightQuality& o)      { return parse(s, o, OLH_KEYS); }
bool fromKey(const char* s, ShadowQuality& o)     { return parse(s, o, Q4_KEYS); }
bool fromKey(const char* s, AntiAliasing& o)      { return parse(s, o, AA_KEYS); }
bool fromKey(const char* s, EntityDistance& o)    { return parse(s, o, DIST_KEYS); }
bool fromKey(const char* s, ObjectDetail& o)      { return parse(s, o, DETAIL_KEYS); }

} // namespace config
