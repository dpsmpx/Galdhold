// ============================================================
// tools/hostcheck/tests_presentation.cpp — проверки Galdhold,
// ролик: сценарий, площадки, живой мир, экран.
//
// Общее — tests_common.h, порядок запуска — tests_main.cpp.
// ============================================================
#include "tests_common.h"
#include <map>
#include "present/director.h"
#include "game/world_session.h"
#include "mobs/spawner.h"
#include "settlement/settlement.h"
#include "world/fire.h"


// ============================================================
// Презентация: ролик по отдельному миру
// ============================================================
//
// Сценарий — функция времени: камера не прыгает и не ныряет в землю,
// текст виден, пока камера стоит, и переведён. Мир ролика живёт сам
// (DECISIONS Р22): жители и твари — по своему ИИ, герой — игрок под
// автопилотом, и проверки смотрят, что вышло в мире, а не что
// записано в таблице.

void testPresentationScript() {
    group("презентация: сценарий — кадры, камера, текст, небо");

    const u32 n = present::shotCount();
    check(n == (u32)present::Beat::Count, "по кадру на каждую тему");
    bool ordered = true;
    for (u32 i = 0; i < n; ++i) ordered &= present::shots()[i].beat == (present::Beat)i;
    check(ordered, "кадры идут в порядке тем");

    f32 sum = 0.f;
    bool flights = true;
    for (u32 i = 0; i < n; ++i) {
        const f32 tr = present::transitionAfter(i);
        flights &= tr >= present::TRANSITION_S && tr <= present::TRANSITION_MAX_S;
        sum += present::shots()[i].hold + tr;
    }
    check(std::fabs(sum - present::totalDuration()) < 1e-3f, "длина ролика — кадры и переходы");
    check(flights, "перелёт не короче трёх секунд и не длиннее шести");
    check(present::totalDuration() > 90.f && present::totalDuration() < 240.f,
          "ролик длиной в две-три минуты");

    // ---- Одно время — один кадр ----
    bool same = true;
    for (f32 t = 0.f; t < present::totalDuration(); t += 1.37f) {
        const present::Sample a = present::sample(t), b = present::sample(t);
        same &= a.eye == b.eye && a.look == b.look && a.shot == b.shot &&
                a.textAlpha == b.textAlpha && a.timeOfDay == b.timeOfDay;
    }
    check(same, "одно время ролика — один и тот же кадр");
    {
        const present::Sample a = present::sample(12.5f);
        const present::Sample b = present::sample(12.5f + present::totalDuration());
        check(glm::length(a.eye - b.eye) < 1e-3f && a.shot == b.shot,
              "после конца ролик идёт по кругу");
    }

    // ---- Камера едет плавно: без скачков места и взгляда ----
    const f32 total = present::totalDuration();
    constexpr f32 STEP = 0.01f;
    f32 maxSpeed = 0.f, maxTurn = 0.f, maxDay = 0.f;
    present::Sample prev = present::sample(total - STEP);
    for (f32 t = 0.f; t < total; t += STEP) {
        const present::Sample s = present::sample(t);
        maxSpeed = std::max(maxSpeed, glm::length(s.eye - prev.eye) / STEP);
        const glm::vec3 fa = glm::normalize(prev.look - prev.eye);
        const glm::vec3 fb = glm::normalize(s.look - s.eye);
        maxTurn = std::max(maxTurn, std::acos(std::clamp(glm::dot(fa, fb), -1.f, 1.f)) / STEP);
        f32 dd = std::fabs(s.timeOfDay - prev.timeOfDay);
        dd = std::min(dd, 1.f - dd);
        maxDay = std::max(maxDay, dd / STEP);
        prev = s;
    }
    char m[200];
    std::snprintf(m, sizeof(m), "камера не прыгает: наибольшая скорость %.1f м/с", (double)maxSpeed);
    check(maxSpeed < 50.f, m);
    std::snprintf(m, sizeof(m), "взгляд не дёргается: наибольший поворот %.2f рад/с", (double)maxTurn);
    check(maxTurn < 1.8f, m);
    std::snprintf(m, sizeof(m), "сутки не перескакивают: %.3f доли дня в секунду", (double)maxDay);
    check(maxDay < 0.5f, m);

    // ---- Камера не ныряет в землю и в воду ----
    {
        world::TerrainGenerator gen(present::SCENE_SEED);
        f32 worst = 1e9f, worstT = 0.f;
        for (f32 t = 0.f; t < total; t += 0.05f) {
            const present::Sample s = present::sample(t);
            const i32 x = (i32)std::floor(s.eye.x), z = (i32)std::floor(s.eye.z);
            const auto c = gen.column(x, z);
            const auto w = gen.hydrology().column(x, z, c.surface);
            const i32 top = std::max(c.surface, w.waterTop);
            const f32 clear = s.eye.y - (f32)(top + 1);
            if (clear < worst) { worst = clear; worstT = t; }
        }
        std::snprintf(m, sizeof(m), "камера над землёй и водой всегда: ближе всего %.2f м (t %.2f)",
                      (double)worst, (double)worstT);
        check(worst > 0.8f, m);
    }

    // ---- Текст: виден, пока камера стоит; в полёте его нет ----
    bool quietInFlight = true, readable = true;
    for (u32 i = 0; i < n; ++i) {
        const f32 a = present::shotStart(i);
        const f32 hold = present::shots()[i].hold;
        const present::Sample mid = present::sample(a + hold * 0.5f);
        readable &= mid.shot == i && !mid.transition && mid.textAlpha > 0.99f;
        const present::Sample fly = present::sample(a + hold + present::transitionAfter(i) * 0.5f);
        quietInFlight &= fly.transition && fly.textAlpha == 0.f &&
                         fly.shot == (i + 1) % n && fly.local < 0.f;
    }
    check(readable, "посреди кадра текст виден целиком");
    check(quietInFlight, "в перелёте текста нет, а номер — того кадра, куда летим");

    // ---- Небо: ночь — ночью, день — днём, радуга — при низком солнце ----
    auto at = [&](present::Beat b, f32 frac) {
        const u32 i = (u32)b;
        return present::sample(present::shotStart(i) + present::shots()[i].hold * frac);
    };
    bool daysOk = true;
    for (u32 i = 0; i < n; ++i) {
        world::DayCycle d;
        d.reset(at((present::Beat)i, 0.5f).timeOfDay);
        const bool night = (present::Beat)i == present::Beat::Night;
        daysOk &= night ? d.isNight() : d.sunElevation() > 0.1f;
    }
    check(daysOk, "ночь только в ночном кадре, остальные — при солнце");
    {
        const present::Sample w = at(present::Beat::Weather, 0.9f);
        world::DayCycle d;
        d.reset(w.timeOfDay);
        const glm::vec3 fwd = glm::normalize(w.look - w.eye);
        const f32 sunUp = std::asin(std::clamp(d.sunDirection().y, -1.f, 1.f));
        check(w.rainbow > 0.8f && w.rain < 0.1f, "к концу погоды дождь кончился, радуга встала");
        check(sunUp < glm::radians(40.f) && sunUp > 0.f,
              "солнце ниже сорока двух градусов — дуге есть где встать над горизонтом");
        check(glm::dot(fwd, d.sunDirection()) < -0.5f, "камера смотрит спиной к солнцу — на радугу");
        check(at(present::Beat::Weather, 0.1f).rain > 0.5f, "а в начале кадра идёт дождь");
    }

    // ---- Текст переведён, а числа в нём — правда ----
    {
        const config::Settings saved = config::settingsConst();
        config::settings().language = config::Language::Russian;
        config::L().setLanguage(config::Language::Russian);
        bool translated = true;
        std::string firstMissing;
        for (u32 i = 0; i < n; ++i) {
            const present::Shot& sh = present::shots()[i];
            for (const char* en : { sh.title, sh.body }) {
                if (std::strcmp(config::tr(en), en) == 0) {
                    translated = false;
                    if (firstMissing.empty()) firstMissing = en;
                }
            }
        }
        check(translated, "каждый заголовок и рассказ ролика переведён");
        if (!translated) std::printf("       нет перевода: %s\n", firstMissing.c_str());
        config::settings() = saved;
        config::L().setLanguage(saved.language);
    }
    std::snprintf(m, sizeof(m), "«57 рецептов» — столько и есть (%zu)", crafting::recipes().count());
    check(crafting::recipes().count() == 57, m);
    check((u32)mobs::MOB_COUNT - 1u == 12u, "«двенадцать видов существ» — столько и есть");
    check((u32)npc::NpcRole::Count == 7u, "«семь ролей» жителей — столько и есть");
}

