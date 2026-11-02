// ============================================================
// tools/hostcheck/tests_quest.cpp — проверки Galdhold,
// задания, сюжет, диалоги, торговля, репутация.
//
// Общее — tests_common.h, порядок запуска — tests_main.cpp.
// ============================================================
#include "tests_common.h"
#include "world/features.h"
#include "content/stable_kinds.h"
#include "ecs/stable_id.h"
#include "settlement/settlement.h"
#include "mobs/spawner.h"
#include "map/known_map.h"
#include "map/place_words.h"
#include <algorithm>


// ------------------------------------------------------------
// Факел зажигает СДАЧА ЗАДАНИЯ.
//
// Проверки выше спрашивают модуль: умеет ли мир зажечь факел.
// Умеет он и тогда, когда сдача его не зовёт, — ровно так уходила
// мутация прошлой итерации, снявшая одну строку в игровом цикле.
// Поэтому здесь настоящая сдача через applyChoice, в своём мире, где
// ни одного факела ещё нет.
// ------------------------------------------------------------
void testTurnInLightsTheVillage() {
    group("деревня: факел зажигает сдача задания");

    world::blocks();
    items::items();
    jobs::gJobs.start(2);

    constexpr u64 SEED = 0xDEED18ull;
    world::ChunkManager wd(SEED, 2);

    world::VillageSite site{};
    i32 siteSx = 0, siteSz = 0;
    for (i32 sz = -3; sz <= 3 && !site.exists; ++sz)
        for (i32 sx = -3; sx <= 3 && !site.exists; ++sx) {
            const auto v = world::villageAt(sx, sz, SEED, &wd.generator());
            if (v.exists) { site = v; siteSx = sx; siteSz = sz; }
        }
    check(site.exists, "деревня в мире нашлась");
    if (!site.exists) { jobs::gJobs.stop(); return; }
    if (!loadAroundWell(wd, site)) { jobs::gJobs.stop(); return; }

    check(world::villageDeeds(wd, site) == 0, "до сдачи факелов нет");

    ecs::Registry reg;
    // Поселение этой деревни: помощь помнит оно (INTEG-003).
    settlement::Settlements towns;
    reg.setService(&towns);
    settlement::Settlement* town = towns.at(wd.generator(), siteSx, siteSz, SEED);
    check(town != nullptr, "поселение деревни построено");
    if (!town) { reg.setService<settlement::Settlements>(nullptr); jobs::gJobs.stop(); return; }

    const ecs::Entity player = reg.create();
    reg.add(player, ecs::Transform{ glm::vec3((f32)site.center.x,
                                              (f32)site.center.y,
                                              (f32)site.center.z) });
    reg.add(player, items::Inventory{});
    reg.add(player, items::Wallet{});
    reg.add(player, progression::Progression{});
    reg.add(player, factions::Reputation{});
    reg.add(player, quests::QuestLog{});

    // Раздатчик стоит у колодца — то есть в этой деревне, и он её житель.
    const ecs::Entity giver = reg.create();
    reg.add(giver, ecs::Transform{ glm::vec3((f32)site.center.x + 1.f,
                                             (f32)site.center.y,
                                             (f32)site.center.z + 1.f) });
    {
        npc::NpcTag gt;
        gt.id = npc::NPC_QUEST_GIVER;
        gt.home = town->id;
        gt.persistKey = town->residents.empty() ? 1 : town->residents.front().key;
        reg.add(giver, gt);
    }

    quests::Quest q{};
    q.id = quests::nextQuestId();
    q.state = quests::QuestState::Completed;
    q.tmpl.type = quests::QuestType::Explore;
    q.tmpl.difficulty = quests::QuestDifficulty::Easy;
    q.giverId = reg.stableId(giver);
    q.ownerId = reg.stableId(player);
    const ecs::Entity qe = reg.create();
    reg.add(qe, q);
    reg.get<quests::QuestLog>(player)->addActive(qe);

    npc::ActiveDialogue dlg;
    dlg.active = true;
    dlg.playerEntity = (u32)player;
    dlg.npcEntity = (u32)giver;

    npc::DialogueChoice done;
    done.action = npc::DialogueAction::CompleteQuest;
    npc::applyChoice(reg, wd, dlg, done);

    char m[160];
    const u32 after = world::villageDeeds(wd, site);
    std::snprintf(m, sizeof(m), "после сдачи факелов %u", after);
    check(true, m);

    check(reg.get<quests::QuestLog>(player)->activeQuests.empty(),
          "задание сдано");
    check(after == 1, "и деревня отметила это факелом");

    // ---- Помощь помнит поселение, а не факелы (INTEG-003) ----
    //
    // Решение автора 2 ноября 2026: сдача пишет событие Helped в журнал
    // деревни и запоминает участника в помогавших; факелы у колодца —
    // вид следа, памятью они не служат.
    const u64 me = reg.stableId(player);
    check(towns.remembersHelp(town->id, me), "деревня помнит помощь сдавшего");
    {
        bool logged = false;
        for (const settlement::Event& e : town->journal)
            logged = logged || (e.type == settlement::EventType::Helped && e.source == me);
        check(logged, "и в её журнале — событие «деревне помогли»");
    }

    // ---- Житель здоровается иначе — тому, кто помогал (Р3) ----
    //
    // Сравниваются два участника у одного и того же жителя: помогавший и
    // чужой. Сравнение с самим собой «до и после» не годится: реестр
    // диалогов один, и если бы приветствие не зависело от помощи вовсе,
    // такая проверка этого не заметила бы.
    {
        const ecs::Entity villager = reg.create();
        reg.add(villager, ecs::Transform{ glm::vec3((f32)site.center.x + 2.f,
                                                    (f32)site.center.y,
                                                    (f32)site.center.z) });
        npc::NpcTag tag; tag.id = npc::NPC_VILLAGER; tag.persistKey = 7; tag.home = town->id;
        reg.add(villager, tag);
        reg.add(villager, npc::NpcAI{});
        reg.add(player, npc::ActiveDialogue{});
        // Чужой: такой же участник, деревне не помогал.
        const ecs::Entity other = reg.create();
        reg.add(other, ecs::Transform{ glm::vec3((f32)site.center.x, (f32)site.center.y,
                                                 (f32)site.center.z) });
        reg.add(other, items::Inventory{});
        reg.add(other, factions::Reputation{});
        reg.add(other, quests::QuestLog{});
        reg.add(other, npc::ActiveDialogue{});

        const char* root = npc::npcRegistry().get(npc::NPC_VILLAGER).dialogueRoot;
        auto greeting = [&](ecs::Entity who) {
            npc::startDialogue(reg, wd, (u32)who, (u32)villager, root);
            auto* d = reg.get<npc::ActiveDialogue>(who);
            if (!d) return std::string();
            auto* n = d->findNode(d->currentNodeId);
            return n ? n->text : std::string();
        };

        const std::string helped = greeting(player);
        const std::string stranger = greeting(other);
        std::snprintf(m, sizeof(m), "помогавшему: «%s», чужому: «%s»", helped.c_str(), stranger.c_str());
        check(true, m);
        check(!helped.empty() && !stranger.empty(), "оба приветствия не пусты");
        check(helped != stranger, "житель деревни здоровается иначе с тем, кто ей помогал");

        // Факел у колодца, поставленный не сдачей, памяти не даёт...
        for (u32 i = 0; i < world::VILLAGE_DEED_SPOTS; ++i) world::lightVillageDeed(wd, site);
        check(greeting(other) == stranger, "факелы у колодца чужому памяти не дают");
        // ...а снятые факелы её не стирают.
        for (u32 i = 0; i < world::VILLAGE_DEED_SPOTS; ++i) {
            const glm::ivec3 col = world::villageDeedSpot(site, i);
            for (i32 dy = -4; dy <= 4; ++dy)
                if (wd.getVoxel(col.x, site.center.y + dy, col.z) == world::TORCH)
                    wd.setVoxel(col.x, site.center.y + dy, col.z, world::AIR);
        }
        check(world::villageDeeds(wd, site) == 0 && greeting(player) == helped,
              "снятые факелы память о помощи не стирают");
    }

    // А сдача задания раздатчику, стоящему в чистом поле, деревню
    // не трогает: иначе проверка выше проходила бы от чего угодно.
    {
        const glm::ivec3 far{ site.center.x + 4000, site.center.y,
                              site.center.z + 4000 };
        auto* gtf = reg.get<ecs::Transform>(giver);
        gtf->position = glm::vec3((f32)far.x, (f32)far.y, (f32)far.z);

        quests::Quest q2{};
        q2.id = quests::nextQuestId();
        q2.state = quests::QuestState::Completed;
        q2.tmpl.type = quests::QuestType::Explore;
        q2.giverId = reg.stableId(giver);
        q2.ownerId = reg.stableId(player);
        const ecs::Entity qe2 = reg.create();
        reg.add(qe2, q2);
        reg.get<quests::QuestLog>(player)->addActive(qe2);

        dlg.active = true;
        npc::applyChoice(reg, wd, dlg, done);

        check(world::villageDeeds(wd, site) == 0,
              "сдача вдали от деревни её факелов не прибавляет");
    }

    reg.setService<settlement::Settlements>(nullptr);
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
void testFirstStepsGiveAGoal() {
    group("первые минуты: есть что делать");

    world::blocks();
    items::items();
    mobs::mobRegistry();

    char m[220];

    auto freshPlayer = [](ecs::Registry& reg, player::Player& pl) {
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
    };

    // ---- 1. Цель выдаётся, и она не пустая ----
    //
    // Проверяется на нескольких зёрнах: мир у каждого свой, и цель
    // ищется в нём по-настоящему.
    {
        const u64 seeds[] = { 0x5150Bull, 12345ull, 777ull, 2024ull, 99ull };
        u32 without = 0, nameless = 0, unaimed = 0;
        for (u64 sd : seeds) {
            ecs::Registry reg;
            player::Player pl;
            freshPlayer(reg, pl);
            world::ChunkManager wd(sd, 1);

            auto* log = pl.questLog();
            check(log && log->activeQuests.empty(),
                  "новый игрок начинает без заданий");

            const ecs::Entity qe = quests::offerFirstSteps(
                reg, wd, pl.entity(), { 0, 64, 0 });
            if (!qe.valid()) { ++without; continue; }

            const auto* q = reg.get<quests::Quest>(qe);
            if (!q) { ++without; continue; }
            if (quests::questTitle(*q).empty()) ++nameless;

            // У цели должно быть КУДА идти или ЧТО нести. Задание без
            // того и другого — строка в журнале, которую нельзя
            // выполнить.
            const bool aimed =
                (q->tmpl.type == quests::QuestType::Explore &&
                 q->tmpl.targetRadius > 0) ||
                (q->tmpl.type == quests::QuestType::Collect &&
                 q->tmpl.targetBlockId != 0 && q->tmpl.requiredCount > 0);
            if (!aimed) ++unaimed;

            // Принимать не у кого: задание уже на руках.
            check(q->state == quests::QuestState::Active,
                  "первая цель сразу принята");
            check(log->activeQuests.size() == 1,
                  "и лежит в журнале");
        }
        std::snprintf(m, sizeof(m),
                      "цель находится на всех зёрнах (без цели: %u)", without);
        check(without == 0, m);
        check(nameless == 0, "и у неё есть название");
        std::snprintf(m, sizeof(m),
                      "и есть куда идти или что нести (без цели: %u)", unaimed);
        check(unaimed == 0, m);
    }

    // ---- 1b. Запасной путь: людей рядом нет ----
    //
    // Ветка редкая, но достижимая: перебор по миру нашёл точки, где
    // в радиусе трёх суперчанков деревень нет вовсе. Пока проверка
    // брала только обжитые места, ветка не проверялась ни разу —
    // мутация, оставившая запасную цель без предмета, прошла
    // насквозь.
    {
        ecs::Registry reg;
        player::Player pl;
        freshPlayer(reg, pl);
        world::ChunkManager wd(0x5150Bull, 1);

        // Точка найдена перебором для этого зерна.
        const glm::ivec3 far{ -10240, 64, -8448 };
        const ecs::Entity qe = quests::offerFirstSteps(reg, wd, pl.entity(), far);
        check(qe.valid(), "вдали от людей цель всё равно находится");
        if (qe.valid()) {
            const auto* q = reg.get<quests::Quest>(qe);
            check(q && q->tmpl.type == quests::QuestType::Collect,
                  "и это «набрать дерева», а не дорога в никуда");
            std::snprintf(m, sizeof(m),
                          "у запасной цели есть предмет и счёт (%u x%d)",
                          (unsigned)(q ? q->tmpl.targetBlockId : 0),
                          q ? q->tmpl.requiredCount : 0);
            check(q && q->tmpl.targetBlockId != 0 &&
                  q->tmpl.requiredCount > 0, m);
        }
    }

    // ---- 2. Второй раз не выдаётся ----
    //
    // Иначе журнал зарастал бы одинаковыми строками: проверка
    // зовётся из игрового цикла дважды в секунду.
    {
        ecs::Registry reg;
        player::Player pl;
        freshPlayer(reg, pl);
        world::ChunkManager wd(0x5150Bull, 1);

        const ecs::Entity first = quests::offerFirstSteps(
            reg, wd, pl.entity(), { 0, 64, 0 });
        check(first.valid(), "первая выдача прошла");

        u32 extra = 0;
        for (int i = 0; i < 5; ++i)
            if (quests::offerFirstSteps(reg, wd, pl.entity(),
                                        { 0, 64, 0 }).valid()) ++extra;
        std::snprintf(m, sizeof(m), "повторные вызовы ничего не добавляют (%u)",
                      extra);
        check(extra == 0, m);
        check(pl.questLog()->activeQuests.size() == 1,
              "и в журнале по-прежнему одна строка");
    }

    // ---- 3. Занятому игроку не подсказывают ----
    //
    // Журнал не пуст — значит игрок уже нашёл, чем заняться, и
    // навязывать ему первую цель незачем.
    {
        ecs::Registry reg;
        player::Player pl;
        freshPlayer(reg, pl);
        world::ChunkManager wd(0x5150Bull, 1);

        quests::Quest own{};
        own.id = quests::nextQuestId();
        own.state = quests::QuestState::Active;
        own.ownerId = reg.stableId(pl.entity());
        const ecs::Entity oe = reg.create();
        reg.add(oe, own);
        pl.questLog()->addActive(oe);

        check(!quests::offerFirstSteps(reg, wd, pl.entity(),
                                       { 0, 64, 0 }).valid(),
              "занятому игроку первая цель не навязывается");
        check(pl.questLog()->activeQuests.size() == 1,
              "и журнал не растёт");
    }

    // ---- 4. Начатый сюжет тоже считается ----
    {
        ecs::Registry reg;
        player::Player pl;
        freshPlayer(reg, pl);
        world::ChunkManager wd(0x5150Bull, 1);

        reg.add(pl.entity(), quests::StoryProgress{ 1, 0 });
        check(!quests::offerFirstSteps(reg, wd, pl.entity(),
                                       { 0, 64, 0 }).valid(),
              "прошедшему главу сюжета первая цель не нужна");
    }

    // ---- 4b. Игровой цикл её действительно выдаёт ----
    //
    // Проверка по ИСХОДНИКУ, и это вынужденно: игровой цикл на хосте
    // не запускается. Поэтому утверждение выбрано так, чтобы его
    // нельзя было пройти, оставив вызов «для вида»: результат обязан
    // попасть в признак «выдано». Мутация, заменившая присваивание
    // на `true`, вызов оставляла — и грубая проверка на имя функции
    // её пропускала.
    //
    // Выдача — каждому участнику с телом (Р3), и тому, кто вошёл в мир
    // позже: такт спрашивает признак у каждого тела и зовёт выдачу, а
    // признак «выдана» ставит сама выдача — после того, как задание легло
    // в журнал (story.cpp), а не такт. Признак сеанса — выключатель
    // ролика: такт его не ставит (сброс `= false` — не выдача).
    {
        const std::string src = readSource("app/src/main/cpp/src/game/world_session.cpp");
        const std::string st = readSource("app/src/main/cpp/src/quests/story.cpp");
        if (!src.empty() && !st.empty()) {
            const usize given = src.find("quests::firstStepsGiven(registry, t.body->entity())");
            const usize offer = given == std::string::npos ? std::string::npos
                : src.find("quests::offerFirstSteps(registry, *world, t.body->entity(), ip);", given);
            check(given != std::string::npos && offer != std::string::npos && offer - given < 400,
                  "игровой цикл спрашивает о первой цели каждое тело");
            const usize fn = st.find("ecs::Entity offerFirstSteps(");
            const usize add = fn == std::string::npos ? std::string::npos
                : st.find("if (!log->addActive(qe)) { reg.destroy(qe); return {}; }", fn);
            const usize mark = add == std::string::npos ? std::string::npos
                : st.find("if (sp) sp->firstSteps = true;", add);
            const usize next = fn == std::string::npos ? std::string::npos : st.find("\n}\n", fn);
            check(add != std::string::npos && mark != std::string::npos && mark < next,
                  "и признак «выдана» ставит ИМЕННО выдача — когда задание легло в журнал");
            usize sets = 0;
            for (usize at = src.find("firstStepsDone_ ="); at != std::string::npos;
                 at = src.find("firstStepsDone_ =", at + 1)) {
                const usize rhs = src.find_first_not_of(" \t\n", at + 17);
                if (rhs != std::string::npos && src.compare(rhs, 6, "false;") == 0) continue;
                ++sets;
            }
            check(sets == 0, "признак сеанса — выключатель ролика, такт его не ставит");
        }
    }

    // ---- 5. Цель доходит до строки на HUD ----
    //
    // Проверяется НАРИСОВАННОЕ: строка текущей цели берёт задание из
    // журнала, и без задания ей нечего показать — ровно то, что
    // видел игрок в первые минуты.
    {
        constexpr i32 W = 1280, H = 720, DPI = 320;
        const config::Settings savedCfg = config::settingsConst();
        config::settings() = config::Settings{};

        ecs::Registry reg;
        player::Player pl;
        freshPlayer(reg, pl);
        world::ChunkManager wd(0x5150Bull, 1);

        auto trackerVerts = [&]() {
            ui::UiSystem sys;
            sys.setDensityDpi(DPI);
            sys.setScreenSize(W, H);
            sys.screen = ui::Screen::Hud;
            sys.tickUi(1.f / 60.f);
            sys.buildFrame(pl, wd, 60.f);
            const ui::Rect t = sys.layout().questTracker();
            u32 n = 0;
            for (const ui::UiVertex& v : sys.frameVertices()) {
                const f32 px = (v.pos.x * 0.5f + 0.5f) * (f32)W;
                const f32 py = (v.pos.y * 0.5f + 0.5f) * (f32)H;
                if (px >= t.x && px <= t.x + t.w &&
                    py >= t.y && py <= t.y + t.h) ++n;
            }
            return n;
        };

        const u32 empty = trackerVerts();
        quests::offerFirstSteps(reg, wd, pl.entity(), { 0, 64, 0 });
        const u32 withGoal = trackerVerts();
        std::snprintf(m, sizeof(m),
                      "первая цель видна в строке на HUD (вершин %u -> %u)",
                      empty, withGoal);
        check(withGoal > empty, m);

        config::settings() = savedCfg;
    }
}

// ------------------------------------------------------------
// Выбор в диалоге доходит до игры.
//
// Обработчик варианта ответа был пустой лямбдой: нажатие не делало
// ничего, и выйти из разговора можно было только аппаратной кнопкой.
// Функция applyChoice при этом существовала и была покрыта тестами —
// но вызывали её ТОЛЬКО тесты, шесть раз, и ни разу игра. Проверена
// была логика, не проводка, и тесты оставались зелёными.
//
// Поэтому здесь проверяется именно вызов из интерфейса.
// ------------------------------------------------------------
void testDialogueChoiceReachesTheGame() {
    group("диалог: выбор доходит до игры");

    const std::string src = readUiSystemSource();
    if (src.empty()) { check(true, "исходник не найден, проверка пропущена"); return; }
    const usize NONE = std::string::npos;

    const usize dlg = src.find("void UiSystem::drawDialogueScreen(");
    check(dlg != NONE, "экран диалога на месте");
    if (dlg == NONE) return;
    const usize end = src.find("\n}\n", dlg);
    const std::string body = src.substr(dlg, end - dlg);

    // Выбор уходит действием участника: применяет его такт
    // (player::perform), а экран только называет вариант.
    check(body.find("ScreenActionKind::DialogueChoice") != NONE,
          "нажатие на вариант отдаёт выбор игре");
    const std::string act = readSource("app/src/main/cpp/src/player/screen_action.cpp");
    check(act.find("npc::applyChoice(") != NONE, "и игра его применяет");

    // Пустая лямбда — ровно то, чем это было. Её возвращение должно
    // ронять проверку, как бы ни выглядел остальной код.
    check(body.find("pushInteractiveRect(cr, [](){})") == NONE &&
          body.find("pushInteractiveRect(cr, [] () {})") == NONE,
          "обработчик варианта не пустой");

    // Разговор должен и заканчиваться: applyChoice возвращает false,
    // когда диалог закрылся сам, и NPC надо вывести из состояния Talk,
    // а экран разговора — закрыть.
    check(act.find("if (!o.dialogueGoesOn) npc::endDialogue(") != NONE,
          "закончившийся разговор закрывается как положено");
    check(src.find("if (!o.dialogueGoesOn && screen == Screen::Dialogue) resetTo(Screen::Hud);")
              != NONE, "и экран разговора уходит вместе с ним");

    // Выбор относится к той реплике, что была на экране: с ним уходят
    // собеседник и узел, и выбор к сменившемуся узлу не применяется.
    check(body.find("a.dst = (i32)d->currentNodeId;") != NONE &&
          act.find("(i32)d->currentNodeId != a.dst") != NONE,
          "вариант относится к узлу, на который отвечали");
}

// ------------------------------------------------------------
// Форма шаблонов заданий.
//
// Шаблон — это строка формата, и подставляют в неё через printf.
// Порядок и типы аргументов там не проверяет никто: перепутанные,
// они дают не кривой текст, а чтение строки по адресу 5.
//
// Ровно так и было: подстановка передавала (строка, число, строка),
// а описания написаны как «Slay %d %s» — то есть (число, строка).
// Падал КАЖДЫЙ квест «убить» и «собрать», то есть большинство
// заданий в игре. Не всплывало это потому, что ни одна проверка не
// доводила генератор до готового текста.
// ------------------------------------------------------------
void testQuestTemplatesHaveOneShape() {
    group("квесты: у шаблонов одна форма, и подстановка ей отвечает");

    mobs::mobRegistry();

    // Подстановки шаблона по порядку: «%s» — s, «%d» — d.
    auto shape = [](const char* s) {
        std::string out;
        for (const char* p = s; *p; ++p)
            if (p[0] == '%' && (p[1] == 's' || p[1] == 'd')) out += p[1];
        return out;
    };

    // Какие подстановки ждёт шаблон — определяет ТИП задания, а не
    // вкус: questTitle() и questDescription() передают их в этом
    // порядке. «Убить» и «принести» — имя цели и число; «защитить» —
    // кто, где и сколько секунд; «отнести» — что, сколько и кому (дело
    // к жителю, решение автора 22 октября 2026); остальным — ничего.
    // Шаблон, просящий больше или в другом порядке, читает не тот
    // аргумент.
    //
    // Так уже было: два шаблона «дойти» просили «%s», и игрок видел
    // в журнале проценты с эс — подстановки для них не делали вовсе.
    auto wants = [](quests::QuestType ty, std::string& title, std::string& desc) {
        const bool named = ty == quests::QuestType::Kill || ty == quests::QuestType::Collect;
        title = named ? "s" : "";
        desc  = named ? "sd"
              : ty == quests::QuestType::Defend  ? "ssd"
              : ty == quests::QuestType::Deliver ? "sds" : "";
    };

    int titlesBad = 0, descsBad = 0, checked = 0;
    for (u8 t = 0; t < (u8)quests::QuestType::Count; ++t)
        for (u8 d = 0; d < (u8)quests::QuestDifficulty::Count; ++d) {
            const auto ty = (quests::QuestType)t;
            const auto& def = quests::questTemplates().get(
                ty, (quests::QuestDifficulty)d);
            if (!def.titlePattern || !def.descPattern) continue;
            ++checked;
            std::string wantTitle, wantDesc;
            wants(ty, wantTitle, wantDesc);
            if (shape(def.titlePattern) != wantTitle) ++titlesBad;
            if (shape(def.descPattern) != wantDesc) ++descsBad;
        }
    {
        char m[140];
        std::snprintf(m, sizeof(m),
                      "шаблонов проверено %d, кривых заголовков %d, описаний %d",
                      checked, titlesBad, descsBad);
        check(true, m);
    }
    check(checked >= 20, "шаблоны есть, и их много");
    check(titlesBad == 0, "заголовок просит ровно то, что ему дают");
    check(descsBad == 0, "и описание тоже: те подстановки и в том порядке, что ему дают");

    // И у всякого моба есть имя: его подставляют в текст, а нулевой
    // указатель там валит игру в printf, далеко от места ошибки.
    int nameless = 0;
    for (u16 id = 0; id < mobs::MOB_COUNT; ++id)
        if (mobs::mobRegistry().get(id).name == nullptr) ++nameless;
    check(nameless == 0, "у всякого моба есть имя, включая «никого»");
}

// ------------------------------------------------------------
void testStoryChainRunsInOrder() {
    group("сюжет: цепочка глав, идущих одна за другой");

    world::blocks();
    items::items();
    mobs::mobRegistry();

    constexpr u64 SEED = 0x5707;
    world::ChunkManager world(SEED, 1);
    const auto& gen = world.generator();

    // Место, вокруг которого есть всё, что требуют главы: деревня,
    // Чёрный лес, замок, руины и логово. Ищем его честно — цепочка
    // иначе просто не выдастся, и проверка ничего не скажет.
    glm::ivec3 home{ 0, 64, 0 };
    bool rich = false;
    for (i32 sz = -10; sz <= 10 && !rich; ++sz)
        for (i32 sx = -10; sx <= 10 && !rich; ++sx) {
            const auto v = world::villageAt(sx, sz, SEED, &gen);
            if (!v.exists) continue;
            home = v.center;
            rich = true;
        }
    check(rich, "деревня, от которой начинается путь, найдена");
    if (!rich) return;

    ecs::Registry reg;
    const ecs::Entity player = reg.create();
    reg.add(player, ecs::Transform{});
    reg.add(player, quests::QuestLog{});

    // ---- 1. Глава выдаётся одна и та же, пока не сдана ----
    const ecs::Entity q1 = quests::offerStoryChapter(reg, world, player, home);
    check(q1.valid(), "первая глава выдана");
    if (!q1.valid()) return;

    auto* sp = reg.get<quests::StoryProgress>(player);
    check(sp != nullptr, "продвижение по цепочке записано на игрока");
    if (!sp) return;
    // Первая глава — нужда деревни раздатчика (С3); раздатчика с
    // деревней здесь нет, просить не о чем — она пропущена.
    check(sp->chapter == 1 && quests::storyChapter(0).goal == quests::StoryGoal::Need,
          "глава «нужда» без деревни пропущена — пройдено ровно ею");
    check(sp->activeId != 0, "а следующая уже на руках");

    const ecs::Entity again = quests::offerStoryChapter(reg, world, player, home);
    check(!again.valid(),
          "пока глава на руках, вторую не выдают");

    auto* qq = reg.get<quests::Quest>(q1);
    check(qq != nullptr, "задание первой главы существует");
    if (!qq) return;
    check(qq->isStory(), "и оно помечено сюжетным");
    check(qq->storyChapter == 1, "это глава за нуждой — дорога к соседям");
    check(!quests::questTitle(*qq).empty(), "у главы есть название");
    check(!quests::questDescription(*qq).empty(), "и текст");
    check(qq->rewards.xp > 0, "и награда");

    // Цель первой главы — НАСТОЯЩАЯ деревня, а не точка в поле.
    {
        const i32 sx = (i32)std::floor((f32)qq->tmpl.targetLocation.x / 256.f);
        const i32 sz = (i32)std::floor((f32)qq->tmpl.targetLocation.z / 256.f);
        const auto v = world::villageAt(sx, sz, SEED, &gen);
        check(v.exists, "первая глава ведёт в настоящую деревню");
        if (v.exists)
            check(v.center == qq->tmpl.targetLocation, "и ровно в ту, что там стоит");
        const i32 dd = std::abs(qq->tmpl.targetLocation.x - home.x) +
                       std::abs(qq->tmpl.targetLocation.z - home.z);
        check(dd > 80, "и не в ту, из которой вышли");
    }

    // ---- 2. Сдача двигает цепочку ----
    //
    // Двигает именно СДАЧА: дойти до места мало, надо вернуться и
    // рассказать. Иначе следующая глава выдавалась бы посреди леса.
    check(!quests::completeStoryChapter(reg, player, 999999u),
          "чужой квест цепочку не двигает");
    check(sp->chapter == 1, "и глава не сменилась");

    check(quests::completeStoryChapter(reg, player, qq->id),
          "сдача главы принята");
    check(sp->chapter == 2, "цепочка сдвинулась");
    check(sp->activeId == 0, "и рук снова свободны");

    // ---- 3. Дальше идут следующие главы, а не та же ----
    int handed = 2;   // пропущенная нужда и дорога
    const u8 chapters = quests::storyChapterCount();
    u8 seen[quests::STORY_CHAPTERS_MAX] = { 1, 1 };
    for (u8 i = 2; i < chapters; ++i) {
        const ecs::Entity qe = quests::offerStoryChapter(reg, world, player, home);
        if (!qe.valid()) break;   // нужного места рядом нет — честно
        auto* q = reg.get<quests::Quest>(qe);
        if (!q) break;
        check(q->storyChapter == i, "выдаётся следующая глава, а не прежняя");
        if (q->storyChapter < chapters) seen[q->storyChapter] = 1;
        quests::completeStoryChapter(reg, player, q->id);
        ++handed;
    }
    {
        char m[140];
        std::snprintf(m, sizeof(m), "глав выдано и сдано %d из %d",
                      handed, (int)chapters);
        check(true, m);
    }
    check(handed >= 3, "цепочка идёт дальше первой главы");

    // ---- 4. Пройденная цепочка не начинается заново ----
    if (handed == (int)chapters) {
        check(quests::storyFinished(reg, player), "цепочка пройдена");
        check(!quests::offerStoryChapter(reg, world, player, home).valid(),
              "и по второму разу её не выдают");
    }

    // ---- 5. Главы разные, и текст у них свой ----
    {
        const char* prev = quests::storyChapter(0).title;
        int distinct = 1;
        for (u8 i = 1; i < chapters; ++i) {
            const auto& c = quests::storyChapter(i);
            check(c.title[0] != '\0', "у главы есть название");
            check(c.text[0] != '\0', "и текст");
            if (std::strcmp(c.title, prev) != 0) ++distinct;
            prev = c.title;
        }
        check(distinct == (int)chapters,
              "все главы названы по-разному");
        // Запрос за пределы цепочки не падает, а отдаёт последнюю.
        check(std::strcmp(quests::storyChapter(200).title,
                          quests::storyChapter(chapters - 1).title) == 0,
              "за концом цепочки отдают последнюю главу, а не мусор");
    }

    // ---- 6. Глава переживает сохранение ----
    {
        ecs::Registry reg2;
        const ecs::Entity p2 = reg2.create();
        reg2.add(p2, ecs::Transform{});
        reg2.add(p2, quests::QuestLog{});

        save::ByteWriter w;
        save::serializePlayer(w, reg, player);
        save::ByteReader r(w.data());
        check(save::deserializePlayer(r, reg2, p2), "игрок прочитан обратно");
        auto* sp2 = reg2.get<quests::StoryProgress>(p2);
        check(sp2 != nullptr, "продвижение по цепочке прочитано");
        if (sp2) check(sp2->chapter == sp->chapter,
                       "и глава та же, что была");
    }

    // ---- 7. Побочные квесты никуда не делись ----
    //
    // Цепочка не должна вытеснять обычные поручения: «доп. квесты»
    // — половина задания.
    {
        ecs::Registry sreg;
        const ecs::Entity sp3 = sreg.create();
        sreg.add(sp3, ecs::Transform{});
        quests::QuestGenOptions opts{};
        opts.giverPos     = home;
        opts.playerLevel  = 2;
        opts.allowKill    = true;
        opts.allowCollect = true;
        opts.allowExplore = true;
        opts.seed         = 4242;
        const ecs::Entity se = quests::generateQuest(sreg, world, opts);
        auto* sq = sreg.get<quests::Quest>(se);
        check(sq != nullptr, "побочное поручение выдаётся по-прежнему");
        if (sq) check(!sq->isStory(), "и сюжетным оно не притворяется");
    }
}

// ------------------------------------------------------------
void testSecretTreasureAndItsQuest() {
    group("тайник: замурованный клад под руинами и подсказка к нему");

    world::blocks();
    items::items();

    constexpr u64 SEED = 0x7EA5;
    jobs::gJobs.start(2);
    world::ChunkManager world(SEED, 2);
    const auto& gen = world.generator();

    // ---- 1. Тайники есть, и лежат они под руинами ----
    world::TreasureSite site;
    int found = 0, cells = 0, notRuin = 0;
    for (i32 sz = -12; sz <= 12; ++sz)
        for (i32 sx = -12; sx <= 12; ++sx) {
            ++cells;
            const auto t = world::treasureAt(sx, sz, SEED, &gen);
            if (!t.exists) continue;
            ++found;
            // Под руинами, а не где попало: деревня, подземелье и
            // замок — чужие места.
            if (world::villageAt(sx, sz, SEED, &gen).exists ||
                world::dungeonAt(sx, sz, SEED, gen).exists ||
                world::treeDungeonAt(sx, sz, SEED, &gen).exists)
                ++notRuin;
            if (!site.exists) site = t;
        }
    {
        char m[140];
        std::snprintf(m, sizeof(m), "ячеек %d, тайников %d, не под руинами %d",
                      cells, found, notRuin);
        check(true, m);
    }
    check(found > 10, "тайники в мире есть");
    check(notRuin == 0, "и ни один не лёг под чужую постройку");
    check(site.exists, "тайник для разбора найден");
    if (!site.exists) { jobs::gJobs.stop(); return; }

    // ---- 2. Камера замурована ----
    //
    // Ни хода, ни лестницы: добираются сверху, разобрав землю. Это и
    // делает клад кладом, а не комнатой с сундуком.
    {
        const i32 cxc = (i32)std::floor((f32)site.center.x / world::CHUNK_SIZE);
        const i32 czc = (i32)std::floor((f32)site.center.z / world::CHUNK_SIZE);
        std::map<std::pair<i32, i32>, std::unique_ptr<world::Chunk>> cache;
        std::vector<world::TerrainGenerator::Column> cols;
        auto blockAt = [&](i32 wx, i32 wy, i32 wz) -> u16 {
            const i32 cx = (i32)std::floor((f32)wx / world::CHUNK_SIZE);
            const i32 cz = (i32)std::floor((f32)wz / world::CHUNK_SIZE);
            auto key = std::make_pair(cx, cz);
            auto it = cache.find(key);
            if (it == cache.end()) {
                auto ch = std::make_unique<world::Chunk>();
                ch->coord = { cx, 0, cz };
                world::computeChunkColumns(gen, cx, cz, cols);
                world::generateChunkVoxels(*ch, gen, cols.data(), SEED);
                it = cache.emplace(key, std::move(ch)).first;
            }
            const i32 lx = wx - cx * world::CHUNK_SIZE;
            const i32 lz = wz - cz * world::CHUNK_SIZE;
            if (!it->second->inBounds(lx, wy, lz)) return world::AIR;
            return it->second->at(lx, wy, lz);
        };
        (void)cxc; (void)czc;

        const i32 CX = site.center.x, CY = site.center.y, CZ = site.center.z;
        check(blockAt(CX, CY + 1, CZ) == world::AIR, "внутри камеры пусто");

        // Свод и стены — камень по всему обводу.
        int shell = 0, holes = 0;
        for (i32 dx = -3; dx <= 3; ++dx)
            for (i32 dz = -3; dz <= 3; ++dz) {
                if (std::abs(dx) == 3 || std::abs(dz) == 3) {
                    // Стена
                    for (i32 y = CY; y < CY + 3; ++y)
                        (blockAt(CX + dx, y, CZ + dz) == world::STONE) ? ++shell
                                                                       : ++holes;
                } else {
                    // Свод
                    (blockAt(CX + dx, CY + 3, CZ + dz) == world::STONE) ? ++shell
                                                                       : ++holes;
                }
            }
        char m[140];
        std::snprintf(m, sizeof(m), "обвод камеры: камня %d, дыр %d", shell, holes);
        check(true, m);
        check(shell > 40, "камера обнесена камнем");
        check(holes == 0, "и замурована без единого лаза");

        // Золотая жила и фонарь — то, ради чего копали.
        int gold = 0;
        for (i32 dx = -2; dx <= 2; ++dx)
            for (i32 dz = -2; dz <= 2; ++dz)
                if (blockAt(CX + dx, CY, CZ + dz) == world::GOLD_ORE) ++gold;
        check(gold >= 4, "на полу камеры золотая жила");
        check(blockAt(CX, CY + 2, CZ) == world::LANTERN,
              "и фонарь, иначе камера — чёрный куб");

        // Клад лежит ГЛУБОКО: сверху земля, а не воздух.
        const i32 top = gen.surfaceHeight(CX, CZ);
        char dm[120];
        std::snprintf(dm, sizeof(dm), "поверхность на %d, камера на %d", top, CY);
        check(true, dm);
        check(top - (CY + 3) >= 2, "между сводом и травой есть что копать");
    }

    // ---- 3. Докопавшемуся высыпается добро ----
    {
        ecs::Registry reg;
        hazards::TreasureKeeper keeper;
        const glm::vec3 inside{ (f32)site.center.x + 0.5f,
                                (f32)site.center.y,
                                (f32)site.center.z + 0.5f };
        const glm::vec3 far = inside + glm::vec3(60.f, 0.f, 60.f);

        check(keeper.update(world, reg, sim::one({ ecs::Entity{}, far }), SEED) == 0,
              "издали клад не открывается");
        audio::SoundRegistry::instance().init(48000);
        audio::AudioEngine snd;
        audio::events().setEngine(&snd);
        audio::events().uiClick();
        const u32 spilled = keeper.update(world, reg, sim::one({ ecs::Entity{}, inside }), SEED);
        check(audio::events().lastSound() == audio::SOUND_SPILL,
              "высыпанное слышно своим звуком (ROADMAP 3.3.8)");
        audio::events().setEngine(nullptr);
        {
            char m[120];
            std::snprintf(m, sizeof(m), "в камере высыпалось стопок: %u", spilled);
            check(true, m);
        }
        check(spilled >= 3, "дошедшему высыпается добро");
        check(keeper.openedCount() == 1, "тайник помечен вскрытым");

        // Второй раз тот же клад не наполняется: иначе это не клад,
        // а бесконечный источник золота.
        const u32 again = keeper.update(world, reg, sim::one({ ecs::Entity{}, inside }), SEED);
        check(again == 0, "вскрытый клад второй раз не наполняется");

        // И переживает сохранение: докопался, вышел, загрузился —
        // и копай то же место снова было бы то же самое.
        {
            save::ByteWriter w;
            save::serializeTreasures(w, keeper);
            hazards::TreasureKeeper k2;
            save::ByteReader r(w.data());
            check(save::deserializeTreasures(r, k2), "список вскрытых прочитан");
            check(k2.openedCount() == 1, "и в нём тот же тайник");
            ecs::Registry reg2;
            check(k2.update(world, reg2, sim::one({ ecs::Entity{}, inside }), SEED) == 0,
                  "после загрузки вскрытый клад пуст");
        }
    }

    // ---- 4. Подсказка ведёт к настоящему кладу ----
    {
        ecs::Registry reg;
        const glm::ivec3 giver{ site.center.x + 120, site.center.y, site.center.z + 90 };

        // Ближайший тайник — это он и есть.
        const auto near = world::nearestTreasure(giver, SEED, &gen, 900);
        check(near.exists, "по подсказке ближайший тайник находится");
        if (near.exists) {
            const i32 dd = std::abs(near.center.x - giver.x) +
                           std::abs(near.center.z - giver.z);
            check(dd <= 900, "и он в пределах, о которых спрашивали");
        }

        quests::QuestGenOptions opts{};
        opts.giverPos      = giver;
        opts.playerLevel   = 3;
        opts.allowKill     = false;
        opts.allowCollect  = false;
        opts.allowExplore  = false;
        opts.allowTreasure = true;
        opts.seed          = 12345;

        const ecs::Entity qe = quests::generateQuest(reg, world, opts);
        auto* q = reg.get<quests::Quest>(qe);
        check(q != nullptr, "задание выдано");
        if (q) {
            check(q->tmpl.type == quests::QuestType::Treasure,
                  "и это именно подсказка к тайнику");
            const auto real = world::treasureAt(
                (i32)std::floor((f32)q->tmpl.targetLocation.x / 256.f),
                (i32)std::floor((f32)q->tmpl.targetLocation.z / 256.f),
                SEED, &gen);
            check(real.exists, "цель задания — настоящий тайник, а не точка в поле");
            if (real.exists)
                check(real.center == q->tmpl.targetLocation,
                      "и ровно тот, что лежит в мире");
            check(q->tmpl.targetRadius <= 4,
                  "радиус такой, что надо докопаться, а не пройти поверху");
            check(!quests::questDescription(*q).empty(),
                  "подсказка не пустая");
        }
    }

    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// «Разведка» — к настоящему месту (3.3.4, шаг 6.2; решение автора
// 21 октября 2026). Прежде она звала в случайную точку кольца, которую
// без координат было не найти, а координат задание больше не называет.
// Теперь цель — место из map::placesIn, которого участник не знает, на
// расстоянии по сложности; знает всё вокруг — разведки нет вовсе.
// ------------------------------------------------------------
// Предложение задания — своё у каждого участника (Р3): «Разведка»
// строится по карте того, кто спросил, и прежде раздатчик держал одно
// предложение на всех — второму участнику он предлагал то, что
// построил по знанию первого (проверяющий PR #198).
// ------------------------------------------------------------
void testQuestOfferPerParticipant() {
    group("предложение задания — своё у каждого участника (Р3)");
    world::blocks();
    items::items();
    constexpr u64 SEED = 0x5C0E7ull;
    if (!jobs::gJobs.running()) jobs::gJobs.start(2);
    world::ChunkManager world(SEED, 2);
    const auto& gen = world.generator();
    const glm::vec3 at{ 0.5f, (f32)gen.surfaceHeight(0, 0) + 1.f, 0.5f };
    // Первый знает всё вокруг — ему разведки нет; второй не знает ничего.
    map::KnownMap all;
    for (i32 sz = -7; sz <= 7; ++sz)
        for (i32 sx = -7; sx <= 7; ++sx)
            for (const map::Place& p : map::placesIn(sx, sz, SEED, gen)) all.learn(p, map::KNOWN_SEEN);
    const char* root = npc::npcRegistry().get(npc::NPC_QUEST_GIVER).dialogueRoot;
    u32 givers = 0, own = 0, kept = 0, knownExplores = 0, freshExplores = 0, accepted = 0;
    for (u32 g = 0; g < 24; ++g) {
        ecs::Registry reg;
        auto participant = [&](const map::KnownMap* km) {
            const ecs::Entity e = reg.create();
            reg.add(e, ecs::Transform{ at });
            reg.add(e, quests::QuestLog{});
            reg.add(e, npc::ActiveDialogue{});
            // Цепочка пройдена: раздатчик предлагает побочное поручение,
            // а не очередную главу.
            quests::StoryProgress done;
            done.chapter = quests::STORY_CHAPTERS_MAX;
            reg.add(e, done);
            if (km) reg.add(e, *km);
            return e;
        };
        const ecs::Entity knows = participant(&all), fresh = participant(nullptr);
        const ecs::Entity giver = reg.create();
        reg.setStableId(giver, 0x6100ull + g);
        reg.add(giver, ecs::Transform{ at + glm::vec3(1.f, 0.f, 0.f) });
        npc::NpcTag tag;
        tag.id = npc::NPC_QUEST_GIVER;
        reg.add(giver, tag);
        reg.add(giver, npc::NpcAI{});
        if (!npc::startDialogue(reg, world, (u32)knows, (u32)giver, root)) continue;
        const u32 first = reg.get<npc::NpcAI>(giver)->offeredTo(reg.stableId(knows));
        if (!npc::startDialogue(reg, world, (u32)fresh, (u32)giver, root)) continue;
        const npc::NpcAI& ai = *reg.get<npc::NpcAI>(giver);
        const u32 second = ai.offeredTo(reg.stableId(fresh));
        const auto* q1 = reg.get<quests::Quest>(first);
        const auto* q2 = reg.get<quests::Quest>(second);
        if (!q1 || !q2) continue;
        ++givers;
        own += first != second;
        kept += ai.offeredTo(reg.stableId(knows)) == first;
        knownExplores += q1->tmpl.type == quests::QuestType::Explore;
        freshExplores += q2->tmpl.type == quests::QuestType::Explore;
        // Взял своё — своё и снято; чужое предложение остаётся.
        npc::DialogueChoice take{};
        take.action = npc::DialogueAction::AcceptQuest;
        if (auto* d = reg.get<npc::ActiveDialogue>(fresh)) npc::applyChoice(reg, world, *d, take);
        accepted += q2->state == quests::QuestState::Active && ai.offeredTo(reg.stableId(fresh)) == 0 &&
                    ai.offeredTo(reg.stableId(knows)) == first;
    }
    char m[200];
    std::snprintf(m, sizeof(m), "раздатчиков %u: у второго своё предложение %u, первому прежнее %u",
                  givers, own, kept);
    check(givers >= 12 && own == givers && kept == givers, m);
    std::snprintf(m, sizeof(m), "разведка — по знанию спросившего: знающему всё — %u, новичку — %u",
                  knownExplores, freshExplores);
    check(knownExplores == 0 && freshExplores > 0, m);
    std::snprintf(m, sizeof(m), "взял своё — снято только его предложение (%u из %u)", accepted, givers);
    check(accepted == givers, m);
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
void testExploreLeadsToARealPlace() {
    group("разведка: к настоящему месту, которого игрок не знает");
    world::blocks();
    items::items();
    constexpr u64 SEED = 0x5C0E7ull;
    jobs::gJobs.start(2);
    world::ChunkManager world(SEED, 2);
    const auto& gen = world.generator();
    const glm::ivec3 giver{ 0, gen.surfaceHeight(0, 0), 0 };

    auto generate = [&](u64 s, const map::KnownMap* known, ecs::Registry& reg) {
        quests::QuestGenOptions opts{};
        opts.giverPos     = giver;
        opts.playerLevel  = 1 + (u32)(s % 12);
        opts.allowKill    = false;
        opts.allowCollect = false;
        opts.allowExplore = true;
        opts.seed         = s * 7919ull;
        opts.known        = known;
        return reg.get<quests::Quest>(quests::generateQuest(reg, world, opts));
    };

    u32 explores = 0, real = 0, ranged = 0, worded = 0, other = 0;
    map::Place firstPlace{};
    u64 firstSeed = 0;
    for (u64 s = 1; s <= 60; ++s) {
        ecs::Registry reg;
        const quests::Quest* q = generate(s, nullptr, reg);
        if (!q) continue;
        if (q->tmpl.type != quests::QuestType::Explore) {
            if (q->tmpl.type != quests::QuestType::Collect) ++other;
            continue;
        }
        ++explores;
        map::Place p{};
        if (map::questPlace(*q, SEED, gen, p) && p.at == q->tmpl.targetLocation) {
            ++real;
            if (firstSeed == 0) { firstSeed = s; firstPlace = p; }
        }
        const f32 dx = (f32)(q->tmpl.targetLocation.x - giver.x);
        const f32 dz = (f32)(q->tmpl.targetLocation.z - giver.z);
        const f32 d = std::sqrt(dx * dx + dz * dz);
        if (d > (f32)map::DISCOVER_RADIUS && d <= 900.f) ++ranged;
        const std::string way = map::questWay(*q, nullptr, glm::vec3(giver), SEED, gen);
        if (!way.empty() && std::none_of(way.begin(), way.end(),
                                         [](char ch) { return ch >= '0' && ch <= '9'; }))
            ++worded;
    }
    char mm[200];
    std::snprintf(mm, sizeof(mm), "разведок %u из 60 — каждая к месту, что стоит в мире (%u)",
                  explores, real);
    check(explores > 0 && real == explores, mm);
    check(ranged == explores, "место — не у самого раздатчика и не за краем самой дальней разведки");
    check(worded == explores, "и названо словами, без единой цифры");
    check(other == 0, "без места разведка становится «принеси», а не чем-то ещё");

    // Знает это место — зовёт к другому.
    if (firstSeed != 0) {
        map::KnownMap km;
        km.learn(firstPlace, map::KNOWN_SEEN);
        ecs::Registry reg;
        const quests::Quest* q = generate(firstSeed, &km, reg);
        check(q && (q->tmpl.type != quests::QuestType::Explore ||
                    q->tmpl.targetLocation != firstPlace.at),
              "известное место в разведку не зовёт");
    }
    // Знает всё вокруг — разведки нет.
    map::KnownMap all;
    for (i32 sz = -7; sz <= 7; ++sz)
        for (i32 sx = -7; sx <= 7; ++sx)
            for (const map::Place& p : map::placesIn(sx, sz, SEED, gen)) all.learn(p, map::KNOWN_SEEN);
    u32 stillExplore = 0;
    for (u64 s = 1; s <= 30; ++s) {
        ecs::Registry reg;
        const quests::Quest* q = generate(s, &all, reg);
        if (q && q->tmpl.type == quests::QuestType::Explore) ++stillExplore;
    }
    check(stillExplore == 0, "всё вокруг знакомо — разведки житель не даёт");

    jobs::gJobs.stop();
}

// ------------------------------------------------------------
void testReputationCanBeLost() {
    group("репутация: за убийство приходит счёт");

    world::blocks();
    items::items();
    npc::npcRegistry();

    // Часы мира: распорядок жителя считается по ним. По умолчанию они
    // стоят на 0.30 суток — рабочие часы, как было до распорядка.
    world::DayCycle day;

    world::ChunkManager world(0x5EED, 1);

    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
    const ecs::Entity player = pl.entity();

    auto* rep = reg.get<factions::Reputation>(player);
    check(rep != nullptr, "репутация у игрока есть");
    if (!rep) return;
    check(rep->tier(factions::FactionId::Villagers) ==
          factions::ReputationTier::Neutral, "и начинается с нейтралитета");

    auto makeNpc = [&](u16 typeId, const glm::vec3& at) {
        const ecs::Entity e = reg.create();
        ecs::Transform tf; tf.position = at;
        reg.add(e, tf);
        reg.add(e, ecs::Velocity{});
        const auto& def = npc::npcRegistry().get(typeId);
        reg.add(e, ecs::Health{ def.maxHealth, def.maxHealth, 0.f, 0.f });
        reg.add(e, ecs::Kind{ ecs::EntityKind::NPC });
        reg.add(e, ecs::NPCTag{});
        combat::Combatant cmb;
        cmb.faction = combat::Faction::NPC;
        reg.add(e, cmb);
        reg.add(e, combat::StatusEffects{});
        npc::NpcTag tag; tag.id = typeId; tag.persistKey = 1000 + (u64)typeId;
        reg.add(e, tag);
        npc::NpcAI ai; ai.homePos = at; ai.state = npc::NpcAI::Idle;
        reg.add(e, ai);
        return e;
    };

    auto murder = [&]() {
        const ecs::Entity v = makeNpc(npc::NPC_VILLAGER, glm::vec3(2.f, 64.f, 0.f));
        combat::DamageInstance dmg{};
        dmg.amount       = 9999.f;
        dmg.type         = combat::DamageType::Physical;
        dmg.sourceEntity = (u32)player;
        combat::applyDamage(reg, v, dmg);
    };

    // ---- Одно убийство: цена известна и тир поехал вниз ----
    murder();
    check(rep->get(factions::FactionId::Villagers) == -factions::REP_MURDER_PENALTY,
          "убитый житель стоит ровно объявленной цены");
    check(rep->tier(factions::FactionId::Villagers) ==
          factions::ReputationTier::Unfriendly,
          "и одного убийства хватает, чтобы перестать быть своим");

    // ---- Четыре: с врагом деревни не разговаривают ----
    for (int i = 0; i < 3; ++i) murder();
    check(rep->tier(factions::FactionId::Villagers) ==
          factions::ReputationTier::Hostile, "четыре убийства — вражда");

    {
        const ecs::Entity witness =
            makeNpc(npc::NPC_VILLAGER, glm::vec3(1.f, 64.f, 0.f));
        const auto& def = npc::npcRegistry().get(npc::NPC_VILLAGER);
        check(!npc::startDialogue(reg, world, (u32)player, (u32)witness,
                                  def.dialogueRoot),
              "враг деревни не может заговорить с жителем");
        reg.destroy(witness);
    }

    // ---- Семь: стража бьёт ----
    for (int i = 0; i < 3; ++i) murder();
    check(rep->tier(factions::FactionId::Villagers) ==
          factions::ReputationTier::Hated, "семь убийств — ненависть");

    {
        const glm::vec3 guardPos{ 3.f, 64.f, 0.f };
        // Над непостроенным чанком житель ждёт (NPC-007): землю под
        // стражником строим.
        jobs::gJobs.start(2);
        check(loadUntilReady(world, guardPos, 3, 0),
              "земля под стражником построена");
        const ecs::Entity guard = makeNpc(npc::NPC_GUARD, guardPos);
        auto* gai = reg.get<npc::NpcAI>(guard);
        check(gai != nullptr, "стражник создан");
        if (gai) {
            // Патрулирование: в этой ветке стража осматривается без
            // проверки прямой видимости, и пустой мир ей не мешает.
            gai->state = npc::NpcAI::Wander;
            gai->wanderTarget = guardPos + glm::vec3(20.f, 0.f, 0.f);
            gai->stateTime = 0.f;

            npc::updateNpcs(world, reg, sim::one({ player,
                            pl.controller.state().position }), day, 1.f / 60.f);

            check(gai->state == npc::NpcAI::Combat,
                  "стража переходит в бой с ненавистным");
            check(gai->guardTarget == (u32)player,
                  "и целью выбирает именно игрока");
        }
        jobs::gJobs.stop();
    }

    // ---- Игрок узнаёт о случившемся ----
    //
    // Флаг смены тира не поднимал никто: экран смены тира был
    // написан целиком и не показывался ни разу. Теперь смена — строкой
    // журнала (3.3.5), и тир упал — строка «плохая».
    pl.update(world, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
    check(pl.reputationChanged, "смена тира идёт в журнал");
    check(!pl.reputationRose, "падение тира — не в лучшую сторону");
    check(pl.lastRepFaction == factions::FactionId::Villagers,
          "и названа та фракция, у которой она произошла");
    check(pl.lastRepTier == factions::ReputationTier::Hated,
          "и тот тир, до которого докатились");
}


// ------------------------------------------------------------
// Торговля (этап 3, шаг 3.7).
//
// Система была собрана целиком — цены с учётом репутации, запас,
// ежедневное обновление ассортимента, экран интерфейса, обработчики
// покупки и продажи — и при этом недостижима: компонент
// TradeInventory не добавлялся ни одной сущности. Связь теперь есть.
//
// А запас и кошелёк у прилавка были свои, из воздуха, и раз в сутки
// запас восстанавливался сам. Теперь прилавок — вид на склад деревни:
// купленное уходит с её склада, проданное ложится на него, деньги —
// её монеты. Проверки стерегут главный инвариант экономики: ни
// предмет, ни золото не возникают и не пропадают (раздел XXVIII,
// «Торговля: груз реально перемещается между складами»).
// ------------------------------------------------------------
void testTrade() {
    group("trade: прилавок — вид на склад поселения");

    items::items();
    world::blocks();
    npc::npcRegistry();

    constexpr u64 SEED = 0x71A6E;
    world::TerrainGenerator gen(SEED);
    settlement::Settlements towns;
    settlement::Settlement* town = nullptr;
    for (i32 sz = -8; sz <= 8 && !town; ++sz)
        for (i32 sx = -8; sx <= 8 && !town; ++sx)
            if (settlement::Settlement* t = towns.at(gen, sx, sz, SEED);
                t && t->count(settlement::Profession::Trader) > 0) town = t;
    check(town != nullptr, "деревня с торговцем нашлась");
    if (!town) return;

    ecs::Registry reg;
    const ecs::Entity player = reg.create();
    reg.add(player, items::Inventory{});
    reg.add(player, items::Wallet{ 100000 });

    const ecs::Entity trader = reg.create();
    trade::TradeInventory shop;
    trade::setupCounter(shop, settlement::Profession::Trader, town->id);
    check(!shop.entries.empty(), "прилавок торговца не пуст");
    reg.add(trader, shop);

    auto* pwal = reg.get<items::Wallet>(player);
    auto* pinv = reg.get<items::Inventory>(player);

    // Без поселений — без склада: сделки нет, а не сделка из воздуха.
    check(trade::buy(reg, player, trader, items::ITEM_BREAD, 1) == trade::TradeResult::NotAllowed,
          "склада не видно — торговли нет");
    reg.setService(&towns);

    // Товар — склад деревни сверх того, что она держит для себя.
    const u16 BREAD = items::ITEM_BREAD;
    const u32 stock0 = town->stockOf(BREAD);
    const u32 keep = trade::kept(*town, BREAD);
    check(keep > 0 && keep < stock0 && trade::available(reg, trader, BREAD) == stock0 - keep,
          "на продажу — хлеб сверх половины норм запаса жителей");

    auto together = [&](u16 id) { return (u64)pinv->countOf(id) + town->stockOf(id); };
    auto gold     = [&]() { return pwal->gold + town->stockOf(items::ITEM_GOLD_COIN); };
    const u64 bread0 = together(BREAD), gold0 = gold();

    check(trade::buy(reg, player, trader, BREAD, 2) == trade::TradeResult::Ok &&
              pinv->countOf(BREAD) == 2 && town->stockOf(BREAD) == stock0 - 2,
          "купленный хлеб ушёл со склада деревни в сумку");
    check(together(BREAD) == bread0 && gold() == gold0,
          "ни хлеб, ни золото не возникли и не пропали");
    check(town->touched, "поселение тронуто — его склад уйдёт в сохранение");

    check(trade::sell(reg, player, trader, BREAD, 1) == trade::TradeResult::Ok &&
              town->stockOf(BREAD) == stock0 - 1 && together(BREAD) == bread0 && gold() == gold0,
          "проданное легло на склад, монеты склада — в кошелёк");

    // Сверх свободного не продаёт: остальное деревня держит для себя.
    const u32 rest = trade::available(reg, trader, BREAD);
    check(trade::buy(reg, player, trader, BREAD, (u16)(rest + 1)) == trade::TradeResult::NotEnoughStock,
          "сверх того, что на продажу, купить нельзя");
    check(trade::buy(reg, player, trader, BREAD, (u16)rest) == trade::TradeResult::Ok &&
              town->stockOf(BREAD) == keep && trade::available(reg, trader, BREAD) == 0,
          "выкупить можно всё свободное, и склад остаётся при своём запасе");

    // Пополняется только работой: ткань не делает никто. Караваном она
    // может прийти от соседа — у богатой деревни её сверх норм (3.2.9):
    // это подготовка, а не мера, — у соседей и в караванах региона ткань
    // убирается, и проверка снова на одной деревне (проверяющий #186).
    const u16 CLOTH = items::ITEM_CLOTH;
    for (settlement::SettlementId id : towns.members(settlement::regionOf(town->id)))
        if (settlement::Settlement* t = towns.find(id)) {
            if (t != town) t->take(CLOTH, t->stockOf(CLOTH));
            for (auto& c : t->outgoing)
                std::erase_if(c.cargo, [&](const settlement::Stock& g) { return g.itemId == CLOTH; });
        }
    // У бедной деревни ткани на продажу может не быть: положить её сверх
    // того, что деревня держит для себя, — тоже подготовка.
    if (trade::available(reg, trader, CLOTH) == 0) town->put(CLOTH, trade::kept(*town, CLOTH) + 4);
    const u32 cloth = trade::available(reg, trader, CLOTH);
    if (cloth > 0) trade::buy(reg, player, trader, CLOTH, (u16)cloth);
    const u32 left = town->stockOf(CLOTH);
    towns.setTime(5.0 * (f64)world::DayCycle::DAY_LENGTH_SEC + 1.0);
    towns.at(gen, town->sx, town->sz, SEED);
    char cm[160];
    std::snprintf(cm, sizeof(cm), "ткани на складе: после покупки %u, через пять суток %u",
                  left, town->stockOf(CLOTH));
    check(cloth > 0 && town->stockOf(CLOTH) <= left, cm);

    // Продать то, чего нет, нельзя.
    check(trade::sell(reg, player, trader, BREAD, 9999) != trade::TradeResult::Ok,
          "продать несуществующее нельзя");

    // Склад полон — не берут; денег нет — не берут, и золото не
    // начисляется.
    {
        const u16 WOOD = items::ITEM_WOOD;
        pinv->addItem(WOOD, 5);
        town->take(WOOD, town->stockOf(WOOD));
        town->put(WOOD, town->capacityOf(WOOD));
        check(trade::sell(reg, player, trader, WOOD, 5) == trade::TradeResult::NoRoom,
              "склад по дереву полон — дерево не берут");
        town->take(WOOD, town->stockOf(WOOD));
        const u32 coins = town->take(items::ITEM_GOLD_COIN, town->stockOf(items::ITEM_GOLD_COIN));
        const u64 before = pwal->gold;
        check(trade::sell(reg, player, trader, WOOD, 5) == trade::TradeResult::NotEnoughGold &&
                  pwal->gold == before && pinv->countOf(WOOD) == 5,
              "у деревни нет монет — не купят, и золото игроку не начислено");
        town->put(items::ITEM_GOLD_COIN, coins);
    }

    // Продаётся выбранная ячейка, цена — по износу (аудит AA-готовности,
    // INTEG-006; решение автора 2 ноября 2026). Прежде уходила первая
    // такая вещь с пояса — новая, хотя нажали на изношенную в сумке, — и
    // по цене новой.
    {
        const u16 PICK = items::ITEM_STONE_PICKAXE;
        auto* counter = reg.get<trade::TradeInventory>(trader);
        if (counter && !counter->find(PICK)) {
            trade::TradeEntry e;
            e.itemId = PICK;
            e.basePrice = 40;
            e.fromStock = false;   // своя стоимость, не по складу
            counter->entries.push_back(e);
        }
        const u16 maxD = items::items().get(PICK).maxDurability;
        check(maxD > 0, "кирка изнашивается");
        items::ItemStack fresh{};
        fresh.itemId = PICK;
        fresh.count = 1;
        items::ItemStack worn = fresh;
        worn.wear = (u16)(maxD * 3 / 4);   // четверть прочности
        // Пустые ячейки пояса и сумки: в начальных стоит снаряжение героя.
        u32 belt = trade::ANY_SLOT, bag = trade::ANY_SLOT;
        for (u32 i = 0; i < items::INV_HOTBAR_SLOTS && belt == trade::ANY_SLOT; ++i)
            if (pinv->at(items::INV_HOTBAR_OFFSET + i).empty()) belt = items::INV_HOTBAR_OFFSET + i;
        for (u32 i = 0; i < items::INV_MAIN_SLOTS && bag == trade::ANY_SLOT; ++i)
            if (pinv->at(items::INV_MAIN_OFFSET + i).empty()) bag = items::INV_MAIN_OFFSET + i;
        check(belt != trade::ANY_SLOT && bag != trade::ANY_SLOT &&
                  pinv->putStack(belt, fresh).added == 1 && pinv->putStack(bag, worn).added == 1,
              "новая кирка — на поясе, изношенная — в сумке");
        if (belt == trade::ANY_SLOT || bag == trade::ANY_SLOT) return;
        const trade::Quote qNew  = trade::quoteSell(reg, player, trader, PICK, 1, belt);
        const trade::Quote qWorn = trade::quoteSell(reg, player, trader, PICK, 1, bag);
        char pm[200];
        std::snprintf(pm, sizeof(pm), "цена новой кирки %u, изношенной на три четверти %u "
                      "(доля прочности %.3f, по износу %u; ответ %d/%d)",
                      qNew.unitPrice, qWorn.unitPrice, worn.durabilityFrac(),
                      trade::wornPrice(qNew.unitPrice, worn.durabilityFrac()), (int)qNew.result,
                      (int)qWorn.result);
        check(qNew.result == trade::TradeResult::Ok && qWorn.result == trade::TradeResult::Ok &&
                  qWorn.unitPrice < qNew.unitPrice && qWorn.unitPrice >= 1 &&
                  qWorn.unitPrice == trade::wornPrice(qNew.unitPrice, worn.durabilityFrac()), pm);
        const u64 before = pwal->gold;
        check(trade::sell(reg, player, trader, PICK, 1, bag) == trade::TradeResult::Ok &&
                  pinv->at(bag).empty() && pinv->at(belt).itemId == PICK && pinv->at(belt).wear == 0 &&
                  pwal->gold == before + qWorn.total,
              "ушла выбранная изношенная из сумки, новая на поясе осталась; заплачено по износу");
        check(trade::sell(reg, player, trader, PICK, 1, bag) == trade::TradeResult::NotEnoughItems,
              "пустую ячейку не продать — даже если такая вещь есть на поясе");
        items::ItemStack broken = fresh;
        broken.wear = maxD;
        check(trade::wornPrice(qNew.unitPrice, broken.durabilityFrac()) == 1 && trade::wornPrice(0, 0.f) == 0,
              "сломанное — почти даром, но не бесплатно");
        pinv->removeFromSlot(belt, 1);
    }

    // Проданное переживает сохранение: оно — склад тронутого поселения.
    {
        const u32 breadNow = town->stockOf(BREAD);
        save::ByteWriter w;
        towns.write(w);
        settlement::Settlements loaded;
        save::ByteReader r(w.data());
        loaded.setTime(towns.time());
        settlement::Settlement* again = loaded.read(r)
            ? loaded.at(gen, town->sx, town->sz, SEED) : nullptr;
        check(again && again->stockOf(BREAD) == breadNow,
              "склад после торговли пережил сохранение");
    }
}

// ------------------------------------------------------------
// Диалог: выбор, который открывает экран.
// ------------------------------------------------------------
void testDialogueOpensScreens() {
    group("npc: диалог просит открыть экран");

    // Сдача задания теперь ставит в мир факел, поэтому диалогу
    // нужен мир. Здесь он пустой: проверяются переходы, а не деревня.
    world::ChunkManager wd(0xD1A106ull, 1);

    ecs::Registry reg;
    npc::ActiveDialogue dlg;
    dlg.active = true;
    dlg.npcEntity = 7;

    npc::DialogueChoice trade;
    trade.action = npc::DialogueAction::OpenTrade;
    npc::applyChoice(reg, wd, dlg, trade);
    check(dlg.pendingAction == npc::DialogueAction::OpenTrade,
          "выбор «покажи товар» оставляет намерение открыть торговлю");
    check(!dlg.active, "диалог при этом закрывается");

    dlg = npc::ActiveDialogue{};
    dlg.active = true;
    npc::DialogueChoice craft;
    craft.action = npc::DialogueAction::OpenCraft;
    npc::applyChoice(reg, wd, dlg, craft);
    check(dlg.pendingAction == npc::DialogueAction::OpenCraft,
          "выбор «скуй мне» оставляет намерение открыть крафт");

    // Обычный выбор намерения не оставляет — иначе экран открывался бы
    // на ровном месте.
    dlg = npc::ActiveDialogue{};
    dlg.active = true;
    npc::DialogueChoice bye;
    bye.action = npc::DialogueAction::EndDialogue;
    npc::applyChoice(reg, wd, dlg, bye);
    check(dlg.pendingAction == npc::DialogueAction::None,
          "прощание не открывает никаких экранов");

    // --- Целитель берёт деньги ---
    // В самом варианте ответа написано «за 50 золотых», а списания не
    // было вовсе: полное здоровье бесплатно и сколько угодно раз.
    {
        const ecs::Entity p = reg.create();
        reg.add(p, ecs::Health{ 100.f, 100.f, 0.f, 0.f });
        reg.add(p, items::Wallet{ 120 });
        auto* hp = reg.get<ecs::Health>(p);
        auto* w  = reg.get<items::Wallet>(p);
        hp->current = 10.f;

        npc::ActiveDialogue hd;
        hd.active = true;
        hd.playerEntity = (u32)p;
        npc::DialogueChoice heal;
        heal.action = npc::DialogueAction::Heal;

        npc::applyChoice(reg, wd, hd, heal);
        check(hp->current == hp->max, "целитель восстанавливает здоровье");
        check(w->gold < 120, "и берёт за это деньги");
        const u64 afterFirst = w->gold;

        // Полностью здоровому лечиться незачем — и платить тоже.
        hd.active = true;
        npc::applyChoice(reg, wd, hd, heal);
        check(w->gold == afterFirst, "со здорового денег не берут");

        // Без денег не лечат.
        hp->current = 5.f;
        w->gold = 1;
        hd.active = true;
        npc::applyChoice(reg, wd, hd, heal);
        check(hp->current == 5.f, "без денег не лечат");
        check(w->gold == 1, "и денег не списывают");
    }
}


// ------------------------------------------------------------
// Прогресс квестов.
//
// Функции notifyMobKilled и notifyItemCollected существовали, были
// написаны правильно — и их никто не вызывал. А на цели «убить N
// таких-то» и «принести N таких-то» приходится большинство
// выдаваемых квестов: генератор берёт их с весами 5 и 4 из 13.
// То есть примерно у семи квестов из десяти счётчик навсегда
// оставался в нуле. Взял квест, перебил всех — ничего не произошло.
//
// Проверяем НЕ сами notify-функции (они и раньше работали), а путь
// целиком: от удара по мобу до счётчика в журнале. Пропущенная связь
// ловится только так.
// ------------------------------------------------------------
void testQuestProgress() {
    group("quests: прогресс целей");

    mobs::mobRegistry();
    ecs::Registry reg;

    // Игрок с журналом и взятым квестом «убить двух».
    const ecs::Entity player = reg.create();
    reg.add(player, ecs::Health{ 100.f, 100.f, 0.f, 0.f });
    reg.add(player, progression::Progression{});

    const u16 mobId = 1;
    const ecs::Entity questEnt = reg.create();
    quests::Quest q{};
    q.id = 1;
    q.tmpl.type = quests::QuestType::Kill;
    q.tmpl.targetMobId = mobId;
    q.tmpl.requiredCount = 2;
    q.state = quests::QuestState::Active;
    q.ownerId = reg.stableId(player);
    reg.add(questEnt, q);

    quests::QuestLog qlog;
    qlog.activeQuests.push_back(questEnt);
    reg.add(player, qlog);

    // Моб, которого сейчас убьют ударом от игрока.
    auto spawnMob = [&]() {
        const ecs::Entity m = reg.create();
        reg.add(m, ecs::Health{ 5.f, 5.f, 0.f, 0.f });
        reg.add(m, ecs::AIAgent{});
        reg.add(m, mobs::MobTag{ mobId });
        reg.add(m, combat::StatusEffects{});
        return m;
    };

    auto killByPlayer = [&](ecs::Entity m) {
        combat::DamageInstance dmg;
        dmg.amount = 999.f;
        dmg.sourceEntity = (u32)player;
        dmg.targetEntity = (u32)m;
        combat::applyDamage(reg, m, dmg);
    };

    auto* liveQuest = reg.get<quests::Quest>(questEnt);
    check(liveQuest && liveQuest->progress == 0, "счётчик начинается с нуля");

    killByPlayer(spawnMob());
    check(liveQuest && liveQuest->progress == 1,
          "убийство подходящего моба двигает счётчик");

    killByPlayer(spawnMob());
    check(liveQuest && liveQuest->progress == 2, "второе убийство тоже");
    check(liveQuest && liveQuest->state == quests::QuestState::Completed,
          "набрав требуемое, квест становится выполненным");

    // Чужой вид не засчитывается.
    {
        auto* q2 = reg.get<quests::Quest>(questEnt);
        q2->state = quests::QuestState::Active;
        q2->progress = 0;
        const ecs::Entity other = reg.create();
        reg.add(other, ecs::Health{ 5.f, 5.f, 0.f, 0.f });
        reg.add(other, ecs::AIAgent{});
        reg.add(other, mobs::MobTag{ (u16)(mobId + 1) });
        reg.add(other, combat::StatusEffects{});
        killByPlayer(other);
        check(q2->progress == 0, "убийство чужого вида не засчитывается");
    }

    // --- Бой звучит ---
    // Звуки удара по мобу, его смерти и урона игроку были написаны и
    // синтезировались при запуске, но не проигрывались нигде: бой шёл
    // молча. Проверяем через настоящий движок звука — сколько голосов
    // он завёл.
    {
        audio::SoundRegistry::instance().init(48000);
        audio::AudioEngine snd;
        audio::events().setEngine(&snd);

        const u32 before = snd.activeVoiceCount();
        const ecs::Entity m = spawnMob();
        reg.add(m, ecs::Transform{ glm::vec3(1.f, 2.f, 3.f) });
        combat::DamageInstance light;
        light.amount = 1.f;                 // не смертельный
        light.sourceEntity = (u32)player;
        combat::applyDamage(reg, m, light);
        check(snd.activeVoiceCount() > before, "удар по мобу слышен");

        // Отдельный моб: у только что ударенного стоят кадры
        // неуязвимости, и добить его тем же ударом нельзя.
        const u32 afterHit = snd.activeVoiceCount();
        const ecs::Entity victim = spawnMob();
        reg.add(victim, ecs::Transform{ glm::vec3(4.f, 5.f, 6.f) });
        killByPlayer(victim);
        check(snd.activeVoiceCount() > afterHit, "смерть моба слышна");

        const u32 afterDeath = snd.activeVoiceCount();
        combat::DamageInstance onPlayer;
        onPlayer.amount = 1.f;
        onPlayer.sourceEntity = (u32)m;
        reg.add(player, ecs::PlayerTag{});
        combat::applyDamage(reg, player, onPlayer);
        check(snd.activeVoiceCount() > afterDeath, "урон по игроку слышен");

        audio::events().setEngine(nullptr);
    }

    // Убийство не игроком не засчитывается: у моба нет прогрессии,
    // и квесты считают только игрока.
    {
        auto* q2 = reg.get<quests::Quest>(questEnt);
        q2->progress = 0;
        const ecs::Entity killer = reg.create();   // моб без Progression
        const ecs::Entity victim = spawnMob();
        combat::DamageInstance dmg;
        dmg.amount = 999.f;
        dmg.sourceEntity = (u32)killer;
        dmg.targetEntity = (u32)victim;
        combat::applyDamage(reg, victim, dmg);
        check(q2->progress == 0, "чужое убийство игроку не засчитывается");
    }

}

// ------------------------------------------------------------
// Награда доезжает до игрока, а «принеси» — обмен.
//
// Журнал заданий печатал игроку «золото +120» и «x3» — а выдавались
// только опыт и репутация: на месте золота и предмета в grantRewards
// три итерации стояла записка «Phase 12 (инвентарь)». Кошелёк при
// этом существовал, им пользовались торговля и алтарь. То есть игра
// обещала и не давала — на самом заметном месте петли, в момент, за
// который игрок и работал.
//
// Второе: цель «принеси N таких-то» сравнивала номер БЛОКА с номером
// ПРЕДМЕТА. Это разные пространства: блок WOOD — шестой, предмет
// ITEM_WOOD — пятый, а шестой предмет — ЛИСТВА. Квест «принеси
// дерева» не двигался от дерева и двигался от листвы. И принесённое
// никто не забирал: сдал — и остался при своём.
//
// Проверяется путь целиком — через npc::applyChoice, как сдаёт
// живой игрок, а не сами по себе grantRewards и consumeCarried.
// ------------------------------------------------------------
void testQuestRewardsReachThePlayer() {
    group("quests: награда доезжает, принесённое забирается");

    world::blocks();
    items::items();

    char m[220];

    // Номера, из-за которых всё и ломалось. Если реестр когда-нибудь
    // перенумеруют так, что пространства совпадут, проверки ниже
    // станут вакуумными — здесь об этом скажут вслух.
    const u16 woodItem   = items::items().blockToItem(world::WOOD);
    const u16 leavesItem = items::items().blockToItem(world::LEAVES);
    const u16 oreItem    = items::items().blockToItem(world::IRON_ORE);
    std::snprintf(m, sizeof(m),
                  "номер блока и номер предмета — разные: WOOD=%u → предмет %u, "
                  "а предмет №%u это %s",
                  (unsigned)world::WOOD, (unsigned)woodItem,
                  (unsigned)world::WOOD, items::items().name(world::WOOD));
    check(woodItem != world::WOOD && woodItem == items::ITEM_WOOD, m);
    check(leavesItem == items::ITEM_NONE && (u16)world::WOOD == items::ITEM_LEAVES,
          "и именно листья носят номер, равный номеру блока дерева "
          "(а блок листвы предметом не становится)");
    check(oreItem == items::ITEM_IRON_ORE && oreItem != items::ITEM_IRON_INGOT,
          "руда переводится в руду, а не в слиток с тем же номером");

    // --- Заготовка мира: игрок, журнал, квест, сдающий NPC ---
    struct World {
        ecs::Registry reg;
        ecs::Entity player{};
        ecs::Entity npc{};
        ecs::Entity questEnt{};
        // Сдача ставит в мир факел за сделанное для деревни.
        // Раздатчик здесь стоит в чистом поле, деревни рядом нет —
        // проверяется награда, а не след.
        world::ChunkManager wd{ 0x4E77A2ull, 1 };
    };

    auto makeWorld = [&](World& w) {
        w.player = w.reg.create();
        w.reg.add(w.player, ecs::Transform{ glm::vec3(10.f, 40.f, 10.f) });
        w.reg.add(w.player, ecs::Health{ 100.f, 100.f, 0.f, 0.f });
        w.reg.add(w.player, progression::Progression{});
        w.reg.add(w.player, items::Inventory{});
        w.reg.add(w.player, items::Wallet{});
        w.reg.add(w.player, quests::QuestLog{});
        w.npc = w.reg.create();
        w.reg.add(w.npc, npc::NpcAI{});
    };

    auto addQuest = [&](World& w, const quests::Quest& proto) {
        w.questEnt = w.reg.create();
        w.reg.add(w.questEnt, proto);
        w.reg.get<quests::QuestLog>(w.player)->addActive(w.questEnt);
        return w.reg.get<quests::Quest>(w.questEnt);
    };

    auto turnIn = [&](World& w) {
        npc::ActiveDialogue dlg;
        dlg.active       = true;
        dlg.playerEntity = (u32)w.player;
        dlg.npcEntity    = (u32)w.npc;
        npc::DialogueChoice choice;
        choice.action = npc::DialogueAction::CompleteQuest;
        npc::applyChoice(w.reg, w.wd, dlg, choice);
        return dlg.lastRewards;
    };

    // ---- 1. Золото и предмет доезжают ----
    {
        World w; makeWorld(w);
        quests::Quest q{};
        q.id = 1;
        q.tmpl.type = quests::QuestType::Kill;
        q.tmpl.targetMobId = 1;
        q.tmpl.requiredCount = 1;
        q.progress = 1;
        q.state = quests::QuestState::Completed;
        q.ownerId = w.reg.stableId(w.player);
        q.rewards.xp = 50;
        q.rewards.gold = 120;
        q.rewards.itemBlockId = world::IRON_ORE;
        q.rewards.itemCount = 3;
        addQuest(w, q);

        const quests::GrantedRewards got = turnIn(w);
        const auto* wal = w.reg.get<items::Wallet>(w.player);
        const auto* inv = w.reg.get<items::Inventory>(w.player);

        std::snprintf(m, sizeof(m), "обещано 120 золота — в кошельке %llu",
                      (unsigned long long)(wal ? wal->gold : 0));
        check(wal && wal->gold == 120, m);
        check(got.gold == 120, "и сдача докладывает ровно столько же");

        std::snprintf(m, sizeof(m),
                      "обещано x3 руды — в сумке %u руды и %u слитков",
                      (unsigned)inv->countOf(items::ITEM_IRON_ORE),
                      (unsigned)inv->countOf(items::ITEM_IRON_INGOT));
        check(inv && inv->countOf(items::ITEM_IRON_ORE) == 3 &&
              inv->countOf(items::ITEM_IRON_INGOT) == 0, m);
        check(got.itemId == items::ITEM_IRON_ORE && got.itemsToBag == 3,
              "награда названа предметом, а не блоком");

        const auto* prog = w.reg.get<progression::Progression>(w.player);
        check(prog && prog->xp >= 50, "опыт по-прежнему начисляется");
        check(w.reg.get<quests::QuestLog>(w.player)->activeQuests.empty(),
              "сданный квест уходит из журнала");
    }

    // ---- 2. Полная сумка не съедает награду ----
    //
    // Игрок работу сделал; то, что у него нет места, — не повод
    // отобрать обещанное. Не влезшее ложится под ноги.
    {
        World w; makeWorld(w);
        auto* inv = w.reg.get<items::Inventory>(w.player);
        for (int i = 0; i < 64; ++i) {
            if (inv->addItem(items::ITEM_STONE, 64).leftover) break;
        }
        check(inv->addItem(items::ITEM_IRON_ORE, 1).added == 0,
              "сумка действительно забита");

        quests::Quest q{};
        q.id = 2;
        q.tmpl.type = quests::QuestType::Kill;
        q.tmpl.requiredCount = 1;
        q.progress = 1;
        q.state = quests::QuestState::Completed;
        q.ownerId = w.reg.stableId(w.player);
        q.rewards.itemBlockId = world::IRON_ORE;
        q.rewards.itemCount = 2;
        addQuest(w, q);

        const quests::GrantedRewards got = turnIn(w);
        check(got.itemsToBag == 0 && got.itemsToGround == 2,
              "не влезшее не пропало");

        u32 onGround = 0;
        w.reg.view<items::ItemPickup>().each(
            [&](ecs::Entity, items::ItemPickup& p) {
                if (p.stack.itemId == items::ITEM_IRON_ORE)
                    onGround += p.stack.count;
            });
        std::snprintf(m, sizeof(m),
                      "под ногами лежит x2 руды (лежит: %u)", (unsigned)onGround);
        check(onGround == 2, m);
    }

    // ---- 3. «Принеси» считается по сумке, а не по событиям ----
    {
        World w; makeWorld(w);
        quests::Quest q{};
        q.id = 3;
        q.tmpl.type = quests::QuestType::Collect;
        q.tmpl.targetBlockId = world::WOOD;
        q.tmpl.requiredCount = 4;
        q.state = quests::QuestState::Active;
        q.ownerId = w.reg.stableId(w.player);
        auto* live = addQuest(w, q);
        auto* inv = w.reg.get<items::Inventory>(w.player);

        // Листва — НЕ дерево, сколько её ни неси.
        inv->addItem(items::ITEM_LEAVES, 10);
        quests::syncCarriedProgress(w.reg, (u32)w.player);
        std::snprintf(m, sizeof(m),
                      "десять листвы не двигают «принеси дерева» (счётчик %d)",
                      (int)live->progress);
        check(live->progress == 0 && live->state == quests::QuestState::Active, m);

        inv->addItem(items::ITEM_WOOD, 3);
        quests::syncCarriedProgress(w.reg, (u32)w.player);
        check(live->progress == 3 && live->state == quests::QuestState::Active,
              "три дерева — это три четверти цели, не больше и не меньше");

        inv->addItem(items::ITEM_WOOD, 5);
        quests::syncCarriedProgress(w.reg, (u32)w.player);
        check(live->progress == 4 && live->state == quests::QuestState::Completed,
              "набрал — цель выполнена, и счётчик не переваливает за требуемое");

        // Потратил принесённое — галочка обязана погаснуть.
        inv->removeItem(items::ITEM_WOOD, 6);
        quests::syncCarriedProgress(w.reg, (u32)w.player);
        std::snprintf(m, sizeof(m),
                      "потратил принесённое — цель снова не выполнена "
                      "(счётчик %d, состояние %d)",
                      (int)live->progress, (int)live->state);
        check(live->progress == 2 && live->state == quests::QuestState::Active, m);

        // Сдать сейчас нельзя: нечего отдавать.
        live->state = quests::QuestState::Completed;
        w.reg.get<items::Wallet>(w.player)->gold = 0;
        live->rewards.gold = 99;
        turnIn(w);
        check(w.reg.get<items::Wallet>(w.player)->gold == 0 &&
              !w.reg.get<quests::QuestLog>(w.player)->activeQuests.empty(),
              "не хватило принесённого — квест не сдаётся и награда не идёт");
        check(w.reg.get<items::Inventory>(w.player)->countOf(items::ITEM_WOOD) == 2,
              "и принесённое остаётся у игрока");
    }

    // ---- 4. Сдача забирает ровно требуемое ----
    {
        World w; makeWorld(w);
        quests::Quest q{};
        q.id = 4;
        q.tmpl.type = quests::QuestType::Collect;
        q.tmpl.targetBlockId = world::WOOD;
        q.tmpl.requiredCount = 4;
        q.state = quests::QuestState::Active;
        q.ownerId = w.reg.stableId(w.player);
        q.rewards.gold = 70;
        addQuest(w, q);

        auto* inv = w.reg.get<items::Inventory>(w.player);
        inv->addItem(items::ITEM_WOOD, 7);
        quests::syncCarriedProgress(w.reg, (u32)w.player);

        turnIn(w);
        std::snprintf(m, sizeof(m),
                      "принёс 7 при нужных 4 — забрали 4, осталось %u",
                      (unsigned)inv->countOf(items::ITEM_WOOD));
        check(inv->countOf(items::ITEM_WOOD) == 3, m);
        check(w.reg.get<items::Wallet>(w.player)->gold == 70,
              "и за обмен заплатили");
        check(w.reg.get<quests::QuestLog>(w.player)->activeQuests.empty(),
              "квест сдан");
    }
}

namespace {

// ------------------------------------------------------------
// Торговля говорит правду о сделке.
//
// Вкладка «продать» считала цену сама — «половина от value
// предмета», — а касса брала базовую цену торговца и правила
// репутации. Два числа за одну сделку: на ярлыке одно, в кошельке
// другое. И отказ экран угадывал: по деньгам смотрел, по
// ассортименту нет, — поэтому предмет, которого торговец не берёт,
// рисовался с ценником, а нажатие по нему не делало ничего.
//
// Проверки спрашивают ЭКРАН: что на нём написано и что происходит от
// нажатия. Спросить кассу мало — она и до правки считала верно.
// ------------------------------------------------------------


/// Торговец, который берёт заданное за заданную базовую цену. Товар и
/// деньги — на складе деревни (testMarket): четыре штуки на продажу и
/// `gold` монет.
ecs::Entity makeTrader(ecs::Registry& reg, u16 itemId, u32 basePrice,
                       u64 gold = 100000) {
    const ecs::Entity e = reg.create();
    settlement::Settlement* market = testMarket(reg);
    if (!market) return e;
    offerOnMarket(*market, itemId, 4);
    market->take(items::ITEM_GOLD_COIN, market->stockOf(items::ITEM_GOLD_COIN));
    market->put(items::ITEM_GOLD_COIN, (u32)gold);

    trade::TradeInventory tinv;
    tinv.home = market->id;
    trade::TradeEntry en;
    en.itemId     = itemId;
    en.basePrice  = basePrice;
    en.isBuyable  = true;
    en.isSellable = true;
    tinv.entries.push_back(en);
    reg.add(e, tinv);
    return e;
}

} // namespace

void testTradeTellsTruePrice() {
    group("торговля: цена на ярлыке — та, что заплатят");

    world::blocks();
    items::items();

    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};
    config::settings().language = config::Language::English;
    config::L().setLanguage(config::Language::English);

    constexpr i32 W = 1280, H = 720, DPI = 320;
    constexpr u16 SOLD = items::ITEM_IRON_INGOT;

    // Базовая цена торговца НЕ равна собственной цене предмета: иначе
    // старая формула («половина от value») случайно сошлась бы с
    // новой, и проверка ничего бы не значила.
    constexpr u32 BASE = 77;
    const u32 ownValue = items::items().get(SOLD).value;
    check(BASE != ownValue, "базовая цена торговца отличается от цены предмета");

    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
    world::ChunkManager wd(0x7AAD3ull, 1);

    auto* inv = pl.inventory();
    auto* wal = pl.wallet();
    check(inv && wal, "сумка и кошелёк есть");
    if (!inv || !wal) { config::settings() = savedCfg; return; }
    inv->addItem(SOLD, 3);

    // Репутация выше нейтральной: множитель цен перестаёт быть
    // единицей, и «половина базовой» разъезжается с настоящей ценой.
    {
        auto* rep = reg.get<factions::Reputation>(pl.entity());
        if (!rep) {
            factions::Reputation fresh{};
            reg.add(pl.entity(), fresh);
            rep = reg.get<factions::Reputation>(pl.entity());
        }
        check(rep != nullptr, "репутация у игрока есть");
        if (rep) rep->add(factions::FactionId::Villagers, 600);
    }

    const ecs::Entity trader = makeTrader(reg, SOLD, BASE);

    const auto q = trade::quoteSell(reg, pl.entity(), trader, SOLD, 1);
    check(q.result == trade::TradeResult::Ok, "сделка возможна");

    char m[200];
    std::snprintf(m, sizeof(m), "цена сделки %u, старая формула дала бы %u",
                  (unsigned)q.unitPrice, (unsigned)(ownValue / 2));
    check(true, m);
    check(q.unitPrice != ownValue / 2,
          "и это не то же число, что считал экран");

    // Сама цена — продажная, со спредом, а не любая, лишь бы экран и
    // касса сошлись: иначе порча, взявшая цену покупки, прошла бы обе
    // сверки выше, оставаясь неверной. Основа — цена склада деревни
    // (шаг 4.6, settlement::priceAt): продаваемая штука — по запасу до
    // неё; базовая цена прилавка — только когда склада нет.
    {
        const auto* rep = reg.get<factions::Reputation>(pl.entity());
        const auto tier = rep ? rep->tier(factions::FactionId::Villagers)
                              : factions::ReputationTier::Neutral;
        const settlement::Settlement* market = trade::marketOf(reg, trader);
        const u32 base = market ? settlement::priceAt(*market, SOLD, market->stockOf(SOLD)) : BASE;
        const auto want = trade::priceFor(SOLD, base, tier, true, true);
        std::snprintf(m, sizeof(m), "продажная цена %u, покупная %u",
                      (unsigned)want.sellPrice, (unsigned)want.buyPrice);
        check(true, m);
        check(q.unitPrice == want.sellPrice, "за продажу дают продажную цену");
        check(q.unitPrice < want.buyPrice, "и она ниже цены, за которую тот же товар продают");
    }

    // ---- Что написано на экране ----
    std::vector<std::string> sink;
    {
        ui::UiSystem sys;
        sys.setDensityDpi(DPI);
        sys.setScreenSize(W, H);
        sys.openTrade((u32)trader);
        sys.tradeCtx.tab = 1;              // продать
        sys.setTextSink(&sink);
        sys.tickUi(1.f / 60.f);
        sys.buildFrame(pl, wd, 60.f);
        sys.setTextSink(nullptr);
    }

    char want[64], stale[64];
    std::snprintf(want,  sizeof(want),  "%u gold", (unsigned)q.unitPrice);
    std::snprintf(stale, sizeof(stale), "%u gold", (unsigned)(ownValue / 2));
    check(onScreen(sink, want), "цена сделки стоит на карточке");
    check(!onScreen(sink, stale), "а самодельной цены на экране нет");

    // ---- И столько же приходит в кошелёк ----
    const u64 before = wal->gold;
    const auto st = trade::sell(reg, pl.entity(), trader, SOLD, 1);
    check(st == trade::TradeResult::Ok, "продано");
    std::snprintf(m, sizeof(m), "кошелёк %llu -> %llu, на ярлыке было %u",
                  (unsigned long long)before, (unsigned long long)wal->gold,
                  (unsigned)q.unitPrice);
    check(true, m);
    check(wal->gold - before == (u64)q.unitPrice,
          "заплатили ровно столько, сколько обещал ярлык");

    config::settings() = savedCfg;
    config::L().setLanguage(savedCfg.language);
}

// ------------------------------------------------------------
void testTradeRefusalIsVisibleAndDead() {
    group("торговля: чего не берут — видно, и нажатие ничего не делает");

    world::blocks();
    items::items();

    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};
    config::settings().language = config::Language::Russian;
    config::L().setLanguage(config::Language::Russian);

    constexpr i32 W = 1280, H = 720, DPI = 320;
    constexpr u16 TRADED   = items::ITEM_IRON_INGOT;
    constexpr u16 UNTRADED = items::ITEM_WOOD;

    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
    world::ChunkManager wd(0xDEA1ull, 1);

    auto* inv = pl.inventory();
    auto* wal = pl.wallet();
    if (!inv || !wal) { config::settings() = savedCfg; return; }

    // В сумке ТОЛЬКО то, чего торговец не берёт: тогда на вкладке
    // ровно одна карточка, и нажимать не во что больше.
    for (u32 i = 0; i < items::INV_TOTAL_SLOTS; ++i) inv->at(i).clear();
    inv->addItem(UNTRADED, 5);

    const ecs::Entity trader = makeTrader(reg, TRADED, 50);

    const auto q = trade::quoteSell(reg, pl.entity(), trader, UNTRADED, 1);
    check(q.result == trade::TradeResult::NotAllowed, "сделки нет");
    check(q.unitPrice == 0, "и цены у неё нет");

    // Второй отказ — товар в ассортименте есть, но скупать его
    // торговец не станет: продаёт, а назад не берёт.
    {
        const ecs::Entity seller = makeTrader(reg, UNTRADED, 50);
        if (auto* ti = reg.get<trade::TradeInventory>(seller))
            if (auto* en = ti->find(UNTRADED)) en->isSellable = false;
        const auto qs = trade::quoteSell(reg, pl.entity(), seller, UNTRADED, 1);
        check(qs.result == trade::TradeResult::NotAllowed,
              "товар, который только продают, назад не берут");
        const u32 before = inv->countOf(UNTRADED);
        check(trade::sell(reg, pl.entity(), seller, UNTRADED, 1) ==
                  trade::TradeResult::NotAllowed && inv->countOf(UNTRADED) == before,
              "и касса с этим согласна");
    }

    std::vector<std::string> sink;
    ui::UiSystem sys;
    sys.setDensityDpi(DPI);
    sys.setScreenSize(W, H);
    sys.openTrade((u32)trader);
    sys.tradeCtx.tab = 1;
    sys.setTextSink(&sink);
    sys.tickUi(1.f / 60.f);
    sys.buildFrame(pl, wd, 60.f);
    sys.setTextSink(nullptr);

    // Причина отказа написана словами, и словами языка игры.
    const std::string why = trade::statusString(trade::TradeResult::NotAllowed);
    check(!hasLatin(why.c_str()), "причина отказа переведена");
    check(onScreen(sink, why), "и она стоит на карточке");
    check(!onScreen(sink, "gold") && !onScreen(sink, "золота"),
          "ценника у того, чего не берут, нет");

    // ---- Нажатие ----
    //
    // Обработчик сделки подключён, как в игре: если бы карточка его
    // позвала, продажа бы случилась.
    int sellCalls = 0;
    sys.onAction = [&](const player::ScreenAction& a) {
        if (a.kind != player::ScreenActionKind::TradeSell) return;
        ++sellCalls;
        trade::sell(reg, pl.entity(), trader, a.item, a.count,
                    a.dst >= 0 ? (u32)a.dst : trade::ANY_SLOT);
    };

    const ui::Rect body = sys.layout().menuBelowTabs();
    int tapped = 0;
    const u32 had = inv->countOf(UNTRADED);
    const u64 goldWas = wal->gold;
    for (const ui::Rect& r : sys.interactiveRects()) {
        const f32 cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
        if (!body.contains(cx, cy)) continue;   // вкладки и крестик — не карточки
        ++tapped;
        sys.routeTouch(1, cx, cy, 0);
        sys.routeTouch(1, cx, cy, 1);
    }

    char m[160];
    std::snprintf(m, sizeof(m), "карточек в списке %d, вызовов продажи %d",
                  tapped, sellCalls);
    check(true, m);
    check(tapped == 1, "карточка на экране одна");
    check(sellCalls == 0, "и нажатие по ней не начинает сделку");
    check(inv->countOf(UNTRADED) == had, "предмет остался в сумке");
    check(wal->gold == goldWas, "и золота не прибавилось");

    config::settings() = savedCfg;
    config::L().setLanguage(savedCfg.language);
}

// ------------------------------------------------------------
void testWholeBagIsOffered() {
    group("торговля: предлагается всё, что игрок несёт");

    world::blocks();
    items::items();

    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};
    config::settings().language = config::Language::English;
    config::L().setLanguage(config::Language::English);

    constexpr i32 W = 1280, H = 720, DPI = 320;

    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
    world::ChunkManager wd(0xB1A5ull, 1);

    auto* inv = pl.inventory();
    if (!inv) { config::settings() = savedCfg; return; }
    for (u32 i = 0; i < items::INV_TOTAL_SLOTS; ++i) inv->at(i).clear();

    // Двадцать седьмая ячейка сумки и пояс: и то, и другое старая
    // сетка «четыре ряда по шесть» не рисовала вовсе — двадцать
    // четыре ячейки из двадцати семи, и ни одной из пояса.
    const u32 lastMain = items::INV_MAIN_OFFSET + items::INV_MAIN_SLOTS - 1;
    inv->at(lastMain).itemId = items::ITEM_IRON_INGOT;
    inv->at(lastMain).count  = 2;
    inv->at(items::INV_HOTBAR_OFFSET).itemId = items::ITEM_WOOD;
    inv->at(items::INV_HOTBAR_OFFSET).count  = 7;

    const ecs::Entity trader = makeTrader(reg, items::ITEM_IRON_INGOT, 30);

    std::vector<std::string> sink;
    ui::UiSystem sys;
    sys.setDensityDpi(DPI);
    sys.setScreenSize(W, H);
    sys.openTrade((u32)trader);
    sys.tradeCtx.tab = 1;
    sys.setTextSink(&sink);
    sys.tickUi(1.f / 60.f);
    sys.buildFrame(pl, wd, 60.f);
    sys.setTextSink(nullptr);

    check(onScreen(sink, items::items().name(items::ITEM_IRON_INGOT)),
          "последняя ячейка сумки предложена");
    check(onScreen(sink, items::items().name(items::ITEM_WOOD)),
          "и то, что лежит на поясе, тоже");

    config::settings() = savedCfg;
    config::L().setLanguage(savedCfg.language);
}

// ------------------------------------------------------------
// Цепочка среза — настоящим путём (аудит связности, 18 октября 2026):
// взять главу у раздатчика, дойти до места, вернуться и сдать. Прежде
// главы-места не закрывались вовсе (requiredCount 0), клад не
// засчитывался, а проверки звали completeStoryChapter напрямую — и
// рывок за вторую главу был недостижим.
// ------------------------------------------------------------
// ------------------------------------------------------------
// У задания есть исход (аудит AA-готовности, INTEG-001, QUEST-001).
//
// Смерть раздатчика запирала взятое у него навсегда — и главу сюжета
// со всей цепочкой; глава «подземелье» засчитывалась только ударом
// взявшего, и хозяин зала, сгоревший в лаве, оставлял её 0 из 1.
// ------------------------------------------------------------
void testQuestHasAnOutcome() {
    group("задание: исход есть — глава сдаётся другому старейшине, поручение погибшего уходит");
    world::blocks();
    items::items();
    mobs::mobRegistry();
    npc::npcRegistry();
    const u64 seed = 21 * 0x2545F4914F6CDD1Dull + 5;
    world::ChunkManager wd(seed, 1);
    const world::SlicePlan& plan = world::slicePlan(seed);
    const world::SliceSite& start = plan.at(world::SliceRole::StartVillage);
    const glm::ivec3 home = start.center;

    // ---- 1. Глава — любому старейшине ----
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(home) + glm::vec3(0.5f, 1.f, 0.5f));
        const ecs::Entity p = pl.entity();
        auto makeElder = [&](f32 dx) {
            const ecs::Entity e = reg.create();
            reg.add(e, ecs::Transform{ glm::vec3(home) + glm::vec3(dx, 1.f, 0.5f) });
            npc::NpcTag tag; tag.id = npc::NPC_QUEST_GIVER;
            reg.add(e, tag);
            reg.add(e, npc::NpcAI{});
            return e;
        };
        const ecs::Entity giver = makeElder(2.5f);
        const char* root = npc::npcRegistry().get(npc::NPC_QUEST_GIVER).dialogueRoot;
        auto choose = [&](ecs::Entity who, npc::DialogueAction want) {
            if (!npc::startDialogue(reg, wd, (u32)p, (u32)who, root)) return false;
            auto* d = reg.get<npc::ActiveDialogue>(p);
            for (int step = 0; d && d->active && step < 6; ++step) {
                const npc::DialogueNode* n = d->findNode(d->currentNodeId);
                if (!n) break;
                const npc::DialogueChoice* pick = nullptr;
                for (const npc::DialogueChoice& c : n->choices)
                    if (c.action == want) pick = &c;
                if (pick) {
                    npc::applyChoice(reg, wd, *d, *pick);
                    npc::endDialogue(reg, (u32)p);
                    return true;
                }
                const npc::DialogueChoice* next = nullptr;
                for (const npc::DialogueChoice& c : n->choices)
                    if (c.action == npc::DialogueAction::None && c.nextNodeId != 0) { next = &c; break; }
                if (!next) break;
                npc::applyChoice(reg, wd, *d, *next);
            }
            npc::endDialogue(reg, (u32)p);
            return false;
        };
        bool ok = choose(giver, npc::DialogueAction::AcceptQuest);
        quests::Quest* q = nullptr;
        if (auto* log = reg.get<quests::QuestLog>(p))
            for (const ecs::Entity qe : log->activeQuests)
                if (auto* qq = reg.get<quests::Quest>(qe); qq && qq->isStory()) q = qq;
        ok = ok && q;
        if (ok) quests::notifyLocationReached(reg, (u32)p, q->tmpl.targetLocation);
        ok = ok && q->state == quests::QuestState::Completed;
        check(ok, "глава взята у раздатчика и выполнена");
        // Раздатчик пал — его тела больше нет; сдать — другому старейшине.
        reg.destroy(giver);
        const ecs::Entity other = makeElder(-2.5f);
        auto* sp = reg.get<quests::StoryProgress>(p);
        const u8 before = sp ? sp->chapter : 0;
        check(ok && choose(other, npc::DialogueAction::CompleteQuest) && sp && sp->chapter == before + 1,
              "выполненную главу принял другой старейшина — цепочка идёт дальше");
    }

    // ---- 2. Поручение погибшего раздатчика уходит из журнала ----
    {
        ecs::Registry reg;
        settlement::Settlements all;
        reg.setService<settlement::Settlements>(&all);
        settlement::Settlement* v = all.at(wd.generator(), start.cell.x, start.cell.y, seed);
        check(v != nullptr && !v->residents.empty(), "деревня с жителями");
        if (!v || v->residents.empty()) return;
        const u64 giverKey = v->residents.front().key;
        player::Player pl;
        pl.init(reg, glm::vec3(home) + glm::vec3(0.5f, 1.f, 0.5f));
        quests::Quest q{};
        q.id = 77001;
        q.state = quests::QuestState::Active;
        q.tmpl.type = quests::QuestType::Kill;
        q.tmpl.targetMobId = mobs::MOB_WOLF;
        q.tmpl.requiredCount = 3;
        q.giverId = ecs::keyedStableId(content::STABLE_NPC, giverKey);
        q.villageId = v->id;
        const ecs::Entity qe = reg.create();
        reg.add(qe, q);
        auto* log = reg.get<quests::QuestLog>(pl.entity());
        check(log && log->addActive(qe), "поручение в журнале");
        std::vector<quests::LostQuest> lost;
        check(!quests::resolveGiverFate(reg, pl.entity(), &lost) && lost.empty(),
              "пока раздатчик жив — поручение на месте");
        // «Защити» того же раздатчика: отбитое сдают ему, и без него
        // оно висело бы вечно (проверяющий 31 октября 2026).
        quests::Quest d = q;
        d.id = 77003;
        d.tmpl.type = quests::QuestType::Defend;
        const ecs::Entity de = reg.create();
        reg.add(de, d);
        check(log->addActive(de), "и «защити» от него же");
        // Выполненное, но не сданное — засчитывается само: награда
        // приходит (решение автора 31 октября 2026).
        quests::Quest done = q;
        done.id = 77004;
        done.state = quests::QuestState::Completed;
        done.progress = done.tmpl.requiredCount;
        done.rewards.gold = 40;
        const ecs::Entity ce = reg.create();
        reg.add(ce, done);
        check(log->addActive(ce), "и выполненное от него же");
        const u64 goldBefore = pl.wallet() ? pl.wallet()->gold : 0;
        all.markDead(v->id, giverKey);
        const bool changed = quests::resolveGiverFate(reg, pl.entity(), &lost);
        check(changed && lost.size() == 3 && log->activeQuests.empty() && !reg.alive(qe) &&
              !reg.alive(de) && !reg.alive(ce) && lost[0].why == quests::LostWhy::GiverDied,
              "раздатчик погиб — поручения ушли из журнала, игроку названо почему");
        u32 failed = 0, rewarded = 0;
        for (const quests::Quest& h : log->history) {
            failed   += h.state == quests::QuestState::Failed;
            rewarded += h.state == quests::QuestState::TurnedIn && h.id == 77004;
        }
        check(failed == 2, "невыполненные легли в историю проваленными");
        check(rewarded == 1 && lost[2].why == quests::LostWhy::DoneForTheDead &&
              pl.wallet() && pl.wallet()->gold == goldBefore + 40,
              "выполненное — засчитано: награда пришла, хоть сдать и некому");
        reg.setService<settlement::Settlements>(nullptr);
    }

    // ---- 3. Глава «подземелье» — по месту ----
    {
        ecs::Registry reg;
        mobs::Spawner sp;
        reg.setService<mobs::Spawner>(&sp);
        player::Player pl;
        pl.init(reg, glm::vec3(home) + glm::vec3(0.5f, 1.f, 0.5f));
        const glm::ivec3 hall{ 3 * world::SUPER_CHUNK_BLOCKS + 40, 20, -2 * world::SUPER_CHUNK_BLOCKS + 40 };
        u16 boss = 0;
        for (u16 id = 1; id < 400 && !boss; ++id)
            if (mobs::mobRegistry().get(id).isBoss) boss = id;
        check(boss != 0, "босс в реестре есть");
        quests::Quest q{};
        q.id = 77002;
        q.state = quests::QuestState::Active;
        q.textSource = quests::QuestTextSource::Story;
        q.tmpl.type = quests::QuestType::Kill;
        q.tmpl.targetMobId = boss;
        q.tmpl.requiredCount = 1;
        q.tmpl.targetLocation = hall;
        const ecs::Entity qe = reg.create();
        reg.add(qe, q);
        reg.get<quests::QuestLog>(pl.entity())->addActive(qe);
        quests::resolveGiverFate(reg, pl.entity(), nullptr);
        check(reg.get<quests::Quest>(qe)->state == quests::QuestState::Active,
              "пока хозяин зала жив — глава взята");
        // Хозяина добила лава — удар без источника: в спавнере он побеждён.
        sp.setDefeatedBosses({ mobs::Spawner::siteKey(3, -2) });
        quests::resolveGiverFate(reg, pl.entity(), nullptr);
        check(reg.get<quests::Quest>(qe)->state == quests::QuestState::Completed,
              "хозяин зала пал не от руки взявшего — глава всё равно выполнена");
        reg.setService<mobs::Spawner>(nullptr);
    }
}

