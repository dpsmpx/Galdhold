/**
 * @file script.cpp
 * @brief Презентация: сценарий — кадры, переходы камеры, текст и небо.
 */
#include "script.h"
#include "scene.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace present {

namespace {


// ---- Кадры ----
//
// Сцена — окрестности деревни у слияния двух рек в мире с зерном
// scene.h::SCENE_SEED: деревня из пяти домов на террасах, хвойный
// лес, луг к северу, горы на юго-востоке. Координаты — мировые, по
// этой местности; площадки, которые на ней выстроены (скала для
// добычи, стол предметов), описаны в scene.cpp.
//
// Время суток в кадрах идёт только вперёд: переход от ночи к дню
// проходит через рассвет, а не отматывает закат обратно.
const Shot SHOTS[] = {
    { Beat::Title, 9.0f,
      { -24.f, 104.f, -44.f }, { -8.f, 96.f, -30.f },
      { 52.f, 48.f, 52.f }, { 56.f, 48.f, 56.f },
      0.30f, 0.32f,  0.25f, 0.25f,  0.f, 0.f,  0.f, 0.f,
      "An open voxel world",
      "Mountains, valleys, forests and villages grow from a single seed: "
      "the same seed always gives the same world.",
      "World" },

    // С юга, над рекой: слияние двух русел и деревня на террасах.
    { Beat::Rivers, 8.5f,
      { 14.f, 60.f, 104.f }, { 60.f, 58.f, 108.f },
      { 44.f, 45.f, 70.f }, { 92.f, 45.f, 82.f },
      0.33f, 0.35f,  0.3f, 0.3f,  0.f, 0.f,  0.f, 0.f,
      "Rivers with a history",
      "One drainage network carves the valleys: tributaries meet, "
      "lakes fill the hollows and wet banks turn green.",
      "Rivers" },

    // Вдоль площади с колодцем: жители гуляют, стражник обходит,
    // староста и торговец ждут на своих местах.
    { Beat::Village, 10.f,
      { 36.f, 56.5f, 39.5f }, { 49.f, 56.f, 39.5f },
      { 41.5f, 52.8f, 50.5f }, { 45.5f, 52.8f, 50.5f },
      0.36f, 0.38f,  0.3f, 0.3f,  0.f, 0.f,  0.f, 0.f,
      "Villages that live their own life",
      "Four ways of village life and seven roles: the elder gives quests, "
      "the trader sells, the guard protects. No two villagers look alike.",
      "Village" },

    // Низко, на уровне травы: сосняк к северу от луга. Высоты здесь
    // и у трёх кадров ниже — над площадкой деревни (earthworks.h):
    // она подняла землю у луга и стола на блок, и вровень с ней
    // поднят рисунок.
    { Beat::Flora, 8.5f,
      { 46.f, 52.2f, -10.5f }, { 51.f, 52.0f, -11.5f },
      { 47.5f, 52.6f, -21.f }, { 52.5f, 52.6f, -21.f },
      0.39f, 0.41f,  0.3f, 0.3f,  0.f, 0.f,  0.f, 0.f,
      "Plants smaller than a block",
      "Trees, bushes, grass and flowers are built from voxels four to "
      "eight times smaller than a block and grow in groves and meadows.",
      "Plants" },

    // Из-за плеча героя: руда перед ним, рамка набивает удары.
    { Beat::Mining, 9.5f,
      { 5.4f, 53.4f, -3.0f }, { 5.9f, 53.2f, -2.4f },
      { 8.3f, 52.3f, 0.0f }, { 8.4f, 52.2f, 0.1f },
      0.42f, 0.43f,  0.3f, 0.3f,  0.f, 0.f,  0.f, 0.f,
      "Mining takes time",
      "Fists take only loose ground; stone, ore and wood need a pickaxe "
      "or an axe of the right tier. Tools wear out and are repaired.",
      "Mining" },

    // Навстречу герою: материалы на земле перед камерой сходятся в
    // кирку, и она летит ему в руку.
    { Beat::Crafting, 9.f,
      { 32.0f, 53.0f, 1.8f }, { 31.6f, 52.8f, 1.5f },
      { 29.5f, 51.7f, -1.2f }, { 29.5f, 51.7f, -1.1f },
      0.44f, 0.45f,  0.3f, 0.3f,  0.f, 0.f,  0.f, 0.f,
      "Craft from what you gather",
      "No starting kit: sticks fall from leaves, flint from gravel - and "
      "here is the first pickaxe. 57 recipes, in the field and at stations.",
      "Crafting" },

    // Вдоль стола, из-за него и сверху: герой бросает предметы к
    // камере, за ним — деревня. Числа — для стола с левым концом в
    // BENCH_PREFER на высоте 49; кадр сдвигается за найденным местом
    // стола (shots(), benchSite).
    { Beat::Items, 9.f,
      { 31.f, 54.6f, -14.4f }, { 35.f, 54.6f, -14.4f },
      { 32.5f, 51.3f, -9.f }, { 36.5f, 51.3f, -9.f },
      0.46f, 0.47f,  0.3f, 0.3f,  0.f, 0.f,  0.f, 0.f,
      "Every item is a model",
      "Tools, weapons, potions and food are made of small voxels. Loot "
      "hovers, sparkles with its rarity color and flies to the player.",
      "Items" },

    // С края луга: стадо пасётся, волк и кабан ходят поодаль.
    { Beat::Creatures, 10.f,
      { 62.f, 54.4f, -16.5f }, { 70.f, 54.1f, -17.5f },
      { 65.f, 50.3f, -5.5f }, { 70.f, 50.3f, -5.f },
      0.48f, 0.50f,  0.3f, 0.3f,  0.f, 0.f,  0.f, 0.f,
      "A living world",
      "Twelve kinds of creatures: peaceful herds, predators and bosses. "
      "They walk with the same physics as the player.",
      "Creatures" },

    // Сбоку от поединка: замахи обоих видны в профиль.
    { Beat::Combat, 10.f,
      { 72.6f, 54.0f, 7.0f }, { 74.4f, 53.8f, 7.4f },
      { 73.9f, 53.0f, 11.5f }, { 73.9f, 53.0f, 11.5f },
      0.52f, 0.54f,  0.3f, 0.3f,  0.f, 0.f,  0.f, 0.f,
      "Combat you can read",
      "Every blow starts with a wind-up. Block it, parry at the last "
      "moment or dash aside; Resonance grows with every hit.",
      "Combat" },

    // Спиной к низкому солнцу: радуга встаёт напротив него, когда
    // дождь кончается и небо расчищается.
    { Beat::Weather, 11.f,
      { 27.f, 65.f, 46.f }, { 33.f, 64.5f, 42.f },
      { 61.1f, 71.f, 26.f }, { 67.1f, 70.5f, 22.f },
      0.69f, 0.71f,  0.95f, 0.35f,  0.85f, 0.f,  0.f, 1.f,
      "Weather made of cyclones",
      "Clouds with thickness and shadow, rain, snow and storms come and "
      "go - and a rainbow when the sky clears.",
      "Weather" },

    // Ночь у колодца: факелы загораются по одному, у героя — свой.
    { Beat::Night, 10.f,
      { 36.f, 56.f, 42.f }, { 38.f, 55.6f, 44.f },
      { 43.5f, 52.6f, 51.5f }, { 43.5f, 52.6f, 51.5f },
      0.90f, 0.92f,  0.15f, 0.15f,  0.f, 0.f,  0.f, 0.f,
      "Night is dark, fire is warm",
      "Real light: torches, lanterns and a flame in your hand. The day "
      "turns into night, and the night brings danger.",
      "Night" },

    // Рассвет: камера поднимается над деревней и уходит в небо.
    { Beat::Finale, 9.5f,
      { 40.f, 78.f, 12.f }, { 4.f, 112.f, -40.f },
      { 50.f, 50.f, 54.f }, { 50.f, 50.f, 56.f },
      0.26f, 0.29f,  0.3f, 0.3f,  0.f, 0.f,  0.f, 0.f,
      "Your story begins here",
      "Open world, crafting, combat, villages and quests. "
      "Build, explore, survive.",
      "Finale" },
};
constexpr u32 SHOT_COUNT = (u32)(sizeof(SHOTS) / sizeof(SHOTS[0]));
static_assert(SHOT_COUNT == (u32)Beat::Count, "по кадру на каждую тему, по порядку");

/// Кубический Эрмит: точка и скорость в начале и в конце. Скорости —
/// те, с которыми камера едет в соседних кадрах: переход подхватывает
/// движение, а не начинает его с места рывком.
glm::vec3 hermite(const glm::vec3& p0, const glm::vec3& v0,
                  const glm::vec3& p1, const glm::vec3& v1, f32 T, f32 s)
{
    const f32 s2 = s * s, s3 = s2 * s;
    const f32 h00 = 2.f * s3 - 3.f * s2 + 1.f;
    const f32 h10 = s3 - 2.f * s2 + s;
    const f32 h01 = -2.f * s3 + 3.f * s2;
    const f32 h11 = s3 - s2;
    return p0 * h00 + v0 * (T * h10) + p1 * h01 + v1 * (T * h11);
}

} // namespace

