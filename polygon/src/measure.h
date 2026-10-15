/**
 * @file measure.h
 * @brief Полигон: замер кадра движка на устройстве — развёртка проходов,
 *        цена настроек и частота кадров.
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
 * За развёртками — три таблицы для пресетов и порогов Auto
 * (config/graphics.cpp, LEVELS):
 *
 *   * цена настроек — Medium и он же с другим сглаживанием (выкл, MSAA
 *     2x и 4x), тенями (выкл, Medium, High) и разрешением (70%, 100%);
 *     варианты чередуются короткими отрезками, как ступени развёртки,
 *     чтобы нагрев телефона размазался по всем поровну;
 *   * динамическое разрешение — High с Balanced и с Performance: куда
 *     уходит масштаб и держит ли он кадр в бюджете;
 *   * частота кадров — оба положения вертикальной синхронизации игры
 *     (Р15) и замер без синхронизации и без предела на дешёвой сцене:
 *     сколько кадров выходит на самом деле и дал ли экран свою частоту
 *     по просьбе (без синхронизации у игры предела нет — решение автора
 *     13 октября 2026).
 *
 * Камера, солнце и тела стоят: сцена одна и та же на каждом запуске и
 * на каждом устройстве. Таблицы идут в журнал, журнал после каждой — в
 * буфер обмена.
 *
 * На телефоне — кнопка MEASURE; на компьютере — polygon --measure.
 */
#pragma once
#include "app.h"
#include <string>
#include <vector>

namespace polygon {

class MeasureScript final : public Script {
public:
    void before(PolygonApp& app, u32 frame) override;
    bool after(PolygonApp& app, u32 frame) override;
    std::string summary() const override;

    /// Сколько таблиц готово.
    u32 measured() const { return measured_; }

    /// Развёртка проходов на одной сцене.
    struct Case {
        const char*          name;
        WorldKind            world;
        config::QualityLevel quality;
        f32                  timeOfDay;   ///< 0 — полночь, 0.5 — полдень
        f32                  cloud;       ///< доля неба под тучами
    };
    static const Case CASES[];
    static const u32  CASE_COUNT;

    /// Вариант настроек поверх Medium.
    struct Variant {
        const char*          name;
        config::AntiAliasing aa;
        config::ShadowQuality shadows;
        i32                  scale;
    };
    static const Variant VARIANTS[];
    static const u32     VARIANT_COUNT;

    static const config::DynamicResolution DYNAMIC[];
    static const u32     DYNAMIC_COUNT;

    static const FrameMode RATES[];
    static const u32     RATE_COUNT;

    /// Таблиц всего: развёртки, цена настроек, динамическое
    /// разрешение, частота кадров.
    static const u32     TABLE_COUNT;

private:
    enum class Phase : u8 { Sweep, Settings, Dynamic, Rates, Done };

    void showProgress(PolygonApp& app) const;
    /// Секунд до конца замера, считая с нынешней таблицы.
    f32  secondsLeft() const;
    const char* tableName() const;
    /// Сцена таблицы: мир, качество, камера, небо — и разгон заново.
    void startTable(PolygonApp& app);
    /// Разгон: чанки доехали до рендера, конвейеры собраны.
    bool warmed(PolygonApp& app);
    /// Таблица готова: в журнал, журнал — в буфер обмена; к следующей.
    bool tableDone(PolygonApp& app);

    bool sweepFrame(PolygonApp& app);
    bool settingsFrame(PolygonApp& app);
    bool dynamicFrame(PolygonApp& app);
    bool ratesFrame(PolygonApp& app);
    void applyVariant(PolygonApp& app, u32 v);
    void reportSettings() const;
    void reportDynamic(PolygonApp& app);
    void reportRate(PolygonApp& app);

    Phase phase_ = Phase::Sweep;
    u32  case_ = 0;        ///< развёртка, вариант динамики или частота
    u32  measured_ = 0;
    u32  warm_ = 0;
    bool started_ = false;
    bool sweeping_ = false;
    bool failed_ = false;
    f32  swept_ = 0.f;     ///< сколько секунд идёт нынешняя таблица
    f32  shown_ = 0.f;     ///< когда показан ход замера
    std::string why_;

    // ---- цена настроек: отрезки по очереди ----
    u32  slice_ = 0;       ///< номер отрезка: вариант — slice_ % VARIANT_COUNT
    f32  sliceT_ = 0.f;
    struct VariantStats {
        std::vector<f32> gpuMs;
        std::string      state;   ///< что действовало на самом деле
    };
    std::vector<VariantStats> variants_;

    // ---- динамическое разрешение и частота: по кадру ----
    std::vector<f32> gpuMs_, frameMs_, paceMs_;
    std::vector<u32> scale_;
    bool  asked_ = false;   ///< просьба к экрану принята
};

} // namespace polygon
