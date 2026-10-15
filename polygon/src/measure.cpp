/**
 * @file measure.cpp
 * @brief Полигон: замер кадра движка на устройстве — развёртка проходов,
 *        цена настроек и частота кадров.
 */
#include "measure.h"
#include "core/log.h"
#include "render/frame_budget.h"
#include "render/pass_sweep.h"
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace polygon {

using config::AntiAliasing;
using config::ShadowQuality;

const MeasureScript::Case MeasureScript::CASES[] = {
    { "hills, low, day",       WorldKind::Hills, config::QualityLevel::Low,    0.35f, 0.f  },
    { "hills, medium, day",    WorldKind::Hills, config::QualityLevel::Medium, 0.35f, 0.f  },
    { "hills, high, day",      WorldKind::Hills, config::QualityLevel::High,   0.35f, 0.f  },
    { "hills, medium, night",  WorldKind::Hills, config::QualityLevel::Medium, 0.95f, 0.f  },
    { "hills, medium, clouds", WorldKind::Hills, config::QualityLevel::Medium, 0.35f, 0.8f },
};
const u32 MeasureScript::CASE_COUNT = sizeof(CASES) / sizeof(CASES[0]);

// Поверх Medium; Count и 0 — как у уровня. Первый — опорный: от него
// считается разность.
const MeasureScript::Variant MeasureScript::VARIANTS[] = {
    { "Medium как есть",  AntiAliasing::Count, ShadowQuality::Count,  0   },
    { "без сглаживания",  AntiAliasing::Off,   ShadowQuality::Count,  0   },
    { "MSAA 2x",          AntiAliasing::Msaa2, ShadowQuality::Count,  0   },
    { "MSAA 4x",          AntiAliasing::Msaa4, ShadowQuality::Count,  0   },
    { "без теней",        AntiAliasing::Count, ShadowQuality::Off,    0   },
    { "тени Medium",      AntiAliasing::Count, ShadowQuality::Medium, 0   },
    { "тени High",        AntiAliasing::Count, ShadowQuality::High,   0   },
    { "разрешение 70%",   AntiAliasing::Count, ShadowQuality::Count,  70  },
    { "разрешение 100%",  AntiAliasing::Count, ShadowQuality::Count,  100 },
};
const u32 MeasureScript::VARIANT_COUNT = sizeof(VARIANTS) / sizeof(VARIANTS[0]);

const config::DynamicResolution MeasureScript::DYNAMIC[] = {
    config::DynamicResolution::Balanced,
    config::DynamicResolution::Performance,
};
const u32 MeasureScript::DYNAMIC_COUNT = sizeof(DYNAMIC) / sizeof(DYNAMIC[0]);

// Оба положения переключателя вертикальной синхронизации (Р15) и
// замер «сколько выдаёт машина».
const FrameMode MeasureScript::RATES[] = {
    FrameMode::VsyncOn, FrameMode::VsyncOff, FrameMode::Max,
};
const u32 MeasureScript::RATE_COUNT = sizeof(RATES) / sizeof(RATES[0]);

const u32 MeasureScript::TABLE_COUNT = CASE_COUNT + 1 + DYNAMIC_COUNT + 1;

namespace {
/// Разгон перед замером: чанки вокруг камеры доезжают до рендера,
/// конвейеры собираются. Не меньше секунды и пока очередь мира не
/// разобрана — но не дольше десяти.
constexpr u32 WARM_MIN = 60;
constexpr u32 WARM_MAX = 600;
/// На разгон сверх развёртки в оценке оставшегося времени.
constexpr f32 WARM_SEC = 3.f;

/// Сколько идёт одна развёртка: весь набор, столько кругов.
constexpr f32 SWEEP_SEC = (f32)render::PassSweep::STEP_COUNT * render::PassSweep::SLICE_SEC *
                          (f32)render::PassSweep::ROUNDS;

/// Цена настроек: отрезок на вариант и разгон в его начале — смена
/// сглаживания пересобирает конвейеры, смена теней — карту, и первые
/// кадры после неё в медиану не годятся.
constexpr f32 SLICE_SEC = 1.5f;
constexpr f32 SLICE_WARM_SEC = 0.5f;
constexpr u32 SETTINGS_ROUNDS = 4;

/// Динамическое разрешение: сколько смотреть, как оно ходит. Вторая
/// половина — установившийся ход.
constexpr f32 DYNAMIC_SEC = 12.f;

/// Частота кадров: разгон после смены (цепочка пересоздаётся при смене
/// режима показа) и сколько мерить.
constexpr f32 RATE_WARM_SEC = 1.f;
constexpr f32 RATE_SEC = 4.f;

f32 median(std::vector<f32> v) {
    if (v.empty()) return 0.f;
    const usize mid = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)mid, v.end());
    return v[mid];
}

