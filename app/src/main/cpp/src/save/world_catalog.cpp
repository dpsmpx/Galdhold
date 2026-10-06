/**
 * @file world_catalog.cpp
 * @brief Сохранение — каталог мира (DECISIONS Р10).
 */
#include "world_catalog.h"
#include "save_format.h"
#include "zlib_util.h"
#include "../core/file_io.h"
#include "../core/log.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace save {

namespace {

constexpr u32 MANIFEST_MAGIC  = 0x464D5856u;   // "VXMF"
/// Разметка манифеста. Его начало постоянно в любой разметке —
/// подпись, разметка, версия формата тел, версия генератора: по нему
/// любая версия игры скажет, старше мир или новее (DECISIONS Р19).
///   1 — первая разметка каталога (Р10).
///   2 — версия генератора мира в постоянном начале (Р19).
constexpr u32 MANIFEST_FORMAT = 2u;
/// Предел на чтение манифеста и числа частей: испорченный файл не
/// должен просить памяти на миллиард регионов.
constexpr usize MANIFEST_MAX_BYTES = 4u * 1024u * 1024u;
constexpr u32   MAX_PARTS          = 65536u;

struct Entry {
    std::string name;
    u64 gen  = 0;    ///< какой записью лёг файл
    u64 hash = 0;    ///< хеш тела
    u32 size = 0;    ///< длина тела
};

struct Manifest {
    SlotMeta meta;
    u64 gen = 0;
    std::vector<Entry> entries;
};

/// Хеш тела: FNV-1a на 64 бита с длиной. Решает, переписывать ли
/// часть, и сверяет её при чтении; 32 бит контрольной суммы для
/// первого мало — совпадение значило бы потерю правки.
u64 hash64(const std::vector<u8>& body) {
    u64 h = 0xCBF29CE484222325ull;
    for (u8 b : body) { h ^= b; h *= 0x100000001B3ull; }
    h ^= (u64)body.size();
    h *= 0x100000001B3ull;
    return h;
}

std::string partFile(const std::string& name, u64 gen) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), ".%016llx.vxp", (unsigned long long)gen);
    return name + buf;
}

bool fileExists(const std::string& path) { return sys::isFile(path.c_str()); }

/// Переименования в каталоге переживают сбой питания только после
/// сброса самого каталога. Не вышло — не беда: хуже, чем без него, не
/// станет.
void syncDir(const std::string& dir) { sys::syncDir(dir.c_str()); }

void writeMeta(ByteWriter& w, const SlotMeta& m) {
    // Версия и генератор — первыми: это постоянное начало манифеста.
    w.writeU32(m.version);
    w.writeU32(m.generator);
    w.writeU32(m.profileId);
    w.writeU32(m.slotId);
    w.writeU64(m.seed);
    w.writeU64(m.timestampMs);
    w.writeU32(m.playtimeSec);
    w.writeU32(m.playerLevel);
    char name[32] = {};
    std::memcpy(name, m.playerName, 31);
    w.raw(name, 32);
    std::memset(name, 0, sizeof(name));
    std::memcpy(name, m.worldName, 31);
    w.raw(name, 32);
}

bool readMeta(ByteReader& r, SlotMeta& m) {
    bool ok = r.u32v(m.version) && r.u32v(m.generator) && r.u32v(m.profileId) && r.u32v(m.slotId) &&
              r.u64v(m.seed) && r.u64v(m.timestampMs) && r.u32v(m.playtimeSec) &&
              r.u32v(m.playerLevel) && r.rawv(m.playerName, 32) && r.rawv(m.worldName, 32);
    m.playerName[31] = '\0';
    m.worldName[31]  = '\0';
    return ok;
}

std::vector<u8> encodeManifest(const Manifest& m) {
    ByteWriter w;
    w.writeU32(MANIFEST_MAGIC);
    w.writeU32(MANIFEST_FORMAT);
    writeMeta(w, m.meta);
    w.writeU64(m.gen);
    w.varU32((u32)m.entries.size());
    for (const Entry& e : m.entries) {
        w.str(e.name);
        w.writeU64(e.gen);
        w.writeU64(e.hash);
        w.writeU32(e.size);
    }
    w.writeU32(crc32_compute(w.data().data(), w.size()));
    return w.data();
}

enum class ManifestRead : u8 {
    Missing,       ///< манифеста нет
    Broken,        ///< есть, но битый
    OtherLayout,   ///< цел, но другой разметки: известны только версии (m.meta)
    Ok,
};

