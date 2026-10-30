/**
 * @file tests_session.cpp
 * @brief Сеанс мира без окна: настоящий конвейер такта игры в проверке.
 *
 * Аудит AA-готовности (RC-01, TEST-001): проверки звали системы
 * поодиночке и своим порядком, а такт игры жил в main.cpp рядом с
 * Vulkan — межсистемные дефекты не краснели ни разу. Теперь мир игры —
 * game::WorldSession, и проверка гоняет тот же `tick`, что игра.
 */
#include "tests_common.h"
#include "game/world_session.h"
#include "combat/components.h"
#include "combat/status_effects.h"
#include "factions/faction.h"
#include "npc/npc_def.h"
#include "player/player.h"
#include "player/player_command.h"
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

constexpr f32 TICK = 1.f / 60.f;

/// Сеанс мира на ровной арене (Arena, tests_common.h): пол на y = 40,
/// стоять на y = 41. Спавнеров нет — мир без тварей и жителей, чтобы
/// исход такта зависел от проверяемого, а не от случая.
struct SessionRig {
    Arena arena;
    game::WorldSession ws;
    bool ok = false;

    bool build() {
        world::blocks();
        items::items();
        if (!arena.build(0, 0)) return false;
        ws.worldSeed = 777;
        ws.world = std::move(arena.mgr);
        ok = true;
        return true;
    }

    /// Такты сеанса — тем же вызовом, что Engine::simTick.
    void run(std::vector<game::TickParticipant>& who, u32 ticks, game::TickReport& rep) {
        for (u32 i = 0; i < ticks; ++i) ws.tick(tick_++, TICK, who, rep);
    }

    u64 tick_ = 1;
};

} // namespace

