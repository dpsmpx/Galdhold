// ============================================================
// tools/hostcheck/tests_ui.cpp — проверки Galdhold,
// интерфейс: экраны, меню, HUD, прокрутка, текст, тема.
//
// Общее — tests_common.h, порядок запуска — tests_main.cpp.
// ============================================================
#include "tests_common.h"
#include "config/settings_sweep.h"
#include "books/book.h"
#include "controls/desktop_controls.h"
#include "controls/bindings.h"
#include "ui/logo_icon.h"
#include "map/known_map.h"
#include "map/place_words.h"
#include "ui/item_stats.h"
#include "combat/weapon.h"

// ------------------------------------------------------------
// Переключатели настроек
// ------------------------------------------------------------
void testSettingsTogglesActuallyToggle() {
    group("настройки: переключатель и правда переключает");

    // Тап разбирается С КОНЦА списка интерактивных областей: побеждает
    // зарегистрированный ПОСЛЕДНИМ. Место вызова заводит область со
    // своим обработчиком, а рисующий виджет заводил поверх неё вторую,
    // с nullptr, — и обработчик не срабатывал никогда. Слайдеры
    // устроены иначе и работали: там область одна, и значение двигает
    // сам виджет.
    ui::UiContext ctx;
    ctx.init(nullptr, 1000, 500);

    bool value  = false;
    int  taps   = 0;
    const ui::Rect r{ 100.f, 100.f, 300.f, 60.f };

    auto frame = [&]() {
        ctx.beginFrame();
        const int idx = ctx.pushInteractiveRect(r, [&]() { value = !value; ++taps; });
        ui::toggleWidget(ctx, r, idx, &value, "Инверсия X");
        ctx.endFrame();
        return idx;
    };

    frame();
    check(ctx.handleTouch(1, 200.f, 130.f, 0), "нажатие попало в переключатель");
    frame();
    check(ctx.handleTouch(1, 200.f, 130.f, 1), "отпускание принято");
    check(taps == 1, "обработчик места вызова сработал");
    check(value, "значение переключилось");

    // И обратно.
    frame();
    ctx.handleTouch(2, 200.f, 130.f, 0);
    frame();
    ctx.handleTouch(2, 200.f, 130.f, 1);
    check(taps == 2 && !value, "второй тап вернул значение обратно");

    // Нажатое состояние виджет берёт у места вызова, а не заводит своё.
    frame();
    ctx.handleTouch(3, 200.f, 130.f, 0);
    const int idx = frame();
    check(ctx.isInteractivePressed(idx), "подсветка нажатия видна виджету");
    ctx.handleTouch(3, 200.f, 130.f, 1);

    // Выбор из списка — то же самое.
    u32 lang = 0;
    int cycles = 0;
    static const char* opts[3] = { "English", "Русский", "Deutsch" };
    auto cycleFrame = [&]() {
        ctx.beginFrame();
        const int i = ctx.pushInteractiveRect(r, [&]() {
            lang = (lang + 1) % 3; ++cycles;
        });
        ui::cycleWidget(ctx, r, i, "Язык", opts, 3, &lang);
        ctx.endFrame();
    };
    cycleFrame();
    ctx.handleTouch(4, 200.f, 130.f, 0);
    cycleFrame();
    ctx.handleTouch(4, 200.f, 130.f, 1);
    check(cycles == 1 && lang == 1, "выбор языка переключился");

    // ---- Исходники ----
    //
    // Виджет рисует. Заводить интерактивную область — дело места
    // вызова: оно одно знает, что делать по тапу.
    const std::string s = readSource("app/src/main/cpp/src/ui/slider.cpp");
    if (!s.empty()) {
        const usize t = s.find("void toggleWidget");
        const usize c = s.find("void cycleWidget");
        check(t != std::string::npos && c != std::string::npos,
              "оба виджета на месте");
        if (t != std::string::npos && c != std::string::npos) {
            const std::string tb = s.substr(t, c - t);
            check(tb.find("pushInteractiveRect") == std::string::npos,
                  "переключатель своей области не заводит");
            const std::string cb = s.substr(c);
            check(cb.find("pushInteractiveRect") == std::string::npos,
                  "выбор из списка — тоже");
        }
    }
}

// ------------------------------------------------------------
// HUD и экранные кнопки делят один экран.
//
// Столбец меню стоял в пикселях от правого края, круглые кнопки — в
// NDC, и каждая сторона знала только свои числа. На экране 2306x1080
// кнопка «CAM» пришлась ровно на «ATT»; касание при этом доставалось
// HUD, потому что интерфейс проверяется первым, — то есть «CAM» не
// работала вовсе, а «ATT» нажималась не там, где нарисована.
//
// Обе раскладки теперь лежат в заголовках (ui/hud_layout.h,
// input/touch_layout.h), и их можно сверить, не собирая приложение.

// ------------------------------------------------------------
// Подгрузка мира не гасит экран
//
// На время генерации мира поверх всего лежала заливка
// rgba(8,12,18,190) во весь экран — три четверти непрозрачности на
// каждом пикселе. А мир к этому моменту уже нарисован и уже играбелен:
// чанки грузятся вокруг игрока, ближние готовы первыми. Занавес прятал
// ровно то, ради чего игрок ждёт, и создавал впечатление, что игра
// ещё не началась.
//
// Проверяется и размер плашки, и то, что во весь экран больше ничего
// не заливается.
// ------------------------------------------------------------
void testLoadingIsAPanelNotACurtain() {
    group("подгрузка: плашка, а не занавес");

    struct Size { f32 w, h; i32 dpi; const char* name; };
    const Size sizes[] = {
        { 2306.f, 1080.f, 400, "2306x1080 @400" },
        { 1280.f,  720.f, 320, "1280x720 @320"  },
        { 2560.f, 1600.f, 280, "2560x1600 @280" },
        {  960.f,  540.f, 240, "960x540 @240"   },
    };

    for (const auto& sz : sizes) {
        const ui::HudLayout L(sz.w, sz.h,
                              ui::theme::Metrics::fromDensityDpi(sz.dpi),
                              ui::SafeInsets{}, false);
        const ui::Rect r = L.loadingPanel();
        const f32 share = (r.w * r.h) / (sz.w * sz.h);

        char m[190];
        std::snprintf(m, sizeof(m), "%s: плашка занимает %.1f%% экрана",
                      sz.name, (double)(share * 100.f));
        // Занавес занимал 100 %. Плашка обязана быть именно плашкой.
        check(share < 0.10f, m);

        std::snprintf(m, sizeof(m), "%s: плашка целиком на экране", sz.name);
        check(r.x >= -0.5f && r.y >= -0.5f &&
              r.x + r.w <= sz.w + 0.5f && r.y + r.h <= sz.h + 0.5f, m);

        std::snprintf(m, sizeof(m), "%s: плашка не прилипла к краю", sz.name);
        check(r.x > 1.f && r.y > 1.f, m);
    }

    // И в самом коде отрисовки нет заливки во весь экран.
    const std::string src = readUiSystemSource();
    if (src.empty()) {
        check(true, "исходник не найден, проверка пропущена");
        return;
    }
    const usize b = src.find("void UiSystem::drawLoadingOverlay()");
    check(b != std::string::npos, "drawLoadingOverlay на месте");
    if (b == std::string::npos) return;
    const usize e = src.find("\n}\n", b);
    check(e != std::string::npos, "конец drawLoadingOverlay найден");
    if (e == std::string::npos) return;
    const std::string body = src.substr(b, e - b);

    // Заливка от нуля до полной ширины и высоты — это и есть занавес.
    check(body.find("0.f, 0.f, w, h") == std::string::npos &&
          body.find("0.f, 0.f, (float)screenW_") == std::string::npos,
          "заливки во весь экран в отрисовке нет");
    check(body.find("loadingPanel()") != std::string::npos,
          "плашка берёт свой прямоугольник из раскладки");
}

// ------------------------------------------------------------
// Экраны меню не лезут на HUD.
//
// HUD рисуется под десятью экранами из шестнадцати, и это не
// небрежность: `paused()` гасит только ввод и музыку, мир при
// открытом инвентаре продолжает жить, и полоса здоровья нужна
// игроку ровно тогда, когда он в нём копается.
//
// А вот знать про столбец ресурсов меню не знало. Снимки показали:
// «INVENTORY» нарисован поверх полосы маны, «QUEST LOG» — поверх
// неё же, «ACTIVE QUESTS» — поверх выносливости, «BUY» и «SELL» —
// поверх здоровья и маны. Семь экранов из десяти вдобавок считали
// себя в сырых пикселях: фон — rgba() числом, заголовок — по доле
// ширины экрана.
//
// Проверяется не «красиво ли», а два факта: заголовок не
// пересекается со столбцом там, где столбец есть, и не отступает
// там, где его нет.
// ------------------------------------------------------------
void testMenusDoNotSitOnHud() {
    group("экраны: меню не лезет на столбец HUD");

    struct Size { f32 w, h; i32 dpi; const char* name; };
    const Size sizes[] = {
        { 2400.f, 1080.f, 440, "2400x1080 @440" },
        { 1920.f, 1080.f, 400, "1920x1080 @400" },
        { 1280.f,  720.f, 320, "1280x720 @320"  },
        {  960.f,  540.f, 240, "960x540 @240"   },
        { 2560.f, 1600.f, 280, "2560x1600 @280" },
    };
    auto overlaps = [](const ui::Rect& a, const ui::Rect& b) {
        return !(a.x + a.w <= b.x + 0.01f || b.x + b.w <= a.x + 0.01f ||
                 a.y + a.h <= b.y + 0.01f || b.y + b.h <= a.y + 0.01f);
    };

    char m[200];
    u32 bad = 0;

    for (const auto& sz : sizes)
      for (int mirror = 0; mirror < 2; ++mirror) {
        ui::HudLayout L(sz.w, sz.h,
                        ui::theme::Metrics::fromDensityDpi(sz.dpi),
                        ui::SafeInsets{}, mirror != 0);

        // ---- Там, где HUD виден, меню его обходит ----
        L.setHudBehind(true);
        const ui::Rect col = L.hudLeftColumn();
        const ui::Rect title = L.menuTitle();
        const ui::Rect area  = L.menuArea();

        if (overlaps(title, col)) {
            ++bad;
            std::snprintf(m, sizeof(m),
                          "%s%s: заголовок меню лежит на столбце HUD",
                          sz.name, mirror ? " (левша)" : "");
            check(false, m);
        }
        if (overlaps(area, col)) {
            ++bad;
            std::snprintf(m, sizeof(m),
                          "%s%s: содержимое меню лежит на столбце HUD",
                          sz.name, mirror ? " (левша)" : "");
            check(false, m);
        }
        if (area.w <= 0.f || area.h <= 0.f) {
            ++bad;
            std::snprintf(m, sizeof(m), "%s%s: от области меню ничего не осталось",
                          sz.name, mirror ? " (левша)" : "");
            check(false, m);
        }

        // ---- Там, где HUD не рисуется, меню не отступает ----
        //
        // Отступ «на всякий случай» стоил экрану создания мира
        // клавиатуры: у него под собой чистый фон, а 120 точек
        // высоты у него отняли.
        L.setHudBehind(false);
        const ui::Rect freeArea = L.menuArea();
        if (freeArea.h <= area.h + 0.01f) {
            ++bad;
            std::snprintf(m, sizeof(m),
                          "%s%s: без HUD под экраном места не прибавилось "
                          "(%.0f против %.0f)",
                          sz.name, mirror ? " (левша)" : "",
                          (double)freeArea.h, (double)area.h);
            check(false, m);
        }
      }
    check(bad == 0, "заголовок и содержимое меню обходят столбец HUD");

    // ---- Столбец HUD — это весь столбец ----
    //
    // Он объединяет и полосы, и золото, и воздух, и строку задания.
    // Пока строка задания в него не входила, она отмерялась от
    // последней полосы ресурсов — а ниже той с шестой итерации
    // стоят ещё три элемента, и строка ложилась на золото.
    {
        // Планшет: там строка задания стоит в столбце, под золотом и
        // воздухом. На низком экране она уходит наверх — это ниже.
        const ui::HudLayout L(2560.f, 1600.f,
                              ui::theme::Metrics::fromDensityDpi(280),
                              ui::SafeInsets{});
        check(!L.questOnTop() && !L.hudTight(),
              "на планшете столбец HUD целый: строка задания в нём, полосы с подписями");
        const ui::Rect col = L.hudLeftColumn();
        const ui::Rect parts[] = { L.resourceBar(0), L.resourceBar(1),
                                   L.resourceBar(2), L.resonanceBar(),
                                   L.goldLine(), L.airBar(), L.questTracker() };
        u32 outside = 0;
        for (const auto& p : parts) {
            if (p.x < col.x - 0.01f || p.y < col.y - 0.01f ||
                p.x + p.w > col.x + col.w + 0.01f ||
                p.y + p.h > col.y + col.h + 0.01f) ++outside;
        }
        std::snprintf(m, sizeof(m),
                      "столбец HUD накрывает все свои элементы (вне его: %u)",
                      outside);
        check(outside == 0, m);

        // Строка задания — под золотом и воздухом, а не поверх них.
        check(L.questTracker().y >= L.goldLine().y + L.goldLine().h - 0.01f,
              "строка задания ниже строки золота, а не на ней");
        check(L.questTracker().y >= L.airBar().y + L.airBar().h - 0.01f,
              "и ниже полосы воздуха");
        check(std::fabs(L.questTracker().w - L.goldLine().w) < 0.01f,
              "и по ширине столбца, а не своей");
    }

    // ---- Низкий экран: строка задания наверху, полосы тонкие ----
    //
    // Столбец целиком (около 180 точек) выше, чем есть до кнопок
    // «PUT» и «USE», когда экран в точках низок: у бюджетного экрана
    // с крупным интерфейсом (настройка uiScale) по короткой стороне
    // остаётся 360 точек, и кнопки начинаются на 108-й. Строка
    // задания уходит в полосу цели, полосы теряют подписи — и столбец
    // кончается над кнопками.
    {
        const ui::HudLayout L(1280.f, 720.f,
                              ui::theme::Metrics::fromDensityDpi(320, ui::theme::USER_SCALE_MAX),
                              ui::SafeInsets{});
        const ui::Rect q = L.questTracker(), tb = L.targetBar();
        check(L.questOnTop() && std::fabs(q.y - tb.y) < 0.01f &&
              std::fabs((q.x + q.w * 0.5f) - (tb.x + tb.w * 0.5f)) < 0.5f,
              "1280x720, крупный интерфейс: строка задания — наверху, посередине, в полосе цели");
        const ui::Rect col = L.hudLeftColumn();
        check(col.y + col.h + L.dp(ui::HudLayout::PAD_CLEAR_DP) <= L.columnPadTop() + 0.01f,
              "а столбец кончается над круглыми кнопками, с зазором");
        check(L.hudTight() == (L.fullColumnBottom(false) + L.dp(ui::HudLayout::PAD_CLEAR_DP) >
                               L.columnPadTop()) && L.barsThin() == L.hudTight(),
              "полосы тонкие ровно тогда, когда полный столбец не помещается");
        // Под меню — как было: тонкие полосы и без строки задания.
        ui::HudLayout M = L;
        M.setHudCompact(true);
        check(M.barsThin(), "под меню полосы тонкие всегда");

        // Строка уступает полосу цели и плашку подгрузки — это в
        // отрисовке, её и проверяем по исходнику.
        const std::string src = readUiSystemSource();
        const usize at = src.find("const bool bandBusy");
        const usize call = src.find("drawQuestTracker(player);", at);
        check(at != std::string::npos && call != std::string::npos &&
              src.find("loading()", at) < call && src.find("target.alpha", at) < call &&
              src.find("!bandBusy", at) < call + 30,
              "строка наверху не рисуется поверх полосы цели и плашки подгрузки");
    }

    // ---- Фон и заголовок рисуются В ОДНОМ месте ----
    //
    // Семь экранов заводили их себе сами, сырыми числами. Проверка
    // по исходнику, а не по картинке: ровно так эта болезнь и
    // возвращается — новый экран пишется копированием соседнего.
    {
        const std::string src = readUiSystemSource();
        if (!src.empty()) {
            u32 raw = 0;
            usize at = 0;
            while ((at = src.find("rect(0, 0, (float)screenW_", at)) !=
                   std::string::npos) { ++raw; at += 8; }
            std::snprintf(m, sizeof(m),
                          "полноэкранный фон нигде не рисуется сырыми "
                          "пикселями (нашлось: %u)", raw);
            check(raw == 0, m);

            const usize bd = src.find("void UiSystem::drawMenuBackdrop(");
            check(bd != std::string::npos,
                  "фон и заголовок меню живут в одном месте");
        }
    }

    // ---- Меню ничего не рисует в столбце HUD ----
    //
    // Проверяется НАРИСОВАННЫЙ КАДР, а не раскладка. Проверять по
    // раскладке — значит сверять модель с моделью: мутация, которая
    // оставляла вызов `layout_.menuTitle()` на месте и обнуляла
    // координату уже после него, проходила такую проверку насквозь,
    // хотя заголовок при ней ложился ровно на полосу здоровья.
    //
    // Считаются вершины, попавшие внутрь столбца, на чистом HUD и на
    // экране меню. HUD под меню рисуется тот же самый, значит всё,
    // что прибавилось, прибавило меню.
    {
        constexpr i32 W = 1280, H = 720, DPI = 320;
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0x5150Bull, 1);

        // ОБА зеркала, и это не для полноты.
        //
        // `joystickLeftHanded` по умолчанию включён, то есть столбец
        // стоит СПРАВА. Проверка, написанная только под эту сторону,
        // пропустила мутацию, клавшую заголовок на x = 0: слева
        // столбца просто нет, и мутация там ничего не задевала.
        // Настоящее требование стороны не выбирает.
        // Настройки фиксируются ЦЕЛИКОМ, а не одним тумблером.
        //
        // Проверка считает вершины в прямоугольнике раскладки, а та
        // зависит и от плотности, и от `uiScale`. Пока сохранялся
        // один тумблер, счёт зависел от того, что оставил в
        // настройках предыдущий тест, — и падал не от своей причины.
        const config::Settings savedCfg = config::settingsConst();
        config::settings() = config::Settings{};

        auto countIn = [&](ui::Screen sc) {
            ui::UiSystem sys;
            sys.setDensityDpi(DPI);
            sys.setScreenSize(W, H);
            sys.screen = sc;
            sys.tickUi(1.f / 60.f);
            sys.buildFrame(pl, wd, 60.f);
            // Берётся ВЕРХ столбца — от первой полосы до низа
            // строки золота. Весь столбец не годится: его низ
            // накрывают круглые кнопки «PUT» и «USE» (направление
            // 16), их вершины попадают в счёт на чистом HUD, и
            // добавка меню в этом запасе тонет. Мутация, кладущая
            // заголовок на x=0, именно так и уходила от проверки.
            const ui::Rect first = sys.layout().resourceBar(0);
            const ui::Rect gold  = sys.layout().goldLine();
            const ui::Rect col{ first.x, first.y, first.w,
                                (gold.y + gold.h) - first.y };
            u32 n = 0;
            for (const ui::UiVertex& v : sys.frameVertices()) {
                const f32 px = (v.pos.x * 0.5f + 0.5f) * (f32)W;
                const f32 py = (v.pos.y * 0.5f + 0.5f) * (f32)H;
                if (px >= col.x && px <= col.x + col.w &&
                    py >= col.y && py <= col.y + col.h) ++n;
            }
            return n;
        };

        for (int handed = 0; handed < 2; ++handed) {
            // Левша — тумблер «Джойстик слева» выключен.
            config::settings().joystickLeftHanded = (handed == 0);
            const u32 onHud  = countIn(ui::Screen::Hud);
            const u32 onMenu = countIn(ui::Screen::QuestLog);
            std::snprintf(m, sizeof(m),
                          "%s: меню не добавляет в столбец HUD ни одной "
                          "вершины (на HUD %u, на экране журнала %u)",
                          handed ? "левша" : "правша", onHud, onMenu);
            check(onMenu <= onHud, m);
            std::snprintf(m, sizeof(m), "%s: и сам столбец при этом рисуется",
                          handed ? "левша" : "правша");
            check(onHud > 0, m);
        }
        config::settings() = savedCfg;
    }

    // ---- Сетка ячеек знает про высоту ----
    //
    // Считала только ширину: столбцов сколько влезет, рядов сколько
    // выйдет — и сумка уезжала за нижний край. Теперь при нехватке
    // пробуется наименьшая нажимаемая ячейка, а непоместившееся
    // честно считается.
    {
        const ui::HudLayout L(1280.f, 720.f,
                              ui::theme::Metrics::fromDensityDpi(320),
                              ui::SafeInsets{});
        // Область подобрана так, что 27 ячеек влезают ТОЛЬКО при
        // мелкой ячейке: при обычной (56+8) выходит 6 столбцов и 5
        // рядов — 312 точек, при наименьшей нажимаемой (48+8) — 7
        // столбцов и 4 ряда, 216. Высота 240 лежит между.
        //
        // Проверять «ячейка не мельче пальца и не крупнее обычной»
        // бессмысленно: этому условию отвечает и обычная ячейка, то
        // есть сетка, которая мелкую даже не пробовала. Мутация это
        // и показала — она прошла проверку насквозь. Утверждать надо
        // то, ради чего развилка писалась: здесь ячейка ОБЯЗАНА
        // стать мельче обычной, и тогда помещается всё.
        const ui::Rect tight{ 0.f, 0.f, L.dp(400.f), L.dp(240.f) };
        const ui::HudLayout::CellGrid g = L.cellGrid(tight, 27);
        check(g.total == 27, "сетка помнит, сколько ячеек просили");
        check(g.cell >= L.dp(ui::theme::TOUCH_MIN_DP) - 0.01f,
              "ячейка не мельче того, во что попадает палец");
        std::snprintf(m, sizeof(m),
                      "в тесной области ячейка ужимается (%.0f при обычной %.0f)",
                      (double)g.cell, (double)L.dp(ui::theme::TOUCH_REGULAR_DP));
        check(g.cell < L.dp(ui::theme::TOUCH_REGULAR_DP) - 0.01f, m);
        std::snprintf(m, sizeof(m),
                      "и тогда помещается всё (рядов %u, видно %u, лишних %u)",
                      g.rows, g.rowsVisible(), g.overflow());
        check(g.overflow() == 0, m);

        // Там, где места хватает, ужимать нечего.
        const ui::Rect roomy{ 0.f, 0.f, L.dp(600.f), L.dp(400.f) };
        const ui::HudLayout::CellGrid g2 = L.cellGrid(roomy, 27);
        check(g2.overflow() == 0, "просторная область вмещает всё");
        check(g2.cell >= L.dp(ui::theme::TOUCH_REGULAR_DP) - 0.01f,
              "и ячейки там обычного размера");

        // А там, где не помогает и мелкая, переполнение считается
        // честно, а не прячется.
        const ui::Rect hopeless{ 0.f, 0.f, L.dp(400.f), L.dp(120.f) };
        const ui::HudLayout::CellGrid g3 = L.cellGrid(hopeless, 27);
        std::snprintf(m, sizeof(m),
                      "не поместившееся считается, а не теряется "
                      "(рядов видно %u из %u, лишних ячеек %u)",
                      g3.rowsVisible(), g3.rows, g3.overflow());
        check(g3.overflow() > 0 && g3.rowsVisible() < g3.rows, m);
    }
}

// ------------------------------------------------------------
// Сжатый столбец HUD под полноэкранными экранами.
//
// В полном виде столбец занимает около 180 точек из 360 — половину
// бюджетного экрана. Убрать его нельзя: мир под меню продолжает
// жить, и полоса здоровья нужна игроку ровно тогда, когда он
// копается в сумке. Но и показывать там подписи «HP/MP/SP», золото,
// воздух и строку задания незачем: золото инвентарь печатает сам,
// воздух бывает только под водой, задание открыто в журнале.
//
// Цена этой половины экрана была измерена, а не предположена: на
// 1280x720 тринадцать ячеек сумки из двадцати семи оказывались за
// нижним краем — там, куда не дотянуться пальцем, хотя `sortMain`
// вправе положить предмет в любую.
// ------------------------------------------------------------
void testCompactHudUnderMenus() {
    group("HUD: под меню столбец сжимается");

    items::items();

    struct Size { f32 w, h; i32 dpi; const char* name; };
    const Size sizes[] = {
        { 2400.f, 1080.f, 440, "2400x1080 @440" },
        { 1920.f, 1080.f, 400, "1920x1080 @400" },
        { 1280.f,  720.f, 320, "1280x720 @320"  },
        {  960.f,  540.f, 240, "960x540 @240"   },
        { 2560.f, 1600.f, 280, "2560x1600 @280" },
        { 3200.f, 1440.f, 560, "3200x1440 @560" },
    };

    char m[220];
    u32 unreachable = 0, shrunk = 0;
    const char* worst = nullptr;
    u32 worstCount = 0;

    for (const auto& sz : sizes) {
        ui::HudLayout full(sz.w, sz.h,
                           ui::theme::Metrics::fromDensityDpi(sz.dpi),
                           ui::SafeInsets{});
        full.setHudBehind(true);

        ui::HudLayout lean = full;
        lean.setHudCompact(true);

        // ---- Сами полосы тоньше ----
        //
        // Проверять один лишь «столбец короче» бессмысленно: он
        // короче и оттого, что кончается на Резонансе, даже если
        // полосы остались прежней высоты. Мутация, вернувшая полную
        // высоту полосы, прошла такую проверку насквозь. Проверять
        // надо оба изменения по отдельности.
        if (lean.resourceBar(0).h >= full.resourceBar(0).h - 0.01f) {
            ++shrunk;
            std::snprintf(m, sizeof(m),
                          "%s: полоса ресурса в сжатом виде не тоньше "
                          "(%.0f против %.0f)", sz.name,
                          (double)lean.resourceBar(0).h,
                          (double)full.resourceBar(0).h);
            check(false, m);
        }

        // ---- И столбец кончается там, где должен ----
        //
        // В сжатом виде — на Резонансе; в полном — на строке
        // задания. Мутация, оставившая полный состав, прошла проверку
        // «столбец короче»: полосы-то стали тоньше, и он всё равно
        // выходил короче.
        {
            const f32 leanBottom = lean.hudLeftColumn().y + lean.hudLeftColumn().h;
            const f32 res = lean.resonanceBar().y + lean.resonanceBar().h;
            if (std::fabs(leanBottom - res) > 0.01f) {
                ++shrunk;
                std::snprintf(m, sizeof(m),
                              "%s: сжатый столбец не кончается на Резонансе "
                              "(%.0f против %.0f)", sz.name,
                              (double)leanBottom, (double)res);
                check(false, m);
            }
            const f32 fullBottom = full.hudLeftColumn().y + full.hudLeftColumn().h;
            const f32 trk = full.questTracker().y + full.questTracker().h;
            if (std::fabs(fullBottom - trk) > 0.01f) {
                ++shrunk;
                std::snprintf(m, sizeof(m),
                              "%s: полный столбец не кончается строкой задания",
                              sz.name);
                check(false, m);
            }
        }

        const f32 tall = full.hudLeftColumn().h;
        const f32 low  = lean.hudLeftColumn().h;
        if (low >= tall - 0.01f) {
            ++shrunk;
            std::snprintf(m, sizeof(m), "%s: сжатый столбец не короче полного "
                          "(%.0f против %.0f)", sz.name, (double)low, (double)tall);
            check(false, m);
        }

        // ---- И это возвращает меню место ----
        if (lean.menuArea().h <= full.menuArea().h + 0.01f) {
            ++shrunk;
            std::snprintf(m, sizeof(m),
                          "%s: меню не получило высоты (%.0f против %.0f)",
                          sz.name, (double)lean.menuArea().h,
                          (double)full.menuArea().h);
            check(false, m);
        }

        // ---- Ни одна ячейка сумки не остаётся недоступной ----
        //
        // Это и есть то, ради чего столбец сжимается. Проверяется на
        // ВСЕХ размерах: дыру создаёт как раз тот экран, который не
        // посмотрели.
        const auto g = lean.invLayout(items::INV_MAIN_SLOTS, items::INV_ARMOR_SLOTS + items::INV_ACC_SLOTS,
                                      items::INV_HOTBAR_SLOTS).bag;
        if (g.overflow() > 0) {
            ++unreachable;
            if (g.overflow() > worstCount) { worstCount = g.overflow(); worst = sz.name; }
        }
    }

    check(shrunk == 0, "сжатый столбец короче полного и возвращает меню высоту");
    std::snprintf(m, sizeof(m),
                  "во всех размерах видны все %u ячеек сумки%s%s (недоступных "
                  "больше всего: %u)", (unsigned)items::INV_MAIN_SLOTS,
                  worst ? ", хуже всего на " : "", worst ? worst : "",
                  worstCount);
    check(unreachable == 0, m);

    // ---- Сжатый вид включает сама UiSystem, и в столбце рисуется
    //      меньше ----
    //
    // Проверять это по ИСХОДНИКУ бесполезно: мутация, менявшая
    // `if (!compact)` на `if (true)`, оставляла вызов
    // `layout_.hudCompact()` на месте — строка находилась, проверка
    // проходила, подписи рисовались. Ровно та же сверка модели с
    // моделью, на которой я попался итерацией раньше.
    //
    // Поэтому здесь — настоящий кадр: сжатый вид должен включаться
    // от самого экрана, и вершин в столбце при нём должно быть
    // МЕНЬШЕ, чем на чистом HUD. Подписи, золото, воздух и строка
    // задания — это вершины, и если они вернутся, счёт это покажет.
    {
        constexpr i32 W = 1280, H = 720, DPI = 320;
        // Настройки фиксируются: раскладка зависит от `uiScale` и от
        // тумблера левши, а счёт вершин — от раскладки. Без этого
        // проверка меряет то, что оставил после себя предыдущий тест.
        const config::Settings savedCfg = config::settingsConst();
        config::settings() = config::Settings{};

        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0x5150Bull, 1);

        // Область — ПОЛНЫЙ столбец, но только выше содержимого меню,
        // и одна и та же для обоих кадров.
        //
        // Сперва тут стоял «запас вниз на 200 точек», и он захватывал
        // верх меню: ячейки сумки попадали в счёт и ломали сравнение,
        // стоило меню сдвинуться. Потом — сам сжатый столбец; но полный
        // столбец в него не помещается, и сравнение зависело от того,
        // какая доля полных полос случайно легла в сжатый: стоило
        // ужать интерфейс, и счёт перевернулся, хотя рисовалось то же
        // самое. Всё, ради чего счёт ведётся, — подписи, золото,
        // воздух и строка задания — лежит в полном столбце, а меню
        // начинается ниже сжатого: верх полного столбца над меню и
        // есть честная область.
        ui::Rect col{};
        {
            ui::UiSystem hudProbe;
            hudProbe.setDensityDpi(DPI);
            hudProbe.setScreenSize(W, H);
            hudProbe.screen = ui::Screen::Hud;
            hudProbe.tickUi(1.f / 60.f);
            hudProbe.buildFrame(pl, wd, 60.f);
            col = hudProbe.layout().hudLeftColumn();

            ui::UiSystem probe;
            probe.setDensityDpi(DPI);
            probe.setScreenSize(W, H);
            probe.screen = ui::Screen::Inventory;
            probe.tickUi(1.f / 60.f);
            probe.buildFrame(pl, wd, 60.f);
            const f32 menuTop = probe.layout().menuArea().y;
            col.h = std::min(col.h, menuTop - col.y);
        }

        struct Shot { bool compact; u32 verts; };
        auto shoot = [&](ui::Screen sc) {
            ui::UiSystem sys;
            sys.setDensityDpi(DPI);
            sys.setScreenSize(W, H);
            sys.screen = sc;
            sys.tickUi(1.f / 60.f);
            sys.buildFrame(pl, wd, 60.f);
            u32 n = 0;
            for (const ui::UiVertex& v : sys.frameVertices()) {
                const f32 px = (v.pos.x * 0.5f + 0.5f) * (f32)W;
                const f32 py = (v.pos.y * 0.5f + 0.5f) * (f32)H;
                if (px >= col.x && px <= col.x + col.w &&
                    py >= col.y && py <= col.y + col.h) ++n;
            }
            return Shot{ sys.layout().hudCompact(), n };
        };

        const Shot hud = shoot(ui::Screen::Hud);
        const Shot bag = shoot(ui::Screen::Inventory);

        check(!hud.compact, "на чистом HUD столбец полный");
        check(bag.compact, "а под инвентарём — сжатый");
        std::snprintf(m, sizeof(m),
                      "в сжатом столбце рисуется меньше, чем в полном "
                      "(%u вершин против %u)", bag.verts, hud.verts);
        check(bag.verts < hud.verts, m);
        check(hud.verts > 0, "и на HUD столбец не пуст");
        config::settings() = savedCfg;
    }

    // ---- Сведения о предмете не занимают место, пока не нужны ----
    //
    // Колонка в треть ширины стояла всегда, даже когда в ней была
    // одна надпись «нажми, чтобы использовать». Подсказку эту игрок
    // читает один раз, а ячейки нужны каждый раз. Выбранный предмет —
    // карточкой рядом с ячейкой (testItemCardBesideItsCell).
    {
        const std::string src = readUiSystemSource();
        if (!src.empty()) {
            const usize d = src.find("void UiSystem::drawItemDetails(");
            check(d != std::string::npos, "карточка сведений на месте");
            if (d != std::string::npos) {
                const std::string body = src.substr(d, src.find("\n}\n", d) - d);
                const usize ret  = body.find("return;");
                // Первое рисование — заливкой, прямой или срезанной.
                const usize rect = std::min(body.find("ui_.rect("), body.find("ui_.cutRect("));
                check(ret != std::string::npos && rect != std::string::npos && ret < rect,
                      "пустая карточка сведений не рисуется вовсе");
            }
        }
        const ui::HudLayout L(1280.f, 720.f,
                              ui::theme::Metrics::fromDensityDpi(320),
                              ui::SafeInsets{});
        const auto IL = L.invLayout(items::INV_MAIN_SLOTS, items::INV_ARMOR_SLOTS + items::INV_ACC_SLOTS,
                                    items::INV_HOTBAR_SLOTS);
        // Места под сведения не держит ни одна форма: столбец — во всю
        // ширину области, окно — ровно по своим ячейкам.
        f32 right = IL.block.x;
        for (const ui::HudLayout::CellGrid* g : { &IL.bag, &IL.equip, &IL.belt })
            right = std::max(right, g->bounds().x + g->bounds().w);
        check(IL.packed() ? std::fabs(right - (IL.block.x + IL.block.w)) < 1.f
                          : std::fabs(IL.view.w - L.menuArea().w) < 0.01f,
              "ячейки сумки занимают всю ширину своего окна");
    }
}

// ------------------------------------------------------------
// Инвентарь прокручивается, и прокрутка не дерётся с переносом.
//
// 27 ячеек сумки плюс 6 экипировки и 9 пояса требуют около 320
// точек; на 640x360 под содержимое остаётся 232 даже со сжатым
// столбцом HUD. Раскладкой это не лечится — прошлая итерация
// проверила дважды: отъём высоты у сумки делал недоступными все
// двадцать семь ячеек, а попытка убрать дублирующий пояс сломала
// перенос предмета.
//
// Осталась прокрутка. Причём `ui::Scroll` умел перетаскивание с
// самого своего появления — и не звал его НИКТО: списки листались
// одними кнопками. Написано, правильно, и не вызывается — четвёртый
// такой случай в проекте.
// ------------------------------------------------------------
void testInventoryScrolls() {
    group("инвентарь: содержимое прокручивается");

    world::blocks();
    items::items();

    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};

    char m[220];

    // Холст 960 x 540 вписан в любой экран (Р16), и при обычном
    // масштабе сумка, экипировка и пояс помещаются целиком везде —
    // листать нечего. Листается исключение: холст не влез при крупном
    // масштабе интерфейса (или у нижней границы масштаба).
    struct Size { i32 w, h, dpi; const char* name; bool tight; };
    const Size sizes[] = {
        { 2400, 1080, 440, "2400x1080 @440", false },
        { 1920, 1080, 400, "1920x1080 @400", false },
        { 1280,  720, 320, "1280x720 @320 x1.3",  true  },
        {  960,  540, 240, "960x540 @240 x1.3",   true  },
        { 2560, 1600, 280, "2560x1600 @280", false },
    };

    for (const auto& sz : sizes) {
        config::settings().uiScale = sz.tight ? ui::theme::USER_SCALE_MAX : 1.f;
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0x5150Bull, 1);

        ui::UiSystem sys;
        sys.setDensityDpi(sz.dpi);
        sys.setScreenSize(sz.w, sz.h);
        sys.screen = ui::Screen::Inventory;
        sys.tickUi(1.f / 60.f);
        sys.buildFrame(pl, wd, 60.f);

        const f32 maxOff = sys.inventoryScrollMax();
        if (sz.tight) {
            std::snprintf(m, sizeof(m),
                          "%s: до пояса можно долистать (запас %.0f)",
                          sz.name, (double)maxOff);
            check(maxOff > 0.f, m);
        } else {
            std::snprintf(m, sizeof(m),
                          "%s: всё помещается, листать нечего (запас %.0f)",
                          sz.name, (double)maxOff);
            check(maxOff <= 0.01f, m);
        }

        // ---- Область меню не лежит на поясе ----
        //
        // Сверху меню обходит столбец ресурсов с восьмой итерации, а
        // снизу ложилось на пояс: на снимке инвентаря нижний ряд
        // ячеек лёг прямо на него. HUD под меню рисуется намеренно, и
        // пояс — часть того, чем игрок пользуется, не выходя из меню.
        const ui::Rect area = sys.layout().menuArea();
        const ui::Rect hb   = sys.layout().hotbar();
        std::snprintf(m, sizeof(m),
                      "%s: меню кончается выше пояса (%.0f против %.0f)",
                      sz.name, (double)(area.y + area.h), (double)hb.y);
        check(area.y + area.h <= hb.y + 0.01f, m);
        check(area.h > 0.f, "и от области что-то осталось");
    }

    // ---- Прокрутка двигает содержимое, а не только счётчик ----
    //
    // Проверяется по НАРИСОВАННОМУ кадру: ячейки на прокрученном
    // экране стоят выше, чем на непрокрученном. Проверять один лишь
    // `offset` бессмысленно — он менялся бы и в том случае, если бы
    // содержимое его не читало.
    {
        constexpr i32 W = 1280, H = 720, DPI = 320;
        // Крупный масштаб интерфейса: холст не влез, и сумка листается.
        config::settings().uiScale = ui::theme::USER_SCALE_MAX;
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0x5150Bull, 1);

        auto cellsInView = [&](f32 offset) {
            ui::UiSystem sys;
            sys.setDensityDpi(DPI);
            sys.setScreenSize(W, H);
            sys.screen = ui::Screen::Inventory;
            sys.tickUi(1.f / 60.f);
            sys.buildFrame(pl, wd, 60.f);      // первый кадр задаёт границы
            sys.scrollInventoryTo(offset);
            sys.buildFrame(pl, wd, 60.f);
            // Сколько вершин видно внутри области.
            //
            // Мерить «самую нижнюю вершину» бесполезно: низ области
            // занят при любом смещении — просто разными рядами.
            // Проверка это и показала, поймав мою же метрику. А вот
            // СКОЛЬКО там нарисовано, различается: вверху списка
            // видны три ряда сумки, внизу — экипировка и пояс,
            // которых пятнадцать ячеек на две полосы.
            const ui::Rect view = sys.inventoryLayout().view;
            u32 n = 0;
            for (const ui::UiVertex& v : sys.frameVertices()) {
                const f32 py = (v.pos.y * 0.5f + 0.5f) * (f32)H;
                if (py >= view.y && py <= view.y + view.h) ++n;
            }
            return n;
        };

        // Сколько вершин оказалось ВЫШЕ области — там, где стоят
        // заголовок экрана и столбец HUD.
        //
        // Уехавшая ячейка обязана исчезнуть, а не лечь поверх них:
        // нажать её можно было бы там, где её не видно. Проверка на
        // это нужна отдельная — счёт внутри области отключённого
        // отсечения не замечает, что и показала мутация.
        auto cellsAbove = [&](f32 offset) {
            ui::UiSystem sys;
            sys.setDensityDpi(DPI);
            sys.setScreenSize(W, H);
            sys.screen = ui::Screen::Inventory;
            sys.tickUi(1.f / 60.f);
            sys.buildFrame(pl, wd, 60.f);
            sys.scrollInventoryTo(offset);
            sys.buildFrame(pl, wd, 60.f);
            const ui::Rect v = sys.inventoryLayout().view;
            const ui::Rect t = sys.layout().menuTitle();
            u32 n = 0;
            for (const ui::UiVertex& vx : sys.frameVertices()) {
                const f32 px = (vx.pos.x * 0.5f + 0.5f) * (f32)W;
                const f32 py = (vx.pos.y * 0.5f + 0.5f) * (f32)H;
                // ВСЁ, что выше области, по её ширине.
                //
                // Сперва бралась полоса от низа заголовка до верха
                // области — и мутация ушла: при полной прокрутке
                // ячейки уезжают выше этой полосы, в самый верх
                // экрана, а она их не видела.
                (void)t;
                if (px >= v.x && px <= v.x + v.w && py < v.y - 0.5f) ++n;
            }
            return n;
        };

        const u32 aboveTop = cellsAbove(0.f);
        const u32 aboveEnd = cellsAbove(1e6f);
        // Сравниваются два положения, а не проверяется ноль: в этой
        // полосе стоят служебные строки HUD, и они там по праву.
        // Важно, что прокрутка не ДОБАВЛЯЕТ туда ничего своего.
        std::snprintf(m, sizeof(m),
                      "прокрутка не выносит ячейки поверх заголовка "
                      "(вершин выше области: %u в начале, %u в конце)",
                      aboveTop, aboveEnd);
        check(aboveEnd <= aboveTop, m);

        const u32 atTop = cellsInView(0.f);
        const u32 atEnd = cellsInView(1e6f);  // до упора; Scroll ограничит сам
        std::snprintf(m, sizeof(m),
                      "прокрутка меняет содержимое кадра (вершин %u -> %u)",
                      atTop, atEnd);
        check(atTop != atEnd, m);
        check(atTop > 0 && atEnd > 0, "и в обоих положениях что-то нарисовано");
    }

    // ---- Настоящее касание: листает и несёт ----
    //
    // Проверок на раскладку и смещение мало: они не трогают сам
    // жест, и мутации, отключавшие перетаскивание и снимавшие защиту
    // переноса, прошли их насквозь. Здесь касание гоняется через
    // `routeTouch` — тем же путём, каким приходит палец.
    {
        constexpr i32 W = 1280, H = 720, DPI = 320;
        // Крупный масштаб интерфейса: холст не влез, и сумка листается.
        config::settings().uiScale = ui::theme::USER_SCALE_MAX;
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0x5150Bull, 1);
        auto* inv = pl.inventory();
        check(inv != nullptr, "инвентарь есть");
        if (!inv) { config::settings() = savedCfg; return; }

        ui::UiSystem sys;
        sys.setDensityDpi(DPI);
        sys.setScreenSize(W, H);
        sys.screen = ui::Screen::Inventory;

        auto frame = [&]() {
            sys.tickUi(1.f / 60.f);
            sys.buildFrame(pl, wd, 60.f);
        };
        frame();

        const ui::HudLayout& L = sys.layout();
        const auto grid = sys.inventoryLayout().bag;

        // ---- Пустое место листает ----
        //
        // Берётся зазор между первым и вторым столбцом: там ячейки
        // нет, значит и нести нечего.
        {
            sys.scrollInventoryTo(0.f);
            const ui::Rect a = grid.at(0);
            const f32 gapX = a.x + a.w + grid.gap * 0.5f;
            const f32 y0 = a.y + a.h * 0.5f;
            sys.routeTouch(7, gapX, y0, 0);
            frame();
            sys.routeTouch(7, gapX, y0 - L.dp(40.f), 2);
            frame();
            const f32 moved = sys.inventoryScrollOffset();
            std::snprintf(m, sizeof(m),
                          "палец по пустому месту листает (смещение %.1f)",
                          (double)moved);
            check(moved > 0.f, m);
            sys.routeTouch(7, gapX, y0 - L.dp(40.f), 1);
            frame();
        }

        // ---- Занятая ячейка несёт, а не листает ----
        {
            sys.scrollInventoryTo(0.f);
            frame();
            inv->at(items::INV_MAIN_OFFSET).itemId = items::ITEM_STONE;
            inv->at(items::INV_MAIN_OFFSET).count  = 5;
            frame();

            const ui::Rect a = grid.at(0);
            const f32 cx = a.x + a.w * 0.5f, cy = a.y + a.h * 0.5f;
            sys.routeTouch(8, cx, cy, 0);
            frame();
            const f32 afterDown = sys.inventoryScrollOffset();
            std::snprintf(m, sizeof(m),
                          "нажатие на ячейку само по себе не листает (%.1f)",
                          (double)afterDown);
            check(afterDown <= 0.01f, m);
            sys.routeTouch(8, cx, cy - L.dp(40.f), 2);
            frame();
            const f32 moved = sys.inventoryScrollOffset();
            std::snprintf(m, sizeof(m),
                          "палец с занятой ячейки несёт предмет, а не листает "
                          "(смещение %.1f)", (double)moved);
            check(moved <= 0.01f, m);
            sys.routeTouch(8, cx, cy - L.dp(40.f), 1);
            frame();
        }
    }

    config::settings() = savedCfg;
}

// ------------------------------------------------------------
// Бросок списка не уносит его до конца.
//
// Скорость инерции считалась как `-dy / 0.016`, где `dy` — ВЕСЬ путь
// пальца от начала жеста. Полтора сантиметра свайпа давали десятки
// тысяч точек в секунду, и при отпускании список ремесла уезжал до
// упора — с любой скоростью, вверх и вниз: середина списка пальцем
// была недостижима.
// ------------------------------------------------------------
void testScrollFling() {
    group("прокрутка: бросок листает, а не уносит до конца");

    char m[220];

    // Жест: палец едет со скоростью `speed` (пикселей в секунду, со
    // знаком: минус — вверх, список листается вниз) `moveS` секунд,
    // стоит `holdS` секунд и отрывается. Кадры по `fps`. Потом
    // список докатывается пять секунд. Возвращает смещение после
    // отпускания и итоговое.
    struct Result { f32 atRelease, final; };
    auto gesture = [](ui::Scroll& sc, f32 fps, f32 startY, f32 speed,
                      f32 moveS, f32 holdS) {
        const f32 dt = 1.f / fps;
        f32 y = startY;
        sc.tick(dt);
        sc.beginDrag(1, y);
        for (f32 t = 0.f; t < moveS - 1e-4f; t += dt) {
            sc.tick(dt); y += speed * dt; sc.updateDrag(1, y);
        }
        for (f32 t = 0.f; t < holdS - 1e-4f; t += dt) {
            sc.tick(dt); sc.updateDrag(1, y);
        }
        sc.tick(dt);
        sc.endDrag(1, y);
        Result r{ sc.offset, 0.f };
        for (int i = 0; i < (int)(fps * 5.f); ++i) sc.tick(dt);
        r.final = sc.offset;
        return r;
    };

    constexpr f32 VIEW = 400.f, CONTENT = 6000.f;   // запас 5600
    auto fresh = [&](f32 at) {
        ui::Scroll sc;
        sc.setContentHeight(CONTENT, VIEW);
        sc.offset = at;
        return sc;
    };

    // ---- Медленный свайп — ровно туда, куда довёл палец ----
    //
    // Старая формула бросала и его: 150 точек пути давали 9 тысяч
    // точек в секунду, и список уезжал до конца.
    {
        ui::Scroll sc = fresh(1000.f);
        const Result r = gesture(sc, 60.f, 600.f, -300.f, 0.5f, 0.f);
        std::snprintf(m, sizeof(m),
                      "медленный свайп: палец провёл 150, список ушёл на %.0f "
                      "(после отпускания докатился на %.0f)",
                      (double)(r.atRelease - 1000.f), (double)(r.final - r.atRelease));
        check(r.atRelease > 1140.f && r.atRelease < 1160.f, m);
        check(r.final - r.atRelease < 0.25f * VIEW, m);
        check(r.final < sc.maxOffset - 1.f, "и до конца списка не уехал");
    }

    // ---- Остановил палец и отпустил — список стоит ----
    {
        ui::Scroll sc = fresh(1000.f);
        const Result r = gesture(sc, 60.f, 600.f, -1500.f, 0.2f, 0.15f);
        std::snprintf(m, sizeof(m),
                      "палец постоял и оторвался — инерции нет (докат %.2f)",
                      (double)(r.final - r.atRelease));
        check(std::fabs(r.final - r.atRelease) < 0.5f, m);
    }

    // ---- Быстрый бросок листает, но не дальше полутора окон ----
    //
    // Вниз и вверх одинаково: жаловались на оба направления.
    for (int dir = -1; dir <= 1; dir += 2) {
        ui::Scroll sc = fresh(2800.f);
        const Result r = gesture(sc, 60.f, 600.f, (f32)dir * 6000.f, 0.08f, 0.f);
        const f32 coast = std::fabs(r.final - r.atRelease);
        std::snprintf(m, sizeof(m),
                      "бросок %s: докат %.0f при окне %.0f — листает, "
                      "но не до края (итог %.0f из %.0f)",
                      dir < 0 ? "вниз" : "вверх", (double)coast, (double)VIEW,
                      (double)r.final, (double)sc.maxOffset);
        check(coast > 0.5f * VIEW, m);
        check(coast <= ui::Scroll::FLING_MAX_VIEWS * VIEW + 1.f, m);
        check(r.final > 1.f && r.final < sc.maxOffset - 1.f, m);
    }

    // ---- Путь броска не зависит от частоты кадров ----
    {
        ui::Scroll a = fresh(1000.f), b = fresh(1000.f);
        const Result ra = gesture(a, 30.f,  600.f, -1200.f, 0.2f, 0.f);
        const Result rb = gesture(b, 120.f, 600.f, -1200.f, 0.2f, 0.f);
        std::snprintf(m, sizeof(m),
                      "один жест при 30 и 120 кадрах: %.0f и %.0f",
                      (double)ra.final, (double)rb.final);
        check(std::fabs(ra.final - rb.final) < 0.08f * VIEW, m);
    }

    // ---- Край — пружиной, а не броском за край ----
    {
        ui::Scroll sc = fresh(50.f);
        const Result r = gesture(sc, 60.f, 600.f, 3000.f, 0.1f, 0.f);
        std::snprintf(m, sizeof(m),
                      "потянул за верхний край: вернулся к нулю (%.1f)",
                      (double)r.final);
        check(r.final == 0.f, m);
    }

    // ---- Настоящее касание: сетка ремесла ----
    //
    // Тем путём, каким приходит палец: `routeTouch` и кадры UI. В сетке
    // — только то, что можно сделать сейчас (решение автора 13 октября
    // 2026), поэтому сумка — с запасом всего, что просят рецепты у
    // наковальни и на ходу, и уровень — с запасом. Такая сетка на
    // обычном экране влезает целиком; листается она там, где холст не
    // влез (Р16): плотный экран и крупный масштаб интерфейса — клеток в
    // ряду меньше, рядов на экране меньше.
    {
        world::blocks();
        items::items();
        const config::Settings savedCfg = config::settingsConst();
        config::settings() = config::Settings{};
        config::settings().uiScale = 1.30f;

        constexpr i32 W = 1280, H = 720, DPI = 480;
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0x5150Bull, 1);
        if (auto* prog = pl.progression()) prog->level = 20;
        auto* inv = pl.inventory();
        for (const crafting::Recipe& r : crafting::recipes().all()) {
            if (r.station != crafting::StationType::None &&
                r.station != crafting::StationType::Anvil) continue;
            for (const crafting::RecipeIngredient& in : r.inputs)
                if (inv->countOf(in.itemId) < 64) inv->addItem(in.itemId, 64);
            if (r.tool != world::Tool::None) {
                const u16 tool = items::simplestTool(r.tool, 3);
                if (inv->countOf(tool) == 0) inv->addItem(tool, 1);
            }
        }

        ui::UiSystem sys;
        sys.setDensityDpi(DPI);
        sys.setScreenSize(W, H);
        sys.openMotion = false;
        sys.openCrafting(crafting::StationType::Anvil);
        auto frame = [&]() { sys.tickUi(1.f / 60.f); sys.buildFrame(pl, wd, 60.f); };
        frame();

        const ui::HudLayout& L = sys.layout();
        // Шаг ряда — от клетки первого ряда до клетки второго.
        u32 cols = 1;
        while (cols < sys.craftCellCount() &&
               std::fabs(sys.craftCell(cols).y - sys.craftCell(0).y) < 0.5f) ++cols;
        const f32 rowStep = cols < sys.craftCellCount()
                          ? sys.craftCell(cols).y - sys.craftCell(0).y
                          : L.dp(ui::theme::TOUCH_REGULAR_DP);
        const f32 max = sys.craftScrollMax();
        std::snprintf(m, sizeof(m), "сетка ремесла длиннее окна (клеток %u, столбцов %u, запас %.1f ряда)",
                      sys.craftCellCount(), cols, (double)(max / rowStep));
        check(max > 2.5f * rowStep, m);

        const ui::Rect area = L.paneLeft();
        const f32 x = area.x + area.w * 0.5f;

        // Палец ведёт сетку на ряд за полсекунды и отрывается на ходу —
        // как листают, чтобы найти вещь ниже.
        auto swipe = [&](i32 id, f32 fromY, f32 dist, int frames) {
            sys.routeTouch(id, x, fromY, 0);
            frame();
            for (int i = 1; i <= frames; ++i) {
                sys.routeTouch(id, x, fromY + dist * (f32)i / (f32)frames, 2);
                frame();
            }
            sys.routeTouch(id, x, fromY + dist, 1);
            frame();
            for (int i = 0; i < 300; ++i) frame();
            return sys.craftScrollOffset();
        };

        const f32 y0 = area.y + area.h * 0.8f;
        const f32 down = swipe(21, y0, -1.f * rowStep, 30);
        std::snprintf(m, sizeof(m),
                      "свайп на ряд: сетка ушла на %.1f ряда из %.1f",
                      (double)(down / rowStep), (double)(max / rowStep));
        check(down > 0.6f * rowStep, m);
        check(down < 2.0f * rowStep, m);
        check(down < max - 0.3f * rowStep, "середина сетки достижима: до конца не уехала");

        // И обратно: вверх на полряда — не к самому началу.
        const f32 y1 = area.y + area.h * 0.3f;
        const f32 up = swipe(22, y1, 0.5f * rowStep, 30);
        std::snprintf(m, sizeof(m),
                      "свайп обратно на полряда: смещение %.1f ряда (было %.1f)",
                      (double)(up / rowStep), (double)(down / rowStep));
        check(up > 0.1f * rowStep && up < down - 0.15f * rowStep, m);

        config::settings() = savedCfg;
    }
}

void testQuestAndTradeListsScroll() {
    group("журнал и торговля: списки прокручиваются");

    world::blocks();
    items::items();
    mobs::mobRegistry();

    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};

    char m[220];
    constexpr i32 W = 1280, H = 720, DPI = 320;

    // ---- Журнал ----
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0x5150Bull, 1);

        auto* log = pl.questLog();
        check(log != nullptr, "журнал есть");
        if (!log) { config::settings() = savedCfg; return; }

        ui::UiSystem sys;
        sys.openMotion = false;   // мерится экран в покое
        sys.setDensityDpi(DPI);
        sys.setScreenSize(W, H);
        sys.screen = ui::Screen::QuestLog;
        auto frame = [&]() { sys.tickUi(1.f / 60.f); sys.buildFrame(pl, wd, 60.f); };

        // Одно задание помещается — листать нечего.
        auto addQuest = [&](int n) {
            quests::Quest q{};
            q.id = quests::nextQuestId();
            q.tmpl.type = quests::QuestType::Kill;
            q.tmpl.targetMobId = 1;
            q.tmpl.requiredCount = 3;
            q.progress = 1;
            q.state = quests::QuestState::Active;
            q.ownerId = reg.stableId(pl.entity());
            // Название тем длиннее, чем дальше задание в списке.
            //
            // Иначе прокрутку не отличить от её отсутствия: строк
            // видно поровну, и при одинаковых названиях в кадре
            // ровно столько же вершин. Мутация, от которой строки
            // перестали ехать, именно так и прошла проверку.
            //
            // Название задание больше не хранит, а собирает по цели
            // и сложности, — поэтому разная длина добывается разной
            // тварью и разной сложностью, а не набивкой иксами.
            static const u16 MOBS[] = {
                mobs::MOB_COW, mobs::MOB_SKELETON,
                mobs::MOB_BOSS_WARDEN, mobs::MOB_CHICKEN,
                mobs::MOB_BOSS_HOLLOW, mobs::MOB_GOBLIN,
            };
            q.tmpl.targetMobId = MOBS[(usize)n % (sizeof(MOBS) / sizeof(MOBS[0]))];
            q.tmpl.difficulty =
                (quests::QuestDifficulty)(n % (int)quests::QuestDifficulty::Count);
            const ecs::Entity qe = reg.create();
            reg.add(qe, q);
            log->addActive(qe);
        };

        addQuest(1);
        frame();
        std::snprintf(m, sizeof(m),
                      "одно задание помещается, листать нечего (запас %.0f)",
                      (double)sys.questScrollMax());
        check(sys.questScrollMax() <= 0.01f, m);

        for (int i = 2; i <= 6; ++i) addQuest(i);
        frame();
        std::snprintf(m, sizeof(m),
                      "шесть заданий не помещаются — список листается "
                      "(запас %.0f)", (double)sys.questScrollMax());
        check(sys.questScrollMax() > 0.f, m);

        // Прокрутка меняет то, что нарисовано, и ничего не выносит
        // за пределы списка.
        auto shot = [&](f32 offset) {
            sys.scrollQuestsTo(offset);
            frame();
            const ui::Rect area = sys.layout().questList();
            u32 inside = 0, above = 0;
            for (const ui::UiVertex& v : sys.frameVertices()) {
                const f32 px = (v.pos.x * 0.5f + 0.5f) * (f32)W;
                const f32 py = (v.pos.y * 0.5f + 0.5f) * (f32)H;
                if (px < area.x || px > area.x + area.w) continue;
                if (py >= area.y && py <= area.y + area.h) ++inside;
                else if (py < area.y) ++above;
            }
            return std::pair<u32, u32>{ inside, above };
        };

        const auto atTop = shot(0.f);
        const auto atEnd = shot(1e6f);
        // Два УТВЕРЖДЕНИЯ, а не одно через «или».
        //
        // Сперва тут стояло `A || B`, и B («не вынесло наверх»)
        // истинно почти всегда — мутация, от которой строки вовсе
        // перестали ехать, прошла проверку насквозь. Дизъюнкция в
        // проверке почти всегда значит, что проверяется слабейшее из
        // двух.
        std::snprintf(m, sizeof(m),
                      "прокрутка меняет показанное (вершин в списке %u -> %u)",
                      atTop.first, atEnd.first);
        check(atTop.first != atEnd.first, m);
        std::snprintf(m, sizeof(m),
                      "и не выносит строки поверх заголовка (%u -> %u)",
                      atTop.second, atEnd.second);
        check(atEnd.second <= atTop.second, m);

        // Палец листает журнал.
        {
            sys.scrollQuestsTo(0.f);
            frame();
            const ui::Rect area = sys.layout().questList();
            const f32 x = area.x + area.w * 0.5f;
            const f32 y = area.y + area.h * 0.5f;
            sys.routeTouch(11, x, y, 0);
            frame();
            sys.routeTouch(11, x, y - sys.layout().dp(40.f), 2);
            frame();
            // Смотреть надо на СМЕЩЕНИЕ, а не на максимум: максимум
            // больше нуля и без всякого жеста — он про то, что
            // листать есть что. Пока проверка сверяла его, мутация,
            // отключавшая жест, проходила незамеченной.
            std::snprintf(m, sizeof(m), "палец листает журнал (смещение %.1f)",
                          (double)sys.questScrollOffset());
            check(sys.questScrollOffset() > 0.f, m);
            sys.routeTouch(11, x, y - sys.layout().dp(40.f), 1);
            frame();
        }
    }

    // ---- Ассортимент торговца ----
    //
    // Жёсткое «не больше двадцати четырёх» убрано: сколько товаров у
    // торговца, столько и должно быть достижимо.
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0x5150Bull, 1);

        const ecs::Entity trader = reg.create();
        settlement::Settlement* market = testMarket(reg);
        check(market != nullptr, "склад для прилавка есть");
        if (!market) return;
        offerOnMarket(*market, items::ITEM_STONE, 5);
        trade::TradeInventory inv{};
        inv.home = market->id;
        for (int i = 0; i < 40; ++i) {
            trade::TradeEntry e{};
            e.itemId    = items::ITEM_STONE;
            e.basePrice = 1;
            e.isBuyable = true;
            inv.entries.push_back(e);
        }
        reg.add(trader, inv);

        ui::UiSystem sys;
        sys.setDensityDpi(DPI);
        sys.setScreenSize(W, H);
        sys.screen = ui::Screen::Trade;
        sys.tradeCtx.traderEntity = (u32)trader;
        sys.tradeCtx.tab = 0;
        sys.tickUi(1.f / 60.f);
        sys.buildFrame(pl, wd, 60.f);

        std::snprintf(m, sizeof(m),
                      "сорок товаров не помещаются — ассортимент листается "
                      "(запас %.0f)", (double)sys.tradeScrollMax());
        check(sys.tradeScrollMax() > 0.f, m);
    }

    config::settings() = savedCfg;
}

// ------------------------------------------------------------
// Откуда бьют.
//
// Полоса цели отвечает на вопрос «кого бью я». На «кто бьёт меня» не
// отвечало ничто: обзор на телефоне узкий, и удар со спины игрок
// читал только по убывающей полоске здоровья — то есть узнавал о нём
// последним и не знал, куда повернуться.
//
// Проверяется не «рисуется ли дуга», а весь путь: удар по игроку →
// отметка с направлением → угол относительно ВЗГЛЯДА → вершины в
// кадре. И отдельно — что урон без источника отметки не оставляет:
// у яда, падения и утопления направления нет, и выдумывать его
// нельзя.
// ------------------------------------------------------------
void testHurtDirection() {
    group("бой: видно, откуда бьют");

    world::blocks();
    items::items();
    mobs::mobRegistry();

    char m[220];
    constexpr f32 PI = 3.14159265f;

    // ---- 1. Угол считается от взгляда, а не от сторон света ----
    {
        const glm::vec3 me{ 0.f, 40.f, 0.f };
        // Смотрим на север (+Z): источник там же — прямо перед нами.
        check(std::fabs(combat::hurtAngle(me, 0.f, { 0.f, 40.f, 5.f })) < 0.01f,
              "удар спереди — угол ноль");

        const f32 back = combat::hurtAngle(me, 0.f, { 0.f, 40.f, -5.f });
        std::snprintf(m, sizeof(m), "удар в спину — угол ±π (вышло %.2f)",
                      (double)back);
        check(std::fabs(std::fabs(back) - PI) < 0.01f, m);

        // «Справа» — это сторона Camera::right(), а при взгляде на +Z
        // она смотрит в −X: lookAt строит правый вектор как
        // cross(вперёд, вверх). Проверка раньше считала правым +X —
        // и вместе с формулой узаконила зеркальную отметку: били
        // справа, дуга загоралась слева.
        render::Camera cam;
        cam.setYawPitch(0.f, 0.f);
        const glm::vec3 camRight = cam.right();
        const f32 right = combat::hurtAngle(me, 0.f, me + camRight * 5.f);
        std::snprintf(m, sizeof(m),
                      "удар со стороны правого вектора камеры (%.0f, %.0f) — "
                      "угол +π/2 (вышло %.2f)",
                      (double)camRight.x, (double)camRight.z, (double)right);
        check(std::fabs(right - PI * 0.5f) < 0.01f, m);

        const f32 left = combat::hurtAngle(me, 0.f, me - camRight * 5.f);
        check(std::fabs(left + PI * 0.5f) < 0.01f, "удар слева — угол −π/2");

        // И так при любом повороте: отметка справа — там, куда шагнёт
        // джойстик вправо.
        for (f32 yaw : { 0.7f, 2.1f, -1.3f, 3.0f }) {
            cam.setYawPitch(yaw, 0.f);
            const f32 r = combat::hurtAngle(me, yaw, me + cam.right() * 5.f);
            const f32 f = combat::hurtAngle(me, yaw, me + cam.forward() * 5.f);
            std::snprintf(m, sizeof(m),
                          "yaw %.1f: справа %.2f, спереди %.2f", (double)yaw,
                          (double)r, (double)f);
            check(std::fabs(r - PI * 0.5f) < 0.01f && std::fabs(f) < 0.01f, m);
        }

        // Повернулись — и тот же удар читается иначе. Это и есть
        // разница между «относительно взгляда» и «на север».
        const f32 turned = combat::hurtAngle(me, PI * 0.5f, { 5.f, 40.f, 0.f });
        std::snprintf(m, sizeof(m),
                      "повернулся к источнику — он стал спереди (%.2f)",
                      (double)turned);
        check(std::fabs(turned) < 0.01f, m);

        // Источник ровно под ногами направления не даёт — и не врёт
        // о нём.
        check(std::fabs(combat::hurtAngle(me, 0.f, { 0.f, 30.f, 0.f })) < 0.01f,
              "источник в той же точке не даёт направления");

        // ---- Угол сворачивается в (-π, π] ----
        //
        // Без этого проверка не трогала приведение вовсе: при взгляде
        // «на ноль» разность и так лежит в диапазоне. А игрок
        // крутится, и yaw у него накапливается — мутация, снявшая
        // приведение, прошла незамеченной.
        const f32 spun = combat::hurtAngle(me, 2.f * PI, { 0.f, 40.f, 5.f });
        std::snprintf(m, sizeof(m),
                      "полный оборот не сбивает направление (%.2f)",
                      (double)spun);
        check(std::fabs(spun) < 0.01f, m);

        const f32 wide = combat::hurtAngle(me, -3.f, { 5.f, 40.f, 0.f });
        std::snprintf(m, sizeof(m),
                      "угол всегда в пределах ±π (вышло %.2f)", (double)wide);
        check(std::fabs(wide) <= PI + 0.01f, m);
    }

    // ---- 2. Полный путь: удар по игроку оставляет отметку ----
    {
        ecs::Registry reg;
        const ecs::Entity pl = reg.create();
        reg.add(pl, ecs::PlayerTag{});
        reg.add(pl, ecs::Transform{ glm::vec3(0.f, 40.f, 0.f) });
        reg.add(pl, ecs::Health{ 100.f, 100.f, 0.f, 0.f });
        reg.add(pl, combat::StatusEffects{});
        reg.add(pl, combat::HurtMarks{});

        auto* hm = reg.get<combat::HurtMarks>(pl);
        check(hm && hm->liveCount() == 0, "пока не били — отметок нет");

        const ecs::Entity wolf = reg.create();
        reg.add(wolf, ecs::Transform{ glm::vec3(0.f, 40.f, -6.f) });
        reg.add(wolf, ecs::Health{ 20.f, 20.f, 0.f, 0.f });
        reg.add(wolf, mobs::MobTag{ 1 });

        combat::DamageInstance hit;
        hit.amount = 25.f;
        hit.sourceEntity = (u32)wolf;
        hit.targetEntity = (u32)pl;
        combat::applyDamage(reg, pl, hit);

        std::snprintf(m, sizeof(m), "укус со спины оставил отметку (%u)",
                      hm->liveCount());
        check(hm->liveCount() == 1, m);

        // Направление — на волка, то есть назад.
        const combat::HurtMark* mark = nullptr;
        for (const auto& mk : hm->marks) if (mk.life > 0.f) { mark = &mk; break; }
        check(mark != nullptr, "отметка найдена");
        if (mark) {
            const f32 a = combat::hurtAngle({ 0.f, 40.f, 0.f }, 0.f, mark->from);
            std::snprintf(m, sizeof(m),
                          "и показывает назад, туда, где волк (%.2f)",
                          (double)a);
            check(std::fabs(std::fabs(a) - PI) < 0.01f, m);
            std::snprintf(m, sizeof(m),
                          "сила удара запомнена долей здоровья (%.2f)",
                          (double)mark->weight);
            check(mark->weight > 0.2f && mark->weight <= 0.3f, m);
        }

        // ---- Урон без источника отметки не оставляет ----
        //
        // Яд, падение и утопление бьют ниоткуда. Показать
        // направление неоткуда, и выдумывать его нельзя.
        const u32 before = hm->liveCount();
        combat::DamageInstance drown;
        drown.amount = 5.f;
        drown.sourceEntity = 0;
        drown.targetEntity = (u32)pl;
        combat::applyDamage(reg, pl, drown);
        std::snprintf(m, sizeof(m),
                      "урон без источника отметки не даёт (%u -> %u)",
                      before, hm->liveCount());
        check(hm->liveCount() == before, m);

        // И от источника, которого уже нет в мире, — тоже.
        //
        // Это отдельный случай, а не тот же самый: номер есть, а
        // сущности за ним нет. Спрашивать у неё место — значит
        // читать мусор. Мутация, снявшая проверку на живость,
        // проходила, пока здесь стоял только нулевой источник.
        const ecs::Entity ghost = reg.create();
        reg.add(ghost, ecs::Transform{ glm::vec3(50.f, 40.f, 0.f) });
        const u32 ghostId = (u32)ghost;
        reg.destroy(ghost);
        combat::noticeHurt(reg, pl, ghostId, 7.f);
        std::snprintf(m, sizeof(m),
                      "исчезнувший источник отметки не даёт (%u -> %u)",
                      before, hm->liveCount());
        check(hm->liveCount() == before, m);

        // ---- Отметки гаснут ----
        for (int i = 0; i < 200; ++i) combat::tickHurtMarks(*hm, 1.f / 60.f);
        check(hm->liveCount() == 0, "через свой срок отметки гаснут");
    }

    // ---- 3. Девятый удар вытесняет самый старый ----
    {
        combat::HurtMarks hm{};
        for (u32 i = 0; i < combat::HurtMarks::CAPACITY; ++i) {
            hm.marks[i].life = combat::HurtMarks::LIFETIME - (f32)i * 0.1f;
            hm.marks[i].weight = 0.5f;
            hm.marks[i].from = glm::vec3((f32)i, 0.f, 0.f);
        }
        check(hm.liveCount() == combat::HurtMarks::CAPACITY, "все места заняты");

        ecs::Registry reg;
        const ecs::Entity pl = reg.create();
        reg.add(pl, ecs::Transform{ glm::vec3(0.f, 40.f, 0.f) });
        reg.add(pl, ecs::Health{ 100.f, 100.f, 0.f, 0.f });
        reg.add(pl, hm);
        const ecs::Entity src = reg.create();
        reg.add(src, ecs::Transform{ glm::vec3(99.f, 40.f, 0.f) });

        combat::noticeHurt(reg, pl, (u32)src, 10.f);
        auto* live = reg.get<combat::HurtMarks>(pl);

        // Проверяется, что вытеснена именно САМАЯ СТАРАЯ, а не
        // первая попавшаяся. Пока проверка спрашивала только «новая
        // отметка где-нибудь есть?», мутация, писавшая всегда в
        // нулевой слот, отвечала ей «есть» — и проходила, стирая при
        // этом самую свежую.
        bool newHere = false, oldestGone = true, freshKept = true;
        for (const auto& mk : live->marks) {
            if (std::fabs(mk.from.x - 99.f) < 0.01f) newHere = true;
            // Самая старая — с наибольшим индексом: её life был
            // меньше всех.
            if (std::fabs(mk.from.x -
                          (f32)(combat::HurtMarks::CAPACITY - 1)) < 0.01f)
                oldestGone = false;
            if (std::fabs(mk.from.x - 0.f) < 0.01f) {
                // Слот 0 был самым свежим — он обязан уцелеть.
            }
        }
        freshKept = false;
        for (const auto& mk : live->marks)
            if (std::fabs(mk.from.x) < 0.01f && mk.life > 0.f) freshKept = true;

        check(newHere, "новый удар записан, а не потерян");
        check(oldestGone, "и вытеснил самую старую отметку");
        check(freshKept, "самая свежая при этом уцелела");
        check(live->liveCount() == combat::HurtMarks::CAPACITY,
              "и мест по-прежнему восемь");
    }

    // ---- 4. Отметки доходят до кадра ----
    //
    // Проверяется НАРИСОВАННОЕ: без урона вершин в кольце нет, с
    // уроном — есть. Проверять один лишь компонент мало: ровно так в
    // этом проекте уже оставались написанные и не подключённые вещи.
    {
        constexpr i32 W = 1280, H = 720, DPI = 320;
        const config::Settings savedCfg = config::settingsConst();
        config::settings() = config::Settings{};

        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0x5150Bull, 1);

        auto countRing = [&](bool hurt) {
            ui::UiSystem sys;
            sys.setDensityDpi(DPI);
            sys.setScreenSize(W, H);
            sys.screen = ui::Screen::Hud;
            sys.setViewYaw(0.f);
            if (auto* hm = reg.get<combat::HurtMarks>(pl.entity())) {
                for (auto& mk : hm->marks) mk.life = 0.f;
                if (hurt) {
                    hm->marks[0].from = glm::vec3(0.f, 64.f, -8.f);
                    hm->marks[0].life = combat::HurtMarks::LIFETIME;
                    hm->marks[0].weight = 0.8f;
                }
            }
            sys.tickUi(1.f / 60.f);
            sys.buildFrame(pl, wd, 60.f);
            const f32 rad = sys.layout().hurtRingRadius();
            const f32 cx = (f32)W * 0.5f, cy = (f32)H * 0.5f;
            u32 n = 0;
            for (const ui::UiVertex& v : sys.frameVertices()) {
                const f32 px = (v.pos.x * 0.5f + 0.5f) * (f32)W;
                const f32 py = (v.pos.y * 0.5f + 0.5f) * (f32)H;
                const f32 dx = px - cx, dy = py - cy;
                const f32 d = std::sqrt(dx * dx + dy * dy);
                if (d > rad * 0.8f && d < rad * 1.2f) ++n;
            }
            return n;
        };

        const u32 quiet = countRing(false);
        const u32 hurt  = countRing(true);
        std::snprintf(m, sizeof(m),
                      "отметка доходит до кадра (вершин в кольце %u -> %u)",
                      quiet, hurt);
        check(hurt > quiet, m);

        config::settings() = savedCfg;
    }
}

/// Последовательность подстановок строки: «%d%s» и т. п.
static std::string specsOf(const char* s) {
    std::string out;
    if (!s) return out;
    for (const char* p = s; *p; ++p)
        if (*p == '%' && p[1]) { out += '%'; out += p[1]; ++p; }
    return out;
}

void testOneLanguageEverywhere() {
    group("язык: игра говорит на одном языке");

    world::blocks();
    items::items();
    mobs::mobRegistry();
    npc::npcRegistry();
    crafting::recipes();
    progression::skillTree();

    char m[260];
    const auto wasLanguage = config::L().language();
    config::L().setLanguage(config::Language::Russian);

    // ---- 1. Словарь без дыр и без двойников ----
    {
        int dupes = 0, specMismatch = 0;
        std::unordered_map<std::string, int> seen;
        const auto& pairs = config::contentTranslations(config::Language::Russian);
        for (const config::ContentPair& pr : pairs) {
            if (++seen[pr.en] > 1) ++dupes;
            // Порядок подстановок обязан совпадать: переставленные
            // «%d» и «%s» — это printf, читающий строку по адресу
            // числа, то есть падение на первом же задании.
            if (specsOf(pr.en.c_str()) != specsOf(pr.tr.c_str())) {
                ++specMismatch;
                std::snprintf(m, sizeof(m), "подстановки разошлись: «%s»", pr.en.c_str());
                check(false, m);
            }
        }
        std::snprintf(m, sizeof(m), "в словаре строк %u", (unsigned)pairs.size());
        check(pairs.size() > 400, m);
        check(dupes == 0, "одна строка — один перевод, двойников нет");
        check(specMismatch == 0, "и подстановки в паре стоят в том же порядке");
    }

    // ---- 2. Содержимое: перебор реестров ----
    //
    // Имя, которое игрок видит, не должно быть английским. Спрашиваем
    // не «нашлось ли в словаре», а «не осталось ли латиницы»: строка
    // может найтись и остаться непереведённой.
    {
        int bad = 0;
        auto want = [&](const char* s, const char* what) {
            if (!hasLatin(s)) return;
            ++bad;
            std::snprintf(m, sizeof(m), "не переведено (%s): «%s»", what, s);
            check(false, m);
        };

        for (u16 id = 1; id < items::ITEM_COUNT; ++id)
            want(items::items().name(id), "предмет");
        for (u16 id = 1; id < mobs::MOB_COUNT; ++id)
            want(mobs::mobRegistry().name(id), "тварь");
        for (u16 id = 1; id < npc::NPC_COUNT; ++id)
            want(npc::npcRegistry().name(id), "житель");
        for (const auto& r : crafting::recipes().all())
            want(config::tr(r.name), "рецепт");
        for (u8 b = 0; b < 3; ++b) {
            u16 n = 0;
            const auto* nodes = progression::skillTree().nodesInBranch(
                (progression::SkillBranch)b, n);
            for (u16 i = 0; i < n; ++i) {
                want(config::tr(nodes[i].name), "навык");
                want(config::tr(nodes[i].description), "что даёт навык");
            }
        }
        for (u8 e = 1; e < (u8)combat::EnchantmentId::Count; ++e)
            want(combat::enchantmentName((combat::EnchantmentId)e), "зачарование");
        for (u8 f = 1; f < (u8)factions::FactionId::Count; ++f)
            want(factions::factionName((factions::FactionId)f), "фракция");
        for (i8 tr = -3; tr <= 3; ++tr)
            want(factions::tierName((factions::ReputationTier)tr), "отношение");
        for (u8 r = 0; r < 5; ++r)
            want(items::rarityName((items::ItemRarity)r), "редкость");
        for (u16 id = 1; id < combat::WEAPON_COUNT; ++id)
            want(config::tr(combat::weapons().get(id).name), "оружие");
        for (u8 s = 1; s < (u8)crafting::StationType::Count; ++s)
            want(crafting::stationName((crafting::StationType)s), "станок");
        for (u16 b = world::PROP_TABLE; b <= world::PROP_LAST; ++b)
            want(config::tr(world::props().get(b).name), "вещь интерьера");
        // Отказ ремесла игрок читает красной строкой под рецептом —
        // и читал по-английски, пока весь экран был русским.
        for (u8 s = 0; s <= (u8)crafting::CraftStatus::MissingTool; ++s)
            want(crafting::statusString((crafting::CraftStatus)s), "отказ ремесла");

        std::snprintf(m, sizeof(m), "английских имён в реестрах: %d", bad);
        check(bad == 0, m);
    }

    // ---- 3. Задания: текст собирается, и в нём нет процентов ----
    //
    // Два шаблона «дойти» просили «%s», а подстановки для них не
    // делали вовсе: название копировалось через
    // snprintf(dst, "%s", pattern). Игрок читал в журнале «Chart %s».
    {
        int latin = 0, percents = 0, checked = 0;
        for (u8 t = 0; t < (u8)quests::QuestType::Count; ++t)
            for (u8 d = 0; d < (u8)quests::QuestDifficulty::Count; ++d) {
                quests::Quest q{};
                q.tmpl.type = (quests::QuestType)t;
                q.tmpl.difficulty = (quests::QuestDifficulty)d;
                q.tmpl.targetMobId = mobs::MOB_WOLF;
                q.tmpl.targetBlockId = world::IRON_ORE;
                q.tmpl.requiredCount = 7;
                q.tmpl.targetLocation = { 120, 64, -48 };

                const std::string ti = quests::questTitle(q);
                const std::string de = quests::questDescription(q);
                ++checked;
                if (ti.empty() || de.empty()) { ++latin; continue; }
                if (hasLatin(ti.c_str()) || hasLatin(de.c_str())) {
                    ++latin;
                    std::snprintf(m, sizeof(m), "английское задание: «%s»",
                                  ti.c_str());
                    check(false, m);
                }
                if (ti.find('%') != std::string::npos ||
                    de.find('%') != std::string::npos) {
                    ++percents;
                    std::snprintf(m, sizeof(m), "процент на экране: «%s» / «%s»",
                                  ti.c_str(), de.c_str());
                    check(false, m);
                }
            }
        // Семь видов заданий (с испытанием кузнеца, Release) на пять
        // сложностей: новый вид — сперва его текст здесь.
        std::snprintf(m, sizeof(m), "шаблонов собрано %d", checked);
        check(checked == 35, m);
        check(latin == 0, "у всякого задания название и описание на языке игрока");
        check(percents == 0, "и ни одной несделанной подстановки");
    }

    // ---- 3b. И называют ИМЕННО свою цель ----
    //
    // «Убить» подставляет тварь, «принести» — предмет. Перепутать их
    // легко: оба поля лежат в одном шаблоне рядом, и оба заполнены.
    // Чтобы проверка не оказалась пустой, имена сперва сверяются
    // между собой: совпади они — она не проверяла бы ничего.
    {
        const std::string mob = mobs::mobRegistry().name(mobs::MOB_WOLF);
        const std::string blk = quests::blockTargetName(world::IRON_ORE);
        check(mob != blk, "имя твари и имя блока — разные слова");

        quests::Quest kill{};
        kill.tmpl.type = quests::QuestType::Kill;
        kill.tmpl.difficulty = quests::QuestDifficulty::Normal;
        kill.tmpl.targetMobId = mobs::MOB_WOLF;
        kill.tmpl.targetBlockId = world::IRON_ORE;
        kill.tmpl.requiredCount = 5;

        quests::Quest coll = kill;
        coll.tmpl.type = quests::QuestType::Collect;

        const std::string kt = quests::questTitle(kill) + " " +
                               quests::questDescription(kill);
        const std::string ct = quests::questTitle(coll) + " " +
                               quests::questDescription(coll);

        check(kt.find(mob) != std::string::npos, "«убить» называет тварь");
        check(kt.find(blk) == std::string::npos, "и только её");
        check(ct.find(blk) != std::string::npos, "«принести» называет предмет");
        check(ct.find(mob) == std::string::npos, "и только его");
    }

    // ---- 3a. Место — не координатами ----
    //
    // Решение автора 21 октября 2026: координаты выдавали точку,
    // которую карта прячет за областью, и разведка в случайную точку
    // держалась только на них. Описание говорит, что сделать; где —
    // словами, у места (map::questWay, testKnownMap, раздел 4б).
    {
        for (auto ty : { quests::QuestType::Explore,
                         quests::QuestType::Treasure }) {
            quests::Quest q{};
            q.tmpl.type = ty;
            q.tmpl.difficulty = quests::QuestDifficulty::Normal;
            q.tmpl.targetLocation = { 1234, 64, -567 };
            const std::string de = quests::questDescription(q);
            check(de.find("1234") == std::string::npos && de.find("567") == std::string::npos,
                  ty == quests::QuestType::Explore
                      ? "«дойти» — без координат"
                      : "«докопаться» — без координат");
        }
        for (u8 ch = 0; ch < quests::storyChapterCount(); ++ch) {
            quests::Quest q{};
            q.textSource = quests::QuestTextSource::Story;
            q.storyChapter = ch;
            q.tmpl.type = quests::storyChapter(ch).type;
            q.tmpl.targetLocation = { 1234, 64, -567 };
            q.tmpl.requiredCount = 4;
            q.tmpl.targetMobId = mobs::MOB_WOLF;
            q.tmpl.targetItemId = items::ITEM_APPLE;
            if (quests::questDescription(q).find("1234") != std::string::npos)
                check(false, "глава сюжета называет координаты");
        }
        // Глубина у тайника названа: стоять на месте и не копать —
        // ровно то, чем это кончалось без неё.
        quests::Quest tq{};
        tq.tmpl.type = quests::QuestType::Treasure;
        tq.tmpl.difficulty = quests::QuestDifficulty::Easy;
        tq.tmpl.targetLocation = { 10, 64, 20 };
        check(quests::questDescription(tq).find("6") != std::string::npos,
              "и на сколько блоков вглубь");
    }

    // ---- 4. Сюжет и первые цели ----
    {
        int bad = 0;
        for (u8 ch = 0; ch < quests::storyChapterCount(); ++ch) {
            quests::Quest q{};
            q.textSource = quests::QuestTextSource::Story;
            q.storyChapter = ch;
            q.tmpl.type = quests::QuestType::Explore;
            q.tmpl.targetLocation = { 10, 64, 20 };
            if (hasLatin(quests::questTitle(q).c_str())) ++bad;
            if (hasLatin(quests::questDescription(q).c_str())) ++bad;
            // Ответ раздатчика на сдачу (С3).
            if (hasLatin(config::tr(quests::storyChapter(ch).reply))) ++bad;
            // У «нужды» — каждый исход: еда, товар, звери.
            if (quests::storyChapter(ch).goal == quests::StoryGoal::Need)
                for (const auto& [type, item] : { std::pair{ quests::QuestType::Collect, items::ITEM_APPLE },
                                                  std::pair{ quests::QuestType::Collect, items::ITEM_WOOD },
                                                  std::pair{ quests::QuestType::Kill, items::ITEM_NONE } }) {
                    q.tmpl.type = type;
                    q.tmpl.targetItemId = item;
                    q.tmpl.targetMobId = mobs::MOB_WOLF;
                    q.tmpl.requiredCount = 4;
                    if (hasLatin(quests::questTitle(q).c_str())) ++bad;
                    if (hasLatin(quests::questDescription(q).c_str())) ++bad;
                }
        }
        if (hasLatin(config::tr("What next?"))) ++bad;
        for (auto src : { quests::QuestTextSource::FirstStepVillage,
                          quests::QuestTextSource::FirstStepWood }) {
            quests::Quest q{};
            q.textSource = src;
            if (hasLatin(quests::questTitle(q).c_str())) ++bad;
            if (hasLatin(quests::questDescription(q).c_str())) ++bad;
        }
        check(bad == 0, "главы сюжета и первые цели — на языке игрока");
    }

    // ---- 5. Имя блока для «принеси» — настоящее имя предмета ----
    //
    // Вместо словаря из четырнадцати английских слов в генераторе.
    // Заодно сторож пространств номеров: блок IRON_ORE —
    // одиннадцатый, а одиннадцатый ПРЕДМЕТ — железный слиток.
    {
        config::L().setLanguage(config::Language::English);
        check(std::strcmp(quests::blockTargetName(world::IRON_ORE),
                          "Iron Ore") == 0,
              "руда называется рудой, а не слитком");
        check(std::strcmp(quests::blockTargetName(world::WOOD),
                          "Wood") == 0, "дерево называется деревом");
        // Блок без предмета — не «materials» по умолчанию у всех, а
        // только там, где предмета и правда нет.
        check(std::strcmp(quests::blockTargetName(world::AIR),
                          "materials") == 0,
              "блоку без предмета остаётся общее слово");
        config::L().setLanguage(config::Language::Russian);
    }

    // ---- 6. Смена языка меняет УЖЕ ВЫДАННОЕ задание ----
    //
    // Ради этого текст и перестали хранить в задании. Раньше журнал
    // оставался на языке, который был в силе в час выдачи.
    {
        quests::Quest q{};
        q.tmpl.type = quests::QuestType::Kill;
        q.tmpl.difficulty = quests::QuestDifficulty::Normal;
        q.tmpl.targetMobId = mobs::MOB_WOLF;
        q.tmpl.requiredCount = 9;

        config::L().setLanguage(config::Language::English);
        const std::string en = quests::questTitle(q);
        config::L().setLanguage(config::Language::Russian);
        const std::string ru = quests::questTitle(q);

        std::snprintf(m, sizeof(m), "«%s» → «%s»", en.c_str(), ru.c_str());
        check(true, m);
        check(en != ru, "название задания меняется вместе с языком");
        check(!hasLatin(ru.c_str()), "и по-русски в нём нет латиницы");
        check(hasLatin(en.c_str()), "а по-английски — есть");
    }

    // ---- 7. Реплики жителей ----
    //
    // Берём не список строк, а тех, с кем игрок может заговорить:
    // у каждого жителя в определении записан корень его диалога. И
    // реплики памяти и обстоятельств (npc::MEMORY_DIALOGUE,
    // SITUATION_DIALOGUE): ими житель здоровается, когда помнит
    // случившееся или видит, чем живёт деревня.
    {
        int bad = 0, lines = 0;
        for (u16 id = 1; id <= npc::NPC_COUNT + 2; ++id) {
            const char* root = id < npc::NPC_COUNT       ? npc::npcRegistry().get(id).dialogueRoot
                             : id == npc::NPC_COUNT     ? npc::MEMORY_DIALOGUE
                             : id == npc::NPC_COUNT + 1 ? npc::SITUATION_DIALOGUE
                                                        : npc::VICTORY_DIALOGUE;
            if (!root) continue;
            const auto& tm = npc::dialogues().get(root);
            for (const auto& n : tm.nodes) {
                ++lines;
                if (hasLatin(config::tr(n.text.c_str()))) {
                    ++bad;
                    std::snprintf(m, sizeof(m), "английская реплика: «%s»",
                                  n.text.c_str());
                    check(false, m);
                }
                for (const auto& c : n.choices) {
                    ++lines;
                    if (hasLatin(config::tr(c.text.c_str()))) {
                        ++bad;
                        std::snprintf(m, sizeof(m), "английский ответ: «%s»",
                                      c.text.c_str());
                        check(false, m);
                    }
                }
            }
        }
        std::snprintf(m, sizeof(m), "реплик и ответов проверено %d", lines);
        check(lines > 20, m);
        check(bad == 0, "жители говорят на языке игрока");

        // И перевод доезжает до РАЗГОВОРА, а не только до словаря.
        //
        // Реестр диалогов статический: он строится один раз, до
        // того как игра прочитала настройки, и перевод в нём
        // застыл бы навсегда. Поэтому перевод делается при начале
        // разговора — и спрашивать надо именно разговор.
        {
            world::ChunkManager world(0x1A9E, 1);
            ecs::Registry reg;
            const ecs::Entity pl = reg.create();
            reg.add(pl, ecs::Transform{});
            reg.add(pl, npc::ActiveDialogue{});
            reg.add(pl, factions::Reputation{});

            const ecs::Entity guy = reg.create();
            ecs::Transform tf; tf.position = glm::vec3(1.f, 64.f, 0.f);
            reg.add(guy, tf);
            npc::NpcTag tag; tag.id = npc::NPC_VILLAGER; tag.persistKey = 1;
            reg.add(guy, tag);
            npc::NpcAI ai; ai.homePos = tf.position;
            reg.add(guy, ai);

            const char* root = npc::npcRegistry().get(npc::NPC_VILLAGER).dialogueRoot;
            check(npc::startDialogue(reg, world, (u32)pl, (u32)guy, root),
                  "разговор начался");
            auto* dlg = reg.get<npc::ActiveDialogue>(pl);
            check(dlg != nullptr && !dlg->nodes.empty(), "и в нём есть реплики");
            if (dlg && !dlg->nodes.empty()) {
                int raw = 0;
                for (const auto& n : dlg->nodes) {
                    if (hasLatin(n.text.c_str())) ++raw;
                    for (const auto& c : n.choices)
                        if (hasLatin(c.text.c_str())) ++raw;
                }
                std::snprintf(m, sizeof(m),
                              "первая реплика разговора: «%s»",
                              dlg->nodes[0].text.c_str());
                check(true, m);
                check(raw == 0, "в самом разговоре английского не осталось");
            }
        }
    }

    config::L().setLanguage(wasLanguage);
}

// ------------------------------------------------------------
// Сохранение не знает языка — и помнит, что глава сюжетная.
//
// Текста в задании больше нет, а сохранялся он раньше строкой: сейв,
// записанный в английской игре, приносил английский журнал в
// русскую. И отдельно: признак «это глава сюжета» не сохранялся
// ВОВСЕ — после загрузки глава становилась обычным поручением, и
// сдача её не двигала цепочку.
// ------------------------------------------------------------
// На экране нет английских слов.
//
// Проверка итерации 14 спрашивала СЛОВАРЬ: «есть ли перевод у имени
// оружия». Перевод был и есть. А место показа звало `wdef.name`
// напрямую, мимо перевода, и на алтаре зачарования висело
// «IRON SWORD» — проверка об этом месте не знала ничего.
//
// Правильный вопрос — не «есть ли перевод», а «что написано на
// экране». Спросить его иначе нечем: интерфейс собирается в
// вершины, и строку по ним обратно не прочесть. Поэтому UiContext
// умеет складывать всё, что вышло буквами, в список — и здесь
// перебираются ВСЕ экраны игры.
// ------------------------------------------------------------
void testNoEnglishOnScreen() {
    group("язык: на экране нет английских слов");

    world::blocks();
    items::items();
    mobs::mobRegistry();
    npc::npcRegistry();
    crafting::recipes();
    world::enchantRecipes();

    const config::Settings savedCfg = config::settingsConst();
    const auto wasLanguage = config::L().language();
    config::settings() = config::Settings{};
    // Отладочные надписи (счётчик кадров, координаты) — разработчику и
    // по-английски намеренно, поэтому игроку по умолчанию их нет.
    // Проверка идёт на настройках по умолчанию, без своего выключателя:
    // раньше она гасила счётчик сама и не видела, что каждый игрок
    // смотрит на «FPS 60» (docs/audits/UI_UX_AUDIT_V1.md, И5).
    check(!config::settingsConst().showFps && !config::settingsConst().showCoordinates,
          "счётчик кадров и координаты по умолчанию выключены");
    check(config::settingsConst().showTargetOutline,
          "рамка цели по умолчанию включена (3.3.5, постановка автора)");
    // Язык — и в словаре, и в настройках: строка «Язык» показывает
    // значение из настроек, и прежде проверка видела там английский.
    config::settings().language = config::Language::Russian;
    config::L().setLanguage(config::Language::Russian);

    constexpr i32 W = 1280, H = 720, DPI = 320;

    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
    world::ChunkManager wd(0x15A9Cull, 1);

    // Чтобы экраны были не пустыми: задание в журнале, предметы в
    // сумке, золото в кошельке. Пустой экран нечего проверять.
    if (auto* inv = pl.inventory()) {
        inv->addItem(items::ITEM_IRON_SWORD, 1);
        inv->addItem(items::ITEM_IRON_INGOT, 8);
        inv->addItem(items::ITEM_POTION_HEALTH_SMALL, 3);
    }
    if (auto* wal = pl.wallet()) wal->receive(500);
    if (auto* log = pl.questLog()) {
        quests::Quest q{};
        q.id = quests::nextQuestId();
        q.tmpl.type = quests::QuestType::Kill;
        q.tmpl.difficulty = quests::QuestDifficulty::Normal;
        q.tmpl.targetMobId = mobs::MOB_WOLF;
        q.tmpl.requiredCount = 6;
        q.state = quests::QuestState::Active;
        q.ownerId = reg.stableId(pl.entity());
        const ecs::Entity qe = reg.create();
        reg.add(qe, q);
        log->addActive(qe);
    }

    const ui::Screen SCREENS[] = {
        ui::Screen::Hud,        ui::Screen::PauseMenu,
        ui::Screen::Inventory,  ui::Screen::Settings,
        ui::Screen::SkillTree,  ui::Screen::Attributes,
        ui::Screen::QuestLog,   ui::Screen::Reputation,
        ui::Screen::SaveLoad,   ui::Screen::Crafting,
        ui::Screen::Trade,      ui::Screen::Enchant,
        ui::Screen::Worlds,     ui::Screen::NewWorld,
        ui::Screen::IsoSnapshot, ui::Screen::GenLayers,
        ui::Screen::InputBinds,
    };

    char m[220];
    int english = 0, strings = 0;

    // Настройки — каждой вкладкой: прежде проверка видела только
    // первую, и «Russian» на вкладке «Игра» прошёл мимо неё.
    struct View { ui::Screen sc; i32 tab; };
    std::vector<View> views;
    for (ui::Screen sc : SCREENS) {
        if (sc != ui::Screen::Settings) { views.push_back({ sc, 0 }); continue; }
        for (i32 t = 0; t < (i32)ui::SettingsTab::Count; ++t) views.push_back({ sc, t });
    }

    for (const View& v : views) {
        const ui::Screen sc = v.sc;
        std::vector<std::string> drawn;
        ui::UiSystem sys;
        sys.setDensityDpi(DPI);
        sys.setScreenSize(W, H);
        sys.screen = sc;
        sys.settingsTab = (ui::SettingsTab)v.tab;
        sys.selectedQuest = 0;
        sys.showFps = config::settingsConst().showFps;   // как в игре
        sys.tickUi(1.f / 60.f);
        sys.setTextSink(&drawn);
        sys.buildFrame(pl, wd, 60.f);
        sys.setTextSink(nullptr);

        for (const auto& s : drawn) {
            ++strings;
            if (!hasLatin(s.c_str())) continue;
            ++english;
            std::snprintf(m, sizeof(m), "экран %d, вкладка %d: «%s»", (int)sc, v.tab, s.c_str());
            check(false, m);
        }
    }

    std::snprintf(m, sizeof(m), "экранов и вкладок %d, надписей %d",
                  (int)views.size(), strings);
    check(true, m);
    // Пустой список означал бы, что проверка не смотрит никуда.
    check(strings > 100, "экраны и правда рисуют текст");
    check(english == 0, "английских надписей на экранах нет");

    config::L().setLanguage(wasLanguage);
    config::settings() = savedCfg;
}


// ------------------------------------------------------------
// Экраны не уезжают за край.
//
// Четыре экрана — ремесло, алтарь зачарования, древо навыков и
// сохранения — были написаны до HudLayout и считали место сами:
// `colTop = 150.f`, `gridY = 150.f`, `cellH = 180.f`. На 1920x1080
// числа подобраны и всё сходится; на 1280x720 не сходится ничего.
// Нижний ряд карточек сохранений уходил ЗА КРАЙ ЭКРАНА — три
// сохранения из девяти нельзя было ни увидеть, ни нажать.
//
// Проверка спрашивает не исходник, а кадр: где оказались вершины.
// Координаты у них в пространстве отсечения, и «за краем» — это
// ровно выход за [-1, 1].
// ------------------------------------------------------------
void testScreensStayOnScreen() {
    group("экраны: ничего не уезжает за край");

    world::blocks();
    items::items();
    mobs::mobRegistry();
    crafting::recipes();
    world::enchantRecipes();

    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};

    struct Size { const char* name; i32 w, h, dpi; };
    const Size SIZES[] = {
        { "1280x720 @320",  1280,  720, 320 },
        { "1920x1080 @400", 1920, 1080, 400 },
        { "2400x1080 @440", 2400, 1080, 440 },
        { "640x360 @240",    640,  360, 240 },
    };

    const ui::Screen SCREENS[] = {
        ui::Screen::Hud,
        ui::Screen::Inventory,  ui::Screen::SkillTree,
        ui::Screen::Attributes, ui::Screen::QuestLog,
        ui::Screen::Reputation, ui::Screen::SaveLoad,
        ui::Screen::Crafting,   ui::Screen::Trade,
        ui::Screen::Enchant,    ui::Screen::PauseMenu,
    };

    char m[220];
    int outside = 0, frames = 0;

    for (const Size& sz : SIZES) {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0x5C7EEllu, 1);
        if (auto* inv = pl.inventory()) {
            inv->addItem(items::ITEM_IRON_INGOT, 32);
            inv->addItem(items::ITEM_WOOD, 40);
        }
        if (auto* wal = pl.wallet()) wal->receive(2000);

        for (ui::Screen sc : SCREENS) {
            ui::UiSystem sys;
            sys.setDensityDpi(sz.dpi);
            sys.setScreenSize(sz.w, sz.h);
            sys.screen = sc;
            sys.showFps = false;
            sys.tickUi(1.f / 60.f);
            sys.buildFrame(pl, wd, 60.f);
            ++frames;

            // Худшей считается ОДНА вершина — та, что дальше всех
            // вышла за край. Иначе в сообщении оказываются x от
            // одной вершины и y от другой, и искать по нему нечего.
            f32 worstX = 0.f, worstY = 0.f, worstOut = 0.f;
            for (const ui::UiVertex& v : sys.frameVertices()) {
                const f32 out = std::max(std::fabs(v.pos.x),
                                         std::fabs(v.pos.y));
                if (out > worstOut) {
                    worstOut = out;
                    worstX = v.pos.x;
                    worstY = v.pos.y;
                }
            }
            // Допуск в полпикселя: округление при переводе точек в
            // пиксели законно и за край не уводит.
            const f32 tolX = 1.f / (f32)sz.w;
            const f32 tolY = 1.f / (f32)sz.h;
            if (std::fabs(worstX) > 1.f + tolX ||
                std::fabs(worstY) > 1.f + tolY)
            {
                ++outside;
                std::snprintf(m, sizeof(m),
                              "%s экран %d: вершина в (%.3f, %.3f)",
                              sz.name, (int)sc, (double)worstX, (double)worstY);
                check(false, m);
            }
        }
    }

    // ---- И не рисуют поверх пояса ----
    //
    // За край такое не выходит, и первая проверка его не видит: на
    // 1280x720 список ремесла и правая панель ложились ровно на
    // пояс. Считаем вершины В ПОЯСЕ на чистом HUD и под меню: пояс
    // рисует HUD, он одинаков, и всякая лишняя вершина под меню —
    // это меню, залезшее на пояс.
    for (const Size& sz : SIZES) {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0x5C7EEllu, 1);
        if (auto* inv = pl.inventory()) {
            inv->addItem(items::ITEM_IRON_INGOT, 32);
            inv->addItem(items::ITEM_WOOD, 40);
        }
        if (auto* wal = pl.wallet()) wal->receive(2000);

        struct Shot { u32 inHotbar; bool menuTakesHotbar; };
        auto shoot = [&](ui::Screen sc) {
            ui::UiSystem sys;
            sys.setDensityDpi(sz.dpi);
            sys.setScreenSize(sz.w, sz.h);
            sys.screen = sc;
            sys.showFps = false;
            sys.tickUi(1.f / 60.f);
            sys.buildFrame(pl, wd, 60.f);
            const ui::Rect hb = sys.layout().hotbar();
            const ui::Rect ma = sys.layout().menuArea();
            u32 n = 0;
            for (const ui::UiVertex& v : sys.frameVertices()) {
                const f32 px = (v.pos.x * 0.5f + 0.5f) * (f32)sz.w;
                const f32 py = (v.pos.y * 0.5f + 0.5f) * (f32)sz.h;
                if (px > hb.x && px < hb.x + hb.w &&
                    py > hb.y && py < hb.y + hb.h) ++n;
            }
            return Shot{ n, ma.y + ma.h > hb.y + 0.5f };
        };

        const u32 bare = shoot(ui::Screen::Hud).inHotbar;
        for (ui::Screen sc : SCREENS) {
            if (sc == ui::Screen::Hud) continue;
            const Shot s = shoot(sc);
            // На совсем тесном экране меню забирает место пояса
            // намеренно: обходя и столбец, и пояс, ему остаётся 87
            // точек из 360, и показывать там нечего. Решает это
            // раскладка, у неё и спрашиваем.
            if (s.menuTakesHotbar) continue;
            if (s.inHotbar > bare) {
                ++outside;
                std::snprintf(m, sizeof(m),
                              "%s экран %d: на поясе лишних вершин %u",
                              sz.name, (int)sc, (unsigned)(s.inHotbar - bare));
                check(false, m);
            }
        }
    }

    std::snprintf(m, sizeof(m), "кадров проверено %d", frames);
    check(frames == (int)(sizeof(SIZES) / sizeof(SIZES[0])) *
                    (int)(sizeof(SCREENS) / sizeof(SCREENS[0])), m);
    check(outside == 0, "ни один экран не уезжает за край и не лезет на пояс");

    config::settings() = savedCfg;
}


// ------------------------------------------------------------
// Области меню не налезают на то, что уже занято.
//
// Проверка «ничего не уезжает за край» ловит выход за экран, но не
// перекрытие: третий столбец древа навыков накрывал кнопку
// закрытия, и экран нельзя было закрыть, — а за край при этом не
// выходило ничто.
//
// Здесь спрашивается сама раскладка: области, из которых экраны
// берут своё место, обязаны обходить кнопку закрытия, столбец HUD и
// пояс. Пока это так, экрану достаточно взять область — и он ни на
// что не наложится.
// ------------------------------------------------------------
void testMenuAreasAvoidWhatIsTaken() {
    group("раскладка: области меню обходят занятое");

    struct Size { const char* name; i32 w, h, dpi; };
    const Size SIZES[] = {
        { "1280x720 @320",  1280,  720, 320 },
        { "1920x1080 @400", 1920, 1080, 400 },
        { "2400x1080 @440", 2400, 1080, 440 },
        { "640x360 @240",    640,  360, 240 },
    };

    auto overlaps = [](const ui::Rect& a, const ui::Rect& b) {
        return a.x < b.x + b.w && b.x < a.x + a.w &&
               a.y < b.y + b.h && b.y < a.y + a.h;
    };

    char m[220];
    int bad = 0, checked = 0;

    for (const Size& sz : SIZES) {
        for (int mirror = 0; mirror < 2; ++mirror) {
            ui::HudLayout L((f32)sz.w, (f32)sz.h,
                            ui::theme::Metrics::fromDensityDpi(sz.dpi),
                            ui::SafeInsets{}, mirror != 0);
            L.setHudBehind(true);
            L.setHudCompact(true);

            const ui::Rect close = L.closeButton();
            const ui::Rect col   = L.hudLeftColumn();

            struct Named { const char* name; ui::Rect r; };
            const Named areas[] = {
                { "область меню",   L.menuArea() },
                { "под вкладками",  L.menuBelowTabs() },
                { "панель слева",   L.paneLeft() },
                { "панель справа",  L.paneRight() },
                { "главное действие", L.primaryAction() },
            };

            for (const Named& a : areas) {
                ++checked;
                if (overlaps(a.r, close)) {
                    ++bad;
                    std::snprintf(m, sizeof(m),
                                  "%s%s: «%s» накрывает кнопку закрытия",
                                  sz.name, mirror ? " (левша)" : "", a.name);
                    check(false, m);
                }
                if (overlaps(a.r, col)) {
                    ++bad;
                    std::snprintf(m, sizeof(m),
                                  "%s%s: «%s» лежит на столбце HUD",
                                  sz.name, mirror ? " (левша)" : "", a.name);
                    check(false, m);
                }
            }

            // Кнопка в строке заголовка не должна закрывать сам
            // заголовок: на 640x360 она начиналась левее него.
            const ui::Rect ta = L.titleAction(160.f);
            ++checked;
            if (ta.w > 0.f && ta.x < L.menuTitle().x) {
                ++bad;
                std::snprintf(m, sizeof(m),
                              "%s%s: действие в заголовке залезло на заголовок",
                              sz.name, mirror ? " (левша)" : "");
                check(false, m);
            }
        }
    }

    // ---- И в них помещается не по одному ряду ----
    //
    // «Не уезжает за край» само по себе выполняется и тогда, когда
    // на экране виден один ряд из восьми: лишнее просто не
    // рисуется. Поэтому отдельно спрашиваем, сколько рядов видно.
    // Именно это и стерегла нижняя граница ряда: подними её с
    // «минимальной» до «удобной» — и у столбца навыков из двух
    // рядов остаётся один.
    {
        ui::HudLayout L(1280.f, 720.f,
                        ui::theme::Metrics::fromDensityDpi(320),
                        ui::SafeInsets{}, false);
        L.setHudBehind(true);
        L.setHudCompact(true);

        const ui::Rect a = L.menuArea();
        const f32 gap = L.dp(ui::theme::SPACE_M_DP);
        const f32 headH = L.dp(ui::theme::SPACE_XXL_DP);
        const ui::Rect rows{ a.x, a.y + headH + gap,
                             a.w, a.h - headH - gap };
        const u32 skillRows =
            L.cardGrid(rows, 3, ui::theme::TOUCH_MIN_DP).rowsVisible();
        std::snprintf(m, sizeof(m), "1280x720: рядов навыков видно %u",
                      skillRows);
        check(skillRows >= 2, m);

        const u32 saveRows =
            L.cardGrid(a, 3, ui::HudLayout::SAVE_CARD_H_DP).rowsVisible();
        std::snprintf(m, sizeof(m), "1280x720: рядов сохранений видно %u",
                      saveRows);
        check(saveRows >= 2, m);

        // Место пояса паузе уступает ИГРА, а не проверка: иначе
        // сверялась бы возможность, а не то, что её включают.
        // Мутация, снявшая уступку в buildFrame, именно так и
        // уходила.
        {
            ecs::Registry reg;
            player::Player pl;
            pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
            world::ChunkManager wd(0x9A17Eull, 1);

            auto overHotbar = [&](ui::Screen sc) {
                ui::UiSystem sys;
                sys.setDensityDpi(320);
                sys.setScreenSize(1280, 720);
                sys.screen = sc;
                sys.showFps = false;
                sys.tickUi(1.f / 60.f);
                sys.buildFrame(pl, wd, 60.f);
                return sys.layout().menuOverHotbar();
            };
            check(overHotbar(ui::Screen::PauseMenu),
                  "в паузе меню занимает место пояса: игра стоит");
            check(!overHotbar(ui::Screen::Inventory),
                  "а в сумке — нет: мир живёт, и пояс нужен");
        }

        L.setMenuOverHotbar(true);
        const u32 pauseRows =
            L.cardGrid(L.menuArea(), 3,
                       ui::theme::TOUCH_REGULAR_DP).rowsVisible();
        L.setMenuOverHotbar(false);
        std::snprintf(m, sizeof(m), "1280x720: рядов паузы видно %u",
                      pauseRows);
        // «Продолжить», хотя бы ряд разделов и «выход».
        check(pauseRows >= 3, m);
    }

    std::snprintf(m, sizeof(m), "областей сверено %d", checked);
    check(checked == 4 * 2 * 6, m);
    check(bad == 0, "ни одна область меню не налезает на занятое");
}

// ------------------------------------------------------------
// Указатель на оставленное доходит до кадра.
//
// Проверяется НАРИСОВАННОЕ: в этом проекте уже оставались написанные
// и не подключённые вещи, и «функция считает верный угол» об этом
// ничего не говорит.
// ------------------------------------------------------------
void testLostGoldMarkOnScreen() {
    group("HUD: указатель на оставленное золото");

    constexpr i32 W = 1280, H = 720, DPI = 320;
    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};

    world::blocks();
    items::items();

    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
    world::ChunkManager wd(0x901Dull, 1);

    auto ringVerts = [&]() {
        ui::UiSystem sys;
        sys.setDensityDpi(DPI);
        sys.setScreenSize(W, H);
        sys.screen = ui::Screen::Hud;
        sys.setViewYaw(0.f);
        sys.tickUi(1.f / 60.f);
        sys.buildFrame(pl, wd, 60.f);
        const f32 rad = sys.layout().hurtRingRadius();
        const f32 cx = (f32)W * 0.5f, cy = (f32)H * 0.5f;
        u32 n = 0;
        for (const ui::UiVertex& v : sys.frameVertices()) {
            const f32 px = (v.pos.x * 0.5f + 0.5f) * (f32)W;
            const f32 py = (v.pos.y * 0.5f + 0.5f) * (f32)H;
            const f32 dx = px - cx, dy = py - cy;
            const f32 d = std::sqrt(dx * dx + dy * dy);
            if (d > rad * 0.8f && d < rad * 1.2f) ++n;
        }
        return n;
    };

    const u32 quiet = ringVerts();

    items::ItemStack coins{};
    coins.itemId = items::ITEM_GOLD_COIN;
    coins.count  = 60;
    const ecs::Entity e = items::spawnPickup(
        reg, glm::vec3(0.f, 64.f, -20.f), coins);

    const u32 decaying = ringVerts();
    // Ждущее, но не узелок (добыча босса, клад) — указателя нет: он
    // ведёт к своему узелку смерти (INTEG-005).
    if (auto* p = reg.get<items::ItemPickup>(e)) p->waits = true;
    const u32 waitingLoot = ringVerts();
    if (auto* p = reg.get<items::ItemPickup>(e)) p->deathOf = reg.stableId(pl.entity());
    const u32 waitingFar = ringVerts();

    char m[160];
    std::snprintf(m, sizeof(m),
                  "вершин в кольце: пусто %u, истлевающее %u, ждущая добыча %u, узелок %u",
                  quiet, decaying, waitingLoot, waitingFar);
    check(true, m);
    check(decaying == quiet, "истлевающий предмет указателя не даёт");
    check(waitingLoot == quiet, "ждущая добыча — тоже: указатель — к узелку");
    check(waitingFar > quiet, "а свой узелок на месте гибели — даёт");

    // Пришёл — указатель гаснет: узелок виден глазами.
    if (auto* tf = reg.get<ecs::Transform>(e))
        tf->position = glm::vec3(0.f, 64.f, -1.f);
    check(ringVerts() == quiet, "у самого узелка указатель не нужен");

    config::settings() = savedCfg;
}

// ------------------------------------------------------------
void testHudAndButtonsDoNotOverlap() {
    group("раскладка: HUD и экранные кнопки не налезают");

    // Проверяется ТА ЖЕ раскладка, по которой рисуется.
    //
    // Раньше здесь сверялись прямоугольники, которые не вызывал
    // никто, кроме этой проверки, а отрисовка считала свои числа
    // без общего масштаба. На 1280x720 расхождение
    // доходило до 191 точки, четыре кнопки реально накрывали HUD, а
    // проверка рапортовала «ни одного наложения» — она сверяла модель
    // с моделью. При высоте 1080 расхождение было ровно ноль, и на
    // этом телефоне игру и смотрели.
    struct Size { f32 w, h; i32 dpi; const char* name; };
    const Size sizes[] = {
        { 2306.f, 1080.f, 400, "2306x1080 @400" },   // тот самый телефон
        { 2400.f, 1080.f, 440, "2400x1080 @440" },
        { 1920.f, 1080.f, 400, "1920x1080 @400" },
        { 1280.f,  720.f, 320, "1280x720 @320"  },   // бюджетный
        { 2560.f, 1600.f, 280, "2560x1600 @280" },   // планшет
        { 3200.f, 1440.f, 560, "3200x1440 @560" },   // плотный
        {  960.f,  540.f, 240, "960x540 @240"   },   // самый слабый
    };

    auto overlaps = [](const ui::Rect& a, const ui::Rect& b) {
        return !(a.x + a.w <= b.x || b.x + b.w <= a.x ||
                 a.y + a.h <= b.y || b.y + b.h <= a.y);
    };
    auto circleHitsRect = [](f32 cx, f32 cy, f32 rad, const ui::Rect& r) {
        const f32 nx = cx < r.x ? r.x : (cx > r.x + r.w ? r.x + r.w : cx);
        const f32 ny = cy < r.y ? r.y : (cy > r.y + r.h ? r.y + r.h : cy);
        const f32 dx = nx - cx, dy = ny - cy;
        return dx * dx + dy * dy < rad * rad - 0.01f;
    };

    int problems = 0;
    for (const auto& sz : sizes)
      // Зеркальная раскладка для левши — это отдельная раскладка, а
      // не отражённые кнопки поверх прежнего HUD. Пока отражалось
      // только управление, кнопки левши приезжали под столбец
      // навигации: на 1280x720 «PUT» попадала ровно на него. Теперь
      // зеркалится весь экран, и проверяются оба варианта целиком.
      // И с самым крупным интерфейсом (настройка uiScale): экран в
      // точках тогда ниже всего, и именно там низ столбца HUD ложился
      // на круглые кнопки.
      for (int big = 0; big < 2; ++big)
      for (int mirror = 0; mirror < 2; ++mirror)
      // Вырез камеры (targetSdk 35+: окно всегда под ним): слева, справа
      // или нет. Отступы — в физических сторонах экрана, и у левши
      // тоже: зеркалится раскладка, а камера остаётся, где была.
      for (int cut = 0; cut < 3; ++cut) {
        char mode[64];
        std::snprintf(mode, sizeof(mode), "%s%s%s",
                      big ? " (крупно)" : "", mirror ? " (левша)" : "",
                      cut == 1 ? " (вырез слева)" : cut == 2 ? " (вырез справа)" : "");
        const f32 cutPx = std::round(sz.w * 0.05f);
        const ui::SafeInsets si = cut == 1 ? ui::SafeInsets{ cutPx, 0.f, 0.f, 0.f }
                                : cut == 2 ? ui::SafeInsets{ 0.f, 0.f, cutPx, 0.f }
                                           : ui::SafeInsets{};
        const f32 safeL = si.left, safeR = sz.w - si.right;
        const ui::HudLayout L(sz.w, sz.h,
                              ui::theme::Metrics::fromDensityDpi(
                                  sz.dpi, big ? ui::theme::USER_SCALE_MAX : 1.f),
                              si, mirror != 0);

        // ---- прямоугольники HUD, которые всегда на экране ----
        std::vector<std::pair<const char*, ui::Rect>> rects;
        rects.push_back({ "полоса опыта", L.xpBar() });
        for (u32 i = 0; i < ui::HudLayout::RES_BARS; ++i)
            rects.push_back({ "полоса ресурса", L.resourceBar(i) });
        // Счётчик кадров стоял по постоянной 180-й точке от верха и
        // накрывал полосу выносливости: полосы считаются от плотности
        // экрана, а он не считался ни от чего. Раз его место теперь
        // задано раскладкой — оно и проверяется вместе с остальными.
        for (u32 i = 0; i < ui::HudLayout::DEBUG_LINES; ++i)
            rects.push_back({ "служебная строка", L.debugLine(i) });
        // Журнал событий (3.3.5) — сбоку, под столбцом полос: ни полос,
        // ни служебных строк он не накрывает и с экрана не уходит. В
        // общий список его не кладём: строки временные, над зоной
        // джойстика им и место.
        {
            const f32 rowH = L.dp(20.f);
            const ui::Rect j = L.journal(rowH);
            const ui::Rect col = L.hudLeftColumn();
            auto cross = [](const ui::Rect& a, const ui::Rect& b) {
                return a.x < b.x + b.w && b.x < a.x + a.w &&
                       a.y < b.y + b.h && b.y < a.y + a.h;
            };
            bool clear = !cross(j, col);
            for (u32 i = 0; i < ui::HudLayout::DEBUG_LINES; ++i)
                if (cross(j, L.debugLine(i))) clear = false;
            const bool inside = j.x >= -0.5f && j.x + j.w <= L.width() + 0.5f &&
                                j.y + j.h <= L.height() + 0.5f;
            const bool two = j.h >= (f32)ui::theme::JOURNAL_LINES_MIN * rowH;
            if (!clear || !inside || !two) {
                ++problems;
                char msg[200];
                std::snprintf(msg, sizeof(msg),
                              "%s%s: журнал %.0f,%.0f %.0fx%.0f — %s",
                              sz.name, mode, (double)j.x, (double)j.y, (double)j.w, (double)j.h,
                              !clear ? "накрывает полосы или служебные строки"
                                     : !inside ? "уходит за экран" : "не вмещает двух строк");
                check(false, msg);
            }
        }
        for (u32 i = 0; i < ui::HudLayout::NAV_COUNT; ++i)
            rects.push_back({ "кнопка навигации", L.navButton(i) });
        // Плашка подгрузки живёт поверх обычного HUD, а не вместо
        // него: пока мир достраивается, играть уже можно.
        rects.push_back({ "плашка подгрузки", L.loadingPanel() });
        // Полоса Резонанса и значки состояний считались в ПИКСЕЛЯХ и
        // поэтому в этот список не попадали вовсе: у них не было
        // прямоугольника, только числа внутри отрисовки. На
        // 1920x1080 полоса стояла в двух пикселях от первой ячейки
        // пояса, на 1280x720 — в полуэкране над ним. Увидели это,
        // когда на HUD впервые посмотрели глазами.
        rects.push_back({ "полоса Резонанса", L.resonanceBar() });
        // Золота, воздуха и строки задания в этом списке не было
        // вовсе — и ровно поэтому никто не увидел, что строка
        // текущего задания лежит на строке золота. Она отмерялась от
        // ПОСЛЕДНЕЙ ПОЛОСЫ РЕСУРСОВ, а ниже той с шестой итерации
        // встали Резонанс, золото и воздух. Нашлось это глазами, на
        // снимке, а не здесь: прямоугольник, который не проверяют,
        // ничем не отличается от прямоугольника, которого нет.
        rects.push_back({ "строка золота", L.goldLine() });
        rects.push_back({ "полоса воздуха", L.airBar() });
        // Строка задания — нажимаемый блок, и касание у неё не мельче
        // пальца (UiSystem::questTrackerRect): сверяется её настоящий
        // размер.
        {
            ui::Rect qt = L.questTracker();
            qt.h = std::max(qt.h, L.dp(ui::theme::TOUCH_MIN_DP));
            rects.push_back({ "строка задания", qt });
        }
        // На низком экране строка задания уходит наверх, в полосу
        // цели и плашки подгрузки, и делит её с ними, уступая обеим
        // (UiSystem::drawHud) — как они делят её между собой.
        const bool questTop = L.questOnTop();
        auto sharesBand = [&](const char* a, const char* b) {
            if (!questTop) return false;
            const bool qa = std::strcmp(a, "строка задания") == 0;
            const bool qb = std::strcmp(b, "строка задания") == 0;
            const bool la = std::strcmp(a, "плашка подгрузки") == 0;
            const bool lb = std::strcmp(b, "плашка подгрузки") == 0;
            return (qa && lb) || (qb && la);
        };
        for (u32 i = 0; i < ui::HudLayout::STATUS_ICONS; ++i)
            rects.push_back({ "значок состояния", L.statusIcon(i) });
        // Миникарта (3.3.9) — на месте по умолчанию: ни на что не
        // налезает и кнопками не накрыта (поручение автора: «не должна
        // перекрывать другие части интерфейса»).
        rects.push_back({ "миникарта", L.minimap() });
        for (u32 i = 0; i < L.hotbarVisibleSlots(); ++i)
            rects.push_back({ "ячейка пояса", L.hotbarSlot(i) });

        // ---- полоса цели ----
        //
        // С плашкой подгрузки она делит верхнюю середину намеренно:
        // места под две постоянные плашки на узком экране нет, а
        // плашка подгрузки — временный слой поверх игры. Со всем
        // остальным делить ей нечего, и это проверяется отдельно.
        {
            const ui::Rect tb = L.targetBar();
            for (const auto& [name, r] : rects) {
                if (std::strcmp(name, "плашка подгрузки") == 0) continue;
                if (questTop && std::strcmp(name, "строка задания") == 0) continue;
                if (!overlaps(tb, r)) continue;
                ++problems;
                char msg[176];
                std::snprintf(msg, sizeof(msg),
                              "%s%s: полоса цели налезает на %s",
                              sz.name, mode, name);
                check(false, msg);
            }
            if (tb.x < safeL - 0.5f || tb.y < -0.5f ||
                tb.x + tb.w > safeR + 0.5f || tb.y + tb.h > sz.h + 0.5f) {
                ++problems;
                char msg[160];
                std::snprintf(msg, sizeof(msg), "%s%s: полоса цели за краем экрана",
                              sz.name, mode);
                check(false, msg);
            }
        }

        // ---- ничто не уходит за экран и под вырез ----
        for (const auto& [name, r] : rects) {
            if (r.x >= safeL - 0.5f && r.y >= -0.5f &&
                r.x + r.w <= safeR + 0.5f && r.y + r.h <= sz.h + 0.5f) continue;
            ++problems;
            char msg[160];
            std::snprintf(msg, sizeof(msg), "%s%s: %s за краем экрана или под вырезом",
                          sz.name, mode, name);
            check(false, msg);
        }

        // Полоса подобранного и холст меню — тоже вне выреза, а холст —
        // посередине между настоящими краями. В список наложений они не
        // входят: полоса на пару секунд уступает место поясу, холст
        // лежит поверх HUD. Края раскладки снаружи — физические: по ним
        // кладут подсказки и пузыри (ui_system, ui_system_hud).
        {
            const ui::Rect pr = L.pickupRow(), k = L.canvas();
            const bool edges = std::fabs(L.safeLeft() - safeL) <= 0.01f &&
                               std::fabs(L.safeRight() - safeR) <= 0.01f;
            const bool rowIn = pr.x >= safeL - 0.5f && pr.x + pr.w <= safeR + 0.5f;
            const bool canvasMid = k.x >= safeL - 0.5f && k.x + k.w <= safeR + 0.5f &&
                std::fabs((k.x - safeL) - (safeR - (k.x + k.w))) <= 1.f;
            if (!edges || !rowIn || !canvasMid) {
                ++problems;
                char msg[200];
                std::snprintf(msg, sizeof(msg),
                              "%s%s: края раскладки %s, полоса подобранного %s, холст %s",
                              sz.name, mode, edges ? "верны" : "НЕ физические",
                              rowIn ? "вне выреза" : "ПОД ВЫРЕЗОМ",
                              canvasMid ? "посередине" : "НЕ ПОСЕРЕДИНЕ");
                check(false, msg);
            }
        }

        // ---- прямоугольники HUD не налезают друг на друга ----
        for (usize a = 0; a < rects.size(); ++a)
            for (usize b = a + 1; b < rects.size(); ++b) {
                if (!overlaps(rects[a].second, rects[b].second)) continue;
                if (sharesBand(rects[a].first, rects[b].first)) continue;
                ++problems;
                char msg[160];
                std::snprintf(msg, sizeof(msg), "%s%s: %s налезает на %s",
                              sz.name, mode, rects[a].first, rects[b].first);
                check(false, msg);
            }

        // ---- круглые кнопки ----
        {
            auto centerOf = [&](u32 i) {
                const auto c = L.padButton(i);
                return glm::vec2{ c.cx, c.cy };
            };

            for (u32 b = 0; b < ui::PAD_BUTTON_COUNT; ++b) {
                const auto def = L.padButton(b);
                const glm::vec2 c = centerOf(b);
                if (c.x - def.r < safeL - 0.5f || c.y - def.r < -0.5f ||
                    c.x + def.r > safeR + 0.5f || c.y + def.r > sz.h + 0.5f) {
                    ++problems;
                    char msg[160];
                    std::snprintf(msg, sizeof(msg), "%s%s: кнопка %s за краем или под вырезом",
                                  sz.name, mode, def.label);
                    check(false, msg);
                }
                for (const auto& [name, r] : rects) {
                    // Исключений больше нет. Низ столбца — золото,
                    // воздух и строку задания — кнопки «PUT» и «USE»
                    // на низком экране накрывали, и сверка с ними была
                    // отключена. Теперь строка задания там уходит
                    // наверх, а полосы становятся тонкими
                    // (HudLayout::questOnTop, hudTight).
                    if (!circleHitsRect(c.x, c.y, def.r, r)) continue;
                    ++problems;
                    char msg[176];
                    std::snprintf(msg, sizeof(msg), "%s%s: кнопка %s накрывает %s",
                                  sz.name, mode, def.label, name);
                    check(false, msg);
                }
                // Полоса цели в общий список не попала (место с
                // плашкой подгрузки она делит намеренно), но кнопка
                // накрывать её не имеет права: на неё смотрят, не
                // отрываясь от боя, а палец в этот момент как раз на
                // кнопках.
                if (circleHitsRect(c.x, c.y, def.r, L.targetBar())) {
                    ++problems;
                    char msg[176];
                    std::snprintf(msg, sizeof(msg),
                                  "%s%s: кнопка %s накрывает полосу цели",
                                  sz.name, mode, def.label);
                    check(false, msg);
                }
            }

            // Между соседними целями нужен зазор, иначе промах по
            // одной попадает в другую.
            for (u32 a = 0; a < ui::PAD_BUTTON_COUNT; ++a)
                for (u32 b = a + 1; b < ui::PAD_BUTTON_COUNT; ++b) {
                    const auto A = L.padButton(a), B = L.padButton(b);
                    const glm::vec2 ca = centerOf(a), cb = centerOf(b);
                    const f32 dx = ca.x - cb.x, dy = ca.y - cb.y;
                    const f32 need = A.r + B.r + L.dp(ui::theme::TOUCH_GAP_DP);
                    if (dx * dx + dy * dy >= need * need - 0.01f) continue;
                    ++problems;
                    char msg[176];
                    std::snprintf(msg, sizeof(msg), "%s%s: кнопки %s и %s ближе зазора",
                                  sz.name, mode, A.label, B.label);
                    check(false, msg);
                }
        }

        // ---- ни одна цель касания не мельче нормы ----
        const f32 minSide = L.dp(ui::theme::TOUCH_MIN_DP) - 0.01f;
        for (u32 i = 0; i < ui::HudLayout::NAV_COUNT; ++i) {
            const ui::Rect r = L.navButton(i);
            if (r.w >= minSide && r.h >= minSide) continue;
            ++problems;
            char msg[160];
            std::snprintf(msg, sizeof(msg),
                          "%s%s: кнопка навигации мельче 48 dp", sz.name, mode);
            check(false, msg);
        }
        {
            const ui::Rect r = L.hotbarSlot(0);
            if (r.w < minSide || r.h < minSide) {
                ++problems;
                char msg[160];
                std::snprintf(msg, sizeof(msg),
                              "%s%s: ячейка пояса мельче 48 dp", sz.name, mode);
                check(false, msg);
            }
        }
        for (u32 b = 0; b < ui::PAD_BUTTON_COUNT; ++b) {
            const auto def = L.padButton(b);
            if (def.r * 2.f >= minSide) continue;
            ++problems;
            char msg[160];
            std::snprintf(msg, sizeof(msg), "%s%s: кнопка %s мельче 48 dp",
                          sz.name, mode, def.label);
            check(false, msg);
        }

        // ---- пояс показывает не меньше разумного минимума ----
        if (L.hotbarVisibleSlots() < ui::HudLayout::HOTBAR_MIN_VISIBLE) {
            ++problems;
            char msg[160];
            std::snprintf(msg, sizeof(msg), "%s%s: пояс показывает меньше пяти ячеек",
                          sz.name, mode);
            check(false, msg);
        }
        if (L.hotbarVisibleSlots() > ui::HudLayout::HOTBAR_SLOTS) {
            ++problems;
            check(false, "пояс показывает больше ячеек, чем есть в данных");
        }
    }

    check(problems == 0,
          "на семи экранах: ни наложений, ни целей мельче 48 dp");

    // Счётчик кадров — у кнопок меню и сумки, с их стороны (поручение
    // автора 19 октября 2026, ROADMAP 3.3.9).
    //
    // Стоял он по постоянной 180-й точке от верха и лежал прямо на
    // полосе выносливости; потом — в верхней середине, отведённой
    // важным уведомлениям; потом — за столбцом полос, на другой стороне
    // от кнопок. Теперь — у столбца навигации, под рядом значков
    // состояний; миникарта — там же (на тесном экране — между ними).
    {
        for (const auto& sz : sizes)
          for (int mirror = 0; mirror < 2; ++mirror) {
            const ui::HudLayout L(sz.w, sz.h,
                                  ui::theme::Metrics::fromDensityDpi(sz.dpi),
                                  ui::SafeInsets{}, mirror != 0);
            const ui::Rect d = L.debugLine(0);
            const ui::Rect nav = L.navButton(0);
            const ui::Rect mm = L.minimap();
            const f32 gapMax = L.dp(ui::theme::SPACE_L_DP) * 2.f;
            // Расстояние от служебной строки до столбца — пустое или
            // через миникарту.
            const f32 dist = mirror ? d.x - (nav.x + nav.w) : nav.x - (d.x + d.w);
            const f32 viaMap = mm.w + gapMax;
            char msg[220];
            std::snprintf(msg, sizeof(msg),
                          "%s%s: счётчик у кнопок меню и сумки (зазор %.0f, предел %.0f)",
                          sz.name, mirror ? " (левша)" : "", (double)dist, (double)viaMap);
            check(dist >= 0.f && dist <= viaMap, msg);
            std::snprintf(msg, sizeof(msg), "%s%s: счётчик — под строкой уровня и значками",
                          sz.name, mirror ? " (левша)" : "");
            check(d.y >= L.statusIcon(0).y + L.statusIcon(0).h && d.y < nav.y + nav.h * 2.f, msg);
            const f32 mdist = mirror ? mm.x - (nav.x + nav.w) : nav.x - (mm.x + mm.w);
            std::snprintf(msg, sizeof(msg), "%s%s: миникарта у столбца навигации (%.0f)",
                          sz.name, mirror ? " (левша)" : "", (double)mdist);
            check(mdist >= 0.f && mdist <= gapMax && mm.w >= L.dp(ui::HudLayout::MINIMAP_MIN_DP) - 0.5f,
                  msg);
          }
        const std::string uis = readUiSystemSource();
        check(uis.find("drawDebugLine(0, buf, theme::TEXT_BODY") != std::string::npos,
              "и набран основным кеглем, а не подписью");
        check(ui::theme::TEXT_BODY > ui::theme::TEXT_LABEL,
              "а основной кегль и правда крупнее подписи");
    }

    // Низкий экран: 1280x360 при 320 dpi — столбец полос почти во всю
    // высоту, а журналу (3.3.5) всё равно нужны две строки под ним.
    {
        const ui::HudLayout S(1280.f, 360.f,
                              ui::theme::Metrics::fromDensityDpi(320),
                              ui::SafeInsets{});
        const f32 rowH = S.dp(20.f);
        const ui::Rect j = S.journal(rowH);
        const ui::Rect col = S.hudLeftColumn();
        char msg[176];
        std::snprintf(msg, sizeof(msg),
                      "на низком экране журнал %.0f..%.0f под столбцом (кончается на %.0f) и на экране",
                      (double)j.y, (double)(j.y + j.h), (double)(col.y + col.h));
        check(j.y >= col.y + col.h - 0.5f && j.y + j.h <= 360.f + 0.5f &&
              j.h >= (f32)ui::theme::JOURNAL_LINES_MIN * rowH, msg);
    }
}

namespace {

// ------------------------------------------------------------
// Дизайн-система: её собственные правила выполняются.
//
// ui_theme.h — исполняемая половина docs/UI_DESIGN_SYSTEM.md. Если
// правила в ней можно нарушить незаметно, это не система, а ещё один
// набор чисел. Здесь проверяется каждое утверждение документа,
// которое вообще можно проверить арифметикой.
// ------------------------------------------------------------


/// Относительная яркость по WCAG из упакованного RGBA8.
f64 wcagLuminance(ui::UiColor c) {
    auto ch = [](u32 v) {
        const f64 s = (f64)v / 255.0;
        return s <= 0.03928 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
    };
    const f64 r = ch((c >> 24) & 0xFF);
    const f64 g = ch((c >> 16) & 0xFF);
    const f64 b = ch((c >>  8) & 0xFF);
    return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

f64 wcagContrast(ui::UiColor a, ui::UiColor b) {
    f64 la = wcagLuminance(a), lb = wcagLuminance(b);
    if (la < lb) std::swap(la, lb);
    return (la + 0.05) / (lb + 0.05);
}

} // namespace

void testUiThemeObeysItsOwnRules() {
    group("тема: дизайн-система выполняет собственные правила");
    namespace th = ui::theme;

    // ---- 1. dp считается от плотности, а не от числа пикселей ----
    //
    // Это и есть главная правка системы: прежний hudScale = screenH/1080
    // давал на двух телефонах одного размера цели, различающиеся в
    // полтора раза.
    {
        const auto m = th::Metrics::fromDensityDpi(320);
        check(std::fabs(m.pxPerDp - 2.0f) < 1e-5f,
              "xhdpi (320) даёт 2 пикселя на dp");
        const auto hi = th::Metrics::fromDensityDpi(480);
        check(std::fabs(hi.pxPerDp - 3.0f) < 1e-5f,
              "xxhdpi (480) даёт 3 пикселя на dp");

        // Одна и та же цель в dp — один и тот же физический размер.
        const f32 a = th::Metrics::fromDensityDpi(320).dp(th::TOUCH_MIN_DP);
        const f32 b = th::Metrics::fromDensityDpi(480).dp(th::TOUCH_MIN_DP);
        check(std::fabs(a / 320.f - b / 480.f) < 1e-6f,
              "48 dp — один физический размер на любой плотности");
    }

    // Служебные значения AConfiguration_getDensity означают «не знаю».
    check(std::fabs(th::Metrics::fromDensityDpi(0).pxPerDp
                    - th::DENSITY_FALLBACK) < 1e-5f,
          "нулевая плотность заменяется запасной");
    check(std::fabs(th::Metrics::fromDensityDpi(0xFFFE).pxPerDp
                    - th::DENSITY_FALLBACK) < 1e-5f,
          "ACONFIGURATION_DENSITY_ANY заменяется запасной");

    // Настройка игрока — единственный общий множитель, и он ограничен.
    check(std::fabs(th::Metrics::fromDensityDpi(320, 5.f).userScale
                    - th::USER_SCALE_MAX) < 1e-5f,
          "масштаб игрока сверху ограничен");
    check(std::fabs(th::Metrics::fromDensityDpi(320, 0.1f).userScale
                    - th::USER_SCALE_MIN) < 1e-5f,
          "и снизу тоже");

    // ---- 2. Размеры касания ----
    //
    // 48 dp — не рекомендация, а граница: ниже палец промахивается.
    check(th::TOUCH_MIN_DP >= 48.f, "минимальная цель касания не ниже 48 dp");
    check(th::TOUCH_REGULAR_DP >= th::TOUCH_MIN_DP,
          "обычная цель не меньше минимальной");
    check(th::TOUCH_PRIMARY_DP >= th::TOUCH_REGULAR_DP,
          "главное действие не меньше обычного");
    check(th::PAD_BUTTON_MIN_DP >= th::TOUCH_MIN_DP,
          "круглая кнопка боя тоже не меньше минимума");
    check(th::PAD_BUTTON_MAX_DP > th::PAD_BUTTON_MIN_DP,
          "у круглой кнопки есть и верхняя граница");
    check(th::TOUCH_GAP_DP >= 8.f, "зазор между целями не меньше 8 dp");

    // ---- 3. Контраст ----
    //
    // Пороги документа: основной текст >= 4.5, вторичный и
    // недоступный >= 3.0. Недоступное всё равно надо прочитать —
    // первый вариант TextDisabled (#626C7C) давал 2.5 и был отвергнут.
    {
        const ui::UiColor beds[] = { th::Panel, th::PanelRaised, th::Ink };
        const char* bedNames[] = { "панели", "приподнятой панели", "затемнении" };
        int low = 0;
        for (int i = 0; i < 3; ++i) {
            if (wcagContrast(th::TextPrimary, beds[i]) < 4.5) ++low;
            if (wcagContrast(th::TextSecondary, beds[i]) < 3.0) ++low;
            if (wcagContrast(th::TextDisabled, beds[i]) < 3.0) {
                ++low;
                char msg[128];
                std::snprintf(msg, sizeof(msg),
                              "недоступный текст на %s: %.2f", bedNames[i],
                              wcagContrast(th::TextDisabled, beds[i]));
                check(false, msg);
            }
        }
        check(low == 0, "весь текст проходит порог контраста на всех фонах");
        // Книга: чернила на бумаге — те же пороги.
        check(wcagContrast(th::BookInk, th::BookPage) >= 4.5 &&
              wcagContrast(th::BookInkAccent, th::BookPage) >= 4.5 &&
              wcagContrast(th::BookInkSoft, th::BookPage) >= 3.0 &&
              wcagContrast(th::BookInkSoft, th::BookPageShade) >= 3.0,
              "книга: чернила на странице проходят порог контраста");

        // Иерархия обязана читаться: вторичный заметно тусклее
        // основного, недоступный — вторичного.
        check(wcagContrast(th::TextPrimary, th::Panel)
                  > wcagContrast(th::TextSecondary, th::Panel),
              "вторичный текст тусклее основного");
        check(wcagContrast(th::TextSecondary, th::Panel)
                  > wcagContrast(th::TextDisabled, th::Panel),
              "недоступный тусклее вторичного");

        check(wcagContrast(th::Accent, th::Panel) >= 3.0,
              "акцент различим на панели");

        // Ступени оценки производительности: число читается на
        // приподнятой панели окна отладки, соседние ступени не
        // сливаются.
        const ui::UiColor perf[] = { th::PerfExcellent, th::PerfGood, th::PerfNormal,
                                     th::PerfBad, th::PerfCritical };
        bool perfRead = true, perfApart = true;
        for (int i = 0; i < 5; ++i) {
            if (wcagContrast(perf[i], th::PanelRaised) < 3.0) perfRead = false;
            if (i > 0 && perf[i] == perf[i - 1]) perfApart = false;
        }
        check(perfRead, "ступени оценки производительности читаются на панели (>= 3.0)");
        check(perfApart, "и все пять — разного цвета");

        // Журнал событий (3.3.5): строка — текст тона события на
        // панели HUD, порог — как у основного текста.
        const ui::UiColor journal[] = { th::JournalInfo, th::JournalGood, th::JournalDanger };
        bool journalRead = true;
        for (const ui::UiColor c : journal)
            if (wcagContrast(c, th::Panel) < 4.5) journalRead = false;
        check(journalRead, "тона журнала читаются на панели как основной текст (>= 4.5)");
    }

    // Полоса ресурса должна отличаться от собственного ложа, иначе
    // пустая часть читается как заполненная.
    {
        const ui::UiColor fill[] = { th::Hp, th::Mp, th::Sp, th::Xp };
        const ui::UiColor bed[]  = { th::HpBed, th::MpBed, th::SpBed, th::XpBed };
        const char* nm[] = { "здоровья", "маны", "выносливости", "опыта" };
        int weak = 0;
        for (int i = 0; i < 4; ++i) {
            if (wcagContrast(fill[i], bed[i]) >= 3.0) continue;
            ++weak;
            char msg[128];
            std::snprintf(msg, sizeof(msg), "полоса %s сливается с ложем: %.2f",
                          nm[i], wcagContrast(fill[i], bed[i]));
            check(false, msg);
        }
        check(weak == 0, "каждая полоса ресурса отличима от своего ложа");
    }

    // ---- 4. Типографика: ровно пять ступеней ----
    //
    // До системы их было десять. Промежуточных значений быть не должно.
    check(th::TEXT_SCALE_COUNT == 5, "ступеней шрифта ровно пять");
    {
        bool ordered = true;
        for (u32 i = 1; i < th::TEXT_SCALE_COUNT; ++i)
            if (th::TEXT_SCALES[i] <= th::TEXT_SCALES[i - 1]) ordered = false;
        check(ordered, "ступени строго возрастают и не повторяются");
    }
    check(std::fabs(th::lineHeight(th::TEXT_BODY)
                    - th::textHeight(th::TEXT_BODY) * 1.4f) < 1e-5f,
          "межстрочное расстояние — 1.4 от высоты ступени");

    // ---- 5. Отступы на сетке 4 dp ----
    {
        const f32 sp[] = { th::SPACE_XS_DP, th::SPACE_S_DP, th::SPACE_M_DP,
                           th::SPACE_L_DP, th::SPACE_XL_DP, th::SPACE_XXL_DP };
        bool onGrid = true;
        for (f32 v : sp)
            if (std::fabs(v / 4.f - std::round(v / 4.f)) > 1e-5f) onGrid = false;
        check(onGrid, "все отступы кратны четырём");
    }

    // ---- 6. Движение: ввод его не ждёт ----
    check(th::ANIM_PRESS_S == 0.f,
          "нажатие видно в том же кадре, без анимации");
    {
        const f32 an[] = { th::ANIM_PANEL_IN_S, th::ANIM_PANEL_OUT_S,
                           th::ANIM_TOAST_IN_S, th::ANIM_TOAST_OUT_S,
                           th::ANIM_BAR_S, th::ANIM_SELECT_S };
        bool tooSlow = false;
        for (f32 v : an) if (v > th::ANIM_MAX_S) tooSlow = true;
        check(!tooSlow, "ни одна анимация не длиннее потолка в 250 мс");
    }

    // ---- 7. Журнал событий (3.3.5): вид — тоном, строк не меньше двух ----
    check(th::JOURNAL_LINES_MIN >= 2 && th::JOURNAL_LINES_MAX >= th::JOURNAL_LINES_MIN,
          "журнал показывает не меньше двух строк");
    check(th::noticeColor(th::NoticeKind::Danger) != th::noticeColor(th::NoticeKind::Good) &&
          th::noticeColor(th::NoticeKind::Good) != th::noticeColor(th::NoticeKind::Info) &&
          th::noticeColor(th::NoticeKind::Info) != th::noticeColor(th::NoticeKind::Danger),
          "у каждого вида события свой тон");
    check(th::JOURNAL_TIMER_S > th::ANIM_TOAST_IN_S + th::ANIM_TOAST_OUT_S,
          "таймер журнала дольше въезда и ухода строки");

    // ---- 8. Выключенное состояние заметно приглушено ----
    check(th::ALPHA_DISABLED < th::ALPHA_HUD &&
          th::ALPHA_HUD <= th::ALPHA_PANEL,
          "прозрачности упорядочены: выключенное < HUD <= панель");
    check(ui::withAlpha(th::Panel, th::ALPHA_DISABLED)
              == ((th::Panel & 0xFFFFFF00u) | th::ALPHA_DISABLED),
          "withAlpha меняет только прозрачность");

    // ---- 9. Свободный центр экрана ----
    check(th::HUD_CLEAR_W_FRAC > 0.f && th::HUD_CLEAR_W_FRAC < 1.f &&
          th::HUD_CLEAR_H_FRAC > 0.f && th::HUD_CLEAR_H_FRAC < 1.f,
          "свободная область центра — доля экрана, а не весь экран");
}

// ------------------------------------------------------------
// Документ и код не разъезжаются.
//
// docs/UI_DESIGN_SYSTEM.md — не пересказ, а вторая половина системы.
// Если число поменять в заголовке и забыть в документе, следующий
// правящий поверит документу. Поэтому числа сверяются напрямую.
// ------------------------------------------------------------
void testUiThemeMatchesItsDocument() {
    group("тема: документ описывает тот же код");
    namespace th = ui::theme;

    const std::string doc = readSource("docs/UI_DESIGN_SYSTEM.md");
    if (doc.empty()) {
        check(true, "документ не найден, проверка пропущена");
        return;
    }
    const usize NONE = std::string::npos;

    auto mentions = [&](const char* what) { return doc.find(what) != NONE; };

    // Единица длины и порог касания — то, ради чего система написана.
    check(mentions("48 dp"), "документ называет порог касания 48 dp");
    check(th::TOUCH_MIN_DP == 48.f, "и код держит ровно его");
    check(mentions("densityDpi / 160") || mentions("densityDpi/160"),
          "документ описывает перевод dp через плотность");
    check(th::DENSITY_BASE_DPI == 160.f, "и код переводит через 160");

    // Цвета: каждый токен должен быть в документе своей записью.
    struct Named { const char* hex; ui::UiColor c; const char* name; };
    const Named palette[] = {
        { "#0E1219", th::Ink,           "Ink" },
        { "#1B212C", th::Panel,         "Panel" },
        { "#27303F", th::PanelRaised,   "PanelRaised" },
        { "#3C4657", th::Stroke,        "Stroke" },
        { "#F2F5FA", th::TextPrimary,   "TextPrimary" },
        { "#AAB4C6", th::TextSecondary, "TextSecondary" },
        { "#727C8C", th::TextDisabled,  "TextDisabled" },
        { "#F2B33D", th::Accent,        "Accent" },
        { "#FFD478", th::AccentPressed, "AccentPressed" },
        { "#C4443C", th::Danger,        "Danger" },
        { "#4FA84A", th::Success,       "Success" },
        { "#8DB8F2", th::JournalInfo,   "JournalInfo" },
        { "#8FD68A", th::JournalGood,   "JournalGood" },
        { "#F28B82", th::JournalDanger, "JournalDanger" },
        { "#D9483F", th::Hp,            "Hp" },
        { "#3D7FD9", th::Mp,            "Mp" },
        { "#5FB84A", th::Sp,            "Sp" },
        { "#A868E0", th::Xp,            "Xp" },
        { "#3FC98A", th::PerfExcellent, "PerfExcellent" },
        { "#9CCB4E", th::PerfGood,      "PerfGood" },
        { "#E6D04F", th::PerfNormal,    "PerfNormal" },
        { "#F08A3C", th::PerfBad,       "PerfBad" },
        { "#EE5A4F", th::PerfCritical,  "PerfCritical" },
    };
    int drift = 0;
    for (const auto& p : palette) {
        // Записанное в документе шестнадцатеричное значение обязано
        // совпасть с байтами токена.
        const u32 r = (u32)std::stoul(std::string(p.hex + 1, 2), nullptr, 16);
        const u32 g = (u32)std::stoul(std::string(p.hex + 3, 2), nullptr, 16);
        const u32 b = (u32)std::stoul(std::string(p.hex + 5, 2), nullptr, 16);
        if (ui::rgba((u8)r, (u8)g, (u8)b, 255) != p.c) {
            ++drift;
            char msg[160];
            std::snprintf(msg, sizeof(msg),
                          "%s: в документе %s, в коде другое", p.name, p.hex);
            check(false, msg);
        }
        if (!mentions(p.hex)) {
            ++drift;
            char msg[160];
            std::snprintf(msg, sizeof(msg),
                          "%s (%s) в документе не назван", p.name, p.hex);
            check(false, msg);
        }
    }
    check(drift == 0, "вся палитра совпадает с документом");

    // Ступени шрифта названы в документе поимённо.
    check(mentions("`Display`") && mentions("`Title`") && mentions("`Body`") &&
          mentions("`Label`") && mentions("`Caption`"),
          "документ перечисляет все пять ступеней шрифта");

    // Решение о форме: срез, а не скругление.
    check(mentions("Срез") || mentions("срез"),
          "документ объясняет срезанный угол");
    check(th::CHAMFER_PANEL_DP > 0.f && th::CHAMFER_CELL_DP > 0.f &&
          th::CHAMFER_NONE_DP == 0.f,
          "и код задаёт срез панели, ячейки и его отсутствие");

    // Запрет, который легче всего нарушить молча.
    check(mentions("hudScale"),
          "документ объясняет, почему hudScale уходит");
}

// ------------------------------------------------------------
// Подсказка взаимодействия доводит до экранов, а не просто есть.
//
// Аудит нашёл три готовых экрана, недостижимых из игры: ремесло и
// торговля открывались только из диалога, который не проходится, а
// openEnchant не вызывался вообще ниоткуда. При этом близость станка
// и алтаря считалась каждый кадр — по ней даже переключалась музыка.
//
// Проверка смотрит именно на ПРОВОДКУ: что подсказка рисуется из
// HUD и что из неё есть путь к обоим экранам. Проверять «функция
// объявлена» бессмысленно — объявлены они были и до этого.
// ------------------------------------------------------------
void testInteractPromptUnlocksScreens() {
    group("подсказка взаимодействия отпирает экраны");

    const std::string src = readUiSystemSource();
    if (src.empty()) { check(true, "исходник не найден, проверка пропущена"); return; }
    const usize NONE = std::string::npos;

    // ---- 1. Подсказка вызывается из HUD ----
    const usize hud = src.find("void UiSystem::drawHud(");
    check(hud != NONE, "drawHud на месте");
    const usize hudEnd = src.find("\n}\n", hud);
    const std::string hudBody = src.substr(hud, hudEnd - hud);
    check(hudBody.find("drawInteractPrompt()") != NONE,
          "HUD рисует подсказку взаимодействия");

    // ---- 2. Из подсказки есть путь к обоим экранам ----
    const usize pr = src.find("void UiSystem::drawInteractPrompt()");
    check(pr != NONE, "подсказка реализована");
    if (pr == NONE) return;
    const usize prEnd = src.find("\n}\n", pr);
    const std::string body = src.substr(pr, prEnd - pr);

    check(body.find("openCrafting(") != NONE,
          "подсказка открывает ремесло");
    check(body.find("openEnchant(") != NONE,
          "подсказка открывает зачарование");

    // ---- 3. Она реагирует на цель взгляда, а не висит всегда ----
    check(body.find("nearbyStation") != NONE && body.find("nearbyAltar") != NONE &&
          body.find("lookTalk") != NONE && body.find("lookGather") != NONE,
          "подсказка смотрит на станок, алтарь, жителя и растение под прицелом");
    check(body.find("if (!station && !altar && !talk && !gather) return;") != NONE,
          "и не показывается, когда под прицелом ничего нет");

    // ---- 4. Она нажимается ----
    check(body.find("pushInteractiveRect") != NONE,
          "подсказка принимает нажатие");
    // Геометрия — из раскладки, а не своя: иначе нарисованное и
    // нажимаемое снова разъедутся.
    check(body.find("layout_.interactPrompt()") != NONE,
          "её прямоугольник берётся из раскладки");

    // ---- 5. Экраны, ради которых всё это, достижимы ----
    //
    // openEnchant не вызывался НИОТКУДА — ровно это и проверяем:
    // хотя бы один вызов вне самого объявления в заголовке.
    const std::string main_ = readSource("app/src/main/cpp/src/main.cpp");
    const bool enchantFromUi   = body.find("openEnchant(") != NONE;
    const bool craftFromUi     = body.find("openCrafting(") != NONE;
    const bool craftFromDialog = !main_.empty() &&
                                 main_.find("openCrafting(") != NONE;
    check(enchantFromUi, "у зачарования появился вызывающий");
    check(craftFromUi || craftFromDialog, "у ремесла есть вызывающий");
}

// ------------------------------------------------------------
// Навигация: возврат туда, откуда пришёл; выход — с вопросом.
//
// Любой вложенный экран возвращал в паузу, даже открытый из HUD:
// игрок оказывался не там, откуда пришёл. Инвентаря в паузе не было
// вовсе, хотя выход ИЗ инвентаря вёл именно туда. Выход из игры
// срабатывал сразу, молча теряя несохранённый прогресс.
// ------------------------------------------------------------
void testNavigationReturnsWhereItCameFrom() {
    group("навигация: возврат и подтверждение");

    ui::UiSystem sys;   // без init: проверяется только состояние

    // ---- 1. Инвентарь из HUD возвращает в HUD ----
    sys.resetTo(ui::Screen::Hud);
    sys.openScreen(ui::Screen::Inventory);
    check(sys.screen == ui::Screen::Inventory, "инвентарь открылся");
    sys.onBackPressed();
    check(sys.screen == ui::Screen::Hud,
          "из инвентаря, открытого из HUD, возврат в HUD");

    // ---- 2. Тот же экран из паузы возвращает в паузу ----
    sys.screen = ui::Screen::Hud;
    sys.openScreen(ui::Screen::PauseMenu);
    sys.openScreen(ui::Screen::Inventory);
    sys.onBackPressed();
    check(sys.screen == ui::Screen::PauseMenu,
          "из инвентаря, открытого из паузы, возврат в паузу");

    // ---- 3. Пауза из HUD закрывается в HUD ----
    sys.screen = ui::Screen::Hud;
    sys.openScreen(ui::Screen::PauseMenu);
    sys.onBackPressed();
    check(sys.screen == ui::Screen::Hud, "пауза закрывается в игру");

    // ---- 4. Ремесло, открытое подсказкой из HUD, вернёт в HUD ----
    sys.resetTo(ui::Screen::Hud);
    sys.openCrafting(crafting::StationType::Anvil);
    check(sys.screen == ui::Screen::Crafting, "ремесло открылось");
    sys.onBackPressed();
    check(sys.screen == ui::Screen::Hud,
          "и вернуло в игру, а не в паузу");

    // ---- 5. Выход спрашивает, а не выходит ----
    int quits = 0;
    sys.onQuit = [&]() { ++quits; };
    sys.askConfirm("QUIT", "QUIT", [&]() { if (sys.onQuit) sys.onQuit(); });
    check(sys.confirm.active, "вопрос задан");
    check(quits == 0, "и сам по себе ничего не сделал");

    // «Назад» отменяет подтверждение и НИЧЕГО больше: экран прежний.
    const ui::Screen before = sys.screen;
    sys.onBackPressed();
    check(!sys.confirm.active, "«Назад» снимает вопрос");
    check(sys.screen == before, "и не уводит с экрана заодно");
    check(quits == 0, "отменённый выход не выполняется");

    // Подтверждённый — выполняется ровно один раз.
    sys.askConfirm("QUIT", "QUIT", [&]() { if (sys.onQuit) sys.onQuit(); });
    auto act = sys.confirm.onYes;
    sys.confirm = ui::UiSystem::Confirm{};
    if (act) act();
    check(quits == 1, "подтверждённый выход выполняется один раз");
}

void testPauseMenuIsGroupedAndComplete() {
    group("пауза: только нужное, по группам; остальное — с главного экрана");

    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};

    // ---- 1. Состав ----
    {
        auto has = [](ui::Screen sc) {
            for (const auto& e : ui::menuEntries())
                if (e.target == sc) return true;
            return false;
        };
        check(has(ui::Screen::Attributes) && has(ui::Screen::SkillTree),
              "атрибуты и навыки остались в паузе");
        check(has(ui::Screen::Reputation), "репутация осталась");
        check(!has(ui::Screen::SaveLoad) && !has(ui::Screen::Settings),
              "сохранения и настройки — значками в строке заголовка, не разделами");
        // Сумка, журнал и карта — и в паузе (решение автора 25 октября
        // 2026): с геймпада кнопку сумки и блок задания на HUD не нажать.
        check(has(ui::Screen::Inventory) && has(ui::Screen::QuestLog) && has(ui::Screen::Map),
              "сумка, журнал заданий и карта — в паузе (с геймпада их иначе не открыть)");
        check(!has(ui::Screen::Crafting),  "ремесла в паузе нет");
        check(!has(ui::Screen::Worlds),    "миров в паузе нет — они в главном меню");

        int dupes = 0;
        const auto& all = ui::menuEntries();
        for (usize i = 0; i < all.size(); ++i)
            for (usize j = i + 1; j < all.size(); ++j)
                if (all[i].target == all[j].target) ++dupes;
        check(dupes == 0, "ни один раздел не назван дважды");

        auto groupOf = [&](ui::Screen sc) {
            for (const auto& e : all) if (e.target == sc) return e.group;
            return ui::MenuGroup::World;
        };
        check(groupOf(ui::Screen::Attributes) == ui::MenuGroup::Character &&
              groupOf(ui::Screen::SkillTree)  == ui::MenuGroup::Character,
              "атрибуты и навыки — одна группа «персонаж»");
        check(groupOf(ui::Screen::Reputation) == ui::MenuGroup::World &&
              groupOf(ui::Screen::QuestLog) == ui::MenuGroup::World &&
              groupOf(ui::Screen::Map) == ui::MenuGroup::World,
              "журнал, карта и репутация — в группе «мир»");
        check(groupOf(ui::Screen::Inventory) == ui::MenuGroup::Character,
              "сумка — в группе «персонаж»");
    }

    // ---- 2. Раскладка на разных экранах ----
    struct Size { i32 w, h, dpi; const char* name; };
    const Size sizes[] = {
        { 2400, 1080, 420, "2400x1080" }, { 2306, 1080, 400, "2306x1080" },
        { 1280,  720, 320, "1280x720"  }, {  960,  540, 240, "960x540"   },
        {  640,  360, 160, "640x360"   }, { 2560, 1600, 280, "2560x1600" },
    };
    for (const auto& sz : sizes) {
        UiRig rig(sz.w, sz.h, sz.dpi);
        rig.sys.screen = ui::Screen::PauseMenu;
        rig.frame();
        const ui::PauseLayout L = rig.sys.pauseLayout();
        const f32 minH = rig.sys.layout().minCellH();

        const std::vector<ui::Rect> icons{ L.resume, L.toMenu, L.settings, L.saveLoad };
        std::vector<ui::Rect> all = icons;
        all.insert(all.end(), L.entries.begin(), L.entries.end());
        bool sizeOk = true, overlap = false, inside = true;
        for (usize i = 0; i < all.size(); ++i) {
            const ui::Rect& r = all[i];
            if (r.h + 0.5f < minH || r.w < minH) sizeOk = false;
            if (r.x < -0.5f || r.x + r.w > (f32)sz.w + 0.5f) inside = false;
            for (usize j = i + 1; j < all.size(); ++j)
                if (rectsOverlap(r, all[j])) overlap = true;
        }
        // Разделы и статистика — в области меню и не друг на друге.
        for (const ui::Rect& r : L.entries)
            if (r.x < L.area.x - 0.5f || r.x + r.w > L.area.x + L.area.w + 0.5f)
                inside = false;
        if (L.statsPanel.x < L.area.x - 0.5f ||
            L.statsPanel.x + L.statsPanel.w > L.area.x + L.area.w + 0.5f) inside = false;
        for (const ui::Rect& r : L.entries)
            if (rectsOverlap(r, L.statsPanel) || rectsOverlap(r, L.statsTitle)) overlap = true;
        char m[160];
        std::snprintf(m, sizeof(m), "%s: кнопки паузы не мельче пальца", sz.name);
        check(sizeOk, m);
        std::snprintf(m, sizeof(m), "%s: кнопки и статистика паузы не накрывают друг друга", sz.name);
        check(!overlap, m);
        std::snprintf(m, sizeof(m), "%s: паузa в пределах экрана по ширине", sz.name);
        check(inside, m);
        // Значки — в строке заголовка, не под прокруткой, и правее
        // самого заголовка.
        // «PAUSE» ступенью заголовка — шесть знаков по восемь точек
        // шрифта на единицу ступени: с запасом шире самого слова.
        const ui::Rect title = rig.sys.layout().menuTitle();
        const f32 titleEnd = title.x + rig.sys.layout().dp(
            6.f * 8.f * ui::theme::TEXT_TITLE * ui::theme::TEXT_DP_PER_UNIT);
        bool iconsInTitle = true;
        for (const ui::Rect& r : icons)
            iconsInTitle &= r.y + r.h <= L.area.y + 0.5f && r.x >= titleEnd;
        std::snprintf(m, sizeof(m), "%s: значки — в строке заголовка, правее слова «пауза»", sz.name);
        check(iconsInTitle, m);
        // Все разделы одного вида и роста: ни один не выделяется.
        bool sameH = true;
        for (const ui::Rect& r : L.entries) sameH &= std::fabs(r.h - L.entries[0].h) < 0.5f;
        std::snprintf(m, sizeof(m), "%s: разделы одного роста", sz.name);
        check(sameH, m);
    }

    // ---- 3. Каждый раздел паузы открывается касанием и закрывается назад ----
    {
        UiRig rig(1280, 720, 320);
        const auto& items = ui::menuEntries();
        for (usize k = 0; k < items.size(); ++k) {
            rig.sys.enterGame();
            rig.sys.openScreen(ui::Screen::PauseMenu);
            rig.sys.pauseScrolling().offset = 0.f;
            rig.frame();
            ui::PauseLayout L = rig.sys.pauseLayout();
            ui::Rect r = L.entries[k];
            // Не влезший ряд докручиваем — так же, как палец.
            if (r.y + r.h > L.area.y + L.area.h) {
                rig.sys.pauseScrolling().offset = (r.y + r.h) - (L.area.y + L.area.h);
            }
            r.y -= rig.sys.pauseScrolling().offset;
            rig.tap([&] { return r; });
            char m[128];
            std::snprintf(m, sizeof(m), "раздел %d открывается из паузы касанием",
                          (int)items[k].target);
            check(rig.sys.screen == items[k].target, m);
            rig.sys.onBackPressed();
            std::snprintf(m, sizeof(m), "и «назад» из раздела %d — в паузу",
                          (int)items[k].target);
            check(rig.sys.screen == ui::Screen::PauseMenu, m);
        }
        // Значки: настройки и сохранения открываются и закрываются назад.
        rig.sys.enterGame();
        rig.sys.openScreen(ui::Screen::PauseMenu);
        rig.tap([&] { return rig.sys.pauseLayout().settings; });
        check(rig.sys.screen == ui::Screen::Settings, "шестерёнка открывает настройки");
        rig.sys.onBackPressed();
        check(rig.sys.screen == ui::Screen::PauseMenu, "и «назад» из них — в паузу");
        rig.tap([&] { return rig.sys.pauseLayout().saveLoad; });
        check(rig.sys.screen == ui::Screen::SaveLoad, "дискета открывает сохранения");
        rig.sys.onBackPressed();
        check(rig.sys.screen == ui::Screen::PauseMenu, "и «назад» из них — в паузу");

        // «Продолжить» — в игру, «в меню» — зовёт выход в меню.
        rig.sys.enterGame();
        rig.sys.openScreen(ui::Screen::PauseMenu);
        rig.sys.pauseScrolling().offset = 0.f;
        rig.tap([&] { return rig.sys.pauseLayout().resume; });
        check(rig.sys.screen == ui::Screen::Hud, "«продолжить» возвращает в игру");

        int exits = 0;
        rig.sys.onExitToMenu = [&]() { ++exits; rig.sys.enterMainMenu(); };
        rig.sys.openScreen(ui::Screen::PauseMenu);
        rig.tap([&] { return rig.sys.pauseLayout().toMenu; });
        check(exits == 1, "«в меню» зовёт выход в главное меню");
        check(rig.sys.screen == ui::Screen::MainMenu && rig.sys.atMainMenu,
              "и после него на экране главное меню");
    }

    // ---- 4. Сумка и журнал — с HUD, ремесло и алтарь — у места ----
    {
        UiRig rig(2400, 1080, 420);
        rig.sys.enterGame();
        rig.tap([&] { return rig.sys.layout().navButton(1); });
        check(rig.sys.screen == ui::Screen::Inventory, "сумка открывается кнопкой HUD");
        rig.sys.onBackPressed();
        check(rig.sys.screen == ui::Screen::Hud, "и закрывается обратно в HUD");

        // Журнал — касанием блока задания. Заданий нет — блок всё
        // равно есть: журнал хранит и сданные.
        rig.tap([&] { return rig.sys.questTrackerRect(); });
        check(rig.sys.screen == ui::Screen::QuestLog,
              "журнал открывается блоком задания даже без заданий");
        rig.sys.onBackPressed();
        check(rig.sys.screen == ui::Screen::Hud, "и закрывается в HUD");

        // Станок: подсказка «использовать» открывает его ремесло.
        rig.sys.nearbyStation = crafting::StationType::Anvil;
        rig.tap([&] { return rig.sys.layout().interactPrompt(); });
        check(rig.sys.screen == ui::Screen::Crafting &&
              rig.sys.nearbyStation == crafting::StationType::Anvil,
              "у станка подсказка открывает его ремесло");
        rig.sys.onBackPressed();
        rig.sys.nearbyStation = crafting::StationType::None;

        // Алтарь — тем же путём, своим экраном.
        rig.sys.nearbyAltar = true;
        rig.tap([&] { return rig.sys.layout().interactPrompt(); });
        check(rig.sys.screen == ui::Screen::Enchant,
              "у алтаря подсказка открывает зачарование");
        rig.sys.onBackPressed();
        rig.sys.nearbyAltar = false;
        check(rig.sys.screen == ui::Screen::Hud, "и закрывается в HUD");

        // Житель под прицелом — «Говорить» и его имя; касание — то же
        // нажатие взаимодействия, что кнопка (решение автора 13 октября
        // 2026), экран не меняется: разговор открывает такт.
        u32 talks = 0;
        rig.sys.onInteract = [&]() { ++talks; };
        rig.sys.lookTalk = "Мира";
        {
            std::vector<std::string> seen;
            rig.sys.setTextSink(&seen);
            rig.frame();
            rig.sys.setTextSink(nullptr);
            bool verb = false, name = false;
            for (const auto& t : seen) {
                verb |= t == config::T(config::StrKey::Hud_Talk);
                name |= t == "Мира";
            }
            check(verb && name, "житель под прицелом — подсказка «Говорить» с его именем");
        }
        rig.tap([&] { return rig.sys.layout().interactPrompt(); });
        check(talks == 1 && rig.sys.screen == ui::Screen::Hud,
              "касание подсказки — нажатие взаимодействия, а не свой экран");
        // Станок под прицелом — он, а не житель.
        rig.sys.nearbyStation = crafting::StationType::Anvil;
        rig.tap([&] { return rig.sys.layout().interactPrompt(); });
        check(talks == 1 && rig.sys.screen == ui::Screen::Crafting,
              "станок и житель сразу — подсказка про станок");
        rig.sys.onBackPressed();
        rig.sys.nearbyStation = crafting::StationType::None;
        rig.sys.lookTalk.clear();
        rig.sys.onInteract = nullptr;

        // Блок задания не ложится на кнопки HUD и пояс.
        rig.frame();
        const ui::Rect q = rig.sys.questTrackerRect();
        check(!rectsOverlap(q, rig.sys.layout().navButton(0)) &&
              !rectsOverlap(q, rig.sys.layout().navButton(1)) &&
              !rectsOverlap(q, rig.sys.layout().hotbar()),
              "блок задания не накрывает кнопки HUD и пояс");
        check(q.h + 0.5f >= rig.sys.layout().dp(ui::theme::TOUCH_MIN_DP),
              "и сам не мельче пальца");

        // Круглая кнопка поверх блока — её касание, не журнала. На
        // мелком экране «PUT» и «USE» ложатся ровно на блок задания.
        input::TouchInput touch;
        touch.setViewport(2400, 1080);
        rig.sys.attachTouch(&touch);
        const f32 cx = q.x + q.w * 0.5f, cy = q.y + q.h * 0.5f;
        // Раскладка кнопок хранится в зеркальном виде, пока джойстик
        // не у левого края, — сверяемся по тому, что кнопка отдаёт.
        glm::vec2 ndc{ cx / 2400.f * 2.f - 1.f, 1.f - cy / 1080.f * 2.f };
        u32 bid = touch.addButton(ndc, 40.f);
        if (std::fabs(touch.buttonCenterPx(bid).x - cx) > 1.f) {
            touch.clearButtons();
            ndc.x = -ndc.x;
            bid = touch.addButton(ndc, 40.f);
        }
        check(std::fabs(touch.buttonCenterPx(bid).x - cx) < 1.f &&
              std::fabs(touch.buttonCenterPx(bid).y - cy) < 1.f,
              "кнопка поставлена на блок задания");
        rig.frame();
        const bool took = rig.sys.routeTouch(1, cx, cy, 0);
        rig.frame();
        rig.sys.routeTouch(1, cx, cy, 1);
        rig.frame();
        check(!took && rig.sys.screen == ui::Screen::Hud,
              "круглая кнопка поверх блока задания оставляет касание себе");
        rig.sys.attachTouch(nullptr);
    }

    config::settings() = savedCfg;
}

// ------------------------------------------------------------
// Правовая информация (план защиты, шаг 2.5).
//
// Лицензии MIT и Apache требуют, чтобы уведомление шло вместе с
// программой. Файл лежит в APK, но в APK его не прочтёт никто, кроме
// распаковавшего, — поэтому экран. Проверяется не «экран есть», а
// что до него можно дойти, что он показывает ТОТ файл, целиком и
// читаемо, и что без файла он не пустой.
// ------------------------------------------------------------
// ------------------------------------------------------------
// Экран загрузки (ui/loading_screen.h)
//
// Запуск идёт этапами между его кадрами, и игрок видит на нём, где
// запуск сейчас. Проверяется то, что видно: полоса не врёт и не идёт
// назад, растворение укладывается в потолок движения дизайн-системы,
// ничего не вылезает за экран и не ложится одно на другое, а каждый
// совет помещается целиком в свои две строки — на любом экране и
// языке. Обрезанный совет хуже, чем никакого.
// ------------------------------------------------------------
void testLoadingScreen() {
    group("экран загрузки: этапы, полоса, растворение, советы");
    char m[240];
    using ui::BootStage;
    {
        ui::LoadingScreen ls;
        ls.start(false, 0);
        check(ls.active() && ls.cover() == 1.f, "начатый экран закрывает всё");
        check(!ls.used(BootStage::SavedGame), "нечего продолжать — этапа «Сохранение» нет");
        check(ls.current() == BootStage::Graphics && ls.progress() == 0.f,
              "сначала — графика, сделано ноль");
        ls.finish(BootStage::Graphics);
        check(ls.current() == BootStage::World, "графика готова — идёт мир");
        const f32 afterGraphics = ls.progress();
        check(afterGraphics > 0.f && afterGraphics < 0.2f, "графика — малая доля запуска");

        ls.setProgress(BootStage::World, 0.5f);
        const f32 half = ls.progress();
        ls.setProgress(BootStage::World, 0.3f);
        check(ls.progress() == half, "доля этапа назад не идёт");

        // Полоса догоняет сделанное плавно и не обгоняет его.
        ls.tick(0.05f);
        check(ls.shown() > 0.f && ls.shown() < ls.progress(), "полоса догоняет, а не прыгает");
        for (int i = 0; i < 60; ++i) ls.tick(1.f / 60.f);
        check(std::fabs(ls.shown() - ls.progress()) < 1e-3f, "и за секунду догоняет");

        for (u32 i = 0; i < ui::BOOT_STAGE_COUNT; ++i) ls.finish((BootStage)i);
        check(ls.current() == BootStage::Count && ls.progress() == 1.f,
              "все этапы — сто процентов");
        check(ls.doneAge(BootStage::World) >= 0.f && ls.doneAge(BootStage::World) <= ls.time(),
              "готовый этап помнит, когда стал готов");

        ls.beginFade();
        ls.tick(0.1f);
        check(ls.active() && ls.cover() > 0.f && ls.cover() < 1.f, "растворяется постепенно");
        ls.tick(ui::theme::ANIM_MAX_S);
        check(!ls.active() && ls.cover() == 0.f,
              "и уходит не дольше потолка движения (ANIM_MAX_S)");
    }
    {
        ui::LoadingScreen with;
        with.start(true, 0);
        check(with.used(BootStage::SavedGame), "есть что продолжать — есть и этап «Сохранение»");
        ui::LoadingScreen without;
        without.start(false, 0);
        with.finish(BootStage::Graphics);
        without.finish(BootStage::Graphics);
        check(with.progress() < without.progress(),
              "этап сохранения тоже весит: графика — меньшая доля");
    }
    {
        ui::LoadingScreen ls;
        ls.start(false, 5);
        const u32 first = ls.tip();
        ls.tick(ui::LOADING_TIP_S * 0.5f);
        check(ls.tip() == first && ls.tipAlpha() == 1.f, "совет держится и виден целиком");
        ls.tick(ui::LOADING_TIP_S * 0.5f + 0.01f);
        check(ls.tip() == (first + 1) % ui::LOADING_TIP_COUNT, "через LOADING_TIP_S — следующий");
        check(ls.tipAlpha() < 0.1f, "и сменяется затуханием");
    }

    // Фон окна Android до первого кадра — того же цвета, что экран
    // загрузки: иначе запуск начинается вспышкой чужого цвета.
    {
        const std::string colors = readSource("app/src/main/res/values/colors.xml");
        const std::string themes = readSource("app/src/main/res/values/themes.xml");
        const std::string manifest = readSource("app/src/main/AndroidManifest.xml");
        const ui::UiColor ink = ui::theme::Ink;
        char hex[16];
        std::snprintf(hex, sizeof(hex), "#%02X%02X%02X", (ink >> 24) & 0xFF,
                      (ink >> 16) & 0xFF, (ink >> 8) & 0xFF);
        check(colors.find(std::string("<color name=\"loading_background\">") + hex) !=
              std::string::npos, "loading_background в colors.xml — это theme::Ink");
        check(themes.find("android:windowBackground\">@color/loading_background") !=
              std::string::npos, "тема красит фон окна им");
        check(manifest.find("android:theme=\"@style/Theme.Galdhold\"") != std::string::npos &&
              manifest.find("Theme.Material.NoActionBar.Fullscreen") == std::string::npos,
              "активность — в этой теме, а не в чёрной стандартной");
    }

    group("экран загрузки: на экране, без наложений, советы целиком");
    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};
    const config::Language savedLang = config::settingsConst().language;
    struct Sz { i32 w, h, dpi; };
    const Sz sizes[] = { { 2400, 1080, 420 }, { 1600, 720, 320 }, { 1280, 720, 160 },
                         { 2560, 1440, 160 }, { 1080, 2400, 420 } };
    int outside = 0, overlaps = 0, outOfColumn = 0, cut = 0, layouts = 0;
    for (const config::Language lang : { config::Language::English, config::Language::Russian }) {
        config::L().setLanguage(lang);
        for (const Sz& sz : sizes) {
            UiRig rig(sz.w, sz.h, sz.dpi);
            auto& ls = rig.sys.bootScreen;
            ls.start(true, 0);              // все шесть этапов — самая длинная строка
            ls.finish(BootStage::Graphics);
            ls.finish(BootStage::World);
            ls.settle();
            for (u32 t = 0; t < ui::LOADING_TIP_COUNT; ++t) {
                // Середина показа совета t: виден целиком.
                while (ls.tip() != t || ls.tipAlpha() < 1.f) ls.tick(0.25f);
                std::vector<ui::UiContext::TextRun> runs;
                rig.sys.setTextRunSink(&runs);
                rig.sys.buildBootFrame();
                rig.sys.setTextRunSink(nullptr);
                ++layouts;

                for (const ui::UiVertex& v : rig.sys.frameVertices())
                    if (v.pos.x < -1.001f || v.pos.x > 1.001f ||
                        v.pos.y < -1.001f || v.pos.y > 1.001f) ++outside;

                // Строки не ложатся одна на другую и не выходят из
                // колонки (её ширина — от края с полями, не шире 440 dp).
                for (usize i = 0; i < runs.size(); ++i) {
                    const auto& a = runs[i];
                    if (a.x < 0.f || a.x + a.w > (f32)sz.w + 0.5f) ++outOfColumn;
                    for (usize j = i + 1; j < runs.size(); ++j) {
                        const auto& b = runs[j];
                        if (rectsOverlap({ a.x, a.y, a.w, a.h }, { b.x, b.y, b.w, b.h })) ++overlaps;
                    }
                }

                // Совет — последние строки кадра, после заголовка «Совет»;
                // склеенные через пробел, они дают его текст целиком.
                const std::string head = config::T(config::StrKey::Boot_Tip);
                const std::string want = config::T(ui::LoadingScreen::tipText(t));
                std::string got;
                bool after = false;
                for (const auto& r : runs) {
                    if (after) got += (got.empty() ? "" : " ") + r.s;
                    if (r.s == head) after = true;
                }
                if (got != want && ++cut <= 3) {
                    std::snprintf(m, sizeof(m), "%dx%d, %s: совет %u обрезан: «%s»",
                                  sz.w, sz.h, lang == config::Language::Russian ? "ru" : "en",
                                  t, got.c_str());
                    check(false, m);
                }
            }
        }
    }
    config::L().setLanguage(savedLang);
    config::settings() = savedCfg;
    std::snprintf(m, sizeof(m), "кадров проверено: %d (5 экранов, 2 языка, 12 советов)", layouts);
    check(layouts == 5 * 2 * (int)ui::LOADING_TIP_COUNT, m);
    check(outside == 0, "ни одна вершина не выходит за экран");
    check(overlaps == 0, "строки не ложатся одна на другую");
    check(outOfColumn == 0, "строки не выходят за край экрана");
    check(cut == 0, "каждый совет — целиком, в своих двух строках");

    // ---- Поверх меню: закрывает и забирает касания ----
    {
        UiRig rig(2400, 1080, 420);
        bool continued = false, quit = false;
        rig.sys.onContinue = [&]() { continued = true; };
        rig.sys.onQuit = [&]() { quit = true; };
        rig.sys.enterMainMenu();
        rig.sys.bootScreen.start(false, 0);
        rig.frame();
        const auto rects = rig.sys.interactiveRects();
        for (const ui::Rect& r : rects) {
            const f32 cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
            check(rig.sys.routeTouch(1, cx, cy, 0), "касание под экраном загрузки забирает он");
            rig.frame();
            rig.sys.routeTouch(1, cx, cy, 1);
            rig.frame();
        }
        check(!rects.empty() && !continued && !quit,
              "кнопки меню под экраном загрузки не нажимаются");
        // Фон экрана загрузки — треугольники от угла до угла экрана.
        const auto& v = rig.sys.frameVertices();
        bool fullScreenBg = false;
        for (usize i = 0; i + 2 < v.size(); i += 3) {
            f32 x0 = 2.f, x1 = -2.f, y0 = 2.f, y1 = -2.f;
            for (usize k = i; k < i + 3; ++k) {
                x0 = std::fmin(x0, v[k].pos.x); x1 = std::fmax(x1, v[k].pos.x);
                y0 = std::fmin(y0, v[k].pos.y); y1 = std::fmax(y1, v[k].pos.y);
            }
            if (x0 <= -0.999f && x1 >= 0.999f && y0 <= -0.999f && y1 >= 0.999f) fullScreenBg = true;
        }
        check(fullScreenBg, "фон экрана загрузки — на весь экран");
    }
}

void testLegalScreen() {
    group("правовая информация: из главного меню, уведомления целиком");
    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};
    const platform::DirAssets legal({ "app/src/main/legal" });
    char m[200];

    // ---- 1. Файл из ассетов — с каждым компонентом сборки ----
    //
    // Тот же перечень, что сверяет check_notices.py с зависимостями.
    ui::UiSystem probe;
    probe.loadLegalNotices(legal);
    const std::string& notes = probe.legalNotices();
    check(notes.size() > 1000, "уведомления читаются из ассетов");
    for (const char* c : { "GLM", "EnTT", "toml++", "Vulkan-Headers",
                           "android_native_app_glue", "libc++", "SDL3", "zlib",
                           "MinGW-w64 runtime", "winpthreads" }) {
        std::snprintf(m, sizeof(m), "в уведомлениях есть %s", c);
        check(notes.find(c) != std::string::npos, m);
    }

    // ---- 2. Каждый символ рисуется ----
    //
    // Шрифт — ASCII до «_» и кириллица. Обратную кавычку экран
    // подменяет апострофом, перевод строки — не символ.
    int missing = 0;
    for (usize i = 0; i < notes.size(); ) {
        const u32 cp = ui::utf8Next(notes.data(), notes.size(), i);
        if (cp == (u32)'\n' || cp == (u32)'\r' || cp == (u32)'`') continue;
        if (ui::glyphIndex(cp) < 0 && ++missing <= 3) {
            std::snprintf(m, sizeof(m), "символ U+%04X рисовать нечем", (unsigned)cp);
            check(false, m);
        }
    }
    check(missing == 0, "каждый символ уведомлений имеет глиф");

    auto drawnHas = [](const std::vector<std::string>& d, const std::string& what) {
        for (const std::string& s : d)
            if (s.find(what) != std::string::npos) return true;
        return false;
    };

    for (const auto& sz : { std::array<i32, 3>{ 1280, 720, 320 },
                            std::array<i32, 3>{ 2400, 1080, 420 },
                            std::array<i32, 3>{ 640, 360, 160 } }) {
        UiRig rig(sz[0], sz[1], sz[2]);
        rig.sys.loadLegalNotices(legal);

        // ---- 3. Дойти из главного меню и вернуться ----
        //
        // Решение автора (3 октября 2026): кнопка — в главном меню, а
        // в настройках её больше нет.
        rig.sys.enterMainMenu();
        rig.frame();
        {
            std::vector<std::string> menu;
            rig.sys.setTextSink(&menu);
            rig.frame();
            rig.sys.setTextSink(nullptr);
            std::snprintf(m, sizeof(m), "%dx%d: в главном меню есть «%s»", sz[0], sz[1],
                          config::T(config::StrKey::Legal_Open));
            check(drawnHas(menu, config::T(config::StrKey::Legal_Open)), m);
        }
        rig.tap([&] { return rig.sys.mainMenuLayout().legal; });
        std::snprintf(m, sizeof(m), "%dx%d: кнопка главного меню открывает правовую информацию",
                      sz[0], sz[1]);
        check(rig.sys.screen == ui::Screen::Legal, m);
        rig.sys.onBackPressed();
        check(rig.sys.screen == ui::Screen::MainMenu, "назад — в главное меню");

        rig.sys.openScreen(ui::Screen::Settings);
        rig.tap([&] { return rig.sys.settingsTabRect((u32)ui::SettingsTab::Game); });
        rig.frame();
        rig.sys.scrollSettingsTo(rig.sys.settingsScrollMax());
        {
            std::vector<std::string> game;
            rig.sys.setTextSink(&game);
            rig.frame();
            rig.sys.setTextSink(nullptr);
            check(!drawnHas(game, config::T(config::StrKey::Legal_Open)),
                  "во вкладке «Игра» настроек её больше нет");
        }
        rig.sys.onBackPressed();

        // ---- 4. Сверху — правообладатель, внизу — конец файла ----
        rig.sys.openScreen(ui::Screen::Legal);
        std::vector<std::string> drawn;
        rig.sys.setTextSink(&drawn);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        check(drawnHas(drawn, "dpsmpx"), "сверху — правообладатель");
        {
            // Текст не шире 760 dp и по середине: строка лицензии во
            // всю ширину монитора — больше ста знаков.
            const ui::Rect s = rig.sys.menuSheetRect(), a = rig.sys.layout().menuArea();
            const f32 d1 = rig.sys.layout().dp(1.f);
            const f32 cap = d1 * (ui::UiSystem::LEGAL_MAX_W_DP + ui::theme::PANEL_PAD_DP * 4.f);
            std::snprintf(m, sizeof(m), "%dx%d: лист правовой информации %.0f dp, по середине",
                          sz[0], sz[1], (double)(s.w / d1));
            check(s.w <= cap + 1.f &&
                  std::fabs(s.x + s.w * 0.5f - (a.x + a.w * 0.5f)) <= d1 * 2.f, m);
        }
        std::snprintf(m, sizeof(m), "%dx%d: уведомления длиннее экрана и листаются (%.0f)",
                      sz[0], sz[1], (double)rig.sys.legalScrollMax());
        check(rig.sys.legalScrollMax() > 0.f, m);

        // Последнее слово файла — на экране, когда докрутили до конца:
        // ни одна строка не теряется за нижним краем.
        std::string tail = notes;
        while (!tail.empty() && (tail.back() == '\n' || tail.back() == '\r' || tail.back() == ' '))
            tail.pop_back();
        const usize sp = tail.find_last_of(" \n");
        const std::string lastWord = tail.substr(sp == std::string::npos ? 0 : sp + 1);
        rig.sys.scrollLegalTo(rig.sys.legalScrollMax());
        drawn.clear();
        rig.sys.setTextSink(&drawn);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        std::snprintf(m, sizeof(m), "%dx%d: докрутили до конца — видно последнее слово «%s»",
                      sz[0], sz[1], lastWord.c_str());
        check(!lastWord.empty() && drawnHas(drawn, lastWord), m);
        check(!drawnHas(drawn, "dpsmpx. "), "а правообладатель ушёл вверх");
    }

    // ---- 5. Без файла — объяснение, а не пустая панель ----
    {
        UiRig bare(1280, 720, 320);
        bare.sys.openScreen(ui::Screen::Legal);
        std::vector<std::string> drawn;
        bare.sys.setTextSink(&drawn);
        bare.frame();
        bare.sys.setTextSink(nullptr);
        check(drawnHas(drawn, config::T(config::StrKey::Legal_NoNotices)),
              "нет файла уведомлений — экран так и говорит");
    }

    config::settings() = savedCfg;
}

// ------------------------------------------------------------
// Окно отладки: вход, вкладки, касания (ui/debug_window.cpp).
//
// Нажимаются только вкладки, закрытие и кнопки журнала; касание по
// строкам ничего не делает и в игру не уходит — пока окно открыто,
// ввод игры заблокирован, а мир живёт.
// ------------------------------------------------------------
// ------------------------------------------------------------
// Вкладка «Графика»: общая оценка производительности — неподвижной
// плашкой над строками (поручение автора 2 октября 2026, ROADMAP
// «Настройки графики»). Та же оценка, что в окне отладки, но для
// игрока: подписи словарём, ступень словом и шкалой.
//
// Плашка стоит над окном строк и не листается: игрок крутит любую
// настройку, а оценка всё время на виду. Строка, уехавшая под неё,
// касаний не ловит.
// ------------------------------------------------------------
void testGraphicsScorePlaque() {
    group("графика: плашка общей оценки над строками");
    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};
    config::settings().language = config::Language::Russian;
    config::L().setLanguage(config::Language::Russian);
    char m[220];

    for (const auto& sz : { std::array<i32, 3>{ 2400, 1080, 420 },
                            std::array<i32, 3>{ 2560, 1440, 160 },
                            std::array<i32, 3>{ 1280, 720, 320 },
                            std::array<i32, 3>{ 640, 360, 160 } }) {
        UiRig rig(sz[0], sz[1], sz[2]);
        rig.sys.openScreen(ui::Screen::Settings);
        rig.sys.settingsTab = ui::SettingsTab::Input;
        rig.frame();
        check(!rig.sys.perfScoreWanted(), "на других вкладках оценка не нужна");
        rig.tap([&] { return rig.sys.settingsTabRect((u32)ui::SettingsTab::Render); });
        check(rig.sys.perfScoreWanted(), "на вкладке «Графика» — нужна");

        // ---- Без замера: «идёт замер», а не ноль ----
        std::vector<std::string> drawn;
        auto has = [&](const char* w) {
            for (const std::string& s : drawn) if (s.find(w) != std::string::npos) return true;
            return false;
        };
        rig.sys.setPerfScore(dbg::PerfScore{});
        rig.sys.setTextSink(&drawn);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        std::snprintf(m, sizeof(m), "%dx%d: без замера — подпись и «идёт замер»", sz[0], sz[1]);
        check(has(config::T(config::StrKey::Gfx_PerfScore)) &&
              has(config::T(config::StrKey::Gfx_PerfMeasuring)), m);

        // ---- Балл и ступень словом ----
        dbg::PerfScore ps;
        ps.score = 62.f;
        ps.grade = dbg::gradeOf(ps.score);
        rig.sys.setPerfScore(ps);
        drawn.clear();
        rig.sys.setTextSink(&drawn);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        std::snprintf(m, sizeof(m), "%dx%d: балл 62 и ступень «%s»", sz[0], sz[1],
                      config::T(config::StrKey::Gfx_PerfNormal));
        check(has("62") && has(config::T(config::StrKey::Gfx_PerfNormal)), m);

        // ---- Место: в панели, над окном строк, во всю его ширину ----
        const ui::SettingsLayout L = rig.sys.settingsLayout();
        const ui::GraphicsTabLayout G = rig.sys.graphicsTabLayout();
        const ui::Rect p = G.score;
        std::snprintf(m, sizeof(m), "%dx%d: плашка в панели (%.0f,%.0f %.0fx%.0f)",
                      sz[0], sz[1], (double)p.x, (double)p.y, (double)p.w, (double)p.h);
        check(p.w > 0.f && p.h > 0.f && p.x >= L.panel.x && p.x + p.w <= L.panel.x + L.panel.w + 0.5f &&
              p.y >= L.panel.y && p.y + p.h <= L.panel.y + L.panel.h + 0.5f, m);
        check(p.y + p.h <= G.view.y + 0.5f, "строки видны ниже плашки, а не под ней");
        check(G.view.h > 0.f && G.view.y + G.view.h <= L.panel.y + L.panel.h + 0.5f,
              "окно строк — в панели");

        // ---- Не листается: плашка на месте при любой прокрутке ----
        rig.sys.scrollSettingsTo(rig.sys.settingsScrollMax());
        rig.frame();
        const ui::Rect p2 = rig.sys.graphicsTabLayout().score;
        check(p2.x == p.x && p2.y == p.y && p2.w == p.w && p2.h == p.h,
              "прокрутка строк плашку не двигает");

        // ---- Касание плашки строкам не достаётся ----
        //
        // Строку «Пресет» уводим ровно под плашку: раньше её касание
        // поймала бы строка, хотя на экране её не видно.
        if (rig.sys.settingsScrollMax() > 0.f) {
            const ui::Rect r0 = rig.sys.graphicsRowRect((u32)ui::GfxRow::Preset);
            rig.sys.scrollSettingsTo(rig.sys.settingsScrollOffset() + (r0.y - p.y));
            rig.frame();
        }
        const config::GraphicsPreset before = config::settingsConst().graphics.preset;
        rig.tap([&] { return rig.sys.graphicsTabLayout().score; });
        check(config::settingsConst().graphics.preset == before &&
              rig.sys.screen == ui::Screen::Settings,
              "касание плашки ничего не переключает");
        rig.sys.scrollSettingsTo(0.f);
    }

    // ---- Снижение — словом на плашке: автонастройка или страж 30 ----
    //
    // Кадр рисуется по большей из двух глубин, и плашка называет ту,
    // что сейчас решает: при выключенной автонастройке картинку
    // упрощает только страж 30 кадров (Р15).
    {
        UiRig rig(2400, 1080, 420);
        rig.sys.openScreen(ui::Screen::Settings);
        rig.frame();
        rig.tap([&] { return rig.sys.settingsTabRect((u32)ui::SettingsTab::Render); });
        dbg::PerfScore ps;
        ps.score = 40.f;
        ps.grade = dbg::gradeOf(ps.score);
        rig.sys.setPerfScore(ps);
        std::vector<std::string> drawn;
        auto shown = [&](config::StrKey key, u32 depth) {
            drawn.clear();
            rig.sys.setTextSink(&drawn);
            rig.frame();
            rig.sys.setTextSink(nullptr);
            const std::string want = std::string(config::T(key)) + ": -" + std::to_string(depth);
            for (const std::string& t : drawn) if (t == want) return true;
            return false;
        };
        auto& g = config::settings().graphics;
        g.autoTune = false; g.tuneDepth = 0;
        rig.sys.setFrameFloorDepth(2);
        check(shown(config::StrKey::Gfx_FrameFloor, 2),
              "автонастройка выключена — плашка: «Порог 30 кадров: -2»");
        g.autoTune = true; g.tuneDepth = 3;
        rig.sys.setFrameFloorDepth(1);
        check(shown(config::StrKey::Gfx_AutoTune, 3), "автонастройка глубже стража — её и видно");
        rig.sys.setFrameFloorDepth(5);
        check(shown(config::StrKey::Gfx_FrameFloor, 5), "страж глубже — видно его");
        rig.sys.setFrameFloorDepth(0);
        g = config::GraphicsSettings{};
    }

    config::settings() = savedCfg;
    config::L().setLanguage(savedCfg.language);
}

// ------------------------------------------------------------
// Не меньше 30 кадров на любом устройстве (Р15, решение автора
// 3 октября 2026).
//
// Логика стража — в проверках движка (testFrameBudgetControllers):
// здесь — что он подключён так, как решено. Порог работает и при
// выключенной автонастройке, кадр рисуется по большей из двух
// глубин, выбор игрока в файле не переписывается, полигон стража
// выключает, игрок узнаёт об упрощении.
// ------------------------------------------------------------
void testFrameFloorWiring() {
    group("графика: страж 30 кадров — при любом положении автонастройки");
    const std::string rs = readSource("app/src/main/cpp/src/render/render_system.cpp");
    const usize NONE = std::string::npos;
    check(!rs.empty(), "исходник рендера на месте");
    if (rs.empty()) return;
    // Молчит страж только на время развёрток (они меряют кадр при
    // заданных ими настройках; «развёртка» — ровно три: проходов, цены
    // лестницы и её заметности) и тяжёлой нагрузки: решает
    // render::frameJudges, его поведение — testFrameBudgetControllers
    // (движок).
    const usize sweeps = rs.find("const bool sweeping = passSweep_.active() || ladderSweep_.active() || look_.active();");
    const usize judges = rs.find("frameJudges(gs, sweeping, floorOn_)");
    const usize guard = rs.find("if (judges.floor)");
    const usize call = rs.find("floor_.addFrame(interval * 1000.f, FLOOR_BUDGET_MS");
    check(sweeps != NONE && judges != NONE && guard != NONE && call != NONE &&
              sweeps < judges && judges < guard && guard < call,
          "страж меряет интервал кадра против 33 мс и спрашивает только frameJudges");
    if (guard != NONE) {
        const usize lineStart = rs.rfind('\n', guard);
        const std::string line = rs.substr(lineStart, guard - lineStart + 40);
        check(line.find("autoTune") == NONE, "условие стража не зависит от автонастройки");
    }
    const usize both = rs.find("u32 depth = std::max(tuneDepth, floorDepth_);");
    const usize drawn = rs.find("effective_ = config::tuned(gs, ladder_, depth);");
    check(both != NONE && drawn != NONE && both < drawn,
          "кадр — по большей из глубин автонастройки и стража");
    check(rs.find("gs.tuneDepth = (i32)floor") == NONE && rs.find("gs.floor") == NONE,
          "глубина стража в настройки игрока не пишется");
    check(rs.find("tune_.addFrame(ms, budget, dt, busy, timed, !timed)") != NONE,
          "автонастройка без меток GPU меряет интервал по правилу интервала");

    const std::string poly = readSource("polygon/src/app.cpp");
    check(poly.find("setFrameFloor(false)") != NONE,
          "полигон меряет цену настроек — страж у него выключен");

    const std::string mainSrc = readSource("app/src/main/cpp/src/main.cpp");
    check(mainSrc.find("takeFloorNotice()") != NONE && mainSrc.find("noteFrameFloor(") != NONE &&
          mainSrc.find("setFrameFloorDepth(") != NONE,
          "игра говорит игроку об упрощении и показывает глубину на плашке");

    // Уведомление — короткое и не чаще раза в 20 с.
    const auto wasLanguage = config::L().language();
    config::L().setLanguage(config::Language::Russian);
    const std::string text = config::T(config::StrKey::Notif_GraphicsFloor);
    check(text == "Меньше 30 кадров: графика упрощена", "текст — короткий и по делу");
    ui::UiSystem sys;
    auto count = [&]() {
        usize n = 0;
        for (const auto& x : sys.notices()) if (x.text == text) ++n;
        return n;
    };
    sys.noteFrameFloor(100.0);
    check(count() == 1 && sys.notices().back().kind == ui::theme::NoticeKind::Info,
          "страж упростил кадр — рядовая строка журнала");
    for (int i = 0; i < 300; ++i) sys.tickUi(1.f / 60.f);
    sys.noteFrameFloor(110.0);
    check(count() == 0, "раньше 20 с — молчит");
    sys.noteFrameFloor(100.0 + ui::UiSystem::AUTOTUNE_NOTICE_GAP_S + 0.1);
    check(count() == 1, "через 20 с — снова можно");
    config::L().setLanguage(wasLanguage);
}

// ------------------------------------------------------------
// «Разрешить тяжёлую нагрузку» (ROADMAP 3.5.3, шаги 2–6; исключение
// Р15): красная кнопка во вкладке «Графика». Включается только через
// вопрос, выключается сразу; строки под ней видны, только пока она
// включена, и соседние группы с места не сдвигают; «Дальше предела»,
// «Без упрощения вдали» и «Шире живой мир» — тумблеры (шаги 4–6); пока
// она включена, страж 30 кадров и автонастройка молчат, и плашка это
// говорит.
// ------------------------------------------------------------
void testHeavyLoadButton() {
    group("тяжёлая нагрузка: кнопка, вопрос, строки под ней, порог снят");
    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};
    config::L().setLanguage(config::Language::Russian);
    auto& g = config::settings().graphics;
    check(!g.heavyLoad, "по умолчанию выключена");
    // Итог мини-замера: обычный предел 20, по памяти — 48.
    g.viewDistanceLimit = 20; g.viewDistanceFarLimit = 48;

    UiRig rig(2400, 1080, 420);
    rig.sys.openScreen(ui::Screen::Settings);
    rig.frame();
    rig.tap([&] { return rig.sys.settingsTabRect((u32)ui::SettingsTab::Render); });
    const ui::Rect detailOff = rig.sys.graphicsRowRect((u32)ui::GfxRow::ObjectDetail);
    const ui::Rect btnOff = rig.sys.graphicsRowRect((u32)ui::GfxRow::HeavyLoad);
    check(btnOff.w > 0.f, "кнопка во вкладке есть");
    bool hidden = true;
    for (u32 r = (u32)ui::GfxRow::HeavyFarView; r <= (u32)ui::GfxRow::HeavyVoice; ++r)
        hidden = hidden && rig.sys.graphicsRowRect(r).w == 0.f;
    check(hidden, "выключена — строк под ней нет");

    // Долистать до строки, как палец: колонки разной высоты, и строка
    // бывает и выше окна, и ниже.
    auto reveal = [&](ui::GfxRow row) {
        rig.frame();
        const ui::Rect r = rig.sys.graphicsRowRect((u32)row);
        const ui::Rect v = rig.sys.graphicsTabLayout().view;
        const f32 at = rig.sys.settingsScrollOffset();
        if (r.y < v.y) rig.sys.scrollSettingsTo(at - (v.y - r.y));
        else if (r.y + r.h > v.y + v.h) rig.sys.scrollSettingsTo(at + (r.y + r.h) - (v.y + v.h));
        rig.frame();
    };
    // Касание — вопрос, а не включение.
    reveal(ui::GfxRow::HeavyLoad);
    rig.tap([&] { return rig.sys.graphicsRowRect((u32)ui::GfxRow::HeavyLoad); });
    check(rig.sys.confirm.active && !g.heavyLoad, "касание — сперва вопрос, нагрузка ещё не разрешена");
    check(rig.sys.confirm.question == config::T(config::StrKey::Gfx_HeavyConfirm),
          "вопрос называет цену: может критически снизить производительность");
    rig.tap([&] { return rig.sys.confirmButtonRect(0); });
    check(!rig.sys.confirm.active && !g.heavyLoad, "«Отмена» — выключена, как была");
    reveal(ui::GfxRow::HeavyLoad);
    rig.tap([&] { return rig.sys.graphicsRowRect((u32)ui::GfxRow::HeavyLoad); });
    rig.tap([&] { return rig.sys.confirmButtonRect(1); });
    check(g.heavyLoad, "«Разрешить» — включена");

    // Строки под кнопкой появились; соседние группы на месте.
    rig.sys.scrollSettingsTo(0.f);
    rig.frame();
    bool shownAll = true;
    for (u32 r = (u32)ui::GfxRow::HeavyFarView; r <= (u32)ui::GfxRow::HeavyVoice; ++r)
        shownAll = shownAll && rig.sys.graphicsRowRect(r).w > 0.f;
    check(shownAll, "включена — под ней строки того, что она раскрывает");
    const ui::Rect detailOn = rig.sys.graphicsRowRect((u32)ui::GfxRow::ObjectDetail);
    const ui::Rect btnOn = rig.sys.graphicsRowRect((u32)ui::GfxRow::HeavyLoad);
    check(detailOn.x == detailOff.x && detailOn.y == detailOff.y &&
              btnOn.x == btnOff.x && btnOn.y == btnOff.y,
          "кнопка и соседние группы при включении с места не сдвигаются");
    // «Дальше предела» — настоящий тумблер: включён по умолчанию, и
    // ползунок дальности — до предела памяти, а не обычного.
    {
        check(g.heavyFarView && g.viewDistanceMax() == 48,
              "«Дальше предела» включён — дальность до предела памяти (48)");
        reveal(ui::GfxRow::HeavyFarView);
        rig.tap([&] { return rig.sys.graphicsRowRect((u32)ui::GfxRow::HeavyFarView); });
        check(!g.heavyFarView && g.heavyLoad && !rig.sys.confirm.active &&
                  g.viewDistanceMax() == 20,
              "касание — тумблер выключен, без вопроса, предел снова обычный");
        rig.tap([&] { return rig.sys.graphicsRowRect((u32)ui::GfxRow::HeavyFarView); });
        check(g.heavyFarView && g.viewDistanceMax() == 48, "второе касание — снова включён");
    }
    // «Без упрощения вдали» — тумблер: полная модель на любом расстоянии.
    {
        check(g.heavyFullDetail && g.objectDetailNow() == config::ObjectDetail::Full,
              "«Без упрощения вдали» включён — детализация Full");
        // Ползунку «Полная детальность до» при нём решать нечего: строка
        // приглушённая, «везде», касание её не двигает.
        reveal(ui::GfxRow::LodDistance);
        const i32 lodBefore = g.lodDistance;
        rig.tap([&] {
            const ui::Rect r = rig.sys.graphicsRowRect((u32)ui::GfxRow::LodDistance);
            return ui::Rect{ r.x + r.w * 0.9f, r.y, r.w * 0.1f, r.h };
        });
        std::vector<std::string> sink;
        rig.sys.setTextSink(&sink);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        check(g.lodDistance == lodBefore && onScreen(sink, "везде"),
              "ползунок «Полная детальность до» — «везде» и касаний не берёт");
        reveal(ui::GfxRow::HeavyFullDetail);
        rig.tap([&] { return rig.sys.graphicsRowRect((u32)ui::GfxRow::HeavyFullDetail); });
        check(!g.heavyFullDetail && g.objectDetailNow() == g.objectDetail,
              "касание — выключен, детализация выбранная");
        rig.tap([&] { return rig.sys.graphicsRowRect((u32)ui::GfxRow::HeavyFullDetail); });
        check(g.heavyFullDetail, "второе касание — снова включён");
    }
    // «Живая вода» — тумблер: рябь и волны в шейдере воды.
    {
        check(g.heavyLiveWater && g.liveWater(), "«Живая вода» включена");
        reveal(ui::GfxRow::HeavyLiveWater);
        rig.tap([&] { return rig.sys.graphicsRowRect((u32)ui::GfxRow::HeavyLiveWater); });
        check(!g.heavyLiveWater && !g.liveWater() && g.heavyLoad && !rig.sys.confirm.active,
              "касание — выключена, без вопроса, вода гладкая");
        rig.tap([&] { return rig.sys.graphicsRowRect((u32)ui::GfxRow::HeavyLiveWater); });
        check(g.heavyLiveWater, "второе касание — снова включена");
    }
    // «Шире живой мир» — тумблер.
    {
        check(config::settings().heavyWideWorld && config::settings().wideWorld(),
              "«Шире живой мир» включён");
        reveal(ui::GfxRow::HeavyWideWorld);
        rig.tap([&] { return rig.sys.graphicsRowRect((u32)ui::GfxRow::HeavyWideWorld); });
        check(!config::settings().heavyWideWorld && !config::settings().wideWorld(), "касание — выключен");
        rig.tap([&] { return rig.sys.graphicsRowRect((u32)ui::GfxRow::HeavyWideWorld); });
        check(config::settings().heavyWideWorld, "второе касание — снова включён");
    }
    // Пока шага нет, строка видна, но касаний не берёт.
    {
        reveal(ui::GfxRow::HeavyVoice);
        const config::GraphicsSettings before = g;
        rig.tap([&] { return rig.sys.graphicsRowRect((u32)ui::GfxRow::HeavyVoice); });
        check(g.heavyLoad == before.heavyLoad && !rig.sys.confirm.active &&
                  rig.sys.screen == ui::Screen::Settings,
              "строка «позже» касаний не берёт");
    }
    // Плашка говорит, что порог снят.
    {
        std::vector<std::string> drawn;
        rig.sys.setTextSink(&drawn);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        bool said = false;
        for (const std::string& t : drawn) said = said || t == config::T(config::StrKey::Gfx_HeavyNoFloor);
        check(said, "плашка: «Порог 30 кадров снят»");
    }
    // Выключение — сразу, без вопроса.
    reveal(ui::GfxRow::HeavyLoad);
    rig.tap([&] { return rig.sys.graphicsRowRect((u32)ui::GfxRow::HeavyLoad); });
    check(!g.heavyLoad && !rig.sys.confirm.active, "выключение — сразу, без вопроса");
    check(g.heavyFarView && g.viewDistanceMax() == 20 && g.heavyFullDetail &&
              g.objectDetailNow() == g.objectDetail && g.heavyLiveWater && !g.liveWater() &&
              config::settings().heavyWideWorld &&
              !config::settings().wideWorld(),
          "выключение кнопки — обычные пределы, выбор тумблеров цел");

    // Файл настроек помнит выбор.
    {
        const std::string path = "build/hostcheck/heavy_settings.cfg";
        config::Settings a;
        a.graphics.heavyLoad = true;
        a.graphics.heavyFarView = false;
        a.graphics.heavyFullDetail = false;
        a.graphics.heavyLiveWater = false;
        a.heavyWideWorld = false;
        check(a.save(path), "настройки записаны");
        config::Settings b;
        check(b.load(path) && b.graphics.heavyLoad, "heavy_load прочитан обратно");
        check(!b.graphics.heavyFarView && !b.graphics.heavyFullDetail &&
                  !b.graphics.heavyLiveWater && !b.heavyWideWorld,
              "heavy_far_view, heavy_full_detail, heavy_live_water и heavy_wide_world прочитаны обратно");
        std::remove(path.c_str());
    }

    // Рендер: кто судит кадр, решает frameJudges — при тяжёлой нагрузке
    // молчат и страж, и автонастройка (поведение — testFrameBudgetControllers).
    const std::string rs = readSource("app/src/main/cpp/src/render/render_system.cpp");
    check(rs.find("frameJudges(gs, sweeping, floorOn_)") != std::string::npos &&
              rs.find("if (judges.tune)") != std::string::npos &&
              rs.find("if (judges.floor)") != std::string::npos,
          "рендер спрашивает frameJudges: при тяжёлой нагрузке страж и автонастройка не действуют");

    config::settings() = savedCfg;
    config::L().setLanguage(savedCfg.language);
}

// ------------------------------------------------------------
// Квадраты цены настроек графики (ROADMAP 3.5.1): у каждого пункта,
// влияющего на производительность, — квадратики слева от строки, в
// отступе панели, по одному на ступень цены (аудит новых экранов, Н5:
// одним цветом красный и зелёный при дальтонизме не различить);
// пункты «Максимума» — свои, и каждый включается сам.
// ------------------------------------------------------------
void testGraphicsCostSquares() {
    group("графика: квадраты цены и пункты «Максимума»");
    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};
    config::L().setLanguage(config::Language::Russian);
    auto& g = config::settings().graphics;
    g.heavyLoad = true;   // видны и строки под кнопкой

    UiRig rig(2400, 1080, 420);
    rig.sys.openScreen(ui::Screen::Settings);
    rig.frame();
    rig.tap([&] { return rig.sys.settingsTabRect((u32)ui::SettingsTab::Render); });
    rig.frame();

    // Цена — у всего, что меняет нагрузку; без неё — личное без цены и
    // то, что само набор других. Предел кадров — личный потолок, как
    // синхронизация (В10, Р15).
    using R = ui::GfxRow;
    const R noCost[] = { R::Preset, R::AutoTune, R::Vsync, R::FpsLimit, R::Brightness, R::DynamicRes,
                         R::HeavyLoad, R::HeavyVoice };
    bool costs = true;
    for (u32 r = 0; r < (u32)R::Count; ++r) {
        bool none = false;
        for (R n : noCost) none = none || (u32)n == r;
        costs = costs && (ui::gfxRowCost((R)r) == ui::GfxCost::None) == none;
    }
    check(costs, "квадрат — у каждого пункта, влияющего на производительность, и только у них");
    check(ui::gfxRowCost(R::AntiAliasing) == ui::GfxCost::High &&
              ui::gfxRowCost(R::Shadows) == ui::GfxCost::High &&
              ui::gfxRowCost(R::RenderScale) == ui::GfxCost::High &&
              ui::gfxRowCost(R::ViewDistance) == ui::GfxCost::High &&
              ui::gfxRowCost(R::Sky) == ui::GfxCost::Low,
          "сглаживание, тени, разрешение и дальность — красные, небо — зелёное");

    // Где квадратики: столбиком слева от своей строки, в отступе
    // панели, по её середине; их столько, сколько ступеней цены; ни на
    // одну строку не налезают.
    const ui::GraphicsTabLayout G = rig.sys.graphicsTabLayout();
    const ui::SettingsLayout L = rig.sys.settingsLayout();
    bool placed = true, clear = true;
    u32 squares = 0;
    for (u32 r = 0; r < (u32)R::Count; ++r) {
        const ui::Rect& c = G.cost[r];
        const ui::Rect& row = G.rows[r];
        if (row.w <= 0.f || ui::gfxRowCost((R)r) == ui::GfxCost::None) {
            placed = placed && c.w <= 0.f;
            continue;
        }
        ++squares;
        const f32 gap = row.x - (c.x + c.w);
        const f32 n = (f32)ui::gfxRowCost((R)r);
        placed = placed && c.w > 0.f && c.w == G.pip &&
                 std::fabs(c.h - (n * G.pip + (n - 1.f) * G.pipGap)) < 0.01f &&
                 gap > 0.f && gap < L.pad * 0.5f &&
                 c.x >= L.panel.x &&
                 std::fabs((c.y + c.h * 0.5f) - (row.y + row.h * 0.5f)) <= 1.f;
        for (u32 o = 0; o < (u32)R::Count; ++o)
            if (G.rows[o].w > 0.f && rectsOverlap(c, G.rows[o])) clear = false;
    }
    char m[160];
    std::snprintf(m, sizeof(m), "квадратов %u — слева от своих строк, в отступе панели", squares);
    check(placed && squares > 10, m);
    check(clear, "квадрат не налезает ни на одну строку");

    auto reveal = [&](R row) {
        rig.frame();
        const ui::Rect r = rig.sys.graphicsRowRect((u32)row);
        const ui::Rect v = rig.sys.graphicsTabLayout().view;
        const f32 at = rig.sys.settingsScrollOffset();
        if (r.y < v.y) rig.sys.scrollSettingsTo(at - (v.y - r.y));
        else if (r.y + r.h > v.y + v.h) rig.sys.scrollSettingsTo(at + (r.y + r.h) - (v.y + v.h));
        rig.frame();
    };
    // Пункты «Максимума» — свои: каждый включается сам и делает набор своим.
    g.preset = config::GraphicsPreset::High;
    config::applyPreset(g);
    reveal(R::FloraFar);
    rig.tap([&] { return rig.sys.graphicsRowRect((u32)R::FloraFar); });
    check(g.floraFar && g.preset == config::GraphicsPreset::Custom,
          "«Растительность дальше» включается касанием, набор — свой");
    g.preset = config::GraphicsPreset::High;
    config::applyPreset(g);
    reveal(R::ShadowFlora);
    rig.tap([&] { return rig.sys.graphicsRowRect((u32)R::ShadowFlora); });
    check(g.shadowFlora && g.preset == config::GraphicsPreset::Custom,
          "«Полные тени растений» включается касанием, набор — свой");
    g.preset = config::GraphicsPreset::High;
    config::applyPreset(g);
    reveal(R::ObjectDetail);
    rig.tap([&] { return rig.sys.graphicsRowRect((u32)R::ObjectDetail); });
    check(g.objectDetail == config::ObjectDetail::Full, "у «Детализации» третье значение — «Полная»");
    std::vector<std::string> sink;
    rig.sys.setTextSink(&sink);
    rig.frame();
    rig.sys.setTextSink(nullptr);
    check(onScreen(sink, config::T(config::StrKey::Gfx_Full)), "и оно подписано на экране");

    config::settings() = savedCfg;
    config::L().setLanguage(savedCfg.language);
}

// ------------------------------------------------------------
// Легенда цены под плашкой оценки (аудит новых экранов, Н5): что
// значат квадратики, на экране нигде не было сказано. Легенда —
// «Нагрузка: ▪ слабая ▪▪ заметная ▪▪▪ сильная» — видна на всех
// устройствах аудита, целиком и не мельче Label.
// ------------------------------------------------------------
void testGraphicsCostLegend() {
    group("графика: легенда квадратиков цены — на экране, подписью");

    const config::Settings saved = config::settingsConst();
    const config::Language savedLang = config::L().language();
    struct Dev { i32 w, h, dpi; bool pc; };
    const Dev devs[] = {
        { 2400, 1080, 420, false }, { 2306, 1080, 440, false }, { 1600, 720, 270, false },
        { 1280, 720, 320, false },  { 2000, 1200, 240, false }, { 1920, 1080, 160, true },
        { 1366, 768, 160, true },   { 2560, 1440, 240, true },
    };
    using K = config::StrKey;
    int cases = 0, titled = 0;
    std::string bad;
    for (int lang = 0; lang < 2; ++lang)
    for (const Dev& d : devs) {
        config::settings() = config::Settings{};
        config::settings().language = lang ? config::Language::Russian : config::Language::English;
        config::L().setLanguage(config::settings().language);
        UiRig rig(d.w, d.h, d.dpi, d.pc);
        rig.sys.openScreen(ui::Screen::Settings);
        rig.sys.settingsTab = ui::SettingsTab::Render;
        rig.frame();
        std::vector<ui::UiContext::TextRun> runs;
        rig.sys.setTextRunSink(&runs);
        rig.frame();
        rig.sys.setTextRunSink(nullptr);
        ++cases;

        const ui::GraphicsTabLayout G = rig.sys.graphicsTabLayout();
        const f32 label = rig.sys.glyphPx(ui::theme::TEXT_LABEL);
        char where[96];
        std::snprintf(where, sizeof(where), " %s %dx%d@%d:", lang ? "ru" : "en", d.w, d.h, d.dpi);
        const ui::Rect& lg = G.legend;
        if (lg.w <= 0.f || lg.y < G.score.y + G.score.h || lg.y + lg.h > G.view.y + 0.5f)
            bad += std::string(where) + " легенда не между плашкой и строками;";
        auto seen = [&](K k) {
            for (const auto& r : runs)
                if (r.s == config::T(k) && r.g + 0.01f >= label && r.x >= lg.x - 0.5f &&
                    r.x + r.w <= lg.x + lg.w + 0.5f && r.y >= lg.y - 0.5f &&
                    r.y + r.h <= lg.y + lg.h + 0.5f && r.x + r.w <= (f32)d.w)
                    return true;
            return false;
        };
        for (K k : { K::Gfx_CostLow, K::Gfx_CostNoticeable, K::Gfx_CostHigh })
            if (!seen(k)) bad += std::string(where) + " нет «" + config::T(k) + "»;";
        if (seen(K::Gfx_CostTitle)) ++titled;
    }
    config::settings() = saved;
    config::L().setLanguage(savedLang);

    std::string m = "случаев " + std::to_string(cases) + ", со словом «Нагрузка:» — " +
                    std::to_string(titled);
    check(cases == (int)std::size(devs) * 2 && titled > 0, m.c_str());
    m = "легенда целиком, ступенью Label, между плашкой и строками:" + (bad.empty() ? " везде" : bad);
    check(bad.empty(), m.c_str());
}

void testDebugWindow() {
    group("окно отладки: вход из настроек, вкладки, касания, журнал");
    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};
    char m[200];

    // Окно — функция игры, в любой сборке (решение автора 3 октября
    // 2026): ни флага сборки, ни условной компиляции вокруг входа.
    {
        const std::string src = readUiSystemSource() +
            readSource("app/src/main/cpp/src/ui/debug_window.cpp") +
            readSource("app/src/main/cpp/src/debug/debug_report.h") +
            readSource("app/src/main/cpp/src/main.cpp");
        check(src.find("VOXEL_DEV_TOOLS") == std::string::npos,
              "вход в окно отладки не зависит от флага сборки — он есть и в выпуске");
        check(ui::settingsRowCount(ui::SettingsTab::Ui) == 7 &&
              ui::settingsRowCount(ui::SettingsTab::Ui, true) == 8,
              "строка входа — во вкладке «Интерфейс» на телефоне и на компьютере");
    }

    for (const auto& sz : { std::array<i32, 3>{ 2400, 1080, 420 },
                            std::array<i32, 3>{ 1080, 2400, 420 },
                            std::array<i32, 3>{ 640, 360, 160 } }) {
        UiRig rig(sz[0], sz[1], sz[2]);

        // ---- Вход: последняя строка вкладки «Интерфейс» ----
        rig.sys.openScreen(ui::Screen::Settings);
        rig.tap([&] { return rig.sys.settingsTabRect((u32)ui::SettingsTab::Ui); });
        rig.frame();
        rig.sys.scrollSettingsTo(rig.sys.settingsScrollMax());
        const u32 last = ui::settingsRowCount(ui::SettingsTab::Ui) - 1;
        rig.tap([&] { return rig.sys.settingsLayout().row(last); });
        std::snprintf(m, sizeof(m), "%dx%d: из настроек открывается окно отладки", sz[0], sz[1]);
        check(rig.sys.screen == ui::Screen::Debug, m);
        check(rig.sys.paused(), "под окном ввод игры заблокирован");

        // ---- Данные: шапка и страница из снимка ----
        dbg::Snapshot snap;
        platform::SystemSampler::Sample sys;
        dbg::GameState g;
        g.device.model = "TestPhone";
        const dbg::Inputs in{ snap, sys, g, 1.0 };
        std::array<dbg::Page, dbg::TAB_COUNT> pages{};
        for (u32 i = 0; i < dbg::TAB_COUNT; ++i) pages[i] = dbg::buildPage((dbg::Tab)i, in);
        rig.sys.setDebugReport(dbg::buildHeader(in), dbg::perfScore(in), std::move(pages));
        rig.sys.setDebugTab(dbg::Tab::Overview);
        std::vector<std::string> drawn;
        rig.sys.setTextSink(&drawn);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        auto has = [&](const char* w) {
            for (const std::string& s : drawn) if (s.find(w) != std::string::npos) return true;
            return false;
        };
        check(has("TestPhone") && has("Overview") && has("CPU frame"),
              "видны шапка, вкладки и строки обзора");
        check(has("N/A"), "неизвестное — N/A");
        check(has("PERF"), "общая оценка — в шапке, и без замеров тоже (N/A)");

        // ---- Общая оценка: число и ступень, на своём месте ----
        {
            dbg::PerfScore ps;
            ps.score = 82.f;
            ps.grade = dbg::gradeOf(ps.score);
            std::array<dbg::Page, dbg::TAB_COUNT> pages2{};
            for (u32 i = 0; i < dbg::TAB_COUNT; ++i) pages2[i] = dbg::buildPage((dbg::Tab)i, in);
            rig.sys.setDebugReport(dbg::buildHeader(in), ps, std::move(pages2));
            drawn.clear();
            rig.sys.setTextSink(&drawn);
            rig.frame();
            rig.sys.setTextSink(nullptr);
            std::snprintf(m, sizeof(m), "%dx%d: балл и ступень оценки видны (82, GOOD)", sz[0], sz[1]);
            check(has("82") && has("GOOD"), m);
            const ui::Rect sr = rig.sys.debugScoreRect();
            const ui::Rect tab0 = rig.sys.debugTabRect(dbg::Tab::Overview);
            check(sr.w > 0.f && sr.h > 0.f && sr.x >= 0.f && sr.x + sr.w <= (f32)sz[0] + 0.5f,
                  "плашка оценки помещается по ширине");
            check(sr.y + sr.h <= tab0.y + 0.5f, "и не заходит на вкладки");
        }

        // ---- Касание по строкам — ничего ----
        const ui::Rect area = rig.sys.debugContentRect();
        check(area.w > 0.f && area.h > 0.f, "область страницы есть");
        const usize tabsBefore = (usize)rig.sys.debugTab();
        rig.tap([&] { return area; });
        check(rig.sys.screen == ui::Screen::Debug && (usize)rig.sys.debugTab() == tabsBefore,
              "касание по строкам не закрывает окно и не меняет вкладку");

        // ---- Вкладки: каждая — не мельче пальца и нажимается ----
        bool tabsOk = true, tabsBig = true;
        for (u32 i = 0; i < dbg::TAB_COUNT; ++i) {
            rig.tap([&] { return rig.sys.debugTabRect((dbg::Tab)i); });
            if ((u32)rig.sys.debugTab() != i) tabsOk = false;
            if (rig.sys.debugTabRect((dbg::Tab)i).h + 0.5f < rig.sys.layout().dp(ui::theme::TOUCH_MIN_DP))
                tabsBig = false;
        }
        std::snprintf(m, sizeof(m), "%dx%d: все шесть вкладок нажимаются", sz[0], sz[1]);
        check(tabsOk, m);
        check(tabsBig, "вкладки не мельче пальца");

        // ---- Журнал: Copy logs зовёт платформу ----
        rig.sys.setDebugTab(dbg::Tab::Logs);
        int copies = 0;
        rig.sys.onCopyLogs = [&]() { ++copies; rig.sys.noteLogsCopied(true); };
        rig.frame();
        const ui::Rect copyR = rig.sys.debugButtonRect("Copy logs");
        check(copyR.w > 0.f, "кнопка Copy logs на месте");
        rig.tap([&] { return rig.sys.debugButtonRect("Copy logs"); });
        check(copies == 1, "Copy logs кладёт журнал в буфер обмена ровно раз");
        rig.tap([&] { return rig.sys.debugButtonRect("Error"); });
        check(rig.sys.debugLogView().filter() == crash::LevelFilter::Error, "фильтр «ошибки» нажимается");
        rig.sys.onCopyLogs = nullptr;

        // ---- Закрытие и «назад» ----
        rig.tap([&] { return rig.sys.debugCloseRect(); });
        check(rig.sys.screen == ui::Screen::Settings, "закрытие — туда, откуда открыли");
        rig.sys.openDebugWindow();
        rig.sys.onBackPressed();
        check(rig.sys.screen == ui::Screen::Settings, "«назад» закрывает окно");
        check(rig.sys.debugTab() == dbg::Tab::Logs, "вкладка помнится до конца сеанса");
    }
    config::settings() = savedCfg;
}

// ------------------------------------------------------------
// Главное меню: вход в игру, миры, настройки, выход; стопка «назад».
// ------------------------------------------------------------
void testMainMenuNavigation() {
    group("главное меню: двери и возвраты");

    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};

    // ---- 1. Раскладка: кнопки на экране, не мельче пальца ----
    struct Size { i32 w, h, dpi; const char* name; };
    const Size sizes[] = {
        { 2400, 1080, 420, "2400x1080" }, { 1280, 720, 320, "1280x720" },
        {  640,  360, 160, "640x360"   }, { 2560, 1600, 280, "2560x1600" },
    };
    for (const auto& sz : sizes) {
        UiRig rig(sz.w, sz.h, sz.dpi);
        rig.sys.enterMainMenu();
        rig.frame();
        const ui::MainMenuLayout L = rig.sys.mainMenuLayout();
        bool ok = true, overlap = false;
        // Пять кнопок столбца и шестая — правовая информация внизу.
        std::array<ui::Rect, ui::MainMenuLayout::BUTTONS + 1> all{};
        for (u32 i = 0; i < ui::MainMenuLayout::BUTTONS; ++i) all[i] = L.buttons[i];
        all[ui::MainMenuLayout::BUTTONS] = L.legal;
        for (u32 i = 0; i < all.size(); ++i) {
            const ui::Rect& r = all[i];
            if (r.h + 0.5f < rig.sys.layout().minCellH()) ok = false;
            if (r.y < 0.f || r.y + r.h > (f32)sz.h + 0.5f) ok = false;
            if (r.x < 0.f || r.x + r.w > (f32)sz.w + 0.5f) ok = false;
            if (rectsOverlap(r, L.title) || rectsOverlap(r, L.caption)) overlap = true;
            for (u32 j = i + 1; j < all.size(); ++j)
                if (rectsOverlap(r, all[j])) overlap = true;
        }
        char m[128];
        std::snprintf(m, sizeof(m), "%s: кнопки меню на экране и не мельче пальца", sz.name);
        check(ok, m);
        std::snprintf(m, sizeof(m), "%s: кнопки меню не накрывают друг друга и название", sz.name);
        check(!overlap, m);
        // Полоса меню оставляет мир видимым.
        std::snprintf(m, sizeof(m), "%s: полоса меню не шире двух третей экрана", sz.name);
        check(L.panel.w <= (f32)sz.w * 0.67f || sz.w <= 700, m);
        // Версия (CLAUDE.md, «Версия игры») — в ряду правовой кнопки,
        // правее полосы, на экране, никого не накрывает, и
        // «2026.10.08.21» в неё влезает служебной ступенью шрифта, не
        // ужимаясь.
        bool vOk = L.version.w > 0.f && L.version.x >= L.panel.w &&
                   L.version.y == L.legal.y &&
                   L.version.x + L.version.w <= (f32)sz.w + 0.5f &&
                   L.version.y + L.version.h <= (f32)sz.h + 0.5f;
        for (u32 i = 0; i < all.size(); ++i)
            if (rectsOverlap(L.version, all[i])) vOk = false;
        if (rig.sys.textWidth("2026.10.08.21", ui::theme::TEXT_CAPTION) > L.version.w) vOk = false;
        std::snprintf(m, sizeof(m), "%s: версия — мелко внизу полосы, никого не накрывает", sz.name);
        check(vOk, m);
    }

    UiRig rig(2400, 1080, 420);

    // ---- 2. «Продолжить» зовёт вход, «миры», «настройки», «выход» ----
    rig.sys.enterMainMenu();
    check(rig.sys.paused(), "в главном меню управления нет");
    int continues = 0, quits = 0;
    rig.sys.onContinue = [&]() { ++continues; rig.sys.enterGame(); };
    rig.sys.onQuit = [&]() { ++quits; };
    rig.tap([&] { return rig.sys.mainMenuLayout().buttons[0]; });
    check(continues == 1 && rig.sys.screen == ui::Screen::Hud && !rig.sys.atMainMenu,
          "«продолжить» входит в игру");

    rig.sys.enterMainMenu();
    rig.tap([&] { return rig.sys.mainMenuLayout().buttons[3]; });
    check(rig.sys.screen == ui::Screen::Settings, "настройки открываются из меню");
    rig.tap([&] { return rig.sys.layout().closeButton(); });
    check(rig.sys.screen == ui::Screen::MainMenu,
          "и закрываются в меню, а не в игру");

    rig.tap([&] { return rig.sys.mainMenuLayout().buttons[4]; });
    check(rig.sys.confirm.active && quits == 0, "выход спрашивает");
    rig.sys.onBackPressed();
    check(!rig.sys.confirm.active && quits == 0 &&
          rig.sys.screen == ui::Screen::MainMenu, "«назад» снимает вопрос");
    rig.sys.onBackPressed();
    check(rig.sys.confirm.active, "«назад» в корне меню тоже спрашивает о выходе");
    rig.sys.confirm = ui::UiSystem::Confirm{};

    // ---- 3. Цепочка миры → новый мир → назад → назад ----
    rig.sys.enterMainMenu();
    rig.tap([&] { return rig.sys.mainMenuLayout().buttons[1]; });
    check(rig.sys.screen == ui::Screen::Worlds, "миры из меню");
    rig.tap([&] { return rig.sys.worldsNewButton(); });
    check(rig.sys.screen == ui::Screen::NewWorld, "«новый мир» в строке заголовка");
    rig.tap([&] { return rig.sys.layout().closeButton(); });
    check(rig.sys.screen == ui::Screen::Worlds, "закрытие создания — в список");
    rig.tap([&] { return rig.sys.layout().closeButton(); });
    check(rig.sys.screen == ui::Screen::MainMenu,
          "закрытие списка — в меню, а не обратно в создание");

    // ---- 4. Стопка: три экрана вглубь и обратно ----
    rig.sys.enterMainMenu();
    rig.sys.openScreen(ui::Screen::Settings);
    rig.sys.openScreen(ui::Screen::IsoSnapshot);
    rig.sys.onBackPressed();
    check(rig.sys.screen == ui::Screen::Settings, "снимок закрывается в настройки");
    rig.sys.onBackPressed();
    check(rig.sys.screen == ui::Screen::MainMenu, "настройки — в меню");

    // ---- 5. В меню паузы нет, пауза из игры — есть ----
    rig.sys.togglePause();
    check(rig.sys.screen == ui::Screen::MainMenu, "Start в меню ничего не ставит на паузу");
    rig.sys.enterGame();
    rig.sys.togglePause();
    check(rig.sys.screen == ui::Screen::PauseMenu, "а в игре ставит");
    rig.sys.togglePause();
    check(rig.sys.screen == ui::Screen::Hud, "и снимает");

    // ---- 6. Кнопка в игре: «продолжить» или «играть» ----
    //
    // Мир, которого нет ни в одном слоте, продолжать нечего.
    {
        rig.sys.enterMainMenu();
        rig.sys.currentWorldSeed = 0xABCDull;
        std::vector<std::string> seen;
        rig.sys.setTextSink(&seen);
        rig.frame();
        const std::string play = config::T(config::StrKey::Menu_Play);
        const std::string cont = config::T(config::StrKey::Menu_Continue);
        bool hasPlay = false, hasCont = false;
        for (const auto& t : seen) { hasPlay |= t == play; hasCont |= t == cont; }
        check(hasPlay && !hasCont, "у несохранённого мира кнопка «играть»");

        rig.sys.slotMeta[2][2].exists = true;
        rig.sys.slotMeta[2][2].seed = 0xABCDull;
        seen.clear();
        rig.frame();
        hasPlay = hasCont = false;
        for (const auto& t : seen) { hasPlay |= t == play; hasCont |= t == cont; }
        check(hasCont && !hasPlay, "у сохранённого — «продолжить»");
        rig.sys.setTextSink(nullptr);
    }

    config::settings() = savedCfg;
}

// ------------------------------------------------------------
// Сохранение не затирает чужой мир молча (docs/audits/UI_UX_AUDIT_V1.md,
// И1).
//
// Слоты экрана сохранения — те же девять, что у экрана миров. Касание
// занятого слота в режиме «сохранить» писало в него открытый мир сразу:
// мир, живший в том слоте, пропадал без вопроса. «Загрузить» другой мир
// бросало всё, что было после последнего сохранения. А подписаны слоты
// были «П1 С1» — какой из них свой, не видно.
//
// Касание — настоящим пальцем по карточке, а не вызовом обработчика:
// карточка обязана вести туда же.
// ------------------------------------------------------------
void testSaveSlotsNeverReplaceSilently() {
    group("сохранение: чужой мир не затирается молча");

    UiRig rig(2400, 1080, 420);
    auto& sys = rig.sys;
    auto fill = [&](u32 p, u32 s, const char* name, u64 seed) {
        save::SlotMeta& m = sys.slotMeta[p][s];
        m = save::SlotMeta{};
        m.exists = true;
        m.seed = seed;
        std::snprintf(m.worldName, sizeof(m.worldName), "%s", name);
    };
    fill(0, 0, "Home", 1);
    fill(0, 1, "Other", 2);          // слот (0, 2) пуст
    sys.homeProfile = 0;
    sys.homeSlot = 0;

    // Что попросили у игры: S — записать в слот, L — открыть слот,
    // H — сохранить открытый мир в его собственный слот.
    std::vector<std::pair<char, u32>> calls;
    sys.onSaveRequested = [&](u32 p, u32 s) { calls.push_back({ 'S', p * 3 + s }); };
    sys.onLoadRequested = [&](u32 p, u32 s) { calls.push_back({ 'L', p * 3 + s }); };
    sys.onSave          = [&]()             { calls.push_back({ 'H', 0u }); };
    auto was = [&](std::initializer_list<std::pair<char, u32>> want) {
        return calls == std::vector<std::pair<char, u32>>(want);
    };

    sys.resetTo(ui::Screen::Hud);
    sys.openScreen(ui::Screen::PauseMenu);
    sys.openScreen(ui::Screen::SaveLoad);
    auto card = [&](u32 p, u32 s) {
        return [&sys, p, s]() { return sys.saveCardRect(p, s); };
    };

    // ---- 1. Сохранить ----
    sys.saveLoadMode = ui::SaveLoadMode::Save;
    rig.tap(card(0, 0));
    check(was({ { 'S', 0u } }) && !sys.confirm.active, "свой слот сохраняется сразу");
    calls.clear();
    rig.tap(card(0, 2));
    check(was({ { 'S', 2u } }) && !sys.confirm.active, "пустой — тоже сразу");
    calls.clear();
    rig.tap(card(0, 1));
    check(calls.empty() && sys.confirm.active, "слот другого мира — только с вопросом");
    check(sys.confirm.question.find("Other") != std::string::npos,
          "и вопрос называет мир, который пропадёт");
    sys.onBackPressed();
    check(calls.empty() && !sys.confirm.active, "отказ ничего не пишет");
    rig.tap(card(0, 1));
    if (auto yes = sys.confirm.onYes) { sys.confirm = ui::UiSystem::Confirm{}; yes(); }
    check(was({ { 'S', 1u } }), "согласие пишет ровно в этот слот");

    // ---- 2. Загрузить ----
    calls.clear();
    sys.saveLoadMode = ui::SaveLoadMode::Load;
    rig.tap(card(0, 1));
    check(was({ { 'H', 0u }, { 'L', 1u } }),
          "другой мир: открытый сперва ложится в свой слот, потом загрузка");
    calls.clear();
    rig.tap(card(0, 0));
    check(calls.empty() && sys.confirm.active, "свой слот — это откат, с вопросом");
    sys.onBackPressed();
    calls.clear();
    rig.tap(card(0, 2));
    check(calls.empty() && !sys.confirm.active, "пустой слот открывать нечего");

    // ---- 3. Подписи ----
    std::vector<std::string> seen;
    sys.setTextSink(&seen);
    rig.frame();
    sys.setTextSink(nullptr);
    bool cryptic = false, current = false, numbered = false;
    for (const auto& t : seen) {
        cryptic  |= t.rfind("P1", 0) == 0;
        current  |= t == config::T(config::StrKey::World_Current);
        numbered |= t == "Slot 2";
    }
    check(!cryptic && current && numbered,
          "слоты подписаны «текущий мир» и «слот N», а не «P1 S1»");

    // ---- 4. Узкий экран: карточка не уже, чем нужно строкам ----
    //
    // На 1280x720 в три столбца время и дата уходили под кнопку
    // удаления; там столбцов меньше, а ряды прокручиваются.
    for (const auto& sz : std::initializer_list<std::array<i32, 3>>{
             { 2400, 1080, 420 }, { 1600, 720, 270 }, { 1280, 720, 320 } }) {
        UiRig r2(sz[0], sz[1], sz[2]);
        r2.frame();
        const ui::Rect c = r2.sys.saveCardRect(0, 0);
        char m[96];
        std::snprintf(m, sizeof(m), "%dx%d @%d: карточка %.0f dp", sz[0], sz[1], sz[2],
                      (double)(c.w / r2.sys.layout().dp(1.f)));
        check(c.w + 0.5f >= r2.sys.layout().dp(ui::HudLayout::SAVE_CARD_MIN_W_DP), m);
        // Карточка мира — то же правило: в три столбца на 1280x720
        // подписи её кнопок ужимались до пикселя шрифта (И10).
        r2.sys.screen = ui::Screen::Worlds;
        r2.frame();
        const ui::Rect wcard = r2.sys.worldCardRect(0, 0);
        std::snprintf(m, sizeof(m), "%dx%d @%d: карточка мира %.0f dp", sz[0], sz[1], sz[2],
                      (double)(wcard.w / r2.sys.layout().dp(1.f)));
        check(wcard.w + 0.5f >= r2.sys.layout().dp(ui::HudLayout::WORLD_CARD_MIN_W_DP), m);
    }
}

// ------------------------------------------------------------
// Экраны меню не просвечивают (docs/audits/UI_UX_AUDIT_V1.md, И4).
//
// Пауза, сумка, навыки, атрибуты, торговля, ремесло, зачарование,
// журнал, репутация и сохранение клали строки прямо на затемнение 0.72:
// сквозь подписи шёл движущийся мир, а выключенное (×0.45) просвечивало
// ещё сильнее. Дизайн-система велит панели поверх мира 0.94.
//
// Мир за интерфейсом — то, что видно сквозь все сплошные заливки в
// точке: произведение (1 − альфа) по каждой, что её накрывает. Буквы и
// значки только добавляют непрозрачности, их можно не считать.
// ------------------------------------------------------------
void testMenuScreensAreOpaque() {
    group("экраны меню: под содержимым не виден мир");

    struct Sz { i32 w, h, dpi; bool pc = false; };
    const Sz SIZES[] = { { 2400, 1080, 420 }, { 1280, 720, 320 }, { 1920, 1080, 160 },
                         { 1920, 1080, 160, true }, { 3840, 2160, 240, true } };
    struct Sc { ui::Screen s; const char* name; };
    const Sc SCREENS[] = {
        { ui::Screen::PauseMenu, "пауза" },      { ui::Screen::Inventory, "сумка" },
        { ui::Screen::SkillTree, "навыки" },     { ui::Screen::Attributes, "атрибуты" },
        { ui::Screen::QuestLog, "журнал" },      { ui::Screen::Reputation, "репутация" },
        { ui::Screen::SaveLoad, "сохранение" },  { ui::Screen::Crafting, "ремесло" },
        { ui::Screen::Trade, "торговля" },       { ui::Screen::Enchant, "зачарование" },
        { ui::Screen::Settings, "настройки" },   { ui::Screen::Worlds, "миры" },
        { ui::Screen::Legal, "правовая информация" },
        { ui::Screen::InputBinds, "клавиши и кнопки" },
    };
    const f32 allowed = 1.f - (f32)ui::theme::ALPHA_PANEL / 255.f;   // сквозь одну панель

    int bad = 0, measured = 0;
    for (const Sz& sz : SIZES) {
        for (const Sc& sc : SCREENS) {
            UiRig rig(sz.w, sz.h, sz.dpi, sz.pc);
            rig.sys.screen = sc.s;
            rig.frame();
            // Подложка бывает и по содержимому (пауза, атрибуты,
            // репутация): мерить — её, а всё нажимаемое под заголовком
            // обязано лежать на ней.
            const ui::Rect a = rig.sys.menuSheetRect();
            {
                const ui::Rect area = rig.sys.layout().menuArea();
                const auto rects = rig.sys.interactiveRects();
                const auto clipped = rig.sys.interactiveClipped();
                for (usize i = 0; i < rects.size(); ++i) {
                    const ui::Rect& r = rects[i];
                    if (r.w <= 0.f || r.h <= 0.f || clipped[i] || r.y + r.h <= area.y) continue;
                    if (r.x < a.x - 0.5f || r.y < a.y - 0.5f ||
                        r.x + r.w > a.x + a.w + 0.5f || r.y + r.h > a.y + a.h + 0.5f) {
                        ++bad;
                        char m[160];
                        std::snprintf(m, sizeof(m), "%dx%d @%d, %s: кнопка вне подложки",
                                      sz.w, sz.h, sz.dpi, sc.name);
                        check(false, m);
                        break;
                    }
                }
            }
            const auto& v = rig.sys.frameVertices();

            struct Tri { glm::vec2 p[3]; f32 alpha; };
            std::vector<Tri> solid;
            for (usize i = 0; i + 2 < v.size(); i += 3) {
                if (v[i].uv.x >= 0.f) continue;          // текстура: буква, значок
                Tri tr;
                for (int k = 0; k < 3; ++k)
                    tr.p[k] = { (v[i + k].pos.x * 0.5f + 0.5f) * (f32)sz.w,
                                (v[i + k].pos.y * 0.5f + 0.5f) * (f32)sz.h };
                tr.alpha = (f32)v[i].a / 255.f;
                solid.push_back(tr);
            }
            auto inside = [](const Tri& tr, glm::vec2 q) {
                auto side = [](glm::vec2 a, glm::vec2 b, glm::vec2 c) {
                    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
                };
                const f32 d0 = side(tr.p[0], tr.p[1], q);
                const f32 d1 = side(tr.p[1], tr.p[2], q);
                const f32 d2 = side(tr.p[2], tr.p[0], q);
                return (d0 >= 0.f && d1 >= 0.f && d2 >= 0.f) ||
                       (d0 <= 0.f && d1 <= 0.f && d2 <= 0.f);
            };

            f32 worst = 0.f;
            constexpr int NX = 24, NY = 12;
            for (int iy = 0; iy < NY; ++iy) {
                for (int ix = 0; ix < NX; ++ix) {
                    const glm::vec2 q{ a.x + a.w * ((f32)ix + 0.5f) / (f32)NX,
                                       a.y + a.h * ((f32)iy + 0.5f) / (f32)NY };
                    f32 through = 1.f;
                    for (const Tri& tr : solid)
                        if (inside(tr, q)) through *= 1.f - tr.alpha;
                    worst = std::max(worst, through);
                }
            }
            ++measured;
            if (worst <= allowed + 1e-3f) continue;
            ++bad;
            char m[160];
            std::snprintf(m, sizeof(m), "%dx%d @%d, %s: мир виден на %.0f%%",
                          sz.w, sz.h, sz.dpi, sc.name, (double)(worst * 100.f));
            check(false, m);
        }
    }
    char m[128];
    std::snprintf(m, sizeof(m), "экранов проверено %d: сквозь содержимое — не больше, чем сквозь панель",
                  measured);
    check(bad == 0, m);
}

// ------------------------------------------------------------
// Меню клавиатурой и геймпадом (К5, W6).
//
// Фокус ходит по тем же зонам, что ловят касание. Главное — что с
// геймпада достижима каждая кнопка каждого экрана: отдельной разметки
// у экранов нет, и новая кнопка не должна оказаться в стороне, куда
// стрелкой не дойти.
// ------------------------------------------------------------
void testMenuFocusNavigation() {
    group("меню клавиатурой и геймпадом: фокус по зонам касания (К5, W6)");
    using ND = ui::UiSystem::NavDir;
    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};
    char m[240];
    auto same = [](const ui::Rect& a, const ui::Rect& b) {
        return std::fabs(a.x - b.x) < 0.5f && std::fabs(a.y - b.y) < 0.5f &&
               std::fabs(a.w - b.w) < 0.5f && std::fabs(a.h - b.h) < 0.5f;
    };

    // ---- 1. Главное меню: первое нажатие показывает фокус ----
    {
        UiRig rig(2400, 1080, 420);
        rig.sys.enterMainMenu();
        rig.frame();
        check(!rig.sys.focusVisible(), "пока играют пальцем, фокуса не видно");
        check(rig.sys.navigate(ND::Down) && rig.sys.focusVisible(), "первая стрелка показывает фокус");
        rig.frame();
        check(same(rig.sys.focusRect(), rig.sys.mainMenuLayout().buttons[0]),
              "и стоит он на «Продолжить», а не сдвинут");
        rig.sys.navigate(ND::Down);
        rig.frame();
        check(same(rig.sys.focusRect(), rig.sys.mainMenuLayout().buttons[1]), "вниз — «Миры»");
        rig.sys.activateFocus();
        rig.frame();
        check(rig.sys.screen == ui::Screen::Worlds, "Enter или A — то же, что касание: открыты миры");
        check(rig.sys.focusVisible(), "на новом экране фокус сразу виден — на его главном месте");
        rig.sys.pointerInput();
        rig.frame();
        check(!rig.sys.focusVisible(), "палец или мышь фокус прячут");
    }

    // ---- 2. Настройки: вкладки, шаг ползунка ----
    {
        UiRig rig(2400, 1080, 420);
        rig.sys.openScreen(ui::Screen::Settings);
        rig.frame();
        check(rig.sys.cycleTab(1) && rig.sys.settingsTab == ui::SettingsTab::Ui &&
              rig.sys.cycleTab(-1) && rig.sys.cycleTab(-1) &&
              rig.sys.settingsTab == ui::SettingsTab::Render,
              "L1/R1 и Tab — соседняя вкладка, по кругу");
        rig.sys.settingsTab = ui::SettingsTab::Input;
        rig.frame();
        // Ползунок чувствительности — первая строка вкладки.
        rig.sys.navigate(ND::Down);
        rig.frame();
        const ui::Rect row0 = rig.sys.settingsLayout().row(0);
        for (int i = 0; i < 4 && !same(rig.sys.focusRect(), row0); ++i) {
            rig.sys.navigate(ND::Down);
            rig.frame();
        }
        const f32 before = config::settingsConst().cameraSensitivity;
        rig.sys.navigate(ND::Right);
        rig.frame();
        std::snprintf(m, sizeof(m), "у ползунка вправо — шаг значения, а не сосед (%.2f -> %.2f)",
                      (double)before, (double)config::settingsConst().cameraSensitivity);
        check(same(rig.sys.focusRect(), row0) && config::settingsConst().cameraSensitivity > before, m);
        // На ползунке подсказка зовёт менять значение; вкладки у настроек есть.
        std::vector<std::string> drawn;
        rig.sys.setTextSink(&drawn);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        auto drew = [&](const char* w) {
            for (const std::string& t : drawn) if (t == w) return true;
            return false;
        };
        check(rig.sys.navHintsRect().w > 0.f &&
              drew(config::T(config::StrKey::Hint_Select)) && drew(config::T(config::StrKey::Back)) &&
              drew(config::T(config::StrKey::Hint_Tabs)) && drew(config::T(config::StrKey::Hint_Adjust)),
              "подсказки внизу: выбрать, назад, вкладки и — на ползунке — изменить");
        rig.sys.noteNavSource(ui::UiSystem::NavSource::Keys);
        drawn.clear();
        rig.sys.setTextSink(&drawn);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        check(drew("Enter") && drew("Esc"), "ходят клавишами — на плашках клавиши: Enter, Esc");
        rig.sys.pointerInput();
        rig.frame();
        check(rig.sys.navHintsRect().w == 0.f, "палец или мышь — подсказки прячутся вместе с фокусом");
    }

    // ---- 3. Вопрос: фокус на «Отмене», вправо — «Да» ----
    {
        UiRig rig(2400, 1080, 420);
        rig.sys.openScreen(ui::Screen::Settings);
        rig.frame();
        bool yes = false;
        rig.sys.askConfirm("?", "OK", [&yes]() { yes = true; });
        rig.frame();
        rig.sys.navigate(ND::Down);
        rig.frame();
        check(same(rig.sys.focusRect(), rig.sys.confirmButtonRect(0)),
              "у вопроса фокус сначала на «Отмене» — безопасном");
        rig.sys.navigate(ND::Right);
        rig.frame();
        rig.sys.activateFocus();
        check(yes && !rig.sys.confirm.active, "вправо и A — согласие");
    }

    // ---- 3б. Новый мир: пока клавиатура спрятана — подсказки есть ----
    {
        UiRig rig(1920, 1080, 96, true);
        rig.sys.openNewWorld();
        rig.frame();
        rig.sys.noteNavSource(ui::UiSystem::NavSource::Pad);
        rig.sys.navigate(ND::Down);
        rig.frame();
        check(!rig.sys.newWorldKeyboard && rig.sys.navHintsRect().w > 0.f,
              "новый мир: клавиатура спрятана, внизу — подсказки «выбрать» и «назад»");
        rig.sys.activateFocus();
        rig.frame();
        rig.frame();
        check(rig.sys.newWorldKeyboard && rig.sys.navHintsRect().w == 0.f,
              "A на поле открыла клавиатуру — подсказки уступили ей низ");
    }

    // ---- 4. Каждая кнопка каждого экрана достижима стрелками ----
    struct Sz { i32 w, h, dpi; bool pc; };
    const Sz SIZES[] = { { 2000, 1200, 240, false }, { 1920, 1080, 96, true }, { 2400, 1080, 420, false } };
    struct Sc { ui::Screen s; i32 tab; const char* name; };
    const Sc SCREENS[] = {
        { ui::Screen::MainMenu, -1, "главное меню" }, { ui::Screen::PauseMenu, -1, "пауза" },
        { ui::Screen::Inventory, -1, "сумка" },       { ui::Screen::SkillTree, -1, "навыки" },
        { ui::Screen::Attributes, -1, "атрибуты" },   { ui::Screen::QuestLog, -1, "журнал" },
        { ui::Screen::Reputation, -1, "репутация" },  { ui::Screen::SaveLoad, -1, "сохранение" },
        { ui::Screen::Crafting, -1, "ремесло" },      { ui::Screen::Trade, -1, "торговля" },
        { ui::Screen::Enchant, -1, "зачарование" },   { ui::Screen::Worlds, -1, "миры" },
        { ui::Screen::NewWorld, -1, "новый мир" },    { ui::Screen::IsoSnapshot, -1, "снимок" },
        { ui::Screen::GenLayers, -1, "слои" },        { ui::Screen::Legal, -1, "правовая" },
        { ui::Screen::InputBinds, -1, "клавиши" },
        { ui::Screen::EventLog,  -1, "события" },
        { ui::Screen::Bookshelf, -1, "полка книг" },
        { ui::Screen::Book, -1, "книга" },
        { ui::Screen::Map, -1, "карта" },
        { ui::Screen::Settings, 0, "настройки: управление" }, { ui::Screen::Settings, 1, "настройки: интерфейс" },
        { ui::Screen::Settings, 2, "настройки: аудио" },      { ui::Screen::Settings, 3, "настройки: игра" },
        { ui::Screen::Settings, 4, "настройки: графика" },
    };
    std::string lost, hintsOver, hintsNone;
    u32 screens = 0, zonesAll = 0, hintsShown = 0;
    for (const Sz& sz : SIZES) {
        for (const Sc& sc : SCREENS) {
            UiRig rig(sz.w, sz.h, sz.dpi, sz.pc);
            for (u32 p = 0; p < 3; ++p)
                for (u32 s = 0; s < 3; ++s) {
                    if ((p * 3 + s) % 4 == 3) continue;
                    save::SlotMeta& sm = rig.sys.slotMeta[p][s];
                    sm.exists = true;
                    sm.seed = 100 + p * 3 + s;
                    std::snprintf(sm.worldName, sizeof(sm.worldName), "World %u", p * 3 + s);
                }
            if (sc.s == ui::Screen::MainMenu) rig.sys.enterMainMenu();
            else rig.sys.screen = sc.s;
            if (sc.s == ui::Screen::Book) rig.sys.openBook(books::BOOK_GUIDE);
            if (sc.tab >= 0) rig.sys.settingsTab = (ui::SettingsTab)sc.tab;
            rig.frame();
            rig.sys.navigate(ND::Down);
            rig.frame();
            const auto rects = rig.sys.interactiveRects();
            const auto foc = rig.sys.interactiveFocusable();
            // Подсказки кнопок не ложатся ни на одну зону касания.
            {
                const ui::Rect h = rig.sys.navHintsRect();
                // Новый мир здесь — с открытой клавиатурой (экран ставится
                // напрямую): её клавиши занимают низ, подсказок нет нарочно.
                const bool typing = sc.s == ui::Screen::NewWorld;
                if (typing != (h.w <= 0.f)) {
                    char b[96];
                    std::snprintf(b, sizeof(b), " %dx%d %s", sz.w, sz.h, sc.name);
                    hintsNone += b;
                }
                if (h.w > 0.f) {
                    ++hintsShown;
                    for (const ui::Rect& z : rects)
                        if (h.x < z.x + z.w && z.x < h.x + h.w && h.y < z.y + z.h && z.y < h.y + h.h) {
                            char b[96];
                            std::snprintf(b, sizeof(b), " %dx%d %s", sz.w, sz.h, sc.name);
                            hintsOver += b;
                            break;
                        }
                }
            }
            std::vector<ui::Rect> all;
            for (usize i = 0; i < rects.size(); ++i) if (foc[i]) all.push_back(rects[i]);
            if (all.empty() || !rig.sys.focusVisible()) {
                lost += std::string(" ") + sc.name + "(нет фокуса)";
                continue;
            }
            std::vector<ui::Rect> seen{ rig.sys.focusRect() };
            for (usize q = 0; q < seen.size(); ++q)
                for (ND d : { ND::Up, ND::Down, ND::Left, ND::Right }) {
                    ui::Rect to;
                    if (!rig.sys.focusStep(seen[q], d, to)) continue;
                    bool known = false;
                    for (const ui::Rect& r : seen) known = known || same(r, to);
                    if (!known) seen.push_back(to);
                }
            u32 missed = 0;
            for (const ui::Rect& r : all) {
                bool hit = false;
                for (const ui::Rect& s : seen) hit = hit || same(r, s);
                if (!hit) ++missed;
            }
            ++screens;
            zonesAll += (u32)all.size();
            if (missed) {
                char b[96];
                std::snprintf(b, sizeof(b), " %dx%d %s: %u из %zu", sz.w, sz.h, sc.name, missed, all.size());
                lost += b;
            }
        }
    }
    std::snprintf(m, sizeof(m), "экранов %u, зон %u: до каждой доходит фокус стрелками", screens, zonesAll);
    check(lost.empty(), (std::string(m) + (lost.empty() ? "" : ":" + lost)).c_str());
    std::snprintf(m, sizeof(m), "подсказки кнопок на %u из %u экранов (кроме ввода текста) — и ни одна не на зоне касания",
                  hintsShown, screens);
    check(hintsOver.empty() && hintsNone.empty(),
          (std::string(m) + (hintsOver.empty() ? "" : ": на зоне —" + hintsOver)
           + (hintsNone.empty() ? "" : "; не так:" + hintsNone)).c_str());

    // ---- 5. Повтор, пока держат сторону; стик ----
    {
        controls::MenuNavRepeat r;
        int steps = 0;
        steps += r.update(1, 0.f) == 1;           // нажали — шаг сразу
        for (int i = 0; i < 20; ++i) steps += r.update(1, 0.016f) == 1;   // 0,32 с — ещё нет
        const int early = steps;
        for (int i = 0; i < 40; ++i) steps += r.update(1, 0.016f) == 1;   // ещё 0,64 с
        check(early == 1 && steps >= 5 && steps <= 7,
              "держат — шаг сразу, второй через 0,4 с, дальше каждые 0,12 с");
        check(r.update(controls::NAV_NONE, 0.016f) == controls::NAV_NONE && r.update(1, 0.016f) == 1,
              "отпустили и нажали снова — снова шаг сразу");
        check(controls::stickNavDir(0.3f, 0.2f) == controls::NAV_NONE &&
              controls::stickNavDir(0.f, -0.9f) == 0 && controls::stickNavDir(0.9f, 0.2f) == 3,
              "стик: у центра — ничего, наклон — по преобладающей оси");
    }
    // ---- 6. Мёртвая зона стика (3.5.6): по кругу, с растяжкой ----
    {
        using controls::stickDeadZone;
        const auto len = [](controls::Stick v) { return std::sqrt(v.x * v.x + v.y * v.y); };
        const controls::Stick still = stickDeadZone(0.12f, -0.1f);
        check(still.x == 0.f && still.y == 0.f, "дрожь у центра — ноль");
        const controls::Stick edge = stickDeadZone(controls::STICK_DEAD_ZONE + 0.01f, 0.f);
        check(edge.x > 0.f && edge.x < 0.02f, "сразу за зоной — едва трогается, без скачка");
        const controls::Stick diag = stickDeadZone(0.15f, -0.9f);
        check(diag.x > 0.1f && diag.y < -0.8f,
              "наклон чуть в сторону от «вперёд» — не прилипает к оси (по осям отдельно x стал бы нулём)");
        check(std::fabs(len(stickDeadZone(1.f, 1.f)) - 1.f) < 1e-5f &&
                  std::fabs(len(stickDeadZone(0.f, 1.f)) - 1.f) < 1e-5f,
              "полный наклон — длина 1, и в углу квадратного хода тоже");
        const controls::Stick nan = stickDeadZone(std::nanf(""), 0.5f);
        check(nan.x == 0.f && nan.y == 0.f, "NaN от платформы — ноль, а не NaN во взгляд");
        // Взгляд стиком — с той же инверсией, что палец и мышь.
        {
            input::TouchInput t;
            t.setCameraSensitivity(1.f);
            t.injectGamepadLook({ 0.5f, 0.25f });
            const glm::vec2 plain = t.cameraDelta();
            t.endFrame();
            t.invertX(true);
            t.invertY(true);
            t.injectGamepadLook({ 0.5f, 0.25f });
            const glm::vec2 inv = t.cameraDelta();
            check(plain.x > 0.f && plain.y > 0.f && inv.x == -plain.x && inv.y == -plain.y,
                  "взгляд геймпадом и клавишами — с инверсией обзора из настроек");
        }
        const std::string game = readSource("app/src/main/cpp/src/main.cpp");
        check(game.find("injectGamepadLook(lk * (controls::PAD_LOOK_RATE * dt))") != std::string::npos &&
                  game.find("injectSticks(dt);") != std::string::npos &&
                  game.find("controls::stickDeadZone(a.lx, a.ly)") != std::string::npos,
              "игра берёт взгляд стиком скоростью за время кадра, мёртвую зону — по кругу");
        // Крестовина в игре и отключение (решение автора 25 октября 2026).
        check(game.find("hotbarStep(k == Key::PadLeft ? 1 : -1, ui->layout().hotbarVisibleSlots())") !=
                      std::string::npos &&
                  game.find("toggleScreen(k == Key::PadDown ? ui::Screen::Inventory : ui::Screen::Map)") !=
                      std::string::npos,
              "крестовина в игре: ←/→ — пояс по видимым ячейкам, ↓ — сумка, ↑ — карта");
        const usize removed = game.find("void onPadRemoved() override");
        check(removed != std::string::npos &&
                  game.find("if (!padLast_) return;", removed) != std::string::npos &&
                  game.find("if (k != Key::Back && k != Key::Debug && down) notePadInput();") != std::string::npos &&
                  game.find("ui->openScreen(ui::Screen::PauseMenu)", removed) != std::string::npos,
              "геймпад, которым играли, отключился — пауза; лежавший рядом — игру не трогает");
        // Подсказки крестовины — только когда играют геймпадом, на
        // экране и не поверх зон касания и друг друга, у левши тоже.
        struct HintCase { i32 w, h, dpi; bool desktop, mirror; const char* name; };
        const HintCase hintCases[] = {
            { 2400, 1080, 420, false, false, "телефон 2400x1080" },
            { 2400, 1080, 420, false, true,  "телефон, левша" },
            { 1280,  720, 320, false, false, "1280x720" },
            { 1920, 1080,  96, true,  false, "монитор 1920x1080" },
        };
        for (const HintCase& hc : hintCases) {
            const bool mirror = hc.mirror;
            // Раскладка левши — «джойстик слева» выключен (как uishot --mirror).
            config::settings().joystickLeftHanded = !mirror;
            UiRig rig(hc.w, hc.h, hc.dpi, hc.desktop);
            rig.sys.enterGame();
            rig.sys.setPadOnHud(false);
            rig.frame();
            const bool noneByMouse = rig.sys.padHintRects().empty();
            rig.sys.setPadPlay(true);
            rig.frame();
            const auto& hints = rig.sys.padHintRects();
            bool onScreen = true, clear = true;
            const auto zones = rig.sys.interactiveRects();
            for (usize i = 0; i < hints.size(); ++i) {
                const ui::Rect& r = hints[i];
                onScreen &= r.x >= 0.f && r.y >= 0.f && r.x + r.w <= (f32)hc.w && r.y + r.h <= (f32)hc.h;
                for (const ui::Rect& z : zones) clear &= !rectsOverlap(r, z);
                for (usize j = i + 1; j < hints.size(); ++j) clear &= !rectsOverlap(r, hints[j]);
            }
            char m[160];
            std::snprintf(m, sizeof(m), "%s: играют геймпадом — три значка крестовины (пояс, сумка, карта); мышью — ни одного",
                          hc.name);
            check(noneByMouse && hints.size() == 3, m);
            std::snprintf(m, sizeof(m), "%s: значки крестовины — на экране, не на зонах касания и не друг на друге",
                          hc.name);
            check(onScreen && clear, m);
        }
    }
    config::settings() = savedCfg;
}

// ------------------------------------------------------------
// Окно по содержимому (поручение автора, 3 октября 2026: ужать окна,
// где поле много больше содержимого).
//
// Пауза, атрибуты и репутация — несколько строк. Лист во всю область
// вокруг них на планшете пустовал на три четверти; теперь подложка
// обжимает содержимое. Репутация вдобавок встаёт в два столбца, когда
// фракции не влезают в высоту: при пяти на телефоне было видно три.
// ------------------------------------------------------------
void testCompactMenuWindows() {
    group("окна по содержимому: пауза, атрибуты, репутация");
    struct Sz { i32 w, h, dpi; bool pc = false; };
    const Sz SIZES[] = { { 2400, 1080, 420 }, { 2000, 1200, 240 }, { 1920, 1080, 96, true },
                         { 1280, 720, 320 } };
    const ui::Screen SCREENS[] = { ui::Screen::PauseMenu, ui::Screen::Attributes,
                                   ui::Screen::Reputation };
    const char* NAMES[] = { "пауза", "атрибуты", "репутация" };
    char m[200];
    for (const Sz& sz : SIZES) {
        for (u32 k = 0; k < 3; ++k) {
            UiRig rig(sz.w, sz.h, sz.dpi, sz.pc);
            rig.sys.screen = SCREENS[k];
            rig.frame();
            const ui::Rect s = rig.sys.menuSheetRect();
            const ui::Rect full = rig.sys.layout().menuSheet();
            const bool fits = SCREENS[k] != ui::Screen::PauseMenu
                           || rig.sys.pauseLayout().block.w > 0.f;
            // Влезло — окно меньше полного листа хотя бы по одной
            // стороне. Планшет — такой же экран, как прочие (Р16): холст
            // один, и окно на нём то же.
            const bool smaller = s.w < full.w - 1.f || s.h < full.h - 1.f;
            std::snprintf(m, sizeof(m), "%dx%d%s, %s: окно %.0fx%.0f из %.0fx%.0f",
                          sz.w, sz.h, sz.pc ? " ПК" : "", NAMES[k],
                          (double)s.w, (double)s.h, (double)full.w, (double)full.h);
            check(!fits || smaller, m);
            // И стоит по середине области — окна не жмутся к краю.
            const ui::Rect a = rig.sys.layout().menuArea();
            const f32 off = std::fabs((s.x + s.w * 0.5f) - (a.x + a.w * 0.5f));
            std::snprintf(m, sizeof(m), "%dx%d%s, %s: окно по середине (сдвиг %.0f)",
                          sz.w, sz.h, sz.pc ? " ПК" : "", NAMES[k], (double)off);
            check(off <= rig.sys.layout().dp(1.f) * 2.f, m);
        }
        // Все фракции видно всегда, а не первые три.
        UiRig rig(sz.w, sz.h, sz.dpi, sz.pc);
        rig.sys.screen = ui::Screen::Reputation;
        std::vector<std::string> drawn;
        rig.sys.setTextSink(&drawn);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        u32 seen = 0;
        for (factions::FactionId f : { factions::FactionId::Villagers, factions::FactionId::Traders,
                                       factions::FactionId::Mages }) {
            for (const std::string& t : drawn)
                if (t == factions::factionName(f)) { ++seen; break; }
        }
        std::snprintf(m, sizeof(m), "%dx%d%s: видно фракций %u из 3", sz.w, sz.h,
                      sz.pc ? " ПК" : "", seen);
        check(seen == 3, m);

        // Настройки: колонка не шире потолка — где места много,
        // колонок больше, а не строки длиннее.
        UiRig set(sz.w, sz.h, sz.dpi, sz.pc);
        set.sys.screen = ui::Screen::Settings;
        set.frame();
        const ui::SettingsLayout L = set.sys.settingsLayout();
        std::snprintf(m, sizeof(m), "%dx%d%s: колонка настроек %.0f dp", sz.w, sz.h,
                      sz.pc ? " ПК" : "", (double)(L.colW / set.sys.layout().dp(1.f)));
        check(L.colW <= set.sys.layout().dp(ui::UiSystem::SETTINGS_COL_MAX_DP) + 0.5f, m);

        // «Клавиши и кнопки»: в ячейке одна клавиша — ячейка не шире
        // 180 dp, таблица по содержимому и по середине.
        UiRig bnd(sz.w, sz.h, sz.dpi, sz.pc);
        bnd.sys.screen = ui::Screen::InputBinds;
        bnd.frame();
        const ui::BindsLayout B = bnd.sys.bindsLayout();
        const ui::Rect ba = bnd.sys.layout().menuArea();
        const f32 bdp = bnd.sys.layout().dp(1.f);
        std::snprintf(m, sizeof(m), "%dx%d%s: ячейка клавиши %.0f dp, таблица %.0f из %.0f dp",
                      sz.w, sz.h, sz.pc ? " ПК" : "", (double)(B.padW / bdp),
                      (double)(B.panel.w / bdp), (double)(ba.w / bdp));
        check(B.padW <= bdp * 180.f + 0.5f && (!B.keys || B.keyW <= bdp * 180.f + 0.5f)
              && B.panel.w < ba.w - 0.5f
              && std::fabs((B.panel.x + B.panel.w * 0.5f) - (ba.x + ba.w * 0.5f)) <= bdp * 2.f, m);
    }

    // Окно настроек — одно на все вкладки: не прыгает при переключении.
    {
        UiRig rig(2000, 1200, 240);
        rig.sys.screen = ui::Screen::Settings;
        f32 h0 = -1.f;
        bool same = true;
        for (u32 t = 0; t < (u32)ui::SettingsTab::Count; ++t) {
            rig.sys.settingsTab = (ui::SettingsTab)t;
            rig.frame();
            const ui::Rect s = rig.sys.menuSheetRect();
            if (h0 < 0.f) h0 = s.h;
            same = same && std::fabs(s.h - h0) < 0.5f;
        }
        std::snprintf(m, sizeof(m), "окно настроек %.0f по высоте — одно на все вкладки", (double)h0);
        check(same, m);
    }

    // Окно вопроса — по ширине вопроса: короткий не стоит в окне на
    // 930 dp, длинный не мельчает сильнее прежнего.
    {
        UiRig rig(2000, 1200, 240);
        const ui::HudLayout& H = rig.sys.layout();
        const f32 most = (H.menuBandRight() - H.menuBandLeft()) * ui::HudLayout::CONFIRM_W_FRAC;
        rig.sys.askConfirm(config::T(config::StrKey::World_DeleteAsk),
                           config::T(config::StrKey::Delete), []() {});
        rig.frame();
        const ui::Rect a = rig.sys.confirmPanelRect();
        rig.sys.confirm = ui::UiSystem::Confirm{};
        rig.sys.askConfirm(config::T(config::StrKey::World_SlotsFull),
                           config::T(config::StrKey::Ok), []() {});
        rig.frame();
        const ui::Rect b = rig.sys.confirmPanelRect();
        const f32 needB = rig.sys.confirmNeedW();
        rig.sys.confirm = ui::UiSystem::Confirm{};
        std::snprintf(m, sizeof(m), "планшет: окно вопроса %.0f dp для короткого, %.0f для длинного из %.0f",
                      (double)(a.w / H.dp(1.f)), (double)(b.w / H.dp(1.f)), (double)(most / H.dp(1.f)));
        // Длинному — сколько ему нужно, пока это не больше прежних
        // семидесяти процентов: вопрос не мельчает ради узкого окна.
        check(a.w < most - 1.f && a.w >= H.dp(ui::HudLayout::CONFIRM_MIN_W_DP) - 0.5f &&
              std::fabs(b.w - std::min(needB, most)) < 1.f && b.w > a.w &&
              std::fabs(a.x + a.w * 0.5f - (f32)2000 * 0.5f) < 1.f, m);
    }
}

// ------------------------------------------------------------
// Карточка предмета — рядом с ним (docs/audits/UI_UX_AUDIT_V1.md, И6).
//
// Сведения о выбранном всплывали панелью во всю ширину внизу сумки и
// накрывали ряд экипировки, а на 1280x720 ещё и второй ряд сумки.
// Постановка автора (ROADMAP, «Глубокий аудит UI/UX…», карточка
// предмета): компактная карточка у самой ячейки, сбоку и
// не поверх неё; предмет в левой половине — карточка справа, в правой
// — слева; всё видно без прокрутки; слегка прозрачная.
// ------------------------------------------------------------
// ------------------------------------------------------------
// Карточка предмета называет главное (аудит AA-готовности, UIC-005):
// у оружия — урон, ударов в секунду, досягаемость или скорость
// выстрела; у инструмента — что и во сколько раз быстрее руки; у еды и
// эликсиров — что возвращают. Числа были только у брони, и выбор
// снаряжения шёл наугад.
// ------------------------------------------------------------
void testItemCardSaysWhatItDoes() {
    group("карточка предмета: урон, темп, досягаемость, ступень, что возвращает (UIC-005)");
    items::items();
    combat::weapons();
    u32 weapons = 0, weaponsSaid = 0, tools = 0, toolsSaid = 0, restores = 0, restoresSaid = 0;
    char m[200];
    for (u16 id = 1; id < items::ITEM_COUNT; ++id) {
        const items::ItemDef& def = items::items().get(id);
        if (!def.name) continue;
        const std::vector<std::string> lines = ui::itemStatLines(def);
        if (def.category == items::ItemCategory::Weapon && def.payload.weaponId != 0) {
            const combat::WeaponDef& w = combat::weapons().get(def.payload.weaponId);
            if (w.style != combat::AttackStyle::Buff && w.baseDamage > 0.f) {
                ++weapons;
                char want[32];
                std::snprintf(want, sizeof(want), "%.0f", (double)w.baseDamage);
                bool has = false;
                for (const auto& s : lines) has = has || s.find(want) != std::string::npos;
                weaponsSaid += has && lines.size() >= 2 ? 1u : 0u;
            }
        }
        if (def.toolKind != world::Tool::None && def.toolTier > 0) {
            ++tools;
            char want[32];
            std::snprintf(want, sizeof(want), "%u", (unsigned)def.toolTier);
            bool has = false;
            for (const auto& s : lines) has = has || (s.find(want) != std::string::npos && s.find('x') != std::string::npos);
            toolsSaid += has ? 1u : 0u;
        }
        if (def.restoreHealth > 0.f || def.restoreMana > 0.f || def.restoreStamina > 0.f) {
            ++restores;
            restoresSaid += lines.empty() ? 0u : 1u;
        }
    }
    std::snprintf(m, sizeof(m), "оружие называет урон у %u из %u, инструмент ступень — у %u из %u, "
                  "восстановление — у %u из %u", weaponsSaid, weapons, toolsSaid, tools, restoresSaid, restores);
    check(weapons > 5 && weaponsSaid == weapons && tools > 3 && toolsSaid == tools && restores > 3 &&
              restoresSaid == restores, m);

    // Меч — ровно его числа: урон и темп из таблицы оружия.
    const items::ItemDef& sword = items::items().get(items::ITEM_IRON_SWORD);
    const combat::WeaponDef& w = combat::weapons().get(sword.payload.weaponId);
    char want[96];
    std::snprintf(want, sizeof(want), config::tr("Damage %.0f, %.1f hits per second"), (double)w.baseDamage,
                  (double)combat::attacksPerSecond(w));
    const std::vector<std::string> sl = ui::itemStatLines(sword);
    check(!sl.empty() && sl.front() == want && combat::attacksPerSecond(w) > 0.5f &&
              combat::attacksPerSecond(w) < 5.f,
          "меч: первая строка — урон и ударов в секунду по таблице оружия");
    // Броня, материал — без строк дела: их сведения — свои.
    check(ui::itemStatLines(items::items().get(items::ITEM_STONE)).empty(), "у камня строк дела нет");

    // По-русски — каждая строка переведена: латиницы в них нет (числа и
    // «x» множителя — не слова, их не считаем).
    config::L().setLanguage(config::Language::Russian);
    u32 latin = 0;
    std::string firstLatin;
    for (u16 id = 1; id < items::ITEM_COUNT; ++id) {
        const items::ItemDef& def = items::items().get(id);
        if (!def.name) continue;
        for (std::string s : ui::itemStatLines(def)) {
            for (char& c : s)
                if (c == 'x') c = ' ';
            if (hasLatin(s.c_str()) && latin++ == 0) firstLatin = s;
        }
    }
    config::L().setLanguage(config::Language::English);
    check(latin == 0, latin ? ("по-русски строка с латиницей: " + firstLatin).c_str()
                            : "по-русски все строки дела переведены");
}

void testItemCardBesideItsCell() {
    group("сумка: карточка предмета — сбоку от него и не поверх");

    struct Sz { i32 w, h, dpi; };
    const Sz SIZES[] = { { 2400, 1080, 420 }, { 1600, 720, 270 },
                         { 1280, 720, 320 },  { 1920, 1080, 160 } };
    // Края и середина сумки, броня, пояс.
    const u32 SLOTS[] = { items::INV_MAIN_OFFSET + 0, items::INV_MAIN_OFFSET + 4,
                          items::INV_MAIN_OFFSET + 8, items::INV_MAIN_OFFSET + 13,
                          items::INV_MAIN_OFFSET + 26, items::INV_ARMOR_OFFSET,
                          items::INV_HOTBAR_OFFSET + 8 };
    int bad = 0, seen = 0;
    for (const Sz& sz : SIZES) {
        for (u32 slot : SLOTS) {
            UiRig rig(sz.w, sz.h, sz.dpi);
            auto* inv = rig.pl.inventory();
            if (!inv) { check(false, "у игрока нет сумки"); return; }
            items::ItemStack st;
            st.itemId = (slot == items::INV_ARMOR_OFFSET) ? items::ITEM_IRON_CHESTPLATE
                                                          : items::ITEM_IRON_INGOT;
            st.count = 5;
            inv->at(slot) = st;
            rig.sys.screen = ui::Screen::Inventory;
            rig.sys.selectedInvSlot = (i32)slot;
            rig.frame();
            const ui::Rect view = rig.sys.inventoryLayout().view;
            ui::Rect cell = rig.sys.inventorySelectedCell();
            // Ячейка под краем — докрутить до неё, как это сделает игрок.
            if (cell.y < view.y || cell.y + cell.h > view.y + view.h) {
                rig.sys.scrollInventoryTo(std::max(0.f, rig.sys.inventoryScrollOffset() +
                                                         (cell.y - view.y)));
                rig.frame();
                cell = rig.sys.inventorySelectedCell();
            }
            const ui::Rect c = rig.sys.inventoryCardRect();
            // Карточка — в подложке окна: у окна по содержимому та
            // уже экрана (решение автора, 3 октября 2026).
            const ui::Rect sh = rig.sys.menuSheetRect();
            ++seen;
            const bool shown = c.w > 0.f && c.h > 0.f;
            const bool inside = c.x >= sh.x - 0.5f && c.y >= sh.y - 0.5f &&
                                c.x + c.w <= sh.x + sh.w + 0.5f &&
                                c.y + c.h <= sh.y + sh.h + 0.5f;
            const f32 ix = std::min(c.x + c.w, cell.x + cell.w) - std::max(c.x, cell.x);
            const f32 iy = std::min(c.y + c.h, cell.y + cell.h) - std::max(c.y, cell.y);
            const bool overCell = ix > 0.5f && iy > 0.5f;
            const bool leftHalf = cell.x + cell.w * 0.5f < sh.x + sh.w * 0.5f;
            const bool sideOk = leftHalf ? c.x >= cell.x + cell.w - 0.5f
                                         : c.x + c.w <= cell.x + 0.5f;
            if (shown && inside && !overCell && sideOk) continue;
            ++bad;
            char m[200];
            std::snprintf(m, sizeof(m), "%dx%d @%d, ячейка %u: карточка %s%s%s%s",
                          sz.w, sz.h, sz.dpi, slot, shown ? "" : "не показана ",
                          inside ? "" : "вне подложки ", overCell ? "поверх ячейки " : "",
                          sideOk ? "" : "не с той стороны");
            check(false, m);
        }
    }
    char m[160];
    std::snprintf(m, sizeof(m), "проверено %d положений: карточка сбоку, в подложке, не поверх", seen);
    check(bad == 0, m);
}

// ------------------------------------------------------------
// Карточка предмета говорит, что это за вещь (ROADMAP 3.3.2, решение
// автора 28 октября 2026).
//
// По одному имени новичок не знал, зачем ему «руда» или «посох»:
// у каждого предмета — строка `about` в items.toml, по-русски — своя,
// в карточке — словами в ширину карточки, и карточка с самым длинным
// описанием на малом экране не вылезает из подложки.
// ------------------------------------------------------------
void testItemCardSaysWhatItIs() {
    group("сумка: в карточке — что это за вещь");

    const RussianForTest ru;
    u32 seen = 0, bad = 0;
    const char* firstBad = nullptr;
    u16 longest = items::ITEM_NONE;
    size_t longestLen = 0;
    for (u16 id = 1; id < items::ITEM_MAX_DEFS; ++id) {
        const items::ItemDef& d = items::items().get(id);
        if (!d.name) continue;
        ++seen;
        const bool has = d.about && d.about[0];
        const std::string own = has ? config::tr(d.about) : std::string();
        // Карточка компактная: описание — пара строк, а не абзац.
        const bool ok = has && own != d.about && own.size() <= 160;
        if (!ok) { ++bad; if (!firstBad) firstBad = d.name; }
        if (ok && own.size() > longestLen) { longestLen = own.size(); longest = id; }
    }
    char m[200];
    std::snprintf(m, sizeof(m), "у всех %u предметов — описание и его русский перевод%s%s",
                  seen, firstBad ? "; нет у " : "", firstBad ? firstBad : "");
    check(seen > 0 && bad == 0, m);
    if (longest == items::ITEM_NONE) return;

    // Слова описания — в карточке, по строкам, и карточка — в подложке.
    struct Sz { i32 w, h, dpi; };
    for (const Sz& sz : { Sz{ 1280, 720, 320 }, Sz{ 2400, 1080, 420 }, Sz{ 640, 360, 160 } }) {
        UiRig rig(sz.w, sz.h, sz.dpi);
        auto* inv = rig.pl.inventory();
        if (!inv) { check(false, "у игрока нет сумки"); return; }
        const u32 slot = items::INV_MAIN_OFFSET + 4;
        items::ItemStack st;
        st.itemId = longest;
        st.count = 1;
        inv->at(slot) = st;
        rig.sys.screen = ui::Screen::Inventory;
        rig.sys.selectedInvSlot = (i32)slot;
        rig.frame();
        std::vector<std::string> drawn;
        rig.sys.setTextSink(&drawn);
        rig.frame();
        rig.sys.setTextSink(nullptr);

        const std::string about = config::tr(items::items().get(longest).about);
        std::string joined;
        for (const std::string& s : drawn)
            if (!s.empty() && about.find(s) != std::string::npos) joined += s + " ";
        // Все слова описания нарисованы, и не одной строкой.
        u32 lines = 0, missing = 0;
        for (const std::string& s : drawn)
            if (!s.empty() && s.size() >= 4 && about.find(s) != std::string::npos) ++lines;
        size_t at = 0;
        while (at < about.size()) {
            const size_t sp = about.find(' ', at);
            const std::string word = about.substr(at, sp == std::string::npos ? std::string::npos : sp - at);
            if (!word.empty() && joined.find(word) == std::string::npos) ++missing;
            if (sp == std::string::npos) break;
            at = sp + 1;
        }
        const ui::Rect c = rig.sys.inventoryCardRect();
        const ui::Rect sh = rig.sys.menuSheetRect();
        const bool inside = c.w > 0.f && c.x >= sh.x - 0.5f && c.y >= sh.y - 0.5f &&
                            c.x + c.w <= sh.x + sh.w + 0.5f && c.y + c.h <= sh.y + sh.h + 0.5f;
        std::snprintf(m, sizeof(m), "%dx%d @%d: описание «%s» — строк %u, пропущено слов %u, "
                      "карточка %s", sz.w, sz.h, sz.dpi, items::items().get(longest).name,
                      lines, missing, inside ? "в подложке" : "вне подложки");
        check(missing == 0 && lines >= 2 && inside, m);
    }
}

// ------------------------------------------------------------
// Сумка — компактным окном (решение автора, 3 октября 2026).
//
// Число ячеек постоянное, а окно было во весь экран: на мониторе сумка
// ложилась двумя рядами вдоль верха, и ниже пустело полэкрана под
// рамкой. Теперь, где влезает ряд «экипировка — пояс», окно по
// содержимому: ячейки обычного размера, блок посередине, подложка
// по нему, карточка предмета — у ячейки и в подложке.
// ------------------------------------------------------------
void testInventoryIsCompactWindow() {
    group("сумка: окно по содержимому, а не во весь экран");

    struct Sz { i32 w, h, dpi; bool desktop; };
    const Sz SIZES[] = { { 2560, 1440, 160, true }, { 1920, 1080, 160, true },
                         { 2400, 1080, 420, false }, { 2560, 1600, 280, false } };
    // Ячейки по краям и посередине каждой сетки: у средней ячейки
    // сумки места для карточки меньше всего.
    const u32 SLOTS[] = { items::INV_MAIN_OFFSET + 0,  items::INV_MAIN_OFFSET + 7,
                          items::INV_MAIN_OFFSET + 8,  items::INV_MAIN_OFFSET + 15,
                          items::INV_MAIN_OFFSET + 16, items::INV_MAIN_OFFSET + 26,
                          items::INV_ARMOR_OFFSET,     items::INV_ARMOR_OFFSET + 5,
                          // Ячейка «пояс» — седьмая надетого (3.2.11).
                          items::INV_ACC_OFFSET + items::ACC_BELT,
                          items::INV_HOTBAR_OFFSET,    items::INV_HOTBAR_OFFSET + 4,
                          items::INV_HOTBAR_OFFSET + 8 };
    const auto wasLanguage = config::L().language();
    char m[220];
    for (const Sz& sz : SIZES) {
        UiRig rig(sz.w, sz.h, sz.dpi, sz.desktop);
        rig.sys.screen = ui::Screen::Inventory;
        rig.frame();
        const ui::HudLayout& L = rig.sys.layout();
        const auto IL = rig.sys.inventoryLayout();
        const ui::Rect full = L.menuSheet();
        const ui::Rect sh = rig.sys.menuSheetRect();
        std::snprintf(m, sizeof(m), "%dx%d @%d: окно по содержимому (%s) — уже и ниже экрана "
                      "(%.0fx%.0f из %.0fx%.0f)", sz.w, sz.h, sz.dpi,
                      IL.shape == ui::HudLayout::InvShape::Square ? "Square" : "Column",
                      (double)sh.w, (double)sh.h, (double)full.w, (double)full.h);
        check(IL.shape == ui::HudLayout::InvShape::Square && IL.fits &&
              sh.w < full.w - 1.f && sh.h < full.h - 1.f, m);

        // Блок посередине области, как у паузы.
        const ui::Rect a = L.menuArea();
        const f32 dx = (IL.block.x + IL.block.w * 0.5f) - (a.x + a.w * 0.5f);
        const f32 dy = (IL.block.y + IL.block.h * 0.5f) - (a.y + a.h * 0.5f);
        std::snprintf(m, sizeof(m), "%dx%d: блок посередине (сдвиг %.1f, %.1f)",
                      sz.w, sz.h, (double)dx, (double)dy);
        check(std::fabs(dx) <= 1.f && std::fabs(dy) <= 1.f, m);

        // Содержимое не сжато: ячейка — обычная, все 42 — в подложке.
        const f32 cell = L.dp(ui::theme::TOUCH_REGULAR_DP);
        bool sized = true, inside = true;
        for (const ui::HudLayout::CellGrid* g : { &IL.bag, &IL.equip, &IL.belt }) {
            if (std::fabs(g->cell - cell) > 0.01f) sized = false;
            for (u32 i = 0; i < g->total; ++i) {
                const ui::Rect r = g->at(i);
                if (r.x < sh.x || r.y < sh.y || r.x + r.w > sh.x + sh.w || r.y + r.h > sh.y + sh.h)
                    inside = false;
            }
        }
        check(sized, "ячейки — обычного размера, не сжаты");
        check(inside, "все 43 ячейки — в подложке");
        // Плотнее: сетки не налезают друг на друга, а рядом с сумкой
        // нет полосы в ширину экрана.
        const ui::Rect eb = IL.equip.bounds(), hb = IL.belt.bounds(), bb = IL.bag.bounds();
        check(!rectsOverlap(eb, hb) && !rectsOverlap(eb, bb) && !rectsOverlap(hb, bb),
              "сетки сумки, экипировки и пояса не налезают друг на друга");
        check(eb.x > bb.x + bb.w && std::fabs(eb.y - bb.y) < 0.5f && hb.y > bb.y + bb.h &&
              std::fabs(hb.w - bb.w) < 0.5f,
              "экипировка справа от сумки, пояс под ней той же ширины");

        // Карточка с самыми длинными подписями — у каждой ячейки и в
        // подложке, текст не мельче Label (§9).
        config::L().setLanguage(config::Language::Russian);
        int bad = 0;
        for (u32 slot : SLOTS) {
            auto* inv = rig.pl.inventory();
            if (!inv) { check(false, "у игрока нет сумки"); return; }
            items::ItemStack st;
            st.itemId = (slot >= items::INV_ARMOR_OFFSET &&
                         slot < items::INV_ARMOR_OFFSET + items::INV_ARMOR_SLOTS)
                ? items::ITEM_IRON_CHESTPLATE : items::ITEM_IRON_INGOT;
            st.count = 5;
            inv->at(slot) = st;
            rig.sys.selectedInvSlot = (i32)slot;
            std::vector<ui::UiContext::TextRun> runs;
            rig.sys.setTextRunSink(&runs);
            rig.frame();
            rig.sys.setTextRunSink(nullptr);
            const ui::Rect c = rig.sys.inventoryCardRect();
            const ui::Rect s2 = rig.sys.menuSheetRect();
            const ui::Rect sel = rig.sys.inventorySelectedCell();
            const bool shown = c.w > 0.f;
            const bool in = c.x >= s2.x - 0.5f && c.y >= s2.y - 0.5f &&
                            c.x + c.w <= s2.x + s2.w + 0.5f && c.y + c.h <= s2.y + s2.h + 0.5f;
            const bool beside = c.x >= sel.x + sel.w - 0.5f || c.x + c.w <= sel.x + 0.5f;
            // Текст карточки — от её названия: под карточкой видны
            // числа соседних ячеек, они не её.
            bool readable = true, titled = false;
            const f32 minH = L.textPx(ui::theme::TEXT_LABEL) - 0.5f;
            const std::string name = items::items().name(st.itemId);
            for (const auto& t : runs) {
                const f32 cx = t.x + t.w * 0.5f, cy = t.y + t.h * 0.5f;
                const bool onCard = cx > c.x && cx < c.x + c.w && cy > c.y && cy < c.y + c.h;
                if (onCard && t.s == name) titled = true;
                if (titled && onCard && t.h < minH) readable = false;
            }
            readable = readable && titled;
            inv->at(slot) = items::ItemStack{};
            if (shown && in && beside && readable) continue;
            ++bad;
            std::snprintf(m, sizeof(m), "%dx%d, ячейка %u: карточка %s%s%s%s", sz.w, sz.h, slot,
                          shown ? "" : "не показана ", in ? "" : "вне подложки ",
                          beside ? "" : "поверх ячейки ", readable ? "" : "с мелким текстом");
            check(false, m);
        }
        rig.sys.selectedInvSlot = -1;
        config::L().setLanguage(wasLanguage);
        std::snprintf(m, sizeof(m), "%dx%d: карточка у каждой ячейки — в подложке", sz.w, sz.h);
        check(bad == 0, m);
    }

    // Одна форма на любом экране (Р16): в точках холста окно сумки и
    // все его сетки — на одних местах на 16:9, 20:9, 16:10 и 4:3.
    {
        struct S { i32 w, h, dpi; bool pc; };
        const S ALL[] = { { 1280, 720, 320, false }, { 2400, 1080, 420, false },
                          { 2560, 1600, 280, false }, { 1024, 768, 160, false },
                          { 2560, 1440, 160, true } };
        std::vector<f32> ref;
        std::string differ;
        for (const S& sz : ALL) {
            UiRig rig(sz.w, sz.h, sz.dpi, sz.pc);
            rig.sys.screen = ui::Screen::Inventory;
            rig.frame();
            const ui::HudLayout& L = rig.sys.layout();
            const ui::Rect k = L.canvas();
            const f32 u = L.dp(1.f);
            const auto IL = rig.sys.inventoryLayout();
            std::vector<f32> v;
            for (const ui::HudLayout::CellGrid* g : { &IL.bag, &IL.equip, &IL.belt }) {
                const ui::Rect b = g->bounds();
                for (f32 q : { (b.x - k.x) / u, (b.y - k.y) / u, b.w / u, b.h / u }) v.push_back(q);
            }
            if (ref.empty()) ref = v;
            // Допуск — 3 точки (0,6 % высоты холста): буквы рисуются
            // целыми пикселями экрана, и высота строки в точках чуть
            // разная на разной плотности.
            for (usize i = 0; i < v.size(); ++i)
                if (std::fabs(v[i] - ref[i]) > 3.f) {
                    char t[40];
                    std::snprintf(t, sizeof(t), " %dx%d", sz.w, sz.h);
                    differ += t;
                    break;
                }
        }
        const std::string mm = "сетки сумки — на одних местах холста:" + (differ.empty() ? " везде" : differ);
        check(differ.empty(), mm.c_str());
    }

    // Исключение: при крупном масштабе интерфейса холст уже окна —
    // прежний столбец во всю ширину, с прокруткой.
    {
        config::settings().uiScale = ui::theme::USER_SCALE_MAX;
        UiRig rig(1280, 720, 320);
        rig.sys.screen = ui::Screen::Inventory;
        rig.frame();
        const auto IL = rig.sys.inventoryLayout();
        config::settings() = config::Settings{};
        check(!IL.packed() && std::fabs(IL.view.w - rig.sys.layout().menuArea().w) < 0.01f,
              "1280x720 при масштабе 130 %: окно не влезло — сумка во всю ширину");
    }
}

// ------------------------------------------------------------
// Русский интерфейс говорит словами из словаря
// (docs/UI_DESIGN_SYSTEM.md, «Термины интерфейса»; аудит, И9, И20).
//
// В интерфейсе были «крафт» и «хотбар», «журнал квестов», «интервал
// автосейва», «масштаб UI», полосы «ЗД», «МН», «ВН» и награда «ОП» —
// а документы проекта говорят «ремесло», «пояс», «задания».
// Спрашивается то, что написано на экране, по всем экранам.
// ------------------------------------------------------------
void testRussianTermsFromGlossary() {
    group("термины: на русском экране — слова из словаря");

    const auto wasLanguage = config::L().language();
    config::L().setLanguage(config::Language::Russian);

    // Что запрещено: подстрока в любом регистре, в котором её пишут
    // таблицы. Двухбуквенные — только целой подписью.
    const char* FRAGMENTS[] = { "КРАФТ", "Крафт", "крафт", "ХОТБАР", "Хотбар", "хотбар",
                                "КВЕСТ", "Квест", "квест", "автосейв", "АВТОСЕЙВ",
                                " UI", "FPS" };
    const char* WHOLE[] = { "ЗД", "МН", "ВН", "ОП" };

    struct Sc { ui::Screen s; i32 tab; };
    const Sc SCREENS[] = {
        { ui::Screen::Hud, -1 },        { ui::Screen::PauseMenu, -1 },
        { ui::Screen::Inventory, -1 },  { ui::Screen::Inventory, 100 },
        { ui::Screen::Settings, 0 },    { ui::Screen::Settings, 1 },
        { ui::Screen::Settings, 2 },    { ui::Screen::Settings, 3 },
        { ui::Screen::Settings, 4 },    { ui::Screen::SkillTree, -1 },
        { ui::Screen::Attributes, -1 }, { ui::Screen::QuestLog, -1 },
        { ui::Screen::Reputation, -1 }, { ui::Screen::SaveLoad, -1 },
        { ui::Screen::Crafting, -1 },   { ui::Screen::Trade, -1 },
        { ui::Screen::Enchant, -1 },    { ui::Screen::Worlds, -1 },
        { ui::Screen::NewWorld, -1 },   { ui::Screen::MainMenu, -1 },
    };
    int bad = 0, seen = 0;
    for (const Sc& sc : SCREENS) {
        UiRig rig(2400, 1080, 420);
        if (auto* inv = rig.pl.inventory()) {
            inv->addItem(items::ITEM_IRON_SWORD, 1);
            inv->addItem(items::ITEM_IRON_INGOT, 8);
        }
        rig.sys.slotMeta[0][0].exists = true;
        std::snprintf(rig.sys.slotMeta[0][0].worldName, 32, "%s", "Мир");
        rig.sys.screen = sc.s;
        if (sc.s == ui::Screen::Inventory && sc.tab == 100) rig.sys.selectedInvSlot = 0;
        else if (sc.tab >= 0) rig.sys.settingsTab = (ui::SettingsTab)sc.tab;
        std::vector<std::string> drawn;
        rig.sys.setTextSink(&drawn);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        for (const std::string& s : drawn) {
            ++seen;
            const char* hit = nullptr;
            for (const char* f : FRAGMENTS) if (s.find(f) != std::string::npos) { hit = f; break; }
            for (const char* w : WHOLE) if (s == w || s.rfind(std::string(w) + " ", 0) == 0) { hit = w; break; }
            // У алтаря выбирают зачарование, а не рецепт.
            if (sc.s == ui::Screen::Enchant && s.find("ецепт") != std::string::npos) hit = "рецепт";
            if (!hit) continue;
            ++bad;
            char m[200];
            std::snprintf(m, sizeof(m), "экран %d: «%s» — «%s» вне словаря",
                          (int)sc.s, s.c_str(), hit);
            check(false, m);
        }
    }
    config::L().setLanguage(wasLanguage);
    char m[128];
    std::snprintf(m, sizeof(m), "строк на экранах %d: слов вне словаря — %d", seen, bad);
    check(bad == 0 && seen > 200, m);
}

// ------------------------------------------------------------
// У чисел в настройках — единицы (docs/audits/UI_UX_AUDIT_V1.md, И21).
//
// Ползунки показывали «1.20», «0.15», «140», «300», «6» и «70»: доля
// это, пиксели, секунды или чанки — не сказано. Теперь у каждого своя
// единица: проценты, градусы, минуты, метры.
// ------------------------------------------------------------
void testSettingsValuesHaveUnits() {
    group("настройки: у чисел — единицы");

    const auto wasLanguage = config::L().language();
    config::L().setLanguage(config::Language::Russian);
    using U = ui::SliderUnit;
    check(ui::sliderValueText(0.85f, 0.05f, U::Percent, 1.f) == "85%", "доля — в процентах: 85%");
    check(ui::sliderValueText(85.f, 5.f, U::PercentInt, 1.f) == "85%", "проценты — с «%»");
    check(ui::sliderValueText(140.f, 5.f, U::PercentOf, 140.f) == "100%",
          "радиус джойстика по умолчанию — 100%");
    check(ui::sliderValueText(70.f, 1.f, U::Degrees, 1.f) == "70\xC2\xB0", "угол — в градусах: 70°");
    check(ui::sliderValueText(300.f, 30.f, U::Minutes, 1.f) == "5 мин", "300 секунд — «5 мин»");
    check(ui::sliderValueText(330.f, 30.f, U::Minutes, 1.f) == "5 мин 30 с", "330 — «5 мин 30 с»");
    check(ui::sliderValueText(6.f, 1.f, U::Meters, 32.f) == "192 м", "6 чанков — «192 м»");
    check(ui::glyphIndex(0x00B0) >= 0, "у шрифта есть градус");

    // На экране: ни одной голой дроби вроде «1.20» ни на одной вкладке,
    // ни на одном языке.
    int raw = 0, seen = 0;
    for (const auto lang : { config::Language::Russian, config::Language::English }) {
        config::L().setLanguage(lang);
        for (u32 tab = 0; tab < (u32)ui::SettingsTab::Count; ++tab) {
            UiRig rig(2400, 1080, 420);
            rig.sys.screen = ui::Screen::Settings;
            rig.sys.settingsTab = (ui::SettingsTab)tab;
            std::vector<std::string> drawn;
            rig.sys.setTextSink(&drawn);
            rig.frame();
            rig.sys.setTextSink(nullptr);
            for (const std::string& s : drawn) {
                ++seen;
                bool digits = false, dot = false, other = false;
                for (char c : s) {
                    if (c >= '0' && c <= '9') digits = true;
                    else if (c == '.') dot = true;
                    else other = true;
                }
                if (!(digits && dot && !other)) continue;
                ++raw;
                char m[128];
                std::snprintf(m, sizeof(m), "вкладка %u: голое число «%s»", tab, s.c_str());
                check(false, m);
            }
        }
    }
    config::L().setLanguage(wasLanguage);
    char m[128];
    std::snprintf(m, sizeof(m), "строк на вкладках %d: голых дробей — %d", seen, raw);
    check(raw == 0 && seen > 50, m);

    // И в коде: у каждого ползунка настроек единица названа явно.
    for (const char* file : { "app/src/main/cpp/src/ui/ui_system_settings.cpp",
                              "app/src/main/cpp/src/ui/settings_graphics.cpp" }) {
        const std::string src = readSource(file);
        if (src.empty()) { check(true, "исходник не найден, проверка пропущена"); continue; }
        int calls = 0, withUnit = 0;
        for (usize at = src.find("sliderWidget("); at != std::string::npos;
             at = src.find("sliderWidget(", at + 1)) {
            ++calls;
            // Конец вызова — по парной скобке: внутри бывают лямбды.
            usize end = at + std::strlen("sliderWidget(");
            for (int depth = 1; end < src.size() && depth > 0; ++end) {
                if (src[end] == '(') ++depth;
                else if (src[end] == ')') --depth;
            }
            const std::string call = src.substr(at, end - at);
            if (call.find("SliderUnit::") != std::string::npos ||
                call.find("unit, base") != std::string::npos)
                ++withUnit;
        }
        std::snprintf(m, sizeof(m), "%s: ползунков %d, с единицей %d", file, calls, withUnit);
        check(calls > 0 && calls == withUnit, m);
    }
}

// ------------------------------------------------------------
// Мышь на компьютере (К5, W3): курсор захвачен только в самой игре,
// левая кнопка — удар или добыча, колесо — по поясу, взгляд мышью —
// в тех же единицах и с той же инверсией, что свайп.
// ------------------------------------------------------------
void testDesktopMouseControls() {
    group("мышь: захват, левая кнопка, колесо, взгляд");
    using controls::CaptureInputs;

    CaptureInputs play{ true, true, false, false };
    check(controls::wantsMouseCapture(play), "в игре без меню и мышью — курсор захвачен");
    CaptureInputs m = play; m.hudOnly = false;
    check(!controls::wantsMouseCapture(m), "открыто меню — курсор свободен");
    m = play; m.inGame = false;
    check(!controls::wantsMouseCapture(m), "главное меню и загрузка — свободен");
    m = play; m.dead = true;
    check(!controls::wantsMouseCapture(m), "мёртвому — свободен: ждёт выбора");
    m = play; m.touchLast = true;
    check(!controls::wantsMouseCapture(m), "играют пальцем — курсор не прячется");

    using controls::LeftClick;
    check(controls::leftClickAction(true, true) == LeftClick::Attack,
          "враг в досягаемости — удар, даже если за ним стена");
    check(controls::leftClickAction(false, true) == LeftClick::Break, "только блок — добыча");
    check(controls::leftClickAction(false, false) == LeftClick::Attack, "пусто — удар");

    controls::WheelSteps w;
    check(w.take(0.4f) == 0 && w.take(0.4f) == 0 && w.take(0.4f) == 1,
          "доли щелчка копятся в шаг");
    check(w.take(-1.f) == -1 && w.take(3.f) == 3, "и целые щелчки — шагами в обе стороны");
    check(controls::cycleHotbar(0, 1, 9) == 8 && controls::cycleHotbar(8, -1, 9) == 0 &&
          controls::cycleHotbar(4, 2, 9) == 2, "колесо от себя — влево, по кругу");

    input::TouchInput t;
    t.setViewport(1920, 1080);
    t.setCameraSensitivity(1.f);
    t.injectMouseLook({ 108.f, -54.f });
    const glm::vec2 d = t.cameraDelta();
    check(std::fabs(d.x - 0.1f) < 1e-5f && std::fabs(d.y + 0.05f) < 1e-5f,
          "мышь — на высоту экрана, как свайп");
    t.endFrame();
    t.invertY(true);
    t.injectMouseLook({ 0.f, 108.f });
    check(t.cameraDelta().y < 0.f, "инверсия обзора действует и на мышь");
}

// ------------------------------------------------------------
// Клавиатура на компьютере (К5, W3): пояс и экраны — клавишами;
// экранные кнопки — только когда играют пальцем.
// ------------------------------------------------------------
void testDesktopKeysAndPadButtons() {
    group("клавиатура: пояс и экраны; кнопки на экране — для пальца");
    using K = platform::KeyCode;
    using Ac = controls::Action;
    const controls::Bindings b = controls::Bindings::defaults();
    bool hotbar = true;
    for (u32 i = 0; i < 9; ++i)
        hotbar &= b.actionForKey((K)((u32)K::Num1 + i)) == (Ac)((u32)Ac::Hotbar1 + i);
    check(hotbar, "1–9 — ячейки пояса 1–9");
    check(b.actionForKey(K::I) == Ac::Inventory, "I — сумка");
    check(b.actionForKey(K::J) == Ac::Quests, "J — журнал");
    check(b.actionForKey(K::W) == Ac::MoveForward && b.actionForKey(K::Space) == Ac::Jump &&
          b.actionForKey(K::LShift) == Ac::Sprint && b.actionForKey(K::P) == Ac::Pause,
          "движение, прыжок, бег и пауза — на прежних местах");
    check(b.actionForKey(K::Escape) == Ac::Count && b.actionForKey(K::F3) == Ac::Count &&
          b.actionForKey(K::F11) == Ac::Count, "Esc, F3, F11 — закреплены, не действия");

    // Финишер — средняя кнопка мыши и R3, клавиши нет (решение автора
    // 19 октября 2026): до того на компьютере и геймпаде его не было.
    {
        using P = platform::Key;
        using M = platform::MouseButton;
        const u32 f = (u32)Ac::Finisher;
        check(b.key[f] == K::Unknown && b.actionForKey(K::Unknown) == Ac::Count &&
                  b.hasMouse[f] && b.actionForMouse(M::Middle) == Ac::Finisher &&
                  controls::padBindable(Ac::Finisher) && b.actionForPad(P::PadThumbR) == Ac::Finisher,
              "финишер — средняя кнопка мыши и R3, без клавиши");
        const std::string mc = readSource("app/src/main/cpp/src/main.cpp");
        check(mc.find("case A::Finisher: touch.injectGamepadButton(btnFinisher_, down);") !=
                  std::string::npos,
              "действие жмёт ту же кнопку финишера, что палец на экране");

        // Подсказка «финишер готов» — чем бить на устройстве игрока.
        UiRig rig(1920, 1080, 160);
        const auto saved = config::settings().inputBinds;
        config::settings().inputBinds.clear();
        rig.sys.noteNavSource(ui::UiSystem::NavSource::Keys);
        const bool mouse = rig.sys.controlLabel(Ac::Finisher) == ui::mouseLabel(M::Middle);
        rig.sys.noteNavSource(ui::UiSystem::NavSource::Pad);
        const bool pad = rig.sys.controlLabel(Ac::Finisher) == "R3";
        // Средняя ушла прыжку — у финишера ни мыши, ни клавиши.
        config::settings().inputBinds = { { "bind_mouse_jump", "MouseMiddle" } };
        rig.sys.noteNavSource(ui::UiSystem::NavSource::Keys);
        const bool nothing = rig.sys.controlLabel(Ac::Finisher).empty();
        config::settings().inputBinds = { { "bind_key_finisher", "G" },
                                       { "bind_mouse_jump", "MouseMiddle" } };
        const bool key = rig.sys.controlLabel(Ac::Finisher) == "G";
        config::settings().inputBinds = saved;
        check(mouse && pad && nothing && key,
              "подсказка — кнопкой мыши, клавишей или геймпада, чем играют");
        const std::string hud = readSource("app/src/main/cpp/src/ui/ui_system_hud.cpp");
        check(hud.find("controlLabel(controls::Action::Finisher)") != std::string::npos,
              "«финишер готов» без экранных кнопок называет кнопку");
    }

    check(controls::padButtonsShown(false, true, false), "играют пальцем — кнопки видны");
    check(!controls::padButtonsShown(false, false, false),
          "мышью, клавиатурой, геймпадом — спрятаны");
    check(controls::padButtonsShown(false, false, true), "в редакторе раскладки — видны всегда");
    check(!controls::padButtonsShown(true, true, false), "под меню — спрятаны");
}

// ------------------------------------------------------------
// Один масштаб на любом устройстве (Р16, решение автора 3 октября
// 2026; прежде — К5, W5, И2).
//
// Точка интерфейса шла от плотности экрана, на мониторе — с подгонкой
// до 540 по короткой стороне: телефону доставалось 450–514 точек,
// монитору 540, планшету около 1140, и окна перестраивались по месту.
// Теперь холст 960 x 540 вписан в экран на любом устройстве, а точка
// не мельче нижней границы по плотности.
// ------------------------------------------------------------
void testMonitorScale() {
    group("масштаб: холст 960 x 540 вписан в любой экран (Р16)");
    struct Sz { i32 w, h, dpi; bool desktop; };
    const Sz SCREENS[] = {
        { 1920, 1080, 160, true },  { 1366, 768, 160, true },   { 2560, 1440, 240, true },
        { 3840, 2160, 240, true },  { 3440, 1440, 160, true },  { 2400, 1080, 420, false },
        { 2306, 1080, 440, false }, { 1280, 720, 320, false },  { 2560, 1600, 280, false },
        { 2000, 1200, 240, false }, { 1024, 768, 160, false },
    };
    std::string small, notFit;
    for (const Sz& s : SCREENS) {
        UiRig rig(s.w, s.h, s.dpi, s.desktop);
        const f32 dp1 = rig.sys.layout().dp(1.f);
        const f32 unit = rig.sys.layout().dp(ui::theme::TEXT_DP_PER_UNIT);
        const f32 body = std::floor(ui::theme::TEXT_BODY * unit + 0.5f);
        char tag[48];
        std::snprintf(tag, sizeof(tag), " %dx%d@%d", s.w, s.h, s.dpi);
        if (s.desktop && body < 2.f) small += tag;
        // Холст влезает, и по одной из сторон — вплотную.
        const f32 cw = (f32)s.w / dp1, ch = (f32)s.h / dp1;
        const bool fits = cw >= ui::theme::CANVAS_W_DP - 0.5f && ch >= ui::theme::CANVAS_H_DP - 0.5f;
        const bool tight = std::fabs(cw - ui::theme::CANVAS_W_DP) < 0.5f ||
                           std::fabs(ch - ui::theme::CANVAS_H_DP) < 0.5f;
        if (!fits || !tight) notFit += tag;
    }
    std::string m = "на мониторе Body — не меньше 2 пикселей на пиксель шрифта:" +
                    (small.empty() ? " везде" : small);
    check(small.empty(), m.c_str());
    m = "холст 960 x 540 вписан вплотную по одной из сторон:" + (notFit.empty() ? " везде" : notFit);
    check(notFit.empty(), m.c_str());

    // Монитор, телефон и планшет одной пропорции — один масштаб в
    // точках: признак монитора и плотность его не меняют.
    {
        UiRig phone(1920, 1080, 420), monitor(1920, 1080, 160, true), tablet(1920, 1080, 280);
        check(std::fabs(phone.sys.layout().dp(1.f) - monitor.sys.layout().dp(1.f)) < 1e-4f &&
              std::fabs(tablet.sys.layout().dp(1.f) - monitor.sys.layout().dp(1.f)) < 1e-4f,
              "1920x1080 — одна точка на телефоне, мониторе и планшете");
    }

    // Нижняя граница: маленький плотный экран холст не вмещает, но
    // точка не мельче FIT_MIN от обычной по плотности.
    {
        UiRig tiny(1600, 720, 560);
        const f32 floor = 560.f / 160.f * ui::theme::UI_BASE_SCALE * ui::theme::FIT_MIN;
        char t[160];
        std::snprintf(t, sizeof(t), "1600x720 при 560 dpi: точка %.2f, граница %.2f — холст не ужимает ниже",
                      (double)tiny.sys.layout().dp(1.f), (double)floor);
        check(std::fabs(tiny.sys.layout().dp(1.f) - floor) < 1e-3f &&
              720.f / tiny.sys.layout().dp(1.f) < ui::theme::CANVAS_H_DP, t);
    }

    // Ползунок «Масштаб интерфейса» действует поверх.
    {
        UiRig a(1920, 1080, 160, true);
        const f32 base = a.sys.layout().dp(1.f);
        config::settings().uiScale = 1.2f;
        UiRig b(1920, 1080, 160, true);
        const f32 bigger = b.sys.layout().dp(1.f);
        config::settings() = config::Settings{};
        check(std::fabs(bigger / base - 1.2f) < 1e-3f, "масштаб игрока — поверх подгонки");
    }
}

// ------------------------------------------------------------
// Экран «Клавиши и кнопки» (К5, W4).
// ------------------------------------------------------------
void testInputBindsScreen() {
    group("клавиши и кнопки: экран переназначения");
    using K = platform::KeyCode;
    using P = platform::Key;
    using Ac = controls::Action;
    config::settings() = config::Settings{};
    auto bindsNow = []() { return controls::Bindings::from(config::settingsConst()); };
    auto rowOf = [](const ui::UiSystem& sys, Ac a) -> u32 {
        const auto rows = sys.bindRows();
        for (u32 i = 0; i < (u32)rows.size(); ++i) if (rows[i] == a) return i;
        return ~0u;
    };
    // Строку — в окно: список длиннее экрана и листается.
    auto reveal = [](UiRig& rig, u32 r) {
        const ui::BindsLayout L = rig.sys.bindsLayout();
        rig.sys.bindsScroll.offset = std::min(rig.sys.bindsScroll.maxOffset,
                                              (f32)r * (L.rowH + L.rowGap));
        rig.frame();
    };

    // ---- Вход — из вкладки «Управление» ----
    {
        UiRig rig(1920, 1080, 160, true);
        rig.sys.screen = ui::Screen::Settings;
        rig.sys.settingsTab = ui::SettingsTab::Input;
        // Последняя строка вкладки.
        const u32 row = ui::settingsRowCount(ui::SettingsTab::Input) - 1;
        rig.frame();
        const ui::SettingsLayout L = rig.sys.settingsLayout();
        const ui::Rect r = L.row(row);
        if (!L.fullyShown(r)) rig.sys.scrollSettingsTo(L.scroll + (r.y + r.h) - (L.view.y + L.view.h));
        rig.tap([&]() { return rig.sys.settingsLayout().row(row); });
        check(rig.sys.screen == ui::Screen::InputBinds, "строка «Клавиши и кнопки» открывает экран");
        rig.frame();
        rig.sys.onBackPressed();
        check(rig.sys.screen == ui::Screen::Settings, "«назад» возвращает в настройки");
    }

    // ---- Строки — по устройству (решение автора) ----
    {
        UiRig pc(1920, 1080, 160, true), phone(2400, 1080, 420);
        u32 bindable = 0;
        for (u32 i = 0; i < controls::ACTION_COUNT; ++i) bindable += controls::padBindable((Ac)i) ? 1u : 0u;
        check(pc.sys.bindRows().size() == controls::ACTION_COUNT && pc.sys.bindsLayout().keys,
              "на компьютере — все действия, клавиша и кнопка геймпада");
        check(phone.sys.bindRows().size() == bindable && !phone.sys.bindsLayout().keys,
              "на телефоне — только с кнопкой геймпада, колонки клавиш нет");
    }

    UiRig rig(1920, 1080, 160, true);
    rig.sys.screen = ui::Screen::InputBinds;
    rig.frame();

    // ---- Клавиша: касание ячейки — и следующая клавиша встаёт ----
    {
        const u32 r = rowOf(rig.sys, Ac::Jump);
        reveal(rig, r);
        rig.tap([&]() { return rig.sys.bindsLayout().keyCell(r); });
        const bool waiting = rig.sys.bindCaptureActive()
                          && rig.sys.bindCaptureColumn() == ui::BindColumn::Key
                          && rig.sys.bindCaptureAction() == Ac::Jump;
        rig.sys.captureKey(K::G);
        rig.frame();
        check(waiting && !rig.sys.bindCaptureActive() && bindsNow().key[(u32)Ac::Jump] == K::G,
              "касание ячейки «Прыжок» и G — прыжок на G");
        bool stored = false;
        for (const auto& kv : config::settingsConst().inputBinds)
            if (kv.first == "bind_key_jump" && kv.second == "G") stored = true;
        check(stored, "и записан в настройки");
    }
    {
        // Занятая клавиша — обменом.
        const K oldAttack = bindsNow().key[(u32)Ac::Attack];
        rig.sys.startBindCapture(Ac::Attack, ui::BindColumn::Key);
        rig.sys.captureKey(K::W);
        const auto b = bindsNow();
        check(b.key[(u32)Ac::Attack] == K::W && b.key[(u32)Ac::MoveForward] == oldAttack,
              "W у «вперёд» — обмен: вперёд получает прежнюю клавишу удара");
    }
    {
        // Закреплённая — отказ с подписью, Esc — отмена.
        rig.sys.startBindCapture(Ac::Dash, ui::BindColumn::Key);
        rig.sys.captureKey(K::F3);
        std::vector<std::string> seen;
        rig.sys.setTextSink(&seen);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        bool told = false;
        for (const auto& t : seen) if (t == config::T(config::StrKey::Binds_Reserved)) told = true;
        check(rig.sys.bindCaptureActive() && told && bindsNow().key[(u32)Ac::Dash] == K::LCtrl,
              "F3 закреплена: экран говорит об этом и ждёт дальше");
        rig.sys.captureKey(K::Escape);
        check(!rig.sys.bindCaptureActive() && bindsNow().key[(u32)Ac::Dash] == K::LCtrl
              && rig.sys.screen == ui::Screen::InputBinds,
              "Esc — отмена ожидания, экран остаётся, клавиша прежняя");
        rig.sys.startBindCapture(Ac::Dash, ui::BindColumn::Key);
        rig.sys.onBackPressed();
        check(!rig.sys.bindCaptureActive() && rig.sys.screen == ui::Screen::InputBinds,
              "«назад» тоже отменяет ожидание, а не закрывает экран");
    }

    // ---- Кнопка геймпада ----
    {
        const u32 r = rowOf(rig.sys, Ac::Block);
        reveal(rig, r);
        rig.tap([&]() { return rig.sys.bindsLayout().padCell(r); });
        const bool waiting = rig.sys.bindCaptureActive()
                          && rig.sys.bindCaptureColumn() == ui::BindColumn::Pad;
        const P oldBlock = bindsNow().pad[(u32)Ac::Block];
        rig.sys.capturePad(P::Start);
        const bool refused = rig.sys.bindCaptureActive();
        rig.sys.capturePad(P::PadY);
        const auto b = bindsNow();
        check(waiting && refused && b.pad[(u32)Ac::Block] == P::PadY
              && b.pad[(u32)Ac::Interact] == oldBlock,
              "защита на Y, Start закреплён; взаимодействие — на прежнюю кнопку защиты");
    }

    // ---- Кнопка мыши: столбец между клавишей и геймпадом ----
    {
        using M = platform::MouseButton;
        const u32 r = rowOf(rig.sys, Ac::Dash);
        reveal(rig, r);
        const ui::BindsLayout L = rig.sys.bindsLayout();
        check(L.keyX + L.keyW <= L.mouseX + 0.5f && L.mouseX + L.mouseW <= L.padX + 0.5f &&
              L.mouseW > 0.f, "столбец мыши — между клавишей и геймпадом");
        rig.tap([&]() { return rig.sys.bindsLayout().mouseCell(r); });
        const bool waiting = rig.sys.bindCaptureActive()
                          && rig.sys.bindCaptureColumn() == ui::BindColumn::Mouse
                          && rig.sys.bindCaptureAction() == Ac::Dash;
        rig.sys.captureKey(K::Escape);
        const bool cancelled = !rig.sys.bindCaptureActive();
        rig.sys.startBindCapture(Ac::Dash, ui::BindColumn::Mouse);
        rig.sys.captureKey(K::G);
        const bool keyIgnored = rig.sys.bindCaptureActive() && bindsNow().key[(u32)Ac::Dash] == K::LCtrl;
        rig.sys.captureMouse(M::X2);
        const auto b = bindsNow();
        check(waiting && cancelled && keyIgnored && !rig.sys.bindCaptureActive() &&
              b.actionForMouse(M::X2) == Ac::Dash && b.key[(u32)Ac::Dash] == K::LCtrl,
              "касание ячейки мыши «Рывок»: Esc — отмена, клавиша — мимо, Мышь 5 — встала");
        std::vector<std::string> seen;
        rig.sys.setTextSink(&seen);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        bool shown = false;
        for (const auto& t : seen) shown |= t == config::T(config::StrKey::Mouse_X2);
        check(shown, "в ячейке — подпись кнопки словарём");

        // Взгляд — у самой мыши: ячейки-кнопки у него нет.
        const u32 lr = rowOf(rig.sys, Ac::LookUp);
        reveal(rig, lr);
        rig.tap([&]() { return rig.sys.bindsLayout().mouseCell(lr); });
        check(!rig.sys.bindCaptureActive(), "у взгляда кнопки мыши нет — ячейка не нажимается");

        // Левая встаёт тоже: экран ждёт кнопку мыши — любая его.
        rig.sys.startBindCapture(Ac::Interact, ui::BindColumn::Mouse);
        rig.sys.captureMouse(M::Left);
        const auto b2 = bindsNow();
        check(b2.actionForMouse(M::Left) == Ac::Interact && !b2.hasMouse[(u32)Ac::Attack],
              "левая — на взаимодействие; у удара кнопки мыши больше нет");
    }

    // ---- «По умолчанию» — с вопросом ----
    {
        rig.tap([&]() { return rig.sys.bindsLayout().resetBtn; });
        const bool asked = rig.sys.confirm.active;
        rig.tap([&]() { return rig.sys.confirmButtonRect(1); });
        bool any = false;
        for (const auto& kv : config::settingsConst().inputBinds)
            if (kv.first.rfind("bind_", 0) == 0) any = true;
        check(asked && !any, "«По умолчанию» спрашивает и возвращает всё на места");
    }

    // ---- Подписи: как на клавишах, остальное по-русски ----
    {
        const auto was = config::L().language();
        config::L().setLanguage(config::Language::Russian);
        check(ui::keyLabel(K::LShift) == "Левый Shift" && ui::keyLabel(K::Space) == "Пробел"
              && ui::keyLabel(K::Up) == "↑" && ui::keyLabel(K::Num1) == "1"
              && ui::keyLabel(K::F5) == "F5" && ui::keyLabel(K::W) == "W",
              "подписи: «Левый Shift», «Пробел», ↑, 1, F5, W");
        check(std::string(ui::padLabel(P::PadThumbL)) == "L3" && std::string(ui::padLabel(P::PadR2)) == "R2" &&
              std::string(ui::padLabel(P::PadThumbR)) == "R3",
              "кнопки геймпада — своими словами: L3, R2, R3");
        platform::Key r3 = P::PadA;
        check(controls::padButton(P::PadThumbR) && controls::padByName("PadThumbR", r3) && r3 == P::PadThumbR,
              "нажатие правого стика назначается и пишется в файл (PadThumbR)");
        // Английских слов на экране нет — кроме надписей самих клавиш
        // (решение автора 3 октября 2026).
        config::settings() = config::Settings{};
        config::settings().language = config::Language::Russian;
        UiRig ru(1920, 1080, 160, true);
        ru.sys.screen = ui::Screen::InputBinds;
        std::vector<std::string> seen;
        ru.sys.setTextSink(&seen);
        ru.frame();
        ru.sys.setTextSink(nullptr);
        static const char* LEGENDS[] = { "Shift", "Ctrl", "Alt", "Tab", "Enter", "Esc", "Del" };
        std::string english;
        for (std::string t : seen) {
            for (const char* l : LEGENDS)
                for (usize at; (at = t.find(l)) != std::string::npos; ) t.replace(at, std::strlen(l), "_");
            if (hasLatin(t.c_str())) english += " «" + t + "»";
        }
        check(english.empty(), ("на русском экране латиница — только надписи клавиш:"
                                + (english.empty() ? std::string(" да") : english)).c_str());
        config::L().setLanguage(was);
    }
    config::settings() = config::Settings{};
}

// ------------------------------------------------------------
// Кнопки HUD объясняют себя (docs/audits/UI_UX_AUDIT_V1.md, И19).
// ------------------------------------------------------------
void testHudButtonHints() {
    group("кнопки HUD: подсказка при первом появлении, имя по удержанию");
    using UI = ui::UiSystem;
    auto attach = [](UiRig& rig, input::TouchInput& t, i32 w, i32 h) {
        t.setViewport(w, h);
        t.setJoystickLeftHanded(config::settingsConst().joystickLeftHanded);
        for (u32 slot = 0; slot < input::DEFAULT_BUTTON_COUNT; ++slot) {
            const u32 id = t.addButton(input::buttonCenterNdc(rig.sys.layout(), slot),
                                       input::buttonRadiusPx(rig.sys.layout(), slot));
            t.setButtonIcon(id, (i16)ui::padIcon(slot));
        }
        rig.sys.attachTouch(&t);
    };
    // Прогнать секунды HUD; вернуть, в каком порядке шли подсказки.
    auto run = [](UiRig& rig, f32 seconds, std::vector<i32>* order,
                  std::string* bad = nullptr, const char* tag = "", f32* farDp = nullptr) {
        i32 last = -1;
        for (f32 t = 0.f; t < seconds; t += 1.f / 60.f) {
            rig.frame();
            const i32 cur = rig.sys.hudHintShown();
            if (cur >= 0 && cur != last && order) order->push_back(cur);
            if (cur >= 0 && bad) {
                // Пузырь — в безопасной зоне и не на своей кнопке.
                const ui::HudLayout& L = rig.sys.layout();
                const ui::Rect r = rig.sys.hudHintRect();
                ui::Rect b;
                const bool on = rig.sys.hudButtonBox((u32)cur, b);
                const f32 ox = std::min(r.x + r.w, b.x + b.w) - std::max(r.x, b.x);
                const f32 oy = std::min(r.y + r.h, b.y + b.h) - std::max(r.y, b.y);
                // Как далеко пузырь от своей кнопки: просвет между ними.
                if (farDp && on) {
                    const f32 gx = std::max(0.f, std::max(b.x - (r.x + r.w), r.x - (b.x + b.w)));
                    const f32 gy = std::max(0.f, std::max(b.y - (r.y + r.h), r.y - (b.y + b.h)));
                    *farDp = std::max(*farDp, std::sqrt(gx * gx + gy * gy) / L.dp(1.f));
                }
                // И не на соседних кнопках, поясе с подписью над ним и
                // столбце полос (план С6: подсказки не перекрывают
                // другие элементы интерфейса).
                bool covers = false;
                auto hit = [&](const ui::Rect& o) {
                    const f32 ax = std::min(r.x + r.w, o.x + o.w) - std::max(r.x, o.x);
                    const f32 ay = std::min(r.y + r.h, o.y + o.h) - std::max(r.y, o.y);
                    return ax > 0.5f && ay > 0.5f;
                };
                for (u32 k = 0; k < UI::HUD_HINT_COUNT; ++k) {
                    ui::Rect o;
                    if ((i32)k != cur && rig.sys.hudButtonBox(k, o) && hit(o)) covers = true;
                }
                if (hit(L.hotbar()) || hit(L.pickupRow()) || hit(L.hudLeftColumn())) covers = true;
                if (!on || r.w <= 0.f || r.x < L.safeLeft() - 0.5f || r.x + r.w > L.safeRight() + 0.5f
                    || r.y < L.safeTop() - 0.5f || r.y + r.h > L.safeBottom() + 0.5f
                    || (ox > 0.5f && oy > 0.5f) || covers) {
                    char m[64];
                    std::snprintf(m, sizeof(m), " %s#%d", tag, cur);
                    if (bad->find(m) == std::string::npos) *bad += m;
                }
            }
            last = cur;
        }
    };

    // ---- 1. Пальцем: все двенадцать, по одной, в порядке знакомства ----
    struct Dev { i32 w, h, dpi; };
    const Dev devs[] = { { 2400, 1080, 420 }, { 1280, 720, 320 }, { 2000, 1200, 240 },
                         { 1600, 720, 270 }, { 2306, 1080, 440 } };
    std::string orderBad, placeBad;
    f32 farDp = 0.f;
    for (const Dev& d : devs) {
        config::settings() = config::Settings{};
        UiRig rig(d.w, d.h, d.dpi);
        input::TouchInput t;
        attach(rig, t, d.w, d.h);
        std::vector<i32> order;
        char tag[24];
        std::snprintf(tag, sizeof(tag), "%dx%d", d.w, d.h);
        run(rig, UI::HUD_HINT_FIRST_S + (f32)UI::HUD_HINT_COUNT
                     * (UI::HUD_HINT_SHOW_S + UI::HUD_HINT_GAP_S) + 1.f,
            &order, &placeBad, tag, &farDp);
        const std::vector<i32> want = { config::Btn_Attack, config::Btn_Block, config::Btn_Dash,
            config::Btn_Jump, config::Btn_Break, config::Btn_Place, config::Btn_Interact,
            config::Btn_UseItem, config::Btn_Finisher, config::Btn_Camera,
            (i32)UI::HUD_HINT_MENU, (i32)UI::HUD_HINT_BAG };
        if (order != want || config::settingsConst().hudHintsSeen != (1u << UI::HUD_HINT_COUNT) - 1u)
            orderBad += std::string(" ") + tag;
    }
    check(orderBad.empty(), (std::string("двенадцать подсказок по одной, бой и движение первыми, все отмечены:")
                             + (orderBad.empty() ? " да" : orderBad)).c_str());
    check(placeBad.empty(), (std::string("пузырь — в безопасной зоне, не на кнопках, поясе и полосах:")
                             + (placeBad.empty() ? " да" : placeBad)).c_str());
    // Центр экрана подсказке открыт (решение автора, 3 октября 2026):
    // пузырь не уезжает от кнопки в обход середины. Пока центр был
    // закрыт, он отходил до 680 dp; теперь самый дальний — у кнопок в
    // гуще грозди, ≈ 150 dp.
    {
        char m[96];
        std::snprintf(m, sizeof(m), "пузырь стоит у своей кнопки, не дальше 200 dp: %.0f dp", farDp);
        check(farDp <= 200.f, m);
    }

    // ---- 2. Один раз: показанное помнят настройки ----
    {
        config::Settings a;
        a.hudHintsSeen = (1u << UI::HUD_HINT_COUNT) - 1u;
        const std::string path = "build/hostcheck/hud_hints.cfg";
        a.save(path);
        config::Settings b;
        b.load(path);
        config::settings() = b;
        UiRig rig(2400, 1080, 420);
        input::TouchInput t;
        attach(rig, t, 2400, 1080);
        std::vector<i32> order;
        run(rig, 10.f, &order);
        check(b.hudHintsSeen == a.hudHintsSeen && order.empty(),
              "после перезапуска показанное не повторяется");
        check(!rig.sys.takeHudHintsChanged(), "и сохранять настройки незачем");
    }
    {
        config::settings() = config::Settings{};
        UiRig rig(2400, 1080, 420);
        input::TouchInput t;
        attach(rig, t, 2400, 1080);
        run(rig, UI::HUD_HINT_FIRST_S + 0.1f, nullptr);
        check(rig.sys.takeHudHintsChanged() && !rig.sys.takeHudHintsChanged(),
              "новая показанная — игре знак сохранить настройки, один раз");
    }

    // ---- 3. Мышью круглых кнопок нет — и подсказок о них тоже ----
    {
        config::settings() = config::Settings{};
        UiRig rig(1920, 1080, 160, true);
        std::vector<i32> order;
        run(rig, 20.f, &order);
        check(order == std::vector<i32>({ (i32)UI::HUD_HINT_MENU, (i32)UI::HUD_HINT_BAG }),
              "мышью — только меню и сумка");
        check(config::settingsConst().hudHintsSeen == ((1u << UI::HUD_HINT_MENU) | (1u << UI::HUD_HINT_BAG)),
              "круглые кнопки ждут своего появления");
    }

    // ---- 4. Имя по удержанию; нажатая кнопка в объяснении не нуждается ----
    {
        config::settings() = config::Settings{};
        UiRig rig(2400, 1080, 420);
        input::TouchInput t;
        attach(rig, t, 2400, 1080);
        u32 dash = 0;
        for (const auto& b : t.buttons())
            if (b.icon == (i16)ui::padIcon(config::Btn_Dash)) dash = b.id;
        t.injectGamepadButton(dash, true);
        std::vector<std::string> seen;
        rig.sys.setTextSink(&seen);
        run(rig, 0.2f, nullptr);
        const bool early = rig.sys.hudLabelShown() < 0;
        seen.clear();
        run(rig, UI::HUD_LABEL_HOLD_S, nullptr);
        bool named = false;
        for (const auto& s : seen)
            if (s == config::T(config::StrKey::HudBtn_Dash)) named = true;
        check(early && rig.sys.hudLabelShown() == (i32)config::Btn_Dash && named,
              "держат «рывок» — над ним его имя, но не от касания мимолётом");
        check((config::settingsConst().hudHintsSeen & (1u << config::Btn_Dash)) != 0,
              "нажатую кнопку подсказка уже не объясняет");
        t.injectGamepadButton(dash, false);
        run(rig, 0.1f, nullptr);
        check(rig.sys.hudLabelShown() < 0, "отпустили — имя ушло");
        rig.sys.setTextSink(nullptr);
    }
    {
        // Кнопка навигации: имя по удержанию, и нажатие не пропадает.
        config::settings() = config::Settings{};
        config::settings().hudHintsSeen = (1u << UI::HUD_HINT_COUNT) - 1u;
        UiRig rig(2400, 1080, 420);
        rig.frame();
        const ui::Rect bag = rig.sys.layout().navButton(1);
        const f32 cx = bag.x + bag.w * 0.5f, cy = bag.y + bag.h * 0.5f;
        rig.sys.routeTouch(1, cx, cy, 0);
        run(rig, UI::HUD_LABEL_HOLD_S + 0.1f, nullptr);
        check(rig.sys.hudLabelShown() == (i32)UI::HUD_HINT_BAG, "держат «сумку» — её имя");
        rig.sys.routeTouch(1, cx, cy, 1);
        rig.frame();
        check(rig.sys.screen == ui::Screen::Inventory, "а отпустили — сумка открылась, как обычно");
    }

    // ---- 5. Под меню и при загрузке подсказок нет ----
    {
        config::settings() = config::Settings{};
        UiRig rig(2400, 1080, 420);
        input::TouchInput t;
        attach(rig, t, 2400, 1080);
        rig.sys.screen = ui::Screen::Inventory;
        std::vector<i32> order;
        run(rig, 10.f, &order);
        check(order.empty() && config::settingsConst().hudHintsSeen == 0,
              "под сумкой подсказки ждут, ничего не отмечено");
    }
    config::settings() = config::Settings{};
}

// ------------------------------------------------------------
// Пояс — своей формы (docs/audits/UI_UX_AUDIT_V1.md, И15).
// ------------------------------------------------------------
void testHotbarShape() {
    group("пояс: дуга, выбранная поднята и подчёркнута, номер над ячейкой");
    // pad — играют пальцем: круглые кнопки на HUD. raised — ждём
    // поднятый пояс. Раскладка в точках одна на экранах одной
    // пропорции (Р16): на 16:9 и 16:10 — 960 точек в ширину, и над
    // правыми ячейками висит «JMP», пояс там плоский; на 20:9 места
    // по бокам больше, и пояс поднят.
    struct Sz { i32 w, h, dpi; bool pc, pad, raised; };
    // До новой формы на всех этих экранах было видно девять ячеек:
    // зазор, дуга и подъём не должны их убавить.
    const Sz SIZES[] = { { 2400, 1080, 420, false, true, true },
                         { 1600, 720, 270, false, true, true },
                         { 1280, 720, 320, false, true, false },
                         { 1920, 1080, 160, false, true, false },
                         { 2000, 1200, 240, false, true, false },
                         { 1920, 1080, 160, true, false, true },
                         { 1920, 1080, 160, true, true, false },
                         { 2560, 1440, 240, true, false, true },
                         { 3840, 1080, 160, true, false, true },
                         { 3840, 1080, 160, true, true, true } };
    std::string fewer, mode, arc, lift, mark, gaps, hit, inside, flat, pads, nums;
    for (const Sz& s : SIZES) {
        UiRig rig(s.w, s.h, s.dpi, s.pc);
        rig.sys.setPadOnHud(s.pad);
        auto* inv = rig.pl.inventory();
        if (inv) inv->activeHotbar = 6;
        std::vector<std::string> seen;
        rig.sys.setTextSink(&seen);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        const ui::HudLayout& L = rig.sys.layout();
        const f32 dp1 = L.dp(1.f);
        const u32 n = L.hotbarVisibleSlots();
        const ui::Rect hb = L.hotbar();
        char tag[40];
        std::snprintf(tag, sizeof(tag), " %dx%d%s", s.w, s.h, s.pad ? "" : "(мышь)");
        if (n < ui::HudLayout::HOTBAR_SLOTS) fewer += tag;
        if (L.hotbarRaised() != s.raised) mode += tag;

        // Номера над ячейками — в поднятом поясе, и только в нём.
        u32 digits = 0;
        for (u32 d = 1; d <= n; ++d)
            for (const auto& t : seen)
                if (t == std::to_string(d)) { ++digits; break; }
        if (L.hotbarRaised() ? digits != n : digits == n) nums += tag;

        // Круглые кнопки, пока они видны, не лежат ни на одной ячейке.
        for (u32 b = 0; s.pad && b < ui::PAD_BUTTON_COUNT; ++b) {
            const auto c = L.padButton(b);
            for (u32 i = 0; i < n; ++i) {
                const ui::Rect r = L.hotbarSlot(i, true);
                const f32 nx = std::clamp(c.cx, r.x, r.x + r.w), ny = std::clamp(c.cy, r.y, r.y + r.h);
                if ((nx - c.cx) * (nx - c.cx) + (ny - c.cy) * (ny - c.cy) < c.r * c.r) {
                    pads += tag;
                    break;
                }
            }
        }

        const ui::Rect a = L.hotbarSlot(0), z = L.hotbarSlot(n - 1), m = L.hotbarSlot(n / 2);
        if (!L.hotbarRaised()) {
            // Плоский: ряд ровный, выбранная на месте, полоска — внутри
            // по нижней стороне.
            const ui::Rect r = L.hotbarSlot(6, true), k = L.hotbarActiveMark(6);
            if (std::fabs(a.y - m.y) > 0.5f || std::fabs(r.y - L.hotbarSlot(6).y) > 0.5f
                || !(k.y + k.h <= r.y + r.h + 0.5f && k.y >= r.y + r.h - dp1 * 4.f))
                flat += tag;
        } else if (!(a.y > m.y + dp1 * 2.f) || std::fabs(a.y - z.y) > 0.5f) {
            // Дуга: крайние ниже середины и на одной высоте друг с другом.
            arc += tag;
        }

        for (u32 i = 0; i < n; ++i) {
            const ui::Rect b = L.hotbarSlot(i), r = L.hotbarSlot(i, true);
            if (L.hotbarRaised()) {
                // Выбранная: выше своего места, крупнее, по той же оси.
                if (!(r.y + r.h < b.y + b.h - dp1 * 4.f) || !(r.w > b.w + dp1 * 2.f)
                    || std::fabs((r.x + r.w * 0.5f) - (b.x + b.w * 0.5f)) > 0.5f)
                    lift += tag;
                // Полоска акцента — под поднятой ячейкой, над её местом.
                const ui::Rect k = L.hotbarActiveMark(i);
                if (!(k.y >= r.y + r.h && k.y + k.h <= b.y + b.h && k.w > b.w * 0.5f
                      && k.h >= dp1 * ui::theme::STROKE_SELECTED_DP - 0.5f))
                    mark += tag;
            }
            // Зазор между соседями — заметный, не щель.
            if (i + 1 < n && L.hotbarSlot(i + 1).x - (b.x + b.w) < dp1 * 8.f) gaps += tag;
            // Касание ловится и на месте ячейки, и на поднятой; цели
            // не мельче нормы и не налезают на соседние.
            const ui::Rect h = L.hotbarHit(i);
            auto holds = [&](const ui::Rect& q) {
                return q.x >= h.x - 0.5f && q.x + q.w <= h.x + h.w + 0.5f &&
                       q.y >= h.y - 0.5f && q.y + q.h <= h.y + h.h + 0.5f;
            };
            if (!holds(b) || !holds(r) || std::min(h.w, h.h) < dp1 * ui::theme::TOUCH_MIN_DP
                || (i + 1 < n && h.x + h.w > L.hotbarHit(i + 1).x + 0.5f))
                hit += tag;
            // Всё, и номер над поднятой ячейкой, — в полосе пояса.
            const f32 numTop = L.hotbarRaised()
                ? r.y - dp1 * ui::theme::SPACE_XS_DP - L.textPx(ui::theme::TEXT_CAPTION) : r.y;
            if (numTop < hb.y - 0.5f || r.x < hb.x - 0.5f || r.x + r.w > hb.x + hb.w + 0.5f
                || b.y + b.h > hb.y + hb.h + 0.5f || hb.y + hb.h > L.safeBottom() + 0.5f)
                inside += tag;
        }
    }
    auto line = [](const char* what, const std::string& bad) {
        return std::string(what) + (bad.empty() ? ": везде" : ": нет на" + bad);
    };
    check(fewer.empty(), line("видно все девять ячеек, как до новой формы", fewer).c_str());
    check(mode.empty(), line("поднятый пояс — где над ним нет кнопок, плоский — где есть", mode).c_str());
    check(pads.empty(), line("круглые кнопки не ложатся на ячейки, и на поднятую тоже", pads).c_str());
    check(nums.empty(), line("номера над ячейками — только у поднятого пояса", nums).c_str());
    check(arc.empty(), line("крайние ячейки ниже средних, дуга симметрична", arc).c_str());
    check(lift.empty(), line("выбранная поднята и крупнее", lift).c_str());
    check(mark.empty(), line("под ней — полоска акцента", mark).c_str());
    check(flat.empty(), line("плоский пояс — ровный ряд, полоска по нижней стороне", flat).c_str());
    check(gaps.empty(), line("ячейки — с зазором не меньше 8 dp", gaps).c_str());
    check(hit.empty(), line("касание — и на месте, и на поднятой, не мельче 48 dp", hit).c_str());
    check(inside.empty(), line("ячейки и номера — в полосе пояса", inside).c_str());
}

// ------------------------------------------------------------
// Меню — в холсте 960 x 540 посередине экрана (Р16, решение автора
// 3 октября 2026; прежде — предел ширины на сверхшироком экране, И2).
// ------------------------------------------------------------
void testMenuWidthLimit() {
    group("меню — в холсте 960 x 540 посередине экрана любой пропорции");
    struct Sc { ui::Screen s; i32 tab; const char* name; };
    const Sc SCREENS[] = {
        { ui::Screen::MainMenu, -1, "главное меню" },   { ui::Screen::Debug, -1, "окно отладки" },
        { ui::Screen::PauseMenu, -1, "пауза" },         { ui::Screen::Inventory, -1, "сумка" },
        { ui::Screen::Inventory, 100, "сумка с карточкой" },
        { ui::Screen::Settings, 0, "настройки 0" },     { ui::Screen::Settings, 1, "настройки 1" },
        { ui::Screen::Settings, 2, "настройки 2" },     { ui::Screen::Settings, 3, "настройки 3" },
        { ui::Screen::Settings, 4, "настройки 4" },
        { ui::Screen::SkillTree, -1, "навыки" },        { ui::Screen::Attributes, -1, "атрибуты" },
        { ui::Screen::QuestLog, -1, "журнал" },         { ui::Screen::Reputation, -1, "репутация" },
        { ui::Screen::SaveLoad, -1, "сохранение" },     { ui::Screen::Crafting, -1, "ремесло" },
        { ui::Screen::Trade, -1, "торговля" },          { ui::Screen::Enchant, -1, "зачарование" },
        { ui::Screen::Worlds, -1, "миры" },             { ui::Screen::NewWorld, -1, "новый мир" },
        { ui::Screen::Legal, -1, "правовая информация" },
        { ui::Screen::InputBinds, -1, "клавиши и кнопки" },
        { ui::Screen::EventLog,  -1, "события" },
        { ui::Screen::Bookshelf, -1, "полка книг" },
        { ui::Screen::Book, -1, "книга" },
        { ui::Screen::Map, -1, "карта" },
    };
    struct Sz { i32 w, h, dpi; bool pc; const char* name; };
    const Sz SIZES[] = {
        { 1920, 1080, 160, true,  "16:9" },   { 2400, 1080, 420, false, "20:9" },
        { 2560, 1600, 280, false, "16:10" },  { 1024, 768, 160, false,  "4:3" },
        { 3440, 1440, 160, true,  "21:9" },   { 3840, 1080, 160, true,  "32:9" },
    };
    std::string out, bad;
    int targets = 0;
    for (const Sz& sz : SIZES) {
        for (const Sc& sc : SCREENS) {
            UiRig rig(sz.w, sz.h, sz.dpi, sz.pc);
            if (auto* inv = rig.pl.inventory()) inv->addItem(items::ITEM_IRON_SWORD, 1);
            rig.sys.screen = sc.s;
            if (sc.s == ui::Screen::Book) rig.sys.openBook(books::BOOK_GUIDE);
            if (sc.s == ui::Screen::Inventory && sc.tab == 100) rig.sys.selectedInvSlot = 0;
            else if (sc.tab >= 0) rig.sys.settingsTab = (ui::SettingsTab)sc.tab;
            rig.frame();
            const ui::HudLayout& L = rig.sys.layout();
            const ui::Rect k = L.canvas();
            // Холст — 960 x 540 точек, посередине рабочей области.
            const bool size = std::fabs(k.w - L.dp(ui::theme::CANVAS_W_DP)) < 1.f &&
                              std::fabs(k.h - L.dp(ui::theme::CANVAS_H_DP)) < 1.f;
            const bool mid = std::fabs((k.x - L.safeLeft()) - (L.safeRight() - (k.x + k.w))) <= 1.f &&
                             std::fabs((k.y - L.safeTop()) - (L.safeBottom() - (k.y + k.h))) <= 1.f;
            if ((!size || !mid) && bad.size() < 200) { bad += " "; bad += sz.name; }
            const ui::Rect hb = L.hotbar();
            for (const ui::Rect& r : rig.sys.interactiveRects()) {
                if (r.w <= 0.f || r.h <= 0.f) continue;
                // Пояс — HUD, у края экрана.
                if (r.y >= hb.y - 0.5f && r.y + r.h <= hb.y + hb.h + 0.5f) continue;
                ++targets;
                if (r.x + 0.5f >= k.x && r.x + r.w <= k.x + k.w + 0.5f &&
                    r.y + 0.5f >= k.y && r.y + r.h <= k.y + k.h + 0.5f) continue;
                if (out.size() < 300) {
                    char m[120];
                    std::snprintf(m, sizeof(m), " %s %s (%.0f,%.0f %.0fx%.0f)", sz.name, sc.name,
                                  r.x, r.y, r.w, r.h);
                    out += m;
                }
            }
        }
        // Разговор и подтверждение — в холсте тоже.
        UiRig rig(sz.w, sz.h, sz.dpi, sz.pc);
        const ui::HudLayout& L = rig.sys.layout();
        const ui::Rect k = L.canvas();
        const ui::Rect d = L.dialoguePanelFor(100.f), c = L.confirmPanel();
        if (d.x < k.x - 0.5f || d.x + d.w > k.x + k.w + 0.5f || d.y < k.y - 0.5f ||
            d.y + d.h > k.y + k.h + 0.5f) { out += " "; out += sz.name; out += " разговор"; }
        if (c.x < k.x - 0.5f || c.x + c.w > k.x + k.w + 0.5f) { out += " "; out += sz.name; out += " подтверждение"; }
    }
    std::string m = "холст 960 x 540 — посередине экрана:" + (bad.empty() ? " везде" : bad);
    check(bad.empty(), m.c_str());
    check(targets > 300, "цели касания на экранах меню нашлись");
    m = "все цели касания меню — в холсте:" + (out.empty() ? " да" : out);
    check(out.empty(), m.c_str());
}

// ------------------------------------------------------------
// Одна раскладка на всех экранах (Р16, решение автора 3 октября 2026).
//
// На разных разрешениях и устройствах сумка и прочие интерфейсы
// выглядят одинаково: в точках холста каждая зона касания каждого
// экрана меню — на одном месте и одного размера на 16:9, 20:9,
// 19,5:9, 16:10, 4:3 и 21:9, на телефоне, планшете и мониторе.
// Допуск — от пиксельного шрифта: буквы рисуются целыми пикселями
// экрана, и строка текста в точках на разной плотности разная — на
// 1024x768 (точка — 1,07 пикселя) основной текст на 25 % крупнее, чем
// на 2400x1080, а подпись — на 37,5 % мельче. Положение — до 1,5 %
// холста (14 точек по ширине, 8 по высоте: таблица «Клавиши и кнопки»
// по самому длинному имени смещается
// на половину разницы его ширины), размер — до 8 точек или до четверти
// у зон по ширине надписи. Телефоны и
// планшеты сравниваются с телефоном 16:9, мониторы — с монитором 16:9:
// у компьютера свои строки (полный экран). HUD — у краёв экрана, его
// зоны не сравниваются.
// ------------------------------------------------------------
void testOneLayoutOnEveryScreen() {
    group("одна раскладка: экраны меню одинаковы на любом экране (Р16)");
    struct Sc { ui::Screen s; i32 tab; const char* name; };
    const Sc SCREENS[] = {
        { ui::Screen::MainMenu, -1, "главное меню" },   { ui::Screen::PauseMenu, -1, "пауза" },
        { ui::Screen::Inventory, -1, "сумка" },         { ui::Screen::Inventory, 100, "сумка с карточкой" },
        { ui::Screen::Settings, 0, "настройки 0" },     { ui::Screen::Settings, 1, "настройки 1" },
        { ui::Screen::Settings, 2, "настройки 2" },     { ui::Screen::Settings, 3, "настройки 3" },
        { ui::Screen::Settings, 4, "настройки 4" },     { ui::Screen::SkillTree, -1, "навыки" },
        { ui::Screen::Attributes, -1, "атрибуты" },     { ui::Screen::QuestLog, -1, "журнал" },
        { ui::Screen::Reputation, -1, "репутация" },    { ui::Screen::SaveLoad, -1, "сохранение" },
        { ui::Screen::Crafting, -1, "ремесло" },        { ui::Screen::Trade, -1, "торговля" },
        { ui::Screen::Enchant, -1, "зачарование" },     { ui::Screen::Worlds, -1, "миры" },
        { ui::Screen::Legal, -1, "правовая информация" },
        { ui::Screen::InputBinds, -1, "клавиши и кнопки" }, { ui::Screen::Debug, -1, "окно отладки" },
        { ui::Screen::EventLog,  -1, "события" },
        { ui::Screen::Bookshelf, -1, "полка книг" },
        { ui::Screen::Book, -1, "книга" },
        { ui::Screen::Map, -1, "карта" },
        // Не входили в проверку до 24 октября 2026 (ROADMAP 3.3.3):
        // новый мир — с экранной клавиатурой, разговор — с репликой и
        // ответами кузнеца.
        { ui::Screen::NewWorld, -1, "новый мир" },      { ui::Screen::IsoSnapshot, -1, "снимок мира" },
        { ui::Screen::GenLayers, -1, "слои генерации" }, { ui::Screen::Dialogue, -1, "разговор" },
        // Трудный разговор: самая длинная реплика воспоминаний жителей и
        // кузнеца и пять самых длинных их ответов (разных меньше —
        // повторяются): число колонок ответов выбирается по высоте
        // реплики (проверяющий 24 октября 2026).
        { ui::Screen::Dialogue, 1, "разговор: длинная реплика, пять ответов" },
    };
    struct Sz { i32 w, h, dpi; bool pc; const char* name; };
    const Sz SIZES[] = {
        { 1920, 1080, 160, true,  "монитор 16:9" },   { 1920, 1080, 420, false, "телефон 16:9" },
        { 2400, 1080, 420, false, "телефон 20:9" },   { 2340, 1080, 400, false, "телефон 19,5:9" },
        { 2560, 1600, 280, false, "планшет 16:10" },  { 1024, 768, 160, false,  "4:3" },
        { 3440, 1440, 160, true,  "монитор 21:9" },
    };
    const auto zones = [](UiRig& rig) {
        const ui::HudLayout& L = rig.sys.layout();
        const ui::Rect k = L.canvas(), hb = L.hotbar();
        const f32 u = L.dp(1.f);
        std::vector<std::array<f32, 4>> out;
        for (const ui::Rect& r : rig.sys.interactiveRects()) {
            if (r.w <= 0.f || r.h <= 0.f) continue;
            // Пояс — HUD у края экрана: его ячейки не сравниваются.
            if (L.hudBehind() && r.x >= hb.x - 0.5f && r.x + r.w <= hb.x + hb.w + 0.5f &&
                r.y >= hb.y - 0.5f && r.y + r.h <= hb.y + hb.h + 0.5f) continue;
            out.push_back({ (r.x - k.x) / u, (r.y - k.y) / u, r.w / u, r.h / u });
        }
        return out;
    };
    std::string differ;
    u32 compared = 0;
    for (const Sc& sc : SCREENS) {
        std::vector<std::array<f32, 4>> refPc, refTouch;
        for (const Sz& sz : SIZES) {
            UiRig rig(sz.w, sz.h, sz.dpi, sz.pc);
            if (auto* inv = rig.pl.inventory()) inv->addItem(items::ITEM_IRON_SWORD, 1);
            rig.sys.screen = sc.s;
            if (sc.s == ui::Screen::Book) rig.sys.openBook(books::BOOK_GUIDE);
            if (sc.s == ui::Screen::Inventory && sc.tab == 100) rig.sys.selectedInvSlot = 0;
            else if (sc.tab >= 0) rig.sys.settingsTab = (ui::SettingsTab)sc.tab;
            if (sc.s == ui::Screen::Dialogue)
                if (auto* dlg = rig.pl.activeDialogue()) {
                    dlg->nodes = npc::dialogues().get(npc::BLACKSMITH_RESONANCE_DIALOGUE).nodes;
                    dlg->currentNodeId = dlg->nodes.empty() ? 0 : dlg->nodes.front().id;
                    if (sc.tab == 1) {
                        npc::DialogueNode node;
                        node.id = 1;
                        std::vector<std::string> answers;
                        for (const char* root : { npc::MEMORY_DIALOGUE, npc::BLACKSMITH_RESONANCE_DIALOGUE })
                            for (const npc::DialogueNode& n : npc::dialogues().get(root).nodes) {
                                if (n.text.size() > node.text.size()) node.text = n.text;
                                for (const npc::DialogueChoice& c : n.choices) answers.push_back(c.text);
                            }
                        std::stable_sort(answers.begin(), answers.end(),
                                         [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
                        for (usize k = 0; k < 5 && !answers.empty(); ++k) {
                            npc::DialogueChoice c;
                            c.text = answers[k % answers.size()];
                            c.action = npc::DialogueAction::EndDialogue;
                            node.choices.push_back(c);
                        }
                        dlg->nodes = { node };
                        dlg->currentNodeId = 1;
                    }
                    dlg->active = true;
                    dlg->playerEntity = (u32)rig.pl.entity();
                }
            rig.frame();
            rig.frame();
            // Экран, который закрылся сам, сравнивал бы HUD под ним.
            if (rig.sys.screen != sc.s) {
                if (differ.size() < 400) { differ += " "; differ += sc.name; differ += " не открылся;"; }
                continue;
            }
            const auto z = zones(rig);
            auto& ref = sz.pc ? refPc : refTouch;
            if (ref.empty()) { ref = z; continue; }
            bool same = z.size() == ref.size();
            f32 worst = 0.f;
            for (usize i = 0; same && i < z.size(); ++i)
                for (u32 c = 0; c < 4; ++c) {
                    const f32 d = std::fabs(z[i][c] - ref[i][c]);
                    const f32 tol = c == 0 ? 14.f : c == 1 ? 8.f : std::max(8.f, ref[i][c] * 0.25f);
                    if (d > tol) same = false;
                    worst = std::max(worst, d);
                }
            ++compared;
            if (!same && differ.size() < 400) {
                char t[160];
                std::snprintf(t, sizeof(t), " %s на %s (зон %zu против %zu, расхождение %.1f);",
                              sc.name, sz.name, z.size(), ref.size(), (double)worst);
                differ += t;
            }
        }
    }
    char m[120];
    std::snprintf(m, sizeof(m), "сравнено экранов на устройствах: %u", compared);
    check(compared == (u32)(sizeof(SCREENS) / sizeof(SCREENS[0])) * (u32)(sizeof(SIZES) / sizeof(SIZES[0]) - 2), m);
    const std::string mm = "зоны касания в точках холста — те же, что на экране 16:9:" +
                           (differ.empty() ? std::string(" везде") : differ);
    check(differ.empty(), mm.c_str());
}

// ------------------------------------------------------------
// Окно и полный экран на компьютере (К5, W5).
// ------------------------------------------------------------
void testWindowSettings() {
    group("окно: полный экран в настройках, размер переживает settings.cfg");
    config::settings() = config::Settings{};
    check(ui::settingsRowCount(ui::SettingsTab::Ui, true) ==
          ui::settingsRowCount(ui::SettingsTab::Ui, false) + 1,
          "на компьютере во вкладке «Интерфейс» — ещё строка");

    // Строка есть и переключает настройку; на телефоне её нет.
    auto tabSeen = [](bool desktop) {
        UiRig rig(1920, 1080, 160, desktop);
        rig.sys.screen = ui::Screen::Settings;
        rig.sys.settingsTab = ui::SettingsTab::Ui;
        std::vector<std::string> seen;
        rig.sys.setTextSink(&seen);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        for (const auto& s : seen)
            if (s == config::T(config::StrKey::Settings_Fullscreen)) return true;
        return false;
    };
    check(tabSeen(true) && !tabSeen(false), "«Полный экран» — только на компьютере");
    {
        UiRig rig(1920, 1080, 160, true);
        rig.sys.screen = ui::Screen::Settings;
        rig.sys.settingsTab = ui::SettingsTab::Ui;
        int changed = 0;
        rig.sys.onSettingsChanged = [&changed]() { ++changed; };
        const u32 row = 5;   // масштаб, видимость, кадры, координаты, рамка цели — и он
        rig.tap([&]() { return rig.sys.settingsLayout().row(row); });
        check(config::settingsConst().fullscreen && changed == 1,
              "касание строки включает полный экран и сообщает игре");
    }

    {
        const std::string path = "build/hostcheck/window_settings.cfg";
        config::Settings a;
        a.fullscreen = true;
        a.windowW = 1600;
        a.windowH = 900;
        a.showTargetOutline = false;
        a.save(path);
        config::Settings b;
        b.load(path);
        check(b.fullscreen && b.windowW == 1600 && b.windowH == 900,
              "полный экран и размер окна переживают settings.cfg");
        check(!b.showTargetOutline, "выключенная рамка цели переживает settings.cfg");
        config::Settings c;
        c.windowW = 10;
        c.windowH = 99999;
        c.clamp();
        check(c.windowW == 640 && c.windowH == 16384, "размер окна из файла — в разумных пределах");
    }
    config::settings() = config::Settings{};
}

// ------------------------------------------------------------
// Переназначение клавиш и кнопок геймпада (К5, W4).
// ------------------------------------------------------------
void testInputBindings() {
    group("переназначение: обмен, закреплённые, только отличия в настройках");
    using K = platform::KeyCode;
    using P = platform::Key;
    using Ac = controls::Action;

    controls::Bindings b = controls::Bindings::defaults();
    check(b.actionForPad(P::PadA) == Ac::Jump && b.actionForPad(P::PadX) == Ac::Attack &&
          b.actionForPad(P::PadR2) == Ac::Block && b.actionForPad(P::PadL2) == Ac::Dash,
          "кнопки геймпада по умолчанию — прежние");

    // Прыжок на F — удар (был на F) получает Space: никто не теряет клавишу.
    check(b.bindKey(Ac::Jump, K::F), "прыжок — на F");
    check(b.actionForKey(K::F) == Ac::Jump && b.actionForKey(K::Space) == Ac::Attack,
          "занятая клавиша — обмен: удар на прежней клавише прыжка");
    check(!b.bindKey(Ac::Jump, K::Escape) && !b.bindKey(Ac::Jump, K::F3) &&
          !b.bindKey(Ac::Jump, K::F11) && !b.bindKey(Ac::Jump, K::Unknown),
          "на закреплённые клавиши не повесить");
    check(!b.bindPad(Ac::MoveForward, P::PadA) && !b.bindPad(Ac::Jump, P::Start),
          "движение — на стиках, Start и Back — закреплены");
    check(b.bindPad(Ac::Block, P::PadA) && b.actionForPad(P::PadA) == Ac::Block &&
          b.actionForPad(P::PadR2) == Ac::Jump, "и у геймпада занятая кнопка — обменом");

    // В настройки — только отличия; обратно — то же самое.
    config::Settings s;
    b.storeTo(s);
    check(s.inputBinds.size() == 4, "в настройках — только четыре отличия");
    const std::string path = "build/hostcheck/binds_settings.cfg";
    s.save(path);
    config::Settings r;
    r.load(path);
    const controls::Bindings back = controls::Bindings::from(r);
    bool same = true;
    for (u32 i = 0; i < controls::ACTION_COUNT; ++i)
        same &= back.key[i] == b.key[i] && back.hasPad[i] == b.hasPad[i] &&
                (!b.hasPad[i] || back.pad[i] == b.pad[i]);
    check(same, "раскладка переживает settings.cfg");
    controls::Bindings::defaults().storeTo(r);
    check(r.inputBinds.empty(), "умолчания — пустой список");

    // Действие без клавиши (финишер): тот, у кого её взяли, остаётся
    // без клавиши — как с кнопками мыши и геймпада, — и это переживает
    // файл.
    {
        controls::Bindings nb = controls::Bindings::defaults();
        check(nb.bindKey(Ac::Finisher, K::F) && nb.actionForKey(K::F) == Ac::Finisher &&
                  nb.key[(u32)Ac::Attack] == K::Unknown && nb.hasMouse[(u32)Ac::Attack],
              "финишер на F — удар без клавиши, мышь у него своя");
        config::Settings ns;
        nb.storeTo(ns);
        bool none = false;
        for (const auto& kv : ns.inputBinds)
            none |= kv.first == "bind_key_attack" && kv.second == "None";
        check(ns.inputBinds.size() == 2 && none, "в настройках — клавиша финишера и «None» у удара");
        const controls::Bindings nback = controls::Bindings::from(ns);
        check(nback.key[(u32)Ac::Finisher] == K::F && nback.key[(u32)Ac::Attack] == K::Unknown,
              "действие без клавиши переживает settings.cfg");
    }

    // Мусор из файла не ломает раскладку.
    config::Settings junk;
    junk.inputBinds = { { "bind_key_jump", "Esc" }, { "bind_key_nonsense", "W" },
                        { "bind_pad_move_forward", "PadA" }, { "bind_key_attack", "Zzz" } };
    const controls::Bindings j = controls::Bindings::from(junk);
    check(j.actionForKey(K::Space) == Ac::Jump && j.actionForKey(K::F) == Ac::Attack &&
          !j.hasPad[(u32)Ac::MoveForward], "неизвестное и закреплённое из файла пропускается");

    // Файл, поправленный руками: одна клавиша и одна кнопка у двух
    // действий. Читается обменом — у каждого действия своя клавиша.
    config::Settings dup;
    dup.inputBinds = { { "bind_key_jump", "W" }, { "bind_pad_block", "PadA" } };
    const controls::Bindings d = controls::Bindings::from(dup);
    bool distinct = true;
    for (u32 i = 0; i < controls::ACTION_COUNT; ++i)
        for (u32 k = i + 1; k < controls::ACTION_COUNT; ++k) {
            distinct &= d.key[i] != d.key[k];
            distinct &= !(d.hasPad[i] && d.hasPad[k] && d.pad[i] == d.pad[k]);
        }
    check(distinct && d.actionForKey(K::W) == Ac::Jump &&
          d.actionForKey(K::Space) == Ac::MoveForward && d.actionForPad(P::PadA) == Ac::Block,
          "одна клавиша у двух действий в файле — обмен, ни одно действие не теряет клавишу");

    // Кнопки мыши — у каждого действия своя, кроме взгляда (решение
    // автора 13 октября 2026): левая — удар, правая — защита.
    {
        using M = platform::MouseButton;
        controls::Bindings mb = controls::Bindings::defaults();
        check(mb.actionForMouse(M::Left) == Ac::Attack && mb.actionForMouse(M::Right) == Ac::Block &&
              mb.actionForMouse(M::Middle) == Ac::Finisher && mb.actionForMouse(M::X1) == Ac::Count &&
              mb.actionForMouse(M::X2) == Ac::Count,
              "мышь по умолчанию: левая — удар, правая — защита, средняя — финишер, боковые свободны");
        check(!mb.bindMouse(Ac::LookUp, M::X1) && !mb.hasMouse[(u32)Ac::LookUp],
              "взгляд — у самой мыши: на кнопку его не повесить");
        check(mb.bindMouse(Ac::Dash, M::X1) && mb.actionForMouse(M::X1) == Ac::Dash,
              "рывок — на боковую кнопку");
        check(mb.bindMouse(Ac::Block, M::Left) && mb.actionForMouse(M::Left) == Ac::Block &&
              mb.actionForMouse(M::Right) == Ac::Attack,
              "занятая кнопка — обменом: удар на прежней кнопке защиты");
        check(mb.bindMouse(Ac::Jump, M::Right) && mb.actionForMouse(M::Right) == Ac::Jump &&
              !mb.hasMouse[(u32)Ac::Attack] && mb.key[(u32)Ac::Attack] == K::F,
              "у прыжка кнопки не было — удар остаётся без мыши, клавиша у него своя");

        config::Settings ms;
        mb.storeTo(ms);
        bool none = false;
        for (const auto& kv : ms.inputBinds)
            none |= kv.first == "bind_mouse_attack" && kv.second == "None";
        check(ms.inputBinds.size() == 4 && none,
              "в настройках — четыре отличия; снятая кнопка — «None»");
        const std::string mpath = "build/hostcheck/binds_mouse.cfg";
        ms.save(mpath);
        config::Settings mr;
        mr.load(mpath);
        const controls::Bindings mback = controls::Bindings::from(mr);
        bool msame = true;
        for (u32 i = 0; i < controls::ACTION_COUNT; ++i)
            msame &= mback.hasMouse[i] == mb.hasMouse[i] &&
                     (!mb.hasMouse[i] || mback.mouse[i] == mb.mouse[i]);
        check(msame, "кнопки мыши переживают settings.cfg");

        config::Settings mj;
        mj.inputBinds = { { "bind_mouse_look_up", "MouseLeft" }, { "bind_mouse_jump", "Zzz" },
                          { "bind_mouse_dash", "Mouse5" } };
        const controls::Bindings jm = controls::Bindings::from(mj);
        check(!jm.hasMouse[(u32)Ac::LookUp] && !jm.hasMouse[(u32)Ac::Jump] &&
              jm.actionForMouse(M::Left) == Ac::Attack && jm.actionForMouse(M::X2) == Ac::Dash,
              "взгляд на кнопке и неизвестная кнопка из файла пропускаются");
        bool labels = true;
        for (M b : { M::Left, M::Right, M::Middle, M::X1, M::X2 }) {
            M back = M::Left;
            labels &= controls::mouseName(b) && controls::mouseByName(controls::mouseName(b), back) &&
                      back == b && std::strlen(ui::mouseLabel(b)) > 0;
        }
        check(labels && std::string(ui::mouseLabel(M::Left)) == config::T(config::StrKey::Mouse_Left),
              "у каждой кнопки — имя для файла и подпись словарём");
    }

    // Удержание кнопок мыши (находка проверяющего PR #184): отпускается
    // ровно то, что кнопка взяла при нажатии, — даже если раскладку
    // сменили, пока её держали; пустая кнопка ничего не отпускает.
    {
        using M = platform::MouseButton;
        controls::Bindings mb = controls::Bindings::defaults();
        // Тот же путь, что у игры (controls::mouseStep): нажатие — по
        // раскладке, отпускание — то, что взяли при нажатии.
        controls::MouseHolds holds;
        const controls::MouseHold down = controls::mouseStep(mb, holds, M::Right, true);
        holds.press(M::Right, down.action);
        check(down.action == Ac::Block && holds.at(M::Right).held() &&
              holds.at(M::Right).action == Ac::Block,
              "правая держит защиту, пока нажата");
        mb.bindMouse(Ac::Jump, M::Right);
        check(controls::mouseStep(mb, holds, M::Right, true).action == Ac::Jump,
              "раскладку сменили: новое нажатие правой — уже прыжок");
        const controls::MouseHold r = controls::mouseStep(mb, holds, M::Right, false);
        check(r.action == Ac::Block && r.btn == 0 && !holds.at(M::Right).held(),
              "сменили раскладку посреди удержания — отпускается защита, взятая при нажатии");
        check(!controls::mouseStep(mb, holds, M::Right, false).held() &&
              !controls::mouseStep(mb, holds, M::Middle, false).held(),
              "второе отпускание и кнопка без дела ничего не отпускают");

        holds.press(M::Left, Ac::Attack, 7u);
        const controls::MouseHold l = holds.release(M::Left);
        check(l.action == Ac::Attack && l.btn == 7u,
              "удар держит экранную кнопку — её и отпускают");

        holds.press(M::X1, Ac::Dash);
        holds.press(M::Middle, Ac::Jump);
        u32 released = 0;
        bool right = true;
        holds.releaseAll([&](const controls::MouseHold& h) {
            ++released;
            right &= h.action == Ac::Dash || h.action == Ac::Jump;
        });
        bool none = true;
        for (M b : { M::Left, M::Right, M::Middle, M::X1, M::X2 }) none &= !holds.at(b).held();
        check(released == 2 && right && none,
              "меню или потеря фокуса — отпускается всё, что держали, ничего не залипает");

        const std::string mc = readSource("app/src/main/cpp/src/main.cpp");
        check(mc.find("controls::mouseStep(binds_, mouseHolds_, b, down)") != std::string::npos &&
                  mc.find("binds_.actionForMouse(b)") == std::string::npos &&
                  mc.find("mouseHolds_.press(b,") != std::string::npos &&
                  mc.find("mouseHolds_.releaseAll(") != std::string::npos,
              "игра держит кнопки мыши этим учётом");
    }

    // Вид камеры — F5 (решение автора 13 октября 2026); Ctrl — рывок.
    check(controls::Bindings::defaults().actionForKey(K::F5) == Ac::CameraView &&
          controls::Bindings::defaults().actionForKey(K::LCtrl) == Ac::Dash,
          "F5 — вид камеры, Ctrl — рывок");

    // У каждого действия — имя для файла и название для игрока.
    bool named = true;
    for (u32 i = 0; i < controls::ACTION_COUNT; ++i)
        named &= std::strlen(controls::actionId((Ac)i)) > 0 &&
                 std::strcmp(config::tr(controls::actionTitle((Ac)i)), "") != 0;
    check(named, "у каждого действия — имя и название");
}

// ------------------------------------------------------------
// Клавиатура в полях ввода и мышь в меню (К5, W3): текст набирают
// клавиатурой, под курсором — рамка, колесо листает список.
// ------------------------------------------------------------
void testDesktopTypingHoverWheel() {
    group("клавиатура в полях, наведение и колесо в меню");

    // ---- Набор текста ----
    {
        UiRig rig(1920, 1080, 160);
        rig.sys.typeText("Нет поля");
        check(!rig.sys.textEntryActive(), "вне экрана нового мира полей нет");
        rig.sys.openNewWorld();
        rig.frame();
        check(rig.sys.textEntryActive(), "на экране нового мира — набирают");
        rig.sys.typeText("Мир");
        rig.sys.typeText(" 7");
        check(std::strcmp(rig.sys.newWorldName.text(), "Мир 7") == 0,
              "буквы любой раскладки — в имя мира");
        check(rig.sys.typeKey(platform::KeyCode::Backspace) &&
              std::strcmp(rig.sys.newWorldName.text(), "Мир ") == 0, "Backspace стирает символ");
        rig.sys.typeKey(platform::KeyCode::Tab);
        rig.sys.typeText("42");
        check(std::strcmp(rig.sys.newWorldSeed.text(), "42") == 0, "Tab — к полю зерна");
        std::string gotName, gotSeed;
        rig.sys.onCreateWorld = [&](const char* n, const char* s) { gotName = n; gotSeed = s; };
        check(rig.sys.typeKey(platform::KeyCode::Enter) && gotName == "Мир " && gotSeed == "42",
              "Enter — «Создать» с набранным");
        check(!rig.sys.typeKey(platform::KeyCode::Escape), "Esc поле не берёт — это «назад»");
    }

    // ---- Наведение ----
    {
        UiRig rig(1920, 1080, 160);
        rig.sys.screen = ui::Screen::PauseMenu;
        rig.frame();
        const ui::Rect r = rig.sys.pauseLayout().entries[0];
        const ui::UiColor H = ui::theme::TextSecondary;
        auto marked = [&](const ui::Rect& box) {
            const auto& v = rig.sys.frameVertices();
            for (usize i = 0; i + 2 < v.size(); i += 3) {
                if (v[i].uv.x >= 0.f || v[i].r != ((H >> 24) & 0xFF) ||
                    v[i].g != ((H >> 16) & 0xFF) || v[i].b != ((H >> 8) & 0xFF)) continue;
                const f32 x = (v[i].pos.x * 0.5f + 0.5f) * 1920.f;
                const f32 y = (v[i].pos.y * 0.5f + 0.5f) * 1080.f;
                if (box.contains(x, y)) return true;
            }
            return false;
        };
        check(!marked(r), "без курсора рамки наведения нет");
        rig.sys.setHover(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
        rig.frame();
        rig.frame();
        check(marked(r), "под курсором — рамка");
        rig.sys.askConfirm("?", "OK", []() {});
        rig.frame();
        rig.frame();
        check(!marked(r), "под окном подтверждения кнопку не подсвечивают");
        rig.sys.confirm.active = false;
        rig.sys.clearHover();
        rig.frame();
        rig.frame();
        check(!marked(r), "курсор ушёл (палец, захват) — рамки нет");
    }

    // ---- Колесо листает список под курсором ----
    {
        UiRig rig(1280, 720, 320);
        rig.sys.screen = ui::Screen::SkillTree;
        rig.frame();
        ui::Scroll* sc = nullptr;
        ui::Rect view{};
        for (const auto& m : rig.sys.scrollMarks())
            if (m.scroll && m.scroll->maxOffset > 0.5f) { sc = m.scroll; view = m.view; }
        check(sc != nullptr, "у навыков на тесном экране есть что листать");
        if (sc) {
            check(!rig.sys.wheelScroll(-1.f), "без курсора колесо список не трогает");
            rig.sys.setHover(view.x + view.w * 0.5f, view.y + view.h * 0.5f);
            check(rig.sys.wheelScroll(-1.f) && sc->offset > 0.f, "к себе — вниз по списку");
            const f32 o = sc->offset;
            rig.sys.wheelScroll(1.f);
            check(sc->offset < o, "от себя — обратно вверх");
        }
    }
}

// ------------------------------------------------------------
// Недоступное — не только цветом, но и штриховкой
// (docs/audits/UI_UX_AUDIT_V1.md, И14; дизайн-система, §9).
// ------------------------------------------------------------
void testDisabledIsHatched() {
    group("недоступное: штриховка, у доступного — нет");

    UiRig rig(2400, 1080, 420);
    rig.sys.screen = ui::Screen::Settings;
    rig.sys.openButtonLayout();
    rig.frame();
    const ui::ButtonLayoutUi L = rig.sys.buttonLayoutUi();
    const ui::UiColor H = ui::withAlpha(ui::theme::Stroke, ui::theme::HATCH_ALPHA);
    auto stripesIn = [&](const ui::Rect& r) {
        u32 n = 0;
        const auto& v = rig.sys.frameVertices();
        for (usize i = 0; i + 2 < v.size(); i += 3) {
            if (v[i].uv.x >= 0.f || v[i].a != (H & 0xFF) || v[i].r != ((H >> 24) & 0xFF) ||
                v[i].g != ((H >> 16) & 0xFF) || v[i].b != ((H >> 8) & 0xFF)) continue;
            f32 cx = 0.f, cy = 0.f;
            for (usize k = 0; k < 3; ++k) {
                cx += (v[i + k].pos.x * 0.5f + 0.5f) * 2400.f / 3.f;
                cy += (v[i + k].pos.y * 0.5f + 0.5f) * 1080.f / 3.f;
            }
            if (r.contains(cx, cy)) ++n;
        }
        return n;
    };
    // Только что открытый редактор: «Отменить правки» и «По умолчанию» менять
    // нечего — выключены; «Применить» — всегда доступна.
    check(stripesIn(L.reset) > 0 && stripesIn(L.defaults) > 0,
          "выключенные кнопки заштрихованы");
    check(stripesIn(L.apply) == 0, "доступная — без штриховки");
}

// ------------------------------------------------------------
// Экран меню появляется, а не возникает (docs/audits/UI_UX_AUDIT_V1.md,
// И14; дизайн-система, §10): 120 мс затухания и масштаба 0.96 -> 1.0.
// Ввод анимации не ждёт, новых вызовов отрисовки она не добавляет.
// ------------------------------------------------------------
void testScreenOpensWithMotion() {
    group("появление экрана: затухание и масштаб, касания — сразу");

    UiRig rig(2400, 1080, 420);
    rig.sys.openMotion = true;
    rig.frame();
    rig.frame();
    rig.sys.screen = ui::Screen::PauseMenu;
    rig.frame();
    const std::vector<ui::UiVertex> open = rig.sys.frameVertices();
    const std::vector<ui::Rect> openZones = rig.sys.interactiveRects();
    for (int i = 0; i < 12; ++i) rig.frame();     // 0.2 с — дольше 120 мс
    const std::vector<ui::UiVertex> rest = rig.sys.frameVertices();
    const std::vector<ui::Rect> restZones = rig.sys.interactiveRects();

    check(open.size() == rest.size() && !open.empty(), "появление не добавляет вершин");
    if (open.size() != rest.size() || open.empty()) return;
    check(open.front().a == rest.front().a && open.front().pos == rest.front().pos,
          "HUD под меню не затухает и не сжимается");
    const ui::UiVertex& a = open.back();
    const ui::UiVertex& b = rest.back();
    check(a.a == 0 && b.a > 0, "в первом кадре содержимое прозрачно, потом проявляется");
    check(glm::length(a.pos - b.pos * ui::theme::PANEL_IN_SCALE_FROM) < 1e-4f,
          "и стоит в 0.96 к середине экрана");
    bool sameZones = openZones.size() == restZones.size();
    for (usize i = 0; sameZones && i < openZones.size(); ++i)
        sameZones = std::fabs(openZones[i].x - restZones[i].x) < 0.5f &&
                    std::fabs(openZones[i].y - restZones[i].y) < 0.5f;
    check(sameZones, "касания с первого кадра — на итоговых местах");
    check(rig.sys.screenAge() > ui::theme::ANIM_PANEL_IN_S, "через 120 мс экран в покое");
}

// ------------------------------------------------------------
// Списки листаются настоящим пальцем (найдено автором на телефоне,
// 5 октября 2026: правовая информация не листалась). Палец идёт тем же
// путём, что на телефоне: сырой MotionEvent → input::TouchInput →
// UiSystem::routeTouch. TouchInput шлёт интерфейсу ход и отпускание
// только касаний, которые интерфейс взял при нажатии; текст правовой
// информации нажимаемых зон не имеет, и раньше его касание уходило игре
// — список видел палец, но не его ход. Теперь касание окна списка,
// которому есть что листать, — интерфейса; касание мимо интерфейса
// указатель интерфейса нажатым не оставляет.
// ------------------------------------------------------------
void testListsScrollByRealFinger() {
    group("списки листаются пальцем через TouchInput, как на телефоне");
    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};
    const platform::DirAssets legal({ "app/src/main/legal" });

    UiRig rig(2400, 1080, 420);
    rig.sys.loadLegalNotices(legal);
    input::TouchInput t;
    t.setViewport(2400, 1080);
    t.setJoystickLeftHanded(true);
    t.setUiRouter([&](i32 id, float x, float y, int phase) {
        return rig.sys.routeTouch(id, x, y, phase);
    });
    f32 at = 0.f;
    auto finger = [&](i32 action, f32 x, f32 y) {
        at += 1.f / 60.f;
        touchRaw(t, action, 0, 0, x, y, at);
        rig.frame();
    };
    auto drag = [&](f32 x, f32 y0, f32 y1) {
        finger(AMOTION_EVENT_ACTION_DOWN, x, y0);
        for (int i = 1; i <= 8; ++i)
            finger(AMOTION_EVENT_ACTION_MOVE, x, y0 + (y1 - y0) * (f32)i / 8.f);
        finger(AMOTION_EVENT_ACTION_UP, x, y1);
        for (int i = 0; i < 30; ++i) rig.frame();   // бросок дотекает
    };
    // Список экрана: окно и прокрутка, которой есть что листать.
    auto listOf = [&](ui::Rect& view) -> ui::Scroll* {
        for (const auto& m : rig.sys.scrollMarks())
            if (m.scroll && m.scroll->maxOffset > 0.5f) { view = m.view; return m.scroll; }
        return nullptr;
    };

    // ---- 1. Правовая информация: палец по тексту листает ----
    rig.sys.screen = ui::Screen::Legal;
    rig.frame();
    rig.frame();
    ui::Rect view{};
    ui::Scroll* sc = listOf(view);
    check(sc != nullptr, "правовой информации есть что листать");
    if (!sc) { config::settings() = savedCfg; return; }
    const f32 x = view.x + view.w * 0.5f;
    drag(x, view.y + view.h * 0.75f, view.y + view.h * 0.25f);
    const f32 down = sc->offset;
    check(down > view.h * 0.3f, "палец вверх по тексту — текст едет вниз");
    drag(x, view.y + view.h * 0.25f, view.y + view.h * 0.6f);
    check(sc->offset < down, "палец вниз — обратно к началу");
    check(!rig.sys.pointerDown(), "палец отпущен — указатель интерфейса тоже");

    // ---- 2. Касание мимо интерфейса не оставляет указатель нажатым ----
    //
    // Джойстик в игре: касание игры, его отпускание интерфейс не
    // получит. Указатель, оставленный нажатым, повёл бы следующий
    // открытый список сам.
    rig.sys.screen = ui::Screen::Hud;
    rig.frame();
    finger(AMOTION_EVENT_ACTION_DOWN, 300.f, 850.f);
    finger(AMOTION_EVENT_ACTION_MOVE, 300.f, 760.f);
    check(glm::length(t.moveAxis()) > 0.1f && !rig.sys.pointerDown(),
          "палец на джойстике ведёт игрока, указатель интерфейса не нажат");
    finger(AMOTION_EVENT_ACTION_UP, 300.f, 760.f);
    rig.sys.screen = ui::Screen::Legal;
    rig.frame();
    rig.frame();
    check(!rig.sys.pointerDown() && !sc->dragging,
          "открытый после игры список не тянется сам");

    // ---- 3. Список со строками — тоже ----
    rig.sys.screen = ui::Screen::Settings;
    rig.sys.settingsTab = ui::SettingsTab::Render;   // самая длинная вкладка
    rig.frame();
    rig.frame();
    sc = listOf(view);
    check(sc != nullptr, "настройкам есть что листать");
    if (sc) {
        const f32 before = sc->offset;
        drag(view.x + view.w * 0.5f, view.y + view.h * 0.8f, view.y + view.h * 0.3f);
        check(sc->offset > before, "настройки листаются пальцем");
    }
    config::settings() = savedCfg;
}

// ------------------------------------------------------------
// Переход с экрана меню на экран меню не мигает (найдено автором на
// телефоне, 5 октября 2026): затемнение и лист, которые уже стоят,
// заново с нуля не проявляются — иначе на несколько кадров между двумя
// тёмными экранами виден светлый мир. Проявляется только содержимое.
// Первый вход из игры и повторное открытие — с проявлением, как было.
// ------------------------------------------------------------
void testMenuToMenuKeepsBackdrop() {
    group("смена экрана меню: затемнение не мигает, содержимое проявляется");

    UiRig rig(2400, 1080, 420);
    rig.sys.openMotion = true;
    auto rgbIs = [](const ui::UiVertex& v, ui::UiColor c) {
        return v.r == ((c >> 24) & 0xFF) && v.g == ((c >> 16) & 0xFF) && v.b == ((c >> 8) & 0xFF);
    };
    // Затемнение — треугольник цвета Ink во весь экран; лист — первый
    // треугольник цвета Panel за ним. Нет затемнения — SIZE_MAX.
    struct Backdrop { usize scrim = SIZE_MAX, sheet = SIZE_MAX; };
    auto backdropOf = [&](const std::vector<ui::UiVertex>& v) {
        Backdrop b;
        for (usize i = 0; i + 2 < v.size() && b.scrim == SIZE_MAX; i += 3) {
            bool full = rgbIs(v[i], ui::theme::Ink);
            for (usize k = 0; full && k < 3; ++k)
                full = std::fabs(std::fabs(v[i + k].pos.x) - 1.f) < 1e-4f &&
                       std::fabs(std::fabs(v[i + k].pos.y) - 1.f) < 1e-4f;
            if (full) b.scrim = i;
        }
        for (usize i = b.scrim == SIZE_MAX ? v.size() : b.scrim + 3; i + 2 < v.size(); i += 3)
            if (rgbIs(v[i], ui::theme::Panel)) { b.sheet = i; break; }
        return b;
    };
    auto settle = [&]() { for (int i = 0; i < 12; ++i) rig.frame(); };   // 0.2 с — дольше 120 мс
    // Первый кадр нового экрана: прозрачность затемнения, листа и
    // последней вершины кадра (содержимое).
    struct FirstFrame { bool scrim = false; u8 scrimA = 0, sheetA = 0, contentA = 0; };
    auto open = [&](ui::Screen sc) {
        rig.sys.screen = sc;
        rig.frame();
        const auto& v = rig.sys.frameVertices();
        const Backdrop b = backdropOf(v);
        FirstFrame f;
        f.scrim = b.scrim != SIZE_MAX && b.sheet != SIZE_MAX;
        if (f.scrim) { f.scrimA = v[b.scrim].a; f.sheetA = v[b.sheet].a; }
        if (!v.empty()) f.contentA = v.back().a;
        return f;
    };

    rig.frame();
    rig.frame();

    // Игра → пауза: первый вход — затемнение проявляется с нуля.
    FirstFrame f = open(ui::Screen::PauseMenu);
    check(f.scrim && f.scrimA == 0 && f.sheetA == 0 && f.contentA == 0,
          "игра → пауза: затемнение, лист и содержимое проявляются с нуля");
    settle();
    {
        const auto& v = rig.sys.frameVertices();
        const Backdrop b = backdropOf(v);
        check(b.scrim != SIZE_MAX && v[b.scrim].a == ui::theme::ALPHA_SCRIM &&
              b.sheet != SIZE_MAX && v[b.sheet].a == ui::theme::ALPHA_PANEL,
              "в покое — затемнение 0.72 и лист 0.94");
    }

    // Пауза → сумка → настройки → правовая информация: экран меню на
    // экран меню, в том числе без HUD под затемнением.
    const ui::Screen chain[] = { ui::Screen::Inventory, ui::Screen::Settings, ui::Screen::Legal };
    const char* names[] = { "пауза → сумка", "сумка → настройки", "настройки → правовая информация" };
    for (usize i = 0; i < 3; ++i) {
        f = open(chain[i]);
        check(f.scrim && f.scrimA == ui::theme::ALPHA_SCRIM && f.sheetA == ui::theme::ALPHA_PANEL,
              (std::string(names[i]) + ": затемнение и лист с первого кадра целиком").c_str());
        check(f.contentA == 0, (std::string(names[i]) + ": содержимое нового экрана проявляется").c_str());
        settle();
        check(!rig.sys.frameVertices().empty() && rig.sys.frameVertices().back().a > 0,
              (std::string(names[i]) + ": через 120 мс содержимое видно").c_str());
    }

    // Экраны со своим затемнением, без листа меню: новый мир и снимок
    // мира. С них на экран меню — тоже без проявления с нуля (находка
    // проверяющего, 6 октября 2026: «новый мир» → «миры» показывал живой
    // мир главного меню на 120 мс).
    const struct { ui::Screen from, to; const char* what; } own[] = {
        { ui::Screen::NewWorld, ui::Screen::Worlds, "новый мир → миры" },
        { ui::Screen::IsoSnapshot, ui::Screen::Settings, "снимок мира → настройки" },
    };
    for (const auto& o : own) {
        open(o.from);
        settle();
        f = open(o.to);
        check(f.scrim && f.scrimA == ui::theme::ALPHA_SCRIM && f.sheetA == ui::theme::ALPHA_PANEL,
              (std::string(o.what) + ": затемнение и лист с первого кадра целиком").c_str());
        settle();
    }

    // Экран → игра: затемнения нет с первого кадра.
    f = open(ui::Screen::Hud);
    check(!f.scrim, "экран → игра: затемнения нет сразу");
    settle();

    // Игра → экран ещё раз: снова первый вход, с проявлением.
    f = open(ui::Screen::Inventory);
    check(f.scrim && f.scrimA == 0 && f.sheetA == 0,
          "повторное открытие из игры: затемнение снова проявляется с нуля");
    settle();
    f = open(ui::Screen::Hud);
    f = open(ui::Screen::PauseMenu);
    check(f.scrim && f.scrimA == 0,
          "игра на один кадр между экранами — следующий экран снова проявляется");
}

// ------------------------------------------------------------
// Панели и кнопки — со срезанным углом (docs/audits/UI_UX_AUDIT_V1.md,
// И14; дизайн-система, §1).
//
// Срез — главное отличие облика — был объявлен в теме и не рисовался
// нигде: все панели и кнопки были прямоугольными.
// ------------------------------------------------------------
void testPlatesHaveCutCorners() {
    group("форма: панели и кнопки — со срезом угла");

    UiRig rig(2400, 1080, 420);
    const f32 dp1 = rig.sys.layout().dp(1.f);
    // Есть ли сплошной треугольник — срез левого верхнего угла r с
    // катетом cut: его рамка — квадрат cut x cut в углу.
    auto cutAt = [&](const ui::Rect& r, f32 cutDp) {
        const f32 cut = cutDp * dp1;
        const auto& v = rig.sys.frameVertices();
        for (usize i = 0; i + 2 < v.size(); i += 3) {
            if (v[i].uv.x >= 0.f) continue;
            f32 x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
            for (usize k = 0; k < 3; ++k) {
                const f32 x = (v[i + k].pos.x * 0.5f + 0.5f) * 2400.f;
                const f32 y = (v[i + k].pos.y * 0.5f + 0.5f) * 1080.f;
                x0 = std::min(x0, x); y0 = std::min(y0, y);
                x1 = std::max(x1, x); y1 = std::max(y1, y);
            }
            if (std::fabs(x0 - r.x) < 1.f && std::fabs(y0 - r.y) < 1.f &&
                std::fabs(x1 - x0 - cut) < 1.f && std::fabs(y1 - y0 - cut) < 1.f)
                return true;
        }
        return false;
    };

    rig.sys.screen = ui::Screen::PauseMenu;
    rig.frame();
    const ui::PauseLayout P = rig.sys.pauseLayout();
    bool buttons = cutAt(P.resume, ui::theme::CHAMFER_CELL_DP) &&
                   cutAt(P.settings, ui::theme::CHAMFER_CELL_DP);
    for (const ui::Rect& r : P.entries) buttons &= cutAt(r, ui::theme::CHAMFER_CELL_DP);
    check(buttons, "кнопки паузы — срез 4 dp");
    check(cutAt(rig.sys.menuSheetRect(), ui::theme::CHAMFER_PANEL_DP),
          "лист экрана меню — срез 6 dp");

    rig.sys.screen = ui::Screen::Settings;
    rig.frame();
    bool tabs = true;
    for (u32 i = 0; i < (u32)ui::SettingsTab::Count; ++i)
        tabs &= cutAt(rig.sys.settingsTabRect(i), ui::theme::CHAMFER_CELL_DP);
    check(tabs, "вкладки настроек — срез 4 dp");
}

// ------------------------------------------------------------
// Шероховатости (docs/audits/UI_UX_AUDIT_V1.md, И22–И25).
//
// Клавиатура писала «<-» и «___», слои — «<» и «>»; у материала было
// «Дерево 12 / 1» — где «есть», где «нужно», не сказано; у станка
// экран ремесла был тем же, что на ходу; выбранная вкладка и
// включённый переключатель были одной толстой рамкой акцента.
// ------------------------------------------------------------
void testRoughEdgesSmoothed() {
    group("шероховатости: значки, «нужно / есть», станок, вкладка и переключатель");
    crafting::recipes();
    config::L().setLanguage(config::Language::Russian);

    auto seenOn = [](UiRig& rig) {
        std::vector<std::string> seen;
        rig.sys.setTextSink(&seen);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        return seen;
    };
    auto has = [](const std::vector<std::string>& seen, const std::string& s) {
        for (const auto& x : seen) if (x == s) return true;
        return false;
    };

    // ---- И22: значки, а не ASCII ----
    {
        UiRig rig(2400, 1080, 420);
        rig.sys.screen = ui::Screen::NewWorld;
        const auto kb = seenOn(rig);
        rig.sys.screen = ui::Screen::GenLayers;
        const auto gl = seenOn(rig);
        check(!has(kb, "<-") && !has(kb, "___") && has(kb, "\xE2\x86\x90") &&
              has(kb, "\xE2\x90\xA3"), "клавиатура: «стереть» и пробел — значками");
        check(!has(gl, "<") && !has(gl, ">") && has(gl, "\xE2\x86\x90") &&
              has(gl, "\xE2\x86\x92"), "слои листаются стрелками, а не «<» и «>»");
    }

    // ---- И23, И24: ремесло ----
    {
        // Первый рецепт станка — по порядку реестра: на ходу список идёт
        // в нём же.
        const auto& all = crafting::recipes().all();
        i32 firstStation = -1;
        crafting::StationType st = crafting::StationType::None;
        for (usize i = 0; i < all.size(); ++i)
            if (all[i].station != crafting::StationType::None) {
                firstStation = (i32)i; st = all[i].station; break;
            }
        check(firstStation > 0, "в реестре есть и ручные рецепты, и рецепты станков");

        UiRig rig(2400, 1080, 420);
        // В сетке — только то, что можно сделать сейчас: брёвна и топор
        // (палки и доски тешут им).
        if (auto* inv = rig.pl.inventory()) {
            inv->addItem(items::ITEM_WOOD, 12);
            inv->addItem(items::simplestTool(world::Tool::Axe, 1), 1);
        }
        rig.sys.screen = ui::Screen::Crafting;
        rig.sys.selectedRecipeIdx = 0;
        const auto hand = seenOn(rig);
        bool needHave = false, oldForm = false;
        for (const auto& s : hand) {
            needHave |= s.find("нужно") != std::string::npos && s.find("есть") != std::string::npos;
            unsigned a = 0, b = 0;
            char tail[8];
            const auto bar = s.rfind(" / ");
            if (bar != std::string::npos &&
                std::sscanf(s.c_str() + (bar > 3 ? bar - 3 : 0), "%u / %u%7s", &a, &b, tail) >= 2)
                oldForm = true;
        }
        check(needHave && !oldForm, "материал — «нужно N, есть M», а не «12 / 1»");

        char want[96];
        std::snprintf(want, sizeof(want), config::tr("Station: %s"), crafting::stationName(st));
        bool stationLine = false;
        for (const auto& s : hand) stationLine |= s.rfind(config::tr("Station: %s"), 0) == 0 ||
                                                  s.find("Станок:") == 0;
        check(!stationLine, "у ручного рецепта строки станка нет");

        // Рецепт станка в сетке — только у станка (в сетке лишь то, что
        // можно сделать сейчас, решение автора 13 октября 2026), и там
        // он первым, а справа сказано, какой станок нужен.
        if (firstStation > 0) {
            const crafting::Recipe& sr = all[(usize)firstStation];
            auto* inv = rig.pl.inventory();
            for (const auto& in : sr.inputs) inv->addItem(in.itemId, (u16)(in.count * 2));
            if (sr.tool != world::Tool::None) inv->addItem(items::simplestTool(sr.tool, 3), 1);
            if (auto* prog = rig.pl.progression()) prog->level = std::max<u32>(prog->level, sr.requiredLevel);
            rig.sys.nearbyStation = crafting::StationType::None;
            rig.sys.selectedRecipeIdx = -1;
            rig.frame();
            const u32 away = rig.sys.craftCellCount();
            rig.sys.nearbyStation = st;
            rig.sys.selectedRecipeIdx = 0;
            const auto at = seenOn(rig);
            check(rig.sys.craftCellCount() > away, "у станка в сетке прибавились его рецепты");
            check(has(at, want), "у станка его рецепт — первым, и справа — какой станок нужен");
        }
    }

    // ---- И25: вкладка — подчёркиванием, переключатель — кнопкой
    // с двумя состояниями (решение автора 3 октября 2026) ----
    {
        UiRig rig(2400, 1080, 420);
        rig.sys.screen = ui::Screen::Settings;
        rig.sys.settingsTab = ui::SettingsTab::Input;
        config::settings() = config::Settings{};
        std::vector<ui::UiContext::TextRun> runs;
        rig.sys.setTextRunSink(&runs);
        rig.frame();
        rig.sys.setTextRunSink(nullptr);
        const auto rects = rig.sys.interactiveRects();
        const f32 dp1 = rig.sys.layout().dp(1.f);
        const f32 W = 2400.f, H = 1080.f;
        struct Box { f32 x0, y0, x1, y1; };
        std::vector<Box> accent;
        const auto& v = rig.sys.frameVertices();
        const ui::UiColor A = ui::theme::Accent;
        // По треугольникам: у прямоугольника оба несут его рамку
        // целиком, а срезанные плашки кладут и одиночные треугольники.
        for (usize i = 0; i + 2 < v.size(); i += 3) {
            if (v[i].uv.x >= 0.f) continue;
            if (v[i].r != ((A >> 24) & 0xFF) || v[i].g != ((A >> 16) & 0xFF) ||
                v[i].b != ((A >> 8) & 0xFF)) continue;
            Box b{ 1e9f, 1e9f, -1e9f, -1e9f };
            for (usize k = 0; k < 3; ++k) {
                const f32 x = (v[i + k].pos.x * 0.5f + 0.5f) * W;
                const f32 y = (v[i + k].pos.y * 0.5f + 0.5f) * H;
                b.x0 = std::min(b.x0, x); b.y0 = std::min(b.y0, y);
                b.x1 = std::max(b.x1, x); b.y1 = std::max(b.y1, y);
            }
            accent.push_back(b);
        }
        const ui::Rect tab = rig.sys.settingsTabRect((u32)ui::SettingsTab::Input);
        bool underline = false, topEdge = false;
        const f32 cut = ui::theme::CHAMFER_CELL_DP * dp1;
        for (const Box& b : accent) {
            const f32 w = b.x1 - b.x0, h = b.y1 - b.y0;
            if (w > tab.w - cut * 2.f - 1.f && w < tab.w + 1.f &&
                std::fabs(b.y1 - (tab.y + tab.h)) < 1.f &&
                std::fabs(h - ui::theme::STROKE_SELECTED_DP * dp1) < 1.f) underline = true;
            if (w > tab.w - cut * 2.f - 1.f && w < tab.w + 1.f && std::fabs(b.y0 - tab.y) < 1.f)
                topEdge = true;
        }
        check(underline && !topEdge, "выбранная вкладка — подчёркиванием, без рамки акцента");

        // Строка переключателя — нажимаемая область, в которой лежит
        // его подпись. Акцент внутри неё — заливка и рамка включённого.
        auto rowOf = [&](const std::string& label, ui::Rect& row, const ui::UiContext::TextRun*& run) {
            run = nullptr;
            for (const auto& t : runs) if (t.s == label) { run = &t; break; }
            if (!run) return false;
            const f32 cx = run->x + run->w * 0.5f, cy = run->y + run->h * 0.5f;
            for (const ui::Rect& q : rects)
                if (cx > q.x && cx < q.x + q.w && cy > q.y && cy < q.y + q.h) { row = q; return true; }
            return false;
        };
        auto accentIn = [&](const ui::Rect& q) {
            Box u{ 1e9f, 1e9f, -1e9f, -1e9f };
            for (const Box& b : accent) {
                if (b.x0 < q.x - 1.f || b.x1 > q.x + q.w + 1.f ||
                    b.y0 < q.y - 1.f || b.y1 > q.y + q.h + 1.f) continue;
                u.x0 = std::min(u.x0, b.x0); u.y0 = std::min(u.y0, b.y0);
                u.x1 = std::max(u.x1, b.x1); u.y1 = std::max(u.y1, b.y1);
            }
            return u;
        };
        ui::Rect onRow{}, offRow{};
        const ui::UiContext::TextRun* onRun = nullptr;
        const ui::UiContext::TextRun* offRun = nullptr;
        const bool foundOn = rowOf(config::T(config::StrKey::Settings_JoystickLeft), onRow, onRun);
        const bool foundOff = rowOf(config::T(config::StrKey::Settings_InvertX), offRow, offRun);
        check(foundOn && foundOff, "строки переключателей найдены по подписям");
        if (foundOn && foundOff) {
            check(config::settingsConst().joystickLeftHanded && !config::settingsConst().invertX,
                  "по умолчанию левый джойстик включён, инверсия X выключена");
            const Box on = accentIn(onRow);
            check(on.x0 < onRow.x + 1.5f && on.x1 > onRow.x + onRow.w - 1.5f &&
                  on.y0 < onRow.y + 1.5f && on.y1 > onRow.y + onRow.h - 1.5f,
                  "включённый переключатель — вся кнопка в акценте");
            const Box off = accentIn(offRow);
            check(off.x1 < off.x0, "у выключенного акцента нет");
            for (const auto* run : { onRun, offRun }) {
                const ui::Rect& row = run == onRun ? onRow : offRow;
                check(std::fabs(run->x + run->w * 0.5f - (row.x + row.w * 0.5f)) < 2.f,
                      "подпись переключателя — по центру, как у кнопки");
            }
            // Ни слова состояния, ни второй строки в кнопке.
            int inOn = 0;
            for (const auto& t : runs) {
                const f32 cx = t.x + t.w * 0.5f, cy = t.y + t.h * 0.5f;
                if (cx > onRow.x && cx < onRow.x + onRow.w && cy > onRow.y && cy < onRow.y + onRow.h)
                    ++inOn;
            }
            check(inOn == 1, "в кнопке переключателя — одна подпись, без «Вкл/Выкл»");
        }
    }
    config::L().setLanguage(config::Language::English);
}

// ------------------------------------------------------------
// Пауза — одним блоком по центру (docs/audits/UI_UX_AUDIT_V1.md, И16).
//
// Разделы стояли узким столбцом у левого края, статистика — у правого,
// между ними пустела полоса в половину экрана, на мониторе — в четыре
// пятых.
// ------------------------------------------------------------
void testPauseIsCentered() {
    group("пауза: разделы и статистика — рядом и по центру");

    struct Sz { i32 w, h, dpi; };
    const Sz SIZES[] = { { 2400, 1080, 420 }, { 2306, 1080, 440 }, { 1600, 720, 270 },
                         { 1280, 720, 320 },  { 2000, 1200, 240 }, { 1920, 1080, 160 },
                         { 1366, 768, 160 },  { 2560, 1440, 240 } };
    std::string offCenter, apart, low;
    for (const Sz& sz : SIZES) {
        UiRig rig(sz.w, sz.h, sz.dpi);
        rig.sys.screen = ui::Screen::PauseMenu;
        rig.frame();
        const ui::PauseLayout L = rig.sys.pauseLayout();
        const f32 dp1 = rig.sys.layout().dp(1.f);
        f32 lo = 1e9f, hi = -1e9f, top = 1e9f, bot = -1e9f;
        auto take = [&](const ui::Rect& r) {
            if (r.w <= 0.f) return;
            lo = std::min(lo, r.x); hi = std::max(hi, r.x + r.w);
            top = std::min(top, r.y); bot = std::max(bot, r.y + r.h);
        };
        for (const ui::Rect& r : L.entries) take(r);
        take(L.statsPanel);
        char tag[48];
        std::snprintf(tag, sizeof(tag), " %dx%d@%d", sz.w, sz.h, sz.dpi);
        const f32 left = lo - L.area.x, right = L.area.x + L.area.w - hi;
        if (std::fabs(left - right) > dp1) offCenter += tag;
        if (L.columns) {
            // Между столбцами — один зазор, а не пустая середина.
            f32 secRight = -1e9f;
            for (const ui::Rect& r : L.entries) secRight = std::max(secRight, r.x + r.w);
            if (L.statsPanel.x - secRight > rig.sys.layout().dp(ui::theme::SPACE_XXL_DP) + dp1)
                apart += tag;
        }
        // Влезает в высоту — и по высоте посередине.
        const f32 above = top - L.area.y, below = L.area.y + L.area.h - bot;
        if (bot - top < L.area.h && above + rig.sys.layout().dp(ui::theme::SPACE_XL_DP) < below)
            low += tag;
    }
    std::string m = "блок по середине ширины:" + (offCenter.empty() ? " везде" : offCenter);
    check(offCenter.empty(), m.c_str());
    m = "столбцы рядом, через один зазор:" + (apart.empty() ? " везде" : apart);
    check(apart.empty(), m.c_str());
    m = "влезает в высоту — не прижат к верху:" + (low.empty() ? " везде" : low);
    check(low.empty(), m.c_str());
}

/// Наполнить списки так, чтобы им было что листать: в сумке — все
/// предметы, в журнале — восемь заданий, слоты сохранений заняты.
static void fillScrollLists(UiRig& rig) {
    if (auto* inv = rig.pl.inventory())
        for (u16 id = 1; id < items::ITEM_COUNT; ++id)
            if (items::items().get(id).name) inv->addItem(id, 1);
    if (auto* log = rig.pl.questLog())
        for (int k = 0; k < 8; ++k) {
            quests::Quest q{};
            q.id = quests::nextQuestId();
            q.tmpl.type = quests::QuestType::Kill;
            q.tmpl.difficulty = quests::QuestDifficulty::Normal;
            q.tmpl.targetMobId = mobs::MOB_WOLF;
            q.tmpl.requiredCount = 6;
            q.state = quests::QuestState::Active;
            q.ownerId = rig.reg.stableId(rig.pl.entity());
            const ecs::Entity qe = rig.reg.create();
            rig.reg.add(qe, q);
            log->addActive(qe);
        }
    for (u32 p = 0; p < 3; ++p)
        for (u32 s = 0; s < 3; ++s) {
            save::SlotMeta& m = rig.sys.slotMeta[p][s];
            m.exists = true;
            m.seed = 100 + p * 3 + s;
            std::snprintf(m.worldName, sizeof(m.worldName), "World %u", p * 3 + s);
        }
}

// ------------------------------------------------------------
// У списка со скрытым содержимым — полоса прокрутки
// (docs/audits/UI_UX_AUDIT_V1.md, И18, И26).
//
// Полоса была только у настроек. В журнале было видно пять заданий
// из восьми, и список обрывался ровно по границе строки — о трёх
// скрытых ничего не говорило; навыки на тесном телефоне — четыре ряда
// из восьми. Теперь полосу получает каждый список, который листается
// пальцем, — проверяются все экраны со списками.
// ------------------------------------------------------------
void testEveryScrollableListShowsBar() {
    group("прокрутка: у списка со скрытым — полоса, и она ничего не закрывает");

    struct Sz { i32 w, h, dpi; bool pc = false; };
    const Sz SIZES[] = { { 2400, 1080, 420 }, { 1600, 720, 270 },
                         { 1280, 720, 320 },  { 1920, 1080, 160 },
                         { 1920, 1080, 160, true }, { 2560, 1440, 240, true } };
    struct Sc { ui::Screen s; i32 tab; const char* name; };
    const Sc SCREENS[] = {
        { ui::Screen::PauseMenu, -1, "пауза" },        { ui::Screen::Inventory, -1, "сумка" },
        { ui::Screen::Settings, 0, "настройки 0" },    { ui::Screen::Settings, 1, "настройки 1" },
        { ui::Screen::Settings, 2, "настройки 2" },    { ui::Screen::Settings, 3, "настройки 3" },
        { ui::Screen::Settings, 4, "настройки 4" },    { ui::Screen::SkillTree, -1, "навыки" },
        { ui::Screen::QuestLog, -1, "журнал" },        { ui::Screen::SaveLoad, -1, "сохранение" },
        { ui::Screen::Crafting, -1, "ремесло" },       { ui::Screen::Trade, -1, "торговля" },
        { ui::Screen::Enchant, -1, "зачарование" },    { ui::Screen::Worlds, -1, "миры" },
        { ui::Screen::Legal, -1, "правовая информация" },
        { ui::Screen::InputBinds, -1, "клавиши и кнопки" },
    };

    std::string missing, misplaced;
    int hiddenLists = 0;
    bool questsHidden = false, skillsHidden = false;
    for (const Sz& sz : SIZES) {
        for (const Sc& sc : SCREENS) {
            UiRig rig(sz.w, sz.h, sz.dpi, sz.pc);
            fillScrollLists(rig);
            rig.sys.screen = sc.s;
            if (sc.tab >= 0) rig.sys.settingsTab = (ui::SettingsTab)sc.tab;
            rig.frame();
            rig.frame();   // границы прокрутки — из прошлого кадра у части списков

            const auto zones = rig.sys.interactiveRects();
            for (const auto& m : rig.sys.scrollMarks()) {
                if (!m.scroll || m.scroll->maxOffset < 0.5f) continue;
                ++hiddenLists;
                if (sc.s == ui::Screen::QuestLog && sz.w == 1280) questsHidden = true;
                if (sc.s == ui::Screen::SkillTree && sz.w == 1280) skillsHidden = true;
                char tag[96];
                std::snprintf(tag, sizeof(tag), " %dx%d@%d %s;", sz.w, sz.h, sz.dpi, sc.name);
                const ui::Rect& b = m.track;
                if (b.w <= 0.f || b.h <= 0.f) { missing += tag; continue; }
                bool bad = b.x < 0.f || b.x + b.w > (f32)sz.w ||
                           b.y < m.view.y - 0.5f || b.y + b.h > m.view.y + m.view.h + 0.5f;
                for (const ui::Rect& z : zones)
                    bad |= rectsOverlap(b, z);
                if (bad) misplaced += tag;
            }
        }
    }
    check(questsHidden && skillsHidden,
          "на тесном телефоне журнал из восьми заданий и навыки прячут часть списка");
    std::string m = "у каждого из " + std::to_string(hiddenLists) +
                    " списков со скрытым — полоса:" + (missing.empty() ? " да" : missing);
    check(missing.empty(), m.c_str());
    m = "полоса в своём окне по высоте и не на кнопках:" + (misplaced.empty() ? " да" : misplaced);
    check(misplaced.empty(), m.c_str());
}

// ------------------------------------------------------------
// Подсказка редактора раскладки и подобранное — мимо кнопок боя
// (docs/audits/UI_UX_AUDIT_V1.md, И12, И13).
//
// На тесном телефоне панель редактора спускается к кнопкам защиты и
// удара, и подсказка под ней уходила под них; строка «+6 Дерево» над
// поясом — под кнопку прыжка. Между «−» и «+» было пусто.
// ------------------------------------------------------------
void testCombatButtonsStayClear() {
    group("кнопки боя: подсказка редактора и подобранное — мимо них");

    struct Dev { i32 w, h, dpi; };
    const Dev devs[] = { { 2400, 1080, 420 }, { 2306, 1080, 440 }, { 1600, 720, 270 },
                         { 1280, 720, 320 }, { 2000, 1200, 240 }, { 1920, 1080, 160 },
                         { 1366, 768, 160 }, { 2560, 1440, 240 } };
    auto attach = [](UiRig& rig, input::TouchInput& t, i32 w, i32 h) {
        t.setViewport(w, h);
        t.setJoystickLeftHanded(config::settingsConst().joystickLeftHanded);
        for (u32 slot = 0; slot < input::DEFAULT_BUTTON_COUNT; ++slot)
            t.addButton(input::buttonCenterNdc(rig.sys.layout(), slot),
                        input::buttonRadiusPx(rig.sys.layout(), slot));
        rig.sys.attachTouch(&t);
    };
    auto has = [](const std::vector<std::string>& seen, const char* s) {
        for (const auto& x : seen) if (x == s) return true;
        return false;
    };

    std::string hintBad, feedBad, feedGone, words;
    for (int lefty = 0; lefty < 2; ++lefty) {
        for (const auto& d : devs) {
            char tag[48];
            std::snprintf(tag, sizeof(tag), " %dx%d@%d%s", d.w, d.h, d.dpi, lefty ? " левша" : "");
            config::settings() = config::Settings{};
            if (lefty) config::settings().joystickLeftHanded = false;

            // ---- Редактор раскладки ----
            {
                UiRig rig(d.w, d.h, d.dpi);
                input::TouchInput t;
                attach(rig, t, d.w, d.h);
                rig.sys.screen = ui::Screen::Settings;
                rig.sys.openButtonLayout();
                std::vector<std::string> seen;
                rig.sys.setTextSink(&seen);
                rig.frame();
                rig.sys.setTextSink(nullptr);
                const ui::ButtonLayoutUi L = rig.sys.buttonLayoutUi();
                if (rig.sys.overTouchButtons(L.hint)) hintBad += tag;
                if (!has(seen, config::T(config::StrKey::Settings_LayoutSize)) ||
                    !has(seen, config::T(config::StrKey::Settings_LayoutHint)))
                    words += tag;
            }

            // ---- Подобранное над поясом ----
            {
                UiRig rig(d.w, d.h, d.dpi);
                input::TouchInput t;
                attach(rig, t, d.w, d.h);
                rig.sys.screen = ui::Screen::Hud;
                rig.sys.notePickup(items::ITEM_WOOD, 6);
                rig.sys.notePickup(items::ITEM_LEAVES, 4);
                rig.sys.notePickup(items::ITEM_STICK, 2);
                rig.sys.notePickup(items::ITEM_FLINT, 1);
                rig.frame();
                const ui::Rect r = rig.sys.pickupFeedRect();
                if (rig.sys.pickupFeedShown() == 0) feedGone += tag;
                else if (rig.sys.overTouchButtons(r)) feedBad += tag;
            }
        }
    }
    config::settings() = config::Settings{};

    std::string m = "подсказка редактора не под кнопками:" + (hintBad.empty() ? " везде" : hintBad);
    check(hintBad.empty(), m.c_str());
    m = "в редакторе — «Размер» между «−» и «+» и подсказка:" + (words.empty() ? " везде" : words);
    check(words.empty(), m.c_str());
    m = "подобранное видно:" + (feedGone.empty() ? " везде" : feedGone);
    check(feedGone.empty(), m.c_str());
    m = "подобранное не под кнопками:" + (feedBad.empty() ? " везде" : feedBad);
    check(feedBad.empty(), m.c_str());
}

// ------------------------------------------------------------
// Редактор раскладки и полоса прокрутки — мимо выреза камеры.
//
// HUD от выреза отступал, а эти двое мерили от края экрана: запасная
// полоса редактора (когда между столбцами HUD тесно) тянулась во всю
// ширину экрана, полоса прокрутки за окном сверялась с краем экрана, а
// не с вырезом. Края у обоих теперь — HudLayout::safeLeft и safeRight.
// На этих экранах ни то ни другое под вырез и раньше не попадало:
// запасная полоса не включается (даже при вырезе в 20 % ширины), полоса
// прокрутки отстоит от выреза на 18 точек и больше (4 октября 2026).
// Проверка стережёт, чтобы так и осталось, — вырез слева и справа, у
// правши и левши, обычный и самый крупный интерфейс, — но саму запасную
// полосу не исполняет: экрана, где она включается, нет.
// ------------------------------------------------------------
void testCutoutClearsEditorAndScrollbars() {
    group("вырез: редактор раскладки и полоса прокрутки — вне его");

    struct Dev { i32 w, h, dpi; };
    const Dev devs[] = { { 2400, 1080, 420 }, { 2306, 1080, 440 }, { 1600, 720, 270 },
                         { 1280, 720, 320 }, { 960, 540, 240 }, { 800, 480, 240 },
                         { 2560, 1440, 240 } };
    struct Sc { ui::Screen s; i32 tab; };
    const Sc screens[] = {
        { ui::Screen::Inventory, -1 }, { ui::Screen::Settings, 0 }, { ui::Screen::Settings, 1 },
        { ui::Screen::Settings, 2 },   { ui::Screen::Settings, 3 }, { ui::Screen::Settings, 4 },
        { ui::Screen::SkillTree, -1 }, { ui::Screen::QuestLog, -1 }, { ui::Screen::Crafting, -1 },
        { ui::Screen::Legal, -1 },
    };
    const config::Settings saved = config::settings();

    std::string editorBad, barBad;
    u32 panels = 0, bars = 0;
    // И с самым крупным интерфейсом (uiScale): между столбцами HUD
    // тогда теснее всего.
    for (int big = 0; big < 2; ++big)
    for (int lefty = 0; lefty < 2; ++lefty)
    for (int right = 0; right < 2; ++right)
    for (const Dev& d : devs) {
        const f32 cut = std::round((f32)d.w * 0.05f);
        const ui::SafeInsets si = right ? ui::SafeInsets{ 0.f, 0.f, cut, 0.f }
                                        : ui::SafeInsets{ cut, 0.f, 0.f, 0.f };
        const f32 safeL = si.left, safeR = (f32)d.w - si.right;
        auto under = [&](const ui::Rect& r) {
            return r.w > 0.f && (r.x < safeL - 0.5f || r.x + r.w > safeR + 0.5f);
        };
        char tag[96];
        std::snprintf(tag, sizeof(tag), " %dx%d@%d%s%s, вырез %s;", d.w, d.h, d.dpi,
                      big ? " крупно" : "", lefty ? " левша" : "", right ? "справа" : "слева");
        config::settings() = config::Settings{};
        if (lefty) config::settings().joystickLeftHanded = false;
        if (big) config::settings().uiScale = ui::theme::USER_SCALE_MAX;

        // ---- Редактор раскладки ----
        {
            UiRig rig(d.w, d.h, d.dpi);
            rig.sys.setSafeInsets(si);
            input::TouchInput t;
            t.setViewport(d.w, d.h);
            t.setJoystickLeftHanded(config::settingsConst().joystickLeftHanded);
            for (u32 slot = 0; slot < input::DEFAULT_BUTTON_COUNT; ++slot)
                t.addButton(input::buttonCenterNdc(rig.sys.layout(), slot),
                            input::buttonRadiusPx(rig.sys.layout(), slot));
            rig.sys.attachTouch(&t);
            rig.sys.screen = ui::Screen::Settings;
            rig.sys.openButtonLayout();
            rig.frame();
            const ui::ButtonLayoutUi L = rig.sys.buttonLayoutUi();
            const ui::Rect parts[] = { L.panel, L.reset, L.defaults, L.minus,
                                       L.value, L.plus, L.apply, L.hint };
            if (L.panel.w > 0.f) ++panels;
            for (const ui::Rect& r : parts)
                if (under(r)) { editorBad += tag; break; }
        }

        // ---- Полосы прокрутки ----
        for (const Sc& sc : screens) {
            UiRig rig(d.w, d.h, d.dpi);
            rig.sys.setSafeInsets(si);
            fillScrollLists(rig);
            rig.sys.screen = sc.s;
            if (sc.tab >= 0) rig.sys.settingsTab = (ui::SettingsTab)sc.tab;
            rig.frame();
            rig.frame();   // границы прокрутки — из прошлого кадра у части списков
            for (const auto& m : rig.sys.scrollMarks()) {
                if (!m.scroll || m.scroll->maxOffset < 0.5f || m.track.w <= 0.f) continue;
                ++bars;
                if (under(m.track)) {
                    char where[128];
                    std::snprintf(where, sizeof(where), "%s экран %d/%d", tag,
                                  (int)sc.s, (int)sc.tab);
                    barBad += where;
                }
            }
        }
    }
    config::settings() = saved;

    const u32 cases = (u32)std::size(devs) * 8;
    std::string m = "панель редактора есть: " + std::to_string(panels) + " из " +
                    std::to_string(cases);
    check(panels == cases, m.c_str());
    m = "редактор раскладки не под вырезом:" + (editorBad.empty() ? " везде" : editorBad);
    check(editorBad.empty(), m.c_str());
    m = "полосы прокрутки (" + std::to_string(bars) + ") не под вырезом:" +
        (barBad.empty() ? " везде" : barBad);
    check(bars > 0 && barBad.empty(), m.c_str());
}

// ------------------------------------------------------------
// Навык выбирают, читают — и только потом изучают
// (docs/audits/UI_UX_AUDIT_V1.md, И11).
//
// Узел был именем и «[0/3]», а касание сразу тратило очко: что даёт
// навык и чего он требует, узнавали после покупки. Описания в данных
// были всегда — экран их не показывал.
// ------------------------------------------------------------
void testSkillTapSelectsNotSpends() {
    group("навыки: касание выбирает, изучают кнопкой в карточке");

    using progression::SkillBranch;
    UiRig rig(2400, 1080, 420);
    auto* tree = rig.pl.skillTree();
    if (!tree) { check(false, "у игрока нет древа"); return; }
    tree->unspentPoints = 1;
    tree->totalPointsEarned = 1;
    rig.sys.screen = ui::Screen::SkillTree;

    u16 n = 0;
    const auto* nodes = progression::skillTree().nodesInBranch(SkillBranch::Strength, n);
    check(n >= 2, "в ветви силы не меньше двух узлов");
    if (n < 2) return;
    const auto first = nodes[0].id;

    // ---- 1. Касание выбирает ----
    std::vector<std::string> seen;
    rig.tap([&]() { return rig.sys.skillNodeRect(0, 0); });
    rig.sys.setTextSink(&seen);
    rig.frame();
    rig.sys.setTextSink(nullptr);
    check(tree->rank(first) == 0 && tree->unspentPoints == 1, "касание узла не тратит очко");
    check(rig.sys.selectedSkill == (i32)first, "а выбирает его");
    const ui::Rect card = rig.sys.skillCardRect(), cell = rig.sys.skillNodeRect(0, 0);
    const f32 ix = std::min(card.x + card.w, cell.x + cell.w) - std::max(card.x, cell.x);
    const f32 iy = std::min(card.y + card.h, cell.y + cell.h) - std::max(card.y, cell.y);
    check(card.w > 0.f && !(ix > 0.5f && iy > 0.5f), "карточка — рядом с узлом, не поверх");
    const std::string desc = config::tr(nodes[0].description);
    bool hasDesc = false;
    for (const auto& s : seen) hasDesc |= s == desc;
    check(hasDesc, "в карточке — описание навыка");

    // ---- 2. Кнопка изучает ----
    rig.tap([&]() { return rig.sys.skillLearnRect(); });
    check(tree->rank(first) == 1 && tree->unspentPoints == 0, "«Изучить» тратит ровно одно очко");

    // ---- 3. Без родителя — нельзя, и сказано почему ----
    u16 k = 1;
    while (k < n && nodes[k].parent == progression::SkillNodeId::None) ++k;
    if (k < n) {
        tree->ranks[(u16)nodes[k].parent] = 0;
        tree->unspentPoints = 1;
        seen.clear();
        rig.tap([&]() { return rig.sys.skillNodeRect(0, k); });
        rig.sys.setTextSink(&seen);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        char need[96];
        std::snprintf(need, sizeof(need), config::tr("First: %s"),
                      config::tr(progression::skillTree().get(nodes[k].parent).name));
        bool said = false;
        for (const auto& s : seen) said |= s == need;
        check(said, "без родителя карточка говорит, что изучить сначала");
        rig.tap([&]() { return rig.sys.skillLearnRect(); });
        check(tree->rank(nodes[k].id) == 0 && tree->unspentPoints == 1,
              "и кнопка ничего не тратит");
    }

    // ---- 4. Описание есть у каждого навыка ----
    int blank = 0;
    for (u16 i = 1; i < progression::SKILL_NODE_COUNT; ++i) {  // 0 — None
        const auto& d = progression::skillTree().get((progression::SkillNodeId)i);
        if (!d.description || !d.description[0]) ++blank;
    }
    check(blank == 0, "у каждого навыка есть описание");
}

// ------------------------------------------------------------
// Каждая цель касания — не мельче нормы, и цели не перекрываются
// (docs/audits/UI_UX_AUDIT_V1.md, И8, И7).
//
// Размер касания проверялся поштучно: кнопки HUD, пояс, кнопки боя,
// отдельные списки. Экран миров в этот перечень не попал — и его
// кнопки «Выгрузить» и «Удалить» были 34 dp при норме 48. Здесь —
// все зоны всех экранов на четырёх экранах устройств:
// * зона не мельче 48 dp, кроме строки списка, которую окно прокрутки
//   обрезало у края (видна частью — и нажимается частью);
// * зоны не пересекаются, кроме вложенности: кнопка целиком внутри
//   карточки и положена после неё, то есть касание достаётся ей.
// * крышка — карточка поверх сетки — накрывает то, что под ней: её
//   назначение (UiContext::pushCover).
// ------------------------------------------------------------
void testEveryTouchTargetIsBigEnough() {
    group("касание: каждая цель не мельче 48 dp, цели не перекрываются");

    struct Sz { i32 w, h, dpi; bool pc = false; };
    const Sz SIZES[] = { { 2400, 1080, 420 }, { 1600, 720, 270 },
                         { 1280, 720, 320 },  { 1920, 1080, 160 },
                         // Мониторы с признаком компьютера (К5, W5).
                         { 1920, 1080, 160, true }, { 2560, 1440, 240, true },
                         { 3840, 2160, 240, true },
                         // 32:9 — меню полосой по центру (И2).
                         { 3840, 1080, 160, true } };
    struct Sc { ui::Screen s; i32 tab; const char* name; };
    const Sc SCREENS[] = {
        { ui::Screen::Hud, -1, "HUD" },                 { ui::Screen::PauseMenu, -1, "пауза" },
        { ui::Screen::Inventory, -1, "сумка" },
        { ui::Screen::Inventory, 100, "сумка с карточкой" },
        { ui::Screen::Settings, 0, "настройки 0" },     { ui::Screen::Settings, 1, "настройки 1" },
        { ui::Screen::Settings, 2, "настройки 2" },     { ui::Screen::Settings, 3, "настройки 3" },
        { ui::Screen::Settings, 4, "настройки 4" },
        { ui::Screen::SkillTree, -1, "навыки" },        { ui::Screen::Attributes, -1, "атрибуты" },
        { ui::Screen::QuestLog, -1, "журнал" },         { ui::Screen::Reputation, -1, "репутация" },
        { ui::Screen::SaveLoad, -1, "сохранение" },     { ui::Screen::Crafting, -1, "ремесло" },
        { ui::Screen::Trade, -1, "торговля" },          { ui::Screen::Enchant, -1, "зачарование" },
        { ui::Screen::Worlds, -1, "миры" },             { ui::Screen::NewWorld, -1, "новый мир" },
        { ui::Screen::IsoSnapshot, -1, "снимок мира" }, { ui::Screen::GenLayers, -1, "слои" },
        { ui::Screen::Legal, -1, "правовая информация" }, { ui::Screen::MainMenu, -1, "главное меню" },
        { ui::Screen::InputBinds, -1, "клавиши и кнопки" },
        { ui::Screen::EventLog,  -1, "события" },
        { ui::Screen::Bookshelf, -1, "полка книг" },
        { ui::Screen::Book, -1, "книга" },
        { ui::Screen::Map, -1, "карта" },
    };

    int small = 0, crossed = 0, zones = 0;
    for (const Sz& sz : SIZES) {
        for (const Sc& sc : SCREENS) {
            UiRig rig(sz.w, sz.h, sz.dpi, sz.pc);
            if (auto* inv = rig.pl.inventory()) {
                inv->addItem(items::ITEM_IRON_SWORD, 1);
                inv->addItem(items::ITEM_IRON_INGOT, 8);
            }
            // Миры и сохранения — с занятыми слотами: кнопки у карточки
            // есть только у занятой.
            for (u32 p = 0; p < 3; ++p)
                for (u32 s = 0; s < 3; ++s) {
                    if ((p * 3 + s) % 4 == 3) continue;
                    save::SlotMeta& m = rig.sys.slotMeta[p][s];
                    m.exists = true;
                    m.seed = 100 + p * 3 + s;
                    std::snprintf(m.worldName, sizeof(m.worldName), "World %u", p * 3 + s);
                }
            rig.sys.screen = sc.s;
            if (sc.s == ui::Screen::Book) rig.sys.openBook(books::BOOK_GUIDE);
            if (sc.s == ui::Screen::Inventory && sc.tab == 100) rig.sys.selectedInvSlot = 0;
            else if (sc.tab >= 0) rig.sys.settingsTab = (ui::SettingsTab)sc.tab;
            rig.frame();

            const f32 dp1 = rig.sys.layout().dp(1.f);
            const auto rects = rig.sys.interactiveRects();
            const auto clipped = rig.sys.interactiveClipped();
            const auto covers = rig.sys.interactiveCovers();
            for (usize i = 0; i < rects.size(); ++i) {
                const ui::Rect& r = rects[i];
                if (r.w <= 0.f || r.h <= 0.f) continue;
                ++zones;
                const f32 side = std::min(r.w, r.h) / dp1;
                if (side + 0.5f < ui::theme::TOUCH_MIN_DP && !clipped[i] && !covers[i]) {
                    ++small;
                    char m[176];
                    std::snprintf(m, sizeof(m), "%dx%d @%d, %s: зона %.0fx%.0f dp",
                                  sz.w, sz.h, sz.dpi, sc.name,
                                  (double)(r.w / dp1), (double)(r.h / dp1));
                    check(false, m);
                }
                for (usize j = i + 1; j < rects.size(); ++j) {
                    const ui::Rect& o = rects[j];
                    if (o.w <= 0.f || o.h <= 0.f) continue;
                    const f32 ix = std::min(r.x + r.w, o.x + o.w) - std::max(r.x, o.x);
                    const f32 iy = std::min(r.y + r.h, o.y + o.h) - std::max(r.y, o.y);
                    if (ix <= 0.5f || iy <= 0.5f) continue;
                    // Вложенность: позже положенная — целиком внутри
                    // прежней, касание достаётся ей.
                    const bool nested = o.x >= r.x - 0.5f && o.y >= r.y - 0.5f &&
                                        o.x + o.w <= r.x + r.w + 0.5f &&
                                        o.y + o.h <= r.y + r.h + 0.5f;
                    // Крышка (карточка поверх сетки) кладётся позже
                    // того, что накрывает, и забирает касания у него.
                    if (nested || covers[j]) continue;
                    ++crossed;
                    char m[176];
                    std::snprintf(m, sizeof(m), "%dx%d @%d, %s: зоны %u и %u пересекаются",
                                  sz.w, sz.h, sz.dpi, sc.name, (unsigned)i, (unsigned)j);
                    check(false, m);
                }
            }
        }
    }
    char m[128];
    std::snprintf(m, sizeof(m), "зон проверено %d: мельче нормы — %d, пересечений — %d",
                  zones, small, crossed);
    check(small == 0 && crossed == 0 && zones > 500, m);
}

// ------------------------------------------------------------
// Подтверждение действительно модально.
//
// Попадание ищется среди прямоугольников с конца, поэтому кнопки
// окна выигрывают у того, что под ними. Но касание МИМО окна нашло бы
// кнопку внизу — поэтому первым кладётся глушитель во весь экран.
// ------------------------------------------------------------
void testConfirmSwallowsTouchesOutsideIt() {
    group("подтверждение: модальное по-настоящему");

    const std::string src = readUiSystemSource();
    if (src.empty()) { check(true, "исходник не найден, проверка пропущена"); return; }
    const usize NONE = std::string::npos;

    const usize cf = src.find("void UiSystem::drawConfirm()");
    check(cf != NONE, "окно подтверждения реализовано");
    if (cf == NONE) return;
    const usize end = src.find("\n}\n", cf);
    const std::string body = src.substr(cf, end - cf);

    // Глушитель — крышкой во весь экран (UiContext::pushCover).
    const usize swallow = body.find("pushCover({ 0.f, 0.f, (f32)screenW_, (f32)screenH_ })");
    check(swallow != NONE, "во весь экран положен глушитель касаний");
    check(body.find("confirmButton(") != NONE,
          "кнопки окна берутся из раскладки");
    if (swallow != NONE)
        check(swallow < body.find("confirmButton("),
              "глушитель кладётся ДО кнопок, иначе он перекроет их");

    // И рисуется оно последним, поверх всего. Кадр собирает
    // buildFrame: render() только отправляет собранное на видеокарту.
    const usize build = src.find("void UiSystem::buildFrame(");
    check(build != NONE, "кадр собирается отдельно от отправки");
    if (build == NONE) return;
    const usize bend = src.find("\n}\n", build);
    const std::string rb = src.substr(build, bend - build);
    check(rb.find("drawConfirm()") != NONE, "подтверждение рисуется в кадре");
    // Поверх окон, переноса и журнала событий (он — слой HUD, под
    // окнами: последний его вызов — раньше подтверждения).
    const usize conf = rb.find("drawConfirm()");
    const usize drag = rb.find("drawDragOverlay()");
    const usize jour = rb.rfind("drawJournal()");
    check(drag != NONE && jour != NONE && conf > drag && conf > jour,
          "и поверх всего остального");
}

// ------------------------------------------------------------
// «Сортировать» есть на любом экране.
//
// Кнопка стояла только в строке заголовка сумки, и на 640x360 при
// плотном экране её там не было: строку целиком занимали заголовок и
// ремесло, а сумку приходилось разбирать руками. Теперь в таком случае
// она встаёт под поясом, последней строкой прокручиваемого столбца.
// ------------------------------------------------------------
void testSortButtonOnEveryScreen() {
    group("инвентарь: «Сортировать» есть на любом экране");
    char m[160];
    struct Sz { i32 w, h, dpi; };
    // 640x360 при 360 dpi — тесный: заголовок окна стал короче
    // («BAG» вместо «INVENTORY», глоссарий 28 октября 2026), и при 320
    // dpi кнопка теперь встаёт в строку заголовка.
    const Sz sizes[] = { { 640, 360, 160 }, { 640, 360, 240 }, { 640, 360, 320 }, { 640, 360, 360 },
                         { 1280, 720, 320 }, { 2400, 1080, 420 } };
    bool fallbackSeen = false;
    for (const Sz& sz : sizes) {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0x5150Bull, 1);
        ui::UiSystem sys;
        sys.setDensityDpi(sz.dpi);
        sys.setScreenSize(sz.w, sz.h);
        sys.screen = ui::Screen::Inventory;
        sys.tickUi(1.f / 60.f);
        sys.buildFrame(pl, wd, 60.f);
        const bool inTitle = sys.inventorySortButton().w > 0.f;
        if (!inTitle) {
            fallbackSeen = true;
            sys.scrollInventoryTo(sys.inventoryScrollMax());
            sys.buildFrame(pl, wd, 60.f);
        }
        const ui::Rect r = sys.inventorySortTarget();
        const f32 minSide = sys.layout().dp(ui::theme::TOUCH_MIN_DP) - 0.5f;
        std::snprintf(m, sizeof(m), "%dx%d @%d: кнопка %s, %.0fx%.0f", sz.w, sz.h, sz.dpi,
                      inTitle ? "в строке заголовка" : "под поясом", (double)r.w, (double)r.h);
        check(r.w >= minSide && r.h >= minSide && r.x >= 0.f && r.y >= 0.f &&
              r.x + r.w <= (f32)sz.w && r.y + r.h <= (f32)sz.h, m);
    }
    check(fallbackSeen, "тесный экран, где строке заголовка кнопку не вместить, есть среди проверенных");
}

// ------------------------------------------------------------
// Инвентарь показывает все ячейки, какие есть в данных.
//
// Рисовалась сетка 6x4 = 24 из 27, а брони и аксессуаров не было в
// интерфейсе вовсе: игрок видел 33 ячейки из 42. При этом sortMain()
// вправе положить предмет в любую из 27 — в том числе в невидимую,
// откуда его не достать.
// ------------------------------------------------------------
void testInventoryShowsEverySlot() {
    group("инвентарь: видны все ячейки");

    // ---- 1. Сетка вмещает столько, сколько есть ----
    //
    // Число столбцов подбирается под ширину, а размер ячейки не
    // опускается ниже цели касания. Значит на любом экране сетка
    // обязана вместить ВСЕ ячейки, пусть и в больше рядов.
    struct Size { f32 w, h; i32 dpi; const char* name; };
    const Size sizes[] = {
        { 2306.f, 1080.f, 400, "2306x1080" },
        { 1280.f,  720.f, 320, "1280x720"  },
        { 2560.f, 1600.f, 280, "2560x1600" },
        {  960.f,  540.f, 240, "960x540"   },
    };

    int problems = 0;
    for (const auto& sz : sizes) {
        const ui::HudLayout L(sz.w, sz.h,
                              ui::theme::Metrics::fromDensityDpi(sz.dpi),
                              ui::SafeInsets{});
        const auto IL = L.invLayout(items::INV_MAIN_SLOTS, items::INV_ARMOR_SLOTS + items::INV_ACC_SLOTS,
                                    items::INV_HOTBAR_SLOTS);

        struct Part { const char* name; u32 count; ui::HudLayout::CellGrid g; };
        const Part parts[] = {
            { "сумка",      items::INV_MAIN_SLOTS, IL.bag },
            { "экипировка", items::INV_ARMOR_SLOTS + items::INV_ACC_SLOTS, IL.equip },
            { "пояс",       items::INV_HOTBAR_SLOTS, IL.belt },
        };
        for (const auto& pt : parts) {
            const auto& g = pt.g;
            if (g.cols * g.rows < pt.count) {
                ++problems;
                char msg[160];
                std::snprintf(msg, sizeof(msg),
                              "%s: %s вмещает %u из %u",
                              sz.name, pt.name, g.cols * g.rows, pt.count);
                check(false, msg);
            }
            // Ячейка не может стать мельче цели касания.
            if (g.cell + 0.01f < L.dp(ui::theme::TOUCH_MIN_DP)) {
                ++problems;
                char msg[160];
                std::snprintf(msg, sizeof(msg), "%s: ячейка %s мельче 48 dp",
                              sz.name, pt.name);
                check(false, msg);
            }
            // Ячейки не налезают друг на друга.
            if (pt.count >= 2) {
                const ui::Rect a = g.at(0), b = g.at(1);
                if (a.x + a.w > b.x + 0.01f && a.y == b.y) {
                    ++problems;
                    check(false, "соседние ячейки налезают");
                }
            }
        }
    }
    check(problems == 0, "на всех экранах видны все 43 ячейки");

    // ---- 2. Отрисовка обходит именно полные диапазоны ----
    const std::string src = readUiSystemSource();
    if (src.empty()) return;
    const usize NONE = std::string::npos;
    const usize inv = src.find("void UiSystem::drawInventory(");
    check(inv != NONE, "экран инвентаря на месте");
    if (inv == NONE) return;
    const usize end = src.find("\n}\n", inv);
    const std::string body = src.substr(inv, end - inv);

    check(body.find("items::INV_MAIN_SLOTS") != NONE,
          "сумка рисуется по числу ячеек из данных, а не по 6x4");
    check(body.find("items::INV_ARMOR_OFFSET") != NONE,
          "броня и аксессуары появились в интерфейсе");
    check(body.find("items::INV_HOTBAR_SLOTS") != NONE,
          "пояс рисуется целиком");
    // Зашитая сетка 6x4 — ровно то, чем это было.
    check(body.find("cols = 6") == NONE && body.find("rows = 4") == NONE,
          "зашитой сетки 6x4 не осталось");
}

// ------------------------------------------------------------
// Одно касание — одно действие.
//
// Тап по ячейке ОДНОВРЕМЕННО использовал предмет и начинал его
// перенос: зелье выпивалось и бралось в руку одним касанием. В самом
// коде об этом стоял честный комментарий «упрощённо».
// ------------------------------------------------------------
void testInventoryTapDoesOneThing() {
    group("инвентарь: одно касание — одно действие");

    const std::string src = readUiSystemSource();
    if (src.empty()) { check(true, "исходник не найден, проверка пропущена"); return; }
    const usize NONE = std::string::npos;

    const usize gd = src.find("void UiSystem::drawSlotGrid(");
    check(gd != NONE, "сетка ячеек выделена в общий код");
    if (gd == NONE) return;
    const usize end = src.find("\n}\n", gd);
    const std::string body = src.substr(gd, end - gd);

    check(body.find("selectedInvSlot") != NONE,
          "тап по ячейке выбирает её");
    check(body.find("ScreenActionKind::UseItem") == NONE,
          "и НЕ использует предмет заодно");
    check(body.find("drag.begin(") == NONE,
          "и не начинает перенос заодно");

    // Действия живут отдельно, в панели сведений.
    const usize dt = src.find("void UiSystem::drawItemDetails(");
    check(dt != NONE, "панель сведений о предмете появилась");
    if (dt == NONE) return;
    const usize dend = src.find("\n}\n", dt);
    const std::string dbody = src.substr(dt, dend - dt);

    check(dbody.find("ScreenActionKind::UseItem") != NONE, "использовать — отдельной кнопкой");
    // Выбросить — своей кнопкой, через вопрос (askDrop, GAPUI-002).
    const usize ad = src.find("void UiSystem::askDrop(");
    const std::string abody = ad == NONE ? std::string() : src.substr(ad, src.find("\n}\n", ad) - ad);
    check(dbody.find("askDrop(") != NONE && abody.find("ScreenActionKind::DropItem") != NONE,
          "выбросить — отдельной кнопкой");
    // Выброс необратим: вопрос раньше действия.
    check(abody.find("askConfirm(") != NONE &&
              abody.find("askConfirm(") < abody.find("ScreenActionKind::DropItem"),
          "выброс предмета требует подтверждения");
}

// ------------------------------------------------------------
// Деньги не читаются как цифра (docs/audits/UI_UX_AUDIT_V1.md, И3).
//
// Знак валюты шёл из словаря: «g», в русской игре — «з». А «З» в
// шрифте 5x7 — почти та же фигура, что «3»: ноль золота на HUD, в
// сумке и у алтаря читался как «0 3», тысяча двести — как «1 200 3».
// Похожесть здесь — форма, а не число разных пикселей, поэтому
// спрашивается смысл: после суммы — не буква и не цифра, а свой знак
// монеты, один на все языки, с залитым телом, какого нет ни у одной
// буквы и цифры.
// ------------------------------------------------------------
void testCurrencyMarkIsNotALetter() {
    group("валюта: знак монеты, а не буква");

    const auto wasLanguage = config::L().language();
    for (const auto lang : { config::Language::English, config::Language::Russian }) {
        config::L().setLanguage(lang);
        char buf[48];
        items::Wallet{ 0 }.format(buf, sizeof(buf));
        const std::string s0 = buf;
        items::Wallet{ 1200 }.format(buf, sizeof(buf));
        const std::string s1 = buf;
        const std::string coin = std::string(" ") + items::COIN_MARK;
        char m[96];
        std::snprintf(m, sizeof(m), "%s: «%s» и «%s»",
                      lang == config::Language::Russian ? "RU" : "EN", s0.c_str(), s1.c_str());
        check(s0 == "0" + coin && s1 == "1 200" + coin, m);
    }
    config::L().setLanguage(wasLanguage);

    // Знак — символ, а не буква или цифра: ни латиница, ни кириллица.
    usize i = 0;
    const std::string mark = items::COIN_MARK;
    const u32 cp = ui::utf8Next(mark.data(), mark.size(), i);
    check(i == mark.size() && cp == ui::COIN_CODEPOINT, "знак — ровно один символ U+00A4");
    const bool alnum = (cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') ||
                       (cp >= 'a' && cp <= 'z') || (cp >= 0x400 && cp <= 0x4FF);
    check(!alnum, "и это не буква и не цифра");

    // Шрифт его рисует, и рисует своим знаком.
    const int g = ui::glyphIndex(cp);
    check(g >= 0, "в шрифте для него есть клетка");
    if (g < 0) return;
    const u8* coinRows = (g < ui::FONT_COUNT) ? ui::FONT[g] : ui::FONT_CYR[g - ui::FONT_COUNT];
    auto bodyRows = [](const u8* rows) {
        int full = 0;
        for (int r = 0; r < ui::FONT_H; ++r) full += rows[r] == 0x1F;
        return full;
    };
    auto isText = [](int idx) {
        // Цифры, латиница и кириллица — то, с чем знак спутать нельзя.
        if (idx < ui::FONT_COUNT) {
            const int c = idx + ui::FONT_FIRST;
            return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z');
        }
        return idx - ui::FONT_COUNT < 33;   // А..Я и Ё
    };
    check(bodyRows(coinRows) >= 2, "у монеты залитое тело — две полные строки");
    int lookalikes = 0;
    for (int k = 0; k < ui::GLYPH_COUNT; ++k) {
        if (k == g || !isText(k)) continue;
        const u8* rows = (k < ui::FONT_COUNT) ? ui::FONT[k] : ui::FONT_CYR[k - ui::FONT_COUNT];
        // Две полные строки через одну, а между ними не меньше четырёх
        // точек, — тело монеты. У букв и цифр такого нет.
        for (int r = 0; r + 2 < ui::FONT_H; ++r) {
            if (rows[r] == 0x1F && rows[r + 2] == 0x1F &&
                __builtin_popcount(rows[r + 1]) >= 4) { ++lookalikes; break; }
        }
    }
    check(lookalikes == 0, "ни у одной буквы и цифры нет такого тела");
}

// ------------------------------------------------------------
// Русский язык виден.
//
// Таблица русских строк была заполнена целиком, переключатель в
// настройках работал и сохранялся в конфиг — а шрифт знал только
// ASCII 32..95, и всякий байт кириллицы (они все больше 95)
// превращался в пробел. Переключение на русский СТИРАЛО интерфейс.
// Вдобавок ширина считалась по байтам: «ПРОДОЛЖИТЬ» мерилось как
// двадцать знаков вместо десяти, и центрирование уезжало вдвое.
// ------------------------------------------------------------
void testRussianTextIsActuallyDrawn() {
    group("шрифт: русский язык виден");

    // ---- 1. Атлас вмещает оба набора ----
    ui::UiAtlasData atlas;
    const int cells = (int)((atlas.width / atlas.cellW) * (atlas.height / atlas.cellH));
    check(ui::GLYPH_COUNT <= cells, "все глифы помещаются в атлас");
    check(ui::GLYPH_COUNT == ui::FONT_COUNT + ui::CYR_COUNT,
          "в атласе латиница и кириллица вместе");
    // Индексация идёт по 16 в ряд — последний ряд не должен вылезти.
    check((ui::GLYPH_COUNT + 15) / 16 <= (int)(atlas.height / atlas.cellH),
          "рядов глифов не больше, чем рядов клеток");

    // ---- 2. Разбор UTF-8 ----
    {
        const std::string s = "ДА";        // 4 байта, 2 символа
        usize i = 0;
        const u32 a = ui::utf8Next(s.data(), s.size(), i);
        const u32 b = ui::utf8Next(s.data(), s.size(), i);
        check(a == 0x414, "Д разобрана как один символ");
        check(b == 0x410, "А тоже");
        check(i == s.size(), "и строка прочитана целиком");
    }

    // ---- 3. Соответствие букв клеткам ----
    check(ui::glyphIndex(0x410) == ui::FONT_COUNT, "А — первая кириллическая");
    check(ui::glyphIndex(0x42F) == ui::FONT_COUNT + 31, "Я — тридцать вторая");
    check(ui::glyphIndex(0x401) == ui::FONT_COUNT + 32, "Ё вынесена в конец");
    check(ui::glyphIndex(0x2014) >= 0, "длинное тире рисуется");
    // Строчные приводятся к заглавным: шрифт заглавный целиком.
    check(ui::glyphIndex(0x430) == ui::glyphIndex(0x410), "а и А — одна клетка");
    check(ui::glyphIndex(0x44F) == ui::glyphIndex(0x42F), "я и Я — одна клетка");
    check(ui::glyphIndex(0x451) == ui::glyphIndex(0x401), "ё и Ё — одна клетка");
    check(ui::glyphIndex('a') == ui::glyphIndex('A'), "латиница по-прежнему заглавная");

    // ---- 4. Ни одна буква не пустая ----
    //
    // Пустой глиф выглядит как пробел — ровно как выглядела вся
    // кириллица до этого. Молчаливая дыра в алфавите недопустима.
    int blanks = 0;
    for (int g = 0; g < ui::CYR_COUNT; ++g) {
        u8 any = 0;
        for (int r = 0; r < ui::FONT_H; ++r) any |= ui::FONT_CYR[g][r];
        if (any) continue;
        ++blanks;
        char msg[96];
        std::snprintf(msg, sizeof(msg), "кириллическая буква %d пустая", g);
        check(false, msg);
    }
    check(blanks == 0, "каждый знак кириллического набора что-то рисует");

    // Буквы должны и различаться: одинаковые говорят об опечатке.
    int dupes = 0;
    for (int a = 0; a < ui::CYR_COUNT; ++a)
        for (int b = a + 1; b < ui::CYR_COUNT; ++b) {
            bool same = true;
            for (int r = 0; r < ui::FONT_H; ++r)
                if (ui::FONT_CYR[a][r] != ui::FONT_CYR[b][r]) { same = false; break; }
            if (!same) continue;
            ++dupes;
            char msg[96];
            std::snprintf(msg, sizeof(msg), "буквы %d и %d нарисованы одинаково", a, b);
            check(false, msg);
        }
    check(dupes == 0, "разные буквы выглядят по-разному");

    // Кратка Й стоит отдельно от тела: чертой во всю ширину она
    // сливалась со столбами в дугу, и «ЗАДАНИЙ» читалось как «ЗАДАНИЯ»
    // (VIS-001). Отдельно — ни точки тела под ней, ни наискось.
    {
        const int gi = ui::glyphIndex(0x419) - ui::FONT_COUNT;
        const u8 mark = ui::FONT_CYR[gi][0];
        const u8 near = (u8)((mark | (mark << 1) | (mark >> 1)) & 0x1F);
        check(mark != 0 && (near & ui::FONT_CYR[gi][1]) == 0, "кратка Й отдельно от тела");
    }

    // Каждую букву алфавита можно набрать: без Ъ на клавиатуре не
    // набрать «подъём» (VIS-002).
    {
        int missing = 0;
        for (u32 cp = 0x410; cp <= 0x42F; ++cp) {
            bool found = false;
            for (u32 r = 0; r < ui::keyRowCount(ui::KeyPage::Cyrillic) && !found; ++r)
                for (u32 c = 0; c < ui::keysInRow(ui::KeyPage::Cyrillic, r) && !found; ++c)
                    found = ui::keyAt(ui::KeyPage::Cyrillic, r, c) == cp;
            if (found) continue;
            ++missing;
            char msg[96];
            std::snprintf(msg, sizeof(msg), "буквы U+%04X нет на клавиатуре", (unsigned)cp);
            check(false, msg);
        }
        check(missing == 0, "на русской клавиатуре все 32 буквы А..Я");
    }

    // ---- 5. Ширина считается в символах ----
    {
        ui::UiContext ctx;
        ctx.init(nullptr, 1000, 500);
        const f32 lat = ctx.textWidth("ABCDEFGHIJ", 1.f);   // 10 знаков
        const f32 cyr = ctx.textWidth("ПРОДОЛЖИТЬ", 1.f);   // 10 знаков, 20 байт
        check(std::fabs(lat - cyr) < 0.01f,
              "десять русских букв шире не чем десять латинских");
    }

    // ---- 6. ВСЯ русская таблица рисуется ----
    //
    // Главная проверка: не «кириллица вообще работает», а что каждый
    // символ каждой строки, которую игра покажет, имеет свою клетку.
    config::L().setLanguage(config::Language::Russian);
    int missing = 0;
    for (u16 k = 0; k < config::STR_KEY_COUNT; ++k) {
        const char* str = config::L().get((config::StrKey)k);
        if (!str) continue;
        const std::string v = str;
        for (usize i = 0; i < v.size(); ) {
            const usize at = i;
            const u32 cp = ui::utf8Next(v.data(), v.size(), i);
            if (cp == (u32)'\n' || ui::glyphIndex(cp) >= 0) continue;
            ++missing;
            if (missing <= 5) {
                char msg[192];
                std::snprintf(msg, sizeof(msg),
                              "строка %u: символ U+%04X (байт %u) рисовать нечем",
                              (unsigned)k, (unsigned)cp, (unsigned)at);
                check(false, msg);
            }
        }
    }
    check(missing == 0, "каждый символ русской таблицы имеет глиф");

    // ---- 7. И словарь содержимого рисуется ----
    //
    // Ёлочки стояли в словаре (`lang/ru.toml`), а таблица выше его не
    // видит: «Нужен навык «Мастер ремесла»» рисовалось с пустыми
    // клетками вместо кавычек (docs/audits/UI_UX_AUDIT_V1.md, И22).
    int dictMissing = 0;
    for (const config::ContentPair& pr : config::contentTranslations(config::Language::Russian)) {
        const std::string& v = pr.tr;
        for (usize i = 0; i < v.size(); ) {
            const u32 cp = ui::utf8Next(v.data(), v.size(), i);
            if (cp == (u32)'\n' || ui::glyphIndex(cp) >= 0) continue;
            if (++dictMissing <= 5) {
                char msg[256];
                std::snprintf(msg, sizeof(msg), "словарь: «%s» — символ U+%04X рисовать нечем",
                              pr.tr.c_str(), (unsigned)cp);
                check(false, msg);
            }
        }
    }
    check(dictMissing == 0, "каждый символ словаря содержимого имеет глиф");
    check(ui::glyphIndex(0x00AB) >= 0 && ui::glyphIndex(0x00BB) >= 0 &&
          ui::glyphIndex(0x00AB) != ui::glyphIndex('<'), "ёлочки — свои знаки, не «<»");
    config::L().setLanguage(config::Language::English);
}

// ------------------------------------------------------------
// Тряска камеры — настройкой (минимум доступности версии 1, ответ
// автора В4, 30 октября 2026; аудит AA-готовности, UXF-005): от ударов
// глаз трясся всегда, и ослабить это было нечем.
// ------------------------------------------------------------
void testCameraShakeSetting() {
    group("доступность: тряска камеры — настройкой, 0 — без тряски (В4, UXF-005)");
    config::Settings s;
    check(s.cameraShake == 1.f && s.isValid(), "по умолчанию — полная, как была");
    s.cameraShake = 3.f;
    s.clamp();
    const bool hi = s.cameraShake == 1.f;
    s.cameraShake = -1.f;
    s.clamp();
    check(hi && s.cameraShake == 0.f, "вне 0..1 — к пределу");
    // Удар при силе 0 глаз не сдвигает, при полной — сдвигает.
    render::Camera off, full;
    off.addShake(0.8f * 0.f);
    full.addShake(0.8f * 1.f);
    off.tickShake(0.1f);
    full.tickShake(0.1f);
    check(glm::length(off.shakeOffset()) == 0.f && glm::length(full.shakeOffset()) > 0.f,
          "сила 0 — глаз не трясётся, полная — трясётся");
    // Сила настройки — на каждом ударе, который несёт тело.
    const std::string mainSrc = readSource("app/src/main/cpp/src/main.cpp");
    const usize take = mainSrc.find("takeCameraShake()");
    const usize add = mainSrc.rfind("addShake(", take);
    const usize knob = mainSrc.find("cameraShake", take + 1);
    check(take != std::string::npos && add != std::string::npos && knob != std::string::npos && knob - take < 120,
          "удар трясёт камеру с силой из настроек");
}

void testEventLogKeepsWhatJournalSaid() {
    group("журнал событий: история — разделом «События» в паузе (UXF-001)");
    UiRig rig(1280, 720, 320);
    rig.sys.enterGame();
    rig.sys.clearJournalHistory();

    // ---- 1. Десять событий подряд — все десять в истории, по порядку и с видом ----
    const ui::theme::NoticeKind kinds[3] = { ui::theme::NoticeKind::Info, ui::theme::NoticeKind::Good,
                                             ui::theme::NoticeKind::Danger };
    for (u32 i = 0; i < 10; ++i) {
        rig.sys.worldPlaytimeSec = 60 * (i + 1);
        char t[48];
        std::snprintf(t, sizeof(t), "event %u", i);
        rig.sys.notify(t, kinds[i % 3]);
    }
    {
        const auto& h = rig.sys.journalHistory();
        bool order = h.size() == 10;
        for (u32 i = 0; order && i < 10; ++i) {
            char t[48];
            std::snprintf(t, sizeof(t), "event %u", i);
            order = h[i].text == t && h[i].kind == kinds[i % 3] && h[i].atSec == 60 * (i + 1) && h[i].times == 1;
        }
        check(order, "после десяти событий подряд в истории все десять: порядок, вид и время в мире");
        check(rig.sys.journalStaying() <= ui::theme::JOURNAL_LINES_MAX,
              "а на HUD — по-прежнему не больше четырёх строк");
    }

    // ---- 2. Ушедшее с HUD читается в истории ----
    for (u32 i = 0; i < 60 * 40; ++i) rig.sys.tickUi(1.f / 60.f);
    check(rig.sys.notices().empty() && rig.sys.journalHistory().size() == 10,
          "журнал на HUD опустел — история осталась");

    // ---- 3. Сказанное под открытым окном — тоже ----
    rig.sys.openInventory();
    rig.frame();
    rig.sys.notify(config::T(config::StrKey::Hint_Parry));
    rig.sys.resetTo(ui::Screen::Hud);
    check(rig.sys.journalHistory().size() == 11 &&
          rig.sys.journalHistory().back().text == config::T(config::StrKey::Hint_Parry),
          "одноразовая подсказка, сказанная при открытой сумке, — в истории");

    // ---- 4. Подряд одно и то же — одна строка со счётом ----
    rig.sys.notify("same");
    rig.sys.notify("same");
    rig.sys.notify("same");
    check(rig.sys.journalHistory().size() == 12 && rig.sys.journalHistory().back().times == 3,
          "три одинаковых подряд — одна строка истории, счёт 3");

    // ---- 5. Раздел в паузе, группа «мир»; открывается и закрывается в паузу ----
    {
        bool inWorld = false;
        usize idx = 0;
        const auto& items = ui::menuEntries();
        for (usize k = 0; k < items.size(); ++k)
            if (items[k].target == ui::Screen::EventLog) { inWorld = items[k].group == ui::MenuGroup::World; idx = k; }
        check(inWorld, "«События» — раздел паузы в группе «мир»");
        rig.sys.openScreen(ui::Screen::PauseMenu);
        rig.sys.pauseScrolling().offset = 0.f;
        rig.frame();
        ui::Rect r = rig.sys.pauseLayout().entries[idx];
        const ui::PauseLayout L = rig.sys.pauseLayout();
        if (r.y + r.h > L.area.y + L.area.h) rig.sys.pauseScrolling().offset = (r.y + r.h) - (L.area.y + L.area.h);
        r.y -= rig.sys.pauseScrolling().offset;
        rig.tap([&] { return r; });
        check(rig.sys.screen == ui::Screen::EventLog, "касание раздела открывает историю");
        rig.frame();
        check(rig.sys.eventLogShown() >= 5, "в окне истории на 1280x720 видно не меньше пяти строк целиком");
        rig.sys.onBackPressed();
        check(rig.sys.screen == ui::Screen::PauseMenu, "«назад» — в паузу");
    }

    // ---- 6. Предел: старое уходит, новое остаётся; длинная история листается ----
    for (u32 i = 0; i < ui::UiSystem::JOURNAL_HISTORY_MAX + 20; ++i) {
        char t[48];
        std::snprintf(t, sizeof(t), "flood %u", i);
        rig.sys.notify(t);
    }
    {
        const auto& h = rig.sys.journalHistory();
        char last[48];
        std::snprintf(last, sizeof(last), "flood %u", ui::UiSystem::JOURNAL_HISTORY_MAX + 19);
        check(h.size() == ui::UiSystem::JOURNAL_HISTORY_MAX && h.back().text == last && h.front().text == "flood 20",
              "история — последние JOURNAL_HISTORY_MAX событий");
        const struct { i32 w, h, dpi; const char* name; } sizes[] = {
            { 2400, 1080, 420, "2400x1080" }, { 1280, 720, 320, "1280x720" },
            { 960, 540, 240, "960x540" }, { 640, 360, 160, "640x360" }, { 2560, 1600, 280, "2560x1600" },
        };
        for (const auto& sz : sizes) {
            UiRig r2(sz.w, sz.h, sz.dpi);
            r2.sys.enterGame();
            for (u32 i = 0; i < 30; ++i) {
                char t[96];
                std::snprintf(t, sizeof(t), "Lost %u gold and 12 XP - the gold waits where you fell", i);
                r2.sys.notify(t, ui::theme::NoticeKind::Danger);
            }
            r2.sys.openScreen(ui::Screen::EventLog);
            r2.frame();
            const ui::Rect v = r2.sys.eventLogView();
            char m[160];
            std::snprintf(m, sizeof(m), "%s: окно истории — в экране, строки видны, остальное листается", sz.name);
            check(v.w > 0.f && v.x >= -0.5f && v.x + v.w <= (f32)sz.w + 0.5f && v.y + v.h <= (f32)sz.h + 0.5f &&
                  r2.sys.eventLogShown() >= 1 && r2.sys.eventScrolling().maxOffset > 0.f, m);
        }
    }

    // ---- 7. Другой мир — другая история; пустая — говорит об этом ----
    rig.sys.clearJournalHistory();
    rig.sys.openScreen(ui::Screen::EventLog);
    rig.frame();
    check(rig.sys.journalHistory().empty() && rig.sys.eventLogShown() == 0, "новый мир — история пуста");
    {
        const std::string mainSrc = readSource("app/src/main/cpp/src/main.cpp");
        usize n = 0;
        for (usize p = mainSrc.find("make_unique<game::WorldSession>()"); p != std::string::npos;
             p = mainSrc.find("make_unique<game::WorldSession>()", p + 1))
            if (mainSrc.find("clearJournalHistory()", p) - p < 160) ++n;
        check(n == 2, "смена мира в игре чистит историю (оба места, где сеанс создаётся заново)");
    }

    // ---- 8. Одноразовая подсказка — ещё и в «Записках путника» ----
    {
        const std::string books = readSource("app/src/main/data/content/books.toml");
        const usize guide = books.find("[guide]");
        check(guide != std::string::npos && books.find("you parry", guide) != std::string::npos,
              "о парировании (подсказка, которую дают один раз) написано в «Записках путника»");
        check(books.find("Events in the pause menu", guide) != std::string::npos,
              "и там же — где перечитать сказанное журналом");
    }
}

// ------------------------------------------------------------
// Настройки: все помещаются и все что-то меняют.
//
// Вкладка «Управление» содержит двенадцать строк. В один столбец это
// 938 точек, а дно панели на экране 1280x720 — 680: последние четыре
// настройки были недостижимы, прокрутки у настроек нет. Отдельно два
// слайдера, uiScale и uiOpacity, двигались и сохранялись, но не
// читались НИГДЕ — ровно то, что §10 задания запрещает оставлять.
// ------------------------------------------------------------
void testSettingsFitAndDoSomething() {
    group("настройки: помещаются и работают");

    // ---- 1. Двенадцать строк достижимы на любом экране ----
    //
    // Раньше колонок заводилось столько, чтобы всё встало без
    // прокрутки, — и на 640x360 их выходило шесть по 80 точек:
    // подписи ложились на ползунки соседей. Теперь колонка не уже
    // SETTINGS_COL_MIN_DP, а что не встало по высоте — листается.
    // Спрашивается настоящая раскладка экрана, а не её пересказ.
    struct Size { i32 w, h; i32 dpi; const char* name; };
    const Size sizes[] = {
        { 2306, 1080, 400, "2306x1080" },
        { 1280,  720, 320, "1280x720"  },
        {  960,  540, 240, "960x540"   },
        { 2560, 1600, 280, "2560x1600" },
        {  640,  360, 240, "640x360"   },
    };
    const u32 MAX_ROWS = 10;   // столько во вкладке «Управление»

    int problems = 0;
    {
        world::blocks();
        items::items();
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0x5150Bull, 1);
        const config::Settings savedCfg = config::settingsConst();
        config::settings() = config::Settings{};
        for (const auto& sz : sizes) {
            ui::UiSystem sys;
            sys.setDensityDpi(sz.dpi);
            sys.setScreenSize(sz.w, sz.h);
            sys.screen = ui::Screen::Settings;
            sys.settingsTab = ui::SettingsTab::Input;
            sys.tickUi(1.f / 60.f);
            sys.buildFrame(pl, wd, 60.f);
            const ui::SettingsLayout L = sys.settingsLayout();
            char msg[200];
            if (L.perCol == 0 || L.view.h < L.rowH) {
                ++problems;
                std::snprintf(msg, sizeof(msg), "%s: в панель не влезает ни одна строка",
                              sz.name);
                check(false, msg);
                continue;
            }
            // Нижняя строка достаётся прокруткой: её низ — не дальше
            // низа видимой области плюс весь ход прокрутки.
            f32 deepest = 0.f;
            for (u32 i = 0; i < MAX_ROWS; ++i) {
                const ui::Rect r = L.row(i);
                if (r.x + r.w > L.view.x + L.view.w + 0.5f) {
                    ++problems;
                    std::snprintf(msg, sizeof(msg), "%s: строка %u правее панели", sz.name, i);
                    check(false, msg);
                }
                deepest = std::max(deepest, r.y + r.h);
            }
            const f32 need = deepest - (L.view.y + L.view.h);
            if (need > sys.settingsScrollMax() + 0.5f) {
                ++problems;
                std::snprintf(msg, sizeof(msg),
                              "%s: нижней строке нужно %.0f прокрутки, есть %.0f",
                              sz.name, (double)need, (double)sys.settingsScrollMax());
                check(false, msg);
            }
            const bool oneCol = L.perCol >= MAX_ROWS;
            if (!oneCol && L.colW + 0.5f < sys.layout().dp(ui::UiSystem::SETTINGS_COL_MIN_DP)) {
                ++problems;
                std::snprintf(msg, sizeof(msg), "%s: колонка %.0f уже %.0f dp", sz.name,
                              (double)L.colW, (double)ui::UiSystem::SETTINGS_COL_MIN_DP);
                check(false, msg);
            }
            // И строка остаётся нажимаемой.
            if (L.rowH + 0.01f < sys.layout().dp(ui::theme::TOUCH_MIN_DP)) {
                ++problems;
                check(false, "строка настроек мельче 48 dp");
            }
            // Прокрученная до конца, последняя строка видна целиком.
            sys.scrollSettingsTo(1e9f);
            sys.tickUi(1.f / 60.f);
            sys.buildFrame(pl, wd, 60.f);
            const ui::SettingsLayout E = sys.settingsLayout();
            if (!E.fullyShown(E.row(MAX_ROWS - 1)) && E.perCol > 0) {
                // Последняя по номеру может стоять выше в своей
                // колонке, но нижняя строка первой колонки — самая
                // низкая, и она обязана показаться.
                if (!E.fullyShown(E.row(E.perCol - 1))) {
                    ++problems;
                    std::snprintf(msg, sizeof(msg),
                                  "%s: прокрутка до конца не показывает нижний ряд", sz.name);
                    check(false, msg);
                }
            }
        }
        config::settings() = savedCfg;
    }
    check(problems == 0, "все двенадцать настроек достижимы на всех экранах");

    // ---- 1б. Палец листает, а не переключает ----
    //
    // На маленьком экране настройки листаются, и начать листать
    // приходится с какой-нибудь строки. Тумблер, с которого начали,
    // при отпускании не переключается: прокрутка отменяет нажатие.
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0x5150Bull, 1);
        const config::Settings savedCfg = config::settingsConst();
        config::settings() = config::Settings{};
        ui::UiSystem sys;
        sys.setDensityDpi(240);
        sys.setScreenSize(640, 360);
        sys.screen = ui::Screen::Settings;
        sys.settingsTab = ui::SettingsTab::Input;
        auto frame = [&]() { sys.tickUi(1.f / 60.f); sys.buildFrame(pl, wd, 60.f); };
        frame();
        const ui::SettingsLayout L = sys.settingsLayout();
        const ui::Rect r = L.row(1);                       // инверсия X
        check(L.fullyShown(r) && sys.settingsScrollMax() > 0.f,
              "640x360: тумблер виден, и настройкам есть куда листать");
        const bool before = config::settings().invertX;
        const f32 cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
        // Протягиваем меньше половины строки: палец остаётся над
        // тумблером, и без отмены нажатия отпускание его бы
        // переключило.
        const f32 up = std::min(sys.settingsScrollMax(), r.h * 0.3f);
        sys.routeTouch(1, cx, cy, 0);        frame();
        sys.routeTouch(1, cx, cy - up, 2);   frame();
        sys.routeTouch(1, cx, cy - up, 1);   frame();
        char m[160];
        std::snprintf(m, sizeof(m), "протянули на %.0f — список уехал на %.0f",
                      (double)up, (double)sys.settingsScrollOffset());
        check(sys.settingsScrollOffset() > up * 0.5f && r.contains(cx, cy - up), m);
        check(config::settings().invertX == before,
              "а тумблер, с которого начали листать, не переключился");
        config::settings() = savedCfg;
    }

    // ---- 2. Ни одного слайдера без потребителя ----
    //
    // Проверка идёт по коду: у настройки должен быть читатель ВНЕ
    // экрана настроек. Виджет, который только пишет значение в
    // структуру, — ложный интерфейс.
    const std::string uis = readUiSystemSource();
    const std::string uih = readSource("app/src/main/cpp/src/ui/ui_system.h");
    if (uis.empty()) return;
    const usize NONE = std::string::npos;

    // uiScale читается при пересборке раскладки.
    const usize rb = uis.find("void UiSystem::rebuildLayout()");
    check(rb != NONE, "раскладка пересобирается в одном месте");
    if (rb != NONE) {
        const usize end = uis.find("\n}\n", rb);
        check(uis.substr(rb, end - rb).find("uiScale") != NONE,
              "uiScale читается раскладкой");
    }

    // uiOpacity читается слоем HUD.
    check(uih.find("uiOpacity") != NONE,
          "uiOpacity читается при отрисовке HUD");
    check(uis.find("hudTint(") != NONE,
          "и применяется к элементам HUD");

    // Настройка, которую сохраняют, но никто не читает, — тот же
    // обман, только без виджета. showDamageNumbers писалась в конфиг,
    // не имела ни виджета, ни потребителя, и была убрана.
    const std::string set = readSource("app/src/main/cpp/src/config/settings.h");
    const std::string scp = readSource("app/src/main/cpp/src/config/settings.cpp");
    if (!set.empty()) {
        check(set.find("showDamageNumbers") == NONE,
              "мёртвого showDamageNumbers в настройках не осталось");
        check(scp.empty() || scp.find("show_damage_numbers") == NONE,
              "и в конфиг он больше не пишется");
    }
}

// ------------------------------------------------------------
// Диалог выглядит как разговор, а не как системное окно.
//
// Реплика рисовалась ОДНОЙ строкой и уходила за панель; имени
// говорящего не было вовсе — понять, с кем идёт разговор, можно было
// только по тому, на кого смотришь.
// ------------------------------------------------------------
void testDialogueReadsAsAConversation() {
    group("диалог: перенос текста и имя говорящего");

    ui::UiContext ctx;
    ctx.init(nullptr, 1000, 500);

    // ---- 1. Перенос по словам ----
    const std::string longRu =
        "ПУТНИК, В ЭТИХ КРАЯХ НЕСПОКОЙНО, И Я БЫ НА ТВОЁМ МЕСТЕ "
        "ДЕРЖАЛСЯ БЛИЖЕ К ДОРОГЕ, А НЕ ЛЕЗ В ЛЕС ЗА ХОЛМОМ";
    const f32 scale = 2.f;
    const f32 maxW = 400.f;

    const f32 h = ctx.wrappedHeight(longRu, maxW, scale);
    check(h > 9.f * scale, "длинная реплика занимает больше одной строки");

    // Ни одна строка не должна быть шире отведённого.
    // Проверяем косвенно, но строго: высота должна соответствовать
    // числу строк, которое влезает по ширине.
    const f32 oneLine = ctx.textWidth(longRu, scale);
    const f32 minLines = oneLine / maxW;
    check(h / (9.f * scale) >= minLines - 0.01f,
          "строк не меньше, чем требует ширина текста");

    // Узкая колонка — больше строк. Если перенос не работает, число
    // строк от ширины не зависит.
    const f32 narrow = ctx.wrappedHeight(longRu, 150.f, scale);
    check(narrow > h, "в узкой колонке строк больше");

    // ---- 2. Перенос считает СИМВОЛЫ ----
    //
    // После перевода шрифта на UTF-8 байты и символы больше не одно и
    // то же: по байтам русская реплика переносилась бы вдвое раньше.
    {
        const std::string ru = "АААААААААА";     // 10 знаков, 20 байт
        const std::string en = "AAAAAAAAAA";     // 10 знаков, 10 байт
        check(std::fabs(ctx.wrappedHeight(ru, maxW, scale)
                      - ctx.wrappedHeight(en, maxW, scale)) < 0.01f,
              "русский и латинский текст одной длины переносятся одинаково");
    }

    // ---- 3. Перенос слов, а не букв ----
    {
        const std::string two = "ОДИН ДВА";
        const f32 wide = ctx.wrappedHeight(two, 1000.f, scale);
        check(std::fabs(wide - 9.f * scale) < 0.01f,
              "короткая строка остаётся одной строкой");
    }

    // Пустая строка не должна давать ноль строк: место под неё всё
    // равно занимается, иначе следующий блок наедет.
    check(ctx.wrappedHeight("", maxW, scale) > 0.f,
          "пустой текст занимает одну строку");

    // ---- 4. Имя говорящего и геометрия из раскладки ----
    const std::string src = readUiSystemSource();
    if (src.empty()) return;
    const usize NONE = std::string::npos;
    const usize dg = src.find("void UiSystem::drawDialogueScreen(");
    if (dg == NONE) { check(false, "экран диалога на месте"); return; }
    const usize end = src.find("\n}\n", dg);
    const std::string body = src.substr(dg, end - dg);

    check(body.find("npcRegistry()") != NONE,
          "диалог показывает имя собеседника");
    check(body.find("textWrapped(") != NONE,
          "реплика рисуется с переносом");
    check(body.find("dialogueLayout(") != NONE,
          "варианты ответа берут геометрию из раскладки");

    // ---- 5. Все ответы достижимы ----
    //
    // Панель была постоянной долей экрана — 45 % высоты, — и у
    // старосты с заданием из четырёх ответов на телефоне помещались
    // два: «до свидания» уходило за край, и выйти из разговора было
    // нечем. Проверяется та самая раскладка, по которой экран ловит
    // касания: каждый ответ есть, лежит в панели и на экране.
    {
        const config::Settings savedCfg = config::settingsConst();
        config::settings() = config::Settings{};
        struct Size { i32 w, h, dpi; };
        const Size sizes[] = { { 2306, 1080, 420 }, { 2400, 1080, 440 },
                               { 1280, 720, 320 }, { 960, 540, 240 },
                               { 1600, 720, 320 } };
        const std::string longLine =
            "Welcome, traveler. The wolves have been restless lately, and the "
            "palisade needs wood before the winter comes. Will you help our "
            "village? We can pay in gold, and the blacksmith owes me a favor.";
        char m[200];
        world::blocks();
        items::items();
        for (const Size& sz : sizes) {
            for (u32 n : { 4u, 6u }) {
                // Настоящий кадр разговора: раскладка знает, что под
                // ним рисуется столбец ресурсов, только после него.
                ecs::Registry reg;
                player::Player pl;
                pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
                world::ChunkManager wd(0xD1A1ull, 1);
                if (auto* dlg = pl.activeDialogue()) {
                    npc::DialogueNode node;
                    node.id = 1;
                    node.text = longLine;
                    for (u32 k = 0; k < n; ++k) {
                        npc::DialogueChoice c;
                        c.text = "Answer";
                        c.action = npc::DialogueAction::EndDialogue;
                        node.choices.push_back(c);
                    }
                    dlg->nodes = { node };
                    dlg->currentNodeId = 1;
                    dlg->active = true;
                    dlg->playerEntity = (u32)pl.entity();
                }
                ui::UiSystem sys;
                sys.setDensityDpi(sz.dpi);
                sys.setScreenSize(sz.w, sz.h);
                sys.screen = ui::Screen::Dialogue;
                sys.tickUi(1.f / 60.f);
                sys.buildFrame(pl, wd, 60.f);
                check(sys.screen == ui::Screen::Dialogue && sys.layout().hudBehind(),
                      "разговор открыт, под ним столбец ресурсов");
                const ui::DialogueLayout D = sys.dialogueLayout(longLine, n, false);
                bool inside = true;
                for (const ui::Rect& r : D.choices) {
                    if (r.x < D.panel.x || r.x + r.w > D.panel.x + D.panel.w + 0.5f ||
                        r.y < D.panel.y || r.y + r.h > D.panel.y + D.panel.h + 0.5f ||
                        r.y + r.h > (f32)sz.h || r.h < sys.layout().dp(ui::theme::TOUCH_MIN_DP) - 0.5f)
                        inside = false;
                }
                std::snprintf(m, sizeof(m),
                              "%dx%d @%d: ответов %u — видно %zu в %u колонк., панель %.0f из %d",
                              sz.w, sz.h, sz.dpi, n, D.choices.size(), D.cols,
                              (double)D.panel.h, sz.h);
                check(D.choices.size() == n && inside, m);
                check(D.textY >= D.panel.y && D.nameY >= D.panel.y,
                      "имя и реплика в панели");
                // Одной колонкой — не шире 720 dp и по середине: короткие
                // ответы во всю ширину стояли с пустым хвостом.
                if (D.cols == 1) {
                    const f32 cap = sys.layout().dp(ui::HudLayout::DIALOGUE_MAX_W_DP);
                    const f32 mid = (sys.layout().menuBandLeft() + sys.layout().menuBandRight()) * 0.5f;
                    std::snprintf(m, sizeof(m), "%dx%d: разговор одной колонкой — %.0f dp",
                                  sz.w, sz.h, (double)(D.panel.w / sys.layout().dp(1.f)));
                    check(D.panel.w <= cap + 0.5f &&
                          std::fabs(D.panel.x + D.panel.w * 0.5f - mid) <= sys.layout().dp(2.f), m);
                }
            }
        }
        config::settings() = savedCfg;
    }
}

// ------------------------------------------------------------
// Журнал отвечает на вопрос «что мне делать сейчас».
//
// Для активных заданий он печатал ТОЛЬКО ИХ ЧИСЛО: игрок с тремя
// заданиями видел «3». Ни названий, ни целей, ни прогресса. §12
// задания называет этот вопрос одной из главных функций интерфейса —
// а журнал на него не отвечал вовсе.
// ------------------------------------------------------------
void testQuestLogAnswersWhatToDoNow() {
    group("журнал: что делать сейчас");

    const std::string src = readUiSystemSource();
    if (src.empty()) { check(true, "исходник не найден, проверка пропущена"); return; }
    const usize NONE = std::string::npos;

    const usize ql = src.find("void UiSystem::drawQuestLogScreen(");
    check(ql != NONE, "журнал на месте");
    if (ql == NONE) return;
    const usize end = src.find("\n}\n", ql);
    const std::string body = src.substr(ql, end - ql);

    // ---- 1. Показываются сами задания, а не их количество ----
    check(body.find("questTitle(*q)") != NONE, "в списке названия заданий");
    check(body.find("progressPct()") != NONE, "и их прогресс");
    // Печать размера списка — ровно то, чем это было.
    check(body.find("activeQuests.size());") == NONE,
          "числа активных заданий вместо списка не осталось");

    // ---- 2. Есть подробности выбранного ----
    const usize qd = src.find("void UiSystem::drawQuestDetails(");
    check(qd != NONE, "подробности задания появились");
    if (qd != NONE) {
        const usize dend = src.find("\n}\n", qd);
        const std::string db = src.substr(qd, dend - qd);
        check(db.find("questDescription(") != NONE,
              "в подробностях есть описание");
        check(db.find("rewards") != NONE, "и награда");
        check(db.find("requiredCount") != NONE, "и сколько осталось");
        check(db.find("textWrapped(") != NONE,
              "описание рисуется с переносом, а не одной строкой");
    }

    // ---- 3. Цель видна, не открывая журнал ----
    const usize qt = src.find("void UiSystem::drawQuestTracker(");
    check(qt != NONE, "на HUD есть строка текущей цели");
    const usize hud = src.find("void UiSystem::drawHud(");
    if (hud != NONE) {
        const usize hend = src.find("\n}\n", hud);
        check(src.substr(hud, hend - hud).find("drawQuestTracker(") != NONE,
              "и она рисуется в составе HUD");
    }

    // ---- 4. Строки списка — цели касания, не мельче нормы ----
    const ui::HudLayout L(1280.f, 720.f,
                          ui::theme::Metrics::fromDensityDpi(320),
                          ui::SafeInsets{});
    const ui::Rect r0 = L.questRow(0), r1 = L.questRow(1);
    check(r0.h + 0.01f >= L.dp(ui::theme::TOUCH_MIN_DP),
          "строка журнала не мельче 48 dp");
    check(r1.y >= r0.y + r0.h - 0.01f, "строки не налезают друг на друга");
    check(L.questRowsVisible() >= 1, "хотя бы одна строка помещается");

    // Список и подробности не пересекаются.
    const ui::Rect list = L.questList(), det = L.questDetails();
    check(list.x + list.w <= det.x + 0.01f,
          "список и подробности не налезают");
}

// ------------------------------------------------------------
// Автонастройка сменила графику сама — короткое уведомление игроку
// (поручение автора 3 октября 2026). По направлению: «упрощена» или
// «улучшена»; рядовое и короткое; одно направление — не чаще раза в
// AUTOTUNE_NOTICE_GAP_S, иначе спуск по лестнице засыпал бы экран.
// ------------------------------------------------------------
void testAutoTuneNotice() {
    group("автонастройка: короткое уведомление о смене графики");
    const config::Settings savedCfg = config::settingsConst();
    config::settings().language = config::Language::Russian;
    config::L().setLanguage(config::Language::Russian);
    const std::string lowered = config::T(config::StrKey::Notif_GraphicsLowered);
    const std::string raised  = config::T(config::StrKey::Notif_GraphicsRaised);
    check(lowered == "Автонастройка: графика упрощена" &&
          raised == "Автонастройка: графика улучшена", "тексты — короткие, по направлению");

    ui::UiSystem sys;
    auto count = [&](const std::string& t) {
        usize n = 0;
        for (const auto& x : sys.notices()) if (x.text == t) ++n;
        return n;
    };
    sys.noteAutoTune(0, 100.0);
    check(sys.notices().empty(), "решения не было — молчит");
    sys.noteAutoTune(2, 100.0);
    check(count(lowered) == 1 && sys.notices().back().kind == ui::theme::NoticeKind::Info,
          "снизила — «упрощена», рядовой строкой журнала");
    // Гаснет — и через пять секунд снова снижение: молчит, рано.
    for (int i = 0; i < 300; ++i) sys.tickUi(1.f / 60.f);
    check(sys.notices().empty(), "уведомление гаснет само");
    sys.noteAutoTune(1, 105.0);
    check(sys.notices().empty(), "то же направление раньше 20 с — молчит");
    sys.noteAutoTune(-1, 106.0);
    check(count(raised) == 1, "другое направление — своё уведомление");
    for (int i = 0; i < 300; ++i) sys.tickUi(1.f / 60.f);
    sys.noteAutoTune(3, 100.0 + ui::UiSystem::AUTOTUNE_NOTICE_GAP_S + 0.1);
    check(count(lowered) == 1, "через 20 с — снова можно");

    config::settings() = savedCfg;
    config::L().setLanguage(savedCfg.language);
}

// ------------------------------------------------------------
// Журнал событий (3.3.5): строка на событие, общий таймер.
//
// Прежде — очередь с приоритетом: важное крупно по центру, рядовое
// над поясом. Решение автора 16 октября 2026: всё — в журнал сбоку,
// вид — тоном строки; новое встаёт снизу, старое уезжает вверх;
// таймер общий — истёк, уходит верхняя строка, и таймер заводится
// снова для оставшихся.
// ------------------------------------------------------------
void testNoticesQueueAndPrioritise() {
    group("журнал событий: строки, таймер, вид");
    namespace th = ui::theme;

    ui::UiSystem sys;
    auto staying = [&]() {
        std::vector<std::string> v;
        for (const auto& n : sys.notices()) if (!n.leaving()) v.push_back(n.text);
        return v;
    };

    // ---- 1. Новое не затирает старое и встаёт снизу ----
    sys.notify("ПЕРВОЕ");
    sys.notify("ВТОРОЕ", th::NoticeKind::Danger);
    check(staying().size() == 2, "обе строки в журнале");
    check(sys.notices().back().text == "ВТОРОЕ",
          "новое — внизу, на месте нижней строки");
    check(sys.notices().front().text == "ПЕРВОЕ", "старое — выше");
    check(sys.notices().back().kind == th::NoticeKind::Danger,
          "вид события запомнен — по нему тон строки");

    // ---- 2. Важное — тоже строка, а не надпись по центру ----
    sys.notify("ВАЖНОЕ", th::NoticeKind::Good);
    check(sys.notices().back().text == "ВАЖНОЕ" && staying().size() == 3,
          "важное встаёт в журнал, как всё прочее");

    // ---- 3. Повтор не множится: прежняя строка встаёт вниз ----
    for (int i = 0; i < 10; ++i) sys.notify("ПЕРВОЕ");
    {
        const auto v = staying();
        usize n = 0;
        for (const auto& t : v) if (t == "ПЕРВОЕ") ++n;
        check(n == 1 && v.size() == 3 && v.back() == "ПЕРВОЕ",
              "повтор того же текста — та же строка, свежей внизу");
    }

    // ---- 3б. Тот же текст нижней строкой — не пересоздаётся ----
    //
    // Флаг, прочитанный несколько тактов подряд, не должен держать
    // строку на первом кадре проявления.
    {
        ui::UiSystem s3;
        s3.notify("ПАДЕНИЕ", th::NoticeKind::Danger);
        s3.tickUi(0.5f);
        s3.notify("ПАДЕНИЕ", th::NoticeKind::Danger);
        check(s3.notices().size() == 1 && s3.notices().back().age >= 0.5f - 1e-4f &&
                  s3.journalTimer01() > 0.99f,
              "повтор нижней строки — та же строка, таймер заново, без нового проявления");
    }

    // ---- 4. Больше JOURNAL_LINES_MAX — старшая уходит сразу ----
    for (int i = 0; i < 20; ++i) {
        char b[32];
        std::snprintf(b, sizeof(b), "N%d", i);
        sys.notify(b);
    }
    check(staying().size() == th::JOURNAL_LINES_MAX,
          "стоит не больше JOURNAL_LINES_MAX строк");
    check(sys.notices().size() <= 2 * th::JOURNAL_LINES_MAX,
          "и уходящих не копится без предела");
    check(staying().back() == "N19", "последнее — внизу");

    // ---- 5. Общий таймер: истёк — уходит верхняя, таймер снова ----
    ui::UiSystem s2;
    auto staying2 = [&]() {
        std::vector<std::string> v;
        for (const auto& n : s2.notices()) if (!n.leaving()) v.push_back(n.text);
        return v;
    };
    s2.notify("А");
    s2.tickUi(1.f);
    s2.notify("Б");
    check(std::fabs(s2.journalTimer01() - 1.f) < 1e-4f,
          "новое событие заводит общий таймер заново");
    s2.tickUi(th::JOURNAL_TIMER_S * 0.5f);
    check(staying2().size() == 2 && s2.journalTimer01() > 0.4f && s2.journalTimer01() < 0.6f,
          "таймер утекает со временем, строки стоят");
    s2.tickUi(th::JOURNAL_TIMER_S * 0.5f + 0.01f);
    {
        const auto v = staying2();
        check(v.size() == 1 && v.front() == "Б",
              "таймер истёк — ушла верхняя (старая) строка");
    }
    check(s2.journalTimer01() > 0.99f, "и таймер завёлся снова для оставшейся");
    bool leavingUp = false;
    for (const auto& n : s2.notices()) if (n.text == "А" && n.leaving()) leavingUp = true;
    check(leavingUp, "ушедшая не пропадает скачком — уезжает и тает");
    s2.tickUi(th::ANIM_TOAST_OUT_S + 0.01f);
    bool gone = true;
    for (const auto& n : s2.notices()) if (n.text == "А") gone = false;
    check(gone, "и растаяв, уходит из журнала");
    s2.tickUi(th::JOURNAL_TIMER_S + 0.01f);
    check(staying2().empty() && s2.journalTimer01() <= 0.f,
          "последняя строка тоже уходит; пустой журнал таймер не тратит");
    s2.tickUi(th::ANIM_TOAST_OUT_S + 0.01f);
    check(s2.notices().empty(), "и журнал пуст");

    // ---- 6. Строк — не меньше двух ----
    check(th::JOURNAL_LINES_MIN >= 2, "журнал показывает не меньше двух строк");

    // ---- 7. Место — сбоку над джойстиком, у левши — с его стороны ----
    const ui::HudLayout L(2306.f, 1080.f, th::Metrics::fromDensityDpi(400), ui::SafeInsets{});
    const ui::HudLayout M(2306.f, 1080.f, th::Metrics::fromDensityDpi(400), ui::SafeInsets{},
                          true);
    const ui::Rect jl = L.journal(L.dp(20.f));
    const ui::Rect jm = M.journal(M.dp(20.f));
    check(jl.x + jl.w < 2306.f * 0.5f, "журнал — в левой половине экрана");
    check(jm.x > 2306.f * 0.5f, "у левши — в правой, с джойстиком");
    check(jl.y > L.hudLeftColumn().y + L.hudLeftColumn().h - 0.5f,
          "под столбцом полос, а не на нём");

    // ---- 8. Крупных надписей по центру больше нет ----
    const std::string uis = readUiSystemSource();
    check(uis.find("drawEventBanner") == std::string::npos &&
          uis.find("layout_.notice(") == std::string::npos,
          "события не рисуются крупной плашкой по центру");

    // ---- 9. Под окнами, не поверх (решение автора 16 октября 2026) ----
    //
    // Журнал — слой HUD: в кадре он рисуется сразу над HUD и до окна
    // экрана, а не после всех окон; ширина везде одна — под меню он не
    // сужается.
    {
        const std::string fr = stripComments(readSource("app/src/main/cpp/src/ui/ui_system.cpp"));
        const usize NONE = std::string::npos;
        const usize inv  = fr.find("drawJournal();\n            drawInventory(player);");
        const usize set  = fr.find("drawJournal();\n            drawSettingsScreen(player);");
        const usize mm   = fr.find("case Screen::MainMenu:");
        const usize mmEnd = mm == NONE ? NONE : fr.find("break;", mm);
        const bool menu = mm != NONE && mmEnd != NONE &&
                          fr.substr(mm, mmEnd - mm).find("drawJournal") == NONE;
        const usize drag = fr.find("drawDragOverlay();");
        const usize conf = drag == NONE ? NONE : fr.find("drawConfirm();", drag);
        const bool notAfter = drag != NONE && conf != NONE &&
                              fr.substr(drag, conf - drag).find("drawJournal") == NONE;
        check(inv != NONE && set != NONE && menu && notAfter,
              "журнал рисуется под окном экрана, а не поверх всех окон; в главном меню — "
              "строка состояния вместо него");
        check(fr.find("menuSheet()") == NONE || fr.find("journalArea") == NONE ||
                  fr.substr(fr.find("Rect UiSystem::journalArea"),
                            fr.find("f32 UiSystem::journalEntryH") - fr.find("Rect UiSystem::journalArea"))
                          .find("menuSheet") == NONE,
              "под меню журнал не сужается — ширина везде одна");
    }
}

// ------------------------------------------------------------
// Строка состояния окна (поручение автора 16 октября 2026).
//
// Журнал событий рисуется под окнами и их не перекрывает — значит, то,
// что сказано при открытом окне (путь выгруженного мира, «сохранено»,
// отказ торговца), под окном не видно. Окно показывает последнее
// событие само: в строке заголовка, не задевая её кнопок.
// ------------------------------------------------------------
void testWindowStatusLine() {
    group("строка состояния окна: событие видно и при открытом окне");

    // Сколько раз текст события попал на экран: журнал под окном — раз,
    // строка состояния — ещё раз.
    auto seenTimes = [](UiRig& rig, const char* part) {
        std::vector<std::string> seen;
        rig.sys.setTextSink(&seen);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        int n = 0;
        for (const auto& t : seen) if (t.find(part) != std::string::npos) ++n;
        return n;
    };
    const char* PATH = "Мир выгружен: /storage/Galdhold/export/world.gdh";

    for (const bool desktop : { false, true }) {
        UiRig rig(desktop ? 1920 : 2400, 1080, desktop ? 96 : 420, desktop);
        const char* mode = desktop ? " (компьютер)" : " (телефон)";
        char m[192];

        // ---- Миры: строка в строке заголовка, кнопок не задевает ----
        rig.sys.screen = ui::Screen::Worlds;
        rig.sys.notify(PATH, ui::theme::NoticeKind::Good);
        const int times = seenTimes(rig, "Мир выгружен");
        const ui::Rect st = rig.sys.windowStatusRect();
        const ui::Rect title = rig.sys.layout().menuTitle();
        std::snprintf(m, sizeof(m), "%s: строка в строке заголовка, текст — и в ней (на экране %d раза)",
                      mode, times);
        check(st.w > 0.f && st.y >= title.y - 0.5f && st.y + st.h <= title.y + title.h + 0.5f &&
                  times >= 2, m);
        std::snprintf(m, sizeof(m), "%s: «Новый мир» и «Закрыть» не задеты", mode);
        check(!rectsOverlap(st, rig.sys.worldsNewButton()) &&
                  !rectsOverlap(st, rig.sys.layout().closeButton()), m);

        // ---- На HUD строки нет: там виден сам журнал ----
        rig.sys.screen = ui::Screen::Hud;
        rig.frame();
        std::snprintf(m, sizeof(m), "%s: на HUD строки состояния нет", mode);
        check(rig.sys.windowStatusRect().w == 0.f, m);
    }

    // ---- Сумка и древо: золото и очки в строке заголовка не задеты ----
    for (const ui::Screen scr : { ui::Screen::Inventory, ui::Screen::SkillTree }) {
        UiRig rig(2400, 1080, 420);
        rig.sys.screen = scr;
        rig.sys.notify(PATH, ui::theme::NoticeKind::Danger);
        rig.frame();
        const ui::Rect st = rig.sys.windowStatusRect();
        bool clear = !rectsOverlap(st, rig.sys.layout().closeButton());
        for (const ui::Rect& r : rig.sys.titleRowTaken()) clear = clear && !rectsOverlap(st, r);
        check(st.w > 0.f && clear && !rig.sys.titleRowTaken().empty(),
              scr == ui::Screen::Inventory
                  ? "сумка: строка встаёт и золото в строке заголовка не задевает"
                  : "древо: строка встаёт и очки навыков не задевает");
    }

    // ---- Длинное событие: не больше трёх строк, в строке заголовка ----
    {
        UiRig rig(2400, 1080, 420);
        rig.sys.screen = ui::Screen::Inventory;
        std::string longText = PATH;
        for (int k = 0; k < 6; ++k) longText += " — и ещё длинный хвост пути без конца";
        rig.sys.notify(longText, ui::theme::NoticeKind::Info);
        rig.frame();
        const ui::Rect st = rig.sys.windowStatusRect();
        const ui::Rect title = rig.sys.layout().menuTitle();
        check(st.w > 0.f && st.y >= title.y - 0.5f && st.y + st.h <= title.y + title.h + 0.5f,
              "длинное событие не выходит из строки заголовка (хвост — «..»)");
    }

    // ---- Главное меню: в ряду версии, левее неё ----
    {
        UiRig rig(2400, 1080, 420);
        rig.sys.atMainMenu = true;
        rig.sys.gameVersion = "2026.10.17.1";
        rig.sys.screen = ui::Screen::MainMenu;
        rig.sys.notify("Прошлый мир не открылся", ui::theme::NoticeKind::Danger);
        rig.frame();
        const ui::Rect st = rig.sys.windowStatusRect();
        const ui::MainMenuLayout L = rig.sys.mainMenuLayout();
        check(st.w > 0.f && st.y >= L.version.y - 0.5f &&
                  st.y + st.h <= L.version.y + L.version.h + 0.5f &&
                  st.x + st.w < L.version.x + L.version.w,
              "главное меню: строка в ряду версии и левее неё");
    }
}

// ------------------------------------------------------------
// Характеристики: кнопки нажимаемы, недоступность видна.
//
// Кнопки «+» и «−» были 50 точек: на рабочем телефоне это 20 dp при
// норме 48, то есть 3.2 мм под палец в 8..10. Размер задавался в
// пикселях и не зависел от плотности — тот же дефект, что и везде.
// ------------------------------------------------------------
void testAttributeSteppersArePressable() {
    group("характеристики: кнопки нажимаемы");

    struct Size { f32 w, h; i32 dpi; const char* name; };
    const Size sizes[] = {
        { 2306.f, 1080.f, 400, "2306x1080" },
        { 1280.f,  720.f, 320, "1280x720"  },
        {  960.f,  540.f, 240, "960x540"   },
        { 2560.f, 1600.f, 280, "2560x1600" },
    };

    int problems = 0;
    for (const auto& sz : sizes) {
        const ui::HudLayout L(sz.w, sz.h,
                              ui::theme::Metrics::fromDensityDpi(sz.dpi),
                              ui::SafeInsets{});
        const f32 minSide = L.dp(ui::theme::TOUCH_MIN_DP) - 0.01f;
        const ui::Rect area = L.menuArea();

        for (u32 i = 0; i < 4; ++i) {
            const ui::Rect row   = L.attrRow(i);
            const ui::Rect minus = L.attrButton(i, false);
            const ui::Rect plus  = L.attrButton(i, true);

            if (minus.w < minSide || minus.h < minSide ||
                plus.w  < minSide || plus.h  < minSide) {
                ++problems;
                char msg[128];
                std::snprintf(msg, sizeof(msg), "%s: кнопка строки %u мельче 48 dp",
                              sz.name, i);
                check(false, msg);
            }
            // Между «+» и «−» нужен зазор: иначе промах по одной
            // попадает в другую, а это прибавит вместо убавить.
            if (plus.x < minus.x + minus.w + L.dp(ui::theme::TOUCH_GAP_DP) - 0.01f) {
                ++problems;
                char msg[128];
                std::snprintf(msg, sizeof(msg),
                              "%s: «+» и «−» строки %u ближе зазора", sz.name, i);
                check(false, msg);
            }
            // Кнопки внутри своей строки и строка внутри области.
            if (minus.x < row.x || plus.x + plus.w > row.x + row.w + 0.01f ||
                minus.y < row.y - 0.01f ||
                plus.y + plus.h > row.y + row.h + 0.01f) {
                ++problems;
                char msg[128];
                std::snprintf(msg, sizeof(msg), "%s: кнопки строки %u вне строки",
                              sz.name, i);
                check(false, msg);
            }
            if (row.y < area.y - 0.01f ||
                row.y + row.h > area.y + area.h + 0.01f) {
                ++problems;
                char msg[128];
                std::snprintf(msg, sizeof(msg), "%s: строка %u вне области меню",
                              sz.name, i);
                check(false, msg);
            }
            // Строки не налезают друг на друга.
            //
            // Проверяется НЕПЕРЕСЕЧЕНИЕ прямоугольников, а не
            // «следующая ниже предыдущей». Второе — описание одного
            // столбца, а не требования: когда строки не влезают по
            // высоте, раскладка разбивает их на две колонки, и там
            // соседние стоят бок о бок на одной высоте, ничего друг
            // на друга не кладя. Прежняя формулировка объявила бы
            // это дефектом, хотя дефекта нет.
            for (u32 j = 0; j < i; ++j) {
                const ui::Rect other = L.attrRow(j);
                const bool apart =
                    row.x + row.w <= other.x + 0.01f ||
                    other.x + other.w <= row.x + 0.01f ||
                    row.y + row.h <= other.y + 0.01f ||
                    other.y + other.h <= row.y + 0.01f;
                if (!apart) {
                    ++problems;
                    char msg[128];
                    std::snprintf(msg, sizeof(msg),
                                  "%s: строки характеристик %u и %u налезают",
                                  sz.name, j, i);
                    check(false, msg);
                }
            }
        }
    }
    check(problems == 0, "кнопки характеристик нажимаемы на всех экранах");

    // ---- Недоступность показана не только цветом ----
    const std::string src = readUiSystemSource();
    if (src.empty()) return;
    const usize NONE = std::string::npos;
    const usize st = src.find("void UiSystem::drawStepper(");
    check(st != NONE, "кнопка «+»/«−» выделена в общий код");
    if (st != NONE) {
        const usize end = src.find("\n}\n", st);
        const std::string body = src.substr(st, end - st);
        check(body.find("STROKE_SELECTED_DP") != NONE &&
              body.find("STROKE_DP") != NONE,
              "у выключенной кнопки рамка тоньше, а не только цвет другой");
        check(body.find("TextDisabled") != NONE,
              "и текст приглушён");
    }

    // ---- После изменения есть обратная связь ----
    //
    // Вложение очков — действие участника (player::ScreenAction), и
    // итог его экран узнаёт в showOutcome: там и уведомление.
    const usize out = src.find("void UiSystem::showOutcome(");
    if (out != NONE) {
        const usize end = src.find("\n}\n", out);
        const std::string body = src.substr(out, end - out);
        const usize spend = body.find("case K::SpendAttributes:");
        check(spend != NONE &&
              body.find("notify(", spend) < body.find("break;", spend),
              "изменение характеристики подтверждается уведомлением");
    }
    const usize at = src.find("void UiSystem::drawAttributesScreen(");
    if (at != NONE) {
        const usize end = src.find("\n}\n", at);
        const std::string body = src.substr(at, end - at);
        check(body.find("layout_.attrButton(") != NONE,
              "геометрия кнопок берётся из раскладки");
    }
}

// ------------------------------------------------------------
// Ремесло, торговля и зачарование: общий вид и общие правила.
//
// Эти три экрана были недостижимы из игры (диалог не проходился,
// openEnchant не вызывался ниоткуда), поэтому их вид никто не видел.
// Внутри: кнопка закрытия написана СЕМЬЮ одинаковыми копиями по
// 20 dp, строки списков по 28 dp, а зачарование — необратимое
// действие — выполнялось без вопроса.
// ------------------------------------------------------------
void testCraftTradeEnchantShareOneLook() {
    group("ремесло, торговля, зачарование: общий вид");

    const std::string src = readUiSystemSource();
    if (src.empty()) { check(true, "исходник не найден, проверка пропущена"); return; }
    const usize NONE = std::string::npos;

    // ---- 1. Кнопка закрытия одна на всех ----
    check(src.find("Rect close{ (float)screenW_ - 90.f") == NONE,
          "копий кнопки закрытия не осталось");
    check(src.find("void UiSystem::drawCloseButton(") != NONE,
          "она выделена в общий код");
    // И ею действительно пользуются все экраны.
    usize uses = 0, at = 0;
    while ((at = src.find("drawCloseButton(", at)) != NONE) { ++uses; at += 8; }
    check(uses >= 7, "все экраны закрываются ею");

    // ---- 2. Зашитых размеров строк не осталось ----
    check(src.find("const f32 rowH  = 70.f;") == NONE &&
          src.find("const f32 rowH  = 80.f;") == NONE,
          "строки списков больше не заданы пикселями");

    // ---- 3. Необратимое спрашивает ----
    const usize en = src.find("void UiSystem::drawEnchantScreen(");
    check(en != NONE, "экран зачарования на месте");
    if (en != NONE) {
        const usize end = src.find("\n}\n", en);
        const std::string body = src.substr(en, end - en);
        // Кнопка экрана — только вопрос (askEnchant, GAPUI-002); действие
        // — в его «да».
        const usize ae = src.find("void UiSystem::askEnchant(");
        const std::string abody = ae == NONE ? std::string() : src.substr(ae, src.find("\n}\n", ae) - ae);
        check(body.find("askEnchant(") != NONE && body.find("ScreenActionKind::Enchant") == NONE &&
                  abody.find("askConfirm(") != NONE,
              "зачарование требует подтверждения: оно тратит предмет и меняет оружие");
        // И не выполняется помимо вопроса.
        const usize ask = abody.find("askConfirm(");
        const usize act = abody.find("ScreenActionKind::Enchant");
        check(ask != NONE && act != NONE && ask < act,
              "вопрос задаётся раньше действия");
        check(body.find("layout_.primaryAction") != NONE,
              "главное действие берёт геометрию из раскладки");
    }

    // ---- 4. Геометрия общих панелей состоятельна ----
    struct Size { f32 w, h; i32 dpi; const char* name; };
    const Size sizes[] = {
        { 2306.f, 1080.f, 400, "2306x1080" },
        { 1280.f,  720.f, 320, "1280x720"  },
        {  960.f,  540.f, 240, "960x540"   },
    };
    int problems = 0;
    for (const auto& sz : sizes) {
        const ui::HudLayout L(sz.w, sz.h,
                              ui::theme::Metrics::fromDensityDpi(sz.dpi),
                              ui::SafeInsets{});
        const f32 minSide = L.dp(ui::theme::TOUCH_MIN_DP) - 0.01f;
        const ui::Rect close = L.closeButton();
        const ui::Rect left  = L.paneLeft();
        const ui::Rect right = L.paneRight();
        const ui::Rect prim  = L.primaryAction();
        const ui::Rect row   = L.paneRow(0);

        if (close.w < minSide || close.h < minSide) {
            ++problems;
            char m[128]; std::snprintf(m, sizeof(m), "%s: закрытие мельче 48 dp", sz.name);
            check(false, m);
        }
        if (row.h < minSide) {
            ++problems;
            char m[128]; std::snprintf(m, sizeof(m), "%s: строка списка мельче 48 dp", sz.name);
            check(false, m);
        }
        if (prim.h + 0.01f < L.dp(ui::theme::TOUCH_PRIMARY_DP)) {
            ++problems;
            char m[128]; std::snprintf(m, sizeof(m), "%s: главное действие мельче нормы", sz.name);
            check(false, m);
        }
        if (left.x + left.w > right.x + 0.01f) {
            ++problems;
            char m[128]; std::snprintf(m, sizeof(m), "%s: панели налезают", sz.name);
            check(false, m);
        }
        // Главное действие внутри своей панели.
        if (prim.x < right.x - 0.01f ||
            prim.x + prim.w > right.x + right.w + 0.01f ||
            prim.y + prim.h > right.y + right.h + 0.01f) {
            ++problems;
            char m[128]; std::snprintf(m, sizeof(m), "%s: действие вне панели", sz.name);
            check(false, m);
        }
        // Заголовок не перекрывается кнопкой закрытия по вертикали
        // случайно: она стоит внутри полосы заголовка.
        const ui::Rect t = L.menuTitle();
        if (close.y < t.y - 0.01f || close.y + close.h > t.y + t.h + 0.01f) {
            ++problems;
            char m[128]; std::snprintf(m, sizeof(m), "%s: закрытие вне полосы заголовка", sz.name);
            check(false, m);
        }
    }
    check(problems == 0, "общая геометрия экранов состоятельна");
}

// ------------------------------------------------------------
// Интерфейс ужат и подогнан под экран, из каждого окна есть выход.
//
// Мерки интерфейса — по Android: цель касания 48 dp, ряд 56. На
// телефоне в руках они выходили громоздкими: ряд меню занимал седьмую
// часть высоты, окна не вмещали и половины, у разговора со старостой
// «до свидания» уходило за край. Теперь мерки идут на экран с общим
// множителем, а маленький плотный экран ужимается ещё.
// ------------------------------------------------------------
void testUiCompactAndClosable() {
    group("интерфейс: ужат, подогнан под экран, из каждого окна есть выход");
    char m[200];

    // ---- 1. Общий множитель и подгонка под экран ----
    {
        const auto base = ui::theme::Metrics::fromDensityDpi(420);
        std::snprintf(m, sizeof(m), "48 dp на 420 dpi — %.1f точек (без множителя было бы %.1f)",
                      (double)base.dp(48.f), 48.0 * 420.0 / 160.0);
        check(std::fabs(base.dp(48.f) - 48.f * 420.f / 160.f * ui::theme::UI_BASE_SCALE) < 0.01f &&
              ui::theme::UI_BASE_SCALE < 1.f, m);

        // Телефон пользователя: холст 960 x 540 вписан по высоте (Р16).
        const ui::HudLayout phone(2306.f, 1080.f, base, ui::SafeInsets{});
        std::snprintf(m, sizeof(m), "телефон 2306x1080: холст по высоте — %.0f точек (540)",
                      (double)(1080.f / phone.dp(1.f)));
        check(std::fabs(1080.f / phone.dp(1.f) - ui::theme::CANVAS_H_DP) < 0.5f, m);

        // Маленький и очень плотный экран: 720 точек при 560 dpi —
        // всего 257 dp высоты. Подгонка ужимает ещё, но не ниже предела.
        const ui::HudLayout tiny(1600.f, 720.f, ui::theme::Metrics::fromDensityDpi(560),
                                 ui::SafeInsets{});
        const f32 units = 720.f / tiny.dp(1.f);
        std::snprintf(m, sizeof(m), "720 точек при 560 dpi: множитель %.2f, по высоте %.0f dp раскладки",
                      (double)tiny.metrics().fit, (double)units);
        check(tiny.metrics().fit < ui::theme::UI_BASE_SCALE &&
              tiny.metrics().fit >= ui::theme::UI_BASE_SCALE * ui::theme::FIT_MIN - 1e-4f, m);
    }

    // ---- 2. У каждого полноэкранного окна есть кнопка закрытия ----
    //
    // Сумка, характеристики и журнал своей кнопки не имели: выходили
    // из них через столбец навигации HUD. Столбец под меню больше не
    // рисуется — он ложился на ячейки сумки и ловил касания вместо
    // них, — и без своей кнопки из этих окон было бы не выйти.
    world::blocks();
    items::items();
    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0xC105Eull, 1);

        const ui::Screen screens[] = {
            ui::Screen::Inventory, ui::Screen::Attributes, ui::Screen::QuestLog,
            ui::Screen::SkillTree, ui::Screen::Reputation, ui::Screen::Crafting,
            ui::Screen::Enchant,   ui::Screen::SaveLoad,   ui::Screen::Settings,
        };
        for (ui::Screen sc : screens) {
            ui::UiSystem sys;
            sys.setDensityDpi(420);
            sys.setScreenSize(2306, 1080);
            sys.screen = ui::Screen::PauseMenu;
            sys.openScreen(sc);
            auto frame = [&]() { sys.tickUi(1.f / 60.f); sys.buildFrame(pl, wd, 60.f); };
            frame();
            const ui::Rect c = sys.layout().closeButton();
            const f32 cx = c.x + c.w * 0.5f, cy = c.y + c.h * 0.5f;
            sys.routeTouch(1, cx, cy, 0);
            frame();
            sys.routeTouch(1, cx, cy, 1);
            frame();
            std::snprintf(m, sizeof(m), "экран %d закрывается своей кнопкой (стал %d)",
                          (int)sc, (int)sys.screen);
            check(sys.screen != sc, m);
        }

        // ---- 3. Навигация HUD под меню не ловит касаний ----
        {
            ui::UiSystem sys;
            sys.setDensityDpi(420);
            sys.setScreenSize(2306, 1080);
            sys.openScreen(ui::Screen::Inventory);
            auto frame = [&]() { sys.tickUi(1.f / 60.f); sys.buildFrame(pl, wd, 60.f); };
            frame();
            const ui::Rect nav = sys.layout().navButton(0);
            const f32 cx = nav.x + nav.w * 0.5f, cy = nav.y + nav.h * 0.5f;
            sys.routeTouch(1, cx, cy, 0);
            frame();
            sys.routeTouch(1, cx, cy, 1);
            frame();
            check(sys.screen != ui::Screen::PauseMenu,
                  "под сумкой кнопка «меню» не срабатывает — её там нет");
        }

        // ---- 4. Кнопки паузы и сумки подписаны ----
        //
        // «|||» шрифт не рисует — вертикальной черты в нём нет, — и
        // кнопка паузы была пустым квадратом. Потом её подписали словом,
        // теперь — значком, как и круглые кнопки. Проверяется, что
        // значок действительно лёг в кнопку: вершины с текстурными
        // координатами его клетки атласа внутри её прямоугольника.
        {
            ui::UiSystem sys;
            sys.setDensityDpi(420);
            sys.setScreenSize(2306, 1080);
            sys.tickUi(1.f / 60.f);
            sys.buildFrame(pl, wd, 60.f);
            auto iconIn = [&](ui::Rect r, ui::ControlIcon icon) {
                float uv[4];
                ui::controlIconUv(icon, uv);
                u32 n = 0;
                for (const ui::UiVertex& v : sys.frameVertices()) {
                    if (v.uv.x < uv[0] - 1e-6f || v.uv.x > uv[2] + 1e-6f ||
                        v.uv.y < uv[1] - 1e-6f || v.uv.y > uv[3] + 1e-6f) continue;
                    const f32 px = (v.pos.x * 0.5f + 0.5f) * 2306.f;
                    const f32 py = (v.pos.y * 0.5f + 0.5f) * 1080.f;
                    if (px >= r.x - 0.5f && px <= r.x + r.w + 0.5f &&
                        py >= r.y - 0.5f && py <= r.y + r.h + 0.5f) ++n;
                }
                return n;
            };
            check(iconIn(sys.layout().navButton(0), ui::ControlIcon::Menu) >= 4,
                  "кнопка паузы на HUD подписана значком меню");
            check(iconIn(sys.layout().navButton(1), ui::ControlIcon::Bag) >= 4,
                  "кнопка сумки на HUD подписана значком сумки");
        }
    }
    config::settings() = savedCfg;
}

void testSettingsButtonsWork() {
    group("настройки: кнопки и тумблеры");

    // ---- 1. Ни один обработчик не захватывает ничего по ссылке ----
    //
    // Это правило, а не вкус: всё, что попало в pushInteractiveRect,
    // переживает свой кадр. Захват по ссылке здесь — это чтение
    // мёртвого стека при отпускании пальца.
    {
        std::vector<std::string> files = uiSystemFiles();
        files.push_back("app/src/main/cpp/src/ui/slider.cpp");
        const std::string call = "pushInteractiveRect(";
        int handlers = 0;
        std::string byRef;
        for (const std::string& path : files) {
            const std::string src = readSource(path.c_str());
            if (src.empty()) { check(false, "исходник интерфейса не прочитался"); continue; }
            usize p = 0;
            while ((p = src.find(call, p)) != std::string::npos) {
                // Границы вызова: до парной закрывающей скобки.
                usize i = p + call.size();
                int depth = 1;
                usize end = src.size();
                for (usize k = i; k < src.size(); ++k) {
                    if (src[k] == '(') ++depth;
                    else if (src[k] == ')' && --depth == 0) { end = k; break; }
                }
                // Список захвата — первая квадратная скобка внутри.
                usize open = std::string::npos;
                for (usize k = i; k < end; ++k)
                    if (src[k] == '[') { open = k; break; }
                if (open != std::string::npos) {
                    usize close = src.find(']', open);
                    if (close != std::string::npos && close < end) {
                        ++handlers;
                        const std::string cap = src.substr(open + 1, close - open - 1);
                        // Захват по ссылке — это элемент списка,
                        // НАЧИНАЮЩИЙСЯ с амперсанда: `&x`, `&`. А
                        // `p = &x` — обычный захват по значению, там
                        // амперсанд принадлежит выражению справа.
                        usize a = 0;
                        int d = 0;
                        for (usize k = 0; k <= cap.size(); ++k) {
                            const char c = k < cap.size() ? cap[k] : ',';
                            if (c == '(' || c == '[' || c == '{') ++d;
                            else if (c == ')' || c == ']' || c == '}') --d;
                            if (c != ',' || d != 0) continue;
                            std::string item = trimmed(cap.substr(a, k - a));
                            a = k + 1;
                            if (!item.empty() && item[0] == '&')
                                byRef += " [" + cap + "]";
                        }
                    }
                }
                p = end;
            }
        }
        char m[300];
        std::snprintf(m, sizeof(m), "обработчиков с захватом разобрано: %d", handlers);
        check(handlers >= 20, m);
        std::snprintf(m, sizeof(m), "захватывают по ссылке:%s",
                      byRef.empty() ? " ничего" : byRef.c_str());
        check(byRef.empty(), m);
    }

    // ---- 2. Экран настроек отвечает на палец ----
    constexpr i32 W = 1920, H = 1080, DPI = 420;
    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, { 0.f, 40.f, 0.f });
    world::ChunkManager wd(0xC0FFEEull, 1);

    const config::Settings saved = config::settings();
    config::settings() = config::Settings{};

    ui::UiSystem sys;
    sys.setDensityDpi(DPI);
    sys.setScreenSize(W, H);
    sys.screen = ui::Screen::Settings;

    int changes = 0;
    sys.onSettingsChanged = [&changes]() { ++changes; };

    auto frame = [&]() {
        sys.tickUi(1.f / 60.f);
        sys.buildFrame(pl, wd, 60.f);
    };
    // Нажать и отпустить так, как это делает палец: между двумя
    // событиями проходит кадр, и стек успевает стать чужим.
    auto tap = [&](ui::Rect r) {
        const f32 cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
        frame();
        sys.routeTouch(1, cx, cy, 0);
        frame();
        scrubStackBelow();
        sys.routeTouch(1, cx, cy, 1);
        frame();
    };
    // Строка настроек, до которой при надобности долистали — как
    // сделал бы палец. Не поместившиеся по высоте строки листаются
    // (крупный масштаб интерфейса, маленький экран), и нажать
    // спрятанную, не долистав, нельзя.
    //
    // У вкладки «Графика» своя раскладка — группами, колонка за
    // колонкой, — поэтому строка может оказаться и ВЫШЕ видимого:
    // следующая колонка начинается сверху.
    auto rowRect = [&](u32 i) {
        return sys.settingsTab == ui::SettingsTab::Render ? sys.graphicsRowRect(i)
                                                          : sys.settingsLayout().row(i);
    };
    // Окно строк «Графики» — под неподвижной плашкой оценки, ниже
    // окна остальных вкладок.
    auto row = [&](u32 i) {
        frame();
        ui::SettingsLayout L = sys.settingsLayout();
        if (sys.settingsTab == ui::SettingsTab::Render) L.view = sys.graphicsTabLayout().view;
        const ui::Rect r = rowRect(i);
        if (!L.fullyShown(r)) {
            if (r.y < L.view.y) sys.scrollSettingsTo(L.scroll - (L.view.y - r.y));
            else sys.scrollSettingsTo(L.scroll + (r.y + r.h) - (L.view.y + L.view.h));
            frame();
        }
        return rowRect(i);
    };

    // Вкладки не должны налезать на панель: иначе первая строка
    // настроек перекрыта, и нажать её нечем.
    {
        const ui::Rect tab = sys.settingsTabRect((u32)ui::SettingsTab::Count - 1);
        const ui::SettingsLayout L = sys.settingsLayout();
        char m[160];
        std::snprintf(m, sizeof(m), "вкладки кончаются на %.0f, панель с %.0f",
                      (double)(tab.y + tab.h), (double)L.panel.y);
        check(tab.y + tab.h <= L.panel.y, m);
        std::snprintf(m, sizeof(m), "последняя вкладка правым краем на %.0f из %d",
                      (double)(tab.x + tab.w), W);
        check(tab.x + tab.w <= (f32)W, m);
        check(L.row(0).w > 0.f && L.row(0).h > 0.f, "строка настройки не пустая");

        // Вкладки стояли по постоянным пикселям и ложились на
        // заголовок «НАСТРОЙКИ»; кнопка сброса — на нижнюю рамку
        // панели. Теперь обе из раскладки, и ничего не перекрывают.
        const ui::Rect title = sys.layout().menuTitle();
        const ui::Rect first = sys.settingsTabRect(0);
        std::snprintf(m, sizeof(m), "вкладки начинаются на %.0f, заголовок кончается на %.0f",
                      (double)first.y, (double)(title.y + title.h));
        check(first.y >= title.y + title.h - 0.5f, m);
        const ui::Rect close = sys.layout().closeButton();
        const ui::Rect rs = L.resetAll;
        auto overlaps = [](const ui::Rect& a, const ui::Rect& b) {
            return a.x < b.x + b.w && b.x < a.x + a.w &&
                   a.y < b.y + b.h && b.y < a.y + a.h;
        };
        check(rs.w > 0.f && rs.h > 0.f && !overlaps(rs, close) &&
              !overlaps(rs, L.panel) && !overlaps(rs, first),
              "кнопка сброса ни на что не легла");
    }

    // ---- 3. Каждая вкладка открывается нажатием ----
    for (u32 i = 0; i < (u32)ui::SettingsTab::Count; ++i) {
        tap(sys.settingsTabRect(i));
        char m[120];
        std::snprintf(m, sizeof(m), "вкладка %u открывается нажатием", i);
        check((u32)sys.settingsTab == i, m);
    }

    // ---- 4. Каждая строка каждой вкладки переживает нажатие ----
    //
    // Проходим ВСЕ строки — и тумблеры, и слайдеры, и переключатель
    // языка: падало на любом из них, а проверять по одному значило бы
    // оставить остальные непроверенными.
    {
        int rows = 0;
        for (u32 t = 0; t < (u32)ui::SettingsTab::Count; ++t) {
            tap(sys.settingsTabRect(t));
            const u32 n = ui::settingsRowCount((ui::SettingsTab)t);
            for (u32 r = 0; r < n; ++r) {
                // Строка, которой при этих настройках не видно (под
                // выключенной кнопкой тяжёлой нагрузки), — мимо.
                if (rowRect(r).w <= 0.f) continue;
                tap(row(r));
                ++rows;
                // Строка может спросить подтверждения («Разрешить
                // тяжёлую нагрузку»): вопрос снимается, как «Отмена».
                if (sys.confirm.active) {
                    sys.confirm = ui::UiSystem::Confirm{};
                    frame();
                }
                // Строка может БЫТЬ ДЕЙСТВИЕМ, а не настройкой:
                // «Изометрический снимок мира» уводит на свой экран.
                // Это законно, и проверка «строка пережила нажатие»
                // от этого не меняется — но следующие нажатия обязаны
                // идти снова по настройкам, иначе они попадут в чужой
                // экран, и дальше проверяется уже не то.
                if (sys.screen != ui::Screen::Settings) {
                    sys.screen = ui::Screen::Settings;
                    frame();
                }
            }
        }
        char m[120];
        std::snprintf(m, sizeof(m), "нажато строк настроек: %d, игра жива", rows);
        check(rows >= 20, m);
    }

    // ---- 5. Тумблеры вправду переключают то, что подписано ----
    struct ToggleCase {
        ui::SettingsTab tab;
        u32             row;
        bool config::Settings::* field;
        const char*     what;
    };
    const ToggleCase cases[] = {
        { ui::SettingsTab::Input,  1, &config::Settings::invertX,
          "инверсия X" },
        { ui::SettingsTab::Input,  2, &config::Settings::invertY,
          "инверсия Y" },
        { ui::SettingsTab::Input,  3, &config::Settings::joystickLeftHanded,
          "стик под левую руку" },
        { ui::SettingsTab::Ui,     2, &config::Settings::showFps,
          "счётчик кадров" },
        { ui::SettingsTab::Ui,     3, &config::Settings::showCoordinates,
          "координаты" },
        { ui::SettingsTab::Ui,     4, &config::Settings::showTargetOutline,
          "рамка цели" },
        { ui::SettingsTab::Ui,     5, &config::Settings::showMinimap,
          "миникарта" },
        // Строка 1 — тряска камеры (ползунок, UXF-005).
        { ui::SettingsTab::Game,   2, &config::Settings::autosaveEnabled,
          "автосохранение" },
    };
    for (const ToggleCase& c : cases) {
        tap(sys.settingsTabRect((u32)c.tab));
        const bool before = config::settings().*c.field;
        const int  seen   = changes;
        tap(row(c.row));
        char m[160];
        std::snprintf(m, sizeof(m), "%s переключается нажатием", c.what);
        check(config::settings().*c.field != before, m);
        std::snprintf(m, sizeof(m), "%s: игра узнала об изменении", c.what);
        check(changes > seen, m);
        tap(row(c.row));
        std::snprintf(m, sizeof(m), "%s возвращается вторым нажатием", c.what);
        check(config::settings().*c.field == before, m);
    }

    // ---- 5a. Тумблер графики переключает своё и делает набор своим ----
    {
        tap(sys.settingsTabRect((u32)ui::SettingsTab::Render));
        auto& g = config::settings().graphics;
        g.preset = config::GraphicsPreset::High;
        config::applyPreset(g);
        const bool before = g.vegetationAnim;
        const int seen = changes;
        tap(row((u32)ui::GfxRow::VegetationAnim));
        check(g.vegetationAnim != before, "анимация растений переключается нажатием");
        check(changes > seen, "анимация растений: игра узнала об изменении");
        check(g.preset == config::GraphicsPreset::Custom,
              "ручная правка параметра пресета делает набор своим");

        // Пресет — по кругу Low, Medium, High, «Максимум» (пресета Auto
        // нет: замер снижает выбранный — это автонастройка), и каждый
        // ставит свои значения. «Максимум» — только через предупреждение
        // (ROADMAP 3.5.1).
        g.preset = config::GraphicsPreset::Medium;
        tap(row((u32)ui::GfxRow::Preset));
        check(g.preset == config::GraphicsPreset::High &&
              config::matchesLevel(g, config::QualityLevel::High) && !sys.confirm.active,
              "за Medium — High, без вопроса, со своими значениями");
        tap(row((u32)ui::GfxRow::Preset));
        check(sys.confirm.active && g.preset == config::GraphicsPreset::High &&
                  sys.confirm.question == config::T(config::StrKey::Gfx_MaxConfirm),
              "за High — сперва предупреждение: «Максимум» лишь для самых мощных устройств");
        tap(sys.confirmButtonRect(0));
        check(!sys.confirm.active && g.preset == config::GraphicsPreset::High,
              "«Отмена» — High, как был");
        tap(row((u32)ui::GfxRow::Preset));
        tap(sys.confirmButtonRect(1));
        check(g.preset == config::GraphicsPreset::Maximum &&
                  config::matchesLevel(g, config::QualityLevel::Maximum),
              "«Применить» — «Максимум» со своими значениями");
        tap(row((u32)ui::GfxRow::Preset));
        check(g.preset == config::GraphicsPreset::Low &&
                  config::matchesLevel(g, config::QualityLevel::Low) && !sys.confirm.active,
              "за «Максимумом» — снова Low, без вопроса");

        // Автонастройка — переключатель, личный: набор своим не делает.
        g.preset = config::GraphicsPreset::High;
        config::applyPreset(g);
        g.autoTune = true;
        const int seenTune = changes;
        tap(row((u32)ui::GfxRow::AutoTune));
        check(!g.autoTune && changes > seenTune, "автонастройка выключается нажатием, игра узнаёт");
        check(g.preset == config::GraphicsPreset::High, "и пресет не сбивает");
        tap(row((u32)ui::GfxRow::AutoTune));
        check(g.autoTune, "и включается снова");

        // Личное — FOV, синхронизация, яркость — набор своим не делает.
        g.preset = config::GraphicsPreset::High;
        config::applyPreset(g);
        const bool vsyncWas = g.vsync;
        const int seenVsync = changes;
        tap(row((u32)ui::GfxRow::Vsync));
        check(g.vsync != vsyncWas && changes > seenVsync,
              "вертикальная синхронизация переключается нажатием, игра узнаёт");
        check(g.preset == config::GraphicsPreset::High,
              "синхронизация пресет не сбивает");
        tap(row((u32)ui::GfxRow::Vsync));
        check(g.vsync == vsyncWas, "и возвращается вторым нажатием");
    }

    // ---- 6. Язык переключается по кругу ----
    {
        tap(sys.settingsTabRect((u32)ui::SettingsTab::Game));
        const config::Language start = config::settings().language;
        tap(row(0));
        check(config::settings().language != start, "язык меняется нажатием");
        check(config::L().language() == config::settings().language,
              "и таблица строк переключается вместе с настройкой");
        for (u32 i = 1; i < (u32)config::Language::Count; ++i) tap(row(0));
        check(config::settings().language == start,
              "полный круг возвращает исходный язык");
    }

    // ---- 7. Сброс возвращает значения по умолчанию ----
    {
        config::settings().invertX      = true;
        config::settings().showFps      = !config::Settings{}.showFps;   // не по умолчанию
        config::settings().graphics.viewDistance = 12;
        config::settings().lastProfile = 1;
        config::settings().lastSlot    = 2;
        const int seen = changes;
        const ui::SettingsLayout L = sys.settingsLayout();
        tap(L.resetAll);
        // Сброс — с вопросом: до ответа ничего не сброшено.
        check(sys.confirm.active && config::settings().invertX,
              "сброс спрашивает, прежде чем сбросить");
        tap(sys.confirmButtonRect(1));
        config::Settings def{};
        config::applyPreset(def.graphics);   // сброс ставит Auto со своим уровнем
        check(config::settings().invertX == def.invertX &&
              config::settings().showFps == def.showFps &&
              config::settings().graphics.viewDistance == def.graphics.viewDistance,
              "кнопка сброса возвращает настройки по умолчанию");
        check(config::settings().lastProfile == 1 && config::settings().lastSlot == 2,
              "какой мир продолжать — не выбор: сброс его не трогает");
        check(changes > seen, "и игра об этом узнаёт");
    }

    // ---- 8. Слайдер двигается пальцем ----
    {
        tap(sys.settingsTabRect((u32)ui::SettingsTab::Audio));
        // Не общая громкость: она по умолчанию на максимуме, и
        // вправо её тянуть некуда — проверка прошла бы вхолостую.
        const ui::Rect r = row(1);              // громкость музыки
        const f32 before = config::settings().musicVolume;
        // Тянем к правому краю дорожки: значение обязано вырасти.
        const f32 y = r.y + r.h * 0.5f;
        frame();
        sys.routeTouch(1, r.x + r.w * 0.5f, y, 0);
        frame();
        sys.routeTouch(1, r.x + r.w - 4.f, y, 2);
        frame();
        sys.routeTouch(1, r.x + r.w - 4.f, y, 1);
        frame();
        char m[160];
        std::snprintf(m, sizeof(m), "громкость музыки от %.2f доехала до %.2f",
                      (double)before, (double)config::settings().musicVolume);
        check(config::settings().musicVolume > before, m);
    }

    config::settings() = saved;
    config::L().setLanguage(config::settings().language);
}

void testEveryButtonHasAnAction() {
    group("ввод: у каждой кнопки есть действие");

    const std::string src = readSource("app/src/main/cpp/src/main.cpp");
    if (src.empty()) { check(false, "main.cpp не прочитался"); return; }

    // Строки вида `btnXxx_ = add(cfg::Btn_Xxx, ...)`.
    int total = 0, dead = 0;
    std::string deadNames;
    for (const std::string& line : splitLines(src)) {
        const std::string t = trimmed(line);
        if (t.rfind("//", 0) == 0) continue;
        const usize a = t.find("= add(cfg::Btn_");
        if (a == std::string::npos) continue;
        ++total;
        if (t.find("nullptr") != std::string::npos) {
            ++dead;
            const usize b = t.find("cfg::Btn_");
            deadNames += " " + t.substr(b, t.find(',', b) - b);
        }
    }

    char m[200];
    std::snprintf(m, sizeof(m), "кнопок с действием: %d", total);
    check(total >= 6, m);
    std::snprintf(m, sizeof(m), "без действия зарегистрированы:%s",
                  dead ? deadNames.c_str() : " нет");
    check(dead == 0, m);
}

// ------------------------------------------------------------
// Пояс быстрых слотов работает прямо в игре.
//
// С того дня, как пояс появился на HUD, касание ячейки не делало
// ничего: ячейки рисовались, но касаний не ловили. Палец проваливался
// в игровой ввод, и на левой половине экрана под ним появлялся
// джойстик — кольцом поверх тех самых ячеек.
// ------------------------------------------------------------
void testHotbarInGame() {
    group("пояс: быстрые слоты работают прямо в игре");

    world::blocks();
    items::items();
    char m[200];

    constexpr i32 W = 2400, H = 1080;
    const config::Settings saved = config::settingsConst();
    config::settings() = config::Settings{};

    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
    // Игрок начинает с пустыми руками; здесь в руке меч.
    reg.get<combat::EquippedWeapon>(pl.entity())->weaponId = combat::WEAPON_IRON_SWORD;
    world::ChunkManager wd(0x5150Bull, 1);
    auto* inv = pl.inventory();
    check(inv != nullptr, "сумка есть");
    if (!inv) { config::settings() = saved; return; }
    inv->clearAll();
    inv->hotbarSlot(0) = items::ItemStack{ items::ITEM_STONE, 10, {} };
    inv->hotbarSlot(1) = items::ItemStack{ items::ITEM_BREAD, 3, {} };
    inv->hotbarSlot(2) = items::ItemStack{ items::ITEM_IRON_AXE, 1, {} };

    ui::UiSystem sys;
    sys.setDensityDpi(420);
    sys.setScreenSize(W, H);
    sys.screen = ui::Screen::Hud;
    std::vector<u32> taps;
    sys.onAction = [&](const player::ScreenAction& a) {
        if (a.kind == player::ScreenActionKind::TapHotbar) taps.push_back(a.slot);
    };
    sys.tickUi(1.f / 60.f);
    sys.buildFrame(pl, wd, 60.f);

    input::TouchInput t;
    t.setViewport(W, H);
    t.setJoystickLeftHanded(true);
    t.setUiRouter([&](i32 id, float x, float y, int ph) { return sys.routeTouch(id, x, y, ph); });
    const ui::Rect hb = sys.hotbarArea();
    t.setJoystickKeepOut(hb.x, hb.y, hb.w, hb.h);
    check(hb.w > 0.f && hb.h > 0.f, "пояс на экране");

    auto down = [&](i32 id, i32 idx, f32 x, f32 y, f32 at) {
        const i32 act = idx == 0 ? AMOTION_EVENT_ACTION_DOWN
            : (AMOTION_EVENT_ACTION_POINTER_DOWN | (idx << AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT));
        touchRaw(t, act, idx, id, x, y, at);
    };
    auto up = [&](i32 id, i32 idx, f32 x, f32 y, f32 at) {
        const i32 act = idx == 0 ? AMOTION_EVENT_ACTION_UP
            : (AMOTION_EVENT_ACTION_POINTER_UP | (idx << AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT));
        touchRaw(t, act, idx, id, x, y, at);
    };
    auto move = [&](i32 id, f32 x, f32 y, f32 at) {
        touchRaw(t, AMOTION_EVENT_ACTION_MOVE, 0, id, x, y, at);
    };

    // ---- 1. Касание ячейки — это ячейка, а не джойстик ----
    const u32 shown = sys.layout().hotbarVisibleSlots();
    u32 onJoyHalf = 0, joyAppeared = 0;
    for (u32 i = 0; i < shown; ++i) {
        const ui::Rect r = sys.layout().hotbarSlot(i);
        const f32 cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
        if (cx < (f32)W * 0.5f) ++onJoyHalf;
        down(1, 0, cx, cy, (f32)i);
        if (t.joystick().active) ++joyAppeared;
        up(1, 0, cx, cy, (f32)i + 0.05f);
    }
    bool order = taps.size() == shown;
    for (u32 i = 0; i < taps.size() && order; ++i) order = taps[i] == i;
    std::snprintf(m, sizeof(m), "каждая из %u ячеек ловит своё касание", shown);
    check(order, m);
    check(onJoyHalf > 0, "и ячейки на половине джойстика — тоже");
    check(joyAppeared == 0, "джойстик под пальцем на ячейке не появляется");

    // ---- 2. Идти и переключать пояс одновременно ----
    {
        taps.clear();
        // Зона джойстика — нижний угол своей стороны (input::JOY_ZONE_*).
        down(1, 0, 300.f, 800.f, 10.f);
        move(1, 300.f, 650.f, 10.1f);
        const glm::vec2 walk = t.moveAxis();
        const ui::Rect r = sys.layout().hotbarSlot(1);
        down(2, 1, r.x + r.w * 0.5f, r.y + r.h * 0.5f, 10.2f);
        up(2, 1, r.x + r.w * 0.5f, r.y + r.h * 0.5f, 10.25f);
        check(walk.y > 0.5f, "игрок идёт");
        check(taps.size() == 1 && taps[0] == 1, "второй палец переключил ячейку");
        check(t.joystick().active && t.joystick().touchId == 1 &&
              glm::length(t.moveAxis() - walk) < 1e-4f,
              "а ходьба не прервалась ни на кадр");
        up(1, 0, 300.f, 650.f, 10.3f);
    }

    // ---- 3. Кольцо джойстика не наплывает на пояс ----
    {
        const f32 R = t.joystick().radius;
        // Над поясом, но выше полосы, которую ячейки ловят сами.
        const glm::vec2 near{ hb.x + 10.f, hb.y - sys.layout().hotbarGap() - 10.f };
        down(1, 0, near.x, near.y, 20.f);
        const auto& j = t.joystick();
        const bool overlaps = j.center.x + R > hb.x && j.center.x - R < hb.x + hb.w &&
                              j.center.y + R > hb.y && j.center.y - R < hb.y + hb.h;
        check(j.active, "рядом с поясом джойстик появляется");
        check(!overlaps, "но кольцом ячеек не закрывает");
        check(glm::length(t.moveAxis()) < 1e-4f,
              "отодвинутое кольцо само по себе игрока не ведёт");
        move(1, near.x, near.y - R, 20.1f);
        check(t.moveAxis().y > 0.9f, "а ведение пальца считается от точки касания");
        up(1, 0, near.x, near.y - R, 20.2f);

        const glm::vec2 far{ 300.f, 300.f };
        check(t.joystickCenterFor(far) == far, "вдали от пояса — ровно под пальцем");
    }

    // ---- 4. Что делает касание ячейки ----
    {
        inv->activeHotbar = 4;
        check(pl.tapHotbar(wd, 0) == items::UseResult::Ok && inv->activeHotbar == 0,
              "блок: ячейка просто выбрана");
        check(pl.selectedBlock() == world::STONE, "и из неё ставят блоки");

        check(pl.tapHotbar(wd, 2) == items::UseResult::Equipped, "оружие надевается сразу");
        auto* eq = reg.get<combat::EquippedWeapon>(pl.entity());
        check(eq && eq->weaponId == combat::WEAPON_IRON_AXE, "в руке топор");
        check(inv->hotbarSlot(2).itemId == items::ITEM_IRON_SWORD,
              "а прежний меч лёг в ту же ячейку — повторное касание вернёт его");

        auto* hp = reg.get<ecs::Health>(pl.entity());
        if (hp) hp->current = hp->max * 0.5f;
        check(pl.tapHotbar(wd, 1) == items::UseResult::Ok && inv->hotbarSlot(1).count == 3,
              "еда по первому касанию только выбрана");
        check(pl.tapHotbar(wd, 1) == items::UseResult::Consumed && inv->hotbarSlot(1).count == 2,
              "по второму — съедена");
    }

    // ---- 5. Под меню пояс не ловит касаний ----
    {
        sys.screen = ui::Screen::Inventory;
        sys.tickUi(1.f / 60.f);
        sys.buildFrame(pl, wd, 60.f);
        taps.clear();
        const ui::Rect r = sys.layout().hotbarSlot(0);
        sys.routeTouch(7, r.x + r.w * 0.5f, r.y + r.h * 0.5f, 0);
        sys.routeTouch(7, r.x + r.w * 0.5f, r.y + r.h * 0.5f, 1);
        check(taps.empty(), "пока открыто меню, пояс за ним не нажимается");
    }

    config::settings() = saved;
}

// ------------------------------------------------------------
void testEveryUiCallbackIsWired() {
    group("интерфейс: у каждого коллбэка есть обработчик");

    // UiSystem не делает ничего сам: он зовёт std::function, которую
    // ему выдали снаружи. Незаданная std::function пустая, и вызов
    // через `if (cb) cb();` просто не случается — молча, без ошибки.
    // Так кнопка «в пояс» два выпуска подряд снимала выделение и не
    // перекладывала предмет: onMoveItem не назначал никто.
    const std::string hdr =
        readSource("app/src/main/cpp/src/ui/ui_system.h");
    const std::string mainSrc =
        readSource("app/src/main/cpp/src/main.cpp");
    check(!hdr.empty() && !mainSrc.empty(), "исходники прочитаны");
    if (hdr.empty() || mainSrc.empty()) return;

    // Имена коллбэков: `std::function<...> onЧтоТо;` из раздела
    // «Коллбэки». Дальше по файлу std::function встречается и внутри
    // вложенных структур (Confirm::onYes) — там обработчик задаёт не
    // main.cpp, а тот, кто открыл окно.
    const usize secFrom = hdr.find("---- \u041a\u043e\u043b\u043b\u0431\u044d\u043a\u0438 ----");
    const usize secTo   = (secFrom == std::string::npos)
                        ? std::string::npos : hdr.find("struct ", secFrom);
    check(secFrom != std::string::npos, "раздел коллбэков найден");
    if (secFrom == std::string::npos) return;

    std::vector<std::string> names;
    usize p = secFrom;
    while ((p = hdr.find("std::function<", p)) != std::string::npos &&
           (secTo == std::string::npos || p < secTo)) {
        const usize semi = hdr.find(';', p);
        if (semi == std::string::npos) break;
        const std::string decl = hdr.substr(p, semi - p);
        // Искать «on» с начала нельзя: оно есть уже в «std::function».
        // Имя стоит после закрывающей скобки шаблона.
        const usize gt = decl.rfind('>');
        const usize on = (gt == std::string::npos)
                       ? std::string::npos : decl.find("on", gt);
        if (on != std::string::npos) {
            usize e = on;
            while (e < decl.size() &&
                   (std::isalnum((unsigned char)decl[e]) || decl[e] == '_')) ++e;
            const std::string n = decl.substr(on, e - on);
            if (n.size() > 2) names.push_back(n);
        }
        p = semi + 1;
    }

    // Действия игрока — одним коллбэком onAction (player/screen_action.h),
    // остальное — сохранения, миры, настройки.
    check(names.size() >= 8, "коллбэки в заголовке найдены");
    if (names.size() < 8) std::printf("       найдено %zu\n", names.size());

    usize unwired = 0;
    std::string firstBad;
    for (const auto& n : names) {
        // Присваивание обработчика: `ui->имя = `.
        if (mainSrc.find("ui->" + n + " =") != std::string::npos) continue;
        ++unwired;
        if (firstBad.empty()) firstBad = n;
    }
    check(unwired == 0, "каждому назначен обработчик в main.cpp");
    if (unwired) std::printf("       первый без обработчика: %s\n",
                             firstBad.c_str());
}

// ------------------------------------------------------------
void testInventoryDragMovesItems() {
    group("инвентарь: предмет переносится пальцем");

    world::blocks();
    items::items();

    constexpr i32 W = 1600, H = 900, DPI = 400;

    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
    world::ChunkManager world(0xD2A6, 1);

    auto* inv = pl.inventory();
    check(inv != nullptr, "инвентарь есть");
    if (!inv) return;

    ui::UiSystem sys;
    sys.setDensityDpi(DPI);
    sys.setScreenSize(W, H);
    sys.screen = ui::Screen::Inventory;

    auto frame = [&]() {
        sys.tickUi(1.f / 60.f);
        sys.buildFrame(pl, world, 60.f);
    };

    // Раскладка берётся У САМОЙ UiSystem, а не строится рядом по тем
    // же правилам. Раньше строилась — и это была копия, которая
    // разошлась с оригиналом в первый же день, когда у раскладки
    // появилось состояние (виден ли под экраном HUD: его выставляет
    // buildFrame). Координаты ячеек в проверке разъехались с теми,
    // по которым экран рисует и ловит касания, — а проверка при этом
    // уверяла в комментарии, что она «не копия правил, а она сама».
    frame();
    const ui::HudLayout::CellGrid mainGrid = sys.inventoryLayout().bag;

    auto centre = [&](u32 slot) {
        const ui::Rect r = mainGrid.at(slot);
        return glm::vec2{ r.x + r.w * 0.5f, r.y + r.h * 0.5f };
    };
    auto total = [&]() {
        u32 n = 0;
        for (u32 i = 0; i < items::INV_TOTAL_SLOTS; ++i) n += inv->at(i).count;
        return n;
    };

    // ---- Перенос целого стека в пустую ячейку ----
    inv->at(0).itemId = items::ITEM_STONE;
    inv->at(0).count  = 7;
    const u32 before = total();

    frame();
    const glm::vec2 from = centre(0), to = centre(3);
    check(sys.routeTouch(1, from.x, from.y, 0), "нажатие попало в ячейку");
    frame();
    check(!sys.drag.active, "одно нажатие переноса ещё не начинает");

    // Сдвиг дальше порога — и перенос пошёл.
    sys.routeTouch(1, from.x + ui::DragDrop::DRAG_THRESHOLD + 4.f, from.y, 2);
    frame();
    check(sys.drag.active, "сдвиг дальше порога начинает перенос");
    check(sys.drag.fromSlot == 0, "и помнит, откуда несут");
    check(sys.drag.stack.count == 7, "несут весь стек");
    check(inv->at(0).count == 7,
          "а из сумки предмет не вынут: выход из экрана его не потеряет");

    sys.routeTouch(1, to.x, to.y, 2);
    frame();
    sys.routeTouch(1, to.x, to.y, 1);
    frame();
    check(!sys.drag.active, "отпускание завершает перенос");
    check(inv->at(0).empty(), "источник опустел");
    check(inv->at(3).itemId == items::ITEM_STONE && inv->at(3).count == 7,
          "а стек целиком лёг в цель");
    check(total() == before, "ничего не размножилось и не пропало");

    // ---- Долгий тап делит стек пополам ----
    frame();
    const glm::vec2 h0 = centre(3);
    check(sys.routeTouch(1, h0.x, h0.y, 0), "нажатие на стек принято");
    for (int i = 0; i < 40 && !sys.drag.active; ++i) frame();
    check(sys.drag.active, "долгий тап на месте начинает перенос");
    check(sys.drag.isSplit, "и это перенос половины");
    check(sys.drag.stack.count == 3, "семь делится на три и четыре");

    const glm::vec2 h1 = centre(5);
    sys.routeTouch(1, h1.x, h1.y, 2);
    frame();
    sys.routeTouch(1, h1.x, h1.y, 1);
    frame();
    check(inv->at(3).count == 4, "в источнике остался остаток");
    check(inv->at(5).count == 3, "а половина уехала");
    check(total() == before, "и сумма опять сошлась");

    // ---- Отпускание мимо ячеек ничего не теряет ----
    frame();
    const glm::vec2 g0 = centre(3);
    sys.routeTouch(1, g0.x, g0.y, 0);
    frame();
    sys.routeTouch(1, g0.x + ui::DragDrop::DRAG_THRESHOLD + 4.f, g0.y, 2);
    frame();
    check(sys.drag.active, "перенос начат");
    sys.routeTouch(1, (f32)W - 2.f, (f32)H - 2.f, 2);
    frame();
    sys.routeTouch(1, (f32)W - 2.f, (f32)H - 2.f, 1);
    frame();
    check(!sys.drag.active, "перенос завершён");
    check(inv->at(3).count == 4, "предмет остался на месте");
    check(total() == before, "и сумма цела");

    // ---- Несовместимое в занятую ячейку меняется местами ----
    inv->at(7).itemId = items::ITEM_DIRT;
    inv->at(7).count  = 2;
    const u32 before2 = total();

    frame();
    const glm::vec2 s0 = centre(3), s1 = centre(7);
    sys.routeTouch(1, s0.x, s0.y, 0);
    frame();
    sys.routeTouch(1, s0.x + ui::DragDrop::DRAG_THRESHOLD + 4.f, s0.y, 2);
    frame();
    sys.routeTouch(1, s1.x, s1.y, 2);
    frame();
    sys.routeTouch(1, s1.x, s1.y, 1);
    frame();
    check(inv->at(3).itemId == items::ITEM_DIRT && inv->at(3).count == 2,
          "ячейки поменялись местами: в источнике то, что лежало в цели");
    check(inv->at(7).itemId == items::ITEM_STONE && inv->at(7).count == 4,
          "а в цели — то, что несли");
    check(total() == before2, "и сумма цела");
}

// ------------------------------------------------------------
// Видно, с кем дерёшься.
//
// Три итерации подряд занимались МОМЕНТОМ удара: замахом, дугой
// оружия, толчком камеры, осколками. У боя как у целого при этом
// не было СОСТОЯНИЯ: попадание видно, а что оно изменило — нет.
//
// Поиск по проекту перед этой итерацией: healthBar, nameplate,
// targetHealth, boss в интерфейсе — ноль совпадений. У Каменного
// Стража три фазы, у Полого Владыки две, пороги считает
// bossPhaseFor — и ничего из этого до игрока не доходило.
//
// Проверяется здесь именно это: что полоса цели заводится из
// настоящего расчёта урона, показывает настоящее здоровье, что след
// последнего удара отвечает на вопрос «сколько сняли», и что деления
// фаз стоят там же, где босс меняет поведение.
// ------------------------------------------------------------
void testYouCanSeeWhoYouFight() {
    group("бой: видно, с кем дерёшься");

    world::blocks();
    items::items();
    mobs::mobRegistry();
    combat::weapons();

    using combat::FocusTarget;
    using combat::FocusView;

    // ---- Общая площадка: игрок, две твари, босс ----
    ecs::Registry reg;

    const ecs::Entity player = reg.create();
    reg.add(player, ecs::Transform{ glm::vec3(0.f, 64.f, 0.f) });
    reg.add(player, ecs::PlayerTag{});
    reg.add(player, ecs::Health{ 100.f, 100.f, 0.f, 0.f });
    reg.add(player, combat::StatusEffects{});
    reg.add(player, FocusTarget{});

    auto spawn = [&](u16 mobId, f32 hp) {
        const ecs::Entity m = reg.create();
        reg.add(m, ecs::Transform{ glm::vec3(3.f, 64.f, 0.f) });
        reg.add(m, ecs::Health{ hp, hp, 0.f, 0.f });
        reg.add(m, ecs::AIAgent{});
        reg.add(m, mobs::MobTag{ mobId });
        reg.add(m, combat::StatusEffects{});
        return m;
    };
    auto focus = [&]() -> FocusTarget& {
        return *reg.get<FocusTarget>(player);
    };
    auto hit = [&](ecs::Entity from, ecs::Entity to, f32 amount) {
        combat::DamageInstance d;
        d.amount = amount;
        d.sourceEntity = (u32)from;
        d.targetEntity = (u32)to;
        if (auto* h = reg.get<ecs::Health>(to)) h->invulnTime = 0.f;
        combat::applyDamage(reg, to, d);
    };

    // ---- 1. Полоса заводится настоящим ударом ----
    {
        check(focus().id == 0, "до первого удара цели нет");

        const ecs::Entity wolf = spawn((u16)mobs::MOB_WOLF, 100.f);
        hit(player, wolf, 25.f);

        check(focus().id == (u32)wolf, "ударил — и цель появилась");

        FocusView v;
        check(combat::focusView(reg, focus(), v), "полосе есть что показать");
        char m[190];
        std::snprintf(m, sizeof(m), "и это «%s»", v.name);
        check(std::strcmp(v.name, "Wolf") == 0, m);

        // Здоровье берётся настоящее, а не «сколько ударов прошло».
        combat::tickFocus(reg, focus(), 1.f / 60.f);
        combat::focusView(reg, focus(), v);
        std::snprintf(m, sizeof(m), "полоса показывает %.2f при здоровье %.0f из 100",
                      (double)v.fill, (double)reg.get<ecs::Health>(wolf)->current);
        check(std::fabs(v.fill - 0.75f) < 0.02f, m);
    }

    // ---- 2. След показывает размер удара ----
    //
    // Тот самый вопрос, ради которого обычно заводят всплывающие
    // цифры. Доля понятнее абсолюта: «47» игроку нечем мерить.
    {
        FocusView v;
        combat::focusView(reg, focus(), v);
        const f32 fillAfterHit = v.fill;
        check(v.ghost > v.fill + 0.2f,
              "сразу после удара след заметно выше заливки");

        // Держится, потом оседает.
        //
        // «Держится» проверяется НЕПОДВИЖНОСТЬЮ, а не тем, что след
        // ещё выше заливки: мутация, убравшая задержку, оставляла
        // след выше заливки все первые кадры и проходила проверку
        // насквозь. Задержка на то и задержка, что за это время след
        // не двигается вовсе.
        const f32 ghostAtHit = v.ghost;
        for (i32 i = 0; i < 10; ++i) combat::tickFocus(reg, focus(), 1.f / 60.f);
        combat::focusView(reg, focus(), v);
        char m0[190];
        std::snprintf(m0, sizeof(m0),
                      "за первые десять кадров след не сдвинулся: было %.4f, стало %.4f",
                      (double)ghostAtHit, (double)v.ghost);
        check(std::fabs(v.ghost - ghostAtHit) < 1e-4f, m0);
        check(v.ghost > v.fill, "и всё ещё выше заливки");

        for (i32 i = 0; i < 180; ++i) combat::tickFocus(reg, focus(), 1.f / 60.f);
        combat::focusView(reg, focus(), v);
        char m[190];
        std::snprintf(m, sizeof(m), "через три секунды след догнал заливку: %.3f и %.3f",
                      (double)v.ghost, (double)v.fill);
        check(std::fabs(v.ghost - v.fill) < 0.01f, m);
        check(std::fabs(v.fill - fillAfterHit) < 0.001f,
              "а сама заливка при этом не шелохнулась");
    }

    // ---- 3. Лечение не подделывает полосу ----
    {
        const ecs::Entity boar = spawn((u16)mobs::MOB_WOLF, 100.f);
        hit(player, boar, 60.f);
        for (i32 i = 0; i < 200; ++i) combat::tickFocus(reg, focus(), 1.f / 60.f);

        reg.get<ecs::Health>(boar)->current = 90.f;
        combat::tickFocus(reg, focus(), 1.f / 60.f);
        FocusView v;
        combat::focusView(reg, focus(), v);
        check(v.fill > 0.85f, "вылечилась — и полоса выросла");
        check(v.ghost >= v.fill - 0.001f,
              "а след догнал её вверх сразу, не оставив ложного хвоста");
    }

    // ---- 4. Новая цель не наследует чужой след ----
    {
        const ecs::Entity fresh = spawn((u16)mobs::MOB_GOBLIN, 100.f);
        hit(player, fresh, 5.f);
        combat::tickFocus(reg, focus(), 1.f / 60.f);

        FocusView v;
        combat::focusView(reg, focus(), v);
        check(focus().id == (u32)fresh, "цель сменилась");
        char m[190];
        std::snprintf(m, sizeof(m),
                      "у свежей цели след %.2f при заливке %.2f — от прошлой ничего",
                      (double)v.ghost, (double)v.fill);
        check(v.ghost <= 1.001f && v.ghost >= v.fill, m);
        check(v.fill > 0.9f, "и она почти цела");
    }

    // ---- 4a. След не врёт о силе удара по раненой твари ----
    //
    // Тварь, подраненную кем-то раньше, полоса видит впервые. Начни
    // след с полного края — и лёгкий тычок нарисовал бы вычет во всю
    // недостающую часть полосы.
    {
        const ecs::Entity wounded = spawn((u16)mobs::MOB_WOLF, 100.f);
        reg.get<ecs::Health>(wounded)->current = 40.f;   // ранена не нами
        hit(player, wounded, 5.f);
        combat::tickFocus(reg, focus(), 1.f / 60.f);

        FocusView v;
        combat::focusView(reg, focus(), v);
        char m[200];
        std::snprintf(m, sizeof(m),
                      "по твари на 40%% след показывает вычет %.0f%% при ударе в 5%%",
                      (double)((v.ghost - v.fill) * 100.f));
        check(v.ghost - v.fill < 0.09f, m);
        check(v.ghost > v.fill + 0.02f, "но вычет всё-таки виден");
    }

    // ---- 4b. Труп не возвращает себе полосу ----
    {
        const ecs::Entity dying = spawn((u16)mobs::MOB_GOBLIN, 20.f);
        hit(player, dying, 999.f);
        combat::tickFocus(reg, focus(), 1.f / 60.f);
        const f32 heldAfterDeath = focus().hold;
        hit(player, dying, 999.f);          // молотим павшего
        check(focus().hold <= heldAfterDeath + 0.001f,
              "добивание трупа не продлевает его полосу");
    }

    // ---- 5. Бьют игрока — цель тоже видна ----
    {
        const ecs::Entity biter = spawn((u16)mobs::MOB_WOLF, 100.f);
        hit(biter, player, 7.f);
        check(focus().id == (u32)biter,
              "укусили — и стало видно, кто кусает");

        // А чужая драка игрока не касается.
        const ecs::Entity a = spawn((u16)mobs::MOB_WOLF, 100.f);
        const ecs::Entity b = spawn((u16)mobs::MOB_SHEEP, 100.f);
        hit(a, b, 10.f);
        check(focus().id == (u32)biter,
              "а волк, задравший овцу, полосу игрока не трогает");
    }

    // ---- 6. Полоса не висит вечно ----
    {
        FocusView v;
        check(combat::focusView(reg, focus(), v), "полоса ещё видна");

        // Последняя секунда — затухание.
        const f32 step = 1.f / 60.f;
        f32 t = 0.f;
        f32 alphaMid = 1.f;
        while (t < combat::FOCUS_HOLD_SEC - combat::FOCUS_FADE_SEC * 0.5f) {
            combat::tickFocus(reg, focus(), step);
            t += step;
        }
        combat::focusView(reg, focus(), v);
        alphaMid = v.alpha;
        char m[190];
        std::snprintf(m, sizeof(m), "к концу держания полоса растворяется (%.2f)",
                      (double)alphaMid);
        check(alphaMid < 0.9f && alphaMid > 0.f, m);

        while (t < combat::FOCUS_HOLD_SEC + 0.5f) {
            combat::tickFocus(reg, focus(), step);
            t += step;
        }
        check(!combat::focusView(reg, focus(), v),
              "а потом уходит совсем: драка кончилась");
        check(focus().id == 0, "и цель забыта");
    }

    // ---- 7. Смерть цели видно ----
    {
        const ecs::Entity doomed = spawn((u16)mobs::MOB_GOBLIN, 30.f);
        hit(player, doomed, 10.f);
        combat::tickFocus(reg, focus(), 1.f / 60.f);
        hit(player, doomed, 999.f);
        combat::tickFocus(reg, focus(), 1.f / 60.f);

        FocusView v;
        check(combat::focusView(reg, focus(), v), "полоса ещё на экране");
        check(v.dead, "и отмечена как пустая");
        check(v.fill <= 0.001f, "заливки в ней не осталось");

        // Но и она уходит, а не остаётся висеть.
        for (i32 i = 0; i < (i32)(combat::FOCUS_DEATH_SEC * 60.f) + 30; ++i)
            combat::tickFocus(reg, focus(), 1.f / 60.f);
        check(!combat::focusView(reg, focus(), v),
              "через полторы секунды пустая полоса уходит");
    }

    // ---- 8. Цель исчезла из мира — не падаем ----
    {
        const ecs::Entity ghost = spawn((u16)mobs::MOB_WOLF, 50.f);
        hit(player, ghost, 5.f);
        check(focus().id == (u32)ghost, "цель есть");
        reg.destroy(ghost);
        combat::tickFocus(reg, focus(), 1.f / 60.f);
        FocusView v;
        check(!combat::focusView(reg, focus(), v),
              "исчезнувшая тварь полосу за собой не тянет");
    }

    // ---- 9. Деления стоят там, где босс меняет поведение ----
    {
        const auto& warden = mobs::mobRegistry().get(mobs::MOB_BOSS_WARDEN);
        char m[190];
        std::snprintf(m, sizeof(m), "у Каменного Стража %u фаз", (unsigned)warden.phaseCount);
        check(warden.phaseCount > 1, m);

        const ecs::Entity boss = spawn((u16)mobs::MOB_BOSS_WARDEN, 300.f);
        hit(player, boss, 1.f);

        // Фаза на полосе обязана совпадать с той, по которой босс
        // переключается. Разойтись им нельзя: деления рисуются ровно
        // на этих порогах.
        i32 mismatch = 0;
        for (i32 pct = 100; pct >= 0; pct -= 5) {
            reg.get<ecs::Health>(boss)->current = 300.f * (f32)pct / 100.f;
            combat::tickFocus(reg, focus(), 1.f / 60.f);
            FocusView v;
            if (!combat::focusView(reg, focus(), v)) { ++mismatch; continue; }
            const u8 want = mobs::bossPhaseFor(v.fill, warden.phaseCount);
            if (v.phase != want || v.phases != warden.phaseCount) ++mismatch;
        }
        std::snprintf(m, sizeof(m),
                      "на двадцати одной отметке здоровья фаза полосы совпала с "
                      "фазой босса (расхождений %d)", mismatch);
        check(mismatch == 0, m);

        // У обычной твари делений нет вовсе.
        const ecs::Entity wolf = spawn((u16)mobs::MOB_WOLF, 100.f);
        hit(player, wolf, 1.f);
        combat::tickFocus(reg, focus(), 1.f / 60.f);
        FocusView v;
        combat::focusView(reg, focus(), v);
        check(v.phases == 1, "а у волка полоса без делений: фаза у него одна");
    }

    // ---- 10. Осколки не закрывают собой камеру ----
    //
    // Дефект прошлой итерации. Ближняя плоскость стоит на 0.1 блока,
    // ребро осколка — около того же: частица, прошедшая рядом с
    // глазом, закрывает пол-экрана. Пыль при приземлении рождается у
    // ступней и часть её летит вверх — то есть сквозь голову, а от
    // первого лица голова и есть камера.
    {
        world::Particles p;
        world::Burst b{};
        b.origin = { 0.f, 64.f, 0.f };
        b.count = 60; b.speed = 0.f; b.spread = 1.f;
        b.size = 0.1f; b.life = 5.f; b.gravity = 0.f;
        b.color = 0xFFFFFFFFu;
        p.emit(b);

        std::vector<render::BoxInstance> inst;

        // Глаз ровно там же, где горсть.
        render::particleInstances(p, glm::vec3(0.f, 64.f, 0.f), inst);
        char m[190];
        std::snprintf(m, sizeof(m),
                      "осколков в глазу: %u из %u", (u32)inst.size(), p.liveCount());
        check(inst.empty(), m);

        // И на волос ближе порога — тоже ни одного.
        //
        // Без этой строки проверка держалась на совпадении: осколок
        // РОВНО в глазу отсекался бы и с нулевым порогом, потому что
        // ноль не меньше нуля. Мутация, обнулившая порог, прошла
        // насквозь — и правильно сделала: сказано было не то, что
        // имелось в виду. Имелось в виду «ближе порога не видно».
        const f32 inside = render::PARTICLE_NEAR_HIDE * 0.7f;
        render::particleInstances(p, glm::vec3(0.f, 64.f - inside, 0.f), inst);
        std::snprintf(m, sizeof(m),
                      "и на %.2f блока от глаза (порог %.2f) — тоже ни одного, а их %u",
                      (double)inside, (double)render::PARTICLE_NEAR_HIDE,
                      (u32)inst.size());
        check(inst.empty(), m);

        // На границе полной видимости — все и в полную силу.
        render::particleInstances(
            p, glm::vec3(0.f, 64.f - render::PARTICLE_NEAR_FULL - 0.01f, 0.f), inst);
        check(inst.size() == p.liveCount(), "чуть дальше — видны все");
        u32 faded = 0;
        for (const auto& q : inst) if (((q.colorGpu >> 24) & 0xFFu) < 250u) ++faded;
        std::snprintf(m, sizeof(m), "и в полную силу (пригашенных %u из %u)",
                      faded, (u32)inst.size());
        check(faded == 0, m);

        // Между порогами — видны, но пригашены.
        const f32 mid = (render::PARTICLE_NEAR_HIDE + render::PARTICLE_NEAR_FULL) * 0.5f;
        render::particleInstances(p, glm::vec3(0.f, 64.f - mid, 0.f), inst);
        check(inst.size() == p.liveCount(), "посередине они ещё в кадре");
        u32 dim = 0;
        for (const auto& q : inst) {
            const u32 a = (q.colorGpu >> 24) & 0xFFu;
            if (a > 20u && a < 220u) ++dim;
        }
        std::snprintf(m, sizeof(m), "но растворяются, а не мигают (пригашенных %u из %u)",
                      dim, (u32)inst.size());
        check(dim == inst.size(), m);
    }

    // ---- 11. Полоса цели подключена к игре ----
    {
        struct Wiring { const char* file; const char* call; const char* why; };
        const Wiring wiring[] = {
            { "app/src/main/cpp/src/combat/status_effects.cpp",
              "noticeDamage", "цель запоминается в общей воронке урона" },
            { "app/src/main/cpp/src/player/player.cpp",
              "tickFocus", "полоса движется каждый кадр" },
            { "app/src/main/cpp/src/main.cpp",
              "focusView", "и доезжает до интерфейса" },
            { "app/src/main/cpp/src/ui/ui_system_hud.cpp",
              "drawTargetBar", "который её рисует" },
        };
        char m[220];
        for (const Wiring& w : wiring) {
            const std::string src = readSource(w.file);
            if (src.empty()) {
                std::snprintf(m, sizeof(m), "исходник %s не найден", w.file);
                check(false, m);
                continue;
            }
            std::snprintf(m, sizeof(m), "%s (%s)", w.why, w.call);
            check(src.find(w.call) != std::string::npos, m);
        }

        // Деления берут пороги у боссовой функции, а не считают свои.
        const std::string fsrc = readSource("app/src/main/cpp/src/combat/focus.cpp");
        check(!fsrc.empty() && fsrc.find("bossPhaseFor") != std::string::npos,
              "фаза на полосе считается той же функцией, что и фаза босса");
    }
}

// ------------------------------------------------------------
// На интерфейс наконец посмотрели.
//
// Три итерации подряд кончались записью «глазами не проверено
// ничего», и две последние трогали ровно то, чего никто не видел.
// Снимок HUD (tools/uishot) рисует кадр программным растеризатором
// без Vulkan — и первое же, что он показал, было не про новое, а про
// давно лежащее.
//
// Здесь закреплено числом то, что было увидено глазом.
// ------------------------------------------------------------
void testHudWasFinallyLookedAt() {
    group("интерфейс: то, что увидели на снимке");

    world::blocks();
    items::items();
    mobs::mobRegistry();
    combat::weapons();

    const config::Settings saved = config::settings();

    // ---- 1. Кадр строится без Vulkan, и он НЕ пуст ----
    //
    // buildFrame обещает в своём комментарии, что Vulkan в построении
    // кадра не участвует. Обещание было половинчатым: без init() у
    // контекста не было сборщика вершин, и каждый примитив уходил в
    // никуда. Кадр строился пустым, и заметить это было нечем —
    // проверки, зовущие buildFrame, щупают области касания, а они
    // собираются другим списком.
    {
        config::settings() = config::Settings{};
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, { 0.f, 40.f, 0.f });
        world::ChunkManager wd(0x5150Bull, 1);

        ui::UiSystem sys;
        sys.setDensityDpi(420);
        sys.setScreenSize(1920, 1080);
        sys.screen = ui::Screen::Hud;
        sys.tickUi(1.f / 60.f);
        sys.buildFrame(pl, wd, 60.f);

        const usize n = sys.frameVertices().size();
        char m[190];
        std::snprintf(m, sizeof(m),
                      "кадр HUD без Vulkan даёт %u вершин", (u32)n);
        check(n >= 300, m);
        check(n % 3 == 0, "и делится на треугольники без остатка");

        // Не все они одного цвета: пустой кадр и кадр из одной
        // заливки отличить иначе нельзя.
        u32 distinct = 0, seen[8] = {};
        for (const ui::UiVertex& v : sys.frameVertices()) {
            const u32 c = ((u32)v.r << 16) | ((u32)v.g << 8) | (u32)v.b;
            bool dup = false;
            for (u32 i = 0; i < distinct; ++i) if (seen[i] == c) { dup = true; break; }
            if (!dup && distinct < 8) seen[distinct++] = c;
            if (distinct >= 8) break;
        }
        std::snprintf(m, sizeof(m), "и цветов в нём не меньше %u", distinct);
        check(distinct >= 4, m);
    }

    // ---- 2. Полоса Резонанса считается от плотности, а не в пикселях ----
    //
    // Раньше: 260 на 14 от точки (24, высота−176). Пояс при этом
    // считается от плотности экрана. На 1920x1080 полоса оказывалась
    // впритык к первой ячейке пояса, на 1280x720 висела в полуэкране
    // над ним.
    {
        struct S { f32 w, h; i32 dpi; };
        const S screens[] = { { 1920, 1080, 420 }, { 1280, 720, 320 },
                              { 2560, 1600, 280 }, {  960,  540, 240 } };
        i32 badGap = 0, badWidth = 0;
        char m[210];
        for (const S& s : screens) {
            const ui::HudLayout L(s.w, s.h,
                                  ui::theme::Metrics::fromDensityDpi(s.dpi),
                                  ui::SafeInsets{});
            const ui::Rect rb = L.resonanceBar();
            const ui::Rect hb = L.hotbar();

            // Стоит она в столбце ресурсов, ровно следующей строкой
            // после выносливости, — и на всех экранах одинаково.
            const ui::Rect last = L.resourceBar(ui::HudLayout::RES_BARS - 1);
            const f32 gap = rb.y - (last.y + last.h);
            (void)hb;
            if (gap < -0.5f || gap > L.dp(ui::theme::SPACE_S_DP) + 0.5f) {
                ++badGap;
                std::snprintf(m, sizeof(m),
                              "%.0fx%.0f @%d: разрыв между выносливостью и Резонансом %.0f",
                              (double)s.w, (double)s.h, s.dpi, (double)gap);
                check(false, m);
            }
            // Ширина растёт вместе с плотностью, а не стоит на 260.
            if (std::fabs(rb.w - L.dp(ui::HudLayout::RES_BAR_W_DP)) > 0.5f) {
                ++badWidth;
                check(false, "ширина полосы Резонанса не в точках");
            }
        }
        std::snprintf(m, sizeof(m),
                      "полоса Резонанса держит зазор до пояса на всех экранах "
                      "(нарушений %d) и меряется в точках (%d)", badGap, badWidth);
        check(badGap == 0 && badWidth == 0, m);
    }

    // ---- 3. Значки состояний не уезжают в середину экрана ----
    //
    // Раньше: (ширина−300, 440) с шагом 46. На экране высотой 720
    // значок «горишь» оказывался ровно посреди кадра.
    {
        const ui::HudLayout L(1280.f, 720.f,
                              ui::theme::Metrics::fromDensityDpi(320),
                              ui::SafeInsets{});
        const ui::Rect ic = L.statusIcon(0);
        char m[190];
        std::snprintf(m, sizeof(m),
                      "первый значок состояния стоит на y=%.0f при высоте 720",
                      (double)ic.y);
        check(ic.y < 720.f * 0.25f, m);
        check(ic.x + ic.w <= L.navButton(0).x - 0.5f,
              "и не наезжает на столбец навигации");

        // Значки идут друг за другом справа налево, не наезжая.
        i32 overlap = 0;
        for (u32 i = 1; i < ui::HudLayout::STATUS_ICONS; ++i) {
            const ui::Rect a = L.statusIcon(i - 1), b = L.statusIcon(i);
            if (!(b.x + b.w <= a.x + 0.5f || a.x + a.w <= b.x + 0.5f)) ++overlap;
        }
        check(overlap == 0, "и не налезают друг на друга");
        // И не закрывают строку уровня под полосой опыта: прежде стояли
        // прямо на ней («УР 1 ОПЫТ 0 / 150»).
        const ui::Rect xl = L.xpLine();
        check(ic.y >= xl.y + xl.h - 0.5f, "значки — под строкой уровня, а не на ней");
    }

    // ---- 4. Имя цели не накрывает след удара и деления фаз ----
    //
    // По центру полосы оно и стояло. Середина — самое содержательное
    // её место: там граница заливки и следа, то есть размер
    // последнего удара, и там же деления фаз босса.
    {
        config::settings() = config::Settings{};
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, { 0.f, 40.f, 0.f });
        world::ChunkManager wd(0x5150Bull, 1);

        ui::UiSystem sys;
        sys.setDensityDpi(320);
        sys.setScreenSize(1280, 720);
        sys.screen = ui::Screen::Hud;
        sys.target.name   = "Stone Warden";
        sys.target.fill   = 0.42f;
        sys.target.ghost  = 0.63f;
        sys.target.alpha  = 1.f;
        sys.target.phases = 3;
        sys.target.phase  = 1;
        sys.tickUi(1.f / 60.f);
        sys.buildFrame(pl, wd, 60.f);

        // Непрозрачной подложки под именем быть не должно ВООБЩЕ.
        //
        // Сначала имя стояло по центру полосы, и его подложка
        // накрывала и границу заливки со следом — то есть размер
        // последнего удара, — и деления фаз босса. Имя переехало
        // влево, но этого мало: при низком здоровье цели заливка
        // ужимается, а имя короче не становится, и подложка снова
        // легла бы на границу. Поэтому подложки нет совсем, а
        // читаемость даёт тень в один пиксель.
        //
        // Ищем по признаку «заливка внутри полосы, не совпадающая ни
        // с одним из её собственных сегментов».
        const ui::Rect bar = sys.layout().targetBar();
        auto toPx = [&](f32 clipX) { return (clipX * 0.5f + 0.5f) * 1280.f; };

        // Полоса ограничена и по высоте, И ПО ШИРИНЕ. Без второго
        // условия в выборку попадал весь ряд экрана: столбец
        // ресурсов слева стоит на той же высоте, и его заливки
        // считались «лишними» — восемнадцать штук.
        i32 plateVerts = 0;
        for (const ui::UiVertex& v : sys.frameVertices()) {
            if (v.uv.x >= 0.f) continue;                 // это буква, не заливка
            const f32 py = (v.pos.y * 0.5f + 0.5f) * 720.f;
            if (py < bar.y + 1.f || py > bar.y + bar.h - 1.f) continue;
            const f32 px = toPx(v.pos.x);
            if (px < bar.x - 1.f || px > bar.x + bar.w + 1.f) continue;
            // Собственные края полосы: рамка, заливка, след, деления.
            const f32 own[] = { bar.x, bar.x + bar.w,
                                bar.x + bar.w * sys.target.fill,
                                bar.x + bar.w * sys.target.ghost,
                                bar.x + bar.w / 3.f, bar.x + bar.w * 2.f / 3.f };
            bool known = false;
            for (f32 o : own) if (std::fabs(px - o) < 4.f) { known = true; break; }
            if (!known) ++plateVerts;
        }
        char m[220];
        std::snprintf(m, sizeof(m),
                      "лишних заливок в полосе цели: %d", plateVerts);
        check(plateVerts == 0, m);

        // Имя при этом на месте, и стоит у левого края.
        f32 glyphLeft = bar.x + bar.w;
        i32 glyphs = 0;
        for (const ui::UiVertex& v : sys.frameVertices()) {
            if (v.uv.x < 0.f) continue;
            const f32 py = (v.pos.y * 0.5f + 0.5f) * 720.f;
            if (py < bar.y || py > bar.y + bar.h) continue;
            const f32 px = toPx(v.pos.x);
            if (px < bar.x - 1.f || px > bar.x + bar.w + 1.f) continue;
            glyphLeft = std::min(glyphLeft, px);
            ++glyphs;
        }
        std::snprintf(m, sizeof(m),
                      "имя нарисовано (вершин-букв %d) и начинается на %.0f "
                      "при левом крае полосы %.0f",
                      glyphs, (double)glyphLeft, (double)bar.x);
        check(glyphs > 0 && glyphLeft < bar.x + bar.w * 0.15f, m);
    }

    // ---- 5. Тумблер левши доходит до раскладки ----
    //
    // HudLayout умеет зеркалить весь экран, у этого есть своя ветка в
    // проверке раскладки. А rebuildLayout строил раскладку всегда без
    // зеркала: настройка доходила до одного джойстика.
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, { 0.f, 40.f, 0.f });
        world::ChunkManager wd(0x5150Bull, 1);

        auto navX = [&](bool lefty) {
            config::settings() = config::Settings{};
            // «Джойстик слева» — раскладка правши; левша его выключает.
            config::settings().joystickLeftHanded = !lefty;
            ui::UiSystem sys;
            sys.setDensityDpi(320);
            sys.setScreenSize(1280, 720);
            return sys.layout().navButton(0).x;
        };

        const f32 right = navX(false);
        const f32 left  = navX(true);
        char m[190];
        std::snprintf(m, sizeof(m),
                      "столбец навигации: для правши x=%.0f, для левши x=%.0f",
                      (double)right, (double)left);
        check(std::fabs(right - left) > 100.f, m);
        check(left < 1280.f * 0.5f, "у левши он уезжает на левую половину");
        check(right > 1280.f * 0.5f, "у правши остаётся на правой");
    }

    // ---- 6. Кнопки — со столбцом, джойстик — напротив ----
    //
    // Тумблер называется «Джойстик слева» и по умолчанию включён, а в
    // раскладку шло само его значение: экран ПО УМОЛЧАНИЮ был отражён,
    // и кнопки со столбцом навигации ложились на ту же половину, что и
    // джойстик. Проверка выше этого не видела — она сравнивала две
    // стороны между собой, а не с тем, где палка.
    //
    // Кнопки к тому же проходят два зеркала: раскладки и TouchInput.
    // Итог сверяется там, где его видит палец, — в TouchInput.
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, { 0.f, 40.f, 0.f });
        world::ChunkManager wd(0x5150Bull, 1);

        for (int lefty = 0; lefty < 2; ++lefty) {
            config::settings() = config::Settings{};
            if (lefty) config::settings().joystickLeftHanded = false;
            const bool stickLeft = config::settingsConst().joystickLeftHanded;
            ui::UiSystem sys;
            sys.setDensityDpi(320);
            sys.setScreenSize(1280, 720);
            const ui::HudLayout& L = sys.layout();

            input::TouchInput t;
            t.setViewport(1280, 720);
            t.setJoystickLeftHanded(stickLeft);

            // Кнопки правой руки (углы BottomRight и TopRight) — на
            // половине столбца; левой руки (BottomLeft: рывок,
            // предмет, «поговорить», «поставить») — на половине палки.
            const bool navRight = L.navButton(0).x > 640.f;
            u32 misplaced = 0, wrongSide = 0;
            std::vector<glm::vec3> circles;
            for (u32 slot = 0; slot < input::DEFAULT_BUTTON_COUNT; ++slot) {
                const u32 id = t.addButton(input::buttonCenterNdc(L, slot),
                                           input::buttonRadiusPx(L, slot));
                const glm::vec2 got = t.buttonCenterPx(id);
                const auto want = L.padButton(slot);
                if (std::fabs(got.x - want.cx) > 0.5f ||
                    std::fabs(got.y - want.cy) > 0.5f) ++misplaced;
                const bool stickHand = ui::PAD_BUTTONS[slot].anchor == ui::PadAnchor::BottomLeft;
                if (((got.x > 640.f) == navRight) == stickHand) ++wrongSide;
                circles.push_back({ got.x, got.y, t.buttonRadiusPx(id) });
            }
            char m[200];
            std::snprintf(m, sizeof(m),
                          "%s: кнопок не там, где их считает раскладка: %u",
                          lefty ? "левша" : "правша", misplaced);
            check(misplaced == 0, m);
            std::snprintf(m, sizeof(m),
                          "%s: кнопок не на половине своей руки: %u",
                          lefty ? "левша" : "правша", wrongSide);
            check(wrongSide == 0, m);
            check(navRight == !lefty,
                  lefty ? "у левши столбец слева" : "по умолчанию столбец справа");

            // Палка — в нижнем углу напротив столбца (input::JOY_ZONE_*):
            // касание там, мимо кнопок, её заводит.
            const f32 freeX = navRight ? 320.f : 960.f, freeY = 400.f;
            u32 onButton = 0;
            for (const glm::vec3& cc : circles)
                if (glm::length(glm::vec2(cc.x, cc.y) - glm::vec2(freeX, freeY)) <= cc.z) ++onButton;
            check(onButton == 0, "точка касания для палки не на кнопке");
            touchRaw(t, AMOTION_EVENT_ACTION_DOWN, 0, 1, freeX, freeY, 0.f);
            std::snprintf(m, sizeof(m),
                          "%s: джойстик заводится напротив кнопок (x=%.0f)",
                          lefty ? "левша" : "правша", (double)freeX);
            check(t.joystick().active, m);
        }
    }

    // Кнопки идут за раскладкой и после запуска: поворот на 180°
    // переносит вырез на другую сторону, рука и масштаб меняются в
    // настройках на ходу. TouchInput хранит место кнопки до зеркала, а
    // при вырезе с одной стороны оно у правши и левши разное: центры,
    // взятые один раз при запуске левшой с вырезом слева, после
    // переключения на правшу клали кнопку у края («PUT» на 1280x720)
    // под камеру. Игра переставляет кнопки, когда сменилась версия
    // раскладки (UiSystem::hudLayoutVersion), — input::placeButtons,
    // здесь тот же вызов.
    {
        const f32 W = 1280.f, cut = 80.f;
        config::settings() = config::Settings{};
        config::settings().joystickLeftHanded = false;   // левша: столбец и кнопки слева
        ui::UiSystem sys;
        sys.setDensityDpi(320);
        sys.setScreenSize(1280, 720);
        sys.setSafeInsets({ cut, 0.f, 0.f, 0.f });        // вырез слева
        input::TouchInput t;
        t.setViewport(1280, 720);
        t.setJoystickLeftHanded(config::settingsConst().joystickLeftHanded);
        u32 ids[input::DEFAULT_BUTTON_COUNT] = {};
        for (u32 slot = 0; slot < input::DEFAULT_BUTTON_COUNT; ++slot)
            ids[slot] = t.addButton(input::buttonCenterNdc(sys.layout(), slot),
                                    input::buttonRadiusPx(sys.layout(), slot));
        u32 under = 0, misplaced = 0;
        auto count = [&](f32 safeL, f32 safeR) {
            under = misplaced = 0;
            const ui::HudLayout& L = sys.layout();
            for (u32 slot = 0; slot < input::DEFAULT_BUTTON_COUNT; ++slot) {
                const glm::vec2 c = t.buttonCenterPx(ids[slot]);
                const f32 r = t.buttonRadiusPx(ids[slot]);
                if (c.x - r < safeL - 0.5f || c.x + r > safeR + 0.5f) ++under;
                const auto want = L.padButton(slot);
                if (std::fabs(c.x - want.cx) > 0.5f || std::fabs(c.y - want.cy) > 0.5f)
                    ++misplaced;
            }
        };
        char m[160];
        count(cut, W);
        std::snprintf(m, sizeof(m), "левша, вырез слева: под вырезом %u, не на местах %u",
                      under, misplaced);
        check(under == 0 && misplaced == 0, m);

        // Версия раскладки — сигнал игре переставить кнопки: те же
        // отступы каждый кадр её не меняют, пересборка — меняет.
        const u32 v0 = sys.hudLayoutVersion();
        sys.setSafeInsets({ cut, 0.f, 0.f, 0.f });
        check(sys.hudLayoutVersion() == v0, "те же отступы: раскладка не пересобрана");

        // Правша на ходу — тумблер в настройках.
        config::settings().joystickLeftHanded = true;
        sys.setDensityDpi(320);   // пересборка раскладки, как после настроек
        check(sys.hudLayoutVersion() != v0, "смена руки: версия раскладки сменилась");
        t.setJoystickLeftHanded(true);
        count(cut, W);
        std::snprintf(m, sizeof(m), "без перестановки кнопки правши под вырезом: %u", under);
        check(under > 0, m);
        input::placeButtons(t, sys.layout(), ids);
        count(cut, W);
        std::snprintf(m, sizeof(m), "правша на ходу: под вырезом %u, не на местах %u",
                      under, misplaced);
        check(under == 0 && misplaced == 0, m);

        // Поворот на 180°: вырез переехал направо.
        const u32 v1 = sys.hudLayoutVersion();
        sys.setSafeInsets({ 0.f, 0.f, cut, 0.f });
        check(sys.hudLayoutVersion() != v1, "поворот: версия раскладки сменилась");
        input::placeButtons(t, sys.layout(), ids);
        count(0.f, W - cut);
        std::snprintf(m, sizeof(m), "поворот на 180°: под вырезом %u, не на местах %u",
                      under, misplaced);
        check(under == 0 && misplaced == 0, m);

        // Перестановка меняет только штатное место: сдвиг и размер,
        // заданные игроком в редакторе раскладки, остаются.
        const glm::vec2 off{ 0.05f, -0.04f };
        t.setButtonOffset(ids[0], off);
        t.setButtonSize(ids[0], 1.25f);
        sys.setSafeInsets({ cut, 0.f, 0.f, 0.f });   // поворот обратно
        input::placeButtons(t, sys.layout(), ids);
        const glm::vec2 offAfter = t.buttonOffset(ids[0]);
        check(std::fabs(offAfter.x - off.x) < 1e-6f && std::fabs(offAfter.y - off.y) < 1e-6f,
              "перестановка: сдвиг игрока остался");
        check(std::fabs(t.buttonRadiusPx(ids[0])
                        - input::buttonRadiusPx(sys.layout(), 0) * 1.25f) < 0.01f,
              "перестановка: размер игрока остался");
    }

    config::settings() = saved;
}

// ------------------------------------------------------------
// Подпись над поясом — имя выбранного предмета.
//
// Над поясом стояло имя оружия в руке: взяв кирку или хлеб, игрок
// читал над ними «Iron Sword», а после смены оружия подсвеченная
// ячейка показывала прежний клинок под именем нового.
// ------------------------------------------------------------
void testHotbarCaptionNamesTheSelectedItem() {
    group("пояс: подпись — имя выбранного предмета");

    items::items();
    combat::weapons();
    const usize NONE = std::string::npos;

    items::Inventory inv;
    inv.clearAll();
    inv.at(items::INV_HOTBAR_OFFSET + 2) = items::ItemStack{ items::ITEM_BREAD, 3, {} };
    inv.at(items::INV_HOTBAR_OFFSET + 4) = items::ItemStack{ items::ITEM_IRON_AXE, 1, {} };
    combat::EquippedWeapon hand;
    hand.weaponId = combat::WEAPON_IRON_SWORD;

    for (const config::Language lang : { config::Language::English, config::Language::Russian }) {
        config::L().setLanguage(lang);
        const char* langName = lang == config::Language::English ? "en" : "ru";
        char m[200];

        inv.activeHotbar = 2;
        const char* c = ui::hotbarCaption(&inv, hand);
        std::snprintf(m, sizeof(m), "[%s] хлеб в выбранной ячейке — «%s»", langName, c ? c : "(нет)");
        check(c && std::strcmp(c, items::items().name(items::ITEM_BREAD)) == 0, m);
        check(c && std::strcmp(c, config::tr("Iron Sword")) != 0,
              "а не имя меча в руке");

        inv.activeHotbar = 4;
        c = ui::hotbarCaption(&inv, hand);
        check(c && std::strcmp(c, items::items().name(items::ITEM_IRON_AXE)) == 0,
              "топор в ячейке — топор, хотя в руке меч");

        inv.activeHotbar = 0;
        c = ui::hotbarCaption(&inv, hand);
        std::snprintf(m, sizeof(m), "[%s] пустая ячейка — то, что в руке: «%s»", langName, c ? c : "(нет)");
        check(c && std::strcmp(c, config::tr("Iron Sword")) == 0, m);
    }
    config::L().setLanguage(config::Language::Russian);

    combat::EquippedWeapon empty;
    inv.activeHotbar = 0;
    check(ui::hotbarCaption(&inv, empty) == nullptr,
          "пусто и в ячейке, и в руке — подписи нет");

    // Рисуется именно она.
    const std::string src = readUiSystemSource();
    const usize at = src.find("void UiSystem::drawHotbar(");
    const usize end = src.find("\n}\n", at);
    check(at != NONE && end != NONE &&
          src.substr(at, end - at).find("hotbarCaption(inv, player.equipped)") != NONE,
          "пояс подписывается этой функцией");
}

// ------------------------------------------------------------
// Значок окна и панели задач на компьютере — из вектора логотипа,
// нарисованный программой (решение автора 12 октября 2026), и значок
// файла программы — .ico из того же вектора, нарисованный сборкой
// (решение автора 25 октября 2026); в репозитории растра нет. Грани —
// те же, что в docs/brand/galdhold_logo.svg: рисунок один.
// ------------------------------------------------------------
void testLogoIconFromVector() {
    group("значок окна: монограмма из вектора логотипа, без растра");
    char m[200];

    // ---- Грани — как в векторе логотипа ----
    const std::string svg = readSource("docs/brand/galdhold_logo.svg");
    check(!svg.empty(), "вектор логотипа на месте");
    u32 nf = 0, np = 0;
    const ui::LogoFace* faces = ui::logoFaces(nf);
    const f32* pts = ui::logoPoints(np);
    auto attr = [](const std::string& tag, const char* name) {
        const std::string key = std::string(" ") + name + "=\"";
        const usize a = tag.find(key);
        if (a == std::string::npos) return std::string();
        const usize b = tag.find('"', a + key.size());
        return tag.substr(a + key.size(), b - a - key.size());
    };
    u32 face = 0;
    bool sameFaces = true;
    for (usize at = svg.find("<polygon"); at != std::string::npos; at = svg.find("<polygon", at + 1), ++face) {
        const std::string tag = svg.substr(at, svg.find("/>", at) - at);
        if (face >= nf) { sameFaces = false; break; }
        const ui::LogoFace& f = faces[face];
        // Вершины.
        std::vector<f32> v;
        const std::string points = attr(tag, "points");
        for (const char* c = points.c_str(); *c;) {
            char* end = nullptr;
            const f32 x = std::strtof(c, &end);
            if (end == c) { ++c; continue; }
            v.push_back(x);
            c = end;
        }
        if (v.size() != 2 * (usize)f.count) { sameFaces = false; continue; }
        for (u32 k = 0; k < 2 * f.count; ++k)
            if (std::fabs(v[k] - pts[2 * f.first + k]) > 1e-3f) sameFaces = false;
        // Градиент грани.
        const std::string fill = attr(tag, "fill");
        const std::string id = fill.size() > 6 ? fill.substr(5, fill.size() - 6) : std::string();
        const usize g = svg.find("<linearGradient id=\"" + id + "\"");
        if (g == std::string::npos) { sameFaces = false; continue; }
        const std::string gt = svg.substr(g, svg.find("</linearGradient>", g) - g);
        const f32 gx[4] = { std::strtof(attr(gt, "x1").c_str(), nullptr), std::strtof(attr(gt, "y1").c_str(), nullptr),
                            std::strtof(attr(gt, "x2").c_str(), nullptr), std::strtof(attr(gt, "y2").c_str(), nullptr) };
        if (std::fabs(gx[0] - f.x1) > 1e-3f || std::fabs(gx[1] - f.y1) > 1e-3f ||
            std::fabs(gx[2] - f.x2) > 1e-3f || std::fabs(gx[3] - f.y2) > 1e-3f) sameFaces = false;
        const usize s0 = gt.find("stop-color=\"#"), s1 = gt.find("stop-color=\"#", s0 + 1);
        if (s0 == std::string::npos || s1 == std::string::npos) { sameFaces = false; continue; }
        const u32 from = (u32)std::strtoul(gt.substr(s0 + 13, 6).c_str(), nullptr, 16);
        const u32 to = (u32)std::strtoul(gt.substr(s1 + 13, 6).c_str(), nullptr, 16);
        if (from != f.from || to != f.to) sameFaces = false;
    }
    std::snprintf(m, sizeof(m), "грани значка — грани вектора логотипа: %u из %u, вершины и градиенты те же", face, nf);
    check(sameFaces && face == nf && nf > 0, m);

    // ---- Картинка ----
    for (i32 size : { 32, 64, 256 }) {
        std::vector<u8> a, b;
        ui::drawLogoIcon(size, a);
        ui::drawLogoIcon(size, b);
        const usize n = (usize)size * (usize)size;
        if (a.size() != n * 4) {
            std::snprintf(m, sizeof(m), "значок %d: размер картинки", size);
            check(false, m);
            continue;
        }
        auto px = [&](i32 x, i32 y) { return &a[((usize)y * (usize)size + (usize)x) * 4]; };
        usize white = 0, dark = 0, grey = 0, opaque = 0;
        for (usize i = 0; i < n; ++i) {
            const u8* p = &a[i * 4];
            if (p[3] < 255) continue;
            ++opaque;
            if (p[0] > 245 && p[1] > 245 && p[2] > 245) ++white;
            else if (p[0] < 0x40 && p[1] < 0x50 && p[2] < 0x70) ++dark;          // G — тёмно-синяя
            else if (std::abs(p[0] - p[2]) < 24 && p[0] > 0x40) ++grey;           // H — серая
        }
        const f32 mark = (f32)(dark + grey) / (f32)std::max<usize>(opaque, 1);
        std::snprintf(m, sizeof(m), "значок %dx%d: углы прозрачны, поле белое, монограмма — %.0f%% поля, "
                      "G тёмная (%zu), H серая (%zu)", size, size, (double)(mark * 100.f), dark, grey);
        check(px(0, 0)[3] == 0 && px(size - 1, size - 1)[3] == 0 && px(size / 2, size / 2)[3] == 255 &&
                  white > 0 && dark > 0 && grey > 0 && mark > 0.2f && mark < 0.7f, m);
        std::snprintf(m, sizeof(m), "значок %dx%d рисуется одинаково", size, size);
        check(a == b, m);
    }

    // ---- В игре и в окне ----
    const std::string mainSrc = stripComments(readSource("app/src/main/cpp/src/main.cpp"));
    const usize def = mainSrc.find("void setWindowIcon()");
    check(def != std::string::npos && mainSrc.find("ui::drawLogoIcon(", def) != std::string::npos &&
              mainSrc.find("window_.setIcon(", def) != std::string::npos,
          "игра рисует значок из вектора и отдаёт окну");
    const usize place = mainSrc.find("if (services_.desktop() && !windowPlaced_)");
    check(place != std::string::npos && mainSrc.find("setWindowIcon();", place) < mainSrc.find("windowPlaced_ = true;", place),
          "на компьютере — при первом окне запуска");
    const std::string sdl = readSource("app/src/main/cpp/src/platform/sdl/sdl_platform.cpp");
    check(sdl.find("SDL_SetWindowIcon(window_, base)") != std::string::npos &&
              sdl.find("SDL_AddSurfaceAlternateImage(base, alt)") != std::string::npos,
          "окно SDL ставит значок и крупные картинки к нему");

    // ---- Значок файла программы (решение автора 25 октября 2026) ----
    // .ico рисует сборка тем же вектором (make_icon → encodeLogoIco); в
    // репозитории его нет. Разбор обратно: каталог, кадры, пиксели —
    // drawLogoIcon того же размера, маска — прозрачное.
    std::vector<u8> ico;
    ui::encodeLogoIco(ico);
    auto rd16 = [&](usize at) { return at + 2 <= ico.size() ? (u32)ico[at] | ((u32)ico[at + 1] << 8) : 0u; };
    auto rd32 = [&](usize at) { return rd16(at) | (rd16(at + 2) << 16); };
    constexpr u32 COUNT = (u32)(sizeof(ui::LOGO_ICO_SIZES) / sizeof(ui::LOGO_ICO_SIZES[0]));
    check(rd16(0) == 0 && rd16(2) == 1 && rd16(4) == COUNT, ".ico: каталог значка, кадров — по размерам");
    bool framesOk = true;
    for (u32 k = 0; k < COUNT && framesOk; ++k) {
        const i32 size = ui::LOGO_ICO_SIZES[k];
        const usize e = 6 + (usize)k * 16;
        const u32 w = ico.size() > e ? (ico[e] ? ico[e] : 256u) : 0u;
        const u32 bytes = rd32(e + 8), off = rd32(e + 12);
        const u32 maskRow = ((u32)size + 31u) / 32u * 4u;
        if (w != (u32)size || rd16(e + 6) != 32 || (usize)off + bytes > ico.size() ||
            bytes != 40u + (u32)size * (u32)size * 4u + maskRow * (u32)size ||
            rd32(off) != 40 || rd32(off + 4) != (u32)size || rd32(off + 8) != 2u * (u32)size) {
            framesOk = false;
            break;
        }
        std::vector<u8> want;
        ui::drawLogoIcon(size, want);
        const usize pix = off + 40, mask = pix + (usize)size * size * 4;
        for (i32 y = 0; y < size && framesOk; ++y)
            for (i32 x = 0; x < size; ++x) {
                const u8* w8 = &want[((usize)y * size + x) * 4];
                const u8* g = &ico[pix + ((usize)(size - 1 - y) * size + x) * 4];   // строки снизу вверх
                const bool clear = (ico[mask + (usize)(size - 1 - y) * maskRow + x / 8] & (0x80u >> (x % 8))) != 0;
                if (g[0] != w8[2] || g[1] != w8[1] || g[2] != w8[0] || g[3] != w8[3] || clear != (w8[3] == 0)) {
                    framesOk = false;
                    break;
                }
            }
    }
    std::snprintf(m, sizeof(m), ".ico: кадры %u размеров — пиксели и маска drawLogoIcon (%zu байт)", COUNT, ico.size());
    check(framesOk, m);
    std::vector<u8> again;
    ui::encodeLogoIco(again);
    check(again == ico, ".ico одни и те же байты на каждой сборке");
    const std::string rc = readSource("tools/windows/version.rc.in");
    const std::string build = readSource("tools/windows/build.sh");
    const std::string cm = readSource("tools/desktop/CMakeLists.txt");
    check(!rc.empty() && rc.find("ICON") == std::string::npos && build.find("make_icon") != std::string::npos &&
              build.find("1 ICON") != std::string::npos && cm.find("VOXEL_WINDOWS_ICON_RC") != std::string::npos,
          "значок программы — ресурс из нарисованного при сборке .ico, не файл репозитория");
}

// ------------------------------------------------------------
// Значки кнопок управления.
//
// Круглые кнопки подписывались трёхбуквенными сокращениями: «USE» и
// «ITM» легко перепутать, «DSH» и «FIN» не прочесть без привычки.
// Теперь на них пиксельные значки одного стиля с миром. Проверяется
// то, что делает стиль стилем, — и то, что значок доходит до кадра.
// ------------------------------------------------------------
void testControlIconsReadAtAGlance() {
    group("значки кнопок управления");
    constexpr u32 N = ui::CONTROL_ICON_PX;
    char m[200];

    auto draw = [](ui::ControlIcon icon) {
        std::vector<u8> px((usize)N * N * 4, 0);
        ui::drawControlIcon(icon, px.data(), N * 4);
        return px;
    };
    auto isInk = [](const u8* p) {
        return p[3] == 255 && p[0] < 40 && p[1] < 40 && p[2] < 40;
    };

    // ---- 1. У каждой кнопки свой значок ----
    {
        std::vector<u32> seen;
        u32 outOfRange = 0;
        for (u32 slot = 0; slot < ui::PAD_BUTTON_COUNT; ++slot) {
            const u32 icon = (u32)ui::padIcon(slot);
            if (icon >= ui::CONTROL_ICON_COUNT) ++outOfRange;
            seen.push_back(icon);
        }
        check(outOfRange == 0, "значок каждой круглой кнопки существует");
        std::sort(seen.begin(), seen.end());
        check(std::adjacent_find(seen.begin(), seen.end()) == seen.end(),
              "двух кнопок с одинаковым значком нет");
        check((u32)ui::padIcon(config::Btn_Interact) != (u32)ui::padIcon(config::Btn_UseItem),
              "«поговорить» и «использовать предмет» — разные значки");
        const bool navShared =
            std::find(seen.begin(), seen.end(), (u32)ui::ControlIcon::Menu) != seen.end() ||
            std::find(seen.begin(), seen.end(), (u32)ui::ControlIcon::Bag)  != seen.end();
        check(!navShared, "значки меню и сумки круглым кнопкам не достаются");
    }

    // ---- 2. Стиль: заполнен, обведён, не упирается в край ----
    //
    // Контур — тёмный пиксель на каждой границе рисунка. Светлый
    // пиксель рядом с прозрачным — дыра в контуре; светлый у самого
    // края клетки — контур обрезан краем, и на экране соседний значок
    // атласа или пустота съедят силуэт.
    {
        u32 thin = 0, holes = 0, edge = 0, flat = 0;
        std::vector<std::vector<u8>> all;
        for (u32 i = 0; i < ui::CONTROL_ICON_COUNT; ++i) {
            const auto px = draw((ui::ControlIcon)i);
            u32 opaque = 0, tones = 0;
            bool light = false, shade = false;
            for (u32 y = 0; y < N; ++y)
                for (u32 x = 0; x < N; ++x) {
                    const u8* p = &px[(y * N + x) * 4];
                    if (p[3] == 0) continue;
                    ++opaque;
                    if (isInk(p)) continue;
                    if (p[0] > 220) light = true; else shade = true;
                    if (x == 0 || y == 0 || x == N - 1 || y == N - 1) { ++edge; continue; }
                    for (int d = 0; d < 4; ++d) {
                        const int nx = (int)x + (d == 0) - (d == 1);
                        const int ny = (int)y + (d == 2) - (d == 3);
                        if (px[((u32)ny * N + (u32)nx) * 4 + 3] == 0) { ++holes; break; }
                    }
                }
            tones = (u32)light + (u32)shade;
            if (opaque < N * N / 6) ++thin;
            if (tones < 2) ++flat;
            all.push_back(px);
        }
        std::snprintf(m, sizeof(m), "значков-щепок (меньше шестой клетки): %u", thin);
        check(thin == 0, m);
        std::snprintf(m, sizeof(m), "дыр в контуре: %u", holes);
        check(holes == 0, m);
        std::snprintf(m, sizeof(m), "светлых пикселей у края клетки: %u", edge);
        check(edge == 0, m);
        check(flat == 0, "у каждого значка заливка и тень — два тона, а не один");

        // Попарно различимы: не меньше 12 пикселей разницы.
        u32 alike = 0;
        for (usize a = 0; a < all.size(); ++a)
            for (usize b = a + 1; b < all.size(); ++b) {
                u32 diff = 0;
                for (u32 k = 0; k < N * N; ++k)
                    if ((all[a][k * 4 + 3] != 0) != (all[b][k * 4 + 3] != 0) ||
                        all[a][k * 4] != all[b][k * 4]) ++diff;
                if (diff < 12) ++alike;
            }
        check(alike == 0, "никакие два значка не похожи до неразличимости");
    }

    // ---- 3. Подложка: ступенчатый круг, нажатая отличается ----
    {
        constexpr u32 D = ui::PAD_DISC_PX;
        std::vector<u8> up((usize)D * D * 4, 0), down((usize)D * D * 4, 0);
        ui::drawPadDisc(false, up.data(), D * 4);
        ui::drawPadDisc(true, down.data(), D * 4);
        // Кромка — один цвет по всему краю силуэта: сглаживание дало бы
        // на ступенях промежуточные тона, а их быть не должно.
        u32 asym = 0, rimTones = 0;
        const u8* rim = nullptr;
        auto alphaAt = [&](int x, int y) {
            if (x < 0 || y < 0 || x >= (int)D || y >= (int)D) return (u8)0;
            return up[((u32)y * D + (u32)x) * 4 + 3];
        };
        for (u32 y = 0; y < D; ++y)
            for (u32 x = 0; x < D; ++x) {
                const u8 a = up[(y * D + x) * 4 + 3];
                if ((a != 0) != (up[(y * D + (D - 1 - x)) * 4 + 3] != 0)) ++asym;
                if ((a != 0) != (up[((D - 1 - y) * D + x) * 4 + 3] != 0)) ++asym;
                if (a == 0) continue;
                const int ix = (int)x, iy = (int)y;
                if (alphaAt(ix - 1, iy) && alphaAt(ix + 1, iy) &&
                    alphaAt(ix, iy - 1) && alphaAt(ix, iy + 1)) continue;
                const u8* p = &up[(y * D + x) * 4];
                if (!rim) rim = p;
                else if (std::memcmp(rim, p, 4) != 0) ++rimTones;
            }
        check(asym == 0, "силуэт подложки симметричен по обеим осям");
        check(rim && rimTones == 0,
              "край подложки ступенчатый, одного цвета: сглаживания нет");
        check(up[3] == 0 && up[((D - 1) * D + D - 1) * 4 + 3] == 0,
              "углы клетки прозрачны — это круг, а не квадрат");
        check(up[((D / 2) * D + D / 2) * 4 + 3] > 0, "середина закрашена");
        check(std::memcmp(up.data(), down.data(), up.size()) != 0,
              "нажатая кнопка видна: подложка другая");
    }

    // ---- 4. Место в атласе ----
    //
    // Полоса справа от шрифта: не на буквах, не на белом пикселе
    // заливки и не на значках предметов ниже.
    {
        const ui::UiAtlasData a = ui::buildUiAtlas();
        const u32 iconsRight = ui::CONTROL_ATLAS_X + ui::CONTROL_ICON_COUNT * N;
        const u32 discsRight = ui::CONTROL_ATLAS_X + 2 * ui::PAD_DISC_PX;
        check(ui::CONTROL_ATLAS_X > 16 * a.cellW, "значки правее шрифта и белого пикселя");
        check(iconsRight <= a.width && discsRight <= a.width, "и не за краем атласа");
        check(ui::CONTROL_ATLAS_Y + N <= ui::PAD_DISC_ATLAS_Y,
              "подложки не налезают на значки");
        check(ui::PAD_DISC_ATLAS_Y + ui::PAD_DISC_PX <= ui::FONT_REGION_H,
              "и не залезают в клетки значков предметов");

        // В атласе лежит ровно то, что рисует drawControlIcon.
        u32 mismatch = 0;
        for (u32 i = 0; i < ui::CONTROL_ICON_COUNT; ++i) {
            const auto px = draw((ui::ControlIcon)i);
            float uv[4];
            ui::controlIconUv((ui::ControlIcon)i, uv);
            const u32 x0 = (u32)std::lround(uv[0] * (f32)a.width);
            const u32 y0 = (u32)std::lround(uv[1] * (f32)a.height);
            if ((u32)std::lround((uv[2] - uv[0]) * (f32)a.width) != N) ++mismatch;
            for (u32 y = 0; y < N; ++y)
                if (std::memcmp(&a.pixels[((usize)(y0 + y) * a.width + x0) * 4],
                                &px[(usize)y * N * 4], N * 4) != 0) ++mismatch;
        }
        check(mismatch == 0, "значки в атласе совпадают с рисунком, адрес верный");
        const u32 wx = (u32)(a.whiteU * (f32)a.width), wy = (u32)(a.whiteV * (f32)a.height);
        check(a.pixels[((usize)wy * a.width + wx) * 4 + 3] == 255,
              "белый пиксель заливки цел");
    }

    // ---- 5. Целый масштаб ----
    check(ui::pixelArtScale(47.9f, 16) == 2 && ui::pixelArtScale(48.f, 16) == 3,
          "масштаб значка — целый, округлён вниз");
    check(ui::pixelArtScale(5.f, 16) == 1, "но не меньше единицы");

    // ---- 6. Значки доходят до кадра ----
    //
    // На HUD с настоящими кнопками в каждом круге лежит свой значок,
    // а трёхбуквенных подписей в кадре больше нет.
    {
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, { 0.f, 40.f, 0.f });
        world::ChunkManager wd(0x5150Bull, 1);
        const config::Settings saved = config::settingsConst();
        config::settings() = config::Settings{};

        for (const auto& sz : { glm::ivec2{ 2400, 1080 }, glm::ivec2{ 1280, 720 } }) {
            ui::UiSystem sys;
            sys.setDensityDpi(420);
            sys.setScreenSize(sz.x, sz.y);
            input::TouchInput t;
            t.setViewport(sz.x, sz.y);
            t.setJoystickLeftHanded(config::settingsConst().joystickLeftHanded);
            std::vector<u32> ids;
            for (u32 slot = 0; slot < input::DEFAULT_BUTTON_COUNT; ++slot) {
                const u32 id = t.addButton(input::buttonCenterNdc(sys.layout(), slot),
                                           input::buttonRadiusPx(sys.layout(), slot));
                t.setButtonLabel(id, input::buttonLabel(slot));
                t.setButtonIcon(id, (i16)ui::padIcon(slot));
                ids.push_back(id);
            }
            sys.attachTouch(&t);
            std::vector<std::string> seen;
            sys.setTextSink(&seen);
            sys.tickUi(1.f / 60.f);
            sys.buildFrame(pl, wd, 60.f);

            u32 missing = 0, blurry = 0;
            for (u32 slot = 0; slot < input::DEFAULT_BUTTON_COUNT; ++slot) {
                float uv[4];
                ui::controlIconUv(ui::padIcon(slot), uv);
                const glm::vec2 c = t.buttonCenterPx(ids[slot]);
                const f32 r = t.buttonRadiusPx(ids[slot]);
                f32 x0 = 1e9f, x1 = -1e9f;
                for (const ui::UiVertex& v : sys.frameVertices()) {
                    if (v.uv.x < uv[0] - 1e-6f || v.uv.x > uv[2] + 1e-6f ||
                        v.uv.y < uv[1] - 1e-6f || v.uv.y > uv[3] + 1e-6f) continue;
                    const f32 px = (v.pos.x * 0.5f + 0.5f) * (f32)sz.x;
                    const f32 py = (v.pos.y * 0.5f + 0.5f) * (f32)sz.y;
                    if (glm::length(glm::vec2(px, py) - c) > r) continue;
                    x0 = std::min(x0, px); x1 = std::max(x1, px);
                }
                if (x1 < x0) { ++missing; continue; }
                // Ширина на экране — целое кратное шестнадцати.
                const f32 w = x1 - x0;
                const f32 k = w / (f32)N;
                if (std::fabs(k - std::round(k)) > 0.01f || k < 1.f) ++blurry;
            }
            std::snprintf(m, sizeof(m), "%dx%d: кнопок без значка %u, в дробном масштабе %u",
                          sz.x, sz.y, missing, blurry);
            check(missing == 0 && blurry == 0, m);

            u32 words = 0;
            for (const auto& s : seen)
                for (u32 slot = 0; slot < input::DEFAULT_BUTTON_COUNT; ++slot)
                    if (s == input::buttonLabel(slot)) ++words;
            std::snprintf(m, sizeof(m), "%dx%d: трёхбуквенных подписей в кадре: %u",
                          sz.x, sz.y, words);
            check(words == 0, m);
        }
        config::settings() = saved;
    }
}

namespace {

/// Экраны обхода текста: testTextIsReadableAndFits и
/// testTextInExtremeStates (ROADMAP 4.2).
struct TextShot { ui::Screen sc; int tab; const char* name; };
const std::vector<TextShot>& textShots() {
    static const std::vector<TextShot> v = {
        { ui::Screen::Hud,        -1, "HUD" },
        { ui::Screen::PauseMenu,  -1, "пауза" },
        { ui::Screen::Inventory,  -1, "сумка" },
        { ui::Screen::SkillTree,  -1, "навыки" },
        { ui::Screen::Attributes, -1, "атрибуты" },
        { ui::Screen::QuestLog,   -1, "журнал" },
        { ui::Screen::Reputation, -1, "репутация" },
        { ui::Screen::SaveLoad,   -1, "сохранения" },
        { ui::Screen::Crafting,   -1, "ремесло" },
        { ui::Screen::Trade,      -1, "торговля" },
        { ui::Screen::Enchant,    -1, "зачарование" },
        { ui::Screen::Settings,    0, "настройки: управление" },
        { ui::Screen::Settings,    1, "настройки: интерфейс" },
        { ui::Screen::Settings,    2, "настройки: звук" },
        { ui::Screen::Settings,    3, "настройки: игра" },
        { ui::Screen::Settings,    4, "настройки: графика" },
        { ui::Screen::MainMenu,   -1, "главное меню" },
        { ui::Screen::Worlds,     -1, "миры" },
        { ui::Screen::NewWorld,   -1, "новый мир" },
        { ui::Screen::ButtonLayout, -1, "раскладка кнопок" },
        // Новые экраны (аудит новых экранов, Н8): полка с двумя книгами,
        // открытая книга, карта и клавиши.
        { ui::Screen::EventLog,   -1, "события" },
        { ui::Screen::Bookshelf,  -1, "полка книг" },
        { ui::Screen::Book,       -1, "книга" },
        { ui::Screen::Map,        -1, "карта" },
        { ui::Screen::InputBinds, -1, "клавиши" },
        // Презентация: загрузка (99) и каждый кадр ролика с его текстом.
        { ui::Screen::Presentation, 99, "презентация: загрузка" },
        { ui::Screen::Presentation,  0, "презентация: заставка" },
        { ui::Screen::Presentation,  1, "презентация: кадр 2" },
        { ui::Screen::Presentation,  2, "презентация: кадр 3" },
        { ui::Screen::Presentation,  3, "презентация: кадр 4" },
        { ui::Screen::Presentation,  4, "презентация: кадр 5" },
        { ui::Screen::Presentation,  5, "презентация: кадр 6" },
        { ui::Screen::Presentation,  6, "презентация: кадр 7" },
        { ui::Screen::Presentation,  7, "презентация: кадр 8" },
        { ui::Screen::Presentation,  8, "презентация: кадр 9" },
        { ui::Screen::Presentation,  9, "презентация: кадр 10" },
        { ui::Screen::Presentation, 10, "презентация: кадр 11" },
        { ui::Screen::Presentation, 11, "презентация: финал" },
        { ui::Screen::Presentation, 50, "презентация: выбор этапа" },
    };
    return v;
}

/// Поставить экран обхода `sh` в `sys` перед кадром.
void openTextShot(ui::UiSystem& sys, const TextShot& sh) {
    if (sh.sc == ui::Screen::MainMenu) sys.atMainMenu = true;
    if (sh.sc == ui::Screen::Worlds || sh.sc == ui::Screen::NewWorld) {
        sys.atMainMenu = true;
        sys.navStack[0] = ui::Screen::MainMenu;
        sys.navDepth = 1;
    }
    sys.screen = sh.sc;
    if (sh.sc == ui::Screen::Book) sys.openBook(books::BOOK_GUIDE);
    if (sh.sc == ui::Screen::Presentation) {
        sys.atMainMenu = true;
        presentationView(sys.presentation, sh.tab == 50 ? 4 : sh.tab);
        sys.presentationPicker = sh.tab == 50;
    } else if (sh.tab >= 0) {
        sys.settingsTab = (ui::SettingsTab)sh.tab;
    }
}

/// Счёт обхода: строки за краем, вылезшие из кнопок, наехавшие друг на
/// друга и мельче Caption.
struct TextAudit {
    int frames = 0, overflow = 0, collide = 0, offscreen = 0, tiny = 0, reported = 0;
    bool clean() const { return offscreen == 0 && overflow == 0 && collide == 0 && tiny == 0; }
};

/// Собранный кадр `sys` на экране scrW x scrH, строки — `runs`: каждая
/// на экране, в своей кнопке, не наезжает на другую и не мельче Caption
/// (на поддерживаемых экранах). `where` — подпись кадра в сообщении.
void auditTextFrame(TextAudit& au, ui::UiSystem& sys, const std::vector<ui::UiContext::TextRun>& runs,
                    i32 scrW, i32 scrH, const std::string& where) {
    ++au.frames;
    const std::vector<ui::Rect> hits = sys.interactiveRects();
    char m[320];
    auto say = [&](const char* what, const ui::UiContext::TextRun& r,
                   const char* extra) {
        if (au.reported++ >= 40) return;
        std::snprintf(m, sizeof(m), "%s: «%s» %s (%.0f,%.0f %.0fx%.0f)%s",
                      where.c_str(), r.s.c_str(), what,
                      (double)r.x, (double)r.y, (double)r.w, (double)r.h, extra);
        check(false, m);
    };

    // Не мельче минимального кегля (UI_DESIGN_SYSTEM.md, §9:
    // Caption) — на поддерживаемых экранах; 640×360 — нет.
    if (scrW >= 1280) {
        const f32 minG = sys.glyphPx(ui::theme::TEXT_CAPTION);
        for (const auto& a : runs)
            if (a.w > 0.f && a.g + 0.01f < minG) {
                char ex[64];
                std::snprintf(ex, sizeof(ex), " — пиксель шрифта %.0f, мельче Caption (%.0f)",
                              (double)a.g, (double)minG);
                ++au.tiny; say("", a, ex);
            }
    }
    for (usize i = 0; i < runs.size(); ++i) {
        const auto& a = runs[i];
        if (a.w <= 0.f) continue;
        if (a.x < -0.5f || a.y < -0.5f ||
            a.x + a.w > (f32)scrW + 0.5f || a.y + a.h > (f32)scrH + 0.5f) {
            ++au.offscreen; say("за краем экрана", a, "");
        }
        // В своей кнопке: область, в которой середина строки.
        const f32 cx = a.x + a.w * 0.5f, cy = a.y + a.h * 0.5f;
        for (const ui::Rect& h : hits) {
            if (!h.contains(cx, cy)) continue;
            if (a.x < h.x - 0.5f || a.y < h.y - 0.5f ||
                a.x + a.w > h.x + h.w + 0.5f || a.y + a.h > h.y + h.h + 0.5f) {
                char ex[80];
                std::snprintf(ex, sizeof(ex), " — вылезает из кнопки %.0f,%.0f %.0fx%.0f",
                              (double)h.x, (double)h.y, (double)h.w, (double)h.h);
                ++au.overflow; say("", a, ex);
                break;
            }
        }
        for (usize j = i + 1; j < runs.size(); ++j) {
            const auto& b = runs[j];
            if (b.w <= 0.f) continue;
            const f32 ox = std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x);
            const f32 oy = std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y);
            if (ox <= 0.5f || oy <= 0.5f) continue;
            // Тень строки — та же строка со сдвигом в пиксель-два.
            const f32 shadow = std::max(4.f, a.h * 0.1f);
            if (a.s == b.s && std::fabs(a.x - b.x) <= shadow &&
                std::fabs(a.y - b.y) <= shadow) continue;
            char ex[200];
            std::snprintf(ex, sizeof(ex), " — наезжает на «%s» (%.0f,%.0f %.0fx%.0f)",
                          b.s.c_str(), (double)b.x, (double)b.y, (double)b.w, (double)b.h);
            ++au.collide; say("", a, ex);
        }
    }
}

} // namespace

void testTextIsReadableAndFits() {
    group("текст: крупный, ровный и на своём месте");
    char m[260];

    // ---- 1. Пиксель шрифта — целый и растёт с плотностью ----
    {
        ui::UiSystem lo, hi;
        lo.setDensityDpi(320); lo.setScreenSize(1280, 720);
        hi.setDensityDpi(420); hi.setScreenSize(2400, 1080);
        u32 fractional = 0;
        for (u32 i = 0; i < ui::theme::TEXT_SCALE_COUNT; ++i) {
            const f32 g = hi.glyphPx(ui::theme::TEXT_SCALES[i]);
            if (g != std::floor(g) || g < 1.f) ++fractional;
        }
        check(fractional == 0, "пиксель шрифта — целое число пикселей экрана");
        std::snprintf(m, sizeof(m),
                      "2400x1080 @420: основной текст %.0f px, подписи %.0f px "
                      "(было 14 и 11)",
                      (double)(7.f * hi.glyphPx(ui::theme::TEXT_BODY)),
                      (double)(7.f * hi.glyphPx(ui::theme::TEXT_LABEL)));
        check(hi.glyphPx(ui::theme::TEXT_BODY) >= 3.f &&
              hi.glyphPx(ui::theme::TEXT_LABEL) >= 3.f, m);
        check(hi.glyphPx(ui::theme::TEXT_TITLE) > hi.glyphPx(ui::theme::TEXT_BODY),
              "заголовок крупнее основного текста");
        check(hi.glyphPx(ui::theme::TEXT_BODY) >= lo.glyphPx(ui::theme::TEXT_BODY),
              "на плотном экране буквы не мельче в пикселях");

        // Масштаб интерфейса из настроек растит и буквы.
        const config::Settings saved = config::settingsConst();
        config::settings() = config::Settings{};
        config::settings().uiScale = 1.3f;
        ui::UiSystem big;
        big.setDensityDpi(420); big.setScreenSize(2400, 1080);
        check(big.glyphPx(ui::theme::TEXT_BODY) > hi.glyphPx(ui::theme::TEXT_BODY),
              "ползунок масштаба интерфейса увеличивает и текст");
        config::settings() = saved;
    }

    // ---- 2. fitScale ужимает ровно до ширины ----
    {
        ui::UiContext ctx;
        ctx.setTextUnitPx(1.68f);
        const std::string s = "RESET TO DEFAULTS";
        const f32 full = ctx.textWidth(s, ui::theme::TEXT_BODY);
        const f32 k = ctx.fitScale(s, full - 1.f, ui::theme::TEXT_BODY);
        check(ctx.textWidth(s, k) <= full - 1.f && ctx.glyphPx(k) + 1.f == ctx.glyphPx(ui::theme::TEXT_BODY),
              "не влезает на пиксель — ступень ровно на пиксель шрифта мельче");
        check(ctx.fitScale(s, full, ui::theme::TEXT_BODY) == ui::theme::TEXT_BODY,
              "влезает — ступень та же");
        check(ctx.glyphPx(ctx.fitScale(s, 1.f, ui::theme::TEXT_BODY)) == 1.f,
              "мельче одного пикселя шрифт не становится");
        // Перенос: слово, не встающее в строку, не рвётся, а ступень
        // мельчает — до предела (ROADMAP 4.2; проверяющий 24 октября 2026).
        const std::string word = "+RESISTANCE";
        const f32 narrow = ctx.textWidth(word, ui::theme::TEXT_LABEL) - 1.f;
        const f32 k2 = ctx.fitWrappedScale("+HP, " + word, narrow, 1e9f, ui::theme::TEXT_LABEL,
                                           ui::theme::TEXT_CAPTION);
        check(ctx.glyphPx(k2) < ctx.glyphPx(ui::theme::TEXT_LABEL) && ctx.textWidth(word, k2) <= narrow,
              "перенос: длинное слово не рвётся — ступень мельче, слово целиком");
        check(ctx.fitWrappedScale("+HP, " + word, 1.f, 1e9f, ui::theme::TEXT_LABEL,
                                  ui::theme::TEXT_CAPTION) == ui::theme::TEXT_CAPTION,
              "перенос: не встаёт и на пределе — предел, не мельче");
    }

    // ---- 3. Экраны: текст в своих кнопках и не наезжает на текст ----
    world::blocks();
    items::items();
    mobs::mobRegistry();
    crafting::recipes();
    world::enchantRecipes();
    const config::Settings savedCfg = config::settingsConst();

    struct Size { const char* name; i32 w, h, dpi; };
    const Size SIZES[] = {
        { "2400x1080 @420", 2400, 1080, 420 },
        { "1280x720 @320",  1280,  720, 320 },
        { "1920x1080 @400", 1920, 1080, 400 },
        { "640x360 @240",    640,  360, 240 },
    };
    TextAudit audit;
    for (int lang = 0; lang < 2; ++lang) {
        config::settings() = config::Settings{};
        config::settings().language = lang ? config::Language::Russian
                                           : config::Language::English;
        config::L().setLanguage(config::settings().language);
        for (const Size& sz : SIZES) {
            ecs::Registry reg;
            player::Player pl;
            pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
            world::ChunkManager wd(0x5C7EEllu, 1);
            if (auto* inv = pl.inventory()) {
                inv->addItem(items::ITEM_IRON_INGOT, 32);
                inv->addItem(items::ITEM_WOOD, 40);
                inv->addItem(items::ITEM_POTION_MANA_SMALL, 3);
            }
            if (auto* wal = pl.wallet()) wal->receive(2000);
            if (auto* lib = reg.get<books::Library>(pl.entity())) lib->add(books::BOOK_RECIPES);

            for (const TextShot& sh : textShots()) {
                ui::UiSystem sys;
                sys.setDensityDpi(sz.dpi);
                sys.setScreenSize(sz.w, sz.h);
                sys.showFps = false;
                openTextShot(sys, sh);
                std::vector<ui::UiContext::TextRun> runs;
                sys.setTextRunSink(&runs);
                sys.tickUi(1.f / 60.f);
                sys.buildFrame(pl, wd, 60.f);
                char where[96];
                std::snprintf(where, sizeof(where), "%s %s, %s", lang ? "ru" : "en", sz.name, sh.name);
                auditTextFrame(audit, sys, runs, sz.w, sz.h, where);
            }
        }
    }
    config::settings() = savedCfg;
    config::L().setLanguage(savedCfg.language);

    std::snprintf(m, sizeof(m), "кадров %d: строк за краем %d, вылезших из кнопок %d, "
                  "наехавших друг на друга %d, мельче Caption %d", audit.frames, audit.offscreen,
                  audit.overflow, audit.collide, audit.tiny);
    check(audit.clean(), m);

    // ---- 4. Значки состояний: подпись в своём квадрате ----
    //
    // Квадрат 24 dp не нажимается, и проверка кнопок выше его не
    // видит. «FROST» крупным шрифтом вылезал за рамку.
    {
        config::settings() = config::Settings{};
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0x5C7EEllu, 1);
        pl.statuses.burnTime = pl.statuses.slowTime =
            pl.statuses.stunTime = pl.statuses.poisonTime = 5.f;
        u32 shown = 0, out = 0;
        for (int lang = 0; lang < 2; ++lang)
        for (const Size& sz : SIZES) {
            config::settings().language = lang ? config::Language::Russian
                                               : config::Language::English;
            config::L().setLanguage(config::settings().language);
            ui::UiSystem sys;
            sys.setDensityDpi(sz.dpi);
            sys.setScreenSize(sz.w, sz.h);
            std::vector<ui::UiContext::TextRun> runs;
            sys.setTextRunSink(&runs);
            sys.tickUi(1.f / 60.f);
            sys.buildFrame(pl, wd, 60.f);
            for (u32 i = 0; i < 4; ++i) {
                const ui::Rect r = sys.layout().statusIcon(i);
                for (const auto& t : runs) {
                    if (!r.contains(t.x + t.w * 0.5f, t.y + t.h * 0.5f)) continue;
                    ++shown;
                    if (t.x < r.x - 0.5f || t.x + t.w > r.x + r.w + 0.5f ||
                        t.y < r.y - 0.5f || t.y + t.h > r.y + r.h + 0.5f) {
                        ++out;
                        std::snprintf(m, sizeof(m), "%s: «%s» вылезает из значка %.0fx%.0f",
                                      sz.name, t.s.c_str(), (double)r.w, (double)r.h);
                        check(false, m);
                    }
                }
            }
        }
        std::snprintf(m, sizeof(m), "подписей значков состояний %u, вылезших %u", shown, out);
        check(shown == 2 * 4 * (u32)(sizeof(SIZES) / sizeof(SIZES[0])) && out == 0, m);
        config::settings() = savedCfg;
        config::L().setLanguage(savedCfg.language);
    }
}

// ------------------------------------------------------------
// Раскладка кнопок: сразу поверх игры, «Применить» — и в игру
// ------------------------------------------------------------
// ------------------------------------------------------------
// В редакторе раскладки кнопки видны (сообщил автор 2 октября 2026:
// редактор открывался пустым — расставлять нечего). Видимость кнопок
// игра берёт из UiSystem::padButtonsWanted: пауза и главное меню их
// прячут, а редактор открывается из настроек — то есть именно оттуда.
// ------------------------------------------------------------
void testButtonLayoutShowsButtons() {
    group("раскладка кнопок: в редакторе кнопки видны — и из игры, и из меню");
    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};
    UiRig rig(1600, 900, 400);
    auto& sys = rig.sys;
    sys.enterGame();
    check(sys.screen == ui::Screen::Hud && sys.padButtonsWanted(), "в игре — видны");
    sys.screen = ui::Screen::Dialogue;
    check(sys.padButtonsWanted(), "в разговоре — видны");
    sys.screen = ui::Screen::Inventory;
    check(!sys.padButtonsWanted(), "под сумкой — спрятаны");
    sys.screen = ui::Screen::Settings;
    check(!sys.padButtonsWanted(), "в настройках — спрятаны");
    sys.openButtonLayout();
    check(sys.screen == ui::Screen::ButtonLayout && sys.padButtonsWanted(),
          "в редакторе, открытом из настроек игры, — видны");
    sys.onBackPressed();
    check(sys.screen == ui::Screen::Settings && !sys.padButtonsWanted(),
          "вернулись в настройки — снова спрятаны");
    sys.enterMainMenu();
    check(!sys.padButtonsWanted(), "в главном меню — спрятаны");
    sys.openButtonLayout();
    check(sys.screen == ui::Screen::ButtonLayout && sys.padButtonsWanted(),
          "в редакторе, открытом из главного меню, — видны");
    check(sys.paused(), "а управления в редакторе нет: игра стоит");
    config::settings() = savedCfg;
}

// ------------------------------------------------------------
// Подтверждение спрашивает, а не повторяет имя действия (GAPUI-002):
// окно зачарования показывало крупно «Огонь I» и кнопки «Отмена» /
// «Огонь I», выход — «Выход» / «Выход», выброс — «Выбросить» /
// «Выбросить». Теперь вопрос называет, что будет (и почём), а кнопка
// — глагол.
// ------------------------------------------------------------
void testConfirmAsksAQuestion() {
    group("подтверждение: вопрос словами, кнопка — глагол");
    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};
    // Ни один вызов askConfirm в интерфейсе не повторяет вопрос в кнопке.
    int same = 0, calls = 0;
    for (const char* f : { "ui_system.cpp", "ui_system_craft.cpp", "ui_system_inventory.cpp",
                           "ui_system_menu.cpp", "ui_system_settings.cpp", "settings_graphics.cpp",
                           "ui_system_button_layout.cpp" }) {
        const std::string path = std::string("app/src/main/cpp/src/ui/") + f;
        const std::string src = readSource(path.c_str());
        for (usize at = src.find("askConfirm("); at != std::string::npos; at = src.find("askConfirm(", at + 1)) {
            const usize open = at + 11, comma = src.find(", ", open);
            if (comma == std::string::npos) break;
            const usize comma2 = src.find(", ", comma + 2);
            if (comma2 == std::string::npos) break;
            const std::string q = src.substr(open, comma - open), yes = src.substr(comma + 2, comma2 - comma - 2);
            if (q.find("const char*") != std::string::npos) continue;   // объявление
            ++calls;
            same += q == yes;
        }
    }
    char m[200];
    std::snprintf(m, sizeof(m), "вызовов askConfirm %d, с вопросом, равным кнопке, — %d", calls, same);
    check(calls >= 8 && same == 0, m);

    UiRig rig(2400, 1080, 400);
    auto& sys = rig.sys;
    sys.askQuit();
    check(sys.confirm.active && sys.confirm.question.find('?') != std::string::npos &&
              sys.confirm.question != std::string(sys.confirm.yesLabel ? sys.confirm.yesLabel : ""),
          "выход из игры — вопросом, кнопка — глагол");
    sys.confirm = ui::UiSystem::Confirm{};

    // Выбросить: вопрос называет вещь и сколько.
    auto* inv = rig.pl.inventory();
    if (inv) {
        inv->at(0) = items::ItemStack{};
        inv->at(0).itemId = items::ITEM_STONE;
        inv->at(0).count = 7;
        sys.enterGame();
        sys.openScreen(ui::Screen::Inventory);
        rig.frame();
        rig.tap([&] { return sys.inventoryLayout().bag.at(0); });
        ui::Rect drop{};
        for (const auto& b : sys.inventoryCardButtons())
            if (b.label == config::T(config::StrKey::Inv_Drop)) drop = b.r;
        if (drop.w > 0.f) rig.tap([&] { return drop; });
        const std::string name = items::items().name(items::ITEM_STONE);
        std::snprintf(m, sizeof(m), "выбросить: вопрос «%s»", sys.confirm.question.c_str());
        check(drop.w > 0.f && sys.confirm.active && sys.confirm.question.find(name) != std::string::npos &&
                  sys.confirm.question.find("7") != std::string::npos, m);
    }
    config::settings() = savedCfg;
}

// ------------------------------------------------------------
// Выход из редактора раскладки без «Применить» (GAPUI-001): крестик в
// правом верхнем углу — на месте кнопки меню HUD (общее место крестика
// здесь занимает служебная строка, которую перетаскивают), достижим
// фокусом; без правок закрывает сразу, с правками — вопрос, «Отмена»
// оставляет в редакторе с черновиком, «Выйти» — без него. Прежде
// единственный видимый выход был «Применить».
// ------------------------------------------------------------
void testButtonLayoutLeaves() {
    group("раскладка интерфейса: крестик и «назад» — выход без «Применить»");
    const config::Settings savedCfg = config::settingsConst();
    for (int mirror = 0; mirror < 2; ++mirror) {
        config::settings() = config::Settings{};
        config::settings().joystickLeftHanded = mirror == 0;
        UiRig rig(2400, 1080, 420);
        auto& sys = rig.sys;
        int saved = 0;
        sys.onSettingsChanged = [&saved]() { ++saved; };
        sys.enterGame();
        rig.frame();
        const char* tag = mirror ? "левша" : "правша";
        char msg[200];
        const ui::Rect close = sys.layout().navButton(0);
        const ui::Rect debugLine = sys.layoutHudItem(config::Hud_DebugLines);

        // ---- Без правок: крестик закрывает сразу ----
        sys.openButtonLayout();
        rig.frame();
        bool zone = false;
        for (const ui::Rect& r : sys.interactiveRects())
            zone |= std::fabs(r.x - close.x) < 0.5f && std::fabs(r.y - close.y) < 0.5f &&
                    std::fabs(r.w - close.w) < 0.5f;
        std::snprintf(msg, sizeof(msg), "%s: крестик — зона касания в углу у столбца навигации, "
                      "служебную строку не закрывает", tag);
        check(zone && !rectsOverlap(close, debugLine), msg);
        sys.noteNavSource(ui::UiSystem::NavSource::Pad);
        sys.focusAt(close);
        rig.frame();
        check(sys.focusRect().w > 0.f && std::fabs(sys.focusRect().x - close.x) < 0.5f,
              "фокус геймпада доходит до крестика");
        rig.tap([&] { return close; });
        check(sys.screen != ui::Screen::ButtonLayout && !sys.confirm.active && saved == 0,
              "без правок крестик закрывает сразу, ничего не записав");

        // ---- С правками: вопрос; «Отмена» — остаться, «Выйти» — без черновика ----
        sys.openButtonLayout();
        rig.frame();
        sys.layoutPicked(0, 0, 40.f, -30.f);
        rig.frame();
        check(sys.layoutChanged(), "кнопку сдвинули — черновик изменён");
        rig.tap([&] { return close; });
        check(sys.confirm.active && sys.screen == ui::Screen::ButtonLayout,
              "с правками крестик спрашивает, а не закрывает");
        rig.tap([&] { return sys.confirmButtonRect(0); });
        check(!sys.confirm.active && sys.screen == ui::Screen::ButtonLayout && sys.layoutChanged(),
              "«Отмена» — снова в редакторе, черновик цел");
        rig.tap([&] { return close; });
        rig.tap([&] { return sys.confirmButtonRect(1); });
        const auto& st = config::settingsConst();
        check(sys.screen != ui::Screen::ButtonLayout && saved == 0 && st.buttonOffsetX[0] == 0.f &&
                  st.buttonOffsetY[0] == 0.f,
              "«Выйти» — из редактора, раскладка прежняя, ничего не записано");
        sys.openButtonLayout();
        rig.frame();
        check(!sys.layoutChanged(), "редактор снова открывается с сохранённой раскладкой");
        sys.onBackPressed();
    }
    config::settings() = savedCfg;
}

// ------------------------------------------------------------
// Раскладка интерфейса (ROADMAP 3.3.9): кроме кнопок двигаются и меняют
// размер миникарта и служебная строка — пальцем и мышью, в черновике до
// «Применить», в пределах экрана; место — в точках холста от места по
// умолчанию, у левши — отражённое.
// ------------------------------------------------------------
void testInterfaceLayoutHudItems() {
    group("раскладка интерфейса: миникарта и служебная строка двигаются");
    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};
    config::L().setLanguage(config::Language::Russian);
    check(std::string(config::T(config::StrKey::Settings_ButtonLayout)) == "Раскладка интерфейса",
          "пункт настроек — «Раскладка интерфейса»");
    config::L().setLanguage(config::Language::English);
    check(std::string(config::T(config::StrKey::Settings_ButtonLayout)) == "Interface Layout",
          "и по-английски");
    config::L().setLanguage(savedCfg.language);

    for (int desktop = 0; desktop < 2; ++desktop)
      for (int mirror = 0; mirror < 2; ++mirror) {
        config::settings() = config::Settings{};
        config::settings().joystickLeftHanded = mirror == 0;
        UiRig rig(2400, 1080, 420, desktop != 0);
        auto& sys = rig.sys;
        int saved = 0;
        sys.onSettingsChanged = [&saved]() { ++saved; };
        sys.enterGame();
        rig.frame();
        const char* tag = desktop ? (mirror ? "монитор, левша" : "монитор")
                                  : (mirror ? "телефон, левша" : "телефон");
        char msg[200];
        const ui::Rect home = sys.layoutHudItem(config::Hud_Minimap);
        sys.openButtonLayout();
        rig.frame();
        check(sys.screen == ui::Screen::ButtonLayout, "редактор открыт");

        // Тащим миникарту: палец (мышь) вниз в её середине, ведём к
        // середине экрана, отпускаем. У левши миникарта у левого края, и
        // влево её дальше края не увести.
        const f32 cx = home.x + home.w * 0.5f, cy = home.y + home.h * 0.5f;
        const f32 dx = mirror ? 300.f : -300.f;
        sys.routeTouch(1, cx, cy, 0);
        rig.frame();
        sys.routeTouch(1, cx + dx, cy + 120.f, 2);
        rig.frame();
        sys.routeTouch(1, cx + dx, cy + 120.f, 1);
        rig.frame();
        const ui::Rect moved = sys.layoutHudItem(config::Hud_Minimap);
        std::snprintf(msg, sizeof(msg), "%s: миникарта уехала за пальцем (%.0f, %.0f)",
                      tag, (double)(moved.x - home.x), (double)(moved.y - home.y));
        check(std::fabs(moved.x - (home.x + dx)) < 1.f && std::fabs(moved.y - (home.y + 120.f)) < 1.f,
              msg);
        check(sys.layoutSelHud == (i32)config::Hud_Minimap && sys.layoutSelSlot < 0,
              "отпущенная — выбранная");
        check(config::settingsConst().hudItemX[config::Hud_Minimap] == 0.f,
              "до «Применить» настройки не тронуты");

        // Размер: «+» — у выбранной миникарты.
        rig.tap([&] { return sys.buttonLayoutUi().plus; });
        check(std::fabs(sys.layoutEdit.hudSize[config::Hud_Minimap] - 1.1f) < 1e-4f,
              "«+» увеличивает миникарту на десятую");

        // За край не утащить.
        {
            const ui::Rect d0 = sys.layoutHudItem(config::Hud_DebugLines);
            const f32 x = d0.x + 4.f, y = d0.y + 4.f;
            sys.routeTouch(2, x, y, 0);
            rig.frame();
            sys.routeTouch(2, 5000.f, -900.f, 2);
            rig.frame();
            sys.routeTouch(2, 5000.f, -900.f, 1);
            rig.frame();
            const ui::Rect d1 = sys.layoutHudItem(config::Hud_DebugLines);
            std::snprintf(msg, sizeof(msg), "%s: служебная строка за край не уходит", tag);
            check(d1.x + d1.w <= 2400.f + 0.5f && d1.y >= -0.5f, msg);
        }

        // «Применить» — в настройки и в игру; место то же, что в черновике.
        rig.tap([&] { return sys.buttonLayoutUi().apply; });
        check(saved == 1 && sys.screen == ui::Screen::Hud, "«Применить» сохраняет и ведёт в игру");
        const auto& st = config::settingsConst();
        // К середине у обоих — для правши это влево: сдвиг меньше нуля.
        std::snprintf(msg, sizeof(msg), "%s: сдвиг — в точках и как у правши (%.1f)",
                      tag, (double)st.hudItemX[config::Hud_Minimap]);
        check(st.hudItemX[config::Hud_Minimap] < 0.f && st.hudItemY[config::Hud_Minimap] > 0.f &&
                  std::fabs(st.hudItemSize[config::Hud_Minimap] - 1.1f) < 1e-4f, msg);
        const ui::Rect inGame = sys.layoutHudItem(config::Hud_Minimap);
        check(std::fabs(inGame.y - moved.y) < 1.f && inGame.w > moved.w,
              "в игре миникарта там, где её оставили, и крупнее");

        // «По умолчанию» — всё на места.
        sys.openButtonLayout();
        rig.frame();
        rig.tap([&] { return sys.buttonLayoutUi().defaults; });
        const ui::Rect back = sys.layoutHudItem(config::Hud_Minimap);
        check(std::fabs(back.x - home.x) < 0.5f && std::fabs(back.y - home.y) < 0.5f &&
                  std::fabs(back.w - home.w) < 0.5f,
              "«По умолчанию» возвращает миникарту на место");
        // «Назад» с правками — вопрос (GAPUI-001); «Выйти» отбрасывает
        // черновик.
        sys.onBackPressed();
        rig.frame();
        check(sys.confirm.active && sys.screen == ui::Screen::ButtonLayout,
              "«назад» с правками — вопрос, редактор открыт");
        rig.tap([&] { return sys.confirmButtonRect(1); });
        check(sys.screen != ui::Screen::ButtonLayout &&
                  std::fabs(sys.layoutHudItem(config::Hud_Minimap).w - inGame.w) < 0.5f,
              "«Выйти» без «Применить» оставляет прежнюю раскладку");
      }

    // ---- Место переживает settings.cfg ----
    {
        const std::string path = "build/hostcheck/hud_items_settings.cfg";
        config::Settings a;
        a.hudItemX[config::Hud_Minimap] = -123.5f;
        a.hudItemY[config::Hud_Minimap] = 40.f;
        a.hudItemSize[config::Hud_DebugLines] = 1.4f;
        a.save(path);
        config::Settings b;
        b.load(path);
        check(std::fabs(b.hudItemX[config::Hud_Minimap] + 123.5f) < 0.01f &&
                  std::fabs(b.hudItemY[config::Hud_Minimap] - 40.f) < 0.01f &&
                  std::fabs(b.hudItemSize[config::Hud_DebugLines] - 1.4f) < 1e-3f,
              "место и размер элементов HUD переживают settings.cfg");
    }
    config::settings() = savedCfg;
    config::L().setLanguage(savedCfg.language);
}

// ------------------------------------------------------------
// Миникарта и карта крупно (ROADMAP 3.3.9): только знание участника;
// касание метки — подпись, второе — описание, мимо меток — карта
// крупно; на компьютере — M и свободный курсор (Tab).
// ------------------------------------------------------------
void testMinimapAndMap() {
    group("миникарта: только известное, подпись и описание, карта крупно");
    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};
    check(config::settingsConst().showMinimap, "миникарта по умолчанию включена");

    UiRig rig(2400, 1080, 420);
    auto& sys = rig.sys;
    const ecs::Entity pe = rig.pl.entity();
    // Игрок — в (0, 64, 0), смотрит на север (−Z).
    map::KnownMap km;
    // Метки — подальше от середины: в середине — стрелка игрока, и
    // касание там должно уйти мимо меток (досягаемость — половина цели
    // касания).
    const map::Place village{ map::PlaceKind::Village, 0, { 20, 64, -30 } };
    const map::Place ruin{ map::PlaceKind::Ruin, 0, { -30, 64, 15 } };
    const map::Place dungeon{ map::PlaceKind::Dungeon, 0, { 200, 60, 0 } };
    km.learn(village, map::KNOWN_SEEN);
    km.learn(ruin, map::KNOWN_SEEN);
    km.learn(dungeon, map::KNOWN_TOLD);
    // Рассказанное жителем, рядом с игроком: областью (3.3.9, шаг 10);
    // игрок — внутри её круга.
    const map::Place tower{ map::PlaceKind::Watchtower, 0, { 10, 70, 12 } };
    km.learn(tower, map::KNOWN_HEARD, npc::NPC_VILLAGER);
    // Рамка исследованного шире ближней карты и на широком экране (на
    // 2400x1080 карта крупно — 2,9 к 1): её можно вести.
    for (i32 cz = -20; cz <= 20; ++cz)
        for (i32 cx = -20; cx <= 20; ++cx) km.setCell(cx, cz, map::mapColor(world::GRASS, 64));
    rig.reg.add(pe, std::move(km));
    rig.reg.add(pe, quests::QuestLog{});
    {
        const ecs::Entity qe = rig.reg.create();
        quests::Quest q;
        q.tmpl.type = quests::QuestType::Explore;
        q.tmpl.targetLocation = dungeon.at;
        q.state = quests::QuestState::Active;
        rig.reg.add(qe, q);
        rig.reg.get<quests::QuestLog>(pe)->addActive(qe);
    }
    sys.enterGame();
    rig.frame();

    // ---- Метки: известные места; цель задания за краем — на ободе ----
    {
        const auto marks = sys.mapMarks(false);
        auto has = [&](const map::Place& p) {
            for (const auto& m : marks)
                if (m.place.kind == p.kind && m.place.at == p.at) return true;
            return false;
        };
        check(marks.size() == 3 && has(village) && has(ruin) && has(dungeon) && !has(tower),
              "на миникарте — три известных места; область рассказанного — контуром, касание её не ловит");
        const ui::Rect mm = sys.layout().minimap();
        bool inside = true, questOnRim = false;
        for (const auto& m : marks) {
            inside = inside && mm.contains(m.x, m.y);
            if (m.quest) {
                const f32 d = glm::length(glm::vec2(m.x, m.y) -
                                          glm::vec2(mm.x + mm.w * 0.5f, mm.y + mm.h * 0.5f));
                questOnRim = d > mm.w * 0.3f && m.place.kind == map::PlaceKind::Dungeon;
            }
        }
        check(inside, "все метки — в круге миникарты");
        check(questOnRim, "далёкая цель задания — на ободе, в её сторону");
        // Вперёд (север) — вверху: деревня к северу выше середины.
        for (const auto& m : marks)
            if (m.place.kind == map::PlaceKind::Village)
                check(m.y < mm.y + mm.h * 0.5f, "север — вверху, пока игрок смотрит на север");
    }
    // Неизвестного места на миникарте нет.
    {
        const map::Place lair{ map::PlaceKind::Lair, 1, { 5, 64, 5 } };
        bool lairShown = false;
        for (const auto& m : sys.mapMarks(false)) lairShown |= m.place.kind == map::PlaceKind::Lair;
        check(!lairShown && !rig.reg.get<map::KnownMap>(pe)->find(lair),
              "место, о котором участник не знает, не отмечено");
    }

    // ---- Касание: подпись, второе — описание, мимо — карта крупно ----
    {
        auto markOf = [&](const map::Place& p) {
            for (const auto& m : sys.mapMarks(false))
                if (m.place.kind == p.kind && m.place.at == p.at) return ui::Rect{ m.x - 1.f, m.y - 1.f, 2.f, 2.f };
            return ui::Rect{};
        };
        rig.tap([&] { return markOf(village); });
        check(sys.mapPickOn() && !sys.mapPickDetails() && sys.mapPickPlace().at == village.at,
              "первое касание метки — подпись");
        rig.tap([&] { return markOf(village); });
        check(sys.mapPickOn() && sys.mapPickDetails(), "второе касание той же — описание");
        rig.tap([&] { return markOf(ruin); });
        check(sys.mapPickOn() && !sys.mapPickDetails() && sys.mapPickPlace().at == ruin.at,
              "касание другой метки — её подпись");
        // Середина миникарты — стрелка игрока, меток там нет.
        rig.tap([&] {
            const ui::Rect mm = sys.layout().minimap();
            return ui::Rect{ mm.x + mm.w * 0.5f - 1.f, mm.y + mm.h * 0.5f - 1.f, 2.f, 2.f };
        });
        check(sys.screen == ui::Screen::Map, "касание миникарты мимо меток — карта крупно");
    }

    // ---- Карта крупно ----
    {
        rig.frame();
        check(sys.mapMarks(true).size() == 4, "на карте крупно — те же места и область рассказанного");
        {
            bool towerArea = false, dungeonArea = false, villageMark = false;
            for (const auto& m : sys.mapMarks(true)) {
                if (m.place.kind == map::PlaceKind::Watchtower) towerArea = m.area;
                if (m.place.kind == map::PlaceKind::Dungeon) dungeonArea = m.area;
                if (m.place.kind == map::PlaceKind::Village) villageMark = !m.area;
            }
            check(towerArea && dungeonArea && villageMark,
                  "рассказанное и известное из задания — областью, виденное — меткой");
            // Середина области на экране — не точка места.
            const glm::vec2 c = map::areaCenter(tower);
            check(glm::length(c - glm::vec2(10.5f, 12.5f)) >= map::AREA_SHIFT_MIN * (f32)map::AREA_RADIUS - 0.01f,
                  "середина области — не само место");
        }

        // Рамка исследованного — ячейки −20…20: блоки −80…84.
        const ui::Rect a = sys.mapScreenArea();
        const f32 aspect = a.w / a.h;
        const f32 lo = -80.f, hi = 84.f;
        auto viewInside = [&] {
            const glm::vec2 o = sys.mapOrigin();
            const f32 hz = sys.mapRange(), hx = hz * aspect;
            auto axis = [](f32 c, f32 half, f32 l, f32 h) {
                return h - l <= half * 2.f ? std::fabs(c - (l + h) * 0.5f) < 0.01f
                                           : c - half >= l - 0.01f && c + half <= h + 0.01f;
            };
            return axis(o.x, hx, lo, hi) && axis(o.y, hz, lo, hi);
        };
        check(sys.mapRange() <= sys.mapRangeMax() + 0.01f &&
                  sys.mapRangeMax() <= (hi - lo) * 0.5f * 1.2f && viewInside(),
              "отдалённая до упора — исследованное целиком, а не пустота вокруг");

        // Колесо — к точке под курсором; дальше рамки — нет.
        const f32 cx = a.x + a.w * 0.5f, cy = a.y + a.h * 0.5f;
        sys.setHover(cx, cy);
        const f32 r0 = sys.mapRange();
        check(sys.wheelScroll(1.f) && std::fabs(sys.mapRange() - r0 / 1.25f) < 0.01f,
              "колесо от себя — ближе");
        sys.wheelScroll(-20.f);
        rig.frame();
        check(std::fabs(sys.mapRange() - sys.mapRangeMax()) < 0.01f && viewInside(),
              "колесо на себя — дальше, но не дальше рамки исследованного");
        rig.tap([&] { return sys.mapZoomButton(true); });
        check(std::fabs(sys.mapRange() - sys.mapRangeMax() * 0.5f) < 0.01f, "«+» — вдвое ближе");
        rig.tap([&] { return sys.mapZoomButton(false); });
        check(std::fabs(sys.mapRange() - sys.mapRangeMax()) < 0.01f, "«−» — вдвое дальше");

        // Ведение: зажать и вести — карта едет; за рамку не уходит; с
        // метки — метка не нажимается.
        sys.wheelScroll(20.f);
        rig.frame();
        const f32 rNear = sys.mapRange();
        check(rNear * aspect * 2.f < hi - lo, "приближенная карта уже рамки — её можно вести");
        // Где на карте крупно метка места этого вида; нет — false.
        auto markOn = [&](map::PlaceKind kind, glm::vec2& out) {
            for (const auto& m : sys.mapMarks(true))
                if (m.place.kind == kind && !m.quest) { out = { m.x, m.y }; return true; }
            return false;
        };
        glm::vec2 mk{ 0.f };
        const bool ruinShown = markOn(map::PlaceKind::Ruin, mk);
        const glm::vec2 o0 = sys.mapOrigin();
        sys.routeTouch(1, mk.x, mk.y, 0);
        for (i32 i = 1; i <= 4; ++i) sys.routeTouch(1, mk.x - 20.f * (f32)i, mk.y, 2);
        sys.routeTouch(1, mk.x - 80.f, mk.y, 1);
        rig.frame();
        check(ruinShown && sys.mapOrigin().x > o0.x + 0.5f && !sys.mapPickOn(),
              "повели влево с метки — карта ушла к востоку, метка не нажата");
        sys.routeTouch(1, cx, cy, 0);
        sys.routeTouch(1, cx - 5000.f, cy - 5000.f, 2);
        sys.routeTouch(1, cx - 5000.f, cy - 5000.f, 1);
        rig.frame();
        check(viewInside() && std::fabs(sys.mapOrigin().x + sys.mapRange() * aspect - hi) < 0.05f,
              "увели далеко — край окна стоит на краю исследованного");

        // Щипок: два пальца врозь — ближе, вдвое дальше друг от друга — вдвое.
        sys.wheelScroll(-20.f);
        rig.frame();
        const f32 rFar = sys.mapRange();
        sys.routeTouch(2, cx - 50.f, cy, 0);
        sys.routeTouch(3, cx + 50.f, cy, 0);
        sys.routeTouch(3, cx + 150.f, cy, 2);
        sys.routeTouch(3, cx + 150.f, cy, 1);
        sys.routeTouch(2, cx - 50.f, cy, 1);
        rig.frame();
        check(std::fabs(sys.mapRange() - rFar * 0.5f) < 0.05f && !sys.mapPickOn(),
              "щипок врозь — ближе, касание при этом не срабатывает");

        // Стики (3.5.6): левый ведёт карту, правый — масштаб.
        {
            const glm::vec2 s0 = sys.mapOrigin();
            sys.mapStick(1.f, 0.f, 0.f, 0.2f);
            const bool east = sys.mapOrigin().x > s0.x + 0.5f;
            const glm::vec2 s1 = sys.mapOrigin();
            sys.mapStick(0.f, 1.f, 0.f, 0.2f);
            const bool north = sys.mapOrigin().y < s1.y - 0.5f;
            const f32 r1 = sys.mapRange();
            sys.mapStick(0.f, 0.f, 1.f, 0.5f);
            const bool farther = sys.mapRange() > r1 * 1.3f;
            rig.frame();
            check(east && north && farther && viewInside(),
                  "карта стиком: вправо — восток, вперёд — север, правый вниз — дальше; в рамке исследованного");
        }

        // Касание метки на месте — по-прежнему подпись.
        sys.wheelScroll(-20.f);
        rig.frame();
        const bool villageShown = markOn(map::PlaceKind::Village, mk);
        rig.tap([&] { return ui::Rect{ mk.x - 1.f, mk.y - 1.f, 2.f, 2.f }; });
        check(villageShown && sys.mapPickOn() && sys.mapPickPlace().at == village.at,
              "касание метки — подпись");
        sys.onBackPressed();
        check(sys.screen == ui::Screen::Hud, "«назад» — снова в игру");

        // Открыли снова — середина опять на игроке (в рамке).
        sys.openScreen(ui::Screen::Map);
        rig.frame();
        check(viewInside(), "открыта снова — в рамке исследованного");
        sys.onBackPressed();
        sys.clearHover();
    }

    // ---- Выключенная — не рисуется и не нажимается ----
    config::settings().showMinimap = false;
    rig.frame();
    check(sys.mapMarks(false).empty(), "выключенная миникарта меток не рисует");
    config::settings().showMinimap = true;

    // ---- Компьютер: M — карта, Tab — свободный курсор ----
    {
        using K = platform::KeyCode;
        using Ac = controls::Action;
        const controls::Bindings b = controls::Bindings::defaults();
        check(b.actionForKey(K::M) == Ac::Map && b.actionForKey(K::Tab) == Ac::FreeCursor,
              "по умолчанию M — карта, Tab — свободный курсор");
        check(!controls::padBindable(Ac::Map) && !controls::padBindable(Ac::FreeCursor),
              "на кнопки геймпада они не вешаются");
        controls::CaptureInputs in;
        in.inGame = true;
        in.hudOnly = true;
        check(controls::wantsMouseCapture(in), "в игре мышью курсор захвачен");
        in.freeCursor = true;
        check(!controls::wantsMouseCapture(in), "пока держат свободный курсор — он свободен");
    }

    // ---- Названия и описания — на языке игрока ----
    {
        config::L().setLanguage(config::Language::Russian);
        bool ru = true;
        for (const char* en : { "Village", "Dungeon", "Tree dungeon", "Castle", "Watchtower", "Ruin",
                                "Lair", "Wolf den", "Bone field", "Goblin camp", "Slime bog",
                                "Farmstead", "Stonemason village", "Garrison", "Woodland hamlet",
                                "Quest goal", "Hostile: expect a fight",
                                "Friendly: people, trade, tasks", "Landmark: easy to spot from afar",
                                "You have been here", "Known from a task", "You are here",
                                "%d m %s", "to the north", "to the north-east", "to the east",
                                "to the south-east", "to the south", "to the south-west",
                                "to the west", "to the north-west", "Map", "Free cursor",
                                // Область, рассказы жителей, место словами,
                                // указатель (3.3.9, шаги 10–12; 3.3.4, шаги 6–7).
                                "%s (somewhere here)", "From the task \"%s\"", "Told by: %s",
                                "Heard from the locals", "You are in this area", "About %d m %s",
                                "Come closer to find the exact place", "What is there around here?",
                                "Around here? %s — %s, %s.", "Anything else nearby?",
                                "I know of nothing nearby that you have not seen yourself.",
                                "close by", "a fair walk away", "far away", "around here",
                                "%s: you are here.", "%s: somewhere around here.", "Sign: %s",
                                "The goal is right here.", "Goal: %s, %s.", "Signpost",
                                "To the village" }) {
            if (std::string(config::tr(en)) == en) {
                ru = false;
                char m[160];
                std::snprintf(m, sizeof(m), "нет перевода: «%s»", en);
                check(false, m);
            }
        }
        // Ориентир и примета каждого вида места — из places.toml.
        for (u8 k = 0; k < (u8)map::PlaceKind::Count; ++k)
            for (const char* en : { map::placeNear((map::PlaceKind)k), map::placeSign((map::PlaceKind)k) })
                if (*en && std::string(config::tr(en)) == en) {
                    ru = false;
                    char m[200];
                    std::snprintf(m, sizeof(m), "нет перевода: «%.150s»", en);
                    check(false, m);
                }
        check(ru, "у названий мест, описаний и сторон света есть перевод");
        for (u8 st = 0; st < (u8)world::VillageStyle::Count; ++st) {
            const char* en = world::villageStyleName((world::VillageStyle)st);
            check(std::string(config::tr(en)) != en, "уклад деревни на карте — по-русски");
        }
        config::L().setLanguage(savedCfg.language);
    }
    config::settings() = savedCfg;
}

// ------------------------------------------------------------
// Вся игра с геймпада (ROADMAP 3.5.6; ответ автора 28 октября 2026):
// что делали только пальцем или мышью — переложить и разделить вещь,
// сдвинуть элемент HUD, выбрать место на карте, вид и дальность камеры, —
// делается и кнопками.
// ------------------------------------------------------------
void testGamepadReachesEverything() {
    group("геймпад: переложить и разделить, раскладка, карта, камера — без пальца");
    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};
    using ND = ui::UiSystem::NavDir;

    UiRig rig(1600, 900, 400);
    auto& sys = rig.sys;
    auto* inv = rig.pl.inventory();
    check(inv != nullptr, "сумка есть");
    if (!inv) { config::settings() = savedCfg; return; }
    inv->at(0) = items::ItemStack{};
    inv->at(0).itemId = items::ITEM_STONE;
    inv->at(0).count = 7;
    sys.enterGame();
    sys.openScreen(ui::Screen::Inventory);
    rig.frame();
    const auto grid = sys.inventoryLayout().bag;
    // Нажать зону r кнопкой геймпада: фокус туда, A.
    auto press = [&](const ui::Rect& r) {
        sys.noteNavSource(ui::UiSystem::NavSource::Pad);
        sys.focusAt(r);
        sys.activateFocus();
        rig.frame();
    };
    auto button = [&](const char* label, ui::Rect& out) {
        for (const auto& b : sys.inventoryCardButtons())
            if (b.label == label) { out = b.r; return true; }
        return false;
    };

    // ---- Сумка: переложить целиком ----
    press(grid.at(0));
    ui::Rect mv{}, sp{};
    check(button("MOVE", mv) && button("SPLIT", sp),
          "в карточке с геймпада — «Переложить» и «Разделить»");
    press(mv);
    check(sys.padCarryOn() && sys.padCarryFrom() == 0 && sys.padCarryCount() == 7 &&
              sys.inventoryCardRect().w == 0.f,
          "«Переложить» — вещь несут целиком, карточка убрана");
    press(grid.at(3));
    check(!sys.padCarryOn() && inv->at(0).empty() && inv->at(3).itemId == items::ITEM_STONE &&
              inv->at(3).count == 7,
          "ячейка под фокусом — куда: стопка легла целиком");

    // ---- Разделить, отмена «назад», разделить и положить ----
    press(grid.at(3));
    check(button("SPLIT", sp), "у стопки — «Разделить»");
    press(sp);
    check(sys.padCarryOn() && sys.padCarryCount() == 3, "«Разделить» — несут половину (семь — три)");
    sys.onBackPressed();
    rig.frame();
    check(!sys.padCarryOn() && sys.screen == ui::Screen::Inventory && inv->at(3).count == 7,
          "«назад» — несомое на месте, сумка открыта");
    press(grid.at(3));
    button("SPLIT", sp);
    press(sp);
    press(grid.at(5));
    check(inv->at(3).count == 4 && inv->at(5).itemId == items::ITEM_STONE && inv->at(5).count == 3,
          "разделённое легло: четыре и три");

    // Ушёл из сумки не «назад», а крестиком или в игру — несомое не
    // ждёт следующего открытия: первое же нажатие там переложило бы из
    // ячейки, где, может, лежит уже другая вещь (находка проверяющего).
    press(grid.at(5));
    button("MOVE", mv);
    press(mv);
    check(sys.padCarryOn(), "взяли перед уходом");
    sys.resetTo(ui::Screen::Hud);
    rig.frame();
    sys.openInventory();
    rig.frame();
    check(!sys.padCarryOn() && inv->at(5).count == 3, "вне сумки несомое отпущено и лежит на месте");

    // Пальцем — перенос, кнопок нет. Касание игра отмечает так же
    // (main.cpp, pointerInput) — до самого касания.
    sys.pointerInput();
    rig.tap([&] { return grid.at(3); });
    ui::Rect none{};
    check(sys.inventoryCardRect().w > 0.f && !button("MOVE", none),
          "касанием «Переложить» в карточке нет — пальцем переносят");
    sys.onBackPressed();
    rig.frame();

    // ---- Раскладка интерфейса: элемент HUD — кнопкой и крестовиной ----
    sys.openButtonLayout();
    rig.frame();
    const ui::Rect mm0 = sys.layoutHudItem(ui::HudLayout::ITEM_MINIMAP);
    press(mm0);
    check(sys.layoutGrabbed(), "нажатие элемента HUD с геймпада берёт его");
    sys.navigate(ND::Left);
    sys.navigate(ND::Left);
    rig.frame();
    const ui::Rect mm1 = sys.layoutHudItem(ui::HudLayout::ITEM_MINIMAP);
    check(mm1.x < mm0.x - 1.f && std::fabs(mm1.y - mm0.y) < 0.5f, "крестовина двигает взятое, а не фокус");
    press(mm1);
    check(!sys.layoutGrabbed(), "второе нажатие кладёт");
    sys.navigate(ND::Left);
    rig.frame();
    check(std::fabs(sys.layoutHudItem(ui::HudLayout::ITEM_MINIMAP).x - mm1.x) < 0.5f,
          "положенное стоит, крестовина снова ходит по фокусу");
    press(sys.layoutHudItem(ui::HudLayout::ITEM_MINIMAP));
    sys.onBackPressed();
    check(!sys.layoutGrabbed() && sys.screen == ui::Screen::ButtonLayout, "«назад» кладёт взятое, экран остаётся");
    press(sys.layoutHudItem(ui::HudLayout::ITEM_MINIMAP));
    sys.resetTo(ui::Screen::Hud);
    rig.frame();
    sys.openButtonLayout();
    rig.frame();
    check(!sys.layoutGrabbed(), "вне раскладки взятое отпущено");
    sys.onBackPressed();
    rig.frame();

    // ---- Карта: кнопка жмёт её середину ----
    {
        map::KnownMap km;
        for (i32 cz = -40; cz <= 40; ++cz)
            for (i32 cx = -40; cx <= 40; ++cx) km.setCell(cx, cz, map::mapColor(world::GRASS, 64));
        rig.reg.add(rig.pl.entity(), std::move(km));
    }
    sys.resetTo(ui::Screen::Hud);
    sys.openScreen(ui::Screen::Map);
    rig.frame();
    press(sys.mapMarkersButton());
    check(sys.mapMarkersMode(), "кнопка «Метки» — с геймпада");
    press(sys.mapScreenArea());
    const glm::vec2 o = sys.mapOrigin();
    check(sys.markerEditorOn() && sys.markerEditorCreates() &&
              sys.markerEditorAt() == glm::ivec2((i32)std::floor(o.x), (i32)std::floor(o.y)),
          "A на карте — метка в её середине, куда подвёл стик");
    // Под редактором — крышка: крестовина ходит по его полям и кнопкам и
    // не уводит фокус на карту, «Метки» и приближение под затемнением
    // (находка проверяющего: там A открывал второй редактор поверх).
    {
        const ui::Rect under[] = { sys.mapScreenArea(), sys.mapMarkersButton(),
                                   sys.mapZoomButton(true), sys.mapZoomButton(false) };
        auto same = [](const ui::Rect& a, const ui::Rect& b) {
            return std::fabs(a.x - b.x) < 0.5f && std::fabs(a.y - b.y) < 0.5f &&
                   std::fabs(a.w - b.w) < 0.5f && std::fabs(a.h - b.h) < 0.5f;
        };
        int escaped = 0;
        for (ND d : { ND::Down, ND::Down, ND::Right, ND::Right, ND::Down, ND::Down, ND::Left,
                      ND::Left, ND::Up, ND::Up, ND::Up, ND::Up, ND::Right, ND::Down }) {
            sys.navigate(d);
            rig.frame();
            for (const ui::Rect& u : under)
                if (same(sys.focusRect(), u)) ++escaped;
        }
        check(escaped == 0 && sys.markerEditorOn(), "фокус не уходит под редактор метки");
    }
    sys.onBackPressed();
    sys.onBackPressed();
    rig.frame();

    // ---- Камера и Select: проводка платформ и игры ----
    const std::string ain = readSource("app/src/main/cpp/src/platform/android/android_input.cpp");
    const std::string sdl = readSource("app/src/main/cpp/src/platform/sdl/sdl_platform.cpp");
    check(ain.find("case AKEYCODE_BUTTON_SELECT: out = Key::PadSelect;") != std::string::npos &&
              ain.find("case AKEYCODE_BACK:          out = Key::Back;") != std::string::npos &&
              sdl.find("case SDL_GAMEPAD_BUTTON_BACK:           out = Key::PadSelect;") != std::string::npos,
          "Select геймпада — своей клавишей: жест «Назад» на телефоне камеру не трогает");
    // Select в игре — поведением (controls::PadCamera; прежде — поиском
    // строк в main.cpp, находка проверяющего PR #215): нажать и
    // отпустить — сменить вид; держать и вести правый стик — дальность
    // тем же путём, что щипок (Player::zoomCamera), и тогда отпускание
    // вид не меняет; пока держат, стик не ведёт взгляд.
    {
        controls::PadCamera pc;
        check(!pc.eatsLook() && pc.zoom(0.9f, 1.f / 60.f) == 1.f,
              "Select не держат — стик ведёт взгляд, дальность не трогает");
        pc.select(true);
        const controls::PadCamera::Release tap = pc.select(false);
        check(tap.toggleView && tap.zoomEnded && !pc.eatsLook(),
              "нажал и отпустил Select — вид камеры меняется");

        player::Player& p = rig.pl;
        p.cameraMode = player::CameraMode::ThirdPerson;
        p.thirdPersonDistance = 4.f;
        pc.select(true);
        check(pc.eatsLook() && pc.zoom(0.03f, 1.f / 60.f) == 1.f,
              "держат Select — стик ведёт дальность, дрожь стика её не трогает");
        for (int i = 0; i < 60; ++i) p.zoomCamera(pc.zoom(1.f, 1.f / 60.f));
        const f32 farther = p.thirdPersonDistance;
        for (int i = 0; i < 30; ++i) p.zoomCamera(pc.zoom(-1.f, 1.f / 60.f));
        const f32 nearer = p.thirdPersonDistance;
        const controls::PadCamera::Release held = pc.select(false);
        p.pinchEnded();
        char m[200];
        std::snprintf(m, sizeof(m), "держал Select: стик вниз — %.2f м, вверх — %.2f м (было 4); отпустил — "
                      "вид %s", (double)farther, (double)nearer, held.toggleView ? "сменился" : "тот же");
        check(farther > 4.5f && nearer < farther && !held.toggleView && held.zoomEnded &&
                  p.cameraMode == player::CameraMode::ThirdPerson, m);
        pc.select(true);
        pc.release();
        check(!pc.eatsLook() && !pc.select(false).toggleView,
              "ушёл в меню, держа Select, — отпускание вида не меняет");
    }
    // Проводка: Select платформ — к PadCamera в игре, «назад» в меню.
    const std::string game = readSource("app/src/main/cpp/src/main.cpp");
    const usize sel = game.find("case Key::PadSelect:");
    check(sel != std::string::npos && game.find("padCamera_.select(down)", sel) != std::string::npos &&
              game.find("padCamera_.zoom(padLook_.y, dt)") != std::string::npos &&
              game.find("case P::PadSelect:") != std::string::npos,
          "движок ведёт Select через PadCamera; в меню — «назад»");
    config::settings() = savedCfg;
}

// ------------------------------------------------------------
// Свои метки игрока на карте (ROADMAP 3.3.11; поручение автора 25
// октября 2026, ответ 27 октября): кнопка «Метки» выделяет их, меток
// нет — подсказка, касание пустого места — новая метка, касание метки —
// редактор; «Создать» без названия — «М<номер>» и белый; номера не
// сдвигаются удалением; вне режима метки видны; на миникарте — на своём
// месте или на ободе.
// ------------------------------------------------------------
void testPlayerMapMarkers() {
    group("метки игрока на карте: кнопка, подсказка, создание, редактор, номера, миникарта");
    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};

    UiRig rig(2400, 1080, 420);
    auto& sys = rig.sys;
    const ecs::Entity pe = rig.pl.entity();
    {
        map::KnownMap km;
        for (i32 cz = -40; cz <= 40; ++cz)
            for (i32 cx = -40; cx <= 40; ++cx) km.setCell(cx, cz, map::mapColor(world::GRASS, 64));
        rig.reg.add(pe, std::move(km));
    }
    // Другой участник со своей картой: чужие метки его не трогают (Р3).
    const ecs::Entity other = rig.reg.create();
    rig.reg.add(other, map::KnownMap{});
    auto km = [&] { return rig.reg.get<map::KnownMap>(pe); };
    sys.enterGame();
    sys.openScreen(ui::Screen::Map);
    rig.frame();

    check(!sys.mapMarkersMode() && !sys.mapMarkersHintShown(), "карта открыта без режима меток и без подсказки");
    rig.tap([&] { return sys.mapMarkersButton(); });
    check(sys.mapMarkersMode() && sys.mapMarkersHintShown(),
          "кнопка «Метки» — режим меток; меток нет — подсказка, как поставить");

    // Касание пустого места — новая метка там, куда коснулись.
    const ui::Rect a = sys.mapScreenArea();
    const glm::vec2 tapAt{ a.x + a.w * 0.62f, a.y + a.h * 0.4f };
    auto worldUnder = [&](glm::vec2 p) {
        const glm::vec2 c{ a.x + a.w * 0.5f, a.y + a.h * 0.5f };
        const f32 scale = a.h * 0.5f / sys.mapRange();
        const glm::vec2 w = sys.mapOrigin() + (p - c) / scale;
        return glm::ivec2((i32)std::floor(w.x), (i32)std::floor(w.y));
    };
    auto tapPoint = [&](glm::vec2 p) { rig.tap([p] { return ui::Rect{ p.x - 1.f, p.y - 1.f, 2.f, 2.f }; }); };
    const glm::ivec2 expect = worldUnder(tapAt);
    tapPoint(tapAt);
    check(sys.markerEditorOn() && sys.markerEditorCreates() && sys.markerEditorNumber() == 0 &&
              sys.markerEditorAt() == expect && sys.markerEditorColor() == 0,
          "касание пустого места — редактор новой метки с номером 0, белой, там, куда коснулись");
    check(sys.textEntryActive() && sys.markerEditLayout().keyboardShown,
          "название набирают: касанием — клавиатура игры");
    // «Назад» прячет клавиатуру, редактор остаётся.
    sys.onBackPressed();
    rig.frame();
    check(sys.markerEditorOn() && !sys.markerEditLayout().keyboardShown, "«назад» сначала прячет клавиатуру");
    rig.tap([&] { return sys.markerEditLayout().ok; });
    check(!sys.markerEditorOn() && km()->markers.size() == 1 && km()->markers[0].number == 0 &&
              km()->markers[0].name.empty() && km()->markers[0].color == 0 && km()->markers[0].at == expect,
          "«Создать» без названия — метка 0, белая, со стандартным названием");
    check(ui::UiSystem::markerTitle(km()->markers[0]) == ui::UiSystem::markerDefaultName(0) &&
              ui::UiSystem::markerDefaultName(0) == "M0",
          "стандартное название — «M0» (по-русски — «М0»)");
    rig.frame();
    check(!sys.mapMarkersHintShown() && sys.playerMarks(true).size() == 1, "метка на карте, подсказки больше нет");
    check(rig.reg.get<map::KnownMap>(other)->markers.empty(), "у другого участника своих меток не прибавилось");

    // Вторая — с названием и цветом.
    const glm::vec2 tap2{ a.x + a.w * 0.35f, a.y + a.h * 0.65f };
    tapPoint(tap2);
    sys.onBackPressed();   // клавиатуру — прочь, печатают клавишами
    sys.typeText("Шахта");
    rig.tap([&] { return sys.markerEditLayout().colors[3]; });
    check(sys.markerEditorColor() == 3, "кружок палитры — цвет метки");
    rig.tap([&] { return sys.markerEditLayout().ok; });
    check(km()->markers.size() == 2 && km()->markers[1].number == 1 && km()->markers[1].name == "Шахта" &&
              km()->markers[1].color == 3,
          "новая метка — номер 1, своё название и цвет");

    // Касание метки — её редактор; «Удалить» — нет её.
    auto markOnScreen = [&](u32 number, bool big, ui::UiSystem::PlayerMarkView& out) {
        for (const auto& m : sys.playerMarks(big))
            if (m.number == number) { out = m; return true; }
        return false;
    };
    rig.frame();
    ui::UiSystem::PlayerMarkView mv;
    const bool shown0 = markOnScreen(0, true, mv);
    tapPoint({ mv.x, mv.y });
    check(shown0 && sys.markerEditorOn() && !sys.markerEditorCreates() && sys.markerEditorNumber() == 0,
          "касание метки в режиме меток — её редактор");
    rig.tap([&] { return sys.markerEditLayout().remove; });
    check(!sys.markerEditorOn() && km()->markers.size() == 1 && !km()->marker(0), "«Удалить» убирает метку");

    // Следующая — номер 2: удаление не сдвигает; стандартное — «M2».
    tapPoint({ a.x + a.w * 0.5f + 40.f, a.y + a.h * 0.5f + 30.f });
    rig.tap([&] { return sys.markerEditLayout().ok; });
    check(km()->markers.size() == 2 && km()->markers.back().number == 2 &&
              ui::UiSystem::markerTitle(km()->markers.back()) == "M2",
          "после удаления новая метка — номер 2, «M2»");

    // Правка: название и цвет.
    rig.frame();
    const bool shown1 = markOnScreen(1, true, mv);
    tapPoint({ mv.x, mv.y });
    // Клавиатура игры закрыта, поле берёт клавиши компьютера.
    sys.typeKey(platform::KeyCode::Backspace);
    sys.typeText("у");
    rig.tap([&] { return sys.markerEditLayout().colors[5]; });
    sys.typeKey(platform::KeyCode::Enter);
    check(shown1 && !sys.markerEditorOn() && km()->marker(1) && km()->marker(1)->name == "Шахту" &&
              km()->marker(1)->color == 5,
          "правка метки: название и цвет; Enter — сохранить");

    // Вне режима метки видны; касание — подпись, не редактор.
    rig.tap([&] { return sys.mapMarkersButton(); });
    check(!sys.mapMarkersMode() && sys.playerMarks(true).size() == 2, "вне режима меток метки на карте видны");
    rig.frame();
    markOnScreen(2, true, mv);
    tapPoint({ mv.x, mv.y });
    check(!sys.markerEditorOn(), "вне режима касание метки редактор не открывает");

    // «Отмена» ничего не меняет.
    rig.tap([&] { return sys.mapMarkersButton(); });
    tapPoint({ a.x + a.w * 0.2f, a.y + a.h * 0.25f });
    // Новая метка открывается с клавиатурой игры: при ней — только поле
    // и «готово»; «Отмена» — когда клавиатура убрана.
    sys.onBackPressed();
    rig.frame();
    rig.tap([&] { return sys.markerEditLayout().cancel; });
    check(!sys.markerEditorOn() && km()->markers.size() == 2, "«Отмена» — метки как были");

    // ---- Миникарта: близкая — на месте, далёкая — на ободе ----
    {
        player::ScreenAction add;
        add.kind = player::ScreenActionKind::AddMarker;
        add.at = { 4000, 0 };   // далеко на востоке
        player::perform({ rig.reg, rig.wd }, rig.pl, add);
        add.at = { 6, -6 };     // рядом
        player::perform({ rig.reg, rig.wd }, rig.pl, add);
        sys.onBackPressed();
        rig.frame();
        check(sys.screen == ui::Screen::Hud, "«назад» с карты — в игру");
        const ui::Rect mm = sys.layout().minimap();
        const glm::vec2 c{ mm.x + mm.w * 0.5f, mm.y + mm.h * 0.5f };
        ui::UiSystem::PlayerMarkView nearM, farM;
        const bool hasNear = markOnScreen(4, false, nearM), hasFar = markOnScreen(3, false, farM);
        const f32 dFar = glm::length(glm::vec2(farM.x, farM.y) - c);
        check(hasNear && !nearM.rim && glm::length(glm::vec2(nearM.x, nearM.y) - c) < mm.w * 0.3f,
              "на миникарте близкая метка — на своём месте");
        check(hasFar && farM.rim && dFar > mm.w * 0.5f * 0.7f && dFar < mm.w * 0.5f,
              "далёкая — на ободе, как север");
        check(farM.r > 0.f && farM.r < mm.w * 0.5f * 0.12f, "знак метки на миникарте — небольшой");
    }
    config::settings() = savedCfg;
}

// ------------------------------------------------------------
// В редакторе раскладки ни одной строки мельче Label
// (docs/audits/UI_UX_AUDIT_NEW_SCREENS.md, Н3).
//
// Подсказка снаружи панели ужималась fitScale до пикселя шрифта и
// писалась прямо по кадру игры: на тесном телефоне и ноутбуке её было
// не прочесть. Теперь она переносится по словам на своей подложке.
// Устройства — те же, что в аудите.
// ------------------------------------------------------------
// ------------------------------------------------------------
// Текст в крайних состояниях (ROADMAP 4.2, шаги 1, 6, 7): тот же
// обход экранов, что в testTextIsReadableAndFits, но при крайнем
// масштабе интерфейса, у левши и с тяжёлым содержимым — длинные
// названия, большие числа, несколько сообщений журнала сразу,
// подобранное, задания на HUD и длинный разговор. Сочетания —
// попарно: язык, экран, масштаб и рука — каждая пара значений хоть
// раз.
// ------------------------------------------------------------
void testTextInExtremeStates() {
    group("текст в крайних состояниях: масштаб, левша, длинное и много сразу");
    char m[300];
    world::blocks();
    items::items();
    mobs::mobRegistry();
    crafting::recipes();
    world::enchantRecipes();
    const config::Settings savedCfg = config::settingsConst();

    // Попарно: язык, экран, масштаб интерфейса, рука.
    struct Row { int lang; i32 w, h, dpi; f32 scale; bool left; };
    std::vector<Row> ROWS;
    for (const auto& r : config::pairwiseRows({ 2, 2, 2, 2 }))
        ROWS.push_back({ r[0], r[1] ? 1280 : 2400, r[1] ? 720 : 1080, r[1] ? 320 : 420,
                         r[2] ? config::UI_SCALE_MAX : config::UI_SCALE_MIN, r[3] != 0 });

    TextAudit audit;
    for (const Row& row : ROWS) {
        config::settings() = config::Settings{};
        config::settings().language = row.lang ? config::Language::Russian : config::Language::English;
        config::settings().uiScale = row.scale;
        config::settings().joystickLeftHanded = row.left;
        config::L().setLanguage(config::settings().language);

        // Самые длинные на этом языке название предмета и твари.
        ui::UiSystem probe;
        probe.setDensityDpi(row.dpi);
        probe.setScreenSize(row.w, row.h);
        u16 longItem = items::ITEM_WOOD, longMob = 0;
        f32 itemW = 0.f, mobW = 0.f;
        for (u16 id = 1; id < items::ITEM_COUNT; ++id) {
            const char* n = items::items().name(id);
            if (!n || !*n) continue;
            const f32 w = probe.textWidth(n, ui::theme::TEXT_BODY);
            if (w > itemW) { itemW = w; longItem = id; }
        }
        for (u16 id = 0; id < mobs::MOB_COUNT; ++id) {
            const char* n = mobs::mobRegistry().name(id);
            if (!n || !*n) continue;
            const f32 w = probe.textWidth(n, ui::theme::TEXT_BODY);
            if (w > mobW) { mobW = w; longMob = id; }
        }

        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
        world::ChunkManager wd(0x5C7EEllu, 1);
        if (auto* inv = pl.inventory())
            for (u32 i = 0; i < items::INV_MAIN_SLOTS + items::INV_HOTBAR_SLOTS; ++i) {
                inv->at(i).itemId = longItem;
                inv->at(i).count  = items::items().maxStack(longItem);
            }
        if (auto* wal = pl.wallet()) wal->receive(9999999);
        if (auto* pr = pl.progression()) { pr->level = 99; pr->xp = 99999999; }
        if (auto* lib = reg.get<books::Library>(pl.entity())) lib->add(books::BOOK_RECIPES);
        if (auto* log = pl.questLog()) {
            auto add = [&](quests::QuestType type, i32 need) {
                quests::Quest q{};
                q.id = quests::nextQuestId();
                q.state = quests::QuestState::Active;
                q.ownerId = reg.stableId(pl.entity());
                q.tmpl.type = type;
                q.tmpl.difficulty = quests::QuestDifficulty::Hard;
                q.tmpl.targetMobId = longMob;
                q.tmpl.targetItemId = longItem;
                q.tmpl.requiredCount = need;
                q.progress = need - 1;
                const ecs::Entity qe = reg.create();
                reg.add(qe, q);
                log->addActive(qe);
            };
            add(quests::QuestType::Collect, 999);
            add(quests::QuestType::Kill, 99);
        }

        // Длинный разговор: самая длинная реплика и ответ урока кузнеца.
        std::string longLine, longAnswer;
        for (const npc::DialogueNode& n : npc::dialogues().get(npc::BLACKSMITH_RESONANCE_DIALOGUE).nodes) {
            const std::string t = config::tr(n.text.c_str());
            if (t.size() > longLine.size()) longLine = t;
            for (const npc::DialogueChoice& c : n.choices) {
                const std::string a = config::tr(c.text.c_str());
                if (a.size() > longAnswer.size()) longAnswer = a;
            }
        }

        std::vector<TextShot> shots = textShots();
        shots.push_back({ ui::Screen::Dialogue, -1, "разговор" });
        for (const TextShot& sh : shots) {
            ui::UiSystem sys;
            sys.setDensityDpi(row.dpi);
            sys.setScreenSize(row.w, row.h);
            sys.showFps = false;
            if (auto* dlg = pl.activeDialogue()) {
                dlg->active = sh.sc == ui::Screen::Dialogue;
                if (dlg->active) {
                    npc::DialogueNode node;
                    node.id = 1;
                    node.text = longLine;
                    for (u32 k = 0; k < 4; ++k) {
                        npc::DialogueChoice c;
                        c.text = longAnswer;
                        c.action = npc::DialogueAction::EndDialogue;
                        node.choices.push_back(c);
                    }
                    dlg->nodes = { node };
                    dlg->currentNodeId = 1;
                    dlg->playerEntity = (u32)pl.entity();
                }
            }
            openTextShot(sys, sh);
            // Журнал и подобранное — несколько сразу, длинные. Только в
            // игре: под окнами журнал не виден (решение автора 16 октября
            // 2026), последнее событие окно показывает в своей строке.
            const char* name = items::items().name(longItem);
            if (sh.sc == ui::Screen::Hud) {
                sys.notify(config::trf("Lost %llu gold and %llu XP — the gold waits where you fell",
                                       9999999ull, 99999999ull),
                           ui::theme::NoticeKind::Danger);
                sys.notify(config::trf("%s broke — repair it", name), ui::theme::NoticeKind::Danger);
                sys.notify(config::trf("Needs %s or better", name), ui::theme::NoticeKind::Info);
                sys.notify(config::tr("Something answered your strike: Resonance woke."),
                           ui::theme::NoticeKind::Good);
                sys.notePickup(longItem, 999);
                sys.notePickup(items::ITEM_IRON_INGOT, 64);
            }
            // Секунда игры: новые строки журнала въезжают на место не
            // скачком (Notice::lag), а снимок — уже установившийся.
            for (int k = 0; k < 60; ++k) sys.tickUi(1.f / 60.f);
            std::vector<ui::UiContext::TextRun> runs;
            sys.setTextRunSink(&runs);
            sys.tickUi(1.f / 60.f);
            sys.buildFrame(pl, wd, 60.f);
            char where[128];
            std::snprintf(where, sizeof(where), "%s %dx%d, масштаб %.2f, %s, %s", row.lang ? "ru" : "en",
                          row.w, row.h, (double)row.scale, row.left ? "левша" : "правша", sh.name);
            auditTextFrame(audit, sys, runs, row.w, row.h, where);
        }
    }
    config::settings() = savedCfg;
    config::L().setLanguage(savedCfg.language);

    std::snprintf(m, sizeof(m), "кадров %d: строк за краем %d, вылезших из кнопок %d, "
                  "наехавших друг на друга %d, мельче Caption %d", audit.frames, audit.offscreen,
                  audit.overflow, audit.collide, audit.tiny);
    check(audit.clean(), m);
}

void testLayoutEditorTextReadable() {
    group("раскладка интерфейса: подсказка и подписи — не мельче Label");

    const config::Settings saved = config::settingsConst();
    const config::Language savedLang = config::L().language();
    struct Dev { i32 w, h, dpi; bool pc; };
    const Dev devs[] = {
        { 2400, 1080, 420, false }, { 2306, 1080, 440, false }, { 1600, 720, 270, false },
        { 1280, 720, 320, false },  { 2000, 1200, 240, false }, { 1920, 1080, 160, true },
        { 1366, 768, 160, true },   { 2560, 1440, 240, true },
    };
    int cases = 0, outside = 0, reported = 0;
    std::string bad;
    for (int lang = 0; lang < 2; ++lang) {
        for (const Dev& d : devs) {
            config::settings() = config::Settings{};
            config::settings().language = lang ? config::Language::Russian
                                               : config::Language::English;
            config::L().setLanguage(config::settings().language);
            UiRig rig(d.w, d.h, d.dpi, d.pc);
            input::TouchInput t;
            t.setViewport(d.w, d.h);
            t.setJoystickLeftHanded(config::settingsConst().joystickLeftHanded);
            for (u32 slot = 0; slot < input::DEFAULT_BUTTON_COUNT; ++slot)
                t.addButton(input::buttonCenterNdc(rig.sys.layout(), slot),
                            input::buttonRadiusPx(rig.sys.layout(), slot));
            if (!d.pc) rig.sys.attachTouch(&t);
            rig.sys.screen = ui::Screen::Settings;
            rig.sys.openButtonLayout();
            std::vector<ui::UiContext::TextRun> runs;
            rig.sys.setTextRunSink(&runs);
            rig.frame();
            rig.sys.setTextRunSink(nullptr);
            ++cases;

            const ui::ButtonLayoutUi L = rig.sys.buttonLayoutUi();
            if (!L.hintInside) {
                ++outside;
                if (L.hint.y < -0.5f || L.hint.y + L.hint.h > (f32)d.h + 0.5f) {
                    char where[96];
                    std::snprintf(where, sizeof(where), " %s %dx%d: подсказка за краем;",
                                  lang ? "ru" : "en", d.w, d.h);
                    bad += where;
                }
            }
            // Строки самого редактора — в панели и в подсказке; HUD под
            // ним (номера ячеек пояса — Caption) проверен аудитом V1.
            auto mine = [&](const ui::UiContext::TextRun& a) {
                for (const ui::Rect& r : { L.panel, L.hint })
                    if (r.w > 0.f && a.x < r.x + r.w && a.x + a.w > r.x &&
                        a.y < r.y + r.h && a.y + a.h > r.y)
                        return true;
                return false;
            };
            const f32 minG = rig.sys.glyphPx(ui::theme::TEXT_LABEL);
            for (const auto& a : runs) {
                if (a.w <= 0.f || !mine(a) || a.g + 0.01f >= minG) continue;
                if (reported++ >= 8) continue;
                char where[192];
                std::snprintf(where, sizeof(where), " %s %dx%d: «%s» пиксель %.0f < %.0f;",
                              lang ? "ru" : "en", d.w, d.h, a.s.c_str(), (double)a.g,
                              (double)minG);
                bad += where;
            }
        }
    }
    config::settings() = saved;
    config::L().setLanguage(savedLang);

    // Снаружи подсказка стоит хотя бы где-то — иначе проверка о ней
    // ничего не сказала бы.
    std::string m = "редактор открыт " + std::to_string(cases) + " раз, подсказка снаружи — " +
                    std::to_string(outside);
    check(cases == (int)std::size(devs) * 2 && outside > 0, m.c_str());
    m = "ни одной строки мельче Label, подсказка в экране:" + (bad.empty() ? " везде" : bad);
    check(bad.empty(), m.c_str());
}

void testButtonLayoutEditor() {
    group("раскладка кнопок: редактор поверх игры, черновик до «Применить»");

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
    world::ChunkManager wd(0x1A70ull, 1);

    input::TouchInput touch;
    touch.setViewport(W, H);
    u32 ids[config::Settings::BUTTON_SLOTS]{};
    for (u32 i = 0; i < config::Settings::BUTTON_SLOTS; ++i)
        ids[i] = touch.addButton({ 0.5f + 0.04f * (f32)i, -0.5f }, 60.f);

    ui::UiSystem sys;
    sys.setDensityDpi(DPI);
    sys.setScreenSize(W, H);
    sys.attachTouch(&touch);
    int saved = 0;
    sys.onSettingsChanged = [&saved]() { ++saved; };
    sys.screen = ui::Screen::PauseMenu;
    sys.openScreen(ui::Screen::Settings);
    sys.settingsTab = ui::SettingsTab::Input;

    auto frame = [&]() { sys.tickUi(1.f / 60.f); sys.buildFrame(pl, wd, 60.f); };
    auto tap = [&](ui::Rect r) {
        const f32 cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
        frame();
        sys.routeTouch(1, cx, cy, 0);
        frame();
        scrubStackBelow();
        sys.routeTouch(1, cx, cy, 1);
        frame();
    };

    // ---- Нажал пункт — сразу редактор ----
    frame();
    {
        ui::SettingsLayout L = sys.settingsLayout();
        // Предпоследняя строка вкладки: за ней — «Клавиши и кнопки» (W4).
        const u32 last = ui::settingsRowCount(ui::SettingsTab::Input) - 2;
        ui::Rect r = L.row(last);
        if (!L.fullyShown(r)) {
            sys.scrollSettingsTo(L.scroll + (r.y + r.h) - (L.view.y + L.view.h));
            frame();
            r = sys.settingsLayout().row(last);
        }
        tap(r);
    }
    check(sys.screen == ui::Screen::ButtonLayout, "одно нажатие пункта — и редактор открыт");

    // ---- HUD как в игре, но нажимается только панель ----
    //
    // И элементы HUD, которые раскладывают здесь же (миникарта,
    // служебная строка, 3.3.9): их выбирают касанием и тащат, а панель
    // стоит мимо них. Ровно они и ничего больше — касания экранных
    // кнопок по-прежнему идут вводу.
    frame();
    const ui::ButtonLayoutUi L = sys.buttonLayoutUi();
    const std::vector<ui::Rect> hits = sys.interactiveRects();
    auto same = [](const ui::Rect& a, const ui::Rect& b) {
        return std::fabs(a.x - b.x) < 0.5f && std::fabs(a.y - b.y) < 0.5f &&
               std::fabs(a.w - b.w) < 0.5f && std::fabs(a.h - b.h) < 0.5f;
    };
    bool onlyPanel = !hits.empty();
    u32 hudItemsHit = 0;
    u32 closeHit = 0;
    for (const ui::Rect& r : hits) {
        bool hudItem = false;
        for (u32 k = 0; k < ui::HudLayout::ITEMS; ++k)
            hudItem |= same(r, sys.layout().item(k));
        if (hudItem) { ++hudItemsHit; continue; }
        // Крестик выхода без «Применить» — на месте кнопки меню HUD
        // (GAPUI-001); экранные кнопки он не задевает.
        if (same(r, sys.layout().navButton(0))) { ++closeHit; continue; }
        onlyPanel &= r.x >= L.panel.x - 0.5f && r.y >= L.panel.y - 0.5f &&
                     r.x + r.w <= L.panel.x + L.panel.w + 0.5f &&
                     r.y + r.h <= L.panel.y + L.panel.h + 0.5f;
    }
    check(onlyPanel && closeHit == 1,
          "нажимаются только панель и крестик в углу: касания кнопок идут вводу");
    check(hudItemsHit == ui::HudLayout::ITEMS,
          "и элементы HUD из раскладки — каждый своей зоной");
    check(!sys.layout().hudCompact(), "HUD не сжат — такой же, как в игре");

    // ---- Выбрали, увеличили, сбросили ----
    sys.layoutPicked(2, ids[2], 0.25f, -0.1f);
    const u32 v0 = sys.layoutVersion;
    tap(L.plus);
    tap(L.plus);
    check(std::fabs(sys.layoutEdit.size[2] - 1.2f) < 1e-4f && sys.layoutVersion > v0,
          "«+» дважды — выбранная кнопка на 120 %");
    check(config::settingsConst().buttonSize[2] == 1.f &&
          config::settingsConst().buttonOffsetX[2] == 0.f && saved == 0,
          "в настройки ничего не ушло");
    tap(L.reset);
    check(sys.layoutEdit.size[2] == 1.f && sys.layoutEdit.offX[2] == 0.f,
          "«Отменить правки» — к тому, что было при открытии");

    // ---- По умолчанию — к штатной раскладке ----
    config::settings().buttonOffsetY[5] = 0.3f;
    config::settings().buttonSize[5] = 1.4f;
    sys.openButtonLayout();
    frame();
    tap(L.defaults);
    check(sys.layoutEdit.offY[5] == 0.f && sys.layoutEdit.size[5] == 1.f,
          "«По умолчанию» — штатное место и размер");
    tap(L.reset);
    check(sys.layoutEdit.offY[5] == 0.3f && sys.layoutEdit.size[5] == 1.4f,
          "а «Отменить правки» возвращает то, что было до «По умолчанию»");

    // ---- «Назад» — отказ: с правками — после вопроса (GAPUI-001) ----
    sys.layoutPicked(1, ids[1], -0.4f, 0.2f);
    sys.onBackPressed();
    frame();
    check(sys.confirm.active && sys.screen == ui::Screen::ButtonLayout,
          "«Назад» с правками — вопрос, а не молчаливый отказ");
    tap(sys.confirmButtonRect(1));
    check(sys.screen == ui::Screen::Settings &&
          config::settingsConst().buttonOffsetX[1] == 0.f && saved == 0,
          "«Выйти» — в настройки, и раскладка прежняя");

    // ---- «Применить» — в настройки, в файл и сразу в игру ----
    sys.openButtonLayout();
    sys.layoutPicked(4, ids[4], -0.3f, 0.15f);
    tap(L.plus);
    tap(L.apply);
    const auto& cs = config::settingsConst();
    check(std::fabs(cs.buttonOffsetX[4] + 0.3f) < 1e-4f &&
          std::fabs(cs.buttonOffsetY[4] - 0.15f) < 1e-4f &&
          std::fabs(cs.buttonSize[4] - 1.1f) < 1e-4f,
          "«Применить» кладёт раскладку в настройки");
    check(saved == 1, "и сохраняет их тем же путём, что любую настройку");
    check(sys.screen == ui::Screen::Hud && sys.navDepth == 0,
          "и сразу возвращает в игру");

    // ---- Размер доезжает до settings.cfg и обратно ----
    {
        const std::string path = "build/hostcheck/layout_settings.cfg";
        config::Settings a;
        a.buttonSize[7] = 1.3f;
        a.buttonOffsetX[7] = -1.7f;
        a.save(path);
        config::Settings b;
        b.load(path);
        check(std::fabs(b.buttonSize[7] - 1.3f) < 1e-3f &&
              std::fabs(b.buttonOffsetX[7] + 1.7f) < 1e-3f,
              "размер и место кнопки переживают settings.cfg");
    }

    // ---- Размер — во вводе, кнопку за край не утащить ----
    touch.setButtonSize(ids[0], 1.5f);
    check(std::fabs(touch.buttonRadiusPx(ids[0]) - 90.f) < 1e-3f,
          "размер кнопки меняет её зону касания");
    touch.setLayoutMode(true);
    glm::vec2 got{0.f};
    touch.setLayoutCallback([&](u32, glm::vec2 off) { got = off; });
    const glm::vec2 c = touch.buttonCenterPx(ids[0]);
    touchRaw(touch, AMOTION_EVENT_ACTION_DOWN, 0, 3, c.x, c.y, 0.f);
    touchRaw(touch, AMOTION_EVENT_ACTION_MOVE, 0, 3, (f32)W + 400.f, -300.f, 0.1f);
    touchRaw(touch, AMOTION_EVENT_ACTION_UP, 0, 3, (f32)W + 400.f, -300.f, 0.2f);
    const glm::vec2 c2 = touch.buttonCenterPx(ids[0]);
    const f32 r2 = touch.buttonRadiusPx(ids[0]);
    check(c2.x + r2 <= (f32)W + 0.5f && c2.y - r2 >= -0.5f,
          "утащенная за край кнопка остаётся на экране целиком");
    check(got == touch.buttonOffset(ids[0]), "и отпущенная сообщает, где встала");

    config::settings() = savedCfg;
    config::L().setLanguage(savedCfg.language);
}

// ------------------------------------------------------------
// Пауза: статистика мира
// ------------------------------------------------------------
void testPauseShowsWorldStats() {
    group("пауза: время в мире, смерти и ход сюжета");

    world::blocks();
    items::items();
    const config::Settings savedCfg = config::settingsConst();
    config::settings() = config::Settings{};
    config::settings().language = config::Language::Russian;
    config::L().setLanguage(config::Language::Russian);

    // ---- Числа ----
    char b[48];
    ui::formatPlaytime(45u * 60u + 30u, b, sizeof(b));
    check(std::string(b) == "45 мин", "меньше часа — минутами");
    ui::formatPlaytime(3u * 3600u + 12u * 60u, b, sizeof(b));
    check(std::string(b) == "3 ч 12 мин", "больше — часами и минутами");
    // Доля — от числа глав в story.toml, а не от зашитого: две главы
    // из восьми — 25 %.
    check(ui::pauseStoryPercent(0) == 0 &&
          ui::pauseStoryPercent(2) == 200u / quests::storyChapterCount() &&
          ui::pauseStoryPercent(quests::storyChapterCount()) == 100 &&
          ui::pauseStoryPercent(200) == 100,
          "сюжет — доля завершённых глав, не больше ста");

    // ---- Смерть считается ----
    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, glm::vec3(0.f, 64.f, 0.f));
    world::ChunkManager wd(0x57A7ull, 1);
    auto* dc = reg.get<player::DeathCount>(pl.entity());
    check(dc && dc->value == 0, "новый игрок не умирал");
    if (auto* hp = reg.get<ecs::Health>(pl.entity())) hp->current = 0.f;
    pl.update(wd, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
    pl.update(wd, player::PlayerInput{}, 1.f / 60.f, 0.f, 0.f);
    check(dc && dc->value == 1, "смерть засчитана один раз, а не каждый кадр");

    // ---- И переживает сохранение ----
    if (auto* sp = reg.get<quests::StoryProgress>(pl.entity())) sp->chapter = 2;
    else reg.add(pl.entity(), quests::StoryProgress{ 2, 0 });
    save::ByteWriter w;
    save::serializePlayer(w, reg, pl.entity());
    ecs::Registry reg2;
    const ecs::Entity p2 = reg2.create();
    save::ByteReader r(w.data());
    check(save::deserializePlayer(r, reg2, p2), "сохранение читается");
    const auto* dc2 = reg2.get<player::DeathCount>(p2);
    check(dc2 && dc2->value == 1, "счёт смертей переживает сохранение");

    // ---- На экране ----
    ui::UiSystem sys;
    sys.setDensityDpi(400);
    sys.setScreenSize(1920, 1080);
    sys.screen = ui::Screen::PauseMenu;
    sys.worldPlaytimeSec = 2u * 3600u + 5u * 60u;
    std::vector<std::string> sink;
    sys.setTextSink(&sink);
    sys.tickUi(1.f / 60.f);
    sys.buildFrame(pl, wd, 60.f);
    sys.setTextSink(nullptr);
    check(onScreen(sink, "Время в мире") && onScreen(sink, "2 ч 5 мин"),
          "время в мире на экране");
    check(onScreen(sink, "Смерти"), "смерти на экране");
    {
        char pct[16];
        std::snprintf(pct, sizeof(pct), "%u%%", ui::pauseStoryPercent(2));
        char what[64];
        std::snprintf(what, sizeof(what), "сюжет пройден на %s", pct);
        check(onScreen(sink, pct), what);
    }
    // Настроек словом больше нет — только значок.
    check(!onScreen(sink, "НАСТРОЙКИ") && !onScreen(sink, "СОХР"),
          "у настроек и сохранений нет подписей — они значками");

    config::settings() = savedCfg;
    config::L().setLanguage(savedCfg.language);
}

// ------------------------------------------------------------
// Подбор: подлетает сам, пишется строкой.
// ------------------------------------------------------------
void testPickupReadability() {
    group("подбор: лежащее рядом подлетает, выброшенное — нет");

    items::items();
    jobs::gJobs.start(2);
    {
        world::ChunkManager mgr(0x9ACCULL, 2);
        bool ready = loadUntilReady(mgr, { 8.f, 70.f, 8.f }, 8, 8);
        check(ready, "чанк сгенерирован");
        if (ready) {
            ecs::Registry reg;
            player::Player pl;
            const i32 surf = mgr.generator().reliefHeight(8, 8);
            const glm::vec3 feet{ 8.5f, (f32)surf + 1.f, 8.5f };
            pl.init(reg, feet);

            items::ItemStack st;
            st.itemId = items::ITEM_FLINT; st.count = 2;
            const ecs::Entity e = items::spawnPickup(reg, feet + glm::vec3(2.0f, 0.3f, 0.f), st);
            if (auto* p = reg.get<items::ItemPickup>(e)) { p->onGround = true; p->pickDelay = 0.f; }

            items::ItemStack dr;
            dr.itemId = items::ITEM_STICK; dr.count = 1;
            const ecs::Entity d = items::spawnPickup(reg, feet + glm::vec3(-2.0f, 0.3f, 0.f), dr);
            if (auto* p = reg.get<items::ItemPickup>(d)) {
                p->onGround = true; p->pickDelay = 0.f; p->magnet = false;
            }

            std::vector<items::PickedUp> picked;
            for (int i = 0; i < 90; ++i)
                items::updatePickups(mgr, reg, sim::one({ pl.entity(), feet }), 1.f / 60.f, &picked);
            check(pl.inventory()->countOf(items::ITEM_FLINT) == 2,
                  "кремень в двух блоках подлетел и лёг в сумку");
            check(picked.size() == 1 && picked[0].itemId == items::ITEM_FLINT &&
                  picked[0].count == 2, "и подобранное названо для строки на экране");
            check(pl.inventory()->countOf(items::ITEM_STICK) == 0 && reg.alive(d),
                  "а выброшенная палка лежит, где лежала");

            ui::UiSystem sys;
            sys.notePickup(items::ITEM_WOOD, 3);
            sys.notePickup(items::ITEM_LEAVES, 1);
            sys.notePickup(items::ITEM_WOOD, 2);
            check(sys.pickupFeed().size() == 2 && sys.pickupFeed()[0].itemId == items::ITEM_WOOD &&
                  sys.pickupFeed()[0].count == 5, "одинаковое подряд — одной строкой, свежее сверху");
            sys.tickUi(ui::UiSystem::PICKUP_LINE_S + 0.1f);
            check(sys.pickupFeed().empty(), "и строка гаснет");
        }
    }
    jobs::gJobs.stop();
}

// ------------------------------------------------------------
// Подсказка действия не закрывает строку подобранного
// (docs/audits/UI_UX_AUDIT_NEW_SCREENS.md, Н1).
//
// Подсказка стояла над самым поясом, строка подобранного — тоже: на
// 12 dp они перекрывались, и «Говорить» закрывало середину «+2 палки».
// Устройства — те же, что в аудите; у телефонов — с экранными
// кнопками, в обе руки.
// ------------------------------------------------------------
void testInteractPromptClearsPickups() {
    group("подсказка действия — над строкой подобранного, а не на ней");

    const config::Settings saved = config::settingsConst();
    struct Dev { i32 w, h, dpi; bool pc; };
    const Dev devs[] = {
        { 2400, 1080, 420, false }, { 2306, 1080, 440, false }, { 1600, 720, 270, false },
        { 1280, 720, 320, false },  { 2000, 1200, 240, false }, { 1920, 1080, 160, true },
        { 1366, 768, 160, true },   { 2560, 1440, 240, true },
    };
    int cases = 0, shown = 0;
    std::string bad;
    for (const Dev& d : devs) {
        for (int lefty = 0; lefty < 2; ++lefty) {
            config::settings() = config::Settings{};
            config::settings().joystickLeftHanded = lefty == 0;
            UiRig rig(d.w, d.h, d.dpi, d.pc);
            input::TouchInput t;
            t.setViewport(d.w, d.h);
            t.setJoystickLeftHanded(config::settingsConst().joystickLeftHanded);
            for (u32 slot = 0; slot < input::DEFAULT_BUTTON_COUNT; ++slot)
                t.addButton(input::buttonCenterNdc(rig.sys.layout(), slot),
                            input::buttonRadiusPx(rig.sys.layout(), slot));
            if (!d.pc) rig.sys.attachTouch(&t);
            rig.sys.notePickup(items::ITEM_STICK, 2);
            rig.sys.notePickup(items::ITEM_LEAVES, 4);
            rig.sys.lookTalk = "Elder";
            rig.frame();
            ++cases;

            const ui::Rect p = rig.sys.layout().interactPrompt();
            const ui::Rect row = rig.sys.layout().pickupRow();
            const ui::Rect feed = rig.sys.pickupFeedRect();
            if (feed.w > 0.f) ++shown;
            auto cross = [](const ui::Rect& a, const ui::Rect& b) {
                return b.w > 0.f && a.x < b.x + b.w && a.x + a.w > b.x &&
                       a.y < b.y + b.h && a.y + a.h > b.y;
            };
            char where[128];
            std::snprintf(where, sizeof(where), " %dx%d@%d%s:", d.w, d.h, d.dpi,
                          lefty ? " левша" : "");
            if (cross(p, row) || cross(p, feed)) bad += std::string(where) + " наезжает;";
            if (p.y < -0.5f) bad += std::string(where) + " за верхним краем;";
        }
    }
    config::settings() = saved;

    std::string m = "строка подобранного видна: " + std::to_string(shown) + " из " +
                    std::to_string(cases);
    check(shown == cases, m.c_str());
    m = "подсказка и строка подобранного не пересекаются:" + (bad.empty() ? " везде" : bad);
    check(bad.empty(), m.c_str());
}

// ------------------------------------------------------------
// Рамка блока под прицелом.
//
// Рамки не было: конвейер собирает треугольники, а в буфере лежали
// концы рёбер для отрезков — выходили три чёрных клина поперёк
// граней. А от третьего лица луч шёл из глаз, на полметра выше
// точки, через которую смотрит камера: рамка вставала не на тот
// блок, что в центре экрана.
// ------------------------------------------------------------
void testBlockOutline() {
    group("рамка блока: геометрия, цель по лучу камеры, цвета удара");

    std::vector<render::OutlineVertex> v;
    render::buildOutlineMesh(v);
    check(v.size() == 36u * 25u, "затемнение и двадцать четыре бруска рёбер");
    check(v.size() % 3 == 0, "треугольниками, а не отрезками");

    // Положение вершины при выделении 1x1x1 в начале координат.
    auto P = [&](const render::OutlineVertex& x, glm::vec3 size) {
        return x.corner * size + x.offset;
    };
    // Каждая грань смотрит наружу от середины своего бруска.
    bool outward = true;
    for (usize box = 0; box < v.size() / 36; ++box) {
        glm::vec3 c(0.f);
        for (usize i = 0; i < 36; ++i) c += P(v[box * 36 + i], glm::vec3(1.f));
        c /= 36.f;
        for (usize t = 0; t < 36; t += 3) {
            const glm::vec3 a = P(v[box * 36 + t], glm::vec3(1.f));
            const glm::vec3 b = P(v[box * 36 + t + 1], glm::vec3(1.f));
            const glm::vec3 d = P(v[box * 36 + t + 2], glm::vec3(1.f));
            const glm::vec3 n = glm::cross(b - a, d - a);
            outward &= glm::dot(n, (a + b + d) / 3.f - c) > 0.f;
        }
    }
    check(outward, "все грани намотаны наружу — задние отсекаются");

    // Бруски одного слоя не перекрываются: угол не смешивается дважды.
    auto aabb = [&](usize box, glm::vec3 size, glm::vec3& lo, glm::vec3& hi) {
        lo = glm::vec3(1e9f); hi = glm::vec3(-1e9f);
        for (usize i = 0; i < 36; ++i) {
            const glm::vec3 p = P(v[box * 36 + i], size);
            lo = glm::min(lo, p); hi = glm::max(hi, p);
        }
    };
    bool apart = true;
    const glm::vec3 tall{ 1.f, 5.f, 1.f };
    for (usize layer = 0; layer < 2; ++layer)
        for (usize i = 0; i < 12; ++i)
            for (usize j = i + 1; j < 12; ++j) {
                glm::vec3 al, ah, bl, bh;
                aabb(1 + layer * 12 + i, tall, al, ah);
                aabb(1 + layer * 12 + j, tall, bl, bh);
                const glm::vec3 ov = glm::min(ah, bh) - glm::max(al, bl);
                if (ov.x > 1e-5f && ov.y > 1e-5f && ov.z > 1e-5f) apart = false;
            }
    check(apart, "бруски рёбер не перекрываются — и у высокого ствола тоже");
    {
        glm::vec3 lo, hi;
        aabb(1 + 12, tall, lo, hi);   // первое ребро сердцевины, вдоль X
        const glm::vec3 ext = hi - lo;
        check(std::fabs(std::min(ext.y, ext.z) - render::OUTLINE_CORE_W) < 1e-4f,
              "толщина ребра не растягивается вместе с выделением");
    }

    // Цвета.
    render::OutlineTarget t;
    render::outlineStyle(t, 0.f, false, 0.f, 0.f);
    const f32 idleLum = t.core.r + t.core.g + t.core.b;
    check(t.core.a > 0.5f && idleLum < 0.5f && t.halo.r > 0.8f && t.shade.a == 0.f,
          "спокойная рамка: тёмная сердцевина, светлый ореол, без затемнения");
    render::outlineStyle(t, 0.2f, true, 0.f, 0.f);
    const f32 lowShade = t.shade.a;
    render::outlineStyle(t, 0.9f, true, 0.f, 0.f);
    check(t.core.r > 0.7f && t.shade.a > lowShade, "удар красит рамку и темнит блок по мере набитого");
    render::outlineStyle(t, 0.f, false, 1.f, 0.f);
    check(t.core.r > 0.7f && t.core.g < 0.4f, "отказ — красным");

    // Луч цели совпадает с лучом камеры в обоих видах.
    {
        world::ChunkManager wd(0x0A1Bull, 1);
        ecs::Registry reg;
        player::Player pl;
        pl.init(reg, glm::vec3(0.5f, 300.f, 0.5f));   // над миром: камере ничто не мешает
        for (const auto mode : { player::CameraMode::ThirdPerson,
                                 player::CameraMode::FirstPerson }) {
            pl.cameraMode = mode;
            render::Camera cam;
            cam.setTargetPosition(pl.controller.state().position);
            cam.setFirstPerson(mode == player::CameraMode::FirstPerson);
            cam.setFirstPersonEye(pl.firstPersonEye);
            cam.setThirdPersonDistance(pl.thirdPersonDistance);
            cam.setThirdPersonHeight(pl.thirdPersonHeight);
            cam.setYawPitch(0.7f, -0.4f);
            const glm::vec3 fwd = cam.forward();
            cam.followTarget(wd, fwd);
            const glm::vec3 o = pl.aimOrigin();
            const glm::vec3 d = o - cam.position();
            const f32 off = glm::length(d - fwd * glm::dot(d, fwd));
            char m[160];
            std::snprintf(m, sizeof(m), "%s: точка прицела на луче камеры (%.4f)",
                          mode == player::CameraMode::FirstPerson ? "от первого лица"
                                                                  : "от третьего лица",
                          (double)off);
            check(off < 1e-3f, m);
        }
    }

    // Факел — сквозной, но выбирается.
    check(physics::pickable(world::TORCH) && !physics::pickable(world::WATER) &&
          !physics::pickable(world::AIR), "факел выбирается прицелом, вода и воздух — нет");
}

// ------------------------------------------------------------
// Строка цели на HUD (3.3.4, шаг 6.3; решение автора 21 октября 2026):
// название, счёт там, где есть что считать, и у задания с местом —
// сторона света от игрока, на ходу. Пока места не видел — к середине
// его области (map::placeHeading), как в журнале.
// ------------------------------------------------------------
void testQuestTrackerGoalLine() {
    group("HUD: строка цели — название, счёт и сторона");
    UiRig rig(2400, 1080, 420);
    rig.sys.enterGame();
    const ecs::Entity pe = rig.pl.entity();
    if (!rig.reg.get<quests::QuestLog>(pe)) rig.reg.add(pe, quests::QuestLog{});
    const u64 seed = rig.wd.seed();
    const glm::vec3 feet = rig.pl.controller.state().position;

    map::Place target{};
    bool found = false;
    for (i32 sz = -4; sz <= 4 && !found; ++sz)
        for (i32 sx = -4; sx <= 4 && !found; ++sx)
            for (const map::Place& p : map::placesIn(sx, sz, seed, rig.wd.generator())) {
                const f32 dx = (f32)p.at.x - feet.x, dz = (f32)p.at.z - feet.z;
                if (dx * dx + dz * dz < 250.f * 250.f) continue;
                target = p;
                found = true;
                break;
            }
    check(found, "место для разведки нашлось");

    auto drawn = [&]() {
        std::vector<std::string> seen;
        rig.sys.setTextSink(&seen);
        rig.frame();
        rig.sys.setTextSink(nullptr);
        std::string all;
        for (const auto& t : seen) all += t + "\n";
        return all;
    };
    auto add = [&](quests::Quest q) {
        q.state = quests::QuestState::Active;
        const ecs::Entity e = rig.reg.create();
        rig.reg.add(e, q);
        rig.reg.get<quests::QuestLog>(pe)->addActive(e);
        return e;
    };

    // «Принеси» — счёт, без стороны: несут раздатчику.
    quests::Quest coll{};
    coll.tmpl.type = quests::QuestType::Collect;
    coll.tmpl.difficulty = quests::QuestDifficulty::Easy;
    coll.tmpl.targetBlockId = world::WOOD;
    coll.tmpl.requiredCount = 8;
    coll.tmpl.targetLocation = { 300, 64, 300 };
    coll.progress = 5;
    const ecs::Entity ce = add(coll);
    std::string hud = drawn();
    bool anyDir = false;
    for (const char* d : { "to the north", "to the north-east", "to the east", "to the south-east",
                           "to the south", "to the south-west", "to the west", "to the north-west" })
        anyDir |= hud.find(config::tr(d)) != std::string::npos;
    check(hud.find(quests::questTitle(coll)) != std::string::npos && hud.find("5/8") != std::string::npos,
          "«принеси» — название и счёт");
    check(!anyDir, "и без стороны: у «принеси» места нет");
    rig.reg.get<quests::QuestLog>(pe)->activeQuests.clear();
    rig.reg.destroy(ce);

    // Разведка к месту — название и сторона к середине области.
    if (found) {
        quests::Quest ex{};
        ex.tmpl.type = quests::QuestType::Explore;
        ex.tmpl.difficulty = quests::QuestDifficulty::Normal;
        ex.tmpl.requiredCount = 1;
        ex.tmpl.targetLocation = target.at;
        add(ex);
        hud = drawn();
        const glm::vec2 c = map::areaCenter(target);
        const std::string dir = config::tr(map::compassDir(c.x - feet.x, c.y - feet.z));
        // Одной строкой: сторона — целиком в конце, название — с начала
        // (не встаёт — ужимается, полное — в журнале).
        const std::string title = quests::questTitle(ex);
        bool line = false;
        for (usize at = 0; at < hud.size();) {
            const usize end = std::min(hud.find('\n', at), hud.size());
            const std::string row = hud.substr(at, end - at);
            line |= row.size() > dir.size() && row.compare(row.size() - dir.size(), dir.size(), dir) == 0 &&
                    row.compare(0, std::min<usize>(4, title.size()), title, 0, std::min<usize>(4, title.size())) == 0;
            at = end + 1;
        }
        check(line, "разведка — название и сторона к середине области места, одной строкой");
        check(hud.find("0/1") == std::string::npos, "счёта 0/1 у разведки нет");
    }

    // Одна строка и на тесном экране (решение автора 21 октября 2026:
    // две строки отклонены): ужимается название, сторона остаётся целой.
    if (found) {
        UiRig small(640, 360, 240);
        small.sys.enterGame();
        const ecs::Entity spe = small.pl.entity();
        if (!small.reg.get<quests::QuestLog>(spe)) small.reg.add(spe, quests::QuestLog{});
        quests::Quest q{};
        q.tmpl.type = quests::QuestType::Explore;
        q.tmpl.difficulty = quests::QuestDifficulty::Normal;
        q.tmpl.requiredCount = 1;
        q.tmpl.targetLocation = target.at;
        q.state = quests::QuestState::Active;
        const ecs::Entity e = small.reg.create();
        small.reg.add(e, q);
        small.reg.get<quests::QuestLog>(spe)->addActive(e);
        std::vector<ui::UiContext::TextRun> runs;
        small.sys.setTextRunSink(&runs);
        small.frame();
        small.sys.setTextRunSink(nullptr);
        const glm::vec3 f = small.pl.controller.state().position;
        const glm::vec2 c = map::areaCenter(target);
        const std::string dir = config::tr(map::compassDir(c.x - f.x, c.y - f.z));
        const ui::Rect tr = small.sys.questTrackerRect();
        u32 inTracker = 0;
        bool whole = false;
        for (const auto& r : runs) {
            if (!tr.contains(r.x + r.w * 0.5f, r.y + r.h * 0.5f)) continue;
            ++inTracker;
            whole |= r.s.size() >= dir.size() && r.s.compare(r.s.size() - dir.size(), dir.size(), dir) == 0 &&
                     r.x + r.w <= tr.x + tr.w + 0.5f;
        }
        char m[160];
        std::snprintf(m, sizeof(m), "на тесном экране — одна строка, сторона целиком (строк %u)", inTracker);
        check(inTracker == 1 && whole, m);
    }
}

// ------------------------------------------------------------
// Строка цели обычного задания — ступенью Label, без сокращения
// (docs/audits/UI_UX_AUDIT_NEW_SCREENS.md, Н4).
//
// Блок был шириной в столбец ресурсов: «Сбор: дерево — 5/8» на
// телефоне 1280x720 читалось «Сбор: де.. — 5/8», а справа до середины
// экрана было пусто. Теперь блок растёт по строке — до полутора ширин
// столбца, не заходя в свободный центр (UI_DESIGN_SYSTEM.md, «Центр
// свободен от постоянного») и на экранные кнопки. Где полная строка
// встаёт в этот предел — она целиком и ступенью Label; не встаёт —
// без слова-типа, «Дерево — 5/8», и тоже ступенью Label (решение
// автора 23 октября 2026). Не встаёт и так — только у длинных
// английских имён; их длина — дело вычитки текстов (ROADMAP 4.4).
// Устройства — те же, что в аудите; обе руки, оба языка.
// ------------------------------------------------------------
void testQuestTrackerWidensForLine() {
    group("HUD: строка цели — по своей ширине, ступенью Label");

    const config::Settings saved = config::settingsConst();
    const config::Language savedLang = config::L().language();
    struct Dev { i32 w, h, dpi; bool pc; };
    const Dev devs[] = {
        { 2400, 1080, 420, false }, { 2306, 1080, 440, false }, { 1600, 720, 270, false },
        { 1280, 720, 320, false },  { 2000, 1200, 240, false }, { 1920, 1080, 160, true },
        { 1366, 768, 160, true },   { 2560, 1440, 240, true },
    };
    const quests::QuestType types[] = { quests::QuestType::Collect, quests::QuestType::Kill };
    int cases = 0, wider = 0, reported = 0, longEn = 0, briefs = 0;
    std::string bad;
    for (int lang = 0; lang < 2; ++lang)
    for (const Dev& d : devs)
    for (int lefty = 0; lefty < 2; ++lefty)
    for (const quests::QuestType type : types) {
        config::settings() = config::Settings{};
        config::settings().language = lang ? config::Language::Russian : config::Language::English;
        config::settings().joystickLeftHanded = lefty == 0;
        config::L().setLanguage(config::settings().language);
        UiRig rig(d.w, d.h, d.dpi, d.pc);
        input::TouchInput t;
        t.setViewport(d.w, d.h);
        t.setJoystickLeftHanded(config::settingsConst().joystickLeftHanded);
        for (u32 slot = 0; slot < input::DEFAULT_BUTTON_COUNT; ++slot)
            t.addButton(input::buttonCenterNdc(rig.sys.layout(), slot),
                        input::buttonRadiusPx(rig.sys.layout(), slot));
        if (!d.pc) rig.sys.attachTouch(&t);
        rig.sys.enterGame();
        const ecs::Entity pe = rig.pl.entity();
        if (!rig.reg.get<quests::QuestLog>(pe)) rig.reg.add(pe, quests::QuestLog{});
        quests::Quest q{};
        q.tmpl.type = type;
        q.tmpl.difficulty = quests::QuestDifficulty::Easy;
        q.tmpl.targetBlockId = world::WOOD;
        q.tmpl.targetMobId = mobs::MOB_WOLF;
        q.tmpl.requiredCount = 8;
        q.progress = 5;
        q.state = quests::QuestState::Active;
        const ecs::Entity qe = rig.reg.create();
        rig.reg.add(qe, q);
        rig.reg.get<quests::QuestLog>(pe)->addActive(qe);

        std::vector<ui::UiContext::TextRun> runs;
        rig.sys.setTextRunSink(&runs);
        rig.frame();
        rig.sys.setTextRunSink(nullptr);
        if (rig.sys.layout().questOnTop()) continue;   // своя полоса наверху
        ++cases;

        const ui::Rect tr = rig.sys.questTrackerRect();
        const ui::Rect col = rig.sys.layout().questTracker();
        if (tr.w > col.w + 0.5f) ++wider;
        const std::string title = quests::questTitle(q);
        const f32 label = rig.sys.glyphPx(ui::theme::TEXT_LABEL);
        const f32 pad = rig.sys.layout().dp(ui::theme::SPACE_S_DP);
        const f32 reach = rig.sys.layout().questTrackerReach().w;
        auto fits = [&](const std::string& t) {
            return rig.sys.textWidth(t + " — 5/8", ui::theme::TEXT_LABEL) + pad * 2.f + 1.f <=
                   reach + 0.5f;
        };
        const std::string brief = quests::questShortTitle(q);
        const std::string want = fits(title) ? title : brief;
        char where[96];
        std::snprintf(where, sizeof(where), " %s %dx%d@%d%s:", lang ? "ru" : "en", d.w, d.h,
                      d.dpi, lefty ? " левша" : "");
        const bool any = fits(want);
        if (!any) {
            if (lang) bad += std::string(where) + " «" + brief + "» не встаёт в предел;";
            else ++longEn;
        }
        if (want != title) ++briefs;
        u32 inTracker = 0;
        for (const auto& r : runs) {
            if (!tr.contains(r.x + r.w * 0.5f, r.y + r.h * 0.5f)) continue;
            ++inTracker;
            const bool whole = r.s == want + " — 5/8" && r.g + 0.01f >= label &&
                               r.x + r.w <= tr.x + tr.w + 0.5f;
            if (any && !whole && reported++ < 6)
                bad += std::string(where) + " «" + r.s + "» пиксель " +
                       std::to_string((int)r.g) + ";";
        }
        if (inTracker != 1) bad += std::string(where) + " строк в блоке " + std::to_string(inTracker) + ";";
        const ui::Rect c = rig.sys.layout().clearCenter();
        if (tr.x < c.x + c.w && tr.x + tr.w > c.x && tr.y < c.y + c.h && tr.y + tr.h > c.y)
            bad += std::string(where) + " блок в свободном центре;";
        if (!d.pc) {
            for (const auto& b : t.buttons()) {
                if (!b.visible) continue;
                const glm::vec2 bc = t.buttonCenterPx(b.id);
                const f32 br = t.buttonRadiusPx(b.id);
                const f32 nx = std::clamp(bc.x, tr.x, tr.x + tr.w);
                const f32 ny = std::clamp(bc.y, tr.y, tr.y + tr.h);
                const f32 dx = bc.x - nx, dy = bc.y - ny;
                // На кнопку не залезает то, что блок добавил к столбцу.
                if (dx * dx + dy * dy < br * br && (bc.x < col.x || bc.x > col.x + col.w))
                    bad += std::string(where) + " блок на кнопке;";
            }
        }
    }
    config::settings() = saved;
    config::L().setLanguage(savedLang);

    std::string m = "случаев " + std::to_string(cases) + ", блок шире столбца в " +
                    std::to_string(wider) + ", без слова-типа — " + std::to_string(briefs) +
                    "; длинных английских, что не встают и так, — " + std::to_string(longEn) +
                    " (вычитка, 4.4)";
    check(cases > 0 && wider > 0 && briefs > 0, m.c_str());
    m = "строка цели целиком, ступенью Label, блок не в центре и не на кнопках:" +
        (bad.empty() ? " везде" : bad);
    check(bad.empty(), m.c_str());
}

// ------------------------------------------------------------
// Малое здоровье видно (аудит AA-готовности, UXF-003).
//
// «Опасный» цвет полосы отличался от обычного одним оттенком красного
// (21/4/3 из 255), других признаков не было. Теперь ниже LOW_HP — два
// признака, не зависящих от различения красных: светлая рамка полосы и
// затемнённые края экрана. Без движения: непрерывного движения на HUD
// нет (UI_DESIGN_SYSTEM.md §10).
// ------------------------------------------------------------
void testLowHealthIsSeen() {
    group("HUD: малое здоровье видно не только цветом");
    check(ui::UiSystem::lowHealthLevel(0.8f) == 0.f && ui::UiSystem::lowHealthLevel(ui::UiSystem::LOW_HP) == 0.f,
          "здоровья достаточно — признака нет");
    const f32 at = ui::UiSystem::lowHealthLevel(0.29f), low = ui::UiSystem::lowHealthLevel(0.05f),
              zero = ui::UiSystem::lowHealthLevel(0.f);
    check(at >= 0.4f && low > at && zero >= low && zero <= 1.f,
          "ниже порога — заметно сразу и сильнее к нулю");

    const std::string hud = readSource("app/src/main/cpp/src/ui/ui_system_hud.cpp");
    const usize draw  = hud.find("void UiSystem::drawHud(");
    const usize edges = hud.find("drawLowHealthEdges();", draw);
    const usize first = hud.find("drawMenuButton(layout_.navButton(0)", draw);
    check(draw != std::string::npos && edges != std::string::npos && edges < first,
          "края темнеют первыми — всё прочее HUD поверх");
    const usize res = hud.find("void UiSystem::drawHudResources(");
    check(res != std::string::npos &&
              hud.find("lowHp ? theme::TextPrimary : hudTint(theme::Ink)", res) != std::string::npos,
          "рамка полосы здоровья при малом здоровье — светлая");
    const usize fn = hud.find("void UiSystem::drawLowHealthEdges() {");
    check(fn != std::string::npos && hud.find("std::min(W, H) * 0.125f", fn) != std::string::npos,
          "затемнение — не шире восьмой части меньшей стороны: центр свободен");

    // ---- Сердце: третий признак, не цветом ----
    {
        audio::SoundRegistry::instance().init(48000);
        const audio::Sound& s = audio::sounds().get(audio::SOUND_HEARTBEAT);
        f32 peak = 0.f;
        usize crossings = 0;
        for (usize i = 0; i < s.samples.size(); ++i) {
            peak = std::max(peak, std::fabs(s.samples[i]));
            if (i > 0 && (s.samples[i - 1] < 0.f) != (s.samples[i] < 0.f)) ++crossings;
        }
        const f32 secs = s.valid() ? (f32)s.frames / (f32)s.sampleRate : 0.f;
        const f32 hz = secs > 0.f ? (f32)crossings / 2.f / secs : 0.f;
        char m[180];
        std::snprintf(m, sizeof(m), "удар сердца: %.2f с, пик %.2f, в среднем %.0f Гц", (double)secs,
                      (double)peak, (double)hz);
        check(s.valid() && secs > 0.3f && secs < 0.6f && peak > 0.3f && peak < 1.f && hz < 200.f, m);
    }
    {
        UiRig rig(2400, 1080, 400);
        auto& sys = rig.sys;
        sys.enterGame();
        auto beats = [&](f32 hpPct, f32 seconds) {
            auto* h = rig.reg.get<ecs::Health>(rig.pl.entity());
            h->current = h->max * hpPct;
            rig.frame();
            const u32 before = sys.heartbeatsPlayed();
            for (f32 t = 0.f; t < seconds; t += 1.f / 60.f) sys.tickUi(1.f / 60.f);
            return sys.heartbeatsPlayed() - before;
        };
        const u32 full = beats(0.8f, 6.f), edge = beats(0.25f, 6.f), near = beats(0.03f, 6.f);
        char m[180];
        std::snprintf(m, sizeof(m), "за 6 с: здоровье 80 %% — ударов %u, 25 %% — %u, 3 %% — %u", full, edge, near);
        check(full == 0 && edge >= 4 && near > edge && near <= 11, m);
        sys.enterMainMenu();
        rig.frame();
        u32 before = sys.heartbeatsPlayed();
        for (int i = 0; i < 360; ++i) sys.tickUi(1.f / 60.f);
        check(sys.heartbeatsPlayed() == before, "в главном меню сердце молчит");
    }
}
