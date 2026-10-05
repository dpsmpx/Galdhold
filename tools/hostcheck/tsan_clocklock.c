// tools/hostcheck/tsan_clocklock.c — переходник сборки под ThreadSanitizer
// (sanitize.sh, quick.sh --tsan). В игру и APK не входит.
//
// libstdc++ 13 берёт std::shared_timed_mutex::try_lock_for и
// try_lock_shared_for через pthread_rwlock_clockwrlock и
// pthread_rwlock_clockrdlock (glibc 2.30+), а ThreadSanitizer из LLVM 18
// их не перехватывает — перехватывает timedwrlock и timedrdlock. Захват
// ему не виден, и ожидание фоновых задач в ~VoxelWorld (захват
// host_->running с пятисекундным сроком) он принимал за гонку: деструктор
// будто бы рушил карту чанков, пока задача её читает.
//
// Здесь те же функции — через перехватываемые: тот же срок, переведённый
// на CLOCK_REALTIME. Исходник игры ради инструмента не правится.
#define _GNU_SOURCE
#include <pthread.h>
#include <time.h>

static struct timespec on_realtime(clockid_t clk, const struct timespec* abs) {
    if (clk == CLOCK_REALTIME) return *abs;
    struct timespec now_c, now_r, out;
    clock_gettime(clk, &now_c);
    clock_gettime(CLOCK_REALTIME, &now_r);
    long long left = (long long)(abs->tv_sec - now_c.tv_sec) * 1000000000LL
                   + (abs->tv_nsec - now_c.tv_nsec);
    if (left < 0) left = 0;
    const long long at = (long long)now_r.tv_sec * 1000000000LL + now_r.tv_nsec + left;
    out.tv_sec = (time_t)(at / 1000000000LL);
    out.tv_nsec = (long)(at % 1000000000LL);
    return out;
}

int pthread_rwlock_clockwrlock(pthread_rwlock_t* rw, clockid_t clk, const struct timespec* abs) {
    const struct timespec r = on_realtime(clk, abs);
    return pthread_rwlock_timedwrlock(rw, &r);
}

int pthread_rwlock_clockrdlock(pthread_rwlock_t* rw, clockid_t clk, const struct timespec* abs) {
    const struct timespec r = on_realtime(clk, abs);
    return pthread_rwlock_timedrdlock(rw, &r);
}