void testWorldSessionTick() {
    group("сеанс мира: такт игры в проверке, без окна и Vulkan");
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    char m[192];

    SessionRig rig;
    check(rig.build(), "арена построена, мир собран без окна и рисования");
    if (!rig.ok) { jobs::gJobs.stop(); return; }
    game::WorldSession& ws = rig.ws;

    // ---- 1. Мир идёт тактами: часы, ключи случайности ----
    player::Player host;
    host.init(ws.registry, glm::vec3(0.5f, (f32)Arena::FLOOR + 1.05f, 0.5f));
    std::vector<game::TickParticipant> who(1);
    who[0].body = &host;
    game::TickReport rep;
    game::TickReport& rep_ = rep;
    const f64 t0 = ws.dayCycle.worldSeconds();
    rig.run(who, 60, rep);
    check(ws.dayCycle.worldSeconds() > t0, "сутки идут тактами сеанса");
    check(ws.registry.sim().tick == rig.tick_ - 1 && ws.registry.sim().seed == ws.worldSeed,
          "ключи случайности такта — зерно мира и номер такта");
    check(rep.participants.size() == 1 && rep.participants[0].who == host.entity(),
          "отчёт такта — по участнику");
    check(ws.participants_.size() == 1 && ws.participants_[0].entity == host.entity(),
          "системы мира видят участника из тел");

    // ---- 2. Тело живёт без команды (ARCH-001) ----
    //
    // Решение автора 30 октября 2026 «мир не стоит никогда»: у
    // участника открыт экран — команда пустая, а тело падает, тонет и
    // умирает в тот же такт. Два участника, один с явной командой
    // «стоять», другой с пустой — физика одна.
    {
        player::Player a, b;
        a.init(ws.registry, glm::vec3(4.5f, (f32)Arena::FLOOR + 12.f, 4.5f), 1);
        b.init(ws.registry, glm::vec3(-4.5f, (f32)Arena::FLOOR + 12.f, -4.5f), 2);
        std::vector<game::TickParticipant> two(2);
        two[0].body = &a;
        two[0].command.yaw = 0.3f;     // явная команда: смотреть, не двигаться
        two[1].body = &b;              // пустая: экран открыт
        rig.run(two, 120, rep);
        const f32 ya = a.controller.state().position.y;
        const f32 yb = b.controller.state().position.y;
        std::snprintf(m, sizeof(m), "без команды тело падает, как с командой: %.3f и %.3f "
                      "(пол — %d)", (double)ya, (double)yb, Arena::FLOOR + 1);
        check(std::fabs(ya - yb) < 1e-3f && yb < (f32)Arena::FLOOR + 2.f, m);
        check(rep.participants.size() == 2 && rep.participants[1].bodyUpdated,
              "тело без команды обновилось в такте");

        // Здоровье ноль под открытым экраном — смерть в тот же такт,
        // а не после закрытия экрана.
        if (auto* hp = ws.registry.get<ecs::Health>(b.entity())) {
            hp->current = 0.f;
            rig.run(two, 1, rep);
            check(b.dead && b.justDied, "без команды здоровье ноль — смерть в этом же такте");
        } else {
            check(false, "у участника есть здоровье");
        }
        // Второй участник жив и стоит: смерть одного не трогает другого.
        check(!a.dead, "смерть одного участника другого не трогает");
    }

    // ---- 3. Пустая команда — без действий ----
    {
        player::Player c;
        c.init(ws.registry, glm::vec3(0.5f, (f32)Arena::FLOOR + 1.05f, 8.5f), 3);
        std::vector<game::TickParticipant> one(1);
        one[0].body = &c;
        rig.run(one, 30, rep);
        const glm::vec3 p0 = c.controller.state().position;
        rig.run(one, 60, rep);
        const glm::vec3 p1 = c.controller.state().position;
        check(glm::length(glm::vec2(p1.x - p0.x, p1.z - p0.z)) < 1e-4f,
              "пустая команда не двигает участника");
        check(!rep.participants[0].mine.hit && !rep.participants[0].mine.broke,
              "пустая команда не бьёт блок");
    }

    // ---- 4. Смерть жителя — один раз (INTEG-004, S1) ----
    //
    // Житель, подожжённый игроком, горит дольше, чем живёт: прежде он
    // «умирал» каждый такт горения, и каждый такт снова падала
    // репутация его фракции — до −27 300 за одно убийство. Сценарий
    // идёт настоящим тактом сеанса (статусы, огонь, развитие), а не
    // вызовом одной функции.
    {
        const factions::FactionId fac = npc::npcRegistry().get(npc::NPC_TRADER).faction;
        const ecs::Entity villager = ws.registry.create();
        ws.registry.add(villager, ecs::Transform{ glm::vec3(2.5f, (f32)Arena::FLOOR + 1.f, 2.5f) });
        npc::NpcTag tag{};
        tag.id = npc::NPC_TRADER;
        ws.registry.add(villager, tag);
        ecs::Health hp{};
        hp.max = hp.current = 5.f;
        ws.registry.add(villager, hp);
        combat::StatusEffects se{};
        se.burnTime = 6.f;        // горит шесть секунд, а живёт меньше одной
        se.burnDps  = 8.f;
        se.lastAttacker = (u32)host.entity();
        ws.registry.add(villager, se);

        const factions::Reputation* rep = host.reputation();
        const i32 before = rep ? rep->get(fac) : 0;
        rig.run(who, 60 * 4, rep_);
        const i32 after = rep ? rep->get(fac) : 0;
        std::snprintf(m, sizeof(m), "житель сгорел: репутация фракции %d → %d (штраф — %d один раз)",
                      before, after, factions::REP_MURDER_PENALTY);
        check(rep && fac != factions::FactionId::None &&
                  after == before - factions::REP_MURDER_PENALTY, m);
        check(ws.registry.has<combat::Slain>(villager), "павший житель отмечен павшим");

        // По телу не проходит удар: ни урона, ни второй награды.
        combat::DamageInstance hit{};
        hit.amount = 50.f;
        hit.sourceEntity = (u32)host.entity();
        check(combat::applyDamage(ws.registry, villager, hit) == 0.f &&
                  rep->get(fac) == after,
              "удар по телу павшего ничего не даёт и ничего не стоит");
    }

    jobs::gJobs.stop();
}
