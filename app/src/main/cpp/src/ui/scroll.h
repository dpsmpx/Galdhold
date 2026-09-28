/**
 * @file scroll.h
 * @brief Интерфейс: immediate-mode UI поверх Vulkan, HUD, меню.
 */
#pragma once
#include "../core/types.h"
#include <cmath>

namespace ui {

/// Скролл для списков (крафт, торговля, квесты, чат).
///
/// Хранит смещение в "пикселях контента", максимальное значение,
/// скорость для инерции. На вход — только положения пальца; время
/// идёт через `tick`.
///
/// Инерция считалась так: `velocity = -dy / 0.016`, где `dy` — ВЕСЬ
/// путь пальца от начала жеста, а не последний шаг. Свайп на полтора
/// сантиметра давал десятки тысяч точек в секунду, и при отпускании
/// список уезжал до упора — что вверх, что вниз, с какой скоростью
/// ни веди: середина длинного списка ремесла пальцем была
/// недостижима.
///
/// Теперь скорость — по следу пальца за последние `FLING_WINDOW`
/// секунд, со временем кадров: остановил палец и отпустил — список
/// стоит, где оставили; смахнул — едет, но не дальше полутора
/// высот окна и с затуханием, от частоты кадров не зависящим.
struct Scroll {
    f32 offset      = 0.f;   // текущее смещение в пикселях
    f32 maxOffset   = 0.f;   // верхняя граница (зависит от контента)
    f32 viewport    = 0.f;   // высота видимой части (для предела броска)
    f32 velocity    = 0.f;   // для инерции, пикселей в секунду
    f32 friction    = 5.f;   // затухание: скорость падает в e раз за 1/friction с
    f32 minVelocity = 4.f;   // порог остановки

    /// След пальца, по которому считается скорость броска.
    static constexpr f32 FLING_WINDOW = 0.10f;
    /// Медленнее этого (пикселей в секунду) — не бросок, а
    /// дотягивание пальцем: инерции нет.
    static constexpr f32 FLING_MIN = 60.f;
    /// Бросок уносит не дальше стольких высот окна: и быстрый
    /// взмах листает, а не проматывает список до конца.
    static constexpr f32 FLING_MAX_VIEWS = 1.5f;
    /// Предел скорости, пока высота окна неизвестна (`setMax`).
    static constexpr f32 FLING_MAX_ABS = 4000.f;

    /// Активное перетаскивание
    bool dragging   = false;
    i32  touchId    = -1;
    f32  dragStartY = 0.f;
    f32  dragStartOffset = 0.f;

    /// Часы прокрутки: копятся в `tick`, в том числе пока палец
    /// ведёт список, — по ним отметки следа.
    f32 clock = 0.f;
    static constexpr u32 TRAIL = 16;
    f32 trailT[TRAIL] = {};
    f32 trailY[TRAIL] = {};
    u32 trailN    = 0;       // сколько отметок записано (не больше TRAIL)
    u32 trailHead = 0;       // куда писать следующую

    /// ---- Установка границ ----
    void setMax(f32 m) {
        maxOffset = (m > 0.f) ? m : 0.f;
        clampOffset();
    }

    void setContentHeight(f32 content, f32 viewportH) {
        viewport = viewportH > 0.f ? viewportH : 0.f;
        setMax(content - viewportH);
    }

    /// Во время перетаскивания смещение может уйти за край
    /// «резинкой» — его не трогаем, пружина вернёт при отпускании.
    void clampOffset() {
        if (dragging) return;
        if (offset < 0.f)        offset = 0.f;
        if (offset > maxOffset)  offset = maxOffset;
    }

    /// ---- Управление перетаскиванием ----
    /// Возвращает true, если тач захвачен.
    bool beginDrag(i32 id, f32 y) {
        if (dragging) return false;
        dragging = true;
        touchId  = id;
        dragStartY      = y;
        dragStartOffset = offset;
        velocity = 0.f;
        trailN = trailHead = 0;
        mark(y);
        return true;
    }

    /// Обновление позиции. dyPixelsToContent — множитель (обычно 1.0).
    bool updateDrag(i32 id, f32 y, f32 pixelToContent = 1.f) {
        if (!dragging || touchId != id) return false;
        f32 dy = y - dragStartY;
        offset = dragStartOffset - dy * pixelToContent;

        // Мягкое "резиновое" ограничение.
        if (offset < 0.f) {
            offset = offset * 0.4f;
        } else if (offset > maxOffset) {
            offset = maxOffset + (offset - maxOffset) * 0.4f;
        }

        mark(y);
        return true;
    }

