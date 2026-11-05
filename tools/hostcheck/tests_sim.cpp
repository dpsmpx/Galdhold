// ============================================================
// tools/hostcheck/tests_sim.cpp — проверки Galdhold,
// симуляция и сборка: такт, команды, участники, контент, журнал.
//
// Общее — tests_common.h, порядок запуска — tests_main.cpp.
// ============================================================
#include "tests_common.h"

// ------------------------------------------------------------
// Мир освещён по одной модели
// ------------------------------------------------------------
//
// Террейн, трава и существа стоят в одном кадре друг на друге. Пока
// каждый считал свет по-своему, это было видно: у травы рассеянный
// свет брался от самого цвета неба, у террейна — от приглушённого к
// белому; солнце у существ было вдвое сильнее, чем у земли под ними;
// туман на закате красил горизонт под травой не так, как над ней.
//
// Общего заголовка у этих шейдеров нет — glslc собирает каждый файл
// сам по себе, и заводить механизм включений ради трёх чисел дороже,
// чем сверять их здесь. Числа продублированы намеренно, а этот тест —
// то, что не даёт им разойтись снова.
/// Сборка APK не имеет права врать о том, что в ней лежит.
///
/// Случай, ради которого проверка написана. Шейдеры в APK — это
/// app/src/main/assets/shaders/*.spv, файлы генерируемые и не в git.
/// Клали их туда три разные руки: build.sh, tools/vkcheck/run.sh и
/// замер полноэкранного прохода (тогда tools/gpubench/run.sh, теперь
/// polygon/run.sh --gpubench). Прогон A/B картинки собрал шейдеры из
/// git stash — то есть СТАРЫЕ, — а следом ./gradlew assemble упаковал
/// их в APK вместе с новым нативным кодом. Сборка уехала на устройство,
/// замер послушно повторил прежние числа, и единственным следом в
/// журнале был размер SPIR-V.
void testApkCarriesTheShadersItWasBuiltFrom() {
    group("сборка: APK несёт свои собственные шейдеры");

    // Комментарии выкидываются сразу: закомментированная строка —
    // это ровно то, чего проверка искать не должна. Мутация
    // «// dependsOn compileShaders» её и пережила, пока сверялся
    // сырой текст.
    auto code = [](const char* path) {
        std::string g;
        for (const std::string& line : splitLines(readSource(path))) {
            const std::string t = trimmed(line);
            if (t.rfind("//", 0) == 0) continue;
            g += line + "\n";
        }
        return g;
    };
    // Правило — в общем скрипте; APK игры и APK полигона его применяют.
    const std::string sh = code("gradle/compile-shaders.gradle");
    const std::string app = code("app/build.gradle");
    const std::string poly = code("polygon/android/build.gradle");
    if (sh.empty() || app.empty()) { check(true, "скрипты сборки не найдены, проверка пропущена"); return; }
    const usize NONE = std::string::npos;
    const char* APPLY = "apply from: rootProject.file('gradle/compile-shaders.gradle')";
    check(app.find(APPLY) != NONE && poly.find(APPLY) != NONE,
          "оба APK — игры и полигона — собирают шейдеры одним скриптом");

    // ---- 1. Шейдеры компилирует сама сборка ----
    check(sh.find("tasks.register('compileShaders')") != NONE,
          "в сборке есть задача компиляции шейдеров");
    check(sh.find("'glslc'") != NONE && sh.find("'-O'") != NONE,
          "она зовёт glslc с оптимизацией");
    check(sh.find("app/src/main/cpp/shaders") != NONE,
          "и берёт исходники шейдеров, а не готовые .spv");

    // ---- 2. Она отрабатывает ДО упаковки ----
    check(sh.find("merge.*Assets") != NONE || sh.find("mergeAssets") != NONE,
          "задача привязана к слиянию ассетов");
    check(sh.find("dependsOn compileShaders") != NONE,
          "и упаковка от неё зависит");

    // ---- 3. Ассеты берутся ТОЛЬКО из каталога сборки ----
    //
    // Это и есть замок. Пока assets.srcDirs указывает на рабочее дерево,
    // в APK попадает то, что там оставил кто угодно.
    // Кроме него законны исходники файлов контента (у игры
    // src/main/data, у полигона polygon/data) и уведомления сторонних
    // лицензий (app/src/main/legal, общие для обоих APK): их не собирают
    // и туда не пишет ни один инструмент (проверка ниже).
    check(app.find("assets.srcDirs  = [shaderAssetsDir, 'src/main/data', 'src/main/legal']") != NONE ||
          app.find("assets.srcDirs = [shaderAssetsDir, 'src/main/data', 'src/main/legal']") != NONE,
          "assets.srcDirs — каталог сборки шейдеров, исходники контента и уведомления лицензий, и только они");
    check(poly.find("assets.srcDirs = [shaderAssetsDir, '../data', '../../app/src/main/legal']") != NONE,
          "у APK полигона — каталог сборки шейдеров, данные полигона и уведомления лицензий");
    const usize as = app.find("assets.srcDirs");
    if (as != NONE) {
        const std::string line = app.substr(as, app.find('\n', as) - as);
        check(line.find("src/main/assets") == NONE,
              "и НЕ на src/main/assets — туда пишут инструменты");
    }

    // ---- 4. Каталог пересобирается начисто ----
    check(sh.find("delete(shaderAssetsDir)") != NONE,
          "каталог чистится: чужой .spv не переживает сборку");

    // ---- 5. Инструменты в поставку не пишут ----
    //
    // Прямая причина случившегося. Инструмент вправе собирать шейдеры
    // игры — но только себе, в свой каталог сборки.
    struct Tool { const char* name; std::string text; };
    const Tool tools[] = {
        { "tools/vkcheck/run.sh",  readSource("tools/vkcheck/run.sh")  },
        { "polygon/run.sh",        readSource("polygon/run.sh") },
        { "tools/hostcheck/run.sh", readSource("tools/hostcheck/run.sh") },
        { "tools/hostcheck/hostcheck.sh", readSource("tools/hostcheck/hostcheck.sh") },
    };
    bool clean = true;
    for (const auto& t : tools) {
        if (t.text.empty()) continue;
        for (const std::string& line : splitLines(t.text)) {
            const std::string l = trimmed(line);
            if (l.empty() || l[0] == '#') continue;       // в пояснениях путь назвать можно
            if (l.find("app/src/main/assets") == NONE) continue;
            // Писать туда нельзя ни glslc, ни mkdir, ни cp.
            std::printf("       %s пишет в поставку: %s\n", t.name, l.c_str());
            clean = false;
        }
    }
    check(clean, "ни один инструмент не пишет в app/src/main/assets");

    // Исходники контента инструменты только читают: сборка для
    // компьютера копирует их ИЗ src/main/data к себе, и никак иначе.
    bool dataClean = true;
    for (const char* path : { "tools/desktop/run.sh", "tools/vkcheck/run.sh",
                              "tools/hostcheck/run.sh", "tools/hostcheck/hostcheck.sh",
                              "polygon/run.sh" }) {
        for (const std::string& line : splitLines(readSource(path))) {
            const std::string l = trimmed(line);
            if (l.empty() || l[0] == '#' || l.find("src/main/data") == NONE) continue;
            // Разрешено: читать (cp ИЗ каталога, --assets каталога
            // игре без окна).
            const usize at = l.find("src/main/data");
            const bool readsOnly = l.rfind("cp ", 0) == 0 || l.find("--assets ") != NONE;
            const usize dst = l.rfind(' ');
            if (!readsOnly || (l.rfind("cp ", 0) == 0 && dst != NONE && dst < at)) {
                std::printf("       %s трогает исходники контента: %s\n", path, l.c_str());
                dataClean = false;
            }
        }
    }
    check(dataClean, "исходники контента инструменты только читают");
}

/// Отпечаток сборки в журнале обязан относиться к ЭТОЙ сборке.
///
/// Раньше `git rev-parse` стоял в CMakeLists на этапе конфигурации.
/// CMake настраивается однажды и переиспользуется, поэтому метка
/// застревала: свежая сборка подписывалась давнишним коммитом. Именно
/// по такой метке пришлось разбираться, какая сборка на устройстве.
void testBuildStampIsNotStale() {
    group("сборка: отпечаток в журнале относится к этой сборке");

    const std::string cm = readSource("app/src/main/cpp/CMakeLists.txt");
    if (cm.empty()) { check(true, "CMakeLists не найден, проверка пропущена"); return; }
    const usize NONE = std::string::npos;

    // На этапе конфигурации git больше не зовётся.
    bool configureTime = false;
    const std::string body = stripComments(cm);
    const usize ep = body.find("execute_process");
    if (ep != NONE && body.find("git rev-parse", ep) != NONE &&
        body.find("git rev-parse", ep) < body.find(')', ep) + 400)
        configureTime = true;
    check(!configureTime, "git rev-parse не вызывается при настройке CMake");

    check(cm.find("add_custom_target(voxel_build_sha ALL") != NONE,
          "метка пишется отдельной целью на каждую сборку");
    check(cm.find("cmake/build_sha.cmake") != NONE,
          "её считает cmake/build_sha.cmake");
    check(cm.find("add_dependencies(native-lib voxel_build_sha)") != NONE,
          "и библиотека от этой цели зависит");

    const std::string sh = readSource("app/src/main/cpp/cmake/build_sha.cmake");
    if (sh.empty()) { check(false, "cmake/build_sha.cmake не найден"); return; }
    check(sh.find("git rev-parse --short HEAD") != NONE,
          "скрипт берёт текущий коммит");
    // APK, собранный поверх незакоммиченных правок, — это НЕ тот
    // коммит. Подписывать его чистым SHA значит врать ровно там, где
    // отпечаток и нужен.
    check(sh.find("git status --porcelain") != NONE &&
          sh.find("грязный") != NONE,
          "и помечает сборку с незакоммиченными правками грязной");
    check(sh.find("NOT OLD STREQUAL TEXT") != NONE,
          "файл переписывается только при изменении — иначе пересборка каждый раз");
    // Версия ГГГГ.ММ.ДД.N (CLAUDE.md, «Версия игры») — от коммита, как
    // и метка: считается тем же проходом, а не при настройке CMake.
    check(sh.find("version.cmake") != NONE && sh.find("VOXEL_BUILD_VERSION") != NONE,
          "тем же проходом пишется версия игры (cmake/version.cmake)");

    const std::string mc = readSource("app/src/main/cpp/src/main.cpp");
    if (!mc.empty()) {
        check(mc.find("build_sha.h") != NONE, "main.cpp включает сгенерированный заголовок");
        check(mc.find("LOGI(\" сборка: %s\", VOXEL_BUILD_SHA)") != NONE,
              "и печатает отпечаток в журнал");
        check(mc.find("ui->gameVersion = BUILD_VERSION") != NONE &&
              mc.find("LOGI(\" версия: %s\", BUILD_VERSION)") != NONE,
              "версию видно на главном экране и в журнале");
        // Журнал по умолчанию выключен: строка «сборка» до файла не
        // доходит, и отчёт о падении игрока без коммита в нём самом
        // не к чему приложить. Каждый вход игры отдаёт его crash::init.
        usize inits = 0, stamped = 0;
        for (usize at = mc.find("crash::init(\"Galdhold\""); at != NONE;
             at = mc.find("crash::init(\"Galdhold\"", at + 1)) {
            ++inits;
            const usize end = mc.find(';', at);
            if (mc.substr(at, end - at).find("BUILD_STAMP") != NONE) ++stamped;
        }
        check(inits >= 4 && stamped == inits,
              "каждый вход игры (Android, компьютер, без окна, без Vulkan) отдаёт коммит отчёту о падении");
    }

    // Сборка для компьютера — и Windows для игроков — тем же скриптом:
    // без цели отпечатка программа Windows не знала своего коммита (Н3).
    const std::string dk = readSource("tools/desktop/CMakeLists.txt");
    check(dk.find("add_custom_target(galdhold_build_sha ALL") != NONE &&
              dk.find("cmake/build_sha.cmake") != NONE &&
              dk.find("add_dependencies(galdhold galdhold_build_sha)") != NONE,
          "сборка для компьютера пишет отпечаток на каждую сборку");
    // Ресурс версии программы Windows — тоже на каждую сборку: при
    // настройке он подписал бы свежую программу давнишней версией.
    check(dk.find("-DRC_IN=") != NONE && dk.find("version.rc.in") != NONE &&
              dk.find("configure_file(\"${PROJ}/tools/windows/version.rc.in\"") == NONE,
          "ресурс версии Windows пишется на каждую сборку, а не при настройке");
    const std::string cr = readSource("app/src/main/cpp/src/core/crashlog.cpp");
    usize reports = 0;
    for (usize at = cr.find("ПАДЕНИЕ"); at != NONE; at = cr.find("ПАДЕНИЕ", at + 1)) {
        if (cr.substr(at, 300).find("сборка: %s") != NONE) ++reports;
    }
    check(reports == 2, "отчёт о падении — и на Windows, и на POSIX — называет сборку");
}

/// Сборка APK идёт с -ffast-math. Без -fno-finite-math-only компилятор
/// вправе выбросить все проверки на NaN и бесконечность — а на них
/// стоят спасение игрока с нечисловым положением, прокрутка, снаряды,
/// настройки из файла и гидросеть. Хост собирает без -ffast-math и
/// увидеть это может только по флагам.
void testReleaseKeepsNanChecks() {
    group("сборка: NaN и бесконечность в release");
    const std::string cm = readSource("app/src/main/cpp/CMakeLists.txt");
    if (cm.empty()) { check(true, "CMakeLists не найден, проверка пропущена"); return; }
    // Отладочный тип — тот APK, что ставится на телефон (ветка apk-build):
    // он тоже с -O2 и -ffast-math, и правило для него то же.
    for (const char* type : { "set(CMAKE_CXX_FLAGS_RELEASE", "set(CMAKE_CXX_FLAGS_DEBUG" }) {
        const usize at = cm.find(type);
        check(at != std::string::npos, type);
        if (at == std::string::npos) return;
        const std::string line = cm.substr(at, cm.find('\n', at) - at);
        const usize fm = line.find("-ffast-math");
        const usize keep = line.find("-fno-finite-math-only");
        check(keep != std::string::npos && (fm == std::string::npos || keep > fm),
              "после -ffast-math NaN и бесконечность снова что-то значат");
        check(line.find("-O2") != std::string::npos,
              "код для телефона собирается с -O2: с -O0 замеры мерят компилятор");
        // Один мир на всех платформах (DECISIONS Р2): слияние a*b+c в
        // FMA на ARM64 меняло мир телефона.
        const usize fc = line.find("-ffp-contract=off");
        check(fc != std::string::npos && (fm == std::string::npos || fc > fm),
              "без слияния FMA после -ffast-math: мир телефона тот же, что на компьютере");
    }
    const std::string desk = readSource("tools/desktop/CMakeLists.txt");
    const usize dr = desk.find("set(CMAKE_CXX_FLAGS_RELEASE");
    check(dr != std::string::npos &&
          desk.substr(dr, desk.find('\n', dr) - dr).find("-ffp-contract=off") != std::string::npos,
          "компьютерная сборка (Windows) — тоже без слияния FMA");
    // Компоновка с -ffast-math подключает crtfastmath: сброс денормалов
    // в ноль, которого у телефона нет.
    check(desk.find("add_link_options(\"-fno-fast-math\")") != std::string::npos,
          "компьютерная сборка — без crtfastmath: денормалы как на телефоне");
}

