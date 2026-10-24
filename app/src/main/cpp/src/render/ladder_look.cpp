/**
 * @file ladder_look.cpp
 * @brief Рендер: заметность ступеней лестницы графики — насколько
 *        меняется кадр от каждой.
 */
#include "ladder_look.h"
#include "ladder_sweep.h"
#include "../core/log.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace render {

namespace {

/// Снимок «контрольный повтор»: ступени у него нет, как у выбранной.
constexpr i32 CONTROL = -2;

std::vector<u8> rgbOf(const std::vector<u8>& rgba, u32 w, u32 h) {
    std::vector<u8> out((usize)w * h * 3);
    for (usize i = 0, n = (usize)w * h; i < n; ++i) {
        out[i * 3 + 0] = rgba[i * 4 + 0];
        out[i * 3 + 1] = rgba[i * 4 + 1];
        out[i * 3 + 2] = rgba[i * 4 + 2];
    }
    return out;
}

/// Доля точек, у которых хоть один канал сдвинулся на DELTA и больше, %.
f32 changedShare(const std::vector<u8>& a, const std::vector<u8>& b) {
    if (a.empty() || a.size() != b.size()) return 100.f;
    usize changed = 0;
    for (usize i = 0; i < a.size(); i += 3) {
        const u32 d = std::max({ (u32)std::abs((i32)a[i] - (i32)b[i]),
                                 (u32)std::abs((i32)a[i + 1] - (i32)b[i + 1]),
                                 (u32)std::abs((i32)a[i + 2] - (i32)b[i + 2]) });
        if (d >= LadderLook::DELTA) ++changed;
    }
    return (f32)((f64)changed * 100.0 / (f64)(a.size() / 3));
}

/// Доля точек, заметно изменившихся «на глаз»: разница кадров,
/// усреднённая окном BLUR x BLUR, — так телефон на расстоянии руки
/// видит глаз: сдвиг края на точку (сглаживание, разрешение) гаснет, а
/// размытие, пропавшая тень, облако, дальний край мира — остаются.
/// Порог — тот же DELTA по любому каналу.
f32 changedToEye(const std::vector<u8>& a, const std::vector<u8>& b, u32 w, u32 h) {
    constexpr i32 R = (i32)LadderLook::BLUR / 2;
    if (a.empty() || a.size() != b.size() || w <= 2 * (u32)R || h <= 2 * (u32)R) return 100.f;
    usize changed = 0, total = 0;
    for (i32 y = R; y < (i32)h - R; ++y)
        for (i32 x = R; x < (i32)w - R; ++x) {
            i32 sum[3] = {};
            for (i32 dy = -R; dy <= R; ++dy)
                for (i32 dx = -R; dx <= R; ++dx) {
                    const usize i = ((usize)(y + dy) * w + (usize)(x + dx)) * 3;
                    for (u32 c = 0; c < 3; ++c) sum[c] += (i32)a[i + c] - (i32)b[i + c];
                }
            constexpr i32 AREA = (2 * R + 1) * (2 * R + 1);
            u32 d = 0;
            for (u32 c = 0; c < 3; ++c) d = std::max(d, (u32)(std::abs(sum[c]) / AREA));
            if (d >= LadderLook::DELTA) ++changed;
            ++total;
        }
    return total ? (f32)((f64)changed * 100.0 / (f64)total) : 100.f;
}

} // namespace

void LadderLook::start(const std::vector<config::TuneStep>& ladder, u32 scenes) {
    ladder_ = ladder;
    scenes_ = std::clamp(scenes, 1u, SCENES_MAX);
    plan_.clear();
    plan_.push_back({ -1, -1 });
    // Ступени — по параметрам, в порядке их первой ступени: цепочка
    // параметра снимается подряд, и дальность прорисовки догружает мир
    // только на своих звеньях. Частицы — после контрольного повтора.
    std::vector<config::TuneKnob> knobs;
    for (const config::TuneStep& st : ladder_)
        if (std::find(knobs.begin(), knobs.end(), st.knob) == knobs.end()) knobs.push_back(st.knob);
    auto chainOf = [&](config::TuneKnob k) {
        i32 before = 0;
        for (u32 i = 0; i < (u32)ladder_.size(); ++i) {
            if (ladder_[i].knob != k) continue;
            plan_.push_back({ (i32)i, before });
            before = (i32)plan_.size() - 1;
        }
    };
    for (config::TuneKnob k : knobs)
        if (k != config::TuneKnob::Particles) chainOf(k);
    plan_.push_back({ CONTROL, 0 });
    chainOf(config::TuneKnob::Particles);

    active_   = true;
    finished_ = false;
    failed_   = false;
    scene_    = 0;
    changed_.assign(scenes_, std::vector<f32>(ladder_.size(), -1.f));
    eye_.assign(scenes_, std::vector<f32>(ladder_.size(), -1.f));
    unsettled_.assign(scenes_, std::vector<bool>(ladder_.size(), false));
    noise_.assign(scenes_, -1.f);
    beginScene();
}

