/**
 * @file uishot.cpp
 * @brief Снимок интерфейса: треугольники UiSystem → PNG, без Vulkan.
 *
 * Зачем это есть. Интерфейс — единственная часть игры, которую
 * проверки щупают насквозь: раскладку, пересечения, обработчики,
 * касания, цвета. И при этом его ни разу никто не ВИДЕЛ. Три
 * итерации подряд кончались записью «глазами не проверено ничего»,
 * а последние две только интерфейс и трогали.
 *
 * Vulkan для этого не нужен вовсе. `UiSystem::buildFrame` собирает
 * кадр целиком на процессоре и отдаёт список треугольников; шрифт и
 * рамки лежат в атласе, который строится в памяти. Значит, всё, чего
 * не хватало, — это сотня строк растеризатора и уже написанный
 * кодировщик PNG.
 */
#include "map/known_map.h"
#include "ui/ui_system.h"
#include "ui/ui_atlas.h"
#include "ui/game_atlas.h"
#include "ui/control_icons.h"
#include "input/touch.h"
#include "input/touch_layout.h"
#include "render/iso_png.h"
#include "player/player.h"
#include "world/chunk_manager.h"
#include "world/block_types.h"
#include "content/content.h"
#include "platform/dir_assets.h"
#include "items/item_def.h"
#include "mobs/mob_def.h"
#include "combat/weapon.h"
#include "combat/hurt_marks.h"
#include "quests/quest.h"
#include "quests/quest_def.h"
#include "progression/skill_tree.h"
#include "progression/abilities.h"
#include "controls/desktop_controls.h"
#include "npc/dialogue.h"
#include "ecs/registry.h"
#include "books/book.h"
#include "config/settings.h"
#include "config/localization.h"
#include "present/script.h"
#include "core/crashlog.h"
#include "core/log_ring.h"
#include "debug/debug_report.h"
#include "debug/game_metrics.h"
#include "ecs/components.h"
#include "npc/npc_def.h"
#include "settlement/settlement.h"
#include "trade/trade.h"
#include <array>

#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <algorithm>

namespace {

/// Холст RGBA8. Альфа нужна на время смешивания, наружу уходит RGB.
struct Canvas {
    u32 w = 0, h = 0;
    std::vector<u8> px;

    void reset(u32 W, u32 H, u32 rgb) {
        w = W; h = H;
        px.assign((usize)w * h * 4, 0);
        for (usize i = 0; i < (usize)w * h; ++i) {
            px[i * 4 + 0] = (u8)((rgb >> 16) & 0xFF);
            px[i * 4 + 1] = (u8)((rgb >>  8) & 0xFF);
            px[i * 4 + 2] = (u8)( rgb        & 0xFF);
            px[i * 4 + 3] = 255;
        }
    }

    void blend(u32 x, u32 y, f32 r, f32 g, f32 b, f32 a) {
        if (x >= w || y >= h || a <= 0.f) return;
        u8* p = &px[((usize)y * w + x) * 4];
        p[0] = (u8)std::min(255.f, r * a + (f32)p[0] * (1.f - a));
        p[1] = (u8)std::min(255.f, g * a + (f32)p[1] * (1.f - a));
        p[2] = (u8)std::min(255.f, b * a + (f32)p[2] * (1.f - a));
    }

    std::vector<u8> rgb() const {
        std::vector<u8> out((usize)w * h * 3);
        for (usize i = 0; i < (usize)w * h; ++i) {
            out[i * 3 + 0] = px[i * 4 + 0];
            out[i * 3 + 1] = px[i * 4 + 1];
            out[i * 3 + 2] = px[i * 4 + 2];
        }
        return out;
    }
};

/// Выборка из атласа — ближайший тексель, как и на видеокарте при
/// VK_FILTER_NEAREST.
///
/// Правило про отрицательную UV взято из `shaders/ui.frag` дословно:
/// «vUv.x < 0 значит без текстуры, сплошная заливка». Разойтись с
/// ним нельзя — снимок тогда показывал бы не то, что видит игрок.
/// Первый же прогон это и доказал: без этой ветки заливки исчезли
/// все до одной, а буквы остались.
struct Atlas {
    ui::UiAtlasData d = ui::buildUiAtlas();

    void sample(f32 u, f32 v, f32 out[4]) const {
        if (u < 0.f) {
            out[0] = out[1] = out[2] = 255.f;
            out[3] = 1.f;
            return;
        }
        const i32 x = std::clamp((i32)(u * (f32)d.width),  0, (i32)d.width  - 1);
        const i32 y = std::clamp((i32)(v * (f32)d.height), 0, (i32)d.height - 1);
        const u8* p = &d.pixels[((usize)y * d.width + x) * 4];
        out[0] = (f32)p[0]; out[1] = (f32)p[1];
        out[2] = (f32)p[2]; out[3] = (f32)p[3] / 255.f;
    }
};

/// Вершина интерфейса приходит в координатах ОТСЕЧЕНИЯ, а не в
/// точках экрана: -1..1 по обеим осям, Y вниз. Это ровно то, что
/// ждёт видеокарта, и ровно то, обо что спотыкается всякий, кто
/// решит, будто там пиксели.
struct Screen {
    f32 w = 0.f, h = 0.f;
    glm::vec2 px(glm::vec2 clip) const {
        return { (clip.x * 0.5f + 0.5f) * w, (clip.y * 0.5f + 0.5f) * h };
    }
};

/// Треугольник по барицентрическим координатам.
///
/// Общий растеризатор, а не «заливка прямоугольника»: интерфейс
/// отдаёт треугольники, и складывать их обратно в прямоугольники
/// значило бы проверять свою догадку о том, что он рисует, вместо
/// того, что он рисует на самом деле.
/// Картинка снаружи (атлас превью миров, фон под меню): RGB8.
struct Image {
    u32 w = 0, h = 0;
    std::vector<u8> rgb;
    bool empty() const { return w == 0 || h == 0; }

