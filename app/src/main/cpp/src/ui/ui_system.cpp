/**
 * @file ui_system.cpp
 * @brief Интерфейс: immediate-mode UI поверх Vulkan — ядро UiSystem:
 * размеры, касания, кадр, общие элементы (кнопки, подтверждение,
 * клавиатура). Экраны — в ui_system_<экран>.cpp.
 */
#include "ui_system_internal.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace ui {

// ============================================================
// Init
// ============================================================
bool UiSystem::init(vk::Context& ctx, const platform::Assets* mgr) {
    dev_ = ctx.device();
    if (!renderer_.init(ctx, mgr, buildUiAtlas())) {
        LOGE("UiRenderer init failed");
        return false;
    }
    ui_.init(&renderer_, screenW_, screenH_);
    ui_.setButtonStyle({ theme::STROKE_DP, theme::SPACE_M_DP, theme::TEXT_BODY });
    if (mgr) loadLegalNotices(*mgr);
    LOGI("UiSystem готов (Phase 13)");
    return true;
}

void UiSystem::setScreenSize(i32 w, i32 h) {
    screenW_ = w;
    screenH_ = h;
    // Привязка к сборщику вершин — ЗДЕСЬ, а не в init(): тот требует
    // устройство.
    //
    // buildFrame() обещает в своём же комментарии, что Vulkan в
    // построении кадра не участвует. Обещание было половинчатым: без
    // init() у контекста не было сборщика, и каждый примитив молча
    // уходил в никуда. Кадр строился — пустой. Заметить это было
    // нечем: проверки, зовущие buildFrame, щупали области касания, а
    // они собираются другим списком и работали.
    ui_.init(&renderer_, w, h);
    ui_.setButtonStyle({ theme::STROKE_DP, theme::SPACE_M_DP, theme::TEXT_BODY });
    rebuildLayout();
}

void UiSystem::setDensityDpi(i32 dpi) {
    densityDpi_ = dpi;
    rebuildLayout();
}

void UiSystem::setSafeInsets(const SafeInsets& si) {
    if (si.left == safe_.left && si.top == safe_.top &&
        si.right == safe_.right && si.bottom == safe_.bottom) return;
    safe_ = si;
    rebuildLayout();
}

/// Раскладка пересобирается только здесь: и отрисовка, и касание
/// обязаны видеть одни и те же числа. Раньше каждая сторона считала
/// свои, и на 1280x720 они расходились на 191 точку.
void UiSystem::rebuildLayout() {
    auto m = theme::Metrics::fromDensityDpi(
        densityDpi_, cfg::settingsConst().uiScale);
    // Безопасная зона — вырез камеры (setSafeInsets). До targetSdk 35
    // система сама держала окно вне выреза, и зона была нулевой; с API
    // 35 окно всегда заходит под вырез (Android 15, режим ALWAYS), и
    // HUD отступает от него здесь — в одном месте, а не в четырнадцати.
    // Зеркало — из настройки, а не «всегда нет».
    //
    // HudLayout умеет отражать весь экран, у этого есть своя ветка в
    // проверке раскладки и подробное объяснение, почему иначе «PUT»
    // приезжает под столбец навигации. Настройка `joystickLeftHanded`
    // есть, сохраняется и переключается тумблером — а сюда не
    // доходила: до сих пор она двигала один джойстик. Левша
    // переключал тумблер, палка переезжала, а кнопки оставались на
    // месте.
    //
    // Тумблер называется «Джойстик слева» и по умолчанию включён: это
    // ОБЫЧНАЯ раскладка, палка под левым пальцем, кнопки и столбец
    // навигации справа. Зеркало — когда он выключен. Раньше сюда шло
    // само значение, и по умолчанию экран был отражён: столбец и
    // кнопки уезжали налево, туда же, где джойстик.
    layout_ = HudLayout((f32)screenW_, (f32)screenH_, m, safe_,
                        !cfg::settingsConst().joystickLeftHanded);
    ++hudLayoutVersion_;
    layout_.setPadOnHud(padOnHud_);
    // Буквы — по той же мерке, что раскладка: плотность, масштаб
    // интерфейса игрока и ужатие под маленький экран.
    ui_.setTextUnitPx(layout_.dp(theme::TEXT_DP_PER_UNIT));
    ui_.setDpPx(layout_.dp(1.f));
}

bool UiSystem::routeTouch(i32 id, float px, float py, int phase) {
    // Под экраном загрузки нажимать нечего: кнопки меню там есть, но их
    // не видно.
    if (bootScreen.active()) return true;
    // Круглые кнопки рисуются поверх HUD — им и касание, даже если под
    // кнопкой лежит нажимаемый блок HUD. Штатная раскладка их уже не
    // перекрывает (на низком экране строка задания уходит наверх,
    // HudLayout::questOnTop), но кнопки игрок двигает сам, а блок
    // задания — вход в журнал: удар по кнопке не должен открывать
    // журнал посреди боя.
    if (phase == 0 && screen == Screen::Hud && padButtonAt(px, py)) return false;
    // Касание мимо миникарты гасит подпись её метки (ROADMAP 3.3.9).
    if (phase == 0 && screen == Screen::Hud && mapPick_.on && !mapPick_.big &&
        !layout_.minimap().contains(px, py))
        mapPick_.on = false;
    // Карта крупно: палец и мышь ведут её, два пальца щиплют (ROADMAP
    // 3.3.9). Второй палец интерфейс не берёт (у него одно нажатие за
    // раз) — его берёт карта.
    const bool mapTouch = screen == Screen::Map && mapGestureTouch(id, px, py, phase);
    // Второй палец щипка — не нажатие: интерфейсу его не отдать, иначе
    // при отпускании он нажал бы карту.
    if (mapTouch && phase == 0 && mapGesture_.id[0] >= 0 && mapGesture_.id[1] >= 0) return true;
    // Передаём в ui-context (для активного указателя и hit-тестов).
    const bool taken = ui_.handleTouch(id, px, py, phase) || mapTouch;
    if (phase != 0 || taken) return taken;
    // Палец лёг мимо нажимаемого. На окне списка это прокрутка, и
    // касание — интерфейса: иначе TouchInput не пришлёт ни хода пальца,
    // ни отпускания, и список его не увидит. Правовая информация —
    // текст без строк-кнопок — так не листалась вовсе, остальные списки
    // — с промежутков между строками.
    if (overScrollView(px, py)) return true;
    // Касание игры: указатель интерфейса не остаётся нажатым за ним.
    ui_.releasePointer(id);
    return false;
}

bool UiSystem::overScrollView(float px, float py) const {
    for (const ScrollMark& m : scrollMarks_)
        if (m.scroll && m.scroll->maxOffset > 0.5f && m.view.contains(px, py)) return true;
    return false;
}

bool UiSystem::padButtonAt(float px, float py) const {
    if (!touch_) return false;
    for (const auto& b : touch_->buttons()) {
        if (!b.visible) continue;
        const glm::vec2 c = touch_->buttonCenterPx(b.id);
        const f32 r = touch_->buttonRadiusPx(b.id);
        const f32 dx = px - c.x, dy = py - c.y;
        if (r > 0.f && dx * dx + dy * dy <= r * r) return true;
    }
    return false;
}

void UiSystem::refreshSlotMeta(save::SaveSlotManager& mgr) {
    save::SlotMeta meta[save::SaveSlotManager::NUM_PROFILES][save::SaveSlotManager::NUM_SLOTS];
    mgr.scanAll(meta);
    for (u32 p = 0; p < save::SaveSlotManager::NUM_PROFILES; ++p)
        for (u32 s = 0; s < save::SaveSlotManager::NUM_SLOTS; ++s)
            slotMeta[p][s] = meta[p][s];
}

// ============================================================
// Журнал событий (3.3.5)
// ============================================================
//
// Прежде — очередь с приоритетом: важное крупно по центру, рядовое
// над поясом, видно два. Теперь — журнал сбоку (решение автора
// 16 октября 2026): строка на событие, вид — тоном, таймер общий.
u32 UiSystem::journalStaying() const {
    u32 n = 0;
    for (const Notice& x : notices_) if (!x.leaving()) ++n;
    return n;
}

Rect UiSystem::journalArea() const {
    const f32 pad  = layout_.dp(theme::SPACE_XS_DP);
    const f32 rowH = ui_.lineStep(theme::TEXT_LABEL) + pad * 2.f;
    Rect a = layout_.journal(rowH);
    if (!touch_) return a;
    // Над зоной джойстика стоят и кнопки своей стороны (рука, зелье,
    // рывок — раскладку игрок двигает сам): низ журнала — над самой
    // высокой из тех, что под ним, с полоской таймера и зазором.
    const f32 gap = layout_.dp(theme::SPACE_S_DP);
    f32 bottom = a.y + a.h;
    for (const auto& b : touch_->buttons()) {
        if (!b.visible) continue;
        const glm::vec2 c = touch_->buttonCenterPx(b.id);
        const f32 r = touch_->buttonRadiusPx(b.id);
        if (r <= 0.f || c.x + r < a.x || c.x - r > a.x + a.w || c.y + r < a.y) continue;
        bottom = std::min(bottom, c.y - r - gap);
    }
    // Двух строк не остаётся — полоса всё равно в две (постановка
    // 3.3.5): на тесном экране она заходит под кнопки своей стороны, и
    // те рисуются поверх строк — нажать кнопку важнее.
    a.h = std::max(bottom - a.y, (f32)theme::JOURNAL_LINES_MIN * (rowH + pad));
    return a;
}

f32 UiSystem::journalEntryH(const std::string& text) const {
    // Строка — одно событие, но длинное (подсказка, цена смерти) не
    // режется: переносится по словам в полосе журнала.
    const f32 pad = layout_.dp(theme::SPACE_XS_DP);
    const Rect area = journalArea();
    const f32 textW = area.w - pad * 3.f - layout_.dp(JOURNAL_MARK_DP);
    const usize rows = textW > 0.f
        ? std::max<usize>(1, ui_.wrappedLines(text, textW, theme::TEXT_LABEL).size())
        : 1;
    return (f32)rows * ui_.lineStep(theme::TEXT_LABEL) + pad * 2.f;
}

void UiSystem::trimJournal() {
    if (notices_.empty()) return;
    // Сверх JOURNAL_LINES_MAX — и сверх полосы журнала на экране, но не
    // меньше двух строк — старшая уходит сразу, не дожидаясь таймера.
    const f32 gap = layout_.dp(theme::SPACE_XS_DP);
    // Без размеров экрана (проверки, первый кадр) полосы ещё нет —
    // тогда предел один: JOURNAL_LINES_MAX.
    const bool sized = layout_.width() > 0.f && layout_.height() > 0.f;
    const f32 room = sized ? journalArea().h : 0.f;
    for (;;) {
        u32 staying = 0;
        f32 used = 0.f;
        for (const Notice& n : notices_) {
            if (n.leaving()) continue;
            ++staying;
            used += journalEntryH(n.text) + gap;
        }
        const bool over = staying > theme::JOURNAL_LINES_MAX ||
                          (staying > theme::JOURNAL_LINES_MIN && room > 0.f && used > room);
        if (!over) break;
        for (Notice& n : notices_)
            if (!n.leaving()) { n.out = 0.f; break; }
    }
    // Растаявшие — прочь; совсем уж лишние уходящие — тоже.
    notices_.erase(std::remove_if(notices_.begin(), notices_.end(),
                                  [](const Notice& n) { return n.out >= theme::ANIM_TOAST_OUT_S; }),
                   notices_.end());
    constexpr usize CAP = 2 * theme::JOURNAL_LINES_MAX;
    if (notices_.size() > CAP)
        notices_.erase(notices_.begin(), notices_.begin() + (std::ptrdiff_t)(notices_.size() - CAP));
}

