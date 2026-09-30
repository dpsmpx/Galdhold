/**
 * @file toml.h
 * @brief Файлы данных: разбор TOML и проверка по схеме (DECISIONS Р8, Р11).
 *
 * Контент игры описывается файлами TOML: что такое вещи — в файлах,
 * где и как они появляются — в коде генераторов. Движок даёт разбор и
 * проверку, схемы — у игры: каждый реестр читает свою таблицу и сам
 * решает, какие поля обязательны.
 *
 * Разбор — библиотекой toml++, и собирается он в одной единице
 * трансляции (toml.cpp): остальной код видит только эту обёртку, и
 * заголовки библиотеки не тянутся в каждый файл.
 *
 * Ошибки не бросаются и не роняют игру. Они копятся в Errors с
 * указанием файла, строки и поля — «mobs.toml:12: [wolf] max_health:
 * ожидалось число», — и загрузчик контента решает, что с ними делать.
 * Поле, которого схема не знает, — тоже ошибка: опечатка в имени поля
 * иначе молча оставила бы значение по умолчанию.
 */
#pragma once
#include "../core/types.h"
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace platform { class Assets; }

namespace data {

/// Накопленные ошибки разбора и проверки.
class Errors {
public:
    void add(std::string message) { list_.push_back(std::move(message)); }
    bool ok() const { return list_.empty(); }
    usize count() const { return list_.size(); }
    const std::vector<std::string>& list() const { return list_; }
    /// Все — в журнал. Возвращает ok().
    bool report(const char* what) const;

private:
    std::vector<std::string> list_;
};

class Table;

/// Разобранный файл TOML.
class Document {
public:
    Document();
    ~Document();
    Document(Document&&) noexcept;
    Document& operator=(Document&&) noexcept;
    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;

    /// Разобрать текст. `name` — как называть файл в сообщениях.
    bool parse(std::string_view text, std::string name, Errors& err);
    /// Прочитать файл через платформу (на Android — из APK, на
    /// компьютере — с диска) и разобрать.
    bool load(const platform::Assets& assets, const char* path, Errors& err);

    /// Корневая таблица; пустая, если разбор не удался.
    Table root() const;
    const std::string& name() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// Таблица TOML, только для чтения.
///
/// Каждое чтение поля отмечает ключ как известный; `finish` сообщает
/// о ключах, которых никто не прочёл, — это поля, которых схема не
/// знает.
class Table {
public:
    Table() = default;

    bool valid() const { return node_ != nullptr; }
    /// Ключи в порядке файла — и в строчной таблице `{ a = 1, b = 2 }`
    /// тоже: слева направо.
    std::vector<std::string> keys() const;
    bool has(std::string_view key) const;

    /// Вложенная таблица. Нет её или она не таблица — ошибка, и
    /// возвращается пустая.
    Table table(std::string_view key, Errors& err);

    /// Массив таблиц — `[[key]]` или `key = [{ … }, { … }]` — в порядке
    /// файла. Нет поля — пустой список: сколько записей нужно,
    /// решает схема. Не массив или элемент не таблица — ошибка.
    /// Элемент в сообщениях — «[recipe 3]», счёт с единицы.
    std::vector<Table> tables(std::string_view key, Errors& err);
    /// Массив строк. Нет поля — пустой список; не строка — ошибка.
    std::vector<std::string> strings(std::string_view key, Errors& err);

    // ---- Обязательные поля: нет — ошибка ----
    f32         number (std::string_view key, Errors& err);
    i64         integer(std::string_view key, Errors& err);
    bool        boolean(std::string_view key, Errors& err);
    std::string string (std::string_view key, Errors& err);

    // ---- Необязательные: нет — значение по умолчанию ----
    f32         number (std::string_view key, f32 def, Errors& err);
    i64         integer(std::string_view key, i64 def, Errors& err);
    bool        boolean(std::string_view key, bool def, Errors& err);
    std::string string (std::string_view key, std::string_view def, Errors& err);

    /// Цвет "#RRGGBB" или "#RRGGBBAA" → 0xRRGGBBAA (без альфы — 0xFF).
    u32 color(std::string_view key, Errors& err);

    /// Одно из имён перечня; возвращается номер имени. Нет поля —
    /// `def`; имя не из перечня — ошибка с перечнем допустимых.
    u32 choice(std::string_view key, std::initializer_list<std::string_view> names,
               u32 def, Errors& err);

    /// Ключи, которых никто не прочёл, — ошибки.
    void finish(Errors& err);

    /// «mobs.toml:12: [wolf]» — для своих сообщений реестра.
    std::string where(std::string_view key = {}) const;
    /// Сообщить об ошибке в поле этой таблицы.
    void fail(Errors& err, std::string_view key, std::string_view what) const;

private:
    friend class Document;
    Table(const void* node, std::string file, std::string path)
        : node_(node), file_(std::move(file)), path_(std::move(path)) {}

    const void* field(std::string_view key);   ///< toml::node*; отмечает ключ

    const void*              node_ = nullptr;  ///< toml::table*
    std::string              file_;
    std::string              path_;            ///< «wolf», «wolf.attack»
    std::vector<std::string> seen_;
};

} // namespace data
