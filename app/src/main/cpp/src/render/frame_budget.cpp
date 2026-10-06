/**
 * @file frame_budget.cpp
 * @brief Рендер: решения по замеру кадра — автонастройка и динамическое разрешение.
 */
#include "frame_budget.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace render {

f32 frameBudgetMs(config::FrameRate f) {
    const u32 cap = config::frameRateCap(f);
    return 1000.f / (f32)(cap ? cap : 60u);
}

bool floorIntervalShowsHeadroom(config::FrameRate f) {
    const u32 cap = config::frameRateCap(f);
    return cap == 0 || 1000.f / (f32)cap < FLOOR_BUDGET_MS * AutoTune::UP_FRAC;
}

// ---------------- AutoTune ----------------

void AutoTune::reset(u32 depth, u32 maxDepth) {
    maxDepth_ = maxDepth;
    depth_ = std::min(depth, maxDepth);
    leftDown_.assign((usize)maxDepth + 1, false);
    warm_ = 0.f;
    window_ = 0.f;
    headroom_ = 0.f;
    changes_ = 0;
    lastWindow_ = 0.f;
    samples_.clear();
}

bool AutoTune::addFrame(f32 ms, f32 budgetMs, f32 dt, bool busy, bool canGoUp, bool interval) {
    if (busy || !(ms > 0.f) || !(budgetMs > 0.f) || !(dt > 0.f)) return false;

    if (warm_ < WARMUP_SEC) { warm_ += dt; return false; }

    samples_.push_back(ms);
    window_ += dt;
    if (window_ < WINDOW_SEC) return false;

    if (interval) {
        // Кадры в секунду — среднее время на кадр, но без самых долгих
        // INTERVAL_TRIM_FRAC: рывок мимо, а ровный поток долгих кадров
        // (каждый третий — два обновления экрана вместо одного) — нет.
        std::sort(samples_.begin(), samples_.end());
        const usize keep = samples_.size() -
                           (usize)((f32)samples_.size() * INTERVAL_TRIM_FRAC);
        f64 sum = 0.0;
        for (usize i = 0; i < keep; ++i) sum += samples_[i];
        lastWindow_ = (f32)(sum / (f64)keep);
    } else {
        // Время GPU — медианой, а не средним: один кадр с догрузкой
        // шейдера на сотню миллисекунд утащил бы среднее целого окна.
        const usize mid = samples_.size() / 2;
        std::nth_element(samples_.begin(), samples_.begin() + (std::ptrdiff_t)mid,
                         samples_.end());
        lastWindow_ = samples_[mid];
    }
    samples_.clear();
    const f32 closed = window_;
    window_ = 0.f;

    if (lastWindow_ > budgetMs * (interval ? INTERVAL_DOWN_FRAC : DOWN_FRAC)) {
        headroom_ = 0.f;
        if (depth_ >= maxDepth_) return false;
        const f32 over = lastWindow_ / budgetMs;
        const u32 steps = over > THREE_STEPS ? 3u : over > TWO_STEPS ? 2u : 1u;
        leftDown_[depth_] = true;
        depth_ = std::min(maxDepth_, depth_ + steps);
    } else if (canGoUp && lastWindow_ < budgetMs * UP_FRAC && depth_ > 0 &&
               !leftDown_[depth_ - 1]) {
        headroom_ += closed;
        if (headroom_ < UP_HOLD_SEC) return false;
        headroom_ = 0.f;
        --depth_;
    } else {
        headroom_ = 0.f;
        return false;
    }
    ++changes_;
    warm_ = 0.f;
    return true;
}

// ---------------- DynamicResolution ----------------

f32 DynamicResolution::targetFrac(config::DynamicResolution mode) {
    // Balanced держит запас в семь сотых бюджета: картинка почти
    // всегда полная, масштаб падает, только когда кадр и правда не
    // успевает. Performance держит запас в четверть — ради ровной
    // частоты и холодного телефона.
    return mode == config::DynamicResolution::Performance ? 0.75f : 0.93f;
}

void DynamicResolution::configure(i32 minPct, i32 maxPct, f32 targetFrac) {
    max_ = std::clamp(maxPct, 10, 100);
    min_ = std::clamp(minPct, 10, max_);
    target_ = std::clamp(targetFrac, 0.2f, 1.f);
    scale_ = std::clamp(scale_, min_, max_);
    if (!primed_) scale_ = max_;
}

i32 DynamicResolution::update(f32 gpuMs, f32 budgetMs, f32 dt) {
    if (!(gpuMs > 0.f) || !(budgetMs > 0.f) || !(dt > 0.f)) return scale_;
    if (!primed_) {
        smooth_ = gpuMs;
        primed_ = true;
    } else {
        const f32 k = 1.f - std::exp(-dt / SMOOTH_SEC);
        smooth_ += (gpuMs - smooth_) * k;
    }
    sinceChange_ += dt;
    if (sinceChange_ < PERIOD_SEC) return scale_;

    const f32 goal  = budgetMs * target_;
    const f32 ratio = smooth_ / goal;
    i32 next = scale_;
    if (ratio > HIGH_BAND && scale_ > min_) {
        // Цена ~ квадрат масштаба: чтобы уложиться, масштаб делится
        // на корень из перерасхода.
        const f32 want = (f32)scale_ / std::sqrt(ratio);
        const i32 step = std::clamp(scale_ - (i32)std::floor(want), 1, MAX_STEP_DOWN);
        next = std::max(min_, scale_ - step);
    } else if (ratio < LOW_BAND && scale_ < max_) {
        next = std::min(max_, scale_ + STEP_UP);
    }
    if (next != scale_) {
        // Сглаженное время относилось к старому масштабу: без поправки
        // следующее решение ещё полсекунды видело бы старую цену и
        // шагнуло бы второй раз туда же.
        const f32 was = (f32)scale_;
        smooth_ *= ((f32)next * (f32)next) / (was * was);
        scale_ = next;
        ++adjustments_;
    }
    sinceChange_ = 0.f;
    return scale_;
}

} // namespace render
