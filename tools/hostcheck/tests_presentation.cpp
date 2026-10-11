// ============================================================
// tools/hostcheck/tests_presentation.cpp — проверки Galdhold,
// ролик: сценарий, сцена, правки, экран.
//
// Общее — tests_common.h, порядок запуска — tests_main.cpp.
// ============================================================
#include "tests_common.h"


// ============================================================
// Презентация: ролик по отдельному миру
// ============================================================
//
// Всё в ролике — функция времени, и проверки держат это обещание:
// одно и то же время даёт одно и то же, камера не прыгает и не
// ныряет в землю, текст виден, пока камера стоит, и переведён, а
// мир ролика — не мир игрока.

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
    std::snprintf(m, sizeof(m), "«50 рецептов» — столько и есть (%zu)", crafting::recipes().count());
    check(crafting::recipes().count() == 50, m);
    check((u32)mobs::MOB_COUNT - 1u == 12u, "«двенадцать видов существ» — столько и есть");
    check((u32)npc::NpcRole::Count == 7u, "«семь ролей» жителей — столько и есть");
}

namespace {

/// Сцена на ровной земле: высота 49 везде. Сценарию и сцене мира не
/// нужно — ровно ради таких проверок они без него и живут.
present::Scene flatScene() {
    present::Scene sc;
    sc.init([](i32, i32) { return 49; });
    return sc;
}

} // namespace

