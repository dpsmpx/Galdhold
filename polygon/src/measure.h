/**
 * @file measure.h
 * @brief Полигон: замер кадра движка на устройстве — развёртка проходов.
 *
 * Цену прохода на плиточном GPU показывает только развёртка
 * (render::PassSweep): проходы выключаются наборами, и разность полного
 * времени кадра — это цена. Развёртка — движковая; здесь — на чём её
 * гонять, чтобы одного запуска хватило на таблицу, которую иначе
 * набирали бы правкой настроек игры:
 *
 *   * холмы полигона на низком, среднем и высоком качестве — цена
 *     уровней графики;
 *   * то же среднее ночью и под тучами — цена неба в разных условиях.
 *
 * Камера, солнце и тела стоят: сцена одна и та же на каждом запуске и
 * на каждом устройстве. Каждая развёртка — около минуты; таблицы идут в
 * журнал, журнал в конце — в буфер обмена.
 *
 * На телефоне — кнопка MEASURE; на компьютере — polygon --measure.
 */
#pragma once
#include "app.h"
#include <string>

namespace polygon {

class MeasureScript final : public Script {
public:
    void before(PolygonApp& app, u32 frame) override;
    bool after(PolygonApp& app, u32 frame) override;
    std::string summary() const override;

    /// Сколько случаев замерено до конца.
    u32 measured() const { return measured_; }

    struct Case {
        const char*          name;
        WorldKind            world;
        config::QualityLevel quality;
        f32                  timeOfDay;   ///< 0 — полночь, 0.5 — полдень
        f32                  cloud;       ///< доля неба под тучами
    };
    static const Case CASES[];
    static const u32  CASE_COUNT;

private:
    void showProgress(PolygonApp& app) const;

    u32  case_ = 0;
    u32  measured_ = 0;
    u32  warm_ = 0;
    bool started_ = false;
    bool sweeping_ = false;
    bool failed_ = false;
    f32  swept_ = 0.f;     ///< сколько секунд идёт развёртка этого случая
    f32  shown_ = 0.f;     ///< когда показан ход замера
    std::string why_;
};

} // namespace polygon
