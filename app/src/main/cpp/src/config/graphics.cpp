/**
 * @file graphics.cpp
 * @brief Настройки графики: параметры, пресеты, ключи settings.cfg.
 */
#include "graphics.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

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

const char* const PRESET_KEYS[]  = { "low", "medium", "high", "maximum", "custom" };
const char* const DYNRES_KEYS[]  = { "off", "balanced", "performance" };
const char* const Q4_KEYS[]      = { "off", "low", "medium", "high" };
const char* const Q3_KEYS[]      = { "low", "medium", "high" };
const char* const OLH_KEYS[]     = { "off", "low", "high" };
const char* const AA_KEYS[]      = { "off", "fxaa", "msaa2", "msaa4" };
const char* const DIST_KEYS[]    = { "short", "normal", "long" };
const char* const DETAIL_KEYS[]  = { "low", "high", "full" };

/// Что ставит каждый уровень. Строки — поля GraphicsSettings, входящие
/// в пресет; личные (FOV, частота, яркость, динамическое разрешение)
/// сюда не входят.
///
/// High — не «всё на максимум»: MSAA 4x, тени High и полная
/// дальность остаются ручным выбором или «Максимумом». High — это то,
/// как игра рисовала до этого раздела, плюс сглаживание и тени
/// среднего уровня, которые стоят на плиточном GPU умеренно.
///
/// Maximum (ROADMAP 3.5.1) снимает упрощения, без которых картинка
/// заметно лучше, а цена по силам только сильному GPU: ступени
/// детальности (Full), обрыв подлеска вдали, грубые растения в карте
/// теней, потолок дальности (до предела устройства по мини-замеру), и
/// включает всё лучшее: MSAA 4x, тени High. Чего не трогает: воду
/// (живая вода — только тяжёлая нагрузка, DECISIONS.md, история 13
/// октября) и радиус жизни мира (симуляция, Р23).
struct LevelValues {
    i32               renderScale;
    i32               viewDistance;
    VegetationQuality vegetation;
    bool              vegetationAnim;
    SkyQuality        sky;
    ParticleQuality   particles;
    AoQuality         ao;
    LightQuality      lights;
    ShadowQuality     shadows;
    AntiAliasing      antiAliasing;
    EntityDistance    entityDistance;
    ObjectDetail      objectDetail;
    bool              floraFar;
    bool              shadowFlora;
};

constexpr LevelValues LEVELS[(u32)QualityLevel::Count] = {
    // Low: всё, что дорого на слабом GPU, выключено или урезано.
    { 70, 4, VegetationQuality::Low, false, SkyQuality::Low,
      ParticleQuality::Low, AoQuality::Low, LightQuality::Low, ShadowQuality::Off,
      AntiAliasing::Off, EntityDistance::Short, ObjectDetail::Low, false, false },
    // Medium
    { 85, 6, VegetationQuality::Medium, true, SkyQuality::Medium,
      ParticleQuality::Medium, AoQuality::High, LightQuality::High, ShadowQuality::Low,
      AntiAliasing::Fxaa, EntityDistance::Normal, ObjectDetail::High, false, false },
    // High
    { 100, 7, VegetationQuality::High, true, SkyQuality::High,
      ParticleQuality::High, AoQuality::High, LightQuality::High, ShadowQuality::Medium,
      AntiAliasing::Msaa2, EntityDistance::Long, ObjectDetail::High, false, false },
    // Maximum: дальность — до предела устройства (levelViewDistance).
    { 100, VIEW_DISTANCE_MAX, VegetationQuality::High, true, SkyQuality::High,
      ParticleQuality::High, AoQuality::High, LightQuality::High, ShadowQuality::High,
      AntiAliasing::Msaa4, EntityDistance::Long, ObjectDetail::Full, true, true },
};

/// Дальность уровня на этом устройстве: не дальше предела ползунка
/// (мини-замер первого запуска) — «Максимум» ставит сам предел.
i32 levelViewDistance(const LevelValues& v, const GraphicsSettings& g) {
    return std::min(v.viewDistance, g.viewDistanceMax());
}

} // namespace