// ------------------------------------------------------------
// Сводка кадров считает по настоящим часам
// ------------------------------------------------------------
//
// Здесь стояло statTimer += dt, а dt в диагностической сборке был
// прибит к 1/60. Числитель и знаменатель росли на один и тот же кадр,
// и «кадров в секунду» выходило тождественно 60.0 при любой настоящей
// частоте. В журнале с устройства стояло ровно «60.0/с», пока игра
// шла за девяносто. Диагностической сборки больше нет, но dt
// по-прежнему обрезается сверху, и сводка по нему врала бы там, где
// кадры идут хуже всего.
void testFrameRateIsMeasuredByWallClock() {
    group("сводка: частота кадров считается по часам");

    const std::string m = readSource("app/src/main/cpp/src/main.cpp");
    if (m.empty()) { check(true, "исходник не найден, проверка пропущена"); return; }
    const std::string src = stripComments(m);
    const usize NONE = std::string::npos;

    check(src.find("statTimer += dt") == NONE,
          "окно сводки не набирается из шага симуляции");

    const usize f = src.find("const f32 fps =");
    check(f != NONE, "частота кадров считается");
    if (f != NONE) {
        const std::string line = src.substr(f, src.find(';', f) - f);
        check(line.find("dt") == NONE, "и не делится на шаг симуляции");
        check(line.find("statSec") != NONE, "а делится на измеренные секунды");
    }
    check(src.find("std::chrono::duration<f32>(now - statWall)") != NONE,
          "секунды берутся у steady_clock");

    // Ожидание GPU и запись команд — разные беды, и лечатся они
    // противоположным. Отрезок, накрывавший и запись, и отправку с
    // показом, в журнале с устройства показывал 10.5 мс при 1884
    // индексах и повторял время GPU кадр в кадр: процессор стоял и
    // ждал GPU, а по числу это выглядело как «не успеваем записывать».
    // Отрезки кадра — в общем сборщике замеров (core/debug_metrics.h).
    check(src.find("dbg::SubmitMs") != NONE,
          "отправка и показ меряются отдельно от записи команд");
    const usize rec = src.find("dm.add(dbg::RecordMs");
    check(rec != NONE, "запись команд меряется");
    if (rec != NONE) {
        const std::string line = src.substr(rec, src.find(';', rec) - rec);
        check(line.find("tD") == NONE,
              "и её отрезок не дотягивается до конца кадра");
    }
}

// ------------------------------------------------------------
// Сводка журнала говорит то, что меряет (журнал Redmi Note 13)
// ------------------------------------------------------------
//
// Журнал с Redmi Note 13 (5 октября 2026) прочитался неверно в трёх
// местах: у каждого прохода GPU стояло «0.00» — метки по проходам
// выключены, и нуль был отсутствием замера; «снаряды 1049» в меню
// были дождём; после возвращения окна — «FPS=0» и «1.1/с»: первое окно
// делило кадры на время в фоне. И одного числа там не было: логика
// росла до 5 мс на такт, а чья это доля — журнал не говорил.
void testLogSummaryReadsTrue() {
    group("сводка журнала: нет замера — не ноль, снаряды с разбивкой, такт по системам");

    const std::string m = readSource("app/src/main/cpp/src/main.cpp");
    if (m.empty()) { check(true, "исходник не найден, проверка пропущена"); return; }
    const std::string src = stripComments(m);
    const usize NONE = std::string::npos;
    // Метод класса движка — до закрывающей скобки с его отступом.
    auto method = [&](const char* sig) -> std::string {
        const usize at = src.find(sig);
        if (at == NONE) return {};
        const usize end = src.find("\n    }\n", at);
        return src.substr(at, end == NONE ? NONE : end - at);
    };

    const std::string sum = method("void onMetricsWindow(");
    check(!sum.empty(), "сводка журнала найдена");

    // Проходы: время — только при метках по проходам.
    check(sum.find("vk.passTiming() && vk.gpuTimingAvailable()") != NONE &&
          sum.find("время по проходам не меряется") != NONE,
          "без меток по проходам строка проходов так и говорит, а не печатает нули");
    const usize timed = sum.find("\"%s %.2f/%u  \"");
    const usize bare  = sum.find("\"%s %u  \"");
    check(timed != NONE && bare != NONE,
          "проход — «время/команды» с метками и одни команды без них");

    // Снаряды: поток свечения целиком и сколько в нём осадков и осколков.
    check(sum.find("из них осадки %u, осколки %u") != NONE &&
          sum.find("entityLayer_.precipInstances()") != NONE &&
          sum.find("entityLayer_.particleInstances()") != NONE,
          "в снарядах видно, сколько из них осадки и осколки");

    // Такт по системам: те же замеры, что во вкладке Gameplay окна отладки.
    for (const char* id : { "dbg::SimTickMs", "dbg::SimPlayerMs", "dbg::SimMobsMs",
                            "dbg::SimNpcsMs", "dbg::SimHazardsMs", "dbg::SimItemsMs",
                            "dbg::SimCombatMs", "dbg::SimProgressMs", "dbg::SimWorldMs" }) {
        const usize first = sum.find(id);
        check(first != NONE && sum.find(id, first + 1) != NONE,
              (std::string("такт в сводке: ") + id + " и копится, и печатается").c_str());
    }
    check(sum.find("такт (мс): весь") != NONE &&
          sum.find("statAcc_[dbg::SimTickMs].stat(1.0).count > 0") != NONE,
          "строка такта — только когда такты были");
    check(sum.find("tk.count == up.count") != NONE &&
          sum.find("в окне есть кадры без тактов") != NONE,
          "логика вне тактов — только когда каждый кадр окна дошёл до тактов, иначе прочерк");

    // После фона счёт кадров начинается заново.
    const std::string run = method("void updateRunning() {");
    check(run.find("if (want) restartFrameStats();") != NONE,
          "цикл кадров пошёл — счёт кадров заново");
    const std::string rs = method("void restartFrameStats() {");
    check(rs.find("fpsTime = now") != NONE && rs.find("frameCount = 0") != NONE &&
          rs.find("statWall = now") != NONE &&
          rs.find("lastPresented = vk.framesPresented()") != NONE &&
          rs.find("statWindows_ = 0") != NONE && rs.find("jobSampleAt_ = -1.0") != NONE,
          "FPS и сводка не делят кадры на время в фоне");
    // Две несущие строки: без fill в сводку вернутся окна до фона, без
    // snapshotNow окно сборщика закроется в первом же кадре — и сводка
    // поделит кадры на миллисекунды (тысячи кадров в секунду).
    check(rs.find("statAcc_.fill(") != NONE && rs.find("snapshotNow(") != NONE,
          "после фона накопленное сбрасывается и окно сборщика начинается заново");
}

// ------------------------------------------------------------
// Окно отладки: страницы из снимка (debug/debug_report).
//
// Экран только рисует строки; что в них — решается здесь, и здесь же
// проверяется: неизвестное — N/A, а не ноль; цвет — по одной таблице
// порогов; вкладка «Журнал» фильтрует, прячет по «Clear view», не
// трогая самого журнала, и не тащит пользователя вниз против воли.
// ------------------------------------------------------------
void testDebugReport() {
    group("окно отладки: страницы, пороги, журнал (debug_report)");
    char m[200];

    // ---- Пороги: переходы normal → warning → critical ----
    const dbg::Thresholds& t = dbg::thresholds();
    check(dbg::classify(16.f, t.frameMs) == dbg::Level::Normal, "кадр 16 мс — норма");
    check(dbg::classify(25.f, t.frameMs) == dbg::Level::Warning, "кадр 25 мс — предупреждение");
    check(dbg::classify(40.f, t.frameMs) == dbg::Level::Critical, "кадр 40 мс — тревога");
    check(dbg::classify(60.f, t.fps) == dbg::Level::Normal &&
          dbg::classify(45.f, t.fps) == dbg::Level::Warning &&
          dbg::classify(20.f, t.fps) == dbg::Level::Critical,
          "кадры в секунду: плохо, когда мало");
    check(dbg::classify(NAN, t.frameMs) == dbg::Level::Normal, "не число не окрашивается");

    // ---- Давление на память ----
    {
        platform::MemoryInfo mi;
        check(dbg::memoryPressure(mi) == dbg::Level::Normal, "память неизвестна — норма, не тревога");
        mi.totalBytes = 8ll << 30; mi.availBytes = 3ll << 30; mi.thresholdBytes = 512ll << 20;
        check(dbg::memoryPressure(mi) == dbg::Level::Normal, "3 ГБ из 8 при пороге 512 МБ — норма");
        mi.availBytes = 700ll << 20;
        check(dbg::memoryPressure(mi) == dbg::Level::Warning, "меньше полутора порогов — предупреждение");
        mi.availBytes = 400ll << 20;
        check(dbg::memoryPressure(mi) == dbg::Level::Critical, "ниже порога системы — тревога");
        mi.availBytes = 3ll << 30; mi.lowMemory = 1;
        check(dbg::memoryPressure(mi) == dbg::Level::Critical, "Android сказал lowMemory — тревога");
        platform::MemoryInfo pc;
        pc.totalBytes = 16ll << 30; pc.availBytes = 1ll << 30;
        check(dbg::memoryPressure(pc) == dbg::Level::Warning, "без порога: 1 ГБ из 16 — предупреждение по доле");
    }

    // ---- Форматирование: неизвестное — N/A ----
    check(dbg::fmtBytes(-1) == "N/A" && dbg::fmtPct(-1.f) == "N/A" && dbg::fmtMs(-1.f) == "N/A",
          "отрицательное — N/A");
    check(dbg::fmtBytes(182ll << 20) == "182 MB", "байты: 182 MB");
    check(dbg::fmtBytes((7ll << 30) + (512ll << 20)) == "7.50 GB", "байты: 7.50 GB");
    check(dbg::fmtMs(16.42f) == "16.4 ms", "миллисекунды: 16.4 ms");
    {
        dbg::Stat none;
        check(dbg::fmtStream(none, true) == "N/A", "поток без значений — N/A, не 0");
        check(dbg::fmtEvent(none, 10.0, " ms") == "N/A", "событие, которого не было, — N/A");
        dbg::Accum a;
        a.add(2.4f, 9.3);
        a.resetWindow();   // событие было в прошлом окне
        const dbg::Stat old = a.stat(1.0);
        const std::string ev = dbg::fmtEvent(old, 10.0, " ms");
        std::snprintf(m, sizeof(m), "событие прошлого окна помнит последнее: «%s»", ev.c_str());
        check(ev.find("last 2.40 ms") != std::string::npos && ev.find("0.7 s ago") != std::string::npos, m);
    }

    // ---- Страницы: пустой снимок — ни одного нуля вместо неизвестного ----
    {
        dbg::Snapshot snap;
        platform::SystemSampler::Sample sys;
        dbg::GameState g;
        const dbg::Inputs in{ snap, sys, g, 5.0 };
        const dbg::Page p = dbg::buildPage(dbg::Tab::Overview, in);
        check(p.sections.size() >= 4, "обзор: кадр, GPU, процессор, память, мир");
        bool frameNa = false, gpuNa = false, memNa = false, utilNa = false;
        for (const dbg::Section& s : p.sections)
            for (const dbg::Row& r : s.rows) {
                if (r.label == "CPU frame") frameNa = r.value == "N/A";
                if (r.label == "GPU frame") gpuNa = r.value.rfind("N/A", 0) == 0;
                if (r.label == "Available") memNa = r.value == "N/A";
                if (r.label == "GPU utilization") utilNa = r.value == "N/A";
            }
        check(frameNa && gpuNa && memNa, "без замеров кадр, GPU и память — N/A");
        check(utilNa, "загрузка GPU — всегда N/A: достоверно её не узнать");
        const std::vector<dbg::Row> h = dbg::buildHeader(in);
        check(h.size() >= 8, "шапка: сборка, устройство, API, FPS, кадр, память");
        for (dbg::Tab tab : { dbg::Tab::Rendering, dbg::Tab::World, dbg::Tab::Gameplay, dbg::Tab::Memory })
            check(!dbg::buildPage(tab, in).sections.empty(), dbg::tabName(tab));
        check(dbg::buildPage(dbg::Tab::Logs, in).sections.empty(), "журнал — своя модель, не страница");

        // С замерами: среднее и окраска по порогу.
        dbg::Collector c;
        for (int i = 0; i < 30; ++i) c.addAt(dbg::FrameMs, 40.f, 0.1 + i * 0.01);
        c.tick(1.0);
        const dbg::Inputs in2{ c.snapshot(), sys, g, 1.0 };
        bool crit = false;
        for (const dbg::Section& s : dbg::buildPage(dbg::Tab::Overview, in2).sections)
            for (const dbg::Row& r : s.rows)
                if (r.label == "CPU frame")
                    crit = r.level == dbg::Level::Critical && r.value.find("40.0") == 0;
        check(crit, "кадр 40 мс за окно — среднее 40.0 и тревога");
    }

    // ---- Общая оценка производительности ----
    {
        // Опоры: до «хорошо» — 100, на порогах — 70 и 35, с нуля — 0.
        check(dbg::factorScore(10.f, 12.f, 16.f, 32.f, 64.f) == 100.f, "лучше опоры «хорошо» — 100");
        check(std::fabs(dbg::factorScore(16.f, 12.f, 16.f, 32.f, 64.f) - 70.f) < 0.01f,
              "на пороге предупреждения — 70");
        check(std::fabs(dbg::factorScore(32.f, 12.f, 16.f, 32.f, 64.f) - 35.f) < 0.01f,
              "на пороге тревоги — 35");
        check(dbg::factorScore(80.f, 12.f, 16.f, 32.f, 64.f) == 0.f, "за опорой нуля — 0");
        check(std::fabs(dbg::factorScore(40.f, 58.f, 50.f, 30.f, 15.f, true) - 52.5f) < 0.01f,
              "«меньше — хуже»: 40 кадров между 50 и 30 — посередине 70 и 35");
        check(dbg::factorScore(NAN, 1.f, 2.f, 3.f, 4.f) == 100.f, "не число не наказывает");

        // Ступени — по баллу, и их пять.
        check(dbg::gradeOf(90.f) == dbg::Grade::Excellent && dbg::gradeOf(89.f) == dbg::Grade::Good &&
              dbg::gradeOf(75.f) == dbg::Grade::Good && dbg::gradeOf(74.f) == dbg::Grade::Normal &&
              dbg::gradeOf(55.f) == dbg::Grade::Normal && dbg::gradeOf(54.f) == dbg::Grade::Bad &&
              dbg::gradeOf(35.f) == dbg::Grade::Bad && dbg::gradeOf(34.f) == dbg::Grade::Critical,
              "ступени: 90 / 75 / 55 / 35");
        check(std::string(dbg::gradeName(dbg::Grade::Excellent)) == "excellent" &&
              std::string(dbg::gradeName(dbg::Grade::Critical)) == "critical", "имена ступеней");

        platform::SystemSampler::Sample sys;
        dbg::GameState g;
        // Ничего не измерено — N/A, а не ноль и не «отлично».
        {
            dbg::Snapshot empty;
            const dbg::PerfScore ps = dbg::perfScore(dbg::Inputs{ empty, sys, g, 1.0 });
            check(!ps.known() && ps.factors.empty(), "без замеров оценка — N/A");
        }
        auto scoreFor = [&](f32 frameMs, f32 gpuMs, f32 fps, f32 target) {
            dbg::Collector c;
            for (int i = 0; i < 60; ++i) {
                c.addAt(dbg::FrameMs, frameMs, 0.01 + i * 0.016);
                c.addAt(dbg::GpuMs, gpuMs, 0.01 + i * 0.016);
                c.addAt(dbg::UpdateMs, 2.f, 0.01 + i * 0.016);
            }
            c.tick(1.0);
            dbg::GameState gg;
            gg.gpuTiming = true;
            gg.presentedFps = fps;
            gg.targetFps = target;
            platform::SystemSampler::Sample ss;
            ss.mem.totalBytes = 8ll << 30;
            ss.mem.availBytes = 3ll << 30;
            ss.mem.thresholdBytes = 512ll << 20;
            return dbg::perfScore(dbg::Inputs{ c.snapshot(), ss, gg, 1.0 });
        };
        const dbg::PerfScore smooth = scoreFor(15.f, 11.f, 60.f, 60.f);
        char m[160];
        std::snprintf(m, sizeof(m), "ровные 60 кадров при бюджете — «отлично» (%.0f)", (double)smooth.score);
        check(smooth.known() && smooth.grade == dbg::Grade::Excellent, m);
        check(smooth.factors.size() == 6, "учтены FPS, кадр, рывки, GPU, логика, память");
        const dbg::PerfScore heavy = scoreFor(40.f, 38.f, 25.f, 60.f);
        std::snprintf(m, sizeof(m), "25 кадров и GPU 38 мс — «критично» (%.0f)", (double)heavy.score);
        check(heavy.grade == dbg::Grade::Critical, m);
        const dbg::PerfScore mid = scoreFor(19.f, 15.f, 52.f, 60.f);
        std::snprintf(m, sizeof(m), "52 кадра, кадр 19 мс — между «нормально» и «хорошо» (%.0f)",
                      (double)mid.score);
        check(mid.grade == dbg::Grade::Good || mid.grade == dbg::Grade::Normal, m);
        check(heavy.score < mid.score && mid.score < smooth.score, "тяжелее — ниже, по порядку");
        // Логика и память в порядке, но кадров 25 при цели 60 — итог не
        // выше балла показанных кадров.
        {
            f32 fps = -1.f;
            for (const dbg::ScoreFactor& f : heavy.factors)
                if (std::string(f.name) == "FPS") fps = f.score;
            check(fps >= 0.f && heavy.score <= std::round(fps), "итог не выше балла показанных кадров");
        }

        // Цель — от игрока: 30 кадров при пределе 30 — не беда.
        const dbg::PerfScore capped = scoreFor(15.f, 11.f, 30.f, 30.f);
        check(capped.grade == dbg::Grade::Excellent, "30 кадров при пределе 30 — «отлично»");
        check(scoreFor(15.f, 11.f, 30.f, 60.f).grade >= dbg::Grade::Bad &&
              scoreFor(15.f, 11.f, 30.f, 60.f).score < capped.score,
              "те же 30 кадров при цели 60 — заметно хуже");

        // Одна беда не тонет в среднем: память на исходе держит итог
        // не выше худшего плюс 30.
        {
            dbg::Collector c;
            for (int i = 0; i < 60; ++i) c.addAt(dbg::FrameMs, 15.f, 0.01 + i * 0.016);
            c.tick(1.0);
            dbg::GameState gg;
            gg.presentedFps = 60.f;
            gg.targetFps = 60.f;
            platform::SystemSampler::Sample ss;
            ss.mem.totalBytes = 8ll << 30;
            ss.mem.availBytes = 200ll << 20;
            ss.mem.thresholdBytes = 512ll << 20;
            ss.mem.lowMemory = 1;
            const dbg::PerfScore ps = dbg::perfScore(dbg::Inputs{ c.snapshot(), ss, gg, 1.0 });
            std::snprintf(m, sizeof(m), "кадры ровные, но памяти нет — не выше «плохо» (%.0f)",
                          (double)ps.score);
            check(ps.known() && ps.grade >= dbg::Grade::Bad, m);
            check(ps.weakest >= 0 && std::string(ps.factors[(usize)ps.weakest].name) == "Memory",
                  "и худшим назван показатель памяти");
        }

        // Обзор открывается оценкой, балл и ступень — в одной строке.
        {
            dbg::Collector c;
            for (int i = 0; i < 60; ++i) c.addAt(dbg::FrameMs, 15.f, 0.01 + i * 0.016);
            c.tick(1.0);
            dbg::GameState gg;
            gg.presentedFps = 60.f;
            const dbg::Inputs in{ c.snapshot(), sys, gg, 1.0 };
            const dbg::Page p = dbg::buildPage(dbg::Tab::Overview, in);
            const dbg::PerfScore ps = dbg::perfScore(in);
            check(!p.sections.empty() && p.sections[0].title == "Performance" &&
                  !p.sections[0].rows.empty() && p.sections[0].rows[0].label == "Score",
                  "обзор начинается с общей оценки");
            const std::string want = std::to_string((int)ps.score) + " (" + dbg::gradeName(ps.grade) + ")";
            check(!p.sections.empty() && !p.sections[0].rows.empty() &&
                  p.sections[0].rows[0].value == want, "балл и ступень — те же, что даёт perfScore");
        }
    }

    // ---- Журнал: порядок, фильтр, Clear view, автопрокрутка ----
    {
        crash::LogRing ring(16);
        ring.push('I', 1.0, 0, "один", 8);
        ring.push('W', 1.1, 1, "два", 6);
        ring.push('E', 1.2, 0, "три", 6);
        dbg::LogView v;
        check(v.pull(ring), "новые строки забираются");
        check(v.visible().size() == 3 && v.visible()[0]->text == "один" &&
              v.visible()[2]->text == "три", "строки по порядку записи");
        const u64 ver = v.version();
        check(!v.pull(ring) && v.version() == ver, "без новых строк версия та же — переносы не пересобираются");
        v.setFilter(crash::LevelFilter::Error);
        check(v.visible().size() == 1 && v.visible()[0]->level == 'E', "фильтр «ошибки»");
        v.setFilter(crash::LevelFilter::All);
        v.clearView();
        check(v.visible().empty(), "Clear view прячет всё прежнее");
        check(ring.size() == 3, "но кольцо журнала не тронуто");
        ring.push('I', 2.0, 0, "четыре", 12);
        v.pull(ring);
        check(v.visible().size() == 1 && v.visible()[0]->text == "четыре", "после очистки видны только новые");

        check(v.autoscroll(), "автопрокрутка включена сначала");
        v.userScrolled(true);
        check(v.autoscroll(), "у конца прокрутка её не выключает");
        v.userScrolled(false);
        check(!v.autoscroll(), "ушёл вверх сам — автопрокрутка выключена");
        v.userScrolled(true);
        check(!v.autoscroll(), "вернулся к концу — сама не включается");
        v.jumpToLatest();
        check(v.autoscroll(), "Jump to latest включает её");

        // Хвост: больше, чем держит кольцо, — пропуск, а не повтор.
        for (int i = 0; i < 40; ++i) ring.push('D', 3.0 + i, 0, "x", 1);
        v.pull(ring);
        check(v.total() <= 16 + 4, "окно держит не больше, чем кольцо отдало");
    }
}

