#version 450
// Сведение кадра сцены на экран: растяжение внутреннего разрешения до
// экранного и, по желанию, FXAA.
//
// Сцена лежит в левом верхнем углу своей картинки (render/scene_target):
// динамическое разрешение рисует в часть картинки, а не пересоздаёт её
// каждые полсекунды. uvScale — какая доля картинки занята, uvMax —
// докуда можно брать выборку, не зацепив незанятое (билинейная выборка
// у края берёт соседний тексель).
//
// FXAA — облегчённый вариант 3.11 «quality 10»: яркость по пяти
// точкам, направление края, два шага вдоль него. Стоит пять-девять
// выборок на пиксель экрана; сглаживает ступеньки по краям силуэтов и
// граней, но не мерцание мелочи — для него MSAA.
precision mediump float;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D scene;

layout(push_constant) uniform Push {
    vec4 uv;      // xy — доля картинки, занятая сценой; zw — предел выборки
    vec4 texel;   // xy — размер текселя картинки сцены; z — FXAA вкл.; w —
} pc;

float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }

vec3 fetch(vec2 uv) {
    return texture(scene, min(uv, pc.uv.zw)).rgb;
}

const float FXAA_EDGE_MIN = 1.0 / 24.0;   // ниже — плоское, не трогаем
const float FXAA_EDGE_REL = 1.0 / 8.0;    // доля от яркости соседства
const float FXAA_SPAN_MAX = 6.0;          // длина размытия вдоль края, текселей
const float FXAA_REDUCE   = 1.0 / 32.0;

vec3 fxaa(vec2 uv) {
    vec2 t = pc.texel.xy;
    vec3 rgbM  = fetch(uv);
    vec3 rgbNW = fetch(uv + vec2(-1.0, -1.0) * t);
    vec3 rgbNE = fetch(uv + vec2( 1.0, -1.0) * t);
    vec3 rgbSW = fetch(uv + vec2(-1.0,  1.0) * t);
    vec3 rgbSE = fetch(uv + vec2( 1.0,  1.0) * t);
    float lM  = luma(rgbM);
    float lNW = luma(rgbNW), lNE = luma(rgbNE);
    float lSW = luma(rgbSW), lSE = luma(rgbSE);
    float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
    float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
    // Ровное место — как есть: так FXAA не мылит поверхности блоков.
    if (lMax - lMin < max(FXAA_EDGE_MIN, lMax * FXAA_EDGE_REL)) return rgbM;

    vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), (lNW + lSW) - (lNE + lSE));
    float reduce = max((lNW + lNE + lSW + lSE) * 0.25 * FXAA_REDUCE, 1.0 / 128.0);
    float rcpMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
    dir = clamp(dir * rcpMin, vec2(-FXAA_SPAN_MAX), vec2(FXAA_SPAN_MAX)) * t;

    vec3 a = 0.5 * (fetch(uv + dir * (1.0 / 3.0 - 0.5)) + fetch(uv + dir * (2.0 / 3.0 - 0.5)));
    vec3 b = a * 0.5 + 0.25 * (fetch(uv - dir * 0.5) + fetch(uv + dir * 0.5));
    float lB = luma(b);
    return (lB < lMin || lB > lMax) ? a : b;
}

void main() {
    vec2 uv = vUv * pc.uv.xy;
    outColor = vec4(pc.texel.z > 0.5 ? fxaa(uv) : fetch(uv), 1.0);
}