void testPresentationEdits() {
    group("презентация: площадки сцены в мире ролика");
    world::blocks();
    char m[200];
    world::TerrainGenerator gen(present::SCENE_SEED);
    const present::Edits ed = present::buildEdits();

    std::vector<world::TerrainGenerator::Column> cols;
    auto build = [&](i32 cx, i32 cz, bool edits) {
        auto c = std::make_unique<world::Chunk>();
        c->coord = { cx, 0, cz };
        world::computeChunkColumns(gen, cx, cz, cols);
        world::generateChunkVoxels(*c, gen, cols.data(), present::SCENE_SEED);
        if (edits) present::applyEdits(ed, world::ChunkCoord{ cx, cz }, *c);
        return c;
    };
    auto at = [](const world::Chunk& c, i32 x, i32 y, i32 z) {
        return c.atIndex(world::chunkIndex(x - c.coord.x * world::CHUNK_SIZE, y,
                                          z - c.coord.z * world::CHUNK_SIZE));
    };
    const auto rock  = build(0, 0, true);
    // Стол может лечь на два чанка: каждый столбец — из своего.
    const present::BenchSite& bench = present::benchSite();
    const i32 benchCz = (i32)std::floor((f32)bench.z / (f32)world::CHUNK_SIZE);
    const i32 benchCx0 = (i32)std::floor((f32)bench.x0 / (f32)world::CHUNK_SIZE);
    const auto bench0 = build(benchCx0, benchCz, true);
    const auto bench1 = build(benchCx0 + 1, benchCz, true);
    auto benchAt = [&](i32 x, i32 y, i32 z) {
        const i32 cx = (i32)std::floor((f32)x / (f32)world::CHUNK_SIZE);
        return at(cx == benchCx0 ? *bench0 : *bench1, x, y, z);
    };
    const auto plain = build(0, 0, false);

    // Скала с рудой: целая, стоит на земле, без пустоты снизу.
    const glm::ivec3 ore = present::MINE_BLOCK;
    check(at(*rock, ore.x, ore.y, ore.z) == world::IRON_ORE, "руда для добычи на своём месте");
    bool grounded = true, stony = true;
    const auto& reg = world::blocks();
    for (i32 z = present::ROCK_Z0; z < present::ROCK_Z1; ++z)
        for (i32 x = present::ROCK_X0 + 1; x < present::ROCK_X1; ++x) {
            i32 y = world::CHUNK_SIZE_Y - 1;
            while (y > 0 && !reg.isSolid(at(*rock, x, y, z))) --y;
            stony &= y >= present::ROCK_BASE + 2;
            // От вершины вниз до рельефа — ни одного воздуха.
            i32 ground = world::CHUNK_SIZE_Y - 1;
            while (ground > 0 && !reg.isSolid(at(*plain, x, ground, z))) --ground;
            for (i32 yy = ground; yy <= y; ++yy) grounded &= reg.isSolid(at(*rock, x, yy, z));
        }
    check(stony, "скала поднимается над лугом");
    check(grounded, "и стоит на земле: под ней нет пустоты — не на ножках");

    // Стол предметов: столешница во всю длину.
    bool plank = true;
    for (i32 x = bench.x0; x <= bench.x1(); ++x)
        plank &= benchAt(x, bench.y, bench.z) == world::PLANK;
    check(plank, "стол предметов собран из досок во всю длину");
    // Место стола нашлось по миру ролика, и над землёй у стола пусто:
    // ни угла дома, ни забора, ни ствола — на строке стола, на строке,
    // где герой их выкладывает, и между ними (решение автора 22 октября
    // 2026; прежде угол дома стоял внутри расчистки, и герой упирался в
    // него на девятом предмете).
    {
        // Чанки вокруг стола — по одному на клетку, сколько их задето.
        std::map<std::pair<i32, i32>, std::unique_ptr<world::Chunk>> around;
        auto voxel = [&](i32 x, i32 y, i32 z) {
            const i32 cx = (i32)std::floor((f32)x / (f32)world::CHUNK_SIZE);
            const i32 cz = (i32)std::floor((f32)z / (f32)world::CHUNK_SIZE);
            auto& c = around[{ cx, cz }];
            if (!c) c = build(cx, cz, true);
            return at(*c, x, y, z);
        };
        u32 solid = 0;
        char where[64] = "";
        // Над землёй — над своим столбцом (луг гуляет на блок), до
        // четырёх блоков над столом: выше стоящий герой не заденет.
        for (i32 z = bench.z - 1; z <= bench.z + 3; ++z)
            for (i32 x = bench.x0 - 1; x <= bench.x1() + 1; ++x)
                for (i32 y = std::max(gen.surfaceHeight(x, z), bench.y) +
                             (z == bench.z && x >= bench.x0 && x <= bench.x1() ? 1 : 0);
                     y <= bench.y + 4; ++y) {
                    if (!reg.isSolid(voxel(x, y, z))) continue;
                    if (!solid) std::snprintf(where, sizeof(where), "(%d, %d, %d)", x, y, z);
                    ++solid;
                }
        std::snprintf(m, sizeof(m), "место стола нашлось (%d) у (%d, %d), над землёй у стола твёрдого: %u %s",
                      bench.found, bench.x0, bench.z, solid, where);
        check(bench.found && solid == 0, m);
    }

    // Расчистка: ни одного ствола на площадке скалы.
    bool clear = true;
    for (i32 z = 0; z < 8; ++z)
        for (i32 x = 0; x <= 16; ++x)
            for (i32 y = 1; y < world::CHUNK_SIZE_Y; ++y) {
                const u16 b = at(*rock, x, y, z);
                clear &= b != world::TRUNK && b != world::CACTUS_CORE;
            }
    check(clear, "площадка расчищена от деревьев");

    // Правки ложатся только в свой чанк.
    auto far = build(5, 5, false);
    auto farEdited = build(5, 5, true);
    check(sameVoxels(*far, *farEdited),
          "в чужой чанк правки сцены не попадают");
}