void UiSystem::notify(const std::string& text, theme::NoticeKind kind) {
    if (text.empty()) return;
    // В историю — всё, что сказано (UXF-001): и то, что на HUD сольётся
    // со стоящей строкой или уйдёт под окно. Подряд одно и то же — одна
    // строка со счётом.
    if (!history_.empty() && history_.back().text == text) {
        PastNotice& p = history_.back();
        p.kind = kind;
        p.atSec = worldPlaytimeSec;
        ++p.times;
    } else {
        history_.push_back(PastNotice{ text, kind, worldPlaytimeSec, 1 });
        if (history_.size() > JOURNAL_HISTORY_MAX)
            history_.erase(history_.begin(),
                           history_.begin() + (std::ptrdiff_t)(history_.size() - JOURNAL_HISTORY_MAX));
    }
    const f32 gap = layout_.dp(theme::SPACE_XS_DP);

    // То же, что уже стоит нижней строкой, — та же строка: таймер
    // заводится заново, сама она не пересоздаётся и не мигает.
    if (!notices_.empty() && !notices_.back().leaving() && notices_.back().text == text) {
        notices_.back().kind = kind;
        journalTimer_ = theme::JOURNAL_TIMER_S;
        return;
    }

    // Тот же текст, пока он стоит, — не новая строка: прежняя уходит
    // со своего места и встаёт вниз свежей. Подбор десяти одинаковых
    // подряд не должен занимать весь журнал. Строки выше вынутой
    // опускаются на её высоту — и тут же поднимаются под новой.
    for (usize i = 0; i < notices_.size(); ++i) {
        if (notices_[i].leaving() || notices_[i].text != text) continue;
        const f32 h = journalEntryH(text) + gap;
        for (usize k = 0; k < i; ++k) notices_[k].lag -= h;
        notices_.erase(notices_.begin() + (std::ptrdiff_t)i);
        break;
    }

    // Новое встаёт на место нижней строки, все прежние — на её высоту
    // выше: не скачком, а за доли секунды (Notice::lag, tickUi).
    const f32 h = journalEntryH(text) + gap;
    for (Notice& n : notices_) n.lag += h;
    Notice n;
    n.text = text;
    n.kind = kind;
    notices_.push_back(std::move(n));
    journalTimer_ = theme::JOURNAL_TIMER_S;
    trimJournal();
}

void UiSystem::noteAutoTune(i32 delta, f64 now) {
    if (delta == 0) return;
    const usize dir = delta > 0 ? 0u : 1u;
    if (now - tuneNoticeAt_[dir] < AUTOTUNE_NOTICE_GAP_S) return;
    tuneNoticeAt_[dir] = now;
    // Рядовое и короткое: игре оно не мешает, а объясняет, почему
    // картинка сменилась сама.
    notify(cfg::T(delta > 0 ? StrKey::Notif_GraphicsLowered : StrKey::Notif_GraphicsRaised));
}

void UiSystem::noteVsyncHighRate() {
    // Игрок сам щёлкнул переключатель и должен прочесть, чем он
    // заплатит (решение автора 12 октября 2026, Р15): строка журнала,
    // рядовая — цена выбора, а не опасность.
    notify(cfg::T(StrKey::Notif_VsyncHighRate));
}

void UiSystem::noteFrameFloor(f64 now) {
    if (now - floorNoticeAt_ < AUTOTUNE_NOTICE_GAP_S) return;
    floorNoticeAt_ = now;
    notify(cfg::T(StrKey::Notif_GraphicsFloor));
}

void UiSystem::notePickup(u16 itemId, u32 count) {
    if (itemId == items::ITEM_NONE || count == 0) return;
    // Тот же предмет, пока строка на экране, — в ту же строку: срубленное
    // дерево не должно занимать три строки древесиной.
    for (usize i = 0; i < pickups_.size(); ++i) {
        PickupLine& l = pickups_[i];
        if (l.itemId != itemId) continue;
        l.count += count;
        l.timeLeft = PICKUP_LINE_S;
        // Пополненная строка — снова свежая: наверх.
        std::rotate(pickups_.begin(), pickups_.begin() + (std::ptrdiff_t)i,
                    pickups_.begin() + (std::ptrdiff_t)i + 1);
        return;
    }
    pickups_.insert(pickups_.begin(), PickupLine{ itemId, count, PICKUP_LINE_S, 0.f });
    if (pickups_.size() > PICKUP_LINES_MAX) pickups_.resize(PICKUP_LINES_MAX);
}

void UiSystem::tickUi(f32 dt) {
    motionAge_ += dt;
    // Сердце при малом здоровье (UXF-003): в игре и живому — в меню и в
    // ролике его нет; пауза мир не останавливает, и сердце бьётся.
    {
        const f32 level = lowHealthLevel(cachedHpPct);
        const bool inGame = !atMainMenu && !bootScreen.active() && screen != Screen::MainMenu &&
                            screen != Screen::Presentation && screen != Screen::Worlds &&
                            screen != Screen::NewWorld;
        if (inGame && level > 0.f && cachedHpPct > 0.f) {
            heartTimer_ -= dt;
            if (heartTimer_ <= 0.f) {
                audio::events().heartbeat(level);
                ++heartbeats_;
                const f32 k = (level - 0.4f) / 0.6f;
                heartTimer_ = HEART_SLOW_S + (HEART_FAST_S - HEART_SLOW_S) * std::clamp(k, 0.f, 1.f);
            }
        } else {
            heartTimer_ = 0.f;
        }
    }
    // Подпись метки карты гаснет сама, описание — позже (ROADMAP 3.3.9).
    if (mapPick_.on) {
        mapPick_.age += dt;
        if (mapPick_.age > (mapPick_.details ? 15.f : 5.f)) mapPick_.on = false;
    }
    // Журнал: строки проявляются, уходящие уезжают; подъём под новой
    // строкой — за ~0,2 с, в пределах потолка анимации.
    const f32 settle = std::exp(-dt / (theme::ANIM_TOAST_IN_S * 0.4f));
    for (Notice& n : notices_) {
        n.age += dt;
        if (n.leaving()) n.out += dt;
        n.lag *= settle;
        if (std::fabs(n.lag) < 0.5f) n.lag = 0.f;
    }
    // Общий таймер. Истёк — уходит верхняя строка, и таймер заводится
    // снова для оставшихся (решение автора 16 октября 2026). После
    // шага строк: ушедшая на этом такте начинает путь с нуля.
    if (journalStaying() > 0) {
        journalTimer_ -= dt;
        if (journalTimer_ <= 0.f) {
            for (Notice& n : notices_)
                if (!n.leaving()) { n.out = 0.f; break; }
            journalTimer_ = journalStaying() > 0 ? theme::JOURNAL_TIMER_S : 0.f;
        }
    } else {
        journalTimer_ = 0.f;
    }
    trimJournal();
    for (auto& l : pickups_) { l.timeLeft -= dt; l.age += dt; }
    pickups_.erase(std::remove_if(pickups_.begin(), pickups_.end(),
                                  [](const PickupLine& l) { return l.timeLeft <= 0.f; }),
                   pickups_.end());

    craftScroll.tick(dt);
    enchantScroll.tick(dt);
    saveScroll.tick(dt);
    skillScroll.tick(dt);
    pauseScroll.tick(dt);
    questScroll.tick(dt);
    questDetailScroll.tick(dt);
    settingsScroll.tick(dt);
    tradeScroll.tick(dt);
    legalScroll.tick(dt);
    eventScroll.tick(dt);
    bindsScroll.tick(dt);
    if (bindCapture_.deniedT > 0.f) bindCapture_.deniedT -= dt;
    invScroll.tick(dt);

    uiDt_ = dt;
    // Пока палец на экране. После отпускания pointerX/Y остаются
    // последними известными, и обновлять по ним нечего — а
    // отпускание разбирает экран инвентаря, ему нужна именно
    // последняя позиция.
    if (ui_.hasActivePointer())
        drag.update({ ui_.pointerX(), ui_.pointerY() }, dt);
}

// ============================================================
// Render dispatch
// ============================================================
void UiSystem::render(vk::Context& ctx,
                      player::Player& player,
                      world::ChunkManager& world,
                      f32 fps)
{
    buildFrame(player, world, fps);
    renderer_.flush(ctx);
}

void UiSystem::buildBootFrame() {
    ui_.beginFrame();
    drawLoadingScreen(ui_, layout_.metrics(), (f32)screenW_, (f32)screenH_, bootScreen);
    ui_.endFrame();
}

void UiSystem::renderBoot(vk::Context& ctx) {
    buildBootFrame();
    renderer_.flush(ctx);
}

// ============================================================
// Действия игрока из экранов (player/screen_action.h)
// ============================================================
void UiSystem::act(const player::ScreenAction& a) {
    if (onAction) { onAction(a); return; }
    // Игры нет — проверки и снимки интерфейса: исполнить сразу тем же
    // кодом, каким исполняет такт.
    if (!actor_ || !world_ || !actor_->registryHandle()) return;
    const player::ScreenOutcome o =
        player::perform({ *actor_->registryHandle(), *world_ }, *actor_, a);
    showOutcome(*actor_, o);
}

void UiSystem::closeDialogue() {
    player::ScreenAction a;
    a.kind = player::ScreenActionKind::CloseDialogue;
    act(a);
}

player::ScreenAction UiSystem::tradeAction(player::ScreenActionKind kind,
                                           u16 itemId, u16 count) const {
    player::ScreenAction a;
    a.kind = kind;
    a.item = itemId;
    a.count = count;
    const ecs::Registry* reg = actor_ ? actor_->registryHandle() : nullptr;
    if (reg) a.target = reg->stableId(reg->fromId(tradeCtx.traderEntity));
    return a;
}

