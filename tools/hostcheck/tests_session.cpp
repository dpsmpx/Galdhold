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

    jobs::gJobs.stop();
}
