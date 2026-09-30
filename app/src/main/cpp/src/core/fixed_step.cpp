/**
 * @file fixed_step.cpp
 * @brief Часы фиксированного такта симуляции.
 */
#include "fixed_step.h"
#include <cmath>

namespace core {

FixedStep::FixedStep(u32 hz, u32 maxSteps)
    : step_(1.f / (f32)(hz ? hz : DEFAULT_HZ)),
      maxSteps_(maxSteps ? maxSteps : 1) {}

u32 FixedStep::advance(f32 frameDt) {
    // Сравнение с NaN ложно, поэтому проверка — именно в таком виде:
    // отрицательное, нулевое, бесконечное и нечисловое время
    // отсекаются одним условием. Не std::isfinite: сборка для
    // устройства идёт с -ffast-math, и там компилятор вправе считать
    // её всегда истинной. Кадр длиннее часа — тоже не время кадра.
    if (frameDt > 0.f && frameDt < 3600.f) acc_ += frameDt;

    u32 n = (u32)(acc_ / step_);
    if (n > maxSteps_) {
        // Застряли: выполняем предел и забываем остальное целиком.
        // Остаток от деления оставлять нельзя — через кадр он опять
        // упрётся в предел.
        n = maxSteps_;
        acc_ = std::fmod(acc_, step_);
    } else {
        acc_ -= (f32)n * step_;
    }
    // Вычитание во float может оставить крошечный минус или ровно
    // такт; ни то ни другое не должно доживать до следующего кадра.
    if (acc_ < 0.f) acc_ = 0.f;
    if (acc_ >= step_) acc_ = std::fmod(acc_, step_);

    ticks_ += n;
    return n;
}

f32 FixedStep::alpha() const {
    const f32 a = acc_ / step_;
    return a < 0.f ? 0.f : (a > 1.f ? 1.f : a);
}

} // namespace core