void UiSystem::showOutcome(player::Player& actor, const player::ScreenOutcome& o) {
    using K = player::ScreenActionKind;
    // Выпитый эликсир забвения говорит, сколько очков вернул:
    // «использовано» после похода в подземелье — слишком мало.
    auto sayConsumed = [&](u16 itemId) {
        if (items::items().get(itemId).forgetsAttributes) {
            const auto* prog = actor.progression();
            char buf[96];
            std::snprintf(buf, sizeof(buf), cfg::tr("Forgotten. Points free: %d"),
                          prog ? prog->availableAttrPoints : 0);
            notify(buf);
            return;
        }
        notify(cfg::tr("Consumed"));
    };
    switch (o.kind) {
    case K::UseItem:
    case K::TapHotbar: {
        const auto r = (items::UseResult)o.result;
        if (r == items::UseResult::Equipped) {
            audio::events().uiClick();
            setStatus(cfg::tr("Equipped"));
        } else if (r == items::UseResult::Unequipped) {
            audio::events().uiClick();
            setStatus(cfg::tr("Taken off"));
            // Вещь уехала из ячейки — сведения о ней тоже.
            selectedInvSlot = -1;
        } else if (r == items::UseResult::NoRoom) {
            audio::events().uiError();
            notify(cfg::tr("Bag full"), theme::NoticeKind::Danger);
        } else if (r == items::UseResult::NoEffect) {
            notify(cfg::tr("No effect"));
        } else if (r == items::UseResult::Consumed) {
            // Звук съеденного и выпитого — у самого применения
            // (Player::useItem): кнопка «Предмет» идёт мимо экрана.
            sayConsumed(o.itemId);
        } else if (r == items::UseResult::Broken) {
            audio::events().uiError();
            notify(cfg::tr("Broken — repair it first"), theme::NoticeKind::Danger);
        } else if (r == items::UseResult::Read) {
            // Книга уже на полке: открыть её, а из паузы — перечитать.
            // Звук — шелест страниц самой книги (openBook).
            selectedInvSlot = -1;
            notify(cfg::tr("The book is now in the pause menu"));
            openBook(books::bookRegistry().byItem(o.itemId));
        } else if (o.kind == K::TapHotbar) {
            audio::events().uiClick();
        }
        break;
    }
    case K::EquipHotbar:
    case K::SortBag:
        audio::events().uiClick();
        break;
    case K::AddMarker:
    case K::EditMarker:
    case K::RemoveMarker:
        // Своя метка на карте (3.3.11): меток уже предел — сказать.
        if (o.result) {
            audio::events().uiClick();
        } else {
            audio::events().uiError();
            if (o.kind == K::AddMarker) notify(cfg::tr("Too many markers"), theme::NoticeKind::Danger);
        }
        break;
    case K::MoveItem:
        if (o.result) audio::events().uiClick();
        else          audio::events().uiError();
        break;
    case K::DropItem:
        audio::events().dropItem();
        break;
    case K::Craft:
    case K::Repair:
        if ((crafting::CraftStatus)o.result == crafting::CraftStatus::Ok) {
            // Работа звучит своим станком и оттуда, где он стоит
            // (ROADMAP 3.3.8).
            if (o.kind == K::Craft) {
                audio::events().craft(o.station, (crafting::Work)o.work, o.at);
                notify(T(StrKey::Notif_Crafted), theme::NoticeKind::Good);
            } else {
                audio::events().repair((crafting::Work)o.work, o.at);
                notify(cfg::tr("Repaired"), theme::NoticeKind::Good);
            }
        } else {
            audio::events().uiError();
            // Отказ — строкой «плохого» тона, как прочие отказы (3.3.5).
            notify(crafting::statusString((crafting::CraftStatus)o.result),
                   theme::NoticeKind::Danger);
        }
        break;
    case K::Enchant: {
        const bool ok = (world::EnchantResult)o.result == world::EnchantResult::Ok;
        if (ok) audio::events().enchant(o.at);
        notify(world::enchantResultString((world::EnchantResult)o.result),
               ok ? theme::NoticeKind::Good : theme::NoticeKind::Danger);
        break;
    }
    case K::TradeBuy:
    case K::TradeSell: {
        const bool ok = (trade::TradeResult)o.result == trade::TradeResult::Ok;
        if (ok) audio::events().trade(o.at);
        else    audio::events().uiError();
        notify(trade::statusString((trade::TradeResult)o.result),
               ok ? theme::NoticeKind::Info : theme::NoticeKind::Danger);
        break;
    }
    case K::DialogueChoice:
        // Разговор кончился — экран разговора тоже.
        if (!o.dialogueGoesOn && screen == Screen::Dialogue) resetTo(Screen::Hud);
        break;
    case K::SpendAttributes:
        if (o.spent > 0) notify(T(StrKey::Menu_Attributes));
        break;
    case K::DragItem:
    case K::CloseDialogue:
    case K::UnlockSkill:
        break;
    }
}

void UiSystem::buildFrame(player::Player& player,
                          world::ChunkManager& world,
                          f32 fps)
{
    ui_.beginFrame();
    syncHudItems();
    // Метки карты — этого кадра: невидимая миникарта нажиматься не
    // должна (ROADMAP 3.3.9).
    minimapMarks_.clear();
    bigMapMarks_.clear();
    actor_ = &player;
    world_ = &world;
    scrollMarks_.clear();
    // Взятое с геймпада живёт, пока открыт его экран: ушёл крестиком,
    // вкладкой или паузой — несомое остаётся на месте, взятая кнопка
    // раскладки отпущена, а не ждут следующего открытия.
    if (screen != Screen::Inventory) padCarry_.on = false;
    if (screen != Screen::ButtonLayout) layoutGrab_ = false;
    const bool hadScrim = scrimDrawn_;
    scrimDrawn_ = false;
    if (screen != motionScreen_) {
        // Мир был затемнён в прошлом кадре — листом меню, своим
        // затемнением экрана или окном вопроса: затемнение уже на
        // месте, и проявлять его с нуля — показать на несколько кадров
        // светлый мир между двумя тёмными экранами.
        motionBackdropHeld_ = hadScrim;
        motionScreen_ = screen;
        motionAge_ = 0.f;
    }
    motionScrimFrom_ = motionFrom_ = motionContentFrom_ = MOTION_NONE;
    menuSheet_ = Rect{};
    titleTextRight_ = -1.f;
    titleRowTaken_.clear();
    statusBand_ = Rect{};

    // Обновляем кэш ресурсов
    {
        HudResources hr = readHudResources(*player.registryHandle(), player.entity());
        cachedHpPct = hr.hpPct();
        cachedMpPct = hr.mpPct();
        cachedSpPct = hr.spPct();
        cachedSpCeil = hr.spCeilPct;
        cachedAirPct = hr.airPct;
    }

    // Раскладка обходит столбец ресурсов ровно там, где он есть, —
    // и узнаёт об этом из того же списка, по которому HUD рисуется.
    layout_.setHudBehind(hudVisibleUnder(screen));
    // Под меню столбец сжимается: там нужен факт «сколько
    // осталось», а не половина экрана под полосами с подписями.
    // Редактор раскладки показывает HUD ровно таким, каким он будет
    // в игре, — иначе раскладывать кнопки не по чему.
    layout_.setHudCompact(screen != Screen::Hud && screen != Screen::ButtonLayout);
    // Пояс уступает место паузе (там игра стоит) и разговору: панель
    // реплик растёт под ответы до самого низа, и тусклые ячейки под
    // ней читались как часть разговора.
    layout_.setMenuOverHotbar(screen == Screen::PauseMenu ||
                              screen == Screen::Dialogue);

    switch (screen) {
        case Screen::Hud:
            drawHud(player, world, fps);
            drawJournal();
            // Мёртвый не управляет телом: вместо кнопок боя — кадр смерти
            // (UXF-002), поверх всего HUD.
            if (player.dead) {
                drawDeathLayer(player);
            } else {
                drawTouchControls();
                drawHudHints();
            }
            if (loading()) drawLoadingOverlay();
            break;
        case Screen::PauseMenu:
            drawHud(player, world, fps);
            drawJournal();
            drawPauseMenu(player);
            break;
        case Screen::Inventory:
            drawHud(player, world, fps);
            drawJournal();
            drawInventory(player);
            break;
        case Screen::Settings:
            drawJournal();
            drawSettingsScreen(player);
            break;
        case Screen::SkillTree:
            drawHud(player, world, fps);
            drawJournal();
            drawSkillTreeScreen(player);
            break;
        case Screen::Attributes:
            drawHud(player, world, fps);
            drawJournal();
            drawAttributesScreen(player);
            break;
        case Screen::Dialogue:
            drawHud(player, world, fps);
            drawJournal();
            drawDialogueScreen(player, world);
            break;
        case Screen::QuestLog:
            drawHud(player, world, fps);
            drawJournal();
            drawQuestLogScreen(player);
            break;
        case Screen::Reputation:
            drawHud(player, world, fps);
            drawJournal();
            drawReputationScreen(player);
            break;
        case Screen::SaveLoad:
            drawHud(player, world, fps);
            drawJournal();
            drawSaveLoadScreen(player);
            break;
        case Screen::Crafting:
            drawHud(player, world, fps);
            drawJournal();
            drawCraftingScreen(player);
            break;
        case Screen::Trade:
            drawHud(player, world, fps);
            drawJournal();
            drawTradeScreen(player);
            break;
        case Screen::Enchant:
            drawHud(player, world, fps);
            drawJournal();
            drawEnchantScreen(player);
            break;
        case Screen::Worlds:
            drawJournal();
            drawWorldsScreen();
            break;
        case Screen::NewWorld:
            drawJournal();
            drawNewWorldScreen();
            break;
        case Screen::IsoSnapshot:
            drawJournal();
            drawIsoSnapshotScreen();
            break;
        case Screen::GenLayers:
            drawJournal();
            drawGenLayersScreen();
            break;
        case Screen::Legal:
            drawJournal();
            drawLegalScreen();
            break;
        case Screen::EventLog:
            drawHud(player, world, fps);
            drawJournal();
            drawEventLogScreen();
            break;
        case Screen::InputBinds:
            drawJournal();
            drawInputBindsScreen();
            break;
        case Screen::Book:
            drawHud(player, world, fps);
            drawJournal();
            drawBookScreen();
            break;
        case Screen::Bookshelf:
            drawHud(player, world, fps);
            drawJournal();
            drawBookshelfScreen(player);
            break;
        case Screen::Map:
            drawJournal();
            drawMapScreen(player);
            break;
        case Screen::Debug:
            // Под окном — игра как есть, без HUD: окно его всё равно
            // закрывает, а цифры HUD мешали бы читать свои.
            drawJournal();
            drawDebugScreen();
            break;
        case Screen::MainMenu:
            // Журнала здесь нет: полоса меню полупрозрачна, и он
            // просвечивал бы рядом со строкой состояния в ряду версии
            // (drawWindowStatus) — одно и то же дважды.
            drawMainMenu();
            break;
        case Screen::Presentation:
            drawJournal();
            drawPresentation();
            break;
        case Screen::ButtonLayout: {
            const usize from = ui_.interactiveCount();
            drawHud(player, world, fps);
            drawJournal();
            ui_.dropInteractives(from);
            drawButtonLayoutEditor();
            break;
        }
    }

    // Строка состояния — часть окна: проявляется вместе с ним.
    drawWindowStatus();
    // Полосы прокрутки — поверх списков, но под тем, что выше экрана.
    drawScrollbars();
    applyOpenMotion();
    drawDragOverlay();
    // Журнал событий рисуется выше, в своём экране: сразу над HUD и под
    // окном — окна он не перекрывает (решение автора 16 октября 2026).
    // Подтверждение — поверх всего: оно модальное.
    drawConfirm();
    // Фокус — по всем зонам кадра, вопрос тоже; рамка — поверх них.
    updateFocus();
    drawFocusRing();
    drawNavHints();
    drawHoverMark();
    // Экран загрузки — выше и подтверждения: меню под ним ещё не готово.
    if (bootScreen.active())
        drawLoadingScreen(ui_, layout_.metrics(), (f32)screenW_, (f32)screenH_, bootScreen);

    ui_.endFrame();
}

