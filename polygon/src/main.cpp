/**
 * @file main.cpp
 * @brief Полигон движка: точка входа.
 *
 * Полигон — второй потребитель движка (DECISIONS Р5): программа,
 * собранная только из движка и своих файлов. Если движку понадобится
 * символ Galdhold, полигон не соберётся.
 *
 *   polygon --auto [--no-gpu] [--phone] [--shots КАТАЛОГ] [--assets КАТАЛОГ]… [--data КАТАЛОГ]
 *       автоматический режим: сценарии с проверками, кадры — на
 *       поверхности без экрана (lavapipe в CI) со слоем проверки;
 *       показанный кадр разбирается в числа (frame_numbers.h), а с
 *       --shots ещё и ложится в КАТАЛОГ снимками PNG;
 *       --no-gpu — без поверхности, только логика; --phone — путь
 *       телефона: касания, а после проверок полигон отдаётся человеку,
 *       и проверяется, что ему досталось. Код выхода: 0 — всё прошло,
 *       1 — провал проверки, 3 — ошибки слоя проверки Vulkan.
 *
 *   polygon --gpubench [--size W H] [--iters N] [--cloud C] [--rain R]
 *                      [--sun Y] [--sky-only] [--assets КАТАЛОГ]
 *       цена полноэкранного прохода шейдерами неба и вокселей движка
 *       (gpubench.cpp).
 *
 *   polygon --bench [подстрока] [--assets КАТАЛОГ]
 *       замеры горячих участков кадра движка (bench.cpp).
 *
 *   polygon --soak [--minutes N] [--profile walk|sprint|teleport|idle]
 *                  [--speed K] [--workers N] [--assets КАТАЛОГ]
 *       длинная сессия движка с двумя участниками (soak.cpp).
 *
 *   polygon --measure [--assets КАТАЛОГ]…
 *       замер кадра движка (measure.h): развёртка проходов на холмах на
 *       трёх уровнях графики, ночью и под тучами; цена сглаживания,
 *       теней и разрешения поверх Medium; динамическое разрешение;
 *       частота кадров при каждой её настройке. Таблицы — в журнал
 *       (stderr); в окне SDL3, а без него — на поверхности без экрана.
 *
 *   polygon [--world plaza|course|hills] [--seed N] [--touch] [--assets КАТАЛОГ]…
 *       интерактивный режим, окно SDL3: WASD — идти, стрелки —
 *       смотреть, пробел — прыжок, Shift — бег, Z — убрать блок,
 *       C — поставить, E — другой участник, F — сохранить, Q —
 *       загрузить, P — галерея, Esc — выход; мышь — нажатия галереи.
 *       --touch — управление касаниями, как на телефоне: стик и
 *       взгляд мышью, столбец кнопок.
 *
 * На телефоне — APK полигона (polygon/android, android_main.cpp):
 * проверки автоматического режима при запуске, затем интерактивный
 * режим с касаниями; замер — кнопкой MEASURE.
 */
#include "app.h"
#include "bench.h"
#include "build_stamp.h"
#include "measure.h"
#include "palette.h"
#include "scenarios.h"
#include "core/crashlog.h"
#include "core/log.h"
#include "data/toml.h"
#include "platform/dir_assets.h"
#include "platform/headless/headless_runner.h"
#include "vk/vk_context.h"
#if !defined(VOXEL_NO_SDL)
#include "platform/sdl/sdl_platform.h"
#endif
#include <sys/stat.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct Args {
    bool auto_ = false;
    bool noGpu = false;
    bool bench = false;
    bool soak  = false;
    bool measure = false;
    bool touch = false;
    bool phone = false;
    /// Ключи замера и сессии — им самим (bench.h).
    std::vector<std::string> rest;
    std::vector<std::string> assets;
    std::string data = "build/polygon-data";
    /// Куда класть снимки кадров проверок (--shots).
    std::string shots;
    polygon::WorldKind world = polygon::WorldKind::Course;
    u64 seed = 1;
};

bool parse(int argc, char** argv, Args& a) {
    for (int i = 1; i < argc; ++i) {
        const std::string s = argv[i];
        auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : nullptr; };
        if (s == "--auto") a.auto_ = true;
        else if (s == "--no-gpu") a.noGpu = true;
        else if (s == "--measure") a.measure = true;
        else if (s == "--touch") a.touch = true;
        else if (s == "--phone") a.phone = true;
        else if (s == "--bench" && i == 1) a.bench = true;
        else if (s == "--soak" && i == 1)  a.soak = true;
        else if (s == "--assets") { const char* v = next(); if (!v) return false; a.assets.push_back(v); }
        else if (s == "--data")   { const char* v = next(); if (!v) return false; a.data = v; }
        else if (s == "--shots")  { const char* v = next(); if (!v) return false; a.shots = v; }
        else if (s == "--seed")   { const char* v = next(); if (!v) return false; a.seed = std::strtoull(v, nullptr, 10); }
        else if (s == "--world") {
            const char* v = next();
            if (!v) return false;
            a.world = polygon::worldByName(v);
            if (a.world == polygon::WorldKind::Count) {
                std::fprintf(stderr, "polygon: нет мира «%s»: plaza, course или hills\n", v);
                return false;
            }
        } else if (a.bench || a.soak) {
            a.rest.push_back(s);
        } else {
            std::fprintf(stderr, "polygon: непонятный ключ %s\n", s.c_str());
            return false;
        }
    }
    if (a.assets.empty()) a.assets = { "build/polygon/assets" };
    return true;
}

bool loadContent(const platform::Assets& assets) {
    data::Errors err;
    polygon::loadPalette(assets, err);
    return err.report("полигон");
}

