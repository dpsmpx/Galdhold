/**
 * @file ladder_sweep.cpp
 * @brief Рендер: развёртка лестницы графики — цена кадра на каждой её
 *        ступени.
 */
#include "ladder_sweep.h"
#include "../core/log.h"
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <string>
#include <vector>

namespace render {

namespace {

f32 median(std::vector<f32> v) {
    if (v.empty()) return 0.f;
    const usize mid = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)mid, v.end());
    return v[mid];
}

/// Что ставит ступень: «тени low», «разрешение 80%».
std::string stepText(const config::TuneStep& s) {
    using namespace config;
    char buf[48];
    const char* v = "";
    switch (s.knob) {
        case TuneKnob::RenderScale:
            std::snprintf(buf, sizeof buf, "%d%%", s.cap); v = buf; break;
        case TuneKnob::ViewDistance:
            std::snprintf(buf, sizeof buf, "%d", s.cap); v = buf; break;
        case TuneKnob::VegetationAnim: v = s.cap ? "on" : "off"; break;
        case TuneKnob::AntiAliasing:   v = toKey((AntiAliasing)s.cap); break;
        case TuneKnob::Shadows:        v = toKey((ShadowQuality)s.cap); break;
        case TuneKnob::Particles:      v = toKey((ParticleQuality)s.cap); break;
        case TuneKnob::Vegetation:     v = toKey((VegetationQuality)s.cap); break;
        case TuneKnob::Sky:            v = toKey((SkyQuality)s.cap); break;
        case TuneKnob::Water:          v = toKey((WaterQuality)s.cap); break;
        case TuneKnob::EntityDistance: v = toKey((EntityDistance)s.cap); break;
        case TuneKnob::ObjectDetail:   v = toKey((ObjectDetail)s.cap); break;
        case TuneKnob::Ao:             v = toKey((AoQuality)s.cap); break;
        case TuneKnob::Lights:         v = toKey((LightQuality)s.cap); break;
        default: break;
    }
    return std::string(tuneKnobName(s.knob)) + " " + v;
}

} // namespace

void LadderSweep::start(u32 steps) {
    active_   = true;
    finished_ = false;
    timed_    = true;
    steps_    = steps;
    depth_    = 0;
    round_    = 0;
    sliceFrames_ = 0;
    sliceGood_   = 0;
    quiet_       = 0;
    sliceT_      = 0.f;
    ms_.assign(steps + 1u, {});
    for (auto& r : roundMs_) r.assign(steps + 1u, {});
}

bool LadderSweep::tick(f32 dt, f32 ms, bool timed, bool busy) {
    if (!active_) return false;

    sliceT_ += dt;
    ++sliceFrames_;
    // Разгон выбрасываем; кадры догрузки мира — тоже: они дороже
    // обычного, и цена догрузки досталась бы ступени, на которой мир
    // как раз дорос до своей дальности. Их замер приходит позже на
    // отставание — столько кадров после догрузки тоже не в счёт.
    if (busy) quiet_ = WARMUP_FRAMES;
    const bool settled = quiet_ == 0;
    if (quiet_ > 0) --quiet_;
    if (sliceFrames_ > WARMUP_FRAMES && settled && ms > 0.f) {
        ms_[depth_].push_back(ms);
        roundMs_[round_][depth_].push_back(ms);
        ++sliceGood_;
        if (!timed) timed_ = false;
    }
    const bool enough = sliceT_ >= SLICE_SEC && sliceGood_ >= SLICE_FRAMES;
    if (!enough && sliceT_ < SLICE_MAX_SEC) return false;

    sliceT_ = 0.f;
    sliceFrames_ = 0;
    sliceGood_ = 0;
    // Змейка: чётный круг — вниз по лестнице, нечётный — обратно. На
    // повороте глубина та же и меряется ещё раз.
    const bool down = (round_ % 2u) == 0u;
    if (down && depth_ < steps_) { ++depth_; return false; }
    if (!down && depth_ > 0)     { --depth_; return false; }
    ++round_;
    if (round_ < ROUNDS) return false;

    active_   = false;
    finished_ = true;
    depth_    = 0;
    return true;
}

f32 LadderSweep::medianMs(u32 d) const {
    return d < ms_.size() ? median(ms_[d]) : 0.f;
}

