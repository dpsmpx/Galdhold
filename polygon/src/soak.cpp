/**
 * @file soak.cpp
 * @brief Полигон: длинная сессия движка на хосте.
 *
 * Замеры одной операции не видят того, что копится между первой
 * минутой и двадцатой: очередей, памяти, чанков, которые никто не
 * выгрузил, задач, которые никто не забрал. Здесь сессия идёт целиком:
 * настоящий мир движка на настоящем планировщике, подгрузка вокруг
 * ДВУХ участников, выгрузка, правки блоков командами, сохранения файлом
 * движка каждые полминуты и загрузка в конце. Рендера нет — вместо
 * него потребитель, который забирает готовые меши и освобождает квады,
 * как ChunkRenderer.
 *
 * Мир — холмы полигона. Сессия Galdhold — со своим рельефом и своими
 * сохранениями — осталась у игры (tools/soak).
 *
 *   polygon/run.sh --soak                   — 5 минут игрового времени
 *   polygon/run.sh --soak --minutes 20      — дольше
 *   polygon/run.sh --soak --profile sprint  — как движется первый участник
 */
#include "bench.h"
#include "palette.h"
#include "savegame.h"
#include "sim.h"
#include "core/job_system.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace polygon {

namespace {

using Clock = std::chrono::steady_clock;

/// Резидентная память процесса, КБ (VmRSS из /proc).
usize rssKb() {
    std::FILE* f = std::fopen("/proc/self/status", "r");
    if (!f) return 0;
    char line[256];
    usize kb = 0;
    while (std::fgets(line, sizeof(line), f))
        if (std::strncmp(line, "VmRSS:", 6) == 0) {
            kb = (usize)std::strtoull(line + 6, nullptr, 10);
            break;
        }
    std::fclose(f);
    return kb;
}

/// Сводка величины за сессию: все замеры по порядку — утечку видно по ним.
struct Track {
    double first = -1.0, last = 0.0, peak = 0.0, sum = 0.0;
    std::vector<double> series;
    void add(double v) {
        if (first < 0.0) first = v;
        last = v;
        peak = std::max(peak, v);
        sum += v;
        series.push_back(v);
    }
    double avg() const { return series.empty() ? 0.0 : sum / (double)series.size(); }
    double at(double p) const {
        return series.empty() ? 0.0 : series[(usize)(p * (double)(series.size() - 1))];
    }
};

enum class Profile { Walk, Sprint, Teleport, Idle };

const char* profileName(Profile p) {
    switch (p) {
        case Profile::Walk:     return "ходьба по кругу";
        case Profile::Sprint:   return "бег по прямой (12 блоков/с)";
        case Profile::Teleport: return "рывки через полмира";
        case Profile::Idle:     return "стоят на месте";
    }
    return "?";
}

/// Где участник `who` на секунде t. Второй идёт своей дорогой:
/// зеркально первому, и мир обязан жить вокруг обоих.
glm::vec3 positionAt(Profile p, u32 who, f32 t) {
    const f32 sx = who == 0 ? 1.f : -1.f;
    const f32 y = 60.f;
    switch (p) {
        case Profile::Idle:
            return { sx * 40.f, y, 8.f };
        case Profile::Walk: {
            const f32 a = t * 0.0667f;
            return { sx * 60.f * std::cos(a), y, 60.f * std::sin(a) };
        }
        case Profile::Sprint:
            return { sx * t * 12.f, y, t * 2.f };
        case Profile::Teleport: {
            const i32 hop = (i32)(t / 20.f);
            return { sx * (f32)(hop * 400), y, (f32)(hop * 137) };
        }
    }
    return { 0.f, y, 0.f };
}

} // namespace

