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
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace save {

namespace {

constexpr u32 MANIFEST_MAGIC  = 0x464D5856u;   // "VXMF"
/// 2 — у записи части своя версия тела: при записи не открываются
/// заголовки неизменных частей (лишнее чтение диска на каждом
/// автосохранении телефона). Прежний формат не читается: совместимость
/// сохранений — с выпуска 1.0 (CLAUDE.md).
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
    u32 version = 0; ///< версия формата тела (SaveFileHeader::version)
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
    w.writeU32(m.version);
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
    bool ok = r.u32v(m.version) && r.u32v(m.profileId) && r.u32v(m.slotId) &&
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
        w.writeU32(e.version);
    }
    w.writeU32(crc32_compute(w.data().data(), w.size()));
    return w.data();
}

/// Чем кончилось чтение манифеста.
enum class ManifestRead : u8 {
    Ok,
    Missing,       ///< файла нет
    Damaged,       ///< файл есть, но это не манифест или он испорчен
    /// Подпись своя, контрольная сумма сошлась, номер раскладки — чужой
    /// (MANIFEST_FORMAT): мир другой версии игры, а не повреждённый
    /// (аудит AA-готовности, SAVE-007). Метаданных чужой раскладки не
    /// разобрать.
    OtherFormat,
};

/// false — манифеста нет, он битый или другого формата; что именно —
/// в `how`. `file` — текущий манифест или прошлого поколения.
bool readManifest(const std::string& dir, Manifest& m, ManifestRead* how = nullptr,
                  const char* file = CATALOG_MANIFEST) {
    ManifestRead dummy;
    ManifestRead& out = how ? *how : dummy;
    out = ManifestRead::Missing;
    const std::string path = dir + "/" + file;
    FILE* f = sys::openFile(path.c_str(), "rb");
    if (!f) return false;
    out = ManifestRead::Damaged;
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz < 8 || (usize)sz > MANIFEST_MAX_BYTES) { std::fclose(f); return false; }
    std::vector<u8> buf((usize)sz);
    const usize got = std::fread(buf.data(), 1, buf.size(), f);
    std::fclose(f);
    if (got != buf.size()) return false;

    const auto le32 = [&](usize at) {   // LE, как пишет ByteWriter
        return (u32)buf[at] | ((u32)buf[at + 1] << 8) | ((u32)buf[at + 2] << 16) |
               ((u32)buf[at + 3] << 24);
    };
    if (le32(0) != MANIFEST_MAGIC) return false;
    // Контрольная сумма — до номера раскладки: она в хвосте у манифеста
    // любой версии (подпись, номер — в начале, CRC32 всего прочего — в
    // конце; это правило раскладки не меняется). Иначе порча байта номера
    // читалась бы «другой версией», и загрузка не дошла бы до целого
    // прошлого поколения (проверяющий, 1 ноября 2026).
    const u32 crc = le32(buf.size() - 4);
    if (crc32_compute(buf.data(), buf.size() - 4) != crc) {
        LOGE("Каталог %s: манифест испорчен", dir.c_str());
        return false;
    }
    if (le32(4) != MANIFEST_FORMAT) {
        LOGW("Каталог %s: манифест формата %u, игра читает %u — мир другой версии игры",
             dir.c_str(), le32(4), MANIFEST_FORMAT);
        out = ManifestRead::OtherFormat;
        return false;
    }
    ByteReader r(buf.data(), buf.size() - 4);
    u32 magic = 0, format = 0, n = 0;
    if (!r.u32v(magic) || magic != MANIFEST_MAGIC) return false;
    if (!r.u32v(format) || format != MANIFEST_FORMAT) return false;
    if (!readMeta(r, m.meta) || !r.u64v(m.gen) || !r.varU32v(n) || n > MAX_PARTS) return false;
    m.entries.resize(n);
    for (Entry& e : m.entries) {
        if (!r.strv(e.name) || !r.u64v(e.gen) || !r.u64v(e.hash) || !r.u32v(e.size) ||
            !r.u32v(e.version))
            return false;
        // Имя из файла становится путём: чужой каталог не выведет
        // запись за его пределы.
        if (!validPartName(e.name)) return false;
    }
    m.meta.slotChecksum = crc;
    m.meta.exists = true;
    out = ManifestRead::Ok;
    return true;
}

