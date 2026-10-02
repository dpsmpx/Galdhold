/**
 * @file job_system.cpp
 * @brief Ядро движка: базовые типы, математика, планировщик задач, аллокаторы.
 */
#include "job_system.h"
#include "log.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#endif

namespace jobs {

namespace {

/// Воркер уступает поток отрисовки. Воркеров на один меньше, чем
/// ядер, но кадр делят ещё поток драйвера видеокарты, звук и сама
/// система; на равных приоритетах планировщик Windows отдаёт ядро по
/// очереди квантами в десятки миллисекунд, и отрисовка, вставшая в
/// очередь за мешером, теряет кадр. Ниже обычного воркер работает,
/// когда отрисовке ядро не нужно. На Android — только по замеру на
/// телефоне (TODO.md, «Производительность», A4): там большие ядра
/// наперечёт, и уступчивый воркер может не успевать подгружать мир.
void lowerWorkerPriority() {
#if defined(_WIN32)
    if (!SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL))
        LOGW("JobSystem: приоритет воркера не снижен (%lu)", GetLastError());
#endif
}

} // namespace

thread_local u32 JobSystem::tlsWorkerId_ = 0xFFFFFFFFu;
JobSystem gJobs;

void JobSystem::start(u32 workerCount) {
    if (running_.exchange(true)) return;
    if (workerCount == 0) {
        u32 hw = std::thread::hardware_concurrency();
        workerCount = hw > 1 ? hw - 1 : 1;
    }
    LOGI("JobSystem: старт с %u воркерами", workerCount);
    workers_.reserve(workerCount);
    for (u32 i = 0; i < workerCount; ++i) {
        auto w = std::make_unique<Worker>();
        workers_.push_back(std::move(w));
    }
    for (u32 i = 0; i < workerCount; ++i) {
        workers_[i]->thread = std::thread([this, i]{ workerLoop(i); });
    }
}

void JobSystem::stop() {
    // Флаг меняется под общим замком: воркер, проверивший условие сна,
    // но ещё не уснувший, держит этот замок — и уведомление не
    // проскочит мимо него. Без замка оно терялось, и join ждал вечно.
    {
        std::lock_guard lk(globalMtx_);
        if (!running_.exchange(false)) return;
    }
    wakeup_.notify_all();
    for (auto& w : workers_) if (w->thread.joinable()) w->thread.join();
    workers_.clear();
    LOGI("JobSystem: остановлен");
}


void JobSystem::enqueue(const Job& j) {
    const u32 wid = tlsWorkerId_;
    if (wid != 0xFFFFFFFFu) {
        Worker& w = *workers_[wid];
        std::lock_guard lk(w.mtx);
        w.local.push_back(j);
        queued_.fetch_add(1, std::memory_order_release);
    } else {
        std::lock_guard lk(globalMtx_);
        globalQueue_.push_back(j);
        queued_.fetch_add(1, std::memory_order_release);
    }
    // Уведомление — только после захвата общего замка.
    //
    // Воркер решает уснуть под этим замком: проверил очереди, пусто —
    // и wait отпускает замок, уже засыпая. Задача, положенная в СВОЮ
    // очередь без общего замка, могла лечь ровно между проверкой и
    // сном, и уведомление уходило в пустоту. Раньше это закрывал опрос
    // каждые 2 мс — ценой пробуждений всех воркеров пятьсот раз в
    // секунду в меню и на паузе. Пустой захват замка ставит нас после
    // того, кто уже проверил условие: он либо спит (и уведомление его
    // разбудит), либо ещё не проверял (и увидит задачу).
    if (wid != 0xFFFFFFFFu) { std::lock_guard lk(globalMtx_); }
    wakeup_.notify_one();
}

void JobSystem::submit(JobFn fn, void* data) {
    enqueue(Job{ fn, data, nullptr });
}

void JobSystem::submit(Counter* c, JobFn fn, void* data) {
    c->add(1);
    enqueue(Job{ fn, data, c });
}

// Выполнить одну задачу с корректной обработкой counter
static void runJob(const JobSystem::Job& j) {
    j.fn(j.data);
    if (j.counter) j.counter->done();
}

bool JobSystem::popJob(Job& out, u32 workerId) {
    Worker& w = *workers_[workerId];
    {
        std::lock_guard lk(w.mtx);
        if (!w.local.empty()) {
            out = w.local.back();
            w.local.pop_back();
            queued_.fetch_sub(1, std::memory_order_acq_rel);
            return true;
        }
    }
    {
        std::lock_guard lk(globalMtx_);
        if (!globalQueue_.empty()) {
            out = globalQueue_.front();
            globalQueue_.pop_front();
            queued_.fetch_sub(1, std::memory_order_acq_rel);
            return true;
        }
    }
    return false;
}

