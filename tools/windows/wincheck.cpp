// ============================================================
// tools/windows/wincheck.cpp — системный слой Windows под Wine.
//
// Кадры сборки Windows здесь не нарисовать: Vulkan Wine нужен
// графический драйвер, а поверхности без экрана он не даёт. Но
// главное, что ломается только на Windows, — файлы: rename там не
// заменяет существующий файл (сохранение записалось бы один раз), а
// узкие функции CRT не понимают путь UTF-8 (каталог данных
// пользователя с кириллицей). Это проверяется настоящим кодом игры —
// core/file_io, настройки, файл сохранения, журнал, — собранным под
// Windows и запущенным под Wine (tools/windows/check.sh, CI).
//
// Сюда же — предел кадров (свой таймер Windows) и приоритет воркеров.
// Шага системного таймера в 15,6 мс у Wine нет: прежний sleep_for здесь
// тоже прошёл бы, — проверяется, что таймер Windows ждёт ровно и не
// просыпается раньше срока. Рывки на настоящей Windows — приёмка W9.
// ============================================================
#include "core/crashlog.h"
#include "core/file_io.h"
#include "core/frame_pacer.h"
#include "core/job_system.h"
#include "config/settings.h"
#include "save/save_file.h"
#include "ui/logo_icon.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "../hostcheck/check.h"

/// Нарочное падение для проверки пути отчёта (check.sh, группа
/// «падение»): tools/symbolize.sh обязан назвать эту функцию по отчёту.
/// noinline — иначе имени в символах не останется.
__attribute__((noinline)) void crashProbeTarget(volatile int* where) {
    *where = 42;   // ACCESS_VIOLATION: запись по нулевому адресу
}

/// `wincheck.exe --crash`: журнал выключен, как у игрока по умолчанию;
/// отчёт обязан появиться всё равно — в каталоге с кириллицей
/// (CRASH_DIR; из argv его не передать: доводы командной строки MinGW —
/// в кодировке системы, Н39), с коммитом сборки, местом и стеком.
static const char* CRASH_DIR = "wincheck-данные/Падение";

