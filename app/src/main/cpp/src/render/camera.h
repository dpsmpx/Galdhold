/**
 * @file camera.h
 * @brief Рендер: меширование чанков, отсечение, инстансинг, камера.
 */
#pragma once
#include "../core/types.h"
#include "lights.h"
#include "live_water.h"
#include "../core/math.h"
#include "../physics/raycast.h"
#include "../world/voxel_world.h"
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <cmath>
#include <algorithm>

namespace render {

/// Раскладка обязана совпадать с блоком CameraUbo во всех шейдерах.
///
/// Последние три поля — свет суток, посчитанный ОДИН раз за кадр.
///
/// Раньше их считал каждый фрагментный шейдер сам: цвет солнца по
/// высоте (смешивание плюс smoothstep), перевод цвета неба в линейное
/// пространство, нормировка оттенка рассеянного света с делением, сила
/// света по времени суток. Всё это зависит ТОЛЬКО от uniform — то есть
/// одинаково для всех пикселей кадра, — и пересчитывалось для каждого
/// из полутора миллионов фрагментов ландшафта.
///
/// Замер (polygon --gpubench, полноэкранный проход настоящим voxel.frag,
/// 2306x1080, два круга): было 6.09 и 6.15 мс, стало 5.62 и 5.51 —
/// 0.55 мс, 9% шейдера. Потолок здесь 1.23 мс (4.91 и 4.86 мс, если
/// подставить готовые ЧИСЛА прямо в текст шейдера), но он недостижим:
/// из uniform-буфера значения приходят непрозрачными для компилятора,
/// и свернуть с ними дальнейшие выражения он уже не может.
///
/// Числа хоста переносятся только как отношение (см. предупреждение
/// самого gpubench). На устройстве мерить нужно то же место:
/// математика фрагмента ландшафта была 5.99 мс из 11.00 мс кадра —
/// больше половины всего кадра.
///
/// Заодно это единственный способ не иметь четырёх копий одной
/// формулы: voxel, grass, mob и sky считали её каждый по-своему.
struct CameraUbo {
    glm::mat4 viewProj;
    glm::mat4 invViewProj;
    glm::vec4 cameraPos;
    glm::vec4 screenSize;
    glm::vec4 sunDir;      ///< xyz — направление на солнце, w — освещённость неба
    glm::vec4 fogParams;   ///< start, end, время суток [0,1), время в секундах
    glm::vec4 skyColor;    ///< цвет неба, sRGB; w — доля дня, 0 ночь, 1 день
    glm::vec4 sunLight;    ///< rgb — цвет солнца, линейный; w — день × над горизонтом
    glm::vec4 ambLight;    ///< rgb — оттенок рассеянного света; w — его сила
    glm::vec4 skyLinear;   ///< rgb — цвет неба, линейный; w — солнце над горизонтом
    /// Погода. x — доля неба под тучами, y — сила осадков,
    /// z — яркость радуги, w — снег (0 дождь, 1 снег).
    glm::vec4 weather;
    /// Ветер. xy — блоков в секунду, по которым едут тучи;
    /// z — время в секундах для их движения;
    /// w — зерно крапчатости блоков, см. tintSeedOf.
    glm::vec4 wind;

    /// Точечные источники: факелы, фонари, огонь в руке.
    ///
    /// x — сколько их сейчас; y — сколько из них, первых, несомые:
    /// террейн берёт только их, свет блоков и огня мира у него в сетке
    /// (ROADMAP 3.5.10); z — дальность света сетки, блоков от камеры по
    /// горизонтали (0 — нет его); w — ширина, на которой он гаснет.
    /// Отдельное поле вместо свободной компоненты чужого вектора
    /// потому, что число источников читает КАЖДЫЙ фрагмент, и прятать
    /// его негде.
    glm::vec4 lightInfo;
    /// xyz — где источник, w — где его свет гаснет, блоков.
    glm::vec4 lightPos[8];
    /// rgb — цвет, линейный; w — яркость. Ноль — источника нет.
    glm::vec4 lightColor[8];