    void sample(f32 u, f32 v, f32 out[4]) const {
        const i32 x = std::clamp((i32)(u * (f32)w), 0, (i32)w - 1);
        const i32 y = std::clamp((i32)(v * (f32)h), 0, (i32)h - 1);
        const u8* p = &rgb[((usize)y * w + x) * 3];
        out[0] = (f32)p[0]; out[1] = (f32)p[1]; out[2] = (f32)p[2];
        out[3] = 1.f;
    }
};

/// Чем красить треугольник: атласом интерфейса или картинкой гнезда.
struct Sampler {
    const Atlas* atlas = nullptr;
    const Image* image = nullptr;
    void operator()(f32 u, f32 v, f32 out[4]) const {
        if (image && !image->empty()) image->sample(u, v, out);
        else atlas->sample(u, v, out);
    }
};

void triangle(Canvas& c, const Sampler& at, const Screen& sc,
              const ui::UiVertex& av, const ui::UiVertex& bv,
              const ui::UiVertex& cv)
{
    struct P { glm::vec2 pos; };
    const P a{ sc.px(av.pos) }, b{ sc.px(bv.pos) }, cc{ sc.px(cv.pos) };

    const f32 minX = std::floor(std::min({ a.pos.x, b.pos.x, cc.pos.x }));
    const f32 maxX = std::ceil (std::max({ a.pos.x, b.pos.x, cc.pos.x }));
    const f32 minY = std::floor(std::min({ a.pos.y, b.pos.y, cc.pos.y }));
    const f32 maxY = std::ceil (std::max({ a.pos.y, b.pos.y, cc.pos.y }));

    const f32 area = (b.pos.x - a.pos.x) * (cc.pos.y - a.pos.y) -
                     (b.pos.y - a.pos.y) * (cc.pos.x - a.pos.x);
    if (std::fabs(area) < 1e-6f) return;

    for (i32 y = (i32)minY; y <= (i32)maxY; ++y) {
        for (i32 x = (i32)minX; x <= (i32)maxX; ++x) {
            const f32 px = (f32)x + 0.5f, py = (f32)y + 0.5f;
            f32 w0 = ((b.pos.x - a.pos.x) * (py - a.pos.y) -
                      (b.pos.y - a.pos.y) * (px - a.pos.x)) / area;
            f32 w1 = ((cc.pos.x - b.pos.x) * (py - b.pos.y) -
                      (cc.pos.y - b.pos.y) * (px - b.pos.x)) / area;
            f32 w2 = 1.f - w0 - w1;
            // w0 — вес вершины cc, w1 — вершины a, w2 — вершины b.
            if (w0 < 0.f || w1 < 0.f || w2 < 0.f) continue;

            const f32 u = av.uv.x * w1 + bv.uv.x * w2 + cv.uv.x * w0;
            const f32 v = av.uv.y * w1 + bv.uv.y * w2 + cv.uv.y * w0;
            f32 tex[4];
            at(u, v, tex);

            const f32 vr = (f32)av.r * w1 + (f32)bv.r * w2 + (f32)cv.r * w0;
            const f32 vg = (f32)av.g * w1 + (f32)bv.g * w2 + (f32)cv.g * w0;
            const f32 vb = (f32)av.b * w1 + (f32)bv.b * w2 + (f32)cv.b * w0;
            const f32 va = ((f32)av.a * w1 + (f32)bv.a * w2 + (f32)cv.a * w0) / 255.f;

            c.blend((u32)x, (u32)y,
                    vr * tex[0] / 255.f, vg * tex[1] / 255.f, vb * tex[2] / 255.f,
                    va * tex[3]);
        }
    }
}

struct Opts {
    i32 w = 1920, h = 1080, dpi = 420;
    /// Масштаб интерфейса игрока (настройка uiScale, 0.85..1.30).
    f32 uiScale = 1.f;
    bool mirror = false;
    bool desktop = false;   ///< --pc: монитор (Services::desktop)
    bool mouse = false;     ///< --mouse: играют не пальцем — круглых кнопок нет
    bool pad = false;       ///< --pad: играют геймпадом — кнопок нет, крестовина в подсказках
    /// --abilities <маска>: какие способности получены
    /// (progression::Ability), в руке — ничего; кнопки — как в игре
    /// (controls::padSlotNeeded). -1 — все кнопки, как прежде.
    i32  abilities = -1;
    i32  hint = -1;         ///< --hint N: одноразовая подсказка кнопки N (И19)
    /// Какой экран снимать. HUD — по умолчанию; журнал заданий —
    /// потому что он обещает игроку награду, и обещание надо
    /// прочитать глазами, а не поверить коду на слово.
    ui::Screen screen = ui::Screen::Hud;
    int questCount = 1;          ///< сколько заданий положить в журнал
    int hurts = 0;               ///< сколько отметок урона показать
    /// Значки состояний на HUD: огонь, замедление («клей»), оглушение,
    /// яд — `--status fire,glue,stun,poison` (любые из них).
    std::string status;
    bool items = false;           ///< сумка с одним предметом каждого вида
    std::string give;             ///< --give ключ,ключ: эти предметы — в сумку с первой ячейки
    /// Поношенные вещи: у инструментов и оружия износ от нуля до
    /// поломки — видно полосу прочности во всех её цветах.
    bool worn = false;
    /// Надетая экипировка и выбранная кираса в сумке: видно ячейки
    /// брони и строку того, что вещь даёт.
    bool armor = false;
    /// Выбранная ячейка сумки (номер слота, -1 — как задано выше):
    /// карточка предмета у неё.
    i32  select = -1;
    i32  quest = -1;    ///< --quest N: выбранное задание в журнале
    /// Удар по блоку: набитая доля, 0 — не бьют. Показывает полосу
    /// под прицелом.
    f32  mining = 0.f;
    /// Доля здоровья героя, 0..1; отрицательная — полное (малое здоровье,
    /// UXF-003).
    f32  hp = -1.f;
    /// Строки подобранного под столбцом ресурсов.
    bool pickups = false;
    /// Книга рецептов на полке: значок в паузе и в заголовке ремесла.
    bool shelf = false;
    /// Карта участника для миникарты (3.3.9): пробная земля и места.
    bool knownMap = false;
    /// Свои метки на этой карте (3.3.11): три рядом и одна далеко (на
    /// ободе миникарты); markerMode — кнопка «Метки» нажата; markerEdit —
    /// касание первой метки (редактор), markerNew — пустого места
    /// (новая метка, с клавиатурой игры).
    bool markers = false, markerMode = false, markerEdit = false, markerNew = false;
    /// Метка карты, по которой коснуться после первого кадра; details —
    /// дважды: описание, а не подпись.
    i32  pick = -1;
    bool details = false;
    /// Окно подтверждения поверх экрана (GAPUI-002): зачарование —
    /// рецептом --select (по умолчанию первым), сумка — выбросить вещь из
    /// выбранной ячейки, пауза и главное меню — выход из игры.
    bool ask = false;
    /// Карта крупно: щелчков колеса к середине (от себя — ближе) и
    /// перетаскивание мышью на (dragX, dragY) точек — после первого кадра.
    f32  wheel = 0.f;
    f32  dragX = 0.f, dragY = 0.f;
    bool villagerShop = false;    ///< --villager: прилавок селянина из его личного запаса (3.2.9)
    /// Разворот открытой книги (--screen book), с нуля.
    i32  spread = 0;
    /// --book recipes|guide: какая книга открыта на экране книги и
    /// стоит на полке паузы с --shelf (по умолчанию — книга рецептов).
    books::BookId book = books::BOOK_RECIPES;
    /// Станок рядом — для экрана ремесла (0 — на ходу).
    int  station = 0;
    /// Житель под прицелом: подсказка «Говорить» с этим именем.
    std::string talk;
    /// Прокрутка списка ремесла, в пикселях: строка на полпути
    /// показывает, как список обрезается сверху и снизу.
    f32  scroll = 0.f;
    bool target = false;          ///< показать полосу цели
    f32  targetFill = 0.42f;
    /// Экран загрузки вместо экрана игры: сколько этапов готово
    /// (--boot N; по умолчанию два — графика и мир, идут шейдеры) и
    /// есть ли что продолжать (--boot-save).
    bool loading = false;
    int  bootDone = 2;
    bool bootSave = false;
    f32  targetGhost = 0.63f;
    u8   targetPhases = 1;
    const char* targetName = "Stone Warden";
    u32  background = 0x5A6A78u;  ///< «серый день»: не белое и не чёрное
    /// Вырез камеры (--cutout L,T,R,B, пиксели): безопасная область
    /// интерфейса, как её шлёт Android (EngineActivity.nativeSafeInsets).
    /// На снимке полосы выреза затемнены — видно, что под ними нет HUD.
    i32  cutout[4] = { 0, 0, 0, 0 };
    std::string out = "build/uishot/hud.png";
    /// Картинка во весь экран под интерфейсом: кадр мира из
    /// tools/vkcheck — главное меню без него не на что смотреть.
    std::string under;
    /// Превью мира для карточек на экране миров (PNG из isocheck).
    std::string preview;
    /// Экран изометрии после сохранения (--screen iso): путь готового
    /// снимка, как его печатает экран (GAP-UI §7.3: путь на телефоне —
    /// сотня знаков). Пусто — снимка ещё нет.
    std::string isoSaved;
    /// Снимок в оттенках серого (по светлоте, Rec. 709): различимы ли
    /// виды строк журнала, метки и признаки без цвета (UXF-005, §7.8).
    bool gray = false;
    /// Кадр смерти (UXF-002): тело мёртвое, причина — `wolf` (убит
    /// волком), `fall`, `drown`, `fire`; с ценой и возвращением к меже.
    std::string dead;
    /// Знак полной сумки у её кнопки (UXF-009).
    bool bagFull = false;
    /// Житель под прицелом не станет говорить (UXF-008): его имя.
    std::string talkRefused;
    /// Отношение всех фракций к герою, очки (UXF-008): −600 —
    /// «Враждебны», −300 — «Недоверчивы». 0 — как есть.
    i32 relation = 0;
    /// Вкладка настроек: 0 управление … 4 графика.
    int settingsTab = 0;
    /// Меню с геймпада (--nav pad) или клавишами (--nav keys): фокус на
    /// главном месте и полоса подсказок внизу (К5, W6). Пусто — касание.
    std::string nav;
    /// Новый мир: экранная клавиатура на экране (--keyboard 0 — спрятана,
    /// как игра открывает экран).
    bool keyboard = true;
    /// Окно отладки: во сколько раз выдуманный кадр тяжелее обычного
    /// (--load 1.6) — так снимаются все ступени общей оценки.
    f32 debugLoad = 1.f;
    /// Вкладка «Графика»: сколько ступеней автонастройка держит
    /// снятыми (--tune 3) — плашка оценки показывает это.
    int tuneDepth = 0;
    /// HUD: уведомление автонастройки (--tune-notice 1 — «упрощена»,
    /// -1 — «улучшена»).
    int tuneNotice = 0;
    /// Журнал событий (3.3.5): столько строк трёх видов по очереди.
    int journal = 0;
    /// Вкладка «Графика»: тяжёлая нагрузка (--heavy 1 — разрешена,
    /// строки под кнопкой видны; 2 — выключена, открыт вопрос
    /// подтверждения, как после касания кнопки).
    int heavy = 0;
    /// Вкладка «Графика»: пресет «Максимум» (ROADMAP 3.5.1): 1 — выбран,
    /// 2 — открыто предупреждение, как после касания пресета на High.
    int maximum = 0;
    /// Презентация: какой кадр ролика и через сколько секунд от его
    /// начала (текст уже проявился). Отрицательная доля загрузки —
    /// ролик идёт; 0..1 — мир ещё строится.
    int   presentShot = 3;
    float presentAt = 3.f;
    float presentLoading = -1.f;
    bool  presentPicker = false;   ///< открыт выбор этапа
};

} // namespace