ManifestRead readManifest(const std::string& dir, Manifest& m) {
    const std::string path = dir + "/" + CATALOG_MANIFEST;
    FILE* f = sys::openFile(path.c_str(), "rb");
    if (!f) return ManifestRead::Missing;
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz < 8 || (usize)sz > MANIFEST_MAX_BYTES) { std::fclose(f); return ManifestRead::Broken; }
    std::vector<u8> buf((usize)sz);
    const usize got = std::fread(buf.data(), 1, buf.size(), f);
    std::fclose(f);
    if (got != buf.size()) return ManifestRead::Broken;

    const u8* tail = buf.data() + buf.size() - 4;   // LE, как пишет ByteWriter
    const u32 crc = (u32)tail[0] | ((u32)tail[1] << 8) | ((u32)tail[2] << 16) |
                    ((u32)tail[3] << 24);
    if (crc32_compute(buf.data(), buf.size() - 4) != crc) {
        LOGE("Каталог %s: манифест испорчен", dir.c_str());
        return ManifestRead::Broken;
    }
    ByteReader r(buf.data(), buf.size() - 4);
    u32 magic = 0, format = 0, n = 0;
    if (!r.u32v(magic) || magic != MANIFEST_MAGIC) return ManifestRead::Broken;
    if (!r.u32v(format)) return ManifestRead::Broken;
    if (format != MANIFEST_FORMAT) {
        // Другая версия движка: из постоянного начала — только версии.
        // Разметки 1 генератора в начале нет, но она и так старше.
        m.meta = SlotMeta{};
        m.meta.layout = format;
        if (!r.u32v(m.meta.version)) return ManifestRead::Broken;
        if (format >= 2 && !r.u32v(m.meta.generator)) return ManifestRead::Broken;
        m.meta.slotChecksum = crc;
        return ManifestRead::OtherLayout;
    }
    if (!readMeta(r, m.meta) || !r.u64v(m.gen) || !r.varU32v(n) || n > MAX_PARTS)
        return ManifestRead::Broken;
    m.entries.resize(n);
    for (Entry& e : m.entries) {
        if (!r.strv(e.name) || !r.u64v(e.gen) || !r.u64v(e.hash) || !r.u32v(e.size))
            return ManifestRead::Broken;
        // Имя из файла становится путём: чужой каталог не выведет
        // запись за его пределы.
        if (!validPartName(e.name)) return ManifestRead::Broken;
    }
    m.meta.layout = format;
    m.meta.slotChecksum = crc;
    m.meta.exists = true;
    return ManifestRead::Ok;
}

} // namespace