f32 percentile(std::vector<f32> v, f32 p) {
    if (v.empty()) return 0.f;
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, (usize)((f32)(v.size() - 1) * p + 0.5f))];
}

const char* presentName(VkPresentModeKHR m) {
    switch (m) {
        case VK_PRESENT_MODE_FIFO_KHR:      return "FIFO";
        case VK_PRESENT_MODE_MAILBOX_KHR:   return "MAILBOX";
        case VK_PRESENT_MODE_IMMEDIATE_KHR: return "IMMEDIATE";
        default:                            return "иной";
    }
}

/// Что действовало в кадре на самом деле: настройки просят, а рендер
/// мог не суметь (MSAA, которого нет, карта теней, не вставшая в память).
std::string graphicsState(const render::RenderSystem& r) {
    const render::RenderSystem::GraphicsState& g = r.graphicsState();
    char buf[200];
    std::snprintf(buf, sizeof(buf), "сцена %ux%u, отсчётов %u%s; тени: каскадов %u, карта %u, "
                  "чанков %u, моделей %u", g.sceneExtent.width, g.sceneExtent.height, g.samples,
                  g.fxaa ? ", FXAA" : "", g.shadowCascades, g.shadowMapSize, g.shadowChunks,
                  g.shadowModels);
    return buf;
}

} // namespace

// ============================================================
// Ход замера
// ============================================================

const char* MeasureScript::tableName() const {
    switch (phase_) {
        case Phase::Sweep:    return CASES[std::min(case_, CASE_COUNT - 1)].name;
        case Phase::Settings: return "settings cost";
        case Phase::Dynamic:  return case_ == 0 ? "dynamic resolution, balanced"
                                                : "dynamic resolution, performance";
        case Phase::Rates:    return "frame rates";
        default:              return "done";
    }
}

f32 MeasureScript::secondsLeft() const {
    const f32 settings = (f32)VARIANT_COUNT * SLICE_SEC * (f32)SETTINGS_ROUNDS + WARM_SEC;
    const f32 dynamic  = DYNAMIC_SEC + WARM_SEC;
    const f32 rates    = (f32)RATE_COUNT * (RATE_WARM_SEC + RATE_SEC) + WARM_SEC;
    const f32 sweep    = SWEEP_SEC + WARM_SEC;
    const f32 done     = std::max(0.f, swept_);
    switch (phase_) {
        case Phase::Sweep:
            return (f32)(CASE_COUNT - case_ - 1) * sweep + std::max(0.f, sweep - done) +
                   settings + (f32)DYNAMIC_COUNT * dynamic + rates;
        case Phase::Settings:
            return std::max(0.f, settings - done) + (f32)DYNAMIC_COUNT * dynamic + rates;
        case Phase::Dynamic:
            return (f32)(DYNAMIC_COUNT - case_ - 1) * dynamic + std::max(0.f, dynamic - done) +
                   rates;
        case Phase::Rates:
            return (f32)(RATE_COUNT - case_) * (RATE_WARM_SEC + RATE_SEC) - done;
        default:
            return 0.f;
    }
}