void testStoryChainRealPath() {
    group("сюжет: глава берётся, место засчитывается, сдача — у раздатчика");
    world::blocks();
    items::items();
    char m[200];
    i32 walked = 0, worlds = 0;
    for (i32 k = 0; k < 3; ++k) {
        const u64 seed = (u64)(k + 21) * 0x2545F4914F6CDD1Dull + 5;
        world::ChunkManager wd(seed, 1);
        const world::SlicePlan& plan = world::slicePlan(seed);
        const glm::ivec3 home = plan.at(world::SliceRole::StartVillage).center;
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(home) + glm::vec3(0.5f, 1.f, 0.5f));
        const ecs::Entity p = pl.entity();
        const ecs::Entity giver = reg.create();
        reg.add(giver, ecs::Transform{ glm::vec3(home) + glm::vec3(2.5f, 1.f, 0.5f) });
        npc::NpcTag tag; tag.id = npc::NPC_QUEST_GIVER;
        reg.add(giver, tag);
        reg.add(giver, npc::NpcAI{});
        const char* root = npc::npcRegistry().get(npc::NPC_QUEST_GIVER).dialogueRoot;
        auto choose = [&](npc::DialogueAction want) {
            if (!npc::startDialogue(reg, wd, (u32)p, (u32)giver, root)) return false;
            auto* d = reg.get<npc::ActiveDialogue>(p);
            for (int step = 0; d && d->active && step < 6; ++step) {
                const npc::DialogueNode* n = d->findNode(d->currentNodeId);
                if (!n) break;
                const npc::DialogueChoice* pick = nullptr;
                for (const npc::DialogueChoice& c : n->choices)
                    if (c.action == want) pick = &c;
                if (pick) {
                    npc::applyChoice(reg, wd, *d, *pick);
                    npc::endDialogue(reg, (u32)p);
                    return true;
                }
                // Нужного ответа на этом узле нет — дальше по первому,
                // что ведёт к другому узлу.
                const npc::DialogueChoice* next = nullptr;
                for (const npc::DialogueChoice& c : n->choices)
                    if (c.action == npc::DialogueAction::None && c.nextNodeId != 0) { next = &c; break; }
                if (!next) break;
                npc::applyChoice(reg, wd, *d, *next);
            }
            npc::endDialogue(reg, (u32)p);
            return false;
        };
        // Прогресс сюжета заводит первая выданная глава.
        quests::StoryProgress* sp = nullptr;
        auto* ab = reg.get<progression::Abilities>(p);
        bool ok = ab != nullptr;
        const char* stage = "нет способностей";
        int atChapter = -1;
        ++worlds;
        // Две первые главы: к соседям и на башню (за неё — рывок).
        for (int ch = 0; ok && ch < 2; ++ch) {
            atChapter = ch;
            // Следующую главу раздатчик предлагает сразу при сдаче (С3):
            // её и берут — разговор с ним её и показывает.
            if (auto* ai = reg.get<npc::NpcAI>(giver)) ai->offerCooldown = 0.f;
            ok = choose(npc::DialogueAction::AcceptQuest);
            stage = "не взята у раздатчика";
            sp = reg.get<quests::StoryProgress>(p);
            ok = ok && sp != nullptr;
            const quests::Quest* q = nullptr;
            for (const ecs::Entity qe : reg.get<quests::QuestLog>(p)->activeQuests)
                if (auto* qq = reg.get<quests::Quest>(qe); qq && qq->isStory()) q = qq;
            ok = ok && q && q->state == quests::QuestState::Active;
            if (!ok) { stage = "в журнале нет активной главы"; break; }
            // Не дошёл — не засчитано; дошёл — засчитано.
            quests::notifyLocationReached(reg, (u32)p, home);
            const bool earlyDone = q->state == quests::QuestState::Completed;
            quests::notifyLocationReached(reg, (u32)p, q->tmpl.targetLocation);
            ok = !earlyDone && q->state == quests::QuestState::Completed;
            if (!ok) { stage = earlyDone ? "засчитана, не дойдя" : "у цели не засчитана"; break; }
            const u8 before = sp->chapter;
            ok = choose(npc::DialogueAction::CompleteQuest) && sp->chapter == before + 1;
            if (!ok) stage = "не сдана раздатчику";
        }
        if (ok && ab->has(progression::ABILITY_DASH)) ++walked;
        if (ok && !ab->has(progression::ABILITY_DASH)) stage = "рывка нет";
        std::snprintf(m, sizeof(m), "мир %d: глав по-настоящему сдано до рывка — %s (глава %d: %s)", k,
                      ok && ab->has(progression::ABILITY_DASH) ? "да" : "нет", atChapter + 1,
                      ok && ab->has(progression::ABILITY_DASH) ? "—" : stage);
        check(ok && ab->has(progression::ABILITY_DASH), m);
    }
    check(walked == worlds, "во всех мирах цепочка идёт настоящим путём, рывок — за башню");

    // Клад: «докопаться» до тайника — задание засчитано.
    {
        ecs::Registry reg;
        const ecs::Entity p = reg.create();
        reg.add(p, quests::QuestLog{});
        const ecs::Entity qe = reg.create();
        quests::Quest q{};
        q.id = 777001u;
        q.state = quests::QuestState::Active;
        q.tmpl.type = quests::QuestType::Treasure;
        q.tmpl.requiredCount = 1;
        q.tmpl.targetLocation = { 40, 30, 40 };
        q.tmpl.targetRadius = 3;
        reg.add(qe, q);
        reg.get<quests::QuestLog>(p)->addActive(qe);
        quests::notifyLocationReached(reg, (u32)p, { 40, 60, 40 });
        const bool far = reg.get<quests::Quest>(qe)->state == quests::QuestState::Active;
        quests::notifyLocationReached(reg, (u32)p, { 41, 31, 40 });
        check(far && reg.get<quests::Quest>(qe)->state == quests::QuestState::Completed,
              "клад: сверху — не найден, докопался до тайника — найден");
    }
}

