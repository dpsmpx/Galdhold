/**
 * @file debug_report.h
 * @brief Окно отладки: что показать — страницы из готового снимка.
 *
 * Сбор и показ разделены (ROADMAP/Расширение отладочной информации.md,
 * §1): замеры копит движковый сборщик (core/debug_metrics.h), память и
 * процессор снимает SystemSampler в фоне, состояние игры main.cpp
 * кладёт в GameState раз в секунду и только при открытом окне. Здесь
 * из этих трёх снимков собираются строки «подпись — значение — уровень»;
 * экран (ui/debug_window.cpp) их только рисует.
 *
 * Правила:
 *   - неизвестное — «N/A», не ноль (§18): каждый источник различает
 *     «не знаю» (seen() == false, -1) и «ноль»;
 *   - цвет — признак возможной технической беды, а не «число большое»
 *     (§9): пороги собраны в одной таблице `thresholds()`, у остальных
 *     значений уровня нет;
 *   - подписи — на английском: это инструмент разработчика, в выпуск
 *     он не идёт (флаг VOXEL_DEV_TOOLS), а технические термины по-русски
 *     со снимка экрана читаются хуже.
 */
#pragma once
#include "../core/debug_metrics.h"

/// Инструменты разработчика в сборке: окно отладки и вход в него. По
/// умолчанию есть; выпуск собирается с VOXEL_DEV_TOOLS=0 (план защиты,
/// шаг 2.6: без отладочных входов).
#ifndef VOXEL_DEV_TOOLS
#define VOXEL_DEV_TOOLS 1
#endif
#include "../core/log_ring.h"
#include "../platform/system_info.h"
#include <string>
#include <vector>

namespace dbg {

// ============================================================
// Вкладки и строки
// ============================================================

enum class Tab : u8 { Overview = 0, Rendering, World, Gameplay, Memory, Logs, Count };
constexpr u32 TAB_COUNT = (u32)Tab::Count;
const char* tabName(Tab t);

/// Строка страницы: подпись слева, значение справа.
struct Row {
    std::string label;
    std::string value;
    Level level = Level::Normal;
};

/// Блок страницы с заголовком.
struct Section {
    std::string title;
    std::vector<Row> rows;
};

/// Страница — блоки по порядку; экран раскладывает их по колонкам.
struct Page {
    std::vector<Section> sections;
};

// ============================================================
// Состояние игры для окна
// ============================================================

/// То, чего нет в сборщике: счётчики рендера, состояние мира и игрока.
/// Заполняет main.cpp раз в секунду, пока окно открыто. Отрицательное
/// и пустое — неизвестно (N/A).
struct GameState {
    // ---- Сборка и устройство ----
    std::string build;        ///< коммит сборки (VOXEL_BUILD_SHA); пусто — не встроен
    std::string buildType;    ///< "debug" или "release"
    std::string gpu;          ///< имя устройства Vulkan
    std::string api;          ///< "Vulkan 1.3.255"
    std::string present;      ///< режим показа: FIFO, MAILBOX, IMMEDIATE
    u32 swapImages = 0;       ///< картинок в цепочке показа
    u32 workers = 0;          ///< воркеров планировщика
    platform::DeviceInfo device;

    // ---- Кадр ----
    f32  presentedFps = -1.f; ///< показано кадров в секунду (по цепочке показа)
    f32  targetFps = -1.f;    ///< цель: предел частоты из настроек; без предела — 60
    bool gpuTiming = false;   ///< у устройства есть метки времени GPU
    bool passTiming = false;  ///< метки по проходам включены (gpu_pass_timing)

    // ---- Рендер, последний кадр ----
    u32 drawnChunks = 0, consideredChunks = 0, culledChunks = 0;
    u32 emptyChunks = 0, waitingChunks = 0;
    u32 drawnVertices = 0, drawnIndices = 0;
    u32 mobInstances = 0, npcInstances = 0, itemInstances = 0, projInstances = 0;
    u32 uiVertices = 0;
    u32 shadowCascades = 0, lights = 0;
    u32 sceneW = 0, sceneH = 0, screenW = 0, screenH = 0, scalePct = 0, samples = 0;
    std::string preset;       ///< пресет графики: "auto/medium", "high"…
    i32 viewDistance = -1;    ///< дальность, чанков