void testPresentationRuns() {
    group("презентация: живой мир ролика — жители, твари, герой под автопилотом");
    world::blocks();
    items::items();
    mobs::mobRegistry();
    npc::npcRegistry();
    world::particles().reset();
    jobs::gJobs.start(2);
    {
        present::Presentation P(3);
        check(P.world().seed() == present::SCENE_SEED, "мир ролика — своё зерно, не мир игрока");
        check(P.loading() && P.time() == 0.f, "сначала мир строится, время стоит");
        bool loaded = false;
        f32 lastProgress = 0.f;
        bool monotone = true;
        for (int i = 0; i < 3000 * SLOW_BUILD && !loaded; ++i) {
            P.update(1.f / 30.f);
            monotone &= P.loadProgress() + 1e-4f >= lastProgress || P.loadProgress() < 0.85f;
            lastProgress = P.loadProgress();
            loaded = !P.loading();
            if (!loaded) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        check(loaded, "мир ролика построился, ролик пошёл");
        check(monotone, "полоса загрузки не пятится назад");
        if (loaded) {
            char m[320];
            // Камера ролика — за каждым кадром: на сколько сдвинулась и
            // не стоит ли в твёрдом.
            // Где случилось худшее — в сообщение: кадр, перелёт ли, место.
            f32 maxStep = 0.f;
            u32 buried = 0, frames = 0;
            char stepAt[120] = "", buriedAt[120] = "";
            glm::vec3 lastEye = P.now().eye;
            auto where = [&](char* out, const glm::vec3& e) {
                std::snprintf(out, 120, "кадр %u%s %.1f с, (%.1f %.1f %.1f)", P.now().shot,
                              P.now().transition ? " в перелёте" : "", (double)P.now().local,
                              (double)e.x, (double)e.y, (double)e.z);
            };
            auto step = [&]() {
                P.update(1.f / 30.f);
                const glm::vec3 e = P.now().eye;
                const f32 d = glm::length(e - lastEye);
                if (d > maxStep) { maxStep = d; where(stepAt, e); }
                lastEye = e;
                ++frames;
                // Чанк не построен (дальность в проверке мала) — мир
                // считает его камнем, а камера в воздухе.
                const u16 b = P.world().getVoxel((i32)std::floor(e.x), (i32)std::floor(e.y), (i32)std::floor(e.z));
                if (P.world().isReadyAt((i32)std::floor(e.x), (i32)std::floor(e.z)) &&
                    world::blocks().isSolid(b) && buried++ == 0) {
                    where(buriedAt, e);
                    const usize n = std::strlen(buriedAt);
                    std::snprintf(buriedAt + n, sizeof(buriedAt) - n, ", блок %u", (unsigned)b);
                }
            };
            auto live = [&](f32 seconds) {
                for (int i = 0; i < (int)(seconds * 30.f); ++i) step();
            };
            // Выбор этапа — перелёт: долететь до показа кадра.
            auto arrive = [&]() {
                for (int i = 0; i < 30 * 8 && P.now().transition; ++i) step();
            };
            // Видна ли точка: угол между взглядом камеры и ней.
            auto inView = [&](const glm::vec3& at, f32 deg) {
                const present::Sample& s = P.now();
                const glm::vec3 a = glm::normalize(s.look - s.eye);
                const glm::vec3 b = at - s.eye;
                return glm::length(b) > 1e-3f &&
                       glm::dot(a, glm::normalize(b)) >= std::cos(glm::radians(deg));
            };
            auto heroChest = [&]() {
                return P.hero().controller.state().position + glm::vec3(0.f, 1.1f, 0.f);
            };
            auto& reg = P.registry();
            auto* inv = reg.get<items::Inventory>(P.hero().entity());
            auto countOf = [&](u16 item) {
                u32 n = 0;
                if (inv) for (const auto& s : inv->slots) if (s.itemId == item) n += s.count;
                return n;
            };
            // ---- Рисунок сценария — в воздухе настоящего мира ----
            //
            // Проверка сценария сверяет камеру с рельефом генератора; здесь
            // — с миром целиком: дома деревни, скала, стол. Глаз в начале
            // и в конце кадра не в твёрдом, и над ним два блока воздуха.
            {
                std::string bad;
                for (u32 i = 0; i < present::shotCount(); ++i) {
                    const present::Shot& sh = present::shots()[i];
                    for (const glm::vec3& e : { sh.eyeA, sh.eyeB }) {
                        const i32 x = (i32)std::floor(e.x), z = (i32)std::floor(e.z);
                        if (!P.world().isReadyAt(x, z)) continue;
                        for (i32 dy = 0; dy <= 2; ++dy) {
                            const u16 b = P.world().getVoxel(x, (i32)std::floor(e.y) + dy, z);
                            if (!world::blocks().isSolid(b)) continue;
                            char one[96];
                            std::snprintf(one, sizeof(one), " кадр %u (%.1f %.1f %.1f): блок %u на +%d;", i,
                                          (double)e.x, (double)e.y, (double)e.z, (unsigned)b, dy);
                            bad += one;
                            break;
                        }
                    }
                }
                check(bad.empty(), ("глаз сценария — в воздухе, над ним два блока воздуха" +
                                    (bad.empty() ? std::string() : ":" + bad)).c_str());
            }

            check(inv && inv->hotbarSlot(present::SLOT_PICKAXE).itemId == items::ITEM_IRON_PICKAXE &&
                      countOf(items::ITEM_TORCH) > 0,
                  "герой снаряжён, как игрок: кирка, факелы, сумка");

            // ---- Добыча: игровая добыча, а не блок по таблице ----
            //
            // Герой стоит у скалы с начала показа. Удары — Player::mine:
            // блок ломается, когда набито его время, руда падает добычей.
            auto rockOre = [&]() {
                u32 n = 0;
                for (i32 z = present::ROCK_Z0; z <= present::ROCK_Z0 + 1; ++z)
                    for (i32 y = present::ROCK_BASE; y <= present::ROCK_BASE + 4; ++y)
                        for (i32 x = present::ROCK_X0; x <= present::ROCK_X1; ++x) {
                            const u16 b = P.world().getVoxel(x, y, z);
                            n += b == world::IRON_ORE || b == world::GOLD_ORE;
                        }
                return n;
            };
            const u32 oreBefore = rockOre();
            const u32 bagOre = countOf(items::ITEM_IRON_ORE) + countOf(items::ITEM_GOLD_ORE);
            {
                const glm::vec3 eye = P.now().eye;
                P.go((u32)present::Beat::Mining);
                check(P.now().shot == (u32)present::Beat::Mining && P.now().transition,
                      "выбор этапа — перелёт к выбранному кадру");
                check(glm::length(P.now().eye - eye) < 1e-4f,
                      "и камера начинает его оттуда, где стояла, без скачка");
            }
            arrive();
            check(!P.now().transition && P.now().shot == (u32)present::Beat::Mining,
                  "камера долетела до кадра");
            bool framed = false;
            u32 heroSeen = 0, heroFrames = 0;
            for (int i = 0; i < 30 * 12; ++i) {
                step();
                framed |= P.target().hit;
                if (!P.now().transition) {
                    ++heroFrames;
                    heroSeen += inView(heroChest(), 30.f);
                }
            }
            std::snprintf(m, sizeof(m), "у руды герой в кадре: %u из %u кадров", heroSeen, heroFrames);
            check(heroFrames > 0 && heroSeen * 10 >= heroFrames * 9, m);
            const u32 oreAfter = rockOre();
            const u32 bagOreAfter = countOf(items::ITEM_IRON_ORE) + countOf(items::ITEM_GOLD_ORE);
            std::snprintf(m, sizeof(m), "руда на скале: было %u, стало %u; в сумке руды %u → %u",
                          oreBefore, oreAfter, bagOre, bagOreAfter);
            check(oreAfter < oreBefore && bagOreAfter > bagOre, m);
            check(framed, "рамка — на блоке, который герой бьёт");
            check(world::particles().liveCount() > 0 || oreAfter < oreBefore, "удары высекают крошку");

            // ---- Деревня: жители рождены спавнером и живут сами ----
            //
            // Каждый житель — со своим ИИ: позиции меняет он, а не
            // ролик; фаза шага растёт из скорости (entity::advanceBodies).
            // Никто не стоит в стене: деревня ролика — та же, что в
            // игре, и сквозь дома жители не ходят (находка П1 #179).
            // Днём: ночью жители по распорядку спят дома.
            P.go((u32)present::Beat::Village);
            arrive();
            // Мир ролика живёт тактом, а не шагом кадра (Р22, «тем же
            // тактом»): за две секунды — 120 тактов по 1/60 с, сколько бы
            // кадров их ни разбили; кадр в 1/30 с — два такта.
            {
                const u64 before = P.registry().sim().tick;
                live(2.f);
                const u64 ticks = P.registry().sim().tick - before;
                std::snprintf(m, sizeof(m), "мир ролика — тактом: за 2 с кадрами по 1/30 — %llu тактов",
                              (unsigned long long)ticks);
                check(ticks >= 119 && ticks <= 121, m);
            }
            auto& npcs = reg.pool<npc::NpcAI>();
            std::vector<std::pair<ecs::Entity, glm::vec3>> was;
            for (usize i = 0; i < npcs.size(); ++i) {
                const ecs::Entity e = npcs.entityAt((u32)i);
                if (const auto* tf = reg.get<ecs::Transform>(e)) was.push_back({ e, tf->position });
            }
            live(6.f);
            u32 moved = 0, stepping = 0, inWall = 0;
            for (const auto& [e, p0] : was) {
                if (!reg.alive(e)) continue;
                const auto* tf = reg.get<ecs::Transform>(e);
                if (!tf) continue;
                if (glm::length(tf->position - p0) > 0.5f) ++moved;
                if (const auto* g = reg.get<ecs::Gait>(e)) stepping += g->phase != 0.f;
                const glm::ivec3 c = glm::ivec3(glm::floor(tf->position + glm::vec3(0.f, 0.5f, 0.f)));
                if (world::blocks().isSolid(P.world().getVoxel(c.x, c.y, c.z))) ++inWall;
            }
            std::snprintf(m, sizeof(m), "жителей %zu; сами сдвинулись %u, шагают %u, в стене %u",
                          was.size(), moved, stepping, inWall);
            check(!was.empty() && moved > 0 && stepping > 0, m);
            check(inWall == 0, "ни один житель не стоит в стене дома");
            {
                // Камера — на жителях: у кадра живая цель, и взгляд
                // упирается в кого-то из них, а не в пустую площадь.
                f32 nearest = 1e9f;
                for (usize i = 0; i < npcs.size(); ++i)
                    if (const auto* tf = reg.get<ecs::Transform>(npcs.entityAt((u32)i)))
                        nearest = std::min(nearest, glm::length(tf->position - P.now().look));
                std::snprintf(m, sizeof(m), "камера деревни — на жителях: живая цель %d, до ближнего %.1f",
                              (int)P.director().live(), (double)nearest);
                check(P.director().live() && nearest < 8.f, m);
            }
            check(reg.pool<mobs::MobAI>().size() > 0, "твари в мире ролика есть — их ставит спавнер");

            // ---- Ремесло: кирка по рецепту, тем же действием, что кнопкой ----
            const u32 flintBefore = countOf(items::ITEM_FLINT_PICKAXE);
            P.go((u32)present::Beat::Crafting);
            arrive();
            // Смастерённая кирка потом уходит на стол предметов: считается,
            // сколько их было больше всего.
            u32 flintPeak = flintBefore;
            for (int k = 0; k < 30 * 12; ++k) {
                step();
                flintPeak = std::max(flintPeak, countOf(items::ITEM_FLINT_PICKAXE));
            }
            std::snprintf(m, sizeof(m), "кремнёвых кирок у героя: было %u, стало %u", flintBefore, flintPeak);
            check(flintPeak > flintBefore, m);

            // ---- Предметы: выложены на стол броском из сумки ----
            auto benchInBag = [&]() {
                u32 n = 0;
                for (u32 k = 0; k < present::BENCH_COUNT; ++k) n += countOf(present::BENCH_ITEMS[k]);
                return n;
            };
            const u32 bagBefore = benchInBag();
            P.go((u32)present::Beat::Items);
            arrive();
            live(14.f);
            u32 lying = 0, anywhere = 0;
            {
                auto& pool = reg.pool<items::ItemPickup>();
                anywhere = (u32)pool.size();
                for (usize i = 0; i < pool.size(); ++i) {
                    const ecs::Entity e = pool.entityAt((u32)i);
                    const auto* tf = reg.get<ecs::Transform>(e);
                    // На самой столешнице, а не под ногами у героя: брошенное
                    // о край стола падало вниз, и прежний счёт «в шести
                    // блоках от стола» засчитывал и его.
                    const present::BenchSite& b = present::benchSite();
                    if (tf && tf->position.x > (f32)b.x0 - 0.2f &&
                        tf->position.x < (f32)b.x1() + 1.2f &&
                        tf->position.z > (f32)b.z - 0.2f && tf->position.z < (f32)b.z + 1.2f &&
                        tf->position.y > (f32)b.y + 0.8f)
                        ++lying;
                }
            }
            std::snprintf(m, sizeof(m), "на столе лежит предметов: %u (всего лежит %u; для стола в сумке было %u, стало %u)",
                          lying, anywhere, bagBefore, benchInBag());
            // У стола на свободном месте ложатся все тринадцать (прежде —
            // восемь: на девятом герой упирался в угол дома); запас —
            // один предмет: иначе проверка пропустила бы стол, с которого
            // скатилась половина.
            check(lying + 1 >= present::BENCH_COUNT, m);

            // ---- Бой: тварь пришла сама, герой бьётся ----
            P.go((u32)present::Beat::Combat);
            arrive();
            u32 duelSeen = 0, duelFrames = 0;
            bool guarded = false, hurtOrDead = false;
            for (int i = 0; i < 30 * 16; ++i) {
                step();
                if (const auto* g = reg.get<combat::GuardState>(P.hero().entity()); g && g->up)
                    guarded = true;
                const ecs::Entity f = P.foe();
                // Ранена или повержена хоть одна за поединок: последняя в
                // конце окна могла только что прийти целой.
                if (f.valid()) {
                    if (!reg.alive(f)) hurtOrDead = true;
                    else if (const auto* h = reg.get<ecs::Health>(f); h && h->current < h->max)
                        hurtOrDead = true;
                }
                const auto* ftf = f.valid() && reg.alive(f) ? reg.get<ecs::Transform>(f) : nullptr;
                // Бой — когда тварь дошла: пока она идёт издалека,
                // камера отступает за ней, а не держит обоих сразу.
                if (P.now().transition || !ftf ||
                    glm::length(ftf->position - P.hero().controller.state().position) > 5.f)
                    continue;
                ++duelFrames;
                duelSeen += inView(heroChest(), 35.f) && inView(ftf->position + glm::vec3(0.f, 1.1f, 0.f), 35.f);
            }
            std::snprintf(m, sizeof(m), "в поединке оба бойца в кадре: %u из %u кадров", duelSeen, duelFrames);
            // Не все: твари приходят одна за другой, и на подходе новой
            // камера с полсекунды перестраивает кадр под двоих.
            check(duelFrames > 0 && duelSeen * 100 >= duelFrames * 85, m);
            const ecs::Entity foe = P.foe();
            check(foe.valid(), "на поединок пришла тварь — поставил спавнер тварей, ведёт её ИИ");
            check(hurtOrDead, "и герой бьётся с ней по-настоящему: она ранена или повержена");
            check(guarded, "на замах разбойника герой закрывается: защита поднималась");

            // ---- Ночь: факелы встали у колодца ----
            // С кадра погоды: перед ночью герой идёт к колодцу через
            // полдеревни, как идёт он в ролике.
            (void)P.takeLightsChanged();
            P.go((u32)present::Beat::Weather);
            arrive();
            live(28.f);
            u32 torches = 0;
            const glm::vec3 well = P.well();
            for (i32 dz = -10; dz <= 10; ++dz)
                for (i32 dx = -10; dx <= 10; ++dx)
                    for (i32 y = (i32)well.y - 6; y <= (i32)well.y + 8; ++y)
                        torches += P.world().getVoxel((i32)well.x + dx, y, (i32)well.z + dz) == world::TORCH;
            std::snprintf(m, sizeof(m), "у колодца поставлено факелов: %u", torches);
            check(torches >= 1, m);
            check(P.takeLightsChanged(), "и рендер узнаёт о них сразу, а не по таймеру");

            // «Далее»: перелёт к следующему кадру с того места, где
            // камера стоит; в перелёте — к кадру за ним.
            P.go(2);
            arrive();
            {
                const glm::vec3 eye = P.now().eye;
                P.next();
                check(P.now().shot == 3 && P.now().transition && glm::length(P.now().eye - eye) < 1e-4f,
                      "«далее» — перелёт к следующему кадру, без скачка");
                live(1.f);
                P.next();
                check(P.now().shot == 4 && P.now().transition, "«далее» в перелёте — к кадру за ним");
                arrive();
                check(P.now().shot == 4 && !P.now().transition, "и камера долетает");
            }

            // Камера за весь показ: без скачков и не в толще земли.
            std::snprintf(m, sizeof(m), "камера за %u кадров: самый длинный шаг %.2f блока (%s)",
                          frames, (double)maxStep, stepAt);
            check(maxStep < 1.6f, m);
            std::snprintf(m, sizeof(m), "камера в твёрдом блоке: %u кадров (первый — %s)", buried, buriedAt);
            check(buried == 0, m);

            // Мир идёт только вперёд: выбор этапа не перематывает его.
            const f32 clock = P.worldTime();
            P.go(0);
            check(P.worldTime() == clock && clock > 60.f, "выбор этапа переводит камеру, а не время мира");

            // Такт ролика — такт сеанса мира, а не его копия (аудит
            // AA-готовности, ARCH-004): огонь, спавнеры и поселения — службы
            // реестра ролика, сеанс прожил такты.
            const game::WorldSession& ws = P.session();
            check(!ws.fresh && ws.registry.sim().seed == present::SCENE_SEED && ws.registry.sim().tick > 0,
                  "мир ролика живёт тактами своего сеанса");
            check(P.registry().service<world::FireField>() == &ws.fire &&
                      P.registry().service<mobs::Spawner>() == ws.spawner.get() && ws.trapSpawner &&
                      P.registry().service<settlement::Settlements>() != nullptr,
                  "огонь, спавнеры и поселения ролика — его сеанса");
            {
                const std::string src = readSource("app/src/main/cpp/src/present/presentation.cpp");
                check(src.find("session_.tick(") != std::string::npos &&
                          src.find("mobs::updateMobs(") == std::string::npos &&
                          src.find("npc::updateNpcs(") == std::string::npos &&
                          src.find("updateWithHash(") == std::string::npos,
                      "у ролика нет своей копии такта");
            }

            // Уход: чанки ролика отдаются рендеру поимённо.
            usize forgotten = 0;
            P.forgetAll([&](const world::ChunkCoord&) { ++forgotten; });
            check(forgotten == P.world().loadedChunks() && forgotten > 0,
                  "при уходе рендер забывает каждый чанк ролика");
        }
    }
    world::particles().reset();
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Подъём заслонённой камеры ролика: вниз — не быстрее предела по дуге.
//
// Подъём на длинной стреле был ограничен линейной скоростью, а спуск шёл
// долей пути за кадр: на стреле длиннее ~31 блока (MAX_PULL такое
// допускает) шаг глаза в кадр переходил порог testPresentationRuns — 1,6
// блока (проверяющий PR #198). Здесь — сам шаг, без мира ролика.
// ------------------------------------------------------------
void testCameraRiseIsBounded() {
    group("ролик: заслонённая камера поднимается и опускается без скачка");
    char m[200];
    f32 worst = 0.f, worstLen = 0.f;
    bool reaches = true, climbs = true;
    for (const f32 len : { 8.f, 20.f, 31.f, 40.f, 60.f, 90.f })
        for (const f32 dt : { 1.f / 60.f, 1.f / 30.f, 0.1f }) {
            // Вниз с самого верха до рисунка сценария.
            f32 rise = 1.05f;
            for (int k = 0; k < (int)(20.f / dt) && rise > 1e-3f; ++k) {
                const f32 next = present::riseToward(rise, 0.f, len, dt);
                const f32 arc = std::fabs(next - rise) * len;
                // Порог шага — на кадр в 30 Гц: шаг длиннее кадра длиннее.
                const f32 perFrame = arc * (1.f / 30.f) / dt;
                if (perFrame > worst) { worst = perFrame; worstLen = len; }
                climbs = climbs && next <= rise;
                rise = next;
            }
            reaches = reaches && rise < 0.01f;
            // Вверх — к цели и не дальше неё.
            const f32 up = present::riseToward(0.f, 0.3f, len, dt);
            climbs = climbs && up > 0.f && up <= 0.3f;
        }
    std::snprintf(m, sizeof(m), "спуск: самый длинный шаг глаза %.2f блока за кадр 30 Гц (стрела %.0f) — "
                  "меньше 1,6", (double)worst, (double)worstLen);
    check(worst < 1.6f, m);
    check(reaches, "и спуск доходит до рисунка сценария за 20 с на любой стреле");
    check(climbs, "спуск не поднимает камеру, подъём идёт к цели и не дальше");
}

void testPresentationScreen() {
    group("презентация: кнопка в меню, экран, выход");
    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};

    UiRig rig(2400, 1080, 420);
    rig.sys.enterMainMenu();
    rig.tap([&] { return rig.sys.mainMenuLayout().buttons[2]; });
    check(rig.sys.screen == ui::Screen::Presentation, "презентация открывается из главного меню");
    check(rig.sys.paused() && !ui::UiSystem::hudVisibleUnder(ui::Screen::Presentation),
          "в ролике нет ни управления, ни HUD");
    check(rig.sys.presentation.loading, "экран начинается с загрузки");
    rig.sys.onBackPressed();
    check(rig.sys.screen == ui::Screen::MainMenu && rig.sys.atMainMenu,
          "«назад» закрывает ролик в главное меню");

    rig.tap([&] { return rig.sys.mainMenuLayout().buttons[2]; });
    presentationView(rig.sys.presentation, 4);
    int nexts = 0;
    rig.sys.onPresentationNext = [&]() { ++nexts; };
    rig.tap([&] { return rig.sys.presentationLayout().next; });
    check(nexts == 1, "«далее» зовёт движок");
    // Выбор этапа: сетка открывается кнопкой, этап — касанием.
    int went = -1;
    rig.sys.onPresentationGoto = [&](u32 s) { went = (int)s; };
    rig.tap([&] { return rig.sys.presentationLayout().stages; });
    check(rig.sys.presentationPicker, "«этапы» открывают выбор этапа");
    rig.tap([&] { return rig.sys.presentationLayout().stageCells[7]; });
    check(went == 7 && !rig.sys.presentationPicker,
          "касание этапа переходит к нему и закрывает выбор");
    rig.tap([&] { return rig.sys.presentationLayout().stages; });
    rig.sys.onBackPressed();
    check(!rig.sys.presentationPicker && rig.sys.screen == ui::Screen::Presentation,
          "«назад» сперва закрывает выбор, а не ролик");
    rig.tap([&] { return rig.sys.presentationLayout().stages; });
    rig.tap([&] {
        const ui::PresentationLayout L = rig.sys.presentationLayout();
        return ui::Rect{ L.barTop.x + 4.f, L.barTop.y + L.barTop.h + 4.f, 8.f, 8.f };
    });
    check(!rig.sys.presentationPicker && rig.sys.screen == ui::Screen::Presentation,
          "касание мимо сетки закрывает выбор");

    rig.tap([&] { return rig.sys.presentationLayout().close; });
    check(rig.sys.screen == ui::Screen::MainMenu, "крестик — тоже в главное меню");

    // Раскладка: кнопки не мельче пальца, текст между полосами.
    struct Size { i32 w, h, dpi; };
    for (const Size& sz : { Size{ 2400, 1080, 420 }, Size{ 1280, 720, 320 }, Size{ 640, 360, 160 } }) {
        UiRig r(sz.w, sz.h, sz.dpi);
        r.sys.enterMainMenu();
        r.sys.openScreen(ui::Screen::Presentation);
        r.frame();
        const ui::PresentationLayout L = r.sys.presentationLayout();
        const f32 minH = r.sys.layout().minCellH() - 0.5f;
        char m[160];
        std::snprintf(m, sizeof(m), "%dx%d: кнопки ролика не мельче пальца и не накрывают друг друга",
                      sz.w, sz.h);
        check(L.close.h >= minH && L.next.h >= minH && !rectsOverlap(L.close, L.next), m);
        std::snprintf(m, sizeof(m), "%dx%d: рассказ — между полосами, и ему есть место", sz.w, sz.h);
        check(L.text.y >= L.barTop.y + L.barTop.h && L.text.y + L.text.h <= L.barBottom.y &&
              L.text.h > (f32)sz.h * 0.3f, m);
        presentationView(r.sys.presentation, 2);
        const ui::PresentationLayout P = r.sys.presentationLayout();
        bool cellsOk = P.stageCount == present::shotCount() &&
                       !rectsOverlap(P.stages, P.next) && P.stages.h >= minH;
        for (u32 i = 0; i < P.stageCount; ++i) {
            const ui::Rect& c = P.stageCells[i];
            cellsOk &= c.h >= minH && c.y >= P.barTop.y + P.barTop.h &&
                       c.y + c.h <= P.barBottom.y && c.x >= 0.f && c.x + c.w <= (f32)sz.w;
            for (u32 j = i + 1; j < P.stageCount; ++j) cellsOk &= !rectsOverlap(c, P.stageCells[j]);
        }
        std::snprintf(m, sizeof(m), "%dx%d: кнопки этапов — все, не мельче пальца, между полосами",
                      sz.w, sz.h);
        check(cellsOk, m);
    }
    config::settings() = savedCfg;
    config::L().setLanguage(savedCfg.language);
}