// Появление экрана меню (дизайн-система, §10): затемнение только
// проявляется, содержимое — проявляется и подрастает от 0.96 к
// середине экрана. Меняются числа в уже положенных вершинах, новых
// вызовов нет; касания — на итоговых местах с первого кадра. С экрана
// меню на экран меню затемнение и лист стоят как стояли — появляется
// только содержимое нового листа.
void UiSystem::applyOpenMotion() {
    if (!openMotion || motionScrimFrom_ == MOTION_NONE) return;
    if (motionAge_ >= theme::ANIM_PANEL_IN_S) return;
    const f32 t = std::clamp(motionAge_ / theme::ANIM_PANEL_IN_S, 0.f, 1.f);
    const f32 k = 1.f - (1.f - t) * (1.f - t);          // к концу — мягче
    const f32 s = theme::PANEL_IN_SCALE_FROM + (1.f - theme::PANEL_IN_SCALE_FROM) * k;
    const usize end = ui_.vertexCount();
    if (motionBackdropHeld_) {
        const usize from = motionContentFrom_ == MOTION_NONE ? end : motionContentFrom_;
        ui_.fadeScale(from, end, s, k);
        return;
    }
    const usize from = motionFrom_ == MOTION_NONE ? end : motionFrom_;
    ui_.fadeScale(motionScrimFrom_, from, 1.f, k);
    ui_.fadeScale(from, end, s, k);
}

// ============================================================
// Иконки предметов
// ============================================================
void UiSystem::drawItemIcon(items::ItemStack& stack, float x, float y,
                            float size, bool selected)
{
    if (stack.empty()) return;

    const auto& def = items::items().get(stack.itemId);
    const u32 rarity = items::rarityColor(def.rarity);
    const u8 rr = (rarity >> 24) & 0xFF;
    const u8 gg = (rarity >> 16) & 0xFF;
    const u8 bb = (rarity >>  8) & 0xFF;

    // Ячейка — плашкой темы, как всё в интерфейсе; редкость — цветом
    // рамки, а не заливкой. Синие, зелёные и лиловые подложки делали
    // сумку пёстрее любого другого экрана, а читается редкость и по
    // рамке. Обычному предмету — обычная рамка.
    const bool common = def.rarity == items::ItemRarity::Common;
    ui_.cutRect(x, y, size, size, layout_.dp(theme::CHAMFER_CELL_DP), selected ? theme::Accent : theme::PanelRaised);
    ui_.cutRectOutline(x, y, size, size, layout_.dp(theme::CHAMFER_CELL_DP),
                    layout_.dp(common ? theme::STROKE_DP : theme::STROKE_SELECTED_DP),
                    common ? theme::Stroke : rgba(rr, gg, bb, 255));

    // Значок — модель предмета, отрисованная на прозрачном фоне
    // (см. ui::buildUiAtlas). Сломанное — притушено: им не работают.
    const float pad = size * 0.06f;
    const bool broken = stack.broken();
    if (!itemIcon(ui_, stack.itemId, x + pad, y + pad, size - pad * 2.f,
                      broken ? rgba(120, 110, 110, 255) : COL_WHITE)) {
        const float in = size * 0.18f;
        ui_.rect(x + in, y + in, size - in * 2.f, size - in * 2.f,
                 rgba(rr, gg, bb, 255));
    }

    if (stack.count > 1) {
        char buf[8];
        std::snprintf(buf, sizeof(buf), "%u", (unsigned)stack.count);
        const float tw = ui_.textWidth(buf, theme::TEXT_CAPTION);
        const float in = layout_.dp(theme::SPACE_XS_DP);
        ui_.text(buf, x + size - tw - in,
                 y + size - ui_.textHeight(theme::TEXT_CAPTION) - in,
                 theme::TEXT_CAPTION, selected ? theme::Ink : theme::TextPrimary);
    }

    // Зачарованное — меткой цвета опыта в углу.
    if (stack.enchant.id != combat::EnchantmentId::None) {
        const float m = layout_.dp(6.f), in = layout_.dp(theme::SPACE_XS_DP);
        ui_.rect(x + in, y + in, m, m, theme::Xp);
    }

    // Износ — полоской у нижнего края, как привыкли: целое без неё,
    // поношенное зеленеет, желтеет и краснеет. Сломанное — ещё и
    // красной рамкой: цвет полосы на тёмной ячейке теряется.
    if (stack.wears() && stack.wear > 0) {
        const f32 in = layout_.dp(theme::SPACE_XS_DP);
        const f32 bh = std::max(2.f, layout_.dp(3.f));
        const f32 bw = size - in * 2.f;
        const f32 by = y + size - in - bh;
        const f32 frac = stack.durabilityFrac();
        ui_.rect(x + in, by, bw, bh, withAlpha(theme::Ink, 230));
        const UiColor col = frac > 0.5f ? theme::Success
                          : (frac > 0.2f ? theme::Accent : theme::Danger);
        if (frac > 0.f) ui_.rect(x + in, by, bw * frac, bh, col);
        if (broken)
            ui_.cutRectOutline(x, y, size, size, layout_.dp(theme::CHAMFER_CELL_DP),
                            layout_.dp(theme::STROKE_SELECTED_DP), theme::Danger);
    }
}

void UiSystem::drawDragOverlay() {
    // Несомое с геймпада — у угла ячейки под фокусом: куда ляжет.
    if (padCarry_.on && screen == Screen::Inventory && actor_ && actor_->inventory() &&
        ui_.hasFocus()) {
        items::ItemStack st = actor_->inventory()->at(padCarry_.from);
        st.count = std::min(st.count, padCarry_.count);
        if (!st.empty()) {
            const Rect f = ui_.focusRect();
            const f32 s = std::min(f.w, f.h) * 0.6f;
            drawItemIcon(st, f.x + f.w - s * 0.6f, f.y - s * 0.4f, s, true);
        }
    }
    if (!drag.active || drag.stack.empty()) return;
    drawItemIcon(drag.stack, drag.pos.x - 30.f, drag.pos.y - 30.f, 60.f, true);
}

// ============================================================
// HUD
// ============================================================
// ============================================================
// Подгрузка мира: плашка, а не занавес.
//
// Здесь стояла заливка во весь экран поверх сцены. Мир к этому моменту
// уже нарисован и уже играбелен: чанки грузятся вокруг игрока, ближние
// готовы первыми, и дальше круг просто растёт. Гасить ради полосы
// прогресса всю картинку — значит прятать от игрока ровно то, ради
// чего он ждёт, да ещё и создавать впечатление, что игра не началась.
//
// Осталась плашка сверху по центру: подпись, полоса, проценты.
// ============================================================
void UiSystem::drawLoadingOverlay() {
    const Rect r = layout_.loadingPanel();
    const f32 pad = layout_.dp(theme::SPACE_S_DP);

    ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), hudTint(theme::Panel));
    ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), layout_.dp(theme::STROKE_DP),
                    hudTint(theme::Stroke));

    const char* label = loadLabel ? loadLabel : T(StrKey::Notif_Loading);
    ui_.text(label, r.x + pad, r.y + pad, theme::TEXT_LABEL,
             theme::TextPrimary);

    const f32 p = loadProgress < 0.f ? 0.f
                : (loadProgress > 1.f ? 1.f : loadProgress);

    char pct[8];
    std::snprintf(pct, sizeof(pct), "%d%%", (int)(p * 100.f + 0.5f));
    const f32 pw = ui_.textWidth(pct, theme::TEXT_LABEL);
    ui_.text(pct, r.x + r.w - pad - pw, r.y + pad, theme::TEXT_LABEL,
             theme::TextSecondary);

    // Полоса под подписью, во всю ширину плашки за вычетом полей.
    const f32 barH = layout_.dp(theme::SPACE_S_DP);
    const f32 barY = r.y + r.h - pad - barH;
    const f32 barW = r.w - pad * 2.f;
    ui_.rect(r.x + pad, barY, barW, barH, hudTint(theme::Ink));
    if (p > 0.f)
        ui_.rect(r.x + pad, barY, barW * p, barH, hudTint(theme::Success));
}

// Служебная строка: от левого края отведённого раскладкой места.
//
// Не по центру: строки разной длины («FPS 60» и «POS -1234.5 …»)
// прыгали бы друг относительно друга, а читаются они столбиком.
void UiSystem::drawDebugLine(u32 line, const char* text, f32 scale, UiColor c) {
    const Rect r = layout_.debugLine(line);
    // Размер — из «Раскладки интерфейса»; у правого края строка прижата
    // вправо, к кнопкам меню и сумки (ROADMAP 3.3.9). Шире места —
    // мельче: строка координат длинная, а место на тесном экране узкое.
    // Самая мелкая ступень — Caption (служебное, UI_DESIGN_SYSTEM.md, §9):
    // fitScale ужимал её до пикселя шрифта (ROADMAP 4.2). Не влезает и
    // на ней — обрезается: место строки игрок может растянуть в
    // «Раскладке интерфейса».
    const f32 want = std::max(scale * layout_.itemPlace(HudLayout::ITEM_DEBUG).size, theme::TEXT_CAPTION);
    f32 s = ui_.fitScale(text, r.w, want);
    if (ui_.glyphPx(s) < ui_.glyphPx(theme::TEXT_CAPTION)) s = theme::TEXT_CAPTION;
    const std::string t = fitText(text, r.w, s);
    const f32 x = layout_.debugAlignRight() ? r.x + r.w - ui_.textWidth(t, s) : r.x;
    ui_.text(t, x, r.y + (r.h - ui_.textHeight(s)) * 0.5f, s, c);
}

// Недоступное — не только цветом ×0.45, но и штриховкой (дизайн-
// система, §9; docs/audits/UI_UX_AUDIT_V1.md, И14): приглушённую
// плашку на тёмном фоне от обычной одним цветом не отличить.
void UiSystem::hatchDisabled(const Rect& r, f32 cutDp) {
    ui_.hatch(r.x, r.y, r.w, r.h, layout_.dp(cutDp), layout_.dp(theme::HATCH_STEP_DP),
              layout_.dp(theme::HATCH_WIDTH_DP), withAlpha(theme::Stroke, theme::HATCH_ALPHA));
}

