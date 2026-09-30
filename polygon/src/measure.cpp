/**
 * @file measure.cpp
 * @brief Полигон: замер кадра движка на устройстве — развёртка проходов.
 */
#include "measure.h"
#include "core/log.h"
#include "render/pass_sweep.h"
#include <cstdio>

namespace polygon {

const MeasureScript::Case MeasureScript::CASES[] = {
    { "hills, low, day",       WorldKind::Hills, config::QualityLevel::Low,    0.35f, 0.f  },
    { "hills, medium, day",    WorldKind::Hills, config::QualityLevel::Medium, 0.35f, 0.f  },
    { "hills, high, day",      WorldKind::Hills, config::QualityLevel::High,   0.35f, 0.f  },
    { "hills, medium, night",  WorldKind::Hills, config::QualityLevel::Medium, 0.95f, 0.f  },
    { "hills, medium, clouds", WorldKind::Hills, config::QualityLevel::Medium, 0.35f, 0.8f },
};
const u32 MeasureScript::CASE_COUNT = sizeof(CASES) / sizeof(CASES[0]);

namespace {
/// Разгон перед развёрткой: чанки вокруг камеры доезжают до рендера,
/// конвейеры собираются. Не меньше секунды и пока очередь мира не
/// разобрана — но не дольше десяти.
constexpr u32 WARM_MIN = 60;
constexpr u32 WARM_MAX = 600;
} // namespace

void MeasureScript::before(PolygonApp& app, u32) {
    if (case_ >= CASE_COUNT || started_) return;
    const Case& c = CASES[case_];
    app.setQuality(c.quality);
    app.restartWorld(c.world, 7);
    app.sim().waitForGround(30.f);
    // Над холмами, взгляд к горизонту: в кадре и земля, и небо.
    app.overviewCamera({ 0.f, 58.f, 40.f }, 3.14159f, -0.22f);
    app.setSky(c.timeOfDay, c.cloud);
    warm_ = 0;
    sweeping_ = false;
    started_ = true;

    char notice[96];
    std::snprintf(notice, sizeof(notice), "measure %u/%u: %s", case_ + 1, CASE_COUNT, c.name);
    app.setNotice(notice);
    LOGI("замер %u из %u: %s — разгон, затем развёртка проходов (~%.0f с)",
         case_ + 1, CASE_COUNT, c.name,
         (double)(render::PassSweep::STEP_COUNT * render::PassSweep::SLICE_SEC *
                  (f32)render::PassSweep::ROUNDS));
}

bool MeasureScript::after(PolygonApp& app, u32) {
    if (case_ >= CASE_COUNT) return false;
    render::RenderSystem* r = app.render();
    if (!r) {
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
    render::PassSweep& sweep = r->passSweep();

    if (!sweeping_) {
        ++warm_;
        const bool settled = app.sim().world().pendingJobs() == 0;
        if (warm_ < WARM_MIN || (!settled && warm_ < WARM_MAX)) return true;
        sweep.start();
        sweeping_ = true;
        return true;
    }

    if (!sweep.tick(app.frameDt(), app.vk().lastGpuMs())) return true;

    const Case& c = CASES[case_];
    LOGI("замер %u из %u: %s — качество %s, время суток %.2f, тучи %.2f, чанков в кадре %u",
         case_ + 1, CASE_COUNT, c.name, config::toKey(app.settings().graphics.preset),
         (double)c.timeOfDay, (double)c.cloud, r->drawnChunks());
    sweep.report();
    ++measured_;
    ++case_;
    started_ = false;
    if (case_ < CASE_COUNT) return true;

    // Всё замерено: таблицы — в журнале, журнал — в буфер обмена.
    app.copyJournal();
    return false;
}

std::string MeasureScript::summary() const {
    char buf[128];
    if (failed_)
        std::snprintf(buf, sizeof(buf), "measure stopped: %s (%u/%u)", why_.c_str(),
                      measured_, CASE_COUNT);
    else
        std::snprintf(buf, sizeof(buf), "measure done: %u/%u, tables in journal", measured_,
                      CASE_COUNT);
    return buf;
}

} // namespace polygon