void MeasureScript::showProgress(PolygonApp& app) const {
    // Замер идёт минуты, и без часов его не отличить от зависшего.
    const u32 s = (u32)std::max(0.f, secondsLeft());
    char notice[128];
    std::snprintf(notice, sizeof(notice), "measure %u/%u: %s  ~%u:%02u left", measured_ + 1,
                  TABLE_COUNT, tableName(), s / 60, s % 60);
    app.setNotice(notice);
}

void MeasureScript::startTable(PolygonApp& app) {
    // Над холмами, взгляд к горизонту: в кадре и земля, и небо.
    const glm::vec3 hillsEye{ 0.f, 58.f, 40.f };
    switch (phase_) {
        case Phase::Sweep: {
            const Case& c = CASES[case_];
            app.setQuality(c.quality);
            app.restartWorld(c.world, 7);
            app.sim().waitForGround(30.f);
            app.overviewCamera(hillsEye, 3.14159f, -0.22f);
            app.setSky(c.timeOfDay, c.cloud);
            LOGI("замер %u из %u: %s — разгон, затем развёртка проходов (~%.0f с)",
                 measured_ + 1, TABLE_COUNT, c.name, (double)SWEEP_SEC);
            break;
        }
        case Phase::Settings:
            app.restartWorld(WorldKind::Hills, 7);
            app.sim().waitForGround(30.f);
            app.overviewCamera(hillsEye, 3.14159f, -0.22f);
            app.setSky(0.35f, 0.f);
            variants_.assign(VARIANT_COUNT, VariantStats{});
            slice_ = 0;
            sliceT_ = 0.f;
            applyVariant(app, 0);
            LOGI("замер %u из %u: цена настроек — %u вариантов поверх Medium по очереди",
                 measured_ + 1, TABLE_COUNT, VARIANT_COUNT);
            break;
        case Phase::Dynamic:
            // Разгон — без динамики: масштаб пойдёт со ста процентов,
            // когда замер начнётся.
            app.setQuality(config::QualityLevel::High);
            app.settings().graphics.dynamicRes = config::DynamicResolution::Off;
            app.restartWorld(WorldKind::Hills, 7);
            app.sim().waitForGround(30.f);
            app.overviewCamera(hillsEye, 3.14159f, -0.22f);
            app.setSky(0.35f, 0.f);
            gpuMs_.clear();
            frameMs_.clear();
            scale_.clear();
            LOGI("замер %u из %u: динамическое разрешение %s на High",
                 measured_ + 1, TABLE_COUNT, config::toKey(DYNAMIC[case_]));
            break;
        case Phase::Rates:
            // Дешёвая сцена: кадр должен упираться в экран и предел, а
            // не в GPU, — иначе таблица ответит не на тот вопрос.
            if (case_ == 0) {
                app.setQuality(config::QualityLevel::Low);
                app.restartWorld(WorldKind::Plaza, 7);
                app.sim().waitForGround(30.f);
                app.overviewCamera({ 0.f, (f32)FLOOR_Y + 9.f, 16.f }, 3.14159f, -0.45f);
                app.setSky(0.35f, 0.f);
                LOGI("замер %u из %u: частота кадров — plaza, Low; по %.0f с на настройку, "
                     "кадр — по часам, GPU — по меткам", measured_ + 1, TABLE_COUNT,
                     (double)RATE_SEC);
            }
            asked_ = app.setFrameMode(RATES[case_]);
            gpuMs_.clear();
            frameMs_.clear();
            paceMs_.clear();
            break;
        default:
            break;
    }
    warm_ = 0;
    swept_ = 0.f;
    shown_ = 0.f;
    sweeping_ = false;
    started_ = true;
    showProgress(app);
}

bool MeasureScript::warmed(PolygonApp& app) {
    ++warm_;
    const bool settled = app.sim().world().pendingJobs() == 0;
    return !(warm_ < WARM_MIN || (!settled && warm_ < WARM_MAX));
}

