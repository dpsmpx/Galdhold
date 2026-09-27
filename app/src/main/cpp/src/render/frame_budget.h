/**
 * @file frame_budget.h
 * @brief Рендер: решения по замеру кадра — пресет Auto и динамическое разрешение.
 *
 * Обе вещи отвечают на один вопрос — успевает ли GPU в бюджет кадра —
 * и обе обязаны отвечать на него спокойно: по окну замеров, а не по
 * одному кадру, и с зазором между порогами вверх и вниз. Иначе
 * картинка дёргается туда-сюда быстрее, чем игрок успевает понять,
 * что происходит.
 *
 * Здесь только логика: ни Vulkan, ни часов. Время приходит снаружи
 * (dt), замер тоже — поэтому всё это проверяется тестами кадр за
 * кадром.
 */
#pragma once
#include "../core/types.h"
#include "../config/graphics.h"
#include <vector>

namespace render {

/// Бюджет кадра, мс, для частоты кадров из настроек: предел, если он
/// задан, и 60 кадров, если нет (Auto, Unlimited).
f32 frameBudgetMs(config::FrameRate f);

/// Пресет Auto: какой уровень качества держать.
///
/// Меряет время GPU по окнам в несколько секунд. Медиана окна выше
/// DOWN_FRAC бюджета — уровень вниз; ниже UP_FRAC — вверх, но только
/// если с этого уровня ещё не спускались в этой сессии: иначе игра
/// качалась бы между двумя уровнями вечно. После каждой смены —
/// пауза на прогрев: новые конвейеры и цели кадра первые кадры
/// стоят дороже обычного.
///
/// Кадры, помеченные busy (догрузка мира, меню, смена настроек), в
/// замер не идут: мерить надо игру, а не загрузку.
class AutoQuality {
public:
    static constexpr f32 WARMUP_SEC = 5.f;    ///< после старта и после смены
    static constexpr f32 WINDOW_SEC = 4.f;    ///< окно замера
    static constexpr f32 DOWN_FRAC  = 0.92f;  ///< медиана выше — вниз
    static constexpr f32 UP_FRAC    = 0.55f;  ///< ниже — можно вверх
    static constexpr u32 MAX_CHANGES = 4;     ///< за сессию

    void reset(config::QualityLevel start);
    /// Один кадр. gpuMs — время GPU по меткам; canGoUp = false, когда
    /// меток нет и замер — это интервал кадра (он упирается в экран и
    /// о запасе ничего не говорит). true — уровень только что сменился.
    bool addFrame(f32 gpuMs, f32 budgetMs, f32 dt, bool busy, bool canGoUp = true);

    config::QualityLevel level() const { return level_; }
    u32 changes() const { return changes_; }
    /// Медиана последнего закрытого окна, мс; 0 — окон ещё не было.
    f32 lastMedianMs() const { return lastMedian_; }

private:
    config::QualityLevel level_ = config::QualityLevel::Medium;
    bool  cameDown_[(u32)config::QualityLevel::Count] = {};
    f32   warm_ = 0.f;
    f32   window_ = 0.f;
    u32   changes_ = 0;
    f32   lastMedian_ = 0.f;
    std::vector<f32> samples_;
};

/// Динамическое разрешение: внутренний масштаб между min и max.
///
/// Сглаженное время GPU сравнивается с целью (доля бюджета). Выше
/// цели больше чем на HIGH_BAND — масштаб вниз настолько, насколько
/// нужно (цена кадра почти пропорциональна числу пикселей, то есть
/// квадрату масштаба), но не больше MAX_STEP_DOWN за раз; ниже цели
/// больше чем на LOW_BAND — вверх на STEP_UP. Решение — не чаще
/// PERIOD_SEC: так цель кадра не дрожит от кадра к кадру.
class DynamicResolution {
public:
    static constexpr f32 PERIOD_SEC    = 0.5f;
    static constexpr f32 SMOOTH_SEC    = 0.4f;   ///< постоянная сглаживания
    static constexpr f32 HIGH_BAND     = 1.05f;
    static constexpr f32 LOW_BAND      = 0.80f;
    static constexpr i32 STEP_UP       = 5;
    static constexpr i32 MAX_STEP_DOWN = 15;

    /// Пределы, %, и цель — доля бюджета кадра.
    void configure(i32 minPct, i32 maxPct, f32 targetFrac);
    /// Цель Balanced и Performance.
    static f32 targetFrac(config::DynamicResolution mode);

    /// Кадр: возвращает масштаб, %, которым рисовать СЛЕДУЮЩИЙ кадр.
    i32 update(f32 gpuMs, f32 budgetMs, f32 dt);

    i32 scale() const { return scale_; }
    i32 minPct() const { return min_; }
    i32 maxPct() const { return max_; }
    f32 smoothedMs() const { return smooth_; }
    u32 adjustments() const { return adjustments_; }

private:
    i32 min_ = 100, max_ = 100, scale_ = 100;
    f32 target_ = 0.85f;
    f32 smooth_ = 0.f;
    f32 sinceChange_ = 0.f;
    bool primed_ = false;
    u32 adjustments_ = 0;
};

} // namespace render
