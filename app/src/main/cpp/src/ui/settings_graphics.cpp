/**
 * @file settings_graphics.cpp
 * @brief Интерфейс: вкладка «Графика» — группы настроек и их раскладка.
 *
 * Отдельно от ui_system_settings.cpp: у вкладки своя раскладка (группы
 * с заголовками, колонки по группам), и в общем файле она терялась бы
 * среди ввода и звука.
 */
#include "ui_system.h"
#include "slider.h"
#include "../config/settings.h"
#include "../config/localization.h"
#include "../world/chunk.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace ui {

namespace cfg = config;
using cfg::StrKey;
using cfg::T;

namespace {

struct GfxGroup { StrKey title; GfxRow first, last; };

/// Группы в порядке чтения. Первая — то, что меняют чаще всего.
constexpr GfxGroup GROUPS[] = {
    { StrKey::Gfx_GroupGeneral,  GfxRow::Preset,       GfxRow::DynamicRes },
    { StrKey::Gfx_GroupWorld,    GfxRow::Vegetation,   GfxRow::Particles },
    { StrKey::Gfx_GroupLighting, GfxRow::Ao,           GfxRow::ShadowFlora },
    { StrKey::Gfx_GroupImage,    GfxRow::AntiAliasing, GfxRow::LodDistance },
    // Последней: крайние настройки — не то, что меняют часто.
    { StrKey::Gfx_GroupHeavy,    GfxRow::HeavyLoad,    GfxRow::HeavyVoice },
};
constexpr u32 GROUP_COUNT = sizeof(GROUPS) / sizeof(GROUPS[0]);
static_assert(GROUP_COUNT == GFX_GROUPS, "группы и место под их заголовки — одно число");

u32 groupRows(const GfxGroup& g) { return (u32)g.last - (u32)g.first + 1u; }

} // namespace

u32 graphicsGroupCount() { return GROUP_COUNT; }

GfxCost gfxRowCost(GfxRow row) {
    // Оценка — по замеру лестницы на lavapipe и уровней на телефоне
    // (docs/GRAPHICS_SETTINGS.md, «Проверки»): больше всего
    // снимают сглаживание, тени, разрешение сцены; дальность умножает
    // всё, что рисуется. Уточняется развёрткой лестницы на устройствах
    // (TODO.md, К5).
    switch (row) {
        case GfxRow::RenderScale:  case GfxRow::ViewDistance:
        case GfxRow::Shadows:      case GfxRow::AntiAliasing:
        case GfxRow::HeavyFarView:
            return GfxCost::High;
        case GfxRow::Vegetation:   case GfxRow::FloraFar:
        case GfxRow::Particles:    case GfxRow::Ao:
        case GfxRow::Lights:       case GfxRow::ShadowFlora:
        case GfxRow::EntityDistance: case GfxRow::ObjectDetail:
        case GfxRow::LodDistance:  case GfxRow::HeavyFullDetail:
        case GfxRow::HeavyLiveWater: case GfxRow::HeavyWideWorld:
            return GfxCost::Noticeable;
        case GfxRow::Fov:          case GfxRow::VegetationAnim:
        case GfxRow::Sky:
            return GfxCost::Low;
        default:
            return GfxCost::None;
    }
}

UiColor gfxCostColor(GfxCost k) {
    return k == GfxCost::High       ? theme::PerfCritical
         : k == GfxCost::Noticeable ? theme::PerfBad
                                    : theme::PerfExcellent;
}

bool gfxRowShown(GfxRow row, const cfg::GraphicsSettings& g) {
    // Строки под кнопкой тяжёлой нагрузки появляются, только когда она
    // включена (ROADMAP «Тяжёлая нагрузка», шаг 3).
    return (u32)row <= (u32)GfxRow::HeavyLoad || (u32)row >= (u32)GfxRow::Count || g.heavyLoad;
}

GraphicsTabLayout UiSystem::graphicsTabLayout() const {
    return graphicsTabLayoutFor(settingsLayout());
}

