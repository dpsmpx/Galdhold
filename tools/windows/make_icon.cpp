// Значок файла Galdhold.exe (решение автора 25 октября 2026,
// docs/direction/DECISIONS.md, история): тот же вектор монограммы, что
// значок запуска Android и значок окна, — в файл .ico для ресурсов
// программы. Собирается и запускается на машине сборки
// (tools/windows/build.sh); .ico ложится в build/, в репозитории растра
// нет (CLAUDE.md, «Защита проекта»).
//
//   make_icon <путь к .ico>
#include "ui/logo_icon.h"
#include <cstdio>
#include <vector>

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "make_icon: нужен путь к .ico\n");
        return 2;
    }
    std::vector<u8> ico;
    ui::encodeLogoIco(ico);
    std::FILE* f = std::fopen(argv[1], "wb");
    if (!f) {
        std::fprintf(stderr, "make_icon: не открылся %s\n", argv[1]);
        return 1;
    }
    const bool ok = std::fwrite(ico.data(), 1, ico.size(), f) == ico.size();
    return std::fclose(f) == 0 && ok ? 0 : 1;
}
