/**
 * @file crashlog.cpp
 * @brief Журнал и отчёт о падении в файл, доступный без adb.
 */
#include "crashlog.h"
#include "debug_metrics.h"
#include "log_ring.h"
#include "shared_dir.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <csignal>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <ctime>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <fcntl.h>
#  include <io.h>
#  include <signal.h>
#  include <sys/stat.h>
#else
#  include <dlfcn.h>
#  include <fcntl.h>
#  include <signal.h>
#  include <sys/stat.h>
#  include <unistd.h>
#  include <unwind.h>
#endif

namespace crash {

/// Ведётся ли журнал. До чтения settings.cfg — да, но строки копятся
/// в памяти (см. gDecided): игра ещё не знает, хочет ли игрок журнал.
bool gEnabled = true;
namespace {

/// Решено ли, вести журнал или нет. Решает первая же настройка
/// (setEnabled). До того строки не пишутся в файл, а копятся здесь:
/// журнал по умолчанию выключен, и файл без спроса появляться не
/// должен. Но половина запуска проходит ДО чтения настроек, и именно
/// там ломается то, что ломается, — поэтому копим, а не выбрасываем.
/// Включён журнал — накопленное уходит в файл первым; выключен —
/// пропадает; упала игра раньше решения — уходит в файл вместе с
/// отчётом о падении.
bool gDecided = false;
char gEarly[32 * 1024];
unsigned gEarlyLen = 0;

/// Пути и каталоги, запомненные при init. Файлы открываются только
/// тогда, когда в них действительно есть что писать.
char gSharedDirs[8][512];
unsigned gSharedDirCount = 0;
bool gOpened = false;

constexpr int  MAX_FRAMES  = 32;
constexpr long MAX_LOG_SIZE = 512 * 1024;   ///< дальше файл начинается заново

int  gFd       = -1;          ///< внутренний каталог, есть всегда
int  gSharedFd = -1;          ///< /sdcard/Android/media/<пакет>
char gPath[512]       = {0};
char gSharedPath[512] = {0};
char gApp[48]         = "engine";
char gFile[64]        = "engine.log";   ///< имя файла журнала: <имя>.log
char gLastStep[128]   = "(ни одного этапа)";

void openFiles();

#if defined(_WIN32)
// Windows: те же дескрипторы CRT, что и open/write на POSIX, но путь —
// UTF-16 (каталог данных пользователя бывает с кириллицей), а перевод —
// в своём буфере: из обработчика исключения память не просят.
bool widePath(const char* path, wchar_t* out, int cap) {
    return MultiByteToWideChar(CP_UTF8, 0, path, -1, out, cap) > 0;
}
void writeFd(int fd, const char* data, unsigned len) { (void)::_write(fd, data, len); }
void syncFd(int fd) { ::_commit(fd); }
#else
void writeFd(int fd, const char* data, unsigned len) { ssize_t r = ::write(fd, data, len); (void)r; }
void syncFd(int fd) { ::fsync(fd); }
#endif

/// Пишет как есть в оба файла. Только write(): FILE* буферизует, и при
/// падении последние — самые нужные — строки не доходят до диска.
/// Открывает файлы при первой записи.
void fileWrite(const char* data, unsigned len) {
    if (!gOpened) openFiles();
    if (gFd >= 0)       writeFd(gFd, data, len);
    if (gSharedFd >= 0) writeFd(gSharedFd, data, len);
}

/// Накопленное до решения — в файл. Зовётся и из обработчика
/// сигнала: здесь только write и open, оба допустимы в нём.
void flushEarly() {
    if (gEarlyLen == 0) return;
    const unsigned n = gEarlyLen;
    gEarlyLen = 0;
    fileWrite(gEarly, n);
}

/// Обычная строка журнала: до решения — в память, после — в файл.
void raw(const char* data, unsigned len) {
    if (!gDecided) {
        // Не влезло — хвост теряется, начало запуска важнее.
        const unsigned room = (unsigned)sizeof(gEarly) - gEarlyLen;
        const unsigned n = len < room ? len : room;
        std::memcpy(gEarly + gEarlyLen, data, n);
        gEarlyLen += n;
        return;
    }
    fileWrite(data, len);
}

void rawStr(const char* s) { raw(s, (unsigned)std::strlen(s)); }

/// Мимо накопителя, сразу в файл: отчёт о падении и посмертные строки.
void fileStr(const char* s) { fileWrite(s, (unsigned)std::strlen(s)); }

#if defined(_WIN32)

/// Создаёт каталог вместе с родителями. Свой, а не sys::makeDirs: тот
/// просит память, а этот зовётся и из обработчика исключения.
bool makeDirs(const char* path) {
    wchar_t tmp[512];
    if (!widePath(path, tmp, 512)) return false;
    for (wchar_t* p = tmp + 1; *p; ++p) {
        if ((*p != L'/' && *p != L'\\') || p[-1] == L':') continue;
        const wchar_t keep = *p;
        *p = L'\0';
        CreateDirectoryW(tmp, nullptr);
        *p = keep;
    }
    if (CreateDirectoryW(tmp, nullptr)) return true;
    const DWORD a = GetFileAttributesW(tmp);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

int openLog(const char* path) {
    wchar_t w[512];
    if (!widePath(path, w, 512)) return -1;
    // Файл не должен расти без предела: журнал ведётся каждую сессию.
    struct _stat64 st;
    int flags = _O_WRONLY | _O_CREAT | _O_APPEND | _O_BINARY;
    if (::_wstat64(w, &st) == 0 && st.st_size > MAX_LOG_SIZE) flags |= _O_TRUNC;
    return ::_wopen(w, flags, _S_IREAD | _S_IWRITE);
}

#else

/// Создаёт каталог вместе с родителями. mkdir -p, но без вызова оболочки.
bool makeDirs(const char* path) {
    char tmp[512];
    std::snprintf(tmp, sizeof(tmp), "%s", path);
    for (char* p = tmp + 1; *p; ++p) {
        if (*p != '/') continue;
        *p = '\0';
        ::mkdir(tmp, 0775);
        *p = '/';
    }
    return ::mkdir(tmp, 0775) == 0 || errno == EEXIST;
}

int openLog(const char* path) {
    // Файл не должен расти без предела: журнал ведётся каждую сессию.
    struct stat st;
    int flags = O_WRONLY | O_CREAT | O_APPEND;
    if (::stat(path, &st) == 0 && st.st_size > MAX_LOG_SIZE) flags |= O_TRUNC;
    return ::open(path, flags, 0664);
}

#endif

#if defined(_WIN32)

/// Стек: CaptureStackBackTrace из фильтра исключений идёт через
/// диспетчер исключений системы к упавшей функции. Адрес — модулем и
/// смещением от его начала: так его читает llvm-symbolizer по символам
/// сборки (как tools/symbolize.sh у APK).
void writeBacktrace() {
    void* frames[MAX_FRAMES];
    const int count = (int)CaptureStackBackTrace(0, MAX_FRAMES, frames, nullptr);
    char line[512];
    for (int i = 0; i < count; ++i) {
        HMODULE mod = nullptr;
        char object[MAX_PATH] = "";
        uintptr_t offset = (uintptr_t)frames[i];
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCSTR)frames[i], &mod) && mod) {
            GetModuleFileNameA(mod, object, MAX_PATH);
            offset = (uintptr_t)frames[i] - (uintptr_t)mod;
        }
        // Только имя файла: полный путь несёт имя пользователя.
        const char* name = object;
        for (const char* c = object; *c; ++c)
            if (*c == '\\' || *c == '/') name = c + 1;
        std::snprintf(line, sizeof(line), "  #%02d  pc %012llx  %s\n",
                      i, (unsigned long long)offset, name);
        fileStr(line);
    }
}