bool UiSystem::drawButton(const Rect& r, const char* label, ButtonTone tone,
                          bool enabled, std::function<void()> onTap)
{
    const int idx = ui_.pushInteractiveRect(
        r, [enabled, tap = std::move(onTap)]() {
            if (!enabled) return;
            audio::events().uiClick();
            if (tap) tap();
        });
    const bool pressed = enabled && ui_.isInteractivePressed(idx);
    // Главная — залита акцентом, как «продолжить» в главном меню:
    // главное действие выглядит одинаково на всех экранах.
    const bool primary = tone == ButtonTone::Primary && enabled;

    const UiColor fill = !enabled ? withAlpha(theme::Panel, theme::ALPHA_DISABLED)
                       : primary  ? (pressed ? theme::AccentPressed : theme::Accent)
                       : (pressed ? theme::Accent : theme::PanelRaised);
    const UiColor edge = !enabled ? withAlpha(theme::Stroke, theme::ALPHA_DISABLED)
                       : (pressed || primary) ? theme::Accent : theme::Stroke;
    ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), fill);
    if (!enabled) hatchDisabled(r, theme::CHAMFER_CELL_DP);
    ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), layout_.dp(theme::STROKE_DP), edge);
    if (label && label[0]) {
        const UiColor tc = !enabled ? theme::TextDisabled
                                    : (pressed || primary ? theme::Ink : theme::TextPrimary);
        const f32 room = r.w - layout_.dp(theme::SPACE_S_DP) * 2.f;
        const f32 ls = ui_.fitScale(label, room, theme::TEXT_BODY);
        const f32 tw = ui_.textWidth(label, ls);
        // Не влезает и самой мелкой ступенью шрифта — в две строки, по
        // пробелу ближе к середине: кнопка в высоту — цель касания, две
        // строки в неё встают («Отменить правки» на 640x360).
        const std::string s(label);
        usize cut = std::string::npos;
        if (tw > room + 0.5f)
            for (usize i = 0; i < s.size(); ++i)
                if (s[i] == ' ' && (cut == std::string::npos ||
                                    std::abs((f32)i - (f32)s.size() * 0.5f) <
                                        std::abs((f32)cut - (f32)s.size() * 0.5f)))
                    cut = i;
        if (cut != std::string::npos) {
            const std::string a = s.substr(0, cut), b = s.substr(cut + 1);
            const f32 s2 = std::min(ui_.fitScale(a, room, theme::TEXT_BODY),
                                    ui_.fitScale(b, room, theme::TEXT_BODY));
            const f32 th = ui_.textHeight(s2), lineGap = layout_.dp(theme::SPACE_XS_DP);
            if (th * 2.f + lineGap <= r.h) {
                const f32 y0 = r.y + (r.h - th * 2.f - lineGap) * 0.5f;
                ui_.text(a, r.x + (r.w - ui_.textWidth(a, s2)) * 0.5f, y0, s2, tc);
                ui_.text(b, r.x + (r.w - ui_.textWidth(b, s2)) * 0.5f, y0 + th + lineGap, s2, tc);
                return pressed;
            }
        }
        ui_.text(label, r.x + (r.w - tw) * 0.5f, r.y + (r.h - ui_.textHeight(ls)) * 0.5f, ls, tc);
    }
    return pressed;
}

bool UiSystem::drawIconButton(const Rect& r, ControlIcon icon, ButtonTone tone,
                              bool enabled, std::function<void()> onTap)
{
    const bool pressed = drawButton(r, nullptr, tone, enabled, std::move(onTap));
    const bool dark = enabled && (pressed || tone == ButtonTone::Primary);
    float uv[4];
    controlIconUv(icon, uv);
    const u32 k = pixelArtScale(std::min(r.w, r.h) * ICON_BUTTON_FRACTION,
                                CONTROL_ICON_PX);
    const f32 is = (f32)(k * CONTROL_ICON_PX);
    // На светлой (нажатой или главной) плашке значок тёмный — как на
    // нажатой круглой кнопке управления.
    const UiColor tint = !enabled ? withAlpha(theme::TextPrimary, theme::ALPHA_DISABLED)
                       : (dark ? theme::Ink : theme::TextPrimary);
    ui_.atlasQuad(uv, std::round(r.x + (r.w - is) * 0.5f),
                  std::round(r.y + (r.h - is) * 0.5f), is, is, tint);
    return pressed;
}

// Кнопка «+»/«−» одного вида на всю игру.
//
// Недоступность показана не только цветом: у выключенной рамка
// тоньше и текст приглушён.
void UiSystem::drawStepper(const Rect& r, const char* label,
                           bool pressed, bool enabled)
{
    const UiColor fill = !enabled ? withAlpha(theme::Panel, theme::ALPHA_DISABLED)
                       : (pressed ? theme::Accent : theme::PanelRaised);
    const UiColor edge = !enabled ? withAlpha(theme::Stroke, theme::ALPHA_DISABLED)
                       : (pressed ? theme::AccentPressed : theme::Stroke);
    ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), fill);
    if (!enabled) hatchDisabled(r, theme::CHAMFER_CELL_DP);
    ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
                    layout_.dp(enabled ? theme::STROKE_SELECTED_DP
                                       : theme::STROKE_DP), edge);

    const f32 tw = ui_.textWidth(label, theme::TEXT_TITLE);
    ui_.text(label, r.x + (r.w - tw) * 0.5f,
             r.y + (r.h - ui_.textHeight(theme::TEXT_TITLE)) * 0.5f,
             theme::TEXT_TITLE,
             !enabled ? theme::TextDisabled
                      : (pressed ? theme::Ink : theme::TextPrimary));
}

// ============================================================
// Миры: список, создание, удаление
// ============================================================
//
// Мир был один и создавался молча при запуске. Выбрать другой,
// назвать свой или расстаться со старым было нечем: девять слотов
// сохранения показывали «World A1B2C3D4» и умели только «сохранить»
// и «загрузить».
//
// Здесь мир становится вещью, о которой игрок знает: у него есть имя,
// его открывают из списка, его удаляют с вопросом и его можно унести
// файлом.


std::string UiSystem::fitText(const std::string& text, f32 maxW, f32 scale) const {
    if (ui_.textWidth(text, scale) <= maxW) return text;
    std::string t = text;
    while (!t.empty()) {
        // Отрезаем по букве, а не по байту: названия бывают кириллицей,
        // и половина буквы — это мусор на экране.
        while (!t.empty() && ((u8)t.back() & 0xC0u) == 0x80u) t.pop_back();
        if (!t.empty()) t.pop_back();
        if (ui_.textWidth(t + "..", scale) <= maxW) return t + "..";
    }
    return std::string();
}

// ============================================================
// Экранная клавиатура
// ============================================================
//
// Своя, а не системная: системную поднимают через JNI и InputMethod,
// а её ответ приходит в другом потоке и другим событием. Здесь же
// набирают два коротких поля, и ради них тащить половину Android в
// игровой цикл незачем.
void UiSystem::drawKeyboard(Rect area) {
    if (area.h <= 0.f || area.w <= 0.f) return;

    // Раскладка берётся у общей функции, а не считается здесь: по ней
    // же проверка и нажимает клавиши. Две копии одних правил
    // расходятся молча — палец попадает мимо, и ввода просто нет.
    const KeyboardLayout L = keyboardLayout(
        keyPage, area, layout_.dp(theme::SPACE_XS_DP),
        layout_.dp(theme::TOUCH_MIN_DP));

    auto keyCap = [&](Rect r, const char* label, bool service,
                      std::function<void()> onClick)
    {
        const int idx = ui_.pushInteractiveRect(r, std::move(onClick));
        const bool pressed = ui_.isInteractivePressed(idx);
        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
                 pressed ? theme::Accent
                         : (service ? theme::Panel : theme::PanelRaised));
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), layout_.dp(theme::STROKE_DP),
                        theme::Stroke);
        const f32 tw = ui_.textWidth(label, theme::TEXT_LABEL);
        ui_.text(label, r.x + (r.w - tw) * 0.5f,
                 r.y + (r.h - ui_.textHeight(theme::TEXT_LABEL)) * 0.5f,
                 theme::TEXT_LABEL, pressed ? theme::Ink : theme::TextPrimary);
    };

    for (u32 row = 0; row < keyRowCount(keyPage); ++row) {
        const u32 count = keysInRow(keyPage, row);
        for (u32 col = 0; col < count; ++col) {
            const u32 cp = keyAt(keyPage, row, col);
            char label[4] = {};
            if (cp < 0x80) {
                label[0] = (char)cp;
            } else {
                label[0] = (char)(0xC0 | (cp >> 6));
                label[1] = (char)(0x80 | (cp & 0x3F));
            }
            keyCap(L.keyRect(row, col), label, false,
                   [this, cp]() { activeField().insert(cp); });
        }
    }

    keyCap(L.pageRect(), keyPageName(nextKeyPage(keyPage)), true,
           [this]() { keyPage = nextKeyPage(keyPage); });
    keyCap(L.spaceRect(), "\xE2\x90\xA3", true,
           [this]() { activeField().insert((u32)' '); });
    keyCap(L.backspaceRect(), "\xE2\x86\x90", true,
           [this]() { activeField().backspace(); });
}

// ============================================================
// Toast
// ============================================================
// Кнопка закрытия одного вида на всю игру.
//
// Была написана семью одинаковыми копиями
// `Rect close{ screenW - 90, 74, 80, 50 }` — 20 dp по высоте при
// норме 48. Совпадение, а не правило: любая из семи могла разъехаться
// с остальными, и заметить это было бы негде.
void UiSystem::drawCloseButton(std::function<void()> onClose) {
    drawCloseButtonAt(layout_.closeButton(), std::move(onClose));
}

void UiSystem::drawCloseButtonAt(const Rect& r, std::function<void()> onClose) {
    // Открытие экрана щёлкало, закрытие — нет: uiBack() был написан и
    // ни разу не позван. Здесь единственная кнопка закрытия на все
    // экраны, поэтому звук ставится один раз и на все сразу.
    const int idx = ui_.pushInteractiveRect(
        r, [close = std::move(onClose)]() {
            audio::events().uiBack();
            if (close) close();
        });
    const bool pressed = ui_.isInteractivePressed(idx);

    ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), pressed ? theme::Danger : theme::PanelRaised);
    ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), layout_.dp(theme::STROKE_DP),
                    pressed ? theme::Danger : theme::Stroke);

    // Крест — ступенью заголовка и основным цветом: мелкий серый «X»
    // в углу искали глазами. Ширина — по закрашенным столбцам, без
    // пустого межбуквенного за буквой, иначе крест не по центру.
    const f32 xs = theme::TEXT_TITLE;
    const f32 tw = ui_.textWidth("X", xs) - ui_.glyphPx(xs);
    ui_.text("X", r.x + (r.w - tw) * 0.5f,
             r.y + (r.h - ui_.textHeight(xs)) * 0.5f,
             xs, theme::TextPrimary);
}

