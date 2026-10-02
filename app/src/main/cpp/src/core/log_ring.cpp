/**
 * @file log_ring.cpp
 * @brief Ядро движка: последние строки журнала в памяти.
 */
#include "log_ring.h"
#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace crash {

bool passes(char level, LevelFilter f) {
    switch (f) {
        case LevelFilter::All:   return true;
        case LevelFilter::Debug: return level == 'D';
        case LevelFilter::Info:  return level == 'I' || level == 'S';
        case LevelFilter::Warn:  return level == 'W';
        case LevelFilter::Error: return level == 'E' || level == 'F';
        default:                 return true;
    }
}

const char* levelName(char level) {
    switch (level) {
        case 'D': return "DEBUG";
        case 'I': return "INFO";
        case 'W': return "WARN";
        case 'E': return "ERROR";
        case 'F': return "FATAL";
        case 'S': return "STEP";
        default:  return "?";
    }
}

LogRing::LogRing(usize capacity) : cap_(capacity > 0 ? capacity : 1) {}

void LogRing::push(char level, f64 time, u8 thread, const char* text, usize len) {
    std::lock_guard lk(m_);
    // Место отводится при первой записи, а не при создании: журнал
    // по умолчанию выключен, и кольцо процесса тогда не занимает ничего.
    if (buf_.size() < cap_ && count_ == buf_.size()) {
        buf_.emplace_back();
    }
    usize slot;
    if (count_ < cap_) {
        slot = (head_ + count_) % cap_;
        ++count_;
    } else {
        slot = head_;
        head_ = (head_ + 1) % cap_;
    }
    LogEntry& e = buf_[slot];
    e.seq = next_++;
    e.time = time;
    e.level = level;
    e.thread = thread;
    // Строка присваивается в уже отведённую: после первого круга кольцо
    // переиспользует память, а не просит новую на каждую строку.
    e.text.assign(text ? text : "", text ? len : 0);
}

u64 LogRing::copySince(u64 from, std::vector<LogEntry>& out, usize max) const {
    std::lock_guard lk(m_);
    const u64 first = next_ - count_;
    if (from < first) from = first;
    usize taken = 0;
    while (from < next_ && taken < max) {
        const usize slot = (head_ + (usize)(from - first)) % cap_;
        out.push_back(buf_[slot]);
        ++from;
        ++taken;
    }
    return from;
}

u64 LogRing::nextSeq() const {
    std::lock_guard lk(m_);
    return next_;
}

u64 LogRing::firstSeq() const {
    std::lock_guard lk(m_);
    return next_ - count_;
}

usize LogRing::size() const {
    std::lock_guard lk(m_);
    return count_;
}

void LogRing::clear() {
    std::lock_guard lk(m_);
    head_ = 0;
    count_ = 0;
    buf_.clear();
    buf_.shrink_to_fit();
}

LogRing& recentLog() {
    static LogRing ring;
    return ring;
}

u8 threadIndex() {
    static std::atomic<u32> nextIndex{0};
    thread_local u32 mine = 0xFFFFFFFFu;
    if (mine == 0xFFFFFFFFu) mine = nextIndex.fetch_add(1, std::memory_order_relaxed);
    return mine > 255u ? (u8)255 : (u8)mine;
}

void formatEntry(const LogEntry& e, std::string& out) {
    char head[48];
    std::snprintf(head, sizeof(head), "[%9.3f] %-5s T%u ",
                  e.time, levelName(e.level), (unsigned)e.thread);
    out += head;
    out += e.text;
}

std::string ringText(const std::vector<LogEntry>& lines, usize maxBytes, usize headBytes) {
    // Сначала строки по отдельности: резать надо по их границам, а не
    // по байтам — половина русской буквы в буфере обмена ломает
    // преобразование строки на стороне Java.
    std::vector<std::string> formatted;
    formatted.reserve(lines.size());
    usize total = 0;
    for (const LogEntry& e : lines) {
        std::string s;
        formatEntry(e, s);
        s += '\n';
        total += s.size();
        formatted.push_back(std::move(s));
    }

    std::string out;
    if (total <= maxBytes) {
        out.reserve(total);
        for (const std::string& s : formatted) out += s;
        return out;
    }

    if (headBytes > maxBytes) headBytes = maxBytes;
    // Начало: строки, пока влезают в headBytes.
    usize headEnd = 0, headSize = 0;
    while (headEnd < formatted.size() &&
           headSize + formatted[headEnd].size() <= headBytes) {
        headSize += formatted[headEnd].size();
        ++headEnd;
    }
    // Хвост: с конца, пока влезает остаток.
    const usize tailBudget = maxBytes - headSize;
    usize tailBegin = formatted.size(), tailSize = 0;
    while (tailBegin > headEnd &&
           tailSize + formatted[tailBegin - 1].size() <= tailBudget) {
        --tailBegin;
        tailSize += formatted[tailBegin].size();
    }

    out.reserve(headSize + tailSize + 160);
    for (usize i = 0; i < headEnd; ++i) out += formatted[i];
    char note[160];
    std::snprintf(note, sizeof(note),
                  "\n... пропущено строк: %zu (всего %zu, в буфер вошло %zu) ...\n\n",
                  tailBegin - headEnd, formatted.size(),
                  headEnd + (formatted.size() - tailBegin));
    out += note;
    for (usize i = tailBegin; i < formatted.size(); ++i) out += formatted[i];
    return out;
}

} // namespace crash