bool MeasureScript::tableDone(PolygonApp& app) {
    ++measured_;
    started_ = false;
    ++case_;
    switch (phase_) {
        case Phase::Sweep:
            if (case_ >= CASE_COUNT) { phase_ = Phase::Settings; case_ = 0; }
            break;
        case Phase::Settings:
            phase_ = Phase::Dynamic;
            case_ = 0;
            break;
        case Phase::Dynamic:
            if (case_ >= DYNAMIC_COUNT) { phase_ = Phase::Rates; case_ = 0; }
            break;
        default:
            phase_ = Phase::Done;
            break;
    }
    // Каждая готовая таблица — сразу в буфер обмена: оборванный замер
    // отдаёт то, что успел. Последнюю отдаёт конец сценария.
    if (phase_ != Phase::Done) {
        app.copyJournal();
        return true;
    }
    return false;
}

void MeasureScript::before(PolygonApp& app, u32) {
    if (phase_ == Phase::Done || started_) return;
    startTable(app);
}

bool MeasureScript::after(PolygonApp& app, u32) {
    if (phase_ == Phase::Done) return false;
    if (!app.render()) {
        failed_ = true;
        why_ = "no surface";
        return false;
    }
    if (!app.vk().gpuTimingAvailable()) {
        // Развёртка меряет полное время кадра метками GPU: без них
        // таблица вышла бы из нулей.
        LOGW("замер: у устройства нет меток времени GPU — развёртка невозможна");
        failed_ = true;
        why_ = "no GPU timestamps";
        return false;
    }
    if (sweeping_) {
        swept_ += app.frameDt();
        if (swept_ - shown_ >= 1.f) {
            shown_ = swept_;
            showProgress(app);
        }
    }
    switch (phase_) {
        case Phase::Sweep:    return sweepFrame(app);
        case Phase::Settings: return settingsFrame(app);
        case Phase::Dynamic:  return dynamicFrame(app);
        case Phase::Rates:    return ratesFrame(app);
        default:              return false;
    }
}

// ============================================================
// Развёртка проходов
// ============================================================

bool MeasureScript::sweepFrame(PolygonApp& app) {
    render::RenderSystem* r = app.render();
    render::PassSweep& sweep = r->passSweep();
    if (!sweeping_) {
        if (!warmed(app)) return true;
        sweep.start();
        sweeping_ = true;
        return true;
    }
    if (!sweep.tick(app.frameDt(), app.vk().lastGpuMs())) return true;

    const Case& c = CASES[case_];
    LOGI("замер %u из %u: %s — качество %s, время суток %.2f, тучи %.2f, чанков в кадре %u",
         measured_ + 1, TABLE_COUNT, c.name, config::toKey(app.settings().graphics.preset),
         (double)c.timeOfDay, (double)c.cloud, r->drawnChunks());
    sweep.report();
    return tableDone(app);
}

// ============================================================
// Цена настроек
// ============================================================

void MeasureScript::applyVariant(PolygonApp& app, u32 v) {
    app.setQuality(config::QualityLevel::Medium);
    config::GraphicsSettings& g = app.settings().graphics;
    const Variant& x = VARIANTS[v];
    if (x.aa != AntiAliasing::Count)       g.antiAliasing = x.aa;
    if (x.shadows != ShadowQuality::Count) g.shadows = x.shadows;
    if (x.scale)                           g.renderScale = x.scale;
    if (!config::matchesLevel(g, config::QualityLevel::Medium))
        g.preset = config::GraphicsPreset::Custom;
}

bool MeasureScript::settingsFrame(PolygonApp& app) {
    if (!sweeping_) {
        if (!warmed(app)) return true;
        sweeping_ = true;
        return true;
    }
    // Варианты по очереди короткими отрезками, по многу кругов:
    // нагрев телефона ложится на все поровну, а не на последние.
    const u32 v = slice_ % VARIANT_COUNT;
    sliceT_ += app.frameDt();
    const f32 gpu = app.vk().lastGpuMs();
    if (sliceT_ > SLICE_WARM_SEC && gpu > 0.f) variants_[v].gpuMs.push_back(gpu);
    if (sliceT_ < SLICE_SEC) return true;

    variants_[v].state = graphicsState(*app.render());
    ++slice_;
    sliceT_ = 0.f;
    if (slice_ < VARIANT_COUNT * SETTINGS_ROUNDS) {
        applyVariant(app, slice_ % VARIANT_COUNT);
        return true;
    }
    reportSettings();
    return tableDone(app);
}