// ============================================================
// Модальное подтверждение
// ============================================================
//
// Выход из игры срабатывал сразу: несохранённый прогресс терялся без
// вопроса. То же относится к удалению и перезаписи сохранения.
//
// Модальность здесь не украшение. Попадание ищется среди
// прямоугольников с конца, то есть выигрывает нарисованный позже; но
// касание МИМО окна нашло бы кнопку под ним. Поэтому первым кладём
// прямоугольник во весь экран — он глушит всё, что снаружи.
void UiSystem::askQuit() {
    // Вопросом, а кнопка — глаголом (GAPUI-002): прежде окно повторяло
    // «Выход» и в вопросе, и на кнопке.
    askConfirm(T(StrKey::Menu_QuitAsk), T(StrKey::Menu_QuitYes),
               [this]() { if (onQuit) onQuit(); });
}

// ============================================================
// Меню клавиатурой и геймпадом (К5, W6)
// ============================================================

bool UiSystem::menuNavActive() const {
    if (bootScreen.active()) return false;
    return confirm.active || atMainMenu || screen != Screen::Hud;
}

void UiSystem::pickDefaultFocus() {
    // Главное место экрана: у вопроса — «Отмена» (безопасное), у
    // главного меню — «Продолжить», у прочих — первое нажимаемое в
    // области содержимого, по строкам сверху и слева направо. Строка
    // заголовка (закрыть, сброс) — последней: в неё уходят нарочно.
    if (confirm.active) { ui_.setFocus(confirmButtonRect(0)); return; }
    if (screen == Screen::MainMenu) { ui_.setFocus(mainMenuLayout().buttons[0]); return; }
    const auto rects = ui_.interactiveRects();
    const Rect area = layout_.menuArea();
    int best = -1, any = -1;
    auto before = [&](const Rect& a, const Rect& b) {
        const f32 tol = layout_.dp(theme::SPACE_S_DP);
        return a.y < b.y - tol || (std::fabs(a.y - b.y) <= tol && a.x < b.x);
    };
    for (usize i = 0; i < rects.size(); ++i) {
        if (!ui_.focusable(i)) continue;
        const Rect& r = rects[i];
        if (any < 0 || before(r, rects[(usize)any])) any = (int)i;
        const f32 cy = r.y + r.h * 0.5f;
        if (cy < area.y) continue;
        if (best < 0 || before(r, rects[(usize)best])) best = (int)i;
    }
    if (best < 0) best = any;
    if (best >= 0) ui_.setFocus(rects[(usize)best]);
}

void UiSystem::updateFocus() {
    if (screen != focusScreen_ || atMainMenu != focusMainMenu_ || confirm.active != focusConfirm_) {
        focusScreen_ = screen;
        focusMainMenu_ = atMainMenu;
        focusConfirm_ = confirm.active;
        ui_.clearFocus();
        pendingNav_ = -1;
    }
    if (!menuNavActive()) { ui_.clearFocus(); return; }
    ui_.resolveFocus();
    if (ui_.focusVisible() && !ui_.hasFocus()) pickDefaultFocus();
    if (pendingNav_ >= 0) {
        const auto d = (NavDir)pendingNav_;
        pendingNav_ = -1;
        ui_.moveFocus(d);
    }
    if (ui_.focusVisible()) scrollFocusIntoView();
}

void UiSystem::scrollFocusIntoView() {
    Rect full;
    if (!ui_.focusClipped(full)) return;
    const f32 cx = full.x + full.w * 0.5f;
    for (const ScrollMark& m : scrollMarks_) {
        if (!m.scroll || cx < m.view.x || cx > m.view.x + m.view.w) continue;
        if (full.y + full.h < m.view.y || full.y > m.view.y + m.view.h) continue;
        f32 d = 0.f;
        if (full.y < m.view.y) d = full.y - m.view.y;
        else if (full.y + full.h > m.view.y + m.view.h) d = full.y + full.h - (m.view.y + m.view.h);
        if (d == 0.f) return;
        const f32 before = m.scroll->offset;
        m.scroll->offset = std::clamp(before + d, 0.f, std::max(0.f, m.scroll->maxOffset));
        m.scroll->velocity = 0.f;
        const f32 moved = m.scroll->offset - before;
        // Зона уедет вместе со списком — фокус ждёт её на новом месте.
        ui_.setFocus({ full.x, full.y - moved, full.w, full.h });
        return;
    }
}

bool UiSystem::scrollUnderFocus(NavDir d) {
    if (d != NavDir::Up && d != NavDir::Down) return false;
    const Rect f = ui_.focusRect();
    const f32 cx = f.x + f.w * 0.5f, cy = f.y + f.h * 0.5f;
    for (const ScrollMark& m : scrollMarks_) {
        if (!m.scroll || !m.view.contains(cx, cy)) continue;
        const f32 step = (f.h + layout_.dp(theme::SPACE_S_DP)) * (d == NavDir::Down ? 1.f : -1.f);
        const f32 before = m.scroll->offset;
        m.scroll->offset = std::clamp(before + step, 0.f, std::max(0.f, m.scroll->maxOffset));
        m.scroll->velocity = 0.f;
        const f32 moved = m.scroll->offset - before;
        if (moved == 0.f) return false;
        ui_.setFocus({ f.x, f.y - moved, f.w, f.h });
        pendingNav_ = (i32)d;
        return true;
    }
    return false;
}

bool UiSystem::navigate(NavDir d) {
    if (!menuNavActive()) return false;
    // Взятый элемент раскладки идёт за стрелками, фокус стоит.
    if (screen == Screen::ButtonLayout && layoutGrab_) {
        layoutNudge(d);
        return true;
    }
    if (!ui_.focusVisible() || !ui_.hasFocus()) {
        ui_.setFocusVisible(true);
        if (!ui_.hasFocus()) pickDefaultFocus();
        return ui_.hasFocus();
    }
    if ((d == NavDir::Left || d == NavDir::Right) && ui_.adjustFocus(d == NavDir::Left ? -1 : 1))
        return true;
    if (ui_.moveFocus(d)) return true;
    return scrollUnderFocus(d);
}

bool UiSystem::activateFocus() {
    if (!menuNavActive()) return false;
    if (!ui_.focusVisible() || !ui_.hasFocus()) {
        ui_.setFocusVisible(true);
        if (!ui_.hasFocus()) pickDefaultFocus();
        return ui_.hasFocus();
    }
    pressSource_ = navSource_ == NavSource::Pad ? PressSource::Pad : PressSource::Keys;
    return ui_.activateFocus();
}

bool UiSystem::focusStep(Rect from, NavDir d, Rect& to) {
    const bool had = ui_.hasFocus();
    const Rect was = ui_.focusRect();
    ui_.setFocus(from);
    const bool ok = ui_.moveFocus(d);
    to = ui_.focusRect();
    if (had) ui_.setFocus(was); else ui_.clearFocus();
    return ok;
}

bool UiSystem::hasTabs() const {
    return !confirm.active && (screen == Screen::Settings || screen == Screen::Trade);
}

bool UiSystem::cycleTab(int dir) {
    if (!hasTabs()) return false;
    const int step = dir < 0 ? -1 : 1;
    if (screen == Screen::Settings) {
        const int n = (int)SettingsTab::Count;
        settingsTab = (SettingsTab)(((int)settingsTab + n + step) % n);
        settingsScroll.offset = 0.f;
        return true;
    }
    if (screen == Screen::Trade) {
        tradeCtx.tab = (tradeCtx.tab + 2 + step) % 2;
        return true;
    }
    return false;
}

void UiSystem::drawFocusRing() {
    if (!ui_.focusVisible() || !ui_.hasFocus() || !menuNavActive()) return;
    const Rect r = ui_.focusRect();
    // Светлая рамка снаружи зоны: акцентом уже отмечены выбранная
    // вкладка, ячейка и главная кнопка — фокус от них отличается.
    const f32 o = layout_.dp(theme::SPACE_XS_DP);
    ui_.cutRectOutline(r.x - o, r.y - o, r.w + o * 2.f, r.h + o * 2.f,
                       layout_.dp(theme::CHAMFER_CELL_DP), layout_.dp(theme::STROKE_SELECTED_DP),
                       theme::TextPrimary);
}

// ---- Подсказки кнопок (К5, W6) ----
//
// Значки — свои, векторные. Кнопка лица — по МЕСТУ в ромбе из
// четырёх (нижняя — выбрать, правая — назад), а не буквой или
// фигурой производителя: место у кнопки одно на любом геймпаде, а
// буквы и значки у каждого производителя свои — и чужие (CLAUDE.md,
// «Оригинальность»). Плечевые — плашками L1 и R1, клавиши — плашкой с
// надписью самой клавиши.
namespace {

enum class HintGlyph : u8 { FaceSouth, FaceEast, Shoulders, DpadSides, Key };

struct NavHint {
    HintGlyph glyph;
    std::string key;     ///< надпись клавиши (HintGlyph::Key)
    std::string label;   ///< что сделает
};

bool overlaps(const Rect& a, const Rect& b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

} // namespace

void UiSystem::drawNavHints() {
    navHintsRect_ = {};
    if (!ui_.focusVisible() || !ui_.hasFocus() || !menuNavActive()) return;
    // Окну отладки подсказки ни к чему (инструмент разработчика, строки
    // до самого низа), открытой экранной клавиатуре — тоже: её клавиши
    // занимают низ, а «назад» её и так прячет.
    if (screen == Screen::Debug || (textEntryActive() && newWorldKeyboard)) return;

    const bool pad = navSource_ == NavSource::Pad;
    std::vector<NavHint> hints;
    hints.push_back({ pad ? HintGlyph::FaceSouth : HintGlyph::Key, "Enter", T(StrKey::Hint_Select) });
    hints.push_back({ pad ? HintGlyph::FaceEast : HintGlyph::Key, "Esc", T(StrKey::Back) });
    if (hasTabs())
        hints.push_back({ pad ? HintGlyph::Shoulders : HintGlyph::Key, T(StrKey::Key_Tab), T(StrKey::Hint_Tabs) });
    if (ui_.focusAdjustable())
        hints.push_back({ pad ? HintGlyph::DpadSides : HintGlyph::Key, "← →", T(StrKey::Hint_Adjust) });

    // Подписи — не мельче Label: их читают, а не угадывают (аудит UI/UX, И10).
    const f32 scale = theme::TEXT_LABEL;
    const f32 th = ui_.textHeight(scale);
    const f32 box = std::round(th * 1.4f);
    const f32 gapS = layout_.dp(theme::SPACE_XS_DP), gapL = layout_.dp(theme::SPACE_M_DP);
    const f32 padX = layout_.dp(theme::SPACE_S_DP), padY = layout_.dp(2.f);
    const f32 line = layout_.dp(1.f);
    auto plateW = [&](const std::string& t) { return ui_.textWidth(t, scale) + gapS * 2.f; };
    auto glyphW = [&](const NavHint& h) {
        switch (h.glyph) {
            case HintGlyph::Shoulders: return plateW("L1") + gapS + plateW("R1");
            case HintGlyph::Key:       return std::max(box, plateW(h.key));
            default:                   return box;
        }
    };
    f32 w = padX * 2.f;
    for (usize i = 0; i < hints.size(); ++i)
        w += glyphW(hints[i]) + gapS + ui_.textWidth(hints[i].label, scale)
           + (i + 1 < hints.size() ? gapL : 0.f);
    const f32 h = box + padY * 2.f;

    // Место — первое, где полоса не ложится ни на одну зону касания
    // (и на рамку фокуса вокруг неё): под листом меню по середине, в
    // правом нижнем углу, в правом верхнем. Нигде нельзя — подсказок
    // нет: закрыть кнопку хуже, чем не подсказать.
    // У главного меню листа нет — полоса под его столбцом, у кнопок.
    const Rect sheet = layout_.menuSheet();
    const f32 cx = (layout_.safeLeft() + layout_.safeRight()) * 0.5f;
    const bool mainMenu = screen == Screen::MainMenu && !confirm.active;
    const Rect column = mainMenu ? mainMenuLayout().panel : Rect{ cx, 0.f, 0.f, 0.f };
    const Rect cand[] = {
        mainMenu ? Rect{ column.x + (column.w - w) * 0.5f, layout_.safeBottom() - h, w, h }
                 : Rect{ cx - w * 0.5f, std::min(sheet.y + sheet.h + padY, layout_.safeBottom() - h), w, h },
        { layout_.safeRight() - w, layout_.safeBottom() - h, w, h },
        { layout_.safeRight() - w, layout_.safeTop(), w, h },
    };
    // Рамка фокуса выходит за свою зону — запас только ей: вокруг
    // прочих зон рамки нет.
    const f32 ring = layout_.dp(theme::SPACE_XS_DP) + layout_.dp(theme::STROKE_SELECTED_DP);
    const Rect f = ui_.focusRect();
    const Rect focusRing{ f.x - ring, f.y - ring, f.w + ring * 2.f, f.h + ring * 2.f };
    const std::vector<Rect> zones = ui_.interactiveRects();
    const Rect* at = nullptr;
    for (const Rect& c : cand) {
        if (c.x < layout_.safeLeft() - 0.5f || c.x + c.w > layout_.safeRight() + 0.5f) continue;
        bool free = !overlaps(c, focusRing);
        for (usize i = 0; free && i < zones.size(); ++i) free = !overlaps(c, zones[i]);
        if (free) { at = &c; break; }
    }
    if (!at) return;
    const Rect r = *at;
    navHintsRect_ = r;
    ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
                withAlpha(theme::Panel, theme::ALPHA_PANEL));

