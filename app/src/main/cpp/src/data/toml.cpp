/**
 * @file toml.cpp
 * @brief Разбор TOML — единственная единица трансляции с toml++.
 */
#include "toml.h"
#include "../core/log.h"
#include "../platform/assets.h"

// Сборка идёт без исключений: библиотека тогда возвращает результат
// разбора вместо броска. Форматирование обратно в текст не нужно.
#define TOML_EXCEPTIONS 0
#define TOML_ENABLE_FORMATTERS 0
#include <toml++/toml.hpp>

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include <cstdio>
#include <optional>

namespace data {

namespace {

const toml::table* asTable(const void* p) { return static_cast<const toml::table*>(p); }

u32 lineOf(const toml::node& n) { return (u32)n.source().begin.line; }
/// Место в файле для порядка: строка, затем столбец.
u64 placeOf(const toml::node& n) {
    return ((u64)n.source().begin.line << 32) | (u64)n.source().begin.column;
}

const char* typeName(const toml::node& n) {
    switch (n.type()) {
        case toml::node_type::table:          return "таблица";
        case toml::node_type::array:          return "массив";
        case toml::node_type::string:         return "строка";
        case toml::node_type::integer:        return "целое число";
        case toml::node_type::floating_point: return "число";
        case toml::node_type::boolean:        return "да/нет";
        default:                              return "дата или время";
    }
}

} // namespace

// ============================================================
// Errors
// ============================================================

bool Errors::report(const char* what) const {
    for (const std::string& e : list_) LOGE("%s: %s", what, e.c_str());
    return ok();
}

// ============================================================
// Document
// ============================================================

struct Document::Impl {
    std::string name;
    toml::table table;
    bool        ok = false;
};

Document::Document() : impl_(std::make_unique<Impl>()) {}
Document::~Document() = default;
Document::Document(Document&&) noexcept = default;
Document& Document::operator=(Document&&) noexcept = default;

bool Document::parse(std::string_view text, std::string name, Errors& err) {
    impl_->name = std::move(name);
    impl_->ok = false;
    toml::parse_result r = toml::parse(text, std::string_view(impl_->name));
    if (!r) {
        const toml::parse_error& e = r.error();
        char buf[64];
        std::snprintf(buf, sizeof(buf), ":%u: ", (unsigned)e.source().begin.line);
        err.add(impl_->name + buf + std::string(e.description()));
        return false;
    }
    impl_->table = std::move(r).table();
    impl_->ok = true;
    return true;
}

bool Document::load(const platform::Assets& assets, const char* path, Errors& err) {
    std::vector<u8> bytes;
    if (!assets.read(path, bytes)) {
        impl_->name = path;
        impl_->ok = false;
        err.add(std::string(path) + ": файл не найден");
        return false;
    }
    return parse(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()),
                 path, err);
}

Table Document::root() const {
    return impl_->ok ? Table(&impl_->table, impl_->name, std::string()) : Table();
}

const std::string& Document::name() const { return impl_->name; }

// ============================================================
// Table
// ============================================================

std::vector<std::string> Table::keys() const {
    std::vector<std::pair<u64, std::string>> order;
    if (const toml::table* t = asTable(node_))
        for (auto&& [k, v] : *t) order.emplace_back(placeOf(v), std::string(k.str()));
    // Библиотека хранит ключи упорядоченными по имени; порядок файла —
    // это порядок строк и столбцов, и сообщения, и обход идут так, как
    // написал автор.
    std::stable_sort(order.begin(), order.end(),
                     [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<std::string> out;
    out.reserve(order.size());
    for (auto& [line, key] : order) out.push_back(std::move(key));
    return out;
}

bool Table::has(std::string_view key) const {
    const toml::table* t = asTable(node_);
    return t && t->get(key) != nullptr;
}

const void* Table::field(std::string_view key) {
    const toml::table* t = asTable(node_);
    if (!t) return nullptr;
    if (std::find(seen_.begin(), seen_.end(), key) == seen_.end())
        seen_.emplace_back(key);
    return t->get(key);
}

std::string Table::where(std::string_view key) const {
    std::string s = file_;
    const toml::table* t = asTable(node_);
    const toml::node* n = (t && !key.empty()) ? t->get(key) : nullptr;
    const u32 line = n ? lineOf(*n) : (t ? lineOf(*t) : 0u);
    if (line) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), ":%u", (unsigned)line);
        s += buf;
    }
    s += ": ";
    if (!path_.empty()) { s += '['; s += path_; s += "] "; }
    if (!key.empty()) s += key;
    return s;
}

void Table::fail(Errors& err, std::string_view key, std::string_view what) const {
    err.add(where(key) + ": " + std::string(what));
}

Table Table::table(std::string_view key, Errors& err) {
    const toml::node* n = static_cast<const toml::node*>(field(key));
    if (!n) { fail(err, key, "нет такой таблицы"); return Table(); }
    const toml::table* t = n->as_table();
    if (!t) {
        fail(err, key, std::string("ожидалась таблица, а здесь ") + typeName(*n));
        return Table();
    }
    std::string path = path_.empty() ? std::string(key) : path_ + "." + std::string(key);
    return Table(t, file_, std::move(path));
}

std::vector<Table> Table::tables(std::string_view key, Errors& err) {
    std::vector<Table> out;
    const toml::node* n = static_cast<const toml::node*>(field(key));
    if (!n) return out;
    const toml::array* a = n->as_array();
    if (!a) {
        fail(err, key, std::string("ожидался массив таблиц, а здесь ") + typeName(*n));
        return out;
    }
    const std::string base = path_.empty() ? std::string(key) : path_ + "." + std::string(key);
    out.reserve(a->size());
    for (usize i = 0; i < a->size(); ++i) {
        const toml::node& e = *a->get(i);
        char num[24];
        std::snprintf(num, sizeof(num), " %zu", i + 1);
        const toml::table* t = e.as_table();
        if (!t) {
            fail(err, key, std::string("элемент") + num + ": ожидалась таблица, а здесь " +
                           typeName(e));
            continue;
        }
        out.push_back(Table(t, file_, base + num));
    }
    return out;
}

