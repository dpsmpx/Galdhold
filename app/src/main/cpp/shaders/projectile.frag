#version 450

layout(location = 0) in vec4 vColor;

layout(set = 0, binding = 0) uniform CameraUbo {
    mat4 viewProj;
    mat4 invViewProj;
    vec4 cameraPos;
    vec4 screenSize;
    vec4 sunDir;
    vec4 fogParams;
    vec4 skyColor;     // цвет неба, sRGB; w — доля дня, 0 ночь, 1 день
    // Свет суток, посчитанный ОДИН раз за кадр в render::Camera::toUbo.
    // Раньше каждый фрагментный шейдер считал это сам, на каждый
    // пиксель, хотя зависит оно только от uniform. См. CameraUbo.
    vec4 sunLight;     // rgb — цвет солнца, линейный; w — день x над горизонтом
    vec4 ambLight;     // rgb — оттенок рассеянного света; w — его сила
    vec4 skyLinear;    // rgb — цвет неба, линейный; w — солнце над горизонтом
    // Погода. weather: x — доля неба под тучами, y — сила осадков,
    // z — яркость радуги, w — снег (0 дождь, 1 снег).
    // wind: xy — ветер в блоках в секунду, z — время в секундах,
    // w — зерно крапчатости блоков (см. render::tintSeedOf).
    vec4 weather;
    vec4 wind;

    // ---- Точечные источники: факелы, фонари, огонь в руке ----
    //
    // lightInfo.x — сколько источников прислали. Ноль — цикл в
    // шейдере не выполняется ни разу.
    vec4 lightInfo;
    vec4 lightPos[8];    // xyz — где, w — радиус гашения
    vec4 lightColor[8];  // rgb — цвет, линейный; w — яркость

    // Настройки графики (config/graphics.h), см. Camera::toUbo.
    vec4 quality;        // x небо, y живая вода (0/1), z затенение углов (0..2), w яркость (1 — как есть)
    vec4 quality2;       // x ветер в растениях, y каскадов тени, z выборок PCF, w 1/сторона карты
    vec4 shadowSplits;   // xyz — дальние границы каскадов, w — где тень начинает гаснуть
    vec4 shadowTexel;    // xyz — тексель каскада, блоков
    vec4 shadowBias;     // xyz — сдвиг глубины каскада
    mat4 shadowMat[3];   // мир -> карта теней каскада
    vec4 water;          // rgb — цвет верхней грани воды (sRGB), a — её прозрачность
} cam;

// render::GlowPush. x — 1: капли и снежинки, их освещают небо и
// рассеянный свет; 0: снаряды, вспышки, осколки — светятся сами.
layout(push_constant) uniform GlowPush {
    vec4 kind;
} glowPush;

layout(location = 0) out vec4 outColor;

// Яркость из настроек (cam.quality.w, 0.8..1.2): кривая полутонов
// c + k·c·(1 − c). Чёрное и белое остаются на месте, двигаются
// полутона; цвета материалов не трогаются. Без pow — три умножения и
// ни одного логарифма, которого mediump не прощает. При 1 — как было.
vec3 brightness(vec3 srgb) {
    float k = (cam.quality.w - 1.0) * 2.0;
    return srgb + k * srgb * (1.0 - srgb);
}

// Осадки днём ярче честно освещённой поверхности: полупрозрачный
// штрих иначе теряется. Множитель подобран так, что днём под тучами
// (сильный дождь: рассеянный 0.6 и солнце сквозь тучи, всего около
// 0.67) капля та же, что прежде светилась сама (×1.4 в sRGB, ×1.96 в
// линейном): 1.96 / 0.67 ≈ 2.9. Ночью запас меньше — штрих чуть
// светлее мира вокруг, а не светится: света там в пять раз меньше, и
// прибавка к нему множителем дня делала дождь серой пеленой.
const float PRECIP_GAIN_DAY   = 2.9;
const float PRECIP_GAIN_NIGHT = 1.5;

void main() {
    vec3 c = vColor.rgb * 1.4;
    if (glowPush.kind.x > 0.5) {
        vec3 light = cam.ambLight.rgb * cam.ambLight.w
                   + cam.sunLight.rgb * (0.46 * cam.sunLight.w);
        float gain = mix(PRECIP_GAIN_NIGHT, PRECIP_GAIN_DAY, cam.skyColor.w);
        c = sqrt(min(vColor.rgb * vColor.rgb * light * gain, vec3(1.0)));
    }
    outColor = vec4(brightness(c), vColor.a);
}
