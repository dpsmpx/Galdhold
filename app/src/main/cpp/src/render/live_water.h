/**
 * @file live_water.h
 * @brief Рендер: живая вода — большие слагаемые шума, раз в кадр, в double.
 *
 * Шум ряби и струй (shaders/voxel.frag, liveWater) брал аргументом
 * мировые координаты ×1,4–3,3 и время ×0,6–6,7. Во float в ста тысячах
 * блоков от начала мира или после суток игры аргумент уже не различает
 * соседних долей, и рябь пошла бы ступеньками (проверяющий #183).
 *
 * Теперь шейдер берёт точку от начала отсчёта у камеры (разность целых
 * блоков — точна), а большие слагаемые — начало отсчёта, снос ряби
 * ветром, путь струй за время — считаются здесь в double и
 * сворачиваются по периоду шума: хэш waterHash повторяется через 256
 * узлов по каждой оси аргумента. Узор от этого не меняется и не
 * прыгает, когда начало отсчёта переезжает: его сдвиг входит в
 * постоянные целиком.
 *
 * Снос ряби копится по кадрам, как снос облаков (Camera::driftClouds):
 * прежде «ветер × время» переставлял всю рябь разом при смене ветра.
 */
#pragma once
#include "../core/types.h"
#include <glm/glm.hpp>
#include <cmath>

namespace render {

/// Числа шума живой воды. Пространственные стоят и в voxel.frag
/// (WATER_*): там по ним считаются малые слагаемые, от точки до начала
/// отсчёта, здесь — большие. Сверяет их проверка — текстом.
namespace water {
constexpr f32 K1 = 1.4f, K2 = 3.1f;        ///< рябь: волн на блок, две октавы
constexpr f32 A1 = 0.45f, B1 = 1.7f;       ///< струя: вдоль и поперёк течения
constexpr f32 A2 = 1.1f, B2 = 3.3f;        ///< мелкая струя
constexpr f32 CA = 1.3f, CB = 2.9f;        ///< бурление
constexpr f32 DIAG = 0.7071f;              ///< доля косого направления течения
/// Повороты октав ряби от сетки мира: mat2(c, s, −s, c).
constexpr f32 R1C = 0.80f, R1S = 0.60f;
constexpr f32 R2C = -0.47f, R2S = 0.88f;

/// Рябь бежит по ветру: base + gain × сила ветра, блоков в секунду.
/// Безветрие — в сторону (0,8; 0,6), как прежде.
constexpr f32 RIPPLE1_BASE = 0.6f, RIPPLE1_GAIN = 0.10f;
constexpr f32 RIPPLE2_BASE = 1.1f, RIPPLE2_GAIN = 0.18f;
/// Струи бегут вдоль течения со скоростью FLOW_BASE + FLOW_GAIN·flow²,
/// flow = k/7 (мешер везёт k целым, 0..7); мелкая — в FAST раз быстрее.
constexpr f32 FLOW_BASE = 0.3f, FLOW_GAIN = 4.2f, FAST = 1.35f;
/// Бурление ещё и бурлит на месте, блоков в секунду.
constexpr f32 CHURN_X = 0.9f, CHURN_Y = 0.6f;
/// Период шума по каждой оси аргумента.
constexpr f64 PERIOD = 256.0;
/// Начало отсчёта — угол чанка камеры, целые блоки.
constexpr i32 ORIGIN_STEP = 32;
} // namespace water

/// Часы живой воды: копятся по кадрам в double — во float после суток
/// игры шаг кадра стал бы меньше точности числа.
struct WaterClock {
    f64 time = 0.0;                 ///< секунд — путь струй и бурления
    glm::dvec2 ripple1{ 0.0 };      ///< снос первой октавы ряби, блоков
    glm::dvec2 ripple2{ 0.0 };      ///< и второй