std::vector<std::string> Table::strings(std::string_view key, Errors& err) {
    std::vector<std::string> out;
    const toml::node* n = static_cast<const toml::node*>(field(key));
    if (!n) return out;
    const toml::array* a = n->as_array();
    if (!a) {
        fail(err, key, std::string("ожидался массив строк, а здесь ") + typeName(*n));
        return out;
    }
    out.reserve(a->size());
    for (usize i = 0; i < a->size(); ++i) {
        const toml::node& e = *a->get(i);
        if (const auto* s = e.as_string()) { out.push_back(s->get()); continue; }
        char num[24];
        std::snprintf(num, sizeof(num), " %zu", i + 1);
        fail(err, key, std::string("элемент") + num + ": ожидалась строка, а здесь " +
                       typeName(e));
    }
    return out;
}

namespace {

template<typename T, typename Get>
T readField(Table& self, const toml::node* n, std::string_view key, T def, bool required,
            const char* expected, Errors& err, Get get)
{
    if (!n) {
        if (required) self.fail(err, key, "обязательное поле не задано");
        return def;
    }
    if (auto v = get(*n)) return (T)*v;
    self.fail(err, key, std::string("ожидалось ") + expected + ", а здесь " + typeName(*n));
    return def;
}

std::optional<f64> getNumber(const toml::node& n) {
    if (auto f = n.as_floating_point()) return f->get();
    if (auto i = n.as_integer())        return (f64)i->get();
    return std::nullopt;
}
std::optional<i64> getInteger(const toml::node& n) {
    if (auto i = n.as_integer()) return i->get();
    return std::nullopt;
}
std::optional<bool> getBool(const toml::node& n) {
    if (auto b = n.as_boolean()) return b->get();
    return std::nullopt;
}
std::optional<std::string> getString(const toml::node& n) {
    if (auto s = n.as_string()) return s->get();
    return std::nullopt;
}

} // namespace

f32 Table::number(std::string_view key, Errors& err) {
    return readField<f32>(*this, static_cast<const toml::node*>(field(key)), key, 0.f, true,
                          "число", err, getNumber);
}
i64 Table::integer(std::string_view key, Errors& err) {
    return readField<i64>(*this, static_cast<const toml::node*>(field(key)), key, 0, true,
                          "целое число", err, getInteger);
}
bool Table::boolean(std::string_view key, Errors& err) {
    return readField<bool>(*this, static_cast<const toml::node*>(field(key)), key, false, true,
                           "да/нет (true/false)", err, getBool);
}
std::string Table::string(std::string_view key, Errors& err) {
    return readField<std::string>(*this, static_cast<const toml::node*>(field(key)), key,
                                  std::string(), true, "строка", err, getString);
}

f32 Table::number(std::string_view key, f32 def, Errors& err) {
    return readField<f32>(*this, static_cast<const toml::node*>(field(key)), key, def, false,
                          "число", err, getNumber);
}
i64 Table::integer(std::string_view key, i64 def, Errors& err) {
    return readField<i64>(*this, static_cast<const toml::node*>(field(key)), key, def, false,
                          "целое число", err, getInteger);
}
bool Table::boolean(std::string_view key, bool def, Errors& err) {
    return readField<bool>(*this, static_cast<const toml::node*>(field(key)), key, def, false,
                           "да/нет (true/false)", err, getBool);
}
std::string Table::string(std::string_view key, std::string_view def, Errors& err) {
    return readField<std::string>(*this, static_cast<const toml::node*>(field(key)), key,
                                  std::string(def), false, "строка", err, getString);
}

u32 Table::color(std::string_view key, Errors& err) {
    const std::string s = string(key, err);
    if (s.empty()) return 0xFFFFFFFFu;   // ошибка уже записана
    auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    const bool okLen = s.size() == 7 || s.size() == 9;
    u32 v = 0;
    bool okHex = okLen && s[0] == '#';
    for (usize i = 1; okHex && i < s.size(); ++i) {
        const int h = hex(s[i]);
        if (h < 0) okHex = false;
        else v = (v << 4) | (u32)h;
    }
    if (!okHex) {
        fail(err, key, "«" + s + "» — не цвет; нужно \"#RRGGBB\" или \"#RRGGBBAA\"");
        return 0xFFFFFFFFu;
    }
    return s.size() == 7 ? (v << 8) | 0xFFu : v;
}

u32 Table::choice(std::string_view key, std::initializer_list<std::string_view> names,
                  u32 def, Errors& err)
{
    const toml::node* n = static_cast<const toml::node*>(field(key));
    if (!n) return def;
    const auto s = getString(*n);
    if (!s) {
        fail(err, key, std::string("ожидалась строка, а здесь ") + typeName(*n));
        return def;
    }
    u32 i = 0;
    for (std::string_view name : names) {
        if (name == *s) return i;
        ++i;
    }
    std::string allowed;
    for (std::string_view name : names) {
        if (!allowed.empty()) allowed += ", ";
        allowed += name;
    }
    fail(err, key, "«" + *s + "» — такого нет; можно: " + allowed);
    return def;
}

void Table::finish(Errors& err) {
    for (const std::string& k : keys())
        if (std::find(seen_.begin(), seen_.end(), k) == seen_.end())
            fail(err, k, "такого поля схема не знает");
}

} // namespace data
