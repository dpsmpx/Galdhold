/**
 * @file settings.cpp
 * @brief Настройки, локализация, счётчик игрового времени.
 */
#include "settings.h"
#include "../core/file_io.h"
#include "../core/log.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <string>
#include <vector>

namespace config {

namespace {

Settings gSettings;

// Простой формат "key=value\n". Парсинг — split по '='.
struct KV {
    char key[64];
    char value[128];
};

/// Пробелы по краям ключа и значения — не значащие.
///
/// Раньше не обрезались вовсе, и «debug_scene = true» не совпадало
/// ни с одним ключом: разбор отдавал ключ «debug_scene » с пробелом
/// на конце. Файл при этом читался молча и без жалоб, настройка
/// просто не применялась.
///
/// Сам движок пишет файл без пробелов, поэтому на своих же файлах
/// это не всплывало никогда. Всплывало на тех, что правят руками, —
/// а именно так включают диагностические ключи на устройстве
/// (docs/SETTINGS.md, «Диагностика»).
void trimSpan(const char*& begin, const char*& end) {
    while (begin < end && (*begin == ' ' || *begin == '\t')) ++begin;
    while (end > begin) {
        const char c = end[-1];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') --end;
        else break;
    }
}

void copySpan(char* dst, usize cap, const char* begin, const char* end) {
    usize n = (usize)(end - begin);
    if (n >= cap) n = cap - 1;
    std::memcpy(dst, begin, n);
    dst[n] = '\0';
}

bool parseLine(const char* line, KV& out) {
    if (!line) return false;

    const char* lineEnd = line + std::strlen(line);
    const char* p = line;
    trimSpan(p, lineEnd);
    if (p == lineEnd) return false;
    // Комментарий и заголовок раздела — не пары «ключ-значение».
    if (*p == '#' || *p == ';' || *p == '[') return false;

    const char* eq = std::strchr(p, '=');
    if (!eq || eq >= lineEnd) return false;

    const char* kb = p;
    const char* ke = eq;
    trimSpan(kb, ke);
    if (kb == ke) return false;

    const char* vb = eq + 1;
    const char* ve = lineEnd;
    trimSpan(vb, ve);

    copySpan(out.key,   sizeof(out.key),   kb, ke);
    copySpan(out.value, sizeof(out.value), vb, ve);
    return true;
}

f32 readF32(const char* v, f32 def) {
    char* end = nullptr;
    f32 r = std::strtof(v, &end);
    if (end == v) return def;
    return r;
}

i32 readI32(const char* v, i32 def) {
    char* end = nullptr;
    long r = std::strtol(v, &end, 10);
    if (end == v) return def;
    return (i32)r;
}

bool readBool(const char* v, bool def) {
    if (!v) return def;
    if (std::strcmp(v, "1") == 0) return true;
    if (std::strcmp(v, "0") == 0) return false;
    if (std::strcmp(v, "true") == 0) return true;
    if (std::strcmp(v, "false") == 0) return false;
    return def;
}

} // namespace

const char* languageCode(Language l) {
    switch (l) {
        case Language::English: return "en";
        case Language::Russian: return "ru";
        default:                return "en";
    }
}

const char* languageName(Language l) {
    switch (l) {
        case Language::English: return "English";
        case Language::Russian: return "Русский";
        default:                return "?";
    }
}

namespace {

/// Пределы дробных полей — одним списком для clamp и isValid: что
/// clamp приводит, то isValid и проверяет (ROADMAP 4.2, шаг 2).
struct FloatRange {
    f32 Settings::* field;
    f32 lo, hi;
};
constexpr FloatRange FLOAT_RANGES[] = {
    { &Settings::cameraSensitivity, 0.1f,  5.0f },
    { &Settings::cameraDistance,    1.f,   10.f },
    { &Settings::cameraShake,       0.f,   1.f },
    { &Settings::joystickRadius,    80.f,  220.f },
    { &Settings::joystickDeadzone,  0.05f, 0.40f },
    { &Settings::joystickOpacity,   0.2f,  1.0f },
    { &Settings::buttonScale,       0.6f,  1.6f },
    { &Settings::buttonOpacity,     0.2f,  1.0f },
    { &Settings::uiScale,           UI_SCALE_MIN, UI_SCALE_MAX },
    { &Settings::uiOpacity,         0.4f,  1.0f },
    { &Settings::masterVolume,      0.f,   1.f },
    { &Settings::musicVolume,       0.f,   1.f },
    { &Settings::sfxVolume,         0.f,   1.f },
    { &Settings::autosaveInterval,  60.f,  900.f },   // сек
};
/// Сдвиг кнопки — не больше ширины экрана в NDC: штатное место внутри
/// экрана, кнопка — тоже. Элемент HUD на экране держит раскладка
/// (HudLayout): здесь — только предел, за которым число заведомо
/// испорчено. Размер — поверх общего масштаба.
constexpr f32 BUTTON_OFFSET_MAX = 2.f;
constexpr f32 HUD_OFFSET_MAX    = 4000.f;
constexpr f32 ITEM_SIZE_MIN = 0.6f, ITEM_SIZE_MAX = 1.6f;
/// Окно не меньше, чем влезает интерфейс (FIT_SHORT_SIDE_DP), и не
/// больше разумного: размер приходит из файла, который можно править.
constexpr i32 WINDOW_W_MIN = 640, WINDOW_H_MIN = 360, WINDOW_MAX = 16384;
constexpr i32 DEBUG_SHADING_MAX = 6;
/// Слотов прошлого мира: save::SaveSlotManager::NUM_PROFILES и NUM_SLOTS.
constexpr i32 LAST_SLOTS = 3;

/// Как std::clamp, но NaN — к умолчанию: сквозь std::clamp он проходит
/// как есть (сравнения с ним ложны), и «ui_scale=nan» из файла, правленого
/// руками или однажды записанного с NaN, ломал бы раскладку каждый
/// запуск (ROADMAP 4.2; так же — GraphicsSettings::clamp).
f32 clampF(f32 v, f32 lo, f32 hi, f32 def) { return v == v ? std::clamp(v, lo, hi) : def; }
bool inF(f32 v, f32 lo, f32 hi) { return v >= lo && v <= hi; }

const Settings& defaults() {
    static const Settings d{};
    return d;
}

} // namespace

void Settings::clamp() {
    const Settings& d = defaults();
    for (const FloatRange& r : FLOAT_RANGES) this->*r.field = clampF(this->*r.field, r.lo, r.hi, d.*r.field);
    windowW = std::clamp(windowW, WINDOW_W_MIN, WINDOW_MAX);
    windowH = std::clamp(windowH, WINDOW_H_MIN, WINDOW_MAX);
    for (u32 i = 0; i < BUTTON_SLOTS; ++i) {
        buttonOffsetX[i] = clampF(buttonOffsetX[i], -BUTTON_OFFSET_MAX, BUTTON_OFFSET_MAX, 0.f);
        buttonOffsetY[i] = clampF(buttonOffsetY[i], -BUTTON_OFFSET_MAX, BUTTON_OFFSET_MAX, 0.f);
        buttonSize[i]    = clampF(buttonSize[i], ITEM_SIZE_MIN, ITEM_SIZE_MAX, d.buttonSize[i]);
    }
    for (u32 i = 0; i < HUD_ITEMS; ++i) {
        hudItemX[i]    = clampF(hudItemX[i], -HUD_OFFSET_MAX, HUD_OFFSET_MAX, 0.f);
        hudItemY[i]    = clampF(hudItemY[i], -HUD_OFFSET_MAX, HUD_OFFSET_MAX, 0.f);
        hudItemSize[i] = clampF(hudItemSize[i], ITEM_SIZE_MIN, ITEM_SIZE_MAX, d.hudItemSize[i]);
    }
    graphics.clamp();
    debugShading       = std::clamp(debugShading, 0, DEBUG_SHADING_MAX);
    renderPasses      &= 0x3Fu;

    // Слот прошлого мира: либо оба числа в своих границах, либо
    // «ничего». Полупустая пара (профиль есть, слота нет) означала бы
    // загрузку из слота -1.
    if (lastProfile < 0 || lastSlot < 0 ||
        lastProfile >= LAST_SLOTS || lastSlot >= LAST_SLOTS) {
        lastProfile = -1;
        lastSlot    = -1;
    }
    u8 langIdx = (u8)language;
    if (langIdx >= (u8)Language::Count) language = Language::English;
}

bool Settings::isValid() const {
    for (const FloatRange& r : FLOAT_RANGES)
        if (!inF(this->*r.field, r.lo, r.hi)) return false;
    if (windowW < WINDOW_W_MIN || windowW > WINDOW_MAX) return false;
    if (windowH < WINDOW_H_MIN || windowH > WINDOW_MAX) return false;
    for (u32 i = 0; i < BUTTON_SLOTS; ++i)
        if (!inF(buttonOffsetX[i], -BUTTON_OFFSET_MAX, BUTTON_OFFSET_MAX) ||
            !inF(buttonOffsetY[i], -BUTTON_OFFSET_MAX, BUTTON_OFFSET_MAX) ||
            !inF(buttonSize[i], ITEM_SIZE_MIN, ITEM_SIZE_MAX))
            return false;
    for (u32 i = 0; i < HUD_ITEMS; ++i)
        if (!inF(hudItemX[i], -HUD_OFFSET_MAX, HUD_OFFSET_MAX) ||
            !inF(hudItemY[i], -HUD_OFFSET_MAX, HUD_OFFSET_MAX) ||
            !inF(hudItemSize[i], ITEM_SIZE_MIN, ITEM_SIZE_MAX))
            return false;
    if (!graphics.isValid()) return false;
    if (debugShading < 0 || debugShading > DEBUG_SHADING_MAX) return false;
    if ((renderPasses & ~0x3Fu) != 0) return false;
    const bool noWorld = lastProfile == -1 && lastSlot == -1;
    const bool world = lastProfile >= 0 && lastSlot >= 0 && lastProfile < LAST_SLOTS && lastSlot < LAST_SLOTS;
    if (!noWorld && !world) return false;
    if ((u8)language >= (u8)Language::Count) return false;
    return true;
}

bool Settings::save(const std::string& path) const {
    // Пишем во временный файл и подменяем им старый: запись прямо в
    // settings.ini, прерванная убийством процесса (Android делает так
    // с фоновыми приложениями) или нехваткой места, оставляла пустой
    // или обрезанный файл — и все настройки молча сбрасывались.
    const std::string tmpPath = path + ".tmp";
    FILE* f = sys::openFile(tmpPath.c_str(), "wb");
    if (!f) {
        LOGE("Settings: не удалось открыть %s для записи", tmpPath.c_str());
        return false;
    }

    auto w = [&](const char* key, const char* value) {
        std::fprintf(f, "%s=%s\n", key, value);
    };
    auto wf = [&](const char* key, f32 v) {
        std::fprintf(f, "%s=%.4f\n", key, v);
    };
    auto wi = [&](const char* key, i32 v) {
        std::fprintf(f, "%s=%d\n", key, v);
    };
    auto wb = [&](const char* key, bool v) {
        std::fprintf(f, "%s=%d\n", key, v ? 1 : 0);
    };

    std::fprintf(f, "# Galdhold Settings\n");
    std::fprintf(f, "# Format: key=value\n\n");

    std::fprintf(f, "[Input]\n");
    wf("camera_sensitivity", cameraSensitivity);
    wf("camera_distance",    cameraDistance);
    wb("invert_x",           invertX);
    wb("invert_y",           invertY);
    wb("joystick_left",      joystickLeftHanded);
    wf("joystick_radius",    joystickRadius);
    wf("joystick_deadzone",  joystickDeadzone);
    wf("joystick_opacity",   joystickOpacity);
    wf("button_scale",       buttonScale);
    wf("button_opacity",     buttonOpacity);

    // Раскладка кнопок: по строке на слот, чтобы файл оставался читаемым.
    for (u32 i = 0; i < BUTTON_SLOTS; ++i) {
        char key[32];
        std::snprintf(key, sizeof(key), "button_%u_offset", i);
        std::fprintf(f, "%s=%.4f,%.4f\n", key, buttonOffsetX[i], buttonOffsetY[i]);
        std::snprintf(key, sizeof(key), "button_%u_size", i);
        std::fprintf(f, "%s=%.3f\n", key, buttonSize[i]);
    }

    std::fprintf(f, "\n[UI]\n");
    wf("ui_scale",           uiScale);
    wf("ui_opacity",         uiOpacity);
    wb("show_fps",           showFps);
    wb("show_coordinates",   showCoordinates);
    wb("show_minimap",       showMinimap);
    // «Раскладка интерфейса»: миникарта и служебная строка (3.3.9).
    for (u32 i = 0; i < HUD_ITEMS; ++i) {
        char key[32];
        std::snprintf(key, sizeof(key), "hud_%u_offset", i);
        std::fprintf(f, "%s=%.2f,%.2f\n", key, hudItemX[i], hudItemY[i]);
        std::snprintf(key, sizeof(key), "hud_%u_size", i);
        std::fprintf(f, "%s=%.3f\n", key, hudItemSize[i]);
    }
    wb("show_target_outline", showTargetOutline);
    wb("fullscreen",         fullscreen);
    wi("window_width",       windowW);
    wi("window_height",      windowH);
    wi("hud_hints_seen",     (i32)hudHintsSeen);
    for (const auto& b : inputBinds)
        std::fprintf(f, "%s=%s\n", b.first.c_str(), b.second.c_str());

    std::fprintf(f, "\n[Audio]\n");
    wf("master_volume",      masterVolume);
    wf("music_volume",       musicVolume);
    wf("sfx_volume",         sfxVolume);

    std::fprintf(f, "\n[Game]\n");
    w("language",            languageCode(language));
    wf("camera_shake",       cameraShake);
    wb("autosave_enabled",   autosaveEnabled);
    wi("last_profile",       lastProfile);
    wi("last_slot",          lastSlot);
    wf("autosave_interval",  autosaveInterval);
    // Ключ новый: прежний log_enabled лежит в каждом файле единицей
    // лишь потому, что журнал был включён по умолчанию, и выбором
    // игрока он не был. Его не читаем — журнал у всех выключается,
    // а включённый с этой версии сохраняется уже под этим ключом.
    wb("log_to_file",        logEnabled);

    // Графика — словами, а не номерами: «shadows=medium» читается
    // глазами, и правка руками не требует таблицы значений.
    std::fprintf(f, "\n[Graphics]\n");
    const GraphicsSettings& g = graphics;
    w("graphics_preset",      toKey(g.preset));
    wb("auto_tune",           g.autoTune);
    wb("heavy_load",          g.heavyLoad);
    wb("heavy_far_view",      g.heavyFarView);
    wb("heavy_full_detail",   g.heavyFullDetail);
    wb("heavy_live_water",    g.heavyLiveWater);
    wb("heavy_wide_world",    heavyWideWorld);
    // Сколько ступеней автонастройка держала снятыми — следующий запуск
    // начинает с этого, а не заново.
    wi("graphics_tune_depth", g.tuneDepth);
    wf("fov",                 g.fov);
    wi("render_scale",        g.renderScale);
    wi("view_distance",       g.viewDistance);
    wb("vsync",               g.vsync);
    wi("fps_limit",           (i32)g.fpsLimit);
    wf("brightness",          g.brightness);
    w("dynamic_resolution",   toKey(g.dynamicRes));
    w("vegetation",           toKey(g.vegetation));
    wb("vegetation_animation", g.vegetationAnim);
    w("sky",                  toKey(g.sky));
    w("particles",            toKey(g.particles));
    w("ambient_occlusion",    toKey(g.ao));
    w("dynamic_lights",       toKey(g.lights));
    w("shadows",              toKey(g.shadows));
    w("anti_aliasing",        toKey(g.antiAliasing));
    w("entity_distance",      toKey(g.entityDistance));
    w("object_detail",        toKey(g.objectDetail));
    wb("flora_far",           g.floraFar);
    wb("shadow_flora",        g.shadowFlora);
    wi("lod_distance",        g.lodDistance);
    // Итог мини-замера первого запуска: предел ползунка дальности и
    // потолок памяти мира. Ноль — замера ещё не было.
    wi("view_distance_limit", g.viewDistanceLimit);
    wi("world_memory_mb",     g.worldMemoryMb);
    wi("view_distance_far_limit", g.viewDistanceFarLimit);
    wi("world_memory_far_mb", g.worldMemoryFarMb);

    std::fprintf(f, "\n[Render]\n");
    wi("debug_shading",      debugShading);
    wi("render_passes",      (i32)renderPasses);
    wb("gpu_pass_timing",    gpuPassTiming);
    wb("render_pass_sweep",  renderPassSweep);
    wb("graphics_ladder_sweep", graphicsLadderSweep);
    wb("graphics_ladder_look", graphicsLadderLook);
    wb("exit_after_sweep",   exitAfterSweep);

    const bool written = std::ferror(f) == 0;
    const bool flushed = sys::flushToDisk(f);
    const bool closed  = std::fclose(f) == 0;
    if (!written || !flushed || !closed ||
        !sys::replaceFile(tmpPath.c_str(), path.c_str())) {
        sys::removeFile(tmpPath.c_str());
        LOGE("Settings: не удалось записать %s", path.c_str());
        return false;
    }
    LOGI("Settings сохранены: %s", path.c_str());
    return true;
}

bool Settings::load(const std::string& path) {
    FILE* f = sys::openFile(path.c_str(), "rb");
    if (!f) {
        LOGI("Settings: файл %s не найден, используются значения по умолчанию",
             path.c_str());
        // Первый запуск: поля — ровно выбранного пресета.
        applyPreset(graphics);
        return false;
    }

    GraphicsSettings& g = graphics;
    auto gfx = [](const char* key, const KV& kv) { return std::strcmp(kv.key, key) == 0; };

    char line[256];
    while (std::fgets(line, sizeof(line), f)) {
        KV kv{};
        if (!parseLine(line, kv)) continue;

        if (std::strcmp(kv.key, "camera_distance") == 0)
            cameraDistance = readF32(kv.value, cameraDistance);
        else if (std::strcmp(kv.key, "camera_sensitivity") == 0)
            cameraSensitivity = readF32(kv.value, cameraSensitivity);
        else if (std::strcmp(kv.key, "invert_x") == 0)
            invertX = readBool(kv.value, invertX);
        else if (std::strcmp(kv.key, "invert_y") == 0)
            invertY = readBool(kv.value, invertY);
        else if (std::strcmp(kv.key, "joystick_left") == 0)
            joystickLeftHanded = readBool(kv.value, joystickLeftHanded);
        else if (std::strcmp(kv.key, "joystick_radius") == 0)
            joystickRadius = readF32(kv.value, joystickRadius);
        else if (std::strcmp(kv.key, "joystick_deadzone") == 0)
            joystickDeadzone = readF32(kv.value, joystickDeadzone);
        else if (std::strcmp(kv.key, "joystick_opacity") == 0)
            joystickOpacity = readF32(kv.value, joystickOpacity);
        else if (std::strcmp(kv.key, "button_scale") == 0)
            buttonScale = readF32(kv.value, buttonScale);
        else if (std::strcmp(kv.key, "button_opacity") == 0)
            buttonOpacity = readF32(kv.value, buttonOpacity);
        else if (std::strncmp(kv.key, "button_", 7) == 0 &&
                 std::strstr(kv.key, "_size")) {
            // button_<N>_size=s
            const u32 idx = (u32)std::atoi(kv.key + 7);
            if (idx < BUTTON_SLOTS) buttonSize[idx] = readF32(kv.value, buttonSize[idx]);
        }
        else if (std::strncmp(kv.key, "button_", 7) == 0 &&
                 std::strstr(kv.key, "_offset")) {
            // button_<N>_offset=x,y
            const u32 idx = (u32)std::atoi(kv.key + 7);
            if (idx < BUTTON_SLOTS) {
                const char* comma = std::strchr(kv.value, ',');
                if (comma) {
                    buttonOffsetX[idx] = readF32(kv.value, buttonOffsetX[idx]);
                    buttonOffsetY[idx] = readF32(comma + 1, buttonOffsetY[idx]);
                }
            }
        }

        else if (std::strcmp(kv.key, "ui_scale") == 0)
            uiScale = readF32(kv.value, uiScale);
        else if (std::strcmp(kv.key, "ui_opacity") == 0)
            uiOpacity = readF32(kv.value, uiOpacity);
        else if (std::strcmp(kv.key, "camera_shake") == 0)
            cameraShake = readF32(kv.value, cameraShake);
        else if (std::strcmp(kv.key, "show_fps") == 0)
            showFps = readBool(kv.value, showFps);
        else if (std::strcmp(kv.key, "show_minimap") == 0)
            showMinimap = readBool(kv.value, showMinimap);
        else if (std::strncmp(kv.key, "hud_", 4) == 0 && std::strstr(kv.key, "_size")) {
            // hud_<N>_size=s
            const u32 idx = (u32)std::atoi(kv.key + 4);
            if (idx < HUD_ITEMS) hudItemSize[idx] = readF32(kv.value, hudItemSize[idx]);
        }
        else if (std::strncmp(kv.key, "hud_", 4) == 0 && std::strstr(kv.key, "_offset")) {
            // hud_<N>_offset=x,y
            const u32 idx = (u32)std::atoi(kv.key + 4);
            const char* comma = std::strchr(kv.value, ',');
            if (idx < HUD_ITEMS && comma) {
                hudItemX[idx] = readF32(kv.value, hudItemX[idx]);
                hudItemY[idx] = readF32(comma + 1, hudItemY[idx]);
            }
        }
        else if (std::strcmp(kv.key, "show_coordinates") == 0)
            showCoordinates = readBool(kv.value, showCoordinates);
        else if (std::strcmp(kv.key, "show_target_outline") == 0)
            showTargetOutline = readBool(kv.value, showTargetOutline);
        else if (std::strcmp(kv.key, "fullscreen") == 0)
            fullscreen = readBool(kv.value, fullscreen);
        else if (std::strcmp(kv.key, "window_width") == 0)
            windowW = readI32(kv.value, windowW);
        else if (std::strcmp(kv.key, "window_height") == 0)
            windowH = readI32(kv.value, windowH);
        else if (std::strcmp(kv.key, "hud_hints_seen") == 0)
            hudHintsSeen = (u32)readI32(kv.value, (i32)hudHintsSeen);
        else if (std::strncmp(kv.key, "bind_", 5) == 0) {
            bool known = false;
            for (auto& b : inputBinds)
                if (b.first == kv.key) { b.second = kv.value; known = true; }
            if (!known) inputBinds.emplace_back(kv.key, kv.value);
        }

        else if (std::strcmp(kv.key, "master_volume") == 0)
            masterVolume = readF32(kv.value, masterVolume);
        else if (std::strcmp(kv.key, "music_volume") == 0)
            musicVolume = readF32(kv.value, musicVolume);
        else if (std::strcmp(kv.key, "sfx_volume") == 0)
            sfxVolume = readF32(kv.value, sfxVolume);

        else if (std::strcmp(kv.key, "language") == 0) {
            if (std::strcmp(kv.value, "ru") == 0) language = Language::Russian;
            else if (std::strcmp(kv.value, "en") == 0) language = Language::English;
        }
        else if (std::strcmp(kv.key, "last_profile") == 0)
            lastProfile = readI32(kv.value, lastProfile);
        else if (std::strcmp(kv.key, "last_slot") == 0)
            lastSlot = readI32(kv.value, lastSlot);
        else if (std::strcmp(kv.key, "autosave_enabled") == 0)
            autosaveEnabled = readBool(kv.value, autosaveEnabled);
        else if (std::strcmp(kv.key, "autosave_interval") == 0)
            autosaveInterval = readF32(kv.value, autosaveInterval);
        else if (std::strcmp(kv.key, "log_to_file") == 0)
            logEnabled = readBool(kv.value, logEnabled);

        else if (gfx("graphics_preset", kv)) fromKey(kv.value, g.preset);
        else if (gfx("auto_tune", kv))       g.autoTune = readBool(kv.value, g.autoTune);
        else if (gfx("heavy_load", kv))      g.heavyLoad = readBool(kv.value, g.heavyLoad);
        else if (gfx("heavy_far_view", kv))  g.heavyFarView = readBool(kv.value, g.heavyFarView);
        else if (gfx("heavy_full_detail", kv))
            g.heavyFullDetail = readBool(kv.value, g.heavyFullDetail);
        else if (gfx("heavy_live_water", kv))
            g.heavyLiveWater = readBool(kv.value, g.heavyLiveWater);
        else if (gfx("heavy_wide_world", kv))
            heavyWideWorld = readBool(kv.value, heavyWideWorld);
        else if (gfx("graphics_tune_depth", kv)) g.tuneDepth = readI32(kv.value, g.tuneDepth);
        else if (gfx("fov", kv))             g.fov = readF32(kv.value, g.fov);
        else if (gfx("render_scale", kv))    g.renderScale = readI32(kv.value, g.renderScale);
        else if (gfx("view_distance", kv))   g.viewDistance = readI32(kv.value, g.viewDistance);
        else if (gfx("vsync", kv))           g.vsync = readBool(kv.value, g.vsync);
        else if (gfx("fps_limit", kv))       g.fpsLimit = (u32)std::max(0, readI32(kv.value, (i32)g.fpsLimit));
        else if (gfx("brightness", kv))      g.brightness = readF32(kv.value, g.brightness);
        else if (gfx("dynamic_resolution", kv)) fromKey(kv.value, g.dynamicRes);
        else if (gfx("vegetation", kv))      fromKey(kv.value, g.vegetation);
        else if (gfx("vegetation_animation", kv))
            g.vegetationAnim = readBool(kv.value, g.vegetationAnim);
        else if (gfx("sky", kv))             fromKey(kv.value, g.sky);
        else if (gfx("particles", kv))       fromKey(kv.value, g.particles);
        else if (gfx("ambient_occlusion", kv)) fromKey(kv.value, g.ao);
        else if (gfx("dynamic_lights", kv))  fromKey(kv.value, g.lights);
        else if (gfx("shadows", kv))         fromKey(kv.value, g.shadows);
        else if (gfx("anti_aliasing", kv))   fromKey(kv.value, g.antiAliasing);
        else if (gfx("entity_distance", kv)) fromKey(kv.value, g.entityDistance);
        else if (gfx("object_detail", kv))   fromKey(kv.value, g.objectDetail);
        else if (gfx("flora_far", kv))       g.floraFar = readBool(kv.value, g.floraFar);
        else if (gfx("shadow_flora", kv))    g.shadowFlora = readBool(kv.value, g.shadowFlora);
        else if (gfx("lod_distance", kv))    g.lodDistance = readI32(kv.value, g.lodDistance);
        else if (gfx("view_distance_limit", kv))
            g.viewDistanceLimit = readI32(kv.value, g.viewDistanceLimit);
        else if (gfx("world_memory_mb", kv)) g.worldMemoryMb = readI32(kv.value, g.worldMemoryMb);
        else if (gfx("view_distance_far_limit", kv))
            g.viewDistanceFarLimit = readI32(kv.value, g.viewDistanceFarLimit);
        else if (gfx("world_memory_far_mb", kv))
            g.worldMemoryFarMb = readI32(kv.value, g.worldMemoryFarMb);
        else if (std::strcmp(kv.key, "debug_shading") == 0)
            debugShading = readI32(kv.value, debugShading);
        else if (std::strcmp(kv.key, "render_passes") == 0)
            renderPasses = (u32)readI32(kv.value, (i32)renderPasses) & 0x3Fu;
        else if (std::strcmp(kv.key, "gpu_pass_timing") == 0)
            gpuPassTiming = readBool(kv.value, gpuPassTiming);
        else if (std::strcmp(kv.key, "render_pass_sweep") == 0)
            renderPassSweep = readBool(kv.value, renderPassSweep);
        else if (std::strcmp(kv.key, "graphics_ladder_sweep") == 0)
            graphicsLadderSweep = readBool(kv.value, graphicsLadderSweep);
        else if (std::strcmp(kv.key, "graphics_ladder_look") == 0)
            graphicsLadderLook = readBool(kv.value, graphicsLadderLook);
        else if (std::strcmp(kv.key, "exit_after_sweep") == 0)
            exitAfterSweep = readBool(kv.value, exitAfterSweep);
    }

    std::fclose(f);
    clamp();
    // Выбранный пресет задаёт свои поля: значения в файле могли
    // разойтись с ним (правка руками), и прав тот, что выбран в меню.
    applyPreset(g);
    LOGI("Settings загружены: %s", path.c_str());
    return true;
}

Settings& settings() { return gSettings; }
const Settings& settingsConst() { return gSettings; }

const std::vector<ResolutionHint>& knownResolutions() {
    static const std::vector<ResolutionHint> v = {
        {  720, 1280, "HD"       },
        { 1080, 1920, "FHD"      },
        { 1080, 2340, "FHD+ 19.5:9" },
        { 1440, 2560, "QHD"      },
        { 1440, 3200, "QHD+"     },
    };
    return v;
}

} // namespace config