    /// Отпускание. `y` — где палец оторвался, если известно (NAN —
    /// нет): отпускание приходит своим событием и с положением, до
    /// которого покадровый опрос мог не дойти.
    bool endDrag(i32 id, f32 y = NAN, f32 pixelToContent = 1.f) {
        if (!dragging || touchId != id) return false;
        dragging = false;
        touchId  = -1;
        // Последняя точка — только если палец в ней ещё сдвинулся:
        // та же точка позже по времени лишь разбавила бы скорость.
        if (!std::isnan(y) && trailN > 0 && y != trailY[newest()]) mark(y);

        velocity = flingVelocity() * pixelToContent;

        // Пружина возврата, если ушли за границу.
        if (offset < 0.f || offset > maxOffset) {
            offset = (offset < 0.f) ? 0.f : maxOffset;
            velocity = 0.f;
        }
        return true;
    }

    /// Скорость по следу: путь от самой старой отметки в окне до
    /// самой свежей, делённый на их разницу во времени. Палец,
    /// простоявший всё окно, даёт ноль — отпускание после паузы
    /// ничего не бросает.
    f32 flingVelocity() const {
        if (trailN < 2) return 0.f;
        const u32 n = newest();
        u32 o = n;
        for (u32 k = 1; k < trailN; ++k) {
            const u32 i = (n + TRAIL - k) % TRAIL;
            if (trailT[i] < clock - FLING_WINDOW) break;
            o = i;
        }
        const f32 span = trailT[n] - trailT[o];
        if (o == n || span < 1.f / 240.f) return 0.f;
        f32 v = -(trailY[n] - trailY[o]) / span;
        if (std::fabs(v) < FLING_MIN) return 0.f;
        const f32 cap = viewport > 0.f ? viewport * FLING_MAX_VIEWS * friction
                                       : FLING_MAX_ABS;
        if (v >  cap) v =  cap;
        if (v < -cap) v = -cap;
        return v;
    }

    /// ---- Инерция / покадровое обновление ----
    void tick(f32 dt) {
        if (dt > 0.f) clock += dt;
        if (dragging) return;
        if (velocity > -minVelocity && velocity < minVelocity) {
            velocity = 0.f;
            return;
        }
        // Путь за кадр — точный интеграл затухающей скорости: сколько
        // бросок пройдёт, не зависит от того, 30 кадров в секунду или
        // 120. Полный путь броска — velocity / friction.
        const f32 decay = std::exp(-friction * dt);
        offset += velocity * (1.f - decay) / friction;
        velocity *= decay;

        // Ограничение.
        if (offset < 0.f) {
            offset = 0.f; velocity = 0.f;
        } else if (offset > maxOffset) {
            offset = maxOffset; velocity = 0.f;
        }
    }

    void reset() {
        offset = 0.f; velocity = 0.f; dragging = false;
        touchId = -1; dragStartY = 0.f; dragStartOffset = 0.f;
        trailN = trailHead = 0;
    }

    /// ---- Утилиты для рендера ----
    i32 firstVisibleRow(f32 rowHeight, f32 rowGap) const {
        if (rowHeight + rowGap <= 0.f) return 0;
        return (i32)(offset / (rowHeight + rowGap));
    }

    f32 offsetIntoRow(f32 rowHeight, f32 rowGap) const {
        f32 total = rowHeight + rowGap;
        if (total <= 0.f) return 0.f;
        return offset - (f32)firstVisibleRow(rowHeight, rowGap) * total;
    }

private:
    u32 newest() const { return (trailHead + TRAIL - 1) % TRAIL; }

    /// Отметка следа. Две в один миг (кадр не прошёл) — одна, свежая.
    void mark(f32 y) {
        if (trailN > 0 && trailT[newest()] == clock) {
            trailY[newest()] = y;
            return;
        }
        trailT[trailHead] = clock;
        trailY[trailHead] = y;
        trailHead = (trailHead + 1) % TRAIL;
        if (trailN < TRAIL) ++trailN;
    }
};

} // namespace ui