bool validPartName(const std::string& name) {
    if (name.empty() || name.size() > CATALOG_NAME_MAX) return false;
    for (char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

SaveStatus writeCatalog(const std::string& dir, const SlotMeta& meta,
                        const std::vector<CatalogPart>& parts,
                        CatalogWriteStats* stats, bool commit)
{
    CatalogWriteStats st;
    if (!sys::makeDir(dir.c_str())) {
        LOGE("Каталог %s не создан", dir.c_str());
        return SaveStatus::WriteError;
    }
    Manifest old;
    const bool hasOld = readManifest(dir, old) == ManifestRead::Ok;

    Manifest m;
    m.meta = meta;
    m.gen  = hasOld ? old.gen + 1 : 1;
    for (const CatalogPart& p : parts) {
        if (!validPartName(p.name)) {
            LOGE("Каталог: недопустимое имя части «%s»", p.name.c_str());
            return SaveStatus::WriteError;
        }
        for (const Entry& e : m.entries)
            if (e.name == p.name) {
                LOGE("Каталог: часть «%s» дважды", p.name.c_str());
                return SaveStatus::WriteError;
            }

        Entry e;
        e.name = p.name;
        e.hash = hash64(p.body);
        e.size = (u32)p.body.size();
        // Не изменилась — файл прежний.
        const Entry* was = nullptr;
        if (hasOld)
            for (const Entry& o : old.entries) if (o.name == p.name) { was = &o; break; }
        if (was && was->hash == e.hash && was->size == e.size &&
            fileExists(dir + "/" + partFile(was->name, was->gen)))
        {
            e.gen = was->gen;
            ++st.kept;
        } else {
            e.gen = m.gen;
            SaveFileHeader h;
            h.version     = meta.version;
            h.profile     = meta.profileId;
            h.slot        = meta.slotId;
            h.seed        = meta.seed;
            h.timestampMs = meta.timestampMs;
            h.playtimeSec = meta.playtimeSec;
            if (const SaveStatus s = writeSaveFile(dir + "/" + partFile(e.name, e.gen), h, p.body);
                s != SaveStatus::Ok)
                return s;
            ++st.written;
            st.bytes += p.body.size();
        }
        m.entries.push_back(std::move(e));
    }
    if (!commit) {
        if (stats) *stats = st;
        return SaveStatus::Ok;
    }
    // Части на диске — теперь манифест, атомарно: до переименования
    // действует прежний, после — новый, и оба целы.
    syncDir(dir);
    const std::vector<u8> bytes = encodeManifest(m);
    const std::string path = dir + "/" + CATALOG_MANIFEST;
    const std::string tmp  = path + ".tmp";
    FILE* f = sys::openFile(tmp.c_str(), "wb");
    if (!f) return SaveStatus::WriteError;
    bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    ok = ok && sys::flushToDisk(f);
    std::fclose(f);
    if (!ok || !sys::replaceFile(tmp.c_str(), path.c_str())) {
        sys::removeFile(tmp.c_str());
        return SaveStatus::WriteError;
    }
    syncDir(dir);

    // Уборка: файлы частей, на которые новый манифест не ссылается, и
    // брошенные временные. Чужие файлы в каталоге не трогаем.
    std::vector<std::string> names;
    if (sys::listDir(dir.c_str(), names)) {
        std::vector<std::string> drop;
        for (const std::string& n : names) {
            const auto ends = [&](const char* suf) {
                const usize k = std::strlen(suf);
                return n.size() >= k && n.compare(n.size() - k, k, suf) == 0;
            };
            if (!ends(".vxp") && !ends(".tmp")) continue;
            bool live = false;
            for (const Entry& e : m.entries) if (partFile(e.name, e.gen) == n) { live = true; break; }
            if (!live) drop.push_back(n);
        }
        for (const std::string& n : drop)
            if (sys::removeFile((dir + "/" + n).c_str())) ++st.removed;
    }
    if (stats) *stats = st;
    return SaveStatus::Ok;
}

u32 catalogLayout() { return MANIFEST_FORMAT; }

bool readCatalogMeta(const std::string& dir, SlotMeta& out) {
    Manifest m;
    const ManifestRead r = readManifest(dir, m);
    if (r != ManifestRead::Ok && r != ManifestRead::OtherLayout) return false;
    out = m.meta;
    return true;
}

SaveStatus readCatalog(const std::string& dir, u32 expectedVersion,
                       SlotMeta& meta, std::vector<CatalogPart>& parts,
                       u32 expectedGenerator)
{
    parts.clear();
    Manifest m;
    switch (readManifest(dir, m)) {
        case ManifestRead::Missing: return SaveStatus::FileNotFound;
        case ManifestRead::Broken:  return SaveStatus::CorruptedData;
        case ManifestRead::OtherLayout:
            meta = m.meta;
            return versionStatus(meta.layout, MANIFEST_FORMAT);
        case ManifestRead::Ok: break;
    }
    meta = m.meta;
    // Сначала формат, потом генератор: мир другого формата и не
    // прочитать, а другого генератора — прочитать можно, но правки
    // легли бы на другую землю (DECISIONS Р19).
    if (const SaveStatus v = versionStatus(meta.version, expectedVersion); v != SaveStatus::Ok)
        return v;
    if (expectedGenerator != 0 && meta.generator != expectedGenerator)
        return SaveStatus::OtherGenerator;

    parts.reserve(m.entries.size());
    for (const Entry& e : m.entries) {
        SaveFileHeader h;
        CatalogPart p;
        p.name = e.name;
        const SaveStatus st = readSaveFile(dir + "/" + partFile(e.name, e.gen),
                                           expectedVersion, h, p.body);
        if (st != SaveStatus::Ok) { parts.clear(); return st; }
        // Та ли это часть, на которую ссылается манифест: целый файл
        // чужой записи или чужого мира сюда не подходит.
        if (h.seed != meta.seed || p.body.size() != e.size || hash64(p.body) != e.hash) {
            LOGE("Каталог %s: часть «%s» не та, что в манифесте", dir.c_str(), e.name.c_str());
            parts.clear();
            return SaveStatus::CorruptedData;
        }
        parts.push_back(std::move(p));
    }
    return SaveStatus::Ok;
}

bool catalogComplete(const std::string& dir) {
    Manifest m;
    if (readManifest(dir, m) != ManifestRead::Ok) return false;
    for (const Entry& e : m.entries)
        if (!fileExists(dir + "/" + partFile(e.name, e.gen))) return false;
    return true;
}

bool catalogPresent(const std::string& dir) {
    std::vector<std::string> names;
    return sys::listDir(dir.c_str(), names) && !names.empty();
}

std::vector<std::string> catalogFiles(const std::string& dir) {
    Manifest m;
    std::vector<std::string> out;
    if (readManifest(dir, m) != ManifestRead::Ok) return out;
    out.push_back(CATALOG_MANIFEST);
    for (const Entry& e : m.entries) out.push_back(partFile(e.name, e.gen));
    return out;
}

void removeCatalog(const std::string& dir) {
    std::vector<std::string> names;
    if (sys::listDir(dir.c_str(), names))
        for (const std::string& n : names) sys::removeFile((dir + "/" + n).c_str());
    sys::removeDir(dir.c_str());
}

} // namespace save
