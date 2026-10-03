/**
 * @file input.cpp
 * @brief Платформа: имена клавиш клавиатуры.
 */
#include "input.h"
#include <cstring>

namespace platform {

namespace {

/// Имена — латиницей и без пробелов: ими клавиши пишутся в файл
/// настроек, и тот же файл читается на любой раскладке и любом языке.
constexpr const char* NAMES[] = {
    "?",
    "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
    "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z",
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
    "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12",
    "Esc", "Tab", "Enter", "Backspace", "Space", "Delete",
    "LShift", "RShift", "LCtrl", "RCtrl", "LAlt", "RAlt",
    "Up", "Down", "Left", "Right",
};
static_assert(sizeof(NAMES) / sizeof(NAMES[0]) == (usize)KeyCode::Count,
              "у каждой клавиши — имя");

} // namespace

const char* keyCodeName(KeyCode k) {
    const usize i = (usize)k;
    return i < (usize)KeyCode::Count ? NAMES[i] : NAMES[0];
}

KeyCode keyCodeByName(const char* name) {
    if (!name || !*name) return KeyCode::Unknown;
    for (usize i = 1; i < (usize)KeyCode::Count; ++i)
        if (std::strcmp(NAMES[i], name) == 0) return (KeyCode)i;
    return KeyCode::Unknown;
}

} // namespace platform