f32 dayForward(f32 a, f32 b, f32 u) {
    f32 d = b - a;
    if (d < 0.f) d += 1.f;
    const f32 v = a + d * u;
    return v - std::floor(v);
}

const Shot* shots() {
    // Кадр стола — от его места (scene.h, benchSite): оно ищется по
    // миру ролика один раз, и кадр едет за ним.
    static const std::array<Shot, SHOT_COUNT> all = [] {
        std::array<Shot, SHOT_COUNT> a{};
        std::copy(std::begin(SHOTS), std::end(SHOTS), a.begin());
        const BenchSite& b = benchSite();
        const glm::vec3 shift{ (f32)(b.x0 - BENCH_PREFER.x), (f32)(b.y - 49), (f32)(b.z - BENCH_PREFER.y) };
        Shot& items = a[(u32)Beat::Items];
        items.eyeA += shift;
        items.eyeB += shift;
        items.lookA += shift;
        items.lookB += shift;
        return a;
    }();
    return all.data();
}
u32 shotCount() { return SHOT_COUNT; }

f32 transitionAfter(u32 i) {
    const Shot& a = shots()[i % SHOT_COUNT];
    const Shot& b = shots()[(i + 1) % SHOT_COUNT];
    const f32 dist = glm::length(b.eyeA - a.eyeB);
    return std::clamp(dist / FLIGHT_SPEED, TRANSITION_S, TRANSITION_MAX_S);
}