    // ---- Мир ----
    bool inWorld = false;
    f32  posX = 0.f, posY = 0.f, posZ = 0.f;
    i32  chunkX = 0, chunkY = 0, chunkZ = 0;
    u64  seed = 0;
    std::string worldName;
    std::string biome;
    f32  timeOfDay = -1.f;    ///< 0..1 от полуночи
    u32  day = 0;
    std::string sky;          ///< погода: ясно, облачно, дождь…
    f32  precip = -1.f;       ///< осадки 0..1
    f32  tickHz = 0.f;        ///< тактов симуляции в секунду (по часам такта)
    f64  worldSeconds = -1.0; ///< мировое время, с
    u32  loadedChunks = 0, generatedChunks = 0;
    u32  queueGenerating = 0, queueMeshing = 0, readyMeshes = 0;
    i64  worldBytes = -1;     ///< вокселей загруженных чанков, байты (VoxelWorld::residentBytes)
    i64  worldBudget = -1;    ///< потолок памяти мира, байты

    // ---- Сущности ----
    u32 entities = 0;         ///< живых сущностей в реестре
    u32 mobs = 0, npcs = 0, items = 0, projectiles = 0;

    // ---- Игрок ----
    i32 level = -1;
    f32 hp = -1.f, hpMax = -1.f, stamina = -1.f, staminaMax = -1.f;
    f32 mana = -1.f, manaMax = -1.f;
    f32 resonance = -1.f, resonanceMax = -1.f;
    std::string weapon;
    std::string target;       ///< имя цели; пусто — цели нет
    std::string targetType;   ///< моб, житель
    u32 statusEffects = 0;
    std::string quest;        ///< следимое задание
    i32 saveSlot = -1;
};

// ============================================================
// Пороги — одна таблица
// ============================================================

/// Пороги окна. Обоснование каждого — в аудите достоверности
/// (docs/DEBUG_WINDOW.md); у всего остального уровня нет.
struct Thresholds {
    Threshold frameMs;        ///< кадр процессора: бюджет 60 кадров — 16,7 мс
    Threshold fps;            ///< показано кадров в секунду
    Threshold gpuMs;          ///< кадр GPU
    Threshold updateMs;       ///< логика кадра: половина бюджета — уже тревожно
    Threshold ticksPerFrame;  ///< такты догоняют часы
    Threshold jobBusyPct;     ///< воркеры заняты всё окно
    Threshold chunkLatencyMs; ///< от заказа чанка до его меша на GPU
    Threshold availRamPct;    ///< доступно памяти, % всей (если нет порога Android)
};
const Thresholds& thresholds();

/// Давление на память: Android `lowMemory` — критично; доступно меньше
/// полутора порогов системы — предупреждение; без порога — по доле
/// доступной памяти. Неизвестно — Normal.
Level memoryPressure(const platform::MemoryInfo& m);
const char* levelName(Level l);

// ============================================================
// Общая оценка производительности
// ============================================================

/// Ступень оценки: от лучшей к худшей.
enum class Grade : u8 { Excellent = 0, Good, Normal, Bad, Critical };
constexpr u32 GRADE_COUNT = 5;
/// «excellent», «good», «normal», «bad», «critical».
const char* gradeName(Grade g);
/// Ступень по баллу 0..100: от 90 — отлично, от 75 — хорошо, от 55 —
/// нормально, от 35 — плохо, ниже — критично.
Grade gradeOf(f32 score);
/// Уровень тревоги, которым красится балл в строках страницы: плохо —
/// предупреждение, критично — тревога.
Level gradeLevel(Grade g);

/// Один учтённый показатель.
struct ScoreFactor {
    const char* name = "";
    f32 score  = 0.f;     ///< 0..100
    f32 weight = 0.f;
    std::string value;    ///< что измерено, для строки страницы
};

/// Общая оценка: одно число 0..100 из всех важных показателей кадра,
/// памяти и подгрузки мира.
///
/// Каждый показатель переводится в балл по четырём опорам (хорошо,
/// порог предупреждения, порог тревоги, ноль; опоры кадра — от бюджета
/// цели, 1000 / targetFps мс), баллы усредняются с весами, а итог не
/// выше худшего балла плюс 30 (одна беда не тонет в среднем) и не выше
/// балла показанных кадров (их видит игрок). Чего не измерили — в
/// оценку не входит; не измерили ничего — N/A.
/// Формула и опоры — docs/DEBUG_WINDOW.md.
struct PerfScore {
    f32 score = -1.f;     ///< 0..100; <0 — N/A
    Grade grade = Grade::Normal;
    std::vector<ScoreFactor> factors;
    i32 weakest = -1;     ///< номер худшего в factors; <0 — нет
    bool known() const { return score >= 0.f; }
};

/// Балл одного показателя по опорам. Для «больше — хуже»
/// good < warn < crit < zero: до good — 100, на warn — 70, на crit —
/// 35, с zero — 0, между опорами — по прямой. Для «меньше — хуже»
/// (lowIsBad) опоры идут по убыванию.
f32 factorScore(f32 v, f32 good, f32 warn, f32 crit, f32 zero, bool lowIsBad = false);

// ============================================================
// Форматирование
// ============================================================

/// «N/A» — общий для всех вид неизвестного.
extern const char* const NA;

std::string fmtMs(f32 ms);                 ///< «16.4 ms»
std::string fmtBytes(i64 bytes);           ///< «182 MB», «2.8 GB»; <0 — N/A
std::string fmtPct(f32 pct);               ///< «2.4%»; <0 — N/A
std::string fmtCount(f64 n);               ///< «1234», «12.3K»
/// Поток: «avg 4.1 / max 9.8 ms»; без значений за окно — N/A.
std::string fmtStream(const Stat& s, bool withMax);
/// Событие: «last 2.4 ms, 17/s, 0.7 s ago»; не было — N/A.
std::string fmtEvent(const Stat& s, f64 now, const char* unit);

// ============================================================
// Страницы
// ============================================================

/// Всё, из чего строятся страницы.
struct Inputs {
    const Snapshot& snap;
    const platform::SystemSampler::Sample& sys;
    const GameState& game;
    f64 now;
};

/// Шапка окна — на всех вкладках: сборка, устройство, API, FPS, кадр,
/// память приложения и доступная. Строки по одной на ячейку.
std::vector<Row> buildHeader(const Inputs& in);

/// Страница вкладки. Logs — пустая: у журнала своя модель (LogView).
/// На обзоре первым блоком — общая оценка и её составляющие.
Page buildPage(Tab tab, const Inputs& in);

/// Общая оценка производительности (PerfScore) по тем же снимкам.
PerfScore perfScore(const Inputs& in);

// ============================================================
// Вкладка «Журнал»
// ============================================================

/// Модель вкладки «Журнал»: что видно, а не как нарисовано.
///
/// Строки — копия хвоста кольца (crash::recentLog), добираются по номеру
/// с последнего раза: при открытом окне — только новые. «Clear view»
/// прячет всё, что было до нажатия, — файл журнала и кольцо не трогает.
/// Автопрокрутка выключается, когда пользователь сам увёл список от
/// конца, и включается «Jump to latest».
class LogView {
public:
    /// Сколько строк держим у себя — столько же, сколько кольцо.
    static constexpr usize MAX_LINES = crash::LogRing::DEFAULT_CAPACITY;

