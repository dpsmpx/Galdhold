/**
 * @file file_io.cpp
 * @brief Файлы и каталоги одинаково на всех платформах: пути в UTF-8.
 */
#include "file_io.h"
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <io.h>
#  include <cwchar>
#else
#  include <dirent.h>
#  include <fcntl.h>
#  include <sys/file.h>
#  include <sys/stat.h>
#  include <unistd.h>
#endif

namespace sys {

#if defined(_WIN32)

namespace {

/// UTF-8 → UTF-16. Испорченный UTF-8 — пустая строка: такого пути
/// нет, и открыть по нему ничего нельзя.
std::wstring wide(const char* s) {
    if (!s || !*s) return {};
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, nullptr, 0);
    if (n <= 1) return {};
    std::wstring out((usize)n, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, out.data(), n);
    out.resize((usize)n - 1);
    return out;
}

std::string narrow(const wchar_t* s) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string out((usize)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), n, nullptr, nullptr);
    out.resize((usize)n - 1);
    return out;
}

DWORD attributes(const char* path) {
    const std::wstring w = wide(path);
    return w.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(w.c_str());
}

} // namespace

std::FILE* openFile(const char* path, const char* mode) {
    const std::wstring w = wide(path);
    const std::wstring m = wide(mode);
    if (w.empty() || m.empty()) return nullptr;
    return _wfopen(w.c_str(), m.c_str());
}

bool isDir(const char* path) {
    const DWORD a = attributes(path);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool isFile(const char* path) {
    const DWORD a = attributes(path);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool makeDir(const char* path) {
    const std::wstring w = wide(path);
    if (w.empty()) return false;
    return CreateDirectoryW(w.c_str(), nullptr) || isDir(path);
}

bool flushToDisk(std::FILE* f) {
    return f && std::fflush(f) == 0 && _commit(_fileno(f)) == 0;
}

void syncDir(const char*) {}

bool replaceFile(const char* from, const char* to) {
    const std::wstring a = wide(from);
    const std::wstring b = wide(to);
    if (a.empty() || b.empty()) return false;
    return MoveFileExW(a.c_str(), b.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

bool removeFile(const char* path) {
    const std::wstring w = wide(path);
    return !w.empty() && DeleteFileW(w.c_str()) != 0;
}

bool removeDir(const char* path) {
    const std::wstring w = wide(path);
    return !w.empty() && RemoveDirectoryW(w.c_str()) != 0;
}

bool listDir(const char* path, std::vector<std::string>& out) {
    out.clear();
    std::wstring w = wide(path);
    if (w.empty()) return false;
    w += L"\\*";
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(w.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    do {
        if (std::wcscmp(fd.cFileName, L".") == 0 || std::wcscmp(fd.cFileName, L"..") == 0)
            continue;
        out.push_back(narrow(fd.cFileName));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return true;
}

Hold holdExclusive(const char* path) {
    const std::wstring w = wide(path);
    if (w.empty()) return Hold::Failed;
    // Без общего доступа: второй CreateFileW — и в другом процессе, и в
    // этом же — получит отказ по совместному доступу. Описатель не
    // закрывается: замок живёт до выхода, и система закроет его сама.
    const HANDLE h = CreateFileW(w.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                 OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) return Hold::Held;
    return GetLastError() == ERROR_SHARING_VIOLATION ? Hold::Busy : Hold::Failed;
}

#else // POSIX

Hold holdExclusive(const char* path) {
    if (!path || !*path) return Hold::Failed;
    const int fd = ::open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return Hold::Failed;
    // Замок — на открытое описание файла: второе open того же файла, и в
    // этом процессе тоже, замок уже не возьмёт. Описатель не
    // закрывается — замок живёт до выхода.
    if (::flock(fd, LOCK_EX | LOCK_NB) == 0) return Hold::Held;
    const bool busy = errno == EWOULDBLOCK;
    ::close(fd);
    return busy ? Hold::Busy : Hold::Failed;
}

std::FILE* openFile(const char* path, const char* mode) {
    return (path && *path) ? std::fopen(path, mode) : nullptr;
}

bool isDir(const char* path) {
    struct stat st;
    return path && ::stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

bool isFile(const char* path) {
    struct stat st;
    return path && ::stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

bool makeDir(const char* path) {
    if (!path || !*path) return false;
    return ::mkdir(path, 0775) == 0 || (errno == EEXIST && isDir(path));
}

bool flushToDisk(std::FILE* f) {
    return f && std::fflush(f) == 0 && ::fsync(::fileno(f)) == 0;
}

void syncDir(const char* path) {
    const int fd = ::open(path, O_RDONLY);
    if (fd < 0) return;
    ::fsync(fd);
    ::close(fd);
}

bool replaceFile(const char* from, const char* to) {
    return from && to && std::rename(from, to) == 0;
}

bool removeFile(const char* path) {
    return path && std::remove(path) == 0;
}

bool removeDir(const char* path) {
    return path && ::rmdir(path) == 0;
}

bool listDir(const char* path, std::vector<std::string>& out) {
    out.clear();
    DIR* d = path ? ::opendir(path) : nullptr;
    if (!d) return false;
    while (const dirent* e = ::readdir(d)) {
        if (std::strcmp(e->d_name, ".") == 0 || std::strcmp(e->d_name, "..") == 0) continue;
        out.emplace_back(e->d_name);
    }
    ::closedir(d);
    return true;
}

#endif

bool makeDirs(const char* path) {
    if (!path || !*path) return false;
    std::string p = path;
    // Каждый родитель по очереди. Первый символ пропускается: это корень
    // «/» или буква диска, а не каталог, который надо создавать.
    for (usize i = 1; i < p.size(); ++i) {
        if (p[i] != '/' && p[i] != '\\') continue;
        if (p[i - 1] == ':') continue;   // «C:\» — диск, не каталог
        const char keep = p[i];
        p[i] = '\0';
        makeDir(p.c_str());
        p[i] = keep;
    }
    return makeDir(p.c_str());
}

} // namespace sys
