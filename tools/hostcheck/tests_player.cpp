// ============================================================
// tools/hostcheck/tests_player.cpp — проверки Galdhold,
// игрок: управление, движение, инвентарь, ремесло, атрибуты.
//
// Общее — tests_common.h, порядок запуска — tests_main.cpp.
// ============================================================
#include "tests_common.h"
#include "sim/keyed_random.h"

// ------------------------------------------------------------
// Смерть стоит.
//
// Раньше она не стоила ничего: через две секунды игрок оказывался у
// колодца с полными полосами, сброшенной усталостью и снятыми
// статусами. Она была даже ПОЛЕЗНА — быстрый способ вернуться домой
// подлечившись. А значит, замах, от которого можно уйти,
// выносливость, парирование и рывок не имели ставки.
//
// Теперь половина носимого золота остаётся там, где игрок пал, и
// ждёт его столько, сколько нужно.
// ------------------------------------------------------------
// ------------------------------------------------------------
// Сгорает только свой узелок (аудит AA-готовности, INTEG-005).
//
// Узелок смерти отличался одним флагом «ждёт», и новая смерть сжигала
// всё ждущее: добычу хозяина подземелья, высыпанный клад, нож охотника
// у логова — и узелок другого участника.
// ------------------------------------------------------------
void testDeathBurnsOnlyOwnBundle() {
    group("смерть: сгорает только свой узелок — добыча босса и чужой ждут");
    world::blocks();
    items::items();
    jobs::gJobs.start(2);
    world::ChunkManager wd(0xB0D1Eull, 1);
    ecs::Registry reg;
    player::Player pl, other;
    pl.init(reg, glm::vec3(0.5f, 80.f, 0.5f));
    other.init(reg, glm::vec3(6.5f, 80.f, 6.5f), 1);

    // Добыча босса: ждёт, но ничьим узелком не является.
    items::ItemStack loot{};
    loot.itemId = items::ITEM_IRON_INGOT;
    loot.count  = 1;
    const ecs::Entity bossLoot = items::spawnPickup(reg, glm::vec3(30.f, 64.f, 30.f), loot);
    if (auto* pk = reg.get<items::ItemPickup>(bossLoot)) pk->waits = true;
    // Узелок другого участника.
    items::ItemStack coins{};
    coins.itemId = items::ITEM_GOLD_COIN;
    coins.count  = 10;
    const ecs::Entity otherBundle = items::spawnPickup(reg, glm::vec3(-30.f, 64.f, 0.f), coins);
    if (auto* pk = reg.get<items::ItemPickup>(otherBundle)) {
        pk->waits = true;
        pk->deathOf = reg.stableId(other.entity());
        pk->currencyAmount = 10;
    }

    auto* hp = reg.get<ecs::Health>(pl.entity());
    auto* wal = pl.wallet();
    check(hp && wal, "у игрока есть здоровье и кошелёк");
    if (!hp || !wal) { jobs::gJobs.stop(); return; }
    auto ownBundles = [&]() {
        u32 n = 0;
        auto& pool = reg.pool<items::ItemPickup>();
        for (usize i = 0; i < pool.size(); ++i)
            if (const auto* p = pool.get(pool.entityAt((u32)i)); p && p->deathOf == reg.stableId(pl.entity()))
                ++n;
        return n;
    };
    // Две смерти подряд, с возвращением между ними.
    for (int death = 0; death < 2; ++death) {
        wal->receive(200);
        hp->current = 0.f;
        bool back = false;
        for (int i = 0; i < 60 * 6 && !back; ++i) {
            pl.update(wd, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
            if (pl.justRespawned) back = true;
        }
        check(back, death == 0 ? "первая смерть вернула игрока" : "вторая — тоже");
    }
    check(ownBundles() == 1, "свой узелок один: прежний сгорел при второй смерти");
    check(reg.alive(bossLoot), "добыча босса пережила смерть игрока");
    check(reg.alive(otherBundle), "и узелок другого участника — тоже");
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Павший мёртв и при здоровье, а загрузка мира снимает смерть
// (INTEG-004; проверяющий 31 октября 2026). Тело живёт и под
// открытым экраном (ARCH-001) — поэтому мёртвый не торгует и не
// пьёт из сумки, а торговец дальше прилавка — без сделки.
// ------------------------------------------------------------
void testSlainStaysDeadAndActsNot() {
    group("смерть: павший мёртв и при здоровье, загрузка снимает; мёртвый и далёкий — без сделки");
    world::blocks();
    items::items();
    jobs::gJobs.start(2);
    world::ChunkManager wd(0x51A1Eull, 1);
    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.5f, 80.f, 0.5f));
    auto* hp = reg.get<ecs::Health>(pl.entity());
    check(hp != nullptr, "у героя есть здоровье");
    if (!hp) { jobs::gJobs.stop(); return; }

    // Удар твари пометил павшим, а стрела с вампиризмом в том же такте
    // вернула здоровье: прежде метка оставалась на живом, и урон его
    // больше не брал.
    reg.add(pl.entity(), combat::Slain{});
    hp->current = 3.f;
    pl.update(wd, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
    check(pl.dead && pl.justDied, "павший мёртв, хоть здоровье и больше нуля");

    const ecs::Entity trader = reg.create();
    reg.add(trader, ecs::Transform{ glm::vec3(2.5f, 80.f, 0.5f) });
    player::ScreenAction buy;
    buy.kind = player::ScreenActionKind::TradeBuy;
    buy.item = items::ITEM_BREAD;
    buy.count = 1;
    buy.target = reg.stableId(trader);
    check((trade::TradeResult)player::perform({ reg, wd }, pl, buy).result ==
              trade::TradeResult::NotAllowed, "мёртвый не покупает");
    player::ScreenAction use;
    use.kind = player::ScreenActionKind::UseItem;
    use.slot = 0;
    check((items::UseResult)player::perform({ reg, wd }, pl, use).result ==
              items::UseResult::NoEffect, "и не ест и не пьёт из сумки");

    // Загрузка мира — новая жизнь: ни метки, ни лежания.
    pl.clearDeathState(wd);
    check(!pl.dead && !reg.has<combat::Slain>(pl.entity()),
          "загрузка снимает смерть прошлой жизни");

    // Торговец дальше прилавка — сделки нет, и сказано почему.
    hp->current = hp->max;
    reg.get<ecs::Transform>(trader)->position = glm::vec3(40.5f, 80.f, 0.5f);
    check((trade::TradeResult)player::perform({ reg, wd }, pl, buy).result ==
              trade::TradeResult::TooFar, "торговец далеко — сделки нет");
    jobs::gJobs.stop();
}

void testDeathCostsGold() {
    group("смерть: половина золота остаётся там, где пал");

    world::blocks();
    items::items();
    jobs::gJobs.start(2);

    world::ChunkManager wd(0xDEA74ull, 1);

    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 80.f, 0.f));

    auto* wal = pl.wallet();
    check(wal != nullptr, "кошелёк у игрока есть");
    if (!wal) { jobs::gJobs.stop(); return; }
    // Игрок начинает не с нуля, и сколько именно — дело инициализации,
    // а не этой проверки: берём, сколько есть, и добавляем сверху.
    wal->receive(500);
    const u64 carried = wal->gold;

    auto pickupsWaiting = [&]() {
        u32 n = 0;
        auto& pool = reg.pool<items::ItemPickup>();
        for (usize i = 0; i < pool.size(); ++i) {
            const auto* p = pool.get(pool.entityAt((u32)i));
            if (p && p->waits) ++n;
        }
        return n;
    };

    check(pickupsWaiting() == 0, "до смерти ждущих узелков нет");

    // ---- Убиваем ----
    auto* hp = reg.get<ecs::Health>(pl.entity());
    check(hp != nullptr, "здоровье у игрока есть");
    if (!hp) { jobs::gJobs.stop(); return; }
    hp->current = 0.f;

    char m[200];
    pl.update(wd, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);

    std::snprintf(m, sizeof(m), "в кошельке после смерти %llu из %llu",
                  (unsigned long long)wal->gold,
                  (unsigned long long)carried);
    check(true, m);
    check(wal->gold == carried - carried / 2, "половина золота списана");
    check(pl.lostGold == carried / 2, "и игроку названа ровно эта цена");
    check(pickupsWaiting() == 1, "а на месте гибели остался узелок");

    // ---- Узелок не истлевает ----
    //
    // Обычный выпавший предмет живёт пять минут. Погибший в дальнем
    // логове за пять минут не успеет и полпути.
    {
        auto& pool = reg.pool<items::ItemPickup>();
        const items::ItemPickup* waiting = nullptr;
        for (usize i = 0; i < pool.size(); ++i) {
            const auto* p = pool.get(pool.entityAt((u32)i));
            if (p && p->waits) waiting = p;
        }
        check(waiting != nullptr, "узелок найден");
        if (waiting) {
            check(waiting->stack.itemId == items::ITEM_GOLD_COIN,
                  "в нём монеты");
            check(waiting->stack.count == (u16)(carried / 2),
                  "и ровно потерянное");
        }

        // Прогоняем больше времени, чем живёт обычный предмет.
        const glm::vec3 far{ 1000.f, 80.f, 1000.f };
        for (int i = 0; i < 400; ++i)
            items::updatePickups(wd, reg, sim::one({ pl.entity(), far }), 1.f);

        check(pickupsWaiting() == 1,
              "и через четыреста секунд он всё ещё ждёт");
    }

    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Кадр смерти говорит, отчего, чего стоило и куда вернёт (аудит
// AA-готовности, UXF-002, UXF-004): прежде — одна строка в углу, а
// возвращение всегда звалось «колодцем», и у межи это учило неверному.
// ------------------------------------------------------------
void testDeathNoteSaysWhyAndWhere() {
    group("смерть: кадр смерти — причина, цена, куда вернёт (UXF-002, UXF-004)");

    world::blocks();
    items::items();
    mobs::mobRegistry();
    world::ChunkManager wd(0xDEA75ull, 1);

    // Падение — по флагу тела прошлого такта.
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.5f, 80.f, 0.5f));
        pl.lastFallDamage = 30.f;
        reg.get<ecs::Health>(pl.entity())->current = 0.f;
        pl.update(wd, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
        check(pl.dead && pl.deathNote.cause == player::DeathNote::Cause::Fall, "убился о землю — причина «падение»");
    }
    // Удушье — тоже по флагу тела.
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.5f, 80.f, 0.5f));
        pl.justDrowned = true;
        reg.get<ecs::Health>(pl.entity())->current = 0.f;
        pl.update(wd, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
        check(pl.dead && pl.deathNote.cause == player::DeathNote::Cause::Drowning,
              "захлебнулся — причина «удушье»");
    }
    // Добил яд, а бьющего уже нет: вид урона по статусу.
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.5f, 80.f, 0.5f));
        if (auto* se = reg.get<combat::StatusEffects>(pl.entity())) {
            se->lastHitSource = 0x7FFFFFFFu;   // ушедший бьющий
            se->poisonTime = 3.f;
            se->poisonDps = 5.f;
        }
        reg.get<ecs::Health>(pl.entity())->current = 0.f;
        pl.update(wd, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
        check(pl.dead && pl.deathNote.cause == player::DeathNote::Cause::Poison,
              "добил яд того, кого уже нет, — причина «яд»");
    }
    // Тварь — по последнему бьющему, его именем.
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.5f, 80.f, 0.5f));
        const ecs::Entity wolf = mobs::spawnMob(wd, reg, mobs::MOB_WOLF, glm::vec3(2.5f, 80.f, 0.5f), 0);
        combat::DamageInstance bite;
        bite.amount = 10000.f;
        bite.sourceEntity = (u32)wolf;
        combat::applyDamage(reg, pl.entity(), bite);
        pl.update(wd, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
        const std::string name = wolf.valid() ? entity::creatureName(reg, wolf) : std::string();
        check(pl.dead && pl.deathNote.cause == player::DeathNote::Cause::Creature && !name.empty() &&
                  pl.deathNote.who == name,
              "загрызла тварь — причина — она, по имени");
        // Строки кадра: заголовок, причина с её именем, цена, возвращение.
        const std::vector<std::string> lines = ui::UiSystem::deathLines(pl.deathNote);
        check(lines.size() >= 4 && lines.front() == config::T(config::StrKey::Notif_Died) &&
                  lines[1].find(name) != std::string::npos,
              "кадр смерти: заголовок, причина по имени, цена, куда вернёт");
    }
    // Бьющего нет — вид урона, а не выдуманный бьющий.
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.5f, 80.f, 0.5f));
        combat::DamageInstance burn;
        burn.amount = 10000.f;
        burn.type = combat::DamageType::Fire;
        combat::applyDamage(reg, pl.entity(), burn);
        pl.update(wd, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
        check(pl.dead && pl.deathNote.cause == player::DeathNote::Cause::Fire && pl.deathNote.who.empty(),
              "лава без бьющего — причина «огонь», бьющего нет");
    }

    // Куда вернёт — по точке возвращения у знака начала пути.
    world::StartMarker cairn;
    cairn.kind = world::StartMarkerKind::Cairn;
    cairn.at = { 10, 70, 10 };
    world::StartMarker field = cairn;
    field.kind = world::StartMarkerKind::FieldWell;
    const glm::vec3 near{ 12.5f, 71.f, 10.5f }, far{ 90.5f, 71.f, 10.5f };
    check(world::returnPlaceFor(cairn, near) == world::ReturnPlace::StartCairn &&
              world::returnPlaceFor(field, near) == world::ReturnPlace::StartWell &&
              world::returnPlaceFor(cairn, far) == world::ReturnPlace::Well &&
              world::returnPlaceFor(world::StartMarker{}, near) == world::ReturnPlace::Well,
          "у межи — межа, у полевого колодца — он, колодец деревни — колодец");
    player::DeathNote n;
    n.back = world::ReturnPlace::StartCairn;
    const std::vector<std::string> atCairn = ui::UiSystem::deathLines(n);
    check(!atCairn.empty() && atCairn.back() == config::tr("You will return to the cairn where the path began"),
          "кадр смерти у межи о колодце не говорит");
}

// ------------------------------------------------------------
// Цена смерти целиком — в том порядке кадров, что и в игре.
//
// Проверка выше вела подбор из дальней точки и потому не видела
// главного: труп лежит на месте гибели две с половиной секунды, а
// узелок падает ему под ноги. Через три десятых секунды труп
// подбирал его обратно, и «ждёт там, где вы пали» не ждало ничего.
// ------------------------------------------------------------
// ------------------------------------------------------------
// Мёртвый не держит флагов такта.
//
// Флаги «упал», «захлебнулся», «новый уровень», «смена репутации»
// сбрасывает живая часть Player::update, а мёртвый до неё не доходит.
// main читает их каждый такт и пишет строкой журнала (3.3.5): гибель
// от падения повторяла «Падение» каждый такт все две с половиной
// секунды, и строку почти не было видно (находка проверяющего PR #189).
// ------------------------------------------------------------
void testDeadPlayerDropsTickFlags() {
    group("смерть: флаги такта мёртвый сбрасывает");

    world::blocks();
    items::items();
    world::ChunkManager wd(0xF1A65ull, 1);
    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.5f, 80.f, 0.5f));
    auto* hp = reg.get<ecs::Health>(pl.entity());
    check(hp != nullptr, "у игрока есть здоровье");
    if (!hp) return;

    hp->current = 0.f;
    pl.update(wd, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
    check(pl.dead && pl.justDied, "здоровье ноль — игрок погиб на этом такте");

    // Как если бы на такте гибели их подняла живая часть.
    pl.lastFallDamage    = 12.f;
    pl.justDrowned       = true;
    pl.justLeveledUp     = true;
    pl.reputationChanged = true;
    pl.newRespawnPoint   = true;
    pl.update(wd, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
    check(pl.dead, "следующий такт — ещё лежит");
    check(pl.lastFallDamage == 0.f && !pl.justDrowned && !pl.justLeveledUp &&
              !pl.reputationChanged && !pl.newRespawnPoint,
          "флаги такта сброшены: журнал не повторяет строку каждый такт");
}

void testDeathPenalty() {
    group("смерть: труп не подбирает своё золото, опыт убывает, прошлый узелок пропадает");

    world::blocks();
    items::items();
    jobs::gJobs.start(2);
    {
        world::ChunkManager wd(0xDEA75ull, 1);
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.5f, 80.f, 0.5f));

        bool ready = loadUntilReady(wd, { 0.5f, 80.f, 0.5f }, 0, 0) && wd.isReadyAt(12, 12);
        check(ready, "мир вокруг игрока порождён");
        if (!ready) { jobs::gJobs.stop(); return; }

        const f32 groundY = (f32)wd.generator().reliefHeight(0, 0) + 1.f;
        pl.controller.setPosition({ 0.5f, groundY, 0.5f });
        // Колодец — в стороне: иначе вернувшийся сразу стоит на узелке.
        if (auto* rp = reg.get<ecs::Respawn>(pl.entity())) {
            rp->point = { 12.5f, (f32)wd.generator().reliefHeight(12, 12) + 1.f, 12.5f };
            rp->set = true;
        }

        auto* wal  = pl.wallet();
        auto* prog = pl.progression();
        auto* hp   = reg.get<ecs::Health>(pl.entity());
        check(wal && prog && hp, "кошелёк, опыт и здоровье есть");
        if (!wal || !prog || !hp) { jobs::gJobs.stop(); return; }

        wal->receive(500);
        u32 ups = 0;
        prog->addXP(progression::xpForLevel(2) / 2, ups);
        const u64 carried  = wal->gold;
        const u64 xpBefore = prog->xp;
        const u64 within   = prog->xpWithinLevel();
        const u32 lvl      = prog->level;
        check(within > 0, "опыт на уровне набран");

        auto waiting = [&](u64* amount) {
            u32 n = 0;
            auto& pool = reg.pool<items::ItemPickup>();
            for (usize i = 0; i < pool.size(); ++i) {
                const auto* p = pool.get(pool.entityAt((u32)i));
                if (p && p->waits) { ++n; if (amount) *amount = p->currencyAmount; }
            }
            return n;
        };

        // Кадр за кадром, как в игре: игрок, затем подбор — с его
        // НАСТОЯЩИМ положением.
        const f32 dt = 1.f / 60.f;
        auto frame = [&]() {
            pl.update(wd, player::PlayerInput{}, dt, 0.f, 0.f);
            items::updatePickups(wd, reg, sim::one({ pl.entity(),
                                 pl.controller.state().position }), dt);
        };

        hp->current = 0.f;
        u64 most = 0;
        bool died = false;
        for (int i = 0; i < (int)(60.f * (player::DEATH_DELAY + 1.f)); ++i) {
            frame();
            if (pl.dead) { died = true; most = std::max(most, wal->gold); }
        }
        char m[200];
        std::snprintf(m, sizeof(m),
                      "пока лежал: в кошельке не больше %llu (было %llu)",
                      (unsigned long long)most, (unsigned long long)carried);
        check(true, m);
        check(died, "игрок умер");
        check(most == carried - carried / 2, "свою половину труп обратно не подобрал");
        check(!pl.dead, "и вернулся к колодцу");
        u64 inBundle = 0;
        check(waiting(&inBundle) == 1 && inBundle == carried / 2,
              "а узелок с половиной ждёт на месте гибели");

        std::snprintf(m, sizeof(m), "опыт: %llu -> %llu (на уровне было %llu)",
                      (unsigned long long)xpBefore, (unsigned long long)prog->xp,
                      (unsigned long long)within);
        check(true, m);
        check(prog->xp == xpBefore - within / 5 && pl.lostXp == within / 5,
              "пятая часть опыта этого уровня потеряна");
        check(prog->level == lvl, "а уровень остался прежним");

        // ---- Вторая смерть, не дойдя до узелка ----
        const u64 second = wal->gold;
        hp->current = 0.f;
        frame();
        u64 fresh = 0;
        std::snprintf(m, sizeof(m), "после второй смерти ждущих %u, пропало %llu",
                      waiting(&fresh), (unsigned long long)pl.burnedGold);
        check(true, m);
        check(waiting(nullptr) == 1, "ждёт снова один узелок");
        check(pl.burnedGold == carried / 2, "прежний пропал целиком");
        check(fresh == second / 2, "а новый — половина того, что было при себе");
    }
    jobs::gJobs.stop();

    // ---- Смерть ничего не отнимает у нищего новичка ----
    {
        const player::DeathCost c = player::deathCostFor(0, 0);
        check(c.gold == 0 && c.xp == 0, "без золота и опыта смерть ничего не стоит");
        const player::DeathCost d = player::deathCostFor(1, 4);
        check(d.gold == 0 && d.xp == 0, "из одной монеты половины нет");
    }
}

// ------------------------------------------------------------
// Здоровье отрастает только в покое.
// ------------------------------------------------------------
void testHealthRegenWaitsForCalm() {
    group("здоровье: посреди боя не отрастает");

    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 80.f, 0.f));
    auto* hp = reg.get<ecs::Health>(pl.entity());
    check(hp != nullptr, "здоровье есть");
    if (!hp) return;
    progression::tickProgression(reg, 0.01f);   // пересчитать производные

    hp->current = hp->max * 0.5f;
    combat::DamageInstance hit{};
    hit.amount = 5.f;
    hit.targetEntity = (u32)pl.entity();
    combat::applyDamage(reg, pl.entity(), hit);
    const f32 hurt = hp->current;

    const f32 dt = 1.f / 60.f;
    for (int i = 0; i < (int)(60.f * (progression::HEALTH_REGEN_DELAY - 0.5f)); ++i)
        progression::tickProgression(reg, dt);
    char m[160];
    std::snprintf(m, sizeof(m), "через %.1f с после удара: %.1f -> %.1f",
                  (double)(progression::HEALTH_REGEN_DELAY - 0.5f),
                  (double)hurt, (double)hp->current);
    check(true, m);
    check(hp->current <= hurt + 1e-3f, "пока бой не утих, здоровье не отрастает");

    for (int i = 0; i < 60 * 3; ++i) progression::tickProgression(reg, dt);
    check(hp->current > hurt + 1.f, "а в покое — отрастает");

    // Яд — тоже урон: отравленный не лечится, пока яд действует.
    auto* se = reg.get<combat::StatusEffects>(pl.entity());
    check(se != nullptr, "статусы есть");
    if (!se) return;
    se->poisonDps  = 1.f;
    se->poisonTime = 3.f;
    for (int i = 0; i < 60 * 3; ++i) {
        combat::tickStatuses(reg, dt);
        progression::tickProgression(reg, dt);
    }
    check(hp->sinceHurt < 0.1f, "яд держит в бою до последней капли");
}

// ------------------------------------------------------------
// Монеты идут в кошелёк, а не в сумку.
//
// Тайник под руинами выдаёт от шестидесяти до двухсот монет — и они
// ложились в сумку предметом, которым нельзя ни заплатить, ни
// воспользоваться: категория Currency в item_use объявлена
// неиспользуемой. Обещанная награда, на которую нельзя купить
// ничего, — ровно тот же дефект, что был у золота за квест.
// ------------------------------------------------------------
void testCoinsGoToTheWallet() {
    group("золото: монеты с земли попадают в кошелёк");

    world::blocks();
    items::items();
    jobs::gJobs.start(2);

    world::ChunkManager wd(0xC01A4ull, 1);

    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 80.f, 0.f));

    auto* wal = pl.wallet();
    auto* inv = pl.inventory();
    check(wal && inv, "кошелёк и сумка у игрока есть");
    if (!wal || !inv) { jobs::gJobs.stop(); return; }

    const u64 before = wal->gold;
    const u32 bagBefore = inv->countOf(items::ITEM_GOLD_COIN);

    auto* tf = reg.get<ecs::Transform>(pl.entity());
    check(tf != nullptr, "положение игрока известно");
    if (!tf) { jobs::gJobs.stop(); return; }

    // Мир вокруг игрока должен быть порождён: подбор идёт после
    // физики, а та в непорождённом мире считает, что предмет
    // упёрся в стену, и до подбора дело не доходит.
    {
        bool ready = loadUntilReady(wd, tf->position, (i32)tf->position.x, (i32)tf->position.z);
        check(ready, "мир вокруг игрока порождён");
        if (!ready) { jobs::gJobs.stop(); return; }
        tf->position.y = (f32)wd.generator().reliefHeight(
                             (i32)tf->position.x, (i32)tf->position.z) + 1.f;
    }

    items::ItemStack coins{};
    coins.itemId = items::ITEM_GOLD_COIN;
    coins.count  = 120;
    const ecs::Entity e = items::spawnPickup(reg, tf->position, coins);
    if (auto* p = reg.get<items::ItemPickup>(e)) p->pickDelay = 0.f;

    for (int i = 0; i < 60; ++i)
        items::updatePickups(wd, reg, sim::one({ pl.entity(), tf->position }), 1.f / 60.f);

    char m[200];
    std::snprintf(m, sizeof(m), "кошелёк %llu -> %llu, в сумке монет %u",
                  (unsigned long long)before, (unsigned long long)wal->gold,
                  inv->countOf(items::ITEM_GOLD_COIN));
    check(true, m);
    check(wal->gold == before + 120, "золото доехало до кошелька");
    check(inv->countOf(items::ITEM_GOLD_COIN) == bagBefore,
          "и не осело в сумке мёртвым грузом");

    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Полная сумка при добыче — вслух (аудит AA-готовности, UXF-009):