    /// Настройки графики (config/graphics.h) — заполняет
    /// render::applyGraphicsUbo. Значения по умолчанию из toUbo —
    /// defaultGraphicsUbo: полное небо и углы, вода без живой воды.
    glm::vec4 quality;       ///< x небо, y живая вода (0/1), z затенение углов (0..2), w яркость
    glm::vec4 quality2;      ///< x ветер в растениях, y каскадов тени, z PCF, w 1/сторона карты
    glm::vec4 shadowSplits;  ///< xyz — дальние границы каскадов, w — начало угасания
    glm::vec4 shadowTexel;   ///< xyz — тексель каскада, блоков
    glm::vec4 shadowBias;    ///< xyz — сдвиг глубины каскада
    glm::mat4 shadowMat[3];  ///< мир -> карта теней каскада
    /// Цвет верхней грани воды: rgb 0..1 (sRGB), a — прозрачность. Байты
    /// цвета её вершин везут толщу и течение (VoxelVertex), и цвет шейдер
    /// берёт отсюда — заполняет waterSurfaceUbo из реестра блоков.
    glm::vec4 water;
    /// Облака. xy — их снос ветром, блоков: накоплен по кадрам
    /// (Camera::driftClouds), а не «ветер × время» — смена ветра иначе
    /// переставляла бы всё небо разом. zw — запас.
    glm::vec4 clouds;
    /// Живая вода (live_water.h): шум — от начала отсчёта у камеры,
    /// большие слагаемые — здесь, в double, свёрнутые по периоду шума.
    glm::vec4 waterOrigin;   ///< xy — начало отсчёта (x, z), целые блоки
    glm::vec4 waterRipple;   ///< xy, zw — сдвиг двух октав ряби
    glm::vec4 waterFlow;     ///< струи: xy — первая (u, v), zw — вторая
    glm::vec4 waterChurn;    ///< бурление: xy — вдоль (u, v), z — поперёк
    glm::vec4 waterAxis[6];  ///< начало отсчёта на A1, B1, A2, B2, CA, CB
};

/// Поля живой воды — в блок камеры.
inline void setLiveWater(CameraUbo& u, const LiveWaterUbo& w) {
    u.waterOrigin = w.origin;
    u.waterRipple = w.ripple;
    u.waterFlow   = w.flow;
    u.waterChurn  = w.churn;
    for (u32 i = 0; i < 6; ++i) u.waterAxis[i] = w.axis[i];
}

/// Цвет и прозрачность верхней грани воды — из реестра блоков, у
/// первого блока с Liquid::Water: у игры и полигона вода своя, и
/// шейдер движка её цвета не знает (Р1). Разной воды в одном мире пока
/// нет; нет воды вовсе — нули, рисовать нечего.
inline glm::vec4 waterSurfaceUbo() {
    const world::BlockRegistry& reg = world::blocks();
    for (u32 id = 1; id < reg.count(); ++id) {
        const world::BlockDef& d = reg.get((u16)id);
        if (d.liquid != world::Liquid::Water) continue;
        const u32 c = d.color;
        return glm::vec4((f32)((c >> 24) & 255u), (f32)((c >> 16) & 255u),
                         (f32)((c >> 8) & 255u), (f32)(c & 255u)) * (1.f / 255.f);
    }
    return glm::vec4(0.f);
}

/// Поля настроек графики в буфере камеры по умолчанию: полное небо и
/// затенение углов, вода — гладь (живая вода — только под тяжёлой
/// нагрузкой, как у GraphicsSettings по умолчанию), яркость как есть,
/// ветер в растениях, теней нет. Нулями их оставлять нельзя: яркость 0
/// в шейдере — деление на ноль, а уровень 0 — самое бедное небо. Здесь
/// же — цвет воды (waterSurfaceUbo) и облака без сноса. Звать каждому,
/// кто собирает буфер камеры сам (снимок мира, проверки).
inline void defaultGraphicsUbo(CameraUbo& u) {
    u.water        = waterSurfaceUbo();
    u.clouds       = glm::vec4(0.f);
    u.quality      = glm::vec4(2.f, 0.f, 2.f, 1.f);
    u.quality2     = glm::vec4(1.f, 0.f, 1.f, 0.f);
    u.shadowSplits = glm::vec4(0.f);
    u.shadowTexel  = glm::vec4(0.f);
    u.shadowBias   = glm::vec4(0.f);
    for (glm::mat4& m : u.shadowMat) m = glm::mat4(1.f);
}

/// Зерно крапчатости блоков в том виде, в каком его получает шейдер.
///
/// Мир задаётся 64-битным зерном, а в блок формы влезает float.
/// Берём младшие 24 бита: ровно столько float держит целыми без
/// потерь, и это же число приходит в шейдер обратно целым. Больше —
/// и в UBO поехало бы не то значение, которое отсюда положили.
///
/// Правило одно на всех, кто строит CameraUbo: и игровой кадр, и
/// изометрический снимок обязаны красить один мир одинаково.
inline f32 tintSeedOf(u64 worldSeed) {
    return (f32)(u32)(worldSeed & 0xFFFFFFull);
}

// Размер массива записан числом, а не константой, и вот почему: тот
// же блок слово в слово объявлен в восьми шейдерах, и проверка
// сверяет их ПОТЕКСТОВО. Константы GLSL не знает, а разойтись этим
// двум нельзя — смещения всех полей после массива уедут, и каждый
// шейдер начнёт читать чужие байты.
static_assert(MAX_GPU_LIGHTS == 8,
              "число источников зашито в shaders/*: поправьте и там");

class Camera {
public:
    void setAspect(f32 a)                 { aspect_ = a; }
    void setViewport(u32 w, u32 h)        { screenW_ = w; screenH_ = h; }
    void setSunDir(const glm::vec3& d)    { sunDir_ = glm::normalize(d); }
    void setFog(f32 start, f32 end)       { fogStart_ = start; fogEnd_ = end; }
    /// Угол обзора по вертикали, градусы (config::GraphicsSettings::fov).
    void setFov(f32 degrees)              { fov_ = degrees; }
    f32  fov() const                      { return fov_; }
    f32  aspect() const                   { return aspect_; }
    f32  nearPlane() const                { return near_; }
    /// Дальняя плоскость, блоков, — не ближе FAR_PLANE_MIN. Её двигает
    /// дальность подгрузки (RenderSystem): постоянные 512 блоков резали
    /// мир дальше 16 чанков — загруженный и ещё не скрытый туманом.
    /// Точность глубины вдали от дальней плоскости почти не зависит:
    /// её держит ближняя (near_).
    static constexpr f32 FAR_PLANE_MIN = 512.f;
    void setFarPlane(f32 f)               { far_ = std::max(f, FAR_PLANE_MIN); }
    f32  farPlane() const                 { return far_; }
    /// Дальняя плоскость под круг подгрузки радиусом chunks: за его
    /// краем — дальний угол чанка на краю лежит не дальше полутора
    /// чанков за радиусом.
    static f32 farPlaneFor(i32 chunks) {
        return std::max((f32)(chunks + 2) * (f32)world::CHUNK_SIZE, FAR_PLANE_MIN);
    }
    u32  surfaceRotation() const          { return surfaceRot_; }

