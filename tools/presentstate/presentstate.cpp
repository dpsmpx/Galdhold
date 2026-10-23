/**
 * @file presentstate.cpp
 * @brief Прогреть живой мир ролика и записать кадр для vkcheck.
 *
 * Мир ролика живёт тактом игры (DECISIONS Р22), и его кадр — не
 * функция времени сценария: жители разошлись, руда добыта, факелы
 * горят там, где их поставил герой. Инструмент строит
 * present::Presentation, как её строит игра, и проигрывает ролик с
 * начала подряд, как его видит зритель, до доли `--at` показа кадра
 * `--shot`: герой к тому времени прошёл все места до него — добыл руду,
 * пришёл на поединок, дошёл до колодца. С `--go` — быстрее: мир живёт
 * `--warm` секунд, и камера летит к кадру сразу, как кнопкой выбора
 * этапа, — но герой может и не успеть к своему месту. Потом пишет файл
 * (present_state.h): камеру и небо, блоки, которыми мир разошёлся с
 * генератором и правками сцены, и меши с экземплярами существ, героя
 * и лежащих предметов — их собирают рендеры игры.
 *
 *   ./tools/presentstate/run.sh --shot 2 --at 0.5 --out build/present/village.bin
 *   ./tools/vkcheck/run.sh --present-state build/present/village.bin
 *
 * Ключи: --shot <кадр> (0..11), --at <доля показа 0..1>, --go, --warm <с>
 * (с --go: сколько мир живёт до выбора кадра, по умолчанию 20),
 * --view <чанков> (дальность, по умолчанию 5), --out <файл>,
 * --eyes <наклон, рад> — камера в глазах героя: вид от первого лица
 * (render::EyeView) туда, куда он повёрнут.
 */
#include "present_state.h"
#include "content/content.h"
#include "core/job_system.h"
#include "platform/dir_assets.h"
#include "present/presentation.h"
#include "present/scene.h"
#include "present/script.h"
#include "render/item_renderer.h"
#include "render/mob_renderer.h"
#include "render/npc_renderer.h"
#include "world/block_types.h"
#include "world/chunk.h"
#include "world/features.h"
#include "world/terrain.h"
#include "items/item_def.h"
#include "ecs/registry.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr f32 DT = 1.f / 30.f;

/// Меши и экземпляры одного рендера — в общий список: номера мешей
/// сдвигаются на то, что уже лежит в файле.
void append(present_state::State& s, const std::vector<render::VoxelMesh>& meshes,
            const render::ModelInstances& inst) {
    const u32 base = (u32)s.meshes.size();
    s.meshes.insert(s.meshes.end(), meshes.begin(), meshes.end());
    for (const auto& [mesh, one] : inst)
        if (mesh < meshes.size()) s.instances.push_back({ base + mesh, one });
}

} // namespace