GraphicsTabLayout graphicsTabLayoutFor(const SettingsLayout& L) {
    GraphicsTabLayout G;
    G.headerH = std::round(L.rowH * 0.55f);
    const f32 innerW = L.panel.w - L.pad * 2.f;
    const u32 cols = std::max(1u, (u32)((innerW + L.colGap + 0.5f) / (L.colW + L.colGap)));
    // Плашка оценки — над группами и шириной с их колонки, строки
    // листаются под ней (поручение автора 2 октября 2026, ROADMAP
    // «Настройки графики»). На мониторе колонок меньше, чем места, и
    // плашка во всю панель висела бы пустой полосой.
    {
        const u32 used = std::min(cols, GROUP_COUNT);
        const f32 w = std::min(L.view.w, (f32)used * L.colW + (f32)(used - 1) * L.colGap);
        const f32 scoreH = std::round(L.rowH * 0.75f);
        const f32 legendH = std::round(L.rowH * 0.5f);
        G.score  = { L.view.x, L.view.y, w, scoreH };
        G.legend = { L.view.x, L.view.y + scoreH + L.rowGap, w, legendH };
        G.fixedH = scoreH + L.rowGap + legendH + L.rowGap;
        G.view   = { L.view.x, L.view.y + G.fixedH, L.view.w, std::max(0.f, L.view.h - G.fixedH) };
    }

    // Колонки делятся по полному составу строк: включённая тяжёлая
    // нагрузка удлиняет свою группу, но соседние группы с места не
    // сдвигает — кнопка под пальцем не уезжает.
    const cfg::GraphicsSettings& gs = cfg::settingsConst().graphics;
    auto groupH = [&](u32 g) {
        return G.headerH + L.rowGap + (f32)groupRows(GROUPS[g]) * (L.rowH + L.rowGap);
    };
    // Группы — подряд по колонкам, не разрываясь: делим список на
    // cols отрезков так, чтобы самая высокая колонка была ниже всех
    // прочих вариантов. Групп четыре — перебор дешевле любой хитрости.
    u32 bestSplit[GROUP_COUNT] = {};   // номер колонки каждой группы
    f32 bestH = 1e30f;
    const u32 useCols = std::min(cols, GROUP_COUNT);
    u32 split[GROUP_COUNT] = {};
    // Разбиение — неубывающая последовательность номеров колонок с
    // шагом не больше 1, от 0 и до useCols - 1.
    auto search = [&](auto&& self, u32 g, u32 col) -> void {
        if (g == GROUP_COUNT) {
            if (col + 1 != useCols) return;
            f32 h[GROUP_COUNT] = {};
            f32 worst = 0.f;
            for (u32 k = 0; k < GROUP_COUNT; ++k) {
                h[split[k]] += groupH(k);
                worst = std::max(worst, h[split[k]]);
            }
            if (worst < bestH - 0.01f) {
                bestH = worst;
                std::copy(split, split + GROUP_COUNT, bestSplit);
            }
            return;
        }
        split[g] = col;
        self(self, g + 1, col);
        if (g > 0 && col + 1 < useCols) {
            split[g] = col + 1;
            self(self, g + 1, col + 1);
        }
    };
    search(search, 0, 0);

    G.pip    = std::max(2.f, std::round(L.pad * (5.f / 16.f)));
    G.pipGap = std::max(1.f, std::round(G.pip * 0.4f));
    f32 colY[GROUP_COUNT] = {};
    const f32 top = G.view.y - L.scroll;
    for (u32 g = 0; g < GROUP_COUNT; ++g) {
        const u32 c = bestSplit[g];
        const f32 x = L.panel.x + L.pad + (f32)c * (L.colW + L.colGap);
        f32 y = top + colY[c];
        G.headers[g] = { x, y, L.colW, G.headerH };
        y += G.headerH + L.rowGap;
        for (u32 r = (u32)GROUPS[g].first; r <= (u32)GROUPS[g].last; ++r) {
            if (!gfxRowShown((GfxRow)r, gs)) { G.rows[r] = {}; G.cost[r] = {}; continue; }
            G.rows[r] = { x, y, L.colW, L.rowH };
            // Квадратики цены — в отступе слева от строки (отступ панели
            // и промежуток колонок — по 16 точек): 5 точек, в 3 от своей
            // строки, и до соседней колонки остаётся 8 — видно, чьи они.
            // Сколько ступеней цены, столько и квадратиков — столбиком
            // по середине строки.
            if (const u32 n = (u32)gfxRowCost((GfxRow)r); n > 0) {
                const f32 h = (f32)n * G.pip + (f32)(n - 1) * G.pipGap;
                const f32 gap = std::max(1.f, std::round(L.pad * (3.f / 16.f)));
                G.cost[r] = { x - gap - G.pip, std::round(y + (L.rowH - h) * 0.5f), G.pip, h };
            } else {
                G.cost[r] = {};
            }
            y += L.rowH + L.rowGap;
        }
        colY[c] = y - top;
        G.contentH = std::max(G.contentH, colY[c] - L.rowGap);
    }
    return G;
}