const char* exceptionName(DWORD code) {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION:     return "ACCESS_VIOLATION (обращение по недопустимому адресу)";
        case EXCEPTION_STACK_OVERFLOW:       return "STACK_OVERFLOW (переполнение стека)";
        case EXCEPTION_ILLEGAL_INSTRUCTION:  return "ILLEGAL_INSTRUCTION (__builtin_trap — не прошёл ASSERT)";
        case EXCEPTION_INT_DIVIDE_BY_ZERO:   return "INT_DIVIDE_BY_ZERO (деление на ноль)";
        case EXCEPTION_DATATYPE_MISALIGNMENT:return "DATATYPE_MISALIGNMENT (невыровненный адрес)";
        case EXCEPTION_IN_PAGE_ERROR:        return "IN_PAGE_ERROR (страница не прочиталась)";
        case EXCEPTION_BREAKPOINT:           return "BREAKPOINT";
        default:                             return "исключение";
    }
}

/// Общая часть отчёта: заголовок, причина, этап, стек.
void writeReport(const char* cause) {
    char line[512];
    flushEarly();
    fileStr("\n================ ПАДЕНИЕ ================\n");
    fileStr(cause);
    std::snprintf(line, sizeof(line), "последний этап запуска: %s\n", gLastStep);
    fileStr(line);
    fileStr("стек вызовов:\n");
    writeBacktrace();
    fileStr("=========================================\n");
    if (gFd >= 0)       syncFd(gFd);
    if (gSharedFd >= 0) syncFd(gSharedFd);
}

