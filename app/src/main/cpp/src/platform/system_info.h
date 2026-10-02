/**
 * @file system_info.h
 * @brief Платформа: память и процессор устройства и процесса, сведения
 * об устройстве — для окна отладки.
 *
 * Всё, что неизвестно, — отрицательное число (-1): окно показывает его
 * как N/A, а не как ноль. Чтение недёшево (на Android память
 * устройства — вызов системной службы через JNI, PSS — обход всех
 * отображений процесса ядром), поэтому снимает его SystemSampler в
 * фоновой задаче не чаще раза в секунду и только пока окно открыто.
 */
#pragma once
#include "../core/types.h"
#include <atomic>
#include <memory>
#include <mutex>
#include <string>

namespace platform {

class Services;

/// Память устройства и процесса, байты. -1 — неизвестно.
struct MemoryInfo {
    // ---- Устройство ----
    i64 totalBytes     = -1;  ///< вся физическая память
    i64 availBytes     = -1;  ///< доступно приложениям (Android: availMem)
    i64 thresholdBytes = -1;  ///< Android: ниже этого система считает память кончившейся
    i8  lowMemory      = -1;  ///< Android: система в нехватке памяти (1/0; -1 — неизвестно)
    /// Откуда взято доступное: "ActivityManager", "MemAvailable",
    /// "GlobalMemoryStatusEx"; пусто — неоткуда.
    const char* availSource = "";

    // ---- Процесс ----
    i64 rssBytes        = -1; ///< резидентная память (VmRSS)
    i64 pssBytes        = -1; ///< PSS: общие страницы поделены между процессами
    i64 nativeHeapBytes = -1; ///< занято malloc (mallinfo)
    i64 javaHeapBytes   = -1; ///< Android: куча Java (Runtime: total − free)
    i64 peakRssBytes    = -1; ///< наибольшая резидентная за жизнь процесса (VmHWM)
};

/// Время процессора с начала, секунды. -1 — неизвестно.
struct CpuTimes {
    f64 processSec     = -1.0;  ///< процесс: user + system, все потоки
    f64 deviceBusySec  = -1.0;  ///< устройство: всё, кроме простоя (/proc/stat)
    f64 deviceTotalSec = -1.0;  ///< устройство: всё время всех ядер
};

/// Устройство — для шапки окна.
struct DeviceInfo {
    std::string model;     ///< «Xiaomi 23129RAA4G»; пусто — неизвестно
    std::string os;        ///< «Android 15 (API 35)», «Linux 6.8», «Windows»
    std::string soc;       ///< Android 12+: модель SoC; пусто — неизвестно
    u32 cpuCount = 0;      ///< логических ядер
};

/// Память средствами ОС: /proc на Linux и Android, Windows API на
/// Windows. Android дополняет её из ActivityManager (AndroidServices).
void readOsMemory(MemoryInfo& out);
/// Время процессора: /proc/self/stat и /proc/stat; GetProcessTimes и
/// GetSystemTimes на Windows. /proc/stat на Android 8+ закрыт — там
/// устройство остаётся неизвестным.
void readCpuTimes(CpuTimes& out);
/// Модель, ОС, ядра.
DeviceInfo readDeviceInfo();

// ---- Разбор текстов /proc: отдельно, чтобы проверить на образцах ----

/// Значение строки «Ключ:  12345 kB» в килобайтах; -1 — нет строки.
i64 parseKbField(const char* text, const char* key);
/// utime + stime из /proc/<pid>/stat, в тиках; -1 — не разобралось.
/// Имя процесса в скобках может содержать пробелы и скобки — поля
/// считаются от ПОСЛЕДНЕЙ закрывающей скобки.
i64 parseProcStatTicks(const char* text);
/// Первая строка «cpu …» /proc/stat: занятые и все тики; false — нет.
bool parseCpuLine(const char* text, u64& busy, u64& total);

/// Снимок памяти и процессора в фоне.
///
/// `request` зовут каждый кадр, пока окно отладки открыто: задача
/// ставится, только если прошлая закончилась и прошло `PERIOD_SEC`.
/// Главный поток никогда не ждёт чтения: он берёт последнее готовое.
class SystemSampler {
public:
    static constexpr f64 PERIOD_SEC = 1.0;

    struct Sample {
        MemoryInfo mem;
        f64 at = -1.0;           ///< когда снят (dbg::now); <0 — ещё не было
        f32 processCpuPct = -1;  ///< процесс, % всех ядер за прошлый период
        f32 processCores  = -1;  ///< процесс, ядер в среднем (1.0 — одно ядро целиком)
        f32 deviceCpuPct  = -1;  ///< устройство, % всех ядер
        f32 sampleMs      = -1;  ///< сколько длилось само чтение (фон)
    };

    SystemSampler();
    ~SystemSampler();
    SystemSampler(const SystemSampler&) = delete;
    SystemSampler& operator=(const SystemSampler&) = delete;

    /// Поставить чтение в фон, если пора. `services` должен жить, пока
    /// жив сэмплер.
    void request(Services& services, f64 now);
    /// Последний готовый снимок.
    Sample latest() const;

private:
    struct State;
    std::shared_ptr<State> st_;
    static void job(void* data);
};

} // namespace platform