/// Записать манифест `file` атомарно: временный файл, сброс на диск,
/// замена. Неудача оставляет прежний файл целым.
bool writeManifestFile(const std::string& dir, const char* file, const std::vector<u8>& bytes) {
    const std::string path = dir + "/" + file;
    const std::string tmp  = path + ".tmp";
    FILE* f = sys::openFile(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    ok = ok && sys::flushToDisk(f);
    std::fclose(f);
    if (!ok || !sys::replaceFile(tmp.c_str(), path.c_str())) {
        sys::removeFile(tmp.c_str());
        return false;
    }
    syncDir(dir);
    return true;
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
                        CatalogWriteStats* stats, bool commit, u64 maxBytes)
{
    CatalogWriteStats st;
    // Сумма — до первого файла: отказ не оставляет на диске ничего.
    u64 total = 0;
    for (const CatalogPart& p : parts) total += p.body.size();
    if (total > maxBytes) {
        LOGE("Каталог %s: мир %llu байт — больше предела %llu", dir.c_str(),
             (unsigned long long)total, (unsigned long long)maxBytes);
        return SaveStatus::WriteError;
    }
    if (!sys::makeDir(dir.c_str())) {
        LOGE("Каталог %s не создан", dir.c_str());
        return SaveStatus::WriteError;
    }
    Manifest old;
    bool hasOld = readManifest(dir, old);
    // Текущий манифест не читается, а прошлое поколение цело (загрузка
    // открыла его, а сделать текущим не смогла): прежнее — оно. Иначе
    // новое поколение начиналось бы с первого номера и затирало файлы,
    // на которые ссылается единственный целый мир слота (проверяющий,
    // 1 ноября 2026).
    if (!hasOld) hasOld = readManifest(dir, old, nullptr, CATALOG_MANIFEST_PREV);
    // Прежнее — того же мира той же версии: только тогда его файлы годятся
    // в новое поколение и оно само — в прошлое (SAVE-004). Часть чужого
    // мира с тем же телом несёт в заголовке чужое зерно, и чтение её
    // отвергло бы («часть не та») — запись поверх слота другого мира
    // («Заменить мир?») пишет все части заново.
    const bool keepPrev = hasOld && old.meta.seed == meta.seed && old.meta.version == meta.version;

    Manifest m;
    m.meta = meta;
    m.gen  = hasOld ? old.gen + 1 : 1;
    // Номер нового поколения — выше всех файлов частей в каталоге: файл
    // нового поколения не ложится поверх файла, который ещё может
    // понадобиться (прежний манифест не прочитан — номера не знаем).
    {
        std::vector<std::string> names;
        if (sys::listDir(dir.c_str(), names))
            for (const std::string& n : names) {
                const usize dot = n.rfind('.');
                if (dot == std::string::npos || n.compare(dot, std::string::npos, ".vxp") != 0) continue;
                const usize gdot = n.rfind('.', dot - 1);
                if (gdot == std::string::npos || dot - gdot - 1 != 16) continue;
                const u64 g = std::strtoull(n.substr(gdot + 1, 16).c_str(), nullptr, 16);
                // Чужой номер у предела счёта не переводит счёт через ноль.
                if (g >= m.gen && g < ~0ull - 1) m.gen = g + 1;
            }
    }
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
        // Не изменилась — файл прежний. Только той же версии тел: каталог
        // новой версии поверх слота старой указал бы на её части — и не
        // прочитался бы. Версия — в записи манифеста: заголовки частей
        // при записи не открываются.
        const Entry* was = nullptr;
        if (keepPrev)
            for (const Entry& o : old.entries) if (o.name == p.name) { was = &o; break; }
        if (was && was->hash == e.hash && was->size == e.size && was->version == meta.version) {
            e.gen     = was->gen;
            e.version = was->version;
            ++st.kept;
        } else {
            e.gen     = m.gen;
            e.version = meta.version;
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
    // Части на диске. Прежний манифест — прошлым поколением (SAVE-004):
    // его файлы ниже не убираются, и испорченная на диске часть нового
    // поколения не уносит мир целиком. Потом — новый манифест, атомарно:
    // до переименования действует прежний, после — новый, и оба целы.
    //
    // Прошлое — только того же мира (keepPrev): запись поверх слота
    // другого мира не делает прошлым чужой мир — загрузка открыла бы его
    // вместо испорченного своего. Прежнего манифеста нет или он чужой —
    // прошлого поколения нет совсем, и висячий манифест прошлого (его
    // части уберёт уборка) снимается до нового.
    syncDir(dir);
    if (keepPrev && !writeManifestFile(dir, CATALOG_MANIFEST_PREV, encodeManifest(old)))
        return SaveStatus::WriteError;
    if (!writeManifestFile(dir, CATALOG_MANIFEST, encodeManifest(m))) return SaveStatus::WriteError;
    // Манифест прошлого другого мира — только после записи нового: не
    // записался новый — прежнее цело. Не убрался — мир уже записан, и
    // «не сохранено» было бы неправдой; чужое прошлое загрузка не
    // откроет (SaveManager::read сверяет зерно с текущим).
    if (!keepPrev) {
        const std::string prev = dir + "/" + CATALOG_MANIFEST_PREV;
        if (sys::isFile(prev.c_str()) && !sys::removeFile(prev.c_str()))
            LOGW("Каталог %s: манифест прошлого поколения другого мира не убран", dir.c_str());
    }

    // Уборка: файлы частей, на которые не ссылается ни новый манифест,
    // ни прошлого поколения, и брошенные временные. Чужие файлы в
    // каталоге не трогаем.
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
            if (keepPrev)
                for (const Entry& e : old.entries)
                    if (!live && partFile(e.name, e.gen) == n) live = true;
            if (!live) drop.push_back(n);
        }
        std::string path;
        for (const std::string& n : drop) {
            path.assign(dir).append(1, '/').append(n);
            if (sys::removeFile(path.c_str())) ++st.removed;
        }
    }
    if (stats) *stats = st;
    return SaveStatus::Ok;
}