void GraphicsSettings::clamp() {
    preset       = clampEnum(preset);
    dynamicRes   = clampEnum(dynamicRes);
    vegetation   = clampEnum(vegetation);
    sky          = clampEnum(sky);
    particles    = clampEnum(particles);
    ao           = clampEnum(ao);
    lights       = clampEnum(lights);
    shadows      = clampEnum(shadows);
    antiAliasing = clampEnum(antiAliasing);
    entityDistance = clampEnum(entityDistance);
    objectDetail = clampEnum(objectDetail);
    {
        bool known = false;
        for (u32 v : FPS_LIMITS) known = known || v == fpsLimit;
        if (!known) fpsLimit = FPS_LIMIT_DEFAULT;
    }

    // NaN сравнения не проходит и сквозь std::clamp проскакивает как
    // есть — поле с мусором из файла возвращается к умолчанию.
    if (!(fov == fov)) fov = FOV_DEFAULT;
    fov = std::clamp(fov, FOV_MIN, FOV_MAX);
    if (!(brightness == brightness)) brightness = 1.f;
    brightness = std::clamp(brightness, BRIGHTNESS_MIN, BRIGHTNESS_MAX);
    // Детальность — по сетке шага ползунка.
    lodDistance = std::clamp(lodDistance, LOD_DISTANCE_MIN, LOD_DISTANCE_MAX);
    lodDistance = (lodDistance + LOD_DISTANCE_STEP / 2) / LOD_DISTANCE_STEP * LOD_DISTANCE_STEP;
    lodDistance = std::clamp(lodDistance, LOD_DISTANCE_MIN, LOD_DISTANCE_MAX);

    // Внутреннее разрешение — только по сетке шага: 73% ничем не лучше
    // 75%, а сравнивать замеры по разным точкам сетки неудобно.
    renderScale = std::clamp(renderScale, RENDER_SCALE_MIN, RENDER_SCALE_MAX);
    renderScale = (renderScale + RENDER_SCALE_STEP / 2) / RENDER_SCALE_STEP * RENDER_SCALE_STEP;
    renderScale = std::clamp(renderScale, RENDER_SCALE_MIN, RENDER_SCALE_MAX);

    if (viewDistanceLimit != 0)
        viewDistanceLimit = std::clamp(viewDistanceLimit, VIEW_DISTANCE_SAFE, VIEW_DISTANCE_MAX);
    worldMemoryMb = std::max(worldMemoryMb, 0);
    if (viewDistanceFarLimit != 0)
        viewDistanceFarLimit = std::clamp(viewDistanceFarLimit, VIEW_DISTANCE_SAFE, VIEW_DISTANCE_FAR_MAX);
    worldMemoryFarMb = std::max(worldMemoryFarMb, 0);
    viewDistance = std::clamp(viewDistance, VIEW_DISTANCE_MIN, viewDistanceMax());
    tuneDepth    = std::max(tuneDepth, 0);
}

i32 GraphicsSettings::viewDistanceMax() const {
    const i32 base = viewDistanceLimit > 0
                         ? std::clamp(viewDistanceLimit, VIEW_DISTANCE_SAFE, VIEW_DISTANCE_MAX)
                         : VIEW_DISTANCE_SAFE;
    if (farView() && viewDistanceFarLimit > base)
        return std::min(viewDistanceFarLimit, VIEW_DISTANCE_FAR_MAX);
    return base;
}

i32 GraphicsSettings::worldMemoryMbNow() const {
    return farView() ? std::max(worldMemoryMb, worldMemoryFarMb) : worldMemoryMb;
}

bool GraphicsSettings::isValid() const {
    if ((u8)preset >= (u8)GraphicsPreset::Count) return false;
    if ((u8)dynamicRes >= (u8)DynamicResolution::Count) return false;
    if ((u8)vegetation >= (u8)VegetationQuality::Count) return false;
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
    if (lodDistance < LOD_DISTANCE_MIN || lodDistance > LOD_DISTANCE_MAX ||
        lodDistance % LOD_DISTANCE_STEP != 0) return false;
    if (renderScale < RENDER_SCALE_MIN || renderScale > RENDER_SCALE_MAX) return false;
    if (renderScale % RENDER_SCALE_STEP != 0) return false;
    if (viewDistance < VIEW_DISTANCE_MIN || viewDistance > viewDistanceMax()) return false;
    if (viewDistanceLimit != 0 &&
        (viewDistanceLimit < VIEW_DISTANCE_SAFE || viewDistanceLimit > VIEW_DISTANCE_MAX)) return false;
    if (worldMemoryMb < 0) return false;
    if (viewDistanceFarLimit != 0 &&
        (viewDistanceFarLimit < VIEW_DISTANCE_SAFE || viewDistanceFarLimit > VIEW_DISTANCE_FAR_MAX))
        return false;
    if (worldMemoryFarMb < 0) return false;
    if (tuneDepth < 0) return false;
    return true;
}