    const UiColor on = theme::TextPrimary, off = theme::TextSecondary;
    auto plate = [&](const std::string& t, f32 x, f32 y) {
        const f32 pw = plateW(t);
        ui_.cutRectOutline(x, y, pw, box, layout_.dp(theme::CHAMFER_CELL_DP), line, off);
        ui_.text(t, x + gapS, y + (box - th) * 0.5f, scale, on);
        return pw;
    };
    f32 x = r.x + padX;
    const f32 y = r.y + padY;
    for (const NavHint& hn : hints) {
        const f32 gw = glyphW(hn);
        switch (hn.glyph) {
            case HintGlyph::FaceSouth:
            case HintGlyph::FaceEast: {
                // Ромб из четырёх кнопок; нажимать — закрашенная.
                // Кнопки не касаются друг друга даже углами: слитые, они
                // читались крестовиной.
                const f32 d = std::round(box * 0.26f);
                const f32 c0x = x + box * 0.5f, c0y = y + box * 0.5f, rr = box * 0.5f - d * 0.5f;
                const f32 px[4] = { c0x, c0x + rr, c0x, c0x - rr };      // верх, право, низ, лево
                const f32 py[4] = { c0y - rr, c0y, c0y + rr, c0y };
                const int lit = hn.glyph == HintGlyph::FaceSouth ? 2 : 1;
                for (int i = 0; i < 4; ++i) {
                    const f32 bx = std::round(px[i] - d * 0.5f), by = std::round(py[i] - d * 0.5f);
                    if (i == lit) ui_.rect(bx, by, d, d, on);
                    else          ui_.rectOutline(bx, by, d, d, line, off);
                }
                break;
            }
            case HintGlyph::Shoulders: {
                const f32 lw = plate("L1", x, y);
                plate("R1", x + lw + gapS, y);
                break;
            }
            case HintGlyph::DpadSides:
                // Крестовина: стороны влево и вправо закрашены.
                drawDpadGlyph(x, y, box, DPAD_LEFT | DPAD_RIGHT, on, off);
                break;
            case HintGlyph::Key:
                plate(hn.key, x + (gw - plateW(hn.key)) * 0.5f, y);
                break;
        }
        x += gw + gapS;
        ui_.text(hn.label, x, y + (box - th) * 0.5f, scale, off);
        x += ui_.textWidth(hn.label, scale) + gapL;
    }
}

void UiSystem::drawDpadGlyph(f32 x, f32 y, f32 box, u8 lit, UiColor on, UiColor off) {
    const f32 t = std::round(box * 0.32f), line = layout_.dp(1.f);
    const f32 mx = x + (box - t) * 0.5f, my = y + (box - t) * 0.5f;
    const f32 arm = (box - t) * 0.5f;
    ui_.rectOutline(mx, y, t, box, line, off);
    ui_.rectOutline(x, my, box, t, line, off);
    if (lit & DPAD_UP)    ui_.rect(mx, y, t, arm, on);
    if (lit & DPAD_DOWN)  ui_.rect(mx, my + t, t, arm, on);
    if (lit & DPAD_LEFT)  ui_.rect(x, my, arm, t, on);
    if (lit & DPAD_RIGHT) ui_.rect(mx + t, my, arm, t, on);
    // Обе стороны разом — сплошной перекладиной: «влево и вправо».
    if ((lit & (DPAD_LEFT | DPAD_RIGHT)) == (DPAD_LEFT | DPAD_RIGHT)) ui_.rect(mx, my, t, t, on);
}

void UiSystem::drawPadPlayHints() {
    padHintRects_.clear();
    if (screen != Screen::Hud || padOnHud_ || !padPlay_) return;
    const f32 box = std::round(ui_.textHeight(theme::TEXT_LABEL) * 1.4f);
    const f32 gap = layout_.dp(theme::SPACE_S_DP), pad = layout_.dp(theme::SPACE_XS_DP);
    const UiColor on = hudTint(theme::TextPrimary), off = hudTint(theme::TextSecondary);
    // Значок — на своей подложке: поверх мира без неё не читается.
    auto glyph = [&](f32 x, f32 y, u8 lit) {
        padHintRects_.push_back({ x - pad, y - pad, box + pad * 2.f, box + pad * 2.f });
        ui_.cutRect(x - pad, y - pad, box + pad * 2.f, box + pad * 2.f,
                    layout_.dp(theme::CHAMFER_CELL_DP), hudTint(withAlpha(theme::Panel, theme::ALPHA_PANEL)));
        drawDpadGlyph(x, y, box, lit, on, off);
    };
    // Пояс: ←/→ — слева от первой ячейки.
    if (!layout_.menuOverHotbar()) {
        const Rect first = layout_.hotbarSlot(0, false);
        glyph(first.x - gap - pad - box, first.y + (first.h - box) * 0.5f, DPAD_LEFT | DPAD_RIGHT);
    }
    if (layout_.hudCompact()) return;
    // Сумка: ↓ — под её кнопкой: ниже столбца навигации край свободен.
    const Rect bag = layout_.navButton(1);
    glyph(bag.x + (bag.w - box) * 0.5f, bag.y + bag.h + gap + pad, DPAD_DOWN);
    if (cfg::settingsConst().showMinimap) {
        // Карта: ↑ — у нижнего края миникарты, со стороны середины
        // экрана: у левши миникарта зеркальна.
        const Rect m = layout_.minimap();
        const bool right = m.x + m.w * 0.5f < (f32)screenW_ * 0.5f;
        glyph(right ? m.x + m.w - pad - box : m.x + pad, m.y + m.h + gap + pad, DPAD_UP);
    }
}

f32 UiSystem::confirmNeedW() const {
    if (confirm.question.empty()) return 0.f;
    return ui_.textWidth(confirm.question, theme::TEXT_TITLE)
         + layout_.dp(theme::PANEL_PAD_DP) * 2.f;
}

void UiSystem::drawScreenScrim(u8 alpha) {
    ui_.rect(0, 0, (f32)screenW_, (f32)screenH_, withAlpha(theme::Ink, alpha));
    scrimDrawn_ = true;
}

void UiSystem::drawConfirm() {
    if (!confirm.active) return;

    drawScreenScrim(theme::ALPHA_SCRIM);
    // Глушитель — крышкой: касания под окном не доходят до экрана за ним.
    ui_.pushCover({ 0.f, 0.f, (f32)screenW_, (f32)screenH_ });

    const f32 needW = confirmNeedW();
    const Rect p = layout_.confirmPanel(needW);
    ui_.cutRect(p.x, p.y, p.w, p.h, layout_.dp(theme::CHAMFER_PANEL_DP), theme::Panel);
    ui_.cutRectOutline(p.x, p.y, p.w, p.h, layout_.dp(theme::CHAMFER_PANEL_DP),
                    layout_.dp(theme::STROKE_SELECTED_DP), theme::Danger);

    if (!confirm.question.empty()) {
        // Вопрос длиннее панели — в несколько строк тем же крупным
        // шрифтом, пока строки помещаются над кнопками: место под ними в
        // окне есть («Крайние настройки могут критически снизить…» одной
        // строкой ужимался до мелкого). Не помещаются (имя мира без
        // пробелов) — одной строкой мельче, как любая подпись, а не за
        // рамку.
        const f32 pad = layout_.dp(theme::PANEL_PAD_DP);
        const f32 maxW = p.w - pad * 2.f;
        const f32 room = layout_.confirmButton(0, needW).y - p.y - pad * 2.f;
        f32 ts = theme::TEXT_TITLE;
        std::vector<std::string> lines;
        if (ui_.textWidth(confirm.question, ts) > maxW) {
            lines = ui_.wrappedLines(confirm.question, maxW, ts);
            bool fits = (f32)lines.size() * ui_.lineStep(ts) <= room;
            for (const std::string& l : lines) fits = fits && ui_.textWidth(l, ts) <= maxW;
            if (!fits) lines.clear();
        }
        if (lines.empty()) {
            ts = ui_.fitScale(confirm.question, maxW, theme::TEXT_TITLE);
            lines = { confirm.question };
        }
        f32 y = p.y + pad;
        for (const std::string& l : lines) {
            ui_.text(l, p.x + (p.w - ui_.textWidth(l, ts)) * 0.5f, y, ts, theme::TextPrimary);
            y += ui_.lineStep(ts);
        }
    }

    struct Btn { const char* label; bool danger; };
    const Btn btns[2] = {
        { T(StrKey::Cancel), false },
        { confirm.yesLabel ? confirm.yesLabel : T(StrKey::Ok), true },
    };

    for (u32 i = 0; i < 2; ++i) {
        const Rect r = layout_.confirmButton(i, needW);
        const bool isYes = (i == 1);
        const int idx = ui_.pushInteractiveRect(r, [this, isYes]() {
            auto act = confirm.onYes;
            confirm = Confirm{};
            if (isYes && act) act();
        });
        const bool pressed = ui_.isInteractivePressed(idx);

        const UiColor accent = btns[i].danger ? theme::Danger : theme::Stroke;
        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
                 pressed ? accent : theme::PanelRaised);
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
                        layout_.dp(btns[i].danger ? theme::STROKE_SELECTED_DP
                                                  : theme::STROKE_DP),
                        accent);
        const f32 tw = ui_.textWidth(btns[i].label, theme::TEXT_BODY);
        ui_.text(btns[i].label, r.x + (r.w - tw) * 0.5f,
                 r.y + (r.h - ui_.textHeight(theme::TEXT_BODY)) * 0.5f,
                 theme::TEXT_BODY,
                 pressed ? theme::TextPrimary
                         : (btns[i].danger ? theme::Danger : theme::TextPrimary));
    }
}

