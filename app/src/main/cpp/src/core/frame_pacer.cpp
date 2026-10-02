/**
 * @file frame_pacer.cpp
 * @brief Ядро: ограничение частоты кадров и просьба к экрану о частоте.
 */
#include "frame_pacer.h"
#include "log.h"
#include <chrono>
#include <cstdint>
#include <thread>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <timeapi.h>
#endif

namespace core {

namespace {

f64 nowSec() {
    using namespace std::chrono;
    return duration<f64>(steady_clock::now().time_since_epoch()).count();
}

#if defined(_WIN32)
/// Сон на Windows. `Sleep` и `sleep_for` там просыпаются по шагу
/// системного таймера — 15,6 мс по умолчанию: предел 60 кадров спал бы
/// то 15,6, то 31,2 мс, и кадры шли бы рывками. Таймер высокого
/// разрешения (Windows 10 1803 и новее) будит с точностью до долей
/// миллисекунды и не трогает таймер всей системы. На старой системе его
/// нет — тогда шаг таймера на время сна сводится к 1 мс.
void sleepSec(f64 sec) {
    thread_local HANDLE timer = CreateWaitableTimerExW(
        nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (timer) {
        LARGE_INTEGER due;
        due.QuadPart = -(LONGLONG)(sec * 1e7);   // шаг 100 нс, минус — от «сейчас»
        if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
            WaitForSingleObject(timer, INFINITE);
            return;
        }
    }
    timeBeginPeriod(1);
    Sleep((DWORD)(sec * 1000.0 + 0.5));
    timeEndPeriod(1);
}
#else
void sleepSec(f64 sec) {
    std::this_thread::sleep_for(std::chrono::duration<f64>(sec));
}
#endif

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
    sleepSec(deadline_ - now);
    return (f32)((nowSec() - now) * 1000.0);
}

} // namespace core
