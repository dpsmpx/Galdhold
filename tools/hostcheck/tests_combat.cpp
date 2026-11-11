// ============================================================
// tools/hostcheck/tests_combat.cpp — проверки Galdhold,
// бой: атаки, оружие, удары, защита, боссы, заклинания.
//
// Общее — tests_common.h, порядок запуска — tests_main.cpp.
// ============================================================
#include "tests_common.h"
#include "world/dungeon.h"
#include "mobs/boss_profile.h"
#include "content/identity.h"

// ------------------------------------------------------------
// Фазы боя с боссом
// ------------------------------------------------------------
void testBossPhases() {
    group("mobs::bossPhaseFor");

    check(mobs::bossPhaseFor(1.0f, 3) == 0, "полное здоровье — первая фаза");
    check(mobs::bossPhaseFor(0.9f, 3) == 0, "выше 2/3 — всё ещё первая");
    check(mobs::bossPhaseFor(0.5f, 3) == 1, "между 1/3 и 2/3 — вторая");
    check(mobs::bossPhaseFor(0.2f, 3) == 2, "ниже 1/3 — последняя");
    check(mobs::bossPhaseFor(0.0f, 3) == 2, "ноль здоровья — последняя фаза");
    check(mobs::bossPhaseFor(0.5f, 1) == 0, "у обычного моба фаза всегда нулевая");
    check(mobs::bossPhaseFor(0.6f, 2) == 0, "две фазы: выше половины — первая");
    check(mobs::bossPhaseFor(0.4f, 2) == 1, "две фазы: ниже половины — вторая");

    // Фаза не может уменьшаться при падении здоровья.
    u8 prev = 0;
    bool monotonic = true;
    for (int i = 100; i >= 0; --i) {
        const u8 p = mobs::bossPhaseFor((f32)i / 100.f, 3);
        if (p < prev) monotonic = false;
        prev = p;
    }
    check(monotonic, "фаза только растёт по мере потери здоровья");

    const auto& warden = mobs::mobRegistry().get(mobs::MOB_BOSS_WARDEN);
    check(warden.isBoss && warden.phaseCount == 3, "Каменный Страж — босс с тремя фазами");
    check(warden.slamRadius > 0.f, "у Стража есть удар по площади");

    // Босса ставит только updateBosses. Раньше это проверялось по полю
    // spawnWeight == 0 — но вес спавна не читал никто, а отсекал
    // боссов от обычного спавна отдельный `if (def.isBoss) continue;`.
    // Проверка сверяла поле, к которому спавнер не обращается.
    {
        const std::string src =
            readSource("app/src/main/cpp/src/mobs/spawner.cpp");
        check(!src.empty() && src.find("if (def.isBoss) continue;")
                              != std::string::npos,
              "обычный спавн пропускает боссов");
    }

    const auto& hollow = mobs::mobRegistry().get(mobs::MOB_BOSS_HOLLOW);
    // Три фазы — встреча среза (ROADMAP 3.2.10): серия, таран в
    // колонны, с третьей — обвал.
    check(hollow.isBoss && hollow.phaseCount == 3, "Полый Владыка — босс с тремя фазами");
    check(hollow.series >= 2 && hollow.style.role == mobs::CombatRole::Charger &&
          hollow.rockPhase == 3 && hollow.rockDamage > 0.f,
          "у Владыки серия, таран и обвал с третьей фазы");
    check(hollow.enrageMult > 1.f, "на последней фазе босс усиливается");
}

// ------------------------------------------------------------
// Встреча с Полым Владыкой (ROADMAP 3.2.10, С2): таран рушит колонну
// зала, с третьей фазы — обвал по меткам. Прежде любой бой с боссом
// был «сбить полоску»: фазы меняли только числа.
void testHollowEncounter() {
    group("встреча с Полым Владыкой: колонна рушится под тараном, обвал по меткам, павший — лава остывает");
    world::blocks();
    items::items();
    mobs::mobRegistry();
    char m[200];
    const mobs::MobDef& def = mobs::mobRegistry().get(mobs::MOB_BOSS_HOLLOW);

    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    constexpr u64 SEED = 0x4011Cull;
    world::ChunkManager mgr(SEED, 2);
    world::DungeonSite site;
    for (i32 r = 0; r < 12 && !site.exists; ++r)
        for (i32 a = -r; a <= r && !site.exists; ++a)
            for (i32 b = -r; b <= r && !site.exists; ++b)
                if (std::max(std::abs(a), std::abs(b)) == r) site = world::dungeonAt(a, b, SEED, mgr.generator());
    check(site.exists, "подземелье для встречи нашлось");
    if (!site.exists) { jobs::gJobs.stop(); return; }
    const glm::vec3 mid{ (f32)site.center.x + 0.5f, (f32)site.center.y, (f32)site.center.z + 0.5f };
    bool ready = loadUntilReady(mgr, mid, site.center.x, site.center.z);
    check(ready, "зал построен");
    if (!ready) { jobs::gJobs.stop(); return; }
    const world::DungeonLayout L = world::dungeonLayout(site.center.x, site.center.z, site.seed);

    mobs::BossFight bf;
    bf.hall = { site.center.x, site.center.z };
    bf.floorY = site.center.y;
    bf.siteSeed = site.seed;
    bf.layout = true;

    // ---- 1. Таран рушит колонну, вторая попытка — нет ----
    check(L.pillarCount >= 3, "в зале три-четыре колонны");
    if (L.pillarCount > 0) {
        const glm::ivec2 c = L.pillars[0];
        const glm::vec3 hit{ (f32)c.x + 0.5f, (f32)L.floorY + 1.f, (f32)c.y + 0.5f };
        check(world::blocks().get(mgr.getVoxel(c.x, L.floorY + 4, c.y)).isSolid, "колонна стоит");
        const bool broke = mobs::breakArenaPillar(mgr, bf, hit);
        const bool again = mobs::breakArenaPillar(mgr, bf, hit);
        std::snprintf(m, sizeof(m), "рухнула %d, второй раз %d, рухнувших %u", broke, again, bf.pillarsDown);
        check(broke && !again && bf.pillarsDown == 1, m);
        check(mgr.getVoxel(c.x, L.floorY + 4, c.y) == world::AIR &&
              mgr.getVoxel(c.x + 1, L.floorY + 2, c.y + 1) == world::AIR &&
              mgr.getVoxel(c.x, L.floorY, c.y) == world::GRAVEL,
              "от колонны — щебень у основания, выше — пусто");
        // Мимо колонны — ничего не рушит.
        check(!mobs::breakArenaPillar(mgr, bf, mid + glm::vec3(0.f, 1.f, 0.f)),
              "посреди зала колонн нет — рушить нечего");
    }

    // ---- 2. Обвал: с третьей фазы, первая метка — под целью ----
    auto makeBoss = [&](ecs::Registry& reg, f32 healthFrac) {
        const ecs::Entity e = reg.create();
        reg.add(e, ecs::Transform{ mid });
        reg.add(e, ecs::Health{ def.maxHealth * healthFrac, def.maxHealth, 0.f, 0.f });
        mobs::MobTag tag;
        tag.id = mobs::MOB_BOSS_HOLLOW;
        reg.add(e, tag);
        reg.add(e, mobs::MobAI{});
        reg.add(e, bf);
        return e;
    };
    auto makeTarget = [&](ecs::Registry& reg, const glm::vec3& at) {
        const ecs::Entity t = reg.create();
        reg.add(t, ecs::Transform{ at });
        reg.add(t, ecs::Health{ 500.f, 500.f, 0.f, 0.f });
        reg.add(t, ecs::Collider{ glm::vec3(0.3f, 0.9f, 0.3f) });
        reg.add(t, combat::Combatant{});
        reg.add(t, combat::StatusEffects{});
        return t;
    };
    const glm::vec3 spot = mid + glm::vec3(-3.f, 0.f, 2.f);
    {
        ecs::Registry reg;
        const ecs::Entity boss = makeBoss(reg, 0.9f);
        const ecs::Entity t = makeTarget(reg, spot);
        const sim::ParticipantView pv{ t, spot };
        for (i32 i = 0; i < 60; ++i) mobs::tickBossEncounter(nextTick(reg), sim::one(pv), boss, 0.1f, t, spot);
        u32 marks = 0;
        for (const auto& r : reg.get<mobs::BossFight>(boss)->rocks) marks += r.timer >= 0.f;
        check(marks == 0 && reg.get<ecs::Health>(t)->current == 500.f, "в первой фазе обвала нет");
    }
    auto rockRun = [&](std::vector<glm::vec3>& out, f32& hurt) {
        ecs::Registry reg;
        const ecs::Entity boss = makeBoss(reg, 0.2f);
        const ecs::Entity t = makeTarget(reg, spot);
        const sim::ParticipantView pv{ t, spot };
        mobs::tickBossEncounter(nextTick(reg), sim::one(pv), boss, 0.05f, t, spot);
        out.clear();
        for (const auto& r : reg.get<mobs::BossFight>(boss)->rocks)
            if (r.timer >= 0.f) out.push_back(r.at);
        for (f32 time = 0.f; time < def.rockWarn + 0.2f; time += 0.05f)
            mobs::tickBossEncounter(nextTick(reg), sim::one(pv), boss, 0.05f, t, spot);
        hurt = 500.f - reg.get<ecs::Health>(t)->current;
        return reg.get<mobs::MobAI>(boss)->bossPhase;
    };
    std::vector<glm::vec3> a, b;
    f32 hurtA = 0.f, hurtB = 0.f;
    const u8 phase = rockRun(a, hurtA);
    rockRun(b, hurtB);
    bool inHall = true, sameRun = a.size() == b.size();
    for (usize i = 0; i < a.size(); ++i) {
        inHall &= std::fabs(a[i].x - mid.x) <= (f32)world::DUNGEON_HALL_HALF &&
                  std::fabs(a[i].z - mid.z) <= (f32)world::DUNGEON_HALL_HALF;
        if (sameRun) sameRun = glm::length(a[i] - b[i]) < 1e-4f;
    }
    std::snprintf(m, sizeof(m), "третья фаза (%u): меток %zu, первая под целью %d, в зале %d, "
                  "камень снял %.0f", (unsigned)phase + 1, a.size(),
                  !a.empty() && glm::length(glm::vec2(a[0].x - spot.x, a[0].z - spot.z)) < 1e-3f,
                  inHall, (double)hurtA);
    check(phase == 2 && a.size() == def.rockCount && !a.empty() &&
          glm::length(glm::vec2(a[0].x - spot.x, a[0].z - spot.z)) < 1e-3f && inHall &&
          hurtA >= def.rockDamage * 0.99f, m);
    check(sameRun && hurtA == hurtB, "тот же бой — те же метки и тот же урон");

    // ---- 3. Помощники — со второй фазы, один раз ----
    {
        ecs::Registry reg;
        const ecs::Entity boss = makeBoss(reg, 0.6f);
        auto* f = reg.get<mobs::BossFight>(boss);
        f->helpers = 2;
        f->helperMob = mobs::MOB_SKELETON;
        const ecs::Entity t = makeTarget(reg, spot);
        const sim::ParticipantView pv{ t, spot };
        mobs::tickBossEncounter(nextTick(reg), sim::one(pv), boss, 0.05f, t, spot);
        const u8 due = f->helpersDue;
        f->helpersDue = 0;
        mobs::tickBossEncounter(nextTick(reg), sim::one(pv), boss, 0.05f, t, spot);
        std::snprintf(m, sizeof(m), "вторая фаза: помощников заказано %u, повторно %u", due, f->helpersDue);
        check(due == 2 && f->helpersDue == 0 && f->helpersRaised, m);
    }

    // ---- 4. Спящий хозяин зала стоит, пока не подошли ----
    {
        ecs::Registry reg;
        const ecs::Entity boss = mobs::spawnMob(mgr, reg, mobs::MOB_BOSS_HOLLOW, mid + glm::vec3(0.f, 0.05f, 0.f));
        check(boss.valid(), "Владыка поставлен в зале");
        if (boss.valid()) {
            mobs::BossFight f = bf;
            f.asleep = true;
            f.wakeRange = 7.f;
            reg.add(boss, f);
            const ecs::Entity t = makeTarget(reg, mid + glm::vec3(-10.f, 0.f, 0.f));
            const glm::vec3 start = reg.get<ecs::Transform>(boss)->position;
            for (i32 i = 0; i < 60; ++i) {
                const sim::ParticipantView pv{ t, reg.get<ecs::Transform>(t)->position };
                mobs::updateMobs(mgr, nextTick(reg), sim::one(pv), 1.f / 30.f);
            }
            glm::vec3 moved = reg.get<ecs::Transform>(boss)->position - start;
            moved.y = 0.f;
            const bool slept = reg.get<mobs::BossFight>(boss)->asleep && glm::length(moved) < 0.2f;
            reg.get<ecs::Transform>(t)->position = mid + glm::vec3(-5.f, 0.f, 0.f);
            for (i32 i = 0; i < 3; ++i) {
                const sim::ParticipantView pv{ t, reg.get<ecs::Transform>(t)->position };
                mobs::updateMobs(mgr, nextTick(reg), sim::one(pv), 1.f / 30.f);
            }
            std::snprintf(m, sizeof(m), "в десяти блоках спит (сдвинулся на %.2f), в пяти — проснулся %d",
                          (double)glm::length(moved), !reg.get<mobs::BossFight>(boss)->asleep);
            check(slept && !reg.get<mobs::BossFight>(boss)->asleep, m);
        }
    }

    // ---- 6. Хозяин держится зала (COMBAT-005) ----
    //
    // Прежде он шёл за отступившим игроком по ходу и стоял там, где его
    // потерял: бой с колоннами, обвалом и лавой переезжал в коридор.
    {
        ecs::Registry reg;
        const ecs::Entity boss = mobs::spawnMob(mgr, reg, mobs::MOB_BOSS_HOLLOW, mid + glm::vec3(0.f, 0.05f, 0.f));
        check(boss.valid(), "Владыка поставлен в зале — привязь к залу");
        if (boss.valid()) {
            mobs::BossFight f = bf;
            f.leash = (f32)world::DUNGEON_HALL_HALF + 2.f;
            reg.add(boss, f);
            const glm::vec3 axis = L.gateAlongX ? glm::vec3((f32)L.gateSide, 0.f, 0.f)
                                                : glm::vec3(0.f, 0.f, (f32)L.gateSide);
            const ecs::Entity t = makeTarget(reg, mid + axis * 4.f);
            f32 farthest = 0.f;
            for (i32 i = 0; i < 30 * 20; ++i) {
                // Две секунды бой в зале, потом цель отступила в ход.
                if (i == 60) reg.get<ecs::Transform>(t)->position = mid + axis * 16.f;
                const sim::ParticipantView pv{ t, reg.get<ecs::Transform>(t)->position };
                mobs::updateMobs(mgr, nextTick(reg), sim::one(pv), 1.f / 30.f);
                const glm::vec3 at = reg.get<ecs::Transform>(boss)->position;
                farthest = std::max(farthest, std::max(std::fabs(at.x - mid.x), std::fabs(at.z - mid.z)));
            }
            const glm::vec3 at = reg.get<ecs::Transform>(boss)->position;
            const f32 last = std::max(std::fabs(at.x - mid.x), std::fabs(at.z - mid.z));
            std::snprintf(m, sizeof(m), "цель в ходу в 16 блоках: хозяин отходил на %.1f (привязь %.0f), "
                          "через 20 с — %.1f от середины", (double)farthest, (double)f.leash, (double)last);
            check(farthest <= f.leash + 0.5f && last <= (f32)world::DUNGEON_HALL_HALF + 0.5f, m);
        }
        const std::string sp = readSource("app/src/main/cpp/src/mobs/spawner.cpp");
        check(sp.find("f32 leash = (f32)world::DUNGEON_HALL_HALF + LEASH_SPARE;") != std::string::npos &&
                  sp.find("leash = (f32)world::ChunkManager::TREE_HALL_REACH + LEASH_SPARE;") != std::string::npos &&
                  sp.find("leash = (f32)world::CASTLE_HALF + LEASH_SPARE;") != std::string::npos &&
                  sp.find("bf.leash    = leash;") != std::string::npos,
              "спавнер ставит привязь каждому хозяину: зал, зал ствола, двор замка");
    }

    // ---- 7. Стрелок за привязью (решение автора 5 ноября 2026) ----
    //
    // С привязью игрок вставал в ходу за ней и расстреливал хозяина, а
    // тот не отвечал. Теперь недосягаемый для него стрелок не наносит
    // урона: хозяин уходит в середину и восстанавливается.
    {
        ecs::Registry reg;
        const ecs::Entity boss = mobs::spawnMob(mgr, reg, mobs::MOB_BOSS_HOLLOW, mid + glm::vec3(0.f, 0.05f, 0.f));
        check(boss.valid(), "Владыка поставлен — стрелок из хода");
        if (boss.valid()) {
            mobs::BossFight f = bf;
            f.leash = (f32)world::DUNGEON_HALL_HALF + 2.f;
            reg.add(boss, f);
            const glm::vec3 axis = L.gateAlongX ? glm::vec3((f32)L.gateSide, 0.f, 0.f)
                                                : glm::vec3(0.f, 0.f, (f32)L.gateSide);
            const ecs::Entity t = makeTarget(reg, mid + axis * 12.f);
            auto* bh = reg.get<ecs::Health>(boss);
            bh->current = bh->max * 0.5f;
            const f32 start = bh->current;
            f32 farthest = 0.f;
            for (i32 i = 0; i < 30 * 10; ++i) {
                // Стрела раз в секунду: урон и «кто ударил».
                if (i % 30 == 0) {
                    reg.get<ecs::Health>(boss)->current -= 6.f;
                    if (auto* se = reg.get<combat::StatusEffects>(boss)) {
                        se->lastAttacker = (u32)t;
                        ++se->hitsBySource;
                    }
                }
                const sim::ParticipantView pv{ t, reg.get<ecs::Transform>(t)->position };
                mobs::updateMobs(mgr, nextTick(reg), sim::one(pv), 1.f / 30.f);
                const glm::vec3 at = reg.get<ecs::Transform>(boss)->position;
                farthest = std::max(farthest, std::max(std::fabs(at.x - mid.x), std::fabs(at.z - mid.z)));
            }
            const f32 end = reg.get<ecs::Health>(boss)->current;
            std::snprintf(m, sizeof(m), "стрелок в ходу в 12 блоках: здоровье хозяина %.0f → %.0f (стрелы сняли 60), "
                          "отходил на %.1f", (double)start, (double)end, (double)farthest);
            check(end > start && farthest <= f.leash + 0.5f, m);
        }
    }

    // ---- 8. Стрелок шагнул из хода в зал (проверяющий PR #225) ----
    //
    // Недосягаемость из-за привязи места не запоминает: цель, что
    // шагнула за привязь внутрь, хозяин достаёт сразу, хоть она и в
    // паре блоков от того места в ходу, откуда стреляла.
    {
        ecs::Registry reg;
        const ecs::Entity boss = mobs::spawnMob(mgr, reg, mobs::MOB_BOSS_HOLLOW, mid + glm::vec3(0.f, 0.05f, 0.f));
        check(boss.valid(), "Владыка поставлен — стрелок шагнул в зал");
        if (boss.valid()) {
            mobs::BossFight f = bf;
            f.leash = (f32)world::DUNGEON_HALL_HALF + 2.f;
            reg.add(boss, f);
            const glm::vec3 axis = L.gateAlongX ? glm::vec3((f32)L.gateSide, 0.f, 0.f)
                                                : glm::vec3(0.f, 0.f, (f32)L.gateSide);
            const ecs::Entity t = makeTarget(reg, mid + axis * 10.5f);
            auto* bh = reg.get<ecs::Health>(boss);
            bh->current = bh->max * 0.5f;
            bool rested = false, engaged = false;
            f32 hpAt = 0.f;
            for (i32 i = 0; i < 30 * 5; ++i) {
                // Три стрелы из хода, потом шаг в зал — на 2,5 блока.
                if (i < 90 && i % 30 == 0) {
                    reg.get<ecs::Health>(boss)->current -= 6.f;
                    if (auto* se = reg.get<combat::StatusEffects>(boss)) {
                        se->lastAttacker = (u32)t;
                        ++se->hitsBySource;
                    }
                }
                if (i == 90) reg.get<ecs::Transform>(t)->position = mid + axis * 8.f;
                const sim::ParticipantView pv{ t, reg.get<ecs::Transform>(t)->position };
                mobs::updateMobs(mgr, nextTick(reg), sim::one(pv), 1.f / 30.f);
                if (i < 90) rested |= reg.get<mobs::MobAI>(boss)->recovering;
                const auto st = reg.get<ecs::AIAgent>(boss)->state;
                if (i >= 90 && !engaged && (st == ecs::AIAgent::Chase || st == ecs::AIAgent::Attack)) {
                    engaged = true;
                    hpAt = reg.get<ecs::Health>(boss)->current;
                }
            }
            std::snprintf(m, sizeof(m), "стрелок из хода: хозяин отходил %d; шагнул в зал — в бою %d "
                          "(здоровье %.0f из %.0f)", rested, engaged, (double)hpAt, (double)bh->max);
            check(rested && engaged && hpAt < bh->max, m);
        }
    }

    // ---- 5. Хозяин пал: лава зала остывает, весть уходит один раз ----
    {
        auto lavaInHall = [&] {
            u32 n = 0;
            for (i32 z = L.hall.y - world::DUNGEON_HALL_HALF; z <= L.hall.y + world::DUNGEON_HALL_HALF; ++z)
                for (i32 x = L.hall.x - world::DUNGEON_HALL_HALF; x <= L.hall.x + world::DUNGEON_HALL_HALF; ++x)
                    n += mgr.getVoxel(x, L.floorY - 1, z) == world::LAVA;
            return n;
        };
        const u32 lavaBefore = lavaInHall();
        ecs::Registry reg;
        mobs::Spawner sp;
        world::DayCycle day;
        day.reset(0.5f, 0);
        const sim::ParticipantView pv{ ecs::Entity{}, mid };
        for (i32 i = 0; i < 12; ++i) sp.update(mgr, nextTick(reg), sim::one(pv), day, SEED, 0.5f);
        ecs::Entity boss{};
        if (auto& pool = reg.pool<mobs::BossFight>(); pool.size() > 0) boss = pool.entityAt(0);
        check(boss.valid(), "хозяина зала поставил спавнер");
        check(sp.takeSlainHalls().empty(), "пока хозяин жив — вести нет");
        if (boss.valid()) {
            if (auto* ag = reg.get<ecs::AIAgent>(boss)) ag->state = ecs::AIAgent::Dead;
            sp.update(mgr, nextTick(reg), sim::one(pv), day, SEED, 0.016f);
            const std::vector<mobs::SlainBoss> slain = sp.takeSlainHalls();
            const u32 lavaAfter = lavaInHall();
            std::snprintf(m, sizeof(m), "лавы в канавах зала до %u, после %u; вестей %zu",
                          lavaBefore, lavaAfter, slain.size());
            check(lavaBefore > 0 && lavaAfter == 0 && slain.size() == 1 && slain[0].hall == bf.hall, m);
            check(sp.takeSlainHalls().empty(), "весть уходит один раз");
        }
    }

    // ---- 6. Бой в зале целиком: таран — ходом ИИ, помощники — спавнером ----
    //
    // Выше колонна рушится прямым вызовом breakArenaPillar, а помощники
    // заказываются tickBossEncounter: путь «таран врезался → колонна
    // рухнула» через updateMobs и подъём помощников Spawner::
    // raiseBossHelpers так не проверялись (проверяющий #186). Здесь
    // хозяина ставит спавнер в подземелье Полого Владыки, бой идёт ходом
    // ИИ и спавнера, как в игре; цель уходит с линии броска — и таран
    // упирается в колонну за ней.
    {
        world::DungeonSite hs;
        for (i32 r = 0; r < 16 && !hs.exists; ++r)
            for (i32 a = -r; a <= r && !hs.exists; ++a)
                for (i32 b = -r; b <= r && !hs.exists; ++b)
                    if (std::max(std::abs(a), std::abs(b)) == r) {
                        const world::DungeonSite d = world::dungeonAt(a, b, SEED, mgr.generator());
                        if (d.exists && mobs::bossForDungeon(d.seed, d.slice) == mobs::MOB_BOSS_HOLLOW) hs = d;
                    }
        check(hs.exists, "подземелье Полого Владыки нашлось");
        const glm::vec3 hmid{ (f32)hs.center.x + 0.5f, (f32)hs.center.y, (f32)hs.center.z + 0.5f };
        const bool built = hs.exists && loadUntilReady(mgr, hmid, hs.center.x, hs.center.z);
        const world::DungeonLayout HL = world::dungeonLayout(hs.center.x, hs.center.z, hs.seed);
        ecs::Registry reg;
        mobs::Spawner sp;
        world::DayCycle day;
        day.reset(0.5f, 0);
        const sim::ParticipantView near{ ecs::Entity{}, hmid };
        for (i32 i = 0; built && i < 12; ++i) sp.update(mgr, nextTick(reg), sim::one(near), day, SEED, 0.5f);
        ecs::Entity boss{};
        if (auto& pool = reg.pool<mobs::BossFight>(); pool.size() > 0) boss = pool.entityAt(0);
        i32 pk = -1;
        for (u32 k = 0; k < HL.pillarCount && pk < 0; ++k)
            if (world::blocks().get(mgr.getVoxel(HL.pillars[k].x, HL.floorY + 4, HL.pillars[k].y)).isSolid)
                pk = (i32)k;
        check(built && boss.valid() && reg.get<mobs::MobTag>(boss)->id == mobs::MOB_BOSS_HOLLOW && pk >= 0,
              "Владыку поставил спавнер, колонна стоит");
        if (built && boss.valid() && pk >= 0) {
            // Колонна — два на два блока от угла pc; линия — от её середины
            // к середине зала, по диагонали: там до колонны напротив
            // хватает места на разбег.
            const glm::ivec2 pc = HL.pillars[pk];
            const glm::vec3 pillar{ (f32)pc.x + 1.f, (f32)HL.floorY, (f32)pc.y + 1.f };
            glm::vec3 dir = hmid - pillar;
            dir.y = 0.f;
            dir = glm::normalize(dir);
            // Цель — вплотную перед колонной, хозяин — на той же линии
            // на дальности броска (charge_min — пять блоков), не задевая
            // колонну напротив: бросок через цель упирается в колонну.
            const glm::vec3 tAt = pillar + dir * 2.f;
            const ecs::Entity t = makeTarget(reg, tAt);
            auto* f = reg.get<mobs::BossFight>(boss);
            f->asleep = false;
            f->prowl = false;
            f->helpers = 2;
            f->helperMob = mobs::MOB_SKELETON;
            reg.get<ecs::Transform>(boss)->position = tAt + dir * (def.style.chargeMin + 0.05f);
            // Вторая фаза — с неё помощники.
            auto* hp = reg.get<ecs::Health>(boss);
            hp->current = hp->max * 0.6f;
            auto skeletons = [&] {
                u32 n = 0;
                auto& pool = reg.pool<mobs::MobTag>();
                for (usize i = 0; i < pool.size(); ++i) {
                    const ecs::Entity e = pool.entityAt((u32)i);
                    const auto* tf = reg.get<ecs::Transform>(e);
                    n += reg.get<mobs::MobTag>(e)->id == mobs::MOB_SKELETON && tf &&
                         std::fabs(tf->position.x - hmid.x) <= (f32)world::DUNGEON_HALL_HALF + 1.f &&
                         std::fabs(tf->position.z - hmid.z) <= (f32)world::DUNGEON_HALL_HALF + 1.f;
                }
                return n;
            };
            const u32 before = skeletons();
            const u8 downBefore = f->pillarsDown;
            bool charged = false, rammed = false, dodged = false;
            u32 peak = before;
            auto tick = [&] {
                const sim::ParticipantView pv{ t, reg.get<ecs::Transform>(t)->position };
                mobs::updateMobs(mgr, nextTick(reg), sim::one(pv), 1.f / 30.f);
                sp.update(mgr, reg, sim::one(pv), day, SEED, 1.f / 30.f);
                // Цель на ногах: бой не о том, сколько она выдержит.
                if (auto* th = reg.get<ecs::Health>(t)) th->current = th->max;
                peak = std::max(peak, skeletons());
            };
            for (i32 i = 0; i < 30 * 15 && !rammed && reg.alive(boss); ++i) {
                tick();
                const bool rushing = reg.get<mobs::MobAI>(boss)->rolePhase == mobs::RolePhase::Charge;
                charged = charged || rushing;
                // Бросок пошёл — шаг вбок с линии, как сделал бы игрок.
                if (rushing && !dodged) {
                    reg.get<ecs::Transform>(t)->position = tAt + glm::vec3(-dir.z, 0.f, dir.x) * 3.5f;
                    dodged = true;
                }
                rammed = reg.get<mobs::BossFight>(boss)->pillarsDown > downBefore;
            }

            for (i32 i = 0; i < 30 * 3 && reg.alive(boss); ++i) tick();
            const bool fallen = mgr.getVoxel(pc.x, HL.floorY + 4, pc.y) == world::AIR;
            std::snprintf(m, sizeof(m), "ходом ИИ: бросок %d, ушёл с линии %d, колонна рухнула %d (пусто %d)",
                          charged, dodged, rammed, fallen);
            check(charged && dodged && rammed && fallen, m);
            std::snprintf(m, sizeof(m), "со второй фазы спавнер поднял помощников: скелетов было %u, стало %u",
                          before, peak);
            check(peak == before + 2, m);
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Предмет с историей от хозяина зала (ROADMAP 3.2.10, Q8: «один — от
// босса», связан с Резонансом): колокольчик Полого Владыки.
// ------------------------------------------------------------
// Гарнизон комнат подземелья (ROADMAP 3.2.10, шаг 4; находка
// проверяющего #186): встаёт, когда участник рядом, — не раньше, чем
// твари доживут до встречи; ушёл участник — гарнизон уходит деспавном и
// встаёт снова, когда тот вернётся.
void testDungeonGarrison() {
    group("гарнизон комнат подземелья: рядом — встаёт, ушёл — вернётся");
    world::blocks();
    items::items();
    mobs::mobRegistry();
    char m[200];
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    constexpr u64 SEED = 0x4011Cull;
    world::ChunkManager mgr(SEED, 3);
    // Подземелье с караульной: у неё два сиденья (скелет и разбойник), и
    // на ней видно, что после частичного боя встают только недобитые.
    world::DungeonSite site;
    auto hasGuard = [](const world::DungeonLayout& l) {
        for (u32 i = 0; i < l.roomCount; ++i)
            if (l.rooms[i].use == world::DungeonRoomUse::Guard) return true;
        return false;
    };
    for (i32 r = 0; r < 12 && !site.exists; ++r)
        for (i32 a = -r; a <= r && !site.exists; ++a)
            for (i32 b = -r; b <= r && !site.exists; ++b)
                if (std::max(std::abs(a), std::abs(b)) == r) {
                    const world::DungeonSite d = world::dungeonAt(a, b, SEED, mgr.generator());
                    if (d.exists && hasGuard(world::dungeonLayout(d.center.x, d.center.z, d.seed))) site = d;
                }
    check(site.exists, "подземелье с караульной нашлось");
    if (!site.exists) { jobs::gJobs.stop(); return; }
    const world::DungeonLayout L = world::dungeonLayout(site.center.x, site.center.z, site.seed);
    const world::DungeonRoom* room = nullptr;
    for (u32 i = 0; i < L.roomCount && !room; ++i)
        if (L.rooms[i].use == world::DungeonRoomUse::Guard) room = &L.rooms[i];
    check(room != nullptr, "в нём есть комната с гарнизоном");
    if (!room) { jobs::gJobs.stop(); return; }
    const glm::vec3 mid{ (f32)room->c.x + 0.5f, (f32)L.floorY, (f32)room->c.y + 0.5f };
    // Ждать, пока подгрузка идёт (loadUntilReady), а не 9 с по часам:
    // под счётчиками покрытия окно кончалось раньше (прогон 2 ноября 2026).
    const bool ready = loadUntilReady(mgr, mid, room->c.x, room->c.y);
    check(ready, "комната построена");
    if (!ready) { jobs::gJobs.stop(); return; }

    // Твари в комнате: в её прямоугольнике и по высоте её пустоты —
    // обычный спавн ставит на поверхность, не сюда.
    auto inRoomOne = [&](ecs::Registry& reg, ecs::Entity e) {
        const auto* tf = reg.get<ecs::Transform>(e);
        if (!tf) return false;
        const glm::vec3 q = tf->position;
        return std::fabs(q.x - mid.x) <= (f32)room->hx + 1.f && std::fabs(q.z - mid.z) <= (f32)room->hz + 1.f &&
               q.y >= (f32)L.floorY - 0.5f && q.y <= (f32)(L.floorY + room->height);
    };
    auto inRoom = [&](ecs::Registry& reg) {
        u32 n = 0;
        auto& pool = reg.pool<mobs::MobTag>();
        for (usize i = 0; i < pool.size(); ++i) n += inRoomOne(reg, pool.entityAt((u32)i));
        return n;
    };
    ecs::Registry reg;
    mobs::Spawner sp;
    world::DayCycle day;
    day.reset(0.5f, 0);
    auto run = [&](const glm::vec3& at, f32 seconds) {
        for (f32 t = 0.f; t < seconds; t += 0.5f)
            sp.update(mgr, nextTick(reg), sim::one({ ecs::Entity{}, at }), day, SEED, 0.5f);
    };
    const glm::vec3 far = mid + glm::vec3(80.f, 0.f, 0.f);
    run(far, 3.f);
    const u32 early = inRoom(reg);
    run(mid, 3.f);
    const u32 placed = inRoom(reg);
    run(mid + glm::vec3(300.f, 0.f, 0.f), 4.f);
    const u32 gone = inRoom(reg);
    run(mid, 3.f);
    const u32 again = inRoom(reg);
    std::snprintf(m, sizeof(m), "в 80 блоках — %u, в комнате — %u, ушёл — %u, вернулся — %u",
                  early, placed, gone, again);
    check(early == 0 && placed > 0 && gone == 0 && again == placed, m);

    // Загрузка — новый сеанс и того же зерна (SAVE-001, ARCH-004):
    // гарнизон, живой в сохранении, встаёт в новом мире один раз, когда
    // участник рядом, — не дважды и не никогда.
    {
        const u32 before = inRoom(reg);
        save::ByteWriter w0;
        save::serializeGarrisons(w0, &sp, reg);
        ecs::Registry reg0;
        mobs::Spawner sp0;
        save::ByteReader r0(w0.data());
        const bool read0 = save::deserializeGarrisons(r0, &sp0);
        for (f32 t = 0.f; t < 3.f; t += 0.5f)
            sp0.update(mgr, nextTick(reg0), sim::one({ ecs::Entity{}, mid }), day, SEED, 0.5f);
        std::snprintf(m, sizeof(m), "живой в сохранении гарнизон в новом сеансе: было %u, встало %u",
                      before, inRoom(reg0));
        check(read0 && before > 0 && inRoom(reg0) == before, m);
    }

    // Частичный бой: убил одного из двоих и ушёл — на возвращении встаёт
    // только недобитый, а не полный гарнизон (решение автора 22 октября
    // 2026). И так же после сохранения и загрузки.
    // Убить одного живого из комнаты — не тварь обычного спавна снаружи.
    auto killOne = [&](ecs::Registry& r) {
        auto& pool = r.pool<mobs::MobTag>();
        for (usize i = 0; i < pool.size(); ++i) {
            const ecs::Entity e = pool.entityAt((u32)i);
            if (!inRoomOne(r, e)) continue;
            const auto* a = r.get<ecs::AIAgent>(e);
            if (a && a->state == ecs::AIAgent::Dead) continue;
            if (auto* aa = r.get<ecs::AIAgent>(e)) aa->state = ecs::AIAgent::Dead;
            if (auto* hp = r.get<ecs::Health>(e)) hp->current = 0.f;
            return e;
        }
        return ecs::Entity{};
    };
    {
        ecs::Registry rp;
        mobs::Spawner spp;
        auto runP = [&](const glm::vec3& at, f32 seconds) {
            for (f32 t = 0.f; t < seconds; t += 0.5f)
                spp.update(mgr, nextTick(rp), sim::one({ ecs::Entity{}, at }), day, SEED, 0.5f);
        };
        runP(mid, 3.f);
        const u32 full = inRoom(rp);
        const ecs::Entity slainOne = killOne(rp);
        runP(mid, 2.5f);
        if (rp.alive(slainOne)) rp.destroy(slainOne);   // тело убрано, как после смерти
        runP(mid + glm::vec3(300.f, 0.f, 0.f), 4.f);
        const u32 away = inRoom(rp);
        runP(mid, 3.f);
        const u32 back = inRoom(rp);
        std::snprintf(m, sizeof(m), "частичный бой: было %u, убит один, ушёл — %u, вернулся — %u",
                      full, away, back);
        check(full == 2 && slainOne.valid() && away == 0 && back == full - 1, m);

        // Сохранение после частичного боя — в новый мир и реестр.
        save::ByteWriter wp;
        save::serializeGarrisons(wp, &spp, rp);
        ecs::Registry rq;
        mobs::Spawner spq;
        save::ByteReader rdq(wp.data());
        const bool readQ = save::deserializeGarrisons(rdq, &spq);
        for (f32 t = 0.f; t < 3.f; t += 0.5f)
            spq.update(mgr, nextTick(rq), sim::one({ ecs::Entity{}, mid }), day, SEED, 0.5f);
        std::snprintf(m, sizeof(m), "частичный бой через сохранение: после загрузки в комнате %u из %u",
                      inRoom(rq), full);
        check(readQ && inRoom(rq) == full - 1, m);
    }

    // Вычистил комнату до последнего и сразу сохранился — тела ещё лежат,
    // а место уже «вычищено»; после загрузки комната пуста (аудит
    // связности: гарнизон не был в сохранении и вставал снова).
    {
        auto& pool = reg.pool<mobs::MobTag>();
        for (usize i = 0; i < pool.size(); ++i) {
            const ecs::Entity e = pool.entityAt((u32)i);
            if (auto* a = reg.get<ecs::AIAgent>(e)) a->state = ecs::AIAgent::Dead;
            if (auto* hp = reg.get<ecs::Health>(e)) hp->current = 0.f;
        }
        const std::vector<u64> cleared = sp.clearedGarrisons(reg);
        save::ByteWriter w;
        save::serializeGarrisons(w, &sp, reg);
        ecs::Registry reg2;
        mobs::Spawner sp2;
        save::ByteReader rd(w.data());
        const bool read = save::deserializeGarrisons(rd, &sp2);
        for (f32 t = 0.f; t < 3.f; t += 0.5f)
            sp2.update(mgr, nextTick(reg2), sim::one({ ecs::Entity{}, mid }), day, SEED, 0.5f);
        const u32 loaded = inRoom(reg2);
        std::snprintf(m, sizeof(m), "вычищено и сразу сохранено: мест в сохранении %u; после загрузки в комнате %u",
                      (u32)cleared.size(), loaded);
        check(read && !cleared.empty() && loaded == 0, m);
    }
    jobs::gJobs.stop();
}

void testHollowBell() {
    group("колокольчик Полого Владыки: амулет с историей, Резонанс держится дольше");
    char m[200];
    const items::ItemDef& d = items::items().get(items::ITEM_HOLLOW_BELL);
    check(d.name && d.category == items::ItemCategory::Armor && d.equipSlot == items::EquipSlot::Amulet &&
          d.equip.resonanceHold > 0.f, "это амулет, и Резонанс с ним держится дольше");
    check(d.description && std::string(d.description).find('\n') != std::string::npos,
          "у него есть история — строками для карточки");
    bool drops = false;
    for (const auto& en : items::loot().get(mobs::MOB_BOSS_HOLLOW).entries)
        drops |= en.itemId == items::ITEM_HOLLOW_BELL;
    check(drops, "его роняет Полый Владыка");

    auto afterHit = [](f32 hold) {
        combat::ResonanceState r;
        r.holdBonus = hold;
        for (int i = 0; i < 4; ++i) r.onHit(false);
        const f32 v0 = r.value;
        for (f32 t = 0.f; t < combat::RESONANCE_DECAY_DELAY + 1.5f; t += 0.05f) r.update(0.05f);
        return v0 - r.value;
    };
    const f32 lostPlain = afterHit(0.f), lostBell = afterHit(d.equip.resonanceHold);
    std::snprintf(m, sizeof(m), "за %.1f с без ударов угасло: без колокольчика %.0f, с ним %.0f",
                  (double)(combat::RESONANCE_DECAY_DELAY + 1.5f), (double)lostPlain, (double)lostBell);
    check(lostPlain > 0.f && lostBell == 0.f, m);
}

// ------------------------------------------------------------
// Предметы с историей среза (ROADMAP 3.2.11): фонарь смотрителя висит
// на поясе и светит, пока надет; нож пропавшего охотника бьёт не
// заметившую тварь втрое сильнее, и жители стартовой деревни его узнают.
namespace {
bool spellWorldReady(world::ChunkManager& w);   // ниже, у проверок заклинаний
} // namespace

void testStoryItems() {
    group("предметы с историей: фонарь на поясе светит, нож бьёт из засады, нож узнают");
    char m[200];
    world::blocks();
    items::items();
    combat::weapons();

    // ---- Фонарь смотрителя ----
    const items::ItemDef& lantern = items::items().get(items::ITEM_KEEPER_LANTERN);
    check(lantern.name && lantern.category == items::ItemCategory::Armor &&
          lantern.equipSlot == items::EquipSlot::Belt && lantern.lightBlock == world::LANTERN,
          "фонарь надевается на пояс и светит, как фонарь-блок");
    check(lantern.description && std::string(lantern.description).find('\n') != std::string::npos,
          "у фонаря есть история — строками для карточки");
    const u32 belt = items::equipSlotIndex(items::EquipSlot::Belt);
    check(belt == items::INV_ACC_OFFSET + items::ACC_BELT && items::isEquipSlot(belt) &&
          belt + 1 == items::INV_TOTAL_SLOTS, "пояс — третья ячейка украшений, последняя в сумке");
    check(items::slotAccepts(belt, items::ITEM_KEEPER_LANTERN) &&
          !items::slotAccepts(belt, items::ITEM_HOLLOW_BELL) &&
          !items::slotAccepts(items::equipSlotIndex(items::EquipSlot::Amulet), items::ITEM_KEEPER_LANTERN),
          "на пояс — фонарь, но не амулет; фонарь — не на шею");
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0x51A87ULL, 1);
        items::Inventory* inv = pl.inventory();
        check(inv && inv->wornLightBlock() == 0, "без фонаря от героя не светит");
        if (inv) {
            inv->addItem(items::ITEM_KEEPER_LANTERN, 1);
            const i32 slot = inv->findItem(items::ITEM_KEEPER_LANTERN);
            check(slot >= 0 && inv->wornLightBlock() == 0, "фонарь в сумке не светит");
            check(slot >= 0 && pl.useItem(wd, (u32)slot) == items::UseResult::Equipped &&
                  inv->at(belt).itemId == items::ITEM_KEEPER_LANTERN,
                  "надетый фонарь встаёт на пояс");
            check(inv->wornLightBlock() == world::LANTERN, "и светит, пока надет");
        }
    }
    {
        const glm::vec3 feet{ 4.f, 64.f, 4.f };
        const render::PointLight worn = render::wornLight(world::LANTERN, feet);
        const render::PointLight held = render::LightField::heldLight(world::LANTERN, feet);
        const render::PointLight torch = render::LightField::heldLight(world::TORCH, feet);
        std::snprintf(m, sizeof(m), "сила света: на поясе %.2f, в руке %.2f, факел в руке %.2f",
                      (double)worn.power, (double)held.power, (double)torch.power);
        check(worn.power > 0.f && worn.power < held.power && worn.power <= torch.power &&
              worn.pos.y > feet.y && worn.pos.y < feet.y + 1.5f, m);
        check(render::wornLight(world::STONE, feet).power == 0.f,
              "что не светит как блок, то не светит и на поясе");
    }
    {
        // Положенный в ряд быстрых предметов фонарь светит из руки, как
        // факел (проверяющий: ряд подписан «пояс», и фонарь, положенный
        // туда, иначе не светил бы вовсе).
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.5f, 64.f, 0.5f));
        std::vector<render::PointLight> lights;
        const sim::ParticipantView one{ pl.entity(), pl.controller.state().position };
        render::gameLights(reg, sim::one(one), lights);
        auto lit = [&]() {
            u32 n = 0;
            for (const render::PointLight& l : lights) n += l.power > 0.f;
            return n;
        };
        const u32 dark = lit();
        if (items::Inventory* inv = pl.inventory()) {
            items::ItemStack& hand = inv->at(items::INV_HOTBAR_OFFSET + inv->activeHotbar);
            hand.itemId = items::ITEM_KEEPER_LANTERN;
            hand.count  = 1;
        }
        render::gameLights(reg, sim::one(one), lights);
        const u32 held = lit();
        check(dark == 0 && held == 1, "фонарь в руке светит, без него — темно");

        // Свет — у каждого участника с телом (Р3): факел второго светит
        // у него, а не у первого (проверяющий, 16 октября 2026).
        player::Player second;
        second.init(reg, glm::vec3(20.5f, 64.f, 0.5f));
        if (items::Inventory* inv = second.inventory()) {
            items::ItemStack& hand = inv->at(items::INV_HOTBAR_OFFSET + inv->activeHotbar);
            hand.itemId = items::ITEM_TORCH;
            hand.count  = 1;
        }
        const sim::ParticipantView both[2] = {
            one, { second.entity(), second.controller.state().position } };
        render::gameLights(reg, sim::Participants(both, 2), lights);
        bool atSecond = false;
        for (const render::PointLight& l : lights)
            atSecond = atSecond || (l.power > 0.f && std::fabs(l.pos.x - 20.5f) < 1.f);
        check(lit() == 2 && atSecond, "у двух участников — два огня, и у второго — свой, у его ступней");
    }

    // ---- Нож пропавшего охотника ----
    const items::ItemDef& knifeItem = items::items().get(items::ITEM_HUNTER_KNIFE);
    const combat::WeaponDef& knife = combat::weapons().get(combat::WEAPON_HUNTER_KNIFE);
    check(knifeItem.name && knifeItem.category == items::ItemCategory::Weapon &&
          knifeItem.payload.weaponId == combat::WEAPON_HUNTER_KNIFE &&
          knifeItem.description && std::string(knifeItem.description).find('\n') != std::string::npos,
          "нож — оружие с историей");
    // Всё, что изнашивается, чинится: сломанное без правила пропало бы
    // насовсем, а нож охотника — один на мир (проверяющий, 16 октября
    // 2026).
    {
        u32 unrepairable = 0;
        std::string which;
        for (u16 id = 1; id < items::ITEM_MAX_DEFS; ++id)
            if (items::items().get(id).name && items::items().wears(id) &&
                crafting::repairRuleFor(id).material == items::ITEM_NONE) {
                ++unrepairable;
                if (which.size() < 80) which += std::string(items::items().get(id).name) + " ";
            }
        std::snprintf(m, sizeof(m), "изнашиваемых без починки: %u %s", unrepairable, which.c_str());
        check(unrepairable == 0, m);
    }
    check(knife.style == combat::AttackStyle::Melee && knife.ambushMult == 3.f &&
          combat::weapons().get(combat::WEAPON_IRON_DAGGER).ambushMult == 1.f,
          "нож бьёт из засады втрое; обычный кинжал — нет");

    // Один удар по одной твари со свежим реестром: тот же ключ крита,
    // без Резонанса прошлых ударов, — разница только в том, заметила ли.
    // Мир — построенный, а бой — в воздухе над рельефом: незагруженное
    // движок считает твёрдым, и в пустом мире удар упирался в стену
    // (losClear), не дойдя до твари.
    jobs::gJobs.start(2);
    world::ChunkManager wd(0x51A87ULL, 2);
    const bool built = spellWorldReady(wd);
    check(built, "мир для удара построен");
    const f32 air = built ? (f32)wd.generator().reliefHeight(8, 8) + 20.f : 64.f;
    struct Strike { f32 dealt = 0.f; bool ambush = false; };
    auto strike = [&](u16 weapon, ecs::AIAgent::State state, int warm = 0) {
        Strike s;
        if (!built) return s;
        ecs::Registry reg;
        for (int k = 0; k < warm; ++k) nextTick(reg);   // другой такт — другой бросок крита
        player::Player pl;
        pl.init(reg, glm::vec3(8.5f, air, 8.5f));
        const ecs::Entity me = pl.entity();
        auto* eq = reg.get<combat::EquippedWeapon>(me);
        if (!eq) return s;
        eq->weaponId = weapon;
        const ecs::Entity t = reg.create();
        ecs::Transform tf;
        tf.position = glm::vec3(8.5f, air, 7.2f);
        reg.add(t, tf);
        reg.add(t, ecs::Health{ 400.f, 400.f, 0.f, 0.f });
        reg.add(t, ecs::Collider{ glm::vec3(0.4f, 0.9f, 0.4f) });
        reg.add(t, ecs::EnemyTag{});
        reg.add(t, combat::Combatant{});
        ecs::AIAgent ai;
        ai.state = state;
        reg.add(t, ai);
        const glm::vec3 origin = pl.controller.state().position + glm::vec3(0.f, 1.3f, 0.f);
        const glm::vec3 aim = glm::normalize(glm::vec3(0.f, -0.35f, -1.f));
        for (int i = 0; i < 40; ++i) {
            combat::CombatInput in;
            in.attackPressed = i == 0;
            combat::CombatAction act;
            combat::updateCombat(wd, nextTick(reg), nullptr, me, origin, aim, in, 1.f / 60.f, act);
            s.ambush |= act.didAmbush;
        }
        if (const auto* h = reg.get<ecs::Health>(t)) s.dealt = h->max - h->current;
        return s;
    };
    const Strike calm   = strike(combat::WEAPON_HUNTER_KNIFE, ecs::AIAgent::Idle);
    const Strike patrol = strike(combat::WEAPON_HUNTER_KNIFE, ecs::AIAgent::Patrol);
    const Strike chase  = strike(combat::WEAPON_HUNTER_KNIFE, ecs::AIAgent::Chase);
    const Strike dagger = strike(combat::WEAPON_IRON_DAGGER, ecs::AIAgent::Idle);
    std::snprintf(m, sizeof(m), "ножом: в покое −%.1f, на обходе −%.1f, в погоне −%.1f; кинжалом в покое −%.1f",
                  (double)calm.dealt, (double)patrol.dealt, (double)chase.dealt, (double)dagger.dealt);
    check(calm.ambush && patrol.ambush && patrol.dealt == calm.dealt && !chase.ambush, m);
    // Без засады удар — простой или крит; из засады — всегда ровно втрое
    // простого. Простой — самый слабый из ударов в погоне на восьми
    // тактах (крит бросается по такту): так ×1,5 при крите в погоне не
    // сойдёт за ×3 (проверяющий, 16 октября 2026).
    {
        f32 base = 1e9f, worst = 0.f;
        bool flags = true;
        f32 calmK[8];
        for (int k = 0; k < 8; ++k) {
            const Strike c = strike(combat::WEAPON_HUNTER_KNIFE, ecs::AIAgent::Chase, k);
            const Strike q = strike(combat::WEAPON_HUNTER_KNIFE, ecs::AIAgent::Idle, k);
            base = std::min(base, c.dealt);
            calmK[k] = q.dealt;
            flags &= q.ambush && !c.ambush;
        }
        for (f32 v : calmK) worst = std::max(worst, std::fabs(v - 3.f * base));
        std::snprintf(m, sizeof(m), "простой удар −%.2f; из засады на восьми тактах отклонение от ×3 — %.3f",
                      (double)base, (double)worst);
        check(base > 0.f && base < 1e8f && worst < 0.01f && flags, m);
    }
    check(dagger.dealt > 0.f && !dagger.ambush, "кинжал из засады не бьёт: это свойство ножа");
    jobs::gJobs.stop();

    // ---- Жители узнают нож ----
    {
        ecs::Registry reg;
        const ecs::Entity hero = reg.create();
        items::Inventory inv;
        reg.add(hero, inv);
        reg.add(hero, combat::EquippedWeapon{});
        check(npc::keepsakeNode(reg, (u32)hero, true) == 0, "без ножа узнавать нечего");
        reg.get<items::Inventory>(hero)->addItem(items::ITEM_HUNTER_KNIFE, 1);
        check(npc::keepsakeNode(reg, (u32)hero, true) == 1, "нож в сумке — житель стартовой деревни узнаёт");
        check(npc::keepsakeNode(reg, (u32)hero, false) == 0, "в чужой деревне охотника не знали");
        reg.get<items::Inventory>(hero)->clearAll();
        reg.get<combat::EquippedWeapon>(hero)->weaponId = combat::WEAPON_HUNTER_KNIFE;
        check(npc::keepsakeNode(reg, (u32)hero, true) == 1, "нож в руке — тоже");
        bool line = false;
        for (const npc::DialogueNode& n : npc::dialogues().get(npc::KEEPSAKE_DIALOGUE).nodes)
            line |= n.id == 1 && !n.text.empty();
        check(line, "реплика про охотника есть в dialogues.toml");
    }
}

