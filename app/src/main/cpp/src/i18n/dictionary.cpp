/**
 * @file dictionary.cpp
 * @brief Перевод: механизм движка.
 */
#include "dictionary.h"
#include <cstdarg>
#include <cstdio>

namespace i18n {

const char* Dictionary::translate(const char* english) const {
    if (!english) return "";
    // Английский — язык исходника: словаря нет, и искать нечего.
    if (map_.empty()) return english;
    const auto it = map_.find(english);
    return it == map_.end() ? english : it->second;
}

const char* formatRotating(const char* tmpl, va_list args) {
    static char buf[2][256];
    static int  toggle = 0;
    char* target = buf[toggle];
    toggle = 1 - toggle;
    std::vsnprintf(target, sizeof(buf[0]), tmpl ? tmpl : "", args);
    return target;
}

} // namespace i18n