int runSoak(int argc, char** argv) {
    double minutes = 5.0, speed = 1.0;
    Profile profile = Profile::Walk;
    u32 workers = 3;
    bool quiet = false;
    std::string data = "build/polygon/soak";
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--minutes" && i + 1 < argc)      minutes = std::atof(argv[++i]);
        else if (a == "--speed" && i + 1 < argc)   speed = std::atof(argv[++i]);
        else if (a == "--workers" && i + 1 < argc) workers = (u32)std::atoi(argv[++i]);
        else if (a == "--data" && i + 1 < argc)    data = argv[++i];
        else if (a == "--quiet") quiet = true;
        else if (a == "--profile" && i + 1 < argc) {
            const std::string p = argv[++i];
            if      (p == "walk")     profile = Profile::Walk;
            else if (p == "sprint")   profile = Profile::Sprint;
            else if (p == "teleport") profile = Profile::Teleport;
            else if (p == "idle")     profile = Profile::Idle;
        }
    }
    if (speed <= 0.0) speed = 1.0;
    std::string mk = "mkdir -p '" + data + "'";
    if (std::system(mk.c_str()) != 0) return 1;
    const std::string savePath = data + "/soak.sav";

    if (workers > 0) jobs::gJobs.start(workers);
    constexpr f32 DT = 1.f / 60.f;
    const u64 frames = (u64)(minutes * 60.0 * 60.0);
    std::printf("polygon --soak: сессия %.1f мин (%llu кадров), два участника, %s\n",
                minutes, (unsigned long long)frames, profileName(profile));
    std::printf("      воркеров %u, скорость x%.0f реального времени\n\n", workers, speed);

    int rc = 0;
    {
        Sim sim;
        sim.start(WorldKind::Hills, 0x5EEDULL, 8);
        const Palette& pal = palette();

        Track rss, pending, loaded;
        std::vector<double> frameMs;
        frameMs.reserve((usize)frames);
        u64 meshesTaken = 0, saveOk = 0, saveFail = 0, loadOk = 0, loadFail = 0;
        f32 saveTimer = 0.f;
        const u64 mark = frames / 4 ? frames / 4 : 1;
        const auto wall0 = Clock::now();

        for (u64 f = 0; f < frames; ++f) {
            const f32 t = (f32)f * DT;
            const auto fr0 = Clock::now();

            for (u32 i = 0; i < Sim::PARTICIPANTS; ++i)
                sim.place(i, positionAt(profile, i, t), 0.f);
            // Правка раз в секунду: каждый ставит блок у себя над
            // головой и убирает прежний — путь setVoxel, перестройка
            // своего чанка и соседей, запись в хранилище отклонений.
            if (f % 60 == 0)
                for (u32 i = 0; i < Sim::PARTICIPANTS; ++i) {
                    const glm::vec3 p = sim.position(i);
                    BodyCommand c;
                    c.edit = (f / 60) % 2 ? BodyCommand::Edit::Break : BodyCommand::Edit::Place;
                    c.cell = { (i32)std::floor(p.x), world::CHUNK_SIZE_Y - 4, (i32)std::floor(p.z) };
                    c.block = pal.lamp;
                    sim.push(i, c);
                }
            sim.tick();
            sim.stream(DT);

            // Потребитель мешей — как ChunkRenderer::uploadChunks.
            for (const auto& m : sim.world().pollMeshesReady(12)) {
                if (!m.chunk) continue;
                ++meshesTaken;
                std::lock_guard lk(m.chunk->meshMutex);
                m.chunk->mesh.built = false;
                std::vector<world::Quad>().swap(m.chunk->mesh.quads);
            }

            saveTimer += DT;
            if (saveTimer >= 30.f) {
                saveTimer = 0.f;
                (saveSim(sim, savePath) == save::SaveStatus::Ok) ? ++saveOk : ++saveFail;
            }

            const double ms = std::chrono::duration<double, std::milli>(Clock::now() - fr0).count();
            frameMs.push_back(ms);
            const double budget = (double)DT * 1000.0 / speed;
            if (ms < budget)
                std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(budget - ms));

            if (f % 60 == 0) {
                rss.add((double)rssKb());
                pending.add((double)sim.world().pendingJobs());
                loaded.add((double)sim.world().loadedChunks());
            }
            if (!quiet && f && f % mark == 0) {
                std::printf("  %5.1f мин: чанков %5zu, задач в работе %4zu, RSS %6.1f МБ, правок %zu\n",
                            t / 60.f, sim.world().loadedChunks(), sim.world().pendingJobs(),
                            (double)rssKb() / 1024.0, sim.deltas().totalMods());
                std::fflush(stdout);
            }
        }

        const usize pendingAtEnd = sim.world().pendingJobs();
        for (int i = 0; i < 600 && sim.world().pendingJobs() > 0; ++i) {
            sim.world().pollMeshesReady();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        const usize pendingAfter = sim.world().pendingJobs();
        const usize resident = sim.world().residentBytes(), budget = sim.world().memoryBudget();
        const usize modsBefore = sim.deltas().totalMods();
        (saveSim(sim, savePath) == save::SaveStatus::Ok) ? ++saveOk : ++saveFail;

        // Чтение обратно — в свежий мир, как при входе.
        {
            Sim again;
            const auto st = loadSim(again, savePath, 8);
            (st == save::SaveStatus::Ok && again.deltas().totalMods() == modsBefore)
                ? ++loadOk : ++loadFail;
            again.stop();
        }

        const double wallS = std::chrono::duration<double>(Clock::now() - wall0).count();
        std::sort(frameMs.begin(), frameMs.end());
        auto pct = [&](double p) {
            return frameMs.empty() ? 0.0 : frameMs[(usize)(p * (double)(frameMs.size() - 1))];
        };
        std::printf("\n  ── итоги сессии ──\n");
        std::printf("  реального времени          %.1f с на %.1f мин игровых\n", wallS, minutes);
        std::printf("  чанков в памяти            начало %.0f, конец %.0f, пик %.0f\n",
                    loaded.first, loaded.last, loaded.peak);
        std::printf("  мешей забрано              %llu\n", (unsigned long long)meshesTaken);
        std::printf("  правок в хранилище         %zu\n", modsBefore);
        std::printf("  сохранений / загрузок      %llu ok, %llu ошибок / %llu ok, %llu ошибок\n",
                    (unsigned long long)saveOk, (unsigned long long)saveFail,
                    (unsigned long long)loadOk, (unsigned long long)loadFail);
        std::printf("  задач в работе             сред. %.1f, пик %.0f; на конец %zu, после ожидания %zu\n",
                    pending.avg(), pending.peak, pendingAtEnd, pendingAfter);
        std::printf("  кадр мира (без рендера)    p50 %.3f мс, p99 %.3f мс, худший %.2f мс\n",
                    pct(0.5), pct(0.99), frameMs.empty() ? 0.0 : frameMs.back());

        std::printf("\n  ── проверки ──\n");
        auto verdict = [&](bool ok, const char* what) {
            std::printf("    %s %s\n", ok ? "ok  " : "ПЛОХО", what);
            if (!ok) rc = 1;
        };
        // Два круга по дальности восемь — вдвое больше одного, но не
        // растут со временем.
        verdict(loaded.peak < 2400, "число чанков в памяти ограничено");
        const double plateau = rss.at(0.25) / 1024.0, end = rss.last / 1024.0;
        std::printf("    (RSS: загрузка %.1f МБ -> полка %.1f МБ -> конец %.1f МБ; рост %+.1f МБ)\n",
                    rss.first / 1024.0, plateau, end, end - plateau);
        verdict(end - plateau < 16.0, "после выхода на полку резидентная память не растёт");
        verdict(pendingAfter == 0, "очередь задач разбирается досуха");
        std::printf("    (мир в памяти: %zu МБ при потолке %zu МБ)\n", resident >> 20, budget >> 20);
        verdict(resident <= budget, "мир уложился в потолок памяти");
        verdict(saveFail == 0 && loadFail == 0, "сохранения пишутся и читаются, правки на месте");
        verdict(meshesTaken > 0, "меши доезжают до потребителя");
        sim.stop();
    }
    if (workers > 0) jobs::gJobs.stop();
    std::printf("\n  %s\n", rc ? "polygon --soak: ЕСТЬ ЗАМЕЧАНИЯ" : "polygon --soak: замечаний нет");
    return rc;
}

} // namespace polygon
