// ============================================================
// tools/fuzz/fuzz_save.cpp — фаззинг всего, что читает сохранения и
// данные извне (ROADMAP «Полнота проверок», TESTING_AUDIT §3, п. 6).
//
// Сохранение — вход не только своей игры: выгруженный мир (.ghwrld)
// приходит из общей папки, с другого устройства, от другого игрока;
// файлы каталога портятся на диске; settings.cfg правят руками; TOML —
// контент и будущие моды. Контрольные суммы ловят случайную порчу, а
// не подобранный файл. Здесь каждый разборщик получает произвольные
// байты: падение, выход за границы, неопределённое поведение, утечка
// или просьба памяти на миллиард записей — находка.
//
// Первый байт входа — что разбирать (Mode), остальное — данные. Семена
// пишет сама цель (FUZZ_SEEDS_OUT=каталог): настоящий мир текущего
// формата — сохранение, части, манифест, выгрузка, настройки, контент.
// В репозитории их нет: формат до первого Playtest меняется свободно
// (CLAUDE.md), и сохранённые байты молча устарели бы.
//
// Сборка — tools/hostcheck/quick.sh --fuzz, прогон — tools/fuzz/run.sh.
// ============================================================
#include "core/crashlog.h"
#include "core/file_io.h"
#include "config/settings.h"
#include "data/toml.h"
#include "ecs/components.h"
#include "items/item_def.h"
#include "items/currency.h"
#include "npc/npc_def.h"
#include "npc/npc_spawner.h"
#include "save/save_export.h"
#include "save/save_manager.h"
#include "save/world_catalog.h"
#include "save/world_delta.h"
#include "settlement/settlement.h"
#include "world/block.h"
#include "world/hazards.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

enum Mode : u8 {
    WorldPart,      ///< часть «world» — вместо настоящей, остальные целы
    PlayerPart,     ///< часть хозяина — так же
    RegionPart,     ///< часть региона — так же (правки вокселей, поселения)
    Manifest,       ///< файл манифеста каталога
    PartFile,       ///< файл части (заголовок, сжатие, сумма)
    Import,         ///< выгруженный мир .ghwrld
    SettingsFile,   ///< settings.cfg
    Toml,           ///< текст TOML
    MODE_COUNT
};

const std::string DIR = "build/fuzz/work";

void writeFile(const std::string& path, const u8* data, size_t size) {
    if (std::FILE* f = std::fopen(path.c_str(), "wb")) {
        if (size) std::fwrite(data, 1, size, f);
        std::fclose(f);
    }
}

std::vector<u8> readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return std::vector<u8>(std::istreambuf_iterator<char>(f), {});
}

void seed(const char* dir, const char* name, Mode m, const std::vector<u8>& body) {
    std::vector<u8> in;
    in.push_back((u8)m);
    in.insert(in.end(), body.begin(), body.end());
    writeFile(std::string(dir) + "/" + name, in.data(), in.size());
}

/// Настоящий мир текущего формата: части — для семян и для режимов
/// частей (вход подменяет одну, остальные — отсюда), слот — для семян.
struct RealWorld {
    std::vector<save::CatalogPart> parts;
    const save::CatalogPart* world  = nullptr;
    const save::CatalogPart* host   = nullptr;
    const save::CatalogPart* region = nullptr;
};
RealWorld gReal;

/// Записать мир, прочитать его тем же SaveManager::read и оставить
/// слот на диске (его снимут семена или следующий запуск).
save::SaveSlot makeRealWorld(save::SaveManager& mgr) {
    mgr.init(DIR.c_str());
    const save::SaveSlot slot = mgr.slots().slot(0, 0);
    slot.removeFiles();

    constexpr u64 SEED = 0xF0CC0F0CCull;
    world::ChunkManager wd(SEED, 2);
    world::DayCycle day;
    save::WorldDeltaStore deltas;
    deltas.recordBlock(5, 40, 7, 1);
    deltas.recordBlock(-1100, 41, 2000, 2);
    ecs::Registry reg;
    const ecs::Entity player = reg.create();
    reg.add(player, ecs::Transform{});
    reg.add(player, items::Wallet{});
    npc::NpcSpawner spawner;
    settlement::Settlements& st = spawner.settlements();
    for (i32 sz = -6; sz <= 6; ++sz)
        for (i32 sx = -6; sx <= 6; ++sx)
            if (settlement::Settlement* v = st.at(wd.generator(), sx, sz, SEED)) {
                if (!v->residents.empty()) st.markDead(v->id, v->residents.back().key);
                sz = sx = 7;
            }
    hazards::TreasureKeeper treasures;
    if (mgr.save(slot, wd, reg, player, deltas, SEED, 99, day, spawner, treasures, "Семя") !=
        save::SaveStatus::Ok) {
        std::printf("семена: мир не сохранился\n");
        std::exit(1);
    }
    save::LoadedSave loaded;
    if (mgr.read(slot, loaded) != save::SaveStatus::Ok) {
        std::printf("семена: мир не читается\n");
        std::exit(1);
    }
    gReal.parts = std::move(loaded.parts);
    for (const save::CatalogPart& p : gReal.parts) {
        if (p.name == "world") gReal.world = &p;
        else if (p.name.rfind("participant_", 0) == 0) gReal.host = &p;
        else if (!gReal.region) gReal.region = &p;
    }
    if (!gReal.world || !gReal.host || !gReal.region) {
        std::printf("фаззинг: в настоящем мире нет мира, хозяина или региона\n");
        std::exit(1);
    }
    return slot;
}