    /// Забрать новые строки кольца. true — что-то изменилось.
    bool pull(const crash::LogRing& ring);

    void setFilter(crash::LevelFilter f);
    crash::LevelFilter filter() const { return filter_; }

    /// Спрятать всё, что пришло до этого момента.
    void clearView();
    /// Номер первой строки, видимой после «Clear view».
    u64 clearedBefore() const { return clearedBefore_; }

    /// Видимые строки: после очистки и через фильтр, по порядку.
    const std::vector<const crash::LogEntry*>& visible();
    /// Меняется, когда меняется видимый список: экран по нему
    /// пересобирает переносы.
    u64 version() const { return version_; }

    bool autoscroll() const { return autoscroll_; }
    void setAutoscroll(bool on) { autoscroll_ = on; }
    /// Пользователь прокрутил сам: ушёл от конца — автопрокрутка
    /// выключается; вернулся к концу — не включается сама (как просили:
    /// не возвращать насильно), её включает jumpToLatest.
    void userScrolled(bool atEnd);
    void jumpToLatest() { autoscroll_ = true; }

    usize total() const { return lines_.size(); }

private:
    std::vector<crash::LogEntry> lines_;
    std::vector<const crash::LogEntry*> visible_;
    u64 next_ = 0;
    u64 clearedBefore_ = 0;
    u64 version_ = 1;
    u64 builtFor_ = 0;
    crash::LevelFilter filter_ = crash::LevelFilter::All;
    bool autoscroll_ = true;
};

} // namespace dbg
