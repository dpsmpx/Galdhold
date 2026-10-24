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

void LadderLook::start(const std::vector<config::TuneStep>& ladder) {
    ladder_ = ladder;
    plan_.clear();
    plan_.push_back({ -1, -1 });
    // Ступени — по параметрам, в порядке их первой ступени: цепочка
    // параметра снимается подряд, и дальность прорисовки догружает мир
    // только на своих звеньях.
    std::vector<config::TuneKnob> knobs;
    for (const config::TuneStep& s : ladder_)
        if (std::find(knobs.begin(), knobs.end(), s.knob) == knobs.end()) knobs.push_back(s.knob);
    for (config::TuneKnob k : knobs) {
        i32 before = 0;
        for (u32 i = 0; i < (u32)ladder_.size(); ++i) {
            if (ladder_[i].knob != k) continue;
            plan_.push_back({ (i32)i, before });
            before = (i32)plan_.size() - 1;
        }
    }
    plan_.push_back({ CONTROL, 0 });

    active_   = true;
    finished_ = false;
    failed_   = false;
    shot_     = 0;
    frames_   = 0;
    quiet_    = 0;
    shotT_    = 0.f;
    hurried_  = false;
    base_.clear();
    prev_.clear();
    w_ = h_ = 0;
    changed_.assign(ladder_.size(), -1.f);
    eye_.assign(ladder_.size(), -1.f);
    unsettled_.assign(ladder_.size(), false);
    noisePct_ = -1.f;
}

config::GraphicsSettings LadderLook::settings(const config::GraphicsSettings& chosen) const {
    if (!active_ || shot_ >= plan_.size() || plan_[shot_].rung < 0) return chosen;
    // Ступень и звенья её параметра до неё — поверх выбранной графики.
    const u32 r = (u32)plan_[shot_].rung;
    std::vector<config::TuneStep> chain;
    for (u32 i = 0; i <= r; ++i)
        if (ladder_[i].knob == ladder_[r].knob) chain.push_back(ladder_[i]);
    return config::tuned(chosen, chain, (u32)chain.size());
}

bool LadderLook::wantShot(f32 dt, bool busy) {
    if (!active_) return false;
    ++frames_;
    shotT_ += dt;
    quiet_ = busy ? 0u : quiet_ + 1u;
    if (frames_ >= QUIET_FRAMES && quiet_ >= QUIET_FRAMES) return true;
    if (shotT_ < SHOT_MAX_SEC) return false;
    hurried_ = true;
    return true;
}

