// ============================================================
// tools/hostcheck/check.h — каркас проверок: группы, счёт, итог.
//
// Общий у проверок движка (engine_tests.cpp) и игры (tests_*.cpp).
// Проверки игры — несколько единиц трансляции, а счёт у программы
// один: состояние — inline-переменные, одно на программу.
// ============================================================
#pragma once
#include <cstdio>
#include <string>

inline int g_failed = 0;
inline int g_total  = 0;
inline const char* g_group = "";

inline void group(const char* name) {
    g_group = name;
    std::printf("\n  %s\n", name);
}

inline void check(bool cond, const char* what) {
    ++g_total;
    if (cond) {
        std::printf("    ok   %s\n", what);
    } else {
        ++g_failed;
        std::printf("    FAIL %s  [%s]\n", what, g_group);
    }
}

/// Итог прогона. Возвращает код выхода: 0, только если прошло всё.
inline int summary() {
    std::printf("\n  итог: %d из %d проверок пройдено\n", g_total - g_failed, g_total);
    if (g_failed) {
        std::printf("  ПРОВАЛЕНО: %d\n", g_failed);
        return 1;
    }
    std::printf("  все проверки пройдены\n");
    return 0;
}

// ------------------------------------------------------------
// Часть договоров о работе с Vulkan проверяется по исходному
// тексту: настоящего VkDevice на хосте нет, а заглушки не выделяют
// памяти и ничего не синхронизируют. Читаем файл целиком; пустая
// строка означает «запустили не из корня проекта».
// ------------------------------------------------------------
inline std::string readSource(const char* path) {
    std::FILE* f = std::fopen(path, "rb");
    if (!f) return {};
    std::string out;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
    std::fclose(f);
    return out;
}