void LadderLook::beginScene() {
    sceneStart_ = true;
    warming_  = true;
    warmT_    = 0.f;
    shot_     = 0;
    frames_   = 0;
    quiet_    = 0;
    shotT_    = 0.f;
    hurried_  = false;
    base_.clear();
    prev_.clear();
}

config::GraphicsSettings LadderLook::settings(const config::GraphicsSettings& chosen) const {
    if (!active_ || warming_ || shot_ >= plan_.size() || plan_[shot_].rung < 0) return chosen;
    // Ступень и звенья её параметра до неё — поверх выбранной графики.
    const u32 r = (u32)plan_[shot_].rung;
    std::vector<config::TuneStep> chain;
    for (u32 i = 0; i <= r; ++i)
        if (ladder_[i].knob == ladder_[r].knob) chain.push_back(ladder_[i]);
    return config::tuned(chosen, chain, (u32)chain.size());
}

bool LadderLook::wantShot(f32 dt, bool busy) {
    if (!active_) return false;
    if (warming_) {
        warmT_ += dt;
        if (warmT_ >= WARM_SEC) warming_ = false;
        return false;
    }
    ++frames_;
    shotT_ += dt;
    quiet_ = busy ? 0u : quiet_ + 1u;
    if (frames_ >= QUIET_FRAMES && quiet_ >= QUIET_FRAMES) return true;
    if (shotT_ < SHOT_MAX_SEC) return false;
    hurried_ = true;
    return true;
}

bool LadderLook::addShot(const std::vector<u8>& rgba, u32 w, u32 h) {
    if (!active_ || warming_ || shot_ >= plan_.size() || rgba.size() < (usize)w * h * 4)
        return false;
    std::vector<u8> rgb = rgbOf(rgba, w, h);
    const Shot& st = plan_[shot_];
    if (shot_ == 0) {
        base_ = rgb;
        w_ = w;
        h_ = h;
    } else if (st.rung == CONTROL) {
        noise_[scene_] = changedShare(base_, rgb);
    } else {
        const std::vector<u8>& ref = st.before == 0 ? base_ : prev_;
        changed_[scene_][(u32)st.rung] = changedShare(ref, rgb);
        eye_[scene_][(u32)st.rung]     = changedToEye(ref, rgb, w, h);
        unsettled_[scene_][(u32)st.rung] = hurried_;
    }
    // Следующее звено той же цепочки сравнивается с этим снимком.
    if (shot_ + 1 < plan_.size() && plan_[shot_ + 1].before == (i32)shot_) prev_ = std::move(rgb);

    ++shot_;
    frames_  = 0;
    quiet_   = 0;
    shotT_   = 0.f;
    hurried_ = false;
    if (shot_ < plan_.size()) return false;
    if (++scene_ < scenes_) {
        beginScene();
        return false;
    }
    active_   = false;
    finished_ = true;
    return true;
}

void LadderLook::fail(const char* why) {
    LOGE("заметность лестницы: ПРОВАЛ — %s; таблицы нет", why);
    active_   = false;
    finished_ = true;
    failed_   = true;
}

std::string LadderLook::shotName() const {
    char num[16];
    std::snprintf(num, sizeof num, "s%u-%02u-", scene_ + 1, shot_);
    if (shot_ >= plan_.size()) return std::string(num) + "none";
    if (plan_[shot_].rung == CONTROL) return std::string(num) + "chosen-again";
    if (plan_[shot_].rung < 0) return std::string(num) + "chosen";
    std::string t = ladderStepText(ladder_[(u32)plan_[shot_].rung]);
    for (char& c : t) {
        if (c == ' ') c = '-';
        else if (c == '%') c = 'p';
    }
    return std::string(num) + t;
}

f32 LadderLook::changedPct(u32 s, u32 rung) const {
    return s < changed_.size() && rung < changed_[s].size() ? changed_[s][rung] : -1.f;
}

f32 LadderLook::eyePct(u32 s, u32 rung) const {
    return s < eye_.size() && rung < eye_[s].size() ? eye_[s][rung] : -1.f;
}

f32 LadderLook::maxPct(u32 rung) const {
    f32 m = -1.f;
    for (u32 s = 0; s < scenes_; ++s) m = std::max(m, changedPct(s, rung));
    return m;
}

bool LadderLook::unsettled(u32 s, u32 rung) const {
    return s < unsettled_.size() && rung < unsettled_[s].size() && unsettled_[s][rung];
}

bool LadderLook::seenIn(u32 s, u32 rung) const {
    return changedPct(s, rung) >= UNSEEN_PCT && !unsettled(s, rung);
}

