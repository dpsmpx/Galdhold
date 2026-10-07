/*
 * perf_calib.c — эталон скорости машины для порогов производительности
 * (tools/hostcheck/perf_check.py): одна и та же работа на процессоре и
 * памяти — перемешивание и проход по массиву в 8 МБ, — время в
 * миллисекундах. Генерацию чанка мерят в долях этого эталона: машина
 * вдвое медленнее — эталон тоже вдвое медленнее, доля та же.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

int main(void) {
    enum { N = 1 << 21 };
    uint32_t* a = malloc(sizeof(uint32_t) * N);
    if (!a) return 1;
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    uint64_t x = 0x9E3779B97F4A7C15ull, sum = 0;
    for (int round = 0; round < 6; ++round) {
        for (uint32_t i = 0; i < N; ++i) {
            x ^= x >> 12; x ^= x << 25; x ^= x >> 27;
            a[i] = (uint32_t)(x * 0x2545F4914F6CDD1Dull >> 32);
        }
        for (uint32_t i = 0; i < N; ++i) sum += a[a[i] & (N - 1)] ^ i;
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    const double ms = (t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
    printf("%.3f %llu\n", ms, (unsigned long long)(sum & 0xFF));
    free(a);
    return 0;
}
