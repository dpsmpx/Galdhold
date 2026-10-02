/**
 * @file system_info.cpp
 * @brief Платформа: память и процессор устройства и процесса, сведения
 * об устройстве — для окна отладки.
 */
#include "system_info.h"
#include "services.h"
#include "../core/debug_metrics.h"
#include "../core/job_system.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <psapi.h>
#else
#  include <malloc.h>
#  include <sys/utsname.h>
#  include <unistd.h>
#endif
#if defined(__ANDROID__)
#  include <sys/system_properties.h>
#endif

namespace platform {

// ============================================================
// Разбор /proc
// ============================================================

i64 parseKbField(const char* text, const char* key) {
    if (!text || !key || !*key) return -1;
    const usize klen = std::strlen(key);
    for (const char* p = text; p && *p; ) {
        // Ключ — с начала строки и сразу за ним двоеточие: «Pss:» не
        // должно находиться внутри «SwapPss:».
        if (std::strncmp(p, key, klen) == 0 && p[klen] == ':') {
            const char* v = p + klen + 1;
            while (*v == ' ' || *v == '\t') ++v;
            char* end = nullptr;
            const long long kb = std::strtoll(v, &end, 10);
            if (end == v) return -1;
            return (i64)kb;
        }
        p = std::strchr(p, '\n');
        if (p) ++p;
    }
    return -1;
}

i64 parseProcStatTicks(const char* text) {
    if (!text) return -1;
    // Имя процесса — в скобках и может содержать что угодно, включая
    // пробелы и скобки, поэтому поля считаются от последней «)».
    const char* close = std::strrchr(text, ')');
    if (!close) return -1;
    const char* p = close + 1;
    // После скобки идут поля с третьего: state(3) ppid(4) … utime(14)
    // stime(15). Нужны двенадцатое и тринадцатое по счёту отсюда.
    long long fields[13] = {};
    int got = 0;
    while (*p && got < 13) {
        while (*p == ' ') ++p;
        if (!*p) break;
        if (got == 0) {                      // state — буква, не число
            while (*p && *p != ' ') ++p;
            ++got;
            continue;
        }
        char* end = nullptr;
        fields[got] = std::strtoll(p, &end, 10);
        if (end == p) return -1;
        p = end;
        ++got;
    }
    if (got < 13) return -1;
    return (i64)(fields[11] + fields[12]);
}

bool parseCpuLine(const char* text, u64& busy, u64& total) {
    if (!text || std::strncmp(text, "cpu ", 4) != 0) return false;
    const char* p = text + 4;
    // user nice system idle iowait irq softirq steal — guest и
    // guest_nice уже входят в user и nice и второй раз не считаются.
    unsigned long long v[8] = {};
    int n = 0;
    while (n < 8) {
        char* end = nullptr;
        v[n] = std::strtoull(p, &end, 10);
        if (end == p) break;
        p = end;
        ++n;
    }
    if (n < 4) return false;
    u64 sum = 0;
    for (int i = 0; i < n; ++i) sum += v[i];
    const u64 idle = v[3] + (n > 4 ? v[4] : 0);   // простой и ожидание ввода-вывода
    total = sum;
    busy = sum >= idle ? sum - idle : 0;
    return true;
}

// ============================================================
// Чтение
// ============================================================

#if !defined(_WIN32)
namespace {

/// Небольшой файл /proc целиком. Пусто — не прочесть (на Android
/// /proc/stat закрыт для приложений с Android 8).
std::string readProc(const char* path) {
    std::string out;
    std::FILE* f = std::fopen(path, "rb");
    if (!f) return out;
    char buf[4096];
    usize n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
        out.append(buf, n);
        if (out.size() > (1u << 20)) break;
    }
    std::fclose(f);
    return out;
}

i64 kbToBytes(i64 kb) { return kb >= 0 ? kb * 1024 : -1; }

} // namespace
#endif

void readOsMemory(MemoryInfo& out) {
#if defined(_WIN32)
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        out.totalBytes = (i64)ms.ullTotalPhys;
        out.availBytes = (i64)ms.ullAvailPhys;
        out.availSource = "GlobalMemoryStatusEx";
    }
    PROCESS_MEMORY_COUNTERS pmc{};
    pmc.cb = sizeof(pmc);
    // K32-вариант живёт в kernel32 (Windows 7+): psapi.dll программе
    // не нужна (список разрешённых DLL — в CI).
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        out.rssBytes = (i64)pmc.WorkingSetSize;
        out.peakRssBytes = (i64)pmc.PeakWorkingSetSize;
    }
#else
    {
        const std::string mi = readProc("/proc/meminfo");
        out.totalBytes = kbToBytes(parseKbField(mi.c_str(), "MemTotal"));
        out.availBytes = kbToBytes(parseKbField(mi.c_str(), "MemAvailable"));
        if (out.availBytes >= 0) out.availSource = "MemAvailable";
    }
    {
        const std::string st = readProc("/proc/self/status");
        out.rssBytes = kbToBytes(parseKbField(st.c_str(), "VmRSS"));
        out.peakRssBytes = kbToBytes(parseKbField(st.c_str(), "VmHWM"));
    }
    {
        // smaps_rollup — ядро 4.14+: одна сводка вместо обхода всех
        // отображений по одному. Нет файла — PSS неизвестен.
        const std::string sr = readProc("/proc/self/smaps_rollup");
        out.pssBytes = kbToBytes(parseKbField(sr.c_str(), "Pss"));
    }
#  if defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 33))
    out.nativeHeapBytes = (i64)mallinfo2().uordblks;