// ------------------------------------------------------------
// Сеттинг среза — единый (С4; ROADMAP «Переработка сеттинга игры»):
// выбивавшиеся образы заменены своими — печать вихря, железный дротик,
// чародейский наруч, магия грозы, — и в данных и переводах прежних нет.
void testSettingIsWhole() {
    group("сеттинг: печать вихря, дротик, наруч и молния вместо чужеродного");
    char m[200];
    items::items();
    combat::weapons();

    const auto& ru = config::contentTranslations(config::Language::Russian);
    auto translated = [&](const char* en) {
        for (const config::ContentPair& pr : ru)
            if (pr.en == en && !pr.tr.empty()) return true;
        return false;
    };
    struct Renamed { u16 id; const char* key; const char* name; };
    const Renamed list[] = {
        { items::ITEM_GUST_SEAL,     "gust_seal",     "Gust Seal" },
        { items::ITEM_IRON_DART,     "iron_dart",     "Iron Dart" },
        { items::ITEM_ARCANE_BRACER, "arcane_bracer", "Arcane Bracer" },
    };
    for (const Renamed& r : list) {
        const items::ItemDef& d = items::items().get(r.id);
        std::snprintf(m, sizeof(m), "«%s»: ключ, имя, перевод и рецепт", r.name);
        check(items::itemByKey(r.key) == r.id && d.name && std::strcmp(d.name, r.name) == 0 &&
              translated(r.name) && !crafting::recipes().findByOutput(r.id).empty(), m);
    }
    check(items::items().get(items::ITEM_GUST_SEAL).throwKind == items::ThrowKind::GustSeal &&
          items::items().get(items::ITEM_IRON_DART).throwKind == items::ThrowKind::Dart,
          "печать ложится и подбрасывает, дротик летит — механика прежняя");
    check(std::strcmp(combat::weapons().get(combat::WEAPON_ARCANE_BRACER).name, "Arcane Bracer") == 0 &&
          translated("Lightning") && translated("Lightning I"),
          "оружие наруча и зачарование грозы названы по-новому и переведены");

    // Прежних образов нет ни в данных, ни в переводах, ни в строках
    // интерфейса.
    const char* files[] = {
        "app/src/main/data/content/books.toml",      "app/src/main/data/content/bosses.toml",
        "app/src/main/data/content/dialogues.toml",  "app/src/main/data/content/finishers.toml",
        "app/src/main/data/content/gathering.toml",  "app/src/main/data/content/hazards.toml",
        "app/src/main/data/content/items.toml",      "app/src/main/data/content/loot.toml",
        "app/src/main/data/content/mobs.toml",       "app/src/main/data/content/npcs.toml",
        "app/src/main/data/content/places.toml",
        "app/src/main/data/content/professions.toml", "app/src/main/data/content/props.toml",
        "app/src/main/data/content/recipes.toml",    "app/src/main/data/content/stocks.toml",
        "app/src/main/data/content/story.toml",      "app/src/main/data/content/weapons.toml",
        "app/src/main/data/content/treasures.toml",
        "app/src/main/data/content/lang/ru.toml",    "app/src/main/cpp/src/config/localization.cpp",
    };
    const char* gone[] = { "trampoline", "shuriken", "bracelet", "shock",
                           "батут", "Батут", "сюрикен", "Сюрикен", "браслет", "Браслет" };
    u32 read = 0, found = 0;
    std::string where;
    for (const char* f : files) {
        std::string text = readSource(f);
        if (text.empty()) continue;
        ++read;
        for (char& c : text) c = (char)std::tolower((unsigned char)c);   // ASCII; русские — оба регистра
        for (const char* g : gone)
            if (text.find(g) != std::string::npos) {
                ++found;
                if (where.size() < 120) where += std::string(f).substr(std::string(f).rfind('/') + 1) + ":" + g + " ";
            }
    }
    std::snprintf(m, sizeof(m), "файлов прочитано %u из %zu; прежних образов %u %s", read,
                  sizeof(files) / sizeof(files[0]), found, where.c_str());
    check(read == sizeof(files) / sizeof(files[0]) && found == 0, m);
}

// ------------------------------------------------------------
// Профиль встречи с боссом (ROADMAP 3.2.10, шаг 6 «Уникальности мест и
// встреч»): из двух боссов — много разных боёв, по ключу места и беде
// ближней деревни; тот же мир — тот же бой.
void testBossProfiles() {
    group("профиль встречи с боссом: по ключу места, злее при беде деревни");
    char m[200];
    const auto& list = mobs::bossProfiles();
    bool starts[(u32)mobs::BossStart::Count] = {};
    bool helpers = false;
    for (const auto& p : list) {
        starts[(u32)p.start] = true;
        helpers |= p.helpers > 0 && p.helperMob != mobs::MOB_NONE;
    }
    std::snprintf(m, sizeof(m), "профилей %zu: ждёт %d, спит %d, обходит %d, с помощниками %d",
                  list.size(), starts[0], starts[1], starts[2], helpers);
    check(list.size() >= 3 && starts[0] && starts[1] && starts[2] && helpers, m);

    std::vector<u32> seen(list.size(), 0);
    bool same = true;
    for (u64 k = 1; k <= 400; ++k) {
        const u64 id = content::encounterIdentity(0xB055ull, k * 0x9E3779B97F4A7C15ull);
        const i32 a = mobs::pickBossProfile(id);
        same &= a == mobs::pickBossProfile(id);
        if (a >= 0) ++seen[(usize)a];
    }
    u32 used = 0;
    for (u32 v : seen) used += v > 0;
    std::snprintf(m, sizeof(m), "400 подземелий: профилей в ходу %u из %zu", used, list.size());
    check(same && used == list.size(), m);

    // Злость: тот же ключ — бросается чаще и с подмогой.
    {
        const u64 id = content::encounterIdentity(0xB055ull, 77);
        mobs::BossFight calm, angry;
        mobs::applyBossProfile(calm, id, 0);
        mobs::applyBossProfile(angry, id, 2);
        std::snprintf(m, sizeof(m), "отдых тарана %.2f → %.2f, помощников %u → %u",
                      (double)calm.chargeRestMult, (double)angry.chargeRestMult, calm.helpers, angry.helpers);
        check(calm.profile == angry.profile && angry.wrath == 2 &&
              angry.chargeRestMult < calm.chargeRestMult && angry.helpers > calm.helpers, m);
    }

    // Злость после загрузки (проверяющий #186): деревни вокруг зала
    // игра спрашивает с постройкой по требованию (Settlements::at), а
    // не только построенные (find), — иначе босс, вставший раньше
    // деревень, был бы спокоен при той же беде.
    {
        // Злость заводит сам сеанс, когда строит мир (WorldSession::build).
        const std::string mn = readSource("app/src/main/cpp/src/game/world_session.cpp");
        const usize at = mn.find("spawner->setBossWrath(");
        // Тело — до конца лямбды: окно с запасом захватило бы соседний код.
        const usize end = at == std::string::npos ? std::string::npos : mn.find("\n    });\n", at);
        const std::string body = at == std::string::npos || end == std::string::npos
                                     ? std::string() : mn.substr(at, end - at);
        check(body.find("all->at(world->generator(), sx + dx, sz + dz, worldSeed)") != std::string::npos &&
                  body.find("all->find(") == std::string::npos,
              "злость считается по деревням, построенным по требованию, а не по уже построенным");
    }
}