f32 totalDuration() {
    f32 t = 0.f;
    for (u32 k = 0; k < SHOT_COUNT; ++k) t += shots()[k].hold + transitionAfter(k);
    return t;
}

f32 shotStart(u32 i) {
    f32 t = 0.f;
    for (u32 k = 0; k < i && k < SHOT_COUNT; ++k) t += shots()[k].hold + transitionAfter(k);
    return t;
}

void lookAngles(const glm::vec3& eye, const glm::vec3& look, f32& yaw, f32& pitch) {
    const glm::vec3 d = look - eye;
    const f32 len = glm::length(d);
    if (len < 1e-5f) { yaw = 0.f; pitch = 0.f; return; }
    yaw   = std::atan2(d.x, d.z);
    pitch = std::asin(std::clamp(d.y / len, -1.f, 1.f));
}

f32 smooth(f32 s) { s = std::clamp(s, 0.f, 1.f); return s * s * (3.f - 2.f * s); }

glm::vec3 turnLook(const glm::vec3& eyeA, const glm::vec3& lookA,
                   const glm::vec3& eyeB, const glm::vec3& lookB,
                   const glm::vec3& eye, f32 u) {
    f32 y0, p0, y1, p1;
    lookAngles(eyeA, lookA, y0, p0);
    lookAngles(eyeB, lookB, y1, p1);
    const f32 yaw   = y0 + std::remainder(y1 - y0, 2.f * PI) * u;
    const f32 pitch = glm::mix(p0, p1, u);
    const f32 reach = glm::mix(glm::length(lookA - eyeA), glm::length(lookB - eyeB), u);
    return eye + glm::vec3(std::cos(pitch) * std::sin(yaw), std::sin(pitch),
                           std::cos(pitch) * std::cos(yaw)) * reach;
}

