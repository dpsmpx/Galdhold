/**
 * @file frame_budget.h
 * @brief Рендер: решения по замеру кадра — автонастройка и динамическое разрешение.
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

/// Бюджет кадра, мс, для цели частоты кадров (config::framePacing);
/// цель не задана — 60 кадров.
f32 frameBudgetMs(f32 targetFps);

/// Не меньше 30 кадров на любом устройстве (Р15, решение автора
/// 3 октября 2026): бюджет стража кадра, мс.
constexpr f32 FLOOR_FPS = 30.f;
constexpr f32 FLOOR_BUDGET_MS = 1000.f / FLOOR_FPS;

/// Автонастройка: на сколько ступеней лестницы (config::tuneLadder)
/// снизить выбранную графику, чтобы кадр укладывался в бюджет.
///
/// Меряет время кадра окнами. Медиана окна (у стража 30 кадров —
/// среднее, см. setFloorRule) выше DOWN_FRAC бюджета —
/// вниз: на ступень, а когда кадр тяжелее бюджета намного — сразу на
/// две-три, чтобы слабое устройство не ждало минуту, пока лестница
/// пройдена по одной ступени. Ниже UP_FRAC — запас; держится UP_HOLD_SEC
/// — ступень назад, к выбранному. Назад — только туда, откуда в этой
/// сессии ещё не спускались: иначе игра качалась бы между двумя
/// ступенями вечно. После каждой смены — прогрев: новые конвейеры и
/// цели кадра первые кадры стоят дороже обычного.
///
/// Кадры, помеченные busy (догрузка мира, меню, смена настроек), в
/// замер не идут: мерить надо игру, а не загрузку.
class AutoTune {
public:
    static constexpr f32 WARMUP_SEC  = 3.f;    ///< после старта и после смены
    static constexpr f32 WINDOW_SEC  = 2.f;    ///< окно замера
    static constexpr f32 UP_HOLD_SEC = 8.f;    ///< столько запас держится до шага назад
    static constexpr f32 DOWN_FRAC   = 0.95f;  ///< медиана выше — вниз
    /// То же для интервала показанных кадров. Интервал упирается в
    /// предел частоты и в экран и при них равен бюджету — нехватку
    /// видно только заметно сверх него: иначе программный предел и
    /// синхронизация с экраном читались бы как нехватка, и графика
    /// сползала бы до низа лестницы.
    static constexpr f32 INTERVAL_DOWN_FRAC = 1.05f;
    /// Страж 30 кадров (Р15, setFloorRule) судит не медиану интервала, а
    /// среднее за окно: Р15 обещает кадры в секунду, а это и есть время
    /// на кадр. Медиана слепа к долгим кадрам, пока их меньше половины:
    /// на экране 60 Гц 70% кадров по 33 мс и 30% по 50 мс — 26 кадров в
    /// секунду при медиане 33 мс (журнал Redmi Note 13, 5 октября 2026).
    /// Допуск — только на шум замера: при синхронизации с экраном ровные
    /// 30 кадров — ровно 33,3 мс, а выбора предела 30 у игрока больше нет
    /// (решение автора 6 октября 2026). Одиночный рывок графику не
    /// снижает: нехватка должна держаться FLOOR_CONFIRM_WINDOWS окон
    /// подряд. Прежнее среднее без 5% долгих кадров молчало при ровных
    /// 28–29 кадрах — обрезка снимала как раз долгие кадры недобора.
    static constexpr f32 FLOOR_DOWN_FRAC = 1.01f;
    static constexpr u32 FLOOR_CONFIRM_WINDOWS = 2;
    static constexpr f32 UP_FRAC     = 0.60f;  ///< ниже — запас
    static constexpr f32 TWO_STEPS   = 1.25f;  ///< медиана выше бюджета во столько — две ступени
    static constexpr f32 THREE_STEPS = 1.6f;   ///< во столько — три

    /// Страж 30 кадров (Р15): интервал судится средним за окно с
    /// допуском FLOOR_DOWN_FRAC, вниз — после FLOOR_CONFIRM_WINDOWS окон
    /// нехватки подряд. Задаётся при создании: AutoTune{FloorRule{}}.
    struct FloorRule {};
    AutoTune() = default;
    explicit AutoTune(FloorRule) : floorRule_(true) {}

    /// Начать с глубины depth из maxDepth возможных.
    void reset(u32 depth, u32 maxDepth);
    /// Один кадр. ms — время GPU по меткам или интервал показанного
    /// кадра (interval = true: вниз — только сверх INTERVAL_DOWN_FRAC).
    /// canGoUp = false — замер о запасе ничего не говорит (интервал,
    /// упёршийся в предел частоты или экран): только вниз. true —
    /// глубина только что сменилась.
    bool addFrame(f32 ms, f32 budgetMs, f32 dt, bool busy, bool canGoUp = true,
                  bool interval = false);

    u32 depth() const { return depth_; }
    u32 maxDepth() const { return maxDepth_; }
    u32 changes() const { return changes_; }
    /// Итог последнего закрытого окна, мс: медиана (время GPU или
    /// интервал) или средний интервал у стража; 0 — окон ещё не было.
    f32 lastWindowMs() const { return lastWindow_; }

private:
    u32   depth_ = 0;
    u32   maxDepth_ = 0;
    /// С какой глубины в этой сессии уже спускались: туда назад нельзя.
    std::vector<bool> leftDown_;
    f32   warm_ = 0.f;
    f32   window_ = 0.f;
    f32   headroom_ = 0.f;
    u32   changes_ = 0;
    f32   lastWindow_ = 0.f;
    std::vector<f32> samples_;
    bool  floorRule_ = false;   ///< страж 30 кадров (FloorRule)
    /// Окон нехватки подряд (страж).
    u32   shortWindows_ = 0;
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