// ------------------------------------------------------------
// Босс не уходит вслед за игроком и не воскресает.
//
// Деспавн дальше 64 блоков снимал и босса, хотя комментарий рядом
// обещал обратное; а отметка «здесь босс уже стоит» не давала
// поставить его снова до перезапуска. Отметка при этом не
// сохранялась и обнулялась при каждом возвращении в игру: убитый босс
// появлялся заново.
// ------------------------------------------------------------
void testBossStaysAndStaysDead() {
    group("боссы: не пропадают при уходе и не воскресают");

    world::blocks();
    items::items();
    mobs::mobRegistry();
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    {
        constexpr u64 SEED = 0x30551u;
        world::ChunkManager mgr(SEED, 2);
        world::CastleSite castle;
        i32 sx = 0, sz = 0;
        for (i32 r = 0; r < 24 && !castle.exists; ++r)
            for (i32 a = -r; a <= r && !castle.exists; ++a)
                for (i32 b = -r; b <= r && !castle.exists; ++b) {
                    if (std::max(std::abs(a), std::abs(b)) != r) continue;
                    castle = world::castleAt(a, b, SEED, &mgr.generator());
                    sx = a; sz = b;
                }
        check(castle.exists, "замок для проверки нашёлся");
        if (!castle.exists) { jobs::gJobs.stop(); return; }
        const u64 key = mobs::Spawner::siteKey(sx, sz);

        const glm::vec3 near{ (f32)castle.center.x + 0.5f, (f32)castle.center.y + 2.f,
                              (f32)castle.center.z + 0.5f };
        bool ready = loadUntilReady(mgr, near, castle.center.x, castle.center.z);
        check(ready, "мир вокруг замка построен");
        if (!ready) { jobs::gJobs.stop(); return; }

        auto bossesIn = [&](ecs::Registry& reg) {
            std::vector<ecs::Entity> out;
            auto& pool = reg.pool<mobs::MobTag>();
            for (usize i = 0; i < pool.size(); ++i) {
                const ecs::Entity e = pool.entityAt((u32)i);
                if (auto* t = pool.get(e); t && mobs::mobRegistry().get(t->id).isBoss)
                    out.push_back(e);
            }
            return out;
        };

        ecs::Registry reg;
        mobs::Spawner sp;
        world::DayCycle day;
        day.reset(0.5f, 0);
        for (i32 i = 0; i < 12; ++i) sp.update(mgr, nextTick(reg), sim::one({ ecs::Entity{}, near }), day, SEED, 0.5f);
        check(bossesIn(reg).size() == 1, "босс в замке поставлен");

        // ---- Уход ----
        const glm::vec3 away = near + glm::vec3(200.f, 0.f, 0.f);
        for (i32 i = 0; i < 20; ++i) sp.update(mgr, nextTick(reg), sim::one({ ecs::Entity{}, away }), day, SEED, 0.5f);
        check(bossesIn(reg).size() == 1, "игрок ушёл на двести блоков — босс на месте");

        // ---- Смерть ----
        const auto bosses = bossesIn(reg);
        if (!bosses.empty())
            if (auto* ag = reg.get<ecs::AIAgent>(bosses[0])) ag->state = ecs::AIAgent::Dead;
        sp.update(mgr, nextTick(reg), sim::one({ ecs::Entity{}, near }), day, SEED, 0.016f);
        check(sp.bossDefeated(key), "смерть босса замечена");
        for (ecs::Entity e : bossesIn(reg)) reg.destroy(e);
        for (i32 i = 0; i < 12; ++i) sp.update(mgr, nextTick(reg), sim::one({ ecs::Entity{}, near }), day, SEED, 0.5f);
        check(bossesIn(reg).empty(), "убитый босс не появляется снова");

        // ---- Сохранение и возвращение в игру ----
        //
        // Возврат окна — это новый реестр и новый спавнер, а побеждённые
        // приходят из сейва.
        save::ByteWriter w;
        save::serializeBosses(w, &sp);
        mobs::Spawner sp2;
        save::ByteReader rd(w.data());
        check(save::deserializeBosses(rd, &sp2), "список побеждённых прочитан");
        check(sp2.bossDefeated(key), "и в нём этот замок");
        ecs::Registry reg2;
        for (i32 i = 0; i < 12; ++i) sp2.update(mgr, reg2, sim::one({ ecs::Entity{}, near }), day, SEED, 0.5f);
        check(bossesIn(reg2).empty(), "после загрузки убитый босс не воскресает");

        // Без спавнера пишется пустой список, и файл читается.
        save::ByteWriter w0;
        save::serializeBosses(w0, nullptr);
        save::ByteReader r0(w0.data());
        check(save::deserializeBosses(r0, nullptr), "без спавнера список пуст, но цел");
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
void testBossesAndDaylightMonsters() {
    group("боссы в залах, твари при солнце");

    world::blocks();
    items::items();
    mobs::mobRegistry();

    // ---- 1. Днём мир не пустеет ----
    //
    // Враждебные твари ставились только в темноте, и до заката
    // вокруг паслись одни овцы. Ночь от дня отличаться обязана — но
    // не тем, что днём опасности нет вовсе.
    {
        i32 dayHostile = 0, nightHostile = 0, dayTotal = 0;
        std::map<u16, i32> byId;
        for (u32 k = 0; k < 4000; ++k) {
            const world::BiomeId b[] = {
                world::Plains, world::Forest, world::Taiga,
                world::Savanna, world::Desert, world::Mountains,
            };
            const world::BiomeId biome = b[k % 6];
            const u32 rng = k * 2654435761u + 12345u;

            const u16 dayId = mobs::mobIdForBiome(biome, false, rng);
            if (dayId != mobs::MOB_NONE) {
                ++dayTotal;
                const auto& def = mobs::mobRegistry().get(dayId);
                if (def.hostile) { ++dayHostile; byId[dayId]++; }
            }
            const u16 nightId = mobs::mobIdForBiome(biome, true, rng);
            if (nightId != mobs::MOB_NONE &&
                mobs::mobRegistry().get(nightId).hostile) ++nightHostile;
        }
        char m[200];
        std::snprintf(m, sizeof(m),
                      "днём тварей %d из %d выпавших, ночью %d",
                      dayHostile, dayTotal, nightHostile);
        check(true, m);
        check(dayHostile > 0, "днём враждебные твари в таблице есть");
        check(dayHostile * 3 < nightHostile * 2 || dayHostile < nightHostile,
              "но ночью их всё равно больше");

        // И все они действительно ходят при свете: тварь без этого
        // признака спавнер днём отсеет, и таблица соврёт.
        i32 nocturnal = 0;
        for (const auto& kv : byId)
            if (!mobs::mobRegistry().get(kv.first).dayActive) ++nocturnal;
        check(nocturnal == 0,
              "и каждая из дневных помечена как дневная");

        std::snprintf(m, sizeof(m), "дневных видов в таблице: %zu", byId.size());
        check(true, m);
        check(byId.size() >= 3, "и видов их не один");
    }

    // ---- 1б. И спавнер вправду ставит их при солнце ----
    //
    // Таблица может сколько угодно возвращать кабана в полдень:
    // решает всё равно спавнер, а он до сих пор отсекал всё
    // враждебное при свете.
    {
        if (!jobs::gJobs.running()) jobs::gJobs.start(2);
        constexpr u64 SEED = 0xDA7Eu;
        world::ChunkManager mgr(SEED, 2);

        // Ровное место: тварей ставят вокруг игрока, и стоять он
        // должен на земле, а не в скале.
        const world::SpawnSearch flat =
            world::findSpawn(mgr.generator(), SEED, 0, 0);
        check(flat.found, "место для замера нашлось");
        if (flat.found) {
            const glm::vec3 at{ (f32)flat.point.x + 0.5f, (f32)flat.point.y,
                                (f32)flat.point.z + 0.5f };
            bool ready = loadUntilReady(mgr, at, flat.point.x, flat.point.z);
            check(ready, "мир построен");

            if (ready) {
                ecs::Registry reg;
                mobs::Spawner sp;
                world::DayCycle day;
                day.reset(0.5f, 0);        // ровно полдень

                for (i32 i = 0; i < 400; ++i)
                    sp.update(mgr, nextTick(reg), sim::one({ ecs::Entity{}, at }), day, SEED, 0.5f);

                i32 hostile = 0, peaceful = 0;
                std::map<u16, i32> seen;
                auto& pool = reg.pool<mobs::MobTag>();
                for (usize i = 0; i < pool.size(); ++i) {
                    auto* tag = pool.get(pool.entityAt((u32)i));
                    if (!tag) continue;
                    const auto& def = mobs::mobRegistry().get(tag->id);
                    if (def.isBoss) continue;
                    seen[tag->id]++;
                    if (def.hostile) ++hostile; else ++peaceful;
                }
                char m[200];
                std::snprintf(m, sizeof(m),
                              "в полдень поставлено: враждебных %d, мирных %d, "
                              "видов %zu", hostile, peaceful, seen.size());
                check(true, m);
                check(hostile > 0, "днём спавнер ставит враждебных тварей");
                check(peaceful > 0, "и мирных при этом не забывает");
            }
        }
        jobs::gJobs.stop();
    }

    // ---- 2. Новые твари собраны целиком ----
    //
    // Моб без оснастки — это невидимка: он ходит, бьёт и умирает, а
    // на экране его нет.
    {
        for (u16 id : { (u16)mobs::MOB_BOAR, (u16)mobs::MOB_BANDIT }) {
            const auto& def = mobs::mobRegistry().get(id);
            char m[140];
            std::snprintf(m, sizeof(m), "%s: здоровье %.0f, урон %.0f, опыт %llu",
                          def.name, (double)def.maxHealth,
                          (double)def.attackDamage,
                          (unsigned long long)def.xpReward);
            check(true, m);
            check(def.maxHealth > 0.f && def.attackDamage > 0.f,
                  "новая тварь дерётся и её можно убить");
            check(def.dayActive, "и водится при свете");

            const entity::Rig& rig = mobs::rigFor(id);
            check(rig.count > 1, "и у неё есть тело, а не пустая оснастка");
        }
    }

    // ---- 3. Босс стоит в зале, а не в чистом поле ----
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    {
        constexpr u64 SEED = 0x30551u;
        world::ChunkManager mgr(SEED, 2);

        // Ищем замок: до сих пор он был единственным строением, где
        // не стояло никого.
        world::CastleSite castle;
        for (i32 r = 0; r < 24 && !castle.exists; ++r)
            for (i32 a = -r; a <= r && !castle.exists; ++a)
                for (i32 b = -r; b <= r && !castle.exists; ++b) {
                    if (std::max(std::abs(a), std::abs(b)) != r) continue;
                    castle = world::castleAt(a, b, SEED, &mgr.generator());
                }
        check(castle.exists, "замок в мире нашёлся");

        // И дерево-подземелье.
        world::DungeonSite tree;
        for (i32 r = 0; r < 24 && !tree.exists; ++r)
            for (i32 a = -r; a <= r && !tree.exists; ++a)
                for (i32 b = -r; b <= r && !tree.exists; ++b) {
                    if (std::max(std::abs(a), std::abs(b)) != r) continue;
                    tree = world::treeDungeonAt(a, b, SEED, &mgr.generator());
                }
        check(tree.exists, "исполинское дерево с залом нашлось");

        // Босс ставится там, где игрок оказался рядом. Проверяем оба
        // места одним спавнером.
        struct Place { const char* what; glm::ivec3 at; bool have; };
        const Place places[] = {
            { "замок", castle.center, castle.exists },
            { "дерево", tree.center,  tree.exists   },
        };

        for (const Place& p : places) {
            if (!p.have) continue;

            const glm::vec3 near{ (f32)p.at.x + 0.5f, (f32)p.at.y + 2.f,
                                  (f32)p.at.z + 0.5f };
            bool ready = loadUntilReady(mgr, near, p.at.x, p.at.z);
            char m[160];
            std::snprintf(m, sizeof(m), "%s: мир вокруг построен", p.what);
            check(ready, m);
            if (!ready) continue;

            ecs::Registry reg;
            mobs::Spawner sp;
            world::DayCycle day;
            day.reset(0.5f, 0);          // полдень: босса это не касается

            for (i32 i = 0; i < 12; ++i)
                sp.update(mgr, nextTick(reg), sim::one({ ecs::Entity{}, near }), day, SEED, 0.5f);

            // Ищем боссов рядом с залом.
            i32 bosses = 0, inside = 0;
            auto& pool = reg.pool<mobs::MobTag>();
            for (usize i = 0; i < pool.size(); ++i) {
                const ecs::Entity e = pool.entityAt((u32)i);
                auto* tag = pool.get(e);
                auto* tf  = reg.get<ecs::Transform>(e);
                if (!tag || !tf) continue;
                if (!mobs::mobRegistry().get(tag->id).isBoss) continue;
                ++bosses;
                const f32 dx = tf->position.x - (f32)p.at.x;
                const f32 dz = tf->position.z - (f32)p.at.z;
                if (dx * dx + dz * dz < 40.f * 40.f) ++inside;
            }
            std::snprintf(m, sizeof(m), "%s: боссов рядом %d, из них в зале %d",
                          p.what, bosses, inside);
            check(true, m);
            check(bosses > 0, "босс в этом месте появился");
            check(inside == bosses, "и стоит он в зале, а не в поле");
        }
    }

    // ---- 4. Твари ставятся и ВНУТРИ построек ----
    //
    // Точка спавна бралась первой сверху по колонке, то есть всегда
    // на крыше: внутри исполинского дерева не появлялось никого, и
    // подземелье в нём было пустым колодцем с боссом наверху. Этажи
    // населяет гарнизон (updateGarrison); обычный спавн мира берёт
    // только землю — см. testSpawnsStandOnGround.
    {
        constexpr u64 SEED = 0x1B51Du;
        world::ChunkManager mgr(SEED, 2);
        world::DungeonSite tree;
        for (i32 r = 0; r < 24 && !tree.exists; ++r)
            for (i32 a = -r; a <= r && !tree.exists; ++a)
                for (i32 b = -r; b <= r && !tree.exists; ++b) {
                    if (std::max(std::abs(a), std::abs(b)) != r) continue;
                    tree = world::treeDungeonAt(a, b, SEED, &mgr.generator());
                }
        check(tree.exists, "дерево с подземельем нашлось");
        if (tree.exists) {
            const i32 ground = mgr.generator().reliefHeight(tree.center.x,
                                                             tree.center.z);
            const glm::vec3 at{ (f32)tree.center.x + 0.5f, (f32)ground + 2.f,
                                (f32)tree.center.z + 0.5f };
            bool ready = loadUntilReady(mgr, at, tree.center.x, tree.center.z);
            check(ready, "мир вокруг дерева построен");

            if (ready) {
                ecs::Registry reg;
                mobs::Spawner sp;
                world::DayCycle day;
                day.reset(0.02f, 0);     // ночь: обычным тварям нужен мрак

                for (i32 i = 0; i < 200; ++i)
                    sp.update(mgr, nextTick(reg), sim::one({ ecs::Entity{}, at }), day, SEED, 0.5f);

                // Сколько тварей оказалось ВЫШЕ земли, но внутри
                // ствола, — то есть на этажах дерева.
                i32 onFloors = 0, total = 0;
                auto& pool = reg.pool<mobs::MobTag>();
                for (usize i = 0; i < pool.size(); ++i) {
                    const ecs::Entity e = pool.entityAt((u32)i);
                    auto* tag = pool.get(e);
                    auto* tf  = reg.get<ecs::Transform>(e);
                    if (!tag || !tf) continue;
                    if (mobs::mobRegistry().get(tag->id).isBoss) continue;
                    ++total;
                    const f32 dx = tf->position.x - (f32)tree.center.x;
                    const f32 dz = tf->position.z - (f32)tree.center.z;
                    if (dx * dx + dz * dz < 10.f * 10.f &&
                        tf->position.y > (f32)ground + 3.f) ++onFloors;
                }
                char m[160];
                std::snprintf(m, sizeof(m),
                              "тварей вокруг %d, из них на этажах дерева %d",
                              total, onFloors);
                check(true, m);
                check(total > 0, "твари вокруг дерева водятся");
                check(onFloors > 0, "и внутрь ствола они тоже попадают");

                // Гарнизон ушёл с участником — и встаёт снова, когда тот
                // вернётся (проверяющий #186: прежде ячейка помечалась
                // навсегда, и дерево оставалось пустым).
                auto floors = [&]() {
                    i32 n = 0;
                    for (usize i = 0; i < pool.size(); ++i) {
                        const ecs::Entity e = pool.entityAt((u32)i);
                        const auto* tf = reg.get<ecs::Transform>(e);
                        const auto* tag = pool.get(e);
                        if (!tf || !tag || mobs::mobRegistry().get(tag->id).isBoss) continue;
                        const f32 dx = tf->position.x - (f32)tree.center.x;
                        const f32 dz = tf->position.z - (f32)tree.center.z;
                        n += dx * dx + dz * dz < 10.f * 10.f && tf->position.y > (f32)ground + 3.f;
                    }
                    return n;
                };
                const glm::vec3 away = at + glm::vec3(300.f, 0.f, 0.f);
                for (i32 i = 0; i < 8; ++i)
                    sp.update(mgr, nextTick(reg), sim::one({ ecs::Entity{}, away }), day, SEED, 0.5f);
                const i32 gone = floors();
                for (i32 i = 0; i < 12; ++i)
                    sp.update(mgr, nextTick(reg), sim::one({ ecs::Entity{}, at }), day, SEED, 0.5f);
                const i32 back = floors();
                std::snprintf(m, sizeof(m), "на этажах: ушёл — %d, вернулся — %d", gone, back);
                check(gone == 0 && back > 0, m);
            }
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
void testLairHoldsOneBeast() {
    group("логово: область, где водится один-единственный зверь");

    world::blocks();
    items::items();
    mobs::mobRegistry();

    constexpr u64 SEED = 0x1A17;
    jobs::gJobs.start(2);
    world::ChunkManager world(SEED, 3);
    const auto& gen = world.generator();

    // ---- 1. Логова есть, и они редки ----
    //
    // Проверять одно найденное мало: и «логово в каждой ячейке», и
    // «логово нигде» прошли бы такую проверку одинаково.
    world::LairSite found;
    int lairs = 0, cells = 0, onStructures = 0;
    for (i32 sz = -12; sz <= 12; ++sz)
        for (i32 sx = -12; sx <= 12; ++sx) {
            ++cells;
            const world::LairSite l = world::lairAt(sx, sz, SEED, &gen);
            if (!l.exists) continue;
            ++lairs;
            // Логово НЕ ложится на структуру: стая волков на
            // деревенской площади означала бы, что деревня перестала
            // быть местом, куда возвращаются.
            if (world::villageAt(sx, sz, SEED, &gen).exists ||
                world::dungeonAt(sx, sz, SEED, gen).exists ||
                world::treeDungeonAt(sx, sz, SEED, &gen).exists)
                ++onStructures;
            if (!found.exists) found = l;
        }
    {
        char m[140];
        std::snprintf(m, sizeof(m), "ячеек %d, логов %d, поверх структур %d",
                      cells, lairs, onStructures);
        check(true, m);
    }
    check(lairs > 10, "логова в мире есть");
    check(lairs * 3 < cells, "но не в каждой ячейке");
    check(onStructures == 0, "и ни одно не легло поверх структуры");
    check(found.exists, "логово для разбора найдено");
    if (!found.exists) { jobs::gJobs.stop(); return; }
    check(found.kind != world::LairKind::None, "у него есть род");
    check(found.radius >= 40.f, "и радиус, который не проскочишь на бегу");
    check(found.center.y >= world::TerrainGenerator::SEA_LEVEL + 2,
          "логово стоит на суше, а не в море");

    // ---- 2. Границы области ----
    check(world::lairCovering(found.center.x, found.center.z, SEED, &gen).kind
              == found.kind,
          "в середине логова спрашивающему отвечают тем же родом");
    {
        // Точно за границей — либо пусто, либо СОСЕДНЕЕ логово, но не
        // это же самое: иначе радиус ни на что не влияет.
        const world::LairSite out = world::lairCovering(
            found.center.x + (i32)found.radius + 8,
            found.center.z, SEED, &gen);
        check(!out.exists || out.center != found.center,
              "сразу за радиусом это логово уже не отвечает");
    }

    // ---- 3. В логове водится только его зверь, и водится днём ----
    const glm::vec3 playerPos{ (f32)found.center.x + 0.5f,
                               (f32)found.center.y,
                               (f32)found.center.z + 0.5f };
    bool ready = loadUntilReady(world, playerPos, found.center.x, found.center.z);
    check(ready, "земля логова построена");
    if (!ready) { jobs::gJobs.stop(); return; }

    world::DayCycle day;
    day.reset(0.5f);          // полдень: светлее не бывает
    check(!day.isNight(), "на дворе день");

    ecs::Registry reg;
    mobs::Spawner spawner;
    for (int i = 0; i < 300; ++i)
        spawner.update(world, nextTick(reg), sim::one({ ecs::Entity{}, playerPos }), day, SEED, 0.6f);

    int inside = 0, wrongInside = 0, total = 0;
    {
        auto& pool = reg.pool<mobs::MobTag>();
        for (usize i = 0; i < pool.size(); ++i) {
            const ecs::Entity e = pool.entityAt((u32)i);
            auto* t  = pool.get(e);
            auto* tf = reg.get<ecs::Transform>(e);
            if (!t || !tf) continue;
            ++total;
            const world::LairSite l = world::lairCovering(
                (i32)std::floor(tf->position.x),
                (i32)std::floor(tf->position.z), SEED, &gen);
            if (!l.exists || l.center != found.center) continue;
            ++inside;
            const u16 expect =
                l.kind == world::LairKind::Wolves    ? mobs::MOB_WOLF
              : l.kind == world::LairKind::Skeletons ? mobs::MOB_SKELETON
              : l.kind == world::LairKind::Goblins   ? mobs::MOB_GOBLIN
                                                     : mobs::MOB_SLIME;
            if (t->id != expect) ++wrongInside;
        }
    }
    {
        char m[160];
        std::snprintf(m, sizeof(m),
                      "за полторы сотни секунд полудня мобов %d, "
                      "в логове %d, чужих среди них %d",
                      total, inside, wrongInside);
        check(true, m);
    }
    check(inside > 5, "днём в логове появляются звери, а не пустота");
    check(wrongInside == 0, "и все они одного рода — рода логова");

    // ---- 3а. «Шире живой мир» (тяжёлая нагрузка, ROADMAP 3.5.3) ----
    //
    // Тварь в сотне блоков от участника: в обычном круге (64) уходит,
    // в широком (128) живёт. Общий предел — под большую площадь, а
    // густота на чанк та же: баланс от настроек не зависит (Р23).
    {
        char m3a[200];
        check(!spawner.wide() && spawner.spawnRadius() == 40.f && spawner.despawnRadius() == 64.f &&
                  spawner.maxMobsTotal() == 60,
              "по умолчанию — обычный круг и предел");
        const u32 capField = spawner.perChunkCap(false), capLair = spawner.perChunkCap(true);
        spawner.setWide(true);
        check(spawner.spawnRadius() == 80.f && spawner.despawnRadius() == 128.f &&
                  spawner.maxMobsTotal() == 240,
              "шире — круг вдвое, предел под вчетверо большую площадь");
        check(spawner.perChunkCap(false) == capField && spawner.perChunkCap(true) == capLair &&
                  capField == 3 && capLair == 6,
              "густота на чанк с тумблером та же: в поле 3, в логове 6 (Р23)");
        // Поведением, а не числом: та же земля логова, пять минут
        // широкого круга — ни в одном чанке не встаёт больше предела
        // логова (прежде тумблер давал вдвое — 12).
        for (int i = 0; i < 500; ++i)
            spawner.update(world, nextTick(reg), sim::one({ ecs::Entity{}, playerPos }), day, SEED, 0.6f);
        std::snprintf(m3a, sizeof(m3a), "широкий круг: в чанке поставлено не больше %u (предел логова %u)",
                      spawner.maxSpawnedInChunk(), capLair);
        check(spawner.maxSpawnedInChunk() <= capLair && spawner.maxSpawnedInChunk() > 0, m3a);
        ecs::Entity probe{};
        glm::vec3 at{ 0.f };
        {
            auto& pool = reg.pool<mobs::MobTag>();
            for (usize i = 0; i < pool.size() && probe == ecs::Entity{}; ++i) {
                const ecs::Entity e = pool.entityAt((u32)i);
                if (const auto* tf = reg.get<ecs::Transform>(e)) { probe = e; at = tf->position; }
            }
        }
        const glm::vec3 far = at + glm::vec3(100.f, 0.f, 0.f);
        spawner.update(world, nextTick(reg), sim::one({ ecs::Entity{}, far }), day, SEED, 2.1f);
        check(probe != ecs::Entity{} && reg.alive(probe), "шире — тварь в сотне блоков живёт");
        spawner.setWide(false);
        spawner.update(world, nextTick(reg), sim::one({ ecs::Entity{}, far }), day, SEED, 2.1f);
        check(!reg.alive(probe), "выключено — уходит обычным деспавном");
    }

    // ---- 4. Игрок узнаёт, куда попал ----
    ecs::Registry preg;
    player::Player pl;
    // Начинаем ЗА логовом: событие — это вход, а не нахождение
    // внутри.
    const glm::vec3 outside{ (f32)found.center.x + found.radius + 100.f,
                             (f32)found.center.y,
                             (f32)found.center.z + found.radius + 100.f };
    pl.init(preg, outside);
    for (int i = 0; i < 90; ++i)
        pl.update(world, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
    check(pl.lairKind == world::LairKind::None ||
          pl.lairKind != found.kind,
          "снаружи логова про него не сообщают");

    pl.controller.setPosition(playerPos + glm::vec3(0.f, 2.f, 0.f));
    bool told = false;
    for (int i = 0; i < 90 && !told; ++i) {
        pl.update(world, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
        if (pl.enteredLair) told = true;
    }
    check(told, "войдя в логово, игрок о нём узнаёт");
    check(pl.lairKind == found.kind, "и узнаёт именно про этот род");

    bool again = false;
    for (int i = 0; i < 180; ++i) {
        pl.update(world, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
        if (pl.enteredLair) again = true;
    }
    check(!again, "а стоя в нём, слышит об этом один раз, а не всякий миг");

    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Твари на чанк — живые, место павшей отдыхает (COMBAT-001).
//
// Предел тварей на чанк считал появления, а не живых, и не убывал до
// ухода за 320 блоков: днём места занимал скот — ночью у деревни, где
// игрок провёл день, нечисть не появлялась; без «Шире живой мир»
// ушедшие твари навсегда занимали места, и округа пустела, а с ним —
// нет. Решения автора 31 октября 2026: предел по живым, мирные и
// враждебные раздельно, место павшей отдыхает до смены дня и ночи,
// место ушедшей свободно сразу.
// ------------------------------------------------------------
void testMobPlacesAreLiving() {
    group("твари на чанк: живые, мирные и враждебные раздельно, перебитое отдыхает до смены дня и ночи (COMBAT-001)");

    world::blocks();
    items::items();
    mobs::mobRegistry();

    constexpr u64 SEED = 0xC0B1;
    jobs::gJobs.start(2);
    world::ChunkManager world(SEED, 3);
    const auto& gen = world.generator();

    // Место, где и в кольце появления (три чанка) нет ни логова, ни
    // Чёрного леса — там своя густота, — ни моря: ночью тварям нужна
    // суша.
    glm::ivec2 at{ 8, 8 };
    bool clean = false;
    for (i32 k = 0; k < 64 && !clean; ++k) {
        const glm::ivec2 c{ 16 + (k % 8) * 256, 16 + (k / 8) * 256 };
        clean = true;
        for (i32 dz = -3; dz <= 3 && clean; ++dz)
            for (i32 dx = -3; dx <= 3 && clean; ++dx) {
                const i32 x = c.x + dx * world::CHUNK_SIZE, z = c.y + dz * world::CHUNK_SIZE;
                clean = !world::lairCovering(x, z, SEED, &gen).exists && gen.biomeAt(x, z) != world::Blight &&
                        gen.reliefHeight(x, z) > world::TerrainGenerator::SEA_LEVEL + 2;
            }
        if (clean) at = c;
    }
    check(clean, "место без логова, Чёрного леса и моря в кольце появления нашлось");
    const glm::vec3 P{ (f32)at.x + 0.5f, (f32)gen.reliefHeight(at.x, at.y) + 1.f, (f32)at.y + 0.5f };
    auto build = [&](const glm::vec3& where) {
        bool ready = loadUntilReady(world, where, (i32)where.x, (i32)where.z);
        return ready;
    };
    check(build(P), "земля вокруг построена");

    auto hostileNear = [](ecs::Registry& reg, const glm::vec3& c, f32 r) {
        u32 n = 0;
        auto& pool = reg.pool<mobs::MobTag>();
        for (usize i = 0; i < pool.size(); ++i) {
            const ecs::Entity e = pool.entityAt((u32)i);
            const auto* t = reg.get<mobs::MobTag>(e);
            const auto* tf = reg.get<ecs::Transform>(e);
            if (!t || !tf || reg.has<combat::Slain>(e) || !mobs::mobRegistry().get(t->id).hostile) continue;
            const glm::vec2 d{ tf->position.x - c.x, tf->position.z - c.z };
            if (glm::dot(d, d) <= r * r) ++n;
        }
        return n;
    };
    auto run = [&](mobs::Spawner& sp, ecs::Registry& reg, world::DayCycle& day, const glm::vec3& who, f32 secs) {
        for (f32 t = 0.f; t < secs; t += 0.6f)
            sp.update(world, nextTick(reg), sim::one({ ecs::Entity{}, who }), day, SEED, 0.6f);
    };
    const i32 pcx = (i32)std::floor(P.x / world::CHUNK_SIZE), pcz = (i32)std::floor(P.z / world::CHUNK_SIZE);
    char m[200];

    // ---- 1. Ночь после дня у того же места ----
    ecs::Registry reg;
    mobs::Spawner sp;
    world::DayCycle day;
    day.reset(0.5f);
    run(sp, reg, day, P, 300.f);
    day.reset(0.9f);
    run(sp, reg, day, P, 300.f);
    const u32 night = hostileNear(reg, P, 64.f);
    std::snprintf(m, sizeof(m), "полдень пять минут, потом ночь там же: враждебных в 64 блоках %u", night);
    check(night > 0, m);
    check(sp.maxSpawnedInChunk() <= mobs::Spawner::perChunkCap(false),
          "мест одного рода в чанке — не больше предела поля");

    // ---- 2. Перебитое отдыхает до смены дня и ночи ----
    // Полные чанки: в них свободного места не было, и всё, что встанет
    // после боя, встало бы на место павших.
    std::vector<world::ChunkCoord> full;
    for (i32 dz = -3; dz <= 3; ++dz)
        for (i32 dx = -3; dx <= 3; ++dx)
            if (sp.aliveInChunk({ pcx + dx, pcz + dz }, true) == mobs::Spawner::perChunkCap(false))
                full.push_back({ pcx + dx, pcz + dz });
    {
        auto& pool = reg.pool<mobs::MobTag>();
        std::vector<ecs::Entity> foes;
        for (usize i = 0; i < pool.size(); ++i) {
            const ecs::Entity e = pool.entityAt((u32)i);
            if (const auto* t = reg.get<mobs::MobTag>(e); t && mobs::mobRegistry().get(t->id).hostile) foes.push_back(e);
        }
        for (const ecs::Entity e : foes) reg.add(e, combat::Slain{});
        // Спавнер видит павших, потом тела уходят: в общий предел они
        // не идут.
        run(sp, reg, day, P, 0.6f);
        for (const ecs::Entity e : foes) reg.destroy(e);
    }
    run(sp, reg, day, P, 60.f);
    u32 refilled = 0;
    for (const world::ChunkCoord& c : full) refilled += sp.aliveInChunk(c, true);
    std::snprintf(m, sizeof(m), "перебил ночных в %u чанках — через минуту той же ночи там живых %u",
                  (u32)full.size(), refilled);
    check(!full.empty() && refilled == 0, m);
    day.reset(0.5f);
    run(sp, reg, day, P, 6.f);
    day.reset(0.9f);
    run(sp, reg, day, P, 300.f);
    refilled = 0;
    for (const world::ChunkCoord& c : full) refilled += sp.aliveInChunk(c, true);
    std::snprintf(m, sizeof(m), "после смены дня и ночи места свободны: в тех чанках враждебных %u", refilled);
    check(refilled > 0, m);

    // ---- 3. Ушёл и вернулся — с тумблером и без одинаково (Р23) ----
    u32 back[2] = { 0, 0 };
    for (int wide = 0; wide < 2; ++wide) {
        ecs::Registry r;
        mobs::Spawner s;
        s.setWide(wide == 1);
        world::DayCycle d;
        d.reset(0.9f);
        run(s, r, d, P, 240.f);
        const glm::vec3 away = P + glm::vec3(100.f, 0.f, 0.f);
        run(s, r, d, away, 12.f);
        run(s, r, d, P, 240.f);
        // Чанки, которые достаёт и узкий круг появления (40 блоков):
        // густота на чанк одна, а широкий круг населяет и дальние.
        for (i32 dz = -1; dz <= 1; ++dz)
            for (i32 dx = -1; dx <= 1; ++dx) back[wide] += s.aliveInChunk({ pcx + dx, pcz + dz }, true);
    }
    std::snprintf(m, sizeof(m), "ушёл на 100 блоков и вернулся: враждебных мест вокруг без тумблера %u, с ним %u",
                  back[0], back[1]);
    check(back[0] > 0 && back[1] > 0 && back[0] * 2 >= back[1] && back[1] * 2 >= back[0], m);

    jobs::gJobs.stop();
}

// ------------------------------------------------------------
void testDartFliesAndHits() {
    group("железный дротик: летит настильно и бьёт");

    world::blocks();
    items::items();

    check(items::items().get(items::ITEM_IRON_DART).category ==
          items::ItemCategory::Throwable, "дротик — метательный предмет");
    check(items::items().get(items::ITEM_IRON_DART).maxStack >= 16,
          "и носится большой стопкой");

    // Мир настоящий: снаряд на каждом шаге проверяет вокселя, и в
    // несгенерированных чанках он гибнет о «неизвестно» на первом же
    // метре. Игрока с целью ставим высоко над рельефом — там воздух.
    jobs::gJobs.start(2);
    world::ChunkManager world(0x5417, 2);
    bool ready = loadUntilReady(world, { 8.f, 70.f, 8.f }, 8, 8);
    check(ready, "мир построен");
    if (!ready) { jobs::gJobs.stop(); return; }
    const f32 air = (f32)world.generator().reliefHeight(8, 8) + 20.f;

    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(8.5f, air, 8.5f));
    const ecs::Entity me = pl.entity();

    auto* inv = pl.inventory();
    check(inv != nullptr, "инвентарь есть");
    if (!inv) { jobs::gJobs.stop(); return; }
    auto& slot = inv->activeSlot();
    slot.itemId = items::ITEM_IRON_DART;
    slot.count  = 5;

    // ---- Бросок ----
    const items::UseResult r = pl.useItem(
        world, items::INV_HOTBAR_OFFSET + inv->activeHotbar);
    check(r == items::UseResult::Consumed, "дротик брошен");
    check(inv->activeSlot().count == 4, "и списан из стопки");
    check(reg.pool<combat::Projectile>().size() == 1,
          "в мире появился ровно один снаряд");

    {
        auto& pool = reg.pool<combat::Projectile>();
        auto* p = pool.get(pool.entityAt(0));
        check(p != nullptr, "снаряд настоящий");
        if (p) {
            check(!p->affectedByGravity, "летит настильно");
            check(p->ownerEntity == (u32)me, "и помнит, кто бросил");
            check(std::fabs(p->damage.amount - items::DART_DAMAGE) < 0.01f,
                  "урон — свой собственный, не от оружия в руках");
        }
    }

    // ---- Долетает и бьёт ----
    //
    // Цель ставим по курсу: прицел по умолчанию смотрит на север.
    const ecs::Entity target = reg.create();
    {
        ecs::Transform tf;
        tf.position = pl.eyePosition() + glm::vec3(0.f, -0.9f, -6.f);
        reg.add(target, tf);
        reg.add(target, ecs::Health{ 100.f, 100.f, 0.f, 0.f });
        reg.add(target, ecs::Collider{ glm::vec3(0.5f, 0.9f, 0.5f) });
        // Враждебность снаряд определяет по МЕТКЕ, а не по полю
        // Combatant::faction: Faction::of смотрит PlayerTag/EnemyTag
        // /NPCTag и Kind, и цель без метки для него никто.
        reg.add(target, ecs::EnemyTag{});
        reg.add(target, combat::Combatant{});
        reg.add(target, combat::StatusEffects{});
    }

    for (int i = 0; i < 60; ++i) combat::updateProjectiles(world, reg, 1.f / 60.f);

    auto* hp = reg.get<ecs::Health>(target);
    check(hp != nullptr, "цель на месте");
    if (hp) {
        std::printf("       здоровья у цели осталось %.1f\n", (double)hp->current);
        check(hp->current < 100.f, "дротик долетел и ударил");
    }
    check(reg.pool<combat::Projectile>().size() == 0,
          "и на этом снаряд кончился");

    // ---- В того, кто бросил, не попадает ----
    {
        auto* mine = reg.get<ecs::Health>(me);
        check(mine != nullptr, "здоровье игрока есть");
        if (mine) {
            const f32 before = mine->current;
            pl.useItem(world, items::INV_HOTBAR_OFFSET + inv->activeHotbar);
            for (int i = 0; i < 60; ++i)
                combat::updateProjectiles(world, reg, 1.f / 60.f);
            check(mine->current >= before, "бросивший себя не ранит");
        }
    }
    jobs::gJobs.stop();
}

namespace {

// ------------------------------------------------------------
// Заклинания Древа: руны, ледяные иглы, струя огня.
//
// Иглы не крафтятся и не носятся с собой: навык кладёт в сумку
// руну, руна держится в руке как оружие, а каждая игла лепится из
// маны в момент броска. Огонь — струя, пока держат кнопку; она
// жжёт и поджигает то, во что упирается.
// ------------------------------------------------------------


/// Готовый к колдовству игрок высоко над рельефом и мир под ним.
bool spellWorldReady(world::ChunkManager& w) {
    if (loadUntilReady(w, { 8.f, 70.f, 8.f }, 8, 8)) return true;
    return false;
}

ecs::Entity spellTarget(ecs::Registry& reg, const glm::vec3& feet, bool villager = false) {
    const ecs::Entity t = reg.create();
    ecs::Transform tf;
    tf.position = feet;
    reg.add(t, tf);
    reg.add(t, ecs::Health{ 400.f, 400.f, 0.f, 0.f });
    reg.add(t, ecs::Collider{ glm::vec3(0.4f, 0.9f, 0.4f) });
    if (villager) reg.add(t, ecs::NPCTag{});
    else          reg.add(t, ecs::EnemyTag{});
    reg.add(t, combat::Combatant{});
    reg.add(t, combat::StatusEffects{});
    return t;
}

u32 countProjectiles(ecs::Registry& reg) {
    return (u32)reg.pool<combat::Projectile>().size();
}

} // namespace

void testTreeSpells() {
    group("заклинания Древа: иглы из маны и струя огня");

    world::blocks();
    items::items();
    using progression::SkillNodeId;
    char m[200];

    // ---- 1. Узлы и руны ----
    {
        const auto& ice = progression::skillTree().get(SkillNodeId::Wis_IceNeedles);
        const auto& fire = progression::skillTree().get(SkillNodeId::Wis_Flame);
        check(ice.branch == progression::SkillBranch::Wisdom &&
              fire.branch == progression::SkillBranch::Wisdom,
              "оба заклинания — в ветке Мудрости");
        check(ice.parent == SkillNodeId::Wis_ArcaneMind,
              "иглы открываются сразу за запасом маны");
        check(fire.parent == SkillNodeId::Wis_ManaFlow,
              "огонь — за потоком маны: струя пьёт ману непрерывно");

        for (u16 rune : { (u16)items::ITEM_RUNE_ICE_NEEDLES, (u16)items::ITEM_RUNE_FLAME }) {
            const auto& d = items::items().get(rune);
            check(d.category == items::ItemCategory::Weapon && d.bound && d.value == 0,
                  "руна надевается как оружие, привязана к навыку и ничего не стоит");
            check(combat::isTreeSpell(d.payload.weaponId), "и держит заклинание Древа");
        }
        check(combat::weapons().get(combat::WEAPON_FLAME).style == combat::AttackStyle::Stream,
              "огонь — струя, а не снаряд");
    }

    jobs::gJobs.start(2);
    world::ChunkManager world(0x5BE11, 2);
    if (!spellWorldReady(world)) {
        check(false, "мир построен");
        jobs::gJobs.stop();
        return;
    }
    const f32 air = (f32)world.generator().reliefHeight(8, 8) + 20.f;

    ecs::Registry reg;
    // Огонь мира — у сеанса, сервисом реестра (RC-01): здесь свой.
    world::FireField fire;
    reg.setService<world::FireField>(&fire);
    player::Player pl;
    pl.init(reg, glm::vec3(8.5f, air, 8.5f));
    const ecs::Entity me = pl.entity();
    auto* tree = reg.get<progression::SkillTree>(me);
    auto* inv  = pl.inventory();
    auto* eq   = reg.get<combat::EquippedWeapon>(me);
    auto* mana = reg.get<ecs::Mana>(me);
    check(tree && inv && eq && mana, "у игрока есть Древо, сумка, рука и мана");
    if (!tree || !inv || !eq || !mana) { jobs::gJobs.stop(); return; }

    // ---- 2. Руна приходит и уходит вместе с навыком ----
    {
        check(combat::syncSpellRunes(reg, me) == 0 &&
              inv->countOf(items::ITEM_RUNE_ICE_NEEDLES) == 0,
              "невыученное заклинание руны не даёт");
        tree->ranks[(u16)SkillNodeId::Wis_IceNeedles] = 1;
        check(combat::syncSpellRunes(reg, me) == items::ITEM_RUNE_ICE_NEEDLES,
              "выучил иглы — руна выдана");
        const i32 slot = inv->findItem(items::ITEM_RUNE_ICE_NEEDLES);
        check(slot >= (i32)items::INV_HOTBAR_OFFSET &&
              slot < (i32)(items::INV_HOTBAR_OFFSET + items::INV_HOTBAR_SLOTS),
              "и лежит в поясе, откуда её надевают");
        check(combat::syncSpellRunes(reg, me) == 0 &&
              inv->countOf(items::ITEM_RUNE_ICE_NEEDLES) == 1,
              "повторная сверка второй руны не даёт");
        check(!pl.dropItem((u32)slot), "руну не выбросить: она знание, а не вещь");

        check(pl.useItem(world, (u32)slot) == items::UseResult::Equipped &&
              eq->weaponId == combat::WEAPON_ICE_NEEDLES,
              "руна надевается как оружие");
        check(combat::syncSpellRunes(reg, me) == 0 &&
              inv->countOf(items::ITEM_RUNE_ICE_NEEDLES) == 0,
              "руна в руке — новой в сумку не кладётся");

        tree->ranks[(u16)SkillNodeId::Wis_IceNeedles] = 0;
        combat::syncSpellRunes(reg, me);
        check(eq->weaponId == combat::WEAPON_NONE,
              "навык сброшен — заклинание уходит и из рук");
    }

    // ---- 3. Ледяные иглы: веер из маны ----
    const glm::vec3 north{ 0.f, 0.f, -1.f };
    const glm::vec3 origin = pl.controller.state().position + glm::vec3(0.f, 1.3f, 0.f);
    auto attack = [&](bool pressed, bool held, f32 dt, int frames) {
        combat::CombatAction act;
        for (int i = 0; i < frames; ++i) {
            combat::CombatInput in;
            in.attackPressed = pressed && i == 0;
            in.attackHeld = held;
            combat::updateCombat(world, reg, nullptr, me, origin, north, in, dt, act);
        }
        return act;
    };
    {
        tree->ranks[(u16)SkillNodeId::Wis_IceNeedles] = 3;
        eq->weaponId = combat::WEAPON_ICE_NEEDLES;
        mana->current = mana->max;
        const f32 before = mana->current;

        attack(true, false, 1.f / 60.f, 12);
        const u32 n = countProjectiles(reg);
        std::snprintf(m, sizeof(m), "залп третьего ранга — %u игл", n);
        check(n == combat::iceNeedleCount(3) && n == 5, m);
        check(before - mana->current > 1.f, "и за него заплачено маной");

        f32 widest = 0.f;
        bool allNeedles = true, allCold = true;
        auto& pool = reg.pool<combat::Projectile>();
        for (usize i = 0; i < pool.size(); ++i) {
            const auto* p = pool.get(pool.entityAt((u32)i));
            if (!p) continue;
            allNeedles &= p->needle && p->shardColor != 0 && p->isSpell;
            allCold &= p->damage.type == combat::DamageType::Frost &&
                       p->damage.slowAmount > 0.f && p->damage.slowDuration > 0.f;
            const f32 c = glm::dot(glm::normalize(p->velocity), north);
            widest = std::max(widest, std::acos(std::min(1.f, c)));
        }
        check(allNeedles, "каждая — игла, бьющаяся вдребезги");
        check(allCold, "и холодная: морозит и замедляет");
        check(widest > 0.05f && widest < 0.25f, "летят веером, но в сторону прицела");

        // Цель по курсу: игла долетает, ранит и замедляет.
        const ecs::Entity t = spellTarget(reg, origin + glm::vec3(0.f, -0.9f, -8.f));
        for (int i = 0; i < 60; ++i) combat::updateProjectiles(world, reg, 1.f / 60.f);
        const auto* th = reg.get<ecs::Health>(t);
        const auto* ts = reg.get<combat::StatusEffects>(t);
        check(th && th->current < th->max, "иглы долетели и ранили");
        check(ts && ts->slowTime > 0.f, "и цель замедлена холодом");
        reg.destroy(t);

        // Без маны игла не лепится.
        for (int i = 0; i < 60; ++i) combat::updateProjectiles(world, reg, 1.f / 60.f);
        // Кнопку держат: иначе проверка прошла бы и при сломанной
        // цене — первое нажатие тонет в откате прошлого залпа.
        mana->current = 0.f;
        attack(true, true, 1.f / 60.f, 40);
        check(countProjectiles(reg) == 0, "без маны игл нет: ледышек про запас не бывает");

        // Невыученное не колдуется, даже если руна ещё в руке.
        mana->current = mana->max;
        tree->ranks[(u16)SkillNodeId::Wis_IceNeedles] = 0;
        attack(true, true, 1.f / 60.f, 40);
        check(countProjectiles(reg) == 0, "навык сброшен — руна в руке молчит");
    }

    // ---- 4. Струя огня ----
    {
        tree->ranks[(u16)SkillNodeId::Wis_Flame] = 1;
        eq->weaponId = combat::WEAPON_FLAME;
        mana->current = mana->max;
        mana->regen = 0.f;
        fire.reset();

        const ecs::Entity t = spellTarget(reg, origin + glm::vec3(0.f, -0.9f, -3.f));
        const f32 m0 = mana->current;
        attack(true, true, 1.f / 60.f, 60);
        auto* ws = reg.get<combat::WeaponState>(me);
        const auto* th = reg.get<ecs::Health>(t);
        const auto* ts = reg.get<combat::StatusEffects>(t);
        const f32 spent = m0 - mana->current;
        std::snprintf(m, sizeof(m), "секунда струи стоит %.1f маны", (double)spent);
        check(spent > 8.f && spent < 20.f, m);
        check(ws && ws->streaming, "пока держат — струя идёт");
        check(th && th->current < th->max, "всё в конусе горит");
        check(ts && ts->burnTime > 0.f && ts->burnDps >= 4.f,
              "и продолжает гореть после — жарко, а не десятой долей тика");
        check(countProjectiles(reg) == 0, "снарядов струя не пускает");

        const f32 m1 = mana->current;
        attack(false, false, 1.f / 60.f, 30);
        check(ws && !ws->streaming && mana->current == m1,
              "отпустил — струя гаснет и мана больше не уходит");

        mana->current = 0.5f;
        attack(true, true, 1.f / 60.f, 30);
        check(ws && !ws->streaming, "кончилась мана — кончился огонь");

        // Горящий пылает: частицы огня на теле.
        world::particles().reset();
        fire.update(world, reg, 0.f, 0.2f);
        check(world::particles().liveCount() > 0, "горящая цель пылает");
        reg.destroy(t);
    }

    // ---- 5. Огонь на поверхности ----
    {
        fire.reset();
        const i32 gx = 8, gz = 8;
        const i32 gy = world.generator().reliefHeight(gx, gz);
        // Верхний твёрдый блок колонки: на нём и разведём.
        i32 top = gy + 8;
        while (top > 0 && !world::blocks().get(world.getVoxel(gx, top, gz)).isSolid) --top;
        const glm::ivec3 base{ gx, top, gz }, cell{ gx, top + 1, gz };
        const u16 cellBlock = world.getVoxel(cell.x, cell.y, cell.z);
        const bool dry = !world::blocks().get(cellBlock).isLiquid();

        // Струя, направленная под ноги, поджигает землю сама.
        {
            const glm::vec3 low{ (f32)gx + 0.5f, (f32)top + 1.f + 1.3f, (f32)gz + 0.5f };
            const glm::vec3 down = glm::normalize(glm::vec3(0.f, -0.8f, -0.6f));
            mana->current = mana->max;
            combat::CombatAction act;
            for (int i = 0; i < 30; ++i) {
                combat::CombatInput in;
                in.attackHeld = true;
                combat::updateCombat(world, reg, nullptr, me, low, down, in,
                                     1.f / 60.f, act);
            }
            check(fire.liveCount() > 0, "струя в землю — земля горит");
            fire.reset();
        }

        check(!fire.ignite(world, base, base + glm::ivec3(0, 2, 0),
                                     (u32)me, combat::Faction::Player),
              "гореть можно только на грани блока");
        check(!fire.ignite(world, base + glm::ivec3(0, -1, 0), base,
                                     (u32)me, combat::Faction::Player),
              "и не внутри твёрдого");
        if (dry) {
            check(fire.ignite(world, base, cell, (u32)me, combat::Faction::Player),
                  "грань под открытым небом загорается");
            check(fire.liveCount() == 1, "одно пятно");
            fire.ignite(world, base, cell, (u32)me, combat::Faction::Player);
            check(fire.liveCount() == 1, "повторный поджог его подпитывает, не множит");

            // Кто стоит в огне — горит. Житель — нет: убийство деревни
            // из-за перекинувшегося огня игрок бы себе не выбрал.
            const glm::vec3 feet{ (f32)cell.x + 0.5f, (f32)cell.y, (f32)cell.z + 0.5f };
            const ecs::Entity foe = spellTarget(reg, feet);
            const ecs::Entity folk = spellTarget(reg, feet, true);
            for (int i = 0; i < 20; ++i) fire.update(world, reg, 0.f, 1.f / 30.f);
            const auto* fh = reg.get<ecs::Health>(foe);
            const auto* vh = reg.get<ecs::Health>(folk);
            check(fh && fh->current < fh->max, "враг, стоящий в пламени, обожжён");
            check(vh && vh->current == vh->max, "житель — нет");
            check(!fire.glows().empty(), "огонь светит");
            // Свет пятна — в сетке чанка (ROADMAP 3.5.10): террейну он
            // светит оттуда, точечным — только моделям.
            {
                bool fixedGlow = false;
                for (const world::FireGlow& g : fire.glows()) fixedGlow |= g.fixed;
                check(fixedGlow, "свет пятна помечен как стоящий на месте");
                std::vector<world::LightSeed> seeds;
                world.lightSourcesNear({ cell.x >> 5, cell.z >> 5 }, seeds);
                bool atCell = false;
                for (const world::LightSeed& s : seeds)
                    atCell |= s.cell == cell && s.color == world::FireField::LIGHT_COLOR &&
                              (s.level == world::FireField::LIGHT_FUEL ||
                               s.level == world::FireField::LIGHT_BARE);
                check(atCell, "и стоит источником в сетке чанка — в клетке пламени");
            }
            reg.destroy(foe);
            reg.destroy(folk);

            // Дождь гасит открытое пламя вчетверо быстрее.
            if (fire.spots()[0].open) {
                for (int i = 0; i < 90; ++i) fire.update(world, reg, 1.f, 1.f / 30.f);
                check(fire.liveCount() == 0, "ливень гасит огонь под открытым небом");
            }
        }

        // Погасший огонь уходит из сетки: список пуст не позже чем
        // через LIGHT_EVERY.
        fire.reset();
        for (f32 t = 0.f; t <= world::FireField::LIGHT_EVERY + 0.1f; t += 1.f / 30.f)
            fire.update(world, reg, 0.f, 1.f / 30.f);
        {
            std::vector<world::LightSeed> seeds;
            world.lightSourcesNear({ base.x >> 5, base.z >> 5 }, seeds);
            check(seeds.empty(), "погасший огонь из сетки ушёл");
        }

        // Места под пятна ограничены: сорок первое вытесняет самое
        // догоревшее, а не растит список.
        fire.reset();
        u32 lit = 0;
        for (i32 dx = -8; dx <= 8 && lit < world::FireField::MAX + 8; ++dx)
            for (i32 dz = -8; dz <= 8 && lit < world::FireField::MAX + 8; ++dz) {
                const i32 x = gx + dx, z = gz + dz;
                i32 y = gy + 8;
                while (y > 0 && !world::blocks().get(world.getVoxel(x, y, z)).isSolid) --y;
                if (fire.ignite(world, { x, y, z }, { x, y + 1, z },
                                          (u32)me, combat::Faction::Player)) ++lit;
            }
        std::snprintf(m, sizeof(m), "поджогов %u, горит %u", lit, fire.liveCount());
        check(lit > world::FireField::MAX && fire.liveCount() == world::FireField::MAX, m);
    }

    // ---- 6. Горящий гаснет в воде ----
    {
        const glm::vec3 feet = origin + glm::vec3(3.f, -0.9f, 0.f);
        const ecs::Entity t = spellTarget(reg, feet);
        auto* se = reg.get<combat::StatusEffects>(t);
        se->burnTime = 5.f;
        se->burnDps = 4.f;
        const glm::ivec3 mid{ (i32)std::floor(feet.x), (i32)std::floor(feet.y + 0.9f),
                              (i32)std::floor(feet.z) };
        world.setVoxel(mid.x, mid.y, mid.z, world::WATER);
        fire.update(world, reg, 0.f, 1.f / 30.f);
        check(se->burnTime == 0.f, "нырнувший гаснет");
        world.setVoxel(mid.x, mid.y, mid.z, world::AIR);
        reg.destroy(t);
    }

    fire.reset();
    world::particles().reset();
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Одна прибавка Резонанса на залп; смена оружия стоит фазу (COMBAT-002).
//
// Каждая игла залпа давала свою прибавку — и та, чей урон съела
// неуязвимость: шкала иглами росла втрое–впятеро быстрее меча, а смена
// оружия шкалу не трогала — «залп игл → топор → финишер». Решения
// автора 31 октября 2026: одна прибавка на залп и только при уроне,
// смена оружия — минус фаза.
// ------------------------------------------------------------
void testResonanceOneGainPerVolley() {
    group("бой: Резонанс — одна прибавка на залп и только при уроне, смена оружия стоит фазу (COMBAT-002)");

    world::blocks();
    items::items();
    mobs::mobRegistry();
    combat::weapons();

    jobs::gJobs.start(2);
    world::ChunkManager world(0x5BE11, 2);
    if (!spellWorldReady(world)) {
        check(false, "мир построен");
        jobs::gJobs.stop();
        return;
    }
    const f32 air = (f32)world.generator().reliefHeight(8, 8) + 20.f;

    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(8.5f, air, 8.5f));
    const ecs::Entity me = pl.entity();
    auto* rs = reg.get<combat::ResonanceState>(me);
    check(rs != nullptr, "у героя есть шкала");
    if (!rs) { jobs::gJobs.stop(); return; }
    const glm::vec3 origin = pl.controller.state().position + glm::vec3(0.f, 1.3f, 0.f);

    // Два снаряда, каждый в свою цель: одного залпа — или сами по себе.
    auto shoot = [&](u32 volley, bool invulnerable) {
        rs->value = 0.f;
        rs->stack = 0;
        f32 dealt = 0.f;
        std::vector<ecs::Entity> targets;
        for (const f32 dx : { -2.f, 2.f }) {
            const glm::vec3 at = origin + glm::vec3(dx, -0.9f, -8.f);
            const ecs::Entity t = spellTarget(reg, at);
            if (invulnerable) reg.get<ecs::Health>(t)->invulnTime = 100.f;
            targets.push_back(t);
            combat::ProjectileSpawnParams p{};
            p.weaponId      = combat::WEAPON_ICE_NEEDLES;
            p.origin        = origin;
            p.direction     = glm::normalize(at + glm::vec3(0.f, 0.9f, 0.f) - origin);
            p.ownerEntity   = (u32)me;
            p.ownerFaction  = combat::Faction::of(reg, me);
            p.damage.amount = 10.f;
            p.damage.type   = combat::DamageType::Frost;
            p.damage.sourceEntity = (u32)me;
            p.speed         = 30.f;
            p.volley        = volley;
            combat::spawnProjectile(reg, p);
        }
        for (int i = 0; i < 60; ++i) combat::updateProjectiles(world, reg, 1.f / 60.f);
        for (const ecs::Entity t : targets) {
            if (const auto* h = reg.get<ecs::Health>(t)) dealt += h->max - h->current;
            reg.destroy(t);
        }
        return std::pair<f32, f32>{ dealt, rs->value };
    };
    char m[200];
    {
        const auto [dealt, gained] = shoot(rs->newVolley(), false);
        std::snprintf(m, sizeof(m), "залп ранил две цели (%.0f урона) — прибавка %.0f, одна", (double)dealt,
                      (double)gained);
        check(dealt > 15.f && gained > 0.f && gained <= combat::RESONANCE_PER_CRIT + 0.01f, m);
    }
    {
        const auto [dealt, gained] = shoot(0, false);
        std::snprintf(m, sizeof(m), "два отдельных выстрела по двум целям — две прибавки (%.0f)", (double)gained);
        check(dealt > 15.f && gained >= 2.f * combat::RESONANCE_PER_HIT - 0.01f, m);
    }
    {
        const auto [dealt, gained] = shoot(rs->newVolley(), true);
        check(dealt == 0.f && gained == 0.f, "удар, съеденный неуязвимостью, прибавки не даёт");
    }

    // ---- Смена оружия — минус фаза ----
    {
        auto* eq = reg.get<combat::EquippedWeapon>(me);
        check(eq != nullptr, "у героя есть рука");
        if (eq) {
            const glm::vec3 north{ 0.f, 0.f, -1.f };
            auto tick = [&] {
                combat::CombatAction act;
                combat::updateCombat(world, reg, nullptr, me, origin, north, combat::CombatInput{},
                                     1.f / 60.f, act);
            };
            eq->weaponId = combat::WEAPON_IRON_SWORD;
            tick();
            for (int i = 0; i < 12 && !rs->finisherReady; ++i) rs->onHit(false);
            const f32 full = rs->value;
            const i32 stack = rs->stack;
            tick();
            check(rs->finisherReady && rs->value > full - 1.f, "то же оружие — шкала цела");
            eq->weaponId = combat::WEAPON_NONE;
            tick();
            const f32 perStack = combat::RESONANCE_MAX / (f32)combat::RESONANCE_MAX_STACKS;
            std::snprintf(m, sizeof(m), "сменил оружие: шкала %.0f → %.0f, фаза %d → %d", (double)full,
                          (double)rs->value, stack, rs->stack);
            check(rs->value < full - perStack + 1.f && rs->value > full - perStack - 1.f &&
                      rs->stack == stack - 1 && !rs->finisherReady,
                  m);

            // Поломка оружия фазы не стоит (уточнение автора 31 октября
            // 2026): рука с кулаком — не смена оружия игроком. Меч на
            // последнем ударе ломается настоящим ударом героя по цели.
            eq->weaponId = combat::WEAPON_IRON_SWORD;
            eq->wear = (u16)(items::wieldedMaxDurability(*eq) - 1);
            tick();
            for (int i = 0; i < 12 && !rs->finisherReady; ++i) rs->onHit(false);
            const f32 whole = rs->value;
            const i32 phases = rs->stack;
            pl.update(world, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
            const glm::vec3 feet = pl.controller.state().position;
            const glm::vec3 look = pl.lookDir();
            const ecs::Entity dummy =
                spellTarget(reg, feet + glm::normalize(glm::vec3(look.x, 0.f, look.z)) * 1.3f);
            for (int i = 0; i < 40 && eq->weaponId != combat::WEAPON_NONE; ++i) {
                player::PlayerInput in;
                in.attackPressed = i == 0;
                pl.update(world, in, 1.f / 60.f, 0.f, 0.f);
            }
            tick();
            const auto* dh = reg.get<ecs::Health>(dummy);
            std::snprintf(m, sizeof(m), "меч сломался о цель (урон %.1f): в руке %u, шкала %.0f → %.0f, "
                          "фаза %d → %d", dh ? (double)(dh->max - dh->current) : 0.0,
                          (unsigned)eq->weaponId, (double)whole, (double)rs->value, phases, rs->stack);
            check(eq->weaponId == combat::WEAPON_NONE && rs->value > whole - 1.f && rs->stack == phases, m);
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Лава жжёт (ROADMAP 3.2.10, слово автора 15 октября 2026: «сейчас она
// вообще не наносит урон»). Прежде `inLava` контроллера читали только
// «где лечь узелку» и «последняя опора»: в лаве можно было стоять
// сколько угодно.
void testLavaBurns() {
    group("лава жжёт: ожог раз в срок, горение после, предмет сгорает; паутина рвётся и будит");

    world::blocks();
    items::items();
    char m[200];

    const hazards::LavaRules& r = hazards::lavaRules();
    std::snprintf(m, sizeof(m), "числа из content/hazards.toml: ожог %.1f раз в %.2f с, "
                  "горение %.1f/с на %.1f с", (double)r.damage, (double)r.interval,
                  (double)r.burnDps, (double)r.burnTime);
    check(r.damage > 0.f && r.interval > 0.f && r.burnTime > 0.f && r.burnDps > 0.f, m);

    jobs::gJobs.start(2);
    world::ChunkManager world(0x1A7A, 2);
    if (!spellWorldReady(world)) {
        check(false, "мир построен");
        jobs::gJobs.stop();
        return;
    }
    const f32 air = (f32)world.generator().reliefHeight(8, 8) + 20.f;
    ecs::Registry reg;

    // ---- 1. Ноги в лаве — ожог и горение ----
    const glm::vec3 feet{ 8.5f, air, 8.5f };
    const glm::ivec3 cell{ 8, (i32)std::floor(air), 8 };
    const ecs::Entity t = spellTarget(reg, feet);
    auto* hp = reg.get<ecs::Health>(t);
    auto* se = reg.get<combat::StatusEffects>(t);
    check(!hazards::bodyInLava(world, feet, 0.9f), "до лавы тело не в лаве");
    check(hazards::burnInLava(world, reg, 1.f / 30.f) == 0 && hp->current == hp->max,
          "вне лавы — не жжёт");

    world.setVoxel(cell.x, cell.y, cell.z, world::LAVA);
    check(hazards::bodyInLava(world, feet, 0.9f), "ноги в лаве — тело в лаве");
    const f32 h0 = hp->current;
    check(hazards::burnInLava(world, reg, 1.f / 30.f) == 1, "ступил в лаву — ожог сразу");
    std::snprintf(m, sizeof(m), "ожог снял %.1f", (double)(h0 - hp->current));
    check(hp->current < h0, m);
    check(se->burnTime > 0.f && se->burnDps > 0.f, "и тело горит");

    // Не каждый такт: ожог — раз в срок.
    const f32 h1 = hp->current;
    check(hazards::burnInLava(world, reg, 1.f / 30.f) == 0 && hp->current == h1,
          "следующий такт — без второго ожога");
    u32 burns = 0;
    for (f32 time = 0.f; time < r.interval * 4.f + 0.01f; time += 1.f / 30.f)
        burns += hazards::burnInLava(world, reg, 1.f / 30.f);
    std::snprintf(m, sizeof(m), "за %.2f с в лаве — ожогов %u", (double)(r.interval * 4.f), burns);
    check(burns >= 3 && burns <= 5, m);

    // Середина в лаве — тоже в лаве (нырнул с головой).
    world.setVoxel(cell.x, cell.y, cell.z, world::AIR);
    const glm::ivec3 mid{ 8, (i32)std::floor(air + 0.9f), 8 };
    world.setVoxel(mid.x, mid.y, mid.z, world::LAVA);
    check(hazards::bodyInLava(world, feet, 0.9f), "середина тела в лаве — в лаве");
    world.setVoxel(mid.x, mid.y, mid.z, world::AIR);

    // ---- 2. Вышел — догорает, но лава больше не жжёт ----
    {
        se->lavaHurt = 0.f;
        const f32 h2 = hp->current;
        check(hazards::burnInLava(world, reg, 1.f / 30.f) == 0 && hp->current == h2,
              "вышел из лавы — ожогов нет");
        check(se->burnTime > 0.f, "но тело ещё горит");
        combat::tickStatuses(reg, 0.5f);
        check(hp->current < h2, "и горение отнимает здоровье");
    }

    // ---- 3. Мёртвых лава не жжёт ----
    {
        const ecs::Entity dead = spellTarget(reg, feet);
        reg.get<ecs::Health>(dead)->current = 0.f;
        world.setVoxel(cell.x, cell.y, cell.z, world::LAVA);
        se->lavaHurt = 1000.f;   // живого держим в сроке — считаем только мёртвого
        check(hazards::burnInLava(world, reg, 1.f / 30.f) == 0, "мёртвое тело не обжигается");
        reg.destroy(dead);
    }

    // ---- 4. В лаву путь не ведёт ----
    {
        // Твёрдое дно, на нём — лава по колено: без правила поиск пути
        // считал бы клетку полом.
        const i32 gx = 12, gz = 12;
        const i32 gy = world.generator().reliefHeight(gx, gz) + 30;
        world.setVoxel(gx, gy - 1, gz, world::STONE);
        for (i32 y = gy; y < gy + 3; ++y) world.setVoxel(gx, y, gz, world::AIR);
        world::VoxelReader rd(world);
        world::ai::MoveParams mp;
        check(world::ai::isStandable(rd, gx, gy, gz, mp), "на камне стоят");
        world.setVoxel(gx, gy, gz, world::LAVA);
        world::VoxelReader rd2(world);
        check(!world::ai::isStandable(rd2, gx, gy, gz, mp), "в лаве по колено — не стоят: путь её обходит");
        world.setVoxel(gx, gy, gz, world::AIR);
    }

    // ---- 4. Предмет в лаве сгорает, узелок павшего — нет ----
    {
        items::ItemStack st;
        st.itemId = items::ITEM_IRON_INGOT;
        st.count  = 1;
        const ecs::Entity drop = items::spawnPickup(reg, feet + glm::vec3(0.f, 0.3f, 0.f), st);
        const ecs::Entity bag  = items::spawnPickup(reg, feet + glm::vec3(0.f, 0.3f, 0.f), st);
        if (auto* pk = reg.get<items::ItemPickup>(bag)) pk->waits = true;
        items::updatePickups(world, reg, sim::Participants{}, 1.f / 30.f);
        check(!reg.alive(drop), "слиток, упавший в лаву, сгорел");
        check(reg.alive(bag) && reg.get<items::ItemPickup>(bag) != nullptr,
              "узелок павшего героя ждёт — его лава не трогает");
        if (reg.alive(bag)) reg.destroy(bag);
    }

    // ---- 5. Паутина: сквозная, рвётся и будит ----
    //
    // Своя нить, а не вязкая паутина соседних игр (CLAUDE.md,
    // «Оригинальность»): не держит, но задевший её герой её рвёт, и
    // твари рядом идут на звук.
    {
        const hazards::WebRules& w = hazards::webRules();
        std::snprintf(m, sizeof(m), "порванную паутину слышно в %.0f блоках", (double)w.alarm);
        check(w.alarm >= 4.f && w.alarm <= 24.f, m);
        // Тварь рядом стоит, как стояла; другая — далеко.
        auto idleMob = [&](const glm::vec3& at) {
            const ecs::Entity e = reg.create();
            reg.add(e, ecs::Transform{ at });
            mobs::MobTag tag;
            tag.id = mobs::MOB_SKELETON;
            reg.add(e, tag);
            reg.add(e, mobs::MobAI{});
            reg.add(e, ecs::AIAgent{});
            return e;
        };
        const ecs::Entity nearMob = idleMob(feet + glm::vec3(w.alarm * 0.5f, 0.f, 0.f));
        const ecs::Entity farMob  = idleMob(feet + glm::vec3(w.alarm * 2.f, 0.f, 0.f));
        world.setVoxel(cell.x, cell.y + 1, cell.z, world::PROP_COBWEB);
        se->slowTime = 0.f;
        const sim::ParticipantView pv{ t, feet };
        std::vector<hazards::WebTear> torn;
        check(hazards::tearWebs(world, sim::one(pv), torn) == 1 && torn.size() == 1 && torn[0].by == t,
              "задел паутину головой — порвал");
        check(world.getVoxel(cell.x, cell.y + 1, cell.z) == world::AIR, "паутины на месте нет");
        check(se->slowTime == 0.f, "и она не держит: замедления нет");
        const u32 woke = torn.empty() ? 0u : mobs::raiseAlarm(reg, t, torn[0].at, w.alarm);
        const auto* na = reg.get<ecs::AIAgent>(nearMob);
        const auto* nai = reg.get<mobs::MobAI>(nearMob);
        std::snprintf(m, sizeof(m), "на звук идёт %u тварь: ближняя — в погоне за героем, дальняя стоит", woke);
        check(woke == 1 && na && na->state == ecs::AIAgent::Chase && nai && nai->target == t &&
              reg.get<ecs::AIAgent>(farMob)->state == ecs::AIAgent::Idle, m);
        std::vector<hazards::WebTear> again;
        check(hazards::tearWebs(world, sim::one(pv), again) == 0, "второй раз рвать нечего");
        reg.destroy(nearMob);
        reg.destroy(farMob);
    }

    world.setVoxel(cell.x, cell.y, cell.z, world::AIR);
    reg.destroy(t);
    world::particles().reset();
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Удар начинается раньше, чем попадает.
//
// Так выглядел удар твари до этой ревизии, дословно: откат истёк —
// урон применён — звук — поза, всё в одном кадре. Между «тварь
// решила ударить» и «игрок потерял здоровье» не проходило ни
// секунды. У жителей было то же самое, и там вдобавок не было позы
// удара вовсе: стражник рубил волка, не шевельнув рукой.
//
// Отсюда следовало главное: уклоняться было не от чего. Рывок,
// выносливость, отбрасывание, кадры неуязвимости и станы написаны и
// работают — пользоваться ими незачем, если удар нельзя увидеть
// заранее, потому что заранее его не существует.
// ------------------------------------------------------------
void testAttacksAnnounceThemselves() {
    group("бой: удар объявляется заранее");

    world::blocks();
    items::items();
    mobs::mobRegistry();
    npc::npcRegistry();

    // Часы мира: распорядок жителя считается по ним. По умолчанию они
    // стоят на 0.30 суток — рабочие часы, как было до распорядка.
    world::DayCycle day;

    char m[220];

    // ---- 1. Замах есть у КАЖДОГО, кто бьёт ----
    //
    // Ноль здесь означал бы «бьёт мгновенно» — ровно то, что чинится.
    // Проверяется по всему реестру, а не по списку: дыру создаёт как
    // раз тварь, которую забыли внести в список.
    {
        u32 instant = 0;
        const char* firstBad = nullptr;
        for (u16 id = mobs::MOB_NONE + 1; id < mobs::MOB_COUNT; ++id) {
            const mobs::MobDef& d = mobs::mobRegistry().get(id);
            if (d.attackDamage <= 0.f && d.slamDamage <= 0.f) continue;
            if (d.windupTime > 0.05f) continue;
            ++instant;
            if (!firstBad) firstBad = d.name;
        }
        std::snprintf(m, sizeof(m),
                      "ни одна тварь не бьёт мгновенно%s%s",
                      firstBad ? ", а бьёт: " : "",
                      firstBad ? firstBad : "");
        check(instant == 0, m);

        // Замахи РАЗНЫЕ: по длительности видно, с кем имеешь дело.
        const f32 wolf   = mobs::mobRegistry().get(mobs::MOB_WOLF).windupTime;
        const f32 warden = mobs::mobRegistry().get(mobs::MOB_BOSS_WARDEN).windupTime;
        const f32 goblin = mobs::mobRegistry().get(mobs::MOB_GOBLIN).windupTime;
        check(goblin < wolf && wolf < warden,
              "мелкое бьёт быстрее тяжёлого: гоблин < волк < Страж");
        check(mobs::mobRegistry().get(mobs::MOB_BOSS_WARDEN).slamWindupMult > 1.f,
              "удар по площади объявляется дольше обычного");
    }

    // ---- 2. Замах отводит руку НАЗАД, удар проносит вперёд ----
    //
    // Знак и есть вся разница между «предупреждением» и «сообщением
    // об уже случившемся».
    {
        combat::SwingState sw;
        check(sw.pose() == 0.f && !sw.winding(), "в покое замаха нет");

        sw.begin(0.40f);
        check(sw.winding(), "замах начался");
        sw.tick(0.10f);
        const f32 early = sw.pose();
        sw.tick(0.20f);
        const f32 late = sw.pose();
        check(early < 0.f && late < 0.f, "во время замаха рука отведена НАЗАД");
        check(late < early, "и отводится дальше по мере приближения удара");
        // Замедление: к середине замаха рука отведена уже на три
        // четверти и остаток срока почти стои́т. Это ожидание в
        // отведённом положении и есть телеграф — по равномерному
        // отводу момент удара не прочитать.
        combat::SwingState ease;
        ease.begin(1.0f);
        ease.tick(0.50f);
        const f32 atHalf = -ease.pose();
        ease.tick(0.25f);
        const f32 atThreeQuarters = -ease.pose();
        std::snprintf(m, sizeof(m),
                      "к середине замаха рука отведена на %.0f%%, "
                      "а не на половину", (double)atHalf * 100.0);
        check(atHalf > 0.65f, m);
        check(atThreeQuarters - atHalf < atHalf,
              "и дальше почти стои́т: рука ЖДЁТ, а не ползёт равномерно");

        check(!sw.tick(0.09f), "до конца замаха попадания нет");
        check(sw.tick(0.05f),  "попадание приходит по истечении замаха");
        check(sw.pose() > 0.f, "после попадания рука идёт СКВОЗЬ цель");
        check(!sw.winding(),   "и замах закончен");

        // Ровно один раз: удар не должен приходить каждый кадр.
        check(!sw.tick(0.05f), "второй раз тот же замах не попадает");

        // Проводка гаснет сама.
        for (int i = 0; i < 120; ++i) sw.tick(1.f / 60.f);
        check(sw.pose() == 0.f && !sw.busy(), "рука возвращается в покой");

        // Оборванный замах не попадает НИКОГДА.
        combat::SwingState cut;
        cut.begin(0.20f);
        cut.tick(0.15f);
        cut.cancel();
        bool everStruck = false;
        for (int i = 0; i < 120; ++i) everStruck |= cut.tick(1.f / 60.f);
        check(!everStruck, "оборванный замах не доходит до цели");
    }

    // ---- 3. Настоящий бой: отойти за время замаха ----
    jobs::gJobs.start(2);
    {
        constexpr u64 SEED = 0x5717Au;
        world::ChunkManager world(SEED, 2);
        bool ready = loadUntilReady(world, { 8.f, 70.f, 8.f }, 8, 8);
        check(ready, "мир построен");
        if (!ready) { jobs::gJobs.stop(); return; }

        const i32 F = world.generator().reliefHeight(8, 8) + 6;
        for (i32 z = -40; z <= 40; ++z)
            for (i32 x = -40; x <= 40; ++x) {
                world.setVoxel(x, F - 1, z, world::STONE);
                for (i32 y = F; y < F + 6; ++y)
                    world.setVoxel(x, y, z, world::AIR);
            }

        // Чучело: всё, что нужно, чтобы быть добычей и получать урон.
        auto makeDummy = [&](ecs::Registry& reg, const glm::vec3& at) {
            const ecs::Entity e = reg.create();
            ecs::Transform tf; tf.position = at;        reg.add(e, tf);
            ecs::Velocity  v{};                          reg.add(e, v);
            ecs::Health    h; h.max = 1000.f; h.current = 1000.f; reg.add(e, h);
            reg.add(e, ecs::PlayerTag{});
            reg.add(e, combat::StatusEffects{});
            reg.add(e, combat::Combatant{});
            return e;
        };

        const glm::vec3 dummyAt { 8.5f, (f32)F, 8.5f };
        const mobs::MobDef& wolfDef = mobs::mobRegistry().get(mobs::MOB_WOLF);

        // ---- 3a. Стоящему достаётся ----
        f32 hitAfter = -1.f;
        {
            ecs::Registry reg;
            const ecs::Entity dummy = makeDummy(reg, dummyAt);
            const ecs::Entity wolf  = mobs::spawnMob(
                world, reg, mobs::MOB_WOLF,
                dummyAt + glm::vec3(1.0f, 0.f, 0.f));
            check(wolf.valid(), "волк на месте");
            if (!wolf.valid()) { jobs::gJobs.stop(); return; }

            auto* dh = reg.get<ecs::Health>(dummy);
            const f32 dt = 1.f / 60.f;
            for (int i = 0; i < 60 * 6 && hitAfter < 0.f; ++i) {
                auto* dtf = reg.get<ecs::Transform>(dummy);
                mobs::updateMobs(world, reg, sim::one({ dummy, dtf->position }), dt);
                combat::tickStatuses(reg, dt);
                if (dh->current < 1000.f) hitAfter = (f32)i * dt;
            }
            check(hitAfter > 0.f, "волк добирается до неподвижной цели");
        }

        // ---- 3b. Замах слышно и видно ДО урона ----
        //
        // Главная проверка. Между началом замаха (тварь встала,
        // рука отведена) и попаданием обязан пройти ровно замах, а не
        // ноль кадров.
        {
            ecs::Registry reg;
            const ecs::Entity dummy = makeDummy(reg, dummyAt);
            const ecs::Entity wolf  = mobs::spawnMob(
                world, reg, mobs::MOB_WOLF,
                dummyAt + glm::vec3(1.0f, 0.f, 0.f));
            if (!wolf.valid()) { jobs::gJobs.stop(); return; }

            auto* dh  = reg.get<ecs::Health>(dummy);
            auto* wai = reg.get<mobs::MobAI>(wolf);
            const f32 dt = 1.f / 60.f;

            f32 warnedAt = -1.f, hurtAt = -1.f;
            for (int i = 0; i < 60 * 6 && hurtAt < 0.f; ++i) {
                auto* dtf = reg.get<ecs::Transform>(dummy);
                mobs::updateMobs(world, reg, sim::one({ dummy, dtf->position }), dt);
                combat::tickStatuses(reg, dt);
                if (warnedAt < 0.f && wai->swing.winding()) warnedAt = (f32)i * dt;
                if (dh->current < 1000.f) hurtAt = (f32)i * dt;
            }
            check(warnedAt >= 0.f, "волк сперва замахивается");
            const f32 warning = hurtAt - warnedAt;
            std::snprintf(m, sizeof(m),
                          "на реакцию даётся %.0f мс (замах волка %.0f мс)",
                          (double)warning * 1000.0,
                          (double)wolfDef.windupTime * 1000.0);
            check(warning > wolfDef.windupTime * 0.8f, m);
        }

        // ---- 3c. Кто отошёл за время замаха — цел ----
        //
        // То, ради чего всё и делалось: рывок и шаг назад впервые
        // что-то значат.
        {
            ecs::Registry reg;
            const ecs::Entity dummy = makeDummy(reg, dummyAt);
            const ecs::Entity wolf  = mobs::spawnMob(
                world, reg, mobs::MOB_WOLF,
                dummyAt + glm::vec3(1.0f, 0.f, 0.f));
            if (!wolf.valid()) { jobs::gJobs.stop(); return; }

            auto* dh  = reg.get<ecs::Health>(dummy);
            auto* dtf = reg.get<ecs::Transform>(dummy);
            auto* wai = reg.get<mobs::MobAI>(wolf);
            const f32 dt = 1.f / 60.f;

            bool dodgedOnce = false;
            for (int i = 0; i < 60 * 8; ++i) {
                // Увидел замах — отскочил. Ровно то, что делает игрок.
                if (wai->swing.winding() && !dodgedOnce) {
                    dtf->position = dummyAt + glm::vec3(0.f, 0.f, 14.f);
                    dodgedOnce = true;
                }
                mobs::updateMobs(world, reg, sim::one({ dummy, dtf->position }), dt);
                combat::tickStatuses(reg, dt);
                if (dodgedOnce) break;
            }
            check(dodgedOnce, "замах удалось заметить");

            // Досчитываем замах до конца, оставаясь далеко.
            f32 tookDamage = 0.f;
            for (int i = 0; i < 60; ++i) {
                mobs::updateMobs(world, reg, sim::one({ dummy, dtf->position }), dt);
                combat::tickStatuses(reg, dt);
                tookDamage = 1000.f - dh->current;
                if (!wai->swing.busy()) break;
            }
            check(tookDamage <= 0.f,
                  "отскочивший за время замаха урона не получает");
            // И новый замах на пустое место не начинается: промах
            // обязан означать «цель ушла», а не «тварь машет в
            // воздух от нечего делать».
            check(!wai->swing.winding(),
                  "и на цель в четырнадцати метрах волк не замахивается");
        }

        // ---- 3d. Оглушение обрывает занесённый удар ----
        {
            ecs::Registry reg;
            const ecs::Entity dummy = makeDummy(reg, dummyAt);
            const ecs::Entity wolf  = mobs::spawnMob(
                world, reg, mobs::MOB_WOLF,
                dummyAt + glm::vec3(1.0f, 0.f, 0.f));
            if (!wolf.valid()) { jobs::gJobs.stop(); return; }

            auto* dh  = reg.get<ecs::Health>(dummy);
            auto* dtf = reg.get<ecs::Transform>(dummy);
            auto* wai = reg.get<mobs::MobAI>(wolf);
            auto* wse = reg.get<combat::StatusEffects>(wolf);
            const f32 dt = 1.f / 60.f;

            bool stunnedIt = false;
            for (int i = 0; i < 60 * 8 && !stunnedIt; ++i) {
                mobs::updateMobs(world, reg, sim::one({ dummy, dtf->position }), dt);
                combat::tickStatuses(reg, dt);
                if (wai->swing.winding() && wse) {
                    wse->stunTime = 0.8f;
                    stunnedIt = true;
                }
            }
            check(stunnedIt, "волка удалось оглушить в замахе");
            const f32 before = dh->current;
            for (int i = 0; i < 40; ++i) {
                mobs::updateMobs(world, reg, sim::one({ dummy, dtf->position }), dt);
                combat::tickStatuses(reg, dt);
            }
            check(dh->current >= before,
                  "оглушённый в замахе не доводит удар");
        }

        // ---- 4. Житель бьёт по тому же правилу ----
        //
        // Одно правило на всех, кто бьёт, а не два похожих.
        {
            ecs::Registry reg;
            const ecs::Entity guard = npc::spawnNpc(
                world, reg, npc::NPC_GUARD, { 8.5f, (f32)F, 8.5f }, 1);
            const ecs::Entity wolf = mobs::spawnMob(
                world, reg, mobs::MOB_WOLF, { 11.0f, (f32)F, 8.5f });
            check(guard.valid() && wolf.valid(), "стражник и волк на месте");
            if (!guard.valid() || !wolf.valid()) { jobs::gJobs.stop(); return; }

            auto* gai = reg.get<npc::NpcAI>(guard);
            auto* whp = reg.get<ecs::Health>(wolf);
            const f32 full = whp->current;
            const glm::vec3 nowhere { 500.f, (f32)F, 500.f };
            const f32 dt = 1.f / 60.f;

            bool sawWindup = false;
            f32  hurtAt = -1.f, warnedAt = -1.f;
            for (int i = 0; i < 60 * 8 && hurtAt < 0.f; ++i) {
                npc::updateNpcs(world, reg, sim::one({ ecs::Entity{}, nowhere }), day, dt);
                mobs::updateMobs(world, reg, sim::one({ ecs::Entity{}, nowhere }), dt);
                combat::tickStatuses(reg, dt);
                if (!sawWindup && gai->swing.winding()) {
                    sawWindup = true;
                    warnedAt = (f32)i * dt;
                }
                if (whp->current < full) hurtAt = (f32)i * dt;
            }
            check(sawWindup, "стражник замахивается, а не бьёт мгновенно");
            check(hurtAt < 0.f || hurtAt > warnedAt,
                  "и урон приходит ПОСЛЕ замаха, а не вместе с ним");
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Десять оружий — десять движений.
//
// anim::poseFor на любую атаку делала ровно одно: обе руки одинаково
// вперёд. Кинжал, двуручный топор, копьё, лук и посох были одним
// движением, отличавшимся только длительностью. По ТЗ у игры десять
// классов оружия; фактически был один, у которого десять таблиц
// чисел.
// ------------------------------------------------------------
void testWeaponsSwingDifferently() {
    group("бой: у каждого оружия своя дуга");

    combat::weapons();
    char m[220];

    const entity::Rig& rig = player::rig();

    // Кисть бьющей руки в заданной точке дуги.
    auto handAt = [&](anim::AttackShape shape, f32 a) {
        anim::AnimState st;
        st.attack = a;
        st.attackShape = shape;
        entity::Pose pose;
        anim::poseFor(rig, pose, st);
        entity::ResolvedPart p[entity::MAX_PARTS];
        const u8 n = entity::resolve(rig, pose, glm::vec3(0.f), 0.f,
                                     p, entity::MAX_PARTS);
        glm::vec3 hand{0.f};
        u8 w = 0;
        for (u8 i = 0; i < rig.count && w < n; ++i) {
            if (!rig.parts[i].visible) continue;
            if (rig.parts[i].role == entity::PartRole::LowerArmR) hand = p[w].center;
            ++w;
        }
        return hand;
    };

    // ---- 1. Каждое оружие несёт форму ----
    {
        u32 shapeless = 0;
        const char* firstBad = nullptr;
        for (u16 id = combat::WEAPON_NONE + 1; id < combat::WEAPON_COUNT; ++id) {
            const combat::WeaponDef& d = combat::weapons().get(id);
            if (d.shape != anim::AttackShape::None) continue;
            ++shapeless;
            if (!firstBad) firstBad = d.name;
        }
        std::snprintf(m, sizeof(m), "у каждого оружия есть своя дуга%s%s",
                      firstBad ? ", а нет у: " : "", firstBad ? firstBad : "");
        check(shapeless == 0, m);
        check(combat::weapons().get(combat::WEAPON_NONE).shape
                  != anim::AttackShape::None,
              "и у пустой руки тоже: безоружный бьёт кулаком");
    }

    // ---- 2. Меч, топор и копьё — три РАЗНЫХ движения ----
    //
    // Не «разные числа в таблице», а разное положение руки: именно
    // его видит игрок, и именно по нему отличает оружие, не читая
    // подписи.
    {
        const anim::AttackShape kinds[] = {
            anim::AttackShape::Slash, anim::AttackShape::Chop,
            anim::AttackShape::Thrust, anim::AttackShape::Stab,
            anim::AttackShape::Draw,  anim::AttackShape::Cast,
        };
        constexpr u32 N = sizeof(kinds) / sizeof(kinds[0]);
        u32 tooAlike = 0;
        f32 closest = 1e9f;
        for (u32 i = 0; i < N; ++i)
            for (u32 j = i + 1; j < N; ++j) {
                // Сравниваем ВСЮ дугу, а не одну точку: два движения
                // могут сойтись в замахе и разойтись в ударе.
                f32 apart = 0.f;
                for (int k = -1; k <= 1; k += 2) {
                    const f32 a = (f32)k;
                    apart = std::max(apart,
                        glm::length(handAt(kinds[i], a) - handAt(kinds[j], a)));
                }
                closest = std::min(closest, apart);
                if (apart < 0.12f) ++tooAlike;
            }
        std::snprintf(m, sizeof(m),
                      "ни одна пара дуг не совпадает (ближайшие — %.0f см)",
                      (double)closest * 100.0);
        check(tooAlike == 0, m);
    }

    // ---- 3. Дуга идёт НАЗАД, потом ВПЕРЁД ----
    //
    // Модель смотрит в +Z. Замах уводит кисть назад, удар проносит
    // вперёд; обратный порядок — это и был прежний код, где удар
    // проигрывался задом наперёд.
    {
        struct Case { anim::AttackShape s; const char* name; };
        const Case cases[] = {
            { anim::AttackShape::Slash,  "меч"    },
            { anim::AttackShape::Chop,   "топор"  },
            { anim::AttackShape::Thrust, "копьё"  },
            { anim::AttackShape::Stab,   "кинжал" },
        };
        for (const Case& c : cases) {
            const f32 back  = handAt(c.s, -1.f).z;
            const f32 rest  = handAt(c.s,  0.f).z;
            const f32 front = handAt(c.s, +1.f).z;
            std::snprintf(m, sizeof(m),
                          "%s: замах уводит кисть назад, удар — вперёд",
                          c.name);
            check(back < rest && front > rest, m);
        }
        // Копьё достаёт дальше всех — на то оно и копьё.
        check(handAt(anim::AttackShape::Thrust, 1.f).z >
              handAt(anim::AttackShape::Stab,   1.f).z,
              "копьём выпад длиннее, чем кинжалом");
        // Топор приходит сверху: в замахе кисть выше всего.
        check(handAt(anim::AttackShape::Chop, -1.f).y >
              handAt(anim::AttackShape::Slash, -1.f).y,
              "топор заносится выше меча");
    }

    // ---- 4. Покой остаётся покоем ----
    {
        anim::AnimState idle;
        entity::Pose a, b;
        anim::poseFor(rig, a, idle);
        idle.attackShape = anim::AttackShape::Chop;   // формы мало, нужен замах
        anim::poseFor(rig, b, idle);
        f32 diff = 0.f;
        for (u8 i = 0; i < rig.count; ++i)
            diff = std::max(diff, glm::length(a.euler[i] - b.euler[i]));
        check(diff < 1e-5f, "без удара форма оружия позу не трогает");
    }

    // ---- 5. Замах игрока отводит руку, а не выносит вперёд ----
    //
    // Проверяется машина состояний оружия: swingAnim знаковый, и на
    // фазе замаха он ОТРИЦАТЕЛЕН.
    {
        const std::string src =
            readSource("app/src/main/cpp/src/combat/combat_controller.cpp");
        check(!src.empty(), "исходник боя прочитан");
        check(src.find("wstate->swingAnim = -(1.f - left * left);")
                  != std::string::npos,
              "на замахе рука отводится назад (знак минус)");
        const std::string ren =
            readSource("app/src/main/cpp/src/render/npc_renderer.cpp");
        check(ren.find("glm::clamp(ws->swingAnim, -1.f, 1.f)")
                  != std::string::npos,
              "рендер не срезает половину дуги обрезкой в [0,1]");
    }
}

// ------------------------------------------------------------
// Попадание чувствуется, и бонусы за крит доходят до ближнего боя.
//
// Толчка камеры в проекте не было вовсе: попадание, крит, добивание,
// удар по игроку и падение с обрыва не двигали кадр ни на пиксель.
//
// А ещё applyHits считал крит по «голому» def.critChance: бонусы
// Древа и ступени Резонанса в ближнем бою не участвовали, и там же
// затиралось зачарование Sharpness. Игрок вкладывал очки и ресурсы в
// то, что не работает.
// ------------------------------------------------------------
void testHitsHaveWeight() {
    group("бой: попадание имеет вес");

    combat::weapons();

    // ---- 1. Отдача камеры ----
    {
        render::Camera cam;
        check(cam.shakeTrauma() == 0.f, "в покое камеру не трясёт");
        check(glm::length(cam.shakeOffset()) == 0.f, "и не смещает");

        cam.addShake(1.f);
        check(cam.shakeTrauma() > 0.99f, "удар копит отдачу");
        const f32 strong = glm::length(cam.shakeOffset());
        check(strong > 0.f, "и смещает глаз");
        check(strong < 0.5f, "но не настолько, чтобы мешать целиться");

        // От КВАДРАТА: слабый удар почти не виден, сильный бьёт
        // заметно. Линейная зависимость сделала бы укус овцы таким же
        // событием, как удар Стража.
        render::Camera half;
        half.addShake(0.5f);
        half.tickShake(0.001f);
        const f32 weak = glm::length(half.shakeOffset());
        check(weak * 3.f < strong,
              "вдвое слабее удар — заметно слабее четверти отдачи");

        // Гаснет сама, и за разумное время.
        for (int i = 0; i < 60; ++i) cam.tickShake(1.f / 60.f);
        check(cam.shakeTrauma() == 0.f, "за секунду отдача гаснет полностью");
        check(glm::length(cam.shakeOffset()) == 0.f, "и смещение вместе с ней");

        // Больше единицы не копится: сотня ударов подряд не должна
        // выбрасывать камеру из головы.
        render::Camera many;
        for (int i = 0; i < 100; ++i) many.addShake(0.5f);
        check(many.shakeTrauma() <= 1.f, "отдача ограничена сверху");

        // Прицел НЕ трясётся: иначе бой станет менее читаемым ровно
        // там, где должен стать более читаемым.
        render::Camera aim;
        aim.setYawPitch(0.7f, 0.2f);
        const glm::vec3 before = aim.forward();
        aim.addShake(1.f);
        aim.tickShake(0.016f);
        check(glm::length(aim.forward() - before) < 1e-6f,
              "тряска не уводит прицел");
    }

    // ---- 2. Отдача копится от УРОНА, а не от числа источников ----
    {
        const std::string src =
            readSource("app/src/main/cpp/src/player/player.cpp");
        check(!src.empty(), "исходник игрока прочитан");
        check(src.find("void Player::noticeImpacts") != std::string::npos,
              "боль игрока замечается в одном месте");
        check(src.find("taken / maxHp") != std::string::npos,
              "и меряется долей полосы, а не перечнем источников");
        const std::string mn = readSource("app/src/main/cpp/src/main.cpp");
        check(mn.find("cam.addShake(player->takeCameraShake() * cfg::settingsConst().cameraShake);")
                  != std::string::npos,
              "накопленное доходит до камеры");
        // Загрузку на сеанс кладёт WorldSession::applyLoaded.
        check(readSource("app/src/main/cpp/src/game/world_session.cpp")
                      .find("who.resyncImpactBaseline();") != std::string::npos,
              "а здоровье из сейва за урон не считается");
    }

    // ---- 3. Крит и Sharpness доходят до ближнего боя ----
    {
        const std::string src =
            readSource("app/src/main/cpp/src/combat/combat_controller.cpp");
        check(src.find("d.isCritical   = rollCritical(critChance,")
                  != std::string::npos,
              "крит считается по НАСЧИТАННОМУ шансу, а не по таблице оружия");
        check(src.find("d.criticalMult = critMult;") != std::string::npos,
              "и множитель крита — тоже");
        check(src.find("enchThis.primary = d;") == std::string::npos,
              "основа удара больше не затирается незачарованной");
        check(src.find("DamageInstance& d = enchThis.primary;")
                  != std::string::npos,
              "урон считается ОТ зачарованной основы");
    }

    // ---- 4. Sharpness и правда прибавляет ----
    {
        combat::DamageInstance base{};
        base.amount = 10.f;
        combat::Enchantment sharp{ combat::EnchantmentId::Sharpness, 3 };
        const combat::EnchantResult r = combat::applyEnchantment(base, sharp);
        check(r.primary.amount > base.amount * 1.2f,
              "Sharpness III заметно усиливает основной урон");
    }
}

// ------------------------------------------------------------
// След от удара.
//
// До этой итерации самое частое действие игры кончалось ничем.
// Обычное попадание давало звук и толчок камеры, слом блока — ОДИН
// ЛИШЬ звук, смерть твари — позу и лут, приземление — ничего вовсе.
// В точке, куда пришёлся удар, мир не отвечал.
//
// Проверяется здесь именно это: что осколки летят оттуда, куда
// ударили, что цвет им даёт НАСТОЯЩИЙ блок и НАСТОЯЩАЯ оснастка, что
// пул не растёт без края и что все четыре повода подключены к общему
// расчёту, а не к одному месту в игроке.
// ------------------------------------------------------------
void testHitsLeaveAMark() {
    group("след от удара: осколки попадания, слома и приземления");

    world::blocks();
    items::items();
    mobs::mobRegistry();

    using world::Burst;
    using world::Particle;
    using world::Particles;

    auto unitDot = [](const glm::vec3& a, const glm::vec3& b) {
        const f32 la = glm::length(a), lb = glm::length(b);
        if (la < 1e-6f || lb < 1e-6f) return 0.f;
        return glm::dot(a, b) / (la * lb);
    };
    auto red   = [](u32 c) { return (i32)((c >> 24) & 0xFFu); };
    auto green = [](u32 c) { return (i32)((c >> 16) & 0xFFu); };
    auto blue  = [](u32 c) { return (i32)((c >>  8) & 0xFFu); };

    // ---- 1. Разлёт слушается направления удара ----
    {
        Burst b{};
        b.origin = { 10.f, 70.f, 10.f };
        b.dir    = { 0.f, 0.f, 1.f };
        b.count  = 32;
        b.speed  = 5.f;
        b.size   = 0.1f;
        b.life   = 0.5f;
        b.color  = 0xFF4020FFu;

        Particles narrow;
        b.spread = 0.f;
        narrow.emit(b);

        i32 along = 0, total = 0;
        for (const Particle& q : narrow.items()) {
            if (!q.alive) continue;
            ++total;
            if (unitDot(q.vel, b.dir) > 0.999f) ++along;
        }
        check(total == (i32)b.count,
              "в горсти ровно столько осколков, сколько заказано");
        check(along == total,
              "при нулевом разбросе все летят строго вдоль удара");

        Particles wide;
        b.spread = 1.f;
        wide.emit(b);
        i32 back = 0, wideTotal = 0;
        for (const Particle& q : wide.items()) {
            if (!q.alive) continue;
            ++wideTotal;
            if (unitDot(q.vel, b.dir) < 0.f) ++back;
        }
        char m[160];
        std::snprintf(m, sizeof(m), "при полном разбросе назад летит %d из %d",
                      back, wideTotal);
        check(back * 5 > wideTotal, m);
    }

    // ---- 2. Пул не растёт без края ----
    {
        Particles p;
        Burst b{};
        b.origin = { 0.f, 70.f, 0.f };
        b.count = 24; b.speed = 4.f; b.size = 0.1f; b.life = 5.f;
        b.color = 0xFFFFFFFFu;
        for (i32 i = 0; i < 200; ++i) p.emit(b);

        char m[170];
        std::snprintf(m, sizeof(m),
                      "после 200 горстей (%u осколков) в пуле %u при потолке %u",
                      200u * 24u, (u32)p.items().size(), Particles::MAX);
        check(p.items().size() == Particles::MAX, m);
        check(p.liveCount() <= Particles::MAX, "и живых не больше потолка");
        check(p.liveCount() > 0, "и они при этом есть");
    }

    // ---- 3. Цвет берёт настоящий блок ----
    {
        const world::BlockDef& stone = world::blocks().get(world::STONE);
        const world::BlockDef& grass = world::blocks().get(world::GRASS);

        world::particles().reset();
        world::blockBreakBurst({ 4, 68, 7 }, world::STONE);

        i32 n = 0, offColor = 0;
        f32 sumR = 0.f, sumG = 0.f, sumB = 0.f;
        for (const Particle& q : world::particles().items()) {
            if (!q.alive) continue;
            ++n;
            sumR += (f32)red(q.color);
            sumG += (f32)green(q.color);
            sumB += (f32)blue(q.color);
            // Каждый осколок — оттенок ТОГО ЖЕ блока.
            if (std::abs(red(q.color) - red(stone.color)) > 48) ++offColor;
        }
        check(n > 0, "слом блока рождает щепки");
        check(offColor == 0, "и все они — оттенки этого самого блока");

        const f32 stoneR = sumR / std::max(1, n);
        const f32 stoneG = sumG / std::max(1, n);
        const f32 stoneB = sumB / std::max(1, n);

        world::particles().reset();
        world::blockBreakBurst({ 4, 68, 7 }, world::GRASS);
        f32 gR = 0.f, gG = 0.f, gB = 0.f; i32 gn = 0;
        for (const Particle& q : world::particles().items()) {
            if (!q.alive) continue;
            ++gn;
            gR += (f32)red(q.color); gG += (f32)green(q.color); gB += (f32)blue(q.color);
        }
        gR /= std::max(1, gn); gG /= std::max(1, gn); gB /= std::max(1, gn);

        char m[220];
        std::snprintf(m, sizeof(m),
                      "щепки камня в среднем (%.0f %.0f %.0f), травы — (%.0f %.0f %.0f)",
                      (double)stoneR, (double)stoneG, (double)stoneB,
                      (double)gR, (double)gG, (double)gB);
        // Если бы цвет был константой в коде частиц, эти два числа
        // совпали бы. Разница и есть доказательство, что он взят из
        // реестра блоков.
        check(std::fabs(stoneG - gG) > 12.f || std::fabs(stoneR - gR) > 12.f ||
              std::fabs(stoneB - gB) > 12.f, m);
        (void)grass;
    }

    // ---- 4. Приземление: пыль поднимает только падение ----
    {
        world::particles().reset();
        world::landingBurst({ 8.f, 64.f, 8.f }, world::GRASS, 3.f);
        check(world::particles().liveCount() == 0,
              "шаг со ступеньки пыли не поднимает");

        world::landingBurst({ 8.f, 64.f, 8.f }, world::GRASS, 12.f);
        const u32 soft = world::particles().liveCount();
        world::particles().reset();
        world::landingBurst({ 8.f, 64.f, 8.f }, world::GRASS, 30.f);
        const u32 hard = world::particles().liveCount();

        char m[170];
        std::snprintf(m, sizeof(m),
                      "падение с высоты поднимает %u пылинок, лёгкое — %u",
                      hard, soft);
        check(soft > 0 && hard > soft, m);

        // Приземление в воздухе (ноги над пустотой) пыли не даёт:
        // поднимать её неоткуда.
        world::particles().reset();
        world::landingBurst({ 8.f, 64.f, 8.f }, world::AIR, 30.f);
        check(world::particles().liveCount() == 0,
              "а из воздуха пыль не поднимается");
    }

    // ---- 5. Крит виден глазами, а не только числом ----
    {
        world::particles().reset();
        world::woundBurst({ 3.f, 70.f, 3.f }, { 1.f, 0.f, 0.f },
                          0x805030FFu, 0.3f, /*critical=*/false);
        const u32 plain = world::particles().liveCount();

        world::particles().reset();
        world::woundBurst({ 3.f, 70.f, 3.f }, { 1.f, 0.f, 0.f },
                          0x805030FFu, 0.3f, /*critical=*/true);
        const u32 crit = world::particles().liveCount();

        i32 golden = 0;
        for (const Particle& q : world::particles().items()) {
            if (!q.alive) continue;
            if (red(q.color) > 180 && green(q.color) > 120 && blue(q.color) < 130)
                ++golden;
        }
        char m[190];
        std::snprintf(m, sizeof(m),
                      "крит даёт %u осколков против %u и %d золотых искр",
                      crit, plain, golden);
        check(crit > plain && golden > 0, m);

        // Сила удара читается по густоте горсти.
        world::particles().reset();
        world::woundBurst({ 3.f, 70.f, 3.f }, { 1.f, 0.f, 0.f },
                          0x805030FFu, 0.05f, false);
        const u32 weak = world::particles().liveCount();
        world::particles().reset();
        world::woundBurst({ 3.f, 70.f, 3.f }, { 1.f, 0.f, 0.f },
                          0x805030FFu, 1.0f, false);
        const u32 strong = world::particles().liveCount();
        std::snprintf(m, sizeof(m),
                      "искр от слабого удара %u, от сильного %u", weak, strong);
        check(strong > weak * 2, m);
    }

    // ---- 6. Цвет существа берётся у его оснастки ----
    {
        entity::Rig rig{};
        rig.count = 3;
        rig.parts[0].role = entity::PartRole::Root;
        rig.parts[0].visible = false;
        rig.parts[1].role = entity::PartRole::Head;
        rig.parts[1].size = { 2.f, 2.f, 2.f };
        rig.parts[1].color = 0x112233FFu;
        rig.parts[2].role = entity::PartRole::Torso;
        rig.parts[2].size = { 0.2f, 0.2f, 0.2f };
        rig.parts[2].color = 0xAABBCCFFu;
        check(entity::bodyColor(rig) == 0xAABBCCFFu,
              "цвет существа — цвет торса, даже если голова крупнее");

        // Без торса — самая крупная видимая часть: у слизня и у птицы
        // торса в оснастке может не быть вовсе.
        rig.parts[2].role = entity::PartRole::Tail;
        check(entity::bodyColor(rig) == 0x112233FFu,
              "а без торса — цвет самой крупной видимой части");

        entity::Rig empty{};
        check(entity::bodyColor(empty) != 0,
              "пустая оснастка даёт нейтральный цвет, а не чёрную дыру");

        // У разных тварей разный цвет — иначе «горсть цвета твари»
        // ничего игроку не говорит.
        u32 seen[mobs::MOB_COUNT] = {};
        i32 distinct = 0;
        for (u16 id = 1; id < mobs::MOB_COUNT; ++id) {
            const u32 c = entity::bodyColor(mobs::rigFor(id));
            bool dup = false;
            for (i32 i = 0; i < distinct; ++i) if (seen[i] == c) { dup = true; break; }
            if (!dup) seen[distinct++] = c;
        }
        char m[170];
        std::snprintf(m, sizeof(m), "у %d видов %d различных цветов тела",
                      (i32)mobs::MOB_COUNT - 1, distinct);
        check(distinct > (i32)(mobs::MOB_COUNT - 1) / 2, m);
    }

    // ---- 7. Осколки родятся из НАСТОЯЩЕГО расчёта урона ----
    {
        ecs::Registry reg;
        const ecs::Entity attacker = reg.create();
        reg.add(attacker, ecs::Transform{ glm::vec3(0.f, 64.f, 0.f) });
        reg.add(attacker, progression::Progression{});

        auto spawnMob = [&](f32 hp) {
            const ecs::Entity m = reg.create();
            reg.add(m, ecs::Health{ hp, hp, 0.f, 0.f });
            reg.add(m, ecs::AIAgent{});
            reg.add(m, mobs::MobTag{ (u16)mobs::MOB_WOLF });
            reg.add(m, combat::StatusEffects{});
            reg.add(m, ecs::Transform{ glm::vec3(3.f, 64.f, 0.f) });
            return m;
        };

        world::particles().reset();
        const ecs::Entity m = spawnMob(100.f);
        combat::DamageInstance light;
        light.amount = 55.f;          // больше половины здоровья: горсть густая
        light.sourceEntity = (u32)attacker;
        combat::applyDamage(reg, m, light);
        const u32 afterHit = world::particles().liveCount();
        check(afterHit > 0, "обычное попадание оставляет след в точке удара");

        // Летят ПРОЧЬ от бьющего: бьющий стоит в нуле, цель — в +X.
        i32 away = 0, toward = 0;
        for (const Particle& q : world::particles().items()) {
            if (!q.alive) continue;
            if (q.vel.x > 0.f) ++away; else ++toward;
        }
        char m2[170];
        std::snprintf(m2, sizeof(m2), "прочь от бьющего летит %d осколков из %d",
                      away, away + toward);
        check(away + toward >= 6 && away > toward, m2);

        // Смерть — своя, более густая горсть.
        world::particles().reset();
        const ecs::Entity victim = spawnMob(10.f);
        combat::DamageInstance lethal;
        lethal.amount = 999.f;
        lethal.sourceEntity = (u32)attacker;
        combat::applyDamage(reg, victim, lethal);
        const u32 afterDeath = world::particles().liveCount();
        std::snprintf(m2, sizeof(m2),
                      "смерть твари рассыпает %u осколков против %u от удара",
                      afterDeath, afterHit);
        check(afterDeath > afterHit, m2);

        // ---- Умереть можно один раз ----
        //
        // Труп лежит полторы секунды и всё это время остаётся целью
        // для поиска попаданий: у него есть и тело, и здоровье.
        // Кадры неуязвимости от смертельного удара надо СНЯТЬ, иначе
        // второй удар не дойдёт до расчёта вовсе и проверка окажется
        // пустой — ровно на этом её и поймала мутация.
        if (auto* vh = reg.get<ecs::Health>(victim)) vh->invulnTime = 0.f;

        auto* prog = reg.get<progression::Progression>(attacker);
        const u64 xpAfterKill = prog ? prog->xp : 0;
        check(xpAfterKill > 0, "за убийство начислен опыт");

        const u32 before = world::particles().liveCount();
        combat::DamageInstance again;
        again.amount = 999.f;
        again.sourceEntity = (u32)attacker;
        combat::applyDamage(reg, victim, again);

        char m3[190];
        std::snprintf(m3, sizeof(m3),
                      "добивание трупа прибавило %u осколков (горсть смерти — %u)",
                      world::particles().liveCount() - before, 22u);
        check(world::particles().liveCount() <= before + 14, m3);
        std::snprintf(m3, sizeof(m3),
                      "и опыта за него не прибавилось: было %llu, стало %llu",
                      (unsigned long long)xpAfterKill,
                      (unsigned long long)(prog ? prog->xp : 0));
        check(prog && prog->xp == xpAfterKill, m3);
    }

    // ---- 8. Осколок падает, ложится на землю и не тонет ----
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    {
        constexpr u64 SEED = 0xBEE5Fu;
        world::ChunkManager mgr(SEED, 2);
        bool ready = loadUntilReady(mgr, { 8.f, 70.f, 8.f }, 8, 8);
        check(ready, "мир построен");
        if (!ready) { jobs::gJobs.stop(); return; }

        const i32 ground = mgr.generator().reliefHeight(8, 8);
        const glm::vec3 eye{ 8.5f, (f32)ground + 1.6f, 8.5f };

        Particles p;
        Burst b{};
        b.origin = { 8.5f, (f32)ground + 3.f, 8.5f };
        b.dir = { 0.f, 1.f, 0.f };
        b.count = 40; b.speed = 1.f; b.spread = 0.3f;
        b.size = 0.12f; b.life = 6.f; b.gravity = 20.f;
        b.color = 0x808080FFu;
        p.emit(b);

        f32 startY = 0.f; i32 n0 = 0;
        for (const Particle& q : p.items()) if (q.alive) { startY += q.pos.y; ++n0; }
        startY /= std::max(1, n0);

        i32 sunk = 0, rested = 0;
        for (i32 i = 0; i < 180; ++i) {
            p.update(mgr, eye, 1.f / 60.f);
            for (const Particle& q : p.items()) {
                if (!q.alive || !q.probed) continue;
                if (q.pos.y < q.restY - 0.001f) ++sunk;
            }
        }
        for (const Particle& q : p.items()) if (q.alive && q.resting) ++rested;

        f32 endY = 0.f; i32 n1 = 0;
        for (const Particle& q : p.items()) if (q.alive) { endY += q.pos.y; ++n1; }
        if (n1 > 0) endY /= (f32)n1;

        char m[210];
        std::snprintf(m, sizeof(m),
                      "за три секунды ни один осколок не ушёл под землю "
                      "(нарушений %d), поверхность на y=%d", sunk, ground);
        check(sunk == 0, m);

        // Догоревшие в список для рендера не попадают: к этому
        // моменту часть горсти уже погасла.
        {
            std::vector<render::BoxInstance> inst;
            render::particleInstances(p, eye, inst);
            std::snprintf(m, sizeof(m),
                          "в список рендера попали только живые: %u из %u в пуле",
                          (u32)inst.size(), (u32)p.items().size());
            check(inst.size() == p.liveCount() &&
                  inst.size() < p.items().size(), m);
        }
        check(n1 == 0 || endY < startY, "и все они опустились");

        // Осколок за спиной не занимает пул: то, чего не видно, не
        // обратная связь.
        Particles farAway;
        b.origin = { 8.5f + Particles::CULL_RADIUS + 20.f, (f32)ground + 3.f, 8.5f };
        b.life = 6.f;
        farAway.emit(b);
        check(farAway.liveCount() > 0, "далёкая горсть сперва рождается");
        farAway.update(mgr, eye, 1.f / 60.f);
        check(farAway.liveCount() == 0, "и тут же гаснет: её всё равно не видно");

        // Осколок, упавший в воду, ложится на гладь, а не на дно.
        // Свечение рисуется после воды: утонувший осколок был бы виден
        // сквозь неё без всякого оттенка, как в воздухе.
        {
            const i32 surf = ground + 1;
            for (i32 dx = -3; dx <= 3; ++dx)
                for (i32 dz = -3; dz <= 3; ++dz)
                    mgr.setVoxel(8 + dx, surf, 8 + dz, world::WATER);
            Particles wet;
            Burst wb = b;
            wb.origin = { 8.5f, (f32)surf + 3.f, 8.5f };
            wb.spread = 0.1f;
            wet.emit(wb);
            i32 underWater = 0, onTop = 0;
            for (i32 i = 0; i < 120; ++i) {
                wet.update(mgr, eye, 1.f / 60.f);
                for (const Particle& q : wet.items()) {
                    if (!q.alive || !q.probed) continue;
                    if (q.pos.y < (f32)(surf + 1) - 0.001f) ++underWater;
                    else if (q.resting) ++onTop;
                }
            }
            std::snprintf(m, sizeof(m),
                          "в воде осколки ложатся на гладь: под водой %d, на глади %d",
                          underWater, onTop);
            check(underWater == 0 && onTop > 0, m);
            for (i32 dx = -3; dx <= 3; ++dx)
                for (i32 dz = -3; dz <= 3; ++dz)
                    mgr.setVoxel(8 + dx, surf, 8 + dz, world::AIR);
        }

        // Под сводом осколок темнее, чем под небом: открытость неба
        // над ним — правилом граней мира (skyAt, world/chunk.cpp), и
        // по ней его освещает рендер. Светясь сам, он был ярче
        // пещеры, в которой откололся.
        {
            const i32 y0 = ground + 3;
            for (i32 y = ground + 1; y <= y0 + Particles::SKY_PROBE + 1; ++y)
                mgr.setVoxel(8, y, 8, world::AIR);
            Burst sb = b;
            sb.origin = { 8.5f, (f32)y0 + 0.5f, 8.5f };
            sb.count = 6; sb.speed = 0.f; sb.spread = 0.f; sb.gravity = 0.f;
            auto skyOf = [&](f32& lo, f32& hi) {
                Particles q;
                q.emit(sb);
                q.update(mgr, eye, 1.f / 60.f);
                lo = 1.f; hi = 0.f;
                for (const Particle& o : q.items()) {
                    if (!o.alive || !o.probed) continue;
                    lo = std::min(lo, o.sky);
                    hi = std::max(hi, o.sky);
                }
            };
            f32 openLo = 0.f, openHi = 0.f;
            skyOf(openLo, openHi);
            check(openLo == 1.f && openHi == 1.f,
                  "под открытым небом открытость неба над осколком — полная");

            // Тонкая кровля над головой: чуть светлее пещеры, как и
            // грань мира под ней (глубина 3 — 3/7).
            mgr.setVoxel(8, y0 + 2, 8, world::STONE);
            f32 roofLo = 0.f, roofHi = 0.f;
            skyOf(roofLo, roofHi);
            std::snprintf(m, sizeof(m),
                          "под кровлей в два блока над собой — %.2f (у грани мира 3/7)",
                          (double)roofLo);
            check(std::fabs(roofLo - 3.f / 7.f) < 1e-4f && roofHi == roofLo, m);

            // Толща над сводом — пещера: неба нет.
            for (i32 y = y0 + 2; y <= y0 + 9; ++y) mgr.setVoxel(8, y, 8, world::STONE);
            Particles cave;
            cave.emit(sb);
            cave.update(mgr, eye, 1.f / 60.f);
            f32 caveHi = 0.f;
            for (const Particle& o : cave.items())
                if (o.alive) caveHi = std::max(caveHi, o.sky);
            check(caveHi == 0.f, "в пещере под толщей камня неба над осколком нет");

            // Новая горсть до своего поиска — как последняя найденная:
            // в пещере она не вспыхивает дневным светом на первый кадр.
            sb.origin.x += 0.2f;
            cave.emit(sb);
            f32 freshHi = 0.f;
            i32 fresh = 0;
            for (const Particle& o : cave.items())
                if (o.alive && !o.probed) { freshHi = std::max(freshHi, o.sky); ++fresh; }
            check(fresh > 0 && freshHi == 0.f, "новая горсть до поиска — с небом прошлой");

            // И открытость доезжает до инстанса.
            std::vector<render::BoxInstance> inst;
            render::particleInstances(cave, glm::vec3(8.5f, (f32)y0 + 6.f, 8.5f), inst);
            bool carried = !inst.empty();
            for (const render::BoxInstance& q : inst) carried = carried && q.sky == 0.f;
            check(carried, "открытость неба доезжает до инстанса осколка");

            for (i32 y = y0 + 2; y <= y0 + 9; ++y) mgr.setVoxel(8, y, 8, world::AIR);
        }

        // ---- Цена кадра ----
        //
        // Полный пул, каждый кадр: если бы осколки стоили дорого,
        // направление выбиралось бы зря.
        {
            Particles full;
            Burst fb{};
            fb.origin = { 8.5f, (f32)ground + 2.f, 8.5f };
            fb.count = 32; fb.speed = 4.f; fb.spread = 1.f;
            fb.size = 0.12f; fb.life = 60.f; fb.gravity = 0.f;
            fb.color = 0x808080FFu;
            for (i32 i = 0; i < 40; ++i) full.emit(fb);
            full.update(mgr, eye, 1.f / 60.f);   // прогрев: пробы опоры

            const auto t0 = std::chrono::steady_clock::now();
            constexpr i32 FRAMES = 600;
            for (i32 i = 0; i < FRAMES; ++i) full.update(mgr, eye, 1.f / 60.f);
            const auto t1 = std::chrono::steady_clock::now();
            const f64 us = std::chrono::duration<f64, std::micro>(t1 - t0).count()
                         / (f64)FRAMES;
            std::snprintf(m, sizeof(m),
                          "полный пул (%u осколков) стоит %.1f мкс на кадр",
                          full.liveCount(), us);
            check(us < 500.0, m);
        }
    }

    // ---- 9. Осколки становятся инстансами куба ----
    {
        Particles p;
        Burst b{};
        b.origin = { 1.f, 70.f, 2.f };
        b.count = 20; b.speed = 3.f; b.spread = 1.f;
        b.size = 0.12f; b.life = 1.f; b.gravity = 0.f;
        b.color = 0x40C080FFu;
        p.emit(b);

        // Глаз далеко: гашение у камеры проверяется отдельно, ниже.
        const glm::vec3 far{ 1.f, 90.f, 2.f };
        std::vector<render::BoxInstance> inst;
        render::particleInstances(p, far, inst);
        check(inst.size() == p.liveCount(),
              "инстансов ровно столько, сколько живых осколков");
        check(!inst.empty(), "и они есть");

        if (!inst.empty()) {
            // Куб, а не вытянутый штрих: осколок — это маленький
            // блок, и все три его ребра равны.
            check(std::fabs(inst[0].size.x - inst[0].size.z) < 1e-4f &&
                  std::fabs(inst[0].size.x - inst[0].size.y) < 1e-4f,
                  "осколок — куб, а не штрих");

            // И повёрнут: гранями по осям мира стоял бы блок, а не
            // обломок.
            i32 axisAligned = 0;
            for (const render::BoxInstance& q : inst) {
                const glm::vec3 fwd = orient::qrot(q.rot, glm::vec3(0, 0, 1));
                if (std::fabs(fwd.z) > 0.999f) ++axisAligned;
            }
            char m[170];
            std::snprintf(m, sizeof(m), "осколков, стоящих по осям мира: %d из %d",
                          axisAligned, (i32)inst.size());
            check(axisAligned * 4 < (i32)inst.size(), m);
        }

        // ---- Цвет доезжает до экрана таким, каким был у блока ----
        //
        // Конвейер снарядов писался под светящееся и осветляет цвет
        // инстанса. Осколку это ни к чему: он обязан быть цвета того
        // блока, от которого откололся. Число в шейдере и число в
        // коде обязаны совпадать, иначе щепки камня выйдут белёсыми.
        {
            const std::string frag =
                readSource("app/src/main/cpp/shaders/projectile.frag");
            char want[64];
            std::snprintf(want, sizeof(want), "vColor.rgb * %.1f",
                          (double)render::PROJECTILE_FRAG_GAIN);
            char m[210];
            std::snprintf(m, sizeof(m),
                          "шейдер снарядов осветляет ровно во столько, во сколько "
                          "гасит код (%s)", want);
            check(!frag.empty() && frag.find(want) != std::string::npos, m);

            // И на выходе получается цвет исходного блока, а не его
            // осветлённая копия.
            world::particles().reset();
            world::blockBreakBurst({ 2, 70, 2 }, world::STONE);
            std::vector<render::BoxInstance> chips;
            render::particleInstances(world::particles(), glm::vec3(0.f, 90.f, 0.f), chips);
            const world::BlockDef& st = world::blocks().get(world::STONE);
            const i32 wantR = (i32)((st.color >> 24) & 0xFFu);
            i32 sum = 0, n = 0;
            for (const render::BoxInstance& q : chips) {
                // Обратно из порядка видеокарты: R — младший байт.
                const i32 r = (i32)(q.colorGpu & 0xFFu);
                sum += (i32)((f32)r * render::PROJECTILE_FRAG_GAIN);
                ++n;
            }
            const i32 got = n ? sum / n : 0;
            std::snprintf(m, sizeof(m),
                          "на экране щепка камня даст красную составляющую %d "
                          "при %d у самого камня", got, wantR);
            check(n > 0 && std::abs(got - wantR) < 26, m);
        }
    }

    // ---- 10. Все четыре повода подключены ----
    //
    // Проверка по исходникам, а не по поведению: она ловит ровно то,
    // что поведенческой не поймать, — тихо отвалившийся вызов в
    // месте, которое эти тесты не исполняют (main.cpp, player.cpp).
    {
        struct Wiring { const char* file; const char* call; const char* why; };
        const Wiring wiring[] = {
            { "app/src/main/cpp/src/combat/status_effects.cpp",
              "woundBurst", "обычное попадание" },
            { "app/src/main/cpp/src/combat/status_effects.cpp",
              "deathBurst", "смерть существа" },
            // Слом блока — событием такта (RC-01): сеанс пишет его в
            // отчёт, высыпает проигрывание события (world::playCue).
            { "app/src/main/cpp/src/game/world_session.cpp",
              "Cue::Kind::BlockBreak", "слом блока — событием отчёта" },
            { "app/src/main/cpp/src/world/cues.cpp",
              "blockBreakBurst", "слом блока — при проигрывании" },
            { "app/src/main/cpp/src/game/world_session.cpp",
              "world::playCue", "проигрывание отчёта такта" },
            { "app/src/main/cpp/src/player/player.cpp",
              "landingBurst", "приземление" },
            { "app/src/main/cpp/src/main.cpp",
              "particles().update", "обновление осколков в кадре" },
            { "app/src/main/cpp/src/main.cpp",
              "setParticles", "передача осколков в рендер" },
        };
        char m[220];
        for (const Wiring& w : wiring) {
            const std::string src = readSource(w.file);
            if (src.empty()) {
                std::snprintf(m, sizeof(m), "исходник %s не найден", w.file);
                check(false, m);
                continue;
            }
            std::snprintf(m, sizeof(m), "%s оставляет след (%s)", w.why, w.call);
            check(src.find(w.call) != std::string::npos, m);
        }

        // И ни одной собственной таблицы цветов: цвет обязан
        // приходить из реестра блоков и из оснастки.
        const std::string psrc =
            readSource("app/src/main/cpp/src/world/particles.cpp");
        check(!psrc.empty() &&
              psrc.find("blocks().get") != std::string::npos,
              "цвет щепок берётся из реестра блоков, а не из своей таблицы");
    }

    // ---- 11. Осколки освещает мир, искры светятся сами ----
    //
    // Один поток частиц, два вида: осколки, пыль и брызги — вещество,
    // им свет мира (GLOW_MATERIAL); искры над лежащим — свечение. В
    // буфере кадра они лежат кусками подряд, и каждый кусок — своим
    // вызовом: перемешай их — и ночью искра погаснет, а щепка
    // засветится.
    {
        auto box = [](u32 rgba) {
            render::BoxInstance q{};
            q.size = glm::vec3(0.1f);
            q.colorGpu = render::packInstanceColor(rgba);
            return q;
        };
        const render::BoxInstance precip[2] = { box(0x0000FFFFu), box(0x0000FFFFu) };
        const render::BoxInstance parts[5] = {
            box(0xFF0000FFu), box(0xFF0000FFu), box(0xFF0000FFu),   // осколки
            box(0x00FF00FFu), box(0x00FF00FFu),                     // искры
        };
        render::ProjectileRenderer pr;
        ecs::Registry reg;
        pr.setPrecip(precip, 2);
        pr.setParticles(parts, 5, 3);
        pr.rebuild(reg);

        const auto& f = pr.glowFrame();
        const u32 sparkGpu = render::packInstanceColor(0x00FF00FFu);
        const u32 shardGpu = render::packInstanceColor(0xFF0000FFu);
        const u32 rainGpu  = render::packInstanceColor(0x0000FFFFu);
        const bool order = f.size() == 7 &&
            f[0].colorGpu == sparkGpu && f[1].colorGpu == sparkGpu &&
            f[2].colorGpu == shardGpu && f[3].colorGpu == shardGpu &&
            f[4].colorGpu == shardGpu &&
            f[5].colorGpu == rainGpu && f[6].colorGpu == rainGpu;
        check(order, "в кадре подряд: искры (светятся), осколки (свет мира), осадки (свет неба)");
        check(pr.materialCount() == 3, "веществом отмечены ровно осколки");
        check(pr.glowDrawCount() == 3, "три вида — три вызова");

        // Без искр и без осадков — один вызов на одни осколки.
        render::ProjectileRenderer only;
        only.setPrecip(nullptr, 0);
        only.setParticles(parts, 3, 3);
        only.rebuild(reg);
        check(only.glowDrawCount() == 1 && only.materialCount() == 3,
              "одни осколки — один вызов");

        // И шейдер различает все три вида.
        const std::string frag =
            stripComments(readSource("app/src/main/cpp/shaders/projectile.frag"));
        check(!frag.empty() && frag.find("glowPush.kind.x > 1.5") != std::string::npos &&
              frag.find("glowPush.kind.x > 0.5") != std::string::npos,
              "шейдер свечения различает вещество, осадки и свечение");
        check(frag.find("pointLights(vWorldPos") != std::string::npos &&
              frag.find("vSky") != std::string::npos,
              "вещество освещают факелы и небо над ним");
    }
}

// ------------------------------------------------------------
// Защита: блок, парирование, пробитие.
//
// До этой ревизии решение в бою было ровно одно — отойти. Замах
// (предыдущая итерация) дал окно, в которое видно приближающийся
// удар; теперь в это окно можно вложить второе решение.
//
// Три исхода, и все три обязаны отличаться по последствиям, иначе
// «защита» окажется одной кнопкой «меньше урона»:
//
//   отбил   — урона нет вовсе, бьющий оглушён и потерял замах;
//   принял  — урон урезан, выносливость потрачена;
//   пробили — урон прошёл целиком, защитник оглушён.
// ------------------------------------------------------------
void testGuardBlocksParriesAndBreaks() {
    group("бой: защита, парирование и пробитие");

    world::blocks();
    items::items();
    mobs::mobRegistry();
    combat::weapons();

    char m[220];

    // ---- 1. Парировать можно только по УВИДЕННОМУ замаху ----
    //
    // Главный договор всей механики. Будь окно парирования шире
    // самого короткого замаха в игре, выгодно было бы жать защиту
    // вслепую — и парирование перестало бы быть ответом на удар.
    {
        f32 shortest = 1e9f;
        const char* who = nullptr;
        for (u16 id = mobs::MOB_NONE + 1; id < mobs::MOB_COUNT; ++id) {
            const mobs::MobDef& d = mobs::mobRegistry().get(id);
            if (d.attackDamage <= 0.f && d.slamDamage <= 0.f) continue;
            if (d.windupTime < shortest) { shortest = d.windupTime; who = d.name; }
        }
        std::snprintf(m, sizeof(m),
                      "окно парирования %.0f мс короче самого быстрого "
                      "замаха в игре (%s, %.0f мс)",
                      (double)combat::PARRY_WINDOW * 1000.0,
                      who ? who : "?", (double)shortest * 1000.0);
        check(combat::PARRY_WINDOW < shortest, m);
    }

    // ---- 1a. Дробь по кнопке не парирует ----
    //
    // Самая дешёвая поломка всей механики: если окно открывается на
    // КАЖДЫЙ подъём, игрок дробит кнопку — и всё подряд парируется,
    // а выбор «блок или парирование» исчезает.
    {
        combat::GuardState g;
        const f32 dt = 1.f / 60.f;
        const glm::vec3 fwd { 0.f, 0.f, 1.f };

        // Первый честный подъём: защита до этого лежала внизу.
        g.tick(dt, true, fwd);
        check(g.parryReady(), "первый подъём парирует");

        // Дробим: три кадра вниз, один вверх — и так десять раз.
        int armedTimes = 0;
        for (int k = 0; k < 10; ++k) {
            for (int i = 0; i < 3; ++i) g.tick(dt, false, fwd);
            g.tick(dt, true, fwd);
            if (g.parryReady()) ++armedTimes;
        }
        char mm[160];
        std::snprintf(mm, sizeof(mm),
                      "дробью окно не открыть: из десяти нажатий "
                      "парировало %d", armedTimes);
        check(armedTimes == 0, mm);

        // А честное «отпустил и поднял на следующий замах» — открывает.
        for (int i = 0; i < 40; ++i) g.tick(dt, false, fwd);   // 0.67 с внизу
        g.tick(dt, true, fwd);
        check(g.parryReady(), "поднятая заново после паузы — парирует снова");
        check(combat::PARRY_REARM_TIME < 0.6f,
              "и порог короче самой частой серии ударов в игре");
    }

    // ---- 2. Оружие держит удар по-разному ----
    {
        auto frac = [](u16 id) { return combat::weapons().get(id).guardFraction; };
        check(frac(combat::WEAPON_IRON_SWORD) > frac(combat::WEAPON_IRON_DAGGER),
              "мечом закрываются лучше, чем кинжалом");
        check(frac(combat::WEAPON_ARCANE_BRACER) > frac(combat::WEAPON_IRON_SWORD),
              "чародейский наруч — оберег: держит лучше любого клинка");
        check(frac(combat::WEAPON_NONE) > 0.f,
              "и голыми руками что-то держат");
        u32 unset = 0;
        for (u16 id = combat::WEAPON_NONE + 1; id < combat::WEAPON_COUNT; ++id)
            if (frac(id) <= 0.f) ++unset;
        check(unset == 0, "доля защиты задана каждому оружию");
    }

    // ---- 3. Три исхода на стенде ----
    //
    // Чучело с мечом и полной выносливостью, один и тот же удар в
    // двадцать урона — разница только в том, когда поднята защита и
    // сколько осталось сил.
    {
        auto dummy = [](ecs::Registry& reg, u16 weapon, f32 stamina) {
            const ecs::Entity e = reg.create();
            ecs::Transform tf; tf.position = { 0.f, 0.f, 0.f }; reg.add(e, tf);
            ecs::Health h; h.max = 200.f; h.current = 200.f;    reg.add(e, h);
            ecs::Stamina sp; sp.max = 100.f; sp.current = stamina; reg.add(e, sp);
            combat::EquippedWeapon eq; eq.weaponId = weapon;    reg.add(e, eq);
            reg.add(e, combat::StatusEffects{});
            reg.add(e, combat::ResonanceState{});
            reg.add(e, combat::GuardState{});
            return e;
        };
        // Нападающий стоит ПЕРЕД чучелом: защита смотрит в +Z.
        auto attacker = [](ecs::Registry& reg, const glm::vec3& at) {
            const ecs::Entity e = reg.create();
            ecs::Transform tf; tf.position = at; reg.add(e, tf);
            ecs::Health h; h.max = 100.f; h.current = 100.f; reg.add(e, h);
            reg.add(e, combat::StatusEffects{});
            return e;
        };
        auto swing = [](ecs::Registry& reg, ecs::Entity from, ecs::Entity to) {
            combat::DamageInstance d{};
            d.amount = 20.f;
            d.type   = combat::DamageType::Physical;
            d.sourceEntity = (u32)from;
            d.targetEntity = (u32)to;
            return combat::applyDamage(reg, to, d);
        };
        const glm::vec3 FRONT { 0.f, 0.f, 2.f };
        const glm::vec3 BEHIND{ 0.f, 0.f, -2.f };

        // --- без защиты ---
        f32 bare = 0.f;
        {
            ecs::Registry reg;
            const auto d = dummy(reg, combat::WEAPON_IRON_SWORD, 100.f);
            const auto a = attacker(reg, FRONT);
            bare = swing(reg, a, d);
            check(bare > 19.f, "без защиты удар проходит целиком");
        }

        // --- принял на защиту ---
        {
            ecs::Registry reg;
            const auto d = dummy(reg, combat::WEAPON_IRON_SWORD, 100.f);
            const auto a = attacker(reg, FRONT);
            auto* g = reg.get<combat::GuardState>(d);
            // Защита поднята ДАВНО: окно парирования прошло.
            g->tick(0.016f, true, { 0.f, 0.f, 1.f });
            for (int i = 0; i < 40; ++i) g->tick(0.016f, true, { 0.f, 0.f, 1.f });
            check(!g->parryReady(), "давняя защита уже не парирует");

            const f32 stamBefore = reg.get<ecs::Stamina>(d)->current;
            const f32 got = swing(reg, a, d);
            std::snprintf(m, sizeof(m),
                          "блок урезает урон: %.0f вместо %.0f",
                          (double)got, (double)bare);
            check(got > 0.f && got < bare * 0.45f, m);
            check(g->pending == combat::GuardResult::Blocked ||
                  reg.get<combat::GuardState>(d)->flash > 0.f,
                  "исход записан как блок");
            const f32 spent = stamBefore - reg.get<ecs::Stamina>(d)->current;
            std::snprintf(m, sizeof(m), "и стои́т выносливости: %.0f", (double)spent);
            check(spent > 1.f, m);
            check(reg.get<ecs::Health>(d)->current < 200.f,
                  "часть удара всё же доходит");
        }

        // --- отбил ---
        {
            ecs::Registry reg;
            const auto d = dummy(reg, combat::WEAPON_IRON_SWORD, 100.f);
            const auto a = attacker(reg, FRONT);
            auto* g = reg.get<combat::GuardState>(d);
            g->tick(0.016f, true, { 0.f, 0.f, 1.f });   // только что подняли
            check(g->parryReady(), "свежая защита готова отбивать");

            const f32 stamBefore = reg.get<ecs::Stamina>(d)->current;
            const f32 got = swing(reg, a, d);
            check(got <= 0.f, "отбитый удар не наносит урона вовсе");
            check(reg.get<ecs::Health>(d)->current >= 200.f,
                  "здоровье не тронуто");
            check(reg.get<ecs::Stamina>(d)->current >= stamBefore,
                  "и выносливость тоже: точность бесплатна");
            check(reg.get<combat::StatusEffects>(a)->stunned(),
                  "а бьющий оглушён — это и есть награда");
            const auto* rs = reg.get<combat::ResonanceState>(d);
            std::snprintf(m, sizeof(m), "за точность — больше крита: шкала %.0f, крит дал бы %.0f, ступень %d",
                          (double)rs->value, (double)combat::RESONANCE_PER_CRIT, rs->stack);
            check(rs->stack >= 1 && rs->value > combat::RESONANCE_PER_CRIT + 0.5f, m);
            // Тот же множитель накопления, что у ударов: навык накопления
            // парированию не во вред (проверяющий PR #197).
            combat::ResonanceState plain, skilled;
            plain.onParry(1.f);
            skilled.onParry(1.2f);
            combat::ResonanceState crit;
            crit.onHit(true, 1.2f);
            check(skilled.value > plain.value + 0.5f && skilled.value > crit.value + 0.5f,
                  "с навыком накопления парирование растёт, как и удары, и всё равно сильнее крита");
        }

        // --- пробили ---
        {
            ecs::Registry reg;
            const auto d = dummy(reg, combat::WEAPON_IRON_SWORD, 2.f);  // сил нет
            const auto a = attacker(reg, FRONT);
            auto* g = reg.get<combat::GuardState>(d);
            for (int i = 0; i < 40; ++i) g->tick(0.016f, true, { 0.f, 0.f, 1.f });

            const f32 got = swing(reg, a, d);
            std::snprintf(m, sizeof(m),
                          "без выносливости защиту пробивают: %.0f урона",
                          (double)got);
            check(got > bare * 0.9f, m);
            check(!g->up, "защита при этом падает");
            check(reg.get<combat::StatusEffects>(d)->stunned(),
                  "а защитник оглушён");
        }

        // --- со спины защиты нет ---
        {
            ecs::Registry reg;
            const auto d = dummy(reg, combat::WEAPON_IRON_SWORD, 100.f);
            const auto a = attacker(reg, BEHIND);
            auto* g = reg.get<combat::GuardState>(d);
            g->tick(0.016f, true, { 0.f, 0.f, 1.f });   // смотрим вперёд
            const f32 got = swing(reg, a, d);
            std::snprintf(m, sizeof(m),
                          "удар со спины защита не ловит: %.0f урона", (double)got);
            check(got > bare * 0.9f, m);
            check(!reg.get<combat::StatusEffects>(a)->stunned(),
                  "и отбить его нельзя тоже");
        }

        // --- падение и утопление не блокируются ---
        {
            ecs::Registry reg;
            const auto d = dummy(reg, combat::WEAPON_IRON_SWORD, 100.f);
            auto* g = reg.get<combat::GuardState>(d);
            g->tick(0.016f, true, { 0.f, 0.f, 1.f });

            combat::DamageInstance fall{};
            fall.amount = 20.f;
            fall.sourceName = "fall";      // источника-сущности нет
            fall.targetEntity = (u32)d;
            const f32 got = combat::applyDamage(reg, d, fall);
            std::snprintf(m, sizeof(m),
                          "под падение с обрыва щит не подставишь: %.0f урона",
                          (double)got);
            check(got > bare * 0.9f, m);
        }

        // --- кинжалом держат хуже, чем мечом ---
        {
            auto blocked = [&](u16 weapon) {
                ecs::Registry reg;
                const auto d = dummy(reg, weapon, 100.f);
                const auto a = attacker(reg, FRONT);
                auto* g = reg.get<combat::GuardState>(d);
                for (int i = 0; i < 40; ++i) g->tick(0.016f, true, { 0.f, 0.f, 1.f });
                return swing(reg, a, d);
            };
            const f32 sword  = blocked(combat::WEAPON_IRON_SWORD);
            const f32 dagger = blocked(combat::WEAPON_IRON_DAGGER);
            std::snprintf(m, sizeof(m),
                          "кинжалом пропускают больше, чем мечом: %.0f против %.0f",
                          (double)dagger, (double)sword);
            check(dagger > sword + 1.f, m);
        }
    }

    // ---- 4. Настоящий бой: отбить замах волка ----
    //
    // Не стенд, а та же тварь, тот же замах и та же защита, что в
    // игре. Проверяется главное: защиту успевают поднять ПО замаху,
    // и отбитый волк теряет удар.
    jobs::gJobs.start(2);
    {
        constexpr u64 SEED = 0xB10Cu;
        world::ChunkManager world(SEED, 2);
        bool ready = loadUntilReady(world, { 8.f, 70.f, 8.f }, 8, 8);
        check(ready, "мир построен");
        if (!ready) { jobs::gJobs.stop(); return; }

        const i32 F = world.generator().reliefHeight(8, 8) + 6;
        for (i32 z = -40; z <= 40; ++z)
            for (i32 x = -40; x <= 40; ++x) {
                world.setVoxel(x, F - 1, z, world::STONE);
                for (i32 y = F; y < F + 6; ++y) world.setVoxel(x, y, z, world::AIR);
            }

        const glm::vec3 at { 8.5f, (f32)F, 8.5f };
        auto makeDefender = [&](ecs::Registry& reg) {
            const ecs::Entity e = reg.create();
            ecs::Transform tf; tf.position = at;                 reg.add(e, tf);
            ecs::Velocity v{};                                   reg.add(e, v);
            ecs::Health h; h.max = 500.f; h.current = 500.f;     reg.add(e, h);
            ecs::Stamina sp; sp.max = 400.f; sp.current = 400.f; reg.add(e, sp);
            combat::EquippedWeapon eq;
            eq.weaponId = combat::WEAPON_IRON_SWORD;             reg.add(e, eq);
            reg.add(e, ecs::PlayerTag{});
            reg.add(e, combat::StatusEffects{});
            reg.add(e, combat::ResonanceState{});
            reg.add(e, combat::GuardState{});
            reg.add(e, combat::Combatant{});
            return e;
        };

        // --- Защита, поднятая В ПОСЛЕДНИЙ МИГ замаха, отбивает ---
        //
        // Именно в последний, а не по первому признаку замаха: у
        // волка замах 300 мс, окно парирования 220, и поднявший
        // защиту сразу — просто закроется (следующая проверка). Эта
        // разница и есть вся цена парирования.
        {
            ecs::Registry reg;
            const ecs::Entity def = makeDefender(reg);
            const ecs::Entity wolf = mobs::spawnMob(
                world, reg, mobs::MOB_WOLF, at + glm::vec3(1.0f, 0.f, 0.f));
            check(wolf.valid(), "волк на месте");
            if (!wolf.valid()) { jobs::gJobs.stop(); return; }

            auto* dh  = reg.get<ecs::Health>(def);
            auto* dtf = reg.get<ecs::Transform>(def);
            auto* g   = reg.get<combat::GuardState>(def);
            auto* wai = reg.get<mobs::MobAI>(wolf);
            auto* wse = reg.get<combat::StatusEffects>(wolf);
            const f32 dt = 1.f / 60.f;

            bool parried = false;
            for (int i = 0; i < 60 * 10 && !parried; ++i) {
                // Ждём и жмём в последний момент.
                const bool raise = wai->swing.winding() &&
                                   wai->swing.windupLeft < 0.12f;
                // Смотрим на волка.
                glm::vec3 toWolf = reg.get<ecs::Transform>(wolf)->position
                                 - dtf->position;
                toWolf.y = 0.f;
                g->tick(dt, raise, toWolf);

                mobs::updateMobs(world, reg, sim::one({ def, dtf->position }), dt);
                combat::tickStatuses(reg, dt);

                if (g->pending == combat::GuardResult::Parried) parried = true;
                else g->takeResult();
            }
            check(parried, "поднятая в последний миг защита отбивает замах волка");
            check(dh->current >= 500.f, "и здоровье при этом цело");
            check(wse->stunned(), "волк после парирования оглушён");
            check(!wai->swing.winding(),
                  "и замаха у него больше нет: оглушение обрывает удар");
        }

        // --- Защита, поднятая заранее, только принимает удар ---
        {
            ecs::Registry reg;
            const ecs::Entity def = makeDefender(reg);
            const ecs::Entity wolf = mobs::spawnMob(
                world, reg, mobs::MOB_WOLF, at + glm::vec3(1.0f, 0.f, 0.f));
            if (!wolf.valid()) { jobs::gJobs.stop(); return; }

            auto* dh  = reg.get<ecs::Health>(def);
            auto* dsp = reg.get<ecs::Stamina>(def);
            auto* dtf = reg.get<ecs::Transform>(def);
            auto* g   = reg.get<combat::GuardState>(def);
            const f32 dt = 1.f / 60.f;

            bool blocked = false;
            for (int i = 0; i < 60 * 10 && !blocked; ++i) {
                glm::vec3 toWolf = reg.get<ecs::Transform>(wolf)->position
                                 - dtf->position;
                toWolf.y = 0.f;
                g->tick(dt, true, toWolf);   // держим всё время
                mobs::updateMobs(world, reg, sim::one({ def, dtf->position }), dt);
                combat::tickStatuses(reg, dt);
                if (g->pending == combat::GuardResult::Blocked) blocked = true;
                else g->takeResult();
            }
            check(blocked, "а зажатая заранее — только ПРИНИМАЕТ удар");
            check(dh->current < 500.f, "часть урона доходит");
            check(dsp->current < 400.f, "и выносливость тратится");
        }
    }
    jobs::gJobs.stop();

    // ---- 4a. Новый слот кнопки добавлен В КОНЕЦ ----
    //
    // Раскладка пишется в settings.cfg строками
    // `button_<N>_offset`, где N — значение config::ButtonSlot.
    // Вставка нового слота в середину сдвинула бы все сохранённые
    // сдвиги на один, и у игрока, который двигал кнопки, разъехался
    // бы весь экран. Проверяется не порядок вообще, а то, что
    // прежние слоты сохранили свои НОМЕРА.
    {
        check((u32)config::Btn_Attack   == 0, "ATK остался нулевым слотом");
        check((u32)config::Btn_Finisher == 1, "FIN — первым");
        check((u32)config::Btn_Jump     == 2, "JMP — вторым");
        check((u32)config::Btn_Dash     == 8, "DSH — восьмым");
        check((u32)config::Btn_Block    == (u32)config::Btn_SlotCount - 1,
              "а новый BLK встал последним");
        // Порядок PAD_BUTTONS обязан совпадать с ButtonSlot: по
        // индексу берутся и место, и подпись.
        check(ui::PAD_BUTTON_COUNT == (u32)config::Btn_SlotCount,
              "мест на экране столько же, сколько слотов");
        check(std::string(ui::PAD_BUTTONS[config::Btn_Block].label) == "BLK",
              "и по индексу BLK лежит именно BLK");
        check(std::string(ui::PAD_BUTTONS[config::Btn_Attack].label) == "ATK",
              "а по индексу ATK — по-прежнему ATK");
    }

    // ---- 5. Защита видна на модели и глушит замах ----
    {
        const entity::Rig& rig = player::rig();
        auto hands = [&](f32 guard, f32 attack) {
            anim::AnimState st;
            st.guard = guard;
            st.attack = attack;
            st.attackShape = anim::AttackShape::Slash;
            entity::Pose pose;
            anim::poseFor(rig, pose, st);
            entity::ResolvedPart p[entity::MAX_PARTS];
            const u8 n = entity::resolve(rig, pose, glm::vec3(0.f), 0.f,
                                         p, entity::MAX_PARTS);
            glm::vec3 r{0}, l{0};
            u8 w = 0;
            for (u8 i = 0; i < rig.count && w < n; ++i) {
                if (!rig.parts[i].visible) continue;
                if (rig.parts[i].role == entity::PartRole::LowerArmR) r = p[w].center;
                if (rig.parts[i].role == entity::PartRole::LowerArmL) l = p[w].center;
                ++w;
            }
            return std::pair<glm::vec3, glm::vec3>{ r, l };
        };

        const auto rest = hands(0.f, 0.f);
        const auto up   = hands(1.f, 0.f);
        check(up.first.y  > rest.first.y  + 0.2f &&
              up.second.y > rest.second.y + 0.2f,
              "в защите ОБЕ руки подняты");
        check(up.first.z > 0.15f && up.second.z > 0.15f,
              "и вынесены перед собой");
        // Руки сходятся к середине груди, а не разводятся.
        check(std::fabs(up.first.x)  < std::fabs(rest.first.x) &&
              std::fabs(up.second.x) < std::fabs(rest.second.x),
              "и сведены к середине");

        // Замахнуться со щитом перед лицом нельзя.
        const auto swingOnly  = hands(0.f, -1.f);
        const auto swingGuard = hands(1.f, -1.f);
        check(glm::length(swingGuard.first - up.first) < 1e-4f,
              "полная защита вытесняет замах целиком");
        check(glm::length(swingOnly.first - up.first) > 0.2f,
              "а без защиты замах свой");
    }

    // ---- 6. Загрузка не оставляет игрока оглушённым ----
    //
    // Сейв не пишет ни оглушения, ни занесённой руки, ни поднятой
    // защиты — но читает он в ТУ ЖЕ живую сущность, и «не записано»
    // само по себе не значит «сброшено». Пока оглушить игрока было
    // нечем, это не замечалось; пробитая защита — первый источник.
    {
        items::items();
        ecs::Registry reg;
        const ecs::Entity p = reg.create();
        reg.add(p, ecs::Transform{ glm::vec3(1.f, 2.f, 3.f) });
        reg.add(p, ecs::Health{ 50.f, 100.f, 1.f, 0.f });
        reg.add(p, items::Inventory{});
        reg.add(p, items::Wallet{});

        // Игрока оглушили, рука занесена, защита поднята.
        combat::StatusEffects se; se.stunTime = 5.f; se.poisonTime = 9.f;
        reg.add(p, se);
        combat::WeaponState ws; ws.phase = combat::WeaponState::Windup;
        ws.swingAnim = -0.8f;
        reg.add(p, ws);
        combat::GuardState g; g.up = true; g.pose = 1.f; g.raisedFor = 3.f;
        reg.add(p, g);

        save::ByteWriter w;
        save::serializePlayer(w, reg, p);
        save::ByteReader r(w.data());
        check(save::deserializePlayer(r, reg, p), "игрок прочитан обратно");

        check(!reg.get<combat::StatusEffects>(p)->stunned(),
              "после загрузки игрок не оглушён");
        check(reg.get<combat::StatusEffects>(p)->poisonTime <= 0.f,
              "и не отравлен прошлой жизнью");
        check(reg.get<combat::WeaponState>(p)->phase == combat::WeaponState::Idle,
              "занесённая рука опущена");
        check(!reg.get<combat::GuardState>(p)->up,
              "поднятая защита опущена");
    }

    // ---- 7. Оглушённый игрок не ходит ----
    //
    // Пробитие обязано иметь последствия. Стан на игроке до сих пор
    // не делал НИЧЕГО, кроме запрета атаковать: накладывать его было
    // некому, и это не замечалось.
    {
        const std::string src =
            readSource("app/src/main/cpp/src/player/player.cpp");
        check(!src.empty(), "исходник игрока прочитан");
        check(src.find("if (stunned) wish = glm::vec3(0.f);")
                  != std::string::npos,
              "оглушённый игрок стои́т на месте");
        // Оглушение спрашивается у компонента, а не у копии,
        // снимаемой в конце кадра: оглушают-то между кадрами.
        check(src.find("const bool stunned = seNow && seNow->stunned();")
                  != std::string::npos,
              "и узнаёт об оглушении в том же кадре, а не в следующем");
        check(src.find("combat::GUARD_SPEED_MULT") != std::string::npos,
              "а держащий защиту — идёт медленнее");
    }
}

// ------------------------------------------------------------
// «Мороз» и «Молния» действуют при попадании (COMBAT-013).
//
// Добавочный удар зачарования шёл вторым вызовом воронки в том же
// такте и упирался в неуязвимость, которую только что поставил
// основной: ни урона, ни замедления, ни оглушения. Теперь он — часть
// того же удара (DamageInstance::followUp). Оглушение — с отдыхом
// (решение автора 31 октября 2026): иначе «Молния III» держала бы
// цель в оглушении без перерыва.
// ------------------------------------------------------------
void testEnchantmentsActOnHit() {
    group("бой: «Мороз» и «Молния» действуют при попадании, оглушение — с отдыхом (COMBAT-013)");

    combat::weapons();

    auto target = [](ecs::Registry& reg) {
        const ecs::Entity e = reg.create();
        ecs::Transform tf; tf.position = { 0.f, 0.f, 0.f }; reg.add(e, tf);
        ecs::Health h; h.max = 500.f; h.current = 500.f; reg.add(e, h);
        reg.add(e, combat::StatusEffects{});
        return e;
    };
    combat::DamageInstance base{};
    base.amount = 10.f;

    // ---- 1. Добавочный удар — следом за основным, мимо его неуязвимости ----
    for (const combat::EnchantmentId id : { combat::EnchantmentId::Frost, combat::EnchantmentId::Lightning }) {
        const combat::EnchantResult er = combat::applyEnchantment(base, combat::Enchantment{ id, 2 });
        const bool frost = id == combat::EnchantmentId::Frost;
        // Как было: второй вызов воронки в том же такте.
        ecs::Registry old;
        const ecs::Entity a = target(old);
        combat::applyDamage(old, a, er.primary);
        const f32 oldSec = combat::applyDamage(old, a, er.secondary);
        const auto* sa = old.get<combat::StatusEffects>(a);
        check(oldSec == 0.f && sa->slowTime == 0.f && !sa->stunned(),
              frost ? "без пометки «Мороз» упирается в неуязвимость основного"
                    : "без пометки «Молния» упирается в неуязвимость основного");
        // Теперь: добавочный удар того же удара.
        ecs::Registry reg;
        const ecs::Entity t = target(reg);
        const f32 main = combat::applyDamage(reg, t, er.primary);
        combat::DamageInstance sec = er.secondary;
        sec.followUp = main > 0.f;
        const f32 extra = combat::applyDamage(reg, t, sec);
        const auto* se = reg.get<combat::StatusEffects>(t);
        check(main > 0.f && extra > 0.f && (frost ? se->slowTime > 0.f : se->stunned()),
              frost ? "«Мороз II»: попадание — и урон холодом, и замедление"
                    : "«Молния II»: попадание — и урон молнией, и оглушение");
    }
    // Проводка: ближний удар и снаряд ставят пометку только за попавшим.
    {
        const std::string cc = readSource("app/src/main/cpp/src/combat/combat_controller.cpp");
        const std::string pr = readSource("app/src/main/cpp/src/combat/projectile.cpp");
        check(cc.find("sec.followUp = dmgMain > 0.f;") != std::string::npos &&
                  pr.find("sec.followUp = dmgMain > 0.f;") != std::string::npos,
              "ближний удар и снаряд ведут добавочный удар следом за попавшим основным");
        // Добив добавочным — убийство бьющего: опыт, счёт задания,
        // репутация (у снаряда бьющий в добавочном и так есть).
        check(cc.find("sec.sourceEntity = (u32)attacker;") != std::string::npos,
              "добавочный удар ближнего боя несёт бьющего");
    }

    // ---- 2. Оглушение не продлевается и не идёт подряд ----
    {
        combat::StatusEffects se;
        check(se.stun(0.6f) && se.stunned(), "первое оглушение ложится");
        check(!se.stun(0.6f), "по оглушённому — не продлевается");
        ecs::Registry reg;
        const ecs::Entity t = target(reg);
        *reg.get<combat::StatusEffects>(t) = se;
        constexpr f32 DT = 1.f / 60.f;
        for (int i = 0; i < 40; ++i) combat::tickStatuses(reg, DT);
        auto* st = reg.get<combat::StatusEffects>(t);
        check(!st->stunned() && st->stunRest > 0.f && !st->stun(0.6f),
              "кончилось — отдых: снова не оглушается");
        for (int i = 0; i < (int)(combat::STUN_REST_S / DT) + 2; ++i) combat::tickStatuses(reg, DT);
        check(st->stun(0.6f), "после отдыха оглушение снова ложится");
    }

    // ---- 3. «Молния III» не держит цель в оглушении ----
    //
    // Удар раз в 0,45 с десять секунд: в оглушении — меньше половины
    // времени, и каждое оглушение не длиннее одного удара «Молнии».
    {
        const combat::EnchantResult er = combat::applyEnchantment(
            base, combat::Enchantment{ combat::EnchantmentId::Lightning, 3 });
        ecs::Registry reg;
        const ecs::Entity t = target(reg);
        reg.get<ecs::Health>(t)->max = reg.get<ecs::Health>(t)->current = 1e6f;
        constexpr f32 DT = 1.f / 60.f;
        u32 stunnedTicks = 0, ticks = 0;
        for (f32 time = 0.f, next = 0.f; time < 10.f; time += DT, ++ticks) {
            if (time >= next) {
                next += 0.45f;
                const f32 main = combat::applyDamage(reg, t, er.primary);
                combat::DamageInstance sec = er.secondary;
                sec.followUp = main > 0.f;
                combat::applyDamage(reg, t, sec);
            }
            if (reg.get<combat::StatusEffects>(t)->stunned()) ++stunnedTicks;
            combat::tickStatuses(reg, DT);
            reg.get<ecs::Health>(t)->invulnTime = std::max(0.f, reg.get<ecs::Health>(t)->invulnTime - DT);
        }
        char m[160];
        std::snprintf(m, sizeof(m), "«Молния III» раз в 0,45 с: в оглушении %.0f%% времени",
                      100.0 * stunnedTicks / std::max(1u, ticks));
        check(stunnedTicks > 0 && stunnedTicks * 2 < ticks, m);
    }
}

// ------------------------------------------------------------
// Добавочный удар ближнего боя (проверяющий, 31 октября 2026): защиту и
// уворот решает основной удар, один раз, — отбитый парированием удар
// добавочного не несёт; а добив добавочным — убийство бьющего: опыт,
// счёт задания и репутация.
// ------------------------------------------------------------
void testFollowUpThroughMelee() {
    group("бой: добавочный удар — за основным: не отбивается второй раз, добив — бьющего");

    world::blocks();
    items::items();
    mobs::mobRegistry();
    combat::weapons();
    char m[200];

    jobs::gJobs.start(2);
    world::ChunkManager wd(0x51A87ULL, 2);
    if (!spellWorldReady(wd)) {
        check(false, "мир для удара построен");
        jobs::gJobs.stop();
        return;
    }
    const f32 air = (f32)wd.generator().reliefHeight(8, 8) + 20.f;

    struct Out {
        f32 dealt = 0.f; f32 parryGain = 0.f; bool slowed = false; bool slain = false; u64 xp = 0;
        bool guardHit = false; f32 stamSpent = 0.f; bool burning = false;
    };
    // Один замах мечом по одной твари со свежим реестром: тот же ключ
    // крита в каждом прогоне, разница — только в зачаровании и защите.
    // Защита: 0 — нет, 1 — поднята в последний миг (парирование),
    // 2 — держится давно (блок).
    enum { NO_GUARD = 0, PARRY = 1, BLOCK = 2 };
    auto swing = [&](combat::Enchantment ench, int guard, f32 hp, bool invulnerable = false) {
        Out o;
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(8.5f, air, 8.5f));
        const ecs::Entity me = pl.entity();
        auto* eq = reg.get<combat::EquippedWeapon>(me);
        if (!eq) return o;
        eq->weaponId = combat::WEAPON_IRON_SWORD;
        eq->enchant = ench;
        const ecs::Entity t = reg.create();
        ecs::Transform tf;
        tf.position = glm::vec3(8.5f, air, 7.2f);
        reg.add(t, tf);
        reg.add(t, ecs::Health{ hp, hp, 0.f, 0.f });
        reg.add(t, ecs::Collider{ glm::vec3(0.4f, 0.9f, 0.4f) });
        reg.add(t, ecs::EnemyTag{});
        reg.add(t, combat::Combatant{});
        reg.add(t, combat::StatusEffects{});
        reg.add(t, mobs::MobTag{ mobs::MOB_WOLF });
        ecs::AIAgent ai;
        ai.state = ecs::AIAgent::Chase;
        reg.add(t, ai);
        if (guard != NO_GUARD) {
            // Защита к бьющему: поднята в последний миг — парирование,
            // держится давно — блок, за выносливость.
            combat::GuardState g;
            g.up = true;
            g.armed = guard == PARRY;
            g.raisedFor = guard == PARRY ? 0.f : 5.f;
            g.facing = glm::vec3(0.f, 0.f, 1.f);
            reg.add(t, g);
            reg.add(t, combat::ResonanceState{});
            reg.add(t, ecs::Stamina{});
        }
        if (invulnerable) reg.get<ecs::Health>(t)->invulnTime = 100.f;
        const u64 xp0 = reg.get<progression::Progression>(me) ? reg.get<progression::Progression>(me)->xp : 0;
        const glm::vec3 origin = pl.controller.state().position + glm::vec3(0.f, 1.3f, 0.f);
        const glm::vec3 aim = glm::normalize(glm::vec3(0.f, -0.35f, -1.f));
        for (int i = 0; i < 40; ++i) {
            combat::CombatInput in;
            in.attackPressed = i == 0;
            combat::CombatAction act;
            combat::updateCombat(wd, nextTick(reg), nullptr, me, origin, aim, in, 1.f / 60.f, act);
        }
        if (const auto* h = reg.get<ecs::Health>(t)) o.dealt = h->max - h->current;
        if (const auto* r = reg.get<combat::ResonanceState>(t)) o.parryGain = r->value;
        if (const auto* se = reg.get<combat::StatusEffects>(t)) o.slowed = se->slowTime > 0.f;
        o.slain = reg.has<combat::Slain>(t);
        if (const auto* p = reg.get<progression::Progression>(me)) o.xp = p->xp - xp0;
        if (auto* g = reg.get<combat::GuardState>(t)) o.guardHit = g->takeResult() != combat::GuardResult::None;
        if (const auto* st = reg.get<ecs::Stamina>(t)) o.stamSpent = st->max - st->current;
        if (const auto* se = reg.get<combat::StatusEffects>(t)) o.burning = se->burnTime > 0.f;
        return o;
    };
    const combat::Enchantment frost{ combat::EnchantmentId::Frost, 2 };
    const combat::Enchantment bolt{ combat::EnchantmentId::Lightning, 2 };

    // ---- 1. Парирование: один раз, и добавочного нет ----
    {
        const Out plain = swing(combat::Enchantment{}, PARRY, 400.f);
        const Out cold  = swing(frost, PARRY, 400.f);
        std::snprintf(m, sizeof(m), "парировал: Резонанс защитника за простой меч %.0f, за «Мороз II» %.0f; "
                      "урон %.1f и %.1f", (double)plain.parryGain, (double)cold.parryGain,
                      (double)plain.dealt, (double)cold.dealt);
        check(plain.parryGain > 0.f && cold.parryGain == plain.parryGain && plain.dealt == 0.f &&
                  cold.dealt == 0.f, m);
        check(!cold.slowed, "отбитый удар «Мороза» не морозит: добавочного за ним нет");
    }

    // ---- 2. Добив добавочным — убийство бьющего ----
    {
        const Out probe = swing(combat::Enchantment{}, NO_GUARD, 400.f);
        const Out kill  = swing(bolt, NO_GUARD, probe.dealt + 0.5f);
        std::snprintf(m, sizeof(m), "основной снимает %.1f; у твари %.1f — добила «Молния», опыт +%llu",
                      (double)probe.dealt, (double)(probe.dealt + 0.5f), (unsigned long long)kill.xp);
        check(probe.dealt > 1.f && kill.slain && kill.xp > 0, m);
    }

    // ---- 3. Основной остановила неуязвимость — защиту решает добавочный ----
    //
    // Цель неуязвима после чужого удара и держит блок. Основной удар
    // кончается на неуязвимости, до защиты; поджог «Огня» её проходит —
    // и защиту решает сам, один раз: блок принят, выносливость
    // списана (проверяющий, 1 ноября 2026; прежде добавочный минул
    // защиту вовсе).
    {
        const combat::Enchantment fire{ combat::EnchantmentId::Fire, 2 };
        const Out plain = swing(combat::Enchantment{}, BLOCK, 400.f, true);
        const Out hot   = swing(fire, BLOCK, 400.f, true);
        std::snprintf(m, sizeof(m), "неуязвимая под блоком: простой меч — защита %s, выносливость −%.1f; "
                      "«Огонь II» — защита %s, выносливость −%.1f, горит %s",
                      plain.guardHit ? "решена" : "не тронута", (double)plain.stamSpent,
                      hot.guardHit ? "решена" : "не тронута", (double)hot.stamSpent, hot.burning ? "да" : "нет");
        check(!plain.guardHit && plain.stamSpent == 0.f && plain.dealt == 0.f, m);
        check(hot.guardHit && hot.stamSpent > 0.f && hot.burning,
              "поджог «Огня» по неуязвимой цели под блоком решает защиту сам: блок принят, а горит она всё равно");
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Добавочный удар снаряда — за основным, как у ближнего (находка
// проверяющего PR #218): отбитая парированием стрела не морозит и не
// травит, защитник получает за неё одну прибавку Резонанса, а не две.
// Прежде добавочный снова проходил resolveGuard: вторая прибавка
// защитнику, второе оглушение стрелка, и «Яд» с уроном 0 проходил
// парирование.
// ------------------------------------------------------------
void testFollowUpThroughProjectile() {
    group("бой: добавочный удар снаряда — за основным: отбитый не морозит и не травит");

    world::blocks();
    items::items();
    mobs::mobRegistry();
    combat::weapons();
    char m[220];

    jobs::gJobs.start(2);
    world::ChunkManager wd(0x51A88ULL, 2);
    if (!spellWorldReady(wd)) {
        check(false, "мир для выстрела построен");
        jobs::gJobs.stop();
        return;
    }
    const f32 air = (f32)wd.generator().reliefHeight(8, 8) + 20.f;

    struct Out { f32 dealt = 0.f; f32 parryGain = 0.f; bool slowed = false; bool poisoned = false; };
    // Одна стрела по одной твари со свежим реестром; защита — поднята в
    // последний миг (парирование) или её нет.
    auto shoot = [&](const combat::DamageInstance& sec, bool parry) {
        Out o;
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(8.5f, air, 8.5f));
        const ecs::Entity me = pl.entity();
        const ecs::Entity t = reg.create();
        ecs::Transform tf;
        tf.position = glm::vec3(8.5f, air, 4.5f);
        reg.add(t, tf);
        reg.add(t, ecs::Health{ 400.f, 400.f, 0.f, 0.f });
        reg.add(t, ecs::Collider{ glm::vec3(0.4f, 0.9f, 0.4f) });
        reg.add(t, ecs::EnemyTag{});
        reg.add(t, combat::Combatant{});
        reg.add(t, combat::StatusEffects{});
        reg.add(t, mobs::MobTag{ mobs::MOB_WOLF });
        ecs::AIAgent ai;
        ai.state = ecs::AIAgent::Chase;
        reg.add(t, ai);
        reg.add(t, combat::ResonanceState{});
        reg.add(t, ecs::Stamina{});
        if (parry) {
            combat::GuardState g;
            g.up = true;
            g.armed = true;
            g.raisedFor = 0.f;
            g.facing = glm::vec3(0.f, 0.f, 1.f);
            reg.add(t, g);
        }
        const glm::vec3 origin = pl.controller.state().position + glm::vec3(0.f, 1.3f, 0.f);
        combat::ProjectileSpawnParams p{};
        p.weaponId      = combat::WEAPON_ICE_NEEDLES;
        p.origin        = origin;
        p.direction     = glm::normalize(tf.position + glm::vec3(0.f, 0.9f, 0.f) - origin);
        p.ownerEntity   = (u32)me;
        p.ownerFaction  = combat::Faction::of(reg, me);
        p.damage.amount = 10.f;
        p.damage.type   = combat::DamageType::Physical;
        p.damage.sourceEntity = (u32)me;
        p.secondary     = sec;
        p.secondary.sourceEntity = (u32)me;
        p.speed         = 30.f;
        combat::spawnProjectile(reg, p);
        for (int i = 0; i < 60; ++i) combat::updateProjectiles(wd, reg, 1.f / 60.f);
        if (const auto* h = reg.get<ecs::Health>(t)) o.dealt = h->max - h->current;
        if (const auto* r = reg.get<combat::ResonanceState>(t)) o.parryGain = r->value;
        if (const auto* se = reg.get<combat::StatusEffects>(t)) {
            o.slowed = se->slowTime > 0.f;
            o.poisoned = se->poisonTime > 0.f;
        }
        return o;
    };
    combat::DamageInstance frost;
    frost.amount = 2.f;
    frost.type = combat::DamageType::Frost;
    frost.slowAmount = 0.4f;
    frost.slowDuration = 2.f;
    combat::DamageInstance venom;
    venom.type = combat::DamageType::Poison;
    venom.poisonDps = 2.f;
    venom.poisonTime = 3.f;

    // ---- 1. Без защиты добавочный действует — проверка видит его ----
    {
        const Out cold = shoot(frost, false);
        const Out sick = shoot(venom, false);
        std::snprintf(m, sizeof(m), "без защиты: урон %.1f, «Мороз» морозит — %s, «Яд» травит — %s",
                      (double)cold.dealt, cold.slowed ? "да" : "нет", sick.poisoned ? "да" : "нет");
        check(cold.dealt > 0.f && cold.slowed && sick.poisoned, m);
    }
    // ---- 2. Парирование: один раз, добавочного нет ----
    {
        const Out plain = shoot(combat::DamageInstance{}, true);
        const Out cold  = shoot(frost, true);
        const Out sick  = shoot(venom, true);
        std::snprintf(m, sizeof(m), "отбил стрелу: Резонанс защитника за простую %.0f, с «Морозом» %.0f, "
                      "с «Ядом» %.0f; урон %.1f, %.1f, %.1f", (double)plain.parryGain,
                      (double)cold.parryGain, (double)sick.parryGain, (double)plain.dealt,
                      (double)cold.dealt, (double)sick.dealt);
        check(plain.parryGain > 0.f && cold.parryGain == plain.parryGain &&
                  sick.parryGain == plain.parryGain && plain.dealt == 0.f && cold.dealt == 0.f &&
                  sick.dealt == 0.f, m);
        check(!cold.slowed && !sick.poisoned,
              "отбитая стрела не морозит и не травит: добавочного за ней нет");
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Финишер — своя форма у семейства оружия (ROADMAP «Резонанс — главная
// механика», раздел 9; версия 1 — не меньше трёх форм): меч режет
// дугой, топор бьёт в точку перед собой, копьё — прямым выбросом,
// кинжал и кулак — коротким всплеском; числа — content/finishers.toml.
// ------------------------------------------------------------
void testFinisherFormsByWeapon() {
    group("Резонанс: у финишера своя форма по семейству оружия");

    using combat::FinisherForm;
    char m[260];

    // ---- 1. Форма — по оружию ----
    auto formOf = [](u16 id) { return combat::finisherFormOf(combat::weapons().get(id)); };
    check(formOf(combat::WEAPON_IRON_SWORD) == FinisherForm::Sweep &&
          formOf(combat::WEAPON_IRON_AXE) == FinisherForm::Smash &&
          formOf(combat::WEAPON_IRON_SPEAR) == FinisherForm::Lance &&
          formOf(combat::WEAPON_IRON_DAGGER) == FinisherForm::Flurry &&
          formOf(combat::WEAPON_NONE) == FinisherForm::Flurry,
          "меч — разрез, топор — удар сверху, копьё — выпад, кинжал и кулак — всплеск");
    check(formOf(combat::WEAPON_HUNTING_BOW) == FinisherForm::Burst &&
          formOf(combat::WEAPON_FIRE_STAFF) == FinisherForm::Burst &&
          formOf(combat::WEAPON_THROWING_KNIFE) == FinisherForm::Burst,
          "лук, посох и метательное — всплеск вокруг");

    // ---- 1б. Поза (раздел 8): замах назад, высвобождение, возврат ----
    {
        const f32 w = player::FINISHER_WINDUP_S / player::FINISHER_POSE_S;
        auto arm = [](f32 p, bool flurry) { return player::finisherArm(1.f - p, flurry); };
        f32 top = -2.f, end = arm(0.999f, false);
        for (f32 p = w; p < 1.f; p += 0.01f) top = std::max(top, arm(p, false));
        check(arm(0.f, false) <= 0.f && std::fabs(arm(w - 1e-3f, false) + 1.f) < 0.02f &&
                  top > 0.95f && std::fabs(end) < 0.05f,
              "поза: к удару рука отведена до конца, высвобождение — до конца вперёд, затем покой");
        // Серия у кинжала и кулака — три тычка: три вершины после замаха.
        u32 peaks = 0;
        f32 prev = arm(w, true), prevUp = 0.f;
        for (f32 p = w + 0.005f; p < 1.f; p += 0.005f) {
            const f32 v = arm(p, true);
            if (prevUp > 0.f && v < prev && prev > 0.3f) ++peaks;
            prevUp = v - prev;
            prev = v;
        }
        char pm[120];
        std::snprintf(pm, sizeof(pm), "серия тычков: вершин %u", peaks);
        check(peaks == 3, pm);
    }

    // ---- 2. Числа — из файла ----
    const platform::DirAssets gameData({ "app/src/main/data" });
    {
        data::Errors err;
        check(combat::loadFinishers(gameData, err), "content/finishers.toml читается");
        bool all = true;
        for (u32 f = 0; f < (u32)FinisherForm::Count; ++f)
            all = all && combat::finisherDef((FinisherForm)f).reach > 0.f;
        check(all, "у каждой формы — своя зона");
        // Цвет формы — свой и не цвет всплеска первого проявления:
        // по вспышке видно, чем ударили (3.4.1, раздел 22).
        bool distinct = true, sparked = true;
        for (u32 a = 0; a < (u32)FinisherForm::Count; ++a) {
            const combat::FinisherDef& da = combat::finisherDef((FinisherForm)a);
            distinct = distinct && da.color != player::RESONANCE_AWAKENING_COLOR;
            sparked = sparked && da.sparks > 0 && da.sparks <= 64 && da.sparkSpeed > 0.f;
            for (u32 b = a + 1; b < (u32)FinisherForm::Count; ++b) {
                const u32 ca = da.color, cb = combat::finisherDef((FinisherForm)b).color;
                i32 diff = 0;
                for (int sh = 8; sh <= 24; sh += 8)
                    diff += std::abs((i32)((ca >> sh) & 0xFFu) - (i32)((cb >> sh) & 0xFFu));
                distinct = distinct && diff >= 60;
            }
        }
        check(distinct, "цвета форм различимы между собой и с всплеском первого проявления");
        check(sparked, "у каждой формы — свои искры, в пределе пула");
    }

    // ---- 3. Зоны: кого задевает каждая форма ----
    // Герой в начале координат, бьёт с высоты груди лицом к +z; цель —
    // середина тела твари в полблока радиусом.
    {
        const glm::vec3 o{ 0.f, 1.3f, 0.f }, fwd{ 0.f, 0.f, 1.f };
        constexpr f32 R = 0.4f;
        auto at = [&](FinisherForm f, f32 x, f32 z) {
            return combat::finisherReaches(combat::finisherDef(f), o, fwd, glm::vec3(x, 0.9f, z), R);
        };
        check(at(FinisherForm::Sweep, 2.5f, 2.5f) && at(FinisherForm::Sweep, 3.f, 0.f) &&
              !at(FinisherForm::Sweep, 0.f, -3.f) && !at(FinisherForm::Sweep, 0.f, 6.f),
              "меч: дуга перед собой и по бокам, за спиной и вдали — нет");
        check(at(FinisherForm::Lance, 0.f, 7.f) && !at(FinisherForm::Lance, 2.5f, 1.f) &&
              !at(FinisherForm::Lance, 0.f, -2.f),
              "копьё: в семи блоках по взгляду — да, в шаге сбоку и сзади — нет");
        check(at(FinisherForm::Smash, 0.f, 4.f) && at(FinisherForm::Smash, 2.5f, 2.f) &&
              !at(FinisherForm::Smash, 0.f, -2.f),
              "топор: вокруг точки удара перед собой — да, за спиной — нет");
        check(at(FinisherForm::Flurry, 1.5f, -1.f) && !at(FinisherForm::Flurry, 0.f, 3.5f),
              "кинжал: вплотную с любой стороны — да, в трёх с половиной — нет");
        check(at(FinisherForm::Burst, 0.f, -5.f), "всплеск: вокруг на пять блоков, и за спиной");
        // Формы и правда разные: дальше всех вперёд — копьё, шире всех
        // по бокам вблизи — меч, только рядом — кинжал.
        check(!at(FinisherForm::Sweep, 0.f, 7.f) && !at(FinisherForm::Smash, 0.f, 7.f) &&
              !at(FinisherForm::Flurry, 0.f, 7.f) && !at(FinisherForm::Burst, 0.f, 7.f),
              "в семи блоках впереди достаёт только копьё");
    }

    // ---- 4. Ошибки файла ----
    {
        struct Mem : platform::Assets {
            std::string text;
            bool read(const char*, std::vector<u8>& out) const override {
                out.assign(text.begin(), text.end());
                return true;
            }
        } mem;
        const f32 lanceBefore = combat::finisherDef(FinisherForm::Lance).reach;
        // Разрез в плохом файле — 4, в настоящем — 4,5: проверка
        // «прежние числа» по нему отличит старую таблицу от плохой.
        const f32 sweepBefore = combat::finisherDef(FinisherForm::Sweep).reach;
        mem.text = "[slash]\nreach = 4\ncolor = \"#FFFFFF\"\n"
                   "[chop]\nreach = 3\ncolor = \"#FFFFFF\"\n"
                   "[thrust]\nreach = 8\nwidth = 1\narc = 90\ncolor = \"#FFFFFF\"\n"
                   "[stab]\nreach = 2\ncolor = \"#FFFFFF\"\n"
                   "[whirl]\nreach = 2\ncolor = \"#FFFFFF\"\n";
        data::Errors err;
        const bool ok = combat::loadFinishers(mem, err);
        bool noBurst = false, strip = false, unknown = false;
        for (const std::string& e : err.list()) {
            if (e.find("burst") != std::string::npos) noBurst = true;
            if (e.find("width") != std::string::npos) strip = true;
            if (e.find("whirl") != std::string::npos) unknown = true;
        }
        std::snprintf(m, sizeof(m), "файл без формы, с полосой в секторе и с чужой формой не проходит "
                      "(нет burst — %d, полоса — %d, чужая — %d)", noBurst, strip, unknown);
        check(!ok && noBurst && strip && unknown, m);
        check(combat::finisherDef(FinisherForm::Lance).reach == lanceBefore &&
              combat::finisherDef(FinisherForm::Sweep).reach == sweepBefore && sweepBefore != 4.f,
              "при ошибке остаются прежние числа");
    }

    // ---- 5. В деле: копьё достаёт вдаль, кулак — только рядом ----
    jobs::gJobs.start(2);
    {
        world::ChunkManager world(0xF1A5, 2);
        bool ready = loadUntilReady(world, { 8.f, 70.f, 8.f }, 8, 8);
        check(ready, "мир построен");
        if (ready) {
            const i32 surf = world.generator().reliefHeight(8, 8) + 4;
            for (i32 z = -8; z <= 24; ++z)
                for (i32 x = -4; x <= 14; ++x) {
                    world.setVoxel(x, surf - 1, z, world::STONE);
                    for (i32 y = surf; y < surf + 4; ++y) world.setVoxel(x, y, z, world::AIR);
                }
            // Удар финишера оружием `weapon`: герой в (4.5, 4.5) лицом к
            // +z, твари — в точках `spots` (смещения от героя); какие
            // задеты. Что прозвучало и сколько искр — в heard и sparks.
            audio::SoundId heard = audio::SOUND_COUNT;
            u32 sparks = 0;
            bool ducked = false, posed = false, early = false;
            auto strike = [&](u16 weapon, std::initializer_list<glm::vec2> spots) {
                std::vector<bool> hurt;
                ecs::Registry reg;
                player::Player pl;
                const glm::vec3 me{ 4.5f, (f32)surf, 4.5f };
                pl.init(reg, me);
                auto* ab = reg.get<progression::Abilities>(pl.entity());
                auto* eq = reg.get<combat::EquippedWeapon>(pl.entity());
                auto* rs = reg.get<combat::ResonanceState>(pl.entity());
                if (!ab || !eq || !rs) return hurt;
                ab->grant(progression::ABILITY_FINISHER);
                // Самый первый финишер — с остановкой и аккордом мира поверх
                // звука формы (фаза 5; tests_player.cpp): здесь — обычный.
                ab->firstFinisherDone = true;
                eq->weaponId = weapon;
                for (int i = 0; i < 60; ++i) pl.update(world, {}, 1.f / 60.f, 0.f, 0.f);
                std::vector<ecs::Entity> beasts;
                for (const glm::vec2& s : spots)
                    beasts.push_back(mobs::spawnMob(world, reg, mobs::MOB_WOLF,
                                                  pl.controller.state().position + glm::vec3(s.x, 0.f, s.y), 0));
                for (int i = 0; i < 12 && !rs->finisherReady; ++i) rs->onHit(false);
                player::PlayerInput fin; fin.finisherInput = true;
                audio::AudioEngine snd;   // без init(): поток не нужен
                audio::events().setEngine(&snd);
                world::particles().reset();
                pl.update(world, fin, 1.f / 60.f, 0.f, 0.f);
                // Замах (раздел 8): поза и сходящиеся следы сразу, удар —
                // через FINISHER_WINDUP_S; до него никто не задет.
                const auto* gs = reg.get<player::Gesture>(pl.entity());
                posed = gs && gs->finisher > 0.9f &&
                        gs->finisherForm == (u8)combat::finisherFormOf(combat::weapons().get(weapon));
                const u32 traces = world::particles().liveCount();
                for (int i = 0; i < 30 && !pl.pendingMusicDuck; ++i) {
                    bool anyHurt = false;
                    for (ecs::Entity e : beasts) {
                        const auto* hp = e.valid() ? reg.get<ecs::Health>(e) : nullptr;
                        anyHurt = anyHurt || (hp && hp->current < hp->max);
                    }
                    early = early || anyHurt;
                    world::particles().reset();
                    pl.update(world, {}, 1.f / 60.f, 0.f, 0.f);
                }
                posed = posed && traces > 0;
                heard = audio::events().lastSound();
                sparks = world::particles().liveCount();
                ducked = pl.pendingMusicDuck;
                audio::events().setEngine(nullptr);
                for (ecs::Entity e : beasts) {
                    const auto* hp = e.valid() ? reg.get<ecs::Health>(e) : nullptr;
                    hurt.push_back(hp && hp->current < hp->max);
                }
                return hurt;
            };
            const auto spear = strike(combat::WEAPON_IRON_SPEAR, { { 0.f, 7.f }, { 3.f, 1.f } });
            const audio::SoundId spearSound = heard;
            const u32 spearSparks = sparks;
            const auto fist  = strike(combat::WEAPON_NONE, { { 0.f, -1.5f }, { 0.f, 4.f } });
            // Свой звук и искры формы (ROADMAP 3.4.1, разделы 21, 22).
            std::snprintf(m, sizeof(m), "звук формы: копьё — выпад (%u), кулак — тычки (%u); искр "
                          "копья %u, кулака %u",
                          (u32)spearSound, (u32)heard, spearSparks, sparks);
            check(spearSound == audio::SOUND_FINISHER_LANCE && heard == audio::SOUND_FINISHER_FLURRY &&
                      spearSparks >= combat::finisherDef(FinisherForm::Lance).sparks / 2 &&
                      sparks >= combat::finisherDef(FinisherForm::Flurry).sparks / 2,
                  m);
            check(ducked, "финишер просит у музыки «миг тишины» (раздел 21)");
            check(posed && !early,
                  "нажатие — поза формы и сходящиеся следы, удар — после замаха, не раньше");
            std::snprintf(m, sizeof(m), "копьё: в 7 блоках впереди задет — %d, в 3 сбоку — %d; кулак: "
                          "сзади вплотную — %d, в 4 впереди — %d",
                          spear.size() > 0 && spear[0], spear.size() > 1 && spear[1],
                          fist.size() > 0 && fist[0], fist.size() > 1 && fist[1]);
            check(spear.size() == 2 && spear[0] && !spear[1] && fist.size() == 2 && fist[0] && !fist[1], m);
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Финишер и разговор в одном такте (повторная проверка PR #197):
// «поговорить» вместе с финишером открывало разговор, тратило шкалу,
// а следующий такт отменял удар — шкала пропадала. И в замахе
// заговорить нельзя: удар — после замаха.
// ------------------------------------------------------------
void testFinisherAndTalkSameTick() {
    group("финишер: разговор в том же такте шкалу не тратит, в замахе — не начинается");
    jobs::gJobs.start(2);
    {
        world::ChunkManager world(0xF1A7, 2);
        bool ready = loadUntilReady(world, { 8.f, 70.f, 8.f }, 8, 8);
        check(ready, "мир построен");
        if (ready) {
            const i32 surf = world.generator().reliefHeight(8, 8) + 4;
            for (i32 z = -4; z <= 14; ++z)
                for (i32 x = -4; x <= 14; ++x) {
                    world.setVoxel(x, surf - 1, z, world::STONE);
                    for (i32 y = surf; y < surf + 4; ++y) world.setVoxel(x, y, z, world::AIR);
                }
            for (int mode = 0; mode < 2; ++mode) {
                ecs::Registry reg;
                player::Player pl;
                pl.init(reg, glm::vec3(4.5f, (f32)surf, 4.5f));
                auto* ab = reg.get<progression::Abilities>(pl.entity());
                auto* rs = reg.get<combat::ResonanceState>(pl.entity());
                if (!ab || !rs) { check(false, "у героя есть способности и шкала"); continue; }
                ab->grant(progression::ABILITY_FINISHER);
                for (int i = 0; i < 30; ++i) pl.update(world, {}, 1.f / 60.f, 0.f, 0.f);
                // Житель прямо перед героем (лицом к +z), в досягаемости.
                const ecs::Entity npc = npc::spawnNpc(world, reg, npc::NPC_VILLAGER,
                                                      pl.controller.state().position + glm::vec3(0.f, 0.f, 2.f),
                                                      0xC0FFEEull + (u64)mode);
                for (int i = 0; i < 3; ++i) pl.update(world, {}, 1.f / 60.f, 0.f, 0.f);
                for (int i = 0; i < 12 && !rs->finisherReady; ++i) rs->onHit(false);
                const f32 full = rs->value;
                auto* dlg = reg.get<npc::ActiveDialogue>(pl.entity());
                if (!npc.valid() || !dlg || !rs->finisherReady) {
                    check(false, "житель рядом, шкала полна");
                    continue;
                }
                if (mode == 0) {
                    player::PlayerInput both;
                    both.finisherInput = true;
                    both.interactPressed = true;
                    pl.update(world, both, 1.f / 60.f, 0.f, 0.f);
                    const auto* g = reg.get<player::Gesture>(pl.entity());
                    check(dlg->active, "«поговорить» открыло разговор");
                    check(rs->value >= full - 0.01f && (!g || g->finisher == 0.f),
                          "финишер в том же такте шкалу не потратил и в замах не встал");
                } else {
                    player::PlayerInput fin;
                    fin.finisherInput = true;
                    pl.update(world, fin, 1.f / 60.f, 0.f, 0.f);
                    player::PlayerInput talk;
                    talk.interactPressed = true;
                    pl.update(world, talk, 1.f / 60.f, 0.f, 0.f);
                    check(!dlg->active, "в замахе заговорить нельзя");
                    bool struck = false;
                    for (int i = 0; i < 30 && !struck; ++i) {
                        pl.update(world, {}, 1.f / 60.f, 0.f, 0.f);
                        struck = pl.pendingMusicDuck;
                    }
                    check(struck, "удар — после замаха, как обычно");
                }
            }
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Смерть ложится, а не встаёт (аудит AA-готовности, ART-003).
//
// Крен смерти убывал от полного к нулю: тварь падала за один кадр и
// 1,6 с вставала, житель ещё и тонул стоя, а павший участник 2,5 с
// паузы смерти стоял в позе покоя. Теперь крен растёт от нуля, тело
// ложится и лежит; участнику позу ставит его счёт смертей.
// ------------------------------------------------------------
void testDeathPoseLiesDown() {
    group("анимация: смерть — тело ложится и лежит");
    char m[200];

    auto rootRoll = [](const entity::Rig& rig, f32 death) {
        anim::AnimState st;
        st.death = death;
        entity::Pose pose;
        anim::poseFor(rig, pose, st);
        f32 roll = 0.f;
        for (u8 i = 0; i < rig.count && i < entity::MAX_PARTS; ++i)
            if (rig.parts[i].parent < 0) roll = std::fabs(pose.euler[i].z);
        return roll;
    };
    struct Who { const char* name; const entity::Rig* rig; };
    const Who who[] = { { "волк", &mobs::rigFor(mobs::MOB_WOLF) },
                        { "разбойник", &mobs::rigFor(mobs::MOB_BANDIT) },
                        { "участник", &player::rig() } };
    for (const Who& w : who) {
        const f32 early = rootRoll(*w.rig, 0.05f), late = rootRoll(*w.rig, 1.5f);
        bool rising = true;
        f32 prev = 0.f;
        for (f32 t = 0.01f; t < 3.f; t += 0.05f) {
            const f32 r = rootRoll(*w.rig, t);
            rising = rising && r + 1e-5f >= prev;
            prev = r;
        }
        std::snprintf(m, sizeof(m), "%s: крен через 0,05 с — %.2f рад (< 0,2), через 1,5 с — %.2f (> 1,2), "
                      "и не убывает", w.name, (double)early, (double)late);
        check(early < 0.2f && late > 1.2f && rising, m);
    }

    // Павший участник лежит в чужих глазах: поза — по его счёту смертей.
    const std::string r = readSource("app/src/main/cpp/src/render/npc_renderer.cpp");
    const usize at = r.find("void NpcRenderer::appendPlayer(");
    const usize pose = r.find("anim::poseFor(rg, pose, st);", at);
    const usize death = r.find("st.death  = std::max(dc->fallenFor, 1e-3f);", at);
    check(at != std::string::npos && death != std::string::npos && death < pose,
          "павший участник — в позе смерти по секундам с гибели (player::DeathCount)");
    const std::string pc = readSource("app/src/main/cpp/src/player/player.cpp");
    check(pc.find("dc->fallenFor = DEATH_DELAY - deathTimer;") != std::string::npos,
          "секунды с гибели считает пауза смерти участника");
}

// ------------------------------------------------------------
// Состояния, по которым игрок решает, — на модели (аудит AA-готовности,
// ART-006): спящий хозяин зала, оглушённая тварь, попадание. Прежде
// рендер их не читал: спящий стоял в той же позе покоя, что
// стерегущий, оглушённый — тоже, удар отмечала только вспышка.
// ------------------------------------------------------------
void testStatesOnModel() {
    group("анимация: сон, оглушение и попадание видны на модели");
    char m[220];
    auto partEuler = [](const entity::Rig& rig, const anim::AnimState& st, entity::PartRole role,
                        bool root = false) {
        entity::Pose pose;
        anim::poseFor(rig, pose, st);
        for (u8 i = 0; i < rig.count && i < entity::MAX_PARTS; ++i)
            if (root ? rig.parts[i].parent < 0 : rig.parts[i].role == role) return pose.euler[i];
        return glm::vec3(0.f);
    };
    struct Who { const char* name; const entity::Rig* rig; };
    const Who who[] = { { "волк", &mobs::rigFor(mobs::MOB_WOLF) },
                        { "разбойник", &mobs::rigFor(mobs::MOB_BANDIT) },
                        { "хозяин зала", &mobs::rigFor(mobs::MOB_BOSS_WARDEN) } };
    for (const Who& w : who) {
        anim::AnimState idle;
        idle.time = 1.3f;
        // ---- Сон: голова опущена, корпус осел ----
        anim::AnimState sleep = idle;
        sleep.sleep = 1.f;
        const glm::vec3 h0 = partEuler(*w.rig, idle, entity::PartRole::Head);
        const glm::vec3 h1 = partEuler(*w.rig, sleep, entity::PartRole::Head);
        // ---- Оглушение: корпус качается во времени ----
        anim::AnimState a = idle, b = idle;
        a.stun = b.stun = 1.f;
        // Пол-периода качания (3,2 рад/с): крены в разные стороны.
        a.time = 0.5f;
        b.time = a.time + 3.14159265f / 3.2f;
        const f32 swayA = partEuler(*w.rig, a, entity::PartRole::Torso).z;
        const f32 swayB = partEuler(*w.rig, b, entity::PartRole::Torso).z;
        // ---- Попадание спереди: корень откинут назад и возвращается ----
        anim::AnimState hit = idle;
        hit.hit = 1.f;
        hit.hitDir = { 0.f, 1.f };
        const f32 r0 = partEuler(*w.rig, idle, entity::PartRole::Root, true).x;
        const f32 r1 = partEuler(*w.rig, hit, entity::PartRole::Root, true).x;
        hit.hit = 0.f;
        const f32 r2 = partEuler(*w.rig, hit, entity::PartRole::Root, true).x;
        // Удар слева (+X модели, orientation.h): крен прочь — верх в −X,
        // то есть поворот вокруг Z положительный.
        anim::AnimState side = idle;
        side.hit = 1.f;
        side.hitDir = { 1.f, 0.f };
        const f32 z0 = partEuler(*w.rig, idle, entity::PartRole::Root, true).z;
        const f32 z1 = partEuler(*w.rig, side, entity::PartRole::Root, true).z;
        std::snprintf(m, sizeof(m), "%s: сон — голова ниже на %.2f рад; оглушение — крен корпуса %.2f → %.2f; "
                      "удар спереди — корень назад на %.2f, после — %.3f",
                      w.name, (double)(h1.x - h0.x), (double)swayA, (double)swayB, (double)(r0 - r1),
                      (double)std::fabs(r2 - r0));
        check(h1.x - h0.x > 0.4f && std::fabs(swayA - swayB) > 0.2f && r0 - r1 > 0.2f &&
                  std::fabs(r2 - r0) < 1e-5f, m);
        // Верх модели после поворота вокруг Z на z: (−sin z, cos z) —
        // при z > 0 он уходит в −X, прочь от удара слева.
        std::snprintf(m, sizeof(m), "%s: удар слева — крен %.2f рад, верх уходит вправо, прочь от удара",
                      w.name, (double)(z1 - z0));
        check(z1 - z0 > 0.2f && -std::sin(z1) < -std::sin(z0), m);
    }
    // Оглушённый двуногий опускает руки и в замахе: удара он не держит.
    {
        const entity::Rig& rig = mobs::rigFor(mobs::MOB_BANDIT);
        anim::AnimState st;
        st.attack = -1.f;
        st.attackShape = anim::AttackShape::Slash;
        const glm::vec3 raised = partEuler(rig, st, entity::PartRole::UpperArmR);
        st.stun = 1.f;
        const glm::vec3 limp = partEuler(rig, st, entity::PartRole::UpperArmR);
        glm::vec3 rest{ 0.f };
        for (u8 i = 0; i < rig.count && i < entity::MAX_PARTS; ++i)
            if (rig.parts[i].role == entity::PartRole::UpperArmR) rest = rig.rest.euler[i];
        check(glm::length(raised - rest) > 0.3f && glm::length(limp - rest) < 1e-4f,
              "оглушённый разбойник в замахе — рука повисла");
    }
    // Рендер тварей кладёт эти состояния в позу.
    const std::string r = readSource("app/src/main/cpp/src/render/mob_renderer.cpp");
    check(r.find("st.sleep = bf && bf->asleep") != std::string::npos &&
              r.find("st.stun = std::min(1.f, se->stunTime / 0.25f)") != std::string::npos &&
              r.find("st.hit = ai->damageFlash / mobs::HIT_FLASH_S") != std::string::npos &&
              r.find("se->flashFromSource && se->lastAttacker != 0") != std::string::npos,
          "рендер тварей передаёт позе сон хозяина зала, оглушение и попадание — от ударившего");
    // Направление — только у удара с источником: ожог лавой его не задаёт.
    {
        ecs::Registry reg;
        const ecs::Entity t = reg.create();
        reg.add(t, ecs::Health{ 100.f, 100.f, 0.f, 0.f });
        reg.add(t, combat::StatusEffects{});
        const ecs::Entity src = reg.create();
        combat::DamageInstance hitBy;
        hitBy.amount = 1.f;
        hitBy.sourceEntity = (u32)src;
        combat::applyDamage(reg, t, hitBy);
        const bool fromSrc = reg.get<combat::StatusEffects>(t)->flashFromSource;
        reg.get<ecs::Health>(t)->invulnTime = 0.f;
        combat::DamageInstance lava;
        lava.amount = 1.f;
        combat::applyDamage(reg, t, lava);
        const bool fromLava = reg.get<combat::StatusEffects>(t)->flashFromSource;
        check(fromSrc && !fromLava, "вспышка удара — от источника, ожога без источника — нет");
    }
}

// ------------------------------------------------------------
// Сила тварей по месту (LOOP-006, ответ автора 5 ноября 2026): после
// среза мир не становился опаснее — твари у замка за три тысячи блоков
// были те же, что у первой деревни. Теперь сила растёт с удалением от
// начала пути и в Чёрном лесу; от настроек игрока она не зависит (Р23):
// у функции нет входа настроек, только место.
// ------------------------------------------------------------
void testDangerByPlace() {
    group("сила тварей по месту: удаление от начала пути и Чёрный лес (LOOP-006)");
    world::blocks();
    items::items();
    mobs::mobRegistry();
    char m[200];

    const mobs::DangerCurve& c = mobs::mobRegistry().danger();
    std::snprintf(m, sizeof(m), "числа из [danger] в mobs.toml: круг %.0f, +%.2f за 1000, потолок %.2f, лес ×%.2f",
                  (double)c.calmRadius, (double)c.perThousand, (double)c.maxPower, (double)c.blight);
    check(c.calmRadius == 900.f && c.perThousand == 0.5f && c.maxPower == 2.5f && c.blight == 1.35f, m);
    check(mobs::dangerPower(c, 0.f, false) == 1.f && mobs::dangerPower(c, 900.f, false) == 1.f,
          "в спокойном круге — срез — сила 1");
    check(std::fabs(mobs::dangerPower(c, 1900.f, false) - 1.5f) < 1e-4f,
          "в тысяче блоков за кругом — 1,5");
    check(mobs::dangerPower(c, 1e6f, false) == 2.5f, "выше потолка не растёт");
    check(std::fabs(mobs::dangerPower(c, 0.f, true) - 1.35f) < 1e-4f &&
              std::fabs(mobs::dangerPower(c, 1900.f, true) - 1.5f * 1.35f) < 1e-4f,
          "Чёрный лес — поверх удаления, и у начала пути тоже");
    check(mobs::dangerPower(c, std::nanf(""), false) == 1.f && mobs::dangerPower(c, -5.f, false) == 1.f,
          "NaN и минус — как у начала пути");
    bool rising = true;
    for (f32 d = 0.f; d < 6000.f; d += 50.f)
        rising &= mobs::dangerPower(c, d + 50.f, false) >= mobs::dangerPower(c, d, false);
    check(rising, "дальше — не слабее");

    // ---- spawnMob: сила — по месту появления ----
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    constexpr u64 SEED = 0xA2C4u;
    world::ChunkManager world(SEED, 2);
    bool ready = loadUntilReady(world, { 8.f, 70.f, 8.f }, 8, 8);
    check(ready, "мир построен");
    if (!ready) { jobs::gJobs.stop(); return; }
    const i32 F = world.generator().reliefHeight(8, 8) + 6;
    for (i32 z = -12; z <= 28; ++z)
        for (i32 x = -12; x <= 28; ++x) {
            world.setVoxel(x, F - 1, z, world::STONE);
            for (i32 y = F; y < F + 6; ++y) world.setVoxel(x, y, z, world::AIR);
        }
    const glm::vec3 at{ 8.5f, (f32)F, 8.5f };
    const bool blight = world.generator().biomeAt(8, 8) == world::Blight;
    struct Spawned { f32 power = 0.f, health = 0.f, max = 0.f; };
    auto spawnAt = [&](u16 mob, const mobs::DangerOrigin* origin) {
        ecs::Registry reg;
        reg.setService<mobs::DangerOrigin>(const_cast<mobs::DangerOrigin*>(origin));
        Spawned s;
        const ecs::Entity e = mobs::spawnMob(world, reg, mob, at);
        if (!e.valid()) return s;
        s.power = reg.get<mobs::MobTag>(e)->power;
        s.health = reg.get<ecs::Health>(e)->current;
        s.max = reg.get<ecs::Health>(e)->max;
        reg.setService<mobs::DangerOrigin>(nullptr);
        return s;
    };
    const mobs::MobDef& wolf = mobs::mobRegistry().get(mobs::MOB_WOLF);
    const mobs::DangerOrigin near{ { at.x, at.z } };
    const mobs::DangerOrigin far{ { at.x - 2900.f, at.z } };
    const Spawned wNear = spawnAt(mobs::MOB_WOLF, &near);
    const Spawned wFar = spawnAt(mobs::MOB_WOLF, &far);
    const Spawned wNone = spawnAt(mobs::MOB_WOLF, nullptr);
    const f32 wantNear = mobs::dangerPower(c, 0.f, blight);
    const f32 wantFar = mobs::dangerPower(c, 2900.f, blight);
    std::snprintf(m, sizeof(m), "волк у начала пути — сила %.2f, здоровье %.0f; в 2900 блоках — %.2f, %.0f "
                  "(ждали %.2f и %.2f; Чёрный лес %d)", (double)wNear.power, (double)wNear.max,
                  (double)wFar.power, (double)wFar.max, (double)wantNear, (double)wantFar, blight);
    check(std::fabs(wNear.power - wantNear) < 1e-4f && std::fabs(wFar.power - wantFar) < 1e-4f &&
              std::fabs(wFar.max - wolf.maxHealth * wantFar) < 1e-3f && wFar.health == wFar.max &&
              wFar.power > wNear.power, m);
    check(wNone.power == 1.f && wNone.max == wolf.maxHealth, "без начала пути (проверки, полигон) — сила 1");
    const Spawned sheep = spawnAt(mobs::MOB_SHEEP, &far);
    check(sheep.power == 1.f, "мирная овца вдали не сильнее");
    // Хозяину зала место не нужно ровным: проверяем только силу.
    {
        ecs::Registry reg;
        reg.setService<mobs::DangerOrigin>(const_cast<mobs::DangerOrigin*>(&far));
        const ecs::Entity b = mobs::spawnMob(world, reg, mobs::MOB_BOSS_HOLLOW, at);
        check(b.valid() && reg.get<mobs::MobTag>(b)->power == 1.f &&
                  reg.get<ecs::Health>(b)->max == mobs::mobRegistry().get(mobs::MOB_BOSS_HOLLOW).maxHealth,
              "хозяин зала вдали — как выверен: сила 1");
        reg.setService<mobs::DangerOrigin>(nullptr);
    }
    jobs::gJobs.stop();

    // Урон, яд и опыт — с той же силой; начало пути — точка появления.
    const std::string ai = readSource("app/src/main/cpp/src/mobs/mob_ai.cpp");
    check(ai.find("dmg.amount     = damage * power;") != std::string::npos &&
              ai.find("dmg.poisonDps  = poisonDps * power;") != std::string::npos &&
              ai.find("p.damage.amount       = def.attackDamage * (tag ? tag->power : 1.f);") != std::string::npos,
          "удар, яд и стрела твари — с её силой");
    // Доли здоровья — от своего максимума: при силе 2,5 отход по
    // архетипу шёл бы на 16 % вместо 40 % (проверяющий PR #225).
    check(ai.find("/ def.maxHealth") == std::string::npos &&
              ai.find("hp->current / hp->max < arch.fleeBelow") != std::string::npos &&
              ai.find("def.healAmount * tag->power") != std::string::npos,
          "отход, выход из бегства, фазы и лечение — от здоровья самой твари");
    const std::string spw = readSource("app/src/main/cpp/src/mobs/spawner.cpp");
    check(spw.find("if (auto* t = reg.get<MobTag>(h)) t->power = 1.f;") != std::string::npos,
          "помощники хозяина зала — сила 1, как у него");
    const std::string xp = readSource("app/src/main/cpp/src/combat/status_effects.cpp");
    check(xp.find("(f64)def.xpReward * (f64)tag->power") != std::string::npos, "опыт за тварь — с её силой");
    const std::string ws = readSource("app/src/main/cpp/src/game/world_session.cpp");
    check(ws.find("dangerOrigin.start = { playerSpawn.x, playerSpawn.z };") != std::string::npos &&
              ws.find("registry.setService<mobs::DangerOrigin>(&dangerOrigin);") != std::string::npos &&
              ws.find("registry.setService<mobs::DangerOrigin>(nullptr);") != std::string::npos,
          "начало пути — точка появления мира, служба сеанса");
}

// ------------------------------------------------------------
// Потеря цели (решение автора 5 ноября 2026): тварь, что не видит цель
// дольше 15 с, её бросает — прежде гналась вслепую, пока не отстанет на
// полторы дальности тревоги.
// ------------------------------------------------------------
void testLoseUnseenTarget() {
    group("тварь бросает цель, которой не видит дольше 15 секунд");
    world::blocks();
    items::items();
    mobs::mobRegistry();
    char m[320];
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    constexpr u64 SEED = 0xA2C4u;
    world::ChunkManager world(SEED, 2);
    bool ready = loadUntilReady(world, { 8.f, 70.f, 8.f }, 8, 8);
    check(ready, "мир построен");
    if (!ready) { jobs::gJobs.stop(); return; }
    const i32 F = world.generator().reliefHeight(8, 8) + 6;
    for (i32 z = -16; z <= 32; ++z)
        for (i32 x = -16; x <= 32; ++x) {
            world.setVoxel(x, F - 1, z, world::STONE);
            for (i32 y = F; y < F + 8; ++y) world.setVoxel(x, y, z, world::AIR);
        }
    // Каменная коробка 5 × 5 с целью внутри — глазами её не видно.
    const glm::ivec3 box{ 20, F, 8 };
    for (i32 dz = -2; dz <= 2; ++dz)
        for (i32 dx = -2; dx <= 2; ++dx)
            for (i32 dy = 0; dy <= 3; ++dy)
                if (std::abs(dx) == 2 || std::abs(dz) == 2 || dy == 3)
                    world.setVoxel(box.x + dx, box.y + dy, box.z + dz, world::STONE);
    ecs::Registry reg;
    const ecs::Entity t = reg.create();
    ecs::Transform tt; tt.position = { 4.5f, (f32)F, 8.5f }; reg.add(t, tt);
    reg.add(t, ecs::Velocity{});
    ecs::Health th; th.max = 1000.f; th.current = 1000.f; reg.add(t, th);
    reg.add(t, ecs::PlayerTag{});
    reg.add(t, combat::StatusEffects{});
    reg.add(t, combat::Combatant{});
    const ecs::Entity w = mobs::spawnMob(world, reg, mobs::MOB_WOLF, glm::vec3(-4.5f, (f32)F, 8.5f), 0);
    check(w.valid(), "волк поставлен");
    if (!w.valid()) { jobs::gJobs.stop(); return; }
    auto step = [&](i32 ticks) {
        for (i32 i = 0; i < ticks; ++i) {
            const sim::ParticipantView pv{ t, reg.get<ecs::Transform>(t)->position };
            mobs::updateMobs(world, nextTick(reg), sim::one(pv), 1.f / 30.f);
        }
    };
    auto chasing = [&] {
        const auto st = reg.get<ecs::AIAgent>(w)->state;
        return st == ecs::AIAgent::Chase || st == ecs::AIAgent::Attack;
    };
    step(30 * 2);
    const bool hunted = chasing();
    // Цель скрылась в коробке.
    reg.get<ecs::Transform>(t)->position = { (f32)box.x + 0.5f, (f32)F, (f32)box.z + 0.5f };
    step(30 * 10);
    const bool still = chasing();
    step(30 * 7);
    const bool dropped = !chasing();
    std::snprintf(m, sizeof(m), "волк гнался %d; цель в коробке 10 с — гонится %d; 17 с — бросил %d",
                  hunted, still, dropped);
    check(hunted && still && dropped, m);

    // Ударил и спрятался: память «кто ударил» не держит погоню вечно
    // (проверяющий PR #225) — после потери цели её снова замечают только
    // глазами.
    {
        ecs::Registry r2;
        const ecs::Entity t2 = r2.create();
        ecs::Transform t2t; t2t.position = { 4.5f, (f32)F, 8.5f }; r2.add(t2, t2t);
        r2.add(t2, ecs::Velocity{});
        ecs::Health h2; h2.max = 1000.f; h2.current = 1000.f; r2.add(t2, h2);
        r2.add(t2, ecs::PlayerTag{});
        r2.add(t2, combat::StatusEffects{});
        r2.add(t2, combat::Combatant{});
        const ecs::Entity w2 = mobs::spawnMob(world, r2, mobs::MOB_WOLF, glm::vec3(-4.5f, (f32)F, 8.5f), 0);
        bool ok = w2.valid();
        if (ok) {
            if (auto* se = r2.get<combat::StatusEffects>(w2)) { se->lastAttacker = (u32)t2; ++se->hitsBySource; }
            r2.get<ecs::Transform>(t2)->position = { (f32)box.x + 0.5f, (f32)F, (f32)box.z + 0.5f };
            // Погоня начинается на второй-третьей секунде; 15 с без
            // цели на глазах — и запас.
            for (i32 i = 0; i < 30 * 22; ++i) {
                const sim::ParticipantView pv{ t2, r2.get<ecs::Transform>(t2)->position };
                mobs::updateMobs(world, nextTick(r2), sim::one(pv), 1.f / 30.f);
            }
            const auto st = r2.get<ecs::AIAgent>(w2)->state;
            ok = st != ecs::AIAgent::Chase && st != ecs::AIAgent::Attack;
        }
        check(ok, "ударил и спрятался — через 15 с волк цель бросил, память удара её не возвращает");
        // Ожог без источника (лава, ловушка) даёт вспышку, но память
        // удара не оживляет (проверяющий PR #225).
        bool calm = ok;
        if (ok) {
            // Тем же путём, что ожог лавой (hazards): урон без источника.
            auto* se = r2.get<combat::StatusEffects>(w2);
            const u32 hits = se ? se->hitsBySource : 0;
            combat::DamageInstance burn;
            burn.amount = 0.5f;
            combat::applyDamage(r2, w2, burn);
            calm = se && se->hitsBySource == hits && se->flashTimer > 0.f;
            for (i32 i = 0; i < 30 * 3; ++i) {
                const sim::ParticipantView pv{ t2, r2.get<ecs::Transform>(t2)->position };
                mobs::updateMobs(world, nextTick(r2), sim::one(pv), 1.f / 30.f);
                if (auto* e2 = r2.get<combat::StatusEffects>(w2))
                    e2->flashTimer = std::max(0.f, e2->flashTimer - 1.f / 30.f);
                const auto st = r2.get<ecs::AIAgent>(w2)->state;
                calm &= st != ecs::AIAgent::Chase && st != ecs::AIAgent::Attack;
            }
        }
        check(calm, "ожог без источника (вспышка есть, удара нет) погоню за ударившим не возвращает");
    }

    // Память удара — 15 с (решение автора 5 ноября): ударил и спрятался,
    // а рядом с укрытием стоит другой — волк сперва ищет ударившего,
    // потом берётся за того, кто на виду.
    {
        ecs::Registry r8;
        auto body = [&](const glm::vec3& at) {
            const ecs::Entity b = r8.create();
            ecs::Transform bt; bt.position = at; r8.add(b, bt);
            r8.add(b, ecs::Velocity{});
            ecs::Health bh; bh.max = 1000.f; bh.current = 1000.f; r8.add(b, bh);
            r8.add(b, ecs::PlayerTag{});
            r8.add(b, combat::StatusEffects{});
            r8.add(b, combat::Combatant{});
            return b;
        };
        const ecs::Entity hid = body({ (f32)box.x + 0.5f, (f32)F, (f32)box.z + 0.5f });
        const ecs::Entity seen = body({ 14.5f, (f32)F, 8.5f });
        const ecs::Entity w8 = mobs::spawnMob(world, r8, mobs::MOB_WOLF, glm::vec3(-4.5f, (f32)F, 8.5f), 0);
        bool held = false, switched = false;
        if (w8.valid()) {
            if (auto* se = r8.get<combat::StatusEffects>(w8)) { se->lastAttacker = (u32)hid; ++se->hitsBySource; }
            for (i32 i = 0; i < 30 * 28; ++i) {
                const sim::ParticipantView pv[2] = {
                    { hid, r8.get<ecs::Transform>(hid)->position },
                    { seen, r8.get<ecs::Transform>(seen)->position },
                };
                mobs::updateMobs(world, nextTick(r8), sim::Participants(pv, 2), 1.f / 30.f);
                const auto* ai = r8.get<mobs::MobAI>(w8);
                const auto st = r8.get<ecs::AIAgent>(w8)->state;
                if (i == 30 * 10) held = ai->target == hid;
                if (i > 30 * 10 && ai->target == seen &&
                    (st == ecs::AIAgent::Chase || st == ecs::AIAgent::Attack))
                    switched = true;
            }
        }
        std::snprintf(m, sizeof(m), "ударил и спрятался, другой на виду: через 10 с волк ищет ударившего %d, "
                      "потом берётся за другого %d", held, switched);
        check(w8.valid() && held && switched, m);
    }

    // Цель на столбе: волк не стоит под ней — уходит восстановиться и,
    // пока она там, где была, не бросается снова (решение автора 5 ноября).
    {
        const glm::ivec2 col{ 12, 20 };
        for (i32 y = F; y < F + 5; ++y) world.setVoxel(col.x, y, col.y, world::STONE);
        ecs::Registry r3;
        const ecs::Entity t3 = r3.create();
        ecs::Transform t3t; t3t.position = { (f32)col.x + 0.5f, (f32)(F + 5), (f32)col.y + 0.5f }; r3.add(t3, t3t);
        r3.add(t3, ecs::Velocity{});
        ecs::Health h3; h3.max = 1000.f; h3.current = 1000.f; r3.add(t3, h3);
        r3.add(t3, ecs::PlayerTag{});
        r3.add(t3, combat::StatusEffects{});
        r3.add(t3, combat::Combatant{});
        const ecs::Entity w3 = mobs::spawnMob(world, r3, mobs::MOB_WOLF, glm::vec3(4.5f, (f32)F, 20.5f), 0);
        f32 start = 0.f, end = 0.f;
        bool rested = false;
        if (w3.valid()) {
            auto* wh = r3.get<ecs::Health>(w3);
            wh->current = wh->max * 0.5f;
            start = wh->current;
            for (i32 i = 0; i < 30 * 14; ++i) {
                // Стрелок со столба бьёт волка раз в полторы секунды.
                if (i % 45 == 0) {
                    r3.get<ecs::Health>(w3)->current -= 0.5f;
                    if (auto* se = r3.get<combat::StatusEffects>(w3)) {
                        se->lastAttacker = (u32)t3;
                        ++se->hitsBySource;
                    }
                }
                const sim::ParticipantView pv{ t3, r3.get<ecs::Transform>(t3)->position };
                mobs::updateMobs(world, nextTick(r3), sim::one(pv), 1.f / 30.f);
                rested |= r3.get<mobs::MobAI>(w3)->recovering;
            }
            end = r3.get<ecs::Health>(w3)->current;
        }
        std::snprintf(m, sizeof(m), "стрелок на столбе в 5 блоках: волк отходил %d, здоровье %.1f → %.1f",
                      rested, (double)start, (double)end);
        check(w3.valid() && rested && end > start, m);
    }

    // Целый волк под столбом (проверяющий PR #225): отход не кончается,
    // пока стрелок там, где был, — иначе полный волк снова бежал бы к
    // столбу и стоял под стрелами.
    {
        const glm::ivec2 col{ 12, 20 };
        for (i32 y = F; y < F + 5; ++y) world.setVoxel(col.x, y, col.y, world::STONE);
        ecs::Registry r4;
        const ecs::Entity t4 = r4.create();
        ecs::Transform t4t; t4t.position = { (f32)col.x + 0.5f, (f32)(F + 5), (f32)col.y + 0.5f }; r4.add(t4, t4t);
        r4.add(t4, ecs::Velocity{});
        ecs::Health h4; h4.max = 1000.f; h4.current = 1000.f; r4.add(t4, h4);
        r4.add(t4, ecs::PlayerTag{});
        r4.add(t4, combat::StatusEffects{});
        r4.add(t4, combat::Combatant{});
        const ecs::Entity w4 = mobs::spawnMob(world, r4, mobs::MOB_WOLF, glm::vec3(4.5f, (f32)F, 20.5f), 0);
        bool rested = false;
        u32 again = 0;
        if (w4.valid()) {
            auto last = r4.get<ecs::AIAgent>(w4)->state;
            for (i32 i = 0; i < 30 * 24; ++i) {
                if (i % 45 == 0) {
                    r4.get<ecs::Health>(w4)->current -= 0.5f;
                    if (auto* se = r4.get<combat::StatusEffects>(w4)) {
                        se->lastAttacker = (u32)t4;
                        ++se->hitsBySource;
                    }
                }
                const sim::ParticipantView pv{ t4, r4.get<ecs::Transform>(t4)->position };
                mobs::updateMobs(world, nextTick(r4), sim::one(pv), 1.f / 30.f);
                const auto st = r4.get<ecs::AIAgent>(w4)->state;
                if (rested && st == ecs::AIAgent::Chase && last != ecs::AIAgent::Chase) ++again;
                rested |= r4.get<mobs::MobAI>(w4)->recovering;
                last = st;
            }
        }
        std::snprintf(m, sizeof(m), "целый волк под стрелком на столбе: отходил %d, снова в погоню — %u раз",
                      rested, again);
        check(w4.valid() && rested && again == 0, m);
    }

    // Волк под столбом, а рядом второй участник (проверяющий PR #225):
    // недосягаемого стрелка память держит, кого бы волк ни выбрал
    // целью, — волк бьётся с тем, кто внизу, и под столб не возвращается.
    {
        const glm::ivec2 col{ 12, 20 };
        for (i32 y = F; y < F + 5; ++y) world.setVoxel(col.x, y, col.y, world::STONE);
        ecs::Registry r7;
        auto body = [&](const glm::vec3& at) {
            const ecs::Entity b = r7.create();
            ecs::Transform bt; bt.position = at; r7.add(b, bt);
            r7.add(b, ecs::Velocity{});
            ecs::Health bh; bh.max = 1000.f; bh.current = 1000.f; r7.add(b, bh);
            r7.add(b, ecs::PlayerTag{});
            r7.add(b, combat::StatusEffects{});
            r7.add(b, combat::Combatant{});
            return b;
        };
        const ecs::Entity top = body({ (f32)col.x + 0.5f, (f32)(F + 5), (f32)col.y + 0.5f });
        // Волк у столба: стрелок ему ближе нижнего — и добычей всё равно
        // не берётся.
        const ecs::Entity low = body({ 2.5f, (f32)F, 20.5f });
        const ecs::Entity w7 = mobs::spawnMob(world, r7, mobs::MOB_WOLF, glm::vec3(9.5f, (f32)F, 20.5f), 0);
        bool marked = false, fought = false;
        u32 underTop = 0;
        i32 markedAt = -1, foughtAt = -1;
        if (w7.valid()) {
            for (i32 i = 0; i < 30 * 24; ++i) {
                if (i % 45 == 0) {
                    r7.get<ecs::Health>(w7)->current -= 0.5f;
                    if (auto* se = r7.get<combat::StatusEffects>(w7)) {
                        se->lastAttacker = (u32)top;
                        ++se->hitsBySource;
                    }
                }
                const sim::ParticipantView pv[2] = {
                    { top, r7.get<ecs::Transform>(top)->position },
                    { low, r7.get<ecs::Transform>(low)->position },
                };
                mobs::updateMobs(world, nextTick(r7), sim::Participants(pv, 2), 1.f / 30.f);
                const auto* ai = r7.get<mobs::MobAI>(w7);
                const auto st = r7.get<ecs::AIAgent>(w7)->state;
                const bool busy = st == ecs::AIAgent::Chase || st == ecs::AIAgent::Attack;
                if (marked && busy && ai->target == top) ++underTop;
                if (marked && busy && ai->target == low && !fought) { fought = true; foughtAt = i; }
                if (!marked && ai->isUnreachable(top)) { marked = true; markedAt = i; }
            }
        }
        const f32 delay = fought ? (f32)(foughtAt - markedAt) / 30.f : -1.f;
        std::snprintf(m, sizeof(m), "волк под стрелком и второй внизу: стрелок недосягаем %d, "
                      "тактов в погоне за ним после — %u, за нижним через %.1f с", marked, underTop, (double)delay);
        check(w7.valid() && marked && underTop < 15 && fought && delay <= 2.5f, m);
    }

    // Двое на двух столбах (проверяющий PR #225): память о
    // недосягаемых — не одна, и стрелки не гоняют волка от столба к
    // столбу.
    {
        const glm::ivec2 colA{ 12, 20 }, colB{ 4, 13 };
        for (i32 y = F; y < F + 5; ++y) {
            world.setVoxel(colA.x, y, colA.y, world::STONE);
            world.setVoxel(colB.x, y, colB.y, world::STONE);
        }
        ecs::Registry r9;
        auto body = [&](const glm::vec3& at) {
            const ecs::Entity b = r9.create();
            ecs::Transform bt; bt.position = at; r9.add(b, bt);
            r9.add(b, ecs::Velocity{});
            ecs::Health bh; bh.max = 1000.f; bh.current = 1000.f; r9.add(b, bh);
            r9.add(b, ecs::PlayerTag{});
            r9.add(b, combat::StatusEffects{});
            r9.add(b, combat::Combatant{});
            return b;
        };
        const ecs::Entity pa = body({ (f32)colA.x + 0.5f, (f32)(F + 5), (f32)colA.y + 0.5f });
        const ecs::Entity pb = body({ (f32)colB.x + 0.5f, (f32)(F + 5), (f32)colB.y + 0.5f });
        const ecs::Entity w9 = mobs::spawnMob(world, r9, mobs::MOB_WOLF, glm::vec3(4.5f, (f32)F, 20.5f), 0);
        u32 late = 0;
        if (w9.valid()) {
            for (i32 i = 0; i < 30 * 34; ++i) {
                // По очереди: раз в полторы секунды то один, то другой.
                if (i % 45 == 0) {
                    r9.get<ecs::Health>(w9)->current -= 0.5f;
                    if (auto* se = r9.get<combat::StatusEffects>(w9)) {
                        se->lastAttacker = (u32)((i / 45) % 2 ? pb : pa);
                        ++se->hitsBySource;
                    }
                }
                const sim::ParticipantView pv[2] = {
                    { pa, r9.get<ecs::Transform>(pa)->position },
                    { pb, r9.get<ecs::Transform>(pb)->position },
                };
                mobs::updateMobs(world, nextTick(r9), sim::Participants(pv, 2), 1.f / 30.f);
                const auto st = r9.get<ecs::AIAgent>(w9)->state;
                if (i >= 30 * 20 && (st == ecs::AIAgent::Chase || st == ecs::AIAgent::Attack)) ++late;
            }
        }
        std::snprintf(m, sizeof(m), "двое на двух столбах: тактов в погоне после 20-й секунды — %u", late);
        check(w9.valid() && late < 15, m);
    }

    // Забыт, кто подошёл на удар или спустился (проверяющий PR #225):
    // память о недосягаемом не держит того, кто уже досягаем. Столб в
    // 2 блока волк берёт прыжком — такая цель недосягаемой и не
    // становится, поэтому память ставится руками.
    {
        auto answers = [&](const glm::vec3& wolfAt, const glm::vec3& foeAt, const glm::vec3& memAt) {
            ecs::Registry r;
            const ecs::Entity foe = r.create();
            ecs::Transform ft; ft.position = foeAt; r.add(foe, ft);
            r.add(foe, ecs::Velocity{});
            ecs::Health fh; fh.max = 1000.f; fh.current = 1000.f; r.add(foe, fh);
            r.add(foe, ecs::PlayerTag{});
            r.add(foe, combat::StatusEffects{});
            r.add(foe, combat::Combatant{});
            const ecs::Entity wolf = mobs::spawnMob(world, r, mobs::MOB_WOLF, wolfAt, 0);
            if (!wolf.valid()) return -1;
            r.get<mobs::MobAI>(wolf)->rememberUnreachable(foe, memAt);
            bool fought = false;
            for (i32 i = 0; i < 30 * 3; ++i) {
                if (i % 30 == 0)
                    if (auto* se = r.get<combat::StatusEffects>(wolf)) {
                        se->lastAttacker = (u32)foe;
                        ++se->hitsBySource;
                    }
                const sim::ParticipantView pv{ foe, r.get<ecs::Transform>(foe)->position };
                mobs::updateMobs(world, nextTick(r), sim::one(pv), 1.f / 30.f);
                const auto st = r.get<ecs::AIAgent>(wolf)->state;
                fought |= st == ecs::AIAgent::Chase || st == ecs::AIAgent::Attack;
            }
            return fought ? 1 : 0;
        };
        const glm::vec3 w{ 26.5f, (f32)F, 28.5f };
        const glm::vec3 distant = w + glm::vec3(5.f, 0.f, 0.f);
        const int held  = answers(w, distant, distant);
        // Подошёл сам: был в 2,7 блока, шагнул на 1,5.
        const int close = answers(w, w + glm::vec3(1.5f, 0.f, 0.f), w + glm::vec3(2.7f, 0.f, 0.f));
        // Сошёл на 2 блока вниз — больше прыжка.
        const int down  = answers(w, distant, distant + glm::vec3(-1.f, 2.f, 0.f));
        // Приземлился после прыжка на месте — не спуск.
        const int hop   = answers(w, distant, distant + glm::vec3(0.f, 1.2f, 0.f));
        // Подошёл к стене, за которой волк: у ног камень — не досягаем
        // (стрелок у окна бункера).
        world.setVoxel((i32)std::floor(w.x + 1.f), F, (i32)std::floor(w.z), world::STONE);
        const int walled = answers(w, w + glm::vec3(1.6f, 0.f, 0.f), w + glm::vec3(2.8f, 0.f, 0.f));
        world.setVoxel((i32)std::floor(w.x + 1.f), F, (i32)std::floor(w.z), world::AIR);
        std::snprintf(m, sizeof(m), "недосягаемый на месте — волк молчит %d; подошёл на удар — отвечает %d; "
                      "спустился — %d; прыжок — молчит %d; за камнем — молчит %d",
                      held == 0, close, down, hop == 0, walled == 0);
        check(held == 0 && close == 1 && down == 1 && hop == 0 && walled == 0, m);
    }

    // Проём уже тела (проверяющий PR #225): путь через дверь в блок
    // находится, а слизень шириной больше блока упирается в косяк — это
    // застревание, и под стрелами из дома он не стоит. Стрелок прошёлся
    // по дому — слизень снова у двери, но уже без долгого ожидания.
    {
        const f32 slimeR = mobs::mobRegistry().get(mobs::MOB_SLIME).bodyRadius;
        check(slimeR > 0.5f, "слизень шире блока — проверка двери в блок имеет смысл");
        const glm::ivec2 c{ 27, -10 };
        for (i32 dz = -4; dz <= 4; ++dz)
            for (i32 dx = -4; dx <= 4; ++dx) {
                if (std::abs(dx) != 4 && std::abs(dz) != 4) continue;
                for (i32 y = F; y < F + 3; ++y) world.setVoxel(c.x + dx, y, c.y + dz, world::STONE);
            }
        // Дверь в блок шириной и в два высотой — в стене со стороны +z.
        world.setVoxel(c.x, F, c.y + 4, world::AIR);
        world.setVoxel(c.x, F + 1, c.y + 4, world::AIR);
        ecs::Registry r11;
        const ecs::Entity tin = r11.create();
        ecs::Transform tit; tit.position = { (f32)c.x + 0.5f, (f32)F, (f32)c.y + 0.5f }; r11.add(tin, tit);
        r11.add(tin, ecs::Velocity{});
        ecs::Health tih; tih.max = 1000.f; tih.current = 1000.f; r11.add(tin, tih);
        r11.add(tin, ecs::PlayerTag{});
        r11.add(tin, combat::StatusEffects{});
        r11.add(tin, combat::Combatant{});
        const ecs::Entity sl = mobs::spawnMob(world, r11, mobs::MOB_SLIME,
                                              glm::vec3((f32)c.x + 0.5f, (f32)F, (f32)c.y + 8.5f), 0);
        bool rested = false, inside = false;
        i32 firstRest = -1, moved = -1, rechase = -1, secondRest = -1;
        if (sl.valid()) {
            // Застревание при пути — 12 с (у угла стены тварь и с путём
            // топчется), подход к двери и запас; потом второй круг.
            for (i32 i = 0; i < 30 * 40; ++i) {
                if (i % 45 == 0) {
                    r11.get<ecs::Health>(sl)->current -= 0.5f;
                    if (auto* se = r11.get<combat::StatusEffects>(sl)) {
                        se->lastAttacker = (u32)tin;
                        ++se->hitsBySource;
                    }
                }
                // Через 2 с после отхода — вглубь дома, в угол (4,2 блока:
                // память о недосягаемом его отпускает).
                if (firstRest >= 0 && moved < 0 && i >= firstRest + 60) {
                    r11.get<ecs::Transform>(tin)->position = { (f32)c.x - 2.5f, (f32)F, (f32)c.y - 2.5f };
                    moved = i;
                }
                const sim::ParticipantView pv{ tin, r11.get<ecs::Transform>(tin)->position };
                mobs::updateMobs(world, nextTick(r11), sim::one(pv), 1.f / 30.f);
                const bool rec = r11.get<mobs::MobAI>(sl)->recovering;
                const auto st = r11.get<ecs::AIAgent>(sl)->state;
                if (rec && firstRest < 0) firstRest = i;
                if (moved >= 0 && rechase < 0 && st == ecs::AIAgent::Chase) rechase = i;
                if (rechase >= 0 && secondRest < 0 && rec) secondRest = i;
                rested |= rec;
                inside |= r11.get<ecs::Transform>(sl)->position.z < (f32)(c.y + 4);
            }
        }
        const f32 again = secondRest >= 0 ? (f32)(secondRest - rechase) / 30.f : -1.f;
        std::snprintf(m, sizeof(m), "слизень у двери уже себя: внутрь %d, отходил %d; второй раз у двери — "
                      "отход через %.1f с", inside, rested, (double)again);
        check(sl.valid() && !inside && rested && again > 0.f && again < 8.f, m);
    }

    // Сменилась цель (проверяющий PR #225): волк застрял под стрелком на
    // столбе, и тут его бьёт второй, с земли. «Пути нет» к первому
    // второму не достаётся: сперва поиск пути к нему.
    {
        const glm::ivec2 col{ 12, 20 };
        for (i32 y = F; y < F + 5; ++y) world.setVoxel(col.x, y, col.y, world::STONE);
        ecs::Registry r12;
        auto body = [&](const glm::vec3& at) {
            const ecs::Entity b = r12.create();
            ecs::Transform bt; bt.position = at; r12.add(b, bt);
            r12.add(b, ecs::Velocity{});
            ecs::Health bh; bh.max = 1000.f; bh.current = 1000.f; r12.add(b, bh);
            r12.add(b, ecs::PlayerTag{});
            r12.add(b, combat::StatusEffects{});
            r12.add(b, combat::Combatant{});
            return b;
        };
        const ecs::Entity roof = body({ (f32)col.x + 0.5f, (f32)(F + 5), (f32)col.y + 0.5f });
        const ecs::Entity ground = body({ 4.5f, (f32)F, 25.5f });
        const ecs::Entity w12 = mobs::spawnMob(world, r12, mobs::MOB_WOLF, glm::vec3(6.5f, (f32)F, 20.5f), 0);
        bool late = false, groundFree = true, bit = false;
        if (w12.valid()) {
            if (auto* se = r12.get<combat::StatusEffects>(w12)) { se->lastAttacker = (u32)roof; ++se->hitsBySource; }
            i32 hitAt = -1;
            for (i32 i = 0; i < 30 * 16; ++i) {
                auto* ai = r12.get<mobs::MobAI>(w12);
                // Удар с земли — в самый последний миг счёта застревания
                // (предел без пути — UNREACH_STALL_S, 4 с).
                if (hitAt < 0 && ai->stallTime > 3.4f) {
                    if (auto* se = r12.get<combat::StatusEffects>(w12)) {
                        se->lastAttacker = (u32)ground;
                        ++se->hitsBySource;
                    }
                    hitAt = i;
                    late = true;
                }
                const sim::ParticipantView pv[2] = {
                    { roof, r12.get<ecs::Transform>(roof)->position },
                    { ground, r12.get<ecs::Transform>(ground)->position },
                };
                mobs::updateMobs(world, nextTick(r12), sim::Participants(pv, 2), 1.f / 30.f);
                if (hitAt >= 0) {
                    groundFree &= !ai->isUnreachable(ground);
                    bit |= r12.get<ecs::AIAgent>(w12)->state == ecs::AIAgent::Attack && ai->target == ground;
                }
            }
        }
        std::snprintf(m, sizeof(m), "удар с земли в конце застревания под столбом: был %d, второй в памяти "
                      "недосягаемых %d, волк его укусил %d", late, !groundFree, bit);
        check(w12.valid() && late && groundFree && bit, m);
    }

    // Сменилась цель, когда счёт застревания уже за пределом
    // (проверяющий PR #225): стрелок в гнезде не виден и давно не бил —
    // решать нечего, счёт растёт; бьёт второй, с земли, — до поиска пути
    // к нему застревание не решает, и в память недосягаемых он не идёт.
    {
        const glm::ivec2 nest{ 12, 28 };
        for (i32 y = F; y < F + 5; ++y) world.setVoxel(nest.x, y, nest.y, world::STONE);
        for (i32 dz = -1; dz <= 1; ++dz)
            for (i32 dx = -1; dx <= 1; ++dx) {
                world.setVoxel(nest.x + dx, F + 7, nest.y + dz, world::STONE);
                if (dx == 0 && dz == 0) continue;
                for (i32 y = F + 5; y < F + 7; ++y) world.setVoxel(nest.x + dx, y, nest.y + dz, world::STONE);
            }
        ecs::Registry r13;
        auto body = [&](const glm::vec3& at) {
            const ecs::Entity b = r13.create();
            ecs::Transform bt; bt.position = at; r13.add(b, bt);
            r13.add(b, ecs::Velocity{});
            ecs::Health bh; bh.max = 1000.f; bh.current = 1000.f; r13.add(b, bh);
            r13.add(b, ecs::PlayerTag{});
            r13.add(b, combat::StatusEffects{});
            r13.add(b, combat::Combatant{});
            return b;
        };
        const ecs::Entity hidden = body({ (f32)nest.x + 0.5f, (f32)(F + 5), (f32)nest.y + 0.5f });
        const ecs::Entity ground = body({ 4.5f, (f32)F, 31.5f });
        const ecs::Entity w13 = mobs::spawnMob(world, r13, mobs::MOB_WOLF, glm::vec3(7.5f, (f32)F, 28.5f), 0);
        bool late = false, groundFree = true, bit = false;
        if (w13.valid()) {
            if (auto* se = r13.get<combat::StatusEffects>(w13)) { se->lastAttacker = (u32)hidden; ++se->hitsBySource; }
            i32 hitAt = -1;
            for (i32 i = 0; i < 30 * 18; ++i) {
                auto* ai = r13.get<mobs::MobAI>(w13);
                if (hitAt < 0 && r13.get<ecs::AIAgent>(w13)->state == ecs::AIAgent::Chase &&
                    ai->stallTime > 4.5f && ai->sinceHit > 5.5f) {
                    if (auto* se = r13.get<combat::StatusEffects>(w13)) {
                        se->lastAttacker = (u32)ground;
                        ++se->hitsBySource;
                    }
                    hitAt = i;
                    late = true;
                }
                const sim::ParticipantView pv[2] = {
                    { hidden, r13.get<ecs::Transform>(hidden)->position },
                    { ground, r13.get<ecs::Transform>(ground)->position },
                };
                mobs::updateMobs(world, nextTick(r13), sim::Participants(pv, 2), 1.f / 30.f);
                if (hitAt >= 0) {
                    groundFree &= !ai->isUnreachable(ground);
                    bit |= r13.get<ecs::AIAgent>(w13)->state == ecs::AIAgent::Attack && ai->target == ground;
                }
            }
        }
        std::snprintf(m, sizeof(m), "удар с земли при счёте за пределом (стрелок в гнезде): был %d, второй "
                      "в памяти недосягаемых %d, укушен %d", late, !groundFree, bit);
        check(w13.valid() && late && groundFree && bit, m);
    }

    // Лучник под гнездом на столбе (проверяющий PR #225): стрелка за
    // бортиком не видит — стрелять не во что, и он отходит, а не
    // мечется между погоней и выстрелом.
    {
        const glm::ivec2 nest{ 12, 28 };
        for (i32 y = F; y < F + 5; ++y) world.setVoxel(nest.x, y, nest.y, world::STONE);
        for (i32 dz = -1; dz <= 1; ++dz)
            for (i32 dx = -1; dx <= 1; ++dx) {
                world.setVoxel(nest.x + dx, F + 7, nest.y + dz, world::STONE);
                if (dx == 0 && dz == 0) continue;
                for (i32 y = F + 5; y < F + 7; ++y) world.setVoxel(nest.x + dx, y, nest.y + dz, world::STONE);
            }
        ecs::Registry r5;
        const ecs::Entity t5 = r5.create();
        ecs::Transform t5t; t5t.position = { (f32)nest.x + 0.5f, (f32)(F + 5), (f32)nest.y + 0.5f }; r5.add(t5, t5t);
        r5.add(t5, ecs::Velocity{});
        ecs::Health h5; h5.max = 1000.f; h5.current = 1000.f; r5.add(t5, h5);
        r5.add(t5, ecs::PlayerTag{});
        r5.add(t5, combat::StatusEffects{});
        r5.add(t5, combat::Combatant{});
        const ecs::Entity s5 = mobs::spawnMob(world, r5, mobs::MOB_SKELETON, glm::vec3(4.5f, (f32)F, 28.5f), 0);
        bool rested = false;
        u32 shots = 0;
        if (s5.valid()) {
            for (i32 i = 0; i < 30 * 20; ++i) {
                if (i % 45 == 0) {
                    r5.get<ecs::Health>(s5)->current -= 0.5f;
                    if (auto* se = r5.get<combat::StatusEffects>(s5)) {
                        se->lastAttacker = (u32)t5;
                        ++se->hitsBySource;
                    }
                }
                const sim::ParticipantView pv{ t5, r5.get<ecs::Transform>(t5)->position };
                mobs::updateMobs(world, nextTick(r5), sim::one(pv), 1.f / 30.f);
                shots += r5.get<ecs::AIAgent>(s5)->state == ecs::AIAgent::Attack;
                rested |= r5.get<mobs::MobAI>(s5)->recovering;
            }
        }
        std::snprintf(m, sizeof(m), "лучник под гнездом стрелка: отходил %d, тактов в выстреле %u",
                      rested, shots);
        check(s5.valid() && rested && shots == 0, m);
    }

    // Лучник-сторож у привязи (проверяющий PR #225): стрелка за привязью,
    // что на виду, бьёт из боя — с натяжением тетивы; тот ушёл за стену
    // — сторож идёт домой восстановиться и не мечется между погоней и
    // домом.
    {
        const mobs::MobRegistry& mr = mobs::mobRegistry();
        const u8 GUARD = mr.archetypeByKey("guardian");
        const f32 leash = mr.archetype(GUARD).leash;
        for (i32 z = -6; z <= -1; ++z)
            for (i32 y = F; y < F + 4; ++y) world.setVoxel(10, y, z, world::STONE);
        ecs::Registry r6;
        const glm::vec3 at{ 0.5f, (f32)F, -8.5f };
        const glm::vec3 home = at - glm::vec3(4.f, 0.f, 0.f);
        const ecs::Entity t6 = r6.create();
        ecs::Transform t6t; t6t.position = at + glm::vec3(12.f, 0.f, 0.f); r6.add(t6, t6t);
        r6.add(t6, ecs::Velocity{});
        ecs::Health h6; h6.max = 1000.f; h6.current = 1000.f; r6.add(t6, h6);
        r6.add(t6, ecs::PlayerTag{});
        r6.add(t6, combat::StatusEffects{});
        r6.add(t6, combat::Combatant{});
        const ecs::Entity s6 = mobs::spawnMob(world, r6, mobs::MOB_SKELETON, at, 0);
        bool shot = false, restedEarly = false, rested = false;
        u32 chases = 0;
        f32 away = 0.f;
        if (s6.valid() && GUARD != 0) {
            r6.get<mobs::MobTag>(s6)->archetype = GUARD;
            r6.get<mobs::MobAI>(s6)->homePos = home;
            // Ранен — чтобы отходу было что восстанавливать.
            r6.get<ecs::Health>(s6)->current = r6.get<ecs::Health>(s6)->max * 0.5f;
            if (auto* se = r6.get<combat::StatusEffects>(s6)) {
                se->lastAttacker = (u32)t6;
                ++se->hitsBySource;
            }
            auto last = r6.get<ecs::AIAgent>(s6)->state;
            for (i32 i = 0; i < 30 * 9; ++i) {
                // Три секунды на виду, потом — за стеной, в дальности
                // выстрела, но за привязью.
                if (i == 90) r6.get<ecs::Transform>(t6)->position = at + glm::vec3(12.f, 0.f, 4.f);
                const sim::ParticipantView pv{ t6, r6.get<ecs::Transform>(t6)->position };
                mobs::updateMobs(world, nextTick(r6), sim::one(pv), 1.f / 30.f);
                const auto st = r6.get<ecs::AIAgent>(s6)->state;
                if (i < 90) {
                    shot |= countProjectiles(r6) > 0;
                    restedEarly |= r6.get<mobs::MobAI>(s6)->recovering;
                } else {
                    if (st == ecs::AIAgent::Chase && last != ecs::AIAgent::Chase) ++chases;
                    rested |= r6.get<mobs::MobAI>(s6)->recovering;
                }
                last = st;
            }
            away = glm::length(r6.get<ecs::Transform>(s6)->position - home);
        }
        std::snprintf(m, sizeof(m), "сторож-лучник: на виду выстрел %d, отход %d; за стеной "
                      "погонь %u, отход %d, от дома %.1f (привязь %.0f)",
                      shot, restedEarly, chases, rested, (double)away, (double)leash);
        check(s6.valid() && GUARD != 0 && shot && !restedEarly && chases <= 1 && rested &&
                  away <= leash, m);
    }

    // Гоблин и кабан под стрелком на столбе (находка проверяющего PR #225):
    // гоблин под взглядом кружил, не копя застревания, а кабан
    // разбегался без конца и бросок, считанный по горизонтали, бил
    // стрелка на столбе любой высоты. Теперь их манеры ищут путь к цели
    // в свой такт, и пути нет — копят тот же счёт: стрелок недосягаем,
    // тварь уходит восстановиться, а бросок мерит высоту до земли под
    // целью и до столба не достаёт.
    for (const u16 kind : { mobs::MOB_GOBLIN, mobs::MOB_BOAR }) {
        const glm::ivec2 col{ 12, 20 };
        for (i32 y = F; y < F + 5; ++y) world.setVoxel(col.x, y, col.y, world::STONE);
        ecs::Registry r9;
        const ecs::Entity top = r9.create();
        ecs::Transform tp; tp.position = { (f32)col.x + 0.5f, (f32)(F + 5), (f32)col.y + 0.5f }; r9.add(top, tp);
        r9.add(top, ecs::Velocity{});
        ecs::Health hp9; hp9.max = 1000.f; hp9.current = 1000.f; r9.add(top, hp9);
        r9.add(top, ecs::PlayerTag{});
        r9.add(top, combat::StatusEffects{});
        r9.add(top, combat::Combatant{});
        const ecs::Entity mob = mobs::spawnMob(world, r9, kind, glm::vec3(4.5f, (f32)F, 20.5f), 0);
        bool marked = false, rested = false;
        f32 hurt = 0.f;
        if (mob.valid()) {
            for (i32 i = 0; i < 30 * 14; ++i) {
                // Стрелок смотрит на тварь и бьёт её раз в полторы секунды.
                if (i % 45 == 0) {
                    if (auto* se = r9.get<combat::StatusEffects>(mob)) {
                        se->lastAttacker = (u32)top;
                        ++se->hitsBySource;
                    }
                }
                const glm::vec3 at = r9.get<ecs::Transform>(top)->position;
                glm::vec3 look = r9.get<ecs::Transform>(mob)->position - at;
                look.y = 0.f;
                if (glm::length(look) > 1e-3f) look = glm::normalize(look);
                const sim::ParticipantView pv{ top, at, look };
                mobs::updateMobs(world, nextTick(r9), sim::one(pv), 1.f / 30.f);
                // Статусы — как в такте сеанса: кабан, врезавшийся в
                // столб, оглушён, и оглушение проходит.
                combat::tickStatuses(r9, 1.f / 30.f);
                const auto* ai = r9.get<mobs::MobAI>(mob);
                marked |= ai->isUnreachable(top);
                rested |= ai->recovering;
            }
            hurt = 1000.f - r9.get<ecs::Health>(top)->current;
        }
        std::snprintf(m, sizeof(m), "%s под стрелком на столбе в 5 блоках: недосягаем %d, отходил %d, "
                      "урон стрелку %.1f", kind == mobs::MOB_GOBLIN ? "гоблин под взглядом" : "кабан",
                      marked, rested, (double)hurt);
        check(mob.valid() && marked && rested && hurt == 0.f, m);
    }

    // Та же цель на склоне, куда путь есть (проверяющий PR #229): две
    // ступени выше твари в семи блоках — кабан бросается, гоблин под
    // взглядом кружит, и цель недосягаемой не считается. Перепад на
    // дистанции броска — обычный склон, а не столб.
    {
        // Лестница вдоль x: ступень в блок на каждые три блока.
        auto stepH = [](i32 x) { return std::max(0, (x + 14) / 3); };
        for (i32 z = 22; z <= 30; ++z)
            for (i32 x = -14; x <= -2; ++x)
                for (i32 y = F; y < F + stepH(x); ++y) world.setVoxel(x, y, z, world::STONE);
        for (const u16 kind : { mobs::MOB_BOAR, mobs::MOB_GOBLIN }) {
            ecs::Registry r10;
            const ecs::Entity up = r10.create();
            ecs::Transform ut; ut.position = { -6.5f, (f32)(F + stepH(-7)), 26.5f }; r10.add(up, ut);
            r10.add(up, ecs::Velocity{});
            ecs::Health uh; uh.max = 1000.f; uh.current = 1000.f; r10.add(up, uh);
            r10.add(up, ecs::PlayerTag{});
            r10.add(up, combat::StatusEffects{});
            r10.add(up, combat::Combatant{});
            const ecs::Entity mob = mobs::spawnMob(world, r10, kind, glm::vec3(-13.5f, (f32)F, 26.5f), 0);
            bool marked = false, charged = false, circled = false;
            if (mob.valid()) {
                if (auto* se = r10.get<combat::StatusEffects>(mob)) {
                    se->lastAttacker = (u32)up;
                    ++se->hitsBySource;
                }
                for (i32 i = 0; i < 30 * 8; ++i) {
                    // Цель стоит на месте и смотрит на тварь.
                    r10.get<ecs::Transform>(up)->position = ut.position;
                    glm::vec3 look = r10.get<ecs::Transform>(mob)->position - ut.position;
                    look.y = 0.f;
                    if (glm::length(look) > 1e-3f) look = glm::normalize(look);
                    const sim::ParticipantView pv{ up, ut.position, look };
                    mobs::updateMobs(world, nextTick(r10), sim::one(pv), 1.f / 30.f);
                    combat::tickStatuses(r10, 1.f / 30.f);
                    const auto* ai = r10.get<mobs::MobAI>(mob);
                    marked |= ai->isUnreachable(up);
                    charged |= ai->rolePhase == mobs::RolePhase::ChargePrep ||
                               ai->rolePhase == mobs::RolePhase::Charge;
                    // Сторону кружения гоблину ставит только ветка
                    // кружения под взглядом.
                    circled |= kind == mobs::MOB_GOBLIN && ai->roleDir.x != 0.f;
                }
            }
            const bool boar = kind == mobs::MOB_BOAR;
            std::snprintf(m, sizeof(m), "%s, цель на склоне на %d блока выше в 7 блоках: %s %d, недосягаема %d",
                          boar ? "кабан" : "гоблин под взглядом", stepH(-7), boar ? "бросок" : "кружит",
                          boar ? charged : circled, marked);
            check(mob.valid() && (boar ? charged : circled) && !marked, m);
        }
    }

    // Цель в прыжке над ровным местом (проверяющий PR #229): путь ищется
    // к земле под ней, а не к клетке ног в воздухе, — досягаемая цель не
    // становится недосягаемой ни у гоблина под взглядом, ни у кабана.
    for (const u16 kind : { mobs::MOB_GOBLIN, mobs::MOB_BOAR }) {
        ecs::Registry r12;
        const glm::vec3 base{ -6.5f, (f32)F, 15.5f };
        const ecs::Entity hop = r12.create();
        ecs::Transform ht; ht.position = base; r12.add(hop, ht);
        r12.add(hop, ecs::Velocity{});
        ecs::Health hh; hh.max = 100000.f; hh.current = 100000.f; r12.add(hop, hh);
        r12.add(hop, ecs::PlayerTag{});
        r12.add(hop, combat::StatusEffects{});
        r12.add(hop, combat::Combatant{});
        const ecs::Entity mob = mobs::spawnMob(world, r12, kind, glm::vec3(-13.5f, (f32)F, 15.5f), 0);
        bool marked = false;
        if (mob.valid()) {
            if (auto* se = r12.get<combat::StatusEffects>(mob)) {
                se->lastAttacker = (u32)hop;
                ++se->hitsBySource;
            }
            for (i32 i = 0; i < 30 * 10; ++i) {
                // Вершина прыжка — выше блока над землёй: клетка ног в
                // воздухе, стоять в ней нельзя. Держится всё время —
                // худший случай прыжка за прыжком.
                const glm::vec3 at = base + glm::vec3(0.f, 1.3f, 0.f);
                r12.get<ecs::Transform>(hop)->position = at;
                glm::vec3 look = r12.get<ecs::Transform>(mob)->position - at;
                look.y = 0.f;
                if (glm::length(look) > 1e-3f) look = glm::normalize(look);
                const sim::ParticipantView pv{ hop, at, look };
                mobs::updateMobs(world, nextTick(r12), sim::one(pv), 1.f / 30.f);
                combat::tickStatuses(r12, 1.f / 30.f);
                marked |= r12.get<mobs::MobAI>(mob)->isUnreachable(hop);
            }
        }
        std::snprintf(m, sizeof(m), "%s, цель на вершине прыжка над ровным местом 10 с: недосягаема %d",
                      kind == mobs::MOB_GOBLIN ? "гоблин под взглядом" : "кабан", marked);
        check(mob.valid() && !marked, m);
    }
    jobs::gJobs.stop();
}