    /// Точечные источники на этот кадр. Собирает render::LightField,
    /// а камера только переводит цвет в линейное пространство — тем
    /// же правилом, что и весь остальной свет.
    /// Первые `carried` из них — несомые (LightField::nearest кладёт их
    /// вперёд): только их террейн и считает попиксельно.
    void setLights(const PointLight* l, u32 n, u32 carried = 0) {
        lightCount_ = n < MAX_GPU_LIGHTS ? n : MAX_GPU_LIGHTS;
        carriedCount_ = carried < lightCount_ ? carried : lightCount_;
        for (u32 i = 0; i < lightCount_; ++i) lights_[i] = l[i];
    }
    u32 lightCount() const { return lightCount_; }
    u32 carriedLightCount() const { return carriedCount_; }

    /// Дальность света в сетке, блоков от камеры по горизонтали: за ней
    /// он гаснет на `fade` блоках. 0 — света сетки нет вовсе
    /// («Источники света: Off»). См. config::meshLightRange.
    void setMeshLightRange(f32 range, f32 fade) {
        meshLightRange_ = range > 0.f ? range : 0.f;
        meshLightFade_  = fade > 0.f ? fade : 0.f;
    }
    f32 meshLightRange() const { return meshLightRange_; }

    /// Погода: тучи, осадки, радуга, снег и ветер.
    /// Задаются раз в кадр из world::Weather.
    void setWeather(f32 cloud, f32 precip, f32 rainbow, f32 snowMix,
                    const glm::vec2& wind)
    {
        cloud_ = cloud; precip_ = precip; rainbow_ = rainbow;
        snowMix_ = snowMix; wind_ = wind;
    }
    f32 cloudCover() const { return cloud_; }

