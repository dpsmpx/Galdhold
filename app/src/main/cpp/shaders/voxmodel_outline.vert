#version 450
// Обводка модели: «вывернутая оболочка». Те же меши и экземпляры, что у
// voxmodel.vert; вершина сдвигается наружу по нормали на OUTLINE_PX
// пикселей экрана — толщина контура одна вблизи и вдали, — а конвейер
// рисует задние грани ровным цветом поверх глубины модели
// (voxOutlinePipelineDesc). Цвет — множитель копии экземпляра
// (VoxelModelRenderer::markOutline): кого и каким цветом обводить,
// решает потребитель.
layout(location = 0) in vec3 inPos;       // вершина модели
layout(location = 2) in vec3 inNormal;    // осевая нормаль грани

layout(location = 3) in vec3 iPos;
layout(location = 4) in float iScale;
layout(location = 5) in vec4 iRot;        // кватернион (x, y, z, w)
layout(location = 6) in vec4 iTint;       // цвет обводки, u8x4 UNORM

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

// Поворот вектора кватернионом — та же формула, что в voxmodel.vert.
vec3 qrot(vec4 q, vec3 v) {
    return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v);
}

const float OUTLINE_PX = 3.0;

void main() {
    vec3 world = iPos + qrot(iRot, inPos * iScale);
    vec3 n = qrot(iRot, inNormal);
    vec4 clip = cam.viewProj * vec4(world, 1.0);
    // Направление нормали на экране: куда раздвигать силуэт.
    vec4 clipN = cam.viewProj * vec4(world + n * 0.1, 1.0);
    vec2 dir = clipN.xy / clipN.w - clip.xy / clip.w;
    float len = length(dir);
    dir = len > 1e-6 ? dir / len : vec2(0.0);
    clip.xy += dir * (2.0 * OUTLINE_PX / max(cam.screenSize.xy, vec2(1.0))) * clip.w;
    gl_Position = clip;

    // Ровный цвет копии, sRGB, как у voxmodel.frag на выходе.
    vColor = vec4(iTint.rgb, 1.0);
}