/// Окно отладки для снимка: снимок сборщика, память и состояние игры —
/// выдуманные, но той же формы, что даёт игра на телефоне; журнал — из
/// нескольких строк всех уровней.
static void fillDebugSample(ui::UiSystem& sys, int tab, f32 load) {
    dbg::Collector c;
    const f32 L = std::max(load, 0.1f);
    for (int i = 0; i < 60; ++i) {
        const f64 t = 0.01 + i * 0.016;
        c.addAt(dbg::FrameMs, (14.f + (i % 7) * 0.6f) * L * (i == 31 ? 1.4f : 1.f), t);
        c.addAt(dbg::UpdateMs, (2.1f + (i % 3) * 0.2f) * L, t);
        c.addAt(dbg::PrepareMs, 1.3f, t);
        c.addAt(dbg::WaitMs, 3.f + (i % 5) * 0.4f, t);
        c.addAt(dbg::RecordMs, 4.6f, t);
        c.addAt(dbg::UiMs, 0.9f, t);
        c.addAt(dbg::SubmitMs, 2.2f + (i % 4) * 0.3f, t);
        c.addAt(dbg::PaceMs, 0.f, t);
        c.addAt(dbg::GpuMs, (11.6f + (i % 6) * 0.3f) * L, t);
        c.addAt(dbg::DrawCalls, 212.f, t);
        c.addAt(dbg::TicksPerFrame, 1.f, t);
        c.addAt(dbg::StreamMs, 0.4f, t);
        c.addAt(dbg::SimTickMs, 1.2f, t);
        c.addAt(dbg::SimPlayerMs, 0.3f, t);
        c.addAt(dbg::SimMobsMs, 0.4f, t);
        c.addAt(dbg::SimNpcsMs, 0.3f, t);
    }
    for (int i = 0; i < 6; ++i) {
        c.addAt(dbg::ChunkGenMs, 18.f + i * 2.f, 0.1 + i * 0.1);
        c.addAt(dbg::ChunkMeshMs, 4.f + i, 0.1 + i * 0.1);
        c.addAt(dbg::ChunkLoadLatencyMs, (420.f + i * 30.f) * L, 0.1 + i * 0.1);
        c.addAt(dbg::GenTerrainMs, 6.f + i, 0.1 + i * 0.1);
        c.addAt(dbg::GenFloraMs, 3.f, 0.1 + i * 0.1);
    }
    c.addAt(dbg::JobQueue, 14.f, 0.99);
    c.addAt(dbg::JobsPerSec, 63.f, 0.99);
    c.addAt(dbg::JobBusyPct, 41.f, 0.99);
    c.addAt(dbg::PresentFps, std::min(60.f, 60.f / L), 0.99);
    c.addAt(dbg::HydroTileMs, 38.f, 0.5);
    c.tick(1.0);

    platform::SystemSampler::Sample sm;
    sm.at = 1.0;
    sm.mem.totalBytes = 7ll << 30;
    sm.mem.availBytes = (2ll << 30) + (800ll << 20);
    sm.mem.thresholdBytes = 512ll << 20;
    sm.mem.lowMemory = 0;
    sm.mem.availSource = "ActivityManager";
    sm.mem.pssBytes = 182ll << 20;
    sm.mem.rssBytes = 240ll << 20;
    sm.mem.peakRssBytes = 260ll << 20;
    sm.mem.nativeHeapBytes = 96ll << 20;
    sm.mem.javaHeapBytes = 6ll << 20;
    sm.processCpuPct = 23.f;
    sm.processCores = 1.8f;
    sm.sampleMs = 3.1f;

    dbg::GameState g;
    g.build = "1a2b3c4";
    g.buildType = "debug";
    g.gpu = "Adreno (TM) 710";
    g.api = "Vulkan 1.3.264";
    g.present = "FIFO";
    g.swapImages = 3;
    g.workers = 3;
    g.device.model = "Xiaomi 23129RAA4G";
    g.device.os = "Android 15 (API 35)";
    g.device.cpuCount = 8;
    g.presentedFps = std::min(60.f, 60.f / L);
    g.targetFps = 60.f;
    g.gpuTiming = true;
    g.drawnChunks = 96; g.consideredChunks = 180; g.culledChunks = 84;
    g.drawnVertices = 412000; g.drawnIndices = 618000;
    g.mobInstances = 6; g.npcInstances = 9; g.itemInstances = 3;
    g.uiVertices = 5200;
    g.sceneW = 1960; g.sceneH = 918; g.screenW = 2306; g.screenH = 1080; g.scalePct = 85;
    g.samples = 1; g.shadowCascades = 2; g.lights = 4;
    g.preset = "auto/medium";
    g.viewDistance = 6;
    g.inWorld = true;
    g.posX = 112.4f; g.posY = 71.f; g.posZ = -38.6f;
    g.chunkX = 3; g.chunkY = 2; g.chunkZ = -2;
    g.seed = 123456789;
    g.biome = "Forest";
    g.timeOfDay = 0.42f; g.day = 3;
    g.sky = "cloudy"; g.precip = 0.f;
    g.tickHz = 60.f;
    g.loadedChunks = 312; g.generatedChunks = 300;
    g.queueGenerating = 8; g.queueMeshing = 4; g.readyMeshes = 1;
    g.worldBytes = 312ll * 64 * 1024; g.worldBudget = 160ll << 20;
    g.entities = 214; g.mobs = 11; g.npcs = 14; g.items = 5;
    g.level = 4; g.hp = 72.f; g.hpMax = 110.f; g.stamina = 40.f; g.staminaMax = 60.f;
    g.mana = 20.f; g.manaMax = 30.f; g.resonance = 35.f; g.resonanceMax = 100.f;
    g.weapon = "id 3, wear 12";
    g.quest = "First steps";
    g.saveSlot = 0;

    const dbg::Inputs in{ c.snapshot(), sm, g, 1.0 };
    std::array<dbg::Page, dbg::TAB_COUNT> pages{};
    for (u32 i = 0; i < dbg::TAB_COUNT; ++i) pages[i] = dbg::buildPage((dbg::Tab)i, in);
    sys.setDebugReport(dbg::buildHeader(in), dbg::perfScore(in), std::move(pages));
    // Та же оценка — плашке вкладки «Графика».
    sys.setPerfScore(dbg::perfScore(in));
    sys.setDebugTab((dbg::Tab)std::clamp(tab, 0, (int)dbg::TAB_COUNT - 1));

    crash::setEnabled(true);
    auto push = [](char lv, f64 t, const char* s) {
        crash::recentLog().push(lv, t, 0, s, std::strlen(s));
    };
    push('S', 0.02, "--- этап: старт планировщика задач");
    push('I', 0.30, "JobSystem: старт с 3 воркерами");
    push('I', 1.10, "кадры: показано 60 (60.0/с), показ: FIFO | чанки: загружено 312, нарисовано 96");
    push('W', 2.40, "память мира: 170 МБ при потолке 160 МБ — выгружаем 12 дальних чанков");
    push('D', 2.41, "чанк (3,2,-2): меш 5.1 мс");
    push('E', 3.05, "Load: не найден saves/p0_s1/manifest.vxm");
}

