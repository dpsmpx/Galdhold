#include "place_words.h"
#include "../config/localization.h"
#include "../core/log.h"
#include "../data/toml.h"
#include "../quests/quest.h"
#include <array>
#include <cmath>
#include <string>
#include <utility>

namespace map {

namespace cfg = config;

namespace {

/// Разделы content/places.toml — в порядке PlaceKind; у логова один на
/// все виды.
constexpr const char* KIND_KEYS[(usize)PlaceKind::Count] = {
    "village", "dungeon", "tree_dungeon", "lair", "castle", "watchtower", "ruin",
};

struct Words {
    std::string near, sign;
};

std::array<Words, (usize)PlaceKind::Count>& words() {
    static std::array<Words, (usize)PlaceKind::Count> w;
    return w;
}

/// Ближе этого к месту, которое видел, — «вы здесь», блоков: сторона на
/// шаге от двери не говорит ничего.
constexpr f32 HERE_RADIUS = 12.f;

f32 flatDist(glm::vec2 to, const glm::vec3& from) {
    const f32 dx = to.x - from.x, dz = to.y - from.z;
    return std::sqrt(dx * dx + dz * dz);
}

bool seen(const Place& p, const KnownMap* km) {
    const KnownPlace* k = km ? km->find(p) : nullptr;
    return k && !k->areaOnly();
}

} // namespace

const char* distanceWord(f32 blocks) {
    return blocks < NEAR_WORDS ? "close by"
         : blocks < FAR_WORDS  ? "a fair walk away"
         :                       "far away";
}

bool loadPlaceWords(const platform::Assets& assets, data::Errors& err) {
    const usize before = err.count();
    data::Document doc;
    if (!doc.load(assets, "content/places.toml", err)) return false;
    data::Table root = doc.root();
    std::array<Words, (usize)PlaceKind::Count> w;
    for (usize i = 0; i < w.size(); ++i) {
        data::Table t = root.table(KIND_KEYS[i], err);
        if (!t.valid()) continue;
        w[i].near = t.string("near", err);
        w[i].sign = t.string("sign", err);
        if (w[i].near.empty()) t.fail(err, "near", "пусто: ориентиру нечем назваться");
        if (w[i].sign.empty()) t.fail(err, "sign", "пусто: место не узнать");
        t.finish(err);
    }
    root.finish(err);
    const bool ok = err.count() == before;
    if (ok) words() = std::move(w);
    LOGI("Места словами: из %s%s", doc.name().c_str(), ok ? "" : " — с ошибками, прежние");
    return ok;
}

const char* placeNear(PlaceKind k) {
    return (usize)k < (usize)PlaceKind::Count ? words()[(usize)k].near.c_str() : "";
}

const char* placeSign(PlaceKind k) {
    return (usize)k < (usize)PlaceKind::Count ? words()[(usize)k].sign.c_str() : "";
}

glm::vec2 headingPoint(const Place& p, const KnownMap* km) {
    if (!seen(p, km)) return areaCenter(p);
    return { (f32)p.at.x + 0.5f, (f32)p.at.z + 0.5f };
}

const char* placeHeading(const Place& p, const KnownMap* km, const glm::vec3& from) {
    const glm::vec2 to = headingPoint(p, km);
    const f32 d = flatDist(to, from);
    if (d < (seen(p, km) ? HERE_RADIUS : (f32)AREA_RADIUS)) return "";
    return compassDir(to.x - from.x, to.y - from.z);
}

std::string placeWay(const Place& p, const KnownMap* km, const glm::vec3& from,
                     u64 seed, const world::TerrainGenerator& terrain) {
    const char* name = cfg::tr(placeName(p));
    std::string out;
    if (const char* dir = placeHeading(p, km, from); !*dir) {
        out = cfg::trf(seen(p, km) ? "%s: you are here." : "%s: somewhere around here.", name);
    } else {
        const char* far = cfg::tr(distanceWord(flatDist(headingPoint(p, km), from)));
        std::string head = cfg::trf("%s: %s, %s", name, cfg::tr(dir), far);
        // Ориентир — другое место рядом: его видно издалека, а само
        // место — не всегда (вход подземелья в лесу, руина в низине).
        Place mark{};
        if (landmarkNear(p, seed, terrain, mark) && *placeNear(mark.kind))
            head += cfg::trf(", %s", cfg::tr(placeNear(mark.kind)));
        out = head + '.';
    }
    if (*placeSign(p.kind)) {
        out += '\n';
        out += cfg::trf("Sign: %s", cfg::tr(placeSign(p.kind)));
    }
    return out;
}

std::string questWay(const quests::Quest& q, const KnownMap* km, const glm::vec3& from,
                     u64 seed, const world::TerrainGenerator& terrain) {
    if (!questHasPlace(q)) return {};
    Place p{};
    if (questPlace(q, seed, terrain, p)) return placeWay(p, km, from, seed, terrain);
    // У цели ничего не стоит (место ушло из сетки или задание старое) —
    // сторона и даль до неё самой, без точки.
    const glm::ivec3 t = q.tmpl.targetLocation;
    const glm::vec2 to{ (f32)t.x + 0.5f, (f32)t.z + 0.5f };
    const f32 d = flatDist(to, from);
    if (d < HERE_RADIUS) return cfg::tr("The goal is right here.");
    return cfg::trf("Goal: %s, %s.", cfg::tr(compassDir(to.x - from.x, to.y - from.z)),
                    cfg::tr(distanceWord(d)));
}

} // namespace map