/// Семена — настоящий мир текущего формата: на них фаззер начинает с
/// разборов, которые идут до конца, а не спотыкаются о первый байт.
void writeSeeds(const char* out, const save::SaveSlot& slot) {
    sys::makeDirs(out);
    for (const save::CatalogPart& p : gReal.parts) {
        const Mode m = &p == gReal.world ? WorldPart : &p == gReal.host ? PlayerPart : RegionPart;
        seed(out, ("part-" + p.name).c_str(), m, p.body);
    }
    seed(out, "manifest", Manifest, readFile(slot.path() + "/" + save::CATALOG_MANIFEST));
    for (const std::string& f : save::catalogFiles(slot.path()))
        if (f != save::CATALOG_MANIFEST) {
            seed(out, ("file-" + f).c_str(), PartFile, readFile(slot.path() + "/" + f));
            break;
        }
    std::string exported;
    if (save::exportSlot(slot, DIR, exported) == save::TransferStatus::Ok)
        seed(out, "export", Import, readFile(exported));
    config::Settings defaults;
    defaults.save(DIR + "/settings-seed.cfg");
    seed(out, "settings", SettingsFile, readFile(DIR + "/settings-seed.cfg"));
    for (const char* toml : { "app/src/main/data/content/items.toml",
                              "app/src/main/data/content/mobs.toml",
                              "app/src/main/data/content/lang/ru.toml" })
        seed(out, (std::string("toml-") + (std::strrchr(toml, '/') + 1)).c_str(), Toml, readFile(toml));
    std::printf("семена: %zu частей, манифест, файл части, выгрузка, настройки, TOML — в %s\n",
                gReal.parts.size(), out);
}

/// Части настоящего мира, где `which` заменена входом.
save::SaveStatus partsWith(const save::CatalogPart* which, const u8* data, size_t size) {
    std::vector<save::CatalogPart> parts = gReal.parts;
    for (save::CatalogPart& p : parts)
        if (p.name == which->name) p.body.assign(data, data + size);
    return save::checkParts(parts);
}

} // namespace

extern "C" int LLVMFuzzerInitialize(int*, char***) {
    // Журнал — в память и прочь: миллионы разборов не пишут его на диск.
    crash::setEnabled(false);
    sys::makeDirs(DIR.c_str());
    items::items();
    world::blocks();
    npc::npcRegistry();
    save::SaveManager mgr;
    const save::SaveSlot slot = makeRealWorld(mgr);
    if (const char* out = std::getenv("FUZZ_SEEDS_OUT")) {
        writeSeeds(out, slot);
        slot.removeFiles();
        std::exit(0);
    }
    slot.removeFiles();
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const u8* data, size_t size) {
    if (size < 1) return 0;
    const Mode mode = (Mode)(data[0] % MODE_COUNT);
    ++data;
    --size;
    // Части — тем же разбором, что у загрузки (save::checkParts): своя
    // раскладка здесь устарела бы молча при первой правке формата.
    switch (mode) {
        case WorldPart:  partsWith(gReal.world, data, size);  break;
        case PlayerPart: partsWith(gReal.host, data, size);   break;
        case RegionPart: partsWith(gReal.region, data, size); break;
        case Manifest: {
            const std::string dir = DIR + "/manifest";
            sys::makeDir(dir.c_str());
            writeFile(dir + "/" + save::CATALOG_MANIFEST, data, size);
            save::SlotMeta meta;
            save::readCatalogMeta(dir, meta);
            std::vector<save::CatalogPart> parts;
            save::readCatalog(dir, save::SAVE_VERSION, meta, parts);
            save::catalogComplete(dir);
            break;
        }
        case PartFile: {
            const std::string path = DIR + "/part.vxp";
            writeFile(path, data, size);
            save::SaveFileHeader h;
            std::vector<u8> body;
            save::readSaveFile(path, save::SAVE_VERSION, h, body);
            break;
        }
        case Import: {
            const std::string file = DIR + "/fuzz" + std::string(save::EXPORT_EXT);
            writeFile(file, data, size);
            const save::SaveSlot slot(DIR + "/import", 0, 0);
            sys::makeDir((DIR + "/import").c_str());
            if (save::importSlot(file, slot) == save::TransferStatus::Ok) {
                // Принятое загрузкой — дальше читается как мир.
                save::SlotMeta meta;
                std::vector<save::CatalogPart> parts;
                save::readCatalog(slot.path(), save::SAVE_VERSION, meta, parts);
            }
            slot.removeFiles();
            break;
        }
        case SettingsFile: {
            const std::string path = DIR + "/settings.cfg";
            writeFile(path, data, size);
            config::Settings s;
            s.load(path);
            break;
        }
        case Toml: {
            data::Document doc;
            data::Errors err;
            doc.parse(std::string_view((const char*)data, size), "fuzz.toml", err);
            break;
        }
        case MODE_COUNT:
            break;
    }
    return 0;
}
