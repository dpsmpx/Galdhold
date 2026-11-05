// ============================================================
// tools/hostcheck/tests_save.cpp — проверки Galdhold,
// сохранения: файлы, слоты, каталог миров, дельты.
//
// Общее — tests_common.h, порядок запуска — tests_main.cpp.
// ============================================================
#include "tests_common.h"
#include "config/settings_sweep.h"
#include <algorithm>
#include <fstream>
#include <iterator>

// ------------------------------------------------------------
// Файлы одинаково на всех платформах (core/file_io).
//
// Сохранения и настройки пишутся во временный файл, который подменяет
// прежний. На Windows `rename` на существующий файл отказывает — запись
// удалась бы ровно один раз; поэтому подмена здесь повторяется. Пути —
// в UTF-8, с кириллицей: на Windows узкие функции их не понимают.
// ------------------------------------------------------------
void testFileIo() {
    group("sys: файлы и каталоги (file_io)");
    const std::string base = "build/hostcheck/файлы/вложенный/каталог";
    check(sys::makeDirs(base.c_str()), "makeDirs создаёт всю цепочку каталогов");
    check(sys::isDir(base.c_str()) && !sys::isFile(base.c_str()), "и это каталог, а не файл");
    check(sys::makeDir(base.c_str()), "повторное создание — не ошибка");

    const std::string path = base + "/сохранение.dat";
    const std::string tmp  = path + ".tmp";
    sys::removeFile(path.c_str());
    bool replaced = true;
    for (int round = 0; round < 3; ++round) {
        std::FILE* f = sys::openFile(tmp.c_str(), "wb");
        if (!f) { replaced = false; break; }
        std::fprintf(f, "запись %d", round);
        const bool flushed = sys::flushToDisk(f);
        std::fclose(f);
        replaced = replaced && flushed && sys::replaceFile(tmp.c_str(), path.c_str());
    }
    check(replaced, "подмена файла удаётся и поверх существующего — три раза подряд");
    check(sys::isFile(path.c_str()) && !sys::isFile(tmp.c_str()),
          "после подмены есть только сам файл, временного нет");
    {
        char buf[32] = {};
        std::FILE* f = sys::openFile(path.c_str(), "rb");
        if (f) { std::fread(buf, 1, sizeof(buf) - 1, f); std::fclose(f); }
        check(std::string(buf) == "запись 2", "в файле — последняя запись");
    }
    check(!sys::replaceFile((base + "/нет-такого").c_str(), path.c_str()),
          "подмена несуществующим файлом — отказ");
    check(sys::isFile(path.c_str()), "и прежний файл цел");

    std::vector<std::string> names;
    check(sys::listDir(base.c_str(), names) && names.size() == 1 && names[0] == "сохранение.dat",
          "listDir видит файл с кириллицей в имени и не видит «.» и «..»");
    check(!sys::listDir((base + "/нет-такого").c_str(), names) && names.empty(),
          "несуществующий каталог — false и пустой список");
    check(!sys::removeDir(base.c_str()), "непустой каталог не удаляется");
    check(sys::removeFile(path.c_str()) && !sys::isFile(path.c_str()), "файл удалён");
    check(sys::removeDir(base.c_str()) && !sys::isDir(base.c_str()), "пустой каталог удалён");
    check(!sys::makeDir(""), "пустой путь — отказ");
}

// ------------------------------------------------------------
// Инженерный аудит: возврат в приложение и владение ресурсами.
//
// Окно на Android пропадает при каждом сворачивании, и движок
// перестраивает мир, игрока и кнопки заново — а реестр и сенсорный
// ввод живут дольше окна. Всё, что они держали от прошлого сеанса,
// обязано уйти: иначе рядом с новым игроком стоял бы прежний, а
// кнопки «прыжок» и «удар» лежали бы на экране в двух экземплярах,
// и зажатие ловила бы не та.
// ------------------------------------------------------------
void testResumeLeavesNoGhosts() {
    group("аудит: возврат в приложение не оставляет призраков");

    // 1. Реестр пустеет целиком — вместе с сущностями без Transform.
    {
        ecs::Registry reg;
        const ecs::Entity a = reg.create();
        reg.add(a, ecs::Transform{ glm::vec3(1.f, 2.f, 3.f) });
        const ecs::Entity b = reg.create();          // без компонентов
        reg.add(reg.create(), ecs::Transform{});
        check(reg.aliveCount() == 3, "три сущности до очистки");
        reg.clear();
        check(reg.aliveCount() == 0, "clear() уничтожает все сущности");
        check(!reg.alive(a) && !reg.alive(b), "прежние дескрипторы недействительны");
        u32 left = 0;
        reg.view<ecs::Transform>().each([&](ecs::Entity, ecs::Transform&) { ++left; });
        check(left == 0, "и в обходе по Transform никого не осталось");
        const ecs::Entity c = reg.create();
        check(reg.alive(c) && reg.aliveCount() == 1, "после очистки реестр снова работает");
    }

    // 2. Кнопки: вторая раскладка не ложится поверх первой, а зажатая
    //    в прошлом сеансе кнопка отпускается, а не залипает.
    {
        input::TouchInput t;
        t.setViewport(2400, 1080);
        u32 released = 0;
        const u32 jump = t.addButton(glm::vec2(0.8f, -0.6f), 60.f, nullptr,
                                     [&](u32) { ++released; });
        t.addButton(glm::vec2(0.5f, -0.6f), 60.f);
        check(t.buttonCount() == 2, "две кнопки заведены");

        // Палец на кнопке прыжка: центр кнопки в пикселях.
        const glm::vec2 c = t.buttonCenterPx(jump);
        touchRaw(t, AMOTION_EVENT_ACTION_DOWN, 0, 7, c.x, c.y, 0.f);
        check(t.isButtonHeld(jump), "кнопка прыжка зажата");

        t.clearButtons();
        check(t.buttonCount() == 0, "clearButtons() убирает все кнопки");
        check(released == 1, "зажатая кнопка отпущена, а не брошена зажатой");

        const u32 again = t.addButton(glm::vec2(0.8f, -0.6f), 60.f);
        check(t.buttonCount() == 1, "новая раскладка — единственная");
        check(!t.isButtonHeld(again), "новая кнопка не наследует чужое нажатие");
        touchRaw(t, AMOTION_EVENT_ACTION_UP, 0, 7, c.x, c.y, 0.1f);
        touchRaw(t, AMOTION_EVENT_ACTION_DOWN, 0, 8, c.x, c.y, 0.2f);
        check(t.isButtonHeld(again), "и ловит касание сама");
    }

    // 3. Настройки пишутся целиком или никак: через временный файл,
    //    который не остаётся лежать рядом.
    {
        const std::string path = "build/hostcheck/settings_atomic.cfg";
        std::remove(path.c_str());
        config::Settings s;
        s.masterVolume = 0.25f;
        check(s.save(path), "настройки записаны");
        struct stat st{};
        check(::stat((path + ".tmp").c_str(), &st) != 0, "временный файл не остался");
        config::Settings back;
        check(back.load(path) && std::fabs(back.masterVolume - 0.25f) < 1e-3f,
              "записанное читается обратно");

        // Писать некуда — отказ, и старый файл цел.
        config::Settings bad;
        check(!bad.save("build/hostcheck/нет/такой/папки/settings.cfg"),
              "запись в несуществующую папку — отказ, а не молчание");
        config::Settings still;
        check(still.load(path) && std::fabs(still.masterVolume - 0.25f) < 1e-3f,
              "прежний файл не тронут неудачной записью");
    }

    // 4. Поле биомов владеет своим шумом: копия означала бы двойное
    //    освобождение, поэтому её нет вовсе.
    static_assert(!std::is_copy_constructible_v<world::BiomeField>,
                  "BiomeField владеет Impl и не копируется");
    {
        const world::BiomeField* first = new world::BiomeField(0xA0D17u);
        const auto a = first->fields(123, -456);
        delete first;                                  // раньше Impl терялся
        const world::BiomeField second(0xA0D17u);
        const auto b = second.fields(123, -456);
        check(a.temperature == b.temperature && a.humidity == b.humidity,
              "поле биомов пересоздаётся с тем же результатом");
    }
}

// ------------------------------------------------------------
// Каждый ключ settings.cfg (ROADMAP 4.2, шаги 2 и 9): мусор в значении
// не проходит дальше чтения, умолчания — в своих пределах, и всё, что
// пишется, читается обратно. Ключи берутся из самого записанного
// файла: новый ключ попадает под проверку без правки её текста.
// ------------------------------------------------------------
void testSettingsEveryKey() {
    group("настройки: каждый ключ файла — мусор не проходит, запись и чтение");

    const std::string path = "build/hostcheck/settings_keys.cfg";
    auto text = [&](const config::Settings& s) {
        s.save(path);
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };
    auto pairs = [](const std::string& t) {
        std::vector<std::pair<std::string, std::string>> kv;
        usize at = 0;
        while (at < t.size()) {
            usize end = t.find('\n', at);
            if (end == std::string::npos) end = t.size();
            const std::string line = t.substr(at, end - at);
            at = end + 1;
            const usize eq = line.find('=');
            if (line.empty() || line[0] == '#' || line[0] == '[' || eq == std::string::npos) continue;
            kv.emplace_back(line.substr(0, eq), line.substr(eq + 1));
        }
        return kv;
    };
    char m[256];

    // ---- 1. Умолчания первого запуска — в пределах, clamp их не трогает ----
    config::Settings first;
    config::applyPreset(first.graphics);
    config::Settings clamped = first;
    clamped.clamp();
    const std::string firstText = text(first);
    check(first.isValid() && text(clamped) == firstText,
          "умолчания первого запуска в пределах, clamp их не меняет");
    static_assert(save::SaveSlotManager::NUM_PROFILES == 3 && save::SaveSlotManager::NUM_SLOTS == 3,
                  "слот прошлого мира в настройках — те же три на три (LAST_SLOTS)");
    static_assert(config::UI_SCALE_MIN == ui::theme::USER_SCALE_MIN &&
                      config::UI_SCALE_MAX == ui::theme::USER_SCALE_MAX,
                  "пределы масштаба интерфейса в настройках — те же, что у темы");

    // ---- 2. Мусор в значении любого ключа ----
    const auto keys = pairs(firstText);
    const char* JUNK[] = { "nan", "-nan", "inf", "-inf", "1e30", "-1e30", "99999999999",
                           "-99999999999", "", "abc", "nan,nan", "inf,-inf", "1e30,-1e30" };
    u32 tried = 0, bad = 0;
    for (const auto& [key, def] : keys) {
        for (const char* junk : JUNK) {
            if (std::FILE* f = std::fopen(path.c_str(), "wb")) {
                std::fprintf(f, "%s=%s\n", key.c_str(), junk);
                std::fclose(f);
            }
            config::Settings s;
            s.load(path);
            ++tried;
            const std::string out = text(s);
            if (s.isValid() && out.find("nan") == std::string::npos &&
                out.find("inf") == std::string::npos)
                continue;
            if (bad++ < 6) {
                std::snprintf(m, sizeof(m), "«%s=%s» — после чтения настройки вне пределов",
                              key.c_str(), junk);
                check(false, m);
            }
        }
    }
    std::snprintf(m, sizeof(m), "мусор в значении: ключей %zu, вариантов %u — все прочитаны в пределах",
                  keys.size(), tried);
    check(bad == 0 && keys.size() >= 60, m);

    // ---- 3. Каждый ключ — не по умолчанию, и всё читается обратно ----
    config::Settings s;
    s.cameraSensitivity = 2.5f; s.cameraDistance = 8.f; s.invertX = true; s.invertY = true;
    s.joystickLeftHanded = !s.joystickLeftHanded; s.joystickRadius = 200.f;
    s.joystickDeadzone = 0.3f; s.joystickOpacity = 0.9f; s.buttonScale = 1.4f; s.buttonOpacity = 0.5f;
    for (u32 i = 0; i < config::Settings::BUTTON_SLOTS; ++i) {
        s.buttonOffsetX[i] = 0.01f * (f32)(i + 1);
        s.buttonOffsetY[i] = -0.02f * (f32)(i + 1);
        s.buttonSize[i] = 1.2f;
    }
    for (u32 i = 0; i < config::Settings::HUD_ITEMS; ++i) {
        s.hudItemX[i] = 12.5f + (f32)i; s.hudItemY[i] = -7.25f - (f32)i; s.hudItemSize[i] = 0.8f;
    }
    s.uiScale = 1.2f; s.uiOpacity = 0.7f; s.showFps = true; s.showCoordinates = true;
    s.showMinimap = false; s.showTargetOutline = false; s.fullscreen = true;
    s.windowW = 1600; s.windowH = 900; s.hudHintsSeen = 5;
    s.masterVolume = 0.5f; s.musicVolume = 0.3f; s.sfxVolume = 0.4f;
    s.language = config::Language::Russian; s.autosaveEnabled = false; s.autosaveInterval = 600.f;
    s.logEnabled = true; s.heavyWideWorld = false; s.lastProfile = 1; s.lastSlot = 2;
    config::GraphicsSettings& g = s.graphics;
    g.preset = config::GraphicsPreset::Custom;
    const config::GraphicsSettings& f0 = first.graphics;
    g.autoTune = !f0.autoTune; g.heavyLoad = !f0.heavyLoad; g.heavyFarView = !f0.heavyFarView;
    g.heavyFullDetail = !f0.heavyFullDetail; g.heavyLiveWater = !f0.heavyLiveWater;
    g.tuneDepth = 4; g.fov = 90.f; g.renderScale = 75;
    g.viewDistance = f0.viewDistance + 2; g.vsync = !f0.vsync; g.brightness = 1.2f;
    g.fpsLimit = f0.fpsLimit == 30u ? 60u : 30u;
    g.dynamicRes = f0.dynamicRes == config::DynamicResolution::Off ? config::DynamicResolution::Balanced
                                                                   : config::DynamicResolution::Off;
    g.vegetation = config::VegetationQuality::Low; g.vegetationAnim = false;
    g.sky = config::SkyQuality::Low; g.particles = config::ParticleQuality::Off;
    g.ao = config::AoQuality::Off; g.lights = config::LightQuality::Off;
    g.shadows = config::ShadowQuality::Off; g.antiAliasing = config::AntiAliasing::Fxaa;
    g.entityDistance = config::EntityDistance::Short; g.objectDetail = config::ObjectDetail::Low;
    g.floraFar = true; g.shadowFlora = true; g.lodDistance = config::LOD_DISTANCE_MIN;
    g.viewDistanceLimit = 20; g.worldMemoryMb = 640; g.viewDistanceFarLimit = 30;
    g.worldMemoryFarMb = 1200;
    s.debugShading = 3; s.renderPasses = 0x1F; s.gpuPassTiming = true; s.renderPassSweep = true;
    s.graphicsLadderSweep = true; s.graphicsLadderLook = true; s.exitAfterSweep = true;
    s.inputBinds.emplace_back("bind_key_jump", "Space");
    check(s.isValid(), "настройки «всё не по умолчанию» — в пределах");
    const std::string allText = text(s);
    std::string same;
    u32 sameCount = 0;
    for (const auto& [key, def] : keys)
        for (const auto& [k2, v2] : pairs(allText))
            if (k2 == key && v2 == def) {
                if (sameCount++ < 8) same += " " + key;
            }
    std::snprintf(m, sizeof(m), "каждый ключ взят не по умолчанию (совпали:%s)", same.empty() ? " нет" : same.c_str());
    check(sameCount == 0, m);
    config::Settings back;
    back.load(path);
    const std::string backText = text(back);
    std::string lost;
    const auto want = pairs(allText), got = pairs(backText);
    for (usize i = 0; i < want.size(); ++i) {
        bool found = false;
        for (const auto& kv : got) found = found || kv == want[i];
        if (!found && lost.size() < 120) lost += " " + want[i].first;
    }
    std::snprintf(m, sizeof(m), "всё записанное прочитано обратно тем же (не прочитаны:%s)",
                  lost.empty() ? " нет" : lost.c_str());
    check(lost.empty() && backText == allText, m);
    std::remove(path.c_str());
}