    void advance(const glm::vec2& wind, f32 dt) {
        const glm::dvec2 w(wind);
        const f64 ws = glm::length(w);
        const glm::dvec2 wd = ws > 0.05 ? w / ws : glm::dvec2(0.8, 0.6);
        time += (f64)dt;
        ripple1 += wd * (((f64)water::RIPPLE1_BASE + (f64)water::RIPPLE1_GAIN * ws) * (f64)dt);
        ripple2 += wd * (((f64)water::RIPPLE2_BASE + (f64)water::RIPPLE2_GAIN * ws) * (f64)dt);
    }
};

/// Поля живой воды в блоке камеры (CameraUbo::water*).
struct LiveWaterUbo {
    glm::vec4 origin{ 0.f };    ///< xy — начало отсчёта (x, z), целые блоки
    glm::vec4 ripple{ 0.f };    ///< xy, zw — сдвиг двух октав ряби
    glm::vec4 flow{ 0.f };      ///< струи: xy — первая (u, v), zw — вторая
    glm::vec4 churn{ 0.f };     ///< бурление: xy — вдоль (u, v), z — поперёк
    glm::vec4 axis[6]{};        ///< начало отсчёта на A1, B1, A2, B2, CA, CB
};

/// Свернуть по периоду шума: 0..256.
inline f32 waterWrap(f64 v) {
    const f64 m = std::fmod(v, water::PERIOD);
    return (f32)(m < 0.0 ? m + water::PERIOD : m);
}

/// Начало отсчёта шума у точки (x, z) — угол её чанка.
inline glm::ivec2 waterOrigin(f32 x, f32 z) {
    const i32 s = water::ORIGIN_STEP;
    return { (i32)std::floor(x / (f32)s) * s, (i32)std::floor(z / (f32)s) * s };
}

/// Постоянные кадра. Каждое слагаемое — то, что шейдер считал бы сам по
/// мировой точке p = origin + r и времени, без вклада r:
///   рябь   — R·(origin·K − снос);
///   струя  — путь u + k²·v за время, k — скорость течения 0..7;
///   вдоль  — origin·c на каждый коэффициент c и его косую долю.
inline LiveWaterUbo liveWaterUbo(const glm::ivec2& origin, const WaterClock& c) {
    using namespace water;
    LiveWaterUbo u;
    const f64 ox = (f64)origin.x, oz = (f64)origin.y;
    u.origin = glm::vec4((f32)origin.x, (f32)origin.y, 0.f, 0.f);

    auto rot = [](f32 cs, f32 sn, f64 x, f64 y) {
        return glm::dvec2((f64)cs * x - (f64)sn * y, (f64)sn * x + (f64)cs * y);
    };
    const glm::dvec2 q1 = rot(R1C, R1S, ox * (f64)K1 - c.ripple1.x, oz * (f64)K1 - c.ripple1.y);
    const glm::dvec2 q2 = rot(R2C, R2S, ox * (f64)K2 - c.ripple2.x, oz * (f64)K2 - c.ripple2.y);
    u.ripple = glm::vec4(waterWrap(q1.x), waterWrap(q1.y), waterWrap(q2.x), waterWrap(q2.y));

    // Скорость струи с k: FLOW_BASE + FLOW_GAIN·k²/49 — путь за время t
    // на коэффициент a: u = FLOW_BASE·t·a, v = FLOW_GAIN/49·t·a; шейдер
    // берёт u + k²·v. k² целое — свёртка v по периоду с ним точна.
    const f64 t = c.time;
    const f64 gain = (f64)FLOW_GAIN / 49.0;
    const f64 a2 = (f64)FAST * (f64)A2;
    u.flow = glm::vec4(waterWrap((f64)FLOW_BASE * t * (f64)A1), waterWrap(gain * t * (f64)A1),
                       waterWrap((f64)FLOW_BASE * t * a2), waterWrap(gain * t * a2));
    u.churn = glm::vec4(waterWrap((f64)FLOW_BASE * t * (f64)CA - (f64)CHURN_X * t),
                        waterWrap(gain * t * (f64)CA), waterWrap((f64)CHURN_Y * t), 0.f);

    const f32 coef[6] = { A1, B1, A2, B2, CA, CB };
    for (u32 i = 0; i < 6; ++i) {
        const f64 k = (f64)coef[i], kd = k * (f64)DIAG;
        u.axis[i] = glm::vec4(waterWrap(ox * k), waterWrap(oz * k), waterWrap(ox * kd), waterWrap(oz * kd));
    }
    return u;
}

} // namespace render