void applyQualityLevel(GraphicsSettings& g, QualityLevel level) {
    const LevelValues& v = LEVELS[(u32)clampEnum(level)];
    g.renderScale    = v.renderScale;
    g.viewDistance   = levelViewDistance(v, g);
    g.vegetation     = v.vegetation;
    g.vegetationAnim = v.vegetationAnim;
    g.sky            = v.sky;
    g.particles      = v.particles;
    g.ao             = v.ao;
    g.lights         = v.lights;
    g.shadows        = v.shadows;
    g.antiAliasing   = v.antiAliasing;
    g.entityDistance = v.entityDistance;
    g.objectDetail   = v.objectDetail;
    g.floraFar       = v.floraFar;
    g.shadowFlora    = v.shadowFlora;
}

void applyPreset(GraphicsSettings& g) {
    switch (g.preset) {
        case GraphicsPreset::Low:    applyQualityLevel(g, QualityLevel::Low);    break;
        case GraphicsPreset::Medium: applyQualityLevel(g, QualityLevel::Medium); break;
        case GraphicsPreset::High:   applyQualityLevel(g, QualityLevel::High);   break;
        case GraphicsPreset::Maximum: applyQualityLevel(g, QualityLevel::Maximum); break;
        default: break;
    }
}

bool matchesLevel(const GraphicsSettings& g, QualityLevel level) {
    const LevelValues& v = LEVELS[(u32)clampEnum(level)];
    return g.renderScale == v.renderScale && g.viewDistance == levelViewDistance(v, g) &&
           g.vegetation == v.vegetation && g.vegetationAnim == v.vegetationAnim &&
           g.sky == v.sky && g.particles == v.particles &&
           g.ao == v.ao && g.lights == v.lights && g.shadows == v.shadows &&
           g.antiAliasing == v.antiAliasing && g.entityDistance == v.entityDistance &&
           g.objectDetail == v.objectDetail && g.floraFar == v.floraFar &&
           g.shadowFlora == v.shadowFlora;
}

void markCustom(GraphicsSettings& g) { g.preset = GraphicsPreset::Custom; }

// ============================================================
// Автонастройка
// ============================================================