#if defined(VOXEL_NO_SDL)
/// Замер на поверхности без экрана: для машины без окна (и для
/// проверки самого замера на lavapipe). С SDL3 замер идёт в окне.
int runMeasureHeadless(const Args& a) {
    ::mkdir(a.data.c_str(), 0755);
    platform::HeadlessPlatform platform(a.assets, a.data, 1280, 720);
    crash::init("Polygon", a.data.c_str(), polygon::buildStamp());
    crash::setEnabled(true);   // таблицы замера — и в файл журнала
    LOGI("полигон: сборка %s", polygon::buildStamp());
    if (!loadContent(platform.assets)) return 1;

    polygon::Options o;
    o.dataDir = a.data;
    o.viewDistance = 4;
    polygon::PolygonApp app(platform.host(), o);
    polygon::MeasureScript script;
    app.setScript(&script);
    // Кадров — сколько понадобится: развёртка меряет время, а не кадры.
    platform::runHeadless(platform, app, 1u << 22);
    std::printf("\nполигон: %s\n", script.summary().c_str());
    return script.measured() == polygon::MeasureScript::TABLE_COUNT ? 0 : 1;
}
#endif

int runAuto(const Args& a) {
    ::mkdir(a.data.c_str(), 0755);
    const i32 w = a.noGpu ? 0 : 960, h = a.noGpu ? 0 : 540;
    platform::HeadlessPlatform platform(a.assets, a.data, w, h);
    crash::init("Polygon", a.data.c_str(), polygon::buildStamp());
    // Путь телефона — и с журналом, как на телефоне: файл, в который
    // пишутся проверки и из которого берётся текст для буфера обмена.
    if (a.phone) crash::setEnabled(true);
    LOGI("полигон: сборка %s", polygon::buildStamp());
    if (!loadContent(platform.assets)) return 1;

    polygon::Options o;
    o.fixedStep = true;
    o.dataDir = a.data;
    o.viewDistance = 3;
    // Путь телефона (android_main.cpp): касания, и после проверок
    // полигон не закрывается, а отдаётся человеку.
    o.touchControls = a.phone;
    o.quitAfterScript = !a.phone;
    o.frameCapture = true;
    o.shotsDir = a.shots;
    if (!a.shots.empty()) ::mkdir(a.shots.c_str(), 0755);
    polygon::PolygonApp app(platform.host(), o);
    polygon::AutoScript script;
    script.setJournal(a.phone);
    app.setScript(&script);
    bool handedOver = false;
    if (a.phone)
        app.onScriptDone = [&](polygon::PolygonApp& p) {
            if (handedOver) return;
            handedOver = true;
            script.afterOnPhone(p);
            p.quit();
        };
    const u32 frames = platform::runHeadless(platform, app, polygon::AutoScript::MAX_FRAMES);

    const polygon::AutoResult& r = script.result();
    const u32 errors = vk::validationErrorCount();
    if (a.phone && !handedOver) {
        std::printf("\nполигон: путь телефона не дошёл до передачи человеку\n");
        return 1;
    }
    std::printf("\nполигон: %u из %u проверок пройдено, пропущено %u, кадров %u, "
                "ошибок слоя проверки %u\n",
                r.checks - r.failed, r.checks, r.skipped, frames, errors);
    if (r.failed) return 1;
    if (errors) return 3;
    return 0;
}

} // namespace

namespace polygon { int runGpuBench(int argc, char** argv); }

int main(int argc, char** argv) {
    // Замер полноэкранного прохода — свой разбор ключей (gpubench.cpp).
    if (argc > 1 && std::strcmp(argv[1], "--gpubench") == 0)
        return polygon::runGpuBench(argc - 1, argv + 1);
    Args a;
    if (!parse(argc, argv, a)) return 2;
    if (a.auto_) return runAuto(a);
#if defined(VOXEL_NO_SDL)
    if (a.measure) return runMeasureHeadless(a);
#endif
    if (a.bench || a.soak) {
        const platform::DirAssets assets(a.assets);
        if (!loadContent(assets)) return 1;
        if (a.bench) return polygon::runBench(a.rest.empty() ? nullptr : a.rest[0].c_str());
        std::vector<char*> av{ argv[0] };
        for (std::string& r : a.rest) av.push_back(r.data());
        return polygon::runSoak((int)av.size(), av.data());
    }

#if defined(VOXEL_NO_SDL)
    std::fprintf(stderr, "polygon: собран без SDL3 — только --auto\n");
    return 2;
#else
    platform::SdlPlatform platform(a.assets);
    if (!platform.init("Engine polygon", 1280, 720, "", "EnginePolygon")) return 1;
    const std::string data = platform.services.dataDir();
    crash::init("Polygon", data.c_str(), polygon::buildStamp());
    // Журнал полигона ведётся всегда: кнопка LOG и замер отдают его в
    // буфер обмена.
    crash::setEnabled(true);
    LOGI("полигон: сборка %s", polygon::buildStamp());
    if (!loadContent(platform.assets)) return 1;

    polygon::Options o;
    o.world = a.world;
    o.seed = a.seed;
    o.dataDir = data;
    o.touchControls = a.touch;
    polygon::PolygonApp app(platform.host(), o);
    polygon::MeasureScript measure;
    if (a.measure) app.setScript(&measure);
    else           app.startSound(false);
    app.followCamera(0);
    platform::runSdl(platform, app);
    if (a.measure) {
        std::printf("\nполигон: %s\n", measure.summary().c_str());
        return measure.measured() == polygon::MeasureScript::TABLE_COUNT ? 0 : 1;
    }
    return 0;
#endif
}
