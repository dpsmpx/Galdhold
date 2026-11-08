// ============================================================
// tools/hostcheck/engine_tests.cpp — проверки движка, без игры.
//
// Движок проверяется отдельно от Galdhold (решение Р1): эта
// программа включает только движковые заголовки (это сверяет
// check_engine_boundary.py) и линкуется только с объектами движка
// (tools/hostcheck/hostcheck.sh --engine). Проверке, которой понадобилась
// игра, здесь не собраться — её место в tests.cpp, как и проверкам
// того, как игра пользуется движком.
// ============================================================
#include "check.h"
#include "core/clipboard.h"
#include "core/crashlog.h"
#include "core/file_io.h"
#include "core/debug_metrics.h"
#include "core/det_math.h"
#include "core/log_ring.h"
#include "core/fixed_step.h"
#include "core/job_system.h"
#include "core/memory.h"
#include "core/orientation.h"
#include "config/engine_settings.h"
#include "config/graphics.h"
#include "data/toml.h"
#include "ecs/components.h"
#include "ecs/interpolation.h"
#include "ecs/registry.h"
#include "ecs/stable_id.h"
#include "entity/humanoid_rig.h"
#include "entity/locomotion.h"
#include "entity/rig.h"
#include "i18n/dictionary.h"
#include "platform/assets.h"
#include "platform/desktop_input.h"
#include "platform/desktop_services.h"
#include "platform/input.h"
#include "platform/system_info.h"
#include "platform/headless/headless_runner.h"
#include "physics/raycast.h"
#include "render/camera.h"
#include "render/frame_budget.h"
#include "render/iso_png.h"
#include "render/iso_projection.h"
#include "render/iso_save.h"
#include "render/iso_snapshot.h"
#include "render/ladder_look.h"
#include "render/ladder_sweep.h"
#include "render/lights.h"
#include "render/pass_sweep.h"
#include "render/shadow_cascades.h"
#include "render/voxel_model.h"
#include "save/save_file.h"
#include "save/save_format.h"
#include "save/save_slot.h"
#include "save/world_catalog.h"
#include "save/world_delta.h"
#include "save/zlib_util.h"
#include "sim/command_queue.h"
#include "sim/entity_key.h"
#include "sim/keyed_random.h"
#include "sim/participants.h"
#include "ui/ui_context.h"
#include "ui/ui_renderer.h"
#include "ui/ui_types.h"
#include "vk/vk_context.h"
#include "vk/vk_buffer.h"
#include "vk/vk_texture.h"
#include "world/day_cycle.h"
#include "world/noise.h"
#include "world/voxel_world.h"
#include "world/world_source.h"

#include <algorithm>
#include <csignal>
#include <unistd.h>
#include <sys/wait.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include <sys/stat.h>