void UiSystem::drawNoticeMark(f32 x, f32 y, f32 w, f32 h, theme::NoticeKind kind, u8 a, bool right) {
    const f32 mark = layout_.dp(JOURNAL_MARK_DP);
    const UiColor tone = theme::noticeColor(kind);
    const f32 mw = kind == theme::NoticeKind::Danger ? mark * 2.f : mark;
    ui_.rect(right ? x + w - mw : x, y, mw, h, withAlpha(tone, a));
    if (kind == theme::NoticeKind::Good) {
        // Не тоньше двух пикселей: на 160 dpi половина метки — 1,5 px.
        const f32 thin = std::max(2.f, mark * 0.5f), off = mark + thin;
        ui_.rect(right ? x + w - off - thin : x + off, y, thin, h, withAlpha(tone, a));
    }
}

void UiSystem::drawJournal() {
    if (notices_.empty()) return;
    const f32 pad  = layout_.dp(theme::SPACE_XS_DP);
    const f32 gap  = pad;
    const f32 mark = layout_.dp(JOURNAL_MARK_DP);
    const f32 step = ui_.lineStep(theme::TEXT_LABEL);
    const Rect area = journalArea();
    const f32 textW = area.w - pad * 3.f - mark;
    if (textW <= 0.f) return;
    // У левши журнал справа — строки прижаты к своему краю.
    const bool right = layout_.mirrored();

    // Снизу вверх: новое — на месте нижней строки, старшие — выше.
    f32 yBottom = area.y + area.h;
    f32 widest = 0.f;
    u32 staying = 0;
    for (usize k = notices_.size(); k-- > 0;) {
        const Notice& n = notices_[k];
        const auto lines = ui_.wrappedLines(n.text, textW, theme::TEXT_LABEL);
        const usize rows = std::max<usize>(1, lines.size());
        const f32 h = (f32)rows * step + pad * 2.f;
        f32 lineW = 0.f;
        for (const auto& l : lines) lineW = std::max(lineW, ui_.textWidth(l, theme::TEXT_LABEL));
        const f32 w = lineW + pad * 3.f + mark;
        if (!n.leaving()) widest = std::max(widest, w);

        // Проявляется — за ANIM_TOAST_IN_S; уходит — вверх на свою
        // высоту и в прозрачность за ANIM_TOAST_OUT_S.
        f32 k01 = std::clamp(n.age / theme::ANIM_TOAST_IN_S, 0.f, 1.f);
        f32 rise = 0.f;
        if (n.leaving()) {
            const f32 t = std::clamp(n.out / theme::ANIM_TOAST_OUT_S, 0.f, 1.f);
            k01 = std::min(k01, 1.f - t);
            rise = t * (h + gap);
        }
        const f32 y = yBottom - h + n.lag - rise;
        // Выше полосы журнала — строка задания и полосы: строка тает,
        // переходя верхний край, а не ложится на них. Кроме двух новых
        // (постановка 3.3.5: не меньше двух строк) — длинные, с
        // переносом, могут выйти выше полосы, но видны.
        const bool keep = !n.leaving() && staying < theme::JOURNAL_LINES_MIN;
        if (!n.leaving()) ++staying;
        if (y < area.y && !keep)
            k01 = std::min(k01, std::clamp(1.f - (area.y - y) / h, 0.f, 1.f));
        const u8 a = (u8)(255.f * k01);
        const f32 x = right ? area.x + area.w - w : area.x;
        yBottom -= h + gap;
        if (a == 0) continue;

        // Подложка — прозрачностью HUD из настроек, как у всех плашек;
        // у края — метка тона: вид события виден и боковым зрением. И не
        // только цветом (§9; аудит AA-готовности, UXF-005): в сером три
        // тона сливались. Второй признак — форма метки: рядовое — тонкая
        // полоса, хорошее — двойная, опасное — вдвое толще. Все — в
        // отступе до текста.
        const UiColor tone = theme::noticeColor(n.kind);
        ui_.rect(x, y, w, h, hudTint(withAlpha(theme::Panel, (u8)(a * 0.88f))));
        drawNoticeMark(x, y, w, h, n.kind, a, right);
        f32 ty = y + pad + (step - ui_.textHeight(theme::TEXT_LABEL)) * 0.5f;
        const f32 tx = right ? x + pad : x + mark + pad * 2.f;
        for (const auto& l : lines) {
            ui_.text(l, tx, ty, theme::TEXT_LABEL, withAlpha(tone, a));
            ty += step;
        }
    }

    // Общий таймер — полоска под нижней строкой: полна при новом
    // событии и утекает; истекла — уходит верхняя строка.
    if (widest > 0.f && journalTimer_ > 0.f) {
        const f32 bw = widest * std::clamp(journalTimer01(), 0.f, 1.f);
        const f32 bh = std::max(1.f, layout_.dp(2.f));
        const f32 bx = right ? area.x + area.w - bw : area.x;
        ui_.rect(bx, area.y + area.h + pad * 0.5f, bw, bh,
                 hudTint(withAlpha(theme::TextSecondary, 200)));
    }
}

// ============================================================
// Строка состояния окна
// ============================================================
//
// Журнал событий рисуется под окнами (решение автора 16 октября 2026),
// и то, что сказано при открытом окне — путь выгруженного мира,
// «сохранено», отказ торговца, цена синхронизации в настройках, — под
// окном не видно. Окно показывает последнее событие само: в строке
// заголовка, где между заголовком и кнопками справа свободно; в
// главном меню — в ряду версии, над миром.
void UiSystem::drawWindowStatus() {
    windowStatusRect_ = Rect{};
    if (screen == Screen::Hud || screen == Screen::ButtonLayout ||
        screen == Screen::Presentation || notices_.empty())
        return;
    // Последнее событие журнала. Уходит — тает вместе со строкой журнала,
    // а не пропадает раньше неё.
    const Notice& n = notices_.back();

    const f32 gap = layout_.dp(theme::SPACE_L_DP);
    Rect band{};
    if (statusBand_.w > 0.f) {
        // Окно без строки заголовка отдало место само (разговор).
        band = statusBand_;
    } else if (titleTextRight_ >= 0.f) {
        // Кнопки строки заголовка («новый мир», «сортировать», закрыть)
        // и отмеченные не-кнопки (takeTitleRow) — строка до первой из
        // них правее заголовка. Что заходит на место строки слева — то
        // лежит прямо за заголовком, и строке там места нет.
        const Rect t = layout_.menuTitle();
        const f32 x0 = titleTextRight_ + gap;
        f32 x1 = t.x + t.w;
        auto obstacle = [&](const Rect& r) {
            if (r.w <= 0.f || r.h <= 0.f || r.x + r.w <= x0) return;
            if (r.y >= t.y + t.h || r.y + r.h <= t.y) return;
            x1 = std::min(x1, r.x < x0 ? x0 : r.x - gap);
        };
        for (const Rect& r : ui_.interactiveRects()) obstacle(r);
        for (const Rect& r : titleRowTaken_) obstacle(r);
        band = { x0, t.y, x1 - x0, t.h };
    } else if (screen == Screen::MainMenu) {
        const MainMenuLayout L = mainMenuLayout();
        band = L.version;
        if (!gameVersion.empty() && band.w > 0.f) {
            const f32 vs = ui_.fitScale(gameVersion, band.w, theme::TEXT_CAPTION);
            band.w -= ui_.textWidth(gameVersion, vs) + gap;
        }
    }
    if (band.w < layout_.dp(WINDOW_STATUS_MIN_W_DP) || band.h <= 0.f) return;

    // Строкой подписи; не помещается — до трёх строк, тесно и так —
    // мельче; всё равно длиннее — последняя строка с «..».
    const f32 pad  = layout_.dp(theme::SPACE_XS_DP);
    const f32 mark = layout_.dp(JOURNAL_MARK_DP);
    const f32 textW = band.w - pad * 3.f - mark;
    auto rowsFit = [&](f32 sc) {
        return std::max(1, (i32)((band.h - pad * 2.f) / ui_.lineStep(sc)));
    };
    f32 scale = theme::TEXT_LABEL;
    auto lines = ui_.wrappedLines(n.text, textW, scale);
    if ((i32)lines.size() > std::min(3, rowsFit(scale))) {
        scale = theme::TEXT_CAPTION;
        lines = ui_.wrappedLines(n.text, textW, scale);
    }
    const usize maxRows = (usize)std::min(3, rowsFit(scale));
    if (lines.size() > maxRows) {
        // Хвост — в «..» последней строки: полностью событие — в
        // журнале, когда окно закроют.
        std::string last = lines[maxRows - 1];
        for (usize k = maxRows; k < lines.size(); ++k) last += " " + lines[k];
        lines.resize(maxRows);
        lines.back() = fitText(last, textW, scale);
    }
    if (lines.empty()) return;

    f32 lineW = 0.f;
    for (const auto& l : lines) lineW = std::max(lineW, ui_.textWidth(l, scale));
    const f32 step = ui_.lineStep(scale);
    const f32 h = std::min(band.h, (f32)lines.size() * step + pad * 2.f);
    const Rect r{ band.x, band.y + (band.h - h) * 0.5f, lineW + pad * 3.f + mark, h };
    windowStatusRect_ = r;

    f32 k01 = std::clamp(n.age / theme::ANIM_TOAST_IN_S, 0.f, 1.f);
    if (n.leaving()) k01 = std::min(k01, 1.f - std::clamp(n.out / theme::ANIM_TOAST_OUT_S, 0.f, 1.f));
    const u8 a = (u8)(255.f * k01);
    const UiColor tone = theme::noticeColor(n.kind);
    ui_.rect(r.x, r.y, r.w, r.h, withAlpha(theme::Panel, (u8)(a * theme::ALPHA_PANEL / 255)));
    ui_.rect(r.x, r.y, mark, r.h, withAlpha(tone, a));
    f32 ty = r.y + pad + (step - ui_.textHeight(scale)) * 0.5f;
    for (const auto& l : lines) {
        ui_.text(l, r.x + mark + pad * 2.f, ty, scale, withAlpha(tone, a));
        ty += step;
    }
}

void UiSystem::destroy() {
    renderer_.destroy();
}

} // namespace ui