std::vector<std::pair<u32, u32>> LadderLook::misordered() const {
    std::vector<std::pair<u32, u32>> out;
    const u32 n = (u32)ladder_.size();
    for (u32 i = 0; i < n; ++i)
        for (u32 j = i + 1; j < n; ++j) {
            // Звенья одного параметра идут по порядку его значений, а
            // дальность и существа — в конце при любой заметности.
            if (ladder_[j].knob == ladder_[i].knob || config::tuneKnobIsSight(ladder_[i].knob) ||
                config::tuneKnobIsSight(ladder_[j].knob))
                continue;
            // Однозначно — только если ранняя заметнее во всех сценах,
            // и хоть в одной она вообще видна.
            bool always = true, anywhere = false;
            for (u32 s = 0; s < scenes_ && always; ++s) {
                if (unsettled(s, i) || unsettled(s, j)) { always = false; break; }
                const f32 a = std::max(changedPct(s, i), 0.f), b = std::max(changedPct(s, j), 0.f);
                anywhere |= a >= UNSEEN_PCT;
                always = a > b * (1.f + ORDER_SLACK_FRAC) + ORDER_SLACK_PCT;
            }
            if (always && anywhere) out.push_back({ i, j });
        }
    return out;
}

bool LadderLook::passed() const {
    if (failed_ || !finished_) return false;
    for (u32 s = 0; s < scenes_; ++s) {
        if (noise_[s] < 0.f || noise_[s] > NOISE_PCT) return false;
        for (u32 i = 0; i < (u32)ladder_.size(); ++i)
            if (changed_[s][i] < 0.f || unsettled_[s][i]) return false;
    }
    return misordered().empty();
}

void LadderLook::report() const {
    if (failed_) return;
    LOGI("заметность лестницы: доля точек кадра, сдвинутых ступенью на %u из 255 и больше "
         "(в скобках — «на глаз», после размытия %ux%u; в конце — наибольшая по сценам); "
         "ступеней: %zu, сцен: %u, кадр %ux%u",
         DELTA, BLUR, BLUR, ladder_.size(), scenes_, w_, h_);
    for (u32 i = 0; i < (u32)ladder_.size(); ++i) {
        std::string cells;
        char buf[48];
        for (u32 s = 0; s < scenes_; ++s) {
            const f32 c = changed_[s][i];
            if (c < 0.f) std::snprintf(buf, sizeof buf, "   не снята    ");
            else std::snprintf(buf, sizeof buf, " %5.2f (%5.2f)%s", (double)c,
                               (double)std::max(eyePct(s, i), 0.f), unsettled_[s][i] ? "!" : " ");
            cells += buf;
        }
        LOGI("  %2u  %-24s%s | %5.2f", i + 1, ladderStepText(ladder_[i]).c_str(), cells.c_str(),
             (double)std::max(maxPct(i), 0.f));
    }
    {
        std::string cells;
        char buf[32];
        for (u32 s = 0; s < scenes_; ++s) {
            std::snprintf(buf, sizeof buf, " %.3f", (double)noise_[s]);
            cells += buf;
        }
        LOGI("  контрольный повтор выбранной графики по сценам, %%:%s (шум не больше %.2f%%)",
             cells.c_str(), (double)NOISE_PCT);
    }

    if (passed()) {
        LOGI("заметность лестницы: ни одна ступень не заметнее более поздней во всех сценах "
             "(допуск %.0f%% + %.2f%% точек)", (double)(ORDER_SLACK_FRAC * 100.f),
             (double)ORDER_SLACK_PCT);
        return;
    }
    for (u32 s = 0; s < scenes_; ++s)
        if (noise_[s] < 0.f || noise_[s] > NOISE_PCT)
            LOGE("заметность лестницы: ПРОВАЛ — сцена %u шумит: повтор выбранной графики сдвинул "
                 "%.3f%% точек", s + 1, (double)noise_[s]);
    for (u32 s = 0; s < scenes_; ++s)
        for (u32 i = 0; i < (u32)ladder_.size(); ++i)
            if (changed_[s][i] < 0.f || unsettled_[s][i])
                LOGE("заметность лестницы: ПРОВАЛ — сцена %u, ступень %u (%s) %s", s + 1, i + 1,
                     ladderStepText(ladder_[i]).c_str(),
                     changed_[s][i] < 0.f ? "не снята" : "снята в догрузку мира");
    for (const auto& [a, b] : misordered())
        LOGE("заметность лестницы: ПРОВАЛ — ступень %u (%s) во всех сценах заметнее более поздней "
             "%u (%s)", a + 1, ladderStepText(ladder_[a]).c_str(), b + 1,
             ladderStepText(ladder_[b]).c_str());
}

} // namespace render