    /// Снести облака ветром за кадр: снос копится, а не считается как
    /// «ветер × время». Звать раз в кадр, после setWeather. Это
    /// представление: на мир и на такт не влияет.
    ///
    /// Копится в double: во float после суток игры шаг кадра стал бы
    /// меньше точности числа, и облака поехали бы ступенями.
    void driftClouds(f32 dt) {
        cloudDrift_ += glm::dvec2(wind_) * (f64)dt;
        // Рябь живой воды сносит тот же ветер, и копится она так же.
        water_.advance(wind_, dt);
    }
    glm::vec2 cloudDrift() const { return glm::vec2(cloudDrift_); }

    /// Зерно мира. Из него шейдер террейна берёт крапчатость блоков:
    /// один мир пестрит всегда одинаково, разные — по-разному.
    /// Ставится один раз, при создании или загрузке мира.
    void setWorldSeed(u64 seed) { tintSeed_ = tintSeedOf(seed); }
    f32  tintSeed() const       { return tintSeed_; }

    /// Параметры суток: цвет неба, сила небесного света и фаза дня.
    /// Задаются раз в кадр из world::DayCycle.
    void setSky(const glm::vec3& color, f32 light, f32 timeOfDay) {
        skyColor_  = color;
        skyLight_  = light;
        timeOfDay_ = timeOfDay;
    }
    const glm::vec3& skyColor() const { return skyColor_; }

    void setYawPitch(f32 y, f32 p) {
        if (debugCamera_) return;              // см. setDebugCamera
        yaw_ = y; pitch_ = glm::clamp(p, -1.5f, 1.5f);
    }
    f32  yaw()   const { return yaw_; }
    f32  pitch() const { return pitch_; }

    /// Камера-таргет (позиция ступней игрока)
    void setTargetPosition(const glm::vec3& t) {
        if (debugCamera_) return;              // см. setDebugCamera
        targetPos_ = t;
    }
    // Все, кто двигает камеру, обязаны молчать при прибитой камере:
    // владелец у неё в отладочном режиме ровно один, см. setDebugCamera.
    void setFirstPerson(bool fp)       { if (!debugCamera_) firstPerson_ = fp; }
    bool firstPerson() const           { return firstPerson_; }
    void setFirstPersonEye(f32 e)      { if (!debugCamera_) firstEyeH_ = e; }
    void setThirdPersonDistance(f32 d) { if (!debugCamera_) thirdDist_ = d; }
    void setThirdPersonHeight(f32 h)   { if (!debugCamera_) thirdOff_ = h; }

    /// ---- Камера ролика ----
    ///
    /// Презентация водит камеру сама (present/script.h): глаз ровно в
    /// точке цели, без роста, покачивания, тряски и столкновения с
    /// миром — путь проложен заранее. Модель героя при этом видна:
    /// камера не в его глазах, а в стороне, как в третьем лице.
    /// Стрела после ролика и прибитой камеры — сразу на место (boom_).
    void setCinematic(bool on) { if (!debugCamera_) { cinematic_ = on; boom_ = -1.f; } }
    bool cinematic() const     { return cinematic_; }
    /// Где стоит камера от третьего лица: метров от опорной точки вдоль
    /// взгляда (сглаженная стрела followTarget). Меньше нуля — не
    /// знаем (первое лицо, меню, ролик). По ней поднят прицел
    /// (PlayerCommand::cameraBoom).
    f32  thirdPersonBoom() const { return boom_; }
    void setHeadBob(f32 phase, f32 amount) {
        if (debugCamera_) return;
        bobPhase_ = phase; bobAmount_ = amount;
    }

    /// ---- Отдача камеры ----
    ///
    /// Толчок от удара: своего, полученного, падения с обрыва.
    /// Копится в одну величину («травму») и гаснет; смещение считается
    /// от её КВАДРАТА — слабый укус почти не виден, удар Стража бьёт
    /// заметно, и разницу видно без чтения цифр.
    ///
    /// Двигается только ПОЛОЖЕНИЕ глаза, не yaw и не pitch. Тряска
    /// прицела сделала бы бой менее читаемым ровно там, где он должен
    /// стать более читаемым, и увела бы удар мимо цели без вины
    /// игрока.
    void addShake(f32 amount) {
        if (amount <= 0.f) return;
        shakeTrauma_ = std::min(1.f, shakeTrauma_ + amount);
    }
    void tickShake(f32 dt) {
        shakeTime_ += dt;
        shakeTrauma_ = std::max(0.f, shakeTrauma_ - dt * SHAKE_DECAY);
    }
    f32 shakeTrauma() const { return shakeTrauma_; }

