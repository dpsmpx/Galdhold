/**
 * @file save_slot.cpp
 * @brief Сохранения: бинарный формат, сжатие, дельты мира, слоты.
 */
#include "save_slot.h"
#include "world_catalog.h"
#include "../core/log.h"
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <sys/types.h>
#include <string>
#include <vector>
#include <unistd.h>
#include <dirent.h>

namespace save {

// ============================================================
// SaveSlot
// ============================================================
std::string SaveSlot::path() const {
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%s/p%u_s%u", dir_.c_str(), profile_, slot_);
    return buf;
}

bool SaveSlot::exists() const {
    return catalogComplete(path());
}

bool SaveSlot::occupied() const {
    return catalogPresent(path());
}

bool SaveSlot::readMeta(SlotMeta& out) const {
    return readCatalogMeta(path(), out);
}

void SaveSlot::removeFiles() const {
    removeCatalog(path());
}

// ============================================================
// SaveSlotManager
// ============================================================
void SaveSlotManager::init(const char* baseDir) {
    savesDir_ = baseDir ? baseDir : "/tmp";
    savesDir_ += "/saves";

    ::mkdir(savesDir_.c_str(), 0755);

    initialized_ = true;
    LOGI("SaveSlotManager: saves dir = %s", savesDir_.c_str());
}

SaveSlot SaveSlotManager::slot(u32 profile, u32 slot) const {
    return SaveSlot(savesDir_, profile, slot);
}

void SaveSlotManager::scanAll(SlotMeta outMeta[NUM_PROFILES][NUM_SLOTS]) const {
    for (u32 p = 0; p < NUM_PROFILES; ++p) {
        for (u32 s = 0; s < NUM_SLOTS; ++s) {
            outMeta[p][s] = SlotMeta{};
            const SaveSlot sl = slot(p, s);
            SlotMeta m;
            if (sl.exists() && sl.readMeta(m)) outMeta[p][s] = m;
        }
    }
}

bool continueWorld(const SaveSlotManager& slots,
                   i32 lastProfile, i32 lastSlot, u64& outSeed)
{
    outSeed = 0;
    if (lastProfile < 0 || lastSlot < 0) return false;
    if ((u32)lastProfile >= SaveSlotManager::NUM_PROFILES) return false;
    if ((u32)lastSlot    >= SaveSlotManager::NUM_SLOTS)    return false;

    const SaveSlot slot = slots.slot((u32)lastProfile, (u32)lastSlot);
    // Манифест читается, и все части на месте: иначе мир не собрать.
    SlotMeta meta{};
    if (!slot.exists() || !slot.readMeta(meta)) return false;

    // Зерно ноль — это не мир, это пустая запись: у настоящего мира
    // зерно берётся у системы и нулём не бывает.
    if (meta.seed == 0) return false;

    outSeed = meta.seed;
    return true;
}

bool firstFreeSlot(const SaveSlotManager& slots, u32& outProfile, u32& outSlot) {
    for (u32 p = 0; p < SaveSlotManager::NUM_PROFILES; ++p)
        for (u32 s = 0; s < SaveSlotManager::NUM_SLOTS; ++s) {
            if (slots.slot(p, s).occupied()) continue;
            outProfile = p;
            outSlot = s;
            return true;
        }
    return false;
}

// ============================================================
// Превью миров
// ============================================================
std::string worldPreviewPath(const std::string& savesDir, u64 seed) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "/world_%016llx.png",
                  (unsigned long long)seed);
    return savesDir + buf;
}

u32 prunePreviews(const std::string& savesDir, const std::vector<u64>& keepSeeds) {
    DIR* d = ::opendir(savesDir.c_str());
    if (!d) return 0;
    std::vector<std::string> drop;
    while (const dirent* e = ::readdir(d)) {
        const char* n = e->d_name;
        unsigned long long seed = 0;
        char tail[8] = {};
        // Ровно наш образец: world_ + 16 hex + .png. Чужие файлы в
        // каталоге сейвов не трогаем, даже похожие.
        if (std::strlen(n) != 6 + 16 + 4) continue;
        if (std::sscanf(n, "world_%16llx%7s", &seed, tail) != 2) continue;
        if (std::strcmp(tail, ".png") != 0) continue;
        bool keep = false;
        for (u64 k : keepSeeds) if (k == (u64)seed) { keep = true; break; }
        if (!keep) drop.emplace_back(savesDir + "/" + n);
    }
    ::closedir(d);
    for (const auto& path : drop) std::remove(path.c_str());
    return (u32)drop.size();
}

} // namespace save