// ------------------------------------------------------------
// Голый номер сущности — только через reg.fromId (найдено проверкой
// настоящего пути цепочки, 18 октября 2026): `(ecs::Entity)номер` даёт
// поколение 0, а реестр сверяет поколение. Сданное задание уничтожается,
// его номер достаётся следующему с новым поколением — и взятое задание
// ложилось в журнал невидимым: не показывалось и не двигалось. Так же
// разговор, прилавок и торговля с жителем, чей номер переиспользован.
// ------------------------------------------------------------
void testEntityFromNumber() {
    group("сущность по номеру: текущее поколение, а не нулевое");
    ecs::Registry reg;
    const ecs::Entity first = reg.create();
    reg.destroy(first);
    const ecs::Entity again = reg.create();
    check(again.id == first.id && again.gen != first.gen, "номер переиспользован с новым поколением");
    check(!reg.alive(ecs::Entity{ again.id }) && reg.fromId(again.id) == again,
          "по голому номеру — только reg.fromId: приведение даёт мёртвый дескриптор");
    const char* FILES[] = {
        "app/src/main/cpp/src/npc/dialogue.cpp",          "app/src/main/cpp/src/main.cpp",
        "app/src/main/cpp/src/player/screen_action.cpp",  "app/src/main/cpp/src/ui/ui_system.cpp",
        "app/src/main/cpp/src/ui/ui_system_talk.cpp",     "app/src/main/cpp/src/ui/ui_system_craft.cpp",
    };
    std::string bad;
    for (const char* f : FILES) {
        const std::string src = readSource(f);
        for (usize at = src.find("(ecs::Entity)"); at != std::string::npos;
             at = src.find("(ecs::Entity)", at + 1)) {
            const char next = at + 13 < src.size() ? src[at + 13] : ' ';
            if (std::isalpha((unsigned char)next) || next == '_') { bad += f; bad += ' '; break; }
        }
    }
    check(bad.empty(), bad.empty() ? "приведений голого номера к сущности не осталось"
                                   : ("приведение номера к сущности: " + bad).c_str());
}