    /// Смещение глаза от тряски, метры. Отдельным методом — чтобы
    /// проверке было что спросить, не собирая кадр.
    glm::vec3 shakeOffset() const {
        if (shakeTrauma_ <= 0.f) return glm::vec3(0.f);
        const f32 k = shakeTrauma_ * shakeTrauma_ * SHAKE_METERS;
        const f32 t = shakeTime_;
        // Три несоизмеримые частоты: сумма не повторяется на глаз и
        // не стоит ни одного случайного числа.
        return { std::sin(t * 37.1f)          * k,
                 std::sin(t * 43.7f + 1.7f)   * k,
                 std::sin(t * 31.3f + 3.1f)   * k };
    }

    /// Прибивает камеру намертво: ни followTarget, ни покачивание
    /// головы, ни ввод её больше не двигают.
    ///
    /// Владелец у камеры в отладочном режиме обязан быть ровно один.
    /// Раньше отладочные значения ставились ДО followTarget, и та
    /// пересчитывала position_ заново — совпадение держалось только на
    /// том, что рост глаз и тряска обнулены. Достаточно кому-нибудь
    /// поставить рост глаз позже, и сцена тихо разъезжается.
    void setDebugCamera(const glm::vec3& eye, f32 yaw, f32 pitch) {
        debugCamera_ = true;
        boom_        = -1.f;
        position_    = eye;
        targetPos_   = eye;
        yaw_         = yaw;
        pitch_       = pitch;
        bobPhase_    = 0.f;
        bobAmount_   = 0.f;
        firstEyeH_   = 0.f;
        firstPerson_ = true;
        shakeTrauma_ = 0.f;
    }
    bool debugCamera() const { return debugCamera_; }

    /// Вычислить позицию камеры с учётом коллизии. Вызывается после
    /// setTargetPosition и setYawPitch.
    ///
    /// `aimDir` — взгляд ЭТОГО кадра (forward()): поворот камеры идёт
    /// каждым кадром, и стрела обязана смотреть туда же. Взгляд игрока
    /// (Player::lookDir) считается тактом симуляции, 60 раз в секунду, и
    /// на частом экране ПК камера вокруг героя переставлялась ступеньками
    /// при плавно идущем повороте — дёргалась (поручение автора 13
    /// октября 2026). `dt` — шаг кадра: стрела отходит от стены плавно.
    void followTarget(world::VoxelWorld& world, const glm::vec3& aimDir, f32 dt = 0.f) {
        // Прибитую камеру не двигает никто.
        if (debugCamera_) return;
        // Камера ролика стоит там, куда её поставили.
        if (cinematic_) { position_ = targetPos_; return; }

        /// Сглаженная цель (чуть выше ступней для третьего лица)
        glm::vec3 pivot = targetPos_ + glm::vec3(0, thirdOff_, 0);

        if (firstPerson_) {
            /// Лёгкая тряска при ходьбе
            f32 bobY = std::sin(bobPhase_ * 2.f) * bobAmount_;
            f32 bobX = std::cos(bobPhase_) * bobAmount_ * 0.5f;
            /// Сдвиг по осям камеры. Берём общий right(): здесь стояла
            /// его копия с обратным знаком, и хотя покачивание головы
            /// симметрично и разницы не видно, в следующий раз эту
            /// формулу скопируют туда, где знак уже важен.
            position_ = targetPos_ + glm::vec3(0, firstEyeH_, 0)
                      + glm::vec3(0, bobY, 0)
                      + right() * bobX;
            boom_ = -1.f;   // вернулись в третье лицо — сразу на место
        } else {
            // Третье лицо: за спиной на thirdDist_, а мешает стена —
            // ближе (physics::cameraBoom; по нему же поднят прицел).
            //
            // К стене — сразу: она не должна влезть в кадр. От неё и к
            // новой дальности колеса — плавно: луч стрелы, задевая на
            // повороте рёбра блоков, давал длину то короче, то длиннее,
            // и камера хлопала туда-сюда каждый кадр. Переключение вида
            // и первый кадр — сразу (F5 — мгновенно, решение автора 13
            // октября 2026).
            //
            // Луч — до большей из длин: приблизили колесом, и стрела ещё
            // длиннее новой дальности — стена на этом отрезке тоже стена.
            const f32 reach = std::max(boom_, thirdDist_);
            const f32 clear = physics::cameraBoom(world, pivot, -aimDir, reach);
            const f32 want  = std::min(clear, thirdDist_);
            if (boom_ < 0.f || dt <= 0.f) boom_ = want;
            else {
                boom_ = std::min(boom_, clear);
                boom_ += (want - boom_) * (1.f - std::exp(-BOOM_EASE * dt));
            }
            position_ = pivot - aimDir * boom_;
            // Кадр без шага (меню, ролик) — и первый кадр игры после
            // него встаёт сразу, а не выезжает из стрелы меню.
            if (dt <= 0.f) boom_ = -1.f;
        }

        // Тряска кладётся ПОСЛЕ разрешения коллизии и намеренно мала
        // (см. SHAKE_METERS): смещение в считанные сантиметры не может
        // протащить камеру сквозь стену, а пересчитывать луч ради него
        // значило бы платить лучом за каждый удар.
        position_ += shakeOffset();
    }

