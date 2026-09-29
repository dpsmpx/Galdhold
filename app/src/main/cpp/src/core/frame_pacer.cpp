/**
 * @file frame_pacer.cpp
 * @brief Ядро: ограничение частоты кадров и просьба к экрану о частоте.
 */
#include "frame_pacer.h"
#include "log.h"
#include <chrono>
#include <cstdint>
#include <thread>

namespace core {

namespace {

f64 nowSec() {
    using namespace std::chrono;
    return duration<f64>(steady_clock::now().time_since_epoch()).count();
}

} // namespace

void FramePacer::setCap(u32 fps) {
    if (fps == cap_) return;
    cap_ = fps;
    deadline_ = 0.0;
}

f64 FramePacer::nextDeadline(f64 prevDeadline, f64 now, f64 period) {
    const f64 next = prevDeadline + period;
    if (prevDeadline <= 0.0 || now > next + period) return now;
    return next;
}

f32 FramePacer::wait() {
    if (cap_ == 0) { deadline_ = 0.0; return 0.f; }
    const f64 period = 1.0 / (f64)cap_;
    const f64 now = nowSec();
    deadline_ = nextDeadline(deadline_, now, period);
    if (deadline_ <= now) return 0.f;
    std::this_thread::sleep_for(std::chrono::duration<f64>(deadline_ - now));
    return (f32)((nowSec() - now) * 1000.0);
}

} // namespace core