static int crashProbe(const char* dir) {
    sys::makeDirs(dir);
    crash::init("WinCheck", dir, "проба-сборки");
    crash::setEnabled(false);
    crash::step("нарочное падение");
    volatile int* null = nullptr;
    crashProbeTarget(null);
    return 0;   // сюда не доходит
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--crash") return crashProbe(CRASH_DIR);

    const std::string base = "wincheck-данные/Борис/AppData";
    sys::makeDirs(base.c_str());

    group("file_io: подмена, кириллица, каталоги");
    check(sys::isDir(base.c_str()), "makeDirs создал цепочку с кириллицей");
    const std::string path = base + "/сохранение.dat";
    const std::string tmp  = path + ".tmp";
    bool replaced = true;
    for (int round = 0; round < 3; ++round) {
        std::FILE* f = sys::openFile(tmp.c_str(), "wb");
        if (!f) { replaced = false; break; }
        std::fprintf(f, "запись %d", round);
        const bool flushed = sys::flushToDisk(f);
        std::fclose(f);
        replaced = replaced && flushed && sys::replaceFile(tmp.c_str(), path.c_str());
    }
    check(replaced, "replaceFile поверх существующего — три раза подряд");
    char buf[32] = {};
    if (std::FILE* f = sys::openFile(path.c_str(), "rb")) {
        std::fread(buf, 1, sizeof(buf) - 1, f);
        std::fclose(f);
    }
    check(std::string(buf) == "запись 2", "в файле — последняя запись");
    std::vector<std::string> names;
    check(sys::listDir(base.c_str(), names) && names.size() == 1 && names[0] == "сохранение.dat",
          "listDir отдаёт имя в UTF-8");
    check(sys::removeFile(path.c_str()), "removeFile");

    group("одна копия: замок каталога данных (Н15)");
    {
        const std::string lock = base + "/instance.lock";
        check(sys::holdExclusive(lock.c_str()) == sys::Hold::Held, "первая копия берёт замок");
        check(sys::holdExclusive(lock.c_str()) == sys::Hold::Busy,
              "вторая — видит, что он занят (совместного доступа нет)");
    }

    group("настройки: запись дважды и чтение");
    {
        const std::string cfg = base + "/settings.cfg";
        config::Settings a;
        a.masterVolume = 0.25f;
        check(a.save(cfg), "первая запись настроек");
        a.masterVolume = 0.5f;
        check(a.save(cfg), "вторая запись поверх первой");
        config::Settings b;
        check(b.load(cfg) && std::fabs(b.masterVolume - 0.5f) < 1e-3f,
              "читается вторая запись");
        check(!sys::isFile((cfg + ".tmp").c_str()), "временного файла не осталось");
        sys::removeFile(cfg.c_str());
    }

    group("файл сохранения: запись дважды, zlib, контрольная сумма");
    {
        const std::string save = base + "/мир.vxp";
        save::SaveFileHeader h;
        h.version = 7;
        h.seed = 42;
        std::vector<u8> body(5000);
        for (usize i = 0; i < body.size(); ++i) body[i] = (u8)(i * 7);
        check(save::writeSaveFile(save, h, body) == save::SaveStatus::Ok, "первая запись");
        body[0] = 99;
        check(save::writeSaveFile(save, h, body) == save::SaveStatus::Ok, "вторая запись поверх");
        save::SaveFileHeader back;
        std::vector<u8> got;
        check(save::readSaveFile(save, 7, back, got) == save::SaveStatus::Ok &&
              got == body && back.seed == 42, "читается вторая запись целиком");
        sys::removeFile(save.c_str());
    }

    group("журнал: файл в каталоге с кириллицей");
    {
        crash::init("WinCheck", base.c_str());
        crash::setEnabled(true);
        crash::write('I', "строка журнала");
        const std::string log = base + "/wincheck.log";
        check(sys::isFile(log.c_str()), "файл журнала создан");
        char line[4096] = {};
        if (std::FILE* f = sys::openFile(log.c_str(), "rb")) {
            std::fread(line, 1, sizeof(line) - 1, f);
            std::fclose(f);
        }
        check(std::string(line).find("строка журнала") != std::string::npos,
              "строка дошла до файла");
    }

    group("предел кадров: таймер Windows");
    {
        // 60 кадров, работа кадра — ноль: всё время кадра — ожидание.
        // Меряется опоздание против сетки сроков, а не длина кадра:
        // после опоздавшего кадра следующий по сетке и должен быть
        // короче. Шаг 15,6 мс дал бы опоздание в среднем мс на семь;
        // нагрузка на машину проверки — редкие большие, но не медиану.
        using clock = std::chrono::steady_clock;
        const double period = 1000.0 / 60.0;
        core::FramePacer pacer;
        pacer.setCap(60);
        pacer.wait();   // первый срок — «сейчас», сетка начинается с него
        const auto t0 = clock::now();
        std::vector<double> late;
        for (int i = 1; i <= 60; ++i) {
            pacer.wait();
            const double t = std::chrono::duration<double, std::milli>(clock::now() - t0).count();
            late.push_back(t - i * period);
        }
        const double mean = (late.back() + 60 * period) / 60.0;
        std::vector<double> sorted = late;
        std::sort(sorted.begin(), sorted.end());
        const double median = sorted[sorted.size() / 2];
        std::printf("    опоздание: медиана %.2f мс, наибольшее %.2f, наименьшее %.2f; "
                    "кадр в среднем %.2f мс\n", median, sorted.back(), sorted.front(), mean);
        check(sorted.front() > -1.0, "раньше срока никто не проснулся");
        check(median < 2.0, "медиана опоздания — меньше 2 мс");
        check(std::fabs(mean - period) < 0.5, "в среднем — 16,67 мс на кадр");
    }

    group("воркеры уступают поток отрисовки");
    {
        jobs::JobSystem js;
        js.start(2);
        std::atomic<int> prio{THREAD_PRIORITY_ERROR_RETURN};
        jobs::Counter done;
        js.submit(&done, [](void* p) {
            static_cast<std::atomic<int>*>(p)->store(GetThreadPriority(GetCurrentThread()));
        }, &prio);
        done.wait();
        js.stop();
        check(prio.load() == THREAD_PRIORITY_BELOW_NORMAL,
              "воркер — ниже обычного (THREAD_PRIORITY_BELOW_NORMAL)");
        check(GetThreadPriority(GetCurrentThread()) == THREAD_PRIORITY_NORMAL,
              "поток, который их запустил, — обычный");
    }

    // Значок окна (решение автора 12 октября 2026): игра рисует его из
    // вектора логотипа и отдаёт SDL, а SDL делает из пикселей значок
    // Windows (CreateIconIndirect). Здесь — тот же путь без окна: наши
    // пиксели Windows принимает как значок нужного размера, с альфой.
    group("значок окна: из вектора логотипа в значок Windows");
    for (int size : { 32, 64, 256 }) {
        std::vector<u8> rgba;
        ui::drawLogoIcon(size, rgba);
        BITMAPV5HEADER bh = {};
        bh.bV5Size = sizeof(bh);
        bh.bV5Width = size;
        bh.bV5Height = -size;   // строки сверху вниз
        bh.bV5Planes = 1;
        bh.bV5BitCount = 32;
        bh.bV5Compression = BI_BITFIELDS;
        bh.bV5RedMask = 0x00FF0000;
        bh.bV5GreenMask = 0x0000FF00;
        bh.bV5BlueMask = 0x000000FF;
        bh.bV5AlphaMask = 0xFF000000;
        void* bits = nullptr;
        HDC dc = GetDC(nullptr);
        HBITMAP color = CreateDIBSection(dc, (BITMAPINFO*)&bh, DIB_RGB_COLORS, &bits, nullptr, 0);
        ReleaseDC(nullptr, dc);
        HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
        bool made = false, sized = false;
        if (color && mask && bits && rgba.size() == (size_t)size * size * 4) {
            u8* out = (u8*)bits;
            for (size_t i = 0; i < (size_t)size * size; ++i) {
                out[i * 4 + 0] = rgba[i * 4 + 2];
                out[i * 4 + 1] = rgba[i * 4 + 1];
                out[i * 4 + 2] = rgba[i * 4 + 0];
                out[i * 4 + 3] = rgba[i * 4 + 3];
            }
            ICONINFO ii = {};
            ii.fIcon = TRUE;
            ii.hbmColor = color;
            ii.hbmMask = mask;
            if (HICON icon = CreateIconIndirect(&ii)) {
                made = true;
                ICONINFO got = {};
                if (GetIconInfo(icon, &got)) {
                    BITMAP bm = {};
                    if (got.hbmColor && GetObject(got.hbmColor, sizeof(bm), &bm))
                        sized = bm.bmWidth == size && bm.bmHeight == size;
                    if (got.hbmColor) DeleteObject(got.hbmColor);
                    if (got.hbmMask) DeleteObject(got.hbmMask);
                }
                DestroyIcon(icon);
            }
        }
        if (color) DeleteObject(color);
        if (mask) DeleteObject(mask);
        char m[96];
        std::snprintf(m, sizeof(m), "значок %dx%d — значок Windows того же размера", size, size);
        check(made && sized, m);
    }

    return summary();
}