namespace {

/// Лестница целиком, для «Максимума». Для выбранных настроек из неё
/// выпадают ступени, которым нечего снижать: у High первые ступени —
/// те же, что были до «Максимума» (ROADMAP 3.5.1).
constexpr TuneStep LADDER[] = {
    // Сначала — то, что сверх High снял «Максимум»: глаз теряет меньше
    // всего, а цена — заметная (подлесок вдали, полные растения в тенях
    // и вдали), — и шаги «Максимума» и своих настроек до уровня High.
    { TuneKnob::FloraFar,       0 },
    { TuneKnob::ShadowFlora,    0 },
    { TuneKnob::ObjectDetail,   (i32)ObjectDetail::High },
    { TuneKnob::AntiAliasing,   (i32)AntiAliasing::Msaa2 },
    { TuneKnob::Shadows,        (i32)ShadowQuality::Medium },
    // Дальше 12 чанков — добавка «Максимума», дорогая на любом GPU, —
    // тоже здесь, хоть это и дальность: сперва «Максимум» возвращается к
    // High (ответ автора 24 октября 2026, ROADMAP 3.5.1). Свои настройки
    // с дальностью сверх 12 снижают её, как прежде, ступенью
    // «дальность → 10».
    { TuneKnob::ViewDistance,   VIEW_DISTANCE_SAFE, true },
    // Дальше — по заметности: развёртка заметности (render::LadderLook,
    // ROADMAP 3.5.2) снимает каждую ступень в четырёх сценах — день и
    // вечер у деревни, ночь с факелами и дождём, лес, — и ступень стоит
    // раньше другой, если во всех сценах она однозначно менее заметна;
    // где сцены расходятся — прежний порядок (ответ автора 24 октября
    // 2026). Таблица — docs/GRAPHICS_SETTINGS.md, «Проверки».
    { TuneKnob::Particles,      (i32)ParticleQuality::Medium },
    { TuneKnob::Vegetation,     (i32)VegetationQuality::Medium },
    { TuneKnob::Sky,            (i32)SkyQuality::Medium },
    { TuneKnob::Shadows,        (i32)ShadowQuality::Low },
    { TuneKnob::Lights,         (i32)LightQuality::Low },
    { TuneKnob::Particles,      (i32)ParticleQuality::Low },
    // Растительность Low — до разрешения 90% и FXAA: они во всех четырёх
    // сценах однозначно заметнее (замер 30 октября 2026, ответ автора В16
    // на вопросы аудита AA-готовности — порядок по правилу 24 октября).
    { TuneKnob::Vegetation,     (i32)VegetationQuality::Low },
    { TuneKnob::RenderScale,    90 },
    { TuneKnob::AntiAliasing,   (i32)AntiAliasing::Fxaa },
    { TuneKnob::RenderScale,    80 },
    { TuneKnob::Shadows,        (i32)ShadowQuality::Off },
    { TuneKnob::RenderScale,    70 },
    { TuneKnob::VegetationAnim, 0 },
    { TuneKnob::ObjectDetail,   (i32)ObjectDetail::Low },
    { TuneKnob::Sky,            (i32)SkyQuality::Low },
    { TuneKnob::RenderScale,    TUNE_MIN_RENDER_SCALE },
    // Углы — после разрешения 60%: с тех пор как жители рвут растения у
    // колодца (3.4.14, шаг 8), ночная сцена у деревни изменилась, и
    // разрешение 60% во всех четырёх сценах однозначно менее заметно
    // углов (25 октября 2026). И после сглаживания → выкл: ночью у
    // деревни углы стали заметнее (3,36 против 1,62), и сглаживание →
    // выкл во всех четырёх сценах однозначно менее заметно (замер
    // 31 октября 2026; порядок — по правилу 24 октября, как В16).
    { TuneKnob::AntiAliasing,   (i32)AntiAliasing::Off },
    { TuneKnob::Ao,             (i32)AoQuality::Low },
    // В конце — то, что игрок видит в игре, а не вид картинки:
    // существа вдали и дальность прорисовки (ответ автора 24 октября
    // 2026; tuneKnobIsSight).
    { TuneKnob::EntityDistance, (i32)TUNE_MIN_ENTITY_DISTANCE },
    { TuneKnob::ViewDistance,   10 },
    { TuneKnob::ViewDistance,   8 },
    { TuneKnob::ViewDistance,   TUNE_MIN_VIEW_DISTANCE },
    // Ниже этих пределов — существа Short, разрешение 50%, дальность 4 —
    // лестница не идёт (TUNE_MIN_*): нижняя ступень, не дающая 30
    // кадров, — это минимальные требования, а не повод портить игру.
};

i32 knobValue(const GraphicsSettings& g, TuneKnob k) {
    switch (k) {
        case TuneKnob::AntiAliasing:   return (i32)g.antiAliasing;
        case TuneKnob::Shadows:        return (i32)g.shadows;
        case TuneKnob::Particles:      return (i32)g.particles;
        case TuneKnob::RenderScale:    return g.renderScale;
        case TuneKnob::Vegetation:     return (i32)g.vegetation;
        case TuneKnob::Sky:            return (i32)g.sky;
        case TuneKnob::EntityDistance: return (i32)g.entityDistance;
        case TuneKnob::ObjectDetail:   return (i32)g.objectDetail;
        case TuneKnob::Ao:             return (i32)g.ao;
        case TuneKnob::Lights:         return (i32)g.lights;
        case TuneKnob::VegetationAnim: return g.vegetationAnim ? 1 : 0;
        case TuneKnob::ViewDistance:   return g.viewDistance;
        case TuneKnob::FloraFar:       return g.floraFar ? 1 : 0;
        case TuneKnob::ShadowFlora:    return g.shadowFlora ? 1 : 0;
        default:                       return 0;
    }
}

void setKnob(GraphicsSettings& g, TuneKnob k, i32 v) {
    switch (k) {
        case TuneKnob::AntiAliasing:   g.antiAliasing   = (AntiAliasing)v;      break;
        case TuneKnob::Shadows:        g.shadows        = (ShadowQuality)v;     break;
        case TuneKnob::Particles:      g.particles      = (ParticleQuality)v;   break;
        case TuneKnob::RenderScale:    g.renderScale    = v;                    break;
        case TuneKnob::Vegetation:     g.vegetation     = (VegetationQuality)v; break;
        case TuneKnob::Sky:            g.sky            = (SkyQuality)v;        break;
        case TuneKnob::EntityDistance: g.entityDistance = (EntityDistance)v;    break;
        case TuneKnob::ObjectDetail:   g.objectDetail   = (ObjectDetail)v;      break;
        case TuneKnob::Ao:             g.ao             = (AoQuality)v;         break;
        case TuneKnob::Lights:         g.lights         = (LightQuality)v;      break;
        case TuneKnob::VegetationAnim: g.vegetationAnim = v != 0;               break;
        case TuneKnob::ViewDistance:   g.viewDistance   = v;                    break;
        case TuneKnob::FloraFar:       g.floraFar       = v != 0;               break;
        case TuneKnob::ShadowFlora:    g.shadowFlora    = v != 0;               break;
        default: break;
    }
}

} // namespace