LONG WINAPI exceptionFilter(EXCEPTION_POINTERS* ep) {
    char cause[256];
    const EXCEPTION_RECORD* r = ep ? ep->ExceptionRecord : nullptr;
    std::snprintf(cause, sizeof(cause), "исключение: 0x%08lx — %s\nадрес: %p\n",
                  r ? (unsigned long)r->ExceptionCode : 0ul,
                  exceptionName(r ? r->ExceptionCode : 0),
                  r ? r->ExceptionAddress : nullptr);
    writeReport(cause);
    // Дальше — система: отчёт Windows и привычное окно о падении.
    return EXCEPTION_CONTINUE_SEARCH;
}

/// abort() в Windows — сигнал SIGABRT, а не исключение.
void abortHandler(int) {
    writeReport("сигнал: SIGABRT (abort)\n");
    std::signal(SIGABRT, SIG_DFL);
    std::abort();
}

void installHandlers() {
    // Запас стека на переполнение: без него фильтру негде работать.
    ULONG guarantee = 64 * 1024;
    SetThreadStackGuarantee(&guarantee);
    SetUnhandledExceptionFilter(exceptionFilter);
    std::signal(SIGABRT, abortHandler);
}

#else

/// Обход стека. _Unwind_Backtrace есть и в NDK, и на хосте, и работает
/// без дополнительных библиотек — лишь бы были -funwind-tables.
struct BacktraceState { void** current; void** end; };

_Unwind_Reason_Code unwindCallback(_Unwind_Context* ctx, void* arg) {
    auto* state = static_cast<BacktraceState*>(arg);
    uintptr_t pc = _Unwind_GetIP(ctx);
    if (pc && state->current != state->end) {
        *state->current++ = reinterpret_cast<void*>(pc);
    }
    return _URC_NO_REASON;
}

void writeBacktrace() {
    void* frames[MAX_FRAMES];
    BacktraceState state{frames, frames + MAX_FRAMES};
    _Unwind_Backtrace(unwindCallback, &state);
    const int count = (int)(state.current - frames);

    char line[512];
    for (int i = 0; i < count; ++i) {
        Dl_info info;
        const char* symbol = "";
        const char* object = "";
        uintptr_t offset = 0;
        if (dladdr(frames[i], &info) && info.dli_fname) {
            object = info.dli_fname;
            if (info.dli_sname) symbol = info.dli_sname;
            offset = (uintptr_t)frames[i] - (uintptr_t)info.dli_fbase;
        }
        std::snprintf(line, sizeof(line), "  #%02d  pc %012lx  %s  %s\n",
                      i, (unsigned long)offset, object, symbol);
        fileStr(line);
    }
}

const char* signalName(int sig) {
    switch (sig) {
        case SIGSEGV: return "SIGSEGV (обращение по недопустимому адресу)";
        case SIGBUS:  return "SIGBUS (невыровненный или недоступный адрес)";
        case SIGFPE:  return "SIGFPE (ошибка арифметики)";
        case SIGILL:  return "SIGILL (недопустимая инструкция)";
        case SIGABRT: return "SIGABRT (abort)";
        case SIGTRAP: return "SIGTRAP (__builtin_trap — не прошёл ASSERT)";
        default:      return "неизвестный сигнал";
    }
}

struct sigaction gOld[NSIG];