// добытое у ног к игроку не летело, строки не было, и через пять минут
// оно истлевало — «руда не выпала» читалось поломкой. Теперь подбор
// отдаёт участнику признак «рядом лежит, а места нет»; игра пишет
// строку и ставит знак на кнопку сумки.
// ------------------------------------------------------------
void testFullBagSaysSo() {
    group("полная сумка: добытое рядом — признак тому, у кого нет места (UXF-009)");
    world::blocks();
    items::items();
    jobs::gJobs.start(2);
    world::ChunkManager wd(0xBA6F011ull, 1);
    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.5f, 80.f, 0.5f));
    auto* inv = pl.inventory();
    auto* tf = reg.get<ecs::Transform>(pl.entity());
    if (!inv || !tf || !loadUntilReady(wd, tf->position, 0, 0)) {
        check(false, "игрок и мир вокруг готовы");
        jobs::gJobs.stop();
        return;
    }
    tf->position.y = (f32)wd.generator().standHeight(0, 0) + 1.f;
    // Сумка и пояс — под завязку чужим.
    for (u32 s = 0; s < items::INV_HOTBAR_OFFSET + items::INV_HOTBAR_SLOTS; ++s) {
        inv->at(s).itemId = items::ITEM_DIRT;
        inv->at(s).count = items::items().maxStack(items::ITEM_DIRT);
    }
    items::ItemStack ore{};
    ore.itemId = items::ITEM_IRON_ORE;
    ore.count = 1;
    const ecs::Entity e = items::spawnPickup(reg, tf->position + glm::vec3(1.f, 0.5f, 0.f), ore);
    if (auto* p = reg.get<items::ItemPickup>(e)) p->pickDelay = 0.f;

    std::vector<items::PickedUp> picked, blocked;
    items::updatePickups(wd, reg, sim::one({ pl.entity(), tf->position }), 1.f / 60.f, &picked, &blocked);
    check(picked.empty() && blocked.size() == 1 && blocked[0].itemId == items::ITEM_IRON_ORE &&
              blocked[0].by == pl.entity(),
          "сумка полна — руда лежит, признак «нет места» — этому участнику");

    // Место появилось — признака нет, руда летит в сумку.
    inv->at(0) = items::ItemStack{};
    bool got = false;
    for (int i = 0; i < 60 && !got; ++i) {
        picked.clear();
        blocked.clear();
        items::updatePickups(wd, reg, sim::one({ pl.entity(), tf->position }), 1.f / 60.f, &picked, &blocked);
        if (!blocked.empty()) break;
        for (const auto& pk : picked) got = got || pk.itemId == items::ITEM_IRON_ORE;
    }
    check(got && blocked.empty() && inv->countOf(items::ITEM_IRON_ORE) == 1,
          "место есть — признака нет, руда в сумке");

    // Р3: рядом второй участник с местом — берёт он, признака «нет места»
    // первому нет (говорить не о чем: добытое не пропадёт).
    {
        player::Player other;
        other.init(reg, tf->position + glm::vec3(0.5f, 0.f, 0.f));
        inv->at(0).itemId = items::ITEM_DIRT;
        inv->at(0).count = items::items().maxStack(items::ITEM_DIRT);
        const ecs::Entity e2 = items::spawnPickup(reg, tf->position + glm::vec3(1.f, 0.5f, 0.f), ore);
        if (auto* p = reg.get<items::ItemPickup>(e2)) p->pickDelay = 0.f;
        picked.clear();
        blocked.clear();
        const sim::ParticipantView two[2] = { { pl.entity(), tf->position },
                                              { other.entity(), tf->position + glm::vec3(0.5f, 0.f, 0.f) } };
        items::updatePickups(wd, reg, sim::Participants(two, 2), 1.f / 60.f, &picked, &blocked);
        check(blocked.empty(), "второй участник с местом рядом — первому «нет места» не говорят");
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Брошенное на стол ложится на стол.
//
// Пол засчитывался только при крутом падении (dir.y < -0.3): предмет,
// брошенный от груди на стол в блок высотой, опускался на столешницу
// полого, отскакивал от неё, как от стены, и скатывался под ноги
// бросившему. Так и не ложились предметы на стол ролика (3.6.6).
// ------------------------------------------------------------
void testPickupLandsOnTable() {
    group("предметы: брошенное на стол ложится на столешницу");

    world::blocks();
    items::items();
    jobs::gJobs.start(2);
    {
        world::ChunkManager wd(0xC01A4ull, 1);
        const i32 x0 = 0, z0 = 0;
        bool ready = loadUntilReady(wd, glm::vec3((f32)x0, 80.f, (f32)z0), x0, z0) && wd.isReadyAt(x0 + 3, z0);
        check(ready, "мир вокруг стола порождён");
        if (ready) {
            // Земля ровная на три блока, на ней — стол в блок высотой.
            i32 top = world::CHUNK_SIZE_Y - 2;
            while (top > 0 && !world::blocks().isSolid(wd.getVoxel(x0, top, z0))) --top;
            for (i32 x = x0; x <= x0 + 3; ++x) {
                for (i32 y = top + 1; y < top + 6; ++y) wd.setVoxel(x, y, z0, world::AIR);
                wd.setVoxel(x, top, z0, world::STONE);
            }
            wd.setVoxel(x0 + 2, top + 1, z0, world::PLANK);

            // Бросок от груди стоящего перед столом: на 1,2 над ступнями,
            // вперёд и чуть вверх — как dropItemFromSlot при взгляде вровень.
            ecs::Registry reg;
            items::ItemStack st{};
            st.itemId = items::ITEM_STICK;
            st.count = 1;
            const f32 feet = (f32)top + 1.f;
            const ecs::Entity e = items::spawnPickup(reg, glm::vec3((f32)x0 + 1.3f, feet + 1.2f, (f32)z0 + 0.5f),
                                                     st, glm::vec3(4.5f, 3.f, 0.f));
            for (int i = 0; i < 180; ++i)
                items::updatePickups(wd, reg, sim::one({ ecs::Entity{}, glm::vec3(1000.f, 0.f, 1000.f) }), 1.f / 60.f);
            const auto* tf = reg.get<ecs::Transform>(e);
            char m[160];
            std::snprintf(m, sizeof(m), "предмет лежит в (%.2f %.2f %.2f), столешница — x %d..%d на высоте %.0f",
                          tf ? (double)tf->position.x : 0.0, tf ? (double)tf->position.y : 0.0,
                          tf ? (double)tf->position.z : 0.0, x0 + 2, x0 + 3, (double)(feet + 1.f));
            check(tf && tf->position.x >= (f32)(x0 + 2) && tf->position.x <= (f32)(x0 + 3) &&
                      std::fabs(tf->position.y - (feet + 1.f)) < 0.05f, m);

            // Полого — вскользь над самой столешницей: шаг кадра почти
            // горизонтален (dir.y ≈ −0.16). Прежнее «пол только при
            // dir.y < −0.3» принимало столешницу за стену: предмет висел
            // в сотой доле блока над ней, не ложась (onGround так и не
            // наступал), со скоростью броска. Бросок выше этого не ловил —
            // он приходит на столешницу круто (dir.y ≈ −0.96).
            const ecs::Entity g = items::spawnPickup(reg, glm::vec3((f32)x0 + 2.05f, feet + 1.05f, (f32)z0 + 0.5f),
                                                     st, glm::vec3(8.f, 0.f, 0.f));
            for (int i = 0; i < 180; ++i)
                items::updatePickups(wd, reg, sim::one({ ecs::Entity{}, glm::vec3(1000.f, 0.f, 1000.f) }), 1.f / 60.f);
            const auto* tg = reg.get<ecs::Transform>(g);
            const auto* pg = reg.get<items::ItemPickup>(g);
            std::snprintf(m, sizeof(m), "вскользь — тоже лёг на столешницу: (%.2f %.2f %.2f), лежит %d",
                          tg ? (double)tg->position.x : 0.0, tg ? (double)tg->position.y : 0.0,
                          tg ? (double)tg->position.z : 0.0, pg && pg->onGround ? 1 : 0);
            check(tg && pg && pg->onGround && tg->position.x >= (f32)(x0 + 2) &&
                      tg->position.x <= (f32)(x0 + 3) && std::fabs(tg->position.y - (feet + 1.f)) < 0.05f, m);
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Блоки не берутся из ниоткуда и не пропадают в никуда.
//
// Установка читала активную ячейку пояса и ничего из неё не списывала:
// стопка не таяла никогда. Разрушение обращало воксель в воздух и не
// выдавало ничего — таблица ItemRegistry::blockToItem была построена
// при старте и ни разу не спрошена. В игре, целиком состоящей из
// блоков, добыча не приносила ничего, а строительство не стоило ничего.
// ------------------------------------------------------------
void testBlockEconomy() {
    group("блоки: установка списывает, разрушение выдаёт");

    world::blocks();
    items::items();

    // Таблица «блок → предмет» заполняется при старте реестра. Если
    // она пуста, всё остальное ниже проверяет пустоту.
    check(items::items().blockToItem(world::STONE) == items::ITEM_STONE,
          "таблица «блок → предмет» заполнена");

    jobs::gJobs.start(2);
    {
        world::ChunkManager mgr(0xB10CULL, 2);
        bool ready = loadUntilReady(mgr, { 8.f, 70.f, 8.f }, 8, 8);
        check(ready, "чанк сгенерирован");

        if (ready) {
            ecs::Registry reg;
            player::Player pl;
            const i32 surf = mgr.generator().reliefHeight(8, 8);
            pl.init(reg, glm::vec3(8.5f, (f32)surf + 4.f, 8.5f));

            // Прицел по умолчанию смотрит на север (0,0,-1). Ставим
            // цель в двух блоках перед глазами и расчищаем путь,
            // чтобы луч дошёл именно до неё.
            const glm::vec3 eye = pl.eyePosition();
            const i32 bx = (i32)std::floor(eye.x);
            const i32 by = (i32)std::floor(eye.y);
            const i32 bz = (i32)std::floor(eye.z);
            mgr.setVoxel(bx, by, bz - 1, world::AIR);
            mgr.setVoxel(bx, by, bz - 2, world::STONE);

            // ---- Камень кулаком не взять ----
            const usize before = reg.pool<items::ItemPickup>().size();
            check(!pl.mine(mgr, true, true, 10.f).broke, "голыми руками камень не ломается");
            check(mgr.getVoxel(bx, by, bz - 2) == world::STONE,
                  "и остаётся на месте");
            check(reg.pool<items::ItemPickup>().size() == before,
                  "и ничего из него не выпало");

            // ---- С киркой — ломается, и выдаёт предмет ----
            auto* pinv = pl.inventory();
            check(pinv && pinv->addItem(items::ITEM_FLINT_PICKAXE, 1).leftover == 0,
                  "кремнёвая кирка в сумке");
            check(pl.mine(mgr, true, true, 10.f).broke, "блок сломан");
            {
                const i32 at = pinv ? pinv->findItem(items::ITEM_FLINT_PICKAXE) : -1;
                check(at >= 0 && pinv->at((u32)at).wear == 1,
                      "и кирка износилась на один блок");
            }
            check(mgr.getVoxel(bx, by, bz - 2) == world::AIR,
                  "и воксель стал воздухом");

            auto& pool = reg.pool<items::ItemPickup>();
            check(pool.size() == before + 1, "из него выпал ровно один предмет");
            if (pool.size() == before + 1) {
                auto* pick = pool.get(pool.entityAt((u32)before));
                check(pick != nullptr, "выпавшее — настоящий предмет");
                if (pick) {
                    check(pick->stack.itemId == items::ITEM_STONE,
                          "и это камень, а не что попало");
                    check(pick->stack.count == 1, "в количестве одной штуки");
                }
            }

            // ---- Установка списывает из пояса ----
            auto* inv = pl.inventory();
            check(inv != nullptr, "инвентарь у игрока есть");
            if (inv) {
                auto& slot = inv->activeSlot();
                slot.itemId = items::ITEM_STONE;
                slot.count  = 5;

                // Ставить нужно во что-то: возвращаем опору.
                mgr.setVoxel(bx, by, bz - 2, world::STONE);
                check(pl.tryPlaceBlock(mgr, world::STONE), "блок поставлен");
                check(inv->activeSlot().count == 4,
                      "и одна штука списана из активной ячейки");

                // Последняя штука очищает ячейку, а не уходит в минус.
                inv->activeSlot().count = 1;
                mgr.setVoxel(bx, by, bz - 1, world::AIR);
                check(pl.tryPlaceBlock(mgr, world::STONE),
                      "последний блок из стопки ставится");
                check(inv->activeSlot().empty(),
                      "и ячейка после него пуста");

                // Пустая ячейка ничего не списывает и не уходит в минус.
                const u16 cnt = inv->activeSlot().count;
                check(cnt == 0, "счётчик не ушёл ниже нуля");
            }
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Бег: двойное нажатие по джойстику вместо кнопки.
//
// Кнопка бега занимала 64 dp на левой половине экрана — там же, где
// джойстик, — и требовала второй руки. Теперь бег живёт на том же
// пальце, что и направление: короткий тап, затем второе нажатие,
// которое игрок удерживает и ведёт.
// ------------------------------------------------------------
void testSprintByDoubleTap() {
    group("бег: двойное нажатие по джойстику");

    // Джойстик слева, экран 1920x1080 — палец кладём в левую половину.
    auto makeInput = [] {
        auto t = std::make_unique<input::TouchInput>();
        t->setViewport(1920, 1080);
        t->setJoystickLeftHanded(true);
        return t;
    };
    constexpr f32 JX = 400.f, JY = 800.f;

    auto down = [](input::TouchInput& t, f32 x, f32 y, f32 at) {
        touchRaw(t, AMOTION_EVENT_ACTION_DOWN, 0, 1, x, y, at);
    };
    auto up = [](input::TouchInput& t, f32 x, f32 y, f32 at) {
        touchRaw(t, AMOTION_EVENT_ACTION_UP, 0, 1, x, y, at);
    };
    auto move = [](input::TouchInput& t, f32 x, f32 y, f32 at) {
        touchRaw(t, AMOTION_EVENT_ACTION_MOVE, 0, 1, x, y, at);
    };

    // ---- 1. Одиночное нажатие бег не включает ----
    {
        auto t = makeInput();
        down(*t, JX, JY, 0.0f);
        move(*t, JX, JY - 90.f, 0.05f);
        check(!t->sprintActive(), "одно нажатие — это шаг, а не бег");
        check(glm::length(t->moveAxis()) > 0.1f, "и направление при этом есть");
    }

    // ---- 2. Двойное нажатие включает бег ----
    {
        auto t = makeInput();
        down(*t, JX, JY, 0.00f);
        up  (*t, JX, JY, 0.08f);          // короткий тап
        down(*t, JX, JY, 0.14f);          // второе нажатие — сразу
        check(t->sprintActive(), "после двойного нажатия игрок бежит");

        move(*t, JX, JY - 100.f, 0.20f);  // ведём — бег не теряется
        check(t->sprintActive(), "и продолжает бежать, пока ведёт");
        check(t->moveAxis().y > 0.1f, "направление при этом рабочее");

        up(*t, JX, JY - 100.f, 0.60f);
        check(!t->sprintActive(), "отпустил — перестал бежать");
    }

    // ---- 3. Медленное повторное нажатие бег не включает ----
    //
    // Иначе любой повторный заход пальца на джойстик оказывался бы
    // бегом, и ходить шагом стало бы нельзя.
    {
        auto t = makeInput();
        down(*t, JX, JY, 0.00f);
        up  (*t, JX, JY, 0.08f);
        down(*t, JX, JY, 0.90f);          // спустя почти секунду
        check(!t->sprintActive(), "нажатие через паузу — обычный шаг");
    }

    // ---- 4. Первое нажатие должно быть ТАПОМ ----
    //
    // Если игрок вёл джойстик и отпустил, это не половина двойного
    // нажатия: иначе, отпустив после ходьбы и взявшись снова, он
    // каждый раз срывался бы на бег.
    {
        auto t = makeInput();
        down(*t, JX, JY, 0.00f);
        move(*t, JX, JY - 120.f, 0.10f);  // вёл
        up  (*t, JX, JY - 120.f, 0.30f);
        down(*t, JX, JY - 120.f, 0.36f);
        check(!t->sprintActive(), "после ведения повторное нажатие — шаг");
    }

    // ---- 5. Второе нажатие должно быть РЯДОМ ----
    {
        auto t = makeInput();
        down(*t, JX, JY, 0.00f);
        up  (*t, JX, JY, 0.08f);
        down(*t, JX + 500.f, JY, 0.14f);  // другой угол экрана
        check(!t->sprintActive(), "нажатие в стороне — не двойное");
    }

    // ---- 6. Геймпад бежит своей кнопкой ----
    //
    // Экранной кнопки, через которую бег раньше пропускали, больше
    // нет, и геймпаду нужен свой вход.
    {
        auto t = makeInput();
        check(!t->sprintActive(), "по умолчанию не бежит");
        t->injectGamepadSprint(true);
        check(t->sprintActive(), "кнопка геймпада включает бег");
        t->injectGamepadSprint(false);
        check(!t->sprintActive(), "и отпускается");
    }
}

// ------------------------------------------------------------
// Зона джойстика — нижний угол своей стороны; щипок в середине —
// дальность камеры.
//
// Джойстику отдавалась вся половина экрана во всю высоту: палец,
// опущенный у полос здоровья или у самой середины, начинал ходьбу, а
// обзор жил только на другой половине. Дальность камеры от третьего
// лица была постоянной — 5.5 блока, и поменять её было нечем.
// ------------------------------------------------------------
void testJoystickZoneAndPinch() {
    group("управление: зона джойстика и щипок камеры");

    char m[200];
    constexpr f32 W = 2400.f, H = 1080.f;
    auto make = [&](bool left) {
        auto t = std::make_unique<input::TouchInput>();
        t->setViewport((i32)W, (i32)H);
        t->setJoystickLeftHanded(left);
        return t;
    };
    auto down = [](input::TouchInput& t, i32 id, i32 idx, f32 x, f32 y, f32 at) {
        const i32 act = idx == 0 ? AMOTION_EVENT_ACTION_DOWN
            : (AMOTION_EVENT_ACTION_POINTER_DOWN | (idx << AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT));
        touchRaw(t, act, idx, id, x, y, at);
    };
    auto up = [](input::TouchInput& t, i32 id, i32 idx, f32 x, f32 y, f32 at) {
        const i32 act = idx == 0 ? AMOTION_EVENT_ACTION_UP
            : (AMOTION_EVENT_ACTION_POINTER_UP | (idx << AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT));
        touchRaw(t, act, idx, id, x, y, at);
    };
    auto move = [](input::TouchInput& t, i32 id, f32 x, f32 y, f32 at) {
        touchRaw(t, AMOTION_EVENT_ACTION_MOVE, 0, id, x, y, at);
    };

    // ---- 1. Зона меньше половины экрана и лежит в нижнем углу ----
    {
        auto t = make(true);
        const glm::vec4 z = t->joystickZone();
        const f32 share = z.z * z.w / (W * H);
        std::snprintf(m, sizeof(m), "зона джойстика — %.0f%% экрана (было 50%%)",
                      (double)(share * 100.f));
        check(share < 0.30f && share > 0.12f, m);
        check(z.x == 0.f && z.y + z.w == H, "зона прижата к левому нижнему углу");

        // Нижний левый угол — джойстик.
        down(*t, 1, 0, W * 0.15f, H * 0.80f, 0.f);
        check(t->joystick().active, "палец внизу слева — джойстик");
        up(*t, 1, 0, W * 0.15f, H * 0.80f, 0.1f);

        // Верх левой стороны и середина — уже не джойстик, а обзор.
        const glm::vec2 lookSpots[] = {
            { W * 0.15f, H * 0.20f },   // у полос здоровья
            { W * 0.45f, H * 0.60f },   // у середины, на «старой» половине
        };
        for (const glm::vec2 p : lookSpots) {
            down(*t, 2, 0, p.x, p.y, 1.f);
            const bool joy = t->joystick().active;
            move(*t, 2, p.x + 60.f, p.y, 1.05f);
            const glm::vec2 cd = t->cameraDelta();
            std::snprintf(m, sizeof(m),
                          "палец в (%.0f%%, %.0f%%): джойстик %s, камера сдвинута на %.3f",
                          (double)(p.x / W * 100.f), (double)(p.y / H * 100.f),
                          joy ? "да" : "нет", (double)cd.x);
            check(!joy && cd.x > 0.f, m);
            t->endFrame();
            up(*t, 2, 0, p.x + 60.f, p.y, 1.1f);
        }
    }

    // ---- 2. Зеркально для левши ----
    {
        auto t = make(false);
        const glm::vec4 z = t->joystickZone();
        check(z.x + z.z == W && z.y + z.w == H, "у левши зона в правом нижнем углу");
        down(*t, 1, 0, W * 0.85f, H * 0.80f, 0.f);
        check(t->joystick().active, "палец внизу справа — джойстик левши");
        up(*t, 1, 0, W * 0.85f, H * 0.80f, 0.1f);
        down(*t, 1, 0, W * 0.15f, H * 0.80f, 1.f);
        check(!t->joystick().active, "а внизу слева — нет");
        up(*t, 1, 0, W * 0.15f, H * 0.80f, 1.1f);
    }

    // ---- 3. Второй палец на стороне джойстика — обзор, не ходьба ----
    {
        auto t = make(true);
        down(*t, 1, 0, W * 0.15f, H * 0.80f, 0.f);
        move(*t, 1, W * 0.15f, H * 0.80f - 100.f, 0.05f);
        const glm::vec2 walk = t->moveAxis();
        down(*t, 2, 1, W * 0.30f, H * 0.25f, 0.1f);
        move(*t, 2, W * 0.30f + 50.f, H * 0.25f, 0.15f);
        check(t->cameraDelta().x > 0.f, "идёшь и смотришь одной стороной экрана");
        check(glm::length(t->moveAxis() - walk) < 1e-4f, "ходьба при этом не сбита");
        t->endFrame();
        up(*t, 2, 1, W * 0.30f + 50.f, H * 0.25f, 0.2f);
        up(*t, 1, 0, W * 0.15f, H * 0.80f - 100.f, 0.2f);
    }

    // ---- 4. Щипок: раздвинул — ближе, свёл — дальше ----
    {
        auto t = make(true);
        const f32 cx = W * 0.5f, cy = H * 0.5f;
        down(*t, 1, 0, cx - 100.f, cy, 0.f);
        down(*t, 2, 1, cx + 100.f, cy, 0.02f);
        check(t->pinching(), "два пальца в середине — щипок");
        // Раздвигаем вдвое: 200 -> 400 точек между пальцами.
        move(*t, 1, cx - 150.f, cy, 0.05f);
        move(*t, 2, cx + 150.f, cy, 0.05f);
        move(*t, 1, cx - 200.f, cy, 0.08f);
        move(*t, 2, cx + 200.f, cy, 0.08f);
        std::snprintf(m, sizeof(m), "раздвинул пальцы вдвое — дальность x%.3f",
                      (double)t->pinchZoom());
        check(std::fabs(t->pinchZoom() - 0.5f) < 1e-3f, m);
        check(glm::length(t->cameraDelta()) < 1e-6f, "щипок камеру не поворачивает");
        t->endFrame();
        check(t->pinchZoom() == 1.f, "за кадр — свой множитель, он сбрасывается");

        move(*t, 1, cx - 100.f, cy, 0.12f);
        move(*t, 2, cx + 100.f, cy, 0.12f);
        std::snprintf(m, sizeof(m), "свёл обратно — дальность x%.3f",
                      (double)t->pinchZoom());
        check(std::fabs(t->pinchZoom() - 2.f) < 1e-3f, m);
        t->endFrame();

        // Один палец убран — щипок кончился; оставшийся не дёргает взгляд.
        up(*t, 2, 1, cx + 100.f, cy, 0.2f);
        check(!t->pinching(), "палец убран — щипка нет");
        move(*t, 1, cx - 40.f, cy, 0.25f);
        check(glm::length(t->cameraDelta()) < 1e-6f,
              "оставшийся палец взгляд не дёргает");
        up(*t, 1, 0, cx - 40.f, cy, 0.3f);
    }

    // ---- 5. Щипок только в середине ----
    {
        auto t = make(true);
        // Оба пальца у правого края, где обзор и кнопки: это не щипок.
        down(*t, 1, 0, W * 0.88f, H * 0.30f, 0.f);
        down(*t, 2, 1, W * 0.95f, H * 0.35f, 0.02f);
        check(!t->pinching(), "два пальца у края — не щипок");
        up(*t, 2, 1, W * 0.95f, H * 0.35f, 0.1f);
        up(*t, 1, 0, W * 0.88f, H * 0.30f, 0.1f);
    }

    // ---- 6. Дальность: от метра до десяти ----
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        pl.cameraMode = player::CameraMode::ThirdPerson;
        pl.thirdPersonDistance = 5.f;
        pl.zoomCamera(0.5f);
        check(std::fabs(pl.thirdPersonDistance - 2.5f) < 1e-4f, "щипок вдвое — вдвое ближе");
        pl.zoomCamera(0.5f);
        pl.zoomCamera(0.8f);
        pl.zoomCamera(0.9f);
        std::snprintf(m, sizeof(m), "ближе метра не подходит, и чуть сверх — ещё третье лицо (%.2f)",
                      (double)pl.thirdPersonDistance);
        check(pl.thirdPersonDistance == player::Player::CAM_DIST_MIN &&
              player::Player::CAM_DIST_MIN == 1.f &&
              pl.cameraMode == player::CameraMode::ThirdPerson, m);
        // Приближение сверх метра — вид от первого лица (поручение автора
        // 8 октября 2026); дрожь пальцев того же щипка его не меняет.
        pl.zoomCamera(0.85f);
        check(pl.cameraMode == player::CameraMode::FirstPerson,
              "щипок сверх ближней дальности — вид от первого лица");
        pl.zoomCamera(1.05f);
        check(pl.cameraMode == player::CameraMode::FirstPerson,
              "дрожь пальцев того же щипка вид не возвращает");
        pl.pinchEnded();
        pl.zoomCamera(1.1f);
        check(pl.cameraMode == player::CameraMode::ThirdPerson &&
              pl.thirdPersonDistance == player::Player::CAM_DIST_MIN,
              "новый щипок на отдаление — снова третье лицо, на метр");
        pl.pinchEnded();
        for (int i = 0; i < 10; ++i) pl.zoomCamera(2.f);
        std::snprintf(m, sizeof(m), "дальше десяти не отходит (%.2f)",
                      (double)pl.thirdPersonDistance);
        check(pl.thirdPersonDistance == player::Player::CAM_DIST_MAX &&
              player::Player::CAM_DIST_MAX == 10.f, m);

        pl.cameraMode = player::CameraMode::FirstPerson;
        pl.pinchEnded();
        pl.zoomCamera(0.5f);
        check(pl.cameraMode == player::CameraMode::FirstPerson,
              "от первого лица приближать некуда — вид прежний");
        pl.zoomCamera(1.2f);
        check(pl.cameraMode == player::CameraMode::ThirdPerson &&
              pl.thirdPersonDistance == player::Player::CAM_DIST_MIN,
              "отдаление от первого лица выводит в третье, на метр");

        // Колесо с левым Alt (решение автора 13 октября 2026): щелчок от
        // себя — ближе, к себе — дальше, в тех же пределах; сверх метра —
        // первое лицо, щелчок к себе из него — третье на метр.
        pl.cameraMode = player::CameraMode::ThirdPerson;
        pl.thirdPersonDistance = 5.f;
        pl.wheelCamera(1);
        check(std::fabs(pl.thirdPersonDistance - 5.f / player::Player::WHEEL_ZOOM) < 1e-4f,
              "щелчок колеса от себя — ближе");
        pl.wheelCamera(-2);
        check(std::fabs(pl.thirdPersonDistance - 5.f * player::Player::WHEEL_ZOOM) < 1e-3f,
              "два щелчка к себе — дальше");
        pl.wheelCamera(-40);
        check(pl.thirdPersonDistance == player::Player::CAM_DIST_MAX, "колесом дальше десяти не отойти");
        pl.wheelCamera(40);
        check(pl.cameraMode == player::CameraMode::FirstPerson,
              "колесом от себя до упора — вид от первого лица");
        pl.wheelCamera(3);
        check(pl.cameraMode == player::CameraMode::FirstPerson, "от первого лица ближе некуда");
        pl.wheelCamera(-1);
        check(pl.cameraMode == player::CameraMode::ThirdPerson &&
              pl.thirdPersonDistance == player::Player::CAM_DIST_MIN,
              "щелчок к себе от первого лица — третье лицо на метр");

        // Настройка хранит дальность и не даёт выйти из пределов.
        config::Settings st;
        st.cameraDistance = 25.f;
        st.clamp();
        check(st.cameraDistance == 10.f, "настройка дальности ограничена десятью");
        const std::string path = "build/hostcheck/settings_camdist.cfg";
        st.cameraDistance = 3.25f;
        check(st.save(path), "настройки с дальностью записаны");
        config::Settings back;
        back.load(path);
        std::snprintf(m, sizeof(m), "дальность пережила перезапуск (%.2f)",
                      (double)back.cameraDistance);
        check(std::fabs(back.cameraDistance - 3.25f) < 1e-3f, m);
        std::remove(path.c_str());
    }

    // ---- 7. Игра читает щипок ----
    {
        const std::string src = readSource("app/src/main/cpp/src/main.cpp");
        check(src.find("touch.pinchZoom()") != std::string::npos &&
              src.find("player->zoomCamera(") != std::string::npos &&
              src.find("player->pinchEnded()") != std::string::npos,
              "главный цикл передаёт щипок камере игрока и говорит, когда пальцы сняты");
        check(src.find("settingsConst().cameraDistance") != std::string::npos,
              "и берёт сохранённую дальность при создании игрока");
    }
}

// ------------------------------------------------------------
// Кольцо джойстика — вне выреза камеры.
//
// TouchInput отодвигал кольцо только от пояса, о вырезе не знал: палец
// у края со стороны выреза ставил кольцо частью под камеру. Теперь
// игра каждый кадр отдаёт вырез (setSafeInsets), и кольцо встаёт
// целиком вне него — как стик полигона (Gallery::stickCenterFor).
// Вырез слева и справа, джойстик на его стороне у правши и левши; без
// выреза и с другой его стороны — под пальцем, как было.
// ------------------------------------------------------------
void testJoystickClearsCutout() {
    group("управление: кольцо джойстика вне выреза камеры");

    constexpr f32 W = 2400.f, H = 1080.f, CUT = 120.f;
    auto touch = [](input::TouchInput& t, i32 act, f32 x, f32 y, f32 at) {
        touchRaw(t, act, 0, 1, x, y, at);
    };
    for (const bool left : { true, false }) {
        const char* side = left ? "вырез слева, джойстик слева" : "вырез справа, джойстик справа";
        input::TouchInput t;
        t.setViewport((i32)W, (i32)H);
        t.setJoystickLeftHanded(left);
        const f32 R = t.joystick().radius;
        const glm::vec2 edge{ left ? 5.f : W - 5.f, H - 200.f };
        const glm::vec2 mid{ left ? W * 0.2f : W * 0.8f, H - 200.f };
        check(t.joystickCenterFor(edge) == edge, "без выреза у края — под пальцем, как было");

        t.setSafeInsets(left ? CUT : 0.f, 0.f, left ? 0.f : CUT, 0.f);
        touch(t, AMOTION_EVENT_ACTION_DOWN, edge.x, edge.y, 1.f);
        const auto& j = t.joystick();
        const bool clear = left ? j.center.x - R >= CUT - 0.01f : j.center.x + R <= W - CUT + 0.01f;
        char m[200];
        std::snprintf(m, sizeof(m), "%s: палец у выреза заводит джойстик", side);
        check(j.active, m);
        std::snprintf(m, sizeof(m), "%s: кольцо целиком вне выреза", side);
        check(clear, m);
        check(std::fabs(j.center.y - edge.y) < 1e-3f, "по высоте — под пальцем");
        check(glm::length(t.moveAxis()) < 1e-4f, "отодвинутое кольцо само игрока не ведёт");
        touch(t, AMOTION_EVENT_ACTION_MOVE, edge.x, edge.y - R, 1.1f);
        check(t.moveAxis().y > 0.9f, "ведение пальца — от точки касания");
        touch(t, AMOTION_EVENT_ACTION_UP, edge.x, edge.y - R, 1.2f);
        check(t.joystickCenterFor(mid) == mid, "вдали от выреза — под пальцем");

        // Вырез с другой стороны джойстику не мешает.
        t.setSafeInsets(left ? 0.f : CUT, 0.f, left ? CUT : 0.f, 0.f);
        check(t.joystickCenterFor(edge) == edge, "вырез на чужой стороне — под пальцем");

        // Пояс у выреза: кольцо, отодвинутое от пояса, под вырез не уходит.
        t.setSafeInsets(left ? CUT : 0.f, 0.f, left ? 0.f : CUT, 0.f);
        const f32 bx = left ? CUT + 40.f : W - CUT - 40.f - 500.f;
        t.setJoystickKeepOut(bx, H - 110.f, 500.f, 100.f);
        const glm::vec2 c = t.joystickCenterFor({ left ? CUT + 30.f : W - CUT - 30.f, H - 150.f });
        const bool offBelt = c.x + R <= bx || c.x - R >= bx + 500.f || c.y + R <= H - 110.f;
        const bool offCut  = left ? c.x - R >= CUT - 0.01f : c.x + R <= W - CUT + 0.01f;
        std::snprintf(m, sizeof(m), "%s: у пояса — и не на поясе, и не под вырезом", side);
        check(offBelt && offCut && c.y - R >= -0.01f, m);

        // Пояс чуть дальше от выреза: вбок к вырезу короче, чем вверх, и
        // край экрана кандидата уже не отсекает — отсекает граница выреза.
        const f32 bx2 = left ? CUT + 2.f * R - 20.f : W - CUT - 2.f * R + 20.f - 500.f;
        t.setJoystickKeepOut(bx2, H - 110.f, 500.f, 100.f);
        const f32 y0 = H - 110.f - R;
        const glm::vec2 c2 = t.joystickCenterFor({ left ? CUT + R + 5.f : W - CUT - R - 5.f, y0 + 60.f });
        const bool offBelt2 = c2.x + R <= bx2 || c2.x - R >= bx2 + 500.f || c2.y + R <= H - 110.f + 0.01f;
        const bool offCut2  = left ? c2.x - R >= CUT - 0.01f : c2.x + R <= W - CUT + 0.01f;
        std::snprintf(m, sizeof(m), "%s: вбок к вырезу ближе, чем вверх, — всё равно вверх", side);
        check(offBelt2 && offCut2, m);
        t.setJoystickKeepOut(0.f, 0.f, 0.f, 0.f);
    }

    // Вырез сверху: кольцо и после сдвига вверх от пояса — ниже выреза.
    {
        input::TouchInput t;
        t.setViewport((i32)W, (i32)H);
        const f32 R = t.joystick().radius, TOP = 300.f;
        t.setSafeInsets(0.f, TOP, 0.f, 0.f);
        t.setJoystickKeepOut(200.f, 400.f, 500.f, 100.f);
        const glm::vec2 c = t.joystickCenterFor({ 300.f, 450.f });
        check(c.y - R >= TOP - 0.01f, "вырез сверху: кольцо, сдвинутое вверх от пояса, — под вырезом не встаёт");
        check(t.joystickCenterFor({ 300.f, 10.f }).y - R >= TOP - 0.01f,
              "вырез сверху: палец у верхнего края — кольцо ниже выреза");
    }

    // Экран уже двух радиусов между вырезами — граница не действует,
    // кольцо под пальцем (как у полигона).
    {
        input::TouchInput t;
        t.setViewport(200, 1080);
        const f32 R = t.joystick().radius;
        t.setSafeInsets(60.f, 0.f, 60.f, 0.f);
        const glm::vec2 p{ 30.f, 900.f };
        check(200.f - 120.f < 2.f * R, "проба: между вырезами меньше двух радиусов");
        check(t.joystickCenterFor(p) == p, "узкий экран — кольцо под пальцем");
    }

    const std::string src = readSource("app/src/main/cpp/src/main.cpp");
    check(src.find("touch.setSafeInsets(") != std::string::npos,
          "игра отдаёт джойстику вырез каждый кадр (main.cpp)");
}

void testPlayerControls() {
    group("управление: прыжок, ступень, бег");

    Arena arena;
    if (!arena.build(0, 9999)) {
        check(false, "полигон не построился — генерация чанков не дождалась");
        return;
    }

    const f32 dt = 1.f / 60.f;
    const f32 standY = (f32)(Arena::FLOOR + 1);

    // ---- 1. Прыжок по нажатию ----
    {
        physics::CharacterController cc;
        cc.setPosition({ 4.5f, standY, 4.5f });

        // Дать встать на землю.
        physics::MoveInput idle{};
        for (int i = 0; i < 10; ++i) cc.update(*arena.mgr, idle, dt);
        check(cc.state().onGround, "игрок стоит на земле");
        const f32 y0 = cc.state().position.y;

        physics::MoveInput jump{};
        jump.jumpPressed = true;
        cc.update(*arena.mgr, jump, dt);
        check(cc.state().velocity.y > 1.f,
              "нажатие прыжка даёт скорость вверх");

        f32 peak = cc.state().position.y;
        physics::MoveInput hold{};
        for (int i = 0; i < 40; ++i) {
            cc.update(*arena.mgr, hold, dt);
            peak = std::max(peak, cc.state().position.y);
        }
        char m[140];
        std::snprintf(m, sizeof(m), "игрок поднялся на %.2f блока", peak - y0);
        check(peak > y0 + 1.f, m);

        for (int i = 0; i < 120; ++i) cc.update(*arena.mgr, hold, dt);
        check(cc.state().onGround, "и приземлился обратно");
    }

    // ---- 2. Без нажатия прыжка нет ----
    {
        physics::CharacterController cc;
        cc.setPosition({ 4.5f, standY, 4.5f });
        physics::MoveInput idle{};
        f32 peak = 0.f;
        for (int i = 0; i < 60; ++i) {
            cc.update(*arena.mgr, idle, dt);
            peak = std::max(peak, cc.state().position.y);
        }
        check(peak < standY + 0.2f, "без нажатия игрок стоит на месте");
    }

    // ---- 3. Подъём на ступень: плавно, а не телепортом ----
    //
    // Раньше контроллер убеждался, что наверху свободно, и ОДНОЙ
    // СТРОКОЙ переставлял игрока туда: `position.y += h`. Физически
    // верно, на глаз — скачок камеры на полметра.
    {
        Arena stepArena;
        if (!stepArena.build(1, 8)) {
            check(false, "полигон со ступенью не построился");
        } else {
            physics::CharacterController cc;
            cc.setPosition({ 4.5f, standY, 4.5f });

            physics::MoveInput mi{};
            mi.wishDir = { 1.f, 0.f };          // идём в +X, на ступень

            f32 prevY = cc.state().position.y;
            f32 biggestJump = 0.f;
            f32 topY = prevY;
            int framesRising = 0;
            for (int i = 0; i < 180; ++i) {
                cc.update(*stepArena.mgr, mi, dt);
                const f32 y = cc.state().position.y;
                const f32 d = y - prevY;
                if (d > 1e-4f) ++framesRising;
                biggestJump = std::max(biggestJump, std::fabs(d));
                topY = std::max(topY, y);
                prevY = y;
            }

            char m[180];
            std::snprintf(m, sizeof(m), "поднялся на %.2f (ступень 1.0)",
                          topY - standY);
            check(topY > standY + 0.9f, m);

            // Вот это и есть «плавно». За кадр при скорости подъёма
            // 4.5 блока в секунду выходит 0.075 блока; телепорт давал
            // бы всю высоту разом.
            std::snprintf(m, sizeof(m),
                          "самый большой шаг вверх за кадр — %.3f блока",
                          (double)biggestJump);
            check(biggestJump < 0.2f, m);

            std::snprintf(m, sizeof(m), "подъём занял кадров: %d", framesRising);
            check(framesRising >= 5, m);
        }
    }

    // ---- 3б. Стена в два блока остаётся стеной ----
    //
    // Подъём на ступень обязан брать один блок и ровно один: иначе
    // игрок въезжает на отвесные стены, и мир перестаёт держать.
    {
        Arena wall;
        if (!wall.build(2, 8)) {
            check(false, "полигон со стеной не построился");
        } else {
            physics::CharacterController cc;
            cc.setPosition({ 4.5f, standY, 4.5f });
            physics::MoveInput mi{};
            mi.wishDir = { 1.f, 0.f };
            f32 topY = standY;
            int inside = 0;
            for (int i = 0; i < 240; ++i) {
                cc.update(*wall.mgr, mi, dt);
                topY = std::max(topY, cc.state().position.y);
                // Упереться в стену — законно. ВЪЕХАТЬ в неё — нет:
                // изнутри геометрии игрока выталкивает наверх, и так
                // он и оказывался на крыше.
                if (physics::overlapsSolid(*wall.mgr,
                                           cc.box.min(cc.state().position),
                                           cc.box.max(cc.state().position)))
                    ++inside;
            }
            char m[160];
            std::snprintf(m, sizeof(m), "у стены в два блока игрок поднялся на %.2f",
                          topY - standY);
            check(topY < standY + 1.2f, m);
            check(cc.state().position.x < 8.f, "и не прошёл сквозь неё");
            std::snprintf(m, sizeof(m),
                          "и ни одного кадра не был внутри стены (было %d из 240)",
                          inside);
            check(inside == 0, m);
        }
    }

    // ---- 4. Бег быстрее шага ----
    {
        auto travel = [&](bool sprint) {
            physics::CharacterController cc;
            cc.setPosition({ 4.5f, standY, 4.5f });
            physics::MoveInput mi{};
            mi.wishDir = { 0.f, 1.f };
            mi.sprint = sprint;
            for (int i = 0; i < 120; ++i) cc.update(*arena.mgr, mi, dt);
            return cc.state().position.z - 4.5f;
        };
        const f32 walked = travel(false);
        const f32 ran    = travel(true);
        char m[140];
        std::snprintf(m, sizeof(m), "за две секунды шагом %.1f, бегом %.1f",
                      (double)walked, (double)ran);
        check(walked > 1.f, m);
        check(ran > walked * 1.3f, "бег заметно быстрее шага");
    }
}

// ------------------------------------------------------------
// Убитый житель не возвращается.
//
// Тело убитого npc_ai убирал через три секунды, а спавнер считал
// деревню заселённой, пока жив ХОТЬ ОДИН её житель. Отойти на 260
// метров и вернуться — и деревня стояла в полном составе, вместе с
// убитыми. Сохранение для этого не требовалось: хватало прогулки.
//
// Механизм «убитых» при этом был написан дважды. Спавнер считал
// постоянный ключ u64 и тратил его на цвет рубахи; сохранение
// считало свой, u32, из других полей, записывало — и при загрузке
// выбрасывало: «Пока просто читаем и игнорируем».
// ------------------------------------------------------------
// Кактус сделан из кактуса.
//
// В пустыне стояли деревянные столбики цвета дубовой коры: ствол
// кактуса строился из WOOD с пометкой «временно; в идеале — CACTUS»,
// а блока CACTUS в реестре не было вовсе.
// ------------------------------------------------------------
// Узлы ветки Мудрости и правда работают.
//
// Три из двадцати четырёх узлов Древа считались в computeDerived и
// никуда не доходили: potionPowerMult, craftTierBonus и
// maxResonanceMult не читал никто. Очки в них уходили впустую, а два
// из трёх — обязательные родители для работающих узлов ниже по ветке.
// ------------------------------------------------------------
// Репутацию можно потерять, и это что-то меняет.
//
// Reputation::add звали ровно из одного места — награды за квест, и
// только в плюс. Половина шкалы (Unfriendly, Hostile, Hated) была
// недостижима вовсе, а RelationModifiers::talksToPlayer и ::hostile
// не читал никто: вырезав полдеревни, игрок брал квест у следующего
// жителя и спокойно ходил мимо стражи.
// ------------------------------------------------------------
// Перенос предмета пальцем и правда переносит.
//
// ui::DragDrop был написан целиком — захват, порог перетаскивания,
// деление стека долгим тапом, отмена — и DragDrop::begin() не звал
// никто. drag.active не поднимался ни разу за всю жизнь программы, и
// вместе с модулем без применения стояла половина API инвентаря.
//
// Кадр интерфейса строится целиком на процессоре, поэтому проверка
// гоняет НАСТОЯЩИЙ экран инвентаря: те же прямоугольники ячеек, тот
// же разбор касаний, тот же код перекладки.
// ------------------------------------------------------------
// Эликсиры что-то делают.
//
// Четыре эликсира не восстанавливали ни здоровья, ни маны, ни
// выносливости, а ItemDef::effectDuration — единственное, что у них
// было заполнено, — не читал никто. applyConsumable возвращал
// «эффекта нет», и предмет даже не тратился: четыре предмета в игре
// не делали ровно ничего.
// ------------------------------------------------------------
// Печать вихря летит, ложится и подбрасывает.
//
// Бросок идёт не по дуге, а лучом: место падения ищется взглядом и
// опускается до земли. Дуга выглядела бы красивее, но печать кидают
// ровно туда, куда собираются прыгнуть, — и промах на два блока
// означал бы, что прыжок не состоялся.
// ------------------------------------------------------------
// Рывок уносит вперёд, стоит выносливости и не проходит сквозь стены.
//
// Рывок — это скорость на короткое время, а не перенос позиции.
// Перенос пришлось бы проверять на проходимость самому, и по дороге
// он протаскивал бы сквозь стены; скорость идёт через то же
// разрешение коллизий, что и обычный шаг, и упирается сама.
// ------------------------------------------------------------
// Дротик летит и бьёт.
//
// Урон у него не зависит от того, что в руках: дротик — не оружие, а
// расходник, и вкладывать в него ни ковку, ни зачарование некуда.
// Летит настильно, без гравитации: на его дистанции дуга была бы
// только помехой прицелу.
// ------------------------------------------------------------
// По дереву-подземелью и правда можно подняться.
//
// Отдельного блока-лестницы в игре нет: подъём делает контроллер, и
// делает его на один блок за шаг. Значит лестница внутри ствола
// обязана быть ступенчатой и соседней по стороне, а над каждой
// ступенью должно оставаться место для тела.
//
// Проверка не знает, как именно лестница построена, и знать не
// должна. Она берёт СВОЙСТВО: на каждой высоте есть клетка, где
// блок твёрдый, а два над ним пустые, и такая клетка на следующей
// высоте стоит рядом. Ровно это и значит «можно подняться».
// ------------------------------------------------------------
// Лес большой, густой и не обрезан по границам чанков.
//
// Раньше дерево жило строго в своём чанке: анкер выбирался в нём, и
// крона резалась о границу. При кроне радиусом два это было «изредка
// обрезанные ветви», при радиусе пять — половина дерева, срезанная по
// линейке. Поэтому чанк доращивает и деревья соседей, и проверяется
// это прямо: крона дерева с той стороны границы обязана быть здесь.
// ------------------------------------------------------------
// Колодец запоминается, смерть возвращает к нему.
//
// Смерти в игре не было вовсе: здоровье уходило в ноль, звучал звук,
// и на этом всё — игрок оставался стоять с нулём и играть дальше.
// ------------------------------------------------------------
void testWellIsRespawnPoint() {
    group("колодец: точка возвращения");

    world::blocks();
    items::items();

    constexpr u64 SEED = 4242;
    jobs::gJobs.start(2);
    world::ChunkManager world(SEED, 2);

    // Та же деревня, что и в остальных проверках, и найденная тем же
    // способом — через общую раскладку.
    world::VillageSite site;
    for (i32 r = 0; r < 12 && !site.exists; ++r)
        for (i32 a = -r; a <= r && !site.exists; ++a)
            for (i32 b = -r; b <= r && !site.exists; ++b) {
                if (std::max(std::abs(a), std::abs(b)) != r) continue;
                site = world::villageAt(a, b, SEED, &world.generator());
            }
    check(site.exists, "деревня с колодцем нашлась");
    if (!site.exists) { jobs::gJobs.stop(); return; }
    check(site.center.y > 0, "и высота колодца известна, а не нуль");

    const glm::vec3 well{ (f32)site.center.x + 0.5f,
                          (f32)site.center.y,
                          (f32)site.center.z + 0.5f };

    bool ready = loadUntilReady(world, well, site.center.x, site.center.z);
    check(ready, "чанк с колодцем построен");
    if (!ready) { jobs::gJobs.stop(); return; }

    ecs::Registry reg;
    player::Player pl;
    const glm::vec3 far = well + glm::vec3(300.f, 0.f, 300.f);
    pl.init(reg, far);

    auto* rp = reg.get<ecs::Respawn>(pl.entity());
    check(rp != nullptr, "точка возвращения у игрока есть");
    if (!rp) { jobs::gJobs.stop(); return; }
    check(rp->set, "и она задана с самого начала");
    check(glm::length(rp->point - far) < 0.01f,
          "сперва это место появления на свет");

    // ---- Подходим к колодцу ----
    pl.controller.setPosition(well + glm::vec3(1.f, 1.f, 0.f));
    bool bound = false;
    for (int i = 0; i < 60 && !bound; ++i) {
        pl.update(world, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
        if (pl.newRespawnPoint) bound = true;
    }
    check(bound, "колодец замечен и объявлен");
    const glm::vec3 saved = rp->point;
    check(glm::length(glm::vec2(saved.x - well.x, saved.z - well.z)) < 4.f,
          "точка возвращения встала у колодца");
    check(glm::length(glm::vec2(saved.x - well.x, saved.z - well.z)) > 1.f,
          "но не в самой воде посреди него");

    // ---- Второй раз тот же колодец не объявляется ----
    bool again = false;
    for (int i = 0; i < 120; ++i) {
        pl.update(world, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
        if (pl.newRespawnPoint) again = true;
    }
    check(!again, "и повторно про тот же колодец не напоминает");

    // ---- Смерть и возвращение ----
    pl.controller.setPosition(well + glm::vec3(40.f, 6.f, 40.f));
    auto* hp = reg.get<ecs::Health>(pl.entity());
    check(hp != nullptr, "здоровье есть");
    if (!hp) { jobs::gJobs.stop(); return; }
    hp->current = 0.f;

    bool died = false, back = false;
    for (int i = 0; i < 60 * 6 && !back; ++i) {
        pl.update(world, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
        if (pl.justDied)      died = true;
        if (pl.justRespawned) back = true;
    }
    check(died, "смерть замечена");
    check(back, "и игрок вернулся сам, а не остался лежать");
    check(hp->current > hp->max - 0.01f, "вернулся целым");
    const glm::vec3 now = pl.controller.state().position;
    check(glm::length(glm::vec2(now.x - saved.x, now.z - saved.z)) < 1.f,
          "и ровно к запомненному колодцу");

    // ---- Точка переживает сохранение ----
    {
        save::ByteWriter w;
        save::serializePlayer(w, reg, pl.entity());

        ecs::Registry reg2;
        player::Player pl2;
        pl2.init(reg2, glm::vec3(0.f, 64.f, 0.f));
        save::ByteReader r(w.data());
        check(save::deserializePlayer(r, reg2, pl2.entity()),
              "игрок прочитан обратно");
        auto* rp2 = reg2.get<ecs::Respawn>(pl2.entity());
        check(rp2 && rp2->set, "точка возвращения прочитана");
        if (rp2) check(glm::length(rp2->point - saved) < 0.01f,
                       "и это тот же колодец");
    }
    jobs::gJobs.stop();
}


// ------------------------------------------------------------
// Новый мир — новый участник (решение автора 12 октября 2026).
//
// makeWorld уносил героя в новый мир целиком: сумку, кошелёк, уровень,
// способности, задания. «Первые пять минут» — оружие от стража,
// способности по одной — во втором мире так не начинались, а задания
// прошлого мира висели в журнале. Теперь мир уходит вместе со всеми
// своими сущностями, и участник заводится заново тем же путём, что при
// первом запуске (Player::init). Ниже — то же, что делает makeWorld,
// и сверка его исходника.
// ------------------------------------------------------------
void testNewWorldNewParticipant() {
    group("новый мир: новый участник, как при первом запуске");

    world::blocks();
    items::items();
    ecs::Registry reg;
    {
        player::Player old;
        const glm::vec3 first{ 0.5f, 80.f, 0.5f };
        old.init(reg, first);

        // Прожитое в первом мире: колодец, две смерти, добыча, монеты,
        // уровень, задание в журнале — и тварь рядом.
        auto* rp  = reg.get<ecs::Respawn>(old.entity());
        auto* dc  = reg.get<player::DeathCount>(old.entity());
        auto* inv = old.inventory();
        auto* wal = old.wallet();
        auto* prog = old.progression();
        auto* log = reg.get<quests::QuestLog>(old.entity());
        check(rp && dc && inv && wal && prog && log,
              "у героя есть точка возвращения, счёт смертей, сумка, кошелёк, уровень и журнал");
        if (!rp || !dc || !inv || !wal || !prog || !log) return;
        rp->point = glm::vec3(120.5f, 70.f, -40.5f);
        rp->set = true;
        dc->value = 2;
        inv->addItem(items::ITEM_FLINT_PICKAXE, 1);
        wal->gold = 500;
        prog->level = 7;
        quests::Quest q{};
        q.id = 1;
        q.state = quests::QuestState::Active;
        const ecs::Entity qe = reg.create();
        reg.add(qe, q);
        log->addActive(qe);
        log->addHistory(q);
        const ecs::Entity mob = reg.create();
        reg.add(mob, ecs::Transform{});
        reg.add(mob, ecs::EnemyTag{});
    }

    // То же, что makeWorld: мир уходит со всеми сущностями, участник —
    // заново в точке появления нового мира.
    reg.clear();
    const glm::vec3 spawn{ 300.5f, 90.f, 300.5f };
    player::Player pl;
    pl.init(reg, spawn);

    check(reg.aliveCount() == 1 && reg.alive(pl.entity()),
          "в новом мире — один новый участник, твари прошлого ушли");
    check(reg.byStableId(reg.stableId(pl.entity())) == pl.entity(),
          "устойчивый номер участника — снова его");
    const auto* rp  = reg.get<ecs::Respawn>(pl.entity());
    const auto* dc  = reg.get<player::DeathCount>(pl.entity());
    const auto* log = reg.get<quests::QuestLog>(pl.entity());
    check(glm::length(pl.controller.state().position - spawn) < 1e-4f,
          "стоит в точке появления нового мира");
    check(rp && glm::length(rp->point - spawn) < 1e-4f,
          "точка возвращения — она, а не колодец прошлого мира");
    check(dc && dc->value == 0, "счёт смертей — с нуля");
    check(pl.inventory() && pl.inventory()->countOf(items::ITEM_FLINT_PICKAXE) == 0,
          "сумка пуста — прошлой добычи нет");
    check(pl.wallet() && pl.wallet()->gold == 0, "кошелёк пуст");
    check(pl.progression() && pl.progression()->level == 1, "уровень первый");
    check(log && log->activeQuests.empty() && log->history.empty(),
          "заданий прошлого мира в журнале нет — ни идущих, ни сданных");

    const std::string mc = stripComments(readSource("app/src/main/cpp/src/main.cpp"));
    const size_t mw  = mc.find("void makeWorld(u64 seed)");
    const size_t end = mc.find("void createWorld(", mw);
    const std::string body = (mw != std::string::npos && end != std::string::npos)
                                 ? mc.substr(mw, end - mw) : std::string();
    check(!body.empty(), "makeWorld найден");
    // Прежний мир уходит целиком — новым сеансом (ARCH-004): участник
    // держит реестр прежнего сеанса и уходит раньше него.
    const size_t gone    = body.find("player.reset();");
    const size_t session = body.find("session_ = std::make_unique<game::WorldSession>();");
    check(gone != std::string::npos && session != std::string::npos && gone < session &&
          body.find("destroyAllExcept") == std::string::npos,
          "makeWorld уносит прошлый мир целиком — новым сеансом, героя тоже");
    const size_t made = body.find("player = std::make_unique<player::Player>()");
    const size_t init = body.find("session_->enter(*player);");
    check(made != std::string::npos && init != std::string::npos && session < made && made < init,
          "и заводит нового участника в точке появления нового сеанса");
    const std::string wsh = readSource("app/src/main/cpp/src/game/world_session.h");
    check(wsh.find("bool                                   firstStepsDone_ = false;") != std::string::npos,
          "первая цель выдаётся заново: у нового сеанса признак — с нуля");
}

// ------------------------------------------------------------
// Полевой колодец у точки появления — колодец (ROADMAP, «Знак начала
// пути», шаг 2): подошёл — запомнил, смерть возвращает к нему. Стоя
// в точке появления, колодца не коснуться: к нему надо подойти.
// ------------------------------------------------------------
void testFieldWellIsRespawnPoint() {
    group("знак начала пути: полевой колодец возвращает");

    world::blocks();
    items::items();

    constexpr u64 SEED = 4242;
    world::TerrainGenerator gen(SEED);
    world::SpawnVoxelProbe probe(gen, SEED);
    const glm::vec3 spawn = world::startPointOf(gen, SEED, probe).spawn;
    // Колодец ставится в мире без стартовой деревни; план ему её и не
    // передаёт — проверяется сам колодец, а не то, есть ли деревня.
    world::StartMarker mk = world::startMarkerPlan(
        gen, SEED, spawn, nullptr, [&probe](i32 x, i32 y, i32 z) { return probe.block(x, y, z); });
    check(mk.kind == world::StartMarkerKind::FieldWell, "колодец у точки появления встал");
    if (mk.kind != world::StartMarkerKind::FieldWell) return;

    jobs::gJobs.start(2);
    world::ChunkManager world(SEED, 2);
    save::WorldDeltaStore delta;
    delta.attach(world);
    for (const world::MarkerBlock& b : mk.blocks) delta.recordBlock(b.x, b.y, b.z, b.block, b.was);

    bool ready = loadUntilReady(world, spawn, mk.at.x, mk.at.z) && world.isReadyAt((i32)spawn.x, (i32)spawn.z);
    check(ready, "чанки у точки появления построены");
    if (!ready) { jobs::gJobs.stop(); return; }
    {
        world::VoxelReader rd(world);
        check(rd.at(mk.at.x, mk.at.y, mk.at.z) == world::WATER, "и колодец в мире стоит: вода в середине");
    }

    // Знак — факт мира: сервис реестра, как в игре (main.cpp).
    ecs::Registry reg;
    reg.setService<world::StartMarker>(&mk);
    player::Player pl;
    pl.init(reg, spawn);
    auto* rp = reg.get<ecs::Respawn>(pl.entity());
    check(rp != nullptr, "точка возвращения у игрока есть");
    if (!rp) { jobs::gJobs.stop(); return; }

    bool bound = false;
    for (int i = 0; i < 60 && !bound; ++i) {
        pl.controller.setPosition(spawn);
        pl.update(world, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
        if (pl.newRespawnPoint) bound = true;
    }
    check(!bound, "из точки появления колодец не тронут");
    check(glm::length(rp->point - spawn) < 0.01f, "и возвращает пока точка появления");

    // Подсказка у знака (3.2.4, шаг 3): не в первые секунды мира и ровно
    // один раз — колодец ещё не тронут, поэтому «подойди».
    {
        u32 said = 0;
        bool early = false;
        world::StartHint what = world::StartHint::None;
        const int delayTicks = (int)(player::START_HINT_DELAY_S * 60.f);
        for (int i = 0; i < delayTicks + 120; ++i) {
            pl.controller.setPosition(spawn);
            pl.update(world, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
            if (pl.pendingStartHint == world::StartHint::None) continue;
            ++said;
            what  = pl.pendingStartHint;
            early = early || i + 60 < delayTicks;   // 60 тактов прошли выше
            pl.pendingStartHint = world::StartHint::None;
        }
        check(said == 1 && what == world::StartHint::TouchWell && !early,
              "у нетронутого колодца — подсказка «подойди», не сразу и один раз");
    }

    for (int i = 0; i < 60 && !bound; ++i) {
        pl.controller.setPosition(mk.respawn);
        pl.update(world, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
        if (pl.newRespawnPoint) bound = true;
    }
    check(bound, "подошёл — колодец замечен и объявлен");
    check(glm::length(rp->point - mk.respawn) < 0.01f, "точка возвращения — у колодца, не в воде");

    // Смерть вдали — и обратно к колодцу.
    pl.controller.setPosition(spawn + glm::vec3(40.f, 6.f, 40.f));
    auto* hp = reg.get<ecs::Health>(pl.entity());
    check(hp != nullptr, "здоровье есть");
    if (!hp) { jobs::gJobs.stop(); return; }
    hp->current = 0.f;
    bool back = false;
    for (int i = 0; i < 60 * 6 && !back; ++i) {
        pl.update(world, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
        if (pl.justRespawned) back = true;
    }
    check(back, "смерть вернула игрока");
    const glm::vec3 now = pl.controller.state().position;
    check(glm::length(glm::vec2(now.x - mk.respawn.x, now.z - mk.respawn.z)) < 1.f,
          "и ровно к полевому колодцу");
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Мягкое приземление: листва, снег, солома, песок, лёд, вода.
//
// Падение стоит столько, с какой высоты началось, за вычетом того,
// что погасили вода и мягкая опора. Опора, принявшая слишком
// сильный удар, проламывается и уходит из-под ног — тело летит
// дальше сквозь неё с остатком. Так в крону и прыгают: каждый слой
// листвы гасит часть падения.
// ------------------------------------------------------------
void testSoftLandings() {
    group("падение: мягкая опора, проломы и глубина воды");

    world::blocks();
    items::items();
    char m[200];

    // ---- 1. Правило на числах ----
    {
        const world::BlockImpact leaves = world::blocks().get(world::LEAVES).impact;
        const auto a = physics::resolveImpact(leaves, 3.f);
        check(!a.gaveWay && a.dropAfter == 0.f, "листва держит спрыгнувшего с трёх блоков");
        const auto b = physics::resolveImpact(leaves, 14.f);
        check(b.gaveWay && std::fabs(b.dropAfter - 4.f) < 1e-4f,
              "с четырнадцати проламывается, погасив десять блоков");
        const auto c = physics::resolveImpact(leaves, 8.f);
        check(c.gaveWay && c.dropAfter == 0.f,
              "погасила падение целиком, но приняла сильный удар — сломана");
        check(physics::resolveImpact(world::blocks().get(world::STONE).impact, 9.f).dropAfter == 9.f,
              "камень не гасит ничего");
        check(!physics::resolveImpact(world::blocks().get(world::SAND).impact, 60.f).gaveWay,
              "песок не проламывается");
        const f32 v = physics::speedForDrop(14.f, -28.f);
        check(std::fabs(physics::dropForSpeed(v, -28.f) - 14.f) < 1e-3f,
              "высота и скорость переводятся друг в друга без потерь");
        {
            const f32 kWater = world::blocks().get(world::WATER).impact.drag;
            const f32 a1 = physics::plungeSpeed(60.f, kWater * 1.f, 5.f);
            const f32 a2 = physics::plungeSpeed(60.f, kWater * 2.f, 5.f);
            check(a1 < 60.f && a2 < a1 && a2 > 0.f,
                  "вода гасит нырок тем сильнее, чем глубже, и не разворачивает его");
            check(physics::plungeSpeed(60.f, 100.f, 5.f) == 5.f,
                  "медленнее скорости плавания не гасит: дальше тело плывёт");
        }
        check(world::blocks().get(world::LAVA).impact.drag >
              world::blocks().get(world::WATER).impact.drag,
              "лава гуще воды");
    }

    jobs::gJobs.start(2);
    {
        world::ChunkManager world(0x50F7, 2);
        bool ready = loadUntilReady(world, { 8.f, 70.f, 8.f }, 8, 8);
        check(ready, "мир построен");
        if (!ready) { jobs::gJobs.stop(); return; }

        // Площадка: камень под ногами, над ним — чистый воздух.
        const i32 surf = world.generator().reliefHeight(8, 8) + 4;
        auto clear = [&]() {
            for (i32 z = -2; z <= 10; ++z)
                for (i32 x = -2; x <= 10; ++x) {
                    world.setVoxel(x, surf - 1, z, world::STONE);
                    for (i32 y = surf; y < surf + 70; ++y)
                        world.setVoxel(x, y, z, world::AIR);
                }
        };
        // Слой материала 3×3 вокруг точки падения.
        auto layer = [&](i32 y, u16 block) {
            for (i32 z = 3; z <= 5; ++z)
                for (i32 x = 3; x <= 5; ++x) world.setVoxel(x, y, z, block);
        };
        auto at = [&](i32 y) { return world.getVoxel(4, y, 4); };

        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(4.5f, (f32)surf, 4.5f));
        reg.get<progression::Abilities>(pl.entity())->grant(progression::ABILITY_DASH);
        auto* hp = reg.get<ecs::Health>(pl.entity());
        auto* sp = reg.get<ecs::Stamina>(pl.entity());
        check(hp && sp, "здоровье и выносливость есть");
        if (!hp || !sp) { jobs::gJobs.stop(); return; }

        // Падение с высоты `blocks` над точкой `fromY`; вернуть снятое.
        auto fall = [&](f32 fromY, f32 blocks, int dashAt = -1) {
            hp->max = 1000.f;
            hp->current = hp->max;
            hp->invulnTime = 0.f;
            sp->current = sp->max;
            pl.controller.setPosition({ 4.5f, fromY + blocks, 4.5f });
            f32 taken = 0.f;
            for (int i = 0; i < 60 * 10; ++i) {
                player::PlayerInput in;
                in.dashPressed = (i == dashAt);
                pl.update(world, in, 1.f / 60.f, 0.f, 0.f);
                if (pl.lastFallDamage > 0.f) taken += pl.lastFallDamage;
                if (pl.controller.state().onGround && i > 4) break;
            }
            return taken;
        };

        clear();
        const f32 onStone = fall((f32)surf, 14.f);
        std::snprintf(m, sizeof(m), "о камень с четырнадцати — %.0f", (double)onStone);
        check(onStone > 60.f, m);

        // ---- 2. Рывок падения не отменяет ----
        //
        // Рывок обнуляет вертикальную скорость на пятую долю
        // секунды. Считай урон по скорости — и рывок у самой земли
        // стирал бы любое падение.
        {
            // Рывок уносит блоков на десять вперёд: полосу под ним
            // расчищаем, чтобы садился он на тот же камень, а не на
            // природный склон ниже.
            for (i32 z = -2; z <= 30; ++z)
                for (i32 x = 1; x <= 8; ++x) {
                    world.setVoxel(x, surf - 1, z, world::STONE);
                    for (i32 y = surf; y < surf + 20; ++y)
                        world.setVoxel(x, y, z, world::AIR);
                }
            const f32 dashed = fall((f32)surf, 14.f, 50);
            std::snprintf(m, sizeof(m), "рывок у земли: снято %.0f", (double)dashed);
            check(dashed > onStone * 0.9f, m);
        }

        // ---- 3. Листва ----
        {
            clear();
            layer(surf, world::LEAVES);
            check(fall((f32)surf + 1.f, 3.f) == 0.f && at(surf) == world::LEAVES,
                  "с трёх блоков на крону: цел сам и цела листва");
            check(fall((f32)surf + 1.f, 4.5f) == 0.f && at(surf) == world::LEAVES,
                  "с четырёх с половиной — тоже: слабый удар листва держит");

            const f32 one = fall((f32)surf + 1.f, 14.f);
            std::snprintf(m, sizeof(m), "сквозь один слой листвы с четырнадцати — %.0f", (double)one);
            check(one < onStone * 0.25f, m);
            check(at(surf) == world::AIR, "сильный удар проломил листву");
            check(world.getVoxel(3, surf, 3) == world::LEAVES, "а соседние блоки кроны целы");

            // Крона в три слоя: прыжок в дерево с тридцати блоков.
            clear();
            for (i32 y = surf; y < surf + 3; ++y) layer(y, world::LEAVES);
            const f32 tree = fall((f32)surf + 3.f, 30.f);
            std::snprintf(m, sizeof(m), "в крону в три слоя с тридцати — %.0f", (double)tree);
            check(tree == 0.f, m);
            check(at(surf) == world::AIR && at(surf + 1) == world::AIR && at(surf + 2) == world::AIR,
                  "и прошёл её насквозь, слой за слоем");
            check(pl.controller.state().position.y < (f32)surf + 0.1f, "до самой земли");
        }

        // ---- 4. Снег, солома, песок, стекло ----
        {
            clear();
            layer(surf, world::SNOW);
            check(fall((f32)surf + 1.f, 6.f) == 0.f && at(surf) == world::SNOW,
                  "сугроб держит спрыгнувшего с шести блоков");
            const f32 snow = fall((f32)surf + 1.f, 12.f);
            std::snprintf(m, sizeof(m), "в сугроб с двенадцати — %.0f", (double)snow);
            check(snow > 0.f && snow < player::fallDamageFor(13.f), m);
            check(at(surf) == world::AIR, "и провалился сквозь снег");

            clear();
            layer(surf, world::THATCH);
            const f32 hay = fall((f32)surf + 1.f, 20.f);
            std::snprintf(m, sizeof(m), "сквозь соломенную кровлю с двадцати — %.0f", (double)hay);
            check(hay < player::fallDamageFor(21.f) * 0.3f && at(surf) == world::AIR, m);

            clear();
            layer(surf, world::SAND);
            check(fall((f32)surf + 1.f, 5.f) == 0.f && at(surf) == world::SAND,
                  "песок чуть подаётся: с пяти блоков не больно");

            clear();
            layer(surf, world::GLASS);
            fall((f32)surf + 1.f, 6.f);
            check(at(surf) == world::AIR, "стекло под упавшим бьётся");
        }

        // ---- 5. Лёд над водой ----
        //
        // Замёрзшая река: удар проламывает лёд, а вода под ним ловит.
        {
            clear();
            for (i32 y = surf; y < surf + 3; ++y) layer(y, world::WATER);
            layer(surf + 3, world::ICE);
            check(fall((f32)surf + 4.f, 4.f) == 0.f && at(surf + 3) == world::ICE,
                  "по льду ходят: спрыгнувшего он держит");
            const f32 ice = fall((f32)surf + 4.f, 20.f);
            std::snprintf(m, sizeof(m), "сквозь лёд в воду с двадцати — %.0f", (double)ice);
            check(ice < player::fallDamageFor(21.f) * 0.2f, m);
            check(at(surf + 3) == world::AIR, "лёд проломлен");
        }

        // ---- 6. Вода: чем глубже, тем мягче ----
        {
            f32 hurt[4] = {};
            for (i32 depth = 1; depth <= 4; ++depth) {
                clear();
                for (i32 y = surf; y < surf + depth; ++y) layer(y, world::WATER);
                // Шире площадка: течение и снос не должны вынести на
                // сухой камень рядом.
                for (i32 z = -2; z <= 10; ++z)
                    for (i32 x = -2; x <= 10; ++x)
                        for (i32 y = surf; y < surf + depth; ++y)
                            world.setVoxel(x, y, z, world::WATER);
                hurt[depth - 1] = fall((f32)surf + (f32)depth, 20.f);
            }
            std::snprintf(m, sizeof(m), "с двадцати в воду глубиной 1..4: %.0f %.0f %.0f %.0f",
                          (double)hurt[0], (double)hurt[1], (double)hurt[2], (double)hurt[3]);
            check(true, m);
            check(hurt[0] > hurt[1] && hurt[1] >= hurt[2] && hurt[2] >= hurt[3],
                  "чем глубже вода, тем слабее удар о дно");
            check(hurt[0] > 0.f, "в луже по колено с двадцати блоков — больно");
            check(hurt[3] == 0.f, "в четыре блока воды — уже нет");
        }
        clear();
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Рубка: дерево уходит целиком, и модель вместе с ним.
//
// Ствол в сетке мира — столб невидимых блоков. Тронули один — рубкой,
// огнём, взрывом, — и уходит весь столб (ChunkManager::setVoxel), а
// меширование, увидев, что ствола нет, перестаёт показывать модель.
// Игрок получает древесину по числу блоков ствола.
// ------------------------------------------------------------
void testFellingTakesTheWholeTree() {
    group("рубка: дерево уходит целиком, вместе с моделью");

    world::blocks();
    items::items();
    check(items::items().blockToItem(world::TRUNK) == items::ITEM_WOOD,
          "из ствола выходит древесина");
    check(items::items().blockToItem(world::CACTUS_CORE) == items::ITEM_CACTUS,
          "из кактуса — кактус");
    check(world::blocks().get(world::TRUNK).isSolid && world::blocks().get(world::TRUNK).isInvisible,
          "ствол твёрдый, но рисует его не мешер, а рендер растений");

    constexpr u64 SEED = 0xF04E57;
    jobs::gJobs.start(2);
    {
        world::ChunkManager mgr(SEED, 1);
        const auto& gen = mgr.generator();
        // Лесная точка поближе к началу.
        glm::ivec2 at{ 0, 0 };
        bool found = false;
        for (i32 r = 0; r < 60 && !found; ++r)
            for (i32 a = -r; a <= r && !found; ++a)
                for (i32 b = -r; b <= r && !found; ++b) {
                    if (std::max(std::abs(a), std::abs(b)) != r) continue;
                    if (gen.biomeAt(a * 32 + 16, b * 32 + 16) != world::Forest) continue;
                    at = { a * 32 + 16, b * 32 + 16 };
                    found = true;
                }
        check(found, "лес нашёлся");
        bool ready = loadUntilReady(mgr, { (f32)at.x, 80.f, (f32)at.y }, at.x, at.y);
        check(ready, "лесной чанк построен и смеширован");
        auto ch = mgr.findChunk(at.x >> 5, at.y >> 5);
        const world::FloraInstance* tree = nullptr;
        if (ch)
            for (const auto& f : ch->flora)
                if (world::floraIsTree(f.kind) && f.kind != world::FloraKind::Cactus && f.trunk >= 2) {
                    tree = &f;
                    break;
                }
        check(tree != nullptr, "дерево в чанке есть");
        if (ready && ch && tree) {
            const world::FloraInstance t = *tree;
            auto shown = [&] {
                std::lock_guard lk(ch->meshMutex);
                for (const auto& f : ch->mesh.flora)
                    if (f.lx == t.lx && f.lz == t.lz && f.kind == t.kind) return true;
                return false;
            };
            check(shown(), "до рубки дерево видно");
            const i32 wx = ch->coord.x * 32 + t.lx, wz = ch->coord.z * 32 + t.lz;
            // Рубим середину ствола: уходит и низ, и верх.
            const u32 felled = mgr.setVoxel(wx, t.y + 1, wz, world::AIR);
            char m[120];
            std::snprintf(m, sizeof(m), "ствол в %u блоков, срублено %u", (u32)t.trunk, felled);
            check(true, m);
            check(felled == t.trunk, "срублен весь ствол, а не один блок");
            int left = 0;
            for (i32 k = 0; k < t.trunk; ++k)
                if (mgr.getVoxel(wx, t.y + k, wz) != world::AIR) ++left;
            check(left == 0, "от ствола ничего не осталось");
            drainWorldJobs(mgr);
            check(!shown(), "и модель дерева больше не показывается");
            check(mgr.setVoxel(wx, t.y - 1, wz, world::AIR) == 1,
                  "обычный блок по-прежнему меняется один");
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
void testDashMovesForward() {
    group("рывок: уносит вперёд и упирается в стену");

    world::blocks();
    items::items();

    jobs::gJobs.start(2);
    {
        world::ChunkManager world(0xDA54, 2);
        bool ready = loadUntilReady(world, { 8.f, 70.f, 8.f }, 8, 8);
        check(ready, "мир построен");
        if (!ready) { jobs::gJobs.stop(); return; }

        // Ровная площадка: рельеф не должен решать, докуда дорвёшь.
        const i32 surf = world.generator().reliefHeight(8, 8) + 4;
        for (i32 z = -4; z <= 24; ++z)
            for (i32 x = -4; x <= 12; ++x) {
                world.setVoxel(x, surf - 1, z, world::STONE);
                for (i32 y = surf; y < surf + 3; ++y)
                    world.setVoxel(x, y, z, world::AIR);
            }

        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(4.5f, (f32)surf, 4.5f));
        // Рывок получают за главу; здесь меряется сам рывок.
        reg.get<progression::Abilities>(pl.entity())->grant(progression::ABILITY_DASH);

        auto* st = reg.get<ecs::Stamina>(pl.entity());
        check(st != nullptr, "выносливость есть");
        if (!st) { jobs::gJobs.stop(); return; }

        auto runFrames = [&](player::PlayerInput in, int n) {
            for (int i = 0; i < n; ++i) {
                pl.update(world, in, 1.f / 60.f, 0.f, 0.f);
                in.dashPressed = false;   // нажатие, а не удержание
            }
        };

        // ---- Рывок вперёд ----
        // При нулевом рыскании «вперёд» — это +Z.
        st->current = st->max;
        const glm::vec3 before = pl.controller.state().position;
        player::PlayerInput dash;
        dash.dashPressed = true;
        runFrames(dash, 20);
        const glm::vec3 after = pl.controller.state().position;

        const f32 gone = after.z - before.z;
        std::printf("       унесло на %.2f блока\n", (double)gone);
        check(gone > 3.f, "рывок уносит больше чем на три блока");
        check(std::fabs(after.x - before.x) < 0.5f, "и ровно вперёд");
        check(st->current < st->max - 1.f, "выносливость потрачена");

        // ---- Откат ----
        //
        // Сперва даём инерции сойти: после рывка игрок ещё катится, и
        // мерить «сдвинулся или нет» прямо сейчас значило бы мерить
        // накат, а не второй рывок.
        for (int i = 0; i < 20; ++i)
            pl.update(world, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
        check(pl.controller.state().dashCooldown > 0.f, "откат ещё идёт");

        const glm::vec3 p2 = pl.controller.state().position;
        st->current = st->max;
        const f32 stBefore = st->current;
        runFrames(dash, 10);
        const f32 again = pl.controller.state().position.z - p2.z;
        check(again < 0.5f, "пока откат не вышел, рывка не происходит");
        check(st->current >= stBefore - 0.5f,
              "и выносливость за несостоявшийся рывок не берут");

        // ---- Без выносливости рывка нет ----
        for (int i = 0; i < 200; ++i) pl.update(world, player::PlayerInput{},
                                                1.f / 60.f, 0.f, 0.f);
        const glm::vec3 p3 = pl.controller.state().position;
        st->current = 1.f;
        runFrames(dash, 20);
        check(pl.controller.state().position.z - p3.z < 1.f,
              "без выносливости рывка нет");
        check(st->current >= 1.f, "и она при этом не списана");

        // ---- В стену не проходит ----
        pl.controller.setPosition(glm::vec3(4.5f, (f32)surf, 4.5f));
        for (i32 y = surf; y < surf + 3; ++y)
            for (i32 x = 0; x <= 12; ++x)
                world.setVoxel(x, y, 7, world::STONE);

        for (int i = 0; i < 200; ++i) pl.update(world, player::PlayerInput{},
                                                1.f / 60.f, 0.f, 0.f);
        st->current = st->max;
        runFrames(dash, 20);
        const f32 z = pl.controller.state().position.z;
        std::printf("       упёрся на z = %.2f\n", (double)z);
        check(z < 7.f, "рывок упирается в стену, а не проходит сквозь");
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
void testHandcraftWorksAnywhere() {
    group("крафт на ходу: еда и простые вещи без верстака");

    items::items();
    const auto& reg = crafting::recipes();

    // ---- 1. Раздел «без станции» больше не пуст ----
    //
    // StationType::None был в перечислении с самого начала, и
    // canCraft умел его пропускать — но НИ ОДИН рецепт им не
    // пользовался. Весь крафт до единого требовал станции, а станции
    // стоят только в деревнях.
    const auto free = reg.findByStation(crafting::StationType::None);
    {
        char m[120];
        std::snprintf(m, sizeof(m), "рецептов без станции %d из %d",
                      (int)free.size(), (int)reg.count());
        check(true, m);
    }
    check(free.size() >= 4, "рецепты без станции есть");
    check(free.size() < reg.count() / 2,
          "но большинство по-прежнему за станками — деревня нужна");

    // Еда среди них обязательна: «простая еда на ходу» — это про
    // жареное мясо у костра, а не про дротики.
    bool hasFood = false;
    for (const auto* r : free)
        if (r->output.itemId == items::ITEM_MEAT_COOKED ||
            r->output.itemId == items::ITEM_BREAD) hasFood = true;
    check(hasFood, "еда готовится на ходу");

    // А плавка, оружие и зелья — нет: иначе станки стали бы
    // украшением.
    for (const auto* r : free) {
        const auto& def = items::items().get(r->output.itemId);
        check(def.category != items::ItemCategory::Weapon,
              "оружие на коленке не куётся");
    }
    {
        bool smeltFree = false;
        for (const auto* r : free)
            if (r->output.itemId == items::ITEM_IRON_INGOT ||
                r->output.itemId == items::ITEM_GOLD_INGOT) smeltFree = true;
        check(!smeltFree, "и слитки в поле не плавятся");
    }

    // ---- 2. В чистом поле они и правда делаются ----
    items::Inventory inv;
    crafting::CraftContext ctx{};
    ctx.inventory     = &inv;
    ctx.playerLevel   = 1;
    ctx.nearbyStation = crafting::StationType::None;   // станка рядом нет

    const crafting::Recipe* meat = nullptr;
    for (const auto* r : free)
        if (r->output.itemId == items::ITEM_MEAT_COOKED) meat = r;
    check(meat != nullptr, "рецепт жареного мяса найден");
    if (!meat) return;

    // Без ингредиентов — отказ по ингредиентам, а не по станции.
    check(crafting::canCraft(ctx, *meat) ==
              crafting::CraftStatus::MissingIngredients,
          "без мяса не пожаришь, но станок при этом ни при чём");

    for (const auto& in : meat->inputs) inv.addItem(in.itemId, in.count);
    check(crafting::canCraft(ctx, *meat) == crafting::CraftStatus::Ok,
          "с мясом и дровами — можно");
    check(crafting::craft(ctx, *meat) == crafting::CraftStatus::Ok,
          "и крафт проходит");
    check(inv.countOf(items::ITEM_MEAT_COOKED) == meat->output.count,
          "жаркое в сумке");
    check(inv.countOf(items::ITEM_MEAT_RAW) == 0, "сырое ушло");

    // ---- 3. Станочный рецепт в поле по-прежнему недоступен ----
    const auto bench = reg.findByStation(crafting::StationType::Workbench);
    check(!bench.empty(), "станочные рецепты остались");
    if (!bench.empty()) {
        const crafting::Recipe& b = *bench[0];
        for (const auto& in : b.inputs) inv.addItem(in.itemId, in.count);
        check(crafting::canCraft(ctx, b) ==
                  crafting::CraftStatus::MissingStation,
              "а верстачный рецепт в поле не сделать");
        ctx.nearbyStation = crafting::StationType::Workbench;
        check(crafting::canCraft(ctx, b) == crafting::CraftStatus::Ok,
              "у верстака — можно");

        // И наоборот: у верстака ручные рецепты не пропадают. Станок
        // добавляет возможности, а не отбирает — иначе у наковальни
        // нельзя было бы поджарить мясо.
        for (const auto& in : meat->inputs) inv.addItem(in.itemId, in.count);
        check(crafting::canCraft(ctx, *meat) == crafting::CraftStatus::Ok,
              "а у верстака ручные рецепты никуда не деваются");
    }

    // ---- 4. Экран крафта открывается без станка ----
    //
    // Рецептов мало — открыть экран было нечем: он открывался одной
    // подсказкой «использовать», которая появляется только рядом со
    // станком. Потом ремесло жило плиткой в паузе; теперь оно в сумке
    // — кнопкой в строке заголовка, — и открывается именно как
    // ремесло на ходу, а не «что рядом»: у станка вход свой.
    {
        const config::Settings savedCfg = config::settingsConst();
        config::settings() = config::Settings{};
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0xC4AF7ull, 1);

        ui::UiSystem sys;
        sys.setDensityDpi(420);
        sys.setScreenSize(2306, 1080);
        sys.resetTo(ui::Screen::Hud);
        sys.openInventory();
        // Стоим у наковальни — кнопка сумки всё равно ведёт в ремесло
        // на ходу.
        sys.nearbyStation = crafting::StationType::Anvil;

        auto frame = [&]() { sys.tickUi(1.f / 60.f); sys.buildFrame(pl, wd, 60.f); };
        frame();
        const ui::Rect b = sys.inventoryCraftButton();
        const f32 cx = b.x + b.w * 0.5f, cy = b.y + b.h * 0.5f;
        sys.routeTouch(1, cx, cy, 0);
        frame();
        sys.routeTouch(1, cx, cy, 1);
        frame();
        check(sys.screen == ui::Screen::Crafting,
              "из сумки кнопкой открывается ремесло");
        check(sys.nearbyStation == crafting::StationType::None,
              "и открылось именно как ремесло на ходу");
        sys.onBackPressed();
        check(sys.screen == ui::Screen::Inventory,
              "«назад» из ремесла возвращает в сумку");

        bool inPause = false;
        for (const auto& e : ui::menuEntries())
            if (e.target == ui::Screen::Crafting) inPause = true;
        check(!inPause, "в паузе ремесла больше нет — вход не дублируется");
        config::settings() = savedCfg;
    }
}

// ------------------------------------------------------------
void testSwimmingAndDiving() {
    group("плавание: держаться на плаву, нырять и не жить на дне");

    world::blocks();
    items::items();

    jobs::gJobs.start(2);
    {
        world::ChunkManager world(0x57174Bu, 2);
        bool ready = loadUntilReady(world, { 8.f, 70.f, 8.f }, 8, 8);
        check(ready, "мир построен");
        if (!ready) { jobs::gJobs.stop(); return; }

        // Озеро: каменная чаша, двенадцать блоков воды, над ней воздух.
        const i32 floorY = world.generator().reliefHeight(8, 8) + 4;
        const i32 topY   = floorY + 12;
        for (i32 z = -8; z <= 12; ++z)
            for (i32 x = -8; x <= 12; ++x) {
                world.setVoxel(x, floorY - 1, z, world::STONE);
                for (i32 y = floorY; y < topY; ++y)
                    world.setVoxel(x, y, z, world::WATER);
                for (i32 y = topY; y < topY + 20; ++y)
                    world.setVoxel(x, y, z, world::AIR);
            }

        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(4.5f, (f32)topY + 2.f, 4.5f));
        auto* hp = reg.get<ecs::Health>(pl.entity());
        auto* br = reg.get<ecs::Breath>(pl.entity());
        check(hp && br, "здоровье и дыхание есть");
        if (!hp || !br) { jobs::gJobs.stop(); return; }

        auto run = [&](player::PlayerInput in, int n) {
            for (int i = 0; i < n; ++i)
                pl.update(world, in, 1.f / 60.f, 0.f, 0.f);
        };
        auto y = [&]{ return pl.controller.state().position.y; };

        // ---- 1. Упавший в воду всплывает и ДЕРЖИТСЯ ----
        //
        // Держится — вот чего не было: выталкивание работало всегда,
        // и отпустивший клавиши улетал вверх, покуда была вода.
        run(player::PlayerInput{}, 60 * 6);
        const f32 floatY = y();
        // Равновесие у самой кромки: выталкивание поднимает, пока
        // ноги не выйдут из воды, дальше тянет обратно. Спрашивать
        // тут inWater бессмысленно — он мигает на самой линии; важно,
        // что игрок ВСПЛЫЛ и остался у поверхности, а не утонул и не
        // улетел.
        check(std::fabs(floatY - (f32)topY) < 1.5f,
              "упавший в воду всплывает к поверхности");
        run(player::PlayerInput{}, 60 * 3);
        {
            char m[140];
            std::snprintf(m, sizeof(m),
                          "на плаву: y = %.2f, через три секунды %.2f (вода до %d)",
                          (double)floatY, (double)y(), topY);
            check(true, m);
        }
        check(std::fabs(y() - floatY) < 1.0f, "и держится на одном уровне");
        check(!pl.controller.state().submerged,
              "голова при этом над водой");
        check(br->current > br->max - 0.5f, "и воздух полон");

        // ---- 2. Нырок: погружение по нажатию ----
        player::PlayerInput dive;
        dive.crouch = true;
        run(dive, 60 * 3);
        {
            char m[120];
            std::snprintf(m, sizeof(m), "нырнув на три секунды, ушёл на %.1f блока",
                          (double)(floatY - y()));
            check(true, m);
        }
        check(floatY - y() > 4.f, "нажатием игрок уходит под воду");
        check(pl.controller.state().submerged, "и он именно под водой");

        // ---- 3. Под водой он ВИСИТ, а не выскакивает ----
        //
        // Главное, чего не хватало: отпустил — и тебя выбросило.
        const f32 deepY = y();
        run(player::PlayerInput{}, 60 * 3);
        {
            char m[140];
            std::snprintf(m, sizeof(m),
                          "отпустив всё на три секунды: было %.2f, стало %.2f",
                          (double)deepY, (double)y());
            check(true, m);
        }
        check(y() < deepY + 0.5f, "отпустив клавиши, наверх не выбрасывает");
        check(pl.controller.state().submerged, "он всё ещё под водой");
        check(y() > (f32)floorY - 0.5f, "и не проваливается сквозь дно");

        // ---- 4. Всплытие по нажатию ----
        player::PlayerInput rise;
        rise.jumpHeld = true;
        const f32 fromY = y();
        run(rise, 60 * 3);
        check(y() > fromY + 3.f, "нажатием игрок всплывает");

        // ---- 5. Воздух кончается, и это больно ----
        {
            hp->current = hp->max;
            br->current = br->max;
            // Уводим на дно и держим.
            run(dive, 60 * 4);
            check(pl.controller.state().submerged, "ушли под воду");
            const f32 airMid = br->current;
            run(dive, 60 * 4);
            {
                char m[140];
                std::snprintf(m, sizeof(m), "воздух: было %.1f, стало %.1f из %.1f",
                              (double)airMid, (double)br->current, (double)br->max);
                check(true, m);
            }
            check(br->current < airMid, "под водой воздух убывает");

            bool drowned = false;
            for (int i = 0; i < 60 * 30 && !drowned; ++i) {
                pl.update(world, dive, 1.f / 60.f, 0.f, 0.f);
                if (pl.justDrowned) drowned = true;
            }
            check(drowned, "когда воздух кончился, игрок захлёбывается");
            check(br->current < 0.01f, "и запас на нуле");
            check(hp->current < hp->max, "здоровье при этом убывает");

            // Темп захлёба. Урон идёт ГЛОТКАМИ, а не потоком:
            // тонущий должен успеть всплыть, а не умереть за
            // полсекунды. Считать надо за отрезок времени — на одном
            // кадре поток от глотка не отличить.
            hp->current = hp->max;
            hp->invulnTime = 0.f;
            int gulps = 0;
            for (int i = 0; i < 60 * 5; ++i) {
                pl.update(world, dive, 1.f / 60.f, 0.f, 0.f);
                if (pl.justDrowned) ++gulps;
            }
            {
                char m[140];
                std::snprintf(m, sizeof(m),
                              "за пять секунд без воздуха глотков %d, снято %.0f",
                              gulps, (double)(hp->max - hp->current));
                check(true, m);
            }
            check(gulps >= 3 && gulps <= 7,
                  "захлёб приходит раз в секунду, а не каждый кадр");
            check(hp->current > hp->max * 0.4f,
                  "и за пять секунд не убивает насмерть");
        }

        // ---- 6. Всплыл — отдышался ----
        {
            const f32 wasAir = br->current;
            run(rise, 60 * 8);
            check(!pl.controller.state().submerged, "всплыл");
            {
                char m[120];
                std::snprintf(m, sizeof(m), "отдышался: %.1f -> %.1f",
                              (double)wasAir, (double)br->current);
                check(true, m);
            }
            check(br->current > br->max - 0.5f, "и воздух набрался обратно");
        }

        // ---- 7. Брод: по щиколотку стоят на дне, а не всплывают ----
        //
        // Выталкивало любого, у кого мокрые ноги: зайдя в лужу в один
        // блок, игрок всплывал НАД ней и болтался поверх воды.
        // Стоять в воде было нельзя вовсе — только плавать.
        {
            for (i32 z = -8; z <= 12; ++z)
                for (i32 x = -8; x <= 12; ++x)
                    for (i32 y2 = floorY + 1; y2 < topY + 20; ++y2)
                        world.setVoxel(x, y2, z, world::AIR);
            pl.controller.setPosition({ 4.5f, (f32)floorY + 3.f, 4.5f });
            br->current = br->max;
            hp->current = hp->max;
            int grounded = 0;
            for (int i = 0; i < 60 * 4; ++i) {
                pl.update(world, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
                if (pl.controller.state().onGround) ++grounded;
            }
            {
                char m[160];
                std::snprintf(m, sizeof(m),
                              "в луже глубиной в блок: стоит на y = %.2f (дно %d), "
                              "кадров на земле %d из 240",
                              (double)y(), floorY, grounded);
                check(true, m);
            }
            // Мерим ПОЛОЖЕНИЕ, а не признак «на земле»: в воде
            // контроллер сообщает о контакте с землёй лишь на кадре
            // касания, а стоящий на дне его больше не задевает.
            // Утверждение здесь — «не всплыл», и проверяется оно
            // высотой.
            check(y() < (f32)floorY + 0.5f,
                  "в луже игрок стоит на дне, а не плавает поверх");
            (void)grounded;
            check(!pl.controller.state().submerged, "голова снаружи");
            check(br->current > br->max - 0.5f, "и воздух не тратится");
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
void testNoRunningOnWater() {
    group("плавание: по воде не бегают, на берег выбираются, прыжок с удержания");

    Arena arena;
    if (!arena.build(0, 9999)) {
        check(false, "полигон не построился — генерация чанков не дождалась");
        return;
    }
    world::ChunkManager& w = *arena.mgr;
    const f32 dt = 1.f / 60.f;

    // Пруд глубиной в десять блоков, вода вровень с полом: берег
    // по краям — в уровень с водой. С запада берег на блок выше
    // воды, с севера — скала в три блока.
    const i32 W = Arena::FLOOR + 1;           // верх воды
    for (i32 z = -12; z <= 12; ++z)
        for (i32 x = -12; x <= 12; ++x)
            for (i32 y = W - 10; y < W; ++y)
                w.setVoxel(x, y, z, world::WATER);
    for (i32 z = -16; z <= 16; ++z)
        for (i32 x = -16; x <= -13; ++x)
            w.setVoxel(x, W, z, world::STONE);
    for (i32 z = 13; z <= 16; ++z)
        for (i32 x = -12; x <= 12; ++x)
            for (i32 y = W; y < W + 3; ++y)
                w.setVoxel(x, y, z, world::STONE);

    auto settle = [&](physics::CharacterController& cc) {
        physics::MoveInput idle{};
        for (int i = 0; i < 60 * 3; ++i) cc.update(w, idle, dt);
    };

    // ---- 1. Прыжок и рывок не выносят из воды ----
    //
    // Держа прыжок, игрок раньше выгребал до тех пор, пока из воды не
    // выйдут ступни, — а выше считался в воздухе: скорость бега,
    // рывок. Так по воде и бегали: прыжок зажат, рывок раз в секунду.
    {
        physics::CharacterController cc;
        cc.setPosition({ -8.5f, (f32)W - 4.f, 0.5f });
        settle(cc);
        const f32 x0 = cc.state().position.x;
        physics::MoveInput in{};
        in.wishDir = { 1.f, 0.f };
        in.faceDir = { 1.f, 0.f };
        in.jumpHeld = true;
        in.sprint = true;
        bool leftWater = false, dashed = false;
        f32 top = -1e9f;
        for (int i = 0; i < 60 * 4; ++i) {
            in.dashPressed = (i % 30 == 0);
            cc.update(w, in, dt);
            if (!cc.state().inWater) leftWater = true;
            if (cc.state().dashing()) dashed = true;
            top = std::max(top, cc.state().position.y);
        }
        const f32 went = cc.state().position.x - x0;
        char m[256];   // кириллица — по два байта на букву
        std::snprintf(m, sizeof(m),
                      "за четыре секунды с прыжком и рывками: проплыл %.1f блока, "
                      "ступни поднимались до %.2f (вода до %d)",
                      (double)went, (double)top, W);
        check(true, m);
        check(!leftWater, "из воды не выходит ни на кадр");
        check(!dashed, "рывок в воде не срабатывает");
        check(went < cc.swimSpeed * 4.f + 0.5f, "и быстрее, чем плывут, не движется");
        check(!cc.state().submerged, "а голова при этом над водой");
    }

    // ---- 2. Берег вровень с водой: выбрался ----
    auto climb = [&](glm::vec3 from, glm::vec2 dir, f32 needY, const char* what) {
        physics::CharacterController cc;
        cc.setPosition(from);
        settle(cc);
        physics::MoveInput in{};
        in.wishDir = dir;
        in.faceDir = dir;
        in.jumpHeld = true;
        bool out = false;
        for (int i = 0; i < 60 * 4 && !out; ++i) {
            cc.update(w, in, dt);
            out = cc.state().onGround && !cc.state().inWater &&
                  cc.state().position.y >= needY - 0.01f;
        }
        char m[160];
        std::snprintf(m, sizeof(m), "%s: стоит на y = %.2f, x = %.2f, z = %.2f",
                      what, (double)cc.state().position.y,
                      (double)cc.state().position.x, (double)cc.state().position.z);
        check(true, m);
        return out;
    };
    check(climb({ 10.5f, (f32)W - 4.f, 0.5f }, { 1.f, 0.f }, (f32)W, "берег вровень с водой"),
          "на берег вровень с водой выбирается, держа прыжок");
    check(climb({ -10.5f, (f32)W - 4.f, 0.5f }, { -1.f, 0.f }, (f32)W + 1.f,
                "берег на блок выше воды"),
          "и на берег на блок выше воды тоже");
    check(!climb({ 0.5f, (f32)W - 4.f, 10.5f }, { 0.f, 1.f }, (f32)W + 1.f,
                 "скала в три блока"),
          "а на скалу в три блока из воды не влезть");

    // ---- 3. Прыжок с удержания ----
    //
    // Держишь прыжок — прыгаешь каждый раз, как коснёшься земли.
    {
        physics::CharacterController cc;
        cc.setPosition({ 20.5f, (f32)W, 0.5f });
        settle(cc);
        check(cc.state().onGround, "стоит на земле");
        physics::MoveInput hold{};
        hold.jumpHeld = true;
        int jumps = 0;
        bool was = cc.state().onGround;
        for (int i = 0; i < 60 * 3; ++i) {
            cc.update(w, hold, dt);
            const bool now = cc.state().onGround;
            if (was && !now && cc.state().velocity.y > 1.f) ++jumps;
            was = now;
        }
        char m[120];
        std::snprintf(m, sizeof(m), "за три секунды с зажатым прыжком прыжков: %d", jumps);
        check(true, m);
        check(jumps >= 3, "с зажатой кнопкой игрок прыгает раз за разом");

        physics::MoveInput idle{};
        for (int i = 0; i < 60; ++i) cc.update(w, idle, dt);
        int after = 0;
        was = cc.state().onGround;
        for (int i = 0; i < 60 * 2; ++i) {
            cc.update(w, idle, dt);
            const bool now = cc.state().onGround;
            if (was && !now) ++after;
            was = now;
        }
        check(after == 0 && cc.state().onGround, "отпустил — стоит");
    }
}

// ------------------------------------------------------------
void testRunningAndFightingTire() {
    group("утомление: бег и долгий бой опускают потолок выносливости");

    world::blocks();
    items::items();

    jobs::gJobs.start(2);
    {
        world::ChunkManager world(0xFA71, 2);
        bool ready = loadUntilReady(world, { 8.f, 70.f, 8.f }, 8, 8);
        check(ready, "мир построен");
        if (!ready) { jobs::gJobs.stop(); return; }

        // Ровная площадка: бежать надо по земле, а не скатываться со
        // склона и не упираться в холм — иначе «бежит ли он» решал бы
        // рельеф. Восемь блоков воздуха над ней: трёх не хватало, и
        // на первом же пригорке бегун вставал.
        const i32 surf = world.generator().reliefHeight(8, 8) + 4;
        for (i32 z = -8; z <= 56; ++z)
            for (i32 x = -8; x <= 24; ++x) {
                world.setVoxel(x, surf - 1, z, world::STONE);
                for (i32 y = surf; y < surf + 9; ++y)
                    world.setVoxel(x, y, z, world::AIR);
            }
        const glm::vec3 padStart{ 4.5f, (f32)surf, 4.5f };

        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, padStart);

        auto* st = reg.get<ecs::Stamina>(pl.entity());
        auto* fg = reg.get<ecs::Fatigue>(pl.entity());
        check(st && fg, "выносливость и утомление у игрока есть");
        if (!st || !fg) { jobs::gJobs.stop(); return; }
        check(fg->value < 0.001f, "свежий игрок не утомлён");

        // Кадр игры — это и шаг игрока, и шаг прогрессии: реген и
        // спад утомления живут в tickProgression, и без него игрок в
        // проверке не отдыхал бы вовсе.
        auto step = [&](const player::PlayerInput& in, int n) {
            for (int i = 0; i < n; ++i) {
                pl.update(world, in, 1.f / 60.f, 0.f, 0.f);
                progression::tickProgression(reg, 1.f / 60.f);
            }
        };
        // Долгий бег не умещается на площадке, а гонять его по
        // настоящему рельефу нельзя: проверка мерила бы холмы.
        // Поэтому каждые полсекунды возвращаем на начало.
        auto runLong = [&](const player::PlayerInput& in, int n) {
            for (int i = 0; i < n; ++i) {
                if (i % 30 == 0) pl.controller.setPosition(padStart);
                pl.update(world, in, 1.f / 60.f, 0.f, 0.f);
                progression::tickProgression(reg, 1.f / 60.f);
            }
        };

        player::PlayerInput run;
        run.moveAxis = { 0.f, 1.f };
        run.sprint   = true;

        // ---- 1. Стоя на месте с зажатым бегом никто не устаёт ----
        {
            player::PlayerInput still;
            still.sprint = true;           // кнопка есть, хода нет
            const f32 s0 = st->current;
            step(still, 120);
            check(fg->value < 0.001f, "стоя на месте не устают");
            check(st->current >= s0 - 0.01f,
                  "и выносливость за это не берут");
        }

        // ---- 2. Бег тратит выносливость ----
        const f32 sBefore = st->current;
        const glm::vec3 p0 = pl.controller.state().position;
        step(run, 180);                   // три секунды бега
        const f32 ran = pl.controller.state().position.z - p0.z;
        {
            char m[140];
            std::snprintf(m, sizeof(m),
                          "за три секунды пробежал %.1f блока, "
                          "выносливость %.1f -> %.1f, утомление %.3f",
                          (double)ran, (double)sBefore,
                          (double)st->current, (double)fg->value);
            check(true, m);
        }
        check(ran > 12.f, "бег и правда быстрее шага");
        check(st->current < sBefore - 3.f, "бег тратит выносливость");
        check(fg->value > 0.02f, "и копит утомление");

        // ---- 3. Выдохшийся переходит на шаг ----
        //
        // На бегу запас не восстанавливается: реген ждёт секунду без
        // трат, а бегущий тратит каждый кадр. Поэтому бежать без
        // передышки дольше десятка секунд нельзя.
        bool everWinded = false;
        for (int i = 0; i < 60 * 12; ++i) {
            if (i % 30 == 0) pl.controller.setPosition(padStart);
            pl.update(world, run, 1.f / 60.f, 0.f, 0.f);
            progression::tickProgression(reg, 1.f / 60.f);
            if (pl.winded()) everWinded = true;
        }
        {
            char m[140];
            std::snprintf(m, sizeof(m),
                          "после двенадцати секунд бега осталось %.1f из %.1f",
                          (double)st->current, (double)st->max);
            check(true, m);
        }
        check(st->current < st->max * 0.4f,
              "на бегу запас не восстанавливается");
        check(everWinded, "и рано или поздно бегун выдыхается");

        // Доводим до выдоха ровно сейчас: между выдохами он успевает
        // отдышаться и снова побежать, и померить «шаг выдохшегося»
        // наугад нельзя.
        for (int i = 0; i < 60 * 20 && !pl.winded(); ++i) {
            if (i % 30 == 0) pl.controller.setPosition(padStart);
            pl.update(world, run, 1.f / 60.f, 0.f, 0.f);
            progression::tickProgression(reg, 1.f / 60.f);
        }
        check(pl.winded(), "выдохся");

        // Мерим с начала площадки: холм на пути сказал бы о рельефе,
        // а не о беге. И сравниваем с ПРОСТЫМ ШАГОМ, а не с числом:
        // утверждение здесь — «выдохшийся идёт ровно шагом».
        auto travel = [&](const player::PlayerInput& in) {
            pl.controller.setPosition(padStart);
            const f32 z0 = pl.controller.state().position.z;
            step(in, 40);
            return pl.controller.state().position.z - z0;
        };
        const f32 wind = travel(run);
        player::PlayerInput walk;
        walk.moveAxis = { 0.f, 1.f };
        const f32 plain = travel(walk);
        {
            char m[150];
            std::snprintf(m, sizeof(m),
                          "выдохшись, прошёл %.2f блока; просто шагом — %.2f",
                          (double)wind, (double)plain);
            check(true, m);
        }
        check(plain > 1.f, "шагом он идёт");
        check(std::fabs(wind - plain) < 0.5f,
              "выдохшись, игрок идёт ровно шагом, а не бежит");

        // ---- 4. Отдышавшись, бежит снова ----
        step(player::PlayerInput{}, 60 * 8);
        check(st->current > player::SPRINT_RESUME,
              "стоя, выносливость набирается обратно");
        pl.controller.setPosition(padStart);
        const glm::vec3 pr = pl.controller.state().position;
        step(run, 60);
        check(pl.controller.state().position.z - pr.z > 6.f,
              "отдышавшись, бежит снова");

        // ---- 5. Утомление опускает ПОТОЛОК ----
        //
        // Главное свойство: выносливость восстанавливается за десяток
        // секунд, утомление — нет. Вымотанный отдыхает и всё равно не
        // набирает полную шкалу.
        fg->value = 1.f;
        fg->restTimer = 0.f;
        step(player::PlayerInput{}, 60 * 10);
        {
            char m[140];
            std::snprintf(m, sizeof(m),
                          "вымотанный за десять секунд отдыха набрал %.1f из %.1f",
                          (double)st->current, (double)st->max);
            check(true, m);
        }
        const f32 ceil10 = progression::staminaCeiling(reg, pl.entity());
        check(st->current <= ceil10 + 0.5f,
              "вымотанному шкала доверху не наливается");
        check(st->current < st->max - 5.f,
              "и до полной ей заметно не хватает");
        check(st->current > st->max * 0.3f,
              "но половину он всё-таки набирает");
        check(fg->value < 1.f, "и само утомление понемногу спадает");

        // Зелье тоже не отменяет усталость.
        progression::restoreStamina(reg, pl.entity(), 500.f);
        check(st->current <= progression::staminaCeiling(reg, pl.entity()) + 0.5f,
              "зельем поверх потолка не налить");
        check(st->current < st->max - 5.f, "и полной шкалы зелье не даёт");

        // ---- 6. Отдых возвращает потолок ----
        fg->value = 1.f;
        fg->restTimer = 0.f;
        step(player::PlayerInput{}, 60 * 40);
        check(fg->value < 0.05f, "долгий отдых снимает утомление");
        check(st->current > st->max - 1.f, "и шкала снова наливается доверху");

        // ---- 7. Долгий бой выматывает ----
        {
            ecs::Registry creg;
            player::Player cp;
            cp.init(creg, glm::vec3(4.5f, (f32)surf, 4.5f));
            auto* cfg = creg.get<ecs::Fatigue>(cp.entity());
            auto* cst = creg.get<ecs::Stamina>(cp.entity());
            check(cfg && cst, "у бойца есть и то, и другое");
            if (cfg && cst) {
                const f32 f0 = cfg->value;
                // Полминуты непрерывных взмахов — затяжная драка.
                // Выносливость доливаем: мерим утомление, а не то,
                // хватило ли сил на сороковой удар.
                player::PlayerInput swing;
                swing.attackPressed = true;
                swing.attackHeld    = true;
                for (int i = 0; i < 60 * 30; ++i) {
                    cst->current = cst->max;
                    cp.update(world, swing, 1.f / 60.f, 0.f, 0.f);
                    progression::tickProgression(creg, 1.f / 60.f);
                }
                {
                    char m[120];
                    std::snprintf(m, sizeof(m),
                                  "после получаса... то есть полминуты боя "
                                  "утомление %.3f", (double)cfg->value);
                    check(true, m);
                }
                check(cfg->value > f0 + 0.1f, "долгий бой выматывает");
            }
        }

        // ---- 8. Смерть возвращает отдохнувшим ----
        fg->value = 0.9f;
        if (auto* hp = reg.get<ecs::Health>(pl.entity())) hp->current = 0.f;
        bool back = false;
        for (int i = 0; i < 60 * 6 && !back; ++i) {
            pl.update(world, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
            progression::tickProgression(reg, 1.f / 60.f);
            if (pl.justRespawned) back = true;
        }
        check(back, "игрок вернулся");
        check(fg->value < 0.01f, "и вернулся отдохнувшим, а не вымотанным");
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
void testGustSealThrowAndLift() {
    group("печать вихря: бросается, ложится и подбрасывает");

    world::blocks();
    items::items();

    check(items::items().get(items::ITEM_GUST_SEAL).category ==
          items::ItemCategory::Throwable, "печать вихря — метательный предмет");

    // ---- Бросать некуда: земли под точкой падения нет ----
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager empty(0xE3, 1);   // чанки не строились

        auto* inv = pl.inventory();
        check(inv != nullptr, "инвентарь есть");
        if (!inv) return;
        auto& slot = inv->activeSlot();
        slot.itemId = items::ITEM_GUST_SEAL;
        slot.count  = 2;

        const items::UseResult r = pl.useItem(
            empty, items::INV_HOTBAR_OFFSET + inv->activeHotbar);
        check(r == items::UseResult::NoEffect, "в пустоту печать не кидается");
        check(inv->activeSlot().count == 2,
              "и из рук при этом не пропадает");
    }

    jobs::gJobs.start(2);
    {
        world::ChunkManager world(0x7A3B, 2);

        // Ровное место ищем тем же перебором, каким игра выбирает
        // место появления: прибитая точка (8, 8) однажды оказалась
        // на склоне горы, и брошенная вперёд печать утыкалась в этот
        // склон в двух шагах.
        const world::SpawnSearch flat =
            world::findSpawn(world.generator(), 0x7A3B, 0, 0);
        check(flat.found, "ровное место для броска нашлось");
        if (!flat.found) { jobs::gJobs.stop(); return; }
        const f32 SX = (f32)flat.point.x + 0.5f;
        const f32 SZ = (f32)flat.point.z + 0.5f;

        bool ready = loadUntilReady(world, { SX, 70.f, SZ }, flat.point.x, flat.point.z);
        check(ready, "мир под ногами построен");

        if (ready) {
            const i32 surf = flat.point.y;

            ecs::Registry reg;
            player::Player pl;
            pl.init(reg, glm::vec3(SX, (f32)surf, SZ));
            auto* inv = pl.inventory();
            auto& slot = inv->activeSlot();
            slot.itemId = items::ITEM_GUST_SEAL;
            slot.count  = 2;

            // ---- Бросок ----
            const items::UseResult r = pl.useItem(
                world, items::INV_HOTBAR_OFFSET + inv->activeHotbar);
            check(r == items::UseResult::Consumed, "печать брошена");
            check(inv->activeSlot().count == 1, "и списан из пояса");

            auto& pool = reg.pool<items::GustSeal>();
            check(pool.size() == 1, "в мире появилась ровно одна печать");
            if (pool.size() != 1) { jobs::gJobs.stop(); return; }

            const ecs::Entity te = pool.entityAt(0);
            auto* ttf = reg.get<ecs::Transform>(te);
            check(ttf != nullptr, "у него есть место в мире");
            if (!ttf) { jobs::gJobs.stop(); return; }

            // Лёг на землю, а не завис и не утонул в камне.
            world::VoxelReader rd(world);
            const i32 bx = (i32)std::floor(ttf->position.x);
            const i32 by = (i32)std::floor(ttf->position.y);
            const i32 bz = (i32)std::floor(ttf->position.z);
            check(rd.at(bx, by, bz) == world::AIR, "сам он в воздухе");
            check(world::blocks().isSolid(rd.at(bx, by - 1, bz)),
                  "а под ним твёрдый блок");

            // И лёг ВПЕРЕДИ: прицел по умолчанию смотрит на север.
            check(ttf->position.z < SZ - 1.f,
                  "лёг перед игроком, а не под ноги");

            // ---- Подброс ----
            const f32 up = items::gustSealLiftAt(
                reg, ttf->position, -6.f);
            check(up > 5.f, "падающего он подбрасывает");

            // Сразу второй раз — нет: иначе печать ловит игрока на
            // первом же кадре подъёма.
            check(items::gustSealLiftAt(reg, ttf->position, -6.f) == 0.f,
                  "и не подбрасывает второй раз подряд");

            // Летящего вверх не трогает вовсе.
            items::updateGustSeals(reg, 1.f);
            check(items::gustSealLiftAt(reg, ttf->position, 6.f) == 0.f,
                  "летящего вверх не трогает");

            // Мимо диска — тоже нет.
            check(items::gustSealLiftAt(
                      reg, ttf->position + glm::vec3(3.f, 0.f, 0.f), -6.f) == 0.f,
                  "и в стороне от диска не срабатывает");

            // ---- Через весь путь игрока ----
            pl.controller.setPosition(ttf->position + glm::vec3(0.f, 0.2f, 0.f));
            pl.controller.state().velocity.y = -4.f;
            pl.update(world, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
            check(pl.controller.state().velocity.y > 5.f,
                  "наступивший улетает вверх");

            // ---- Не лежит вечно ----
            for (int i = 0; i < 200; ++i) items::updateGustSeals(reg, 1.f);
            check(reg.pool<items::GustSeal>().size() == 0,
                  "со временем руна гаснет, и печать исчезает");
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
void testElixirsGrantTimedBuff() {
    group("эликсиры: временная прибавка к атрибуту");

    world::blocks();
    items::items();

    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
    const ecs::Entity e = pl.entity();

    progression::tickProgression(reg, 0.001f);
    auto* prog = reg.get<progression::Progression>(e);
    check(prog != nullptr, "прогрессия есть");
    if (!prog) return;
    const f32 baseHealth = prog->derived.maxHealth;
    check(baseHealth > 0.f, "здоровье до эликсира известно");

    auto* inv = pl.inventory();
    check(inv != nullptr, "инвентарь есть");
    if (!inv) return;
    auto& slot = inv->activeSlot();
    slot.itemId = items::ITEM_ELIXIR_ENDURANCE;
    slot.count  = 2;

    const items::UseResult r = items::useItemFromSlot(
        reg, e, items::INV_HOTBAR_OFFSET + inv->activeHotbar);
    check(r == items::UseResult::Consumed, "эликсир выпит, а не отвергнут");
    check(inv->activeSlot().count == 1, "и списан со стопки");

    auto* buffs = reg.get<progression::AttributeBuffs>(e);
    check(buffs != nullptr, "прибавка записана");
    if (!buffs) return;
    check(buffs->add[3] == 5, "стойкость поднята на пять");
    check(buffs->timeLeft[3] > 59.f, "на минуту");

    progression::tickProgression(reg, 0.001f);
    const f32 buffedHealth = prog->derived.maxHealth;
    check(buffedHealth > baseHealth, "и здоровье выросло вместе с ней");

    // Базовый атрибут при этом НЕ тронут: он сохраняется, и эликсир
    // не должен оседать в сейве прибавкой навсегда.
    auto* attr = reg.get<ecs::Attributes>(e);
    check(attr && attr->endurance == 0, "базовая стойкость не тронута");

    // ---- Минута прошла — всё вернулось ----
    for (int i = 0; i < 61 * 60; ++i) progression::tickProgression(reg, 1.f / 60.f);
    check(!buffs->any(), "действие кончилось");
    check(std::fabs(prog->derived.maxHealth - baseHealth) < 0.01f,
          "и здоровье вернулось к прежнему");

    // ---- Второй эликсир продлевает, а не складывается ----
    items::useItemFromSlot(reg, e, items::INV_HOTBAR_OFFSET + inv->activeHotbar);
    progression::tickProgression(reg, 1.f / 60.f);
    check(buffs->add[3] == 5, "одна прибавка");
    for (int i = 0; i < 30 * 60; ++i) progression::tickProgression(reg, 1.f / 60.f);
    const f32 leftAfter30 = buffs->timeLeft[3];
    slot.itemId = items::ITEM_ELIXIR_ENDURANCE;
    slot.count  = 1;
    items::useItemFromSlot(reg, e, items::INV_HOTBAR_OFFSET + inv->activeHotbar);
    check(buffs->add[3] == 5, "и после второго эликсира она всё та же");
    check(buffs->timeLeft[3] > leftAfter30 + 25.f, "но время продлилось");
}

// ------------------------------------------------------------
void testWisdomNodesActuallyWork() {
    group("древо: узлы Мудрости доходят до игры");

    world::blocks();
    items::items();

    // ---- Alchemist: зелье лечит сильнее ----
    auto healWith = [](u8 rank) -> f32 {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        const ecs::Entity e = pl.entity();

        if (auto* tree = reg.get<progression::SkillTree>(e))
            tree->ranks[(u16)progression::SkillNodeId::Wis_Alchemist] = rank;
        if (auto* prog = reg.get<progression::Progression>(e))
            prog->derivedDirty = true;
        progression::tickProgression(reg, 0.001f);

        auto* h = reg.get<ecs::Health>(e);
        if (!h) return 0.f;
        h->current = 1.f;
        const f32 before = h->current;

        auto* inv = pl.inventory();
        if (!inv) return 0.f;
        auto& slot = inv->activeSlot();
        slot.itemId = items::ITEM_POTION_HEALTH_SMALL;
        slot.count  = 1;
        items::useItemFromSlot(reg, e,
                               items::INV_HOTBAR_OFFSET + inv->activeHotbar);
        return h->current - before;
    };

    const f32 plain = healWith(0);
    const f32 maxed = healWith(2);
    check(plain > 0.f, "зелье лечит и без алхимии");
    // Два ранга по +20% — ровно 1.4 от базового.
    check(std::fabs(maxed - plain * 1.4f) < 0.01f,
          "а с двумя рангами Alchemist — на 40% больше");

    // ---- Craft Master: рецепт берётся на уровень раньше ----
    {
        crafting::Recipe r{};
        r.id = 1;
        r.requiredLevel = 5;
        r.station = crafting::StationType::None;
        r.output.itemId = items::ITEM_STONE;
        r.output.count  = 1;

        items::Inventory inv{};
        crafting::CraftContext ctx{};
        ctx.inventory   = &inv;
        ctx.playerLevel = 4;

        check(crafting::canCraft(ctx, r) == crafting::CraftStatus::LevelTooLow,
              "на четвёртом уровне рецепт пятого недоступен");
        ctx.craftTierBonus = 1;
        check(crafting::canCraft(ctx, r) != crafting::CraftStatus::LevelTooLow,
              "а мастеру крафта — доступен");
    }

    // ---- Resonance Master: запас выше, ступени на месте ----
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        const ecs::Entity e = pl.entity();

        auto* res = reg.get<combat::ResonanceState>(e);
        check(res != nullptr, "резонанс у игрока есть");
        if (!res) return;
        check(std::fabs(res->maxValue - combat::RESONANCE_MAX) < 0.01f,
              "без узла потолок обычный");

        if (auto* tree = reg.get<progression::SkillTree>(e))
            tree->ranks[(u16)progression::SkillNodeId::Wis_ResonanceMaster] = 3;
        if (auto* prog = reg.get<progression::Progression>(e))
            prog->derivedDirty = true;
        progression::tickProgression(reg, 0.001f);

        res = reg.get<combat::ResonanceState>(e);
        check(std::fabs(res->maxValue - combat::RESONANCE_MAX * 1.45f) < 0.01f,
              "с тремя рангами — на 45% выше");

        // Копим до упора: запас набирается СВЕРХ пятой ступени, а сама
        // ступень остаётся на прежней отметке. Иначе «+15% максимума»
        // было бы ослаблением — до пятой пришлось бы бить дольше.
        for (int i = 0; i < 40; ++i) res->onHit(false);
        check(res->value > combat::RESONANCE_MAX + 1.f,
              "накопить можно выше прежнего потолка");
        check(res->value <= res->maxValue + 0.01f, "но не выше своего");
        check(res->stack == combat::RESONANCE_MAX_STACKS,
              "и пятая ступень всё равно достигается");

        // Запас утекает первым — ступень держится дольше обычного.
        f32 held = 0.f;
        for (int i = 0; i < 1000 && res->stack == combat::RESONANCE_MAX_STACKS; ++i) {
            res->update(1.f / 60.f);
            held += 1.f / 60.f;
        }
        const f32 decayDelay = combat::RESONANCE_DECAY_DELAY;
        check(held > decayDelay + 0.5f,
              "и держится дольше, чем просто задержка распада");
    }
}


// ------------------------------------------------------------
// Инвентарь: свойства, а не отдельные случаи.
//
// Здесь живёт самый неприятный класс игровых дефектов — размножение
// и пропажа предметов. Замечают их поздно, а исправить задним числом
// уже нельзя: чужие сейвы уже испорчены. Поэтому проверяем не «вот
// этот случай работает», а инварианты, которые обязаны держаться
// всегда.
// ------------------------------------------------------------
void testInventoryInvariants() {
    group("items::Inventory");

    auto& defs = items::items();

    auto totalCount = [](const items::Inventory& inv) {
        u32 n = 0;
        for (u32 i = 0; i < items::INV_TOTAL_SLOTS; ++i)
            if (!inv.slots[i].empty()) n += inv.slots[i].count;
        return n;
    };

    // Подбираем предмет, который вообще складывается в стопки.
    u16 stackable = 0, maxS = 0;
    for (u16 id = 1; id < 200 && !stackable; ++id) {
        const u16 m = defs.maxStack(id);
        if (m > 1) { stackable = id; maxS = m; }
    }
    check(stackable != 0, "в таблице есть складываемый предмет");
    if (!stackable) return;

    // --- 1. Ничего не теряется и не возникает ---
    bool balanced = true, noOverflow = true;
    {
        items::Inventory inv;
        u32 expected = 0;
        // Кладём порциями разного размера, пока не переполним.
        for (int i = 0; i < 200; ++i) {
            const u16 want = (u16)(1 + (i * 7) % (maxS * 2 + 3));
            items::ItemStack in;
            in.itemId = stackable;
            in.count  = want;
            const auto res = inv.addStack(in);

            if ((u32)res.added + (u32)res.leftover != want) balanced = false;
            expected += res.added;
            if (totalCount(inv) != expected) balanced = false;

            for (u32 k = 0; k < items::INV_TOTAL_SLOTS; ++k) {
                const auto& sl = inv.slots[k];
                if (!sl.empty() && sl.count > defs.maxStack(sl.itemId)) noOverflow = false;
            }
        }
    }
    check(balanced, "добавлено плюс остаток всегда равно тому, что клали");
    check(noOverflow, "ни один стек не перерастает свой предел");

    // --- 2. Полный инвентарь ничего не принимает и не портит ---
    {
        items::Inventory inv;
        for (u32 i = 0; i < items::INV_TOTAL_SLOTS; ++i) {
            inv.slots[i].itemId = stackable;
            inv.slots[i].count  = maxS;
        }
        const u32 before = totalCount(inv);
        items::ItemStack in;
        in.itemId = stackable;
        in.count  = 10;
        const auto res = inv.addStack(in);
        check(res.added == 0 && res.leftover == 10,
              "в полный инвентарь ничего не влезает");
        check(totalCount(inv) == before, "полный инвентарь не изменился");
    }

    // --- 3. Зачарованные предметы не сливаются в один стек ---
    {
        items::Inventory inv;
        items::ItemStack a;
        a.itemId = stackable;
        a.count  = 1;
        a.enchant.id = (combat::EnchantmentId)1;
        a.enchant.level = 1;

        items::ItemStack b = a;
        b.enchant.level = 3;

        inv.addStack(a);
        inv.addStack(b);

        u32 occupied = 0;
        for (u32 i = 0; i < items::INV_TOTAL_SLOTS; ++i)
            if (!inv.slots[i].empty()) ++occupied;
        check(occupied == 2, "два зачарования не сливаются в один стек");
        check(totalCount(inv) == 2, "при этом ничего не потерялось");
    }

    // --- 4. Кладём в конкретный слот ---
    {
        items::Inventory inv;
        items::ItemStack in;
        in.itemId = stackable;
        in.count  = (u16)(maxS + 5);

        const auto res = inv.putStack(0, in);
        check((u32)res.added + (u32)res.leftover == in.count,
              "в слот: добавлено плюс остаток равно тому, что клали");
        check(inv.slots[0].count <= maxS, "слот не перерастает предел");

        const auto bad = inv.putStack(items::INV_TOTAL_SLOTS + 7, in);
        check(bad.added == 0 && bad.leftover == in.count,
              "слот за пределами инвентаря ничего не принимает");
    }

    // --- 5. Взять стек — значит убрать его, а не скопировать ---
    {
        items::Inventory inv;
        items::ItemStack in;
        in.itemId = stackable;
        in.count  = 3;
        inv.putStack(5, in);
        const u32 before = totalCount(inv);
        const items::ItemStack taken = inv.takeStack(5);
        check(taken.count == 3, "взятое равно тому, что лежало");
        check(inv.slots[5].empty(), "слот освободился");
        check(totalCount(inv) + taken.count == before,
              "взятое ушло из инвентаря, а не размножилось");
    }
}

// ------------------------------------------------------------
// Станки, которые строит игрок.
//
// Верстак, кузница и алхимия стояли только в деревнях, и мир, где до
// деревни далеко, застревал на камне: руду без горна не выплавить.
// Теперь станок — ставящийся блок: рецепт, модель в руке и в мире,
// свой набор рецептов рядом.
// ------------------------------------------------------------
void testPlayerBuiltStations() {
    group("станки: игрок ставит свой верстак, горн и алхимический стол");
    world::blocks();
    items::items();
    char m[200];

    struct S { u16 item, block; crafting::StationType type; };
    const S ALL[] = {
        { items::ITEM_WORKBENCH,     world::WORKBENCH,     crafting::StationType::Workbench },
        { items::ITEM_ANVIL,         world::ANVIL,         crafting::StationType::Anvil },
        { items::ITEM_ALCHEMY_TABLE, world::ALCHEMY_TABLE, crafting::StationType::Alchemy },
    };
    for (const S& st : ALL) {
        const items::ItemDef& d = items::items().get(st.item);
        const render::VoxelModel& mdl = items::itemModel(st.item);
        std::set<u32> colors;
        for (u32 c : mdl.cells) if (c & 0xFFu) colors.insert(c);
        glm::vec3 lo, hi;
        const bool box = items::placedModelBox(st.block, world::TORCH_ON_FLOOR, lo, hi);
        std::snprintf(m, sizeof(m), "%s: ставится блоком, модель из %zu вокселей и %zu оттенков, "
                      "в мире рисуется ею", d.name ? d.name : "?", mdl.solidCount(), colors.size());
        check(d.category == items::ItemCategory::Block && d.payload.blockId == st.block &&
              items::items().blockToItem(st.block) == st.item &&
              world::isStationBlock(st.block) && world::blocks().isSolid(st.block) &&
              mdl.solidCount() > 300 && colors.size() >= 6 && box &&
              lo.y == 0.f && hi.x - lo.x > 0.7f && hi.x - lo.x <= 1.f && hi.y <= 1.f &&
              crafting::stationOfBlock(st.block) == st.type, m);
    }

    // Рецепты: верстак — руками из досок; кузница и алхимия — на
    // верстаке, и кузнице слитки не нужны (их плавят в ней же).
    auto recipeOf = [](u16 item) -> const crafting::Recipe* {
        const auto r = crafting::recipes().findByOutput(item);
        return r.empty() ? nullptr : r.front();
    };
    const crafting::Recipe* wb = recipeOf(items::ITEM_WORKBENCH);
    const crafting::Recipe* an = recipeOf(items::ITEM_ANVIL);
    const crafting::Recipe* al = recipeOf(items::ITEM_ALCHEMY_TABLE);
    check(wb && wb->station == crafting::StationType::None, "верстак собирают руками, без станка");
    check(an && an->station == crafting::StationType::Workbench &&
          al && al->station == crafting::StationType::Workbench,
          "кузницу и алхимический стол — на верстаке");
    bool noIngot = an != nullptr;
    if (an) for (const auto& in : an->inputs) noIngot &= in.itemId != items::ITEM_IRON_INGOT &&
                                                     in.itemId != items::ITEM_GOLD_INGOT;
    check(noIngot, "кузнице не нужны слитки: плавят их как раз в ней");

    // В мире: запись модели в чанке, пока стоит блок.
    {
        const i32 X = 3, Y = 50, Z = 4;
        u16 here = world::ANVIL;
        auto voxel = [&](i32 x, i32 y, i32 z) -> u16 {
            if (x == X && y == Y && z == Z) return here;
            return y < Y ? world::STONE : world::AIR;
        };
        std::vector<world::FloraInstance> placed;
        world::collectBlockModels(voxel, placed);
        check(placed.size() == 1 && placed[0].kind == world::FloraKind::Station &&
              world::stationBlockOf(placed[0].variant) == world::ANVIL,
              "поставленная наковальня — запись своей модели в чанке");
        check(!placed.empty() && world::floraStillStands(placed[0], voxel), "пока стоит блок — стоит и модель");
        here = world::AIR;
        check(!placed.empty() && !world::floraStillStands(placed[0], voxel), "сломали — модели нет");
        bool same = true;
        const u8 kinds = world::FLORA_VARIANTS[(u32)world::FloraKind::Station];
        for (u8 v = 0; v < kinds; ++v)
            same &= world::stationVariantOf(world::stationBlockOf(v)) == v &&
                    render::buildFloraModel(world::FloraKind::Station, v, 0).cells ==
                    items::placedBlockModel(world::stationBlockOf(v), -1).cells;
        for (u8 v = 0; v < 4; ++v)
            same &= items::placedBlockModel(world::stationBlockOf(v), -1).cells ==
                    items::itemModel(items::placedModelItem(world::stationBlockOf(v))).cells;
        check(kinds == 4 + world::PROP_COUNT && same,
              "в мире — та же модель, что на значке: три станка и алтарь; вещи — своя");
        check(world::floraClass(world::FloraKind::Station) == world::FloraClass::Tree &&
              render::floraSway(world::FloraKind::Station) == 0.f,
              "станок виден до тумана и не качается на ветру");
    }

    // Рядом с поставленным станком открываются его рецепты.
    jobs::gJobs.start(2);
    {
        world::ChunkManager wd(0x57A7104ull, 1);
        i32 F = 0;
        const bool ok = flatArena(wd, F);
        check(ok, "площадка построена");
        if (ok) {
            const glm::vec3 at{ 2.5f, (f32)F, 2.5f };
            check(crafting::detectNearbyStation(wd, at, 3.f) == crafting::StationType::None,
                  "на пустой площадке станка нет");
            wd.setVoxel(5, F, 2, world::WORKBENCH);
            check(crafting::detectNearbyStation(wd, at, 3.f) == crafting::StationType::Workbench,
                  "свой верстак в трёх шагах — рецепты верстака");
            wd.setVoxel(3, F, 3, world::ALCHEMY_TABLE);
            check(crafting::detectNearbyStation(wd, at, 3.f) == crafting::StationType::Alchemy,
                  "из двух станков — ближний");
            // Экран открыт у того станка, на который смотрели: сверяют
            // именно его, хоть другой и ближе (player/screen_action.cpp).
            check(crafting::detectNearbyStation(wd, at, 3.f, crafting::StationType::Workbench) ==
                      crafting::StationType::Workbench &&
                  crafting::detectNearbyStation(wd, at, 3.f, crafting::StationType::Anvil) ==
                      crafting::StationType::None,
                  "заявленный станок находится и за ближним другим; которого нет — нет");
            const std::string sa = readSource("app/src/main/cpp/src/player/screen_action.cpp");
            check(sa.find("detectNearbyStation(s.world, at, reach, claimed, where) == claimed") != std::string::npos,
                  "ремесло у станка сверяет заявленный станок, а не ближайший");
            check(crafting::detectNearbyStation(wd, at + glm::vec3(12.f, 0.f, 0.f), 3.f) ==
                  crafting::StationType::None, "отошёл — станка нет");

            // Алтарь зачарования — тем же обходом блоков.
            check(!world::altarNearby(wd, at, 3.f), "алтаря на площадке нет");
            wd.setVoxel(1, F, 5, world::ENCHANT_ALTAR);
            check(world::altarNearby(wd, at, 3.f) &&
                  crafting::detectNearbyStation(wd, at, 3.f) == crafting::StationType::Alchemy,
                  "алтарь рядом находится и станком не считается");
            check(!world::altarNearby(wd, at + glm::vec3(12.f, 0.f, 0.f), 3.f),
                  "отошёл — алтаря нет");
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Взаимодействие — взглядом (решение автора 13 октября 2026).
//
// Говорить с жителем, открыть станок или алтарь — только с тем, что
// под прицелом и в досягаемости: поиска по радиусу вокруг игрока
// больше нет. Житель за спиной или за стеной — не собеседник, хотя
// стоит в трёх шагах.
// ------------------------------------------------------------
void testInteractByGaze() {
    group("взаимодействие: только под прицелом, стена закрывает, досягаемость 4 м");
    world::blocks();
    items::items();
    using P = player::Player;
    using With = P::InteractWith;
    char m[200];

    // ---- Правило: что из цели взгляда берёт взаимодействие ----
    {
        ecs::Registry r;
        P::LookTarget t;
        check(P::interactWith(t) == With::None, "под прицелом ничего — взаимодействовать не с чем");
        t.entity = r.create();
        t.entityDist = 3.f;
        check(P::interactWith(t) == With::Being, "существо в трёх шагах — с ним");
        t.block.hit = true;
        t.block.distance = 2.f;
        check(P::interactWith(t) == With::Block, "блок ближе существа — с блоком: оно за ним");
        t.block.distance = 3.5f;
        check(P::interactWith(t) == With::Being, "существо перед блоком — с существом");
        t.entityDist = 4.5f;
        t.block.distance = 5.f;
        check(P::interactWith(t) == With::None, "и то и другое дальше 4 м — ни с чем");
    }

    jobs::gJobs.start(2);
    {
        world::ChunkManager wd(0x6A2E1ull, 1);
        i32 F = 0;
        const bool ok = flatArena(wd, F);
        check(ok, "площадка построена");
        if (ok) {
            ecs::Registry reg;
            P pl;
            pl.init(reg, glm::vec3(4.5f, (f32)F, 4.5f));
            pl.cameraMode = player::CameraMode::FirstPerson;
            // Рыскание 0 — взгляд вдоль +Z; тангаж меньше нуля — вниз.
            auto look = [&](f32 yaw, f32 pitch) {
                for (int i = 0; i < 3; ++i)
                    pl.update(wd, player::PlayerInput{}, 1.f / 60.f, yaw, pitch);
                return pl.lookTarget();
            };
            auto talking = [&]() {
                const npc::ActiveDialogue* d = pl.activeDialogue();
                return d && d->active;
            };

            const ecs::Entity v = npc::spawnNpc(wd, reg, npc::NPC_VILLAGER,
                                                glm::vec3(4.5f, (f32)F, 7.5f), 0);
            check(v.valid(), "житель стоит в трёх шагах впереди");
            if (v.valid()) {
                P::LookTarget t = look(0.f, 0.f);
                std::snprintf(m, sizeof(m), "житель под прицелом в %.2f м", (double)t.entityDist);
                check(t.entity == v && t.entityDist <= P::INTERACT_REACH, m);
                pl.tryInteract(reg, wd);
                check(talking(), "кнопка взаимодействия — разговор с ним");
                npc::endDialogue(reg, (u32)pl.entity());

                t = look(1.5708f, 0.f);
                pl.tryInteract(reg, wd);
                check(!t.entity.valid() && !talking(),
                      "отвернулся — житель в трёх шагах, но не под прицелом: разговора нет");

                for (i32 y = F; y < F + 3; ++y) wd.setVoxel(4, y, 6, world::STONE);
                t = look(0.f, 0.f);
                pl.tryInteract(reg, wd);
                check(!t.entity.valid() && !talking(),
                      "стена между — жителя не видно и не заговорить");
                for (i32 y = F; y < F + 3; ++y) wd.setVoxel(4, y, 6, world::AIR);

                if (auto* tf = reg.get<ecs::Transform>(v)) tf->position.z = 10.5f;
                t = look(0.f, 0.f);
                pl.tryInteract(reg, wd);
                std::snprintf(m, sizeof(m), "в шести шагах — под прицелом (%.2f м), но дальше "
                              "досягаемости: разговора нет", (double)t.entityDist);
                check(t.entity == v && t.entityDist > P::INTERACT_REACH && !talking(), m);
                // Уходит в сторону — дальше станок и алтарь.
                if (auto* tf = reg.get<ecs::Transform>(v)) tf->position.x = 20.5f;
            }

            // Станок и алтарь у пола: взгляд вниз упирается в них.
            wd.setVoxel(4, F, 6, world::WORKBENCH);
            look(0.f, -0.5f);
            pl.tryInteract(reg, wd);
            P::PendingUse use = pl.takeUse();
            check(use.kind == P::UseKind::Craft &&
                  use.station == (u8)crafting::StationType::Workbench,
                  "верстак под прицелом — ремесло у него");
            check(pl.takeUse().kind == P::UseKind::None, "отметка забрана — второй раз её нет");
            wd.setVoxel(4, F, 6, world::ENCHANT_ALTAR);
            look(0.f, -0.5f);
            pl.tryInteract(reg, wd);
            check(pl.takeUse().kind == P::UseKind::Altar, "алтарь под прицелом — зачарование");
            look(1.5708f, -0.5f);
            pl.tryInteract(reg, wd);
            check(pl.takeUse().kind == P::UseKind::None, "отвернулся от алтаря — не открыть");
            wd.setVoxel(4, F, 6, world::AIR);
            wd.setVoxel(4, F, 9, world::WORKBENCH);
            const P::LookTarget far = look(0.f, -0.25f);
            pl.tryInteract(reg, wd);
            std::snprintf(m, sizeof(m), "верстак в %.2f м — виден, но дальше досягаемости",
                          (double)far.block.distance);
            check(far.block.hit && far.block.distance > P::INTERACT_REACH &&
                  pl.takeUse().kind == P::UseKind::None, m);
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Броня и украшения.
//
// У сумки шесть ячеек экипировки (с 3.2.11 — семь, с поясом), а надеть в них было нечего:
// прочность и починка касались одного оружия. Теперь есть кожа,
// железо, кольцо и амулет: их делают, надевают, они защищают,
// тупятся от ударов и чинятся.
// ------------------------------------------------------------
void testArmorAndAccessories() {
    group("экипировка: броня и украшения надеваются, защищают и тупятся");
    world::blocks();
    items::items();
    char m[200];
    using namespace items;

    struct A { u16 id; EquipSlot slot; bool wears; };
    const A ALL[] = {
        { ITEM_LEATHER_CAP,     EquipSlot::Head,   true },
        { ITEM_LEATHER_TUNIC,   EquipSlot::Chest,  true },
        { ITEM_LEATHER_PANTS,   EquipSlot::Legs,   true },
        { ITEM_LEATHER_BOOTS,   EquipSlot::Feet,   true },
        { ITEM_IRON_HELMET,     EquipSlot::Head,   true },
        { ITEM_IRON_CHESTPLATE, EquipSlot::Chest,  true },
        { ITEM_IRON_GREAVES,    EquipSlot::Legs,   true },
        { ITEM_IRON_BOOTS,      EquipSlot::Feet,   true },
        { ITEM_GOLD_RING,       EquipSlot::Ring,   false },
        { ITEM_BONE_AMULET,     EquipSlot::Amulet, false },
    };

    // ---- 1. Предметы: место, прибавка, модель, рецепт, починка ----
    // Русское имя — при русском языке, который проверка включает сама.
    const RussianForTest ru;
    u32 bad = 0;
    const char* firstBad = nullptr;
    EquipBonus leatherSet, ironSet;
    for (const A& a : ALL) {
        const ItemDef& d = items::items().get(a.id);
        const EquipBonus& e = d.equip;
        const bool gives = e.physical > 0.f || e.magic > 0.f || e.crit > 0.f ||
                           e.dodge > 0.f || e.maxHealth > 0.f || e.manaRegen > 0.f;
        const bool ok = d.name && d.category == ItemCategory::Armor && d.equipSlot == a.slot &&
                        d.maxStack == 1 && gives && hasOwnModel(a.id) &&
                        items::items().wears(a.id) == a.wears &&
                        !crafting::recipes().findByOutput(a.id).empty() &&
                        (crafting::repairRuleFor(a.id).material != ITEM_NONE) == a.wears &&
                        std::strcmp(config::tr(d.name), d.name) != 0;
        if (!ok) { ++bad; if (!firstBad) firstBad = d.name ? d.name : "?"; }
        if (a.id >= ITEM_LEATHER_CAP && a.id <= ITEM_LEATHER_BOOTS) leatherSet += e;
        if (a.id >= ITEM_IRON_HELMET && a.id <= ITEM_IRON_BOOTS)    ironSet += e;
    }
    std::snprintf(m, sizeof(m), "десять вещей: своё место, прибавка, модель, рецепт, починка, "
                  "русское имя%s%s", firstBad ? " — нет у " : "", firstBad ? firstBad : "");
    check(bad == 0, m);
    std::snprintf(m, sizeof(m), "железо крепче кожи: %.0f%% против %.0f%%",
                  (double)(ironSet.physical * 100.f), (double)(leatherSet.physical * 100.f));
    check(ironSet.physical > leatherSet.physical * 1.5f && ironSet.physical < 0.5f, m);
    {
        const auto* r = crafting::recipes().findByOutput(ITEM_LEATHER_TUNIC).front();
        const auto* i = crafting::recipes().findByOutput(ITEM_IRON_CHESTPLATE).front();
        check(r->station == crafting::StationType::Workbench &&
              i->station == crafting::StationType::Anvil,
              "кожу шьют на верстаке, железо куют у наковальни");
    }

    // ---- 2. Ячейки экипировки берут только своё ----
    const u32 HEAD = equipSlotIndex(EquipSlot::Head);
    const u32 CHEST = equipSlotIndex(EquipSlot::Chest);
    const u32 RING = equipSlotIndex(EquipSlot::Ring);
    check(HEAD == INV_ARMOR_OFFSET + ARMOR_HEAD && RING == INV_ACC_OFFSET + ACC_RING &&
          equipSlotIndex(EquipSlot::None) == INV_TOTAL_SLOTS,
          "места на теле — ячейки экипировки в сумке");
    check(slotAccepts(HEAD, ITEM_IRON_HELMET) && !slotAccepts(CHEST, ITEM_IRON_HELMET) &&
          !slotAccepts(HEAD, ITEM_IRON_SWORD) && !slotAccepts(RING, ITEM_BONE_AMULET) &&
          slotAccepts(HEAD, ITEM_NONE) && slotAccepts(0, ITEM_IRON_HELMET) &&
          slotAccepts(INV_HOTBAR_OFFSET, ITEM_STONE),
          "шлем — только на голову, меч — никуда, в сумку — что угодно");
    {
        Inventory inv;
        inv.addItem(ITEM_IRON_SWORD, 1);
        const i32 at = inv.findItem(ITEM_IRON_SWORD);
        check(at >= 0 && !inv.swapSlots((u32)at, HEAD) && inv.at(HEAD).empty() &&
              inv.at((u32)at).itemId == ITEM_IRON_SWORD,
              "меч в ячейку шлема не переложить — и он остался где был");
        ItemStack st; st.itemId = ITEM_STONE; st.count = 5;
        check(inv.putStack(CHEST, st).leftover == 5 && inv.at(CHEST).empty(),
              "и камень туда не положить");
        inv.clearAll();
        inv.addItem(ITEM_IRON_HELMET, 1);
        const i32 h = inv.findItem(ITEM_IRON_HELMET);
        check(h >= 0 && inv.swapSlots((u32)h, HEAD) && inv.at(HEAD).itemId == ITEM_IRON_HELMET,
              "шлем переносится на голову пальцем");
        // Обмен проверяет обе стороны: меч не встанет на голову и
        // обменом «шлем — в пояс».
        inv.addItem(ITEM_IRON_SWORD, 1);
        const i32 sw = inv.findItem(ITEM_IRON_SWORD);
        check(sw >= 0 && !inv.swapSlots(HEAD, (u32)sw) && inv.at(HEAD).itemId == ITEM_IRON_HELMET,
              "обмен шлема на меч не проходит: меч оказался бы на голове");

        // Подбор в ячейки экипировки не кладёт — и места там не
        // обещает.
        Inventory full;
        for (u32 i = 0; i < INV_ARMOR_OFFSET; ++i) { full.at(i).itemId = ITEM_IRON_SWORD; full.at(i).count = 1; }
        check(!full.hasSpaceFor(ITEM_LEATHER_CAP, 1),
              "сумка и пояс полны — места нет, пустые ячейки брони не в счёт");
    }

    // ---- 3. Надеть, сменить, снять ----
    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 80.f, 0.f));
    const ecs::Entity pe = pl.entity();
    Inventory* inv = reg.get<Inventory>(pe);
    check(inv != nullptr, "у игрока есть сумка");
    if (!inv) return;
    inv->clearAll();
    inv->addItem(ITEM_LEATHER_TUNIC, 1);
    inv->addItem(ITEM_IRON_CHESTPLATE, 1);
    const i32 tunic = inv->findItem(ITEM_LEATHER_TUNIC);
    check(useItemFromSlot(reg, pe, (u32)tunic) == UseResult::Equipped &&
          inv->at(CHEST).itemId == ITEM_LEATHER_TUNIC && inv->at((u32)tunic).empty(),
          "«надеть» кладёт куртку на тело, её ячейка пустеет");
    const i32 plate = inv->findItem(ITEM_IRON_CHESTPLATE);
    check(plate >= 0 && plate != (i32)CHEST &&
          useItemFromSlot(reg, pe, (u32)plate) == UseResult::Equipped &&
          inv->at(CHEST).itemId == ITEM_IRON_CHESTPLATE &&
          inv->at((u32)plate).itemId == ITEM_LEATHER_TUNIC,
          "кираса сменяет куртку, куртка ложится на её место");
    check(useItemFromSlot(reg, pe, CHEST) == UseResult::Unequipped &&
          inv->at(CHEST).empty() && inv->countOf(ITEM_IRON_CHESTPLATE) == 1,
          "из ячейки экипировки «снять» — в сумку");

    // Снять некуда — остаётся надетым.
    {
        Inventory keep = *inv;
        inv->clearAll();
        inv->at(HEAD).itemId = ITEM_IRON_HELMET; inv->at(HEAD).count = 1;
        for (u32 i = 0; i < INV_ARMOR_OFFSET; ++i) { inv->at(i).itemId = ITEM_STONE; inv->at(i).count = 64; }
        check(useItemFromSlot(reg, pe, HEAD) == UseResult::NoRoom &&
              inv->at(HEAD).itemId == ITEM_IRON_HELMET,
              "сумка полна — шлем не снимается и не теряется");
        *inv = keep;
    }

    // Сломанное не надевают.
    {
        const i32 t = inv->findItem(ITEM_LEATHER_TUNIC);
        inv->at((u32)t).wear = items::items().get(ITEM_LEATHER_TUNIC).maxDurability;
        check(inv->at((u32)t).broken() &&
              useItemFromSlot(reg, pe, (u32)t) == UseResult::Broken && inv->at(CHEST).empty(),
              "сломанную куртку не надеть — сначала починить");
        inv->at((u32)t).wear = 0;
    }

    // ---- 4. Надетое прибавляется к производным ----
    progression::tickProgression(reg, 0.01f);
    const progression::DerivedStats bare = progression::derivedOf(reg, pe);
    useItemFromSlot(reg, pe, (u32)inv->findItem(ITEM_IRON_CHESTPLATE));
    inv->addItem(ITEM_GOLD_RING, 1);
    useItemFromSlot(reg, pe, (u32)inv->findItem(ITEM_GOLD_RING));
    progression::tickProgression(reg, 0.01f);
    const progression::DerivedStats worn = progression::derivedOf(reg, pe);
    const EquipBonus& cp = items::items().get(ITEM_IRON_CHESTPLATE).equip;
    const EquipBonus& rg = items::items().get(ITEM_GOLD_RING).equip;
    std::snprintf(m, sizeof(m), "кираса и кольцо: защита %.2f → %.2f, крит %.2f → %.2f, "
                  "здоровье %.0f → %.0f",
                  (double)bare.damageResistPhysical, (double)worn.damageResistPhysical,
                  (double)bare.critChanceBonus, (double)worn.critChanceBonus,
                  (double)bare.maxHealth, (double)worn.maxHealth);
    check(std::abs(worn.damageResistPhysical - bare.damageResistPhysical - cp.physical) < 1e-4f &&
          std::abs(worn.critChanceBonus - bare.critChanceBonus - rg.crit) < 1e-4f &&
          std::abs(worn.maxHealth - bare.maxHealth - rg.maxHealth) < 1e-3f, m);
    {
        progression::DerivedStats d{};
        EquipBonus lots; lots.physical = 5.f; lots.dodge = 5.f;
        progression::applyEquipment(d, lots);
        check(d.damageResistPhysical <= 0.70f + 1e-6f && d.dodgeChance <= 0.60f + 1e-6f,
              "потолок защиты и уворота тот же, что у Древа");
    }

    // ---- 5. Защита снимает урон, удар тупит броню ----
    const ecs::Entity wolf = reg.create();
    reg.add(wolf, ecs::Transform{ glm::vec3(0.f, 80.f, -3.f) });
    reg.add(wolf, ecs::Health{ 20.f, 20.f, 0.f, 0.f });
    reg.add(wolf, mobs::MobTag{ 1 });
    auto* hp = reg.get<ecs::Health>(pe);
    auto hitFor = [&](u32 source) {
        hp->current = hp->max;
        hp->invulnTime = 0.f;
        // Уворот — бросок кости (3 % и у новичка); проверке нужен
        // удар, который дошёл.
        if (auto* pr = reg.get<progression::Progression>(pe)) pr->derived.dodgeChance = 0.f;
        combat::DamageInstance hit{};
        hit.amount = 40.f;
        hit.sourceEntity = source;
        hit.targetEntity = (u32)pe;
        combat::applyDamage(reg, pe, hit);
        return hp->max - hp->current;
    };
    const u16 wear0 = inv->at(CHEST).wear;
    const f32 armored = hitFor((u32)wolf);
    check(inv->at(CHEST).wear == wear0 + 1 && inv->at(RING).wear == 0,
          "укус волка тупит кирасу на единицу, кольцо — не тупится");
    hitFor(0);
    check(inv->at(CHEST).wear == wear0 + 1, "тик яда или горения броню не тупит");

    // Слово о поломке говорит игрок: кирасе остался один удар.
    pl.watchArmor();
    pl.brokenItem = pl.wornItem = ITEM_NONE;
    inv->at(CHEST).wear = items::items().get(ITEM_IRON_CHESTPLATE).maxDurability - 1;
    pl.watchArmor();
    hitFor((u32)wolf);
    pl.watchArmor();
    check(inv->at(CHEST).broken() && pl.brokenItem == ITEM_IRON_CHESTPLATE,
          "последний удар ломает кирасу — и игроку об этом скажут");
    progression::tickProgression(reg, 0.01f);
    const f32 brokenHit = hitFor((u32)wolf);
    std::snprintf(m, sizeof(m), "в кирасе удар снял %.1f, в сломанной — %.1f",
                  (double)armored, (double)brokenHit);
    check(armored < brokenHit - 1.f &&
          std::abs(progression::derivedOf(reg, pe).damageResistPhysical -
                   bare.damageResistPhysical) < 1e-4f, m);

    // Починка: у наковальни железом.
    {
        crafting::CraftContext ctx;
        ctx.inventory = inv;
        ctx.nearbyStation = crafting::StationType::Anvil;
        inv->addItem(ITEM_IRON_INGOT, 5);
        check(crafting::repair(ctx, (i32)CHEST) == crafting::CraftStatus::Ok &&
              inv->at(CHEST).wear == 0 && !inv->at(CHEST).broken(),
              "сломанную кирасу чинят у наковальни, не снимая");
    }
}

// ------------------------------------------------------------
// Атрибуты: с нуля, черновиком и назад — только через подземелье
// ------------------------------------------------------------
void testAttributesStartFromZero() {
    group("атрибуты: персонаж начинает с нуля и не слабее прежнего");

    world::blocks();
    items::items();
    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 64.f, 0.f));

    const auto* a = pl.attributes();
    const auto* prog = pl.progression();
    check(a && a->strength == 0 && a->agility == 0 &&
          a->intelligence == 0 && a->endurance == 0,
          "во всех четырёх строках ноль");
    check(prog && prog->availableAttrPoints == 0, "и свободных очков нет");
    if (!a || !prog) return;

    // Основа формул — прежний стартовый персонаж с 10/10/10/10:
    // убрав бесплатные очки, игра не стала труднее.
    const progression::SkillTree tree{};
    const auto d0 = progression::computeDerived(ecs::Attributes{}, tree, 1);
    check(std::fabs(d0.maxHealth - 150.f) < 1e-3f &&
          std::fabs(d0.maxMana - 120.f) < 1e-3f &&
          std::fabs(d0.maxStamina - 130.f) < 1e-3f,
          "здоровье, мана и выносливость — 150/120/130, как у прежнего старта");
    check(std::fabs(d0.meleeDamageMult - 1.2f) < 1e-4f &&
          std::fabs(d0.attackSpeedMult - 1.12f) < 1e-4f &&
          std::fabs(d0.damageResistPhysical - 0.06f) < 1e-4f,
          "урон, скорость удара и защита — тоже");

    progression::tickProgression(reg, 1.f / 60.f);
    const auto* h = reg.get<ecs::Health>(pl.entity());
    check(h && std::fabs(h->max - 150.f) < 1e-3f, "и до полосы здоровья это доходит");

    // Очко стоит столько же, сколько стоило: +5 здоровья за стойкость.
    ecs::Attributes one{};
    one.endurance = 1;
    const auto d1 = progression::computeDerived(one, tree, 1);
    check(std::fabs(d1.maxHealth - d0.maxHealth - 5.f) < 1e-3f,
          "очко стойкости — пять здоровья");

    // Второй уровень — два очка, и уровень от них не меняется.
    auto* p = pl.progression();
    u32 ups = 0;
    p->addXP(progression::xpTotalForLevel(2), ups);
    check(p->level == 2 && p->availableAttrPoints == 2,
          "второй уровень даёт два очка");
}

void testAttributeDraftCannotBeUndone() {
    group("атрибуты: «−» снимает только черновик, уровень не трогается");

    world::blocks();
    items::items();
    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};
    config::settings().language = config::Language::Russian;
    config::L().setLanguage(config::Language::Russian);

    constexpr i32 W = 1600, H = 900, DPI = 400;
    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
    world::ChunkManager wd(0xA77Bull, 1);
    auto* prog = pl.progression();
    auto* attr = pl.attributes();
    if (!prog || !attr) { config::settings() = savedCfg; return; }
    u32 ups = 0;
    prog->addXP(progression::xpTotalForLevel(3), ups);   // четыре очка
    const u32 level = prog->level;

    ui::UiSystem sys;
    sys.setDensityDpi(DPI);
    sys.setScreenSize(W, H);
    sys.screen = ui::Screen::PauseMenu;
    sys.openScreen(ui::Screen::Attributes);

    std::vector<std::string> sink;
    auto frame = [&]() {
        sys.setTextSink(&sink);
        sink.clear();
        sys.tickUi(1.f / 60.f);
        sys.buildFrame(pl, wd, 60.f);
        sys.setTextSink(nullptr);
    };
    auto tap = [&](ui::Rect r) {
        const f32 cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
        frame();
        sys.routeTouch(1, cx, cy, 0);
        frame();
        scrubStackBelow();
        sys.routeTouch(1, cx, cy, 1);
        frame();
    };
    const auto& L = sys.layout();

    // ---- Прибавить дважды: в черновик, не в персонажа ----
    tap(L.attrButton(0, true));
    tap(L.attrButton(0, true));
    check(attr->strength == 0 && prog->availableAttrPoints == 4,
          "«+» кладёт в черновик: сила и очки персонажа прежние");
    check(onScreen(sink, "ОЧКИ 2"), "а на экране осталось два свободных");

    // ---- Убавить: из черновика, и уровень на месте ----
    tap(L.attrButton(0, false));
    check(sys.attrDraft[0] == 1, "«−» снимает очко из черновика");
    check(onScreen(sink, "ОЧКИ 3"), "свободных снова три");
    check(prog->level == level, "уровень от этого не меняется");
    // Прежний заголовок писал свободные очки подписью уровня: «УР 3».
    bool levelLabel = false;
    for (const std::string& t : sink) levelLabel |= t.rfind("УР ", 0) == 0;
    check(!levelLabel, "и нигде на экране очки не подписаны уровнем");

    // ---- Применить ----
    tap(sys.attrApplyButton());
    check(attr->strength == 1 && prog->availableAttrPoints == 3,
          "«Применить» вкладывает черновик");

    // ---- Вложенное назад не вынимается ----
    tap(L.attrButton(0, false));
    tap(L.attrButton(0, false));
    check(attr->strength == 1 && prog->availableAttrPoints == 3 &&
          prog->level == level,
          "«−» по вложенному очку не делает ничего");

    // ---- Закрыть, не применив, — черновик забыт ----
    tap(L.attrButton(3, true));
    tap(L.closeButton());
    check(attr->endurance == 0 && prog->availableAttrPoints == 3,
          "закрыли без «Применить» — ничего не вложено");
    sys.openScreen(ui::Screen::Attributes);
    check(sys.attrDraft[3] == 0, "и черновик не дожидается следующего захода");

    // То же — через системную «Назад»: она закрывает экран, не зная о
    // черновике, и забыть его обязан сам повторный заход.
    tap(L.attrButton(1, true));
    sys.onBackPressed();
    check(attr->agility == 0 && prog->availableAttrPoints == 3,
          "«Назад» без «Применить» — тоже ничего не вложено");
    sys.openScreen(ui::Screen::Attributes);
    check(sys.attrDraft[1] == 0, "и после «Назад» черновик не возвращается");

    config::settings() = savedCfg;
    config::L().setLanguage(savedCfg.language);
}

void testOblivionElixirIsEarned() {
    group("атрибуты: забыть вложенное — только эликсиром из подземелья");

    world::blocks();
    items::items();
    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
    auto* prog = pl.progression();
    auto* attr = pl.attributes();
    auto* inv = pl.inventory();
    if (!prog || !attr || !inv) return;

    // ---- Путь: сердце падает только с хозяев подземелий ----
    bool heartFromBosses = true, heartElsewhere = false;
    for (u16 m = 1; m < mobs::MOB_COUNT; ++m) {
        bool has = false;
        f32 chance = 0.f;
        for (const auto& e : items::loot().get(m).entries)
            if (e.itemId == items::ITEM_DEEP_HEART) { has = true; chance = e.chance; }
        if (mobs::mobRegistry().get(m).isBoss) heartFromBosses &= has && chance >= 1.f;
        else heartElsewhere |= has;
    }
    check(heartFromBosses, "сердце глубин падает с каждого хозяина подземелья, всегда");
    check(!heartElsewhere, "и больше ни с кого");
    // С пустыми руками не уходит никто: прежде ведьма, кабан и
    // разбойник не роняли ничего (аудит связности).
    {
        std::string empty;
        for (u16 mm = 1; mm < mobs::MOB_COUNT; ++mm)
            if (items::loot().get(mm).entries.empty()) {
                empty += empty.empty() ? "" : ", ";
                empty += std::to_string(mm);
            }
        check(empty.empty(), empty.empty() ? "у каждого вида тварей есть добыча"
                                           : ("без добычи виды: " + empty).c_str());
    }

    const auto recipes = crafting::recipes().findByOutput(items::ITEM_ELIXIR_OBLIVION);
    bool alchemy = false, needsHeart = false;
    for (const auto* r : recipes) {
        alchemy |= r->station == crafting::StationType::Alchemy;
        for (const auto& in : r->inputs) needsHeart |= in.itemId == items::ITEM_DEEP_HEART;
    }
    check(recipes.size() == 1 && alchemy && needsHeart,
          "эликсир варится на столе алхимика и только из сердца");

    // Добыча босса не истлевает: босс один и не вернётся.
    {
        jobs::gJobs.start(2);
        world::ChunkManager wd(0xB055ull, 1);
        i32 F = 0;
        const bool ok = flatArena(wd, F);
        const ecs::Entity boss = ok
            ? mobs::spawnMob(wd, reg, mobs::MOB_BOSS_WARDEN,
                             glm::vec3(4.5f, (f32)F, 4.5f))
            : ecs::Entity{};
        if (auto* ag = reg.get<ecs::AIAgent>(boss)) ag->state = ecs::AIAgent::Dead;
        mobs::updateMobs(wd, reg, sim::one({ pl.entity(), glm::vec3(0.f, (f32)F, 0.f) }), 1.f / 60.f);
        bool heartWaits = false;
        auto& pool = reg.pool<items::ItemPickup>();
        for (usize i = 0; i < pool.size(); ++i) {
            const auto* ip = pool.get(pool.entityAt((u32)i));
            if (ip && ip->stack.itemId == items::ITEM_DEEP_HEART) heartWaits = ip->waits;
        }
        check(ok && boss.valid() && heartWaits, "сердце с босса лежит и ждёт, не истлевая");
        jobs::gJobs.stop();
    }

    // ---- Вложили пять очков ----
    u32 ups = 0;
    prog->addXP(progression::xpTotalForLevel(4), ups);   // шесть очков
    attr->strength = 3; attr->endurance = 2;
    prog->availableAttrPoints -= 5;
    prog->derivedDirty = true;
    progression::tickProgression(reg, 1.f / 60.f);
    const f32 hpInvested = prog->derived.maxHealth;

    auto& slot = inv->activeSlot();
    slot.itemId = items::ITEM_ELIXIR_OBLIVION;
    slot.count  = 1;
    const u32 at = items::INV_HOTBAR_OFFSET + inv->activeHotbar;

    const auto r = items::useItemFromSlot(reg, pl.entity(), at);
    check(r == items::UseResult::Consumed, "эликсир выпит");
    check(attr->strength == 0 && attr->endurance == 0,
          "вложенное забыто");
    check(prog->availableAttrPoints == progression::totalAttributePointsFromLevel(prog->level),
          "и каждое очко уровня снова свободно");
    progression::tickProgression(reg, 1.f / 60.f);
    check(prog->derived.maxHealth < hpInvested, "здоровье от стойкости ушло вместе с ней");

    // Забывать нечего — эликсир не тратится: он стоил подземелья.
    slot.itemId = items::ITEM_ELIXIR_OBLIVION;
    slot.count  = 1;
    const auto r2 = items::useItemFromSlot(reg, pl.entity(), at);
    check(r2 == items::UseResult::NoEffect && slot.count == 1,
          "без вложенного эликсир не пьётся и остаётся в сумке");

    // Торговцы сердца не держат: иначе дорога через подземелье
    // заменялась бы кошельком. Прилавки и товар — в профессиях.
    bool sold = false;
    for (u32 p = 0; p < (u32)settlement::Profession::Count; ++p) {
        trade::TradeInventory ti;
        trade::setupCounter(ti, (settlement::Profession)p, 0);
        for (const auto& e : ti.entries)
            sold |= e.itemId == items::ITEM_DEEP_HEART ||
                    e.itemId == items::ITEM_ELIXIR_OBLIVION;
    }
    check(!sold, "ни сердце, ни эликсир в лавке не купить");
}

// ------------------------------------------------------------
// Игра начинается с нуля: пустая сумка, пустой кошелёк, кулак.
//
// Стартовый набор — тридцать два камня, шестнадцать полен, восемь
// слитков, факелы, хлеб, зелья и меч в руке — делал первые часы игры
// ненужными: железо было в руке раньше, чем игрок узнавал, где его
// берут. Кулак при этом должен бить по-настоящему: без меча первый
// волк не может быть приговором.
// ------------------------------------------------------------
void testStartFromNothing() {
    group("старт: с пустыми руками, но не беззащитным");

    items::items();
    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 64.f, 0.f));

    const auto* inv = pl.inventory();
    check(inv && inv->isEmpty(), "сумка пуста");
    const auto* wal = pl.wallet();
    check(wal && wal->gold == 0, "кошелёк пуст");
    const auto* eq = reg.get<combat::EquippedWeapon>(pl.entity());
    check(eq && eq->weaponId == combat::WEAPON_NONE, "в руке ничего нет");

    const combat::WeaponDef& fist = combat::weapons().get(combat::WEAPON_NONE);
    check(fist.style == combat::AttackStyle::Melee && fist.baseDamage > 0.f &&
          fist.reach > 1.f, "кулак бьёт по-настоящему");
    check(fist.baseDamage < combat::weapons().get(combat::WEAPON_IRON_SWORD).baseDamage / 2.f,
          "но слабее меча больше чем вдвое");

    // Кулак — оружие для боевого цикла: замах начинается.
    combat::CombatInput in;
    in.attackPressed = true;
    combat::CombatAction act;
    world::ChunkManager wd(0x51A87ULL, 1);
    combat::updateCombat(wd, reg, nullptr, pl.entity(), glm::vec3(0.f, 65.f, 0.f),
                         glm::vec3(0.f, 0.f, -1.f), in, 1.f / 60.f, act);
    const auto* ws = reg.get<combat::WeaponState>(pl.entity());
    check(ws && ws->phase == combat::WeaponState::Windup, "удар кулаком начинается");

    // В исходнике больше нет стартового набора.
    const std::string mainSrc = readSource("app/src/main/cpp/src/main.cpp");
    check(mainSrc.find("ITEM_IRON_INGOT; s.count") == std::string::npos &&
          mainSrc.find("ITEM_STONE; s.count") == std::string::npos,
          "стартовых стопок в main.cpp нет");
}

// ------------------------------------------------------------
// Добыча: чем и сколько.
// ------------------------------------------------------------
void testHarvestRules() {
    group("добыча: кулаком — рыхлое, камень — киркой, руда — не всякой");

    world::blocks();
    items::items();
    using items::harvestSeconds;
    char m[200];

    check(harvestSeconds(world::STONE, items::ITEM_NONE) < 0.f, "камень кулаком не взять");
    check(harvestSeconds(world::TRUNK, items::ITEM_NONE) < 0.f, "дерево кулаком не срубить");
    check(harvestSeconds(world::BRICK, items::ITEM_NONE) < 0.f, "кладку кулаком не разобрать");
    check(harvestSeconds(world::IRON_ORE, items::ITEM_NONE) < 0.f, "руду кулаком не отбить");
    for (u16 b : { (u16)world::DIRT, (u16)world::GRASS, (u16)world::SAND,
                   (u16)world::GRAVEL, (u16)world::SNOW, (u16)world::LEAVES,
                   (u16)world::TORCH }) {
        std::snprintf(m, sizeof(m), "рукой берётся: %s", world::blocks().get(b).name);
        check(harvestSeconds(b, items::ITEM_NONE) > 0.f, m);
    }
    check(harvestSeconds(world::STONE, items::ITEM_STONE_AXE) < 0.f,
          "камень топором не взять — не тот инструмент");
    check(harvestSeconds(world::IRON_ORE, items::ITEM_FLINT_PICKAXE) < 0.f,
          "железную руду кремнём не отбить");
    check(harvestSeconds(world::IRON_ORE, items::ITEM_STONE_PICKAXE) > 0.f,
          "а каменной киркой — можно");
    check(harvestSeconds(world::GOLD_ORE, items::ITEM_STONE_PICKAXE) < 0.f &&
          harvestSeconds(world::GOLD_ORE, items::ITEM_IRON_PICKAXE) > 0.f,
          "золото — только железом");
    const f32 f = harvestSeconds(world::STONE, items::ITEM_FLINT_PICKAXE);
    const f32 st = harvestSeconds(world::STONE, items::ITEM_STONE_PICKAXE);
    const f32 ir = harvestSeconds(world::STONE, items::ITEM_IRON_PICKAXE);
    std::snprintf(m, sizeof(m), "камень: кремень %.1f с, камень %.1f с, железо %.1f с",
                  (double)f, (double)st, (double)ir);
    check(f > st && st > ir && ir > 0.f, m);
    check(f >= 2.f, "и добыча занимает время, а не касание");
    check(harvestSeconds(world::DIRT, items::ITEM_STONE_SHOVEL) <
          harvestSeconds(world::DIRT, items::ITEM_NONE), "лопатой землю копать быстрее");
    check(harvestSeconds(world::TRUNK, items::ITEM_IRON_AXE) > 0.f,
          "железный топор-оружие рубит и лес");
    check(harvestSeconds(world::BEDROCK, items::ITEM_IRON_PICKAXE) < 0.f,
          "коренная порода не берётся ничем");
    check(harvestSeconds(world::ENCHANT_ALTAR, items::ITEM_IRON_PICKAXE) < 0.f &&
          harvestSeconds(world::ENCHANT_ALTAR, items::ITEM_NONE) < 0.f,
          "алтарь деревни тоже: его не унести");

    // Всякий твёрдый блок мира чем-нибудь да берётся.
    {
        int bad = 0;
        for (u16 b = 1; b < world::BLOCK_COUNT; ++b) {
            if (b == world::BEDROCK || b == world::ENCHANT_ALTAR ||
                world::blocks().get(b).isLiquid()) continue;
            bool any = harvestSeconds(b, items::ITEM_NONE) >= 0.f;
            for (u16 id = 1; id < items::ITEM_COUNT && !any; ++id)
                if (items::items().isTool(id)) any = harvestSeconds(b, id) >= 0.f;
            if (!any) {
                ++bad;
                std::snprintf(m, sizeof(m), "блок «%s» не берётся ничем",
                              world::blocks().get(b).name);
                check(false, m);
            }
        }
        check(bad == 0, "каждый блок мира, кроме коренной породы и алтаря, добывается");
    }

    // Подсказка «чего не хватает» называет простейший подходящий.
    check(items::simplestToolFor(world::STONE) == items::ITEM_FLINT_PICKAXE,
          "для камня не хватает кремнёвой кирки");
    check(items::simplestToolFor(world::IRON_ORE) == items::ITEM_STONE_PICKAXE,
          "для железной руды — каменной");
    check(items::simplestToolFor(world::TRUNK) == items::ITEM_FLINT_HATCHET,
          "для дерева — кремнёвого топорика, а не железного топора-оружия");
    check(items::simplestToolFor(world::DIRT) == items::ITEM_NONE,
          "землю берут рукой — ничего не нужно");

    // Выбор инструмента.
    {
        items::Inventory inv;
        inv.addItem(items::ITEM_STONE_PICKAXE, 1);
        inv.addItem(items::ITEM_IRON_PICKAXE, 1);
        inv.activeHotbar = 5;   // выбрана пустая ячейка
        const items::HarvestPlan p = items::planHarvest(inv, nullptr, world::STONE);
        check(p.possible && p.toolItem == items::ITEM_IRON_PICKAXE,
              "из сумки берётся самое быстрое");
        // Выбранная ячейка пояса — воля игрока.
        inv.activeHotbar = 0;
        check(inv.at(items::INV_HOTBAR_OFFSET).itemId == items::ITEM_STONE_PICKAXE,
              "каменная кирка — в первой ячейке пояса");
        const items::HarvestPlan q = items::planHarvest(inv, nullptr, world::STONE);
        check(q.toolItem == items::ITEM_STONE_PICKAXE,
              "но выбранная в поясе кирка — важнее: её выбрал игрок");
        const items::HarvestPlan d = items::planHarvest(inv, nullptr, world::DIRT);
        check(d.possible && d.toolItem == items::ITEM_NONE,
              "кирку о землю не тупят: там рука не хуже");
        // Сломанное не в счёт.
        for (u32 i = 0; i < items::INV_TOTAL_SLOTS; ++i) {
            auto& s = inv.at(i);
            if (s.itemId == items::ITEM_IRON_PICKAXE || s.itemId == items::ITEM_STONE_PICKAXE)
                s.wear = s.def().maxDurability;
        }
        check(!items::planHarvest(inv, nullptr, world::STONE).possible,
              "сломанными кирками камень не взять");
    }

    // Выпадение.
    {
        std::vector<items::ItemStack> out;
        items::harvestDrops(world::GRAVEL, 1, out, 0);
        check(out.size() == 1 && out[0].itemId == items::ITEM_FLINT,
              "щебень даёт кремень");
        bool stick = false, apple = false, flintFromDirt = false;
        for (int i = 0; i < 400; ++i) {
            out.clear();
            items::harvestDrops(world::LEAVES, 1, out, (u64)i);
            for (const auto& s : out) {
                stick |= s.itemId == items::ITEM_STICK;
                apple |= s.itemId == items::ITEM_APPLE;
            }
            out.clear();
            items::harvestDrops(world::DIRT, 1, out, (u64)i);
            for (const auto& s : out) flintFromDirt |= s.itemId == items::ITEM_FLINT;
        }
        check(stick, "с кроны отламываются палки");
        check(apple, "и изредка падают яблоки");
        check(flintFromDirt, "и в земле изредка находится кремень");
        out.clear();
        items::harvestDrops(world::TRUNK, 6, out, 0);
        u32 wood = 0, sticks = 0;
        for (const auto& s : out) {
            if (s.itemId == items::ITEM_WOOD) wood += s.count;
            if (s.itemId == items::ITEM_STICK) sticks += s.count;
        }
        check(wood == 6 && sticks >= 1, "срубленное дерево — полено за блок ствола и сучья");
    }
}

// ------------------------------------------------------------
// Листья — материал, а не блок (решение автора, 3 октября 2026).
//
// Крона — часть дерева: в руки она не идёт и обратно не ставится.
// С неё падают листья и палки; значок листьев — россыпь, а не кубик
// кроны в миниатюре.
// ------------------------------------------------------------
void testLeavesAreMaterial() {
    group("листья: материал из кроны, а не блок игрока");
    world::blocks();
    items::items();

    const items::ItemDef& d = items::items().get(items::ITEM_LEAVES);
    check(d.name && d.category == items::ItemCategory::Material,
          "листья — материал, поставить их нельзя");
    check(items::items().blockToItem(world::LEAVES) == items::ITEM_NONE,
          "блок листвы предметом не становится");
    bool placesLeaves = false;
    for (u16 id = 1; id < items::ITEM_COUNT; ++id) {
        const items::ItemDef& o = items::items().get(id);
        if (o.name && o.category == items::ItemCategory::Block && o.payload.blockId == world::LEAVES)
            placesLeaves = true;
    }
    check(!placesLeaves, "ни один предмет не ставит листву");

    // С кроны — всегда листья, часто палки и никогда блок листвы.
    bool always = true, sticks = false, block = false;
    for (u64 k = 0; k < 200; ++k) {
        std::vector<items::ItemStack> out;
        items::harvestDrops(world::LEAVES, 1, out, k);
        bool leaves = false;
        for (const auto& s : out) {
            leaves |= s.itemId == items::ITEM_LEAVES;
            sticks |= s.itemId == items::ITEM_STICK;
            const items::ItemDef& o = items::items().get(s.itemId);
            block |= o.category == items::ItemCategory::Block && o.payload.blockId == world::LEAVES;
        }
        always = always && leaves;
    }
    check(always && sticks && !block, "с кроны — листья и палки, блока нет");

    // Значок — россыпь плашмя, а не блок в миниатюре (10 × 10 × 10).
    const render::VoxelModel& md = items::itemModel(items::ITEM_LEAVES);
    check(items::hasOwnModel(items::ITEM_LEAVES) && md.sy <= 3 && md.sx > md.sy * 3,
          "значок листьев — плоская россыпь, а не кубик кроны");
}

// ------------------------------------------------------------
// Всё нужное достижимо: от пустых рук до железа и золота.
//
// Перебор до неподвижной точки: что можно добыть тем, что уже есть,
// и что можно сделать из добытого. Станки считаются доступными
// (деревни есть в каждом мире), инструменты рецептов — только
// добытые.
// ------------------------------------------------------------
void testResourcesReachable() {
    group("ресурсы: с пустыми руками дорога доходит до железа");

    world::blocks();
    items::items();
    crafting::recipes();
    char m[200];

    std::vector<bool> have(items::ITEM_MAX_DEFS, false);
    // Природные блоки, которые есть в мире. Листвы-блока среди них нет:
    // крона дерева и куст — модели (world/flora_types.h); с них — ветки
    // рукой (items::branchDrops, ниже). Пока листва числилась здесь,
    // проверка не видела, что первой палки в мире не достать.
    const u16 natural[] = { world::DIRT, world::GRASS, world::DRY_GRASS, world::SAND,
                            world::GRAVEL, world::SNOW, world::ICE,
                            world::TRUNK, world::STONE, world::IRON_ORE, world::GOLD_ORE,
                            world::CACTUS_CORE };
    // Мирные звери — кулаком.
    for (u16 mob : { (u16)mobs::MOB_SHEEP, (u16)mobs::MOB_COW, (u16)mobs::MOB_CHICKEN })
        for (const auto& e : items::loot().get(mob).entries) have[e.itemId] = true;

    auto canHarvest = [&](u16 block) {
        if (items::harvestSeconds(block, items::ITEM_NONE) >= 0.f) return true;
        for (u16 id = 1; id < items::ITEM_COUNT; ++id)
            if (have[id] && items::items().isTool(id) &&
                items::harvestSeconds(block, id) >= 0.f) return true;
        return false;
    };
    auto run = [&](bool stations) {
        for (bool grew = true; grew; ) {
            grew = false;
            // Ветки рукой — с дерева и с куста (решение автора 13 октября 2026).
            for (bool bush : { false, true })
                for (int k = 0; k < 64; ++k) {
                    std::vector<items::ItemStack> out;
                    items::branchDrops(bush, out, (u64)k);
                    for (const auto& st : out)
                        if (!have[st.itemId]) { have[st.itemId] = true; grew = true; }
                }
            // Собранное рукой — ягоды, цветы, волокно (ROADMAP 3.4.14).
            for (int k = 0; k < 16; ++k) {
                std::vector<items::ItemStack> out;
                for (u8 b = 0; b < (u8)world::Berry::Count; ++b)
                    items::plantPickDrops(world::FloraKind::BerryBush,
                                          world::berryBushVariant((world::Berry)b, false), out, (u64)k);
                for (u8 v = 0; v < 4; ++v) items::plantPickDrops(world::FloraKind::Flowers, v, out, (u64)k);
                items::plantPickDrops(world::FloraKind::Grass, 0, out, (u64)k);
                for (const auto& st : out)
                    if (!have[st.itemId]) { have[st.itemId] = true; grew = true; }
            }
            for (u16 b : natural) {
                if (!canHarvest(b)) continue;
                for (int k = 0; k < 64; ++k) {
                    std::vector<items::ItemStack> out;
                    items::harvestDrops(b, 3, out, (u64)k);
                    for (const auto& s : out)
                        if (!have[s.itemId]) { have[s.itemId] = true; grew = true; }
                }
            }
            for (const auto& r : crafting::recipes().all()) {
                if (have[r.output.itemId]) continue;
                if (!stations && r.station != crafting::StationType::None) continue;
                if (r.requiresCraftMaster) continue;
                bool ok = true;
                for (const auto& in : r.inputs) ok &= (bool)have[in.itemId];
                if (r.tool != world::Tool::None) {
                    bool tool = false;
                    for (u16 id = 1; id < items::ITEM_COUNT; ++id) {
                        const auto& d = items::items().get(id);
                        tool |= have[id] && d.toolKind == r.tool && d.toolTier >= r.toolTier;
                    }
                    ok &= tool;
                }
                if (ok) { have[r.output.itemId] = true; grew = true; }
            }
        }
    };

    // В поле, без единого станка.
    run(false);
    for (u16 id : { (u16)items::ITEM_STICK, (u16)items::ITEM_FLINT,
                    (u16)items::ITEM_FLINT_HATCHET, (u16)items::ITEM_FLINT_PICKAXE,
                    (u16)items::ITEM_WOOD, (u16)items::ITEM_STONE,
                    (u16)items::ITEM_STONE_PICKAXE, (u16)items::ITEM_IRON_ORE,
                    (u16)items::ITEM_TORCH, (u16)items::ITEM_PLANK,
                    (u16)items::ITEM_MEAT_COOKED, (u16)items::ITEM_TWINE,
                    (u16)items::ITEM_BANDAGE, (u16)items::ITEM_BERRY_BLUE }) {
        std::snprintf(m, sizeof(m), "в поле достижимо: %s", items::items().get(id).name);
        check(have[id], m);
    }
    check(!have[items::ITEM_IRON_INGOT], "а слиток без горна — нет");

    // С деревней.
    run(true);
    for (u16 id : { (u16)items::ITEM_IRON_INGOT, (u16)items::ITEM_IRON_PICKAXE,
                    (u16)items::ITEM_GOLD_ORE, (u16)items::ITEM_GOLD_INGOT,
                    (u16)items::ITEM_IRON_SWORD, (u16)items::ITEM_HUNTING_BOW,
                    (u16)items::ITEM_POTION_HEALTH_SMALL, (u16)items::ITEM_POTION_MANA_SMALL }) {
        std::snprintf(m, sizeof(m), "с деревней достижимо: %s", items::items().get(id).name);
        check(have[id], m);
    }

    // Внутренняя логика рецептов.
    bool woodInPotion = false, smeltOutsideForge = false, breadFromWood = false;
    for (const auto& r : crafting::recipes().all()) {
        if (r.station == crafting::StationType::Alchemy)
            for (const auto& in : r.inputs) woodInPotion |= in.itemId == items::ITEM_WOOD;
        if (r.output.itemId == items::ITEM_IRON_INGOT || r.output.itemId == items::ITEM_GOLD_INGOT)
            smeltOutsideForge |= r.station != crafting::StationType::Anvil;
        breadFromWood |= r.output.itemId == items::ITEM_BREAD;
    }
    check(!woodInPotion, "полено в зелья не идёт");
    check(!smeltOutsideForge, "металл плавят у горна кузницы, а не на верстаке");
    check(!breadFromWood, "хлеба из полена и листвы нет");
}

// ------------------------------------------------------------
// Добыча со временем: блок бьют, пока держат кнопку.
// ------------------------------------------------------------
void testMiningTakesTime() {
    group("добыча: удержание, время, отказ и износ");

    world::blocks();
    items::items();
    char m[200];

    jobs::gJobs.start(2);
    {
        world::ChunkManager mgr(0x3171EULL, 2);
        bool ready = loadUntilReady(mgr, { 8.f, 70.f, 8.f }, 8, 8);
        check(ready, "чанк сгенерирован");
        if (!ready) { jobs::gJobs.stop(); return; }

        ecs::Registry reg;
        player::Player pl;
        const i32 surf = mgr.generator().reliefHeight(8, 8);
        pl.init(reg, glm::vec3(8.5f, (f32)surf + 4.f, 8.5f));
        pl.cameraMode = player::CameraMode::FirstPerson;
        const glm::vec3 eye = pl.aimOrigin();
        const i32 bx = (i32)std::floor(eye.x), by = (i32)std::floor(eye.y),
                  bz = (i32)std::floor(eye.z);
        mgr.setVoxel(bx, by, bz - 1, world::AIR);
        mgr.setVoxel(bx, by, bz - 2, world::STONE);

        const f32 dt = 1.f / 60.f;
        // Кулаком: отказ, названа нужная кирка.
        player::MineEvents ev = pl.mine(mgr, true, true, dt);
        check(ev.refused && ev.needTool == items::ITEM_FLINT_PICKAXE,
              "кулаком по камню — отказ, и названа кремнёвая кирка");
        check(pl.mineRefused > 0.f, "и рамка вспыхнула красным");
        pl.mine(mgr, false, false, dt);

        auto* inv = pl.inventory();
        inv->addItem(items::ITEM_FLINT_PICKAXE, 1);
        const f32 need = items::harvestSeconds(world::STONE, items::ITEM_FLINT_PICKAXE);

        // Короткое касание — не ломает и подсказывает держать.
        ev = pl.mine(mgr, true, true, dt);
        check(!ev.broke && pl.mining.progress > 0.f, "касание начинает удар, но не ломает");
        ev = pl.mine(mgr, false, false, dt);
        check(ev.shortTap, "отпущенное касание — повод сказать «держите кнопку»");
        const f32 kept = pl.mining.progress;
        check(kept > 0.f, "набитое помнится, пока блок не забыт");

        // Держим до конца.
        f32 t = 0.f;
        bool broke = false;
        u32 hits = 0;
        f32 prev = pl.mining.progress;
        bool monotonic = true;
        for (int i = 0; i < 60 * 10 && !broke; ++i) {
            ev = pl.mine(mgr, i == 0, true, dt);
            t += dt;
            hits += ev.hit;
            broke = ev.broke;
            if (!broke) { monotonic &= pl.mining.progress >= prev; prev = pl.mining.progress; }
        }
        std::snprintf(m, sizeof(m), "камень кремнёвой киркой — за %.2f с (нужно %.2f)",
                      (double)(t + kept * need), (double)need);
        check(broke && std::fabs(t + kept * need - need) < 0.1f, m);
        check(monotonic, "набитое только растёт");
        check(hits >= 3, "и по пути инструмент стучит");
        check(mgr.getVoxel(bx, by, bz - 2) == world::AIR, "блок добыт");
        const i32 at = inv->findItem(items::ITEM_FLINT_PICKAXE);
        check(at >= 0 && inv->at((u32)at).wear == 1, "кирка износилась на блок");

        // Другой блок — удар с нуля.
        mgr.setVoxel(bx, by, bz - 2, world::STONE);
        mgr.setVoxel(bx, by, bz - 3, world::STONE);
        for (int i = 0; i < 30; ++i) pl.mine(mgr, i == 0, true, dt);
        const f32 half = pl.mining.progress;
        mgr.setVoxel(bx, by, bz - 2, world::AIR);
        pl.mine(mgr, false, true, dt);
        check(half > 0.f && pl.mining.block == glm::ivec3(bx, by, bz - 3) &&
              pl.mining.progress < half, "новый блок — удар начинается заново");

        // Мгновенное: факел снимается с первого кадра.
        pl.mine(mgr, false, false, 5.f);
        mgr.setVoxel(bx, by, bz - 2, world::TORCH);
        ev = pl.mine(mgr, true, true, dt);
        check(ev.broke && ev.blockType == world::TORCH, "факел снимается одним касанием");

        // Кирка ломается на последнем блоке — и об этом скажут.
        {
            auto& pick = inv->at((u32)inv->findItem(items::ITEM_FLINT_PICKAXE));
            pick.wear = pick.def().maxDurability - 1;
            pl.brokenItem = items::ITEM_NONE;
            mgr.setVoxel(bx, by, bz - 2, world::STONE);
            check(pl.mine(mgr, true, true, 10.f).broke, "последний блок кирка ещё берёт");
            check(pick.broken() && pl.brokenItem == items::ITEM_FLINT_PICKAXE,
                  "и ломается — игроку об этом скажут");
            check(pick.itemId == items::ITEM_FLINT_PICKAXE, "сломанная кирка остаётся в сумке");
            mgr.setVoxel(bx, by, bz - 2, world::STONE);
            check(!pl.mine(mgr, true, true, 10.f).broke, "но камень ею уже не взять");
        }

        // Ствол падает весь — и обводка выделяет его целиком.
        {
            for (i32 y = 0; y < 4; ++y) mgr.setVoxel(bx + 3, surf + 1 + y, bz, world::TRUNK);
            i32 y0 = 0, y1 = 0;
            mgr.fellRange(bx + 3, surf + 2, bz, y0, y1);
            check(y0 == surf + 1 && y1 == surf + 4, "ствол выделяется от комля до макушки");
            const u32 felled = mgr.setVoxel(bx + 3, surf + 2, bz, world::AIR);
            check(felled == 4 && mgr.getVoxel(bx + 3, surf + 4, bz) == world::AIR,
                  "и валится весь");
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Ветки рукой (решение автора 13 октября 2026): с дерева, пока нечем
// рубить, и с куста — палка и иногда листья, растение стоит. Палок
// иначе было не достать: деревья и кусты — модели без блоков листвы.
// ------------------------------------------------------------
void testBranchesByHand() {
    group("ветки: рукой с дерева и куста, ствол — топором");

    world::blocks();
    items::items();
    char m[200];

    // Что даёт ветка: палку всегда, листья — иногда.
    {
        u32 sticks = 0, leaves = 0, other = 0;
        for (bool bush : { false, true })
            for (u64 k = 0; k < 200; ++k) {
                std::vector<items::ItemStack> out;
                items::branchDrops(bush, out, k);
                for (const auto& st : out) {
                    if (st.itemId == items::ITEM_STICK) sticks += st.count;
                    else if (st.itemId == items::ITEM_LEAVES) leaves += st.count;
                    else ++other;
                }
            }
        std::snprintf(m, sizeof(m), "400 веток: палок %u, листьев %u", sticks, leaves);
        check(sticks == 400 && leaves > 100 && leaves < 300 && other == 0, m);
    }

    jobs::gJobs.start(2);
    {
        world::ChunkManager mgr(0x3171EULL, 2);
        bool ready = loadUntilReady(mgr, { 8.f, 70.f, 8.f }, 8, 8);
        check(ready, "чанк сгенерирован");
        if (!ready) { jobs::gJobs.stop(); return; }

        ecs::Registry reg;
        player::Player pl;
        const i32 surf = mgr.generator().reliefHeight(8, 8);
        pl.init(reg, glm::vec3(8.5f, (f32)surf + 4.f, 8.5f));
        pl.cameraMode = player::CameraMode::FirstPerson;
        const glm::vec3 eye = pl.aimOrigin();
        const i32 bx = (i32)std::floor(eye.x), by = (i32)std::floor(eye.y),
                  bz = (i32)std::floor(eye.z);
        mgr.setVoxel(bx, by, bz - 1, world::AIR);
        mgr.setVoxel(bx, by, bz - 2, world::TRUNK);

        auto pickups = [&](u16 item) {
            u32 n = 0;
            auto& pool = reg.pool<items::ItemPickup>();
            for (usize i = 0; i < pool.size(); ++i) {
                const auto* p = pool.get(pool.entityAt((u32)i));
                if (p && p->stack.itemId == item) n += p->stack.count;
            }
            return n;
        };

        // Пустыми руками по стволу: ветка, а дерево стоит.
        const f32 dt = 1.f / 60.f;
        player::MineEvents ev;
        f32 t = 0.f;
        bool refused = false;
        for (int i = 0; i < 60 * 3 && !ev.branch; ++i) {
            ev = pl.mine(mgr, i == 0, true, dt);
            refused |= ev.refused;
            t += dt;
        }
        std::snprintf(m, sizeof(m), "рукой по стволу — ветка за %.2f с (нужно %.2f)", (double)t,
                      (double)items::TREE_BRANCH_SECONDS);
        check(ev.branch && ev.broke && !refused &&
              std::fabs(t - items::TREE_BRANCH_SECONDS) < 0.1f, m);
        check(mgr.getVoxel(bx, by, bz - 2) == world::TRUNK, "дерево стоит");
        check(pickups(items::ITEM_STICK) == 1, "и упала палка");
        // Палка — у грани удара, а не в стволе: подбор её достаёт.
        {
            bool outside = true;
            auto& pool = reg.pool<items::ItemPickup>();
            for (usize i = 0; i < pool.size(); ++i) {
                const ecs::Entity e = pool.entityAt((u32)i);
                const auto* tf = reg.get<ecs::Transform>(e);
                if (!tf) continue;
                const glm::ivec3 c = glm::ivec3(glm::floor(tf->position));
                if (mgr.getVoxel(c.x, c.y, c.z) == world::TRUNK) outside = false;
            }
            check(outside, "ветка падает у грани удара, а не внутри ствола");
        }
        // Держат дальше — следующая ветка.
        ev = {};
        for (int i = 0; i < 60 * 3 && !ev.branch; ++i) ev = pl.mine(mgr, false, true, dt);
        check(ev.branch && pickups(items::ITEM_STICK) == 2, "держат дальше — ещё ветка");
        pl.mine(mgr, false, false, 5.f);

        // С топором ствол валится, как и прежде.
        pl.inventory()->addItem(items::ITEM_FLINT_HATCHET, 1);
        ev = {};
        for (int i = 0; i < 60 * 10 && !ev.broke; ++i) ev = pl.mine(mgr, i == 0, true, dt);
        check(ev.broke && !ev.branch && mgr.getVoxel(bx, by, bz - 2) == world::AIR,
              "с топором дерево валится");
    }
    jobs::gJobs.stop();

    // Куст — модель без блока: луч по блокам его не видит, его находит
    // ChunkManager::bushOnRay по записям растений.
    {
        constexpr u64 SEED = 0xB05B;
        world::ChunkManager mgr(SEED, 1);
        const auto& gen = mgr.generator();
        std::vector<world::TerrainGenerator::Column> cols;
        bool found = false;
        glm::ivec3 bush{ 0 };
        for (i32 r = 0; r < 12 && !found; ++r)
            for (i32 cz = -r; cz <= r && !found; ++cz)
                for (i32 cx = -r; cx <= r && !found; ++cx) {
                    if (std::max(std::abs(cx), std::abs(cz)) != r) continue;
                    auto ch = std::make_unique<world::Chunk>();
                    ch->coord = { cx, 0, cz };
                    world::computeChunkColumns(gen, cx, cz, cols);
                    world::generateChunkVoxels(*ch, gen, cols.data(), SEED);
                    // Куст без соседей в трёх блоках и не у края чанка:
                    // луч к нему не заденет чужой.
                    auto bushy = [](world::FloraKind k) {
                        return k == world::FloraKind::Bush || k == world::FloraKind::DryBush ||
                               k == world::FloraKind::BerryBush;
                    };
                    for (const auto& f : ch->flora) {
                        if (f.kind != world::FloraKind::Bush || f.lx < 4 || f.lx > 27 ||
                            f.lz < 4 || f.lz > 27) continue;
                        bool alone = true;
                        for (const auto& o : ch->flora)
                            if (&o != &f && bushy(o.kind) && std::abs((i32)o.lx - (i32)f.lx) <= 3 &&
                                std::abs((i32)o.lz - (i32)f.lz) <= 3) alone = false;
                        if (!alone) continue;
                        bush = { cx * world::CHUNK_SIZE + f.lx, f.y, cz * world::CHUNK_SIZE + f.lz };
                        found = true;
                        break;
                    }
                }
        check(found, "куст в мире нашёлся");
        if (!found) return;

        jobs::gJobs.start(2);
        const glm::vec3 at{ (f32)bush.x + 0.5f, (f32)bush.y + 1.f, (f32)bush.z + 0.5f };
        bool ready = loadUntilReady(mgr, at, bush.x, bush.z);
        check(ready, "чанк куста загружен");
        if (ready) {
            const glm::vec3 from{ (f32)bush.x + 0.5f, (f32)bush.y + 0.5f, (f32)bush.z - 2.5f };
            glm::ivec3 cell{ 0 };
            f32 dist = 0.f;
            const bool hit = mgr.bushOnRay(from, { 0.f, 0.f, 1.f }, 5.5f, cell, dist);
            std::snprintf(m, sizeof(m), "луч на куст в (%d, %d, %d) — %s на %.2f", bush.x, bush.y,
                          bush.z, hit ? "попал" : "мимо", (double)dist);
            // Луч начат в 2,5 блока перед клеткой куста, а коробка куста
            // (0,8 от середины клетки) выступает из клетки на 0,3: до неё 2,2.
            check(hit && cell == bush && std::fabs(dist - 2.2f) < 0.05f, m);
            check(!mgr.bushOnRay(from + glm::vec3(0.f, 2.f, 0.f), { 0.f, 0.f, 1.f }, 5.5f, cell, dist),
                  "луч над кустом — мимо");
            check(!mgr.bushOnRay(from, { 0.f, 0.f, -1.f }, 5.5f, cell, dist) ||
                      cell != bush,
                  "луч от куста — не в него");
        }
        jobs::gJobs.stop();
    }
}

// ------------------------------------------------------------
// Собирательство (ROADMAP 3.4.14).
//
// Что чем берётся: ягоды, цветы и траву рвут рукой, куст срезают
// топором или коротким клинком, длинным мечом — нет. Что падает и
// каким растение становится. Отрастание — по часам мира, срок — по
// ключу места. Ягодные кусты в мире — по биому и одинаково у двух
// генераторов того же мира. Настоящий игрок у настоящего куста:
// сорвал — ягоды в сумке, срезал — куст исчез; мир это помнит и
// после перестройки чанка, и после сохранения, а к сроку куст
// отрастает с ягодами. Собранное идёт в рецепты, к торговцам и в
// поручения старосты.
// ------------------------------------------------------------
void testGathering() {
    group("собирательство: что чем, отрастание, память мира, сумка и рецепты");

    world::blocks();
    items::items();
    crafting::recipes();
    using world::Berry;
    using world::FloraKind;
    char m[240];
    const u8 RED        = world::berryBushVariant(Berry::Red, false);
    const u8 RED_PICKED = world::berryBushVariant(Berry::Red, true);

    // ---- 1. Что чем берётся ----
    check(items::plantPickable(FloraKind::BerryBush, RED) &&
          !items::plantPickable(FloraKind::BerryBush, RED_PICKED),
          "ягоды рвут рукой, пока они на кусте");
    check(items::plantPickable(FloraKind::Flowers, 2) && items::plantPickable(FloraKind::Grass, 0) &&
          items::plantPickable(FloraKind::TallGrass, 1) && items::plantPickable(FloraKind::Fern, 0),
          "цветок, трава и папоротник — тоже рукой");
    check(!items::plantPickable(FloraKind::Bush, 0) && !items::plantPickable(FloraKind::Oak, 0) &&
          !items::plantPickable(FloraKind::Flowers, world::FLORA_GONE),
          "простой куст, дерево и сорванное — нет");
    check(items::plantCuttable(FloraKind::Bush) && items::plantCuttable(FloraKind::DryBush) &&
          items::plantCuttable(FloraKind::BerryBush) && !items::plantCuttable(FloraKind::Grass) &&
          !items::plantCuttable(FloraKind::Oak),
          "срезают только кусты");
    {
        const u16 dagger = items::items().get(items::ITEM_IRON_DAGGER).payload.weaponId;
        const u16 sword  = items::items().get(items::ITEM_IRON_SWORD).payload.weaponId;
        check(combat::weapons().get(dagger).shortBlade && !combat::weapons().get(sword).shortBlade,
              "короткий клинок — у кинжала; у длинного меча — нет");

        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        items::Inventory& inv = *pl.inventory();
        auto hand = [&]() { return reg.get<combat::EquippedWeapon>(pl.entity()); };
        check(!items::planPlantCut(inv, hand(), FloraKind::BerryBush).possible,
              "голыми руками куст не срезать — только ветка");
        items::ItemStack sw;
        sw.itemId = items::ITEM_IRON_SWORD;
        sw.count = 1;
        inv.putStack(items::INV_HOTBAR_OFFSET, sw);
        items::useItemFromSlot(reg, pl.entity(), items::INV_HOTBAR_OFFSET);
        check(!items::planPlantCut(inv, hand(), FloraKind::Bush).possible,
              "длинным мечом в руке — тоже нет");
        // В сумку, а не на пояс: лезвие в выбранной ячейке пояса берётся
        // первым, и кинжал в руке тогда не соперник.
        items::ItemStack fh;
        fh.itemId = items::ITEM_FLINT_HATCHET;
        fh.count = 1;
        inv.putStack(0, fh);
        const items::HarvestPlan flint = items::planPlantCut(inv, hand(), FloraKind::Bush);
        check(flint.possible && flint.toolItem == items::ITEM_FLINT_HATCHET &&
              std::fabs(flint.seconds - items::gathering().bladeSeconds / items::toolSpeed(1)) < 1e-4f,
              "кремнёвым топориком из сумки — срезается");
        items::ItemStack dg;
        dg.itemId = items::ITEM_IRON_DAGGER;
        dg.count = 1;
        inv.putStack(items::INV_HOTBAR_OFFSET + 1, dg);
        check(items::useItemFromSlot(reg, pl.entity(), items::INV_HOTBAR_OFFSET + 1) ==
                  items::UseResult::Equipped, "кинжал в руке");
        const items::HarvestPlan dag = items::planPlantCut(inv, hand(), FloraKind::BerryBush);
        std::snprintf(m, sizeof(m), "кинжал режет быстрее кремня (%.2f с против %.2f)",
                      (double)dag.seconds, (double)flint.seconds);
        check(dag.possible && dag.place == items::ToolPlace::Wielded && dag.seconds < flint.seconds, m);
        check(!items::planPlantCut(inv, hand(), FloraKind::Grass).possible,
              "траву не срезают — её рвут");
    }

    // ---- 2. Что падает и каким растение становится ----
    {
        auto count = [](const std::vector<items::ItemStack>& v, u16 id) {
            u32 n = 0;
            for (const auto& s : v) if (s.itemId == id) n += s.count;
            return n;
        };
        u32 lo = 99, hi = 0, wrong = 0;
        for (u64 k = 0; k < 200; ++k) {
            std::vector<items::ItemStack> out;
            items::plantPickDrops(FloraKind::BerryBush, world::berryBushVariant(Berry::Blue, false), out,
                                  k);
            const u32 n = count(out, items::ITEM_BERRY_BLUE);
            if (n == 0 || out.size() != 1) ++wrong;
            lo = std::min(lo, n);
            hi = std::max(hi, n);
        }
        std::snprintf(m, sizeof(m), "горсть синих ягод — от %u до %u, чужого нет", lo, hi);
        check(wrong == 0 && lo == 2 && hi == 4, m);
        std::vector<items::ItemStack> out;
        items::plantPickDrops(FloraKind::BerryBush, RED_PICKED, out, 1);
        check(out.empty(), "с обобранного — ничего");
        const u16 COLOR[4] = { items::ITEM_FLOWER_RED, items::ITEM_FLOWER_YELLOW,
                               items::ITEM_FLOWER_WHITE, items::ITEM_FLOWER_VIOLET };
        bool colors = true;
        for (u8 v = 0; v < 4; ++v) {
            out.clear();
            items::plantPickDrops(FloraKind::Flowers, v, out, 7);
            colors = colors && out.size() == 1 && out[0].itemId == COLOR[v] && out[0].count == 1;
        }
        check(colors, "цветок — своего цвета: красный, жёлтый, белый, лиловый");
        out.clear();
        items::plantPickDrops(FloraKind::Grass, 0, out, 3);
        bool fiber = count(out, items::ITEM_FIBER) == 1;
        out.clear();
        items::plantPickDrops(FloraKind::Fern, 0, out, 3);
        fiber = fiber && count(out, items::ITEM_FIBER) == 2;
        check(fiber, "трава и папоротник — волокно");
        out.clear();
        items::plantCutDrops(FloraKind::BerryBush, world::berryBushVariant(Berry::Yellow, false), out, 5);
        check(count(out, items::ITEM_STICK) == 2 && count(out, items::ITEM_LEAVES) == 1 &&
              count(out, items::ITEM_BERRY_YELLOW) >= 2,
              "срезанный ягодный куст — палки, листья и его ягоды");
        out.clear();
        items::plantCutDrops(FloraKind::BerryBush, world::berryBushVariant(Berry::Yellow, true), out, 5);
        check(count(out, items::ITEM_BERRY_YELLOW) == 0 && count(out, items::ITEM_STICK) == 2,
              "обобранный — без ягод");
        check(items::plantAfterPick(FloraKind::BerryBush, RED) == RED_PICKED &&
              items::plantAfterPick(FloraKind::Flowers, 1) == world::FLORA_GONE &&
              items::plantAfterPick(FloraKind::Grass, 0) == world::FLORA_GONE,
              "сорвали ягоды — куст обобран; цветок и трава — исчезают");
        check(items::plantPickItem(FloraKind::BerryBush, world::berryBushVariant(Berry::Yellow, false)) ==
                  items::ITEM_BERRY_YELLOW &&
              items::plantPickItem(FloraKind::Fern, 0) == items::ITEM_FIBER &&
              items::plantPickItem(FloraKind::BerryBush, RED_PICKED) == items::ITEM_NONE,
              "подсказка «Сорвать» называет то, что получишь");
        // Подсказка — из того же файла, что добыча: что бы ни стояло в
        // разделе pick, она называет то, что и правда выпадает.
        bool hintDrops = true;
        const std::pair<FloraKind, u8> picked[] = {
            { FloraKind::BerryBush, RED }, { FloraKind::BerryBush, world::berryBushVariant(Berry::Blue, false) },
            { FloraKind::Flowers, 0 }, { FloraKind::Flowers, 3 }, { FloraKind::Grass, 0 },
            { FloraKind::TallGrass, 0 }, { FloraKind::Fern, 0 } };
        for (const auto& [kind, variant] : picked) {
            const u16 hint = items::plantPickItem(kind, variant);
            out.clear();
            for (u64 k = 0; k < 8; ++k) items::plantPickDrops(kind, variant, out, k);
            hintDrops = hintDrops && hint != items::ITEM_NONE && count(out, hint) > 0;
        }
        check(hintDrops, "подсказка «Сорвать» — среди того, что сорванное даёт");
    }

    // ---- 2а. Числа — из content/gathering.toml (Р8): дошли до правила ----
    {
        struct Mem : platform::Assets {
            std::string text;
            bool read(const char* path, std::vector<u8>& out) const override {
                (void)path;
                out.assign(text.begin(), text.end());
                return true;
            }
        } mem;
        const std::string common =
            "regrow_spread = 0.0\n"
            "[regrow]\nberries = 4.0\nbush = 5.0\nflower = 3.0\ngrass = 3.0\n"
            "[berries]\nred = \"berry_red\"\nblue = \"berry_blue\"\nyellow = \"berry_yellow\"\n"
            "[flowers]\ncolors = [\"flower_red\", \"flower_yellow\", \"flower_white\", \"flower_violet\"]\n"
            "[pick.berry_bush]\ndrops = [ { item = \"berries\", min = 5, max = 5 } ]\n"
            "[pick.flowers]\ndrops = [ { item = \"flower\" } ]\n"
            "[pick.tall_grass]\ndrops = [ { item = \"fiber\" } ]\n"
            "[pick.fern]\ndrops = [ { item = \"fiber\" } ]\n"
            "[cut.bush]\ndrops = [ { item = \"stick\" } ]\n"
            "[cut.dry_bush]\ndrops = [ { item = \"stick\" } ]\n"
            "[cut.berry_bush]\ndrops = [ { item = \"stick\" } ]\n"
            "[villagers]\nshare = 0.5\nplants = 2\nradius = 20.0\nberries_per_bush = 4\nfiber = \"fiber\"\n";
        // Первая запись травы — палки, а не волокно, как в игре: подсказка
        // «Сорвать» обязана взять её из файла.
        mem.text = "blade_seconds = 6.0\n" + common +
                   "[pick.grass]\ndrops = [ { item = \"stick\", min = 3, max = 3 } ]\n";
        data::Errors err;
        check(items::loadGathering(mem, err), "файл с другими числами читается");
        std::vector<items::ItemStack> out;
        items::plantPickDrops(FloraKind::Grass, 0, out, 1);
        const bool grass = out.size() == 1 && out[0].itemId == items::ITEM_STICK && out[0].count == 3 &&
                           items::plantPickItem(FloraKind::Grass, 0) == items::ITEM_STICK;
        out.clear();
        items::plantPickDrops(FloraKind::BerryBush, RED, out, 1);
        const bool berries = out.size() == 1 && out[0].itemId == items::ITEM_BERRY_RED && out[0].count == 5;
        const f64 D = (f64)world::DayCycle::DAY_LENGTH_SEC;
        check(grass && berries && items::gathering().bladeSeconds == 6.f &&
              items::plantRegrowSeconds(FloraKind::BerryBush, false, 77) == 4.0 * D,
              "добыча, подсказка «Сорвать», время на куст и срок отрастания — из файла");
        const items::GatheringDef::Villagers& vl = items::gathering().villagers;
        check(vl.share == 0.5f && vl.plants == 2 && vl.radius == 20.f && vl.berriesPerBush == 4 &&
                  vl.fiber == items::itemByKey("fiber"),
              "сбор жителями — из файла: доля, растений за выход, радиус, ягод с куста, волокно");

        // Ошибки файла названы, и прежние числа остаются.
        mem.text = "blade_seconds = 2.0\n" + common +
                   "[pick.grass]\ndrops = [ { item = \"berries\" } ]\n"
                   "[pick.oak]\ndrops = [ { item = \"stick\" } ]\n";
        data::Errors bad;
        check(!items::loadGathering(mem, bad), "файл с ошибками не проходит");
        bool sub = false, oak = false;
        for (const std::string& e : bad.list()) {
            sub = sub || e.find("berries") != std::string::npos;
            oak = oak || e.find("oak") != std::string::npos;
        }
        check(sub && oak, "названы ягоды не к месту и растение, которого нет");
        check(items::gathering().bladeSeconds == 6.f, "при ошибке остаются прежние числа");
        mem.text = "blade_seconds = 2.0\n" + common;
        data::Errors missing;
        check(!items::loadGathering(mem, missing), "растение без раздела — ошибка: с травы ничего бы не падало");
        {
            // Радиус сбора — не дальше, чем генератор строит растения у
            // колодца без мира (npc::WorldGather).
            std::string far = common;
            far.replace(far.find("radius = 20.0"), 13, "radius = 80.0");
            mem.text = "blade_seconds = 2.0\n" + far + "[pick.grass]\ndrops = [ { item = \"fiber\" } ]\n";
            data::Errors wide;
            bool named = false;
            const bool read = items::loadGathering(mem, wide);
            for (const std::string& e : wide.list()) named = named || e.find("radius") != std::string::npos;
            check(!read && named, "радиус сбора больше 64 — ошибка файла");
        }

        // Одна ошибка — одно сообщение: запись без item и время не числом.
        mem.text = "blade_seconds = \"долго\"\n" + common +
                   "[pick.grass]\ndrops = [ { min = 2 } ]\n";
        data::Errors once;
        check(!items::loadGathering(mem, once), "файл без item и с временем не числом не проходит");
        u32 itemMsgs = 0, bladeMsgs = 0;
        for (const std::string& e : once.list()) {
            if (e.find("item") != std::string::npos) ++itemMsgs;
            if (e.find("blade_seconds") != std::string::npos) ++bladeMsgs;
        }
        std::snprintf(m, sizeof(m), "сообщений о нехватке item — %u, о blade_seconds — %u", itemMsgs, bladeMsgs);
        check(itemMsgs == 1 && bladeMsgs == 1, m);

        const platform::DirAssets gameData({ "app/src/main/data" });
        data::Errors again;
        check(items::loadGathering(gameData, again) && items::gathering().bladeSeconds == 3.f,
              "настоящий файл собирательства читается снова");
    }

    // ---- 3. Отрастание — по часам мира ----
    {
        const f64 D = (f64)world::DayCycle::DAY_LENGTH_SEC;
        // Ключ — перемешанный, как у игры (Player: regrowKey клетки):
        // доля берётся из старших бит, и у ключей 0…99 подряд она одна.
        // Края — с допуском на округление доли в f32.
        const f64 eps = 1e-5 * D;
        bool inRange = true, same = true, varies = false;
        const f64 first = items::plantRegrowSeconds(FloraKind::BerryBush, false, sim::subKey(0x9A7Eull, 0));
        for (u64 k = 0; k < 100; ++k) {
            const u64 key = sim::subKey(0x9A7Eull, k);
            const f64 b = items::plantRegrowSeconds(FloraKind::BerryBush, false, key);
            const f64 f = items::plantRegrowSeconds(FloraKind::Flowers, false, key);
            const f64 c = items::plantRegrowSeconds(FloraKind::BerryBush, true, key);
            inRange = inRange && b >= 1.8 * D - eps && b <= 2.2 * D + eps &&
                      f >= 2.7 * D - eps && f <= 3.3 * D + eps &&
                      c >= 4.5 * D - eps && c <= 5.5 * D + eps;
            same = same && items::plantRegrowSeconds(FloraKind::BerryBush, false, key) == b;
            varies = varies || b != first;
        }
        check(inRange, "ягоды — двое суток, цветок — трое, срезанный куст — пять (±10 %)");
        check(same && varies, "срок — по ключу: тот же ключ — тот же срок, разные места — разные");
    }

    // ---- 4. Ягодные кусты в мире: по биому, одинаково у двух генераторов ----
    {
        u32 bushes = 0, wrongBerry = 0, picked = 0, differ = 0, compared = 0;
        std::array<u32, (u32)Berry::Count> kinds{};
        std::vector<world::TerrainGenerator::Column> cols, cols2;
        for (u64 seed : { 1ull, 777ull }) {
            world::TerrainGenerator gen(seed), gen2(seed);
            for (i32 i = 0; i < 30; ++i) {
                const i32 cx = -400 + (i % 6) * 131 + (i32)(seed % 11);
                const i32 cz = -300 + (i / 6) * 149 - (i32)(seed % 5);
                auto a = std::make_unique<world::Chunk>();
                a->coord = { cx, 0, cz };
                world::computeChunkColumns(gen, cx, cz, cols);
                world::generateChunkVoxels(*a, gen, cols.data(), seed);
                if (i < 6) {
                    // Второй генератор того же мира — тот же список.
                    auto b = std::make_unique<world::Chunk>();
                    b->coord = { cx, 0, cz };
                    world::computeChunkColumns(gen2, cx, cz, cols2);
                    world::generateChunkVoxels(*b, gen2, cols2.data(), seed);
                    ++compared;
                    // Пустой список — без memcmp: data() у пустого может
                    // быть нулём, а memcmp нуля не принимает (UBSan).
                    if (a->flora.size() != b->flora.size() ||
                        (!a->flora.empty() &&
                         std::memcmp(a->flora.data(), b->flora.data(),
                                     a->flora.size() * sizeof(world::FloraInstance)) != 0)) ++differ;
                }
                for (const world::FloraInstance& f : a->flora) {
                    if (f.kind != FloraKind::BerryBush) continue;
                    ++bushes;
                    ++kinds[(u32)world::berryOf(f.variant)];
                    Berry want = Berry::Red;
                    const world::BiomeId biome =
                        cols[(usize)f.lx * world::CHUNK_SIZE + f.lz].climate.biome;
                    if (!world::berryOfBiome(biome, want) || world::berryOf(f.variant) != want)
                        ++wrongBerry;
                    if (world::berriesPicked(f.variant)) ++picked;
                }
            }
        }
        std::snprintf(m, sizeof(m), "ягодных кустов %u (красных %u, синих %u, жёлтых %u)", bushes,
                      kinds[0], kinds[1], kinds[2]);
        check(bushes > 0, m);
        check(wrongBerry == 0, "ягоды на кусте — те, что растут в его биоме");
        check(picked == 0, "генератор ставит куст с ягодами, а не обобранный");
        std::snprintf(m, sizeof(m), "два генератора того же мира ставят то же (%u из %u разошлись)",
                      differ, compared);
        check(differ == 0, m);

        // Чужая земля: жребий ягод выпал, а ягодному кусту на песке не
        // расти — место отдаётся кусту биома, а не пустеет.
        Berry b = Berry::Red;
        check(world::understoryKind(world::Savanna, world::SAND, 0.01f, b) == FloraKind::DryBush &&
                  world::floraGroundOk(FloraKind::DryBush, world::SAND),
              "степь, песок, жребий ягод выпал — встаёт сухой куст, место не пустеет");
        check(world::understoryKind(world::Savanna, world::DRY_GRASS, 0.01f, b) ==
                  FloraKind::BerryBush && b == Berry::Yellow,
              "на сухой траве степи — ягодный куст с жёлтыми ягодами");
        check(world::understoryKind(world::Forest, world::GRASS, 0.9f, b) == FloraKind::Bush &&
                  world::understoryKind(world::Desert, world::SAND, 0.01f, b) == FloraKind::DryBush,
              "жребий не выпал или ягод в краю нет — куст биома");
        // Генератор и правда спрашивает её: иначе проверка функции
        // прошла бы и без него.
        {
            const std::string fl = stripComments(readSource("app/src/main/cpp/src/world/flora.cpp"));
            const usize from = fl.find("void placeFlora(");
            const usize to   = from == std::string::npos ? from : fl.find("\n}\n", from);
            const usize call = from == std::string::npos ? from : fl.find("understoryKind(", from);
            check(call != std::string::npos && call < to, "подлесок генератора выбирает understoryKind");
        }

        // Куст с ягодами видно и издалека: ягоды есть на каждой ступени
        // детальности, а у обобранного их нет.
        bool visible = true;
        for (u32 lod = 0; lod < render::FLORA_LODS; ++lod) {
            const render::VoxelModel ripe = render::buildFloraModel(FloraKind::BerryBush, RED, lod);
            const render::VoxelModel bare = render::buildFloraModel(FloraKind::BerryBush, RED_PICKED, lod);
            std::set<u32> leafColors(bare.cells.begin(), bare.cells.end());
            bool extra = false;
            for (u32 c : ripe.cells) extra = extra || (c != 0u && !leafColors.count(c));
            visible = visible && extra;
        }
        check(visible, "ягоды на кусте видны на всех ступенях детальности, у обобранного — нет");
    }

    // ---- 5. Настоящий игрок у настоящего куста; мир помнит ----
    constexpr u64 SEED = 0xBE77B;
    glm::ivec3 bush{ 0 };
    u8 ripeVariant = 0;
    bool found = false;
    {
        world::TerrainGenerator gen(SEED);
        std::vector<world::TerrainGenerator::Column> cols;
        for (i32 r = 0; r < 14 && !found; ++r)
            for (i32 cz = -r; cz <= r && !found; ++cz)
                for (i32 cx = -r; cx <= r && !found; ++cx) {
                    if (std::max(std::abs(cx), std::abs(cz)) != r) continue;
                    auto ch = std::make_unique<world::Chunk>();
                    ch->coord = { cx, 0, cz };
                    world::computeChunkColumns(gen, cx, cz, cols);
                    world::generateChunkVoxels(*ch, gen, cols.data(), SEED);
                    for (const auto& f : ch->flora) {
                        if (f.kind != FloraKind::BerryBush || f.lx < 4 || f.lx > 27 || f.lz < 6 ||
                            f.lz > 27) continue;
                        bush = { cx * world::CHUNK_SIZE + f.lx, f.y, cz * world::CHUNK_SIZE + f.lz };
                        ripeVariant = f.variant;
                        found = true;
                        break;
                    }
                }
    }
    check(found, "ягодный куст в мире нашёлся");
    if (!found) return;

    jobs::gJobs.start(2);
    {
        world::ChunkManager mgr(SEED, 1);
        save::WorldDeltaStore deltas;
        deltas.attach(mgr);
        deltas.setClock(1000.0);
        const world::ChunkCoord cc{ bush.x >> 5, bush.z >> 5 };
        auto waitChunk = [&](world::ChunkManager& w) {
            const glm::vec3 at{ (f32)bush.x + 0.5f, (f32)bush.y + 1.f, (f32)bush.z + 0.5f };
            bool ready = loadUntilReady(w, at, bush.x, bush.z);
            return ready;
        };
        auto variantIn = [&](const world::ChunkManager& w) -> i32 {
            std::vector<world::FloraInstance> fl;
            if (!w.floraOf(cc, fl)) return -1;
            for (const auto& f : fl)
                if (f.kind == FloraKind::BerryBush && f.lx == (bush.x & 31) && f.lz == (bush.z & 31) &&
                    f.y == bush.y) return f.variant;
            return -2;
        };
        check(waitChunk(mgr), "чанк куста загружен");
        check(variantIn(mgr) == ripeVariant, "куст стоит с ягодами");

        // Траншея к кусту с юга: игрок стоит на блок ниже, взгляд —
        // по горизонтали в середину куста; мелочь на пути уходит
        // вместе с землёй.
        for (i32 z = bush.z - 3; z <= bush.z - 1; ++z) {
            mgr.setVoxel(bush.x, bush.y - 2, z, world::STONE);
            for (i32 y = bush.y - 1; y <= bush.y + 2; ++y) mgr.setVoxel(bush.x, y, z, world::AIR);
        }
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3((f32)bush.x + 0.5f, (f32)bush.y - 1.f, (f32)bush.z - 2.5f));
        pl.cameraMode = player::CameraMode::FirstPerson;
        auto look = [&]() {
            for (int i = 0; i < 3; ++i) pl.update(mgr, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
            return pl.lookTarget();
        };
        auto pickups = [&](u16 item) {
            u32 n = 0;
            auto& pool = reg.pool<items::ItemPickup>();
            for (usize i = 0; i < pool.size(); ++i) {
                const auto* p = pool.get(pool.entityAt((u32)i));
                if (p && p->stack.itemId == item) n += p->stack.count;
            }
            return n;
        };
        const u16 berry = items::berryItem(world::berryOf(ripeVariant));

        player::Player::LookTarget t = look();
        std::snprintf(m, sizeof(m), "ягодный куст под прицелом (%s, %.2f м)",
                      t.hasPlant ? "есть" : "нет", (double)t.plant.dist);
        check(t.hasPlant && t.plant.cell == bush && t.plant.kind == FloraKind::BerryBush, m);
        check(player::Player::interactWith(t) == player::Player::InteractWith::Plant,
              "взаимодействие — с ним: сорвать");
        pl.tryInteract(reg, mgr);
        const u32 got = pickups(berry);
        std::snprintf(m, sizeof(m), "сорвал — у куста %u ягод его вида", got);
        check(got >= 2 && got <= 4, m);
        check(variantIn(mgr) == world::berryBushVariant(world::berryOf(ripeVariant), true),
              "куст обобран");
        const player::Player::Gathered g = pl.takeGathered();
        const auto* gest = reg.get<player::Gesture>(pl.entity());
        check(g.any && g.kind == FloraKind::BerryBush && gest && gest->reach > 0.9f,
              "сбор отмечен для звука, рука тянется");
        check(deltas.totalFloraMods() == 1, "правка в хранилище мира");
        look();
        pl.tryInteract(reg, mgr);
        check(pickups(berry) == got, "с обобранного второй раз ягод нет");

        // В сумку: сорванное падает у растения, а прицел достаёт дальше,
        // чем тянет подбор (MAGNET_RADIUS), — игрок шагает к кусту, и
        // подбор тянет упавшее к нему.
        if (auto* tf = reg.get<ecs::Transform>(pl.entity())) {
            const glm::vec3 c = glm::vec3(bush) + glm::vec3(0.5f, 0.f, 0.5f);
            glm::vec3 d = tf->position - c;
            d.y = 0.f;
            const glm::vec3 dir = glm::length(d) > 1e-3f ? glm::normalize(d) : glm::vec3(0.f, 0.f, -1.f);
            const glm::vec3 near{ c.x + dir.x * 1.2f, tf->position.y, c.z + dir.z * 1.2f };
            for (int i = 0; i < 60 * 4; ++i)
                items::updatePickups(mgr, reg, sim::one({ pl.entity(), near }), 1.f / 60.f);
        }
        std::snprintf(m, sizeof(m), "ягоды дошли до сумки (%u из %u)",
                      pl.inventory()->countOf(berry), got);
        check(pl.inventory()->countOf(berry) == got, m);

        // Срезать кинжалом: куста нет, палки — на земле, кинжал изношен.
        items::ItemStack dg;
        dg.itemId = items::ITEM_IRON_DAGGER;
        dg.count = 1;
        pl.inventory()->putStack(items::INV_HOTBAR_OFFSET + 2, dg);
        items::useItemFromSlot(reg, pl.entity(), items::INV_HOTBAR_OFFSET + 2);
        look();
        player::MineEvents ev;
        for (int i = 0; i < 60 * 5 && !ev.cut; ++i) ev = pl.mine(mgr, i == 0, true, 1.f / 60.f);
        check(ev.cut && ev.broke && !ev.branch, "кинжалом куст срезан, а не обломана ветка");
        check(variantIn(mgr) == world::FLORA_GONE, "куста нет");
        check(pickups(items::ITEM_STICK) == 2 && pickups(berry) == 0,
              "упали палки, ягод нет — куст был обобран");
        const auto* eq = reg.get<combat::EquippedWeapon>(pl.entity());
        check(eq && eq->wear == 1, "кинжал износился на один");
        check(deltas.totalFloraMods() == 1, "в хранилище — та же правка, теперь «срезан»");

        // Чанк перестроен из зерна и правок — куста по-прежнему нет.
        mgr.regenerateLoaded();
        check(waitChunk(mgr) && variantIn(mgr) == world::FLORA_GONE,
              "после перестройки чанка срезанный куст не вернулся");

        // Сохранение и загрузка в новый мир того же зерна.
        save::ByteWriter w;
        deltas.write(w);
        save::WorldDeltaStore loaded;
        save::ByteReader r(w.data());
        check(loaded.read(r), "правки прочитаны");
        world::ChunkManager mgr2(SEED, 1);
        loaded.attach(mgr2);
        check(waitChunk(mgr2) && variantIn(mgr2) == world::FLORA_GONE,
              "после сохранения и загрузки куста нет");

        // Отрастание: к пяти суткам (±10 %) — куст снова с ягодами.
        const f64 D = (f64)world::DayCycle::DAY_LENGTH_SEC;
        std::vector<save::FloraRegrowth> due;
        loaded.regrow(1000.0 + 4.4 * D, due);
        check(due.empty() && variantIn(mgr2) == world::FLORA_GONE, "четыре с лишним дня — ещё нет");
        loaded.regrow(1000.0 + 5.6 * D, due);
        for (const save::FloraRegrowth& rg : due)
            mgr2.restoreFlora(rg.wx, rg.y, rg.wz, (FloraKind)rg.kind, rg.variant);
        check(due.size() == 1 && variantIn(mgr2) == ripeVariant && loaded.totalFloraMods() == 0,
              "через пять суток куст вырос заново — с ягодами, правки нет");

        // ---- 6. Собранное — в рецептах, у торговцев и в поручениях ----
        {
            const crafting::Recipe* twine = nullptr;
            for (const auto* rc : crafting::recipes().findByOutput(items::ITEM_TWINE)) twine = rc;
            check(twine && twine->inputs.size() == 1 && twine->inputs[0].itemId == items::ITEM_FIBER,
                  "бечёвку вьют из волокна");
            ecs::Registry creg;
            player::Player cp;
            cp.init(creg, glm::vec3(0.f, 64.f, 0.f));
            cp.inventory()->addItem(items::ITEM_FIBER, 3);
            crafting::CraftContext ctx{};
            ctx.inventory = cp.inventory();
            check(twine && crafting::craft(ctx, *twine) == crafting::CraftStatus::Ok &&
                  cp.inventory()->countOf(items::ITEM_TWINE) == 1 &&
                  cp.inventory()->countOf(items::ITEM_FIBER) == 0,
                  "из трёх волокон — бечёвка, на ходу");
            bool bandage = false, flowerPotion = false, cloth = false;
            for (const auto* rc : crafting::recipes().findByOutput(items::ITEM_BANDAGE))
                for (const auto& in : rc->inputs) bandage |= in.itemId == items::ITEM_FLOWER_WHITE;
            for (const auto* rc : crafting::recipes().findByOutput(items::ITEM_POTION_HEALTH_SMALL))
                for (const auto& in : rc->inputs)
                    flowerPotion |= in.itemId == items::ITEM_FLOWER_RED &&
                                    rc->station == crafting::StationType::Alchemy;
            for (const auto* rc : crafting::recipes().findByOutput(items::ITEM_CLOTH))
                for (const auto& in : rc->inputs) cloth |= in.itemId == items::ITEM_TWINE;
            check(bandage && flowerPotion && cloth,
                  "повязка — с белым цветком, зелье — из красного у алхимика, ткань — из бечёвки");
            check(items::items().isFood(items::ITEM_BERRY_RED) &&
                  items::items().get(items::ITEM_BERRY_RED).restoreHealth > 0.f,
                  "ягоды — еда");

            auto deals = [](settlement::Profession p, u16 item) {
                const auto& d = settlement::professions().get(p).deals;
                return std::find(d.begin(), d.end(), item) != d.end();
            };
            check(deals(settlement::Profession::Innkeeper, items::ITEM_BERRY_BLUE) &&
                  deals(settlement::Profession::Healer, items::ITEM_FLOWER_VIOLET) &&
                  deals(settlement::Profession::Healer, items::ITEM_BANDAGE),
                  "трактирщик торгует ягодами, знахарь — цветами и повязками");

            // Поручения старосты: собранное — в малых, и цель считается
            // по сумке, как у блоков.
            quests::QuestGenOptions opts{};
            opts.giverPos = bush;
            opts.playerLevel = 1;
            opts.allowKill = false;
            opts.allowExplore = false;
            opts.allowCollect = true;
            opts.allowGather = true;
            u32 gather = 0, heavy = 0;
            ecs::Entity sample{};
            for (u64 sd = 1; sd <= 60; ++sd) {
                opts.seed = sd * 7919ull;
                const ecs::Entity qe = quests::generateQuest(reg, mgr, opts);
                const auto* q = reg.get<quests::Quest>(qe);
                if (!q || q->tmpl.targetItemId == items::ITEM_NONE) continue;
                ++gather;
                if (q->tmpl.difficulty > quests::QuestDifficulty::Easy) ++heavy;
                if (!sample.valid()) sample = qe;
            }
            std::snprintf(m, sizeof(m), "староста просит собранное (%u из 60), только в малых", gather);
            check(gather > 0 && heavy == 0, m);
            if (auto* q = reg.get<quests::Quest>(sample)) {
                check(quests::questTitle(*q).find(items::items().name(q->tmpl.targetItemId)) !=
                          std::string::npos,
                      "в названии — что собрать");
                q->state = quests::QuestState::Active;
                if (auto* log = pl.questLog()) log->activeQuests.push_back(sample);
                pl.inventory()->addItem(q->tmpl.targetItemId, (u16)q->tmpl.requiredCount);
                quests::syncCarriedProgress(reg, (u32)pl.entity());
                check(q->state == quests::QuestState::Completed,
                      "собранное в сумке — поручение выполнено");
            }
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Прочность и починка.
// ------------------------------------------------------------
void testDurabilityAndRepair() {
    group("прочность: износ, поломка, починка, сохранение");

    items::items();
    crafting::recipes();

    // У чего есть износ.
    check(items::items().wears(items::ITEM_IRON_SWORD) &&
          items::items().wears(items::ITEM_STONE_PICKAXE) &&
          items::items().wears(items::ITEM_HUNTING_BOW), "оружие и инструменты изнашиваются");
    check(!items::items().wears(items::ITEM_STONE) &&
          !items::items().wears(items::ITEM_BREAD) &&
          !items::items().wears(items::ITEM_RUNE_FLAME), "камень, хлеб и руна — нет");
    check(items::items().get(items::ITEM_IRON_PICKAXE).maxDurability >
          items::items().get(items::ITEM_STONE_PICKAXE).maxDurability &&
          items::items().get(items::ITEM_STONE_PICKAXE).maxDurability >
          items::items().get(items::ITEM_FLINT_PICKAXE).maxDurability,
          "железо служит дольше камня, камень — дольше кремня");

    // Износ и поломка.
    items::ItemStack s;
    s.itemId = items::ITEM_STONE_AXE; s.count = 1;
    const u16 maxD = s.def().maxDurability;
    check(!items::wearStack(s, (u16)(maxD - 1)) && !s.broken(), "почти до конца — ещё цел");
    check(items::wearStack(s) && s.broken(), "последний удар ломает");
    check(!items::wearStack(s), "сломанное второй раз не «ломается»");

    // Поношенное не складывается с новым.
    items::ItemStack a, b;
    a.itemId = b.itemId = items::ITEM_IRON_SWORD; a.count = b.count = 1; a.wear = 5;
    check(!a.canStackWith(b), "поношенное с новым не складывается");

    // Экипировка возит износ и не надевает сломанное.
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        auto* inv = pl.inventory();
        items::ItemStack sw;
        sw.itemId = items::ITEM_IRON_SWORD; sw.count = 1; sw.wear = 40;
        inv->putStack(items::INV_HOTBAR_OFFSET, sw);
        check(items::useItemFromSlot(reg, pl.entity(), items::INV_HOTBAR_OFFSET) ==
                  items::UseResult::Equipped, "меч надет");
        const auto* eq = reg.get<combat::EquippedWeapon>(pl.entity());
        check(eq && eq->wear == 40, "и износ приехал с ним в руку");
        items::ItemStack dg;
        dg.itemId = items::ITEM_IRON_DAGGER; dg.count = 1;
        inv->putStack(items::INV_HOTBAR_OFFSET + 1, dg);
        items::useItemFromSlot(reg, pl.entity(), items::INV_HOTBAR_OFFSET + 1);
        const i32 back = inv->findItem(items::ITEM_IRON_SWORD);
        check(back >= 0 && inv->at((u32)back).wear == 40, "снятый меч вернулся с тем же износом");
        inv->at((u32)back).wear = inv->at((u32)back).def().maxDurability;
        check(items::useItemFromSlot(reg, pl.entity(), (u32)back) == items::UseResult::Broken,
              "сломанный меч не надевается");

        // Починка: у наковальни, слитками, дешевле нового.
        crafting::CraftContext ctx{};
        ctx.inventory = inv;
        ctx.hand = reg.get<combat::EquippedWeapon>(pl.entity());
        const u16 cost = crafting::repairCost(items::ITEM_IRON_SWORD,
                                              inv->at((u32)back).wear);
        u16 recipeCost = 0;
        for (const auto* r : crafting::recipes().findByOutput(items::ITEM_IRON_SWORD))
            for (const auto& in : r->inputs)
                if (in.itemId == items::ITEM_IRON_INGOT) recipeCost = in.count;
        check(cost > 0 && cost < recipeCost, "полная починка дешевле нового меча");
        check(crafting::repair(ctx, back) == crafting::CraftStatus::MissingStation,
              "без наковальни не чинится");
        ctx.nearbyStation = crafting::StationType::Anvil;
        check(crafting::repair(ctx, back) == crafting::CraftStatus::MissingIngredients,
              "без слитков — тоже");
        inv->addItem(items::ITEM_IRON_INGOT, 5);
        std::vector<crafting::RepairOption> opts;
        crafting::gatherRepairs(ctx, opts);
        check(!opts.empty() && opts[0].status == crafting::CraftStatus::Ok,
              "в списке починки меч есть, и чинить можно");
        check(crafting::repair(ctx, back) == crafting::CraftStatus::Ok &&
              inv->at((u32)back).wear == 0, "у наковальни со слитками — починен");
        check(inv->countOf(items::ITEM_IRON_INGOT) == 5u - cost, "слитков ушло ровно по цене");

        // Оружие в руке чинится тоже.
        ctx.hand->wear = 30;
        check(crafting::repair(ctx, crafting::REPAIR_HAND) == crafting::CraftStatus::Ok &&
              ctx.hand->wear == 0, "и кинжал прямо в руке");

        // Кремнёвое — в поле, кремнём.
        items::ItemStack fh;
        fh.itemId = items::ITEM_FLINT_HATCHET; fh.count = 1; fh.wear = 50;
        inv->putStack(items::INV_HOTBAR_OFFSET + 5, fh);
        inv->addItem(items::ITEM_FLINT, 1);
        ctx.nearbyStation = crafting::StationType::None;
        check(crafting::repair(ctx, items::INV_HOTBAR_OFFSET + 5) == crafting::CraftStatus::Ok,
              "кремнёвый топорик чинится в поле кремнём");

        // Сохранение: износ переживает запись и чтение.
        inv->at(items::INV_HOTBAR_OFFSET + 5).wear = 17;
        ctx.hand->wear = 9;
        save::ByteWriter w;
        save::serializeInventory(w, reg, pl.entity());
        inv->at(items::INV_HOTBAR_OFFSET + 5).wear = 0;
        ctx.hand->wear = 0;
        save::ByteReader r(w.data());
        check(save::deserializeInventory(r, reg, pl.entity()), "сумка прочиталась");
        check(pl.inventory()->at(items::INV_HOTBAR_OFFSET + 5).wear == 17,
              "износ вещи в сумке сохранился");
        check(reg.get<combat::EquippedWeapon>(pl.entity())->wear == 9,
              "и износ оружия в руке");
    }

    // Ремесло с инструментом: доски тешут топором, и он тупится.
    {
        items::Inventory inv;
        crafting::CraftContext ctx{};
        ctx.inventory = &inv;
        const crafting::Recipe* planks = nullptr;
        for (const auto* r : crafting::recipes().findByOutput(items::ITEM_PLANK)) planks = r;
        check(planks && planks->tool == world::Tool::Axe, "доски требуют топора");
        if (planks) {
            inv.addItem(items::ITEM_WOOD, 2);
            check(crafting::canCraft(ctx, *planks) == crafting::CraftStatus::MissingTool,
                  "без топора — «нужен инструмент»");
            inv.addItem(items::ITEM_FLINT_HATCHET, 1);
            check(crafting::craft(ctx, *planks) == crafting::CraftStatus::Ok,
                  "с кремнёвым топориком — тешутся");
            const i32 h = inv.findItem(items::ITEM_FLINT_HATCHET);
            check(h >= 0 && inv.at((u32)h).wear == 1, "и топорик затупился на единицу");
        }
    }

    // Рецепты наравне (ROADMAP 3.5.9, ответ автора): застывшая лава
    // идёт за камень, кладка подземелья — за кирпич. Сперва тратится
    // сам камень, потом лава.
    {
        const items::ItemRegistry& R = items::items();
        check(R.get(items::ITEM_BASALT).craftAs == items::ITEM_STONE &&
              R.get(items::ITEM_DUNGEON_BRICK).craftAs == items::ITEM_BRICK &&
              R.get(items::ITEM_MOSSY_BRICK).craftAs == items::ITEM_BRICK &&
              R.get(items::ITEM_DRY_GRASS).craftAs == items::ITEM_NONE &&
              R.get(items::ITEM_STONE).craftAs == items::ITEM_NONE,
              "застывшая лава в рецептах — за камень, кладка — за кирпич, прочие — за себя");
        items::Inventory inv;
        crafting::CraftContext ctx{};
        ctx.inventory = &inv;
        const crafting::Recipe* pick = nullptr;
        for (const auto* r : crafting::recipes().findByOutput(items::ITEM_STONE_PICKAXE)) pick = r;
        check(pick != nullptr, "рецепт каменной кирки на месте");
        if (pick) {
            inv.addItem(items::ITEM_STICK, 2);
            inv.addItem(items::ITEM_BASALT, 2);
            check(crafting::canCraft(ctx, *pick) == crafting::CraftStatus::MissingIngredients,
                  "двух кусков лавы на кирку мало — счёт честный");
            inv.addItem(items::ITEM_STONE, 1);
            inv.addItem(items::ITEM_BASALT, 3);
            check(crafting::ingredientCount(inv, items::ITEM_STONE) == 6 &&
                  crafting::craft(ctx, *pick) == crafting::CraftStatus::Ok,
                  "каменная кирка — из камня с застывшей лавой");
            check(inv.countOf(items::ITEM_STONE) == 0 && inv.countOf(items::ITEM_BASALT) == 3 &&
                  inv.countOf(items::ITEM_STONE_PICKAXE) == 1,
                  "сперва ушёл сам камень, потом лава — ровно три куска");
            // Чем сделано, тем и чинят: каменная кирка чинится лавой.
            const i32 at = inv.findItem(items::ITEM_STONE_PICKAXE);
            if (at >= 0) inv.at((u32)at).wear = inv.at((u32)at).def().maxDurability / 2;
            const u16 cost = at >= 0 ? crafting::repairCost(items::ITEM_STONE_PICKAXE,
                                                            inv.at((u32)at).wear) : 0;
            check(at >= 0 && cost > 0 && crafting::repair(ctx, at) == crafting::CraftStatus::Ok &&
                  inv.at((u32)at).wear == 0 && inv.countOf(items::ITEM_BASALT) == 3u - cost,
                  "каменная кирка чинится застывшей лавой — по цене починки");
        }
        check(crafting::ingredientCount(inv, items::ITEM_NONE) == 0,
              "у пустого номера равных нет — сумка в счёт не идёт");
        // Подпись называет и замену, имя в ней — строчными.
        check(config::lowercase("Cooled Lava") == "cooled lava" &&
              config::lowercase("Застывшая Лава, Ёж") == "застывшая лава, ёж",
              "строчными — и латиница, и кириллица с ё");
        const std::string stoneLabel = crafting::ingredientLabel(items::ITEM_STONE);
        const std::string brickLabel = crafting::ingredientLabel(items::ITEM_BRICK);
        check(stoneLabel.find(R.name(items::ITEM_STONE)) == 0 &&
              stoneLabel.find(config::lowercase(R.name(items::ITEM_BASALT))) != std::string::npos &&
              brickLabel.find(config::lowercase(R.name(items::ITEM_DUNGEON_BRICK))) != std::string::npos &&
              brickLabel.find(config::lowercase(R.name(items::ITEM_MOSSY_BRICK))) != std::string::npos &&
              crafting::ingredientLabel(items::ITEM_WOOD) == R.name(items::ITEM_WOOD),
              "подпись ингредиента: «камень (или застывшая лава)», у дерева — просто имя");
        // Торговцы их не покупают: наравне — только в рецептах.
        bool traded = false;
        for (u32 p = 0; p < (u32)settlement::Profession::Count; ++p) {
            const settlement::ProfessionDef& d = settlement::professions().get((settlement::Profession)p);
            for (u16 id : { items::ITEM_BASALT, items::ITEM_DUNGEON_BRICK, items::ITEM_MOSSY_BRICK }) {
                traded = traded || std::find(d.deals.begin(), d.deals.end(), id) != d.deals.end() ||
                         std::find(d.buys.begin(), d.buys.end(), id) != d.buys.end();
                for (const auto& w : d.wares) traded = traded || w.itemId == id;
            }
        }
        check(!traded, "кладку и застывшую лаву торговцы не покупают и не продают");
    }

    // Трофей поношен.
    {
        bool worn = false;
        for (int i = 0; i < 400 && !worn; ++i) {
            std::vector<items::ItemStack> out;
            items::loot().get(mobs::MOB_GOBLIN).roll(out, 20.f, (u64)i);
            for (const auto& st : out)
                if (st.itemId == items::ITEM_IRON_DAGGER)
                    worn = st.wear > 0 && !st.broken();
        }
        check(worn, "кинжал с гоблина — поношенный, но целый");
    }
}

// ------------------------------------------------------------
// Способности получают, а не имеют с начала (решение автора 8 октября
// 2026, ROADMAP «Первые пять минут»): защита, парирование, финишер,
// рывок; кнопка — вместе со способностью.
// ------------------------------------------------------------
void testAbilitiesAreEarned() {
    group("способности: получают по ходу игры, кнопка — вместе с ними");

    world::blocks();
    items::items();
    jobs::gJobs.start(2);
    {
        world::ChunkManager world(0xAB11, 2);
        bool ready = loadUntilReady(world, { 8.f, 70.f, 8.f }, 8, 8);
        check(ready, "мир построен");
        if (!ready) { jobs::gJobs.stop(); return; }
        const i32 surf = world.generator().reliefHeight(8, 8) + 4;
        for (i32 z = -4; z <= 24; ++z)
            for (i32 x = -4; x <= 12; ++x) {
                world.setVoxel(x, surf - 1, z, world::STONE);
                for (i32 y = surf; y < surf + 3; ++y) world.setVoxel(x, y, z, world::AIR);
            }

        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(4.5f, (f32)surf, 4.5f));
        auto* ab = reg.get<progression::Abilities>(pl.entity());
        auto* st = reg.get<ecs::Stamina>(pl.entity());
        auto* g  = reg.get<combat::GuardState>(pl.entity());
        auto* rs = reg.get<combat::ResonanceState>(pl.entity());
        check(ab && st && g && rs, "у участника есть способности, защита и Резонанс");
        if (!ab || !st || !g || !rs) { jobs::gJobs.stop(); return; }
        check(ab->known == 0 && !ab->resonanceAwoken, "с начала — ни одной способности");

        auto step = [&](player::PlayerInput in, int n) {
            for (int i = 0; i < n; ++i) pl.update(world, in, 1.f / 60.f, 0.f, 0.f);
        };
        for (int i = 0; i < 60; ++i) step({}, 1);   // встать на ноги

        // ---- 1. Без способности действия нет — с любой кнопки ----
        player::PlayerInput dash; dash.dashPressed = true;
        st->current = st->max;
        const glm::vec3 p0 = pl.controller.state().position;
        step(dash, 1); step({}, 20);
        check(glm::length(pl.controller.state().position - p0) < 0.5f &&
              st->current >= st->max - 0.5f, "рывка нет, пока его не дали");

        player::PlayerInput guard; guard.blockHeld = true;
        step(guard, 5);
        check(!g->up, "защиты нет, пока её не дали");
        step({}, 30);

        // ---- 2. Защита — есть, парирования — нет, пока не научили ----
        check(ab->grant(progression::ABILITY_GUARD), "защита выдана впервые");
        check(!ab->grant(progression::ABILITY_GUARD), "второй раз — не впервые");
        check(ab->takeFresh() == progression::ABILITY_GUARD && ab->takeFresh() == 0,
              "о выданном говорят один раз");
        step(guard, 1);
        check(g->up && !g->parryReady(), "защита поднята, но отбить ещё не умеет");
        step({}, 30);
        ab->grant(progression::ABILITY_PARRY);
        step(guard, 1);
        check(g->up && g->parryReady(), "после урока — подъём даёт окно парирования");
        step({}, 30);

        // ---- 3. Резонанс: всплеск в первом бою, финишер — на пике ----
        // Шкала слышна (3.4.1, раздел 21): у всплеска, ступени и полной
        // шкалы — свои звуки, а не звук отбитого удара.
        audio::AudioEngine snd;   // без init(): поток не нужен
        audio::events().setEngine(&snd);
        rs->onHit(false);
        rs->onHit(false);
        step({}, 1);
        check(ab->resonanceAwoken && ab->takeAwakening() && !ab->takeAwakening(),
              "первая ступень Резонанса — всплеск, один раз");
        check(audio::events().lastSound() == audio::SOUND_RESONANCE_AWAKEN,
              "у всплеска — свой звук, не звук отбитого удара");
        check(!ab->has(progression::ABILITY_FINISHER), "после двух ударов финишера ещё нет");
        {
            const i32 was = rs->stack;
            for (int i = 0; i < 8 && rs->stack == was; ++i) rs->onHit(false);
            step({}, 1);
            check(rs->stack > was && !rs->finisherReady &&
                      audio::events().lastSound() == audio::SOUND_RESONANCE_STEP,
                  "новая ступень шкалы — тихий звон");
        }
        player::PlayerInput fin; fin.finisherInput = true;
        for (int i = 0; i < 12 && !rs->finisherReady; ++i) rs->onHit(false);
        check(rs->finisherReady, "шкала полна");
        step({}, 1);
        // Финишер открывает кузнец (3.4.1, фаза 4; ответ автора 24 октября
        // 2026): до его «Попробую» полная шкала только звенит, нажатие —
        // ничего.
        check(!ab->has(progression::ABILITY_FINISHER) &&
                  audio::events().lastSound() == audio::SOUND_RESONANCE_STEP,
              "до кузнеца полная шкала только звенит — финишера нет");
        step(fin, 1);
        check(rs->finisherReady, "и нажатие финишера ничего не тратит");
        // Кузнец объяснил (его разговор — testBlacksmithExplainsResonance).
        ab->grant(progression::ABILITY_FINISHER);
        check((ab->takeFresh() & progression::ABILITY_FINISHER) != 0, "финишер — от кузнеца");

        // Финишер тратит Резонанс самого участника: шкала пуста, второе
        // нажатие ничего не делает. И пробивает защиту — по делу, а не
        // по тексту исходника: перед участником разбойник, защита
        // поднята к нему.
        const glm::vec3 me = pl.controller.state().position;
        const ecs::Entity bandit = mobs::spawnMob(world, reg, mobs::MOB_BANDIT, me + glm::vec3(1.5f, 0.f, 0.f), 0);
        if (auto* bg = bandit.valid() ? reg.get<combat::GuardState>(bandit) : nullptr)
            bg->tick(1.f / 60.f, true, glm::vec3(-1.f, 0.f, 0.f));
        const auto* bgBefore = bandit.valid() ? reg.get<combat::GuardState>(bandit) : nullptr;
        check(bgBefore && bgBefore->up, "разбойник перед участником держит защиту");
        step(fin, 1);
        check(!rs->finisherReady && rs->value <= 0.f, "финишер потратил шкалу");
        // Самый первый — миг остановки на вершине замаха (3.4.1, фаза 5):
        // за обычный замах удара ещё нет, через FIRST_FINISHER_HOLD_S — есть.
        step({}, (int)(player::FINISHER_WINDUP_S * 60.f) + 2);
        check(!ab->firstFinisherDone && bandit.valid() && reg.get<combat::GuardState>(bandit) &&
                  reg.get<combat::GuardState>(bandit)->up,
              "первый финишер ждёт на вершине замаха — удара ещё нет");
        step({}, (int)(player::FIRST_FINISHER_HOLD_S * 60.f) + 2);
        const auto* bgAfter = bandit.valid() ? reg.get<combat::GuardState>(bandit) : nullptr;
        check(bgAfter && !bgAfter->up && bgAfter->pending == combat::GuardResult::Broken,
              "финишер пробивает поднятую защиту сразу — удар, который она не держит");
        check(ab->firstFinisherDone && ab->takeFirstRelease() && !ab->takeFirstRelease() &&
                  audio::events().lastSound() == audio::SOUND_RESONANCE_FIRST,
              "первый финишер — свой аккорд и одна строка «Сталь ответила»");
        audio::events().setEngine(nullptr);
        if (bandit.valid()) reg.destroy(bandit);
        const f32 cd = rs->finisherCooldown;
        step(fin, 1);
        check(!rs->finisherReady && rs->finisherCooldown <= cd,
              "второе нажатие — без финишера");

        // ---- 4. Сохранение: полученное остаётся, сказанное — нет ----
        ab->grant(progression::ABILITY_DASH);
        const u8 known = ab->known;
        save::ByteWriter w;
        save::serializePlayer(w, reg, pl.entity());
        *ab = progression::Abilities{};
        save::ByteReader r(w.data());
        check(save::deserializePlayer(r, reg, pl.entity()), "игрок прочитан обратно");
        ab = reg.get<progression::Abilities>(pl.entity());
        check(ab && ab->known == known && ab->resonanceAwoken && ab->firstFinisherDone &&
                  ab->fresh == 0 && !ab->awakeningFresh && !ab->firstReleaseFresh,
              "способности, всплеск и первый финишер пережили сохранение; повторно о них не говорят");
    }
    jobs::gJobs.stop();

    // ---- 5. Рывок — награда «Старой сторожевой башни» ----
    {
        bool found = false;
        for (u8 i = 0; i < quests::storyChapterCount(); ++i) {
            const quests::StoryChapter& c = quests::storyChapter(i);
            if (std::string(c.title) == "The old watchtower")
                found = c.rewards.ability == progression::ABILITY_DASH;
        }
        check(found, "глава «The old watchtower» даёт рывок");

        ecs::Registry reg;
        const ecs::Entity p = reg.create();
        reg.add(p, progression::Abilities{});
        quests::Quest q{};
        q.rewards.ability = progression::ABILITY_DASH;
        const quests::GrantedRewards a = quests::grantRewards(reg, (u32)p, q);
        const quests::GrantedRewards b = quests::grantRewards(reg, (u32)p, q);
        check(a.ability == progression::ABILITY_DASH && a.any() && b.ability == 0 &&
              reg.get<progression::Abilities>(p)->has(progression::ABILITY_DASH),
              "награда главы учит рывку; второй раз — не новость");
        check(progression::abilityById("dash") == progression::ABILITY_DASH &&
              progression::abilityById("fly") == 0, "способности в файлах — по имени");
    }

    // ---- 6. Кнопки — по способностям и руке ----
    {
        controls::PadNeeds none;
        bool innate = true;
        for (u32 s : { (u32)config::Btn_Attack, (u32)config::Btn_Jump, (u32)config::Btn_Break,
                       (u32)config::Btn_Interact, (u32)config::Btn_Camera })
            innate = innate && controls::padSlotNeeded(s, none, false);
        check(innate, "удар, прыжок, добыча, взаимодействие, камера — с начала");
        bool earned = true;
        for (u32 s : { (u32)config::Btn_Block, (u32)config::Btn_Finisher, (u32)config::Btn_Dash,
                       (u32)config::Btn_Place, (u32)config::Btn_UseItem })
            earned = earned && !controls::padSlotNeeded(s, none, false) &&
                     controls::padSlotNeeded(s, none, true);
        check(earned, "защиты, финишера, рывка и контекстных кнопок с начала нет; в редакторе раскладки — все");
        controls::PadNeeds all;
        all.abilities = progression::ABILITY_ALL;
        all.blockInHand = all.usableInHand = true;
        bool shown = true;
        for (u32 s = 0; s < config::Settings::BUTTON_SLOTS; ++s)
            shown = shown && controls::padSlotNeeded(s, all, false);
        check(shown, "получил всё и держит нужное — видны все кнопки");

        const u16 sword = items::ITEM_IRON_SWORD;
        const u16 stone = items::items().blockToItem(world::STONE);
        check(sword != items::ITEM_NONE && items::usableFromHand(sword) &&
              !items::usableFromHand(stone) && !items::usableFromHand(items::ITEM_NONE),
              "«предмет» — для оружия, а не для блока и пустой руки");
    }
}

// ------------------------------------------------------------
// Без финишера в первом бою (решение автора 8 октября 2026, ROADMAP
// «Первые пять минут»; находка проверяющего контрольной точки #173).
// В бою у деревни игрок дерётся голыми руками, и девяти ударов подряд
// хватает, чтобы шкала Резонанса дошла до предела: это всплеск, но не
// финишер. Финишер — новое наполнение после оружия от стража (с ним
// защита); полная шкала, оставшаяся с боя, его не даёт.
// ------------------------------------------------------------
void testNoFinisherInFirstFight() {
    group("Резонанс: в первом бою — всплеск, финишер — от кузнеца");

    world::blocks();
    items::items();
    jobs::gJobs.start(2);
    {
        world::ChunkManager world(0xF1F7, 2);
        i32 surf = 0;
        const bool ok = flatArena(world, surf);
        check(ok, "площадка построена");
        if (!ok) { jobs::gJobs.stop(); return; }

        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(4.5f, (f32)surf, 4.5f));
        auto* ab = reg.get<progression::Abilities>(pl.entity());
        auto* rs = reg.get<combat::ResonanceState>(pl.entity());
        check(ab && rs, "у участника есть способности и Резонанс");
        if (!ab || !rs) { jobs::gJobs.stop(); return; }

        auto step = [&](player::PlayerInput in, int n) {
            for (int i = 0; i < n; ++i) pl.update(world, in, 1.f / 60.f, 0.f, 0.f);
        };
        step({}, 60);   // встать на ноги
        player::PlayerInput fin; fin.finisherInput = true;

        // ---- Первый бой: голыми руками, девять ударов подряд ----
        for (int i = 0; i < 9; ++i) rs->onHit(false);
        step({}, 1);
        check(rs->finisherReady, "шкала дошла до предела ещё в первом бою");
        check(ab->resonanceAwoken, "первое проявление — всплеск — было");
        check(!ab->has(progression::ABILITY_FINISHER) &&
              !(ab->takeFresh() & progression::ABILITY_FINISHER),
              "финишера в первом бою нет, хоть шкала полна, и о нём не говорят");
        step(fin, 1);
        check(rs->finisherReady && rs->value >= combat::RESONANCE_MAX - 0.5f,
              "кнопкой финишера шкалу в первом бою не потратить");

        // ---- Страж отдал оружие, пока шкала ещё полна ----
        // В разговоре бой стоит, и шкала не тает: подарок стража
        // приходит при полной шкале с первого боя. Финишера она не даёт.
        ab->grant(progression::ABILITY_GUARD);
        ab->takeFresh();
        step({}, 1);
        check(!ab->has(progression::ABILITY_FINISHER),
              "полная шкала с первого боя финишера не даёт и после оружия от стража");

        // ---- Шкала растаяла и наполнилась снова — всё ещё только звон ----
        // Финишер открывает кузнец (3.4.1, фаза 4; ответ автора 24 октября
        // 2026), а не новое наполнение.
        step({}, 60 * 7);
        check(!rs->finisherReady && rs->value <= 0.f, "без ударов шкала растаяла");
        for (int i = 0; i < 9; ++i) rs->onHit(false);
        step({}, 1);
        check(rs->finisherReady && !ab->has(progression::ABILITY_FINISHER),
              "новое наполнение после оружия от стража финишера не даёт — его даёт кузнец");
        ab->grant(progression::ABILITY_FINISHER);   // «Попробую» у кузнеца
        step(fin, 1);
        check(!rs->finisherReady && rs->value <= 0.f, "после кузнеца финишер тратит шкалу");
    }
    jobs::gJobs.stop();

    // «Финишер готов» над шкалой — только тому, у кого финишер есть.
    const std::string hud = readSource("app/src/main/cpp/src/ui/ui_system_hud.cpp");
    const size_t a = hud.find("void UiSystem::drawResonanceBar(");
    const size_t b = a == std::string::npos ? a : hud.find("\n}\n", a);
    const std::string body = b == std::string::npos ? std::string() : hud.substr(a, b - a);
    check(body.find("Hud_FinisherReady") != std::string::npos &&
          body.find("ABILITY_FINISHER") != std::string::npos,
          "«Финишер готов» пишется только тому, у кого финишер есть");
}

// ------------------------------------------------------------
// Прицел от третьего лица — выше середины экрана (поручение автора 8
// октября 2026), и луч удара, добычи и установки идёт через него: то,
// что под прицелом, то и берут.
// ------------------------------------------------------------
void testThirdPersonCrosshairRaised() {
    group("прицел от третьего лица: выше середины, луч — через него");

    const f32 a70 = player::crosshairRaiseAngle(70.f);
    check(a70 > 0.08f && a70 < 0.14f, "при угле обзора 70° прицел выше взгляда на 5–8°");
    check(std::fabs(std::tan(a70) - player::CROSSHAIR_RAISE * std::tan(35.f * 0.01745329f)) < 1e-4f,
          "угол — ровно до поднятого прицела на экране");

    world::blocks();
    jobs::gJobs.start(1);
    // Мир загружен: незагруженное луч камеры считает твёрдым, и камера
    // упёрлась бы в него вплотную.
    // Ждать всю подгрузку вокруг, а не один чанк: камера на 10 м уходит
    // в соседний чанк (z < 0), и недогруженный остановил бы её на его
    // границе — 8,15 м вместо 10 (полный прогон fe56929d).
    world::ChunkManager world(0xC0571ull, 1);
    bool ready = loadUntilReady(world, { 8.f, 70.f, 8.f }, 8, 8);
    check(ready, "чанк сгенерирован");
    if (!ready) { jobs::gJobs.stop(); return; }
    const f32 top = (f32)world.generator().reliefHeight(8, 8) + 30.f;
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(8.5f, top, 8.5f));
        pl.thirdPersonDistance = 5.5f;
        pl.thirdPersonAimRaise = a70;

        for (const f32 pitch : { -0.6f, 0.f, 0.5f }) {
            const f32 yaw = 0.7f;
            pl.cameraMode = player::CameraMode::ThirdPerson;
            pl.update(world, player::PlayerInput{}, 1.f / 60.f, yaw, pitch);
            const glm::vec3 look = pl.lookDir(), aim = pl.aimDir();
            const f32 between = std::acos(std::clamp(glm::dot(look, aim), -1.f, 1.f));
            // Камера — на дальности позади точки на высоте thirdPersonHeight.
            const glm::vec3 feet = pl.controller.state().position;
            const glm::vec3 cam = feet + glm::vec3(0.f, pl.thirdPersonHeight, 0.f) -
                                  look * pl.thirdPersonDistance;
            const glm::vec3 off = pl.aimOrigin() - cam;
            const f32 miss = glm::length(off - aim * glm::dot(off, aim));
            char m[160];
            std::snprintf(m, sizeof(m),
                          "наклон %.1f: прицел выше взгляда на %.3f рад, луч из камеры мимо точки прицела на %.4f",
                          (double)pitch, (double)between, (double)miss);
            check(std::fabs(between - a70) < 1e-3f && miss < 1e-3f && aim.y > look.y, m);

            pl.cameraMode = player::CameraMode::FirstPerson;
            pl.update(world, player::PlayerInput{}, 1.f / 60.f, yaw, pitch);
            check(glm::length(pl.aimDir() - pl.lookDir()) < 1e-5f &&
                  glm::length(pl.aimOrigin() - pl.eyePosition()) < 1e-5f,
                  "от первого лица прицел — в середине, луч — из глаз");
        }
    }

    // Стена за спиной подтягивает камеру ближе — и луч прицела всё
    // равно идёт из неё: подъём считается от того, где камера стоит, а
    // не от того, где хотела бы стоять (находка проверяющего, 9 октября
    // 2026: подъём от 5.5 м уводил луч у стены на полметра выше прицела).
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(8.5f, top, 8.5f));
        pl.thirdPersonDistance = 5.5f;
        pl.thirdPersonAimRaise = a70;
        pl.cameraMode = player::CameraMode::ThirdPerson;
        const f32 yaw = 0.f, pitch = 0.f;
        // Стена в 2.5 м позади точки, через которую смотрит камера.
        const glm::vec3 pivot0 = glm::vec3(8.5f, top, 8.5f) +
                                 glm::vec3(0.f, pl.thirdPersonHeight, 0.f);
        const i32 wz = (i32)std::floor(pivot0.z - 2.5f);
        for (i32 y = (i32)pivot0.y - 4; y <= (i32)pivot0.y + 4; ++y)
            for (i32 x = 6; x <= 10; ++x) world.setVoxel(x, y, wz, world::STONE);

        pl.update(world, player::PlayerInput{}, 1.f / 60.f, yaw, pitch);
        render::Camera cam;
        cam.setTargetPosition(pl.controller.state().position);
        cam.setFirstPerson(false);
        cam.setThirdPersonDistance(pl.thirdPersonDistance);
        cam.setThirdPersonHeight(pl.thirdPersonHeight);
        cam.setYawPitch(yaw, pitch);
        cam.followTarget(world, pl.lookDir());
        const glm::vec3 pivot = pl.controller.state().position +
                                glm::vec3(0.f, pl.thirdPersonHeight, 0.f);
        const f32 dist = glm::length(cam.position() - pivot);
        const glm::vec3 off = pl.aimOrigin() - cam.position();
        const f32 miss = glm::length(off - pl.aimDir() * glm::dot(off, pl.aimDir()));
        char m[160];
        std::snprintf(m, sizeof(m),
                      "стена за спиной: камера в %.2f м вместо 5.5, луч прицела мимо камеры на %.4f м",
                      (double)dist, (double)miss);
        check(dist < 2.5f && miss < 1e-3f, m);

        // Стрела у стены: к стене — сразу, от неё — плавно, без хлопков
        // туда-сюда (поручение автора 13 октября 2026: камера от третьего
        // лица не дёргается). Стена ушла — за кадр камера отходит на
        // малую долю пути, за секунду — почти до места.
        {
            const f32 frame = 1.f / 144.f;
            cam.followTarget(world, cam.forward(), frame);
            const f32 atWall = glm::length(cam.position() - pivot);
            for (i32 y = (i32)pivot0.y - 4; y <= (i32)pivot0.y + 4; ++y)
                for (i32 x = 6; x <= 10; ++x) world.setVoxel(x, y, wz, world::AIR);
            cam.followTarget(world, cam.forward(), frame);
            const f32 oneFrame = glm::length(cam.position() - pivot);
            for (int i = 0; i < 144; ++i) cam.followTarget(world, cam.forward(), frame);
            const f32 oneSecond = glm::length(cam.position() - pivot);
            std::snprintf(m, sizeof(m), "стена ушла: камера %.2f → за кадр %.2f → за секунду %.2f м",
                          (double)atWall, (double)oneFrame, (double)oneSecond);
            check(oneFrame > atWall && oneFrame < atWall + 0.3f && oneSecond > 5.4f, m);
            // Стена вернулась — сразу к ней, без плавного въезда в камень.
            for (i32 y = (i32)pivot0.y - 4; y <= (i32)pivot0.y + 4; ++y)
                for (i32 x = 6; x <= 10; ++x) world.setVoxel(x, y, wz, world::STONE);
            cam.followTarget(world, cam.forward(), frame);
            check(glm::length(cam.position() - pivot) < 2.5f, "стена вернулась — камера сразу у неё");
            // Первое лицо и обратно — сразу на место (F5 — мгновенно).
            for (i32 y = (i32)pivot0.y - 4; y <= (i32)pivot0.y + 4; ++y)
                for (i32 x = 6; x <= 10; ++x) world.setVoxel(x, y, wz, world::AIR);
            cam.setFirstPerson(true);
            cam.followTarget(world, cam.forward(), frame);
            cam.setFirstPerson(false);
            cam.followTarget(world, cam.forward(), frame);
            check(std::fabs(glm::length(cam.position() - pivot) - 5.5f) < 0.05f,
                  "из первого лица в третье — сразу на свою дальность");

            // Приблизили колесом с 10 м до 3, а между ними стена: стрела
            // ещё длиннее новой дальности, и луч обязан видеть стену и
            // там — иначе камера на полсекунды въезжала в неё.
            cam.setFirstPerson(true);
            cam.followTarget(world, cam.forward(), frame);
            cam.setFirstPerson(false);
            cam.setThirdPersonDistance(10.f);
            cam.followTarget(world, cam.forward(), frame);
            const f32 far = glm::length(cam.position() - pivot);
            const i32 wz6 = (i32)std::floor(pivot0.z - 6.f);
            for (i32 y = (i32)pivot0.y - 4; y <= (i32)pivot0.y + 4; ++y)
                for (i32 x = 6; x <= 10; ++x) world.setVoxel(x, y, wz6, world::STONE);
            const f32 clear = physics::cameraBoom(world, pivot, -cam.forward(), 10.f);
            cam.setThirdPersonDistance(3.f);
            cam.followTarget(world, cam.forward(), frame);
            const f32 zoomed = glm::length(cam.position() - pivot);
            std::snprintf(m, sizeof(m), "приблизили 10 → 3 м при стене в %.2f м: камера %.2f → %.2f м",
                          (double)clear, (double)far, (double)zoomed);
            check(far > 9.9f && clear < 6.f && zoomed <= clear + 1e-3f, m);
            for (i32 y = (i32)pivot0.y - 4; y <= (i32)pivot0.y + 4; ++y)
                for (i32 x = 6; x <= 10; ++x) world.setVoxel(x, y, wz6, world::AIR);
            cam.setThirdPersonDistance(pl.thirdPersonDistance);

            // Прицел поднят по стреле, на которой камера стоит (команда
            // участника), а не по той, что хотела бы быть.
            player::PlayerInput in;
            in.cameraBoom = 2.f;
            pl.update(world, in, 1.f / 60.f, yaw, pitch);
            // Игрок за такт сместился (падает): опорная точка — после него.
            const glm::vec3 pivot2 = pl.controller.state().position +
                                     glm::vec3(0.f, pl.thirdPersonHeight, 0.f);
            const glm::vec3 at = pivot2 - pl.lookDir() * 2.f;
            const glm::vec3 o2 = pl.aimOrigin() - at;
            const f32 miss2 = glm::length(o2 - pl.aimDir() * glm::dot(o2, pl.aimDir()));
            std::snprintf(m, sizeof(m), "камера на стреле 2 м: луч прицела мимо неё на %.4f м",
                          (double)miss2);
            check(miss2 < 1e-3f, m);
        }
        const std::string ch = readSource("app/src/main/cpp/src/render/camera.h");
        check(ch.find("physics::cameraBoom(") != std::string::npos,
              "камера встаёт по тому же правилу, по которому поднят прицел");
    }

    // Взгляд почти отвесно вниз — под прицелом блок под ногами, и в
    // прыжке блок встаёт в клетку под телом (автор, 13 октября 2026:
    // блок себе под ноги было не поставить). Площадка — в воздухе над
    // миром: луч видит только её.
    {
        const i32 fy = (i32)top + 10;
        for (i32 z = 5; z <= 11; ++z)
            for (i32 x = 5; x <= 11; ++x) world.setVoxel(x, fy, z, world::STONE);
        const glm::vec3 stand{ 8.5f, (f32)fy + 1.f, 8.5f };
        const f32 yaw = 0.7f;
        for (const bool third : { true, false }) {
            ecs::Registry reg;
            player::Player pl;
            pl.init(reg, stand);
            pl.thirdPersonDistance = 5.5f;
            pl.thirdPersonAimRaise = a70;
            pl.cameraMode = third ? player::CameraMode::ThirdPerson : player::CameraMode::FirstPerson;
            const char* who = third ? "от третьего лица" : "от первого лица";
            char m[220];

            if (third) {
                // Выше AIM_DOWN_FROM подъём целый — и на экране тоже.
                pl.update(world, player::PlayerInput{}, 1.f / 60.f, yaw, -1.0f);
                const f32 full = std::acos(std::clamp(glm::dot(pl.lookDir(), pl.aimDir()), -1.f, 1.f));
                const physics::RayHit ahead = pl.targetBlock(world);
                std::snprintf(m, sizeof(m),
                              "наклон −1,0: прицел выше взгляда на %.3f рад, на экране — %.3f; "
                              "луч упал в (%d, %d, %d) — перед героем, не под ноги",
                              (double)full, (double)pl.crosshairRaiseNow(),
                              ahead.block.x, ahead.block.y, ahead.block.z);
                check(std::fabs(full - a70) < 1e-3f &&
                      std::fabs(pl.crosshairRaiseNow() - player::CROSSHAIR_RAISE) < 1e-5f &&
                      ahead.hit && ahead.block != glm::ivec3(8, fy, 8), m);

                // Посередине схода — подъём меньше, прицел ниже, и луч
                // по-прежнему идёт из камеры через прицел.
                const f32 mid = 0.5f * (player::AIM_DOWN_FROM + player::AIM_DOWN_FULL);
                pl.update(world, player::PlayerInput{}, 1.f / 60.f, yaw, mid);
                const f32 part = std::acos(std::clamp(glm::dot(pl.lookDir(), pl.aimDir()), -1.f, 1.f));
                const glm::vec3 feet = pl.controller.state().position;
                const glm::vec3 cam = feet + glm::vec3(0.f, pl.thirdPersonHeight, 0.f) -
                                      pl.lookDir() * pl.thirdPersonDistance;
                const glm::vec3 off = pl.aimOrigin() - cam;
                const f32 miss = glm::length(off - pl.aimDir() * glm::dot(off, pl.aimDir()));
                const f32 r = pl.crosshairRaiseNow();
                std::snprintf(m, sizeof(m),
                              "наклон %.3f: подъём %.3f из %.3f, прицел на экране %.3f из %.3f, "
                              "луч мимо камеры на %.4f",
                              (double)mid, (double)part, (double)a70, (double)r,
                              (double)player::CROSSHAIR_RAISE, (double)miss);
                check(part > 0.01f && part < a70 - 0.01f && miss < 1e-3f &&
                      std::fabs(r - player::CROSSHAIR_RAISE * std::tan(part) / std::tan(a70)) < 1e-4f,
                      m);
            }

            pl.update(world, player::PlayerInput{}, 1.f / 60.f, yaw, -1.5f);
            const physics::RayHit under = pl.targetBlock(world);
            std::snprintf(m, sizeof(m),
                          "%s, взгляд вниз: под прицелом (%d, %d, %d) грань (%d, %d, %d) — "
                          "ждали (8, %d, 8) сверху",
                          who, under.block.x, under.block.y, under.block.z,
                          under.normal.x, under.normal.y, under.normal.z, fy);
            check(under.hit && under.block == glm::ivec3(8, fy, 8) &&
                  under.normal == glm::ivec3(0, 1, 0), m);
            if (third)
                check(pl.crosshairRaiseNow() == 0.f &&
                      glm::length(pl.aimDir() - pl.lookDir()) < 1e-5f,
                      "от третьего лица отвесно вниз прицел — в середине экрана, луч — взгляд камеры");

            std::snprintf(m, sizeof(m), "%s стоя блок под себя не встаёт — он задел бы тело", who);
            check(!pl.tryPlaceBlock(world, world::STONE) &&
                  world.getVoxel(8, fy + 1, 8) == world::AIR, m);

            // В прыжке ноги выше клетки — блок встаёт в клетку под телом.
            pl.controller.setPosition(stand + glm::vec3(0.f, 1.2f, 0.f));
            pl.update(world, player::PlayerInput{}, 1.f / 60.f, yaw, -1.5f);
            std::snprintf(m, sizeof(m), "%s в прыжке блок встал в клетку под телом", who);
            check(pl.tryPlaceBlock(world, world::STONE) &&
                  world.getVoxel(8, fy + 1, 8) == world::STONE, m);
            world.setVoxel(8, fy + 1, 8, world::AIR);
        }
        for (i32 z = 5; z <= 11; ++z)
            for (i32 x = 5; x <= 11; ++x) world.setVoxel(x, fy, z, world::AIR);
    }
    jobs::gJobs.stop();

    const std::string hud = readSource("app/src/main/cpp/src/ui/ui_system_hud.cpp");
    const std::string mc = readSource("app/src/main/cpp/src/main.cpp");
    check(hud.find("player.crosshairRaiseNow()") != std::string::npos &&
          mc.find("crosshairRaiseAngle(cam.fov())") != std::string::npos &&
          mc.find("followTarget(*session_->world, cam.forward(), dt)") != std::string::npos &&
          mc.find("c.cameraBoom = render ? render->camera().thirdPersonBoom() : -1.f;") != std::string::npos,
          "прицел рисуется поднятым; камера смотрит взглядом кадра, а не прицелом и не тактом; "
          "стрела камеры — в команде участника");
}

// ------------------------------------------------------------
// Замах финишера отменяют смерть и разговор (проверяющий PR #197):
// прежде удар срывался у колодца на первом живом такте, поза держалась
// всю смерть, а после разговора удар бил рядом с жителем.
// ------------------------------------------------------------
void testFinisherWindupCancels() {
    group("финишер: смерть и разговор отменяют замах");

    world::blocks();
    items::items();
    world::ChunkManager wd(0xF1A66ull, 1);
    for (int mode = 0; mode < 2; ++mode) {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.5f, 80.f, 0.5f));
        auto* hp = reg.get<ecs::Health>(pl.entity());
        auto* ab = reg.get<progression::Abilities>(pl.entity());
        auto* rs = reg.get<combat::ResonanceState>(pl.entity());
        check(hp && ab && rs, "у игрока есть здоровье, способности и шкала");
        if (!hp || !ab || !rs) return;
        ab->grant(progression::ABILITY_FINISHER);
        pl.update(wd, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
        for (int i = 0; i < 12 && !rs->finisherReady; ++i) rs->onHit(false);
        player::PlayerInput fin;
        fin.finisherInput = true;
        pl.update(wd, fin, 1.f / 60.f, 0.f, 0.f);
        const auto* g = reg.get<player::Gesture>(pl.entity());
        check(g && g->finisher > 0.9f && !pl.pendingMusicDuck, "нажатие — замах, удара ещё нет");

        if (mode == 0) {
            hp->current = 0.f;
            pl.update(wd, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
            check(pl.dead && g && g->finisher == 0.f, "смерть в замахе — поза снята");
            bool struck = false;
            for (int i = 0; i < 60 * 30 && pl.dead; ++i) {
                pl.update(wd, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
                struck = struck || pl.pendingMusicDuck;
            }
            for (int i = 0; i < 30; ++i) {
                pl.update(wd, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
                struck = struck || pl.pendingMusicDuck;
            }
            check(!pl.dead && !struck, "вернулся к колодцу — удар не сорвался");
        } else {
            npc::ActiveDialogue d;
            d.active = true;
            d.playerEntity = pl.entity().id;
            reg.add(pl.entity(), d);
            pl.update(wd, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
            check(g && g->finisher == 0.f, "разговор в замахе — поза снята");
            reg.get<npc::ActiveDialogue>(pl.entity())->active = false;
            bool struck = false;
            for (int i = 0; i < 30; ++i) {
                pl.update(wd, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
                struck = struck || pl.pendingMusicDuck;
            }
            check(!struck, "после разговора удар не бьёт");
        }
    }
}

// ------------------------------------------------------------
// Очки навыков — от уровня (аудит связности; решение автора
// 18 октября 2026): прежде их не начислял никто, и дерево навыков с
// заклинаниями и мастером ремесла было недоступно.
// ------------------------------------------------------------
void testSkillPointsFromLevel() {
    group("навыки: очко за уровень, и за уже набранные");
    world::blocks();
    items::items();
    char m[160];
    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.5f, 80.f, 0.5f));
    auto* prog = reg.get<progression::Progression>(pl.entity());
    auto* tree = reg.get<progression::SkillTree>(pl.entity());
    check(prog && tree, "у игрока есть уровень и дерево навыков");
    if (!prog || !tree) return;
    progression::tickProgression(reg, 1.f / 60.f);
    check(tree->unspentPoints == 0 && tree->totalPointsEarned == 0, "на первом уровне очков нет");

    // Уровни, набранные до починки (как из старого сохранения), — очки
    // приходят с первым тактом.
    // Производные пересчитываются этим же тактом: иначе рост здоровья от
    // уровня спрятался бы в проверку «Стойкости» ниже.
    prog->level = 4;
    prog->derivedDirty = true;
    progression::tickProgression(reg, 1.f / 60.f);
    check(!prog->derivedDirty, "производные четвёртого уровня посчитаны");
    check(tree->totalPointsEarned == 3 * progression::SKILL_POINTS_PER_LEVEL &&
              tree->unspentPoints == tree->totalPointsEarned,
          "четвёртый уровень — три очка, все свободны");

    // Вложил — свободных меньше, и такт их не возвращает; выученное
    // действует сразу (проверка починок: производные не пересчитывались
    // до следующего уровня).
    const f32 hpBefore = prog->derived.maxHealth;
    const bool unlocked = tree->unlock(progression::SkillNodeId::Str_Toughness);
    const i32 after = tree->unspentPoints;
    progression::tickProgression(reg, 1.f / 60.f);
    check(unlocked && after < 3 && tree->unspentPoints == after, "вложенное очко не возвращается тактом");
    std::snprintf(m, sizeof(m), "«Стойкость»: здоровье %.0f → %.0f", (double)hpBefore,
                  (double)prog->derived.maxHealth);
    check(prog->derived.maxHealth > hpBefore + 1.f, m);

    // Новый уровень — ещё очко.
    u32 gained = 0;
    prog->addXP(progression::xpTotalForLevel(prog->level + 1) - prog->xp, gained);
    progression::tickProgression(reg, 1.f / 60.f);
    check(gained == 1 && tree->unspentPoints == after + progression::SKILL_POINTS_PER_LEVEL,
          "новый уровень — новое очко");
}

// ------------------------------------------------------------
// Ничто не ломается без следа (аудит связности, §3.8): что добыл, то
// и поставишь (решение 17 октября 2026) — солома, фонарь, стекло и
// мелкие вещи интерьеров (решение автора 22 октября 2026) отдают себя.
// Прежде они ломались без следа. Материал вместо блока — по задумке:
// с кроны — листья и ветки, ствол и мебель — древесина, очаг — камень,
// решётка — железо, кости — кость, щебень — кремень (also_from).
// ------------------------------------------------------------
void testEveryBlockGivesItself() {
    group("ничто не ломается без следа; предмет-блок ставит тот же блок");
    world::blocks();
    items::items();
    std::string nothing, other;
    u32 checked = 0;
    for (u16 b = 1; b < world::BLOCK_COUNT; ++b) {
        if (b == world::WATER || b == world::LAVA) continue;
        // Ломается ли хоть чем-нибудь: руками или лучшим инструментом.
        bool breaks = items::harvestSeconds(b, items::ITEM_NONE) >= 0.f;
        for (u16 t = 1; t < items::ITEM_MAX_DEFS && !breaks; ++t)
            if (items::items().get(t).name && items::items().isTool(t))
                breaks = items::harvestSeconds(b, t) >= 0.f;
        if (!breaks) continue;
        // Паутина — сторожевая нить: рвётся и ничего не даёт (своё
        // выражение, не нить соседних игр; ROADMAP/Защита проекта).
        if (b == world::PROP_COBWEB) continue;
        ++checked;
        std::vector<items::ItemStack> out;
        items::harvestDrops(b, 1, out, 0x51DEull + b);
        const char* name = world::blocks().get(b).name;
        if (out.empty() || out[0].itemId == items::ITEM_NONE) {
            nothing += nothing.empty() ? name : std::string(", ") + name;
            continue;
        }
        const items::ItemDef& d = items::items().get(out[0].itemId);
        if (d.category == items::ItemCategory::Block && d.payload.blockId != b &&
            b != world::TRUNK && b != world::CACTUS_CORE && !world::isPropBlock(b))
            other += other.empty() ? name : std::string(", ") + name;
    }
    char m[400];
    std::snprintf(m, sizeof(m), "ломаемых блоков %u; без следа: %.300s", checked,
                  nothing.empty() ? "нет" : nothing.c_str());
    check(checked > 40 && nothing.empty(), m);
    std::snprintf(m, sizeof(m), "ставят чужой блок: %.300s", other.empty() ? "нет" : other.c_str());
    check(other.empty(), m);
    const auto& r = items::items();
    check(r.blockToItem(world::THATCH) == items::ITEM_THATCH &&
              r.blockToItem(world::LANTERN) == items::ITEM_LANTERN &&
              r.blockToItem(world::GLASS) == items::ITEM_GLASS &&
              r.blockToItem(world::PROP_CANDLE) == items::ITEM_PROP_CANDLE &&
              r.blockToItem(world::PROP_COBWEB) == items::ITEM_NONE &&
              r.blockToItem(world::PROP_TABLE) == items::ITEM_WOOD,
          "солома, фонарь, стекло и мелкие вещи — свои предметы; стол — древесина; паутина — ничего");
}
