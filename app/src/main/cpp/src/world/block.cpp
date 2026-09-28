/**
 * @file block.cpp
 * @brief Мир: чанки, процедурная генерация, биомы, структуры, цикл суток.
 */
#include "block.h"
#include "../core/log.h"
#include <cstring>

namespace world {

BlockRegistry& blocks() {
    static BlockRegistry inst;
    static bool init = false;
    if (!init) {
        init = true;

        auto reg = [&](u16 id, const char* name,
                       bool solid, bool transparent, bool liquid,
                       bool emissive, u8 light,
                       BlockColor top, BlockColor side, BlockColor bottom,
                       u8 jitter = 0)
        {
            BlockDef d{};
            d.name = name;
            d.isSolid = solid;
            d.isTransparent = transparent;
            d.isLiquid = liquid;
            d.isEmissive = emissive;
            d.emitsLight = light > 0;
            d.hasCollision = solid;
            d.lightLevel = light;
            d.colorTop = top;
            d.colorSide = side;
            d.colorBottom = bottom;
            d.colorJitter = jitter & 3u;
            inst.registerBlock(id, d);
        };

        // Один материал — один цвет. Верх, бок и низ различаются
        // только там, где это и правда разный материал: трава на
        // земле, спил на коре. Всё остальное различает освещённость
        // грани, и она задана в одном месте — FACE_LIGHT в
        // shaders/voxel.frag.
        //
        // Палитра подбиралась по трём правилам: соседние материалы
        // должны различаться по СВЕТЛОТЕ, а не только по тону (иначе
        // в тени они сливаются); ни один цвет не выкручен в чистый
        // спектр, чтобы освещение оставалось читаемым; руда обязана
        // быть видна на породе с десятка блоков — текстуры, по
        // которой её раньше узнавали бы, здесь нет, и весь блок
        // окрашен в цвет своего металла.
        //
        // Последний столбец — крапчатость (см. BlockDef::colorJitter).
        // Чем и сколько блок добывается — ниже, отдельной таблицей
        // (setHarvest): там у каждого блока и время, и инструмент.
        // Она стоит у травы, листвы и земли и больше нигде: это то,
        // что в природе разнородно. Камень, песок, доска и снег
        // обязаны оставаться ровными, иначе кладка и наст начинают
        // рябить.
        //
        //  ID          имя        тв.  прз.  жид.  свеч. св.  верх                    бок                     низ                     крап.
        reg(AIR,      "Air",       false, true,  false, false, 0, bcolor(  0,  0,  0,0), bcolor(  0,  0,  0,0), bcolor(  0,  0,  0,0));
        reg(STONE,    "Stone",     true,  false, false, false, 0, bcolor(142,144,152),   bcolor(142,144,152),   bcolor(142,144,152));
        reg(DIRT,     "Dirt",      true,  false, false, false, 0, bcolor(122, 89, 56),   bcolor(122, 89, 56),   bcolor(122, 89, 56), 2);
        reg(GRASS,    "Grass",     true,  false, false, false, 0, bcolor(124,186, 84),   bcolor(122, 89, 56),   bcolor(122, 89, 56), 2);
        reg(SAND,     "Sand",      true,  false, false, false, 0, bcolor(222,204,146),   bcolor(222,204,146),   bcolor(222,204,146));
        reg(WATER,    "Water",     false, true,  true,  false, 0, bcolor( 58,117,188,160), bcolor( 58,117,188,160), bcolor( 58,117,188,160));
        reg(WOOD,     "Wood",      true,  false, false, false, 0, bcolor(158,122, 74),   bcolor(104, 74, 44),   bcolor(158,122, 74));
        reg(LEAVES,   "Leaves",    true,  true,  false, false, 0, bcolor( 84,143, 60),   bcolor( 84,143, 60),   bcolor( 84,143, 60), 3);
        reg(SNOW,     "Snow",      true,  false, false, false, 0, bcolor(243,247,251),   bcolor(243,247,251),   bcolor(243,247,251));
        reg(ICE,      "Ice",       true,  true,  false, false, 0, bcolor(174,217,239,205), bcolor(174,217,239,205), bcolor(174,217,239,205));
        reg(LAVA,     "Lava",      false, true,  true,  true, 15, bcolor(230,103, 34),   bcolor(230,103, 34),   bcolor(230,103, 34));
        // Руды: не «камень с крапинами», а свой цвет на весь блок.
        // При одном цвете на материал серая руда на серой породе
        // перестаёт быть видна вовсе — раньше её выдавала крапчатость.
        reg(IRON_ORE, "Iron Ore",  true,  false, false, false, 0, bcolor(176,152,134),   bcolor(176,152,134),   bcolor(176,152,134));
        reg(GOLD_ORE, "Gold Ore",  true,  false, false, false, 0, bcolor(204,174, 84),   bcolor(204,174, 84),   bcolor(204,174, 84));
        reg(BEDROCK,  "Bedrock",   true,  false, false, false, 0, bcolor( 60, 60, 68),   bcolor( 60, 60, 68),   bcolor( 60, 60, 68));

        // Строительные материалы. Подобраны по тому же правилу, что и
        // всё остальное: соседние по месту материалы обязаны
        // различаться СВЕТЛОТОЙ. Доска стоит рядом с соломой и с
        // камнем фундамента, солома — на фоне неба и листвы.
        reg(PLANK,    "Plank",     true,  false, false, false, 0, bcolor(198,164,116),   bcolor(198,164,116),   bcolor(198,164,116));
        reg(THATCH,   "Thatch",    true,  false, false, false, 0, bcolor(176,134, 52),   bcolor(162,122, 46),   bcolor(162,122, 46));
        // Стекло прозрачно, но твёрдо: сквозь него видно, а войти
        // нельзя. Мешер строит грань на границе с прозрачным, поэтому
        // окно в стене не дырявит дом.
        reg(GLASS,    "Glass",     true,  true,  false, false, 0, bcolor(190,218,232,110), bcolor(190,218,232,110), bcolor(190,218,232,110));
        // Фонарь светит. Раньше в середине деревянного дома лежала
        // лужа ЛАВЫ — она и была «факелом».
        reg(LANTERN,  "Lantern",   true,  false, false, true, 13, bcolor(255,198, 96),   bcolor(236,176, 78),   bcolor(236,176, 78));

        // Кактус. Зелень холоднее и темнее травы и листвы: он стоит на
        // песке, а песок — самый светлый материал в игре, и по тому же
        // правилу светлоты кактус обязан быть заметно темнее подложки.
        // Макушка чуть светлее бока — ровно как спил у дерева, и по
        // той же причине: это и правда другая грань материала.
        reg(CACTUS,   "Cactus",    true,  false, false, false, 0, bcolor( 96,150, 88),   bcolor( 68,118, 66),   bcolor( 68,118, 66));

        // Тёсаный камень. Светлее и теплее дикого: обтёсанный скол
        // ловит свет иначе, и ровно по этому его и отличают от скалы
        // — а отличать надо, иначе каменная деревня не читается.
        reg(BRICK,    "Brick",     true,  false, false, false, 0, bcolor(176,170,160),   bcolor(158,152,142),   bcolor(140,134,126));

        // Факел. Не твёрдый и без столкновения: сквозь него ходят, и
        // поставленный в узком ходе он этот ход не перекрывает.
        // Прозрачным помечен по той же причине, что листва и стекло —
        // чтобы мешер не склеивал его грани с соседями; альфа при
        // этом полная, и рисуется он непрозрачным.
        //
        // Верхняя грань — пламя, боковая — древко: свет берётся из
        // цвета ВЕРХНЕЙ грани, и «цветом огня» тут светит именно
        // огонь, а не палка.
        reg(TORCH,    "Torch",     false, true,  false, true, 14, bcolor(255,186, 84),   bcolor(126, 88, 52),   bcolor(126, 88, 52));

        // Станки. Твёрдые (об них спотыкаются и на них встают) и
        // прозрачные — как стволы: мешер выводит грани соседей, а сам
        // станок рисует его модель. Цвета — щепок при сломе: доска,
        // железо, тёмное дерево.
        reg(WORKBENCH,    "Workbench",     true, true, false, false, 0, bcolor(196,152, 98), bcolor(150,108, 62), bcolor(120, 84, 48));
        reg(ANVIL,        "Anvil",         true, true, false, false, 0, bcolor(118,122,132), bcolor( 84, 88, 98), bcolor(104, 74, 44));
        reg(ALCHEMY_TABLE,"Alchemy Table", true, true, false, false, 0, bcolor(112, 82, 58), bcolor( 86, 60, 42), bcolor( 70, 48, 34));

        // Щебень — между камнем и землёй и по цвету, и по светлоте:
        // осыпь под скалой обязана читаться переходом, а не пятном.
        // Крапчатый, как всё природное и разнородное.
        reg(GRAVEL,   "Gravel",    true,  false, false, false, 0, bcolor(132,126,118),   bcolor(132,126,118),   bcolor(132,126,118), 2);
        // Выгоревшая трава: соломенная зелень, бок — та же земля, что у
        // травы. Светлее травы: сухое светлее живого.
        reg(DRY_GRASS,"Dry Grass", true,  false, false, false, 0, bcolor(176,178, 94),   bcolor(122, 89, 56),   bcolor(122, 89, 56), 2);

        // Стволы. Твёрдые и прозрачные: столкновение есть, а мешер к
        // ним выводит грани соседей. Невидимые — см. BlockDef::isInvisible.
        // Верх окрашен в цвет кроны: сверху (карта, снимок мира) дерево
        // видно кроной, а не спилом; бок — кора, и летящие при рубке
        // щепки окрашены ею.
        reg(TRUNK,      "Trunk",   true,  true,  false, false, 0, bcolor( 70,128, 58),   bcolor(104, 74, 44),   bcolor(104, 74, 44));
        reg(CACTUS_CORE,"Cactus",  true,  true,  false, false, 0, bcolor( 96,150, 88),   bcolor( 68,118, 66),   bcolor( 68,118, 66));
        // Факел — тоже: гранями во весь блок он был крупным оранжевым
        // кубом, а рисует его теперь модель предмета, та же, что на
        // значке (render/flora_models, world::collectBlockModels).
        for (u16 id : { (u16)TRUNK, (u16)CACTUS_CORE, (u16)TORCH,
                        (u16)WORKBENCH, (u16)ANVIL, (u16)ALCHEMY_TABLE }) {
            BlockDef d = inst.get(id);
            d.isInvisible = 1;
            inst.registerBlock(id, d);
        }

        // ---- Как блок принимает падение ----
        //
        // В блоках высоты падения (см. BlockImpact). Безопасно
        // спрыгнуть можно с четырёх блоков (player::FALL_SAFE_BLOCKS)
        // на любую опору; числа ниже — сверх того, что даёт материал.
        //
        // Остальное — трава, земля, камень, доски, кладка, руда — и
        // есть та жёсткая опора, от которой меряется безопасная
        // высота. Кактус колет при касании, а не смягчает удар, и
        // это другая механика, не эта.
        //
        //                      гасит  ломается  жидкость
        // Листва: крона ловит, но сильный удар её проламывает, и
        // тело идёт вниз сквозь следующий слой. Так в дерево и
        // прыгают: каждый слой листвы гасит часть падения.
        inst.setImpact(LEAVES, { 10.f,   5.f,    0.f });
        // Снег: сугроб держит спрыгнувшего и проваливается под
        // упавшим издалека.
        inst.setImpact(SNOW,   {  6.f,   7.f,    0.f });
        // Солома: стог и кровля — самое мягкое, что есть в мире. С
        // крыши деревенского дома сквозь неё проваливаются в дом.
        inst.setImpact(THATCH, { 14.f,   6.f,    0.f });
        // Песок чуть подаётся, но не проламывается.
        inst.setImpact(SAND,   { 1.5f,   0.f,    0.f });
        // Хрупкое: почти не гасит, но проламывается. Лёд на реке
        // пускает упавшего в воду под ним — а вода уже ловит.
        inst.setImpact(ICE,    {  1.f,   8.f,    0.f });
        inst.setImpact(GLASS,  { 0.5f,   4.f,    0.f });
        // Жидкости гасят нырок по глубине. Вода: падение с
        // четырнадцати блоков перестаёт ранить на глубине двух
        // блоков, с шестидесяти — четырёх с половиной; лужа по
        // колено только смягчает удар о дно. Лава гуще вчетверо.
        inst.setImpact(WATER,  {  0.f,   0.f,   0.3f });
        inst.setImpact(LAVA,   {  0.f,   0.f,   1.2f });

        // ---- Чем и как долго добывается ----
        //
        // Секунды — голой рукой (или тем, что работает как рука).
        // Хороший инструмент делит время на свою скорость: кремень
        // вдвое, камень втрое, железо впятеро (items::toolSpeed).
        // Камень кремнёвой киркой — две секунды, каменной — полторы,
        // железной — меньше секунды: добыча занимает время, но не
        // превращается в стояние с зажатой кнопкой.
        //
        // Правило одно: рукой берётся то, что в природе и берут
        // руками, — рыхлое, сыпучее, мягкое. Камень, руда, кладка, лёд
        // и дерево требуют инструмента; руда — не всякого: железную
        // кремнём не отбить, золотую — и камнем. Так у каждой ступени
        // инструмента есть своя причина существовать.
        //
        //                         сек   инструмент      ступень
        // Рыхлое и сыпучее: рукой можно, лопатой быстрее.
        inst.setHarvest(DIRT,      0.9f, Tool::Shovel,  0);
        inst.setHarvest(GRASS,     1.0f, Tool::Shovel,  0);
        inst.setHarvest(DRY_GRASS, 1.0f, Tool::Shovel,  0);
        inst.setHarvest(SAND,      0.8f, Tool::Shovel,  0);
        inst.setHarvest(GRAVEL,    1.1f, Tool::Shovel,  0);
        inst.setHarvest(SNOW,      0.5f, Tool::Shovel,  0);
        // Растительное: рукой можно, топором быстрее. Кактус колется,
        // но срезать его ножом из кремня не нужно: руками, осторожно.
        inst.setHarvest(LEAVES,    0.35f, Tool::Axe,    0);
        inst.setHarvest(CACTUS,    1.2f, Tool::Axe,     0);
        inst.setHarvest(CACTUS_CORE,1.2f, Tool::Axe,    0);
        inst.setHarvest(THATCH,    0.6f, Tool::Axe,     0);
        // Мелочь и хрупкое: рукой, сразу.
        inst.setHarvest(TORCH,     0.05f, Tool::None,   0);
        inst.setHarvest(GLASS,     0.5f, Tool::Pickaxe, 0);
        inst.setHarvest(LANTERN,   1.0f, Tool::Pickaxe, 0);
        // Дерево: только топором. Ствол валится целиком, поэтому
        // рубится дольше доски.
        inst.setHarvest(TRUNK,     6.0f, Tool::Axe,     1);
        inst.setHarvest(WOOD,      4.0f, Tool::Axe,     1);
        inst.setHarvest(PLANK,     3.0f, Tool::Axe,     1);
        // Станки разбирают тем же, чем строили: дерево — топором,
        // наковальню — киркой. Разобранный отдаёт себя целиком.
        inst.setHarvest(WORKBENCH,     3.0f, Tool::Axe,     1);
        inst.setHarvest(ALCHEMY_TABLE, 3.0f, Tool::Axe,     1);
        inst.setHarvest(ANVIL,         5.0f, Tool::Pickaxe, 1);
        // Порода: только киркой.
        inst.setHarvest(STONE,     4.0f, Tool::Pickaxe, 1);
        inst.setHarvest(BRICK,     5.0f, Tool::Pickaxe, 1);
        inst.setHarvest(ICE,       2.0f, Tool::Pickaxe, 1);
        inst.setHarvest(IRON_ORE,  6.0f, Tool::Pickaxe, 2);
        inst.setHarvest(GOLD_ORE,  7.5f, Tool::Pickaxe, 3);
        // Не добывается ничем.
        inst.setHarvest(BEDROCK,  -1.f, Tool::None,     0);
        inst.setHarvest(WATER,    -1.f, Tool::None,     0);
        inst.setHarvest(LAVA,     -1.f, Tool::None,     0);
        inst.setHarvest(AIR,      -1.f, Tool::None,     0);
    }
    return inst;
}

void BlockRegistry::registerBlock(u16 id, const BlockDef& def) {
    if (id >= MAX_BLOCKS) { LOGE("Block id %u > MAX_BLOCKS", id); return; }
    defs_[id] = def;
    if (id > maxId_) maxId_ = id;
}

void BlockRegistry::setImpact(u16 id, const BlockImpact& impact) {
    if (id >= MAX_BLOCKS) return;
    defs_[id].impact = impact;
}

void BlockRegistry::setHarvest(u16 id, f32 hardness, Tool tool, u8 minTier) {
    if (id >= MAX_BLOCKS) return;
    defs_[id].hardness = hardness;
    defs_[id].tool     = tool;
    defs_[id].minTier  = minTier;
}

const BlockDef& BlockRegistry::get(u16 id) const {
    if (id >= MAX_BLOCKS) return defs_[AIR];
    return defs_[id];
}

} // namespace world
