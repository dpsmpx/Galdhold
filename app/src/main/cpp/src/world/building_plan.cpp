/**
 * @file building_plan.cpp
 * @brief Генератор структур: план строения и его укладка в чанк.
 */
// Генерация мира одинакова бит в бит на любой платформе (DECISIONS Р2):
// строгая плавающая точка — до всех включений (core/det_math.h).
#include "../core/det_math.h"
STRICT_FP_BEGIN
#include "building_plan.h"
#include "block_types.h"
#include "terrain.h"
#include "../content/identity.h"
#include <algorithm>
#include <cstdlib>
#include <unordered_map>
#include <utility>
#include <vector>

namespace world {
using namespace feat_util;

HouseShape houseShape(Household role, u64 key, const VillageMaterials& kit) {
    // Своего дома у хозяев общих построек нет — они живут в постройке
    // (3.2.6): их дом — её облик.
    if (role == Household::Innkeeper)   role = Household::Tavern;
    else if (role == Household::Master) role = Household::Workshop;
    HouseShape s;
    s.wall = kit.wall;
    s.post = kit.post;
    s.roof = kit.roof;
    // Навесы и плоская кровля — не из материала кровли: под соломой —
    // доска, под доской — бревно. Иначе плоский навес читался бы куском
    // ската, а не своей постройкой.
    s.trim  = kit.roof == PLANK ? WOOD : PLANK;
    // Цоколь, труба, парапет — камень, как фундамент
    // (docs/VILLAGE_STYLE_GUIDE.md, §1): кладка — материал уклада, и в
    // хлебной деревне её нет вовсе.
    s.stone = STONE;
    // Свой поток решений по ключу постройки, как у обстановки
    // (RAND_ID_INTERIOR): облик снаружи и вещи внутри не делят биты.
    const u64 roll = content::aspectOf(key, content::RAND_ID_HOUSE_SHAPE);
    auto bits = [roll](u32 at, u32 n) { return (u32)((roll >> at) & ((1u << n) - 1u)); };
    s.ridgeAlongLong = bits(0, 2) != 0;            // три дома из четырёх
    switch (role) {
        case Household::Elder:
            // Дом старосты виден издали: выше, вальма или двускат,
            // крыльцо на стойках, труба, фасад с двумя окнами.
            s.wallH = 5;
            s.roofForm  = bits(2, 2) != 0 ? RoofForm::Hip : RoofForm::Gable;
            s.porch = true;
            s.chimney = 1;
            s.chimneyLeft = bits(4, 1) != 0;
            s.frontWindows = 2;
            // Наверху — спальня, внизу — где принимают и пишут.
            s.upperFloor = true;
            s.stairLeft  = bits(9, 1) != 0;
            s.groundUse  = RoomUse::Day;
            s.upperUse   = RoomUse::Bedroom;
            break;
        case Household::Trader:
            // Лавка: навес во всю переднюю стену — под ним торгуют.
            s.wallH = 4 + (i32)bits(5, 1);
            s.awning = true;
            s.frontWindows = 2;
            break;
        case Household::Smith:
            // Кузня: каменный цоколь, навес горна у входа, широкая труба.
            s.plinthRows = 1;
            s.roofForm   = bits(2, 1) != 0 ? RoofForm::LeanTo : RoofForm::Gable;
            s.forge  = true;
            s.chimney = 2;
            s.chimneyLeft = bits(4, 1) != 0;
            break;
        case Household::Healer:
            // Знахарь: козырёк над дверью, светлый фасад, слуховое окно —
            // под крышей сушат травы.
            s.canopy = true;
            s.frontWindows = 2;
            s.gableVent = bits(6, 1) != 0;
            break;
        case Household::Guard:
            // Караульня: тяжёлый каменный низ в два-три ряда, плоская
            // кровля с зубцами — с неё смотрят на округу; у части —
            // труба: на посту греются.
            s.plinthRows = 2 + (i32)bits(7, 1);
            s.wallH = 4 + (i32)bits(5, 1);
            s.roofForm  = RoofForm::Flat;
            s.chimney = (i32)bits(8, 1);
            s.chimneyLeft = bits(4, 1) != 0;
            break;
        case Household::Woodcutter:
            // Лесоруб: сруб из бревна там, где стены дощатые, — дерева
            // у него вдоволь; кладку уклада роль не меняет. Труба.
            if (kit.wall == PLANK) s.wall = WOOD;
            s.roofForm = bits(2, 2) == 0 ? RoofForm::LeanTo : RoofForm::Gable;
            s.chimney = 1;
            s.chimneyLeft = bits(4, 1) != 0;
            break;
        case Household::Miner:
            // Рудокоп: каменный цоколь в ряд-два — камня у него вдоволь.
            s.plinthRows = 1 + (i32)bits(7, 1);
            s.roofForm = bits(2, 1) != 0 ? RoofForm::LeanTo : RoofForm::Gable;
            break;
        case Household::Hunter:
            s.roofForm   = bits(2, 1) != 0 ? RoofForm::LeanTo : RoofForm::Gable;
            s.canopy = bits(8, 1) != 0;
            break;
        case Household::Store:
            // Амбар: высокий, ворота в три блока, окон нет — только
            // слуховое во фронтоне; двускат или вальма, у части — цоколь.
            s.wallH = 5 + (i32)bits(5, 1);
            s.roofForm = bits(2, 2) == 0 ? RoofForm::Hip : RoofForm::Gable;
            s.plinthRows = (i32)bits(7, 1);
            s.ridgeAlongLong = true;
            s.doorWidth = 3;
            s.windows = false;
            s.frontWindows = 0;
            s.gableVent = true;
            break;
        case Household::Tavern:
            // Таверна видна с площади: самая высокая на улице, широкий
            // вход, два окна по фасаду, труба очага; перед входом —
            // крыльцо или навес, под которым сидят.
            s.wallH = 6;
            s.roofForm = bits(2, 2) == 0 ? RoofForm::Hip : RoofForm::Gable;
            s.doorWidth = 2;
            s.frontWindows = 2;
            s.porch  = bits(5, 1) != 0;
            s.awning = !s.porch;
            s.chimney = 2;
            s.chimneyLeft = bits(4, 1) != 0;
            s.gableVent = bits(6, 1) != 0;
            // Внизу — общий зал, наверху — комнаты для постояльцев.
            s.upperFloor = true;
            s.stairLeft  = bits(9, 1) != 0;
            s.upperUse   = RoomUse::Lodging;
            break;
        case Household::Workshop:
            // Мастерская: широкие двери — заносить заготовки, навес во
            // всю стену — работают под ним; цоколь, труба — не у всех.
            s.wallH = 4 + (i32)bits(5, 1);
            s.roofForm = bits(2, 1) != 0 ? RoofForm::LeanTo : RoofForm::Gable;
            s.doorWidth = 2;
            s.awning = true;
            s.plinthRows = (i32)bits(7, 1);
            s.chimney = (i32)bits(8, 1);
            s.chimneyLeft = bits(4, 1) != 0;
            break;
        case Household::Warehouse:
            // Склад: выше амбара и на каменном цоколе — добро держат
            // сухим; ворота в три блока, окон нет, кровля — вальма или
            // двускат со слуховым окном.
            s.wallH = 5 + (i32)bits(5, 1);
            s.plinthRows = 1;
            s.roofForm = bits(2, 2) == 0 ? RoofForm::Hip : RoofForm::Gable;
            s.doorWidth = 3;
            s.windows = false;
            s.frontWindows = 0;
            s.gableVent = true;
            // Наверху — второй ярус запасов.
            s.upperFloor = true;
            s.stairLeft  = bits(9, 1) != 0;
            s.upperUse   = RoomUse::Loft;
            break;
        case Household::Farmer:
        default:
            s.gableVent = bits(6, 1) != 0;
            break;
    }
    return s;
}

i32 houseFloorY(const FeatureContext& ctx, i32 wx, i32 wz, i32 w, i32 d) {
    return ctx.groundAt(-1, -1, wx + std::max(w, 4) / 2, wz + std::max(d, 4) / 2);
}

BuildingPlan housePlan(const FeatureContext& ctx, i32 wx, i32 wz, i32 w, i32 d, u32 rng,
                       Facing face, const HouseShape& sh)
{
    BuildingPlan plan;
    // Дом меньше четырёх блоков по стороне — это не дом, а будка: в
    // нём не разместить ни двери, ни окна.
    if (w < 4) w = 4;
    if (d < 4) d = 4;

    const i32 centerX = wx + w / 2, centerZ = wz + d / 2;
    // Земля — после рек (groundAt): долину, которую прорезала река,
    // генератор рельефа не видит, и дом на её склоне висел бы над
    // воздухом. Точечный запрос — тот же ответ у любого чанка.
    const i32 surf = houseFloorY(ctx, wx, wz, w, d);
    plan.floorY = surf;

    // ---- Фасад: свои оси ----
    //
    // a — вдоль передней стены (0..W-1), b — вглубь от неё (0 — передняя
    // стена, D-1 — задняя, отрицательные — перед домом). Так крыльцо,
    // навес и односкат пишутся один раз на все четыре стороны света.
    const bool alongX = (face == Facing::NegZ || face == Facing::PosZ);
    const i32 W = alongX ? w : d, D = alongX ? d : w;

    // ---- Этажи ----
    //
    // Второй этаж — над нижним в три блока высотой (настил на surf + 3,
    // пол наверху — surf + 4) и в три блока сам: стены в семь рядов.
    // Лестница — три ступени вдоль задней стены и площадка на уровне
    // настила; ей нужны четыре клетки вдоль фасада, а комнате перед ней
    // — две вглубь. Участок теснее — дом в один этаж, как у всех.
    const bool twoFloors = sh.upperFloor && W >= 6 && D >= 5;
    constexpr i32 STOREY = 4;           // нижний этаж и настил над ним
    const i32 H = std::max(twoFloors ? 2 * STOREY - 1 : sh.wallH, 3);
    const i32 top = surf + H - 1;       // верхний ряд стены
    const i32 y0  = surf + H;           // первый ряд кровли
    // Навесы и крыльцо — у нижнего этажа, а не под кровлей второго.
    const i32 frontTop = twoFloors ? surf + STOREY - 1 : top;
    auto at = [&](i32 a, i32 b) -> glm::ivec2 {
        switch (face) {
            case Facing::NegZ: return { wx + a,         wz + b };
            case Facing::PosZ: return { wx + a,         wz + d - 1 - b };
            case Facing::NegX: return { wx + b,         wz + a };
            default:           return { wx + w - 1 - b, wz + a };
        }
    };
    // Коробка в осях фасада, ряды y0..y1.
    auto box = [&](i32 a0, i32 b0, i32 a1, i32 b1, i32 ya, i32 yb, u16 block) {
        const glm::ivec2 p = at(a0, b0), q = at(a1, b1);
        plan.fill({ std::min(p.x, q.x), ya, std::min(p.y, q.y) },
                  { std::max(p.x, q.x), yb, std::max(p.y, q.y) }, block);
    };
    auto levelBox = [&](i32 a0, i32 b0, i32 a1, i32 b1) {
        const glm::ivec2 p = at(a0, b0), q = at(a1, b1);
        plan.level(std::min(p.x, q.x), std::min(p.y, q.y), std::max(p.x, q.x), std::max(p.y, q.y), surf, STONE);
    };

    // Дверь — в стене, обращённой к центру деревни; место — то же, что у
    // участка (villagePlots). Угол занят стойкой — дверь туда не встаёт.
    const i32 door = alongX ? 1 + (i32)(rng % (u32)(w - 2)) : 1 + (i32)((rng >> 8) % (u32)(d - 2));

    // ---- Земля и фундамент ----
    //
    // Под домом с каймой земля ровняется по полу: высокое срезается, а
    // низкое подсыпается КАМНЕМ до самой земли в каждом столбце —
    // цоколь, а не земляная насыпь (docs/VILLAGE_STYLE_GUIDE.md, §3.2).
    // Перед дверью — мощёная площадка в два ряда: дорожка от двери идёт
    // по ней два шага прямо (stampVillage), и её не засыпает и не
    // срезает выравнивание. Перед домом с крыльцом, навесом или горном
    // ровная площадка — во всю их ширину. Ровняется ДО фундамента:
    // иначе земля легла бы на его камень.
    plan.level(wx - 1, wz - 1, wx + w, wz + d, surf, STONE);
    if (sh.porch || sh.awning || sh.forge) levelBox(0, -2, W - 1, -1);
    {
        const i32 a0 = std::max(0, door - 1), a1 = std::min(W - 1, door + 1);
        levelBox(a0, -3, a1, -2);
        box(a0, -3, a1, -2, surf - 1, surf - 1, STONE);
    }
    plan.fill({ wx - 1, surf - 1, wz - 1 }, { wx + w, surf - 1, wz + d }, STONE);

    // ---- Стены ----
    box(0, 0, W - 1, 0, surf, top, sh.wall);
    box(0, D - 1, W - 1, D - 1, surf, top, sh.wall);
    box(0, 0, 0, D - 1, surf, top, sh.wall);
    box(W - 1, 0, W - 1, D - 1, surf, top, sh.wall);
    box(1, 1, W - 2, D - 2, surf, top, AIR);
    // Цоколь — нижние ряды стен из камня: тяжёлое внизу.
    if (sh.plinthRows > 0) {
        const i32 py = surf + std::min(sh.plinthRows, H - 2) - 1;
        box(0, 0, W - 1, 0, surf, py, sh.stone);
        box(0, D - 1, W - 1, D - 1, surf, py, sh.stone);
        box(0, 0, 0, D - 1, surf, py, sh.stone);
        box(W - 1, 0, W - 1, D - 1, surf, py, sh.stone);
    }
    // Угловые стойки держат силуэт; над цоколем — до верха стены.
    const i32 postFrom = surf + (sh.plinthRows > 0 ? std::min(sh.plinthRows, H - 2) : 0);
    for (const i32 a : { 0, W - 1 })
        for (const i32 b : { 0, D - 1 }) box(a, b, a, b, postFrom, top, sh.post);

    // ---- Второй этаж: настил и лестница ----
    //
    // Ступени — сплошные, из настила, по блоку вверх на клетку: на блок
    // тело поднимается само (шаг вверх), а голова над ступенью уходит
    // выше настила — над ступенями в нём проём, иначе она упрётся. Площадка — клетка настила за третьей
    // ступенью; с неё — в верхнюю комнату. Клетка перед первой ступенью
    // в нижней комнате — свободный проход (Room::exit).
    const i32 stairDir = sh.stairLeft ? 1 : -1;
    const i32 stairA0  = sh.stairLeft ? 1 : W - 2;
    auto stepA = [&](i32 k) { return stairA0 + k * stairDir; };
    if (twoFloors) {
        const i32 deck = surf + STOREY - 1;
        box(1, 1, W - 2, D - 2, deck, deck, sh.trim);
        for (i32 k = 0; k < 3; ++k) {
            box(stepA(k), D - 2, stepA(k), D - 2, surf, surf + k, sh.trim);
            box(stepA(k), D - 2, stepA(k), D - 2, deck, deck, AIR);
        }
    }

    // ---- Проёмы ----
    {
        // Широкий проём сдвигается от угла, а не обрезается: ворота
        // амбара всегда в полную ширину, и дверь участка — в них.
        const i32 dw = std::clamp(sh.doorWidth, 1, std::max(1, W - 2));
        const i32 a0 = std::clamp(door - dw / 2, 1, std::max(1, W - 1 - dw));
        const i32 a1 = std::min(W - 2, a0 + dw - 1);
        const i32 dh = sh.doorWidth >= 3 ? std::min(3, H - 1) : 2;    // ворота выше двери
        box(a0, 0, a1, 0, surf, surf + dh - 1, AIR);
    }
    // Окна — на уровне глаз каждого этажа. Боковое окно у трубы не
    // ставится: её камень лёг бы вплотную к стеклу.
    i32 frontWin[2] = { -1, -1 };
    if (sh.windows && sh.frontWindows == 1) frontWin[0] = W / 2;
    if (sh.windows && sh.frontWindows >= 2) {
        frontWin[0] = std::max(1, W / 3);
        frontWin[1] = std::min(W - 2, W - 1 - W / 3);
    }
    const bool chimLeft = sh.chimney > 0 && sh.chimneyLeft, chimRight = sh.chimney > 0 && !sh.chimneyLeft;
    for (i32 floor = 0; floor < (twoFloors ? 2 : 1) && sh.windows; ++floor) {
        const i32 eye = surf + 2 + floor * STOREY;
        if (!chimLeft)  box(0, D / 2, 0, D / 2, eye, eye, GLASS);
        if (!chimRight) box(W - 1, D / 2, W - 1, D / 2, eye, eye, GLASS);
        // Внизу у задней стены — лестница: окно на высоте третьей
        // ступени заслонено ею, его нет.
        if (!(twoFloors && floor == 0 && W / 2 == stepA(2))) box(W / 2, D - 1, W / 2, D - 1, eye, eye, GLASS);
        for (const i32 a : frontWin)
            if (a >= 0) box(a, 0, a, 0, eye, eye, GLASS);
    }

    // ---- Кровля ----
    //
    // Плоская нашлёпка сверху читалась кустом, а не крышей: скат и
    // делает дом домом. Скаты обязаны СОЙТИСЬ — уровень, на котором
    // стороны сошлись, закрывается целиком, иначе вдоль конька щель.
    // Под скатом — воздух, иначе чердак зальётся соломой; торцы под
    // двускатом — стена (фронтон), а не дыра на чердак.
    i32 roofTop = y0;
    switch (sh.roofForm) {
        case RoofForm::Gable: {
            const bool ridgeZ = sh.ridgeAlongLong ? (w <= d) : (w > d);   // конёк вдоль Z
            const i32 span = ridgeZ ? w : d;
            auto row = [&](i32 y, i32 t0, i32 t1, u16 block) {
                if (ridgeZ) plan.fill({ wx + t0, y, wz - 1 }, { wx + t1, y, wz + d }, block);
                else        plan.fill({ wx - 1, y, wz + t0 }, { wx + w, y, wz + t1 }, block);
            };
            auto gables = [&](i32 y, i32 t0, i32 t1, u16 block) {
                if (t0 > t1) return;
                if (ridgeZ) {
                    plan.fill({ wx + t0, y, wz },         { wx + t1, y, wz },         block);
                    plan.fill({ wx + t0, y, wz + d - 1 }, { wx + t1, y, wz + d - 1 }, block);
                } else {
                    plan.fill({ wx,         y, wz + t0 }, { wx,         y, wz + t1 }, block);
                    plan.fill({ wx + w - 1, y, wz + t0 }, { wx + w - 1, y, wz + t1 }, block);
                }
            };
            for (i32 lvl = 0; ; ++lvl) {
                const i32 y = y0 + lvl;
                const i32 lo = lvl - 1, hi = span - lvl;          // -1 даёт свес
                roofTop = y;
                if (lo >= hi - 1) { row(y, lo, hi, sh.roof); break; }
                row(y, lo, lo, sh.roof);
                row(y, hi, hi, sh.roof);
                row(y, lo + 1, hi - 1, AIR);
                gables(y, lo + 1, hi - 1, sh.wall);
                // Слуховое окно — посреди фронтона, на втором уровне.
                if (sh.gableVent && lvl == 1) {
                    const i32 t = (span - 1) / 2;
                    if (t >= lo + 1 && t <= hi - 1) {
                        if (ridgeZ) plan.put({ wx + t, y, wz }, GLASS);
                        else        plan.put({ wx, y, wz + t }, GLASS);
                    }
                }
            }
            break;
        }
        case RoofForm::Hip: {
            // Вальма: каждый уровень — кольцо на блок уже с четырёх
            // сторон; сошлись — конёк.
            for (i32 lvl = 0; ; ++lvl) {
                const i32 y = y0 + lvl;
                const i32 x0 = wx - 1 + lvl, x1 = wx + w - lvl;
                const i32 z0 = wz - 1 + lvl, z1 = wz + d - lvl;
                roofTop = y;
                if (x1 - x0 <= 1 || z1 - z0 <= 1) {
                    plan.fill({ x0, y, z0 }, { std::max(x0, x1), y, std::max(z0, z1) }, sh.roof);
                    break;
                }
                plan.fill({ x0, y, z0 }, { x1, y, z1 }, sh.roof);
                plan.fill({ x0 + 1, y, z0 + 1 }, { x1 - 1, y, z1 - 1 }, AIR);
            }
            break;
        }
        case RoofForm::LeanTo: {
            // Односкат: низ — над дверью, подъём — блок на два вглубь;
            // боковые и задняя стены доходят до ската.
            auto rise = [&](i32 b) { return y0 + (b + 1) / 2; };
            for (i32 b = -1; b <= D; ++b) {
                const i32 y = rise(b);
                roofTop = std::max(roofTop, y);
                box(-1, b, W, b, y, y, sh.roof);
                if (b < 0 || b > D - 1 || y <= y0) continue;
                box(0, b, 0, b, y0, y - 1, sh.wall);
                box(W - 1, b, W - 1, b, y0, y - 1, sh.wall);
                if (b == D - 1) box(0, b, W - 1, b, y0, y - 1, sh.wall);
                else if (b > 0 && W > 2) box(1, b, W - 2, b, y0, y - 1, AIR);
            }
            break;
        }
        case RoofForm::Flat: {
            // Плоская кровля — настил; по краю — зубчатый парапет.
            plan.fill({ wx, y0, wz }, { wx + w - 1, y0, wz + d - 1 }, sh.trim);
            const i32 py = y0 + 1;
            for (i32 x = wx; x < wx + w; ++x)
                for (const i32 z : { wz, wz + d - 1 })
                    if (((x + z) & 1) == 0 || x == wx || x == wx + w - 1) plan.put({ x, py, z }, sh.stone);
            for (i32 z = wz + 1; z < wz + d - 1; ++z)
                for (const i32 x : { wx, wx + w - 1 })
                    if (((x + z) & 1) == 0) plan.put({ x, py, z }, sh.stone);
            roofTop = py;
            break;
        }
    }

    // ---- Перед домом ----
    if (sh.porch) {
        // Крыльцо: настил, две стойки, навес под свесом кровли.
        const i32 a0 = std::max(0, door - 2), a1 = std::min(W - 1, door + 2);
        box(a0, -2, a1, -1, surf - 1, surf - 1, sh.trim);
        box(a0, -2, a0, -2, surf, frontTop - 1, sh.post);
        box(a1, -2, a1, -2, surf, frontTop - 1, sh.post);
        box(a0, -2, a1, -1, frontTop, frontTop, sh.trim);
    }
    if (sh.awning) {
        // Навес лавки: во всю переднюю стену, на крайних стойках.
        box(0, -2, 0, -2, surf, frontTop - 1, sh.post);
        box(W - 1, -2, W - 1, -2, surf, frontTop - 1, sh.post);
        box(0, -2, W - 1, -1, frontTop, frontTop, sh.trim);
    }
    if (sh.forge) {
        // Горн под навесом — по ту сторону от двери.
        const bool right = door < W / 2;
        const i32 a0 = right ? std::max(door + 2, W / 2) : 0;
        const i32 a1 = right ? W - 1 : std::min(door - 2, W / 2 - 1);
        // На узком фасаде горн — в клетку шириной: кузня без горна не
        // кузня.
        if (a1 >= a0) {
            box(a0, -2, a1, -1, surf - 1, surf - 1, sh.stone);
            box(right ? a1 : a0, -2, right ? a1 : a0, -2, surf, frontTop - 1, sh.post);
            box(a0, -2, a1, -1, frontTop, frontTop, sh.trim);
        }
    }
    if (sh.canopy) {
        // Козырёк над дверью — сразу над проёмом, но не перед окном: оно
        // на той же высоте.
        for (i32 a = std::max(0, door - 1); a <= std::min(W - 1, door + 1); ++a)
            if (a != frontWin[0] && a != frontWin[1]) box(a, -1, a, -1, surf + 2, surf + 2, sh.trim);
    }
    if (sh.chimney > 0) {
        // Труба — снаружи боковой стены, в задней половине, выше кровли.
        const i32 a = sh.chimneyLeft ? -1 : W;
        const i32 b0 = std::min(D / 2, D - 1), b1 = std::min(b0 + sh.chimney - 1, D - 1);
        box(a, b0, a, b1, surf, roofTop + 1, sh.stone);
        const glm::ivec2 c = at(a, b0);
        plan.smoke.push_back({ c.x, roofTop + 2, c.y });
    }

    // Фонарь под потолком каждого этажа. Раньше здесь лежала лужа ЛАВЫ.
    plan.put({ centerX, top, centerZ }, LANTERN);
    if (twoFloors) plan.put({ centerX, surf + STOREY - 2, centerZ }, LANTERN);

    // ---- Комнаты ----
    //
    // Прямоугольник пола в осях фасада — в мировые клетки. Дверь и
    // второй проход — клетки пола внутри прямоугольника.
    // Сторона комнаты к задней стене в мировых осях — у двухэтажного
    // дома там лестница, а не стена (Room::open).
    u8 backOpen = ROOM_OPEN_POS_Z;
    switch (face) {
        case Facing::NegZ: backOpen = ROOM_OPEN_POS_Z; break;
        case Facing::PosZ: backOpen = ROOM_OPEN_NEG_Z; break;
        case Facing::NegX: backOpen = ROOM_OPEN_POS_X; break;
        default:           backOpen = ROOM_OPEN_NEG_X; break;
    }
    auto room = [&](i32 a0, i32 b0, i32 a1, i32 b1, i32 floorY, glm::ivec2 doorAB, RoomUse use,
                    const glm::ivec2* exitAB, u8 open) {
        const glm::ivec2 p = at(a0, b0), q = at(a1, b1), dc = at(doorAB.x, doorAB.y);
        PlanRoom r;
        r.room.x = std::min(p.x, q.x);
        r.room.z = std::min(p.y, q.y);
        r.room.w = std::abs(p.x - q.x) + 1;
        r.room.d = std::abs(p.y - q.y) + 1;
        r.room.floorY = floorY;
        r.room.doorX = dc.x;
        r.room.doorZ = dc.y;
        if (exitAB) {
            const glm::ivec2 e = at(exitAB->x, exitAB->y);
            r.room.exit = true;
            r.room.exitX = e.x;
            r.room.exitZ = e.y;
        }
        r.room.open = open;
        r.use = use;
        plan.rooms.push_back(r);
    };
    if (!twoFloors) {
        room(1, 1, W - 2, D - 2, surf, { door, 1 }, RoomUse::Whole, nullptr, 0);
    } else {
        // Внизу — без ряда у задней стены: там лестница; клетка перед
        // первой ступенью свободна. Наверху — тот же прямоугольник, вход —
        // с площадки.
        const glm::ivec2 foot{ stepA(0), D - 3 };
        room(1, 1, W - 2, D - 3, surf, { door, 1 }, sh.groundUse, &foot, backOpen);
        room(1, 1, W - 2, D - 3, surf + STOREY, { stepA(3), D - 3 }, sh.upperUse, nullptr, backOpen);
    }
    return plan;
}

YardKit yardOf(Household role, VillageStyle style, u32 rng) {
    YardKit k;
    auto add = [&](YardItem item, i32 u, i32 v, bool alongX = true) {
        if (k.count < 4) k.pieces[k.count++] = { item, u, v, alongX };
    };
    // Что во дворе — по ремеслу: дрова у того, кто топит и рубит, стог
    // и грядка у того, кто растит, сушильня у охотника, коновязь у
    // стражи и у таверны. Сторона ряда — по зерну двора, чтобы два
    // двора одной роли не были копией друг друга.
    const bool alt = (rng >> 3) & 1u;
    switch (role) {
        case Household::Farmer:
            add(YardItem::Garden, 0, 0);
            add(YardItem::Haystack, 3, 3);
            break;
        case Household::Woodcutter:
            add(YardItem::Woodpile, 0, 0, true);
            add(YardItem::Woodpile, 0, 2, true);
            if (style == VillageStyle::Woodland) add(YardItem::Woodpile, 0, 4, true);
            break;
        case Household::Hunter:
            add(YardItem::DryingRack, 1, 1, true);
            if (style == VillageStyle::Woodland) add(YardItem::Woodpile, 0, 4, true);
            break;
        case Household::Healer:
            add(YardItem::Garden, alt ? 2 : 0, 0);
            if (style == VillageStyle::Farmstead) add(YardItem::Haystack, alt ? 0 : 3, 3);
            break;
        case Household::Smith:
            // Горн — у входа (houseShape); во дворе — топливо для него.
            add(YardItem::Woodpile, 0, 0, alt);
            add(YardItem::Woodpile, alt ? 0 : 2, alt ? 2 : 0, alt);
            break;
        case Household::Guard:
            add(YardItem::HitchingRail, 0, alt ? 4 : 0, true);
            if (style == VillageStyle::Garrison) add(YardItem::HitchingRail, 0, alt ? 1 : 3, true);
            break;
        case Household::Elder:
            // Огород за изгородью: изгородь — по краю двора, грядка —
            // внутри неё.
            add(YardItem::Fence, 0, 0);
            add(YardItem::Garden, 1, 1);
            break;
        case Household::Trader:
            add(YardItem::Woodpile, 0, 4, true);
            k.sign = true;
            break;
        case Household::Store:
        case Household::Warehouse:
            add(YardItem::Haystack, 0, 0);
            add(YardItem::Woodpile, alt ? 2 : 0, 4, true);
            break;
        case Household::Tavern:
            add(YardItem::HitchingRail, 0, 0, true);
            add(YardItem::Woodpile, 0, 4, true);
            k.sign = true;
            break;
        case Household::Workshop:
            add(YardItem::Woodpile, 0, 0, true);
            add(YardItem::Woodpile, 0, 2, true);
            break;
        default:   // рудокоп: двор за изгородью
            add(YardItem::Fence, 0, 0);
            break;
    }
    return k;
}

bool yardOnWalk(const YardPiece& y, i32 wx, i32 wz, const std::vector<glm::ivec2>& walk) {
    auto hits = [&](i32 x0, i32 z0, i32 w, i32 d) {
        for (const glm::ivec2& c : walk)
            if (c.x >= x0 && c.x < x0 + w && c.y >= z0 && c.y < z0 + d) return true;
        return false;
    };
    auto line = [&](i32 n) { return y.alongX ? hits(wx, wz, n, 1) : hits(wx, wz, 1, n); };
    switch (y.item) {
        case YardItem::Garden:       return hits(wx, wz, 3, 3);
        case YardItem::Haystack:     return hits(wx, wz, 2, 2);
        case YardItem::Woodpile:
        case YardItem::DryingRack:   return line(3);
        case YardItem::HitchingRail: return line(4);
        case YardItem::Fence:        return hits(wx, wz, 5, 1) || hits(wx, wz, 1, 5);
    }
    return false;
}

VillageHouse villageHouse(const FeatureContext& ctx, const VillageSite& v, i32 sx, i32 sz,
                          const VillagePlot& plot, u32 index,
                          const std::vector<Household>& roster, const i32 owner[]) {
    VillageHouse h;
    // Облик — по хозяину и ключу дома (houseShape): кузня, лавка,
    // караульня и амбар видны снаружи, а не только с порога.
    h.role = houseRole(roster, owner[index]);
    h.key = houseKey(ctx.seed, sx, sz, index);
    h.plan = housePlan(ctx, plot.x, plot.z, plot.w, plot.d, v.seed + index * 31u, plot.face,
                       houseShape(h.role, h.key, villageMaterialsOf(v.style)));
    return h;
}

const std::vector<glm::ivec3>& villageChimneys(i32 sx, i32 sz, u64 worldSeed,
                                               const TerrainGenerator& terrain) {
    // Дым спрашивают каждый кадр, а план дома — сотни действий: трубы
    // деревни считаются один раз. Земля под домом — точечными запросами
    // (FeatureContext без карт чанка): ответ тот же, что у генерации.
    struct Cache {
        u64 seed = 0;
        std::unordered_map<u64, std::vector<glm::ivec3>> cells;
    };
    thread_local Cache cache;
    if (cache.seed != worldSeed || cache.cells.size() > 256) {
        cache.cells.clear();
        cache.seed = worldSeed;
    }
    const u64 key = ((u64)(u32)sx << 32) | (u64)(u32)sz;
    if (auto it = cache.cells.find(key); it != cache.cells.end()) return it->second;
    std::vector<glm::ivec3> out;
    const VillageSite v = villageAt(sx, sz, worldSeed, &terrain);
    if (v.exists) {
        const FeatureContext ctx{ &terrain, worldSeed };
        VillagePlot plots[VILLAGE_PLOTS_MAX];
        const u32 n = villagePlots(v, terrain, worldSeed, plots);
        std::vector<Household> roster;
        villageRoster(v, sx, sz, worldSeed, roster);
        i32 owner[VILLAGE_PLOTS_MAX];
        houseOwners(v, n, roster, owner);
        for (u32 i = 0; i < n; ++i) {
            if (!plots[i].built) continue;
            const VillageHouse h = villageHouse(ctx, v, sx, sz, plots[i], i, roster, owner);
            out.insert(out.end(), h.plan.smoke.begin(), h.plan.smoke.end());
        }
    }
    return cache.cells.emplace(key, std::move(out)).first->second;
}

void stampPlan(Chunk& c, const FeatureContext& ctx, const BuildingPlan& plan) {
    // Только своя часть: план обходится в пересечении с чанком, а
    // соседний чанк положит свою.
    const i32 bx0 = c.coord.x * CHUNK_SIZE, bx1 = bx0 + CHUNK_SIZE - 1;
    const i32 bz0 = c.coord.z * CHUNK_SIZE, bz1 = bz0 + CHUNK_SIZE - 1;
    for (const PlanOp& op : plan.ops) {
        const i32 x0 = std::max(op.lo.x, bx0), x1 = std::min(op.hi.x, bx1);
        const i32 z0 = std::max(op.lo.z, bz0), z1 = std::min(op.hi.z, bz1);
        if (x0 > x1 || z0 > z1) continue;
        switch (op.kind) {
            case PlanOp::Kind::Level: {
                const i32 y = op.lo.y;
                for (i32 z = z0; z <= z1; ++z)
                    for (i32 x = x0; x <= x1; ++x) {
                        // Земля после рек — по карте своего чанка.
                        const i32 sh = ctx.groundAt(x - bx0, z - bz0, x, z);
                        const u16 under = op.block ? op.block : (u16)DIRT;
                        for (i32 yy = y; yy < sh; ++yy) putWorld(c, x, yy, z, AIR, true);
                        for (i32 yy = sh; yy < y; ++yy) putWorld(c, x, yy, z, under, true);
                        // Цоколь стоит на твёрдом: пещеру, подошедшую под
                        // самую землю (их вырезают до построек), под ним
                        // засыпают на несколько блоков вглубь — иначе дом
                        // стоял бы на корке в блок над пустотой.
                        if (op.block)
                            for (i32 yy = std::max(1, y - 5); yy < std::min(sh, y); ++yy) {
                                const u16 b = getWorld(c, x, yy, z);
                                if (b == AIR || b == WATER) putWorld(c, x, yy, z, under, true);
                            }
                    }
                break;
            }
            case PlanOp::Kind::Fill:
            case PlanOp::Kind::FillAir: {
                const bool over = op.kind == PlanOp::Kind::Fill;
                for (i32 y = op.lo.y; y <= op.hi.y; ++y)
                    for (i32 z = z0; z <= z1; ++z)
                        for (i32 x = x0; x <= x1; ++x) putWorld(c, x, y, z, op.block, over);
                break;
            }
            case PlanOp::Kind::Masonry: {
                for (i32 y = op.lo.y; y <= op.hi.y; ++y)
                    for (i32 z = z0; z <= z1; ++z)
                        for (i32 x = x0; x <= x1; ++x) {
                            const bool spot = feat_util::hashXYZ(x, y, z, op.salt) % 100u < op.altPct;
                            putWorld(c, x, y, z, spot ? op.alt : op.block, true);
                        }
                break;
            }
        }
    }
}

} // namespace world