// ------------------------------------------------------------
// Вертикальная синхронизация доходит до цепочки показа (Р15)
//
// Прежний тумблер частоты уже был: он лежал в структуре настроек,
// сохранялся в файл, показывался в меню — и НЕ ДЕЛАЛ НИЧЕГО. Режим
// показа стоял в createSwapchain намертво (VK_PRESENT_MODE_FIFO_KHR), и
// переключение в меню меняло только строчку в settings.cfg.
//
// Это ровно тот класс поломки, который не видно ни в одном журнале:
// всё «работает», настройка сохраняется, а поведение не меняется.
// Поэтому проверяется не наличие поля, а цепочка целиком: значение по
// умолчанию, запись и чтение файла, правило цели кадра — и по
// исходнику то, что режим показа выбирается, а не зашит.
// ------------------------------------------------------------
void testVsyncSetting() {
    group("настройки: вертикальная синхронизация доходит до цепочки");

    // 1. По умолчанию синхронизация выключена: предела нет, а цель
    //    автонастройки на экранах 60–120 Гц — 60 кадров: она не снижает
    //    графику ради частоты, которой игрок не просил.
    {
        config::Settings s;
        check(!s.graphics.vsync, "по умолчанию синхронизация выключена");
        const config::FramePacing p = config::framePacing(s.graphics.vsync, 120.f);
        check(!p.vsync && p.targetFps == 60.f && p.capFps == 0,
              "экран 120 Гц без синхронизации — без предела, цель автонастройки 60");
    }

    // 2. Оба положения переживают запись и чтение.
    const std::string path = "build/hostcheck/settings_fps.cfg";
    {
        bool all = true;
        for (bool v : { false, true }) {
            config::Settings s;
            s.graphics.vsync = v;
            s.save(path);
            config::Settings back;
            back.load(path);
            if (back.graphics.vsync != v) all = false;
        }
        check(all, "оба положения синхронизации доходят целыми");
    }

    // 3. Старых ключей нет (CLAUDE.md: совместимость не нужна): прежние
    //    unlimited_fps и frame_rate ничего не значат, а файл без
    //    graphics_preset остаётся с пресетом по умолчанию.
    auto loadText = [&](const char* text, config::Settings& s) {
        std::FILE* f = std::fopen(path.c_str(), "wb");
        if (!f) return false;
        std::fputs(text, f);
        std::fclose(f);
        return s.load(path);
    };
    {
        config::Settings s;
        const config::GraphicsSettings def{};
        check(loadText("[Render]\nview_distance=9\nunlimited_fps=1\nframe_rate=unlimited\n", s),
              "файл без раздела «Графика» прочитан");
        check(s.graphics.vsync == def.vsync,
              "unlimited_fps и frame_rate больше ничего не значат");
        check(s.graphics.preset == def.preset,
              "файл без graphics_preset — пресет по умолчанию");
    }

    // 3a. Пробелы вокруг ключа и значения не значат ничего.
    //
    //     Раньше значили: разбор не обрезал их, и «debug_scene = true»
    //     давало ключ «debug_scene » с пробелом на конце, который не
    //     совпадал ни с чем. Файл читался молча, настройка не
    //     применялась. Движок пишет файл без пробелов, поэтому на
    //     своих же файлах это не всплывало никогда — только на тех,
    //     что правят руками. А именно так и описан в
    //     docs/archive/audits/RENDER_AUDIT.md способ включить диагностическую сцену.
    {
        config::Settings s;
        // Свой набор: иначе пресет по умолчанию задал бы дальность сам.
        check(loadText("# комментарий\n"
                       "[Graphics]\n"
                       " graphics_preset = custom \n"
                       "  view_distance  =  9  \n"
                       "\tvsync\t=\ttrue\t\n", s),
              "файл с пробелами прочитан");
        check(s.graphics.viewDistance == 9, "пробелы вокруг числа не мешают");
        check(s.graphics.vsync, "и вокруг слова тоже");
    }

    // 3b. Заголовок раздела и комментарий — не пары «ключ-значение».
    {
        config::Settings s;
        // Свой набор: иначе пресет поставил бы свою дальность, и
        // проверка сравнивала бы не то.
        s.graphics.preset = config::GraphicsPreset::Custom;
        s.graphics.viewDistance = 8;
        loadText("[Render]\n# view_distance = 4\n; view_distance = 5\n", s);
        check(s.graphics.viewDistance == 8,
              "закомментированный ключ не применяется");
    }

    std::remove(path.c_str());

    // 4. Цель кадра (решения автора 6 и 13 октября 2026): с
    //    синхронизацией — частота экрана; без неё предела нет, цель
    //    автонастройки — половина частоты экрана, но не ниже 60, а экран
    //    просят о наибольшей частоте.
    {
        using config::framePacing;
        const config::FramePacing on = framePacing(true, 120.f);
        check(on.vsync && on.targetFps == 120.f && on.capFps == 0 && on.hintHz == 120.f,
              "синхронизация на 120 Гц — 120 кадров, держит экран, его и просим");
        char m[160];
        struct Case { f32 hz, target; u32 cap; f32 hint; };
        const Case off[] = {
            { 120.f,  60.f, 0, 120.f },
            { 144.f,  72.f, 0, 144.f },
            { 240.f, 120.f, 0, 240.f },
            {  90.f,  60.f, 0,  90.f },
            {  60.f,  60.f, 0,  60.f },
            // Экран реже 60: цель всё равно 60, а просьба — сам экран.
            {  50.f,  60.f, 0,  50.f },
        };
        for (const Case& c : off) {
            const config::FramePacing p = framePacing(false, c.hz);
            std::snprintf(m, sizeof(m), "без синхронизации, экран %.0f Гц — цель %.0f, предел %u, "
                          "просьба %.0f Гц", (double)c.hz, (double)c.target, c.cap, (double)c.hint);
            check(!p.vsync && p.targetFps == c.target && p.capFps == c.cap && p.hintHz == c.hint, m);
        }
        const config::FramePacing ntsc = framePacing(false, 59.94f);
        check(ntsc.targetFps == 60.f && ntsc.capFps == 0, "экран 59,94 Гц — те же 60, без предела");
        // Платформа частоты не знает (окна без экрана) или прислала мусор.
        for (f32 hz : { 0.f, -1.f, std::numeric_limits<f32>::quiet_NaN(), 1e9f }) {
            const config::FramePacing a = framePacing(true, hz);
            const config::FramePacing b = framePacing(false, hz);
            if (!(a.targetFps == 60.f && a.hintHz == 0.f && b.targetFps == 60.f &&
                  b.capFps == 0 && b.hintHz == 0.f)) {
                std::snprintf(m, sizeof(m), "частота экрана %g — считается 60, экран не просим",
                              (double)hz);
                check(false, m);
            }
        }
        check(true, "неизвестная частота экрана — 60 кадров, экран не просим");
        // Предел кадров (решение автора 30 октября 2026, Р15): потолок и
        // предела, и цели, и просьбы к экрану — при любой синхронизации.
        {
            const config::FramePacing a = framePacing(false, 120.f, 60);
            check(a.capFps == 60 && a.targetFps == 60.f && a.hintHz == 60.f,
                  "предел 60 без синхронизации на 120 Гц — 60 кадров, экран просим о 60");
            const config::FramePacing b = framePacing(true, 120.f, 60);
            check(b.vsync && b.capFps == 60 && b.targetFps == 60.f && b.hintHz == 60.f,
                  "предел 60 с синхронизацией на 120 Гц — тот же потолок");
            const config::FramePacing c = framePacing(true, 60.f, 60);
            check(c.capFps == 0 && c.targetFps == 60.f,
                  "предел 60 с синхронизацией на 60 Гц — держит экран, программный не нужен");
            const config::FramePacing d = framePacing(false, 60.f, 30);
            check(d.capFps == 30 && d.targetFps == 30.f && d.hintHz == 30.f,
                  "предел 30 — цель автонастройки 30");
            const config::FramePacing e = framePacing(false, 120.f, 0);
            check(e.capFps == 0 && e.targetFps == 60.f && e.hintHz == 120.f,
                  "без предела — как прежде");
            check(!config::vsyncLowersGraphics(framePacing(false, 120.f, 60), b,
                                               config::GraphicsSettings{}),
                  "с пределом 60 включённая синхронизация на 120 Гц графику не снижает");
            config::GraphicsSettings g;
            g.fpsLimit = 45;
            g.clamp();
            check(g.fpsLimit == config::FPS_LIMIT_DEFAULT, "предел не из списка — к умолчанию");
        }
        check(render::frameBudgetMs(on.targetFps) == 1000.f / 120.f &&
              render::frameBudgetMs(0.f) == 1000.f / 60.f,
              "бюджет автонастройки — по цели кадра");
    }

    // 4а. Синхронизация на экране чаще 60 Гц (решение автора 12 октября
    //     2026, журнал Redmi Note 13: цель 120, автонастройка сняла всю
    //     лестницу): правило то же, но игроку говорится, что графика
    //     снизится ради частоты экрана, — когда он её включил, экран
    //     чаще 60 Гц и автонастройка её будет держать.
    {
        using config::framePacing;
        using config::vsyncLowersGraphics;
        config::GraphicsSettings g;
        g.autoTune = true;
        g.heavyLoad = false;
        check(vsyncLowersGraphics(framePacing(false, 120.f), framePacing(true, 120.f), g),
              "включил синхронизацию на 120 Гц с автонастройкой — сказать");
        check(vsyncLowersGraphics(framePacing(false, 90.f), framePacing(true, 90.f), g),
              "и на 90 Гц");
        check(!vsyncLowersGraphics(framePacing(false, 60.f), framePacing(true, 60.f), g),
              "на 60 Гц цель та же, что без синхронизации, — молчать");
        check(!vsyncLowersGraphics(framePacing(true, 120.f), framePacing(true, 144.f), g),
              "синхронизация была и раньше (другой экран) — не включение");
        check(!vsyncLowersGraphics(framePacing(true, 120.f), framePacing(false, 120.f), g),
              "выключил — молчать");
        config::GraphicsSettings manual = g;
        manual.autoTune = false;
        check(!vsyncLowersGraphics(framePacing(false, 120.f), framePacing(true, 120.f), manual),
              "автонастройка выключена — графику не тронут, молчать");
        config::GraphicsSettings heavy = g;
        heavy.heavyLoad = true;
        check(!vsyncLowersGraphics(framePacing(false, 120.f), framePacing(true, 120.f), heavy),
              "тяжёлая нагрузка — автонастройка не действует, молчать");

        const auto wasLanguage = config::L().language();
        config::L().setLanguage(config::Language::Russian);
        const std::string text = config::T(config::StrKey::Notif_VsyncHighRate);
        check(text == "Синхронизация выше 60 Гц: графика снизится ради частоты экрана",
              "слова игроку — короткие и по делу");
        ui::UiSystem sys;
        sys.noteVsyncHighRate();
        check(!sys.notices().empty() && sys.notices().back().text == text &&
                  sys.notices().back().kind == ui::theme::NoticeKind::Info,
              "строка журнала — рядовая: цена выбора, а не опасность");
        config::L().setLanguage(wasLanguage);

        const std::string mainSrc = stripComments(readSource("app/src/main/cpp/src/main.cpp"));
        const usize at = mainSrc.find("void applyFrameRate()");
        const usize end = at == std::string::npos ? at : mainSrc.find("\n    }\n", at);
        const std::string body = at == std::string::npos || end == std::string::npos
                                     ? std::string() : mainSrc.substr(at, end - at);
        const usize ask = body.find("cfg::vsyncLowersGraphics(pacing_, p,");
        const usize tell = body.find("ui->noteVsyncHighRate()");
        const usize assign = body.find("pacing_ = p;");
        check(ask != std::string::npos && tell != std::string::npos && assign != std::string::npos &&
                  ask < assign && body.find("pacingKnown_ &&") != std::string::npos,
              "игра спрашивает правило до смены pacing_ и не говорит при первой настройке запуска");
    }

    // 5. Цепочка показа берёт режим из настройки, а не из зашитой
    //    константы; без синхронизации игра берёт MAILBOX — без разрывов
    //    кадра, IMMEDIATE — только запасной и для замера наибольшей частоты.
    const std::string vk  = readSource("app/src/main/cpp/src/vk/vk_context.cpp");
    const std::string mn  = readSource("app/src/main/cpp/src/main.cpp");
    if (vk.empty() || mn.empty()) {
        check(true, "исходники не найдены, проверка пропущена");
        return;
    }
    check(vk.find("ci.presentMode      = choosePresentMode();") != std::string::npos,
          "режим показа выбирается, а не зашит");
    check(vk.find("ci.presentMode      = VK_PRESENT_MODE_FIFO_KHR;") == std::string::npos,
          "зашитого FIFO не осталось");
    check(vk.find("maxRateWanted_ ? VK_PRESENT_MODE_IMMEDIATE_KHR") != std::string::npos &&
          vk.find(": VK_PRESENT_MODE_MAILBOX_KHR;") != std::string::npos,
          "без синхронизации — MAILBOX первым, IMMEDIATE — для замера максимума");
    check(mn.find("cfg::framePacing(cfg::settingsConst().graphics.vsync") != std::string::npos &&
          mn.find("vk.setVsync(p.vsync);") != std::string::npos &&
          mn.find("pacer.setCap(p.capFps);") != std::string::npos &&
          mn.find("render->setTargetFps(p.targetFps);") != std::string::npos,
          "синхронизация доходит до режима показа, предела и цели кадра");
    check(mn.find("vk.setVsync(cfg::settingsConst().graphics.vsync);") != std::string::npos,
          "и применяется ещё до создания первой цепочки");
    check(mn.find("window_.refreshRate() != pacingRefreshHz_") != std::string::npos,
          "сменился экран — цель кадра считается заново");

    // Предел по теплу (PERF-011, ответ автора 5 ноября 2026): нагретый
    // телефон сам снижал частоты, и графика спускалась до конца сессии.
    // Близко к перегреву игра заранее опускает предел кадров, остывшая —
    // возвращает; у порога предел не дёргается.
    {
        using config::thermalFpsCap;
        check(thermalFpsCap(-1.f, 0) == 0 && thermalFpsCap(std::nanf(""), 45) == 0,
              "запас неизвестен (компьютер, старый Android) — предела по теплу нет");
        check(thermalFpsCap(0.5f, 0) == 0 && thermalFpsCap(0.8f, 0) == 45 && thermalFpsCap(0.9f, 0) == 30 &&
                  thermalFpsCap(1.4f, 45) == 30,
              "холодный — без предела; 0,8 — 45 кадров; 0,9 и выше — 30, не ниже (Р15)");
        check(thermalFpsCap(0.85f, 30) == 30 && thermalFpsCap(0.75f, 30) == 45 &&
                  thermalFpsCap(0.75f, 45) == 45 && thermalFpsCap(0.69f, 45) == 0 &&
                  thermalFpsCap(0.69f, 30) == 0,
              "остывает — на 0,1 ниже порога: 30 держится до 0,8, 45 — до 0,7");
        // Пила у порога: запас ходит 0,78–0,82 — предел встаёт раз и стоит.
        u32 cap = 0, changes = 0;
        for (int i = 0; i < 40; ++i) {
            const u32 next = thermalFpsCap(i % 2 ? 0.82f : 0.78f, cap);
            changes += next != cap;
            cap = next;
        }
        check(changes == 1 && cap == 45, "запас пилой у порога — предел встаёт один раз и не дёргается");
        // Предел по теплу — потолок поверх предела игрока, цель автонастройки
        // следует ему: графика ради лишних кадров не падает.
        const config::FramePacing hot = config::framePacing(false, 120.f, 45);
        check(hot.capFps == 45 && hot.targetFps == 45.f, "предел 45 — и предел кадра, и цель автонастройки");
        check(mn.find("if (thermalCap_ && (limit == 0 || thermalCap_ < limit)) limit = thermalCap_;") !=
                      std::string::npos &&
                  mn.find("cfg::thermalFpsCap(window_.thermalHeadroom(), thermalCap_)") != std::string::npos,
              "игра берёт меньший из пределов игрока и тепла и пересчитывает кадр при смене");
        const std::string act = readSource("app/src/main/cpp/src/platform/android/java/voxel/engine/EngineActivity.java");
        const std::string aw = readSource("app/src/main/cpp/src/platform/android/android_window.cpp");
        check(act.find("if (Build.VERSION.SDK_INT < 30) return;") != std::string::npos &&
                  act.find("pm.getThermalHeadroom(THERMAL_FORECAST_S)") != std::string::npos &&
                  act.find("thermalHandler.postDelayed(this, THERMAL_POLL_MS);") != std::string::npos &&
                  act.find("thermalHandler.removeCallbacks(thermalPoll);") != std::string::npos &&
                  aw.find("Java_voxel_engine_EngineActivity_nativeThermalHeadroom") != std::string::npos,
              "Android 11+: активность раз в 10 с шлёт запас по теплу, при разборке опрос снят");
    }
}