Rect UiSystem::graphicsRowRect(u32 row) const {
    const GraphicsTabLayout G = graphicsTabLayout();
    return row < (u32)GfxRow::Count ? G.rows[row] : Rect{};
}

void UiSystem::drawGraphicsTab(std::vector<Rect>& sliderRows) {
    auto& g = cfg::settings().graphics;
    const GraphicsTabLayout G = graphicsTabLayout();
    // Видна ли строка — по окну под плашкой: строка, уехавшая под
    // плашку, не ловит касаний, предназначенных плашке.
    auto shown = [&G](const Rect& r) {
        return r.w > 0.f && r.y < G.view.y + G.view.h && r.y + r.h > G.view.y;
    };

    // Заголовки групп — мелким вторичным текстом: они делят список, а
    // не спорят с ним за внимание.
    for (u32 i = 0; i < GROUP_COUNT; ++i) {
        const Rect& r = G.headers[i];
        if (!shown(r)) continue;
        const char* t = T(GROUPS[i].title);
        const f32 s = ui_.fitScale(t, r.w, theme::TEXT_LABEL);
        ui_.text(t, r.x, r.y + (r.h - ui_.textHeight(s)) * 0.5f, s, theme::TextSecondary);
        const f32 lineY = std::round(r.y + r.h - layout_.dp(theme::STROKE_DP));
        ui_.rect(r.x, lineY, r.w, std::max(1.f, std::round(layout_.dp(theme::STROKE_DP))),
                 theme::Stroke);
    }

    // Квадратики цены (ROADMAP 3.5.1) — у видимых строк, цветами общей
    // оценки производительности: зелёный, оранжевый, красный; и числом
    // — один, два, три (Н5).
    for (u32 r = 0; r < (u32)GfxRow::Count; ++r) {
        const Rect& c = G.cost[r];
        if (c.w <= 0.f || !shown(G.rows[r])) continue;
        const GfxCost k = gfxRowCost((GfxRow)r);
        for (u32 i = 0; i < (u32)k; ++i)
            ui_.rect(c.x, c.y + (f32)i * (G.pip + G.pipGap), G.pip, G.pip, gfxCostColor(k));
    }

    // Параметр пресета поменяли руками — набор становится своим.
    auto custom = [this]() {
        cfg::markCustom(cfg::settings().graphics);
        notifySettingsChanged();
    };
    auto personal = [this]() { notifySettingsChanged(); };

    // Выбор из списка: тап — следующее значение по кругу.
    auto cycle = [&](GfxRow row, StrKey label, const char* const* names, u32 count,
                     u32 cur, auto&& apply) {
        const Rect r = G.rows[(u32)row];
        if (!shown(r)) return;
        const int idx = ui_.pushInteractiveRect(r, [apply, cur, count]() {
            apply((cur + 1) % count);
        });
        // Влево-вправо — к соседнему значению (К5, W6).
        ui_.setAdjust(idx, [apply, cur, count](int dir) {
            apply((cur + count + (u32)(dir < 0 ? count - 1 : 1)) % count);
        });
        cycleWidget(ui_, r, idx, T(label), names, count, &cur);
    };
    auto slider = [&](GfxRow row, StrKey label, f32 value, f32 lo, f32 hi, f32 step,
                      SliderUnit unit, f32 base, auto&& apply) {
        const Rect r = G.rows[(u32)row];
        if (!shown(r)) return;
        sliderRows.push_back(r);
        f32 v = value;
        sliderWidget(ui_, r, &v, lo, hi, T(label), step,
                     [apply](float nv) { apply(nv); }, unit, base);
    };

    const char* offLowMedHigh[4] = { T(StrKey::Gfx_Off), T(StrKey::Gfx_Low),
                                     T(StrKey::Gfx_Medium), T(StrKey::Gfx_High) };
    const char* lowMedHigh[3] = { T(StrKey::Gfx_Low), T(StrKey::Gfx_Medium),
                                  T(StrKey::Gfx_High) };
    const char* offLowHigh[3] = { T(StrKey::Gfx_Off), T(StrKey::Gfx_Low),
                                  T(StrKey::Gfx_High) };

    // ---- Основное ----
    {
        // Custom в круг не входит: его не выбирают, в него попадают,
        // поменяв параметр руками. Показывается он пятым значением.
        const char* names[5] = { T(StrKey::Gfx_Low), T(StrKey::Gfx_Medium),
                                 T(StrKey::Gfx_High), T(StrKey::Gfx_Maximum),
                                 T(StrKey::Gfx_Custom) };
        const Rect r = G.rows[(u32)GfxRow::Preset];
        if (shown(r)) {
            const u32 cur = (u32)g.preset;
            // «Максимум» — только через предупреждение (ROADMAP 3.5.1):
            // «Отмена» оставляет прежний пресет.
            auto choose = [this](u32 next) {
                auto set = [this, next]() {
                    auto& gg = cfg::settings().graphics;
                    gg.preset = (cfg::GraphicsPreset)next;
                    cfg::applyPreset(gg);
                    notifySettingsChanged();
                };
                if (next == (u32)cfg::GraphicsPreset::Maximum)
                    askConfirm(T(StrKey::Gfx_MaxConfirm), T(StrKey::Apply), set);
                else
                    set();
            };
            constexpr u32 N = (u32)cfg::GraphicsPreset::Maximum + 1u;
            const int idx = ui_.pushInteractiveRect(r, [choose, cur]() {
                choose(cur + 1u >= N ? 0u : cur + 1u);
            });
            // Влево-вправо — по выбираемым (Custom мимо), К5, W6.
            ui_.setAdjust(idx, [choose, cur](int dir) {
                const u32 from = cur < N ? cur : 0u;
                choose((from + N + (dir < 0 ? N - 1u : 1u)) % N);
            });
            cycleWidget(ui_, r, idx, T(StrKey::Gfx_Preset), names, 5, &cur);
        }
    }
    // Автонастройка — личная: пресет её не трогает, Custom не делает.
    {
        const Rect r = G.rows[(u32)GfxRow::AutoTune];
        if (shown(r)) {
            const int idx = ui_.pushInteractiveRect(r, [personal]() {
                auto& gg = cfg::settings().graphics;
                gg.autoTune = !gg.autoTune;
                personal();
            });
            toggleWidget(ui_, r, idx, &g.autoTune, T(StrKey::Gfx_AutoTune));
        }
    }
    slider(GfxRow::Fov, StrKey::Gfx_Fov, g.fov, cfg::FOV_MIN, cfg::FOV_MAX, 1.f,
           SliderUnit::Degrees, 1.f, [personal](float v) { cfg::settings().graphics.fov = std::round(v); personal(); });
    slider(GfxRow::RenderScale, StrKey::Gfx_RenderScale, (f32)g.renderScale,
           (f32)cfg::RENDER_SCALE_MIN, (f32)cfg::RENDER_SCALE_MAX, (f32)cfg::RENDER_SCALE_STEP,
           SliderUnit::PercentInt, 1.f, [custom](float v) {
               auto& gg = cfg::settings().graphics;
               const i32 nv = (i32)std::lround(v);
               if (nv == gg.renderScale) return;
               gg.renderScale = nv;
               custom();
           });
    // Предел — по мини-замеру первого запуска: сколько держат память
    // и подгрузка этого устройства, а при «Дальше предела» — одна память
    // (GraphicsSettings::viewDistanceMax).
    slider(GfxRow::ViewDistance, StrKey::Settings_ViewDistance, (f32)g.viewDistance,
           (f32)cfg::VIEW_DISTANCE_MIN, (f32)g.viewDistanceMax(), 1.f,
           // Чанками игрок не мерит: дальность — в метрах (блок — метр).
           SliderUnit::Meters, (f32)world::CHUNK_SIZE, [custom](float v) {
               auto& gg = cfg::settings().graphics;
               const i32 nv = (i32)std::lround(v);
               if (nv == gg.viewDistance) return;
               gg.viewDistance = nv;
               custom();
           });
    // Вертикальная синхронизация — личная, как и автонастройка. Выбора
    // частоты нет (Р15): цель кадра — от неё и от частоты экрана.
    {
        const Rect r = G.rows[(u32)GfxRow::Vsync];
        if (shown(r)) {
            const int idx = ui_.pushInteractiveRect(r, [personal]() {
                auto& gg = cfg::settings().graphics;
                gg.vsync = !gg.vsync;
                personal();
            });
            toggleWidget(ui_, r, idx, &g.vsync, T(StrKey::Gfx_Vsync));
        }
    }
    // Предел кадров — личный: потолок частоты, а не выбор частоты
    // (решение автора 30 октября 2026, Р15); на телефоне по умолчанию 60.
    {
        const char* names[cfg::FPS_LIMIT_COUNT] = { T(StrKey::Gfx_NoLimit), "30", "60" };
        static_assert(cfg::FPS_LIMIT_COUNT == 3, "подпись у каждого предела");
        u32 cur = 0;
        for (u32 i = 0; i < cfg::FPS_LIMIT_COUNT; ++i)
            if (cfg::FPS_LIMITS[i] == g.fpsLimit) cur = i;
        cycle(GfxRow::FpsLimit, StrKey::Gfx_FpsLimit, names, cfg::FPS_LIMIT_COUNT, cur,
              [personal](u32 v) { cfg::settings().graphics.fpsLimit = cfg::FPS_LIMITS[v]; personal(); });
    }
    // Яркость — в процентах: «105» понятнее, чем «1.05».
    slider(GfxRow::Brightness, StrKey::Gfx_Brightness, std::round(g.brightness * 100.f),
           cfg::BRIGHTNESS_MIN * 100.f, cfg::BRIGHTNESS_MAX * 100.f, cfg::BRIGHTNESS_STEP * 100.f,
           SliderUnit::PercentInt, 1.f, [personal](float v) { cfg::settings().graphics.brightness = v / 100.f; personal(); });
    {
        const char* names[3] = { T(StrKey::Gfx_Off), T(StrKey::Gfx_Balanced),
                                 T(StrKey::Gfx_Performance) };
        cycle(GfxRow::DynamicRes, StrKey::Gfx_DynamicRes, names, 3, (u32)g.dynamicRes,
              [personal](u32 v) {
                  cfg::settings().graphics.dynamicRes = (cfg::DynamicResolution)v; personal(); });
    }

    // ---- Мир ----
    cycle(GfxRow::Vegetation, StrKey::Gfx_Vegetation, offLowMedHigh, 4, (u32)g.vegetation,
          [custom](u32 v) { cfg::settings().graphics.vegetation = (cfg::VegetationQuality)v; custom(); });
    {
        const Rect r = G.rows[(u32)GfxRow::VegetationAnim];
        if (shown(r)) {
            const int idx = ui_.pushInteractiveRect(r, [custom]() {
                auto& gg = cfg::settings().graphics;
                gg.vegetationAnim = !gg.vegetationAnim;
                custom();
            });
            toggleWidget(ui_, r, idx, &g.vegetationAnim, T(StrKey::Gfx_VegetationAnim));
        }
    }
    // Подлесок и мелочь дальше обычного края — упрощение, которое снимает
    // «Максимум» (ROADMAP 3.5.1); пункт свой, как у всего, что он ставит.
    {
        const Rect r = G.rows[(u32)GfxRow::FloraFar];
        if (shown(r)) {
            const int idx = ui_.pushInteractiveRect(r, [custom]() {
                auto& gg = cfg::settings().graphics;
                gg.floraFar = !gg.floraFar;
                custom();
            });
            toggleWidget(ui_, r, idx, &g.floraFar, T(StrKey::Gfx_FloraFar));
        }
    }
    cycle(GfxRow::Sky, StrKey::Gfx_Sky, lowMedHigh, 3, (u32)g.sky,
          [custom](u32 v) { cfg::settings().graphics.sky = (cfg::SkyQuality)v; custom(); });
    cycle(GfxRow::Particles, StrKey::Gfx_Particles, offLowMedHigh, 4, (u32)g.particles,
          [custom](u32 v) { cfg::settings().graphics.particles = (cfg::ParticleQuality)v; custom(); });

    // ---- Свет и тени ----
    cycle(GfxRow::Ao, StrKey::Gfx_Ao, offLowHigh, 3, (u32)g.ao,
          [custom](u32 v) { cfg::settings().graphics.ao = (cfg::AoQuality)v; custom(); });
    cycle(GfxRow::Lights, StrKey::Gfx_Lights, offLowHigh, 3, (u32)g.lights,
          [custom](u32 v) { cfg::settings().graphics.lights = (cfg::LightQuality)v; custom(); });
    cycle(GfxRow::Shadows, StrKey::Gfx_Shadows, offLowMedHigh, 4, (u32)g.shadows,
          [custom](u32 v) { cfg::settings().graphics.shadows = (cfg::ShadowQuality)v; custom(); });
    {
        const Rect r = G.rows[(u32)GfxRow::ShadowFlora];
        if (shown(r)) {
            const int idx = ui_.pushInteractiveRect(r, [custom]() {
                auto& gg = cfg::settings().graphics;
                gg.shadowFlora = !gg.shadowFlora;
                custom();
            });
            toggleWidget(ui_, r, idx, &g.shadowFlora, T(StrKey::Gfx_ShadowFlora));
        }
    }

    // ---- Изображение и объекты ----
    {
        // Названия способов — словарём: в русском «FXAA» и «MSAA» были
        // бы латиницей на экране (проверка «на экране нет английских
        // слов»).
        const char* names[4] = { T(StrKey::Gfx_Off), T(StrKey::Gfx_AaFast),
                                 T(StrKey::Gfx_Aa2x), T(StrKey::Gfx_Aa4x) };
        cycle(GfxRow::AntiAliasing, StrKey::Gfx_AntiAliasing, names, 4, (u32)g.antiAliasing,
              [custom](u32 v) { cfg::settings().graphics.antiAliasing = (cfg::AntiAliasing)v; custom(); });
    }
    {
        const char* names[3] = { T(StrKey::Gfx_Short), T(StrKey::Gfx_Normal), T(StrKey::Gfx_Long) };
        cycle(GfxRow::EntityDistance, StrKey::Gfx_EntityDistance, names, 3, (u32)g.entityDistance,
              [custom](u32 v) { cfg::settings().graphics.entityDistance = (cfg::EntityDistance)v; custom(); });
    }
    {
        // «Полная» — без ступеней детальности: её ставит «Максимум», и та
        // же настройка — тумблер «Без упрощения вдали» (ROADMAP 3.5.3).
        const char* names[3] = { T(StrKey::Gfx_Low), T(StrKey::Gfx_High), T(StrKey::Gfx_Full) };
        cycle(GfxRow::ObjectDetail, StrKey::Gfx_ObjectDetail, names, 3, (u32)g.objectDetail,
              [custom](u32 v) { cfg::settings().graphics.objectDetail = (cfg::ObjectDetail)v; custom(); });
    }
    // Где кончается полная детальность растений и камней — в метрах
    // (поручение автора 14 октября 2026). Личная, как угол обзора:
    // пресет её не трогает и в «Своё» не переводит. При «Без упрощения
    // вдали» полная детальность — везде, и ползунку решать нечего:
    // строка приглушённая, с «везде» на месте числа, касаний не берёт
    // (проверяющий, 14 октября 2026), а выбранное расстояние помнится.
    if (g.heavyLoad && g.heavyFullDetail) {
        const Rect r = G.rows[(u32)GfxRow::LodDistance];
        if (shown(r)) laterWidget(ui_, r, T(StrKey::Gfx_LodDistance), T(StrKey::Gfx_LodEverywhere));
    } else {
        slider(GfxRow::LodDistance, StrKey::Gfx_LodDistance, (f32)g.lodDistance,
               (f32)cfg::LOD_DISTANCE_MIN, (f32)cfg::LOD_DISTANCE_MAX, (f32)cfg::LOD_DISTANCE_STEP,
               SliderUnit::Meters, 1.f, [personal](float v) {
                   auto& gg = cfg::settings().graphics;
                   const i32 nv = (i32)std::lround(v / (f32)cfg::LOD_DISTANCE_STEP) * cfg::LOD_DISTANCE_STEP;
                   if (nv == gg.lodDistance) return;
                   gg.lodDistance = nv;
                   personal();
               });
    }

    // ---- Тяжёлая нагрузка (ROADMAP 3.5.3, исключение Р15) ----
    //
    // Красная кнопка: включение — только через подтверждение, выключение
    // — сразу (это возврат к безопасному). Личная: пресет её не трогает.
    {
        const Rect r = G.rows[(u32)GfxRow::HeavyLoad];
        if (shown(r)) {
            const int idx = ui_.pushInteractiveRect(r, [this, personal]() {
                auto& gg = cfg::settings().graphics;
                if (gg.heavyLoad) {
                    gg.heavyLoad = false;
                    personal();
                    return;
                }
                askConfirm(T(StrKey::Gfx_HeavyConfirm), T(StrKey::Gfx_HeavyAllow), [personal]() {
                    cfg::settings().graphics.heavyLoad = true;
                    personal();
                });
            });
            dangerToggleWidget(ui_, r, idx, g.heavyLoad,
                               T(g.heavyLoad ? StrKey::Gfx_HeavyLoadOn : StrKey::Gfx_HeavyLoad));
        }
    }
    // Под кнопкой — что она раскрывает: тумблер на каждую крайнюю
    // настройку. Личные, как сама кнопка; выключение кнопки их выбор не
    // стирает (GraphicsSettings::heavyFarView, heavyFullDetail, heavyLiveWater;
    // Settings::heavyWideWorld — симуляция, она в игровых настройках).
    {
        // Поле тумблера: картинка — в настройках графики, «Шире живой
        // мир» — в игровых (это симуляция).
        using Flag = bool& (*)(cfg::Settings&);
        static constexpr struct { GfxRow row; StrKey label; Flag flag; } HEAVY[] = {
            { GfxRow::HeavyFarView,    StrKey::Gfx_HeavyFarView,
              [](cfg::Settings& s) -> bool& { return s.graphics.heavyFarView; } },
            { GfxRow::HeavyFullDetail, StrKey::Gfx_HeavyFullDetail,
              [](cfg::Settings& s) -> bool& { return s.graphics.heavyFullDetail; } },
            { GfxRow::HeavyLiveWater,  StrKey::Gfx_HeavyLiveWater,
              [](cfg::Settings& s) -> bool& { return s.graphics.heavyLiveWater; } },
            { GfxRow::HeavyWideWorld,  StrKey::Gfx_HeavyWideWorld,
              [](cfg::Settings& s) -> bool& { return s.heavyWideWorld; } },
        };
        for (const auto& h : HEAVY) {
            const Rect r = G.rows[(u32)h.row];
            if (!shown(r)) continue;
            const Flag flag = h.flag;
            const int idx = ui_.pushInteractiveRect(r, [personal, flag]() {
                bool& on = flag(cfg::settings());
                on = !on;
                personal();
            });
            toggleWidget(ui_, r, idx, &flag(cfg::settings()), T(h.label));
        }
    }
    // Строка, у которой ещё нет своего шага, видна приглушённой с
    // пометкой «позже», как будущий синтез речи, и касаний не берёт.
    {
        static constexpr struct { GfxRow row; StrKey label; } LATER[] = {
            { GfxRow::HeavyVoice,      StrKey::Gfx_HeavyVoice },
        };
        for (const auto& l : LATER) {
            const Rect r = G.rows[(u32)l.row];
            if (shown(r)) laterWidget(ui_, r, T(l.label), T(StrKey::Gfx_Later));
        }
    }
}

