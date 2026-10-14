/**
 * @file debug_report.cpp
 * @brief Окно отладки: страницы из готового снимка.
 */
#include "debug_report.h"
#include "game_metrics.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include <cstddef>
#include <utility>

namespace dbg {

const char* const NA = "N/A";

const char* tabName(Tab t) {
    switch (t) {
        case Tab::Overview:  return "Overview";
        case Tab::Rendering: return "Rendering";
        case Tab::World:     return "World";
        case Tab::Gameplay:  return "Gameplay";
        case Tab::Memory:    return "Memory";
        case Tab::Logs:      return "Logs";
        default:             return "?";
    }
}

const char* levelName(Level l) {
    switch (l) {
        case Level::Warning:  return "warning";
        case Level::Critical: return "critical";
        default:              return "normal";
    }
}

// ============================================================
// Пороги
// ============================================================

const Thresholds& thresholds() {
    // Бюджет кадра — 60 кадров в секунду (16,7 мс): цель игры на
    // телефонах среднего класса. Предупреждение — ниже 50 кадров
    // (20 мс), тревога — ниже 30 (33,3 мс): там рывки видны глазом.
    static const Thresholds t = [] {
        Thresholds x;
        x.frameMs        = { 20.f, 33.4f, false };
        x.fps            = { 50.f, 30.f, true };
        x.gpuMs          = { 16.7f, 33.4f, false };
        // Логика — половина бюджета кадра: больше — рисованию не
        // останется, сколько бы ни стоил GPU.
        x.updateMs       = { 8.3f, 16.7f, false };
        // Тактов на кадр больше одного-двух — симуляция догоняет часы
        // (core::FixedStep): кадры медленнее такта.
        x.ticksPerFrame  = { 1.5f, 3.f, false };
        // Воркеры заняты почти всё окно — новые чанки ждут в очереди.
        x.jobBusyPct     = { 85.f, 98.f, false };
        // Чанк, видимый через секунды после заказа, — дыра в мире у
        // игрока на глазах.
        x.chunkLatencyMs = { 1500.f, 4000.f, false };
        // Без порога Android: меньше десятой доли памяти — тесно.
        x.availRamPct    = { 10.f, 5.f, true };
        return x;
    }();
    return t;
}

Level memoryPressure(const platform::MemoryInfo& m) {
    if (m.lowMemory == 1) return Level::Critical;
    if (m.availBytes >= 0 && m.thresholdBytes > 0) {
        if (m.availBytes <= m.thresholdBytes) return Level::Critical;
        if ((f64)m.availBytes < 1.5 * (f64)m.thresholdBytes) return Level::Warning;
        return Level::Normal;
    }
    if (m.availBytes >= 0 && m.totalBytes > 0)
        return classify((f32)(100.0 * (f64)m.availBytes / (f64)m.totalBytes),
                        thresholds().availRamPct);
    return Level::Normal;
}

// ============================================================
// Форматирование
// ============================================================

namespace {

std::string fmt(const char* f, double a) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), f, a);
    return buf;
}

/// Значение со знаками после запятой по величине: 0.42, 4.2, 42.
std::string num(f64 v) {
    const f64 a = std::fabs(v);
    if (a < 10.0)  return fmt("%.2f", v);
    if (a < 100.0) return fmt("%.1f", v);
    return fmt("%.0f", v);
}

Row row(const char* label, std::string value, Level level = Level::Normal) {
    return Row{ label, std::move(value), level };
}

/// Строка потока миллисекунд: среднее за окно, по желанию наибольшее;
/// уровень — по порогу от среднего.
Row msRow(const char* label, const Stat& s, bool withMax, const Threshold* t = nullptr) {
    Level lv = Level::Normal;
    if (t && s.fresh()) lv = classify(withMax ? s.avg : s.avg, *t);
    return row(label, fmtStream(s, withMax), lv);
}

/// Состояние, снятое раз в окно (очередь задач): последнее значение.
std::string stateValue(const Stat& s, const char* unit = "") {
    if (!s.seen()) return NA;
    return num(s.last) + unit;
}

std::string intStr(i64 v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%lld", (long long)v);
    return buf;
}

std::string orNa(const std::string& s) { return s.empty() ? std::string(NA) : s; }

std::string pair(f32 v, f32 max) {
    if (v < 0.f) return NA;
    if (max <= 0.f) return num(v);
    return num(v) + " / " + num(max);
}

} // namespace

std::string fmtMs(f32 ms) {
    if (!std::isfinite(ms) || ms < 0.f) return NA;
    return num(ms) + " ms";
}