// ------------------------------------------------------------
// ------------------------------------------------------------
// Системные панели не стоят поверх игры
// ------------------------------------------------------------
//
// Тема Fullscreen прячет только строку состояния. На Tecno Spark Go 2
// с кнопочной навигацией «назад», «домой» и «последние» стояли поверх
// правого края игры, прямо на её кнопках. Прятать их умеет только
// Java (окно — из главного потока), поэтому это делает активность
// движка, и её берут оба APK.
void testSystemBarsHidden() {
    group("Android: системные панели спрятаны");
    const usize NONE = std::string::npos;
    const std::string ea = readSource(
        "app/src/main/cpp/src/platform/android/java/voxel/engine/EngineActivity.java");
    const std::string ma = readSource("app/src/main/java/com/dpsmpx/galdhold/MainActivity.java");
    const std::string pm = readSource("polygon/android/AndroidManifest.xml");
    const std::string pg = readSource("polygon/android/build.gradle");
    const std::string ag = readSource("app/build.gradle");
    if (ea.empty() || ma.empty() || pm.empty() || pg.empty() || ag.empty()) {
        check(false, "активность движка, активность игры и сборки обоих APK на месте");
        return;
    }
    check(ea.find("hide(WindowInsets.Type.systemBars())") != NONE &&
          ea.find("BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE") != NONE,
          "активность движка прячет панели до свайпа (Android 11+)");
    check(ea.find("SYSTEM_UI_FLAG_IMMERSIVE_STICKY") != NONE &&
          ea.find("SYSTEM_UI_FLAG_HIDE_NAVIGATION") != NONE,
          "и на старых версиях тоже");
    // Выбор файла, шторка и свайп возвращают панели; без повтора при
    // возврате фокуса они так и оставались бы.
    const usize f = ea.find("public void onWindowFocusChanged(boolean hasFocus)");
    check(f != NONE && ea.find("if (hasFocus) hideSystemBars();", f) != NONE,
          "панели прячутся снова, когда окно возвращает фокус");
    check(ma.find("extends EngineActivity") != NONE, "активность игры — от активности движка");
    check(ag.find("src/main/cpp/src/platform/android/java") != NONE,
          "Java движка входит в APK игры");
    check(pm.find("android:name=\"voxel.engine.EngineActivity\"") != NONE &&
              pm.find("android:hasCode=\"true\"") != NONE,
          "полигон запускается активностью движка");
    check(pg.find("app/src/main/cpp/src/platform/android/java") != NONE,
          "и её Java входит в APK полигона");
}

// ------------------------------------------------------------
// Журнал можно выключить целиком — но не посмертную записку.
//
// Каждая строка LOG* стои́т двух системных вызовов: в logcat и в
// файл. Тому, кто просто играет, журнал не нужен, и его можно
// выключить настройкой. Опасность у такой настройки ровно одна: за
// компанию отключить единственный способ узнать, отчего игра упала.
// Поэтому отчёт о падении и предсмертная строка ассерта идут мимо
// выключателя.
// ------------------------------------------------------------
void testLogCanBeTurnedOff() {
    group("журнал: выключается целиком, отчёт о падении — нет");

    const std::string dir = "build/hostcheck/logtest";
    ::mkdir("build", 0777);
    ::mkdir("build/hostcheck", 0777);
    ::mkdir(dir.c_str(), 0777);
    crash::init("Galdhold", dir.c_str());

    const std::string path = crash::logPath();
    check(!path.empty(), "журнал открыт");
    if (path.empty()) return;

    auto readLog = [&]() {
        std::string s = readSource(path.c_str());
        return s;
    };
    auto grew = [&](const std::string& before) {
        return readLog().size() > before.size();
    };

    check(crash::enabled(), "до чтения настроек журнал ведётся — в память");

    // ---- До решения в файл не пишется ничего ----
    //
    // Журнал по умолчанию выключен, но о том, что выключен, игра
    // узнаёт, лишь прочитав настройки. Всё, что случилось раньше,
    // копится в памяти: файл без спроса появляться не должен.
    const std::string untouched = readLog();
    crash::write('I', "проверка: строка до решения");
    check(readLog() == untouched, "до решения файл не тронут");

    // ---- Решение по умолчанию: выключен ----
    crash::setEnabled(false);
    check(!crash::enabled(), "настройка по умолчанию выключает журнал");
    check(readLog() == untouched,
          "и накопленное с запуска выброшено, а не записано");

    // ---- Включённый — пишет ----
    crash::setEnabled(true);
    check(crash::enabled(), "включается из настроек");
    check(readLog().find("журнал включён") != std::string::npos,
          "и отмечает это в файле");
    check(readLog().find("строка до решения") == std::string::npos,
          "выброшенное при выключенном журнале назад не вернулось");

    // ---- Включённый пишет ----
    {
        const std::string before = readLog();
        crash::write('I', "проверка: строка при включённом журнале");
        check(grew(before), "включённый журнал принимает строку");
    }

    // ---- Выключенный молчит ----
    crash::setEnabled(false);
    check(!crash::enabled(), "выключатель сработал");
    {
        // Сам переход в файле отмечается — иначе оборвавшийся
        // журнал не отличить от упавшей игры.
        const std::string afterOff = readLog();
        check(afterOff.find("журнал выключен") != std::string::npos,
              "и объяснил в файле, почему дальше тишина");

        const std::string before = readLog();
        for (int i = 0; i < 50; ++i)
            crash::write('I', "проверка: этого в файле быть не должно %d", i);
        check(!grew(before), "выключенный журнал не пишет НИЧЕГО");
        check(readLog().find("этого в файле быть не должно")
                  == std::string::npos,
              "и строк этих в файле нет");
    }

    // ---- Посмертная записка идёт мимо выключателя ----
    {
        const std::string before = readLog();
        crash::writeFatal("проверка: предсмертная строка %d", 7);
        check(grew(before), "writeFatal пишет и при выключенном журнале");
        check(readLog().find("предсмертная строка 7") != std::string::npos,
              "и пишет именно то, что просили");
    }

    // ---- Отметка этапа запоминается всегда ----
    //
    // В файл она не идёт, но её печатает отчёт о падении, а он
    // пишется независимо. Иначе выключенный журнал стирал бы из
    // отчёта строчку «последний этап запуска».
    {
        const std::string before = readLog();
        crash::step("проверочный этап");
        check(!grew(before), "при выключенном журнале этап в файл не пишется");
    }

    crash::setEnabled(true);
    check(crash::enabled(), "и включается обратно");
    {
        const std::string before = readLog();
        crash::write('I', "проверка: снова пишем");
        check(grew(before), "включённый обратно журнал пишет снова");
    }

    // ---- Макросы LOG* спрашивают выключатель ----
    //
    // Проверяется по исходнику: системный журнал (VOXEL_SYSLOG — logcat
    // на Android) зовётся напрямую, и мимо флага он ушёл бы молча —
    // файл бы молчал, а logcat нет.
    {
        const std::string h = readSource("app/src/main/cpp/src/core/log.h");
        check(!h.empty(), "заголовок журнала прочитан");
        check(h.find("if (crash::enabled())") != std::string::npos,
              "макросы LOG* проверяют выключатель");
        // Ровно один вызов системного журнала из общего макроса, и он
        // под проверкой; у ассерта свой, намеренно мимо неё.
        const usize logcatCalls = [&] {
            auto count = [&](const char* what) {
                usize n = 0;
                for (usize i = h.find(what); i != std::string::npos; i = h.find(what, i + 1))
                    ++n;
                return n;
            };
            return count("VOXEL_SYSLOG(") - count("#define VOXEL_SYSLOG(");
        }();
        check(logcatCalls == 2,
              "в logcat пишут ровно два места: общий макрос и ассерт");
        check(h.find("crash::writeFatal") != std::string::npos,
              "ассерт пишет мимо выключателя");
    }

    // ---- Настройка доезжает до файла и обратно ----
    {
        config::Settings s;
        check(!s.logEnabled, "по умолчанию журнал выключен и в настройках");
        s.logEnabled = true;
        const std::string sp = "build/hostcheck/logsetting.cfg";
        check(s.save(sp), "настройки записаны");
        config::Settings back;
        check(back.load(sp), "настройки прочитаны");
        check(back.logEnabled, "включённый журнал пережил перезапуск");

        // Прежний ключ лежит единицей в каждом старом файле лишь
        // потому, что журнал был включён по умолчанию. Выбором он не
        // был — и журнал после обновления выключен у всех.
        const std::string old = "build/hostcheck/logsetting_old.cfg";
        if (FILE* f = std::fopen(old.c_str(), "w")) {
            std::fputs("[Game]\nlog_enabled=1\n", f);
            std::fclose(f);
        }
        config::Settings fromOld;
        fromOld.load(old);
        check(!fromOld.logEnabled, "старый файл настроек журнал не включает");
    }

    // ---- И доезжает до самого выключателя ----
    {
        const std::string m = readSource("app/src/main/cpp/src/main.cpp");
        check(m.find("crash::setEnabled(cfg::settingsConst().logEnabled);")
                  != std::string::npos,
              "настройка применяется сразу после чтения settings.cfg");
        check(m.find("crash::setEnabled(s.logEnabled);") != std::string::npos,
              "и при каждой смене в меню");
        const std::string u = readUiSystemSource();
        check(u.find("cfg::settings().logEnabled = !cfg::settings().logEnabled;")
                  != std::string::npos,
              "а в меню есть переключатель, который её меняет");
        check(u.find("StrKey::Settings_Logging") != std::string::npos,
              "и он подписан");
    }
}