std::vector<TuneStep> tuneLadder(const GraphicsSettings& chosen) {
    std::vector<TuneStep> out;
    GraphicsSettings w = chosen;
    for (const TuneStep& s : LADDER) {
        if (s.maximumOnly && chosen.preset != GraphicsPreset::Maximum) continue;
        if (knobValue(w, s.knob) <= s.cap) continue;
        out.push_back(s);
        setKnob(w, s.knob, s.cap);
    }
    return out;
}

GraphicsSettings tuned(const GraphicsSettings& chosen, const std::vector<TuneStep>& ladder,
                       u32 depth) {
    GraphicsSettings g = chosen;
    for (u32 i = 0; i < depth && i < (u32)ladder.size(); ++i)
        setKnob(g, ladder[i].knob, std::min(knobValue(g, ladder[i].knob), ladder[i].cap));
    return g;
}

GraphicsSettings tuned(const GraphicsSettings& chosen, u32 depth) {
    if (depth == 0) return chosen;
    return tuned(chosen, tuneLadder(chosen), depth);
}

bool sameQuality(const GraphicsSettings& a, const GraphicsSettings& b) {
    for (u32 k = 0; k < (u32)TuneKnob::Count; ++k)
        if (knobValue(a, (TuneKnob)k) != knobValue(b, (TuneKnob)k)) return false;
    return true;
}

bool sameLadder(const GraphicsSettings& a, const GraphicsSettings& b) {
    return sameQuality(a, b) &&
           (a.preset == GraphicsPreset::Maximum) == (b.preset == GraphicsPreset::Maximum);
}

bool tuneKnobIsSight(TuneKnob k) {
    return k == TuneKnob::ViewDistance || k == TuneKnob::EntityDistance;
}

const char* tuneKnobName(TuneKnob k) {
    static const char* const NAMES[] = {
        "anti_aliasing", "shadows", "particles", "render_scale", "vegetation", "sky",
        "entity_distance", "object_detail", "ambient_occlusion", "dynamic_lights",
        "vegetation_animation", "view_distance", "flora_far", "shadow_flora",
    };
    static_assert(sizeof(NAMES) / sizeof(NAMES[0]) == (usize)TuneKnob::Count,
                  "имя у каждого параметра лестницы");
    return (usize)k < (usize)TuneKnob::Count ? NAMES[(usize)k] : "?";
}