void MeasureScript::reportSettings() const {
    LOGI("цена настроек: hills днём поверх Medium — %u кругов по %.1f с на вариант, "
         "время GPU по меткам, медиана", SETTINGS_ROUNDS, (double)SLICE_SEC);
    const f32 base = median(variants_[0].gpuMs);
    for (u32 v = 0; v < VARIANT_COUNT; ++v) {
        const f32 m = median(variants_[v].gpuMs);
        if (v == 0)
            LOGI("  %-18s %6.2f мс            (кадров %zu; %s)", VARIANTS[v].name, (double)m,
                 variants_[v].gpuMs.size(), variants_[v].state.c_str());
        else
            LOGI("  %-18s %6.2f мс  %+6.2f мс  (кадров %zu; %s)", VARIANTS[v].name, (double)m,
                 (double)(m - base), variants_[v].gpuMs.size(), variants_[v].state.c_str());
    }
}

// ============================================================
// Динамическое разрешение
// ============================================================

bool MeasureScript::dynamicFrame(PolygonApp& app) {
    if (!sweeping_) {
        if (!warmed(app)) return true;
        app.settings().graphics.dynamicRes = DYNAMIC[case_];
        sweeping_ = true;
        return true;
    }
    gpuMs_.push_back(app.vk().lastGpuMs());
    frameMs_.push_back(app.frameDt() * 1000.f);
    scale_.push_back(app.render()->graphicsState().scalePct);
    if (swept_ < DYNAMIC_SEC) return true;
    reportDynamic(app);
    app.settings().graphics.dynamicRes = config::DynamicResolution::Off;
    return tableDone(app);
}

void MeasureScript::reportDynamic(PolygonApp& app) {
    const config::GraphicsSettings& g = app.settings().graphics;
    const f32 budget = render::frameBudgetMs(app.pacing().targetFps);
    u32 changes = 0;
    for (usize i = 1; i < scale_.size(); ++i) changes += scale_[i] != scale_[i - 1] ? 1u : 0u;
    // Вторая половина — установившийся ход.
    const usize half = scale_.size() / 2;
    std::vector<f32> gpu(gpuMs_.begin() + (std::ptrdiff_t)half, gpuMs_.end());
    std::vector<f32> sc;
    f64 time = 0.0;
    u32 inBudget = 0, lo = 100, hi = 0;
    for (usize i = half; i < scale_.size(); ++i) {
        sc.push_back((f32)scale_[i]);
        lo = std::min(lo, scale_[i]);
        hi = std::max(hi, scale_[i]);
        time += frameMs_[i];
        inBudget += gpuMs_[i] > 0.f && gpuMs_[i] <= budget ? 1u : 0u;
    }
    const usize n = scale_.size() - half;
    LOGI("динамическое разрешение %s: hills, High (%d%%, %s), %.0f с, бюджет %.1f мс (%s)",
         config::toKey(DYNAMIC[case_]), g.renderScale, config::toKey(g.antiAliasing),
         (double)DYNAMIC_SEC, (double)budget, frameModeName(app.frameMode()));
    LOGI("  масштаб: %u%% в начале, %u%% в конце, смен %u; во второй половине %u–%u%%, "
         "медиана %.0f%%", scale_.empty() ? 0u : scale_.front(), scale_.empty() ? 0u : scale_.back(),
         changes, lo, hi, (double)median(sc));
    LOGI("  GPU во второй половине: медиана %.1f мс, 90%% кадров не дольше %.1f мс, "
         "в бюджете %.0f%% кадров; кадров в секунду %.1f", (double)median(gpu),
         (double)percentile(gpu, 0.9f), n ? 100.0 * inBudget / (f64)n : 0.0,
         time > 0.0 ? 1000.0 * (f64)n / time : 0.0);
}