void handler(int sig, siginfo_t* info, void* ctx) {
    char line[512];
    // Всё, что накопилось до чтения настроек, — перед отчётом: это
    // ровно то, что происходило перед падением.
    flushEarly();
    fileStr("\n================ ПАДЕНИЕ ================\n");
    std::snprintf(line, sizeof(line), "сигнал: %d — %s\n", sig, signalName(sig));
    fileStr(line);
    std::snprintf(line, sizeof(line), "адрес: %p, код: %d\n",
                  info ? info->si_addr : nullptr, info ? info->si_code : 0);
    fileStr(line);
    std::snprintf(line, sizeof(line), "последний этап запуска: %s\n", gLastStep);
    fileStr(line);
    fileStr("стек вызовов:\n");
    writeBacktrace();
    fileStr("=========================================\n");
    if (gFd >= 0)       syncFd(gFd);
    if (gSharedFd >= 0) syncFd(gSharedFd);

    // Отдаём сигнал системе: пусть Android запишет свой tombstone и
    // покажет привычный диалог, а не молча завершит процесс.
    if (sig > 0 && sig < NSIG && gOld[sig].sa_sigaction) {
        ::sigaction(sig, &gOld[sig], nullptr);
    } else {
        struct sigaction dfl{};
        dfl.sa_handler = SIG_DFL;
        ::sigaction(sig, &dfl, nullptr);
    }
    ::raise(sig);
    (void)ctx;
}

void installHandlers() {
    // Свой стек: при переполнении основного обработчику негде работать.
    // Размер фиксированный: в новых версиях glibc SIGSTKSZ уже не
    // константа времени компиляции, а вызов sysconf.
    static char altStack[64 * 1024];
    stack_t ss{};
    ss.ss_sp = altStack;
    ss.ss_size = sizeof(altStack);
    ::sigaltstack(&ss, nullptr);

    struct sigaction sa{};
    sa.sa_sigaction = handler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    ::sigemptyset(&sa.sa_mask);

    const int signals[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT, SIGTRAP};
    for (int sig : signals) ::sigaction(sig, &sa, &gOld[sig]);
}

#endif

} // namespace

namespace {

/// Пробует открыть журнал в каталоге; при успехе запоминает путь.
bool tryShared(const char* dir) {
    if (!dir || !*dir) return false;
    if (!makeDirs(dir)) return false;
    char path[512];
    std::snprintf(path, sizeof(path), "%s/%s", dir, gFile);
    const int fd = openLog(path);
    if (fd < 0) return false;
    gSharedFd = fd;
    std::snprintf(gSharedPath, sizeof(gSharedPath), "%s", path);
    return true;
}

void openFiles() {
    gOpened = true;
    if (gPath[0]) {
        gFd = openLog(gPath);
        if (gFd < 0) gPath[0] = '\0';
    }
    for (unsigned i = 0; i < gSharedDirCount && gSharedFd < 0; ++i) tryShared(gSharedDirs[i]);
}

} // namespace

