/**
 * @file job_system.h
 * @brief Ядро движка: базовые типы, математика, планировщик задач, аллокаторы.
 */
#pragma once
#include "types.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>
#include <memory>

namespace jobs {

using JobFn = void(*)(void*);

/// Счётчик для отслеживания завершения группы задач.
/// Можно инкрементировать из любого потока, декрементировать по завершении.
class Counter {
public:
    void add(i32 n = 1) { count_.fetch_add(n, std::memory_order_relaxed); }
    void done() {
        if (count_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            std::lock_guard lk(mtx_);
            cv_.notify_all();
        }
    }
    void wait() {
        std::unique_lock lk(mtx_);
        cv_.wait(lk, [this]{ return count_.load(std::memory_order_acquire) == 0; });
    }
    bool isZero() const { return count_.load(std::memory_order_acquire) == 0; }

private:
    std::atomic<i32>        count_{0};
    std::mutex              mtx_;
    std::condition_variable cv_;
};

class JobSystem {
public:
    JobSystem() = default;
    ~JobSystem() { stop(); }

    void start(u32 workerCount = 0);
    void stop();

    /// Отправить одиночную задачу. Из главного потока — в глобальную очередь.
    /// Из воркера — в собственную (для locality).
    void submit(JobFn fn, void* data = nullptr);

    /// Отправить с отслеживанием: counter->add() вызывается автоматически.
    void submit(Counter* c, JobFn fn, void* data = nullptr);

    /// Параллельный цикл [0, count), разбитый на куски не меньше minChunk.
    /// fn(begin, end) вызывается на воркерах. Блокирует до завершения.
    void parallelFor(u32 count, u32 minChunk,
                     const std::function<void(u32,u32)>& fn);

    u32 workerCount() const { return (u32)workers_.size(); }

    /// Крутятся ли воркеры. Тот, кто ждёт завершения своих задач,
    /// обязан это спрашивать: после stop() очередь никто не разберёт,
    /// и ожидание стало бы вечным.
    bool running() const { return running_.load(std::memory_order_acquire); }

    /// Сколько раз воркер проснулся и не нашёл работы. Воркеры спят,
    /// пока работы нет, — без опроса по таймеру; это число и
    /// показывает, что опроса нет (проверка его и спрашивает).
    u64 idleWakeups() const { return idleWakeups_.load(std::memory_order_relaxed); }

    /// ---- Для окна отладки ----
    /// Задач в очередях сейчас (общей и своих), ещё не взятых воркером.
    u32 queued() const { return queued_.load(std::memory_order_relaxed); }
    /// Задач, выполненных воркерами с запуска.
    u64 jobsDone() const { return jobsDone_.load(std::memory_order_relaxed); }
    /// Сколько наносекунд воркеры провели в задачах с запуска — все
    /// вместе. Разность за окно, делённая на окно и число воркеров, —
    /// их занятость.
    u64 busyNanos() const { return busyNanos_.load(std::memory_order_relaxed); }

public:
    struct Job {
        JobFn fn;
        void* data;
        Counter* counter = nullptr;  // nullptr = без отслеживания
    };

    /// Per-worker state
    struct Worker {
        std::thread             thread;
        std::deque<Job>         local;
        std::mutex              mtx;
    };

    bool popJob(Job& out, u32 workerId);
    bool trySteal(Job& out, u32 myWorkerId);
    void workerLoop(u32 workerId);
    /// Положить задачу в очередь (свою — из воркера, общую — снаружи)
    /// и разбудить спящего.
    void enqueue(const Job& j);

    std::vector<std::unique_ptr<Worker>> workers_;
    std::mutex              globalMtx_;
    std::deque<Job>         globalQueue_;
    std::condition_variable wakeup_;
    std::atomic<bool>       running_{false};
    /// Задач в очередях — общей и всех своих. Условие сна воркера:
    /// ноль здесь и работа идёт. Пересчитывать очереди под общим
    /// замком, захватывая замок каждого воркера, больше незачем.
    std::atomic<u32>        queued_{0};
    std::atomic<u64>        idleWakeups_{0};
    std::atomic<u64>        jobsDone_{0};
    std::atomic<u64>        busyNanos_{0};
    static thread_local u32 tlsWorkerId_;
    friend struct ParallelRange;
};

extern JobSystem gJobs;

} // namespace jobs
