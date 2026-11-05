/**
 * @file settings_sweep.cpp
 * @brief Развёртка настроек: сочетания попарно и смены туда-обратно.
 */
#include "settings_sweep.h"
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace config {

std::vector<std::vector<u8>> pairwiseRows(const std::vector<u8>& levels) {
    const usize n = levels.size();
    // Пары значений факторов i < j — плоско: начало блока пары (i, j)
    // и номер a * levels[j] + b внутри.
    std::vector<std::vector<usize>> at(n, std::vector<usize>(n, 0));
    usize total = 0;
    for (usize i = 0; i < n; ++i)
        for (usize j = i + 1; j < n; ++j) {
            at[i][j] = total;
            total += (usize)levels[i] * levels[j];
        }
    std::vector<bool> covered(total, false);
    usize left = total;
    auto idx = [&](usize i, u8 a, usize j, u8 b) {
        return i < j ? at[i][j] + (usize)a * levels[j] + b : at[j][i] + (usize)b * levels[i] + a;
    };

    std::vector<std::vector<u8>> rows;
    while (left > 0) {
        // Затравка — первая непокрытая пара.
        std::vector<i32> row(n, -1);
        bool seeded = false;
        for (usize i = 0; i < n && !seeded; ++i)
            for (usize j = i + 1; j < n && !seeded; ++j)
                for (u8 a = 0; a < levels[i] && !seeded; ++a)
                    for (u8 b = 0; b < levels[j] && !seeded; ++b)
                        if (!covered[idx(i, a, j, b)]) {
                            row[i] = a;
                            row[j] = b;
                            seeded = true;
                        }
        // Прочие факторы — по порядку: значение, закрывающее больше
        // непокрытых пар с уже выбранными.
        for (usize k = 0; k < n; ++k) {
            if (row[k] >= 0) continue;
            u8 best = 0;
            usize bestGain = 0;
            for (u8 v = 0; v < levels[k]; ++v) {
                usize gain = 0;
                for (usize m = 0; m < n; ++m)
                    if (m != k && row[m] >= 0 && !covered[idx(k, v, m, (u8)row[m])]) ++gain;
                if (gain > bestGain) { bestGain = gain; best = v; }
            }
            row[k] = best;
        }
        std::vector<u8> out(n);
        for (usize i = 0; i < n; ++i) out[i] = (u8)row[i];
        for (usize i = 0; i < n; ++i)
            for (usize j = i + 1; j < n; ++j) {
                const usize c = idx(i, out[i], j, out[j]);
                if (!covered[c]) { covered[c] = true; --left; }
            }
        rows.push_back(std::move(out));
    }
    return rows;
}

namespace {

/// Фактор перебора: имя, число значений и как поставить значение.
struct Factor {
    const char* name;
    u8 levels;
    void (*apply)(Settings&, u8);
};

/// Что меняет игрок во вкладках «Графика» и «Интерфейс» и что требует
/// пересборки: разрешение, сглаживание, тени, режим показа, дальность,
/// растения, тяжёлая нагрузка; интерфейс — масштаб, язык, рука.
/// Значения — крайние и середина.
const Factor FACTORS[] = {
    { "render_scale", 3, [](Settings& s, u8 v) {
          s.graphics.renderScale = v == 0 ? RENDER_SCALE_MIN : v == 1 ? 75 : RENDER_SCALE_MAX; } },
    { "view_distance", 3, [](Settings& s, u8 v) {
          s.graphics.viewDistance = v == 0 ? VIEW_DISTANCE_MIN : v == 1 ? 8 : VIEW_DISTANCE_SAFE; } },
    { "vsync", 2, [](Settings& s, u8 v) { s.graphics.vsync = v != 0; } },
    { "fps_limit", 3, [](Settings& s, u8 v) { s.graphics.fpsLimit = FPS_LIMITS[v]; } },
    { "dynamic_resolution", 3, [](Settings& s, u8 v) { s.graphics.dynamicRes = (DynamicResolution)v; } },
    { "vegetation", 4, [](Settings& s, u8 v) { s.graphics.vegetation = (VegetationQuality)v; } },
    { "vegetation_animation", 2, [](Settings& s, u8 v) { s.graphics.vegetationAnim = v != 0; } },
    { "sky", 3, [](Settings& s, u8 v) { s.graphics.sky = (SkyQuality)v; } },
    { "particles", 4, [](Settings& s, u8 v) { s.graphics.particles = (ParticleQuality)v; } },
    { "ambient_occlusion", 3, [](Settings& s, u8 v) { s.graphics.ao = (AoQuality)v; } },
    { "dynamic_lights", 3, [](Settings& s, u8 v) { s.graphics.lights = (LightQuality)v; } },
    { "shadows", 4, [](Settings& s, u8 v) { s.graphics.shadows = (ShadowQuality)v; } },
    { "anti_aliasing", 4, [](Settings& s, u8 v) { s.graphics.antiAliasing = (AntiAliasing)v; } },
    { "entity_distance", 3, [](Settings& s, u8 v) { s.graphics.entityDistance = (EntityDistance)v; } },
    { "object_detail", 3, [](Settings& s, u8 v) { s.graphics.objectDetail = (ObjectDetail)v; } },
    { "flora_far", 2, [](Settings& s, u8 v) { s.graphics.floraFar = v != 0; } },
    { "shadow_flora", 2, [](Settings& s, u8 v) { s.graphics.shadowFlora = v != 0; } },
    { "auto_tune", 2, [](Settings& s, u8 v) { s.graphics.autoTune = v != 0; } },
    { "heavy_load", 2, [](Settings& s, u8 v) {
          s.graphics.heavyLoad = v != 0;
          s.graphics.heavyLiveWater = v != 0; } },
    { "brightness", 2, [](Settings& s, u8 v) { s.graphics.brightness = v ? BRIGHTNESS_MAX : BRIGHTNESS_MIN; } },
    { "fov", 2, [](Settings& s, u8 v) { s.graphics.fov = v ? FOV_MAX : FOV_MIN; } },
    { "ui_scale", 3, [](Settings& s, u8 v) { s.uiScale = v == 0 ? UI_SCALE_MIN : v == 1 ? 1.f : UI_SCALE_MAX; } },
    { "language", 2, [](Settings& s, u8 v) { s.language = (Language)v; } },
    { "joystick_left", 2, [](Settings& s, u8 v) { s.joystickLeftHanded = v != 0; } },
    { "show_minimap", 2, [](Settings& s, u8 v) { s.showMinimap = v != 0; } },
    { "show_fps", 2, [](Settings& s, u8 v) { s.showFps = v != 0; s.showCoordinates = v != 0; } },
};
constexpr usize FACTOR_COUNT = sizeof(FACTORS) / sizeof(FACTORS[0]);

} // namespace

std::vector<u8> SettingsSweep::factorLevels() {
    std::vector<u8> l;
    for (const Factor& f : FACTORS) l.push_back(f.levels);
    return l;
}

Settings SettingsSweep::applyRow(const Settings& base, const std::vector<u8>& row) {
    Settings s = base;
    s.graphics.preset = GraphicsPreset::Custom;
    for (usize i = 0; i < FACTOR_COUNT && i < row.size(); ++i) FACTORS[i].apply(s, row[i]);
    s.clamp();
    return s;
}

void SettingsSweep::keepService(const Settings& live, Settings& next) {
    next.lastProfile = live.lastProfile;
    next.lastSlot    = live.lastSlot;
    next.hudHintsSeen = live.hudHintsSeen;
    next.inputBinds  = live.inputBinds;
    next.graphics.tuneDepth            = live.graphics.tuneDepth;
    next.graphics.viewDistanceLimit    = live.graphics.viewDistanceLimit;
    next.graphics.worldMemoryMb        = live.graphics.worldMemoryMb;
    next.graphics.viewDistanceFarLimit = live.graphics.viewDistanceFarLimit;
    next.graphics.worldMemoryFarMb     = live.graphics.worldMemoryFarMb;
}

std::vector<SettingsSweep::Step> SettingsSweep::plan(const Settings& base) {
    const std::vector<std::vector<u8>> rows = pairwiseRows(factorLevels());
    std::vector<u8> lo(FACTOR_COUNT, 0), hi(FACTOR_COUNT);
    for (usize i = 0; i < FACTOR_COUNT; ++i) hi[i] = (u8)(FACTORS[i].levels - 1);

    std::vector<Step> pass;
    // Пресеты — как их выбирает меню: поля пресета задаёт он сам.
    const GraphicsPreset PRESETS[] = { GraphicsPreset::Low, GraphicsPreset::Medium,
                                       GraphicsPreset::High, GraphicsPreset::Maximum };
    for (GraphicsPreset p : PRESETS) {
        Step st{ base, std::string("пресет ") + toKey(p) };
        st.s.graphics.preset = p;
        applyPreset(st.s.graphics);
        st.s.clamp();
        pass.push_back(std::move(st));
    }
    char name[48];
    for (usize r = 0; r < rows.size(); ++r) {
        std::snprintf(name, sizeof(name), "попарно %zu из %zu", r + 1, rows.size());
        pass.push_back({ applyRow(base, rows[r]), name });
    }
    // Крайности туда-обратно: всё самое лёгкое и всё самое тяжёлое.
    for (int k = 0; k < 3; ++k) {
        pass.push_back({ applyRow(base, lo), "всё по низу" });
        pass.push_back({ applyRow(base, hi), "всё по верху" });
    }

    std::vector<Step> steps;
    steps.push_back({ base, "исходные", true });
    static const char* const AFTER[PASSES] = { "исходные после первого прохода",
                                               "исходные после второго прохода",
                                               "исходные после третьего прохода" };
    for (int p = 0; p < PASSES; ++p) {
        steps.insert(steps.end(), pass.begin(), pass.end());
        // Перед замером — всё по низу: мир сжимается до малой дальности, и
        // исходные грузят ровно свой круг. Сразу после «всё по верху» в
        // полосе выгрузки оставалось сколько успело загрузиться — 161…257
        // чанков, и занятая куча скакала вместе с ними (VAL-001).
        steps.push_back({ applyRow(base, lo), "всё по низу перед замером" });
        steps.push_back({ base, AFTER[p], true });
    }
    return steps;
}

} // namespace config