std::string fmtBytes(i64 bytes) {
    if (bytes < 0) return NA;
    const f64 mb = (f64)bytes / (1024.0 * 1024.0);
    if (mb >= 1024.0) return fmt("%.2f GB", mb / 1024.0);
    if (mb >= 10.0)   return fmt("%.0f MB", mb);
    return fmt("%.1f MB", mb);
}

std::string fmtPct(f32 pct) {
    if (!std::isfinite(pct) || pct < 0.f) return NA;
    return fmt(pct < 10.f ? "%.1f%%" : "%.0f%%", pct);
}

std::string fmtCount(f64 n) {
    if (!std::isfinite(n) || n < 0.0) return NA;
    if (n >= 1e6) return fmt("%.2fM", n / 1e6);
    if (n >= 1e4) return fmt("%.1fK", n / 1e3);
    return fmt("%.0f", n);
}

std::string fmtStream(const Stat& s, bool withMax) {
    if (!s.fresh()) return NA;
    std::string out = num(s.avg);
    if (withMax) out += " / max " + num(s.max);
    return out + " ms";
}

std::string fmtEvent(const Stat& s, f64 now, const char* unit) {
    if (!s.seen()) return NA;
    std::string out = "last " + num(s.last) + unit;
    if (s.fresh()) out += ", " + num(s.rate) + "/s";
    // Давность — всегда числом: «только что» со снимка экрана не
    // отличить от «секунду назад».
    char ago[32];
    std::snprintf(ago, sizeof(ago), ", %.1f s ago", (double)s.age(now));
    return out + ago;
}

// ============================================================
// Шапка
// ============================================================

std::vector<Row> buildHeader(const Inputs& in) {
    const GameState& g = in.game;
    const Stat& frame = in.snap[FrameMs];
    std::vector<Row> h;
    h.push_back(row("Galdhold", g.buildType.empty() ? std::string("debug") : g.buildType));
    h.push_back(row("Build", orNa(g.build)));
    h.push_back(row("Device", orNa(g.device.model)));
    h.push_back(row("OS", orNa(g.device.os)));
    h.push_back(row("API", orNa(g.api)));
    h.push_back(row("FPS", g.presentedFps >= 0.f ? num(g.presentedFps) : std::string(NA),
                    g.presentedFps >= 0.f ? classify(g.presentedFps, thresholds().fps)
                                          : Level::Normal));
    h.push_back(row("Frame", fmtStream(frame, false),
                    frame.fresh() ? classify(frame.avg, thresholds().frameMs) : Level::Normal));
    const platform::MemoryInfo& m = in.sys.mem;
    h.push_back(row("App", fmtBytes(m.pssBytes >= 0 ? m.pssBytes : m.rssBytes)));
    h.push_back(row("RAM avail", fmtBytes(m.availBytes), memoryPressure(m)));
    return h;
}

// ============================================================
// Общая оценка производительности
// ============================================================

const char* gradeName(Grade g) {
    switch (g) {
        case Grade::Excellent: return "excellent";
        case Grade::Good:      return "good";
        case Grade::Normal:    return "normal";
        case Grade::Bad:       return "bad";
        default:               return "critical";
    }
}

Grade gradeOf(f32 score) {
    if (score >= 90.f) return Grade::Excellent;
    if (score >= 75.f) return Grade::Good;
    if (score >= 55.f) return Grade::Normal;
    if (score >= 35.f) return Grade::Bad;
    return Grade::Critical;
}

Level gradeLevel(Grade g) {
    if (g == Grade::Critical) return Level::Critical;
    if (g == Grade::Bad)      return Level::Warning;
    return Level::Normal;
}

f32 factorScore(f32 v, f32 good, f32 warn, f32 crit, f32 zero, bool lowIsBad) {
    // «Меньше — хуже» сводится к «больше — хуже» сменой знака.
    if (lowIsBad) { v = -v; good = -good; warn = -warn; crit = -crit; zero = -zero; }
    auto along = [v](f32 x0, f32 x1, f32 y0, f32 y1) {
        return y0 + (y1 - y0) * (v - x0) / (x1 - x0);
    };
    if (!(v > good)) return 100.f;              // и не число — не наказывать
    if (v <= warn)   return along(good, warn, 100.f, 70.f);
    if (v <= crit)   return along(warn, crit, 70.f, 35.f);
    if (v <  zero)   return along(crit, zero, 35.f, 0.f);
    return 0.f;
}