// ------------------------------------------------------------
// План развёртки настроек (ROADMAP 4.2, шаги 3, 4): каждая пара
// значений каждых двух факторов — хоть в одной строке, каждый шаг — в
// пределах, проход повторён, исходные — между проходами. Саму развёртку
// гоняет hostcheck в игре без окна (шаг «Сочетания настроек»).
// ------------------------------------------------------------
void testSettingsSweepPlan() {
    group("развёртка настроек: каждая пара значений, шаги в пределах");
    char m[200];
    {
        const std::vector<u8> lv = { 3, 2, 4 };
        const auto rows = config::pairwiseRows(lv);
        u32 missing = 0;
        for (usize i = 0; i < lv.size(); ++i)
            for (usize j = i + 1; j < lv.size(); ++j)
                for (u8 a = 0; a < lv[i]; ++a)
                    for (u8 b = 0; b < lv[j]; ++b) {
                        bool seen = false;
                        for (const auto& r : rows) seen = seen || (r[i] == a && r[j] == b);
                        if (!seen) ++missing;
                    }
        std::snprintf(m, sizeof(m), "три фактора 3x2x4: строк %zu (полный перебор — 24), пропущено пар %u",
                      rows.size(), missing);
        check(missing == 0 && rows.size() >= 12 && rows.size() < 24, m);
    }
    const std::vector<u8> lv = config::SettingsSweep::factorLevels();
    const auto rows = config::pairwiseRows(lv);
    usize pairs = 0, full = 1;
    u32 missing = 0;
    for (usize i = 0; i < lv.size(); ++i) {
        full = std::min<usize>(full * lv[i], 1u << 30);
        for (usize j = i + 1; j < lv.size(); ++j)
            for (u8 a = 0; a < lv[i]; ++a)
                for (u8 b = 0; b < lv[j]; ++b) {
                    ++pairs;
                    bool seen = false;
                    for (const auto& r : rows) seen = seen || (r[i] == a && r[j] == b);
                    if (!seen) ++missing;
                }
    }
    std::snprintf(m, sizeof(m), "факторов %zu, пар значений %zu — строк %zu (полный перебор — %zu+), пропущено %u",
                  lv.size(), pairs, rows.size(), full, missing);
    check(missing == 0 && rows.size() <= 40, m);
    check(config::pairwiseRows(lv) == rows, "покрытие детерминировано");

    config::Settings base;
    config::applyPreset(base.graphics);
    const auto steps = config::SettingsSweep::plan(base);
    u32 invalid = 0, checkpoints = 0;
    for (const auto& st : steps) {
        if (!st.s.isValid()) ++invalid;
        if (st.checkpoint) ++checkpoints;
    }
    std::snprintf(m, sizeof(m), "шагов %zu: вне пределов %u, точек замера памяти %u", steps.size(), invalid,
                  checkpoints);
    check(invalid == 0 && checkpoints == (u32)config::SettingsSweep::PASSES + 1 &&
              config::SettingsSweep::PASSES == 5 && steps.front().checkpoint && steps.back().checkpoint, m);
    bool rowsApplied = true;
    for (usize i = 0; i < rows.size() && i < 3; ++i) {
        const config::Settings s = config::SettingsSweep::applyRow(base, rows[i]);
        rowsApplied = rowsApplied && s.graphics.preset == config::GraphicsPreset::Custom;
    }
    check(rowsApplied, "строка попарного перебора — свои настройки, не пресет");
    config::Settings live = base;
    live.lastProfile = 2; live.lastSlot = 1; live.hudHintsSeen = 7; live.graphics.tuneDepth = 3;
    live.graphics.viewDistanceLimit = 20;
    live.inputBinds.emplace_back("bind_key_jump", "Space");
    config::Settings next = steps[1].s;
    config::SettingsSweep::keepService(live, next);
    check(next.lastProfile == 2 && next.lastSlot == 1 && next.hudHintsSeen == 7 &&
              next.graphics.tuneDepth == 3 && next.graphics.viewDistanceLimit == 20 &&
              next.inputBinds == live.inputBinds && next.graphics.preset == steps[1].s.graphics.preset,
          "шаг меняет только факторы: прошлый мир, подсказки, замер и клавиши — живые");
}

