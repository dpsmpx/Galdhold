/**
 * @file mob_rigs.cpp
 * @brief Оснастка мобов: описание модели по видам.
 */
#include "mob_rigs.h"
#include "beast_rig.h"
#include "humanoid_rig.h"
#include "../mobs/mob_def.h"
#include "../render/voxel_model.h"
#include <array>

namespace mobs {

namespace {

using entity::BeastSpec;
using entity::Coat;
using entity::Face;
using entity::Feet;
using entity::HumanoidSpec;
using entity::Look;
using entity::Part;
using entity::PartRole;
using entity::Rig;

constexpr u32 rgba(u8 r, u8 g, u8 b) {
    return ((u32)r << 24) | ((u32)g << 16) | ((u32)b << 8) | 0xFFu;
}

// ============================================================
// Описания моделей
// ============================================================
//
// Раньше вид описывался плоским списком из девяти коробок со
// смещениями от начала сущности. Слоты были зашиты — тело, голова,
// четыре ноги, хвост, две руки, — и ничего сверх этого выразить было
// нельзя: ни уха, ни морды, ни рога. Звери отличались друг от друга
// цветом и размерами параллелепипеда, и только.
//
// Здесь вид описывается тем, что он ЕСТЬ: зверь, двуногий или комок.
// Приметы — уши, морда, рога, хвост — часть описания, а не
// недостающий слот.
//
// Рост во всех описаниях равен `bodyHeight` из MobDef, то есть
// высоте коллайдера. Это не совпадение и не аккуратность: сборщик
// ставит голову так, чтобы макушка пришлась ровно на заданный рост.
// Раньше они расходились — у Каменного стража модель была 4.35 при
// коллайдере 3.40, почти на метр выше, чем то, во что попадают.

Rig sheepRig(const MobDef& def) {
    BeastSpec s;
    s.height     = def.bodyHeight;
    s.bodyLength = 1.05f;
    s.bodyWidth  = 0.72f;
    s.bodyDepth  = 0.62f;
    s.legLength  = 0.42f;
    s.legThick   = 0.17f;
    s.headSize   = 0.42f;
    s.headWidth  = 0.36f;
    // Висячие уши и короткая морда — овца читается по ним даже
    // издали, когда шерсть неотличима от любой другой белой коробки.
    s.earSize    = 0.20f;
    s.earLean    = -1.15f;
    s.snoutLen   = 0.16f;
    s.tailLength = 0.16f;
    s.tailThick  = 0.13f;
    s.bodyColor   = rgba(226, 226, 220);
    s.headColor   = rgba(202, 202, 196);
    s.legColor    = rgba(120, 120, 115);
    s.accentColor = rgba(60, 58, 56);
    // Руно клочьями и тёмные копытца: белая коробка на ногах иначе
    // неотличима от любой другой белой коробки.
    s.look = Look{ Face::Beast, Coat::Wool, Feet::Hooves };
    s.look.mark      = rgba(242, 240, 232);
    s.look.feetColor = rgba(48, 44, 42);
    return entity::beastRig(s);
}

Rig cowRig(const MobDef& def) {
    BeastSpec s;
    s.height     = def.bodyHeight;
    s.bodyLength = 1.30f;
    s.bodyWidth  = 0.80f;
    s.bodyDepth  = 0.72f;
    s.legLength  = 0.52f;
    s.legThick   = 0.20f;
    s.headSize   = 0.46f;
    s.headWidth  = 0.42f;
    s.earSize    = 0.16f;
    s.earLean    = -0.5f;        // уши в стороны, не висят
    s.snoutLen   = 0.22f;
    s.hornLen    = 0.20f;        // ради рогов всё и затевалось
    s.tailLength = 0.55f;
    s.tailThick  = 0.09f;
    s.tailLift   = -0.35f;       // хвост свисает
    s.bodyColor   = rgba(84, 62, 42);
    s.headColor   = rgba(230, 230, 220);
    s.legColor    = rgba(60, 45, 30);
    s.accentColor = rgba(232, 226, 200);
    // Пегая: крупные белые пятна по бурому, чёрные копыта и кисть на
    // хвосте.
    s.look = Look{ Face::Beast, Coat::Patched, Feet::Hooves };
    s.look.mark      = rgba(236, 232, 222);
    s.look.feetColor = rgba(34, 28, 24);
    s.look.tailTip   = rgba(40, 30, 22);
    return entity::beastRig(s);
}

Rig chickenRig(const MobDef& def) {
    BeastSpec s;
    s.height     = def.bodyHeight;
    s.bodyLength = 0.46f;
    s.bodyWidth  = 0.32f;
    s.bodyDepth  = 0.34f;
    s.legLength  = 0.22f;
    s.legThick   = 0.055f;
    s.legPairs   = 1;            // птица
    s.headSize   = 0.22f;
    s.headWidth  = 0.20f;
    s.snoutLen   = 0.11f;        // клюв
    s.tailLength = 0.16f;
    s.tailThick  = 0.16f;
    s.tailLift   = 0.55f;        // хвост торчком
    s.bodyColor   = rgba(242, 242, 242);
    s.headColor   = rgba(248, 248, 248);
    s.legColor    = rgba(222, 142, 24);
    s.accentColor = rgba(230, 150, 30);
    // Красный гребешок — первое, по чему узнают курицу.
    s.look = Look{ Face::Bird, Coat::Plain, Feet::Talons };
    s.look.mark      = rgba(214, 38, 38);
    s.look.feetColor = rgba(196, 116, 18);
    return entity::beastRig(s);
}

Rig wolfRig(const MobDef& def) {
    BeastSpec s;
    s.height     = def.bodyHeight;
    s.bodyLength = 1.15f;
    s.bodyWidth  = 0.52f;
    s.bodyDepth  = 0.48f;
    s.legLength  = 0.44f;
    s.legThick   = 0.14f;
    s.headSize   = 0.36f;
    s.headWidth  = 0.32f;
    // Уши торчком и длинная морда — ровно то, чем волк отличается от
    // овцы, когда обе коробка на четырёх ногах.
    s.earSize    = 0.17f;
    s.earLean    = 0.25f;
    s.snoutLen   = 0.26f;
    s.tailLength = 0.42f;
    s.tailThick  = 0.15f;
    s.tailLift   = -0.25f;
    s.bodyColor   = rgba(82, 82, 92);
    s.headColor   = rgba(72, 72, 82);
    s.legColor    = rgba(52, 52, 62);
    s.accentColor = rgba(40, 40, 46);
    // Тёмный хребет над светлым брюхом, лапы, светлый кончик хвоста и
    // жёлтые глаза: волк в сумерках — это прежде всего взгляд.
    s.look = Look{ Face::Beast, Coat::Ridge, Feet::Paws };
    s.look.eye       = rgba(236, 196, 60);
    s.look.mark      = rgba(58, 58, 66);
    s.look.feetColor = rgba(38, 38, 44);
    s.look.tailTip   = rgba(170, 170, 176);
    return entity::beastRig(s);
}

/// Кабан. Раньше он строился оснасткой ВОЛКА — теми же цветами, ушами
/// и мордой, — и отличался от волка только ростом: «отличается
/// мастью» было написано в комментарии, а в коде масть не менялась.
Rig boarRig(const MobDef& def) {
    BeastSpec s;
    s.height     = def.bodyHeight;
    s.bodyLength = 1.20f;
    s.bodyWidth  = 0.66f;
    s.bodyDepth  = 0.62f;
    s.legLength  = 0.34f;
    s.legThick   = 0.16f;
    s.headSize   = 0.44f;
    s.headWidth  = 0.42f;
    // Уши торчком, но короткие; рыло — широкий пятачок; клыки
    // вбок — рогами, только короткими и белыми.
    s.earSize    = 0.12f;
    s.earLean    = 0.35f;
    s.snoutLen   = 0.20f;
    s.hornLen    = 0.10f;
    s.tailLength = 0.18f;
    s.tailThick  = 0.06f;
    s.tailLift   = -0.6f;
    s.bodyColor   = rgba(92, 66, 48);
    s.headColor   = rgba(84, 60, 44);
    s.legColor    = rgba(62, 44, 32);
    s.accentColor = rgba(232, 222, 196);
    s.snoutColor  = rgba(112, 80, 62);
    s.look = Look{ Face::Beast, Coat::Ridge, Feet::Hooves };
    s.look.eye       = rgba(28, 18, 14);
    s.look.mark      = rgba(52, 36, 26);
    s.look.feetColor = rgba(36, 28, 22);
    s.look.nose      = rgba(196, 126, 118);
    return entity::beastRig(s);
}

Rig humanoidMob(const MobDef& def, u32 body, u32 head, u32 limb,
                f32 shoulder, f32 legFrac, const Look& look)
{
    HumanoidSpec s;
    s.height       = def.bodyHeight;
    s.bodyColor    = body;
    s.headColor    = head;
    s.accentColor  = limb;
    s.shoulderFrac = shoulder;
    s.legFrac      = legFrac;
    s.torsoFrac    = 1.f - legFrac - s.headFrac;
    s.look         = look;
    return entity::humanoidRig(s);
}

Look lookOf(Face f, Coat c, Feet ft, u32 eye, u32 hair, u32 mark, u32 feet, u32 hands) {
    Look l{ f, c, ft };
    l.eye = eye; l.hair = hair; l.mark = mark; l.feetColor = feet; l.hands = hands;
    return l;
}

/// Комок: ни ног, ни головы. Единственный вид, которому оснастка не
/// нужна, — и это тоже описание, а не исключение в коде.
Rig blobRig(const MobDef& def) {
    Rig rig;

    Part root;
    root.parent  = -1;
    root.role    = PartRole::Root;
    root.visible = false;
    const u8 iRoot = rig.add(root);

    const f32 h = def.bodyHeight;

    Part body;
    body.parent    = (i8)iRoot;
    body.role      = PartRole::Torso;
    body.pivot     = glm::vec3(0.f);
    body.boxOffset = glm::vec3(0.f, h * 0.5f, 0.f);
    body.size      = glm::vec3(h, h, h);
    body.color     = rgba(80, 200, 80);
    rig.add(body);

    // Ядра внутри больше нет. Оно было «просвечивает, и его видно» —
    // но существа рисуются без смешивания, и ядро внутри непрозрачного
    // кубика не видел никто. Лицо теперь нарисовано прямо на теле, а
    // округлость даёт сама модель.
    rig.look = Look{ Face::Blob, Coat::Plain, Feet::Plain };
    rig.look.eye  = rgba(20, 52, 22);
    rig.look.mark = rgba(150, 240, 140);

    entity::voxelize(rig, render::MODEL_VOXEL);
    rig.groundOffset = -entity::lowestPoint(rig, rig.rest, 0.f);
    rig.strideLength = h * 1.2f;   // ног нет, но прыжки соразмерны росту
    return rig;
}

Rig buildRig(u16 id, const MobDef& def) {
    switch (id) {
        case MOB_SHEEP:   return sheepRig(def);
        case MOB_COW:     return cowRig(def);
        case MOB_CHICKEN: return chickenRig(def);
        case MOB_WOLF:    return wolfRig(def);
        case MOB_SLIME:   return blobRig(def);
        // Кабан сложён как зверь — той же оснасткой, что и волк:
        // четыре ноги, туловище, голова. Отличается мастью и тем,
        // что ниже и шире.
        case MOB_BOAR:    return boarRig(def);

        case MOB_SKELETON:
            // Кость: пустые глазницы, рёбра, без волос и без обуви.
            return humanoidMob(def, rgba(226, 226, 214), rgba(238, 238, 228),
                               rgba(206, 206, 194), 0.28f, 0.48f,
                               lookOf(Face::Skull, Coat::Ribs, Feet::Plain,
                                      rgba(20, 18, 16), 0, rgba(150, 148, 136),
                                      0, 0));
        case MOB_GOBLIN:
            // Лысый, с жёлтыми глазами и босой.
            return humanoidMob(def, rgba(92, 132, 70), rgba(116, 156, 88),
                               rgba(74, 106, 56), 0.34f, 0.40f,
                               lookOf(Face::Human, Coat::Belted, Feet::Plain,
                                      rgba(240, 214, 40), 0, rgba(70, 50, 30),
                                      0, rgba(116, 156, 88)));
        case MOB_BANDIT:
            // Бурое с кожей: разбойник узнаётся тем, что он ОДЕТ, а
            // не голый костяк и не зелёная шкура. Чёрные волосы и
            // сапоги.
            return humanoidMob(def, rgba(96, 72, 48), rgba(198, 164, 128),
                               rgba(72, 54, 36), 0.32f, 0.46f,
                               lookOf(Face::Human, Coat::Belted, Feet::Boots,
                                      rgba(24, 20, 18), rgba(34, 28, 24),
                                      rgba(40, 30, 22), rgba(38, 28, 20),
                                      rgba(198, 164, 128)));
        case MOB_WITCH:
            // Тёмное платье и бледное лицо: фигура узнаётся силуэтом
            // раньше, чем цветом, поэтому она узкая и высокая. Чёрные
            // волосы и зелёные глаза.
            return humanoidMob(def, rgba(58, 44, 78), rgba(206, 196, 178),
                               rgba(44, 34, 60), 0.26f, 0.52f,
                               lookOf(Face::Human, Coat::Belted, Feet::Boots,
                                      rgba(90, 220, 90), rgba(22, 18, 26),
                                      rgba(110, 70, 150), rgba(30, 24, 36),
                                      rgba(206, 196, 178)));
        case MOB_BOSS_WARDEN:
            // Приземистый и широкий: угроза читается пропорциями, а
            // не одним лишь размером. Камень с трещинами и глаза,
            // горящие холодным светом.
            return humanoidMob(def, rgba(96, 102, 112), rgba(120, 126, 138),
                               rgba(84, 90, 100), 0.46f, 0.42f,
                               lookOf(Face::Skull, Coat::Stone, Feet::Plain,
                                      rgba(120, 230, 255), 0, rgba(62, 66, 74),
                                      0, 0));
        case MOB_BOSS_HOLLOW:
            // Бледный череп над тёмным балахоном и лиловый огонь в
            // глазницах.
            return humanoidMob(def, rgba(48, 44, 66), rgba(214, 208, 190),
                               rgba(40, 36, 56), 0.32f, 0.46f,
                               lookOf(Face::Skull, Coat::Belted, Feet::Plain,
                                      rgba(200, 120, 255), 0, rgba(90, 70, 120),
                                      0, rgba(214, 208, 190)));

        default: return Rig{};
    }
}

} // namespace

const entity::Rig& rigFor(u16 mobId) {
    static std::array<entity::Rig, MOB_COUNT> cache{};
    static std::array<bool, MOB_COUNT> built{};

    const u16 id = (mobId < MOB_COUNT) ? mobId : (u16)MOB_NONE;
    if (!built[id]) {
        cache[id] = buildRig(id, mobRegistry().get(id));
        built[id] = true;
    }
    return cache[id];
}

} // namespace mobs
