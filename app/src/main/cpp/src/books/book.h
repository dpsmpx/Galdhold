/**
 * @file book.h
 * @brief Книги: общий класс любой книги игры — из файла и собранной кодом.
 *
 * Книга — главы, глава — блоки: абзац текста или запись со значком
 * слева (что получится, кто это, где это). Текст пишется в
 * content/books.toml по-английски, он же ключ словаря перевода; значки
 * предметов стоят прямо в тексте своей разметкой (DECISIONS Р11):
 * `[item:stick]` — значок предмета по ключу из items.toml. Книга может
 * ещё и собираться кодом: книга рецептов к главам из файла добавляет
 * свои — по станкам, из реестра рецептов (ROADMAP 3.3.7). Так же лягут
 * книга-гайд и книги мудрости (ROADMAP 3.3.5): новый вид блока или
 * новый сборщик, а экран тот же.
 *
 * Страниц книга не знает: на страницы её раскладывает экран под свой
 * размер (ui::UiSystem::drawBookScreen), каждая глава — с новой
 * страницы.
 *
 * Прочитанная книга уходит из сумки в библиотеку участника (Library) и
 * открывается значком из паузы (решение автора 13 октября 2026).
 */
#pragma once
#include "../core/types.h"
#include "../ecs/entity.h"
#include <string>
#include <vector>

namespace platform { class Assets; }
namespace data { class Errors; }
namespace ecs { class Registry; }

namespace books {

/// Книги, о которых знает код. Номер — бит в библиотеке участника, и
/// сохранение пишет её как есть: новые — только в конец.
enum BookId : u8 {
    BOOK_NONE    = 0,
    BOOK_RECIPES = 1,   ///< книга рецептов: главы по станкам из реестра рецептов
    /// Записки путника — книга-гайд, она же справка (ROADMAP 3.3.5,
    /// решение автора 17 октября 2026): в сумке нового мира, кнопкой
    /// «Справка» — из паузы.
    BOOK_GUIDE   = 2,
    BOOK_COUNT
};
static_assert(BOOK_COUNT <= 32, "библиотека участника — 32 бита");

/// Кусок строки книги: текст или значок предмета (icon ≠ 0).
struct Run {
    std::string text;
    u16 icon = 0;
};

/// Разобрать разметку значков: «[item:ключ]» — значок предмета, всё
/// прочее — текст как есть. Незнакомый ключ — текстом, чтобы опечатку
/// было видно на странице (и её ловит проверка файла).
std::vector<Run> parseRuns(const std::string& text);

/// Блок страницы.
enum class BlockKind : u8 {
    Text,    ///< абзац
    Entry,   ///< запись: значок слева, заголовок и строка под ним
};

struct Block {
    BlockKind   kind = BlockKind::Text;
    std::string text;     ///< абзац или заголовок записи; с разметкой
    u16         icon = 0; ///< запись: значок слева — предмет
    std::string detail;   ///< запись: строка под заголовком; с разметкой
};

/// Глава: с новой страницы, со своим заголовком.
struct Chapter {
    std::string        title;
    std::vector<Block> blocks;
};

/// Книга целиком — уже на языке игрока.
struct Book {
    BookId               id = BOOK_NONE;
    std::string          title;
    std::vector<Chapter> chapters;
};

/// Кто дописывает книгу кодом.
enum class Generator : u8 {
    None,
    Recipes,   ///< главы по станкам: что получится, из чего, где, с какого уровня, чем
};

/// Книга из content/books.toml.
struct BookDef {
    std::string          key;            ///< ключ раздела
    std::string          title;          ///< по-английски, ключ перевода
    u16                  item = 0;       ///< предмет-книга (kind = "book")
    Generator            generator = Generator::None;
    std::vector<Chapter> chapters;       ///< главы из файла, по-английски
};

class BookRegistry {
public:
    static const BookRegistry& instance();

    /// Прочитать content/books.toml. Звать после предметов и рецептов:
    /// книга называет свой предмет ключом. Файл заменяет всё прежнее;
    /// у каждой книги кода (BookId) — свой раздел, у каждого предмета
    /// вида «book» — своя книга.
    static bool load(const platform::Assets& assets, data::Errors& err);

    /// Описание книги; у незнакомой — пустое.
    const BookDef& get(BookId id) const;
    /// Какую книгу хранит предмет; не книга — BOOK_NONE.
    BookId byItem(u16 itemId) const;

private:
    static BookRegistry& mutableInstance();
    BookDef defs_[BOOK_COUNT];
};

inline const BookRegistry& bookRegistry() { return BookRegistry::instance(); }

/// Собрать книгу на языке игрока: главы из файла и, если книгу
/// дописывает код, — его главы. Зовётся при открытии: язык и реестры
/// могли смениться.
Book compose(BookId id);

/// Библиотека участника: книги, которые он прочёл хоть раз. Прочитанная
/// уходит из сумки и открывается значком из паузы.
struct Library {
    u32 shelf = 0;

    bool has(BookId b) const { return b != BOOK_NONE && b < BOOK_COUNT && (shelf >> b) & 1u; }
    void add(BookId b) { if (b != BOOK_NONE && b < BOOK_COUNT) shelf |= 1u << b; }
};

/// Все биты, которые библиотека вправе нести: прочие в сохранении —
/// порча.
constexpr u32 LIBRARY_ALL = ((1u << BOOK_COUNT) - 1u) & ~1u;

/// Есть ли книга у участника — в сумке или в библиотеке. Торговец
/// стартовой деревни предлагает книгу рецептов, только пока её нет
/// (решение автора 13 октября 2026).
bool owns(ecs::Registry& reg, ecs::Entity who, BookId b);

/// Книгу — на полку участника: в библиотеку, а если она ещё лежит в
/// сумке — оттуда долой, как после чтения. Так «Справка» в паузе
/// открывает книгу-гайд, не оставляя её второй раз в сумке.
void shelve(ecs::Registry& reg, ecs::Entity who, BookId b);

/// Книга-гайд — в сумку участника нового мира (ROADMAP 3.3.5). Зовётся
/// при создании мира, а не при загрузке: в сохранённом мире сумка
/// своя. Уже есть — второй не кладётся.
void giveGuide(ecs::Registry& reg, ecs::Entity who);

} // namespace books