#  elif defined(__ANDROID__)
    // То же число отдаёт Debug.getNativeHeapAllocatedSize.
    out.nativeHeapBytes = (i64)mallinfo().uordblks;
#  endif
#endif
}

void readCpuTimes(CpuTimes& out) {
#if defined(_WIN32)
    FILETIME c, e, k, u;
    auto sec = [](const FILETIME& f) {
        return (f64)(((u64)f.dwHighDateTime << 32) | f.dwLowDateTime) * 1e-7;
    };
    if (GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u))
        out.processSec = sec(k) + sec(u);
    FILETIME idle, kern, user;
    if (GetSystemTimes(&idle, &kern, &user)) {
        // Время ядра включает простой.
        out.deviceTotalSec = sec(kern) + sec(user);
        out.deviceBusySec = out.deviceTotalSec - sec(idle);
    }
#else
    const long hz = sysconf(_SC_CLK_TCK);
    if (hz <= 0) return;
    const i64 ticks = parseProcStatTicks(readProc("/proc/self/stat").c_str());
    if (ticks >= 0) out.processSec = (f64)ticks / (f64)hz;
    u64 busy = 0, total = 0;
    if (parseCpuLine(readProc("/proc/stat").c_str(), busy, total)) {
        out.deviceBusySec = (f64)busy / (f64)hz;
        out.deviceTotalSec = (f64)total / (f64)hz;
    }
#endif
}

DeviceInfo readDeviceInfo() {
    DeviceInfo d;
    d.cpuCount = std::thread::hardware_concurrency();
#if defined(_WIN32)
    d.os = "Windows";
#elif defined(__ANDROID__)
    auto prop = [](const char* name) {
        char v[96] = {};
        __system_property_get(name, v);
        return std::string(v);
    };
    const std::string maker = prop("ro.product.manufacturer");
    const std::string model = prop("ro.product.model");
    d.model = maker.empty() ? model : maker + " " + model;
    const std::string rel = prop("ro.build.version.release");
    const std::string sdk = prop("ro.build.version.sdk");
    if (!rel.empty()) d.os = "Android " + rel + (sdk.empty() ? "" : " (API " + sdk + ")");
    d.soc = prop("ro.soc.model");
#else
    struct utsname u{};
    if (uname(&u) == 0) d.os = std::string(u.sysname) + " " + u.release;
#endif
    return d;
}

// ============================================================
// Снимок в фоне
// ============================================================

struct SystemSampler::State {
    std::atomic<bool> alive{true};
    std::atomic<bool> busy{false};
    mutable std::mutex m;
    Sample latest;
    f64 lastRequest = -1e9;
    // Прошлое чтение процессора — для разности.
    CpuTimes prevCpu;
    f64 prevAt = -1.0;
    Services* services = nullptr;
};

SystemSampler::SystemSampler() : st_(std::make_shared<State>()) {}

SystemSampler::~SystemSampler() {
    st_->alive.store(false, std::memory_order_release);
    // Задача держит указатель на службы платформы, а они живут не
    // дольше нас: дожидаемся, пока она выйдет. Планировщик остановлен —
    // ждать некого: задача либо закончилась, либо не начнётся.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (st_->busy.load(std::memory_order_acquire) && jobs::gJobs.running() &&
           std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

void SystemSampler::request(Services& services, f64 now) {
    if (!jobs::gJobs.running()) return;
    if (now - st_->lastRequest < PERIOD_SEC) return;
    if (st_->busy.exchange(true, std::memory_order_acq_rel)) return;
    st_->lastRequest = now;
    st_->services = &services;
    auto* ctx = new std::shared_ptr<State>(st_);
    jobs::gJobs.submit(&SystemSampler::job, ctx);
}

SystemSampler::Sample SystemSampler::latest() const {
    std::lock_guard lk(st_->m);
    return st_->latest;
}

void SystemSampler::job(void* data) {
    std::unique_ptr<std::shared_ptr<State>> hold(static_cast<std::shared_ptr<State>*>(data));
    State& st = **hold;
    struct Done {
        std::atomic<bool>& b;
        ~Done() { b.store(false, std::memory_order_release); }
    } done{ st.busy };
    if (!st.alive.load(std::memory_order_acquire)) return;

    const f64 t0 = dbg::now();
    Sample s;
    if (st.services) st.services->sampleMemory(s.mem);
    CpuTimes cpu;
    readCpuTimes(cpu);
    const f64 t1 = dbg::now();
    s.at = t1;
    s.sampleMs = (f32)((t1 - t0) * 1000.0);

    const u32 cores = std::thread::hardware_concurrency();
    if (st.prevAt >= 0.0 && t1 > st.prevAt) {
        const f64 wall = t1 - st.prevAt;
        if (cpu.processSec >= 0.0 && st.prevCpu.processSec >= 0.0) {
            const f64 used = cpu.processSec - st.prevCpu.processSec;
            s.processCores = (f32)(used / wall);
            if (cores > 0) s.processCpuPct = (f32)(used / wall / cores * 100.0);
        }
        if (cpu.deviceTotalSec > 0.0 && st.prevCpu.deviceTotalSec > 0.0) {
            const f64 dt = cpu.deviceTotalSec - st.prevCpu.deviceTotalSec;
            const f64 db = cpu.deviceBusySec - st.prevCpu.deviceBusySec;
            if (dt > 0.0) s.deviceCpuPct = (f32)(db / dt * 100.0);
        }
    }
    st.prevCpu = cpu;
    st.prevAt = t1;

    std::lock_guard lk(st.m);
    st.latest = s;
}

} // namespace platform
