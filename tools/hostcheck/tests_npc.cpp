// ============================================================
// tools/hostcheck/tests_npc.cpp — проверки Galdhold,
// жители и звери: походка, ИИ, рождение, поиск пути.
//
// Общее — tests_common.h, порядок запуска — tests_main.cpp.
// ============================================================
#include "tests_common.h"
#include "npc/dialogue.h"
#include "content/identity.h"
#include "entity/motion.h"
#include "world/ai/pathfinding.h"
#include "world/voxel_world.h"
#include <algorithm>
#include <queue>
#include <unordered_map>
#include <unordered_set>

// ------------------------------------------------------------
// Твари опасны с первых минут.
//
// Раньше волк кусал на четыре раз в полторы секунды, а здоровье
// игрока отрастало и посреди драки: стоящего столбом новичка первый
// же зверь убивал больше минуты, и бой не стоил ничего.
// ------------------------------------------------------------
void testMobsThreatenNewPlayer() {
    group("бой: твари опасны игроку первого уровня");

    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 80.f, 0.f));
    progression::tickProgression(reg, 0.01f);
    const auto& d = progression::derivedOf(reg, pl.entity());

    auto secondsToKill = [&](u16 id) {
        const mobs::MobDef& def = mobs::mobRegistry().get(id);
        // Такт удара: откат и замах; у лучника — пауза между выстрелами
        // и натяжение лука (роль, 3.2.7).
        const f32 beat = (def.style.role == mobs::CombatRole::Archer ? def.style.shotCooldown
                                                                     : mobs::MOB_ATTACK_COOLDOWN) +
                         def.windupTime;
        // Яд не складывается, а продлевается: за такт он успевает
        // отработать не дольше самого такта.
        const f32 hit  = def.attackDamage * (1.f - d.damageResistPhysical)
                       + def.poisonDps * std::min(def.poisonTime, beat);
        return d.maxHealth / (hit / beat);
    };

    char m[200];
    u32 hostile = 0;
    for (u16 id = mobs::MOB_NONE + 1; id < mobs::MOB_COUNT; ++id) {
        const mobs::MobDef& def = mobs::mobRegistry().get(id);
        if (!def.hostile || def.isBoss || def.attackDamage <= 0.f) continue;
        ++hostile;
        const f32 t = secondsToKill(id);
        std::snprintf(m, sizeof(m), "%s убивает стоящего новичка за %.0f с",
                      def.name, (double)t);
        check(t >= 8.f && t <= 40.f, m);
    }
    check(hostile >= 5, "враждебных тварей хватает");

    const f32 wolf = secondsToKill(mobs::MOB_WOLF);
    std::snprintf(m, sizeof(m), "стая из трёх волков — за %.0f с", (double)(wolf / 3.f));
    check(wolf / 3.f < 12.f, m);
    for (u16 id : { (u16)mobs::MOB_BOSS_WARDEN, (u16)mobs::MOB_BOSS_HOLLOW }) {
        const f32 t = secondsToKill(id);
        std::snprintf(m, sizeof(m), "босс %s — за %.0f с",
                      mobs::mobRegistry().get(id).name, (double)t);
        check(t < 12.f, m);
    }
}

// ------------------------------------------------------------
// Ориентация сущностей: ни одно направление не даёт бокового хода.
//
// Соглашение задаёт yaw = atan2(vel.x, vel.z): ноль в +Z, угол растёт
// к +X. Шейдер mob.vert ему следовал, а mob_renderer.cpp и
// npc_renderer.cpp применяли поворот ПРОТИВОПОЛОЖНОЙ ручности.
// Совпадение получалось только при движении вдоль Z; при любой
// составляющей по X положения частей зеркалились, а геометрия частей
// нет — тело собиралось наизнанку. Это и был «идёт боком».
//
// Проверок на направления не было вовсе, поэтому ошибка дожила до
// экрана.
// ------------------------------------------------------------
void testEntityFacingHasNoSidewaysMotion() {
    group("ориентация: боком никто не ходит");

    constexpr f32 PI = 3.14159265359f;

    // ---- 1. yaw смотрит туда, куда движется ----
    struct Dir { f32 x, z; const char* name; };
    const Dir dirs[] = {
        {  0.f,  1.f, "+Z север"    },
        {  1.f,  0.f, "+X восток"   },
        {  0.f, -1.f, "-Z юг"       },
        { -1.f,  0.f, "-X запад"    },
        {  1.f,  1.f, "северо-восток" },
        { -1.f,  1.f, "северо-запад"  },
        {  1.f, -1.f, "юго-восток"    },
        { -1.f, -1.f, "юго-запад"     },
    };

    int bad = 0;
    for (const auto& d : dirs) {
        const f32 len = std::sqrt(d.x * d.x + d.z * d.z);
        const glm::vec3 want{ d.x / len, 0.f, d.z / len };
        const f32 yaw = orient::yawFromDirection(d.x, d.z);
        const glm::vec3 fwd = orient::forward(yaw);

        // Направление взгляда должно совпасть с направлением движения.
        const f32 dot = fwd.x * want.x + fwd.z * want.z;
        if (dot < 0.999f) {
            ++bad;
            char m[160];
            std::snprintf(m, sizeof(m), "%s: взгляд не совпал с движением (dot %.3f)",
                          d.name, dot);
            check(false, m);
        }

        // Боковая составляющая взгляда относительно движения — ноль.
        // Именно она и означает «идёт боком».
        const glm::vec3 rt = orient::right(yaw);
        const f32 side = rt.x * want.x + rt.z * want.z;
        if (std::fabs(side) > 0.001f) {
            ++bad;
            char m[160];
            std::snprintf(m, sizeof(m), "%s: боковая составляющая %.3f", d.name, side);
            check(false, m);
        }
    }
    check(bad == 0, "во всех восьми направлениях модель смотрит вперёд");

    // ---- 2. Процессорный поворот совпадает с шейдерным ----
    //
    // Ровно та ошибка, которая была: две формулы разной ручности.
    // Сверяем orient::rotateY с формулой из mob.vert ЧИСЛЕННО.
    {
        int mism = 0;
        for (int i = 0; i < 16; ++i) {
            const f32 yaw = -PI + (f32)i * (2.f * PI / 16.f);
            const f32 c = std::cos(yaw), s = std::sin(yaw);
            for (const glm::vec3 v : { glm::vec3(1,0,0), glm::vec3(0,0,1),
                                       glm::vec3(0.3f,0.5f,-0.7f) }) {
                // Дословно из mob.vert.
                const glm::vec3 shader{ v.x * c + v.z * s, v.y, -v.x * s + v.z * c };
                const glm::vec3 cpu = orient::rotateY(v, yaw);
                if (std::fabs(shader.x - cpu.x) > 1e-5f ||
                    std::fabs(shader.y - cpu.y) > 1e-5f ||
                    std::fabs(shader.z - cpu.z) > 1e-5f) ++mism;
            }
        }
        check(mism == 0, "поворот на процессоре совпадает с шейдерным");
    }

    // Локальное +Z обязано уходить в направление взгляда: это и есть
    // определение «модель смотрит вперёд».
    {
        int bad2 = 0;
        for (int i = 0; i < 16; ++i) {
            const f32 yaw = -PI + (f32)i * (2.f * PI / 16.f);
            const glm::vec3 nose = orient::rotateY(glm::vec3(0, 0, 1), yaw);
            const glm::vec3 fwd  = orient::forward(yaw);
            if (std::fabs(nose.x - fwd.x) > 1e-5f ||
                std::fabs(nose.z - fwd.z) > 1e-5f) ++bad2;
        }
        check(bad2 == 0, "локальное +Z уходит ровно в направление взгляда");
    }

    // ---- 3. Шейдер не разошёлся с соглашением ----
    //
    // Поворот в шейдере теперь кватернионный: одним углом повёрнутую
    // в суставе конечность выразить нельзя. Значит и сверять надо
    // кватернион — но ровно так же, как раньше сверяли матрицу:
    // дословной транскрипцией шейдерной формулы и численным
    // сравнением. Раньше здесь искалась строка `local.x * c + ...`,
    // и после перехода на кватернион такая проверка ловила бы не
    // расхождение соглашений, а лишь то, что текст шейдера изменился.
    {
        // Дословно из voxmodel.vert:
        //   return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v);
        auto shaderQrot = [](const glm::vec4& q, const glm::vec3& v) {
            const glm::vec3 x{ q.x, q.y, q.z };
            return v + 2.f * glm::cross(x, glm::cross(x, v) + q.w * v);
        };

        int mism = 0, mismYaw = 0;
        for (int i = 0; i < 16; ++i) {
            const f32 yaw = -PI + (f32)i * (2.f * PI / 16.f);
            const glm::vec4 q = orient::yawQuat(yaw);
            for (const glm::vec3 v : { glm::vec3(1,0,0), glm::vec3(0,0,1),
                                       glm::vec3(0.3f,0.5f,-0.7f) }) {
                const glm::vec3 sh  = shaderQrot(q, v);
                const glm::vec3 cpu = orient::qrot(q, v);
                if (glm::length(sh - cpu) > 1e-5f) ++mism;
                // И главное: кватернион вокруг +Y обязан давать ровно
                // тот же поворот, что единственная законная матрица.
                if (glm::length(sh - orient::rotateY(v, yaw)) > 1e-5f) ++mismYaw;
            }
        }
        check(mism == 0, "orient::qrot повторяет формулу шейдера");
        check(mismYaw == 0, "кватернион вокруг +Y совпадает с rotateY");

        // Текст шейдера всё же читаем — но на форму поворота, а не на
        // конкретные символы: подмена qrot матрицей другой ручности
        // численную проверку выше обошла бы стороной.
        for (const char* n : { "app/src/main/cpp/shaders/projectile.vert",
                               "app/src/main/cpp/shaders/voxmodel.vert" }) {
            const std::string vs = readSource(n);
            if (vs.empty()) continue;
            const bool ok =
                vs.find("qrot(vec4 q, vec3 v)") != std::string::npos &&
                vs.find("v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v)")
                    != std::string::npos &&
                vs.find("in vec4 iRot") != std::string::npos;
            check(ok, "шейдер поворачивает тем же кватернионом");
        }
    }

    // ---- 3б. Кватернион по направлению ----
    //
    // Нужен там, где движение не горизонтально: стрела с гравитацией
    // падает, и одного yaw ей мало.
    {
        int bad3 = 0;
        const glm::vec3 dirs[] = {
            { 0, 0, 1 }, { 1, 0, 0 }, { 0, 0, -1 }, { -1, 0, 0 },
            { 0, 1, 0 }, { 0, -1, 0 }, { 0.3f, -0.8f, 0.5f },
            { -2.f, 1.f, -3.f },
        };
        for (const glm::vec3& d : dirs) {
            const glm::vec3 nose =
                orient::qrot(orient::dirQuat(d), glm::vec3(0, 0, 1));
            if (glm::length(nose - glm::normalize(d)) > 1e-4f) ++bad3;
        }
        check(bad3 == 0, "dirQuat уводит модельное +Z ровно в направление");

        // Кватернион обязан быть единичным: ненормированный растянет
        // коробку вместе с поворотом.
        int notUnit = 0;
        for (const glm::vec3& d : dirs)
            if (std::fabs(glm::length(orient::dirQuat(d)) - 1.f) > 1e-4f)
                ++notUnit;
        check(notUnit == 0, "и остаётся единичным");

        const glm::vec4 z = orient::dirQuat(glm::vec3(0.f));
        check(std::fabs(z.w - 1.f) < 1e-6f,
              "нулевое направление не поворачивает ни на что");

        // Горизонтальное направление обязано совпасть с yaw: иначе у
        // стрелы и у существа «вперёд» разные.
        int mismYaw2 = 0;
        for (int i = 0; i < 16; ++i) {
            const f32 yaw = -PI + (f32)i * (2.f * PI / 16.f);
            const glm::vec3 f = orient::forward(yaw);
            const glm::vec3 a = orient::qrot(orient::dirQuat(f), glm::vec3(0,0,1));
            const glm::vec3 b = orient::qrot(orient::yawQuat(yaw), glm::vec3(0,0,1));
            if (glm::length(a - b) > 1e-4f) ++mismYaw2;
        }
        check(mismYaw2 == 0, "по горизонтали dirQuat и yawQuat согласны");
    }

    // ---- 4. Рендеры не считают поворот сами ----
    //
    // Именно самодельный расчёт в рендере и разошёлся с шейдером.
    // Поэтому требование не «вызывай rotateY», а строже: своей
    // тригонометрии в рендере быть не должно вовсе, поворот приходит
    // из общего места — orient:: или entity::resolve.
    for (const char* f : { "app/src/main/cpp/src/render/mob_renderer.cpp",
                           "app/src/main/cpp/src/render/npc_renderer.cpp" }) {
        const std::string src = readSource(f);
        if (src.empty()) continue;
        check(src.find("off.x * c - off.z * s") == std::string::npos,
              "в рендере не осталось поворота противоположной ручности");
        check(src.find("std::cos(") == std::string::npos &&
              src.find("std::sin(") == std::string::npos,
              "рендер не считает синусов и косинусов сам");
        check(src.find("orient::") != std::string::npos ||
              src.find("entity::resolve(") != std::string::npos,
              "рендер поворачивает общей функцией");
        check(src.find("ecs::Facing") != std::string::npos,
              "и берёт угол из состояния сущности, а не считает его");
    }
}

// ------------------------------------------------------------
// Оснастка: иерархия, опора, вращение вместо сдвига.
//
// Прежняя «оснастка» была плоским списком коробок со смещением от
// начала сущности: ни родителя, ни своей системы координат. Собрать
// «торс → бедро → голень» было не на чем, и анимация СДВИГАЛА
// коробку вперёд-назад вместо поворота в суставе — нога ехала
// параллельно себе, отсюда «плывущая» походка.
//
// Причина лежала глубже: формат инстанса нёс один угол на коробку и
// повёрнутую конечность выразить не мог.
// ------------------------------------------------------------
void testRigHierarchyIsSound() {
    group("оснастка: иерархия и опора");

    int problems = 0;
    for (u16 id = 1; id < mobs::MOB_COUNT; ++id) {
        const entity::Rig& rig = mobs::rigFor(id);
        const mobs::MobDef& d = mobs::mobRegistry().get(id);
        const char* name = d.name;
        if (rig.count == 0) continue;

        // ---- 1. Родитель стоит РАНЬШЕ ребёнка ----
        //
        // Иначе сборка в один проход прочитает недосчитанного
        // родителя, и часть уедет неизвестно куда.
        for (u8 i = 0; i < rig.count; ++i) {
            const i8 par = rig.parts[i].parent;
            if (par < 0) continue;
            if (par < (i8)i) continue;
            ++problems;
            char m[160];
            std::snprintf(m, sizeof(m), "%s: часть %u ссылается на родителя %d впереди себя",
                          name ? name : "?", i, (int)par);
            check(false, m);
        }

        // ---- 2. Корень один и он невидим ----
        int roots = 0;
        for (u8 i = 0; i < rig.count; ++i)
            if (rig.parts[i].parent < 0) ++roots;
        if (roots != 1) {
            ++problems;
            char m[160];
            std::snprintf(m, sizeof(m), "%s: корней %d, а должен быть один", 
                          name ? name : "?", roots);
            check(false, m);
        }

        // ---- 3. У каждой ноги есть голень ----
        //
        // Нога одной коробкой гнуться не может: колено нужно, чтобы
        // ступня описывала дугу, а не ехала прямой.
        const entity::PartRole ups[] = {
            entity::PartRole::UpperLegFL, entity::PartRole::UpperLegFR,
            entity::PartRole::UpperLegBL, entity::PartRole::UpperLegBR };
        const entity::PartRole los[] = {
            entity::PartRole::LowerLegFL, entity::PartRole::LowerLegFR,
            entity::PartRole::LowerLegBL, entity::PartRole::LowerLegBR };
        for (int k = 0; k < 4; ++k) {
            bool hasUp = false, hasLo = false;
            for (u8 i = 0; i < rig.count; ++i) {
                if (rig.parts[i].role == ups[k]) hasUp = true;
                if (rig.parts[i].role == los[k]) hasLo = true;
            }
            if (hasUp == hasLo) continue;
            ++problems;
            char m[160];
            std::snprintf(m, sizeof(m), "%s: у ноги %d есть бедро без голени или наоборот",
                          name ? name : "?", k);
            check(false, m);
        }

        // ---- 3б. Модель того же размера, что и коллайдер ----
        //
        // Иначе визуал и физика расходятся: по существу промахиваются
        // там, где оно выглядит задетым, и наоборот. Раньше расходились
        // сильно — у Каменного стража модель была 4.35 при коллайдере
        // 3.40, почти на метр выше того, во что попадают.
        //
        // Сверяем по МАКУШКЕ, то есть с ушами и рогами: силуэт — это
        // то, что видно, а не то, что осталось после вычитания примет.
        {
            const f32 top = entity::highestPoint(rig, rig.rest, 0.f);
            if (std::fabs(top - d.bodyHeight) > 0.02f * d.bodyHeight + 0.01f) {
                ++problems;
                char m[176];
                std::snprintf(m, sizeof(m),
                              "%s: модель ростом %.2f при коллайдере %.2f",
                              name ? name : "?", top, d.bodyHeight);
                check(false, m);
            }
        }

        // ---- 4. Опора: существо стоит на земле ----
        //
        // Ни парящих, ни утопленных. Начало сущности — точка опоры,
        // значит низ модели в покое должен быть у нуля.
        const f32 lo = entity::lowestPoint(rig, rig.rest, 0.f);
        if (std::fabs(lo) > 0.35f) {
            ++problems;
            char m[176];
            std::snprintf(m, sizeof(m), "%s: низ модели на %.2f от точки опоры",
                          name ? name : "?", lo);
            check(false, m);
        }
    }
    check(problems == 0, "оснастка всех видов состоятельна");
}