int main(int argc, char** argv) {
    u32 shot = 2;
    f32 at = 0.5f, warm = 20.f;
    bool jump = false, eyes = false;
    f32 eyesPitch = 0.f;
    i32 view = 5;
    std::string out = "build/present/state.bin";
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> const char* { return (i + 1 < argc) ? argv[++i] : "0"; };
        if      (a == "--shot") shot = (u32)std::max(0, std::atoi(next()));
        else if (a == "--at")   at = (f32)std::atof(next());
        else if (a == "--warm") warm = (f32)std::atof(next());
        else if (a == "--go")   jump = true;
        else if (a == "--view") view = std::max(1, std::atoi(next()));
        else if (a == "--out")  out = next();
        else if (a == "--eyes") { eyes = true; eyesPitch = (f32)std::atof(next()); }
        else { std::printf("presentstate: неизвестный ключ %s\n", a.c_str()); return 2; }
    }
    shot %= present::shotCount();
    at = std::clamp(at, 0.f, 1.f);

    const platform::DirAssets gameData({ "app/src/main/data" });
    if (!content::registerAll(gameData)) return 1;
    world::blocks();
    items::items();
    jobs::gJobs.start(3);

    int rc = 0;
    {
        present::Presentation P(view);

        // ---- Мир строится: как экран загрузки в игре ----
        for (int i = 0; i < 30 * 600 && P.loading(); ++i) {
            P.update(DT);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        if (P.loading()) { std::printf("presentstate: мир ролика не построился\n"); rc = 1; }

        if (rc == 0) {
            // ---- Ролик подряд — или мир живёт, и камера летит к кадру ----
            if (jump) {
                for (int i = 0; i < (int)(warm * 30.f); ++i) P.update(DT);
                P.go(shot);
            }
            const f32 hold = present::shots()[shot].hold;
            const int most = (int)((present::totalDuration() + 30.f) * 30.f);
            // Тварь поединка: когда пришла и до какой поры была в мире, —
            // чтобы по кадру боя было видно, почему бойца в нём нет.
            f32 foeFrom = -1.f, foeUntil = -1.f;
            for (int i = 0; i < most; ++i) {
                const present::Sample& s = P.now();
                if (!s.transition && s.shot == shot && s.local >= at * hold) break;
                P.update(DT);
                const ecs::Entity foe = P.foe();
                if (foe.valid() && P.registry().alive(foe)) {
                    if (foeFrom < 0.f) foeFrom = P.worldTime();
                    foeUntil = P.worldTime();
                }
            }
            // Меши чанков и прочие задачи — доделать, пока мир стоит.
            for (int i = 0; i < 2000 && P.world().pendingJobs() != 0; ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(5));

            present_state::State st;
            const present::Sample& s = P.now();
            st.shot = s.shot;
            st.local = s.local;
            st.eye[0] = s.eye.x; st.eye[1] = s.eye.y; st.eye[2] = s.eye.z;
            st.yaw = s.yaw; st.pitch = s.pitch;
            st.timeOfDay = s.timeOfDay;
            st.cloud = s.cloud; st.rain = s.rain; st.rainbow = s.rainbow;
            st.worldTime = P.worldTime();

            // ---- Блоки: чем мир разошёлся с генератором и сценой ----
            //
            // vkcheck строит мир сам — генератором и правками сцены; здесь
            // — то же самое для каждого чанка мира ролика, и в файл идёт
            // только разница.
            const world::TerrainGenerator gen(present::SCENE_SEED);
            const present::Edits edits = present::buildEdits();
            std::vector<world::TerrainGenerator::Column> cols;
            for (const world::ChunkCoord& c : P.world().loadedCoords()) {
                const std::shared_ptr<world::Chunk> live = P.world().findChunk(c.x, c.z);
                if (!live || !live->generated.load()) continue;
                auto base = std::make_unique<world::Chunk>();
                base->coord = { c.x, 0, c.z };
                world::computeChunkColumns(gen, c.x, c.z, cols);
                world::generateChunkVoxels(*base, gen, cols.data(), present::SCENE_SEED);
                present::applyEdits(edits, c, *base);
                for (i32 lz = 0; lz < world::CHUNK_SIZE; ++lz)
                    for (i32 y = 0; y < world::CHUNK_SIZE_Y; ++y)
                        for (i32 lx = 0; lx < world::CHUNK_SIZE; ++lx) {
                            const usize k = (usize)world::chunkIndex(lx, y, lz);
                            if (live->atIndex(k) == base->atIndex(k)) continue;
                            st.cells.push_back({ c.x * world::CHUNK_SIZE + lx, y,
                                                 c.z * world::CHUNK_SIZE + lz, live->atIndex(k) });
                        }
            }

            // ---- Существа, герой, предметы: рендерами игры ----
            const f32 t = P.worldTime();
            render::MobRenderer mobs;
            mobs.buildModels();
            mobs.rebuild(P.registry(), t);
            append(st, mobs.models().meshes(), mobs.frame());
            render::NpcRenderer npcs;
            npcs.buildModels();
            if (eyes) {
                // Камера — в глазах героя, туда, куда повёрнута его модель.
                const ecs::Entity hero = P.hero().entity();
                const auto* fc = P.registry().get<ecs::Facing>(hero);
                const glm::vec3 eye = P.hero().controller.state().position +
                                      glm::vec3(0.f, P.hero().firstPersonEye, 0.f);
                st.yaw = fc ? fc->yaw : st.yaw;
                st.pitch = eyesPitch;
                st.eye[0] = eye.x; st.eye[1] = eye.y; st.eye[2] = eye.z;
                npcs.setEyes({ true, hero, st.yaw, st.pitch });
            }
            npcs.rebuild(P.registry(), t, true);
            append(st, npcs.models().meshes(), npcs.frame());
            render::ItemRenderer lying;
            const std::vector<render::VoxelMesh> itemMeshes = lying.buildModels();
            lying.rebuild(P.registry(), t);
            append(st, itemMeshes, lying.frame());

            std::printf("presentstate: кадр %u, %.1f с показа, мир жил %.1f с; блоков иначе, чем у "
                        "генератора: %zu; мешей %zu, экземпляров %zu (твари %zu, жители и герой %zu, "
                        "предметы %zu)\n",
                        st.shot, (double)st.local, (double)st.worldTime, st.cells.size(), st.meshes.size(),
                        st.instances.size(), mobs.frame().size(), npcs.frame().size(), lying.frame().size());
            if (!present_state::write(out, st)) {
                std::printf("presentstate: не записать %s\n", out.c_str());
                rc = 1;
            } else {
                std::printf("presentstate: записан %s\n", out.c_str());
            }
            const glm::vec3 h = P.hero().controller.state().position;
            std::printf("presentstate: герой у (%.1f %.1f %.1f); ", (double)h.x, (double)h.y, (double)h.z);
            if (foeFrom < 0.f) std::printf("твари поединка не было\n");
            else std::printf("тварь поединка в мире с %.1f по %.1f с\n", (double)foeFrom, (double)foeUntil);
        }
    }
    jobs::gJobs.stop();
    return rc;
}