// ------------------------------------------------------------
// Жизненный цикл окна: сворачивание не разбирает движок.
//
// На каждое сворачивание уходило всё — устройство Vulkan, мир, звук,
// спавнеры, модели растений — и строилось заново при возвращении.
// Теперь уходят поверхность и цепочка показа, а звуковой поток
// закрывается до возвращения; устройство, мир и игрок остаются.
// Настоящего окна Android на хосте нет, поэтому договор проверяется
// по исходнику — тем же способом, каким его однажды и сломали бы.
// ------------------------------------------------------------
void testWindowLifecycle() {
    group("окно: сворачивание держит устройство, мир и звук");

    const std::string m = readSource("app/src/main/cpp/src/main.cpp");
    check(!m.empty(), "main.cpp прочитан");
    auto body = [&](const char* sig) -> std::string {
        const usize at = m.find(sig);
        if (at == std::string::npos) return {};
        const usize end = m.find("\n    }\n", at);
        return m.substr(at, end == std::string::npos ? 4000 : end - at);
    };

    const std::string term = body("void onWindowTerm() override {");
    check(!term.empty() && term.find("vk.releaseSurface()") != std::string::npos &&
          term.find("audio::engine().suspend()") != std::string::npos &&
          term.find("suspended_ = true") != std::string::npos &&
          term.find("leaveWindow(/*deferSave=*/true)") != std::string::npos,
          "окно ушло: мир пишется после обработчика, поверхность отпущена, звук на паузе");
    // Запись мира — не в обработчике сворачивания и потери фокуса
    // (PLAT-003): поток интерфейса Android ждёт его. Её доделывает
    // следующий проход цикла — или раньше шаг, которому нужен прежний мир.
    const std::string focus = body("void onFocus(bool gained) override {");
    const std::string frame = body("void frame() override {");
    const std::string wants = body("bool wantsFrames() const override {");
    check(!focus.empty() && focus.find("saveWorld()") == std::string::npos &&
              focus.find("leavePending_ = Leave::Save") != std::string::npos &&
              term.find("saveWorld()") == std::string::npos,
          "ни потеря фокуса, ни сворачивание не пишут мир в обработчике");
    check(frame.find("finishLeave()") != std::string::npos &&
              frame.find("finishLeave()") < frame.find("vk.deviceLost()") &&
              wants.find("leavePending_") != std::string::npos,
          "отложенную запись доделывает первый же проход цикла — он идёт и без окна");
    check(term.find("vk.shutdown()") == std::string::npos &&
          term.find("world.reset()") == std::string::npos &&
          term.find("registry.clear()") == std::string::npos &&
          term.find("session_ = std::make_unique<game::WorldSession>()") == std::string::npos &&
          term.find("render.reset()") == std::string::npos &&
          term.find("audio::engine().shutdown()") == std::string::npos,
          "и ничего не разбирает: ни устройства, ни мира, ни сущностей, ни звука");

    const std::string init = body("void onWindowInit() override {");
    const usize res = init.find("resumeWindow()");
    const usize full = init.find("crash::step(");
    check(res != std::string::npos && full != std::string::npos && res < full,
          "вернувшееся окно сперва пробует прежнее устройство, и только потом полную сборку");
    const usize done = init.find("finishLeave()");
    check(done != std::string::npos && done < res,
          "вернувшееся окно сперва дописывает мир ушедшего — запись того мгновения");

    const std::string resume = body("bool resumeWindow() {");
    check(resume.find("vk.recreateSurface(w)") != std::string::npos &&
          resume.find("audio::engine().resume()") != std::string::npos &&
          resume.find("ui->setScreenSize(") != std::string::npos &&
          resume.find("applySurfaceGeometry()") != std::string::npos &&
          resume.find("makeWorld(") == std::string::npos,
          "возвращение — новая поверхность, размеры и звук; мир не строится заново");

    const std::string all = body("void shutdownAll() {");
    // Мир уходит новым сеансом (ARCH-004), участник — раньше него: он
    // держит реестр сеанса.
    const usize allGone = all.find("player.reset();");
    const usize allNew  = all.find("session_ = std::make_unique<game::WorldSession>()");
    check(all.find("finishLeave()") != std::string::npos &&
              all.find("finishLeave()") < allGone,
          "полная разборка дописывает отложенный мир до того, как его разобрать");
    check(all.find("vk.shutdown()") != std::string::npos && allNew != std::string::npos &&
              allGone != std::string::npos && allGone < allNew &&
              all.find("audio::engine().shutdown()") != std::string::npos,
          "полная разборка — только при выходе");
    // Выход из меню и закрытие активности идут через App::shutdown:
    // полная разборка и мир, а не сворачивание.
    const std::string quit = body("void shutdown() override {");
    check(quit.find("shutdownAll();") != std::string::npos &&
          quit.find("releaseWorld();") != std::string::npos &&
          quit.find("onWindowTerm") == std::string::npos,
          "выход приложения разбирает всё, а не сворачивается");
    const std::string run =
        readSource("app/src/main/cpp/src/platform/android/android_runner.cpp");
    usize quits = 0;
    for (usize at = run.find("a.shutdown();"); at != std::string::npos;
         at = run.find("a.shutdown();", at + 1)) ++quits;
    check(quits == 2,
          "платформа зовёт его и на выход из меню, и на закрытие активности");

    // Контекст: поверхность уходит одна, устройство остаётся.
    const std::string ctx = readSource("app/src/main/cpp/src/vk/vk_context.cpp");
    auto fn = [&](const char* sig) -> std::string {
        const usize at = ctx.find(sig);
        if (at == std::string::npos) return {};
        return ctx.substr(at, ctx.find("\n}\n", at) - at);
    };
    const std::string rel = fn("void Context::releaseSurface() {");
    check(rel.find("vkDestroySurfaceKHR") != std::string::npos &&
          rel.find("destroySwapchain()") != std::string::npos &&
          rel.find("vkDestroyDevice") == std::string::npos &&
          rel.find("vkDeviceWaitIdle") != std::string::npos,
          "releaseSurface: дождаться GPU, отпустить цепочку и поверхность, устройство не трогать");
    const std::string rec = fn("bool Context::recreateSurface(const platform::Window& window) {");
    check(rec.find("vkGetPhysicalDeviceSurfaceSupportKHR") != std::string::npos &&
          rec.find("swapFormat_ != before") != std::string::npos &&
          rec.find("createFramebuffers()") != std::string::npos,
          "recreateSurface проверяет показ и формат цепочки — проходы собраны под прежний");

    // Звук: пауза не отпускает голоса и банк звуков.
    const std::string au = readSource("app/src/main/cpp/src/audio/audio_engine.cpp");
    const usize sp = au.find("void AudioEngine::suspend() {");
    const std::string sus = sp == std::string::npos ? std::string()
                                                    : au.substr(sp, au.find("\n}\n", sp) - sp);
    check(!sus.empty() && sus.find("closeStream()") != std::string::npos &&
          sus.find("freeVoice") == std::string::npos &&
          sus.find("SoundRegistry") == std::string::npos,
          "звук на паузе: поток закрыт, голоса и банк звуков на месте");
    {
        audio::AudioEngine e;
        e.suspend();
        check(!e.resume() && !e.isRunning(),
              "пауза и возвращение без запущенного звука ничего не ломают");
    }
}

// ------------------------------------------------------------
// Случайность симуляции — по ключам (этап 3, шаг 3.2)
// ------------------------------------------------------------
//
// В бою, добыче, ИИ тварей и жителей, спавнере и огне стояли общие
// изменяемые генераторы: решение зависело от того, кто и в каком
// порядке тянул число, — второй участник, другая частота кадров,
// перезапуск. Теперь решает ключ (sim/keyed_random.h).
void testSimulationRandomIsKeyed() {
    group("симуляция: случайность по ключам, общих генераторов нет");

    // ---- 1. Общего генератора в симуляции не осталось ----
    //
    // Статический генератор — общий на всех, кто его тянет. Новое
    // зерно мира из энтропии (world_spec.cpp) — не симуляция.
    std::string sim;
    for (const char* dir : { "combat", "mobs", "npc", "items", "world", "player",
                             "progression", "factions", "quests", "trade", "crafting" })
        collectSources(std::string("app/src/main/cpp/src/") + dir, { "world_spec.cpp" }, sim);
    check(!sim.empty(), "исходники симуляции прочитаны");
    for (const char* bad : { "static std::mt19937", "std::random_device", "std::rand(",
                             "std::default_random_engine" }) {
        char m[160];
        std::snprintf(m, sizeof(m), "в симуляции нет «%s»", bad);
        check(sim.find(bad) == std::string::npos, m);
    }

    // ---- 2. Тот же ключ — та же добыча, другой — другая ----
    world::blocks();
    items::items();
    bool same = true, differs = false;
    for (u64 k = 0; k < 64; ++k) {
        std::vector<items::ItemStack> a, b, c;
        items::loot().get(mobs::MOB_GOBLIN).roll(a, 1.f, k);
        items::loot().get(mobs::MOB_GOBLIN).roll(b, 1.f, k);
        items::loot().get(mobs::MOB_GOBLIN).roll(c, 1.f, k + 1000);
        if (a.size() != b.size()) same = false;
        for (usize i = 0; i < a.size() && i < b.size(); ++i)
            if (a[i].itemId != b[i].itemId || a[i].count != b[i].count || a[i].wear != b[i].wear)
                same = false;
        if (a.size() != c.size()) differs = true;
        for (usize i = 0; i < a.size() && i < c.size(); ++i)
            if (a[i].itemId != c[i].itemId || a[i].count != c[i].count) differs = true;
    }
    check(same, "добыча с тела: тот же ключ — те же предметы, число и износ");
    check(differs, "и разные ключи дают разную добычу");

    bool harvestSame = true;
    for (u64 k = 0; k < 64; ++k) {
        std::vector<items::ItemStack> a, b;
        items::harvestDrops(world::LEAVES, 1, a, k);
        items::harvestDrops(world::LEAVES, 1, b, k);
        harvestSame = harvestSame && a.size() == b.size();
    }
    check(harvestSame, "выпадение из блока: тот же ключ — то же");

    // ---- 3. Такт ставит цикл симуляции ----
    const std::string mn = readSource("app/src/main/cpp/src/game/world_session.cpp");
    const usize t = mn.find("void WorldSession::tick(u64 tick, f32 dt,");
    check(t != std::string::npos &&
              mn.find("registry.sim() = { worldSeed, tick };", t) < mn.find("dayCycle.tick(dt);", t),
          "зерно и такт попадают в реестр в начале такта, до всех систем");
}

// ============================================================
// Такт симуляции в игре (DECISIONS Р7)
// ============================================================
//
// Часы такта и сглаживание проверяет движок (engine_tests.cpp);
// здесь — что игра делит цикл на такт и кадр.
void testTickAndFrameInGame() {
    group("такт симуляции: игра делит цикл на такт и кадр");
    char m[160];

    // ---- Игровой цикл разделён на такт и кадр ----
    //
    // По исходнику: кадр живёт в main.cpp рядом с Vulkan. Симуляция —
    // в конвейере сеанса мира (game/world_session.cpp), его зовёт
    // simTick; всё, что только показывает, — внутри presentFrame.
    // Сам конвейер гоняется без окна — testWorldSessionTick.
    {
        const std::string src = readSource("app/src/main/cpp/src/main.cpp");
        const std::string ws = readSource("app/src/main/cpp/src/game/world_session.cpp");
        const usize tick = src.find("void simTick(u64 tick, f32 dt, bool uiBlockingInput)");
        const usize pres = src.find("void presentFrame(f32 dt, bool uiBlockingInput)");
        const usize next = pres == std::string::npos ? pres : src.find("void prepareFrame(", pres);
        check(tick != std::string::npos && pres != std::string::npos &&
              next != std::string::npos && tick < pres,
              "такт и кадр — отдельные функции");
        if (tick != std::string::npos && pres != std::string::npos && next != std::string::npos) {
            const std::string t = src.substr(tick, pres - tick);
            const std::string p = src.substr(pres, next - pres);
            check(t.find("session_->tick(tick, dt, tickWho_, tickReport_)") != std::string::npos,
                  "такт игры — конвейер сеанса мира");
            static const char* SIM[] = {
                "updateWithHash", "mobs::updateMobs", "npc::updateNpcs",
                "combat::updateProjectiles", "combat::tickStatuses",
                "items::updatePickups", "fire.update(", "dayCycle.tick",
                "weather.update(", "spawner->update", ".mine(",
                "ecs::rememberPositions(",
            };
            for (const char* s : SIM) {
                std::snprintf(m, sizeof(m), "%s — в такте, а не в кадре", s);
                check(ws.find(s) != std::string::npos && p.find(s) == std::string::npos, m);
            }
            static const char* VIEW[] = {
                // Взгляд, фаза шага и походка тел — общий для игры и
                // мира ролика проход entity::advanceBodies (там и
                // orient::advanceFacing).
                "precip.update(", "world::particles().update(", "entity::advanceBodies",
                "cam.tickShake(dt)", "audio::engine().update(", "ui->tickUi(dt)",
                "touch.endFrame()", "world->update(",
            };
            for (const char* s : VIEW) {
                std::snprintf(m, sizeof(m), "%s — в кадре, а не в такте", s);
                check(p.find(s) != std::string::npos && t.find(s) == std::string::npos, m);
            }
            // Нажатие — одному такту: сбрасывается в такте, а не в
            // кадре, иначе кадр без такта его терял бы.
            check(t.find("evJump_ = evBreak_") != std::string::npos &&
                  p.find("evJump_ = evBreak_") == std::string::npos,
                  "нажатия сбрасывает такт, который их прочёл");
            check(p.find("ecs::smoothPosition(") != std::string::npos,
                  "камера идёт за игроком между тактами");
        }
        check(src.find("registry, timeSec, dt, drawAlpha_)") != std::string::npos,
              "доля такта доходит до рисования");
    }
}