// ============================================================
// Частота кадров
// ============================================================

bool MeasureScript::ratesFrame(PolygonApp& app) {
    if (!sweeping_) {
        if (case_ == 0 && !warmed(app)) return true;
        sweeping_ = true;
        return true;
    }
    if (swept_ < RATE_WARM_SEC) return true;
    frameMs_.push_back(app.frameDt() * 1000.f);
    gpuMs_.push_back(app.vk().lastGpuMs());
    paceMs_.push_back(app.paceMs());
    if (swept_ < RATE_WARM_SEC + RATE_SEC) return true;
    reportRate(app);
    ++case_;
    started_ = false;
    if (case_ < RATE_COUNT) return true;
    // Таблица частот — одна на все настройки.
    return tableDone(app);
}

void MeasureScript::reportRate(PolygonApp& app) {
    const FrameMode mode = RATES[case_];
    const config::FramePacing& p = app.pacing();
    const u32 cap = p.capFps;
    const f32 target = p.targetFps;
    const f32 hint = p.hintHz;
    f64 total = 0.0, pace = 0.0;
    for (f32 ms : frameMs_) total += ms;
    for (f32 ms : paceMs_) pace += ms;
    const f32 fps = total > 0.0 ? (f32)(1000.0 * (f64)frameMs_.size() / total) : 0.f;
    const f32 gpu = median(gpuMs_);

    char verdict[200];
    // Цель — та, что посчитала бы игра (config::framePacing): с
    // синхронизацией её держит экран; без неё предела нет (решение
    // автора 13 октября 2026), и цель — нижняя планка автонастройки.
    if (mode == FrameMode::Max) {
        std::snprintf(verdict, sizeof(verdict), "сколько выдаёт машина");
    } else if (fps >= 0.95f * target && fps <= 1.05f * target) {
        std::snprintf(verdict, sizeof(verdict), "держит %.0f", (double)target);
    } else if (fps > 1.05f * target) {
        std::snprintf(verdict, sizeof(verdict), cap        ? "выше цели %.0f — предел не держит"
                                              : !p.vsync ? "выше цели %.0f — без предела"
                                                         : "выше цели %.0f — экран чаще, чем сказал",
                      (double)target);
    } else if (gpu > 1000.f / target) {
        std::snprintf(verdict, sizeof(verdict), "не держит %.0f — упирается в GPU", (double)target);
    } else if (hint > 0.f) {
        std::snprintf(verdict, sizeof(verdict), "не держит %.0f — экран не дал %.0f Гц",
                      (double)target, (double)hint);
    } else {
        std::snprintf(verdict, sizeof(verdict), "не держит %.0f — ждёт экран", (double)target);
    }
    // Просьбу к экрану — в каждой строке, где она есть: «упирается в
    // GPU» не говорит, дал бы экран 120 Гц или нет.
    if (hint > 0.f && mode != FrameMode::Max) {
        const usize len = std::strlen(verdict);
        std::snprintf(verdict + len, sizeof(verdict) - len, "; просьба о %.0f Гц %s",
                      (double)hint, asked_ ? "принята" : "не принята");
    }
    LOGI("  %-9s %6.1f к/с  интервал %5.1f / %5.1f мс (медиана / 95%%)  GPU %5.1f мс  "
         "ждал предела %4.1f мс  показ %-9s — %s", frameModeName(mode), (double)fps,
         (double)median(frameMs_), (double)percentile(frameMs_, 0.95f), (double)gpu,
         paceMs_.empty() ? 0.0 : pace / (f64)paceMs_.size(), presentName(app.vk().presentMode()),
         verdict);
}

std::string MeasureScript::summary() const {
    char buf[128];
    if (failed_)
        std::snprintf(buf, sizeof(buf), "measure stopped: %s (%u/%u)", why_.c_str(),
                      measured_, TABLE_COUNT);
    else
        std::snprintf(buf, sizeof(buf), "measure done: %u/%u, tables in journal", measured_,
                      TABLE_COUNT);
    return buf;
}

} // namespace polygon
