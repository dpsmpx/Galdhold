/**
 * @file savegame.cpp
 * @brief Полигон: сохранение — файлом и хранилищем правок движка.
 */
#include "savegame.h"
#include "save/save_format.h"
#include <vector>

namespace polygon {

save::SaveStatus saveSim(const Sim& sim, const std::string& path) {
    save::ByteWriter w;
    w.writeU8((u8)sim.kind());
    w.writeU32((u32)sim.bodies().size());
    for (const Body& b : sim.bodies()) {
        const glm::vec3 p = b.ctl.state().position;
        w.writeF32(p.x); w.writeF32(p.y); w.writeF32(p.z);
        w.writeF32(b.yaw);
    }
    sim.deltas().write(w);

    save::SaveFileHeader h;
    h.version = SAVE_VERSION;
    h.seed    = sim.seed();
    return save::writeSaveFile(path, h, w.data());
}

save::SaveStatus loadSim(Sim& sim, const std::string& path, i32 viewDistance) {
    save::SaveFileHeader h;
    std::vector<u8> body;
    const save::SaveStatus st = save::readSaveFile(path, SAVE_VERSION, h, body);
    if (st != save::SaveStatus::Ok) return st;

    save::ByteReader r(body);
    u8 kind = 0;
    u32 count = 0;
    if (!r.u8v(kind) || kind >= (u8)WorldKind::Count || !r.u32v(count) ||
        count != Sim::PARTICIPANTS)
        return save::SaveStatus::CorruptedData;
    struct Placed { glm::vec3 pos; f32 yaw; };
    std::vector<Placed> placed(count);
    for (Placed& p : placed)
        if (!r.f32v(p.pos.x) || !r.f32v(p.pos.y) || !r.f32v(p.pos.z) || !r.f32v(p.yaw))
            return save::SaveStatus::CorruptedData;

    // Мир — заново из зерна; правки — до первого построенного чанка,
    // иначе он родится без них.
    sim.start((WorldKind)kind, h.seed, viewDistance);
    if (!sim.deltas().read(r) || !r.ok()) return save::SaveStatus::CorruptedData;
    for (u32 i = 0; i < count; ++i) sim.place(i, placed[i].pos, placed[i].yaw);
    return save::SaveStatus::Ok;
}

} // namespace polygon