void testPresentationScene() {
    group("презентация: сцена — актёры, добыча, события по времени");
    const present::Scene sc = flatScene();
    check(sc.ready(), "сцена готова");
    const f32 total = present::totalDuration();
    const f32 M = present::shotStart((u32)present::Beat::Mining);
    const f32 K = present::shotStart((u32)present::Beat::Combat);
    const f32 N = present::shotStart((u32)present::Beat::Night);

    // ---- Одно время — одни и те же актёры ----
    std::vector<present::Actor> a, b;
    bool same = true, keysUnique = true, oneHero = true;
    for (f32 t = 0.f; t < total; t += 0.77f) {
        sc.actors(t, a);
        sc.actors(t, b);
        same &= a.size() == b.size();
        for (usize i = 0; i < a.size() && i < b.size(); ++i)
            same &= a[i].key == b[i].key && a[i].pos == b[i].pos && a[i].yaw == b[i].yaw;
        u32 heroes = 0;
        for (usize i = 0; i < a.size(); ++i) {
            if (a[i].kind == present::ActorKind::Hero) ++heroes;
            for (usize j = i + 1; j < a.size(); ++j) keysUnique &= a[i].key != a[j].key;
        }
        oneHero &= heroes == 1;
    }
    check(same, "одно время — одни и те же актёры на тех же местах");
    check(keysUnique, "номера актёров не повторяются");
    check(oneHero, "герой в кадре всегда один");

    // ---- Никто не телепортируется и не бегает быстрее бега ----
    {
        std::map<u32, glm::vec3> last;
        f32 worstJump = 0.f, worstSpeed = 0.f;
        u32 worstKey = 0;
        for (f32 t = 0.f; t < total - 0.02f; t += 0.01f) {
            sc.actors(t, a);
            for (const present::Actor& x : a) {
                if (x.kind == present::ActorKind::Pickup) continue;
                auto it = last.find(x.key);
                if (it != last.end()) {
                    glm::vec3 d = x.pos - it->second;
                    d.y = 0.f;   // ступень террасы — это шаг, а не прыжок
                    const f32 j = glm::length(d);
                    if (j > worstJump) { worstJump = j; worstKey = x.key; }
                }
                last[x.key] = x.pos;
                worstSpeed = std::max(worstSpeed, x.speed);
            }
        }
        char m[160];
        std::snprintf(m, sizeof(m), "за сотую секунды никто не сдвигается больше чем на 12 см "
                      "(%.3f у №%u)", (double)worstJump, worstKey);
        check(worstJump < 0.12f, m);
        std::snprintf(m, sizeof(m), "скорость актёров не выше бега (%.2f м/с)", (double)worstSpeed);
        check(worstSpeed <= 7.5f, m);
    }

    // ---- Добыча: удар за ударом, потом блок исчезает ----
    f32 begin = -1.f, end = -1.f, lastProgress = -1.f;
    bool grows = true;
    for (f32 t = M; t < M + 10.f; t += 0.01f) {
        const present::MiningView v = sc.mining(t);
        if (v.active) {
            if (begin < 0.f) begin = t;
            end = t;
            grows &= v.progress >= lastProgress - 1e-5f;
            lastProgress = v.progress;
            grows &= v.block == sc.mineTarget() && v.blockType == world::IRON_ORE;
        }
    }
    check(begin > M && end > begin + 2.f, "по руде бьют несколько секунд подряд");
    check(grows, "набитая доля только растёт, и бьют всё тот же рудный блок");
    const present::TimedVoxel* ore = nullptr;
    for (const auto& tv : sc.timed()) if (tv.pos == sc.mineTarget()) ore = &tv;
    check(ore != nullptr, "добываемый блок меняется по ходу ролика");
    if (ore) {
        check(ore->at(begin) == world::IRON_ORE && ore->at(end + 0.2f) == world::AIR,
              "пока бьют — руда на месте, разбили — её нет");
        check(ore->at(0.f) == world::IRON_ORE, "новый круг ролика — руда снова на месте");
    }

    // ---- События: каждое один раз, как бы ни резали время на кадры ----
    std::vector<present::Event> whole, parts;
    sc.events(0.f, total, whole);
    for (f32 t = 0.f; t < total; t += 0.0167f) sc.events(t, std::min(total, t + 0.0167f), parts);
    auto count = [](const std::vector<present::Event>& v, present::Event::Kind k) {
        u32 c = 0;
        for (const auto& e : v) c += e.kind == k;
        return c;
    };
    using K_ = present::Event::Kind;
    check(whole.size() == parts.size(), "событий столько же, сколько при нарезке на кадры");
    check(count(whole, K_::Break) == 1, "руда ломается один раз");
    check(count(whole, K_::Chip) >= 5, "до этого — удар за ударом, с крошкой");
    check(count(whole, K_::Death) == 1 && count(whole, K_::Wound) == 4,
          "в поединке четыре раны и одна гибель");
    check(count(whole, K_::Pop) == 5, "искры: собранная кирка и четыре факела");

    // ---- Поединок: скелет приходит, бьёт, гибнет и исчезает ----
    auto foeAt = [&](f32 t) -> const present::Actor* {
        static std::vector<present::Actor> buf;
        sc.actors(t, buf);
        for (const auto& x : buf)
            if (x.kind == present::ActorKind::Mob && x.type == mobs::MOB_SKELETON) return &x;
        return nullptr;
    };
    check(foeAt(1.f) == nullptr, "в начале ролика скелета нет");
    const present::Actor* f1 = foeAt(K + 1.f);
    check(f1 && f1->death == 0.f, "к поединку скелет на месте и жив");
    bool winds = false;
    for (f32 t = K; t < K + 6.f; t += 0.02f)
        if (const present::Actor* f = foeAt(t)) winds |= f->swingLeft > 0.f && f->swingTotal > 0.f;
    check(winds, "скелет замахивается, прежде чем ударить");
    bool dies = false;
    for (f32 t = K + 6.f; t < K + 9.f; t += 0.02f)
        if (const present::Actor* f = foeAt(t)) dies |= f->death > 0.f;
    check(dies, "последний удар героя его убивает");
    check(foeAt(K + 10.f) == nullptr, "тело исчезает");

    // ---- Ночь: факелы горят только ночью ----
    u32 torches = 0;
    bool nightOnly = true;
    const f32 nightMid = N + present::shots()[(u32)present::Beat::Night].hold * 0.6f;
    for (const auto& tv : sc.timed()) {
        if (tv.during != world::TORCH) continue;
        ++torches;
        nightOnly &= tv.at(nightMid) == world::TORCH && tv.at(1.f) == world::AIR &&
                     tv.at(K) == world::AIR;
    }
    check(torches == 4, "у колодца четыре факела");
    check(nightOnly, "они горят ночью и не горят днём");

    // ---- Герой: с киркой у скалы, с мечом в бою, с факелом ночью ----
    auto heroAt = [&](f32 t) {
        sc.actors(t, a);
        for (const auto& x : a) if (x.kind == present::ActorKind::Hero) return x;
        return present::Actor{};
    };
    check(heroAt(M + 2.f).held == items::ITEM_STONE_PICKAXE, "у скалы в руке кирка");
    check(heroAt(K + 2.f).weapon == combat::WEAPON_IRON_SWORD, "в поединке — меч");
    check(heroAt(nightMid).held == items::ITEM_TORCH, "ночью — факел");
    bool swings = false;
    for (f32 t = M + 1.f; t < M + 3.f; t += 0.02f) swings |= heroAt(t).attack < -0.5f;
    check(swings, "по руде герой бьёт с замаха");
}