bool LadderLook::addShot(const std::vector<u8>& rgba, u32 w, u32 h) {
    if (!active_ || shot_ >= plan_.size() || rgba.size() < (usize)w * h * 4) return false;
    std::vector<u8> rgb = rgbOf(rgba, w, h);
    const Shot& s = plan_[shot_];
    if (shot_ == 0) {
        base_ = rgb;
        w_ = w;
        h_ = h;
    } else if (s.rung == CONTROL) {
        noisePct_ = changedShare(base_, rgb);
    } else {
        const std::vector<u8>& ref = s.before == 0 ? base_ : prev_;
        changed_[(u32)s.rung] = changedShare(ref, rgb);
        eye_[(u32)s.rung] = changedToEye(ref, rgb, w, h);
        unsettled_[(u32)s.rung] = hurried_;
    }
    // Следующее звено той же цепочки сравнивается с этим снимком.
    if (shot_ + 1 < plan_.size() && plan_[shot_ + 1].before == (i32)shot_) prev_ = std::move(rgb);

    ++shot_;
    frames_  = 0;
    quiet_   = 0;
    shotT_   = 0.f;
    hurried_ = false;
    if (shot_ < plan_.size()) return false;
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

std::string LadderLook::shotName(u32 i) const {
    char num[8];
    std::snprintf(num, sizeof num, "%02u-", i);
    if (i >= plan_.size()) return std::string(num) + "none";
    if (plan_[i].rung == CONTROL) return std::string(num) + "chosen-again";
    if (plan_[i].rung < 0) return std::string(num) + "chosen";
    std::string t = ladderStepText(ladder_[(u32)plan_[i].rung]);
    for (char& c : t) {
        if (c == ' ') c = '-';
        else if (c == '%') c = 'p';
    }
    return std::string(num) + t;
}

f32 LadderLook::changedPct(u32 rung) const {
    return rung < changed_.size() ? changed_[rung] : -1.f;
}

bool LadderLook::unsettled(u32 rung) const {
    return rung < unsettled_.size() && unsettled_[rung];
}

std::vector<std::pair<u32, u32>> LadderLook::misordered() const {
    std::vector<std::pair<u32, u32>> out;
    auto seen = [&](u32 i) { return changed_[i] >= UNSEEN_PCT && !unsettled_[i]; };
    for (u32 i = 0; i < (u32)changed_.size(); ++i) {
        if (!seen(i)) continue;
        for (u32 j = i + 1; j < (u32)changed_.size(); ++j) {
            // Звенья одного параметра идут по порядку его значений.
            if (!seen(j) || ladder_[j].knob == ladder_[i].knob) continue;
            if (changed_[i] > changed_[j] * (1.f + ORDER_SLACK_FRAC) + ORDER_SLACK_PCT)
                out.push_back({ i, j });
        }
    }
    return out;
}

bool LadderLook::passed() const {
    if (failed_ || !finished_) return false;
    for (u32 i = 0; i < (u32)changed_.size(); ++i)
        if (changed_[i] < 0.f || unsettled_[i]) return false;
    return noisePct_ >= 0.f && noisePct_ <= NOISE_PCT && misordered().empty();
}

void LadderLook::report() const {
    if (failed_) return;
    LOGI("заметность лестницы: доля точек кадра, сдвинутых ступенью на %u из 255 и больше; "
         "ступеней: %zu, кадр %ux%u", DELTA, ladder_.size(), w_, h_);
    for (u32 i = 0; i < (u32)ladder_.size(); ++i) {
        const char* note = changed_[i] < 0.f            ? "  (не снята)"
                         : unsettled_[i]                 ? "  (мир догружался)"
                         : changed_[i] < UNSEEN_PCT      ? "  (в сцене не видно)"
                                                         : "";
        LOGI("  %2u  %-24s %6.2f%%  на глаз %6.2f%%%s", i + 1, ladderStepText(ladder_[i]).c_str(),
             (double)std::max(changed_[i], 0.f), (double)std::max(eye_[i], 0.f), note);
    }
    LOGI("  контрольный повтор выбранной графики: %.3f%% (шум не больше %.2f%%)",
         (double)noisePct_, (double)NOISE_PCT);

    // Порядок по заметности — подсказка, как переставить лестницу:
    // видимые по возрастанию, звенья параметра — в своём порядке.
    {
        std::vector<u32> order;
        for (u32 i = 0; i < (u32)ladder_.size(); ++i) order.push_back(i);
        std::stable_sort(order.begin(), order.end(), [&](u32 a, u32 b) {
            if (ladder_[a].knob == ladder_[b].knob) return a < b;
            return std::max(changed_[a], 0.f) < std::max(changed_[b], 0.f);
        });
        std::string list;
        for (u32 i : order) {
            if (!list.empty()) list += ", ";
            list += ladderStepText(ladder_[i]);
        }
        LOGI("заметность лестницы: от незаметного к заметному — %s", list.c_str());
    }

    if (passed()) {
        LOGI("заметность лестницы: каждая видимая ступень не заметнее более поздней (допуск %.0f%% + "
             "%.2f%% точек)", (double)(ORDER_SLACK_FRAC * 100.f), (double)ORDER_SLACK_PCT);
        return;
    }
    if (noisePct_ < 0.f || noisePct_ > NOISE_PCT)
        LOGE("заметность лестницы: ПРОВАЛ — замер шумит: повтор выбранной графики сдвинул %.3f%% точек",
             (double)noisePct_);
    for (u32 i = 0; i < (u32)ladder_.size(); ++i)
        if (changed_[i] < 0.f || unsettled_[i])
            LOGE("заметность лестницы: ПРОВАЛ — ступень %u (%s) %s", i + 1,
                 ladderStepText(ladder_[i]).c_str(), changed_[i] < 0.f ? "не снята" : "снята в догрузку мира");
    for (const auto& [a, b] : misordered())
        LOGE("заметность лестницы: ПРОВАЛ — ступень %u (%s, %.2f%%) заметнее более поздней %u (%s, %.2f%%)",
             a + 1, ladderStepText(ladder_[a]).c_str(), (double)changed_[a], b + 1,
             ladderStepText(ladder_[b]).c_str(), (double)changed_[b]);
}

} // namespace render
