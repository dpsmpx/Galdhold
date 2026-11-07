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

f32 frameBudgetMs(f32 targetFps) {
    return 1000.f / (targetFps > 0.f ? targetFps : 60.f);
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
    shortWindows_ = 0;
    loadRun_ = 0.f;
    loadQuiet_ = 0.f;
    windowLoading_ = false;
    clearShare();
    lastShare_ = 0.f;
    gpuSum_ = 0.0;
    gpuFrames_ = 0;
    cpuShort_ = 0;
    lastCpu_ = false;
}

void AutoTune::clearShare() {
    shareTotal_.fill(0.f);
    shareSlow_.fill(0.f);
    shareAt_ = shareFilled_ = 0;
    curTotal_ = curSlow_ = 0.f;
}

bool AutoTune::shareFrame(f32 ms, f32 budgetMs, f32 dt, f32 gpuMs) {
    const f32 d = std::min(dt, HITCH_CAP_SEC);
    curTotal_ += d;
    // Медленный кадр, где GPU занят меньше CPU_FRAC, — процессорный:
    // графикой его не снять (PERF-002).
    const bool cpuFrame = gpuMs > 0.f && gpuMs < CPU_FRAC * ms;
    if (ms > budgetMs * FLOOR_DOWN_FRAC && !cpuFrame) curSlow_ += d;
    if (curTotal_ < 1.f) return false;
    shareTotal_[shareAt_] = curTotal_;
    shareSlow_[shareAt_] = curSlow_;
    shareAt_ = (shareAt_ + 1) % SHARE_SEC;
    shareFilled_ = std::min(shareFilled_ + 1, SHARE_SEC);
    curTotal_ = curSlow_ = 0.f;

    f32 total = 0.f, slow = 0.f;
    for (u32 i = 0; i < shareFilled_; ++i) {
        total += shareTotal_[i];
        slow += shareSlow_[i];
    }
    lastShare_ = total > 0.f ? slow / total : 0.f;
    if (total < SHARE_MIN_SEC || lastShare_ < SHARE_DOWN || depth_ >= maxDepth_) return false;
    // Ступень вниз; назад не запрещена (SHARE_DOWN). Замер — заново:
    // окно в 2 с и доля после смены судят новую графику.
    ++depth_;
    clearShare();
    samples_.clear();
    window_ = 0.f;
    shortWindows_ = 0;
    headroom_ = 0.f;
    windowLoading_ = false;
    ++changes_;
    warm_ = 0.f;
    return true;
}

bool AutoTune::addFrame(f32 ms, f32 budgetMs, f32 dt, bool busy, bool canGoUp, bool interval,
                        bool loading, f32 gpuMs) {
    if (busy || !(ms > 0.f) || !(budgetMs > 0.f) || !(dt > 0.f)) return false;
    const bool floorJudge = floorRule_ && interval;

    // Догрузка мира: коротка — пауза для окна; у стража дольше окна —
    // цена дальности, и кадры с ней идут в замер (LOAD_QUIET_SEC).
    bool pause = false;
    if (loading) {
        loadQuiet_ = 0.f;
        loadRun_ += dt;
        if (!floorJudge || loadRun_ < WINDOW_SEC) pause = true;
        else windowLoading_ = true;
    } else {
        loadQuiet_ += dt;
        if (loadQuiet_ >= LOAD_QUIET_SEC) loadRun_ = 0.f;
        else if (loadRun_ > 0.f) loadRun_ += dt;
    }

    // Прогрев — о новых конвейерах, а не о мире: у стража он идёт по
    // всем кадрам, и по догрузке тоже.
    if (warm_ < WARMUP_SEC) {
        if (floorJudge || !pause) warm_ += dt;
        return false;
    }
    // Страж: доля времени ниже 30 кадров — с догрузкой любой длины и с
    // рывками (SHARE_DOWN).
    if (floorJudge && shareFrame(ms, budgetMs, dt, gpuMs)) return true;
    if (pause) return false;

    samples_.push_back(ms);
    if (floorJudge && gpuMs > 0.f) {
        gpuSum_ += gpuMs;
        ++gpuFrames_;
    }
    window_ += dt;
    if (window_ < WINDOW_SEC) return false;

    const bool floor = floorRule_ && interval;
    if (floor) {
        // Страж Р15: кадры в секунду — среднее время на кадр окна.
        f64 sum = 0.0;
        for (const f32 s : samples_) sum += s;
        lastWindow_ = (f32)(sum / (f64)samples_.size());
    } else {
        // Медианой, а не средним: один кадр с догрузкой шейдера на сотню
        // миллисекунд утащил бы среднее целого окна.
        const usize mid = samples_.size() / 2;
        std::nth_element(samples_.begin(), samples_.begin() + (std::ptrdiff_t)mid,
                         samples_.end());
        lastWindow_ = samples_[mid];
    }
    // Процессорное окно (CPU_FRAC): метки GPU у большинства кадров, и GPU
    // в среднем занят меньше доли интервала.
    const bool cpuBound = floor && gpuFrames_ * 2 > (u32)samples_.size() &&
                          (f32)(gpuSum_ / (f64)gpuFrames_) < CPU_FRAC * lastWindow_;
    lastCpu_ = cpuBound;
    gpuSum_ = 0.0;
    gpuFrames_ = 0;
    samples_.clear();
    const f32 closed = window_;
    window_ = 0.f;
    const bool byLoading = windowLoading_;
    windowLoading_ = false;

    const f32 downFrac = floor ? FLOOR_DOWN_FRAC : interval ? INTERVAL_DOWN_FRAC : DOWN_FRAC;
    if (lastWindow_ > budgetMs * downFrac && cpuBound) {
        // Нехватка процессорная: ступень лестницы её не снимет (PERF-002).
        ++cpuShort_;
        shortWindows_ = 0;
        headroom_ = 0.f;
        return false;
    }
    if (lastWindow_ > budgetMs * downFrac) {
        headroom_ = 0.f;
        // Страж ждёт, пока нехватка подтвердится окнами подряд: рывок в
        // одном окне — не 28 кадров в секунду.
        if (floor && ++shortWindows_ < FLOOR_CONFIRM_WINDOWS) return false;
        shortWindows_ = 0;
        if (depth_ >= maxDepth_) return false;
        const f32 over = lastWindow_ / budgetMs;
        const u32 steps = over > THREE_STEPS ? 3u : over > TWO_STEPS ? 2u : 1u;
        // Спуск по окну с догрузкой назад не запрещает (LOAD_QUIET_SEC).
        if (!byLoading) leftDown_[depth_] = true;
        depth_ = std::min(maxDepth_, depth_ + steps);
    } else {
        shortWindows_ = 0;
        if (canGoUp && lastWindow_ < budgetMs * UP_FRAC && depth_ > 0 &&
            !leftDown_[depth_ - 1]) {
            headroom_ += closed;
            if (headroom_ < UP_HOLD_SEC) return false;
            headroom_ = 0.f;
            --depth_;
        } else {
            headroom_ = 0.f;
            return false;
        }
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