    /// Направления (используются игроком и UBO)
    glm::vec3 forward() const {
        f32 cp = std::cos(pitch_), sp = std::sin(pitch_);
        return { cp * std::sin(yaw_), sp, cp * std::cos(yaw_) };
    }
    /// cross(forward, up) — то же, что первая строка поворота в lookAt.
    glm::vec3 right() const { return { -std::cos(yaw_), 0.f, std::sin(yaw_) }; }

    glm::mat4 view() const {
        return glm::lookAt(position_, position_ + forward(), glm::vec3(0,1,0));
    }
    /// На сколько градусов композитор повернёт наш кадр при выводе.
    /// Мы пообещали ему это через preTransform, значит поворачиваем
    /// содержимое сами — здесь, в проекции.
    void setSurfaceRotation(u32 degrees) { surfaceRot_ = degrees; }

    glm::mat4 projection() const {
        // При довороте на 90 или 270 стороны кадра меняются местами:
        // соотношение, посчитанное по буферу, надо перевернуть вместе
        // с картинкой. Раньше это знание жило в вызывающем коде, и
        // одно из двух мест про него забывало — мир выходил сплющен
        // поперёк (0.468 вместо 2.135). Теперь поворот и соотношение
        // считаются в одном месте и разойтись не могут.
        const bool swaps = (surfaceRot_ == 90 || surfaceRot_ == 270);
        const f32 a = (swaps && aspect_ > 0.f) ? 1.f / aspect_ : aspect_;
        // Обратная глубина: ближняя плоскость — 1, дальняя — 0 (ближняя и
        // дальняя переданы местами). float глубины густ у нуля, и вдали
        // его разряды достаются дальним поверхностям: прямая на 512
        // блоках давала шаг глубины в блок, и трава, край воды и листва
        // вдали мерцали (проверяющий #177). Конвейеры сравнивают
        // GREATER_OR_EQUAL, глубина очищается в 0 (vk::PipelineDesc).
        auto p = glm::perspective(glm::radians(fov_), a, far_, near_);
        p[1][1] *= -1.f;
        if (surfaceRot_ == 0) return p;
        // Знак проверен устройством, а не рассуждением. Без доворота
        // мир лежал на боку; доворот на -90 сделал его вверх ногами,
        // то есть добавил те же 90 градусов вместо того чтобы снять.
        // Значит знак обратный тому, что кажется очевидным из правила
        // «ось Y в координатах отсечения смотрит вниз».
        //
        // Путь этот запасной: обычно мы просим у композитора IDENTITY,
        // и сюда не попадаем вовсе.
        const f32 deg = surfaceRot_ == 90  ?  90.f
                      : surfaceRot_ == 270 ? -90.f : 180.f;
        return glm::rotate(glm::mat4(1.f), glm::radians(deg),
                           glm::vec3(0.f, 0.f, 1.f)) * p;
    }
    glm::mat4 viewProj() const { return projection() * view(); }

