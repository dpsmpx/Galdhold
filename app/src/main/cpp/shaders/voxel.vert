#version 450

// Одно 32-битное слово на вершину. Раскладка — см. VoxelVertex
// в mesh_builder.h; там же лежит packVoxelPos, который её собирает.
layout(location = 0) in uint inPacked;
layout(location = 1) in vec4 inColor;   // цвет материала грани, sRGB
// Свет светильников у вершины (render::VoxelLight, второй поток):
// rgb — корень из линейной яркости, запечён мешером (world::ChunkLight);
// у чанка без света — нули из общего буфера.
layout(location = 2) in vec4 inLight;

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
    // lightInfo.x — сколько источников прислали; y — сколько из них,
    // первых, несомые (их террейн и берёт: свет блоков у него — в
    // сетке); z — дальность света в сетке, блоков от камеры по
    // горизонтали (0 — нет его); w — ширина, на которой он гаснет.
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

// Позиции вершин локальны для чанка, мировые собираются здесь.
// Так они влезают в биты, и заодно у камеры не тает точность на
// дальних чанках: float складывает большое с малым уже в шейдере,
// а не в самих данных.
layout(push_constant) uniform Push {
    vec4 chunkOrigin;
} pc;

layout(location = 0) out vec4      vColor;
layout(location = 1) out vec3      vWorldPos;
layout(location = 2) out vec2      vShade;  // x — затенение углов, y — открытость неба
// Биты 0..2 — индекс грани, 0..5; биты 3..4 — класс крапчатости,
// 0..3 (см. world::BlockDef::colorJitter); бит 5 — верхняя грань воды
// (render::packVoxelPos, бит 30): байты её цвета везут толщу и течение.
layout(location = 3) out flat uint vInfo;

// Зерно крапчатости, свёрнутое в десять бит.
//
// Свёртка живёт здесь по двум причинам сразу.
//
// Первая: зерно приходит из блока формы как float, а фрагментный
// шейдер начинается с precision mediump float — поля блока формы в
// нём mediump, и от двадцати четырёх бит остались бы старшие.
// Вершинный шейдер precision не объявляет вовсе, здесь перевод точен.
//
// Вторая: десять бит доедут целыми при любой трактовке точности
// межстадийной переменной, а двадцать четыре — не обязаны. Тысяча с
// лишним разных крапов больше, чем когда-нибудь понадобится.
//
// Свёртка складывает ВСЕ биты зерна, а не берёт младшие: два мира,
// различающиеся только старшими битами, обязаны выглядеть по-разному.
layout(location = 4) out flat uint vSeed;

// Точка на воде от начала отсчёта шума живой воды (cam.waterOrigin):
// и вершина, и начало отсчёта — целые блоки, разность точна, и шум
// вдали от начала мира не теряет долей блока (см. liveWater).
layout(location = 5) out vec2 vWaterPos;

// Свет светильников из сетки, уже погашенный за дальностью света:
// корень из линейной яркости — квадрат берёт фрагментный шейдер, и
// между углами свет спадает, как прежний точечный, а не по прямой.
layout(location = 6) out vec3 vLight;

void main() {
    vec3 local = vec3(float( inPacked        & 63u),
                      float((inPacked >>  6) & 255u),
                      float((inPacked >> 14) & 63u));
    uint face  = (inPacked >> 20) & 7u;
    uint ao    = (inPacked >> 23) & 3u;
    uint sky   = (inPacked >> 25) & 7u;
    uint jit   = (inPacked >> 28) & 3u;
    uint waterTop = (inPacked >> 30) & 1u;

    vec3 world = pc.chunkOrigin.xyz + local;
    gl_Position = cam.viewProj * vec4(world, 1.0);

    vColor    = inColor;
    vWorldPos = world;
    vWaterPos = (pc.chunkOrigin.xz - cam.waterOrigin.xy) + local.xz;
    vShade    = vec2(float(ao) * (1.0 / 3.0), float(sky) * (1.0 / 7.0));
    vInfo     = face | (jit << 3) | (waterTop << 5);
    // Дальность света (ROADMAP 3.5.10, «Детализация объектов»): за ней
    // свет сетки гаснет на ширине lightInfo.w. Сетка от дальности не
    // зависит и не перестраивается.
    float far  = length(world.xz - cam.cameraPos.xz);
    float fade = cam.lightInfo.z > 0.0
               ? 1.0 - smoothstep(cam.lightInfo.z - cam.lightInfo.w, cam.lightInfo.z, far)
               : 0.0;
    vLight    = inLight.rgb * fade;
    uint seed = uint(cam.wind.w);
    vSeed     = (seed ^ (seed / 1024u) ^ (seed / 1048576u)) & 1023u;
}
