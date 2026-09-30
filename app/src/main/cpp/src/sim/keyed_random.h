/**
 * @file keyed_random.h
 * @brief Случайность симуляции по ключам (DECISIONS, раздел 4).
 *
 * Число в симуляции — не следующее из общего генератора, а функция
 * ключа: зерно мира, поток (что решаем), чей это выбор, такт и что
 * ещё отличает это решение от соседнего.
 *
 * Общий изменяемый генератор давал результат, зависящий от того, кто и
 * в каком порядке тянул число: второй участник, другая частота кадров,
 * другой порядок обхода сущностей, перезапуск — и та же тварь в тот же
 * такт решала иначе. Ключ от порядка не зависит: одно и то же решение
 * одной и той же сущности в один и тот же такт одинаково у любого, кто
 * его считает, — на хосте, у гостя, в проверке и после загрузки.
 *
 * Потоки заводит потребитель движка (у VoxelRPG — content/random_streams.h):
 * два разных решения об одном и том же в один такт обязаны не совпадать.
 */
#pragma once
#include "../core/types.h"
#include "../ecs/registry.h"

namespace sim {

/// Перемешивание splitmix64: соседние ключи не дают соседних чисел.
constexpr u64 mix64(u64 x) {
    x ^= x >> 30; x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27; x *= 0x94D049BB133111EBull;
    x ^= x >> 31;
    return x;
}

/// Ключ решения.
///   seed   — зерно мира;
///   stream — что решаем (поток потребителя);
///   who    — чей выбор: устойчивый номер сущности, ключ чанка, …;
///   when   — такт симуляции;
///   what   — что ещё отличает решение: номер цели, номер броска.
constexpr u64 randomKey(u64 seed, u32 stream, u64 who, u64 when, u64 what = 0) {
    u64 h = mix64(seed ^ 0x9E3779B97F4A7C15ull);
    h = mix64(h ^ ((u64)stream * 0xD6E8FEB86659FD93ull));
    h = mix64(h ^ who);
    h = mix64(h ^ (when * 0xA0761D6478BD642Full));
    return mix64(h ^ (what * 0xE7037ED1A0B428DBull));
}

/// i-е число того же решения: несколько бросков одного ключа
/// (угол и радиус, число и износ) не совпадают между собой.
constexpr u64 subKey(u64 key, u64 i) {
    return mix64(key ^ ((i + 1) * 0x9E3779B97F4A7C15ull));
}

/// Доля [0, 1) — старшие 24 бита: столько и держит мантисса f32, и
/// единица не получается никогда.
constexpr f32 unitOf(u64 key) {
    return (f32)(key >> 40) * (1.f / 16777216.f);
}

/// Число в [lo, hi).
constexpr f32 rangeOf(u64 key, f32 lo, f32 hi) {
    return lo + (hi - lo) * unitOf(key);
}

/// Целое в [0, n); n == 0 — ноль. Умножение со сдвигом, а не остаток:
/// остаток от деления смещает распределение к малым числам.
constexpr u32 belowOf(u64 key, u32 n) {
    return (u32)(((key >> 32) * (u64)n) >> 32);
}

/// Целое в [lo, hi] включительно.
constexpr i32 betweenOf(u64 key, i32 lo, i32 hi) {
    return hi <= lo ? lo : lo + (i32)belowOf(key, (u32)(hi - lo + 1));
}

/// Сбылось ли с вероятностью p.
constexpr bool chanceOf(u64 key, f32 p) {
    return p >= 1.f || (p > 0.f && unitOf(key) < p);
}

/// Ключ решения сущности в текущем такте: зерно и такт — из реестра
/// (ecs::Registry::sim), «чей» — устойчивый номер сущности.
inline u64 entityKey(const ecs::Registry& reg, u32 stream, ecs::Entity who, u64 what = 0) {
    return randomKey(reg.sim().seed, stream, reg.stableId(who), reg.sim().tick, what);
}

} // namespace sim