bool JobSystem::trySteal(Job& out, u32 myId) {
    u32 n = (u32)workers_.size();
    if (n <= 1) return false;
    // Начинаем с "соседа", чтобы снизить контеншн
    u32 start = (myId + 1) % n;
    for (u32 i = 0; i < n; ++i) {
        u32 victim = (start + i) % n;
        if (victim == myId) continue;
        Worker& w = *workers_[victim];
        std::lock_guard lk(w.mtx);
        if (!w.local.empty()) {
            out = w.local.front();
            w.local.pop_front();
            queued_.fetch_sub(1, std::memory_order_acq_rel);
            return true;
        }
    }
    return false;
}

void JobSystem::workerLoop(u32 workerId) {
    tlsWorkerId_ = workerId;
    lowerWorkerPriority();
    bool woke = false;
    for (;;) {
        Job j;
        if (popJob(j, workerId) || trySteal(j, workerId)) {
            // Счёт и занятость — для окна отладки: два чтения часов на
            // задачу, а задача здесь — чанк, плитка рек или снимок
            // памяти, то есть миллисекунды работы.
            const auto t0 = std::chrono::steady_clock::now();
            runJob(j);
            const auto t1 = std::chrono::steady_clock::now();
            busyNanos_.fetch_add((u64)std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count(),
                                 std::memory_order_relaxed);
            jobsDone_.fetch_add(1, std::memory_order_relaxed);
            woke = false;
            continue;
        }
        // Проснулся — и работы не нашёл: её успел забрать другой. Не
        // ошибка, но частые такие пробуждения значили бы, что будят
        // зря; проверка это число и спрашивает.
        if (woke) idleWakeups_.fetch_add(1, std::memory_order_relaxed);

        // Работы нет — спим, пока её не положат или не остановят.
        // Без таймаута: уведомление не теряется (см. enqueue и stop).
        std::unique_lock lk(globalMtx_);
        wakeup_.wait(lk, [this] {
            return !running_.load(std::memory_order_acquire) ||
                   queued_.load(std::memory_order_acquire) > 0;
        });
        // Остановлены — сперва доработать то, что ещё лежит в
        // очередях, потом выйти.
        if (!running_.load(std::memory_order_acquire) &&
            queued_.load(std::memory_order_acquire) == 0)
            return;
        woke = true;
    }
}

// parallelFor: разбиваем диапазон на чанки, каждую задачу прикрепляем к счётчику.
namespace {
struct RangeData {
    u32 begin, end;
    const std::function<void(u32,u32)>* fn;
};
void runRange(void* p) {
    auto* d = (RangeData*)p;
    (*d->fn)(d->begin, d->end);
}
}

void JobSystem::parallelFor(u32 count, u32 minChunk,
                            const std::function<void(u32,u32)>& fn)
{
    if (count == 0) return;
    if (minChunk == 0) minChunk = 1;

    // Без воркеров (до start() или после stop()) задачи никто не
    // разберёт, и c.wait() ниже стал бы вечным. Из самого воркера —
    // тоже нельзя: он ждал бы, не разбирая очередь, и несколько таких
    // ожиданий разом занимают все потоки. В обоих случаях — на месте.
    if (!running() || workers_.empty() || tlsWorkerId_ != 0xFFFFFFFFu) {
        fn(0, count);
        return;
    }

    u32 chunks = (count + minChunk - 1) / minChunk;
    u32 nWorkers = workerCount() + 1; // +1 — вызывающий поток тоже работает
    u32 perJob = std::max(1u, chunks / nWorkers);
    u32 step = perJob * minChunk;

    // Данные задач живут в векторе, чтобы не аллоцировать вручную.
    std::vector<RangeData> ranges;
    for (u32 b = 0; b < count; b += step) {
        u32 e = std::min(count, b + step);
        ranges.push_back({b, e, &fn});
    }

    // Счётчик увеличивает сам submit(Counter*, ...), поэтому здесь
    // add() делается только для диапазона, который выполняет
    // вызывающий поток.
    Counter c;
    for (usize i = 0; i + 1 < ranges.size(); ++i) {
        submit(&c, &runRange, &ranges[i]);
    }
    if (!ranges.empty()) {
        c.add(1);
        runRange(&ranges.back());
        c.done();
    }
    c.wait();
}

} // namespace jobs