f32 LadderSweep::roundMedianMs(u32 d, u32 r) const {
    return r < ROUNDS && d < roundMs_[r].size() ? median(roundMs_[r][d]) : 0.f;
}

u32 LadderSweep::samples(u32 d) const {
    return d < ms_.size() ? (u32)ms_[d].size() : 0u;
}

std::vector<u32> LadderSweep::costlier() const {
    std::vector<u32> out;
    for (u32 d = 1; d < (u32)ms_.size(); ++d) {
        auto costlierThan = [](f32 cur, f32 prev) {
            return prev > 0.f && cur > 0.f && cur > prev * (1.f + NOISE_FRAC) + NOISE_MS;
        };
        u32 compared = 0, worse = 0;
        for (u32 r = 0; r < ROUNDS; ++r) {
            const f32 prev = roundMedianMs(d - 1, r), cur = roundMedianMs(d, r);
            if (prev <= 0.f || cur <= 0.f) continue;
            ++compared;
            if (costlierThan(cur, prev)) ++worse;
        }
        // Ни в одном круге обе не померены (отрезки закрылись по
        // SLICE_MAX_SEC в догрузку мира) — сравнить общие медианы, а не
        // молча счесть «не дороже».
        if (compared > 0 ? worse == compared : costlierThan(medianMs(d), medianMs(d - 1)))
            out.push_back(d);
    }
    return out;
}

std::vector<u32> LadderSweep::unmeasured() const {
    std::vector<u32> out;
    for (u32 d = 0; d < (u32)ms_.size(); ++d)
        if (ms_[d].size() < SLICE_FRAMES) out.push_back(d);
    return out;
}

void LadderSweep::report(const std::vector<config::TuneStep>& ladder) const {
    LOGI("развёртка лестницы: время кадра %s на каждой глубине, медиана; ступеней: %u, "
         "кругов змейкой: %u", timed_ ? "по меткам GPU" : "(интервал кадра)", steps_, ROUNDS);
    // Медианы по кругам: по ним решается «дороже» (costlier).
    auto rounds = [&](u32 d) {
        std::string out;
        char buf[16];
        for (u32 r = 0; r < ROUNDS; ++r) {
            std::snprintf(buf, sizeof buf, "%s%.1f", r ? "/" : "", (double)roundMedianMs(d, r));
            out += buf;
        }
        return out;
    };
    const f32 base = medianMs(0);
    LOGI("  %2u  %-24s %7.2f мс   (кадров %u, круги %s)", 0u, "выбранная графика",
         (double)base, samples(0), rounds(0).c_str());
    for (u32 d = 1; d <= steps_ && d <= (u32)ladder.size(); ++d) {
        const f32 cur = medianMs(d), prev = medianMs(d - 1);
        LOGI("  %2u  %-24s %7.2f мс   %+6.2f к предыдущей, %3.0f%% выбранной (кадров %u, круги %s)",
             d, stepText(ladder[d - 1]).c_str(), (double)cur, (double)(cur - prev),
             base > 0.f ? (double)(cur / base * 100.f) : 0.0, samples(d), rounds(d).c_str());
    }
    if (passed()) {
        LOGI("развёртка лестницы: каждая ступень не дороже предыдущей (шум до %.0f%% + %.2f мс"
             " в каждом круге)", (double)(NOISE_FRAC * 100.f), (double)NOISE_MS);
        return;
    }
    auto names = [&](const std::vector<u32>& ds) {
        std::string list;
        for (u32 d : ds) {
            if (!list.empty()) list += ", ";
            list += std::to_string(d) + " (" +
                    (d == 0 || d > (u32)ladder.size() ? std::string("выбранная графика")
                                                      : stepText(ladder[d - 1])) + ")";
        }
        return list;
    };
    if (const std::vector<u32> gaps = unmeasured(); !gaps.empty())
        LOGE("развёртка лестницы: ПРОВАЛ — нет замера (меньше %u годных кадров): %s",
             SLICE_FRAMES, names(gaps).c_str());
    if (const std::vector<u32> bad = costlier(); !bad.empty())
        LOGE("развёртка лестницы: ПРОВАЛ — дороже предыдущей: %s", names(bad).c_str());
}

} // namespace render
