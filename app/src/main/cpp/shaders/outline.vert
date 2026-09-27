#version 450
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec4 inColor;

layout(push_constant) uniform PC {
    vec4 blockPos;
} pc;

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
    vec4 quality;        // x небо, y вода, z затенение углов (0..2), w яркость (1 — как есть)
    vec4 quality2;       // x ветер в растениях, y каскадов тени, z выборок PCF, w 1/сторона карты
    vec4 shadowSplits;   // xyz — дальние границы каскадов, w — где тень начинает гаснуть
    vec4 shadowTexel;    // xyz — тексель каскада, блоков
    vec4 shadowBias;     // xyz — сдвиг глубины каскада
    mat4 shadowMat[3];   // мир -> карта теней каскада
} cam;

layout(location = 0) out vec4 vColor;

void main() {
    vec3 world = pc.blockPos.xyz + inPos * 1.004;
    gl_Position = cam.viewProj * vec4(world, 1.0);
    vColor = inColor;
}