void testPresentationEdits() {
    group("презентация: площадки сцены в мире ролика");
    world::blocks();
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
        return c.voxels[world::chunkIndex(x - c.coord.x * world::CHUNK_SIZE, y,
                                          z - c.coord.z * world::CHUNK_SIZE)];
    };
    const auto rock  = build(0, 0, true);
    const auto bench = build(1, 0, true);
    const auto plain = build(0, 0, false);

    // Скала с рудой: целая, стоит на земле, без пустоты снизу.
    const present::Scene sc = flatScene();
    const glm::ivec3 ore = sc.mineTarget();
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
    for (i32 x = present::BENCH_X0; x <= present::BENCH_X1; ++x)
        plank &= at(*bench, x, present::BENCH_Y, present::BENCH_Z) == world::PLANK;
    check(plank, "стол предметов собран из досок во всю длину");

    // Расчистка: ни одного ствола на площадке скалы.
    bool clear = true;
    for (i32 z = 0; z < 8; ++z)
        for (i32 x = 7; x <= 25; ++x)
            for (i32 y = 1; y < world::CHUNK_SIZE_Y; ++y) {
                const u16 b = at(*rock, x, y, z);
                clear &= b != world::TRUNK && b != world::CACTUS_CORE;
            }
    check(clear, "площадка расчищена от деревьев");

    // Правки ложатся только в свой чанк.
    auto far = build(5, 5, false);
    auto farEdited = build(5, 5, true);
    check(std::memcmp(far->voxels.data(), farEdited->voxels.data(),
                      sizeof(far->voxels[0]) * far->voxels.size()) == 0,
          "в чужой чанк правки сцены не попадают");
}

