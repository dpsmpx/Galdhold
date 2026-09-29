/**
 * @file dictionary.h
 * @brief Перевод: механизм движка, строки — у потребителя.
 *
 * Текст в коде и в файлах контента пишется по-английски, и английский
 * служит ключом: перевод — это словарь «английский → язык игрока».
 * Движок даёт словарь и форматирование, а какие в нём пары и откуда
 * они берутся (сейчас — из таблиц игры, дальше — из файлов по языкам),
 * решает потребитель (DECISIONS, раздел 4).
 */
#pragma once
#include "../core/types.h"
#include <cstdarg>
#include <string>
#include <unordered_map>

namespace i18n {

class Dictionary {
public:
    void clear() { map_.clear(); }
    void reserve(usize n) { map_.reserve(n); }
    bool empty() const { return map_.empty(); }

    /// Пара «английский → перевод». Строки перевода живут у того, кто
    /// их положил: словарь хранит указатель, а не копию.
    void add(const char* english, const char* translated) { map_[english] = translated; }

    /// Перевод; нет в словаре — английский как есть: непереведённая
    /// строка лучше пустой.
    const char* translate(const char* english) const;

private:
    std::unordered_map<std::string, const char*> map_;
};

/// printf по шаблону в один из двух чередующихся буферов: вызывающий
/// вправе держать две готовые строки разом — скажем, название задания
/// и его описание.
const char* formatRotating(const char* tmpl, va_list args);

} // namespace i18n