// Дождаться, пока задачи мира кончатся: ждать, пока они идут, а не
// дедлайном по часам (то же правило, что loadUntilReady и drainWorldJobs
// у проверок игры, tests_common.h, — их проверки движка не видят, Р1).
// Отказ — две тысячи шагов по 5 мс подряд (10 с) без единой сделанной
// задачи планировщика и без сдвига числа задач мира; потолок — 24 000
// шагов (2 мин). Под санитайзерами задачи медленнее, но идут — окно не
// кончается раньше них, как прежний дедлайн в 5 с.
static bool settleJobs(const world::VoxelWorld& w) {
    u64 done = jobs::gJobs.jobsDone();
    usize inFlight = w.pendingJobs();
    for (int still = 0, total = 0; still < 2000 && total < 24000; ++total) {
        if (w.pendingJobs() == 0) return true;
        const u64 d = jobs::gJobs.jobsDone();
        const usize f = w.pendingJobs();
        if (d != done || f != inFlight) { done = d; inFlight = f; still = 0; }
        else ++still;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

// ------------------------------------------------------------
// Шум: диапазон, детерминированность, зависимость от seed
// ------------------------------------------------------------
void testNoise() {
    group("world::SimplexNoise");

    world::SimplexNoise n(12345);

    f32 lo = 1e9f, hi = -1e9f;
    f64 sum = 0.0;
    const int N = 40000;
    for (int i = 0; i < N; ++i) {
        const f32 x = (f32)(i % 211) * 0.137f;
        const f32 y = (f32)(i % 97)  * 0.311f;
        const f32 z = (f32)(i % 313) * 0.079f;
        const f32 v = n.sample3D(x, y, z);
        lo = v < lo ? v : lo;
        hi = v > hi ? v : hi;
        sum += v;
    }
    check(lo >= -1.05f && hi <= 1.05f, "значения лежат в [-1, 1]");
    check(hi - lo > 1.0f, "шум не вырожден (есть размах)");
    check(std::fabs(sum / N) < 0.1f, "среднее близко к нулю");

    check(n.sample3D(1.5f, 2.5f, 3.5f) == n.sample3D(1.5f, 2.5f, 3.5f),
          "детерминирован при повторном вызове");

    world::SimplexNoise same(12345);
    check(same.sample3D(7.1f, 0.3f, 2.2f) == n.sample3D(7.1f, 0.3f, 2.2f),
          "одинаковый seed даёт одинаковый результат");

    world::SimplexNoise other(999);
    check(other.sample3D(7.1f, 0.3f, 2.2f) != n.sample3D(7.1f, 0.3f, 2.2f),
          "другой seed даёт другой результат");

    // Непрерывность: соседние точки не должны отличаться скачком.
    f32 maxJump = 0.f;
    for (int i = 0; i < 2000; ++i) {
        const f32 x = (f32)i * 0.01f;
        const f32 d = std::fabs(n.sample3D(x, 4.f, 9.f) - n.sample3D(x + 0.01f, 4.f, 9.f));
        maxJump = d > maxJump ? d : maxJump;
    }
    check(maxJump < 0.2f, "функция непрерывна (нет разрывов)");

    const f32 f = n.fbm3D(3.f, 1.f, 2.f, 4);
    check(f >= -1.05f && f <= 1.05f, "fbm3D нормирован");
    const f32 r = n.ridged3D(3.f, 1.f, 2.f, 3);
    check(r >= 0.f && r <= 1.05f, "ridged3D в [0, 1]");
}

// ------------------------------------------------------------
// ECS: поколения, переиспользование индексов, пулы
// ------------------------------------------------------------
struct Pos { float x, y; };
struct Tag  { int v; };

void testRegistry() {
    group("ecs::Registry");

    ecs::Registry reg;
    const ecs::Entity a = reg.create();
    const ecs::Entity b = reg.create();

    check(a.valid() && b.valid(), "созданные сущности валидны");
    check(a != b, "дескрипторы различаются");
    check(reg.alive(a) && reg.alive(b), "обе живы");
    check(reg.aliveCount() == 2, "счётчик живых верен");

    reg.add<Pos>(a, Pos{1.f, 2.f});
    reg.add<Tag>(a, Tag{7});
    reg.add<Pos>(b, Pos{3.f, 4.f});

    check(reg.get<Pos>(a) && reg.get<Pos>(a)->x == 1.f, "компонент читается");
    check(reg.has<Tag>(a) && !reg.has<Tag>(b), "has<> различает сущности");

    reg.destroy(a);
    check(!reg.alive(a), "после destroy сущность мертва");
    check(reg.get<Pos>(a) == nullptr, "компоненты удалены вместе с сущностью");
    check(reg.alive(b) && reg.get<Pos>(b)->x == 3.f, "соседняя сущность не задета");
    check(reg.aliveCount() == 1, "счётчик уменьшился");

    // Индекс переиспользуется, но старый дескриптор не должен воскреснуть.
    const ecs::Entity c = reg.create();
    check(c.id == a.id, "индекс переиспользован");
    check(c != a, "поколение отличает новую сущность от старой");
    check(reg.alive(c) && !reg.alive(a), "старый дескриптор остался мёртвым");

    reg.destroy(a);   // повторное удаление старого дескриптора
    check(reg.alive(c), "повторный destroy старого дескриптора безвреден");

    // Перегрузка по «голому» индексу.
    reg.add<Tag>(c, Tag{42});
    check(reg.get<Tag>((u32)c.id) && reg.get<Tag>((u32)c.id)->v == 42,
          "доступ по u32-индексу работает");

    // View обходит только сущности со всеми компонентами.
    ecs::Registry v;
    const ecs::Entity e1 = v.create(), e2 = v.create(), e3 = v.create();
    v.add<Pos>(e1, Pos{}); v.add<Tag>(e1, Tag{1});
    v.add<Pos>(e2, Pos{});
    v.add<Tag>(e3, Tag{3});
    int visited = 0;
    v.view<Pos, Tag>().each([&](ecs::Entity, Pos&, Tag&) { ++visited; });
    check(visited == 1, "View пересекает наборы компонентов");

    // Долгий цикл создания и удаления не должен течь.
    // Хранилище — именно EnTT (требование ТЗ 3.2), а не своя реализация.
    {
        ecs::Registry e;
        const ecs::Entity x = e.create();
        e.add<Pos>(x, Pos{9.f, 9.f});
        auto& raw = e.raw();
        check(raw.valid(x.toEntt()), "сущность видна напрямую в entt::registry");
        check(raw.all_of<Pos>(x.toEntt()), "компонент лежит в хранилище EnTT");
        check(raw.storage<Pos>().size() == 1, "размер совпадает с storage EnTT");
        check(&raw.get<Pos>(x.toEntt()) == e.get<Pos>(x),
              "обёртка и EnTT указывают на один объект");
    }

    ecs::Registry churn;
    for (int i = 0; i < 5000; ++i) {
        const ecs::Entity e = churn.create();
        churn.add<Pos>(e, Pos{});
        churn.destroy(e);
    }
    check(churn.aliveCount() == 0, "циклы create/destroy не накапливают сущности");
    check(churn.pool<Pos>().size() == 0, "пул компонентов пуст после удалений");
}

// ------------------------------------------------------------
// Аллокаторы
// ------------------------------------------------------------
void testMemory() {
    group("mem::Arena / mem::Pool");

    mem::Arena arena(4096);
    void* first = arena.alloc(16);
    check(first != nullptr, "первое выделение не падает");

    bool aligned = true;
    for (int i = 0; i < 200; ++i) {
        void* p = arena.alloc(64, 16);
        if (!p || ((usize)p & 15u) != 0) { aligned = false; break; }
    }
    check(aligned, "выравнивание соблюдается через границы блоков");

    void* big = arena.alloc(1 << 16);   // больше размера блока
    check(big != nullptr, "запрос больше блока обслуживается");

    arena.reset();
    check(arena.alloc(32) != nullptr, "после reset арена снова выдаёт память");

    struct Node { int v; Node* next; };
    mem::Pool<Node> pool(64);
    std::vector<Node*> live;
    for (int i = 0; i < 500; ++i) {
        Node* n = pool.alloc();
        if (!n) break;
        n->v = i;
        live.push_back(n);
    }
    check(live.size() == 500, "пул выдал все запрошенные объекты");

    bool stable = true;
    for (usize i = 0; i < live.size(); ++i)
        if (live[i]->v != (int)i) stable = false;
    check(stable, "адреса остаются валидными после роста пула");

    for (Node* n : live) pool.free(n);
    check(pool.liveCount() == 0, "все слоты возвращены");

    Node* again = pool.alloc();
    check(again != nullptr, "слоты переиспользуются");
    pool.free(again);

    // ---- std::pmr поверх арены (требование ТЗ 3.2) ----
    mem::Arena pmrArena(1 << 16);
    mem::ArenaResource res(pmrArena);

    std::pmr::vector<int> v(&res);
    for (int i = 0; i < 5000; ++i) v.push_back(i);
    bool contentOk = (v.size() == 5000);
    for (int i = 0; i < 5000 && contentOk; ++i)
        if (v[(usize)i] != i) contentOk = false;
    check(contentOk, "std::pmr::vector поверх арены хранит данные верно");

    const usize usedBefore = pmrArena.totalBytes();
    check(usedBefore > 0, "выделения ушли в арену, а не в кучу");

    v.clear();
    v.shrink_to_fit();
    pmrArena.reset();
    std::pmr::vector<int> v2(&res);
    v2.push_back(7);
    check(v2.size() == 1 && v2[0] == 7, "после reset арену можно использовать снова");
    check(res.is_equal(res), "ресурс равен сам себе");
}

// ------------------------------------------------------------
// Планировщик задач
// ------------------------------------------------------------
std::atomic<int> g_jobCounter{0};
void incJob(void*) { g_jobCounter.fetch_add(1, std::memory_order_relaxed); }

void testJobSystem() {
    group("jobs::JobSystem");

    jobs::gJobs.start(4);

    g_jobCounter.store(0);
    jobs::Counter c;
    for (int i = 0; i < 200; ++i) jobs::gJobs.submit(&c, &incJob, nullptr);
    c.wait();
    check(g_jobCounter.load() == 200, "все задачи выполнены, счётчик дошёл до нуля");

    // Регрессия: parallelFor увеличивал счётчик дважды и вис навсегда.
    std::atomic<int> sum{0};
    jobs::gJobs.parallelFor(10000, 64, [&](u32 b, u32 e) {
        int local = 0;
        for (u32 i = b; i < e; ++i) local += 1;
        sum.fetch_add(local, std::memory_order_relaxed);
    });
    check(sum.load() == 10000, "parallelFor обходит весь диапазон и не виснет");

    std::atomic<int> single{0};
    jobs::gJobs.parallelFor(1, 64, [&](u32 b, u32 e) {
        single.fetch_add((int)(e - b), std::memory_order_relaxed);
    });
    check(single.load() == 1, "parallelFor корректен на одном элементе");

    jobs::gJobs.parallelFor(0, 64, [&](u32, u32) { single.fetch_add(1000); });
    check(single.load() == 1, "пустой диапазон ничего не выполняет");

    jobs::gJobs.stop();

    // Регрессия: без воркеров задачи некому было разбирать, и
    // parallelFor ждал вечно.
    {
        jobs::JobSystem idle;                       // не запущен
        std::atomic<int> n{0};
        idle.parallelFor(1000, 16, [&](u32 b, u32 e) { n.fetch_add((int)(e - b)); });
        check(n.load() == 1000, "parallelFor без воркеров выполняется на месте, а не виснет");
    }
    // Регрессия: из задачи единственного воркера parallelFor раскладывал
    // куски в его же очередь и ждал их, не разбирая её, — вечно.
    {
        jobs::JobSystem js;
        js.start(1);
        struct Ctx { jobs::JobSystem* js; std::atomic<int> n{0}; } ctx{ &js };
        jobs::Counter c;
        js.submit(&c, [](void* p) {
            auto* x = (Ctx*)p;
            x->js->parallelFor(100, 4, [x](u32 b, u32 e) { x->n.fetch_add((int)(e - b)); });
        }, &ctx);
        c.wait();
        check(ctx.n.load() == 100, "parallelFor из воркера не блокирует его навсегда");
        js.stop();
    }

    // Без работы воркеры спят, а не опрашивают очередь. Раньше они
    // просыпались каждые 2 мс — пятьсот раз в секунду каждый, в меню и
    // на паузе тоже.
    {
        jobs::JobSystem js;
        js.start(3);
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        char m[160];
        std::snprintf(m, sizeof(m), "без работы воркеры спят: пробуждений впустую за 0,25 с — %llu",
                      (unsigned long long)js.idleWakeups());
        check(js.idleWakeups() < 5, m);

        // Задачи, которые задачи кладут в свои очереди, будят соседей и
        // выполняются все: уведомление при постановке в свою очередь
        // не теряется.
        struct Fan { jobs::JobSystem* js; jobs::Counter* c; std::atomic<int> n{0}; };
        struct Node { Fan* fan; int depth; };
        static std::vector<Node> nodes;
        nodes.assign(1 + 4 + 16 + 64 + 256, Node{});
        static std::atomic<int> nextNode{0};
        nextNode.store(0);
        jobs::Counter c;
        Fan fan{ &js, &c };
        struct Run {
            static void job(void* p) {
                Node* nd = (Node*)p;
                nd->fan->n.fetch_add(1);
                if (nd->depth >= 4) return;
                for (int k = 0; k < 4; ++k) {
                    Node* ch = &nodes[(usize)nextNode.fetch_add(1)];
                    ch->fan = nd->fan;
                    ch->depth = nd->depth + 1;
                    nd->fan->js->submit(nd->fan->c, &Run::job, ch);
                }
            }
        };
        Node* root = &nodes[(usize)nextNode.fetch_add(1)];
        root->fan = &fan;
        root->depth = 0;
        js.submit(&c, &Run::job, root);
        c.wait();
        check(fan.n.load() == 341, "задачи из задач выполняются все — ни одна не потерялась");
        js.stop();
    }
    // Остановка будит уснувших: флаг меняется под общим замком, и
    // join не ждёт вечно даже без опроса.
    {
        bool ok = true;
        for (int i = 0; i < 200; ++i) {
            jobs::JobSystem js;
            js.start(2);
            if (i % 2) std::this_thread::sleep_for(std::chrono::microseconds(50));
            js.stop();
            ok &= !js.running();
        }
        check(ok, "двести запусков и остановок подряд — ни одна не зависла");
    }
}

// ------------------------------------------------------------
// Формат сохранений
// ------------------------------------------------------------
void testSaveFormat() {
    group("save::ByteWriter / ByteReader");

    save::ByteWriter w;
    w.writeU8(0xAB);
    w.writeU16(0x1234);
    w.writeU32(0xDEADBEEF);
    w.writeU64(0x0123456789ABCDEFull);
    w.writeI32(-42);
    w.writeF32(3.5f);
    w.writeF64(-2.25);
    w.varU32(300);
    w.varI32(-77);
    w.str(std::string("привет"));

    save::ByteReader r(w.data());
    u8 a8 = 0; u16 a16 = 0; u32 a32 = 0; u64 a64 = 0;
    check(r.u8v(a8)  && a8  == 0xAB,       "u8 туда-обратно");
    check(r.u16v(a16) && a16 == 0x1234,    "u16 туда-обратно");
    check(r.u32v(a32) && a32 == 0xDEADBEEF,"u32 туда-обратно");
    check(r.u64v(a64) && a64 == 0x0123456789ABCDEFull, "u64 туда-обратно");

    i32 ai = 0; f32 af = 0; f64 ad = 0;
    check(r.i32v(ai) && ai == -42,   "знаковое i32 переживает запись");
    check(r.f32v(af) && af == 3.5f,  "f32 переживает запись");
    check(r.f64v(ad) && ad == -2.25, "f64 переживает запись");

    u32 av = 0; i32 avi = 0;
    check(r.varU32v(av) && av == 300, "varint u32");
    check(r.varI32v(avi) && avi == -77, "zigzag varint i32");

    std::string s;
    check(r.strv(s) && s == "привет", "строка в UTF-8");
    check(r.ok(), "чтение без ошибок");
    check(r.remaining() == 0, "буфер прочитан целиком");

    // Обрезанный буфер должен выставить ошибку, а не читать за границу.
    save::ByteReader bad(w.data().data(), 2);
    u32 dummy = 0;
    check(!bad.u32v(dummy) && !bad.ok(), "чтение за границей помечается ошибкой");
}

// ------------------------------------------------------------
// Игровые сутки
// ------------------------------------------------------------
void testDayCycle() {
    group("world::DayCycle");

    world::DayCycle c;
    c.reset(0.30f, 0);
    check(!c.isNight(), "утро — не ночь");
    check(c.day() == 0, "счётчик суток стартует с нуля");

    // Полдень ярче полуночи.
    c.reset(0.50f, 0);
    const f32 noonLight = c.skyLight();
    c.reset(0.00f, 0);
    const f32 midnightLight = c.skyLight();
    check(noonLight > midnightLight, "днём светлее, чем ночью");
    check(midnightLight >= 0.10f, "ночью не абсолютная темнота");
    check(noonLight <= 1.01f, "освещённость не превышает единицу");

    c.reset(0.00f, 0);
    check(c.isNight(), "полночь — ночь");
    c.reset(0.90f, 0);
    check(c.isNight(), "поздний вечер — ночь");

    // Солнце поднимается к полудню и садится к полуночи.
    c.reset(0.50f, 0);
    check(c.sunElevation() > 0.9f, "в полдень солнце в зените");
    c.reset(0.00f, 0);
    check(c.sunElevation() < -0.9f, "в полночь солнце в надире");

    // Переход суток происходит ровно один раз.
    c.reset(0.99f, 3);
    i32 changes = 0;
    for (int i = 0; i < 200; ++i) {
        c.tick(world::DayCycle::DAY_LENGTH_SEC * 0.001f);
        if (c.dayJustChanged()) ++changes;
    }
    check(changes == 1, "смена суток срабатывает один раз");
    check(c.day() == 4, "номер суток увеличился");
    check(c.timeOfDay() >= 0.f && c.timeOfDay() < 1.f, "время суток остаётся в [0,1)");

    // Сериализация восстанавливает состояние.
    world::DayCycle d;
    d.setRaw(0.625f, 12);
    check(d.day() == 12 && std::fabs(d.rawTime() - 0.625f) < 1e-5f,
          "состояние восстанавливается из сохранения");
}

void testRenderPassSync() {
    group("vk: зависимость прохода рендера");

    // Проход рендера живёт в отдельном модуле: его же строит
    // офлайн-проверка графики tools/vkcheck, а vk_context.cpp тянет
    // за собой окно Android.
    const std::string rp = readSource("app/src/main/cpp/src/vk/vk_renderpass.cpp");
    const std::string src = readSource("app/src/main/cpp/src/vk/vk_context.cpp");
    if (src.empty() || rp.empty()) {
        check(true, "исходники vk не найдены, проверка пропущена");
        return;
    }

    // Зависимости одни на все проходы: конвейеры сцены рисуют и в кадр
    // экрана, и в свою картинку сцены, а совместимость проходов
    // требует полного совпадения зависимостей.
    const std::string st = readSource("app/src/main/cpp/src/vk/vk_scene_target.cpp");
    const usize vrp = rp.find("bool createVoxelRenderPass(");
    check(vrp != std::string::npos && rp.find("frameDependencies(dep);", vrp) != std::string::npos,
          "кадр экрана берёт общие зависимости");
    check(st.find("frameDependencies(dep);") != std::string::npos,
          "картинка сцены — те же");

    const usize beg = rp.find("void frameDependencies(");
    check(beg != std::string::npos, "общие зависимости подпрохода на месте");
    if (beg == std::string::npos) return;
    const std::string d = rp.substr(beg, rp.find("\n}\n", beg) - beg);

    const usize src_ = d.find("dep[0].srcStageMask");
    const usize dst_ = d.find("dep[0].dstStageMask");
    check(src_ != std::string::npos && dst_ != std::string::npos && src_ < dst_,
          "обе половины зависимости заданы");
    if (src_ == std::string::npos || dst_ == std::string::npos) return;

    const std::string srcHalf = d.substr(src_, dst_ - src_);
    check(srcHalf.find("LATE_FRAGMENT_TESTS") != std::string::npos,
          "ждём позднюю стадию тестов глубины прошлого кадра");
    check(srcHalf.find("VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT") != std::string::npos,
          "и делаем его записи глубины доступными");
    check(srcHalf.find("VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT") != std::string::npos,
          "то же для цвета");

    const std::string dstHalf = d.substr(dst_, d.find("dep[1]", dst_) - dst_);
    check(dstHalf.find("VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT") != std::string::npos,
          "тест глубины читает — чтение указано во второй половине");
    check(d.find("dep[1].dstStageMask") != std::string::npos &&
          d.find("VK_PIPELINE_STAGE_TRANSFER_BIT", d.find("dep[1].dstStageMask")) != std::string::npos,
          "на выходе нарисованное ждёт и копирование кадра в память");

    // --- Отвергнутая отправка не должна оборачиваться зависанием ---
    //
    // Забор кадра подаёт vkQueueSubmit. Если отправку отвергли, его не
    // подадут никогда, а ждут его без срока: приложение замирает без
    // единой строки в журнале. И показывать после провала отправки
    // нельзя — показ ждёт семафор, которого тоже никто не подаст.
    const usize efb = src.find("void Context::endFrame()");
    check(efb != std::string::npos, "endFrame на месте");
    if (efb != std::string::npos) {
        const std::string ef = src.substr(efb);
        const usize fail = ef.find("if (sub != VK_SUCCESS)");
        const usize pres = ef.find("vkQueuePresentKHR");
        check(fail != std::string::npos && pres != std::string::npos && fail < pres,
              "неудача отправки разбирается до показа");
        if (fail != std::string::npos && pres != std::string::npos && fail < pres) {
            const std::string branch = ef.substr(fail, pres - fail);
            check(branch.find("return;") != std::string::npos,
                  "после отвергнутой отправки кадр не показывается");
        }
    }

    check(src.find("if (framePending_[currentFrame_])") != std::string::npos,
          "забор ждут, только если его кто-то обещал подать");

    // --- Слой проверки включается сам, если он есть ---
    check(src.find("instanceLayerPresent(\"VK_LAYER_KHRONOS_validation\")")
              != std::string::npos,
          "наличие слоя проверки спрашивают у загрузчика");
    check(src.find("(void)layers;") == std::string::npos,
          "и не выбрасывают список слоёв, не дойдя до vkCreateInstance");
    check(src.find("ci.enabledLayerCount       = (u32)layers.size();")
              != std::string::npos,
          "найденный слой попадает в VkInstanceCreateInfo");
}

// ------------------------------------------------------------
// Договор vk::Buffer::map().
//
// map() возвращал сохранённый при создании указатель, а unmap() его
// обнулял — и второй map() отдавал nullptr, ничего об этом не
// сообщая. Единственный, кто этим пользовался, — интерфейс: он писал
// вершины, снимал отображение и на следующем кадре получал nullptr,
// молча пропуская отрисовку. Интерфейс жил ровно два первых кадра за
// весь запуск; в журнале это выглядело как «вершин 3468,
// нарисовано 0» и держалось много сборок подряд.
//
// Заглушки Vulkan на хосте не выделяют настоящей памяти, поэтому
// проверяем то, что от них не зависит: договор о том, что map()
// после unmap() обязан вернуть отображение, а не тишину.
// ------------------------------------------------------------
void testBufferMapContract() {
    group("vk::Buffer: отображение памяти");

    // Смотрим на исходный текст: на хосте настоящий VkDevice создать
    // нечем, а договор проверить надо.
    const char* path = "app/src/main/cpp/src/vk/vk_buffer.cpp";
    std::FILE* f = std::fopen(path, "rb");
    if (!f) {   // запуск не из корня проекта — проверку пропускаем
        check(true, "исходник vk_buffer.cpp не найден, проверка пропущена");
        return;
    }
    std::string src;
    char buf[4096];
    usize n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) src.append(buf, n);
    std::fclose(f);

    const usize mapPos = src.find("void* Buffer::map()");
    check(mapPos != std::string::npos, "map() на месте");
    if (mapPos == std::string::npos) return;

    const usize mapEnd = src.find("\n}", mapPos);
    const std::string body = src.substr(mapPos, mapEnd - mapPos);

    check(body.find("vkMapMemory") != std::string::npos,
          "map() создаёт отображение, если его нет, а не возвращает тишину");

    // И тот, кто этим пользуется, отображение больше не снимает.
    std::FILE* uf = std::fopen("app/src/main/cpp/src/ui/ui_renderer.cpp", "rb");
    check(uf != nullptr, "исходник ui_renderer.cpp на месте");
    if (uf) {
        std::string ui;
        while ((n = std::fread(buf, 1, sizeof(buf), uf)) > 0) ui.append(buf, n);
        std::fclose(uf);
        check(ui.find(".unmap()") == std::string::npos,
              "интерфейс не снимает отображение своих вершинных буферов");
    }

    // --- Данные кадра пишутся после ожидания на заборе ---
    //
    // Буферов камеры столько же, сколько кадров в работе, и выбираются
    // они по номеру кадра. Слот, в который пишем сейчас, последний раз
    // читался кадром, отправленным двумя кадрами назад; дождаться его
    // можно только на заборе, а забор ждёт beginFrame(). Значит писать
    // в такой буфер из prepareFrame(), который идёт ДО beginFrame(),
    // нельзя: процессор перепишет матрицы прямо во время того, как GPU
    // рисует ими предыдущий кадр, и геометрия перестанет сходиться
    // сама с собой.
    std::FILE* rf = std::fopen("app/src/main/cpp/src/render/render_system.cpp", "rb");
    check(rf != nullptr, "исходник render_system.cpp на месте");
    if (rf) {
        std::string rs;
        while ((n = std::fread(buf, 1, sizeof(buf), rf)) > 0) rs.append(buf, n);
        std::fclose(rf);

        const usize prep = rs.find("void RenderSystem::prepareFrame");
        const usize rend = rs.find("void RenderSystem::render(");
        check(prep != std::string::npos && rend != std::string::npos &&
              prep < rend, "prepareFrame и render на месте");

        if (prep != std::string::npos && rend != std::string::npos && prep < rend) {
            const std::string prepBody = rs.substr(prep, rend - prep);
            check(prepBody.find("uboBuffers_[") == std::string::npos ||
                  prepBody.find("uboBuffers_[frame].write") == std::string::npos,
                  "prepareFrame не пишет в буфер камеры: забор ещё не дождан");

            const std::string rendBody = rs.substr(rend);
            check(rendBody.find("uboBuffers_[frame].write") != std::string::npos,
                  "render пишет камеру сам — после ожидания на заборе");
        }
    }

    // --- Семафор показа принадлежит изображению, а не слоту кадра ---
    //
    // renderFinished_ ждёт vkQueuePresentKHR, а показ асинхронный: он
    // может быть ещё не выполнен, когда очередь кадров вернётся к тому
    // же слоту. Выбирая семафор по номеру кадра, мы подавали сигнал на
    // семафор, которого кто-то ещё ждёт, — а это неопределённое
    // поведение, из которого на экран попадает недорисованное.
    std::FILE* vf = std::fopen("app/src/main/cpp/src/vk/vk_context.cpp", "rb");
    check(vf != nullptr, "исходник vk_context.cpp на месте");
    if (vf) {
        std::string vc;
        while ((n = std::fread(buf, 1, sizeof(buf), vf)) > 0) vc.append(buf, n);
        std::fclose(vf);

        check(vc.find("renderFinished_[imgIdx_]") != std::string::npos,
              "семафор показа выбирается по изображению");
        check(vc.find("renderFinished_[currentFrame_]") == std::string::npos,
              "и не по слоту кадра");
        check(vc.find("imagesInFlight_[imgIdx_]") != std::string::npos,
              "занятость изображения отслеживается отдельно от слота кадра");
    }
}

// ------------------------------------------------------------
// Ни один выход из выгрузки не теряет меш
//
// ChunkManager::requeueMesh умеет вернуть меш в очередь — но толку от
// этого ровно столько, сколько путей выхода из uploadChunks им
// пользуются. Забранный меш из очереди уже вычеркнут, и второго
// шанса не будет: пропущенный путь — это дыра в ландшафте, которая
// не зарастёт.
//
// Путей ровно три: пакет передачи не открылся (тогда потеряны ВСЕ
// меши кадра), выгрузка не удалась (потерян один), выгрузка удалась
// (меш на месте, квады можно отпускать). Проверяем, что первые два
// возвращают, а третий — отпускает.
// ------------------------------------------------------------
void testFailedUploadGoesBackToTheQueue() {
    group("рендер: неудавшаяся выгрузка возвращается в очередь");

    const std::string cr =
        readSource("app/src/main/cpp/src/render/chunk_renderer.cpp");
    if (cr.empty()) {
        check(true, "исходник не найден, проверка пропущена");
        return;
    }

    const usize body = cr.find("void ChunkRenderer::uploadChunks(");
    check(body != std::string::npos, "ChunkRenderer::uploadChunks на месте");
    if (body == std::string::npos) return;
    const usize bodyEnd = cr.find("\n}\n", body);
    check(bodyEnd != std::string::npos, "конец uploadChunks найден");
    if (bodyEnd == std::string::npos) return;
    const std::string win = cr.substr(body, bodyEnd - body);

    // Пакет не открылся — возвращаем весь забранный кадр.
    const usize batch = win.find("beginTransferBatch");
    check(batch != std::string::npos, "пакет передачи открывается здесь же");
    if (batch == std::string::npos) return;
    const usize batchFail = win.find("VK_NULL_HANDLE", batch);
    const usize batchLoop = win.find("for (const auto& rm : ready)", batch);
    check(batchFail != std::string::npos, "неоткрывшийся пакет обрабатывается");
    check(batchLoop != std::string::npos && batchLoop > batchFail,
          "и обрабатывается обходом всего забранного");
    if (batchFail == std::string::npos || batchLoop == std::string::npos) return;
    const usize batchRequeue = win.find("requeueMesh", batchFail);
    check(batchRequeue != std::string::npos && batchRequeue < win.find("staging_.collect"),
          "не открывшийся пакет возвращает в очередь ВСЕ меши кадра");

    // Каждый из трёх исходов разобран, и разобран по-своему.
    const usize done    = win.find("Upload::Done");
    const usize nothing = win.find("Upload::Nothing");
    const usize failed  = win.find("Upload::Failed");
    check(done    != std::string::npos, "исход «выгружено» разобран");
    check(nothing != std::string::npos, "исход «нечего выгружать» разобран");
    check(failed  != std::string::npos, "исход «не смогли» разобран");
    if (done == std::string::npos || nothing == std::string::npos ||
        failed == std::string::npos) return;

    auto tail = [&](usize from) {
        const usize nl = win.find('\n', from);
        return win.substr(from, nl == std::string::npos ? std::string::npos
                                                        : nl - from);
    };
    check(tail(done).find("releaseQuads") != std::string::npos,
          "выгруженный меш отпускает свои квады");
    check(tail(nothing).find("requeueMesh") == std::string::npos,
          "чанк без квадов в очередь не возвращается");
    check(tail(failed).find("requeueMesh") != std::string::npos,
          "неудавшаяся выгрузка возвращается в очередь");

    // Сорванная выгрузка оставляет прежний меш, и он рисуется дальше —
    // со своими числами. Число непрозрачных индексов, центр прозрачной
    // геометрии и номер вокселей нового меша попадают в GpuMesh только
    // после последнего срыва: иначе прежний буфер читается за краем.
    const usize up = cr.find("ChunkRenderer::Upload ChunkRenderer::uploadMesh(");
    check(up != std::string::npos, "ChunkRenderer::uploadMesh на месте");
    if (up == std::string::npos) return;
    const usize upEnd = cr.find("\n}\n", up);
    check(upEnd != std::string::npos, "конец uploadMesh найден");
    if (upEnd == std::string::npos) return;
    const std::string mesh = cr.substr(up, upEnd - up);
    const usize lastFail = mesh.rfind("return Upload::Failed");
    check(lastFail != std::string::npos, "срывы выгрузки разобраны");
    if (lastFail == std::string::npos) return;
    // Пустой меш (ни одного индекса) — тоже успех, и он раньше срывов.
    const usize empty = mesh.find("if (scratchIndices_.empty())");
    check(empty != std::string::npos, "пустой меш разобран");
    if (empty == std::string::npos) return;
    const usize emptyEnd = mesh.find("return Upload::Done", empty);
    for (const char* f : { "gm.opaqueIndices = ", "gm.blendCenter = ", "gm.revision = " }) {
        bool written = false, early = false;
        for (usize w = mesh.find(f); w != std::string::npos; w = mesh.find(f, w + 1)) {
            written = true;
            if (!(w > empty && w < emptyEnd) && w < lastFail) early = true;
        }
        check(written && !early,
              (std::string(f) + "— только когда выгрузка удалась").c_str());
    }
    check(mesh.find("gm.opaqueIndices,") == std::string::npos &&
              mesh.find("&gm.blendCenter") == std::string::npos,
          "сборка вершин пишет числа не прямо в лежащий меш");
}

// ------------------------------------------------------------
// Бюджет кадра: автонастройка и динамическое разрешение
// ------------------------------------------------------------
void testFrameBudgetControllers() {
    group("графика: автонастройка и динамическое разрешение решают спокойно");
    const f32 budget = render::frameBudgetMs(60.f);
    check(std::fabs(budget - 1000.f / 60.f) < 1e-3f, "бюджет цели 60 — 16,7 мс");
    check(std::fabs(render::frameBudgetMs(120.f) - 1000.f / 120.f) < 1e-3f,
          "бюджет цели 120 — 8,3 мс");
    check(std::fabs(render::frameBudgetMs(0.f) - 1000.f / 60.f) < 1e-3f,
          "цель не задана — 60 кадров");

    // Кто судит кадр: страж 30 кадров молчит только при тяжёлой
    // нагрузке, развёртке и выключенном страже (полигон).
    {
        config::GraphicsSettings g;
        auto j = render::frameJudges(g, false, true);
        check(j.tune && j.floor, "обычно — и автонастройка, и страж");
        g.autoTune = false;
        j = render::frameJudges(g, false, true);
        check(!j.tune && j.floor, "автонастройка выключена — страж всё равно судит (Р15)");
        g.heavyLoad = true;
        j = render::frameJudges(g, false, true);
        check(!j.tune && !j.floor, "тяжёлая нагрузка — ни стража, ни автонастройки");
        g.autoTune = true;
        j = render::frameJudges(g, false, true);
        check(!j.tune && !j.floor, "и при включённой автонастройке");
        g.heavyLoad = false;
        check(render::frameJudges(g, true, true).floor == false &&
                  render::frameJudges(g, false, false).floor == false &&
                  render::frameJudges(g, false, false).tune,
              "развёртка — никто; полигон — без стража");
    }

    // ---- AutoTune ----
    {
        using render::AutoTune;
        const f32 dt = 1.f / 30.f;
        char m[160];
        AutoTune a;
        a.reset(0, 20);
        // Прогрев: сколько бы ни было медленно, решений нет.
        bool early = false;
        for (f32 tt = 0.f; tt < AutoTune::WARMUP_SEC * 0.9f; tt += dt)
            if (a.addFrame(17.f, budget, dt, false)) early = true;
        check(!early && a.depth() == 0, "в прогреве решений нет");
        // Чуть не успевает — вниз на одну ступень, но по окну.
        bool changed = false;
        f32 t = 0.f;
        while (!changed && t < 20.f) { changed = a.addFrame(17.f, budget, dt, false); t += dt; }
        std::snprintf(m, sizeof(m), "чуть не успевает — ступень вниз, через %.1f с (окно %.0f с)",
                      (double)t, (double)AutoTune::WINDOW_SEC);
        check(changed && a.depth() == 1 && t >= AutoTune::WINDOW_SEC * 0.9f, m);
        // Запас — назад к выбранному нельзя: с нуля уже спускались.
        for (f32 tt = 0.f; tt < 40.f; tt += dt) a.addFrame(4.f, budget, dt, false);
        check(a.depth() == 1, "туда, откуда спустились в этой сессии, не возвращается");

        // Сильно не успевает — сразу на несколько ступеней.
        AutoTune b;
        b.reset(0, 20);
        changed = false;
        for (f32 tt = 0.f; tt < 20.f && !changed; tt += dt) changed = b.addFrame(40.f, budget, dt, false);
        std::snprintf(m, sizeof(m), "кадр в 2,4 раза тяжелее бюджета — сразу %u ступени", b.depth());
        check(changed && b.depth() == 3, m);
        for (f32 tt = 0.f; tt < 200.f; tt += dt) b.addFrame(40.f, budget, dt, false);
        check(b.depth() == 20, "и так до низа лестницы, не дальше");

        // Запас держится долго — ступень назад, к выбранному.
        AutoTune c;
        c.reset(5, 20);
        f32 up = -1.f;
        t = 0.f;
        for (; t < 60.f; t += dt)
            if (c.addFrame(4.f, budget, dt, false)) { up = t; break; }
        std::snprintf(m, sizeof(m), "запас — ступень назад через %.1f с (держать %.0f с)",
                      (double)up, (double)AutoTune::UP_HOLD_SEC);
        check(c.depth() == 4 && up >= AutoTune::UP_HOLD_SEC, m);
        for (f32 tt = 0.f; tt < 200.f; tt += dt) c.addFrame(4.f, budget, dt, false);
        check(c.depth() == 0, "с запасом — до выбранного целиком");

        AutoTune d;
        d.reset(5, 20);
        for (f32 tt = 0.f; tt < 60.f; tt += dt) d.addFrame(4.f, budget, dt, false, false);
        check(d.depth() == 5, "без меток GPU назад не шагает");
        AutoTune e;
        e.reset(3, 20);
        for (f32 tt = 0.f; tt < 60.f; tt += dt) e.addFrame(40.f, budget, dt, true);
        check(e.depth() == 3, "кадры загрузки (busy) в замер не идут");
        AutoTune f;
        f.reset(3, 20);
        for (f32 tt = 0.f; tt < 60.f; tt += dt) f.addFrame(12.f, budget, dt, false);
        check(f.depth() == 3 && f.changes() == 0, "в зазоре между порогами — ни одной смены");
        AutoTune z;
        z.reset(7, 0);
        check(z.depth() == 0, "снижать нечего — глубина ноль");
        for (f32 tt = 0.f; tt < 20.f; tt += dt) z.addFrame(40.f, budget, dt, false);
        check(z.depth() == 0, "и не растёт");

        // ---- По интервалу показанных кадров ----
        //
        // Интервал упирается в экран и предел частоты: при них он равен
        // бюджету, и это не нехватка. Без меток GPU автонастройка
        // читала синхронизацию с экраном как нехватку и сползала до
        // низа лестницы.
        AutoTune v;
        v.reset(0, 20);
        for (f32 tt = 0.f; tt < 60.f; tt += 1.f / 60.f)
            v.addFrame(budget + ((u32)(tt * 60.f) % 3 == 0 ? 0.4f : -0.2f), budget,
                       1.f / 60.f, false, false, true);
        check(v.depth() == 0, "по интервалу: кадр ровно в синхронизацию с экраном — не нехватка");
        AutoTune w;
        w.reset(0, 20);
        changed = false;
        for (f32 tt = 0.f; tt < 20.f && !changed; tt += dt)
            changed = w.addFrame(budget * 1.2f, budget, dt, false, false, true);
        check(changed && w.depth() == 1, "по интервалу: заметно реже цели — ступень вниз");
    }

    // ---- Страж 30 кадров (Р15) ----
    //
    // Та же лестница и тот же AutoTune, но цель — 30 кадров, а замер —
    // интервал показанного кадра. Порог работает и при выключенной
    // автонастройке (решение автора 3 октября 2026).
    {
        using render::AutoTune;
        const f32 floorMs = render::FLOOR_BUDGET_MS;
        check(std::fabs(floorMs - 1000.f / 30.f) < 1e-3f, "бюджет стража — 33 мс");
        char m[256];
        // Экран, который сам держит кадр на 30: интервал ровно 33 мс с
        // дрожью — минута без единой смены.
        const AutoTune::FloorRule FLOOR{};
        AutoTune cap{FLOOR};
        cap.reset(0, 20);
        const f32 step = 1.f / 30.f;
        for (u32 i = 0; i < 1800; ++i)
            cap.addFrame(floorMs + (i % 4 == 0 ? 0.9f : -0.3f), floorMs, step, false, true, true);
        check(cap.depth() == 0 && cap.changes() == 0,
              "экран на 30 кадров — не нехватка: минута без смен");
        // 25 кадров — вниз, после двух окон подряд, и дальше, пока кадров
        // меньше 30.
        AutoTune slow{FLOOR};
        slow.reset(0, 20);
        f32 t = 0.f;
        bool changed = false;
        while (!changed && t < 30.f) {
            changed = slow.addFrame(40.f, floorMs, 0.04f, false, true, true);
            t += 0.04f;
        }
        std::snprintf(m, sizeof(m), "25 кадров — ступень вниз через %.1f с (два окна подряд)", (double)t);
        check(changed && slow.depth() == 1 &&
                  t >= AutoTune::WARMUP_SEC + AutoTune::WINDOW_SEC * (f32)AutoTune::FLOOR_CONFIRM_WINDOWS * 0.95f &&
                  t < AutoTune::WARMUP_SEC + AutoTune::WINDOW_SEC * (f32)(AutoTune::FLOOR_CONFIRM_WINDOWS + 1), m);
        for (f32 tt = 0.f; tt < 60.f; tt += 0.04f) slow.addFrame(40.f, floorMs, 0.04f, false, true, true);
        check(slow.depth() > 1, "кадров всё ещё меньше 30 — ниже по лестнице");
        // Процессор, а не GPU (PERF-002): кадр 40 мс, а GPU занят 12 мс —
        // ступени лестницы (почти все — GPU) этого не снимут: минута без
        // спуска, окна отмечены процессорными; затем минута покоя — та же
        // глубина. GPU 38 мс — спуск, как прежде; без меток GPU — тоже.
        {
            AutoTune cpu{FLOOR};
            cpu.reset(0, 20);
            for (f32 tt = 0.f; tt < 60.f; tt += 0.04f)
                cpu.addFrame(40.f, floorMs, 0.04f, false, true, true, false, 12.f);
            const u32 cpuWins = cpu.cpuShortWindows();
            for (f32 tt = 0.f; tt < 60.f; tt += 1.f / 60.f)
                cpu.addFrame(16.7f, floorMs, 1.f / 60.f, false, true, true, false, 8.f);
            std::snprintf(m, sizeof(m), "кадр 40 мс при GPU 12 мс — минута без спуска (окон процессорной нехватки %u), "
                          "и после покоя глубина %u", cpuWins, cpu.depth());
            check(cpu.depth() == 0 && cpu.changes() == 0 && cpuWins >= 20 && cpu.lastShare() < 0.01f, m);
            AutoTune gpu{FLOOR};
            gpu.reset(0, 20);
            bool down = false;
            for (f32 tt = 0.f; tt < 30.f && !down; tt += 0.04f)
                down = gpu.addFrame(40.f, floorMs, 0.04f, false, true, true, false, 38.f);
            AutoTune blind{FLOOR};
            blind.reset(0, 20);
            bool blindDown = false;
            for (f32 tt = 0.f; tt < 30.f && !blindDown; tt += 0.04f)
                blindDown = blind.addFrame(40.f, floorMs, 0.04f, false, true, true, false, 0.f);
            check(down && gpu.depth() >= 1 && gpu.cpuShortWindows() == 0 && blindDown && blind.depth() >= 1,
                  "кадр 40 мс при GPU 38 мс — спуск, как прежде; без меток GPU — тоже");
        }
        // Экран 60 Гц, кадр то в одно обновление, то в два: доля p кадров
        // по 50 мс, остальные по 33 мс — 1000 / (33,3 + 16,7·p) кадров в
        // секунду. Медиана интервала этого не видела, а Р15 обещает кадры в
        // секунду (журналы Redmi Note 13, 5 октября 2026: 26 кадров; 28–29
        // кадров 12 с подряд — страж молчал). Каждый случай — вниз.
        const struct { u32 longOf100; const char* what; } paced[] = {
            { 30, "26 кадров (30% кадров в два обновления)" },
            { 11, "28,5 кадра (11%)" },
            { 7, "29 кадров (7%)" },
        };
        for (const auto& pc : paced) {
            AutoTune a{FLOOR};
            a.reset(0, 20);
            bool down = false;
            f32 tm = 0.f;
            for (u32 i = 0; tm < 30.f && !down; ++i) {
                // Долгие кадры — вразброс по сотне, а не пачкой: так их
                // доля одинакова в каждом окне.
                const f32 ms = ((i * 37u) % 100u) < pc.longOf100 ? 50.f : 1000.f / 30.f;
                down = a.addFrame(ms, floorMs, ms / 1000.f, false, true, true);
                tm += ms / 1000.f;
            }
            std::snprintf(m, sizeof(m), "%s — ступень вниз (средний кадр окна %.2f мс)",
                          pc.what, (double)a.lastWindowMs());
            check(down && a.depth() >= 1, m);
        }
        // Ровные 30 и рывок по 300 мс раз в 20 с — рывок мимо: нехватка
        // одного окна не подтверждается следующим.
        AutoTune hitch{FLOOR};
        hitch.reset(0, 20);
        for (u32 i = 0; i < 3600; ++i) {
            const f32 ms = (i % 600) == 77 ? 300.f : 1000.f / 30.f;
            hitch.addFrame(ms, floorMs, ms / 1000.f, false, false, true);
        }
        check(hitch.depth() == 0 && hitch.changes() == 0,
              "ровные 30 кадров с редким рывком — без смен: рывок графику не снижает");
        // Автонастройка без меток GPU судит интервал медианой и по-прежнему
        // с допуском: цель 60, редкий кадр в два обновления — не нехватка.
        AutoTune tuneIv;
        tuneIv.reset(0, 20);
        const f32 b60 = 1000.f / 60.f;
        for (u32 i = 0; i < 3600; ++i) {
            const f32 ms = (i % 40) == 3 ? 2.f * b60 : b60;
            tuneIv.addFrame(ms, b60, ms / 1000.f, false, false, true);
        }
        check(tuneIv.depth() == 0,
              "автонастройка по интервалу: цель 60 и редкий кадр в два обновления — без смен");
        // Кадры загрузки в замер не идут.
        AutoTune busy{FLOOR};
        busy.reset(0, 20);
        for (f32 tt = 0.f; tt < 60.f; tt += 0.1f) busy.addFrame(100.f, floorMs, 0.1f, true, true, true);
        check(busy.depth() == 0, "загрузка (busy) стража не трогает");
        // Догрузка мира без перерыва (журнал Adreno 610, 8 октября 2026:
        // дальность 32, около 15 кадров, страж молчал): дольше окна — цена
        // дальности, страж её судит. Перерывы короче LOAD_QUIET_SEC — та
        // же догрузка.
        {
            const f32 s15 = 1.f / 15.f;
            AutoTune load{FLOOR};
            load.reset(0, 20);
            bool down = false;
            f32 tl = 0.f;
            for (u32 i = 0; tl < 30.f && !down; ++i) {
                down = load.addFrame(s15 * 1000.f, floorMs, s15, false, true, true, i % 5 != 0);
                tl += s15;
            }
            std::snprintf(m, sizeof(m),
                          "15 кадров при непрерывной догрузке — страж вниз через %.1f с", (double)tl);
            check(down && load.depth() >= 1 &&
                      tl < AutoTune::WINDOW_SEC + AutoTune::WARMUP_SEC +
                               AutoTune::WINDOW_SEC * (f32)(AutoTune::FLOOR_CONFIRM_WINDOWS + 1), m);
            // Короткая догрузка (подошёл к краю загруженного) — пауза: по
            // секунде догрузки с рывками по 100 мс, между ними — ровные 30.
            AutoTune burst{FLOOR};
            burst.reset(0, 20);
            for (f32 tb = 0.f; tb < 120.f;) {
                for (f32 x = 0.f; x < 1.f; x += 0.1f, tb += 0.1f)
                    burst.addFrame(100.f, floorMs, 0.1f, false, true, true, true);
                for (f32 x = 0.f; x < 3.f; x += 1.f / 30.f, tb += 1.f / 30.f)
                    burst.addFrame(1000.f / 30.f, floorMs, 1.f / 30.f, false, true, true, false);
            }
            check(burst.depth() == 0 && burst.changes() == 0,
                  "короткая догрузка между ровными 30 кадрами — страж молчит");
            // Однократная долгая догрузка (заполнение дальности после
            // старта) и потом ровные 60: ступень, снятая по догрузке,
            // возвращается — графика не снижена на всю сессию.
            AutoTune once{FLOOR};
            once.reset(0, 20);
            bool fell = false;
            for (f32 to = 0.f; to < 20.f && !fell; to += s15)
                fell = once.addFrame(s15 * 1000.f, floorMs, s15, false, true, true, true);
            const u32 deep = once.depth();
            for (f32 to = 0.f; to < 60.f; to += 1.f / 60.f)
                once.addFrame(1000.f / 60.f, floorMs, 1.f / 60.f, false, true, true, false);
            std::snprintf(m, sizeof(m), "долгая догрузка один раз — страж вниз до %u, потом назад до %u",
                          deep, once.depth());
            check(fell && deep >= 1 && once.depth() == 0, m);
            // Граница перерыва (LOAD_QUIET_SEC): догрузка по 1,5 с при
            // 15 кадрах с перерывами чуть короче 0,5 с — одна догрузка, и
            // страж её судит окном; с перерывами чуть длиннее — каждая
            // догрузка своя и короче окна, но времени ниже 30 кадров — две
            // трети, и страж судит её долей (решение автора 22 октября
            // 2026, AutoTune::SHARE_DOWN).
            auto withGaps = [&](f32 gap) {
                AutoTune a{FLOOR};
                a.reset(0, 20);
                for (f32 tg = 0.f; tg < 60.f;) {
                    for (f32 x = 0.f; x < 1.5f; x += s15, tg += s15)
                        a.addFrame(s15 * 1000.f, floorMs, s15, false, true, true, true);
                    for (f32 x = 0.f; x + 1e-4f < gap; x += 1.f / 60.f, tg += 1.f / 60.f)
                        a.addFrame(1000.f / 60.f, floorMs, 1.f / 60.f, false, true, true, false);
                }
                return a.depth();
            };
            check(withGaps(AutoTune::LOAD_QUIET_SEC - 0.1f) >= 1,
                  "перерывы короче LOAD_QUIET_SEC — та же догрузка: страж судит");
            check(withGaps(AutoTune::LOAD_QUIET_SEC + 0.1f) >= 1,
                  "перерывы длиннее — догрузки короче окна, но две трети времени ниже 30: страж судит долей");
            // Долг проверяющего (10 октября 2026): догрузка по 1,9 с при 15
            // кадрах и 0,5 с тишины — около 80% времени ниже 30 — окном не
            // судилась никогда.
            {
                AutoTune a{FLOOR};
                a.reset(0, 20);
                f32 tg = 0.f;
                bool down = false;
                while (tg < 120.f && !down) {
                    for (f32 x = 0.f; x < 1.9f && !down; x += s15, tg += s15)
                        down = a.addFrame(s15 * 1000.f, floorMs, s15, false, true, true, true);
                    for (f32 x = 0.f; x < 0.5f && !down; x += 1.f / 60.f, tg += 1.f / 60.f)
                        down = a.addFrame(1000.f / 60.f, floorMs, 1.f / 60.f, false, true, true, false);
                }
                std::snprintf(m, sizeof(m), "догрузка 1,9 с при 15 кадрах и 0,5 с тишины — страж вниз через "
                              "%.0f с (ниже 30 — %.0f%% времени)", (double)tg, (double)(a.lastShare() * 100.f));
                check(down && a.depth() >= 1 && tg < AutoTune::WARMUP_SEC + AutoTune::SHARE_MIN_SEC + 3.f, m);
            }
            // Рывки: ровные 60 кадров и рывок по 0,6 с каждые 1,5 с — кадров
            // в секунду в среднем мало, а прежде рывки (дольше 0,25 с) не
            // мерились вовсе. Редкий рывок — по-прежнему мимо (выше).
            {
                AutoTune a{FLOOR};
                a.reset(0, 20);
                f32 th = 0.f;
                bool down = false;
                while (th < 120.f && !down) {
                    down = a.addFrame(600.f, floorMs, 0.6f, false, true, true, false);
                    th += 0.6f;
                    for (f32 x = 0.f; x < 0.9f && !down; x += 1.f / 60.f, th += 1.f / 60.f)
                        down = a.addFrame(1000.f / 60.f, floorMs, 1.f / 60.f, false, true, true, false);
                }
                check(down && a.depth() >= 1, "частые рывки по 0,6 с — страж вниз: рывки меряются");
            }
            // Окно, ушедшее в фон без отметки: один «кадр» в 30 с — в долю
            // идёт не дольше HITCH_CAP_SEC, и минута ровных 60 — без смен.
            {
                AutoTune a{FLOOR};
                a.reset(0, 20);
                for (f32 t0 = 0.f; t0 < 10.f; t0 += 1.f / 60.f)
                    a.addFrame(1000.f / 60.f, floorMs, 1.f / 60.f, false, true, true, false);
                a.addFrame(30000.f, floorMs, 30.f, false, true, true, false);
                for (f32 t0 = 0.f; t0 < 60.f; t0 += 1.f / 60.f)
                    a.addFrame(1000.f / 60.f, floorMs, 1.f / 60.f, false, true, true, false);
                check(a.depth() == 0, "долгая пауза одним кадром — в долю не дольше секунды: без смен");
            }
            // Автонастройка мерит игру, а не загрузку: догрузку не судит.
            AutoTune tuneLoad;
            tuneLoad.reset(0, 20);
            for (f32 ta = 0.f; ta < 60.f; ta += 0.1f)
                tuneLoad.addFrame(100.f, 1000.f / 60.f, 0.1f, false, true, false, true);
            check(tuneLoad.depth() == 0, "автонастройка догрузку не судит");
            const std::string rs = readSource("app/src/main/cpp/src/render/render_system.cpp");
            check(rs.find("floor_.addFrame(interval * 1000.f, FLOOR_BUDGET_MS, interval, false, true,\n"
                          "                                             true, uploading, gpuMs)") != std::string::npos &&
                      rs.find("ctx.gpuTimingAvailable() && ctx.lastGpuMs() > 0.f ? ctx.lastGpuMs() : 0.f") !=
                          std::string::npos,
                  "игра даёт стражу настоящий интервал кадра (с рывками), догрузку отдельно и время GPU");
            const std::string ms = readSource("app/src/main/cpp/src/main.cpp");
            check(ms.find("render->setFrameInterval(frameInterval_);") != std::string::npos &&
                      ms.find("frameInterval_ = std::max(dt, 0.f);") != std::string::npos,
                  "игра меряет интервал до обрезки dt и отдаёт его рендеру");
        }
        // Запас держится — назад к выбранному, но не туда, откуда
        // в этой сессии спускались.
        AutoTune back{FLOOR};
        back.reset(0, 20);
        // Медленная часть кончается ровно на смене: окно после неё
        // свежее и замешивать медленные кадры с быстрыми не будет.
        bool fell = false;
        for (f32 tt = 0.f; tt < 20.f && !fell; tt += 0.06f)
            fell = back.addFrame(60.f, floorMs, 0.06f, false, true, true);
        const u32 deep = back.depth();
        for (f32 tt = 0.f; tt < 120.f; tt += 1.f / 60.f)
            back.addFrame(1000.f / 60.f, floorMs, 1.f / 60.f, false, true, true);
        std::snprintf(m, sizeof(m), "запас — назад с %u до %u, но не до выбранного", deep, back.depth());
        check(deep >= 2 && back.depth() < deep && back.depth() >= 1, m);
    }

    // ---- Лестница автонастройки ----
    {
        using namespace config;
        GraphicsSettings hi;
        applyQualityLevel(hi, QualityLevel::High);
        hi.antiAliasing = AntiAliasing::Msaa4; hi.shadows = ShadowQuality::High; hi.viewDistance = 16;
        const std::vector<TuneStep> ladder = tuneLadder(hi);
        GraphicsSettings low;
        applyQualityLevel(low, QualityLevel::Low);
        check(ladder.size() > tuneLadder(low).size(), "у High лестница длиннее, чем у Low");
        check(!ladder.empty() && ladder[0].knob == TuneKnob::AntiAliasing,
              "первая ступень — сглаживание: его глаз замечает меньше всего");
        // Каждая ступень что-то снижает, и ни одна ничего не поднимает.
        bool down = true, someLower = true;
        GraphicsSettings prev = hi;
        for (u32 d = 1; d <= ladder.size(); ++d) {
            const GraphicsSettings g = tuned(hi, d);
            if (sameQuality(g, prev)) someLower = false;
            if (g.renderScale > prev.renderScale || g.viewDistance > prev.viewDistance ||
                (u8)g.shadows > (u8)prev.shadows || (u8)g.antiAliasing > (u8)prev.antiAliasing ||
                (u8)g.vegetation > (u8)prev.vegetation || (u8)g.sky > (u8)prev.sky)
                down = false;
            prev = g;
        }
        check(someLower, "каждая ступень что-то снижает");
        check(down, "ни одна ступень ничего не поднимает");
        const GraphicsSettings bottom = tuned(hi, (u32)ladder.size());
        check(bottom.renderScale == TUNE_MIN_RENDER_SCALE &&
              bottom.viewDistance == TUNE_MIN_VIEW_DISTANCE &&
              bottom.entityDistance == TUNE_MIN_ENTITY_DISTANCE &&
              bottom.shadows == ShadowQuality::Off && bottom.antiAliasing == AntiAliasing::Off,
              "низ лестницы — самое лёгкое, что разрешено: существа Normal, 60%, дальность 6 (Р15)");
        // Выбранное ниже пределов — выбор игрока: лестница его не поднимает.
        GraphicsSettings lowest = hi;
        lowest.renderScale = RENDER_SCALE_MIN; lowest.viewDistance = VIEW_DISTANCE_MIN;
        lowest.entityDistance = EntityDistance::Short;
        const GraphicsSettings lowestBottom = tuned(lowest, 1000);
        check(lowestBottom.renderScale == RENDER_SCALE_MIN &&
              lowestBottom.viewDistance == VIEW_DISTANCE_MIN &&
              lowestBottom.entityDistance == EntityDistance::Short,
              "выбранное ниже пределов лестница не поднимает");
        check(bottom.fov == hi.fov && bottom.vsync == hi.vsync &&
              bottom.brightness == hi.brightness && bottom.preset == hi.preset,
              "личные параметры и пресет лестница не трогает");
        check(sameQuality(tuned(hi, 0), hi) && sameQuality(tuned(hi, ladder, 4), tuned(hi, 4)),
              "глубина 0 — выбранное как есть; готовая лестница даёт то же");
        check(tuned(hi, 1000).renderScale == bottom.renderScale, "глубже лестницы — её низ");
        // Дальность прорисовки и существ — в конце при любой заметности
        // (ответ автора 24 октября 2026): это то, что игрок видит в игре,
        // а не вид картинки. Кроме добавки «Максимума» — дальности сверх
        // 12: она снимается среди первых, «Максимум» сперва возвращается к
        // High (ответ автора 24 октября 2026, ROADMAP 3.5.1).
        GraphicsSettings mx;
        mx.preset = GraphicsPreset::Maximum;
        mx.viewDistanceLimit = 24;   // мини-замер устройства: дальше 12
        applyPreset(mx);
        bool sightLast = true;
        for (const GraphicsSettings& g : { hi, low, mx }) {
            bool sight = false;
            for (const TuneStep& st : tuneLadder(g)) {
                if (st.maximumOnly) continue;
                if (tuneKnobIsSight(st.knob)) sight = true;
                else if (sight) sightLast = false;
            }
        }
        check(sightLast && tuneKnobIsSight(TuneKnob::ViewDistance) &&
                  tuneKnobIsSight(TuneKnob::EntityDistance) && !tuneKnobIsSight(TuneKnob::Shadows),
              "дальность и существа — в конце лестницы у Low, High и «Максимума»");
        const std::vector<TuneStep> mxLadder = tuneLadder(mx);
        usize mxSafe = mxLadder.size();
        for (usize i = 0; i < mxLadder.size(); ++i)
            if (mxLadder[i].maximumOnly && mxLadder[i].knob == TuneKnob::ViewDistance) mxSafe = i;
        bool mxFirst = mxSafe < mxLadder.size() && mx.viewDistance > VIEW_DISTANCE_SAFE;
        for (usize i = 0; i < mxSafe && mxFirst; ++i) {
            const TuneKnob k = mxLadder[i].knob;
            mxFirst = k == TuneKnob::FloraFar || k == TuneKnob::ShadowFlora ||
                      k == TuneKnob::ObjectDetail || k == TuneKnob::AntiAliasing ||
                      k == TuneKnob::Shadows;
        }
        check(mxFirst && tuned(mx, (u32)mxSafe + 1).viewDistance == VIEW_DISTANCE_SAFE &&
                  tuned(mx, (u32)mxSafe + 1).renderScale == mx.renderScale,
              "«Максимум» сперва снимает свои добавки, дальность сверх 12 — тоже, до разрешения");
    }

    // ---- DynamicResolution ----
    {
        render::DynamicResolution dr;
        dr.configure(70, 100, render::DynamicResolution::targetFrac(config::DynamicResolution::Balanced));
        check(dr.scale() == 100, "начинает с верхнего предела");
        const f32 dt = 1.f / 60.f;
        u32 changesInFirstSecond = 0;
        i32 prev = dr.scale();
        for (f32 t = 0.f; t < 1.f; t += dt) {
            dr.update(30.f, budget, dt);
            if (dr.scale() != prev) { ++changesInFirstSecond; prev = dr.scale(); }
        }
        char m[140];
        std::snprintf(m, sizeof(m), "за секунду перегруза масштаб сменился %u раз", changesInFirstSecond);
        check(changesInFirstSecond >= 1 && changesInFirstSecond <= 2, m);
        for (f32 t = 0.f; t < 10.f; t += dt) dr.update(30.f, budget, dt);
        check(dr.scale() == 70, "под долгим перегрузом — ровно нижний предел, не ниже");
        for (f32 t = 0.f; t < 10.f; t += dt) dr.update(5.f, budget, dt);
        check(dr.scale() == 100, "с запасом — обратно до верхнего");
        // Цена кадра пропорциональна пикселям: при 12 мс на полном
        // масштабе и цели ~15.5 мс держится полный, не дёргаясь.
        const u32 before = dr.adjustments();
        for (f32 t = 0.f; t < 10.f; t += dt) dr.update(14.f, budget, dt);
        check(dr.adjustments() == before, "в зазоре — ни одной смены масштаба");

        render::DynamicResolution perf;
        perf.configure(50, 85, render::DynamicResolution::targetFrac(config::DynamicResolution::Performance));
        for (f32 t = 0.f; t < 20.f; t += dt) perf.update(40.f, budget, dt);
        check(perf.scale() == 50, "Performance опускается до 50%");
        check(perf.maxPct() == 85, "и поднимается не выше выбранного разрешения");
    }
}

// ------------------------------------------------------------
// Каскады теней
// ------------------------------------------------------------
void testShadowCascades() {
    group("тени: каскады накрывают взгляд и не дрожат");
    render::ShadowView v;
    v.eye = { 100.3f, 80.f, -40.7f };
    v.forward = glm::normalize(glm::vec3(0.3f, -0.2f, 0.9f));
    v.right = glm::normalize(glm::cross(v.forward, glm::vec3(0, 1, 0)));
    v.up = glm::cross(v.right, v.forward);
    v.tanHalfV = std::tan(glm::radians(35.f));
    v.aspect = 2400.f / 1080.f;
    v.nearZ = 0.1f;
    const glm::vec3 sun = glm::normalize(glm::vec3(0.4f, 0.8f, 0.3f));

    f32 splits[3];
    render::shadowSplits(3, 0.1f, 96.f, splits);
    check(splits[0] > 0.1f && splits[0] < splits[1] && splits[1] < splits[2] && splits[2] == 96.f,
          "границы каскадов растут и кончаются на дальности теней");

    const render::ShadowSetup a = render::computeShadowCascades(v, sun, 3, 96.f, 1024);
    check(a.count == 3, "три каскада");
    check(render::computeShadowCascades(v, sun, 0, 96.f, 1024).count == 0, "ноль — ни одного");

    // Шар накрывает свой отрезок пирамиды целиком.
    bool covers = true;
    for (u32 i = 0; i < a.count; ++i) {
        const auto& c = a.cascades[i];
        for (f32 d : { c.splitNear, c.splitFar })
            for (f32 sx : { -1.f, 1.f })
                for (f32 sy : { -1.f, 1.f }) {
                    const glm::vec3 p = v.eye + v.forward * d +
                                        v.right * (sx * d * v.tanHalfV * v.aspect) +
                                        v.up * (sy * d * v.tanHalfV);
                    // Центр привязан к сетке, поэтому допуск — тексель.
                    if (glm::length(p - c.center) > c.radius + c.texel * 2.f) covers = false;
                    const glm::vec4 cl = c.viewProj * glm::vec4(p, 1.f);
                    if (std::fabs(cl.x) > 1.01f || std::fabs(cl.y) > 1.01f ||
                        cl.z < 0.f || cl.z > 1.f) covers = false;
                }
    }
    check(covers, "каждый угол отрезка внутри своего каскада и его карты");

    // Поворот головы не меняет размер каскада.
    render::ShadowView turned = v;
    turned.forward = glm::normalize(glm::vec3(-0.8f, 0.1f, 0.2f));
    turned.right = glm::normalize(glm::cross(turned.forward, glm::vec3(0, 1, 0)));
    turned.up = glm::cross(turned.right, turned.forward);
    const render::ShadowSetup b = render::computeShadowCascades(turned, sun, 3, 96.f, 1024);
    check(a.cascades[0].radius == b.cascades[0].radius && a.cascades[2].radius == b.cascades[2].radius,
          "поворот камеры не меняет размер каскада — тексель не плывёт");

    // Сдвиг камеры двигает карту целыми текселями.
    bool snapped = true;
    const glm::mat4 rot = render::shadowLightRotation(sun);
    for (f32 dx : { 0.013f, 0.27f, 1.9f }) {
        render::ShadowView m = v;
        m.eye.x += dx;
        const render::ShadowSetup s = render::computeShadowCascades(m, sun, 3, 96.f, 1024);
        for (u32 i = 0; i < s.count; ++i) {
            const glm::vec3 cl = glm::vec3(rot * glm::vec4(s.cascades[i].center, 1.f));
            const f32 tx = cl.x / s.cascades[i].texel, ty = cl.y / s.cascades[i].texel;
            if (std::fabs(tx - std::round(tx)) > 1e-2f || std::fabs(ty - std::round(ty)) > 1e-2f)
                snapped = false;
        }
    }
    check(snapped, "центр каскада — на сетке текселей, край тени не ползёт");

    // Всё, что выше шара вплоть до верха мира, лежит перед камерой света.
    {
        const auto& c = a.cascades[1];
        const glm::vec4 above = c.viewProj * glm::vec4(c.center + sun * (render::SHADOW_CASTER_REACH * 0.9f), 1.f);
        check(above.z >= 0.f && above.z < 1.f, "высокий предмет над каскадом попадает в карту");
    }
    check(a.cascades[0].texel < a.cascades[2].texel, "ближний каскад подробнее дальнего");

    // Тени дальше (reach): ближние каскады те же, растягивается последний.
    {
        const render::ShadowSetup far = render::computeShadowCascades(v, sun, 3, 96.f, 1024, 192.f);
        check(far.count == 3 && far.cascades[2].splitFar == 192.f &&
                  far.cascades[2].splitNear == a.cascades[2].splitNear,
              "дальше — последний каскад до 192, начало его то же");
        check(far.cascades[0].splitFar == a.cascades[0].splitFar &&
                  far.cascades[0].radius == a.cascades[0].radius &&
                  far.cascades[1].splitFar == a.cascades[1].splitFar &&
                  far.cascades[1].radius == a.cascades[1].radius,
              "ближние каскады не меняются — тень у ног та же");
        check(render::computeShadowCascades(v, sun, 3, 96.f, 1024, 50.f).cascades[2].splitFar == 96.f,
              "reach ближе дальности — без изменений");
        const render::ShadowSetup one = render::computeShadowCascades(v, sun, 1, 40.f, 512, 80.f);
        check(one.count == 1 && one.cascades[0].splitFar == 80.f, "один каскад — растягивается он");
    }
}

// ------------------------------------------------------------
// Журнал в буфер обмена: срезка длинного файла
//
// Сама отправка — это JNI, её на хосте не выполнить. А вот подготовка
// текста — обычный код, и ошибка в ней даёт не отказ, а мусор в
// буфере: заметишь только тогда, когда журнал понадобится, то есть в
// самый неподходящий момент.
//
// Ограничение не выдумано: транзакция Binder — около мегабайта на весь
// процесс, и журнал длинной сессии перерастает его легко.
// ------------------------------------------------------------

// ------------------------------------------------------------
// Замеры окна отладки (core/debug_metrics.h).
//
// Окно показывает сводку за секунду, и цена ошибки в ней — неверный
// вывод со снимка экрана: «0 мс» вместо «не измерялось», среднее,
// в которое попала прошлая секунда, или пик, потерянный при слиянии.
// ------------------------------------------------------------
void testDebugMetricsAggregation() {
    group("окно отладки: сводка замеров за секунду");
    using namespace dbg;

    Collector c;
    c.reset(0.0);
    const u32 A = 3, B = 4, NEVER = 5;

    // Окно 0..1 с: три значения A и одно B.
    c.addAt(A, 10.f, 0.10);
    c.addAt(A, 30.f, 0.50);
    c.addAt(A, 20.f, 0.90);
    c.addAt(B, 2.5f, 0.70);
    check(!c.due(0.99), "до конца секунды снимок не нужен");
    check(!c.tick(0.99) && c.snapshot().seq == 0, "и не снимается");
    check(c.tick(1.0) && c.snapshot().seq == 1, "через секунду — первый снимок");

    const Stat& a = c.snapshot()[A];
    check(a.count == 3, "три значения за окно");
    check(std::fabs(a.avg - 20.f) < 1e-4f, "среднее — 20");
    check(a.min == 10.f && a.max == 30.f, "наименьшее 10, наибольшее 30");
    check(std::fabs(a.rate - 3.f) < 1e-4f, "три значения в секунду");
    check(a.last == 20.f && std::fabs(a.lastAt - 0.90) < 1e-9, "последнее — по времени");
    check(std::fabs(c.snapshot().window - 1.0) < 1e-9, "длина окна — секунда");

    // Несуществующий замер — не ноль, а «нет данных».
    const Stat& n = c.snapshot()[NEVER];
    check(!n.seen() && !n.fresh(), "не приходивший замер — не измерялся (N/A)");
    check(n.age(1.0) < 0.f, "и возраста у него нет");
    check(!c.snapshot()[CAPACITY + 7].seen(), "номер вне ёмкости — тоже N/A, без падения");
    c.addAt(CAPACITY + 7, 1.f, 1.1);   // отброшен молча

    // Окно 1..2 с: только A, B молчит.
    c.addAt(A, 100.f, 1.5);
    check(c.tick(2.0), "второй снимок");
    const Stat& a2 = c.snapshot()[A];
    check(a2.count == 1 && a2.avg == 100.f && a2.min == 100.f && a2.max == 100.f,
          "новое окно не помнит прошлого: среднее только из своих значений");
    check(a2.total == 4, "но счёт за всё время идёт");
    const Stat& b2 = c.snapshot()[B];
    check(!b2.fresh(), "событие без значений в окне — окно пустое");
    check(b2.seen() && b2.last == 2.5f, "а последнее значение не заменено нулём");
    check(std::fabs(b2.age(2.0) - 1.3f) < 1e-4f, "и известно, как давно оно было");
    check(b2.rate == 0.f && b2.count == 0, "событий в секунду — ноль");

    // Окно совсем без значений.
    check(c.tick(3.0), "третий снимок — пустое окно");
    check(!c.snapshot()[A].fresh() && c.snapshot()[A].seen(),
          "пустое окно: ни среднего, ни потери последнего");

    // Не число в сводку не попадает.
    c.addAt(A, std::numeric_limits<f32>::quiet_NaN(), 3.1);
    c.addAt(A, std::numeric_limits<f32>::infinity(), 3.2);
    c.addAt(A, 7.f, 3.3);
    c.tick(4.0);
    check(c.snapshot()[A].count == 1 && c.snapshot()[A].avg == 7.f,
          "NaN и бесконечность отброшены, среднее не испорчено");

    // Сумма за окно: «выгружено чанков в секунду».
    c.addAt(B, 12.f, 4.2);
    c.addAt(B, 8.f, 4.4);
    c.snapshotNow(4.5);
    check(std::fabs(c.snapshot()[B].sumRate(c.snapshot().window) - 40.f) < 1e-3f,
          "сумма за полсекунды окна — 40 в секунду");

    // Слияние окон: сводка журнала за три секунды из трёх секундных.
    {
        Accum w1, w2, w3, all;
        const f32 v1[] = { 5.f, 9.f }, v2[] = { 1.f }, v3[] = { 20.f, 4.f, 6.f };
        f64 t = 0.0;
        for (f32 v : v1) { w1.add(v, t); all.add(v, t); t += 0.1; }
        for (f32 v : v2) { w2.add(v, t); all.add(v, t); t += 0.1; }
        for (f32 v : v3) { w3.add(v, t); all.add(v, t); t += 0.1; }
        Accum m;
        m.merge(w1); m.merge(w2); m.merge(Accum{}); m.merge(w3);
        const Stat sm = m.stat(3.0), sa = all.stat(3.0);
        check(sm.count == sa.count && sm.avg == sa.avg && sm.min == sa.min && sm.max == sa.max,
              "слитые окна дают ту же сводку, что одно общее (пустое окно не мешает)");
        check(sm.max == 20.f && sm.min == 1.f, "пик и провал при слиянии не теряются");
        check(sm.last == 6.f, "последнее — из самого позднего окна");
    }

    // Пишут несколько потоков разом.
    {
        Collector mt;
        mt.reset(0.0);
        constexpr int THREADS = 4, PER = 20000;
        std::vector<std::thread> th;
        for (int t = 0; t < THREADS; ++t)
            th.emplace_back([&mt, t] {
                for (int i = 0; i < PER; ++i) mt.addAt(1, (f32)(t + 1), 0.5);
            });
        for (auto& x : th) x.join();
        mt.tick(1.0);
        const Stat& s = mt.snapshot()[1];
        check(s.count == (u32)(THREADS * PER), "ни одно значение из четырёх потоков не потеряно");
        check(std::fabs(s.sum - (f64)PER * (1 + 2 + 3 + 4)) < 1e-6, "и сумма точна");
        check(s.min == 1.f && s.max == 4.f, "наименьшее и наибольшее — из разных потоков");
    }

    // Область времени пишет миллисекунды.
    {
        Collector sc;
        sc.reset(now());
        { Scope s(2, sc); std::this_thread::sleep_for(std::chrono::milliseconds(3)); }
        sc.snapshotNow(now() + 0.001);
        const Stat& s = sc.snapshot()[2];
        check(s.count == 1 && s.avg >= 2.5f && s.avg < 500.f, "Scope мерит в миллисекундах");
    }

    c.reset(10.0);
    check(c.snapshot().seq == 0 && !c.snapshot()[A].seen(), "reset забывает всё");
}


// ------------------------------------------------------------
// Математика генератора мира (core/det_math.h).
//
// Мир по одному зерну одинаков на телефоне, Windows и Linux (DECISIONS
// Р2), поэтому генератор не зовёт libm. Своя математика обязана быть
// не хуже: расхождение с точным значением больше единицы последнего
// знака float заметно сдвинет русла и горы. Здесь — точность против
// libm в double (её ошибка на порядки меньше, чем у float) и особые
// значения; одинаковость между платформами — tools/worldhash.
// ------------------------------------------------------------
namespace {
i32 ulpDiff(f32 a, f32 b) {
    if (a == b) return 0;
    if (std::isnan(a) && std::isnan(b)) return 0;
    i32 ia, ib;
    std::memcpy(&ia, &a, 4);
    std::memcpy(&ib, &b, 4);
    if ((ia < 0) != (ib < 0)) return 1 << 30;
    return std::abs(ia - ib);
}
} // namespace

// ------------------------------------------------------------
// Луч против коробки — одна функция движка: ею цель взгляда ищет
// существо, а прицел — куст (раньше — две копии).
// ------------------------------------------------------------
void testRayBox() {
    group("луч против коробки: вход, мимо, изнутри, предел");
    const glm::vec3 lo{ 2.f, 0.f, -0.5f }, hi{ 3.f, 2.f, 0.5f };
    const f32 t = physics::rayBox({ 0.f, 1.f, 0.f }, { 1.f, 0.f, 0.f }, lo, hi, 10.f);
    check(std::fabs(t - 2.f) < 1e-5f, "луч вдоль оси входит в ближнюю грань");
    check(physics::rayBox({ 0.f, 3.f, 0.f }, { 1.f, 0.f, 0.f }, lo, hi, 10.f) < 0.f,
          "над коробкой, параллельно — мимо");
    check(physics::rayBox({ 0.f, 1.f, 0.f }, { -1.f, 0.f, 0.f }, lo, hi, 10.f) < 0.f,
          "коробка за спиной — мимо");
    check(physics::rayBox({ 0.f, 1.f, 0.f }, { 1.f, 0.f, 0.f }, lo, hi, 1.5f) < 0.f,
          "дальше предела — мимо");
    check(physics::rayBox({ 2.5f, 1.f, 0.f }, { 0.f, 0.f, 1.f }, lo, hi, 10.f) == 0.f,
          "начало внутри — ноль");
    const glm::vec3 d = glm::normalize(glm::vec3(1.f, 0.5f, 0.f));
    const f32 slant = physics::rayBox({ 0.f, 0.f, 0.f }, d, lo, hi, 10.f);
    check(std::fabs(slant - glm::length(glm::vec3(2.f, 1.f, 0.f))) < 1e-4f,
          "наискось — по длине луча, а не по оси");
}

void testDetMath() {
    group("один мир: своя математика генератора");

    // Сетки по тем диапазонам, где их зовёт генератор: углы русел и
    // хребтов, фазы, сжатие высот, степени влажности.
    i32 worst[6] = {};
    for (i32 i = 0; i <= 40000; ++i) {
        const f32 a = -1000.f + (f32)i * 0.05f;           // угол
        const f32 e = -90.f + (f32)i * 0.0045f;            // показатель
        const f32 p = (f32)i * 0.001f + 1e-6f;             // положительное
        const f32 y = std::sin((f32)i) * 37.f;             // для atan2
        worst[0] = std::max(worst[0], ulpDiff(dmath::sin(a), (f32)std::sin((f64)a)));
        worst[1] = std::max(worst[1], ulpDiff(dmath::cos(a), (f32)std::cos((f64)a)));
        worst[2] = std::max(worst[2], ulpDiff(dmath::exp(e), (f32)std::exp((f64)e)));
        worst[3] = std::max(worst[3], ulpDiff(dmath::log(p), (f32)std::log((f64)p)));
        worst[4] = std::max(worst[4], ulpDiff(dmath::pow(p, 1.25f), (f32)std::pow((f64)p, (f64)1.25f)));
        worst[5] = std::max(worst[5], ulpDiff(dmath::atan2(y, a), (f32)std::atan2((f64)y, (f64)a)));
    }
    const char* names[6] = { "sin", "cos", "exp", "log", "pow", "atan2" };
    char m[160];
    for (i32 k = 0; k < 6; ++k) {
        std::snprintf(m, sizeof(m), "%s — не дальше 1 ulp float от точного (худшее %d)",
                      names[k], worst[k]);
        check(worst[k] <= 1, m);
    }

    // Особые значения — как у libm.
    check(dmath::sin(0.f) == 0.f && dmath::cos(0.f) == 1.f, "sin 0 = 0, cos 0 = 1");
    check(dmath::exp(0.f) == 1.f && dmath::log(1.f) == 0.f, "e^0 = 1, ln 1 = 0");
    check(dmath::pow(2.f, 10.f) == 1024.f && dmath::pow(5.f, 0.f) == 1.f &&
          dmath::pow(0.f, 1.4f) == 0.f, "степени: 2^10, x^0, 0^y");
    check(std::isnan(dmath::log(-1.f)) && std::isinf(dmath::log(0.f)) && dmath::log(0.f) < 0.f,
          "логарифм отрицательного — не число, нуля — минус бесконечность");
    check(dmath::exp(-200.f) == 0.f && std::isinf(dmath::exp(200.f)),
          "экспонента за пределами float — ноль и бесконечность");
    check(std::isnan(dmath::sin(std::numeric_limits<f32>::infinity())) &&
          std::isnan(dmath::cos(std::numeric_limits<f32>::quiet_NaN())),
          "синус бесконечности и косинус не числа — не число");
    check(dmath::atan2(0.f, 1.f) == 0.f &&
          dmath::atan2(1.f, 0.f) == (f32)1.5707963267948966 &&
          dmath::atan2(0.f, -1.f) == (f32)3.141592653589793 &&
          dmath::atan2(-1.f, -1.f) == (f32)-2.356194490192345,
          "atan2 по осям и в третьей четверти");
    check(dmath::atan2(0.f, 0.f) == 0.f, "atan2(0, 0) — ноль, как у libm");
    check(dmath::atan2(0.f, -0.f) == (f32)3.141592653589793 &&
          std::signbit(dmath::atan2(-0.f, 1.f)) &&
          dmath::atan2(-0.f, -1.f) == (f32)-3.141592653589793 &&
          std::signbit(dmath::sin(-0.f)),
          "знак нуля — как у libm: atan2(+0, −0) = π, atan2(−0, 1) = −0, sin(−0) = −0");
    check(dmath::pow(-2.f, 3.f) == -8.f && dmath::pow(-2.f, 2.f) == 4.f &&
          std::isnan(dmath::pow(-2.f, 0.5f)) && dmath::pow(1.f, std::numeric_limits<f32>::quiet_NaN()) == 1.f,
          "отрицательное основание — в целой степени; 1^NaN = 1");
    {
        // Огромные углы: без неопределённого поведения при переводе номера
        // четверти в целое и в пределах [−1, 1] — одинаково везде.
        bool inRange = true;
        for (f32 x : { 1e10f, -1e20f, 3e38f, -3e38f })
            inRange = inRange && std::fabs(dmath::sin(x)) <= 1.f && std::fabs(dmath::cos(x)) <= 1.f;
        check(inRange, "sin и cos огромных углов — в пределах [−1, 1]");
    }
    check(std::fabs(dmath::expD(709.78) / std::exp(709.78) - 1.0) < 1e-14 &&
          dmath::expD(-744.0) > 0.0 && dmath::expD(-746.0) == 0.0,
          "экспонента в double — до края диапазона, с подстрочными");

    // Тождества — на больших аргументах, где редукция угла теряет
    // точность первой.
    bool ident = true;
    for (f32 x : { 1e3f, 12345.678f, 99999.5f, -54321.25f }) {
        const f64 s = dmath::sinD((f64)x), c = dmath::cosD((f64)x);
        if (std::fabs(s * s + c * c - 1.0) > 1e-12) ident = false;
        if (std::fabs(s - std::sin((f64)x)) > 1e-9) ident = false;
    }
    check(ident, "sin² + cos² = 1 и совпадение с libm при углах до 10^5");
}

void testDebugThresholds() {
    group("окно отладки: пороги тревоги");
    using namespace dbg;

    const Threshold frame{ 33.4f, 50.f, false };   // мс кадра: плохо, когда много
    check(classify(16.7f, frame) == Level::Normal,  "16.7 мс — норма");
    check(classify(33.39f, frame) == Level::Normal, "чуть ниже порога — ещё норма");
    check(classify(33.4f, frame) == Level::Warning, "ровно на пороге — предупреждение");
    check(classify(49.9f, frame) == Level::Warning, "до тревоги — предупреждение");
    check(classify(50.f, frame) == Level::Critical, "с 50 мс — тревога");

    const Threshold ram{ 2.f, 1.f, true };          // запас памяти: плохо, когда мало
    check(classify(3.f, ram) == Level::Normal,  "много свободного — норма");
    check(classify(2.f, ram) == Level::Warning, "на пороге снизу — предупреждение");
    check(classify(0.5f, ram) == Level::Critical, "ниже тревоги — тревога");

    check(classify(1e9f, Threshold{}) == Level::Normal, "без порога не красится ничто");
    check(classify(std::numeric_limits<f32>::quiet_NaN(), frame) == Level::Normal,
          "неизвестное значение не красится");
    check(worse(Level::Warning, Level::Critical) == Level::Critical &&
          worse(Level::Normal, Level::Warning) == Level::Warning, "худший из двух уровней");
}

// ------------------------------------------------------------
// Кольцо журнала (core/log_ring.h): вкладка «Журнал» окна отладки.
// ------------------------------------------------------------
// ------------------------------------------------------------
// Отчёт о падении называет сборку.
//
// Адреса стека читаются только символами той же сборки, а журнал по
// умолчанию выключен: строка «сборка» из начала запуска до файла не
// доходит. Без коммита в самом отчёте отчёт игрока не к чему приложить
// (docs/audits/WINDOWS_PRODUCT_AUDIT.md, Н3). Падение — настоящее, в
// дочернем процессе: сигнал проходит через обработчик движка.
// ------------------------------------------------------------
void testCrashReportNamesBuild() {
    group("отчёт о падении: программа, сборка, этап и стек — при выключенном журнале");
    ::mkdir("build", 0777);
    ::mkdir("build/hostcheck", 0777);
    const std::string dir = "build/hostcheck/crashprobe";
    ::mkdir(dir.c_str(), 0777);
    const std::string log = dir + "/crashprobe.log";
    std::remove(log.c_str());

    const pid_t pid = ::fork();
    if (pid == 0) {
        // Ребёнок: поток ошибок — в никуда, падение — SIGILL (его не
        // перехватывают санитайзеры, и дальше идёт обработчик по
        // умолчанию).
        std::freopen("/dev/null", "w", stderr);
        crash::init("CrashProbe", dir.c_str(), "abc1234-проба", "2026.10.12.7");
        crash::setEnabled(false);
        crash::step("проверочный этап падения");
        ::raise(SIGILL);
        ::_exit(0);
    }
    int status = 0;
    const bool waited = pid > 0 && ::waitpid(pid, &status, 0) == pid;
    check(waited && WIFSIGNALED(status) && WTERMSIG(status) == SIGILL,
          "ребёнок упал сигналом, а не вышел сам");
    std::FILE* f = std::fopen(log.c_str(), "rb");
    std::string text;
    if (f) {
        char buf[4096];
        usize n = 0;
        while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
        std::fclose(f);
    }
    const usize at = text.find("ПАДЕНИЕ");
    check(at != std::string::npos, "отчёт записан при выключенном журнале");
    const std::string rep = at != std::string::npos ? text.substr(at) : "";
    check(rep.find("программа: CrashProbe, версия: 2026.10.12.7, сборка: abc1234-проба") !=
              std::string::npos,
          "отчёт называет программу, версию и коммит сборки");
    check(rep.find("последний этап запуска: проверочный этап падения") != std::string::npos,
          "и этап, на котором оборвалось");
    check(rep.find("стек вызовов:") != std::string::npos && rep.find("#00") != std::string::npos,
          "и стек");
    std::remove(log.c_str());

    // Журнал, включённый посреди игры (поручение автора 12 октября
    // 2026): заголовок запуска с версией при выключенном журнале до
    // файла не дошёл, и версию называет сама отметка «журнал включён».
    const pid_t on = ::fork();
    if (on == 0) {
        std::freopen("/dev/null", "w", stderr);
        crash::init("CrashProbe", dir.c_str(), "abc1234-проба", "2026.10.12.7");
        crash::setEnabled(false);
        crash::write('I', "до включения");
        crash::setEnabled(true);
        crash::write('I', "после включения");
        ::_exit(0);
    }
    int onStatus = 0;
    check(on > 0 && ::waitpid(on, &onStatus, 0) == on && WIFEXITED(onStatus),
          "ребёнок с журналом, включённым посреди игры, вышел сам");
    std::string body;
    if (std::FILE* g = std::fopen(log.c_str(), "rb")) {
        char buf[4096];
        usize n = 0;
        while ((n = std::fread(buf, 1, sizeof(buf), g)) > 0) body.append(buf, n);
        std::fclose(g);
    }
    check(body.find("до включения") == std::string::npos && body.find("после включения") != std::string::npos,
          "журнал пишет только после включения");
    check(body.find("--- журнал включён: CrashProbe 2026.10.12.7, сборка abc1234-проба ---") !=
              std::string::npos,
          "отметка «журнал включён» называет версию и сборку");
    std::remove(log.c_str());
}

void testLogRing() {
    group("окно отладки: последние строки журнала");
    using namespace crash;

    LogRing r(3);
    check(r.size() == 0 && r.nextSeq() == 0, "пустое кольцо");
    const char* lines[] = { "раз", "два", "три", "четыре", "пять" };
    const char  levels[] = { 'I', 'W', 'E', 'D', 'F' };
    for (int i = 0; i < 5; ++i)
        r.push(levels[i], 1.0 + i, (u8)(i % 2), lines[i], std::strlen(lines[i]));
    check(r.size() == 3 && r.firstSeq() == 2 && r.nextSeq() == 5,
          "в кольце на три строки — три последние из пяти");

    std::vector<LogEntry> out;
    u64 next = r.copySince(0, out);
    check(out.size() == 3 && out[0].text == "три" && out[2].text == "пять",
          "старше хранимого — с самой старой, по порядку записи");
    check(out[0].seq == 2 && out[1].seq == 3 && out[2].seq == 4 && next == 5,
          "номера строк идут подряд");
    check(out[1].level == 'D' && out[1].thread == 1 && out[1].time == 4.0,
          "уровень, поток и время сохранены");

    out.clear();
    r.push('I', 6.0, 0, "шесть", std::strlen("шесть"));
    next = r.copySince(next, out);
    check(out.size() == 1 && out[0].text == "шесть" && next == 6,
          "следующий запрос — только новое");
    out.clear();
    check(r.copySince(next, out) == next && out.empty(), "нового нет — ничего");

    out.clear();
    r.copySince(0, out, 2);
    check(out.size() == 2 && out[0].seq == 3, "предел строк за раз соблюдается");

    r.clear();
    out.clear();
    check(r.size() == 0 && r.nextSeq() == 6, "очистка забывает строки, но не номера");
    check(r.copySince(0, out) == 6 && out.empty(), "и старое не возвращается");
    r.push('I', 7.0, 0, "после", 10);
    out.clear(); r.copySince(0, out);
    check(out.size() == 1 && out[0].seq == 6, "после очистки кольцо пишется дальше");

    // Фильтры уровней.
    check(passes('D', LevelFilter::All) && passes('F', LevelFilter::All), "«все» — все");
    check(passes('D', LevelFilter::Debug) && !passes('I', LevelFilter::Debug), "«отладка» — только D");
    check(passes('I', LevelFilter::Info) && passes('S', LevelFilter::Info) &&
          !passes('W', LevelFilter::Info), "«сведения» — I и этапы запуска");
    check(passes('W', LevelFilter::Warn) && !passes('E', LevelFilter::Warn), "«предупреждения» — W");
    check(passes('E', LevelFilter::Error) && passes('F', LevelFilter::Error) &&
          !passes('W', LevelFilter::Error), "«ошибки» — E вместе с падением");
    check(std::strcmp(levelName('F'), "FATAL") == 0 && std::strcmp(levelName('W'), "WARN") == 0,
          "подписи уровней");

    // Строка для экрана и буфера обмена.
    {
        LogEntry e;
        e.time = 12.3456; e.level = 'W'; e.thread = 2; e.text = "чанк не готов";
        std::string s;
        formatEntry(e, s);
        check(s == "[   12.346] WARN  T2 чанк не готов", "строка: время, уровень, поток, текст");
    }

    // Текст для буфера обмена.
    {
        std::vector<LogEntry> v;
        for (int i = 0; i < 100; ++i) {
            LogEntry e; e.seq = (u64)i; e.time = i; e.level = 'I';
            e.text = "строка " + std::to_string(i);
            v.push_back(e);
        }
        const std::string full = ringText(v, 1 << 20, 1 << 10);
        check(full.find("строка 0\n") != std::string::npos &&
              full.find("строка 99\n") != std::string::npos &&
              full.find("пропущено") == std::string::npos, "влезает — уходит целиком");

        const std::string cut = ringText(v, 1200, 400);
        check(cut.size() <= 1200 + 160, "длинное — укладывается в предел");
        check(cut.find("строка 0\n") != std::string::npos, "начало сохранено");
        check(cut.find("строка 99\n") != std::string::npos, "хвост сохранён");
        check(cut.find("пропущено строк") != std::string::npos, "пропуск отмечен");
        // Резали по строкам: каждая строка цела.
        bool whole = true;
        usize at = 0;
        while (at < cut.size()) {
            const usize nl = cut.find('\n', at);
            const std::string ln = cut.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
            if (!ln.empty() && ln[0] == '[' && ln.find("INFO  T0 строка ") == std::string::npos)
                whole = false;
            if (nl == std::string::npos) break;
            at = nl + 1;
        }
        check(whole, "строки не разрезаны посередине");
        check(ringText({}, 100, 10).empty(), "строк нет — пусто");

        // «Скопировать журнал»: файл важнее кольца — в нём весь запуск.
        const std::string path = "build/hostcheck/copylogs.log";
        std::remove(path.c_str());
        // Первой строкой — версия и сборка: журнал в буфере читают уже
        // без игры (поручение автора 12 октября 2026).
        char who[160];
        crash::identity(who, sizeof(who));
        const std::string first = std::string(sys::LOG_IDENTITY_PREFIX) + who + "\n";
        const std::string fromRing = sys::logClipboardText(path.c_str(), v);
        check(fromRing == first + full, "файла нет — копируются строки кольца, первой — версия и сборка");
        const std::string body = "I: весь журнал из файла\n";
        if (std::FILE* f = std::fopen(path.c_str(), "wb")) {
            std::fwrite(body.data(), 1, body.size(), f);
            std::fclose(f);
        }
        check(sys::logClipboardText(path.c_str(), v) == first + body,
              "файл есть — копируется файл, первой — версия и сборка");
        std::remove(path.c_str());
        check(sys::logClipboardText("", {}).empty(), "нет ни файла, ни строк — копировать нечего");
    }

    // Номер потока: свой у каждого, постоянный в потоке.
    {
        const u8 mine = threadIndex();
        check(threadIndex() == mine, "номер потока постоянен");
        u8 other = mine;
        std::thread t([&other] { other = threadIndex(); });
        t.join();
        check(other != mine, "у другого потока — другой номер");
    }
}


// ------------------------------------------------------------
// Память и процессор для окна отладки (platform/system_info.h).
//
// Разбор /proc проверяется на образцах: ошибка в нём даёт не отказ, а
// правдоподобное неверное число на экране — «Pss» из строки «SwapPss»
// или время процессора из чужого поля.
// ------------------------------------------------------------
void testSystemInfo() {
    group("окно отладки: память и процессор устройства");
    using namespace platform;

    const char* meminfo =
        "MemTotal:        7864320 kB\n"
        "MemFree:          401234 kB\n"
        "MemAvailable:    2936012 kB\n"
        "Buffers:           12345 kB\n";
    check(parseKbField(meminfo, "MemTotal") == 7864320, "MemTotal");
    check(parseKbField(meminfo, "MemAvailable") == 2936012, "MemAvailable — своя строка, не MemFree");
    check(parseKbField(meminfo, "SwapTotal") == -1, "нет строки — неизвестно, а не ноль");
    check(parseKbField("", "MemTotal") == -1 && parseKbField(nullptr, "MemTotal") == -1,
          "пустой текст — неизвестно");

    const char* rollup =
        "55a0b000-7ffd0000 ---p 00000000 00:00 0    [rollup]\n"
        "Rss:              190012 kB\n"
        "Pss:              182345 kB\n"
        "Pss_Anon:          99999 kB\n"
        "SwapPss:             512 kB\n";
    check(parseKbField(rollup, "Pss") == 182345, "Pss — не Pss_Anon и не SwapPss");
    check(parseKbField("SwapPss: 512 kB\n", "Pss") == -1, "«Pss» внутри «SwapPss» не находится");

    // Имя процесса со скобками и пробелами: поля — от последней «)».
    const char* stat =
        "1234 (voxel (rpg) x) S 1 1234 1234 0 -1 4194560 100 0 0 0 "
        "750 250 0 0 20 0 30 0 12345 1000000 5000\n";
    check(parseProcStatTicks(stat) == 1000, "utime + stime из /proc/self/stat");
    check(parseProcStatTicks("1234 voxel S 1") == -1, "без скобок — не разобрано");
    check(parseProcStatTicks("1 (a) S 1 2") == -1, "обрезанная строка — не разобрано");

    u64 busy = 0, total = 0;
    check(parseCpuLine("cpu  100 20 30 800 50 0 0 0 0 0\ncpu0 1 2 3 4\n", busy, total) &&
          total == 1000 && busy == 150, "/proc/stat: занято — всё, кроме простоя и ожидания");
    check(!parseCpuLine("intr 1 2 3", busy, total), "не та строка — нет");

    // Настоящая система, на которой идут проверки.
    MemoryInfo m;
    readOsMemory(m);
#if defined(__linux__)
    check(m.totalBytes > 0 && m.availBytes > 0 && m.availBytes <= m.totalBytes,
          "память устройства прочитана, доступно не больше всего");
    check(m.rssBytes > 0 && m.rssBytes < m.totalBytes, "резидентная память процесса прочитана");
    check(std::strcmp(m.availSource, "MemAvailable") == 0, "источник доступного назван");
#endif
    check(m.lowMemory == -1 && m.thresholdBytes == -1 && m.javaHeapBytes == -1,
          "чего ОС не знает (порог Android, куча Java) — неизвестно, а не ноль");
    const DeviceInfo d = readDeviceInfo();
    check(d.cpuCount > 0, "ядра посчитаны");

    // Снимок в фоне: главный поток не ждёт, итог приходит позже.
    DesktopServices services;
    jobs::gJobs.start(2);
    {
        SystemSampler sampler;
        check(sampler.latest().at < 0.0, "до первого снимка — ничего");
        sampler.request(services, dbg::now());
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (sampler.latest().at < 0.0 && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        const SystemSampler::Sample s = sampler.latest();
        check(s.at >= 0.0 && s.sampleMs >= 0.f, "снимок пришёл из фоновой задачи");
#if defined(__linux__)
        check(s.mem.totalBytes > 0, "и в нём память устройства");
#endif
        check(s.processCpuPct < 0.f, "загрузки процессора по одному снимку нет — нужна разность");
        sampler.request(services, dbg::now());   // раньше секунды — не ставится
    }
    jobs::gJobs.stop();
    check(true, "сэмплер дождался своей задачи при разрушении");
}

void testClipboardLogTrimming() {
    group("журнал: подготовка текста для буфера обмена");

    const std::string path = "build/hostcheck/cliptest.log";

    // Короткий файл уходит целиком.
    {
        const std::string body = "======== запуск ========\nI: строка\nI: ещё строка\n";
        std::FILE* f = std::fopen(path.c_str(), "wb");
        check(f != nullptr, "короткий файл создан");
        if (f) { std::fwrite(body.data(), 1, body.size(), f); std::fclose(f); }
        const std::string got = sys::clipboardTextFromFile(path.c_str());
        check(got == body, "короткий журнал уходит целиком");
    }

    // Длинный — началом и хвостом, и всё вместе влезает в предел.
    {
        const usize total = sys::CLIPBOARD_MAX_BYTES * 3;
        std::string body;
        body.reserve(total);
        // Каждая строка пронумерована: по номерам видно, что взяты
        // именно начало и хвост, а не что попало.
        for (u64 i = 0; body.size() < total; ++i) {
            char line[64];
            std::snprintf(line, sizeof(line), "I: строка %llu\n",
                          (unsigned long long)i);
            body += line;
        }
        std::FILE* f = std::fopen(path.c_str(), "wb");
        check(f != nullptr, "длинный файл создан");
        if (f) { std::fwrite(body.data(), 1, body.size(), f); std::fclose(f); }

        const std::string got = sys::clipboardTextFromFile(path.c_str());
        check(!got.empty(), "из длинного журнала что-то взято");
        check(got.size() < body.size(), "взято меньше, чем есть");
        // Предел плюс отметка о пропуске — она короткая и постоянная.
        check(got.size() <= sys::CLIPBOARD_MAX_BYTES + 256,
              "взятое укладывается в предел транзакции");

        check(got.compare(0, 24, body.compare(0, 24, got, 0, 24) == 0
                                     ? got.substr(0, 24) : std::string()) == 0,
              "текст начинается с начала файла");
        check(got.rfind("пропущено") != std::string::npos,
              "о пропуске середины сказано прямо");
        // Хвост файла обязан быть хвостом текста: именно там то, на
        // чём всё кончилось.
        const std::string lastLines = body.substr(body.size() - 64);
        check(got.size() >= lastLines.size() &&
              got.compare(got.size() - lastLines.size(), lastLines.size(),
                          lastLines) == 0,
              "и заканчивается концом файла");
    }

    // Нет файла — нет текста, и это не падение.
    check(sys::clipboardTextFromFile("build/hostcheck/нет-такого.log").empty(),
          "отсутствующий файл даёт пустой текст");
    check(sys::clipboardTextFromFile(nullptr).empty(),
          "нулевой путь тоже");

    std::remove(path.c_str());
}

// ------------------------------------------------------------
void testUiTapSurvivesRedraw() {
    group("ui: нажатие переживает перерисовку");

    ui::UiContext ctx;
    ctx.init(nullptr, 1000, 500);   // без рендерера: рисование само себя гасит

    int taps = 0;
    const ui::Rect r{ 100.f, 100.f, 200.f, 80.f };
    auto frame = [&]() {
        ctx.beginFrame();
        const int idx = ctx.pushInteractiveRect(r, [&]() { ++taps; });
        ctx.endFrame();
        return idx;
    };

    frame();
    check(ctx.handleTouch(1, 150.f, 140.f, 0), "нажатие попало в кнопку");

    const int idx = frame();   // вот здесь список и пересобирается
    check(ctx.isInteractivePressed(idx),
          "кнопка осталась нажатой после перерисовки");

    check(ctx.handleTouch(1, 150.f, 140.f, 1), "отпускание принято");
    check(taps == 1, "обработчик вызван ровно один раз");

    // Палец увели за пределы кнопки — нажатия нет.
    frame();
    ctx.handleTouch(2, 150.f, 140.f, 0);
    frame();
    ctx.handleTouch(2, 900.f, 400.f, 2);
    const int idx2 = frame();
    check(!ctx.isInteractivePressed(idx2), "уведённый палец снимает подсветку");
    ctx.handleTouch(2, 900.f, 400.f, 1);
    check(taps == 1, "и кнопку не нажимает");

    // Касание мимо всего интерфейс не забирает: иначе оно не дойдёт
    // ни до джойстика, ни до экранных кнопок.
    frame();
    check(!ctx.handleTouch(3, 900.f, 400.f, 0),
          "касание мимо кнопок интерфейс не перехватывает");
}

// ------------------------------------------------------------
// Доворот: плавный, по кратчайшей дуге, и без сброса на остановке.
// ------------------------------------------------------------
void testFacingTurnsSmoothly() {
    group("ориентация: доворот плавный");

    constexpr f32 PI = 3.14159265359f;

    // ---- 1. Кратчайшая дуга ----
    //
    // Без приведения разницы к (-pi, pi] существо, поворачиваясь с
    // 170° на -170°, поедет через весь круг вместо двадцати градусов.
    {
        const f32 from =  170.f * PI / 180.f;
        const f32 to   = -170.f * PI / 180.f;
        const f32 d = orient::angleDelta(from, to);
        check(std::fabs(std::fabs(d) - 20.f * PI / 180.f) < 1e-4f,
              "с 170° на -170° это двадцать градусов, а не триста сорок");
        check(d > 0.f, "и в сторону возрастания угла");
    }

    // ---- 2. Доворот занимает время, а не кадр ----
    {
        ecs::Facing f{};
        f.turnRate = 4.f;                 // рад/с
        const glm::vec3 east{ 3.f, 0.f, 0.f };

        orient::advanceFacing(f, east, 1.f / 60.f);
        check(std::fabs(f.moveYaw - PI * 0.5f) < 1e-4f,
              "направление движения обновилось сразу");
        check(f.yaw < PI * 0.5f - 0.01f,
              "а модель ещё только начала доворачиваться");

        // За достаточное время доворот завершается.
        for (int i = 0; i < 200; ++i) orient::advanceFacing(f, east, 1.f / 60.f);
        check(std::fabs(f.yaw - PI * 0.5f) < 1e-3f, "и в итоге довернулась");
    }

    // ---- 3. Остановка НЕ разворачивает на север ----
    //
    // Прежний код обнулял угол при скорости ниже порога: существо
    // мгновенно разворачивалось на север, стоило ему встать.
    {
        ecs::Facing f{};
        const glm::vec3 west{ -3.f, 0.f, 0.f };
        for (int i = 0; i < 200; ++i) orient::advanceFacing(f, west, 1.f / 60.f);
        const f32 facedWest = f.yaw;
        check(std::fabs(facedWest + PI * 0.5f) < 1e-3f, "шёл на запад");

        for (int i = 0; i < 120; ++i)
            orient::advanceFacing(f, glm::vec3(0.f), 1.f / 60.f);
        check(std::fabs(f.yaw - facedWest) < 1e-4f,
              "встал — и остался смотреть на запад, а не на север");
    }

    // ---- 4. Дрожание скорости не дёргает модель ----
    {
        ecs::Facing f{};
        const f32 tiny = orient::MOVE_EPSILON * 0.5f;
        for (int i = 0; i < 60; ++i) {
            const glm::vec3 jitter{ (i % 2 ? tiny : -tiny), 0.f, 0.f };
            orient::advanceFacing(f, jitter, 1.f / 60.f);
        }
        check(std::fabs(f.yaw) < 1e-4f,
              "скорость ниже порога значимости направление не меняет");
    }

    // ---- 5. Пятится: смотрит куда велено, а не по ходу ----
    {
        ecs::Facing f{};
        f.faceSet = true;
        f.faceYaw = -PI * 0.5f;           // на запад, к цели
        const glm::vec3 east{ 3.f, 0.f, 0.f };
        for (int i = 0; i < 200; ++i) orient::advanceFacing(f, east, 1.f / 60.f);
        check(std::fabs(f.yaw + PI * 0.5f) < 1e-3f,
              "идёт на восток, а смотрит на запад — пятится лицом к цели");
        f.faceSet = false;
        for (int i = 0; i < 200; ++i) orient::advanceFacing(f, east, 1.f / 60.f);
        check(std::fabs(f.yaw - PI * 0.5f) < 1e-3f, "сняли — снова смотрит по ходу");
    }
}

// ------------------------------------------------------------
// Сборка позы: части вращаются и держатся друг за друга.
// ------------------------------------------------------------
void testRigResolveRotatesParts() {
    group("оснастка: суставы вращаются, а не сдвигаются");

    constexpr f32 PI = 3.14159265359f;

    // Простая оснастка: корень → торс → бедро → голень.
    entity::Rig rig;
    entity::Part root; root.parent = -1; root.role = entity::PartRole::Root;
    root.visible = false;
    const u8 iR = rig.add(root);

    entity::Part torso; torso.parent = (i8)iR; torso.role = entity::PartRole::Torso;
    torso.pivot = { 0.f, 1.f, 0.f }; torso.size = { 0.6f, 0.6f, 1.0f };
    const u8 iT = rig.add(torso);

    entity::Part up; up.parent = (i8)iT; up.role = entity::PartRole::UpperLegFR;
    up.pivot = { 0.2f, -0.3f, 0.3f }; up.boxOffset = { 0.f, -0.25f, 0.f };
    up.size = { 0.15f, 0.5f, 0.15f };
    const u8 iU = rig.add(up);

    entity::Part lo; lo.parent = (i8)iU; lo.role = entity::PartRole::LowerLegFR;
    lo.pivot = { 0.f, -0.5f, 0.f }; lo.boxOffset = { 0.f, -0.25f, 0.f };
    lo.size = { 0.14f, 0.5f, 0.14f };
    rig.add(lo);

    entity::ResolvedPart out[entity::MAX_PARTS];

    // ---- 1. В нулевой позе части стоят там, где описаны ----
    {
        entity::Pose p; p.clear();
        const u8 n = entity::resolve(rig, p, glm::vec3(0.f), 0.f, out, entity::MAX_PARTS);
        check(n == 3, "невидимый корень не рисуется");
        check(std::fabs(out[0].center.y - 1.f) < 1e-4f, "торс на своей высоте");
        check(std::fabs(out[1].center.y - 0.45f) < 1e-4f, "бедро висит под торсом");
        check(std::fabs(out[2].center.y - (-0.05f)) < 1e-4f, "голень под бедром");
    }

    // ---- 2. Поворот бедра УВОДИТ голень ----
    //
    // Это и есть проверка иерархии: в плоском списке голень осталась
    // бы на месте.
    {
        entity::Pose p; p.clear();
        p.euler[2].x = 0.6f;              // качнули бедро
        entity::resolve(rig, p, glm::vec3(0.f), 0.f, out, entity::MAX_PARTS);
        const f32 kneeZ = out[2].center.z;
        entity::Pose z; z.clear();
        entity::ResolvedPart ref[entity::MAX_PARTS];
        entity::resolve(rig, z, glm::vec3(0.f), 0.f, ref, entity::MAX_PARTS);
        check(std::fabs(kneeZ - ref[2].center.z) > 0.1f,
              "поворот бедра уводит голень: части держатся друг за друга");
        // И сама коробка бедра ПОВЕРНУТА, а не просто сдвинута.
        check(std::fabs(out[1].rot.x) > 1e-3f,
              "бедро повёрнуто, а не сдвинуто параллельно себе");
    }

    // ---- 3. Поворот сущности разворачивает всю оснастку ----
    {
        entity::Pose p; p.clear();
        entity::resolve(rig, p, glm::vec3(0.f), PI * 0.5f, out, entity::MAX_PARTS);
        // Бедро было справа-впереди (x +0.2, z +0.3); при развороте
        // на восток «вперёд» уходит в +X.
        check(out[1].center.x > 0.2f, "оснастка развернулась вместе с сущностью");
        check(std::fabs(out[1].center.z + 0.2f) < 0.05f, "и ровно на девяносто градусов");
    }

    // ---- 4. Поправка ориентации модели — только через оснастку ----
    //
    // Единственное законное место. Прятать её в рендере или ИИ
    // нельзя: именно так появляются «этому мобу +90 градусов».
    {
        entity::Rig r2 = rig;
        r2.modelYawOffset = PI * 0.5f;
        entity::Pose p; p.clear();
        entity::ResolvedPart a[entity::MAX_PARTS], b[entity::MAX_PARTS];
        entity::resolve(rig, p, glm::vec3(0.f), PI * 0.5f, a, entity::MAX_PARTS);
        entity::resolve(r2,  p, glm::vec3(0.f), 0.f,       b, entity::MAX_PARTS);
        check(std::fabs(a[1].center.x - b[1].center.x) < 1e-4f &&
              std::fabs(a[1].center.z - b[1].center.z) < 1e-4f,
              "поправка модели равносильна повороту сущности");
    }
}

// ------------------------------------------------------------
// PNG: файл, который откроет не игра
//
// Снимок уходит в галерею телефона и на другой компьютер. Значит
// проверять надо не «функция что-то вернула», а что получился
// настоящий PNG: подпись, IHDR с нужными полями, контрольные суммы
// каждого блока и — главное — что распакованные пиксели совпадают с
// исходными до байта.
//
// Поэтому здесь лежит маленький РАЗБОРЩИК, а не сверка с эталонным
// файлом. Эталон поймал бы только изменение байтов; разборщик ловит
// то, из-за чего файл не откроется.
// ------------------------------------------------------------
namespace {

/// Читает PNG обратно. Понимает ровно то, что пишет encodePng.
struct PngRead {
    bool ok = false;
    const char* why = "";
    u32 w = 0, h = 0;
    u8  depth = 0, colorType = 0, interlace = 0;
    u32 chunks = 0;
    bool crcOk = true;
    std::vector<u8> rgb;
};

PngRead decodePng(const std::vector<u8>& f) {
    PngRead r;
    auto fail = [&](const char* why) { r.why = why; r.ok = false; return r; };

    static const u8 SIG[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    if (f.size() < 8 || std::memcmp(f.data(), SIG, 8) != 0)
        return fail("нет подписи PNG");

    auto be32 = [&](usize at) -> u32 {
        return ((u32)f[at] << 24) | ((u32)f[at+1] << 16) |
               ((u32)f[at+2] << 8) | (u32)f[at+3];
    };

    std::vector<u8> idat;
    bool sawIhdr = false, sawIend = false;
    usize p = 8;
    while (p + 12 <= f.size()) {
        const u32 len = be32(p);
        if (p + 12 + len > f.size()) return fail("блок выходит за файл");
        const char* type = (const char*)&f[p + 4];
        const u32 crcHave = be32(p + 8 + len);
        const u32 crcWant = save::crc32_compute(&f[p + 4], 4 + len);
        if (crcHave != crcWant) r.crcOk = false;
        ++r.chunks;

        if (!std::memcmp(type, "IHDR", 4)) {
            if (len != 13) return fail("IHDR не 13 байт");
            r.w = be32(p + 8); r.h = be32(p + 12);
            r.depth     = f[p + 16];
            r.colorType = f[p + 17];
            r.interlace = f[p + 20];
            sawIhdr = true;
        } else if (!std::memcmp(type, "IDAT", 4)) {
            idat.insert(idat.end(), &f[p + 8], &f[p + 8] + len);
        } else if (!std::memcmp(type, "IEND", 4)) {
            sawIend = true;
        }
        p += 12 + len;
    }
    if (!sawIhdr) return fail("нет IHDR");
    if (!sawIend) return fail("нет IEND");
    if (idat.empty()) return fail("нет IDAT");
    if (r.w == 0 || r.h == 0) return fail("нулевой размер");

    const usize stride = (usize)r.w * 3;
    const std::vector<u8> raw =
        save::zdecompress(idat, (u64)(stride + 1) * r.h + 64);
    if (raw.size() != (stride + 1) * (usize)r.h) return fail("длина распакованного не та");

    // Снятие фильтра. Три типа — ровно те, что пишет encodePng.
    r.rgb.assign(stride * r.h, 0);
    for (u32 y = 0; y < r.h; ++y) {
        const u8  ft  = raw[(stride + 1) * y];
        const u8* src = &raw[(stride + 1) * y + 1];
        u8* dst  = &r.rgb[stride * y];
        const u8* up = y ? &r.rgb[stride * (y - 1)] : nullptr;
        for (usize i = 0; i < stride; ++i) {
            const u8 a = i >= 3 ? dst[i - 3] : 0;
            const u8 b = up ? up[i] : 0;
            switch (ft) {
                case 0: dst[i] = src[i]; break;
                case 1: dst[i] = (u8)(src[i] + a); break;
                case 2: dst[i] = (u8)(src[i] + b); break;
                default: return fail("неизвестный фильтр строки");
            }
        }
    }
    r.ok = true;
    return r;
}

} // namespace

void testPngIsReadableByOthers() {
    group("снимок: PNG читается разборщиком со стороны");

    // Картинка с градиентами, резкими краями и шумом: у всех трёх
    // фильтров есть шанс выиграть, значит проверяются все три.
    const u32 W = 137, H = 91;
    std::vector<u8> src((usize)W * H * 3);
    for (u32 y = 0; y < H; ++y)
        for (u32 x = 0; x < W; ++x) {
            u8* px = &src[((usize)y * W + x) * 3];
            px[0] = (u8)(x * 255 / (W - 1));              // градиент по X
            px[1] = (u8)(y * 255 / (H - 1));              // градиент по Y
            px[2] = (u8)(((x / 8) + (y / 8)) % 2 ? 20 : 220);  // шахматка
            if (x == y) { px[0] = 255; px[1] = 0; px[2] = 0; }  // резкая линия
        }

    const std::vector<u8> png = render::encodePng(src.data(), W, H);
    check(!png.empty(), "PNG собрался");
    if (png.empty()) return;

    const PngRead r = decodePng(png);
    char m[200];
    std::snprintf(m, sizeof(m), "файл разобран (%s)", r.ok ? "ок" : r.why);
    check(r.ok, m);
    if (!r.ok) return;

    check(r.crcOk, "контрольные суммы всех блоков сошлись");
    std::snprintf(m, sizeof(m), "размер из IHDR: %u x %u", r.w, r.h);
    check(r.w == W && r.h == H, m);
    check(r.depth == 8, "восемь бит на канал");
    check(r.colorType == 2, "истинный цвет без альфы");
    check(r.interlace == 0, "без чересстрочности");
    check(r.chunks >= 3, "есть IHDR, IDAT и IEND");

    usize diff = 0;
    for (usize i = 0; i < src.size(); ++i)
        if (src[i] != r.rgb[i]) ++diff;
    std::snprintf(m, sizeof(m), "пиксели совпали побайтно (расхождений %zu из %zu)",
                  diff, src.size());
    check(diff == 0, m);

    std::snprintf(m, sizeof(m), "сжатие: %zu байт вместо %zu сырых",
                  png.size(), src.size());
    check(png.size() < src.size(), m);

    // Вырожденные размеры не роняют и не дают битый файл.
    {
        const u8 one[3] = { 7, 8, 9 };
        const std::vector<u8> tiny = render::encodePng(one, 1, 1);
        const PngRead t = decodePng(tiny);
        check(t.ok && t.w == 1 && t.h == 1, "картинка 1x1 — тоже честный PNG");
        check(t.ok && t.rgb.size() == 3 && t.rgb[0] == 7 && t.rgb[2] == 9,
              "и её единственный пиксель на месте");
    }
    check(render::encodePng(nullptr, 4, 4).empty(), "без данных PNG не собирается");
    check(render::encodePng(src.data(), 0, 4).empty(), "нулевая ширина отвергается");
}

// ------------------------------------------------------------
// Снимок: какие чанки берём и как зовём файл

// ------------------------------------------------------------
// Снимок не зависит от того, КОГДА его сделали
//
// Два снимка одного мира, сделанные днём и ночью, в дождь и в ясную
// погоду, с факелом в руке и без, обязаны совпасть. Это утверждение
// о ЧИСЛАХ в блоке формы, и сверять его надо с ними: по картинке
// «чуть темнее» от «другое время суток» не отличить.
//
// И второе: в снимок не попадают сущности. Здесь это проверяется не
// отключением, а отсутствием — рендер снимка не знает о мобах, NPC,
// предметах, снарядах, осадках и небе вовсе, и выключать в нём
// нечего.
// ------------------------------------------------------------
void testIsoSnapshotIsTerrainOnlyAndTimeless() {
    group("снимок: только территория, свет закреплён");

    using namespace render::iso;
    const Box box{ Area{ 0, 0, 100 }, 40.f, 90.f };

    // ---- Свет закреплён и одинаков для всех четырёх сторон ----
    {
        render::CameraUbo u[4];
        for (u32 v = 0; v < 4; ++v) {
            const Camera cam = makeCamera(box, (View)v, 8.f, 0);
            u[v] = render::IsoSnapshot::fixedLightUbo(cam, (View)v);
        }
        int sunDiffers = 0;
        for (u32 v = 1; v < 4; ++v)
            if (u[v].sunDir != u[0].sunDir) ++sunDiffers;
        check(sunDiffers == 0,
              "солнце стоит одинаково на всех четырёх видах");

        char m[200];
        std::snprintf(m, sizeof(m), "погода обнулена: тучи %.2f, осадки %.2f",
                      (double)u[0].weather.x, (double)u[0].weather.y);
        check(u[0].weather == glm::vec4(0.f), m);
        check(u[0].wind == glm::vec4(0.f), "ветра нет");

        std::snprintf(m, sizeof(m), "точечных источников нет: %.0f",
                      (double)u[0].lightInfo.x);
        check(u[0].lightInfo.x == 0.f, m);
        int lit = 0;
        for (u32 i = 0; i < render::MAX_GPU_LIGHTS; ++i)
            if (u[0].lightColor[i] != glm::vec4(0.f)) ++lit;
        check(lit == 0, "и ни один не светит");

        // Туман унесён за горизонт: при ортографии он дал бы разную
        // плотность в разных углах картинки.
        std::snprintf(m, sizeof(m), "туман начинается на %.0f блоках",
                      (double)u[0].fogParams.x);
        check(u[0].fogParams.x > 1.0e5f, m);
        check(u[0].fogParams.y > u[0].fogParams.x, "и кончается ещё дальше");

        // Солнце — направление, а не что попало.
        const f32 len = glm::length(glm::vec3(u[0].sunDir));
        std::snprintf(m, sizeof(m), "направление на солнце нормировано (%.4f)",
                      (double)len);
        check(std::fabs(len - 1.f) < 1e-3f, m);
        check(u[0].sunDir.y > 0.f, "и солнце над горизонтом, а не под");
    }

    // ---- Зритель бесконечно далеко: блик одинаков по всему кадру ----
    //
    // Шейдер берёт направление на зрителя как (cameraPos - точка).
    // При ортографии оно обязано быть одним на весь кадр, иначе вода
    // бликует в центре иначе, чем по краям.
    {
        const Camera cam = makeCamera(box, View::North, 8.f, 0);
        const render::CameraUbo u = render::IsoSnapshot::fixedLightUbo(cam, View::North);
        const glm::vec3 eye = glm::vec3(u.cameraPos);
        const glm::vec3 a = glm::normalize(eye - glm::vec3(0.f, 40.f, 0.f));
        const glm::vec3 b = glm::normalize(eye - glm::vec3(100.f, 90.f, 100.f));
        const f32 deg = std::acos(glm::clamp(glm::dot(a, b), -1.f, 1.f))
                      * 180.f / 3.14159265f;
        char m[190];
        std::snprintf(m, sizeof(m),
                      "направление на зрителя одно на весь кадр (расхождение %.4f°)",
                      (double)deg);
        check(deg < 0.2f, m);
    }

    // ---- Сущностей в снимке нет по устройству, а не по флажку ----
    {
        const std::string src =
            readSource("app/src/main/cpp/src/render/iso_snapshot.cpp");
        const std::string hdr =
            readSource("app/src/main/cpp/src/render/iso_snapshot.h");
        if (src.empty() || hdr.empty()) {
            check(true, "исходники не найдены, проверка пропущена");
            return;
        }
        const std::string both = src + hdr;
        struct Banned { const char* what; const char* why; };
        const Banned banned[] = {
            { "MobRenderer",        "мобы" },
            { "NpcRenderer",        "NPC" },
            { "ItemRenderer",       "предметы" },
            { "ProjectileRenderer", "снаряды" },
            { "Skybox",             "небо" },
            { "setPrecip",          "осадки" },
            { "Particles",          "осколки" },
            { "UiSystem",           "интерфейс" },
            { "DayCycle",           "время суток" },
            { "Weather",            "погода" },
            { "LightField",         "источники света" },
            { "ecs::",              "сущности ECS" },
            { "Registry",           "реестр сущностей" },
            { "ItemEntity",         "предметы на земле" },
        };
        int found = 0;
        char m[220];
        for (const Banned& b : banned) {
            if (both.find(b.what) == std::string::npos) continue;
            ++found;
            std::snprintf(m, sizeof(m), "в снимок затесались %s (%s)",
                          b.why, b.what);
            check(false, m);
        }
        std::snprintf(m, sizeof(m),
                      "рендер снимка не знает ни об одной динамической сущности "
                      "(запрещённых упоминаний %d)", found);
        check(found == 0, m);

        // Зато знает о ландшафте — иначе проверка выше проходила бы
        // на пустом файле.
        check(both.find("buildGreedyMesh") != std::string::npos,
              "и при этом мешит ландшафт тем же жадным мешером");
        check(both.find("buildChunkVertices") != std::string::npos,
              "и собирает вершины тем же сборщиком");
        check(both.find("voxelPipelineDesc") != std::string::npos,
              "и берёт то же описание конвейера");

        // Растения — те же, что в игре, и тем же путём: их отбирает
        // источник мира, как и при мешировании чанка.
        const std::string vw = readSource("app/src/main/cpp/src/world/voxel_world.cpp");
        check(src.find("src.models(chunk, nb, placed)") != std::string::npos &&
              vw.find("mgr->source_->models(*c, nb, flora)") != std::string::npos,
              "растения отбирает тот же источник мира (WorldSource::models), что и меширование");
        check(src.find("buildFloraMeshes()") != std::string::npos &&
              src.find("floraPipelineDesc(") != std::string::npos,
              "и рисуются теми же моделями и тем же описанием конвейера");
        check(src.find("floraBatch_.beginOrtho(cam_.pixelsPerUnit)") != std::string::npos,
              "ступень растений — по размеру вокселя в пикселях, а не по дальности");
        // Камера fixedLightUbo унесена на сто тысяч блоков ради блика
        // воды: расстояние от неё отдало бы всё грубейшей ступени.
        {
            const usize at = src.find("void IsoSnapshot::drawFlora(");
            const usize end = at == std::string::npos ? at : src.find("\n}\n", at);
            const std::string body = (at != std::string::npos && end != std::string::npos)
                                   ? src.substr(at, end - at) : std::string();
            check(!body.empty() && body.find("cameraPos") == std::string::npos &&
                  body.find("begin(eye") == std::string::npos,
                  "дальняя камера блока формы для растений не берётся");
        }
        check(src.find("yMax_ = std::max(yMax_, (i32)std::ceil(floraTop_) + 1)") != std::string::npos,
              "верх кадра учитывает макушки растений");
        check(src.find("clipQuadsToBox(req_.area, yMin_, c, scratchQuads_)") != std::string::npos,
              "меш чанка обрезается по коробке снимка");
    }
}

// ------------------------------------------------------------
void testIsoChunksAndFileName() {
    group("снимок: чанки области и имя файла");

    using namespace render::iso;
    constexpr i32 CS = 32;

    // ---- Область целиком накрыта чанками ----
    {
        const Area a{ 10, 10, 100 };           // блоки 10..109
        const ChunkRange r = chunkRange(a, CS, 0);
        char m[190];
        std::snprintf(m, sizeof(m), "чанки [%d..%d] x [%d..%d] на область [%d..%d]",
                      r.x0, r.x1, r.z0, r.z1, a.x0, a.x1() - 1);
        check(r.x0 == 0 && r.x1 == 3, m);      // 10/32=0, 109/32=3
        check(r.z0 == 0 && r.z1 == 3, "по Z так же");
        check(r.count() == 16, "шестнадцать чанков на сотню блоков");

        // Ни один блок области не остался снаружи.
        check(r.x0 * CS <= a.x0 && (r.x1 + 1) * CS >= a.x1(),
              "область целиком внутри взятых чанков по X");
        check(r.z0 * CS <= a.z0 && (r.z1 + 1) * CS >= a.z1(),
              "и по Z");
    }

    // ---- Отрицательные координаты: округление ВНИЗ ----
    //
    // Обычное целочисленное деление округляет к нулю, и блок -1
    // попал бы в чанк 0 вместо -1: у края области пропал бы
    // целый чанк, и на снимке была бы дыра.
    {
        const Area a{ -40, -40, 100 };         // блоки -40..59
        const ChunkRange r = chunkRange(a, CS, 0);
        char m[190];
        std::snprintf(m, sizeof(m), "чанки [%d..%d] на блоки [%d..%d]",
                      r.x0, r.x1, a.x0, a.x1() - 1);
        check(r.x0 == -2, m);                  // -40 лежит в чанке -2
        check(r.x1 == 1, "правый край в чанке 1");
        check(r.x0 * CS <= a.x0, "левый край области накрыт");
    }

    // ---- Рамка в один чанк: она нужна мешеру ----
    {
        const Area a{ 0, 0, 64 };
        const ChunkRange d = chunkRange(a, CS, 0);
        const ChunkRange n = chunkRange(a, CS, 1);
        check(n.x0 == d.x0 - 1 && n.x1 == d.x1 + 1, "рамка шире на чанк с каждой стороны");
        check(n.count() > d.count(), "и чанков в ней больше");
        char m[160];
        std::snprintf(m, sizeof(m), "рисуем %d чанков, готовим %d",
                      d.count(), n.count());
        check(d.count() == 4 && n.count() == 16, m);
    }

    // ---- Ровно на границе чанка ----
    {
        const Area a{ 32, 32, 32 };            // блоки 32..63 — ровно чанк 1
        const ChunkRange r = chunkRange(a, CS, 0);
        check(r.x0 == 1 && r.x1 == 1 && r.count() == 1,
              "область в границах одного чанка берёт ровно его");
    }

    // ---- Имя файла ----
    //
    // В имени обязаны читаться ВСЕ условия съёмки: из папки на сотню
    // карт иначе не выбрать нужную.
    {
        // 2026-09-20 14:30:17 UTC. Проверяем состав имени, а не
        // часовой пояс машины: время в имени местное, и сверять его
        // с UTC значило бы проверять настройки сборочной машины.
        const std::string n = render::isoFileName(-42, 128, 100,
                                                  View::North, 1789223417LL);
        char m[300];
        std::snprintf(m, sizeof(m), "имя: %s", n.c_str());
        // Начало — имя приложения поверх движка (crash::init);
        // проверки движка его не задают, и снимок подписан «engine».
        check(n.rfind("engine_map_", 0) == 0, m);
        check(n.find("x-42") != std::string::npos, "координата X со знаком");
        check(n.find("z128") != std::string::npos, "координата Z");
        check(n.find("100b") != std::string::npos, "размер области в блоках");
        check(n.find("north") != std::string::npos, "сторона обзора");
        check(n.size() > 4 && n.substr(n.size() - 4) == ".png", "расширение");
        // Метка времени: восемь цифр, дефис, шесть цифр.
        const usize dash = n.rfind('-');
        check(dash != std::string::npos && dash > 8, "в имени есть метка времени");

        // Ни пробелов, ни кириллицы: имя уедет на другой компьютер.
        int bad = 0;
        for (char c : n) {
            const unsigned char u = (unsigned char)c;
            const bool ok = (u >= '0' && u <= '9') || (u >= 'a' && u <= 'z') ||
                            (u >= 'A' && u <= 'Z') || c == '_' || c == '-' || c == '.';
            if (!ok) ++bad;
        }
        std::snprintf(m, sizeof(m), "имя состоит только из безопасных символов (плохих %d)", bad);
        check(bad == 0, m);
    }

    // ---- Четыре стороны дают четыре разных имени ----
    {
        std::set<std::string> names;
        for (u32 v = 0; v < 4; ++v)
            names.insert(render::isoFileName(0, 0, 100, (View)v, 1789223417LL));
        check(names.size() == 4, "снимки четырёх сторон не перезаписывают друг друга");
        check(std::string(render::isoViewSlug(View::East)) == "east",
              "сторона названа латиницей");
    }

    // ---- Размер и координаты в имени — настоящие ----
    {
        const std::string a = render::isoFileName(7, -3, 256, View::West, 1000000000LL);
        check(a.find("256b") != std::string::npos, "размер 256 попал в имя");
        check(a.find("x7_z-3") != std::string::npos, "обе координаты рядом и со знаком");
    }
}

// ------------------------------------------------------------
void testIsoProjectionIsTrulyIsometric() {
    group("снимок: проекция строго изометрическая");

    using namespace render::iso;

    // ---- возвышение ровно atan(1/√2) ----
    {
        const f32 want = std::atan(1.f / std::sqrt(2.f));
        char m[160];
        std::snprintf(m, sizeof(m), "возвышение %.6f рад (%.4f°)",
                      (double)elevationRad(),
                      (double)(elevationRad() * 180.f / 3.14159265f));
        check(std::fabs(elevationRad() - want) < 1e-6f, m);
    }

    // ---- азимуты: ровно 90° между соседними ----
    {
        int bad = 0;
        for (u32 i = 0; i < 4; ++i) {
            const f32 a = azimuthRad((View)i);
            const f32 b = azimuthRad((View)((i + 1) % 4));
            f32 d = b - a;
            while (d < 0.f)                d += glm::radians(360.f);
            while (d >= glm::radians(360.f)) d -= glm::radians(360.f);
            if (std::fabs(d - glm::radians(90.f)) > 1e-5f) ++bad;
        }
        check(bad == 0, "соседние виды отличаются ровно на 90°");
        check(std::fabs(azimuthRad(View::North) - glm::radians(45.f)) < 1e-6f,
              "север начинается с 45°, а не с нуля");
    }

    // ---- три оси мира: 120° и равная длина ----
    //
    // Вот та самая проверка, ради которой возвышение не настраивается.
    {
        const Box box{ Area{ 0, 0, 64 }, 0.f, 64.f };
        int badLen = 0, badAngle = 0;
        f32 worstLen = 0.f, worstAngle = 0.f;

        for (u32 vi = 0; vi < 4; ++vi) {
            const Camera cam = makeCamera(box, (View)vi, 8.f, 0);
            const glm::vec3 o{ 32.f, 32.f, 32.f };
            const glm::vec2 po = worldToImage(cam, o);

            // Экранные направления трёх осей мира.
            glm::vec2 axis[3];
            axis[0] = worldToImage(cam, o + glm::vec3(1, 0, 0)) - po;
            axis[1] = worldToImage(cam, o + glm::vec3(0, 1, 0)) - po;
            axis[2] = worldToImage(cam, o + glm::vec3(0, 0, 1)) - po;

            f32 len[3];
            for (int i = 0; i < 3; ++i) len[i] = glm::length(axis[i]);

            // Равная мера: длины трёх осей совпадают.
            for (int i = 0; i < 3; ++i) {
                const f32 rel = std::fabs(len[i] - len[0]) / len[0];
                worstLen = std::max(worstLen, rel);
                if (rel > 1e-3f) ++badLen;
            }

            // И 60° между ПРЯМЫМИ, попарно.
            //
            // Не между направлениями: ось, смотрящая в камеру,
            // проецируется в противоположную сторону, и 120°
            // превращаются в 60°. Какие оси смотрят в камеру —
            // зависит от стороны обзора, поэтому «120° между
            // направлениями» верно для севера и неверно для востока.
            // Признак изометрии, не зависящий от стороны, — угол
            // между прямыми, и он равен 60° на всех четырёх видах.
            for (int i = 0; i < 3; ++i) {
                const glm::vec2 a = axis[i] / len[i];
                const glm::vec2 b = axis[(i + 1) % 3] / len[(i + 1) % 3];
                const f32 dot = glm::clamp(a.x * b.x + a.y * b.y, -1.f, 1.f);
                f32 deg = std::acos(dot) * 180.f / 3.14159265f;
                if (deg > 90.f) deg = 180.f - deg;      // прямая, не луч
                const f32 err = std::fabs(deg - 60.f);
                worstAngle = std::max(worstAngle, err);
                if (err > 0.05f) ++badAngle;
            }
        }
        char m[190];
        std::snprintf(m, sizeof(m),
                      "единичные отрезки трёх осей равны на картинке (худшее расхождение %.5f)",
                      (double)worstLen);
        check(badLen == 0, m);
        std::snprintf(m, sizeof(m),
                      "три оси ложатся прямыми через 60° (худшее отклонение %.4f°)",
                      (double)worstAngle);
        check(badAngle == 0, m);
    }

    // ---- ортография: масштаб не зависит от глубины ----
    //
    // Тот же блок, отодвинутый от камеры, обязан остаться того же
    // размера. Перспектива провалит это первым же измерением.
    {
        const Box box{ Area{ 0, 0, 100 }, 0.f, 100.f };
        const Camera cam = makeCamera(box, View::North, 8.f, 0);

        f32 minLen = 1e30f, maxLen = 0.f;
        for (int k = 0; k < 40; ++k) {
            // Идём вдоль взгляда: глубина меняется, картинка — нет.
            const glm::vec3 p = glm::vec3(50.f, 50.f, 50.f)
                              + viewDirection(View::North) * (f32)k * 2.f;
            const glm::vec2 a = worldToImage(cam, p);
            const glm::vec2 b = worldToImage(cam, p + glm::vec3(1, 0, 0));
            const f32 len = glm::length(b - a);
            minLen = std::min(minLen, len);
            maxLen = std::max(maxLen, len);
        }
        char m[190];
        std::snprintf(m, sizeof(m),
                      "размер блока не зависит от глубины: %.4f..%.4f пикселя",
                      (double)minLen, (double)maxLen);
        check(maxLen - minLen < 1e-2f, m);
    }

    // ---- параллельные линии остаются параллельными ----
    {
        const Box box{ Area{ 0, 0, 100 }, 0.f, 100.f };
        const Camera cam = makeCamera(box, View::East, 8.f, 0);

        f32 worst = 0.f;
        const glm::vec2 ref = glm::normalize(
            worldToImage(cam, { 0.f, 0.f, 1.f }) -
            worldToImage(cam, { 0.f, 0.f, 0.f }));
        for (int k = 0; k < 30; ++k) {
            const glm::vec3 o{ (f32)k * 3.f, (f32)(k % 7) * 4.f, (f32)k };
            const glm::vec2 d = glm::normalize(
                worldToImage(cam, o + glm::vec3(0, 0, 1)) - worldToImage(cam, o));
            const f32 dot = glm::clamp(d.x * ref.x + d.y * ref.y, -1.f, 1.f);
            worst = std::max(worst, std::acos(dot) * 180.f / 3.14159265f);
        }
        char m[190];
        std::snprintf(m, sizeof(m),
                      "параллельные мировые линии параллельны на картинке (худшее расхождение %.5f°)",
                      (double)worst);
        // Порог — точность float на этих величинах: направление
        // считается разностью двух координат в тысячи пикселей.
        check(worst < 0.05f, m);
    }

    // ---- w всегда единица: перспективного деления нет вовсе ----
    {
        const Box box{ Area{ -50, -50, 100 }, 0.f, 100.f };
        const Camera cam = makeCamera(box, View::South, 8.f, 0);
        f32 worst = 0.f;
        for (int k = 0; k < 50; ++k) {
            const glm::vec3 p{ (f32)(k * 3 - 60), (f32)(k * 2), (f32)(k - 25) };
            const glm::vec4 clip = cam.viewProj() * glm::vec4(p, 1.f);
            worst = std::max(worst, std::fabs(clip.w - 1.f));
        }
        char m[160];
        std::snprintf(m, sizeof(m),
                      "однородная координата всюду равна единице (худшее %.2e)",
                      (double)worst);
        check(worst < 1e-5f, m);
    }
}

// ------------------------------------------------------------
// Область снимка: центр, округление, поворот
// ------------------------------------------------------------
void testIsoAreaAndOrientation() {
    group("снимок: область, центр и четыре стороны");

    using namespace render::iso;

    // ---- центр — блок игрока, дробная часть не влияет ----
    {
        const Area a = areaAround({ 10.9f, 64.f, -3.2f }, 100);
        const Area b = areaAround({ 10.0f, 12.f, -3.9f }, 100);
        check(a.x0 == b.x0 && a.z0 == b.z0,
              "снимок из любой точки блока даёт одну и ту же область");

        char m[190];
        std::snprintf(m, sizeof(m), "область [%d..%d] x [%d..%d]",
                      a.x0, a.x1(), a.z0, a.z1());
        check(a.size == 100, m);
        // Блок игрока: floor(10.9) = 10, floor(-3.2) = -4.
        check(a.x0 == 10 - 50 && a.z0 == -4 - 50,
              "блок игрока — левый из двух центральных при чётном размере");
        check(a.x0 <= 10 && 10 < a.x1(), "блок игрока внутри области по X");
        check(a.z0 <= -4 && -4 < a.z1(), "блок игрока внутри области по Z");
    }

    // ---- нечётный размер: центр ровно посередине ----
    {
        const Area a = areaAround({ 7.5f, 0.f, 7.5f }, 101);
        check(a.x0 == 7 - 50 && a.size == 101, "нечётная область центрирована");
        check(a.x0 + a.size / 2 == 7, "центральный блок — блок игрока");
    }

    // ---- отрицательные координаты округляются вниз, а не к нулю ----
    {
        const Area a = areaAround({ -0.5f, 0.f, -0.5f }, 10);
        check(a.x0 == -1 - 5 && a.z0 == -1 - 5,
              "у отрицательных координат блок игрока — floor, а не усечение");
    }

    // ---- смена стороны не двигает область ----
    //
    // Область определяется ДО поворота: игрок, крутя вид, обязан
    // видеть один и тот же кусок мира с четырёх сторон.
    {
        const glm::vec3 pos{ 123.4f, 70.f, -56.7f };
        const Area a = areaAround(pos, 100);
        const Box box{ a, 40.f, 90.f };

        glm::vec2 centers[4];
        u32 widths[4], heights[4];
        for (u32 i = 0; i < 4; ++i) {
            const Camera cam = makeCamera(box, (View)i, 8.f, 0);
            const glm::vec3 c = box.center();
            centers[i] = worldToImage(cam, c);
            widths[i]  = cam.width;
            heights[i] = cam.height;
        }
        int offCenter = 0, differentSize = 0;
        for (u32 i = 0; i < 4; ++i) {
            // Центр области — в центре картинки, на всех четырёх видах.
            if (std::fabs(centers[i].x - (f32)widths[i]  * 0.5f) > 1.f) ++offCenter;
            if (std::fabs(centers[i].y - (f32)heights[i] * 0.5f) > 1.f) ++offCenter;
            // Квадратная область с четырёх сторон даёт один размер кадра.
            if (widths[i] != widths[0] || heights[i] != heights[0]) ++differentSize;
        }
        check(offCenter == 0, "центр области — в центре картинки на всех видах");
        char m[190];
        std::snprintf(m, sizeof(m),
                      "все четыре вида дают один размер кадра: %ux%u", widths[0], heights[0]);
        check(differentSize == 0, m);
    }

    // ---- поворот на 90°: картинка та же, повёрнутая ----
    //
    // Север и юг смотрят навстречу друг другу, поэтому восточный край
    // области на одном виде обязан оказаться там, где на другом
    // западный. Проверяется по КОНКРЕТНЫМ углам области.
    {
        const Area a{ 0, 0, 100 };
        const Box box{ a, 0.f, 50.f };
        const Camera n = makeCamera(box, View::North, 6.f, 0);
        const Camera s = makeCamera(box, View::South, 6.f, 0);

        const glm::vec3 cornerNE{ 100.f, 0.f, 0.f };
        const glm::vec3 cornerSW{ 0.f, 0.f, 100.f };
        const glm::vec2 a1 = worldToImage(n, cornerNE);
        const glm::vec2 b1 = worldToImage(s, cornerSW);
        char m[190];
        std::snprintf(m, sizeof(m),
                      "разворот на 180° меняет углы местами: (%.1f,%.1f) и (%.1f,%.1f)",
                      (double)a1.x, (double)a1.y, (double)b1.x, (double)b1.y);
        check(std::fabs(a1.x - b1.x) < 1.f && std::fabs(a1.y - b1.y) < 1.f, m);
    }

    // ---- детерминированность ----
    {
        const Box box{ areaAround({ 5.5f, 0.f, 5.5f }, 100), 10.f, 80.f };
        const Camera a = makeCamera(box, View::West, 8.f, 4096);
        const Camera b = makeCamera(box, View::West, 8.f, 4096);
        bool same = a.width == b.width && a.height == b.height;
        for (int i = 0; i < 4 && same; ++i)
            for (int j = 0; j < 4 && same; ++j)
                if (a.viewProj()[i][j] != b.viewProj()[i][j]) same = false;
        check(same, "два вызова подряд дают побитово одну камеру");
    }

    // ---- потолок стороны уменьшает масштаб, а не режет область ----
    {
        const Box box{ Area{ 0, 0, 1000 }, 0.f, 128.f };
        const Camera free = makeCamera(box, View::North, 16.f, 0);
        const Camera capped = makeCamera(box, View::North, 16.f, 2048);
        check(free.width > 2048, "без потолка картинка получилась бы огромной");
        check(capped.width <= 2048 && capped.height <= 2048,
              "с потолком обе стороны укладываются в него");
        check(capped.pixelsPerUnit < free.pixelsPerUnit,
              "потолок уменьшил масштаб");

        // И область всё равно влезла целиком: углы внутри кадра.
        glm::vec3 cs[8];
        box.corners(cs);
        int outside = 0;
        for (const glm::vec3& c : cs) {
            const glm::vec2 p = worldToImage(capped, c);
            if (p.x < -1.f || p.y < -1.f ||
                p.x > (f32)capped.width + 1.f || p.y > (f32)capped.height + 1.f)
                ++outside;
        }
        check(outside == 0, "и вся область осталась в кадре");
    }
}

// ------------------------------------------------------------
// Двуногий: цельное тело, а не набор парящих коробок.
//
// Прежний NPC собирался в рендере руками, и собирался неправильно:
// коробка тела стояла ЦЕНТРОМ в точке опоры, то есть наполовину под
// землёй, голова висела на фиксированных 1.45, а между ними, там где
// полагалась грудь, был просвет в три четверти метра. Ноги при этом
// «шагали» сдвигом коробки по Z. Ни компилятор, ни проверки этого не
// видели: рендер никто не разбирал.
// ------------------------------------------------------------
void testHumanoidRigIsWholeBody() {
    group("двуногий: тело цельное и стоит на земле");

    for (const f32 H : { 1.5f, 1.8f, 2.2f }) {
        entity::HumanoidSpec spec;
        spec.height = H;
        const entity::Rig rig = entity::humanoidRig(spec);

        entity::Pose rest;
        entity::ResolvedPart p[entity::MAX_PARTS];
        const u8 n = entity::resolve(rig, rest, glm::vec3(0.f), 0.f,
                                     p, entity::MAX_PARTS);
        if (n == 0) { check(false, "оснастка пуста"); continue; }

        char m[176];

        // ---- Подошва на опоре ----
        const f32 lo = entity::lowestPoint(rig, rest, 0.f);
        std::snprintf(m, sizeof(m), "рост %.1f: подошва на опоре (%.3f)", H, lo);
        check(std::fabs(lo) < 1e-3f, m);

        // ---- Макушка на заданной высоте ----
        f32 top = p[0].center.y + p[0].size.y * 0.5f;
        for (u8 i = 1; i < n; ++i)
            top = std::max(top, p[i].center.y + p[i].size.y * 0.5f);
        std::snprintf(m, sizeof(m), "рост %.1f: макушка там, где заказано (%.3f)",
                      H, top);
        // Макушка на решётке вокселя модели — не дальше полувокселя
        // от заказанного роста.
        check(std::fabs(top - H) <= render::MODEL_VOXEL * 0.5f + 1e-4f, m);

        // ---- Ни одна часть не под землёй ----
        int sunk = 0;
        for (u8 i = 0; i < n; ++i)
            if (p[i].center.y + p[i].size.y * 0.5f < -1e-3f) ++sunk;
        std::snprintf(m, sizeof(m), "рост %.1f: ничего не закопано", H);
        check(sunk == 0, m);

        // ---- Тело без разрывов по вертикали ----
        //
        // Именно разрыв и был виден: голова сама по себе, тело само.
        // Берём туловище, голову и ноги — то, что образует силуэт, —
        // и требуем, чтобы их отрезки по Y смыкались.
        f32 torsoBottom = 0.f, torsoTop = 0.f, headBottom = 0.f, legTop = 0.f;
        bool haveTorso = false, haveHead = false, haveLeg = false;
        u8 w = 0;
        for (u8 i = 0; i < rig.count && w < n; ++i) {
            if (!rig.parts[i].visible) continue;
            const f32 b = p[w].center.y - p[w].size.y * 0.5f;
            const f32 t = p[w].center.y + p[w].size.y * 0.5f;
            switch (rig.parts[i].role) {
                case entity::PartRole::Torso:
                    torsoBottom = b; torsoTop = t; haveTorso = true; break;
                case entity::PartRole::Head:
                    headBottom = b; haveHead = true; break;
                case entity::PartRole::UpperLegFL:
                case entity::PartRole::UpperLegFR:
                    legTop = std::max(legTop, t); haveLeg = true; break;
                default: break;
            }
            ++w;
        }
        check(haveTorso && haveHead && haveLeg,
              "у двуногого есть торс, голова и ноги");
        if (haveTorso && haveHead) {
            std::snprintf(m, sizeof(m),
                          "рост %.1f: голова сидит на плечах, а не парит "
                          "(зазор %.3f)", H, headBottom - torsoTop);
            check(std::fabs(headBottom - torsoTop) < 1e-3f, m);
        }
        if (haveTorso && haveLeg) {
            std::snprintf(m, sizeof(m),
                          "рост %.1f: торс сидит на бёдрах (зазор %.3f)",
                          H, torsoBottom - legTop);
            check(std::fabs(torsoBottom - legTop) < 1e-3f, m);
        }

        // ---- Ноги шагают ВРАЩЕНИЕМ ----
        //
        // Проверка на ту самую ошибку: коробка не должна ехать
        // параллельно себе. При повороте в бедре ступня и опускается,
        // и уходит вперёд; при сдвиге — только уходит.
        {
            entity::Pose walk;
            anim::walkPose(rig, walk, 1.2f, 1.f);
            entity::ResolvedPart q[entity::MAX_PARTS];
            entity::resolve(rig, walk, glm::vec3(0.f), 0.f, q, entity::MAX_PARTS);
            int rotated = 0;
            u8 v = 0;
            for (u8 i = 0; i < rig.count && v < n; ++i) {
                if (!rig.parts[i].visible) continue;
                if (anim::isUpperLimb(rig.parts[i].role)) {
                    // Коробка бедра обязана быть ПОВЁРНУТА, а не
                    // просто переставлена.
                    const glm::vec3 down = q[v].rot * glm::vec3(0, -1, 0);
                    if (std::fabs(down.z) > 1e-3f) ++rotated;
                }
                ++v;
            }
            std::snprintf(m, sizeof(m), "рост %.1f: бедро поворачивается, "
                                        "а не сдвигается", H);
            check(rotated > 0, m);
        }
    }

    // Пропорции задаются долями роста, значит модель обязана
    // масштабироваться целиком, а не тянуться одними ногами.
    {
        entity::HumanoidSpec a; a.height = 1.5f;
        entity::HumanoidSpec b; b.height = 3.0f;
        const entity::Rig ra = entity::humanoidRig(a);
        const entity::Rig rb = entity::humanoidRig(b);
        check(ra.count == rb.count, "у высокого и низкого частей поровну");

        bool proportional = true;
        for (u8 i = 0; i < ra.count && i < rb.count; ++i) {
            // Каждая часть — целые воксели: удвоение сходится с
            // точностью до вокселя на удвоенной и вокселя на большой.
            const glm::vec3 sa = ra.parts[i].size * 2.f;
            const glm::vec3 sb = rb.parts[i].size;
            const glm::vec3 d = glm::abs(sa - sb);
            if (glm::max(d.x, glm::max(d.y, d.z)) > render::MODEL_VOXEL * 2.f + 1e-4f)
                proportional = false;
        }
        check(proportional, "вдвое выше — значит вдвое крупнее целиком");
    }
}

// ------------------------------------------------------------
// Нулевые дескрипторы Vulkan
//
// Драйвер их не проверяет: разыменовывает и роняет процесс внутри
// libvulkan, где от нашего кода не остаётся ни имени функции, ни
// строки. Ровно так игра падала при первом кадре — интерфейс дорастил
// свой буфер, передав нулевое физическое устройство.
// ------------------------------------------------------------
void testVulkanGuards() {
    group("vk: защита от нулевых дескрипторов");

    vk::Buffer buf;
    check(!buf.create(VK_NULL_HANDLE, VK_NULL_HANDLE, 1024,
                      vk::BufferUsage::Vertex, true),
          "буфер без устройства не создаётся");
    check(!buf.create((VkDevice)0x1, VK_NULL_HANDLE, 1024,
                      vk::BufferUsage::Vertex, true),
          "буфер без физического устройства не создаётся");
    check(!buf.create((VkDevice)0x1, (VkPhysicalDevice)0x2, 0,
                      vk::BufferUsage::Vertex, true),
          "буфер нулевого размера не создаётся");
    vk::Texture2D tex;
    check(!tex.create(VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, 0,
                      4, 4, VK_FORMAT_R8G8B8A8_UNORM, nullptr, 64,
                      VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, false),
          "текстура без устройства не создаётся");
    check(!tex.create((VkDevice)0x1, (VkPhysicalDevice)0x2, (VkQueue)0x3, 0,
                      0, 0, VK_FORMAT_R8G8B8A8_UNORM, nullptr, 0,
                      VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, false),
          "текстура нулевого размера не создаётся");
}

// ------------------------------------------------------------
// Цепочка показа не пересоздаётся тому же окну
//
// Android шлёт APP_CMD_WINDOW_RESIZED и APP_CMD_CONFIG_CHANGED и окну,
// которое не изменилось: на каждом запуске и после каждого возвращения
// (журнал Redmi Note 13, 5 октября 2026: «Swapchain пересоздан» с тем же
// 2400x1080). Пересборка стоит vkDeviceWaitIdle, цепочки, глубины и
// картинки сцены. Решает vk::swapchainFitsSurface: тот же размер и тот
// же поворот — цепочка годится; Wayland и поверхность без экрана
// размера не знают — там сравнивается окно.
// ------------------------------------------------------------
void testSwapchainFitsSurface() {
    group("vk: цепочка показа не пересоздаётся тому же окну");
    VkSurfaceCapabilitiesKHR caps{};
    caps.minImageExtent = { 1, 1 };
    caps.maxImageExtent = { 4096, 4096 };
    caps.currentTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    caps.currentExtent = { 2400, 1080 };
    const VkExtent2D swap{ 2400, 1080 };
    const auto ID = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;

    check(vk::swapchainFitsSurface(caps, { 2400, 1080 }, swap, ID),
          "тот же размер и поворот — цепочка годится");
    check(vk::swapchainFitsSurface(caps, { 0, 0 }, swap, ID),
          "поверхность знает свой размер — окно не спрашивается");
    caps.currentExtent = { 1080, 2400 };
    check(!vk::swapchainFitsSurface(caps, { 1080, 2400 }, swap, ID),
          "поворот на 90° — размер другой, пересоздать");
    caps.currentExtent = { 2400, 1080 };
    caps.currentTransform = VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR;
    check(!vk::swapchainFitsSurface(caps, { 2400, 1080 }, swap, ID),
          "поворот на 180° — размер тот же, поворот другой: пересоздать");
    check(vk::swapchainFitsSurface(caps, { 2400, 1080 }, swap,
                                   VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR),
          "цепочка уже под этот поворот — годится");
    caps.currentTransform = ID;
    caps.currentExtent = { 0, 0 };
    check(!vk::swapchainFitsSurface(caps, { 2400, 1080 }, swap, ID),
          "окно нулевого размера не годится ничему");

    // Wayland и поверхность без экрана: размер задаёт окно.
    caps.currentExtent = { UINT32_MAX, UINT32_MAX };
    check(vk::swapchainFitsSurface(caps, { 2400, 1080 }, swap, ID),
          "размер задаёт окно: окно то же — цепочка годится");
    check(!vk::swapchainFitsSurface(caps, { 1920, 1080 }, swap, ID),
          "окно стало другим — пересоздать");
    check(!vk::swapchainFitsSurface(caps, { 0, 0 }, swap, ID),
          "окна нет — пересоздать (и не сравнивать с нулём)");
    caps.maxImageExtent = { 2048, 1024 };
    check(vk::swapchainFitsSurface(caps, { 3000, 1500 }, { 2048, 1024 }, ID),
          "окно больше предела поверхности — сравнивается урезанное, как у цепочки");
}

// ------------------------------------------------------------
// Деструктор мира ждёт выполняющуюся задачу, сколько бы она ни шла
//
// Раньше он ждал счётчик задач не дольше пяти секунд и шёл дальше:
// задача длиннее переживала мир и писала в освобождённую память. Здесь
// задача источника идёт дольше этих пяти секунд, и мир обязан стоять,
// пока она не кончится. Дольше пяти секунд — нарочно: короче прошёл бы
// и прежний деструктор.
// ------------------------------------------------------------
namespace {
/// Источник, чья фоновая подготовка идёт, пока её не отпустят.
class HeldPrefetchSource final : public world::WorldSource {
public:
    /// 0 — задача не начата, 1 — идёт, 2 — отпущена, 3 — закончена.
    explicit HeldPrefetchSource(std::atomic<int>& stage) : stage_(&stage) {}
    u64 seed() const override { return 1; }
    void generate(world::Chunk&) const override {}
    i32 surfaceHeight(i32, i32) const override { return 0; }
    u16 boundaryBlock() const override { return 1; }
    void prefetch(const glm::vec3&, i32, std::vector<std::function<void()>>& tasks) override {
        if (asked_) return;
        asked_ = true;
        std::atomic<int>* s = stage_;
        tasks.push_back([s] {
            s->store(1);
            while (s->load() != 2) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            s->store(3);
        });
    }
private:
    std::atomic<int>* stage_;
    bool asked_ = false;
};
} // namespace

// ------------------------------------------------------------
// Дальность до 32 чанков: подгрузка не сверх потолка памяти.
//
// При дальности 32 круг — три с лишним тысячи чанков, а потолок мира
// по умолчанию вмещает около двух. Раньше подгрузка заводила чанки до
// края дальности, раз в две секунды потолок выгружал самые дальние, и
// подгрузка тут же заводила их снова — дальнее кольцо гонялось по
// кругу. Теперь радиус подгрузки — не больше круга, который вместе с
// гистерезисом влезает в потолок, а заводить сверх потолка подгрузка
// не станет и при нескольких участниках. Предел ползунка и потолок
// под него выводит из мини-замера первого запуска rangeVerdict.
// ------------------------------------------------------------
namespace {
class EmptySource final : public world::WorldSource {
public:
    u64 seed() const override { return 7; }
    void generate(world::Chunk&) const override {}
    i32 surfaceHeight(i32, i32) const override { return 0; }
    u16 boundaryBlock() const override { return 1; }
};
} // namespace

void testViewRangeWithinMemory() {
    group("мир: дальность до 32 — подгрузка не сверх потолка памяти");
    using world::VoxelWorld;
    char m[200];

    // ---- Круг: то же правило, что обход подгрузки ----
    bool same = true;
    for (i32 r = 0; r <= 40; ++r) {
        usize n = 0;
        for (i32 dz = -r; dz <= r; ++dz)
            for (i32 dx = -r; dx <= r; ++dx)
                if (dx * dx + dz * dz <= r * r) ++n;
        if (VoxelWorld::circleChunks(r) != n) same = false;
    }
    check(same && VoxelWorld::circleChunks(1) == 5 && VoxelWorld::circleChunks(2) == 13,
          "число чанков круга совпадает с перебором до радиуса 40");
    std::snprintf(m, sizeof(m), "круг 32 — %zu чанков, с гистерезисом %zu",
                  VoxelWorld::circleChunks(32), VoxelWorld::circleChunks(34));
    check(VoxelWorld::circleChunks(32) > 3000, m);

    // ---- Радиус по вместимости: вместе с гистерезисом влезает ----
    bool fits = true;
    for (usize cap : { 100u, 500u, 2000u, 4000u, 20000u }) {
        const i32 r = VoxelWorld::radiusForCapacity(cap);
        if (VoxelWorld::circleChunks(r + VoxelWorld::UNLOAD_MARGIN) > cap ||
            VoxelWorld::circleChunks(r + 1 + VoxelWorld::UNLOAD_MARGIN) <= cap) fits = false;
    }
    check(fits, "радиус — наибольший, чей круг с гистерезисом влезает во вместимость");

    // ---- Радиус подгрузки: дальность, но не шире потолка ----
    {
        VoxelWorld w(std::make_unique<EmptySource>(), 32);
        // Воксели — палитрой по слоям (ROADMAP «Глубокая оптимизация
        // памяти»): потолок по умолчанию держит круг 32 целиком, а
        // сырыми u16 не держал.
        const i32 r = w.streamRadius();
        std::snprintf(m, sizeof(m), "дальность 32 при потолке 512 МБ — подгрузка до %d", r);
        check(r == 32, m);
        w.setMemoryBudget(64ull * 1024 * 1024);
        const i32 tight = w.streamRadius();
        std::snprintf(m, sizeof(m), "при потолке 64 МБ — подгрузка до %d, не шире потолка", tight);
        check(tight < 32 && tight == VoxelWorld::radiusForCapacity(w.chunkCapacity()), m);
        w.setMemoryBudget(VoxelWorld::circleChunks(34) * VoxelWorld::CHUNK_BYTES);
        check(w.streamRadius() == 32, "потолок под круг 34 держит дальность 32 целиком");
        w.setViewDistance(9);
        check(w.streamRadius() == 9, "меньшую дальность потолок не трогает");
        check(!w.cappedLastUpdate(), "пока не грузили — в потолок не упирались");
    }

    // ---- Сверх потолка не заводится и при нескольких участниках ----
    const bool ownJobs = !jobs::gJobs.running();
    if (ownJobs) jobs::gJobs.start(2);
    {
        VoxelWorld w(std::make_unique<EmptySource>(), 8);
        const usize cap = 50;
        w.setMemoryBudget(cap * VoxelWorld::CHUNK_BYTES);
        const glm::vec3 centers[] = { { 0.f, 0.f, 0.f }, { 640.f, 0.f, 0.f },
                                      { 0.f, 0.f, 640.f }, { 640.f, 0.f, 640.f } };
        usize peak = 0;
        for (int i = 0; i < 60; ++i) {
            w.update(std::span<const glm::vec3>(centers, 4));
            peak = std::max(peak, w.loadedChunks());
        }
        std::snprintf(m, sizeof(m), "четыре участника, вместимость %zu: пик %zu", cap, peak);
        check(peak <= cap && peak >= cap - 4, m);
        check(w.cappedLastUpdate(), "и мир говорит, что упёрся в потолок — пора выгружать");
        check(w.collectOverBudget(std::span<const glm::vec3>(centers, 4)).empty(),
              "выгружать по потолку нечего — его не превышали");
        // Выгрузка — по тому же радиусу подгрузки с гистерезисом.
        const auto far = w.collectUnloadCandidates(centers[0]);
        bool beyond = !far.empty();
        const i64 R = w.streamRadius() + VoxelWorld::UNLOAD_MARGIN;
        for (const auto& c : far)
            if ((i64)c.x * c.x + (i64)c.z * c.z <= R * R) beyond = false;
        check(beyond, "выгрузка меряет от радиуса подгрузки, а не от дальности");
    }
    if (ownJobs) jobs::gJobs.stop();

    // ---- Предел по замеру ----
    {
        const world::RangeVerdict none = world::rangeVerdict(world::RangeProbe{}, 12, 32, 64);
        check(none.limit == 12 && none.byMemory == 0 && none.byLoad == 0,
              "замер ничего не узнал — прежние 12");
        check(none.worldBudget == VoxelWorld::DEFAULT_MEMORY_BUDGET,
              "и потолок мира прежний");

        world::RangeProbe big;
        big.chunkMs = 6.0; big.workers = 7; big.meshBytes = 150.0 * 1024.0;
        big.availBytes = 8ll << 30; big.totalBytes = 16ll << 30;
        const world::RangeVerdict vb = world::rangeVerdict(big, 12, 32, 64);
        std::snprintf(m, sizeof(m), "сильный компьютер — 32 (память %d, подгрузка %d)",
                      vb.byMemory, vb.byLoad);
        check(vb.limit == 32, m);
        check(VoxelWorld::radiusForCapacity(vb.worldBudget / VoxelWorld::CHUNK_BYTES) >= 32,
              "потолок мира держит круг предела");

        world::RangeProbe phone = big;
        phone.availBytes = 1ll << 30; phone.totalBytes = 3ll << 30;
        const world::RangeVerdict vp = world::rangeVerdict(phone, 12, 32, 64);
        std::snprintf(m, sizeof(m), "1 ГБ доступно из 3 — предел %d по памяти", vp.limit);
        check(vp.limit < 32 && vp.limit >= 12 && vp.limit == vp.byMemory, m);
        const f64 perChunk = (f64)VoxelWorld::CHUNK_BYTES + phone.meshBytes;
        const f64 allow = std::min(0.5 * (f64)phone.availBytes, 0.3 * (f64)phone.totalBytes);
        check((f64)VoxelWorld::circleChunks(vp.limit + VoxelWorld::UNLOAD_MARGIN) * perChunk <= allow &&
              (f64)VoxelWorld::circleChunks(vp.limit + 1 + VoxelWorld::UNLOAD_MARGIN) * perChunk > allow,
              "воксели и меши круга с гистерезисом — в доле памяти, шаг дальше — уже нет");

        world::RangeProbe slow = big;
        slow.chunkMs = 100.0; slow.workers = 2;
        const world::RangeVerdict vs = world::rangeVerdict(slow, 12, 32, 64);
        std::snprintf(m, sizeof(m), "медленная подгрузка — предел %d (по подгрузке %d)",
                      vs.limit, vs.byLoad);
        check(vs.limit < 32 && vs.limit == std::max(12, vs.byLoad) &&
              (f64)VoxelWorld::circleChunks(vs.byLoad) * slow.chunkMs <=
                  world::RANGE_FILL_SEC * 1000.0 * slow.workers, m);

        world::RangeProbe more = phone;
        more.availBytes = 2ll << 30;
        check(world::rangeVerdict(more, 12, 32, 64).limit >= vp.limit,
              "больше памяти — предел не меньше");
        world::RangeProbe noMesh = phone;
        noMesh.meshBytes = -1.0;
        check(world::rangeVerdict(noMesh, 12, 32, 64).byMemory <= vp.byMemory,
              "меш не измерен — считается не меньше вокселей, предел не выше");

        // Предел только по памяти: подгрузка не в счёт, память — да.
        check(none.farLimit == none.limit && none.farBudget == none.worldBudget,
              "память неизвестна — дальше обычного предела ничего");
        std::snprintf(m, sizeof(m), "медленная подгрузка, 8 ГБ — по памяти %d, обычный %d",
                      vs.farLimit, vs.limit);
        check(vs.farLimit > 32 && vs.farLimit <= 64 && vs.farLimit > vs.limit, m);
        check(VoxelWorld::radiusForCapacity(vs.farBudget / VoxelWorld::CHUNK_BYTES) >= vs.farLimit,
              "потолок мира держит круг предела по памяти");
        check(vp.farLimit == vp.limit && vp.farBudget == vp.worldBudget,
              "телефон упёрся в память — и по памяти дальше нельзя");
        check(world::rangeVerdict(big, 12, 32, 32).farLimit == 32,
              "farCeil = ceil — дальше ceil не идёт");
    }

    // ---- Дальняя плоскость камеры — за кругом подгрузки ----
    //
    // Постоянные 512 блоков отсекали мир дальше 16 чанков: он был
    // загружен, туман ещё не скрыл его, а кадр обрывался.
    {
        check(render::Camera::farPlaneFor(7) == render::Camera::FAR_PLANE_MIN,
              "ближняя дальность — плоскость прежняя, 512 блоков");
        // Камера — где угодно в своём чанке, чанк круга — любой: самый
        // дальний угол чанка на краю круга обязан быть ближе плоскости.
        bool covers = true;
        for (i32 r = 1; r <= 64 && covers; ++r) {
            const f32 plane = render::Camera::farPlaneFor(r);
            for (i32 dz = -r; dz <= r; ++dz)
                for (i32 dx = -r; dx <= r; ++dx) {
                    if (dx * dx + dz * dz > r * r) continue;
                    const f32 ax = (f32)(std::abs(dx) + 1), az = (f32)(std::abs(dz) + 1);
                    if (std::sqrt(ax * ax + az * az) * (f32)world::CHUNK_SIZE > plane) covers = false;
                }
        }
        check(covers, "дальний угол любого чанка круга подгрузки — ближе дальней плоскости");
        render::Camera cam;
        math::AABB box;
        const glm::vec3 at = cam.position() + cam.forward() * 900.f;
        box.expand(at - glm::vec3(1.f));
        box.expand(at + glm::vec3(1.f));
        const bool cutBefore = !cam.frustum().intersectsAABB(box);
        cam.setFarPlane(render::Camera::farPlaneFor(32));
        check(cutBefore && cam.frustum().intersectsAABB(box),
              "дальность 32: блок в 900 блоках прямо по взгляду — в кадре");
    }
}

void testWorldWaitsRunningTask() {
    group("мир: деструктор ждёт выполняющуюся задачу");

    jobs::gJobs.start(2);
    std::atomic<int> stage{0};
    auto w = std::make_unique<world::VoxelWorld>(
        std::make_unique<HeldPrefetchSource>(stage), 1);
    w->update(glm::vec3(0.f));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (stage.load() == 0 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    check(stage.load() == 1, "задача источника пошла");

    std::atomic<bool> destroyed{false};
    std::thread killer([&] { w.reset(); destroyed.store(true); });
    std::this_thread::sleep_for(std::chrono::milliseconds(5500));
    check(!destroyed.load(), "через 5,5 с задача ещё идёт — и мир ещё стоит");
    stage.store(2);
    killer.join();
    check(destroyed.load() && stage.load() == 3, "мир разрушен после конца задачи");
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Воксели чанка по слоям — палитрой (ROADMAP «Глубокая оптимизация
// памяти»): то же, что сырой массив, при любых записях, и в самом
// узком формате после сжатия.
// ------------------------------------------------------------
void testVoxelLayers() {
    group("мир: воксели чанка по слоям — палитра вместо сырых u16");
    using world::VoxelLayers;
    char m[200];
    std::vector<u16> raw((usize)VoxelLayers::VOLUME, 0);
    VoxelLayers v;
    check(v.heapBytes() == 0 && v.get(12345) == 0 && v.bitsOf(0) == 0,
          "новый — весь воздух, без кучи");

    // Случайные записи: от двух блоков в слое до трёхсот — через все
    // форматы, вплоть до сырых u16; каждое чтение — как у массива.
    u64 st = 0x9E3779B97F4A7C15ull;
    auto rnd = [&]() { st ^= st << 13; st ^= st >> 7; st ^= st << 17; return st; };
    bool same = true;
    for (int round = 0; round < 60000; ++round) {
        const i32 y = (i32)(rnd() % 6);                      // шесть слоёв — плотно
        const i32 i = y * VoxelLayers::LAYER + (i32)(rnd() % VoxelLayers::LAYER);
        const u16 kinds = y == 5 ? 300 : (u16)(2u << y);     // 2, 4, 8, 16, 32 и 300 блоков
        const u16 id = (u16)(rnd() % kinds);
        v.set(i, id);
        raw[(usize)i] = id;
        if (v.get(i) != id) same = false;
        const i32 j = (i32)(rnd() % (6 * VoxelLayers::LAYER));
        if (v.get(j) != raw[(usize)j]) same = false;
    }
    check(same, "60000 случайных записей — каждое чтение как у сырого массива");
    std::snprintf(m, sizeof(m), "форматы слоёв 0–5: %u %u %u %u %u %u бит",
                  v.bitsOf(0), v.bitsOf(1), v.bitsOf(2), v.bitsOf(3), v.bitsOf(4), v.bitsOf(5));
    check(v.bitsOf(0) == 1 && v.bitsOf(1) == 2 && v.bitsOf(2) == 4 && v.bitsOf(3) == 4 &&
          v.bitsOf(4) == 8 && v.bitsOf(5) == 16, m);

    std::vector<u16> back((usize)VoxelLayers::VOLUME);
    v.unpack(back.data());
    check(back == raw, "развёрнутое — тот же массив");

    // Сжатие: блок, ушедший из слоя, уходит и из палитры.
    for (i32 i = 0; i < VoxelLayers::LAYER; ++i) {
        const u16 id = i < 3 ? (u16)(i + 1) : (u16)0;          // в слое 4 блока: 0, 1, 2, 3
        v.set(4 * VoxelLayers::LAYER + i, id);
        raw[(usize)(4 * VoxelLayers::LAYER + i)] = id;
    }
    v.compact();
    v.unpack(back.data());
    check(back == raw && v.bitsOf(4) == 2 && v.paletteSize(4) == 4,
          "compact сужает слой до своих блоков: было 8 бит, стало 2");

    // assign — самый узкий формат каждого слоя.
    std::vector<u16> layered((usize)VoxelLayers::VOLUME, 0);
    for (i32 y = 0; y < VoxelLayers::HEIGHT; ++y) {
        const u32 kinds = y < 40 ? 1u : y < 60 ? 3u : y < 70 ? 9u : y < 72 ? 200u : y < 73 ? 400u : 1u;
        for (i32 i = 0; i < VoxelLayers::LAYER; ++i)
            layered[(usize)(y * VoxelLayers::LAYER + i)] =
                kinds == 1 ? (u16)(y < 40 ? 1 : 0) : (u16)(((u32)i * 7u + (u32)y) % kinds + 1u);
    }
    VoxelLayers w;
    w.assign(layered.data());
    std::vector<u16> wb((usize)VoxelLayers::VOLUME);
    w.unpack(wb.data());
    check(wb == layered, "сжатое и развёрнутое — тот же массив");
    check(w.bitsOf(0) == 0 && w.bitsOf(39) == 0 && w.bitsOf(50) == 2 && w.bitsOf(65) == 4 &&
          w.bitsOf(71) == 8 && w.bitsOf(72) == 16 && w.bitsOf(100) == 0,
          "каждый слой — в самом узком формате: один блок, 2, 4, 8 бит, сырые u16");
    std::snprintf(m, sizeof(m), "в куче %zu байт против %zu у сырого массива",
                  w.heapBytes(), (usize)VoxelLayers::VOLUME * sizeof(u16));
    check(w.heapBytes() < (usize)VoxelLayers::VOLUME * sizeof(u16) / 4, m);
    w.clear(5);
    check(w.heapBytes() == 0 && w.get(777) == 5, "clear — один блок, куча отпущена");

    // Чанк: генерация пишет черновик, pack сжимает его в слои.
    {
        auto c = std::make_unique<world::Chunk>();
        world::Chunk::Draft& d = c->draft();
        check(c->hasDraft() && d[999] == world::AIR, "черновик нового чанка — воздух");
        for (i32 y = 0; y < 50; ++y)
            for (i32 z = 0; z < world::CHUNK_SIZE; ++z)
                for (i32 x = 0; x < world::CHUNK_SIZE; ++x)
                    d[(usize)world::chunkIndex(x, y, z)] = y < 45 ? 1 : (u16)((x + z) % 3 + 1);
        const usize draftBytes = c->voxelBytes();
        c->pack();
        check(!c->hasDraft() && c->at(3, 10, 4) == 1 && c->at(5, 47, 6) == (u16)((5 + 6) % 3 + 1) &&
              c->at(5, 90, 6) == world::AIR,
              "после pack чтение — из слоёв, те же блоки");
        std::snprintf(m, sizeof(m), "память вокселей чанка: черновик %zu байт, слои %zu байт",
                      draftBytes, c->voxelBytes());
        check(c->voxelBytes() * 8 < draftBytes, m);
        c->setUnlocked(7, 100, 7, 3);
        std::vector<u16> all((usize)world::CHUNK_VOL);
        c->copyVoxels(all.data());
        check(c->at(7, 100, 7) == 3 && all[(usize)world::chunkIndex(7, 100, 7)] == 3,
              "запись после сжатия — в слой, и copyVoxels её видит");
    }
}

// ------------------------------------------------------------
// Запас освобождённых чанков
//
// Новый чанк дорог первым касанием страниц, и мир при движении
// заводит и отпускает их по восьми за кадр (A5). Отпущенный чанк
// возвращается в запас сам и выдаётся следующим — той же памятью, но
// чистым: прежний чанк не должен просочиться ни одним полем.
// ------------------------------------------------------------
void testChunkPool() {
    group("мир: запас освобождённых чанков");

    auto pool = std::make_shared<world::ChunkPool>();
    const world::Chunk* first = nullptr;
    {
        auto c = world::ChunkPool::take(pool);
        first = c.get();
        c->coord = { 3, 0, -4 };
        c->draft()[123] = 7;
        c->surfaceY[5] = 40;
        c->waterFlow[6] = 2;
        c->seaLevel = 12;
        c->flora.emplace_back();
        c->generated.store(true);
        c->removed.store(true);
        c->queuedForUpload.store(true);
        c->version.store(9);
        c->meshSeq.store(4);
        c->requestedAt = 5.0;
        c->shownOnce = true;
        check(pool->size() == 0, "взятый чанк в запасе не числится");
    }
    check(pool->size() == 1, "отпущенный чанк вернулся в запас");
    {
        auto c = world::ChunkPool::take(pool);
        check(c.get() == first, "следующий чанк — из запаса, та же память");
        const bool clean =
            c->coord == glm::ivec3(0) && c->atIndex(123) == 0 && c->surfaceY[5] == 0 &&
            c->waterFlow[6] == 0 && c->seaLevel == world::Chunk::NO_SEA && c->flora.empty() &&
            !c->generated.load() && !c->removed.load() && !c->queuedForUpload.load() &&
            c->version.load() == 0 && c->meshSeq.load() == 0 && c->requestedAt < 0.0 &&
            !c->shownOnce;
        check(clean, "и чистый, как новый: ни одно поле прежнего не осталось");
    }

    {
        std::vector<std::shared_ptr<world::Chunk>> many;
        for (usize i = 0; i < world::ChunkPool::CAPACITY + 8; ++i)
            many.push_back(world::ChunkPool::take(pool));
        many.clear();
        check(pool->size() == world::ChunkPool::CAPACITY,
              "запас не больше CAPACITY — лишние отданы системе");
    }
    {
        auto c = world::ChunkPool::take(pool);
        pool.reset();
        c.reset();
        check(true, "чанк, переживший владельца запаса, отпускается без падения");
    }

    // Мир берёт новые чанки из запаса, а выгруженные возвращаются туда.
    jobs::gJobs.start(2);
    {
        std::atomic<int> stage{ 2 };
        world::VoxelWorld w(std::make_unique<HeldPrefetchSource>(stage), 2);
        auto settle = [&] { (void)settleJobs(w); };
        std::vector<world::ChunkCoord> coords;
        for (i32 x = 0; x < 6; ++x) {
            w.getChunk(x, 0);
            coords.push_back({ x, 0 });
        }
        settle();
        check(w.pooledChunks() == 0, "до выгрузки запас пуст");
        w.removeChunks(coords);
        settle();
        (void)w.pollMeshesReady();
        // Задача отпускает чанк чуть позже, чем снимает счётчик.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (w.pooledChunks() < coords.size() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        check(w.pooledChunks() == coords.size(), "выгруженные чанки вернулись в запас");
        w.getChunk(100, 100);
        check(w.pooledChunks() == coords.size() - 1, "новый чанк мира взят из запаса");
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Выбор видеокарты
//
// На компьютере их бывает две: встроенная в процессор и дискретная.
// Играть надо на дискретной. Прежний вес — «+1000 дискретной плюс
// наибольший размер картинки», а размеры у производителей — 16384 и
// 32768: разница больше тысячи, и встроенная с 32768 обошла бы
// дискретную с 16384. У обычных пар выбор был верным по совпадению.
// ------------------------------------------------------------
void testDeviceChoice() {
    group("vk: выбор видеокарты");
    using vk::deviceScore;
    check(deviceScore(VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, 16384) >
          deviceScore(VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU, 32768),
          "дискретная с 16384 сильнее встроенной с 32768");
    check(deviceScore(VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU, 4096) >
          deviceScore(VK_PHYSICAL_DEVICE_TYPE_CPU, 65536),
          "встроенная сильнее процессора (lavapipe)");
    check(deviceScore(VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU, 4096) >
          deviceScore(VK_PHYSICAL_DEVICE_TYPE_CPU, 65536) &&
          deviceScore(VK_PHYSICAL_DEVICE_TYPE_CPU, 4096) >
          deviceScore(VK_PHYSICAL_DEVICE_TYPE_OTHER, 65536),
          "виртуальная, потом процессор, потом прочее");
    check(deviceScore(VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, 32768) >
          deviceScore(VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, 16384),
          "между двумя дискретными решает размер картинки");
    check(deviceScore(VK_PHYSICAL_DEVICE_TYPE_OTHER, 0) >= 0,
          "любое подходящее устройство лучше, чем никакого (вес не меньше нуля)");
}

// ------------------------------------------------------------
// Компьютер игрока (WINDOWS_PRODUCT_AUDIT.md, Н9, Н10): отключившийся
// геймпад отпускает всё, что держал, а окно встаёт в рабочую область
// экрана. Логика — platform/desktop_input.h, без SDL; цикл SDL её только
// зовёт (проводку сверяет проверка ниже по исходнику).
// ------------------------------------------------------------
void testDesktopPadAndWindow() {
    group("геймпад: кнопки и курки состоянием, отключение отпускает всё; окно — в рабочей области");
    using platform::Key;
    // Смены, которые дошли бы до приложения (App::onKey).
    std::vector<std::pair<Key, bool>> ev;
    const auto emit = [&](Key k, bool down) { ev.emplace_back(k, down); };
    const auto got = [&](Key k, bool down) {
        return std::find(ev.begin(), ev.end(), std::make_pair(k, down)) != ev.end();
    };
    platform::PadState st;
    st.pad = { 0.9f, -0.4f, 0.3f, 0.f };
    st.buttons.button(Key::PadA, true, emit);
    st.buttons.button(Key::PadThumbL, true, emit);
    ev.clear();
    st.buttons.trigger(false, 0.8f, emit);
    check(ev.size() == 1 && got(Key::PadR2, true) && st.buttons.down(Key::PadR2),
          "правый курок выжат — нажат, одним событием");
    ev.clear();
    st.buttons.trigger(false, 0.9f, emit);
    st.buttons.trigger(false, 0.45f, emit);
    check(ev.empty() && st.buttons.down(Key::PadR2),
          "выжат дальше и чуть отпущен (выше порога отпускания) — не новое нажатие и не отпускание");
    st.buttons.trigger(false, 0.2f, emit);
    st.buttons.trigger(false, 0.45f, emit);
    check(ev.size() == 1 && got(Key::PadR2, false) && !st.buttons.down(Key::PadR2),
          "отпущен ниже порога — одно отпускание; до порога нажатия снова не нажат");
    st.buttons.trigger(false, 0.8f, emit);
    check(st.key(platform::KeyCode::W, true), "W — клавиша стика");
    ev.clear();
    st.padRemoved([&](Key k, bool down) { emit(k, down); });
    check(ev.size() == 3 && got(Key::PadA, false) && got(Key::PadThumbL, false) &&
              got(Key::PadR2, false),
          "отключение отпускает нажатые кнопки и курок — и только их");
    check(st.buttons.held() == 0, "курки и кнопки — отпущены");
    const platform::PadAxes left = st.sum();
    check(st.pad.lx == 0.f && st.pad.ly == 0.f && st.pad.rx == 0.f && st.pad.ry == 0.f &&
              left.ly == -1.f && left.lx == 0.f,
          "оси геймпада — в ноль, клавиатура (W) — на месте");
    st.buttons.button(Key::PadB, true, emit);
    st.buttons.button(Key::PadB, false, emit);
    ev.clear();
    st.padRemoved(emit);
    check(ev.empty(), "отпущенное раньше второй раз не отпускается");

    // Android: у курка бывают и кнопка, и ось разом; крестовина — оси HAT.
    platform::PadButtons pb;
    ev.clear();
    pb.button(Key::PadL2, true, emit);
    pb.trigger(true, 0.9f, emit);
    pb.button(Key::PadL2, false, emit);
    check(ev.size() == 1 && got(Key::PadL2, true),
          "курок кнопкой и осью — одно нажатие; кнопку отпустили, ось держит — не отпущен");
    pb.trigger(true, 0.f, emit);
    check(ev.size() == 2 && got(Key::PadL2, false), "ось отпустили — теперь отпущен, один раз");
    ev.clear();
    pb.hat(0.f, -1.f, emit);
    pb.hat(1.f, -1.f, emit);
    check(ev.size() == 2 && got(Key::PadUp, true) && got(Key::PadRight, true),
          "крестовина осями: вверх, затем вверх-вправо — два нажатия");
    ev.clear();
    pb.hat(1.f, 0.f, emit);
    check(ev.size() == 1 && got(Key::PadUp, false) && pb.down(Key::PadRight),
          "вверх отпустили — отпущено только «вверх»");
    pb.button(Key::PadRight, true, emit);
    pb.hat(0.f, 0.f, emit);
    check(pb.down(Key::PadRight), "крестовина и кнопкой DPAD — держит, пока держит кнопка");
    ev.clear();
    pb.removed(emit);
    check(ev.size() == 1 && got(Key::PadRight, false) && pb.held() == 0,
          "отключение отпускает и нажатое осью");

    using platform::fitWindow;
    // Ноутбук 1366×768: рабочая область без панели задач 1366×728,
    // рамка Windows 16×39.
    platform::WindowFit f = fitWindow(1280, 720, 1366, 728, 16, 39,
                                      platform::MIN_WINDOW_W, platform::MIN_WINDOW_H);
    check(f.w == 1280 && f.h == 689, "1280×720 на 1366×768 — ниже на рамку и панель задач");
    f = fitWindow(2560, 1440, 1920, 1040, 16, 39, platform::MIN_WINDOW_W, platform::MIN_WINDOW_H);
    check(f.w == 1904 && f.h == 1001, "окно с монитора 1440p на 1080p — во всю рабочую область");
    f = fitWindow(1280, 720, 2560, 1400, 16, 39, platform::MIN_WINDOW_W, platform::MIN_WINDOW_H);
    check(f.w == 1280 && f.h == 720, "влезает — не трогается");
    f = fitWindow(300, 200, 0, 0, 0, 0, platform::MIN_WINDOW_W, platform::MIN_WINDOW_H);
    check(f.w == platform::MIN_WINDOW_W && f.h == platform::MIN_WINDOW_H,
          "экран неизвестен — только наименьший размер");

    const std::string sdl = readSource("app/src/main/cpp/src/platform/sdl/sdl_platform.cpp");
    check(sdl.find("case SDL_EVENT_GAMEPAD_REMOVED:") != std::string::npos &&
              sdl.find("SDL_CloseGamepad(") != std::string::npos &&
              sdl.find("sticks.padRemoved(") != std::string::npos,
          "цикл SDL закрывает отключённый геймпад и отпускает нажатое");
    check(sdl.find("sticks.buttons.button(") != std::string::npos &&
              sdl.find("sticks.buttons.trigger(") != std::string::npos,
          "кнопки и курки SDL — через PadButtons");
    // Android (3.5.6): проводка цикла — по исходнику, логика — выше.
    const std::string droid = readSource("app/src/main/cpp/src/platform/android/android_runner.cpp");
    check(droid.find("AKeyEvent_getRepeatCount(e) > 0) return 1") != std::string::npos,
          "Android: повтор удержанной кнопки отбрасывается — сумка не мигает, A в меню не жмёт снова");
    check(droid.find("gPadButtons.hat(padAxis(e, AMOTION_EVENT_AXIS_HAT_X)") != std::string::npos &&
              droid.find("AMOTION_EVENT_AXIS_LTRIGGER") != std::string::npos &&
              droid.find("AMOTION_EVENT_AXIS_BRAKE") != std::string::npos &&
              droid.find("AMOTION_EVENT_AXIS_GAS") != std::string::npos,
          "Android: крестовина осями HAT и курки осями доходят кнопками");
    check(droid.find("gPadRemoved.exchange(0) > 0") != std::string::npos &&
              droid.find("gPadButtons.removed(") != std::string::npos &&
              droid.find("a.onPadRemoved();") != std::string::npos &&
              droid.find("Java_voxel_engine_EngineActivity_nativePadRemoved") != std::string::npos,
          "Android: отключение геймпада отпускает нажатое и стики, игре — onPadRemoved");
    check(sdl.find("if (a.acceptsInput()) a.onPadRemoved();") != std::string::npos,
          "SDL: отключение геймпада — игре onPadRemoved");
    const std::string act = readSource(
        "app/src/main/cpp/src/platform/android/java/voxel/engine/EngineActivity.java");
    check(act.find("registerInputDeviceListener(") != std::string::npos &&
              act.find("unregisterInputDeviceListener(") != std::string::npos &&
              act.find("if (pads.remove(deviceId)) nativePadRemoved();") != std::string::npos &&
              act.find("InputDevice.SOURCE_GAMEPAD") != std::string::npos,
          "Android: активность слушает отключение — и только геймпадов, не клавиатуры и гарнитуры");
    // GAPANDROID-001: свайп от бокового края при жестовой навигации —
    // «Назад» системы, а у краёв джойстик и кнопки. Нижняя часть обеих
    // полос жестов — игре; ширина полос — из отступов окна, не числом.
    check(act.find("insets.getSystemGestureInsets()") != std::string::npos &&
              act.find("v.setSystemGestureExclusionRects(rects)") != std::string::npos &&
              act.find("EDGE_EXCLUSION_DP = 200") != std::string::npos &&
              act.find("addOnLayoutChangeListener(") != std::string::npos,
          "Android: нижние части боковых полос жестов отданы игре — свайп у джойстика и кнопок не «Назад»");
    check(sdl.find("SDL_SetWindowMinimumSize(w, MIN_WINDOW_W, MIN_WINDOW_H)") != std::string::npos &&
              sdl.find("SDL_GetDisplayUsableBounds") != std::string::npos &&
              sdl.find("fitWindow(") != std::string::npos,
          "окно — не меньше наименьшего и не больше рабочей области");
    check(sdl.find("SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, \"0\")") != std::string::npos &&
              sdl.find("e.button.which == SDL_TOUCH_MOUSEID") != std::string::npos &&
              sdl.find("e.motion.which == SDL_TOUCH_MOUSEID") != std::string::npos,
          "касание на сенсорном экране — пальцем, без второй мыши");
    check(sdl.find("case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:") != std::string::npos,
          "смена масштаба монитора доходит до приложения");
}

// ------------------------------------------------------------
// Одна копия игры на компьютере (WINDOWS_PRODUCT_AUDIT.md, Н15): две
// писали бы одни настройки и сохранения. Замок — файл, занятый до конца
// процесса; второе открытие, и в этом же процессе, его не берёт. На
// Windows то же проверяет tools/windows/wincheck.cpp под Wine.
// ------------------------------------------------------------
void testSingleInstanceLock() {
    group("компьютер: одна копия — замок каталога данных");
    ::mkdir("build", 0777);
    ::mkdir("build/hostcheck", 0777);
    const std::string lock = "build/hostcheck/instance-probe.lock";
    std::remove(lock.c_str());
    check(sys::holdExclusive(lock.c_str()) == sys::Hold::Held, "первая копия берёт замок");
    check(sys::holdExclusive(lock.c_str()) == sys::Hold::Busy, "вторая — видит, что он занят");
    check(sys::holdExclusive("build/hostcheck/нет-каталога/x.lock") == sys::Hold::Failed,
          "файла не открыть — не «занято», а «не вышло»: играть это не мешает");
    const std::string sdl = readSource("app/src/main/cpp/src/platform/sdl/sdl_platform.cpp");
    const usize at = sdl.find("sys::holdExclusive(lock.c_str())");
    check(at != std::string::npos && at < sdl.find("SDL_CreateWindow"),
          "платформа берёт замок до окна: вторая копия окна не открывает");
}

// ------------------------------------------------------------
// Формат цепочки показа — явно (WINDOWS_PRODUCT_AUDIT.md, Н8): шейдеры
// пишут цвет уже в гамме sRGB, и формат *_SRGB закодировал бы её второй
// раз (блёклая картинка), а HDR — пересветил бы. Прежде за
// R8G8B8A8_UNORM шёл первый в списке. Списки — как их отдают драйверы.
// ------------------------------------------------------------
void testSurfaceFormatChoice() {
    group("vk: формат цепочки показа — UNORM в SRGB_NONLINEAR, не первый попавшийся");
    using vk::chooseSurfaceFormat;
    constexpr VkColorSpaceKHR NL = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    auto pick = [](std::initializer_list<VkSurfaceFormatKHR> l) {
        return chooseSurfaceFormat(l.begin(), (u32)l.size());
    };
    auto is = [](VkSurfaceFormatKHR f, VkFormat want) {
        return f.format == want && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    };
    check(is(pick({ { VK_FORMAT_R8G8B8A8_UNORM, NL }, { VK_FORMAT_R8G8B8A8_SRGB, NL },
                    { VK_FORMAT_R5G6B5_UNORM_PACK16, NL } }), VK_FORMAT_R8G8B8A8_UNORM),
          "телефон: R8G8B8A8_UNORM, как прежде");
    check(is(pick({ { VK_FORMAT_B8G8R8A8_SRGB, NL }, { VK_FORMAT_B8G8R8A8_UNORM, NL } }),
             VK_FORMAT_B8G8R8A8_UNORM),
          "SRGB первым (Intel, lavapipe) — берётся UNORM, а не первый");
    check(is(pick({ { VK_FORMAT_B8G8R8A8_UNORM, NL }, { VK_FORMAT_B8G8R8A8_SRGB, NL },
                    { VK_FORMAT_A2B10G10R10_UNORM_PACK32, NL } }), VK_FORMAT_B8G8R8A8_UNORM),
          "NVIDIA под Windows: порядка RGBA нет — B8G8R8A8_UNORM");
    check(is(pick({ { VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT },
                    { VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT },
                    { VK_FORMAT_B8G8R8A8_UNORM, NL } }), VK_FORMAT_B8G8R8A8_UNORM),
          "монитор HDR первым в списке — всё равно sRGB");
    check(is(pick({ { VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_DISPLAY_P3_NONLINEAR_EXT },
                    { VK_FORMAT_A2B10G10R10_UNORM_PACK32, NL } }),
             VK_FORMAT_A2B10G10R10_UNORM_PACK32),
          "восьмибитного в sRGB нет — десятибитный UNORM в sRGB, а не чужое пространство");
    check(is(pick({ { VK_FORMAT_R5G6B5_UNORM_PACK16, NL }, { VK_FORMAT_B8G8R8A8_SRGB, NL },
                    { VK_FORMAT_A2B10G10R10_UNORM_PACK32, NL } }),
             VK_FORMAT_A2B10G10R10_UNORM_PACK32),
          "16-битный 565 первым — берётся десятибитный, а не он");
    check(is(pick({ { VK_FORMAT_UNDEFINED, NL } }), VK_FORMAT_R8G8B8A8_UNORM),
          "UNDEFINED одним элементом — «любой»: R8G8B8A8_UNORM");
    const VkSurfaceFormatKHR odd = pick({ { VK_FORMAT_B8G8R8A8_SRGB, NL } });
    check(odd.format == VK_FORMAT_B8G8R8A8_SRGB && !vk::surfaceFormatIsGammaUnorm(odd),
          "только SRGB — берётся он, но как формат с оговоркой (предупреждение в журнал)");
    check(vk::surfaceFormatIsGammaUnorm({ VK_FORMAT_B8G8R8A8_UNORM, NL }) &&
              !vk::surfaceFormatIsGammaUnorm({ VK_FORMAT_B8G8R8A8_UNORM,
                                               VK_COLOR_SPACE_HDR10_ST2084_EXT }),
          "UNORM в чужом пространстве — не годится");
    const std::string c = readSource("app/src/main/cpp/src/vk/vk_context.cpp");
    check(c.find("chooseSurfaceFormat(fmts.data(), (u32)fmts.size())") != std::string::npos,
          "цепочка показа берёт формат этой функцией");
}

// ------------------------------------------------------------
// Слой проверки — по просьбе на компьютере игрока (WINDOWS_PRODUCT_AUDIT.md,
// Н7): слой есть у любого с Vulkan SDK, и игра шла бы с ним в разы
// медленнее. Телефон, прогон без окна и полигон включают его, если он
// есть: на этом стоят проверки «0 ошибок слоя».
// ------------------------------------------------------------
void testValidationOnRequest() {
    group("vk: слой проверки — сам на телефоне и без окна, по просьбе на компьютере");
    using vk::Validation;
    using vk::wantValidation;
    check(wantValidation(Validation::IfPresent, true, nullptr),
          "телефон и прогон без окна: слой есть — включён");
    check(!wantValidation(Validation::IfPresent, false, "1"),
          "слоя нет — не включить никакой просьбой");
    check(!wantValidation(Validation::OnRequest, true, nullptr),
          "компьютер игрока: слой в системе есть, просьбы нет — выключен");
    check(!wantValidation(Validation::OnRequest, true, "") &&
              !wantValidation(Validation::OnRequest, true, "yes") &&
              !wantValidation(Validation::OnRequest, true, "10"),
          "пустая или непонятная переменная — не просьба");
    check(wantValidation(Validation::OnRequest, true, "1"), "по просьбе — включён");
    check(!wantValidation(Validation::IfPresent, true, "0"),
          "«0» выключает и там, где слой включался бы сам");

    // Контекст по умолчанию (прогон без окна, полигон) — как прежде;
    // что игра на компьютере ставит «по просьбе» — проверка игры
    // testDesktopValidationOnRequest.
    const std::string h = readSource("app/src/main/cpp/src/vk/vk_context.h");
    check(h.find("Validation               validation_  = Validation::IfPresent;") !=
              std::string::npos,
          "по умолчанию — как прежде: слой есть — включён");
    const std::string c = readSource("app/src/main/cpp/src/vk/vk_context.cpp");
    check(c.find("wantValidation(validation_, layerPresent, std::getenv(VALIDATION_ENV))") !=
              std::string::npos,
          "контекст решает это одной функцией");
}

// ------------------------------------------------------------
// Геометрия интерфейса.
//
// Интерфейс строится целиком на процессоре: пиксели экрана он сам
// переводит в координаты отсечения и сам раскладывает прямоугольники
// на треугольники. Обе эти операции уже были сломаны — сначала
// перевёрнутой осью Y (весь HUD уезжал за верхний край), потом
// десятью вершинами на прямоугольник вместо шести (поток вершин
// разъезжался, и интерфейса не было видно вовсе). Ни то, ни другое
// компилятор поймать не может, а на устройстве оба выглядят
// одинаково — «интерфейса нет». Поэтому проверяем здесь.
// ------------------------------------------------------------
void testUiGeometry() {
    group("ui: геометрия интерфейса");

    // Типичный экран: телефон в альбомной ориентации.
    const int W = 2306, H = 1080;
    ui::UiRenderer r;
    ui::UiContext  ui;
    ui.init(&r, W, H);

    auto verts = [&r]() -> const std::vector<ui::UiVertex>& {
        return r.pendingVertices();
    };

    // --- один прямоугольник = шесть вершин ---
    ui.beginFrame();
    ui.rect(100.f, 100.f, 50.f, 40.f, ui::COL_WHITE);
    check(verts().size() == 6, "прямоугольник даёт ровно шесть вершин");

    ui.beginFrame();
    ui.rect(0.f, 0.f, 10.f, 10.f, ui::COL_WHITE);
    ui.rect(20.f, 20.f, 10.f, 10.f, ui::COL_WHITE);
    ui.rectOutline(40.f, 40.f, 30.f, 30.f, 2.f, ui::COL_WHITE);
    check(verts().size() % 3 == 0,
          "поток вершин делится на треугольники без остатка");
    check(verts().size() == 6 * 6, "рамка — это четыре прямоугольника");

    // --- ось Y смотрит вниз, как принято в Vulkan ---
    ui.beginFrame();
    ui.rect(0.f, 0.f, 4.f, 4.f, ui::COL_WHITE);       // левый верхний угол
    const float topY = verts()[0].pos.y;
    ui.beginFrame();
    ui.rect(0.f, (float)H - 4.f, 4.f, 4.f, ui::COL_WHITE);  // левый нижний
    const float bottomY = verts()[0].pos.y;
    check(topY < 0.f,  "верх экрана — отрицательный Y в координатах отсечения");
    check(bottomY > 0.f, "низ экрана — положительный Y");
    check(topY < bottomY, "низ экрана ниже верха, а не наоборот");

    // --- всё нарисованное в пределах экрана остаётся в пределах экрана ---
    ui.beginFrame();
    ui.rect(0.f, 0.f, (float)W, (float)H, ui::COL_WHITE);
    bool inRange = true;
    for (const auto& v : verts())
        if (v.pos.x < -1.001f || v.pos.x > 1.001f ||
            v.pos.y < -1.001f || v.pos.y > 1.001f) inRange = false;
    check(inRange, "прямоугольник во весь экран не выходит за [-1, 1]");

    // --- сплошная заливка не трогает атлас, буквы трогают ---
    ui.beginFrame();
    ui.rect(10.f, 10.f, 10.f, 10.f, ui::COL_WHITE);
    check(verts()[0].uv.x < 0.f, "заливка помечена как «без текстуры»");

    ui.beginFrame();
    ui.text("AB", 10.f, 10.f, 2.f, ui::COL_WHITE);
    bool textUv = !verts().empty();
    for (const auto& v : verts())
        if (v.uv.x < 0.f || v.uv.x > 1.f || v.uv.y < 0.f || v.uv.y > 1.f) textUv = false;
    check(verts().size() == 12, "две буквы — два прямоугольника");
    check(textUv, "у букв координаты атласа лежат в [0, 1]");

    // --- круг и кольцо действительно что-то строят ---
    ui.beginFrame();
    ui.circle(100.f, 100.f, 40.f, ui::COL_WHITE, 16);
    check(verts().size() == 16 * 3, "круг из N сегментов — N треугольников");
    ui.beginFrame();
    ui.ring(100.f, 100.f, 30.f, 40.f, ui::COL_WHITE, 16);
    check(verts().size() == 16 * 6, "кольцо — по два треугольника на сегмент");

    // --- доворот экрана: чистый поворот, без растяжения и без сноса ---
    ui.beginFrame();
    ui.rect(0.f, 0.f, 4.f, 4.f, ui::COL_WHITE);
    const glm::vec2 base = verts()[0].pos;

    r.setSurfaceRotation(90);
    ui.beginFrame();
    ui.rect(0.f, 0.f, 4.f, 4.f, ui::COL_WHITE);
    const glm::vec2 rot90 = verts()[0].pos;

    r.setSurfaceRotation(180);
    ui.beginFrame();
    ui.rect(0.f, 0.f, 4.f, 4.f, ui::COL_WHITE);
    const glm::vec2 rot180 = verts()[0].pos;

    r.setSurfaceRotation(0);

    auto len = [](glm::vec2 p) { return std::sqrt(p.x * p.x + p.y * p.y); };
    check(std::fabs(len(base) - len(rot90)) < 1e-4f,
          "доворот на 90° не меняет длину вектора");
    check(std::fabs(rot180.x + base.x) < 1e-4f &&
          std::fabs(rot180.y + base.y) < 1e-4f,
          "доворот на 180° — это смена знака обеих координат");
    check(std::fabs(rot90.x + base.y) < 1e-4f &&
          std::fabs(rot90.y - base.x) < 1e-4f,
          "доворот на 90° переставляет координаты по часовой стрелке");

    // --- нулевой поворот ничего не трогает ---
    ui.beginFrame();
    ui.rect(0.f, 0.f, 4.f, 4.f, ui::COL_WHITE);
    check(std::fabs(verts()[0].pos.x - base.x) < 1e-6f &&
          std::fabs(verts()[0].pos.y - base.y) < 1e-6f,
          "без поворота координаты остаются прежними");

    // --- кнопки экранного управления попадают туда, куда по ним жмут ---
    // Прямоугольник интерактивной области задаётся в пикселях, а
    // рисуется в координатах отсечения: если эти два перевода
    // разойдутся, нажимать придётся мимо.
    const ui::Rect btn{ 100.f, (float)H - 200.f, 120.f, 120.f };
    check(btn.contains(btn.x + 1.f, btn.y + 1.f), "точка внутри кнопки — внутри");
    check(!btn.contains(btn.x - 1.f, btn.y + 1.f), "точка слева от кнопки — снаружи");
    check(!btn.contains(btn.x + 1.f, btn.y + btn.h), "нижняя граница не включается");
}

// ------------------------------------------------------------
// Платформа без окна: приложение крутится кадрами и выходит
//
// Режим для CI и автоматических прогонов (решения Р2, Р5): окна нет,
// ассеты из каталога, звука нет. Раннер обязан дать кадры, пока
// приложение их просит, остановиться по его выходу или по пределу и
// ровно один раз позвать shutdown().
// ------------------------------------------------------------
namespace {
struct CountingApp final : platform::App {
    u32 frames = 0, shutdowns = 0, quitAfter = 0, inits = 0, terms = 0;
    void onWindowInit() override { ++inits; }
    void onWindowTerm() override { ++terms; }
    void onWindowResized() override {}
    void onFocus(bool) override {}
    void onLowMemory() override {}
    bool acceptsInput() const override { return false; }
    void onTouch(const platform::TouchEvent&) override {}
    void onPadAxes(const platform::PadAxes&) override {}
    bool onKey(platform::Key, bool) override { return false; }
    bool wantsFrames() const override { return true; }
    void frame() override { ++frames; }
    bool wantsQuit() const override { return quitAfter && frames >= quitAfter; }
    void shutdown() override { ++shutdowns; }
};
} // namespace

void testHeadlessPlatform() {
    group("платформа без окна: кадры, выход, службы");

    // Ассеты — из каталога исходников шейдеров: он есть в репозитории.
    platform::HeadlessPlatform hp({ "no/such/dir", "app/src/main/cpp/shaders" }, "/tmp");
    {
        CountingApp a;
        a.quitAfter = 5;
        const u32 n = platform::runHeadless(hp, a, 100);
        check(n == 5 && a.frames == 5, "приложение вышло само — кадров столько, сколько оно просило");
        check(a.shutdowns == 1, "shutdown позван ровно один раз");
        check(a.inits == 0 && a.terms == 0, "без поверхности окна приложение не ждёт");
    }
    {
        CountingApp a;
        const u32 n = platform::runHeadless(hp, a, 7);
        check(n == 7 && a.shutdowns == 1, "предел кадров останавливает цикл");
    }
    check(!jobs::gJobs.running(), "свой планировщик раннер за собой останавливает");

    const platform::Host h = hp.host();
    VkSurfaceKHR surf = VK_NULL_HANDLE;
    check(h.window.width() == 0 && !h.window.createSurface(VK_NULL_HANDLE, &surf),
          "окна нет — и поверхности не создать");
    check(!h.audio.available(), "звукового вывода нет");
    check(h.services.dataDir() == "/tmp" && !h.services.copyToClipboard("x"),
          "каталог данных задан, буфера обмена нет");
    std::vector<u8> text;
    check(h.assets.read("voxel.vert", text) && !text.empty(),
          "ассеты читаются из каталогов по порядку");
    check(!h.assets.read("нет_такого.spv", text) && text.empty(),
          "а чего нет — того нет");

    // ---- Поверхность без экрана: кадры рисуются, как в окне ----
    platform::HeadlessPlatform drawn({ "app/src/main/cpp/shaders" }, "/tmp", 640, 360);
    check(drawn.window.drawing() && drawn.window.width() == 640 && drawn.window.height() == 360,
          "с размером — поверхность без экрана нужного размера");
    std::vector<const char*> exts;
    drawn.window.vulkanExtensions(exts);
    bool headlessExt = false;
    for (const char* e : exts)
        if (std::strcmp(e, VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME) == 0) headlessExt = true;
    check(exts.size() == 2 && headlessExt, "экземпляру нужны VK_KHR_surface и VK_EXT_headless_surface");
    {
        CountingApp a;
        platform::runHeadless(drawn, a, 3);
        check(a.inits == 1 && a.terms == 1 && a.frames == 3,
              "окно приходит до первого кадра и уходит после последнего");
    }
}

// ============================================================
// Такт симуляции (DECISIONS Р7)
// ============================================================
//
// Физика, ИИ, бой и мир идут ровными тактами, кадр — как получится.
// Проверяется главное обещание: сколько тактов пройдёт за секунду и
// что увидит рисование, не зависит от частоты кадров.
void testFixedStep() {
    group("такт симуляции: часы, нажатия, сглаживание");
    char m[160];

    // ---- 1. За секунду — столько же тактов на любой частоте кадров ----
    for (const u32 fps : { 24u, 30u, 45u, 60u, 90u, 120u, 144u }) {
        core::FixedStep clk;
        u32 ticks = 0;
        bool alphaOk = true;
        for (u32 f = 0; f < fps * 10; ++f) {
            ticks += clk.advance(1.f / (f32)fps);
            const f32 a = clk.alpha();
            if (!(a >= 0.f && a <= 1.f)) alphaOk = false;
        }
        std::snprintf(m, sizeof(m), "%u кадров/с: за 10 с тактов %u (ждём 600)", fps, ticks);
        check(ticks >= 599 && ticks <= 600, m);
        std::snprintf(m, sizeof(m), "%u кадров/с: доля такта всегда в [0, 1]", fps);
        check(alphaOk, m);
        check(clk.ticks() == ticks, "часы помнят, сколько тактов выполнено");
    }

    // ---- 2. На частом экране такт приходится не на каждый кадр ----
    {
        core::FixedStep clk;
        u32 empty = 0;
        for (u32 f = 0; f < 120; ++f) if (clk.advance(1.f / 120.f) == 0) ++empty;
        std::snprintf(m, sizeof(m), "120 кадров/с: кадров без такта %u из 120", empty);
        check(empty >= 59 && empty <= 61, m);
    }

    // ---- 3. Застрявший кадр не догоняется без конца ----
    {
        core::FixedStep clk;
        const u32 n = clk.advance(2.f);
        std::snprintf(m, sizeof(m), "кадр в 2 с — тактов %u, не 120", n);
        check(n == core::FixedStep::DEFAULT_MAX_STEPS, m);
        check(clk.alpha() < 1.f, "упущенное забыто, а не отложено на потом");
        check(clk.advance(1.f / 60.f) <= 2, "следующий кадр снова обычный");
    }

    // ---- 4. Негодное время не считается ----
    {
        core::FixedStep clk;
        check(clk.advance(-1.f) == 0 && clk.alpha() == 0.f, "отрицательное время — ни такта");
        check(clk.advance(std::nanf("")) == 0 && clk.alpha() == 0.f, "NaN — ни такта");
        check(clk.advance(std::numeric_limits<f32>::infinity()) == 0 && clk.alpha() == 0.f,
              "бесконечность — ни такта");
        clk.advance(0.01f);
        clk.reset();
        check(clk.alpha() == 0.f, "сброс забывает накопленное");
    }

    // ---- 5. Прыжок одинаков на 30 и на 144 кадрах ----
    //
    // Та же формула, что у настоящего прыжка: скорость, тяготение,
    // шаг. Раньше шаг был кадром — и вершина прыжка зависела от
    // частоты кадров. Теперь шаг — такт, и частота кадров меняет
    // только то, сколько тактов приходится на кадр.
    {
        auto apex = [](u32 fps) {
            core::FixedStep clk;
            f32 y = 0.f, vy = 8.f, top = 0.f;
            for (u32 f = 0; f < fps * 2; ++f) {
                const u32 n = clk.advance(1.f / (f32)fps);
                for (u32 i = 0; i < n; ++i) {
                    vy -= 24.f * clk.step();
                    y  += vy * clk.step();
                    top = std::max(top, y);
                }
            }
            return top;
        };
        const f32 a30 = apex(30), a144 = apex(144);
        std::snprintf(m, sizeof(m), "вершина прыжка: %.4f на 30 кадрах, %.4f на 144", (double)a30, (double)a144);
        check(a30 == a144, m);
    }

    // ---- 6. Рисование — между прошлым и текущим тактом ----
    {
        ecs::Registry reg;
        const ecs::Entity e = reg.create();
        reg.add(e, ecs::Transform{ glm::vec3(0.f) });
        ecs::rememberPositions(reg);
        reg.get<ecs::Transform>(e)->position = glm::vec3(1.f, 0.f, 0.f);
        const ecs::Transform& tf = *reg.get<ecs::Transform>(e);
        check(std::fabs(ecs::drawPosition(reg, e, tf, 0.25f).x - 0.25f) < 1e-6f,
              "четверть такта — четверть пути");
        check(ecs::drawPosition(reg, e, tf, 1.f).x == 1.f, "доля 1 — положение такта");
        check(ecs::drawPosition(reg, e, tf, 0.f).x == 0.f, "доля 0 — прошлый такт");

        const ecs::Entity born = reg.create();
        reg.add(born, ecs::Transform{ glm::vec3(5.f, 0.f, 0.f) });
        check(ecs::drawPosition(reg, born, *reg.get<ecs::Transform>(born), 0.5f).x == 5.f,
              "рождённый внутри такта рисуется там, где родился");

        reg.get<ecs::Transform>(e)->position = glm::vec3(100.f, 0.f, 0.f);
        check(ecs::drawPosition(reg, e, *reg.get<ecs::Transform>(e), 0.5f).x == 100.f,
              "перенос не размазывается через полмира");

        ecs::rememberPositions(reg);
        check(reg.get<ecs::PrevPosition>(born) &&
              reg.get<ecs::PrevPosition>(born)->position.x == 5.f,
              "со следующего такта сглаживается и новорождённый");

        // Поворот модели — тоже между тактами и по кратчайшей дуге:
        // иначе на частом экране модель доворачивается ступеньками.
        reg.add(e, ecs::Facing{ 3.0f, 3.0f, 8.f });
        ecs::rememberPositions(reg);
        reg.get<ecs::Facing>(e)->yaw = -3.0f;   // через ±pi, а не через ноль
        const ecs::Facing& fc = *reg.get<ecs::Facing>(e);
        const f32 half = ecs::drawYaw(reg, e, fc, 0.5f);
        check(std::fabs(orient::angleDelta(half, 3.14159265f)) < 1e-4f,
              "полтакта поворота — полпути по кратчайшей дуге");
        check(ecs::drawYaw(reg, e, fc, 1.f) == -3.0f && ecs::drawYaw(reg, e, fc, 0.f) == 3.0f,
              "доля 1 — поворот такта, доля 0 — прошлого");
        reg.get<ecs::Transform>(e)->position.x += 50.f;
        check(ecs::drawYaw(reg, e, fc, 0.5f) == -3.0f, "перенос — и поворот сразу новый");
    }
}

// ============================================================
// Устойчивые номера сущностей (DECISIONS Р3)
// ============================================================
//
// Виды номеров заводит потребитель движка; здесь — свои, условные.
void testStableIds() {
    group("устойчивые номера сущностей: реестр и ключи");
    constexpr u32 KIND_A = 1, KIND_B = 2;

    // ---- 1. Реестр выдаёт номер каждой сущности и находит по нему ----
    {
        ecs::Registry reg;
        const ecs::Entity a = reg.create(), b = reg.create();
        const u64 ia = reg.stableId(a), ib = reg.stableId(b);
        check(ia != ecs::NO_STABLE_ID && ib != ecs::NO_STABLE_ID && ia != ib,
              "у каждой новой сущности свой номер");
        check(!ecs::isKeyedStableId(ia), "номер по счёту — без ключевого бита");
        check(reg.byStableId(ia) == a && reg.byStableId(ib) == b, "по номеру находится сущность");

        reg.destroy(a);
        check(!reg.byStableId(ia).valid(), "уничтоженная по номеру не находится");
        const ecs::Entity c = reg.create();
        check(reg.stableId(c) != ia, "номер не переходит к новой сущности на том же месте");

        const u64 key = ecs::keyedStableId(KIND_A, 42);
        reg.setStableId(b, key);
        check(reg.stableId(b) == key && reg.byStableId(key) == b && !reg.byStableId(ib).valid(),
              "номер из ключа заменяет номер по счёту");

        reg.destroyAllExcept(b);
        check(reg.byStableId(key) == b && !reg.byStableId(reg.stableId(c)).valid(),
              "смена мира не трогает номер оставшегося");
    }

    // ---- 2. Ключ: тот же ключ — тот же номер, виды не пересекаются ----
    check(ecs::keyedStableId(KIND_A, 7) == ecs::keyedStableId(KIND_A, 7),
          "один ключ — один номер");
    check(ecs::keyedStableId(KIND_A, 0) != ecs::keyedStableId(KIND_B, 0),
          "одинаковый ключ разных видов — разные номера");
    check(ecs::keyedStableId(KIND_A, 1) != ecs::keyedStableId(KIND_A, 2),
          "соседние ключи — разные номера");
    check(ecs::isKeyedStableId(ecs::keyedStableId(KIND_A, 1)),
          "у номера из ключа поднят старший бит");
}

// ============================================================
// Команды участников и помощники списка участников (DECISIONS Р3)
// ============================================================
void testCommandQueue() {
    group("команды: очередь по тактам");

    // ---- 1. Очередь отдаёт команды своему такту ----
    {
        sim::CommandQueue<int> q;
        q.push(5, 0, 50);
        q.push(6, 1, 61);
        q.push(4, 1, 40);   // опоздавшая
        q.push(5, 1, 51);
        std::vector<int> got;
        q.drain(5, [&](sim::ParticipantId, int c) { got.push_back(c); });
        check(got == std::vector<int>({ 50, 40, 51 }),
              "такт 5 исполняет свои и опоздавшие, в порядке прихода");
        check(q.pending() == 1, "команда будущего такта ждёт");
        got.clear();
        q.drain(6, [&](sim::ParticipantId who, int c) { got.push_back(c + (int)who * 1000); });
        check(got == std::vector<int>({ 1061 }), "и приходит на свой такт со своим участником");
        check(q.pending() == 0, "очередь пуста");
    }

}

void testParticipantHelpers() {
    group("участники: ближайший, расстояние, ячейки вокруг");

    // ---- Помощники списка ----
    {
        const sim::ParticipantView two[] = {
            { ecs::Entity{}, glm::vec3(0.f) }, { ecs::Entity{}, glm::vec3(100.f, 0.f, 0.f) } };
        const sim::ParticipantView* n = sim::nearestParticipant(two, glm::vec3(90.f, 0.f, 0.f));
        check(n == &two[1], "ближайший — тот, кто ближе");
        check(sim::nearestParticipantDist2(two, glm::vec3(50.f, 7.f, 0.f)) == 2500.f,
              "расстояние — по горизонтали до ближайшего");
        check(sim::cellsAround(two, 256.f, 1).size() == 9,
              "общие ячейки двоих не повторяются");
        check(sim::nearestParticipant({}, glm::vec3(0.f)) == nullptr, "пустой список — никого");
    }

}

// ============================================================
// Файлы данных TOML (DECISIONS Р11)
// ============================================================
//
// Разбор, типы, перечни, цвета и ошибки с местом — механизм движка.
// Схемы и файлы контента Galdhold проверяет tests.cpp.
void testTomlData() {
    group("данные: разбор TOML и проверка схемы");

    // ---- 1. Разбор и ошибки с местом ----
    {
        data::Errors err;
        data::Document doc;
        check(!doc.parse("a = [1, 2", "broken.toml", err) && err.count() == 1 &&
              err.list()[0].rfind("broken.toml:1:", 0) == 0,
              "сломанный файл — ошибка с именем файла и строкой");
    }
    {
        data::Errors err;
        data::Document doc;
        const char* text =
            "[wolf]\n"
            "name = \"Wolf\"\n"
            "speed = \"fast\"\n"
            "shape = \"claws\"\n"
            "typo_field = 1\n";
        check(doc.parse(text, "t.toml", err), "файл разобран");
        data::Table root = doc.root();
        data::Table wolf = root.table("wolf", err);
        check(wolf.string("name", err) == "Wolf", "строка читается");
        check(wolf.number("speed", 2.5f, err) == 2.5f && err.count() == 1 &&
              err.list()[0].find("t.toml:3: [wolf] speed") != std::string::npos,
              "не тот тип — ошибка с полем и строкой, значение по умолчанию");
        check(wolf.choice("shape", { "bite", "slash" }, 0, err) == 0 && err.count() == 2 &&
              err.list()[1].find("можно: bite, slash") != std::string::npos,
              "имя не из перечня — ошибка с перечнем допустимых");
        wolf.number("max_health", err);
        check(err.count() == 3 && err.list()[2].find("обязательное") != std::string::npos,
              "обязательного поля нет — ошибка");
        wolf.finish(err);
        check(err.count() == 4 && err.list()[3].find("typo_field") != std::string::npos,
              "поле, которого схема не знает, — ошибка, а не молчание");
        check(root.keys() == std::vector<std::string>({ "wolf" }), "ключи — в порядке файла");
    }

    {
        data::Errors err;
        data::Document doc;
        doc.parse("[x]\na = \"#12AB3c\"\nb = \"#12345678\"\nc = \"red\"\n", "c.toml", err);
        data::Table x = doc.root().table("x", err);
        check(x.color("a", err) == 0x12AB3CFFu && x.color("b", err) == 0x12345678u && err.ok(),
              "цвет #RRGGBB и #RRGGBBAA");
        x.color("c", err);
        check(err.count() == 1, "не цвет — ошибка");
    }

    // ---- Продолжение строки «\» и не-ASCII за ним ----
    //
    // Пробелы после «\» в многострочной строке toml++ 3.4.0 пропускал
    // функцией, которая на кириллице (и ещё на двух участках, в том
    // числе «、» U+3001) доходила до __builtin_unreachable(): поведение
    // не определено. Правка — tools/patches/tomlplusplus-3.4.0.patch.
    // Без неё под UBSan (шаг «Тесты под ASan и UBSan») разбор здесь
    // останавливается — проверка не зависит от того, остались ли такие
    // строки в lang/ru.toml. Пробел U+3000 после «\» пропускается, как
    // положено.
    {
        data::Errors err;
        data::Document doc;
        const char* text =
            "[t]\n"
            "s = \"\"\"а\\\n   бв\"\"\"\n"
            "u = \"\"\"x\\\n\u3000、y\"\"\"\n";
        check(doc.parse(text, "u.toml", err), "строки с «\\» и кириллицей за ним разобраны");
        data::Table t = doc.root().table("t", err);
        check(t.string("s", err) == "абв" && t.string("u", err) == "x、y" && err.ok(),
              "после «\\» пропущены пробелы (и U+3000), кириллица и «、» — на месте");
    }

    // ---- Заголовок таблицы без имени ----
    //
    // «[» и за ним не начало ключа toml++ 3.4.0 передавал в parse_key(),
    // который это лишь утверждает: в отладке — падение, в выпуске
    // (утверждение — __builtin_assume) поведение не определено. Нашёл
    // фаззинг (tools/fuzz); правка — тот же файл
    // tools/patches/tomlplusplus-3.4.0.patch, перенесена из toml++.
    {
        bool allRefused = true;
        for (const char* text : { "[\n", "[=", "[[\n", "[ ]\n", "a = 1\n[,]\n" }) {
            data::Errors err;
            data::Document doc;
            allRefused = allRefused && !doc.parse(text, "h.toml", err) && err.count() == 1 &&
                         err.list()[0].rfind("h.toml:", 0) == 0;
        }
        check(allRefused, "«[» без имени таблицы — ошибка разбора с местом, а не падение");
    }

    // ---- Значение массива, начатое концом значения ----
    //
    // «[}» и «[[}»: ключ после «=» toml++ 3.4.0 проверял сам, а элемент
    // массива — нет, и parse_value это лишь утверждал (как выше). Нашёл
    // фаззинг аудита ИБ (tools/fuzz, вложенные массивы с «}»); правка 3 —
    // tools/patches/tomlplusplus-3.4.0.patch.
    {
        bool allRefused = true;
        for (const char* text : { "a = [}]\n", "a = [[[}]]]\n", "a = [1, }]\n", "a = [[[[[[}\n" }) {
            data::Errors err;
            data::Document doc;
            allRefused = allRefused && !doc.parse(text, "v.toml", err) && err.count() == 1 &&
                         err.list()[0].rfind("v.toml:", 0) == 0;
        }
        data::Errors ok;
        data::Document good;
        check(allRefused && good.parse("a = [[1], [2, 3]]\n", "v.toml", ok) && ok.ok(),
              "«}» на месте элемента массива — ошибка разбора с местом, а не падение; "
              "вложенные массивы по-прежнему читаются");
    }

    // ---- Массивы: списки записей и строк ----
    {
        data::Errors err;
        data::Document doc;
        const char* text =
            "[[recipe]]\n"
            "name = \"Sticks\"\n"
            "inputs = { wood = 1, leaves = 2, flint = 3 }\n"
            "[[recipe]]\n"
            "name = \"Planks\"\n"
            "tags = [\"axe\", \"wood\"]\n"
            "[wolf]\n"
            "drops = [ { item = \"bone\" }, { item = \"hide\" } ]\n"
            "bad = [ 1, { item = \"x\" } ]\n"
            "words = [ \"a\", 2 ]\n";
        check(doc.parse(text, "a.toml", err), "файл со списками разобран");
        data::Table root = doc.root();
        std::vector<data::Table> rs = root.tables("recipe", err);
        check(rs.size() == 2 && rs[0].string("name", err) == "Sticks" &&
              rs[1].string("name", err) == "Planks" && err.ok(),
              "[[recipe]] — записи в порядке файла");
        data::Table in = rs[0].table("inputs", err);
        check(in.keys() == std::vector<std::string>({ "wood", "leaves", "flint" }),
              "строчная таблица — ключи слева направо, а не по алфавиту");
        check(rs[1].strings("tags", err) == std::vector<std::string>({ "axe", "wood" }) &&
              rs[0].strings("tags", err).empty() && err.ok(),
              "массив строк; нет поля — пустой список без ошибки");
        data::Table wolf = root.table("wolf", err);
        std::vector<data::Table> drops = wolf.tables("drops", err);
        check(drops.size() == 2 && drops[1].string("item", err) == "hide" && err.ok(),
              "массив строчных таблиц");
        drops[0].number("chance", err);
        check(err.count() == 1 && err.list()[0].find("[wolf.drops 1] chance") != std::string::npos,
              "ошибка в элементе называет его номер с единицы");
        const std::vector<data::Table> bad = wolf.tables("bad", err);
        check(bad.size() == 1 && err.count() == 2 &&
              err.list()[1].find("элемент 1") != std::string::npos,
              "элемент не таблица — ошибка, остальные читаются");
        wolf.strings("words", err);
        check(err.count() == 3 && err.list()[2].find("элемент 2") != std::string::npos,
              "не строка в массиве строк — ошибка");
        root.tables("wolf", err);
        check(err.count() == 4, "таблица вместо массива — ошибка");
    }

    // ---- Файл — через платформу ----
    {
        struct Mem : platform::Assets {
            std::string text;
            bool read(const char* path, std::vector<u8>& out) const override {
                if (std::strcmp(path, "content/x.toml") != 0) return false;
                out.assign(text.begin(), text.end());
                return true;
            }
        } mem;
        mem.text = "[x]\nn = 3\n";
        data::Errors err;
        data::Document doc;
        check(doc.load(mem, "content/x.toml", err) && doc.name() == "content/x.toml",
              "файл читается через платформу и знает своё имя");
        data::Table x = doc.root().table("x", err);
        check(x.integer("n", err) == 3 && x.integer("m", 5, err) == 5 && err.ok(),
              "целое из файла, необязательное — по умолчанию");
        data::Document none;
        check(!none.load(mem, "content/nope.toml", err) && !err.ok(),
              "нет файла — ошибка, а не пустой контент");
    }
}

// ============================================================
// Перевод: механизм (DECISIONS, раздел 4)
// ============================================================
//
// Словарь и подстановка — у движка, строки — у игры.
void testDictionary() {
    group("перевод: словарь и подстановка");

    i18n::Dictionary d;
    check(std::strcmp(d.translate("Wolf"), "Wolf") == 0,
          "пустой словарь — английский как есть");
    static const char* WOLF_RU = "Волк";
    d.add("Wolf", WOLF_RU);
    check(d.translate("Wolf") == WOLF_RU, "перевод — та самая строка, без копии");
    check(std::strcmp(d.translate("Bear"), "Bear") == 0,
          "нет в словаре — английский, а не пустота");
    check(std::strcmp(d.translate(nullptr), "") == 0, "нет строки — пустая строка");
    d.clear();
    check(d.empty() && std::strcmp(d.translate("Wolf"), "Wolf") == 0, "очищенный словарь пуст");

    // Две готовые строки разом: название и описание задания.
    auto fmt = [](const char* tmpl, ...) {
        va_list ap;
        va_start(ap, tmpl);
        const char* s = i18n::formatRotating(tmpl, ap);
        va_end(ap);
        return s;
    };
    const char* a = fmt("%d волков", 3);
    const char* b = fmt("%s у реки", "лагерь");
    check(std::strcmp(a, "3 волков") == 0 && std::strcmp(b, "лагерь у реки") == 0,
          "две подстановки подряд не затирают друг друга");
}

// ============================================================
// Файл сохранения (DECISIONS Р10): контейнер движка
// ============================================================
//
// Заголовок, сжатие и контрольную сумму ведёт движок; что лежит в
// теле и какая у него версия — игра.
void testSaveFile() {
    group("сохранение: файл — заголовок, сжатое тело, контрольная сумма");
    const std::string path = "build/hostcheck/engine_save_test.bin";

    save::SaveFileHeader h;
    h.version = 7; h.profile = 1; h.slot = 2;
    h.seed = 0x1234567890ABCDEFull; h.timestampMs = 1700000000000ull; h.playtimeSec = 3600;
    std::vector<u8> body(20000);
    for (usize i = 0; i < body.size(); ++i) body[i] = (u8)((i * 7) % 13);

    u32 crc = 0;
    check(save::writeSaveFile(path, h, body, &crc) == save::SaveStatus::Ok && crc != 0,
          "файл записан, контрольная сумма посчитана");

    save::SaveFileHeader r;
    std::vector<u8> got;
    check(save::readSaveFile(path, 7, r, got) == save::SaveStatus::Ok && got == body,
          "тело прочитано до байта");
    check(r.profile == 1 && r.slot == 2 && r.seed == h.seed &&
          r.timestampMs == h.timestampMs && r.playtimeSec == 3600,
          "заголовок прочитан целым");
    check(save::readSaveFile(path, 8, r, got) == save::SaveStatus::UnsupportedVersion &&
          r.version == 7, "чужая версия — честный отказ, версия названа");

    // Размеры из заголовка сверяются с файлом до выделения памяти:
    // испорченный файл с телом «в 4 ГБ» просил столько памяти, и на
    // телефоне загрузка кончалась вылетом (нашёл фаззинг, tools/fuzz).
    // Поля: развёрнутый размер — байт 36, сжатый — 40, сумма — 44.
    // Сверка размеров — раньше контрольной суммы: с испорченной суммой
    // без неё был бы ChecksumMismatch — так проверка различает, есть ли
    // сверка, и для развёрнутого размера (его прежде ловила распаковка).
    {
        auto withFields = [&](std::initializer_list<std::pair<long, u32>> fields) {
            save::writeSaveFile(path, h, body);
            std::FILE* f = std::fopen(path.c_str(), "r+b");
            if (!f) return save::SaveStatus::FileNotFound;
            for (const auto& [at, v] : fields) {
                const u8 le[4] = { (u8)v, (u8)(v >> 8), (u8)(v >> 16), (u8)(v >> 24) };
                std::fseek(f, at, SEEK_SET);
                std::fwrite(le, 1, 4, f);
            }
            std::fclose(f);
            return save::readSaveFile(path, 7, r, got);
        };
        check(withFields({ { 40, 0xFFFFFFF0u }, { 44, 0 } }) == save::SaveStatus::CorruptedData &&
              got.empty(), "сжатый размер больше файла — отказ до выделения памяти");
        check(withFields({ { 40, 16 }, { 44, 0 } }) == save::SaveStatus::CorruptedData,
              "сжатый размер меньше файла — тоже отказ");
        check(withFields({ { 36, 0xFFFFFFFFu }, { 44, 0 } }) == save::SaveStatus::CorruptedData,
              "развёрнутый размер больше предела части — отказ");
        save::writeSaveFile(path, h, body);
    }
    // Запись — с тем же пределом: записанное сверх него загрузчик
    // отверг бы, и мир, сохранённый «успешно», открылся бы повреждённым.
    {
        const std::vector<u8> huge(save::SAVE_PART_MAX_BYTES + 1, 0);
        check(save::writeSaveFile(path, h, huge) == save::SaveStatus::WriteError &&
              save::readSaveFile(path, 7, r, got) == save::SaveStatus::Ok && got == body,
              "часть больше предела не пишется, прежний файл цел");
    }
    // Остальные отказы записи: каждый — WriteError, прежний файл цел и
    // читается, временного файла не остаётся. Условие версии 1 «сбой
    // посреди записи не портит сохранение» держится на них, а покрытие
    // (run.sh --coverage, 7 октября 2026) показало, что их не исполняет
    // ни одна проверка. Короткую запись и отказ сброса на диск без
    // подмены системных вызовов не устроить — их ветвь та же, что у
    // отказа подмены: ok = false, временный файл удаляется.
    {
        const std::string tmp = path + ".tmp";
        auto oldIntact = [&] {
            return save::readSaveFile(path, 7, r, got) == save::SaveStatus::Ok && got == body;
        };
        // Тело в пределе, а сжатое — больше: случайные байты не
        // сжимаются, и deflate добавляет к ним свои заголовки блоков.
        {
            std::vector<u8> noise(save::SAVE_PART_MAX_BYTES);
            u64 x = 0x9E3779B97F4A7C15ull;
            for (u8& b : noise) {
                x ^= x << 13; x ^= x >> 7; x ^= x << 17;
                b = (u8)(x >> 32);
            }
            check(save::writeSaveFile(path, h, noise) == save::SaveStatus::WriteError &&
                      oldIntact() && !sys::isFile(tmp.c_str()),
                  "сжатое тело больше предела — отказ, прежний файл цел, временного нет");
        }
        // Временный файл не открывается: на его месте каталог.
        check(sys::makeDir(tmp.c_str()), "на месте временного файла — каталог");
        check(save::writeSaveFile(path, h, body) == save::SaveStatus::WriteError && oldIntact(),
              "временный файл не открылся — отказ, прежний файл цел");
        sys::removeDir(tmp.c_str());
        // Подмена не удалась: на месте файла — непустой каталог.
        const std::string blocked = "build/hostcheck/engine_save_blocked";
        const std::string inside = blocked + "/занято";
        check(sys::makeDirs(blocked.c_str()), "на месте файла — каталог");
        if (std::FILE* f = sys::openFile(inside.c_str(), "wb")) std::fclose(f);
        check(save::writeSaveFile(blocked, h, body) == save::SaveStatus::WriteError &&
                  sys::isDir(blocked.c_str()) && sys::isFile(inside.c_str()) &&
                  !sys::isFile((blocked + ".tmp").c_str()),
              "подмена не удалась — отказ, на месте всё прежнее, временный файл убран");
        sys::removeFile(inside.c_str());
        sys::removeDir(blocked.c_str());
        check(save::writeSaveFile(path, h, body) == save::SaveStatus::Ok && oldIntact() &&
                  !sys::isFile(tmp.c_str()),
              "после отказов запись снова удаётся, временного файла нет");
    }

    // Испортить байт тела: контрольная сумма обязана это заметить.
    {
        std::FILE* f = std::fopen(path.c_str(), "r+b");
        check(f != nullptr, "файл открывается на правку");
        if (f) {
            std::fseek(f, (long)save::SAVE_HEADER_SIZE + 4, SEEK_SET);
            const int c = std::fgetc(f);
            std::fseek(f, (long)save::SAVE_HEADER_SIZE + 4, SEEK_SET);
            std::fputc(c ^ 0x5A, f);
            std::fclose(f);
        }
        check(save::readSaveFile(path, 7, r, got) == save::SaveStatus::ChecksumMismatch &&
              got.empty(), "испорченное тело не читается");
    }
    {
        std::FILE* f = std::fopen(path.c_str(), "r+b");
        if (f) { std::fputc('X', f); std::fclose(f); }
        check(save::readSaveFile(path, 7, r, got) == save::SaveStatus::BadMagic,
              "чужой файл узнаётся по подписи");
    }
    std::remove(path.c_str());
    check(save::readSaveFile(path, 7, r, got) == save::SaveStatus::FileNotFound,
          "нет файла — так и сказано");
    check(std::strcmp(save::statusString(save::SaveStatus::ChecksumMismatch),
                      "Checksum mismatch") == 0, "у каждого исхода есть имя");
}

// Службы реестра: система, получившая только реестр, находит по типу
// то, что положил потребитель движка (игра — поселения для торговли).
void testRegistryServices() {
    group("ecs: службы реестра");
    struct First { int v = 1; };
    struct Second { int v = 2; };
    First a;
    Second b;
    ecs::Registry reg;
    check(reg.service<First>() == nullptr, "службы нет — nullptr, а не мусор");
    reg.setService(&a);
    reg.setService(&b);
    check(reg.service<First>() == &a && reg.service<Second>() == &b,
          "службы разных типов не путаются");
    reg.setService<First>(nullptr);
    check(reg.service<First>() == nullptr && reg.service<Second>() == &b,
          "снятая служба снята, другая на месте");
}

// ============================================================
// Каталог мира (DECISIONS Р10): манифест и части
// ============================================================
//
// Слот — каталог: неизменная часть не переписывается, изменённая
// ложится новым файлом, манифест заменяется последним и держит
// целостность, чужая или подменённая часть не читается.
void testWorldCatalog() {
    group("сохранение: каталог мира — манифест, части, только изменённое");
    const std::string dir = "build/hostcheck/engine_catalog_test";
    save::removeCatalog(dir);
    ::mkdir("build", 0775);
    ::mkdir("build/hostcheck", 0775);

    save::SlotMeta meta;
    meta.version = 5;
    meta.seed = 0xC47A106ull;
    meta.playtimeSec = 12;
    std::snprintf(meta.worldName, sizeof(meta.worldName), "%s", "Каталог");

    auto bytes = [](usize n, u8 salt) {
        std::vector<u8> v(n);
        for (usize i = 0; i < n; ++i) v[i] = (u8)(i * 31 + salt);
        return v;
    };
    std::vector<save::CatalogPart> parts = {
        { "world", bytes(300, 1) },
        { "participant_0", bytes(900, 2) },
        { "region_0_0", bytes(5000, 3) },
        { "region_-1_2", bytes(7000, 4) },
    };

    save::CatalogWriteStats st;
    check(save::writeCatalog(dir, meta, parts, &st) == save::SaveStatus::Ok &&
              st.written == 4 && st.kept == 0,
          "первая запись — все части");
    check(save::catalogComplete(dir) && save::catalogFiles(dir).size() == 5,
          "в каталоге манифест и четыре части");

    save::SlotMeta back;
    std::vector<save::CatalogPart> got;
    check(save::readCatalog(dir, 5, back, got) == save::SaveStatus::Ok && got.size() == 4 &&
              got[2].name == "region_0_0" && got[2].body == parts[2].body &&
              back.seed == meta.seed && std::strcmp(back.worldName, "Каталог") == 0,
          "прочитано то, что записано, и метаданные при нём");
    check(save::readCatalog(dir, 6, back, got) == save::SaveStatus::UnsupportedVersion,
          "чужая версия тел — честный отказ");

    // Предел суммы тел (CATALOG_MAX_BYTES; здесь — малый, в байтах
    // этого мира): мир читается целиком, и подобранный каталог из
    // тысяч сжатых частей не должен просить гигабайты.
    {
        const u64 total = 300 + 900 + 5000 + 7000;
        std::vector<std::string> was;
        sys::listDir(dir.c_str(), was);
        std::sort(was.begin(), was.end());
        std::vector<save::CatalogPart> bigger = parts;
        bigger[0].body = bytes(301, 1);
        check(save::writeCatalog(dir, meta, bigger, &st, true, total) ==
                  save::SaveStatus::WriteError,
              "мир больше предела не пишется");
        std::vector<std::string> now;
        sys::listDir(dir.c_str(), now);
        std::sort(now.begin(), now.end());
        check(now == was && save::readCatalog(dir, 5, back, got) == save::SaveStatus::Ok &&
                  got[0].body == parts[0].body,
              "и на диске не тронуто ничего — прежний мир цел");
        check(save::readCatalog(dir, 5, back, got, total - 1) ==
                  save::SaveStatus::CorruptedData && got.empty(),
              "сумма по манифесту больше предела — отказ до чтения частей");
        check(save::readCatalog(dir, 5, back, got, total) == save::SaveStatus::Ok &&
                  got.size() == 4,
              "ровно предел — читается");
        check(save::CATALOG_MAX_BYTES >= 4 * save::SAVE_PART_MAX_BYTES,
              "предел мира — несколько частей наибольшего размера");
    }

    // Меняется один регион — пишется один файл; прежний остаётся в
    // прошлом поколении (SAVE-004) и уходит со следующей записью.
    const std::vector<u8> region2Before = parts[2].body;
    parts[2].body[100] ^= 0x55;
    check(save::writeCatalog(dir, meta, parts, &st) == save::SaveStatus::Ok &&
              st.written == 1 && st.kept == 3 && st.removed == 0,
          "изменился один регион — записан он один, прежний его файл — в прошлом поколении");
    check(save::readCatalog(dir, 5, back, got) == save::SaveStatus::Ok &&
              got[2].body == parts[2].body, "и читается новый");
    check(save::catalogHasPrevious(dir) &&
              save::readCatalog(dir, 5, back, got, save::CATALOG_MAX_BYTES, true) == save::SaveStatus::Ok &&
              got.size() == 4 && got[2].body == region2Before,
          "прошлое поколение читается целиком — с прежним регионом");

    // Обрыв записи: части нового поколения на диске, манифест прежний.
    const std::vector<std::string> before = save::catalogFiles(dir);
    std::vector<save::CatalogPart> torn = parts;
    torn[0].body = bytes(333, 9);
    torn[3].body = bytes(10, 9);
    check(save::writeCatalog(dir, meta, torn, &st, false) == save::SaveStatus::Ok &&
              st.written == 2, "обрыв: две части записаны, манифест — нет");
    check(save::readCatalog(dir, 5, back, got) == save::SaveStatus::Ok &&
              got[0].body == parts[0].body && got[3].body == parts[3].body &&
              save::catalogFiles(dir) == before,
          "после обрыва читается прежний мир целиком — не половина нового");
    check(save::writeCatalog(dir, meta, parts, &st) == save::SaveStatus::Ok && st.removed == 3,
          "следующая запись убирает брошенные файлы и позапрошлое поколение — одно прошлое остаётся");

    // Новая версия игры пишет поверх слота старой: части с теми же телами
    // — тоже заново, со своей версией в заголовке. Иначе манифест новой
    // версии указал бы на части старой, и мир не прочитался бы.
    {
        save::SlotMeta newer = meta;
        newer.version = 6;
        check(save::writeCatalog(dir, newer, parts, &st) == save::SaveStatus::Ok &&
                  st.written == parts.size() && st.kept == 0,
              "другая версия поверх — все части заново, прежние не берутся");
        check(save::readCatalog(dir, 6, back, got) == save::SaveStatus::Ok && got.size() == parts.size(),
              "и мир новой версии читается целиком");
        check(save::writeCatalog(dir, meta, parts, &st) == save::SaveStatus::Ok &&
                  st.written == parts.size(),
              "обратно — тоже заново");
    }

    // Часть исчезла — мир не целый; убранная часть — не пишется снова и
    // остаётся только в прошлом поколении.
    parts.pop_back();
    check(save::writeCatalog(dir, meta, parts, &st) == save::SaveStatus::Ok &&
              st.written == 0 && save::catalogFiles(dir).size() == 4 &&
              save::readCatalog(dir, 5, back, got, save::CATALOG_MAX_BYTES, true) == save::SaveStatus::Ok &&
              got.size() == 4,
          "регион без правок ушёл из каталога — остался в прошлом поколении");

    // Подмена: файл части из другого поколения на месте нужного.
    {
        const std::vector<std::string> files = save::catalogFiles(dir);
        const std::string victim = dir + "/" + files[1];
        std::vector<save::CatalogPart> other = parts;
        other[0].body = bytes(300, 77);
        const std::string otherDir = dir + "_other";
        save::removeCatalog(otherDir);
        save::writeCatalog(otherDir, meta, other);
        const std::vector<std::string> ofiles = save::catalogFiles(otherDir);
        std::rename((otherDir + "/" + ofiles[1]).c_str(), victim.c_str());
        check(save::readCatalog(dir, 5, back, got) == save::SaveStatus::CorruptedData && got.empty(),
              "чужая часть на месте своей не читается, хоть сама и цела");
        save::removeCatalog(otherDir);
        save::writeCatalog(dir, meta, { { "world", bytes(1, 0) } });
        check(save::catalogComplete(dir), "каталог переписан заново");
    }

    // Прошлое поколение (аудит AA-готовности, SAVE-004): часть текущего
    // поколения испорчена на диске — мир не пропал, читается прошлое, и
    // оно становится текущим. Прошлое — одно: третья запись уносит
    // позапрошлое.
    {
        const std::string pd = dir + "_prev";
        save::removeCatalog(pd);
        const std::vector<save::CatalogPart> a = { { "world", bytes(40, 1) }, { "region_0_0", bytes(60, 2) } };
        std::vector<save::CatalogPart> b = a;
        b[1].body = bytes(61, 3);
        check(save::writeCatalog(pd, meta, a) == save::SaveStatus::Ok && !save::catalogHasPrevious(pd),
              "первая запись — прошлого поколения нет");
        check(save::writeCatalog(pd, meta, b) == save::SaveStatus::Ok && save::catalogHasPrevious(pd),
              "вторая — прежняя запись стала прошлым поколением");
        std::string region;
        for (const std::string& f : save::catalogFiles(pd))
            if (f.rfind("region_0_0.", 0) == 0) region = pd + "/" + f;
        if (std::FILE* f = std::fopen(region.c_str(), "r+b")) {
            std::fseek(f, -2, SEEK_END);
            const int c = std::fgetc(f);
            std::fseek(f, -2, SEEK_END);
            std::fputc(c ^ 0x5A, f);
            std::fclose(f);
        }
        check(!region.empty() && save::readCatalog(pd, 5, back, got) != save::SaveStatus::Ok,
              "часть текущего поколения испорчена — текущее не читается");
        check(save::readCatalog(pd, 5, back, got, save::CATALOG_MAX_BYTES, true) == save::SaveStatus::Ok &&
                  got.size() == 2 && got[1].body == a[1].body,
              "прошлое поколение читается — с прежним регионом");
        check(save::promotePreviousCatalog(pd) && save::readCatalog(pd, 5, back, got) == save::SaveStatus::Ok &&
                  got[1].body == a[1].body,
              "прошлое стало текущим");
        std::vector<save::CatalogPart> c = a;
        c[0].body = bytes(41, 4);
        check(save::writeCatalog(pd, meta, c, &st) == save::SaveStatus::Ok && st.removed == 1 &&
                  save::readCatalog(pd, 5, back, got, save::CATALOG_MAX_BYTES, true) == save::SaveStatus::Ok &&
                  got[0].body == a[0].body,
              "следующая запись: прошлое — то, что было текущим; испорченная часть убрана");

        // Другой мир поверх («Заменить мир?»): чужой мир прошлым поколением
        // не становится, а части с тем же телом пишутся заново — со своим
        // зерном в заголовке, иначе чтение отвергло бы их как чужие.
        save::SlotMeta otherWorld = meta;
        otherWorld.seed = meta.seed + 1;
        check(save::writeCatalog(pd, otherWorld, c, &st) == save::SaveStatus::Ok && st.kept == 0 &&
                  !save::catalogHasPrevious(pd) && save::readCatalog(pd, 5, back, got) == save::SaveStatus::Ok,
              "другой мир поверх: все части заново, прошлого поколения нет, мир читается");
        // Испорченный текущий манифест при целом прошлом поколении
        // (загрузка открыла прошлое, а сделать текущим не смогла):
        // прежнее — прошлое поколение, его файлы новая запись не затирает,
        // и оно остаётся прошлым (проверяющий, 1 ноября 2026).
        check(save::writeCatalog(pd, otherWorld, c) == save::SaveStatus::Ok && save::catalogHasPrevious(pd),
              "та же запись ещё раз — прошлое поколение есть");
        if (std::FILE* f = std::fopen((pd + "/" + save::CATALOG_MANIFEST).c_str(), "r+b")) {
            std::fseek(f, 20, SEEK_SET);
            std::fputc(0x7F, f);
            std::fclose(f);
        }
        std::vector<save::CatalogPart> d = c;
        d[1].body = bytes(62, 5);
        check(save::writeCatalog(pd, otherWorld, d, &st) == save::SaveStatus::Ok && save::catalogComplete(pd) &&
                  save::catalogHasPrevious(pd) &&
                  save::readCatalog(pd, 5, back, got, save::CATALOG_MAX_BYTES, true) == save::SaveStatus::Ok &&
                  got.size() == 2 && got[1].body == c[1].body,
              "поверх испорченного манифеста — прежнее из прошлого поколения, и оно цело");
        // Ни текущего, ни прошлого не прочесть: новое поколение — с номером
        // выше всех файлов на диске, чужие файлы не затираются, мир целый.
        for (const char* mf : { save::CATALOG_MANIFEST, save::CATALOG_MANIFEST_PREV })
            if (std::FILE* f = std::fopen((pd + "/" + mf).c_str(), "r+b")) {
                std::fseek(f, 20, SEEK_SET);
                std::fputc(0x7F, f);
                std::fclose(f);
            }
        check(save::writeCatalog(pd, otherWorld, c, &st) == save::SaveStatus::Ok && st.written == c.size() &&
                  save::readCatalog(pd, 5, back, got) == save::SaveStatus::Ok && got.size() == 2,
              "оба манифеста испорчены — мир пишется заново целиком и читается");
        save::removeCatalog(pd);
    }

    // Нечитаемый манифест без прошлого поколения: номер нового поколения —
    // выше всех файлов на диске, и оборванная запись не ложится поверх
    // прежних файлов частей (их ещё может спасти выгрузка).
    {
        const std::string gd = dir + "_gen";
        save::removeCatalog(gd);
        save::writeCatalog(gd, meta, { { "world", bytes(40, 1) } });
        const std::vector<std::string> was = save::catalogFiles(gd);
        const std::string first = was.size() == 2 ? gd + "/" + was[1] : std::string();
        auto fileBytes = [](const std::string& path) {
            std::string out;
            if (std::FILE* f = std::fopen(path.c_str(), "rb")) {
                char buf[4096];
                for (usize k; (k = std::fread(buf, 1, sizeof(buf), f)) > 0;) out.append(buf, k);
                std::fclose(f);
            }
            return out;
        };
        const std::string firstBytes = fileBytes(first);
        if (std::FILE* f = std::fopen((gd + "/" + save::CATALOG_MANIFEST).c_str(), "r+b")) {
            std::fseek(f, 20, SEEK_SET);
            std::fputc(0x7F, f);
            std::fclose(f);
        }
        std::vector<std::string> names;
        check(!first.empty() &&
                  save::writeCatalog(gd, meta, { { "world", bytes(40, 7) } }, &st, false) ==
                      save::SaveStatus::Ok &&
                  st.written == 1 && fileBytes(first) == firstBytes && sys::listDir(gd.c_str(), names) &&
                  std::count_if(names.begin(), names.end(), [](const std::string& nm) {
                      return nm.size() > 4 && nm.compare(nm.size() - 4, 4, ".vxp") == 0;
                  }) == 2,
              "манифест нечитаем, прошлого нет — новые части с новым номером, прежний файл цел");
        save::removeCatalog(gd);
    }

    // Манифест испорчен — мира нет; имя части не выведет за каталог.
    {
        std::FILE* f = std::fopen((dir + "/" + save::CATALOG_MANIFEST).c_str(), "r+b");
        if (f) { std::fseek(f, 20, SEEK_SET); std::fputc(0x7F, f); std::fclose(f); }
        check(!save::catalogComplete(dir) && save::catalogPresent(dir) &&
                  save::readCatalog(dir, 5, back, got) == save::SaveStatus::CorruptedData,
              "испорченный манифест — не мир, но каталог занят");
    }
    check(!save::validPartName("../evil") && !save::validPartName("A") &&
              !save::validPartName("") && save::validPartName("region_-3_7"),
          "имя части — только латиница, цифры, «_» и «-»");
    check(save::writeCatalog(dir, meta, { { "../x", {} } }) == save::SaveStatus::WriteError,
          "недопустимое имя части не пишется");

    save::removeCatalog(dir);
    check(!save::catalogPresent(dir) &&
              save::readCatalog(dir, 5, back, got) == save::SaveStatus::FileNotFound,
          "удалённый каталог — нет мира");
}

// Развёртка лестницы графики (render::LadderSweep): порядок глубин,
// что идёт в замер и итог «каждая ступень не дороже предыдущей» — по
// подставному времени кадра. Цену на настоящем Vulkan меряет прогон
// игры без окна в hostcheck («Лестница графики на lavapipe»).
// Развёртка заметности ступеней лестницы (render::LadderLook, ROADMAP
// 3.5.2): план снимков, цепочки параметра, контрольный повтор и порядок
// «однозначно во всех сценах» — на искусственных кадрах.
void testLadderLook() {
    group("render: заметность ступеней лестницы");
    using L = render::LadderLook;
    using namespace config;
    constexpr u32 W = 20, H = 10;
    // Кадр: серый, первые `n` точек сдвинуты на `by`.
    auto frame = [](u32 n, i32 by) {
        std::vector<u8> f(W * H * 4, 100);
        for (u32 i = 0; i < n && i < W * H; ++i)
            for (u32 c = 0; c < 3; ++c) f[i * 4 + c] = (u8)(100 + by);
        return f;
    };
    // Прогнать: `shotOf(scene, rung)` — кадр снимка ступени (-1 — выбранная
    // графика, -2 — повтор). Ступень снимка — по настройкам развёртки.
    auto run = [&](L& look, const std::vector<TuneStep>& ladder, u32 scenes, auto shotOf) {
        GraphicsSettings chosen;
        chosen.preset = GraphicsPreset::Maximum;
        applyPreset(chosen);
        look.start(ladder, scenes);
        u32 starts = 0;
        for (u32 f = 0; f < 10000 && look.active(); ++f) {
            if (look.takeSceneStart()) ++starts;
            if (!look.wantShot(L::WARM_SEC, false)) continue;
            // Какая ступень у этого снимка — по тому, что развёртка рисует.
            const GraphicsSettings g = look.settings(chosen);
            i32 rung = look.shot() == 0 ? -1 : -2;
            for (u32 i = 0; i < (u32)ladder.size() && rung == -2; ++i) {
                std::vector<TuneStep> chain;
                for (u32 k = 0; k <= i; ++k)
                    if (ladder[k].knob == ladder[i].knob) chain.push_back(ladder[k]);
                if (!sameQuality(g, chosen) && sameQuality(g, tuned(chosen, chain, (u32)chain.size())))
                    rung = (i32)i;
            }
            look.addShot(shotOf(look.scene(), rung), W, H);
        }
        return starts;
    };
    const std::vector<TuneStep> ladder = {
        { TuneKnob::Shadows, (i32)ShadowQuality::Low },
        { TuneKnob::Shadows, (i32)ShadowQuality::Off },
        { TuneKnob::Sky,     (i32)SkyQuality::Low },
    };
    // Тени Low — 10 точек, Off — ещё 10 сверх Low, небо — 100 точек.
    L look;
    const u32 starts = run(look, ladder, 2, [&](u32, i32 rung) {
        return rung == 0 ? frame(10, 20) : rung == 1 ? frame(20, 20) : rung == 2 ? frame(100, 20)
                                                                          : frame(0, 0);
    });
    char m[200];
    std::snprintf(m, sizeof m, "две сцены, снимков в сцене %u: выбранная, три ступени, повтор",
                  look.shotsPerScene());
    check(look.finished() && starts == 2 && look.shotsPerScene() == 5, m);
    check(std::fabs(look.changedPct(0, 0) - 5.f) < 0.01f && std::fabs(look.changedPct(1, 2) - 50.f) < 0.01f,
          "заметность ступени — доля сдвинутых точек от выбранной графики");
    check(std::fabs(look.changedPct(0, 1) - 5.f) < 0.01f,
          "звено цепочки — от предыдущего звена своего параметра, а не от выбранной");
    check(look.noisePct(0) == 0.f && look.noisePct(1) == 0.f && look.misordered().empty() && look.passed(),
          "повтор совпал, заметное — позже незаметного: проходит");

    // Заметное раньше незаметного во всех сценах — провал; хоть в одной
    // наоборот — вывод неоднозначен, не провал.
    const std::vector<TuneStep> skyFirst = {
        { TuneKnob::Sky,     (i32)SkyQuality::Low },
        { TuneKnob::Shadows, (i32)ShadowQuality::Low },
    };
    L bad;
    run(bad, skyFirst, 2, [&](u32, i32 rung) {
        return rung == 0 ? frame(100, 20) : rung == 1 ? frame(10, 20) : frame(0, 0);
    });
    check(bad.misordered() == std::vector<std::pair<u32, u32>>({ { 0u, 1u } }) && !bad.passed(),
          "ступень, во всех сценах заметнее более поздней, названа");
    L mixed;
    run(mixed, skyFirst, 2, [&](u32 s, i32 rung) {
        if (rung == 0) return frame(s == 0 ? 100 : 0, 20);   // ночью неба не видно
        return rung == 1 ? frame(10, 20) : frame(0, 0);
    });
    check(mixed.misordered().empty(), "сцены расходятся — порядок не решается замером");
    // Дальность — в конце при любой заметности.
    const std::vector<TuneStep> sightFirst = {
        { TuneKnob::ViewDistance, TUNE_MIN_VIEW_DISTANCE },
        { TuneKnob::Sky,          (i32)SkyQuality::Low },
    };
    L sight;
    run(sight, sightFirst, 1, [&](u32, i32 rung) {
        return rung == 0 ? frame(100, 20) : rung == 1 ? frame(10, 20) : frame(0, 0);
    });
    check(sight.misordered().empty(), "дальность с видом картинки не сравнивается");
    // Повтор разошёлся с первым кадром — замер шумит.
    L noisy;
    run(noisy, ladder, 1, [&](u32, i32 rung) { return rung == -2 && noisy.shot() > 0 ? frame(5, 20)
                                                                                     : frame(0, 0); });
    check(noisy.noisePct(0) > L::NOISE_PCT && !noisy.passed(), "шумный повтор — провал");
    // Пока сцена идёт, мир не стоит и снимков нет.
    L warm;
    warm.start(ladder, 1);
    check(!warm.worldFrozen() && !warm.wantShot(L::WARM_SEC * 0.5f, false) && !warm.worldFrozen(),
          "сцена сперва идёт: мир не стоит, снимков нет");
}

void testLadderSweep() {
    group("render: развёртка лестницы графики");
    using S = render::LadderSweep;
    const f32 dt = S::SLICE_SEC;   // один кадр закрывает время отрезка

    // Прогнать развёртку: цена глубины d — cost(d), busy(f) — догружает
    // ли мир кадр f. В order — глубина каждого кадра.
    auto run = [&](S& s, u32 steps, auto cost, auto busy, std::vector<u32>* order) {
        s.start(steps);
        for (u32 f = 0; f < 100000 && s.active(); ++f) {
            if (order) order->push_back(s.depth());
            s.tick(dt, cost(s.depth()), true, busy(f));
        }
    };
    auto falling = [](u32 d) { return 20.f - 2.f * (f32)d; };
    auto never   = [](u32)   { return false; };

    S s;
    std::vector<u32> order;
    run(s, 3, falling, never, &order);
    check(s.finished() && !s.active() && s.depth() == 0,
          "развёртка кончается сама и отдаёт кадру выбранную графику");
    std::vector<u32> path;
    for (u32 d : order) if (path.empty() || path.back() != d) path.push_back(d);
    check(path == std::vector<u32>({ 0, 1, 2, 3, 2, 1, 0 }),
          "глубины идут змейкой: вниз по лестнице и обратно");
    bool counted = true;
    for (u32 d = 0; d <= 3; ++d)
        if (s.samples(d) != S::ROUNDS * S::SLICE_FRAMES || s.medianMs(d) != falling(d))
            counted = false;
    check(counted, "каждая глубина меряется в каждом круге своими кадрами");
    check(s.costlier().empty() && s.passed(), "лестница, где каждая ступень дешевле, проходит");

    // Разгон не идёт в замер: первые кадры после смены глубины — с
    // прежней графикой.
    {
        S w;
        w.start(1);
        for (u32 f = 0; f < S::WARMUP_FRAMES; ++f) w.tick(dt, 999.f, true, false);
        for (u32 f = 0; f < S::SLICE_FRAMES; ++f) w.tick(dt, 10.f, true, false);
        check(w.samples(0) == S::SLICE_FRAMES && w.medianMs(0) == 10.f,
              "кадры разгона в замер не идут");
    }

    // Ступень, после которой кадр дороже, — провал; шум — нет.
    {
        S b;
        run(b, 4, [](u32 d) { return d == 2 ? 30.f : 20.f - (f32)d; }, never, nullptr);
        check(b.costlier() == std::vector<u32>({ 2 }), "ступень дороже предыдущей названа");
        S n;
        run(n, 2, [](u32 d) { return d == 1 ? 20.f * (1.f + S::NOISE_FRAC * 0.5f) : 20.f; },
            never, nullptr);
        check(n.costlier().empty(), "разброс в пределах шума — не провал");
        // Всплеск чужой нагрузки — в одном круге: по общей медиане
        // ступень «дорожала», по кругам — нет.
        S spike;
        spike.start(2);
        for (u32 f = 0; f < 100000 && spike.active(); ++f) {
            const u32 d = spike.depth();
            const f32 ms = d == 1 && spike.round() == 1 ? 30.f : 20.f - (f32)d;
            spike.tick(dt, ms, true, false);
        }
        check(spike.medianMs(1) > spike.medianMs(0) * (1.f + S::NOISE_FRAC) &&
                  spike.roundMedianMs(1, 0) == 19.f && spike.roundMedianMs(1, 1) == 30.f &&
                  spike.costlier().empty() && spike.passed(),
              "ступень дороже только в одном круге — всплеск, а не провал");
        // Глубины померены в разных кругах (в другом — догрузка мира до
        // SLICE_MAX_SEC): сравнивать нечего по кругам — общие медианы.
        S apart;
        apart.start(1);
        for (u32 f = 0; f < 100000 && apart.active(); ++f) {
            const u32 d = apart.depth(), r = apart.round();
            const bool busy = (d == 0 && r == 0) || (d == 1 && r == 1);
            apart.tick(dt, d == 1 ? 30.f : 20.f, true, busy);
        }
        check(apart.roundMedianMs(0, 0) == 0.f && apart.roundMedianMs(1, 1) == 0.f &&
                  apart.unmeasured().empty() && apart.costlier() == std::vector<u32>({ 1 }),
              "глубины без общего круга сравниваются по общим медианам");
    }

    // Кадры догрузки мира — мимо замера, и следом за ними — на время
    // отставания: время GPU приходит на LAG_FRAMES кадров позже.
    {
        S l;
        l.start(1);
        for (u32 f = 0; f < S::WARMUP_FRAMES; ++f) l.tick(dt, 999.f, true, false);
        l.tick(dt, 777.f, true, true);                                   // догрузка
        for (u32 f = 1; f < S::WARMUP_FRAMES; ++f) l.tick(dt, 555.f, true, false);
        for (u32 f = 0; f < S::SLICE_FRAMES; ++f) l.tick(dt, 10.f, true, false);
        check(l.samples(0) == S::SLICE_FRAMES && l.medianMs(0) == 10.f,
              "догрузка и отставание её замера — мимо счёта");
        check(S::WARMUP_FRAMES > S::LAG_FRAMES && S::LAG_FRAMES > vk::Context::MAX_FRAMES,
              "разгон длиннее отставания замера, а оно — кадров в полёте");
        S g;
        run(g, 2, [](u32 d) { return 20.f - 2.f * (f32)d; }, [](u32 f) { return f % 40u < 3u; },
            nullptr);
        bool clean = g.finished() && g.passed();
        for (u32 d = 0; d <= 2; ++d) if (g.medianMs(d) != 20.f - 2.f * (f32)d) clean = false;
        check(clean, "мир то догружается, то нет — каждая глубина всё равно померена");
        S stuck;
        run(stuck, 1, falling, [](u32) { return true; }, nullptr);
        check(stuck.finished() && stuck.samples(0) == 0 && !stuck.unmeasured().empty() &&
                  !stuck.passed(),
              "вечная догрузка не держит развёртку, но и не проходит: замера нет");
    }
}

// Развёртка проходов (render::PassSweep) проверяется по своим данным, а
// не по тексту: текстовая проверка сверяла маски с числами 0x09, 0x49,
// 0x08 — и продержала их в неизменности, когда проход травы убрали и
// биты сдвинулись. Замер на телефоне после этого мерил под именем
// «только небо» воду, под «интерфейсом» — пустой бит, а небо приписал
// «существам и воде».
void testPassSweepMasks() {
    group("render: маски развёртки проходов");
    using S    = render::PassSweep;
    using Pass = S::Pass;
    const auto& st = S::STEPS;
    auto bits = [](u32 m) { u32 n = 0; for (; m; m &= m - 1) ++n; return n; };

    check(S::ALL == (1u << vk::Context::GPU_PASSES) - 1u, "«все проходы» — ровно по числу проходов");
    check(config::EngineSettings{}.renderPasses == S::ALL,
          "render_passes по умолчанию — те же все проходы");
    bool inRange = true;
    for (u32 i = 0; i < S::STEP_COUNT; ++i)
        if (st[i].mask & ~S::ALL) {
            std::printf("       ступень «%s»: бит вне проходов (маска 0x%X)\n", st[i].name, st[i].mask);
            inRange = false;
        }
    check(inRange, "ни одна ступень не включает несуществующий проход");

    check(st[0].mask == S::ALL && st[0].shading == 0 && st[0].farFirst == 0,
          "опорная ступень — первая и рисует всё как в игре");
    check(st[1].mask == 0, "за ней пустой кадр");
    check(S{}.mask() == S::ALL, "без развёртки кадр рисует всё");

    // Накопительный ярус: каждая ступень включает прошлую и что-то
    // добавляет — проход или полную математику фрагмента. Ступень,
    // которая не добавила ничего, печатает шум под чужим именем.
    check(S::CUMUL_FIRST == 2 && S::CUMUL_LAST < S::SOLO_FIRST && S::SOLO_FIRST < S::ORDER_FIRST &&
          S::ORDER_FIRST < S::STEP_COUNT, "ярусы размечены по порядку");
    check(st[S::CUMUL_LAST].mask == S::ALL, "лестница доходит до всех проходов");
    check(st[S::CUMUL_FIRST].mask == render::passBit(Pass::Terrain) &&
          st[S::CUMUL_FIRST].shading == 1 && st[S::CUMUL_FIRST + 1].shading == 0,
          "лестница начинается с ландшафта: сперва без света, потом целиком");
    bool ladder = true;
    for (u32 i = S::CUMUL_FIRST + 1; i <= S::CUMUL_LAST; ++i) {
        const u32 prev = st[i - 1].mask, cur = st[i].mask;
        const bool grows = (cur & prev) == prev &&
                           (cur != prev || st[i].shading < st[i - 1].shading);
        if (!grows) {
            std::printf("       ступень «%s» не добавляет к «%s»\n", st[i].name, st[i - 1].name);
            ladder = false;
        }
    }
    check(ladder, "каждая ступень лестницы включает прошлую и что-то добавляет");

    // Подпись «что добавил» обязана совпадать с добавленным битом.
    auto added = [&](const char* adds) -> u32 {
        for (u32 i = S::CUMUL_FIRST + 1; i <= S::CUMUL_LAST; ++i)
            if (std::strcmp(st[i].adds, adds) == 0) return st[i].mask & ~st[i - 1].mask;
        return ~0u;
    };
    check(added("небо") == render::passBit(Pass::Sky), "ступень «небо» добавляет проход неба");
    check(added("интерфейс") == render::passBit(Pass::Ui),
          "ступень «интерфейс» добавляет проход интерфейса");
    check(added("существа, вода, контур") ==
              (render::passBit(Pass::Entities) | render::passBit(Pass::Water) |
               render::passBit(Pass::Overlay)),
          "последняя ступень добавляет существ, воду и контур — и больше ничего");

    // Выключение по одному: снят ровно один проход.
    bool offOne = S::CUMUL_LAST + 1 < S::SOLO_FIRST;
    for (u32 i = S::CUMUL_LAST + 1; i < S::SOLO_FIRST; ++i)
        offOne = offOne && bits(S::ALL & ~st[i].mask) == 1 && st[i].shading == 0;
    check(offOne, "ярус выключения по одному снимает ровно один проход");
    check(st[S::CUMUL_LAST + 1].mask == (S::ALL & ~render::passBit(Pass::Terrain)),
          "и это ландшафт");

    // В одиночку: ровно один проход. Мутация «SOLO_FIRST на ступень
    // дальше» делала ярус пустым, и ступень печаталась разностью с
    // опорным — ровно тем враньём, ради которого ярус заведён.
    bool solo = true;
    for (u32 i = S::SOLO_FIRST; i < S::ORDER_FIRST; ++i)
        solo = solo && bits(st[i].mask) == 1 && st[i].shading == 0 && st[i].farFirst == 0;
    check(solo, "ярус «в одиночку» рисует ровно один проход");
    check(st[S::SOLO_FIRST].mask == render::passBit(Pass::Sky) &&
              std::strcmp(st[S::SOLO_FIRST].name, "только небо") == 0,
          "«только небо» рисует небо");
    check(bits(st[S::SOLO_FIRST - 1].mask) != 1, "SOLO_FIRST указывает на первую одиночную ступень");

    // Дальние первыми: пара отличается от своей только порядком.
    bool paired = true, orderOnly = true;
    for (u32 i = S::ORDER_FIRST; i < S::STEP_COUNT; ++i) {
        const u32 ref = S::CUMUL_FIRST + (i - S::ORDER_FIRST);
        if (ref > S::CUMUL_LAST || st[i].mask != st[ref].mask || st[i].shading != st[ref].shading ||
            st[i].farFirst != 1 || st[ref].farFirst != 0)
            paired = false;
    }
    for (u32 i = 0; i < S::ORDER_FIRST; ++i) orderOnly = orderOnly && st[i].farFirst == 0;
    check(paired, "каждая ступень «дальние первыми» отличается от пары только порядком");
    check(orderOnly, "обратный порядок только в своём ярусе");
}

// Случайность симуляции по ключам (sim/keyed_random.h). Решение —
// функция ключа: то же зерно, поток, чей, такт и номер броска — то же
// число, и порядок, в котором сущности тянут числа, на него не влияет.
void testKeyedRandom() {
    group("sim: случайность по ключам");
    using namespace sim;

    // ---- 1. Тот же ключ — то же число, любая часть ключа меняет его ----
    const u64 k = randomKey(7, 1, 42, 100, 3);
    check(k == randomKey(7, 1, 42, 100, 3), "тот же ключ — то же число");
    check(k != randomKey(8, 1, 42, 100, 3) && k != randomKey(7, 2, 42, 100, 3) &&
          k != randomKey(7, 1, 43, 100, 3) && k != randomKey(7, 1, 42, 101, 3) &&
          k != randomKey(7, 1, 42, 100, 4),
          "зерно, поток, чей, такт и номер броска — каждый меняет число");
    check(subKey(k, 0) != subKey(k, 1) && subKey(k, 0) != k, "броски одного решения различны");
    // Перестановка частей — другой ключ: «чей 1, такт 2» и «чей 2, такт 1»
    // — разные решения.
    check(randomKey(7, 1, 1, 2) != randomKey(7, 1, 2, 1), "части ключа не переставляются");

    // ---- 2. Диапазоны ----
    bool unitOk = true, belowOk = true, betweenOk = true, rangeOk = true;
    f64 sum = 0.0;
    u32 hist[7] = {};
    constexpr u32 N = 20000;
    for (u32 i = 0; i < N; ++i) {
        const u64 x = randomKey(1, 9, i, 0);
        const f32 u = unitOf(x);
        unitOk = unitOk && u >= 0.f && u < 1.f;
        sum += u;
        const u32 b = belowOf(x, 7);
        belowOk = belowOk && b < 7;
        if (b < 7) ++hist[b];
        const i32 w = betweenOf(subKey(x, 1), -2, 2);
        betweenOk = betweenOk && w >= -2 && w <= 2;
        const f32 r = rangeOf(subKey(x, 2), 3.f, 8.f);
        rangeOk = rangeOk && r >= 3.f && r < 8.f;
    }
    check(unitOk, "доля — в [0, 1), единицы не бывает");
    check(belowOk && betweenOk && rangeOk, "целое и число с плавающей точкой не выходят за пределы");
    const f64 mean = sum / N;
    char m[160];
    std::snprintf(m, sizeof(m), "доли ровные: среднее %.4f", mean);
    check(mean > 0.49 && mean < 0.51, m);
    u32 lo = N, hi = 0;
    for (u32 h : hist) { lo = std::min(lo, h); hi = std::max(hi, h); }
    std::snprintf(m, sizeof(m), "выбор из семи ровный: от %u до %u на корзину", lo, hi);
    check(lo > N / 7 * 9 / 10 && hi < N / 7 * 11 / 10, m);
    check(!chanceOf(k, 0.f) && chanceOf(k, 1.f), "вероятность 0 — никогда, 1 — всегда");
    check(betweenOf(k, 5, 5) == 5 && belowOf(k, 0) == 0, "вырожденные пределы");

    // ---- 3. Сущность в такте: зерно и такт — из реестра ----
    ecs::Registry reg;
    const ecs::Entity a = reg.create(), b = reg.create();
    reg.sim() = { 11, 500 };
    const u64 ka = entityKey(reg, 3, a), kb = entityKey(reg, 3, b);
    check(ka == randomKey(11, 3, reg.stableId(a), 500) && ka != kb,
          "ключ сущности — зерно и такт реестра и её устойчивый номер");
    // Порядок обхода: вторая сущность, спросившая первой, получает то же.
    const u64 kb2 = entityKey(reg, 3, b), ka2 = entityKey(reg, 3, a);
    check(ka2 == ka && kb2 == kb, "порядок, в котором спрашивают, на число не влияет");
    reg.sim().tick = 501;
    check(entityKey(reg, 3, a) != ka, "в следующем такте — другое решение");
    // Устойчивый номер из ключа — одно и то же решение в любом реестре.
    ecs::Registry other;
    other.create();                               // сдвинуть счёт
    const ecs::Entity a2 = other.create();
    const u64 keyed = ecs::keyedStableId(1, 77);
    reg.setStableId(a, keyed);
    other.setStableId(a2, keyed);
    other.sim() = reg.sim();
    check(entityKey(reg, 3, a) == entityKey(other, 3, a2),
          "житель с тем же ключом решает одинаково в любом сеансе");
}

// Проверки по подстроке имени (как у проверок игры): без аргументов — все.
static int    g_argc = 0;
static char** g_argv = nullptr;
static bool wanted(const char* name) {
    if (g_argc <= 1) return true;
    for (int i = 1; i < g_argc; ++i)
        if (std::strstr(name, g_argv[i])) return true;
    return false;
}
#define RUN(f) do { if (wanted(#f)) f(); } while (0)

// ------------------------------------------------------------
// Клавиши — по месту, с именами для файла настроек (К5, W3, W4).
// ------------------------------------------------------------
// ------------------------------------------------------------
// Правки растений (ROADMAP 3.4.14, шаг 1)
//
// Растение в чанке — запись, а не блок. Сорванное и срезанное помнит
// хранилище правок мира: по месту и виду, со сроком по часам мира.
// Чанк, построенный заново (выгрузка, загрузка), получает правку при
// генерации; правка, вернувшая растение к исходному, исчезает; срок
// вышел — растение отрастает тем, каким было; запись и чтение
// сохраняют всё, а исходный вариант узнаётся из самого мира.
// ------------------------------------------------------------
namespace {
/// Ровное место и три растения в каждом чанке: виды 1, 2, 3 в
/// колонках x = 4, 9, 14 (z = 7) на высоте 10, варианты 0, 2, 4.
class FloraSource final : public world::WorldSource {
public:
    u64 seed() const override { return 11; }
    void generate(world::Chunk& c) const override {
        c.flora.clear();
        for (u8 i = 0; i < 3; ++i) {
            world::FloraInstance f;
            f.lx = (u8)(4 + i * 5);
            f.lz = 7;
            f.y = 10;
            f.kind = (world::FloraKind)(i + 1);
            f.variant = (u8)(i * 2);
            f.size = 0;
            c.flora.push_back(f);
        }
    }
    void models(const world::Chunk& c, const world::ChunkNeighbors&,
                std::vector<world::FloraInstance>& out) const override {
        for (const world::FloraInstance& f : c.flora)
            if (f.variant != world::FLORA_GONE) out.push_back(f);
    }
    i32 surfaceHeight(i32, i32) const override { return 10; }
    u16 boundaryBlock() const override { return 1; }
};

/// Вариант растения вида k в колонке (lx, 7) чанка (0, 0); −1 — чанк
/// не построен, −2 — такой записи нет.
i32 floraVariantAt(const world::VoxelWorld& w, i32 lx, world::FloraKind k) {
    std::vector<world::FloraInstance> fl;
    if (!w.floraOf({ 0, 0 }, fl)) return -1;
    for (const world::FloraInstance& f : fl)
        if (f.lx == lx && f.lz == 7 && f.kind == k) return f.variant;
    return -2;
}

void settleWorld(const world::VoxelWorld& w) { (void)settleJobs(w); }
} // namespace

void testFloraEdits() {
    group("мир и сохранение: правки растений");
    using world::FloraKind;
    const FloraKind K1 = (FloraKind)1, K2 = (FloraKind)2;
    constexpr u8 GONE = world::FLORA_GONE;

    jobs::gJobs.start(2);
    {
        world::VoxelWorld w(std::make_unique<FloraSource>(), 1);
        save::WorldDeltaStore deltas;
        deltas.attach(w);
        w.getChunk(0, 0);
        settleWorld(w);
        check(floraVariantAt(w, 4, K1) == 0 && floraVariantAt(w, 9, K2) == 2,
              "растения стоят, как их поставил источник");

        deltas.setClock(100.0);
        u8 old = 99;
        check(w.editFlora(4, 10, 7, K1, GONE, 50.0, &old) && old == 0,
              "сорвано: правка нашла запись и сказала, что там было");
        check(!w.editFlora(4, 11, 7, K1, GONE, 50.0), "на другой высоте записи нет");
        check(!w.editFlora(4, 10, 7, K2, GONE, 50.0), "и другого вида на этом месте нет");
        check(!w.editFlora(40, 10, 7, K1, GONE, 50.0), "в непостроенном чанке правки нет");
        check(w.editFlora(9, 10, 7, K2, 3, 20.0), "куст обобран: вариант сменился");
        check(floraVariantAt(w, 4, K1) == GONE && floraVariantAt(w, 9, K2) == 3,
              "в чанке — обе правки");
        check(deltas.totalFloraMods() == 2 && deltas.chunkCount() == 1,
              "хранилище помнит обе, в одном чанке");

        // Вернули к исходному — правки больше нет; обобрали снова.
        check(w.editFlora(9, 10, 7, K2, 2, 20.0) && deltas.totalFloraMods() == 1,
              "вернули прежний вариант — правка ушла из хранилища");
        check(w.editFlora(9, 10, 7, K2, 3, 20.0) && deltas.totalFloraMods() == 2,
              "обобрали снова — правка вернулась");

        // Запись и чтение: всё на месте, и запись та же после чтения.
        save::ByteWriter wr;
        deltas.write(wr);
        save::WorldDeltaStore loaded;
        save::ByteReader rd(wr.data());
        check(loaded.read(rd) && loaded.totalFloraMods() == 2, "правки растений прочитаны");
        save::ByteWriter wr2;
        loaded.write(wr2);
        check(wr2.data() == wr.data(), "и записываются так же, как до чтения");

        // Мир с тем же источником: чанк строится уже с правками.
        world::VoxelWorld w2(std::make_unique<FloraSource>(), 1);
        loaded.attach(w2);
        w2.getChunk(0, 0);
        settleWorld(w2);
        check(floraVariantAt(w2, 4, K1) == GONE && floraVariantAt(w2, 9, K2) == 3,
              "чанк, построенный заново, получил правки при генерации");
        check(floraVariantAt(w2, 14, (FloraKind)3) == 4, "нетронутое растение — как было");

        // Сроки — от часов при правке (100): обобранный куст — к 120,
        // сорванное — к 150.
        std::vector<save::FloraRegrowth> due;
        loaded.regrow(119.0, due);
        check(due.empty() && loaded.totalFloraMods() == 2, "до срока ничего не отросло");
        loaded.regrow(120.0, due);
        check(due.size() == 1 && due[0].wx == 9 && due[0].y == 10 && due[0].wz == 7 &&
              due[0].kind == 2 && due[0].variant == 2,
              "к сроку куст отрастает тем вариантом, что был по генерации");
        for (const save::FloraRegrowth& r : due)
            w2.restoreFlora(r.wx, r.y, r.wz, (FloraKind)r.kind, r.variant);
        check(floraVariantAt(w2, 9, K2) == 2 && loaded.totalFloraMods() == 1,
              "в чанке куст снова с ягодами, правки нет");
        loaded.regrow(1000.0, due);
        check(due.size() == 1 && due[0].variant == 0, "сорванное отросло");
        check(loaded.totalFloraMods() == 0 && loaded.chunkCount() == 0,
              "хранилище пусто: отросшее в сохранение не пишется");

        // Чанк из сохранения не строился — правка с вышедшим сроком
        // просто забывается: он встанет из зерна.
        save::WorldDeltaStore cold;
        save::ByteReader rd2(wr.data());
        check(cold.read(rd2), "сохранение прочитано ещё раз");
        cold.regrow(1e6, due);
        check(due.empty() && cold.totalFloraMods() == 0,
              "правка непостроенного чанка с вышедшим сроком забыта без возврата");

        // Правка растения, которого генератор здесь больше не ставит,
        // забывается при постройке чанка.
        save::WorldDeltaStore stray;
        stray.recordFlora(20, 10, 7, 9, GONE, 0, 100.0);
        auto chunk = std::make_unique<world::Chunk>();
        FloraSource().generate(*chunk);
        stray.applyTo({ 0, 0 }, *chunk);
        check(stray.totalFloraMods() == 0 && stray.chunkCount() == 0,
              "правка растения, которого нет, ушла при постройке");

        // Порча: колонка за краем чанка — чтение не верит такому файлу.
        // Тот же файл с колонкой в чанке читается: отказ — из-за неё.
        auto oneMod = [&](u8 lx) {
            save::ByteWriter f;
            f.varU32(1);
            f.writeI32(0);
            f.writeI32(0);
            f.varU32(0);
            f.varU32(1);
            f.writeU8(lx);
            f.writeU8(7);
            f.writeU16(10);
            f.writeU8(1);
            f.writeU8(GONE);
            f.writeF64(5.0);
            return f;
        };
        const save::ByteWriter good = oneMod(4), bad = oneMod(40);
        save::WorldDeltaStore fine, broken;
        save::ByteReader rdGood(good.data()), rd3(bad.data());
        check(fine.read(rdGood) && fine.totalFloraMods() == 1,
              "тот же файл с колонкой в чанке читается");
        check(!broken.read(rd3), "правка за краем чанка — испорченный файл");

        // Предел правок растений чанка — один при записи и чтении:
        // лишняя не записывается, и записанное читается.
        save::WorldDeltaStore full;
        for (i32 y = 0; y < 4; ++y)
            for (i32 z = 0; z < 32; ++z)
                for (i32 x = 0; x < 32; ++x) full.recordFlora(x, y, z, 1, GONE, 0, 100.0);
        check(!full.recordFlora(0, 4, 0, 1, GONE, 0, 100.0) && full.totalFloraMods() == 4096,
              "правка сверх предела чанка не записана — и хранилище об этом говорит");
        save::ByteWriter wrFull;
        full.write(wrFull);
        save::WorldDeltaStore fullBack;
        save::ByteReader rdFull(wrFull.data());
        check(fullBack.read(rdFull) && fullBack.totalFloraMods() == 4096,
              "чанк с правками до предела читается");

        // Правку сверх предела мир отменяет: иначе после выгрузки чанка
        // растение вернулось бы, а собранное осталось у игрока.
        {
            world::VoxelWorld w3(std::make_unique<FloraSource>(), 1);
            save::WorldDeltaStore packed;
            packed.attach(w3);
            w3.getChunk(0, 0);
            settleWorld(w3);
            for (i32 y = 20; y < 24; ++y)
                for (i32 z = 0; z < 32; ++z)
                    for (i32 x = 0; x < 32; ++x) packed.recordFlora(x, y, z, 9, GONE, 0, 100.0);
            check(floraVariantAt(w3, 4, K1) == 0 && packed.totalFloraMods() == 4096,
                  "чанк построен, у хранилища — предел правок");
            check(!w3.editFlora(4, 10, 7, K1, GONE, 50.0) && floraVariantAt(w3, 4, K1) == 0 &&
                  packed.totalFloraMods() == 4096,
                  "правка сверх предела отменена: растение стоит, правок не прибавилось");
        }
    }
    jobs::gJobs.stop();
}

void testKeyCodeNames() {
    group("platform: имена клавиш");
    using platform::KeyCode;
    u32 bad = 0, dupes = 0;
    for (u16 i = 1; i < (u16)KeyCode::Count; ++i) {
        const char* n = platform::keyCodeName((KeyCode)i);
        if (!n || !*n || std::strcmp(n, "?") == 0 ||
            platform::keyCodeByName(n) != (KeyCode)i) ++bad;
        for (u16 j = 1; j < i; ++j)
            if (std::strcmp(n, platform::keyCodeName((KeyCode)j)) == 0) ++dupes;
        for (const char* c = n; *c; ++c)
            if ((unsigned char)*c < 0x21 || (unsigned char)*c > 0x7E) ++bad;
    }
    check(bad == 0, "у каждой клавиши имя латиницей без пробелов, и по нему она находится");
    check(dupes == 0, "имена не повторяются");
    check(platform::keyCodeByName("nonsense") == KeyCode::Unknown &&
          platform::keyCodeByName("") == KeyCode::Unknown &&
          platform::keyCodeByName(nullptr) == KeyCode::Unknown, "незнакомое имя — Unknown");
    check(std::strcmp(platform::keyCodeName(KeyCode::Count), "?") == 0, "за краем — «?»");
}

int main(int argc, char** argv) {
    g_argc = argc;
    g_argv = argv;
    std::printf("hostcheck: проверки движка\n");
    RUN(testNoise);
    RUN(testRegistry);
    RUN(testMemory);
    RUN(testJobSystem);
    RUN(testSaveFormat);
    RUN(testDayCycle);
    RUN(testRenderPassSync);
    RUN(testBufferMapContract);
    RUN(testFailedUploadGoesBackToTheQueue);
    RUN(testFrameBudgetControllers);
    RUN(testShadowCascades);
    RUN(testPassSweepMasks);
    RUN(testLadderSweep);
    RUN(testLadderLook);
    RUN(testClipboardLogTrimming);
    RUN(testDebugMetricsAggregation);
    RUN(testDebugThresholds);
    RUN(testLogRing);
    RUN(testDetMath);
    RUN(testRayBox);
    RUN(testCrashReportNamesBuild);
    RUN(testSystemInfo);
    RUN(testUiTapSurvivesRedraw);
    RUN(testFacingTurnsSmoothly);
    RUN(testRigResolveRotatesParts);
    RUN(testPngIsReadableByOthers);
    RUN(testIsoSnapshotIsTerrainOnlyAndTimeless);
    RUN(testIsoChunksAndFileName);
    RUN(testIsoProjectionIsTrulyIsometric);
    RUN(testIsoAreaAndOrientation);
    RUN(testHumanoidRigIsWholeBody);
    RUN(testVulkanGuards);
    RUN(testSwapchainFitsSurface);
    RUN(testDeviceChoice);
    RUN(testValidationOnRequest);
    RUN(testSurfaceFormatChoice);
    RUN(testDesktopPadAndWindow);
    RUN(testSingleInstanceLock);
    RUN(testWorldWaitsRunningTask);
    RUN(testVoxelLayers);
    RUN(testChunkPool);
    RUN(testFloraEdits);
    RUN(testUiGeometry);
    RUN(testHeadlessPlatform);
    RUN(testFixedStep);
    RUN(testStableIds);
    RUN(testKeyedRandom);
    RUN(testCommandQueue);
    RUN(testParticipantHelpers);
    RUN(testTomlData);
    RUN(testDictionary);
    RUN(testSaveFile);
    RUN(testWorldCatalog);
    RUN(testRegistryServices);
    RUN(testKeyCodeNames);
    RUN(testViewRangeWithinMemory);
    return summary();
}
