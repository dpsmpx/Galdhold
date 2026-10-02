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
// ============================================================
#include "core/crashlog.h"
#include "core/file_io.h"
#include "config/settings.h"
#include "save/save_file.h"
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "../hostcheck/check.h"

int main() {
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
        crash::init("WinCheck", base.c_str(), nullptr);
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

    return summary();
}