    /// Сколько экранных пикселей занимает одна мировая единица на
    /// расстоянии в одну единицу от камеры. Нужна тем, кто решает по
    /// НАСТОЯЩЕМУ размеру на экране, а не по расстоянию: размер
    /// зависит ещё и от поля зрения, и от разрешения.
    f32 pixelsPerUnit() const {
        const f32 half = std::tan(glm::radians(fov_) * 0.5f);
        return half > 1e-6f ? (f32)screenH_ * 0.5f / half : 0.f;
    }

    /// Отладочный вид террейна, 0 — обычная картинка. См. voxel.frag.
    void setDebugShading(i32 mode) { debugShading_ = mode; }

    CameraUbo toUbo(f32 timeSec) const {
        CameraUbo u;
        u.viewProj    = viewProj();
        u.invViewProj = glm::inverse(u.viewProj);
        u.cameraPos   = glm::vec4(position_, 1.f);
        // z — номер отладочного вида террейна (0 — обычная картинка).
        // Свободная компонента вместо отдельного конвейера: включать
        // вид можно на живом устройстве, не пересобирая шейдеры.
        u.screenSize  = glm::vec4((f32)screenW_, (f32)screenH_,
                                  (f32)debugShading_, 0.f);
        u.sunDir      = glm::vec4(sunDir_, skyLight_);
        u.fogParams   = glm::vec4(fogStart_, fogEnd_, timeOfDay_, timeSec);

        // ---- свет суток: считается здесь и только здесь ----
        //
        // Ровно те же выражения, что стояли во фрагментных шейдерах, —
        // но раз в кадр вместо раза на пиксель. См. комментарий к
        // CameraUbo.
        auto toLin = [](const glm::vec3& c) { return c * c; };

        const f32 day   = glm::clamp(skyLight_, 0.f, 1.f);
        const f32 above = glm::smoothstep(-0.10f, 0.06f, sunDir_.y);
        const glm::vec3 sunTint =
            toLin(glm::mix(glm::vec3(1.00f, 0.52f, 0.26f),
                           glm::vec3(1.00f, 0.97f, 0.92f),
                           glm::smoothstep(0.f, 0.30f, sunDir_.y)));
        // Пасмурное небо серое, и это касается не только неба: тем же
        // цветом красится туман вдали, и разойдись они — стык было бы
        // видно по всей линии горизонта. Поэтому тучи подмешиваются
        // ЗДЕСЬ, один раз, а не в каждом шейдере по-своему.
        const glm::vec3 overcastTint{ 0.60f, 0.62f, 0.66f };
        const glm::vec3 skyCol =
            glm::mix(skyColor_, overcastTint * (0.28f + 0.72f * day),
                     glm::clamp(cloud_, 0.f, 1.f) * 0.75f);

        const glm::vec3 skyLin = toLin(skyCol);
        const f32 skyMax = glm::max(glm::max(skyLin.r, skyLin.g),
                                    glm::max(skyLin.b, 0.001f));
        const glm::vec3 ambTint = glm::mix(glm::vec3(1.f), skyLin / skyMax, 0.55f);

        // Солнце тучи гасят, рассеянный свет — нет. Так оно и есть:
        // в пасмурный день теней не видно, а светло.
        const f32 sunThrough = 1.f - glm::clamp(cloud_, 0.f, 1.f) * 0.85f;

        u.skyColor  = glm::vec4(skyCol, day);
        u.sunLight  = glm::vec4(sunTint, day * above * sunThrough);
        u.ambLight  = glm::vec4(ambTint, glm::mix(0.14f, 0.60f, day));
        u.skyLinear = glm::vec4(skyLin, above);
        u.weather   = glm::vec4(cloud_, precip_, rainbow_, snowMix_);
        u.wind      = glm::vec4(wind_.x, wind_.y, timeSec, tintSeed_);

        // ---- точечные источники ----
        //
        // Цвет переводится в линейное здесь — там же, где цвет неба и
        // солнца. Мерцание тоже здесь: восемь синусов раз в кадр
        // против того же расчёта на каждый пиксель. Фаза разведена по
        // месту источника, иначе все факелы в пещере вспыхивают в
        // такт, как гирлянда.
        defaultGraphicsUbo(u);
        // Снос облаков — после полей по умолчанию: там он нулевой.
        u.clouds = glm::vec4((f32)cloudDrift_.x, (f32)cloudDrift_.y, 0.f, 0.f);
        setLiveWater(u, liveWaterUbo(waterOrigin(position_.x, position_.z), water_));

        u.lightInfo = glm::vec4((f32)lightCount_, (f32)carriedCount_,
                                meshLightRange_, meshLightFade_);
        for (u32 i = 0; i < MAX_GPU_LIGHTS; ++i) {
            if (i >= lightCount_) {
                u.lightPos[i]   = glm::vec4(0.f);
                u.lightColor[i] = glm::vec4(0.f);
                continue;
            }
            const PointLight& l = lights_[i];
            const f32 phase = l.pos.x * 1.7f + l.pos.y * 2.3f + l.pos.z * 3.1f;
            const f32 flick = 0.90f + 0.10f * std::sin(timeSec * 7.3f + phase)
                                    * std::sin(timeSec * 2.9f + phase * 0.7f);
            u.lightPos[i]   = glm::vec4(l.pos, l.radius);
            u.lightColor[i] = glm::vec4(toLin(l.color), l.power * flick);
        }
        return u;
    }