// ------------------------------------------------------------
// Деревня отвечает на удар (аудит AA-готовности, NPC-008; решение
// автора 31 октября 2026).
//
// Удар по жителю на глазах у стражи прежде оставался без ответа до
// седьмого убийства: раненый стоял, стража ходила у постов. Теперь
// раненый бежит от ударившего, стража, видевшая удар, вступается, у
// поселения — отметка «напал» на сутки и малый штраф раз на жителя;
// с отметкой жители не говорят, а у старосты вину заглаживают золотом.
// ------------------------------------------------------------
void testVillageAnswersAssault() {
    group("деревня: ответ на удар — бегство, стража, отметка и откуп");

    world::blocks();
    items::items();
    npc::npcRegistry();
    world::DayCycle day;
    jobs::gJobs.start(2);

    constexpr u64 SEED = 0xA55A17u;
    world::ChunkManager world(SEED, 2);
    bool ready = false;
    for (int i = 0; i < 900 * SLOW_BUILD && !ready; ++i) {
        world.update({ 8.f, 70.f, 8.f });
        ready = world.isReadyAt(8, 8) && world.pendingJobs() == 0;
        if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    check(ready, "мир построен");
    if (!ready) { jobs::gJobs.stop(); return; }
    const i32 F = world.generator().surfaceHeight(8, 8) + 6;
    for (i32 z = -30; z <= 30; ++z)
        for (i32 x = -30; x <= 30; ++x) {
            world.setVoxel(x, F - 1, z, world::STONE);
            for (i32 y = F; y < F + 6; ++y) world.setVoxel(x, y, z, world::AIR);
        }

    ecs::Registry reg;
    settlement::Settlements all;
    reg.setService<settlement::Settlements>(&all);
    settlement::Settlement* v = all.at(world.generator(), 0, 0, SEED);
    check(v != nullptr && v->residents.size() >= 3, "стартовая деревня с жителями");
    if (!v || v->residents.size() < 3) {
        reg.setService<settlement::Settlements>(nullptr);
        jobs::gJobs.stop();
        return;
    }
    auto villager = [&](u16 id, glm::vec3 at, usize k) {
        const ecs::Entity e = npc::spawnNpc(world, reg, id, at, v->residents[k].key);
        if (auto* t = reg.get<npc::NpcTag>(e)) t->home = v->id;
        return e;
    };
    const ecs::Entity trader = villager(npc::NPC_TRADER, { 8.5f, (f32)F, 8.5f }, 0);
    const ecs::Entity guard  = villager(npc::NPC_GUARD, { 14.5f, (f32)F, 8.5f }, 1);
    const ecs::Entity elder  = villager(npc::NPC_QUEST_GIVER, { 8.5f, (f32)F, 14.5f }, 2);
    check(trader.valid() && guard.valid() && elder.valid(), "торговец, стражник и староста на месте");

    player::Player pl;
    pl.init(reg, glm::vec3(6.5f, (f32)F, 8.5f));
    const sim::ParticipantView pv{ pl.entity(), glm::vec3(6.5f, (f32)F, 8.5f) };
    const factions::FactionId fac = npc::npcRegistry().get(npc::NPC_TRADER).faction;
    auto* rep = reg.get<factions::Reputation>(pl.entity());
    const i32 before = rep ? rep->get(fac) : 0;
    const u64 who = reg.stableId(pl.entity());
    const f32 dt = 1.f / 60.f;

    // Удар по торговцу.
    combat::DamageInstance hit{};
    hit.amount = 4.f;
    hit.sourceEntity = (u32)pl.entity();
    combat::applyDamage(reg, trader, hit);
    for (int i = 0; i < 5; ++i) npc::updateNpcs(world, reg, sim::one(pv), day, dt);

    const auto* tai = reg.get<npc::NpcAI>(trader);
    const auto* gai = reg.get<npc::NpcAI>(guard);
    check(tai && tai->state == npc::NpcAI::Flee && tai->fleeFrom == (u32)pl.entity(),
          "раненый торговец бежит от ударившего");
    check(gai && gai->state == npc::NpcAI::Combat && gai->guardTarget == (u32)pl.entity(),
          "стражник, видевший удар, вступается");
    check(all.assaultedBy(v->id, who), "у деревни — отметка «напал»");
    check(rep && rep->get(fac) == before - factions::REP_ASSAULT_PENALTY,
          "малый штраф у фракции торговца");

    // Второй удар по тому же жителю в те же сутки штрафа не множит.
    if (auto* h = reg.get<ecs::Health>(trader)) h->invulnTime = 0.f;
    combat::applyDamage(reg, trader, hit);
    npc::updateNpcs(world, reg, sim::one(pv), day, dt);
    check(rep && rep->get(fac) == before - factions::REP_ASSAULT_PENALTY,
          "второй удар по нему же в те же сутки — без нового штрафа");

    // Удар по другому жителю — свой штраф у его фракции, а запись в
    // журнале деревни — одна на участника и сутки: удары не вытесняют
    // из его 64 мест беды и ответы на них (проверяющий, 31 октября 2026).
    {
        const factions::FactionId gfac = npc::npcRegistry().get(npc::NPC_GUARD).faction;
        const i32 gBefore = rep ? rep->get(gfac) : 0;
        if (auto* h = reg.get<ecs::Health>(guard)) h->invulnTime = 0.f;
        combat::applyDamage(reg, guard, hit);
        npc::updateNpcs(world, reg, sim::one(pv), day, dt);
        u32 records = 0;
        for (const settlement::Event& e : v->journal)
            records += (e.type == settlement::EventType::Assaulted && e.source == who) ? 1u : 0u;
        check(records == 1, "два жителя ударены в одни сутки — в журнале деревни одна запись");
        check(gfac == factions::FactionId::None ||
                  (rep && rep->get(gfac) == gBefore - factions::REP_ASSAULT_PENALTY),
              "а штраф — за каждого ударенного жителя");
    }

    // С отметкой торговец не говорит, староста — говорит и предлагает
    // загладить вину первым вариантом.
    const char* traderRoot = npc::npcRegistry().get(npc::NPC_TRADER).dialogueRoot;
    const char* elderRoot  = npc::npcRegistry().get(npc::NPC_QUEST_GIVER).dialogueRoot;
    check(!npc::startDialogue(reg, world, (u32)pl.entity(), (u32)trader, traderRoot),
          "с отметкой торговец разговаривать не станет");
    // Пока стража в тревоге — не до слов (dialogue.cpp, guardsAfter):
    // загладить вину предлагают после неё.
    {
        const bool early = npc::startDialogue(reg, world, (u32)pl.entity(), (u32)elder, elderRoot);
        auto* d0 = reg.get<npc::ActiveDialogue>(pl.entity());
        const npc::DialogueNode* r0 = early && d0 ? d0->findNode(d0->currentNodeId) : nullptr;
        check(!(r0 && !r0->choices.empty() && r0->choices.front().action == npc::DialogueAction::Atone),
              "пока стража гонится, загладить вину не предлагают");
        if (early) npc::endDialogue(reg, (u32)pl.entity());
    }
    // Участник ушёл за околицу — тревога проходит, стража остывает; он
    // возвращается к старосте.
    if (auto* ptf = reg.get<ecs::Transform>(pl.entity())) {
        const glm::vec3 here = ptf->position;
        sim::ParticipantView away = pv;
        away.position += glm::vec3(300.f, 0.f, 0.f);
        ptf->position += glm::vec3(300.f, 0.f, 0.f);
        for (f32 t = 0.f; t < npc::ASSAULT_ALERT_S + 1.f; t += 0.1f)
            npc::updateNpcs(world, reg, sim::one(away), day, 0.1f);
        ptf->position = here;
    }
    check(all.assaultedBy(v->id, who), "тревога прошла, а отметка «напал» — до конца суток");
    const bool talks = npc::startDialogue(reg, world, (u32)pl.entity(), (u32)elder, elderRoot);
    auto* dlg = reg.get<npc::ActiveDialogue>(pl.entity());
    const npc::DialogueNode* root = talks && dlg ? dlg->findNode(dlg->currentNodeId) : nullptr;
    const bool offered = root && !root->choices.empty() &&
                         root->choices.front().action == npc::DialogueAction::Atone;
    check(talks && offered, "староста говорит и первым предлагает загладить вину");

    auto* wal = pl.wallet();
    if (offered && wal) {
        const u32 treasury = v->stockOf(items::ITEM_GOLD_COIN);
        const u64 had = wal->gold;
        wal->receive(npc::ATONE_COST + 10);
        const npc::DialogueChoice amends = root->choices.front();
        npc::applyChoice(reg, world, *dlg, amends);
        check(!all.assaultedBy(v->id, who), "откуп снял отметку");
        check(wal->gold == had + 10 && v->stockOf(items::ITEM_GOLD_COIN) == treasury + npc::ATONE_COST,
              "плата — из кошелька в казну деревни");
        npc::endDialogue(reg, (u32)pl.entity());
        check(npc::startDialogue(reg, world, (u32)pl.entity(), (u32)trader, traderRoot),
              "и торговец снова разговаривает");
        npc::endDialogue(reg, (u32)pl.entity());
    }

    reg.setService<settlement::Settlements>(nullptr);
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Разбор постройки деревни — как удар по жителю (NPC-008; решение автора
// 1 ноября 2026).
//
// Дом знахаря можно было разобрать у него на глазах без последствий
// вовсе. Теперь видевшие безоружные бегут, стража нападает, у деревни —
// отметка «напал», штраф — раз на постройку, участника и сутки. Земля
// улицы — не постройка; кого рядом нет, тот не видел.
// ------------------------------------------------------------
void testVillageAnswersVandalism() {
    group("деревня: разбор постройки на глазах — ответ, как на удар");

    world::blocks();
    items::items();
    npc::npcRegistry();
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);

    constexpr u64 SEED = 0xA55A17u;
    world::ChunkManager world(SEED, 2);
    ecs::Registry reg;
    settlement::Settlements all;
    reg.setService<settlement::Settlements>(&all);
    settlement::Settlement* v = all.at(world.generator(), 0, 0, SEED);
    world::VillagePlot plots[world::VILLAGE_PLOTS_MAX];
    const u32 n = v ? world::villagePlots(v->site, world.generator(), SEED, plots) : 0;
    u32 houseIdx = n;
    for (u32 i = 0; i < n && houseIdx == n; ++i)
        if (plots[i].built) houseIdx = i;
    check(v != nullptr && v->residents.size() >= 3 && houseIdx < n,
          "стартовая деревня с жителями и построенным домом");
    if (!v || v->residents.size() < 3 || houseIdx >= n) {
        reg.setService<settlement::Settlements>(nullptr);
        jobs::gJobs.stop();
        return;
    }
    const world::VillagePlot& house = plots[houseIdx];

    // Угол стены дома — над полом (world::houseFloorY), как его ставит
    // генератор; мир вокруг построен по-настоящему.
    const world::FeatureContext fctx{ &world.generator(), SEED };
    const i32 floorY = world::houseFloorY(fctx, house.x, house.z, house.w, house.d);
    const glm::ivec3 wall{ house.x, floorY + 1, house.z };
    // Ждём по ходу работ, а не окном по часам: под санитайзерами окно
    // кончалось раньше подгрузки (tests_common.h, loadUntilReady).
    const bool ready = loadUntilReady(world, glm::vec3(wall), wall.x, wall.z);
    check(ready, "мир вокруг дома построен");
    if (!ready) { reg.setService<settlement::Settlements>(nullptr); jobs::gJobs.stop(); return; }
    const u16 wallBlock = world.getVoxel(wall.x, wall.y, wall.z);
    check(world::blocks().isSolid(wallBlock), "в углу над полом — стена дома, а не воздух");

    // Своё поставленное и блок мира различает правка в клетке после
    // разбора (WorldSession::stepBody) — поведением хранилища правок.
    save::WorldDeltaStore deltas;
    deltas.attach(world);
    u16 now = 0;
    const glm::ivec3 above{ house.streetX, house.streetY + 20, house.streetZ };
    world.setVoxel(above.x, above.y, above.z, world::PLANK);
    world.setVoxel(above.x, above.y, above.z, world::AIR);
    check(!deltas.blockModAt(above.x, above.y, above.z, now), "свой поставленный и разобранный — правки нет");
    world.setVoxel(wall.x, wall.y, wall.z, world::AIR);   // разбор, как в игре: до ответа
    check(deltas.blockModAt(wall.x, wall.y, wall.z, now), "разобранная стена дома — правка осталась");

    const glm::ivec3 street{ house.streetX, house.streetY, house.streetZ };
    const glm::vec3 w = glm::vec3(wall) + glm::vec3(0.5f, -1.f, 0.5f);   // ноги — на полу
    auto villager = [&](u16 id, glm::vec3 at, usize k) {
        const ecs::Entity e = npc::spawnNpc(world, reg, id, at, v->residents[k].key);
        if (auto* t = reg.get<npc::NpcTag>(e)) t->home = v->id;
        return e;
    };
    // Вплотную — видно и сквозь стену; третий — далеко, не видел.
    const ecs::Entity guard = villager(npc::NPC_GUARD, w + glm::vec3(2.f, 0.f, 0.f), 0);
    const ecs::Entity farmer = villager(npc::NPC_VILLAGER, w + glm::vec3(0.f, 0.f, 2.f), 1);
    const ecs::Entity elder = villager(npc::NPC_QUEST_GIVER, w + glm::vec3(40.f, 0.f, 0.f), 2);
    check(guard.valid() && farmer.valid() && elder.valid(), "стражник, селянин и староста на месте");

    player::Player pl;
    pl.init(reg, w + glm::vec3(1.f, 0.f, 1.f));
    const u64 who = reg.stableId(pl.entity());
    // Штраф — фракции хозяина дома; у колодца и дома без хозяина — жителей.
    factions::FactionId houseFac = factions::FactionId::Villagers;
    for (const settlement::Resident& r : v->residents)
        if (r.alive && r.house == (u8)houseIdx) { houseFac = npc::npcRegistry().get(r.npcType).faction; break; }
    if (houseFac == factions::FactionId::None) houseFac = factions::FactionId::Villagers;
    const factions::FactionId wellFac = factions::FactionId::Villagers;
    auto* rep = reg.get<factions::Reputation>(pl.entity());
    const i32 houseBefore = rep ? rep->get(houseFac) : 0;
    const i32 wellBefore  = rep ? rep->get(wellFac) : 0;
    const i32 P = factions::REP_ASSAULT_PENALTY;

    // Улица — не постройка: селянин стоит вплотную, а ответа нет.
    if (auto* ftf = reg.get<ecs::Transform>(farmer))
        ftf->position = glm::vec3(street) + glm::vec3(1.5f, 0.f, 0.5f);
    check(!npc::answerVandalism(world, reg, pl.entity(), street, world::STONE) && !all.assaultedBy(v->id, who),
          "улица — не постройка: и вплотную видевший ответа не даёт");
    if (auto* ftf = reg.get<ecs::Transform>(farmer)) ftf->position = w + glm::vec3(0.f, 0.f, 2.f);
    if (auto* fai = reg.get<npc::NpcAI>(farmer))
        check(fai->state != npc::NpcAI::Flee, "и селянин не бежит");

    check(npc::answerVandalism(world, reg, pl.entity(), wall, wallBlock), "стена дома разобрана на глазах — ответ есть");
    const auto* gai = reg.get<npc::NpcAI>(guard);
    const auto* fai = reg.get<npc::NpcAI>(farmer);
    const auto* eai = reg.get<npc::NpcAI>(elder);
    check(gai && gai->state == npc::NpcAI::Combat && gai->guardTarget == (u32)pl.entity(),
          "стражник, видевший разбор, вступается");
    check(fai && fai->state == npc::NpcAI::Flee && fai->fleeFrom == (u32)pl.entity(),
          "селянин бежит от разбиравшего");
    check(eai && eai->state != npc::NpcAI::Flee && eai->state != npc::NpcAI::Combat,
          "староста далеко — не видел");
    check(all.assaultedBy(v->id, who), "у деревни — отметка «напал»");
    check(rep && rep->get(houseFac) == houseBefore - P, "малый штраф — у фракции хозяина дома");

    // Тот же дом в те же сутки — без нового штрафа, и крыльцо перед
    // фасадом — тоже дом.
    glm::ivec3 porch = wall;
    switch (house.face) {
        case world::Facing::NegZ: porch = { house.x + house.w / 2, floorY + 1, house.z - 2 };              break;
        case world::Facing::PosZ: porch = { house.x + house.w / 2, floorY + 1, house.z + house.d + 1 };    break;
        case world::Facing::NegX: porch = { house.x - 2, floorY + 1, house.z + house.d / 2 };              break;
        default:                  porch = { house.x + house.w + 1, floorY + 1, house.z + house.d / 2 };    break;
    }
    if (auto* gtf = reg.get<ecs::Transform>(guard)) gtf->position = glm::vec3(porch) + glm::vec3(1.5f, -1.f, 0.5f);
    check(npc::answerVandalism(world, reg, pl.entity(), porch, world::PLANK) && rep &&
              rep->get(houseFac) == houseBefore - P,
          "крыльцо того же дома в те же сутки — ответ, но без нового штрафа");
    // Земля двора у порога — не дом: природный грунт ниже пола вне стен.
    const glm::ivec3 yard = porch - glm::ivec3(0, 2, 0);
    check(!npc::answerVandalism(world, reg, pl.entity(), yard, world::GRASS),
          "трава у порога ниже пола — не постройка, ответа нет");

    // Колодец — своя постройка: свой штраф, у фракции жителей.
    const glm::ivec3 well = v->site.center + glm::ivec3(2, 1, 0);
    if (auto* gtf = reg.get<ecs::Transform>(guard)) gtf->position = glm::vec3(well) + glm::vec3(0.5f, -1.f, 2.5f);
    const i32 wellNow = rep ? rep->get(wellFac) : 0;
    check(npc::answerVandalism(world, reg, pl.entity(), well, world::STONE) && rep &&
              rep->get(wellFac) == wellNow - P && (houseFac == wellFac || wellNow == wellBefore),
          "колодец — своя постройка: свой штраф у фракции жителей");

    // Никого рядом — никто не видел.
    for (const ecs::Entity e : { guard, farmer, elder })
        if (auto* tf = reg.get<ecs::Transform>(e)) tf->position += glm::vec3(200.f, 0.f, 0.f);
    const glm::ivec3 wall2 = wall + glm::ivec3(0, 2, 0);
    check(!npc::answerVandalism(world, reg, pl.entity(), wall2, wallBlock), "без видевших — ответа нет");

    // Проводка: ответ — только на блок, поставленный миром (правка в
    // клетке после разбора), и после самого разбора.
    const std::string src = readSource("app/src/main/cpp/src/game/world_session.cpp");
    const usize broke = src.find("if (me.broke) {");
    const usize mod   = src.find("worldDelta.blockModAt(me.block.x, me.block.y, me.block.z", broke);
    const usize call  = src.find("npc::answerVandalism(*world, registry, p.entity(), me.block, me.blockType)", broke);
    check(broke != std::string::npos && mod != std::string::npos && call != std::string::npos &&
              mod < call && src.find("} else if (me.hit) {", broke) > call &&
              src.compare(mod - 3, 3, "&& ") == 0,
          "сеанс отвечает на разбор блока мира, а не своего поставленного");

    // Память штрафов суток — о своде: clear её забывает, и тот же удар
    // в новом своде снова стоит штрафа.
    {
        const u64 k = 0x5EA1ull;
        check(all.markAssault(v->id, k, who) && !all.markAssault(v->id, k, who),
              "штраф за постройку — раз в сутки");
        all.clear();
        settlement::Settlement* v2 = all.at(world.generator(), 0, 0, SEED);
        check(v2 && all.markAssault(v2->id, k, who), "сброс свода забывает штрафы суток");
    }

    reg.setService<settlement::Settlements>(nullptr);
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Путь репутации вверх (аудит AA-готовности, SETL-001; решение автора
// 30 октября 2026).
//
// Задания давал один староста, от «Жителей», и у «Торговцев» и
// «Магов» репутация только падала: четыре каравана навсегда закрывали
// торговца деревни. Теперь торговец и лекарь дают задания своей
// фракции, при «Враждебны» раздатчик говорит ради искупления, а цена у
// прилавка — по фракции того, кто торгует.
// ------------------------------------------------------------
void testReputationHasAWayUp() {
    group("репутация: задания фракции раздатчика, искупление, цена по фракции");

    world::blocks();
    items::items();
    npc::npcRegistry();

    // Пол репутации (решение автора 31 октября 2026): «Торговцы» и
    // «Маги» не опускаются ниже «Враждебны» — их раздатчик всегда может
    // дать искупление; у «Жителей» пола нет.
    {
        factions::Reputation r;
        r.add(factions::FactionId::Traders, -7 * factions::REP_MURDER_PENALTY);
        r.add(factions::FactionId::Mages, -5000);
        r.add(factions::FactionId::Villagers, -7 * factions::REP_MURDER_PENALTY);
        check(r.tier(factions::FactionId::Traders) == factions::ReputationTier::Hostile &&
                  r.tier(factions::FactionId::Mages) == factions::ReputationTier::Hostile,
              "семь убитых караванщиков — «Торговцы» и «Маги» не ниже «Враждебны»");
        check(r.tier(factions::FactionId::Villagers) == factions::ReputationTier::Hated,
              "у «Жителей» пола нет — «Ненависть»");
        const i32 floor = r.get(factions::FactionId::Traders);
        r.add(factions::FactionId::Traders, factions::REP_REDEMPTION);
        check(floor == factions::reputationFloor(factions::FactionId::Traders) &&
                  r.get(factions::FactionId::Traders) == floor + factions::REP_REDEMPTION,
              "с пола искупление поднимает сразу, без долга ниже него");
    }
    jobs::gJobs.start(2);

    constexpr u64 SEED = 0x5E7101u;
    world::ChunkManager world(SEED, 2);
    bool ready = false;
    for (int i = 0; i < 900 * SLOW_BUILD && !ready; ++i) {
        world.update({ 8.f, 70.f, 8.f });
        ready = world.isReadyAt(8, 8) && world.pendingJobs() == 0;
        if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    check(ready, "мир построен");
    if (!ready) { jobs::gJobs.stop(); return; }
    const i32 F = world.generator().surfaceHeight(8, 8) + 6;
    for (i32 z = -20; z <= 20; ++z)
        for (i32 x = -20; x <= 20; ++x) {
            world.setVoxel(x, F - 1, z, world::STONE);
            for (i32 y = F; y < F + 6; ++y) world.setVoxel(x, y, z, world::AIR);
        }

    ecs::Registry reg;
    settlement::Settlements all;
    reg.setService<settlement::Settlements>(&all);
    settlement::Settlement* v = all.at(world.generator(), 0, 0, SEED);
    check(v != nullptr && v->residents.size() >= 2, "стартовая деревня с жителями");
    if (!v || v->residents.size() < 2) {
        reg.setService<settlement::Settlements>(nullptr);
        jobs::gJobs.stop();
        return;
    }
    auto villager = [&](u16 id, glm::vec3 at, usize k) {
        const ecs::Entity e = npc::spawnNpc(world, reg, id, at, v->residents[k].key);
        if (auto* t = reg.get<npc::NpcTag>(e)) t->home = v->id;
        return e;
    };
    const ecs::Entity trader = villager(npc::NPC_TRADER, { 8.5f, (f32)F, 8.5f }, 0);
    const ecs::Entity healer = villager(npc::NPC_HEALER, { 8.5f, (f32)F, 12.5f }, 1);
    check(trader.valid() && healer.valid(), "торговец и лекарь на месте");
    player::Player pl;
    pl.init(reg, glm::vec3(6.5f, (f32)F, 8.5f));
    auto* rep = reg.get<factions::Reputation>(pl.entity());
    check(rep != nullptr, "у героя есть репутация");
    if (!trader.valid() || !healer.valid() || !rep) {
        reg.setService<settlement::Settlements>(nullptr);
        jobs::gJobs.stop();
        return;
    }
    const u32 who = (u32)pl.entity();
    const u64 asker = reg.stableId(pl.entity());
    const factions::FactionId traders = npc::npcRegistry().get(npc::NPC_TRADER).faction;
    const factions::FactionId mages   = npc::npcRegistry().get(npc::NPC_HEALER).faction;

    // Предложенное задание — от фракции раздатчика.
    auto offered = [&](ecs::Entity npc) -> const quests::Quest* {
        const auto* ai = reg.get<npc::NpcAI>(npc);
        return ai ? reg.get<quests::Quest>(ai->offeredTo(asker)) : nullptr;
    };
    auto talk = [&](ecs::Entity npc) {
        npc::endDialogue(reg, who);
        return npc::startDialogue(reg, world, who, (u32)npc,
                                  npc::npcRegistry().get(reg.get<npc::NpcTag>(npc)->id).dialogueRoot);
    };
    check(talk(trader), "с торговцем говорят");
    const quests::Quest* tq = offered(trader);
    check(tq && tq->rewards.reputationFaction == traders && tq->rewards.reputationDelta > 0,
          "торговец даёт задание — его выполнение поднимает «Торговцев»");
    check(talk(healer), "с лекарем говорят");
    const quests::Quest* hq = offered(healer);
    check(hq && hq->rewards.reputationFaction == mages && hq->rewards.reputationDelta > 0,
          "лекарь даёт задание — его выполнение поднимает «Магов»");

    // «Враждебны» с «Торговцами»: торговец говорит — ради искупления.
    rep->values[(u8)traders] = -600;
    check(talk(trader), "при «Враждебны» торговец говорит");
    auto* dlg = reg.get<npc::ActiveDialogue>(pl.entity());
    const npc::DialogueNode* root = dlg ? dlg->findNode(dlg->currentNodeId) : nullptr;
    bool trades = false;
    if (root)
        for (const npc::DialogueChoice& c : root->choices)
            trades |= c.action == npc::DialogueAction::OpenTrade;
    check(root && !trades, "но не торгует");
    const quests::Quest* rq = offered(trader);
    check(rq && rq->rewards.reputationFaction == traders &&
              rq->rewards.reputationDelta >= factions::REP_REDEMPTION,
          "и даёт задание-искупление — оно прощает одно убийство");
    npc::endDialogue(reg, who);
    // «Ненависти» у торговцев нет — пол «Враждебны» (решение автора
    // 31 октября 2026): сколько ни убивай, торговец говорит ради
    // искупления.
    rep->add(traders, -10 * factions::REP_MURDER_PENALTY);
    check(rep->tier(traders) == factions::ReputationTier::Hostile && talk(trader),
          "после резни торговцы — на полу «Враждебны», и торговец всё ещё говорит");
    npc::endDialogue(reg, who);

    // Цена у прилавка — по фракции торгующего.
    trade::TradeInventory counter{};
    counter.home = v->id;
    trade::TradeEntry bread{};
    bread.itemId = items::ITEM_BREAD;
    bread.basePrice = 10;
    counter.entries.push_back(bread);
    reg.add(trader, counter);
    rep->values[(u8)traders] = 0;
    rep->values[(u8)factions::FactionId::Villagers] = -600;
    const u32 neutral = trade::quoteBuy(reg, pl.entity(), trader, items::ITEM_BREAD, 1).unitPrice;
    rep->values[(u8)factions::FactionId::Villagers] = 0;
    rep->values[(u8)traders] = -600;
    const u32 hostile = trade::quoteBuy(reg, pl.entity(), trader, items::ITEM_BREAD, 1).unitPrice;
    char m[160];
    std::snprintf(m, sizeof(m), "цена хлеба у торговца: «Жители» враждебны — %u, «Торговцы» — %u",
                  neutral, hostile);
    check(neutral > 0 && hostile > neutral, m);

    reg.setService<settlement::Settlements>(nullptr);
    jobs::gJobs.stop();
}

void testGuardsDefendTheVillage() {
    group("деревня: защитники сражаются");

    world::blocks();
    items::items();
    mobs::mobRegistry();
    npc::npcRegistry();

    // Часы мира: распорядок жителя считается по ним. По умолчанию они
    // стоят на 0.30 суток — рабочие часы, как было до распорядка.
    world::DayCycle day;

    char m[220];

    // ---- 1. Оружие есть у защитников и только у них ----
    {
        struct Case { u16 id; bool armed; const char* what; };
        const Case cases[] = {
            { npc::NPC_GUARD,       true,  "стражник" },
            { npc::NPC_BLACKSMITH,  true,  "кузнец" },
            { npc::NPC_VILLAGER,    false, "селянин" },
            { npc::NPC_TRADER,      false, "торговец" },
            { npc::NPC_QUEST_GIVER, false, "староста" },
            { npc::NPC_INNKEEPER,   false, "трактирщик" },
            { npc::NPC_CRAFTSMAN,   false, "мастер" },
        };
        for (const Case& c : cases) {
            const npc::NpcDef& d = npc::npcRegistry().get(c.id);
            const bool armed = d.weaponId != combat::WEAPON_NONE;
            std::snprintf(m, sizeof(m), "%s %s оружие", c.what,
                          armed ? "носит" : "не носит");
            check(armed == c.armed, m);
            std::snprintf(m, sizeof(m), "%s %s деревню", c.what,
                          d.defender ? "защищает" : "не защищает");
            check(d.defender == c.armed, m);
        }
    }

    // ---- 2. Оружие видно на модели ----
    //
    // «Дали оружие» должно быть видно с порога, а не только в таблице
    // урона.
    {
        // Оружие больше не вшито в скелет коробкой: в руке рисуется
        // модель самого предмета (см. «существа: в кадр уходят
        // воксельные модели»). Здесь — что держать есть чем, и держит
        // РУКА, а не торс: иначе при замахе рука уходит, а меч висит.
        const entity::Rig& guard = npc::rigFor(npc::NPC_GUARD, 0x1234u);
        const bool arm = guard.hand >= 0 && guard.hand < (i8)guard.count &&
                         guard.parts[guard.hand].role == entity::PartRole::LowerArmR;
        check(arm, "стражник держит оружие предплечьем правой руки");
        check(items::items().itemForWeapon(
                  npc::npcRegistry().get(npc::NPC_GUARD).weaponId) != items::ITEM_NONE,
              "и у его оружия есть предмет, модель которого видна в руке");
    }

    // ---- 3. Настоящий бой на площадке ----
    jobs::gJobs.start(2);
    {
        constexpr u64 SEED = 0xDEFEA7u;
        world::ChunkManager world(SEED, 2);
        bool ready = false;
        for (int i = 0; i < 900 * SLOW_BUILD && !ready; ++i) {
            world.update({ 8.f, 70.f, 8.f });
            ready = world.isReadyAt(8, 8) && world.pendingJobs() == 0;
            if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        check(ready, "мир построен");
        if (!ready) { jobs::gJobs.stop(); return; }

        const i32 F = world.generator().surfaceHeight(8, 8) + 6;
        auto clearArena = [&]() {
            for (i32 z = -40; z <= 40; ++z)
                for (i32 x = -40; x <= 40; ++x) {
                    world.setVoxel(x, F - 1, z, world::STONE);
                    for (i32 y = F; y < F + 6; ++y)
                        world.setVoxel(x, y, z, world::AIR);
                }
        };
        clearArena();

        const glm::vec3 nowhere{ 500.f, (f32)F, 500.f };   // игрока рядом нет
        auto tick = [&](ecs::Registry& reg, f32 seconds) {
            const f32 dt = 1.f / 60.f;
            for (f32 t = 0.f; t < seconds; t += dt) {
                npc::updateNpcs(world, reg, sim::one({ ecs::Entity{}, nowhere }), day, dt);
                mobs::updateMobs(world, reg, sim::one({ ecs::Entity{}, nowhere }), dt);
                combat::tickStatuses(reg, dt);
            }
        };

        // ---- Стражник против волка ----
        {
            ecs::Registry reg;
            const ecs::Entity guard = npc::spawnNpc(
                world, reg, npc::NPC_GUARD, { 8.5f, (f32)F, 8.5f }, 1);
            const ecs::Entity wolf = mobs::spawnMob(
                world, reg, mobs::MOB_WOLF, { 18.5f, (f32)F, 8.5f });
            check(guard.valid() && wolf.valid(), "стражник и волк на месте");
            if (!guard.valid() || !wolf.valid()) { jobs::gJobs.stop(); return; }

            auto* gHp = reg.get<ecs::Health>(guard);
            const f32 guardFull = gHp->current;

            tick(reg, 12.f);

            const bool wolfDead = !reg.has<ecs::Health>(wolf) ||
                                  reg.get<ecs::Health>(wolf)->current <= 0.f;
            std::snprintf(m, sizeof(m), "волк получил своё: %s",
                          wolfDead ? "убит" : "жив");
            check(wolfDead, m);
            check(guardFull > 0.f, "стражник при этом остался жив");
        }

        // ---- Стражник, с которым поговорили, защищает (NPC-001) ----
        //
        // «В разговоре» держал флаг жителя, который ставился и не
        // снимался нигде: страж после «первого оружия» стоял до ухода
        // из мира и волков не видел. Теперь разговор — у участника:
        // пока он открыт, житель стоит; закрыт — живёт дальше.
        {
            ecs::Registry reg;
            const ecs::Entity guard = npc::spawnNpc(
                world, reg, npc::NPC_GUARD, { 8.5f, (f32)F, 8.5f }, 21);
            const ecs::Entity talker = reg.create();
            reg.add(talker, ecs::Transform{ glm::vec3(6.5f, (f32)F, 8.5f) });
            npc::ActiveDialogue dlg{};
            dlg.active = true;
            dlg.npcEntity = (u32)guard;
            dlg.playerEntity = (u32)talker;
            reg.add(talker, dlg);
            if (auto* ai = reg.get<npc::NpcAI>(guard)) ai->state = npc::NpcAI::Talk;
            const sim::ParticipantView pv{ talker, glm::vec3(6.5f, (f32)F, 8.5f) };
            const f32 dt = 1.f / 60.f;
            for (int i = 0; i < 30; ++i) npc::updateNpcs(world, reg, sim::one(pv), day, dt);
            const auto* ai = reg.get<npc::NpcAI>(guard);
            check(guard.valid() && ai && ai->state == npc::NpcAI::Talk && npc::inDialogue(reg, sim::one(pv), guard),
                  "пока разговор открыт, стражник в разговоре");
            if (auto* d = reg.get<npc::ActiveDialogue>(talker)) d->active = false;
            const ecs::Entity wolf = mobs::spawnMob(
                world, reg, mobs::MOB_WOLF, { 18.5f, (f32)F, 8.5f });
            for (f32 t = 0.f; t < 12.f; t += dt) {
                npc::updateNpcs(world, reg, sim::one(pv), day, dt);
                mobs::updateMobs(world, reg, sim::one(pv), dt);
                combat::tickStatuses(reg, dt);
            }
            const bool wolfDead = !reg.has<ecs::Health>(wolf) ||
                                  reg.get<ecs::Health>(wolf)->current <= 0.f;
            ai = reg.get<npc::NpcAI>(guard);
            check(ai && ai->state != npc::NpcAI::Talk, "разговор закрыт — стражник вышел из него");
            check(wolf.valid() && wolfDead, "и защитил деревню от волка");
        }

        // ---- Бой идёт в ОБЕ стороны ----
        //
        // Одного волка стражник с мечом рубит, не подпуская: тот
        // умирает раньше, чем достанет. Стая — другое дело, и вот на
        // ней и видно, что тварь бьёт в ответ. Раньше не билась
        // никакая: цель у мобов была ровно одна — игрок.
        {
            ecs::Registry reg;
            const ecs::Entity guard = npc::spawnNpc(
                world, reg, npc::NPC_GUARD, { 8.5f, (f32)F, 8.5f }, 11);
            check(guard.valid(), "стражник против стаи");
            int pack = 0;
            for (int k = 0; k < 4; ++k) {
                const f32 a = (f32)k * 1.5708f;
                const glm::vec3 at{ 8.5f + std::cos(a) * 4.f, (f32)F,
                                    8.5f + std::sin(a) * 4.f };
                if (mobs::spawnMob(world, reg, mobs::MOB_WOLF, at).valid()) ++pack;
            }
            std::snprintf(m, sizeof(m), "стая из %d волков", pack);
            check(pack >= 3, m);

            const f32 guardFull = reg.get<ecs::Health>(guard)->current;
            tick(reg, 10.f);

            const f32 gLeft = reg.has<ecs::Health>(guard)
                            ? reg.get<ecs::Health>(guard)->current : 0.f;
            std::snprintf(m, sizeof(m), "стае стражник не достался даром: %.0f из %.0f",
                          (double)gLeft, (double)guardFull);
            check(gLeft < guardFull, m);

            int alive = 0;
            auto& mobPool = reg.pool<mobs::MobAI>();
            for (usize k = 0; k < mobPool.size(); ++k) {
                auto* h = reg.get<ecs::Health>(mobPool.entityAt((u32)k));
                if (h && h->current > 0.f) ++alive;
            }
            std::snprintf(m, sizeof(m), "и стае тоже: живых волков %d из %d",
                          alive, pack);
            check(alive < pack, m);
        }

        // ---- Цель кончилась — берётся следующая, не отходя ----
        //
        // Врага искали ТОЛЬКО в Idle и Wander. Войдя в бой, защитник
        // переставал смотреть по сторонам: ни второго волка, ни того,
        // что первый уже мёртв, он не видел и стоял над трупом.
        {
            ecs::Registry reg;
            const ecs::Entity guard = npc::spawnNpc(
                world, reg, npc::NPC_GUARD, { 8.5f, (f32)F, 8.5f }, 12);
            const ecs::Entity a = mobs::spawnMob(
                world, reg, mobs::MOB_WOLF, { 11.5f, (f32)F, 8.5f });
            const ecs::Entity b = mobs::spawnMob(
                world, reg, mobs::MOB_WOLF, { 8.5f, (f32)F, 12.5f });
            check(guard.valid() && a.valid() && b.valid(),
                  "защитник и два волка на месте");

            // Ставим бой с первым насильно, чтобы не гадать, кого он
            // выберет сам.
            auto* gAi = reg.get<npc::NpcAI>(guard);
            gAi->guardTarget = (u32)a;
            gAi->state = npc::NpcAI::Combat;
            gAi->alertTimer = 6.f;
            gAi->scanCooldown = 0.f;

            // Первый падает замертво.
            reg.get<ecs::Health>(a)->current = 0.f;
            if (auto* ag = reg.get<ecs::AIAgent>(a)) ag->state = ecs::AIAgent::Dead;

            // Смотрим по ходу: меч стражника сносит волка с одного
            // удара, и к концу секунды целей уже не остаётся вовсе.
            bool took = false;
            {
                const f32 dt = 1.f / 60.f;
                for (f32 t = 0.f; t < 2.0f; t += dt) {
                    npc::updateNpcs(world, reg, sim::one({ ecs::Entity{}, nowhere }), day, dt);
                    mobs::updateMobs(world, reg, sim::one({ ecs::Entity{}, nowhere }), dt);
                    combat::tickStatuses(reg, dt);
                    if (reg.get<npc::NpcAI>(guard)->guardTarget == (u32)b) took = true;
                }
            }
            check(took, "после смерти первого защитник взялся за второго");
            const bool bDead = !reg.has<ecs::Health>(b) ||
                               reg.get<ecs::Health>(b)->current <= 0.f;
            check(bDead, "и добил его, не отходя от места");
        }

        // ---- Тварь идёт на жителя, а не только на игрока ----
        {
            ecs::Registry reg;
            const ecs::Entity villager = npc::spawnNpc(
                world, reg, npc::NPC_VILLAGER, { 8.5f, (f32)F, 8.5f }, 2);
            const ecs::Entity wolf = mobs::spawnMob(
                world, reg, mobs::MOB_WOLF, { 20.5f, (f32)F, 8.5f });
            check(villager.valid() && wolf.valid(), "селянин и волк на месте");

            const f32 startDist = 12.f;
            tick(reg, 6.f);

            auto* wtf = reg.get<ecs::Transform>(wolf);
            auto* vtf = reg.get<ecs::Transform>(villager);
            if (wtf && vtf) {
                const f32 d = glm::length(glm::vec2{ wtf->position.x - vtf->position.x,
                                                     wtf->position.z - vtf->position.z });
                std::snprintf(m, sizeof(m), "волк подошёл к жителю: %.1f вместо %.1f",
                              (double)d, (double)startDist);
                check(d < startDist - 3.f, m);
            } else {
                check(false, "волк и житель остались в мире");
            }

            // Безоружный не стоит столбом: он убегает.
            if (auto* ai = reg.get<npc::NpcAI>(villager)) {
                std::snprintf(m, sizeof(m), "селянин не стоит на месте (состояние %u)",
                              (unsigned)ai->state);
                check(ai->state == npc::NpcAI::Flee, m);
            }
        }

        // ---- Стражник не уходит за околицу ----
        {
            ecs::Registry reg;
            const ecs::Entity guard = npc::spawnNpc(
                world, reg, npc::NPC_GUARD, { 0.5f, (f32)F, 0.5f }, 3);
            // Волк далеко за пределами круга обороны.
            const ecs::Entity wolf = mobs::spawnMob(
                world, reg, mobs::MOB_WOLF, { 0.5f, (f32)F, 39.5f });
            check(guard.valid() && wolf.valid(), "стражник и дальний волк на месте");

            tick(reg, 8.f);

            auto* gtf = reg.get<ecs::Transform>(guard);
            if (gtf) {
                const f32 fromHome = glm::length(
                    glm::vec2{ gtf->position.x - 0.5f, gtf->position.z - 0.5f });
                std::snprintf(m, sizeof(m), "стражник отошёл от поста на %.1f блока",
                              (double)fromHome);
                check(fromHome < 30.f, m);
            } else {
                check(false, "стражник остался в мире");
            }
        }

        // ---- Сквозь стену врага не видно ----
        {
            ecs::Registry reg;
            const ecs::Entity guard = npc::spawnNpc(
                world, reg, npc::NPC_GUARD, { 8.5f, (f32)F, 8.5f }, 4);
            check(guard.valid(), "стражник у стены");
            // Глухая стена между ними.
            for (i32 y = F; y < F + 4; ++y)
                for (i32 z = -10; z <= 26; ++z) world.setVoxel(13, y, z, world::STONE);
            const ecs::Entity wolf = mobs::spawnMob(
                world, reg, mobs::MOB_WOLF, { 17.5f, (f32)F, 8.5f });
            check(wolf.valid(), "и волк за стеной");

            // Полсекунды: ровно один осмотр, до того как волк
            // вздумает обойти стену.
            tick(reg, 0.6f);
            if (auto* ai = reg.get<npc::NpcAI>(guard)) {
                std::snprintf(m, sizeof(m),
                              "сквозь стену стражник никого не увидел (состояние %u)",
                              (unsigned)ai->state);
                check(ai->state != npc::NpcAI::Combat, m);
            }

            // Убираем стену — и он его замечает.
            for (i32 y = F; y < F + 4; ++y)
                for (i32 z = -10; z <= 26; ++z) world.setVoxel(13, y, z, world::AIR);
            tick(reg, 1.2f);
            if (auto* ai = reg.get<npc::NpcAI>(guard)) {
                std::snprintf(m, sizeof(m),
                              "без стены — видит и идёт в бой (состояние %u)",
                              (unsigned)ai->state);
                check(ai->state == npc::NpcAI::Combat, m);
            }
            clearArena();
        }

        // ---- Стена обходится, а не проламывается лбом ----
        //
        // Бежали по прямой и утыкались в угол первого же дома: пока
        // за стеной грызли жителя, защитник топтался у камня. Теперь
        // и тварь, и защитник ходят по найденному пути.
        {
            ecs::Registry reg;

            // Неподвижная приманка: сущность с здоровьем, которую
            // тварь считает добычей. Живой защитник для этой проверки
            // не годится — он сам бежит навстречу, и обходить стену
            // оказывается незачем.
            const ecs::Entity bait = reg.create();
            reg.add(bait, ecs::Transform{ { 8.5f, (f32)F, 8.5f }, {}, {} });
            reg.add(bait, ecs::Health{ 500.f, 500.f, 0.f, 0.f });
            reg.add(bait, ecs::NPCTag{});

            const ecs::Entity wolf = mobs::spawnMob(
                world, reg, mobs::MOB_WOLF, { 20.5f, (f32)F, 8.5f });
            check(wolf.valid(), "волк на площадке");

            // Сначала волк ДОЛЖЕН увидеть добычу: сквозь стену её не
            // видно, и без этого он честно не знал бы, куда идти.
            // Потом между ними вырастает длинная стена.
            {
                const f32 dt = 1.f / 60.f;
                for (f32 t = 0.f; t < 0.4f; t += dt)
                    mobs::updateMobs(world, reg, sim::one({ ecs::Entity{}, nowhere }), dt);
            }
            {
                auto* w = reg.get<ecs::Transform>(wolf);
                check(w && w->position.x > 15.f,
                      "и к моменту постройки он ещё по ту сторону");
            }
            for (i32 y = F; y < F + 4; ++y)
                for (i32 z = -20; z <= 15; ++z) world.setVoxel(13, y, z, world::STONE);

            // Признак обхода — не «подошёл поближе», а «оказался по
            // ЭТУ сторону стены там, где стена есть». Пройти напрямую
            // туда нельзя: камень от z = -20 до z = 15.
            f32 bestZ = 8.5f, nearest = 99.f;
            bool crossed = false;
            {
                const f32 dt = 1.f / 60.f;
                for (f32 t = 0.f; t < 60.f; t += dt) {
                    mobs::updateMobs(world, reg, sim::one({ ecs::Entity{}, nowhere }), dt);
                    if (auto* w = reg.get<ecs::Transform>(wolf)) {
                        bestZ = std::max(bestZ, w->position.z);
                        nearest = std::min(nearest, glm::length(glm::vec2{
                            w->position.x - 8.5f, w->position.z - 8.5f }));
                        if (w->position.x < 12.5f && w->position.z < 14.f)
                            crossed = true;
                    }
                }
            }
            std::snprintf(m, sizeof(m),
                          "волк обошёл стену: дошёл до z=%.1f (стена до 15), "
                          "оказался за ней=%d, подобрался на %.1f",
                          (double)bestZ, crossed ? 1 : 0, (double)nearest);
            check(bestZ > 15.f && crossed, m);
            clearArena();
        }

        // ---- Защитник не упирается в стену, а ищет дорогу ----
        {
            ecs::Registry reg;
            const ecs::Entity guard = npc::spawnNpc(
                world, reg, npc::NPC_GUARD, { 8.5f, (f32)F, 8.5f }, 6);
            const ecs::Entity wolf = mobs::spawnMob(
                world, reg, mobs::MOB_WOLF, { 17.5f, (f32)F, 8.5f });
            check(guard.valid() && wolf.valid(), "защитник и волк на площадке");

            tick(reg, 0.5f);                 // увидел
            for (i32 y = F; y < F + 4; ++y)
                for (i32 z = -20; z <= 15; ++z) world.setVoxel(13, y, z, world::STONE);

            bool planned = false;
            {
                const f32 dt = 1.f / 60.f;
                for (f32 t = 0.f; t < 4.f && !planned; t += dt) {
                    npc::updateNpcs(world, reg, sim::one({ ecs::Entity{}, nowhere }), day, dt);
                    mobs::updateMobs(world, reg, sim::one({ ecs::Entity{}, nowhere }), dt);
                    auto* ai = reg.get<npc::NpcAI>(guard);
                    if (ai && ai->path.size() > 2) planned = true;
                }
            }
            check(planned, "защитник проложил путь в обход, а не пошёл в камень");
            clearArena();
        }
    }
    jobs::gJobs.stop();
}

void testCreaturesWalkClimbAndDrop() {
    group("существа: ходьба, ступени, обрывы");

    world::blocks();

    jobs::gJobs.start(2);
    {
        constexpr u64 SEED = 0x5A1Fu;
        world::ChunkManager world(SEED, 2);
        bool ready = false;
        for (int i = 0; i < 900 * SLOW_BUILD && !ready; ++i) {
            world.update({ 8.f, 70.f, 8.f });
            ready = world.isReadyAt(8, 8) && world.pendingJobs() == 0;
            if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        check(ready, "мир построен");
        if (!ready) { jobs::gJobs.stop(); return; }

        // ---- Площадка: ровный каменный пол, воздух над ним ----
        const i32 F = world.generator().surfaceHeight(8, 8) + 6;   // пол
        for (i32 z = -8; z <= 24; ++z)
            for (i32 x = -8; x <= 24; ++x) {
                world.setVoxel(x, F - 1, z, world::STONE);
                for (i32 y = F; y < F + 8; ++y) world.setVoxel(x, y, z, world::AIR);
            }

        physics::CreatureBody body;
        body.halfWidth = 0.35f;
        body.height    = 1.75f;

        // Один прогон: ведём существо в заданную сторону N секунд.
        struct Run { glm::vec3 pos; glm::vec3 vel; physics::CreatureMotion m; };
        auto walk = [&](Run& r, glm::vec2 dir, f32 speed, f32 seconds) {
            const f32 dt = 1.f / 60.f;
            for (f32 t = 0.f; t < seconds; t += dt) {
                r.vel.x = dir.x * speed;
                r.vel.z = dir.y * speed;
                physics::stepCreature(world, r.m, r.pos, r.vel, body, dt,
                                      glm::dot(dir, dir) > 1e-6f);
            }
        };

        char m[200];

        // ---- 1. Ровный пол: идёт и не проваливается ----
        {
            Run r{ { 4.5f, (f32)F, 4.5f }, {0,0,0}, {} };
            walk(r, { 1.f, 0.f }, 3.f, 2.0f);
            std::snprintf(m, sizeof(m), "по ровному прошло %.1f блока",
                          (double)(r.pos.x - 4.5f));
            check(r.pos.x > 4.5f + 3.f, m);
            std::snprintf(m, sizeof(m), "и осталось на полу: y=%.3f при полу %d",
                          (double)r.pos.y, (int)F);
            check(std::fabs(r.pos.y - (f32)F) < 0.05f, m);
            check(r.m.onGround, "опора под ногами есть");
        }

        // ---- 2. Ступень в блок: забирается ----
        //
        // «Запрыгнуть на блок» — это базовая способность, а не умение
        // отдельных видов.
        {
            // Уступ, а не одинокий блок: за одиноким существо честно
            // спрыгивает обратно, и «поднялось» ничего не значило бы.
            for (i32 z = -8; z <= 24; ++z)
                for (i32 x = 10; x <= 24; ++x) world.setVoxel(x, F, z, world::STONE);
            Run r{ { 4.5f, (f32)F, 4.5f }, {0,0,0}, {} };
            walk(r, { 1.f, 0.f }, 3.f, 4.0f);
            std::snprintf(m, sizeof(m), "поднялось на ступень: x=%.1f y=%.2f",
                          (double)r.pos.x, (double)r.pos.y);
            check(r.pos.x > 11.f && r.pos.y > (f32)F + 0.9f, m);
            check(r.m.onGround, "и стоит на верхнем уровне, а не висит");
            for (i32 z = -8; z <= 24; ++z)
                for (i32 x = 10; x <= 24; ++x) world.setVoxel(x, F, z, world::AIR);
        }

        // ---- 3. Стена в два блока: НЕ забирается ----
        //
        // Иначе «ступень» превращается в способность ходить по
        // отвесным стенам, и никакая ограда ничего не значит.
        {
            for (i32 z = -8; z <= 24; ++z) {
                world.setVoxel(10, F, z, world::STONE);
                world.setVoxel(10, F + 1, z, world::STONE);
            }
            Run r{ { 4.5f, (f32)F, 4.5f }, {0,0,0}, {} };
            walk(r, { 1.f, 0.f }, 3.f, 4.0f);
            std::snprintf(m, sizeof(m), "перед стеной в два блока встало на x=%.2f",
                          (double)r.pos.x);
            check(r.pos.x < 10.f && r.pos.y < (f32)F + 0.5f, m);
            std::snprintf(m, sizeof(m), "и поняло, что застряло (%.2f с)",
                          (double)r.m.stuckTime);
            check(r.m.stuckTime > 0.5f, m);
            for (i32 z = -8; z <= 24; ++z) {
                world.setVoxel(10, F, z, world::AIR);
                world.setVoxel(10, F + 1, z, world::AIR);
            }
        }

        // ---- 4. Обрыв в блок: спускается, а не летит ----
        {
            for (i32 z = -8; z <= 24; ++z)
                for (i32 x = 12; x <= 24; ++x) world.setVoxel(x, F - 1, z, world::AIR);
            for (i32 z = -8; z <= 24; ++z)
                for (i32 x = 12; x <= 24; ++x) world.setVoxel(x, F - 2, z, world::STONE);

            Run r{ { 9.5f, (f32)F, 4.5f }, {0,0,0}, {} };
            f32 lowest = 1e9f;
            const f32 dt = 1.f / 60.f;
            for (f32 t = 0.f; t < 3.0f; t += dt) {
                r.vel.x = 3.f;
                physics::stepCreature(world, r.m, r.pos, r.vel, body, dt, true);
                lowest = std::min(lowest, r.pos.y);
            }
            std::snprintf(m, sizeof(m), "спустилось на нижний уровень: y=%.2f при %d",
                          (double)r.pos.y, (int)F - 1);
            check(std::fabs(r.pos.y - (f32)(F - 1)) < 0.06f, m);
            std::snprintf(m, sizeof(m), "и не провалилось ниже пола (%.2f)",
                          (double)lowest);
            check(lowest > (f32)(F - 1) - 0.1f, m);
            check(r.pos.x > 13.f, "и продолжило идти после спуска");

            for (i32 z = -8; z <= 24; ++z)
                for (i32 x = 12; x <= 24; ++x) {
                    world.setVoxel(x, F - 1, z, world::STONE);
                    world.setVoxel(x, F - 2, z, world::AIR);
                }
        }

        // ---- 5. Падение с высоты: встаёт ровно на пол ----
        //
        // Прежняя опора считалась по блоку под центром ступней, и
        // существо замирало в воздухе на пол-блока над землёй.
        {
            Run r{ { 4.5f, (f32)F + 5.f, 4.5f }, {0,0,0}, {} };
            walk(r, { 0.f, 0.f }, 0.f, 3.0f);
            std::snprintf(m, sizeof(m), "приземлилось на y=%.3f при полу %d",
                          (double)r.pos.y, (int)F);
            check(std::fabs(r.pos.y - (f32)F) < 0.03f, m);
            check(r.m.onGround, "и стоит на земле, а не висит");
        }

        // ---- 5б. Опора — это то, НА ЧЁМ стоят ----
        //
        // Прежняя проверка читала один блок под центром ступней и
        // объявляла существо стоящим, пока оно падало сквозь его
        // верхнюю половину: скорость обнулялась, и тварь зависала в
        // воздухе над землёй.
        {
            check(physics::grounded(world, { 4.5f, (f32)F, 4.5f }, body),
                  "стоящее на полу — на опоре");
            check(!physics::grounded(world, { 4.5f, (f32)F + 0.7f, 4.5f }, body),
                  "а летящее в полуметре над полом — нет");
        }

        // ---- 6. Ширина тела: в щель уже себя не пролезает ----
        //
        // Ширина принималась параметром и не использовалась: тварь
        // входила в стену по плечи и стояла в ней.
        {
            for (i32 y = F; y < F + 3; ++y)
                for (i32 z = -8; z <= 24; ++z) {
                    if (z == 4) continue;                  // щель в один блок
                    world.setVoxel(10, y, z, world::STONE);
                }
            physics::CreatureBody fat = body;
            fat.halfWidth = 0.9f;                          // шире прохода
            Run r{ { 4.5f, (f32)F, 4.5f }, {0,0,0}, {} };
            const f32 dt = 1.f / 60.f;
            for (f32 t = 0.f; t < 3.0f; t += dt) {
                r.vel.x = 3.f;
                physics::stepCreature(world, r.m, r.pos, r.vel, fat, dt, true);
            }
            std::snprintf(m, sizeof(m), "широкое тело встало перед щелью: x=%.2f",
                          (double)r.pos.x);
            check(r.pos.x < 10.f, m);

            // А узкое — проходит.
            Run r2{ { 4.5f, (f32)F, 4.5f }, {0,0,0}, {} };
            for (f32 t = 0.f; t < 3.0f; t += dt) {
                r2.vel.x = 3.f;
                physics::stepCreature(world, r2.m, r2.pos, r2.vel, body, dt, true);
            }
            std::snprintf(m, sizeof(m), "узкое прошло сквозь щель: x=%.2f",
                          (double)r2.pos.x);
            check(r2.pos.x > 11.f, m);

            for (i32 y = F; y < F + 3; ++y)
                for (i32 z = -8; z <= 24; ++z) world.setVoxel(10, y, z, world::AIR);
        }

        // ---- 7. Потолок: прыжок не пробивает перекрытие ----
        {
            for (i32 z = -8; z <= 24; ++z)
                for (i32 x = -8; x <= 24; ++x) world.setVoxel(x, F + 2, z, world::STONE);
            Run r{ { 4.5f, (f32)F, 4.5f }, {0,0,0}, {} };
            walk(r, { 0.f, 0.f }, 0.f, 0.5f);              // встать на пол
            check(physics::tryJump(r.m, r.vel, body), "прыжок со земли получается");
            f32 highest = r.pos.y;
            const f32 dt = 1.f / 60.f;
            for (f32 t = 0.f; t < 2.0f; t += dt) {
                physics::stepCreature(world, r.m, r.pos, r.vel, body, dt, false);
                highest = std::max(highest, r.pos.y);
            }
            std::snprintf(m, sizeof(m), "выше потолка не поднялось: %.2f при потолке %d",
                          (double)highest, (int)F + 2);
            check(highest + body.height <= (f32)(F + 2) + 0.05f, m);
            check(std::fabs(r.pos.y - (f32)F) < 0.05f, "и вернулось на пол");
            for (i32 z = -8; z <= 24; ++z)
                for (i32 x = -8; x <= 24; ++x) world.setVoxel(x, F + 2, z, world::AIR);
        }

        // ---- 8. В воздухе не прыгают ----
        {
            Run r{ { 4.5f, (f32)F + 4.f, 4.5f }, {0,0,0}, {} };
            check(!physics::tryJump(r.m, r.vel, body),
                  "с воздуха прыгнуть нельзя");
        }

        // ---- 9. Родились в камне — выбираются ----
        {
            for (i32 y = F; y < F + 3; ++y)
                for (i32 z = 2; z <= 6; ++z)
                    for (i32 x = 2; x <= 6; ++x) world.setVoxel(x, y, z, world::STONE);
            // Над завалом — воздух, куда выбираться.
            Run r{ { 4.5f, (f32)F, 4.5f }, {0,0,0}, {} };
            walk(r, { 0.f, 0.f }, 0.f, 4.0f);
            std::snprintf(m, sizeof(m), "выбралось из камня на y=%.2f (завал до %d)",
                          (double)r.pos.y, (int)F + 3);
            check(r.pos.y >= (f32)(F + 3) - 0.1f, m);
            check(physics::fits(world, r.pos, body), "и стоит в свободном месте");
            for (i32 y = F; y < F + 3; ++y)
                for (i32 z = 2; z <= 6; ++z)
                    for (i32 x = 2; x <= 6; ++x) world.setVoxel(x, y, z, world::AIR);
        }

        // ---- 10. Рождение: место обязано вмещать тело ----
        {
            // Коридор в два блока: человеку впору, трёхметровому
            // боссу — нет.
            for (i32 y = F + 2; y < F + 6; ++y)
                for (i32 z = -8; z <= 24; ++z)
                    for (i32 x = -8; x <= 24; ++x) world.setVoxel(x, y, z, world::STONE);

            glm::vec3 spot{ 4.5f, (f32)F, 4.5f };
            check(physics::settle(world, spot, body),
                  "человеку в коридоре место находится");

            physics::CreatureBody boss;
            boss.halfWidth = 1.3f;
            boss.height    = 3.4f;
            glm::vec3 bossSpot{ 4.5f, (f32)F, 4.5f };
            check(!physics::settle(world, bossSpot, boss),
                  "а трёхметровому в двухблочном коридоре — нет");

            for (i32 y = F + 2; y < F + 6; ++y)
                for (i32 z = -8; z <= 24; ++z)
                    for (i32 x = -8; x <= 24; ++x) world.setVoxel(x, y, z, world::AIR);
        }

        // ---- 11. Точку внутри блока поднимает на поверхность ----
        {
            for (i32 z = 2; z <= 6; ++z)
                for (i32 x = 2; x <= 6; ++x) world.setVoxel(x, F, z, world::STONE);
            glm::vec3 spot{ 4.5f, (f32)F, 4.5f };   // ступни внутри камня
            check(!physics::fits(world, spot, body), "точка и правда внутри блока");
            check(physics::settle(world, spot, body), "место нашлось");
            std::snprintf(m, sizeof(m), "и оно над завалом: y=%.2f при верхе %d",
                          (double)spot.y, (int)F + 1);
            check(std::fabs(spot.y - (f32)(F + 1)) < 0.01f, m);
            check(physics::fits(world, spot, body), "тело туда помещается");
            for (i32 z = 2; z <= 6; ++z)
                for (i32 x = 2; x <= 6; ++x) world.setVoxel(x, F, z, world::AIR);
        }

        // ---- 12. Полблока над землёй — это земля, а не небо ----
        //
        // Спавнеры дают то `y`, то `y + 0.5`. Перебор целыми шагами от
        // дробной высоты не попадал на опору ни разу.
        {
            glm::vec3 spot{ 4.5f, (f32)F + 0.5f, 4.5f };
            check(physics::settle(world, spot, body),
                  "точке на полблока выше земли место находится");
            check(std::fabs(spot.y - (f32)F) < 0.01f, "и это сама земля");
        }
    }
    jobs::gJobs.stop();
}

namespace {

// ------------------------------------------------------------


/// Мир из настоящего рельефа, с подгрузкой на ходу.
struct LiveWorld {
    std::unique_ptr<world::ChunkManager> mgr;

    bool build(u64 seed) {
        world::blocks();
        if (!jobs::gJobs.running()) jobs::gJobs.start(2);
        mgr = std::make_unique<world::ChunkManager>(seed, 3);
        // Ждать, пока подгрузка идёт, а не окно по часам: окно 3000 × 1 мс
        // кончалось под нагрузкой полного прогона раньше мира (31 октября
        // 2026, как долг 7 октября — tests_common.h, loadUntilReady).
        return loadUntilReady(*mgr, { 0.f, 70.f, 0.f }, 0, 0);
    }

    f32 surfaceY(f32 x, f32 z) {
        world::VoxelReader rd(*mgr);
        auto& reg = world::blocks();
        for (i32 y = world::CHUNK_SIZE_Y - 2; y >= 0; --y)
            if (reg.isSolid(rd.at((i32)std::floor(x), y, (i32)std::floor(z))))
                return (f32)(y + 1);
        return 64.f;
    }
};

} // namespace

void testWalkingNeverTeleports() {
    group("управление: ходьба никуда не телепортирует");

    world::blocks();

    // ---- 1. Ровное поле, ступни ровно на границе блока ----
    //
    // Простейший случай из всех возможных, и именно его прежний код
    // не проходил: вокруг ни одного блока выше пола, а шаг вперёд
    // отбрасывал игрока назад — препятствием выбирался пол под ногами.
    {
        Arena flat;
        if (!flat.build(0, 9999)) {
            check(false, "полигон не построился");
        } else {
            physics::PlayerBox box;
            const f32 standY = (f32)(Arena::FLOOR + 1);   // ровно на границе
            glm::vec3 pos{ 5.70f, standY, 8.5f };
            glm::vec3 delta{ 0.1f, 0.f, 0.f };

            check(!physics::overlapsSolid(*flat.mgr, box.min(pos), box.max(pos)),
                  "на ровном поле игрок не внутри геометрии");

            const f32 before = pos.x;
            physics::resolveMovement(*flat.mgr, pos, delta, box);

            char m[160];
            std::snprintf(m, sizeof(m),
                          "шаг вперёд на ровном поле сдвинул на %+.4f (ждали +0.1)",
                          (double)(pos.x - before));
            check(pos.x > before + 0.09f, m);
        }
    }

    // ---- 2а. Блок ПОЗАДИ не смеет останавливать движение ----
    //
    // Самый чистый вид ошибки. Игрок стоит вплотную к стене, гранью в
    // грань, и идёт ОТ неё. Прежний перебор находил эту стену (она
    // задевается рамкой) и приставлял игрока к её ДАЛЬНЕЙ грани —
    // то есть швырял вперёд через полтора блока, хотя тот всего лишь
    // отходил.
    {
        Arena wall;
        if (!wall.build(3, 8)) {
            check(false, "полигон со стеной не построился");
        } else {
            physics::PlayerBox box;
            const f32 standY = (f32)(Arena::FLOOR + 1) + 1e-3f;
            // Ровно вплотную к грани стены: 8.0 - halfWidth.
            glm::vec3 pos{ 8.f - box.halfWidth, standY, 8.5f };

            check(!physics::overlapsSolid(*wall.mgr, box.min(pos), box.max(pos)),
                  "вплотную к стене — но не внутри неё");

            const f32 before = pos.x;
            glm::vec3 delta{ -0.2f, 0.f, 0.f };     // отходим ОТ стены
            physics::resolveMovement(*wall.mgr, pos, delta, box);

            char m[180];
            std::snprintf(m, sizeof(m),
                          "отход от стены сдвинул на %+.4f (ждали -0.2)",
                          (double)(pos.x - before));
            check(pos.x < before - 0.19f && pos.x > before - 0.21f, m);

            // И то же самое КРОШЕЧНЫМ шагом.
            //
            // Перебор вокселей идёт по коробке в НОВОМ положении.
            // Уйдя от стены на заметное расстояние, игрок её уже не
            // задевает, и ошибка не всплывает. А вот когда скорость
            // почти погашена — игрок прижат к стене и еле движется —
            // стена остаётся в рамке перебора, и без отсечения по
            // ходу движения её выбирает препятствием: игрока
            // приставляет к ДАЛЬНЕЙ грани, то есть швыряет сквозь
            // стену вперёд на полтора блока.
            glm::vec3 pos2{ 8.f - box.halfWidth, standY, 8.5f };
            const f32 before2 = pos2.x;
            glm::vec3 tiny{ -5e-5f, 0.f, 0.f };
            physics::resolveMovement(*wall.mgr, pos2, tiny, box);
            std::snprintf(m, sizeof(m),
                          "и крошечный отход тоже: %.4f -> %.4f",
                          (double)before2, (double)pos2.x);
            check(pos2.x <= before2 + 1e-3f && pos2.x > before2 - 0.05f, m);
        }
    }

    // ---- 2б. Инвариант: упор укорачивает шаг, но не разворачивает ----
    //
    // Перебором по сетке положений и направлений вокруг стены. Шаг
    // сетки выбран так, чтобы среди положений БЫЛИ приставленные к
    // грани блока вплотную: ошибка живёт именно там, а сетка покрупнее
    // проходит мимо неё и ничего не замечает.
    {
        Arena wall;
        if (!wall.build(3, 8)) {
            check(false, "полигон со стеной не построился");
        } else {
            physics::PlayerBox box;
            const f32 standY = (f32)(Arena::FLOOR + 1) + 1e-3f;
            int reversed = 0, overshot = 0, total = 0, flush = 0;
            f32 worst = 0.f;

            for (int ix = 0; ix <= 80; ++ix) {
                for (int iz = 0; iz < 6; ++iz) {
                    const f32 px = 5.0f + (f32)ix * 0.05f;   // 5.00 .. 9.00
                    const f32 pz = 8.0f + (f32)iz * 0.05f;
                    // Положения вплотную к грани: 7.70 (левая грань
                    // стены) и 8.30 (правая). Их и считаем отдельно —
                    // если их в сетке нет, проверка ни о чём.
                    if (std::fabs(px - (8.f - box.halfWidth)) < 1e-3f ||
                        std::fabs(px - (8.f + box.halfWidth)) < 1e-3f) ++flush;

                    for (int d = 0; d < 4; ++d) {
                      // Два размера шага: обычный и почти нулевой.
                      // Прижатый к стене игрок, у которого погашена
                      // скорость, двигается вторым — и ошибка видна
                      // только на нём.
                      for (int sz2 = 0; sz2 < 2; ++sz2) {
                        for (int dy = 0; dy < 3; ++dy) {
                            glm::vec3 pos{ px, standY + (f32)dy * 0.5f, pz };
                            if (physics::overlapsSolid(*wall.mgr, box.min(pos),
                                                       box.max(pos)))
                                continue;
                            const glm::vec3 start = pos;
                            glm::vec3 delta{ 0.f, 0.f, 0.f };
                            const f32 step = sz2 ? 5e-5f : 0.2f;
                            if (d == 0) delta.x =  step;
                            if (d == 1) delta.x = -step;
                            if (d == 2) delta.z =  step;
                            if (d == 3) delta.z = -step;
                            const glm::vec3 want = delta;

                            physics::resolveMovement(*wall.mgr, pos, delta, box);
                            ++total;

                            for (int ax = 0; ax < 3; ax += 2) {
                                const f32 moved = pos[ax] - start[ax];
                                const f32 asked = want[ax];
                                if (asked == 0.f) {
                                    if (std::fabs(moved) > 1e-3f) {
                                        ++reversed;
                                        worst = std::max(worst, std::fabs(moved));
                                    }
                                    continue;
                                }
                                if (moved * asked < -1e-3f) {
                                    ++reversed;
                                    worst = std::max(worst, std::fabs(moved));
                                }
                                if (std::fabs(moved) > std::fabs(asked) + 1e-3f) {
                                    ++overshot;
                                    worst = std::max(worst, std::fabs(moved));
                                }
                            }
                        }
                      }
                    }
                }
            }
            char m[220];
            std::snprintf(m, sizeof(m), "проверено положений: %d", total);
            check(total > 1000, m);
            std::snprintf(m, sizeof(m),
                          "среди них есть приставленные вплотную к грани: %d", flush);
            check(flush > 0, m);
            std::snprintf(m, sizeof(m),
                          "упор ни разу не отбросил назад (случаев %d, худший %.3f блока)",
                          reversed, (double)worst);
            check(reversed == 0, m);
            std::snprintf(m, sizeof(m),
                          "упор ни разу не протащил дальше просимого (случаев %d)",
                          overshot);
            check(overshot == 0, m);
        }
    }

    // ---- 3. Настоящий рельеф, разные частоты кадров, бег ----
    //
    // Тот самый случай, на котором это и видно в игре. Ровный полигон
    // его не ловит: там нет ни склонов, ни уступов, ни дробных высот.
    {
        LiveWorld w;
        if (!w.build(20260916ULL)) {
            check(false, "мир не построился");
        } else {
            const f32 dts[3]  = { 1.f / 60.f, 1.f / 30.f, 1.f / 20.f };
            const char* nm[3] = { "60", "30", "20" };

            for (int k = 0; k < 3; ++k) {
                const f32 dt = dts[k];
                physics::CharacterController cc;
                const f32 sx = 0.5f, sz = 0.5f;
                cc.setPosition({ sx, w.surfaceY(sx, sz) + 0.1f, sz });

                physics::MoveInput idle{};
                for (int i = 0; i < 30; ++i) cc.update(*w.mgr, idle, dt);

                physics::MoveInput go{};
                go.wishDir = { 0.707f, 0.707f };
                go.sprint  = true;

                // Чего движок вправе двигать за кадр: бег плюс запас
                // на разгон и на подъём на ступень.
                const f32 horizLimit = cc.sprintSpeed * dt * 1.6f + 0.02f;
                const f32 vertLimit  = cc.stepClimbSpeed * dt * 1.6f + 0.02f;

                int jumpH = 0, jumpV = 0, inside = 0;
                f32 worstH = 0.f, worstV = 0.f;
                glm::vec3 prev = cc.state().position;
                const int frames = (int)(12.f / dt);
                for (int i = 0; i < frames; ++i) {
                    w.mgr->update(cc.state().position);
                    cc.update(*w.mgr, go, dt);
                    const glm::vec3 p = cc.state().position;
                    const glm::vec3 d = p - prev;
                    const f32 h = std::sqrt(d.x * d.x + d.z * d.z);
                    if (h > horizLimit) { ++jumpH; worstH = std::max(worstH, h); }
                    // Вниз игрок падает свободно — это не телепорт.
                    if (d.y > vertLimit) { ++jumpV; worstV = std::max(worstV, d.y); }
                    // И ни в одном кадре он не внутри геометрии.
                    // Это и есть то состояние, из которого его потом
                    // выталкивало наверх: пока оно не возникает,
                    // выталкивать нечего.
                    if (physics::overlapsSolid(*w.mgr, cc.box.min(p), cc.box.max(p)))
                        ++inside;
                    prev = p;
                }
                char m[200];
                std::snprintf(m, sizeof(m),
                              "%s к/с: рывков вбок нет (было %d, худший %.3f при пределе %.3f)",
                              nm[k], jumpH, (double)worstH, (double)horizLimit);
                check(jumpH == 0, m);
                std::snprintf(m, sizeof(m),
                              "%s к/с: рывков вверх нет (было %d, худший %.3f при пределе %.3f)",
                              nm[k], jumpV, (double)worstV, (double)vertLimit);
                check(jumpV == 0, m);
                std::snprintf(m, sizeof(m),
                              "%s к/с: ни одного кадра внутри геометрии (было %d из %d)",
                              nm[k], inside, frames);
                check(inside == 0, m);
            }
        }
    }

    // ---- 3б. Быстрое падение не проваливается сквозь пол ----
    //
    // За кадр падающий игрок проходит больше блока: на 20 кадрах в
    // секунду и скорости падения 30 блоков в секунду это полтора
    // блока, а перед самой землёй и больше. В перебор при этом
    // попадает НЕСКОЛЬКО перекрытий сразу, и выбрать нужно САМОЕ
    // ВЕРХНЕЕ из тех, что игрок пересёк. Возьмёшь нижнее — игрок
    // провалится сквозь пол в подвал, и это опять «телепортация».
    {
        Arena flat;
        if (!flat.build(0, 9999)) {
            check(false, "полигон не построился");
        } else {
            // Пол сплошной до FLOOR включительно: перекрытий под ним
            // сколько угодно, все твёрдые.
            physics::PlayerBox box;
            const f32 topY = (f32)(Arena::FLOOR + 1);

            int fellThrough = 0, landed = 0;
            f32 lowest = topY;
            for (int k = 0; k < 40; ++k) {
                // Падаем с разной высоты и с разным шагом кадра, чтобы
                // перекрытие оказывалось в разных местах шага.
                const f32 h  = 3.f + (f32)k * 0.37f;
                glm::vec3 pos{ 4.5f + (f32)(k % 7) * 0.1f, topY + h, 4.5f };
                glm::vec3 delta{ 0.f, -(h + 2.f), 0.f };   // проскок за один кадр
                physics::CollisionFlags f =
                    physics::resolveMovement(*flat.mgr, pos, delta, box);
                if (f.onGround) ++landed;
                if (pos.y < topY - 1e-3f) { ++fellThrough; }
                lowest = std::min(lowest, pos.y);
            }
            char m[200];
            std::snprintf(m, sizeof(m), "приземлений из 40 падений: %d", landed);
            check(landed == 40, m);
            std::snprintf(m, sizeof(m),
                          "сквозь пол не провалился ни разу (случаев %d, ниже всего %.3f при полу %.1f)",
                          fellThrough, (double)lowest, (double)topY);
            check(fellThrough == 0, m);
        }
    }

    // ---- 4. «Притянуть к земле» не подбрасывает ----
    //
    // snapDown ставит игрока на верх найденного под ним блока. Если
    // ступни уже внутри блока, этот верх ВЫШЕ игрока, и функция с
    // именем «вниз» кидала его вверх почти на блок. Замер на рельефе:
    // 29.08 -> 30.00 за один кадр.
    {
        Arena flat;
        if (!flat.build(0, 9999)) {
            check(false, "полигон не построился");
        } else {
            const f32 standY = (f32)(Arena::FLOOR + 1);
            physics::CharacterController cc;
            // Ступни ВНУТРИ верхнего блока пола: ровно то положение,
            // в которое игрока загонял спасательный подъём.
            cc.setPosition({ 4.5f, standY - 0.9f, 4.5f });
            const f32 y0 = cc.state().position.y;

            physics::MoveInput idle{};
            cc.update(*flat.mgr, idle, 1.f / 30.f);
            const f32 y1 = cc.state().position.y;

            char m[180];
            std::snprintf(m, sizeof(m),
                          "из блока игрока не подбрасывает: %.3f -> %.3f за кадр",
                          (double)y0, (double)y1);
            // Спасательный подъём вправе вытолкнуть его на 2.5 блока в
            // секунду — это 0.083 за кадр, но никак не целый блок.
            check(y1 - y0 < 0.2f, m);
        }
    }
}

// ------------------------------------------------------------
// Существа рождаются на земле и в домах — не на кровле и не на
// дереве.
//
// Место искали по «воздуху над твёрдым», а первым сверху в колонке
// оказывались кровля дома и верх невидимого ствола под кроной. Точка
// в стене дома или у ствола тоже выходила наверх: подъём «из толщи»
// шёл ровно до кровли.
// ------------------------------------------------------------

/// Опора под ступнями существа: блок под серединой и то, есть ли
/// над головой перекрытие.
struct SpawnFoot { u16 below = world::AIR; world::Footing kind{}; bool covered = false; };
static SpawnFoot spawnFootAt(world::ChunkManager& w, const glm::vec3& p, f32 height) {
    SpawnFoot f;
    const i32 x = (i32)std::floor(p.x), z = (i32)std::floor(p.z);
    const i32 y = (i32)std::floor(p.y + 1e-3f);
    f.below = w.getVoxel(x, y - 1, z);
    f.kind  = world::footingOf(f.below);
    for (i32 up = y + (i32)std::ceil(height); up < world::CHUNK_SIZE_Y && !f.covered; ++up)
        f.covered = world::blocks().isSolid(w.getVoxel(x, up, z));
    return f;
}

void testSpawnsStandOnGround() {
    group("спавн: на земле и в домах, не на кровле и не на дереве");

    world::blocks();
    items::items();
    mobs::mobRegistry();
    npc::npcRegistry();
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    char m[220];

    // ---- 0. Разметка опор ----
    check(world::footingOf(world::GRASS) == world::Footing::Ground &&
          world::footingOf(world::STONE) == world::Footing::Ground,
          "трава и камень — земля");
    check(world::footingOf(world::THATCH) == world::Footing::Built &&
          world::footingOf(world::PLANK) == world::Footing::Built,
          "солома и доска — постройка");
    check(world::footingOf(world::TRUNK) == world::Footing::Never &&
          world::footingOf(world::LEAVES) == world::Footing::Never &&
          world::footingOf(world::CACTUS_CORE) == world::Footing::Never,
          "ствол, листва и кактус опорой не бывают");

    // ---- 1. Рукотворная площадка: ствол, куст, дом, настил ----
    {
        constexpr u64 SEED = 0x5A1Fu;
        world::ChunkManager world(SEED, 2);
        bool ready = false;
        for (int i = 0; i < 900 * SLOW_BUILD && !ready; ++i) {
            world.update({ 8.f, 70.f, 8.f });
            ready = world.isReadyAt(8, 8) && world.pendingJobs() == 0;
            if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        check(ready, "мир построен");
        if (ready) {
            // Каменный пол и чистое небо над ним до самого верха мира.
            const i32 F = world.generator().surfaceHeight(8, 8) + 6;
            for (i32 z = -8; z <= 24; ++z)
                for (i32 x = -8; x <= 24; ++x) {
                    world.setVoxel(x, F - 1, z, world::STONE);
                    for (i32 y = F; y < world::CHUNK_SIZE_Y; ++y)
                        world.setVoxel(x, y, z, world::AIR);
                }
            physics::CreatureBody body;
            body.halfWidth = 0.35f;
            body.height    = 1.75f;

            // Ствол в пять блоков: точка прямо в нём.
            for (i32 y = F; y < F + 5; ++y) world.setVoxel(4, y, 4, world::TRUNK);
            glm::vec3 spot{ 4.5f, (f32)F, 4.5f };
            const bool okTrunk = physics::settle(world, spot, body);
            std::snprintf(m, sizeof(m), "точка в стволе: (%.1f, %.1f, %.1f) при поле %d",
                          (double)spot.x, (double)spot.y, (double)spot.z, (int)F);
            check(okTrunk && std::fabs(spot.y - (f32)F) < 0.01f, m);
            check(!((i32)std::floor(spot.x) == 4 && (i32)std::floor(spot.z) == 4),
                  "и существо отошло от ствола, а не залезло на него");

            // Куст из листвы: точка над ним.
            world.setVoxel(10, F, 10, world::LEAVES);
            spot = { 10.5f, (f32)F + 1.f, 10.5f };
            const bool okBush = physics::settle(world, spot, body);
            check(okBush && std::fabs(spot.y - (f32)F) < 0.01f,
                  "на листве не стоят — рядом на земле");

            // Дом: пол из доски, стены в три блока, соломенная кровля.
            const i32 X0 = 14, X1 = 20, Z0 = 2, Z1 = 8;
            for (i32 z = Z0; z <= Z1; ++z)
                for (i32 x = X0; x <= X1; ++x) {
                    world.setVoxel(x, F - 1, z, world::PLANK);
                    const bool wall = x == X0 || x == X1 || z == Z0 || z == Z1;
                    for (i32 y = F; y < F + 3; ++y)
                        if (wall) world.setVoxel(x, y, z, world::PLANK);
                    world.setVoxel(x, F + 3, z, world::THATCH);
                }
            spot = { (f32)X0 + 0.5f, (f32)F, 5.5f };            // в стене
            const bool okWall = physics::settle(world, spot, body);
            std::snprintf(m, sizeof(m), "точка в стене дома — y %.1f (кровля %d)",
                          (double)spot.y, (int)F + 4);
            check(okWall && spot.y < (f32)F + 1.f, m);
            spot = { 17.5f, (f32)F + 4.f, 5.5f };               // на кровле
            const bool onRoof = physics::settle(world, spot, body);
            check(!onRoof || spot.y < (f32)F + 3.f,
                  "на кровле под открытым небом не рождаются");
            spot = { 17.5f, (f32)F, 5.5f };                     // в доме
            check(physics::settle(world, spot, body) &&
                  std::fabs(spot.y - (f32)F) < 0.01f && spot.x > X0 && spot.x < X1,
                  "а на полу в доме — можно: над головой крыша");

            // Открытый настил: доска под небом — это не пол.
            for (i32 z = 14; z <= 20; ++z)
                for (i32 x = 0; x <= 6; ++x) world.setVoxel(x, F, z, world::PLANK);
            spot = { 3.5f, (f32)F + 1.f, 17.5f };
            const bool onDeck = physics::settle(world, spot, body);
            check(!onDeck, "на открытом настиле из доски не рождаются");
        }
    }

    // ---- 2. Настоящий мир: деревня и лес ----
    //
    // Тварей и жителей ставят их собственные спавнеры, как в игре;
    // проверяется, на чём каждый стоит.
    auto audit = [&](const char* what, world::ChunkManager& mgr, u64 seed,
                     const glm::vec3& at, bool withNpc) {
        ecs::Registry reg;
        mobs::Spawner sp;
        npc::NpcSpawner ns;
        world::DayCycle day;
        i32 mobs = 0, npcs = 0, never = 0, roof = 0, mobIndoors = 0, onTree = 0;
        for (i32 round = 0; round < 2; ++round) {
            day.reset(round == 0 ? 0.02f : 0.40f, 0);
            for (i32 i = 0; i < 240; ++i) {
                sp.update(mgr, nextTick(reg), sim::one({ ecs::Entity{}, at }), day, seed, 0.5f);
                if (withNpc) ns.update(mgr, reg, sim::one({ ecs::Entity{}, at }), seed, 0.5f);
            }
        }
        auto judge = [&](const glm::vec3& p, f32 h, bool isMob) {
            const SpawnFoot f = spawnFootAt(mgr, p, h);
            if (f.kind == world::Footing::Never) {
                ++never;
                if (f.below == world::TRUNK || f.below == world::LEAVES) ++onTree;
            }
            if (f.kind == world::Footing::Built && !f.covered) ++roof;
            if (isMob && f.kind == world::Footing::Built) ++mobIndoors;
        };
        auto& mp = reg.pool<mobs::MobTag>();
        for (usize i = 0; i < mp.size(); ++i) {
            const ecs::Entity e = mp.entityAt((u32)i);
            const auto* tag = mp.get(e);
            const auto* tf  = reg.get<ecs::Transform>(e);
            if (!tag || !tf) continue;
            ++mobs;
            judge(tf->position, mobs::mobRegistry().get(tag->id).bodyHeight, true);
        }
        auto& np = reg.pool<npc::NpcTag>();
        for (usize i = 0; i < np.size(); ++i) {
            const ecs::Entity e = np.entityAt((u32)i);
            const auto* tf = reg.get<ecs::Transform>(e);
            if (!tf) continue;
            ++npcs;
            judge(tf->position, 1.8f, false);
        }
        std::snprintf(m, sizeof(m),
                      "%s: тварей %d, жителей %d; без опоры %d (на дереве %d), "
                      "на кровле %d, тварей в постройках %d",
                      what, mobs, npcs, never, onTree, roof, mobIndoors);
        check(true, m);
        check(mobs > 0, "твари появились");
        if (withNpc) check(npcs > 0, "жители появились");
        check(never == 0, "никто не стоит на стволе, листве или в пустоте");
        check(roof == 0, "никто не стоит на кровле или стене под небом");
        check(mobIndoors == 0, "твари мира не рождаются в чужих домах");
    };

    {
        constexpr u64 SEED = 0xDEED16ull;
        world::ChunkManager wd(SEED, 2);
        world::VillageSite site{};
        for (i32 sz = -3; sz <= 3 && !site.exists; ++sz)
            for (i32 sx = -3; sx <= 3 && !site.exists; ++sx) {
                const auto v = world::villageAt(sx, sz, SEED, &wd.generator());
                if (v.exists) site = v;
            }
        check(site.exists, "деревня нашлась");
        // Чанки деревни ещё не построены — жители ждут: в непостроенном
        // мир читается твёрдым, и поставленных туда физика выталкивала
        // вверх (ролик: деревня в 200 блоках за дальностью прорисовки).
        if (site.exists) {
            ecs::Registry r0;
            npc::NpcSpawner n0;
            const glm::vec3 well{ (f32)site.center.x + 0.5f, (f32)site.center.y + 1.f,
                                  (f32)site.center.z + 0.5f };
            for (i32 i = 0; i < 8; ++i) n0.update(wd, nextTick(r0), sim::one({ ecs::Entity{}, well }), SEED, 0.5f);
            check(r0.pool<npc::NpcTag>().size() == 0,
                  "чанки деревни не построены — жителей нет: ждут, а не висят в непостроенном");
        }
        if (site.exists && loadAroundWell(wd, site))
            audit("деревня", wd, SEED,
                  { (f32)site.center.x + 0.5f, (f32)site.center.y + 1.f,
                    (f32)site.center.z + 0.5f }, true);
    }
    {
        // Густой лес: там стволы на каждом шагу.
        constexpr u64 SEED = 0xF0F0u;
        world::ChunkManager wd(SEED, 2);
        glm::ivec2 forest{ 0, 0 };
        bool found = false;
        for (i32 r = 0; r < 40 && !found; ++r)
            for (i32 a = -r; a <= r && !found; ++a)
                for (i32 b = -r; b <= r && !found; ++b) {
                    if (std::max(std::abs(a), std::abs(b)) != r) continue;
                    if (wd.generator().biomeAt(a * 64, b * 64) == world::Forest) {
                        forest = { a * 64, b * 64 };
                        found = true;
                    }
                }
        check(found, "лес нашёлся");
        if (found) {
            const glm::vec3 at{ (f32)forest.x + 0.5f,
                                (f32)wd.generator().surfaceHeight(forest.x, forest.y) + 1.f,
                                (f32)forest.y + 0.5f };
            bool ready = false;
            for (i32 i = 0; i < 900 * SLOW_BUILD && !ready; ++i) {
                wd.update(at);
                ready = wd.isReadyAt(forest.x, forest.y) && wd.pendingJobs() == 0;
                if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            check(ready, "лес построен");
            if (ready) audit("лес", wd, SEED, at, false);
        }
    }
}

// ------------------------------------------------------------
// Переходы: покой, шаг, бег, прыжок, падение, приземление.
//
// Анимация знала ровно два положения — покой и шаг — и смешивала их
// по скорости. Прыжка, падения и приземления не было вовсе, поэтому
// существо падало с обрыва, перебирая ногами по воздуху.
// ------------------------------------------------------------
void testLocomotionStatesAndTransitions() {
    group("переходы: шаг, бег, полёт, посадка");

    using State = ecs::Locomotion::State;
    const f32 dt = 1.f / 60.f;

    // ---- Состояние выбирается скоростью и опорой ----
    {
        ecs::Locomotion lo{};
        anim::advanceLocomotion(lo, 0.f, 0.f, true, dt);
        check(lo.state == State::Idle, "стоит — покой");

        anim::advanceLocomotion(lo, 0.3f, 0.f, true, dt);
        check(lo.state == State::Walk, "медленно — шаг");

        anim::advanceLocomotion(lo, 0.95f, 0.f, true, dt);
        check(lo.state == State::Run, "быстро — бег");

        anim::advanceLocomotion(lo, 0.5f, 4.f, false, dt);
        check(lo.state == State::Jump, "оторвался вверх — прыжок");

        anim::advanceLocomotion(lo, 0.5f, -6.f, false, dt);
        check(lo.state == State::Fall, "летит вниз — падение");

        anim::advanceLocomotion(lo, 0.5f, 0.f, true, dt);
        check(lo.state == State::Land, "коснулся земли — приземление");
    }

    // ---- Опора не угадывается по вертикальной скорости ----
    //
    // В верхней точке прыжка она нулевая. Существо, которое в этот
    // миг считает себя стоящим, на мгновение встаёт в позу покоя
    // прямо в воздухе.
    {
        ecs::Locomotion lo{};
        anim::advanceLocomotion(lo, 0.f, 0.f, false, dt);
        check(lo.state == State::Fall || lo.state == State::Jump,
              "в высшей точке прыжка существо всё ещё в воздухе");
    }

    // ---- Переход не мгновенный ----
    {
        ecs::Locomotion lo{};
        anim::advanceLocomotion(lo, 0.f, -5.f, false, dt);
        const f32 afterOne = lo.air;
        check(afterOne > 0.f && afterOne < 1.f,
              "воздушная поза нарастает, а не включается кадром");

        for (int i = 0; i < 60; ++i)
            anim::advanceLocomotion(lo, 0.f, -5.f, false, dt);
        check(lo.air > 0.99f, "и за время перехода доходит до полной");

        // Вернулись на землю — гаснет так же плавно.
        anim::advanceLocomotion(lo, 0.f, 0.f, true, dt);
        const f32 first = lo.air;
        check(first < 1.f && first > 0.f, "и гаснет не мгновенно");
    }

    // ---- Приземление проходит само ----
    {
        ecs::Locomotion lo{};
        for (int i = 0; i < 10; ++i)
            anim::advanceLocomotion(lo, 0.f, -8.f, false, dt);
        anim::advanceLocomotion(lo, 0.f, 0.f, true, dt);
        check(lo.state == State::Land, "сел");
        check(lo.land > 0.5f, "и присед глубок в момент касания");

        f32 prev = lo.land;
        bool monotone = true, easing = true;
        for (int i = 0; i < 40; ++i) {
            anim::advanceLocomotion(lo, 0.f, 0.f, true, dt);
            if (lo.land > prev + 1e-5f) monotone = false;
            // Мало «не растёт»: присед обязан РАСПРЯМЛЯТЬСЯ каждый
            // кадр. Ступенька — тот же рывок, только отложенный: она
            // проходит проверку на монотонность и всё равно щёлкает.
            if (prev > 0.02f && lo.land > prev - 1e-6f) easing = false;
            prev = lo.land;
        }
        check(monotone, "присед обратно не проваливается");
        check(easing, "и распрямляется плавно, а не ступенькой");
        check(lo.land < 0.01f, "и проходит сам");
        check(lo.state == State::Idle, "после чего существо снова стоит");
    }

    // ---- Позы действительно разные ----
    {
        const entity::Rig& rig = player::rig();

        auto poseOf = [&](const anim::AnimState& st) {
            entity::Pose p;
            anim::poseFor(rig, p, st);
            return p;
        };
        auto differ = [&](const entity::Pose& a, const entity::Pose& b) {
            f32 worst = 0.f;
            for (u8 i = 0; i < rig.count; ++i)
                for (int k = 0; k < 3; ++k)
                    worst = std::max(worst, std::fabs(a.euler[i][k] - b.euler[i][k]));
            return worst;
        };

        anim::AnimState walk;  walk.phase = 1.2f; walk.speedNorm = 0.35f;
        anim::AnimState run;   run.phase  = 1.2f; run.speedNorm  = 1.0f;
        anim::AnimState fall;  fall.phase = 1.2f; fall.speedNorm = 0.35f;
        fall.air = 1.f; fall.rise = -1.f;
        anim::AnimState jump = fall; jump.rise = 1.f;
        anim::AnimState land;  land.phase = 1.2f; land.speedNorm = 0.f;
        land.land = 1.f;

        check(differ(poseOf(walk), poseOf(run)) > 0.05f,
              "бег отличается от шага не только частотой");
        check(differ(poseOf(walk), poseOf(fall)) > 0.2f,
              "в падении поза своя, а не продолжение шага");
        check(differ(poseOf(jump), poseOf(fall)) > 0.2f,
              "взлетая ноги поджаты, падая — вытянуты");
        check(differ(poseOf(land), poseOf(walk)) > 0.2f,
              "приземление — отдельная поза");

        // Наклон корпуса на бегу — это то, чем бег и отличается.
        {
            f32 torsoWalk = 0.f, torsoRun = 0.f;
            const entity::Pose w = poseOf(walk), r = poseOf(run);
            for (u8 i = 0; i < rig.count; ++i)
                if (rig.parts[i].role == entity::PartRole::Torso) {
                    torsoWalk = w.euler[i].x; torsoRun = r.euler[i].x;
                }
            check(torsoRun > torsoWalk + 0.05f, "на бегу корпус наклонён вперёд");
        }
    }
}

// ------------------------------------------------------------
// Селяне отличаются друг от друга.
//
// Раньше все жители деревни были побайтово одинаковы: оснастка
// строилась одна на вид, и шесть селян отличались только
// координатами. Деревня выглядела складом одинаковых кукол.
// ------------------------------------------------------------
void testNpcsVaryBetweenIndividuals() {
    group("NPC: облик особи, а не вида");

    auto measure = [](const entity::Rig& r) {
        entity::ResolvedPart p[entity::MAX_PARTS];
        const u8 n = entity::resolve(r, r.rest, glm::vec3(0.f), 0.f,
                                     p, entity::MAX_PARTS);
        f32 top = 0.f, wide = 0.f;
        u32 shirt = 0, skin = 0;
        u8 w = 0;
        for (u8 i = 0; i < r.count && w < n; ++i) {
            if (!r.parts[i].visible) continue;
            top  = std::max(top, p[w].center.y + p[w].size.y * 0.5f);
            wide = std::max(wide, p[w].size.x);
            if (r.parts[i].role == entity::PartRole::Torso) shirt = p[w].color;
            if (r.parts[i].role == entity::PartRole::Head)  skin  = p[w].color;
            ++w;
        }
        struct R { f32 top, wide; u32 shirt, skin; };
        return R{ top, wide, shirt, skin };
    };

    // ---- Облики действительно разные ----
    {
        std::set<u32> shirts, skins;
        std::set<int> heights;
        for (u32 v = 0; v < npc::NPC_VARIANTS; ++v) {
            // Семя подбираем так, чтобы попасть в каждый облик.
            u32 seed = 0;
            for (u32 t = 0; t < 100000u; ++t)
                if (npc::variantOf(t) == (u8)v) { seed = t; break; }
            const auto m = measure(npc::rigFor(npc::NPC_VILLAGER, seed));
            shirts.insert(m.shirt);
            skins.insert(m.skin);
            heights.insert((int)std::lround(m.top / render::MODEL_VOXEL));
        }
        // Рост — целое число вокселей модели: ±8% от 1.75 — это девять
        // ступеней решётки, и шестнадцать обликов делят их между собой.
        char m2[120];
        std::snprintf(m2, sizeof(m2), "обликов разного роста %zu из %u",
                      heights.size(), (unsigned)npc::NPC_VARIANTS);
        check(heights.size() >= 6, m2);
        check(shirts.size() >= 8, "и своего оттенка рубахи");
        check(skins.size() >= 4, "оттенков кожи несколько");
    }

    // ---- Но все они остаются селянами ----
    //
    // Вариация меняет ОСОБЬ, а не вид: если рост гуляет вдвое, а
    // рубаха перекрашивается в произвольный цвет, роль перестаёт
    // читаться и деревня превращается в балаган.
    {
        const auto& def = npc::npcRegistry().get(npc::NPC_VILLAGER);
        int tooTall = 0, tooOff = 0;
        for (u32 seed = 0; seed < 400u; ++seed) {
            const auto m = measure(npc::rigFor(npc::NPC_VILLAGER, seed));
            if (std::fabs(m.top - def.bodyHeight) > def.bodyHeight * 0.10f)
                ++tooTall;

            // Оттенок рубахи гуляет по яркости, но не по тону.
            const auto ch = [](u32 c, int sh) { return (f32)((c >> sh) & 0xFF); };
            const f32 r0 = ch(def.bodyColor, 24), g0 = ch(def.bodyColor, 16);
            const f32 r1 = ch(m.shirt, 24),       g1 = ch(m.shirt, 16);
            if (r0 > 1.f && g0 > 1.f && r1 > 1.f && g1 > 1.f) {
                const f32 ratio = (r1 / g1) / (r0 / g0);
                if (ratio < 0.9f || ratio > 1.1f) ++tooOff;
            }
        }
        check(tooTall == 0, "рост всех обликов держится в пределах десятой");
        check(tooOff == 0, "и тон рубахи остаётся тоном своей роли");
    }

    // ---- Облик устойчив ----
    //
    // Он берётся из постоянного ключа NPC. Если бы одно и то же семя
    // давало разный облик, селянин менялся бы в лице при каждой
    // перезагрузке чанка.
    {
        const auto a = measure(npc::rigFor(npc::NPC_VILLAGER, 12345u));
        const auto b = measure(npc::rigFor(npc::NPC_VILLAGER, 12345u));
        check(a.top == b.top && a.shirt == b.shirt && a.skin == b.skin,
              "одно семя — один и тот же облик");
    }

    // ---- Шаг соразмерен ногам особи ----
    //
    // Низкий селянин с длинным шагом скользил бы ногами точно так же,
    // как раньше скользили все.
    {
        f32 minS = 1e9f, maxS = 0.f;
        int mismatched = 0;
        for (u32 seed = 0; seed < 200u; ++seed) {
            const entity::Rig& r = npc::rigFor(npc::NPC_VILLAGER, seed);
            minS = std::min(minS, r.strideLength);
            maxS = std::max(maxS, r.strideLength);
            const auto m = measure(r);
            // Выше — значит и шаг длиннее: связь обязана быть.
            if (r.strideLength <= 0.f || m.top <= 0.f) ++mismatched;
        }
        check(mismatched == 0, "у каждого облика шаг положителен");
        check(maxS > minS * 1.02f, "и у разных обликов он разный");
    }
}

// ------------------------------------------------------------
// Звери отличаются друг от друга, а не только цветом коробки.
//
// Плоское описание вида давало девять зашитых слотов: тело, голова,
// четыре ноги, хвост, две руки. Ни уха, ни морды, ни рога выразить в
// нём было нельзя — поэтому овца и волк были двумя коробками на
// четырёх ногах, отличавшимися оттенком серого.
// ------------------------------------------------------------
void testBeastsHaveCharacter() {
    group("звери: приметы вида, а не оттенок серого");

    auto hasRole = [](const entity::Rig& r, entity::PartRole role) {
        for (u8 i = 0; i < r.count; ++i)
            if (r.parts[i].role == role) return true;
        return false;
    };
    auto countRole = [](const entity::Rig& r, entity::PartRole role) {
        int n = 0;
        for (u8 i = 0; i < r.count; ++i)
            if (r.parts[i].role == role) ++n;
        return n;
    };

    const entity::Rig& sheep   = mobs::rigFor(mobs::MOB_SHEEP);
    const entity::Rig& cow     = mobs::rigFor(mobs::MOB_COW);
    const entity::Rig& wolf    = mobs::rigFor(mobs::MOB_WOLF);
    const entity::Rig& chicken = mobs::rigFor(mobs::MOB_CHICKEN);

    // ---- Приметы на месте ----
    check(countRole(sheep, entity::PartRole::Ear) == 2, "у овцы два уха");
    check(countRole(wolf,  entity::PartRole::Ear) == 2, "у волка два уха");
    check(countRole(cow,   entity::PartRole::Horn) == 2, "у коровы два рога");
    check(hasRole(sheep, entity::PartRole::Snout), "у овцы есть морда");
    check(hasRole(wolf,  entity::PartRole::Snout), "у волка есть морда");
    check(hasRole(chicken, entity::PartRole::Snout), "у курицы есть клюв");
    check(hasRole(wolf, entity::PartRole::Tail), "у волка есть хвост");

    check(!hasRole(sheep, entity::PartRole::Horn), "а у овцы рогов нет");
    check(!hasRole(chicken, entity::PartRole::Ear), "и у курицы ушей нет");

    // ---- Уши висят или торчат — и это разные звери ----
    //
    // Направление уха задано позой ПОКОЯ, а не отдельной коробкой:
    // иначе оно не качалось бы вместе с головой на бегу.
    {
        f32 sheepEar = 0.f, wolfEar = 0.f;
        for (u8 i = 0; i < sheep.count; ++i)
            if (sheep.parts[i].role == entity::PartRole::Ear)
                sheepEar = sheep.rest.euler[i].x;
        for (u8 i = 0; i < wolf.count; ++i)
            if (wolf.parts[i].role == entity::PartRole::Ear)
                wolfEar = wolf.rest.euler[i].x;
        check(sheepEar < -0.3f, "у овцы уши висят");
        check(wolfEar > 0.1f, "а у волка торчат");
    }

    // ---- Курица — птица: одна пара ног ----
    {
        int legs = countRole(chicken, entity::PartRole::UpperLegFR)
                 + countRole(chicken, entity::PartRole::UpperLegFL)
                 + countRole(chicken, entity::PartRole::UpperLegBR)
                 + countRole(chicken, entity::PartRole::UpperLegBL);
        check(legs == 2, "у курицы две ноги");
        int wolfLegs = countRole(wolf, entity::PartRole::UpperLegFR)
                     + countRole(wolf, entity::PartRole::UpperLegFL)
                     + countRole(wolf, entity::PartRole::UpperLegBR)
                     + countRole(wolf, entity::PartRole::UpperLegBL);
        check(wolfLegs == 4, "а у волка четыре");
    }

    // ---- Силуэты разные ----
    //
    // Волк длинный и низкий, овца короткая и плотная. Если отношение
    // длины к высоте у них совпадёт, порода перестанет читаться.
    {
        auto extent = [](const entity::Rig& r, int axis) {
            entity::ResolvedPart p[entity::MAX_PARTS];
            const u8 n = entity::resolve(r, r.rest, glm::vec3(0.f), 0.f,
                                         p, entity::MAX_PARTS);
            f32 lo = 0.f, hi = 0.f;
            for (u8 i = 0; i < n; ++i) {
                const f32 c = p[i].center[axis], h = p[i].size[axis] * 0.5f;
                if (i == 0) { lo = c - h; hi = c + h; }
                else { lo = std::min(lo, c - h); hi = std::max(hi, c + h); }
            }
            return hi - lo;
        };
        const f32 wolfRatio  = extent(wolf, 2)  / std::max(0.01f, extent(wolf, 1));
        const f32 sheepRatio = extent(sheep, 2) / std::max(0.01f, extent(sheep, 1));
        check(wolfRatio > sheepRatio * 1.15f,
              "волк длиннее относительно роста, чем овца");
    }

    // ---- Примета качается СВОИМ суставом ----
    //
    // Ухо — ребёнок головы, и на бегу оно поедет вместе с ней, даже
    // если собственного движения у него нет вовсе. Поэтому сравнивать
    // надо не с покоем, а с той же позой, где обнулён угол самого
    // уха: разница и есть вклад его сустава.
    {
        anim::AnimState run;
        run.phase = 1.1f; run.speedNorm = 1.f;
        entity::Pose moving;
        anim::poseFor(wolf, moving, run);

        int earOwn = 0, tailOwn = 0;
        for (u8 i = 0; i < wolf.count; ++i) {
            const entity::PartRole r = wolf.parts[i].role;
            const bool ear  = (r == entity::PartRole::Ear);
            const bool tail = (r == entity::PartRole::Tail);
            if (!ear && !tail) continue;

            entity::Pose frozen = moving;
            frozen.euler[i] = wolf.rest.euler[i];   // сустав не двигается

            entity::ResolvedPart a[entity::MAX_PARTS], b[entity::MAX_PARTS];
            const u8 n = entity::resolve(wolf, moving, glm::vec3(0.f), 0.f,
                                         a, entity::MAX_PARTS);
            entity::resolve(wolf, frozen, glm::vec3(0.f), 0.f,
                            b, entity::MAX_PARTS);
            u8 w = 0;
            for (u8 j = 0; j < i; ++j) if (wolf.parts[j].visible) ++w;
            if (w >= n) continue;

            if (glm::length(a[w].center - b[w].center) > 1e-3f) {
                if (ear) ++earOwn; else ++tailOwn;
            }
        }
        check(earOwn > 0, "на бегу ухо мотает собственным суставом");
        check(tailOwn > 0, "и хвост качается своим");
    }

    // ---- Поза покоя переживает анимацию ----
    //
    // Висячее ухо задано наклоном сустава в позе покоя. Если анимация
    // кладётся ВМЕСТО неё, а не поверх, овца на первом же шаге
    // вскидывает уши торчком — и перестаёт быть овцой.
    //
    // Смотрим, куда ухо показывает: местное +Y, повёрнутое суставом.
    // Его составляющая по Z отрицательна у висячего уха и
    // положительна у торчащего.
    {
        auto earTilt = [](const entity::Rig& r, const entity::Pose& pose) {
            entity::ResolvedPart p[entity::MAX_PARTS];
            const u8 n = entity::resolve(r, pose, glm::vec3(0.f), 0.f,
                                         p, entity::MAX_PARTS);
            u8 w = 0;
            for (u8 i = 0; i < r.count && w < n; ++i) {
                if (!r.parts[i].visible) continue;
                if (r.parts[i].role == entity::PartRole::Ear)
                    return (p[w].rot * glm::vec3(0.f, 1.f, 0.f)).z;
                ++w;
            }
            return 0.f;
        };

        check(earTilt(sheep, sheep.rest) < -0.5f, "стоя у овцы ухо свисает назад");
        check(earTilt(wolf,  wolf.rest)  >  0.1f, "а у волка смотрит вперёд");

        int sheepUp = 0;
        for (int k = 0; k < 16; ++k) {
            anim::AnimState st;
            st.phase = (f32)k * 0.4f; st.speedNorm = 1.f;
            entity::Pose pose;
            anim::poseFor(sheep, pose, st);
            if (earTilt(sheep, pose) > -0.3f) ++sheepUp;
        }
        check(sheepUp == 0, "и на бегу овца ушей торчком не вскидывает");
    }

    // ---- Стоя зверь хвостом в такт шагу не машет ----
    {
        entity::Pose standing;
        anim::walkPose(wolf, standing, 2.2f, 0.f);
        f32 worst = 0.f;
        for (u8 i = 0; i < wolf.count; ++i)
            for (int k = 0; k < 3; ++k)
                worst = std::max(worst, std::fabs(standing.euler[i][k]));
        check(worst < 1e-4f, "на нулевой скорости ходьба не даёт ничего");
    }
}

// ------------------------------------------------------------
// Фаза шага идёт путём, а не временем.
//
// Раньше её двигали строчки `walkPhase += dt * 9.f`, разные на каждое
// состояние ИИ: в покое 2, в ходьбе 6, в погоне 9. Скорость и длина
// шага при этом не связаны ничем, поэтому ноги скользят по земле — и
// «правильного» множителя не существует: он верен ровно для одной
// скорости.
// ------------------------------------------------------------
void testGaitPhaseFollowsDistance() {
    group("походка: фаза идёт путём, а не временем");

    // ---- 1. Один шаг на длину шага, какой бы ни была скорость ----
    //
    // Это и есть определение «нога не скользит»: за путь в stride
    // модель обязана проделать ровно один цикл.
    {
        constexpr f32 TAU = 6.28318530718f;
        int bad = 0;
        for (const f32 speed : { 0.5f, 2.f, 4.5f, 7.5f, 12.f }) {
            ecs::Gait g{};
            g.stride = 1.6f;
            // Шаг по времени подбираем так, чтобы за 240 кадров
            // пройти РОВНО одну длину шага: округление числа кадров
            // само по себе дало бы расхождение и проверяло бы его, а
            // не формулу.
            const int steps = 240;
            const f32 dt = g.stride / (speed * (f32)steps);
            for (int i = 0; i < steps; ++i)
                anim::advanceGait(g, glm::vec3(0.f, 0.f, speed), dt);

            // Фаза приведена к [0, TAU), поэтому полный цикл читается
            // как возврат к началу.
            const f32 off = std::min(g.phase, TAU - g.phase);
            if (off > 0.05f) ++bad;
        }
        check(bad == 0, "за длину шага — ровно один цикл, на любой скорости");
    }

    // ---- 2. Вдвое быстрее — вдвое чаще, а не шире ----
    {
        ecs::Gait slow{}, fast{};
        slow.stride = fast.stride = 1.6f;
        const f32 dt = 1.f / 60.f;
        for (int i = 0; i < 60; ++i) {
            anim::advanceGait(slow, glm::vec3(0, 0, 2.f), dt);
            anim::advanceGait(fast, glm::vec3(0, 0, 4.f), dt);
        }
        // Фаза свёрнута, поэтому сравниваем накопленный путь напрямую:
        // два метра против четырёх за ту же секунду.
        ecs::Gait s2{}, f2{};
        s2.stride = f2.stride = 1000.f;   // достаточно, чтобы не свернулась
        for (int i = 0; i < 60; ++i) {
            anim::advanceGait(s2, glm::vec3(0, 0, 2.f), dt);
            anim::advanceGait(f2, glm::vec3(0, 0, 4.f), dt);
        }
        check(std::fabs(f2.phase - 2.f * s2.phase) < 1e-3f,
              "вдвое быстрее — вдвое больше циклов");
    }

    // ---- 3. Длинная нога — редкий шаг ----
    {
        ecs::Gait shortLeg{}, longLeg{};
        shortLeg.stride = 1000.f;
        longLeg.stride  = 2000.f;
        const f32 dt = 1.f / 60.f;
        for (int i = 0; i < 60; ++i) {
            anim::advanceGait(shortLeg, glm::vec3(0, 0, 3.f), dt);
            anim::advanceGait(longLeg,  glm::vec3(0, 0, 3.f), dt);
        }
        check(longLeg.phase < shortLeg.phase - 1e-4f,
              "при том же пути длинноногий делает меньше шагов");
    }

    // ---- 4. На месте фаза замирает, а не сбрасывается ----
    {
        ecs::Gait g{};
        g.stride = 1.6f;
        for (int i = 0; i < 30; ++i)
            anim::advanceGait(g, glm::vec3(0, 0, 3.f), 1.f / 60.f);
        const f32 walked = g.phase;
        check(walked > 0.1f, "на ходу фаза растёт");

        for (int i = 0; i < 120; ++i)
            anim::advanceGait(g, glm::vec3(0.f), 1.f / 60.f);
        check(std::fabs(g.phase - walked) < 1e-6f,
              "встал — фаза замерла там, где была, а не обнулилась");

        // Дрожание скорости тоже не должно двигать ноги.
        for (int i = 0; i < 120; ++i)
            anim::advanceGait(g, glm::vec3((i % 2 ? 0.01f : -0.01f), 0.f, 0.f),
                              1.f / 60.f);
        check(std::fabs(g.phase - walked) < 1e-6f,
              "и от дрожания скорости не дёргается");
    }

    // ---- 5. Падение с высоты не считается шагом ----
    {
        ecs::Gait g{};
        g.stride = 1.6f;
        for (int i = 0; i < 120; ++i)
            anim::advanceGait(g, glm::vec3(0.f, -20.f, 0.f), 1.f / 60.f);
        check(g.phase == 0.f, "вертикальная скорость шагов не делает");
    }

    // ---- 6. Фаза не растёт неограниченно ----
    //
    // За час игры она иначе доходит до величин, на которых синус
    // теряет точность, и походка начинает дёргаться.
    {
        ecs::Gait g{};
        g.stride = 1.6f;
        for (int i = 0; i < 20000; ++i)
            anim::advanceGait(g, glm::vec3(0, 0, 8.f), 1.f / 60.f);
        check(g.phase >= 0.f && g.phase < 6.2832f,
              "фаза остаётся в пределах одного оборота");
    }

    // ---- 7. Длина шага берётся из оснастки ----
    {
        int bad = 0;
        f32 minStride = 1e9f, maxStride = 0.f;
        for (u16 id = 1; id < mobs::MOB_COUNT; ++id) {
            const entity::Rig& rg = mobs::rigFor(id);
            if (rg.count == 0) continue;
            if (!(rg.strideLength > 0.05f)) ++bad;
            minStride = std::min(minStride, rg.strideLength);
            maxStride = std::max(maxStride, rg.strideLength);
        }
        check(bad == 0, "у каждого вида длина шага положительна");
        // У курицы и у коровы ноги разной длины — значит и шаг разный.
        check(maxStride > minStride * 1.5f,
              "коротконогим и длинноногим шаг задан разный");
    }

    // ---- 8. Пятится — шаг назад ----
    // Лучник уходит от цели лицом к ней (ecs::Facing::faceSet): ноги
    // ступают назад, а не шагают вперёд, скользя по земле (находка
    // проверяющего PR #184).
    {
        ecs::Gait back{};
        back.stride = 1000.f;
        back.phase  = 1.f;
        for (int i = 0; i < 60; ++i) anim::advanceGait(back, glm::vec3(0, 0, 2.f), 1.f / 60.f, true);
        check(back.phase < 1.f && back.phase > 0.9f, "шаг назад — фаза назад, на тот же путь");
        ecs::Gait wrap{};
        wrap.stride = 1.6f;
        anim::advanceGait(wrap, glm::vec3(0, 0, 2.f), 1.f / 60.f, true);
        check(wrap.phase > 0.f && wrap.phase < 6.2832f, "и назад фаза остаётся в пределах оборота");

        ecs::Registry reg;
        const ecs::Entity e = reg.create();
        ecs::Facing fc{};
        fc.faceSet = true;
        fc.faceYaw = 0.f;            // смотрит на +z — на цель
        reg.add(e, fc);
        ecs::Velocity v{};
        v.linear = glm::vec3(0.f, 0.f, -2.f);   // идёт на -z — от неё
        reg.add(e, v);
        ecs::Gait g{};
        g.stride = 1000.f;
        g.phase  = 1.f;
        reg.add(e, g);
        for (int i = 0; i < 30; ++i) entity::advanceBodies(reg, 1.f / 60.f);
        check(reg.get<ecs::Gait>(e)->phase < 1.f, "пятится лицом к цели — ноги ступают назад");
    }
}

// ------------------------------------------------------------
// Походка соответствует анатомии.
// ------------------------------------------------------------
void testGaitMatchesAnatomy() {
    group("походка: диагональные пары и сгиб колена");

    // Четвероногое шагает ДИАГОНАЛЬНЫМИ парами: правая передняя с
    // левой задней. Иначе получается иноходь и существо
    // переваливается боком.
    check(anim::limbPhaseSign(entity::PartRole::UpperLegFR) ==
          anim::limbPhaseSign(entity::PartRole::UpperLegBL),
          "правая передняя идёт с левой задней");
    check(anim::limbPhaseSign(entity::PartRole::UpperLegFL) ==
          anim::limbPhaseSign(entity::PartRole::UpperLegBR),
          "левая передняя — с правой задней");
    check(anim::limbPhaseSign(entity::PartRole::UpperLegFR) !=
          anim::limbPhaseSign(entity::PartRole::UpperLegFL),
          "а передние между собой — врозь");

    // Голень и бедро одной ноги идут в одной фазе.
    check(anim::limbPhaseSign(entity::PartRole::UpperLegFR) ==
          anim::limbPhaseSign(entity::PartRole::LowerLegFR),
          "голень следует за своим бедром");

    const entity::Rig& rig = mobs::rigFor(1);
    if (rig.count == 0) return;

    // На нулевой скорости конечности неподвижны: иначе существо
    // «идёт» стоя на месте.
    {
        entity::Pose p;
        anim::walkPose(rig, p, 1.3f, 0.f);
        f32 maxAngle = 0.f;
        for (u8 i = 0; i < rig.count; ++i)
            for (int k = 0; k < 3; ++k)
                maxAngle = std::max(maxAngle, std::fabs(p.euler[i][k]));
        check(maxAngle < 1e-4f, "при нулевой скорости конечности неподвижны");
    }

    // Амплитуда растёт со скоростью.
    {
        entity::Pose slow, fast;
        anim::walkPose(rig, slow, 1.3f, 0.3f);
        anim::walkPose(rig, fast, 1.3f, 1.0f);
        f32 sMax = 0.f, fMax = 0.f;
        for (u8 i = 0; i < rig.count; ++i) {
            sMax = std::max(sMax, std::fabs(slow.euler[i].x));
            fMax = std::max(fMax, std::fabs(fast.euler[i].x));
        }
        check(fMax > sMax + 0.05f, "шире шаг на большей скорости");
    }

    // Колено гнётся только в одну сторону, и сторона эта — своя у
    // передних ног и у задних.
    //
    // Проверяем ГЕОМЕТРИЮ, а не знак угла. Прежняя проверка требовала
    // «угол по X не положительный» — и пропускала ровно ту ошибку, от
    // которой сторожила: с отрицательным углом голень уезжает в +Z,
    // то есть колено выгибается ВПЕРЁД. Сторожить надо положение
    // голени относительно колена.
    {
        int wrongWay = 0, moved = 0;
        for (int k = 0; k < 24; ++k) {
            entity::Pose full;
            anim::walkPose(rig, full, (f32)k * 0.26f, 1.f);

            for (u8 i = 0; i < rig.count; ++i) {
                const entity::PartRole r = rig.parts[i].role;
                if (!anim::isLowerLimb(r)) continue;

                // Берём ОДИН сустав: иначе к смещению голени
                // примешивается качание бедра, и сторона сгиба
                // перестаёт читаться.
                entity::Pose only;
                only.euler[i] = full.euler[i];

                entity::Pose rest;
                entity::ResolvedPart bent[entity::MAX_PARTS];
                entity::ResolvedPart straight[entity::MAX_PARTS];
                const u8 n = entity::resolve(rig, only, glm::vec3(0.f), 0.f,
                                             bent, entity::MAX_PARTS);
                entity::resolve(rig, rest, glm::vec3(0.f), 0.f,
                                straight, entity::MAX_PARTS);
                u8 w = 0;
                for (u8 j = 0; j < i; ++j)
                    if (rig.parts[j].visible) ++w;
                if (w >= n) continue;

                // Сравниваем с той же голенью в РАСПРЯМЛЁННОЙ ноге.
                // Просто z коробки не годится: он в основном говорит,
                // передняя это нога или задняя, а не куда согнулось
                // колено.
                const f32 dz = bent[w].center.z - straight[w].center.z;
                if (std::fabs(dz) > 1e-4f) ++moved;

                // Сторона сгиба названа ЗДЕСЬ, а не взята из
                // kneeBendSign: иначе проверка сверяет функцию с самой
                // собой и молча принимает любой её знак.
                //   передняя нога складывается назад, в -Z;
                //   задняя  — вперёд, в +Z.
                const bool rear = (r == entity::PartRole::LowerLegBL ||
                                   r == entity::PartRole::LowerLegBR);
                const f32 want = rear ? 1.f : -1.f;
                if (dz * want < -1e-4f) ++wrongWay;
            }
        }
        check(moved > 0, "колено вообще сгибается");
        check(wrongWay == 0, "и складывается в свою сторону: "
                             "передние назад, задние вперёд");
    }
}


namespace {

// Прежний A* (до аудита AA-готовности, PERF-001) — эталон: новый — та же
// очередь, одна таблица клеток вместо трёх и столбец, прочитанный раз, —
// обязан давать тот же путь клетка в клетку и тот же ответ «стоять ли».
namespace refpath {

bool refColumnFree(world::VoxelReader& rd, i32 x, i32 z, i32 yBase, f32 bodyHeight) {
    const i32 yTop = yBase + (i32)std::ceil(bodyHeight);
    for (i32 y = yBase; y < yTop; ++y)
        if (world::blocks().isSolid(rd.at(x, y, z))) return false;
    return true;
}

bool refStandable(world::VoxelReader& rd, i32 x, i32 y, i32 z, const world::ai::MoveParams& mp) {
    if (y < 1 || y >= world::CHUNK_SIZE_Y - 2) return false;
    if (!refColumnFree(rd, x, z, y, mp.bodyHeight)) return false;
    const i32 yTop = y + (i32)std::ceil(mp.bodyHeight);
    for (i32 yy = y; yy < yTop; ++yy)
        if (world::blocks().get(rd.at(x, yy, z)).liquid == world::Liquid::Lava) return false;
    if (world::blocks().isSolid(rd.at(x, y - 1, z))) return true;
    if (mp.allowWater && world::blocks().get(rd.at(x, y - 1, z)).liquid == world::Liquid::Water) return true;
    return false;
}

bool refCanStep(world::VoxelReader& rd, i32 x, i32 y, i32 z, i32 nx, i32 ny, i32 nz,
             const world::ai::MoveParams& mp, f32& stepCost) {
    const i32 dx = nx - x, dy = ny - y, dz = nz - z;
    if (dx == 0 && dz == 0 && dy == 0) return false;
    if (std::abs(dx) > 1 || std::abs(dz) > 1) return false;
    if (std::abs(dy) > 1) {
        if (dy > 0) return false;
        if (!mp.allowFall) return false;
    }
    if (!refStandable(rd, nx, ny, nz, mp)) return false;
    if (dy == 0) { stepCost = 1.0f; return true; }
    if (dy == 1) {
        if (!mp.allowJump) return false;
        if (!refColumnFree(rd, nx, nz, y + 1, mp.bodyHeight)) return false;
        stepCost = 1.6f;
        return true;
    }
    if (-dy > mp.maxFallDepth) return false;
    stepCost = 1.0f + (-dy) * 0.15f;
    return true;
}

u64 hashCell(i32 x, i32 y, i32 z) {
    u64 h = (u64)(u32)x * 0x9E3779B97F4A7C15ULL;
    h ^= (u64)(u32)y * 0xC4CEB9FE1A85EC53ULL;
    h ^= (u64)(u32)z * 0xFF51AFD7ED558CCDULL;
    h ^= h >> 33;
    return h;
}

struct Open { f32 g, f; glm::ivec3 pos; i32 selfIdx; };
struct OpenCmp { bool operator()(const Open& a, const Open& b) const { return a.f > b.f; } };

world::ai::PathResult findPath(world::VoxelWorld& world, const glm::ivec3& start, const glm::ivec3& goal,
                               const world::ai::MoveParams& mp, i32 maxIterations) {
    world::ai::PathResult out;
    if (start == goal) { out.ok = true; return out; }
    world::VoxelReader rd(world);
    std::unordered_map<u64, f32> gScore;
    std::unordered_map<u64, i32> parentIdx;
    std::unordered_set<u64> closedSet;
    std::vector<glm::ivec3> nodeStore;
    std::priority_queue<Open, std::vector<Open>, OpenCmp> open;
    auto heur = [](const glm::ivec3& a, const glm::ivec3& b) {
        return std::fabs((f32)(a.x - b.x)) + std::fabs((f32)(a.y - b.y)) * 1.2f + std::fabs((f32)(a.z - b.z));
    };
    nodeStore.push_back(start);
    const u64 hStart = hashCell(start.x, start.y, start.z);
    gScore[hStart] = 0.f;
    parentIdx[hStart] = -1;
    open.push({ 0.f, heur(start, goal), start, 0 });
    i32 iterations = 0;
    static constexpr i32 DX[4] = { 1, -1, 0, 0 };
    static constexpr i32 DZ[4] = { 0, 0, 1, -1 };
    while (!open.empty() && iterations < maxIterations) {
        ++iterations;
        const Open cur = open.top();
        open.pop();
        const u64 hCur = hashCell(cur.pos.x, cur.pos.y, cur.pos.z);
        if (closedSet.count(hCur)) continue;
        closedSet.insert(hCur);
        if (cur.pos == goal) {
            std::vector<glm::ivec3> rev;
            rev.push_back(cur.pos);
            u64 h = hCur;
            const usize limit = nodeStore.size() + 1;
            while (rev.size() <= limit) {
                auto it = parentIdx.find(h);
                if (it == parentIdx.end() || it->second < 0) break;
                const glm::ivec3 p = nodeStore[(usize)it->second];
                rev.push_back(p);
                h = hashCell(p.x, p.y, p.z);
            }
            std::reverse(rev.begin(), rev.end());
            out.waypoints = std::move(rev);
            out.length = cur.f;
            out.ok = true;
            return out;
        }
        const i32 cx = cur.pos.x, cy = cur.pos.y, cz = cur.pos.z;
        auto tryNeighbor = [&](i32 nx, i32 ny, i32 nz) {
            f32 stepCost;
            if (!refCanStep(rd, cx, cy, cz, nx, ny, nz, mp, stepCost)) return;
            const u64 hN = hashCell(nx, ny, nz);
            if (closedSet.count(hN)) return;
            const f32 tentative = gScore[hCur] + stepCost;
            auto it = gScore.find(hN);
            if (it != gScore.end() && tentative >= it->second) return;
            gScore[hN] = tentative;
            const i32 newIdx = (i32)nodeStore.size();
            nodeStore.push_back({ nx, ny, nz });
            parentIdx[hN] = cur.selfIdx;
            open.push({ tentative, tentative + heur({ nx, ny, nz }, goal), { nx, ny, nz }, newIdx });
        };
        for (int i = 0; i < 4; ++i) {
            const i32 nx = cx + DX[i], nz = cz + DZ[i];
            tryNeighbor(nx, cy, nz);
            tryNeighbor(nx, cy + 1, nz);
            for (i32 d = 1; d <= 3; ++d) tryNeighbor(nx, cy - d, nz);
        }
    }
    return out;
}

} // namespace refpath
} // namespace

// ------------------------------------------------------------
// Форма пути.
//
// A* хранил в узле собственный индекс, а записывал его как индекс
// родителя «предпоследнего добавленного» узла. Путь из-за этого
// собирался из чужой ветки поиска: восемь блоков превращались в
// четыре тысячи точек, моб шёл зигзагом, а сглаживание потом
// перебирало эти тысячи точек попарно с проверкой видимости.
//
// Ни один тест этого не ловил, потому что путь «находился». Ловит
// свойство: соседние точки пути обязаны быть соседними клетками.
// ------------------------------------------------------------
void testPathShape() {
    group("world::ai::findPath");

    world::blocks();
    jobs::gJobs.start(2);
    {
        world::ChunkManager mgr(31337, 2);
        // Ждём настоящий рельеф: без него весь мир — сплошной камень,
        // и путей не существует ни у правильного A*, ни у сломанного.
        bool ready = false;
        for (int i = 0; i < 500 * SLOW_BUILD && !ready; ++i) {
            mgr.update({ 8.f, 70.f, 8.f });
            ready = mgr.getVoxel(8, world::CHUNK_SIZE_Y - 1, 8) == world::AIR &&
                    mgr.getVoxel(8, 0, 8) == world::BEDROCK;
            if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        check(ready, "мир для поиска пути сгенерирован");

        if (ready) {
            // Концы пути ищутся, а не назначаются.
            //
            // Раньше стояли две прибитые колонки, (8,8) и (20,20), и
            // проверка держалась на том, что в этом мире по обеим
            // можно ходить. Достаточно вырасти дереву на одной из них
            // — и «путь не найден» означает не поломку поиска, а
            // ствол в точке назначения.
            auto standable = [&](i32 x, i32 y, i32 z) {
                return world::blocks().isSolid(mgr.getVoxel(x, y - 1, z)) &&
                       !world::blocks().isSolid(mgr.getVoxel(x, y, z)) &&
                       !world::blocks().isSolid(mgr.getVoxel(x, y + 1, z));
            };
            auto freeCell = [&](i32 x, i32 z, i32& outY) {
                const i32 s = mgr.generator().surfaceHeight(x, z);
                for (i32 dy = 0; dy <= 2; ++dy)
                    if (standable(x, s + dy, z)) { outY = s + dy; return true; }
                return false;
            };

            i32 sx = 0, sz = 0, sy = 0, gx = 0, gz = 0, gy = 0;
            bool haveStart = false, haveGoal = false;
            for (i32 d = 0; d <= 12 && !haveStart; ++d)
                if (freeCell(8 + d, 8, sy)) { sx = 8 + d; sz = 8; haveStart = true; }
            for (i32 d = 0; d <= 12 && !haveGoal; ++d)
                if (freeCell(20, 20 + d, gy)) { gx = 20; gz = 20 + d; haveGoal = true; }
            check(haveStart && haveGoal, "нашлись две проходимые клетки");
            if (!haveStart || !haveGoal) { jobs::gJobs.stop(); return; }

            world::ai::MoveParams mp;
            auto r = world::ai::findPath(mgr, { sx, sy, sz }, { gx, gy, gz }, mp, 2000);

            check(r.ok, "путь до точки в десятке блоков найден");
            if (r.ok && !r.waypoints.empty()) {
                check(r.waypoints.front() == glm::ivec3(sx, sy, sz),
                      "путь начинается в стартовой клетке");
                check(r.waypoints.back() == glm::ivec3(gx, gy, gz),
                      "путь заканчивается в целевой клетке");

                // Главное свойство: соседние точки — соседние клетки.
                bool adjacent = true;
                for (usize i = 1; i < r.waypoints.size(); ++i) {
                    const glm::ivec3 d = r.waypoints[i] - r.waypoints[i - 1];
                    const i32 stepXZ = std::abs(d.x) + std::abs(d.z);
                    if (stepXZ != 1) adjacent = false;          // ровно один шаг по горизонтали
                    if (d.y > 1 || d.y < -3) adjacent = false;  // прыжок на 1, падение до 3
                }
                check(adjacent, "соседние точки пути — соседние клетки");

                // Длина пути соразмерна расстоянию. Сломанная сборка
                // давала тысячи точек на дюжину блоков.
                check(r.waypoints.size() < 200,
                      "путь не разрастается в тысячи точек");
            }

            // Тот же путь, что у прежнего A* (PERF-001: одна таблица
            // клеток, столбец читается раз): клетка в клетку, с той же
            // длиной, и тот же отказ — у всех пар концов на рельефе, в
            // том числе недостижимых и упёршихся в предел итераций.
            world::VoxelReader rd(mgr);
            u32 pairs = 0, found = 0, cells = 0;
            bool samePath = true, sameStand = true;
            for (i32 a = 0; a < 6; ++a)
                for (i32 b = 0; b < 6; ++b) {
                    const i32 ax = 2 + a * 5, az = 3 + (a * 7) % 28;
                    const i32 bx = 4 + b * 5, bz = 30 - (b * 5) % 26;
                    // Концы — клетки, где стоят (ствол или вода на столбце —
                    // пары нет).
                    i32 ay = 0, by = 0;
                    if (!freeCell(ax, az, ay) || !freeCell(bx, bz, by)) continue;
                    const glm::ivec3 from{ ax, ay, az };
                    const glm::ivec3 to{ bx, by, bz };
                    for (const i32 budget : { 60, 2000 }) {
                        const auto got = world::ai::findPath(mgr, from, to, mp, budget);
                        const auto ref = refpath::findPath(mgr, from, to, mp, budget);
                        samePath = samePath && got.ok == ref.ok && got.length == ref.length &&
                                   got.waypoints == ref.waypoints;
                        found += got.ok ? 1u : 0u;
                        ++pairs;
                    }
                }
            for (i32 x = 0; x < 32; ++x)
                for (i32 z = 0; z < 32; ++z)
                    for (i32 y = mgr.generator().surfaceHeight(x, z) - 3;
                         y <= mgr.generator().surfaceHeight(x, z) + 4; ++y) {
                        sameStand = sameStand && world::ai::isStandable(rd, x, y, z, mp) ==
                                                     refpath::refStandable(rd, x, y, z, mp);
                        ++cells;
                    }
            char m[160];
            std::snprintf(m, sizeof(m), "путь — тот же, что у прежнего A*: пар %u, найдено %u; «стоять ли» — "
                          "то же в %u клетках", pairs, found, cells);
            check(samePath && sameStand && pairs >= 20 && found > 0, m);
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Архетипы особей (ROADMAP, «Уникальность мест и встреч», шаг 4).
//
// Две особи одного вида различаются поведением: осторожная держит
// дистанцию и отходит раненой, отчаянная бьётся до конца, засадная не
// бродит, робкое животное убегает. Архетип — из разрешённых виду, по
// ключу появления: то же появление — тот же архетип.
// ------------------------------------------------------------
void testMobArchetypes() {
    group("твари: архетипы особей — из разрешённых виду, по ключу появления");

    world::blocks();
    items::items();
    const mobs::MobRegistry& mr = mobs::mobRegistry();

    // ---- 1. Реестр ----
    check(mr.archetypeCount() >= 7, "архетипы прочитаны из mobs.toml");
    const mobs::Archetype& steady = mr.archetype(0);
    check(std::string(steady.key) == "steady" && steady.aggroMult == 1.f &&
          steady.fleeBelow == 0.30f && !steady.ambush && steady.leash == 0.f,
          "архетип 0 — «steady», без поправок: прежнее поведение вида");
    const u8 WARY = mr.archetypeByKey("wary"), RECKLESS = mr.archetypeByKey("reckless"),
             AMBUSH = mr.archetypeByKey("ambusher"), TIMID = mr.archetypeByKey("timid");
    check(WARY != 0xFF && RECKLESS != 0xFF && AMBUSH != 0xFF && TIMID != 0xFF,
          "осторожный, отчаянный, засадный и робкий — в реестре");

    // ---- 2. Выбор по ключу ----
    const mobs::MobDef& wolf = mr.get(mobs::MOB_WOLF);
    check(mobs::pickArchetype(wolf, 0) == 0, "без ключа появления — «steady»");
    std::map<u8, u32> seen;
    bool stable = true, allowed = true;
    for (u64 k = 1; k <= 4000; ++k) {
        const u64 id = content::creatureIdentity(0xA2C4u, k);
        const u8 a = mobs::pickArchetype(wolf, id);
        if (a != mobs::pickArchetype(wolf, id)) stable = false;
        bool in = false;
        for (u8 i = 0; i < wolf.archetypeCount; ++i) in = in || wolf.archetypes[i] == a;
        if (!in) allowed = false;
        ++seen[a];
    }
    check(stable, "тот же ключ — тот же архетип");
    check(allowed, "архетип — всегда из разрешённых виду");
    bool spread = seen.size() == wolf.archetypeCount;
    for (const auto& [a, n] : seen) spread = spread && n > 4000 / wolf.archetypeCount / 2;
    check(spread, "все разрешённые архетипы встречаются, ни один не теряется");
    check(mr.get(mobs::MOB_BOSS_WARDEN).archetypeCount == 0,
          "у боссов архетипов нет — у них свой профиль встречи (шаг 6)");

    // Ключ, дающий нужный архетип вида.
    auto identityFor = [&](const mobs::MobDef& d, u8 want) -> u64 {
        for (u64 k = 1; k < 100000; ++k) {
            const u64 id = content::creatureIdentity(0xA2C4u, k);
            if (mobs::pickArchetype(d, id) == want) return id;
        }
        return 0;
    };

    // ---- 3. Поведение на ровной площадке ----
    jobs::gJobs.start(2);
    constexpr u64 SEED = 0xA2C4u;
    world::ChunkManager world(SEED, 2);
    bool ready = false;
    for (int i = 0; i < 900 * SLOW_BUILD && !ready; ++i) {
        world.update({ 8.f, 70.f, 8.f });
        ready = world.isReadyAt(8, 8) && world.pendingJobs() == 0;
        if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    check(ready, "мир построен");
    if (!ready) { jobs::gJobs.stop(); return; }
    const i32 F = world.generator().surfaceHeight(8, 8) + 6;
    for (i32 z = -40; z <= 40; ++z)
        for (i32 x = -40; x <= 40; ++x) {
            world.setVoxel(x, F - 1, z, world::STONE);
            for (i32 y = F; y < F + 6; ++y) world.setVoxel(x, y, z, world::AIR);
        }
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
    const glm::vec3 dummyAt{ 8.5f, (f32)F, 8.5f };
    const f32 dt = 1.f / 60.f;
    char m[200];

    // Тварь заданного архетипа в `dist` блоках от чучела; сколько
    // секунд до первого урона (≤ 0 — не ударила за `secs`) и как близко
    // подходила в первые `holdSecs` секунд.
    struct Run { f32 hitAt = -1.f; f32 closestEarly = 1e9f; ecs::AIAgent::State last{}; };
    auto run = [&](u16 mob, u64 identity, f32 dist, f32 secs, f32 holdSecs, f32 healthFrac) {
        Run r;
        ecs::Registry reg;
        const ecs::Entity dummy = makeDummy(reg, dummyAt);
        const ecs::Entity w = mobs::spawnMob(world, reg, mob, dummyAt + glm::vec3(dist, 0.f, 0.f), identity);
        if (!w.valid()) return r;
        if (healthFrac < 1.f) reg.get<ecs::Health>(w)->current *= healthFrac;
        auto* dh = reg.get<ecs::Health>(dummy);
        for (int i = 0; i < (int)(secs * 60.f); ++i) {
            auto* dtf = reg.get<ecs::Transform>(dummy);
            mobs::updateMobs(world, reg, sim::one({ dummy, dtf->position }), dt);
            combat::tickStatuses(reg, dt);
            const f32 t = (f32)i * dt;
            if (t < holdSecs)
                r.closestEarly = std::min(r.closestEarly,
                                          glm::length(reg.get<ecs::Transform>(w)->position - dtf->position));
            if (r.hitAt < 0.f && dh->current < 1000.f) r.hitAt = t;
            if (auto* ag = reg.get<ecs::AIAgent>(w)) r.last = ag->state;
        }
        return r;
    };

    const u64 wary = identityFor(wolf, WARY);
    const u64 reckless = identityFor(wolf, RECKLESS);
    check(wary && reckless, "ключи осторожного и отчаянного волка нашлись");
    const mobs::Archetype& wa = mr.archetype(WARY);

    const Run plain = run(mobs::MOB_WOLF, 0, 9.f, 8.f, 0.f, 1.f);
    const Run careful = run(mobs::MOB_WOLF, wary, 9.f, 8.f, wa.holdTime * 0.8f, 1.f);
    std::snprintf(m, sizeof(m), "обычный волк кусает через %.1f с, осторожный — через %.1f с "
                  "и в первые %.1f с держится не ближе %.1f блока",
                  (double)plain.hitAt, (double)careful.hitAt, (double)(wa.holdTime * 0.8f),
                  (double)careful.closestEarly);
    check(plain.hitAt > 0.f && careful.hitAt > plain.hitAt + wa.holdTime * 0.5f, m);
    check(careful.closestEarly > wa.keepDistance - 1.5f, "осторожный выжидает на дистанции, а не у ног");

    // Раненый: «steady» отходит, отчаянный бьётся до конца.
    const Run hurtSteady = run(mobs::MOB_WOLF, 0, 1.0f, 1.0f, 0.f, 0.2f);
    const Run hurtReckless = run(mobs::MOB_WOLF, reckless, 1.0f, 1.0f, 0.f, 0.2f);
    check(hurtSteady.last == ecs::AIAgent::Flee, "раненый обычный волк отходит");
    check(hurtReckless.last != ecs::AIAgent::Flee, "раненый отчаянный волк не отходит");

    // Засадный: без добычи рядом не бродит.
    {
        const u64 amb = identityFor(wolf, AMBUSH);
        ecs::Registry reg;
        const ecs::Entity w = mobs::spawnMob(world, reg, mobs::MOB_WOLF, dummyAt + glm::vec3(30.f, 0.f, 0.f), amb);
        const ecs::Entity plainW = mobs::spawnMob(world, reg, mobs::MOB_WOLF, dummyAt + glm::vec3(-30.f, 0.f, 0.f), 0);
        const glm::vec3 start = reg.get<ecs::Transform>(w)->position;
        const glm::vec3 startPlain = reg.get<ecs::Transform>(plainW)->position;
        for (int i = 0; i < 60 * 12; ++i)
            mobs::updateMobs(world, reg, sim::Participants{}, dt);
        const f32 movedAmb = glm::length(reg.get<ecs::Transform>(w)->position - start);
        const f32 movedPlain = glm::length(reg.get<ecs::Transform>(plainW)->position - startPlain);
        std::snprintf(m, sizeof(m), "засадный за 12 с сдвинулся на %.1f, обычный — на %.1f блока",
                      (double)movedAmb, (double)movedPlain);
        check(amb && movedAmb < 0.5f && movedPlain > 1.f, m);
    }

    // Робкая овца убегает от подошедшего; обычная стоит.
    {
        const mobs::MobDef& sheep = mr.get(mobs::MOB_SHEEP);
        const u64 timid = identityFor(sheep, TIMID);
        ecs::Registry reg;
        const ecs::Entity who = makeDummy(reg, dummyAt);
        const ecs::Entity s = mobs::spawnMob(world, reg, mobs::MOB_SHEEP, dummyAt + glm::vec3(3.f, 0.f, 0.f), timid);
        for (int i = 0; i < 60 * 3; ++i)
            mobs::updateMobs(world, reg, sim::one({ who, dummyAt }), dt);
        const f32 d = glm::length(reg.get<ecs::Transform>(s)->position - dummyAt);
        std::snprintf(m, sizeof(m), "робкая овца за 3 с отбежала на %.1f блока", (double)d);
        check(timid && d > 6.f, m);
    }

    // Сторож места: добыча за привязью его не выманивает — он стоит
    // дома и не мечется между погоней и возвращением.
    {
        const mobs::MobDef& skel = mr.get(mobs::MOB_SKELETON);
        const u8 GUARD = mr.archetypeByKey("guardian");
        const u64 guard = identityFor(skel, GUARD);
        const mobs::Archetype& ga = mr.archetype(GUARD);
        ecs::Registry reg;
        const glm::vec3 home = dummyAt + glm::vec3(-ga.leash + 2.f, 0.f, 0.f);
        const ecs::Entity s = mobs::spawnMob(world, reg, mobs::MOB_SKELETON, home, guard);
        // Добыча — в пределах тревоги, но дальше привязи от дома.
        const glm::vec3 prey = home + glm::vec3(ga.leash + 4.f, 0.f, 0.f);
        const ecs::Entity who = makeDummy(reg, prey);
        u32 switches = 0;
        ecs::AIAgent::State last = reg.get<ecs::AIAgent>(s)->state;
        for (int i = 0; i < 60 * 6; ++i) {
            mobs::updateMobs(world, reg, sim::one({ who, prey }), dt);
            const auto st = reg.get<ecs::AIAgent>(s)->state;
            if (st != last && (st == ecs::AIAgent::Chase || last == ecs::AIAgent::Chase)) ++switches;
            last = st;
        }
        const f32 away = glm::length(reg.get<ecs::Transform>(s)->position - home);
        std::snprintf(m, sizeof(m), "сторож за 6 с: в погоню и обратно — %u раз, от дома — %.1f блока "
                      "(привязь %.0f)", switches, (double)away, (double)ga.leash);
        check(guard && switches == 0 && away <= ga.leash + 1.f, m);
    }

    // ---- 4. Цена такта не выросла ----
    // Те же тридцать волков у чучела — «обычные» и с архетипами: ход
    // ИИ на тварь читает одну запись архетипа, и время такта то же
    // (с запасом на шум).
    {
        auto tick = [&](bool archetypes) {
            ecs::Registry reg;
            const ecs::Entity who = makeDummy(reg, dummyAt);
            for (u32 i = 0; i < 30; ++i) {
                const f32 ang = (f32)i * 0.209f;
                mobs::spawnMob(world, reg, mobs::MOB_WOLF,
                               dummyAt + glm::vec3(std::cos(ang) * 14.f, 0.f, std::sin(ang) * 14.f),
                               archetypes ? content::creatureIdentity(SEED, 1000 + i) : 0);
            }
            const auto t0 = std::chrono::steady_clock::now();
            for (int f = 0; f < 120; ++f)
                mobs::updateMobs(world, reg, sim::one({ who, dummyAt }), dt);
            return std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - t0).count();
        };
        f64 plainMs = 1e9, archMs = 1e9;
        for (int r = 0; r < 3; ++r) {
            plainMs = std::min(plainMs, tick(false));
            archMs = std::min(archMs, tick(true));
        }
        std::snprintf(m, sizeof(m), "120 тактов 30 волков: обычные %.1f мс, с архетипами %.1f мс",
                      plainMs, archMs);
        check(archMs < plainMs * 1.5 + 2.0, m);
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Группы тварей (ROADMAP, «Уникальность мест и встреч», шаг 5).
//
// Стая — не несколько одиночек: роли раздаются при появлении по ключу
// группы, бить одну цель разом могут не больше двух, остальные ждут на
// кольце. Общего хода нет — согласование одним маленьким состоянием
// (сколько уже в бою), посчитанным до хода, поэтому от порядка
// обработки оно не зависит.
// ------------------------------------------------------------
void testMobGroups() {
    group("твари: группы — роли по ключу, не больше двух в бою, предел размера");

    world::blocks();
    items::items();

    // ---- 1. Роли ----
    bool firstStrikes = true, inRange = true, stable = true;
    u32 perRole[(u32)mobs::GroupRole::Count] = {};
    for (u64 g = 1; g <= 500; ++g) {
        const u64 id = content::creatureIdentity(0x6A0u, g);
        firstStrikes = firstStrikes && mobs::groupRoleFor(id, 0) == mobs::GroupRole::Striker;
        for (u32 m = 1; m < mobs::GROUP_MAX; ++m) {
            const mobs::GroupRole r = mobs::groupRoleFor(id, m);
            inRange = inRange && r != mobs::GroupRole::Solo && r < mobs::GroupRole::Count;
            stable = stable && r == mobs::groupRoleFor(id, m);
            ++perRole[(u32)r];
        }
    }
    check(firstStrikes, "первый в группе всегда нападает");
    check(inRange && stable, "роли — из списка, тот же ключ — та же роль");
    check(perRole[(u32)mobs::GroupRole::Flanker] > 0 && perRole[(u32)mobs::GroupRole::Harrier] > 0,
          "встречаются и заходящие сбоку, и держащие дистанцию");
    const mobs::MobDef& wolf = mobs::mobRegistry().get(mobs::MOB_WOLF);
    check(wolf.packMax > 1 && wolf.packMax <= mobs::GROUP_MAX, "волки появляются стаей, не больше предела");

    // ---- 2. Площадка ----
    jobs::gJobs.start(2);
    constexpr u64 SEED = 0x6A0u;
    world::ChunkManager world(SEED, 2);
    bool ready = false;
    for (int i = 0; i < 900 * SLOW_BUILD && !ready; ++i) {
        world.update({ 8.f, 70.f, 8.f });
        ready = world.isReadyAt(8, 8) && world.pendingJobs() == 0;
        if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    check(ready, "мир построен");
    if (!ready) { jobs::gJobs.stop(); return; }
    const i32 F = world.generator().surfaceHeight(8, 8) + 6;
    for (i32 z = -40; z <= 40; ++z)
        for (i32 x = -40; x <= 40; ++x) {
            world.setVoxel(x, F - 1, z, world::STONE);
            for (i32 y = F; y < F + 6; ++y) world.setVoxel(x, y, z, world::AIR);
        }
    const glm::vec3 at{ 8.5f, (f32)F, 8.5f };
    const u64 gid = content::creatureIdentity(SEED, 77);

    // ---- 3. Размер и пределы ----
    {
        ecs::Registry reg;
        check(mobs::spawnGroup(world, reg, mobs::MOB_WOLF, at + glm::vec3(10.f, 0.f, 0.f), gid, 9, 99)
                  == mobs::GROUP_MAX,
              "группа не больше предела, сколько бы ни просили");
        ecs::Registry reg2;
        check(mobs::spawnGroup(world, reg2, mobs::MOB_WOLF, at + glm::vec3(10.f, 0.f, 0.f), gid, 4, 2) == 2 &&
              reg2.pool<mobs::MobTag>().size() == 2,
              "и не больше, чем осталось места у спавнера: лишних сущностей нет");
        bool sameGroup = true;
        std::set<u8> members;
        auto& tags = reg.pool<mobs::MobTag>();
        for (usize i = 0; i < tags.size(); ++i) {
            const auto* tg = tags.get(tags.entityAt((u32)i));
            sameGroup = sameGroup && tg->group == gid && tg->role == mobs::groupRoleFor(gid, tg->member);
            members.insert(tg->member);
        }
        check(sameGroup && members.size() == mobs::GROUP_MAX,
              "у всех — ключ группы, свой номер и роль по нему");
    }

    // ---- 4. Порядок обработки не меняет общего состояния ----
    {
        ecs::Registry a, b;
        const u64 gid2 = content::creatureIdentity(SEED, 78);
        mobs::spawnGroup(world, a, mobs::MOB_WOLF, at, gid, 4, 99);
        mobs::spawnGroup(world, a, mobs::MOB_WOLF, at + glm::vec3(0.f, 0.f, 12.f), gid2, 3, 99);
        // В другом реестре — в обратном порядке групп.
        mobs::spawnGroup(world, b, mobs::MOB_WOLF, at + glm::vec3(0.f, 0.f, 12.f), gid2, 3, 99);
        mobs::spawnGroup(world, b, mobs::MOB_WOLF, at, gid, 4, 99);
        // В бою — одни и те же члены, кто бы где ни стоял в реестре.
        auto engage = [&](ecs::Registry& reg) {
            auto& tags = reg.pool<mobs::MobTag>();
            for (usize i = 0; i < tags.size(); ++i) {
                const ecs::Entity e = tags.entityAt((u32)i);
                const auto* tg = tags.get(e);
                const bool fight = (tg->group == gid && (tg->member == 0 || tg->member == 2)) ||
                                   (tg->group == gid2 && tg->member == 1);
                if (fight) reg.get<ecs::AIAgent>(e)->state = ecs::AIAgent::Attack;
            }
        };
        engage(a); engage(b);
        const auto ga = mobs::groupAttackers(a), gb = mobs::groupAttackers(b);
        check(ga == gb && ga.size() == 2 && ga[0].fighting + ga[1].fighting == 3,
              "состояние групп одно и то же при любом порядке тварей в реестре");
    }

    // ---- 5. Бой: не больше двух на одну цель ----
    {
        ecs::Registry reg;
        const ecs::Entity dummy = reg.create();
        { ecs::Transform tf; tf.position = at; reg.add(dummy, tf); }
        reg.add(dummy, ecs::Velocity{});
        { ecs::Health h; h.max = 1e6f; h.current = 1e6f; reg.add(dummy, h); }
        reg.add(dummy, ecs::PlayerTag{});
        reg.add(dummy, combat::StatusEffects{});
        reg.add(dummy, combat::Combatant{});
        const u32 n = mobs::spawnGroup(world, reg, mobs::MOB_WOLF, at + glm::vec3(5.f, 0.f, 0.f), gid, 4, 99);
        check(n == 4, "стая из четырёх на площадке");
        u32 most = 0, frames = 0, overTwo = 0, run = 0, longest = 0;
        for (int i = 0; i < 60 * 12; ++i) {
            mobs::updateMobs(world, reg, sim::one({ dummy, at }), 1.f / 60.f);
            combat::tickStatuses(reg, 1.f / 60.f);
            u32 now = 0;
            for (const auto& g : mobs::groupAttackers(reg)) now += g.fighting;
            most = std::max(most, now);
            run = now > mobs::GROUP_MAX_ATTACKERS ? run + 1 : 0;
            longest = std::max(longest, run);
            overTwo += now > mobs::GROUP_MAX_ATTACKERS ? 1u : 0u;
            ++frames;
        }
        char m[200];
        std::snprintf(m, sizeof(m), "в бою разом обычно не больше двух из %u: больше — %u кадров "
                      "из %u, подряд не дольше %u", n, overTwo, frames, longest);
        // Вошедшие в бой в один такт видят одно состояние до хода —
        // лишний может войти в тот же такт, но в следующий такт остаются
        // первые двое по номеру, а его замах обрывается раньше удара.
        check(longest <= 1 && overTwo * 20 < frames, m);
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Роли врагов среза (ROADMAP «Проработка роли существ», решение автора
// 8 октября 2026): у каждого вида — своя дистанция, атака, видимая
// подготовка и контрход. Роль — стиль боя данными (`style` в
// mobs.toml) к тому же автомату; без поля — прежнее поведение.
// ------------------------------------------------------------
void testMobRoles() {
    group("твари: роли видов в бою — стиль данными, у каждой роли свой контрход");

    world::blocks();
    items::items();
    const mobs::MobRegistry& mr = mobs::mobRegistry();
    using mobs::CombatRole;

    // ---- 1. Стиль боя — данными ----
    {
        struct Mem : platform::Assets {
            std::string text;
            bool read(const char*, std::vector<u8>& out) const override {
                out.assign(text.begin(), text.end());
                return true;
            }
        } mem;
        const std::string body = "category = \"hostile\"\nmax_health = 14\nwalk_speed = 2.5\n"
                                 "chase_speed = 5.5\nbody_radius = 0.5\nbody_height = 1.0\n"
                                 "eye_height = 0.85\n";
        // Волк — таран с полем загонщика; гоблин — с неизвестной ролью;
        // слизень — без роли; ведьма — загонщик с отскоком за пределом.
        mem.text = "[wolf]\nname = \"Wolf\"\n" + body + "style = \"charger\"\nretreat = 3\n"
                   "[goblin]\nname = \"Goblin\"\n" + body + "style = \"knight\"\n"
                   "[slime]\nname = \"Slime\"\n" + body +
                   "[witch]\nname = \"Witch\"\n" + body + "style = \"skirmisher\"\nretreat = 10\n";
        data::Errors err;
        check(!mobs::MobRegistry::load(mem, err), "файл с неизвестной ролью не проходит");
        bool unknown = false, foreign = false, bounds = false;
        for (const std::string& e : err.list()) {
            if (e.find("style") != std::string::npos && e.find("knight") != std::string::npos)
                unknown = true;
            if (e.find("retreat") != std::string::npos && e.find("поле роли skirmisher") != std::string::npos)
                foreign = true;
            if (e.find("retreat") != std::string::npos && e.find("от 1.5 до 6") != std::string::npos)
                bounds = true;
        }
        check(unknown, "неизвестная роль названа в ошибке");
        check(foreign, "поле чужой роли — ошибка с именем роли, которой оно принадлежит");
        check(bounds, "число роли за пределом — ошибка с пределами");
        check(mr.get(mobs::MOB_WOLF).style.role == CombatRole::Charger,
              "роль из файла — та, что записана");
        check(mr.get(mobs::MOB_SLIME).style.role == CombatRole::Plain,
              "без поля style — plain: прежнее поведение вида");
        check(mr.get(mobs::MOB_WITCH).style.retreat == mobs::CombatStyle{}.retreat,
              "число за пределом не принято — осталось умолчание");

        const platform::DirAssets gameData({ "app/src/main/data" });
        data::Errors again;
        const bool reloaded = mobs::MobRegistry::load(gameData, again);
        check(reloaded, "настоящий файл тварей читается снова");
        if (!reloaded) return;
        bool keys = true;
        for (u32 i = 0; i < (u32)CombatRole::Count; ++i)
            for (u32 j = 0; j < i; ++j)
                if (std::string(mobs::COMBAT_ROLE_KEYS[i]) == mobs::COMBAT_ROLE_KEYS[j]) keys = false;
        check(keys && std::string(mobs::COMBAT_ROLE_KEYS[0]) == "plain",
              "у каждой роли свой ключ, первая — plain");
        check(mr.get(mobs::MOB_SHEEP).style.role == CombatRole::Plain &&
              mr.get(mobs::MOB_BOSS_WARDEN).style.role == CombatRole::Plain,
              "мирные и боссы — без роли среза");
    }

    // ---- Площадка: ровный камень, чучело-цель ----
    jobs::gJobs.start(2);
    constexpr u64 SEED = 0xB0A7u;
    world::ChunkManager world(SEED, 2);
    bool ready = false;
    for (int i = 0; i < 900 * SLOW_BUILD && !ready; ++i) {
        world.update({ 8.f, 70.f, 8.f });
        ready = world.isReadyAt(8, 8) && world.pendingJobs() == 0;
        if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    check(ready, "мир для боёв построен");
    if (!ready) { jobs::gJobs.stop(); return; }
    const i32 F = world.generator().surfaceHeight(8, 8) + 6;
    for (i32 z = -40; z <= 40; ++z)
        for (i32 x = -40; x <= 40; ++x) {
            world.setVoxel(x, F - 1, z, world::STONE);
            for (i32 y = F; y < F + 6; ++y) world.setVoxel(x, y, z, world::AIR);
        }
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
    const glm::vec3 dummyAt{ 8.5f, (f32)F, 8.5f };
    const f32 dt = 1.f / 60.f;
    char m[260];
    // Чучело — не участник: 0,15 с неуязвимости после пропущенного
    // удара участнику снимает восстановление (progression::
    // tickProgression), а у чучела его нет. Снимаем сами, каждый такт,
    // как игра, — иначе засчитывался бы только первый укус.
    auto restDummy = [&](ecs::Registry& reg, ecs::Entity d) {
        if (auto* h = reg.get<ecs::Health>(d); h && h->invulnTime > 0.f)
            h->invulnTime = std::max(0.f, h->invulnTime - dt);
    };

    // Бой одной твари с неподвижным чучелом: `each` — каждый такт.
    auto fight = [&](u16 mob, f32 dist, f32 secs, auto&& each) {
        ecs::Registry reg;
        const ecs::Entity dummy = makeDummy(reg, dummyAt);
        const ecs::Entity w = mobs::spawnMob(world, reg, mob, dummyAt + glm::vec3(dist, 0.f, 0.f), 0);
        if (!w.valid()) return false;
        for (int i = 0; i < (int)(secs / dt); ++i) {
            auto* dtf = reg.get<ecs::Transform>(dummy);
            mobs::updateMobs(world, reg, sim::one({ dummy, dtf->position }), dt);
            combat::updateProjectiles(world, reg, dt);
            combat::tickStatuses(reg, dt);
            restDummy(reg, dummy);
            each(reg, w, dummy, (f32)i * dt);
        }
        return true;
    };
    // Тот же вид без роли — сверка: без роли поведение прежнее, значит,
    // проверка роли может упасть.
    auto withoutRole = [&](u16 mob, auto&& body) {
        const mobs::MobDef keep = mr.get(mob);
        const std::string name = keep.name;
        mobs::MobDef plain = keep;
        plain.style = {};
        mobs::MobRegistry::define(mob, plain, name);
        body();
        mobs::MobRegistry::define(mob, keep, name);
    };

    // ---- 2. Волк — загонщик: укус и отскок ----
    {
        const mobs::MobDef& wolf = mr.get(mobs::MOB_WOLF);
        check(wolf.style.role == CombatRole::Skirmisher && wolf.style.retreat >= 3.f &&
              wolf.style.retreat <= 4.f, "волк — загонщик, отскок на 3–4 блока");
        // После первого укуса — как далеко отошёл от места укуса за срок
        // отскока и сколько укусов за десять секунд.
        struct Bites { f32 firstAt = -1.f; f32 farAfter = 0.f; u32 bites = 0; glm::vec3 at{0.f}; };
        auto watch = [&](Bites& b) {
            f32 lastHp = 1000.f;
            return fight(mobs::MOB_WOLF, 3.f, 10.f,
                         [&](ecs::Registry& reg, ecs::Entity w, ecs::Entity dummy, f32 t) {
                const glm::vec3 wp = reg.get<ecs::Transform>(w)->position;
                const f32 hpNow = reg.get<ecs::Health>(dummy)->current;
                if (hpNow < lastHp) {
                    ++b.bites;
                    if (b.firstAt < 0.f) { b.firstAt = t; b.at = wp; }
                }
                lastHp = hpNow;
                if (b.firstAt >= 0.f && t > b.firstAt && t <= b.firstAt + wolf.style.retreatTime + 0.3f) {
                    glm::vec3 d = wp - b.at; d.y = 0.f;
                    b.farAfter = std::max(b.farAfter, glm::length(d));
                }
            });
        };
        Bites role, plain;
        const bool ran = watch(role);
        withoutRole(mobs::MOB_WOLF, [&] { watch(plain); });
        std::snprintf(m, sizeof(m),
                      "загонщик: первый укус на %.2f с, после него отскочил от места укуса на "
                      "%.2f блока; укусов за 10 с — %u (без роли: на %.2f, укусов %u)",
                      (double)role.firstAt, (double)role.farAfter, role.bites,
                      (double)plain.farAfter, plain.bites);
        check(ran && role.firstAt >= 0.f && role.farAfter >= wolf.style.retreat - 0.4f &&
              plain.firstAt >= 0.f && plain.farAfter < 1.f, m);
        check(role.bites >= 3, "отскочив, волк возвращается: наскоки повторяются");
    }

    // ---- 3. Кабан — таран: подготовка, бросок, разворот, оглушение ----
    {
        using mobs::RolePhase;
        const mobs::MobDef& boar = mr.get(mobs::MOB_BOAR);
        const mobs::CombatStyle& st = boar.style;
        check(st.role == CombatRole::Charger && st.chargeMin >= 4.f && st.chargeMax <= 10.f,
              "кабан — таран, бросок с 4–10 блоков");

        struct Charge {
            f32 prepFrom = -1.f, chargeFrom = -1.f, firstHit = -1.f, topSpeed = 0.f, stun = 0.f;
            bool turned = false;
        };
        // Чучело в 7 блоках от кабана; в миг броска отходит вбок на
        // `side` блоков (0 — стоит); `wall` — стена за чучелом на линии
        // броска.
        auto watch = [&](Charge& c, f32 side, bool wall) {
            const i32 wx = (i32)std::floor(dummyAt.x) - 3;
            auto setWall = [&](u16 b) {
                for (i32 z = (i32)dummyAt.z - 4; z <= (i32)dummyAt.z + 4; ++z)
                    for (i32 y = F; y < F + 3; ++y) world.setVoxel(wx, y, z, b);
            };
            if (wall) setWall(world::STONE);
            f32 lastHp = 1000.f;
            const bool ran = fight(mobs::MOB_BOAR, 7.f, 6.f,
                                   [&](ecs::Registry& reg, ecs::Entity w, ecs::Entity dummy, f32 t) {
                const auto* ai = reg.get<mobs::MobAI>(w);
                if (!ai) return;
                if (c.prepFrom < 0.f && ai->rolePhase == RolePhase::ChargePrep) c.prepFrom = t;
                if (c.chargeFrom < 0.f && ai->rolePhase == RolePhase::Charge) {
                    c.chargeFrom = t;
                    if (side > 0.f) reg.get<ecs::Transform>(dummy)->position.z += side;
                }
                if (ai->rolePhase == RolePhase::ChargeTurn) c.turned = true;
                const glm::vec3 v = reg.get<ecs::Velocity>(w)->linear;
                c.topSpeed = std::max(c.topSpeed, std::sqrt(v.x * v.x + v.z * v.z));
                const f32 hpNow = reg.get<ecs::Health>(dummy)->current;
                if (hpNow < lastHp && c.firstHit < 0.f) c.firstHit = t;
                lastHp = hpNow;
                if (const auto* se = reg.get<combat::StatusEffects>(w)) c.stun = std::max(c.stun, se->stunTime);
            });
            if (wall) setWall(world::AIR);
            return ran;
        };

        Charge stand, aside, wall, plain;
        watch(stand, 0.f, false);
        std::snprintf(m, sizeof(m),
                      "таран стоящему: роет землю с %.2f с, бросок с %.2f с, скорость до %.1f, "
                      "удар на %.2f с", (double)stand.prepFrom, (double)stand.chargeFrom,
                      (double)stand.topSpeed, (double)stand.firstHit);
        check(stand.prepFrom >= 0.f && stand.chargeFrom - stand.prepFrom >= st.chargePrep - 0.05f &&
              stand.topSpeed > boar.chaseSpeed * 1.5f && stand.firstHit >= stand.chargeFrom &&
              stand.firstHit <= stand.chargeFrom + st.chargeTime, m);

        watch(aside, 2.5f, false);
        std::snprintf(m, sizeof(m), "шаг вбок в миг броска: удар на %.2f с (бросок с %.2f), разворот — %s",
                      (double)aside.firstHit, (double)aside.chargeFrom, aside.turned ? "да" : "нет");
        check(aside.chargeFrom >= 0.f && aside.turned &&
              (aside.firstHit < 0.f || aside.firstHit > aside.chargeFrom + st.chargeTime), m);

        watch(wall, 2.5f, true);
        std::snprintf(m, sizeof(m), "врезался в стену: оглушён до %.2f с (ждали %.1f)",
                      (double)wall.stun, (double)st.chargeStun);
        check(wall.stun >= st.chargeStun - 0.1f, m);

        withoutRole(mobs::MOB_BOAR, [&] { watch(plain, 0.f, false); });
        std::snprintf(m, sizeof(m), "кабан без роли: подготовки нет (%.2f), скорость до %.1f — "
                      "сверка, что проверка таранa может упасть",
                      (double)plain.prepFrom, (double)plain.topSpeed);
        check(plain.prepFrom < 0.f && plain.topSpeed <= boar.chaseSpeed * 1.05f, m);

        // Защита бросок не держит: тот же удар без пометки — принят.
        ecs::Registry reg;
        const ecs::Entity atk = reg.create();
        { ecs::Transform tf; tf.position = { 0.f, 0.f, 2.f }; reg.add(atk, tf); }
        auto defender = [&] {
            const ecs::Entity d = reg.create();
            ecs::Transform tf; reg.add(d, tf);
            reg.add(d, ecs::Stamina{});
            reg.add(d, combat::StatusEffects{});
            combat::GuardState g;
            g.up = true; g.raisedFor = 1.f; g.armed = false; g.facing = { 0.f, 0.f, 1.f };
            reg.add(d, g);
            return d;
        };
        auto hit = [&](ecs::Entity d, bool breaks) {
            combat::DamageInstance dmg;
            dmg.amount = boar.attackDamage;
            dmg.sourceEntity = (u32)atk;
            dmg.targetEntity = (u32)d;
            dmg.breaksGuard = breaks;
            const combat::GuardResult r = combat::resolveGuard(reg, d, dmg);
            return std::pair<combat::GuardResult, f32>{ r, dmg.amount };
        };
        const ecs::Entity d1 = defender(), d2 = defender();
        const auto [blocked, kept] = hit(d1, false);
        const auto [broken, passed] = hit(d2, true);
        check(blocked == combat::GuardResult::Blocked && kept < boar.attackDamage,
              "обычный удар защита принимает");
        check(broken == combat::GuardResult::Broken && passed == boar.attackDamage &&
              reg.get<combat::StatusEffects>(d2)->stunTime > 0.f && !reg.get<combat::GuardState>(d2)->up,
              "бросок защиту пробивает: урон целиком, защита упала, защитник оглушён");
    }

    // ---- 4. Разбойник — фехтовальщик: защита спереди ----
    {
        const mobs::MobDef& bandit = mr.get(mobs::MOB_BANDIT);
        check(bandit.style.role == CombatRole::Fencer, "разбойник — фехтовальщик");

        // Бой с чучелом: защита поднята у цели и смотрит на неё; в
        // замахе и guardOpen секунд после удара — опущена.
        u32 up = 0, upSwinging = 0, upOpen = 0, open = 0, facing = 0;
        bool stunDrops = false;
        fight(mobs::MOB_BANDIT, 4.f, 6.f, [&](ecs::Registry& reg, ecs::Entity w, ecs::Entity dummy, f32 t) {
            const auto* ai = reg.get<mobs::MobAI>(w);
            const auto* g = reg.get<combat::GuardState>(w);
            if (!ai || !g) return;
            if (g->up) {
                ++up;
                if (ai->swing.busy()) ++upSwinging;
                if (ai->roleTime > 0.f) ++upOpen;
                glm::vec3 to = reg.get<ecs::Transform>(dummy)->position - reg.get<ecs::Transform>(w)->position;
                to.y = 0.f;
                if (glm::length(to) > 0.05f && glm::dot(g->facing, glm::normalize(to)) > 0.9f) ++facing;
            } else if (ai->roleTime > 0.f) {
                ++open;
            }
            // Отбили его удар — оглушён: защита падает.
            if (t > 5.f && t < 5.02f) reg.get<combat::StatusEffects>(w)->stunTime = 1.f;
            if (t > 5.05f && t < 5.07f) stunDrops = !g->up;
        });
        std::snprintf(m, sizeof(m),
                      "фехтовальщик: защита поднята %u тактов (к цели — %u), в замахе — %u, "
                      "в окне после удара — %u; окно открыто %u тактов",
                      up, facing, upSwinging, upOpen, open);
        check(up > 60 && facing == up && upSwinging == 0 && upOpen == 0 && open > 20, m);
        check(stunDrops, "оглушённый (отбили его удар) защиту опускает");

        // Защита держит спереди, сбоку и со спины — нет; серия ударов
        // спереди и финишер её пробивают.
        ecs::Registry reg;
        const ecs::Entity b = mobs::spawnMob(world, reg, mobs::MOB_BANDIT, dummyAt, 0);
        auto* g = b.valid() ? reg.get<combat::GuardState>(b) : nullptr;
        auto* sta = b.valid() ? reg.get<ecs::Stamina>(b) : nullptr;
        check(g && sta && !g->parryKnown && reg.get<combat::EquippedWeapon>(b),
              "у фехтовальщика — защита, меч и выносливость; отбивать он не умеет");
        if (g && sta) {
            const glm::vec3 bp = reg.get<ecs::Transform>(b)->position;
            auto attackerAt = [&](const glm::vec3& off) {
                const ecs::Entity a = reg.create();
                ecs::Transform tf; tf.position = bp + off; reg.add(a, tf);
                return a;
            };
            const ecs::Entity front = attackerAt({ 2.f, 0.f, 0.f }), back = attackerAt({ -2.f, 0.f, 0.f }),
                              side = attackerAt({ 0.f, 0.f, 2.f });
            auto hit = [&](ecs::Entity from, bool breaks) {
                g->tick(1.f / 60.f, true, glm::vec3(1.f, 0.f, 0.f));
                combat::DamageInstance d;
                d.amount = 8.f;
                d.sourceEntity = (u32)from;
                d.targetEntity = (u32)b;
                d.breaksGuard = breaks;
                const combat::GuardResult r = combat::resolveGuard(reg, b, d);
                return std::pair<combat::GuardResult, f32>{ r, d.amount };
            };
            const auto [rf, af] = hit(front, false);
            const auto [rb, ab] = hit(back, false);
            const auto [rs, as] = hit(side, false);
            check(rf == combat::GuardResult::Blocked && af < 8.f, "удар спереди защита принимает");
            check(rb == combat::GuardResult::None && ab == 8.f && rs == combat::GuardResult::None && as == 8.f,
                  "удар сбоку и со спины проходит целиком");
            sta->current = sta->max;
            u32 n = 0;
            combat::GuardResult last = combat::GuardResult::Blocked;
            while (n < 10 && last == combat::GuardResult::Blocked) { last = hit(front, false).first; ++n; }
            std::snprintf(m, sizeof(m), "серия ударов спереди пробила защиту на %u-м", n);
            check(last == combat::GuardResult::Broken && n >= 2 && n <= 6, m);
            sta->current = sta->max;
            check(hit(front, true).first == combat::GuardResult::Broken,
                  "финишер (удар, который защита не держит) пробивает её сразу");
        }
        withoutRole(mobs::MOB_BANDIT, [&] {
            ecs::Registry r2;
            const ecs::Entity p = mobs::spawnMob(world, r2, mobs::MOB_BANDIT, dummyAt, 0);
            check(p.valid() && !r2.get<combat::GuardState>(p),
                  "разбойник без роли защиты не держит — сверка, что проверка может упасть");
        });
        // Что финишер игрока пробивает защиту — по делу, нажатием, в
        // testAbilitiesAreEarned (tests_player.cpp).
    }

    // ---- 5. Скелет — лучник: дистанция, натяжение, стрела ----
    {
        const mobs::MobDef& skel = mr.get(mobs::MOB_SKELETON);
        const mobs::CombatStyle& st = skel.style;
        check(st.role == CombatRole::Archer && st.keepMin >= 6.f && st.keepMax <= 12.f,
              "скелет — лучник, держит 6–12 блоков");

        struct Shots {
            u32 arrows = 0, hits = 0, blocked = 0, afterWall = 0;
            f32 firstDrawAt = -1.f, firstArrowAt = -1.f, endDist = 0.f;
            bool chased = false;
        };
        // Лучник в `dist` блоках от чучела; `guard` — чучело держит
        // защиту к нему лицом; `wall` — после первой стрелы между ними
        // встаёт стена.
        auto shoot = [&](f32 dist, bool guard, bool wall, f32 secs) {
            Shots r;
            const i32 wx = (i32)std::floor(dummyAt.x) + 3;
            bool walled = false;
            auto setWall = [&](u16 b) {
                for (i32 z = (i32)dummyAt.z - 12; z <= (i32)dummyAt.z + 12; ++z)
                    for (i32 y = F; y < F + 4; ++y) world.setVoxel(wx, y, z, b);
            };
            ecs::Registry reg;
            const ecs::Entity dummy = makeDummy(reg, dummyAt);
            if (guard) {
                combat::GuardState g;
                g.up = true; g.raisedFor = 1.f; g.facing = { 1.f, 0.f, 0.f }; g.parryKnown = false;
                reg.add(dummy, g);
                reg.add(dummy, ecs::Stamina{ 1000.f, 1000.f, 0.f });
            }
            const ecs::Entity a = mobs::spawnMob(world, reg, mobs::MOB_SKELETON,
                                                 dummyAt + glm::vec3(dist, 0.f, 0.f), 0);
            if (!a.valid()) return r;
            f32 lastHp = 1000.f;
            usize lastPool = 0;
            for (int i = 0; i < (int)(secs / dt); ++i) {
                const f32 t = (f32)i * dt;
                mobs::updateMobs(world, reg, sim::one({ dummy, dummyAt }), dt);
                combat::updateProjectiles(world, reg, dt);
                combat::tickStatuses(reg, dt);
                restDummy(reg, dummy);
                const auto* ai = reg.get<mobs::MobAI>(a);
                if (r.firstDrawAt < 0.f && ai && ai->swing.winding()) r.firstDrawAt = t;
                const usize pool = reg.pool<combat::Projectile>().size();
                if (pool > lastPool) {
                    r.arrows += (u32)(pool - lastPool);
                    if (walled) r.afterWall += (u32)(pool - lastPool);
                    if (r.firstArrowAt < 0.f) r.firstArrowAt = t;
                }
                lastPool = pool;
                if (wall && !walled && r.arrows > 0 && pool == 0) {
                    // Стрела долетела — стена встаёт между ними.
                    setWall(world::STONE);
                    walled = true;
                }
                if (walled)
                    if (const auto* ag = reg.get<ecs::AIAgent>(a); ag && ag->state == ecs::AIAgent::Chase)
                        r.chased = true;
                const f32 hpNow = reg.get<ecs::Health>(dummy)->current;
                if (hpNow < lastHp) ++r.hits;
                lastHp = hpNow;
                if (auto* g = reg.get<combat::GuardState>(dummy))
                    if (g->takeResult() == combat::GuardResult::Blocked) ++r.blocked;
            }
            glm::vec3 d = reg.get<ecs::Transform>(a)->position - dummyAt; d.y = 0.f;
            r.endDist = glm::length(d);
            if (walled) setWall(world::AIR);
            return r;
        };

        const Shots open = shoot(9.f, false, false, 5.f);
        std::snprintf(m, sizeof(m), "лучник в 9 блоках: натягивает с %.2f с, первая стрела на %.2f с, "
                      "стрел %u, попаданий %u", (double)open.firstDrawAt, (double)open.firstArrowAt,
                      open.arrows, open.hits);
        check(open.firstDrawAt >= 0.f && open.firstArrowAt >= open.firstDrawAt + skel.windupTime - 0.05f &&
              open.arrows >= 2 && open.hits >= 1, m);

        const Shots close = shoot(2.5f, false, false, 4.f);
        std::snprintf(m, sizeof(m), "лучник вплотную (2,5 блока): за 4 с отошёл на %.1f блока",
                      (double)close.endDist);
        check(close.endDist >= st.keepMin - 1.f, m);

        // Дальше keep_max, но в пределах тревоги (aggro_range 16).
        const Shots far = shoot(15.f, false, false, 6.f);
        std::snprintf(m, sizeof(m), "лучник в 15 блоках: подошёл на %.1f, стрел %u",
                      (double)far.endDist, far.arrows);
        check(far.endDist <= st.keepMax + 1.f && far.arrows >= 1, m);

        // Стрельба началась — и цель ушла за стену: стрел больше нет,
        // лучник идёт в погоню, чтобы её увидеть.
        const Shots cover = shoot(9.f, false, true, 3.f);
        std::snprintf(m, sizeof(m), "цель за стеной: до стены стрел %u, после — %u, погоня — %s",
                      cover.arrows - cover.afterWall, cover.afterWall, cover.chased ? "да" : "нет");
        check(cover.arrows >= 1 && cover.afterWall == 0 && cover.chased, m);

        const Shots shield = shoot(9.f, true, false, 5.f);
        std::snprintf(m, sizeof(m), "защита к лучнику: стрел %u, принято защитой %u",
                      shield.arrows, shield.blocked);
        check(shield.arrows >= 1 && shield.blocked >= 1, m);

        Shots plain;
        withoutRole(mobs::MOB_SKELETON, [&] { plain = shoot(9.f, false, false, 3.f); });
        std::snprintf(m, sizeof(m), "скелет без роли: стрел %u — сверка, что проверка может упасть",
                      plain.arrows);
        check(plain.arrows == 0, m);
    }

    // ---- 6. Гоблин, слизень, ведьма ----
    // Бой одной твари с чучелом, которое смотрит туда, куда велит `look`
    // (участник со взглядом, sim::ParticipantView::look).
    auto fightLooking = [&](u16 mob, f32 dist, f32 secs, auto&& lookAt, auto&& each) {
        ecs::Registry reg;
        const ecs::Entity dummy = makeDummy(reg, dummyAt);
        const ecs::Entity w = mobs::spawnMob(world, reg, mob, dummyAt + glm::vec3(dist, 0.f, 0.f), 0);
        if (!w.valid()) return false;
        for (int i = 0; i < (int)(secs / dt); ++i) {
            const glm::vec3 look = lookAt(reg.get<ecs::Transform>(w)->position);
            mobs::updateMobs(world, reg, sim::one({ dummy, dummyAt, look }), dt);
            combat::tickStatuses(reg, dt);
            restDummy(reg, dummy);
            each(reg, w, dummy, (f32)i * dt);
        }
        return true;
    };
    {
        const mobs::MobDef& gob = mr.get(mobs::MOB_GOBLIN);
        check(gob.style.role == CombatRole::Stalker, "гоблин — нападает со спины");
        auto watchHim = [&](const glm::vec3& at) {
            glm::vec3 d = at - dummyAt; d.y = 0.f;
            return glm::length(d) > 1e-3f ? glm::normalize(d) : glm::vec3(1.f, 0.f, 0.f);
        };
        auto lookAway = [&](const glm::vec3& at) { return -watchHim(at); };
        struct Stalk { f32 hitAt = -1.f, closest = 1e9f, swept = 0.f; };
        // swept — чистый угол обхода (со знаком): дрожание на месте его
        // не набирает.
        auto stalk = [&](auto&& lookFn, f32 secs) {
            Stalk r;
            f32 lastHp = 1000.f, lastAng = 0.f;
            bool first = true;
            fightLooking(mobs::MOB_GOBLIN, 4.f, secs, lookFn,
                         [&](ecs::Registry& reg, ecs::Entity w, ecs::Entity dummy, f32 t) {
                glm::vec3 d = reg.get<ecs::Transform>(w)->position - dummyAt; d.y = 0.f;
                r.closest = std::min(r.closest, glm::length(d));
                const f32 ang = std::atan2(d.x, d.z);
                if (!first) {
                    f32 da = ang - lastAng;
                    if (da > 3.14159f) da -= 6.28318f;
                    if (da < -3.14159f) da += 6.28318f;
                    r.swept += da;
                }
                first = false;
                lastAng = ang;
                const f32 hpNow = reg.get<ecs::Health>(dummy)->current;
                if (hpNow < lastHp && r.hitAt < 0.f) r.hitAt = t;
                lastHp = hpNow;
            });
            return r;
        };
        const Stalk watched = stalk(watchHim, 5.f);
        std::snprintf(m, sizeof(m), "гоблин под взглядом 5 с: удар на %.2f с, ближе всего %.1f, "
                      "обошёл вокруг на %.2f рад", (double)watched.hitAt, (double)watched.closest,
                      (double)watched.swept);
        check(watched.hitAt < 0.f && watched.closest > gob.attackRange + 0.5f &&
              std::fabs(watched.swept) > 0.5f, m);
        const Stalk away = stalk(lookAway, 4.f);
        std::snprintf(m, sizeof(m), "отвернулись: гоблин ударил на %.2f с", (double)away.hitAt);
        check(away.hitAt >= 0.f, m);
        Stalk plain;
        withoutRole(mobs::MOB_GOBLIN, [&] { plain = stalk(watchHim, 5.f); });
        std::snprintf(m, sizeof(m), "гоблин без роли под взглядом бьёт на %.2f с — сверка",
                      (double)plain.hitAt);
        check(plain.hitAt >= 0.f, m);
    }
    {
        const mobs::MobDef& sl = mr.get(mobs::MOB_SLIME);
        check(sl.style.role == CombatRole::Sticky, "слизень — вязкий");
        auto slowed = [&] {
            f32 most = 0.f, amount = 0.f;
            fight(mobs::MOB_SLIME, 2.f, 4.f, [&](ecs::Registry& reg, ecs::Entity, ecs::Entity dummy, f32) {
                const auto* se = reg.get<combat::StatusEffects>(dummy);
                if (se && se->slowTime > most) { most = se->slowTime; amount = se->slowAmount; }
            });
            return std::pair<f32, f32>{ most, amount };
        };
        const auto [time, amount] = slowed();
        std::snprintf(m, sizeof(m), "удар слизня: замедление %.2f на %.1f с", (double)amount, (double)time);
        check(time >= sl.style.slowTime - 0.1f && std::fabs(amount - sl.style.slow) < 1e-3f, m);
        std::pair<f32, f32> plain{ 0.f, 0.f };
        withoutRole(mobs::MOB_SLIME, [&] { plain = slowed(); });
        check(plain.first == 0.f, "слизень без роли не замедляет — сверка");

        // Игрока замедление и правда замедляет.
        auto walk = [&](bool slow) {
            ecs::Registry reg;
            player::Player pl;
            pl.init(reg, dummyAt);
            pl.cameraMode = player::CameraMode::FirstPerson;
            if (slow)
                if (auto* se = reg.get<combat::StatusEffects>(pl.entity())) { se->slowTime = 10.f; se->slowAmount = 0.5f; }
            player::PlayerInput in;
            in.moveAxis = { 0.f, 1.f };
            for (int i = 0; i < 60; ++i) pl.update(world, in, dt, 0.f, 0.f);
            glm::vec3 d = pl.controller.state().position - dummyAt; d.y = 0.f;
            return glm::length(d);
        };
        const f32 fast = walk(false), slow = walk(true);
        std::snprintf(m, sizeof(m), "игрок за секунду: обычно %.2f блока, замедленный %.2f", (double)fast, (double)slow);
        check(fast > 2.f && slow < fast * 0.7f, m);
    }
    {
        const mobs::MobDef& wi = mr.get(mobs::MOB_WITCH);
        check(wi.style.role == CombatRole::Poisoner && wi.healPeriod > 0.f, "ведьма — отравительница, лечится");
        // Ведьма при 40 % здоровья: когда лечение готовится и когда
        // приходит; `hitAt` — секунда, на которой её бьют (< 0 — не бьют).
        struct Heal { f32 prepAt = -1.f, healedAt = -1.f; };
        auto heal = [&](f32 hitAt) {
            Heal r;
            f32 lastHp = 0.f;
            bool hit = false;
            fight(mobs::MOB_WITCH, 6.f, 4.f, [&](ecs::Registry& reg, ecs::Entity w, ecs::Entity dummy, f32 t) {
                auto* hp = reg.get<ecs::Health>(w);
                const auto* ai = reg.get<mobs::MobAI>(w);
                if (t == 0.f) { hp->current = hp->max * 0.4f; lastHp = hp->current; return; }
                if (r.prepAt < 0.f && ai->healPrep > 0.f) r.prepAt = t;
                if (hitAt >= 0.f && !hit && r.prepAt >= 0.f && t >= r.prepAt + hitAt) {
                    combat::DamageInstance d;
                    d.amount = 2.f;
                    d.sourceEntity = (u32)dummy;
                    combat::applyDamage(reg, w, d);
                    hit = true;
                }
                if (hp->current > lastHp + 0.5f && r.healedAt < 0.f) r.healedAt = t;
                lastHp = hp->current;
            });
            return r;
        };
        const Heal calm = heal(-1.f);
        std::snprintf(m, sizeof(m), "ведьма: готовит лечение с %.2f с, лечится на %.2f с (подготовка %.1f)",
                      (double)calm.prepAt, (double)calm.healedAt, (double)wi.style.healPrep);
        check(calm.prepAt >= 0.f && calm.healedAt >= calm.prepAt + wi.style.healPrep - 0.05f, m);
        const Heal knocked = heal(0.4f);
        std::snprintf(m, sizeof(m), "удар во время подготовки: лечение на %.2f с — сбито",
                      (double)knocked.healedAt);
        check(knocked.prepAt >= 0.f && knocked.healedAt < 0.f, m);
        Heal plain;
        withoutRole(mobs::MOB_WITCH, [&] { plain = heal(-1.f); });
        std::snprintf(m, sizeof(m), "ведьма без роли лечится сразу (на %.2f с), подготовки нет — сверка",
                      (double)plain.healedAt);
        check(plain.prepAt < 0.f && plain.healedAt >= 0.f && plain.healedAt < 0.1f, m);
    }

    // ---- 7. Подача: подготовку видно и слышно ----
    {
        // Поза: та же тварь в тот же миг — в подготовке и без неё —
        // рисуется по-разному.
        auto posesDiffer = [&](u16 mob, auto&& prepare) {
            ecs::Registry reg;
            const ecs::Entity w = mobs::spawnMob(world, reg, mob, dummyAt, 0);
            if (!w.valid()) return false;
            render::MobRenderer rr;
            rr.buildModels();
            rr.rebuild(reg, 1.f);
            const auto calm = rr.frame();
            prepare(*reg.get<mobs::MobAI>(w));
            rr.rebuild(reg, 1.f);
            const auto& prep = rr.frame();
            if (calm.size() != prep.size()) return true;
            for (usize i = 0; i < calm.size(); ++i)
                if (glm::length(calm[i].second.pos - prep[i].second.pos) > 1e-4f ||
                    glm::length(calm[i].second.rot - prep[i].second.rot) > 1e-4f) return true;
            return false;
        };
        check(posesDiffer(mobs::MOB_BOAR, [](mobs::MobAI& ai) {
                  ai.rolePhase = mobs::RolePhase::ChargePrep; ai.roleTime = 0.5f; }),
              "кабан, роющий землю, стоит в своей позе");
        check(posesDiffer(mobs::MOB_WITCH, [](mobs::MobAI& ai) { ai.healPrep = 0.5f; }),
              "ведьма, готовящая лечение, стоит в своей позе");

        // Роет землю — комья из-под ног ещё до броска.
        world::particles().reset();
        u32 atCharge = 0;
        bool seen = false;
        fight(mobs::MOB_BOAR, 7.f, 3.f, [&](ecs::Registry& reg, ecs::Entity w, ecs::Entity, f32) {
            const auto* ai = reg.get<mobs::MobAI>(w);
            if (!seen && ai && ai->rolePhase == mobs::RolePhase::Charge) {
                seen = true;
                atCharge = world::particles().liveCount();
            }
        });
        std::snprintf(m, sizeof(m), "до броска из-под кабана вылетело %u комьев", atCharge);
        check(seen && atCharge > 0, m);
        world::particles().reset();

        // Замедление игрока — свой знак: «клей», а не холод.
        const std::string hud = readSource("app/src/main/cpp/src/ui/ui_system_hud.cpp");
        const std::string ru = readSource("app/src/main/data/content/lang/ru.toml");
        check(hud.find("cfg::tr(\"GLUE\")") != std::string::npos && ru.find("\"GLUE\" = \"КЛЕЙ\"") != std::string::npos,
              "замедление на экране — «КЛЕЙ», не «ЛЁД»");
    }

    // ---- 8. Роли — вместе с архетипами и стаями; по ключам; цена такта ----
    {
        // Стая волков с архетипами: роль загонщика — у каждого, а бьют
        // разом по-прежнему не больше двух.
        // Ключ стаи, в которой архетипы разные.
        u64 gid = 0;
        for (u64 k = 31; k < 400 && gid == 0; ++k) {
            ecs::Registry probe;
            const u64 g = content::creatureIdentity(SEED, k);
            mobs::spawnGroup(world, probe, mobs::MOB_WOLF, dummyAt + glm::vec3(6.f, 0.f, 0.f), g,
                             mobs::GROUP_MAX, 99);
            std::set<u8> kinds;
            auto& pt = probe.pool<mobs::MobTag>();
            for (usize i = 0; i < pt.size(); ++i) kinds.insert(pt.get(pt.entityAt((u32)i))->archetype);
            if (kinds.size() >= 2) gid = g;
        }
        check(gid != 0, "стая с разными архетипами нашлась");
        ecs::Registry reg;
        const ecs::Entity dummy = makeDummy(reg, dummyAt);
        const u32 n = mobs::spawnGroup(world, reg, mobs::MOB_WOLF, dummyAt + glm::vec3(6.f, 0.f, 0.f),
                                       gid, mobs::GROUP_MAX, 99);
        u32 retreats = 0, overTwo = 0, bites = 0;
        f32 lastHp = 1000.f;
        std::set<u8> archetypes;
        auto& tags = reg.pool<mobs::MobTag>();
        for (usize i = 0; i < tags.size(); ++i) archetypes.insert(tags.get(tags.entityAt((u32)i))->archetype);
        for (int i = 0; i < 60 * 10; ++i) {
            mobs::updateMobs(world, reg, sim::one({ dummy, dummyAt }), dt);
            combat::tickStatuses(reg, dt);
            restDummy(reg, dummy);
            u32 attacking = 0;
            auto& ais = reg.pool<mobs::MobAI>();
            for (usize k = 0; k < ais.size(); ++k) {
                const ecs::Entity e = ais.entityAt((u32)k);
                if (ais.get(e)->rolePhase == mobs::RolePhase::Retreat) ++retreats;
                if (const auto* ag = reg.get<ecs::AIAgent>(e); ag && ag->state == ecs::AIAgent::Attack) ++attacking;
            }
            if (attacking > mobs::GROUP_MAX_ATTACKERS) ++overTwo;
            const f32 hpNow = reg.get<ecs::Health>(dummy)->current;
            if (hpNow < lastHp) ++bites;
            lastHp = hpNow;
        }
        std::snprintf(m, sizeof(m), "стая из %u волков (архетипов %zu): укусов %u, тактов в отскоке %u, "
                      "тактов, где бьют больше двух, — %u", n, archetypes.size(), bites, retreats, overTwo);
        check(n >= 2 && archetypes.size() >= 2 && bites >= 3 && retreats > 0 && overTwo * 20 < 600, m);
    }
    {
        // По ключам: тот же бой дважды — те же места и то же здоровье до
        // бита.
        auto trace = [&](u16 mob, f32 dist) {
            std::vector<f32> out;
            fight(mob, dist, 4.f, [&](ecs::Registry& reg, ecs::Entity w, ecs::Entity dummy, f32 t) {
                // Ведьма — раненой: в бою участвует и её лечение.
                if (t == 0.f && mob == mobs::MOB_WITCH)
                    reg.get<ecs::Health>(w)->current = reg.get<ecs::Health>(w)->max * 0.4f;
                const glm::vec3 p = reg.get<ecs::Transform>(w)->position;
                out.push_back(p.x); out.push_back(p.z);
                out.push_back(reg.get<ecs::Health>(dummy)->current);
            });
            return out;
        };
        bool same = true;
        for (const auto& [mob, dist] : std::initializer_list<std::pair<u16, f32>>{
                 { mobs::MOB_WOLF, 3.f }, { mobs::MOB_BOAR, 7.f }, { mobs::MOB_BANDIT, 4.f },
                 { mobs::MOB_SKELETON, 9.f }, { mobs::MOB_GOBLIN, 4.f }, { mobs::MOB_SLIME, 2.f },
                 { mobs::MOB_WITCH, 3.f } }) {
            const auto a = trace(mob, dist), b = trace(mob, dist);
            same = same && a == b && !a.empty();
        }
        check(same, "бой с каждой ролью повторяется до бита: случайность — по ключам");
    }
    {
        // Цена такта: тридцать тварей всех ролей — с ролями и без них.
        const u16 kinds[] = { mobs::MOB_WOLF, mobs::MOB_BOAR, mobs::MOB_BANDIT, mobs::MOB_SKELETON,
                              mobs::MOB_GOBLIN, mobs::MOB_SLIME, mobs::MOB_WITCH };
        auto tick = [&] {
            ecs::Registry reg;
            const ecs::Entity who = makeDummy(reg, dummyAt);
            for (u32 i = 0; i < 30; ++i) {
                const f32 ang = (f32)i * 0.209f;
                mobs::spawnMob(world, reg, kinds[i % 7],
                               dummyAt + glm::vec3(std::cos(ang) * 10.f, 0.f, std::sin(ang) * 10.f), 0);
            }
            const auto t0 = std::chrono::steady_clock::now();
            for (int f = 0; f < 120; ++f) {
                mobs::updateMobs(world, reg, sim::one({ who, dummyAt, glm::vec3(1.f, 0.f, 0.f) }), dt);
                combat::updateProjectiles(world, reg, dt);
            }
            return std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - t0).count();
        };
        f64 roleMs = 1e9, plainMs = 1e9;
        for (int r = 0; r < 3; ++r) roleMs = std::min(roleMs, tick());
        std::vector<std::pair<u16, mobs::MobDef>> keep;
        std::vector<std::string> names;
        for (u16 k : kinds) { keep.push_back({ k, mr.get(k) }); names.push_back(mr.get(k).name); }
        for (usize i = 0; i < keep.size(); ++i) {
            mobs::MobDef plain = keep[i].second;
            plain.style = {};
            mobs::MobRegistry::define(keep[i].first, plain, names[i]);
        }
        for (int r = 0; r < 3; ++r) plainMs = std::min(plainMs, tick());
        for (usize i = 0; i < keep.size(); ++i) mobs::MobRegistry::define(keep[i].first, keep[i].second, names[i]);
        std::snprintf(m, sizeof(m), "120 тактов 30 тварей всех ролей: с ролями %.1f мс, без ролей %.1f мс",
                      roleMs, plainMs);
        check(roleMs < plainMs * 1.5 + 3.0, m);
    }

    // ---- 9. Отход и бросок — не за край: обрыв и вода (долг 3.2.7) ----
    // Последним: ямы портят площадку. Яма — от столбца x0 по ходу dirX
    // на всю ширину: десять блоков вниз (глубже mobs SAFE_DROP) или
    // вода вровень с полом.
    {
        auto pit = [&](i32 x0, i32 dirX, u16 fill) {
            for (i32 z = -30; z <= 30; ++z)
                for (i32 k = 0; k < 14; ++k) {
                    const i32 x = x0 + k * dirX;
                    for (i32 y = F - 10; y < F; ++y) world.setVoxel(x, y, z, fill);
                    world.setVoxel(x, F - 11, z, world::STONE);
                }
        };
        // Самое низкое место твари за бой и самое дальнее по x.
        struct Edge { f32 lowY = 1e9f, farX = -1e9f, nearX = 1e9f; u32 backing = 0, faced = 0; };
        auto track = [&](Edge& r, const glm::vec3& p) {
            r.lowY = std::min(r.lowY, p.y);
            r.farX = std::max(r.farX, p.x);
            r.nearX = std::min(r.nearX, p.x);
        };

        // Волк: укусил — отскакивает к +x, а там с 13-го столбца обрыв.
        pit(13, 1, world::AIR);
        Edge wolf;
        u32 retreatTicks = 0;
        const bool wolfRan = fight(mobs::MOB_WOLF, 3.f, 6.f,
                                   [&](ecs::Registry& reg, ecs::Entity w, ecs::Entity, f32) {
            track(wolf, reg.get<ecs::Transform>(w)->position);
            if (reg.get<mobs::MobAI>(w)->rolePhase == mobs::RolePhase::Retreat) ++retreatTicks;
        });
        std::snprintf(m, sizeof(m), "волк отскакивает к обрыву: тактов отскока %u, ниже пола на %.2f, "
                      "дальше всего — x %.2f (край — 13)", retreatTicks, (double)(F - wolf.lowY),
                      (double)wolf.farX);
        check(wolfRan && retreatTicks > 10 && wolf.lowY > (f32)F - 0.5f && wolf.farX < 13.f, m);

        // Лучник вплотную пятится к +x, а там вода; пятится лицом к цели.
        // Поворот модели — как в представлении (entity::advanceBodies).
        pit(13, 1, world::WATER);
        Edge skel;
        constexpr u32 TURN_TICKS = 15;
        const bool skelRan = fight(mobs::MOB_SKELETON, 2.5f, 4.f,
                                   [&](ecs::Registry& reg, ecs::Entity a, ecs::Entity dummy, f32) {
            const glm::vec3 p = reg.get<ecs::Transform>(a)->position;
            track(skel, p);
            auto* fc = reg.get<ecs::Facing>(a);
            const glm::vec3 v = reg.get<ecs::Velocity>(a)->linear;
            if (!fc) return;
            orient::advanceFacing(*fc, v, dt);
            glm::vec3 to = reg.get<ecs::Transform>(dummy)->position - p; to.y = 0.f;
            const f32 sp = std::sqrt(v.x * v.x + v.z * v.z);
            // Первые такты отхода модель ещё доворачивается — не в счёт.
            if (sp > 0.5f && glm::dot(glm::vec3(v.x, 0.f, v.z), to) < -0.3f * sp * glm::length(to) &&
                ++skel.backing > TURN_TICKS &&
                std::fabs(orient::angleDelta(fc->yaw, std::atan2(to.x, to.z))) < 0.35f)
                ++skel.faced;
        });
        std::snprintf(m, sizeof(m), "лучник пятится к воде: тактов отхода %u, из них лицом к цели %u; "
                      "ниже пола на %.2f, дальше всего — x %.2f (вода — с 13)", skel.backing, skel.faced,
                      (double)(F - skel.lowY), (double)skel.farX);
        check(skelRan && skel.backing > TURN_TICKS + 20 && skel.faced * 10 >= (skel.backing - TURN_TICKS) * 7 &&
                  skel.lowY > (f32)F - 0.5f && skel.farX < 13.f, m);
        pit(13, 1, world::AIR);
        for (i32 z = -30; z <= 30; ++z)
            for (i32 x = 13; x < 27; ++x) world.setVoxel(x, F - 1, z, world::STONE);

        // Кабан: цель уходит с линии броска, он проскакивает — а за ней,
        // с 5-го столбца к −x, обрыв.
        pit(5, -1, world::AIR);
        Edge boar;
        bool stepped = false;
        const bool boarRan = fight(mobs::MOB_BOAR, 7.f, 5.f,
                                   [&](ecs::Registry& reg, ecs::Entity w, ecs::Entity dummy, f32) {
            track(boar, reg.get<ecs::Transform>(w)->position);
            if (!stepped && reg.get<mobs::MobAI>(w)->rolePhase == mobs::RolePhase::Charge) {
                reg.get<ecs::Transform>(dummy)->position.z += 3.f;
                stepped = true;
            }
        });
        std::snprintf(m, sizeof(m), "кабан проскакивает к обрыву: ниже пола на %.2f, ближе всего к "
                      "краю — x %.2f (край — 6)", (double)(F - boar.lowY), (double)boar.nearX);
        check(boarRan && stepped && boar.lowY > (f32)F - 0.5f && boar.nearX > 6.f, m);

        // Кабан проскочил цель на charge_overshoot и тормозит — а на пути
        // торможения, с 3-го столбца к −x, обрыв. Бросок кончается раньше
        // края (на 5,5), съезжает он уже в развороте: стоять обязан и там.
        for (i32 z = -30; z <= 30; ++z) {
            world.setVoxel(5, F - 1, z, world::STONE);
            world.setVoxel(4, F - 1, z, world::STONE);
        }
        Edge slid;
        bool aside = false, turned = false;
        const bool slidRan = fight(mobs::MOB_BOAR, 7.f, 5.f,
                                   [&](ecs::Registry& reg, ecs::Entity w, ecs::Entity dummy, f32) {
            track(slid, reg.get<ecs::Transform>(w)->position);
            const auto phase = reg.get<mobs::MobAI>(w)->rolePhase;
            if (!aside && phase == mobs::RolePhase::Charge) {
                reg.get<ecs::Transform>(dummy)->position.z += 3.f;
                aside = true;
            }
            if (phase == mobs::RolePhase::ChargeTurn) turned = true;
        });
        std::snprintf(m, sizeof(m), "кабан тормозит к обрыву после проскока: разворот — %s, ниже пола на "
                      "%.2f, ближе всего к краю — x %.2f (край — 4)", turned ? "да" : "нет",
                      (double)(F - slid.lowY), (double)slid.nearX);
        check(slidRan && aside && turned && slid.lowY > (f32)F - 0.5f && slid.nearX > 4.f, m);

        // Раненый волк бежит от цели к +x, а там с 14-го столбца обрыв:
        // бегство сворачивает вдоль края (safeStep), а не прыгает с него.
        pit(14, 1, world::AIR);
        Edge fled;
        bool fleeing = false;
        const bool fledRan = fight(mobs::MOB_WOLF, 3.f, 5.f,
                                   [&](ecs::Registry& reg, ecs::Entity w, ecs::Entity, f32 t) {
            auto* hp = reg.get<ecs::Health>(w);
            if (t == 0.f) hp->current = hp->max * 0.2f;
            if (reg.get<ecs::AIAgent>(w)->state == ecs::AIAgent::Flee) fleeing = true;
            // Вдоль ямы (она — от z −30 до 30): обогнув её конец, волк
            // идёт по твёрдому, и дальше x 14 там можно.
            const glm::vec3 wp = reg.get<ecs::Transform>(w)->position;
            fled.lowY = std::min(fled.lowY, wp.y);
            if (std::fabs(wp.z - dummyAt.z) < 20.f) fled.farX = std::max(fled.farX, wp.x);
        });
        std::snprintf(m, sizeof(m), "раненый волк бежит к обрыву: бегство — %s, ниже пола на %.2f, "
                      "дальше всего вдоль ямы — x %.2f (край — 14)", fleeing ? "да" : "нет",
                      (double)(F - fled.lowY), (double)fled.farX);
        check(fledRan && fleeing && fled.lowY > (f32)F - 0.5f && fled.farX < 14.f, m);
    }

    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// «Первые пять минут» (решение автора 8 октября 2026): страж отдаёт
// первое оружие — с ним защита, — и учит парировать; стартовая деревня
// при первом подходе — под нападением, один раз на мир.
// ------------------------------------------------------------
void testGuardTeaches() {
    group("страж учит: первое оружие с защитой, затем парирование");

    world::blocks();
    items::items();
    world::ChunkManager wd(0x6A7Dull, 1);
    ecs::Registry reg;

    auto makePlayer = [&]() {
        const ecs::Entity p = reg.create();
        reg.add(p, ecs::Transform{ glm::vec3(0.5f, 70.f, 0.5f) });
        reg.add(p, progression::Abilities{});
        reg.add(p, npc::ActiveDialogue{});
        reg.add(p, items::Inventory{});
        reg.add(p, combat::EquippedWeapon{});
        return p;
    };
    const ecs::Entity guard = reg.create();
    reg.add(guard, ecs::Transform{ glm::vec3(2.5f, 70.f, 0.5f) });
    npc::NpcTag tag; tag.id = npc::NPC_GUARD;
    reg.add(guard, tag);
    reg.add(guard, npc::NpcAI{});
    const char* root = npc::npcRegistry().get(npc::NPC_GUARD).dialogueRoot;

    auto talk = [&](ecs::Entity p) -> npc::ActiveDialogue* {
        if (!npc::startDialogue(reg, wd, (u32)p, (u32)guard, root)) return nullptr;
        return reg.get<npc::ActiveDialogue>(p);
    };
    auto pick = [&](npc::ActiveDialogue& d, u32 i) {
        const npc::DialogueNode* n = d.findNode(d.currentNodeId);
        if (!n || i >= n->choices.size()) return false;
        const npc::DialogueChoice c = n->choices[i];
        npc::applyChoice(reg, wd, d, c);
        return true;
    };

    // ---- 1. Без защиты — первое оружие ----
    const ecs::Entity p = makePlayer();
    npc::ActiveDialogue* d = talk(p);
    check(d && d->active && d->currentNodeId == 1 && d->nodes.size() == 3,
          "у кого нет защиты, с тем страж говорит об оружии");
    if (!d) return;
    check(pick(*d, 0), "ответ «спасибо» есть");
    auto* ab = reg.get<progression::Abilities>(p);
    const u16 swordWeapon = items::items().get(npc::GUARD_GIFT_ITEM).payload.weaponId;
    check(ab->has(progression::ABILITY_GUARD) && !ab->has(progression::ABILITY_PARRY),
          "с оружием пришла защита, парирования ещё нет");
    check(reg.get<combat::EquippedWeapon>(p)->weaponId == swordWeapon,
          "пустая рука — клинок сразу в ней");
    check(d->active && d->currentNodeId == npc::GUARD_LESSON_NODE, "разговор переходит к уроку");

    // ---- 2. Урок ----
    check(pick(*d, 0) && ab->has(progression::ABILITY_PARRY) && d->currentNodeId == 3,
          "«покажи» — научил парировать");
    npc::endDialogue(reg, (u32)p);
    d = talk(p);
    bool teaches = false;
    if (d)
        for (const npc::DialogueNode& n : d->nodes)
            for (const npc::DialogueChoice& c : n.choices)
                teaches = teaches || c.action == npc::DialogueAction::GiftWeapon ||
                          c.action == npc::DialogueAction::TeachParry;
    check(d && d->active && !teaches, "всему научил — дальше обычный разговор стража");

    // ---- 3. Оружие есть, урока не было — начинает с урока ----
    const ecs::Entity q = makePlayer();
    reg.get<progression::Abilities>(q)->grant(progression::ABILITY_GUARD);
    d = talk(q);
    check(d && d->currentNodeId == npc::GUARD_LESSON_NODE, "кто отказался от урока — страж предложит снова");
    if (d) {
        check(pick(*d, 1) && !reg.get<progression::Abilities>(q)->has(progression::ABILITY_PARRY) &&
              !d->active, "«в другой раз» — без урока");
    }

    // ---- 4. Рука занята, сумка полна — клинок под ноги, не пропадает ----
    const ecs::Entity r = makePlayer();
    reg.get<combat::EquippedWeapon>(r)->weaponId = swordWeapon;
    auto* inv = reg.get<items::Inventory>(r);
    for (u32 i = 0; i < items::INV_TOTAL_SLOTS; ++i) {
        inv->at(i).itemId = items::items().blockToItem(world::STONE);
        inv->at(i).count  = 64;
    }
    const usize before = reg.pool<items::ItemPickup>().size();
    d = talk(r);
    if (d) pick(*d, 0);
    check(reg.get<progression::Abilities>(r)->has(progression::ABILITY_GUARD) &&
          reg.pool<items::ItemPickup>().size() == before + 1,
          "сумка полна — клинок лежит под ногами, защита получена");
}

// ------------------------------------------------------------
// Кузнец объясняет Резонанс (ROADMAP 3.4.1, раздел 5, фазы 2–4; решение
// автора 18 октября 2026): после первого проявления — урок, один раз;
// до проявления и после урока — обычный разговор; объяснённое
// переживает сохранение.
// ------------------------------------------------------------
void testBlacksmithExplainsResonance() {
    group("кузнец объясняет Резонанс после первого проявления, один раз");

    world::blocks();
    items::items();
    world::ChunkManager wd(0x6A7Eull, 1);
    ecs::Registry reg;
    // Участник целиком — его же потом пишет и читает сохранение.
    player::Player pl;
    pl.init(reg, glm::vec3(0.5f, 70.f, 0.5f));
    const ecs::Entity p = pl.entity();
    const ecs::Entity smith = reg.create();
    reg.add(smith, ecs::Transform{ glm::vec3(2.5f, 70.f, 0.5f) });
    npc::NpcTag tag; tag.id = npc::NPC_BLACKSMITH;
    reg.add(smith, tag);
    reg.add(smith, npc::NpcAI{});
    const char* root = npc::npcRegistry().get(npc::NPC_BLACKSMITH).dialogueRoot;
    auto talk = [&]() -> npc::ActiveDialogue* {
        if (!npc::startDialogue(reg, wd, (u32)p, (u32)smith, root)) return nullptr;
        return reg.get<npc::ActiveDialogue>(p);
    };
    auto lesson = [](const npc::ActiveDialogue* d) {
        bool l = false;
        if (d)
            for (const npc::DialogueNode& n : d->nodes)
                for (const npc::DialogueChoice& c : n.choices)
                    l = l || c.action == npc::DialogueAction::LearnResonance;
        return l;
    };
    auto* ab = reg.get<progression::Abilities>(p);

    npc::ActiveDialogue* d = talk();
    check(d && d->active && !lesson(d), "до первого проявления — обычный разговор кузнеца");
    npc::endDialogue(reg, (u32)p);

    ab->awaken();
    // Проявление — ещё в первом бою, голыми руками: урок открывает
    // финишер, а в первом бою его нет (решение автора 8 октября 2026).
    d = talk();
    check(d && d->active && !lesson(d) && !ab->has(progression::ABILITY_FINISHER),
          "проявление в первом бою, защиты ещё нет — кузнец об уроке молчит");
    npc::endDialogue(reg, (u32)p);
    reg.get<npc::ActiveDialogue>(p)->resonanceOffered = false;
    ab->grant(progression::ABILITY_GUARD);   // первое оружие от стража
    d = talk();
    check(d && d->active && d->currentNodeId == 1 && lesson(d),
          "первый бой позади — кузнец говорит о звоне клинка");
    // «Не сейчас» — урок не считается, кузнец скажет снова.
    if (d) {
        const npc::DialogueNode* n = d->findNode(1);
        if (n && n->choices.size() > 1) npc::applyChoice(reg, wd, *d, n->choices[1]);
    }
    check(!ab->resonanceTaught, "«не сейчас» — урока не было");
    npc::endDialogue(reg, (u32)p);
    // Отказался — дальше в этом запуске обычный разговор: ремесло и
    // задания у кузнеца урока не ждут (проверяющий PR #197).
    d = talk();
    check(d && d->active && !lesson(d), "после «не сейчас» — обычный разговор кузнеца");
    npc::endDialogue(reg, (u32)p);
    // Новый запуск — участник создан заново, кузнец напоминает.
    reg.get<npc::ActiveDialogue>(p)->resonanceOffered = false;
    d = talk();
    check(d && d->active && lesson(d), "в новом запуске кузнец напоминает о звоне");
    // Весь разговор — по первому варианту, до конца.
    for (int i = 0; d && d->active && i < 6; ++i) {
        const npc::DialogueNode* n = d->findNode(d->currentNodeId);
        if (!n || n->choices.empty()) break;
        npc::applyChoice(reg, wd, *d, n->choices[0]);
    }
    check(ab->resonanceTaught, "дослушал — кузнец объяснил");
    npc::endDialogue(reg, (u32)p);
    d = talk();
    check(d && d->active && !lesson(d), "объяснил — дальше обычный разговор кузнеца");
    npc::endDialogue(reg, (u32)p);

    // Испытание стали (фазы 4–5; ответы автора 24 октября 2026): урок
    // открывает финишер и даёт одно поручение — выпустить его и сдать
    // кузнецу. Без наград: слово кузнеца, а не плата.
    auto* log = reg.get<quests::QuestLog>(p);
    auto trial = [&]() -> quests::Quest* {
        if (log)
            for (ecs::Entity qe : log->activeQuests)
                if (auto* q = reg.get<quests::Quest>(qe); q && q->tmpl.type == quests::QuestType::Release)
                    return q;
        return nullptr;
    };
    quests::Quest* tq = trial();
    check(ab->has(progression::ABILITY_FINISHER), "урок кузнеца открыл финишер");
    check(tq && tq->isActive() && tq->giverId == reg.stableId(smith) && tq->rewards.xp == 0 &&
              tq->rewards.gold == 0 && tq->rewards.itemBlockId == 0 && tq->rewards.ability == 0,
          "в журнале — испытание кузнеца, сдать ему, без наград");
    check(!quests::offerResonanceTrial(reg, p, reg.stableId(smith)).valid(),
          "испытание одно: второй раз кузнец его не даёт");
    d = talk();
    bool early = false;
    if (d)
        if (const npc::DialogueNode* n = d->findNode(d->currentNodeId))
            for (const npc::DialogueChoice& c : n->choices)
                early = early || c.action == npc::DialogueAction::CompleteQuest;
    check(d && !early, "пока сталь не выпущена — сдавать нечего");
    npc::endDialogue(reg, (u32)p);

    check(quests::notifyFinisherReleased(reg, (u32)p) && tq && tq->isComplete(),
          "выпущенный финишер выполняет испытание");
    auto coins = [&]() -> u32 {
        const auto* inv = reg.get<items::Inventory>(p);
        return inv ? inv->countOf(items::ITEM_GOLD_COIN) : 0;
    };
    const u32 goldBefore = coins();
    // Давший испытание кузнец погиб — сдаётся другому: от испытания не
    // отказаться, и застрять в журнале ему нельзя.
    const ecs::Entity smith2 = reg.create();
    reg.add(smith2, ecs::Transform{ glm::vec3(2.5f, 70.f, 2.5f) });
    reg.add(smith2, tag);
    reg.add(smith2, npc::NpcAI{});
    reg.destroy(smith);
    d = npc::startDialogue(reg, wd, (u32)p, (u32)smith2, root) ? reg.get<npc::ActiveDialogue>(p) : nullptr;
    const npc::DialogueChoice* hand = nullptr;
    if (d)
        if (const npc::DialogueNode* n = d->findNode(d->currentNodeId))
            for (const npc::DialogueChoice& c : n->choices)
                if (c.action == npc::DialogueAction::CompleteQuest) hand = &c;
    check(hand != nullptr, "испытание сдаётся и другому кузнецу");
    if (d && hand) npc::applyChoice(reg, wd, *d, *hand);
    const npc::DialogueNode* said = d ? d->findNode(d->currentNodeId) : nullptr;
    const u32 goldAfter = coins();
    check(said && said->id == npc::STORY_REPLY_NODE &&
              said->text.find("steel answered") != std::string::npos,
          "кузнец отвечает одной репликой: сталь ответила");
    check(!trial() && log && !log->history.empty() &&
              log->history.back().tmpl.type == quests::QuestType::Release && goldAfter == goldBefore,
          "испытание — в истории, денег не прибавилось");
    check(!quests::offerResonanceTrial(reg, p, reg.stableId(smith)).valid(),
          "сданное испытание не повторяется");
    npc::endDialogue(reg, (u32)p);

    // Объяснённое — в сохранении.
    save::ByteWriter w;
    save::serializePlayer(w, reg, p);
    *ab = progression::Abilities{};
    save::ByteReader r(w.data());
    check(save::deserializePlayer(r, reg, p), "участник прочитан обратно");
    ab = reg.get<progression::Abilities>(p);
    check(ab && ab->resonanceAwoken && ab->resonanceTaught,
          "проявление и урок кузнеца пережили сохранение");
}

void testStartVillageRaid() {
    group("деревня в беде: нападение у околицы, одно отбитое на мир");

    world::blocks();
    items::items();
    u64 seed = 0;
    for (u64 s = 1; s < 200 && !seed; ++s)
        if (world::slicePlan(s).at(world::SliceRole::StartVillage).exists) seed = s;
    check(seed != 0, "нашлось зерно со стартовой деревней");
    if (!seed) return;
    const world::SliceSite v = world::slicePlan(seed).at(world::SliceRole::StartVillage);
    const glm::vec3 c{ (f32)v.center.x + 0.5f, (f32)v.center.y, (f32)v.center.z + 0.5f };

    jobs::gJobs.start(2);
    {
        world::ChunkManager world(seed, 3);
        const glm::vec3 near = c + glm::vec3(40.f, 0.f, 0.f);
        bool ready = false;
        for (int i = 0; i < 2000 * SLOW_BUILD && !ready; ++i) {
            world.update(near);
            ready = world.isReadyAt((i32)near.x, (i32)near.z) &&
                    world.isReadyAt(v.center.x, v.center.z) && world.pendingJobs() == 0;
            if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        check(ready, "мир вокруг деревни построен");
        if (!ready) { jobs::gJobs.stop(); return; }

        ecs::Registry reg;
        const ecs::Entity pe = reg.create();
        reg.add(pe, ecs::Transform{ near });
        world::DayCycle day;

        // ---- 1. Издалека — нет ----
        mobs::Spawner far;
        const glm::vec3 away = c + glm::vec3(mobs::Spawner::RAID_TRIGGER + 20.f, 0.f, 0.f);
        far.update(world, reg, sim::one({ pe, away }), day, seed, 0.6f);
        check(far.raidAlive(reg) == 0 && !far.raidHappened(seed), "издалека нападения нет");

        // ---- 2. Подошёл — у околицы твари ----
        mobs::Spawner sp;
        sp.update(world, reg, sim::one({ pe, near }), day, seed, 0.6f);
        const u32 alive = sp.raidAlive(reg);
        check(alive > 0 && alive <= mobs::Spawner::RAID_SIZE && sp.raidHappened(seed),
              "подошёл — у околицы твари");
        bool atEdge = alive > 0;
        const std::vector<ecs::Entity> raiders = sp.raidMobs();
        for (ecs::Entity e : raiders) {
            const auto* tf = reg.get<ecs::Transform>(e);
            if (!tf) continue;
            const f32 dc = glm::length(glm::vec2(tf->position.x - c.x, tf->position.z - c.z));
            if (dc > mobs::Spawner::RAID_EDGE + 8.f) atEdge = false;
        }
        check(atEdge, "твари — у околицы, в пределах, которые держит стража");
        for (int i = 0; i < 6; ++i) sp.update(world, reg, sim::one({ pe, near }), day, seed, 0.6f);
        check(sp.raidAlive(reg) <= alive, "второго нападения нет, пока идёт первое");

        // ---- 3. Отбито — страж зовёт ----
        for (ecs::Entity e : raiders)
            if (auto* h = reg.get<ecs::Health>(e)) h->current = 0.f;
        sp.update(world, reg, sim::one({ pe, near }), day, seed, 0.6f);
        check(sp.takeRaidEnded() && !sp.takeRaidEnded(), "отбито — об этом знают один раз");

        // ---- 4. Один раз на мир — и после загрузки ----
        mobs::Spawner loaded;
        loaded.setSprungKeys(sp.sprungKeys());
        ecs::Registry reg2;
        const ecs::Entity pe2 = reg2.create();
        reg2.add(pe2, ecs::Transform{ near });
        for (int i = 0; i < 4; ++i) loaded.update(world, reg2, sim::one({ pe2, near }), day, seed, 0.6f);
        check(loaded.raidHappened(seed) && loaded.raidAlive(reg2) == 0,
              "после загрузки нападение не повторяется");
        save::ByteWriter w;
        save::serializeSprung(w, &sp);
        mobs::Spawner back;
        save::ByteReader r(w.data());
        check(save::deserializeSprung(r, &back) && back.raidHappened(seed), "сработавшее пишется в сохранение");

        // ---- 5. Прошёл мимо — никто не пал: не отбито ----
        //
        // Участник ушёл, твари нападения оказались дальше
        // DESPAWN_RADIUS от всех, деспавн их убрал. Это не победа:
        // страж не зовёт, ключ цел, и при новом подходе деревня снова
        // в беде (находка проверяющего контрольной точки #173). Уход —
        // настоящий деспавн спавнера, а не destroy из проверки.
        const glm::vec3 farAway = c + glm::vec3(mobs::Spawner::RAID_TRIGGER + 60.f, 0.f, 0.f);
        auto walkAway = [&](mobs::Spawner& s, ecs::Registry& rg, ecs::Entity who,
                            const std::vector<ecs::Entity>& pack) {
            bool gone = false;
            for (int i = 0; i < 20 && !gone; ++i) {
                s.update(world, rg, sim::one({ who, farAway }), day, seed, 0.6f);
                gone = true;
                for (ecs::Entity e : pack) if (rg.alive(e)) gone = false;
            }
            // Ещё такт: досмотр видит пропажу на следующем.
            s.update(world, rg, sim::one({ who, farAway }), day, seed, 0.6f);
            return gone;
        };
        {
            mobs::Spawner lost;
            ecs::Registry reg3;
            const ecs::Entity pe3 = reg3.create();
            reg3.add(pe3, ecs::Transform{ near });
            lost.update(world, reg3, sim::one({ pe3, near }), day, seed, 0.6f);
            const std::vector<ecs::Entity> pack = lost.raidMobs();
            check(!pack.empty(), "ещё одно нападение — проверить уход");
            mobs::Spawner midSave;
            midSave.setSprungKeys(lost.sprungKeys());
            check(!midSave.raidHappened(seed), "сохранение посреди нападения его не сжигает");
            check(walkAway(lost, reg3, pe3, pack), "ушёл — деспавн убрал тварей нападения");
            check(lost.raidMobs().empty() && !lost.takeRaidEnded() && !lost.raidHappened(seed),
                  "ушли, никто не пал, — не отбито: страж не зовёт, ключ цел");
            lost.update(world, reg3, sim::one({ pe3, near }), day, seed, 0.6f);
            check(lost.raidAlive(reg3) > 0, "вернулся — деревня снова в беде");
        }

        // ---- 6. Одна пала, остальные ушли — не отбито ----
        //
        // Стража или участник убили одну тварь, остальных убрал
        // деспавн. Отбито — только когда пали все (решение автора
        // 12 октября 2026): стая, которой дали уйти, не побеждена, и
        // при новом подходе деревня снова в беде.
        {
            mobs::Spawner part;
            ecs::Registry reg4;
            const ecs::Entity pe4 = reg4.create();
            reg4.add(pe4, ecs::Transform{ near });
            part.update(world, reg4, sim::one({ pe4, near }), day, seed, 0.6f);
            const std::vector<ecs::Entity> pack = part.raidMobs();
            check(pack.size() >= 2, "нападение из нескольких тварей");
            if (pack.size() >= 2) {
                if (auto* h = reg4.get<ecs::Health>(pack[0])) h->current = 0.f;
                part.update(world, reg4, sim::one({ pe4, near }), day, seed, 0.6f);
                check(!part.takeRaidEnded() && part.raidMobs().size() == pack.size() - 1,
                      "одна пала — нападение ещё идёт");
                walkAway(part, reg4, pe4, pack);
                check(part.raidMobs().empty() && !part.takeRaidEnded() && !part.raidHappened(seed),
                      "одна пала, остальные ушли — не отбито: страж не зовёт, ключ цел");
                part.update(world, reg4, sim::one({ pe4, near }), day, seed, 0.6f);
                check(part.raidAlive(reg4) > 0, "вернулся — деревня снова в беде");
            }
        }
    }
    jobs::gJobs.stop();
}
