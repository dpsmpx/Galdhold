/**
 * @file shadow_cascades.cpp
 * @brief Рендер: каскады теней солнца — где лежит каждая карта и чем она смотрит.
 */
#include "shadow_cascades.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>

namespace render {

namespace {

glm::vec3 upHint(const glm::vec3& toSun) {
    // Солнце ходит по дуге с востока на запад; ось Z лежит поперёк
    // дуги и параллельной лучу не бывает. На всякий случай — запасная.
    return std::fabs(toSun.z) > 0.95f ? glm::vec3(1.f, 0.f, 0.f)
                                      : glm::vec3(0.f, 0.f, 1.f);
}

} // namespace

glm::mat4 shadowLightRotation(const glm::vec3& toSun) {
    const glm::vec3 L = glm::normalize(toSun);
    return glm::lookAt(glm::vec3(0.f), -L, upHint(L));
}

void shadowSplits(u32 count, f32 nearZ, f32 farZ, f32* outFar) {
    constexpr f32 LAMBDA = 0.7f;
    const f32 n = std::max(nearZ, 0.05f);
    const f32 f = std::max(farZ, n * 2.f);
    for (u32 i = 1; i <= count; ++i) {
        const f32 t = (f32)i / (f32)count;
        const f32 uni = n + (f - n) * t;
        const f32 lg  = n * std::pow(f / n, t);
        outFar[i - 1] = LAMBDA * lg + (1.f - LAMBDA) * uni;
    }
    if (count) outFar[count - 1] = f;
}

ShadowSetup computeShadowCascades(const ShadowView& v, const glm::vec3& toSun,
                                  u32 count, f32 distance, u32 mapSize, f32 reach)
{
    ShadowSetup s;
    count = std::min(count, MAX_SHADOW_CASCADES);
    if (count == 0 || !(distance > 0.f) || mapSize == 0) return s;
    const f32 sunLen = glm::length(toSun);
    if (!(sunLen > 1e-4f)) return s;
    const glm::vec3 L = toSun / sunLen;

    f32 far[MAX_SHADOW_CASCADES] = {};
    shadowSplits(count, v.nearZ, distance, far);
    if (reach > distance) far[count - 1] = reach;

    const glm::mat4 rot = shadowLightRotation(L);
    const glm::mat4 rotInv = glm::transpose(rot);   // чистый поворот
    const f32 tanH = v.tanHalfV * v.aspect;
    const f32 spread2 = tanH * tanH + v.tanHalfV * v.tanHalfV;

    s.count = count;
    for (u32 i = 0; i < count; ++i) {
        ShadowCascade& c = s.cascades[i];
        const f32 n = i == 0 ? v.nearZ : far[i - 1];
        const f32 f = far[i];
        c.splitNear = n;
        c.splitFar  = f;

        // Центр — на оси взгляда посреди отрезка; радиус — до самого
        // дальнего угла. Оба зависят только от n, f и углов обзора,
        // поэтому поворот головы размер карты не меняет.
        const f32 mid = 0.5f * (n + f);
        const f32 rn = (n - mid) * (n - mid) + n * n * spread2;
        const f32 rf = (f - mid) * (f - mid) + f * f * spread2;
        // Вверх до целого блока: дробная часть радиуса плясала бы от
        // округлений и сдвигала сетку текселей.
        c.radius = std::ceil(std::sqrt(std::max(rn, rf)));
        c.texel  = 2.f * c.radius / (f32)mapSize;

        // Привязка к сетке текселей в плоскости света.
        glm::vec3 cl = glm::vec3(rot * glm::vec4(v.eye + v.forward * mid, 1.f));
        cl.x = std::floor(cl.x / c.texel) * c.texel;
        cl.y = std::floor(cl.y / c.texel) * c.texel;
        c.center = glm::vec3(rotInv * glm::vec4(cl, 1.f));

        // Камера света — над шаром, так высоко, что всё, что может
        // отбросить тень внутрь шара, лежит перед ней.
        const f32 back = c.radius + SHADOW_CASTER_REACH;
        const glm::vec3 eyeL = c.center + L * back;
        const glm::mat4 view = glm::lookAt(eyeL, c.center, upHint(L));
        glm::mat4 proj = glm::ortho(-c.radius, c.radius, -c.radius, c.radius,
                                    0.f, back + c.radius);
        // Тот же переворот Y, что у камеры: иначе намотка граней в
        // проходе теней вышла бы обратной, и отсечение лицевых граней
        // отсекало бы тыльные.
        proj[1][1] *= -1.f;
        c.viewProj = proj * view;
    }
    return s;
}

} // namespace render
