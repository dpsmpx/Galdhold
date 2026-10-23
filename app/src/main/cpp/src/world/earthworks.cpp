/**
 * @file earthworks.cpp
 * @brief Мир: рельеф под постройками — площадка деревни и строения и
 * переход к окружающей земле (earthworks.h).
 */
// Генерация мира одинакова бит в бит на любой платформе (DECISIONS Р2):
// строгая плавающая точка — до всех включений (core/det_math.h).
#include "../core/det_math.h"
STRICT_FP_BEGIN
#include "earthworks.h"
#include "features.h"
#include "hydrology.h"
#include "terrain.h"
#include <algorithm>
#include <cmath>
#include <glm/vec2.hpp>

namespace world {
using namespace feat_util;

static_assert(PAD_SECTORS == (i32)(sizeof(VillageSite::belt) / sizeof(VillageSite::belt[0])),
              "у VillageSite::belt по ширине на сторону света");
static_assert(PAD_BELT_MAX <= 255, "ширина пояса — в байте");

namespace {

/// Расстояние со знаком от точки (px, pz) — от середины — до края
/// скруглённого квадрата полуширины `half` с углами радиуса `corner`.
/// Внутри — меньше нуля.
f32 padOutside(f32 px, f32 pz, i32 half, i32 corner) {
    const f32 inner = (f32)(half - corner);
    const f32 ax = std::fabs(px) - inner, az = std::fabs(pz) - inner;
    const f32 ox = std::max(ax, 0.f), oz = std::max(az, 0.f);
    return std::sqrt(ox * ox + oz * oz) + std::min(std::max(ax, az), 0.f) - (f32)corner;
}

/// Площадка: внутри — её высота, в поясе шириной `belt` — природный
/// отход от неё, растущий плавной ступенью от нуля у края до полного,
/// за поясом — `h` как есть.
///
/// Склон перехода — не круче природного отхода, разложенного на ширину
/// пояса: у края земля ложится к площадке без излома, к концу пояса —
/// снова природная, холмы и ложбины округи в поясе не срезаны, а
/// пологи.
f32 blend(f32 out, f32 belt, f32 level, f32 h) {
    if (out <= 0.f) return level;
    if (out >= belt) return h;
    const f32 t = out / belt;
    const f32 w = t * t * (3.f - 2.f * t);
    return level + (h - level) * w;
}

/// Направления через 15° — без тригонометрии: тот же мир на любой
/// платформе. Четверть круга, остальное — поворотом.
glm::vec2 ray(i32 i) {
    static const f32 Q[6][2] = {
        { 1.f, 0.f }, { 0.9659258f, 0.2588190f }, { 0.8660254f, 0.5f },
        { 0.7071068f, 0.7071068f }, { 0.5f, 0.8660254f }, { 0.2588190f, 0.9659258f },
    };
    i = ((i % 24) + 24) % 24;
    f32 c = Q[i % 6][0], s = Q[i % 6][1];
    for (i32 q = i / 6; q > 0; --q) {
        const f32 t = c;
        c = -s;
        s = t;
    }
    return { c, s };
}

/// Ширина пояса деревни в сторону (px, pz): по сторонам света — из
/// VillageSite::belt, плавно между ними.
f32 villageBelt(const VillageSite& v, f32 px, f32 pz) {
    constexpr f32 PI2 = 6.2831853f;
    f32 a = dmath::atan2(pz, px);
    if (a < 0.f) a += PI2;
    const f32 t = a / PI2 * (f32)PAD_SECTORS;
    const i32 k = std::min((i32)t, PAD_SECTORS - 1);
    const f32 f = t - (f32)k;
    auto at = [&](i32 i) {
        const u8 b = v.belt[i % PAD_SECTORS];
        return b ? (f32)b : (f32)PAD_BELT_MIN;
    };
    return at(k) + (at(k + 1) - at(k)) * f;
}

/// Высота колонки с правкой площадки деревни `v`.
f32 villagePadHeight(const VillageSite& v, i32 x, i32 z, f32 h) {
    const f32 px = (f32)(x - v.center.x), pz = (f32)(z - v.center.z);
    const f32 out = padOutside(px, pz, PAD_HALF, PAD_CORNER);
    if (out <= 0.f) return (f32)v.center.y;
    return blend(out, villageBelt(v, px, pz), (f32)v.center.y, h);
}

/// Высота колонки с правкой площадки строения `p`.
f32 sitePadHeight(const SitePad& p, i32 x, i32 z, f32 h) {
    const f32 out = padOutside((f32)(x - p.center.x), (f32)(z - p.center.z),
                               SITE_PAD_HALF, SITE_PAD_CORNER);
    return blend(out, (f32)SITE_PAD_BELT, (f32)p.center.y, h);
}

/// Точки пробы пояса площадки строения: 24 направления через 15°, на
/// каждом — отступы 3, 6, 9 и 12 блоков от края. Одни на все площадки:
/// считаются один раз.
struct BeltProbes {
    static constexpr i32 RAYS = 24, STEPS = SITE_PAD_BELT / 3;
    glm::ivec2 at[RAYS * STEPS];
    BeltProbes() {
        for (i32 i = 0; i < RAYS; ++i) {
            const glm::vec2 u = ray(i);
            for (i32 k = 0; k < STEPS; ++k) {
                const f32 out = (f32)(3 * (k + 1));
                f32 r = 0.f;
                while (padOutside(u.x * r, u.y * r, SITE_PAD_HALF, SITE_PAD_CORNER) < out) r += 0.5f;
                at[i * STEPS + k] = { (i32)std::lround(u.x * r), (i32)std::lround(u.y * r) };
            }
        }
    }
};

SitePad sitePadUncached(i32 sx, i32 sz, u64 seed, const TerrainGenerator& terrain) {
    SitePad pad;
    // Башня — только в срезе; её место срез выбрал по природной земле.
    const WatchtowerSite t = watchtowerAt(sx, sz, seed, nullptr);
    if (t.exists) {
        if (!watchtowerGroundFits(terrain, t.center.x, t.center.z)) return pad;
        pad.exists = true;
        pad.center = { t.center.x, terrain.naturalSurfaceHeight(t.center.x, t.center.z), t.center.z };
        return pad;
    }
    // Дерево-подземелье — площадка под стволом, корнями и входом: на
    // склоне проём двери упирался бы в землю или обрывался.
    const DungeonSite tree = treeDungeonAt(sx, sz, seed, nullptr);
    if (tree.exists) {
        if (!treeDungeonSiteFits(terrain, tree.center.x, tree.center.z)) return pad;
        const i32 y = terrain.naturalSurfaceHeight(tree.center.x, tree.center.z);
        pad.exists = true;
        pad.center = { tree.center.x, y, tree.center.z };
        return pad;
    }
    // Сторожка входа в подземелье: подземелье есть только с входом на
    // суше (dungeonAt), и площадка — под ним.
    const DungeonSite d = dungeonAt(sx, sz, seed, terrain);
    if (!d.exists) return pad;
    const glm::ivec2 door = dungeonEntrance(d.center, d.seed);
    pad.exists = true;
    pad.center = { door.x, terrain.naturalSurfaceHeight(door.x, door.y), door.y };
    return pad;
}

} // namespace

bool sitePadGroundFits(const TerrainGenerator& terrain, i32 x, i32 z, i32 level) {
    static const BeltProbes probes;
    for (const glm::ivec2& o : probes.at)
        if (std::abs(terrain.naturalSurfaceHeight(x + o.x, z + o.y) - level) > SITE_PAD_DROP_MAX)
            return false;
    return true;
}

VillagePadFit villagePadFit(const TerrainGenerator& terrain, i32 cx, i32 cz, u32 seed) {
    VillagePadFit fit;
    // Деревня — на суше. Проверяется не только колодец, но и округа,
    // где встают дома: деревня на пятачке суши посреди залива — та же
    // деревня в море. Один мокрый край — это берег, и это даже хорошо.
    //
    // Вода — не только море: озеро и русло гидросети (она судит
    // природную землю, как и это правило). Деревня в котловине озера
    // вставала и ровнялась площадкой под его зеркалом: дома не
    // находили сухого места ни у одной улицы.
    const i32 minLand = TerrainGenerator::SEA_LEVEL + 2;
    auto wetAt = [&](i32 x, i32 z) {
        const i32 g = terrain.naturalSurfaceHeight(x, z);
        return g < minLand || terrain.hydrology().column(x, z, g).waterTop >= 0;
    };
    if (wetAt(cx, cz)) return fit;
    // Ядро (VILLAGE_CORE) — не на русле и не в долине: ни воды, ни
    // земли, которую река срезала ниже природной. Сеткой через 3 блока
    // — уже русла: русло пройдёт между точками, а его долина — нет.
    for (i32 dz = -VILLAGE_CORE; dz <= VILLAGE_CORE; dz += 3)
        for (i32 dx = -VILLAGE_CORE; dx <= VILLAGE_CORE; dx += 3) {
            if (dx * dx + dz * dz > VILLAGE_CORE * VILLAGE_CORE) continue;
            const i32 g = terrain.naturalSurfaceHeight(cx + dx, cz + dz);
            const hydro::ColumnWater w = terrain.hydrology().column(cx + dx, cz + dz, g);
            if (w.waterTop >= 0 || w.surface < g - 1) return fit;
        }
    static const i32 probe[8][2] = {
        { 36, 0 }, { -36, 0 }, { 0, 36 }, { 0, -36 },
        { 26, 26 }, { 26, -26 }, { -26, 26 }, { -26, -26 },
    };
    int wet = 0;
    for (const auto& q : probe) wet += wetAt(cx + q[0], cz + q[1]) ? 1 : 0;
    if (wet > 2) return fit;

    // Площадка — на медиане природной земли следа: половина его выше,
    // половина ниже, и переход выходит наименьшим в обе стороны.
    constexpr i32 STEP = 8;
    constexpr i32 N = 2 * (PAD_HALF / STEP) + 1;
    i32 hs[N * N];
    i32 n = 0;
    for (i32 dz = -(PAD_HALF / STEP) * STEP; dz <= PAD_HALF; dz += STEP)
        for (i32 dx = -(PAD_HALF / STEP) * STEP; dx <= PAD_HALF; dx += STEP) {
            if (padOutside((f32)dx, (f32)dz, PAD_HALF, PAD_CORNER) > 0.f) continue;
            hs[n++] = terrain.naturalSurfaceHeight(cx + dx, cz + dz);
        }
    std::nth_element(hs, hs + n / 2, hs + n);
    fit.level = std::max(hs[n / 2], minLand);
    for (i32 i = 0; i < n; ++i) fit.drop = std::max(fit.drop, std::abs(hs[i] - fit.level));
    // Круча или уступ: переход к такой площадке вышел бы горой или
    // ямой посреди склона.
    fit.ok = fit.drop <= PAD_DROP_MAX;
    if (!fit.ok) return fit;

    // Пояс по сторонам света. Чем дальше природная земля в эту сторону
    // от площадки, тем он шире: отход раскладывается на ширину пояса, и
    // переход не круче природы больше чем на блок за шаг. Земля
    // меряется лучами через 15° — по три на сторону, — на тех
    // расстояниях, где лежит пояс. Нижняя ширина — своя у каждой
    // деревни и стороны, иначе переход вокруг выходил бы правильным
    // конусом.
    for (i32 k = 0; k < PAD_SECTORS; ++k) {
        i32 dev = 0;
        for (i32 j = -1; j <= 1; ++j) {
            const glm::vec2 u = ray(3 * k + j);
            for (i32 r = PAD_HALF + 8; r <= PAD_HALF + PAD_BELT_MAX - 12; r += 8) {
                const i32 x = cx + (i32)std::lround(u.x * (f32)r);
                const i32 z = cz + (i32)std::lround(u.y * (f32)r);
                dev = std::max(dev, std::abs(terrain.naturalSurfaceHeight(x, z) - fit.level));
            }
        }
        const f32 base = (f32)PAD_BELT_MIN +
                         (f32)(hashXZ(k, 0, seed ^ 0xEA27ULL) & 0xFFu) / 255.f * 14.f;
        const f32 need = 1.5f * (f32)dev + 4.f;
        // Пояса не хватает: в эту сторону земля уходит от площадки
        // горой или обрывом, и переход вышел бы круче природы. Деревня
        // у подножия стены — та же деревня на уступе.
        if (need > (f32)PAD_BELT_MAX) { fit.ok = false; return fit; }
        fit.belt[k] = (u8)std::clamp((i32)std::ceil(std::max(base, need)), PAD_BELT_MIN, PAD_BELT_MAX);
    }
    return fit;
}

SitePad sitePadAt(i32 superX, i32 superZ, u64 worldSeed, const TerrainGenerator& terrain) {
    // Память на поток, как у villageAt: колонку у строения спрашивают
    // сотни раз, а площадка — функция ячейки и мира.
    struct Memo {
        u64 worldSeed = 0, terrainSeed = 0;
        i32 sx = 0, sz = 0;
        bool valid = false;
        SitePad pad;
    };
    static thread_local Memo memo[256];
    const u32 slot = hashXZ(superX, superZ, 0x5172EULL) & 255u;
    Memo& m = memo[slot];
    if (m.valid && m.sx == superX && m.sz == superZ && m.worldSeed == worldSeed &&
        m.terrainSeed == terrain.seed())
        return m.pad;
    m.pad = sitePadUncached(superX, superZ, worldSeed, terrain);
    m.worldSeed = worldSeed;
    m.terrainSeed = terrain.seed();
    m.sx = superX;
    m.sz = superZ;
    m.valid = true;
    return m.pad;
}

f32 shapeForStructures(const TerrainGenerator& terrain, i32 x, i32 z, f32 h) {
    // Колодец деревни и середина строения всегда внутри своей ячейки
    // сетки построек (layoutFor, срез), сторожка подземелья — не дальше
    // семидесяти блоков от зала, а правка кончается в PAD_REACH от
    // колодца: до колонки дотягиваются только постройки ячеек, которых
    // касается квадрат PAD_REACH вокруг неё, — обычно одна, у края
    // ячейки две, у угла четыре.
    static_assert(72 + SITE_PAD_HALF + SITE_PAD_BELT <= PAD_REACH,
                  "площадка сторожки — в пределах поиска");
    const auto cell = [](i32 b) { return (i32)std::floor((f32)b / (f32)SUPER_CHUNK_BLOCKS); };
    const i32 sx0 = cell(x - PAD_REACH), sx1 = cell(x + PAD_REACH);
    const i32 sz0 = cell(z - PAD_REACH), sz1 = cell(z + PAD_REACH);
    const u64 seed = terrain.seed();
    // Ячейки — в одном порядке у любого, кто спрашивает: две площадки,
    // чьи пояса сходятся, правят колонку по очереди одинаково. Сначала
    // деревни, потом строения: площадка башни в поясе деревни остаётся
    // ровной.
    for (i32 sz = sz0; sz <= sz1; ++sz)
        for (i32 sx = sx0; sx <= sx1; ++sx) {
            const VillageSite v = villageAt(sx, sz, seed, &terrain);
            if (!v.exists) continue;
            if (std::abs(x - v.center.x) >= PAD_REACH || std::abs(z - v.center.z) >= PAD_REACH)
                continue;
            h = villagePadHeight(v, x, z, h);
        }
    constexpr i32 SITE_REACH = SITE_PAD_HALF + SITE_PAD_BELT;
    for (i32 sz = sz0; sz <= sz1; ++sz)
        for (i32 sx = sx0; sx <= sx1; ++sx) {
            const SitePad p = sitePadAt(sx, sz, seed, terrain);
            if (!p.exists) continue;
            if (std::abs(x - p.center.x) >= SITE_REACH || std::abs(z - p.center.z) >= SITE_REACH)
                continue;
            h = sitePadHeight(p, x, z, h);
        }
    return h;
}

} // namespace world