void init(const char* appName, const char* internalDataPath, const char* externalDataPath) {
    if (appName && *appName) {
        std::snprintf(gApp, sizeof(gApp), "%s", appName);
        size_t n = 0;
        for (; gApp[n] && n + 5 < sizeof(gFile); ++n)
            gFile[n] = (char)std::tolower((unsigned char)gApp[n]);
        std::snprintf(gFile + n, sizeof(gFile) - n, ".log");
    }

    // Только пути: файлы откроются при первой настоящей записи. При
    // выключенном журнале их не будет вовсе.
    if (internalDataPath && *internalDataPath)
        std::snprintf(gPath, sizeof(gPath), "%s/%s", internalDataPath, gFile);

    // Журнал во внешнем хранилище — единственный способ прочитать его с
    // телефона: logcat чужого приложения недоступен. Куда именно —
    // решает sys::sharedDirCandidates: тот же список, по которому
    // уходят наружу выгруженные миры, и одно правило на обоих.
    char pkg[256];
    sys::packageFromPath(externalDataPath, pkg, sizeof(pkg));
    if (!pkg[0]) sys::packageFromPath(internalDataPath, pkg, sizeof(pkg));

    char dirs[8][sys::SHARED_PATH_CAP];
    const u32 count = sys::sharedDirCandidates(internalDataPath,
                                               externalDataPath, dirs, 8);
    gSharedDirCount = 0;
    for (u32 i = 0; i < count && i < 8; ++i)
        std::snprintf(gSharedDirs[gSharedDirCount++], sizeof(gSharedDirs[0]), "%s", dirs[i]);
    // Будущий путь общего журнала — первый кандидат; настоящий
    // запишет tryShared, когда файл откроется.
    if (gSharedDirCount > 0)
        std::snprintf(gSharedPath, sizeof(gSharedPath), "%s/%s", gSharedDirs[0], gFile);

    installHandlers();

    char head[640];
    const std::time_t t = std::time(nullptr);
    std::snprintf(head, sizeof(head),
                  "\n======== %s: запуск, unix-время %lld ========\n",
                  gApp, (long long)t);
    rawStr(head);

    // Пути — в сам журнал: если до нас дойдёт только внутренняя копия,
    // будет видно, куда ещё пытались писать.
    write('I', "внутренний журнал: %s", gPath[0] ? gPath : "(нет)");
    write('I', "общий журнал: %s", gSharedDirCount ? gSharedDirs[0] : "(нет)");
    write('I', "internalDataPath=%s externalDataPath=%s пакет=%s",
          internalDataPath ? internalDataPath : "(null)",
          externalDataPath ? externalDataPath : "(null)",
          pkg[0] ? pkg : "(не определён)");
}

namespace {

/// Общее тело write/writeFatal: разница между ними ровно в одной
/// проверке выше по стеку, и дублировать ради неё разбор va_list
/// незачем.
void writeLine(char level, const char* fmt, va_list ap, bool direct) {
    if (!gPath[0] && gSharedDirCount == 0) return;   // init не звали
    char msg[1024];
    const int n = std::vsnprintf(msg, sizeof(msg) - 2, fmt, ap);
    if (n < 0) return;

    char line[1100];
    const int len = std::snprintf(line, sizeof(line), "%c: %s\n", level, msg);
    if (len <= 0) return;
    const unsigned out = (unsigned)std::min(len, (int)sizeof(line) - 1);
    if (direct) { flushEarly(); fileWrite(line, out); }
    else        raw(line, out);

    // Та же строка — в кольцо вкладки «Журнал» окна отладки
    // (core/log_ring.h): тот же путь и то же условие, что у файла,
    // плюс время от запуска и номер потока, которых файл не пишет.
    const usize msgLen = std::min((usize)n, sizeof(msg) - 3);
    recentLog().push(level, dbg::now(), threadIndex(), msg, msgLen);
}

} // namespace

void write(char level, const char* fmt, ...) {
    if (!gEnabled) return;
    va_list ap;
    va_start(ap, fmt);
    writeLine(level, fmt, ap, false);
    va_end(ap);
}

void writeFatal(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    writeLine('F', fmt, ap, true);
    va_end(ap);
}

void setEnabled(bool on) {
    // Первое решение: накопленное с запуска — в файл или в никуда.
    if (!gDecided) {
        gDecided = true;
        gEnabled = on;
        if (on) flushEarly();
        else  { gEarlyLen = 0; recentLog().clear(); }
        return;
    }
    if (on == gEnabled) return;
    // Переход отмечается в файле, и отмечается ДО выключения: иначе
    // оборвавшийся журнал не отличить от упавшей игры. Сообщение
    // идёт мимо gEnabled — оно и есть объяснение, почему дальше
    // тишина.
    if (on) {
        gEnabled = true;
        write('I', "--- журнал включён ---");
    } else {
        writeFatal("--- журнал выключен настройкой; "
                   "отчёт о падении пишется по-прежнему ---");
        gEnabled = false;
        // Выключено значит выключено: и строки в памяти окна отладки
        // тоже. Файл остаётся, как и был.
        recentLog().clear();
    }
}

void step(const char* name) {
    if (!name) return;
    // Отметка запоминается ВСЕГДА, даже при выключенном журнале:
    // её печатает отчёт о падении, а он пишется независимо.
    std::snprintf(gLastStep, sizeof(gLastStep), "%s", name);
    write('S', "--- этап: %s", name);
}

const char* logPath()       { return gPath; }
const char* sharedLogPath() { return gSharedPath; }
const char* appName() { return gApp; }

} // namespace crash