void testPresentationRuns() {
    group("презентация: ролик в своём мире — загрузка, актёры, перемотка");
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
        for (int i = 0; i < 3000 && !loaded; ++i) {
            P.update(1.f / 30.f);
            monotone &= P.loadProgress() + 1e-4f >= lastProgress || P.loadProgress() < 0.85f;
            lastProgress = P.loadProgress();
            loaded = !P.loading();
            if (!loaded) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        check(loaded, "мир ролика построился, ролик пошёл");
        check(monotone, "полоса загрузки не пятится назад");
        if (loaded) {
            check(P.loadProgress() == 1.f && P.time() < 0.1f, "ролик начался с начала");

            // Сущности — у каждого актёра, герой — там, где его ставит сцена.
            const f32 creatures = present::shotStart((u32)present::Beat::Creatures) + 3.f;
            P.seek(creatures);
            std::vector<present::Actor> acts;
            P.scene().actors(P.time(), acts);
            usize mobsNeeded = 0, npcsNeeded = 0;
            for (const auto& x : acts) {
                mobsNeeded += x.kind == present::ActorKind::Mob;
                npcsNeeded += x.kind == present::ActorKind::Npc;
            }
            // Сущность появляется, как только построено место под ней.
            for (int i = 0; i < 60; ++i) {
                P.seek(creatures);
                if (P.registry().pool<mobs::MobAI>().size() >= mobsNeeded &&
                    P.registry().pool<npc::NpcAI>().size() >= npcsNeeded) break;
                P.update(0.f);
            }
            char m[160];
            std::snprintf(m, sizeof(m), "существ %zu из %zu, жителей %zu из %zu",
                          P.registry().pool<mobs::MobAI>().size(), mobsNeeded,
                          P.registry().pool<npc::NpcAI>().size(), npcsNeeded);
            check(P.registry().pool<mobs::MobAI>().size() == mobsNeeded &&
                  P.registry().pool<npc::NpcAI>().size() == npcsNeeded, m);
            // Площадки сцены — постоянные точки, а дома деревни ролика
            // ставит генератор по рельефу (world::villagePlots): новая
            // раскладка однажды поставила дом прямо на круг жителей, и
            // староста встал в стену, стражник — на крышу, гуляющие
            // ходили сквозь стены. Каждого жителя и героя на всём ролике —
            // мимо стен и комнат домов.
            {
                std::vector<world::VillagePlot> houses;
                const auto& gen = P.world().generator();
                for (i32 sz = -1; sz <= 1; ++sz)
                    for (i32 sx = -1; sx <= 1; ++sx) {
                        const world::VillageSite v = world::villageAt(sx, sz, present::SCENE_SEED, &gen);
                        world::VillagePlot plots[world::VILLAGE_PLOTS_MAX];
                        const u32 n = world::villagePlots(v, gen, present::SCENE_SEED, plots);
                        for (u32 i = 0; i < n; ++i)
                            if (plots[i].built) houses.push_back(plots[i]);
                    }
                int inside = 0;
                f32 firstAt = -1.f;
                std::vector<present::Actor> all;
                for (f32 t = 0.f; t < present::totalDuration(); t += 0.25f) {
                    P.scene().actors(t, all);
                    for (const auto& a : all) {
                        if (a.kind != present::ActorKind::Npc && a.kind != present::ActorKind::Hero) continue;
                        const i32 ax = (i32)std::floor(a.pos.x), az = (i32)std::floor(a.pos.z);
                        for (const auto& h : houses)
                            if (ax >= h.x && ax < h.x + h.w && az >= h.z && az < h.z + h.d) {
                                if (firstAt < 0.f) firstAt = t;
                                ++inside;
                                break;
                            }
                    }
                }
                std::snprintf(m, sizeof(m), "домов деревни ролика %zu; житель или герой в доме — %d раз (впервые на %.2f с)",
                              houses.size(), inside, (double)firstAt);
                check(!houses.empty() && inside == 0, m);
            }

            glm::vec3 heroPos{ 0.f };
            for (const auto& x : acts) if (x.kind == present::ActorKind::Hero) heroPos = x.pos;
            const auto* tf = P.registry().get<ecs::Transform>(P.hero().entity());
            check(tf && glm::length(tf->position - heroPos) < 1e-3f,
                  "модель героя стоит там, где его ставит сцена");

            // Перемотка к руде и за неё: блок в мире ролика — по времени.
            const glm::ivec3 o = P.scene().mineTarget();
            const f32 M = present::shotStart((u32)present::Beat::Mining);
            P.seek(M + 2.f);
            const u16 before = P.world().getVoxel(o.x, o.y, o.z);
            check(P.target().hit && P.target().block == o, "рамка — на блоке, который бьют");
            P.seek(M + 6.f);
            const u16 after = P.world().getVoxel(o.x, o.y, o.z);
            check(before == world::IRON_ORE && after == world::AIR,
                  "руда в мире ролика есть, пока её бьют, и пропадает после");
            P.seek(1.f);
            check(P.world().getVoxel(o.x, o.y, o.z) == world::IRON_ORE,
                  "перемотка назад возвращает руду");

            // Ночь: факелы встали в мир, рендер узнаёт об этом сразу.
            (void)P.takeLightsChanged();
            const f32 N = present::shotStart((u32)present::Beat::Night);
            P.seek(N + 5.f);
            u32 lit = 0;
            for (const auto& tv : P.scene().timed())
                if (tv.during == world::TORCH &&
                    P.world().getVoxel(tv.pos.x, tv.pos.y, tv.pos.z) == world::TORCH) ++lit;
            check(lit == 4, "ночью у колодца горят четыре факела");
            check(P.takeLightsChanged(), "и рендер узнаёт о них сразу, а не по таймеру");

            // «Далее»: следующий кадр, и сразу — без перелёта.
            P.seek(present::shotStart(2) + 1.f);
            P.next();
            check(P.now().shot == 3 && !P.now().transition, "«далее» — сразу следующий кадр");
            P.go(8);
            check(P.now().shot == 8 && !P.now().transition && P.now().local < 0.1f,
                  "выбор этапа — сразу к началу выбранного кадра");

            // Время идёт, события сыплют осколки.
            P.seek(M + 0.9f);
            world::particles().reset();
            for (int i = 0; i < 30; ++i) P.update(1.f / 30.f);
            check(world::particles().liveCount() > 0, "удары по руде высекают крошку");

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