    math::Frustum frustum() const {
        return math::Frustum::fromViewProj(viewProj());
    }

    const glm::vec3& position() const { return position_; }
    const glm::vec3& sunDir() const   { return sunDir_; }

private:
    glm::vec3 position_{0};
    glm::vec3 targetPos_{0};
    glm::vec3 sunDir_{0.4f, 0.7f, 0.3f};
    f32 yaw_ = 0.f, pitch_ = -0.3f;
    f32 fov_ = 70.f;
    f32 aspect_ = 1.f;
    // Ближняя плоскость на пяти сантиметрах съедала точность буфера
    // глубины: она распределена обратно пропорционально расстоянию до
    // неё, и вдвое более дальняя плоскость даёт вдвое больше разрядов
    // на всю остальную сцену. Ближе десяти сантиметров камера всё
    // равно не подходит: её не пускают столкновения.
    f32 near_ = 0.1f, far_ = FAR_PLANE_MIN;
    f32 cloud_ = 0.f, precip_ = 0.f, rainbow_ = 0.f, snowMix_ = 0.f;
    glm::vec2 wind_{0.f};
    glm::dvec2 cloudDrift_{0.0};  ///< снос облаков, блоков (driftClouds)
    WaterClock water_;            ///< часы живой воды (driftClouds)
    f32       tintSeed_ = 0.f;
    i32 debugShading_ = 0;
    bool debugCamera_ = false;
    u32 screenW_ = 1080, screenH_ = 1920;
    u32 surfaceRot_ = 0;
    f32 fogStart_ = 150.f, fogEnd_ = 400.f;
    glm::vec3 skyColor_{0.55f, 0.72f, 0.92f};
    f32 skyLight_  = 1.f;
    PointLight lights_[MAX_GPU_LIGHTS]{};
    u32        lightCount_ = 0;
    u32        carriedCount_ = 0;
    /// Свет сетки — без предела, пока рендер не задал дальность: то же
    /// число, что config::MESH_LIGHT_ALL (1e6 − ширина во float точна).
    f32        meshLightRange_ = 1.0e6f;
    f32        meshLightFade_  = 32.f;
    f32 timeOfDay_ = 0.3f;

    bool firstPerson_ = false;
    bool cinematic_ = false;   ///< см. setCinematic

    /// За сколько гаснет полная травма: примерно полсекунды.
    static constexpr f32 SHAKE_DECAY  = 2.2f;
    /// Размах при полной травме, метры. Двенадцать сантиметров:
    /// заметно на кадре и не мешает целиться.
    static constexpr f32 SHAKE_METERS = 0.12f;

    f32 shakeTrauma_ = 0.f;
    f32 shakeTime_   = 0.f;

    /// Стрела третьего лица, метры: сглаженная длина (followTarget);
    /// меньше нуля — ставить сразу. Скорость подхода — доля 1 − e^(−k·dt):
    /// за полсекунды проходит ~95 % пути.
    static constexpr f32 BOOM_EASE = 6.f;
    f32 boom_ = -1.f;
    f32  firstEyeH_   = 1.62f;
    f32  thirdDist_   = 5.5f;
    f32  thirdOff_    = 1.10f;
    f32  bobPhase_ = 0.f, bobAmount_ = 0.f;
};

} // namespace render