namespace {

/// Итог не выше худшего балла плюс столько: один показатель в нуле
/// держит всю оценку в «критично», сколько бы ни было хорошего рядом.
constexpr f32 CAP_ABOVE_WORST = 30.f;

} // namespace

PerfScore perfScore(const Inputs& in) {
    PerfScore out;
    const Snapshot& s = in.snap;
    const GameState& g = in.game;
    // Бюджет кадра — от цели игрока: предел 30 кадров не «плохо», а
    // выбор. Пороги таблицы thresholds() при цели 60 совпадают с
    // опорами ниже (бюджет 16,7 мс).
    const f32 target = g.targetFps > 0.f ? g.targetFps : 60.f;
    const f32 B = 1000.f / target;
    auto add = [&](const char* name, f32 weight, f32 score, std::string value) {
        out.factors.push_back(ScoreFactor{ name, score, weight, std::move(value) });
    };

    f32 fpsScore = 100.f;
    if (g.presentedFps >= 0.f) {
        fpsScore = factorScore(g.presentedFps, 0.97f * target, target * 5.f / 6.f,
                               0.5f * target, 0.25f * target, true);
        add("FPS", 3.f, fpsScore, num(g.presentedFps) + " / " + num(target));
    }
    const Stat& frame = s[FrameMs];
    if (frame.fresh()) {
        add("CPU frame", 1.5f, factorScore(frame.avg, 1.05f * B, 1.2f * B, 2.f * B, 4.f * B),
            fmtMs(frame.avg));
        // Рывок — наибольший кадр окна: среднее его прячет.
        add("Spikes", 2.f, factorScore(frame.max, 1.5f * B, 2.5f * B, 5.f * B, 12.f * B),
            "max " + fmtMs(frame.max));
    }
    if (g.gpuTiming && s[GpuMs].fresh())
        add("GPU frame", 2.f, factorScore(s[GpuMs].avg, 0.75f * B, B, 2.f * B, 4.f * B),
            fmtMs(s[GpuMs].avg));
    if (s[UpdateMs].fresh())
        add("Logic", 1.5f, factorScore(s[UpdateMs].avg, 0.25f * B, 0.5f * B, B, 2.f * B),
            fmtMs(s[UpdateMs].avg));

    // Память — по тем же правилам, что memoryPressure: доля порога
    // Android, без него — доля всей памяти.
    const platform::MemoryInfo& m = in.sys.mem;
    f32 mem = -1.f;
    std::string memValue;
    if (m.availBytes >= 0 && m.thresholdBytes > 0) {
        mem = factorScore((f32)((f64)m.availBytes / (f64)m.thresholdBytes),
                          3.f, 1.5f, 1.f, 0.5f, true);
        memValue = fmtBytes(m.availBytes) + " free";
    } else if (m.availBytes >= 0 && m.totalBytes > 0) {
        const f32 pct = (f32)(100.0 * (f64)m.availBytes / (f64)m.totalBytes);
        mem = factorScore(pct, 25.f, 10.f, 5.f, 2.f, true);
        memValue = fmtPct(pct) + " free";
    }
    if (m.lowMemory == 1) {
        mem = mem < 0.f ? 20.f : std::min(mem, 20.f);
        memValue = "low memory";
    }
    if (mem >= 0.f) add("Memory", 1.5f, mem, memValue);

    const Stat& lat = s[ChunkLoadLatencyMs];
    if (lat.fresh())
        add("Chunk latency", 1.f, factorScore(lat.avg, 600.f, 1500.f, 4000.f, 10000.f),
            fmtMs(lat.avg));

    if (out.factors.empty()) return out;
    f64 sum = 0.0, weights = 0.0;
    f32 worst = 101.f;
    for (usize i = 0; i < out.factors.size(); ++i) {
        const ScoreFactor& f = out.factors[i];
        sum += (f64)f.weight * f.score;
        weights += f.weight;
        if (f.score < worst) { worst = f.score; out.weakest = (i32)i; }
    }
    if (worst >= 100.f) out.weakest = -1;
    // Показанные кадры — то, что в итоге видит игрок: хорошие логика и
    // память не делают 25 кадров при цели 60 «плохими» вместо
    // «критичных». Прочие показатели объясняют, почему так, и
    // предупреждают о запасе.
    const f32 total = std::min({ (f32)(sum / weights), worst + CAP_ABOVE_WORST, fpsScore });
    // Целым: на экране число целое, и ступень обязана с ним совпадать.
    out.score = std::round(std::clamp(total, 0.f, 100.f));
    out.grade = gradeOf(out.score);
    return out;
}

