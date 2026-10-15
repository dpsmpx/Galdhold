/**
 * @file item_models.cpp
 * @brief Предметы: воксельные модели — как предмет выглядит в мире и на значке.
 */
#include "item_models.h"
#include "item_def.h"
#include "throwable.h"
#include "../world/block_types.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace items {

namespace {

using render::VoxelModel;

// ---- Позы для значка ----
//
// Стоящее (блок, склянка, яблоко) — в изометрии: сверху-сбоку, видны
// верх и две стороны. Лежащее плашмя (клинок, лук, руна) — почти
// сверху и наискосок, чтобы длинная ось шла из левого нижнего угла в
// правый верхний: так значок оружия читается с детства.
constexpr f32 SOLID_YAW   = -0.7853982f;
constexpr f32 SOLID_PITCH =  0.5235988f;
constexpr f32 FLAT_YAW    =  0.7853982f;
constexpr f32 FLAT_PITCH  =  1.2217305f;

/// Размер вокселя: общий для предметов и существ (render::MODEL_VOXEL),
/// шестнадцать вокселей — полблока.
constexpr f32 VOXEL = render::MODEL_VOXEL;

u32 rgb(u8 r, u8 g, u8 b) {
    return ((u32)r << 24) | ((u32)g << 16) | ((u32)b << 8) | 0xFFu;
}

/// Непрозрачный вариант цвета: у воды, льда и листвы в реестре
/// блоков альфа меньше единицы, а модель рисуется без смешивания.
u32 opaque(u32 c) { return c | 0xFFu; }

u32 shade(u32 c, f32 k) {
    auto ch = [&](u32 s) {
        const f32 v = (f32)((c >> s) & 0xFFu) * k;
        return (u32)std::clamp(v, 0.f, 255.f) << s;
    };
    return ch(24) | ch(16) | ch(8) | 0xFFu;
}

u32 mix(u32 a, u32 b, f32 t) {
    auto ch = [&](u32 s) {
        const f32 va = (f32)((a >> s) & 0xFFu), vb = (f32)((b >> s) & 0xFFu);
        return (u32)std::clamp(va + (vb - va) * t, 0.f, 255.f) << s;
    };
    return ch(24) | ch(16) | ch(8) | 0xFFu;
}

u32 hash3(i32 x, i32 y, i32 z, u32 seed) {
    u32 h = seed * 0x9E3779B1u;
    h ^= (u32)x * 374761393u;
    h ^= (u32)y * 668265263u;
    h ^= (u32)z * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
f32 rnd(i32 x, i32 y, i32 z, u32 seed) {
    return (f32)(hash3(x, y, z, seed) & 0xFFFFu) / 65535.f;
}

/// Цвет с крапчатостью: живой материал не бывает однотонным, и без
/// неё модель из сотни вокселей читается заливкой.
u32 jit(u32 c, i32 x, i32 y, i32 z, u32 seed, f32 amp) {
    return amp > 0.f ? shade(c, 1.f + (rnd(x, y, z, seed) * 2.f - 1.f) * amp) : c;
}

/// Построитель: заливки коробкой и шаром, с крапчатостью.
struct B {
    VoxelModel& m;
    u32 seed;

    void put(i32 x, i32 y, i32 z, u32 c, f32 amp = 0.f) {
        m.set(x, y, z, jit(c, x, y, z, seed, amp));
    }
    void erase(i32 x, i32 y, i32 z) { m.set(x, y, z, 0u); }
    /// Коробка, границы включительно.
    void box(i32 x0, i32 y0, i32 z0, i32 x1, i32 y1, i32 z1, u32 c, f32 amp = 0.f) {
        for (i32 y = y0; y <= y1; ++y)
            for (i32 z = z0; z <= z1; ++z)
                for (i32 x = x0; x <= x1; ++x) put(x, y, z, c, amp);
    }
    /// Эллипсоид: центр и полуоси в вокселях.
    template<typename F>
    void blob(f32 cx, f32 cy, f32 cz, f32 rx, f32 ry, f32 rz, F color) {
        for (i32 y = 0; y < m.sy; ++y)
            for (i32 z = 0; z < m.sz; ++z)
                for (i32 x = 0; x < m.sx; ++x) {
                    const f32 dx = ((f32)x + 0.5f - cx) / rx;
                    const f32 dy = ((f32)y + 0.5f - cy) / ry;
                    const f32 dz = ((f32)z + 0.5f - cz) / rz;
                    if (dx * dx + dy * dy + dz * dz <= 1.f) m.set(x, y, z, color(x, y, z));
                }
    }
};

VoxelModel make(i32 sx, i32 sy, i32 sz, bool flat, f32 voxel = VOXEL) {
    VoxelModel m;
    m.resize(sx, sy, sz);
    m.voxelSize = voxel;
    m.iconYaw   = flat ? FLAT_YAW : SOLID_YAW;
    m.iconPitch = flat ? FLAT_PITCH : SOLID_PITCH;
    return m;
}

// ============================================================
// Блоки: блок в миниатюре с узором своего материала
// ============================================================
VoxelModel miniBlock(u16 blockId) {
    const world::BlockDef& d = world::blocks().get(blockId);
    constexpr i32 N = 10;
    VoxelModel m = make(N, N, N, false);
    B b{ m, 0xB10C0000u + blockId };
    const u32 top = opaque(d.colorTop), side = opaque(d.colorSide), bot = opaque(d.colorBottom);

    auto surface = [&](i32 x, i32 y, i32 z) {
        return x == 0 || y == 0 || z == 0 || x == N - 1 || y == N - 1 || z == N - 1;
    };

    for (i32 y = 0; y < N; ++y)
        for (i32 z = 0; z < N; ++z)
            for (i32 x = 0; x < N; ++x) {
                u32 c = y == N - 1 ? top : (y == 0 ? bot : side);
                f32 amp = 0.07f;
                const f32 r = rnd(x, y, z, b.seed);
                switch (blockId) {
                    case world::GRASS: {
                        // Дёрн свисает с верха неровной бахромой.
                        const f32 fringe = y == N - 2 ? 0.55f : (y == N - 3 ? 0.15f : 0.f);
                        if (y < N - 1 && r < fringe) c = top;
                        amp = 0.09f;
                        break;
                    }
                    case world::WOOD: {
                        const f32 dx = (f32)x - 4.5f, dz = (f32)z - 4.5f;
                        const f32 rad = std::sqrt(dx * dx + dz * dz);
                        if (y == 0 || y == N - 1) {
                            // Спил: годовые кольца, по краю кора.
                            c = rad > 4.2f ? side : ((i32)rad % 2 ? shade(top, 0.86f) : top);
                        } else if ((x + z) % 3 == 0) {
                            c = shade(side, 0.84f);   // борозды коры
                        }
                        amp = 0.05f;
                        break;
                    }
                    case world::LEAVES:
                        // Крона: пятнистая и с дырами по поверхности.
                        if (surface(x, y, z) && r < 0.18f) { c = 0u; break; }
                        amp = 0.16f;
                        break;
                    case world::IRON_ORE:
                    case world::GOLD_ORE: {
                        // Порода с вкраплениями металла гнёздами 2×2.
                        const u32 stone = opaque(world::blocks().get(world::STONE).colorSide);
                        const bool vein = rnd(x / 2, y / 2, z / 2, b.seed ^ 0x5EEDu) < 0.28f;
                        c = vein ? top : stone;
                        amp = vein ? 0.10f : 0.06f;
                        break;
                    }
                    case world::CACTUS:
                        if (y < N - 1 && (x % 3 == 0 || z % 3 == 0)) c = shade(side, 0.80f);
                        if (surface(x, y, z) && r < 0.05f) c = rgb(236, 228, 176);   // колючки
                        amp = 0.05f;
                        break;
                    case world::BRICK: {
                        // Кладка: ряды по три, швы вразбежку.
                        const i32 row = y / 3;
                        const bool mortar = y % 3 == 2 || ((x + z + (row % 2) * 3) % 6 == 5);
                        c = mortar ? rgb(196, 188, 172) : side;
                        amp = mortar ? 0.03f : 0.08f;
                        break;
                    }
                    case world::ICE:
                        if ((x + 2 * y + z) % 7 == 0) c = shade(c, 1.12f);
                        amp = 0.04f;
                        break;
                    case world::SNOW:
                        amp = 0.03f;
                        break;
                    case world::DIRT:
                    case world::SAND:
                        if (r < 0.05f) c = shade(c, 0.78f);   // камешки
                        break;
                    default:
                        break;
                }
                if (c) b.put(x, y, z, c, amp);
            }
    return m;
}

/// Факел: стоящая палка с намотанной паклей и пламенем.
///
/// Эта же модель стоит в мире, когда факел поставлен (блок TORCH
/// рисуется ею через render/flora_models, а не гранями во весь блок),
/// поэтому она в полблока высотой и чётной ширины: ставится серединой
/// на середину блока и ложится гранями на сетку в 1/32 блока.
VoxelModel torch() {
    VoxelModel m = make(6, 16, 6, false);
    B b{ m, 0x70C4u };
    const u32 wood  = rgb(126, 88, 52);
    const u32 tar   = rgb(62, 52, 46);
    const u32 rope  = rgb(150, 124, 86);
    const u32 ember = rgb(226, 84, 28);
    const u32 fire  = rgb(255, 142, 40);
    const u32 gold  = rgb(255, 208, 76);
    const u32 core  = rgb(255, 246, 196);

    // Древко два на два, волокна вдоль — крапчатостью по высоте.
    for (i32 y = 0; y <= 8; ++y)
        for (i32 z = 2; z <= 3; ++z)
            for (i32 x = 2; x <= 3; ++x)
                b.put(x, y, z, (x + z + y / 3) % 3 == 0 ? shade(wood, 0.86f) : wood, 0.06f);

    // Намотка: пропитанная пакля, перехваченная верёвкой; углы
    // скруглены — это пучок, а не коробка.
    b.box(1, 8, 1, 4, 10, 4, tar, 0.10f);
    for (i32 z = 1; z <= 4; ++z)
        for (i32 x = 1; x <= 4; ++x)
            if (x == 1 || x == 4 || z == 1 || z == 4) b.put(x, 9, z, rope, 0.08f);
    for (i32 y = 8; y <= 10; y += 2)
        for (i32 z : { 1, 4 })
            for (i32 x : { 1, 4 }) b.erase(x, y, z);

    // Пламя в пять слоёв, сужается кверху: тлеющий край и огонь у
    // пакли, жёлтое в середине, белое ядро на макушке. Его видно
    // издалека и днём: огонёк, а не тёмная шапка.
    auto ring = [&](i32 y, u32 rim, u32 mid) {
        for (i32 z = 1; z <= 4; ++z)
            for (i32 x = 1; x <= 4; ++x) {
                if ((x == 1 || x == 4) && (z == 1 || z == 4)) continue;
                const bool edge = x == 1 || x == 4 || z == 1 || z == 4;
                b.put(x, y, z, edge ? rim : mid);
            }
    };
    ring(11, ember, fire);
    ring(12, fire, gold);
    b.box(2, 13, 1, 3, 13, 4, fire);
    b.box(1, 13, 2, 4, 13, 3, fire);
    b.box(2, 13, 2, 3, 13, 3, gold);
    b.box(2, 14, 2, 3, 14, 3, gold);
    b.put(2, 14, 2, core);
    b.put(3, 14, 3, core);
    b.put(2, 15, 3, core);
    b.put(3, 15, 2, gold);
    return m;
}

/// Факел на стене: тот же факел (torch()), воксель в воксель, в
/// железной скобе.
///
/// Сетка — во всю глубину блока, и стена — её грань z = 0: модель
/// стоит серединой на середине блока, как всякая, и скоба касается
/// стены ровно гранью блока. Повёрнутая на четверть
/// (FloraInstance::yaw), она висит на любой из четырёх стен. Факел
/// поднят на четверть блока — висит, а не стоит у стены на полу, — и
/// отнесён от неё на четыре вокселя: пламя не лижет камень.
constexpr i32 WALL_TORCH_LIFT = 8;   ///< низ древка над полом блока, вокселей
constexpr i32 WALL_TORCH_OFF  = 2;   ///< сдвиг сетки факела от стены, вокселей

VoxelModel wallTorch() {
    const VoxelModel t = torch();
    VoxelModel m = make(t.sx, WALL_TORCH_LIFT + t.sy, (i32)std::lround(1.f / VOXEL), false);
    for (i32 y = 0; y < t.sy; ++y)
        for (i32 z = 0; z < t.sz; ++z)
            for (i32 x = 0; x < t.sx; ++x)
                if (t.solid(x, y, z)) m.set(x, WALL_TORCH_LIFT + y, WALL_TORCH_OFF + z, t.at(x, y, z));

    B b{ m, 0x5C0Bu };
    const u32 iron  = rgb(74, 76, 84);
    const u32 dark  = rgb(48, 49, 55);
    const u32 shine = rgb(122, 124, 134);
    const i32 y0 = WALL_TORCH_LIFT;
    // Древко — x 2..3, z 4..5 (сетка факела сдвинута на два от стены).
    const i32 zs0 = WALL_TORCH_OFF + 2, zs1 = WALL_TORCH_OFF + 3;

    // Плита на стене с двумя заклёпками.
    b.box(1, y0 - 2, 0, 4, y0 + 6, 0, iron, 0.08f);
    b.put(1, y0 + 5, 0, shine);
    b.put(4, y0 - 1, 0, shine);
    // Хомут вокруг древка — у верхней трети, и рука от него к плите.
    for (i32 z = zs0 - 1; z <= zs1 + 1; ++z)
        for (i32 x = 1; x <= 4; ++x) {
            const bool shaft = x >= 2 && x <= 3 && z >= zs0 && z <= zs1;
            if (!shaft) b.put(x, y0 + 5, z, (x + z) % 3 == 0 ? dark : iron);
        }
    b.box(2, y0 + 5, 1, 3, y0 + 5, zs0 - 1, iron, 0.06f);
    // Чашка под торцом древка и подкос от неё вниз к плите: скоба
    // держит факел снизу, а не только обнимает.
    b.box(2, y0 - 1, zs0, 3, y0 - 1, zs1, dark);
    b.box(2, y0 - 1, zs0 - 1, 3, y0 - 1, zs0 - 1, iron);
    b.box(2, y0 - 2, 1, 3, y0 - 2, zs0 - 2, iron);
    return m;
}

// ============================================================
// Оружие: лежит плашмя, длинная ось — X
// ============================================================
constexpr u32 STEEL      = 0xC4CAD2FFu;
constexpr u32 STEEL_EDGE = 0xE6EBF0FFu;
constexpr u32 IRON_DARK  = 0x6E7480FFu;
constexpr u32 GOLDEN     = 0xE0B040FFu;
constexpr u32 LEATHER    = 0x6A4428FFu;
constexpr u32 WOOD_DARK  = 0x6E4A2AFFu;
constexpr u32 WOOD_LIGHT = 0xA8784AFFu;

/// Клинок с гардой и рукоятью: меч — длинный, кинжал — короткий.
VoxelModel blade(i32 bladeLen, u32 guardColor) {
    const i32 sx = 5 + bladeLen + 2;
    VoxelModel m = make(sx, 2, 5, true);
    B b{ m, 0x5A0Du + (u32)bladeLen };
    b.box(0, 0, 1, 0, 1, 3, guardColor, 0.05f);                 // навершие
    for (i32 x = 1; x <= 3; ++x)                                // рукоять в обмотке
        b.box(x, 0, 2, x, 1, 2, x % 2 ? LEATHER : shade(LEATHER, 0.8f));
    b.box(4, 0, 0, 4, 1, 4, guardColor, 0.05f);                 // гарда
    for (i32 x = 5; x < 5 + bladeLen; ++x) {
        b.put(x, 0, 1, STEEL_EDGE, 0.03f);
        b.put(x, 0, 2, shade(STEEL, 0.9f), 0.03f);              // дол
        b.put(x, 0, 3, STEEL_EDGE, 0.03f);
    }
    b.put(5 + bladeLen, 0, 2, STEEL, 0.03f);
    b.put(6 + bladeLen, 0, 2, STEEL_EDGE);                      // остриё
    return m;
}

VoxelModel throwingKnife() {
    VoxelModel m = make(8, 1, 3, true);
    B b{ m, 0x7E1Fu };
    b.box(0, 0, 0, 0, 0, 2, IRON_DARK);                          // кольцо
    b.put(1, 0, 0, IRON_DARK); b.put(1, 0, 2, IRON_DARK);
    b.put(2, 0, 1, LEATHER);
    b.box(3, 0, 1, 6, 0, 1, STEEL, 0.03f);
    b.box(3, 0, 0, 5, 0, 0, STEEL_EDGE);
    b.put(7, 0, 1, STEEL_EDGE);
    return m;
}

VoxelModel axe() {
    VoxelModel m = make(15, 2, 7, true);
    B b{ m, 0xA7Eu };
    for (i32 x = 0; x <= 13; ++x)
        b.box(x, 0, 3, x, 1, 3, x <= 3 ? shade(WOOD_LIGHT, 0.75f) : WOOD_LIGHT, 0.06f);
    b.box(10, 0, 2, 12, 1, 4, IRON_DARK, 0.05f);                // обух
    b.box(9, 0, 1, 14, 0, 1, STEEL, 0.04f);                     // лезвие
    b.box(10, 0, 0, 13, 0, 0, STEEL_EDGE);
    b.erase(9, 0, 1); b.erase(14, 0, 1);
    b.put(9, 0, 2, STEEL); b.put(13, 0, 2, STEEL);
    b.put(11, 0, 5, IRON_DARK); b.put(11, 0, 6, IRON_DARK);     // шип
    return m;
}

VoxelModel spear() {
    VoxelModel m = make(16, 1, 3, true);
    B b{ m, 0x5BEAu };
    for (i32 x = 0; x <= 11; ++x)
        b.put(x, 0, 1, (x == 4 || x == 8) ? WOOD_DARK : WOOD_LIGHT, 0.06f);
    b.box(12, 0, 0, 12, 0, 2, IRON_DARK);
    b.box(13, 0, 0, 14, 0, 2, STEEL, 0.03f);
    b.put(13, 0, 1, shade(STEEL, 0.85f)); b.put(14, 0, 1, shade(STEEL, 0.85f));
    b.put(15, 0, 1, STEEL_EDGE);
    return m;
}

VoxelModel bow() {
    VoxelModel m = make(5, 1, 15, true);
    B b{ m, 0xB0Bu };
    for (i32 z = 0; z < 15; ++z) {
        const i32 x = (i32)std::lround(4.f * std::sin(3.14159265f * (f32)z / 14.f));
        const bool grip = z >= 6 && z <= 8;
        b.put(x, 0, z, grip ? LEATHER : WOOD_LIGHT, 0.06f);
        if (z > 0 && z < 14 && x > 0) b.put(0, 0, z, rgb(224, 220, 206));   // тетива
    }
    b.put(0, 0, 0, WOOD_DARK); b.put(0, 0, 14, WOOD_DARK);
    return m;
}

VoxelModel crossbow() {
    VoxelModel m = make(14, 2, 11, true);
    B b{ m, 0xC205u };
    for (i32 x = 0; x <= 13; ++x) b.box(x, 0, 5, x, 1, 5, WOOD_DARK, 0.06f);
    b.box(0, 0, 4, 2, 1, 6, shade(WOOD_DARK, 0.85f), 0.06f);    // приклад
    for (i32 z = 0; z <= 10; ++z) {
        const i32 off = std::abs(z - 5) >= 4 ? -1 : 0;
        b.put(11 + off, 0, z, IRON_DARK, 0.05f);                // дуга
    }
    for (i32 z = 1; z <= 9; ++z) {                               // тетива
        const i32 x = 10 - (5 - std::abs(z - 5)) * 3 / 5;
        if (z != 5) b.put(x, 1, z, rgb(224, 220, 206));
    }
    b.put(4, 1, 5, IRON_DARK);                                   // спуск
    return m;
}

/// Посох и палочка: древко и камень на конце.
VoxelModel staff(u32 shaft, u32 band, u32 gemCore, u32 gemEdge, i32 len, bool crystal) {
    VoxelModel m = make(len + 4, 3, 3, true);
    B b{ m, 0x57AFu + (u32)len };
    for (i32 x = 0; x < len; ++x)
        b.put(x, 1, 1, (x == 2 || x == len - 3) ? band : shade(shaft, x < 3 ? 0.8f : 1.f), 0.05f);
    if (crystal) {
        // Кристалл — ромб, вытянутый вдоль древка.
        b.put(len, 1, 1, gemEdge);
        b.box(len + 1, 0, 1, len + 2, 2, 1, gemEdge);
        b.box(len + 1, 1, 0, len + 2, 1, 2, gemEdge);
        b.put(len + 1, 1, 1, gemCore); b.put(len + 2, 1, 1, gemCore);
        b.put(len + 3, 1, 1, rgb(240, 252, 255));
    } else {
        // Самоцвет в золотых лапках.
        b.box(len, 0, 0, len, 2, 2, GOLDEN, 0.04f);
        b.erase(len, 1, 1);
        b.box(len + 1, 0, 0, len + 3, 2, 2, gemEdge, 0.06f);
        b.erase(len + 1, 0, 0); b.erase(len + 1, 2, 2);
        b.erase(len + 3, 0, 2); b.erase(len + 3, 2, 0);
        b.box(len + 2, 1, 1, len + 2, 2, 1, gemCore);
    }
    return m;
}

/// Чародейский наруч: кожаная трубка на предплечье с золотой
/// оторочкой по краям, рядом золотых заклёпок и самоцветом, в котором
/// копятся чары. Снаряжение бойца, который бьёт магией, а не
/// украшение (ROADMAP «Переработка сеттинга игры», §3.3).
VoxelModel bracer() {
    VoxelModel m = make(12, 7, 7, false);
    B b{ m, 0xB2ACu };
    const u32 hide = rgb(84, 58, 112), dark = rgb(58, 40, 80);
    const f32 c = 3.5f;
    for (i32 x = 1; x <= 10; ++x)
        for (i32 z = 0; z < 7; ++z)
            for (i32 y = 0; y < 7; ++y) {
                const f32 r = std::hypot((f32)y + 0.5f - c, (f32)z + 0.5f - c);
                // К запястью (малые x) уже: наруч повторяет руку.
                const f32 outer = x <= 3 ? 3.1f : 3.5f;
                if (r >= outer || r < outer - 1.15f) continue;
                const bool edge = x == 1 || x == 10;
                b.put(x, y, z, edge ? GOLDEN : ((x + y) % 5 == 0 ? dark : hide), edge ? 0.03f : 0.07f);
            }
    // Заклёпки вдоль шва и самоцвет посередине сверху.
    for (i32 x = 3; x <= 8; x += 5) b.put(x, 6, 3, GOLDEN);
    b.box(5, 6, 2, 6, 6, 4, GOLDEN);
    b.box(5, 6, 3, 6, 6, 3, rgb(232, 64, 190));
    return m;
}

// ============================================================
// Экипировка: броня стоит, как на манекене; украшения лежат
// ============================================================

/// Материал брони: основной цвет, отделка (край, ремень, заклёпки)
/// и светлая деталь (шов у кожи, ребро пластины у железа).
struct ArmorLook { u32 body; u32 trim; u32 light; bool iron; };
constexpr ArmorLook LEATHER_LOOK = { 0x8A5C34FFu, 0x5E3C22FFu, 0xD6B88CFFu, false };
constexpr ArmorLook IRON_LOOK    = { STEEL,       IRON_DARK,   STEEL_EDGE,  true  };

/// Шлем или шапка: купол на ободе. У железа — наносник и заклёпки
/// по ободу, у кожи — шов по макушке и уши.
VoxelModel helmet(const ArmorLook& a) {
    VoxelModel m = make(12, 10, 12, false);
    B b{ m, 0xE1A0u + a.body };
    b.blob(6.f, 2.5f, 6.f, 6.f, 7.5f, 6.f, [&](i32 x, i32 y, i32 z) {
        if (y <= 3) return a.trim;
        // Шов или ребро гребнем через макушку, спереди назад.
        if (x == 5 || x == 6) return a.light;
        return jit(a.body, x, y, z, 0xE1A0u, 0.04f);
    });
    // Внизу купол полый: смотрят в шлем снизу — видно, что его надевают.
    for (i32 z = 2; z <= 9; ++z)
        for (i32 x = 2; x <= 9; ++x) b.erase(x, 2, z);
    if (a.iron) {
        b.box(5, 0, 11, 6, 3, 11, a.trim);                       // наносник
        for (i32 x = 1; x <= 10; x += 3) b.put(x, 3, 11, a.light); // заклёпки
    } else {
        b.box(0, 0, 4, 0, 3, 7, a.body, 0.04f);                   // уши
        b.box(11, 0, 4, 11, 3, 7, a.body, 0.04f);
    }
    return m;
}

/// Куртка или кираса: торс, плечи шире, вырез у горла.
VoxelModel chestArmor(const ArmorLook& a) {
    VoxelModel m = make(14, 14, 6, false);
    B b{ m, 0xC4E5u + a.body };
    b.box(2, 0, 0, 11, 10, 5, a.body, 0.04f);
    b.box(0, 9, 0, 13, 12, 5, a.body, 0.04f);
    b.box(0, 12, 0, 13, 12, 5, a.trim);                           // кромка плеч
    // Вырез у горла спереди и сверху.
    for (i32 y = 9; y <= 12; ++y)
        for (i32 x = 5; x <= 8; ++x)
            if (y >= 11 || (x >= 6 && x <= 7)) b.erase(x, y, 5);
    b.box(5, 12, 1, 8, 12, 4, a.trim);
    if (a.iron) {
        // Пластины внахлёст: нижний край каждой темнее — так видно
        // ряды, — и светлое ребро посередине груди.
        for (i32 y = 1; y <= 8; y += 3) b.box(2, y, 5, 11, y, 5, a.trim);
        b.box(6, 0, 5, 7, 9, 5, a.light);
    } else {
        // Пояс с пряжкой и шнуровка на груди.
        b.box(2, 2, 0, 11, 3, 5, a.trim);
        b.box(6, 2, 5, 7, 3, 5, GOLDEN);
        for (i32 y = 5; y <= 9; y += 2) b.box(6, y, 5, 7, y, 5, a.light);
    }
    return m;
}

/// Штаны или поножи: пояс и две штанины с просветом.
VoxelModel legArmor(const ArmorLook& a) {
    VoxelModel m = make(12, 14, 6, false);
    B b{ m, 0x1E65u + a.body };
    b.box(1, 10, 0, 10, 13, 5, a.body, 0.04f);
    b.box(1, 0, 0, 4, 10, 5, a.body, 0.04f);
    b.box(7, 0, 0, 10, 10, 5, a.body, 0.04f);
    b.box(1, 13, 0, 10, 13, 5, a.trim);                           // пояс
    if (a.iron) {
        // Наколенники и нижний обод.
        b.box(1, 5, 5, 4, 6, 5, a.light);
        b.box(7, 5, 5, 10, 6, 5, a.light);
        b.box(1, 0, 0, 4, 0, 5, a.trim);
        b.box(7, 0, 0, 10, 0, 5, a.trim);
    } else {
        // Шов по внешней стороне штанин и пряжка.
        b.box(1, 1, 2, 1, 12, 3, a.light);
        b.box(10, 1, 2, 10, 12, 3, a.light);
        b.box(5, 13, 5, 6, 13, 5, GOLDEN);
    }
    return m;
}

/// Пара сапог: голенище и стопа носком вперёд, подошва темнее.
VoxelModel boots(const ArmorLook& a) {
    VoxelModel m = make(13, 7, 10, false);
    B b{ m, 0xB007u + a.body };
    for (i32 x0 : { 0, 8 }) {
        b.box(x0, 1, 0, x0 + 4, 6, 4, a.body, 0.04f);
        b.box(x0, 1, 5, x0 + 4, 2, 9, a.body, 0.04f);
        b.box(x0, 0, 0, x0 + 4, 0, 9, a.trim);                    // подошва
        b.box(x0, 6, 0, x0 + 4, 6, 4, a.iron ? a.light : a.trim); // отворот
        if (a.iron) b.box(x0, 1, 9, x0 + 4, 2, 9, a.light);       // оковка носка
        else        b.box(x0 + 2, 3, 5, x0 + 2, 3, 5, a.light);   // завязка
    }
    return m;
}

/// Кольцо: золотой ободок и рубин с бликом.
VoxelModel ring() {
    VoxelModel m = make(10, 3, 10, true);
    B b{ m, 0x9196u };
    for (i32 z = 0; z < 10; ++z)
        for (i32 x = 0; x < 10; ++x) {
            const f32 dx = (f32)x + 0.5f - 5.f, dz = (f32)z + 0.5f - 5.f;
            const f32 r = std::sqrt(dx * dx + dz * dz);
            if (r < 3.f || r >= 4.9f) continue;
            b.put(x, 0, z, shade(GOLDEN, 0.86f));
            b.put(x, 1, z, r > 4.f ? GOLDEN : rgb(250, 212, 96));
        }
    b.box(4, 1, 0, 5, 2, 1, rgb(206, 30, 52));                    // рубин
    b.put(4, 2, 0, rgb(255, 150, 160));
    return m;
}

/// Костяной оберег на шнурке.
VoxelModel amulet() {
    VoxelModel m = make(12, 2, 14, true);
    B b{ m, 0xA11Eu };
    const u32 cord = rgb(120, 84, 52), boneC = rgb(232, 222, 196);
    // Шнурок — дуга сверху, концы сходятся к подвеске.
    for (i32 z = 0; z < 9; ++z)
        for (i32 x = 0; x < 12; ++x) {
            const f32 dx = ((f32)x + 0.5f - 6.f) / 5.5f, dz = ((f32)z + 0.5f - 7.f) / 7.f;
            const f32 r = std::sqrt(dx * dx + dz * dz);
            if (r >= 0.84f && r < 1.f) b.put(x, 0, z, cord, 0.05f);
        }
    // Подвеска: клык, заострённый книзу, с вырезанным знаком.
    b.box(4, 0, 8, 7, 1, 10, boneC, 0.04f);
    b.box(5, 0, 11, 6, 1, 12, boneC, 0.04f);
    b.put(5, 0, 13, boneC);
    b.box(5, 1, 9, 6, 1, 9, rgb(96, 60, 150));
    b.put(5, 1, 10, rgb(96, 60, 150));
    return m;
}

/// Колокольчик Полого Владыки (ROADMAP 3.2.10): тёмное железо на цепи,
/// по боку — трещина, внутри — язычок. Лежит плашмя, как амулет.
VoxelModel hollowBell() {
    VoxelModel m = make(12, 4, 16, true);
    B b{ m, 0xBE11u };
    const u32 chain = rgb(92, 94, 104), iron = rgb(70, 72, 82), rim = rgb(110, 112, 122);
    // Цепь — дуга из звеньев через одно.
    for (i32 z = 0; z < 9; ++z)
        for (i32 x = 0; x < 12; ++x) {
            const f32 dx = ((f32)x + 0.5f - 6.f) / 5.5f, dz = ((f32)z + 0.5f - 7.f) / 7.f;
            const f32 r = std::sqrt(dx * dx + dz * dz);
            if (r >= 0.84f && r < 1.f && (x + z) % 2 == 0) b.put(x, 0, z, chain, 0.04f);
        }
    // Колокол: расширяется книзу (к +Z), кромка светлее.
    for (i32 z = 8; z < 15; ++z) {
        const i32 half = 1 + (z - 8) / 2;
        b.box(6 - half, 0, z, 5 + half, 2, z, iron, 0.04f);
    }
    b.box(2, 0, 15, 9, 2, 15, rim, 0.03f);
    // Трещина — тёмная черта сбоку, язычок — в проёме.
    b.put(7, 2, 10, rgb(30, 28, 30));
    b.put(7, 2, 11, rgb(30, 28, 30));
    b.put(8, 2, 12, rgb(30, 28, 30));
    b.box(5, 3, 13, 6, 3, 14, rgb(150, 120, 60));
    return m;
}

/// Фонарь смотрителя (ROADMAP 3.2.11): кованая клетка на четырёх
/// стойках, внутри — тёплое стекло, сверху — колпак и кольцо, за
/// которое его вешают на пояс. Старое железо — пятнами ржавчины.
VoxelModel keeperLantern() {
    VoxelModel m = make(8, 13, 8, false);
    B b{ m, 0x1A47u };
    const u32 iron = rgb(64, 62, 66), rust = rgb(112, 76, 54);
    const u32 glass = rgb(255, 196, 104), core = rgb(255, 232, 170);
    b.box(1, 0, 1, 6, 1, 6, iron, 0.04f);                        // поддон
    b.box(2, 2, 2, 5, 8, 5, glass, 0.03f);                       // стекло
    b.box(3, 4, 3, 4, 6, 4, core);                                // огонь
    for (i32 x : { 1, 6 })
        for (i32 z : { 1, 6 }) b.box(x, 2, z, x, 9, z, iron, 0.04f);  // стойки
    b.box(1, 9, 1, 6, 9, 6, iron, 0.04f);                        // колпак
    b.box(2, 10, 2, 5, 10, 5, iron, 0.04f);
    b.put(1, 5, 6, rust); b.put(6, 7, 1, rust); b.put(3, 9, 6, rust);
    b.box(3, 11, 3, 4, 12, 4, iron);                              // кольцо
    b.erase(3, 11, 3); b.erase(4, 11, 4);
    return m;
}

/// Нож пропавшего охотника (ROADMAP 3.2.11): рукоять из рога в
/// кожаной обмотке, клинок с выщербиной у острия — им много резали.
VoxelModel hunterKnife() {
    VoxelModel m = make(12, 2, 5, true);
    B b{ m, 0x4E1Fu };
    const u32 horn = rgb(196, 178, 140), wrap = rgb(92, 60, 36);
    b.box(0, 0, 1, 0, 1, 3, shade(horn, 0.8f), 0.05f);           // торец рога
    for (i32 x = 1; x <= 3; ++x)
        b.box(x, 0, 2, x, 1, 2, x == 2 ? wrap : horn, 0.05f);    // рукоять
    b.box(4, 0, 1, 4, 1, 3, IRON_DARK, 0.04f);                   // упор
    for (i32 x = 5; x <= 9; ++x) {
        b.put(x, 0, 2, shade(STEEL, 0.88f), 0.04f);
        b.put(x, 0, 3, STEEL_EDGE, 0.03f);                        // лезвие
        if (x < 8) b.put(x, 0, 1, shade(STEEL, 0.78f), 0.03f);    // обух
    }
    b.erase(8, 0, 3);                                              // выщербина
    b.put(10, 0, 2, STEEL_EDGE);                                  // остриё
    return m;
}

// ============================================================
// Инструменты: рукоять вдоль X, рабочая часть на конце
// ============================================================

/// Материал рабочей части: основной цвет и цвет режущей кромки.
struct Head { u32 body; u32 edge; };
constexpr Head FLINT_HEAD = { 0x4A464EFFu, 0x8C8894FFu };
constexpr Head STONE_HEAD = { 0x8E9098FFu, 0xB4B6BEFFu };
constexpr Head IRON_HEAD  = { IRON_DARK,   STEEL_EDGE  };

/// Рукоять: палка во всю длину и обмотка у рабочей части — лыко у
/// кремня и камня, кожа у железа.
void handle(B& b, i32 len, i32 z, u32 wrap) {
    for (i32 x = 0; x < len; ++x)
        b.box(x, 0, z, x, 1, z, x <= 2 ? shade(WOOD_LIGHT, 0.78f) : WOOD_LIGHT, 0.06f);
    b.box(len - 3, 0, z, len - 2, 1, z, wrap, 0.05f);
}

/// Кирка: поперечина с двумя клювами, чуть загнутыми назад.
VoxelModel pickaxe(const Head& h, u32 wrap) {
    VoxelModel m = make(14, 2, 11, true);
    B b{ m, 0x91C0u + h.body };
    handle(b, 12, 5, wrap);
    b.box(11, 0, 1, 12, 1, 9, h.body, 0.05f);
    b.box(10, 0, 0, 10, 0, 0, h.edge);           // загнутые острия
    b.box(10, 0, 10, 10, 0, 10, h.edge);
    b.put(11, 0, 0, h.edge); b.put(11, 0, 10, h.edge);
    b.box(13, 0, 4, 13, 1, 6, h.body, 0.05f);    // обух над рукоятью
    return m;
}

/// Топор: лезвие на одну сторону. Кремнёвый — топорик, короче.
VoxelModel hatchet(const Head& h, u32 wrap, i32 len) {
    VoxelModel m = make(len + 2, 2, 7, true);
    B b{ m, 0xA7C0u + h.body + (u32)len };
    handle(b, len, 2, wrap);
    b.box(len - 3, 0, 1, len, 1, 3, h.body, 0.05f);   // проух
    b.box(len - 4, 0, 4, len + 1, 0, 5, h.body, 0.05f);
    b.box(len - 4, 0, 6, len + 1, 0, 6, h.edge);      // кромка
    return m;
}

/// Лопата: плоский штык на конце черенка.
VoxelModel shovel(u32 blade, u32 edge, u32 wrap) {
    VoxelModel m = make(16, 2, 7, true);
    B b{ m, 0x5B0Cu + blade };
    handle(b, 10, 3, wrap);
    b.box(0, 0, 2, 0, 1, 4, shade(WOOD_LIGHT, 0.7f));   // рукоятка-перекладина
    b.box(10, 0, 1, 14, 0, 5, blade, 0.05f);
    b.box(15, 0, 2, 15, 0, 4, edge);
    b.box(10, 1, 3, 11, 1, 3, blade, 0.05f);            // тулья
    return m;
}

VoxelModel stick() {
    VoxelModel m = make(14, 2, 3, true);
    B b{ m, 0x571Cu };
    for (i32 x = 0; x < 13; ++x)
        b.box(x, 0, 1, x, 1, 1, (x % 4 == 0) ? shade(WOOD_LIGHT, 0.8f) : WOOD_LIGHT, 0.08f);
    b.put(8, 0, 0, shade(WOOD_LIGHT, 0.85f));           // сучок
    b.put(9, 0, 0, shade(WOOD_LIGHT, 0.85f));
    return m;
}

/// Листья: горсть сорванных листьев, а не блок кроны. Блок листвы —
/// часть дерева, в руки он не идёт (решение автора, 3 октября 2026);
/// значок — россыпь: пять листьев внахлёст, с жилкой посередине и
/// черешком, один уже желтеет.
VoxelModel leafPile() {
    VoxelModel m = make(16, 3, 14, true);
    B b{ m, 0x1EAFu };
    struct Leaf { f32 cx, cz, angle, len, wid; i32 y; u32 color; };
    const Leaf leaves[] = {
        {  4.2f,  4.0f, -0.5f, 3.4f, 1.7f, 0, rgb(170, 168, 62) },   // желтеющий
        { 11.6f,  3.8f,  1.2f, 3.6f, 1.8f, 0, rgb( 84, 143, 60) },
        {  6.4f,  7.4f,  0.4f, 5.0f, 2.3f, 1, rgb( 96, 156, 64) },
        { 11.0f,  9.0f, -1.0f, 4.4f, 2.1f, 2, rgb(116, 172, 72) },
        {  4.8f, 10.8f,  2.4f, 3.8f, 1.9f, 2, rgb( 72, 126, 52) },
    };
    for (const Leaf& l : leaves) {
        const f32 ca = std::cos(l.angle), sa = std::sin(l.angle);
        for (i32 z = 0; z < m.sz; ++z)
            for (i32 x = 0; x < m.sx; ++x) {
                const f32 px = (f32)x + 0.5f - l.cx, pz = (f32)z + 0.5f - l.cz;
                const f32 u = px * ca + pz * sa;      // вдоль листа
                const f32 v = -px * sa + pz * ca;     // поперёк
                const f32 t = u / l.len;
                const f32 half = l.wid * (1.f - t * t);
                // Лист — линза с острым кончиком, тёмная кромка отделяет
                // его от соседа внахлёст; за основанием — черешок.
                if (std::fabs(t) <= 1.f && std::fabs(v) <= half) {
                    u32 c = l.color;
                    if (std::fabs(v) < 0.5f && t < 0.85f) c = shade(l.color, 1.18f);   // жилка
                    else if (std::fabs(v) > half - 0.75f)  c = shade(l.color, 0.70f);   // кромка
                    b.put(x, l.y, z, c, 0.06f);
                } else if (u < -l.len && u > -l.len - 1.8f && std::fabs(v) < 0.5f) {
                    b.put(x, l.y, z, rgb(110, 92, 48), 0.05f);
                }
            }
    }
    return m;
}

/// Кремень: тёмный скол с острой светлой кромкой.
VoxelModel flint() {
    VoxelModel m = make(8, 4, 7, false);
    B b{ m, 0xF117u };
    b.blob(4.f, 1.2f, 3.5f, 3.9f, 2.6f, 3.3f, [&](i32 x, i32 y, i32 z) {
        const bool edge = x >= 6 || (y >= 2 && z <= 1);
        return jit(edge ? FLINT_HEAD.edge : FLINT_HEAD.body, x, y, z, b.seed, 0.08f);
    });
    return m;
}

// ============================================================
// Руны: каменная плитка с горящим знаком
// ============================================================
VoxelModel rune(u32 glow, bool ice) {
    VoxelModel m = make(8, 2, 10, true);
    // Плитку держат прямо, как табличку, а не ромбом: знак на ней
    // должен читаться.
    m.iconYaw = 0.3f;
    m.iconPitch = 1.05f;
    B b{ m, ice ? 0x1CEu : 0xF1AEu };
    b.box(0, 0, 0, 7, 0, 9, rgb(112, 114, 124), 0.10f);
    b.erase(0, 0, 0); b.erase(7, 0, 0); b.erase(0, 0, 9); b.erase(7, 0, 9);
    // Знак 6×8 поверх плитки: '#' — горит.
    static const char* ICE_GLYPH[8] = {
        "..#...", ".###..", "#.#.#.", "..#...", "..#...", "#.#.#.", ".###..", "..#...",
    };
    static const char* FIRE_GLYPH[8] = {
        "..#...", "..##..", ".###..", ".##.#.", "#.####", "######", ".####.", "..##..",
    };
    const char* const* g = ice ? ICE_GLYPH : FIRE_GLYPH;
    for (i32 row = 0; row < 8; ++row)
        for (i32 col = 0; col < 6; ++col)
            if (g[row][col] == '#')
                b.put(1 + col, 1, 1 + row, row % 3 == 0 ? shade(glow, 1.15f) : glow);
    return m;
}

// ============================================================
// Книги
// ============================================================
//
// Книга рецептов — закрытая, плашмя: переплёт кожи, обрез страниц с
// трёх сторон, на крышке — медные уголки и знак ремесла (молоток над
// наковальней), чтобы её узнавали в сумке среди прочего.
VoxelModel recipeBook() {
    VoxelModel m = make(10, 4, 12, true);
    m.iconYaw = 0.35f;
    m.iconPitch = 1.0f;
    B b{ m, 0xB00Cu };
    const u32 leather = rgb(112, 64, 38), spine = rgb(84, 46, 28);
    const u32 paper = rgb(232, 222, 196), brass = rgb(196, 150, 70);
    // Переплёт: нижняя и верхняя крышки, корешок слева.
    b.box(0, 0, 0, 9, 0, 11, leather, 0.06f);
    b.box(0, 3, 0, 9, 3, 11, leather, 0.06f);
    b.box(0, 1, 0, 0, 2, 11, spine, 0.05f);
    // Страницы — между крышками, обрезом наружу с трёх сторон.
    b.box(1, 1, 1, 9, 2, 10, paper, 0.03f);
    for (i32 z = 1; z <= 10; z += 2) b.put(9, 1, z, shade(paper, 0.88f));
    // Уголки крышки.
    for (const i32 x : { 8, 9 }) { b.put(x, 3, 0, brass); b.put(x, 3, 11, brass); }
    b.put(9, 3, 1, brass); b.put(9, 3, 10, brass);
    // Знак: молоток над наковальней.
    static const char* MARK[7] = {
        ".###.", "..#..", "..#..", ".....", "#####", ".###.", "##.##",
    };
    for (i32 row = 0; row < 7; ++row)
        for (i32 col = 0; col < 5; ++col)
            if (MARK[row][col] == '#') b.put(3 + col, 3, 2 + row, brass);
    return m;
}

// ============================================================
// Метательное
// ============================================================
/// Железный дротик: короткое древко, свинцовый груз за наконечником,
/// оперение крестом. Тяжёлый метательный дротик — средневековое оружие
/// пехоты; летит остриём вперёд (ROADMAP «Переработка сеттинга игры»,
/// §3.2).
VoxelModel ironDart() {
    VoxelModel m = make(14, 3, 3, true);
    B b{ m, 0x5B1Eu };
    const u32 vane = rgb(220, 206, 182), band = rgb(176, 52, 44);
    // Оперение — крестом, с полосой.
    for (i32 x = 0; x <= 2; ++x) {
        const u32 c = x == 1 ? band : vane;
        b.box(x, 1, 0, x, 1, 2, c);
        b.box(x, 0, 1, x, 2, 1, c);
    }
    b.box(2, 1, 1, 8, 1, 1, WOOD_LIGHT, 0.06f);                    // древко
    b.box(9, 0, 0, 10, 2, 2, IRON_DARK, 0.05f);                    // груз
    b.box(11, 1, 1, 12, 1, 1, STEEL, 0.03f);                       // наконечник
    b.put(11, 0, 1, STEEL); b.put(11, 2, 1, STEEL);
    b.put(11, 1, 0, STEEL); b.put(11, 1, 2, STEEL);
    b.put(13, 1, 1, STEEL_EDGE);                                   // остриё
    return m;
}

/// Руна-вихрь печати: три загнутых луча от середины и кольцо вокруг.
/// `R` — радиус диска в вокселях, (cx, cz) — его середина.
bool gustRune(f32 x, f32 z, f32 cx, f32 cz, f32 R) {
    const f32 dx = x - cx, dz = z - cz;
    const f32 r = std::hypot(dx, dz);
    if (std::fabs(r - R * 0.78f) < 0.55f) return true;                // кольцо
    if (r < R * 0.12f || r > R * 0.66f) return false;
    // Луч закручивается: угол растёт с удалением от середины.
    const f32 a = std::atan2(dz, dx) - r / R * 2.4f;
    const f32 sector = 2.0943951f;                                  // треть оборота
    f32 k = std::fmod(a, sector);
    if (k < 0.f) k += sector;
    return std::fabs(k - sector * 0.5f) * r < 0.75f;
}

constexpr u32 SEAL_STONE = 0x86868CFFu;
constexpr u32 SEAL_EDGE  = 0x626268FFu;
constexpr u32 SEAL_RUNE  = 0xAAF0DCFFu;   ///< руна ветра светлая, с зеленцой

/// Печать вихря в руке и в сумке: каменный диск с вырезанной руной.
VoxelModel gustSeal() {
    VoxelModel m = make(11, 2, 11, false);
    B b{ m, 0x7A3Bu };
    for (i32 z = 0; z < 11; ++z)
        for (i32 x = 0; x < 11; ++x) {
            const f32 fx = (f32)x + 0.5f, fz = (f32)z + 0.5f;
            const f32 r = std::hypot(fx - 5.5f, fz - 5.5f);
            if (r >= 5.5f) continue;
            b.put(x, 0, z, SEAL_EDGE, 0.05f);
            b.put(x, 1, z, gustRune(fx, fz, 5.5f, 5.5f, 5.5f) ? SEAL_RUNE
                           : (r > 4.7f ? SEAL_EDGE : SEAL_STONE), 0.05f);
        }
    return m;
}

// ============================================================
// Зелья: склянка с жидкостью своего цвета
// ============================================================
constexpr u32 GLASS = 0xCFE6EEFFu;
constexpr u32 CORK  = 0x9A6A3AFFu;

VoxelModel potion(u32 liquid, bool large) {
    const i32 n = large ? 9 : 7;
    const i32 h = large ? 13 : 10;
    VoxelModel m = make(n, h, n, false);
    B b{ m, liquid ^ (large ? 0x1A2Bu : 0x5A1Bu) };
    const f32 c = (f32)n * 0.5f;
    const f32 r = large ? 4.3f : 3.3f;
    const f32 cy = r - 0.3f;
    b.blob(c, cy, c, r, r, r, [&](i32 x, i32 y, i32 z) {
        // Блик стекла слева сверху, верхний слой — стекло над жидкостью.
        if ((f32)y > cy + r * 0.55f) return GLASS;
        if ((f32)x < c - r * 0.45f && (f32)y > cy) return mix(liquid, 0xFFFFFFFFu, 0.45f);
        return jit(liquid, x, y, z, b.seed, 0.06f);
    });
    const i32 neckY = (i32)(cy + r);
    const i32 mid = n / 2;
    b.box(mid - 1, neckY, mid - 1, mid + 1, neckY + 1, mid + 1, GLASS, 0.03f);
    if (large) b.box(mid - 2, neckY + 2, mid - 2, mid + 2, neckY + 2, mid + 2, GLASS, 0.03f);
    const i32 corkY = neckY + (large ? 3 : 2);
    b.box(mid - 1, corkY, mid - 1, mid + 1, std::min(h - 1, corkY + 1), mid + 1, CORK, 0.08f);
    return m;
}

/// Эликсир: высокая узкая склянка с золотым пояском и сургучом.
VoxelModel elixir(u32 liquid) {
    VoxelModel m = make(7, 12, 7, false);
    B b{ m, liquid ^ 0xE11Eu };
    for (i32 y = 0; y <= 6; ++y)
        for (i32 z = 0; z < 7; ++z)
            for (i32 x = 0; x < 7; ++x) {
                const f32 dx = (f32)x + 0.5f - 3.5f, dz = (f32)z + 0.5f - 3.5f;
                if (dx * dx + dz * dz > 2.7f * 2.7f) continue;
                u32 col = y == 2 ? GOLDEN : jit(liquid, x, y, z, b.seed, 0.06f);
                if (y != 2 && dx < -1.2f && y >= 3) col = mix(liquid, 0xFFFFFFFFu, 0.4f);
                b.put(x, y, z, col);
            }
    b.box(2, 7, 2, 4, 7, 4, GLASS);
    b.box(3, 8, 3, 3, 9, 3, GLASS);
    b.box(2, 10, 2, 4, 10, 4, rgb(150, 30, 40));
    b.put(3, 11, 3, rgb(180, 40, 50));
    return m;
}

// ============================================================
// Еда
// ============================================================
VoxelModel bread() {
    VoxelModel m = make(12, 6, 7, false);
    m.iconYaw = -0.55f;
    B b{ m, 0xB2EAu };
    b.blob(6.f, 0.5f, 3.5f, 6.1f, 5.6f, 3.6f, [&](i32 x, i32 y, i32 z) {
        const bool cut = y >= 4 && (x == 3 || x == 6 || x == 9);
        if (cut) return rgb(234, 210, 160);
        return jit(y >= 3 ? rgb(184, 116, 46) : rgb(217, 162, 90), x, y, z, b.seed, 0.07f);
    });
    return m;
}

VoxelModel meat(bool cooked) {
    VoxelModel m = make(11, 3, 8, false);
    m.iconYaw = -0.55f;
    m.iconPitch = 0.75f;
    B b{ m, cooked ? 0xC00Cu : 0x5A3Eu };
    const u32 flesh = cooked ? rgb(138, 74, 38) : rgb(200, 72, 78);
    const u32 fat   = cooked ? rgb(200, 144, 72) : rgb(240, 224, 200);
    for (i32 y = 0; y < 3; ++y)
        for (i32 z = 0; z < 8; ++z)
            for (i32 x = 0; x < 11; ++x) {
                const f32 dx = ((f32)x + 0.5f - 5.f) / 5.f;
                const f32 dz = ((f32)z + 0.5f - 4.f) / 3.8f;
                const f32 d = dx * dx + dz * dz;
                const f32 lim = y == 2 ? 0.7f : 1.f;
                if (d > lim) continue;
                u32 col = d > lim * 0.72f ? fat : flesh;
                if (cooked && y == 2 && (x + z) % 4 == 0) col = rgb(74, 36, 16);   // решётка
                if (!cooked && d <= lim * 0.72f && rnd(x, y, z, b.seed) < 0.15f)
                    col = rgb(232, 150, 150);                                    // мраморность
                b.put(x, y, z, col, 0.05f);
            }
    b.box(9, 0, 3, 10, 1, 4, rgb(236, 230, 214));               // косточка
    return m;
}

VoxelModel apple() {
    VoxelModel m = make(9, 10, 9, false);
    B b{ m, 0xA991u };
    b.blob(4.5f, 4.f, 4.5f, 4.4f, 4.f, 4.4f, [&](i32 x, i32 y, i32 z) {
        u32 c = rgb(200, 36, 44);
        if (x <= 2 && y >= 5) c = rgb(236, 90, 84);             // блик
        if (y <= 1) c = shade(c, 0.8f);
        return jit(c, x, y, z, b.seed, 0.06f);
    });
    b.erase(4, 7, 4);                                           // ямка у черенка
    b.box(4, 7, 4, 4, 9, 4, rgb(96, 62, 30));
    b.box(5, 8, 4, 6, 8, 4, rgb(72, 160, 60));
    b.put(6, 9, 4, rgb(96, 186, 72));
    return m;
}

// ============================================================
// Материалы и деньги
// ============================================================
VoxelModel ingot(u32 metal) {
    VoxelModel m = make(10, 3, 5, false);
    B b{ m, metal ^ 0x16u };
    b.box(0, 0, 0, 9, 0, 4, shade(metal, 0.82f), 0.04f);
    b.box(1, 1, 0, 8, 1, 4, shade(metal, 0.92f), 0.04f);
    b.box(1, 2, 1, 8, 2, 3, shade(metal, 1.08f), 0.03f);
    return m;
}

/// Сердце глубин: камень, рассечённый светящимися жилами. Тот же
/// язык, что у кожи каменного стража: свет изнутри трещин.
VoxelModel deepHeart() {
    VoxelModel m = make(9, 10, 8, false);
    B b{ m, 0xDEE9u };
    const u32 stone = rgb(70, 68, 84), glow = rgb(170, 110, 255);
    b.blob(4.5f, 5.2f, 4.f, 4.3f, 4.6f, 3.8f, [&](i32 x, i32 y, i32 z) {
        // Сердце, а не шар: две доли сверху, остриё снизу.
        const bool seam = (x + y * 2 + z) % 7 == 0 || (x * 3 + y + z * 2) % 11 == 0;
        u32 c = seam ? glow : jit(stone, x, y, z, b.seed, 0.10f);
        if (!seam && y >= 7 && x <= 2) c = shade(stone, 1.25f);   // блик
        return c;
    });
    b.erase(4, 9, 3); b.erase(4, 9, 4); b.erase(4, 8, 4);          // ложбинка между долями
    for (i32 z = 0; z < 8; ++z) { b.erase(0, 0, z); b.erase(8, 0, z); b.erase(0, 1, z); b.erase(8, 1, z); }
    return m;
}

VoxelModel leatherHide() {
    VoxelModel m = make(12, 1, 10, true);
    B b{ m, 0x1EA7u };
    for (i32 z = 0; z < 10; ++z)
        for (i32 x = 0; x < 12; ++x) {
            const f32 dx = ((f32)x + 0.5f - 6.f) / 6.f;
            const f32 dz = ((f32)z + 0.5f - 5.f) / 5.f;
            const f32 d = dx * dx + dz * dz;
            if (d > 1.f + (rnd(x, 0, z, b.seed) - 0.5f) * 0.35f) continue;
            b.put(x, 0, z, d > 0.7f ? rgb(112, 70, 38) : rgb(150, 98, 56), 0.10f);
        }
    return m;
}

VoxelModel bone() {
    VoxelModel m = make(12, 2, 4, true);
    B b{ m, 0xB04Eu };
    const u32 ivory = rgb(232, 224, 200);
    b.box(2, 0, 1, 9, 1, 2, ivory, 0.05f);
    for (i32 x : { 0, 10 }) {
        b.box(x, 0, 0, x + 1, 1, 1, ivory, 0.06f);
        b.box(x, 0, 2, x + 1, 1, 3, ivory, 0.06f);
    }
    return m;
}

VoxelModel cloth() {
    VoxelModel m = make(10, 3, 8, false);
    B b{ m, 0xC107u };
    const u32 base = rgb(224, 210, 176), stripe = rgb(176, 48, 42);
    for (i32 y = 0; y < 3; ++y) {
        const i32 x0 = y == 2 ? 1 : 0, x1 = y == 0 ? 9 : 8;
        for (i32 z = 0; z < 8; ++z)
            for (i32 x = x0; x <= x1; ++x)
                b.put(x, y, z, (z == 2 || z == 5) ? stripe : base, 0.04f);
    }
    return m;
}

// ============================================================
// Собранное (ROADMAP 3.4.14)
// ============================================================

/// Волокно: пучок длинных стеблей, перехваченный посередине.
VoxelModel fiberBundle() {
    VoxelModel m = make(14, 3, 6, true);
    B b{ m, 0xF1B3u };
    const u32 green = rgb(132, 158, 82), pale = rgb(176, 184, 112), tie = rgb(110, 92, 58);
    for (i32 z = 1; z < 5; ++z)
        for (i32 x = 0; x < 14; ++x) {
            // Стебли расходятся к концам: посередине пучок туже.
            const bool end = x < 2 || x > 11;
            if (end && (x + z) % 2 == 0) continue;
            b.put(x, 0, z, (x + z) % 3 == 0 ? pale : green, 0.07f);
            if (z > 1 && z < 4 && x > 2 && x < 11) b.put(x, 1, z, green, 0.07f);
        }
    b.box(6, 0, 0, 7, 2, 5, tie, 0.05f);
    return m;
}

/// Бечёвка: моток, свитый из волокна, с хвостиком.
VoxelModel twineCoil() {
    VoxelModel m = make(9, 4, 9, false);
    B b{ m, 0x7A1Eu };
    const u32 rope = rgb(184, 152, 98), dark = rgb(146, 116, 70);
    for (i32 y = 0; y < 3; ++y)
        for (i32 z = 0; z < 9; ++z)
            for (i32 x = 0; x < 9; ++x) {
                const f32 dx = (f32)x + 0.5f - 4.5f, dz = (f32)z + 0.5f - 4.5f;
                const f32 r = std::sqrt(dx * dx + dz * dz);
                if (r > 4.4f || r < 1.6f) continue;
                // Витки — косыми полосами.
                b.put(x, y, z, ((i32)(r * 1.6f) + y) % 2 ? dark : rope, 0.05f);
            }
    b.box(7, 3, 4, 8, 3, 4, rope, 0.05f);
    return m;
}

/// Сорванный цветок: стебель с листком и головка своего цвета.
VoxelModel flowerItemModel(u32 petal) {
    VoxelModel m = make(7, 12, 7, false);
    B b{ m, petal ^ 0xF10Bu };
    const u32 stem = rgb(80, 146, 60);
    b.box(3, 0, 3, 3, 7, 3, stem, 0.05f);
    b.box(4, 3, 3, 5, 3, 3, stem, 0.05f);                // листок
    b.put(5, 4, 3, stem, 0.05f);
    b.blob(3.5f, 9.5f, 3.5f, 3.2f, 1.6f, 3.2f, [&](i32 x, i32 y, i32 z) {
        const bool heart = x == 3 && z == 3 && y >= 9;
        return heart ? rgb(232, 196, 64) : jit(petal, x, y, z, b.seed, 0.07f);
    });
    return m;
}

/// Горсть ягод: кучка круглых ягод с парой листков.
VoxelModel berryHandful(u32 berry) {
    VoxelModel m = make(10, 5, 10, false);
    B b{ m, berry ^ 0xBE77u };
    const f32 spots[6][3] = { { 3.f, 1.5f, 3.f }, { 6.5f, 1.5f, 3.5f }, { 4.5f, 1.5f, 6.5f },
                              { 7.f, 1.5f, 7.f }, { 2.5f, 1.5f, 6.5f }, { 5.f, 3.5f, 4.8f } };
    for (const auto& sp : spots)
        b.blob(sp[0], sp[1], sp[2], 1.6f, 1.6f, 1.6f, [&](i32 x, i32 y, i32 z) {
            // Блик сверху — ягода круглая и сочная.
            if ((f32)y > sp[1] + 0.4f && (f32)x < sp[0]) return mix(berry, 0xFFFFFFFFu, 0.35f);
            return jit(berry, x, y, z, b.seed, 0.06f);
        });
    b.box(8, 0, 1, 9, 0, 2, rgb(70, 130, 56), 0.05f);
    b.box(0, 0, 8, 1, 0, 9, rgb(70, 130, 56), 0.05f);
    return m;
}

/// Повязка: скатка светлой ткани, перевязанная бечёвкой.
VoxelModel bandageRoll() {
    VoxelModel m = make(10, 6, 7, false);
    B b{ m, 0xBA4Du };
    const u32 linen = rgb(232, 226, 206), edge = rgb(206, 198, 176), cord = rgb(176, 142, 90);
    for (i32 x = 1; x < 9; ++x)
        for (i32 y = 0; y < 6; ++y)
            for (i32 z = 0; z < 7; ++z) {
                const f32 dy = (f32)y + 0.5f - 3.f, dz = (f32)z + 0.5f - 3.5f;
                if (dy * dy + dz * dz > 8.f) continue;
                b.put(x, y, z, (x == 1 || x == 8) ? edge : linen, 0.04f);
            }
    b.box(4, 0, 0, 5, 5, 0, cord, 0.04f);
    b.box(4, 5, 0, 5, 5, 6, cord, 0.04f);
    return m;
}

VoxelModel coins() {
    // Стопка монет и одна монета рядом: одна кучка читалась слитком.
    VoxelModel m = make(13, 5, 9, false);
    m.iconPitch = 0.62f;
    B b{ m, 0xC014u };
    auto coin = [&](f32 cx, f32 cz, i32 y, f32 rad, bool face) {
        for (i32 z = 0; z < 9; ++z)
            for (i32 x = 0; x < 13; ++x) {
                const f32 dx = (f32)x + 0.5f - cx, dz = (f32)z + 0.5f - cz;
                const f32 r = std::sqrt(dx * dx + dz * dz);
                if (r > rad) continue;
                // Ребро у каждой монеты стопки — через одну темнее:
                // так видно, что монет несколько.
                u32 c = r > rad - 0.9f ? (y % 2 ? rgb(176, 128, 34) : rgb(206, 156, 44))
                                       : rgb(240, 196, 70);
                if (face && r < 1.2f) c = rgb(255, 234, 150);
                b.put(x, y, z, c, 0.04f);
            }
    };
    for (i32 y = 0; y < 5; ++y) coin(4.5f, 4.5f, y, 3.4f, y == 4);
    coin(10.3f, 5.f, 0, 2.6f, true);
    return m;
}

// ============================================================
// Станки ремесла
// ============================================================
//
// Ставятся блоком и в мире рисуются этой же моделью (как факел):
// шириной почти в блок, чётной — серединой на середину блока, гранями
// на сетку в 1/32. Что стоит в мире, то и на значке в сумке.
//
// Шума по вокселю (jit) на крупных гранях нет: в мире станок рисуется
// этим же мешем, а каждый воксель своего оттенка — отдельный квад.
// С шумом верстак выходил в четыре тысячи квадов; фактуру дают полосы
// досок и борозды коры — они с соседями сливаются.

/// Ножки и столешница стола: общее у верстака и алхимического стола.
void tableFrame(B& b, i32 top, u32 wood, u32 dark) {
    // Столешница из досок: стыки — тёмными полосами поперёк.
    for (i32 z = 0; z < 28; ++z)
        for (i32 x = 0; x < 28; ++x)
            for (i32 y = top; y < top + 4; ++y)
                b.put(x, y, z, (x % 7 == 6) ? shade(wood, 0.78f) : wood);
    // Край столешницы темнее: доска видна торцом.
    for (i32 z = 0; z < 28; ++z)
        for (i32 x = 0; x < 28; ++x)
            if (x == 0 || x == 27 || z == 0 || z == 27) b.put(x, top, z, dark);
    // Ножки три на три, и царга между ними — стол не качается.
    for (i32 lz : { 1, 24 })
        for (i32 lx : { 1, 24 })
            b.box(lx, 0, lz, lx + 2, top - 1, lz + 2, dark);
    b.box(3, top - 4, 2, 24, top - 3, 2, dark);
    b.box(3, top - 4, 25, 24, top - 3, 25, dark);
    b.box(2, top - 4, 3, 2, top - 3, 24, dark);
    b.box(25, top - 4, 3, 25, top - 3, 24, dark);
    // Полка у пола: доски вдоль, через одну светлее.
    for (i32 z = 3; z <= 24; ++z)
        b.box(3, 4, z, 24, 4, z, shade(dark, (z / 4) % 2 ? 1.14f : 1.04f));
}

/// Верстак: столешница с разметкой в три на три, на ней молоток и
/// брусок в тисках.
VoxelModel workbench() {
    VoxelModel m = make(28, 30, 28, false);
    B b{ m, 0xB3C4u };
    const u32 wood = rgb(196, 152, 98), dark = rgb(128, 90, 52);
    tableFrame(b, 20, wood, dark);
    // Разметка сетки ремесла: выжженные линии на столешнице.
    const u32 burn = rgb(92, 62, 36);
    for (i32 i : { 9, 18 }) {
        b.box(i, 23, 3, i, 23, 24, burn);
        b.box(3, 23, i, 24, 23, i, burn);
    }
    // Молоток: рукоять и железный боёк.
    b.box(5, 24, 16, 5, 24, 25, rgb(150, 108, 62));
    b.box(4, 24, 14, 7, 26, 16, rgb(120, 124, 134));
    // Тиски с зажатым бруском.
    b.box(18, 24, 4, 24, 27, 6, rgb(84, 88, 98));
    b.box(19, 24, 7, 23, 25, 12, rgb(214, 184, 140));
    return m;
}

/// Наковальня на колоде и горн: тёмное железо, рог в одну сторону,
/// тлеющие угли в каменной чаше рядом.
VoxelModel anvil() {
    VoxelModel m = make(28, 22, 28, false);
    B b{ m, 0xA7C4u };
    const u32 bark = rgb(104, 74, 44), ring = rgb(176, 136, 88);
    const u32 iron = rgb(84, 88, 98), steel = rgb(132, 138, 150);
    // Колода: кора по бокам — вертикальными бороздами (шум по вокселю
    // рвал бы слияние граней: в мире станок рисуется этим же мешем),
    // годовые кольца сверху.
    auto barkAt = [&](i32 x, i32 z) {
        return ((x + z) % 3 == 0) ? shade(bark, 0.82f) : bark;
    };
    b.blob(14.f, 5.f, 14.f, 8.f, 5.5f, 8.f, [&](i32 x, i32 y, i32 z) {
        const f32 r = std::hypot((f32)x + 0.5f - 14.f, (f32)z + 0.5f - 14.f);
        if (y >= 9) return ((i32)r % 3 == 0) ? shade(ring, 0.84f) : ring;
        return barkAt(x, z);
    });
    for (i32 z = 7; z <= 20; ++z)
        for (i32 x = 7; x <= 20; ++x)
            for (i32 y = 0; y <= 8; ++y) b.put(x, y, z, barkAt(x, z));
    b.box(8, 9, 8, 19, 9, 19, ring);
    // Пята и шейка наковальни.
    b.box(8, 10, 10, 19, 11, 17, iron);
    b.box(11, 12, 12, 16, 14, 15, iron);
    // Лицо: широкое, светлое сверху — по нему бьют.
    b.box(5, 15, 10, 22, 18, 17, iron);
    b.box(5, 18, 10, 22, 18, 17, steel);
    // Рог сужается к концу.
    b.box(23, 16, 11, 24, 18, 16, iron);
    b.box(25, 17, 12, 26, 18, 15, iron);
    b.box(27, 18, 13, 27, 18, 14, iron);
    // Горн у ножки: каменная чаша и угли.
    b.box(0, 0, 0, 6, 3, 6, rgb(128, 124, 118));
    b.box(0, 2, 0, 6, 2, 6, rgb(108, 104, 98));
    b.box(1, 3, 1, 5, 3, 5, rgb(62, 52, 46));
    b.put(2, 4, 2, rgb(255, 142, 40));
    b.put(4, 4, 3, rgb(226, 84, 28));
    b.put(3, 4, 4, rgb(255, 208, 76));
    return m;
}

/// Алхимический стол: тёмное дерево, склянки трёх цветов, ступка.
VoxelModel alchemyTable() {
    VoxelModel m = make(28, 30, 28, false);
    B b{ m, 0xA1C4u };
    const u32 wood = rgb(112, 82, 58), dark = rgb(70, 48, 34);
    tableFrame(b, 16, wood, dark);
    const u32 glass = rgb(210, 226, 232), cork = rgb(170, 128, 82);
    // Круглая колба с красным.
    b.blob(7.f, 23.f, 8.f, 4.f, 4.f, 4.f, [&](i32 x, i32 y, i32 z) {
        return y < 24 ? rgb(216, 40, 58) : glass;
    });
    b.box(6, 26, 7, 7, 28, 8, glass);
    b.put(6, 29, 7, cork);
    // Высокая бутыль с синим.
    b.box(17, 20, 5, 20, 26, 8, glass);
    b.box(17, 20, 5, 20, 24, 8, rgb(47, 107, 232));
    b.box(18, 27, 6, 19, 28, 7, glass);
    b.put(18, 29, 6, cork);
    // Плоская склянка с зелёным.
    b.box(15, 20, 16, 19, 22, 19, rgb(76, 192, 74));
    b.box(16, 23, 17, 18, 23, 18, glass);
    // Ступка с пестиком.
    b.box(5, 20, 18, 10, 22, 23, rgb(150, 146, 138));
    b.box(6, 22, 19, 9, 22, 22, rgb(96, 92, 86));
    b.box(8, 23, 20, 8, 26, 20, rgb(170, 166, 158));
    return m;
}

/// Алтарь зачарования: ступенчатый постамент тёсаного камня, на нём
/// раскрытая книга и над ней друза аметиста.
VoxelModel altar() {
    VoxelModel m = make(28, 30, 28, false);
    B b{ m, 0xE7C4u };
    const u32 stone = rgb(120, 116, 128), dark = rgb(96, 92, 104);
    const u32 amethyst = rgb(150, 96, 214), glow = rgb(206, 164, 255);
    // Ступени: широкое основание, уже — тумба, сверху плита.
    b.box(1, 0, 1, 26, 3, 26, dark);
    b.box(3, 4, 3, 24, 5, 24, stone);
    b.box(7, 6, 7, 20, 15, 20, stone);
    // Швы кладки на тумбе: через ряд темнее.
    for (i32 y = 6; y <= 15; y += 3)
        b.box(7, y, 7, 20, y, 20, shade(stone, 0.86f));
    b.box(4, 16, 4, 23, 18, 23, dark);
    b.box(5, 18, 5, 22, 18, 22, stone);
    // Руны по краю плиты — аметистом.
    for (i32 i = 6; i <= 21; i += 5) {
        b.put(i, 17, 4, amethyst);
        b.put(i, 17, 23, amethyst);
        b.put(4, 17, i, amethyst);
        b.put(23, 17, i, amethyst);
    }
    // Раскрытая книга: обложка и страницы.
    b.box(8, 19, 9, 19, 19, 17, rgb(96, 40, 52));
    b.box(9, 20, 10, 13, 20, 16, rgb(232, 222, 196));
    b.box(14, 20, 10, 18, 20, 16, rgb(222, 210, 182));
    // Друза над книгой: светлая сердцевина, тёмные грани.
    b.box(13, 22, 13, 14, 28, 14, glow);
    b.box(12, 22, 13, 12, 25, 14, amethyst);
    b.box(15, 22, 13, 15, 25, 14, amethyst);
    b.box(13, 22, 12, 14, 26, 12, shade(amethyst, 0.84f));
    b.box(13, 22, 15, 14, 26, 15, shade(amethyst, 0.84f));
    b.put(13, 29, 13, glow);
    return m;
}

/// Запасной вид: кубик цвета редкости. Предметов с ним нет.
VoxelModel fallback(u16 itemId) {
    VoxelModel m = make(6, 6, 6, false);
    B b{ m, itemId };
    b.box(0, 0, 0, 5, 5, 5, opaque(rarityColor(items().rarity(itemId))), 0.06f);
    return m;
}

bool buildModel(u16 id, VoxelModel& out) {
    const ItemDef& def = items().get(id);
    if (!def.name) return false;

    if (def.category == ItemCategory::Block) {
        switch (def.payload.blockId) {
            case world::TORCH:         out = torch();        break;
            case world::WORKBENCH:     out = workbench();    break;
            case world::ANVIL:         out = anvil();        break;
            case world::ALCHEMY_TABLE: out = alchemyTable(); break;
            case world::ENCHANT_ALTAR: out = altar();        break;
            default:                   out = miniBlock(def.payload.blockId); break;
        }
        return true;
    }

    // Цвета жидкостей зелий: здоровье, мана, выносливость, эликсиры.
    constexpr u32 RED = 0xD8283AFFu, BLUE = 0x2F6BE8FFu, GREEN = 0x4CC04AFFu;

    switch (id) {
        case ITEM_IRON_INGOT:        out = ingot(0xB8BCC4FFu); return true;
        case ITEM_GOLD_INGOT:        out = ingot(0xE8B83AFFu); return true;
        case ITEM_LEATHER:           out = leatherHide();      return true;
        case ITEM_BONE:              out = bone();             return true;
        case ITEM_CLOTH:             out = cloth();            return true;
        case ITEM_DEEP_HEART:        out = deepHeart();        return true;
        case ITEM_STICK:             out = stick();            return true;
        case ITEM_LEAVES:            out = leafPile();         return true;
        case ITEM_FLINT:             out = flint();            return true;
        case ITEM_FIBER:             out = fiberBundle();      return true;
        case ITEM_TWINE:             out = twineCoil();        return true;
        // Цвета — те же, что у цветов в мире (render/flora_models.cpp).
        case ITEM_FLOWER_RED:        out = flowerItemModel(rgb(214, 58, 52));   return true;
        case ITEM_FLOWER_YELLOW:     out = flowerItemModel(rgb(236, 200, 56));  return true;
        case ITEM_FLOWER_WHITE:      out = flowerItemModel(rgb(236, 236, 228)); return true;
        case ITEM_FLOWER_VIOLET:     out = flowerItemModel(rgb(138, 96, 196));  return true;

        case ITEM_FLINT_HATCHET:     out = hatchet(FLINT_HEAD, rgb(86, 122, 58), 10); return true;
        case ITEM_FLINT_PICKAXE:     out = pickaxe(FLINT_HEAD, rgb(86, 122, 58));     return true;
        case ITEM_WOODEN_SHOVEL:     out = shovel(rgb(198, 164, 116), rgb(214, 184, 140),
                                                  rgb(86, 122, 58));                 return true;
        case ITEM_STONE_PICKAXE:     out = pickaxe(STONE_HEAD, rgb(86, 122, 58));     return true;
        case ITEM_STONE_AXE:         out = hatchet(STONE_HEAD, rgb(86, 122, 58), 12); return true;
        case ITEM_STONE_SHOVEL:      out = shovel(STONE_HEAD.body, STONE_HEAD.edge,
                                                  rgb(86, 122, 58));                 return true;
        case ITEM_IRON_PICKAXE:      out = pickaxe(IRON_HEAD, LEATHER);               return true;
        case ITEM_IRON_SHOVEL:       out = shovel(STEEL, STEEL_EDGE, LEATHER);        return true;

        case ITEM_GUST_SEAL:         out = gustSeal();         return true;
        case ITEM_IRON_DART:         out = ironDart();         return true;

        case ITEM_IRON_SWORD:        out = blade(9, IRON_DARK);  return true;
        case ITEM_IRON_DAGGER:       out = blade(4, IRON_DARK);  return true;
        case ITEM_IRON_AXE:          out = axe();              return true;
        case ITEM_IRON_SPEAR:        out = spear();            return true;
        case ITEM_HUNTING_BOW:       out = bow();              return true;
        case ITEM_HEAVY_CROSSBOW:    out = crossbow();         return true;
        case ITEM_THROWING_KNIFE:    out = throwingKnife();    return true;
        case ITEM_FIRE_STAFF:
            out = staff(WOOD_DARK, GOLDEN, rgb(255, 214, 90), rgb(232, 72, 30), 12, false);
            return true;
        case ITEM_FROST_WAND:
            out = staff(rgb(196, 204, 214), rgb(70, 110, 190), rgb(214, 246, 255),
                        rgb(120, 200, 240), 9, true);
            return true;
        case ITEM_ARCANE_BRACER:     out = bracer();           return true;

        case ITEM_LEATHER_CAP:       out = helmet(LEATHER_LOOK);     return true;
        case ITEM_LEATHER_TUNIC:     out = chestArmor(LEATHER_LOOK); return true;
        case ITEM_LEATHER_PANTS:     out = legArmor(LEATHER_LOOK);   return true;
        case ITEM_LEATHER_BOOTS:     out = boots(LEATHER_LOOK);      return true;
        case ITEM_IRON_HELMET:       out = helmet(IRON_LOOK);        return true;
        case ITEM_IRON_CHESTPLATE:   out = chestArmor(IRON_LOOK);    return true;
        case ITEM_IRON_GREAVES:      out = legArmor(IRON_LOOK);      return true;
        case ITEM_IRON_BOOTS:        out = boots(IRON_LOOK);         return true;
        case ITEM_GOLD_RING:         out = ring();                   return true;
        case ITEM_BONE_AMULET:       out = amulet();                 return true;
        case ITEM_HOLLOW_BELL:       out = hollowBell();             return true;
        case ITEM_KEEPER_LANTERN:    out = keeperLantern();          return true;
        case ITEM_HUNTER_KNIFE:      out = hunterKnife();            return true;

        case ITEM_RUNE_ICE_NEEDLES:  out = rune(rgb(150, 230, 255), true);  return true;
        case ITEM_RUNE_FLAME:        out = rune(rgb(255, 130, 40), false);  return true;

        case ITEM_POTION_HEALTH_SMALL: out = potion(RED, false);   return true;
        case ITEM_POTION_HEALTH_LARGE: out = potion(RED, true);    return true;
        case ITEM_POTION_MANA_SMALL:   out = potion(BLUE, false);  return true;
        case ITEM_POTION_MANA_LARGE:   out = potion(BLUE, true);   return true;
        case ITEM_POTION_STAMINA:      out = potion(GREEN, false); return true;
        case ITEM_ELIXIR_STRENGTH:     out = elixir(rgb(232, 106, 32));  return true;
        case ITEM_ELIXIR_AGILITY:      out = elixir(rgb(70, 208, 138));  return true;
        case ITEM_ELIXIR_INTELLECT:    out = elixir(rgb(138, 79, 224));  return true;
        case ITEM_ELIXIR_ENDURANCE:    out = elixir(rgb(200, 160, 64));  return true;
        // Туман: бледный, почти бесцветный — то, что остаётся от памяти.
        case ITEM_ELIXIR_OBLIVION:     out = elixir(rgb(176, 184, 214)); return true;

        case ITEM_BREAD:             out = bread();            return true;
        case ITEM_MEAT_RAW:          out = meat(false);        return true;
        case ITEM_MEAT_COOKED:       out = meat(true);         return true;
        case ITEM_APPLE:             out = apple();            return true;
        // Цвета — те же, что у ягод на кусте (render/flora_models.cpp).
        case ITEM_BERRY_RED:         out = berryHandful(rgb(214, 36, 52));  return true;
        case ITEM_BERRY_BLUE:        out = berryHandful(rgb(58, 70, 168));  return true;
        case ITEM_BERRY_YELLOW:      out = berryHandful(rgb(240, 200, 44)); return true;
        case ITEM_BANDAGE:           out = bandageRoll();      return true;

        case ITEM_RECIPE_BOOK:       out = recipeBook();       return true;

        case ITEM_GOLD_COIN:         out = coins();            return true;
        default:
            return false;
    }
}

struct ModelTable {
    std::vector<VoxelModel> models;
    std::vector<u8> own;
    ModelTable() : models(ITEM_MAX_DEFS), own(ITEM_MAX_DEFS, 0) {
        // Пустым номерам модель не нужна вовсе: строить им запасной
        // кубик — сотни моделей впустую на старте.
        for (u16 id = 0; id < ITEM_MAX_DEFS; ++id) {
            if (!items().get(id).name) continue;
            if (buildModel(id, models[id])) own[id] = 1;
            else models[id] = fallback(id);
        }
    }
};

const ModelTable& table() {
    static const ModelTable t;
    return t;
}

} // namespace

render::VoxelModel arrowModel(bool bolt) {
    // Поперечник в шесть вокселей — ради оперения: древко в два.
    const i32 L = bolt ? 18 : 26;
    VoxelModel m = make(6, 6, L, true);
    B b{ m, bolt ? 0xB017u : 0xA770u };
    const u32 shaft = bolt ? rgb(92, 70, 48) : rgb(176, 136, 88);
    const u32 head  = rgb(150, 156, 166), tip = rgb(214, 220, 228);
    const u32 vane  = bolt ? rgb(70, 52, 36) : rgb(236, 232, 224);
    const i32 tail = bolt ? 3 : 5;
    b.box(2, 2, tail - 1, 3, 3, L - 5, shaft, 0.04f);
    // Оперение — крестом, у стрелы с красной полосой.
    for (i32 z = 0; z <= tail; ++z) {
        const u32 c = (!bolt && z == tail - 2) ? rgb(186, 44, 40) : vane;
        b.box(0, 2, z, 5, 3, z, c);
        b.box(2, 0, z, 3, 5, z, c);
    }
    // Наконечник: плечики и сужение к острию.
    b.box(1, 1, L - 4, 4, 4, L - 3, head, 0.03f);
    b.box(2, 2, L - 2, 3, 3, L - 1, tip);
    return m;
}

render::VoxelModel gustSealPadModel() {
    // Поперечник — два радиуса печати, высота — её высота: модель
    // занимает ровно то место, в котором порыв подбрасывает. Каменный
    // диск лежит на земле, руна-вихрь на нём — светлая: её видно
    // издали и в сумерках.
    const f32 side = 2.f * GustSeal{}.radius;
    const i32 N = std::max(8, (i32)std::lround(side / VOXEL));
    const i32 H = std::max(4, (i32)std::lround(GUST_SEAL_H / VOXEL));
    VoxelModel m = make(N, H, N, false);
    B b{ m, 0x7A4Du };
    const f32 R = (f32)N * 0.5f;
    for (i32 z = 0; z < N; ++z)
        for (i32 x = 0; x < N; ++x) {
            const f32 fx = (f32)x + 0.5f, fz = (f32)z + 0.5f;
            const f32 r = std::hypot(fx - R, fz - R);
            if (r >= R) continue;
            // Край скруглён: нижний слой шире верхнего.
            const i32 top = r > R - 1.2f ? H - 2 : H - 1;
            for (i32 y = 0; y < top; ++y) b.put(x, y, z, SEAL_EDGE, 0.06f);
            const bool rune = gustRune(fx, fz, R, R, R);
            b.put(x, top, z, rune ? SEAL_RUNE : (r > R - 2.f ? SEAL_EDGE : SEAL_STONE),
                  rune ? 0.02f : 0.06f);
        }
    return m;
}

// ============================================================
// Вещи интерьеров (world::PROP_*)
// ============================================================
//
// Мебель и утварь домов, руин и подземелий. Стоят спиной в −Z — к
// стене, на которую их повернёт world::propQuarter (кровать —
// изголовьем, полка и стойка — задней доской, стул — спинкой), и во
// всю высоту блока: мелочь, поставленная «на стол», стоит в блоке над
// ним на самой столешнице. Как у станков, шума по вокселю на крупных
// гранях нет — фактуру дают полосы досок.

namespace {

const u32 WOOD = 0, DARK = 1;
u32 woodOf(u32 which) { return which == WOOD ? rgb(176, 132, 84) : rgb(118, 84, 50); }

/// Стол во всю высоту блока: столешница из досок, четыре ножки.
VoxelModel propTable() {
    VoxelModel m = make(30, 32, 30, false);
    B b{ m, 0x7AB1u };
    const u32 wood = woodOf(WOOD), dark = woodOf(DARK);
    for (i32 z = 0; z < 30; ++z)
        for (i32 x = 0; x < 30; ++x)
            for (i32 y = 28; y < 32; ++y)
                b.put(x, y, z, (x % 8 == 7) ? shade(wood, 0.8f) : wood);
    for (i32 lz : { 2, 25 })
        for (i32 lx : { 2, 25 })
            b.box(lx, 0, lz, lx + 2, 27, lz + 2, dark);
    b.box(4, 24, 3, 25, 25, 3, dark);
    b.box(4, 24, 26, 25, 25, 26, dark);
    return m;
}

/// Стул: сиденье на половине высоты, спинка у −Z.
VoxelModel propChair() {
    VoxelModel m = make(20, 32, 20, false);
    B b{ m, 0xC4A1u };
    const u32 wood = rgb(168, 124, 78), dark = rgb(112, 80, 48);
    for (i32 lz : { 1, 16 })
        for (i32 lx : { 1, 16 })
            b.box(lx, 0, lz, lx + 2, 13, lz + 2, dark);
    b.box(0, 14, 0, 19, 16, 19, wood);
    b.box(1, 17, 0, 3, 31, 2, dark);
    b.box(16, 17, 0, 18, 31, 2, dark);
    for (i32 y : { 21, 26, 30 }) b.box(4, y, 0, 15, y + 1, 1, wood);
    return m;
}

/// Лавка: длинная доска на двух опорах.
VoxelModel propBench() {
    VoxelModel m = make(30, 16, 12, false);
    B b{ m, 0xBE4Cu };
    const u32 wood = rgb(160, 118, 74), dark = rgb(106, 76, 46);
    b.box(0, 12, 0, 29, 15, 11, wood);
    for (i32 x = 0; x < 30; x += 10) b.box(x, 15, 0, x, 15, 11, shade(wood, 0.82f));
    for (i32 lx : { 3, 24 }) b.box(lx, 0, 2, lx + 2, 11, 9, dark);
    b.box(5, 4, 5, 24, 5, 6, dark);
    return m;
}

/// Кровать: рама, тюфяк, красное одеяло, подушка у изголовья (−Z).
VoxelModel propBed() {
    VoxelModel m = make(28, 16, 32, false);
    B b{ m, 0xBEDu };
    const u32 frame = rgb(140, 102, 62), dark = rgb(104, 74, 44);
    b.box(0, 0, 0, 27, 6, 31, frame);
    for (i32 lz : { 0, 29 })
        for (i32 lx : { 0, 25 })
            b.box(lx, 0, lz, lx + 2, 2, lz + 2, dark);
    b.box(0, 7, 0, 27, 15, 2, dark);                       // изголовье
    b.box(1, 7, 3, 26, 9, 30, rgb(220, 206, 176));          // тюфяк
    b.box(1, 10, 12, 26, 11, 30, rgb(178, 52, 46));         // одеяло
    for (i32 z = 14; z <= 30; z += 4) b.box(1, 11, z, 26, 11, z, rgb(150, 40, 36));
    b.box(4, 10, 4, 23, 12, 10, rgb(236, 230, 216));        // подушка
    return m;
}

/// Сундук: короб из досок, крышка темнее, железные полосы и замок.
VoxelModel propChest() {
    VoxelModel m = make(26, 20, 20, false);
    B b{ m, 0xC4E5u };
    const u32 wood = rgb(150, 104, 58), lid = rgb(122, 84, 46), iron = rgb(84, 88, 98);
    b.box(0, 0, 0, 25, 13, 19, wood);
    for (i32 y = 3; y <= 12; y += 5) b.box(0, y, 0, 25, y, 19, shade(wood, 0.82f));
    b.box(0, 14, 0, 25, 19, 19, lid);
    for (i32 x : { 3, 21 }) b.box(x, 0, 0, x + 1, 19, 19, iron);
    b.box(11, 11, 19, 14, 15, 19, rgb(196, 164, 70));       // замок спереди
    return m;
}

/// Полка у стены: задняя доска, три полки, на них горшки и склянки.
VoxelModel propShelf() {
    VoxelModel m = make(28, 32, 10, false);
    B b{ m, 0x5E1Fu };
    const u32 wood = rgb(158, 116, 72), dark = rgb(104, 74, 44);
    b.box(0, 0, 0, 27, 31, 1, dark);
    for (i32 x : { 0, 27 }) b.box(x, 0, 2, x, 31, 9, wood);
    for (i32 y : { 0, 11, 22 }) b.box(0, y, 2, 27, y + 1, 9, wood);
    b.box(3, 2, 3, 7, 7, 7, rgb(170, 96, 62));              // горшок
    b.box(11, 2, 4, 13, 6, 6, rgb(90, 140, 170));            // склянка
    b.box(18, 2, 3, 23, 5, 8, rgb(196, 182, 150));           // свёрток
    b.box(4, 13, 4, 6, 18, 6, rgb(120, 170, 90));            // склянка
    b.box(10, 13, 3, 16, 16, 7, rgb(178, 128, 80));          // миска
    b.box(20, 13, 3, 24, 19, 7, rgb(150, 70, 60));           // кувшин
    b.box(3, 24, 3, 9, 26, 8, rgb(220, 210, 190));           // стопка ткани
    b.box(15, 24, 3, 18, 29, 6, rgb(110, 90, 160));          // склянка
    return m;
}

/// Бочка: клёпки и обручи. Цилиндр ступенями, а не шар: цвет клёпки
/// постоянен по высоте, и грань между обручами сливается в одну
/// полосу — шумный узор по вокселю дал бы тысячу квадов.
VoxelModel propBarrel() {
    VoxelModel m = make(22, 28, 22, false);
    B b{ m, 0xBA22u };
    const u32 wood = rgb(150, 108, 64), hoop = rgb(84, 88, 98);
    for (i32 y = 0; y < 28; ++y) {
        const f32 r = (y < 4 || y > 23) ? 9.6f : 10.8f;   // пузо шире дна и крышки
        for (i32 z = 0; z < 22; ++z)
            for (i32 x = 0; x < 22; ++x) {
                const f32 dx = (f32)x - 10.5f, dz = (f32)z - 10.5f;
                if (dx * dx + dz * dz > r * r) continue;
                u32 c = ((x * 5 + z * 3) / 6) % 3 == 0 ? shade(wood, 0.84f) : wood;
                if (y == 0 || y == 27) c = shade(wood, 0.9f);
                if (y == 4 || y == 5 || y == 22 || y == 23) c = hoop;
                b.put(x, y, z, c);
            }
    }
    return m;
}

/// Ящик: доски в раме.
VoxelModel propCrate() {
    VoxelModel m = make(26, 26, 26, false);
    B b{ m, 0xC3A7u };
    const u32 wood = rgb(190, 150, 96), frame = rgb(140, 104, 62);
    b.box(0, 0, 0, 25, 25, 25, wood);
    for (i32 y = 5; y < 25; y += 6) b.box(0, y, 0, 25, y, 25, shade(wood, 0.84f));
    for (i32 a : { 0, 25 })
        for (i32 c : { 0, 25 }) {
            b.box(a, 0, c, a, 25, c, frame);
            b.box(a, c, 0, a, c, 25, frame);
            b.box(0, a, c, 25, a, c, frame);
        }
    return m;
}

/// Мешок: мягкий ком с завязкой.
VoxelModel propSack() {
    VoxelModel m = make(18, 18, 16, false);
    B b{ m, 0x5ACCu };
    const u32 cloth = rgb(206, 186, 140);
    // Ткань ровная: узор по вокселю на круглом боку рвёт слияние граней.
    b.blob(9.f, 7.f, 8.f, 9.f, 8.f, 8.f, [&](i32, i32 y, i32) {
        return y == 5 ? shade(cloth, 0.88f) : cloth;
    });
    b.box(7, 14, 6, 10, 15, 9, rgb(150, 120, 80));
    b.box(8, 16, 7, 9, 17, 8, cloth);
    return m;
}

/// Ведро с водой и железным обручем.
VoxelModel propBucket() {
    VoxelModel m = make(14, 16, 14, false);
    B b{ m, 0xB0CEu };
    const u32 wood = rgb(150, 108, 64), hoop = rgb(84, 88, 98);
    for (i32 y = 0; y < 12; ++y)
        for (i32 z = 0; z < 14; ++z)
            for (i32 x = 0; x < 14; ++x) {
                const f32 dx = (f32)x - 6.5f, dz = (f32)z - 6.5f;
                const f32 r = dx * dx + dz * dz;
                if (r > 49.f) continue;
                if (r > 30.f || y == 0) b.put(x, y, z, (y == 2 || y == 9) ? hoop : wood);
                else if (y == 10) b.put(x, y, z, rgb(70, 120, 170));
            }
    b.box(1, 12, 6, 1, 15, 7, hoop);
    b.box(12, 12, 6, 12, 15, 7, hoop);
    b.box(1, 15, 6, 12, 15, 7, hoop);
    return m;
}

/// Очаг у стены: каменный свод, угли и огонь в проёме.
VoxelModel propHearth() {
    VoxelModel m = make(30, 32, 16, false);
    B b{ m, 0x4EA7u };
    const u32 stone = rgb(140, 136, 130), dark = rgb(98, 94, 88);
    b.box(0, 0, 0, 29, 31, 15, stone);
    for (i32 y = 4; y < 32; y += 6) b.box(0, y, 0, 29, y, 15, dark);
    b.box(6, 2, 6, 23, 18, 15, 0u);                          // проём
    for (i32 z = 6; z <= 15; ++z)
        for (i32 x = 6; x <= 23; ++x) m.set(x, 2, z, 0u);
    b.box(6, 0, 4, 23, 1, 15, dark);                         // под
    b.box(8, 2, 6, 21, 3, 12, rgb(62, 52, 46));              // угли
    b.box(10, 4, 8, 12, 9, 10, rgb(255, 142, 40));           // огонь
    b.box(14, 4, 7, 16, 12, 9, rgb(255, 208, 76));
    b.box(18, 4, 8, 19, 8, 10, rgb(226, 84, 28));
    b.box(4, 19, 10, 25, 20, 15, rgb(104, 74, 44));          // полка-карниз
    return m;
}

/// Стопка книг.
VoxelModel propBooks() {
    VoxelModel m = make(16, 10, 12, false);
    B b{ m, 0xB00Cu };
    const u32 page = rgb(236, 226, 200);
    struct Bk { i32 x0, x1, z0, z1, y0, y1; u32 c; };
    const Bk bk[] = { { 0, 15, 0, 11, 0, 2, rgb(150, 52, 44) },
                      { 1, 13, 1, 10, 3, 5, rgb(60, 84, 140) },
                      { 2, 14, 0, 9, 6, 8, rgb(70, 120, 60) } };
    for (const Bk& k : bk) {
        b.box(k.x0, k.y0, k.z0, k.x1, k.y1, k.z1, k.c);
        b.box(k.x0 + 1, k.y0, k.z1, k.x1 - 1, k.y1 - 1, k.z1, page);
    }
    return m;
}

/// Посуда: две миски, кувшин, ложка.
VoxelModel propDishes() {
    VoxelModel m = make(20, 10, 14, false);
    B b{ m, 0xD15Eu };
    const u32 clay = rgb(220, 214, 200), wood = rgb(176, 128, 82);
    b.box(0, 0, 0, 7, 2, 7, clay);
    b.box(1, 2, 1, 6, 2, 6, rgb(196, 160, 110));
    b.box(9, 0, 1, 15, 2, 7, wood);
    b.box(10, 2, 2, 14, 2, 6, rgb(150, 104, 58));
    b.box(16, 0, 7, 19, 9, 11, rgb(170, 96, 62));
    b.box(17, 9, 8, 18, 9, 10, rgb(130, 70, 46));
    b.box(2, 0, 10, 12, 0, 10, wood);
    return m;
}

/// Свеча в подсвечнике.
VoxelModel propCandle() {
    VoxelModel m = make(8, 16, 8, false);
    B b{ m, 0xCA4Du };
    b.box(0, 0, 0, 7, 1, 7, rgb(196, 164, 70));
    b.box(2, 2, 2, 5, 10, 5, rgb(236, 228, 206));
    b.box(3, 11, 3, 4, 11, 4, rgb(40, 34, 30));
    b.box(3, 12, 3, 4, 14, 4, rgb(255, 200, 110));
    b.put(3, 15, 3, rgb(255, 236, 170));
    return m;
}

/// Пучки трав сохнут, связанные бечёвкой.
VoxelModel propHerbs() {
    VoxelModel m = make(18, 12, 12, false);
    B b{ m, 0x4E4Bu };
    const u32 green = rgb(110, 150, 70), dry = rgb(150, 160, 90), twine = rgb(150, 108, 64);
    for (i32 k = 0; k < 3; ++k) {
        const i32 x0 = 1 + k * 6;
        b.box(x0, 0, 2, x0 + 3, 1, 9, twine);
        for (i32 z = 0; z < 12; ++z)
            for (i32 dx = 0; dx < 4; ++dx)
                if ((dx + z + k) % 3 != 0)
                    b.put(x0 + dx, 2 + ((z + dx) % 4), z, (z + k) % 2 ? green : dry);
        b.box(x0 + 1, 2, 5, x0 + 2, 7, 6, twine);
    }
    return m;
}

/// Стойка с инструментом у стены: доска, молот, пила, клещи, серп.
VoxelModel propToolRack() {
    VoxelModel m = make(28, 32, 8, false);
    B b{ m, 0x7001u };
    const u32 board = rgb(150, 108, 64), dark = rgb(104, 74, 44);
    const u32 iron = rgb(120, 124, 134), handle = rgb(176, 132, 84);
    b.box(0, 0, 0, 27, 31, 1, board);
    for (i32 x : { 0, 27 }) b.box(x, 0, 0, x, 31, 3, dark);
    b.box(0, 24, 2, 27, 25, 3, dark);                         // планка с крюками
    b.box(3, 10, 3, 4, 23, 4, handle);                        // молот
    b.box(1, 20, 3, 6, 23, 5, iron);
    b.box(9, 6, 3, 14, 23, 3, iron);                          // пила
    b.box(9, 20, 3, 15, 23, 5, handle);
    b.box(18, 12, 3, 19, 23, 4, iron);                        // клещи
    b.box(21, 12, 3, 22, 23, 4, iron);
    b.box(18, 22, 3, 22, 23, 4, iron);
    b.box(24, 8, 3, 25, 23, 4, handle);                       // серп
    b.box(22, 4, 3, 26, 7, 4, iron);
    return m;
}

/// Сноп: стебли перевязаны бечёвкой, колосья вверху шире. Цвет стебля
/// — по столбцу, а не по вокселю: грань сливается полосой.
VoxelModel propSheaf() {
    VoxelModel m = make(14, 24, 14, false);
    B b{ m, 0x5EAFu };
    const u32 straw = rgb(214, 182, 98), dark = rgb(184, 150, 74);
    const u32 ear = rgb(232, 204, 120), twine = rgb(140, 100, 60);
    for (i32 y = 0; y < 24; ++y) {
        const f32 r = y < 16 ? 4.6f : 6.4f;
        for (i32 z = 0; z < 14; ++z)
            for (i32 x = 0; x < 14; ++x) {
                const f32 dx = (f32)x - 6.5f, dz = (f32)z - 6.5f;
                if (dx * dx + dz * dz > r * r) continue;
                u32 c = y >= 16 ? ear : (((x + 2 * z) / 3) % 2 ? straw : dark);
                if (y == 8 || y == 9) c = twine;
                b.put(x, y, z, c);
            }
    }
    return m;
}

/// Поленья у стены: три ряда колотых поленьев вдоль стены, торцы светлые.
VoxelModel propLogStack() {
    VoxelModel m = make(30, 18, 12, false);
    B b{ m, 0x1065u };
    const u32 bark = rgb(104, 74, 46), cut = rgb(206, 166, 108), ring = rgb(176, 136, 84);
    for (i32 row = 0; row < 3; ++row)
        for (i32 k = 0; k < 2; ++k) {
            const i32 y0 = row * 6, z0 = k * 6 + (row % 2 ? 1 : 0);
            if (z0 + 4 >= 12) continue;
            b.box(1, y0, z0, 28, y0 + 4, z0 + 4, bark);
            for (i32 x : { 0, 29 }) {
                b.box(x, y0, z0, x, y0 + 4, z0 + 4, cut);
                b.box(x, y0 + 1, z0 + 1, x, y0 + 3, z0 + 3, ring);
            }
        }
    return m;
}

/// Корзина с рудой: плетёная корзина, сверху — куски камня и руды.
VoxelModel propOreBasket() {
    VoxelModel m = make(20, 16, 20, false);
    B b{ m, 0x0BA5u };
    const u32 wicker = rgb(176, 136, 84), band = rgb(138, 100, 58);
    for (i32 y = 0; y < 11; ++y)
        for (i32 z = 0; z < 20; ++z)
            for (i32 x = 0; x < 20; ++x) {
                const f32 dx = (f32)x - 9.5f, dz = (f32)z - 9.5f;
                const f32 r2 = dx * dx + dz * dz;
                if (r2 > 81.f) continue;
                if (r2 > 56.f || y == 0) b.put(x, y, z, y % 3 == 1 ? band : wicker);
            }
    // Руда горкой: серый камень, рыжие и тёмные куски.
    b.box(3, 9, 3, 16, 10, 16, rgb(118, 112, 106));
    b.box(5, 11, 5, 14, 12, 14, rgb(128, 122, 116));
    b.box(7, 13, 7, 12, 13, 12, rgb(110, 104, 98));
    b.box(4, 11, 9, 6, 12, 11, rgb(176, 104, 62));
    b.box(12, 11, 6, 14, 13, 8, rgb(176, 104, 62));
    b.box(9, 12, 12, 11, 14, 14, rgb(70, 72, 82));
    return m;
}

/// Шкура на распорке у стены: рама из жердей, шкура на шнуровке.
VoxelModel propPelts() {
    VoxelModel m = make(26, 30, 6, false);
    B b{ m, 0x9E17u };
    const u32 pole = rgb(124, 90, 56), hide = rgb(170, 128, 88), cord = rgb(214, 196, 160);
    b.box(0, 0, 0, 1, 29, 1, pole);
    b.box(24, 0, 0, 25, 29, 1, pole);
    b.box(0, 27, 0, 25, 28, 1, pole);
    b.box(0, 3, 0, 25, 4, 1, pole);
    b.box(4, 7, 2, 21, 24, 3, hide);
    b.box(6, 5, 2, 19, 6, 3, hide);
    b.box(6, 25, 2, 19, 25, 3, hide);
    b.box(9, 12, 4, 16, 19, 4, rgb(150, 108, 72));           // хребет темнее
    for (i32 y = 8; y <= 23; y += 5) {
        b.box(2, y, 1, 3, y, 2, cord);
        b.box(22, y, 1, 23, y, 2, cord);
    }
    return m;
}

// ---- Подземелье (ROADMAP 3.2.10) ----

/// Решётка: прутья во всю высоту блока и две поперечины, плоскостью
/// посреди блока — ряд решёток читается сплошной решёткой, а не
/// забором из отдельных клеток. Плоскость — вдоль ряда
/// (world::propQuarter). Ржавчина — пятном на пруте, а не по вокселю:
/// прут остаётся несколькими длинными гранями, и модель укладывается
/// в бюджет квадов вещи (testFloraModels).
VoxelModel propGrate() {
    VoxelModel m = make(32, 32, 4, false);
    B b{ m, 0xBA25u };
    const u32 iron = rgb(78, 82, 92), band = rgb(96, 100, 110), rust = rgb(122, 84, 60);
    for (i32 x : { 1, 7, 13, 19, 25, 30 }) {
        const i32 x1 = std::min(31, x + 1);
        b.box(x, 0, 1, x1, 31, 2, iron);
        const i32 ry = 6 + (x * 7) % 17;
        b.box(x, ry, 1, x1, ry + 2, 2, rust);
    }
    for (i32 y : { 3, 27 }) b.box(0, y, 0, 31, y + 1, 3, band);
    return m;
}

/// Цепи на стене: кольцо в кладке, звенья вниз, кандалы на конце.
/// Звенья чередуются плашмя и ребром — так цепь и читается цепью, а не
/// прутом.
VoxelModel propChain() {
    VoxelModel m = make(20, 30, 6, false);
    B b{ m, 0xC4A2u };
    const u32 iron = rgb(92, 94, 104), dark = rgb(64, 66, 74);
    b.box(6, 26, 0, 13, 29, 1, dark);                        // скоба в стене
    for (i32 side : { 0, 1 }) {
        const i32 x = side ? 13 : 5;
        for (i32 k = 0; k < 6; ++k) {
            const i32 y = 24 - k * 3 - side * 2;
            if (k % 2 == 0) {                                 // плашмя
                b.box(x, y - 2, 1, x + 2, y - 2, 3, iron);
                b.box(x, y, 1, x + 2, y, 3, iron);
                b.box(x, y - 1, 1, x, y - 1, 3, iron);
                b.box(x + 2, y - 1, 1, x + 2, y - 1, 3, iron);
            } else {                                          // ребром
                b.box(x + 1, y - 2, 1, x + 1, y, 1, iron);
                b.box(x + 1, y - 2, 3, x + 1, y, 3, iron);
                b.box(x + 1, y - 2, 2, x + 1, y - 2, 2, iron);
                b.box(x + 1, y, 2, x + 1, y, 2, iron);
            }
        }
        // Кандалы: разомкнутое кольцо.
        const i32 y0 = side ? 2 : 4;
        b.box(x - 1, y0, 1, x + 3, y0, 5, dark);
        b.box(x - 1, y0 + 3, 1, x + 3, y0 + 3, 5, dark);
        b.box(x - 1, y0, 1, x - 1, y0 + 3, 5, dark);
        b.box(x + 3, y0, 5, x + 3, y0 + 3, 5, dark);
    }
    return m;
}

/// Паутина: нити веером от стены (−Z) к потолку и кольца поперёк —
/// редкие воксели, сквозь которые видно ход. Узор — на сетке вдвое
/// крупнее, каждая его клетка — кубик 2 × 2 × 2: нить из отдельных
/// вокселей стоила бы больше бюджета квадов вещи, а воксель у всех
/// вещей один (testFloraGrid).
VoxelModel propCobweb() {
    VoxelModel m = make(32, 32, 32, false);
    B b{ m, 0xC0B3u };
    const u32 silk = rgb(222, 222, 226), old = rgb(186, 184, 178);
    // Плоскость паутины — от стены на высоте 6 до потолка в 10
    // клетках от неё: z = (y − 6) · 10 / 9.
    for (i32 y = 6; y < 16; ++y) {
        const i32 z = (y - 6) * 10 / 9;
        for (i32 x = 0; x < 16; ++x) {
            const i32 dx = x - 8, dy = 15 - y;
            const bool ray = dx == 0 || dx == dy || dx == -dy || dx * 2 == dy || -dx * 2 == dy;
            const i32 r2 = dx * dx + dy * dy;
            const bool ring = r2 / 12 != (r2 + 2 * std::abs(dx) + 2) / 12 && (x + y) % 3 != 0;
            if (ray || ring)
                b.box(x * 2, y * 2, z * 2, x * 2 + 1, y * 2 + 1, z * 2 + 1, ((x + y) % 5) ? silk : old);
        }
    }
    return m;
}

/// Кости на полу: две длинные крест-накрест, третья поодаль, рёбра
/// дугой и череп у края.
VoxelModel propBones() {
    VoxelModel m = make(26, 8, 26, false);
    B b{ m, 0xB0E5u };
    const u32 bone = rgb(222, 212, 186), old = rgb(190, 178, 150), dark = rgb(70, 62, 54);
    auto longBone = [&](i32 x0, i32 z0, i32 dx, i32 dz, i32 len) {
        for (i32 k = 0; k < len; ++k) b.box(x0 + dx * k, 0, z0 + dz * k, x0 + dx * k + 1, 1, z0 + dz * k + 1, bone);
        b.box(x0 - 1, 0, z0 - 1, x0 + 2, 2, z0 + 2, old);
        const i32 x1 = x0 + dx * (len - 1), z1 = z0 + dz * (len - 1);
        b.box(x1 - 1, 0, z1 - 1, x1 + 2, 2, z1 + 2, old);
    };
    longBone(3, 3, 1, 1, 15);
    longBone(18, 4, -1, 1, 13);
    longBone(4, 21, 1, 0, 11);
    // Рёбра дугой.
    for (i32 k = 0; k < 4; ++k) {
        const i32 z = 13 + k * 2;
        b.box(16, 0, z, 22, 0, z, old);
        b.box(16, 1, z, 16, 2, z, old);
        b.box(22, 1, z, 22, 2, z, old);
    }
    // Череп: округлый свод, глазницы, челюсть.
    b.blob(7.f, 3.5f, 14.f, 3.5f, 3.5f, 3.f, [&](i32, i32, i32) { return bone; });
    b.box(5, 3, 11, 5, 4, 11, dark);
    b.box(8, 3, 11, 8, 4, 11, dark);
    b.box(5, 0, 11, 8, 1, 11, old);
    return m;
}

/// Гроб: тёмные доски, у изголовья (−Z) шире, чем в ногах; крышка
/// чуть сдвинута — внутри темно; железные полосы поперёк.
VoxelModel propCoffin() {
    VoxelModel m = make(24, 14, 32, false);
    B b{ m, 0xC0FFu };
    const u32 wood = rgb(98, 70, 50), lid = rgb(78, 56, 40), iron = rgb(70, 72, 80);
    const u32 dark = rgb(26, 22, 20);
    for (i32 z = 0; z < 32; ++z) {
        // Ширина: от 24 у изголовья до 16 в ногах.
        const i32 half = 12 - (z > 8 ? (z - 8) / 6 : 0);
        const i32 x0 = 12 - half, x1 = 11 + half;
        b.box(x0, 0, z, x1, 9, z, wood);
        if (z > 0 && z < 31) b.box(x0 + 1, 2, z, x1 - 1, 9, z, dark);
        // Крышка сдвинута на две клетки в сторону.
        const i32 lx0 = std::min(23, x0 + 2), lx1 = std::min(23, x1 + 2);
        if (z >= 2) b.box(lx0, 10, z, lx1, 12, z, lid);
    }
    for (i32 z : { 6, 16, 26 }) b.box(0, 13, z, 23, 13, z, iron);
    for (i32 z = 1; z < 31; z += 5) b.box(0, 4, z, 23, 4, z, shade(wood, 0.82f));
    return m;
}

/// Модель в мире ставится серединой сетки в середину блока. Вещь у
/// стены — полка, стойка, очаг, сундук — получает сетку во всю
/// глубину блока, а сама стоит у её края −Z: середина сетки — в
/// середине блока, спина — у стены (как у факела в скобе).
VoxelModel toWall(const VoxelModel& t) {
    const i32 depth = (i32)std::lround(1.f / VOXEL);
    if (t.sz >= depth) return t;
    VoxelModel m = make(t.sx, t.sy, depth, false);
    for (i32 y = 0; y < t.sy; ++y)
        for (i32 z = 0; z < t.sz; ++z)
            for (i32 x = 0; x < t.sx; ++x)
                if (t.solid(x, y, z)) m.set(x, y, z, t.at(x, y, z));
    return m;
}

struct PropModels {
    VoxelModel m[world::PROP_COUNT];
    PropModels() {
        using namespace world;
        m[PROP_TABLE - PROP_TABLE]     = propTable();
        m[PROP_CHAIR - PROP_TABLE]     = propChair();
        m[PROP_BENCH - PROP_TABLE]     = propBench();
        m[PROP_BED - PROP_TABLE]       = propBed();
        m[PROP_CHEST - PROP_TABLE]     = toWall(propChest());
        m[PROP_SHELF - PROP_TABLE]     = toWall(propShelf());
        m[PROP_BARREL - PROP_TABLE]    = propBarrel();
        m[PROP_CRATE - PROP_TABLE]     = propCrate();
        m[PROP_SACK - PROP_TABLE]      = propSack();
        m[PROP_BUCKET - PROP_TABLE]    = propBucket();
        m[PROP_HEARTH - PROP_TABLE]    = toWall(propHearth());
        m[PROP_BOOKS - PROP_TABLE]     = propBooks();
        m[PROP_DISHES - PROP_TABLE]    = propDishes();
        m[PROP_CANDLE - PROP_TABLE]    = propCandle();
        m[PROP_HERBS - PROP_TABLE]     = propHerbs();
        m[PROP_TOOL_RACK - PROP_TABLE] = toWall(propToolRack());
        m[PROP_SHEAF - PROP_TABLE]      = propSheaf();
        m[PROP_LOG_STACK - PROP_TABLE]  = toWall(propLogStack());
        m[PROP_ORE_BASKET - PROP_TABLE] = propOreBasket();
        m[PROP_PELTS - PROP_TABLE]      = toWall(propPelts());
        m[PROP_GRATE - PROP_TABLE]  = propGrate();
        m[PROP_CHAIN - PROP_TABLE]      = toWall(propChain());
        m[PROP_COBWEB - PROP_TABLE]     = propCobweb();
        m[PROP_BONES - PROP_TABLE]      = propBones();
        m[PROP_COFFIN - PROP_TABLE]     = propCoffin();
    }
};

} // namespace

const render::VoxelModel& propModel(u16 blockId) {
    static const PropModels models;
    static const VoxelModel none;
    return world::isPropBlock(blockId) ? models.m[blockId - world::PROP_TABLE] : none;
}

const render::VoxelModel& placedBlockModel(u16 blockId, i32 wall) {
    if (world::isPropBlock(blockId)) return propModel(blockId);
    if (blockId == world::TORCH && wall >= 0) return wallTorchModel();
    return itemModel(placedModelItem(blockId));
}

bool heldInHand(u16 itemId) {
    const ItemDef& d = items().get(itemId);
    if (!d.name) return false;
    return d.category == ItemCategory::Weapon || d.category == ItemCategory::Tool ||
           itemId == ITEM_TORCH;
}

bool heldUpright(u16 itemId) { return itemId == ITEM_TORCH; }

u16 placedModelItem(u16 blockId) {
    switch (blockId) {
        case world::TORCH:         return ITEM_TORCH;
        case world::WORKBENCH:     return ITEM_WORKBENCH;
        case world::ANVIL:         return ITEM_ANVIL;
        case world::ALCHEMY_TABLE: return ITEM_ALCHEMY_TABLE;
        case world::ENCHANT_ALTAR: return ITEM_ENCHANT_ALTAR;
        default:                   return ITEM_NONE;
    }
}

const render::VoxelModel& wallTorchModel() {
    static const VoxelModel m = wallTorch();
    return m;
}

namespace {

/// Коробка самой модели, а не её сетки, повёрнутая на четверть так же,
/// как модель в мире (flora.vert): x' = c·x + s·z, z' = −s·x + c·z.
/// Сетка у стенных вещей и факела в скобе — во всю глубину блока, а
/// сама модель — у одной стены.
void rotatedModelBox(const VoxelModel& m, i32 quarter, glm::vec3& lo, glm::vec3& hi) {
    glm::ivec3 a{ m.sx, m.sy, m.sz }, b{ -1 };
    for (i32 y = 0; y < m.sy; ++y)
        for (i32 z = 0; z < m.sz; ++z)
            for (i32 x = 0; x < m.sx; ++x)
                if (m.solid(x, y, z)) {
                    a = glm::min(a, glm::ivec3{ x, y, z });
                    b = glm::max(b, glm::ivec3{ x, y, z });
                }
    const f32 vs = m.voxelSize;
    const glm::vec2 l0{ ((f32)a.x - 0.5f * (f32)m.sx) * vs, ((f32)a.z - 0.5f * (f32)m.sz) * vs };
    const glm::vec2 l1{ ((f32)(b.x + 1) - 0.5f * (f32)m.sx) * vs, ((f32)(b.z + 1) - 0.5f * (f32)m.sz) * vs };
    static constexpr i32 CS[4][2] = { { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 } };
    const f32 c = (f32)CS[quarter & 3][0], sn = (f32)CS[quarter & 3][1];
    glm::vec2 r0{ 1e9f }, r1{ -1e9f };
    for (const glm::vec2 p : { l0, l1, glm::vec2{ l0.x, l1.y }, glm::vec2{ l1.x, l0.y } }) {
        const glm::vec2 q{ c * p.x + sn * p.y, -sn * p.x + c * p.y };
        r0 = glm::min(r0, q);
        r1 = glm::max(r1, q);
    }
    lo = { 0.5f + r0.x, (f32)a.y * vs,       0.5f + r0.y };
    hi = { 0.5f + r1.x, (f32)(b.y + 1) * vs, 0.5f + r1.y };
}

} // namespace

bool placedModelBox(u16 blockId, i32 quarter, glm::vec3& lo, glm::vec3& hi) {
    // Вещь интерьера — по своей модели и повороту (world::propQuarter):
    // лавка поперёк стены обводится поперёк.
    if (world::isPropBlock(blockId)) {
        rotatedModelBox(propModel(blockId), quarter < 0 ? 0 : quarter, lo, hi);
        return true;
    }
    const u16 item = placedModelItem(blockId);
    if (item == ITEM_NONE) return false;
    if (blockId != world::TORCH || quarter < 0) {
        const VoxelModel& m = itemModel(item);
        const glm::vec3 ext = glm::vec3((f32)m.sx, (f32)m.sy, (f32)m.sz) * m.voxelSize;
        lo = { 0.5f - ext.x * 0.5f, 0.f,   0.5f - ext.z * 0.5f };
        hi = { 0.5f + ext.x * 0.5f, ext.y, 0.5f + ext.z * 0.5f };
        return true;
    }
    // Факел на стене — коробка модели со скобой, у той стены, на
    // которой висит.
    rotatedModelBox(wallTorchModel(), quarter, lo, hi);
    return true;
}

const render::VoxelModel& itemModel(u16 itemId) {
    const ModelTable& t = table();
    return t.models[itemId < ITEM_MAX_DEFS ? itemId : 0];
}

bool hasOwnModel(u16 itemId) {
    return itemId < ITEM_MAX_DEFS && table().own[itemId] != 0;
}

} // namespace items