Sample sample(f32 t) {
    Sample out;
    const f32 total = totalDuration();
    if (!(t >= 0.f)) t = 0.f;
    t = std::fmod(t, total);
    out.progress = t / total;

    // Начала кадров копятся тем же сложением, что и в shotStart():
    // перемотка на shotStart(i) обязана попасть в показ кадра, а не в
    // последнюю тысячную перехода к нему.
    f32 start = 0.f;
    for (u32 i = 0; i < SHOT_COUNT; ++i) {
        const Shot& s = shots()[i];
        const f32 T = transitionAfter(i);
        const f32 holdEnd = start + s.hold;
        const f32 next = start + (s.hold + T);
        if (t < holdEnd) {
            // ---- Показ кадра ----
            const f32 local = t - start;
            const f32 f = local / s.hold;
            out.shot = i;
            out.local = local;
            out.eye  = glm::mix(s.eyeA, s.eyeB, f);
            out.look = glm::mix(s.lookA, s.lookB, f);
            out.timeOfDay = dayForward(s.dayA, s.dayB, f);
            out.cloud   = glm::mix(s.cloudA, s.cloudB, f);
            out.rain    = glm::mix(s.rainA, s.rainB, f);
            out.rainbow = glm::mix(s.rainbowA, s.rainbowB, f);
            out.textAlpha = std::clamp(std::min(local, s.hold - local) / TEXT_FADE_S, 0.f, 1.f);
            lookAngles(out.eye, out.look, out.yaw, out.pitch);
            return out;
        }
        if (t < next || i + 1 == SHOT_COUNT) {
            // ---- Переход к следующему ----
            const u32 j = (i + 1) % SHOT_COUNT;
            const Shot& n = shots()[j];
            const f32 s01 = std::clamp((t - holdEnd) / T, 0.f, 1.f);
            const glm::vec3 v0 = (s.eyeB - s.eyeA) / s.hold;
            const glm::vec3 v1 = (n.eyeB - n.eyeA) / n.hold;
            glm::vec3 eye = hermite(s.eyeB, v0, n.eyeA, v1, T, s01);
            // Дугой вверх: камера перелетает, а не протыкает холм
            // между двумя местами. sin² — скорость подъёма на концах
            // нулевая, и дуга не ломает хода.
            const f32 dist = glm::length(n.eyeA - s.eyeB);
            const f32 lift = std::clamp(dist * 0.18f, 0.f, 18.f);
            const f32 arc = std::sin(PI * s01);
            eye.y += lift * arc * arc;

            // Взгляд поворачивается углом по кратчайшей дуге, с разгоном
            // и торможением (turnLook).
            const f32 u = smooth(s01);

            out.shot = j;
            out.local = (t - holdEnd) - T;   // < 0: до показа
            out.transition = true;
            out.eye = eye;
            out.look = turnLook(s.eyeB, s.lookB, n.eyeA, n.lookA, eye, u);
            out.timeOfDay = dayForward(s.dayB, n.dayA, u);
            out.cloud   = glm::mix(s.cloudB, n.cloudA, u);
            out.rain    = glm::mix(s.rainB, n.rainA, u);
            out.rainbow = glm::mix(s.rainbowB, n.rainbowA, u);
            out.textAlpha = 0.f;
            lookAngles(out.eye, out.look, out.yaw, out.pitch);
            return out;
        }
        start = next;
    }
    return out;
}

} // namespace present