// ============================================================
// Страницы
// ============================================================

namespace {

void perfSection(Page& p, const Inputs& in) {
    const PerfScore ps = perfScore(in);
    Section sec{ "Performance", {} };
    if (!ps.known()) {
        sec.rows.push_back(row("Score", NA));
        p.sections.push_back(std::move(sec));
        return;
    }
    sec.rows.push_back(row("Score", intStr((i64)ps.score) + " (" + gradeName(ps.grade) + ")",
                           gradeLevel(ps.grade)));
    const f32 target = in.game.targetFps > 0.f ? in.game.targetFps : 60.f;
    sec.rows.push_back(row("Target", num(target) + " fps (" + fmtMs(1000.f / target) + ")"));
    for (const ScoreFactor& f : ps.factors)
        sec.rows.push_back(row(f.name, f.value + "  [" + intStr((i64)std::round(f.score)) + "]",
                               gradeLevel(gradeOf(f.score))));
    sec.rows.push_back(row("Weakest", ps.weakest >= 0 ? ps.factors[(usize)ps.weakest].name
                                                      : "none"));
    p.sections.push_back(std::move(sec));
}

void frameSection(Page& p, const Inputs& in) {
    const Thresholds& t = thresholds();
    const Snapshot& s = in.snap;
    Section sec{ "Frame", {} };
    const GameState& g = in.game;
    sec.rows.push_back(row("FPS (presented)",
        g.presentedFps >= 0.f ? num(g.presentedFps) : std::string(NA),
        g.presentedFps >= 0.f ? classify(g.presentedFps, t.fps) : Level::Normal));
    sec.rows.push_back(msRow("CPU frame", s[FrameMs], true, &t.frameMs));
    if (s[FrameMs].fresh())
        sec.rows.push_back(row("CPU frame min", fmtMs(s[FrameMs].min)));
    sec.rows.push_back(msRow("Logic", s[UpdateMs], true, &t.updateMs));
    sec.rows.push_back(msRow("Prepare", s[PrepareMs], false));
    sec.rows.push_back(msRow("Wait (acquire)", s[WaitMs], true));
    sec.rows.push_back(msRow("Record", s[RecordMs], true));
    sec.rows.push_back(msRow("UI build", s[UiMs], false));
    sec.rows.push_back(msRow("Submit+present", s[SubmitMs], true));
    sec.rows.push_back(msRow("Pace (limit)", s[PaceMs], false));
    sec.rows.push_back(row("Frames", s[FrameMs].fresh() ? intStr(s[FrameMs].count) : std::string(NA)));
    p.sections.push_back(std::move(sec));
}

void gpuSection(Page& p, const Inputs& in, bool passes) {
    const Snapshot& s = in.snap;
    const GameState& g = in.game;
    Section sec{ "GPU", {} };
    if (!g.gpuTiming) {
        sec.rows.push_back(row("GPU frame", "N/A (no timestamps)"));
    } else {
        sec.rows.push_back(msRow("GPU frame", s[GpuMs], true, &thresholds().gpuMs));
    }
    // Загрузку GPU в процентах Vulkan не даёт, а счётчики
    // производителей не подключены: только N/A (§18).
    sec.rows.push_back(row("GPU utilization", NA));
    sec.rows.push_back(row("Device", orNa(g.gpu)));
    if (passes) {
        static const char* const NAMES[] = { "Terrain", "Entities", "Sky", "Water", "Outline", "UI" };
        if (!g.passTiming) {
            sec.rows.push_back(row("Pass timing", "off (gpu_pass_timing)"));
        } else {
            for (u32 i = 0; i < 6; ++i)
                sec.rows.push_back(msRow(NAMES[i], s[GpuPass0 + i], false));
        }
    }
    p.sections.push_back(std::move(sec));
}

void cpuSection(Page& p, const Inputs& in) {
    const Snapshot& s = in.snap;
    const auto& sys = in.sys;
    Section sec{ "CPU / Jobs", {} };
    sec.rows.push_back(row("Device CPU", fmtPct(sys.deviceCpuPct)));
    sec.rows.push_back(row("Process CPU", sys.processCpuPct >= 0.f
        ? fmtPct(sys.processCpuPct) + " (" + num(sys.processCores) + " cores)"
        : std::string(NA)));
    sec.rows.push_back(row("Cores", in.game.device.cpuCount ? intStr(in.game.device.cpuCount)
                                                            : std::string(NA)));
    sec.rows.push_back(row("Workers", in.game.workers ? intStr(in.game.workers) : std::string(NA)));
    sec.rows.push_back(row("Job queue", stateValue(s[JobQueue])));
    sec.rows.push_back(row("Jobs/s", stateValue(s[JobsPerSec])));
    const Stat& busy = s[JobBusyPct];
    sec.rows.push_back(row("Worker busy", busy.seen() ? fmtPct(busy.last) : std::string(NA),
                           busy.seen() ? classify(busy.last, thresholds().jobBusyPct)
                                       : Level::Normal));
    sec.rows.push_back(row("Ticks/frame", s[TicksPerFrame].fresh() ? num(s[TicksPerFrame].avg)
                                                                   : std::string(NA),
                           s[TicksPerFrame].fresh()
                               ? classify(s[TicksPerFrame].avg, thresholds().ticksPerFrame)
                               : Level::Normal));
    p.sections.push_back(std::move(sec));
}

void memorySummary(Page& p, const Inputs& in) {
    const platform::MemoryInfo& m = in.sys.mem;
    Section sec{ "Memory", {} };
    const i64 app = m.pssBytes >= 0 ? m.pssBytes : m.rssBytes;
    sec.rows.push_back(row(m.pssBytes >= 0 ? "App (PSS)" : "App (RSS)", fmtBytes(app)));
    std::string avail = fmtBytes(m.availBytes);
    if (m.availBytes >= 0 && m.totalBytes > 0) avail += " / " + fmtBytes(m.totalBytes);
    sec.rows.push_back(row("Available", avail, memoryPressure(m)));
    sec.rows.push_back(row("Available %", m.availBytes >= 0 && m.totalBytes > 0
        ? fmtPct((f32)(100.0 * (f64)m.availBytes / (f64)m.totalBytes)) : std::string(NA)));
    sec.rows.push_back(row("App / total", app >= 0 && m.totalBytes > 0
        ? fmtPct((f32)(100.0 * (f64)app / (f64)m.totalBytes)) : std::string(NA)));
    sec.rows.push_back(row("Pressure", levelName(memoryPressure(m)), memoryPressure(m)));
    p.sections.push_back(std::move(sec));
}

void worldSummary(Page& p, const Inputs& in) {
    const GameState& g = in.game;
    const Snapshot& s = in.snap;
    Section sec{ "World", {} };
    if (!g.inWorld) {
        sec.rows.push_back(row("World", "not loaded"));
        p.sections.push_back(std::move(sec));
        return;
    }
    sec.rows.push_back(row("Chunk", intStr(g.chunkX) + " " + intStr(g.chunkY) + " " + intStr(g.chunkZ)));
    sec.rows.push_back(row("Loaded / drawn", intStr(g.loadedChunks) + " / " + intStr(g.drawnChunks)));
    sec.rows.push_back(row("Generating", intStr(g.queueGenerating)));
    sec.rows.push_back(row("Meshing", intStr(g.queueMeshing)));
    sec.rows.push_back(row("Gen chunk", fmtStream(s[ChunkGenMs], true)));
    sec.rows.push_back(row("Mesh chunk", fmtStream(s[ChunkMeshMs], true)));
    const Stat& lat = s[ChunkLoadLatencyMs];
    sec.rows.push_back(row("Load latency", fmtStream(lat, true),
                           lat.fresh() ? classify(lat.avg, thresholds().chunkLatencyMs)
                                       : Level::Normal));
    sec.rows.push_back(row("Entities", intStr(g.entities)));
    p.sections.push_back(std::move(sec));
}

Page overview(const Inputs& in) {
    Page p;
    perfSection(p, in);
    frameSection(p, in);
    gpuSection(p, in, false);
    cpuSection(p, in);
    memorySummary(p, in);
    worldSummary(p, in);
    return p;
}

Page rendering(const Inputs& in) {
    const GameState& g = in.game;
    const Snapshot& s = in.snap;
    Page p;
    frameSection(p, in);
    gpuSection(p, in, true);

    Section draw{ "Draw data", {} };
    draw.rows.push_back(row("Draw calls", s[DrawCalls].fresh() ? num(s[DrawCalls].avg)
                                                               : std::string(NA)));
    draw.rows.push_back(row("Chunks drawn", intStr(g.drawnChunks)));
    draw.rows.push_back(row("Considered", intStr(g.consideredChunks)));
    draw.rows.push_back(row("Culled", intStr(g.culledChunks)));
    draw.rows.push_back(row("Empty / no mesh", intStr(g.emptyChunks) + " / " + intStr(g.waitingChunks)));
    draw.rows.push_back(row("Terrain vertices", fmtCount(g.drawnVertices)));
    draw.rows.push_back(row("Terrain indices", fmtCount(g.drawnIndices)));
    draw.rows.push_back(row("Mobs / NPC", intStr(g.mobInstances) + " / " + intStr(g.npcInstances)));
    draw.rows.push_back(row("Items / projectiles", intStr(g.itemInstances) + " / " + intStr(g.projInstances)));
    draw.rows.push_back(row("UI vertices", fmtCount(g.uiVertices)));
    p.sections.push_back(std::move(draw));

    Section vk{ "Vulkan", {} };
    vk.rows.push_back(row("API", orNa(g.api)));
    vk.rows.push_back(row("Present", orNa(g.present)));
    vk.rows.push_back(row("Swap images", g.swapImages ? intStr(g.swapImages) : std::string(NA)));
    vk.rows.push_back(row("Scene", g.sceneW ? intStr(g.sceneW) + "x" + intStr(g.sceneH) + " ("
                                                + intStr(g.scalePct) + "%)" : std::string(NA)));
    vk.rows.push_back(row("Screen", g.screenW ? intStr(g.screenW) + "x" + intStr(g.screenH)
                                              : std::string(NA)));
    vk.rows.push_back(row("MSAA samples", g.samples ? intStr(g.samples) : std::string(NA)));
    vk.rows.push_back(row("Shadow cascades", intStr(g.shadowCascades)));
    vk.rows.push_back(row("Lights", intStr(g.lights)));
    vk.rows.push_back(row("Preset", orNa(g.preset)));
    vk.rows.push_back(row("Mesh uploads", fmtEvent(s[ChunksUploaded], in.now, "")));
    vk.rows.push_back(row("Upload time", fmtStream(s[ChunkUploadMs], true)));
    p.sections.push_back(std::move(vk));
    return p;
}

Page world(const Inputs& in) {
    const GameState& g = in.game;
    const Snapshot& s = in.snap;
    Page p;
    Section st{ "Chunk state", {} };
    if (!g.inWorld) {
        st.rows.push_back(row("World", "not loaded"));
        p.sections.push_back(std::move(st));
        return p;
    }
    st.rows.push_back(row("Loaded", intStr(g.loadedChunks)));
    st.rows.push_back(row("Generated", intStr(g.generatedChunks)));
    st.rows.push_back(row("Drawn", intStr(g.drawnChunks)));
    st.rows.push_back(row("Generating", intStr(g.queueGenerating)));
    st.rows.push_back(row("Meshing", intStr(g.queueMeshing)));
    st.rows.push_back(row("Ready to upload", intStr(g.readyMeshes)));
    st.rows.push_back(row("Requested", fmtEvent(s[ChunksRequested], in.now, "")));
    st.rows.push_back(row("Unloaded", fmtEvent(s[ChunksUnloaded], in.now, "")));
    st.rows.push_back(row("Stale mesh jobs", fmtEvent(s[ChunkMeshStale], in.now, "")));
    p.sections.push_back(std::move(st));

    Section tm{ "Generation (avg / max)", {} };
    tm.rows.push_back(row("Chunk total", fmtStream(s[ChunkGenMs], true)));
    static const struct { u32 id; const char* name; } PHASES[] = {
        { GenColumnsMs, "Columns/biome" }, { GenTerrainMs, "Terrain" },
        { GenCavesMs, "Caves" },           { GenOresMs, "Ores" },
        { GenLiquidsMs, "Liquids" },       { GenRiversMs, "Rivers" },
        { GenStructuresMs, "Structures" }, { GenRoadsMs, "Roads" },
        { GenPoolsMs, "Pools" },           { GenFloraMs, "Flora" },
        { GenTreasuresMs, "Treasures" },   { GenSinkholesMs, "Sinkholes" },
    };
    for (const auto& ph : PHASES) tm.rows.push_back(row(ph.name, fmtStream(s[ph.id], true)));
    tm.rows.push_back(row("Hydro tile", fmtEvent(s[HydroTileMs], in.now, " ms")));
    tm.rows.push_back(row("Mesh", fmtStream(s[ChunkMeshMs], true)));
    tm.rows.push_back(row("GPU upload", fmtStream(s[ChunkUploadMs], true)));
    p.sections.push_back(std::move(tm));

    Section sr{ "Streaming", {} };
    sr.rows.push_back(row("Stream (frame)", fmtStream(s[StreamMs], true)));
    sr.rows.push_back(row("Gen latency", fmtStream(s[ChunkGenLatencyMs], true)));
    const Stat& lat = s[ChunkLoadLatencyMs];
    sr.rows.push_back(row("Load latency", fmtStream(lat, true),
                          lat.fresh() ? classify(lat.avg, thresholds().chunkLatencyMs)
                                      : Level::Normal));
    sr.rows.push_back(row("Job queue", stateValue(s[JobQueue])));
    p.sections.push_back(std::move(sr));

    Section ws{ "World state", {} };
    ws.rows.push_back(row("Seed", intStr((i64)g.seed)));
    ws.rows.push_back(row("World", orNa(g.worldName)));
    ws.rows.push_back(row("Biome", orNa(g.biome)));
    if (g.timeOfDay >= 0.f) {
        const i32 minutes = (i32)(g.timeOfDay * 24.f * 60.f) % (24 * 60);
        char buf[32];
        std::snprintf(buf, sizeof(buf), "day %u, %02d:%02d", g.day, minutes / 60, minutes % 60);
        ws.rows.push_back(row("Time", buf));
    } else {
        ws.rows.push_back(row("Time", NA));
    }
    ws.rows.push_back(row("Weather", g.sky.empty() ? std::string(NA)
                                     : g.sky + (g.precip >= 0.f ? ", precip " + num(g.precip) : "")));
    ws.rows.push_back(row("Tick rate", g.tickHz > 0.f ? num(g.tickHz) + " Hz" : std::string(NA)));
    ws.rows.push_back(row("Sim tick", fmtStream(s[SimTickMs], true)));
    p.sections.push_back(std::move(ws));
    return p;
}

Page gameplay(const Inputs& in) {
    const GameState& g = in.game;
    const Snapshot& s = in.snap;
    Page p;
    Section en{ "Entities", {} };
    if (!g.inWorld) {
        en.rows.push_back(row("World", "not loaded"));
        p.sections.push_back(std::move(en));
        return p;
    }
    en.rows.push_back(row("Total", intStr(g.entities)));
    en.rows.push_back(row("Mobs", intStr(g.mobs)));
    en.rows.push_back(row("NPC", intStr(g.npcs)));
    en.rows.push_back(row("Items", intStr(g.items)));
    en.rows.push_back(row("Projectiles", intStr(g.projectiles)));
    en.rows.push_back(row("Rendered mobs/NPC", intStr(g.mobInstances) + " / " + intStr(g.npcInstances)));
    p.sections.push_back(std::move(en));

    Section tk{ "Sim tick (avg / max)", {} };
    tk.rows.push_back(row("Tick", fmtStream(s[SimTickMs], true)));
    tk.rows.push_back(row("Player+physics", fmtStream(s[SimPlayerMs], true)));
    tk.rows.push_back(row("Mobs AI", fmtStream(s[SimMobsMs], true)));
    tk.rows.push_back(row("NPC + settlements", fmtStream(s[SimNpcsMs], true)));
    tk.rows.push_back(row("Hazards", fmtStream(s[SimHazardsMs], true)));
    tk.rows.push_back(row("Items", fmtStream(s[SimItemsMs], true)));
    tk.rows.push_back(row("Combat", fmtStream(s[SimCombatMs], true)));
    tk.rows.push_back(row("Progress+quests", fmtStream(s[SimProgressMs], true)));
    tk.rows.push_back(row("World+weather", fmtStream(s[SimWorldMs], true)));
    tk.rows.push_back(row("Plant ray (per call)", fmtStream(s[PlantRayMs], true)));
    tk.rows.push_back(row("Save", fmtEvent(s[SaveMs], in.now, " ms")));
    p.sections.push_back(std::move(tk));

    Section pl{ "Player", {} };
    pl.rows.push_back(row("Level", g.level >= 0 ? intStr(g.level) : std::string(NA)));
    pl.rows.push_back(row("HP", pair(g.hp, g.hpMax)));
    pl.rows.push_back(row("Stamina", pair(g.stamina, g.staminaMax)));
    pl.rows.push_back(row("Mana", pair(g.mana, g.manaMax)));
    pl.rows.push_back(row("Resonance", pair(g.resonance, g.resonanceMax)));
    pl.rows.push_back(row("Weapon", orNa(g.weapon)));
    pl.rows.push_back(row("Target", g.target.empty() ? std::string("none")
                                    : g.target + (g.targetType.empty() ? "" : " (" + g.targetType + ")")));
    pl.rows.push_back(row("Status effects", intStr(g.statusEffects)));
    pl.rows.push_back(row("Quest", g.quest.empty() ? std::string("none") : g.quest));
    pl.rows.push_back(row("Position", num(g.posX) + " " + num(g.posY) + " " + num(g.posZ)));
    pl.rows.push_back(row("Save slot", g.saveSlot >= 0 ? intStr(g.saveSlot) : std::string(NA)));
    p.sections.push_back(std::move(pl));
    return p;
}

Page memory(const Inputs& in) {
    const platform::MemoryInfo& m = in.sys.mem;
    Page p;
    memorySummary(p, in);

    Section dev{ "Device", {} };
    dev.rows.push_back(row("Total RAM", fmtBytes(m.totalBytes)));
    dev.rows.push_back(row("Available RAM", fmtBytes(m.availBytes), memoryPressure(m)));
    dev.rows.push_back(row("Source", m.availSource && *m.availSource ? m.availSource : NA));
    dev.rows.push_back(row("Low-memory threshold", fmtBytes(m.thresholdBytes)));
    dev.rows.push_back(row("Low memory", m.lowMemory < 0 ? std::string(NA)
                                         : std::string(m.lowMemory ? "YES" : "no"),
                           m.lowMemory == 1 ? Level::Critical : Level::Normal));
    dev.rows.push_back(row("Graphics memory", NA));
    p.sections.push_back(std::move(dev));

    Section pr{ "Process", {} };
    pr.rows.push_back(row("PSS", fmtBytes(m.pssBytes)));
    pr.rows.push_back(row("RSS", fmtBytes(m.rssBytes)));
    pr.rows.push_back(row("Peak RSS", fmtBytes(m.peakRssBytes)));
    pr.rows.push_back(row("Native heap", fmtBytes(m.nativeHeapBytes)));
    pr.rows.push_back(row("Java heap", fmtBytes(m.javaHeapBytes)));
    pr.rows.push_back(row("Sample cost", in.sys.sampleMs >= 0.f ? fmtMs(in.sys.sampleMs) : std::string(NA)));
    p.sections.push_back(std::move(pr));

    Section en{ "Engine", {} };
    const GameState& g = in.game;
    en.rows.push_back(row("Loaded chunks", g.inWorld ? intStr(g.loadedChunks) : std::string(NA)));
    // Воксели чанков — то, что считает сам мир (VoxelWorld::residentBytes),
    // и его потолок, по которому выгружаются дальние чанки.
    en.rows.push_back(row("Chunk voxels", g.inWorld && g.worldBytes >= 0
        ? fmtBytes(g.worldBytes) + " / " + fmtBytes(g.worldBudget) : std::string(NA)));
    en.rows.push_back(row("Allocations", "N/A (no tracking)"));
    p.sections.push_back(std::move(en));
    return p;
}

} // namespace