FramePacing framePacing(bool vsync, f32 refreshHz, u32 fpsLimit) {
    // NaN и мусор от платформы — «неизвестно».
    const bool known = refreshHz > 0.f && refreshHz < 1000.f;
    const f32 screen = known ? refreshHz : REFRESH_DEFAULT_HZ;
    FramePacing p;
    p.vsync = vsync;
    if (vsync) {
        // Кадр держит экран: предела нет, а экран просят о наибольшей
        // частоте — многие телефоны с экраном 90–120 Гц без просьбы
        // отдают приложению 60.
        p.targetFps = screen;
        p.capFps = 0;
        p.hintHz = known ? screen : 0.f;
    } else {
        // Предела нет: кадров столько, сколько выйдет (решение автора
        // 13 октября 2026). Автонастройка держит половину частоты
        // экрана, но не ниже 60; экран просят о наибольшей частоте —
        // иначе лишние кадры он бы и не показал.
        p.targetFps = std::max(screen * 0.5f, VSYNC_OFF_MIN_FPS);
        p.capFps = 0;
        p.hintHz = known ? screen : 0.f;
    }
    // Предел кадров (решение автора 30 октября 2026) — потолок всему:
    // кадров не чаще него, автонастройка не держит больше, а экран
    // просят не чаще — частому экрану незачем показывать 120 Гц при 60
    // кадрах. С синхронизацией на экране не чаще предела он и так держит.
    if (fpsLimit > 0) {
        const f32 cap = (f32)fpsLimit;
        if (!vsync || screen > cap + 0.5f) p.capFps = fpsLimit;
        p.targetFps = std::min(p.targetFps, cap);
        if (p.hintHz > cap) p.hintHz = cap;
    }
    return p;
}

u32 thermalFpsCap(f32 headroom, u32 current) {
    // Неизвестен (NaN, минус) — предела нет.
    if (!(headroom >= 0.f)) return 0;
    u32 want = headroom >= THERMAL_HOT ? THERMAL_HOT_FPS
             : headroom >= THERMAL_WARM ? THERMAL_WARM_FPS : 0;
    if (current == THERMAL_HOT_FPS && want != THERMAL_HOT_FPS &&
        headroom >= THERMAL_HOT - THERMAL_COOL_GAP)
        want = THERMAL_HOT_FPS;
    else if (current != 0 && want == 0 && headroom >= THERMAL_WARM - THERMAL_COOL_GAP)
        want = THERMAL_WARM_FPS;
    return want;
}

bool vsyncLowersGraphics(const FramePacing& before, const FramePacing& after,
                         const GraphicsSettings& g) {
    return after.vsync && !before.vsync && after.targetFps > VSYNC_OFF_MIN_FPS &&
           g.autoTune && !g.heavyLoad;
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

f32 meshLightRange(LightQuality q, ObjectDetail d) {
    if (q == LightQuality::Off) return 0.f;
    return d == ObjectDetail::Low ? MESH_LIGHT_LOW : MESH_LIGHT_ALL;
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
const char* toKey(DynamicResolution v) { return keyOf(v, DYNRES_KEYS); }
const char* toKey(VegetationQuality v) { return keyOf(v, Q4_KEYS); }
const char* toKey(SkyQuality v)        { return keyOf(v, Q3_KEYS); }
const char* toKey(ParticleQuality v)   { return keyOf(v, Q4_KEYS); }
const char* toKey(AoQuality v)         { return keyOf(v, OLH_KEYS); }
const char* toKey(LightQuality v)      { return keyOf(v, OLH_KEYS); }
const char* toKey(ShadowQuality v)     { return keyOf(v, Q4_KEYS); }
const char* toKey(AntiAliasing v)      { return keyOf(v, AA_KEYS); }
const char* toKey(EntityDistance v)    { return keyOf(v, DIST_KEYS); }
const char* toKey(ObjectDetail v)      { return keyOf(v, DETAIL_KEYS); }

bool fromKey(const char* s, GraphicsPreset& o)    { return parse(s, o, PRESET_KEYS); }
bool fromKey(const char* s, DynamicResolution& o) { return parse(s, o, DYNRES_KEYS); }
bool fromKey(const char* s, VegetationQuality& o) { return parse(s, o, Q4_KEYS); }
bool fromKey(const char* s, SkyQuality& o)        { return parse(s, o, Q3_KEYS); }
bool fromKey(const char* s, ParticleQuality& o)   { return parse(s, o, Q4_KEYS); }
bool fromKey(const char* s, AoQuality& o)         { return parse(s, o, OLH_KEYS); }
bool fromKey(const char* s, LightQuality& o)      { return parse(s, o, OLH_KEYS); }
bool fromKey(const char* s, ShadowQuality& o)     { return parse(s, o, Q4_KEYS); }
bool fromKey(const char* s, AntiAliasing& o)      { return parse(s, o, AA_KEYS); }
bool fromKey(const char* s, EntityDistance& o)    { return parse(s, o, DIST_KEYS); }
bool fromKey(const char* s, ObjectDetail& o)      { return parse(s, o, DETAIL_KEYS); }

} // namespace config