// ============================================================
// Устойчивые номера сущностей (DECISIONS Р3)
// ============================================================
void testStableIds() {
    group("устойчивые номера сущностей: игрок и квестодатель");

    // ---- 1. Виды номеров игры не пересекаются ----
    //
    // Реестр и ключи проверяет движок (engine_tests.cpp); виды —
    // игры (content/stable_kinds.h).
    check(ecs::keyedStableId(content::STABLE_NPC, 0) !=
              ecs::keyedStableId(content::STABLE_PARTICIPANT, 0),
          "житель 0 и участник 0 — разные номера");
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        check(reg.stableId(pl.entity()) == ecs::keyedStableId(content::STABLE_PARTICIPANT, 0),
              "игрок — номер своего участника");
    }

    // ---- 2. Житель уходит из памяти и возвращается тем же ----
    //
    // Задание раньше помнило квестодателя номером сущности и отдельно
    // ключом особи; номер сущности после возвращения жителя был уже
    // другим. Теперь — устойчивым номером, и сдать задание можно тому
    // же жителю в новом появлении.
    jobs::gJobs.start(2);
    {
        constexpr u64 SEED = 0x57AB1Eu;
        world::ChunkManager world(SEED, 2);
        bool ready = false;
        for (int i = 0; i < 900 * SLOW_BUILD && !ready; ++i) {
            world.update({ 8.f, 70.f, 8.f });
            ready = world.isReadyAt(8, 8) && world.pendingJobs() == 0;
            if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        check(ready, "мир построен");
        if (ready) {
            const i32 F = world.generator().surfaceHeight(8, 8) + 6;
            for (i32 z = -8; z <= 24; ++z)
                for (i32 x = -8; x <= 24; ++x) {
                    world.setVoxel(x, F - 1, z, world::STONE);
                    for (i32 y = F; y < F + 6; ++y) world.setVoxel(x, y, z, world::AIR);
                }

            ecs::Registry reg;
            constexpr u64 KEY = 0xC0FFEEull;
            const glm::vec3 at{ 8.5f, (f32)F, 8.5f };
            const ecs::Entity first = npc::spawnNpc(world, reg, npc::NPC_QUEST_GIVER, at, KEY);
            check(first.valid(), "квестодатель на месте");
            const u64 giverId = reg.stableId(first);
            check(giverId == ecs::keyedStableId(content::STABLE_NPC, KEY),
                  "житель получает номер из своего постоянного ключа");

            player::Player pl;
            pl.init(reg, glm::vec3(10.f, (f32)F, 8.5f));
            quests::Quest q{};
            q.id = quests::nextQuestId();
            q.state = quests::QuestState::Completed;
            q.tmpl.type = quests::QuestType::Explore;
            q.tmpl.difficulty = quests::QuestDifficulty::Easy;
            q.giverId = giverId;
            q.ownerId = reg.stableId(pl.entity());
            const ecs::Entity qe = reg.create();
            reg.add(qe, q);
            pl.questLog()->addActive(qe);

            // Житель уходит из памяти (чанк выгружен) и появляется снова.
            reg.destroy(first);
            reg.create();   // место в хранилище занимает кто-то другой
            const ecs::Entity again = npc::spawnNpc(world, reg, npc::NPC_QUEST_GIVER, at, KEY);
            check(again.valid() && reg.stableId(again) == giverId,
                  "вернувшийся житель — с тем же номером");
            check(reg.byStableId(giverId) == again, "и по номеру находится именно он");

            npc::ActiveDialogue dlg;
            dlg.active = true;
            dlg.playerEntity = (u32)pl.entity();
            dlg.npcEntity = (u32)again;
            npc::DialogueChoice done;
            done.action = npc::DialogueAction::CompleteQuest;
            npc::applyChoice(reg, world, dlg, done);
            check(pl.questLog()->activeQuests.empty(),
                  "задание сдано тому же жителю в новом появлении");

            // А чужому жителю — нет.
            quests::Quest q2 = q;
            q2.id = quests::nextQuestId();
            const ecs::Entity qe2 = reg.create();
            reg.add(qe2, q2);
            pl.questLog()->addActive(qe2);
            const ecs::Entity other = npc::spawnNpc(world, reg, npc::NPC_QUEST_GIVER,
                                                    { 12.5f, (f32)F, 8.5f }, KEY + 1);
            dlg.active = true;
            dlg.npcEntity = (u32)other;
            npc::applyChoice(reg, world, dlg, done);
            check(pl.questLog()->activeQuests.size() == 1,
                  "другому жителю чужое задание не сдаётся");
        }
    }
    jobs::gJobs.stop();
}

// ============================================================
// Команды участников (DECISIONS Р3)
// ============================================================
void testCommands() {
    group("команды: команда игрока, ввод не доходит до такта");

    // ---- 1. Команда в понятиях игрока ----
    {
        player::PlayerCommand c;
        c.move = { 0.f, 1.f };
        c.held = player::HOLD_SPRINT | player::HOLD_ATTACK;
        c.pressed = player::PRESS_JUMP | player::PRESS_BLOCK;
        c.cameraBoom = 2.5f;
        const player::PlayerInput in = player::toInput(c);
        check(in.cameraBoom == 2.5f && player::toInput(player::PlayerCommand{}).cameraBoom < 0.f,
              "стрела камеры участника доходит до прицела; не знаем — меньше нуля");
        check(in.moveAxis.y == 1.f && in.sprint && in.attackHeld && in.jumpPressed,
              "движение, бег, удержание удара и прыжок доходят до игрока");
        check(in.blockHeld && !in.attackPressed && !in.dashPressed,
              "нажатие защиты поднимает её в тот же такт, лишнего нет");
    }

    // ---- 2. Такт исполняет команды, а не кнопки ----
    {
        const std::string src = readSource("app/src/main/cpp/src/main.cpp");
        const std::string ws = readSource("app/src/main/cpp/src/game/world_session.cpp");
        // Команду исполняет сеанс мира: тело участника и его действия
        // (WorldSession::stepBody) — без экранного ввода и без кнопок.
        const usize a = ws.find("void WorldSession::stepBody(");
        const usize e = a == std::string::npos ? a : ws.find("void WorldSession::tickAround(", a);
        check(a != std::string::npos && e != std::string::npos, "команду исполняет своя функция");
        if (a != std::string::npos && e != std::string::npos) {
            const std::string body = ws.substr(a, e - a);
            check(body.find("touch.") == std::string::npos,
                  "исполнение команды не трогает экранного ввода");
            check(body.find("evJump_") == std::string::npos &&
                  body.find("evBreak_") == std::string::npos &&
                  body.find("evPlace_") == std::string::npos &&
                  body.find("evUseItem_") == std::string::npos &&
                  body.find("cameraYawPitch") == std::string::npos,
                  "ни нажатий, ни взгляда камеры — только поля команды");
        }
        const usize t = src.find("void simTick(u64 tick, f32 dt, bool uiBlockingInput)");
        const usize tEnd = t == std::string::npos ? t : src.find("idleLocalCommand() const", t);
        if (t != std::string::npos && tEnd != std::string::npos) {
            const std::string tick = src.substr(t, tEnd - t);
            check(tick.find("uiBlockingInput ? idleLocalCommand() : sampleLocalCommand()")
                      != std::string::npos &&
                  tick.find("commands_.drain(tick,") != std::string::npos,
                  "такт берёт ввод командой и исполняет очередь; открыт экран — пустая команда");
        } else {
            check(false, "такт берёт ввод командой и исполняет очередь");
        }
    }
}

// ============================================================
// Действия из экранов — командами участника (DECISIONS Р3)
// ============================================================
//
// Экран только называет действие; исполняет его такт за участника,
// и исполнение не верит экрану на слово: цель — по устойчивому номеру,
// очки — сколько есть, ответ — к той реплике, что была на экране.
void testScreenActionsAreCommands() {
    group("действия экранов: командой на такт, с проверкой на месте");
    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
    world::ChunkManager wd(0xAC7100ull, 1);
    const player::ActionScene scene{ reg, wd };
    auto* inv = pl.inventory();
    check(inv != nullptr, "сумка есть");
    if (!inv) return;
    inv->clearAll();

    // ---- Съесть ----
    inv->at(items::INV_MAIN_OFFSET) = items::ItemStack{ items::ITEM_BREAD, 2, {} };
    if (auto* h = reg.get<ecs::Health>(pl.entity())) h->current = h->max * 0.5f;
    player::ScreenAction use;
    use.kind = player::ScreenActionKind::UseItem;
    use.slot = items::INV_MAIN_OFFSET;
    const player::ScreenOutcome eat = player::perform(scene, pl, use);
    check(eat.itemId == items::ITEM_BREAD &&
          (items::UseResult)eat.result == items::UseResult::Consumed &&
          inv->at(items::INV_MAIN_OFFSET).count == 1,
          "хлеб съеден: итог называет, что было в ячейке");

    // ---- Торговец по устойчивому номеру ----
    player::ScreenAction buy;
    buy.kind = player::ScreenActionKind::TradeBuy;
    buy.item = items::ITEM_BREAD;
    buy.count = 1;
    buy.target = ecs::keyedStableId(content::STABLE_NPC, 777);
    check((trade::TradeResult)player::perform(scene, pl, buy).result ==
              trade::TradeResult::NotAllowed,
          "торговец ушёл из памяти — сделки нет, а не сделка с кем попало");

    // ---- Очки характеристик — сколько есть ----
    if (auto* prog = pl.progression()) {
        prog->availableAttrPoints = 2;
        player::ScreenAction spend;
        spend.kind = player::ScreenActionKind::SpendAttributes;
        spend.attrs = { 3, 3, 0, 0 };
        const player::ScreenOutcome o = player::perform(scene, pl, spend);
        check(o.spent == 2 && prog->availableAttrPoints == 0,
              "черновик больше свободных очков — вложено сколько было");
    }

    // ---- Зачарование — только у алтаря ----
    player::ScreenAction enchant;
    enchant.kind = player::ScreenActionKind::Enchant;
    enchant.recipe = 0;
    check((world::EnchantResult)player::perform(scene, pl, enchant).result ==
              world::EnchantResult::NoAltar,
          "экран зачарования открыт, а алтаря рядом нет — зачарования нет");

    // ---- Ответ без разговора — ничего ----
    player::ScreenAction answer;
    answer.kind = player::ScreenActionKind::DialogueChoice;
    answer.slot = 0;
    answer.dst = 5;
    const player::ScreenOutcome none = player::perform(scene, pl, answer);
    check(none.result == 0 && !none.dialogueGoesOn,
          "ответ, пришедший после конца разговора, не делает ничего");

    // ---- Перенос пальцем ----
    inv->clearAll();
    inv->at(0) = items::ItemStack{ items::ITEM_STONE, 10, {} };
    player::ScreenAction drag;
    drag.kind = player::ScreenActionKind::DragItem;
    drag.slot = 0; drag.dst = 3; drag.count = 4;
    player::perform(scene, pl, drag);
    check(inv->at(0).count == 6 && inv->at(3).count == 4,
          "перенос пальцем — действием: четыре камня переехали");

    // ---- Игра гонит их через такт ----
    const std::string m = readSource("app/src/main/cpp/src/main.cpp");
    const std::string u = readUiSystemSource();
    check(m.find("ui->onAction = [this](const player::ScreenAction& a) {") != std::string::npos &&
          m.find("pendingActions_.push_back(a);") != std::string::npos,
          "экран кладёт действие в очередь, а не исполняет");
    const usize tick = m.find("void simTick(");
    const usize drain = m.find("screenActions_.drain(tick,");
    const std::string ws = readSource("app/src/main/cpp/src/game/world_session.cpp");
    check(tick != std::string::npos && drain != std::string::npos && drain > tick &&
          m.find("host.actions.push_back(a)", drain) != std::string::npos &&
          ws.find("player::perform({ registry, *world }, *who[i].body, a)") != std::string::npos,
          "такт исполняет очередь действий за участника");
    // Интерфейс сам мира не меняет: ни сортировки, ни переноса, ни
    // ответа жителю мимо действия.
    check(u.find("inv->sortMain()") == std::string::npos &&
          u.find("npc::applyChoice(") == std::string::npos &&
          u.find("tree->unlock(") == std::string::npos,
          "экраны не меняют мир в обход действий");
}