// ------------------------------------------------------------
// След переживает сохранение.
//
// Отдельной таблицы «сколько сдано в деревне» нет намеренно: память
// о работе игрока — сам изменённый блок. Значит, и сохраняется она
// тем же, чем сохраняются все изменённые блоки, — дельтой мира.
// Проверка на это и смотрит: без неё «мир помнит» держалось бы на
// одном рассуждении.
// ------------------------------------------------------------
void testVillageDeedSurvivesSave() {
    group("деревня: след переживает сохранение");

    world::blocks();
    jobs::gJobs.start(2);

    constexpr u64 SEED = 0xDEED17ull;
    world::ChunkManager wd(SEED, 2);

    world::VillageSite site{};
    for (i32 sz = -3; sz <= 3 && !site.exists; ++sz)
        for (i32 sx = -3; sx <= 3 && !site.exists; ++sx) {
            const auto v = world::villageAt(sx, sz, SEED, &wd.generator());
            if (v.exists) site = v;
        }
    check(site.exists, "деревня в мире нашлась");
    if (!site.exists) { jobs::gJobs.stop(); return; }

    if (!loadAroundWell(wd, site)) { jobs::gJobs.stop(); return; }

    // Дельта наполняется через обратный вызов мира — тем же путём,
    // каким это происходит в игре.
    save::WorldDeltaStore deltas;
    deltas.attach(wd);

    check(world::lightVillageDeed(wd, site), "факел зажёгся");
    check(world::villageDeeds(wd, site) == 1, "и виден в мире");

    save::ByteWriter w;
    deltas.write(w);

    save::WorldDeltaStore loaded;
    save::ByteReader r(w.data());
    check(loaded.read(r), "дельта прочитана обратно");

    // Новый мир с тем же зерном: факела в нём нет, пока не
    // применена дельта.
    world::ChunkManager wd2(SEED, 2);
    if (!loadAroundWell(wd2, site)) { jobs::gJobs.stop(); return; }
    check(world::villageDeeds(wd2, site) == 0,
          "в заново порождённом мире следа нет");

    // Как при загрузке: хранилище подключается к миру, и уже
    // построенные чанки строятся заново — с правками.
    loaded.attach(wd2);
    wd2.regenerateLoaded();
    if (!loadAroundWell(wd2, site)) { jobs::gJobs.stop(); return; }
    check(world::villageDeeds(wd2, site) == 1,
          "а после загрузки дельты — есть");

    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Записанное всегда читается (аудит AA-готовности, SAVE-003, S1).
//
// Предметы на земле и задания писались все, а читались не больше
// 2000 и 256: мир, где их больше, сохранялся «успешно» и больше не
// открывался — «мир повреждён», а прежнее поколение уже стёрто.
// Теперь у предела одно имя на запись и чтение.
// ------------------------------------------------------------
void testSaveReadsWhatItWrites() {
    group("сохранение: записанное всегда читается — предметы и задания сверх предела");
    items::items();
    char m[192];

    // ---- Предметы на земле ----
    {
        ecs::Registry reg;
        const u32 N = save::PICKUPS_SAVE_MAX + 500, WAITS = 120;
        for (u32 i = 0; i < N; ++i) {
            items::ItemStack st{};
            st.itemId = i < WAITS ? items::ITEM_GOLD_COIN : items::ITEM_WOOD;
            st.count  = 1;
            const ecs::Entity e = items::spawnPickup(
                reg, glm::vec3((f32)(i % 50), 64.f, (f32)(i / 50)), st);
            if (auto* p = reg.get<items::ItemPickup>(e)) {
                p->waits = i < WAITS;
                p->lifeRemaining = 1.f + (f32)i;   // свежие — последние
            }
        }
        save::ByteWriter w;
        save::serializePickups(w, reg);
        ecs::Registry reg2;
        save::ByteReader r(w.data());
        const bool ok = save::deserializePickups(r, reg2);
        u32 total = 0, waits = 0;
        f32 oldest = 1e9f;
        auto& pool = reg2.pool<items::ItemPickup>();
        for (usize i = 0; i < pool.size(); ++i)
            if (const auto* p = pool.get(pool.entityAt((u32)i))) {
                ++total;
                if (p->waits) ++waits;
                else oldest = std::min(oldest, p->lifeRemaining);
            }
        std::snprintf(m, sizeof(m), "%u предметов на земле: записано и прочитано %u, узелков %u из %u",
                      N, total, waits, WAITS);
        check(ok && total == save::PICKUPS_SAVE_MAX, m);
        check(waits == WAITS, "узелки смерти записаны все — первыми");
        check(oldest > (f32)(N - save::PICKUPS_SAVE_MAX + WAITS) - 0.5f,
              "сверх предела не записано то, что истлеет первым");
    }

    // ---- Задания ----
    {
        ecs::Registry reg;
        const ecs::Entity player = reg.create();
        quests::QuestLog log;
        reg.add(player, log);
        auto* ql = reg.get<quests::QuestLog>(player);
        u32 refused = 0;
        for (u32 i = 0; i < quests::ACTIVE_QUESTS_MAX + 44; ++i) {
            quests::Quest q{};
            q.id = 9000 + i;
            q.state = quests::QuestState::Active;
            q.tmpl.type = quests::QuestType::Kill;
            q.tmpl.targetMobId = mobs::MOB_GOBLIN;
            q.tmpl.requiredCount = 3;
            const ecs::Entity qe = reg.create();
            reg.add(qe, q);
            if (!ql->addActive(qe)) ++refused;
        }
        check(ql->activeQuests.size() == quests::ACTIVE_QUESTS_MAX && refused == 44 && ql->full(),
              "полный журнал больше не берёт");
        // Журнал, набитый мимо addActive, — запись всё равно не пишет
        // сверх предела.
        for (u32 i = 0; i < 20; ++i) {
            quests::Quest q{};
            q.id = 9900 + i;
            q.state = quests::QuestState::Active;
            q.tmpl.type = quests::QuestType::Kill;
            q.tmpl.targetMobId = mobs::MOB_GOBLIN;
            q.tmpl.requiredCount = 1;
            const ecs::Entity qe = reg.create();
            reg.add(qe, q);
            ql->activeQuests.push_back(qe);
        }
        save::ByteWriter w;
        save::serializePlayer(w, reg, player);
        ecs::Registry reg2;
        const ecs::Entity p2 = reg2.create();
        save::ByteReader r(w.data());
        const bool ok = save::deserializePlayer(r, reg2, p2);
        const auto* l2 = reg2.get<quests::QuestLog>(p2);
        std::snprintf(m, sizeof(m), "журнал из %u заданий: записан и прочитан, %u",
                      (unsigned)ql->activeQuests.size(), l2 ? (unsigned)l2->activeQuests.size() : 0u);
        check(ok && l2 && l2->activeQuests.size() == quests::ACTIVE_QUESTS_MAX, m);
    }
}

// ------------------------------------------------------------
// Оставленное золото переживает выход из игры.
//
// Признак «ждёт» — это и есть цена смерти: без него узелок
// истлевает за пять минут вместе с ней. Сохранение спрашивается
// напрямую, потому что прочитанный обратно предмет — единственное,
// что игрок увидит, вернувшись в игру.
// ------------------------------------------------------------
void testLostGoldSurvivesSave() {
    group("сохранение: оставленное золото не истлевает и после загрузки");

    items::items();

    ecs::Registry reg;

    items::ItemStack coins{};
    coins.itemId = items::ITEM_GOLD_COIN;
    coins.count  = 250;
    const ecs::Entity bundle = items::spawnPickup(
        reg, glm::vec3(12.f, 64.f, -3.f), coins);
    if (auto* p = reg.get<items::ItemPickup>(bundle)) p->waits = true;

    // Рядом — обычный выпавший предмет: он истлевать обязан, и
    // проверка должна это различать.
    items::ItemStack scrap{};
    scrap.itemId = items::ITEM_WOOD;
    scrap.count  = 4;
    items::spawnPickup(reg, glm::vec3(2.f, 64.f, 2.f), scrap);

    save::ByteWriter w;
    save::serializePickups(w, reg);

    ecs::Registry reg2;
    save::ByteReader r(w.data());
    check(save::deserializePickups(r, reg2), "предметы прочитаны обратно");

    u32 total = 0, waiting = 0;
    u16 waitingId = 0;
    u16 waitingCount = 0;
    {
        auto& pool = reg2.pool<items::ItemPickup>();
        for (usize i = 0; i < pool.size(); ++i) {
            const auto* p = pool.get(pool.entityAt((u32)i));
            if (!p) continue;
            ++total;
            if (p->waits) {
                ++waiting;
                waitingId    = p->stack.itemId;
                waitingCount = p->stack.count;
            }
        }
    }

    char m[160];
    std::snprintf(m, sizeof(m), "предметов после загрузки %u, ждущих %u",
                  total, waiting);
    check(true, m);
    check(total == 2, "оба предмета на месте");
    check(waiting == 1, "ждёт ровно один");
    check(waitingId == items::ITEM_GOLD_COIN, "и это монеты");
    check(waitingCount == 250, "все до одной");

    // Зачарованный клинок на земле и выброшенное самим игроком (не
    // подтягивается) — такими же и после загрузки (аудит связности:
    // зачарование терялось).
    {
        ecs::Registry er;
        items::ItemStack blade{};
        blade.itemId = items::ITEM_IRON_SWORD;
        blade.count = 1;
        blade.wear = 7;
        blade.enchant.id = combat::EnchantmentId::Frost;
        blade.enchant.level = 2;
        const ecs::Entity be = items::spawnPickup(er, glm::vec3(1.f, 64.f, 1.f), blade);
        if (auto* p = er.get<items::ItemPickup>(be)) p->magnet = false;
        save::ByteWriter ew;
        save::serializePickups(ew, er);
        ecs::Registry er2;
        save::ByteReader eread(ew.data());
        const bool read = save::deserializePickups(eread, er2);
        const items::ItemPickup* got = nullptr;
        auto& ep = er2.pool<items::ItemPickup>();
        for (usize i = 0; i < ep.size(); ++i) got = ep.get(ep.entityAt((u32)i));
        check(read && got && got->stack.enchant.id == combat::EnchantmentId::Frost &&
                  got->stack.enchant.level == 2 && got->stack.wear == 7 && !got->magnet,
              "зачарование, износ и «не подтягивать» пережили сохранение");
    }

    // Самое главное: после загрузки узелок по-прежнему не стареет.
    world::blocks();
    jobs::gJobs.start(2);
    world::ChunkManager wd(0x5A7Eull, 1);
    const glm::vec3 far{ 900.f, 80.f, 900.f };
    for (int i = 0; i < 400; ++i)
        items::updatePickups(wd, reg2, sim::one({ ecs::Entity{}, far }), 1.f);

    u32 left = 0;
    {
        auto& pool = reg2.pool<items::ItemPickup>();
        for (usize i = 0; i < pool.size(); ++i)
            if (pool.get(pool.entityAt((u32)i))) ++left;
    }
    check(left == 1, "обычный предмет истлел, оставленное золото ждёт");
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
void testSaveKeepsQuestsWithoutText() {
    group("сохранение: задания без текста, глава остаётся главой");

    world::blocks();
    items::items();
    mobs::mobRegistry();

    const auto wasLanguage = config::L().language();

    ecs::Registry reg;
    const ecs::Entity player = reg.create();
    reg.add(player, ecs::Transform{});

    quests::QuestLog log;

    quests::Quest chapter{};
    chapter.id = 7001;
    chapter.state = quests::QuestState::Active;
    chapter.textSource = quests::QuestTextSource::Story;
    chapter.storyChapter = 2;
    chapter.tmpl.type = quests::QuestType::Explore;
    chapter.tmpl.targetLocation = { 300, 70, -120 };
    const ecs::Entity ce = reg.create();
    reg.add(ce, chapter);
    log.activeQuests.push_back(ce);

    quests::Quest done{};
    done.id = 7002;
    done.state = quests::QuestState::TurnedIn;
    done.tmpl.type = quests::QuestType::Kill;
    done.tmpl.difficulty = quests::QuestDifficulty::Hard;
    done.tmpl.targetMobId = mobs::MOB_GOBLIN;
    done.tmpl.requiredCount = 14;
    log.addHistory(done);
    reg.add(player, log);

    // Пишем по-английски.
    config::L().setLanguage(config::Language::English);
    save::ByteWriter w;
    save::serializePlayer(w, reg, player);

    // Читаем по-русски.
    config::L().setLanguage(config::Language::Russian);
    ecs::Registry reg2;
    const ecs::Entity p2 = reg2.create();
    save::ByteReader r(w.data());
    check(save::deserializePlayer(r, reg2, p2), "сейв прочитан");

    auto* log2 = reg2.get<quests::QuestLog>(p2);
    check(log2 != nullptr, "журнал восстановлен");
    if (!log2) { config::L().setLanguage(wasLanguage); return; }

    check(log2->activeQuests.size() == 1, "активное задание одно");
    check(log2->history.size() == 1, "и одна запись в истории");

    if (!log2->activeQuests.empty()) {
        auto* q = reg2.get<quests::Quest>(log2->activeQuests[0]);
        check(q != nullptr, "задание на месте");
        if (q) {
            check(q->isStory(), "и это по-прежнему глава сюжета");
            check(q->storyChapter == 2, "та самая, третья");
            check(!hasLatin(quests::questTitle(*q).c_str()),
                  "название главы — на языке, выбранном СЕЙЧАС");
        }
    }
    if (!log2->history.empty()) {
        check(!hasLatin(quests::questTitle(log2->history[0]).c_str()),
              "и история тоже переведена");
        check(log2->history[0].tmpl.targetMobId == mobs::MOB_GOBLIN,
              "история помнит цель, а не слепок названия");
    }

    config::L().setLanguage(wasLanguage);
}

// ------------------------------------------------------------
void testNewWorldEveryLaunch() {
    group("новый мир при каждом запуске: зерно, смена мира, сейвы");

    items::items();
    world::blocks();

    // ---- 1. Зерно и вправду случайное ----
    //
    // Постоянная 0xC0FFEE означала, что все игроки всех запусков
    // просыпались на одном и том же берегу.
    {
        u64 seen[32] = {};
        i32 dup = 0;
        for (i32 i = 0; i < 32; ++i) {
            seen[i] = world::randomWorldSeed();
            for (i32 j = 0; j < i; ++j) if (seen[j] == seen[i]) ++dup;
        }
        check(dup == 0, "тридцать два зерна подряд — и все разные");

        // Зёрна, идущие подряд, обязаны РАЗОЙТИСЬ, а не отличаться
        // на единицу: у соседних зёрен рельеф похож, и «случайный
        // мир» получился бы тем же миром со сдвинутым берегом.
        i32 close = 0;
        for (i32 i = 1; i < 32; ++i) {
            const u64 a = seen[i - 1], b = seen[i];
            if ((a > b ? a - b : b - a) < 0x100000ull) ++close;
        }
        check(close == 0, "и соседние зёрна не жмутся друг к другу");

        // Биты обязаны быть заполнены оба конца: зерно из одних
        // младших битов — это зерно из часов, а не из случайности.
        u64 orAll = 0, andAll = ~0ull;
        for (u64 s : seen) { orAll |= s; andAll &= s; }
        check(orAll >> 60 != 0, "старшие биты зерна не пустуют");
        check(andAll == 0, "и ни один бит не залип единицей");
    }

    // ---- 2. Реестр уносит всех, кроме одного ----
    //
    // destroyAllExcept — основа clear(), которым makeWorld уносит
    // прежний мир целиком (новый мир — новый участник, решение автора
    // 12 октября 2026): ни одной сущности, в том числе бестелесной, не
    // остаётся, а реестр работает дальше.
    {
        ecs::Registry reg;
        const ecs::Entity player = reg.create();
        reg.add(player, ecs::Transform{});
        items::Wallet wal; wal.gold = 1234;
        reg.add(player, wal);

        // Сущность без Transform — такие есть, и удаление «по пулу
        // Transform» оставило бы её жить.
        const ecs::Entity bodiless = reg.create();
        reg.add(bodiless, items::Wallet{});

        for (i32 i = 0; i < 20; ++i) {
            const ecs::Entity mob = reg.create();
            reg.add(mob, ecs::Transform{});
            reg.add(mob, ecs::EnemyTag{});
        }
        check(reg.aliveCount() == 22, "в старом мире 22 сущности");
        check(reg.alive(bodiless), "и одна из них без Transform");

        reg.destroyAllExcept(player);

        check(reg.aliveCount() == 1, "осталась одна");
        check(reg.alive(player), "и это та, что просили оставить");
        check(!reg.alive(bodiless), "бестелесная сущность тоже ушла");
        auto* w = reg.get<items::Wallet>(player);
        check(w != nullptr && w->gold == 1234,
              "и её компоненты целы");

        // Реестр обязан остаться рабочим: новый мир будет создавать
        // в нём своих.
        const ecs::Entity fresh = reg.create();
        reg.add(fresh, ecs::Transform{});
        check(reg.alive(fresh) && reg.aliveCount() == 2,
              "и в новом мире заводятся новые сущности");
    }

    // ---- 3. Загруженные чанки перечислимы поимённо ----
    //
    // Их меши лежат в видеопамяти, и при смене мира рендер обязан
    // забыть каждый: иначе по тем же координатам покажется прежняя
    // земля.
    {
        if (!jobs::gJobs.running()) jobs::gJobs.start(2);
        world::ChunkManager mgr(0x7E5Du, 1);
        const glm::vec3 here{ 8.f, 40.f, 8.f };
        for (i32 i = 0; i < 400 * SLOW_BUILD; ++i) {
            mgr.update(here);
            if (mgr.isReadyAt(8, 8) && mgr.pendingJobs() == 0) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        const auto coords = mgr.loadedCoords();
        check(!coords.empty(), "загруженные чанки перечислены");
        check(coords.size() == mgr.loadedChunks(),
              "и перечислены ВСЕ, а не часть");
        i32 missing = 0;
        for (const auto& c : coords) if (!mgr.findChunk(c.x, c.z)) ++missing;
        check(missing == 0, "каждый названный чанк и правда есть");
        jobs::gJobs.stop();
    }

    // ---- 4. Сейв помнит своё зерно и в чужой мир не открывается ----
    //
    // На этом держится смена мира при загрузке: перед чтением сейва
    // мир перестраивается под зерно из его метаданных. Пока зерно
    // было константой, проверка совпадения не срабатывала никогда;
    // со случайным зерном при запуске не открылся бы ни один сейв.
    {
        constexpr u64 MINE  = 0x11115EEDull;
        constexpr u64 OTHER = 0x22225EEDull;

        save::SaveManager mgr;
        mgr.init("build/hostcheck");
        const save::SaveSlot slot = mgr.slots().slot(1, 2);
        slot.removeFiles();

        world::ChunkManager mine(MINE, 2);
        world::DayCycle day;
        save::WorldDeltaStore deltas;
        ecs::Registry reg;
        const ecs::Entity player = reg.create();
        reg.add(player, ecs::Transform{});
        reg.add(player, items::Wallet{});
        npc::NpcSpawner spawner;
        hazards::TreasureKeeper treasures;

        check(mgr.save(slot, mine, reg, player, deltas, MINE, 5, day,
                       spawner, treasures) == save::SaveStatus::Ok,
              "сейв записан");

        // Метаданные читаются БЕЗ мира — именно так загрузка и
        // узнаёт, какой мир ей понадобится.
        save::SlotMeta meta;
        check(mgr.peekMeta(slot, meta) == save::SaveStatus::Ok,
              "метаданные слота прочитаны");
        check(meta.seed == MINE, "и зерно в них — то самое");

        ecs::Registry reg2;
        const ecs::Entity p2 = reg2.create();
        reg2.add(p2, ecs::Transform{});
        reg2.add(p2, items::Wallet{});
        save::WorldDeltaStore d2;
        npc::NpcSpawner sp2;
        hazards::TreasureKeeper tr2;
        world::DayCycle day2;
        u64 outSeed = 0; u32 outPlay = 0;

        {
            world::ChunkManager stranger(OTHER, 2);
            const save::SaveStatus st =
                mgr.load(slot, stranger, reg2, p2, d2, &outSeed, &outPlay,
                         &day2, sp2, tr2);
            check(st != save::SaveStatus::Ok,
                  "в чужой мир сейв не открывается");
        }
        {
            world::ChunkManager same(meta.seed, 2);
            const save::SaveStatus st =
                mgr.load(slot, same, reg2, p2, d2, &outSeed, &outPlay,
                         &day2, sp2, tr2);
            check(st == save::SaveStatus::Ok,
                  "а в мир, построенный по зерну из метаданных, — открывается");
            check(outSeed == MINE, "и зерно из файла то же");
        }
        slot.removeFiles();
    }
}

// ------------------------------------------------------------
// Каталог мира игры (этап 3, шаг 3.6; DECISIONS Р10)
// ------------------------------------------------------------
//
// Мир — части: «world», участник, регионы с правками вокселей и
// поселениями. Автосохранение без изменений не пишет ничего, правка в
// одном месте переписывает один регион.
void testWorldCatalogRegions() {
    group("сохранения: каталог мира — мир, участник, регионы");
    items::items();
    world::blocks();
    npc::npcRegistry();

    save::SaveManager mgr;
    mgr.init("build/hostcheck");
    const save::SaveSlot slot = mgr.slots().slot(1, 0);
    slot.removeFiles();

    constexpr u64 SEED = 0x71A6E;
    world::ChunkManager wd(SEED, 2);
    world::DayCycle day;
    save::WorldDeltaStore deltas;
    ecs::Registry reg;
    const ecs::Entity player = reg.create();
    reg.add(player, ecs::Transform{});
    reg.add(player, items::Wallet{});
    npc::NpcSpawner spawner;
    hazards::TreasureKeeper treasures;

    // Правки в двух регионах: у начала и за тысячу блоков, в минусе.
    deltas.recordBlock(5, 40, 7, 1);
    deltas.recordBlock(-1100, 41, 2000, 2);
    // Поселение, в которое вмешались.
    settlement::Settlements& st = spawner.settlements();
    settlement::Settlement* village = nullptr;
    for (i32 sz = -8; sz <= 8 && !village; ++sz)
        for (i32 sx = -8; sx <= 8 && !village; ++sx)
            village = st.at(wd.generator(), sx, sz, SEED);
    check(village != nullptr, "деревня нашлась");
    if (!village) return;
    const u64 victim = village->residents.back().key;
    st.markDead(village->id, victim);

    auto save = [&] {
        return mgr.save(slot, wd, reg, player, deltas, SEED, 3, day, spawner, treasures,
                        "Регионы") == save::SaveStatus::Ok;
    };
    auto partFiles = [&] {
        std::set<std::string> out;
        for (const auto& f : save::catalogFiles(slot.path()))
            if (f != save::CATALOG_MANIFEST) out.insert(f);
        return out;
    };
    auto has = [](const std::set<std::string>& files, const char* prefix) {
        for (const auto& f : files) if (f.rfind(prefix, 0) == 0) return true;
        return false;
    };

    check(save(), "мир сохранён каталогом");
    const std::set<std::string> first = partFiles();
    const i32 vr = settlement::settlementX(village->id) >> 2;
    const i32 vz = settlement::settlementZ(village->id) >> 2;
    char villageRegion[48];
    std::snprintf(villageRegion, sizeof(villageRegion), "region_%d_%d.", vr, vz);
    check(has(first, "world.") && has(first, "participant_0.") && has(first, "region_0_0.") &&
              has(first, "region_-2_1.") && has(first, villageRegion),
          "части: мир, хозяин, регионы с правками и регион тронутой деревни");

    check(save() && partFiles() == first,
          "сохранение без изменений не переписывает ни одной части");

    deltas.recordBlock(-1101, 41, 2000, 3);
    check(save(), "сохранено после правки");
    const std::set<std::string> second = partFiles();
    usize changed = 0;
    std::string which;
    for (const auto& f : second) if (!first.count(f)) { ++changed; which = f; }
    check(changed == 1 && which.rfind("region_-2_1.", 0) == 0,
          "правка в одном месте — переписан один регион");

    // Загрузка собирает мир из всех частей.
    ecs::Registry reg2;
    const ecs::Entity p2 = reg2.create();
    reg2.add(p2, ecs::Transform{});
    reg2.add(p2, items::Wallet{});
    world::ChunkManager wd2(SEED, 2);
    save::WorldDeltaStore d2;
    npc::NpcSpawner sp2;
    hazards::TreasureKeeper tr2;
    world::DayCycle day2;
    u64 outSeed = 0; u32 outPlay = 0;
    check(mgr.load(slot, wd2, reg2, p2, d2, &outSeed, &outPlay, &day2, sp2, tr2) ==
              save::SaveStatus::Ok, "каталог загружен");
    check(d2.chunkCount() == deltas.chunkCount() && d2.totalMods() == deltas.totalMods(),
          "правки всех регионов на месте");
    check(sp2.isDead(village->id, victim), "и убитый житель — в своём регионе");

    // Регион исчез из каталога — мир не собирается.
    const std::vector<std::string> files = save::catalogFiles(slot.path());
    for (const auto& f : files)
        if (f.rfind("region_0_0.", 0) == 0) std::remove((slot.path() + "/" + f).c_str());
    check(!slot.exists() &&
              mgr.load(slot, wd2, reg2, p2, d2, &outSeed, &outPlay, &day2, sp2, tr2) !=
                  save::SaveStatus::Ok,
          "без региона мир не открывается, а не открывается наполовину");
    slot.removeFiles();
}

// ------------------------------------------------------------
// Прошлое поколение каталога (аудит AA-готовности, SAVE-004): часть
// последнего сохранения испорчена на диске — мир не пропал: загрузка
// открывает прошлое поколение и говорит об этом, а открыв, делает его
// текущим.
// ------------------------------------------------------------
void testSaveOpensPreviousGeneration() {
    group("сохранения: последнее повреждено — открывается прошлое поколение (SAVE-004)");
    items::items();
    world::blocks();
    npc::npcRegistry();

    save::SaveManager mgr;
    mgr.init("build/hostcheck");
    const save::SaveSlot slot = mgr.slots().slot(1, 1);
    slot.removeFiles();

    constexpr u64 SEED = 0x71A6E;
    world::ChunkManager wd(SEED, 2);
    world::DayCycle day;
    save::WorldDeltaStore deltas;
    ecs::Registry reg;
    const ecs::Entity player = reg.create();
    reg.add(player, ecs::Transform{});
    reg.add(player, items::Wallet{});
    npc::NpcSpawner spawner;
    hazards::TreasureKeeper treasures;
    auto save = [&](u64 gold) {
        reg.get<items::Wallet>(player)->gold = gold;
        return mgr.save(slot, wd, reg, player, deltas, SEED, 3, day, spawner, treasures, "Поколения") ==
               save::SaveStatus::Ok;
    };
    check(save(10) && save(20), "мир записан дважды: 10 золота, затем 20");

    // Часть участника текущего поколения испорчена на диске.
    std::string part;
    for (const auto& f : save::catalogFiles(slot.path()))
        if (f.rfind("participant_0.", 0) == 0) part = slot.path() + "/" + f;
    if (std::FILE* f = std::fopen(part.c_str(), "r+b")) {
        std::fseek(f, -2, SEEK_END);
        const int c = std::fgetc(f);
        std::fseek(f, -2, SEEK_END);
        std::fputc(c ^ 0x5A, f);
        std::fclose(f);
    }

    save::LoadedSave loaded;
    check(!part.empty() && mgr.read(slot, loaded) == save::SaveStatus::Ok && loaded.previous,
          "текущее не читается — открыто прошлое поколение, с пометкой для игрока");
    ecs::Registry reg2;
    const ecs::Entity p2 = reg2.create();
    reg2.add(p2, ecs::Transform{});
    reg2.add(p2, items::Wallet{});
    world::ChunkManager wd2(SEED, 2);
    save::WorldDeltaStore d2;
    npc::NpcSpawner sp2;
    hazards::TreasureKeeper tr2;
    world::DayCycle day2;
    u64 outSeed = 0;
    u32 outPlay = 0;
    check(mgr.apply(loaded, wd2, reg2, p2, d2, &outSeed, &outPlay, &day2, sp2, tr2) == save::SaveStatus::Ok &&
              reg2.get<items::Wallet>(p2)->gold == 10,
          "и в нём — мир прошлой записи: 10 золота");
    check(mgr.promotePrevious(slot) && mgr.read(slot, loaded) == save::SaveStatus::Ok && !loaded.previous,
          "открыв, загрузка делает прошлое текущим — дальше слот читается как обычно");

    // Запись, которая себя не прочитает, на диск не ложится: писатель
    // пишет полку книг как есть, читатель отвергает неизвестный бит.
    const std::vector<std::string> before = save::catalogFiles(slot.path());
    reg.add(player, books::Library{});
    reg.get<books::Library>(player)->shelf = 1u;   // бит BOOK_NONE: книги «нет книги» не бывает
    reg.get<items::Wallet>(player)->gold = 30;
    const save::SaveStatus bad =
        mgr.save(slot, wd, reg, player, deltas, SEED, 3, day, spawner, treasures, "Поколения");
    check(bad == save::SaveStatus::CorruptedData && save::catalogFiles(slot.path()) == before,
          "неразборная запись не пишется: слот на диске тот же");
    ecs::Registry reg3;
    const ecs::Entity p3 = reg3.create();
    reg3.add(p3, ecs::Transform{});
    reg3.add(p3, items::Wallet{});
    world::ChunkManager wd3(SEED, 2);
    save::WorldDeltaStore d3;
    npc::NpcSpawner sp3;
    hazards::TreasureKeeper tr3;
    world::DayCycle day3;
    check(mgr.read(slot, loaded) == save::SaveStatus::Ok && !loaded.previous &&
              mgr.apply(loaded, wd3, reg3, p3, d3, &outSeed, &outPlay, &day3, sp3, tr3) == save::SaveStatus::Ok &&
              reg3.get<items::Wallet>(p3)->gold == 10,
          "и открывается прежней записью: 10 золота, не 30");
    check(save::problemText(save::SaveStatus::CorruptedData, true) == config::StrKey::Save_WriteUnreadable,
          "игроку — своё слово: записанное не прочиталось бы");

    // Испорчен сам манифест текущего поколения, а прошлое целиком на
    // месте: в списке мир открываемый, и загрузка доходит до прошлого.
    reg.get<books::Library>(player)->shelf = 0;
    check(save(40), "ещё запись: 40 золота, прошлое — 10");
    if (std::FILE* f = std::fopen((slot.path() + "/" + save::CATALOG_MANIFEST).c_str(), "r+b")) {
        std::fseek(f, 20, SEEK_SET);
        std::fputc(0x7F, f);
        std::fclose(f);
    }
    const save::SlotMeta listed = mgr.slots().scan(1, 1);
    check(listed.openable() && listed.seed == SEED, "манифест испорчен — в списке мир открываемый, по прошлому");
    check(mgr.read(slot, loaded) == save::SaveStatus::Ok && loaded.previous,
          "и загрузка открывает прошлое поколение");
    slot.removeFiles();
}

// ------------------------------------------------------------
void testWorldsMenuCreateAndTransfer() {
    group("миры: создание с клавиатуры, список, выгрузка и загрузка");

    items::items();
    world::blocks();

    // ---- 1. Поле ввода: буфер не портится ----
    //
    // Кириллица в UTF-8 двухбайтовая, и забой «на байт» оставлял бы
    // за собой половину буквы, а переполнение обрезало бы строку
    // посреди символа. И то и другое превращает имя в мусор.
    {
        ui::TextEntry te;
        check(te.empty(), "поле начинается пустым");
        check(!te.backspace(), "забой на пустом поле ничего не делает");

        check(te.insert((u32)'A'), "латинская буква набирается");
        check(te.insert(0x414u),   "кириллическая тоже");   // Д
        check(te.insert((u32)' '), "и пробел");
        check(std::strcmp(te.text(), "AД ") == 0, "строка ровно та, что набрали");
        check(te.glyphs() == 3, "символов три, а не четыре байта");
        check(te.bytes() == 4,  "а байтов четыре: Д двухбайтовая");

        te.backspace();
        te.backspace();
        check(std::strcmp(te.text(), "A") == 0,
              "забой снимает символ целиком, а не байт");
        check(te.bytes() == 1, "и хвоста от него не остаётся");

        // Символ, которого нет в шрифте, не берём: имя, показанное
        // рядом пустых клеток, хуже безымянного.
        check(!te.insert(0x4E2Du), "иероглиф не принимается");
        check(!te.insert(0x1F600u), "и картинка тоже");
        check(std::strcmp(te.text(), "A") == 0, "поле от этого не изменилось");

        // Переполнение: буква, влезшая наполовину, портит строку с
        // середины, поэтому не влезает она целиком.
        ui::TextEntry full;
        for (u32 i = 0; i < ui::TextEntry::CAP + 10; ++i) full.insert(0x414u);
        check(full.bytes() <= ui::TextEntry::CAP, "буфер не переполнился");
        check(full.bytes() % 2 == 0, "и обрезан по границе символа");
        i32 lead = 0;
        for (u32 i = 0; i < full.bytes(); ++i)
            if (((u8)full.text()[i] & 0xC0) != 0x80) ++lead;
        check((u32)lead == full.glyphs(), "каждый символ цел");

        ui::TextEntry st;
        st.setText("МИР ОДИН");
        check(std::strcmp(st.text(), "МИР ОДИН") == 0, "setText кладёт как есть");
        st.setText("");
        check(st.empty(), "и пустую строку тоже");
    }

    // ---- 2. Раскладка: каждая клавиша рисуется ----
    //
    // Клавиша, которой нет в шрифте, — пустая клетка: нажать её
    // можно, а понять, что нажал, нельзя.
    {
        i32 keys = 0, unprintable = 0, dupes = 0;
        for (u8 pi = 0; pi < (u8)ui::KeyPage::Count; ++pi) {
            const auto page = (ui::KeyPage)pi;
            std::vector<u32> seen;
            for (u32 r = 0; r < ui::keyRowCount(page); ++r)
                for (u32 c = 0; c < ui::keysInRow(page, r); ++c) {
                    const u32 cp = ui::keyAt(page, r, c);
                    ++keys;
                    if (ui::glyphIndex(cp) < 0) ++unprintable;
                    for (u32 s : seen) if (s == cp) ++dupes;
                    seen.push_back(cp);
                }
        }
        char m[120];
        std::snprintf(m, sizeof(m), "клавиш на трёх страницах: %d", keys);
        check(keys > 60, m);
        check(unprintable == 0, "и каждая из них рисуется шрифтом");
        check(dupes == 0, "и ни одна не повторяется на своей странице");

        // Страницы переключаются по кругу и возвращаются к началу.
        ui::KeyPage p = ui::KeyPage::Latin;
        for (u8 i = 0; i < (u8)ui::KeyPage::Count; ++i) p = ui::nextKeyPage(p);
        check(p == ui::KeyPage::Latin, "круг страниц замыкается");
    }

    // ---- 3. Зерно по набранному ----
    //
    // Игрок, вводящий 12345, ждёт тот самый мир, который ему назвали,
    // а не хэш от строки «12345».
    {
        check(world::seedFromText("12345") == 12345ull, "число — это число");
        check(world::seedFromText("  770  ") == 770ull, "пробелы по краям не мешают");
        check(world::seedFromText("0") == 0ull, "ноль читается нулём");
        check(world::seedFromText("") == 0ull, "пустая строка — ноль");

        const u64 a = world::seedFromText("ДОЛИНА");
        const u64 b = world::seedFromText("ДОЛИНЫ");
        check(a != 0ull, "слово даёт зерно, а не отказ");
        check(a != b, "разные слова — разные зёрна");
        check(world::seedFromText("ДОЛИНА") == a, "и одно и то же слово — то же");
        check(world::seedFromText("12 34") != 1234ull,
              "число с дыркой посередине числом не считается");

        char name[world::WORLD_NAME_CAP];
        world::defaultWorldName(name, sizeof(name), 0xABCD1234ull);
        check(name[0] != '\0', "имя по умолчанию не пустое");
        check(std::strlen(name) < sizeof(save::SlotMeta::worldName),
              "и влезает в метаданные слота целиком");
        char other[world::WORLD_NAME_CAP];
        world::defaultWorldName(other, sizeof(other), 0x1111ull);
        check(std::strcmp(name, other) != 0, "у разных миров имена разные");
    }

    // ---- 4. Экран создания: клавиатура вправду набирает ----
    //
    // Раскладка берётся у той же функции, по которой экран ловит
    // касания: копия её правил проверяла бы копию, а расходятся они
    // молча — палец попадает мимо клавиши, и ввода нет.
    {
        constexpr i32 W = 1920, H = 1080, DPI = 420;
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, { 0.f, 40.f, 0.f });
        world::ChunkManager wd(0xD2A6, 1);

        ui::UiSystem sys;
        sys.setDensityDpi(DPI);
        sys.setScreenSize(W, H);
        sys.openNewWorld();
        check(sys.screen == ui::Screen::NewWorld, "экран создания открылся");
        check(sys.newWorldName.empty() && sys.newWorldSeed.empty(),
              "и оба поля пусты");

        auto frame = [&]() {
            sys.tickUi(1.f / 60.f);
            sys.buildFrame(pl, wd, 60.f);
        };
        auto tap = [&](ui::Rect r) {
            const f32 cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
            frame();
            sys.routeTouch(1, cx, cy, 0);
            frame();
            sys.routeTouch(1, cx, cy, 1);
            frame();
        };

        const ui::NewWorldLayout NW = sys.newWorldLayout();
        check(NW.keyboard.h > 0.f && NW.keyboard.w > 0.f,
              "клавиатуре досталось место на экране");

        sys.keyPage = ui::KeyPage::Latin;
        const ui::KeyboardLayout KB = ui::keyboardLayout(
            sys.keyPage, NW.keyboard,
            sys.layout().dp(ui::theme::SPACE_XS_DP),
            sys.layout().dp(ui::theme::TOUCH_MIN_DP));

        // Клавиатура ОБЯЗАНА помещаться в отведённое ей место.
        // Пока поля стояли столбиком, ей оставалось меньше высоты
        // одной клавиши: она вылезала за экран и накрывала «создать»,
        // и нажать его было нельзя вовсе.
        {
            const ui::Rect last = KB.backspaceRect();
            char m[160];
            std::snprintf(m, sizeof(m),
                          "клавиатура занимает %.0f из %.0f точек по высоте",
                          (double)(last.y + last.h - NW.keyboard.y),
                          (double)NW.keyboard.h);
            check(true, m);
            check(last.y + last.h <= NW.keyboard.y + NW.keyboard.h + 1.f,
                  "и не вылезает за отведённую область");
            check(last.h >= sys.layout().dp(ui::theme::TOUCH_MIN_DP) - 0.5f,
                  "а клавиши не мельче цели касания");
            check(KB.keyRect(0, 0).w >= 24.f, "и не уже, чем можно попасть");
        }

        // Ни одна клавиша не накрывает «создать» и поля.
        {
            i32 overlap = 0;
            const ui::Rect guarded[4] = { NW.name, NW.seed, NW.random, NW.create };
            for (u32 r = 0; r < ui::keyRowCount(sys.keyPage); ++r)
                for (u32 c = 0; c < ui::keysInRow(sys.keyPage, r); ++c) {
                    const ui::Rect k = KB.keyRect(r, c);
                    for (const ui::Rect& g : guarded)
                        if (k.x < g.x + g.w && g.x < k.x + k.w &&
                            k.y < g.y + g.h && g.y < k.y + k.h) ++overlap;
                }
            check(overlap == 0, "и не накрывает ни поля, ни кнопку «создать»");
        }

        // Клавиатура спрятана, пока поле не нажали (решение автора
        // 3 октября 2026): по её месту нажатие ничего не набирает.
        check(!sys.newWorldKeyboard, "экран открылся со спрятанной клавиатурой");
        tap(KB.keyRect(0, 0));
        check(sys.newWorldName.empty(), "и нажатие по месту клавиши ничего не набрало");
        // Мышью поле выбирается, а клавиатура не открывается: на
        // компьютере печатают клавишами.
        sys.pointerInput(true);
        tap(NW.seed);
        check(sys.newWorldField == ui::WorldField::Seed && !sys.newWorldKeyboard,
              "щелчок мышью по полю выбирает его, клавиатура не появляется");
        // Пальцем — появляется.
        sys.pointerInput(false);
        tap(NW.name);
        check(sys.newWorldField == ui::WorldField::Name && sys.newWorldKeyboard,
              "касание поля открывает экранную клавиатуру");

        // Набираем первые три клавиши верхнего ряда.
        std::string expect;
        for (u32 c = 0; c < 3; ++c) {
            const u32 cp = ui::keyAt(sys.keyPage, 0, c);
            expect.push_back((char)cp);
            tap(KB.keyRect(0, c));
        }
        check(sys.newWorldName.text() == expect,
              "нажатия по клавишам набрали имя");

        tap(KB.backspaceRect());
        expect.pop_back();
        check(sys.newWorldName.text() == expect, "забой стёр последний символ");

        tap(KB.spaceRect());
        check(sys.newWorldName.bytes() == expect.size() + 1,
              "пробел набирается тоже");

        // Переключение поля: то же нажатие теперь уходит в зерно.
        const u32 nameBytes = sys.newWorldName.bytes();
        tap(NW.seed);
        check(sys.newWorldField == ui::WorldField::Seed,
              "тап по полю зерна переводит набор в него");
        tap(KB.keyRect(0, 0));
        check(sys.newWorldName.bytes() == nameBytes, "имя больше не меняется");
        check(!sys.newWorldSeed.empty(), "а зерно набирается");

        // «Случайно» заполняет поле зерна числом.
        tap(NW.random);
        check(!sys.newWorldSeed.empty(), "кнопка «случайно» заполнила поле");
        bool allDigits = true;
        for (const char* p = sys.newWorldSeed.text(); *p; ++p)
            if (*p < '0' || *p > '9') allDigits = false;
        check(allDigits, "и заполнила его числом, а не словом");

        // Смена страницы клавиатуры.
        tap(KB.pageRect());
        check(sys.keyPage != ui::KeyPage::Latin, "страница клавиатуры сменилась");

        // «Создать» зовёт обработчик и отдаёт ему НАБРАННОЕ.
        std::string gotName, gotSeed;
        i32 calls = 0;
        sys.onCreateWorld = [&](const char* n, const char* s) {
            gotName = n ? n : ""; gotSeed = s ? s : ""; ++calls;
        };
        const std::string wantName = sys.newWorldName.text();
        const std::string wantSeed = sys.newWorldSeed.text();
        tap(NW.create);
        check(calls == 1, "кнопка «создать» позвала обработчик");
        check(gotName == wantName, "и передала набранное имя");
        check(gotSeed == wantSeed, "и набранное зерно");

        // «Назад» сначала прячет клавиатуру, потом закрывает экран.
        sys.onBackPressed();
        check(sys.screen == ui::Screen::NewWorld && !sys.newWorldKeyboard,
              "«назад» прячет клавиатуру, экран остаётся");
        sys.onBackPressed();
        check(sys.screen != ui::Screen::NewWorld, "второе «назад» закрывает экран");

        // С геймпада: A на поле открывает клавиатуру, Enter — нет.
        sys.openNewWorld();
        frame();
        sys.noteNavSource(ui::UiSystem::NavSource::Keys);
        sys.navigate(ui::UiSystem::NavDir::Down);
        frame();
        sys.activateFocus();
        frame();
        check(!sys.newWorldKeyboard, "Enter на поле клавиатуру не открывает");
        sys.noteNavSource(ui::UiSystem::NavSource::Pad);
        sys.activateFocus();
        frame();
        check(sys.newWorldKeyboard, "кнопка A на поле — открывает");
    }

    // ---- 4б. И помещается не только на одном экране ----
    //
    // Телефон держат и стоя, и лёжа, и плотность у всех разная. Ряд
    // из одиннадцати клавиш — самое тесное, что есть в игре, и если
    // он где-то не помещается, то не помещается молча.
    {
        struct Screen { i32 w, h, dpi; const char* what; };
        const Screen screens[] = {
            { 1080, 1920, 420, "телефон стоя" },
            { 1920, 1080, 420, "телефон лёжа" },
            { 1440, 3200, 560, "плотный экран стоя" },
            {  720, 1280, 320, "мелкий экран стоя" },
            { 2560, 1600, 280, "планшет лёжа" },
        };
        for (const Screen& sc : screens) {
            ui::UiSystem sys;
            sys.setDensityDpi(sc.dpi);
            sys.setScreenSize(sc.w, sc.h);
            sys.openNewWorld();

            const ui::NewWorldLayout NW = sys.newWorldLayout();
            const f32 minTouch = sys.layout().dp(ui::theme::TOUCH_MIN_DP);

            bool fits = true, wide = true, tall = true, clear = true;
            for (u8 pi = 0; pi < (u8)ui::KeyPage::Count; ++pi) {
                const auto page = (ui::KeyPage)pi;
                const ui::KeyboardLayout KB = ui::keyboardLayout(
                    page, NW.keyboard, sys.layout().dp(ui::theme::SPACE_XS_DP),
                    minTouch);
                const ui::Rect last = KB.backspaceRect();
                if (last.y + last.h > NW.keyboard.y + NW.keyboard.h + 1.f) fits = false;
                if (last.h < minTouch - 0.5f) tall = false;
                for (u32 r = 0; r < ui::keyRowCount(page); ++r) {
                    for (u32 c = 0; c < ui::keysInRow(page, r); ++c) {
                        const ui::Rect k = KB.keyRect(r, c);
                        // Двадцать четыре точки — примерно полпальца:
                        // уже этого промахиваются даже по букве.
                        if (k.w < 24.f) wide = false;
                        const ui::Rect g[4] = { NW.name, NW.seed, NW.random,
                                                NW.create };
                        for (const ui::Rect& q : g)
                            if (k.x < q.x + q.w && q.x < k.x + k.w &&
                                k.y < q.y + q.h && q.y < k.y + k.h) clear = false;
                    }
                }
            }
            char m[160];
            std::snprintf(m, sizeof(m), "%s: клавиатура помещается", sc.what);
            check(fits, m);
            std::snprintf(m, sizeof(m), "%s: клавиши не мельче пальца", sc.what);
            check(tall && wide, m);
            std::snprintf(m, sizeof(m), "%s: поля и «создать» не накрыты", sc.what);
            check(clear, m);
        }
    }

    // ---- 5. Миры — в главном меню, а не в паузе ----
    {
        bool inPause = false;
        for (const auto& e : ui::menuEntries())
            if (e.target == ui::Screen::Worlds) inPause = true;
        check(!inPause, "в паузе раздела миров нет");

        world::blocks();
        items::items();
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0x3A11Dull, 1);

        ui::UiSystem sys;
        sys.setDensityDpi(420);
        sys.setScreenSize(1920, 1080);
        sys.enterMainMenu();
        auto frame = [&]() { sys.tickUi(1.f / 60.f); sys.buildFrame(pl, wd, 60.f); };
        frame();
        const ui::Rect b = sys.mainMenuLayout().buttons[1];
        const f32 cx = b.x + b.w * 0.5f, cy = b.y + b.h * 0.5f;
        sys.routeTouch(1, cx, cy, 0);
        frame();
        sys.routeTouch(1, cx, cy, 1);
        frame();
        check(sys.screen == ui::Screen::Worlds, "главное меню ведёт в миры");
        check(sys.paused(), "пока список открыт, игра стоит");
        sys.onBackPressed();
        check(sys.screen == ui::Screen::MainMenu,
              "«назад» из миров — в главное меню, а не в игру");
    }

    // ---- 6. Выгрузка и загрузка: мир уезжает файлом и возвращается ----
    {
        save::SaveManager mgr;
        mgr.init("build/hostcheck");
        const save::SaveSlot from = mgr.slots().slot(0, 1);
        const save::SaveSlot to   = mgr.slots().slot(1, 1);
        from.removeFiles();
        to.removeFiles();
        mgr.slots().slot(2, 1).removeFiles();

        constexpr u64 SEED = 0x2B0AD5ull;
        world::ChunkManager wd(SEED, 2);
        world::DayCycle day;
        save::WorldDeltaStore deltas;
        ecs::Registry reg;
        const ecs::Entity player = reg.create();
        ecs::Transform tf; tf.position = { 3.5f, 42.f, -9.25f };
        reg.add(player, tf);
        items::Wallet wal; wal.gold = 999;
        reg.add(player, wal);
        npc::NpcSpawner spawner;
        hazards::TreasureKeeper treasures;

        check(mgr.save(from, wd, reg, player, deltas, SEED, 61, day,
                       spawner, treasures, "Долина Ветров")
              == save::SaveStatus::Ok, "мир сохранён под своим именем");

        save::SlotMeta meta;
        check(mgr.peekMeta(from, meta) == save::SaveStatus::Ok &&
              std::strcmp(meta.worldName, "Долина Ветров") == 0,
              "имя, которое дал игрок, попало в метаданные");

        // Имя файла — латиница: кириллица и пробелы на чужих файловых
        // системах кончаются по-разному, а настоящее имя едет внутри.
        const std::string fname = save::exportFileName(meta);
        check(!fname.empty(), "имя файла не пустое");
        bool safe = true;
        for (char c : fname) {
            const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                            (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                            c == '.';
            if (!ok) safe = false;
        }
        check(safe, "и состоит только из безопасных символов");
        check(fname.find(save::EXPORT_EXT) != std::string::npos,
              "и оканчивается расширением мира");
        // Расширение — Galdhold world (поручение автора 5 октября 2026):
        // прежнее .vxworld осталось от рабочего названия VoxelRPG.
        check(std::string(save::EXPORT_EXT) == ".ghwrld" && fname.size() > 7 &&
                  fname.compare(fname.size() - 7, 7, ".ghwrld") == 0,
              "выгруженный мир — файл .ghwrld");
        const std::string act =
            readSource("app/src/main/java/com/dpsmpx/galdhold/MainActivity.java");
        check(act.find("\"picked_world.ghwrld\"") != std::string::npos &&
                  act.find(".vxworld") == std::string::npos,
              "и выбранный в системе файл игра на Android кладёт под тем же расширением");

        const std::string dir = "build/hostcheck/exporttest";
        std::remove((dir + "/" + fname).c_str());
        ::mkdir("build/hostcheck", 0775);
        ::mkdir(dir.c_str(), 0775);

        std::string outPath;
        check(save::exportSlot(from, dir, outPath) == save::TransferStatus::Ok,
              "мир выгружен одним файлом");
        check(!outPath.empty(), "и путь к нему назван");

        const auto files = save::listExports(dir);
        check(files.size() == 1, "и виден в списке выгруженных");

        // Забираем в ДРУГОЙ слот — тот, где ничего не было.
        check(!to.occupied(), "целевой слот пуст");
        // Игра другой версии тел этот мир не откроет — и не берёт его,
        // а говорит почему (SAVE-007): «загружено» было бы неправдой.
        check(save::importSlot(outPath, to, save::SAVE_VERSION + 1) == save::TransferStatus::OtherVersion &&
                  !to.occupied(),
              "мир другой версии тел не загружается, слот пуст");
        check(save::importSlot(outPath, to, save::SAVE_VERSION) == save::TransferStatus::Ok,
              "файл загружен обратно");
        check(to.exists() && save::catalogFiles(to.path()) == save::catalogFiles(from.path()),
              "и в слоте — тот же каталог: манифест и все части");
        // В занятый слот — нет: загрузка стёрла бы мир без вопроса
        // (аудит AA-готовности, SAVE-014: ответ выбора файла приходил в
        // чужой запуск и ложился в П1С1).
        {
            const auto beforeFiles = save::catalogFiles(to.path());
            check(save::importSlot(outPath, to) == save::TransferStatus::TargetBusy &&
                      save::catalogFiles(to.path()) == beforeFiles,
                  "в занятый слот файл не ложится, мир в нём не тронут");
        }

        save::SlotMeta back;
        check(mgr.peekMeta(to, back) == save::SaveStatus::Ok, "метаданные читаются");
        check(back.seed == SEED, "зерно то же");
        check(std::strcmp(back.worldName, "Долина Ветров") == 0,
              "и имя мира пережило дорогу");

        // И мир из файла действительно открывается.
        ecs::Registry reg2;
        const ecs::Entity p2 = reg2.create();
        reg2.add(p2, ecs::Transform{});
        reg2.add(p2, items::Wallet{});
        world::ChunkManager wd2(SEED, 2);
        save::WorldDeltaStore d2;
        npc::NpcSpawner sp2;
        hazards::TreasureKeeper tr2;
        world::DayCycle day2;
        u64 outSeed = 0; u32 outPlay = 0;
        check(mgr.load(to, wd2, reg2, p2, d2, &outSeed, &outPlay, &day2,
                       sp2, tr2) == save::SaveStatus::Ok,
              "загруженный из файла мир открывается");
        check(outPlay == 61, "и помнит, сколько в нём играли");
        auto* t2 = reg2.get<ecs::Transform>(p2);
        check(t2 && std::fabs(t2->position.y - 42.f) < 0.01f,
              "и где стоял игрок");

        // Чужой файл не принимается молча: слот бы испортился.
        const std::string junk = dir + "/junk" + save::EXPORT_EXT;
        {
            std::FILE* jf = std::fopen(junk.c_str(), "wb");
            check(jf != nullptr, "мусорный файл создан");
            if (jf) { std::fputs("this is not a world at all", jf); std::fclose(jf); }
        }
        check(save::importSlot(junk, mgr.slots().slot(2, 1))
              == save::TransferStatus::BadFile,
              "мусор вместо мира отвергается");
        check(!mgr.slots().slot(2, 1).occupied(),
              "и слот от этого не испортился");

        // И чужой файл, устроенный ПРАВИЛЬНО, но не наш: длины сходятся,
        // версия та же, а метка в начале чужая. Без метки такой файл
        // разобрался бы как свой и лёг бы в слот мусором.
        const std::string alien = dir + "/alien" + save::EXPORT_EXT;
        {
            std::FILE* af = std::fopen(alien.c_str(), "wb");
            check(af != nullptr, "чужой файл создан");
            if (af) {
                const u8 head[16] = {
                    'N','O','P','E',            // не наша метка
                    2, 0, 0, 0,                 // версия та же
                    1, 0, 0, 0,                 // один файл
                    2, 0, 0, 0,                 // имя в 2 байта
                };
                std::fwrite(head, 1, sizeof(head), af);
                std::fwrite("abcd", 1, 4, af);
                std::fclose(af);
            }
        }
        check(save::importSlot(alien, mgr.slots().slot(2, 1))
              == save::TransferStatus::BadFile,
              "и правильно устроенный чужой файл — тоже");
        check(!mgr.slots().slot(2, 1).occupied(),
              "слот по-прежнему пуст");
        std::remove(alien.c_str());

        // Наш файл, но контейнер другой версии игры (SAVE-007): не «это
        // не мир», а своя причина; слот пуст.
        const std::string newer = dir + "/newer" + save::EXPORT_EXT;
        {
            std::FILE* nf = std::fopen(newer.c_str(), "wb");
            check(nf != nullptr, "файл другой версии создан");
            if (nf) {
                const u8 head[12] = {
                    'W','V','O','X',            // наша метка ("VWOX" младшим байтом вперёд)
                    99, 0, 0, 0,                // версия контейнера — чужая
                    1, 0, 0, 0,
                };
                std::fwrite(head, 1, sizeof(head), nf);
                std::fclose(nf);
            }
        }
        const save::TransferStatus nst = save::importSlot(newer, mgr.slots().slot(2, 1));
        check(nst == save::TransferStatus::OtherVersion &&
                  save::transferText(nst) == config::StrKey::Transfer_OtherVersion &&
                  !mgr.slots().slot(2, 1).occupied(),
              "контейнер другой версии — «мир из другой версии игры», слот пуст");
        std::remove(newer.c_str());

        // Файл больше предела не читается в память целиком: чужой файл
        // в гигабайты на телефоне кончился бы вылетом (аудит ИБ, 3.7).
        // Разреженный: на Linux места на диске он почти не занимает.
        const std::string huge = dir + "/huge" + save::EXPORT_EXT;
        {
            std::FILE* hf = std::fopen(huge.c_str(), "wb");
            check(hf != nullptr, "большой файл создан");
            if (hf) {
                std::fwrite("VWOX", 1, 4, hf);
                std::fseek(hf, (long)save::EXPORT_MAX_BYTES, SEEK_SET);
                std::fputc(0, hf);
                std::fclose(hf);
            }
        }
        check(save::importSlot(huge, mgr.slots().slot(2, 1)) == save::TransferStatus::TooLarge &&
                  !mgr.slots().slot(2, 1).occupied(),
              "файл больше предела — «слишком большой», слот не тронут");
        std::remove(huge.c_str());
        // Копия выбранного файла на Android обрывается на том же пределе.
        {
            const std::string java = readSource("app/src/main/java/com/dpsmpx/galdhold/MainActivity.java");
            const std::string cpp  = readSource("app/src/main/cpp/src/save/save_export.h");
            check(java.find("MAX_WORLD_BYTES = 256L * 1024L * 1024L;") != std::string::npos &&
                      java.find("if (total > MAX_WORLD_BYTES) break;") != std::string::npos &&
                      cpp.find("EXPORT_MAX_BYTES = 256ull * 1024ull * 1024ull;") != std::string::npos &&
                      save::EXPORT_MAX_BYTES == 256ull * 1024ull * 1024ull,
                  "предел копии на Android — тот же, что у загрузки");
            // И копия — не в потоке интерфейса (PLAT-003): документ из
            // облака читается по сети, и главный поток на нём — ANR.
            const usize res  = java.find("protected void onActivityResult(");
            const usize copy = java.find("private static void copyPicked(");
            const usize loop = java.find("while ((n = in.read(buf)) > 0)");
            check(res != std::string::npos && copy != std::string::npos && loop != std::string::npos &&
                      res < copy && copy < loop && java.find("COPY.execute(", res) < copy &&
                      java.find("newSingleThreadExecutor()") != std::string::npos,
                  "копия выбранного файла — в своём потоке, а не в onActivityResult");
            // Копия долгая, игра всё это время на переднем плане: новый
            // выбор не открывается, пока прошлый не разобран, а отмена
            // идёт той же очередью, что и копии, — ответы не обгоняют
            // друг друга (проверяющий PR #225).
            const usize cancel = java.find("if (result != RESULT_OK || uri == null) {");
            check(cancel != std::string::npos &&
                      java.substr(cancel, 300).find("COPY.execute(") != std::string::npos,
                  "отмена выбора — той же очередью, что и копии");
            const std::string game = readSource("app/src/main/cpp/src/main.cpp");
            const usize req = game.find("ui->onImportRequested = [this](u32 p, u32 s) {");
            const std::string body = req != std::string::npos ? game.substr(req, 1600) : "";
            const usize busy = body.find("if (importInto.requested && services_.filePickerPending()) {");
            check(busy != std::string::npos && body.find("Notif_ImportBusy") != std::string::npos &&
                      busy < body.find("importInto = { p, s, true };"),
                  "пока прошлый выбор не разобран, новый не открывается — игроку «ещё копируется»");
        }

        std::remove(junk.c_str());
        std::remove(outPath.c_str());
        from.removeFiles();
        to.removeFiles();
    }

    // ---- 7. Общий каталог: туда, где файл увидят другие программы ----
    //
    // Android/data с одиннадцатой версии закрыт для чужих приложений,
    // а Android/media — нет. Выгрузка в закрытый каталог бессмысленна.
    {
        char pkg[64];
        sys::packageFromPath("/data/data/com.example.game/files", pkg, sizeof(pkg));
        check(std::strcmp(pkg, "com.example.game") == 0,
              "имя пакета читается из внутреннего пути");
        sys::packageFromPath("/data/user/0/com.other.app/files", pkg, sizeof(pkg));
        check(std::strcmp(pkg, "com.other.app") == 0, "и из пути с номером пользователя");
        sys::packageFromPath("/storage/emulated/0/Android/data/com.x.y/files",
                             pkg, sizeof(pkg));
        check(std::strcmp(pkg, "com.x.y") == 0, "и из внешнего");
        sys::packageFromPath("/tmp/nothing", pkg, sizeof(pkg));
        check(pkg[0] == '\0', "а из постороннего пути — ничего");

        char dirs[8][sys::SHARED_PATH_CAP];
        const u32 n = sys::sharedDirCandidates(
            "/data/data/com.example.game/files",
            "/storage/emulated/0/Android/data/com.example.game/files",
            dirs, 8);
        check(n > 0, "каталоги для выгрузки подобраны");
        bool media = false, dataDir = false, dupe = false;
        for (u32 i = 0; i < n; ++i) {
            if (std::strstr(dirs[i], "/Android/media/com.example.game")) media = true;
            if (std::strstr(dirs[i], "/Android/data/")) dataDir = true;
            for (u32 j = i + 1; j < n; ++j)
                if (std::strcmp(dirs[i], dirs[j]) == 0) dupe = true;
        }
        check(media, "и среди них есть Android/media — он открыт для других");
        check(!dupe, "и ни один не назван дважды");
        char m[160];
        std::snprintf(m, sizeof(m), "каталогов подобрано: %u, первый: %s",
                      n, dirs[0]);
        check(true, m);
        check(std::strstr(dirs[0], "/Android/media/") != nullptr,
              "первым пробуется именно открытый каталог");
        (void)dataDir;

        // Без единого пути подбирать нечего — и это не падение.
        check(sys::sharedDirCandidates(nullptr, nullptr, dirs, 8) == 0,
              "без путей каталогов не находится");
    }
}

// ------------------------------------------------------------
// Мир живёт в своём слоте.
//
// Выход в меню, закрытие окна и автосейв писали любой мир в слот
// автосохранения: новый мир, в котором поиграли, затирал там прежний.
// Теперь у мира есть свой слот — тот, из которого его открыли, или
// первый свободный.
// ------------------------------------------------------------
void testWorldKeepsItsSlot() {
    group("сохранения: мир пишется в свой слот, новый — в первый свободный");
    items::items();
    world::blocks();

    // Свой каталог: init() создаёт в нём saves, но сам его — нет.
    ::mkdir("build", 0777);
    ::mkdir("build/hostcheck", 0777);
    ::mkdir("build/hostcheck/slots_home", 0777);
    save::SaveManager mgr;
    mgr.init("build/hostcheck/slots_home");
    for (u32 p = 0; p < save::SaveSlotManager::NUM_PROFILES; ++p)
        for (u32 q = 0; q < save::SaveSlotManager::NUM_SLOTS; ++q)
            mgr.slots().slot(p, q).removeFiles();

    u32 p = 9, q = 9;
    check(save::firstFreeSlot(mgr.slots(), p, q) && p == 0 && q == 0,
          "в пустом каталоге первый свободный — П1 С1");

    constexpr u64 SEED = 0x5107A11ull;
    world::ChunkManager wd(SEED, 2);
    world::DayCycle day;
    save::WorldDeltaStore deltas;
    ecs::Registry reg;
    const ecs::Entity player = reg.create();
    reg.add(player, ecs::Transform{});
    reg.add(player, items::Wallet{});
    npc::NpcSpawner spawner;
    hazards::TreasureKeeper treasures;
    auto fill = [&](u32 pp, u32 qq) {
        return mgr.save(mgr.slots().slot(pp, qq), wd, reg, player, deltas, SEED, 1, day,
                        spawner, treasures, "Занято") == save::SaveStatus::Ok;
    };
    check(fill(0, 0) && fill(0, 1), "два слота заняты");
    check(save::firstFreeSlot(mgr.slots(), p, q) && p == 0 && q == 2,
          "следующий свободный — за занятыми");

    // Каталог без части — слот всё равно не свободен: там лежит
    // чей-то мир, пусть и повреждённый.
    const save::SaveSlot half = mgr.slots().slot(0, 2);
    check(fill(0, 2), "третий занят");
    const std::vector<std::string> halfFiles = save::catalogFiles(half.path());
    check(halfFiles.size() > 1, "в каталоге манифест и части");
    if (halfFiles.size() > 1) std::remove((half.path() + "/" + halfFiles[1]).c_str());
    check(!half.exists() && half.occupied(), "без части мир не целый, но слот занят");
    check(save::firstFreeSlot(mgr.slots(), p, q) && p == 1 && q == 0,
          "слот с повреждённым миром не отдаётся новому миру");

    bool allFilled = true;
    for (u32 pp = 0; pp < save::SaveSlotManager::NUM_PROFILES; ++pp)
        for (u32 qq = 0; qq < save::SaveSlotManager::NUM_SLOTS; ++qq)
            if (!(pp == 0 && qq == 2)) allFilled &= fill(pp, qq);
    check(allFilled && !save::firstFreeSlot(mgr.slots(), p, q),
          "все заняты — свободного нет, и создание мира спросит");

    for (u32 pp = 0; pp < save::SaveSlotManager::NUM_PROFILES; ++pp)
        for (u32 qq = 0; qq < save::SaveSlotManager::NUM_SLOTS; ++qq)
            mgr.slots().slot(pp, qq).removeFiles();

    // Выход, закрытие окна, потеря фокуса и автосейв идут через
    // saveWorld — в слот мира, а не в слот автосохранения.
    const std::string m = readSource("app/src/main/cpp/src/main.cpp");
    check(!m.empty(), "main.cpp прочитан");
    const usize bad = m.find("doSave(save::SaveManager::AUTOSAVE_PROFILE");
    check(bad == std::string::npos, "ни одно сохранение не пишет мимо слота мира в автосохранение");
    for (const char* at : { "void exitToMenu()", "void saveOnLeave(bool preview",
                            "if (autosaveTimer >= s.autosaveInterval) {" }) {
        const usize from = m.find(at);
        char msg[160];
        std::snprintf(msg, sizeof(msg), "«%s» сохраняет мир в его слот", at);
        check(from != std::string::npos &&
              m.substr(from, 900).find("saveWorld()") != std::string::npos, msg);
    }
    // Уход из окна и потеря фокуса пишут через saveOnLeave — сразу или
    // следующим проходом цикла (finishLeave, PLAT-003).
    const usize leave = m.find("void leaveWindow(bool deferSave");
    const usize focus = m.find("void onFocus(bool gained) override {");
    const usize finish = m.find("void finishLeave() {");
    check(leave != std::string::npos && m.substr(leave, 900).find("saveOnLeave();") != std::string::npos &&
              focus != std::string::npos &&
              m.substr(focus, 900).find("leavePending_ = Leave::Save;") != std::string::npos &&
              finish != std::string::npos &&
              m.substr(finish, 400).find("saveOnLeave(") != std::string::npos,
          "уход из окна и потеря фокуса сохраняют мир в его слот — через saveOnLeave");
}

// ------------------------------------------------------------
// Неудачная загрузка не теряет открытый мир.
//
// doLoad перестраивал мир под зерно сохранения ДО чтения каталога: мир
// другой версии или повреждённый не открывался, а открытый уже был
// заменён миром с чужим зерном. Ошибка — английской строкой статуса;
// список миров показывал такой мир обычным; без свободных слотов
// сохранение молча писало в слот автосохранения, не глядя, что там
// (DECISIONS Р19, docs/direction/SAVE_COMPATIBILITY.md, 1.1).
// ------------------------------------------------------------
void testFailedLoadKeepsOpenWorld() {
    group("сохранения: неоткрывающийся мир виден заранее, открытый мир цел");
    items::items();
    world::blocks();
    npc::npcRegistry();

    ::mkdir("build", 0777);
    ::mkdir("build/hostcheck", 0777);
    ::mkdir("build/hostcheck/slots_safe", 0777);
    save::SaveManager mgr;
    mgr.init("build/hostcheck/slots_safe");
    for (u32 p = 0; p < save::SaveSlotManager::NUM_PROFILES; ++p)
        for (u32 q = 0; q < save::SaveSlotManager::NUM_SLOTS; ++q)
            mgr.slots().slot(p, q).removeFiles();

    constexpr u64 SEED = 0x5AFE10ADull;
    world::ChunkManager wd(SEED, 2);
    world::DayCycle day;
    save::WorldDeltaStore deltas;
    ecs::Registry reg;
    const ecs::Entity player = reg.create();
    reg.add(player, ecs::Transform{});
    reg.add(player, items::Wallet{});
    npc::NpcSpawner spawner;
    hazards::TreasureKeeper treasures;
    deltas.recordBlock(3, 40, 4, 1);
    auto saveTo = [&](u32 p, u32 q) {
        return mgr.save(mgr.slots().slot(p, q), wd, reg, player, deltas, SEED, 77, day,
                        spawner, treasures, "Цел") == save::SaveStatus::Ok;
    };
    // Байты всех файлов каталога: отказ не должен тронуть ни одного.
    auto snapshot = [](const save::SaveSlot& sl) {
        std::map<std::string, std::string> out;
        std::vector<std::string> names;
        sys::listDir(sl.path().c_str(), names);
        for (const auto& n : names) {
            std::ifstream f(sl.path() + "/" + n, std::ios::binary);
            out[n] = std::string(std::istreambuf_iterator<char>(f), {});
        }
        return out;
    };

    // ---- 1. Состояние слота видно в списке заранее ----
    const save::SaveSlot ready = mgr.slots().slot(0, 0);
    const save::SaveSlot other = mgr.slots().slot(0, 1);
    const save::SaveSlot broken = mgr.slots().slot(0, 2);
    const save::SaveSlot garbled = mgr.slots().slot(1, 0);
    check(mgr.slots().scan(0, 0).state == save::SlotState::Empty &&
              mgr.slots().scan(0, 0).empty() && !mgr.slots().scan(0, 0).openable(),
          "пустой слот — пуст");
    check(saveTo(0, 0) && mgr.slots().scan(0, 0).state == save::SlotState::Ready &&
              mgr.slots().scan(0, 0).openable(),
          "сохранённый мир этой версии — открывается");

    // Мир той же разметки, но другой версии формата — как от прошлой
    // или будущей сборки.
    {
        save::SlotMeta m{};
        m.version = save::SAVE_VERSION + 1;
        m.seed = SEED;
        std::snprintf(m.worldName, sizeof(m.worldName), "%s", "Будущий");
        std::vector<save::CatalogPart> parts{ { "world", { 1, 2, 3 } } };
        check(save::writeCatalog(other.path(), m, parts) == save::SaveStatus::Ok,
              "мир другой версии записан");
    }
    const save::SlotMeta otherMeta = mgr.slots().scan(0, 1);
    check(otherMeta.exists && otherMeta.state == save::SlotState::OtherVersion &&
              !otherMeta.openable() && std::string(otherMeta.worldName) == "Будущий",
          "мир другой версии виден с именем и помечен — до попытки открыть");

    check(saveTo(0, 2), "третий мир сохранён");
    {
        const std::vector<std::string> files = save::catalogFiles(broken.path());
        if (files.size() > 1) std::remove((broken.path() + "/" + files.back()).c_str());
    }
    const save::SlotMeta brokenMeta = mgr.slots().scan(0, 2);
    check(!brokenMeta.exists && brokenMeta.state == save::SlotState::Damaged &&
              !brokenMeta.empty() && !brokenMeta.openable(),
          "мир без части — повреждённый, а не пустой");
    check(saveTo(1, 0), "четвёртый мир сохранён");
    {
        // Манифест испорчен одним байтом.
        const std::string path = garbled.path() + "/" + save::CATALOG_MANIFEST;
        std::fstream f(path, std::ios::in | std::ios::out | std::ios::binary);
        f.seekp(12);
        f.put('\x5A');
    }
    check(mgr.slots().scan(1, 0).state == save::SlotState::Damaged,
          "мир с испорченным манифестом — тоже повреждённый");

    // Манифест другого формата (аудит AA-готовности, SAVE-007): подпись
    // своя, номер раскладки чужой — мир другой версии игры, а не
    // повреждённый: «повреждён» подтолкнул бы удалить то, что другая
    // сборка откроет.
    // Номер раскладки — в начале, контрольная сумма — в хвосте у
    // манифеста любой версии: другая версия пишет свою сумму, порча
    // байта номера — нет.
    auto bumpFormat = [&](const save::SaveSlot& sl, bool resum) {
        const std::string path = sl.path() + "/" + save::CATALOG_MANIFEST;
        std::vector<u8> bytes;
        if (std::FILE* f = std::fopen(path.c_str(), "rb")) {
            u8 tmp[4096];
            for (usize n; (n = std::fread(tmp, 1, sizeof(tmp), f)) > 0;) bytes.insert(bytes.end(), tmp, tmp + n);
            std::fclose(f);
        }
        if (bytes.size() < 12) return false;
        ++bytes[4];
        if (resum) {
            const u32 crc = save::crc32_compute(bytes.data(), bytes.size() - 4);
            for (u32 k = 0; k < 4; ++k) bytes[bytes.size() - 4 + k] = (u8)(crc >> (8 * k));
        }
        std::FILE* f = std::fopen(path.c_str(), "wb");
        if (!f) return false;
        const bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
        std::fclose(f);
        return ok;
    };
    check(saveTo(1, 2) && bumpFormat(mgr.slots().slot(1, 2), true),
          "мир с манифестом другого формата (со своей суммой) записан");
    check(saveTo(2, 2) && bumpFormat(mgr.slots().slot(2, 2), false) &&
              mgr.slots().scan(2, 2).state == save::SlotState::Damaged,
          "порча байта номера при чужой сумме — повреждение, а не другая версия");
    mgr.slots().slot(2, 2).removeFiles();
    const save::SlotMeta otherFormat = mgr.slots().scan(1, 2);
    save::LoadedSave otherLoad;
    check(otherFormat.state == save::SlotState::OtherVersion && !otherFormat.exists &&
              !otherFormat.empty() && !otherFormat.openable(),
          "манифест другого формата — «другая версия игры», не пустой и не повреждённый");
    check(mgr.read(mgr.slots().slot(1, 2), otherLoad) == save::SaveStatus::UnsupportedVersion &&
              save::problemText(save::SaveStatus::UnsupportedVersion, false) ==
                  config::StrKey::Save_LoadOtherVersion,
          "и открытие говорит о версии, а не о повреждении");

    save::SlotMeta all[save::SaveSlotManager::NUM_PROFILES][save::SaveSlotManager::NUM_SLOTS];
    mgr.slots().scanAll(all);
    check(all[0][0].state == save::SlotState::Ready &&
              all[0][1].state == save::SlotState::OtherVersion &&
              all[0][2].state == save::SlotState::Damaged &&
              all[1][0].state == save::SlotState::Damaged &&
              all[1][1].state == save::SlotState::Empty &&
              all[1][2].state == save::SlotState::OtherVersion,
          "список слотов — те же состояния");

    // ---- 2. Такой мир не продолжают при запуске ----
    u64 seed = 0;
    check(save::continueWorld(mgr.slots(), 0, 0, seed) && seed == SEED,
          "мир этой версии продолжается");
    check(!save::continueWorld(mgr.slots(), 0, 1, seed),
          "мир другой версии не продолжается: его зерно дало бы мир без правок");
    check(!save::continueWorld(mgr.slots(), 0, 2, seed), "повреждённый — тоже");

    // ---- 3. Чтение отказывает, ничего не тронув ----
    //
    // read() не получает ни мира, ни игрока — тронуть живое ему нечем;
    // проверяется, что и файлы слота те же.
    struct Case { const save::SaveSlot* slot; save::SaveStatus want; const char* what; };
    for (const Case& c : { Case{ &other, save::SaveStatus::UnsupportedVersion, "другая версия" },
                           Case{ &broken, save::SaveStatus::FileNotFound, "нет части" },
                           Case{ &garbled, save::SaveStatus::CorruptedData, "испорчен манифест" } }) {
        const auto before = snapshot(*c.slot);
        save::LoadedSave loaded;
        const save::SaveStatus st = mgr.read(*c.slot, loaded);
        char msg[160];
        std::snprintf(msg, sizeof(msg), "%s: отказ «%s», файлы слота не тронуты", c.what,
                      save::statusString(st));
        check(st == c.want && loaded.parts.empty() && snapshot(*c.slot) == before, msg);
    }

    // Части сошлись с манифестом, а тело не разбирается: черновик
    // отбивает его до того, как что-то легло в мир.
    const save::SaveSlot junk = mgr.slots().slot(1, 1);
    {
        save::SlotMeta m{};
        m.version = save::SAVE_VERSION;
        m.seed = SEED + 1;
        std::vector<save::CatalogPart> parts{ { "world", { 1, 2, 3 } },
                                              { "participant_0", { 0 } } };
        check(save::writeCatalog(junk.path(), m, parts) == save::SaveStatus::Ok,
              "каталог с телами не по формату записан");
    }
    {
        save::LoadedSave loaded;
        check(mgr.slots().scan(1, 1).openable() &&
                  mgr.read(junk, loaded) == save::SaveStatus::CorruptedData,
              "целый каталог с неразборным телом — отказ при чтении, до мира");
    }

    // ---- 4. Чтение и наложение — то же, что загрузка ----
    {
        save::LoadedSave loaded;
        check(mgr.read(ready, loaded) == save::SaveStatus::Ok &&
                  loaded.meta.seed == SEED && !loaded.parts.empty(),
              "мир этой версии читается целиком");
        world::ChunkManager wd2(SEED, 2);
        save::WorldDeltaStore d2;
        ecs::Registry reg2;
        const ecs::Entity p2 = reg2.create();
        npc::NpcSpawner sp2;
        hazards::TreasureKeeper tr2;
        world::DayCycle day2;
        u64 outSeed = 0; u32 outPlay = 0;
        check(mgr.apply(loaded, wd2, reg2, p2, d2, &outSeed, &outPlay, &day2, sp2, tr2) ==
                      save::SaveStatus::Ok &&
                  outSeed == SEED && outPlay == 77 && d2.totalMods() == deltas.totalMods(),
              "и ложится в мир с тем же зерном");
        world::ChunkManager alien(SEED + 5, 2);
        check(mgr.apply(loaded, alien, reg2, p2, d2, &outSeed, &outPlay, &day2, sp2, tr2) !=
                  save::SaveStatus::Ok,
              "в мир с другим зерном — не ложится");
    }

    // ---- 5. Игроку — словами, на его языке ----
    // Язык таблиц строк и язык настроек бывают разными посреди прогона:
    // каждый возвращается к своему.
    const config::Language savedLang = config::settingsConst().language;
    const config::Language savedTable = config::L().language();
    for (const config::Language lang : { config::Language::Russian, config::Language::English }) {
        config::settings().language = lang;
        config::L().setLanguage(lang);
        bool worded = true;
        for (const save::SaveStatus st : { save::SaveStatus::FileNotFound, save::SaveStatus::ReadError,
                                           save::SaveStatus::WriteError, save::SaveStatus::BadMagic,
                                           save::SaveStatus::UnsupportedVersion,
                                           save::SaveStatus::CorruptedData,
                                           save::SaveStatus::ChecksumMismatch })
            for (const bool writing : { false, true }) {
                const char* text = config::T(save::problemText(st, writing));
                worded &= text && std::strlen(text) > 16 &&
                          std::strcmp(text, save::statusString(st)) != 0;
            }
        check(worded, lang == config::Language::Russian
                          ? "каждый отказ — фразой из таблицы строк (RU), а не статусом"
                          : "каждый отказ — фразой из таблицы строк (EN), а не статусом");
        // Выгрузка и загрузка файлом: причина отказа — на языке игрока.
        // Строки движка (transferStatusString) — для журнала, по-русски,
        // и в английской игре были видны по-русски.
        std::set<std::string> reasons;
        for (const save::TransferStatus st : { save::TransferStatus::NoSource,
                                               save::TransferStatus::NoTarget,
                                               save::TransferStatus::ReadError,
                                               save::TransferStatus::WriteError,
                                               save::TransferStatus::BadFile,
                                               save::TransferStatus::TooLarge,
                                               save::TransferStatus::OtherVersion }) {
            const char* text = config::T(save::transferText(st));
            if (text && *text && (lang != config::Language::English ||
                                  std::strcmp(text, save::transferStatusString(st)) != 0))
                reasons.insert(text);
        }
        check(reasons.size() == 7, lang == config::Language::Russian
                                       ? "отказ выгрузки и загрузки файлом — своей фразой (RU)"
                                       : "отказ выгрузки и загрузки файлом — своей фразой (EN)");
    }
    config::settings().language = savedLang;
    config::L().setLanguage(savedTable);
    check(save::problemText(save::SaveStatus::UnsupportedVersion, false) ==
                  config::StrKey::Save_LoadOtherVersion &&
              save::problemText(save::SaveStatus::ChecksumMismatch, false) ==
                  config::StrKey::Save_LoadDamaged &&
              save::problemText(save::SaveStatus::WriteError, true) ==
                  config::StrKey::Save_WriteFailed,
          "другая версия, повреждение и запись — каждое своей фразой");

    // ---- 6. Проводка в main.cpp ----
    const std::string m = readSource("app/src/main/cpp/src/main.cpp");
    const usize load = m.find("void doLoad(u32 profile, u32 slot) {");
    const usize loadEnd = m.find("\n    }\n", load);
    const std::string body = load != std::string::npos ? m.substr(load, loadEnd - load) : "";
    const usize readAt = body.find("saveMgr.read(");
    const usize makeAt = body.find("makeWorld(");
    check(readAt != std::string::npos && makeAt != std::string::npos && readAt < makeAt,
          "doLoad читает сохранение до того, как перестроить мир");
    check(body.find("return;", readAt) < makeAt,
          "и при отказе выходит, не трогая открытый мир");
    // Тот же мир — заново (SAVE-001): свежим он остаётся только до
    // первого наложения, иначе второе открытие из главного меню (там
    // тактов нет) легло бы поверх первого.
    // Наложение — дорогой сеанса (WorldSession::applyLoaded), той же,
    // что у сценарной проверки (tests_session.cpp).
    const usize freshAt = body.find("|| !session_->fresh) makeWorld(meta.seed);");
    const usize sessAt  = body.find("session_->applyLoaded(saveMgr, loaded, *player);");
    check(freshAt != std::string::npos && sessAt != std::string::npos && freshAt < sessAt &&
              body.find("saveMgr.apply(") == std::string::npos,
          "doLoad строит заново и тот же мир, если он не свежий, и кладёт сохранение дорогой сеанса");
    const std::string ws = readSource("app/src/main/cpp/src/game/world_session.cpp");
    const usize wsAt  = ws.find("save::SaveStatus WorldSession::applyLoaded(");
    const usize wsEnd = wsAt == std::string::npos ? std::string::npos : ws.find("\n}\n", wsAt);
    const std::string ab = wsAt == std::string::npos || wsEnd == std::string::npos
                               ? std::string() : ws.substr(wsAt, wsEnd - wsAt);
    const usize staleAt = ab.find("fresh = false;");
    const usize applyAt = ab.find("mgr.apply(");
    check(staleAt != std::string::npos && applyAt != std::string::npos && staleAt < applyAt,
          "сеанс снимает «свежий» до наложения");
    // Открыто прошлое поколение (SAVE-004) — оно становится текущим, и
    // игрок слышит, что потерял минуты.
    const usize prevAt = body.find("if (loaded.previous) {");
    check(prevAt != std::string::npos && body.find("saveMgr.promotePrevious(sl)", prevAt) != std::string::npos &&
              body.find("Save_LoadPrevious", prevAt) != std::string::npos,
          "открытое прошлое поколение становится текущим, и игроку сказано");
    // Пауза смерти (SAVE-006) снимается до погоды: возвращение двигает героя.
    const usize deathAt = ab.find("who.clearDeathState(*world);");
    const usize snapAt  = ab.find("weather.snap(", applyAt == std::string::npos ? 0 : applyAt);
    check(deathAt != std::string::npos && applyAt < deathAt && deathAt < snapAt &&
              snapAt != std::string::npos,
          "смерть прошлой жизни снимается после наложения и до погоды по месту героя");
    check(m.find("transferStatusString") == std::string::npos,
          "причина отказа выгрузки и загрузки — из таблиц строк, а не строкой движка");
    check(m.find("ui->setStatus(save::statusString") == std::string::npos &&
              m.find("ui->notify(save::statusString") == std::string::npos,
          "игроку не показывается английская строка статуса");
    const usize sw = m.find("void saveWorld() {");
    const std::string swBody = sw != std::string::npos ? m.substr(sw, 1600) : "";
    check(swBody.find("AUTOSAVE_") == std::string::npos &&
              swBody.find("Save_NoFreeSlot") != std::string::npos,
          "без свободного слота сохранение не берёт занятый, а говорит игроку");

    // Прошлый мир при запуске не открылся — новый мир не молча: игрок
    // слышит это в главном меню.
    const usize boot = m.find("bootNotice_ = last.state == save::SlotState::OtherVersion");
    check(boot != std::string::npos && m.find("Save_LastOtherVersion", boot) != std::string::npos &&
              m.find("ui->notify(cfg::T(bootNotice_)") != std::string::npos,
          "запуск: прошлый мир не открылся — игрок слышит это в главном меню");

    // ---- 7. Интерфейс помечает и не открывает ----
    const std::string ui = readSource("app/src/main/cpp/src/ui/ui_system_menu.cpp");
    check(ui.find("World_Damaged") != std::string::npos &&
              ui.find("World_OtherVersion") != std::string::npos &&
              ui.find("tellUnopenable(") != std::string::npos,
          "списки миров и сохранений помечают неоткрывающийся мир и говорят почему");

    for (u32 p = 0; p < save::SaveSlotManager::NUM_PROFILES; ++p)
        for (u32 q = 0; q < save::SaveSlotManager::NUM_SLOTS; ++q)
            mgr.slots().slot(p, q).removeFiles();
}

// ------------------------------------------------------------
void testContinueLastWorldAndFilePicker() {
    group("запуск: прошлый мир продолжается, файл выбирается системой");

    items::items();
    world::blocks();

    // ---- 1. Решение «продолжать или начинать заново» ----
    {
        save::SaveManager mgr;
        mgr.init("build/hostcheck");
        const save::SaveSlot slot = mgr.slots().slot(2, 0);
        slot.removeFiles();

        u64 seed = 123;
        check(!save::continueWorld(mgr.slots(), -1, -1, seed),
              "без прошлого мира продолжать нечего");
        check(seed == 0, "и зерно при этом не выдумывается");

        check(!save::continueWorld(mgr.slots(), 0, 5, seed),
              "слот за границами — не мир");
        check(!save::continueWorld(mgr.slots(), 9, 0, seed),
              "профиль за границами — тоже");
        check(!save::continueWorld(mgr.slots(), 2, 0, seed),
              "и пустой слот не продолжают");

        // Кладём настоящий мир.
        constexpr u64 MINE = 0x600DBEEFull;
        world::ChunkManager wd(MINE, 2);
        world::DayCycle day;
        save::WorldDeltaStore deltas;
        ecs::Registry reg;
        const ecs::Entity player = reg.create();
        reg.add(player, ecs::Transform{});
        reg.add(player, items::Wallet{});
        npc::NpcSpawner spawner;
        hazards::TreasureKeeper treasures;
        check(mgr.save(slot, wd, reg, player, deltas, MINE, 42, day,
                       spawner, treasures, "Прошлый") == save::SaveStatus::Ok,
              "прошлый мир сохранён");

        check(save::continueWorld(mgr.slots(), 2, 0, seed),
              "теперь продолжать есть что");
        check(seed == MINE, "и зерно взято из его метаданных");

        // Манифест без части — это не мир: открывать нечего.
        const std::vector<std::string> files = save::catalogFiles(slot.path());
        if (files.size() > 1) std::remove((slot.path() + "/" + files.back()).c_str());
        check(files.size() > 1 && !save::continueWorld(mgr.slots(), 2, 0, seed),
              "манифест без части миром не считается");

        slot.removeFiles();
    }

    // ---- 2. Слот прошлого мира переживает перезапуск ----
    //
    // Он живёт в настройках: приложение на Android закрывают, не
    // выходя из него, и «в памяти до выхода» означало бы «никогда».
    {
        const std::string path = "build/hostcheck/continue_test.cfg";
        std::remove(path.c_str());

        config::Settings a{};
        a.lastProfile = 1;
        a.lastSlot    = 2;
        check(a.save(path), "настройки записаны");

        config::Settings b{};
        check(b.load(path), "и прочитаны обратно");
        check(b.lastProfile == 1 && b.lastSlot == 2,
              "слот прошлого мира пережил запись и чтение");

        // Половина пары — это не слот: профиль без слота означал бы
        // загрузку из слота минус один.
        config::Settings c{};
        c.lastProfile = 1;
        c.lastSlot    = -1;
        c.clamp();
        check(c.lastProfile == -1 && c.lastSlot == -1,
              "полупустая пара обнуляется целиком");

        config::Settings d{};
        d.lastProfile = 7;
        d.lastSlot    = 0;
        d.clamp();
        check(d.lastProfile == -1, "и профиль за границами — тоже");

        std::remove(path.c_str());
    }

    // ---- 3. Выбор файла: ответ забирается ОДИН раз ----
    {
        // Настоящего диалога на хосте нет, и позвать его нечем:
        // активности не существует. Проверяем то, что от него не
        // зависит, — правила забора ответа.
        check(!sys::openWorldPicker(nullptr), "без активности диалог не открыть");
        check(sys::takePickedFile().empty(), "и забирать нечего");
        check(!sys::pickerPending(), "и ничего не ждём");
    }

    // ---- 4. Java и нативная сторона связаны по имени ----
    //
    // Имя функции JNI собирается из пакета и класса. Переименуй
    // класс в Java — и метод не свяжется: игра упадёт при первом же
    // выборе файла, и только на устройстве. Обёртка — в игре (класс
    // активности её), движок имён классов Java не знает.
    {
        const std::string java =
            readSource("app/src/main/java/com/dpsmpx/galdhold/MainActivity.java");
        const std::string cpp = readSource("app/src/main/cpp/src/main.cpp");
        const std::string engine =
            readSource("app/src/main/cpp/src/platform/android/android_file_picker.cpp");
        check(!engine.empty() && engine.find("Java_") == std::string::npos,
              "в движке нет обёрток JNI с именем класса приложения");
        const std::string manifest =
            readSource("app/src/main/AndroidManifest.xml");
        check(!java.empty(), "класс активности на месте");
        check(!cpp.empty(), "нативная сторона на месте");
        check(!manifest.empty(), "манифест прочитан");
        if (java.empty() || cpp.empty() || manifest.empty()) return;

        // package com.dpsmpx.galdhold;  ->  com_dpsmpx_galdhold
        const usize pk = java.find("package ");
        check(pk != std::string::npos, "пакет объявлен");
        if (pk == std::string::npos) return;
        std::string pkg = java.substr(pk + 8, java.find(';', pk) - pk - 8);
        std::string flat;
        for (char ch : pkg) flat += (ch == '.') ? '_' : ch;

        // class MainActivity
        const usize cl = java.find("public class ");
        check(cl != std::string::npos, "класс объявлен");
        if (cl == std::string::npos) return;
        const usize clEnd = java.find_first_of(" \n", cl + 13);
        const std::string cls = java.substr(cl + 13, clEnd - cl - 13);

        // native void имя(
        const usize nv = java.find("native void ");
        check(nv != std::string::npos, "нативный метод объявлен");
        if (nv == std::string::npos) return;
        const std::string method =
            java.substr(nv + 12, java.find('(', nv) - nv - 12);

        const std::string want = "Java_" + flat + "_" + cls + "_" + method;
        char m[220];
        std::snprintf(m, sizeof(m), "ожидаемое имя JNI: %s", want.c_str());
        check(true, m);
        check(cpp.find(want) != std::string::npos &&
              cpp.find("sys::onFilePicked(") != std::string::npos,
              "нативная функция названа ровно так, как ждёт Java, и отдаёт путь движку");
        // Ответ без запроса этого запуска не берётся (SAVE-014): ни
        // платформой, ни игрой.
        {
            const std::string picker =
                readSource("app/src/main/cpp/src/platform/android/android_file_picker.cpp");
            const std::string mainSrc = readSource("app/src/main/cpp/src/main.cpp");
            const usize on = picker.find("void onFilePicked(const char* path) {");
            check(on != std::string::npos &&
                      picker.find("if (!gPending) {", on) < picker.find("gPickedPath = path;", on),
                  "ответ выбора файла без запроса этого процесса отбрасывается");
            check(mainSrc.find("if (!importInto.requested) {") != std::string::npos &&
                      mainSrc.find("importInto = { p, s, true };") != std::string::npos,
                  "игра кладёт выбранный файл, только если сама его просила");
        }

        // И манифест обязан объявлять ЭТОТ класс, иначе система
        // запустит голую NativeActivity, в которой метода нет.
        check(manifest.find("android:hasCode=\"true\"") != std::string::npos,
              "манифест разрешает Java-код");
        check(manifest.find("\"." + cls + "\"") != std::string::npos,
              "и объявляет нашу активность, а не голую NativeActivity");

        // Библиотека должна остаться названной: её грузит
        // NativeActivity по этому имени.
        check(manifest.find("android.app.lib_name") != std::string::npos,
              "и по-прежнему называет нативную библиотеку");
    }

    // ---- 5. Перебор по кругу остался только запасным путём ----
    {
        const std::string src = readSource("app/src/main/cpp/src/main.cpp");
        check(!src.empty(), "main.cpp прочитан");
        if (src.empty()) return;
        const usize picker = src.find("services_.openFilePicker()");
        const usize folder = src.find("importFromFolder");
        check(picker != std::string::npos, "системный выбор файла вызывается");
        check(folder != std::string::npos, "запасной путь на месте");
        check(picker < folder,
              "и системный диалог пробуется ПЕРВЫМ, а перебор — только после");
    }
}

// ------------------------------------------------------------
// Сейв записан и прочитан обратно ФАЙЛОМ.
//
// Проверки выше гоняли тело сейва через ByteWriter/ByteReader и
// ничего не знали про заголовок файла. А сломан был именно он:
// писатель складывал поля и писал 48 байт, загрузчик верил
// комментарию «44 байта фиксированные» и читал 44. Контрольная сумма
// лежит в последних четырёх байтах — до загрузчика она не доезжала и
// оставалась нулём, а тело он начинал читать на четыре байта раньше
// начала. Любая загрузка кончалась «CRC mismatch (expected=0)», и ни
// одна проверка этого не видела, потому что ни одна не открывала
// файл.
// ------------------------------------------------------------
void testSaveFileRoundTrip() {
    group("save: файл записан и прочитан обратно");

    check(save::SAVE_HEADER_SIZE == 48,
          "размер заголовка посчитан из полей, а не записан числом");

    items::items();
    world::blocks();

    // init() создаёт подкаталог saves внутри переданного; сам
    // переданный каталог обязан существовать — во время проверки это
    // рабочий каталог сборки.
    save::SaveManager mgr;
    mgr.init("build/hostcheck");
    const save::SaveSlot slot = mgr.slots().slot(0, 0);
    slot.removeFiles();

    constexpr u64 SEED = 0xC0FFEEULL;
    world::ChunkManager world(SEED, 2);
    world::DayCycle day;
    save::WorldDeltaStore deltas;

    ecs::Registry reg;
    const ecs::Entity player = reg.create();
    ecs::Transform tf;
    tf.position = { 12.5f, 40.f, -7.25f };
    reg.add(player, tf);
    items::Wallet wal;
    wal.gold = 4321;
    reg.add(player, wal);

    npc::NpcSpawner spawner;
    hazards::TreasureKeeper treasures;
    const save::SaveStatus ws = mgr.save(slot, world, reg, player, deltas,
                                         SEED, 777, day, spawner, treasures);
    if (ws != save::SaveStatus::Ok)
        std::printf("    (статус записи: %d, путь: %s)\n",
                    (int)ws, slot.path().c_str());
    check(ws == save::SaveStatus::Ok, "сейв записан");

    // Каталог: манифест и части, и каждая часть — файл сохранения
    // движка: заголовок полного размера и тело.
    const std::vector<std::string> files = save::catalogFiles(slot.path());
    check(files.size() >= 3, "каталог появился: манифест, мир и участник");
    bool whole = files.size() >= 3;
    for (usize i = 1; i < files.size(); ++i) {
        std::FILE* f = std::fopen((slot.path() + "/" + files[i]).c_str(), "rb");
        long sz = 0;
        if (f) { std::fseek(f, 0, SEEK_END); sz = std::ftell(f); std::fclose(f); }
        whole = whole && sz > (long)save::SAVE_HEADER_SIZE;
    }
    check(whole, "в каждой части есть заголовок и тело");

    // И прочитан обратно тем же менеджером.
    ecs::Registry reg2;
    const ecs::Entity player2 = reg2.create();
    reg2.add(player2, ecs::Transform{});
    reg2.add(player2, items::Wallet{});
    world::ChunkManager world2(SEED, 2);
    save::WorldDeltaStore deltas2;
    u64 outSeed = 0; u32 outPlay = 0;
    world::DayCycle day2;

    npc::NpcSpawner spawner2;
    hazards::TreasureKeeper treasures2;
    const save::SaveStatus rs = mgr.load(slot, world2, reg2, player2, deltas2,
                                         &outSeed, &outPlay, &day2, spawner2,
                                         treasures2);
    check(rs == save::SaveStatus::Ok, "сейв прочитан обратно");
    check(outSeed == SEED, "зерно мира дошло целым");
    check(outPlay == 777, "наигранное время дошло целым");
    if (auto* w2 = reg2.get<items::Wallet>(player2))
        check(w2->gold == 4321, "кошелёк дошёл целым");
    if (auto* t2 = reg2.get<ecs::Transform>(player2))
        check(std::fabs(t2->position.x - 12.5f) < 0.001f,
              "положение игрока дошло целым");

    slot.removeFiles();
}



// ------------------------------------------------------------
// Сохранение и загрузка состояния игрока.
//
// До сих пор проверялся только байтовый поток — что u32 читается тем
// же u32. А теряются данные не там: когда в структуру добавили поле,
// а в запись или в чтение его внести забыли, либо когда порядок
// записи и чтения разошёлся. Такой дефект тихо стирает прогресс
// игрока, и заметен он только через сутки игры.
//
// Проверяем свойство: что записали — то и прочли, включая края
// (полный инвентарь, максимальные значения, зачарования).
// ------------------------------------------------------------
void testSaveRoundTrip() {
    group("save: состояние игрока туда-обратно");

    items::items();   // таблица предметов нужна для maxStack

    ecs::Registry reg;
    const ecs::Entity player = reg.create();

    items::Inventory inv;
    inv.activeHotbar = 3;
    // Заполняем ВСЕ слоты: так ловится и потеря последнего, и сдвиг
    // на единицу, и обрыв на границе категорий.
    for (u32 i = 0; i < items::INV_TOTAL_SLOTS; ++i) {
        inv.slots[i].itemId = (u16)(1 + i);
        inv.slots[i].count  = (u16)(1 + (i % 7));
        inv.slots[i].enchant.id    = (combat::EnchantmentId)(i % 4);
        inv.slots[i].enchant.level = (u8)(1 + (i % 3));
    }
    reg.add(player, inv);

    items::Wallet wal;
    wal.gold = 0xFFFFFFFFFFULL;      // заведомо больше 32 бит
    reg.add(player, wal);

    combat::EquippedWeapon eq;
    eq.weaponId = 4321;
    eq.enchant.id = (combat::EnchantmentId)2;
    eq.enchant.level = 3;
    reg.add(player, eq);

    save::ByteWriter w;
    save::serializeInventory(w, reg, player);

    // Читаем в чистый реестр — как при загрузке сохранения.
    ecs::Registry reg2;
    const ecs::Entity player2 = reg2.create();
    reg2.add(player2, items::Inventory{});
    reg2.add(player2, items::Wallet{});
    reg2.add(player2, combat::EquippedWeapon{});

    save::ByteReader r(w.data());
    check(save::deserializeInventory(r, reg2, player2), "инвентарь читается");
    check(r.ok(), "чтение инвентаря без ошибок");
    check(r.remaining() == 0, "прочитано ровно столько, сколько записано");

    auto* inv2 = reg2.get<items::Inventory>(player2);
    check(inv2 != nullptr, "инвентарь на месте");
    if (inv2) {
        check(inv2->activeHotbar == 3, "выбранный слот пояса сохранился");
        bool allSame = true;
        for (u32 i = 0; i < items::INV_TOTAL_SLOTS; ++i) {
            const auto& a = inv.slots[i];
            const auto& b = inv2->slots[i];
            if (a.itemId != b.itemId || a.count != b.count ||
                a.enchant.id != b.enchant.id || a.enchant.level != b.enchant.level)
                allSame = false;
        }
        check(allSame, "все 43 слота совпадают до последнего поля");
    }

    auto* wal2 = reg2.get<items::Wallet>(player2);
    check(wal2 && wal2->gold == 0xFFFFFFFFFFULL, "золото не теряет старшие биты");

    auto* eq2 = reg2.get<combat::EquippedWeapon>(player2);
    check(eq2 && eq2->weaponId == 4321 &&
          eq2->enchant.id == (combat::EnchantmentId)2 &&
          eq2->enchant.level == 3, "оружие с зачарованием сохранилось");

    // Обрезанный сейв не должен ни падать, ни делать вид, что всё цело.
    {
        ecs::Registry reg3;
        const ecs::Entity p3 = reg3.create();
        reg3.add(p3, items::Inventory{});
        save::ByteReader cut(w.data().data(), w.data().size() / 3);
        const bool ok = save::deserializeInventory(cut, reg3, p3);
        check(!ok || !cut.ok(), "обрезанный сейв распознаётся как повреждённый");
    }
}

// ------------------------------------------------------------
// Изменения мира игроком: то, что отличает его мир от сгенерированного.
// Потерять их — значит стереть всё, что он построил.
// ------------------------------------------------------------
void testWorldDeltaRoundTrip() {
    group("save: правки мира туда-обратно");

    save::WorldDeltaStore store;
    // Несколько чанков, включая отрицательные координаты, и правки
    // на границах чанка.
    const i32 coords[][3] = {
        { 0, 64, 0 }, { 31, 70, 31 }, { 32, 12, 32 },
        { -1, 5, -1 }, { -32, 100, -33 }, { 1000, 1, -1000 },
    };
    u16 id = 3;
    for (const auto& c : coords) store.recordBlock(c[0], c[1], c[2], id++);

    const usize modsBefore = store.totalMods();
    const usize chunksBefore = store.chunkCount();
    check(modsBefore == 6, "записаны все правки");

    save::ByteWriter w;
    store.write(w);

    save::WorldDeltaStore loaded;
    save::ByteReader r(w.data());
    check(loaded.read(r), "правки мира читаются");
    check(r.ok() && r.remaining() == 0, "прочитано ровно столько, сколько записано");
    check(loaded.totalMods() == modsBefore, "число правок совпадает");
    check(loaded.chunkCount() == chunksBefore, "число затронутых чанков совпадает");

    // Повторная правка той же клетки должна заменять, а не копиться:
    // иначе сейв растёт без предела у игрока, который что-то строит.
    save::WorldDeltaStore rep;
    for (int i = 0; i < 50; ++i) rep.recordBlock(5, 5, 5, (u16)(i + 1));
    check(rep.totalMods() == 1, "повторная правка клетки не копится");

    // Мусор вместо сейва не должен ни падать, ни притворяться успехом.
    {
        const u8 junk[] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
        save::WorldDeltaStore bad;
        save::ByteReader br(junk, sizeof(junk));
        const bool ok = bad.read(br);
        check(!ok || !br.ok(), "мусор вместо правок распознаётся");
    }

    // Правка, вернувшая клетку к сгенерированному, — уже не правка.
    save::WorldDeltaStore back;
    back.recordBlock(7, 60, 7, world::AIR, world::STONE);
    back.recordBlock(7, 60, 7, world::DIRT, world::AIR);
    check(back.totalMods() == 1, "первая правка помнит исходный блок");
    back.recordBlock(7, 60, 7, world::STONE, world::DIRT);
    check(back.totalMods() == 0 && back.chunkCount() == 0,
          "клетка вернулась к исходной — в сейве её больше нет");
    back.recordBlock(7, 60, 7, world::STONE, world::STONE);
    check(back.totalMods() == 0, "тот же блок поверх себя — не правка");
}

// ------------------------------------------------------------
// В сейве только то, что изменил игрок.
//
// Посещённый, но не тронутый чанк целиком выводится из зерна, и
// сохранять его незачем. Правка живёт в хранилище, а не в
// загруженном чанке: чанк можно выгрузить и построить заново — она
// вернётся вместе с ним. А загрузка сейва не строит ради правок
// дальние чанки: они получат их, когда до них дойдёт игрок.
// ------------------------------------------------------------
void testWorldDeltaOnlyChanges() {
    group("save: в сейве только правки игрока");

    world::blocks();
    jobs::gJobs.start(2);

    auto waitReady = [](world::ChunkManager& w, const glm::vec3& at) {
        for (int i = 0; i < 900 * SLOW_BUILD; ++i) {
            w.update(at);
            if (w.isReadyAt((i32)at.x, (i32)at.z) && w.pendingJobs() == 0) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        check(false, "чанк так и не построился");
        return false;
    };

    constexpr u64 SEED = 0xD17A5ull;
    const glm::vec3 home{ 8.5f, 80.f, 8.5f };
    world::ChunkManager wd(SEED, 2);
    save::WorldDeltaStore deltas;
    deltas.attach(wd);
    if (!waitReady(wd, home)) { jobs::gJobs.stop(); return; }

    check(deltas.totalMods() == 0 && deltas.chunkCount() == 0,
          "обход мира ничего не пишет в сейв");

    // Верхний непустой блок колонки.
    const i32 x = 8, z = 8;
    i32 y = world::CHUNK_SIZE_Y - 1;
    while (y > 0 && wd.getVoxel(x, y, z) == world::AIR) --y;
    const u16 orig = wd.getVoxel(x, y, z);
    const u16 other = orig == world::STONE ? world::DIRT : world::STONE;

    wd.setVoxel(x, y, z, orig);
    check(deltas.totalMods() == 0, "поставить на место тот же блок — не правка");
    wd.setVoxel(x, y, z, other);
    wd.setVoxel(x, y, z, world::AIR);
    check(deltas.totalMods() == 1, "повторные правки клетки — одна запись");
    wd.setVoxel(x, y, z, orig);
    check(deltas.totalMods() == 0 && deltas.chunkCount() == 0,
          "вернул блок — и правки нет");

    wd.setVoxel(x, y, z, other);
    wd.removeChunks({ world::ChunkCoord{ 0, 0 } });
    check(wd.findChunk(0, 0) == nullptr, "чанк с правкой выгружен");
    if (!waitReady(wd, home)) { jobs::gJobs.stop(); return; }
    check(wd.getVoxel(x, y, z) == other, "правка вернулась вместе с чанком");
    check(deltas.totalMods() == 1, "и не раздвоилась");

    // Сейв со «старой» правкой, совпавшей с генерацией, и с правкой
    // в чанке за тысячи блоков.
    const i32 y2 = y - 3;
    deltas.recordBlock(x + 1, y2, z, wd.getVoxel(x + 1, y2, z));
    deltas.recordBlock(5000, 10, 5000, world::STONE);
    check(deltas.totalMods() == 3, "в сейве три правки");

    save::ByteWriter w;
    deltas.write(w);
    save::WorldDeltaStore loaded;
    save::ByteReader r(w.data());
    check(loaded.read(r), "правки прочитаны");

    world::ChunkManager wd2(SEED, 2);
    loaded.attach(wd2);
    if (!waitReady(wd2, home)) { jobs::gJobs.stop(); return; }
    check(wd2.getVoxel(x, y, z) == other, "после загрузки правка на месте");
    check(wd2.findChunk(5000 >> 5, 5000 >> 5) == nullptr,
          "дальний чанк ради правки не строится");
    check(loaded.totalMods() == 2,
          "правка, совпавшая с генерацией, отброшена при постройке чанка");

    // Хранилище умерло раньше мира: мир живёт дальше без него.
    {
        save::WorldDeltaStore brief;
        brief.attach(wd2);
    }
    wd2.setVoxel(x, y, z, orig);
    wd2.removeChunks({ world::ChunkCoord{ 0, 0 } });
    if (!waitReady(wd2, home)) { jobs::gJobs.stop(); return; }
    check(wd2.getVoxel(x, y, z) == orig,
          "мир без хранилища строит чанки чистыми и не падает");

    jobs::gJobs.stop();
}


// ------------------------------------------------------------
// Сохранение в паузе смерти (аудит AA-готовности, SAVE-006): цена смерти
// берётся в миг гибели, возвращение — через DEATH_DELAY. Запись в этом
// окне несла здоровье не выше нуля, и загрузка убивала героя второй раз:
// первый узелок сгорал, с остатка снималась ещё половина. Теперь запись
// несёт «пал, цена взята» (player::DeathCount::fallen), и загрузка — то
// самое возвращение (Player::clearDeathState → respawn). Здоровье ≤ 0
// без метки — смерть, которую ещё не сочли (урон в такте, гибель в
// следующем, запись между ними): её цена берётся после загрузки один раз.
// ------------------------------------------------------------
void testSaveDuringDeathPause() {
    group("сохранение в паузе смерти: загрузка не убивает второй раз (SAVE-006)");
    world::blocks();
    items::items();
    jobs::gJobs.start(2);
    world::ChunkManager wd(0xB0D1Eull, 1);
    constexpr f32 DT = 1.f / 60.f;

    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.5f, 80.f, 0.5f));
    const ecs::Entity me = pl.entity();
    const glm::vec3 home{ 20.5f, 80.f, 20.5f };
    if (!reg.get<ecs::Respawn>(me)) reg.add(me, ecs::Respawn{});
    reg.get<ecs::Respawn>(me)->point = home;
    reg.get<ecs::Respawn>(me)->set = true;
    auto* hp = reg.get<ecs::Health>(me);
    auto* wal = pl.wallet();
    check(hp && wal, "у героя есть здоровье и кошелёк");
    if (!hp || !wal) { jobs::gJobs.stop(); return; }
    wal->receive(200);

    auto bundles = [](ecs::Registry& r) {
        u32 n = 0;
        u64 gold = 0;
        auto& pool = r.pool<items::ItemPickup>();
        for (usize i = 0; i < pool.size(); ++i)
            if (const auto* p = pool.get(pool.entityAt((u32)i)); p && p->deathOf != 0) {
                ++n;
                gold += p->currencyAmount;
            }
        return std::pair<u32, u64>{ n, gold };
    };
    auto deathsOf = [](ecs::Registry& r, ecs::Entity e) {
        const auto* dc = r.get<player::DeathCount>(e);
        return dc ? dc->value : 0u;
    };
    auto xpOf = [](ecs::Registry& r, ecs::Entity e) {
        const auto* p = r.get<progression::Progression>(e);
        return p ? p->xp : 0ull;
    };

    // Гибель: цена взята, возвращение ждёт.
    hp->current = 0.f;
    pl.update(wd, player::PlayerInput{}, DT, 0.f, 0.f);
    check(pl.dead && pl.justDied, "герой пал, возвращение ждёт");
    const u64 gold0 = wal->gold, xp0 = xpOf(reg, me);
    const u32 deaths0 = deathsOf(reg, me);
    const auto [n0, inBundle0] = bundles(reg);
    check(n0 == 1 && inBundle0 > 0 && deaths0 == 1, "узелок с половиной золота лежит, смерть сочтена");

    // Запись в паузе смерти — и загрузка в свежий процесс.
    save::ByteWriter wPick, wPlayer;
    save::serializePickups(wPick, reg);
    save::serializePlayer(wPlayer, reg, me);
    ecs::Registry reg2;
    player::Player p2;
    p2.init(reg2, glm::vec3(0.5f, 80.f, 0.5f));
    const ecs::Entity me2 = p2.entity();
    save::ByteReader rPick(wPick.data()), rPlayer(wPlayer.data());
    check(save::deserializePickups(rPick, reg2) && save::deserializePlayer(rPlayer, reg2, me2),
          "сохранение из паузы смерти читается");
    if (auto* tf = reg2.get<ecs::Transform>(me2)) p2.controller.setPosition(tf->position);
    p2.clearDeathState(wd);   // как doLoad
    // Сущность — сразу у точки возвращения, до первого обновления тела:
    // запись сразу после загрузки не унесёт места гибели.
    if (const auto* tf2 = reg2.get<ecs::Transform>(me2))
        check(glm::length(glm::vec2(tf2->position.x - home.x, tf2->position.z - home.z)) < 1.5f,
              "сущность вернувшегося — у точки возвращения сразу, до первого такта");
    bool diedAgain = false;
    for (int i = 0; i < 60 * 4; ++i) {
        p2.update(wd, player::PlayerInput{}, DT, 0.f, 0.f);
        diedAgain = diedAgain || p2.justDied;
    }
    const auto* hp2 = reg2.get<ecs::Health>(me2);
    const auto [n1, inBundle1] = bundles(reg2);
    char m[220];
    std::snprintf(m, sizeof(m), "после загрузки: золото %llu → %llu, опыт %llu → %llu, смертей %u → %u, "
                  "узелков %u → %u (в них %llu → %llu)",
                  (unsigned long long)gold0, (unsigned long long)(p2.wallet() ? p2.wallet()->gold : 0),
                  (unsigned long long)xp0, (unsigned long long)xpOf(reg2, me2), deaths0, deathsOf(reg2, me2),
                  n0, n1, (unsigned long long)inBundle0, (unsigned long long)inBundle1);
    check(!diedAgain && p2.wallet() && p2.wallet()->gold == gold0 && xpOf(reg2, me2) == xp0 &&
              deathsOf(reg2, me2) == deaths0 && n1 == n0 && inBundle1 == inBundle0,
          m);
    const glm::vec3 at = p2.controller.state().position;
    check(hp2 && hp2->current == hp2->max && glm::length(glm::vec2(at.x - home.x, at.z - home.z)) < 1.5f,
          "загруженный — вернувшийся: у точки возвращения, полосы полны");
    const auto* dc2 = reg2.get<player::DeathCount>(me2);
    check(dc2 && !dc2->fallen && !p2.dead, "метка «пал» снята возвращением");

    // Урон пришёл, гибель ещё не сочтена — запись между тактами. Цены
    // ещё не брали: загрузка берёт её один раз, а не дарит возвращение.
    {
        ecs::Registry reg3;
        player::Player p3;
        p3.init(reg3, glm::vec3(0.5f, 80.f, 0.5f));
        const ecs::Entity me3 = p3.entity();
        auto* hp3 = reg3.get<ecs::Health>(me3);
        if (p3.wallet()) p3.wallet()->receive(200);
        if (hp3) hp3->current = 0.f;
        save::ByteWriter w3;
        save::serializePlayer(w3, reg3, me3);
        ecs::Registry reg4;
        player::Player p4;
        p4.init(reg4, glm::vec3(0.5f, 80.f, 0.5f));
        const ecs::Entity me4 = p4.entity();
        save::ByteReader r3(w3.data());
        check(save::deserializePlayer(r3, reg4, me4), "запись «урон есть, гибели нет» читается");
        p4.clearDeathState(wd);
        u32 died = 0;
        for (int i = 0; i < 60 * 4; ++i) {
            p4.update(wd, player::PlayerInput{}, DT, 0.f, 0.f);
            died += p4.justDied ? 1u : 0u;
        }
        const auto [n4, inBundle4] = bundles(reg4);
        check(died == 1 && deathsOf(reg4, me4) == 1 && n4 == 1 && inBundle4 == 100 &&
                  p4.wallet() && p4.wallet()->gold == 100,
              "не сочтённая до записи смерть после загрузки стоит своё — один раз");
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Сохранение игрока: прогресс, навыки, квесты, репутация.
//
// Отдельно — инвариант формата: сколько записей объявлено, столько и
// должно быть записано. Оба места, где число бралось из размера
// списка, а цикл под ним умел пропускать записи, разъезжали поток:
// читатель верит числу и уходит вычитывать чужие данные. Это не
// «часть сейва потерялась», это сейв, испорченный целиком начиная с
// середины.
// ------------------------------------------------------------
void testPlayerSaveRoundTrip() {
    group("save: прогресс игрока туда-обратно");

    items::items();
    ecs::Registry reg;
    const ecs::Entity player = reg.create();

    reg.add(player, ecs::Transform{ glm::vec3(12.5f, 70.25f, -33.75f) });
    reg.add(player, ecs::Health{ 42.f, 155.f, 1.5f, 0.f });
    reg.add(player, ecs::Mana{ 7.f, 99.f, 2.5f });
    reg.add(player, ecs::Stamina{ 33.f, 120.f, 9.f });
    // Девятый уровень даёт шестнадцать очков: двенадцать вложены,
    // четыре свободны. Числа согласованы — иначе загрузка поправила
    // бы свободные очки по уровню и вложенному.
    reg.add(player, ecs::Attributes{ 5, 3, 2, 2 });

    progression::Progression prog;
    prog.xp = 123456;
    prog.level = 9;
    prog.availableAttrPoints = 4;
    reg.add(player, prog);

    progression::SkillTree tree;
    for (u16 i = 0; i < progression::SKILL_NODE_COUNT; ++i)
        tree.ranks[i] = (u8)(i % 3);
    reg.add(player, tree);

    factions::Reputation rep;
    for (u8 i = 0; i < (u8)factions::FactionId::Count; ++i)
        rep.values[i] = 100 - (i32)i * 37;
    reg.add(player, rep);

    combat::EquippedWeapon eq;
    eq.weaponId = 77;
    eq.enchant.id = (combat::EnchantmentId)1;
    eq.enchant.level = 2;
    reg.add(player, eq);

    reg.add(player, combat::Combatant{});
    reg.add(player, combat::ResonanceState{});

    // Журнал квестов: один живой квест и одна запись истории.
    quests::QuestLog qlog;
    const ecs::Entity questEnt = reg.create();
    quests::Quest q{};
    q.id = 555;
    q.progress = 3;
    q.rewards.xp = 900;
    q.rewards.gold = 250;
    q.textSource = quests::QuestTextSource::Story;
    q.storyChapter = 2;
    reg.add(questEnt, q);
    qlog.activeQuests.push_back(questEnt);
    quests::Quest done{};
    done.id = 111;
    done.state = quests::QuestState::TurnedIn;
    done.tmpl.type = quests::QuestType::Collect;
    done.tmpl.targetBlockId = world::WOOD;
    done.tmpl.requiredCount = 4;
    qlog.addHistory(done);
    reg.add(player, qlog);

    save::ByteWriter w;
    save::serializePlayer(w, reg, player);

    ecs::Registry reg2;
    const ecs::Entity p2 = reg2.create();
    save::ByteReader r(w.data());
    check(save::deserializePlayer(r, reg2, p2), "сохранение игрока читается");
    check(r.ok(), "чтение без ошибок");
    check(r.remaining() == 0, "прочитано ровно столько, сколько записано");

    auto* h2 = reg2.get<ecs::Health>(p2);
    check(h2 && h2->current == 42.f && h2->max == 155.f, "здоровье сохранилось");

    auto* a2 = reg2.get<ecs::Attributes>(p2);
    check(a2 && a2->strength == 5 && a2->agility == 3 &&
          a2->intelligence == 2 && a2->endurance == 2, "атрибуты сохранились");

    auto* pr2 = reg2.get<progression::Progression>(p2);
    check(pr2 && pr2->xp == 123456 && pr2->level == 9 &&
          pr2->availableAttrPoints == 4, "уровень и опыт сохранились");

    auto* t2 = reg2.get<progression::SkillTree>(p2);
    bool ranksSame = t2 != nullptr;
    if (t2) {
        for (u16 i = 0; i < progression::SKILL_NODE_COUNT; ++i)
            if (t2->ranks[i] != (u8)(i % 3)) ranksSame = false;
    }
    check(ranksSame, "ранги навыков сохранились до последнего узла (очки — от уровня, не из файла)");

    auto* rp2 = reg2.get<factions::Reputation>(p2);
    bool repSame = rp2 != nullptr;
    if (rp2)
        for (u8 i = 0; i < (u8)factions::FactionId::Count; ++i)
            if (rp2->values[i] != 100 - (i32)i * 37) repSame = false;
    check(repSame, "репутация по всем фракциям сохранилась");

    auto* ql2 = reg2.get<quests::QuestLog>(p2);
    check(ql2 && ql2->activeQuests.size() == 1, "активный квест сохранился");
    check(ql2 && ql2->history.size() == 1, "история квестов сохранилась");
    if (ql2 && !ql2->activeQuests.empty()) {
        auto* q2 = reg2.get<quests::Quest>(ql2->activeQuests[0]);
        check(q2 && q2->id == 555 && q2->progress == 3,
              "прогресс квеста сохранился");
    }

    // --- Инвариант формата ---
    // В журнале остался дескриптор квеста, у которого компонента уже
    // нет: так бывает после сдачи квеста. Запись о нём пропускается —
    // и если число записей взято из размера списка, поток разъедется.
    {
        auto* ql = reg.get<quests::QuestLog>(player);
        check(ql != nullptr, "журнал квестов на месте");
        if (ql) {
            ql->activeQuests.push_back(reg.create());   // сущность без Quest
            ql->activeQuests.push_back(reg.create());

            save::ByteWriter w2;
            save::serializePlayer(w2, reg, player);

            ecs::Registry reg3;
            const ecs::Entity p3 = reg3.create();
            save::ByteReader r2(w2.data());
            const bool okRead = save::deserializePlayer(r2, reg3, p3);
            check(okRead && r2.ok(),
                  "пропущенная запись квеста не ломает чтение");
            check(r2.remaining() == 0,
                  "поток не разъезжается: прочитано ровно записанное");

            auto* rep3 = reg3.get<factions::Reputation>(p3);
            bool repOk = rep3 != nullptr;
            if (rep3)
                for (u8 i = 0; i < (u8)factions::FactionId::Count; ++i)
                    if (rep3->values[i] != 100 - (i32)i * 37) repOk = false;
            check(repOk, "репутация после пропущенного квеста не испорчена");
        }
    }
}

void testSaveKeepsPointsHonest() {
    group("атрибуты: свободные очки выводятся из уровня при загрузке");

    items::items();
    ecs::Registry reg;
    const ecs::Entity player = reg.create();
    reg.add(player, ecs::Attributes{ 2, 1, 0, 1 });   // вложено четыре
    progression::Progression prog;
    prog.level = 5;                                   // всего восемь
    prog.availableAttrPoints = 40;                    // испорчено
    reg.add(player, prog);

    save::ByteWriter w;
    save::serializePlayer(w, reg, player);
    ecs::Registry reg2;
    const ecs::Entity p2 = reg2.create();
    save::ByteReader r(w.data());
    check(save::deserializePlayer(r, reg2, p2), "прочитано");
    const auto* pr = reg2.get<progression::Progression>(p2);
    check(pr && pr->availableAttrPoints == 4,
          "свободных ровно столько, сколько уровень дал сверх вложенного");
}
