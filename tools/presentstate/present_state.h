/**
 * @file present_state.h
 * @brief Кадр живого мира ролика в файле: пишет tools/presentstate,
 *        рисует tools/vkcheck (--present-state).
 *
 * Зачем два инструмента, а не один. Мир ролика живёт тактом игры
 * (DECISIONS Р22): спавнеры, ИИ, автопилот героя, — и чтобы прогреть
 * его, нужна почти вся игра. vkcheck же рисует настоящим Vulkan и
 * собирается из своего короткого списка исходников, а объекты игры у
 * проверок слинкованы с заглушками Vulkan (tools/hostcheck/stubs.c):
 * с ними vkcheck не нарисовал бы ничего. Поэтому мир прогревает
 * presentstate, собранный со всей игрой, а vkcheck получает готовое:
 * камеру и небо, блоки, которыми мир разошёлся с генератором и
 * правками сцены (добытая руда, факелы), и меши с экземплярами
 * существ, героя и лежащих предметов — их собрали рендеры игры
 * (MobRenderer, NpcRenderer, ItemRenderer), а не догадка инструмента.
 *
 * Формат — двоичный, порядок байтов хоста; файл живёт в build/ и между
 * машинами не ходит.
 */
#pragma once
#include "render/voxel_model.h"
#include "render/voxel_model_renderer.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace present_state {

constexpr u32 MAGIC   = 0x54535047u;   // "GPST"
constexpr u32 VERSION = 1;

/// Блок, которым мир ролика разошёлся с генератором и правками сцены.
struct Cell {
    i32 x, y, z;
    u16 block;
    u16 pad = 0;
};

struct State {
    // ---- камера и небо (present::Sample) ----
    u32 shot = 0;
    f32 local = 0.f;
    f32 eye[3]{};
    f32 yaw = 0.f, pitch = 0.f;
    f32 timeOfDay = 0.3f, cloud = 0.f, rain = 0.f, rainbow = 0.f;
    f32 worldTime = 0.f;   ///< время мира ролика: вода, трава, искры
    // ---- мир ----
    std::vector<Cell> cells;
    // ---- существа, герой, лежащие предметы ----
    std::vector<render::VoxelMesh> meshes;
    std::vector<std::pair<u32, render::VoxelModelInstance>> instances;
};

namespace detail {
template <class T> bool put(std::FILE* f, const T& v) { return std::fwrite(&v, sizeof(T), 1, f) == 1; }
template <class T> bool get(std::FILE* f, T& v) { return std::fread(&v, sizeof(T), 1, f) == 1; }
template <class T> bool putVec(std::FILE* f, const std::vector<T>& v) {
    const u32 n = (u32)v.size();
    return put(f, n) && (n == 0 || std::fwrite(v.data(), sizeof(T), n, f) == n);
}
template <class T> bool getVec(std::FILE* f, std::vector<T>& v) {
    u32 n = 0;
    if (!get(f, n) || n > (1u << 26)) return false;
    v.resize(n);
    return n == 0 || std::fread(v.data(), sizeof(T), n, f) == n;
}
} // namespace detail

inline bool write(const std::string& path, const State& s) {
    using namespace detail;
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = put(f, MAGIC) && put(f, VERSION) &&
              put(f, s.shot) && put(f, s.local) && put(f, s.eye) && put(f, s.yaw) && put(f, s.pitch) &&
              put(f, s.timeOfDay) && put(f, s.cloud) && put(f, s.rain) && put(f, s.rainbow) &&
              put(f, s.worldTime) && putVec(f, s.cells);
    ok = ok && put(f, (u32)s.meshes.size());
    for (const render::VoxelMesh& m : s.meshes)
        ok = ok && putVec(f, m.vertices) && putVec(f, m.indices) && put(f, m.boundsMin) && put(f, m.boundsMax);
    ok = ok && put(f, (u32)s.instances.size());
    for (const auto& [mesh, one] : s.instances) ok = ok && put(f, mesh) && put(f, one);
    return std::fclose(f) == 0 && ok;
}

inline bool read(const std::string& path, State& s) {
    using namespace detail;
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    u32 magic = 0, version = 0, n = 0;
    bool ok = get(f, magic) && magic == MAGIC && get(f, version) && version == VERSION &&
              get(f, s.shot) && get(f, s.local) && get(f, s.eye) && get(f, s.yaw) && get(f, s.pitch) &&
              get(f, s.timeOfDay) && get(f, s.cloud) && get(f, s.rain) && get(f, s.rainbow) &&
              get(f, s.worldTime) && getVec(f, s.cells) && get(f, n) && n < (1u << 20);
    if (ok) s.meshes.resize(n);
    for (u32 i = 0; ok && i < n; ++i) {
        render::VoxelMesh& m = s.meshes[i];
        ok = getVec(f, m.vertices) && getVec(f, m.indices) && get(f, m.boundsMin) && get(f, m.boundsMax);
        // Прозрачность меша — по альфе его вершин, как её ставит
        // render::meshVoxelModel: в файл она не пишется.
        for (const render::VoxelModelVertex& v : m.vertices)
            if ((v.colorGpu >> 24) < 0xFFu) m.translucent = true;
    }
    ok = ok && get(f, n) && n < (1u << 24);
    if (ok) s.instances.resize(n);
    for (u32 i = 0; ok && i < n; ++i) ok = get(f, s.instances[i].first) && get(f, s.instances[i].second);
    std::fclose(f);
    return ok;
}

} // namespace present_state
