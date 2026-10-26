#version 450
// Растения и мелкие природные вещи: общие модели из мелких вокселей,
// по экземпляру на растение (render/flora_renderer.h).
//
// Экземпляр — 20 байт: где стоит, четыре байта параметров и свет. Поворот
// только вокруг вертикали — растения стоят, а не лежат, — и
// кватернион тут был бы лишним весом в буфере, который пишется
// каждый кадр. Фрагментный шейдер — mob.frag: растения освещаются так
// же, как существа и блоки рядом.
layout(location = 0) in vec3 inPos;       // вершина модели
layout(location = 1) in vec4 inColor;     // цвет вокселя, u8x4 UNORM
layout(location = 2) in vec3 inNormal;    // осевая нормаль грани

// Экземпляр
layout(location = 3) in vec3 iPos;        // основание в мире
// x — поворот (доля оборота), y — размер (доля FLORA_MAX_SCALE),
// z — гибкость на ветру, w — оттенок (0.5 — как есть).
layout(location = 4) in vec4 iParams;
// Свет светильников из сетки чанка (ROADMAP 3.5.10): rgb — корень из
// линейной яркости в клетке, где растение стоит (world::ChunkLight::standing).
layout(location = 5) in vec4 iLight;

layout(set = 0, binding = 0) uniform CameraUbo {
    mat4 viewProj;
    mat4 invViewProj;
    vec4 cameraPos;
    vec4 screenSize;
    vec4 sunDir;
    vec4 fogParams;   // start, end, timeOfDay, time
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
    vec4 clouds;         // xy — снос облаков ветром, блоков, накоплен по кадрам; zw — запас
    // Живая вода (render/live_water.h): шум — от начала отсчёта у
    // камеры, большие слагаемые посчитаны на процессоре в double и
    // свёрнуты по периоду шума (256). highp: во фрагменте блок mediump.
    highp vec4 waterOrigin;  // xy — начало отсчёта (x, z), целые блоки; zw — запас
    highp vec4 waterRipple;  // xy, zw — сдвиг двух октав ряби
    highp vec4 waterFlow;    // струи: xy — первая, zw — вторая (u + k²·v)
    highp vec4 waterChurn;   // бурление: xy — вдоль (u + k²·v), z — поперёк; w — запас
    highp vec4 waterAxis[6]; // начало отсчёта вдоль и поперёк течения: A1, B1, A2, B2, CA, CB
} cam;

layout(location = 0) out vec4 vColor;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec3 vWorldPos;
// Свет светильников из сетки, погашенный за дальностью света, — корень
// из яркости, как у ландшафта (voxel.vert); у существ — нули.
layout(location = 3) out vec3 vBaked;
// Какие точечные источники светят: бит i — источник i (mob.frag).
layout(location = 4) flat out uint vLights;

// Совпадает с render::FLORA_MAX_SCALE.
const float MAX_SCALE = 1.5;

void main() {
    float yaw = iParams.x * 6.2831853;
    float c = cos(yaw), s = sin(yaw);
    vec3 p = inPos * (iParams.y * MAX_SCALE);
    p = vec3(c * p.x + s * p.z, p.y, -s * p.x + c * p.z);
    vec3 n = vec3(c * inNormal.x + s * inNormal.z, inNormal.y,
                  -s * inNormal.x + c * inNormal.z);

    // Ветер: макушка отходит по ветру, основание стоит. Изгиб растёт
    // с квадратом высоты, порывы — две синусоиды со сдвигом фазы по
    // месту: соседние пучки качаются вразнобой, а не строем.
    float h = max(p.y, 0.0);
    float phase = dot(iPos.xz, vec2(0.37, 0.23));
    float t = cam.wind.z;
    float gust = sin(t * 1.7 + phase) * 0.6 + sin(t * 3.1 + phase * 1.7) * 0.25 + 0.4;
    vec2 dir = cam.wind.xy * 0.05 + vec2(0.03, 0.02);
    // cam.quality2.x — анимация растений из настроек: 0 — стоят.
    p.xz += dir * (iParams.z * h * h * gust * cam.quality2.x);

    vec3 world = iPos + p;
    gl_Position = cam.viewProj * vec4(world, 1.0);
    vNormal   = n;
    vColor    = vec4(inColor.rgb * (0.8 + iParams.w * 0.4), 1.0);
    vWorldPos = world;

    // Свет светильников — из сетки, как у земли под растением: виден на
    // всей дальности света и за ней гаснет (voxel.vert). Из точечных —
    // только несомые, первые lightInfo.y: светильники уже в сетке.
    float far  = length(iPos.xz - cam.cameraPos.xz);
    float fade = cam.lightInfo.z > 0.0
               ? 1.0 - smoothstep(cam.lightInfo.z - cam.lightInfo.w, cam.lightInfo.z, far)
               : 0.0;
    vBaked  = iLight.rgb * fade;
    uint carried = uint(cam.lightInfo.y + 0.5);
    vLights = carried >= 32u ? 0xFFFFFFFFu : (1u << carried) - 1u;
}
