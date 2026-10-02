/**
 * @file log_ring.h
 * @brief Ядро движка: последние строки журнала в памяти — для вкладки
 * «Журнал» окна отладки.
 *
 * Не второй журнал, а хвост того же: строки кладёт crash::write — тот
 * же путь, что пишет logcat и файл (core/crashlog.h), и ровно тогда
 * же. Выключен журнал — не кладётся ничего; выключили посреди игры —
 * кольцо очищается (выключено значит выключено). Файл журнала остаётся
 * единственным долговременным: кольцо живёт до конца процесса.
 *
 * В отличие от файла, у строки здесь есть время от запуска и номер
 * потока: файл их не пишет, а при разборе со снимка экрана без них не
 * понять, что за чем шло и на каком потоке.
 */
#pragma once
#include "types.h"
#include <mutex>
#include <string>
#include <vector>

namespace crash {

/// Строка журнала в памяти.
struct LogEntry {
    u64  seq    = 0;      ///< номер строки с запуска, по порядку записи
    f64  time   = 0.0;    ///< секунды от запуска (dbg::now)
    char level  = 'I';    ///< D, I, W, E, F (падение), S (этап запуска)
    u8   thread = 0;      ///< 0 — поток, открывший журнал (главный); дальше по порядку появления
    std::string text;
};

/// Фильтр вкладки «Журнал»: все строки или строки одного уровня.
/// «Ошибки» — вместе с падением (F), «Сведения» — вместе с этапами
/// запуска (S): этап — это сведение о том, докуда дошёл запуск.
enum class LevelFilter : u8 { All = 0, Debug, Info, Warn, Error, Count };

/// Проходит ли строка уровня `level` через фильтр.
bool passes(char level, LevelFilter f);
/// Подпись уровня из четырёх-пяти знаков: DEBUG, INFO, WARN, ERROR,
/// FATAL, STEP.
const char* levelName(char level);

/// Кольцо последних строк. Потокобезопасно: пишут все потоки, читает
/// окно отладки.
class LogRing {
public:
    /// Сколько строк держим. Сводка кадров — строка раз в три секунды,
    /// остальное реже: две тысячи строк — это десятки минут игры.
    static constexpr usize DEFAULT_CAPACITY = 2000;

    explicit LogRing(usize capacity = DEFAULT_CAPACITY);

    /// Добавить строку. Самая старая уходит, когда места нет.
    void push(char level, f64 time, u8 thread, const char* text, usize len);

    /// Строки с номером не меньше `from` — в конец `out`, по порядку, не
    /// больше `max`. Возвращает номер, с которого спрашивать в следующий
    /// раз: если `from` старше хранимого, берётся с самой старой, а
    /// выпавшие строки просто пропущены.
    u64 copySince(u64 from, std::vector<LogEntry>& out, usize max = (usize)-1) const;

    /// Номер следующей строки — сколько строк записано с запуска.
    u64   nextSeq() const;
    /// Номер самой старой хранимой строки.
    u64   firstSeq() const;
    usize size() const;
    usize capacity() const { return cap_; }

    /// Забыть все строки (журнал выключен). Номера не сбрасываются:
    /// читатель, державший номер, не получит старых строк заново.
    void clear();

private:
    mutable std::mutex m_;
    std::vector<LogEntry> buf_;   ///< кольцо, head_ — самая старая
    usize cap_;
    usize head_ = 0;
    usize count_ = 0;
    u64   next_ = 0;
};

/// Кольцо процесса: его наполняет crash::write.
LogRing& recentLog();

/// Номер потока для строки журнала: 0 — первый записавший (поток,
/// открывший журнал), дальше по порядку появления; после 255 — 255.
u8 threadIndex();

/// Строка в том виде, в каком она идёт в буфер обмена и на экран:
/// «[  12.345] WARN  T1 текст». Дописывает в `out`.
void formatEntry(const LogEntry& e, std::string& out);

/// Текст строк для буфера обмена — когда файла журнала нет. Не больше
/// `maxBytes`: длиннее — начало (`headBytes`) и хвост с отметкой о
/// пропуске между ними, как у файла (sys::clipboardTextFromFile).
std::string ringText(const std::vector<LogEntry>& lines, usize maxBytes, usize headBytes);

} // namespace crash
