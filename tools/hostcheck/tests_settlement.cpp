// ============================================================
// tools/hostcheck/tests_settlement.cpp — проверки Galdhold,
// поселения: жители, время, события, регион, караваны, переселение.
//
// Общее — tests_common.h, порядок запуска — tests_main.cpp.
// ============================================================
#include "tests_common.h"
#include "content/identity.h"
#include "content/random_streams.h"
#include "settlement/situation.h"
#include "mobs/boss_profile.h"
#include "world/dungeon.h"
#include "settlement/stocks.h"
#include "npc/gather_world.h"
#include <unordered_set>

namespace {
/// Угрозы суток (INTEG-009) — мимо: порог «половины начального числа»
/// выше любого числа живых, и уносить угрозе некого. Для проверок, что
/// меряют другое — цикл догона, ход голода, помощь соседей: смерть от
/// зверей у двух сравниваемых путей своя и путала бы счёт. Сами угрозы —
/// testThreatsInVillageDay.
/// Логова — тоже мимо: без них спокойны и дороги (roadToll, SIM-004).
void withoutThreats(settlement::Settlement& s) { s.founders = ~0u; s.lairs.clear(); }
/// Только дороги спокойны: логов рядом нет, угрозы суток деревни — набег —
/// остаются.
[[maybe_unused]] void calmRoads(std::vector<settlement::Settlement>& v) { for (auto& s : v) s.lairs.clear(); }
void withoutThreats(std::vector<settlement::Settlement>& v) { for (auto& s : v) withoutThreats(s); }
} // namespace

// ------------------------------------------------------------
// Деревня помнит.
//
// Сдал квест — и мир остался ровно таким же: золото, опыт и
// репутация начислялись, деревня после работы игрока не менялась
// ничем. Это было единственное звено петли, где обратная связь шла
// только числами.
//
// Теперь за сделанное для деревни в ней зажигается факел — вид следа в
// мире: блок в дельте мира, он едет в сохранении. Памятью деревни факел
// не служит (INTEG-003; решение автора 2 ноября 2026): помнит она по
// журналу и списку помогавших (Settlements::remembersHelp).
// ------------------------------------------------------------
void testVillageRemembers() {
    group("деревня: за сделанное зажигается факел");

    world::blocks();
    items::items();
    mobs::mobRegistry();
    npc::npcRegistry();

    jobs::gJobs.start(2);

    constexpr u64 SEED = 0xDEED16ull;
    world::ChunkManager wd(SEED, 2);

    // Настоящая деревня в настоящем мире: перебираем супер-чанки,
    // пока не найдётся та, что и правда существует (в воде и на
    // круче villageAt их не ставит).
    world::VillageSite site{};
    for (i32 sz = -3; sz <= 3 && !site.exists; ++sz)
        for (i32 sx = -3; sx <= 3 && !site.exists; ++sx) {
            const auto v = world::villageAt(sx, sz, SEED, &wd.generator());
            if (v.exists) site = v;
        }
    check(site.exists, "деревня в мире нашлась");
    if (!site.exists) { jobs::gJobs.stop(); return; }

    char m[220];
    std::snprintf(m, sizeof(m), "колодец в (%d, %d, %d)",
                  site.center.x, site.center.y, site.center.z);
    check(true, m);

    // Чанки вокруг колодца — иначе ставить факел некуда: мир их
    // ещё не породил.
    if (!loadAroundWell(wd, site)) { jobs::gJobs.stop(); return; }

    // ---- 1. До работы следов нет ----
    check(world::villageDeeds(wd, site) == 0,
          "в нетронутой деревне факелов нет");

    // ---- 2. Один сданный квест — один факел ----
    check(world::lightVillageDeed(wd, site), "факел зажёгся");
    const u32 afterOne = world::villageDeeds(wd, site);
    std::snprintf(m, sizeof(m), "после первого факелов %u", afterOne);
    check(afterOne == 1, m);

    // ---- 3. Каждый следующий добавляет свой ----
    check(world::lightVillageDeed(wd, site), "второй факел зажёгся");
    check(world::villageDeeds(wd, site) == 2, "и он не встал на место первого");

    // ---- 4. Места кончаются, а не растут без счёта ----
    {
        u32 lit = 2;
        while (lit < world::VILLAGE_DEED_SPOTS + 4 &&
               world::lightVillageDeed(wd, site)) ++lit;
        const u32 total = world::villageDeeds(wd, site);
        std::snprintf(m, sizeof(m), "мест под факелы %u, зажжено %u",
                      (unsigned)world::VILLAGE_DEED_SPOTS, total);
        check(true, m);
        check(total <= world::VILLAGE_DEED_SPOTS,
              "деревня не превращается в костёр: мест ограниченное число");
        check(total >= 2, "но зажглось больше одного");
    }

    // ---- 4a. И каждый стоит на земле, а не висит в воздухе ----
    //
    // Кольцо радиусом в четыре блока задевает склон, и место под
    // факел ищется по высоте. Без опоры под ним факел выглядит
    // поломкой, а не наградой.
    {
        world::VoxelReader vr(wd);
        u32 lit = 0, floating = 0;
        for (u32 i = 0; i < world::VILLAGE_DEED_SPOTS; ++i) {
            const glm::ivec3 col = world::villageDeedSpot(site, i);
            for (i32 dy = 4; dy >= -4; --dy) {
                if (vr.at(col.x, col.y + dy, col.z) != world::TORCH) continue;
                ++lit;
                if (!vr.isSolid(col.x, col.y + dy - 1, col.z)) ++floating;
                break;
            }
        }
        std::snprintf(m, sizeof(m), "факелов %u, висящих в воздухе %u",
                      lit, floating);
        check(true, m);
        check(lit > 0, "факелы нашлись там, где их и ставили");
        check(floating == 0, "и каждый стоит на твёрдом");
    }

    // ---- 5. Факел — настоящий источник света ----
    //
    // Ради этого всё и делается: деревня, которой помогли, видна
    // ночью. Если бы блок света не давал, последствие было бы
    // невидимым.
    {
        const auto& def = world::blocks().get(world::TORCH);
        check(def.isEmissive != 0, "факел светит");
        check(def.lightLevel > 0, "и уровень света у него ненулевой");
    }

    // ---- 6. Жителя деревни узнают по его месту ----
    {
        const glm::ivec3 atWell = site.center;
        const world::VillageSite found = world::villageAtPoint(wd, atWell);
        check(found.exists && found.center == site.center,
              "стоящий у колодца принадлежит этой деревне");

        // А стоящий за тридевять земель — ничьей. Число заведомо
        // больше и радиуса принадлежности, и шага сетки деревень.
        const glm::ivec3 far{ site.center.x + 4000, site.center.y,
                              site.center.z + 4000 };
        const world::VillageSite none = world::villageAtPoint(wd, far);
        check(!none.exists || none.center != site.center,
              "а стоящий далеко — не из неё");
    }

    jobs::gJobs.stop();
}

// ------------------------------------------------------------
void testCourierWalksTheRoad() {
    group("караван в мире: караванщик на дороге, убит — груз на землю (шаг 4.5)");

    world::blocks();
    items::items();
    npc::npcRegistry();

    // Часы мира: распорядок жителя считается по ним. По умолчанию они
    // стоят на 0.30 суток — рабочие часы, как было до распорядка.
    world::DayCycle day;

    constexpr u64 SEED = 0x2A0D;
    jobs::gJobs.start(2);
    world::ChunkManager world(SEED, 3);

    const RoadPair pair = findRoadPair(world.generator(), SEED);
    check(pair.found, "деревни-соседки нашлись");
    if (!pair.found) { jobs::gJobs.stop(); return; }

    // Игрок стоит ровно посреди дороги: спавнер ищет ближайшую точку
    // отрезка и требует, чтобы до неё было не дальше семидесяти
    // метров.
    const glm::ivec3 A = pair.a.center, B = pair.b.center;
    const i32 mx = (A.x + B.x) / 2, mz = (A.z + B.z) / 2;
    const glm::vec3 playerPos{ (f32)mx + 0.5f,
                               (f32)world.generator().reliefHeight(mx, mz),
                               (f32)mz + 0.5f };

    const bool ready = loadUntilReady(world, playerPos, mx, mz);
    check(ready, "дорога под ногами построена");
    if (!ready) { jobs::gJobs.stop(); return; }

    ecs::Registry reg;
    npc::NpcSpawner spawner;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;

    // Караван в пути — запись поселения: от деревни A к деревне B, вышел
    // в полночь десятых суток, придёт в полночь одиннадцатых; сейчас —
    // середина пути, рядом с игроком.
    auto& settlements = spawner.settlements();
    const i32 ax = (i32)std::floor((f32)A.x / 256.f), az = (i32)std::floor((f32)A.z / 256.f);
    const i32 bx = (i32)std::floor((f32)B.x / 256.f), bz = (i32)std::floor((f32)B.z / 256.f);
    settlements.setTime(10.5 * DAY);
    settlement::Settlement* from = settlements.at(world.generator(), ax, az, SEED);
    settlement::Settlement* to   = settlements.at(world.generator(), bx, bz, SEED);
    check(from && to, "поселения на концах дороги построены");
    if (!from || !to) { jobs::gJobs.stop(); return; }
    from->outgoing.clear();
    from->links = { settlement::Link{ to->id, 1 } };
    settlement::Caravan cv;
    cv.to = to->id;
    cv.arrives = 11;
    cv.cargo = { settlement::Stock{ items::ITEM_BREAD, 12 } };
    from->outgoing.push_back(cv);
    const u64 key = settlement::caravanKey(from->id, to->id, 11);

    auto findCaravan = [&]() -> ecs::Entity {
        auto& pool = reg.pool<npc::NpcTag>();
        for (usize i = 0; i < pool.size(); ++i) {
            ecs::Entity e = pool.entityAt((u32)i);
            auto* t = pool.get(e);
            if (t && t->id == npc::NPC_COURIER && t->persistKey == key) return e;
        }
        return ecs::Entity{};
    };

    ecs::Entity driver{};
    for (int i = 0; i < 60 * 5 && !driver.valid(); ++i) {
        spawner.update(world, reg, sim::one({ ecs::Entity{}, playerPos }), SEED);
        driver = findCaravan();
    }
    check(driver.valid(), "караван в пути вышел в мир караванщиком");
    if (!driver.valid()) { jobs::gJobs.stop(); return; }

    auto* ai = reg.get<npc::NpcAI>(driver);
    auto* tf = reg.get<ecs::Transform>(driver);
    check(ai && tf && ai->state == npc::NpcAI::Travel, "он в пути");
    if (!ai || !tf) { jobs::gJobs.stop(); return; }
    {
        const glm::vec2 P{ tf->position.x, tf->position.z };
        const glm::vec2 mid{ (f32)(A.x + B.x) * 0.5f + 0.5f, (f32)(A.z + B.z) * 0.5f + 0.5f };
        check(glm::distance(P, mid) < 4.f, "там, докуда дошёл по часам мира, — на середине дороги");
        check(glm::distance(glm::vec2(ai->travelTarget.x, ai->travelTarget.z),
                            glm::vec2((f32)B.x + 0.5f, (f32)B.z + 0.5f)) < 0.01f,
              "и идёт к колодцу получателя");
    }

    // ---- Идёт темпом записи, без разворота (SIM-005) ----
    //
    // Прежде он шёл своей скоростью, 3,2 блока в секунду, — впятеро
    // быстрее записи, — доходил до соседа и ходил между колодцами
    // туда-обратно, пока запись не привезёт груз в полночь.
    {
        std::vector<settlement::CaravanView> views;
        auto recordAt = [&](glm::vec3& at) {
            views.clear();
            settlements.caravans(views);
            for (const auto& v : views)
                if (v.key == key) { at = v.position(); return true; }
            return false;
        };
        const f32 pace = ai->travelSpeed;
        const glm::vec3 b0 = ai->travelTarget;
        f32 worst = 0.f;
        bool turned = false, seen = true;
        const f32 dt = 1.f / 30.f;
        for (int i = 1; i <= 30 * 120; ++i) {
            settlements.setTime(10.5 * DAY + (f64)i * dt);
            npc::updateNpcs(world, reg, sim::one({ ecs::Entity{}, playerPos }), day, dt);
            turned |= glm::distance(ai->travelTarget, b0) > 0.01f;
            if (i % 30 == 0) {
                glm::vec3 at;
                seen = seen && recordAt(at);
                if (seen) worst = std::max(worst, glm::distance(glm::vec2(at.x, at.z),
                                                                glm::vec2(tf->position.x, tf->position.z)));
            }
        }
        char m[200];
        std::snprintf(m, sizeof(m), "темп записи %.2f блока/с (своя скорость %.1f); за 2 мин отстал от записи "
                      "не больше чем на %.1f блока, разворота %s", (double)pace,
                      (double)npc::npcRegistry().get(npc::NPC_COURIER).moveSpeed, (double)worst,
                      turned ? "был" : "нет");
        check(seen && pace > 0.f && pace < npc::npcRegistry().get(npc::NPC_COURIER).moveSpeed &&
                  worst < 6.f && !turned, m);

        // Постоял минуту — разговор, обход воды: запись ушла вперёд.
        // Спавнер раз в секунду сверяет темп с отставанием, и он
        // догоняет её за десятки секунд, а не к концу дороги
        // (settlement::travelPace; проверяющий PR #231).
        constexpr f64 STAND = 60.0;
        const f64 t0 = 10.5 * DAY + 120.0 + STAND;
        settlements.setTime(t0);
        glm::vec3 at0;
        const bool had = recordAt(at0);
        const f32 lag0 = had ? glm::distance(glm::vec2(at0.x, at0.z), glm::vec2(tf->position.x, tf->position.z))
                             : 0.f;
        f32 lag = lag0;
        for (int i = 1; i <= 30 * 40; ++i) {
            settlements.setTime(t0 + (f64)i * dt);
            npc::updateNpcs(world, reg, sim::one({ ecs::Entity{}, playerPos }), day, dt);
            if (i % 8 == 0) spawner.update(world, reg, sim::one({ ecs::Entity{}, playerPos }), SEED, 8.f * dt);
        }
        // Спавнер мог завести новых — указатели на составные части
        // берутся заново.
        tf = reg.alive(driver) ? reg.get<ecs::Transform>(driver) : nullptr;
        glm::vec3 at1;
        if (tf && recordAt(at1))
            lag = glm::distance(glm::vec2(at1.x, at1.z), glm::vec2(tf->position.x, tf->position.z));
        // Отстал — на столько, сколько запись прошла за стоянку (темп
        // записи — от длины дороги: у короткой он ниже).
        const f32 behind = pace * (f32)STAND;
        std::snprintf(m, sizeof(m), "постоял %.0f с при темпе %.2f — отстал на %.1f блока; через 40 с — на %.1f",
                      STAND, (double)pace, (double)lag0, (double)lag);
        check(had && tf && lag0 > 0.7f * behind && lag < std::max(1.5f, 0.2f * lag0), m);
    }

    // ---- Убит участником — груз на землю, каравана больше нет ----
    const ecs::Entity hero = reg.create();
    reg.add<ecs::PlayerTag>(hero, {});
    if (!reg.get<combat::StatusEffects>(driver)) reg.add<combat::StatusEffects>(driver, {});
    if (auto* se = reg.get<combat::StatusEffects>(driver)) se->lastAttacker = hero.id;
    if (auto* hp = reg.get<ecs::Health>(driver)) hp->current = 0.f;
    spawner.update(world, reg, sim::one({ ecs::Entity{}, playerPos }), SEED);
    u32 bread = 0;
    {
        auto& pool = reg.pool<items::ItemPickup>();
        for (usize i = 0; i < pool.size(); ++i)
            if (const auto* pk = pool.get(pool.entityAt((u32)i)); pk && pk->stack.itemId == items::ITEM_BREAD)
                bread += pk->stack.count;
    }
    check(bread == 12, "груз каравана лёг на землю — ровно то, что он вёз");
    check(!settlements.caravanOnRoad(from->id, key) && from->outgoing.empty(),
          "каравана в записи больше нет");
    bool lost = false;
    for (const auto& e : from->journal) lost = lost || e.type == settlement::EventType::CaravanLost;
    check(lost && from->touched, "у отправителя — событие «караван пропал в пути», регион тронут");
    check(settlements.robCaravan(from->id, key, 0).empty(), "второй раз его не отнять");

    // ---- Убит тварью или миром — гибель видна, караван цел (SIM-004) ----
    //
    // Исход каравана пишет угроза дороге суток (settlement::roadToll),
    // одинаково на глазах и вне: груз не падает, запись идёт дальше, а
    // караванщика до конца пути в мир не ставят.
    reg.destroy(driver);
    from->outgoing.push_back(cv);
    driver = ecs::Entity{};
    for (int i = 0; i < 60 * 5 && !driver.valid(); ++i) {
        spawner.update(world, reg, sim::one({ ecs::Entity{}, playerPos }), SEED);
        driver = findCaravan();
    }
    check(driver.valid(), "новый караван вышел в мир");
    if (driver.valid()) {
        if (auto* hp = reg.get<ecs::Health>(driver)) hp->current = 0.f;
        spawner.update(world, reg, sim::one({ ecs::Entity{}, playerPos }), SEED);
        u32 bread2 = 0, losses = 0;
        auto& pool = reg.pool<items::ItemPickup>();
        for (usize i = 0; i < pool.size(); ++i)
            if (const auto* pk = pool.get(pool.entityAt((u32)i)); pk && pk->stack.itemId == items::ITEM_BREAD)
                bread2 += pk->stack.count;
        for (const auto& e : from->journal) losses += e.type == settlement::EventType::CaravanLost ? 1u : 0u;
        check(bread2 == bread && losses == 1 && settlements.caravanOnRoad(from->id, key) &&
                  from->outgoing.size() == 1,
              "убит не участником — груз не упал, караван в записи идёт, события нет");
        reg.destroy(driver);
        bool again = false;
        for (int i = 0; i < 60 * 5 && !again; ++i) {
            spawner.update(world, reg, sim::one({ ecs::Entity{}, playerPos }), SEED);
            again = findCaravan().valid();
        }
        check(!again, "павшего караванщика до конца пути в мир не ставят");
    }

    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Переселенец в мире (этап 4, шаг 4.7)
// ------------------------------------------------------------
//
// Житель в пути к соседу — запись поселения, откуда он ушёл; рядом с
// участником он выходит в мир своим обликом на дороге между колодцами
// и идёт к колодцу соседа. Убит — до соседа не дойдёт; дошёл — живёт у
// соседа одной сущностью.
void testMigrantWalksTheRoad() {
    group("переселенец в мире: идёт по дороге, убитый не дойдёт, пришедший — у соседа (шаг 4.7)");

    world::blocks();
    items::items();
    npc::npcRegistry();

    constexpr u64 SEED = 0x2A0D;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    jobs::gJobs.start(2);
    world::ChunkManager world(SEED, 3);
    ecs::Registry reg;
    npc::NpcSpawner spawner;
    auto& settlements = spawner.settlements();
    settlements.setTime(10.5 * DAY);

    // Поселение с соседом по дороге своего региона.
    settlement::Settlement* from = nullptr;
    for (i32 r = 0; r < 8 && !from; ++r)
        for (i32 a = -r; a <= r && !from; ++a)
            for (i32 b = -r; b <= r && !from; ++b) {
                if (std::max(std::abs(a), std::abs(b)) != r) continue;
                settlement::Settlement* s = settlements.at(world.generator(), a, b, SEED);
                if (s && !s->links.empty() && s->residents.size() > 3) from = s;
            }
    settlement::Settlement* to = from ? settlements.find(from->links.front().to) : nullptr;
    check(from && to, "поселение с соседом по дороге региона нашлось");
    if (!from || !to) { jobs::gJobs.stop(); return; }
    from->links = { settlement::Link{ to->id, 1 } };

    const glm::ivec3 A = from->site.center, B = to->site.center;
    const i32 mx = (A.x + B.x) / 2, mz = (A.z + B.z) / 2;
    const glm::vec3 playerPos{ (f32)mx + 0.5f, (f32)world.generator().reliefHeight(mx, mz),
                               (f32)mz + 0.5f };
    const bool ready = loadUntilReady(world, playerPos, mx, mz);
    check(ready, "середина дороги построена");
    if (!ready) { jobs::gJobs.stop(); return; }

    // Житель уходит: в полночь десятых суток вышел, в полночь
    // одиннадцатых придёт; сейчас — середина пути.
    auto sendOff = [&](u64 only = 0) -> u64 {
        for (usize k = from->residents.size(); k-- > 0;) {
            const settlement::Resident& r = from->residents[k];
            if (!r.alive || r.job == settlement::Profession::Elder) continue;
            if (only != 0 && r.key != only) continue;
            settlement::Migrant mg;
            mg.who = r;
            mg.to = to->id;
            mg.arrives = 11;
            from->leaving.push_back(mg);
            from->departed.insert(std::lower_bound(from->departed.begin(), from->departed.end(), r.key),
                                  r.key);
            from->residents.erase(from->residents.begin() + (std::ptrdiff_t)k);
            return mg.who.key;
        }
        return 0;
    };
    auto withKey = [&](u64 key) {
        std::vector<ecs::Entity> out;
        auto& pool = reg.pool<npc::NpcTag>();
        for (usize i = 0; i < pool.size(); ++i) {
            const ecs::Entity e = pool.entityAt((u32)i);
            if (const auto* t = pool.get(e); t && t->persistKey == key) out.push_back(e);
        }
        return out;
    };
    // Где стоит игрок: посреди дороги, а для жителей, стоящих в
    // деревне, — у её колодца (житель встаёт только в построенный чанк).
    glm::vec3 viewer = playerPos;
    auto tick = [&](int n) {
        for (int i = 0; i < n; ++i) spawner.update(world, reg, sim::one({ ecs::Entity{}, viewer }), SEED);
    };

    const u64 first = sendOff();
    u16 type = 0;
    for (const auto& mg : from->leaving) if (mg.who.key == first) type = mg.who.npcType;
    std::vector<ecs::Entity> found;
    for (int i = 0; i < 60 * 6 && found.empty(); ++i) { tick(1); found = withKey(first); }
    check(first != 0 && found.size() == 1, "житель в пути вышел в мир — одной сущностью");
    if (found.size() != 1) { jobs::gJobs.stop(); return; }
    {
        const ecs::Entity e = found.front();
        const auto* tag = reg.get<npc::NpcTag>(e);
        const auto* ai = reg.get<npc::NpcAI>(e);
        const auto* tf = reg.get<ecs::Transform>(e);
        const glm::vec2 well{ (f32)B.x + 0.5f, (f32)B.z + 0.5f };
        check(tag && tag->id == type && tag->home == from->id, "своим обликом, и пока в пути — из своей деревни");
        check(ai && ai->state == npc::NpcAI::Travel &&
                  glm::distance(glm::vec2(ai->travelTarget.x, ai->travelTarget.z), well) < 0.01f &&
                  glm::distance(glm::vec2(ai->homePos.x, ai->homePos.z), well) < 0.01f,
              "идёт к колодцу соседа, и возвращаться ему некуда");
        check(tf && glm::distance(glm::vec2(tf->position.x, tf->position.z),
                                  glm::vec2((f32)(A.x + B.x) * 0.5f + 0.5f, (f32)(A.z + B.z) * 0.5f + 0.5f)) < 4.f,
              "там, докуда дошёл по часам мира, — на середине дороги");

        // ---- Убит в пути ----
        if (auto* hp = reg.get<ecs::Health>(e)) hp->current = 0.f;
        tick(1);
        bool event = false;
        for (const auto& ev : from->journal)
            event = event || (ev.type == settlement::EventType::ResidentKilled && ev.target == first);
        check(event && !settlements.migrantOnRoad(from->id, first) && from->touched,
              "убит в пути — событие у его деревни, в пути его больше нет");
    }

    // ---- Стоял в мире, когда полночь увела его, — поворачивает к дороге ----
    {
        viewer = { (f32)A.x + 0.5f, (f32)A.y, (f32)A.z + 0.5f };
        check(loadUntilReady(world, viewer, A.x, A.z), "деревня, откуда уходят, построена");
        tick(60 * 2);
        u64 standing = 0;
        for (const auto& res : from->residents) {
            if (!res.alive || res.job == settlement::Profession::Elder) continue;
            if (withKey(res.key).size() == 1) { standing = res.key; break; }
        }
        check(standing != 0, "жители деревни стоят в мире");
        if (standing != 0) {
            sendOff(standing);
            tick(3);
            const auto now = withKey(standing);
            const auto* ai = now.size() == 1 ? reg.get<npc::NpcAI>(now.front()) : nullptr;
            check(ai && ai->state == npc::NpcAI::Travel &&
                      glm::distance(glm::vec2(ai->travelTarget.x, ai->travelTarget.z),
                                    glm::vec2((f32)B.x + 0.5f, (f32)B.z + 0.5f)) < 0.01f,
                  "житель, стоявший в мире, повернул к соседу — тот же, а не второй");
        }
    }

    // ---- Дошёл — живёт у соседа ----
    viewer = playerPos;
    check(loadUntilReady(world, viewer, mx, mz), "середина дороги снова построена");
    const u64 second = sendOff();
    found.clear();
    for (int i = 0; i < 60 * 6 && found.empty(); ++i) { tick(1); found = withKey(second); }
    check(second != 0 && found.size() == 1, "второй путник — на дороге");
    settlements.setTime(11.3 * DAY);
    tick(60 * 4);
    found = withKey(second);
    const settlement::Resident* r = to->resident(second);
    bool killedFirst = true;
    for (const auto& x : to->residents) killedFirst = killedFirst && x.key != first;
    check(r && r->alive && r->newcomer && !settlements.migrantOnRoad(from->id, second),
          "в полночь прихода он — в жителях соседа, пришлым");
    check(killedFirst, "убитый в пути к соседу не пришёл");
    // Пришёл — уходит с дороги, и вселяет его сосед у себя: смотреть
    // туда, где он теперь живёт. Сосед бывает дальше дальности мира от
    // середины дороги (дорога длиннее двух дальностей).
    viewer = { (f32)B.x + 0.5f, (f32)B.y, (f32)B.z + 0.5f };
    check(loadUntilReady(world, viewer, B.x, B.z), "деревня соседа построена");
    tick(60 * 2);
    found = withKey(second);
    const auto* tag = found.size() == 1 ? reg.get<npc::NpcTag>(found.front()) : nullptr;
    check(found.size() == 1 && tag && tag->home == to->id,
          "и в мире он один — уже житель соседа");

    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Роль погибшего наследуют (аудит AA-готовности, SETL-004; решение
// автора 31 октября 2026).
//
// Погибший староста, торговец, кузнец или лекарь не заменялся никогда:
// деревня навсегда теряла задания, прилавок, починку или лечение.
// Теперь в полночь его дело принимает работник деревни, а нет такого —
// работник соседа приходит и принимает его по приходе.
// ------------------------------------------------------------
void testRoleIsInherited() {
    group("поселение: роль погибшего — наследнику, иначе пришлому");
    using settlement::Profession;
    world::blocks();
    items::items();
    npc::npcRegistry();

    constexpr u64 SEED = 0x1E1Bu;
    world::TerrainGenerator gen(SEED);
    const f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    settlement::Settlements store;
    store.setTime(2.0 * DAY + 3.0);
    settlement::Settlement* s = store.at(gen, 0, 0, SEED);
    check(s != nullptr, "стартовая деревня");
    if (!s) return;
    auto holder = [](const settlement::Settlement& v, Profession p) -> const settlement::Resident* {
        for (const settlement::Resident& r : v.residents)
            if (r.alive && r.job == p) return &r;
        return nullptr;
    };
    const settlement::Resident* trader = holder(*s, Profession::Trader);
    check(trader != nullptr, "в деревне есть торговец");
    if (!trader) return;
    const u64 dead = trader->key;
    check(store.markDead(s->id, dead), "торговец погиб");
    settlement::EventId death = 0;
    for (const settlement::Event& e : s->journal)
        if (e.type == settlement::EventType::ResidentKilled && e.target == dead) death = e.id;

    // Полночь — дело принял работник.
    store.setTime(3.0 * DAY + 3.0);
    s = store.at(gen, 0, 0, SEED);
    const settlement::Resident* heir = s ? holder(*s, Profession::Trader) : nullptr;
    check(heir && heir->heir && heir->key != dead && heir->npcType == npc::NPC_TRADER,
          "в полночь дело торговца принял работник деревни");
    bool told = false;
    if (s && heir)
        for (const settlement::Event& e : s->journal)
            told = told || (e.type == settlement::EventType::Inherited && e.target == heir->key &&
                            e.cause == death);
    check(told, "в журнале — «принял дело», и причина — гибель торговца");
    if (!s || !heir) return;
    const u64 heirKey = heir->key;

    // Сохранение — наследник остаётся торговцем.
    save::ByteWriter w;
    store.write(w);
    settlement::Settlements loaded;
    save::ByteReader rd(w.data());
    check(loaded.read(rd), "записано и прочитано");
    loaded.setTime(3.0 * DAY + 3.0);
    settlement::Settlement* s2 = loaded.at(gen, 0, 0, SEED);
    const settlement::Resident* again = s2 ? s2->resident(heirKey) : nullptr;
    check(again && again->alive && again->heir && again->job == Profession::Trader &&
              again->npcType == npc::NPC_TRADER,
          "после загрузки наследник — по-прежнему торговец");
    if (!s2) return;

    // Работников не осталось — дело приносит пришлый от соседа.
    if (s2->links.empty()) {
        check(true, "у деревни нет соседей по дороге — пришлого ждать неоткуда (пропуск)");
        return;
    }
    std::vector<u64> doomed;
    for (const settlement::Resident& r : s2->residents)
        if (r.alive && (r.job == Profession::Trader || r.job == Profession::Farmer ||
                        r.job == Profession::Woodcutter || r.job == Profession::Miner ||
                        r.job == Profession::Hunter))
            doomed.push_back(r.key);
    for (u64 k : doomed) loaded.markDead(s2->id, k);
    // Еда на складе есть, работников нет: пришлого здесь прокормят
    // (feedsOneMore) — в голодную деревню его бы не послали.
    s2->put(items::ITEM_BREAD, 400);
    // Сосед в пути до шести суток; роль торговца ждёт пришлого.
    bool filled = false;
    for (int d = 4; d <= 12 && !filled; ++d) {
        loaded.setTime((f64)d * DAY + 3.0);
        s2 = loaded.at(gen, 0, 0, SEED);
        const settlement::Resident* t = s2 ? holder(*s2, Profession::Trader) : nullptr;
        filled = t && t->newcomer && t->heir;
    }
    check(filled, "работников нет — дело торговца принял пришлый от соседа");
}

void testDeadNpcStaysDead() {
    group("NPC: убитый не возвращается");

    world::blocks();
    items::items();
    npc::npcRegistry();

    constexpr u64 SEED = 4242;
    // Жители встают только в построенных чанках (NpcSpawner): мир
    // вокруг деревни строится, как у игрока, с дальностью шире деревни.
    world::ChunkManager mgr(SEED, 3);

    // Та же деревня, что и в проверке домов, и найденная тем же
    // способом — через общую раскладку, а не копию её правил.
    world::VillageSite site;
    settlement::SettlementId homeId = 0;
    for (i32 r = 0; r < 12 && !site.exists; ++r)
        for (i32 a = -r; a <= r && !site.exists; ++a)
            for (i32 b = -r; b <= r && !site.exists; ++b) {
                if (std::max(std::abs(a), std::abs(b)) != r) continue;
                const auto s2 = world::villageAt(a, b, SEED, &mgr.generator());
                if (s2.exists) { site = s2; homeId = settlement::settlementId(a, b); }
            }
    if (!site.exists) { check(false, "деревня не нашлась"); return; }
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    if (!loadAroundWell(mgr, site)) { jobs::gJobs.stop(); return; }

    const glm::vec3 home{
        (f32)site.center.x,
        (f32)mgr.generator().reliefHeight(site.center.x, site.center.z),
        (f32)site.center.z };

    ecs::Registry reg;
    npc::NpcSpawner spawner;

    auto pump = [&](const glm::vec3& pos, int frames) {
        for (int i = 0; i < frames; ++i) spawner.update(mgr, reg, sim::one({ ecs::Entity{}, pos }), SEED);
    };
    auto liveKeys = [&](ecs::Registry& r) {
        std::set<u64> out;
        auto& pool = r.pool<npc::NpcAI>();
        for (usize i = 0; i < pool.size(); ++i) {
            auto* tag = r.get<npc::NpcTag>(pool.entityAt((u32)i));
            if (tag && tag->persistKey) out.insert(tag->persistKey);
        }
        return out;
    };

    pump(home, 60);
    const std::set<u64> born = liveKeys(reg);
    check(born.size() >= 5, "жители деревни вселились");
    check(born.size() == reg.pool<npc::NpcAI>().size(),
          "и у каждого свой постоянный ключ, а не общий");
    if (born.empty()) return;

    // ---- Убиваем одного ----
    //
    // Убийца — отдельная сущность: смерть жителя — событие поселения,
    // и в нём записано, кто её причина.
    const u64 victim = *born.begin();
    const ecs::Entity killer = reg.create();
    {
        auto& pool = reg.pool<npc::NpcAI>();
        for (usize i = 0; i < pool.size(); ++i) {
            ecs::Entity e = pool.entityAt((u32)i);
            auto* tag = reg.get<npc::NpcTag>(e);
            if (!tag || tag->persistKey != victim) continue;
            if (auto* hp = reg.get<ecs::Health>(e)) hp->current = 0.f;
            if (auto* ai = pool.get(e)) ai->state = npc::NpcAI::Dead;
            if (auto* se = reg.get<combat::StatusEffects>(e)) se->lastAttacker = killer.id;
            break;
        }
    }
    pump(home, 1);
    check(spawner.isDead(homeId, victim), "спавнер запомнил убитого");
    check(reg.pool<npc::NpcAI>().size() == born.size(),
          "и оставил тело дожить свою анимацию, а не убрал сразу");
    // Тело лежит, спавнер видит его каждый кадр — событие одно.
    pump(home, 30);
    {
        const settlement::Settlement* s = spawner.settlements().at(
            mgr.generator(), settlement::settlementX(homeId), settlement::settlementZ(homeId), SEED);
        u32 kills = 0;
        u64 source = 0;
        if (s)
            for (const auto& ev : s->journal)
                if (ev.type == settlement::EventType::ResidentKilled && ev.target == victim) {
                    ++kills;
                    source = ev.source;
                }
        check(kills == 1, "смерть жителя — одно событие, сколько бы кадров ни лежало тело");
        check(source != 0 && source == reg.stableId(killer),
              "и в нём записан убийца — устойчивым номером");
    }

    // Тело убирает npc_ai через три секунды — здесь за него.
    {
        auto& pool = reg.pool<npc::NpcAI>();
        for (usize i = 0; i < pool.size(); ++i) {
            ecs::Entity e = pool.entityAt((u32)i);
            auto* tag = reg.get<npc::NpcTag>(e);
            if (tag && tag->persistKey == victim) { reg.destroy(e); break; }
        }
    }

    // ---- Прогулка на 1400 метров и обратно ----
    pump(home + glm::vec3(1000.f, 0.f, 1000.f), 200);
    {
        const std::set<u64> away = liveKeys(reg);
        usize left = 0;
        for (u64 k : born) if (away.count(k)) ++left;
        check(left == 0, "пока игрок далеко, деревня опустела");
    }

    // Возвращаемся. Смотрим не только итог, но и каждый кадр:
    // отказ вселять убитого и уборка по загруженному списку — два
    // разных места, и достаточно снять первое, чтобы убитый на один
    // кадр появлялся снова — со своим прилавком, кошельком и всем
    // остальным, что заводится при вселении.
    bool victimEverSeen = false;
    for (int i = 0; i < 120; ++i) {
        spawner.update(mgr, reg, sim::one({ ecs::Entity{}, home }), SEED);
        if (liveKeys(reg).count(victim)) victimEverSeen = true;
    }
    check(!victimEverSeen, "убитый не вселился ни на один кадр");
    {
        const std::set<u64> back = liveKeys(reg);
        check(back.count(victim) == 0, "убитый не вернулся");
        usize missing = 0;
        for (u64 k : born) if (k != victim && !back.count(k)) ++missing;
        check(missing == 0, "а все остальные вернулись");
    }

    // ---- Смерть переживает сохранение ----
    //
    // Сохраняется не список убитых, а отклонения поселений
    // (settlement::Settlements): кто умер — одно из них.
    save::ByteWriter saved;
    spawner.settlements().write(saved);
    {
        save::ByteReader r(saved.data());
        npc::NpcSpawner restored;
        check(restored.settlements().read(r),
              "отклонения поселений записаны и прочитаны");
        check(restored.isDead(homeId, victim),
              "и убитый остался убитым после загрузки");
        check(!restored.isDead(homeId, victim ^ 1ull),
              "а посторонний ключ в список не попал");
    }

    // ---- Загруженный список выгоняет уже стоящего жителя ----
    //
    // Загрузку делают, стоя посреди деревни: те, кого убили до
    // сохранения, уже вселены. Список должен убрать их сразу, а не
    // ждать, пока игрок отойдёт на 260 метров.
    {
        ecs::Registry reg2;
        npc::NpcSpawner sp2;
        for (int i = 0; i < 60; ++i) sp2.update(mgr, reg2, sim::one({ ecs::Entity{}, home }), SEED);
        const std::set<u64> live = liveKeys(reg2);
        check(live.count(victim) == 1, "до загрузки житель на месте");

        save::ByteReader r(saved.data());
        check(sp2.settlements().read(r), "загрузка поверх стоящей деревни");
        sp2.update(mgr, reg2, sim::one({ ecs::Entity{}, home }), SEED);
        const std::set<u64> after = liveKeys(reg2);
        check(after.count(victim) == 0, "после загрузки его убрали");
        check(after.size() == live.size() - 1,
              "и убрали ровно его одного");
    }

    // ---- Умершие от голода уходят и с улиц ----
    //
    // Смерть бывает не только от руки: деревня без еды теряет жителей,
    // пока догоняет своё время (settlement::advance), и их сущности не
    // должны стоять дальше.
    {
        settlement::Settlements& st = spawner.settlements();
        settlement::Settlement* s = st.at(mgr.generator(), settlement::settlementX(homeId),
                                          settlement::settlementZ(homeId), SEED);
        check(s != nullptr, "поселение деревни построено");
        if (!s) return;
        for (const auto& r : s->residents)
            if (r.job == settlement::Profession::Farmer || r.job == settlement::Profession::Hunter)
                st.markDead(homeId, r.key);
        s->stock.clear();
        const u32 fed = s->alive();
        st.setTime(st.time() + 10.0 * (f64)world::DayCycle::DAY_LENGTH_SEC + 1.0);
        // Два прохода спавна (раз в 0.75 с): после догона — ещё кадры,
        // в которые убираются умершие.
        pump(home, 120);
        usize liveHere = 0;
        for (u64 k : liveKeys(reg)) liveHere += s->resident(k) ? 1u : 0u;
        check(s->alive() < fed, "в деревне без еды умирают от голода");
        check(liveHere == s->alive(), "и на улицах её жителей столько, сколько живых в записях");
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Постоянный ключ жителя: ноль — это «ключа нет».
//
// Ключ со значением 0 носят те, кто деревне не принадлежит
// (посыльный): спавнер по нему никого не узнаёт и стабильного номера
// такому NPC не даёт. Значит ни один житель получить ноль не должен —
// иначе его нет в списке уже живущих, и каждый такт спавна он рождается
// заново. Так и было: формула складывала координаты с номером, и житель
// 0 деревни в супер-чанке (0,0) — квестодатель у начала мира, где
// игрок и появляется, — получал ровно ноль. На его месте росла куча
// одинаковых квестодателей и торговцев.
void testResidentKeyIsNeverZero() {
    group("NPC: ключ жителя — не ноль, и жители не плодятся");

    world::blocks();
    items::items();
    npc::npcRegistry();

    // ---- Ключ ----
    check(npc::npcPersistentKey(0, 0, 0) != 0,
          "житель 0 деревни в супер-чанке (0,0) — с ключом, а не с нулём");

    usize zeros = 0;
    usize keys   = 0;
    std::set<u64> all;
    for (i32 sx = -16; sx <= 16; ++sx)
        for (i32 sz = -16; sz <= 16; ++sz)
            for (u32 idx = 0; idx < 64; ++idx) {
                const u64 k = npc::npcPersistentKey(sx, sz, idx);
                if (k == 0) ++zeros;
                ++keys;
                all.insert(k);
            }
    std::printf("       ключей %zu, различных %zu, нулевых %zu\n",
                keys, all.size(), zeros);
    check(zeros == 0, "и ни один из 33×33 деревень по 64 жителя");
    check(all.size() == keys, "ключи при этом не повторяются");

    // ---- Жители поселений ----
    //
    // Ключи жителям раздаёт settlement::baseline, и спрашивать её
    // надо её же: правило «ключ = npcPersistentKey» проверяется рядом
    // (testSettlementBaseline), а здесь — что ноль из него не выходит.
    constexpr u64 SEED = 4242;
    // Жители встают только в построенных чанках (NpcSpawner): мир
    // вокруг деревни строится, как у игрока, с дальностью шире деревни.
    world::ChunkManager mgr(SEED, 3);
    usize villages = 0;
    usize residents = 0;
    usize zeroResidents = 0;
    for (i32 sx = -6; sx <= 6; ++sx)
        for (i32 sz = -6; sz <= 6; ++sz) {
            settlement::Settlement s;
            if (!settlement::baseline(mgr.generator(), sx, sz, SEED, s)) continue;
            ++villages;
            std::set<u64> seen;
            for (const settlement::Resident& r : s.residents) {
                ++residents;
                if (r.key == 0) ++zeroResidents;
                seen.insert(r.key);
            }
            if (seen.size() != s.residents.size()) ++zeroResidents;
        }
    std::printf("       деревень %zu, жителей %zu\n", villages, residents);
    check(villages >= 3, "деревни вокруг начала мира нашлись");
    check(zeroResidents == 0, "у каждого жителя свой ключ, и ни у кого не ноль");

    // ---- Деревня во времени ----
    //
    // Спавн идёт раз в 0.75 с и спрашивает, кто уже в мире, по ключу.
    // Житель без ключа в этом списке не оказывается — и удваивается на
    // каждом такте. Поэтому состав деревни проверяется не один кадр, а
    // минуту: сколько вселилось, столько и живёт.
    world::VillageSite site;
    for (i32 r = 0; r < 12 && !site.exists; ++r)
        for (i32 a = -r; a <= r && !site.exists; ++a)
            for (i32 b = -r; b <= r && !site.exists; ++b) {
                if (std::max(std::abs(a), std::abs(b)) != r) continue;
                const auto s2 = world::villageAt(a, b, SEED, &mgr.generator());
                if (s2.exists) site = s2;
            }
    if (!site.exists) { check(false, "деревня не нашлась"); return; }
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    if (!loadAroundWell(mgr, site)) { jobs::gJobs.stop(); return; }

    const glm::vec3 home{
        (f32)site.center.x,
        (f32)mgr.generator().reliefHeight(site.center.x, site.center.z),
        (f32)site.center.z };

    ecs::Registry reg;
    npc::NpcSpawner spawner;
    auto pump = [&](int frames) {
        for (int i = 0; i < frames; ++i)
            spawner.update(mgr, reg, sim::one({ ecs::Entity{}, home }), SEED);
    };
    auto distinct = [&] {
        std::set<u64> out;
        auto& pool = reg.pool<npc::NpcAI>();
        for (usize i = 0; i < pool.size(); ++i)
            if (auto* t = reg.get<npc::NpcTag>(pool.entityAt((u32)i))) out.insert(t->persistKey);
        return out.size();
    };

    pump(60);
    const usize born = reg.pool<npc::NpcAI>().size();
    check(born >= 5, "жители вселились");
    pump(60 * 60);                    // минута: 80 тактов спавна
    const usize after = reg.pool<npc::NpcAI>().size();
    std::printf("       вселилось %zu, через минуту %zu (различных ключей %zu)\n",
                born, after, distinct());
    check(after == born, "через минуту их столько же, а не куча копий");
    check(distinct() == after, "и у каждого свой ключ");
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Поселение как данные (этап 3, шаг 3.3)
// ------------------------------------------------------------
//
// Деревня была раскладкой из зерна: нарисовать и заселить можно, но ни
// числа жителей, ни запасов, ни времени. Теперь она — база из зерна
// (settlement::baseline) плюс отклонения (settlement::Settlements), а
// жители-сущности — материализация записей.
void testSettlementState() {
    group("поселение: жители, профессии, склад — база и отклонения");

    world::blocks();
    items::items();
    npc::npcRegistry();

    constexpr u64 SEED = 0x71A6E;
    world::TerrainGenerator gen(SEED);

    // Поселения всех укладов из округи.
    std::vector<std::pair<i32, i32>> cells;
    int perStyle[(u8)world::VillageStyle::Count] = {};
    for (i32 sz = -14; sz <= 14; ++sz)
        for (i32 sx = -14; sx <= 14; ++sx)
            if (world::villageAt(sx, sz, SEED, &gen).exists) cells.push_back({ sx, sz });
    check(cells.size() > 20, "деревень в округе хватает");

    // ---- 1. База: та же при каждом вопросе, из зерна и рельефа ----
    bool same = true, keysOk = true, jobsOk = true, stockOk = true, elder = true;
    bool woodlandMiners = false;
    u32 perJob[(u32)settlement::Profession::Count] = {};
    for (const auto& [sx, sz] : cells) {
        settlement::Settlement a, b;
        const bool okA = settlement::baseline(gen, sx, sz, SEED, a);
        // Другой генератор с тем же зерном — как другой сеанс: база не
        // зависит от того, какие чанки загружены и в каком порядке.
        world::TerrainGenerator gen2(SEED);
        const bool okB = settlement::baseline(gen2, sx, sz, SEED, b);
        if (!okA || !okB || a.residents.size() != b.residents.size() ||
            a.stock.size() != b.stock.size()) { same = false; continue; }
        for (usize i = 0; i < a.residents.size(); ++i) {
            const auto& ra = a.residents[i];
            const auto& rb = b.residents[i];
            if (ra.key != rb.key || ra.job != rb.job || ra.npcType != rb.npcType ||
                ra.home != rb.home) same = false;
            // Ключ жителя — тот же, что получит сущность.
            if (ra.key != npc::npcPersistentKey(sx, sz, (u32)i)) keysOk = false;
            if ((u32)ra.job >= (u32)settlement::Profession::Count) jobsOk = false;
            ++perJob[(u32)ra.job];
            if (a.site.style == world::VillageStyle::Woodland &&
                ra.job == settlement::Profession::Miner) woodlandMiners = true;
        }
        for (usize i = 0; i < a.stock.size(); ++i) {
            if (a.stock[i].itemId != b.stock[i].itemId || a.stock[i].count != b.stock[i].count)
                same = false;
            if (a.stock[i].count == 0 || (i > 0 && a.stock[i - 1].itemId >= a.stock[i].itemId))
                stockOk = false;
        }
        if (a.count(settlement::Profession::Elder) != 1) elder = false;
        ++perStyle[(u8)a.site.style];
    }
    check(same, "база поселения одна и та же при каждом вопросе и в другом сеансе");
    check(keysOk, "ключ жителя — npcPersistentKey(sx, sz, номер), тот же, что у сущности");
    check(jobsOk && elder, "у каждого жителя профессия, староста в каждой деревне ровно один");
    check(!woodlandMiners, "в лесной деревне рудокопов нет");
    bool allJobs = true;
    for (u32 j = 0; j < (u32)settlement::Profession::Count; ++j) allJobs = allJobs && perJob[j] > 0;
    check(allJobs, "в округе встречаются все профессии");
    check(stockOk, "склад — по возрастанию предметов, без пустых строк");

    // ---- 2. Склад — нормы профессий, настоящие предметы ----
    {
        const auto& [sx, sz] = cells[0];
        settlement::Settlement st;
        settlement::baseline(gen, sx, sz, SEED, st);
        // Нормы всех жителей и перекос уклада — множителем достатка
        // деревни (3.2.9, testStartingStocks).
        u32 wantBread = 0;
        for (const auto& r : st.residents)
            for (const auto& s : settlement::professions().get(r.job).reserve)
                if (s.itemId == items::ITEM_BREAD) wantBread += s.count;
        std::vector<settlement::Stock> extras;
        settlement::startingExtras(st.site.style, SEED, st.id, extras);
        for (const auto& s : extras)
            if (s.itemId == items::ITEM_BREAD) wantBread += s.count;
        check(wantBread > 0 && st.stockOf(items::ITEM_BREAD) ==
                                   settlement::scaledCount(wantBread, settlement::wealthOf(SEED, st.id)),
              "хлеба на складе — сумма норм всех жителей и уклада, множителем достатка");
        bool real = true;
        for (const auto& s : st.stock) real = real && s.itemId > 0 && s.itemId < items::ITEM_COUNT;
        check(real, "на складе только настоящие предметы");
        check(st.simulatedTo == 0.0, "база посчитана к началу мира");
    }

    // ---- 3. Спавнер заселяет деревню из записей поселения ----
    {
        const auto& [sx, sz] = cells[0];
        world::ChunkManager mgr(SEED, 1);
        std::vector<npc::NpcSpec> specs;
        std::vector<u64> keys;
        settlement::Settlement st;
        settlement::baseline(gen, sx, sz, SEED, st);
        check(npc::generateVillageNpcs(mgr, sx, sz, SEED, specs, keys) &&
                  specs.size() == st.residents.size() && keys.size() == st.residents.size(),
              "состав деревни у спавнера — жители базы поселения");
    }

    // ---- 4. Отклонения: смерть, сохранение, база не трогается ----
    {
        const auto& [sx, sz] = cells[1];
        settlement::Settlements store;
        settlement::Settlement* s = store.at(gen, sx, sz, SEED);
        check(s != nullptr && store.at(gen, sx, sz, SEED) == s,
              "поселение строится один раз и дальше то же");
        if (!s) return;
        const u32 before = s->alive();
        const u64 victim = s->residents.back().key;
        const settlement::SettlementId sid = s->id;
        check(store.markDead(sid, victim) && s->alive() == before - 1 && store.isDead(sid, victim),
              "смерть жителя — отклонение: на одного живого меньше");
        check(!store.markDead(sid, victim), "дважды умереть нельзя");
        check(store.deviationCount() == store.members(settlement::regionOf(sid)).size(),
              "в сохранение — регион тронутого поселения, и только он");

        save::ByteWriter w;
        store.write(w);
        settlement::Settlements loaded;
        save::ByteReader r(w.data());
        check(loaded.read(r) && loaded.isDead(sid, victim) && loaded.builtCount() == 0,
              "отклонения сохраняются, а база — нет");
        settlement::Settlement* again = loaded.at(gen, sx, sz, SEED);
        check(again && again->alive() == before - 1 && !again->resident(victim)->alive,
              "после загрузки база строится заново, и отклонение ложится поверх");

        settlement::Settlement fresh;
        settlement::baseline(gen, sx, sz, SEED, fresh);
        check(fresh.alive() == before, "сама база от отклонений не меняется");

        // Поселения без отклонений в файл не попадают.
        settlement::Settlements quiet;
        quiet.at(gen, cells[2].first, cells[2].second, SEED);
        save::ByteWriter q;
        quiet.write(q);
        check(q.size() == 1, "поселение без отклонений не пишется вовсе");
    }

    // ---- 5. Где деревни нет — поселения нет ----
    {
        bool none = false;
        settlement::Settlements store;
        for (i32 sx = -14; sx <= 14 && !none; ++sx)
            for (i32 sz = -14; sz <= 14 && !none; ++sz)
                if (!world::villageAt(sx, sz, SEED, &gen).exists)
                    none = store.at(gen, sx, sz, SEED) == nullptr;
        check(none, "без деревни поселения нет");
    }
}

namespace {

// ------------------------------------------------------------
// Время поселения и догон (этап 3, шаг 3.4)
// ------------------------------------------------------------
//
// Поселение живёт по суткам мира: ест, работает, голодает. Проверки —
// раздел XXVIII «Больших королевств»: детерминизм, догон одним вызовом
// равен догону по шагам, предметы не берутся из воздуха и не пропадают,
// работа — только при входах, месте и работнике, вмешательство игрока
// переживает догон и сохранение, большой срок не зависает.


bool sameSettlement(const settlement::Settlement& a, const settlement::Settlement& b) {
    if (a.hungerDays != b.hungerDays || a.residents.size() != b.residents.size() ||
        a.stock.size() != b.stock.size() || a.sites.size() != b.sites.size()) return false;
    for (usize i = 0; i < a.residents.size(); ++i) {
        if (a.residents[i].alive != b.residents[i].alive) return false;
        // Личный запас (3.2.9) — тоже: сохранение и догон его не теряют.
        const auto& x = a.residents[i].own;
        const auto& y = b.residents[i].own;
        if (x.size() != y.size()) return false;
        for (usize k = 0; k < x.size(); ++k)
            if (x[k].itemId != y[k].itemId || x[k].count != y[k].count) return false;
    }
    for (usize i = 0; i < a.stock.size(); ++i)
        if (a.stock[i].itemId != b.stock[i].itemId || a.stock[i].count != b.stock[i].count)
            return false;
    for (usize i = 0; i < a.sites.size(); ++i)
        if (a.sites[i].amount != b.sites[i].amount) return false;
    return true;
}

/// Итог нескольких вызовов advance() — чтобы сравнить с одним.
struct Totals {
    std::map<u16, std::pair<u64, u64>> items;
    u64 extracted[(u32)settlement::SiteKind::Count] = {};
    u64 regrown[(u32)settlement::SiteKind::Count]   = {};

    void add(const settlement::Report& r) {
        for (const settlement::Flow& f : r.items) {
            items[f.itemId].first  += f.produced;
            items[f.itemId].second += f.consumed;
        }
        for (u32 k = 0; k < (u32)settlement::SiteKind::Count; ++k) {
            extracted[k] += r.extracted[k];
            regrown[k]   += r.regrown[k];
        }
    }
    bool operator==(const Totals& o) const {
        for (u32 k = 0; k < (u32)settlement::SiteKind::Count; ++k)
            if (extracted[k] != o.extracted[k] || regrown[k] != o.regrown[k]) return false;
        return items == o.items;
    }
};

/// Предмет не появляется и не исчезает: конец = начало + принесено −
/// съедено; место: конец = начало − взято + отросло.
bool conserved(const settlement::Settlement& before, const settlement::Settlement& after,
               const Totals& t) {
    std::set<u16> ids;
    for (const auto& s : before.stock) ids.insert(s.itemId);
    for (const auto& s : after.stock) ids.insert(s.itemId);
    for (const auto& [id, f] : t.items) ids.insert(id);
    for (u16 id : ids) {
        i64 want = (i64)before.stockOf(id);
        if (auto it = t.items.find(id); it != t.items.end())
            want += (i64)it->second.first - (i64)it->second.second;
        if (want != (i64)after.stockOf(id)) return false;
    }
    for (usize i = 0; i < before.sites.size(); ++i) {
        const u32 k = (u32)before.sites[i].kind;
        if ((i64)before.sites[i].amount - (i64)t.extracted[k] + (i64)t.regrown[k] !=
            (i64)after.sites[i].amount) return false;
    }
    return true;
}

/// Положить на склад ровно n штук — для постановки опыта.
void setStock(settlement::Settlement& s, u16 itemId, u32 n) {
    auto it = std::lower_bound(s.stock.begin(), s.stock.end(), itemId,
                               [](const settlement::Stock& a, u16 id) { return a.itemId < id; });
    const bool has = it != s.stock.end() && it->itemId == itemId;
    if (n == 0) { if (has) s.stock.erase(it); return; }
    if (has) it->count = n;
    else s.stock.insert(it, settlement::Stock{ itemId, n });
}

u32 killAll(settlement::Settlement& s, settlement::Profession p) {
    u32 n = 0;
    for (auto& r : s.residents)
        if (r.alive && r.job == p) { r.alive = false; ++n; }
    return n;
}

} // namespace

void testSettlementTime() {
    group("поселение: время, догон, работа и голод");

    world::blocks();
    items::items();
    npc::npcRegistry();

    using settlement::Profession;
    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    world::TerrainGenerator gen(SEED);

    std::vector<std::pair<i32, i32>> cells;
    bool negative = false;
    for (i32 sz = -10; sz <= 10; ++sz)
        for (i32 sx = -10; sx <= 10; ++sx)
            if (world::villageAt(sx, sz, SEED, &gen).exists) {
                cells.push_back({ sx, sz });
                negative = negative || (sx < 0 && sz < 0);
            }
    check(cells.size() > 10 && negative, "деревень в округе хватает, есть и в отрицательных координатах");

    auto base = [&](i32 sx, i32 sz) {
        settlement::Settlement s;
        settlement::baseline(gen, sx, sz, SEED, s);
        return s;
    };

    // ---- 1. Детерминизм, прокорм, цикл ----
    {
        bool determ = true, fed = true, whole = true, cons = true, capped = true;
        u64 maxLived = 0;
        for (const auto& [sx, sz] : cells) {
            settlement::Settlement a = base(sx, sz);
            world::TerrainGenerator gen2(SEED);
            settlement::Settlement b;
            settlement::baseline(gen2, sx, sz, SEED, b);
            const settlement::Settlement a0 = a;
            const settlement::Report ra = settlement::advance(a, 1000.0 * DAY + 5.0);
            settlement::advance(b, 1000.0 * DAY + 5.0);
            determ = determ && sameSettlement(a, b);
            // Угрозы суток (INTEG-009) уносят до половины, кормильцев
            // не трогают — голода за ними нет.
            fed    = fed && a.alive() >= a0.founders / 2 && a.hungerDays == 0;
            whole  = whole && !ra.truncated && ra.days == 1000;
            // Цикл — без угроз: сутки угрозы догон проживает всегда.
            settlement::Settlement c = a0;
            withoutThreats(c);
            maxLived = std::max(maxLived, settlement::advance(c, 1000.0 * DAY + 5.0).livedDays);
            Totals t;
            t.add(ra);
            cons = cons && conserved(a0, a, t);
            for (const auto& st : a.stock)
                capped = capped && st.count <= std::max(a.capacityOf(st.itemId), a0.stockOf(st.itemId));
        }
        std::printf("       поселений %zu, до цикла прожито не больше %llu суток из 1000\n",
                    cells.size(), (unsigned long long)maxLived);
        check(determ, "тот же мир и то же время — то же поселение, в любом сеансе");
        check(fed, "деревня по базе себя кормит: за тысячу суток ни голода, а угрозы унесли не больше половины");
        check(whole && maxLived < 1000, "тысяча суток — не тысяча шагов: поселение приходит в цикл");
        check(cons, "предметы и места: конец = начало + принесено − съедено");
        check(capped, "работа не переполняет склад сверх ёмкости");
    }

    // ---- 2. Догон: одним вызовом — то же, что по шагам ----
    //
    // И для сытой деревни, и для голодной: у голодной сутки решают, кто
    // умрёт, и ключ этого решения — поселение и номер суток, а не
    // номер вызова.
    {
        bool same = true, ledger = true;
        const usize n = std::min<usize>(cells.size(), 8);
        for (usize i = 0; i < n; ++i) {
            for (int hungry = 0; hungry < 2; ++hungry) {
                settlement::Settlement start = base(cells[i].first, cells[i].second);
                if (hungry) {
                    killAll(start, Profession::Farmer);
                    killAll(start, Profession::Hunter);
                }
                const f64 T = 137.4 * DAY;

                settlement::Settlement one = start;
                Totals tOne;
                tOne.add(settlement::advance(one, T));

                settlement::Settlement daily = start;
                Totals tDaily;
                for (int d = 1; d <= 137; ++d) tDaily.add(settlement::advance(daily, d * DAY + 7.0));
                tDaily.add(settlement::advance(daily, T));

                settlement::Settlement uneven = start;
                Totals tUneven;
                for (f64 t = 0.37 * DAY; t < T; t += 0.37 * DAY)
                    tUneven.add(settlement::advance(uneven, t));
                tUneven.add(settlement::advance(uneven, T));

                same   = same && sameSettlement(one, daily) && sameSettlement(one, uneven);
                ledger = ledger && tOne == tDaily && tOne == tUneven;
                if (hungry) same = same && one.alive() < start.alive();
            }
        }
        check(same, "137 суток одним вызовом, по суткам и по трети суток — одно и то же поселение");
        check(ledger, "и один и тот же итог: сколько принесено, съедено, взято из мест");
    }

    // ---- 3. Работа — только при входах, месте и работнике ----
    {
        // Деревня с кузнецом и рудокопами.
        settlement::Settlement s;
        bool found = false;
        for (const auto& [sx, sz] : cells) {
            s = base(sx, sz);
            if (s.count(Profession::Smith) == 1 && s.count(Profession::Miner) > 0 &&
                s.count(Profession::Farmer) > 0) { found = true; break; }
        }
        check(found, "нашлась деревня с кузнецом, рудокопами и земледельцами");
        if (found) {
            const u16 ORE = items::itemByKey("iron_ore");
            const u16 INGOT = items::itemByKey("iron_ingot");

            // Кузнец без руды не куёт. Руда — и на складе, и в его личном
            // запасе (3.2.9): своё ремесло берёт раньше склада (3.2.8).
            settlement::Settlement a = s;
            killAll(a, Profession::Miner);
            setStock(a, ORE, 0);
            setStock(a, INGOT, 0);
            settlement::Resident* smith = nullptr;
            for (settlement::Resident& rr : a.residents)
                if (rr.job == Profession::Smith && rr.alive) smith = &rr;
            u32 smithOre = 0;
            if (smith)
                for (const settlement::Stock& st : smith->own) if (st.itemId == ORE) smithOre = st.count;
            if (smith) settlement::takeStock(smith->own, ORE, smithOre);
            settlement::Report r = settlement::advance(a, DAY + 1.0);
            check(a.stockOf(INGOT) == 0 && (!r.flow(INGOT) || r.flow(INGOT)->produced == 0),
                  "кузнец без руды слитков не куёт");

            // С рудой — куёт: две руды в слиток.
            setStock(a, ORE, 2);
            r = settlement::advance(a, 2.0 * DAY + 1.0);
            check(a.stockOf(INGOT) == 1 && a.stockOf(ORE) == 0,
                  "с рудой — куёт: две руды ушли, слиток пришёл");

            // Своя руда — в дело раньше складской: склад пуст, в запасе
            // кузнеца две — куёт из своей.
            if (smith) {
                setStock(a, ORE, 0);
                settlement::addStock(smith->own, ORE, 2);
                const u32 ingots = a.stockOf(INGOT);
                settlement::advance(a, 3.0 * DAY + 1.0);
                u32 left = 0;
                for (const settlement::Stock& st : smith->own) if (st.itemId == ORE) left = st.count;
                check(left == 0 && a.stockOf(INGOT) == ingots + 1,
                      "своя руда кузнеца — в дело раньше склада: две ушли из запаса, слиток пришёл");
            }

            // Склад по слиткам полон — не куёт, руда цела.
            setStock(a, ORE, 10);
            setStock(a, INGOT, a.capacityOf(INGOT));
            r = settlement::advance(a, 4.0 * DAY + 1.0);
            check(a.stockOf(ORE) == 10, "склад слитков полон — руду не тратит");

            // Рудник пуст — рудокопы стоят; почти пуст — берут остаток,
            // и это порог.
            settlement::Settlement m = s;
            settlement::Site* mine = m.siteOf(settlement::SiteKind::Mine);
            check(mine && mine->regrow == 0, "рудник не восстанавливается");
            if (mine) {
                mine->amount = 3;
                r = settlement::advance(m, DAY + 1.0);
                bool exhausted = false;
                for (const auto& e : r.events)
                    exhausted = exhausted || (e.type == settlement::EventType::SiteExhausted &&
                                              e.target == (u64)settlement::SiteKind::Mine);
                check(m.siteOf(settlement::SiteKind::Mine)->amount == 0 &&
                          r.extracted[(u32)settlement::SiteKind::Mine] == 3 && exhausted,
                      "из рудника взяли ровно то, что в нём было, и он опустел — порог");
                r = settlement::advance(m, 2.0 * DAY + 1.0);
                check(!r.flow(items::itemByKey("stone")) ||
                          r.flow(items::itemByKey("stone"))->produced == 0,
                      "из пустого рудника камня нет");
            }

            // Мёртвые не работают.
            settlement::Settlement f = s;
            killAll(f, Profession::Farmer);
            r = settlement::advance(f, 5.0 * DAY + 1.0);
            check(!r.flow(items::ITEM_BREAD) || r.flow(items::ITEM_BREAD)->produced == 0,
                  "без земледельцев хлеба не прибывает");
        }
    }

    // ---- 4. Голод ----
    {
        settlement::Settlement s = base(cells[0].first, cells[0].second);
        killAll(s, Profession::Farmer);
        killAll(s, Profession::Hunter);
        // Еды нет совсем: ни на складе, ни в личных запасах (3.2.9).
        s.stock.clear();
        for (auto& res : s.residents) res.own.clear();
        withoutThreats(s);   // ход голода — без угроз суток
        const u32 people = s.alive();
        settlement::Settlement twin = s;

        settlement::Report r = settlement::advance(s, settlement::STARVE_DAYS * DAY + 1.0);
        bool began = false, starved = false;
        for (const auto& e : r.events) {
            began   = began   || e.type == settlement::EventType::HungerBegan;
            starved = starved || e.type == settlement::EventType::Starved;
        }
        check(began && starved && s.alive() == people - 1,
              "без еды три дня — один умер, и это события «голод» и «смерть»");

        r = settlement::advance(s, 30.0 * DAY + 1.0);
        check(s.alive() == people - std::min<u32>(people, 10),
              "дальше — по одному на каждые трое суток голода");
        settlement::advance(twin, 30.0 * DAY + 1.0);
        check(sameSettlement(s, twin), "и умирают одни и те же: смерть по ключу суток");
    }

    // ---- 5. Большой срок ----
    {
        settlement::Settlement s = base(cells[1].first, cells[1].second);
        const u32 people = s.alive();
        const settlement::Report r = settlement::advance(s, 4.0e9 * DAY);
        check(!r.truncated && r.days == 4000000000ull && r.livedDays < 2000,
              "четыре миллиарда суток — сотни шагов, без обрыва");
        check(s.alive() >= people / 2 && s.hungerDays == 0,
              "и деревня за них не вымерла: угрозы унесли не больше половины, голода нет (INTEG-009)");
        bool capped = true;
        for (const auto& st : s.stock) capped = capped && st.count <= s.capacityOf(st.itemId);
        check(capped, "и склад не переполнился");

        settlement::Settlement t = base(cells[1].first, cells[1].second);
        const settlement::Report huge = settlement::advance(t, 1.0e300);
        check(!huge.truncated && huge.livedDays < 2000, "время на краю double — не зависание");
        settlement::Settlement u = base(cells[1].first, cells[1].second);
        settlement::advance(u, std::nan(""));
        settlement::advance(u, -5.0 * DAY);
        check(u.simulatedTo == 0.0 && sameSettlement(u, base(cells[1].first, cells[1].second)),
              "NaN и отрицательное время поселение не трогают");
    }

    // ---- 6. Сохранение и вмешательство ----
    {
        const auto [sx, sz] = cells[2];
        // Тихая — из другого региона: регион тронутой сохраняется целиком.
        std::pair<i32, i32> other = cells[3];
        for (const auto& c : cells)
            if (settlement::regionOf(settlement::settlementId(c.first, c.second)) !=
                settlement::regionOf(settlement::settlementId(sx, sz))) { other = c; break; }
        const auto [qx, qz] = other;
        settlement::Settlements store;
        store.setTime(10.0 * DAY + 3.0);
        settlement::Settlement* s = store.at(gen, sx, sz, SEED);
        settlement::Settlement* quiet = store.at(gen, qx, qz, SEED);
        check(s && quiet && s->simulatedTo == 10.0 * DAY + 3.0,
              "поселение доведено до времени мира при вопросе");
        if (!s || !quiet) return;
        const u32 people = s->alive();
        u32 killed = 0;
        std::vector<u64> killedKeys;
        for (const auto& r : s->residents)
            if (r.alive && (r.job == Profession::Farmer || r.job == Profession::Hunter))
                killedKeys.push_back(r.key);
        for (u64 k : killedKeys) killed += store.markDead(s->id, k) ? 1u : 0u;
        s->stock.clear();
        store.setTime(20.0 * DAY + 3.0);
        store.at(gen, sx, sz, SEED);
        store.at(gen, qx, qz, SEED);
        check(s->alive() < people - killed, "без земледельцев и хлеба — голодная смерть");
        const std::vector<settlement::SettlementId> kept = store.saved();
        check(kept == store.members(settlement::regionOf(s->id)) &&
                  std::find(kept.begin(), kept.end(), quiet->id) == kept.end(),
              "сохраняется регион, в который вмешались: тихий регион выводится заново");

        save::ByteWriter w;
        store.write(w);
        settlement::Settlements loaded;
        save::ByteReader rd(w.data());
        check(loaded.read(rd), "состояние записано и прочитано");
        loaded.setTime(20.0 * DAY + 3.0);
        settlement::Settlement* s2 = loaded.at(gen, sx, sz, SEED);
        settlement::Settlement* q2 = loaded.at(gen, qx, qz, SEED);
        check(s2 && q2 && sameSettlement(*s, *s2) && sameSettlement(*quiet, *q2),
              "после загрузки — то же, что до: и тронутая деревня, и тихая");

        // Вмешательство переживает догон: время идёт дальше, убитые
        // мертвы, голод продолжается.
        if (s2) {
            loaded.setTime(60.0 * DAY + 3.0);
            loaded.at(gen, sx, sz, SEED);
            // Убитые — по ключам: пришлый земледелец (шаг 4.7) жив, и
            // это не воскресший убитый.
            bool stillDead = true;
            for (u64 k : killedKeys) {
                const settlement::Resident* r = s2->resident(k);
                stillDead = stillDead && r && !r->alive;
            }
            // Живых не прибавилось: деревня без еды пустеет — от голода
            // и уходом к соседям (шаг 4.7), — и к двадцатым суткам бывает
            // уже пуста.
            char dm[200];
            std::snprintf(dm, sizeof(dm), "убитые остаются убитыми и после догона (живых %u → %u, "
                          "убитых %zu)", s->alive(), s2->alive(), killedKeys.size());
            check(stillDead && s2->alive() <= s->alive(), dm);
            loaded.setTime(5.0 * DAY);
            loaded.at(gen, sx, sz, SEED);
            check(s2->simulatedTo == 60.0 * DAY + 3.0, "время поселения назад не идёт");
            u64 starvedKey = 0;
            for (const auto& r : s2->residents)
                if (!r.alive && r.job != Profession::Farmer && r.job != Profession::Hunter)
                    starvedKey = r.key;
            check(starvedKey != 0 && loaded.isDead(s2->id, starvedKey),
                  "умерший от голода — мёртв и для спавнера");
        }
    }
}

namespace {

// ------------------------------------------------------------
// События поселения с причинами (этап 3, шаг 3.5)
// ------------------------------------------------------------
//
// У события — устойчивый номер, сутки, тип, источник, цель и причина;
// одно событие не применяется дважды; по причинам строится история
// «почему». Журнал — тот же при любой нарезке догона и после загрузки.


bool sameJournal(const std::vector<settlement::Event>& a, const std::vector<settlement::Event>& b) {
    if (a.size() != b.size()) return false;
    for (usize i = 0; i < a.size(); ++i)
        if (a[i].id != b[i].id || a[i].type != b[i].type || a[i].day != b[i].day ||
            a[i].where != b[i].where || a[i].source != b[i].source ||
            a[i].target != b[i].target || a[i].cause != b[i].cause) return false;
    return true;
}

} // namespace

void testSettlementEvents() {
    group("поселение: события с причинами, журнал, повтор");

    world::blocks();
    items::items();
    npc::npcRegistry();

    using settlement::EventType;
    using settlement::Profession;
    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    world::TerrainGenerator gen(SEED);

    std::vector<std::pair<i32, i32>> cells;
    for (i32 sz = -8; sz <= 8; ++sz)
        for (i32 sx = -8; sx <= 8; ++sx)
            if (world::villageAt(sx, sz, SEED, &gen).exists) cells.push_back({ sx, sz });
    check(cells.size() >= 4, "деревень в округе хватает");
    if (cells.size() < 4) return;

    // ---- 1. Номер события — из того, что случилось ----
    {
        const settlement::SettlementId a = settlement::settlementId(3, -4);
        const settlement::SettlementId b = settlement::settlementId(-4, 3);
        const u64 id = settlement::eventId(SEED, a, EventType::Starved, 10, 77);
        std::set<u64> ids = {
            id,
            settlement::eventId(SEED, b, EventType::Starved, 10, 77),
            settlement::eventId(SEED, a, EventType::ResidentKilled, 10, 77),
            settlement::eventId(SEED, a, EventType::Starved, 11, 77),
            settlement::eventId(SEED, a, EventType::Starved, 10, 78),
            settlement::eventId(SEED + 1, a, EventType::Starved, 10, 77),
        };
        check(id != 0 && id == settlement::eventId(SEED, a, EventType::Starved, 10, 77),
              "то же событие — тот же номер, и он не ноль");
        check(ids.size() == 6, "другое поселение, тип, сутки, цель или мир — другой номер");
    }

    // ---- 2. Одно событие — один раз ----
    {
        settlement::Settlements store;
        store.setTime(5.0 * DAY + 1.0);
        settlement::Settlement* s = store.at(gen, cells[0].first, cells[0].second, SEED);
        if (!s) { check(false, "поселение построено"); return; }
        const settlement::Resident* victim = nullptr;
        for (const auto& r : s->residents) if (r.alive) { victim = &r; break; }
        const u32 people = s->alive();

        settlement::Event e;
        e.type   = EventType::ResidentKilled;
        e.day    = settlement::dayOf(store.time());
        e.where  = s->id;
        e.source = 0x1234;
        e.target = victim->key;
        e.id     = settlement::eventId(SEED, e.where, e.type, e.day, e.target);
        const usize journal0 = s->journal.size();
        check(store.apply(e), "вмешательство применено");
        check(!store.apply(e), "то же событие второй раз — отказ");
        check(!store.markDead(s->id, victim->key, 0x1234), "и то же убийство по новой — отказ");
        check(s->alive() == people - 1 && s->journal.size() == journal0 + 1,
              "на одного живого меньше, в журнале одна запись");
        check(s->touched, "поселение тронуто и уйдёт в сохранение");

        settlement::Event natural = e;
        natural.type = EventType::Starved;
        natural.id   = settlement::eventId(SEED, e.where, natural.type, e.day, e.target + 1);
        check(!store.apply(natural), "голод и смерть от голода извне не применяются");

        settlement::Event elsewhere = e;
        elsewhere.where = settlement::settlementId(cells[0].first + 100, cells[0].second);
        check(!store.apply(elsewhere), "в непостроенное поселение — отказ");
    }

    // ---- 3. История «почему» ----
    //
    // Игрок убил земледельцев и охотников — начался голод — житель
    // умер от голода. Причины ведут от смерти к игроку. Деревня —
    // одинокая, без дорог в своём регионе: соседи по дороге привезли бы
    // хлеба (шаг 4.4), и голод кончился бы раньше смерти.
    const u64 PLAYER = ecs::keyedStableId(1, 42);
    std::pair<i32, i32> lonely = cells[1];
    for (const auto& c : cells) {
        settlement::Settlement b;
        if (settlement::baseline(gen, c.first, c.second, SEED, b) && b.links.empty()) {
            lonely = c;
            break;
        }
    }
    {
        settlement::Settlements store;
        store.setTime(3.0 * DAY + 1.0);
        settlement::Settlement* s = store.at(gen, lonely.first, lonely.second, SEED);
        if (!s) { check(false, "поселение построено"); return; }
        u64 lastFeeder = 0;
        for (const auto& r : s->residents)
            if (r.alive && (r.job == Profession::Farmer || r.job == Profession::Hunter)) {
                store.markDead(s->id, r.key, PLAYER);
                lastFeeder = settlement::eventId(SEED, s->id, EventType::ResidentKilled,
                                                 settlement::dayOf(store.time()), r.key);
            }
        // Еды нет совсем: ни на складе, ни в личных запасах (3.2.9).
        s->stock.clear();
        for (auto& res : s->residents) res.own.clear();
        store.setTime(12.0 * DAY + 1.0);
        store.at(gen, lonely.first, lonely.second, SEED);
        check(s->links.empty(), "деревня без дорог к соседям нашлась");

        const settlement::Event* began = nullptr;
        const settlement::Event* starved = nullptr;
        for (const auto& ev : s->journal) {
            if (ev.type == EventType::HungerBegan && !began) began = &ev;
            if (ev.type == EventType::Starved && !starved) starved = &ev;
        }
        check(began && began->cause == lastFeeder && began->day == 4,
              "голод начался наутро, и причина — последний убитый кормилец");
        check(starved && starved->cause == began->id && starved->source == 0,
              "житель умер от голода, причина — голод, виновник — не житель, а поселение");
        if (starved) {
            const std::vector<settlement::Event> why = settlement::causes(*s, starved->id);
            check(why.size() == 3 && why[0].type == EventType::Starved &&
                      why[1].type == EventType::HungerBegan &&
                      why[2].type == EventType::ResidentKilled && why[2].source == PLAYER &&
                      why[2].cause == 0,
                  "история: смерть от голода ← голод ← убийство, совершённое игроком");
        }
    }

    // ---- 4. Журнал не зависит от нарезки догона ----
    {
        bool same = true, some = false, ended = false;
        for (usize i = 0; i < 4; ++i) {
            settlement::Settlement start;
            settlement::baseline(gen, cells[i].first, cells[i].second, SEED, start);
            for (auto& r : start.residents)
                if (r.job == Profession::Farmer || r.job == Profession::Hunter) r.alive = false;
            if (i == 3) {
                // Рудник на излёте — ещё и событие без причины.
                if (auto* m = start.siteOf(settlement::SiteKind::Mine)) m->amount = 5;
            }
            const f64 T = 160.3 * DAY;
            settlement::Settlement one = start, daily = start, uneven = start;
            settlement::advance(one, T);
            for (int d = 1; d <= 160; ++d) settlement::advance(daily, d * DAY + 11.0);
            settlement::advance(daily, T);
            for (f64 t = 0.41 * DAY; t < T; t += 0.41 * DAY) settlement::advance(uneven, t);
            settlement::advance(uneven, T);
            same = same && sameJournal(one.journal, daily.journal) &&
                   sameJournal(one.journal, uneven.journal) &&
                   one.hunger == daily.hunger && one.lastLoss == daily.lastLoss;
            some = some || !one.journal.empty();
            for (const auto& ev : one.journal) ended = ended || ev.type == EventType::HungerEnded;
        }
        check(some && ended, "голод, смерти и конец голода в журнале есть");
        check(same, "журнал одним вызовом, по суткам и по долям суток — один и тот же");
    }

    // ---- 5. Журнал переживает сохранение ----
    {
        settlement::Settlements store;
        store.setTime(2.0 * DAY + 1.0);
        settlement::Settlement* s = store.at(gen, cells[2].first, cells[2].second, SEED);
        settlement::Settlement* q = store.at(gen, cells[3].first, cells[3].second, SEED);
        if (!s || !q) { check(false, "поселения построены"); return; }
        for (const auto& r : s->residents)
            if (r.alive && r.job == Profession::Farmer) store.markDead(s->id, r.key, PLAYER);
        s->stock.clear();
        store.setTime(30.0 * DAY + 1.0);
        store.at(gen, cells[2].first, cells[2].second, SEED);
        store.at(gen, cells[3].first, cells[3].second, SEED);

        save::ByteWriter w;
        store.write(w);
        settlement::Settlements loaded;
        save::ByteReader rd(w.data());
        check(loaded.read(rd), "записано и прочитано");
        loaded.setTime(30.0 * DAY + 1.0);
        settlement::Settlement* s2 = loaded.at(gen, cells[2].first, cells[2].second, SEED);
        settlement::Settlement* q2 = loaded.at(gen, cells[3].first, cells[3].second, SEED);
        check(s2 && q2 && sameJournal(s->journal, s2->journal) &&
                  s->hunger == s2->hunger && s->lastLoss == s2->lastLoss,
              "журнал тронутого поселения и причины голода — те же после загрузки");
        check(s2 && q2 && sameJournal(q->journal, q2->journal),
              "журнал тихого выводится заново тем же");
        if (s2) {
            bool killed = false;
            for (const auto& r : s2->residents)
                if (!r.alive && r.job == Profession::Farmer) {
                    killed = true;
                    check(!loaded.markDead(s2->id, r.key, PLAYER), "убитого после загрузки не убить снова");
                    break;
                }
            check(killed, "убитые земледельцы после загрузки мертвы");
        }
    }
}

// ------------------------------------------------------------
// Поселения: порядок вопросов и независимость друг от друга
// ------------------------------------------------------------
//
// Раздел XXVIII «Больших королевств», п. 2 и 12 (docs/WORLD_SIMULATION.md
// §8). Поселение — функция зерна, рельефа, времени и вмешательств в него
// самого: не того, в каком порядке участники к нему пришли и сколько
// соседей уже построено, и не того, что случилось с соседями. Общего
// такта и общего состояния у поселений нет. Государств и правил между
// поселениями ещё нет (этап 4), и «изменение одного влияет на связанные
// только через существующие правила» здесь — «не влияет вовсе».
void testSettlementsAreIndependent() {
    group("поселения: порядок вопросов и независимость друг от друга (XXVIII, п. 2 и 12)");

    world::blocks();
    items::items();
    npc::npcRegistry();

    using settlement::Profession;
    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    world::TerrainGenerator gen(SEED);

    std::vector<std::pair<i32, i32>> cells;
    for (i32 sz = -7; sz <= 7; ++sz)
        for (i32 sx = -7; sx <= 7; ++sx)
            if (world::villageAt(sx, sz, SEED, &gen).exists) cells.push_back({ sx, sz });
    check(cells.size() >= 6, "деревень в округе хватает");
    if (cells.size() < 6) return;

    // Деревня, где без земледельцев начнётся голод: на ней проверяется,
    // что вмешательство вообще до чего-то доходит.
    usize victim = cells.size();
    for (usize i = 0; i < cells.size() && victim == cells.size(); ++i) {
        settlement::Settlement s;
        settlement::baseline(gen, cells[i].first, cells[i].second, SEED, s);
        if (s.count(Profession::Farmer) > 0) victim = i;
    }
    check(victim < cells.size(), "деревня с земледельцами нашлась");
    if (victim == cells.size()) return;

    auto idOf = [&](usize i) { return settlement::settlementId(cells[i].first, cells[i].second); };
    auto build = [&](settlement::Settlements& st, usize i) {
        return st.at(gen, cells[i].first, cells[i].second, SEED);
    };
    // Вмешательство — одно и то же, в одно и то же время мира: убиты
    // все земледельцы деревни-жертвы.
    auto killFarmers = [&](settlement::Settlements& st) {
        settlement::Settlement* s = build(st, victim);
        if (!s) return;
        std::vector<u64> farmers;
        for (const auto& r : s->residents)
            if (r.alive && r.job == Profession::Farmer) farmers.push_back(r.key);
        for (u64 k : farmers) st.markDead(s->id, k, 0x5EEDu);
    };
    auto sameJournal = [](const settlement::Settlement& a, const settlement::Settlement& b) {
        if (a.journal.size() != b.journal.size()) return false;
        for (usize i = 0; i < a.journal.size(); ++i) {
            const settlement::Event& x = a.journal[i];
            const settlement::Event& y = b.journal[i];
            if (x.id != y.id || x.type != y.type || x.day != y.day || x.where != y.where ||
                x.source != y.source || x.target != y.target || x.cause != y.cause) return false;
        }
        return a.hunger == b.hunger && a.lastLoss == b.lastLoss;
    };
    auto same = [&](const settlement::Settlement* a, const settlement::Settlement* b) {
        return a && b && sameSettlement(*a, *b) && a->simulatedTo == b->simulatedTo &&
               sameJournal(*a, *b);
    };

    const f64 T1 = 70.0 * DAY + 0.35 * DAY;    // вмешательство
    const f64 T  = 211.0 * DAY + 0.4 * DAY;    // к этому часу спрошены все

    // ---- 1. Порядок вопросов не важен ----
    //
    // Три сеанса одного мира к одному часу: поселения спрошены по
    // порядку, задом наперёд и вперемешку — частями, пока идут часы, —
    // так, как участники обходили бы мир. Разные и число уже
    // построенных соседей в момент вопроса, и нарезка догона.
    {
        settlement::Settlements fwd, back, mixed;
        for (auto* st : { &fwd, &back, &mixed }) {
            st->setTime(T1);
            killFarmers(*st);
        }
        fwd.setTime(T);
        for (usize i = 0; i < cells.size(); ++i) build(fwd, i);
        back.setTime(T);
        for (usize i = cells.size(); i-- > 0;) build(back, i);
        mixed.setTime(T1 + 13.5 * DAY);
        for (usize i = 1; i < cells.size(); i += 2) build(mixed, i);
        mixed.setTime(T1 + 77.25 * DAY);
        for (usize i = 0; i < cells.size(); i += 3) build(mixed, i);
        build(mixed, victim);
        mixed.setTime(T);
        for (usize i = cells.size(); i-- > 0;) build(mixed, i);

        bool order = true, events = false;
        for (usize i = 0; i < cells.size(); ++i) {
            const settlement::Settlement* a = fwd.find(idOf(i));
            order = order && same(a, back.find(idOf(i))) && same(a, mixed.find(idOf(i)));
            if (i == victim && a)
                for (const auto& e : a->journal)
                    events = events || e.type == settlement::EventType::Starved;
        }
        char m[200];
        std::snprintf(m, sizeof(m), "%zu поселений по порядку, задом наперёд и вперемешку по ходу "
                      "часов — те же жители, склад, места и журнал", cells.size());
        check(order, m);
        check(events, "и в журнале жертвы есть смерти от голода: сравнивали не пустые журналы");
    }

    // ---- 2. Соседи от вмешательства не меняются ----
    //
    // Два сеанса одного мира: в первом у деревни убиты все
    // земледельцы, во втором — нет. Соседи к часу вмешательства уже
    // построены и живут рядом с участником. Сама деревня разошлась,
    // остальные к тому же часу те же, и причины событий не ведут из
    // поселения в поселение. В сохранение уходит её регион.
    {
        settlement::Settlements hit, calm;
        // Без угроз суток (INTEG-009) — у всех поселений региона и с
        // нулевых суток: смерть от угрозы до часа вмешательства зовёт
        // наследника от соседа (его уход — причиной из другого поселения),
        // а проверка — о голоде и караванах.
        for (settlement::Settlements* st : { &hit, &calm }) {
            st->setTime(0.0);
            for (usize i = 0; i < cells.size(); ++i) {
                build(*st, i);
                for (const settlement::SettlementId id : st->members(settlement::regionOf(idOf(i))))
                    if (settlement::Settlement* x = st->find(id)) withoutThreats(*x);
            }
        }
        hit.setTime(T1);
        calm.setTime(T1);
        for (usize i = 0; i < cells.size(); ++i) {
            build(hit, i);
            build(calm, i);
        }
        killFarmers(hit);
        hit.setTime(T);
        calm.setTime(T);
        for (usize i = 0; i < cells.size(); ++i) {
            build(hit, i);
            build(calm, i);
        }
        // Соседи по региону могут поделиться с жертвой хлебом (караваны,
        // шаг 4.4), но только избытком сверх своих норм: никто из них
        // не умирает из-за чужой беды. Поселения других регионов — те же
        // до последней строки.
        bool others = true, kin = true, ownCauses = true;
        const settlement::RegionId home = settlement::regionOf(idOf(victim));
        std::map<settlement::EventId, settlement::SettlementId> whereOf;
        for (usize i = 0; i < cells.size(); ++i) {
            const settlement::Settlement* a = hit.find(idOf(i));
            const settlement::Settlement* c = calm.find(idOf(i));
            if (i != victim && settlement::regionOf(idOf(i)) != home) others = others && same(a, c);
            // Свои жители соседа — без пришлых (шаг 4.7): к соседу могут
            // прийти от голода, но его собственные люди живы.
            auto own = [](const settlement::Settlement* x) {
                u32 n = 0;
                for (const auto& r : x->residents) n += (r.alive && !r.newcomer) ? 1u : 0u;
                return n;
            };
            if (i != victim && settlement::regionOf(idOf(i)) == home)
                kin = kin && a && c && own(a) == own(c);
            if (!a) continue;
            for (const auto& e : a->journal) {
                whereOf[e.id] = e.where;
                ownCauses = ownCauses && e.where == a->id;
            }
        }
        // Причина, которую журналы ещё помнят, — из того же поселения.
        // Одно исключение — само правило переселения: у прихода причина —
        // уход того же жителя из соседнего поселения своего региона.
        std::map<settlement::EventId, settlement::Event> byId;
        for (usize i = 0; i < cells.size(); ++i)
            if (const settlement::Settlement* a = hit.find(idOf(i)))
                for (const auto& e : a->journal) byId[e.id] = e;
        usize linked = 0, moves = 0;
        for (usize i = 0; i < cells.size(); ++i)
            if (const settlement::Settlement* a = hit.find(idOf(i)))
                for (const auto& e : a->journal) {
                    const auto it = whereOf.find(e.cause);
                    if (e.cause == 0 || it == whereOf.end()) continue;
                    ++linked;
                    if (e.type == settlement::EventType::Arrived) {
                        const settlement::Event& why = byId[e.cause];
                        ++moves;
                        ownCauses = ownCauses && why.type == settlement::EventType::Left &&
                                    why.target == e.target &&
                                    settlement::regionOf(why.where) == settlement::regionOf(e.where);
                        continue;
                    }
                    ownCauses = ownCauses && it->second == e.where;
                }
        ownCauses = ownCauses && linked > 0;
        const settlement::Settlement* hv = hit.find(idOf(victim));
        const settlement::Settlement* cv = calm.find(idOf(victim));
        check(hv && cv && !same(hv, cv) && hv->alive() < cv->alive(),
              "тронутая деревня разошлась: убиты земледельцы, за ними — голод");
        check(others, "поселения других регионов — те же, что в мире без вмешательства");
        check(kin, "соседи по региону делятся только избытком и принимают, только если прокормят: "
                   "их собственные жители живы");
        check(ownCauses, "событие и его причина — в журнале того же поселения; из соседнего — "
                         "только уход того, кто пришёл");
        check(hit.saved() == hit.members(settlement::regionOf(idOf(victim))) &&
                  calm.saved().empty(),
              "в сохранение уходит один регион — тронутой деревни");
    }
}

// ------------------------------------------------------------
// Поселения, к которым далеко всем, забываются
//
// Построенное поселение оставалось в памяти до конца сеанса: их было
// столько, сколько деревень участники видели за сеанс. Теперь регион,
// к которому далеко всем, забывается: нетронутый — целиком (база и
// время дадут его заново), тронутый — в отложенное, как после
// загрузки. Проверяется, что долгий обход мира не растит число
// построенных сверх окрестности, а ушедшее и вернувшееся поселение —
// то же, что у того, кто никуда не уходил.
// ------------------------------------------------------------
// Заготовка регионов в рабочих потоках (SIM-001): постройка региона на
// главном потоке шла рывком кадра при входе в новые места (около 90 мс на
// хосте). База из заготовки — та же, что построенная на месте, и вопрос
// берёт её, а не строит заново; без воркеров заготовки нет.
void testSettlementPrefetch() {
    group("поселения: заготовка региона в рабочих потоках — то же, что постройка на месте");

    world::blocks();
    items::items();
    npc::npcRegistry();

    constexpr u64 SEED = 0x71A6E;
    world::TerrainGenerator gen(SEED);
    std::vector<std::pair<i32, i32>> home;
    for (i32 sz = -2; sz <= 2; ++sz)
        for (i32 sx = -2; sx <= 2; ++sx)
            if (world::villageAt(sx, sz, SEED, &gen).exists) home.push_back({ sx, sz });
    check(home.size() >= 2, "в начальном регионе есть деревни");
    if (home.size() < 2) return;

    // Без воркеров — ничего не заготавливается.
    const bool hadJobs = jobs::gJobs.running();
    if (hadJobs) jobs::gJobs.stop();
    {
        settlement::Settlements idle;
        idle.prefetch(gen, { glm::ivec2(0, 0) }, SEED);
        idle.at(gen, home[0].first, home[0].second, SEED);
        check(!idle.prefetchReady(0, 0) && idle.preparedUsed() == 0, "без воркеров заготовки нет, регион строится на месте");
    }

    // Мир сбора, который только запоминает отданные заготовкой растения
    // у колодца (GatherWorld::adopt): сбора им нет.
    struct Adopted final : settlement::GatherWorld {
        std::map<settlement::SettlementId, std::vector<settlement::GatherPlant>> got;
        const std::vector<settlement::GatherPlant>* plantsOf(const settlement::Settlement&) override {
            return nullptr;
        }
        bool ripeAt(const settlement::GatherPlant&, f64) override { return false; }
        bool pick(const settlement::GatherPlant&, f64) override { return false; }
        void adopt(const world::TerrainGenerator&, u64, const settlement::Settlement& s,
                   std::vector<settlement::GatherPlant>&& p) override {
            got[s.id] = std::move(p);
        }
    };
    Adopted adopted;

    jobs::gJobs.start(2);
    settlement::Settlements pre, plain;
    pre.setGatherWorld(&adopted);
    pre.prefetch(gen, { glm::ivec2(0, 0) }, SEED);
    bool ready = false;
    for (int i = 0; i < 2000 * SLOW_BUILD && !ready; ++i) {
        ready = pre.prefetchReady(0, 0);
        if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    check(ready, "заготовка региона дошла");
    bool same = ready;
    for (const auto& [sx, sz] : home) {
        const settlement::Settlement* a = pre.at(gen, sx, sz, SEED);
        const settlement::Settlement* b = plain.at(gen, sx, sz, SEED);
        same = same && a && b && sameSettlement(*a, *b) && a->residents.size() == b->residents.size();
        for (usize i = 0; same && i < a->residents.size(); ++i)
            same = a->residents[i].key == b->residents[i].key &&
                   a->residents[i].home == b->residents[i].home &&
                   a->residents[i].house == b->residents[i].house;
    }
    char m[160];
    std::snprintf(m, sizeof(m), "деревень %zu: из заготовки — те же, что построенные на месте; регионов из заготовки %u",
                  home.size(), pre.preparedUsed());
    check(same && pre.preparedUsed() == 1 && plain.preparedUsed() == 0, m);

    // Растения у колодца — посчитаны в рабочем потоке и отданы миру сбора
    // те же, что посчитал бы он сам (wellPlants): первый день сбора не
    // строит их чанки на главном потоке (SIM-001, INTEG-010).
    bool plantsSame = ready && adopted.got.size() == home.size();
    usize plantsTotal = 0;
    for (const auto& [sx, sz] : home) {
        const settlement::Settlement* a = pre.find(settlement::settlementId(sx, sz));
        const auto it = adopted.got.find(settlement::settlementId(sx, sz));
        if (!a || it == adopted.got.end()) { plantsSame = false; continue; }
        std::vector<settlement::GatherPlant> own;
        settlement::wellPlants(gen, SEED, *a, own);
        plantsSame = plantsSame && own.size() == it->second.size();
        for (usize i = 0; plantsSame && i < own.size(); ++i)
            plantsSame = own[i].cell == it->second[i].cell && own[i].kind == it->second[i].kind &&
                         own[i].variant == it->second[i].variant;
        plantsTotal += own.size();
    }
    std::snprintf(m, sizeof(m), "растения у колодцев из заготовки — те же, что посчитанные на месте (%zu)",
                  plantsTotal);
    check(plantsSame && plantsTotal > 0, m);

    // Поселения и рельеф уходят при работающем планировщике, когда одни
    // заготовки ещё в очереди, а другие идут (заготовок больше, чем
    // воркеров): не начатые отменены и рельефа не трогают, хотя
    // планировщик их не выбросит и выполнит позже; начатые поселения
    // дожидаются. Под ASan полного прогона чтение ушедшего видно.
    {
        auto gone = std::make_unique<world::TerrainGenerator>(SEED + 1);
        auto st = std::make_unique<settlement::Settlements>();
        std::vector<glm::ivec2> far;
        for (i32 k = 0; k < 8; ++k) far.push_back(glm::ivec2(40 + 10 * k, -40 - 10 * k));
        st->prefetch(*gone, far, SEED + 1);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        st.reset();
        gone.reset();
        // Очередь дорабатывается: отменённые выходят, ничего не тронув.
        jobs::gJobs.stop();
        jobs::gJobs.start(2);
        check(true, "заготовки, отменённые уходом поселений, ушедшего рельефа не трогают");
    }
    jobs::gJobs.stop();
    if (hadJobs) jobs::gJobs.start(2);
}

void testSettlementsForgetFar() {
    group("поселения: дальние забываются, вернувшиеся — те же");

    world::blocks();
    items::items();
    npc::npcRegistry();

    using settlement::Profession;
    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    world::TerrainGenerator gen(SEED);

    // Деревни региона (0, 0) — ячейки от −2 до 2.
    std::vector<std::pair<i32, i32>> home;
    for (i32 sz = -2; sz <= 2; ++sz)
        for (i32 sx = -2; sx <= 2; ++sx)
            if (world::villageAt(sx, sz, SEED, &gen).exists) home.push_back({ sx, sz });
    check(home.size() >= 2, "в начальном регионе есть деревни");
    if (home.size() < 2) return;

    usize victim = home.size();
    for (usize i = 0; i < home.size() && victim == home.size(); ++i) {
        settlement::Settlement s;
        settlement::baseline(gen, home[i].first, home[i].second, SEED, s);
        if (s.count(Profession::Farmer) > 0) victim = i;
    }
    check(victim < home.size(), "деревня с земледельцами нашлась");
    if (victim == home.size()) return;

    auto build = [&](settlement::Settlements& st, i32 sx, i32 sz) {
        return st.at(gen, sx, sz, SEED);
    };
    auto killFarmers = [&](settlement::Settlements& st) {
        settlement::Settlement* s = build(st, home[victim].first, home[victim].second);
        if (!s) return;
        std::vector<u64> farmers;
        for (const auto& r : s->residents)
            if (r.alive && r.job == Profession::Farmer) farmers.push_back(r.key);
        for (u64 k : farmers) st.markDead(s->id, k, 0x5EEDu);
    };
    auto same = [](const settlement::Settlement* a, const settlement::Settlement* b) {
        if (!a || !b || !sameSettlement(*a, *b) || a->simulatedTo != b->simulatedTo ||
            a->journal.size() != b->journal.size() || a->hunger != b->hunger ||
            a->lastLoss != b->lastLoss) return false;
        for (usize i = 0; i < a->journal.size(); ++i)
            if (a->journal[i].id != b->journal[i].id) return false;
        return true;
    };
    auto around = [](i32 cx, i32 cz, i32 ring) {
        std::vector<glm::ivec2> v;
        for (i32 dz = -ring; dz <= ring; ++dz)
            for (i32 dx = -ring; dx <= ring; ++dx) v.push_back({ cx + dx, cz + dz });
        return v;
    };

    const f64 T1 = 70.0 * DAY + 0.35 * DAY;    // вмешательство
    const f64 T  = 260.0 * DAY + 0.4 * DAY;    // возвращение

    // Один никуда не уходит, другой уходит далеко и возвращается.
    settlement::Settlements stay, roam;
    for (auto* st : { &stay, &roam }) {
        st->setTime(T1);
        killFarmers(*st);
        for (const auto& [sx, sz] : home) build(*st, sx, sz);
    }
    const usize builtHome = roam.builtCount();

    // Ушёл далеко на восток: начальный регион тронут — уходит в
    // отложенное целиком.
    const usize forgotten = roam.forgetExcept(around(40, 0, 3));
    check(forgotten == builtHome && roam.builtCount() == 0,
          "ушли — начальный регион забыт целиком");
    check(roam.deviationCount() == builtHome,
          "тронутый регион отложен целиком, как в сохранении");
    const settlement::SettlementId victimId =
        settlement::settlementId(home[victim].first, home[victim].second);
    u64 killed = 0;
    if (const settlement::Settlement* v = stay.find(victimId))
        for (const auto& r : v->residents)
            if (!r.alive) { killed = r.key; break; }
    check(killed != 0 && roam.isDead(victimId, killed),
          "отложенное помнит убитых и без постройки");

    // Долгий обход: шестьдесят ячеек на восток, по суткам на ячейку.
    // Спрашиваются ячейки на два кольца вокруг, забываются регионы
    // дальше трёх.
    usize maxBuilt = 0, visited = 0;
    bool onlyNear = true;
    std::set<settlement::SettlementId> seen;
    f64 now = T1 + 5.0 * DAY;
    for (i32 cx = 40; cx <= 100; ++cx, now += DAY) {
        roam.setTime(now);
        for (const glm::ivec2 c : around(cx, 0, 2))
            if (const settlement::Settlement* s = build(roam, c.x, c.y)) seen.insert(s->id);
        roam.forgetExcept(around(cx, 0, 3));
        maxBuilt = std::max(maxBuilt, roam.builtCount());

        // Построено ровно то, что в регионах вокруг.
        std::set<settlement::RegionId> near;
        for (const glm::ivec2 c : around(cx, 0, 3))
            near.insert(settlement::regionOf(settlement::settlementId(c.x, c.y)));
        usize inNear = 0;
        for (settlement::RegionId r : near) inNear += roam.members(r).size();
        onlyNear = onlyNear && inNear == roam.builtCount();
    }
    visited = seen.size();
    char m[200];
    std::snprintf(m, sizeof(m), "обход: построено не больше %zu разом из %zu виденных",
                  maxBuilt, visited);
    check(visited > 2 * maxBuilt, m);
    check(onlyNear, "построены только регионы рядом с участником");

    // Нетронутое забытое — то же, что построенное впервые: место на
    // обходе, к которому вернулись позже.
    {
        settlement::Settlements fresh;
        fresh.setTime(T);
        roam.setTime(T);
        roam.forgetExcept(around(60, 0, 3));
        bool untouched = true;
        usize n = 0;
        for (const glm::ivec2 c : around(60, 0, 2)) {
            const settlement::Settlement* a = build(fresh, c.x, c.y);
            const settlement::Settlement* b = build(roam, c.x, c.y);
            if (!a && !b) continue;
            untouched = untouched && same(a, b);
            ++n;
        }
        check(n > 0 && untouched, "забытое нетронутое при возвращении — то же, что построенное впервые");
    }

    // Вернулся домой: тронутое — то же, что у того, кто не уходил.
    stay.setTime(T);
    roam.setTime(T);
    roam.forgetExcept(around(0, 0, 3));
    bool back = true;
    for (const auto& [sx, sz] : home) {
        const settlement::Settlement* a = build(stay, sx, sz);
        const settlement::Settlement* b = build(roam, sx, sz);
        back = back && same(a, b);
    }
    check(back, "вернувшиеся тронутые поселения — те же жители, склад, места и журнал");
    check(roam.deviationCount() == stay.deviationCount(),
          "в сохранение уходит то же, что у не уходившего");
}

// ------------------------------------------------------------
// Регион — единица догона (этап 4, шаг 4.2)
// ------------------------------------------------------------
//
// Поселения региона живут вместе: строится и догоняется регион
// целиком, повтор ищется по общему состоянию, в сохранение уходит
// регион, в который вмешались (docs/archive/audits/REGION_AUDIT.md §3). Обмена
// между ними ещё нет, поэтому каждое поселение региона обязано
// остаться тем же, что прожило бы в одиночку.
void testRegionsLiveTogether() {
    group("регион: поселения живут вместе — один догон, общий цикл, одно сохранение");

    world::blocks();
    items::items();
    npc::npcRegistry();

    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    world::TerrainGenerator gen(SEED);
    using settlement::regionOfCell;

    // ---- 1. Геометрия: 5×5 ячеек, середина в кратных пяти ----
    {
        bool cells = true;
        for (i32 c = -40; c <= 40; ++c) {
            const i32 r = regionOfCell(c);
            const i32 first = settlement::regionFirstCell(r);
            cells = cells && first <= c && c < first + settlement::REGION_CELLS &&
                    regionOfCell(first) == r && regionOfCell(first + 4) == r;
        }
        bool slice = true;
        for (i32 c = -2; c <= 2; ++c) slice = slice && regionOfCell(c) == 0;
        check(cells && regionOfCell(-3) == -1 && regionOfCell(3) == 1,
              "регион — ячейки [5i − 2, 5i + 2], и в отрицательных координатах тоже");
        check(slice, "срез у начала пути (ячейки от −2 до 2) — целиком в регионе (0, 0)");
    }

    // Регионы с деревнями: свой и соседи, в том числе отрицательные.
    struct Reg { i32 rx, rz; std::vector<std::pair<i32, i32>> cells; };
    std::vector<Reg> regs, solos;
    for (i32 rz = -2; rz <= 1; ++rz)
        for (i32 rx = -2; rx <= 1; ++rx) {
            Reg r{ rx, rz, {} };
            for (i32 sz = settlement::regionFirstCell(rz); sz < settlement::regionFirstCell(rz) + 5; ++sz)
                for (i32 sx = settlement::regionFirstCell(rx); sx < settlement::regionFirstCell(rx) + 5; ++sx)
                    if (world::villageAt(sx, sz, SEED, &gen).exists) r.cells.push_back({ sx, sz });
            if (r.cells.size() >= 2) regs.push_back(r);
            if (r.cells.size() == 1) solos.push_back(r);
        }
    check(regs.size() >= 4, "регионов с двумя деревнями и больше хватает");
    if (regs.size() < 4) return;

    // ---- 2. Спросили одно — построен и догнан весь регион ----
    //
    // Поселение одно в своём регионе — то же, что прожило бы одно,
    // вплоть до журнала: обмена у него нет. Убитые земледельцы в первом
    // поселении дают события, и повтор группы обязан их не пропустить.
    {
        bool whole = true, alone = true, sameTime = true;
        i32 lonely = 0;
        std::vector<Reg> all = regs;
        all.insert(all.end(), solos.begin(), solos.end());
        const f64 T = 300.0 * DAY + 0.6 * DAY;
        for (const Reg& r : all) {
            settlement::Settlements store;
            store.setTime(40.0 * DAY);
            settlement::Settlement* first = store.at(gen, r.cells[0].first, r.cells[0].second, SEED);
            if (!first) { whole = false; continue; }
            whole = whole && store.builtCount() == r.cells.size() &&
                    store.members(settlement::regionOf(first->id)).size() == r.cells.size();
            std::vector<u64> farmers;
            for (const auto& res : first->residents)
                if (res.alive && res.job == settlement::Profession::Farmer) farmers.push_back(res.key);
            for (u64 k : farmers) store.markDead(first->id, k, 7);
            store.setTime(T);
            store.at(gen, r.cells.back().first, r.cells.back().second, SEED);

            for (usize i = 0; i < r.cells.size(); ++i) {
                const settlement::Settlement* got =
                    store.find(settlement::settlementId(r.cells[i].first, r.cells[i].second));
                sameTime = sameTime && got && got->simulatedTo == T;
                if (!got || !got->links.empty()) continue;
                ++lonely;
                settlement::Settlement one;
                settlement::baseline(gen, r.cells[i].first, r.cells[i].second, SEED, one);
                settlement::advance(one, 40.0 * DAY);
                if (i == 0)
                    for (u64 k : farmers)
                        for (auto& res : one.residents)
                            if (res.key == k) res.alive = false;
                settlement::advance(one, T);
                bool journal = i == 0 || got->journal.size() == one.journal.size();
                if (i > 0)
                    for (usize k = 0; k < one.journal.size(); ++k)
                        journal = journal && got->journal[k].id == one.journal[k].id;
                alone = alone && sameSettlement(*got, one) && journal;
            }
        }
        check(whole, "спросили одно поселение — построен весь его регион");
        check(sameTime, "время у поселений региона одно");
        char m[160];
        std::snprintf(m, sizeof(m), "поселение, одно в регионе, — то же, что прожило бы одно "
                      "(таких %d)", lonely);
        check(alone && lonely > 0, m);
    }

    // ---- 3. Общий цикл находится: долгий срок — не долгий счёт ----
    {
        u64 worst = 0;
        bool whole = true;
        for (const Reg& r : regs) {
            std::vector<settlement::Settlement> v(r.cells.size());
            std::vector<settlement::Settlement*> g;
            for (usize i = 0; i < r.cells.size(); ++i) {
                settlement::baseline(gen, r.cells[i].first, r.cells[i].second, SEED, v[i]);
                g.push_back(&v[i]);
            }
            const auto reps = settlement::advance(g, 100000.0 * DAY + 1.0);
            for (const auto& rep : reps) {
                whole = whole && !rep.truncated && rep.days == 100000;
                worst = std::max(worst, rep.livedDays);
            }
        }
        char m[160];
        std::snprintf(m, sizeof(m), "сто тысяч суток региона — прожито по одним не больше %llu",
                      (unsigned long long)worst);
        check(whole && worst < 1000, m);
    }

    // ---- 4. Поселение, посчитанное дальше, ждёт остальных ----
    //
    // Пока не все в строю, каждый живёт сам, без обмена: прочие догоняют
    // ушедшего вперёд поодиночке, и дальше регион живёт вместе. Свои
    // сутки ушедший второй раз не проживает.
    {
        const Reg& r = regs[0];
        std::vector<settlement::Settlement> v(r.cells.size()), w(r.cells.size());
        std::vector<settlement::Settlement*> g, gw;
        for (usize i = 0; i < r.cells.size(); ++i) {
            settlement::baseline(gen, r.cells[i].first, r.cells[i].second, SEED, v[i]);
            settlement::baseline(gen, r.cells[i].first, r.cells[i].second, SEED, w[i]);
            g.push_back(&v[i]);
            gw.push_back(&w[i]);
        }
        settlement::advance(v[0], 50.0 * DAY + 2.0);
        const auto reps = settlement::advance(g, 90.0 * DAY + 2.0);
        for (auto& x : w) settlement::advance(x, 50.0 * DAY + 2.0);
        settlement::advance(gw, 90.0 * DAY + 2.0);
        bool same = reps[0].livedDays <= 40;
        for (usize i = 0; i < w.size(); ++i)
            same = same && sameSettlement(v[i], w[i]) && v[i].simulatedTo == w[i].simulatedTo &&
                   v[i].outgoing.size() == w[i].outgoing.size();
        check(same, "загруженное дальше прочих не проживает свои сутки дважды");
    }

    // ---- 5. Сохраняется регион, в который вмешались, — весь ----
    {
        const Reg& r = regs[1];
        settlement::Settlements store;
        store.setTime(30.0 * DAY);
        settlement::Settlement* s = store.at(gen, r.cells[0].first, r.cells[0].second, SEED);
        if (!s) { check(false, "поселение построено"); return; }
        store.markDead(s->id, s->residents.back().key, 7);
        const std::vector<settlement::SettlementId> ids = store.saved();
        check(ids.size() == r.cells.size() && ids == store.members(settlement::regionOf(s->id)),
              "тронуто одно — в сохранение уходит весь регион");
        save::ByteWriter wr;
        store.write(wr);
        settlement::Settlements loaded;
        save::ByteReader rd(wr.data());
        check(loaded.read(rd), "регион записан и прочитан");
        loaded.setTime(80.0 * DAY);
        store.setTime(80.0 * DAY);
        loaded.at(gen, r.cells.back().first, r.cells.back().second, SEED);
        store.at(gen, r.cells.back().first, r.cells.back().second, SEED);
        bool same = true;
        for (const auto& c : r.cells) {
            const auto id = settlement::settlementId(c.first, c.second);
            const settlement::Settlement* a = store.find(id);
            const settlement::Settlement* b = loaded.find(id);
            same = same && a && b && sameSettlement(*a, *b) && a->simulatedTo == b->simulatedTo;
        }
        check(same, "после загрузки регион живёт дальше тем же, что без неё");
    }
}

// ------------------------------------------------------------
// Угроза дороге — событие по ключу суток (SIM-004; ответы автора 11 ноября 2026)
// ------------------------------------------------------------
//

// ------------------------------------------------------------
// Караваны (этап 4, шаг 4.4)
// ------------------------------------------------------------
//
// Поселения региона делятся по дорогам: то, чего соседу не хватает до
// норм запаса, едет к нему из того, что у отправителя сверх своих норм,
// — настоящим грузом со склада, сутками пути, на склад получателя
// (settlement::advance по группе). Груз в пути — у отправителя.
namespace caravancheck {

/// Деревни региона — базы, по номеру поселения.
std::vector<settlement::Settlement> regionOf(const world::TerrainGenerator& gen, i32 rx, i32 rz,
                                            u64 seed) {
    std::vector<settlement::Settlement> v;
    for (i32 sx = settlement::regionFirstCell(rx); sx < settlement::regionFirstCell(rx) + 5; ++sx)
        for (i32 sz = settlement::regionFirstCell(rz); sz < settlement::regionFirstCell(rz) + 5; ++sz) {
            settlement::Settlement s;
            if (settlement::baseline(gen, sx, sz, seed, s)) v.push_back(std::move(s));
        }
    std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    return v;
}

std::vector<settlement::Settlement*> ptrs(std::vector<settlement::Settlement>& v) {
    std::vector<settlement::Settlement*> g;
    for (auto& s : v) g.push_back(&s);
    return g;
}

/// Предметы региона: склады и груз в пути.
std::map<u16, i64> holdings(const std::vector<settlement::Settlement>& v) {
    std::map<u16, i64> out;
    for (const auto& s : v) {
        for (const auto& st : s.stock) out[st.itemId] += st.count;
        for (const auto& c : s.outgoing)
            for (const auto& st : c.cargo) out[st.itemId] += st.count;
    }
    return out;
}

bool sameCaravans(const settlement::Settlement& a, const settlement::Settlement& b) {
    if (a.outgoing.size() != b.outgoing.size()) return false;
    for (usize i = 0; i < a.outgoing.size(); ++i) {
        const auto& x = a.outgoing[i];
        const auto& y = b.outgoing[i];
        if (x.to != y.to || x.arrives != y.arrives || x.cargo.size() != y.cargo.size()) return false;
        for (usize k = 0; k < x.cargo.size(); ++k)
            if (x.cargo[k].itemId != y.cargo[k].itemId || x.cargo[k].count != y.cargo[k].count)
                return false;
    }
    return true;
}

} // namespace caravancheck

// Дороги были опасны только рядом с участником: тварь убивала
// караванщика, груз ложился под ноги, а вне экрана караван не терялся
// никогда. Теперь караван и путника уносят звери невычищенного логова
// у отправителя или получателя — по ключу суток пути, одинаково на
// глазах и вне; без логова дорога спокойна. Груз пропал, плата — у
// отправителя, у него же событие «караван пропал».
void testRoadThreatByDayKey() {
    group("поселение: угроза дороге — по ключу суток, одна на глазах и вне (SIM-004)");
    using namespace caravancheck;

    world::blocks();
    items::items();
    npc::npcRegistry();

    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    world::TerrainGenerator gen(SEED);
    char m[220];

    struct R { i32 rx, rz; };
    std::vector<R> regions;
    for (i32 rz = -3; rz <= 3; ++rz)
        for (i32 rx = -3; rx <= 3; ++rx) {
            const auto v = regionOf(gen, rx, rz, SEED);
            bool lair = false;
            for (const auto& s : v) lair = lair || (!s.lairs.empty() && !s.links.empty());
            if (v.size() >= 2 && lair) regions.push_back({ rx, rz });
        }
    check(!regions.empty(), "регионы с дорогой у логова нашлись");
    if (regions.empty()) return;

    // ---- 1. Правило: только у логова, раз в BEAST_DAYS суток пути ----
    {
        const auto v = regionOf(gen, regions[0].rx, regions[0].rz, SEED);
        const settlement::Settlement* at = nullptr;
        for (const auto& s : v) if (!at && !s.lairs.empty() && !s.links.empty()) at = &s;
        u32 hits = 0, named = 0, calm = 0, again = 0;
        settlement::Settlement quiet = *at;
        quiet.lairs.clear();
        constexpr u32 DAYS = 4000;
        for (u64 d = 1; d <= DAYS; ++d) {
            const settlement::RoadToll t = settlement::roadToll(*at, nullptr, d, at->links.front().to);
            const settlement::RoadToll t2 = settlement::roadToll(*at, nullptr, d, at->links.front().to);
            hits += t.lost ? 1u : 0u;
            named += t.lost && t.lair == at->lairs.front() ? 1u : 0u;
            again += t.lost == t2.lost && t.lair == t2.lair ? 1u : 0u;
            calm += settlement::roadToll(quiet, nullptr, d, at->links.front().to).lost ? 1u : 0u;
        }
        std::snprintf(m, sizeof(m), "у логова за %u суток пути пропаж %u (ждали около %u), без логова — %u",
                      DAYS, hits, DAYS / settlement::BEAST_DAYS, calm);
        check(hits > DAYS / settlement::BEAST_DAYS / 2 && hits < DAYS / settlement::BEAST_DAYS * 2 && calm == 0, m);
        check(named == hits && again == DAYS, "уносят звери названного логова; те же сутки — тот же ответ");
    }

    // ---- 2. Регион: одним вызовом = по суткам; груз в счёте; плата остаётся ----
    {
        bool same = true, conserved = true, paidStays = true, sourced = true;
        u64 losses = 0, lostItems = 0;
        for (usize k = 0; k < regions.size() && k < 4; ++k) {
            auto a = regionOf(gen, regions[k].rx, regions[k].rz, SEED), b = a;
            const auto before = holdings(a);
            settlement::advance(ptrs(a), 300.0 * DAY + 2.0);
            std::map<u16, i64> flow;
            u64 paid = 0, earned = 0;
            for (i32 d = 1; d <= 300; ++d) {
                const auto reps = settlement::advance(ptrs(b), (f64)d * DAY + 2.0);
                for (usize i = 0; i < reps.size(); ++i) {
                    paid += reps[i].paid;
                    earned += reps[i].earned;
                    for (const auto& f : reps[i].items) {
                        flow[f.itemId] += (i64)f.produced - (i64)f.consumed - (i64)f.lost;
                        lostItems += f.lost;
                    }
                    for (const auto& e : reps[i].events) {
                        if (e.type != settlement::EventType::CaravanLost) continue;
                        ++losses;
                        // Источник — логово отправителя или получателя.
                        bool known = false;
                        for (const auto& s : b)
                            if (s.id == e.where || s.id == e.target)
                                for (const auto l : s.lairs) known = known || l == e.source;
                        sourced = sourced && known;
                    }
                }
            }
            for (usize i = 0; i < a.size(); ++i)
                same = same && sameSettlement(a[i], b[i]) && sameCaravans(a[i], b[i]);
            const auto after = holdings(b);
            std::map<u16, i64> expect = before;
            for (const auto& [id, n] : flow) expect[id] += n;
            for (const auto& [id, n] : expect) conserved = conserved && (after.count(id) ? after.at(id) : 0) == n;
            for (const auto& [id, n] : after) conserved = conserved && (expect.count(id) ? expect.at(id) : 0) == n;
            paidStays = paidStays && paid == earned;
        }
        std::snprintf(m, sizeof(m), "триста суток у логов: караванов пропало %llu, предметов в них %llu",
                      (unsigned long long)losses, (unsigned long long)lostItems);
        check(losses > 0 && lostItems > 0, m);
        check(same, "одним вызовом догона и по суткам — один и тот же регион: исход не зависит от того, как прожито");
        check(conserved, "склады и груз в пути = начало + принесено − съедено − пропало в пути");
        check(paidStays && sourced, "плата остаётся у отправителя; источник события — логово у дороги");
    }

    // ---- 3. Логова вычищены — дороги спокойны ----
    {
        u64 losses = 0;
        for (usize k = 0; k < regions.size() && k < 4; ++k) {
            auto v = regionOf(gen, regions[k].rx, regions[k].rz, SEED);
            calmRoads(v);
            const auto reps = settlement::advance(ptrs(v), 300.0 * DAY + 2.0);
            for (const auto& rp : reps)
                for (const auto& e : rp.events) losses += e.type == settlement::EventType::CaravanLost ? 1u : 0u;
        }
        check(losses == 0, "без логова за триста суток не пропал ни один караван");
    }

    // ---- 4. Путник: не дошёл — событие дома, его нет ни дома, ни у соседа, ни в пути ----
    {
        bool tried = false, gone = false, marked = false, counted = false;
        for (usize k = 0; k < regions.size() && !tried; ++k) {
            auto v = regionOf(gen, regions[k].rx, regions[k].rz, SEED);
            usize i = 0;
            while (i < v.size() && (v[i].lairs.empty() || v[i].links.empty())) ++i;
            if (i == v.size()) continue;
            usize w = v[i].residents.size();
            for (usize q = 0; q < v[i].residents.size(); ++q)
                if (v[i].residents[q].alive && v[i].residents[q].job != settlement::Profession::Elder) w = q;
            if (w == v[i].residents.size()) continue;
            tried = true;
            settlement::Migrant mg;
            mg.who = v[i].residents[w];
            mg.to = v[i].links.front().to;
            mg.arrives = 400;   // долгая дорога: за неё звери придут наверняка
            const u64 key = mg.who.key;
            v[i].residents.erase(v[i].residents.begin() + (std::ptrdiff_t)w);
            v[i].departed.insert(std::lower_bound(v[i].departed.begin(), v[i].departed.end(), key), key);
            v[i].leaving.push_back(mg);
            u64 perished = 0;
            const auto reps = settlement::advance(ptrs(v), 399.0 * DAY + 2.0);
            for (const auto& rp : reps) perished += rp.perished;
            gone = true;
            for (const auto& s : v) {
                gone = gone && s.resident(key) == nullptr;
                for (const auto& l : s.leaving) gone = gone && l.who.key != key;
            }
            for (const auto& e : v[i].journal)
                marked = marked || (e.type == settlement::EventType::TakenByBeasts && e.target == key &&
                                    e.source == v[i].lairs.front());
            counted = perished >= 1;
        }
        check(tried, "деревня у логова с дорогой и жителем нашлась");
        check(gone && marked && counted,
              "путника унесли звери: событие дома с логовом-источником, в отчёте — не дошёл, нигде его нет");
    }
}

void testCaravans() {
    group("караваны: избыток едет туда, где не хватает, — настоящим грузом по дороге региона");
    using namespace caravancheck;

    world::blocks();
    items::items();
    npc::npcRegistry();

    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    world::TerrainGenerator gen(SEED);

    struct R { i32 rx, rz; };
    std::vector<R> regions;
    for (i32 rz = -3; rz <= 3; ++rz)
        for (i32 rx = -3; rx <= 3; ++rx)
            if (regionOf(gen, rx, rz, SEED).size() >= 2) regions.push_back({ rx, rz });
    check(regions.size() >= 10, "регионов с двумя деревнями и больше хватает");

    // ---- 1. Дороги поселения — дороги региона, в обе стороны ----
    {
        bool inside = true, mutual = true, days = true;
        for (const R& r : regions) {
            const auto v = regionOf(gen, r.rx, r.rz, SEED);
            const auto& roads = world::regionRoads(r.rx, r.rz, SEED, &gen);
            for (const auto& s : v)
                for (const auto& l : s.links) {
                    const auto it = std::find_if(v.begin(), v.end(),
                                                 [&](const auto& o) { return o.id == l.to; });
                    inside = inside && it != v.end() && settlement::regionOf(l.to) == settlement::regionOf(s.id);
                    if (it == v.end()) continue;
                    mutual = mutual && std::any_of(it->links.begin(), it->links.end(),
                                                   [&](const auto& b) { return b.to == s.id; });
                    for (const auto& road : roads) {
                        const auto a = settlement::settlementId(road.a.x, road.a.y);
                        const auto b = settlement::settlementId(road.b.x, road.b.y);
                        if ((a == s.id && b == l.to) || (b == s.id && a == l.to))
                            days = days && l.days == 1u + (u32)(road.length() /
                                                                settlement::CARAVAN_BLOCKS_PER_DAY);
                    }
                }
        }
        check(inside && mutual, "дорога поселения ведёт к поселению своего региона, и обратно — тоже");
        check(days, "сутки пути — по длине дороги");
    }

    // ---- 2. Предметы не возникают и не пропадают ----
    i32 trading = 0;
    {
        bool conserved = true, balanced = true;
        for (const R& r : regions) {
            auto v = regionOf(gen, r.rx, r.rz, SEED);
            const auto before = holdings(v);
            const auto reps = settlement::advance(ptrs(v), 1000.0 * DAY + 1.0);
            std::map<u16, i64> flow;
            i64 sent = 0, received = 0, transit = 0, lost = 0;
            for (const auto& rep : reps)
                for (const auto& f : rep.items) {
                    // Пропавшее на дороге (угроза дороге, SIM-004) — в
                    // счёте: отправлено и не дошло.
                    flow[f.itemId] += (i64)f.produced - (i64)f.consumed - (i64)f.lost;
                    sent += (i64)f.sent;
                    received += (i64)f.received;
                    lost += (i64)f.lost;
                }
            for (const auto& s : v)
                for (const auto& c : s.outgoing)
                    for (const auto& st : c.cargo) transit += st.count;
            const auto after = holdings(v);
            std::map<u16, i64> expect = before;
            for (const auto& [id, n] : flow) expect[id] += n;
            for (const auto& [id, n] : expect) conserved = conserved && (after.count(id) ? after.at(id) : 0) == n;
            for (const auto& [id, n] : after) conserved = conserved && (expect.count(id) ? expect.at(id) : 0) == n;
            balanced = balanced && sent - received - lost == transit;
            if (sent > 0) ++trading;
        }
        char m[256];
        std::snprintf(m, sizeof(m), "тысяча суток %zu регионов: склады и груз в пути = начало + "
                      "принесено − съедено − пропало в пути; караваны ходят в %d", regions.size(), trading);
        check(conserved && trading > 0, m);
        check(balanced, "ушло караванами − пришло − пропало = то, что в пути");
    }

    // ---- 3. Уходит только избыток ----
    //
    // По суткам: всё, что поселение отправило за сутки, оставляет ему
    // не меньше его норм запаса — тех, что были при отправке. В полночь
    // караваны уходят раньше, чем приходят переселенцы (advance:
    // отправка, потом приход), и пришедший в те же сутки поднимает нормы
    // уже после отправки: его нормы в счёт не идут.
    {
        bool keeps = true;
        u64 seen = 0, afterArrival = 0;
        for (const R& r : regions) {
            auto v = regionOf(gen, r.rx, r.rz, SEED);
            for (i32 d = 1; d <= 400; ++d) {
                const auto reps = settlement::advance(ptrs(v), (f64)d * DAY + 1.0);
                for (usize i = 0; i < v.size(); ++i)
                    for (const auto& f : reps[i].items) {
                        if (f.sent == 0) continue;
                        ++seen;
                        u32 arrivedNorm = 0;
                        for (const auto& e : reps[i].events) {
                            if (e.type != settlement::EventType::Arrived) continue;
                            const settlement::Resident* who = v[i].resident(e.target);
                            if (!who || !who->alive) continue;
                            for (const auto& st : settlement::professions().get(who->job).reserve)
                                if (st.itemId == f.itemId) arrivedNorm += st.count;
                        }
                        if (arrivedNorm > 0) ++afterArrival;
                        const u32 norm = v[i].reserveOf(f.itemId) - arrivedNorm;
                        if (v[i].stockOf(f.itemId) >= norm) continue;
                        std::printf("       сутки %d, поселение %zu, предмет %u: запас %u, нормы при отправке %u\n",
                                    d, i, (unsigned)f.itemId, v[i].stockOf(f.itemId), norm);
                        keeps = false;
                    }
            }
        }
        char m[192];
        std::snprintf(m, sizeof(m), "отправитель оставляет себе свои нормы (отправок %llu, из них в сутки "
                      "прихода переселенцев %llu)", (unsigned long long)seen, (unsigned long long)afterArrival);
        check(keeps && seen > 0, m);
    }

    // ---- 4. Догон одним вызовом = по суткам = по третям суток ----
    {
        bool same = true;
        for (usize k = 0; k < regions.size() && k < 6; ++k) {
            const R& r = regions[k];
            auto a = regionOf(gen, r.rx, r.rz, SEED), b = a, c = a;
            settlement::advance(ptrs(a), 400.0 * DAY + 2.0);
            for (i32 d = 1; d <= 400; ++d) settlement::advance(ptrs(b), (f64)d * DAY + 2.0);
            for (i32 t = 1; t <= 1200; ++t) settlement::advance(ptrs(c), (f64)t * DAY / 3.0 + 2.0);
            for (usize i = 0; i < a.size(); ++i)
                same = same && sameSettlement(a[i], b[i]) && sameSettlement(a[i], c[i]) &&
                       sameCaravans(a[i], b[i]) && sameCaravans(a[i], c[i]);
        }
        check(same, "четыреста суток с караванами — одним вызовом, по суткам и по третям — одно и то же");
    }

    // ---- 5. Соседи кормят в голод ----
    //
    // У деревни убиты все земледельцы и вынесен хлеб. Одна — вымирает,
    // в регионе — соседи везут хлеб, и смертей от голода меньше.
    //
    // Жизни считаются по самим жителям деревни, где бы они ни были:
    // в регионе голодный уходит к соседу (migrateDay) и жив там или в
    // пути, а пришлые к ней — не её жители. Счёт по головам в самой
    // деревне считал ушедшего погибшим.
    {
        auto livesOf = [](const std::vector<settlement::Settlement>& all,
                          const std::unordered_set<u64>& keys) {
            u32 n = 0;
            for (const settlement::Settlement& s : all) {
                for (const settlement::Resident& res : s.residents)
                    n += (res.alive && keys.count(res.key)) ? 1u : 0u;
                for (const settlement::Migrant& m : s.leaving)
                    n += (m.who.alive && keys.count(m.who.key)) ? 1u : 0u;
            }
            return n;
        };
        i32 cases = 0, helped = 0, worse = 0;
        for (const R& r : regions) {
            auto v = regionOf(gen, r.rx, r.rz, SEED);
            for (usize i = 0; i < v.size() && cases < 12; ++i) {
                if (v[i].links.empty()) continue;
                auto region = v;
                withoutThreats(region);   // помощь соседей — без угроз суток
                settlement::Settlement alone = region[i];
                std::unordered_set<u64> own;
                for (const settlement::Resident& res : v[i].residents) own.insert(res.key);
                for (settlement::Settlement* s : { &region[i], &alone }) {
                    for (auto& res : s->residents)
                        if (res.job == settlement::Profession::Farmer) res.alive = false;
                    s->take(items::ITEM_BREAD, s->stockOf(items::ITEM_BREAD));
                }
                settlement::advance(ptrs(region), 60.0 * DAY + 1.0);
                settlement::advance(alone, 60.0 * DAY + 1.0);
                ++cases;
                const u32 inRegion = livesOf(region, own), byItself = livesOf({ alone }, own);
                if (inRegion > byItself) ++helped;
                if (inRegion < byItself) ++worse;
            }
        }
        char m[200];
        std::snprintf(m, sizeof(m), "без земледельцев и хлеба: соседи спасли жизни в %d случаях из %d, "
                      "хуже, чем одной, не было ни разу (%d)", helped, cases, worse);
        check(cases > 0 && helped > 0 && worse == 0, m);
    }

    // ---- 6. Груз в пути переживает сохранение ----
    {
        bool tested = false, same = true;
        for (const R& r : regions) {
            const auto v = regionOf(gen, r.rx, r.rz, SEED);
            settlement::Settlements store;
            settlement::Settlement* s = nullptr;
            f64 t = 0.0;
            for (i32 d = 1; d <= 60 && !s; ++d) {
                t = (f64)d * DAY + 5.0;
                store.setTime(t);
                settlement::Settlement* first =
                    store.at(gen, settlement::settlementX(v[0].id), settlement::settlementZ(v[0].id), SEED);
                for (const auto& m : v)
                    if (const auto* x = store.find(m.id); x && !x->outgoing.empty()) s = first;
            }
            if (!s) continue;
            // Тронуть регион: убит стражник — сохранится весь.
            for (const auto& res : s->residents)
                if (res.alive && res.job == settlement::Profession::Guard) {
                    store.markDead(s->id, res.key, 9);
                    break;
                }
            save::ByteWriter w;
            store.write(w);
            settlement::Settlements loaded;
            save::ByteReader rd(w.data());
            same = loaded.read(rd);
            for (auto* st : { &store, &loaded }) {
                st->setTime(t + 30.0 * DAY);
                st->at(gen, settlement::settlementX(v[0].id), settlement::settlementZ(v[0].id), SEED);
            }
            for (const auto& m : v) {
                const auto* a = store.find(m.id);
                const auto* b = loaded.find(m.id);
                same = same && a && b && sameSettlement(*a, *b) && sameCaravans(*a, *b);
            }
            tested = true;
            break;
        }
        check(tested && same, "караван в пути — в сохранении: после загрузки регион живёт тем же");
    }
}

// ------------------------------------------------------------
// Цена от запаса (этап 4, шаг 4.6)
// ------------------------------------------------------------
//
// Цена штуки у поселения — стоимость предмета на нужду в нём: чего
// мало против того, что деревня хочет держать, то дороже, чего много —
// дешевле. По ней торгует прилавок и платят друг другу соседи за
// караваны.
void testPricesFollowStock() {
    group("цена: от запаса склада — при нехватке дороже, при избытке дешевле (шаг 4.6)");
    using namespace caravancheck;

    world::blocks();
    items::items();
    npc::npcRegistry();
    char m[240];

    // ---- 1. Нужда: от двух стоимостей до половины, без скачков вверх ----
    {
        bool bounds = true, monotone = true;
        for (u32 w : { 1u, 3u, 10u, 64u, 500u }) {
            bounds = bounds && settlement::needPermille(0, w) == 2000 &&
                     settlement::needPermille(w, w) == 1000 &&
                     settlement::needPermille(2 * w, w) == 500 &&
                     settlement::needPermille(10 * w, w) == 500;
            for (u32 st = 0; st < 3 * w; ++st)
                monotone = monotone &&
                           settlement::needPermille(st + 1, w) <= settlement::needPermille(st, w);
        }
        check(bounds, "склад пуст — вдвое дороже, запас по нормам — стоимость, вдвое больше — вполовину");
        check(monotone, "чем больше запас, тем не дороже");
    }

    ecs::Registry reg;
    settlement::Settlement* market = testMarket(reg);
    check(market != nullptr, "деревня есть");
    if (!market) return;
    const u16 BREAD = items::ITEM_BREAD;

    // ---- 2. У деревни: хлеб и то, чего она по нормам не держит ----
    {
        const u32 want = settlement::wantedOf(*market, BREAD);
        const u32 value = items::items().value(BREAD);
        const u32 scarce = settlement::priceAt(*market, BREAD, 0);
        const u32 normal = settlement::priceAt(*market, BREAD, want);
        const u32 plenty = settlement::priceAt(*market, BREAD, 3 * want);
        std::snprintf(m, sizeof(m), "хлеб (стоимость %u, держат %u): склад пуст — %u, по нормам — %u, "
                      "втрое больше — %u", value, want, scarce, normal, plenty);
        check(want == market->reserveOf(BREAD) && scarce > normal && normal > plenty &&
              normal == value, m);
    }
    // Самое дорогое, чего деревня по нормам не держит: у него желаемое —
    // треть ёмкости, десяток штук, и цена шагает с каждой штукой.
    u16 RICH = 0;
    for (u16 id = 1; id < items::ITEM_COUNT; ++id)
        if (items::items().get(id).name && market->reserveOf(id) == 0 &&
            id != items::ITEM_GOLD_COIN &&
            (!RICH || items::items().value(id) > items::items().value(RICH))) RICH = id;
    check(RICH != 0 && items::items().value(RICH) >= 100 &&
          settlement::wantedOf(*market, RICH) == std::max(1u, market->capacityOf(RICH) / 3),
          "у предмета без норм желаемое — треть ёмкости склада");

    // ---- 3. Прилавок: купленное дорожает, проданное дешевеет ----
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
    auto* inv = pl.inventory();
    auto* wal = pl.wallet();
    check(inv && wal, "сумка и кошелёк есть");
    if (!inv || !wal) return;
    if (!reg.get<factions::Reputation>(pl.entity())) reg.add(pl.entity(), factions::Reputation{});
    auto* rep = reg.get<factions::Reputation>(pl.entity());
    const ecs::Entity trader = reg.create();
    {
        trade::TradeInventory tinv;
        tinv.home = market->id;
        for (u16 id : { BREAD, RICH }) {
            trade::TradeEntry en;
            en.itemId = id;
            en.basePrice = items::items().value(id);
            tinv.entries.push_back(en);
        }
        reg.add(trader, tinv);
    }
    // Предмета на складе ровно `n`.
    auto reset = [&](u32 n, u64 coins, u16 item = items::ITEM_BREAD) {
        market->take(item, market->stockOf(item));
        market->put(item, n);
        market->take(items::ITEM_GOLD_COIN, market->stockOf(items::ITEM_GOLD_COIN));
        market->put(items::ITEM_GOLD_COIN, (u32)coins);
        inv->clearAll();
        wal->gold = 100000;
    };
    {
        // От запаса чуть выше норм — вниз, сквозь нормы, и обратно.
        rep->values[(u8)factions::FactionId::Villagers] = 0;
        const u32 want = settlement::wantedOf(*market, BREAD);
        reset(want + 20, 100000);
        std::vector<u32> bought, sold;
        for (i32 k = 0; k < 40; ++k) {
            bought.push_back(trade::quoteBuy(reg, pl.entity(), trader, BREAD, 1).unitPrice);
            trade::buy(reg, pl.entity(), trader, BREAD, 1);
        }
        for (i32 k = 0; k < 40; ++k) {
            sold.push_back(trade::quoteSell(reg, pl.entity(), trader, BREAD, 1).unitPrice);
            trade::sell(reg, pl.entity(), trader, BREAD, 1);
        }
        bool up = bought.back() > bought.front(), down = sold.back() < sold.front();
        for (usize i = 1; i < bought.size(); ++i) up = up && bought[i] >= bought[i - 1];
        for (usize i = 1; i < sold.size(); ++i) down = down && sold[i] <= sold[i - 1];
        std::snprintf(m, sizeof(m), "купили 40 хлебов (держат %u): %u → %u за штуку; "
                      "продали обратно: %u → %u", want, bought.front(), bought.back(),
                      sold.front(), sold.back());
        check(up && down && market->stockOf(BREAD) == want + 20, m);
    }

    // ---- 4. Деньги и предметы сохраняются; купить, чтобы продать дороже, нельзя ----
    //
    // На любой ступени репутации: при лучшей множители покупки и продажи
    // сходятся (0.7 и 0.5 / 0.7), и без запрета круг «купил — продал»
    // приносил бы деньги.
    {
        bool kept = true, noProfit = true, bulk = true;
        for (u16 item : { BREAD, RICH })
        for (i32 points : { -5000, -700, -200, 0, 200, 700, 5000 }) {
            rep->values[(u8)factions::FactionId::Villagers] = points;
            const u32 want = settlement::wantedOf(*market, item);
            reset(item == BREAD ? 2 * want : want, 1000000, item);
            auto coins = [&] { return wal->gold + market->stockOf(items::ITEM_GOLD_COIN); };
            auto goods = [&] { return (u64)inv->countOf(item) + market->stockOf(item); };
            const u64 c0 = coins(), l0 = goods(), g0 = wal->gold;
            // Сделка в пять штук — та же, что пять сделок по одной.
            const u64 five = trade::quoteBuy(reg, pl.entity(), trader, item, 5).total;
            u64 single = 0;
            for (i32 k = 0; k < 5; ++k) {
                single += trade::quoteBuy(reg, pl.entity(), trader, item, 1).total;
                kept = kept && trade::buy(reg, pl.entity(), trader, item, 1) == trade::TradeResult::Ok &&
                       coins() == c0 && goods() == l0;
            }
            bulk = bulk && five == single && five > 0;
            for (i32 k = 0; k < 5; ++k)
                kept = kept && trade::sell(reg, pl.entity(), trader, item, 1) == trade::TradeResult::Ok &&
                       coins() == c0 && goods() == l0;
            // И вперемешку: купил штуку — тут же продал.
            for (i32 k = 0; k < 5; ++k) {
                trade::buy(reg, pl.entity(), trader, item, 1);
                trade::sell(reg, pl.entity(), trader, item, 1);
            }
            noProfit = noProfit && wal->gold <= g0;
        }
        check(kept, "каждая сделка: монеты игрока и деревни вместе, товар в сумке и на складе вместе — те же");
        check(noProfit, "купил и тут же продал — не в прибыли ни на какой ступени репутации");
        check(bulk, "сделка в пять штук стоит столько же, сколько пять по одной");
    }

    // ---- 5. Цена — функция склада: та же в другом сеансе ----
    {
        ecs::Registry other;
        settlement::Settlement* twin = testMarket(other);
        bool same = twin && twin->id == market->id;
        for (u16 id = 1; same && id < items::ITEM_COUNT; ++id) {
            if (!items::items().get(id).name) continue;
            for (u32 st : { 0u, 1u, 7u, 40u, 300u })
                same = same && settlement::priceAt(*market, id, st) == settlement::priceAt(*twin, id, st);
        }
        check(same, "то же поселение в другом сеансе — те же цены");
    }
    rep->values[(u8)factions::FactionId::Villagers] = 0;

    // ---- 6. Караваны: сосед платит монетами своего склада ----
    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    world::TerrainGenerator gen(SEED);
    struct R { i32 rx, rz; };
    std::vector<R> regions;
    for (i32 rz = -3; rz <= 3; ++rz)
        for (i32 rx = -3; rx <= 3; ++rx)
            if (regionOf(gen, rx, rz, SEED).size() >= 2) regions.push_back({ rx, rz });
    {
        bool balanced = true, noCoinCargo = true;
        u64 paidAll = 0;
        for (const R& r : regions) {
            auto v = regionOf(gen, r.rx, r.rz, SEED);
            // Ослабить одну деревню, чтобы было кому покупать.
            for (auto& res : v[0].residents)
                if (res.job == settlement::Profession::Farmer) res.alive = false;
            u64 paid = 0, earned = 0;
            for (i32 d = 1; d <= 120; ++d) {
                const auto reps = settlement::advance(ptrs(v), (f64)d * DAY + 1.0);
                for (const auto& rp : reps) { paid += rp.paid; earned += rp.earned; }
                for (const auto& s : v)
                    for (const auto& c : s.outgoing)
                        for (const auto& st : c.cargo)
                            noCoinCargo = noCoinCargo && st.itemId != items::ITEM_GOLD_COIN;
            }
            balanced = balanced && paid == earned;
            paidAll += paid;
        }
        std::snprintf(m, sizeof(m), "сто двадцать суток: за караваны заплачено %llu монет, "
                      "получено столько же", (unsigned long long)paidAll);
        check(balanced && paidAll > 0, m);
        check(noCoinCargo, "монеты — плата, караваном их не возят");
    }
    {
        // Голодная деревня без монет платит только тем, что заработала,
        // продав соседям своё, и хлеба получает меньше, чем с монетами.
        i32 cases = 0;
        u64 poorBread = 0, payingBread = 0;
        bool ownMoney = true;
        for (const R& r : regions) {
            const auto v = regionOf(gen, r.rx, r.rz, SEED);
            for (usize i = 0; i < v.size() && cases < 12; ++i) {
                if (v[i].links.empty()) continue;
                ++cases;
                for (bool coins : { false, true }) {
                    auto g = v;
                    for (auto& res : g[i].residents)
                        if (res.job == settlement::Profession::Farmer) res.alive = false;
                    g[i].take(BREAD, g[i].stockOf(BREAD));
                    if (!coins) g[i].take(items::ITEM_GOLD_COIN, g[i].stockOf(items::ITEM_GOLD_COIN));
                    u64 got = 0, paid = 0, earned = 0;
                    for (i32 d = 1; d <= 20; ++d) {
                        const auto reps = settlement::advance(ptrs(g), (f64)d * DAY + 1.0);
                        if (const settlement::Flow* f = reps[i].flow(BREAD)) got += f->received;
                        paid += reps[i].paid;
                        earned += reps[i].earned;
                        if (!coins)
                            ownMoney = ownMoney && paid <= earned &&
                                       g[i].stockOf(items::ITEM_GOLD_COIN) == earned - paid;
                    }
                    (coins ? payingBread : poorBread) += got;
                }
            }
        }
        std::snprintf(m, sizeof(m), "голодных деревень %d: хлеба от соседей без монет — %llu, "
                      "с монетами — %llu", cases, (unsigned long long)poorBread,
                      (unsigned long long)payingBread);
        check(cases > 0 && payingBread > poorBread, m);
        check(ownMoney, "без монет платят только заработанным: монеты = получено − заплачено");
    }
}

// ------------------------------------------------------------
// Переселение (этап 4, шаг 4.7)
// ------------------------------------------------------------
//
// Голод уводит жителя к соседу своего региона, у которого еды хватит и
// ему; опустевшее место — к соседу, у которого оно есть. Житель в пути
// лежит у поселения, откуда ушёл, с прежним ключом; придя, встаёт в
// жители соседа. Уход и приход — события с причинами.
namespace migrationcheck {

/// Где кто из региона: ключ — сколько раз встречается среди жителей
/// и путников (у каждого ровно один раз).
std::map<u64, u32> people(const std::vector<settlement::Settlement>& v) {
    std::map<u64, u32> out;
    for (const auto& s : v) {
        for (const auto& r : s.residents) ++out[r.key];
        for (const auto& m : s.leaving) ++out[m.who.key];
    }
    return out;
}

/// Живы ли люди поселения `who` (по ключам базы) где бы то ни было:
/// дома, у соседей или в пути.
u32 survivors(const std::vector<settlement::Settlement>& v, const std::vector<u64>& who) {
    u32 n = 0;
    for (const auto& s : v) {
        for (const auto& r : s.residents)
            n += (r.alive && std::find(who.begin(), who.end(), r.key) != who.end()) ? 1u : 0u;
        for (const auto& m : s.leaving)
            n += std::find(who.begin(), who.end(), m.who.key) != who.end() ? 1u : 0u;
    }
    return n;
}

bool sameFolk(const settlement::Settlement& a, const settlement::Settlement& b) {
    if (a.residents.size() != b.residents.size() || a.leaving.size() != b.leaving.size() ||
        a.departed != b.departed) return false;
    for (usize i = 0; i < a.residents.size(); ++i)
        if (a.residents[i].key != b.residents[i].key || a.residents[i].alive != b.residents[i].alive ||
            a.residents[i].newcomer != b.residents[i].newcomer || a.residents[i].job != b.residents[i].job)
            return false;
    for (usize i = 0; i < a.leaving.size(); ++i)
        if (a.leaving[i].who.key != b.leaving[i].who.key || a.leaving[i].to != b.leaving[i].to ||
            a.leaving[i].arrives != b.leaving[i].arrives || a.leaving[i].why != b.leaving[i].why)
            return false;
    return true;
}

/// Голод без хлеба, денег и земледельцев — в поселении i.
void starve(settlement::Settlement& s) {
    for (auto& r : s.residents)
        if (r.job == settlement::Profession::Farmer || r.job == settlement::Profession::Hunter)
            r.alive = false;
    for (u16 id = 1; id < items::ITEM_COUNT; ++id)
        if (items::items().isFood(id) || id == items::ITEM_GOLD_COIN) s.take(id, s.stockOf(id));
}

} // namespace migrationcheck

void testMigration() {
    group("переселение: голод и безработица уводят жителя к соседу по дороге региона (шаг 4.7)");
    using namespace caravancheck;
    using namespace migrationcheck;

    world::blocks();
    items::items();
    npc::npcRegistry();
    char m[240];

    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    world::TerrainGenerator gen(SEED);
    struct R { i32 rx, rz; };
    std::vector<R> regions;
    for (i32 rz = -3; rz <= 3; ++rz)
        for (i32 rx = -3; rx <= 3; ++rx)
            if (regionOf(gen, rx, rz, SEED).size() >= 2) regions.push_back({ rx, rz });
    check(regions.size() >= 10, "регионов с двумя деревнями и больше хватает");

    // ---- 1. Голод уводит к соседям, и людей не прибавляется и не убывает ----
    {
        i32 cases = 0, moved = 0, saved = 0, worse = 0;
        bool once = true, flow = true, causes = true, arrivedAlive = true;
        // В голод добытчик еды уходит, только когда других не осталось:
        // уйди он первым, дома еды станет меньше, а не ртов (migrateDay).
        // Кормилец — чистый прирост еды (settlement::feeds): трактирщик
        // жарит сырое — еды не прибавляется, кормильцем он не считается.
        auto feeder = [](settlement::Profession p) { return settlement::feeds(p) > 0; };
        check(settlement::feeds(settlement::Profession::Innkeeper) == 0 &&
              settlement::feeds(settlement::Profession::Farmer) > 0 &&
              settlement::feeds(settlement::Profession::Hunter) > 0,
              "кормильцы — земледелец и охотник; трактирщик еды не прибавляет");
        i32 feedersLeft = 0, feedersFirst = 0, othersLeft = 0;
        for (const R& r : regions) {
            const auto base = regionOf(gen, r.rx, r.rz, SEED);
            for (usize i = 0; i < base.size() && cases < 12; ++i) {
                if (base[i].links.empty()) continue;
                ++cases;
                auto v = base;
                withoutThreats(v);   // переселение от голода — без угроз суток
                starve(v[i]);
                std::vector<u64> own;
                for (const auto& res : v[i].residents) own.push_back(res.key);
                settlement::Settlement alone = v[i];
                const auto before = people(v);
                u64 out = 0, in = 0;
                for (i32 d = 1; d <= 40; ++d) {
                    const usize journalWas = v[i].journal.size();
                    const auto reps = settlement::advance(ptrs(v), (f64)d * DAY + 1.0);
                    for (const auto& rp : reps) { out += rp.emigrated; in += rp.immigrated; }
                    const auto now = people(v);
                    once = once && now == before;   // те же ключи, по одному разу
                    // Кто ушёл из голодной за эти сутки и кто остался дома.
                    // Очередь (migrateDay; решение автора 15 октября 2026):
                    // пришлые, потом свои без добычи, потом добытчики; уход
                    // вне очереди — когда дома остался кто-то из очереди
                    // раньше ушедшего (проверяющий #184: пришлый добытчик,
                    // ушедший раньше своих без добычи, ушёл верно).
                    auto turnOf = [&](const settlement::Resident& res) {
                        return res.newcomer ? 0 : feeder(res.job) ? 2 : 1;
                    };
                    int firstHome = 3;
                    for (const auto& res : v[i].residents)
                        if (res.alive && res.job != settlement::Profession::Elder)
                            firstHome = std::min(firstHome, turnOf(res));
                    for (usize k = journalWas; k < v[i].journal.size(); ++k) {
                        const auto& e = v[i].journal[k];
                        if (e.type != settlement::EventType::Left) continue;
                        for (const auto& mg : v[i].leaving) {
                            if (mg.who.key != e.target) continue;
                            const int t = turnOf(mg.who);
                            if (t == 1) ++othersLeft;
                            if (t == 2) ++feedersLeft;
                            if (firstHome < t) ++feedersFirst;
                        }
                    }
                }
                settlement::advance(alone, 40.0 * DAY + 1.0);
                u64 transit = 0;
                for (const auto& s : v) transit += s.leaving.size();
                flow = flow && out == in + transit;
                if (out > 0) ++moved;
                const u32 a = survivors(v, own), b = alone.alive();
                if (a > b) ++saved;
                if (a < b) ++worse;

                // Причины: уход — из-за голода этого же поселения или гибели
                // носителя роли у соседа (SETL-004), приход — из-за ухода
                // того же жителя.
                std::map<settlement::EventId, settlement::Event> byId;
                for (const auto& s : v) for (const auto& e : s.journal) byId[e.id] = e;
                for (const auto& s : v)
                    for (const auto& e : s.journal) {
                        if (e.type == settlement::EventType::Left) {
                            // Или голод своего поселения, или гибель носителя
                            // роли у соседа: туда идут принять дело
                            // (наследование, SETL-004).
                            const auto it = byId.find(e.cause);
                            const bool hunger = it != byId.end() &&
                                                it->second.type == settlement::EventType::HungerBegan &&
                                                it->second.where == e.where;
                            bool heir = it != byId.end() &&
                                        (it->second.type == settlement::EventType::Starved ||
                                         it->second.type == settlement::EventType::ResidentKilled) &&
                                        it->second.where != e.where;
                            // Погибший — носитель роли с наследником, и
                            // ушедший идёт именно к нему: пришёл туда или
                            // ещё в пути туда.
                            if (heir) {
                                const settlement::Settlement* there = nullptr;
                                for (const auto& o : v) if (o.id == it->second.where) there = &o;
                                const settlement::Resident* gone =
                                    there ? there->resident(it->second.target) : nullptr;
                                using P = settlement::Profession;
                                heir = gone && !gone->alive &&
                                       (gone->job == P::Elder || gone->job == P::Trader ||
                                        gone->job == P::Smith || gone->job == P::Healer);
                                bool goes = false;
                                for (const auto& o : v) {
                                    for (const auto& m2 : o.leaving)
                                        goes = goes || (m2.who.key == e.target && m2.to == it->second.where);
                                    if (o.id == it->second.where)
                                        for (const auto& later : o.journal)
                                            goes = goes || (later.type == settlement::EventType::Arrived &&
                                                            later.target == e.target);
                                }
                                heir = heir && goes;
                            }
                            causes = causes && (hunger || heir);
                        }
                        if (e.type == settlement::EventType::Arrived) {
                            const auto it = byId.find(e.cause);
                            causes = causes && it != byId.end() &&
                                     it->second.type == settlement::EventType::Left &&
                                     it->second.target == e.target && it->second.where != e.where;
                            // Пришедший — в жителях пришлым; нет его там —
                            // значит, позже ушёл и отсюда (голод дошёл и сюда).
                            const settlement::Resident* who = s.resident(e.target);
                            bool movedOn = false;
                            for (const auto& later : s.journal)
                                movedOn = movedOn || (later.type == settlement::EventType::Left &&
                                                      later.target == e.target && later.day >= e.day);
                            // Свой, вернувшийся принять дело погибшего, —
                            // не пришлый, а наследник (SETL-004).
                            arrivedAlive = arrivedAlive && (who ? (who->newcomer || who->heir) : movedOn);
                        }
                    }
            }
        }
        std::snprintf(m, sizeof(m), "голодных деревень %d: уходили из %d, людей спасли в %d, "
                      "хуже, чем одной, — %d", cases, moved, saved, worse);
        check(cases > 0 && moved > 0 && saved > 0 && worse == 0, m);
        check(once, "каждый житель — ровно в одном месте: дома, у соседа или в пути");
        check(flow, "ушло = пришло + в пути");
        check(causes, "уход — из-за голода своего поселения или на смену погибшему у соседа, приход — из-за ухода того же жителя");
        check(arrivedAlive, "пришедший — в жителях соседа, пришлым или наследником, или ушёл оттуда дальше своим уходом");
        std::snprintf(m, sizeof(m), "в голод ушло не добывающих еду %d, добытчиков %d; вне очереди "
                      "(пришлые, свои без добычи, добытчики) — %d", othersLeft, feedersLeft, feedersFirst);
        check(othersLeft > 0 && feedersFirst == 0, m);
    }

    // ---- 1б. Голод: пришлый — первым (решение автора 15 октября 2026) ----
    //
    // Деревня в голоде с одним пришлым: без своей еды от голода умирает
    // он, а не свой; со своей едой — к соседу уходит первым тоже он
    // (проверяющий #184, №3: правило ловилось только косвенно).
    {
        auto withGuest = [&](std::vector<settlement::Settlement>& v, usize i, u32 ownBread) -> u64 {
            starve(v[i]);
            const settlement::Resident* model = nullptr;
            for (const auto& res : v[i].residents)
                if (res.alive && res.job != settlement::Profession::Elder && settlement::feeds(res.job) == 0) {
                    model = &res;
                    break;
                }
            if (!model) return 0;
            settlement::Resident guest = *model;
            guest.key      = model->key ^ 0x6E57000000000000ull;
            guest.newcomer = true;
            guest.house    = settlement::NO_HOUSE;
            guest.own.clear();
            if (ownBread) guest.own.push_back({ items::ITEM_BREAD, ownBread });
            v[i].residents.push_back(guest);
            return guest.key;
        };
        auto firstOf = [](const settlement::Settlement& s, settlement::EventType t) -> u64 {
            for (const auto& e : s.journal) if (e.type == t) return e.target;
            return 0;
        };
        i32 deaths = 0, deathsGuest = 0, departures = 0, departuresGuest = 0;
        for (const R& r : regions) {
            const auto base = regionOf(gen, r.rx, r.rz, SEED);
            for (usize i = 0; i < base.size() && (deaths < 3 || departures < 3); ++i) {
                if (base[i].links.empty()) continue;
                // Смерть — в одиночку, без соседей: уйти некуда.
                if (deaths < 3) {
                    auto v = base;
                    const u64 guest = withGuest(v, i, 0);
                    settlement::Settlement alone = v[i];
                    for (i32 d = 1; d <= 40 && guest && !firstOf(alone, settlement::EventType::Starved); ++d)
                        settlement::advance(alone, (f64)d * DAY + 1.0);
                    if (const u64 dead = firstOf(alone, settlement::EventType::Starved)) {
                        ++deaths;
                        deathsGuest += dead == guest;
                    }
                }
                // Уход — со своей едой у пришлого: голод его не убьёт.
                if (departures < 3) {
                    auto v = base;
                    const u64 guest = withGuest(v, i, 60);
                    for (i32 d = 1; d <= 40 && guest && !firstOf(v[i], settlement::EventType::Left); ++d)
                        settlement::advance(ptrs(v), (f64)d * DAY + 1.0);
                    if (const u64 left = firstOf(v[i], settlement::EventType::Left)) {
                        ++departures;
                        departuresGuest += left == guest;
                    }
                }
            }
        }
        std::snprintf(m, sizeof(m), "голод с пришлым: первым умер пришлый в %d из %d, первым ушёл — в %d из %d",
                      deathsGuest, deaths, departuresGuest, departures);
        check(deaths > 0 && departures > 0 && deathsGuest == deaths && departuresGuest == departures, m);
    }

    // ---- 2. Без работы — к соседу, у которого место есть ----
    {
        bool found = false, left = false, why = false, works = false;
        for (const R& r : regions) {
            if (found) break;
            const auto base = regionOf(gen, r.rx, r.rz, SEED);
            for (usize i = 0; i < base.size() && !found; ++i) {
                const settlement::Site* mine = base[i].siteOf(settlement::SiteKind::Mine);
                if (!mine || base[i].count(settlement::Profession::Miner) == 0) continue;
                // Сосед по дороге с рудником.
                bool neighbour = false;
                for (const auto& l : base[i].links)
                    for (const auto& o : base)
                        if (o.id == l.to && o.siteOf(settlement::SiteKind::Mine) &&
                            o.siteOf(settlement::SiteKind::Mine)->amount > 0) neighbour = true;
                if (!neighbour) continue;
                found = true;
                auto v = base;
                v[i].siteOf(settlement::SiteKind::Mine)->amount = 1;   // опустеет завтра
                const u32 miners = v[i].count(settlement::Profession::Miner);
                for (i32 d = 1; d <= 30; ++d) settlement::advance(ptrs(v), (f64)d * DAY + 1.0);
                const auto& s = v[i];
                settlement::EventId exhausted = 0;
                for (const auto& e : s.journal)
                    if (e.type == settlement::EventType::SiteExhausted) exhausted = e.id;
                u32 gone = 0;
                bool causeOk = exhausted != 0;
                for (const auto& e : s.journal)
                    if (e.type == settlement::EventType::Left) {
                        ++gone;
                        causeOk = causeOk && e.cause == exhausted;
                    }
                left = gone == miners && s.count(settlement::Profession::Miner) == 0;
                why = causeOk;
                // Рудокоп у соседа работает: его рудник отдаёт руду.
                for (const auto& o : v)
                    for (const auto& res : o.residents)
                        works = works || (res.newcomer && res.job == settlement::Profession::Miner);
                std::snprintf(m, sizeof(m), "рудник опустел: ушли рудокопов %u из %u", gone, miners);
                check(left, m);
            }
        }
        check(found, "деревня с рудником и соседом с рудником нашлась");
        check(why, "причина ухода — опустевший рудник");
        check(works, "рудокоп пришёл к соседу с рудником");
    }

    // ---- 3. Догон: одним вызовом = по суткам = по третям; цикл находится ----
    {
        bool same = true, cycle = true;
        u64 worst = 0;
        for (usize k = 0; k < regions.size() && k < 6; ++k) {
            const R& r = regions[k];
            auto a = regionOf(gen, r.rx, r.rz, SEED);
            usize i = 0;
            while (i < a.size() && a[i].links.empty()) ++i;
            if (i == a.size()) continue;
            starve(a[i]);
            auto b = a, c = a, d = a;
            settlement::advance(ptrs(a), 120.0 * DAY + 2.0);
            for (i32 t = 1; t <= 120; ++t) settlement::advance(ptrs(b), (f64)t * DAY + 2.0);
            for (i32 t = 1; t <= 360; ++t) settlement::advance(ptrs(c), (f64)t * DAY / 3.0 + 2.0);
            for (usize j = 0; j < a.size(); ++j)
                same = same && sameSettlement(a[j], b[j]) && sameSettlement(a[j], c[j]) &&
                       sameFolk(a[j], b[j]) && sameFolk(a[j], c[j]);
            // Цикл — у региона со спокойными дорогами: пока логово
            // рядом не вычищено, караваны пропадают событиями суток, и
            // такие сутки проживаются по одним (SIM-004).
            calmRoads(d);
            const auto reps = settlement::advance(ptrs(d), 100000.0 * DAY + 2.0);
            for (const auto& rp : reps) {
                cycle = cycle && !rp.truncated;
                worst = std::max(worst, rp.livedDays);
            }
        }
        check(same, "сто двадцать суток с переселением — одним вызовом, по суткам и по третям — одно и то же");

        // Долгий путь в регионе, который уже пришёл в цикл: тихие сутки
        // повторяются, а путник идёт, — повтор обязан видеть его, иначе
        // догон одним вызовом умножил бы цикл мимо его прихода.
        bool steady = false, arrivesOnTime = true;
        for (usize k = 0; k < regions.size() && !steady; ++k) {
            const R& r = regions[k];
            auto v = regionOf(gen, r.rx, r.rz, SEED);
            if (v[0].links.empty()) continue;
            calmRoads(v);   // путник дойдёт: угроза дороге — testRoadThreatByDayKey
            settlement::advance(ptrs(v), 2000.0 * DAY + 2.0);
            usize w = v[0].residents.size();
            for (usize q = 0; q < v[0].residents.size(); ++q)
                if (v[0].residents[q].alive && v[0].residents[q].job != settlement::Profession::Elder) w = q;
            if (w == v[0].residents.size()) continue;
            steady = true;
            settlement::Migrant mg;
            mg.who = v[0].residents[w];
            mg.to = v[0].links.front().to;
            mg.arrives = 2010;
            v[0].residents.erase(v[0].residents.begin() + (std::ptrdiff_t)w);
            v[0].departed.insert(std::lower_bound(v[0].departed.begin(), v[0].departed.end(), mg.who.key),
                                 mg.who.key);
            v[0].leaving.push_back(mg);
            auto a = v, b = v;
            settlement::advance(ptrs(a), 2030.0 * DAY + 2.0);
            for (i32 t = 2001; t <= 2030; ++t) settlement::advance(ptrs(b), (f64)t * DAY + 2.0);
            for (usize j = 0; j < a.size(); ++j) {
                same = same && sameSettlement(a[j], b[j]) && sameFolk(a[j], b[j]);
                for (const auto& e : a[j].journal)
                    if (e.type == settlement::EventType::Arrived && e.target == mg.who.key)
                        arrivesOnTime = arrivesOnTime && e.day == 2010;
            }
            bool arrived = false;
            for (const auto& x : a) arrived = arrived || x.resident(mg.who.key) != nullptr;
            arrivesOnTime = arrivesOnTime && arrived;
        }
        check(steady && same && arrivesOnTime,
              "путник в установившемся регионе приходит в свои сутки — и одним вызовом догона тоже");
        std::snprintf(m, sizeof(m), "сто тысяч суток с переселением — прожито по одним не больше %llu",
                      (unsigned long long)worst);
        check(cycle && worst < 3000, m);
    }

    // ---- 4. Путник в пути переживает сохранение; убитый в пути не дойдёт ----
    {
        bool tested = false, same = true, killed = false, dropped = false;
        for (const R& r : regions) {
            const auto v = regionOf(gen, r.rx, r.rz, SEED);
            usize i = 0;
            while (i < v.size() && v[i].links.empty()) ++i;
            if (i == v.size()) continue;
            settlement::Settlements store;
            store.setTime(1.0 * DAY + 5.0);
            settlement::Settlement* s =
                store.at(gen, settlement::settlementX(v[i].id), settlement::settlementZ(v[i].id), SEED);
            if (!s) continue;
            // Вмешательство: убиты земледельцы и охотники, вынесена еда.
            std::vector<u64> feeders;
            for (const auto& res : s->residents)
                if (res.alive && (res.job == settlement::Profession::Farmer ||
                                  res.job == settlement::Profession::Hunter)) feeders.push_back(res.key);
            for (u64 k : feeders) store.markDead(s->id, k, 7);
            for (u16 id = 1; id < items::ITEM_COUNT; ++id)
                if (items::items().isFood(id) || id == items::ITEM_GOLD_COIN) s->take(id, s->stockOf(id));
            f64 t = 1.0 * DAY + 5.0;
            for (i32 d = 2; d <= 40 && s->leaving.empty(); ++d) {
                t = (f64)d * DAY + 5.0;
                store.setTime(t);
                store.at(gen, s->sx, s->sz, SEED);
            }
            if (s->leaving.empty()) continue;
            save::ByteWriter w;
            store.write(w);
            settlement::Settlements loaded;
            save::ByteReader rd(w.data());
            same = loaded.read(rd);
            for (auto* st : { &store, &loaded }) {
                st->setTime(t + 20.0 * DAY);
                st->at(gen, s->sx, s->sz, SEED);
            }
            for (const auto& mm : v) {
                const auto* a = store.find(mm.id);
                const auto* b = loaded.find(mm.id);
                same = same && a && b && sameSettlement(*a, *b) && sameFolk(*a, *b);
            }
            // Убитый в пути: в записи его больше нет, событие — у того
            // поселения, откуда шёл, и до соседа он не дойдёт.
            settlement::Settlements again;
            save::ByteReader rd2(w.data());
            again.read(rd2);
            again.setTime(t);
            settlement::Settlement* s2 = again.at(gen, s->sx, s->sz, SEED);
            if (s2 && !s2->leaving.empty()) {
                const u64 key = s2->leaving.front().who.key;
                const settlement::SettlementId to = s2->leaving.front().to;
                // Что уносил к соседу — на землю, как у жителя (SIM-004):
                // в записи запаса больше нет, и пропасть ему некуда.
                std::vector<settlement::Stock>& own = s2->leaving.front().who.own;
                if (own.empty()) own.push_back({ items::ITEM_GOLD_COIN, 7 });
                const std::vector<settlement::Stock> had = own;
                const std::vector<settlement::Stock> fell = again.dropCarried(s2->id, key);
                bool sameOwn = fell.size() == had.size();
                for (usize k = 0; sameOwn && k < had.size(); ++k)
                    sameOwn = fell[k].itemId == had[k].itemId && fell[k].count == had[k].count;
                dropped = sameOwn && s2->leaving.front().who.own.empty();
                const bool first = again.markDead(s2->id, key, 9);
                const bool second = again.markDead(s2->id, key, 9);
                again.setTime(t + 20.0 * DAY);
                again.at(gen, s->sx, s->sz, SEED);
                const settlement::Settlement* dst = again.find(to);
                killed = first && !second && !again.migrantOnRoad(s2->id, key) &&
                         dst && !dst->resident(key);
            }
            tested = true;
            break;
        }
        check(tested && same, "путник в пути — в сохранении: после загрузки регион живёт тем же");
        check(killed, "убитый в пути не дойдёт, и второй раз его не убить");
        check(dropped, "убитый в пути роняет личный запас; у записи его больше нет");
    }

    // ---- 5. Уход и приход — ход жизни поселений: извне не применяются ----
    {
        const auto v = regionOf(gen, regions.front().rx, regions.front().rz, SEED);
        settlement::Settlements store;
        store.setTime(2.0 * DAY + 5.0);
        settlement::Settlement* s =
            store.at(gen, settlement::settlementX(v[0].id), settlement::settlementZ(v[0].id), SEED);
        bool refused = s != nullptr;
        if (s) {
            const u64 key = s->residents.back().key;
            const usize people = s->residents.size();
            for (const auto type : { settlement::EventType::Left, settlement::EventType::Arrived }) {
                settlement::Event e;
                e.type = type;
                e.day = 2;
                e.where = s->id;
                e.target = key;
                e.id = settlement::eventId(SEED, s->id, type, 2, key);
                refused = refused && !store.apply(e);
            }
            refused = refused && s->residents.size() == people && s->leaving.empty() && !s->touched;
        }
        check(refused, "уход и приход извне не применяются: это ход жизни поселений");
    }
}

// ------------------------------------------------------------
// Работы жителей у всех на глазах (этап 3, шаг 3.8)
// ------------------------------------------------------------
//
// Работник рядом с участником днём идёт на своё место, работает,
// возвращается и сдаёт на склад сделанное за сутки — теми же нормами,
// что догон, а полночь его второй раз не считает.
void testSettlementWork() {
    group("поселение: работа у всех на глазах — те же нормы, без двойного счёта");

    world::blocks();
    items::items();
    npc::npcRegistry();

    using settlement::Profession;
    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    world::TerrainGenerator gen(SEED);

    settlement::Settlements store;
    store.setTime(3.0 * DAY + 0.45 * DAY);     // полдень четвёртых суток
    settlement::Settlement* s = nullptr;
    for (i32 sz = -8; sz <= 8 && !s; ++sz)
        for (i32 sx = -8; sx <= 8 && !s; ++sx)
            if (settlement::Settlement* t = store.at(gen, sx, sz, SEED);
                t && t->count(Profession::Farmer) >= 2 && t->count(Profession::Guard) > 0) s = t;
    check(s != nullptr, "деревня с земледельцами нашлась");
    if (!s) return;

    const u16 BREAD = items::ITEM_BREAD, MEAT = items::ITEM_MEAT_RAW;
    // Еды — вдоволь мясом: хлеб не едят, и видно, сколько его испекли.
    s->take(BREAD, s->stockOf(BREAD));
    s->put(BREAD, 10);
    s->take(items::ITEM_APPLE, s->stockOf(items::ITEM_APPLE));
    s->put(MEAT, 500);

    const settlement::Resident* farmer = nullptr;
    const settlement::Resident* guard = nullptr;
    for (const auto& r : s->residents) {
        if (!farmer && r.job == Profession::Farmer) farmer = &r;
        if (!guard && r.job == Profession::Guard) guard = &r;
    }
    const u32 farmers = s->count(Profession::Farmer);

    glm::vec3 spot{ 0.f };
    check(store.workOrder(s->id, farmer->key, spot) &&
              glm::length(spot - s->siteOf(settlement::SiteKind::Field)->at) < 0.01f,
          "днём земледельцу приказ — на поле своей деревни");
    check(!store.workOrder(s->id, guard->key, spot) && !store.pickUp(s->id, guard->key),
          "страже работы на складе нет");
    {
        settlement::Settlements night;
        night.setTime(3.0 * DAY + 0.9 * DAY);
        settlement::Settlement* n = night.at(gen, s->sx, s->sz, SEED);
        glm::vec3 x;
        check(n && !night.workOrder(n->id, farmer->key, x), "ночью на работу не ходят");
    }

    const settlement::Settlement twin = *s;          // та же деревня без видимой работы
    check(store.pickUp(s->id, farmer->key) && s->stockOf(BREAD) == 10 &&
              farmer->carrying.size() == 2 && farmer->carrying[0].count + farmer->carrying[1].count == 8,
          "на поле испёк — хлеб и яблоки в руках, по нормам профессии, склад ещё прежний");
    check(store.deliver(s->id, farmer->key) && s->stockOf(BREAD) == 10 && s->heldOf(BREAD) == 16 &&
              farmer->carrying.empty() && farmer->brought.size() == 2,
          "вернувшись, сдал: на складе хлеб будет завтра, место под него занято (SIM-003, б)");
    check(!store.pickUp(s->id, farmer->key) && !store.deliver(s->id, farmer->key) &&
              !store.workOrder(s->id, farmer->key, spot),
          "второй раз за сутки не работает, не сдаёт и не идёт");

    // Сохранение помнит, кто уже отработал: тронутая деревня пишется
    // целиком, и полночь после загрузки его не посчитает.
    store.markDead(s->id, guard->key);
    save::ByteWriter w;
    store.write(w);
    settlement::Settlements loaded;
    save::ByteReader rd(w.data());
    loaded.setTime(store.time());
    settlement::Settlement* l = loaded.read(rd) ? loaded.at(gen, s->sx, s->sz, SEED) : nullptr;
    check(l && !loaded.pickUp(l->id, farmer->key), "после загрузки второй раз не работает");

    // Полночь: сданное днём ложится на склад после еды и входит в итог
    // суток — за сутки выходит одно и то же.
    settlement::Settlement copy = twin;
    const settlement::Report a = settlement::advance(*s, 4.0 * DAY + 1.0);
    const settlement::Report b = settlement::advance(copy, 4.0 * DAY + 1.0);
    const settlement::Report c = l ? settlement::advance(*l, 4.0 * DAY + 1.0) : settlement::Report{};
    const u64 pa = a.flow(BREAD) ? a.flow(BREAD)->produced : 0;
    const u64 pb = b.flow(BREAD) ? b.flow(BREAD)->produced : 0;
    const u64 pc = c.flow(BREAD) ? c.flow(BREAD)->produced : 0;
    char m[160];
    std::snprintf(m, sizeof(m), "земледельцев %u: полночь испекла %llu, без видимой работы — %llu",
                  farmers, (unsigned long long)pa, (unsigned long long)pb);
    check(true, m);
    check(pb == (u64)farmers * 6 && pa == pb, "сданное днём полночь второй раз не печёт, а в итог суток берёт");
    check(farmer->brought.empty(), "сданное днём к утру выложено");
    check(pc == pa, "и после загрузки — тоже");
    check(s->stockOf(BREAD) == copy.stockOf(BREAD),
          "к утру склад тот же, что у деревни, где работу не видели");
    check(store.workOrder(s->id, farmer->key, spot) == false,
          "в полночь работы нет, а новые сутки начнутся с новым приказом");
}

// ------------------------------------------------------------
// Товар с производителем (SETL-003; решение автора 31 октября 2026).
//
// 11 из 29 товаров прилавков не делал никто: купленный меч, лук,
// зелье маны в деревне больше не появлялись. Теперь у профессий
// запасные работы (ProfessionDef::also): каждый товар прилавка кто-то
// делает или жители собирают, а готовое делается к нужде — до нормы,
// не до ёмкости, и место под скупку у игрока остаётся. Готовое сверх
// нормы жители тратят в деле (ProfessionDef::uses; уточнение автора
// того же дня): проданное игроком сверх ёмкости скупку не закрывает.
// ------------------------------------------------------------
void testEveryWareHasAMaker() {
    group("поселение: каждый товар прилавка кто-то делает, готовое сверх нормы тратят (SETL-003)");

    world::blocks();
    items::items();
    npc::npcRegistry();

    using settlement::Profession;
    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    world::TerrainGenerator gen(SEED);

    // ---- 1. Данные: у товара есть производитель ----
    std::unordered_set<u16> made;
    for (u32 p = 0; p < (u32)Profession::Count; ++p) {
        const settlement::ProfessionDef& d = settlement::professions().get((Profession)p);
        for (const settlement::Stock& o : d.outputs) made.insert(o.itemId);
        for (const settlement::ProfessionDef::Work& w : d.also)
            for (const settlement::Stock& o : w.outputs) made.insert(o.itemId);
    }
    for (u32 k = 0; k < (u32)world::FloraKind::Count; ++k)
        for (u32 v = 0; v < 256; ++v) {
            u16 item = items::ITEM_NONE;
            u32 count = 0;
            if (settlement::gatherYield((world::FloraKind)k, (u8)v, item, count)) made.insert(item);
        }
    std::string orphans;
    u32 wares = 0;
    for (u32 p = 0; p < (u32)Profession::Count; ++p) {
        const settlement::ProfessionDef& d = settlement::professions().get((Profession)p);
        std::vector<u16> sold = d.deals;
        for (const settlement::ProfessionDef::Ware& w : d.wares) sold.push_back(w.itemId);
        for (const u16 id : sold) {
            ++wares;
            if (made.count(id)) continue;
            orphans += " ";
            orphans += items::itemKey(id);
        }
    }
    char m[256];
    std::snprintf(m, sizeof(m), "у каждого товара прилавков (%u) есть производитель или сборщик —%s",
                  wares, orphans.empty() ? " без исключений" : orphans.c_str());
    check(wares > 20 && orphans.empty(), m);

    // ---- 2. Кузнец куёт меч, пока мечей меньше нормы ----
    settlement::Settlement s;
    bool found = false;
    for (i32 sz = -10; sz <= 10 && !found; ++sz)
        for (i32 sx = -10; sx <= 10 && !found; ++sx)
            if (world::villageAt(sx, sz, SEED, &gen).exists) {
                s = settlement::Settlement{};
                settlement::baseline(gen, sx, sz, SEED, s);
                found = s.count(Profession::Smith) == 1;
            }
    check(found, "нашлась деревня с одним кузнецом");
    if (!found) return;
    const u16 ORE = items::itemByKey("iron_ore"), INGOT = items::itemByKey("iron_ingot");
    const u16 SWORD = items::itemByKey("iron_sword"), PICK = items::itemByKey("iron_pickaxe");
    const u16 WOOD = items::itemByKey("wood");
    for (auto& r : s.residents) r.own.clear();
    killAll(s, Profession::Miner);
    setStock(s, ORE, 0);
    setStock(s, WOOD, 20);
    setStock(s, INGOT, 6);
    setStock(s, SWORD, 0);
    setStock(s, PICK, 0);
    settlement::Settlement a = s;
    settlement::advance(a, DAY + 1.0);
    check(a.stockOf(SWORD) + a.stockOf(PICK) == 1 && a.stockOf(INGOT) == 3,
          "мечей и кирок нет, руды нет, слитки есть — кузнец выковал одно из слитков: три ушли");

    // У нормы и без излишка слитков — не куёт: готовое делается к нужде
    // или из излишка сырья, а не до ёмкости.
    settlement::Settlement b = s;
    setStock(b, SWORD, settlement::wantedOf(b, SWORD));
    setStock(b, PICK, settlement::wantedOf(b, PICK));
    const u32 ingotNorm = settlement::wantedOf(b, INGOT);
    setStock(b, INGOT, ingotNorm);
    settlement::advance(b, DAY + 1.0);
    check(b.stockOf(SWORD) == settlement::wantedOf(b, SWORD) && b.stockOf(INGOT) == ingotNorm,
          "мечей и кирок по норме, слитков по норме — слитки целы, место под скупку у игрока осталось");
    check(settlement::wantedOf(b, SWORD) < b.capacityOf(SWORD), "норма мечей ниже ёмкости склада");
    // Слитков вдвое больше нормы — излишек сырья в дело (решение автора
    // 31 октября 2026): куёт и сверх нормы мечей.
    // Излишек — по всему несъедобному сырью работы: и слиткам, и дереву.
    // Выкованное сверх нормы стража и рудокопы тут же снашивают (uses),
    // поэтому видно по слиткам: ушли три — на меч или кирку.
    settlement::Settlement c = b;
    setStock(c, INGOT, 2 * ingotNorm + 3);
    setStock(c, WOOD, 2 * settlement::wantedOf(c, WOOD) + 10);
    settlement::advance(c, 2.0 * DAY + 1.0);
    check(c.stockOf(INGOT) == 2 * ingotNorm,
          "слитков и дерева с излишком — кузнец пускает слитки в дело и сверх нормы готового");
    settlement::Settlement e = b;
    setStock(e, INGOT, 2 * ingotNorm + 3);
    setStock(e, WOOD, settlement::wantedOf(e, WOOD));
    settlement::advance(e, 2.0 * DAY + 1.0);
    check(e.stockOf(INGOT) == 2 * ingotNorm + 3,
          "излишек слитков, а дерева по норме — не куёт: дерево ему не лишнее");

    // Догон тот же: одним вызовом — как по суткам (выбор работы — по
    // состоянию, а не по номеру дня).
    settlement::Settlement one = s, days = s;
    settlement::advance(one, 40.0 * DAY + 1.0);
    for (i32 d = 1; d <= 40; ++d) settlement::advance(days, (f64)d * DAY + 1.0);
    check(one.stock.size() == days.stock.size() &&
              std::equal(one.stock.begin(), one.stock.end(), days.stock.begin(),
                         [](const settlement::Stock& x, const settlement::Stock& y) {
                             return x.itemId == y.itemId && x.count == y.count;
                         }),
          "40 суток одним вызовом и по суткам — один склад");

    // ---- 3. Готовое сверх нормы — в дело, до нормы ----
    //
    // Игрок продал деревне полный склад мечей: каждый страж тратит по
    // мечу в сутки (uses), пока мечей больше нормы; дальше — не тратят,
    // и место под скупку снова есть.
    settlement::Settlement g;
    bool guarded = false;
    for (i32 sz = -10; sz <= 10 && !guarded; ++sz)
        for (i32 sx = -10; sx <= 10 && !guarded; ++sx)
            if (world::villageAt(sx, sz, SEED, &gen).exists) {
                g = settlement::Settlement{};
                settlement::baseline(gen, sx, sz, SEED, g);
                guarded = g.count(Profession::Guard) > 0;
            }
    check(guarded, "нашлась деревня со стражей");
    if (!guarded) return;
    setStock(g, items::ITEM_BREAD, 5000);     // голод не убавит стражу
    killAll(g, Profession::Smith);            // мечи только тратят
    const u32 guards = g.count(Profession::Guard);
    const u32 cap = g.capacityOf(SWORD), norm = settlement::wantedOf(g, SWORD);
    setStock(g, SWORD, cap);
    settlement::Report worn = settlement::advance(g, DAY + 1.0);
    std::snprintf(m, sizeof(m), "мечей полный склад (%u), стражей %u: за сутки осталось %u",
                  cap, guards, g.stockOf(SWORD));
    check(g.stockOf(SWORD) == cap - std::min(guards, cap - norm) && worn.flow(SWORD) &&
              worn.flow(SWORD)->consumed == std::min(guards, cap - norm),
          m);
    settlement::advance(g, 61.0 * DAY + 1.0);
    check(g.stockOf(SWORD) == norm && norm < cap,
          "через два месяца — ровно норма: ниже её не тратят, место под скупку есть");

    // ---- 4. Собранное — в дело: знахарь пускает излишек цветов ----
    //
    // Цветы рвут жители каждый день; без излишка в деле они стояли бы на
    // ёмкости, и знахарь не скупал бы их у игрока (SETL-003, пункт (г)).
    settlement::Settlement h;
    bool healer = false;
    for (i32 sz = -10; sz <= 10 && !healer; ++sz)
        for (i32 sx = -10; sx <= 10 && !healer; ++sx)
            if (world::villageAt(sx, sz, SEED, &gen).exists) {
                h = settlement::Settlement{};
                settlement::baseline(gen, sx, sz, SEED, h);
                healer = h.count(Profession::Healer) > 0;
            }
    check(healer, "нашлась деревня со знахарем");
    if (!healer) return;
    for (auto& r : h.residents) r.own.clear();
    setStock(h, items::ITEM_BREAD, 5000);
    setStock(h, items::ITEM_APPLE, 0);        // настой из яблок не сварить
    u32 flowers = 0;
    for (const char* f : { "flower_red", "flower_yellow", "flower_white", "flower_violet" }) {
        const u16 id = items::itemByKey(f);
        setStock(h, id, h.capacityOf(id));
        flowers += h.capacityOf(id);
    }
    settlement::advance(h, DAY + 1.0);
    u32 left = 0;
    for (const char* f : { "flower_red", "flower_yellow", "flower_white", "flower_violet" })
        left += h.stockOf(items::itemByKey(f));
    std::snprintf(m, sizeof(m), "цветов полный склад (%u): за сутки знахари пустили в дело %u",
                  flowers, flowers - left);
    check(left < flowers, m);
}

// ------------------------------------------------------------
// Работник на площадке: задача → цель → путь → действие → возврат.
// ------------------------------------------------------------
void testNpcGoesToWork() {
    group("npc: работник ходит на своё место и сдаёт сделанное");

    world::blocks();
    items::items();
    npc::npcRegistry();

    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;

    jobs::gJobs.start(2);
    world::ChunkManager world(SEED, 2);
    bool ready = loadUntilReady(world, { 8.f, 70.f, 8.f }, 8, 8);
    check(ready, "мир построен");
    if (!ready) { jobs::gJobs.stop(); return; }

    const i32 F = world.generator().reliefHeight(8, 8) + 6;
    for (i32 z = -30; z <= 30; ++z)
        for (i32 x = -30; x <= 30; ++x) {
            world.setVoxel(x, F - 1, z, world::STONE);
            for (i32 y = F; y < F + 6; ++y) world.setVoxel(x, y, z, world::AIR);
        }

    // Поселение — настоящее, но его поле перенесено на площадку.
    settlement::Settlements store;
    store.setTime(2.0 * DAY + 0.4 * DAY);
    settlement::Settlement* s = nullptr;
    for (i32 sz = -8; sz <= 8 && !s; ++sz)
        for (i32 sx = -8; sx <= 8 && !s; ++sx)
            if (settlement::Settlement* t = store.at(world.generator(), sx, sz, SEED);
                t && t->count(settlement::Profession::Farmer) > 0) s = t;
    check(s != nullptr, "деревня с земледельцем нашлась");
    if (!s) { jobs::gJobs.stop(); return; }
    const glm::vec3 home{ 0.5f, (f32)F, 0.5f };
    s->siteOf(settlement::SiteKind::Field)->at = { 16.5f, (f32)F, 4.5f };
    const settlement::Resident* farmer = nullptr;
    for (const auto& r : s->residents)
        if (r.job == settlement::Profession::Farmer) { farmer = &r; break; }
    const u32 bread0 = s->stockOf(items::ITEM_BREAD);

    ecs::Registry reg;
    reg.setService(&store);
    const ecs::Entity e = npc::spawnNpc(world, reg, farmer->npcType, home, farmer->key);
    check(e.valid(), "земледелец поставлен на площадку");
    if (!e.valid()) { jobs::gJobs.stop(); return; }
    if (auto* tag = reg.get<npc::NpcTag>(e)) tag->home = s->id;

    // Часы мира — на том же месте, что и время поселения: приказ на
    // работу даёт поселение по своим часам, а распорядок жителя
    // считается по мировым, и расходиться им нельзя.
    world::DayCycle day;
    day.reset(0.4f, 2);

    const glm::vec3 nowhere{ 500.f, (f32)F, 500.f };
    bool wentOut = false, worked = false, back = false;
    f32 farthest = 0.f;
    const f32 dt = 1.f / 60.f;
    for (f32 t = 0.f; t < 120.f && !back; t += dt) {
        npc::updateNpcs(world, reg, sim::one({ ecs::Entity{}, nowhere }), day, dt);
        const auto* ai = reg.get<npc::NpcAI>(e);
        const auto* tf = reg.get<ecs::Transform>(e);
        if (!ai || !tf) break;
        wentOut = wentOut || ai->state == npc::NpcAI::Work;
        worked  = worked || (ai->state == npc::NpcAI::Work && ai->workPhase == npc::NpcAI::AtWork);
        glm::vec3 d = tf->position - home;
        d.y = 0.f;
        farthest = std::max(farthest, glm::length(d));
        back = farthest > 10.f && ai->state == npc::NpcAI::Idle;
    }
    jobs::gJobs.stop();

    char m[160];
    std::snprintf(m, sizeof(m), "дальше всего от дома — %.1f м", (double)farthest);
    check(true, m);
    check(wentOut, "днём житель ушёл работать");
    check(worked && farthest > 12.f, "дошёл до поля и работал на нём");
    check(back && s->resident(farmer->key)->workedFor == settlement::dayOf(store.time()) + 1,
          "вернулся и сдал — сутки отработаны");
    check(s->heldOf(items::ITEM_BREAD) > bread0 && s->stockOf(items::ITEM_BREAD) == bread0 &&
              !s->resident(farmer->key)->brought.empty(),
          "и хлеб сдан: место занято, на склад ляжет завтра (SIM-003, б)");
}

// ------------------------------------------------------------
// Сбор в свободное время (ROADMAP 3.4.14, шаг 8; решения автора
// 25 октября 2026)
// ------------------------------------------------------------
//
// Утром свободные жители — не стража — рвут настоящие растения у
// колодца. Правда — в самих растениях (settlement::GatherWorld): каждые
// сутки поселения спелые растения берутся в порядке ключа суток, правка
// ложится в мир. На глазах житель рвёт те же, и полночь второй раз их
// не берёт.
namespace {

/// Деревня для опытов сбора: со стражей и хотя бы двумя сборщиками, не
/// в тревоге.
settlement::Settlement* gatherVillage(settlement::Settlements& store, const world::TerrainGenerator& gen,
                                      u64 seed) {
    for (i32 sz = -8; sz <= 8; ++sz)
        for (i32 sx = -8; sx <= 8; ++sx)
            if (settlement::Settlement* t = store.at(gen, sx, sz, seed);
                t && t->count(settlement::Profession::Guard) > 0 && settlement::gatherersOf(*t) >= 2 &&
                !store.alarmed(t->id, settlement::ALARM_DAYS))
                return t;
    return nullptr;
}

/// Склад без собранного и с вдоволь мяса: ягод и цветов не едят, и
/// видно, сколько принесли.
void clearGathered(settlement::Settlement& s) {
    const items::GatheringDef& g = items::gathering();
    for (u16 id : g.berry) setStock(s, id, 0);
    for (u16 id : g.flower) setStock(s, id, 0);
    setStock(s, g.villagers.fiber, 0);
    setStock(s, items::ITEM_MEAT_RAW, 500);
}

/// Мир для опытов сбора в записи: растения у колодца — списком,
/// сорванное — до срока, каждая правка — в журнале.
struct FakeGather final : settlement::GatherWorld {
    std::vector<settlement::GatherPlant> plants;
    std::map<std::array<i32, 3>, f64> gone;
    std::vector<settlement::GatherPlant> picked;
    std::vector<f64> until;

    const std::vector<settlement::GatherPlant>* plantsOf(const settlement::Settlement&) override {
        return plants.empty() ? nullptr : &plants;
    }
    bool ripeAt(const settlement::GatherPlant& p, f64 t) override {
        const auto it = gone.find({ p.cell.x, p.cell.y, p.cell.z });
        return it == gone.end() || it->second <= t;
    }
    bool pick(const settlement::GatherPlant& p, f64 u) override {
        gone[{ p.cell.x, p.cell.y, p.cell.z }] = u;
        picked.push_back(p);
        until.push_back(u);
        return true;
    }
};

/// У колодца деревни: кусты всех ягод, цветы всех цветов, трава и
/// папоротник — сорок растений по кругу.
FakeGather fakeAround(const settlement::Settlement& s) {
    FakeGather f;
    for (i32 i = 0; i < 40; ++i) {
        settlement::GatherPlant p;
        p.cell = s.site.center + glm::ivec3(-10 + (i % 8) * 3, 0, -6 + (i / 8) * 3);
        if (i < 9) {
            p.kind = world::FloraKind::BerryBush;
            p.variant = world::berryBushVariant((world::Berry)(i % (i32)world::Berry::Count), false);
        } else if (i < 17) {
            p.kind = world::FloraKind::Flowers;
            p.variant = (u8)(i % 4);
        } else {
            p.kind = i % 3 == 0 ? world::FloraKind::Fern : i % 3 == 1 ? world::FloraKind::TallGrass
                                                                      : world::FloraKind::Grass;
        }
        f.plants.push_back(p);
    }
    // В порядке клеток, как обещает GatherWorld::plantsOf: по нему
    // поселение ищет растение своего колодца (gatherPick).
    std::sort(f.plants.begin(), f.plants.end(), settlement::gatherPlantBefore);
    return f;
}

bool samePlant(const settlement::GatherPlant& a, const settlement::GatherPlant& b) {
    return a.cell == b.cell && a.kind == b.kind && a.variant == b.variant;
}

/// Сорвано в порядке ключа суток, а каждое спелое и не сорванное, что
/// склад принял бы, — позже последнего сорванного.
bool pickedInDayOrder(const settlement::Settlement& s, const FakeGather& f, usize from, u64 day,
                      const settlement::Settlement& stockAfter) {
    u64 last = 0;
    for (usize i = from; i < f.picked.size(); ++i) {
        const u64 k = settlement::gatherPlantKey(s, day, f.picked[i].cell);
        if (i > from && k < last) return false;
        last = k;
    }
    if (from == f.picked.size()) return true;
    for (const settlement::GatherPlant& p : f.plants) {
        bool was = false;
        for (usize i = from; i < f.picked.size(); ++i) was = was || samePlant(p, f.picked[i]);
        u16 item = 0;
        u32 count = 0;
        if (was || !settlement::gatherYield(p.kind, p.variant, item, count)) continue;
        if (f.gone.count({ p.cell.x, p.cell.y, p.cell.z })) continue;
        if (stockAfter.stockOf(item) + count > stockAfter.capacityOf(item)) continue;
        if (settlement::gatherPlantKey(s, day, p.cell) < last) return false;
    }
    return true;
}

/// Сколько сорванное даёт — по предмету.
std::map<u16, u64> yieldOf(const std::vector<settlement::GatherPlant>& ps, usize from = 0) {
    std::map<u16, u64> out;
    for (usize i = from; i < ps.size(); ++i) {
        u16 item = 0;
        u32 count = 0;
        if (settlement::gatherYield(ps[i].kind, ps[i].variant, item, count)) out[item] += count;
    }
    return out;
}

/// Мир вокруг (x, z), построенный радиусом 2 чанка.
bool buildWorldAt(world::ChunkManager& world, f32 x, f32 z) {
    if (loadUntilReady(world, { x, 70.f, z }, (i32)x, (i32)z)) return true;
    return false;
}

/// Вариант записи растения вида `kind` в клетке построенного чанка;
/// false — записи нет или чанк не построен.
bool builtVariant(const world::ChunkManager& world, const glm::ivec3& c, world::FloraKind kind, u8& variant) {
    bool found = false;
    world.forEachFlora({ c.x >> 5, c.z >> 5 }, [&](const world::FloraInstance& f) {
        if (f.kind == kind && f.lx == (c.x & 31) && f.lz == (c.z & 31) && f.y == c.y) {
            variant = f.variant;
            found = true;
        }
    });
    return found;
}

} // namespace

void testVillagersGather() {
    group("поселение: сбор — настоящие растения по ключу суток, наряд, на глазах без двойного счёта");

    world::blocks();
    items::items();
    npc::npcRegistry();

    using settlement::Profession;
    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    // Та же арифметика, что у gatherTime, — в double с самого начала:
    // сумма двух float до приведения расходилась в последнем бите.
    const f64 MORNING = (3.0 + 0.5 * ((f64)world::DayCycle::DAWN + (f64)settlement::WORK_FROM)) * DAY;
    const f64 MIDNIGHT = 4.0 * DAY + 1.0;
    const u64 GDAY = 4;   // сутки, которые закроет полночь MIDNIGHT
    const items::GatheringDef::Villagers& v = items::gathering().villagers;
    world::TerrainGenerator gen(SEED);

    check(settlement::gatherTime(GDAY) == MORNING, "час сбора — утро тех суток, что закроет полночь");

    settlement::Settlements store;
    store.setTime(MORNING);
    settlement::Settlement* s = gatherVillage(store, gen, SEED);
    check(s != nullptr, "деревня со стражей и сборщиками нашлась");
    if (!s) return;
    clearGathered(*s);
    FakeGather fake = fakeAround(*s);
    const FakeGather fresh = fake;

    u32 free = 0;
    for (const auto& r : s->residents) free += r.alive && r.job != Profession::Guard ? 1u : 0u;
    const u32 n = settlement::gatherersOf(*s);
    const u32 want = n * v.plants;
    char m[220];
    std::snprintf(m, sizeof(m), "свободных %u, сборщиков %u (доля %.2f), растений за утро %u из %zu", free, n,
                  (double)v.share, want, fake.plants.size());
    check(n > 0 && n < free && want < fake.plants.size(), m);

    // ---- Без мира сбора нет: наряда нет, сутки — обычные ----
    glm::vec3 well{ 0.f };
    u64 gday = 0;
    {
        bool any = false;
        for (const auto& r : s->residents) any = any || store.gatherOrder(s->id, r.key, well, gday);
        settlement::Settlement a = *s;
        const settlement::Report r = settlement::advance(a, MIDNIGHT);
        const settlement::Report rl = settlement::advance(a, 4.0e6 * DAY);
        std::snprintf(m, sizeof(m), "без мира: наряда нет, сбора нет, долгий догон прожил %llu суток",
                      (unsigned long long)rl.livedDays);
        check(!any && yieldOf(fake.plants).count(v.fiber) && !r.flow(v.fiber) && a.touched == s->touched &&
                  !rl.truncated && rl.livedDays < 2000,
              m);
    }
    store.setGatherWorld(&fake);

    // ---- Наряд: утром — сборщикам, стража — на посту ----
    u32 sent = 0;
    bool guardSent = false;
    u64 pickerKey = 0, guardKey = 0;
    for (const auto& r : s->residents) {
        if (r.job == Profession::Guard && !guardKey) guardKey = r.key;
        if (!r.alive || !store.gatherOrder(s->id, r.key, well, gday)) continue;
        ++sent;
        guardSent = guardSent || r.job == Profession::Guard;
        if (!pickerKey) pickerKey = r.key;
    }
    const glm::vec3 centre = glm::vec3(s->site.center) + glm::vec3(0.5f);
    check(sent == n && !guardSent, "утром собирать идут столько свободных, сколько велит доля; стража — нет");
    check(gday == GDAY && glm::length(well - centre) < 0.01f, "наряд — к колодцу своей деревни, на эти сутки");
    {
        settlement::Settlements noon;
        noon.setTime(3.5 * DAY);
        FakeGather f2 = fresh;
        noon.setGatherWorld(&f2);
        settlement::Settlement* t = noon.at(gen, s->sx, s->sz, SEED);
        bool any = false;
        for (const auto& r : t ? t->residents : std::vector<settlement::Resident>{})
            any = any || noon.gatherOrder(t->id, r.key, well, gday);
        check(t && !any, "днём не собирают — работают");
    }

    const settlement::Settlement twin = *s;   // та же деревня, где сбора не видели

    // ---- Полночь: спелые растения в порядке ключа суток ----
    {
        settlement::Settlement a = twin;
        FakeGather f = fresh;
        const settlement::Report r = settlement::advance(a, MIDNIGHT, &f);
        check(f.picked.size() == want, "полночь: по растений на сборщика");
        check(pickedInDayOrder(a, f, 0, GDAY, a), "сорвано в порядке ключа суток");
        bool regrow = f.until.size() == f.picked.size();
        for (usize i = 0; regrow && i < f.picked.size(); ++i)
            regrow = f.until[i] == settlement::gatherRegrowUntil(a, GDAY, f.picked[i], MORNING) &&
                     f.until[i] > MIDNIGHT;
        check(regrow, "срок отрастания — от утреннего часа сбора, по ключу места и суток");
        bool flows = true;
        for (const auto& [item, cnt] : yieldOf(f.picked)) {
            const settlement::Flow* fl = r.flow(item);
            // Сбор — утром, до работы: сорванное может уйти в дело в те же
            // сутки (излишек сырья, SETL-003) — на складе принесённое минус
            // потраченное.
            flows = flows && fl && fl->produced == cnt &&
                    (i64)a.stockOf(item) == (i64)twin.stockOf(item) + (i64)cnt - (i64)fl->consumed;
        }
        check(flows, "кусты — ягодами, по ягод с куста; цветы — цветами; трава — волокном: на складе");
        check(a.touched, "мир правлен — поселение сохраняется целиком");
        settlement::Settlement b = twin;
        FakeGather g = fresh;
        settlement::advance(b, MIDNIGHT, &g);
        bool same = g.picked.size() == f.picked.size();
        for (usize i = 0; same && i < g.picked.size(); ++i) same = samePlant(g.picked[i], f.picked[i]);
        check(same && sameSettlement(a, b), "те же сутки — те же растения и тот же склад");
        // Назавтра — свой порядок: ключ тех суток, сорванное вчера не спело.
        FakeGather h = fresh;
        settlement::Settlement c = twin;
        settlement::advance(c, MIDNIGHT + DAY, &h);
        check(h.picked.size() == 2 * want && pickedInDayOrder(c, h, want, GDAY + 1, c),
              "назавтра — другие растения, по ключу тех суток");
    }

    // ---- Сорванное утром съедено в ту же полночь ----
    //
    // Порядок суток: груз домой, сбор, еда, работа (settlement::liveDay).
    // Деревня без еды на складе и в личных запасах: ягоды, сорванные
    // утром, — единственная еда, и полночь их ест; съешь она раньше
    // сбора — ели бы ничего, а ягоды легли бы на завтра (проверяющий
    // PR #218).
    {
        settlement::Settlement a = twin;
        for (const settlement::Stock st : std::vector<settlement::Stock>(a.stock))
            if (items::items().isFood(st.itemId)) a.take(st.itemId, st.count);
        for (settlement::Resident& r : a.residents)
            r.own.erase(std::remove_if(r.own.begin(), r.own.end(),
                                       [](const settlement::Stock& st) { return items::items().isFood(st.itemId); }),
                        r.own.end());
        FakeGather f = fresh;
        const settlement::Report r = settlement::advance(a, MIDNIGHT, &f);
        u64 food = 0, eaten = 0;
        for (const auto& [item, cnt] : yieldOf(f.picked)) {
            if (!items::items().isFood(item)) continue;
            food += cnt;
            if (const settlement::Flow* fl = r.flow(item)) eaten += fl->consumed;
        }
        std::snprintf(m, sizeof(m), "без иной еды: сорвано съестного %llu, в ту же полночь съедено %llu",
                      (unsigned long long)food, (unsigned long long)eaten);
        check(food > 0 && eaten > 0, m);
    }

    // ---- Полный склад: на полный не рвут, растение остаётся спелым ----
    {
        settlement::Settlement a = twin;
        for (u16 id : items::gathering().berry) setStock(a, id, a.capacityOf(id));
        FakeGather f = fresh;
        settlement::advance(a, MIDNIGHT, &f);
        bool noBush = true;
        for (const auto& p : f.picked) noBush = noBush && p.kind != world::FloraKind::BerryBush;
        check(noBush && f.picked.size() == want && pickedInDayOrder(a, f, 0, GDAY, a),
              "ягодам места нет — кусты не обирают, остальное рвут по порядку");
    }

    // ---- Тревога: убили жителя — не собирает никто ----
    {
        settlement::Settlements alarm;
        alarm.setTime(MORNING);
        FakeGather f = fresh;
        settlement::Settlement* a = alarm.at(gen, s->sx, s->sz, SEED);
        alarm.setGatherWorld(&f);
        check(a && alarm.markDead(a->id, guardKey), "у деревни убит стражник");
        bool any = false;
        for (const auto& r : a ? a->residents : std::vector<settlement::Resident>{})
            any = any || alarm.gatherOrder(a->id, r.key, well, gday);
        check(!any, "в тревоге не собирают");
        if (a) {
            clearGathered(*a);
            // Те же сутки тревоги, что у распорядка (Settlements::alarmed):
            // назавтра утром — ещё тревога, послезавтра — уже нет.
            auto ordered = [&]() {
                bool any = false;
                for (const auto& r : a->residents) any = any || alarm.gatherOrder(a->id, r.key, well, gday);
                return any;
            };
            settlement::advance(*a, MIDNIGHT, &f);
            const usize p1 = f.picked.size();
            alarm.setTime(MIDNIGHT + 0.25 * DAY);
            const bool day2 = alarm.alarmed(a->id, settlement::ALARM_DAYS) && !ordered();
            settlement::advance(*a, MIDNIGHT + DAY, &f);
            const usize p2 = f.picked.size();
            alarm.setTime(MIDNIGHT + 1.25 * DAY);
            const bool day3 = !alarm.alarmed(a->id, settlement::ALARM_DAYS) && ordered();
            settlement::advance(*a, MIDNIGHT + 2.0 * DAY, &f);
            const usize p3 = f.picked.size();
            check(day2 && day3, "наряд в тревоге — те же сутки, что распорядок: назавтра нет, послезавтра снова");
            std::snprintf(m, sizeof(m), "в записи — тоже: сорвано в эти сутки %zu, завтра %zu, послезавтра %zu",
                          p1, p2 - p1, p3 - p2);
            check(p1 == 0 && p2 == p1 && p3 > p2, m);
        }
    }

    // ---- На глазах: та же очередь, сорванное в руки ----
    settlement::GatherPlant t0, t1;
    check(store.gatherTarget(s->id, t0), "у сборщика есть цель");
    std::vector<const settlement::GatherPlant*> queue;
    settlement::gatherQueue(*s, fake, GDAY, MORNING, queue);
    check(!queue.empty() && samePlant(t0, *queue.front()), "цель — первое растение в порядке суток, как у полуночи");
    const settlement::Resident* picker = s->resident(pickerKey);
    u16 item0 = 0;
    u32 count0 = 0;
    settlement::gatherYield(t0.kind, t0.variant, item0, count0);
    // Житель дошёл и рвёт — полминуты спустя: срок отрастания от этой
    // минуты, а не от часа сбора полуночи.
    const f64 PICKED = MORNING + 30.0;
    store.setTime(PICKED);
    check(picker && store.gatherPick(s->id, pickerKey, t0) && picker->carrying.size() == 1 &&
              picker->carrying[0].itemId == item0 && picker->carrying[0].count == count0 && s->gathered == 1 &&
              fake.picked.size() == 1 && samePlant(fake.picked[0], t0),
          "сорвал — в руках то, что оно даёт, и правка в мире");
    check(!fake.until.empty() && fake.until[0] == settlement::gatherRegrowUntil(*s, GDAY, t0, PICKED) &&
              fake.until[0] != settlement::gatherRegrowUntil(*s, GDAY, t0, MORNING),
          "срок отрастания — от этой минуты");
    check(!store.gatherPick(s->id, pickerKey, t0), "сорванное второй раз не рвётся");
    check(store.gatherTarget(s->id, t1) && !samePlant(t0, t1) && store.gatherPick(s->id, pickerKey, t1) &&
              s->gathered == 2,
          "следующая цель — следующее по порядку");
    {
        settlement::GatherPlant bare = t0;
        bare.kind = world::FloraKind::BerryBush;
        bare.variant = world::berryBushVariant(world::Berry::Red, true);
        bare.cell += glm::ivec3(0, 40, 0);
        check(!store.gatherPick(s->id, pickerKey, bare), "с обобранного куста — ничего");
        settlement::GatherPlant stray = t1;
        stray.cell += glm::ivec3(0, 40, 0);
        check(!store.gatherPick(s->id, pickerKey, stray), "растение не у этого колодца — не рвут");
    }
    check(store.gatherOrder(s->id, pickerKey, well, gday), "норма не набрана — наряд в силе");
    const std::map<u16, u64> inHands = yieldOf(fake.picked);
    check(store.deliver(s->id, pickerKey) && picker->carrying.empty(), "дома сорванное — на склад");
    bool stocked = true;
    for (const auto& [item, cnt] : inHands) stocked = stocked && s->stockOf(item) == twin.stockOf(item) + cnt;
    check(stocked, "на складе — ровно сорванное");

    // Сохранение помнит сорванное за сутки.
    save::ByteWriter w;
    store.write(w);
    settlement::Settlements loaded;
    save::ByteReader rd(w.data());
    loaded.setTime(store.time());
    settlement::Settlement* l = loaded.read(rd) ? loaded.at(gen, s->sx, s->sz, SEED) : nullptr;
    check(l && l->gathered == 2 && l->gatherDay == gday, "после загрузки сорванное за сутки — то же");

    {
        FakeGather fl = fake;   // мир после загрузки — тот же: правки в нём
        const usize seen = fake.picked.size();
        const settlement::Report rs = settlement::advance(*s, MIDNIGHT, &fake);
        settlement::Settlement b = twin;
        FakeGather fb = fresh;
        settlement::advance(b, MIDNIGHT, &fb);
        std::snprintf(m, sizeof(m), "полночь сорвала %zu, на глазах — %zu, без видимого сбора — %zu",
                      fake.picked.size() - seen, seen, fb.picked.size());
        check(fake.picked.size() == want && fb.picked.size() == want, m);
        bool sameSet = true;
        for (const auto& p : fb.picked) {
            bool in = false;
            for (const auto& q : fake.picked) in = in || samePlant(p, q);
            sameSet = sameSet && in;
        }
        check(sameSet && sameSettlement(*s, b), "те же растения и тот же склад, что у деревни, где сбора не видели");
        if (l) {
            settlement::advance(*l, MIDNIGHT, &fl);
            bool sameL = fl.picked.size() == fake.picked.size();
            for (usize i = seen; sameL && i < fl.picked.size(); ++i) sameL = samePlant(fl.picked[i], fake.picked[i]);
            check(sameL && sameSettlement(*l, *s), "и после загрузки — то же");
        }
        (void)rs;
    }

    // ---- Норма набрана на глазах — наряда больше нет, полночь не рвёт ----
    {
        settlement::Settlements next;
        next.setTime(MORNING + DAY);
        FakeGather f = fresh;
        settlement::Settlement* t = next.at(gen, s->sx, s->sz, SEED);
        next.setGatherWorld(&f);
        if (t) clearGathered(*t);
        const usize before = f.picked.size();
        u64 key = 0;
        for (const auto& r : t ? t->residents : std::vector<settlement::Resident>{})
            if (!key && next.gatherOrder(t->id, r.key, well, gday)) key = r.key;
        u32 picked = 0;
        settlement::GatherPlant p;
        for (u32 i = 0; key && i < want && next.gatherTarget(t->id, p); ++i)
            picked += next.gatherPick(t->id, key, p) ? 1u : 0u;
        bool any = false;
        for (const auto& r : t ? t->residents : std::vector<settlement::Resident>{})
            any = any || next.gatherOrder(t->id, r.key, well, gday);
        check(key && picked == want && !any, "норма сорвана на глазах — больше никого не шлют");
        settlement::GatherPlant extra;
        check(t && next.gatherLeft(t->id) == 0 && next.gatherTarget(t->id, extra) &&
                  !next.gatherPick(t->id, key, extra) && f.picked.size() == before + want,
              "вернувшийся в мир житель сверх нормы суток не рвёт");
        if (t) {
            next.deliver(t->id, key);
            const usize mid = f.picked.size();
            settlement::advance(*t, MIDNIGHT + DAY, &f);
            check(f.picked.size() == mid && mid == before + want, "и полночь не рвёт");
        }
    }

    // ---- Долгий догон — по суткам, растения отрастают ----
    {
        settlement::Settlement a = twin;
        FakeGather f = fresh;
        const settlement::Report r = settlement::advance(a, MORNING + 200.0 * DAY, &f);
        std::snprintf(m, sizeof(m), "двести суток: прожито %llu, сорвано %zu (растений %zu)",
                      (unsigned long long)r.livedDays, f.picked.size(), f.plants.size());
        check(!r.truncated && r.livedDays == 200 && f.picked.size() > f.plants.size() &&
                  f.picked.size() <= 200 * (usize)want,
              m);
        // По шагам — то же, что одним вызовом; за сутки — не больше нормы.
        settlement::Settlement b = twin;
        FakeGather g = fresh;
        bool perDay = true;
        for (u32 d = 1; d <= 200; ++d) {
            const usize k = g.picked.size();
            const u32 before = settlement::gatherersOf(b);
            settlement::advance(b, MORNING + (f64)d * DAY, &g);
            const u32 most = std::max(before, settlement::gatherersOf(b)) * v.plants;
            perDay = perDay && g.picked.size() - k <= most;
        }
        bool same = g.picked.size() == f.picked.size();
        for (usize i = 0; same && i < g.picked.size(); ++i) same = samePlant(g.picked[i], f.picked[i]);
        check(perDay && same && sameSettlement(a, b), "по суткам — то же, что одним вызовом, и не больше нормы");

        // Сытый колодец (SIM-001): у колодца — только растения, чьи плоды
        // на складе уже по ёмкости. Рвать некуда, мир не правится, и
        // догон сворачивается циклом, а не живёт каждые сутки; итог — тот
        // же, что по суткам.
        FakeGather sat;
        for (const settlement::GatherPlant& p : fresh.plants) {
            u16 item = 0;
            u32 count = 0;
            if (settlement::gatherYield(p.kind, p.variant, item, count) &&
                b.stockOf(item) + count > b.capacityOf(item))
                sat.plants.push_back(p);
        }
        const f64 from = MORNING + 200.0 * DAY;
        settlement::Settlement one = b, step = b;
        FakeGather s1 = sat, s2 = sat;
        const settlement::Report rs = settlement::advance(one, from + 2000.0 * DAY, &s1);
        for (u32 d = 1; d <= 2000; ++d) settlement::advance(step, from + (f64)d * DAY, &s2);
        std::snprintf(m, sizeof(m), "сытый колодец (растений %zu): 2000 суток догона — прожито %llu, сорвано %zu",
                      sat.plants.size(), (unsigned long long)rs.livedDays, s1.picked.size());
        check(!sat.plants.empty() && !rs.truncated && rs.livedDays < 400 && s1.picked.empty() &&
                  s2.picked.empty() && sameSettlement(one, step), m);
    }
}

// ------------------------------------------------------------
// Сданное днём — на склад завтра (SIM-003 (б); ответ автора 11 ноября 2026)
// ------------------------------------------------------------
//
// Полночь без участника сперва ест, потом работает. Работа у всех на
// глазах сдавалась днём, и полночь ела её в те же сутки: голод рядом с
// участником начинался на сутки позже. Теперь сданное ждёт полуночи и
// ложится после еды — деревня, где работу видели, ест, голодает и
// теряет людей как та, где не видели.
void testDayWorkLandsTomorrow() {
    group("поселение: сданное днём ложится на склад завтра — голод на глазах и вне один (SIM-003, б)");

    world::blocks();
    items::items();
    npc::npcRegistry();

    using settlement::Profession;
    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    world::TerrainGenerator gen(SEED);
    char m[220];

    settlement::Settlements store;
    store.setTime(3.0 * DAY + 0.45 * DAY);   // полдень четвёртых суток
    settlement::Settlement* s = nullptr;
    for (i32 sz = -8; sz <= 8 && !s; ++sz)
        for (i32 sx = -8; sx <= 8 && !s; ++sx)
            if (settlement::Settlement* t = store.at(gen, sx, sz, SEED);
                t && t->count(Profession::Farmer) >= 2) s = t;
    check(s != nullptr, "деревня с земледельцами нашлась");
    if (!s) return;

    // Еды нет ни на складе, ни у жителей: без участника эта полночь —
    // голодная, и хлеб печётся уже после неё.
    for (usize i = s->stock.size(); i-- > 0;)
        if (items::items().isFood(s->stock[i].itemId)) s->stock.erase(s->stock.begin() + (std::ptrdiff_t)i);
    for (auto& r : s->residents)
        r.own.erase(std::remove_if(r.own.begin(), r.own.end(),
                                   [](const settlement::Stock& st) { return items::items().isFood(st.itemId); }),
                    r.own.end());
    const settlement::Settlement twin = *s;   // та же деревня без видимой работы

    std::vector<u64> keys;
    for (const auto& r : s->residents)
        if (r.alive && r.job == Profession::Farmer) keys.push_back(r.key);
    u32 worked = 0;
    for (u64 k : keys) worked += store.pickUp(s->id, k) ? 1u : 0u;
    u32 food = 0;
    for (u64 k : keys) store.deliver(s->id, k);
    for (const auto& st : s->stock) food += items::items().isFood(st.itemId) ? st.count : 0u;
    std::snprintf(m, sizeof(m), "земледельцев %zu отработали и сдали (%u) — еды на складе до полуночи %u",
                  keys.size(), worked, food);
    check(worked == (u32)keys.size() && food == 0, m);

    auto same = [](const settlement::Settlement& a, const settlement::Settlement& b) {
        if (a.stock.size() != b.stock.size() || a.hungerDays != b.hungerDays || a.alive() != b.alive() ||
            a.journal.size() != b.journal.size())
            return false;
        for (usize i = 0; i < a.stock.size(); ++i)
            if (a.stock[i].itemId != b.stock[i].itemId || a.stock[i].count != b.stock[i].count) return false;
        for (usize i = 0; i < a.journal.size(); ++i)
            if (a.journal[i].type != b.journal[i].type || a.journal[i].day != b.journal[i].day) return false;
        return true;
    };
    settlement::Settlement copy = twin;
    settlement::advance(*s, 4.0 * DAY + 1.0);
    settlement::advance(copy, 4.0 * DAY + 1.0);
    std::snprintf(m, sizeof(m), "к утру: голод %u и %u суток, живых %u и %u, записей журнала %zu и %zu",
                  s->hungerDays, copy.hungerDays, s->alive(), copy.alive(), s->journal.size(),
                  copy.journal.size());
    check(true, m);
    check(copy.hungerDays == 1 && s->hungerDays == 1,
          "голод начался в обеих: сданный днём хлеб полночь не ела");
    check(same(*s, copy), "склад, голод, живые и журнал те же, что у деревни, где работу не видели");
    bool waiting = false;
    for (const auto& r : s->residents) waiting = waiting || !r.brought.empty() || !r.carrying.empty();
    check(!waiting, "сданное выложено: до завтра ничего не ждёт");

    // Дальше — сутки догоном в обеих: расхождение не появляется позже.
    settlement::advance(*s, 7.0 * DAY + 1.0);
    settlement::advance(copy, 7.0 * DAY + 1.0);
    check(same(*s, copy), "и через трое суток догона — те же");
}

// ------------------------------------------------------------
// Склад у ёмкости — с грузом в руках (аудит AA-готовности, SIM-003)
// ------------------------------------------------------------
//
// Работа и сбор на глазах кладут сделанное в руки, а не на склад:
// второй работник видел тот же склад и занимал то же место — трое
// земледельцев при месте на 4 хлеба несли 12. Теперь место меряется
// по занятому (Settlement::heldOf): склад плюс несомое. Итог суток —
// тот же, что у деревни, где работу и сбор не видели.
void testWorkAtCapacity() {
    group("поселение: у ёмкости несомое занимает место — на глазах и вне один итог (SIM-003)");

    world::blocks();
    items::items();
    npc::npcRegistry();

    using settlement::Profession;
    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    const f64 MIDNIGHT = 4.0 * DAY + 1.0;
    world::TerrainGenerator gen(SEED);
    char m[220];

    // ---- Работа: два и три земледельца, хлеба почти по ёмкость ----
    const u16 BREAD = items::ITEM_BREAD;
    constexpr u32 ROOM = 4;   // меньше, чем печёт один (6)
    for (const u32 most : { 2u, 3u }) {
        settlement::Settlements store;
        store.setTime(3.0 * DAY + 0.45 * DAY);   // полдень четвёртых суток
        settlement::Settlement* s = nullptr;
        for (i32 sz = -8; sz <= 8 && !s; ++sz)
            for (i32 sx = -8; sx <= 8 && !s; ++sx)
                if (settlement::Settlement* t = store.at(gen, sx, sz, SEED);
                    t && t->count(Profession::Farmer) == most) s = t;
        std::snprintf(m, sizeof(m), "деревня, где земледельцев %u, нашлась", most);
        check(s != nullptr, m);
        if (!s) continue;
        const u32 cap = s->capacityOf(BREAD);
        setStock(*s, BREAD, cap - ROOM);
        setStock(*s, items::ITEM_APPLE, 0);
        // Мяса больше любого запаса: хлеб не едят, и порядок суток (еда
        // раньше работы) в счёт не идёт.
        setStock(*s, items::ITEM_MEAT_RAW, cap + 500);
        const settlement::Settlement twin = *s;   // та же деревня без видимой работы

        std::vector<u64> keys;
        for (const auto& r : s->residents)
            if (r.alive && r.job == Profession::Farmer) keys.push_back(r.key);
        u32 worked = 0;
        for (u64 k : keys) worked += store.pickUp(s->id, k) ? 1u : 0u;
        u32 carried = 0;
        for (u64 k : keys)
            for (const auto& c : s->resident(k)->carrying) carried += c.itemId == BREAD ? c.count : 0u;
        std::snprintf(m, sizeof(m), "земледельцев %u ушли на поле — в руках %u хлеба при месте на %u", most,
                      carried, ROOM);
        check(worked == most && carried == ROOM && s->heldOf(BREAD) == cap && s->stockOf(BREAD) == cap - ROOM,
              m);
        for (u64 k : keys) store.deliver(s->id, k);
        check(s->stockOf(BREAD) == cap - ROOM && s->heldOf(BREAD) == cap,
              "после сдачи — занято по ёмкость, не выше; на склад ляжет завтра");
        settlement::Settlement copy = twin;
        settlement::advance(*s, MIDNIGHT);
        settlement::advance(copy, MIDNIGHT);
        // Хлеб и поле: мерка здесь — ёмкость. Порядок суток (сданное
        // днём — завтра) — testDayWorkLandsTomorrow.
        const settlement::Site* fa = s->siteOf(settlement::SiteKind::Field);
        const settlement::Site* fb = copy.siteOf(settlement::SiteKind::Field);
        check(s->stockOf(BREAD) == copy.stockOf(BREAD) && fa && fb && fa->amount == fb->amount,
              "к утру хлеб и поле те же, что у деревни, где работу не видели");
    }

    // ---- Сбор: место ровно под одно растение ----
    {
        const f64 MORNING = (3.0 + 0.5 * ((f64)world::DayCycle::DAWN + (f64)settlement::WORK_FROM)) * DAY;
        settlement::Settlements store;
        store.setTime(MORNING);
        settlement::Settlement* s = gatherVillage(store, gen, SEED);
        check(s != nullptr, "деревня со сборщиками нашлась");
        if (!s) return;
        clearGathered(*s);
        FakeGather fake = fakeAround(*s);
        const FakeGather fresh = fake;
        store.setGatherWorld(&fake);

        std::vector<u64> pickers;
        glm::vec3 well{ 0.f };
        u64 gday = 0;
        for (const auto& r : s->residents)
            if (r.alive && store.gatherOrder(s->id, r.key, well, gday)) pickers.push_back(r.key);
        settlement::GatherPlant first;
        check(pickers.size() >= 2 && store.gatherTarget(s->id, first), "сборщиков двое и больше, цель есть");
        if (pickers.size() < 2) return;
        u16 item = 0;
        u32 count = 0;
        settlement::gatherYield(first.kind, first.variant, item, count);
        const u32 cap = s->capacityOf(item);
        setStock(*s, item, cap - count);
        // Такое же растение — того же плода: ему места уже не будет.
        const settlement::GatherPlant* same = nullptr;
        for (const auto& p : fake.plants) {
            u16 i2 = 0;
            u32 c2 = 0;
            if (!same && p.cell != first.cell && settlement::gatherYield(p.kind, p.variant, i2, c2) && i2 == item)
                same = &p;
        }
        const settlement::Settlement twin = *s;   // та же деревня, где сбора не видели

        check(same && store.gatherPick(s->id, pickers[0], first) && s->heldOf(item) == cap,
              "первый сборщик сорвал — место занято тем, что у него в руках");
        settlement::GatherPlant next;
        bool other = true;
        if (store.gatherTarget(s->id, next)) {
            u16 i3 = 0;
            u32 c3 = 0;
            settlement::gatherYield(next.kind, next.variant, i3, c3);
            other = i3 != item;
        }
        check(same && other && store.gatherLeft(s->id) > 0 && !store.gatherPick(s->id, pickers[1], *same),
              "второму — цель другого плода, а то же растение склад не примет");

        // Остальное — по очереди сборщиков, пока норма и место есть.
        for (u32 i = 0; i < 64 && store.gatherLeft(s->id) > 0 && store.gatherTarget(s->id, next); ++i)
            store.gatherPick(s->id, pickers[i % pickers.size()], next);
        bool fits = true;
        for (const auto& p : fake.plants) {
            u16 i4 = 0;
            u32 c4 = 0;
            if (settlement::gatherYield(p.kind, p.variant, i4, c4))
                fits = fits && s->heldOf(i4) <= std::max(s->capacityOf(i4), twin.stockOf(i4));
        }
        check(fits, "несомое и лежащее вместе — не выше ёмкости");
        for (u64 k : pickers) store.deliver(s->id, k);
        settlement::advance(*s, MIDNIGHT, &fake);
        settlement::Settlement b = twin;
        FakeGather fb = fresh;
        settlement::advance(b, MIDNIGHT, &fb);
        bool sameSet = fake.picked.size() == fb.picked.size();
        for (const auto& p : fb.picked) {
            bool in = false;
            for (const auto& q : fake.picked) in = in || samePlant(p, q);
            sameSet = sameSet && in;
        }
        std::snprintf(m, sizeof(m), "сорвано на глазах и в полночь %zu, без видимого сбора — %zu",
                      fake.picked.size(), fb.picked.size());
        check(sameSet && sameSettlement(*s, b), m);
    }
}

// ------------------------------------------------------------
// Догон частями (аудит AA-готовности, SIM-001)
// ------------------------------------------------------------
void testCatchUpInParts() {
    group("поселения: догон частями — то же, что одним вызовом, и не больше предела за такт");

    world::blocks();
    items::items();
    npc::npcRegistry();

    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    world::TerrainGenerator gen(SEED);

    // Регион (0, 0): деревни ячеек −2…2 — база, без времени.
    std::vector<std::pair<i32, i32>> home;
    for (i32 sz = -2; sz <= 2; ++sz)
        for (i32 sx = -2; sx <= 2; ++sx)
            if (world::villageAt(sx, sz, SEED, &gen).exists) home.push_back({ sx, sz });
    settlement::Settlements bases;
    std::vector<settlement::Settlement> base;
    for (const auto& [sx, sz] : home)
        if (const settlement::Settlement* v = bases.at(gen, sx, sz, SEED)) base.push_back(*v);
    check(base.size() >= 2, "в начальном регионе есть деревни");
    if (base.size() < 2) return;
    const usize n = base.size();
    // Мир сбора — у колодца первой деревни: сбор правит мир каждые
    // сутки, и сутки проживаются по одним — как у старого региона в игре.
    const FakeGather proto = fakeAround(base[0]);
    const f64 END = 0.5 * DAY + 120.0 * DAY;

    auto groupOf = [](std::vector<settlement::Settlement>& v) {
        std::vector<settlement::Settlement*> g;
        for (settlement::Settlement& s : v) g.push_back(&s);
        return g;
    };
    auto sameJournal = [](const settlement::Settlement& a, const settlement::Settlement& b) {
        if (a.journal.size() != b.journal.size()) return false;
        for (usize i = 0; i < a.journal.size(); ++i)
            if (a.journal[i].id != b.journal[i].id) return false;
        return true;
    };
    auto samePicks = [](const FakeGather& a, const FakeGather& b) {
        if (a.picked.size() != b.picked.size() || a.until != b.until) return false;
        for (usize i = 0; i < a.picked.size(); ++i)
            if (!samePlant(a.picked[i], b.picked[i])) return false;
        return true;
    };

    std::vector<settlement::Settlement> one = base;
    FakeGather g1 = proto;
    const std::vector<settlement::Report> rep1 = settlement::advance(groupOf(one), END, &g1);
    char m[220];
    std::snprintf(m, sizeof(m), "одним вызовом: деревень %zu, прожито по одним %llu суток из %llu, сорвано %zu",
                  n, (unsigned long long)rep1[0].livedDays, (unsigned long long)rep1[0].days, g1.picked.size());
    // Прожито по одним больше окна поиска цикла: остановка посреди
    // прохода помнит прошлые сутки, а не начинает поиск заново.
    check(rep1[0].livedDays > 16 && !g1.picked.empty(), m);

    // ---- Частями: предел 1, 3 и 8 суток поселений на вызов ----
    for (const u64 budget : { 1ull, 3ull, 8ull }) {
        std::vector<settlement::Settlement> part = base;
        FakeGather g2 = proto;
        settlement::CatchUpPtr c = settlement::startCatchUp(groupOf(part), END);
        u64 calls = 0, prev = 0;
        bool done = false, within = true, paused = true;
        while (!done && calls < 100000) {
            u64 left = budget;
            done = settlement::runCatchUp(*c, &g2, &left);
            u64 lived = 0;
            for (const settlement::Report& r : settlement::catchUpReports(*c)) lived += r.livedDays;
            // Сутки начинаются, пока предел не исчерпан: не меньше одних
            // суток и не больше предела с последними сутками группы.
            const u64 spent = lived - prev;
            prev = lived;
            within = within && (done || spent >= 1) && spent <= budget + n - 1;
            // Стоит на границе суток: время у всех — до конца, и тех же суток.
            if (!done)
                for (const settlement::Settlement& s : part)
                    paused = paused && s.simulatedTo < END &&
                             settlement::dayOf(s.simulatedTo) == settlement::dayOf(part[0].simulatedTo);
            ++calls;
        }
        const std::vector<settlement::Report>& rep2 = settlement::catchUpReports(*c);
        bool same = done && samePicks(g1, g2);
        for (usize i = 0; same && i < n; ++i)
            same = sameSettlement(one[i], part[i]) && sameJournal(one[i], part[i]) &&
                   one[i].simulatedTo == part[i].simulatedTo && rep1[i].livedDays == rep2[i].livedDays &&
                   rep1[i].events.size() == rep2[i].events.size();
        std::snprintf(m, sizeof(m), "предел %llu: вызовов %llu, в пределе — %s, стоит на границе суток — %s, "
                      "итог тот же, что одним вызовом — %s", (unsigned long long)budget,
                      (unsigned long long)calls, within ? "да" : "нет", paused ? "да" : "нет",
                      same ? "да" : "нет");
        check(same && within && paused && calls > 1, m);
    }

    // ---- Settlements: вопрос ask и предел такта ----
    const auto [sx, sz] = home[0];
    auto twin = [&](settlement::Settlements& st, FakeGather& g) {
        st.setGatherWorld(&g);
        st.setTime(END);
    };
    settlement::Settlements whole;
    FakeGather gw = proto;
    twin(whole, gw);
    const settlement::Settlement* ref = whole.at(gen, sx, sz, SEED);
    check(ref != nullptr, "деревня одним вопросом at()");
    if (!ref) return;
    {
        settlement::Settlements st, loaded;
        FakeGather g = proto, gLoaded;
        twin(st, g);
        bool waits = true, savedMid = false, hidden = true;
        u64 ticks = 0, onRoad = 0;
        settlement::Settlement* got = nullptr;
        const settlement::RegionId region = settlement::regionOf(settlement::settlementId(sx, sz));
        while (!got && ticks < 10000) {
            st.catchUp(8);
            got = st.ask(gen, sx, sz, SEED);
            waits = waits && (got != nullptr) != st.catchingUp(sx, sz);
            // Пока регион догоняет, его караваны и путники — в прошлом и
            // в мир не выходят.
            if (!got) {
                std::vector<settlement::CaravanView> cv;
                std::vector<settlement::MigrantView> mv;
                st.caravans(cv);
                st.migrants(mv);
                for (const settlement::CaravanView& c : cv) hidden = hidden && settlement::regionOf(c.from) != region;
                for (const settlement::MigrantView& w : mv) hidden = hidden && settlement::regionOf(w.from) != region;
                for (const settlement::SettlementId id : st.members(region))
                    if (const settlement::Settlement* mem = std::as_const(st).find(id))
                        onRoad += mem->outgoing.size() + mem->leaving.size();
            }
            ++ticks;
            // Сохранено посреди догона и прочитано — догоняет с того же места.
            if (ticks == 2 && !got) {
                save::ByteWriter w;
                st.write(w);
                save::ByteReader r(w.data());
                savedMid = loaded.read(r);
                gLoaded = g;
            }
        }
        twin(loaded, gLoaded);
        const settlement::Settlement* fromSave = loaded.at(gen, sx, sz, SEED);
        std::snprintf(m, sizeof(m), "ask: тактов %llu по 8 суток поселений; пока догоняет — деревни нет; "
                      "итог тот же, что у at()", (unsigned long long)ticks);
        check(got && ticks > 2 && waits && sameSettlement(*got, *ref) && sameJournal(*got, *ref) &&
                  samePicks(g, gw), m);
        check(savedMid && fromSave && sameSettlement(*fromSave, *ref) && sameJournal(*fromSave, *ref) &&
                  samePicks(gLoaded, gw),
              "сохранено посреди догона: загруженное догоняет с границы суток к тому же итогу");
        std::snprintf(m, sizeof(m), "пока регион догоняет, его караваны и путники в мир не выходят "
                      "(в пути по записи — %llu раз за догон)", (unsigned long long)onRoad);
        check(hidden, m);
    }
    // Правка извне посреди догона — на поселение, догнавшее время.
    {
        settlement::Settlements st, twinSt;
        FakeGather g = proto, gt = proto;
        twin(st, g);
        twin(twinSt, gt);
        st.catchUp(8);
        const bool started = st.ask(gen, sx, sz, SEED) == nullptr && st.catchingUp(sx, sz);
        u64 victim = 0;
        for (const settlement::Resident& r : ref->residents)
            if (r.alive) { victim = r.key; break; }
        const bool marked = st.markDead(ref->id, victim, 7);
        settlement::Settlement* t = twinSt.at(gen, sx, sz, SEED);
        if (t) twinSt.markDead(ref->id, victim, 7);
        const settlement::Settlement* s = st.find(ref->id);
        check(started && marked && !st.catchingUp(sx, sz) && t && s && sameSettlement(*s, *t) &&
                  sameJournal(*s, *t) && samePicks(g, gt),
              "правка извне посреди догона сперва доводит его до конца: итог — как после at()");
    }
}

// ------------------------------------------------------------
// Мир для сбора: растения у колодца и правки (3.4.14, шаг 8)
// ------------------------------------------------------------
void testGatherWorld() {
    group("сбор: растения у колодца — по генератору, правки — в хранилище мира и в непостроенном чанке");

    world::blocks();
    items::items();
    npc::npcRegistry();

    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    const items::GatheringDef::Villagers& v = items::gathering().villagers;

    jobs::gJobs.start(2);
    world::ChunkManager world(SEED, 2);
    save::WorldDeltaStore deltas;
    deltas.attach(world);
    const bool ready = buildWorldAt(world, 8.f, 8.f);
    check(ready, "мир построен");
    if (!ready) { jobs::gJobs.stop(); return; }

    settlement::Settlements store;
    store.setTime(2.4 * DAY);
    settlement::Settlement* s = gatherVillage(store, world.generator(), SEED);
    check(s != nullptr, "деревня нашлась");
    if (!s) { jobs::gJobs.stop(); return; }
    // Колодец — посреди построенного мира: растения вокруг настоящие.
    s->site.center = { 8, world.generator().reliefHeight(8, 8), 8 };
    clearGathered(*s);
    const glm::vec2 well{ 8.5f, 8.5f };

    npc::WorldGather g;
    check(!g.plantsOf(*s), "без мира и хранилища сбора нет");
    g.attach(&world, &deltas);
    const std::vector<settlement::GatherPlant>* plants = g.plantsOf(*s);
    check(plants && !plants->empty(), "у колодца есть что рвать");
    if (!plants || plants->empty()) { jobs::gJobs.stop(); return; }

    // Готовые растения из заготовки региона (adopt, SIM-001): для этого
    // мира мост берёт их как есть и сам больше не считает; для другого
    // зерна — не берёт; уже посчитанные не заменяет.
    {
        save::WorldDeltaStore other;
        npc::WorldGather gD;
        gD.attach(&world, &other);
        const settlement::GatherPlant first = plants->front(), last = plants->back();
        gD.adopt(world.generator(), SEED + 1, *s, { last });
        gD.adopt(world.generator(), SEED, *s, { first });
        gD.adopt(world.generator(), SEED, *s, { last });
        const std::vector<settlement::GatherPlant>* got = gD.plantsOf(*s);
        check(plants->size() > 1 && got && got->size() == 1 && samePlant(got->front(), first),
              "мост мира берёт растения из заготовки своего мира, чужого — нет, посчитанные не меняет");
    }

    // Те же растения, что в построенном мире.
    std::vector<settlement::GatherPlant> built;
    bool allBuilt = true;
    {
        const i32 x0 = (i32)std::floor(well.x - v.radius) >> 5, x1 = (i32)std::floor(well.x + v.radius) >> 5;
        const i32 z0 = (i32)std::floor(well.y - v.radius) >> 5, z1 = (i32)std::floor(well.y + v.radius) >> 5;
        std::vector<world::FloraInstance> fl;
        for (i32 cz = z0; cz <= z1; ++cz)
            for (i32 cx = x0; cx <= x1; ++cx) {
                if (!world.floraOf({ cx, cz }, fl)) { allBuilt = false; continue; }
                for (const world::FloraInstance& f : fl) {
                    u16 item = 0;
                    u32 count = 0;
                    if (!settlement::gatherYield(f.kind, f.variant, item, count)) continue;
                    const glm::ivec3 c{ cx * world::CHUNK_SIZE + f.lx, f.y, cz * world::CHUNK_SIZE + f.lz };
                    const f32 dx = (f32)c.x + 0.5f - well.x, dz = (f32)c.z + 0.5f - well.y;
                    if (dx * dx + dz * dz <= v.radius * v.radius) built.push_back({ c, f.kind, f.variant });
                }
            }
        std::sort(built.begin(), built.end(), settlement::gatherPlantBefore);
    }
    bool same = allBuilt && built.size() == plants->size();
    for (usize i = 0; same && i < built.size(); ++i) same = samePlant(built[i], (*plants)[i]);
    char m[220];
    std::snprintf(m, sizeof(m), "у колодца %zu растений по генератору, в построенном мире — %zu", plants->size(),
                  built.size());
    check(same, m);

    // ---- Сутки поселения правят мир ----
    const f64 MIDNIGHT = 3.0 * DAY + 1.0;
    const f64 T = settlement::gatherTime(3);
    deltas.setClock(MIDNIGHT);
    std::vector<settlement::GatherPlant> ripe0;
    for (const auto& p : *plants) if (g.ripeAt(p, T)) ripe0.push_back(p);
    store.setGatherWorld(&g);
    settlement::advance(*s, MIDNIGHT, &g);
    u32 picked = 0;
    bool real = true;
    for (const auto& p : ripe0) {
        if (g.ripeAt(p, T)) continue;
        ++picked;
        u8 var = 0;
        real = real && builtVariant(world, p.cell, p.kind, var) && var == items::plantAfterPick(p.kind, p.variant);
    }
    const u32 want = settlement::gatherersOf(*s) * v.plants;
    std::snprintf(m, sizeof(m), "полночь сорвала %u растений (норма %u), правок в хранилище %zu", picked,
                  want, deltas.totalFloraMods());
    check(picked == std::min<u32>(want, (u32)ripe0.size()) && deltas.totalFloraMods() == picked, m);
    check(real, "в построенном чанке сорванное видно сразу");

    // Растения, которых полночь не тронула, — для опытов ниже.
    std::vector<settlement::GatherPlant> left;
    for (const auto& p : *plants) if (g.ripeAt(p, MIDNIGHT)) left.push_back(p);
    check(left.size() >= 5, "у колодца ещё есть спелые");
    if (left.size() < 5) { jobs::gJobs.stop(); return; }
    const f64 NOW = MIDNIGHT;

    // ---- Сорвал житель в построенном чанке — правка и меш ----
    {
        const settlement::GatherPlant& p = left[0];
        const usize mods = deltas.totalFloraMods();
        u8 var = 0;
        check(g.pick(p, NOW + 500.0) && builtVariant(world, p.cell, p.kind, var) &&
                  var == items::plantAfterPick(p.kind, p.variant) && deltas.totalFloraMods() == mods + 1,
              "сорвано в построенном чанке — правкой записи, в хранилище");
        check(!g.ripeAt(p, NOW + 200.0) && g.ripeAt(p, NOW + 500.0), "до срока не спело, к сроку — спело");
    }
    // ---- Вскопали землю, заняли место — растения не стоит ----
    {
        const settlement::GatherPlant& p = left[1];
        world.setVoxel(p.cell.x, p.cell.y - 1, p.cell.z, world::AIR);
        check(!g.ripeAt(p, NOW), "земля под растением вскопана — не рвут");
        const settlement::GatherPlant& q = left[2];
        world.setVoxel(q.cell.x, q.cell.y, q.cell.z, world::STONE);
        check(!g.ripeAt(q, NOW), "место растения занято — не рвут");
    }
    // ---- Сорвал игрок — житель видит то же ----
    {
        const settlement::GatherPlant& p = left[3];
        u8 was = 0;
        check(world.editFlora(p.cell.x, p.cell.y, p.cell.z, p.kind, items::plantAfterPick(p.kind, p.variant),
                              300.0, &was) &&
                  !g.ripeAt(p, NOW + 100.0) && g.ripeAt(p, NOW + 300.0),
              "сорванное игроком жители не рвут, пока не отрастёт");
    }
    // ---- Отросло раньше «сейчас» — хранилище держит правку у колодца ----
    {
        const settlement::GatherPlant& p = left[4];
        const usize mods = deltas.totalFloraMods();
        u8 var = 0;
        check(g.pick(p, NOW - 100.0) && deltas.totalFloraMods() == mods + 1 &&
                  builtVariant(world, p.cell, p.kind, var) && var == p.variant,
              "сорвано в прошлые сутки догона: правка держится, а в мире растение уже отросло");
        check(!g.ripeAt(p, NOW - 200.0) && g.ripeAt(p, NOW - 100.0),
              "сутки догона до срока его спелым не видят, к сроку — спело");
        std::vector<save::FloraRegrowth> due;
        deltas.regrow(NOW + 1.0, due);
        check(deltas.totalFloraMods() == mods + 1 && !g.ripeAt(p, NOW - 200.0),
              "часы ушли — правка у колодца держится");
        g.settle(*s, NOW - 150.0);
        check(deltas.totalFloraMods() == mods + 1, "поселение прожило сутки не до срока — держится");
        g.settle(*s, NOW - 100.0);
        check(deltas.totalFloraMods() == mods && g.ripeAt(p, NOW - 200.0),
              "прожило до срока — правка отпущена");
        deltas.setClock(NOW);
    }
    // ---- Сорванное игроком у колодца — держится после срока, вдали — нет ----
    {
        const settlement::GatherPlant& p = left[3];   // сорвано игроком выше, отрастёт к NOW + 300
        const usize mods = deltas.totalFloraMods();
        std::vector<save::FloraRegrowth> due;
        deltas.regrow(NOW + 301.0, due);
        bool shown = false;
        for (const save::FloraRegrowth& r : due)
            shown = shown || (r.wx == p.cell.x && r.y == p.cell.y && r.wz == p.cell.z);
        check(shown && deltas.totalFloraMods() == mods && !g.ripeAt(p, NOW + 200.0) &&
                  g.ripeAt(p, NOW + 300.0),
              "отросло — в мире встаёт, а для суток поселения правка держится до своего часа");
        // Посреди супер-чанка у его дальнего края: колодец любой деревни
        // (в 32…95 блоках от угла своего супер-чанка) — дальше радиуса сбора.
        const glm::ivec3 wild{ 7 * 256 + 200, 64, 7 * 256 + 200 };
        deltas.recordFlora(wild.x, wild.y, wild.z, (u8)world::FloraKind::Grass, world::FLORA_GONE, 0, 10.0);
        const usize withWild = deltas.totalFloraMods();
        deltas.regrow(NOW + 320.0, due);
        check(deltas.totalFloraMods() + 1 == withWild, "вдали от колодцев отросшее забывается, как прежде");
        g.settle(*s, NOW + 400.0);
        deltas.setClock(NOW);
    }

    // ---- Догон одним вызовом = по суткам с часами мира и с сохранением посреди ----
    //
    // Деревня — настоящая, со своим колодцем: после загрузки мост мира
    // ещё не считал её растений и узнаёт колодец по генератору
    // (WorldGather::keeps), как в игре.
    {
        settlement::Settlements farStore;
        farStore.setTime(MIDNIGHT);
        settlement::Settlement far;
        bool found = false;
        for (i32 sz = -24; sz <= -12 && !found; ++sz)
            for (i32 sx = -24; sx <= -12 && !found; ++sx) {
                settlement::Settlement* v = farStore.at(world.generator(), sx, sz, SEED);
                if (!v || settlement::gatherersOf(*v) == 0) continue;
                std::vector<settlement::GatherPlant> pl;
                npc::WorldGather::collect(world, *v, pl);
                if (pl.empty()) continue;
                far = *v;
                found = true;
            }
        check(found, "настоящая дальняя деревня, у колодца которой есть что рвать");
        if (found) {
            clearGathered(far);
            constexpr u32 D = 24;
            const f64 T0 = MIDNIGHT;   // поселение — на этой полуночи
            const f64 END = T0 + (f64)D * DAY;
            std::vector<save::FloraRegrowth> due;

            // A — одним вызовом: часы мира уже в конце.
            save::WorldDeltaStore storeA;
            npc::WorldGather gA;
            gA.attach(&world, &storeA);
            storeA.regrow(END, due);
            settlement::Settlement a = far;
            settlement::advance(a, END, &gA);

            // B — по суткам: каждую полночь часы мира, отрастание, сутки.
            // C — то же, но посреди сохранено и прочитано заново: часы — из
            // сохранения, мост мира — новый, подключён до первого
            // отрастания (как в игре: NpcSpawner::attachWorld до regrow).
            save::WorldDeltaStore storeB, storeC;
            npc::WorldGather gB, gC;
            gB.attach(&world, &storeB);
            settlement::Settlement b = far, c = far;
            bool cMoved = false, cSame = true;
            u32 cDays = 0, heldSeen = 0;
            std::vector<settlement::GatherPlant> plants;
            npc::WorldGather::collect(world, far, plants);
            // Правки у колодца в двух хранилищах — те же: что сорвано и до
            // какого часа, и удерживаемые после срока.
            auto sameMods = [&](const save::WorldDeltaStore& x, const save::WorldDeltaStore& y, f64 t) {
                bool same = true;
                for (const settlement::GatherPlant& p : plants) {
                    u8 vx = 0, vy = 0;
                    f64 ux = 0.0, uy = 0.0;
                    const bool hx = x.floraModAt(p.cell.x, p.cell.y, p.cell.z, (u8)p.kind, vx, ux);
                    const bool hy = y.floraModAt(p.cell.x, p.cell.y, p.cell.z, (u8)p.kind, vy, uy);
                    same = same && hx == hy && (!hx || (vx == vy && ux == uy));
                    if (hx && ux <= t) ++heldSeen;
                }
                return same;
            };
            for (u32 d = 1; d <= D; ++d) {
                const f64 t = T0 + (f64)d * DAY;
                storeB.regrow(t, due);
                if (d > D / 2) {
                    // Отрастание после загрузки — до суток: держит ли
                    // новый мост мира то, что держало хранилище без неё.
                    storeC.regrow(t, due);
                    cSame = cSame && sameMods(storeB, storeC, t);
                }
                settlement::advance(b, t, &gB);
                if (d == D / 2) {
                    save::ByteWriter w;
                    storeB.write(w);
                    save::ByteReader r(w.data());
                    cMoved = storeC.read(r);
                    storeC.setClock(t);
                    c = b;
                    gC.attach(&world, &storeC);
                } else if (d > D / 2) {
                    settlement::advance(c, t, &gC);
                    // После каждых суток — то же, что без сохранения.
                    save::ByteWriter wb, wc;
                    storeB.write(wb);
                    storeC.write(wc);
                    cSame = cSame && wb.data() == wc.data() && sameSettlement(b, c);
                    ++cDays;
                }
            }
            save::ByteWriter wa, wb;
            storeA.write(wa);
            storeB.write(wb);
            u32 picked = 0;
            for (u16 id : items::gathering().berry) picked += a.stockOf(id);
            for (u16 id : items::gathering().flower) picked += a.stockOf(id);
            picked += a.stockOf(v.fiber);
            char m2[220];
            std::snprintf(m2, sizeof(m2), "%u суток: в руках деревни %u, правок в хранилище %zu", D, picked,
                          storeA.totalFloraMods());
            check(picked > 0 && storeA.totalFloraMods() > 0, m2);
            check(sameSettlement(a, b) && wa.data() == wb.data(),
                  "одним вызовом — то же, что по суткам с часами мира: склад и правки");
            std::snprintf(m2, sizeof(m2),
                          "и с сохранением посреди догона — после каждого отрастания и суток то же "
                          "(удерживаемых после срока встречено %u)", heldSeen);
            check(cMoved && cDays == D - D / 2 && cSame && heldSeen > 0, m2);
        }
    }

    // ---- Непостроенный чанк: правка ждёт его ----
    {
        settlement::Settlement far = *s;
        const std::vector<settlement::GatherPlant>* fp = nullptr;
        glm::ivec2 at{ 0 };
        for (i32 k = 0; k < 16 && !fp; ++k) {
            at = { 4000 + k * 96, 4000 };
            far.id = settlement::settlementId(s->sx + 40 + k, s->sz + 40);
            far.site.center = { at.x, world.generator().reliefHeight(at.x, at.y), at.y };
            fp = g.plantsOf(far);
        }
        check(fp && !world.isReadyAt(at.x, at.y), "у дальнего колодца растения есть, а мир там не построен");
        if (fp) {
            const settlement::GatherPlant p = fp->front();
            const usize mods = deltas.totalFloraMods();
            check(g.pick(p, NOW + 2.0 * DAY) && deltas.totalFloraMods() == mods + 1 && !g.ripeAt(p, NOW + DAY),
                  "сорвано в непостроенном чанке — правка в хранилище");
            const bool farReady = buildWorldAt(world, (f32)at.x + 0.5f, (f32)at.y + 0.5f);
            u8 var = 0;
            check(farReady && builtVariant(world, p.cell, p.kind, var) &&
                      var == items::plantAfterPick(p.kind, p.variant),
                  "чанк построен — растение в нём сорвано");
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Житель рвёт настоящее растение (3.4.14, шаг 8)
// ------------------------------------------------------------
void testNpcGathers() {
    group("npc: утром житель рвёт те растения, что и полночь, и несёт домой");

    world::blocks();
    items::items();
    npc::npcRegistry();

    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    const f32 TOD = 0.5f * (world::DayCycle::DAWN + settlement::WORK_FROM);
    const items::GatheringDef::Villagers& v = items::gathering().villagers;

    jobs::gJobs.start(2);
    world::ChunkManager world(SEED, 2);
    save::WorldDeltaStore deltas;
    deltas.attach(world);
    const bool ready = buildWorldAt(world, 8.f, 8.f);
    check(ready, "мир построен");
    if (!ready) { jobs::gJobs.stop(); return; }

    settlement::Settlements store;
    const f64 MORNING = 2.0 * DAY + (f64)TOD * DAY;
    store.setTime(MORNING);
    settlement::Settlement* s = gatherVillage(store, world.generator(), SEED);
    check(s != nullptr, "деревня нашлась");
    if (!s) { jobs::gJobs.stop(); return; }
    clearGathered(*s);
    s->site.center = { 8, world.generator().reliefHeight(8, 8), 8 };
    npc::WorldGather g;
    g.attach(&world, &deltas);
    store.setGatherWorld(&g);
    deltas.setClock(MORNING);

    // Сборщик этого утра — по наряду поселения; цель — первая в очереди.
    const settlement::Resident* picker = nullptr;
    glm::vec3 well{ 0.f };
    u64 gday = 0;
    for (const auto& r : s->residents)
        if (!picker && r.alive && !npc::npcRegistry().get(r.npcType).defender &&
            store.gatherOrder(s->id, r.key, well, gday))
            picker = &r;
    settlement::GatherPlant target;
    check(picker != nullptr && store.gatherTarget(s->id, target), "утром сборщик есть, и цель для него");
    if (!picker) { jobs::gJobs.stop(); return; }

    const glm::vec3 home{ 12.5f, (f32)world.generator().reliefHeight(12, 8) + 1.f, 8.5f };
    ecs::Registry reg;
    reg.setService(&store);
    const ecs::Entity e = npc::spawnNpc(world, reg, picker->npcType, home, picker->key);
    check(e.valid(), "сборщик поставлен у колодца");
    if (!e.valid()) { jobs::gJobs.stop(); return; }
    if (auto* tag = reg.get<npc::NpcTag>(e)) tag->home = s->id;

    world::DayCycle day;
    day.reset(TOD, 2);

    const glm::vec3 nowhere{ 500.f, 70.f, 500.f };
    bool went = false, carried = false, back = false;
    glm::ivec3 first{ 0 };
    world::FloraKind firstKind{};
    const f32 dt = 1.f / 60.f;
    for (f32 t = 0.f; t < 150.f && !back; t += dt) {
        npc::updateNpcs(world, reg, sim::one({ ecs::Entity{}, nowhere }), day, dt);
        const auto* ai = reg.get<npc::NpcAI>(e);
        if (!ai) break;
        if (ai->gathering && !went) {
            went = true;
            first = ai->plantCell;
            firstKind = (world::FloraKind)ai->plantKind;
        }
        carried = carried || !picker->carrying.empty();
        back = went && s->gathered > 0 && ai->state == npc::NpcAI::Idle;
    }

    check(went && first == target.cell && firstKind == target.kind,
          "утром житель пошёл к первому растению в порядке суток — как у полуночи");
    u8 variant = 0;
    check(builtVariant(world, first, firstKind, variant) && !items::plantPickable(firstKind, variant),
          "растение сорвано по-настоящему");
    char m[200];
    std::snprintf(m, sizeof(m), "сорвал %u из %u за выход, правок в хранилище %zu", s->gathered, v.plants,
                  deltas.totalFloraMods());
    check(s->gathered >= 1 && s->gathered <= v.plants && carried && deltas.totalFloraMods() == s->gathered, m);
    std::set<u16> kinds{ v.fiber };
    for (u16 f : items::gathering().flower) kinds.insert(f);
    for (u16 b : items::gathering().berry) kinds.insert(b);
    i64 brought = 0;
    for (u16 id : kinds) brought += (i64)s->stockOf(id);
    check(back && picker->carrying.empty() && brought > 0, "вернулся и сдал сорванное на склад");

    // Полночь: сорванное на глазах второй раз не берётся.
    const u32 seen = s->gathered;
    const usize mods = deltas.totalFloraMods();
    deltas.setClock(3.0 * DAY + 1.0);
    settlement::advance(*s, 3.0 * DAY + 1.0, &g);
    const u32 want = settlement::gatherersOf(*s) * v.plants;
    std::snprintf(m, sizeof(m), "полночь добрала %zu (норма %u, на глазах %u)", deltas.totalFloraMods() - mods,
                  want, seen);
    check(deltas.totalFloraMods() - mods == want - seen, m);
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Распорядок дня и реакции жителей (этап 3, шаг 3.10)
// ------------------------------------------------------------
//
// Деревня должна читаться со стороны: днём работают (3.8), вечером
// сходятся у колодца, ночью по домам. И отвечать на то, что случилось:
// убитый сосед запирает деревню по домам, дурная слава игрока заставляет
// отступать того, кому драться нечем.
//
// Площадка плоская, а колодец и дома перенесены на неё: проверяется
// распорядок, а не умение обойти чужой дом. Деревня — настоящая,
// со своим складом и журналом.
void testVillagerRoutine() {
    group("жители: распорядок дня и реакции");

    world::blocks();
    items::items();
    npc::npcRegistry();

    // ---- 1. Распорядок — по часам, которые уже есть в игре ----
    //
    // Своих границ у распорядка быть не должно: разойдись они с
    // рабочими часами поселения — и житель уходит с поля, пока догон
    // считает его работающим.
    using npc::Daypart;
    constexpr f32 EPS = 1e-4f;
    check(npc::daypartOf(0.f) == Daypart::Sleep, "в полночь житель спит");
    check(npc::daypartOf(world::DayCycle::DAWN - EPS) == Daypart::Sleep &&
          npc::daypartOf(world::DayCycle::DAWN) == Daypart::Morning,
          "утро начинается с рассветом — тем же, что у неба");
    check(npc::daypartOf(settlement::WORK_FROM - EPS) == Daypart::Morning &&
          npc::daypartOf(settlement::WORK_FROM) == Daypart::Work,
          "работа — ровно в рабочие часы поселения");
    check(npc::daypartOf(settlement::WORK_TO - EPS) == Daypart::Work &&
          npc::daypartOf(settlement::WORK_TO) == Daypart::Evening,
          "вечер начинается, когда поселение больше не даёт приказов");
    check(npc::daypartOf(world::DayCycle::DUSK - EPS) == Daypart::Evening &&
          npc::daypartOf(world::DayCycle::DUSK) == Daypart::Sleep,
          "и кончается закатом — тем же, что у неба");

    // ---- Площадка ----
    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;

    jobs::gJobs.start(2);
    world::ChunkManager world(SEED, 2);
    bool ready = loadUntilReady(world, { 8.f, 70.f, 8.f }, 8, 8);
    check(ready, "мир построен");
    if (!ready) { jobs::gJobs.stop(); return; }

    const i32 F = world.generator().reliefHeight(8, 8) + 6;
    for (i32 z = -30; z <= 30; ++z)
        for (i32 x = -30; x <= 30; ++x) {
            world.setVoxel(x, F - 1, z, world::STONE);
            for (i32 y = F; y < F + 6; ++y) world.setVoxel(x, y, z, world::AIR);
        }

    settlement::Settlements store;
    store.setTime(2.0 * DAY + 0.72 * DAY);          // вечер вторых суток
    settlement::Settlement* s = nullptr;
    for (i32 sz = -8; sz <= 8 && !s; ++sz)
        for (i32 sx = -8; sx <= 8 && !s; ++sx)
            if (settlement::Settlement* t = store.at(world.generator(), sx, sz, SEED);
                t && t->alive() >= 6) s = t;
    check(s != nullptr, "деревня нашлась");
    if (!s) { jobs::gJobs.stop(); return; }

    // Колодец и дома — на площадку. Дома в кольце радиусом 14: до
    // колодца идти, но недолго, как в настоящей деревне.
    const glm::vec3 well{ 0.5f, (f32)F, 0.5f };
    s->site.center = { 0, F - 1, 0 };
    usize placed = 0;
    for (settlement::Resident& r : s->residents) {
        if (!r.alive) continue;
        const f32 a = 6.28318f * (f32)placed / 8.f;
        r.home = { 0.5f + std::cos(a) * 14.f, (f32)F, 0.5f + std::sin(a) * 14.f };
        if (++placed == 8) break;
    }

    ecs::Registry reg;
    reg.setService(&store);

    struct Body { ecs::Entity e; u64 key; bool defender; glm::vec3 home; };
    std::vector<Body> bodies;
    for (const settlement::Resident& r : s->residents) {
        if (!r.alive || bodies.size() == placed) continue;
        const ecs::Entity e = npc::spawnNpc(world, reg, r.npcType, r.home, r.key);
        if (!e.valid()) continue;
        if (auto* tag = reg.get<npc::NpcTag>(e)) tag->home = s->id;
        bodies.push_back({ e, r.key, npc::npcRegistry().get(r.npcType).defender, r.home });
    }
    check(bodies.size() >= 5, "жители на площадке");
    if (bodies.size() < 5) { jobs::gJobs.stop(); return; }

    const glm::vec3 nowhere{ 500.f, (f32)F, 500.f };
    const f32 dt = 1.f / 60.f;
    world::DayCycle day;
    auto pump = [&](f32 seconds, const sim::ParticipantView& who) {
        for (f32 t = 0.f; t < seconds; t += dt) {
            day.tick(dt);
            store.setTime(day.worldSeconds());
            npc::updateNpcs(world, reg, sim::one(who), day, dt);
        }
    };
    auto distTo = [&](const Body& b, const glm::vec3& at) {
        const auto* tf = reg.get<ecs::Transform>(b.e);
        if (!tf) return 1e9f;
        glm::vec3 d = tf->position - at;
        d.y = 0.f;
        return glm::length(d);
    };
    auto atWell = [&] {
        usize n = 0;
        for (const Body& b : bodies)
            if (!b.defender && distTo(b, well) <= npc::REST_RING_MAX + 1.5f) ++n;
        return n;
    };
    auto atHome = [&] {
        usize n = 0;
        for (const Body& b : bodies)
            if (!b.defender && distTo(b, b.home) <= 2.f) ++n;
        return n;
    };
    auto sleeping = [&] {
        usize n = 0;
        for (const Body& b : bodies) {
            const auto* ai = reg.get<npc::NpcAI>(b.e);
            if (ai && !b.defender && ai->state == npc::NpcAI::Sleep) ++n;
        }
        return n;
    };
    const usize civil = [&] {
        usize n = 0;
        for (const Body& b : bodies) if (!b.defender) ++n;
        return n;
    }();

    // ---- 2. Вечер: сходятся у колодца ----
    day.reset(0.71f, 2);
    store.setTime(day.worldSeconds());
    check(atWell() == 0, "перед вечером у колодца никого");
    pump(40.f, { ecs::Entity{}, nowhere });
    const usize gathered = atWell();
    char m[200];
    std::snprintf(m, sizeof(m), "мирных жителей %zu, вечером у колодца %zu",
                  civil, gathered);
    check(true, m);
    check(gathered >= 3, "вечером жители сходятся к колодцу");

    // Защитник к колодцу не идёт: деревню сторожат, а не празднуют.
    {
        usize guardsAtWell = 0, guards = 0;
        for (const Body& b : bodies)
            if (b.defender) { ++guards; if (distTo(b, well) <= npc::REST_RING_MAX + 1.5f) ++guardsAtWell; }
        check(guards == 0 || guardsAtWell == 0, "стража на сбор не ходит");
    }

    // ---- 3. Ночь: по домам ----
    day.reset(world::DayCycle::DUSK + 0.01f, 2);
    store.setTime(day.worldSeconds());
    pump(60.f, { ecs::Entity{}, nowhere });
    std::snprintf(m, sizeof(m), "ночью дома %zu из %zu, спят %zu",
                  atHome(), civil, sleeping());
    check(true, m);
    check(atHome() >= 3 && sleeping() >= 3, "ночью жители возвращаются домой и спят");
    {
        // Спящий стоит, а не топчется.
        f32 fastest = 0.f;
        for (const Body& b : bodies) {
            const auto* ai = reg.get<npc::NpcAI>(b.e);
            const auto* v = reg.get<ecs::Velocity>(b.e);
            if (!ai || !v || ai->state != npc::NpcAI::Sleep) continue;
            fastest = std::max(fastest, glm::length(glm::vec2(v->linear.x, v->linear.z)));
        }
        check(fastest < 0.5f, "и ночью стоят, а не бродят в темноте");
    }
    // Стража ночью не спит.
    {
        usize asleep = 0, guards = 0;
        for (const Body& b : bodies) {
            if (!b.defender) continue;
            ++guards;
            const auto* ai = reg.get<npc::NpcAI>(b.e);
            if (ai && ai->state == npc::NpcAI::Sleep) ++asleep;
        }
        check(guards == 0 || asleep == 0, "а караул не спит");
    }

    // ---- 4. Убитый сосед: вечером не до сборов ----
    {
        // Снова вечер, и снова у колодца: тревога застаёт сбор. Заодно
        // проверяется, что из ночи в вечер житель выходит: условие
        // «дома» у сна — то же, по которому он туда ушёл, а не «не утро
        // и не день».
        day.reset(0.71f, 2);
        store.setTime(day.worldSeconds());
        pump(40.f, { ecs::Entity{}, nowhere });
        check(atWell() >= 3, "вечер второго дня — жители опять у колодца");

        const ecs::Entity killer = reg.create();
        const u64 victim = bodies.back().key;
        check(store.markDead(s->id, victim, reg.stableId(killer)),
              "смерть жителя записана");
        check(store.alarmed(s->id, npc::ALARM_DAYS), "деревня настороже");

        // Убили, когда все уже у колодца: сбор кончается, не дожидаясь
        // темноты, — и больше не начинается.
        pump(25.f, { ecs::Entity{}, nowhere });
        std::snprintf(m, sizeof(m), "в тревоге у колодца %zu, дома %zu, спят %zu",
                      atWell(), atHome(), sleeping());
        check(true, m);
        check(atWell() == 0, "после убийства вечерний сбор расходится");
        check(sleeping() >= 3, "жители уходят по домам");

        for (const Body& b : bodies) {
            if (auto* ai = reg.get<npc::NpcAI>(b.e)) {
                ai->state = npc::NpcAI::Idle;
                ai->stateTime = 0.f;
                ai->settled = false;
            }
            if (auto* tf = reg.get<ecs::Transform>(b.e)) tf->position = b.home;
        }
        pump(40.f, { ecs::Entity{}, nowhere });
        check(atWell() == 0, "и назавтра вечером сборов нет");

        // Через ALARM_DAYS суток тревога отпускает.
        store.setTime(day.worldSeconds() + (f64)npc::ALARM_DAYS * DAY);
        check(!store.alarmed(s->id, npc::ALARM_DAYS),
              "а через двое суток деревня успокаивается");
        store.setTime(day.worldSeconds());
    }

    // ---- 4б. Горе и стража под угрозой ----
    //
    // Друг убитого горюет дольше деревни (settlement/memory.h): тревога
    // прошла, все снова у колодца, а он вечером дома. Стража под
    // угрозой держит околицу (npc::guardPost).
    {
        auto bodyOf = [&](u64 key) -> const Body* {
            for (const Body& b : bodies) if (b.key == key && !b.defender) return &b;
            return nullptr;
        };
        const Body* mourner = nullptr;
        u64 victim2 = 0;
        for (const auto& [x, y] : s->friends) {
            const settlement::Resident* rx = s->resident(x);
            const settlement::Resident* ry = s->resident(y);
            if (!rx || !ry || !rx->alive || !ry->alive) continue;
            if (bodyOf(x) && bodyOf(y)) { mourner = bodyOf(x); victim2 = y; break; }
        }
        std::vector<f32> guardsBefore;
        for (const Body& b : bodies) if (b.defender) guardsBefore.push_back(distTo(b, well));
        // Зерно проверки выбрано так, что есть и пара друзей на
        // площадке, и стража: иначе раздел прошёл бы впустую.
        check(mourner != nullptr, "на площадке есть пара друзей");
        check(!guardsBefore.empty(), "и стража");
        if (mourner) {
            check(store.markDead(s->id, victim2), "убит второй житель — у него на площадке друг");
            const u64 today = settlement::dayOf(store.time());
            // Вечер через ALARM_DAYS суток: тревога прошла, горе — нет.
            day.reset(0.71f, (u32)(today + npc::ALARM_DAYS));
            store.setTime(day.worldSeconds());
            for (const Body& b : bodies) {
                if (auto* ai = reg.get<npc::NpcAI>(b.e)) {
                    ai->state = npc::NpcAI::Idle;
                    ai->stateTime = 0.f;
                    ai->settled = false;
                }
                if (auto* tf = reg.get<ecs::Transform>(b.e)) tf->position = b.home;
            }
            check(!store.alarmed(s->id, npc::ALARM_DAYS) && settlement::grieves(store, s->id, mourner->key),
                  "тревога прошла, а друг убитого ещё горюет");
            pump(40.f, { ecs::Entity{}, nowhere });
            const auto* ai = reg.get<npc::NpcAI>(mourner->e);
            std::snprintf(m, sizeof(m), "вечер после тревоги: у колодца %zu, друг убитого — %s",
                          atWell(), ai && ai->state == npc::NpcAI::Sleep ? "дома" : "не дома");
            check(true, m);
            check(atWell() >= 2 && ai && ai->state == npc::NpcAI::Sleep && distTo(*mourner, well) > 8.f,
                  "деревня снова у колодца, а друг убитого вечером дома");

            // Двое убитых за несколько суток — угроза «сильно»: стража
            // держит околицу, дальше от колодца, чем её места.
            const settlement::Situation sit = settlement::situationOf(*s, &world.generator());
            {
                f32 before = 0.f, after = 0.f;
                for (f32 d : guardsBefore) before += d;
                usize n = 0;
                for (const Body& b : bodies) if (b.defender) { after += distTo(b, well); ++n; }
                before /= (f32)std::max<usize>(1, guardsBefore.size());
                after /= (f32)std::max<usize>(1, n);
                std::snprintf(m, sizeof(m), "угроза %s %u: стража от колодца %.1f → %.1f",
                              settlement::threatName(sit.threat), (unsigned)sit.threatLevel, before, after);
                check(true, m);
                check(sit.threatLevel >= 2 && after > before + 2.f, "под угрозой стража держит околицу");
            }
        }
        store.setTime(day.worldSeconds());
    }

    // ---- 5. Дурная слава: житель отступает ----
    {
        const ecs::Entity rogue = reg.create();
        // Не раздатчик заданий: тот при «Враждебны» говорит ради
        // искупления и не отходит (SETL-001), — и не защитник. Среди
        // заселённых такого может не быть (первыми идут роли): тогда
        // селянин у дома первого.
        const Body* pick = nullptr;
        for (const Body& b : bodies)
            if (const auto* t = reg.get<npc::NpcTag>(b.e); t && !npc::givesQuests(t->id) && !b.defender) {
                pick = &b;
                break;
            }
        Body plain{};
        if (!pick) {
            const glm::vec3 home = bodies.front().home + glm::vec3(0.f, 0.f, 3.f);
            plain = { npc::spawnNpc(world, reg, npc::NPC_VILLAGER, home, 0x5E1F0ull), 0x5E1F0ull, false, home };
            if (auto* tag = reg.get<npc::NpcTag>(plain.e)) tag->home = s->id;
            pick = &plain;
        }
        const Body& near = *pick;
        ecs::Transform tf;
        tf.position = near.home + glm::vec3(1.5f, 0.f, 0.f);
        reg.add(rogue, tf);
        reg.add(rogue, ecs::Velocity{});
        reg.add(rogue, ecs::Health{});
        factions::Reputation rep;
        rep.values[(u8)factions::FactionId::Villagers] = -700;   // Hostile
        reg.add(rogue, rep);
        check(factions::modifiersFor(rep.tier(factions::FactionId::Villagers)).talksToPlayer
                  == false,
              "с таким игроком жители уже не разговаривают");

        // Утро: ни сна, ни работы — чтобы мерить именно отступление.
        day.reset(world::DayCycle::DAWN + 0.01f, 2);
        store.setTime(day.worldSeconds());
        if (auto* ai = reg.get<npc::NpcAI>(near.e)) {
            ai->state = npc::NpcAI::Idle;
            ai->stateTime = 0.f;
            ai->settled = false;
        }
        if (auto* tf2 = reg.get<ecs::Transform>(near.e)) tf2->position = near.home;
        const glm::vec3 rogueAt = tf.position;
        const f32 before = distTo(near, rogueAt);
        pump(12.f, { rogue, rogueAt });
        const f32 after = distTo(near, rogueAt);
        std::snprintf(m, sizeof(m), "было %.1f м, стало %.1f м", (double)before, (double)after);
        check(true, m);
        check(after > before + 2.f, "от ненавистного житель отходит");
        check(after >= npc::SHUN_DISTANCE - 1.5f && after < npc::SHUN_DISTANCE + 4.f,
              "отходит ровно на дистанцию и останавливается, а не убегает");
        // Отошёл и ждёт: домой, к порогу которого тот встал, не
        // возвращается, пока он там стоит.
        f32 speed = 0.f;
        if (const auto* v = reg.get<ecs::Velocity>(near.e))
            speed = glm::length(glm::vec2(v->linear.x, v->linear.z));
        check(speed < 0.5f, "и стои́т, а не мечется между домом и ним");

        // Раздатчик заданий при «Враждебны» у своей фракции не
        // отходит: он говорит ради искупления (SETL-001), и гнаться за
        // ним незачем (проверяющий, 31 октября 2026). Покой ему держим
        // каждый кадр: от покоя житель уходит прогуляться в случайную
        // сторону, и шаг прогулки не спутать с отходом — сам отход идёт
        // в покое и от его длины не зависит.
        const glm::vec3 deskAt = near.home + glm::vec3(0.f, 0.f, -3.f);
        const ecs::Entity giver = npc::spawnNpc(world, reg, npc::NPC_TRADER, deskAt, 0x5E1F1ull);
        if (auto* tag = reg.get<npc::NpcTag>(giver)) tag->home = s->id;
        const factions::FactionId gf = npc::npcRegistry().get(npc::NPC_TRADER).faction;
        auto* rrep = reg.get<factions::Reputation>(rogue);
        rrep->values[(u8)gf] = -700;
        check(npc::givesQuests(npc::NPC_TRADER) &&
                  rrep->tier(gf) == factions::ReputationTier::Hostile,
              "торговец даёт задания, и у его фракции игрок — «Враждебны»");
        // Простой житель при тех же «Враждебны» у своей фракции — с
        // другой стороны от игрока, на том же расстоянии: он отходит, —
        // так проверка видит отход и отличает ровно раздатчика.
        const glm::vec3 sideAt = near.home + glm::vec3(0.f, 0.f, 3.f);
        const ecs::Entity plainOne = npc::spawnNpc(world, reg, npc::NPC_VILLAGER, sideAt, 0x5E1F2ull);
        if (auto* tag = reg.get<npc::NpcTag>(plainOne)) tag->home = s->id;
        auto distOf = [&](ecs::Entity who) {
            const glm::vec3 g = reg.get<ecs::Transform>(who)->position;
            return glm::length(glm::vec2(g.x - rogueAt.x, g.z - rogueAt.z));
        };
        auto* gai = reg.get<npc::NpcAI>(giver);
        auto* pai = reg.get<npc::NpcAI>(plainOne);
        check(gai && pai && reg.get<ecs::Transform>(giver) && reg.get<ecs::Transform>(plainOne),
              "торговец и простой житель поставлены");
        if (gai && pai && reg.get<ecs::Transform>(giver) && reg.get<ecs::Transform>(plainOne)) {
            for (npc::NpcAI* a : { gai, pai }) {
                a->state = npc::NpcAI::Idle;
                a->settled = false;
            }
            gai->homePos = reg.get<ecs::Transform>(giver)->position;
            pai->homePos = reg.get<ecs::Transform>(plainOne)->position;
            const f32 gBefore = distOf(giver), pBefore = distOf(plainOne);
            for (f32 t = 0.f; t < 12.f; t += dt) {
                gai->stateTime = 0.f;
                pai->stateTime = 0.f;
                pump(dt, { rogue, rogueAt });
            }
            const f32 gAfter = distOf(giver), pAfter = distOf(plainOne);
            std::snprintf(m, sizeof(m), "при «Враждебны»: торговец %.1f → %.1f м, простой житель %.1f → %.1f м",
                          (double)gBefore, (double)gAfter, (double)pBefore, (double)pAfter);
            check(true, m);
            check(gBefore < npc::SHUN_DISTANCE - 1.5f && gAfter < gBefore + 0.5f,
                  "раздатчик при «Враждебны» не отходит — ждёт искупления");
            check(pBefore < npc::SHUN_DISTANCE - 1.5f && pAfter >= npc::SHUN_DISTANCE - 1.5f,
                  "а простой житель при тех же «Враждебны» отходит: проверка видит отход");
        }
    }

    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Материализация и агрегация (этап 3, шаг 3.9)
// ------------------------------------------------------------
//
// Население ↔ особи и склад ↔ предметы в руках — без дублей и потерь.
// Груз работника — в записи жителя: донёс — на склад, ушёл из виду или
// наступила полночь — тоже на склад, убили по дороге — на землю
// настоящими предметами.
void testSettlementCargo() {
    group("поселение: груз в руках — без дублей и потерь");

    world::blocks();
    items::items();
    npc::npcRegistry();

    using settlement::Profession;
    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    world::TerrainGenerator gen(SEED);

    settlement::Settlements store;
    store.setTime(3.0 * DAY + 0.5 * DAY);
    settlement::Settlement* s = nullptr;
    for (i32 sz = -8; sz <= 8 && !s; ++sz)
        for (i32 sx = -8; sx <= 8 && !s; ++sx)
            if (settlement::Settlement* t = store.at(gen, sx, sz, SEED);
                t && t->count(Profession::Farmer) >= 2) s = t;
    check(s != nullptr, "деревня нашлась");
    if (!s) return;
    const u16 BREAD = items::ITEM_BREAD;
    s->take(BREAD, s->stockOf(BREAD));
    s->put(BREAD, 10);
    s->take(items::ITEM_APPLE, s->stockOf(items::ITEM_APPLE));
    s->put(items::ITEM_MEAT_RAW, 500);

    std::vector<const settlement::Resident*> farmers;
    for (const auto& r : s->residents) if (r.job == Profession::Farmer) farmers.push_back(&r);

    // ---- Груз уходит из виду и приходит к полуночи ----
    const settlement::Settlement before = *s;
    check(store.pickUp(s->id, farmers[0]->key), "первый отработал, хлеб в руках");
    settlement::Settlement a = *s, b = before;
    settlement::advance(a, 4.0 * DAY + 1.0);
    settlement::advance(b, 4.0 * DAY + 1.0);
    check(farmers[0]->carrying.size() > 0 && a.resident(farmers[0]->key)->carrying.empty() &&
              a.stockOf(BREAD) == b.stockOf(BREAD),
          "не донёс до полуночи — к утру груз на складе, и сутки те же");

    // ---- Груз переживает сохранение ----
    save::ByteWriter w;
    store.write(w);
    settlement::Settlements loaded;
    save::ByteReader rd(w.data());
    loaded.setTime(store.time());
    settlement::Settlement* l = loaded.read(rd) ? loaded.at(gen, s->sx, s->sz, SEED) : nullptr;
    check(l && l->resident(farmers[0]->key)->carrying.size() == farmers[0]->carrying.size() &&
              loaded.deliver(l->id, farmers[0]->key) && l->stockOf(BREAD) == 10 && l->heldOf(BREAD) == 16,
          "груз в руках сохранился и после загрузки сдаётся — на завтра");
    {
        // Сданное днём переживает сохранение: полночь после загрузки
        // выложит его, а не потеряет.
        save::ByteWriter w2;
        loaded.write(w2);
        settlement::Settlements again;
        save::ByteReader rd2(w2.data());
        again.setTime(loaded.time());
        settlement::Settlement* g = again.read(rd2) ? again.at(gen, s->sx, s->sz, SEED) : nullptr;
        check(g && g->stockOf(BREAD) == 10 && g->heldOf(BREAD) == 16 &&
                  !g->resident(farmers[0]->key)->brought.empty(),
              "сданное днём сохранилось");
    }

    // ---- Убили по дороге — груз отдаётся на землю, склад его не видит ----
    check(store.pickUp(s->id, farmers[1]->key), "второй отработал");
    // На землю — груз и личный запас вместе (3.2.9).
    const std::vector<settlement::Stock> ownBefore = farmers[1]->own;
    u32 ownCount = 0;
    for (const auto& g : ownBefore) ownCount += g.count;
    const std::vector<settlement::Stock> dropped = store.dropCarried(s->id, farmers[1]->key);
    u32 got = 0;
    for (const auto& g : dropped) got += g.count;
    check(got == 8 + ownCount && farmers[1]->carrying.empty() && farmers[1]->own.empty() &&
              !store.deliver(s->id, farmers[1]->key),
          "груз и личный запас убитого — на землю, у жителя их больше нет, сдавать нечего");
    // Сравнить только груз: личный запас — как был, ест он его так же.
    settlement::Settlement c = *s;
    c.resident(farmers[1]->key)->own = ownBefore;
    settlement::advance(c, 4.0 * DAY + 1.0);
    check(c.stockOf(BREAD) + 6 == a.stockOf(BREAD),
          "и полночь его не возвращает: хлеб второго — на земле, а не на складе");
}

// Население ↔ особи: каждый живой житель — ровно одна сущность.
void testResidentsMaterializeOnce() {
    group("npc: каждый живой житель — ровно одна сущность, груз убитого — на землю");

    world::blocks();
    items::items();
    npc::npcRegistry();

    constexpr u64 SEED = 4242;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    // Жители встают только в построенных чанках (NpcSpawner): мир
    // вокруг деревни строится, как у игрока, с дальностью шире деревни.
    world::ChunkManager mgr(SEED, 3);
    world::VillageSite site;
    settlement::SettlementId homeId = 0;
    for (i32 r = 0; r < 12 && !site.exists; ++r)
        for (i32 a = -r; a <= r && !site.exists; ++a)
            for (i32 b = -r; b <= r && !site.exists; ++b) {
                if (std::max(std::abs(a), std::abs(b)) != r) continue;
                const auto s2 = world::villageAt(a, b, SEED, &mgr.generator());
                if (s2.exists) { site = s2; homeId = settlement::settlementId(a, b); }
            }
    if (!site.exists) { check(false, "деревня не нашлась"); return; }
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    if (!loadAroundWell(mgr, site)) { jobs::gJobs.stop(); return; }
    const glm::vec3 home{ (f32)site.center.x,
                          (f32)mgr.generator().reliefHeight(site.center.x, site.center.z),
                          (f32)site.center.z };

    ecs::Registry reg;
    npc::NpcSpawner spawner;
    spawner.settlements().setTime(1.0 * DAY + 0.5 * DAY);
    auto pump = [&](int frames) {
        for (int i = 0; i < frames; ++i)
            spawner.update(mgr, reg, sim::one({ ecs::Entity{}, home }), SEED);
    };
    auto census = [&](std::map<u64, int>& out) {
        out.clear();
        auto& pool = reg.pool<npc::NpcAI>();
        for (usize i = 0; i < pool.size(); ++i)
            if (auto* t = reg.get<npc::NpcTag>(pool.entityAt((u32)i)); t && t->persistKey)
                ++out[t->persistKey];
    };
    auto entityOf = [&](u64 key) {
        auto& pool = reg.pool<npc::NpcAI>();
        for (usize i = 0; i < pool.size(); ++i) {
            const ecs::Entity e = pool.entityAt((u32)i);
            if (auto* t = reg.get<npc::NpcTag>(e); t && t->persistKey == key) return e;
        }
        return ecs::Entity{};
    };

    pump(60);
    settlement::Settlement* s = spawner.settlements().find(homeId);
    check(s != nullptr, "поселение построено");
    if (!s) return;
    std::map<u64, int> seen;
    census(seen);
    bool once = true;
    for (const auto& [k, n] : seen) once = once && n == 1 && s->resident(k);
    check(once && seen.size() == s->alive(), "все живые жители в мире, каждый по одному разу");

    // Один ушёл из виду отдельно — вернётся он один, остальных не удвоит.
    const u64 wanderer = s->residents.back().key;
    reg.destroy(entityOf(wanderer));
    bool doubled = false;
    for (int i = 0; i < 120; ++i) {
        pump(1);
        census(seen);
        for (const auto& [k, n] : seen) doubled = doubled || n > 1;
    }
    check(seen.count(wanderer) == 1 && !doubled && seen.size() == s->alive(),
          "ушедший отдельно вернулся, и никто не раздвоился");

    // Убитый с грузом в руках: груз ложится на землю настоящими предметами.
    const settlement::Resident* worker = nullptr;
    for (const auto& r : s->residents)
        if (r.alive && !settlement::professions().get(r.job).outputs.empty() &&
            settlement::professions().get(r.job).site != settlement::SiteKind::None) { worker = &r; break; }
    check(worker != nullptr, "работник в деревне есть");
    if (!worker) return;
    const u64 wkey = worker->key;
    check(spawner.settlements().pickUp(homeId, wkey) && !worker->carrying.empty(),
          "работник отработал, груз в руках");
    // На землю — груз и личный запас (3.2.9).
    std::map<u16, u32> cargo;
    for (const auto& g : worker->carrying) cargo[g.itemId] += g.count;
    for (const auto& g : worker->own) cargo[g.itemId] += g.count;
    const usize pickups0 = reg.pool<items::ItemPickup>().size();
    if (const ecs::Entity e = entityOf(wkey); e.valid()) {
        if (auto* hp = reg.get<ecs::Health>(e)) hp->current = 0.f;
        if (auto* ai = reg.get<npc::NpcAI>(e)) ai->state = npc::NpcAI::Dead;
    }
    pump(1);
    std::map<u16, u32> onGround;
    auto& picks = reg.pool<items::ItemPickup>();
    for (usize i = 0; i < picks.size(); ++i)
        if (const auto* p = picks.get(picks.entityAt((u32)i))) onGround[p->stack.itemId] += p->stack.count;
    check(picks.size() > pickups0 && onGround == cargo,
          "груз и личный запас убитого лежат на земле — ровно то, что было при нём");
    check(worker->carrying.empty() && worker->own.empty() && !worker->alive,
          "у мёртвого в записи ни груза, ни запаса");
    pump(5);
    std::map<u16, u32> again;
    for (usize i = 0; i < picks.size(); ++i)
        if (const auto* p = picks.get(picks.entityAt((u32)i))) again[p->stack.itemId] += p->stack.count;
    check(again == cargo, "и не удваивается, пока тело лежит");
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Ключи идентичности (ROADMAP, «Уникальность мест и встреч», шаг 1).
//
// Профиль вещи — функция её ключа, а не запись: тот же ключ — тот же
// профиль у любого, кто спрашивает, и в любом порядке; разные вещи —
// разные ключи; ребёнок выводится из родителя, и поселение другого
// мира с тем же номером — другое поселение.
// ------------------------------------------------------------
void testIdentityKeys() {
    group("идентичность: профиль — функция ключа по иерархии");

    constexpr u64 SEED = 0x1D3A7u;
    using settlement::settlementId;

    // ---- Тот же ключ — тот же профиль ----
    const u64 s = content::settlementIdentity(SEED, settlementId(3, -2));
    check(s == content::settlementIdentity(SEED, settlementId(3, -2)),
          "то же поселение того же мира — тот же ключ");
    check(content::aspectOf(s, content::RAND_ID_SITUATION, 4) ==
          content::aspectOf(s, content::RAND_ID_SITUATION, 4),
          "тот же аспект того же ключа — тот же бросок");
    check(content::aspectOf(s, content::RAND_ID_SITUATION) !=
          content::aspectOf(s, content::RAND_ID_ENCOUNTER),
          "разные аспекты одной вещи — разные броски");

    // ---- Иерархия ----
    // Ключ поселения — от ключа его региона; регион по зерну другой —
    // и поселение другое.
    const i32 rx = world::regionOfCell(3), rz = world::regionOfCell(-2);
    check(s == content::identityKey(content::regionIdentity(SEED, rx, rz),
                                    content::ID_SETTLEMENT, settlementId(3, -2)),
          "ключ поселения выводится из ключа его региона");
    check(s != content::settlementIdentity(SEED + 1, settlementId(3, -2)),
          "то же место в другом мире — другое поселение");
    check(content::buildingIdentity(SEED, settlementId(3, -2), 0) !=
          content::buildingIdentity(SEED, settlementId(3, -2), 1),
          "два дома одной деревни — разные ключи");
    check(content::buildingIdentity(SEED, settlementId(3, -2), 1) !=
          content::buildingIdentity(SEED, settlementId(4, -2), 1),
          "дом № 1 двух деревень — разные ключи");

    // ---- Разные вещи — разные ключи, и уровни не путаются ----
    // Один и тот же номер на разных уровнях (житель с ключом 7, существо
    // с ключом 7, встреча в месте 7) — разные вещи.
    std::set<u64> all;
    usize total = 0;
    for (i32 sx = -8; sx <= 8; ++sx)
        for (i32 sz = -8; sz <= 8; ++sz) {
            const settlement::SettlementId id = settlementId(sx, sz);
            all.insert(content::settlementIdentity(SEED, id)); ++total;
            for (u32 h = 0; h < 12; ++h) { all.insert(content::buildingIdentity(SEED, id, h)); ++total; }
            for (u32 n = 0; n < 12; ++n) {
                all.insert(content::residentIdentity(SEED, npc::npcPersistentKey(sx, sz, n))); ++total;
            }
        }
    for (u64 k = 0; k < 2000; ++k) {
        all.insert(content::creatureIdentity(SEED, k)); ++total;
        all.insert(content::encounterIdentity(SEED, k)); ++total;
        all.insert(content::residentIdentity(SEED, k)); ++total;
    }
    std::printf("       ключей %zu, различных %zu\n", total, all.size());
    check(all.size() == total, "ни один ключ не совпал — ни внутри уровня, ни между уровнями");

    // ---- Порядок обработки не меняет результат ----
    // Профили жителей, посчитанные в прямом и в перемешанном порядке,
    // — одни и те же: ключ ни от чего, кроме самой вещи, не зависит.
    std::vector<u64> keys;
    for (u32 n = 0; n < 64; ++n) keys.push_back(npc::npcPersistentKey(1, 1, n));
    std::map<u64, u64> forward, shuffled;
    for (u64 k : keys)
        forward[k] = content::aspectOf(content::residentIdentity(SEED, k), content::RAND_ID_ARCHETYPE);
    for (usize i = keys.size(); i > 1; --i)
        std::swap(keys[i - 1], keys[sim::belowOf(sim::mix64(i), (u32)i)]);
    for (u64 k : keys)
        shuffled[k] = content::aspectOf(content::residentIdentity(SEED, k), content::RAND_ID_ARCHETYPE);
    check(forward == shuffled, "профили 64 жителей в любом порядке — те же");

    // ---- В сохранении не растёт ----
    // Ключ — чистая функция: считается на этапе компиляции, без
    // состояния, которое пришлось бы хранить.
    static_assert(content::settlementIdentity(1, settlementId(0, 0)) ==
                  content::settlementIdentity(1, settlementId(0, 0)));
    check(true, "ключ считается без состояния (constexpr) — сохранению нечего хранить");
}

// ------------------------------------------------------------
// Обстоятельства поселения (ROADMAP, «Уникальность мест и встреч»,
// шаг 2): опора хозяйства, нужда, угроза, рост или упадок — из записи,
// а не из броска. Разные деревни — разные допустимые ситуации, тот же
// мир — те же; изменение записи меняет ситуацию по правилам; догон от
// неё не зависит.
// ------------------------------------------------------------
void testSettlementSituation() {
    group("поселение: обстоятельства — из записи, бросок только между равными");

    world::blocks();
    items::items();
    npc::npcRegistry();

    constexpr u64 SEED = 0x51707;
    world::TerrainGenerator gen(SEED);
    world::TerrainGenerator gen2(SEED);

    std::vector<std::pair<i32, i32>> cells;
    for (i32 sz = -14; sz <= 14; ++sz)
        for (i32 sx = -14; sx <= 14; ++sx)
            if (world::villageAt(sx, sz, SEED, &gen).exists) cells.push_back({ sx, sz });
    check(cells.size() > 20, "деревень в округе хватает");

    // ---- 1. База: тот же мир — та же ситуация; деревни различаются ----
    bool same = true, fedAtStart = true, steady = true, calm = true;
    u32 poor = 0, poorShort = 0;
    std::set<u8> livelihoods;
    usize beasts = 0;
    for (const auto& [sx, sz] : cells) {
        settlement::Settlement a, b;
        if (!settlement::baseline(gen, sx, sz, SEED, a) ||
            !settlement::baseline(gen2, sx, sz, SEED, b)) { same = false; continue; }
        const settlement::Situation sa = settlement::situationOf(a, &gen);
        const settlement::Situation sb = settlement::situationOf(b, &gen2);
        if (sa.livelihood != sb.livelihood || sa.need != sb.need || sa.needItem != sb.needItem ||
            sa.threat != sb.threat || sa.trend != sb.trend) same = false;
        livelihoods.insert((u8)sa.livelihood);
        // Начальный склад — множителем достатка (3.2.9): у деревни не
        // беднее нормы нужды в еде нет; бедная начинает ниже нормы.
        const bool isPoor = settlement::wealthOf(SEED, a.id) < 100;
        if (sa.need == settlement::Need::Food && !isPoor) fedAtStart = false;
        poor += isPoor ? 1u : 0u;
        poorShort += (isPoor && sa.need == settlement::Need::Food) ? 1u : 0u;
        if (sa.trend != settlement::Trend::Steady) steady = false;
        if (sa.threat == settlement::Threat::Beasts) ++beasts;
        else if (sa.threat != settlement::Threat::None) calm = false;
    }
    std::printf("       опор хозяйства в округе: %zu; деревень с логовом рядом: %zu из %zu\n",
                livelihoods.size(), beasts, cells.size());
    check(same, "тот же мир в другом сеансе — та же ситуация у каждой деревни");
    check(livelihoods.size() >= 3, "деревни округи живут разным: не меньше трёх опор хозяйства");
    check(fedAtStart, "в начале мира деревня не беднее нормы сыта: нужды в еде нет");
    char m[160];
    std::snprintf(m, sizeof(m), "бедная деревня начинает ниже нормы: нужда в еде у %u из %u бедных", poorShort,
                  poor);
    check(poor == 0 || poorShort > 0, m);
    check(steady && calm, "в начале мира никто не уходит и никого не убивали");
    check(beasts > 0 && beasts < cells.size(), "логово рядом — у части деревень, а не у всех");

    // ---- 2. Изменение записи меняет ситуацию по правилам ----
    const auto& [sx, sz] = cells[0];
    settlement::Settlement s;
    settlement::baseline(gen, sx, sz, SEED, s);
    s.simulatedTo = 30.0 * world::DayCycle::DAY_LENGTH_SEC;
    const u64 today = settlement::dayOf(s.simulatedTo);
    auto event = [&](settlement::EventType t, u64 target, u64 day) {
        settlement::Event e;
        e.type = t; e.day = day; e.where = s.id; e.target = target;
        e.id = settlement::eventId(SEED, s.id, t, day, target);
        s.journal.push_back(e);
    };

    {
        settlement::Settlement h = s;
        for (const auto& st : h.capacity)
            if (items::items().isFood(st.itemId)) setStock(h, st.itemId, 0);
        const auto sit = settlement::situationOf(h, nullptr);
        check(sit.need == settlement::Need::Food && sit.needLevel >= 2,
              "еды на складе нет — нужда в еде, сильная");
        h.hungerDays = settlement::STARVE_DAYS - 1;
        check(settlement::situationOf(h, nullptr).needLevel == 3,
              "голод на пороге смерти — нужда «беда»");
    }
    {
        settlement::Settlement k = s;
        event(settlement::EventType::CaravanLost, 1, today - 2);
        k.journal = s.journal;
        auto sit = settlement::situationOf(k, nullptr);
        check(sit.threat == settlement::Threat::Roads, "пропал караван — угроза на дорогах");
        event(settlement::EventType::ResidentKilled, s.residents[1].key, today - 1);
        k.journal = s.journal;
        sit = settlement::situationOf(k, nullptr);
        check(sit.threat == settlement::Threat::Violence,
              "убили жителя — угроза насилия, весомее пропавшего каравана");
        check(sit.trend == settlement::Trend::Declining, "убитый — деревня убывает");
        s.journal.clear();
        event(settlement::EventType::ResidentKilled, s.residents[1].key,
              today - settlement::SITUATION_RECENT_DAYS - 3);
        k.journal = s.journal;
        check(settlement::situationOf(k, nullptr).threat == settlement::Threat::None,
              "давнее убийство угрозой уже не считается");
        s.journal.clear();
    }
    {
        settlement::Settlement g = s;
        event(settlement::EventType::Arrived, 7, today);
        event(settlement::EventType::Arrived, 8, today);
        event(settlement::EventType::Left, 9, today);
        g.journal = s.journal;
        check(settlement::situationOf(g, nullptr).trend == settlement::Trend::Growing,
              "пришли двое, ушёл один — деревня растёт");
        s.journal.clear();
    }
    {
        // Работы нет: место живого работника опустело навсегда (то же
        // правило, по которому он уходит к соседу, — siteExhausted).
        settlement::Settlement w = s;
        bool found = false;
        for (const auto& r : w.residents) {
            if (!r.alive) continue;
            settlement::Site* site = w.siteOf(settlement::professions().get(r.job).site);
            if (!site || site->max == 0) continue;
            site->amount = 0;
            site->regrow = 0;
            found = true;
            break;
        }
        check(found, "у деревни есть работник с местом добычи");
        const auto sit = settlement::situationOf(w, nullptr);
        check(sit.need == settlement::Need::Work && sit.needLevel >= 2,
              "его место опустело навсегда — нужда в работе");
    }
    {
        // Работников нет вовсе — опора хозяйства из того, для чего у
        // деревни есть место добычи, или ремесло, но не что угодно.
        settlement::Settlement e = s;
        for (auto& r : e.residents)
            if (settlement::professions().get(r.job).site != settlement::SiteKind::None ||
                r.job == settlement::Profession::Smith || r.job == settlement::Profession::Healer ||
                r.job == settlement::Profession::Trader) r.alive = false;
        const auto sit = settlement::situationOf(e, nullptr);
        bool plausible = sit.livelihood == settlement::Livelihood::Crafts;
        for (const auto& site : e.sites)
            if (site.max > 0)
                for (u32 p = 0; p < (u32)settlement::Profession::Count; ++p)
                    if (settlement::professions().get((settlement::Profession)p).site == site.kind &&
                        ((site.kind == settlement::SiteKind::Field  && sit.livelihood == settlement::Livelihood::Farming) ||
                         (site.kind == settlement::SiteKind::Forest && sit.livelihood == settlement::Livelihood::Forestry) ||
                         (site.kind == settlement::SiteKind::Mine   && sit.livelihood == settlement::Livelihood::Mining) ||
                         (site.kind == settlement::SiteKind::Hunt   && sit.livelihood == settlement::Livelihood::Hunting)))
                        plausible = true;
        check(plausible, "без работников опора — из мест добычи деревни или ремесло");
    }

    // ---- 3. Догон от ситуации не зависит ----
    {
        settlement::Settlement a, b;
        settlement::baseline(gen, sx, sz, SEED, a);
        settlement::baseline(gen, sx, sz, SEED, b);
        const f64 end = 40.0 * world::DayCycle::DAY_LENGTH_SEC;
        for (u32 d = 1; d <= 40; ++d) {
            (void)settlement::situationOf(a, &gen);
            settlement::advance(a, d * world::DayCycle::DAY_LENGTH_SEC);
        }
        settlement::advance(b, end);
        check(sameSettlement(a, b), "спрашивали ситуацию каждые сутки или ни разу — деревня та же");
    }
}

// ------------------------------------------------------------
// Связи между жителями и память о событиях (ROADMAP, «Повседневная
// жизнь жителей», шаги 9–10; AAA-ROADMAP, Q5).
//
// Память — вид на журнал поселения, связи — из базы: ничего из этого
// не пишется. Житель помнит одно, самое значимое для себя: смерть
// друга весит больше смерти чужого, у вида события свой срок. Видно
// игроку — в приветствии и в горе (вечер дома дольше тревоги).
// ------------------------------------------------------------
void testResidentMemory() {
    group("жители: друзья и соседи, память о событиях, приветствие и горе");
    world::blocks();
    items::items();
    npc::npcRegistry();
    char m[200];

    constexpr u64 SEED = 0x71A6E;
    world::TerrainGenerator gen(SEED);
    std::vector<std::pair<i32, i32>> cells;
    for (i32 sz = -10; sz <= 10; ++sz)
        for (i32 sx = -10; sx <= 10; ++sx)
            if (world::villageAt(sx, sz, SEED, &gen).exists) cells.push_back({ sx, sz });
    check(cells.size() > 10, "деревень в округе хватает");

    // ---- Связи: взаимные, у каждого не больше одного друга, из базы ----
    {
        int bad = 0, villages = 0, neighbors = 0, residents = 0, withFriend = 0;
        for (const auto& [sx, sz] : cells) {
            settlement::Settlement a, b;
            if (!settlement::baseline(gen, sx, sz, SEED, a)) continue;
            world::TerrainGenerator gen2(SEED);
            settlement::baseline(gen2, sx, sz, SEED, b);
            ++villages;
            if (a.friends != b.friends) ++bad;
            std::vector<u64> seen;
            for (const auto& [x, y] : a.friends) {
                if (!a.resident(x) || !a.resident(y) || x == y) ++bad;
                if (std::find(seen.begin(), seen.end(), x) != seen.end() ||
                    std::find(seen.begin(), seen.end(), y) != seen.end()) ++bad;
                seen.push_back(x);
                seen.push_back(y);
            }
            for (const settlement::Resident& r : a.residents) {
                ++residents;
                const u64 f = settlement::friendOf(a, r.key);
                if (f) {
                    ++withFriend;
                    if (settlement::friendOf(a, f) != r.key ||
                        settlement::bondOf(a, r.key, f) != settlement::Bond::Friend) ++bad;
                }
                for (const settlement::Resident& o : a.residents)
                    neighbors += settlement::bondOf(a, r.key, o.key) == settlement::Bond::Neighbor ? 1 : 0;
            }
            if (a.residents.size() - (usize)(a.residents.size() % 2) != a.friends.size() * 2) ++bad;
        }
        std::snprintf(m, sizeof(m), "%d деревень: друзей %d из %d жителей, пар соседей %d", villages, withFriend,
                      residents, neighbors / 2);
        check(true, m);
        check(villages > 10 && bad == 0 && neighbors > 0,
              "друзья взаимны, у каждого не больше одного, все из базы, те же в другом сеансе; соседи есть");
    }

    // ---- Память: что весит больше, что выходит сроком ----
    settlement::Settlement s;
    const auto& [sx0, sz0] = cells[0];
    settlement::baseline(gen, sx0, sz0, SEED, s);
    const u64 today = 40;
    u64 a = 0, f = 0, y = 0;   // житель, его друг, посторонний обоим
    for (const settlement::Resident& r : s.residents) {
        const u64 fr = settlement::friendOf(s, r.key);
        if (!fr || a) continue;
        a = r.key;
        f = fr;
    }
    for (const settlement::Resident& r : s.residents)
        if (!y && r.key != a && r.key != f && settlement::bondOf(s, r.key, f) == settlement::Bond::None)
            y = r.key;
    check(a && f && y, "нашлись житель, его друг и посторонний");
    {
        settlement::Event e;
        e.id = 1;
        e.type = settlement::EventType::ResidentKilled;
        e.day = today;
        e.where = s.id;
        e.target = f;
        s.journal.push_back(e);
        for (settlement::Resident& r : s.residents)
            if (r.key == f) r.alive = false;

        const settlement::Memory ma = settlement::recall(s, a, today);
        const settlement::Memory my = settlement::recall(s, y, today);
        check(ma.kind == settlement::MemoryKind::Killed && ma.bond == settlement::Bond::Friend && ma.about == f,
              "житель помнит, что убили его друга");
        check(my.kind == settlement::MemoryKind::Killed && my.weight > 0 && ma.weight > my.weight,
              "смерть друга весит больше, чем смерть чужого");
        check(settlement::recall(s, y, today + 30).kind == settlement::MemoryKind::None &&
              settlement::recall(s, a, today + 30).kind == settlement::MemoryKind::Killed &&
              settlement::recall(s, a, today + 60).kind == settlement::MemoryKind::None,
              "срок: смерть чужого помнится 30 суток, друга — 60");
        check(settlement::grieves(s, a, today) && settlement::grieves(s, a, today + settlement::GRIEF_DAYS - 1) &&
              !settlement::grieves(s, a, today + settlement::GRIEF_DAYS) && !settlement::grieves(s, y, today),
              "горюет друг — GRIEF_DAYS суток, посторонний — нет");
        // Порядок журнала ответа не меняет.
        settlement::Settlement r = s;
        settlement::Event older = e;
        older.id = 2;
        older.type = settlement::EventType::CaravanLost;
        older.target = 0;
        r.journal.insert(r.journal.begin(), older);
        settlement::Settlement q = s;
        q.journal.push_back(older);
        const settlement::Memory mr = settlement::recall(r, a, today), mq = settlement::recall(q, a, today);
        check(mr.kind == mq.kind && mr.about == mq.about && mr.weight == mq.weight,
              "порядок журнала не меняет воспоминания");
    }
    {
        settlement::Settlement h = s;
        h.journal.clear();
        h.hungerDays = 2;
        check(settlement::recall(h, y, today).kind == settlement::MemoryKind::Hunger, "в голод помнят голод");
        settlement::Resident n;
        n.key = 0xABCDEF;
        n.npcType = npc::NPC_VILLAGER;
        n.newcomer = true;
        h.residents.push_back(n);
        h.hungerDays = 0;
        settlement::Event e;
        e.id = 3;
        e.type = settlement::EventType::Arrived;
        e.day = today;
        e.target = n.key;
        h.journal.push_back(e);
        const settlement::Memory mn = settlement::recall(h, n.key, today);
        check(mn.kind == settlement::MemoryKind::Arrived && mn.bond == settlement::Bond::Self &&
              settlement::friendOf(h, n.key) == 0,
              "пришлый помнит, что пришёл сам, и друзей у него нет");
    }

    // ---- Реплики: раздел полон и переведён, вид — по воспоминанию ----
    {
        const npc::DialogueTemplate& lines = npc::dialogues().get(npc::MEMORY_DIALOGUE);
        int missing = 0;
        for (u32 id = 1; id <= npc::MEMORY_NODES; ++id) {
            const npc::DialogueNode* node = nullptr;
            for (const auto& nd : lines.nodes) if (nd.id == id) node = &nd;
            if (!node || node->text.empty()) ++missing;
        }
        // Перевод реплик сверяет testOneLanguageEverywhere (реплики жителей).
        check(missing == 0 && lines.nodes.size() == npc::MEMORY_NODES,
              "в content/dialogues.toml есть реплика на каждый вид воспоминания, лишних нет");
        settlement::Memory mk;
        mk.kind = settlement::MemoryKind::Killed;
        mk.bond = settlement::Bond::Friend;
        mk.weight = 400;
        settlement::Memory weak = mk;
        weak.weight = npc::MEMORY_SPEAK_WEIGHT - 1;
        check(npc::memoryNode(mk) == 1 && npc::memoryNode(weak) == 0 && npc::memoryNode({}) == 0,
              "о слабом воспоминании не говорят");
    }

    // ---- В разговоре и после загрузки ----
    {
        settlement::Settlements store;
        settlement::Settlement* live = store.at(gen, sx0, sz0, SEED);
        check(live != nullptr, "поселение построено");
        if (!live) return;
        const f64 day = (f64)world::DayCycle::DAY_LENGTH_SEC;
        store.setTime(live->simulatedTo + 0.5 * day);
        check(store.markDead(live->id, f), "друга убили");
        const settlement::Memory before = settlement::recall(store, live->id, a);
        check(before.kind == settlement::MemoryKind::Killed && before.bond == settlement::Bond::Friend,
              "Settlements: житель помнит убийство друга");

        save::ByteWriter w;
        store.write(w);
        settlement::Settlements loaded;
        save::ByteReader rd(w.data());
        check(loaded.read(rd), "сохранение прочитано");
        loaded.setTime(store.time());
        loaded.at(gen, sx0, sz0, SEED);
        const settlement::Memory after = settlement::recall(loaded, live->id, a);
        check(after.kind == before.kind && after.bond == before.bond && after.about == before.about &&
              after.weight == before.weight && settlement::grieves(loaded, live->id, a),
              "после загрузки — то же воспоминание и то же горе (память — из журнала)");

        // Приветствие жителя называет воспоминание.
        world::ChunkManager wd(SEED, 1);
        ecs::Registry reg;
        reg.setService(&store);
        const ecs::Entity player = reg.create();
        reg.add(player, ecs::Transform{ glm::vec3(0.f) });
        reg.add(player, npc::ActiveDialogue{});
        reg.add(player, factions::Reputation{});
        const ecs::Entity villager = reg.create();
        reg.add(villager, ecs::Transform{ glm::vec3((f32)live->site.center.x, (f32)live->site.center.y,
                                                    (f32)live->site.center.z) });
        npc::NpcTag tag;
        tag.id = npc::NPC_VILLAGER;
        tag.home = live->id;
        tag.persistKey = a;
        reg.add(villager, tag);
        const npc::NpcDef& def = npc::npcRegistry().get(npc::NPC_VILLAGER);
        const bool started = npc::startDialogue(reg, wd, (u32)player, (u32)villager, def.dialogueRoot);
        auto* dlg = reg.get<npc::ActiveDialogue>(player);
        std::string greeting;
        if (started && dlg)
            if (auto* root = dlg->findNode(dlg->currentNodeId)) greeting = root->text;
        std::string expect;
        for (const auto& nd : npc::dialogues().get(npc::MEMORY_DIALOGUE).nodes)
            if (nd.id == 1) expect = config::tr(nd.text.c_str());
        check(started && !greeting.empty() && greeting == expect,
              "житель, у которого убили друга, говорит о нём, а не здоровается, как обычно");
        reg.setService<settlement::Settlements>(nullptr);
    }
}


// ------------------------------------------------------------
// Обстоятельства видны (ROADMAP, «Уникальность мест и встреч», шаг 3).
//
// Житель, которому нечего вспомнить о себе, говорит о том, чем живёт
// деревня: угроза, нужда, рост или упадок (settlement::situationOf);
// торговец при нужде — о пустом прилавке. Стража под угрозой держит
// околицу (npc::guardPost; поведение — в testVillagerRoutine).
// ------------------------------------------------------------
void testVisibleCircumstances() {
    group("обстоятельства видны: реплики о деревне, торговец, пост стражи");
    world::blocks();
    items::items();
    npc::npcRegistry();
    using settlement::Need;
    using settlement::Threat;
    using settlement::Trend;

    // ---- Выбор реплики ----
    {
        settlement::Situation calm;
        settlement::Situation beasts = calm; beasts.threat = Threat::Beasts; beasts.threatLevel = 1;
        settlement::Situation blood = calm;  blood.threat = Threat::Violence; blood.threatLevel = 2;
        blood.need = Need::Food; blood.needLevel = 1;
        settlement::Situation hungry = calm; hungry.need = Need::Food; hungry.needLevel = 2;
        hungry.threat = Threat::Beasts; hungry.threatLevel = 1;
        settlement::Situation idle = calm;   idle.need = Need::Work; idle.needLevel = 3;
        settlement::Situation growing = calm; growing.trend = Trend::Growing;
        settlement::Situation dying = calm;   dying.trend = Trend::Declining;
        settlement::Situation goods = calm;   goods.need = Need::Goods; goods.needLevel = 1;
        check(npc::situationNode(calm, false) == 0 && npc::situationNode(calm, true) == 0,
              "в спокойной деревне — обычное приветствие");
        check(npc::situationNode(beasts, false) == 1 && npc::situationNode(blood, false) == 2,
              "звери и кровь — о них");
        check(npc::situationNode(hungry, false) == 4, "сильная нужда важнее слабой угрозы");
        check(npc::situationNode(blood, false) == 2, "сильная угроза важнее слабой нужды");
        check(npc::situationNode(idle, false) == 6 && npc::situationNode(goods, false) == 5,
              "нет работы, не хватает товара");
        check(npc::situationNode(growing, false) == 7 && npc::situationNode(dying, false) == 8,
              "рост и упадок — когда больше не о чем");
        check(npc::situationNode(goods, true) == 9 && npc::situationNode(hungry, true) == 9 &&
              npc::situationNode(beasts, true) == 1,
              "торговец при нужде — о пустом прилавке, иначе как все");
        const npc::DialogueTemplate& lines = npc::dialogues().get(npc::SITUATION_DIALOGUE);
        int missing = 0;
        for (u32 id = 1; id <= npc::SITUATION_NODES; ++id) {
            bool found = false;
            for (const auto& nd : lines.nodes) found |= nd.id == id && !nd.text.empty();
            missing += found ? 0 : 1;
        }
        check(missing == 0 && lines.nodes.size() == npc::SITUATION_NODES,
              "в content/dialogues.toml есть реплика на каждое обстоятельство, лишних нет");
    }

    // ---- Пост стражи ----
    {
        const glm::vec3 well{ 0.f, 10.f, 0.f }, home{ 12.f, 10.f, 5.f };
        const glm::vec3 p0 = npc::guardPost(home, well, 0);
        const glm::vec3 p2 = npc::guardPost(home, well, 2);
        const glm::vec3 p9 = npc::guardPost(home, well, 9);
        const f32 r0 = glm::length(glm::vec2(p0.x, p0.z)), r2 = glm::length(glm::vec2(p2.x, p2.z));
        const f32 r9 = glm::length(glm::vec2(p9.x, p9.z));
        check(p0 == home && std::abs(r2 - (13.f + 2.f * npc::GUARD_POST_STEP)) < 1e-3f &&
              std::abs(r9 - (13.f + 3.f * npc::GUARD_POST_STEP)) < 1e-3f && p2.y == home.y,
              "пост стражи — от колодца наружу, по ступени угрозы, не дальше трёх ступеней");
        check(npc::guardPost(well, well, 2) == well, "стражник у самого колодца остаётся на месте");
    }

    // ---- В разговоре: житель и торговец в деревне без еды ----
    {
        constexpr u64 SEED = 0x71A6E;
        world::TerrainGenerator gen(SEED);
        settlement::Settlements store;
        settlement::Settlement* s = nullptr;
        for (i32 sz = -10; sz <= 10 && !s; ++sz)
            for (i32 sx = -10; sx <= 10 && !s; ++sx) {
                if (!world::villageAt(sx, sz, SEED, &gen).exists) continue;
                settlement::Settlement* t = store.at(gen, sx, sz, SEED);
                if (t && t->count(settlement::Profession::Trader) > 0 && t->journal.empty()) s = t;
            }
        check(s != nullptr, "деревня с торговцем и пустым журналом нашлась");
        if (!s) return;
        // Еды на складе нет: нужда «сильно».
        s->stock.erase(std::remove_if(s->stock.begin(), s->stock.end(),
                                      [](const settlement::Stock& st) { return items::items().isFood(st.itemId); }),
                       s->stock.end());
        world::ChunkManager wd(SEED, 1);
        const settlement::Situation sit = settlement::situationOf(*s, &wd.generator());
        check(sit.need == Need::Food && sit.needLevel >= 2, "без еды на складе — нужда в еде");

        ecs::Registry reg;
        reg.setService(&store);
        const ecs::Entity player = reg.create();
        reg.add(player, ecs::Transform{ glm::vec3(0.f) });
        reg.add(player, npc::ActiveDialogue{});
        reg.add(player, factions::Reputation{});
        auto greet = [&](const settlement::Resident& r) {
            const ecs::Entity e = reg.create();
            reg.add(e, ecs::Transform{ glm::vec3((f32)s->site.center.x, (f32)s->site.center.y,
                                                 (f32)s->site.center.z) });
            npc::NpcTag tag;
            tag.id = r.npcType;
            tag.home = s->id;
            tag.persistKey = r.key;
            reg.add(e, tag);
            std::string text;
            if (npc::startDialogue(reg, wd, (u32)player, (u32)e, npc::npcRegistry().get(r.npcType).dialogueRoot))
                if (auto* dlg = reg.get<npc::ActiveDialogue>(player))
                    if (auto* root = dlg->findNode(dlg->currentNodeId)) text = root->text;
            if (auto* dlg = reg.get<npc::ActiveDialogue>(player)) dlg->active = false;
            return text;
        };
        auto line = [](u32 id) {
            for (const auto& nd : npc::dialogues().get(npc::SITUATION_DIALOGUE).nodes)
                if (nd.id == id) return std::string(config::tr(nd.text.c_str()));
            return std::string();
        };
        const settlement::Resident* villager = nullptr;
        const settlement::Resident* trader = nullptr;
        for (const settlement::Resident& r : s->residents) {
            if (!villager && r.npcType == npc::NPC_VILLAGER) villager = &r;
            if (!trader && r.npcType == npc::NPC_TRADER) trader = &r;
        }
        check(villager && greet(*villager) == line(4), "селянин в деревне без еды говорит о нехватке");
        // Порядок приветствий: память — сильнее всего, потом след,
        // оставленный игроком, потом обстоятельства. Зверь у околицы
        // стоит у многих деревень всегда и не должен глушить «деревня
        // помнит, что ты сделал».
        check(npc::greetingOf(3, true, 1) == npc::Greeting::Memory &&
              npc::greetingOf(0, true, 1) == npc::Greeting::Deeds &&
              npc::greetingOf(0, false, 1) == npc::Greeting::Situation &&
              npc::greetingOf(0, false, 0) == npc::Greeting::Plain,
              "память важнее сделанного игроком, сделанное — важнее обстоятельств");
        check(trader && greet(*trader) == line(9), "торговцу продать почти нечего");
        reg.setService<settlement::Settlements>(nullptr);
    }
}

// ------------------------------------------------------------
// Хозяева общих построек (3.2.6, решение автора 13 октября 2026):
// трактирщик — в каждой деревне, мастер — где есть мастерская, оба
// сверх прежних жителей и живут в своей постройке; склад — без
// хозяина. Работают у себя, торгуют со склада своим товаром;
// трактирщик и вечером в зале.
// ------------------------------------------------------------
void testHallKeepers() {
    group("хозяева общих построек: трактирщик и мастер — у себя");

    world::blocks();
    items::items();
    npc::npcRegistry();
    using P = settlement::Profession;
    using H = world::Household;
    char m[220];

    constexpr u64 SEED = 0x7AB3Eull;
    world::TerrainGenerator gen(SEED);

    // ---- Состав и жильё — по базе, той же при каждом вопросе ----
    int villages = 0, innOk = 0, shopVillages = 0, shopOk = 0, strayMasters = 0, wareTaken = 0;
    int typesBad = 0, unstable = 0;
    std::pair<i32, i32> anyCell{ 0, 0 };
    for (i32 sz = -10; sz <= 10; ++sz)
        for (i32 sx = -10; sx <= 10; ++sx) {
            settlement::Settlement s, again;
            if (!settlement::baseline(gen, sx, sz, SEED, s)) continue;
            world::TerrainGenerator gen2(SEED);
            settlement::baseline(gen2, sx, sz, SEED, again);
            ++villages;
            anyCell = { sx, sz };
            H halls[world::VILLAGE_HALLS_MAX];
            const u32 nh = world::villageHalls(s.site, halls);
            bool hasShop = false;
            for (u32 k = 0; k < nh; ++k) hasShop |= halls[k] == H::Workshop;
            const u32 n = world::villagePlotCount(s.site);
            u32 inns = 0, masters = 0;
            bool innHome = true, shopHome = true;
            for (usize i = 0; i < s.residents.size(); ++i) {
                const settlement::Resident& r = s.residents[i];
                const H at = r.house != settlement::NO_HOUSE ? world::hallAtPlot(s.site, n, r.house)
                                                             : H::Count;
                if (at == H::Warehouse) ++wareTaken;
                if (r.job == P::Innkeeper) {
                    ++inns;
                    innHome = innHome && at == H::Tavern;
                    if (r.npcType != npc::NPC_INNKEEPER) ++typesBad;
                } else if (r.job == P::Master) {
                    ++masters;
                    shopHome = shopHome && at == H::Workshop;
                    if (r.npcType != npc::NPC_CRAFTSMAN) ++typesBad;
                } else if (at == H::Tavern || at == H::Workshop) {
                    // В таверне и мастерской живёт только хозяин.
                    innHome = shopHome = false;
                }
                if (i < again.residents.size() &&
                    (again.residents[i].key != r.key || again.residents[i].job != r.job ||
                     again.residents[i].house != r.house))
                    ++unstable;
            }
            if (again.residents.size() != s.residents.size()) ++unstable;
            if (inns == 1 && innHome) ++innOk;
            if (hasShop) {
                ++shopVillages;
                if (masters == 1 && shopHome) ++shopOk;
            } else if (masters != 0) {
                ++strayMasters;
            }
        }
    std::snprintf(m, sizeof(m), "в каждой деревне трактирщик живёт в таверне (%d из %d)", innOk, villages);
    check(villages > 10 && innOk == villages, m);
    std::snprintf(m, sizeof(m), "мастер — в каждой мастерской и только там (%d из %d, без мастерской с "
                  "мастером %d)", shopOk, shopVillages, strayMasters);
    check(shopVillages > 0 && shopOk == shopVillages && strayMasters == 0, m);
    check(wareTaken == 0, "в складе не живут: хозяина у него нет");
    check(typesBad == 0, "трактирщик и мастер — свои виды жителей");
    check(unstable == 0, "хозяева и их жильё — те же при каждом вопросе (правило генератора)");

    // ---- Работа: у себя, из склада, со своим прилавком ----
    const settlement::ProfessionDef& inn = settlement::professions().get(P::Innkeeper);
    const settlement::ProfessionDef& mst = settlement::professions().get(P::Master);
    bool food = !inn.deals.empty();
    for (u16 id : inn.deals) food = food && items::items().isFood(id);
    check(inn.site == settlement::SiteKind::None && mst.site == settlement::SiteKind::None &&
          !inn.outputs.empty() && !mst.outputs.empty() && !inn.inputs.empty() && !mst.inputs.empty(),
          "трактирщик и мастер работают у себя — из того, что на складе");
    check(food, "у трактирщика на прилавке — еда");
    check(!mst.deals.empty() && items::items().get(mst.outputs[0].itemId).toolKind != world::Tool::None,
          "мастер делает орудия и торгует ими");
    check(inn.eveningShift && !mst.eveningShift,
          "вечером в зале — трактирщик; мастер вечером, как все, — на миру");

    // ---- Распорядок через поселение: приказ «у себя» и вечерняя смена ----
    {
        settlement::Settlements all;
        const f64 day = (f64)world::DayCycle::DAY_LENGTH_SEC;
        all.setTime(day * 3.0 + day * (f64)(settlement::WORK_FROM + 0.05f));
        settlement::Settlement* s = all.at(gen, anyCell.first, anyCell.second, SEED);
        bool ordered = false, atHome = false, evening = false, others = false;
        if (s) {
            for (const settlement::Resident& r : s->residents) {
                if (r.job == P::Innkeeper) {
                    glm::vec3 spot;
                    ordered = all.workOrder(s->id, r.key, spot, &atHome);
                    evening = all.eveningShift(s->id, r.key);
                } else if (all.eveningShift(s->id, r.key)) {
                    others = true;
                }
            }
        }
        check(s && ordered && atHome, "в рабочие часы трактирщику — работа у себя");
        check(evening && !others, "вечерняя смена — только у трактирщика");
    }

    // ---- Разговоры по роли и вид жителя ----
    // Имя — по-русски на время проверки: дальше проверки ждут
    // английский по умолчанию.
    const config::Language was = config::L().language();
    config::L().setLanguage(config::Language::Russian);
    bool talk = true;
    for (u16 id : { (u16)npc::NPC_INNKEEPER, (u16)npc::NPC_CRAFTSMAN }) {
        const npc::NpcDef& d = npc::npcRegistry().get(id);
        bool trade = false;
        for (const npc::DialogueNode& node : npc::dialogues().get(d.dialogueRoot).nodes)
            for (const npc::DialogueChoice& c : node.choices)
                trade = trade || c.action == npc::DialogueAction::OpenTrade;
        talk = talk && d.role == npc::NpcRole::Trader && !d.defender && trade &&
               std::strcmp(config::tr(d.name), d.name) != 0;
    }
    config::L().setLanguage(was);
    check(talk, "у трактирщика и мастера — свой разговор с торговлей и имя по-русски");

    // ---- Спавнер и ИИ: хозяин стоит в постройке, работает и вечером — там ----
    const std::string sp = readSource("app/src/main/cpp/src/npc/npc_spawner.cpp");
    const std::string ai = readSource("app/src/main/cpp/src/npc/npc_ai.cpp");
    check(sp.find("keeperSpot(world.generator(), home->site, worldSeed, r.house, at)") != std::string::npos,
          "спавнер ставит хозяина в его постройку");
    check(ai.find("settlements->eveningShift(tag->home, tag->persistKey)") != std::string::npos &&
          ai.find("ai->workSpot = atHome ? ai->homePos : spot;") != std::string::npos,
          "работа «у себя» — там, где стоит сущность; вечером трактирщик не уходит к колодцу");
}

// ------------------------------------------------------------
// Начальные запасы (ROADMAP 3.2.9)
// ------------------------------------------------------------
//
// Склад деревни в начале мира — нормы профессий, перекос уклада и
// особые товары, всё множителем достатка по зерну; личный запас жителя
// — еда, ремесло, монеты, иногда личная вещь. Житель ест своё раньше
// склада, уносит, продаёт игроку, убитый роняет (решение автора 14–15
// октября 2026).
void testStartingStocks() {
    group("начальные запасы: склад по достатку, укладу и зерну; личный запас жителя");

    world::blocks();
    items::items();
    npc::npcRegistry();

    using settlement::Stock;
    constexpr u64 SEED = 0x71A6E;
    const f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    const world::TerrainGenerator gen(SEED);
    const settlement::StockRules& rules = settlement::stockRules();
    char m[240];
    auto countIn = [](const std::vector<Stock>& v, u16 item) -> u32 {
        for (const Stock& s : v) if (s.itemId == item) return s.count;
        return 0;
    };

    // ---- 1. Достаток: в пределах файла, бедных и богатых поровну ----
    {
        u32 lo = 0, hi = 0, minSeen = 100000, maxSeen = 0;
        bool stable = true;
        for (u64 i = 1; i <= 2000; ++i) {
            const u64 id = i * 0x9E3779B1ull;
            const u32 w = settlement::wealthOf(SEED, id);
            minSeen = std::min(minSeen, w);
            maxSeen = std::max(maxSeen, w);
            lo += w < 100 ? 1u : 0u;
            hi += w > 100 ? 1u : 0u;
            stable = stable && settlement::wealthOf(SEED, id) == w;
        }
        check(rules.wealthMin == 50 && rules.wealthMax == 200,
              "достаток — от 50 до 200 % норм (content/stocks.toml)");
        std::snprintf(m, sizeof(m), "2000 деревень: достаток от %u до %u %%, беднее нормы %u, богаче %u",
                      minSeen, maxSeen, lo, hi);
        check(minSeen >= 50 && minSeen <= 55 && maxSeen <= 200 && maxSeen >= 195 &&
                  lo >= 800 && hi >= 800, m);
        check(stable, "тот же мир — тот же достаток");
        check(settlement::scaledCount(3, 50) == 2 && settlement::scaledCount(1, 50) == 1 &&
                  settlement::scaledCount(10, 200) == 20 && settlement::scaledCount(0, 200) == 0,
              "штук при достатке — к ближнему целому, не меньше одной");
    }

    // Деревни округи — базы.
    std::vector<settlement::Settlement> towns;
    for (i32 sz = -6; sz <= 6 && towns.size() < 20; ++sz)
        for (i32 sx = -6; sx <= 6 && towns.size() < 20; ++sx) {
            settlement::Settlement s;
            if (settlement::baseline(gen, sx, sz, SEED, s)) towns.push_back(std::move(s));
        }
    std::snprintf(m, sizeof(m), "деревень для проверки: %zu", towns.size());
    check(towns.size() >= 10, m);

    // ---- 2. Склад деревни ----
    {
        u32 coinsOff = 0, overCap = 0, brickOff = 0, spearOff = 0, extrasOff = 0, again = 0;
        u32 styles[4] = {};
        std::set<std::vector<u16>> specialSets;
        for (const auto& s : towns) {
            const u32 w = settlement::wealthOf(SEED, s.id);
            // Монеты — только из норм профессий: на складе — их сумма
            // множителем достатка.
            u32 coins = 0;
            for (const auto& r : s.residents)
                coins += countIn(settlement::professions().get(r.job).reserve, items::ITEM_GOLD_COIN);
            if (s.stockOf(items::ITEM_GOLD_COIN) != settlement::scaledCount(coins, w)) ++coinsOff;
            for (const Stock& st : s.stock)
                if (st.count > s.capacityOf(st.itemId)) ++overCap;
            // Перекос уклада: кирпич — только у каменной, копьё — только у
            // сторожевой (их нет ни в нормах, ни в особых товарах).
            const auto style = s.site.style;
            ++styles[(u32)style % 4];
            if ((s.stockOf(items::itemByKey("brick")) > 0) != (style == world::VillageStyle::Stonemason))
                ++brickOff;
            if ((s.stockOf(items::itemByKey("iron_spear")) > 0) != (style == world::VillageStyle::Garrison))
                ++spearOff;
            // Особые товары: сколько — от min до max, все разные, тот же
            // мир — те же.
            std::vector<Stock> ex, ex2;
            settlement::startingExtras(style, SEED, s.id, ex);
            settlement::startingExtras(style, SEED, s.id, ex2);
            const usize nStyle = rules.style[(u32)style].size();
            const usize nSpecial = ex.size() - nStyle;
            std::vector<u16> special;
            for (usize k = nStyle; k < ex.size(); ++k) special.push_back(ex[k].itemId);
            std::vector<u16> sorted = special;
            std::sort(sorted.begin(), sorted.end());
            const bool distinct = std::adjacent_find(sorted.begin(), sorted.end()) == sorted.end();
            if (nSpecial < rules.specialMin || nSpecial > rules.specialMax || !distinct ||
                ex.size() != ex2.size()) ++extrasOff;
            specialSets.insert(sorted);
            // Та же база ещё раз — тот же склад и те же запасы жителей.
            settlement::Settlement b;
            settlement::baseline(gen, s.sx, s.sz, SEED, b);
            if (!sameSettlement(s, b)) ++again;
        }
        std::snprintf(m, sizeof(m), "монеты склада — нормы × достаток (мимо — %u)", coinsOff);
        check(coinsOff == 0, m);
        check(overCap == 0, "ничего не лежит сверх ёмкости склада");
        std::snprintf(m, sizeof(m), "перекос уклада: кирпич только у каменной (мимо — %u), копьё только "
                      "у сторожевой (мимо — %u); укладов %u/%u/%u/%u", brickOff, spearOff,
                      styles[0], styles[1], styles[2], styles[3]);
        check(brickOff == 0 && spearOff == 0 && styles[1] > 0 && styles[2] > 0, m);
        std::snprintf(m, sizeof(m), "особые товары: в пределах и разные (мимо — %u), наборов на %zu "
                      "деревень — %zu", extrasOff, towns.size(), specialSets.size());
        check(extrasOff == 0 && specialSets.size() * 3 >= towns.size(), m);
        check(again == 0, "тот же мир — тот же склад и те же личные запасы");
    }

    // ---- 3. Личный запас жителя ----
    u32 residents = 0;
    {
        u32 mismatch = 0, noFood = 0, coinsOut = 0, withTrinket = 0;
        std::set<u16> trinketIds;
        for (const auto& t : rules.trinkets) trinketIds.insert(t.itemId);
        for (const auto& s : towns) {
            const u32 w = settlement::wealthOf(SEED, s.id);
            for (const auto& r : s.residents) {
                ++residents;
                std::vector<Stock> want;
                settlement::startingOwn(r.job, SEED, r.key, w, want);
                if (want.size() != r.own.size()) ++mismatch;
                else
                    for (usize k = 0; k < want.size(); ++k)
                        if (want[k].itemId != r.own[k].itemId || want[k].count != r.own[k].count) ++mismatch;
                bool food = false;
                for (const Stock& st : r.own) food = food || items::items().isFood(st.itemId);
                if (!food) ++noFood;
                const u32 c = countIn(r.own, items::ITEM_GOLD_COIN);
                if (c < settlement::scaledCount(rules.coinsMin, w) || c > settlement::scaledCount(rules.coinsMax, w))
                    ++coinsOut;
                bool trinket = false;
                for (const Stock& st : r.own) trinket = trinket || trinketIds.count(st.itemId) > 0;
                withTrinket += trinket ? 1u : 0u;
            }
        }
        check(mismatch == 0, "личный запас базы — по правилу startingOwn: ключ жителя и достаток деревни");
        std::snprintf(m, sizeof(m), "у каждого — своя еда (без — %u) и монеты в пределах (мимо — %u)",
                      noFood, coinsOut);
        check(noFood == 0 && coinsOut == 0, m);
        std::snprintf(m, sizeof(m), "личная вещь — у %u из %u жителей (по файлу — %u из ста)", withTrinket,
                      residents, rules.trinketPercent);
        check(residents >= 100 && withTrinket * 100 >= residents * 5 && withTrinket * 100 <= residents * 30, m);
    }

    // ---- 4. Житель ест своё раньше склада; голод — только тем, у кого своего нет ----
    if (!towns.empty()) {
        // Склад без еды, работа стоит: места пусты и не отрастают.
        auto starveStore = [&](settlement::Settlement& s) {
            std::vector<u16> food;
            for (const Stock& st : s.stock) if (items::items().isFood(st.itemId)) food.push_back(st.itemId);
            for (u16 f : food) settlement::takeStock(s.stock, f, 0xFFFFFFFFu);
            for (auto& site : s.sites) { site.amount = 0; site.max = 0; site.regrow = 0; }
        };
        auto ownFood = [&](const settlement::Resident& r) {
            u32 n = 0;
            for (const Stock& st : r.own) if (items::items().isFood(st.itemId)) n += st.count;
            return n;
        };
        settlement::Settlement s = towns.front();
        starveStore(s);
        std::vector<u32> before;
        for (const auto& r : s.residents) before.push_back(ownFood(r));
        settlement::advance(s, 1.0 * DAY + 1.0);
        bool hunger = false, ateOne = true;
        for (const auto& e : s.journal) hunger = hunger || e.type == settlement::EventType::HungerBegan;
        for (usize k = 0; k < s.residents.size(); ++k)
            if (s.residents[k].alive && before[k] > 0) ateOne = ateOne && ownFood(s.residents[k]) + 1 == before[k];
        check(!hunger && ateOne, "склад без еды, а своя есть — каждый съел штуку своего, голода нет");

        // Своей еды нет у одного: голод — и умирает он, а не тот, у кого
        // своё ещё есть.
        settlement::Settlement g = towns.front();
        starveStore(g);
        usize lone = g.residents.size();
        for (usize k = 0; k < g.residents.size(); ++k) {
            auto& r = g.residents[k];
            if (!r.alive) continue;
            std::vector<u16> food;
            for (const Stock& st : r.own) if (items::items().isFood(st.itemId)) food.push_back(st.itemId);
            if (lone == g.residents.size() && r.job != settlement::Profession::Elder) {
                lone = k;
                for (u16 f : food) settlement::takeStock(r.own, f, 0xFFFFFFFFu);
            } else {
                settlement::addStock(r.own, items::ITEM_BREAD, 100);
            }
        }
        settlement::advance(g, (f64)(settlement::STARVE_DAYS + 1) * DAY + 1.0);
        u32 starved = 0;
        bool whoRight = lone < g.residents.size();
        for (const auto& e : g.journal)
            if (e.type == settlement::EventType::Starved) {
                ++starved;
                whoRight = whoRight && e.target == g.residents[lone].key;
            }
        std::snprintf(m, sizeof(m), "голодает тот, у кого своего нет: умерших %u, тот самый — %s", starved,
                      whoRight ? "да" : "нет");
        check(starved == 1 && whoRight, m);
    }

    // ---- 5. Убитый роняет своё; продаёт игроку; сохранение ----
    {
        settlement::Settlements all;
        all.setTime(0.5 * DAY);
        settlement::Settlement* s = nullptr;
        for (i32 sz = -6; sz <= 6 && !s; ++sz)
            for (i32 sx = -6; sx <= 6 && !s; ++sx) s = all.at(gen, sx, sz, SEED);
        check(s != nullptr, "деревня в мире нашлась");
        if (!s) return;
        // Житель без прилавка и с хлебом в запасе — продавец; другой —
        // убитый.
        const settlement::Resident* seller = nullptr;
        const settlement::Resident* victim = nullptr;
        for (const auto& r : s->residents) {
            const bool counter = !settlement::professions().get(r.job).deals.empty();
            if (!seller && !counter && countIn(r.own, items::ITEM_BREAD) > 0) seller = &r;
            else if (!victim && r.alive && !r.own.empty()) victim = &r;
        }
        check(seller && victim, "продавец и убитый нашлись");
        if (!seller || !victim) return;
        const u64 sellerKey = seller->key, victimKey = victim->key;

        const std::vector<Stock> had = victim->own;
        const std::vector<Stock> dropped = all.dropCarried(s->id, victimKey);
        bool same = dropped.size() == had.size();
        for (usize k = 0; same && k < had.size(); ++k)
            same = dropped[k].itemId == had[k].itemId && dropped[k].count == had[k].count;
        check(same && s->resident(victimKey)->own.empty(),
              "убитый роняет личный запас; у записи его больше нет");

        ecs::Registry reg;
        reg.setService(&all);
        const ecs::Entity buyer = reg.create();
        reg.add(buyer, items::Inventory{});
        reg.add(buyer, items::Wallet{ 1000 });
        const ecs::Entity npc = reg.create();
        check(trade::prepareCounter(reg, npc, s->id, sellerKey), "прилавок жителя собран из его запаса");
        const trade::TradeInventory* shop = reg.get<trade::TradeInventory>(npc);
        const trade::TradeEntry* bread = shop ? shop->find(items::ITEM_BREAD) : nullptr;
        check(bread && bread->fromOwn && !bread->isSellable && !shop->find(items::ITEM_GOLD_COIN),
              "на прилавке — его вещи на продажу, монет и скупки нет");
        const u32 breadBefore = countIn(s->resident(sellerKey)->own, items::ITEM_BREAD);
        const u32 coinsBefore = countIn(s->resident(sellerKey)->own, items::ITEM_GOLD_COIN);
        const u32 storeBread = s->stockOf(items::ITEM_BREAD);
        const trade::Quote q = trade::quoteBuy(reg, buyer, npc, items::ITEM_BREAD, 1);
        check(q.result == trade::TradeResult::Ok &&
                  trade::buy(reg, buyer, npc, items::ITEM_BREAD, 1) == trade::TradeResult::Ok,
              "игрок покупает у жителя");
        const settlement::Resident* after = s->resident(sellerKey);
        std::snprintf(m, sizeof(m), "хлеб — из его запаса (%u → %u), монеты — ему (%u → %u, цена %u), "
                      "склад деревни не тронут", breadBefore, countIn(after->own, items::ITEM_BREAD),
                      coinsBefore, countIn(after->own, items::ITEM_GOLD_COIN), q.unitPrice);
        check(countIn(after->own, items::ITEM_BREAD) + 1 == breadBefore &&
                  countIn(after->own, items::ITEM_GOLD_COIN) == coinsBefore + q.unitPrice &&
                  s->stockOf(items::ITEM_BREAD) == storeBread &&
                  reg.get<items::Inventory>(buyer)->countOf(items::ITEM_BREAD) == 1, m);
        check(trade::quoteSell(reg, buyer, npc, items::ITEM_BREAD, 1).result == trade::TradeResult::NotAllowed,
              "жителю без прилавка не продают — он только продаёт");

        // Сохранение: запас после сделки и убитого — тот же после загрузки.
        save::ByteWriter w;
        all.write(w);
        settlement::Settlements loaded;
        save::ByteReader rd(w.data());
        check(loaded.read(rd), "поселения с личными запасами записаны и прочитаны");
        loaded.setTime(0.5 * DAY);
        settlement::Settlement* s2 = loaded.at(gen, s->sx, s->sz, SEED);
        check(s2 && sameSettlement(*s, *s2), "после загрузки — те же личные запасы");
    }

    // ---- 6. Полные закрома — словами ----
    if (!towns.empty()) {
        settlement::Settlement s = towns.front();
        for (const Stock& c : s.capacity) {
            const u32 want = std::max(2u * s.reserveOf(c.itemId), s.stockOf(c.itemId));
            if (want > s.stockOf(c.itemId)) s.put(c.itemId, want - s.stockOf(c.itemId));
        }
        const settlement::Situation sit = settlement::situationOf(s, nullptr);
        check(sit.plenty && npc::situationNode(sit, false) == 10,
              "склад вдвое против норм — «закрома полны», житель так и говорит");
        settlement::Settlement poor = towns.front();
        for (const Stock& c : poor.capacity)
            if (items::items().isFood(c.itemId)) settlement::takeStock(poor.stock, c.itemId, 0xFFFFFFFFu);
        check(!settlement::situationOf(poor, nullptr).plenty, "без еды — не «полны»");
    }

    // ---- 7. Файл: ошибка — на своём поле, прежние числа остаются ----
    {
        struct Mem : platform::Assets {
            std::string text;
            bool read(const char*, std::vector<u8>& out) const override {
                out.assign(text.begin(), text.end());
                return true;
            }
        } mem;
        mem.text = "[wealth]\nmin_percent = 150\nmax_percent = 200\n"
                   "[style.farmstead]\nextra = [ { item = \"bread\", count = 1 } ]\n"
                   "[style.stonemason]\nextra = [ { item = \"mithril\", count = 1 } ]\n"
                   "[style.garrison]\nextra = []\n"
                   "[special]\nmin = 1\nmax = 1\ngoods = [ { item = \"bone\", count = 1, weight = 1 } ]\n"
                   "[personal]\nfood = []\ncoins_min = 1\ncoins_max = 2\ntrinket_percent = 120\n"
                   "trinkets = []\n";
        data::Errors err;
        check(!settlement::loadStockRules(mem, err), "файл запасов с ошибками не проходит");
        bool minPct = false, item = false, woodland = false, trinket = false;
        for (const std::string& e : err.list()) {
            minPct  = minPct || e.find("min_percent") != std::string::npos;
            item    = item || e.find("mithril") != std::string::npos;
            woodland = woodland || e.find("woodland") != std::string::npos;
            trinket = trinket || e.find("trinket_percent") != std::string::npos;
        }
        check(minPct && item && woodland && trinket,
              "названы: достаток не по пределам, чужой предмет, забытый уклад, доля вещей больше ста");
        check(settlement::stockRules().wealthMin == 50 && settlement::stockRules().special.size() == rules.special.size(),
              "при ошибке остаются прежние числа");
        const platform::DirAssets gameData({ "app/src/main/data" });
        data::Errors again;
        check(settlement::loadStockRules(gameData, again), "настоящий файл запасов читается снова");
    }
}

// ------------------------------------------------------------
// След победы над хозяином подземелья (ROADMAP 3.2.10, шаг 8): весть
// — событием в журнале деревни, жители о ней помнят и говорят.
void testBossSlainNews() {
    group("хозяин подземелья пал: весть в деревне, жители помнят и говорят");
    constexpr u64 SEED = 0xB055DEADull;
    world::ChunkManager world(SEED, 1);
    const auto& gen = world.generator();
    i32 vx = 0, vz = 0;
    bool found = false;
    for (i32 r = 0; r < 10 && !found; ++r)
        for (i32 a = -r; a <= r && !found; ++a)
            for (i32 b = -r; b <= r && !found; ++b)
                if (std::max(std::abs(a), std::abs(b)) == r && world::villageAt(a, b, SEED, &gen).exists) {
                    vx = a; vz = b; found = true;
                }
    check(found, "деревня для вести нашлась");
    if (!found) return;

    settlement::Settlements all;
    all.setTime(20.0 * (f64)world::DayCycle::DAY_LENGTH_SEC);
    settlement::Settlement* s = all.at(gen, vx, vz, SEED);
    check(s != nullptr, "поселение построено");
    if (!s) return;
    const settlement::SettlementId id = settlement::settlementId(vx, vz);
    check(!all.bossSlain(settlement::settlementId(vx + 50, vz + 50), 7, 42),
          "до непостроенной деревни весть не доходит");
    check(all.bossSlain(id, 7, 42), "весть дошла");
    bool news = false;
    for (const auto& e : s->journal)
        news |= e.type == settlement::EventType::BossSlain && e.source == 7 && e.target == 42;
    check(news && s->touched, "в журнале — «хозяин подземелья пал», кто и где");

    // Житель без своих бед помнит весть и говорит о ней: копия деревни
    // без иных событий и без голода — у голодной память о голоде
    // сильнее, и это верно.
    settlement::Settlement quiet = *s;
    quiet.hungerDays = 0;
    quiet.journal.clear();
    for (const auto& e : s->journal)
        if (e.type == settlement::EventType::BossSlain) quiet.journal.push_back(e);
    const u64 today = settlement::dayOf(all.time());
    u32 speak = 0, told = 0;
    for (const settlement::Resident& r : quiet.residents) {
        const settlement::Memory mem = settlement::recall(quiet, r.key, today);
        if (mem.kind != settlement::MemoryKind::BossSlain) continue;
        ++speak;
        const u32 node = npc::memoryNode(mem);
        for (const auto& n : npc::dialogues().get(npc::MEMORY_DIALOGUE).nodes)
            if (n.id == node && node != 0 && !n.text.empty()) { ++told; break; }
    }
    char m[160];
    std::snprintf(m, sizeof(m), "помнят весть %u из %zu жителей, есть что сказать — %u",
                  speak, s->residents.size(), told);
    check(speak > 0 && told == speak, m);
}


// ------------------------------------------------------------
// Принесённое для задания и плата лекарю — на склад и в казну деревни,
// награда золотом — из казны, сколько в ней есть (аудит связности;
// решение автора 18 октября 2026). Прежде принесённое исчезало, плата
// лекарю пропадала, а золото награды бралось из ниоткуда.
// ------------------------------------------------------------
void testQuestGoodsReachTheVillage() {
    group("деревня: принесённое — на склад, плата — в казну, награда — из казны");
    world::blocks();
    items::items();
    npc::npcRegistry();
    // Стартовая деревня среза — в ячейке (0, 0), и номер её — ноль:
    // прежде он читался как «ничей», и её жители выпадали из памяти,
    // тревоги, работы, угрозы стражи и казны (аудит связности).
    npc::NpcTag stray, local;
    local.home = settlement::settlementId(0, 0);
    check(!npc::hasHome(stray) && npc::hasHome(local) && local.home == 0,
          "житель без деревни — «ничей», житель стартовой деревни (номер 0) — свой");
    // Мир, чья стартовая деревня — в основной ячейке (0, 0) (у среза есть
    // и запасные — тогда номер не ноль, и проверка была бы не о том).
    u64 SEED = 0;
    for (u64 k = 0; k < 40 && SEED == 0; ++k) {
        const u64 s = 0x71A6Eull + k * 7919ull;
        const world::SliceSite& st = world::slicePlan(s).at(world::SliceRole::StartVillage);
        // Ненайденная роль тоже числится в своей основной ячейке — (0, 0).
        if (st.exists && st.cell == glm::ivec2(0, 0)) SEED = s;
    }
    check(SEED != 0, "мир со стартовой деревней в ячейке (0, 0) нашёлся");
    if (SEED == 0) return;
    world::TerrainGenerator gen(SEED);
    const i32 sx0 = 0, sz0 = 0;
    check(world::villageAt(sx0, sz0, SEED, &gen).exists, "стартовая деревня — в ячейке (0, 0)");
    settlement::Settlements store;
    settlement::Settlement* live = store.at(gen, sx0, sz0, SEED);
    check(live != nullptr && live->id == 0, "поселение построено, номер — ноль");
    if (!live) return;

    world::ChunkManager wd(SEED, 1);
    ecs::Registry reg;
    reg.setService(&store);
    player::Player pl;
    pl.init(reg, glm::vec3((f32)live->site.center.x, (f32)live->site.center.y + 1.f,
                           (f32)live->site.center.z));
    const ecs::Entity p = pl.entity();
    auto makeNpc = [&](u16 id) {
        const ecs::Entity e = reg.create();
        reg.add(e, ecs::Transform{ glm::vec3((f32)live->site.center.x + 2.f, (f32)live->site.center.y + 1.f,
                                             (f32)live->site.center.z) });
        npc::NpcTag tag;
        tag.id = id;
        tag.home = live->id;
        reg.add(e, tag);
        reg.add(e, npc::NpcAI{});
        return e;
    };

    // ---- Сдача «принеси» ----
    {
        const ecs::Entity giver = makeNpc(npc::NPC_QUEST_GIVER);
        const ecs::Entity qe = reg.create();
        quests::Quest q{};
        q.id = 880001u;
        q.state = quests::QuestState::Completed;
        q.tmpl.type = quests::QuestType::Collect;
        q.tmpl.targetItemId = items::ITEM_WOOD;
        q.tmpl.requiredCount = 5;
        q.rewards.gold = 40;
        q.giverId = 0;
        reg.add(qe, q);
        reg.get<quests::QuestLog>(p)->addActive(qe);
        reg.get<items::Inventory>(p)->addItem(items::ITEM_WOOD, 5);
        const u32 woodBefore = live->stockOf(items::ITEM_WOOD);
        live->put(items::ITEM_GOLD_COIN, 100);
        const u32 coinsBefore = live->stockOf(items::ITEM_GOLD_COIN);
        const u64 purseBefore = reg.get<items::Wallet>(p)->gold;
        npc::ActiveDialogue d;
        d.active = true;
        d.npcEntity = (u32)giver;
        d.playerEntity = (u32)p;
        npc::DialogueChoice turnIn;
        turnIn.action = npc::DialogueAction::CompleteQuest;
        npc::applyChoice(reg, wd, d, turnIn);
        char m[200];
        std::snprintf(m, sizeof(m), "дерево на складе %u → %u, казна %u → %u, кошелёк +%llu",
                      woodBefore, live->stockOf(items::ITEM_WOOD), coinsBefore,
                      live->stockOf(items::ITEM_GOLD_COIN),
                      (unsigned long long)(reg.get<items::Wallet>(p)->gold - purseBefore));
        check(live->stockOf(items::ITEM_WOOD) == woodBefore + 5 &&
                  live->stockOf(items::ITEM_GOLD_COIN) == coinsBefore - 40 &&
                  reg.get<items::Wallet>(p)->gold == purseBefore + 40,
              m);
    }

    // ---- Лекарь ----
    {
        const ecs::Entity healer = makeNpc(npc::NPC_HEALER);
        auto* hp = reg.get<ecs::Health>(p);
        hp->current = hp->max * 0.5f;
        reg.get<items::Wallet>(p)->receive(200);
        const u32 coinsBefore = live->stockOf(items::ITEM_GOLD_COIN);
        npc::ActiveDialogue d;
        d.active = true;
        d.npcEntity = (u32)healer;
        d.playerEntity = (u32)p;
        npc::DialogueChoice heal;
        heal.action = npc::DialogueAction::Heal;
        npc::applyChoice(reg, wd, d, heal);
        check(hp->current >= hp->max && live->stockOf(items::ITEM_GOLD_COIN) == coinsBefore + npc::HEAL_COST,
              "лекарь вылечил, плата — в казну деревни");
    }
    reg.setService<settlement::Settlements>(nullptr);
}

// ------------------------------------------------------------
// Поручения из обстоятельств (ROADMAP 3.2.1, шаг 9; решение автора
// 23 октября 2026): генератор побочных поручений читает нужду, угрозу и
// события деревни раздатчика. Без беды — нет поручения о ней; одна
// причина — одно поручение; сданное поручение об угрозе — ответ в
// журнале деревни, и угрозой это больше не считается.
// ------------------------------------------------------------
void testQuestsFromCircumstances() {
    group("3.2.1: поручения из обстоятельств деревни — нужда, звери, убийство, дорога");
    world::blocks();
    items::items();
    npc::npcRegistry();
    mobs::mobRegistry();
    char m[260];

    // ---- Мир: стартовая деревня среза, логово по соседству, сосед ----
    u64 SEED = 0;
    glm::ivec2 cell{ 0 }, nextCell{ 0 };
    for (u64 k = 0; k < 60 && SEED == 0; ++k) {
        const u64 s = 0x5C3ull + k * 104729ull;
        const world::SlicePlan& p = world::slicePlan(s);
        const world::SliceSite& v = p.at(world::SliceRole::StartVillage);
        const world::SliceSite& l = p.at(world::SliceRole::Lair);
        const world::SliceSite& n = p.at(world::SliceRole::NextVillage);
        if (v.exists && l.exists && n.exists &&
            std::max(std::abs(l.cell.x - v.cell.x), std::abs(l.cell.y - v.cell.y)) == 1) {
            SEED = s;
            cell = v.cell;
            nextCell = n.cell;
        }
    }
    check(SEED != 0, "мир со стартовой деревней, логовом по соседству и соседом нашёлся");
    if (SEED == 0) return;
    world::ChunkManager wd(SEED, 1);
    const world::TerrainGenerator& gen = wd.generator();
    settlement::Settlements store;
    settlement::Settlement* live = store.at(gen, cell.x, cell.y, SEED);
    check(live != nullptr, "деревня построена");
    if (!live) return;

    ecs::Registry reg;
    reg.setService(&store);
    player::Player pl;
    pl.init(reg, glm::vec3((f32)live->site.center.x, (f32)live->site.center.y + 1.f,
                           (f32)live->site.center.z));
    const ecs::Entity p = pl.entity();
    const u64 owner = reg.stableId(p);
    u64 elder = 0;
    for (const settlement::Resident& r : live->residents)
        if (r.job == settlement::Profession::Elder) elder = r.key;
    const quests::StoryChapter* need = quests::storyNeedChapter();
    check(need != nullptr && !need->needItems.empty(), "глава «нужда» и её список — есть");
    if (!need) return;

    auto opts = [&](u64 seed) {
        quests::QuestGenOptions o;
        o.giverId   = 77;
        o.ownerId   = owner;
        o.giverPos  = live->site.center;
        o.village   = live;
        o.giverKey  = elder;
        o.allowDefend = true;
        o.seed      = seed;
        return o;
    };
    // Поручение о беде, если раздатчик о ней заговорит.
    auto caused = [&](u64 seed, quests::Quest& q) {
        q = quests::Quest{};
        return quests::causeErrand(reg, wd, opts(seed), q);
    };
    // Первое из сорока зёрен, на котором раздатчик говорит о беде.
    auto firstCaused = [&](quests::Quest& q) {
        for (u64 seed = 1; seed <= 40; ++seed) if (caused(seed, q)) return true;
        return false;
    };
    auto stockUp = [&]() {
        for (const settlement::Stock& c : live->capacity) {
            const u32 want = std::max(live->reserveOf(c.itemId), 4u) * 2;
            if (live->stockOf(c.itemId) < want) live->put(c.itemId, want - live->stockOf(c.itemId));
        }
    };
    auto situation = [&]() { return settlement::situationOf(*live, &gen); };
    auto takeOffer = [&](const quests::Quest& q) {
        const ecs::Entity e = reg.create();
        reg.add(e, q);
        return e;
    };
    // Сдать задание раздатчику — тем же разговором, что в игре.
    auto turnIn = [&](quests::Quest q) {
        const ecs::Entity giver = reg.create();
        reg.add(giver, ecs::Transform{ glm::vec3(live->site.center) + glm::vec3(2.f, 1.f, 0.f) });
        npc::NpcTag tag;
        tag.id = npc::NPC_QUEST_GIVER;
        tag.home = live->id;
        reg.add(giver, tag);
        reg.add(giver, npc::NpcAI{});
        q.id = quests::nextQuestId();
        q.state = quests::QuestState::Completed;
        q.giverId = 0;
        q.ownerId = owner;
        const ecs::Entity qe = takeOffer(q);
        reg.get<quests::QuestLog>(p)->addActive(qe);
        if (q.tmpl.type == quests::QuestType::Collect)
            reg.get<items::Inventory>(p)->addItem(q.tmpl.targetItemId, (u16)q.tmpl.requiredCount);
        npc::ActiveDialogue d;
        d.active = true;
        d.npcEntity = (u32)giver;
        d.playerEntity = (u32)p;
        npc::DialogueChoice c;
        c.action = npc::DialogueAction::CompleteQuest;
        npc::applyChoice(reg, wd, d, c);
        reg.destroy(giver);
    };

    // ---- 1. Звери логова по соседству ----
    stockUp();
    settlement::Situation sit = situation();
    quests::Quest q;
    bool got = firstCaused(q);
    std::snprintf(m, sizeof(m), "нужды нет (%s), угроза — %s: поручение %d — вид %d, тварь %u ×%d, у логова %d",
                  settlement::needName(sit.need), settlement::threatName(sit.threat), got ? 1 : 0,
                  (int)q.tmpl.type, q.tmpl.targetMobId, q.tmpl.requiredCount,
                  (int)glm::length(glm::vec2(q.tmpl.targetLocation.x - live->site.center.x,
                                             q.tmpl.targetLocation.z - live->site.center.z)));
    check(sit.need == settlement::Need::None && sit.threat == settlement::Threat::Beasts && got &&
              q.cause == quests::QuestCause::Beasts && q.tmpl.type == quests::QuestType::Kill &&
              q.tmpl.targetMobId != mobs::MOB_NONE && q.tmpl.requiredCount == need->needBeasts &&
              q.villageId == live->id, m);
    const std::string beastsText = quests::questDescription(q);
    check(beastsText.rfind("Beasts from a den nearby", 0) == 0 || beastsText.rfind("Звери", 0) == 0,
          "рассказ поручения начинается с причины");
    {
        // Одна причина — одно поручение: пока оно предложено или взято,
        // о тех же зверях второго нет.
        const ecs::Entity e = takeOffer(q);
        quests::Quest again;
        u32 same = 0;
        for (u64 seed = 1; seed <= 40; ++seed)
            same += caused(seed, again) && again.cause == q.cause && again.causeKey == q.causeKey ? 1u : 0u;
        check(same == 0, "о тех же зверях второго поручения нет, пока первое у участника");
        reg.destroy(e);
    }
    // Сдано — звери притихли: угрозы от этого логова нет.
    turnIn(q);
    sit = situation();
    std::snprintf(m, sizeof(m), "сдано — в журнале ответ, угроза — %s (сила %u)",
                  settlement::threatName(sit.threat), sit.threatLevel);
    check(settlement::answered(*live, q.causeKey) && sit.threat != settlement::Threat::Beasts, m);

    // ---- 2. Без беды — нет поручения о ней ----
    {
        u32 any = 0;
        for (u64 seed = 1; seed <= 40; ++seed) {
            quests::Quest none;
            any += caused(seed, none) ? 1u : 0u;
            const ecs::Entity e = quests::generateQuest(reg, wd, opts(seed));
            const quests::Quest* gq = reg.get<quests::Quest>(e);
            any += gq && gq->cause != quests::QuestCause::None ? 1u : 0u;
            reg.destroy(e);
        }
        std::snprintf(m, sizeof(m), "ни нужды, ни угрозы (%s, %s): поручений о беде %u из 40",
                      settlement::needName(situation().need), settlement::threatName(situation().threat), any);
        check(situation().need == settlement::Need::None && situation().threat == settlement::Threat::None &&
                  any == 0, m);
    }

    // ---- 3. Не хватает еды — принести то, что участник добудет ----
    for (const settlement::Stock& c : live->capacity)
        if (items::items().isFood(c.itemId)) live->take(c.itemId, live->stockOf(c.itemId));
    sit = situation();
    got = firstCaused(q);
    std::snprintf(m, sizeof(m), "еды нет (%s, сила %u): принести %s ×%d",
                  settlement::needName(sit.need), sit.needLevel,
                  got ? items::itemKey(q.tmpl.targetItemId) : "-", q.tmpl.requiredCount);
    check(sit.need == settlement::Need::Food && got && q.cause == quests::QuestCause::Need &&
              q.tmpl.type == quests::QuestType::Collect && items::items().isFood(q.tmpl.targetItemId) &&
              std::find(need->needItems.begin(), need->needItems.end(), q.tmpl.targetItemId) !=
                  need->needItems.end() &&
              q.tmpl.requiredCount == need->needBase + need->needPerLevel * std::max<i32>(1, sit.needLevel),
          m);
    {
        // Беда — «беда» (сила 3) или нет, раздатчик о ней заговаривает тем
        // вернее, чем она сильнее: у сильной — почти всегда.
        u32 spoke = 0;
        for (u64 seed = 1; seed <= 40; ++seed) {
            const ecs::Entity e = quests::generateQuest(reg, wd, opts(seed));
            const quests::Quest* gq = reg.get<quests::Quest>(e);
            spoke += gq && gq->cause == quests::QuestCause::Need ? 1u : 0u;
            if (gq && gq->cause == quests::QuestCause::Need && gq->tmpl.requiredCount != q.tmpl.requiredCount)
                spoke = 1000;
            reg.destroy(e);
        }
        std::snprintf(m, sizeof(m), "сила нужды %u: о ней — %u из 40 поручений", sit.needLevel, spoke);
        check(spoke > 0 && spoke <= 40 && (sit.needLevel < 3 || spoke == 40), m);
    }
    // Принесённое — на склад: нужда уходит сама.
    const u32 before = live->stockOf(q.tmpl.targetItemId);
    turnIn(q);
    check(live->stockOf(q.tmpl.targetItemId) == before + (u32)q.tmpl.requiredCount,
          "сдано — принесённое на складе деревни");
    stockUp();

    // ---- 4. Убили жителя — «защити» работника ----
    u64 victim = 0;
    for (const settlement::Resident& r : live->residents)
        if (r.alive && r.job != settlement::Profession::Elder &&
            settlement::professions().get(r.job).site == settlement::SiteKind::None) victim = r.key;
    if (victim == 0)
        for (const settlement::Resident& r : live->residents)
            if (r.alive && r.job != settlement::Profession::Elder) victim = r.key;
    check(victim != 0 && store.markDead(live->id, victim, 5), "жителя убили — событие в журнале");
    sit = situation();
    got = firstCaused(q);
    u64 killedEvent = 0;
    for (const settlement::Event& e : live->journal)
        if (e.type == settlement::EventType::ResidentKilled && e.target == victim) killedEvent = e.id;
    std::snprintf(m, sizeof(m), "угроза — %s: поручение %d — вид %d, причина %d, работник %u",
                  settlement::threatName(sit.threat), got ? 1 : 0, (int)q.tmpl.type, (int)q.cause,
                  (unsigned)q.partnerJob);
    check(sit.threat == settlement::Threat::Violence && got && q.cause == quests::QuestCause::Violence &&
              q.tmpl.type == quests::QuestType::Defend && q.causeKey == killedEvent && q.partnerKey != 0, m);
    turnIn(q);
    sit = situation();
    bool answeredKill = false;
    for (const settlement::Event& e : live->journal)
        answeredKill |= e.type == settlement::EventType::Answered && e.target == killedEvent &&
                        e.cause == killedEvent && e.source == owner;
    std::snprintf(m, sizeof(m), "сдано — за убитого ответили (кто — участник), угроза — %s",
                  settlement::threatName(sit.threat));
    check(answeredKill && sit.threat != settlement::Threat::Violence, m);
    {
        // Одно событие — одно поручение: отвеченное второго не даёт.
        quests::Quest again;
        u32 same = 0;
        for (u64 seed = 1; seed <= 40; ++seed)
            same += caused(seed, again) && again.causeKey == killedEvent ? 1u : 0u;
        check(same == 0 && !store.answer(live->id, owner, killedEvent, killedEvent),
              "отвеченное убийство второго поручения не даёт и второго ответа тоже");
    }

    // ---- 5. Пропал караван к соседу — очистить дорогу ----
    {
        settlement::Event ev;
        ev.type   = settlement::EventType::CaravanLost;
        ev.day    = settlement::dayOf(live->simulatedTo);
        ev.where  = live->id;
        ev.source = 9;
        ev.target = settlement::settlementId(nextCell.x, nextCell.y);
        ev.id     = settlement::eventId(SEED, live->id, ev.type, ev.day, ev.target);
        live->journal.push_back(ev);
        sit = situation();
        got = firstCaused(q);
        const world::VillageSite a = world::villageAt(cell.x, cell.y, SEED, &gen);
        const world::VillageSite b = world::villageAt(nextCell.x, nextCell.y, SEED, &gen);
        const glm::ivec2 mid = (glm::ivec2(a.center.x, a.center.z) + glm::ivec2(b.center.x, b.center.z)) / 2;
        std::snprintf(m, sizeof(m), "угроза — %s: поручение %d — вид %d, тварь %u ×%d, от середины дороги %d",
                      settlement::threatName(sit.threat), got ? 1 : 0, (int)q.tmpl.type, q.tmpl.targetMobId,
                      q.tmpl.requiredCount,
                      (int)glm::length(glm::vec2(q.tmpl.targetLocation.x - mid.x, q.tmpl.targetLocation.z - mid.y)));
        check(sit.threat == settlement::Threat::Roads && got && q.cause == quests::QuestCause::Roads &&
                  q.causeKey == ev.id && q.tmpl.type == quests::QuestType::Kill &&
                  q.tmpl.targetMobId != mobs::MOB_NONE && q.tmpl.targetLocation.x == mid.x &&
                  q.tmpl.targetLocation.z == mid.y, m);
        turnIn(q);
        check(settlement::answered(*live, ev.id) && situation().threat != settlement::Threat::Roads,
              "сдано — дорогу очистили, угрозы дорог нет");
    }

    // ---- 5б. Беду устроил сам участник — ему о ней не поручают ----
    //
    // INTEG-011: убийцу жителя не просят защитить работника, грабителя
    // каравана — очистить дорогу. Угроза остаётся, и другому участнику
    // поручение о ней дают.
    {
        u64 who = 0;
        for (const settlement::Resident& r : live->residents)
            if (r.alive && r.job != settlement::Profession::Elder) who = r.key;
        const u64 today = settlement::dayOf(live->simulatedTo);
        settlement::Event kill;
        kill.type   = settlement::EventType::ResidentKilled;
        kill.day    = today;
        kill.where  = live->id;
        kill.source = owner;
        kill.target = who;
        kill.id     = settlement::eventId(SEED, live->id, kill.type, kill.day, kill.target);
        // Номер — свой: пропавший сегодня караван к тому же соседу уже
        // отвечен (раздел 5), а номер по схеме record — от типа, суток и
        // соседа, и был бы тем же (а сутки «вчера» в начале мира — те же
        // нулевые).
        settlement::Event road;
        road.type   = settlement::EventType::CaravanLost;
        road.day    = today;
        road.where  = live->id;
        road.source = owner;
        road.target = settlement::settlementId(nextCell.x, nextCell.y);
        road.id     = settlement::eventId(SEED, live->id, road.type, road.day, road.target) + 1;
        for (const settlement::Event& ev : { kill, road }) {
            const usize mark = live->journal.size();
            live->journal.push_back(ev);
            const settlement::Threat threat = situation().threat;
            u32 mine = 0, theirs = 0;
            quests::Quest x;
            for (u64 seed = 1; seed <= 40; ++seed) {
                mine += caused(seed, x) && x.causeKey == ev.id ? 1u : 0u;
                quests::QuestGenOptions o = opts(seed);
                o.ownerId = owner + 1;
                x = quests::Quest{};
                theirs += quests::causeErrand(reg, wd, o, x) && x.causeKey == ev.id ? 1u : 0u;
            }
            std::snprintf(m, sizeof(m), "%s от участника: угроза — %s; ему поручений о ней %u, другому — %u из 40",
                          ev.type == settlement::EventType::ResidentKilled ? "убит житель" : "пропал караван",
                          settlement::threatName(threat), mine, theirs);
            const settlement::Threat want = ev.type == settlement::EventType::ResidentKilled
                                          ? settlement::Threat::Violence : settlement::Threat::Roads;
            check(threat == want && mine == 0 && theirs > 0, m);
            live->journal.resize(mark);
        }
    }

    // ---- 6. Причина переживает сохранение ----
    {
        quests::Quest w = q;
        w.id = quests::nextQuestId();
        w.state = quests::QuestState::Active;
        reg.get<quests::QuestLog>(p)->addActive(takeOffer(w));
        save::ByteWriter bw;
        save::serializePlayer(bw, reg, p);
        ecs::Registry reg2;
        player::Player pl2;
        pl2.init(reg2, glm::vec3(0.f, 64.f, 0.f));
        save::ByteReader br(bw.data());
        bool same = save::deserializePlayer(br, reg2, pl2.entity());
        bool found = false;
        if (const auto* log2 = reg2.get<quests::QuestLog>(pl2.entity()))
            for (const ecs::Entity qe : log2->activeQuests)
                if (const quests::Quest* r = reg2.get<quests::Quest>(qe); r && r->id == w.id) {
                    found = true;
                    same = same && r->cause == w.cause && r->causeKey == w.causeKey;
                }
        check(found && same, "причина и её ключ — в сохранении задания");
    }

    // ---- 7. Звери вернулись; раздатчик ушёл, не дождавшись ----
    //
    // Звери притихают на SITUATION_RECENT_DAYS: потом логово снова
    // угроза, и ответ на неё — новый (проверяющий 24 октября 2026: второй
    // ответ не записывался, и поручение о тех же зверях шло по кругу).
    // Предложенное и не взятое уходит вместе с раздатчиком — иначе оно
    // держало бы причину занятой до перезагрузки (npc::forgetOffers).
    {
        live->simulatedTo += (f64)(settlement::SITUATION_RECENT_DAYS + 1) *
                             (f64)world::DayCycle::DAY_LENGTH_SEC;
        store.setTime(live->simulatedTo);
        stockUp();
        sit = situation();
        got = firstCaused(q);
        std::snprintf(m, sizeof(m), "через %llu суток угроза — %s: поручение о зверях %d",
                      (unsigned long long)(settlement::SITUATION_RECENT_DAYS + 1),
                      settlement::threatName(sit.threat), got && q.cause == quests::QuestCause::Beasts ? 1 : 0);
        check(sit.threat == settlement::Threat::Beasts && got && q.cause == quests::QuestCause::Beasts, m);

        // Предложил — и ушёл, не дождавшись.
        const ecs::Entity giver = reg.create();
        reg.add(giver, npc::NpcAI{});
        const ecs::Entity offered = takeOffer(q);
        reg.get<npc::NpcAI>(giver)->offerTo(owner, offered.id);
        quests::Quest again;
        u32 same = 0;
        for (u64 seed = 1; seed <= 40; ++seed)
            same += caused(seed, again) && again.causeKey == q.causeKey ? 1u : 0u;
        npc::forgetOffers(reg, giver);
        reg.destroy(giver);
        const bool freed = !reg.alive(offered) && firstCaused(again) && again.causeKey == q.causeKey;
        std::snprintf(m, sizeof(m), "пока предложено — второго нет (%u); ушёл раздатчик — предложение с ним, "
                      "поручение о тех же зверях снова есть", same);
        check(same == 0 && freed, m);

        // Сдали снова — второй ответ записан, звери снова притихли.
        turnIn(again);
        u32 answers = 0;
        for (const settlement::Event& e : live->journal)
            answers += e.type == settlement::EventType::Answered && e.target == again.causeKey ? 1u : 0u;
        sit = situation();
        std::snprintf(m, sizeof(m), "сдано снова — ответов на это логово %u, угроза — %s", answers,
                      settlement::threatName(sit.threat));
        check(answers == 2 && sit.threat != settlement::Threat::Beasts, m);
    }
}

// ------------------------------------------------------------
// Уникальность на живых мирах (ROADMAP 3.2.1, шаг 11): две деревни
// одного уклада, прожившие сорок суток, отличаются тем, что видит
// игрок, — чем живут, чего им не хватает, что говорят жители, где
// стража, о чём просит староста; два подземелья одного мира — ходами и
// боем хозяина. Отличает то, что наблюдается, а не номер в записи.
// ------------------------------------------------------------
void testIdentityOnLiveWorlds() {
    group("3.2.1: живые миры — деревни одного уклада и подземелья различимы");
    world::blocks();
    items::items();
    npc::npcRegistry();
    mobs::mobRegistry();
    char m[260];

    u32 pairs = 0, apart = 0, villages = 0, asked = 0;
    u32 dPairs = 0, dLayout = 0, dBoss = 0;
    u32 rPairs = 0, rApart = 0;
    std::set<u8> greetings, causes;
    for (u64 seed : { 0x51707ull, 20260920ull, 0x71A6Eull }) {
        world::ChunkManager wd(seed, 1);
        const world::TerrainGenerator& gen = wd.generator();
        settlement::Settlements store;
        store.setTime(40.0 * world::DayCycle::DAY_LENGTH_SEC);
        ecs::Registry reg;
        reg.setService(&store);

        // Что видно в деревне: опора и нужда, слова жителя об обстоятельствах,
        // где стоит стража (ступень угрозы — npc::guardPost) и о чём просит
        // староста (причина, вид и цель поручения о беде).
        struct Look { std::vector<u64> seen; world::VillageStyle style; };
        std::vector<Look> looks;
        for (i32 sz = -5; sz <= 5; ++sz)
            for (i32 sx = -5; sx <= 5; ++sx) {
                settlement::Settlement* v = store.at(gen, sx, sz, seed);
                if (!v) continue;
                const settlement::Situation sit = settlement::situationOf(*v, &gen);
                // Жители одного ремесла в одной деревне: облик (вариант
                // оснастки — от ключа особи, как у npc::rigFor), дом и друг.
                for (usize a = 0; a < v->residents.size(); ++a)
                    for (usize b = a + 1; b < v->residents.size(); ++b) {
                        const settlement::Resident& ra = v->residents[a];
                        const settlement::Resident& rb = v->residents[b];
                        if (!ra.alive || !rb.alive || ra.job != rb.job) continue;
                        auto variant = [](u64 key) { return (u32)(key ^ (key >> 32)) % npc::NPC_VARIANTS; };
                        ++rPairs;
                        rApart += variant(ra.key) != variant(rb.key) || ra.home != rb.home ||
                                  settlement::friendOf(*v, ra.key) != settlement::friendOf(*v, rb.key) ? 1u : 0u;
                    }
                u64 elder = 0;
                for (const settlement::Resident& r : v->residents)
                    if (r.job == settlement::Profession::Elder) elder = r.key;
                quests::QuestGenOptions o;
                o.village = v;
                o.giverKey = elder;
                o.giverPos = v->site.center;
                o.allowDefend = true;
                quests::Quest q{};
                bool errand = false;
                for (u64 k = 1; k <= 8 && !errand; ++k) {
                    o.seed = k;
                    q = quests::Quest{};
                    errand = quests::causeErrand(reg, wd, o, q);
                }
                asked += errand ? 1u : 0u;
                causes.insert((u8)q.cause);
                const u32 greet = npc::situationNode(sit, false);
                greetings.insert((u8)greet);
                looks.push_back({ { (u64)sit.livelihood, (u64)sit.need, sit.needItem, (u64)sit.threat,
                                    (u64)sit.trend, greet, sit.threatLevel, (u64)q.cause,
                                    (u64)q.tmpl.type, q.tmpl.targetItemId, q.tmpl.targetMobId,
                                    (u64)npc::situationNode(sit, true) },
                                  v->site.style });
            }
        villages += (u32)looks.size();
        for (usize a = 0; a < looks.size(); ++a)
            for (usize b = a + 1; b < looks.size(); ++b) {
                if (looks[a].style != looks[b].style) continue;
                ++pairs;
                apart += looks[a].seen != looks[b].seen ? 1u : 0u;
            }

        // Подземелья мира: ходы (dungeonLayout) и профиль хозяина по ключу
        // встречи — тем же, что у спавнера.
        struct Dun { std::vector<i32> rooms; i32 profile; };
        std::vector<Dun> duns;
        for (i32 sz = -8; sz <= 8; ++sz)
            for (i32 sx = -8; sx <= 8; ++sx) {
                const world::DungeonSite d = world::dungeonAt(sx, sz, seed, gen);
                if (!d.exists) continue;
                const world::DungeonLayout L = world::dungeonLayout(d.center.x, d.center.z, d.seed);
                Dun x;
                x.rooms.push_back(L.gateAlongX ? 1 : 0);
                x.rooms.push_back(L.gateSide);
                for (u32 r = 0; r < L.roomCount; ++r) {
                    x.rooms.push_back((i32)L.rooms[r].use);
                    x.rooms.push_back(L.rooms[r].c.x - L.hall.x);
                    x.rooms.push_back(L.rooms[r].c.y - L.hall.y);
                }
                x.profile = mobs::pickBossProfile(content::encounterIdentity(seed, mobs::Spawner::siteKey(sx, sz)));
                duns.push_back(std::move(x));
            }
        for (usize a = 0; a < duns.size(); ++a)
            for (usize b = a + 1; b < duns.size(); ++b) {
                ++dPairs;
                dLayout += duns[a].rooms != duns[b].rooms ? 1u : 0u;
                dBoss += duns[a].profile != duns[b].profile ? 1u : 0u;
            }
        reg.setService<settlement::Settlements>(nullptr);
    }
    std::snprintf(m, sizeof(m), "деревень %u в трёх мирах за 40 суток; пар одного уклада %u, различимы %u; "
                  "староста просит о беде в %u; слов об обстоятельствах %zu, причин поручений %zu",
                  villages, pairs, apart, asked, greetings.size(), causes.size());
    check(villages >= 20 && pairs >= 10 && apart * 10 >= pairs * 9 && asked > 0 && greetings.size() >= 3 &&
              causes.size() >= 2, m);
    std::snprintf(m, sizeof(m), "пар жителей одного ремесла в одной деревне %u: различимы обликом, домом или "
                  "другом %u", rPairs, rApart);
    check(rPairs >= 20 && rApart * 20 >= rPairs * 19, m);
    std::snprintf(m, sizeof(m), "пар подземелий %u: ходы различны у %u, бой хозяина — у %u", dPairs, dLayout, dBoss);
    check(dPairs >= 3 && dLayout == dPairs && dBoss > 0, m);
}

// ------------------------------------------------------------
// С3: цепочка среза с последствием (решение автора 18 октября 2026).
// Первая глава — по нужде деревни раздатчика: принести еду или товар,
// иначе — зверей из логова по соседству; просить не о чем — дальше.
// Каждую главу сдают раздатчику: он отвечает и тут же даёт следующую.
// Глава подземелья освобождает деревню: угрозы нет, стража у своего
// порога, у колодца все огни, жители говорят о победе — и это
// переживает сохранение.
// ------------------------------------------------------------
void testStoryChapterFromVillage() {
    group("С3: глава по нужде деревни, ответ старосты, освобождённая деревня");
    world::blocks();
    items::items();
    npc::npcRegistry();
    mobs::mobRegistry();
    char m[240];

    // ---- Что староста вправе попросить — игрок может добыть сам ----
    const quests::StoryChapter& need = quests::storyChapter(0);
    {
        std::string missing;
        for (const u16 id : need.needItems) {
            bool can = !crafting::recipes().findByOutput(id).empty();
            for (u16 b = 0; b < world::BLOCK_COUNT && !can; ++b) {
                can = items::items().blockToItem(b) == id;
                std::vector<items::ItemStack> out;
                for (u64 key = 0; key < 64 && !can; ++key) {
                    out.clear();
                    items::harvestDrops(b, 0, out, key);
                    for (const items::ItemStack& s : out) can = can || s.itemId == id;
                }
            }
            for (u16 mob = 1; mob < mobs::MOB_COUNT && !can; ++mob)
                for (const items::LootEntry& e : items::LootRegistry::instance().get(mob).entries)
                    can = can || e.itemId == id;
            // Собирательство: ягоды кустов, цветы, сорванное и срезанное.
            const items::GatheringDef& g = items::gathering();
            for (const u16 b : g.berry) can = can || b == id;
            for (const u16 f : g.flower) can = can || f == id;
            for (const auto* tables : { &g.pick, &g.cut })
                for (const items::LootTable& t : *tables)
                    for (const items::LootEntry& e : t.entries) can = can || e.itemId == id;
            if (!can) missing += std::string(" ") + items::itemKey(id);
        }
        std::snprintf(m, sizeof(m), "всё из need_items игрок добывает или делает сам%s%s",
                      missing.empty() ? "" : "; нет:", missing.c_str());
        check(!need.needItems.empty() && missing.empty(), m);
    }

    // ---- Мир: стартовая деревня среза, логово — в соседней ячейке ----
    u64 SEED = 0;
    glm::ivec2 cell{ 0 };
    for (u64 k = 0; k < 60 && SEED == 0; ++k) {
        const u64 s = 0x5C3ull + k * 104729ull;
        const world::SlicePlan& p = world::slicePlan(s);
        const world::SliceSite& v = p.at(world::SliceRole::StartVillage);
        const world::SliceSite& l = p.at(world::SliceRole::Lair);
        if (v.exists && l.exists && p.at(world::SliceRole::Watchtower).exists &&
            std::max(std::abs(l.cell.x - v.cell.x), std::abs(l.cell.y - v.cell.y)) == 1) {
            SEED = s;
            cell = v.cell;
        }
    }
    check(SEED != 0, "мир со стартовой деревней и логовом по соседству нашёлся");
    if (SEED == 0) return;
    jobs::gJobs.start(2);
    world::ChunkManager wd(SEED, 2);
    const world::TerrainGenerator& gen = wd.generator();
    settlement::Settlements store;
    settlement::Settlement* live = store.at(gen, cell.x, cell.y, SEED);
    check(live != nullptr, "деревня построена");
    if (!live || !loadAroundWell(wd, live->site)) { jobs::gJobs.stop(); return; }

    ecs::Registry reg;
    reg.setService(&store);
    player::Player pl;
    pl.init(reg, glm::vec3((f32)live->site.center.x, (f32)live->site.center.y + 1.f,
                           (f32)live->site.center.z));
    const ecs::Entity p = pl.entity();
    const glm::ivec3 around = live->site.center;
    auto fresh = [&](u8 chapter) {
        if (auto* sp = reg.get<quests::StoryProgress>(p)) *sp = quests::StoryProgress{ chapter, 0 };
        else reg.add(p, quests::StoryProgress{ chapter, 0 });
        return reg.get<quests::StoryProgress>(p);
    };
    auto offer = [&]() -> quests::Quest* {
        const ecs::Entity e = quests::offerStoryChapter(reg, wd, p, around, live->id);
        return e.valid() ? reg.get<quests::Quest>(e) : nullptr;
    };
    // Склад — полон по нормам: нужды нет.
    auto stockUp = [&]() {
        for (const settlement::Stock& c : live->capacity) {
            const u32 want = std::max(live->reserveOf(c.itemId), 4u) * 2;
            if (live->stockOf(c.itemId) < want) live->put(c.itemId, want - live->stockOf(c.itemId));
        }
    };

    // ---- Нужды нет — звери логова по соседству ----
    stockUp();
    {
        const settlement::Situation sit = settlement::situationOf(*live, &gen);
        quests::StoryProgress* sp = fresh(0);
        const quests::Quest* q = offer();
        std::snprintf(m, sizeof(m), "нужды нет (%s), угроза — %s: глава %d, вид %d, тварь %u ×%d",
                      settlement::needName(sit.need), settlement::threatName(sit.threat),
                      q ? q->storyChapter : -1, q ? (int)q->tmpl.type : -1, q ? q->tmpl.targetMobId : 0,
                      q ? q->tmpl.requiredCount : 0);
        check(sit.need == settlement::Need::None && sit.threat == settlement::Threat::Beasts && q &&
                  q->storyChapter == 0 && q->tmpl.type == quests::QuestType::Kill &&
                  q->tmpl.targetMobId != mobs::MOB_NONE && q->tmpl.requiredCount == 4 &&
                  std::strcmp(quests::storyTitleOf(*q), need.needTitle[(u32)quests::StoryNeed::Beasts]) == 0,
              m);
        (void)sp;
        quests::releaseStoryOffer(reg, p);
    }
    // ---- Не хватает еды — принести съестного, что игрок добудет ----
    {
        for (const settlement::Stock& c : live->capacity)
            if (items::items().isFood(c.itemId)) live->take(c.itemId, live->stockOf(c.itemId));
        const settlement::Situation sit = settlement::situationOf(*live, &gen);
        fresh(0);
        const quests::Quest* q = offer();
        std::snprintf(m, sizeof(m), "еды нет (%s, сила %u): глава %d — принести %s ×%d",
                      settlement::needName(sit.need), sit.needLevel, q ? q->storyChapter : -1,
                      q ? items::itemKey(q->tmpl.targetItemId) : "-", q ? q->tmpl.requiredCount : 0);
        check(sit.need == settlement::Need::Food && q && q->storyChapter == 0 &&
                  q->tmpl.type == quests::QuestType::Collect && items::items().isFood(q->tmpl.targetItemId) &&
                  std::find(need.needItems.begin(), need.needItems.end(), q->tmpl.targetItemId) !=
                      need.needItems.end() &&
                  q->tmpl.requiredCount == 2 + 2 * std::max<i32>(1, sit.needLevel) &&
                  std::strcmp(quests::storyTitleOf(*q), need.needTitle[(u32)quests::StoryNeed::Food]) == 0,
              m);
        quests::releaseStoryOffer(reg, p);
        stockUp();
    }
    // ---- Не хватает товара — его и принести ----
    {
        u16 goods = items::ITEM_NONE;
        for (const u16 id : need.needItems)
            if (!items::items().isFood(id) && live->reserveOf(id) > 0) { goods = id; break; }
        // Нет такого товара в нормах этой деревни — норму задаём сами:
        // один житель (не староста — он раздаёт главы) берёт ремесло, у
        // которого в запасе товар из need_items, что склад держит. Иначе
        // исход «товар» оставался бы не проверен молча.
        settlement::Resident* swapped = nullptr;
        settlement::Profession oldJob = settlement::Profession::Elder;
        if (goods == items::ITEM_NONE) {
            for (u32 j = 0; j < (u32)settlement::Profession::Count && goods == items::ITEM_NONE; ++j)
                for (const settlement::Stock& st :
                     settlement::professions().get((settlement::Profession)j).reserve) {
                    const bool asked = std::find(need.needItems.begin(), need.needItems.end(),
                                                 st.itemId) != need.needItems.end();
                    bool kept = false;
                    for (const settlement::Stock& c : live->capacity) kept |= c.itemId == st.itemId;
                    if (items::items().isFood(st.itemId) || !asked || !kept) continue;
                    for (settlement::Resident& r : live->residents)
                        if (r.alive && r.job != settlement::Profession::Elder) {
                            swapped = &r;
                            oldJob = r.job;
                            r.job = (settlement::Profession)j;
                            break;
                        }
                    if (swapped) goods = st.itemId;
                    break;
                }
            stockUp();
        }
        check(goods != items::ITEM_NONE, "товар из need_items — в нормах деревни (задан, если его не было)");
        if (goods != items::ITEM_NONE) {
            live->take(goods, live->stockOf(goods));
            fresh(0);
            const quests::Quest* q = offer();
            std::snprintf(m, sizeof(m), "нет «%s» на складе: глава просит %s ×%d", items::itemKey(goods),
                          q ? items::itemKey(q->tmpl.targetItemId) : "-", q ? q->tmpl.requiredCount : 0);
            check(q && q->tmpl.type == quests::QuestType::Collect && q->tmpl.targetItemId == goods &&
                      std::strcmp(quests::storyTitleOf(*q), need.needTitle[(u32)quests::StoryNeed::Goods]) == 0,
                  m);
            quests::releaseStoryOffer(reg, p);
            stockUp();
        }
        if (swapped) { swapped->job = oldJob; stockUp(); }
    }

    // ---- Предложенная и не взятая глава цепочку не держит ----
    {
        quests::StoryProgress* sp = fresh(0);
        const quests::Quest* q = offer();
        const u32 id = sp->activeId;
        const u32 dropped = quests::releaseStoryOffer(reg, p);
        bool gone = true;
        auto& pool = reg.pool<quests::Quest>();
        for (usize i = 0; i < pool.size(); ++i)
            if (const auto* qq = reg.get<quests::Quest>(pool.entityAt((u32)i)); qq && qq->id == id) gone = false;
        check(q && id != 0 && dropped != 0 && sp->activeId == 0 && gone,
              "предложенное и не взятое снято: цепочка свободна, предложения больше нет");
        const quests::Quest* again = offer();
        check(again && again->storyChapter == 0, "и та же глава предлагается снова");
        if (again) {
            const u32 held = sp->activeId;
            for (usize i = 0; i < pool.size(); ++i)
                if (auto* qq = reg.get<quests::Quest>(pool.entityAt((u32)i)); qq && qq->id == held) {
                    qq->state = quests::QuestState::Active;
                    reg.get<quests::QuestLog>(p)->addActive(pool.entityAt((u32)i));
                }
            check(quests::releaseStoryOffer(reg, p) == 0 && sp->activeId == held,
                  "взятая — на руках: её не снимают");
            reg.get<quests::QuestLog>(p)->clear();
        }
    }

    // ---- Сдал старосте — он отвечает и даёт следующую ----
    const ecs::Entity giver = reg.create();
    reg.add(giver, ecs::Transform{ glm::vec3((f32)around.x + 1.5f, (f32)around.y + 1.f, (f32)around.z + 0.5f) });
    {
        npc::NpcTag tag;
        tag.id = npc::NPC_QUEST_GIVER;
        tag.home = live->id;
        reg.add(giver, tag);
        reg.add(giver, npc::NpcAI{});
    }
    // Вариант ответа на нынешнем узле разговора — копией: узлы
    // разговора меняются, пока его выбирают.
    auto choiceOn = [](npc::ActiveDialogue& d, auto want, npc::DialogueChoice& out) {
        const npc::DialogueNode* n = d.findNode(d.currentNodeId);
        if (!n) return false;
        for (const npc::DialogueChoice& c : n->choices)
            if (want(c)) { out = c; return true; }
        return false;
    };
    auto handIn = [&](u8 chapter) -> npc::ActiveDialogue* {
        quests::StoryProgress* sp = fresh(chapter);
        quests::Quest q{};
        q.id = quests::nextQuestId();
        q.textSource = quests::QuestTextSource::Story;
        q.storyChapter = chapter;
        q.state = quests::QuestState::Completed;
        q.tmpl.type = quests::QuestType::Explore;
        q.tmpl.requiredCount = 1;
        q.giverId = reg.stableId(giver);
        const ecs::Entity qe = reg.create();
        reg.add(qe, q);
        reg.get<quests::QuestLog>(p)->addActive(qe);
        sp->activeId = q.id;
        if (auto* ai = reg.get<npc::NpcAI>(giver)) ai->offerTo(reg.stableId(p), 0);
        const char* root = npc::npcRegistry().get(npc::NPC_QUEST_GIVER).dialogueRoot;
        if (!npc::startDialogue(reg, wd, (u32)p, (u32)giver, root)) return nullptr;
        auto* d = reg.get<npc::ActiveDialogue>(p);
        npc::DialogueChoice pick{};
        if (!d || !choiceOn(*d, [](const npc::DialogueChoice& c) {
                return c.action == npc::DialogueAction::CompleteQuest; }, pick))
            return nullptr;
        npc::applyChoice(reg, wd, *d, pick);
        return d;
    };
    {
        npc::ActiveDialogue* d = handIn(1);   // дорога к соседям
        const npc::DialogueNode* n = d ? d->findNode(d->currentNodeId) : nullptr;
        const bool replied = d && d->active && n && n->id == npc::STORY_REPLY_NODE &&
                             n->text == config::tr(quests::storyChapter(1).reply);
        check(replied, "сдал главу — староста отвечает её словами, разговор не кончается");
        npc::DialogueChoice go{};
        const bool asks = d && choiceOn(*d, [](const npc::DialogueChoice& c) { return c.nextNodeId == 2; }, go);
        check(asks, "и спрашивает, что дальше");
        if (asks) {
            npc::applyChoice(reg, wd, *d, go);
            npc::DialogueChoice take{};
            const bool offered = choiceOn(*d, [](const npc::DialogueChoice& c) {
                return c.action == npc::DialogueAction::AcceptQuest; }, take);
            check(offered, "следующая глава — тут же, её можно взять");
            if (offered) {
                npc::applyChoice(reg, wd, *d, take);
                const quests::Quest* got = nullptr;
                for (const ecs::Entity qe : reg.get<quests::QuestLog>(p)->activeQuests)
                    if (const auto* qq = reg.get<quests::Quest>(qe); qq && qq->isStory()) got = qq;
                check(got && got->storyChapter == 2 && got->state == quests::QuestState::Active,
                      "взята глава 3 — башня, не выходя из разговора");
            }
        }
        npc::endDialogue(reg, (u32)p);
        reg.get<quests::QuestLog>(p)->clear();
    }

    // ---- Стража стартовой деревни (номер 0) — на посту у околицы ----
    // Номер 0 прежде читался как «ничей», и угроза стражи в стартовой
    // деревне не считалась вовсе (аудит связности; проверки поведения не
    // было — проверяющий PR #198). Страж стоит в восьми блоках от своего
    // места, ближе к колодцу, и идёт к посту: под угрозой — наружу, у
    // освобождённой деревни — к своему порогу.
    const settlement::Resident* guardRes = nullptr;
    for (const settlement::Resident& x : live->residents)
        if (x.alive && x.job == settlement::Profession::Guard) { guardRes = &x; break; }
    glm::vec3 wellPos{ 0.f };
    const bool hasWell = store.wellOf(live->id, wellPos);
    check(live->id == 0 && guardRes && hasWell, "в стартовой деревне (номер 0) есть стража и колодец");
    const ecs::Entity guard = guardRes ? npc::spawnNpc(wd, reg, guardRes->npcType, guardRes->home, guardRes->key)
                                       : ecs::Entity{};
    if (auto* tag = reg.get<npc::NpcTag>(guard)) tag->home = live->id;
    world::DayCycle noon;
    noon.reset(0.5f, 0);
    auto postOf = [&](glm::vec3& homePos) -> glm::vec3 {
        auto* ai = reg.get<npc::NpcAI>(guard);
        auto* tf = reg.get<ecs::Transform>(guard);
        if (!ai || !tf) return glm::vec3(1e9f);
        homePos = ai->homePos;
        glm::vec3 in = wellPos - ai->homePos;
        in.y = 0.f;
        const f32 len = glm::length(in);
        tf->position = ai->homePos + (len > 1e-3f ? in / len * 8.f : glm::vec3(8.f, 0.f, 0.f));
        ai->state = npc::NpcAI::Idle;
        ai->stateTime = 0.f;
        npc::updateNpcs(wd, reg, sim::one({ ecs::Entity{}, glm::vec3(500.f, 80.f, 500.f) }), noon, 1.f / 60.f);
        return ai->state == npc::NpcAI::Wander ? ai->wanderTarget : glm::vec3(1e9f);
    };
    glm::vec3 guardHome{ 0.f };
    const glm::vec3 postBefore = postOf(guardHome);

    // ---- Глава подземелья освобождает деревню ----
    const quests::StoryChapter& hall = quests::storyChapter(5);
    check(hall.freesVillage, "глава подземелья освобождает деревню");
    {
        const settlement::Situation before = settlement::situationOf(*live, &gen);
        npc::ActiveDialogue* d = handIn(5);
        const npc::DialogueNode* n = d ? d->findNode(d->currentNodeId) : nullptr;
        check(n && n->id == npc::STORY_REPLY_NODE && n->text == config::tr(hall.reply),
              "староста отвечает словами главы подземелья");
        npc::endDialogue(reg, (u32)p);
        const settlement::Situation after = settlement::situationOf(*live, &gen);
        std::snprintf(m, sizeof(m), "угроза до — %s (сила %u), после — %s (сила %u); освобождена: %s",
                      settlement::threatName(before.threat), before.threatLevel,
                      settlement::threatName(after.threat), after.threatLevel, live->freed ? "да" : "нет");
        check(before.threatLevel > 0 && live->freed != 0 && after.threat == settlement::Threat::None &&
                  after.threatLevel == 0,
              m);
        const glm::vec3 home{ 10.f, 64.f, 0.f }, well{ 0.f, 64.f, 0.f };
        check(npc::guardPost(home, well, before.threatLevel) != home &&
                  npc::guardPost(home, well, after.threatLevel) == home,
              "стража уходит с околицы к своему порогу");
        glm::vec3 guardHome2{ 0.f };
        const glm::vec3 postAfter = postOf(guardHome2);
        const auto flat = [](glm::vec3 v) { v.y = 0.f; return glm::length(v); };
        std::snprintf(m, sizeof(m), "страж стартовой деревни идёт: под угрозой — в %.1f блока от своего места "
                      "(колодец в %.1f), освобождённой — в %.1f",
                      (double)flat(postBefore - guardHome), (double)flat(wellPos - guardHome),
                      (double)flat(postAfter - guardHome2));
        check(flat(postBefore - guardHome) > 1.f && flat(postBefore - wellPos) > flat(guardHome - wellPos) &&
                  flat(postAfter - guardHome2) < 0.01f,
              m);
        const u32 lit = world::villageDeeds(wd, live->site);
        std::snprintf(m, sizeof(m), "у колодца огней %u из %u мест — и места для нового нет", lit,
                      world::VILLAGE_DEED_SPOTS);
        check(lit >= 2 && !world::lightVillageDeed(wd, live->site), m);
        // Сдана — и глава звери у ограды больше не нужна: угрозы нет.
        stockUp();
        fresh(0);
        const quests::Quest* q = offer();
        check(q && q->storyChapter == 1, "освобождённой деревне не о чем просить — глава «нужда» пропущена");
    }

    // ---- Жители говорят о победе ----
    {
        const settlement::Resident* r = nullptr;
        for (const settlement::Resident& x : live->residents)
            if (x.alive && !x.newcomer) { r = &x; break; }
        check(r != nullptr, "в деревне есть живой житель");
        if (r) {
            const ecs::Entity v = reg.create();
            reg.add(v, ecs::Transform{ glm::vec3((f32)around.x + 2.5f, (f32)around.y + 1.f, (f32)around.z) });
            npc::NpcTag tag;
            tag.id = npc::NPC_VILLAGER;
            tag.home = live->id;
            tag.persistKey = r->key;
            reg.add(v, tag);
            reg.add(v, npc::NpcAI{});
            const char* root = npc::npcRegistry().get(npc::NPC_VILLAGER).dialogueRoot;
            const bool started = npc::startDialogue(reg, wd, (u32)p, (u32)v, root);
            auto* d = reg.get<npc::ActiveDialogue>(p);
            const u32 line = npc::victoryNode(npc::NpcRole::Villager, r->key);
            std::string want;
            for (const npc::DialogueNode& n : npc::dialogues().get(npc::VICTORY_DIALOGUE).nodes)
                if (n.id == line) want = config::tr(n.text.c_str());
            const npc::DialogueNode* root1 = d ? d->findNode(npc::dialogues().get(root).rootNodeId) : nullptr;
            check(started && !want.empty() && root1 && root1->text == want,
                  "житель здоровается словами о победе");
            npc::endDialogue(reg, (u32)p);
        }
        check(npc::greetingOf(0, true, 1, true) == npc::Greeting::Victory &&
                  npc::greetingOf(3, true, 1, true) == npc::Greeting::Memory,
              "победа — сильнее дел и обстоятельств, слабее горя соседа");
        check(npc::victoryNode(npc::NpcRole::Guard, 7) == 2 && npc::victoryNode(npc::NpcRole::Trader, 7) == 3 &&
                  npc::victoryNode(npc::NpcRole::QuestGiver, 7) == 4 &&
                  npc::victoryNode(npc::NpcRole::Villager, 2) != npc::victoryNode(npc::NpcRole::Villager, 3),
              "у стражи, торговца и старосты — свои слова, у соседей — разные");
        bool full = true;
        for (u32 id = 1; id <= npc::VICTORY_NODES; ++id) {
            bool has = false;
            for (const npc::DialogueNode& n : npc::dialogues().get(npc::VICTORY_DIALOGUE).nodes) has |= n.id == id;
            full = full && has;
        }
        check(full, "раздел реплик о победе полон");
    }

    // ---- Освобождение переживает сохранение ----
    {
        save::ByteWriter w;
        store.write(w);
        settlement::Settlements back;
        save::ByteReader rd(w.data());
        const bool read = back.read(rd);
        const settlement::Settlement* again = read ? back.at(gen, cell.x, cell.y, SEED) : nullptr;
        check(again && again->freed == live->freed &&
                  settlement::situationOf(*again, &gen).threat == settlement::Threat::None,
              "освобождённая деревня после загрузки — та же: угрозы нет");
    }
    reg.setService<settlement::Settlements>(nullptr);
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Дело к жителю своей деревни — «доставь» и «защити» (решение автора
// 22 октября 2026; аудит связности, §4: были без выдачи и без сдачи).
// «Доставь»: вещь со склада в сумку при взятии, сдача — получателю, пока
// вещь при себе, вещь — в его личный запас; получатель умер — провал.
// «Защити»: стая выходит, когда участник у места работы и работник за
// делом; работник стоит на месте, пока бой; время вышло — выполнено,
// работник погиб — провал. Поля дела переживают сохранение.
// ------------------------------------------------------------
void testErrandsToVillagers() {
    group("поручения у жителей: «доставь» и «защити» — выдача, ход, сдача, провал");
    world::blocks();
    items::items();
    npc::npcRegistry();
    mobs::mobRegistry();
    char m[240];

    u64 SEED = 0;
    glm::ivec2 cell{ 0 };
    for (u64 k = 0; k < 40 && SEED == 0; ++k) {
        const u64 s = 0xE44Dull + k * 104729ull;
        const world::SliceSite& v = world::slicePlan(s).at(world::SliceRole::StartVillage);
        if (v.exists) { SEED = s; cell = v.cell; }
    }
    check(SEED != 0, "мир со стартовой деревней нашёлся");
    if (SEED == 0) return;

    // Стартовая деревня — с кузнецом и лекарем при любом укладе (решение
    // автора 22 октября 2026): лесная по месту их не держит.
    {
        u32 worlds = 0, withSmith = 0, woodland = 0;
        std::vector<world::Household> roster;
        for (u64 k = 0; k < 24; ++k) {
            const u64 s2 = 0x57A7ull + k * 7919ull;
            const world::SliceSite& v = world::slicePlan(s2).at(world::SliceRole::StartVillage);
            if (!v.exists) continue;
            world::TerrainGenerator g2(s2);
            const world::VillageSite site = world::villageAt(v.cell.x, v.cell.y, s2, &g2);
            if (!site.exists) continue;
            ++worlds;
            woodland += site.style == world::VillageStyle::Woodland ? 1u : 0u;
            world::villageRoster(site, v.cell.x, v.cell.y, s2, roster);
            bool smith = false, healer = false;
            for (const world::Household hh : roster) {
                smith = smith || hh == world::Household::Smith;
                healer = healer || hh == world::Household::Healer;
            }
            withSmith += smith && healer ? 1u : 0u;
        }
        std::snprintf(m, sizeof(m), "стартовых деревень %u (лесных %u) — с кузнецом и лекарем %u",
                      worlds, woodland, withSmith);
        check(worlds >= 12 && woodland > 0 && withSmith == worlds, m);
    }

    jobs::gJobs.start(2);
    world::ChunkManager wd(SEED, 2);
    const world::TerrainGenerator& gen = wd.generator();
    settlement::Settlements store;
    settlement::Settlement* live = store.at(gen, cell.x, cell.y, SEED);
    check(live != nullptr, "деревня построена");
    if (!live || !loadAroundWell(wd, live->site)) { jobs::gJobs.stop(); return; }

    ecs::Registry reg;
    reg.setService(&store);
    const glm::vec3 well{ (f32)live->site.center.x + 0.5f, (f32)live->site.center.y + 1.f,
                          (f32)live->site.center.z + 0.5f };
    player::Player pl;
    pl.init(reg, well);
    const ecs::Entity p = pl.entity();

    // Раздатчик — староста деревни, жители — по ключу особи.
    u64 giverKey = 0;
    for (const settlement::Resident& r : live->residents)
        if (r.alive && r.job == settlement::Profession::Elder && giverKey == 0) giverKey = r.key;
    if (giverKey == 0) giverKey = live->residents.front().key;
    auto villager = [&](u16 type, u64 key, const glm::vec3& at) {
        const ecs::Entity e = reg.create();
        reg.add(e, ecs::Transform{ at });
        npc::NpcTag tag;
        tag.id = type;
        tag.persistKey = key;
        tag.home = live->id;
        reg.add(e, tag);
        reg.add(e, npc::NpcAI{});
        reg.add(e, ecs::Health{ 20.f, 20.f, 0.f, 0.f });
        reg.add(e, ecs::Velocity{});
        reg.add(e, ecs::NPCTag{});
        reg.setStableId(e, ecs::keyedStableId(content::STABLE_NPC, key));
        return e;
    };
    const ecs::Entity giver = villager(npc::NPC_QUEST_GIVER, giverKey, well + glm::vec3(2.f, 0.f, 0.f));
    auto choose = [&](ecs::Entity who, npc::DialogueAction want) {
        const char* root = npc::npcRegistry().get(reg.get<npc::NpcTag>(who)->id).dialogueRoot;
        if (!npc::startDialogue(reg, wd, (u32)p, (u32)who, root)) return false;
        auto* d = reg.get<npc::ActiveDialogue>(p);
        for (int step = 0; d && d->active && step < 6; ++step) {
            const npc::DialogueNode* n = d->findNode(d->currentNodeId);
            if (!n) break;
            const npc::DialogueChoice* pick = nullptr;
            for (const npc::DialogueChoice& c : n->choices)
                if (c.action == want) pick = &c;
            if (pick) {
                const npc::DialogueChoice c = *pick;
                npc::applyChoice(reg, wd, *d, c);
                npc::endDialogue(reg, (u32)p);
                return true;
            }
            const npc::DialogueChoice* next = nullptr;
            for (const npc::DialogueChoice& c : n->choices)
                if (c.action == npc::DialogueAction::None && c.nextNodeId != 0) { next = &c; break; }
            if (!next) break;
            const npc::DialogueChoice c = *next;
            npc::applyChoice(reg, wd, *d, c);
        }
        npc::endDialogue(reg, (u32)p);
        return false;
    };
    auto offer = [&](bool deliver, u64 seed) {
        quests::QuestGenOptions o{};
        o.giverId      = reg.stableId(giver);
        o.ownerId      = reg.stableId(p);
        o.giverPos     = glm::ivec3(glm::floor(well));
        o.allowKill    = o.allowCollect = o.allowExplore = false;
        o.allowDeliver = deliver;
        o.allowDefend  = !deliver;
        o.village      = live;
        o.giverKey     = giverKey;
        o.seed         = seed;
        const ecs::Entity qe = quests::generateQuest(reg, wd, o);
        if (auto* ai = reg.get<npc::NpcAI>(giver)) { ai->offerTo(reg.stableId(p), (u32)qe); ai->offerCooldown = 0.f; }
        return qe;
    };
    auto* inv = reg.get<items::Inventory>(p);
    auto* log = reg.get<quests::QuestLog>(p);
    check(inv && log, "у игрока сумка и журнал");
    if (!inv || !log) { jobs::gJobs.stop(); return; }

    // ---- «Доставь»: кому и что ----
    quests::Errand e{};
    const bool picked = quests::pickDelivery(*live, giverKey, 7, e);
    const settlement::Resident* to = picked ? live->resident(e.partnerKey) : nullptr;
    bool fromCraft = false;
    if (to)
        for (const settlement::Stock& in : settlement::professions().get(to->job).inputs)
            fromCraft = fromCraft || in.itemId == e.itemId;
    std::snprintf(m, sizeof(m), "«доставь»: %s, %u — %s со склада (%u), получатель жив и не раздатчик",
                  e.itemId ? items::itemKey(e.itemId) : "-", e.count,
                  fromCraft ? "вход его ремесла" : "еда", picked ? live->stockOf(e.itemId) : 0u);
    check(picked && to && to->alive && e.partnerKey != giverKey && live->stockOf(e.itemId) >= e.count &&
          (fromCraft || items::items().isFood(e.itemId)), m);

    ecs::Entity dq = offer(true, 11);
    quests::Quest* q = reg.get<quests::Quest>(dq);
    check(q && q->tmpl.type == quests::QuestType::Deliver && q->partnerKey != 0 &&
          q->tmpl.requiredCount > 0 && q->villageId == live->id,
          "староста предлагает «доставь»: вещь, сколько и кому");
    if (!q || q->tmpl.type != quests::QuestType::Deliver) { jobs::gJobs.stop(); return; }
    const u16 item = q->tmpl.targetItemId;
    const u32 need = (u32)q->tmpl.requiredCount;
    const u64 toKey = q->partnerKey;
    const u32 stockBefore = live->stockOf(item);
    const u32 bagBefore = inv->countOf(item);
    check(choose(giver, npc::DialogueAction::AcceptQuest) && q->state == quests::QuestState::Active &&
          live->stockOf(item) == stockBefore - need && inv->countOf(item) == bagBefore + need,
          "взял — вещь со склада деревни в сумке, склад убыл ровно на неё");
    quests::syncCarriedProgress(reg, (u32)p);
    check(q->state == quests::QuestState::Active && q->progress == (i32)need,
          "с вещью в сумке задание не «выполнено»: его сдают получателю, строка цели ведёт к его дому");

    const settlement::Resident* recv = live->resident(toKey);
    const ecs::Entity rcv = villager(recv->npcType, toKey, recv->home + glm::vec3(0.f, 1.f, 0.f));
    check(!choose(giver, npc::DialogueAction::CompleteQuest), "старосте «доставь» не сдаётся");
    inv->removeItem(item, (u16)need);
    check(!choose(rcv, npc::DialogueAction::CompleteQuest), "получателю без вещи — тоже");
    inv->addItem(item, (u16)need);
    auto ownOf = [&](u64 key, u16 id) {
        u32 n = 0;
        if (const settlement::Resident* r = live->resident(key))
            for (const settlement::Stock& s : r->own) if (s.itemId == id) n += s.count;
        return n;
    };
    const u32 ownBefore = ownOf(toKey, item);
    const u64 goldBefore = reg.get<items::Wallet>(p) ? reg.get<items::Wallet>(p)->gold : 0;
    const bool handed = choose(rcv, npc::DialogueAction::CompleteQuest);
    bool stillActive = false;
    for (const ecs::Entity qe : log->activeQuests) stillActive = stillActive || qe == dq;
    const u64 goldAfter = reg.get<items::Wallet>(p) ? reg.get<items::Wallet>(p)->gold : 0;
    std::snprintf(m, sizeof(m), "сдал получателю: вещь у него (%u → %u), в сумке %u, золото %llu → %llu",
                  ownBefore, ownOf(toKey, item), inv->countOf(item),
                  (unsigned long long)goldBefore, (unsigned long long)goldAfter);
    check(handed && !stillActive && ownOf(toKey, item) == ownBefore + need &&
          inv->countOf(item) == bagBefore && goldAfter > goldBefore, m);

    // ---- Доставленное мастеру идёт в дело: ремесло берёт своё раньше склада ----
    if (fromCraft) {
        settlement::Settlement copy = *live;
        settlement::Resident* cr = copy.resident(toKey);
        const settlement::ProfessionDef& d = settlement::professions().get(cr->job);
        u32 ownIn = 0;
        for (const settlement::Stock& in : d.inputs) {
            settlement::takeStock(copy.stock, in.itemId, copy.stockOf(in.itemId));
            if (in.itemId == item) ownIn = ownOf(toKey, item);
        }
        auto ownCopy = [&](u16 id) {
            u32 n = 0;
            for (const settlement::Stock& st : cr->own) if (st.itemId == id) n += st.count;
            return n;
        };
        const bool onlyThis = d.inputs.size() == 1;
        const f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
        settlement::advance(copy, std::floor(copy.simulatedTo / DAY) * DAY + DAY + 1.0);
        std::snprintf(m, sizeof(m), "ремесло получателя без склада — из своего: %s было %u, стало %u",
                      items::itemKey(item), ownIn, ownCopy(item));
        check(!onlyThis || ownCopy(item) + (u32)need <= ownIn, m);
    }

    // ---- Одно «доставь» на деревню в сутки; получатель умер — провал ----
    {
        dq = offer(true, 23);
        q = reg.get<quests::Quest>(dq);
        if (q) choose(giver, npc::DialogueAction::AcceptQuest);
        const bool sameDay = q && q->tmpl.type == quests::QuestType::Deliver &&
                             q->state == quests::QuestState::Available;
        const f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
        store.setTime(store.time() + DAY);
        if (q) choose(giver, npc::DialogueAction::AcceptQuest);
        const bool took = q && q->tmpl.type == quests::QuestType::Deliver &&
                          q->state == quests::QuestState::Active;
        check(sameDay && took, "одно «доставь» на деревню в сутки: второе в тот же день не берётся, назавтра — да");
        settlement::Resident* r = took ? live->resident(q->partnerKey) : nullptr;
        if (r) r->alive = false;
        const sim::ParticipantView me{ p, well, {} };
        // Проваленное уходит из журнала в историю (quests::failQuest):
        // сущность задания — прочь, поэтому номер — заранее.
        const u32 qid = q ? q->id : 0;
        std::vector<quests::LostQuest> lostNow;
        quests::tickErrands(reg, wd, me, sim::one(me), 0.1f, &lostNow);
        q = nullptr;
        const bool failed = !reg.alive(dq) && !log->history.empty() &&
                            log->history.back().id == qid &&
                            log->history.back().state == quests::QuestState::Failed;
        check(r && failed && lostNow.size() == 1 && lostNow[0].why == quests::LostWhy::PartnerDied,
              "получатель умер — «доставь» провалено: в историю, из журнала, игроку названо");
        if (r) r->alive = true;
        log->clear();
    }

    // ---- «Защити»: работник, место, стая ----
    quests::Errand w{};
    const bool hasWorker = quests::pickGuardedWorker(*live, giverKey, 5, w);
    const settlement::Resident* wr = hasWorker ? live->resident(w.partnerKey) : nullptr;
    check(hasWorker && wr && wr->alive &&
          settlement::professions().get(wr->job).site != settlement::SiteKind::None,
          "«защити»: работник с местом добычи");
    ecs::Entity fq = offer(false, 31);
    q = reg.get<quests::Quest>(fq);
    const bool isDefend = q && q->tmpl.type == quests::QuestType::Defend && q->tmpl.targetMobId != 0 &&
                          mobs::mobRegistry().get(q->tmpl.targetMobId).hostile;
    check(isDefend, "староста предлагает «защити»: работник, место и стая из враждебных тварей");
    if (!isDefend || !choose(giver, npc::DialogueAction::AcceptQuest)) { jobs::gJobs.stop(); return; }
    {
        config::Language was = config::settingsConst().language;
        config::L().setLanguage(config::Language::Russian);
        const std::string desc = quests::questDescription(*q);
        const std::string job = config::lowercase(config::tr(
            settlement::professions().get((settlement::Profession)q->partnerJob).name));
        std::snprintf(m, sizeof(m), "в описании — кто и где: «%s»", desc.c_str());
        check(desc.find(job) != std::string::npos && desc.find("днём") != std::string::npos, m);
        config::L().setLanguage(was);
    }

    const glm::ivec3 site = q->tmpl.targetLocation;
    const glm::vec3 siteAt{ (f32)site.x + 0.5f, (f32)gen.reliefHeight(site.x, site.z) + 1.f,
                            (f32)site.z + 0.5f };
    if (!loadUntilReady(wd, siteAt, site.x, site.z)) {
        check(false, "место работы так и не построилось");
        jobs::gJobs.stop();
        return;
    }
    const settlement::Resident* guarded = live->resident(q->partnerKey);
    const ecs::Entity worker = villager(guarded->npcType, q->partnerKey, siteAt + glm::vec3(12.f, 0.f, 0.f));
    auto* wai = reg.get<npc::NpcAI>(worker);
    const sim::ParticipantView near{ p, siteAt + glm::vec3(5.f, 0.f, 0.f), {} };
    // Защитник пришёл ночью — работник дома; днём — выходит на место,
    // даже если сегодня уже работал.
    {
        const f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
        store.setTime(DAY * 10.0 + DAY * 0.9);
        quests::tickErrands(reg, wd, near, sim::one(near), 0.1f);
        const bool nightStays = wai->state != npc::NpcAI::Work;
        store.setTime(DAY * 10.0 + DAY * 0.5);
        quests::tickErrands(reg, wd, near, sim::one(near), 0.1f);
        const glm::vec3 to = wai->workSpot - siteAt;
        check(nightStays && wai->state == npc::NpcAI::Work && wai->workPhase == npc::NpcAI::ToSite &&
              std::sqrt(to.x * to.x + to.z * to.z) < 2.f && q->defendStage == quests::DEFEND_WAITING,
              "ночью работник не выходит; днём защитник у места — работник идёт туда, стаи ещё нет");
    }
    // Дошёл: на месте и за делом.
    reg.get<ecs::Transform>(worker)->position = siteAt;
    wai->workPhase = npc::NpcAI::AtWork;
    wai->workSpot = siteAt;
    wai->workTimer = 5.f;
    auto packAround = [&]() {
        u32 n = 0;
        auto& mp = reg.pool<mobs::MobTag>();
        for (usize i = 0; i < mp.size(); ++i) {
            const ecs::Entity me = mp.entityAt((u32)i);
            const auto* tf = reg.get<ecs::Transform>(me);
            if (mp.at((u32)i).id == q->tmpl.targetMobId && tf && glm::length(tf->position - siteAt) < 24.f) ++n;
        }
        return n;
    };
    const sim::ParticipantView far{ p, siteAt + glm::vec3(60.f, 0.f, 0.f), {} };
    quests::tickErrands(reg, wd, far, sim::one(far), 0.1f);
    check(q->defendStage == quests::DEFEND_WAITING && packAround() == 0, "участник далеко — стая не выходит");
    quests::tickErrands(reg, wd, near, sim::one(near), 0.1f);
    const u32 pack = packAround();
    std::snprintf(m, sizeof(m), "участник у места — стая из %u (по сложности мира — %u), работник держится места",
                  pack, quests::defendPackSize());
    check(q->defendStage == quests::DEFEND_UNDER_ATTACK && pack >= 1 &&
          pack <= quests::defendPackSize() && wai->holdAtWork, m);

    // Работник с места не уходит, пока бой (npc::NpcAI::holdAtWork); тот
    // же без защиты в то же время уходит домой.
    {
        world::DayCycle day;
        const ecs::Entity free = villager(guarded->npcType, q->partnerKey ^ 0x5A5Aull,
                                          siteAt + glm::vec3(0.f, 0.f, 3.f));
        auto* fai = reg.get<npc::NpcAI>(free);
        *fai = *wai;
        fai->holdAtWork = false;
        fai->workSpot = siteAt + glm::vec3(0.f, 0.f, 3.f);
        for (int i = 0; i < 6 * 60; ++i) {
            wai->holdAtWork = true;   // так держит его ход задания каждый такт
            npc::updateNpcs(wd, reg, sim::one(near), day, 1.f / 60.f);
        }
        std::snprintf(m, sizeof(m), "прикрывают — работник на месте шесть секунд при работе на пять, "
                      "стая рядом (%d/%d), без защиты — бежит или ушёл (%d/%d)", (int)wai->state,
                      (int)wai->workPhase, (int)fai->state, (int)fai->workPhase);
        check(wai->state == npc::NpcAI::Work && wai->workPhase == npc::NpcAI::AtWork &&
              (fai->state != npc::NpcAI::Work || fai->workPhase != npc::NpcAI::AtWork), m);
        reg.destroy(free);
    }

    // Сохранение посреди боя: дело и его ход — те же.
    {
        q->defendTimer = 12.5f;
        save::ByteWriter wr2;
        save::serializePlayer(wr2, reg, p);
        ecs::Registry reg2;
        const ecs::Entity p2 = reg2.create();
        save::ByteReader rd(wr2.data());
        const bool read = save::deserializePlayer(rd, reg2, p2);
        const quests::Quest* back = nullptr;
        if (const auto* l2 = reg2.get<quests::QuestLog>(p2))
            for (const ecs::Entity qe : l2->activeQuests)
                if (const auto* qq = reg2.get<quests::Quest>(qe); qq && qq->id == q->id) back = qq;
        check(read && back && back->villageId == q->villageId && back->partnerKey == q->partnerKey &&
              back->partnerJob == q->partnerJob && back->defendStage == quests::DEFEND_UNDER_ATTACK &&
              back->defendTimer == 12.5f, "сохранение: деревня, житель, ремесло и ход боя — те же");
    }

    // Стаю перебили (или её нет после загрузки: твари не сохраняются) —
    // выходит следующая волна, время идёт дальше.
    {
        auto& mp = reg.pool<mobs::MobTag>();
        for (usize i = 0; i < mp.size(); ++i)
            if (auto* hp = reg.get<ecs::Health>(mp.entityAt((u32)i))) hp->current = 0.f;
        const f32 before = q->defendTimer;
        quests::tickErrands(reg, wd, near, sim::one(near), 0.1f);
        u32 alive = 0;
        for (usize i = 0; i < mp.size(); ++i) {
            const auto* hp = reg.get<ecs::Health>(mp.entityAt((u32)i));
            const auto* tf = reg.get<ecs::Transform>(mp.entityAt((u32)i));
            if (hp && tf && hp->current > 0.f && mp.at((u32)i).id == q->tmpl.targetMobId &&
                glm::length(tf->position - siteAt) < 24.f) ++alive;
        }
        check(alive >= 1 && q->defendStage == quests::DEFEND_UNDER_ATTACK && q->defendTimer < before,
              "стаю перебили — выходит следующая волна, время идёт");
    }

    // Защитник ушёл — бой не досчитывается сам: начнётся заново.
    {
        const f32 keep = q->defendTimer;
        const sim::ParticipantView gone{ p, siteAt + glm::vec3(80.f, 0.f, 0.f), {} };
        quests::tickErrands(reg, wd, gone, sim::one(gone), 0.1f);
        check(q->state == quests::QuestState::Active && q->defendStage == quests::DEFEND_WAITING &&
              q->progress == 0 && !wai->holdAtWork,
              "ушёл от места посреди боя — задание не выполнено, бой начнётся заново");
        quests::tickErrands(reg, wd, near, sim::one(near), 0.1f);
        check(q->defendStage == quests::DEFEND_UNDER_ATTACK && wai->holdAtWork,
              "вернулся — стая выходит снова");
        (void)keep;
    }

    // Время вышло — выполнено, работник отпущен.
    for (int i = 0; i < 4000 && q->state == quests::QuestState::Active; ++i)
        quests::tickErrands(reg, wd, near, sim::one(near), 0.1f);
    check(q->state == quests::QuestState::Completed && q->progress == q->tmpl.requiredCount &&
          !wai->holdAtWork, "продержался — «защити» выполнено, работник отпущен");

    // Работник погиб — провал.
    {
        fq = offer(false, 47);
        quests::Quest* q2 = reg.get<quests::Quest>(fq);
        const bool took = q2 && q2->tmpl.type == quests::QuestType::Defend &&
                          choose(giver, npc::DialogueAction::AcceptQuest);
        bool failed = false;
        if (took) {
            q2->defendStage = quests::DEFEND_UNDER_ATTACK;
            q2->defendTimer = 30.f;
            const ecs::Entity w2 = q2->partnerKey == q->partnerKey ? worker
                : villager(live->resident(q2->partnerKey)->npcType, q2->partnerKey, siteAt);
            reg.get<ecs::Health>(w2)->current = 0.f;
            const u32 qid = q2->id;
            quests::tickErrands(reg, wd, near, sim::one(near), 0.1f);
            failed = !reg.alive(fq) && !log->history.empty() && log->history.back().id == qid &&
                     log->history.back().state == quests::QuestState::Failed;
        }
        check(took && failed, "работник погиб — «защити» провалено и ушло в историю");
    }
    (void)rcv;
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Поручение идёт за переехавшим жителем (INTEG-002, б)
// ------------------------------------------------------------
//
// Решение автора 2 ноября 2026: получатель «доставь» или работник
// «защити», ушедший к соседям, не погиб — пока он в пути, задание ждёт,
// пришёл — цель задания у его нового дома (у «защити» — у места его
// ремесла там), и сдаётся «доставь» ему и там. Проваливается задание
// только настоящей смертью.
void testErrandFollowsMovedResident() {
    group("поручение идёт за переехавшим жителем: в пути — ждёт, у соседей — цель там (INTEG-002, б)");
    world::blocks();
    items::items();
    npc::npcRegistry();
    mobs::mobRegistry();
    char m[240];

    constexpr u64 SEED = 0x2A0D;
    jobs::gJobs.start(2);
    world::ChunkManager wd(SEED, 2);
    settlement::Settlements store;
    store.setTime(10.5 * (f64)world::DayCycle::DAY_LENGTH_SEC);
    settlement::Settlement* from = nullptr;
    for (i32 r = 0; r < 8 && !from; ++r)
        for (i32 a = -r; a <= r && !from; ++a)
            for (i32 b = -r; b <= r && !from; ++b) {
                if (std::max(std::abs(a), std::abs(b)) != r) continue;
                settlement::Settlement* s = store.at(wd.generator(), a, b, SEED);
                if (s && !s->links.empty() && s->residents.size() > 3) from = s;
            }
    settlement::Settlement* to = from ? store.find(from->links.front().to) : nullptr;
    check(from && to && settlement::regionOf(from->id) == settlement::regionOf(to->id),
          "поселение с соседом своего региона нашлось");
    if (!from || !to) { jobs::gJobs.stop(); return; }

    ecs::Registry reg;
    reg.setService(&store);
    const glm::vec3 far{ (f32)from->site.center.x + 400.5f, (f32)from->site.center.y + 1.f,
                         (f32)from->site.center.z + 0.5f };
    player::Player pl;
    pl.init(reg, far);
    const ecs::Entity p = pl.entity();
    auto* log = reg.get<quests::QuestLog>(p);
    auto* inv = reg.get<items::Inventory>(p);
    check(log && inv, "у игрока журнал и сумка");
    if (!log || !inv) { jobs::gJobs.stop(); return; }
    const sim::ParticipantView me{ p, far, {} };

    // Житель из `from`: для «защити» — с местом ремесла, для «доставь» —
    // любой, кроме того.
    u64 workerKey = 0, recvKey = 0;
    for (const settlement::Resident& r : from->residents) {
        if (!r.alive || r.job == settlement::Profession::Elder) continue;
        const settlement::ProfessionDef& d = settlement::professions().get(r.job);
        if (workerKey == 0 && d.site != settlement::SiteKind::None && from->siteOf(d.site)) workerKey = r.key;
        else if (recvKey == 0) recvKey = r.key;
    }
    check(workerKey != 0 && recvKey != 0, "получатель и работник с местом ремесла нашлись");
    if (workerKey == 0 || recvKey == 0) { jobs::gJobs.stop(); return; }

    u16 food = items::ITEM_NONE;
    for (u16 id = 1; id < items::ITEM_COUNT && food == items::ITEM_NONE; ++id)
        if (items::items().isFood(id)) food = id;
    auto errand = [&](quests::QuestType type, u64 key, u32 id) {
        const settlement::Resident* r = from->resident(key);
        quests::Quest q;
        q.id = id;
        q.state = quests::QuestState::Active;
        q.tmpl.type = type;
        q.tmpl.requiredCount = type == quests::QuestType::Deliver ? 1 : 30;
        q.tmpl.targetItemId = type == quests::QuestType::Deliver ? food : items::ITEM_NONE;
        q.ownerId = reg.stableId(p);
        q.rewards.gold = 30;
        q.villageId = from->id;
        q.partnerKey = key;
        q.partnerJob = (u8)r->job;
        const settlement::Site* site = from->siteOf(settlement::professions().get(r->job).site);
        q.tmpl.targetLocation = glm::ivec3(glm::floor(type == quests::QuestType::Deliver || !site
                                                          ? r->home : site->at));
        const ecs::Entity e = reg.create();
        reg.add(e, q);
        log->activeQuests.push_back(e);
        return e;
    };
    const ecs::Entity dq = errand(quests::QuestType::Deliver, recvKey, 0xE4201u);
    const ecs::Entity fq = errand(quests::QuestType::Defend, workerKey, 0xE4202u);
    const glm::ivec3 dWas = reg.get<quests::Quest>(dq)->tmpl.targetLocation;
    const glm::ivec3 fWas = reg.get<quests::Quest>(fq)->tmpl.targetLocation;
    auto active = [&](ecs::Entity e) {
        const quests::Quest* q = reg.alive(e) ? reg.get<quests::Quest>(e) : nullptr;
        return q && q->state == quests::QuestState::Active;
    };

    // Ушли: из residents — в leaving, как уходит переселенец.
    auto leave = [&](u64 key) {
        for (usize k = 0; k < from->residents.size(); ++k)
            if (from->residents[k].key == key) {
                settlement::Migrant mg;
                mg.who = from->residents[k];
                mg.to = to->id;
                mg.arrives = 11;
                from->leaving.push_back(mg);
                from->departed.insert(std::lower_bound(from->departed.begin(), from->departed.end(), key), key);
                from->residents.erase(from->residents.begin() + (std::ptrdiff_t)k);
                return;
            }
    };
    // Бой «защити» шёл, когда работник ушёл: у прежнего места он не в
    // счёт.
    if (quests::Quest* f = reg.get<quests::Quest>(fq)) {
        f->defendStage = quests::DEFEND_UNDER_ATTACK;
        f->defendTimer = 5.f;
        f->progress = 3;
    }
    leave(recvKey);
    leave(workerKey);
    std::vector<quests::LostQuest> lost;
    quests::tickErrands(reg, wd, me, sim::one(me), 0.1f, &lost);
    check(lost.empty() && active(dq) && active(fq) &&
          reg.get<quests::Quest>(dq)->tmpl.targetLocation == dWas &&
          reg.get<quests::Quest>(fq)->tmpl.targetLocation == fWas &&
          reg.get<quests::Quest>(fq)->defendStage == quests::DEFEND_WAITING &&
          reg.get<quests::Quest>(fq)->progress == 0,
          "в пути к соседям — задания ждут: не провалены, цель прежняя, бой «защити» — заново");

    // Пришли: у соседа, дом — у его колодца; там же — место ремесла.
    auto arrive = [&](u64 key, const glm::vec3& home) {
        for (usize k = 0; k < from->leaving.size(); ++k)
            if (from->leaving[k].who.key == key) {
                settlement::Resident r = from->leaving[k].who;
                r.home = home;
                to->residents.push_back(r);
                from->leaving.erase(from->leaving.begin() + (std::ptrdiff_t)k);
                return;
            }
    };
    const glm::vec3 newHome = glm::vec3(to->site.center) + glm::vec3(3.5f, 1.f, 2.5f);
    arrive(recvKey, newHome);
    arrive(workerKey, newHome + glm::vec3(2.f, 0.f, 0.f));
    quests::tickErrands(reg, wd, me, sim::one(me), 0.1f, &lost);
    const settlement::Resident* moved = to->resident(workerKey);
    const settlement::Site* newSite =
        moved ? to->siteOf(settlement::professions().get(moved->job).site) : nullptr;
    const glm::ivec3 fWant = glm::ivec3(glm::floor(newSite ? newSite->at : moved ? moved->home : glm::vec3(0.f)));
    const quests::Quest* d = active(dq) ? reg.get<quests::Quest>(dq) : nullptr;
    const quests::Quest* f = active(fq) ? reg.get<quests::Quest>(fq) : nullptr;
    std::snprintf(m, sizeof(m), "у соседей — цель там: «доставь» (%d,%d) у дома, «защити» (%d,%d) у %s",
                  d ? d->tmpl.targetLocation.x : 0, d ? d->tmpl.targetLocation.z : 0,
                  f ? f->tmpl.targetLocation.x : 0, f ? f->tmpl.targetLocation.z : 0,
                  newSite ? "места ремесла" : "дома");
    check(lost.empty() && d && f && d->tmpl.targetLocation == glm::ivec3(glm::floor(newHome)) &&
          f->tmpl.targetLocation == fWant && f->defendStage == quests::DEFEND_WAITING &&
          d->villageId == from->id, m);

    // Сдаётся получателю и у соседей: он тот же человек, ключ — прежний.
    inv->addItem(food, 1);
    check(d && quests::turnsInWith(*d, ecs::keyedStableId(content::STABLE_NPC, recvKey), inv),
          "«доставь» сдаётся переехавшему получателю");
    const quests::Quest dLater = d ? *d : quests::Quest{};

    // Сдача — разговором с ним у соседей: платит казна деревни задания
    // (раздатчика), её память о помощи, а вещь — получателю в руки.
    {
        const settlement::Resident* rr = to->resident(recvKey);
        const ecs::Entity rcv = reg.create();
        reg.add(rcv, ecs::Transform{ far + glm::vec3(1.f, 0.f, 0.f) });
        npc::NpcTag tag;
        tag.id = rr->npcType;
        tag.persistKey = recvKey;
        tag.home = to->id;
        reg.add(rcv, tag);
        reg.add(rcv, npc::NpcAI{});
        reg.add(rcv, ecs::Health{ 20.f, 20.f, 0.f, 0.f });
        reg.add(rcv, ecs::Velocity{});
        reg.add(rcv, ecs::NPCTag{});
        reg.setStableId(rcv, ecs::keyedStableId(content::STABLE_NPC, recvKey));
        from->put(items::ITEM_GOLD_COIN, 500);
        const u32 coinsA = from->stockOf(items::ITEM_GOLD_COIN), coinsB = to->stockOf(items::ITEM_GOLD_COIN);
        auto ownFood = [&]() {
            u32 n = 0;
            if (const settlement::Resident* x = to->resident(recvKey))
                for (const settlement::Stock& st : x->own) if (st.itemId == food) n += st.count;
            return n;
        };
        const u32 ownBefore = ownFood();
        const u64 goldBefore = reg.get<items::Wallet>(p) ? reg.get<items::Wallet>(p)->gold : 0;
        bool handed = false;
        const char* root = npc::npcRegistry().get(tag.id).dialogueRoot;
        if (npc::startDialogue(reg, wd, (u32)p, (u32)rcv, root)) {
            auto* dl = reg.get<npc::ActiveDialogue>(p);
            for (int step = 0; dl && dl->active && step < 6 && !handed; ++step) {
                const npc::DialogueNode* n = dl->findNode(dl->currentNodeId);
                if (!n) break;
                const npc::DialogueChoice* pick = nullptr;
                const npc::DialogueChoice* next = nullptr;
                for (const npc::DialogueChoice& c : n->choices) {
                    if (c.action == npc::DialogueAction::CompleteQuest) pick = &c;
                    if (!next && c.action == npc::DialogueAction::None && c.nextNodeId != 0) next = &c;
                }
                const npc::DialogueChoice c = pick ? *pick : next ? *next : npc::DialogueChoice{};
                if (!pick && !next) break;
                npc::applyChoice(reg, wd, *dl, c);
                handed = pick != nullptr;
            }
            npc::endDialogue(reg, (u32)p);
        }
        const u64 goldAfter = reg.get<items::Wallet>(p) ? reg.get<items::Wallet>(p)->gold : 0;
        std::snprintf(m, sizeof(m), "сдано у соседей: золото %llu → %llu, казна задания %u → %u, соседей %u → %u, "
                      "у получателя еды %u → %u",
                      (unsigned long long)goldBefore, (unsigned long long)goldAfter, coinsA,
                      from->stockOf(items::ITEM_GOLD_COIN), coinsB, to->stockOf(items::ITEM_GOLD_COIN), ownBefore,
                      ownFood());
        check(handed && !active(dq) && goldAfter > goldBefore &&
                  from->stockOf(items::ITEM_GOLD_COIN) + (u32)(goldAfter - goldBefore) == coinsA &&
                  to->stockOf(items::ITEM_GOLD_COIN) == coinsB && ownFood() == ownBefore + 1, m);
        check(store.remembersHelp(from->id, reg.stableId(p)) && !store.remembersHelp(to->id, reg.stableId(p)),
              "помощь помнит деревня задания, а не та, где живёт получатель");
        reg.destroy(rcv);
    }

    // Умер у соседей — вот теперь провал (то же «доставь», взятое снова).
    const ecs::Entity dq2 = reg.create();
    {
        quests::Quest again = dLater;
        again.id = 0xE4203u;
        again.state = quests::QuestState::Active;
        reg.add(dq2, again);
        log->activeQuests.push_back(dq2);
    }
    lost.clear();
    if (settlement::Resident* r = to->resident(recvKey)) r->alive = false;
    quests::tickErrands(reg, wd, me, sim::one(me), 0.1f, &lost);
    check(!active(dq2) && active(fq) && lost.size() == 1 && lost[0].why == quests::LostWhy::PartnerDied,
          "получатель умер у соседей — «доставь» провалено, «защити» — нет");
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Шов 8: беда открыта, пока поручение о ней живо (RC-01; INTEG-001)
// ------------------------------------------------------------
//
// Одна причина — одно поручение (ROADMAP 3.2.1, шаг 9): пока поручение о
// беде взято, второго о ней нет. Поручение не живёт вечно — погиб
// раздатчик, и оно ушло из журнала (INTEG-001), — и тогда беда снова
// открыта: деревня просит о ней снова. Прежде задание погибшего висело
// в журнале навсегда и запирало беду с ним.
void testTroubleStaysOpenWhileQuestLives() {
    group("шов 8: беда открыта, пока поручение о ней живо; ушло со смертью раздатчика — просят снова");
    world::blocks();
    items::items();
    npc::npcRegistry();
    mobs::mobRegistry();
    char m[240];

    u64 SEED = 0;
    glm::ivec2 cell{ 0 };
    for (u64 k = 0; k < 40 && SEED == 0; ++k) {
        const u64 s = 0x8B4Eull + k * 104729ull;
        const world::SliceSite& v = world::slicePlan(s).at(world::SliceRole::StartVillage);
        if (v.exists) { SEED = s; cell = v.cell; }
    }
    check(SEED != 0, "мир со стартовой деревней нашёлся");
    if (SEED == 0) return;
    world::ChunkManager wd(SEED, 1);
    settlement::Settlements store;
    store.setTime(3.5 * (f64)world::DayCycle::DAY_LENGTH_SEC);
    settlement::Settlement* live = store.at(wd.generator(), cell.x, cell.y, SEED);
    check(live != nullptr, "деревня построена");
    if (!live) return;
    ecs::Registry reg;
    reg.setService(&store);
    player::Player pl;
    pl.init(reg, glm::vec3(live->site.center) + glm::vec3(0.5f, 1.f, 0.5f));
    const ecs::Entity p = pl.entity();
    auto* log = reg.get<quests::QuestLog>(p);
    check(log != nullptr, "у участника журнал");
    if (!log) return;

    // Староста — раздатчик; жертва — другой житель.
    u64 elder = 0, victim = 0, other = 0;
    for (const settlement::Resident& r : live->residents) {
        if (!r.alive) continue;
        if (r.job == settlement::Profession::Elder && elder == 0) elder = r.key;
        else if (victim == 0) victim = r.key;
        else if (other == 0) other = r.key;
    }
    check(elder && victim && other, "староста и двое жителей есть");
    if (!elder || !victim || !other) return;
    // Склад полон: нужда не перебивает беду в выборе поручения.
    for (const settlement::Stock& c : live->capacity) {
        const u32 want = std::max(live->reserveOf(c.itemId), 4u) * 2;
        if (live->stockOf(c.itemId) < want) live->put(c.itemId, want - live->stockOf(c.itemId));
    }
    const u64 day = settlement::dayOf(store.time());
    store.markDead(live->id, victim, 0x77);
    const settlement::EventId trouble =
        settlement::eventId(SEED, live->id, settlement::EventType::ResidentKilled, day, victim);

    auto opts = [&](u64 giverKey, u64 seed) {
        quests::QuestGenOptions o;
        o.giverId     = ecs::keyedStableId(content::STABLE_NPC, giverKey);
        o.ownerId     = reg.stableId(p);
        o.giverPos    = live->site.center;
        o.village     = live;
        o.giverKey    = giverKey;
        o.allowDefend = true;
        o.seed        = seed;
        return o;
    };
    // Заговорит ли раздатчик о беде `key` хоть на одном из сорока зёрен.
    auto asksAbout = [&](u64 giverKey, settlement::EventId key, quests::Quest* out = nullptr) {
        for (u64 seed = 1; seed <= 40; ++seed) {
            quests::Quest q{};
            if (quests::causeErrand(reg, wd, opts(giverKey, seed), q) &&
                q.cause == quests::QuestCause::Violence && q.causeKey == key) {
                if (out) *out = q;
                return true;
            }
        }
        return false;
    };

    quests::Quest q1{};
    check(asksAbout(elder, trouble, &q1), "убит житель — староста просит о беде");
    // Взял.
    q1.id      = quests::nextQuestId();
    q1.state   = quests::QuestState::Active;
    q1.giverId = ecs::keyedStableId(content::STABLE_NPC, elder);
    q1.ownerId = reg.stableId(p);
    q1.villageId = live->id;
    const ecs::Entity qe = reg.create();
    reg.add(qe, q1);
    log->addActive(qe);
    check(!asksAbout(other, trouble), "пока поручение о беде взято, второго о ней нет");

    // Староста погиб — его поручение ушло из журнала с причиной.
    store.markDead(live->id, elder, 0x77);
    std::vector<quests::LostQuest> lost;
    quests::resolveGiverFate(reg, p, &lost);
    bool inLog = false;
    for (const ecs::Entity e : log->activeQuests) inLog = inLog || e == qe;
    std::snprintf(m, sizeof(m), "староста погиб — поручение ушло (в журнале: %s, сказано: %zu)",
                  inLog ? "да" : "нет", lost.size());
    check(!inLog && !reg.alive(qe) && lost.size() == 1 && lost[0].why == quests::LostWhy::GiverDied, m);

    // Гибель старосты — тоже беда; на неё ответили, и видна первая:
    // поручения о ней больше нет — деревня просит снова.
    {
        const settlement::EventId elderDeath =
            settlement::eventId(SEED, live->id, settlement::EventType::ResidentKilled, day, elder);
        store.answer(live->id, 0x99, elderDeath, elderDeath);   // как сдача (quests::payReward)
    }
    check(asksAbout(other, trouble), "поручение ушло — беда снова открыта, и о ней просят снова");
}

// ------------------------------------------------------------
// Угрозы в сутках деревни (INTEG-009)
// ------------------------------------------------------------
//
// Решения автора 2 ноября 2026: звери соседнего логова и ночной набег
// уносят жителей в сутках поселения по ключу — одинаково, рядом участник
// или нет, и от «Шире живой мир» не зависят; стража отбивает набег,
// ответ поручением унимает зверей, ниже половины начального числа угрозы
// больше не уносят. Догон одним прыжком — те же смерти, что сутки за
// сутками: цикл не перешагивает сутки угрозы.
void testThreatsInVillageDay() {
    group("угрозы в сутках деревни: логово и набег уносят, стража отбивает, не до пустоты (INTEG-009)");
    world::blocks();
    items::items();
    npc::npcRegistry();
    char m[260];

    constexpr u64 SEED = 0x71A6E;
    constexpr f64 DAY = (f64)world::DayCycle::DAY_LENGTH_SEC;
    world::TerrainGenerator gen(SEED);
    settlement::Settlement base;
    bool found = false;
    for (i32 r = 0; r < 10 && !found; ++r)
        for (i32 a = -r; a <= r && !found; ++a)
            for (i32 b = -r; b <= r && !found; ++b) {
                if (std::max(std::abs(a), std::abs(b)) != r) continue;
                settlement::Settlement s;
                if (!settlement::baseline(gen, a, b, SEED, s) || s.lairs.empty() ||
                    s.count(settlement::Profession::Guard) == 0 || s.founders < 6)
                    continue;
                base = s;
                found = true;
            }
    check(found, "деревня с логовом по соседству и стражей нашлась");
    if (!found) return;
    {
        const settlement::Situation sit = settlement::situationOf(base, &gen);
        check(base.founders == base.residents.size() && sit.threat == settlement::Threat::Beasts,
              "логово из базы — угроза «звери» деревни, начальное число — жители базы");
    }

    // ---- Догон одним прыжком — те же смерти, что сутки за сутками ----
    constexpr u64 DAYS = 400;
    // Унесённые: зверями логова — TakenByBeasts с ячейкой логова,
    // набегом — ResidentKilled без источника.
    bool lairSources = true;
    auto killedIn = [&](const settlement::Report& r, std::vector<std::pair<u64, u64>>& out) {
        for (const settlement::Event& e : r.events) {
            if (e.type == settlement::EventType::TakenByBeasts)
                lairSources = lairSources && std::binary_search(base.lairs.begin(), base.lairs.end(), e.source);
            if (e.type == settlement::EventType::ResidentKilled)
                lairSources = lairSources && e.source == 0;
            if (e.type == settlement::EventType::ResidentKilled || e.type == settlement::EventType::TakenByBeasts)
                out.push_back({ e.day, e.target });
        }
    };
    std::vector<std::pair<u64, u64>> jumpKilled, stepKilled, wideKilled;
    settlement::Settlement jump = base, step = base, wide = base;
    const settlement::Report jr = settlement::advance(jump, (f64)DAYS * DAY + 1.0);
    killedIn(jr, jumpKilled);
    for (u64 d = 1; d <= DAYS; ++d) killedIn(settlement::advance(step, (f64)d * DAY + 1.0), stepKilled);
    {
        const config::Settings saved = config::settingsConst();
        config::settings().graphics.heavyLoad = !saved.wideWorld();
        config::settings().heavyWideWorld = !saved.wideWorld();
        killedIn(settlement::advance(wide, (f64)DAYS * DAY + 1.0), wideKilled);
        config::settings() = saved;
    }
    bool sameAlive = true;
    for (usize k = 0; k < jump.residents.size() && k < step.residents.size(); ++k)
        sameAlive = sameAlive && jump.residents[k].key == step.residents[k].key &&
                    jump.residents[k].alive == step.residents[k].alive;
    std::snprintf(m, sizeof(m), "за %llu суток унесено %zu (сутки за сутками — %zu, «шире» — %zu), прожито "
                  "прыжком %llu суток, живых %u из %u",
                  (unsigned long long)DAYS, jumpKilled.size(), stepKilled.size(), wideKilled.size(),
                  (unsigned long long)jr.livedDays, jump.alive(), jump.founders);
    check(!jumpKilled.empty() && jumpKilled == stepKilled && jumpKilled == wideKilled && sameAlive &&
          jump.residents.size() == step.residents.size(), m);
    // Угроза уносит, пока живых больше половины начального числа: за
    // всё время — не больше founders − founders / 2 (голод — отдельно,
    // переселения у одной деревни нет).
    std::snprintf(m, sizeof(m), "угрозы не опустошают деревню: унесено %zu, не больше %u из %u",
                  jumpKilled.size(), jump.founders - jump.founders / 2, jump.founders);
    check(jumpKilled.size() <= jump.founders - jump.founders / 2, m);
    check(lairSources, "унесённые зверями — с ячейкой своего логова, набегом — без источника");

    // ---- Звери — бедой зверей: угроза «звери», ответ на логово её снимает ----
    {
        settlement::Settlement s = base;
        u64 day = 0;
        settlement::SettlementId lair = settlement::NO_SETTLEMENT;
        for (u64 d = 1; d <= 4000 && day == 0; ++d) {
            const settlement::ThreatToll t = settlement::threatToll(s, d);
            if (t.victim != 0 && t.lair != settlement::NO_SETTLEMENT) { day = d; lair = t.lair; }
        }
        settlement::advance(s, (f64)day * DAY + 1.0);
        u32 taken = 0;
        for (const settlement::Event& e : s.journal) taken += e.type == settlement::EventType::TakenByBeasts ? 1u : 0u;
        const settlement::Situation was = settlement::situationOf(s, &gen);
        // Ответили: проредили это логово — его беда снята.
        settlement::Event a;
        a.type = settlement::EventType::Answered;
        a.day = day;
        a.where = s.id;
        a.source = 1;
        a.target = lair;
        a.id = settlement::eventId(SEED, s.id, a.type, day, lair);
        s.journal.push_back(a);
        for (const settlement::SettlementId l : s.lairs)
            if (l != lair) {
                settlement::Event b = a;
                b.target = l;
                b.id = settlement::eventId(SEED, s.id, b.type, day, l);
                s.journal.push_back(b);
            }
        const settlement::Situation now = settlement::situationOf(s, &gen);
        std::snprintf(m, sizeof(m), "звери унесли (сутки %llu, событий %u): угроза «%s» %u; после ответа — «%s»",
                      (unsigned long long)day, taken, settlement::threatName(was.threat), was.threatLevel,
                      settlement::threatName(now.threat));
        check(day != 0 && taken >= 1 && was.threat == settlement::Threat::Beasts && was.threatLevel >= 1 &&
              now.threat != settlement::Threat::Beasts && now.threat != settlement::Threat::Violence, m);
    }

    // ---- Ниже половины — больше не уносят ----
    {
        settlement::Settlement half = base;
        u32 alive = half.alive();
        for (settlement::Resident& r : half.residents)
            if (alive * 2 > half.founders && r.alive) { r.alive = false; --alive; }
        u32 tolls = 0;
        for (u64 d = 1; d <= 4000; ++d) tolls += settlement::threatToll(half, d).victim != 0 ? 1u : 0u;
        check(tolls == 0, "живых половина — угрозы суток больше никого не уносят");
    }

    // ---- Частоты: звери — раз в BEAST_DAYS, набег — раз в RAID_DAYS, стража отбивает ----
    {
        constexpr u64 N = 8000;
        u32 beasts = 0, raids = 0, raidsBare = 0, quietAnswered = 0;
        settlement::Settlement calm = base;      // звери притихли — деревня свободна
        calm.freed = 1;
        settlement::Settlement bare = calm;      // без стражи
        for (settlement::Resident& r : bare.residents)
            if (r.job == settlement::Profession::Guard) r.job = settlement::Profession::Farmer;
        for (u64 d = 1; d <= N; ++d) {
            const settlement::ThreatToll t = settlement::threatToll(base, d);
            beasts += (t.victim != 0 && t.lair != settlement::NO_SETTLEMENT) ? 1u : 0u;
            raids += settlement::threatToll(calm, d).victim != 0 ? 1u : 0u;
            raidsBare += settlement::threatToll(bare, d).victim != 0 ? 1u : 0u;
        }
        // Ответили поручением на зверей всех логов — SITUATION_RECENT_DAYS
        // суток без зверей.
        settlement::Settlement answered = base;
        constexpr u64 ON = 100;
        for (const settlement::SettlementId l : answered.lairs) {
            settlement::Event e;
            e.type = settlement::EventType::Answered;
            e.day = ON;
            e.where = answered.id;
            e.source = 1;
            e.target = l;
            e.id = settlement::eventId(SEED, answered.id, e.type, ON, l);
            answered.journal.push_back(e);
        }
        for (u64 d = ON; d < ON + settlement::SITUATION_RECENT_DAYS; ++d) {
            const settlement::ThreatToll t = settlement::threatToll(answered, d);
            quietAnswered += (t.victim != 0 && t.lair != settlement::NO_SETTLEMENT) ? 1u : 0u;
        }
        const u32 wantBeasts = (u32)(N / settlement::BEAST_DAYS), wantRaids = (u32)(N / settlement::RAID_DAYS);
        std::snprintf(m, sizeof(m), "за %llu суток: звери %u (ждали около %u), набег без стражи %u (около %u), "
                      "со стражей (%u) %u; после ответа зверей нет: %u",
                      (unsigned long long)N, beasts, wantBeasts, raidsBare, wantRaids,
                      base.count(settlement::Profession::Guard), raids, quietAnswered);
        check(beasts * 10 >= wantBeasts * 7 && beasts * 10 <= wantBeasts * 13 &&
              raidsBare * 10 >= wantRaids * 7 && raidsBare * 10 <= wantRaids * 13 &&
              raids < raidsBare && quietAnswered == 0, m);
    }
}