// ============================================================
// Мир вокруг всех участников (DECISIONS Р3)
// ============================================================
void testParticipants() {
    group("участники: мир живёт вокруг каждого, а не одного игрока");
    char m[160];

    jobs::gJobs.start(2);
    constexpr u64 SEED = 0xA11CEu;
    world::ChunkManager world(SEED, 2);

    // ---- 1. Мир подгружается вокруг двоих, выгружается вдали от всех ----
    const glm::vec3 A{ 8.f, 70.f, 8.f };
    const glm::vec3 B{ 8.f + 40.f * (f32)world::CHUNK_SIZE, 70.f, 8.f };
    const glm::vec3 centers[] = { A, B };
    bool ready = false;
    for (int i = 0; i < 1500 * SLOW_BUILD && !ready; ++i) {
        world.update(centers);
        ready = world.isReadyAt((i32)A.x, (i32)A.z) && world.isReadyAt((i32)B.x, (i32)B.z) &&
                world.pendingJobs() == 0;
        if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    check(ready, "чанки под обоими участниками построены");
    {
        const auto gone = world.collectUnloadCandidates(centers);
        bool nearKept = true;
        for (const auto& c : gone)
            if ((c.x == 0 && c.z == 0) || (c.x == 40 && c.z == 0)) nearKept = false;
        check(nearKept, "чанки под участниками в выгрузку не попадают");
        const auto onlyA = world.collectUnloadCandidates(A);
        bool bGone = false;
        for (const auto& c : onlyA) if (c.x == 40 && c.z == 0) bGone = true;
        check(bGone, "а без второго участника его окрестность выгружается");
    }

    if (ready) {
        // Площадка вокруг второго участника: ровный камень.
        const i32 F = world.generator().surfaceHeight((i32)B.x, (i32)B.z) + 6;
        for (i32 z = (i32)B.z - 12; z <= (i32)B.z + 12; ++z)
            for (i32 x = (i32)B.x - 12; x <= (i32)B.x + 12; ++x) {
                world.setVoxel(x, F - 1, z, world::STONE);
                for (i32 y = F; y < F + 6; ++y) world.setVoxel(x, y, z, world::AIR);
            }

        ecs::Registry reg;
        auto body = [&](const glm::vec3& at) {
            const ecs::Entity e = reg.create();
            reg.add(e, ecs::Transform{ at });
            reg.add(e, ecs::Health{ 100.f, 100.f, 0.f, 0.f });
            reg.add(e, items::Inventory{});
            return e;
        };
        const glm::vec3 posA{ B.x - 100.f, (f32)F, B.z };   // далеко
        const glm::vec3 posB{ B.x, (f32)F, B.z };
        const ecs::Entity ea = body(posA), eb = body(posB);
        const sim::ParticipantView who[] = { { ea, posA }, { eb, posB } };

        // ---- 2. Тварь нападает на ближайшего, а не на «игрока» ----
        const ecs::Entity wolf = mobs::spawnMob(world, reg, mobs::MOB_WOLF,
                                                { posB.x + 3.f, (f32)F, posB.z });
        check(wolf.valid(), "волк на месте");
        if (wolf.valid()) {
            for (int i = 0; i < 60; ++i) mobs::updateMobs(world, reg, who, 1.f / 60.f);
            const auto* ai = reg.get<mobs::MobAI>(wolf);
            check(ai && ai->target == eb, "волк выбрал второго участника — того, кто рядом");
        }

        // ---- 3. Подбирает ближайший ----
        items::ItemStack st; st.itemId = items::ITEM_STONE; st.count = 3;
        items::spawnPickup(reg, posB + glm::vec3(0.5f, 0.1f, 0.f), st);
        std::vector<items::PickedUp> picked;
        for (int i = 0; i < 120; ++i)
            items::updatePickups(world, reg, who, 1.f / 60.f, &picked);
        const u32 gotB = reg.get<items::Inventory>(eb)->countOf(items::ITEM_STONE);
        const u32 gotA = reg.get<items::Inventory>(ea)->countOf(items::ITEM_STONE);
        std::snprintf(m, sizeof(m), "камень у второго участника: %u, у первого: %u", gotB, gotA);
        check(gotB == 3 && gotA == 0, m);
        check(!picked.empty() && picked[0].by == eb, "и подобравший назван по имени");

        // ---- 4. Тварь уходит, только когда далеко от всех ----
        {
            mobs::Spawner sp;
            world::DayCycle day;
            const ecs::Entity lone = mobs::spawnMob(world, reg, mobs::MOB_WOLF,
                                                    { posB.x - 4.f, (f32)F, posB.z + 4.f });
            for (int i = 0; i < 5; ++i) sp.update(world, nextTick(reg), who, day, SEED, 0.5f);
            check(lone.valid() && reg.alive(lone), "рядом со вторым участником тварь живёт");
            const sim::ParticipantView onlyA[] = { { ea, posA } };
            for (int i = 0; i < 5; ++i) sp.update(world, nextTick(reg), onlyA, day, SEED, 0.5f);
            // Первому до неё под сотню блоков — дальше круга ухода.
            check(!reg.alive(lone), "а вдали от всех уходит");
        }
    }
    jobs::gJobs.stop();

    // ---- 5. Игра отдаёт системам мира список участников ----
    {
        const std::string src = readSource("app/src/main/cpp/src/main.cpp");
        const std::string ws = readSource("app/src/main/cpp/src/game/world_session.cpp");
        check(ws.find("mobs::updateMobs(*world, registry, participants_, dt)") != std::string::npos &&
              ws.find("npc::updateNpcs(*world, registry, participants_, dayCycle, dt)") != std::string::npos &&
              ws.find("items::updatePickups(*world, registry, participants_, dt, &pickedUp_)")
                  != std::string::npos &&
              src.find("world->update(participantCenters_)") != std::string::npos,
              "ИИ, подбор и подгрузка мира получают всех участников");
        check(src.find("player->entity(), ppos") == std::string::npos,
              "и нигде — одного игрока с его положением");
    }
}

// ============================================================
// Контент в файлах TOML (DECISIONS Р8, Р11)
// ============================================================
bool g_contentLoaded = false;

void testContentFiles() {
    group("контент: файлы TOML игры и проверка схемы");
    check(g_contentLoaded, "файлы контента прочитаны без ошибок");

    // ---- Оружие: числа боя из файла, имена — для ссылок мобов ----
    {
        const auto& sword = combat::weapons().get(combat::WEAPON_IRON_SWORD);
        check(std::string(sword.name) == "Iron Sword" && sword.baseDamage == 8.f &&
              sword.reach == 2.4f && sword.guardFraction == 0.7f &&
              sword.shape == anim::AttackShape::Slash &&
              sword.style == combat::AttackStyle::Melee,
              "меч прочитан из content/weapons.toml");
        const auto& staff = combat::weapons().get(combat::WEAPON_FIRE_STAFF);
        check(staff.style == combat::AttackStyle::Magic &&
              staff.damageType == combat::DamageType::Fire &&
              staff.manaCost == 12.f && staff.projectileSpeed == 22.f &&
              staff.critMult == 1.8f,
              "посох огня — магия огнём, мана и скорость снаряда из файла");
        check(combat::weapons().get(combat::WEAPON_THROWING_KNIFE).thrown,
              "метательный нож летит сам");
        bool named = true;
        for (u16 i = 1; i < combat::WEAPON_COUNT; ++i)
            if (combat::weaponByName(combat::weapons().get(i).name) != i) named = false;
        check(named, "у каждого оружия своё имя, и по имени находится оно же");
    }
    {
        // Опечатка в поле и забытое оружие — ошибки загрузки.
        struct Mem : platform::Assets {
            std::string text;
            bool read(const char*, std::vector<u8>& out) const override {
                out.assign(text.begin(), text.end());
                return true;
            }
        } mem;
        mem.text = "[iron_sword]\nname = \"Iron Sword\"\nstyle = \"melee\"\n"
                   "damage = 8.0\nreach = 2.4\ndamgae = 3.0\n";
        data::Errors err;
        check(!combat::WeaponRegistry::load(mem, err), "файл с опечаткой не проходит");
        bool typo = false, missing = false;
        for (const std::string& e : err.list()) {
            if (e.find("damgae") != std::string::npos) typo = true;
            if (e.find("[fire_staff] не описано") != std::string::npos) missing = true;
        }
        check(typo && missing, "названы и неизвестное поле, и забытое оружие");

        const platform::DirAssets gameData({ "app/src/main/data" });
        data::Errors again;
        check(combat::WeaponRegistry::load(gameData, again), "настоящий файл оружия читается снова");
    }

    // ---- Предметы: из файла; блоки и оружие — по ключу и имени ----
    {
        const auto& R = items::items();
        const auto& axe = R.get(items::ITEM_IRON_AXE);
        check(std::string(axe.name) == "Iron Axe" && axe.value == 35 &&
              axe.maxDurability == 400 && axe.toolKind == world::Tool::Axe &&
              axe.toolTier == 3 && axe.payload.weaponId == combat::WEAPON_IRON_AXE,
              "железный топор прочитан из content/items.toml: оружие по имени и топор");
        const auto& anvil = R.get(items::ITEM_ANVIL);
        check(anvil.category == items::ItemCategory::Block &&
              anvil.payload.blockId == world::ANVIL && anvil.maxStack == 4 &&
              R.blockToItem(world::ANVIL) == items::ITEM_ANVIL,
              "наковальня — блок по ключу, добыча даёт её же");
        check(R.blockToItem(world::GRAVEL) == items::ITEM_FLINT &&
              R.blockToItem(world::TRUNK) == items::ITEM_WOOD &&
              R.blockToItem(world::CACTUS_CORE) == items::ITEM_CACTUS,
              "блоки без своего предмета дают чужой (also_from)");
        // Что добыл, то и поставишь (ROADMAP 3.5.9): блок, что виден
        // гранями, если и даёт предмет-блок, то себя самого. Чужой
        // предмет-блок — только у невидимых, их рисует модель (ствол,
        // сердцевина кактуса, вещи интерьера).
        std::string other;
        for (u32 b = 1; b < world::blocks().count(); ++b) {
            const world::BlockDef& def = world::blocks().get((u16)b);
            const u16 it = R.blockToItem((u16)b);
            if (def.isInvisible || it == items::ITEM_NONE) continue;
            const items::ItemDef& d = R.get(it);
            if (d.category == items::ItemCategory::Block && d.payload.blockId != b) {
                other += " ";
                other += world::blockKey((u16)b);
            }
        }
        check(other.empty(), ("видимый блок добывается собой, а не чужим блоком" +
                              (other.empty() ? std::string() : "; не так у:" + other)).c_str());
        const auto& ring = R.get(items::ITEM_GOLD_RING);
        check(ring.equipSlot == items::EquipSlot::Ring && ring.equip.crit == 0.05f &&
              ring.equip.maxHealth == 15.f && ring.maxDurability == 0,
              "кольцо: место на теле и прибавки из файла, не изнашивается");
        const auto& elixir = R.get(items::ITEM_ELIXIR_AGILITY);
        check(elixir.buffAttr == items::BuffAttr::Agility && elixir.buffAmount == 5 &&
              elixir.effectDuration == 60.f && elixir.maxStack == 8,
              "эликсир: атрибут, прибавка и время из файла");
        check(items::itemByKey("iron_sword") == items::ITEM_IRON_SWORD &&
              std::string(items::itemKey(items::ITEM_RUNE_FLAME)) == "rune_flame" &&
              items::itemByKey("no_such_item") == items::ITEM_NONE,
              "предмет находится по ключу, ключ — по предмету");
        check(world::blockByKey("iron_ore") == world::IRON_ORE &&
              world::blockByKey("air") == world::AIR &&
              std::string(world::blockKey(world::CACTUS_CORE)) == "cactus_core",
              "блок находится по ключу, воздух ключом не ищется");
    }
    {
        // Чужой блок, занятый блок в also_from и забытый предмет — ошибки.
        struct Mem : platform::Assets {
            std::string text;
            bool read(const char*, std::vector<u8>& out) const override {
                out.assign(text.begin(), text.end());
                return true;
            }
        } mem;
        mem.text = "[stone]\nname = \"Stone\"\nkind = \"block\"\nvalue = 1\n"
                   "block = \"marble\"\n"
                   "[dirt]\nname = \"Dirt\"\nkind = \"block\"\nvalue = 1\nblock = \"dirt\"\n"
                   "[flint]\nname = \"Flint\"\nkind = \"material\"\nvalue = 2\n"
                   "also_from = [\"dirt\"]\n";
        data::Errors err;
        check(!items::ItemRegistry::load(mem, err), "файл с ошибками предметов не проходит");
        bool block = false, taken = false, missing = false;
        for (const std::string& e : err.list()) {
            if (e.find("marble") != std::string::npos) block = true;
            if (e.find("уже даёт другой предмет") != std::string::npos) taken = true;
            if (e.find("[iron_sword] не описан") != std::string::npos) missing = true;
        }
        check(block && taken && missing,
              "названы чужой блок, занятый блок и забытый предмет");

        // За кого предмет идёт в рецептах: такого нет, сам за себя,
        // цепочка — ошибки.
        mem.text = "[stone]\nname = \"Stone\"\nkind = \"block\"\nvalue = 1\nblock = \"stone\"\n"
                   "craft_as = \"no_such_item\"\n"
                   "[dirt]\nname = \"Dirt\"\nkind = \"block\"\nvalue = 1\nblock = \"dirt\"\n"
                   "craft_as = \"dirt\"\n"
                   "[sand]\nname = \"Sand\"\nkind = \"block\"\nvalue = 1\nblock = \"sand\"\n"
                   "craft_as = \"snow\"\n"
                   "[snow]\nname = \"Snow\"\nkind = \"block\"\nvalue = 1\nblock = \"snow\"\n"
                   "craft_as = \"ice\"\n";
        data::Errors as;
        check(!items::ItemRegistry::load(mem, as), "файл с ошибками craft_as не проходит");
        bool unknown = false, self = false, chain = false;
        for (const std::string& e : as.list()) {
            if (e.find("no_such_item") != std::string::npos) unknown = true;
            if (e.find("за самого себя") != std::string::npos) self = true;
            if (e.find("цепочек нет") != std::string::npos) chain = true;
        }
        check(unknown && self && chain, "craft_as: названы чужой предмет, сам за себя и цепочка");

        const platform::DirAssets gameData({ "app/src/main/data" });
        data::Errors again;
        check(items::ItemRegistry::load(gameData, again), "настоящий файл предметов читается снова");
    }

    // ---- Рецепты: номер — место в файле, предметы — по ключу ----
    {
        const auto& R = crafting::recipes();
        const auto& sticks = R.get(1);
        check(R.count() == 57 && sticks.id == 1 && std::string(sticks.name) == "Sticks" &&
              sticks.output.itemId == items::ITEM_STICK && sticks.output.count == 4 &&
              sticks.tool == world::Tool::Axe && sticks.toolTier == 1 &&
              sticks.inputs.size() == 1 && sticks.inputs[0].itemId == items::ITEM_WOOD,
              "первый рецепт в файле — палки из полена топором");
        // Горн — и из камня, и из кирпича (решение автора 22 октября
        // 2026): кирпичу и кладке подземелья есть во что идти, дорога к
        // железу без покупок — через камень — остаётся.
        bool fromStone = false, fromBrick = false;
        for (const crafting::Recipe* r : R.findByOutput(items::ITEM_ANVIL))
            for (const crafting::RecipeIngredient& in : r->inputs) {
                if (in.itemId == items::ITEM_STONE && in.count == 12) fromStone = true;
                if (in.itemId == items::ITEM_BRICK && in.count == 8) fromBrick = true;
            }
        items::Inventory masonry;
        masonry.addItem(items::ITEM_DUNGEON_BRICK, 5);
        masonry.addItem(items::ITEM_BRICK, 3);
        check(fromStone && fromBrick && crafting::ingredientCount(masonry, items::ITEM_BRICK) == 8,
              "наковальня с горном — из камня или из кирпича; тёмная кладка идёт за кирпич");
        const crafting::Recipe* hatchet = nullptr;
        const crafting::Recipe* staff = nullptr;
        for (const auto& r : R.all()) {
            if (r.output.itemId == items::ITEM_FLINT_HATCHET) hatchet = &r;
            if (r.output.itemId == items::ITEM_FIRE_STAFF) staff = &r;
        }
        check(hatchet && hatchet->inputs.size() == 3 &&
              hatchet->inputs[0].itemId == items::ITEM_FLINT &&
              hatchet->inputs[1].itemId == items::ITEM_STICK && hatchet->inputs[1].count == 2 &&
              hatchet->inputs[2].itemId == items::ITEM_LEAVES,
              "ингредиенты — в порядке файла");
        check(staff && staff->station == crafting::StationType::Anvil &&
              staff->requiredLevel == 6 && staff->requiresCraftMaster,
              "посох огня: наковальня, шестой уровень, мастер ремесла");
    }
    // ---- Добыча: по ключу вида, предметы — по ключу ----
    {
        const auto& wolf = items::loot().get(mobs::MOB_WOLF).entries;
        check(wolf.size() == 3 && wolf[0].itemId == items::ITEM_LEATHER &&
              wolf[0].minCount == 1 && wolf[0].maxCount == 2 && wolf[0].chance == 0.8f,
              "добыча с волка прочитана из content/loot.toml");
        const auto& boss = items::loot().get(mobs::MOB_BOSS_HOLLOW).entries;
        // Сердце, золото и колокольчик — предмет с историей (ROADMAP 3.2.10).
        check(boss.size() == 3 && boss[0].itemId == items::ITEM_DEEP_HEART &&
              boss[0].chance == 1.f && boss[2].itemId == items::ITEM_HOLLOW_BELL &&
              boss[2].chance == 1.f,
              "с хозяина подземелья сердце и колокольчик падают всегда");
        // У ведьмы теперь свой раздел (аудит связности, 18 октября 2026):
        // прежде она была примером «вида без раздела» и не роняла ничего.
        const auto& witch = items::loot().get(mobs::MOB_WITCH).entries;
        check(witch.size() == 4 && witch[0].itemId == items::ITEM_CLOTH,
              "добыча с ведьмы прочитана из content/loot.toml");
    }
    // ---- Починка: из content/recipes.toml, не из кода (Р8; аудит связности §3.9) ----
    {
        struct Want { u16 item, with, cost; crafting::StationType at; };
        using crafting::StationType;
        const Want want[] = {
            { items::ITEM_FLINT_HATCHET,   items::ITEM_FLINT,      1, StationType::None },
            { items::ITEM_WOODEN_SHOVEL,   items::ITEM_PLANK,      1, StationType::None },
            { items::ITEM_STONE_PICKAXE,   items::ITEM_STONE,      2, StationType::None },
            { items::ITEM_IRON_SWORD,      items::ITEM_IRON_INGOT, 2, StationType::Anvil },
            { items::ITEM_HUNTER_KNIFE,    items::ITEM_IRON_INGOT, 1, StationType::Anvil },
            { items::ITEM_HUNTING_BOW,     items::ITEM_WOOD,       1, StationType::Workbench },
            { items::ITEM_HEAVY_CROSSBOW,  items::ITEM_IRON_INGOT, 2, StationType::Workbench },
            { items::ITEM_ARCANE_BRACER,   items::ITEM_GOLD_INGOT, 3, StationType::Anvil },
            { items::ITEM_LEATHER_TUNIC,   items::ITEM_LEATHER,    3, StationType::Workbench },
            { items::ITEM_IRON_CHESTPLATE, items::ITEM_IRON_INGOT, 3, StationType::Anvil },
        };
        bool same = true;
        for (const Want& w : want) {
            const crafting::RepairRule r = crafting::repairRuleFor(w.item);
            if (r.material != w.with || r.fullCost != w.cost || r.station != w.at) same = false;
        }
        u32 rules = 0;
        for (u16 id = 1; id < items::ITEM_MAX_DEFS; ++id)
            rules += crafting::repairRuleFor(id).material != items::ITEM_NONE;
        char m[160];
        std::snprintf(m, sizeof(m), "починка прочитана из content/recipes.toml: %u записей, "
                      "образцы сходятся с прежней таблицей", rules);
        check(same && rules == 27, m);
    }
    {
        struct Mem : platform::Assets {
            std::string text;
            bool read(const char* path, std::vector<u8>& out) const override {
                out.assign(text.begin(), text.end());
                (void)path;
                return true;
            }
        } mem;
        mem.text = "[[recipe]]\nname = \"X\"\ninputs = { mithril = 1, wood = 0 }\n"
                   "output = \"stick\"\n";
        data::Errors err;
        check(!crafting::RecipeRegistry::load(mem, err), "рецепт с ошибками не проходит");
        bool item = false, zero = false;
        for (const std::string& e : err.list()) {
            if (e.find("mithril") != std::string::npos) item = true;
            if (e.find("[recipe 1.inputs] wood") != std::string::npos) zero = true;
        }
        check(item && zero, "названы чужой предмет и пустое количество — с номером рецепта");

        // Основа и то, что идёт за неё наравне (craft_as), — не в одном
        // рецепте: счёт у них общий.
        mem.text = "[[recipe]]\nname = \"Y\"\ninputs = { stone = 1, basalt = 1 }\n"
                   "output = \"stick\"\n";
        data::Errors same;
        check(!crafting::RecipeRegistry::load(mem, same), "рецепт с основой и её заменой не проходит");
        bool one = false;
        for (const std::string& e : same.list())
            if (e.find("это один вход") != std::string::npos) one = true;
        check(one, "назван вход, что идёт за другой вход того же рецепта");

        // Работа руками (work) — только у рецепта без станка: у станка
        // слышен станок; незнакомая работа — ошибка.
        mem.text = "[[recipe]]\nname = \"Z\"\nstation = \"workbench\"\nwork = \"hew\"\n"
                   "inputs = { wood = 1 }\noutput = \"stick\"\n"
                   "[[recipe]]\nname = \"W\"\nwork = \"juggle\"\ninputs = { wood = 1 }\noutput = \"stick\"\n";
        data::Errors werr;
        check(!crafting::RecipeRegistry::load(mem, werr), "рецепт с чужой работой не проходит");
        bool wStation = false, wName = false;
        for (const std::string& e : werr.list()) {
            if (e.find("[recipe 1] work") != std::string::npos) wStation = true;
            if (e.find("[recipe 2] work") != std::string::npos) wName = true;
        }
        check(wStation && wName, "названы работа руками у станка и незнакомая работа");

        // Починка — записями [[repair]] того же файла: чужой предмет,
        // предмет без износа, пустая цена, вторая запись на тот же
        // предмет и чужая станция названы каждая.
        mem.text = "[[repair]]\nitem = \"mithril_sword\"\nwith = \"flint\"\ncost = 1\n"
                   "[[repair]]\nitem = \"stick\"\nwith = \"flint\"\ncost = 1\n"
                   "[[repair]]\nitem = \"iron_sword\"\nwith = \"iron_ingot\"\ncost = 0\n"
                   "[[repair]]\nitem = \"flint_hatchet\"\nwith = \"flint\"\ncost = 1\n"
                   "[[repair]]\nitem = \"flint_hatchet\"\nwith = \"stone\"\ncost = 1\n"
                   "[[repair]]\nitem = \"iron_axe\"\nwith = \"iron_ingot\"\ncost = 2\nstation = \"forge\"\n";
        data::Errors rerr;
        check(!crafting::RecipeRegistry::load(mem, rerr), "починка с ошибками не проходит");
        bool rItem = false, rWear = false, rCost = false, rTwice = false, rStation = false;
        for (const std::string& e : rerr.list()) {
            if (e.find("[repair 1] item") != std::string::npos) rItem = true;
            if (e.find("[repair 2] item") != std::string::npos && e.find("не изнашивается") != std::string::npos) rWear = true;
            if (e.find("[repair 3] cost") != std::string::npos) rCost = true;
            if (e.find("[repair 5] item") != std::string::npos && e.find("уже чинится") != std::string::npos) rTwice = true;
            if (e.find("[repair 6] station") != std::string::npos) rStation = true;
        }
        check(rItem && rWear && rCost && rTwice && rStation,
              "названы чужой предмет, предмет без износа, пустая цена, вторая запись и чужая станция");
        check(crafting::repairRuleFor(items::ITEM_FLINT_HATCHET).material == items::ITEM_FLINT &&
              crafting::repairRuleFor(items::ITEM_IRON_SWORD).material == items::ITEM_NONE &&
              crafting::repairRuleFor(items::ITEM_STICK).material == items::ITEM_NONE &&
              crafting::repairRuleFor(items::ITEM_IRON_AXE).material == items::ITEM_NONE,
              "чинится только по верной записи, первая из двух — в силе");

        mem.text = "[dragon]\ndrops = [ { item = \"bone\" } ]\n"
                   "[wolf]\ndrops = [ { item = \"bone\", chance = 1.5 } ]\n";
        data::Errors lerr;
        check(!items::LootRegistry::load(mem, lerr), "добыча с ошибками не проходит");
        bool mob = false, chance = false;
        for (const std::string& e : lerr.list()) {
            if (e.find("dragon") != std::string::npos) mob = true;
            if (e.find("[wolf.drops 1] chance") != std::string::npos) chance = true;
        }
        check(mob && chance, "названы чужой вид и невозможный шанс");

        // Запись добычи: отрицательный min — ошибка на min (в u16 он стал
        // бы 65535 и прошёл бы); max сверх предела стопки — на max; без
        // max — ровно min; у каждой ошибки — одно сообщение.
        mem.text = "[wolf]\ndrops = [ { item = \"bone\", min = -2 }, { item = \"bone\", min = 2, max = 70000 },"
                   " { item = \"bone\", min = 3 }, { item = \"\" }, { item = \"bone\", min = 70000 } ]\n";
        data::Errors cerr;
        check(!items::LootRegistry::load(mem, cerr), "добыча с плохими числами не проходит");
        // Пустое имя предмета — ошибка на item (проходило молча); min
        // сверх предела без max — на min, а не на max, которого в записи
        // нет (проверяющий #184).
        u32 minErr = 0, maxErr = 0, emptyErr = 0, bigMin = 0, other = 0;
        for (const std::string& e : cerr.list()) {
            if (e.find("[wolf.drops 1] min") != std::string::npos) ++minErr;
            else if (e.find("[wolf.drops 2] max") != std::string::npos) ++maxErr;
            else if (e.find("[wolf.drops 4] item") != std::string::npos) ++emptyErr;
            else if (e.find("[wolf.drops 5] min") != std::string::npos) ++bigMin;
            else ++other;
        }
        char m[200];
        std::snprintf(m, sizeof(m), "ошибки записи добычи: на min — %u, на max — %u, пустой item — %u, "
                      "большой min — %u, прочих — %u", minErr, maxErr, emptyErr, bigMin, other);
        check(minErr == 1 && maxErr == 1 && emptyErr == 1 && bigMin == 1 && other == 0, m);
        const items::LootTable& wl = items::loot().get(mobs::MOB_WOLF);
        check(wl.entries.size() == 5 && wl.entries[2].minCount == 3 && wl.entries[2].maxCount == 3,
              "без max — ровно min");

        const platform::DirAssets gameData({ "app/src/main/data" });
        data::Errors again;
        check(crafting::RecipeRegistry::load(gameData, again) &&
              items::LootRegistry::load(gameData, again),
              "настоящие файлы рецептов и добычи читаются снова");
    }

    // ---- Диалоги и сюжет ----
    {
        bool every = true;
        for (u16 i = 1; i < npc::NPC_COUNT; ++i)
            if (npc::dialogues().get(npc::npcRegistry().get(i).dialogueRoot).nodes.empty())
                every = false;
        check(every, "у каждого жителя из npcs.toml есть свой диалог в dialogues.toml");
        const auto& guard = npc::dialogues().get("guard");
        check(guard.rootNodeId == 1 && guard.nodes.size() == 2 &&
              guard.nodes[0].choices.size() == 2 &&
              guard.nodes[0].choices[0].nextNodeId == 2 &&
              guard.nodes[0].choices[1].action == npc::DialogueAction::EndDialogue,
              "разговор стражника: переходы и действия из файла");
        check(npc::dialogues().get("healer").nodes[0].choices[0].action ==
              npc::DialogueAction::Heal, "целитель лечит выбором из файла");

        check(quests::storyChapterCount() == 8, "в цепочке восемь глав из content/story.toml");
        const auto& castle = quests::storyChapter(7);
        check(castle.goal == quests::StoryGoal::Castle && castle.type == quests::QuestType::Explore &&
              castle.rewards.xp == 6000 && castle.rewards.gold == 420 &&
              castle.rewards.reputationDelta == 28 &&
              castle.difficulty == quests::QuestDifficulty::Epic,
              "последняя глава: замок, награда и сложность из файла");
        check(quests::storyChapter(3).type == quests::QuestType::Treasure &&
              quests::storyChapter(1).type == quests::QuestType::Explore &&
              quests::storyChapter(2).goal == quests::StoryGoal::Watchtower &&
              quests::storyChapter(2).type == quests::QuestType::Explore &&
              quests::storyChapter(4).type == quests::QuestType::Kill &&
              quests::storyChapter(5).goal == quests::StoryGoal::Dungeon &&
              quests::storyChapter(5).type == quests::QuestType::Kill,
              "вид задания следует из цели главы");
        check(std::string(quests::storyChapter(1).text).find("next village and") !=
              std::string::npos, "перенос строки в тексте главы не рвёт слова");
        // С3 (решение автора 18 октября 2026): первая — по нужде деревни,
        // каждую сдают раздатчику и слышат ответ, подземелье освобождает.
        const auto& need = quests::storyChapter(0);
        bool variants = true;
        for (u32 v = 0; v < (u32)quests::StoryNeed::Count; ++v)
            variants = variants && need.needTitle[v] && need.needTitle[v][0] && need.needText[v] &&
                       need.needText[v][0];
        check(need.goal == quests::StoryGoal::Need && need.type == quests::QuestType::Collect &&
                  !need.needItems.empty() && variants,
              "первая глава — нужда: что можно попросить и слова на каждый исход");
        bool replies = true;
        u32 freeing = 0;
        for (u8 i = 0; i < quests::storyChapterCount(); ++i) {
            replies = replies && quests::storyChapter(i).reply[0] != '\0';
            freeing += quests::storyChapter(i).freesVillage;
        }
        check(replies, "у каждой главы — ответ раздатчика на сдачу");
        check(freeing == 1 && quests::storyChapter(5).freesVillage,
              "деревню освобождает одна глава — подземелье, последняя в срезе");
    }
    {
        struct Mem : platform::Assets {
            std::string text;
            bool read(const char*, std::vector<u8>& out) const override {
                out.assign(text.begin(), text.end());
                return true;
            }
        } mem;
        mem.text = "[x]\n[[x.node]]\nid = 1\ntext = \"Hi\"\n"
                   "choices = [ { text = \"Go\", next = 7 } ]\n";
        data::Errors err;
        check(!npc::DialogueRegistry::load(mem, err) && err.count() == 1 &&
              err.list()[0].find("узлу 7") != std::string::npos,
              "переход к узлу, которого нет, — ошибка");
        mem.text = "[[chapter]]\ntitle = \"T\"\ntext = \"X\"\ngoal = \"moon\"\n"
                   "difficulty = \"easy\"\nxp = 1\ngold = 1\nreputation = 1\n";
        data::Errors serr;
        check(!quests::loadStory(mem, serr) && !serr.ok(), "глава с чужой целью не проходит");

        const platform::DirAssets gameData({ "app/src/main/data" });
        data::Errors again;
        check(npc::DialogueRegistry::load(gameData, again) && quests::loadStory(gameData, again),
              "настоящие файлы диалогов и сюжета читаются снова");
    }

    // ---- Мобы и жители: всё из файла, и файл проверяется целиком ----
    {
        const auto& wolf = mobs::mobRegistry().get(mobs::MOB_WOLF);
        check(std::string(wolf.name) == "Wolf" && wolf.maxHealth == 14.f &&
              wolf.windupTime == 0.30f && wolf.dayActive &&
              wolf.attackShape == anim::AttackShape::Bite,
              "волк прочитан из content/mobs.toml");
        const auto& boss = mobs::mobRegistry().get(mobs::MOB_BOSS_WARDEN);
        check(boss.isBoss && boss.phaseCount == 3 && boss.slamRadius == 5.f &&
              boss.weaponId == combat::WEAPON_IRON_AXE,
              "босс — с фазами, ударом по площади и оружием по имени");
        bool all = true;
        for (u16 i = 1; i < mobs::MOB_COUNT; ++i) {
            const auto& d = mobs::mobRegistry().get(i);
            if (!d.name[0] || d.maxHealth <= 0.f || d.bodyHeight <= 0.f) all = false;
        }
        check(all, "описан каждый вид из MobId");

        const auto& guard = npc::npcRegistry().get(npc::NPC_GUARD);
        check(std::string(guard.name) == "Guard" && guard.defender &&
              guard.weaponId == combat::WEAPON_IRON_SWORD &&
              guard.faction == factions::FactionId::Villagers &&
              guard.bodyColor == 0x465A82FFu && std::string(guard.dialogueRoot) == "guard",
              "стражник прочитан из content/npcs.toml: оружие по имени, цвет, диалог");
        bool allNpc = true;
        for (u16 i = 1; i < npc::NPC_COUNT; ++i) {
            const auto& d = npc::npcRegistry().get(i);
            if (!d.name[0] || !d.dialogueRoot[0] || d.maxHealth <= 0.f) allNpc = false;
        }
        check(allNpc, "описан каждый вид из NpcTypeId");
    }
    {
        // Неизвестный вид и забытый вид — ошибки загрузки.
        struct Mem : platform::Assets {
            std::string text;
            bool read(const char*, std::vector<u8>& out) const override {
                out.assign(text.begin(), text.end());
                return true;
            }
        } mem;
        mem.text = "[dragon]\nname = \"Dragon\"\n";
        data::Errors err;
        check(!mobs::MobRegistry::load(mem, err), "файл с чужим видом не проходит");
        bool unknown = false, missing = false;
        for (const std::string& e : err.list()) {
            if (e.find("[dragon]") != std::string::npos || e.find("dragon") != std::string::npos)
                unknown = true;
            if (e.find("[wolf] не описан") != std::string::npos) missing = true;
        }
        check(unknown && missing, "названы и чужой вид, и забытый");

        // Вернуть настоящие описания: реестр общий для всех проверок.
        const platform::DirAssets gameData({ "app/src/main/data" });
        data::Errors again;
        check(mobs::MobRegistry::load(gameData, again), "настоящий файл читается снова");
    }
}