Page buildPage(Tab tab, const Inputs& in) {
    switch (tab) {
        case Tab::Overview:  return overview(in);
        case Tab::Rendering: return rendering(in);
        case Tab::World:     return world(in);
        case Tab::Gameplay:  return gameplay(in);
        case Tab::Memory:    return memory(in);
        default:             return Page{};
    }
}

// ============================================================
// Журнал
// ============================================================

bool LogView::pull(const crash::LogRing& ring) {
    const usize before = lines_.size();
    const u64 first = lines_.empty() ? 0 : lines_.front().seq;
    next_ = ring.copySince(next_, lines_);
    if (lines_.size() > MAX_LINES) {
        lines_.erase(lines_.begin(), lines_.begin() + (std::ptrdiff_t)(lines_.size() - MAX_LINES));
    }
    const bool changed = lines_.size() != before ||
                         (!lines_.empty() && lines_.front().seq != first);
    if (changed) ++version_;
    return changed;
}

void LogView::setFilter(crash::LevelFilter f) {
    if (f == filter_) return;
    filter_ = f;
    ++version_;
}

void LogView::clearView() {
    clearedBefore_ = next_;
    ++version_;
}

const std::vector<const crash::LogEntry*>& LogView::visible() {
    if (builtFor_ != version_) {
        visible_.clear();
        for (const crash::LogEntry& e : lines_)
            if (e.seq >= clearedBefore_ && crash::passes(e.level, filter_))
                visible_.push_back(&e);
        builtFor_ = version_;
    }
    return visible_;
}

void LogView::userScrolled(bool atEnd) {
    if (!atEnd) autoscroll_ = false;
}

} // namespace dbg