void UiSystem::drawGraphicsCostLegend(const GraphicsTabLayout& G) {
    // «Нагрузка: ▪ слабая ▪▪ заметная ▪▪▪ сильная». Подписью: её читают,
    // чтобы понять квадратики, — не мельче Label. Не встаёт — сперва
    // уходит «Нагрузка:», квадратики и слова остаются.
    const Rect& r = G.legend;
    if (r.w <= 0.f) return;
    static constexpr GfxCost LEVELS[3] = { GfxCost::Low, GfxCost::Noticeable, GfxCost::High };
    static constexpr StrKey WORDS[3] = { StrKey::Gfx_CostLow, StrKey::Gfx_CostNoticeable,
                                         StrKey::Gfx_CostHigh };
    const f32 s = theme::TEXT_LABEL;
    const f32 inner = layout_.dp(theme::SPACE_XS_DP);
    const f32 gap = layout_.dp(theme::SPACE_L_DP);
    const char* title = T(StrKey::Gfx_CostTitle);
    auto width = [&](bool withTitle) {
        f32 w = withTitle ? ui_.textWidth(title, s) + gap : 0.f;
        for (u32 i = 0; i < 3; ++i)
            w += (f32)(i + 1) * (G.pip + G.pipGap) + inner + ui_.textWidth(T(WORDS[i]), s) +
                 (i < 2 ? gap : 0.f);
        return w;
    };
    const bool withTitle = width(true) <= r.w;
    f32 x = r.x;
    const f32 ty = r.y + (r.h - ui_.textHeight(s)) * 0.5f;
    const f32 py = std::round(r.y + (r.h - G.pip) * 0.5f);
    if (withTitle) {
        ui_.text(title, x, ty, s, theme::TextSecondary);
        x += ui_.textWidth(title, s) + gap;
    }
    for (u32 i = 0; i < 3; ++i) {
        for (u32 k = 0; k <= i; ++k) {
            ui_.rect(x, py, G.pip, G.pip, gfxCostColor(LEVELS[i]));
            x += G.pip + G.pipGap;
        }
        x += inner;
        ui_.text(T(WORDS[i]), x, ty, s, theme::TextSecondary);
        x += ui_.textWidth(T(WORDS[i]), s) + gap;
    }
}

