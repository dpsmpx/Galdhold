/**
 * @file block_types.cpp
 * @brief Мир Galdhold: блоки игры и чем их добывают.
 */
// Генерация мира одинакова бит в бит на любой платформе (DECISIONS Р2):
// строгая плавающая точка — до всех включений (core/det_math.h).
#include "../core/det_math.h"
STRICT_FP_BEGIN
#include "block_types.h"
#include <array>
#include <initializer_list>
#include <string_view>

namespace world {

namespace {
std::array<BlockHarvest, BlockRegistry::MAX_BLOCKS> gHarvest{};

/// Ключи блоков в порядке BlockId, с воздуха.
constexpr const char* KEYS[BLOCK_COUNT] = {
    "air", "stone", "dirt", "grass", "sand", "water", "wood", "leaves",
    "snow", "ice", "lava", "iron_ore", "gold_ore", "bedrock", "plank",
    "thatch", "glass", "lantern", "cactus", "brick", "torch", "gravel",
    "dry_grass", "trunk", "cactus_core", "workbench", "anvil", "alchemy_table",
    "enchant_altar",
    "prop_table", "prop_chair", "prop_bench", "prop_bed", "prop_chest", "prop_shelf",
    "prop_barrel", "prop_crate", "prop_sack", "prop_bucket", "prop_hearth", "prop_books",
    "prop_dishes", "prop_candle", "prop_herbs", "prop_tool_rack",
    "prop_sheaf", "prop_log_stack", "prop_ore_basket", "prop_pelts",
    "prop_iron_bars", "prop_chain", "prop_cobweb", "prop_bones", "prop_coffin",
    "dungeon_brick", "mossy_brick", "basalt",
};
static_assert(sizeof(KEYS) / sizeof(KEYS[0]) == BLOCK_COUNT, "у каждого блока — свой ключ");
}

u16 blockByKey(std::string_view key) {
    for (u16 i = 1; i < BLOCK_COUNT; ++i)
        if (key == KEYS[i]) return i;
    return AIR;
}

const char* blockKey(u16 id) {
    return id < BLOCK_COUNT ? KEYS[id] : "";
}

const BlockHarvest& harvestOf(u16 id) {
    static const BlockHarvest none{};
    return id < BlockRegistry::MAX_BLOCKS ? gHarvest[id] : none;
}

void registerBlockTypes() {
    static bool done = false;
    if (done) return;
    done = true;
    BlockRegistry& inst = blocks();

    using L = Liquid;
    auto reg = [&](u16 id, const char* name,
                   bool solid, bool transparent, Liquid liquid,
                   bool emissive, u8 light,
                   BlockColor top, BlockColor side, BlockColor bottom,
                   u8 jitter = 0)
    {
        BlockDef d{};
        d.name = name;
        d.isSolid = solid;
        d.isTransparent = transparent;
        d.liquid = liquid;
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
    // (harvest): там у каждого блока и время, и инструмент.
    // Она стоит у травы, листвы и земли и больше нигде: это то,
    // что в природе разнородно. Камень, песок, доска и снег
    // обязаны оставаться ровными, иначе кладка и наст начинают
    // рябить.
    //
    //  ID          имя        тв.  прз.  жидк.    свеч. св.  верх                    бок                     низ                     крап.
    reg(STONE,    "Stone",     true,  false, L::None, false, 0, bcolor(142,144,152),   bcolor(142,144,152),   bcolor(142,144,152));
    reg(DIRT,     "Dirt",      true,  false, L::None, false, 0, bcolor(122, 89, 56),   bcolor(122, 89, 56),   bcolor(122, 89, 56), 2);
    reg(GRASS,    "Grass",     true,  false, L::None, false, 0, bcolor(124,186, 84),   bcolor(122, 89, 56),   bcolor(122, 89, 56), 2);
    reg(SAND,     "Sand",      true,  false, L::None, false, 0, bcolor(222,204,146),   bcolor(222,204,146),   bcolor(222,204,146));
    reg(WATER,    "Water",     false, true,  L::Water,false, 0, bcolor( 58,117,188,160), bcolor( 58,117,188,160), bcolor( 58,117,188,160));
    reg(WOOD,     "Wood",      true,  false, L::None, false, 0, bcolor(158,122, 74),   bcolor(104, 74, 44),   bcolor(158,122, 74));
    reg(LEAVES,   "Leaves",    true,  true,  L::None, false, 0, bcolor( 84,143, 60),   bcolor( 84,143, 60),   bcolor( 84,143, 60), 3);
    reg(SNOW,     "Snow",      true,  false, L::None, false, 0, bcolor(243,247,251),   bcolor(243,247,251),   bcolor(243,247,251));
    reg(ICE,      "Ice",       true,  true,  L::None, false, 0, bcolor(174,217,239,205), bcolor(174,217,239,205), bcolor(174,217,239,205));
    reg(LAVA,     "Lava",      false, true,  L::Lava, true, 15, bcolor(230,103, 34),   bcolor(230,103, 34),   bcolor(230,103, 34));
    // Руды: не «камень с крапинами», а свой цвет на весь блок.
    // При одном цвете на материал серая руда на серой породе
    // перестаёт быть видна вовсе — раньше её выдавала крапчатость.
    reg(IRON_ORE, "Iron Ore",  true,  false, L::None, false, 0, bcolor(176,152,134),   bcolor(176,152,134),   bcolor(176,152,134));
    reg(GOLD_ORE, "Gold Ore",  true,  false, L::None, false, 0, bcolor(204,174, 84),   bcolor(204,174, 84),   bcolor(204,174, 84));
    reg(BEDROCK,  "Bedrock",   true,  false, L::None, false, 0, bcolor( 60, 60, 68),   bcolor( 60, 60, 68),   bcolor( 60, 60, 68));

    // Строительные материалы. Подобраны по тому же правилу, что и
    // всё остальное: соседние по месту материалы обязаны
    // различаться СВЕТЛОТОЙ. Доска стоит рядом с соломой и с
    // камнем фундамента, солома — на фоне неба и листвы.
    reg(PLANK,    "Plank",     true,  false, L::None, false, 0, bcolor(198,164,116),   bcolor(198,164,116),   bcolor(198,164,116));
    reg(THATCH,   "Thatch",    true,  false, L::None, false, 0, bcolor(176,134, 52),   bcolor(162,122, 46),   bcolor(162,122, 46));
    // Стекло прозрачно, но твёрдо: сквозь него видно, а войти
    // нельзя. Мешер строит грань на границе с прозрачным, поэтому
    // окно в стене не дырявит дом.
    reg(GLASS,    "Glass",     true,  true,  L::None, false, 0, bcolor(190,218,232,110), bcolor(190,218,232,110), bcolor(190,218,232,110));
    // Фонарь светит. Раньше в середине деревянного дома лежала
    // лужа ЛАВЫ — она и была «факелом».
    reg(LANTERN,  "Lantern",   true,  false, L::None, true, 13, bcolor(255,198, 96),   bcolor(236,176, 78),   bcolor(236,176, 78));

    // Кактус. Зелень холоднее и темнее травы и листвы: он стоит на
    // песке, а песок — самый светлый материал в игре, и по тому же
    // правилу светлоты кактус обязан быть заметно темнее подложки.
    // Макушка чуть светлее бока — ровно как спил у дерева, и по
    // той же причине: это и правда другая грань материала.
    reg(CACTUS,   "Cactus",    true,  false, L::None, false, 0, bcolor( 96,150, 88),   bcolor( 68,118, 66),   bcolor( 68,118, 66));

    // Тёсаный камень. Светлее и теплее дикого: обтёсанный скол
    // ловит свет иначе, и ровно по этому его и отличают от скалы
    // — а отличать надо, иначе каменная деревня не читается.
    reg(BRICK,    "Brick",     true,  false, L::None, false, 0, bcolor(176,170,160),   bcolor(158,152,142),   bcolor(140,134,126));

    // Факел. Не твёрдый и без столкновения: сквозь него ходят, и
    // поставленный в узком ходе он этот ход не перекрывает.
    // Прозрачным помечен по той же причине, что листва и стекло —
    // чтобы мешер не склеивал его грани с соседями; альфа при
    // этом полная, и рисуется он непрозрачным.
    //
    // Верхняя грань — пламя, боковая — древко: свет берётся из
    // цвета ВЕРХНЕЙ грани, и «цветом огня» тут светит именно
    // огонь, а не палка.
    reg(TORCH,    "Torch",     false, true,  L::None, true, 14, bcolor(255,186, 84),   bcolor(126, 88, 52),   bcolor(126, 88, 52));

    // Станки. Твёрдые (об них спотыкаются и на них встают) и
    // прозрачные — как стволы: мешер выводит грани соседей, а сам
    // станок рисует его модель. Цвета — щепок при сломе: доска,
    // железо, тёмное дерево.
    reg(WORKBENCH,    "Workbench",     true, true, L::None, false, 0, bcolor(196,152, 98), bcolor(150,108, 62), bcolor(120, 84, 48));
    reg(ANVIL,        "Anvil",         true, true, L::None, false, 0, bcolor(118,122,132), bcolor( 84, 88, 98), bcolor(104, 74, 44));
    reg(ALCHEMY_TABLE,"Alchemy Table", true, true, L::None, false, 0, bcolor(112, 82, 58), bcolor( 86, 60, 42), bcolor( 70, 48, 34));
    // Алтарь зачарования: тёсаный камень и аметист.
    reg(ENCHANT_ALTAR,"Enchant Altar", true, true, L::None, false, 0, bcolor(150, 96, 214), bcolor(120,116,128), bcolor( 96, 92,104));

    // Вещи интерьеров. Мебель твёрдая — об неё спотыкаются и на неё
    // встают; мелочь (мешок, ведро, книги, посуда, свеча, травы) —
    // сквозная, как факел. Прозрачные и невидимые, как станки: рисует
    // модель (items::propModel). Свеча светит слабее факела. Цвета —
    // щепок при сломе. Столкновение — здесь, а не в файле: мир по зерну
    // один, загружено содержимое или нет; каталог content/props.toml с
    // ним сверяется (PropRegistry::load).
    reg(PROP_TABLE,    "Table",        propIsFurniture(PROP_TABLE), true, L::None, false, 0, bcolor(176,132, 84), bcolor(140,102, 62), bcolor(110, 78, 46));
    reg(PROP_CHAIR,    "Chair",        propIsFurniture(PROP_CHAIR), true, L::None, false, 0, bcolor(168,124, 78), bcolor(132, 96, 58), bcolor(104, 74, 44));
    reg(PROP_BENCH,    "Bench",        propIsFurniture(PROP_BENCH), true, L::None, false, 0, bcolor(160,118, 74), bcolor(126, 90, 54), bcolor(100, 70, 42));
    reg(PROP_BED,      "Bed",          propIsFurniture(PROP_BED), true, L::None, false, 0, bcolor(196, 64, 58), bcolor(140,102, 62), bcolor(110, 78, 46));
    reg(PROP_CHEST,    "Chest",        propIsFurniture(PROP_CHEST), true, L::None, false, 0, bcolor(150,104, 58), bcolor(120, 82, 46), bcolor( 96, 66, 38));
    reg(PROP_SHELF,    "Shelf",        propIsFurniture(PROP_SHELF), true, L::None, false, 0, bcolor(158,116, 72), bcolor(124, 88, 52), bcolor( 98, 70, 42));
    reg(PROP_BARREL,   "Barrel",       propIsFurniture(PROP_BARREL), true, L::None, false, 0, bcolor(150,108, 64), bcolor(120, 86, 50), bcolor( 84, 88, 98));
    reg(PROP_CRATE,    "Crate",        propIsFurniture(PROP_CRATE), true, L::None, false, 0, bcolor(190,150, 96), bcolor(160,122, 74), bcolor(130, 98, 58));
    reg(PROP_SACK,     "Sack",         propIsFurniture(PROP_SACK), true, L::None, false, 0, bcolor(206,186,140), bcolor(186,164,118), bcolor(160,140, 98));
    reg(PROP_BUCKET,   "Bucket",       propIsFurniture(PROP_BUCKET), true, L::None, false, 0, bcolor(150,108, 64), bcolor(120, 86, 50), bcolor( 84, 88, 98));
    reg(PROP_HEARTH,   "Hearth",       propIsFurniture(PROP_HEARTH), true, L::None, false, 0, bcolor(140,136,130), bcolor(118,114,108), bcolor( 96, 92, 86));
    reg(PROP_BOOKS,    "Books",        propIsFurniture(PROP_BOOKS), true, L::None, false, 0, bcolor(150, 52, 44), bcolor( 60, 84,140), bcolor( 70,120, 60));
    reg(PROP_DISHES,   "Dishes",       propIsFurniture(PROP_DISHES), true, L::None, false, 0, bcolor(220,214,200), bcolor(176,128, 82), bcolor(150,108, 64));
    reg(PROP_CANDLE,   "Candle",       propIsFurniture(PROP_CANDLE), true, L::None, true,  9, bcolor(255,200,110), bcolor(236,228,206), bcolor(236,228,206));
    reg(PROP_HERBS,    "Drying Herbs", propIsFurniture(PROP_HERBS), true, L::None, false, 0, bcolor(110,150, 70), bcolor( 90,126, 58), bcolor(150,108, 64));
    reg(PROP_TOOL_RACK,"Tool Rack",    propIsFurniture(PROP_TOOL_RACK), true, L::None, false, 0, bcolor(150,108, 64), bcolor(120,124,134), bcolor( 96, 66, 38));
    reg(PROP_SHEAF,    "Wheat Sheaf",  propIsFurniture(PROP_SHEAF), true, L::None, false, 0, bcolor(222,190,104), bcolor(200,166, 84), bcolor(150,120, 60));
    reg(PROP_LOG_STACK,"Log Stack",    propIsFurniture(PROP_LOG_STACK), true, L::None, false, 0, bcolor(196,156,100), bcolor(112, 80, 50), bcolor( 96, 68, 42));
    reg(PROP_ORE_BASKET,"Ore Basket",  propIsFurniture(PROP_ORE_BASKET), true, L::None, false, 0, bcolor(120,112,104), bcolor(170,130, 80), bcolor(130, 96, 58));
    reg(PROP_PELTS,    "Stretched Hide", propIsFurniture(PROP_PELTS), true, L::None, false, 0, bcolor(170,128, 88), bcolor(140,102, 62), bcolor(110, 78, 46));
    reg(PROP_IRON_BARS,"Iron Bars",    propIsFurniture(PROP_IRON_BARS), true, L::None, false, 0, bcolor( 96,100,110), bcolor( 78, 82, 92), bcolor( 64, 66, 74));
    reg(PROP_CHAIN,    "Chains",       propIsFurniture(PROP_CHAIN), true, L::None, false, 0, bcolor(104,106,114), bcolor( 84, 86, 94), bcolor( 70, 72, 80));
    reg(PROP_COBWEB,   "Cobweb",       propIsFurniture(PROP_COBWEB), true, L::None, false, 0, bcolor(222,222,226), bcolor(206,206,212), bcolor(190,190,196));
    reg(PROP_BONES,    "Bones",        propIsFurniture(PROP_BONES), true, L::None, false, 0, bcolor(222,212,186), bcolor(196,186,160), bcolor(170,160,136));
    reg(PROP_COFFIN,   "Coffin",       propIsFurniture(PROP_COFFIN), true, L::None, false, 0, bcolor( 98, 70, 50), bcolor( 78, 56, 40), bcolor( 62, 44, 32));

    // Подземелье. Кладка темнее и холоднее деревенской (BRICK): по
    // светлоте её отличают и от скалы, и от постройки наверху; в
    // темноте хода факел выхватывает её из черноты, а не сливает с
    // породой. Мшистая — той же светлоты, зеленее, крапчатая: сырость
    // разнородна. Застывшая лава — самое тёмное в игре после коренной
    // породы, с рыжиной: видно, чем она была.
    reg(DUNGEON_BRICK,"Dark Masonry",  true,  false, L::None, false, 0, bcolor(104,102,112),   bcolor( 90, 88, 98),   bcolor( 78, 76, 86), 1);
    reg(MOSSY_BRICK,  "Mossy Masonry", true,  false, L::None, false, 0, bcolor( 92,112, 80),   bcolor( 86,100, 82),   bcolor( 76, 84, 72), 2);
    reg(BASALT,       "Cooled Lava",   true,  false, L::None, false, 0, bcolor( 70, 56, 54),   bcolor( 58, 50, 50),   bcolor( 50, 44, 44), 2);

    // Щебень — между камнем и землёй и по цвету, и по светлоте:
    // осыпь под скалой обязана читаться переходом, а не пятном.
    // Крапчатый, как всё природное и разнородное.
    reg(GRAVEL,   "Gravel",    true,  false, L::None, false, 0, bcolor(132,126,118),   bcolor(132,126,118),   bcolor(132,126,118), 2);
    // Выгоревшая трава: соломенная зелень, бок — та же земля, что у
    // травы. Светлее травы: сухое светлее живого.
    reg(DRY_GRASS,"Dry Grass", true,  false, L::None, false, 0, bcolor(176,178, 94),   bcolor(122, 89, 56),   bcolor(122, 89, 56), 2);

    // Стволы. Твёрдые и прозрачные: столкновение есть, а мешер к
    // ним выводит грани соседей. Невидимые — см. BlockDef::isInvisible.
    // Верх окрашен в цвет кроны: сверху (карта, снимок мира) дерево
    // видно кроной, а не спилом; бок — кора, и летящие при рубке
    // щепки окрашены ею.
    reg(TRUNK,      "Trunk",   true,  true,  L::None, false, 0, bcolor( 70,128, 58),   bcolor(104, 74, 44),   bcolor(104, 74, 44));
    reg(CACTUS_CORE,"Cactus",  true,  true,  L::None, false, 0, bcolor( 96,150, 88),   bcolor( 68,118, 66),   bcolor( 68,118, 66));
    // Факел — тоже: гранями во весь блок он был крупным оранжевым
    // кубом, а рисует его теперь модель предмета, та же, что на
    // значке (render/flora_models, world::collectBlockModels).
    for (u16 id : { (u16)TRUNK, (u16)CACTUS_CORE, (u16)TORCH,
                    (u16)WORKBENCH, (u16)ANVIL, (u16)ALCHEMY_TABLE,
                    (u16)ENCHANT_ALTAR }) {
        BlockDef d = inst.get(id);
        d.isInvisible = 1;
        inst.registerBlock(id, d);
    }
    for (u16 id = PROP_TABLE; id <= PROP_LAST; ++id) {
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

    // ---- На чём рождаются существа ----
    //
    // Земля и камень — везде, где открыто небо или свод пещеры.
    // Постройка — только под крышей (см. Footing). Остальное —
    // ствол, кактус, листва, жидкость, станки — опорой не бывает.
    auto footing = [&](std::initializer_list<u16> ids, Footing f) {
        for (u16 id : ids) {
            BlockDef d = inst.get(id);
            d.footing = f;
            inst.registerBlock(id, d);
        }
    };
    footing({ STONE, DIRT, GRASS, SAND, SNOW, ICE, IRON_ORE, GOLD_ORE,
              BEDROCK, GRAVEL, DRY_GRASS }, Footing::Ground);
    footing({ BASALT }, Footing::Ground);
    footing({ WOOD, PLANK, THATCH, GLASS, LANTERN, BRICK, DUNGEON_BRICK, MOSSY_BRICK },
            Footing::Built);

    // Ствол дерева и кактуса держится целиком: тронули один блок —
    // уходит весь столб, а с ним и модель дерева.
    for (u16 id : { (u16)TRUNK, (u16)CACTUS_CORE }) {
        BlockDef d = inst.get(id);
        d.fellsWhole = 1;
        inst.registerBlock(id, d);
    }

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
    auto harvest = [&](u16 id, f32 hardness, Tool tool, u8 minTier) {
        BlockDef d = inst.get(id);
        d.hardness = hardness;
        inst.registerBlock(id, d);
        gHarvest[id] = BlockHarvest{ tool, minTier };
    };
    //                     сек   инструмент      ступень
    // Рыхлое и сыпучее: рукой можно, лопатой быстрее.
    harvest(DIRT,      0.9f, Tool::Shovel,  0);
    harvest(GRASS,     1.0f, Tool::Shovel,  0);
    harvest(DRY_GRASS, 1.0f, Tool::Shovel,  0);
    harvest(SAND,      0.8f, Tool::Shovel,  0);
    harvest(GRAVEL,    1.1f, Tool::Shovel,  0);
    harvest(SNOW,      0.5f, Tool::Shovel,  0);
    // Растительное: рукой можно, топором быстрее. Кактус колется,
    // но срезать его ножом из кремня не нужно: руками, осторожно.
    harvest(LEAVES,    0.35f, Tool::Axe,    0);
    harvest(CACTUS,    1.2f, Tool::Axe,     0);
    harvest(CACTUS_CORE,1.2f, Tool::Axe,    0);
    harvest(THATCH,    0.6f, Tool::Axe,     0);
    // Мелочь и хрупкое: рукой, сразу.
    harvest(TORCH,     0.05f, Tool::None,   0);
    harvest(GLASS,     0.5f, Tool::Pickaxe, 0);
    harvest(LANTERN,   1.0f, Tool::Pickaxe, 0);
    // Дерево: только топором. Ствол валится целиком, поэтому
    // рубится дольше доски.
    harvest(TRUNK,     6.0f, Tool::Axe,     1);
    harvest(WOOD,      4.0f, Tool::Axe,     1);
    harvest(PLANK,     3.0f, Tool::Axe,     1);
    // Станки разбирают тем же, чем строили: дерево — топором,
    // наковальню — киркой. Разобранный отдаёт себя целиком.
    harvest(WORKBENCH,     3.0f, Tool::Axe,     1);
    harvest(ALCHEMY_TABLE, 3.0f, Tool::Axe,     1);
    harvest(ANVIL,         5.0f, Tool::Pickaxe, 1);
    // Алтарь — имущество деревни: не ломается ничем.
    harvest(ENCHANT_ALTAR, -1.f, Tool::None,    0);
    // Мебель разбирают топором, мелочь берут рукой.
    for (u16 id = PROP_TABLE; id <= PROP_LAST; ++id)
        harvest(id, inst.get(id).isSolid ? 1.5f : 0.2f,
                inst.get(id).isSolid ? Tool::Axe : Tool::None, 0);
    harvest(PROP_HEARTH, 4.0f, Tool::Pickaxe, 1);
    // Решётка — железо: не топором и не кремнём. Паутину рвут рукой.
    harvest(PROP_IRON_BARS, 6.0f, Tool::Pickaxe, 2);
    harvest(PROP_COBWEB,    0.3f, Tool::None,    0);
    // Порода: только киркой.
    harvest(STONE,     4.0f, Tool::Pickaxe, 1);
    harvest(BRICK,     5.0f, Tool::Pickaxe, 1);
    harvest(DUNGEON_BRICK, 5.0f, Tool::Pickaxe, 1);
    harvest(MOSSY_BRICK,   4.5f, Tool::Pickaxe, 1);
    harvest(BASALT,        6.0f, Tool::Pickaxe, 2);
    harvest(ICE,       2.0f, Tool::Pickaxe, 1);
    harvest(IRON_ORE,  6.0f, Tool::Pickaxe, 2);
    harvest(GOLD_ORE,  7.5f, Tool::Pickaxe, 3);
    // Не добывается ничем.
    harvest(BEDROCK,  -1.f, Tool::None,     0);
    harvest(WATER,    -1.f, Tool::None,     0);
    harvest(LAVA,     -1.f, Tool::None,     0);
}

} // namespace world
