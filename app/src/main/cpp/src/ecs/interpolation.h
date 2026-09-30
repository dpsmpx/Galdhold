/**
 * @file interpolation.h
 * @brief Сглаживание положений между тактами симуляции.
 *
 * Симуляция двигает сущности ровными тактами (core::FixedStep), а
 * кадры идут своей частотой. Рисовать положение последнего такта
 * нельзя: на 90 кадрах в секунду при такте 60 Гц каждый третий кадр
 * показывал бы то же, что предыдущий, и движение шло бы рывками.
 * Поэтому перед тактом запоминается, где сущность была, а рисуется
 * точка между прошлым и текущим положением — на долю, которую
 * накопили часы такта. Картинка отстаёт от симуляции меньше чем на
 * такт.
 */
#pragma once
#include "registry.h"
#include "components.h"
#include <glm/glm.hpp>

namespace ecs {

/// Где сущность была на прошлом такте. Заводится rememberPositions:
/// у сущности, рождённой внутри такта, его ещё нет, и рисуется она
/// там, где есть.
struct PrevPosition {
    glm::vec3 position{0.f};
};

/// Дальше этого за такт не сглаживаем, блоки: столько за шестидесятую
/// долю секунды не пролетает ни снаряд, ни падающее тело. Это
/// перенос — возрождение, спасение из-под мира, телепорт, — и сущность
/// должна оказаться на новом месте сразу, а не прочертить кадр через
/// полмира.
constexpr f32 MAX_SMOOTHED_STEP = 4.f;

/// Запомнить положения всех сущностей. Зовётся перед каждым тактом.
inline void rememberPositions(Registry& reg) {
    auto& tfs = reg.pool<Transform>();
    auto& prev = reg.pool<PrevPosition>();
    for (usize i = 0; i < tfs.size(); ++i) {
        const Entity e = tfs.entityAt((u32)i);
        const glm::vec3 p = tfs.at((u32)i).position;
        if (PrevPosition* pp = prev.get(e)) pp->position = p;
        else prev.add(e, PrevPosition{ p });
    }
}

/// Прошлое и текущее положение, смешанные на долю alpha (0 — прошлый
/// такт, 1 — текущий).
inline glm::vec3 smoothPosition(const glm::vec3& prev, const glm::vec3& cur, f32 alpha) {
    const glm::vec3 d = cur - prev;
    if (glm::dot(d, d) > MAX_SMOOTHED_STEP * MAX_SMOOTHED_STEP) return cur;
    return prev + d * alpha;
}

/// Где рисовать сущность при доле alpha между тактами.
inline glm::vec3 drawPosition(Registry& reg, Entity e, const Transform& tf, f32 alpha) {
    if (alpha >= 1.f) return tf.position;
    const PrevPosition* pp = reg.get<PrevPosition>(e);
    return pp ? smoothPosition(pp->position, tf.position, alpha) : tf.position;
}

} // namespace ecs