void UiSystem::drawGraphicsScore(const Rect& r) {
    // Та же оценка, что в окне отладки, но для игрока: подписи
    // словарём, ступень словом, цветом и шкалой из пяти делений.
    // Неподвижна: игрок крутит настройку и видит, что стало с кадром.
    const dbg::PerfScore& ps = perfScore_;
    const bool known = ps.known();
    const UiColor tone = known ? perfGradeColor(ps.grade) : theme::TextSecondary;
    ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), theme::PanelRaised);
    ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
                       layout_.dp(theme::STROKE_DP), theme::Stroke);
    // Полоса цвета ступени слева — как у плашки окна отладки.
    ui_.rect(r.x, r.y, layout_.dp(theme::STROKE_SELECTED_DP), r.h, tone);

    const f32 inner = layout_.dp(theme::SPACE_M_DP);
    const f32 gap   = layout_.dp(theme::SPACE_S_DP);
    static constexpr StrKey GRADES[dbg::GRADE_COUNT] = {
        StrKey::Gfx_PerfExcellent, StrKey::Gfx_PerfGood, StrKey::Gfx_PerfNormal,
        StrKey::Gfx_PerfBad, StrKey::Gfx_PerfCritical,
    };
    const char* label = T(StrKey::Gfx_PerfScore);
    const std::string value = known ? std::to_string((int)ps.score) : std::string("--");
    const char* grade = known ? T(GRADES[(u32)ps.grade]) : T(StrKey::Gfx_PerfMeasuring);

    // Подпись — ступенью подписей настроек, балл — на ступень крупнее,
    // как в окне отладки. Не влезло в ширину — ужимаются обе вместе.
    const f32 cell = std::round(r.h * 0.32f);
    const f32 meterW = known ? cell * (f32)dbg::GRADE_COUNT + layout_.dp(2.f) * (f32)(dbg::GRADE_COUNT - 1)
                             : 0.f;
    f32 ls = ui_.widgetTextScale();
    f32 vs = std::max(ls, theme::TEXT_BODY);
    auto need = [&](f32 l, f32 v) {
        return inner + ui_.textWidth(label, l) + gap + ui_.textWidth(value, v) + gap +
               ui_.textWidth(grade, l) + (known ? gap + meterW : 0.f) + inner;
    };
    const f32 w = need(ls, vs);
    if (w > r.w) {
        const f32 k = r.w / w;
        ls *= k;
        vs *= k;
    }
    // Слева направо: подпись, балл, ступень словом, шкала. Балл стоит
    // сразу за подписью — на одном месте, какая бы ни была ступень.
    f32 x = r.x + inner;
    const f32 ly = r.y + (r.h - ui_.textHeight(ls)) * 0.5f;
    ui_.text(label, x, ly, ls, theme::TextSecondary);
    x += ui_.textWidth(label, ls) + gap;
    ui_.text(value, x, r.y + (r.h - ui_.textHeight(vs)) * 0.5f, vs, tone);
    x += ui_.textWidth(value, vs) + gap;
    ui_.text(grade, x, ly, ls, tone);
    x += ui_.textWidth(grade, ls) + gap;
    if (known) {
        drawPerfMeter(x, r.y + (r.h - cell) * 0.5f, cell, ps.grade, tone);
        x += meterW + gap * 2.f;
    }
    // Сколько ступеней автонастройка или страж 30 кадров (Р15) держат
    // снятыми: игрок видит, что картинка сейчас проще выбранной, и
    // почему. Кадр рисуется по большей из двух глубин — её и видно.
    const auto& gs = cfg::settingsConst().graphics;
    const u32 tune = gs.autoTune ? (u32)std::max(gs.tuneDepth, 0) : 0u;
    const bool byFloor = frameFloorDepth_ > tune;
    if (gs.heavyLoad) {
        // Тяжёлая нагрузка: ни стража, ни автонастройки — игрок видит, что
        // порог 30 кадров снят, на той же плашке, где видел бы снижение.
        // Цветом ступени «критично»: тёмно-красный на плашке не читается.
        const char* t = T(StrKey::Gfx_HeavyNoFloor);
        const f32 ts = std::min(ls, ui_.fitScale(t, r.x + r.w - inner - x, ls));
        if (ui_.textWidth(t, ts) <= r.x + r.w - inner - x)
            ui_.text(t, x, r.y + (r.h - ui_.textHeight(ts)) * 0.5f, ts, theme::PerfCritical);
    } else if (tune > 0 || byFloor) {
        const std::string t = std::string(T(byFloor ? StrKey::Gfx_FrameFloor : StrKey::Gfx_AutoTune)) +
                              ": -" + std::to_string(byFloor ? frameFloorDepth_ : tune);
        const f32 ts = std::min(ls, ui_.fitScale(t.c_str(), r.x + r.w - inner - x, ls));
        if (ui_.textWidth(t, ts) <= r.x + r.w - inner - x)
            ui_.text(t, x, r.y + (r.h - ui_.textHeight(ts)) * 0.5f, ts, theme::Accent);
    }
}

} // namespace ui