bool readCatalogMeta(const std::string& dir, SlotMeta& out, bool previous) {
    Manifest m;
    if (!readManifest(dir, m, nullptr, previous ? CATALOG_MANIFEST_PREV : CATALOG_MANIFEST)) return false;
    out = m.meta;
    return true;
}

SaveStatus readCatalog(const std::string& dir, u32 expectedVersion,
                       SlotMeta& meta, std::vector<CatalogPart>& parts, u64 maxBytes,
                       bool previous)
{
    parts.clear();
    Manifest m;
    ManifestRead how = ManifestRead::Missing;
    if (!readManifest(dir, m, &how, previous ? CATALOG_MANIFEST_PREV : CATALOG_MANIFEST))
        return how == ManifestRead::Missing     ? SaveStatus::FileNotFound
             : how == ManifestRead::OtherFormat ? SaveStatus::UnsupportedVersion
                                                : SaveStatus::CorruptedData;
    meta = m.meta;
    if (meta.version != expectedVersion) return SaveStatus::UnsupportedVersion;

    // Сумма по манифесту — до первой части. Каждое тело потом сверяется
    // с размером из манифеста, так что в памяти больше суммы не будет
    // (плюс одна часть, которая не сошлась).
    u64 total = 0;
    for (const Entry& e : m.entries) total += e.size;
    if (total > maxBytes) {
        LOGE("Каталог %s: мир %llu байт — больше предела %llu", dir.c_str(),
             (unsigned long long)total, (unsigned long long)maxBytes);
        return SaveStatus::CorruptedData;
    }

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

bool catalogOtherFormat(const std::string& dir) {
    Manifest m;
    ManifestRead how = ManifestRead::Missing;
    readManifest(dir, m, &how);
    return how == ManifestRead::OtherFormat;
}

bool catalogHasPrevious(const std::string& dir) {
    Manifest m;
    return readManifest(dir, m, nullptr, CATALOG_MANIFEST_PREV);
}

bool promotePreviousCatalog(const std::string& dir) {
    Manifest m;
    if (!readManifest(dir, m, nullptr, CATALOG_MANIFEST_PREV)) return false;
    return writeManifestFile(dir, CATALOG_MANIFEST, encodeManifest(m));   // сам синхронизирует каталог
}

bool catalogComplete(const std::string& dir, bool previous) {
    Manifest m;
    if (!readManifest(dir, m, nullptr, previous ? CATALOG_MANIFEST_PREV : CATALOG_MANIFEST)) return false;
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
    if (!readManifest(dir, m)) return out;
    out.push_back(CATALOG_MANIFEST);
    for (const Entry& e : m.entries) out.push_back(partFile(e.name, e.gen));
    return out;
}

void removeCatalog(const std::string& dir) {
    std::vector<std::string> names;
    if (sys::listDir(dir.c_str(), names))
        for (const std::string& n : names) {
            std::string path = dir;
            path.append(1, '/').append(n);
            sys::removeFile(path.c_str());
        }
    sys::removeDir(dir.c_str());
}

} // namespace save
