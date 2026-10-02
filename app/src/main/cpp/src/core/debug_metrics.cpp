/**
 * @file debug_metrics.cpp
 * @brief Ядро движка: замеры для окна отладки.
 */
#include "debug_metrics.h"
#include <chrono>
#include <cmath>
#include <mutex>

namespace dbg {

Level classify(f32 value, const Threshold& t) {
    if (!t.active() || !std::isfinite(value)) return Level::Normal;
    if (t.lowIsBad) {
        if (value <= t.crit) return Level::Critical;
        if (value <= t.warn) return Level::Warning;
        return Level::Normal;
    }
    if (value >= t.crit) return Level::Critical;
    if (value >= t.warn) return Level::Warning;
    return Level::Normal;
}

// ------------------------------------------------------------
// Накопитель
// ------------------------------------------------------------

void Accum::add(f32 v, f64 at) {
    // Не число в среднее не идёт: одно такое значение сделало бы
    // нечисловым всё окно, а показывать «NaN» вместо замера — хуже, чем
    // пропустить одно значение.
    if (!std::isfinite(v)) return;
    if (count == 0) { min = v; max = v; }
    else {
        if (v < min) min = v;
        if (v > max) max = v;
    }
    sum += v;
    ++count;
    ++total;
    // Последнее — по времени, а не по порядку вызовов: значения из
    // разных потоков могут прийти не в том порядке, в каком случились.
    if (at >= lastAt) { last = v; lastAt = at; }
}

void Accum::merge(const Accum& o) {
    if (o.count > 0) {
        if (count == 0) { min = o.min; max = o.max; }
        else {
            if (o.min < min) min = o.min;
            if (o.max > max) max = o.max;
        }
        sum += o.sum;
        count += o.count;
    }
    if (o.lastAt >= lastAt) { last = o.last; lastAt = o.lastAt; }
    if (o.total > total) total = o.total;
}

Stat Accum::stat(f64 window) const {
    Stat s;
    s.count  = count;
    s.sum    = sum;
    s.last   = last;
    s.lastAt = lastAt;
    s.total  = total;
    if (count > 0) {
        s.avg = (f32)(sum / (f64)count);
        s.min = min;
        s.max = max;
    }
    s.rate = window > 0.0 ? (f32)((f64)count / window) : 0.f;
    return s;
}

void Accum::resetWindow() {
    sum = 0.0;
    min = max = 0.f;
    count = 0;
}

// ------------------------------------------------------------
// Сборщик
// ------------------------------------------------------------

f64 now() {
    static const auto start = std::chrono::steady_clock::now();
    return std::chrono::duration<f64>(std::chrono::steady_clock::now() - start).count();
}

void Collector::addAt(u32 id, f32 value, f64 at) {
    if (id >= CAPACITY) return;
    Slot& s = slots_[id];
    std::lock_guard lk(s.m);
    s.acc.add(value, at);
}

bool Collector::tick(f64 t) {
    if (!due(t)) return false;
    snapshotNow(t);
    return true;
}

void Collector::snapshotNow(f64 t) {
    const f64 window = t - windowStart_;
    for (u32 i = 0; i < CAPACITY; ++i) {
        Slot& s = slots_[i];
        {
            std::lock_guard lk(s.m);
            closed_[i] = s.acc;
            s.acc.resetWindow();
        }
        snap_.stats[i] = closed_[i].stat(window);
    }
    snap_.at = t;
    snap_.window = window;
    ++snap_.seq;
    windowStart_ = t;
}

const Accum& Collector::lastWindow(u32 id) const {
    static const Accum none{};
    return id < CAPACITY ? closed_[id] : none;
}

void Collector::reset(f64 t) {
    for (u32 i = 0; i < CAPACITY; ++i) {
        std::lock_guard lk(slots_[i].m);
        slots_[i].acc = Accum{};
        closed_[i] = Accum{};
    }
    snap_ = Snapshot{};
    windowStart_ = t;
}

Collector& metrics() {
    static Collector c;
    return c;
}

} // namespace dbg