int main(int argc, char** argv) {
    // Содержимое игры — до первого мира; файлы контента — из исходников.
    const platform::DirAssets gameData({ "app/src/main/data" });
    if (!content::registerAll(gameData)) return 1;
    Opts o;
    for (int i = 1; i < argc; ++i) {
        const std::string k = argv[i];
        auto next = [&]() { return (i + 1 < argc) ? argv[++i] : ""; };
        if      (k == "--w")      o.w = std::atoi(next());
        else if (k == "--h")      o.h = std::atoi(next());
        else if (k == "--dpi")    o.dpi = std::atoi(next());
        else if (k == "--ui-scale") o.uiScale = (f32)std::atof(next());
        else if (k == "--mirror") o.mirror = true;
        else if (k == "--pc")     o.desktop = true;
        else if (k == "--mouse")  o.mouse = true;
        else if (k == "--pad")    o.pad = true;
        else if (k == "--abilities") o.abilities = std::atoi(next());
        else if (k == "--hint")   o.hint = std::atoi(next());
        else if (k == "--quests") o.questCount = std::atoi(next());
        else if (k == "--lang") {
            const std::string v = next();
            config::settings().language = (v == "ru") ? config::Language::Russian
                                                      : config::Language::English;
            config::L().setLanguage(config::settings().language);
        }
        else if (k == "--hurts")  o.hurts = std::atoi(next());
        else if (k == "--status") o.status = next();
        else if (k == "--screen") {
            const std::string v = next();
            if      (v == "hud")        o.screen = ui::Screen::Hud;
            else if (v == "quests")     o.screen = ui::Screen::QuestLog;
            else if (v == "pause")      o.screen = ui::Screen::PauseMenu;
            else if (v == "inventory")  o.screen = ui::Screen::Inventory;
            else if (v == "settings")   o.screen = ui::Screen::Settings;
            else if (v == "skills")     o.screen = ui::Screen::SkillTree;
            else if (v == "attributes") o.screen = ui::Screen::Attributes;
            else if (v == "reputation") o.screen = ui::Screen::Reputation;
            else if (v == "saveload")   o.screen = ui::Screen::SaveLoad;
            else if (v == "crafting")   o.screen = ui::Screen::Crafting;
            else if (v == "trade")      o.screen = ui::Screen::Trade;
            else if (v == "enchant")    o.screen = ui::Screen::Enchant;
            else if (v == "worlds")     o.screen = ui::Screen::Worlds;
            else if (v == "newworld")   o.screen = ui::Screen::NewWorld;
            else if (v == "iso")        o.screen = ui::Screen::IsoSnapshot;
            else if (v == "dialogue")   o.screen = ui::Screen::Dialogue;
            else if (v == "mainmenu")   o.screen = ui::Screen::MainMenu;
            else if (v == "layout")     o.screen = ui::Screen::ButtonLayout;
            else if (v == "presentation") o.screen = ui::Screen::Presentation;
            else if (v == "genlayers")  o.screen = ui::Screen::GenLayers;
            else if (v == "legal")      o.screen = ui::Screen::Legal;
            else if (v == "binds")      o.screen = ui::Screen::InputBinds;
            else if (v == "debug")      o.screen = ui::Screen::Debug;
            else if (v == "book")       o.screen = ui::Screen::Book;
            else if (v == "shelf")      o.screen = ui::Screen::Bookshelf;
            else if (v == "map")        o.screen = ui::Screen::Map;
            else if (v == "events")     o.screen = ui::Screen::EventLog;
            else if (v == "loading")    o.loading = true;
            else { std::printf("uishot: неизвестный экран «%s»\n", v.c_str()); return 1; }
        }
        else if (k == "--boot")   o.bootDone = std::atoi(next());
        else if (k == "--boot-save") o.bootSave = true;
        else if (k == "--target") o.target = true;
        else if (k == "--items")  o.items = true;
        else if (k == "--give")   o.give = next();
        else if (k == "--worn")   o.worn = true;
        else if (k == "--armor")  o.armor = true;
        else if (k == "--select") o.select = std::atoi(next());
        else if (k == "--quest")  o.quest = std::atoi(next());
        else if (k == "--mining") o.mining = (f32)std::atof(next());
        else if (k == "--hp")     o.hp = (f32)std::atof(next());
        else if (k == "--pickups") o.pickups = true;
        else if (k == "--shelf")  o.shelf = true;
        else if (k == "--map")    o.knownMap = true;
        else if (k == "--markers")     { o.knownMap = true; o.markers = true; }
        else if (k == "--marker-mode") { o.markerMode = true; }
        else if (k == "--marker-edit") { o.markerMode = true; o.markerEdit = true; }
        else if (k == "--marker-new")  { o.markerMode = true; o.markerNew = true; }
        else if (k == "--pick")   o.pick = std::atoi(next());
        else if (k == "--details") o.details = true;
        else if (k == "--ask")     o.ask = true;
        else if (k == "--wheel")  o.wheel = (f32)std::atof(next());
        else if (k == "--drag")   { o.dragX = (f32)std::atof(next()); o.dragY = (f32)std::atof(next()); }
        else if (k == "--villager") o.villagerShop = true;
        else if (k == "--spread") o.spread = std::atoi(next());
        else if (k == "--book") {
            const std::string v = next();
            if      (v == "recipes") o.book = books::BOOK_RECIPES;
            else if (v == "guide")   o.book = books::BOOK_GUIDE;
            else { std::printf("uishot: неизвестная книга «%s»\n", v.c_str()); return 1; }
        }
        else if (k == "--station") o.station = std::atoi(next());
        else if (k == "--talk")   o.talk = next();
        else if (k == "--scroll") o.scroll = (f32)std::atof(next());
        else if (k == "--fill")   o.targetFill = (f32)std::atof(next());
        else if (k == "--ghost")  o.targetGhost = (f32)std::atof(next());
        else if (k == "--phases") o.targetPhases = (u8)std::atoi(next());
        else if (k == "--name")   o.targetName = next();
        else if (k == "--bg")     o.background = (u32)std::strtoul(next(), nullptr, 16);
        else if (k == "--cutout") std::sscanf(next(), "%d,%d,%d,%d",
                                              &o.cutout[0], &o.cutout[1], &o.cutout[2], &o.cutout[3]);
        else if (k == "--out")    o.out = next();
        else if (k == "--under")  o.under = next();
        else if (k == "--preview") o.preview = next();
        else if (k == "--iso-saved") o.isoSaved = next();
        else if (k == "--gray")   o.gray = true;
        else if (k == "--dead")   o.dead = next();
        else if (k == "--bag-full") o.bagFull = true;
        else if (k == "--talk-refused") o.talkRefused = next();
        else if (k == "--relation") o.relation = std::atoi(next());
        else if (k == "--tab")    o.settingsTab = std::atoi(next());
        else if (k == "--load")   o.debugLoad = (f32)std::atof(next());
        else if (k == "--tune")   o.tuneDepth = std::atoi(next());
        else if (k == "--tune-notice") o.tuneNotice = std::atoi(next());
        else if (k == "--journal") o.journal = std::atoi(next());
        else if (k == "--heavy")  o.heavy = std::atoi(next());
        else if (k == "--maximum") o.maximum = std::atoi(next());
        else if (k == "--nav")    o.nav = next();
        else if (k == "--keyboard") o.keyboard = std::atoi(next()) != 0;
        else if (k == "--shot")   o.presentShot = std::atoi(next());
        else if (k == "--at")     o.presentAt = (f32)std::atof(next());
        else if (k == "--loading") o.presentLoading = (f32)std::atof(next());
        else if (k == "--stages") o.presentPicker = true;
    }

    world::blocks();
    items::items();
    mobs::mobRegistry();
    combat::weapons();

    ecs::Registry reg;
    player::Player pl;
    pl.init(reg, { 0.f, 40.f, 0.f });
    if (o.hp >= 0.f)
        if (auto* h = reg.get<ecs::Health>(pl.entity())) h->current = h->max * std::min(o.hp, 1.f);
    // Кадр смерти — проявившийся целиком: тело мёртвое, лежать осталось 0.
    if (!o.dead.empty()) {
        if (auto* h = reg.get<ecs::Health>(pl.entity())) h->current = 0.f;
        pl.dead = true;
        pl.deathTimer = 0.f;
        player::DeathNote n;
        using C = player::DeathNote::Cause;
        n.cause = o.dead == "fall" ? C::Fall : o.dead == "drown" ? C::Drowning : o.dead == "fire" ? C::Fire
                                                                               : C::Creature;
        if (n.cause == C::Creature) n.who = config::tr("Wolf");
        n.gold = 37;
        n.xp = 12;
        n.burned = o.dead == "fall" ? 20 : 0;
        n.back = world::ReturnPlace::StartCairn;
        pl.deathNote = n;
    }
    constexpr u64 WORLD_SEED = 0x5150Bull;
    world::ChunkManager wd(WORLD_SEED, 1);

    // Через настоящую настройку, а не через флаг мимо неё: снимок
    // обязан показывать то, что увидит игрок, переключивший тумблер.
    // `--mirror` — раскладка левши, то есть тумблер «Джойстик слева»
    // ВЫКЛЮЧЕН; по умолчанию он включён.
    // Язык — тот, что задан `--lang`: сброс настроек его не трогает,
    // иначе вкладка «Интерфейс» показывала «English» на русском снимке.
    const config::Language lang = config::settings().language;
    config::settings() = config::Settings{};
    config::settings().language = lang;
    // Как на первом запуске: Auto со своим уровнем.
    config::applyPreset(config::settings().graphics);
    config::settings().joystickLeftHanded = !o.mirror;
    config::settings().uiScale = o.uiScale;
    config::settings().graphics.tuneDepth = std::max(0, o.tuneDepth);
    config::settings().graphics.heavyLoad = o.heavy == 1;
    if (o.maximum == 1) {
        config::settings().graphics.preset = config::GraphicsPreset::Maximum;
        config::applyPreset(config::settings().graphics);
    }

    ui::UiSystem sys;
    sys.setDensityDpi(o.dpi);
    sys.setDesktop(o.desktop);
    sys.setPadOnHud(!o.mouse && !o.pad);
    sys.setPadPlay(o.pad);
    sys.setScreenSize(o.w, o.h);
    sys.setSafeInsets({ (f32)o.cutout[0], (f32)o.cutout[1], (f32)o.cutout[2], (f32)o.cutout[3] });
    sys.screen = o.screen;
    sys.setBagFull(o.bagFull);
    sys.settingsTab = (ui::SettingsTab)std::clamp(o.settingsTab, 0, (int)ui::SettingsTab::Count - 1);
    // Снимок изометрии сохранён: готово, размер и путь — как после «Готово».
    if (!o.isoSaved.empty()) {
        sys.iso.stage = 4;
        sys.iso.progress = 1.f;
        sys.iso.outW = 4096;
        sys.iso.outH = 2304;
        sys.iso.savedPath = o.isoSaved;
    }
    // Уведомления лицензий — с диска, из того каталога, который сборка
    // кладёт в ассеты APK.
    sys.loadLegalNotices(platform::DirAssets({ "app/src/main/legal" }));

    // Окно отладки: строки из правдоподобного, но выдуманного снимка —
    // снимок проверяет раскладку, а не числа. Вкладка — --tab, нагрузка
    // (ступень общей оценки) — --load.
    if (o.screen == ui::Screen::Debug) fillDebugSample(sys, o.settingsTab, o.debugLoad);
    // Вопрос — тот же, что задаёт кнопка (settings_graphics.cpp).
    if (o.heavy == 2)
        sys.askConfirm(config::T(config::StrKey::Gfx_HeavyConfirm),
                       config::T(config::StrKey::Gfx_HeavyAllow), [] {});
    if (o.maximum == 2)
        sys.askConfirm(config::T(config::StrKey::Gfx_MaxConfirm), config::T(config::StrKey::Apply),
                       [] {});
    if (o.tuneNotice != 0) {
        sys.noteAutoTune(o.tuneNotice, 0.0);
        // Уведомление проявляется; снимок — в покое, а не на первом кадре.
        for (int i = 0; i < 18; ++i) sys.tickUi(1.f / 60.f);
    }
    // Вкладка «Графика»: плашка общей оценки — из того же снимка,
    // ступень — по --load.
    if (o.screen == ui::Screen::Settings && sys.settingsTab == ui::SettingsTab::Render)
        fillDebugSample(sys, 0, o.debugLoad);

    // Главное меню и экраны, открытые из него: игры ещё нет.
    if (o.screen == ui::Screen::MainMenu) sys.atMainMenu = true;
    // Версия — постоянная: снимок не должен меняться с каждым коммитом.
    sys.gameVersion = "2026.10.08.21";
    if (o.screen == ui::Screen::Worlds || o.screen == ui::Screen::NewWorld ||
        o.screen == ui::Screen::Presentation) {
        sys.atMainMenu = true;
        sys.navStack[0] = ui::Screen::MainMenu;
        sys.navDepth = 1;
    }

    // Презентация: то же заполнение, что делает движок из ролика
    // (main.cpp, updatePresentation), — по тому же сценарию.
    if (o.screen == ui::Screen::Presentation) {
        const u32 n = present::shotCount();
        const u32 k = (u32)std::max(0, o.presentShot) % n;
        const present::Sample S = present::sample(present::shotStart(k) + o.presentAt);
        const present::Shot& sh = present::shots()[S.shot];
        ui::PresentationView& v = sys.presentation;
        v.loading      = o.presentLoading >= 0.f;
        v.loadProgress = std::max(0.f, o.presentLoading);
        v.shot  = S.shot;
        v.shots = n;
        v.title = sh.title;
        v.body  = sh.body;
        v.textAlpha = S.textAlpha;
        v.progress  = S.progress;
        v.headline  = sh.beat == present::Beat::Title || sh.beat == present::Beat::Finale;
        v.markCount = std::min<u32>(n, ui::PresentationView::MAX_MARKS);
        for (u32 i = 0; i < v.markCount; ++i) {
            v.marks[i] = present::shotStart(i) / present::totalDuration();
            v.tags[i]  = present::shots()[i].tag;
        }
        sys.presentationPicker = o.presentPicker;
    }

    // Миры: несколько настоящих на вид карточек — с названием,
    // зерном и уровнем, одна пустая, одна текущая. Пустой экран миров
    // не показал бы ни превью, ни того, влезает ли текст рядом с ним.
    // Экран сохранения — те же слоты: пустым он не показывал, как
    // подписаны свой мир и чужие.
    Image previewAtlas;
    if (o.screen == ui::Screen::Worlds || o.screen == ui::Screen::MainMenu ||
        o.screen == ui::Screen::SaveLoad) {
        const char* NAMES[] = { "Северный край", "Остров", "Долина рек",
                                "Пустоши", "Мир 7F3A21C0" };
        u32 n = 0;
        for (u32 p = 0; p < 3; ++p) {
            for (u32 s = 0; s < 3; ++s) {
                auto& m = sys.slotMeta[p][s];
                // Повреждённый и другой версии — тоже: их пометки
                // должны влезать в карточку (DECISIONS Р19).
                if (p * 3 + s == 7) { m.state = save::SlotState::Damaged; continue; }
                if ((p * 3 + s) % 4 == 3) continue;       // пустые — тоже
                m.exists = true;
                m.state = p * 3 + s == 5 ? save::SlotState::OtherVersion
                                         : save::SlotState::Ready;
                m.seed = 0x5150Bull + n * 7919ull;
                m.playerLevel = 1 + n * 3;
                m.playtimeSec = 1800u + n * 4000u;
                std::snprintf(m.worldName, sizeof(m.worldName), "%s",
                              NAMES[n % 5]);
                ++n;
            }
        }
        sys.currentWorldSeed = sys.slotMeta[0][0].seed;
        sys.currentWorldName = sys.slotMeta[0][0].worldName;
        sys.homeProfile = 0;
        sys.homeSlot = 0;

        std::vector<u8> rgb;
        u32 pw = 0, ph = 0;
        if (!o.preview.empty() &&
            render::readPngFile(o.preview.c_str(), rgb, pw, ph)) {
            // Один снимок на все карточки, кроме одной: у мира без
            // превью должно быть видно, как выглядит пустое окно.
            std::vector<ui::PreviewImage> imgs(9);
            for (u32 i = 0; i < 9; ++i)
                if (i != 4) imgs[i] = { rgb.data(), pw, ph };
            const ui::PreviewAtlas a = ui::buildPreviewAtlas(imgs, 3);
            previewAtlas.w = a.width; previewAtlas.h = a.height;
            previewAtlas.rgb.resize((usize)a.width * a.height * 3);
            for (usize i = 0, k = (usize)a.width * a.height; i < k; ++i)
                for (u32 ch = 0; ch < 3; ++ch)
                    previewAtlas.rgb[i * 3 + ch] = a.rgba[i * 4 + ch];
            for (u32 i = 0; i < 9; ++i)
                sys.worldPreview[i / 3][i % 3] = a.cells[i];
            // Настоящей текстуры нет — гнездо помечается занятым, а
            // красит его сам снимок (см. Sampler).
            sys.setWorldPreviewImage((VkImageView)(uintptr_t)1,
                                     (VkSampler)(uintptr_t)1);
        } else if (!o.preview.empty()) {
            std::printf("uishot: превью не прочитано: %s\n", o.preview.c_str());
        }
    }

    // Журнал без заданий показывать нечего, а цель снимка —
    // прочитать строку награды. Задание собирается тем же
    // генератором, каким его получает игрок: снимок обязан показывать
    // настоящие тексты и настоящие числа, а не подставные.
    // Задания кладутся и для чистого HUD: строка текущей цели берёт
    // их из того же журнала, и без них ей нечего показать — ровно
    // то, что видел игрок в первые минуты.
    if (o.screen == ui::Screen::QuestLog || o.questCount > 1 ||
        o.screen == ui::Screen::Hud) {
      // Несколько заданий, а не одно: строк в журнале помещается две
      // или три, и смысл прокрутки виден только когда их больше.
      for (int qi = 0; qi < o.questCount; ++qi) {
        // Задания РАЗНЫЕ: у каждого свой тип, своя цель и своя
        // сложность. Одинаковые не показали бы ни длины строк, ни
        // того, что имя цели вообще подставляется.
        static const quests::QuestType TYPES[] = {
            quests::QuestType::Collect, quests::QuestType::Kill,
            quests::QuestType::Explore, quests::QuestType::Treasure,
            quests::QuestType::Defend,  quests::QuestType::Deliver,
        };
        quests::Quest q{};
        q.id = quests::nextQuestId();
        q.tmpl.type = TYPES[(usize)qi % (sizeof(TYPES) / sizeof(TYPES[0]))];
        q.tmpl.targetBlockId = world::WOOD;
        q.tmpl.targetMobId = mobs::MOB_WOLF;
        q.tmpl.requiredCount = 8;
        q.tmpl.targetLocation = { 128, 64, -96 };
        q.tmpl.difficulty =
            (quests::QuestDifficulty)(qi % (int)quests::QuestDifficulty::Count);
        q.progress = 5;
        q.state = quests::QuestState::Active;
        q.ownerId = reg.stableId(pl.entity());
        q.rewards.xp = 240;
        q.rewards.gold = 120;
        q.rewards.itemBlockId = world::IRON_ORE;
        q.rewards.itemCount = 3;
        // Поручения о беде деревни (3.2.1, шаг 9) — с причиной первой
        // фразой: рассказ длиннее, и снимок обязан показать, что он
        // умещается. Самая длинная причина — у «защити».
        if (q.tmpl.type == quests::QuestType::Defend) q.cause = quests::QuestCause::Violence;
        if (q.tmpl.type == quests::QuestType::Kill)   q.cause = quests::QuestCause::Beasts;
        const ecs::Entity qe = reg.create();
        reg.add(qe, q);
        if (auto* log = pl.questLog()) log->addActive(qe);
      }
      sys.selectedQuest = 0;
    }

    // Сумка с вещами: значки видны только на заполненной. По одному
    // каждого вида, расходное — стопкой, чтобы было видно и число.
    if (o.items) {
        if (auto* inv = pl.inventory()) {
            inv->clearAll();
            for (u16 id = 1; id < items::ITEM_COUNT; ++id) {
                const auto& d = items::items().get(id);
                if (!d.name) continue;
                inv->addItem(id, d.maxStack > 1 ? (u16)std::min<u32>(d.maxStack, 12u) : (u16)1);
            }
        }
    }

    // Названные предметы — с первой ячейки: снимок нового предмета, до
    // которого --items по номерам не доходит.
    if (!o.give.empty()) {
        if (auto* inv = pl.inventory()) {
            u32 slot = 0;
            usize from = 0;
            while (from <= o.give.size() && slot < items::INV_MAIN_SLOTS) {
                const usize comma = o.give.find(',', from);
                const std::string key = o.give.substr(from, comma == std::string::npos ? std::string::npos : comma - from);
                if (const u16 id = items::itemByKey(key)) {
                    inv->at(slot).itemId = id;
                    inv->at(slot).count  = 1;
                    ++slot;
                }
                if (comma == std::string::npos) break;
                from = comma + 1;
            }
        }
    }

    // Поношенное: износ разной глубины, от почти нового до сломанного,
    // и поношенный меч в руке — он появится в списке починки.
    if (o.worn) {
        if (auto* inv = pl.inventory()) {
            u32 k = 0;
            for (u32 i = 0; i < items::INV_TOTAL_SLOTS; ++i) {
                auto& st = inv->at(i);
                if (!st.wears()) continue;
                const u16 maxD = st.def().maxDurability;
                const f32 frac[] = { 0.1f, 0.45f, 0.75f, 0.92f, 1.f };
                st.wear = (u16)((f32)maxD * frac[k++ % 5]);
            }
        }
        if (auto* eq = reg.get<combat::EquippedWeapon>(pl.entity())) {
            eq->weaponId = combat::WEAPON_IRON_SWORD;
            eq->wear = 120;
            pl.equipped = *eq;
        }
    }
    if (o.armor) {
        if (auto* inv = pl.inventory()) {
            const u16 worn[] = { items::ITEM_IRON_HELMET, items::ITEM_LEATHER_TUNIC,
                                 items::ITEM_IRON_GREAVES, items::ITEM_LEATHER_BOOTS,
                                 items::ITEM_GOLD_RING, items::ITEM_BONE_AMULET,
                                 items::ITEM_KEEPER_LANTERN };
            for (u16 id : worn) {
                items::ItemStack& st = inv->at(items::equipSlotIndex(items::items().get(id).equipSlot));
                st.itemId = id;
                st.count = 1;
            }
            inv->at(items::equipSlotIndex(items::EquipSlot::Chest)).wear = 150;
            inv->at(0).itemId = items::ITEM_IRON_CHESTPLATE;
            inv->at(0).count = 1;
            sys.selectedInvSlot = 0;
        }
    }
    if (o.select >= 0) sys.selectedInvSlot = o.select;
    if (o.quest >= 0) sys.selectedQuest = o.quest;
    if (o.station > 0) sys.nearbyStation = (crafting::StationType)o.station;
    if (!o.talk.empty()) sys.lookTalk = o.talk;
    if (!o.talkRefused.empty()) {
        sys.lookTalkName = o.talkRefused;
        sys.lookTalkRefused = ui::UiSystem::talkRefusalText(npc::TalkRefusal::Relation,
                                                            factions::ReputationTier::Hostile);
    }
    if (o.relation != 0)
        if (auto* rp = reg.get<factions::Reputation>(pl.entity()))
            for (auto& v : rp->values) v = o.relation;
    if (o.shelf) {
        if (!reg.get<books::Library>(pl.entity())) reg.add(pl.entity(), books::Library{});
        reg.get<books::Library>(pl.entity())->add(o.book);
    }
    if (o.knownMap) {
        // Пробная карта: луг, река с песчаным берегом, тропа, лес и
        // неоткрытый край; места — деревня рядом, подземелье — цель
        // задания (за краем, на ободе), руина и логово.
        map::KnownMap km;
        for (i32 cz = -30; cz <= 30; ++cz)
            for (i32 cx = -30; cx <= 30; ++cx) {
                if (cx * cx + cz * cz > 20 * 20 && cx > 4) continue;   // не был
                u16 block = world::GRASS;
                const i32 river = (i32)std::lround(std::sin((f32)cz * 0.25f) * 3.f) + 6;
                if (std::abs(cx - river) <= 1)      block = world::WATER;
                else if (std::abs(cx - river) == 2) block = world::SAND;
                else if (cx < -8 && (cx + cz) % 3)  block = world::LEAVES;
                else if (cz == -2 && cx < 4)        block = world::DIRT;
                km.setCell(cx, cz, map::mapColor(block, 64 + (cx + cz) / 4));
            }
        km.learn({ map::PlaceKind::Village, 0, { -20, 64, -14 } }, map::KNOWN_SEEN);
        km.learn({ map::PlaceKind::Ruin, 0, { 18, 64, 22 } }, map::KNOWN_SEEN);
        km.learn({ map::PlaceKind::Lair, 1, { -28, 64, 26 } }, map::KNOWN_SEEN);
        // Рассказанное жителем — областью (3.3.9, шаг 10).
        km.learn({ map::PlaceKind::Watchtower, 0, { -70, 70, 60 } }, map::KNOWN_HEARD, npc::NPC_VILLAGER);
        // Цель задания — настоящее место мира (3.3.4, шаг 6): ближайшее
        // неувиденное; узнал о нём из задания — областью, журнал называет
        // его словами (map::questWay).
        map::Place goal{ map::PlaceKind::Dungeon, 0, { 150, 60, -90 } };
        const glm::vec3 feet = pl.controller.state().position;
        map::nearestUntold(&km, WORLD_SEED, wd.generator(),
                           { (i32)feet.x, (i32)feet.y, (i32)feet.z }, goal);
        km.learn(goal, map::KNOWN_TOLD);
        if (o.markers) {
            km.addMarker({ 30, -40 }, "", 0);
            km.addMarker({ -48, 20 }, "Шахта", 1);
            km.addMarker({ 60, 52 }, "Брод", 6);
            km.addMarker({ 900, -300 }, "Лагерь", 3);
        }
        reg.add(pl.entity(), std::move(km));
        if (!reg.get<quests::QuestLog>(pl.entity())) reg.add(pl.entity(), quests::QuestLog{});
        const ecs::Entity qe = reg.create();
        quests::Quest q;
        q.tmpl.type = quests::QuestType::Explore;
        q.tmpl.targetLocation = goal.at;
        q.state = quests::QuestState::Active;
        reg.add(qe, q);
        reg.get<quests::QuestLog>(pl.entity())->addActive(qe);
    }
    // Книга — открыта на заданном развороте: раскладка страниц — по
    // первому кадру, поэтому листают после него (см. ниже).
    if (o.screen == ui::Screen::Book) sys.openBook(o.book);
    // На экране ремесла выбрана первая строка: подробности справа
    // пустыми не снимешь.
    if (o.screen == ui::Screen::Crafting) sys.selectedRecipeIdx = 0;
    // На экране навыков выбран первый узел ветви силы и есть очко:
    // карточку с описанием и «Изучить» без выбора не снимешь.
    if (o.screen == ui::Screen::SkillTree) {
        if (auto* tree = pl.skillTree()) {
            tree->unspentPoints = 1;
            tree->totalPointsEarned = 1;
        }
        u16 n = 0;
        const auto* nodes = progression::skillTree().nodesInBranch(progression::SkillBranch::Strength, n);
        if (n > 0) sys.selectedSkill = (i32)nodes[0].id;
    }
    if (o.mining > 0.f) {
        pl.cameraMode = player::CameraMode::FirstPerson;
        pl.mining.active    = true;
        pl.mining.blockType = world::STONE;
        pl.mining.progress  = o.mining;
        pl.mining.toolItem  = items::ITEM_STONE_PICKAXE;
    }
    if (o.pickups) {
        sys.notePickup(items::ITEM_WOOD, 6);
        sys.notePickup(items::ITEM_LEAVES, 4);
        sys.notePickup(items::ITEM_STICK, 2);
        sys.notePickup(items::ITEM_FLINT, 1);
        // Строки входят за доли секунды — снимаем уже вошедшие.
        sys.tickUi(0.4f);
    }

    // Разговор и прилавок — с настоящим жителем деревни, как в игре:
    // реплики — из файлов диалогов (npc::startDialogue), товар — склад
    // поселения (trade::setupCounter, как у NpcSpawner). Прежде разговор
    // был английской заглушкой без собеседника, а прилавок пустым — эти
    // экраны снимок показывал хуже, чем их видит игрок (аудит UI/UX, И27).
    settlement::Settlements towns;
    if (o.screen == ui::Screen::Dialogue || o.screen == ui::Screen::Trade) {
        reg.setService(&towns);
        settlement::Settlement* town = nullptr;
        for (i32 r = 0; r < 12 && !town; ++r)
            for (i32 a = -r; a <= r && !town; ++a)
                for (i32 b = -r; b <= r && !town; ++b)
                    if (std::max(std::abs(a), std::abs(b)) == r)
                        town = towns.at(wd.generator(), a, b, WORLD_SEED);
        // Собеседник: староста с заданиями для разговора, торговец —
        // для прилавка; с --villager — селянин без прилавка, торгующий
        // своим запасом (3.2.9).
        const bool talk = o.screen == ui::Screen::Dialogue;
        const settlement::Resident* who = nullptr;
        if (town)
            for (const settlement::Resident& r : town->residents) {
                if (!r.alive) continue;
                const bool pick = talk ? r.npcType == npc::NPC_QUEST_GIVER
                                : o.villagerShop ? r.npcType == npc::NPC_VILLAGER
                                                 : r.job == settlement::Profession::Trader;
                if (pick) { who = &r; break; }
            }
        if (!who) {
            std::fprintf(stderr, "uishot: в деревне нет %s\n",
                         talk ? "старосты" : o.villagerShop ? "селянина" : "торговца");
            return 1;
        }
        const ecs::Entity e = reg.create();
        npc::NpcTag tag;
        tag.id = who->npcType;
        tag.persistKey = who->key;
        tag.home = town->id;
        reg.add(e, tag);
        ecs::Transform tf;
        tf.position = pl.controller.state().position + glm::vec3(1.5f, 0.f, 0.f);
        reg.add(e, tf);
        if (talk) {
            const npc::NpcDef& def = npc::npcRegistry().get(who->npcType);
            if (!npc::startDialogue(reg, wd, (u32)pl.entity(), (u32)e, def.dialogueRoot)) {
                std::fprintf(stderr, "uishot: разговор со старостой не начался\n");
                return 1;
            }
        } else {
            // Как в игре: прилавок торговца — у спавнера, личный запас
            // поверх — при открытии торговли (main: OpenTrade).
            if (!o.villagerShop) {
                trade::TradeInventory shop;
                trade::setupCounter(shop, who->job, town->id);
                reg.add(e, std::move(shop));
            }
            trade::prepareCounter(reg, e, town->id, who->key);
            // Сотня монет, как у нового игрока: часть товара по карману,
            // часть нет — на снимке видны и цены, и отказ.
            if (auto* w = pl.wallet()) w->gold = 100;
            sys.openTrade((u32)e);
        }
    }

    if (o.target) {
        sys.target.name   = o.targetName;
        sys.target.fill   = o.targetFill;
        sys.target.ghost  = o.targetGhost;
        sys.target.alpha  = 1.f;
        sys.target.phases = o.targetPhases;
        sys.target.phase  = 0;
    }

    // Отметки урона: расставляются вокруг игрока по кругу, с разной
    // силой — слабый укус и удар в половину здоровья должны
    // читаться по-разному.
    if (o.hurts > 0) {
        if (auto* hm = reg.get<combat::HurtMarks>(pl.entity())) {
            const glm::vec3 p = { 0.f, 40.f, 0.f };
            for (int i = 0; i < o.hurts && i < (int)combat::HurtMarks::CAPACITY; ++i) {
                const f32 ang = 6.2831853f * (f32)i / (f32)o.hurts;
                hm->marks[i].from = p + glm::vec3(std::sin(ang) * 6.f, 0.f,
                                                  std::cos(ang) * 6.f);
                hm->marks[i].life = combat::HurtMarks::LIFETIME *
                                    (1.f - 0.15f * (f32)i);
                hm->marks[i].weight = 0.2f + 0.8f * (f32)i / (f32)o.hurts;
            }
        }
    }

    // Значки состояний — каждый со своим цветом и подписью в четыре
    // буквы (UiSystem::drawStatusIcons).
    if (!o.status.empty()) {
        auto has = [&](const char* w) { return o.status.find(w) != std::string::npos; };
        combat::StatusEffects& se = pl.statuses;
        if (has("fire"))   se.burnTime = 5.f;
        if (has("glue"))   { se.slowTime = 5.f; se.slowAmount = 0.4f; }
        if (has("stun"))   se.stunTime = 2.f;
        if (has("poison")) se.poisonTime = 5.f;
    }

    // Круглые кнопки — те же, что заводит Engine::setupButtons: из
    // общей раскладки и со своими значками. Без них снимок HUD
    // показывал бы экран без управления.
    input::TouchInput touch;
    if ((o.screen == ui::Screen::Hud && !o.mouse && !o.pad) || o.screen == ui::Screen::ButtonLayout) {
        touch.setViewport(o.w, o.h);
        touch.setJoystickLeftHanded(!o.mirror);
        for (u32 slot = 0; slot < input::DEFAULT_BUTTON_COUNT; ++slot) {
            const u32 id = touch.addButton(input::buttonCenterNdc(sys.layout(), slot),
                                           input::buttonRadiusPx(sys.layout(), slot));
            touch.setButtonLabel(id, input::buttonLabel(slot));
            touch.setButtonIcon(id, (i16)ui::padIcon(slot));
            if (o.abilities >= 0) {
                controls::PadNeeds needs;
                needs.abilities = (u8)o.abilities;
                touch.setButtonVisible(id, controls::padSlotNeeded(
                    slot, needs, o.screen == ui::Screen::ButtonLayout));
            }
        }
        sys.attachTouch(&touch);
        // Редактор открывают из настроек — черновик берётся из них.
        if (o.screen == ui::Screen::ButtonLayout) {
            sys.screen = ui::Screen::Settings;
            sys.openButtonLayout();
        }
    }

    // Журнал событий: строки трёх видов, длинная — с переносом. После
    // кнопок: низ журнала — над ними (UiSystem::journalArea). Снимок —
    // в покое: строки проявились, лишние ушли.
    if (o.journal > 0) {
        using K = ui::theme::NoticeKind;
        const struct { config::StrKey key; const char* text; K kind; } SAMPLE[] = {
            { config::StrKey::Notif_VillageFarmstead, nullptr, K::Info },
            { config::StrKey::Notif_Treasure,         nullptr, K::Good },
            { config::StrKey::Notif_Trap,             nullptr, K::Danger },
            { config::StrKey::None, "Lost %llu gold and %llu XP — the gold waits where you fell", K::Danger },
            { config::StrKey::Notif_Crafted,          nullptr, K::Good },
        };
        for (int i = 0; i < o.journal; ++i) {
            const auto& e = SAMPLE[(usize)i % (sizeof(SAMPLE) / sizeof(SAMPLE[0]))];
            // История («--screen events»): у каждого события своё время в мире.
            if (o.screen == ui::Screen::EventLog) sys.worldPlaytimeSec = 240u + 95u * (u32)i;
            sys.notify(e.text ? config::trf(e.text, 120ull, 340ull) : std::string(config::T(e.key)),
                       e.kind);
            for (int t = 0; t < 30; ++t) sys.tickUi(1.f / 60.f);
        }
        sys.tickUi(ui::theme::ANIM_TOAST_OUT_S + 0.01f);
    }
    // Снимок — экран в покое, без появления (applyOpenMotion).
    sys.openMotion = false;
    // Подсказка кнопки — после паузы, с которой она и появляется в
    // игре: все прочие уже показаны.
    if (o.hint >= 0 && o.hint < (i32)ui::UiSystem::HUD_HINT_COUNT) {
        config::settings().hudHintsSeen = ((1u << ui::UiSystem::HUD_HINT_COUNT) - 1u) & ~(1u << o.hint);
        for (f32 t = 0.f; t <= ui::UiSystem::HUD_HINT_FIRST_S; t += 0.25f) {
            sys.tickUi(0.25f);
            sys.buildFrame(pl, wd, 60.f);
        }
    }
    sys.tickUi(1.f / 60.f);
    sys.buildFrame(pl, wd, 60.f);
    if (o.loading) {
        // Экран загрузки — кадром запуска, как в игре до первого кадра
        // меню: готовые этапы — с галочкой, следующий идёт.
        auto& ls = sys.bootScreen;
        ls.start(o.bootSave, 0);
        ls.tick(1.0f);   // совет — на свету, искра — на полпути
        for (int i = 0, done = 0; i < (int)ui::BOOT_STAGE_COUNT && done < o.bootDone; ++i) {
            if (!ls.used((ui::BootStage)i)) continue;
            ls.finish((ui::BootStage)i);
            ++done;
        }
        ls.tick(1.0f);   // галочки — уже появились
        ls.settle();
        sys.buildBootFrame();
    }
    if (o.screen == ui::Screen::NewWorld) {
        sys.newWorldKeyboard = o.keyboard;
        sys.buildFrame(pl, wd, 60.f);
    }
    if (o.ask) {
        if (o.screen == ui::Screen::Enchant) {
            sys.askEnchant(o.select >= 0 ? o.select : 0);
        } else if (o.screen == ui::Screen::Inventory) {
            const u32 slot = o.select >= 0 ? (u32)o.select : 0u;
            if (auto* inv = pl.inventory(); inv && slot < items::INV_MAIN_SLOTS && !inv->at(slot).empty())
                sys.askDrop(slot, inv->at(slot));
        } else {
            sys.askQuit();
        }
        sys.buildFrame(pl, wd, 60.f);
    }
    // Фокус ищет зоны прошлого кадра — шаг после первого кадра.
    if (!o.nav.empty()) {
        sys.noteNavSource(o.nav == "keys" ? ui::UiSystem::NavSource::Keys
                                          : ui::UiSystem::NavSource::Pad);
        sys.navigate(ui::UiSystem::NavDir::Down);
        sys.buildFrame(pl, wd, 60.f);
        sys.buildFrame(pl, wd, 60.f);
    }
    // Смещение ставится после первого кадра: границы прокрутки
    // список узнаёт, только нарисовавшись.
    if (o.scroll > 0.f && o.screen == ui::Screen::Crafting) {
        sys.scrollCraftingTo(o.scroll);
        sys.buildFrame(pl, wd, 60.f);
    }
    // Колесо и перетаскивание на карте крупно — тем же путём, что мышь.
    if (o.screen == ui::Screen::Map && (o.wheel != 0.f || o.dragX != 0.f || o.dragY != 0.f)) {
        const ui::Rect a = sys.mapScreenArea();
        const f32 cx = a.x + a.w * 0.5f, cy = a.y + a.h * 0.5f;
        if (o.wheel != 0.f) {
            sys.setHover(cx, cy);
            sys.wheelScroll(o.wheel);
            sys.clearHover();
            sys.buildFrame(pl, wd, 60.f);
        }
        if (o.dragX != 0.f || o.dragY != 0.f) {
            sys.routeTouch(1, cx, cy, 0);
            for (int i = 1; i <= 8; ++i)
                sys.routeTouch(1, cx + o.dragX * (f32)i / 8.f, cy + o.dragY * (f32)i / 8.f, 2);
            sys.routeTouch(1, cx + o.dragX, cy + o.dragY, 1);
            sys.buildFrame(pl, wd, 60.f);
        }
    }
    // Свои метки (3.3.11): кнопка «Метки», затем касание метки или
    // пустого места — тем же путём, что палец.
    auto touchAt = [&](f32 x, f32 y) {
        sys.routeTouch(1, x, y, 0);
        sys.buildFrame(pl, wd, 60.f);
        sys.routeTouch(1, x, y, 1);
        sys.buildFrame(pl, wd, 60.f);
    };
    if (o.screen == ui::Screen::Map && o.markerMode) {
        const ui::Rect b = sys.mapMarkersButton();
        touchAt(b.x + b.w * 0.5f, b.y + b.h * 0.5f);
        if (o.markerEdit) {
            const auto own = sys.playerMarks(true);
            if (!own.empty()) touchAt(own.front().x, own.front().y);
        } else if (o.markerNew) {
            const ui::Rect a = sys.mapScreenArea();
            touchAt(a.x + a.w * 0.6f, a.y + a.h * 0.45f);
        }
    }
    // Касание метки карты — тем же путём, что палец: подпись, второе —
    // описание.
    if (o.pick >= 0) {
        const auto marks = sys.mapMarks(o.screen == ui::Screen::Map);
        if ((usize)o.pick < marks.size()) {
            const f32 x = marks[(usize)o.pick].x, y = marks[(usize)o.pick].y;
            for (int t = 0; t < (o.details ? 2 : 1); ++t) {
                sys.routeTouch(1, x, y, 0);
                sys.buildFrame(pl, wd, 60.f);
                sys.routeTouch(1, x, y, 1);
                sys.buildFrame(pl, wd, 60.f);
            }
        }
    }
    if (o.spread > 0 && o.screen == ui::Screen::Book) {
        sys.turnBookPage(o.spread);
        sys.buildFrame(pl, wd, 60.f);
    }
    if (o.scroll > 0.f && o.screen == ui::Screen::Settings) {
        sys.scrollSettingsTo(o.scroll);
        sys.buildFrame(pl, wd, 60.f);
    }
    if (o.scroll > 0.f && o.screen == ui::Screen::InputBinds) {
        sys.bindsScroll.offset = std::min(sys.bindsScroll.maxOffset, o.scroll);
        sys.buildFrame(pl, wd, 60.f);
    }
    if (o.scroll > 0.f && (o.screen == ui::Screen::Worlds || o.screen == ui::Screen::SaveLoad)) {
        if (o.screen == ui::Screen::Worlds) sys.scrollWorldsTo(o.scroll);
        else                                sys.scrollSavesTo(o.scroll);
        sys.buildFrame(pl, wd, 60.f);
    }

    const std::vector<ui::UiVertex>& v = sys.frameVertices();
    if (v.size() < 3) {
        std::printf("uishot: кадр пуст — рисовать нечего\n");
        return 1;
    }

    Canvas c;
    c.reset((u32)o.w, (u32)o.h, o.background);
    if (!o.under.empty()) {
        Image under;
        if (render::readPngFile(o.under.c_str(), under.rgb, under.w, under.h)) {
            for (u32 y = 0; y < c.h; ++y)
                for (u32 x = 0; x < c.w; ++x) {
                    f32 t[4];
                    under.sample(((f32)x + 0.5f) / (f32)c.w,
                                 ((f32)y + 0.5f) / (f32)c.h, t);
                    c.blend(x, y, t[0], t[1], t[2], 1.f);
                }
        } else {
            std::printf("uishot: фон не прочитан: %s\n", o.under.c_str());
        }
    }
    Atlas at;
    const Screen sc{ (f32)o.w, (f32)o.h };

    // Отрезки кадра: какие треугольники красятся картинкой гнезда.
    const auto& runs = sys.frameRuns();
    auto imageFor = [&](usize vi) -> const Image* {
        const ui::UiRenderer::Run* hit = nullptr;
        for (const auto& r : runs) if (r.first <= vi) hit = &r;
        if (!hit || hit->image != (i32)ui::ImageSlot::WorldPreviews) return nullptr;
        return &previewAtlas;
    };
    for (usize i = 0; i + 2 < v.size(); i += 3) {
        const Sampler smp{ &at, imageFor(i) };
        triangle(c, smp, sc, v[i], v[i + 1], v[i + 2]);
    }

    std::vector<u8> rgb = c.rgb();
    // Полосы выреза — темнее: что в них попало, то под камерой.
    for (i32 y = 0; y < o.h; ++y)
        for (i32 x = 0; x < o.w; ++x) {
            const bool cut = x < o.cutout[0] || y < o.cutout[1] ||
                             x >= o.w - o.cutout[2] || y >= o.h - o.cutout[3];
            if (!cut) continue;
            u8* px = &rgb[((usize)y * (usize)o.w + (usize)x) * 3];
            for (int k = 0; k < 3; ++k) px[k] = (u8)(px[k] / 4);
        }
    if (o.gray)
        for (usize i = 0; i + 2 < rgb.size(); i += 3) {
            const u32 l = (2126u * rgb[i] + 7152u * rgb[i + 1] + 722u * rgb[i + 2] + 5000u) / 10000u;
            rgb[i] = rgb[i + 1] = rgb[i + 2] = (u8)std::min(255u, l);
        }
    if (!render::writePngFile(o.out.c_str(), rgb.data(), (u32)o.w, (u32)o.h)) {
        std::printf("uishot: не записался %s\n", o.out.c_str());
        return 1;
    }
    std::printf("uishot: %dx%d @%d%s%s%s%s -> %s (треугольников %u)\n",
                o.w, o.h, o.dpi, o.mirror ? ", левша" : "",
                o.target ? ", с полосой цели" : "",
                o.screen == ui::Screen::QuestLog ? ", журнал заданий" : "",
                o.gray ? ", в сером" : "",
                o.out.c_str(), (u32)(v.size() / 3));
    return 0;
}
