#version 450
// Точность объявлена ЯВНО, как в mob.frag. По умолчанию здесь и так всё
// highp, но молча: в блоке камеры есть поля с highp, и glslc из NDK
// (shaderc) на такое предупреждает, а сборка APK
// (gradle/compile-shaders.gradle) считает предупреждение ошибкой.
// Объявление ничего не меняет — SPIR-V тот же — и снимает вопрос.
precision highp float;
precision highp int;

layout(location = 0) in vec4 vColor;
layout(location = 1) in vec3 vWorldPos;
layout(location = 2) in vec3 vNormal;
layout(location = 3) in float vSky;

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

// render::GlowPush. x — что рисуется: 0 — светится само (снаряды,
// вспышки, искры над лежащим); 1 — капли и снежинки, их освещают небо
// и рассеянный свет; 2 — вещество мира (осколки, пыль, брызги), его
// освещает мир.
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

// Свет факелов в точке P с нормалью N — та же формула, что у мира и
// существ (voxel.frag, mob.frag): затухание по доле радиуса, Ламберт
// приподнят до 0.25. Квалификаторов точности нет: умолчания в файле —
// highp (строки precision вверху), и всё в нём полной точности.
vec3 pointLights(vec3 P, vec3 N) {
    int n = int(cam.lightInfo.x + 0.5);
    vec3 sum = vec3(0.0);
    for (int i = 0; i < n; ++i) {
        vec3 d = cam.lightPos[i].xyz - P;
        float r = cam.lightPos[i].w;
        float d2 = dot(d, d);
        if (d2 >= r * r) continue;
        float inv = inversesqrt(max(d2, 1e-6));
        vec3 L = d * inv;
        float att = clamp(1.0 - 1.0 / (inv * r), 0.0, 1.0);
        att *= att;
        float ndl = max(dot(N, L), 0.0) * 0.75 + 0.25;
        sum += cam.lightColor[i].rgb * (cam.lightColor[i].w * att * ndl);
    }
    return sum;
}

void main() {
    vec3 c = vColor.rgb * 1.4;
    if (glowPush.kind.x > 1.5) {
        // Вещество мира: c — цвет блока (код делил его ровно на столько,
        // на сколько здесь умножено), и освещён он так же, как блок:
        // освещённость грани по нормали (FACE_LIGHT террейна), рассеянный
        // свет и солнце — по открытости неба над осколком, тем же
        // правилом, что у граней, и факелы. Без этого ночью и в пещере
        // осколок светился ярче блока, от которого откололся.
        vec3 N = normalize(vNormal);
        float faceLight = mix(mix(0.76, 0.88, abs(N.z)),
                              mix(0.50, 1.00, step(0.0, N.y)),
                              abs(N.y));
        float sky    = 0.20 + 0.80 * vSky;
        float skySun = smoothstep(0.35, 0.85, vSky);
        float ndl    = max(dot(N, cam.sunDir.xyz), 0.0);
        vec3 ambient = cam.ambLight.rgb * (cam.ambLight.w * sky);
        vec3 sun     = cam.sunLight.rgb * (ndl * 0.46 * cam.sunLight.w * skySun);
        vec3 lit = c * c * (faceLight * (ambient + sun + pointLights(vWorldPos, N)));
        c = sqrt(min(lit, vec3(1.0)));
    } else if (glowPush.kind.x > 0.5) {
        vec3 light = cam.ambLight.rgb * cam.ambLight.w
                   + cam.sunLight.rgb * (0.46 * cam.sunLight.w);
        float gain = mix(PRECIP_GAIN_NIGHT, PRECIP_GAIN_DAY, cam.skyColor.w);
        c = sqrt(min(vColor.rgb * vColor.rgb * light * gain, vec3(1.0)));
    }
    outColor = vec4(brightness(c), vColor.a);
}
