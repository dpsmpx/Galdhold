/**
 * @file ui_system.cpp
 * @brief Интерфейс: immediate-mode UI поверх Vulkan, HUD, меню.
 */
#include "ui_system.h"
#include "game_atlas.h"
#include "hud_layout.h"
#include "slider.h"
#include "hud_resources.h"
#include "font_data.h"
#include "../combat/weapon.h"
#include "../combat/resonance.h"
#include "../combat/enchantment.h"
#include "../combat/components.h"
#include "../combat/hurt_marks.h"
#include "../progression/progression.h"
#include "../progression/skill_tree.h"
#include "../quests/quest.h"
#include "../quests/quest_def.h"
#include "../quests/story.h"
#include "../npc/dialogue.h"
#include "../npc/npc_def.h"
#include "../factions/faction.h"
#include "../items/item_def.h"
#include "../items/item_use.h"
#include "../items/item_pickup.h"
#include "../items/tools.h"
#include "../trade/trade.h"
#include "../world/enchant_altar.h"
#include "../world/gen_layers.h"
#include "../world/world_spec.h"
#include "../config/settings.h"
#include "../config/localization.h"
#include "../audio/audio_events.h"
#include "../ecs/components.h"
#include "../core/log.h"
#include "../platform/assets.h"
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <functional>
#include <string>
#include <vector>

namespace ui {

using namespace progression;
namespace cfg = config;
using cfg::StrKey;
using cfg::T;

static const char* gMonthNames[12] = {
    "Jan","Feb","Mar","Apr","May","Jun",
    "Jul","Aug","Sep","Oct","Nov","Dec"
};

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

/// Раскладка пересобирается только здесь: и отрисовка, и касание
/// обязаны видеть одни и те же числа. Раньше каждая сторона считала
/// свои, и на 1280x720 они расходились на 191 точку.
void UiSystem::rebuildLayout() {
    const auto m = theme::Metrics::fromDensityDpi(
        densityDpi_, cfg::settingsConst().uiScale);
    // Безопасная зона пока нулевая: система сама держит окно вне
    // выреза, пока манифест не просит SHORT_EDGES. Место для неё
    // заведено, чтобы правка была в одном месте, а не в четырнадцати.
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
    layout_ = HudLayout((f32)screenW_, (f32)screenH_, m, SafeInsets{},
                        !cfg::settingsConst().joystickLeftHanded);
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
    // Передаём в ui-context (для активного указателя и hit-тестов).
    return ui_.handleTouch(id, px, py, phase);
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
// Уведомления
// ============================================================
//
// Слот был один, и новое сообщение затирало предыдущее: «предмет
// получен» стирало «задание выполнено». Теперь очередь с приоритетом.
void UiSystem::notify(const std::string& text, theme::NotifyPriority p) {
    if (text.empty()) return;

    // Повтор того же текста не множится, а продлевается: подбор
    // десяти предметов подряд не должен занимать весь экран.
    for (auto& n : notices_) {
        if (n.text != text) continue;
        n.timeLeft = theme::notifyDuration(p);
        n.priority = p;
        return;
    }

    notices_.push_back({ text, p, theme::notifyDuration(p), 0.f });

    // Важное вперёд. Порядок устойчивый: при равном приоритете
    // остаётся тот, что пришёл раньше.
    std::stable_sort(notices_.begin(), notices_.end(),
                     [](const Notice& a, const Notice& b) {
                         return (u8)a.priority > (u8)b.priority;
                     });

    // Очередь не растёт без предела: лишнее рядовое отбрасывается,
    // а важное — нет.
    constexpr usize CAP = 8;
    if (notices_.size() > CAP) notices_.resize(CAP);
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
    for (auto& n : notices_) { n.timeLeft -= dt; n.age += dt; }
    notices_.erase(std::remove_if(notices_.begin(), notices_.end(),
                                  [](const Notice& n) { return n.timeLeft <= 0.f; }),
                   notices_.end());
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
    settingsScroll.tick(dt);
    tradeScroll.tick(dt);
    legalScroll.tick(dt);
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
    if (reg) a.target = reg->stableId((ecs::Entity)tradeCtx.traderEntity);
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
            notify(buf, theme::NotifyPriority::High);
            return;
        }
        notify(cfg::tr("Consumed"), theme::NotifyPriority::Low);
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
            notify(cfg::tr("Inventory full"), theme::NotifyPriority::Normal);
        } else if (r == items::UseResult::NoEffect) {
            notify(cfg::tr("No effect"), theme::NotifyPriority::Low);
        } else if (r == items::UseResult::Consumed) {
            sayConsumed(o.itemId);
        } else if (r == items::UseResult::Broken) {
            audio::events().uiError();
            notify(cfg::tr("Broken — repair it first"), theme::NotifyPriority::Normal);
        } else if (o.kind == K::TapHotbar) {
            audio::events().uiClick();
        }
        break;
    }
    case K::EquipHotbar:
    case K::SortBag:
        audio::events().uiClick();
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
            audio::events().craft();
            if (o.kind == K::Craft)
                notify(T(StrKey::Notif_Crafted), theme::NotifyPriority::High);
            else
                notify(cfg::tr("Repaired"), theme::NotifyPriority::Normal);
        } else {
            audio::events().uiError();
            setStatus(crafting::statusString((crafting::CraftStatus)o.result));
        }
        break;
    case K::Enchant:
        if ((world::EnchantResult)o.result == world::EnchantResult::Ok)
            audio::events().enchant();
        setStatus(world::enchantResultString((world::EnchantResult)o.result));
        break;
    case K::TradeBuy:
    case K::TradeSell:
        if ((trade::TradeResult)o.result == trade::TradeResult::Ok) audio::events().pickupCoin();
        else                                                         audio::events().uiError();
        setStatus(trade::statusString((trade::TradeResult)o.result));
        break;
    case K::DialogueChoice:
        // Разговор кончился — экран разговора тоже.
        if (!o.dialogueGoesOn && screen == Screen::Dialogue) resetTo(Screen::Hud);
        break;
    case K::SpendAttributes:
        if (o.spent > 0) notify(T(StrKey::Menu_Attributes), theme::NotifyPriority::Low);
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
    actor_ = &player;
    world_ = &world;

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
            drawTouchControls();
            if (loading()) drawLoadingOverlay();
            break;
        case Screen::PauseMenu:
            drawHud(player, world, fps);
            drawPauseMenu(player);
            break;
        case Screen::Inventory:
            drawHud(player, world, fps);
            drawInventory(player);
            break;
        case Screen::Settings:
            drawSettingsScreen(player);
            break;
        case Screen::SkillTree:
            drawHud(player, world, fps);
            drawSkillTreeScreen(player);
            break;
        case Screen::Attributes:
            drawHud(player, world, fps);
            drawAttributesScreen(player);
            break;
        case Screen::Dialogue:
            drawHud(player, world, fps);
            drawDialogueScreen(player, world);
            break;
        case Screen::QuestLog:
            drawHud(player, world, fps);
            drawQuestLogScreen(player);
            break;
        case Screen::Reputation:
            drawHud(player, world, fps);
            drawReputationScreen(player);
            break;
        case Screen::SaveLoad:
            drawHud(player, world, fps);
            drawSaveLoadScreen(player);
            break;
        case Screen::Crafting:
            drawHud(player, world, fps);
            drawCraftingScreen(player);
            break;
        case Screen::Trade:
            drawHud(player, world, fps);
            drawTradeScreen(player);
            break;
        case Screen::Enchant:
            drawHud(player, world, fps);
            drawEnchantScreen(player);
            break;
        case Screen::Worlds:
            drawWorldsScreen();
            break;
        case Screen::NewWorld:
            drawNewWorldScreen();
            break;
        case Screen::IsoSnapshot:
            drawIsoSnapshotScreen();
            break;
        case Screen::GenLayers:
            drawGenLayersScreen();
            break;
        case Screen::Legal:
            drawLegalScreen();
            break;
        case Screen::Debug:
            // Под окном — игра как есть, без HUD: окно его всё равно
            // закрывает, а цифры HUD мешали бы читать свои.
            drawDebugScreen();
            break;
        case Screen::MainMenu:
            drawMainMenu();
            break;
        case Screen::Presentation:
            drawPresentation();
            break;
        case Screen::ButtonLayout: {
            const usize from = ui_.interactiveCount();
            drawHud(player, world, fps);
            ui_.dropInteractives(from);
            drawButtonLayoutEditor();
            break;
        }
    }

    drawDragOverlay();
    drawStatusToast();
    // Подтверждение — поверх всего: оно модальное.
    drawConfirm();
    // Экран загрузки — выше и подтверждения: меню под ним ещё не готово.
    if (bootScreen.active())
        drawLoadingScreen(ui_, layout_.metrics(), (f32)screenW_, (f32)screenH_, bootScreen);

    ui_.endFrame();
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
    ui_.rect(x, y, size, size, selected ? theme::Accent : theme::PanelRaised);
    ui_.rectOutline(x, y, size, size,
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
            ui_.rectOutline(x, y, size, size,
                            layout_.dp(theme::STROKE_SELECTED_DP), theme::Danger);
    }
}

void UiSystem::drawDragOverlay() {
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

    ui_.rect(r.x, r.y, r.w, r.h, hudTint(theme::Panel));
    ui_.rectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::STROKE_DP),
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
    ui_.text(text, r.x, r.y + (r.h - ui_.textHeight(scale)) * 0.5f, scale, c);
}

void UiSystem::drawHud(player::Player& player,
                       world::ChunkManager& /*world*/,
                       f32 fps)
{
    const auto& st = player.controller.state();

    auto drawMenuButton = [&](Rect r, ControlIcon icon,
                              std::function<void()> onClick)
    {
        int idx = ui_.pushInteractiveRect(r, std::move(onClick));
        bool pressed = ui_.isInteractivePressed(idx);
        ui_.rect(r.x, r.y, r.w, r.h,
                 hudTint(pressed ? theme::Accent : theme::Panel));
        ui_.rectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::STROKE_DP),
                        hudTint(pressed ? theme::AccentPressed : theme::Stroke));
        // Значок, а не слово: те же пиксельные значки, что на круглых
        // кнопках, и так же в целом масштабе.
        float uv[4];
        controlIconUv(icon, uv);
        const u32 k = pixelArtScale(std::min(r.w, r.h) * NAV_ICON_FRACTION,
                                    CONTROL_ICON_PX);
        const f32 is = (f32)(k * CONTROL_ICON_PX);
        ui_.atlasQuad(uv, std::round(r.x + (r.w - is) * 0.5f),
                      std::round(r.y + (r.h - is) * 0.5f), is, is,
                      pressed ? rgba(40, 44, 54, 255) : hudTint(COL_WHITE));
    };

    // Кнопок было семь. При нормальном размере касания столбец из
    // семи занял бы 78 % высоты экрана: раскладка была несовместима
    // с размером пальца. Осталось две — пауза и инвентарь, самый
    // частый экран. Всё прочее живёт в паузе, куда ведёт первая.
    //
    // Только на чистом HUD. Под меню они рисовались и ловили касания
    // — а содержимое меню уходит под столбец навигации и ложится на
    // них: правая ячейка сумки накрывала кнопку «сумка», и касание
    // решало, чья она, по порядку в списке. У меню своя кнопка
    // закрытия, навигация под ним не нужна.
    //
    // Подписаны они значками (ui/control_icons.h): словом «МЕНЮ» и
    // «СУМКА» они выбивались из круглых кнопок, у которых подписи
    // тоже стали значками.
    if (!layout_.hudCompact()) {
        drawMenuButton(layout_.navButton(0), ControlIcon::Menu,
                       [this]() { openScreen(Screen::PauseMenu); });
        drawMenuButton(layout_.navButton(1), ControlIcon::Bag,
                       [this]() { openInventory(); });
    }

    drawXpBar(player);
    drawTargetBar();
    drawHudResources(player);
    drawResonanceBar(player);
    drawStatusIcons(player);
    // Где меню заняло место пояса (пауза), пояса нет: тусклые ячейки
    // под кнопками меню читались как часть меню.
    if (!layout_.menuOverHotbar()) drawHotbar(player);

    // Счётчик кадров и координаты — по месту из раскладки, а не по
    // постоянным 180 и 204 точкам от верха: полосы ресурсов считаются
    // от плотности экрана и кончаются кто где, а эти два числа не
    // считались ни от чего и лежали прямо на полосе выносливости.
    // В редакторе раскладки служебной строки нет: она не часть HUD,
    // который раскладывают, а панель редактора встаёт как раз там.
    if (showFps && screen != Screen::ButtonLayout) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "FPS %d", (int)fps);
        drawDebugLine(0, buf, theme::TEXT_BODY, COL_YELLOW);
    }

    // Прицел — только на чистом HUD: под меню целиться не во что.
    if (screen == Screen::Hud) drawCrosshair(player);

    drawHurtMarks(player);
    drawLostGoldMark(player);

    // Строка задания — только на чистом HUD: под меню её место
    // отдано самому меню, а цель задания там и так открыта в журнале.
    //
    // На низком экране строка стоит наверху, в полосе цели и плашки
    // подгрузки (HudLayout::questOnTop), и уступает её обеим: в драке
    // нужна полоса цели, при подгрузке — плашка.
    const bool bandBusy = layout_.questOnTop() &&
                          (loading() || ((target.dead || target.fill > 0.f) && target.alpha > 0.f));
    if (!layout_.hudCompact() && !bandBusy) drawQuestTracker(player);
    // Подсказка «Использовать: наковальня» — тоже только на чистом HUD.
    // Под открытым ремеслом она звала открыть то, что уже открыто, и
    // просвечивала сквозь полупрозрачные строки недоступных рецептов.
    if (screen == Screen::Hud) drawInteractPrompt();

    drawLevelUpNotification(player);
    drawReputationNotification(player);

    // Координаты — своей настройкой, не частью отладочного блока: X/Y/Z
    // мира (блоки), чанк и блок внутри чанка — то, что называют, когда
    // сообщают о месте ошибки.
    if (cfg::settingsConst().showCoordinates) {
        const glm::vec3 p = st.position;
        const glm::ivec3 b{ (i32)std::floor(p.x), (i32)std::floor(p.y), (i32)std::floor(p.z) };
        // Деление вниз: блок -1 — в чанке -1, а не 0.
        auto chunkOf = [](i32 v) {
            return v >= 0 ? v / world::CHUNK_SIZE : -((-v - 1) / world::CHUNK_SIZE) - 1;
        };
        const glm::ivec3 c{ chunkOf(b.x), chunkOf(b.y), chunkOf(b.z) };
        char line[128];
        std::snprintf(line, sizeof(line), "XYZ %.1f %.1f %.1f  CHUNK %d %d %d  IN %d %d %d",
                      p.x, p.y, p.z, c.x, c.y, c.z,
                      b.x - c.x * world::CHUNK_SIZE, b.y - c.y * world::CHUNK_SIZE,
                      b.z - c.z * world::CHUNK_SIZE);
        drawDebugLine(1, line, theme::TEXT_LABEL, COL_WHITE);
    }
}

// ============================================================
// Прицел и удар по блоку
// ============================================================
//
// Прицел был только от первого лица, а обводка блока от третьего
// ставилась по лучу из глаз — не туда, куда смотрит экран. Теперь луч
// один и тот же (Player::aimOrigin), и прицел есть в обоих видах:
// от третьего лица он тоньше и прозрачнее — под ним фигура героя.
//
// Под прицелом — удар по блоку: полоса набитого и значок того, чем
// бьют. Держать кнопку, не видя, сколько осталось, — стоять и ждать.
void UiSystem::drawCrosshair(player::Player& player) {
    const f32 cx = std::round(screenW_ * 0.5f);
    const f32 cy = std::round(screenH_ * 0.5f);
    const bool fp = player.cameraMode == player::CameraMode::FirstPerson;
    const f32 arm = std::round(layout_.dp(fp ? 8.f : 6.f));
    const f32 th  = std::max(2.f, std::round(layout_.dp(fp ? 1.5f : 1.25f)));
    const u8  a   = fp ? 235 : 170;
    // Тёмная подложка на пиксель шире: белый крест пропадал на снегу
    // и на облачном небе.
    const UiColor under = withAlpha(theme::Ink, (u8)(a / 2));
    ui_.rect(cx - arm - 1.f, cy - th * 0.5f - 1.f, arm * 2.f + 2.f, th + 2.f, under);
    ui_.rect(cx - th * 0.5f - 1.f, cy - arm - 1.f, th + 2.f, arm * 2.f + 2.f, under);
    ui_.rect(cx - arm, cy - th * 0.5f, arm * 2.f, th, withAlpha(COL_WHITE, a));
    ui_.rect(cx - th * 0.5f, cy - arm, th, arm * 2.f, withAlpha(COL_WHITE, a));

    const player::Mining& m = player.mining;
    if (m.progress <= 0.f || m.blockType == 0) return;

    // Отпущенный блок помнит набитое (MINE_FORGET) — полоса при этом
    // тускнеет, чтобы было видно: удар прерван, но не потерян.
    const f32 k = m.active ? 1.f : 0.55f;
    const f32 bw = std::round(layout_.dp(52.f));
    const f32 bh = std::max(3.f, std::round(layout_.dp(5.f)));
    const f32 bx = cx - bw * 0.5f;
    const f32 by = cy + arm + layout_.dp(theme::SPACE_M_DP);
    ui_.rect(bx - 1.f, by - 1.f, bw + 2.f, bh + 2.f, withAlpha(theme::Ink, (u8)(200 * k)));
    ui_.rect(bx, by, bw * std::min(1.f, m.progress), bh,
             withAlpha(theme::Accent, (u8)(255 * k)));

    // Чем бьют: значок справа от полосы. Рукой — ничего: пустой значок
    // читался бы как «инструмент не найден».
    if (m.toolItem != items::ITEM_NONE) {
        const f32 is = layout_.dp(22.f);
        itemIcon(ui_, m.toolItem, bx + bw + layout_.dp(theme::SPACE_S_DP),
                     by + bh * 0.5f - is * 0.5f, is, withAlpha(COL_WHITE, (u8)(255 * k)));
    }
}

// Подобранное: над поясом строкой — значок и «+3 Камень» на каждый
// вид, свежее слева. Не влезает — сперва мельчает шрифт, потом
// пропадают имена: число и значок понятны и без них.
void UiSystem::drawPickupFeed() {
    const u32 shown = (u32)std::min<usize>(pickups_.size(), PICKUP_LINES_MAX);
    if (shown == 0) return;
    const Rect row = layout_.pickupRow();
    const f32 pad = layout_.dp(theme::SPACE_XS_DP);
    const f32 gap = layout_.dp(theme::SPACE_S_DP);
    const f32 is  = row.h - pad * 2.f;

    char text[PICKUP_LINES_MAX][96];
    auto measure = [&](bool names, f32 scale) {
        f32 w = 0.f;
        for (u32 i = 0; i < shown; ++i) {
            const PickupLine& l = pickups_[i];
            if (names)
                std::snprintf(text[i], sizeof(text[i]), "+%u %s", (unsigned)l.count,
                              items::items().name(l.itemId));
            else
                std::snprintf(text[i], sizeof(text[i]), "+%u", (unsigned)l.count);
            w += is + pad * 3.f + ui_.textWidth(text[i], scale) + (i ? gap : 0.f);
        }
        return w;
    };
    const f32 maxW = row.w;
    f32 scale = theme::TEXT_LABEL;
    bool names = true;
    f32 total = measure(names, scale);
    if (total > maxW) { scale = theme::TEXT_CAPTION; total = measure(names, scale); }
    if (total > maxW) { names = false;               total = measure(names, scale); }

    f32 x = row.x + (row.w - total) * 0.5f;
    for (u32 i = 0; i < shown; ++i) {
        const PickupLine& l = pickups_[i];
        f32 k = 1.f;
        if (l.age < theme::ANIM_TOAST_IN_S)            k = l.age / theme::ANIM_TOAST_IN_S;
        else if (l.timeLeft < theme::ANIM_TOAST_OUT_S) k = l.timeLeft / theme::ANIM_TOAST_OUT_S;
        k = std::clamp(k, 0.f, 1.f);
        const u8 a = (u8)(255.f * k);
        const f32 tw = ui_.textWidth(text[i], scale);
        const f32 cw = is + pad * 3.f + tw;
        // Вход — снизу вверх, из пояса: предмет «ложится» туда.
        const f32 rise = (1.f - k) * layout_.dp(8.f);
        // Подложка — прозрачностью HUD из настроек, как у всех плашек.
        ui_.rect(x, row.y + rise, cw, row.h, hudTint(withAlpha(theme::Panel, (u8)(a * 0.88f))));
        itemIcon(ui_, l.itemId, x + pad, row.y + rise + pad, is, withAlpha(COL_WHITE, a));
        ui_.text(text[i], x + is + pad * 2.f,
                 row.y + rise + (row.h - ui_.textHeight(scale)) * 0.5f,
                 scale, withAlpha(theme::TextPrimary, a));
        x += cw + gap;
    }
}

// ============================================================
// Экранное управление
// ============================================================
void UiSystem::drawTouchControls() {
    if (!touch_) return;

    const auto& s = cfg::settingsConst();
    const u8 alpha = (u8)std::clamp(s.buttonOpacity * 255.f, 0.f, 255.f);

    // --- кнопки ---
    for (const auto& b : touch_->buttons()) {
        if (!b.visible) continue;
        const glm::vec2 c = touch_->buttonCenterPx(b.id);
        const float     r = touch_->buttonRadiusPx(b.id);
        if (r <= 0.f) continue;

        // Подложка — ступенчатый диск из атласа (ui/control_icons.h)
        // ровно в зону касания; значок — посередине, в целое число
        // пикселей экрана на пиксель рисунка: дробный шаг размазал бы
        // ступени значка, а подложке с её крупными ступенями он не
        // заметен.
        float uv[4];
        padDiscUv(b.pressed, uv);
        const float d = std::round(r * 2.f);
        const float x0 = std::round(c.x - d * 0.5f), y0 = std::round(c.y - d * 0.5f);
        ui_.atlasQuad(uv, x0, y0, d, d, rgba(255, 255, 255, alpha));

        if (b.icon >= 0 && b.icon < (i16)CONTROL_ICON_COUNT) {
            const u32 k = pixelArtScale(d * PAD_ICON_FRACTION, CONTROL_ICON_PX);
            const float is = (float)(k * CONTROL_ICON_PX);
            controlIconUv((ControlIcon)b.icon, uv);
            // Нажатая кнопка светлая — значок на ней тёмный.
            ui_.atlasQuad(uv, std::round(c.x - is * 0.5f), std::round(c.y - is * 0.5f),
                          is, is, b.pressed ? rgba(40, 44, 54, alpha)
                                            : rgba(255, 255, 255, alpha));
        } else if (b.label) {
            const float tw = ui_.textWidth(b.label, theme::TEXT_LABEL);
            const float th = ui_.textHeight(theme::TEXT_LABEL);
            ui_.text(b.label, c.x - tw * 0.5f, c.y - th * 0.5f, theme::TEXT_LABEL,
                     b.pressed ? COL_BLACK : rgba(235, 235, 245, alpha));
        }
    }

    // --- джойстик ---
    // Он появляется под пальцем, поэтому рисуется только пока активен.
    const auto& j = touch_->joystick();
    if (j.active) {
        const u8 ja = (u8)std::clamp(j.opacity * 255.f, 0.f, 255.f);
        ui_.ring(j.center.x, j.center.y, j.radius - 4.f, j.radius,
                 rgba(220, 220, 230, ja));
        ui_.circle(j.center.x, j.center.y, j.radius * 0.12f,
                   rgba(220, 220, 230, (u8)(ja * 0.5f)));

        // Ручку держим внутри круга: палец уходит дальше, чем радиус.
        glm::vec2 d = j.current - j.center;
        const float len = glm::length(d);
        if (len > j.radius) d *= j.radius / len;
        ui_.circle(j.center.x + d.x, j.center.y + d.y,
                   j.radius * 0.34f, rgba(245, 245, 250, ja));
    }
}

// ============================================================
// Подсказка взаимодействия
// ============================================================
//
// Игра каждый кадр считает, стоит ли игрок у станка или алтаря
// (main.cpp: detectNearbyStation, altarNearby). По этому признаку
// даже переключалась музыка. А показать было нечем: подсказки не
// существовало, openEnchant не вызывался ниоткуда, а ремесло и
// торговля висели на диалоге, который не проходится. Три готовых
// экрана были недостижимы из-за отсутствия одной кнопки.
void UiSystem::drawInteractPrompt() {
    const bool station = nearbyStation != crafting::StationType::None;
    const bool altar   = nearbyAltar;
    if (!station && !altar) return;

    // Станок ближе по смыслу: если рядом и то и другое, предлагаем его.
    const char* what = station ? crafting::stationName(nearbyStation)
                               : T(StrKey::Ench_Altar);

    const Rect r = layout_.interactPrompt();
    const int idx = ui_.pushInteractiveRect(r, [this, station]() {
        if (station) openCrafting(nearbyStation);
        else if (nearbyAltar) openEnchant();
    });
    const bool pressed = ui_.isInteractivePressed(idx);

    ui_.rect(r.x, r.y, r.w, r.h,
             pressed ? theme::Accent : theme::Panel);
    ui_.rectOutline(r.x, r.y, r.w, r.h,
                    layout_.dp(theme::STROKE_SELECTED_DP),
                    pressed ? theme::AccentPressed : theme::Accent);

    const UiColor fg = pressed ? theme::Ink : theme::TextPrimary;
    const f32 lw = ui_.textWidth(T(StrKey::Hud_Use), theme::TEXT_LABEL);
    ui_.text(T(StrKey::Hud_Use), r.x + (r.w - lw) * 0.5f,
             r.y + layout_.dp(theme::SPACE_S_DP),
             theme::TEXT_LABEL, pressed ? theme::Ink : theme::Accent);

    const f32 nw = ui_.textWidth(what, theme::TEXT_BODY);
    ui_.text(what, r.x + (r.w - nw) * 0.5f,
             r.y + r.h - layout_.dp(theme::SPACE_S_DP)
                 - ui_.textHeight(theme::TEXT_BODY),
             theme::TEXT_BODY, fg);
}

void UiSystem::drawXpBar(player::Player& player) {
    auto* prog = player.progression();
    if (!prog) return;

    const Rect r = layout_.xpBar();
    ui_.rect(r.x, r.y - layout_.dp(2.f), r.w, r.h + layout_.dp(4.f),
             hudTint(theme::Ink));
    ui_.rect(r.x, r.y, r.w, r.h, hudTint(theme::XpBed));
    ui_.rect(r.x, r.y, r.w * prog->levelProgress(), r.h, hudTint(theme::Xp));

    // Уровень и опыт — одной строкой под полосой, со стороны столбца
    // навигации, перед ним. Раньше уровень стоял в левом конце, над
    // полосами ресурсов, и места ему там было 12 dp: крупные буквы
    // легли на рамку полос. Со стороны столбца между полосой опыта и
    // кнопкой «меню» свободно. У левши столбец слева — строка тоже.
    char lv[32];
    std::snprintf(lv, sizeof(lv), cfg::tr("LV %u"), prog->level);
    char xpText[64];
    std::snprintf(xpText, sizeof(xpText), "%llu / %llu",
                  (unsigned long long)prog->xpWithinLevel(),
                  (unsigned long long)prog->xpForNextLevel());
    const f32 gap = layout_.dp(theme::SPACE_S_DP);
    const f32 sc  = theme::TEXT_LABEL;
    const f32 lw  = ui_.textWidth(lv, sc);
    const f32 xw  = ui_.textWidth(xpText, sc);
    const f32 y   = r.y + r.h + layout_.dp(theme::SPACE_XS_DP);
    // Под меню строки нет: там справа сверху кнопка закрытия, а
    // слева — сжатый столбец HUD, и строке негде встать ни там, ни
    // там. Уровень и опыт видны на самом экране игры.
    if (layout_.hudCompact()) return;
    const bool atLeft = layout_.mirrored();
    f32 x;
    if (atLeft) {
        const Rect nav = layout_.navButton(0);
        x = std::max(r.x + gap, nav.x + nav.w + gap);
    } else {
        const f32 right = std::min(r.x + r.w - gap, layout_.navButton(0).x - gap);
        x = right - lw - gap - xw;
    }
    ui_.text(lv, x, y, sc, theme::TextPrimary);
    ui_.text(xpText, x + lw + gap, y, sc, theme::TextSecondary);
}

void UiSystem::drawTargetBar() {
    if (!target.dead && target.fill <= 0.f) return;
    if (target.alpha <= 0.f) return;

    const Rect r = layout_.targetBar();
    const f32 a = target.alpha < 0.f ? 0.f : (target.alpha > 1.f ? 1.f : target.alpha);

    // Затухание полосы — поверх настройки прозрачности HUD, а не
    // вместо неё: уходящая полоса обязана уходить и у того, кто
    // выкрутил прозрачность.
    auto tint = [&](UiColor c) {
        const UiColor h = hudTint(c);
        return withAlpha(h, (u8)((f32)(h & 0xFFu) * a + 0.5f));
    };

    ui_.rect(r.x - layout_.dp(2.f), r.y - layout_.dp(2.f),
             r.w + layout_.dp(4.f), r.h + layout_.dp(4.f), tint(theme::Ink));
    ui_.rect(r.x, r.y, r.w, r.h, tint(theme::HpBed));

    // След последнего урона — ПОД основной заливкой и шире её. Он и
    // отвечает на вопрос «сколько снял этот удар»: разница между
    // двумя краями и есть размер удара.
    if (target.ghost > target.fill)
        ui_.rect(r.x, r.y, r.w * target.ghost, r.h, tint(theme::Accent));

    ui_.rect(r.x, r.y, r.w * target.fill, r.h,
             tint(target.fill < 0.3f ? theme::Danger : theme::Hp));

    // Деления фаз — на настоящих порогах, тех же, по которым босс
    // меняет поведение. Считать их «на глаз равными долями» нельзя:
    // разойдясь с bossPhaseFor, они начнут врать ровно в тот момент,
    // когда игрок на них и смотрит.
    for (u8 i = 1; i < target.phases; ++i) {
        const f32 at = (f32)(target.phases - i) / (f32)target.phases;
        ui_.rect(r.x + r.w * at - layout_.dp(1.f), r.y,
                 layout_.dp(2.f), r.h, tint(theme::Ink));
    }

    ui_.rectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::STROKE_DP),
                    tint(theme::Stroke));

    // Имя — внутри полосы, но ПРИЖАТО К ЛЕВОМУ КРАЮ, а не по центру.
    //
    // По центру оно и стояло, пока на HUD не посмотрели. Середина
    // полосы — самое содержательное её место: там граница заливки и
    // следа, то есть ровно размер последнего удара, и там же стоят
    // деления фаз босса. Подложка под именем накрывала и то и
    // другое.
    //
    // Слева она не накрывает ничего: левый край полосы полон, пока
    // цель жива, и имя ложится на ровную заливку.
    if (target.name && target.name[0]) {
        const f32 th = ui_.textHeight(theme::TEXT_LABEL);
        const f32 pad = layout_.dp(theme::SPACE_XS_DP);
        const f32 tx = r.x + pad * 2.f;
        const f32 ty = r.y + (r.h - th) * 0.5f;

        // Тень, а не подложка. Подложка — это непрозрачный
        // прямоугольник, и при низком здоровье цели она снова
        // накрыла бы границу заливки и следа: имя-то не короче, а
        // заливка ужалась. Тень в один пиксель читается так же, но
        // не закрывает собой ничего.
        const f32 off = layout_.dp(1.f);
        ui_.text(target.name, tx + off, ty + off, theme::TEXT_LABEL,
                 tint(withAlpha(theme::Ink, 220)));
        ui_.text(target.name, tx, ty, theme::TEXT_LABEL,
                 tint(theme::TextPrimary));
    }
}

void UiSystem::drawHudResources(player::Player& player) {
    struct Bar { f32 pct; UiColor fill; UiColor bed; StrKey label; };
    const Bar bars[3] = {
        { cachedHpPct, cachedHpPct < 0.3f ? theme::Danger : theme::Hp,
          theme::HpBed, StrKey::Hud_Health },
        { cachedMpPct, theme::Mp, theme::MpBed, StrKey::Hud_Mana },
        { cachedSpPct, theme::Sp, theme::SpBed, StrKey::Hud_Stamina },
    };

    const bool compact = layout_.hudCompact();
    // Подписи — только у полных полос: под меню и на низком экране
    // полосы тонкие (HudLayout::barsThin).
    const bool thin = layout_.barsThin();

    for (u32 i = 0; i < 3; ++i) {
        const Rect r = layout_.resourceBar(i);
        const f32 o = layout_.dp(2.f);
        ui_.rect(r.x - o, r.y - o, r.w + o * 2.f, r.h + o * 2.f,
                 hudTint(theme::Ink));
        ui_.rect(r.x, r.y, r.w, r.h, hudTint(bars[i].bed));
        ui_.rect(r.x, r.y, r.w * bars[i].pct, r.h, hudTint(bars[i].fill));
        // Утомление: отрезанный хвост полоски выносливости. Без него
        // полоска просто переставала бы наполняться доверху, и игрок
        // читал бы это как поломку, а не как «ты вымотан».
        if (i == 2 && cachedSpCeil < 0.999f) {
            const f32 cx = r.x + r.w * cachedSpCeil;
            ui_.rect(cx, r.y, r.x + r.w - cx, r.h, hudTint(theme::Ink));
        }
        // Подпись — только в полном столбце: в полоску высотой в
        // восемь точек она не поместится, а цвет и длина говорят то
        // же самое. Читать «HP» игрок, открывший инвентарь, не
        // нанимался.
        // Ступень — самая крупная, что встаёт в высоту полосы с
        // пикселем воздуха сверху и снизу.
        if (!thin) {
            const char* bl = T(bars[i].label);
            const f32 bs = ui_.fitScale(bl, r.w, theme::TEXT_LABEL,
                                        r.h - layout_.dp(2.f));
            ui_.text(bl, r.x + layout_.dp(theme::SPACE_XS_DP),
                     r.y + (r.h - ui_.textHeight(bs)) * 0.5f,
                     bs, theme::TextPrimary);
        }
    }

    // ---- Воздух ----
    //
    // Показывается только под водой: полной полоске на экране делать
    // нечего, а пустеющая — единственное, что скажет игроку, зачем
    // всплывать.
    if (cachedAirPct < 0.999f && !compact) {
        const Rect r = layout_.airBar();
        const f32 o = layout_.dp(2.f);
        ui_.rect(r.x - o, r.y - o, r.w + o * 2.f, r.h + o * 2.f,
                 hudTint(theme::Ink));
        ui_.rect(r.x, r.y, r.w, r.h, hudTint(theme::MpBed));
        ui_.rect(r.x, r.y, r.w * cachedAirPct, r.h,
                 hudTint(cachedAirPct < 0.25f ? theme::Danger : theme::Mp));
        const f32 as = ui_.fitScale(T(StrKey::Hud_Air), r.w, theme::TEXT_LABEL,
                                    r.h - layout_.dp(2.f));
        ui_.text(T(StrKey::Hud_Air), r.x + layout_.dp(theme::SPACE_XS_DP),
                 r.y + (r.h - ui_.textHeight(as)) * 0.5f,
                 as, theme::TextPrimary);
    }

    // Золото под меню не печатается: инвентарь и торговля показывают
    // его сами, и две одинаковые цифры в разных углах — лишний
    // вопрос «почему их две».
    if (auto* wal = compact ? nullptr : player.wallet()) {
        char goldBuf[32];
        wal->format(goldBuf, sizeof(goldBuf));
        const Rect g = layout_.goldLine();
        ui_.text(goldBuf, g.x,
                 g.y + (g.h - ui_.textHeight(theme::TEXT_LABEL)) * 0.5f,
                 theme::TEXT_LABEL, theme::Accent);
    }
}

void UiSystem::drawResonanceBar(player::Player& player) {
    const auto& res = player.resonance;
    const Rect r = layout_.resonanceBar();
    const float bw = r.w;
    const float bh = r.h;
    const float bx = r.x;
    const float by = r.y;
    const float pad = layout_.dp(2.f);

    ui_.rect(bx - pad, by - pad, bw + pad * 2.f, bh + pad * 2.f,
             hudTint(COL_BLACK));
    ui_.rect(bx, by, bw, bh, hudTint(rgba(40,20,60,255)));

    UiColor fillColor = rgba(140, 90, 220, 255);
    if (res.stack >= combat::RESONANCE_MAX_STACKS)
        fillColor = rgba(255, 200, 60, 255);
    else if (res.stack >= 3)
        fillColor = rgba(200, 100, 240, 255);

    ui_.rect(bx, by, bw * res.fill(), bh, hudTint(fillColor));

    // Деления — на АБСОЛЮТНЫХ отметках ступеней, а не на равных долях
    // полосы. У игрока с «Resonance Master» потолок выше, ступени
    // остаются там же, и хвост за пятым делением — это запас: он
    // утекает первым и держит ступень дольше.
    const f32 perStack = combat::RESONANCE_MAX /
                         (f32)combat::RESONANCE_MAX_STACKS;
    const f32 span = std::max(1.f, res.maxValue);
    for (i32 i = 1; i <= combat::RESONANCE_MAX_STACKS; ++i) {
        const f32 at = perStack * (f32)i / span;
        if (at >= 0.999f) continue;
        ui_.rect(bx + bw * at - layout_.dp(1.f), by, layout_.dp(2.f), bh,
                 hudTint(COL_BLACK));
    }
    // Подпись — как и у остальных полос, только в полном столбце: в
    // полоску высотой в восемь точек она не помещается и лезет
    // наружу, а делений Резонанса и так достаточно, чтобы прочитать
    // его одним взглядом.
    if (!layout_.hudCompact()) {
        const f32 rs = ui_.fitScale(T(StrKey::Hud_Resonance), bw, theme::TEXT_LABEL,
                                    bh - layout_.dp(2.f));
        ui_.text(T(StrKey::Hud_Resonance), bx + layout_.dp(theme::SPACE_XS_DP),
                 by + (bh - ui_.textHeight(rs)) * 0.5f, rs, hudTint(COL_WHITE));
    }

    if (res.finisherReady) {
        const char* txt = T(StrKey::Hud_FinisherReady);
        const float tw = ui_.textWidth(txt, theme::TEXT_LABEL);
        ui_.text(txt, bx + bw - tw, by - layout_.dp(theme::SPACE_L_DP),
                 theme::TEXT_LABEL, hudTint(rgba(255, 220, 60, 255)));
    }
}

void UiSystem::drawStatusIcons(player::Player& player) {
    const auto& se = player.statuses;
    u32 slot = 0;

    auto icon = [&](UiColor c, const char* label) {
        if (slot >= HudLayout::STATUS_ICONS) return;
        const Rect r = layout_.statusIcon(slot++);
        ui_.rect(r.x, r.y, r.w, r.h, hudTint(c));
        ui_.rectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::STROKE_DP),
                        hudTint(COL_BLACK));
        // Четыре буквы в квадрате 24 dp: подпись ужимается под него,
        // иначе «FROST» с крупным шрифтом вылезает за рамку.
        const f32 fs = ui_.fitScale(label, r.w - layout_.dp(2.f) * 2.f,
                                    theme::TEXT_CAPTION);
        const float tw = ui_.textWidth(label, fs);
        const float th = ui_.textHeight(fs);
        ui_.text(label, r.x + (r.w - tw) * 0.5f, r.y + (r.h - th) * 0.5f,
                 fs, hudTint(COL_WHITE));
    };

    if (se.burnTime > 0.f)   icon(rgba(220, 100, 40, 220), cfg::tr("FIRE"));
    // Подписи — не длиннее четырёх букв на обоих языках: на 640x360
    // квадрат значка — 24 пикселя, и пять букв даже пикселем шрифта
    // (29 пикселей) в него не входят. «FROST», «ОГОНЬ», «МОРОЗ» и
    // «ОГЛУШ» вылезали за рамку.
    if (se.slowTime > 0.f)   icon(rgba(80, 160, 240, 220), cfg::tr("COLD"));
    if (se.stunTime > 0.f)   icon(rgba(240, 220, 80, 220), cfg::tr("STUN"));
    if (se.poisonTime > 0.f) icon(rgba(120, 220, 80, 220), cfg::tr("POIS"));
}

// Всплывающие события — той же плашкой, что всё в интерфейсе:
// панель темы, рамка акцента, текст ступенями темы и в dp. Фиолетовая
// плашка уровня и коричневая репутации были единственными такими в
// игре, а размеры в пикселях на плотном экране делали их мелкими.
void UiSystem::drawEventBanner(const char* head, const char* line, f32 yFrac,
                               f32 alpha01, bool accent) {
    const u8 a = (u8)(255.f * std::clamp(alpha01, 0.f, 1.f));
    const f32 pad = layout_.dp(theme::PANEL_PAD_DP);
    const f32 hs = head ? theme::TEXT_TITLE : 0.f;
    const f32 hw = head ? ui_.textWidth(head, hs) : 0.f;
    const f32 lw = line ? ui_.textWidth(line, theme::TEXT_BODY) : 0.f;
    const f32 gap = layout_.dp(theme::SPACE_S_DP);
    const f32 cw = std::min((f32)screenW_ - pad * 2.f, std::max(hw, lw) + pad * 2.f);
    const f32 ch = pad * 2.f + (head ? ui_.textHeight(hs) : 0.f) +
                   (head && line ? gap : 0.f) +
                   (line ? ui_.textHeight(theme::TEXT_BODY) : 0.f);
    const f32 cx = ((f32)screenW_ - cw) * 0.5f;
    const f32 cy = (f32)screenH_ * yFrac;

    ui_.rect(cx, cy, cw, ch, withAlpha(theme::Panel, (u8)((f32)theme::ALPHA_PANEL * a / 255.f)));
    ui_.rectOutline(cx, cy, cw, ch, layout_.dp(theme::STROKE_DP),
                    withAlpha(accent ? theme::Accent : theme::Stroke, a));
    f32 y = cy + pad;
    if (head) {
        ui_.text(head, cx + (cw - hw) * 0.5f, y, hs, withAlpha(theme::Accent, a));
        y += ui_.textHeight(hs) + gap;
    }
    if (line)
        ui_.text(line, cx + (cw - lw) * 0.5f, y, theme::TEXT_BODY,
                 withAlpha(theme::TextPrimary, a));
}

void UiSystem::drawLevelUpNotification(player::Player& player) {
    if (!player.pendingLevelUpNotification) return;
    const float t = player.levelUpFlashTimer / 2.0f;
    char buf[64];
    std::snprintf(buf, sizeof(buf), cfg::tr("Level %u"), player.lastLevelGained);
    drawEventBanner(T(StrKey::Notif_LevelUp), buf, 0.30f, t * 2.f, true);
}

void UiSystem::drawReputationNotification(player::Player& player) {
    if (!player.reputationFlashActive) return;
    const float t = player.reputationFlashTimer / 2.0f;
    char buf[128];
    std::snprintf(buf, sizeof(buf), "%s: %s",
                  factions::factionName(player.lastRepFaction),
                  factions::tierName(player.lastRepTier));
    drawEventBanner(nullptr, buf, 0.45f, t * 2.f, false);
}

void UiSystem::drawHotbar(player::Player& player) {
    // Ячеек В ДАННЫХ девять — это формат сохранения. На экране их
    // столько, сколько помещается при размере касания не ниже 48 dp:
    // на телефоне пять, на планшете все девять. Остальные достаются
    // из инвентаря.
    const u32 shown = layout_.hotbarVisibleSlots();

    auto* inv = player.inventory();
    const u8 active = inv ? inv->activeHotbar : 0;

    for (u32 i = 0; i < shown; ++i) {
        const Rect r = layout_.hotbarSlot(i);
        const bool isActive = (i == (u32)active);

        // Ячейка — кнопка, но только поверх чистого HUD: под меню пояс
        // лишь виден. Касание ловится вместе с половиной зазора с
        // каждой стороны и полоской над ячейкой: палец шире ячейки, и
        // промах в зазор не должен проваливаться в джойстик.
        bool pressed = false;
        if (screen == Screen::Hud) {
            const f32 g = layout_.hotbarGap();
            const Rect hit{ r.x - g * 0.5f, r.y - g, r.w + g, r.h + g };
            const int idx = ui_.pushInteractiveRect(hit, [this, i]() {
                player::ScreenAction a; a.kind = player::ScreenActionKind::TapHotbar; a.slot = i;
                act(a);
            });
            pressed = ui_.isInteractivePressed(idx);
        }

        ui_.rect(r.x, r.y, r.w, r.h,
                 hudTint(pressed ? theme::AccentPressed
                                 : (isActive ? theme::PanelRaised : theme::Panel)));
        // Выбранная ячейка отличается не только цветом: рамка толще.
        ui_.rectOutline(r.x, r.y, r.w, r.h,
                        layout_.dp(isActive ? theme::STROKE_SELECTED_DP
                                            : theme::STROKE_DP),
                        hudTint(isActive ? theme::Accent : theme::Stroke));

        if (inv) {
            auto& st = inv->at(items::INV_HOTBAR_OFFSET + i);
            if (!st.empty()) {
                const f32 pad = layout_.dp(theme::SPACE_XS_DP);
                drawItemIcon(st, r.x + pad, r.y + pad, r.w - pad * 2.f, false);
            }
        }

        char num[4];
        std::snprintf(num, sizeof(num), "%u", (unsigned)(i + 1));
        ui_.text(num, r.x + layout_.dp(theme::SPACE_XS_DP),
                 r.y + layout_.dp(theme::SPACE_XS_DP),
                 theme::TEXT_CAPTION, theme::TextSecondary);
    }

    // Пока идёт подбор — над поясом подобранное, подпись подождёт.
    if (!pickups_.empty() && !layout_.hudCompact()) {
        drawPickupFeed();
        return;
    }
    const Rect hb = layout_.hotbar();
    if (const char* caption = hotbarCaption(inv, player.equipped)) {
        const f32 tw = ui_.textWidth(caption, theme::TEXT_LABEL);
        ui_.text(caption, hb.x + hb.w * 0.5f - tw * 0.5f,
                 hb.y - layout_.dp(theme::SPACE_L_DP),
                 theme::TEXT_LABEL, theme::TextPrimary);
    }
}

// Подпись над поясом — имя предмета в выбранной ячейке: её значок
// подсвечен, и имя обязано быть его.
//
// Прежде здесь стояло имя оружия в руке. Взяв кирку или хлеб, игрок
// читал над ними «Iron Sword», а после смены оружия подсвеченная
// ячейка показывала прежний клинок под именем нового: взятое оружие
// уходит в руку, прежнее ложится на его место.
const char* hotbarCaption(const items::Inventory* inv,
                          const combat::EquippedWeapon& hand) {
    if (inv) {
        const auto& st = inv->activeSlot();
        if (!st.empty() && items::items().get(st.itemId).name)
            return items::items().name(st.itemId);
    }
    // Пустая рука подписи не заслуживает: «Кулаки» над пустым поясом
    // висели бы всё начало игры и не говорили бы ничего.
    if (hand.weaponId == combat::WEAPON_NONE) return nullptr;
    const auto& wdef = combat::weapons().get(hand.weaponId);
    return wdef.name ? cfg::tr(wdef.name) : nullptr;
}

// ============================================================
// Pause Menu
// ============================================================
// Разделы меню паузы.
//
// Было девять разделов одинаковыми плитками: сумка, ремесло,
// атрибуты, навыки, журнал, репутация, сохранение, миры, настройки.
// Пауза стала складом всего подряд, и частое (сумка, журнал) лежало
// в ней рядом с тем, что открывают раз в час.
//
// Осталось то, что нужно, пока игра стоит, и по группам: развитие
// персонажа, мир вокруг, сама игра. Остальное — на главном экране:
// сумка — кнопкой HUD, журнал — блоком текущего задания, ремесло —
// подсказкой у станка и кнопкой в сумке (ремесло на ходу), миры — в
// главном меню. Порядок в списке — порядок групп на экране.
u32 pauseStoryPercent(u8 chaptersDone) {
    const u32 total = quests::storyChapterCount();
    if (total == 0) return 0;
    const u32 done = std::min<u32>(chaptersDone, total);
    return done * 100u / total;
}

void formatPlaytime(u32 seconds, char* out, usize outSize) {
    const u32 h = seconds / 3600u, m = (seconds / 60u) % 60u;
    if (h > 0) std::snprintf(out, outSize, cfg::tr("%u h %u min"), h, m);
    else       std::snprintf(out, outSize, cfg::tr("%u min"), m);
}

const std::vector<MenuEntry>& menuEntries() {
    static const std::vector<MenuEntry> items = {
        { config::StrKey::Menu_Attributes, Screen::Attributes, MenuGroup::Character },
        { config::StrKey::Menu_Skills,     Screen::SkillTree,  MenuGroup::Character },
        { config::StrKey::Menu_Reputation, Screen::Reputation, MenuGroup::World },
    };
    return items;
}

namespace {

/// Подпись группы паузы.
config::StrKey groupTitleKey(MenuGroup g) {
    switch (g) {
        case MenuGroup::Character: return config::StrKey::Menu_GroupCharacter;
        case MenuGroup::World:     return config::StrKey::Menu_GroupWorld;
    }
    return config::StrKey::None;
}

} // namespace

PauseLayout UiSystem::pauseLayout() const {
    PauseLayout L;
    const Rect area = layout_.menuArea();
    L.area = area;

    const f32 gap    = layout_.dp(theme::SPACE_M_DP);
    const f32 rowH   = layout_.dp(theme::TOUCH_REGULAR_DP);
    const f32 labelH = ui_.textHeight(theme::TEXT_LABEL)
                     + layout_.dp(theme::SPACE_S_DP);

    // ---- Строка заголовка: значки ----
    //
    // Продолжить — там, где у каждого экрана кнопка закрытия: закрыть
    // паузу и есть продолжить. Остальные — левее, тем же размером.
    const Rect c = layout_.closeButton();
    const f32 ig = layout_.dp(theme::SPACE_S_DP);
    auto leftOf = [&](u32 k) { return Rect{ c.x - (f32)k * (c.w + ig), c.y, c.w, c.h }; };
    L.resume   = leftOf(0);
    L.toMenu   = leftOf(1);
    L.settings = leftOf(2);
    L.saveLoad = leftOf(3);

    // ---- Разделы слева, статистика справа ----
    //
    // Столбцы не шире PAUSE_MAX_COL_DP: на широком экране середина
    // остаётся пустой, и это лучше растянутых во всю ширину кнопок.
    // Узкий экран — стопкой, и тогда выручает прокрутка.
    const f32 colGap = layout_.dp(theme::SPACE_XXL_DP);
    const f32 half   = (area.w - colGap) * 0.5f;
    L.columns = half >= layout_.dp(PAUSE_MIN_COL_DP);
    const f32 colW = L.columns ? std::min(half, layout_.dp(PAUSE_MAX_COL_DP)) : area.w;
    const f32 x0 = area.x;
    // Статистика — к правому краю, под значками строки заголовка.
    const f32 x1 = L.columns ? area.x + area.w - colW : area.x;

    const auto& items = menuEntries();
    L.entries.assign(items.size(), Rect{ 0.f, 0.f, 0.f, 0.f });
    f32 y = area.y;
    for (u32 g = 0; g < MENU_GROUPS; ++g) {
        L.groupTitle[g] = { x0, y, colW, labelH };
        y += labelH;
        for (usize k = 0; k < items.size(); ++k) {
            if ((u32)items[k].group != g) continue;
            L.entries[k] = { x0, y, colW, rowH };
            y += rowH + gap;
        }
        y += gap * 0.5f;
    }
    const f32 sectionsBottom = y - gap * 1.5f;

    f32 sy = L.columns ? area.y : sectionsBottom + gap * 2.f;
    L.statsTitle = { x1, sy, colW, labelH };
    sy += labelH;
    const f32 pad   = layout_.dp(theme::SPACE_S_DP);
    const f32 statH = std::max(layout_.dp(theme::TOUCH_MIN_DP),
                               ui_.textHeight(theme::TEXT_BODY) * 2.2f);
    L.statsPanel = { x1, sy, colW, pad * 2.f + statH * (f32)PAUSE_STATS };
    for (u32 i = 0; i < PAUSE_STATS; ++i)
        L.stats[i] = { x1 + pad, sy + pad + statH * (f32)i, colW - pad * 2.f, statH };

    const f32 bottom = std::max(sectionsBottom, L.statsPanel.y + L.statsPanel.h);
    L.contentH = bottom - area.y;
    return L;
}

// ============================================================
// Фон и заголовок полноэкранного экрана
// ============================================================
//
// HUD под таким экраном рисуется намеренно: `paused()` гасит только
// ввод и музыку, мир продолжает жить, и полоса здоровья игроку
// нужна ровно тогда, когда он копается в сумке. Затемнение гасит
// игру за спиной, но не HUD — а заголовок отмеряется от раскладки,
// которая про столбец HUD знает и обходит его.
void UiSystem::drawMenuBackdrop(const char* title) {
    ui_.rect(0, 0, (f32)screenW_, (f32)screenH_,
             withAlpha(theme::Ink, theme::ALPHA_SCRIM));
    if (!title || !title[0]) return;
    const Rect t = layout_.menuTitle();
    const f32 ts = ui_.fitScale(title, t.w, theme::TEXT_TITLE);
    ui_.text(title, t.x,
             t.y + (t.h - ui_.textHeight(ts)) * 0.5f,
             ts, theme::TextPrimary);
}

void UiSystem::drawPauseMenu(player::Player& player) {
    // Первое, что должен сообщать экран, — что игра остановлена.
    drawMenuBackdrop(T(StrKey::Menu_Pause));

    auto* tree = player.skillTree();
    auto* prog = player.progression();

    // Значок с нераспределёнными очками — то, ради чего в раздел
    // заходят. Считается здесь, а не в списке разделов: список от
    // игрока не зависит, а значок только от него и зависит.
    auto badgeFor = [&](Screen sc) -> i32 {
        if (sc == Screen::Attributes) return prog ? prog->availableAttrPoints : -1;
        if (sc == Screen::SkillTree)  return tree ? tree->unspentPoints : -1;
        return -1;
    };

    const PauseLayout L = pauseLayout();
    const Rect& area = L.area;

    // ---- Строка заголовка: значки ----
    //
    // Не прокручиваются: продолжить и выйти ищут первым делом.
    drawIconButton(L.saveLoad, ControlIcon::Save, ButtonTone::Normal, true,
                   [this]() { openScreen(Screen::SaveLoad); });
    drawIconButton(L.settings, ControlIcon::Settings, ButtonTone::Normal, true,
                   [this]() { openScreen(Screen::Settings); });
    // Вопроса нет: выход в меню сохраняет мир, и «продолжить» там
    // возвращает ровно сюда. Выход из приложения живёт в главном
    // меню — отсюда его убрали, чтобы не было двух дверей наружу.
    drawIconButton(L.toMenu, ControlIcon::Home, ButtonTone::Normal, true,
                   [this]() { if (onExitToMenu) onExitToMenu(); });
    drawIconButton(L.resume, ControlIcon::Resume, ButtonTone::Primary, true,
                   [this]() { resetTo(Screen::Hud); });

    // Прокручивается всё остальное: на узком экране разделы и
    // статистика встают стопкой и в высоту не помещаются.
    pauseScroll.setContentHeight(L.contentH, area.h);
    feedScrollDrag(pauseScroll, area);

    auto shift = [&](Rect r) { r.y -= pauseScroll.offset; return r; };
    // На краю кнопка видна частью: всё ниже обрезано по области
    // (UiContext::setClip), и поверх кнопок «в меню» и «продолжить»
    // ничего не ляжет. Пропускается только целиком невидимое.
    auto visible = [&](const Rect& r) {
        return r.y < area.y + area.h && r.y + r.h > area.y;
    };
    ui_.setClip(area);
    auto label = [&](const Rect& r, const char* text) {
        ui_.text(text, r.x, r.y, theme::TEXT_LABEL, theme::TextSecondary);
    };

    // ---- Разделы ----
    for (u32 g = 0; g < MENU_GROUPS; ++g)
        if (const Rect r = shift(L.groupTitle[g]); visible(r))
            label(r, T(groupTitleKey((MenuGroup)g)));

    const auto& items = menuEntries();
    for (usize i = 0; i < items.size(); ++i) {
        const Rect r = shift(L.entries[i]);
        if (!visible(r)) continue;
        const Screen target = items[i].target;
        const bool pressed = drawButton(r, T(items[i].label), ButtonTone::Normal, true,
                                        [this, target]() { openScreen(target); });
        const i32 badge = badgeFor(target);
        if (badge > 0) {
            char b[16];
            std::snprintf(b, sizeof(b), "+%d", badge);
            const f32 bw = ui_.textWidth(b, theme::TEXT_CAPTION);
            ui_.text(b, r.x + r.w - bw - layout_.dp(theme::SPACE_S_DP),
                     r.y + layout_.dp(theme::SPACE_S_DP),
                     theme::TEXT_CAPTION, pressed ? theme::Ink : theme::Accent);
        }
    }

    // ---- Статистика ----
    //
    // Три числа о мире, без украшений: сколько здесь прожито, сколько
    // раз здесь умирали и сколько пройдено сюжета.
    if (const Rect r = shift(L.statsTitle); visible(r))
        label(r, T(StrKey::Menu_GroupStats));
    const Rect panel = shift(L.statsPanel);
    if (!visible(panel)) { ui_.clearClip(); return; }
    ui_.rect(panel.x, panel.y, panel.w, panel.h, theme::Panel);
    ui_.rectOutline(panel.x, panel.y, panel.w, panel.h,
                    layout_.dp(theme::STROKE_DP), theme::Stroke);

    auto* reg = player.registryHandle();
    const auto* dc = reg ? reg->get<ecs::DeathCount>(player.entity()) : nullptr;
    const auto* sp = reg ? reg->get<quests::StoryProgress>(player.entity()) : nullptr;
    const u32 storyPct = pauseStoryPercent(sp ? sp->chapter : 0);

    char v[3][48];
    formatPlaytime(worldPlaytimeSec, v[0], sizeof(v[0]));
    std::snprintf(v[1], sizeof(v[1]), "%u", dc ? dc->value : 0u);
    std::snprintf(v[2], sizeof(v[2]), "%u%%", storyPct);
    const char* names[3] = { cfg::tr("Time in world"), cfg::tr("Deaths"),
                             cfg::tr("Main story") };

    for (u32 i = 0; i < PAUSE_STATS; ++i) {
        const Rect rr = shift(L.stats[i]);
        const f32 ty = rr.y + (rr.h - ui_.textHeight(theme::TEXT_BODY)) * 0.5f;
        const f32 vw = ui_.textWidth(v[i], theme::TEXT_BODY);
        const f32 room = rr.w - vw - layout_.dp(theme::SPACE_L_DP) * 2.f;
        const f32 ns = ui_.fitScale(names[i], room, theme::TEXT_BODY);
        const f32 inset = layout_.dp(theme::SPACE_S_DP);
        ui_.text(names[i], rr.x + inset,
                 rr.y + (rr.h - ui_.textHeight(ns)) * 0.5f, ns, theme::TextSecondary);
        ui_.text(v[i], rr.x + rr.w - inset - vw, ty, theme::TEXT_BODY, theme::TextPrimary);
        if (i + 1 < PAUSE_STATS)
            ui_.rect(rr.x, rr.y + rr.h - 1.f, rr.w, 1.f, theme::Stroke);
    }
    // Ход сюжета ещё и полосой: процент — число, полоса — «сколько
    // осталось» одним взглядом.
    {
        const Rect rr = shift(L.stats[2]);
        const f32 bh = layout_.dp(3.f);
        const f32 by = rr.y + rr.h - bh - layout_.dp(theme::SPACE_XS_DP);
        const f32 bx = rr.x + layout_.dp(theme::SPACE_S_DP);
        const f32 bw = rr.w - layout_.dp(theme::SPACE_S_DP) * 2.f;
        ui_.rect(bx, by, bw, bh, theme::Ink);
        ui_.rect(bx, by, bw * (f32)storyPct / 100.f, bh, theme::Accent);
    }
    ui_.clearClip();
}

// ============================================================
// Inventory
// ============================================================
void UiSystem::drawInventory(player::Player& player) {
    drawMenuBackdrop(T(StrKey::Inv_Title));

    auto* inv = player.inventory();
    if (!inv) return;

    const Rect title = layout_.menuTitle();

    // Своей кнопки закрытия у сумки не было: выходили из неё через
    // столбец навигации HUD, который рисовался и под меню. Столбец
    // под меню больше не рисуется — он ложился на ячейки, — и выход
    // стал кнопкой, как у всех экранов.
    drawCloseButton([this]() { closeToPrevious(); });

    // Ремесло на ходу — отсюда, из сумки: рецепты без станка делаются
    // из того, что в ней лежит. Жило плиткой в паузе, а у станка и
    // алтаря вход свой — подсказка «использовать», — поэтому здесь
    // открывается именно ремесло без станка, а не «что рядом».
    const Rect craft = inventoryCraftButton();
    {
        const int idx = ui_.pushInteractiveRect(craft, [this]() {
            drag.clear();
            openCrafting(crafting::StationType::None);
        });
        const bool pressed = ui_.isInteractivePressed(idx);
        ui_.rect(craft.x, craft.y, craft.w, craft.h,
                 pressed ? theme::Accent : theme::PanelRaised);
        ui_.rectOutline(craft.x, craft.y, craft.w, craft.h,
                        layout_.dp(theme::STROKE_DP),
                        pressed ? theme::AccentPressed : theme::Stroke);
        const char* lbl = T(StrKey::Menu_Crafting);
        const f32 ls = ui_.fitScale(lbl, craft.w - layout_.dp(theme::SPACE_S_DP) * 2.f,
                                    theme::TEXT_BODY);
        const f32 lw = ui_.textWidth(lbl, ls);
        ui_.text(lbl, craft.x + (craft.w - lw) * 0.5f,
                 craft.y + (craft.h - ui_.textHeight(ls)) * 0.5f,
                 ls, pressed ? theme::Ink : theme::TextPrimary);
    }

    // Сортировка сумки: по виду, редкости и номеру, одинаковое — в
    // стопки (Inventory::sortMain). Написана была давно, строка
    // «Сортировать» лежала в словаре — а кнопки не было, и звать её
    // было нечем. Пояс и экипировку не трогает: их раскладывает сам
    // игрок.
    const Rect sort = inventorySortButton();
    const auto drawSort = [this](const Rect& r) {
        const int idx = ui_.pushInteractiveRect(r, [this]() {
            drag.clear();
            selectedInvSlot = -1;
            player::ScreenAction a; a.kind = player::ScreenActionKind::SortBag;
            act(a);
        });
        const bool pressed = ui_.isInteractivePressed(idx);
        ui_.rect(r.x, r.y, r.w, r.h, pressed ? theme::Accent : theme::PanelRaised);
        ui_.rectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::STROKE_DP),
                        pressed ? theme::AccentPressed : theme::Stroke);
        const char* lbl = T(StrKey::Inv_Sort);
        const f32 ls = ui_.fitScale(lbl, r.w - layout_.dp(theme::SPACE_S_DP) * 2.f,
                                    theme::TEXT_BODY);
        const f32 lw = ui_.textWidth(lbl, ls);
        ui_.text(lbl, r.x + (r.w - lw) * 0.5f, r.y + (r.h - ui_.textHeight(ls)) * 0.5f,
                 ls, pressed ? theme::Ink : theme::TextPrimary);
    };
    invSortTarget_ = Rect{};
    if (sort.w > 0.f) {
        drawSort(sort);
        invSortTarget_ = sort;
    }

    if (auto* wal = player.wallet()) {
        char gold[32];
        wal->format(gold, sizeof(gold));
        // Золото — левее кнопки сортировки, в той же строке, но не
        // поверх заголовка: на узком экране между ними остаётся
        // немного, и золото ужимается до этого места, а совсем не
        // влезшее не рисуется — оно видно и на HUD.
        const Rect mt = layout_.menuTitle();
        const f32 gap = layout_.dp(theme::SPACE_M_DP);
        const char* ttl = T(StrKey::Inv_Title);
        const f32 titleEnd = mt.x + ui_.textWidth(ttl, ui_.fitScale(ttl, mt.w, theme::TEXT_TITLE));
        const f32 room = sort.x - gap - (titleEnd + gap);
        const f32 gs = ui_.fitScale(gold, room, theme::TEXT_BODY);
        const f32 tw = ui_.textWidth(gold, gs);
        if (tw <= room)
            ui_.text(gold, sort.x - gap - tw,
                     title.y + (title.h - ui_.textHeight(gs)) * 0.5f,
                     gs, theme::Accent);
    }

    // Содержимое едет целиком: сумка, экипировка и пояс — один
    // столбец, и прокручивается он как один.
    //
    // 27 + 6 + 9 ячеек требуют около 320 точек, а на 640x360 под
    // содержимое остаётся 232 даже со сжатым столбцом HUD. Это не
    // лечится раскладкой — пробовал: отнятая у сумки высота делала
    // недоступными все двадцать семь ячеек вместо тринадцати.
    const Rect view = layout_.invLeft();
    const Rect left{ view.x, view.y - invScroll.offset, view.w, view.h };

    // ---- Сумка: ВСЕ 27 ячеек ----
    //
    // Рисовалось 6x4 = 24 из 27. Три ячейки не были видны вовсе, а
    // sortMain() вправе положить предмет в любую — в том числе в
    // невидимую, откуда его не достать. Брони и аксессуаров не было
    // в интерфейсе тоже: игрок видел 33 ячейки из 42.
    const HudLayout::CellGrid main = layout_.cellGrid(left, items::INV_MAIN_SLOTS);
    drawSlotGrid(player, main, items::INV_MAIN_OFFSET,
                 items::INV_MAIN_SLOTS, view);

    // ---- Экипировка: броня и аксессуары ----
    //
    // Между сетками — место под подпись: её высота от плотности
    // зависит, и зазор в 16 dp, в который она раньше помещалась,
    // крупные буквы уже не вмещают — подпись легла бы на ячейки.
    const f32 stripGap = ui_.textHeight(theme::TEXT_LABEL)
                       + layout_.dp(theme::SPACE_S_DP) * 2.f;
    const Rect mb = main.bounds();
    const Rect eqArea{ left.x, mb.y + mb.h + stripGap,
                       left.w, layout_.dp(theme::TOUCH_REGULAR_DP) };
    // Подпись едет вместе со своей сеткой и пропадает вместе с ней:
    // надпись «EQUIPPED» над пустым местом сообщала бы о ячейках,
    // которых на экране нет.
    const auto stripLabel = [&](StrKey key, const Rect& area) {
        const f32 th = ui_.textHeight(theme::TEXT_LABEL);
        const f32 ty = area.y - layout_.dp(theme::SPACE_S_DP) - th;
        if (ty + th <= view.y || ty >= view.y + view.h) return;
        ui_.setClip(view);
        ui_.text(T(key), area.x, ty, theme::TEXT_LABEL, theme::TextSecondary);
        ui_.clearClip();
    };
    stripLabel(StrKey::Inv_Equipped, eqArea);

    const u32 eqCount = items::INV_ARMOR_SLOTS + items::INV_ACC_SLOTS;
    const HudLayout::CellGrid eq = layout_.cellGrid(eqArea, eqCount);
    drawSlotGrid(player, eq, items::INV_ARMOR_OFFSET, eqCount, view);

    // ---- Пояс: здесь видны все девять ----
    //
    // Он есть и на HUD, но убрать его отсюда нельзя: перенос
    // предмета пальцем работает по сеткам ЭТОГО экрана, и без сетки
    // пояса положить в пояс стало бы нечем. Проверка на это есть, и
    // она поймала попытку.
    const Rect eb = eq.bounds();
    const Rect hbArea{ left.x, eb.y + eb.h + stripGap,
                       left.w, layout_.dp(theme::TOUCH_REGULAR_DP) };
    stripLabel(StrKey::Inv_Hotbar, hbArea);

    const HudLayout::CellGrid hb =
        layout_.cellGrid(hbArea, items::INV_HOTBAR_SLOTS);
    drawSlotGrid(player, hb, items::INV_HOTBAR_OFFSET,
                 items::INV_HOTBAR_SLOTS, view);

    // ---- Сортировка под поясом, если строке заголовка не хватило ----
    //
    // Кнопка обязана быть на любом экране. Под поясом она едет вместе
    // со столбцом; нажать её можно, только когда она целиком на виду —
    // половина кнопки из-под края области ловила бы касания, которых
    // не видно.
    const Rect hbb = hb.bounds();
    f32 contentBottom = hbb.y + hbb.h;
    if (sort.w <= 0.f) {
        const f32 th = layout_.dp(theme::TOUCH_MIN_DP);
        const Rect row{ hbb.x, contentBottom + layout_.dp(theme::SPACE_M_DP), hbb.w, th };
        contentBottom = row.y + row.h;
        if (row.y >= view.y - 0.5f && row.y + row.h <= view.y + view.h + 0.5f) {
            drawSort(row);
            invSortTarget_ = row;
        }
    }

    // Сколько всего вышло содержимого — столько и прокручивается.
    // Считается по факту, а не по формуле: сетки сами решают, во
    // сколько рядов лечь, и повторять это решение здесь значило бы
    // держать те же правила в двух местах.
    invScroll.setContentHeight(contentBottom - left.y, view.h);

    drawItemDetails(player);

    // Сетки прошли — значит цель переноса уже найдена, если палец
    // отпустили над ячейкой. Разбираем здесь, а не внутри сетки:
    // сеток три, а перенос один.
    updateSlotDrag(*inv);

    // Листать и нести — один и тот же жест, и развести их надо
    // однозначно. Палец, опущенный на ЗАНЯТУЮ ячейку, несёт предмет:
    // перенос возможен только оттуда. Всё остальное — пустая ячейка,
    // зазор, поле, подпись — листает.
    const bool carrying = drag.active ||
        (dragPressSlot_ >= 0 && !inv->at((u32)dragPressSlot_).empty());
    feedScrollDrag(invScroll, view, carrying);
}

// ============================================================
// Сетка ячеек инвентаря
// ============================================================
//
// Один вид ячейки на всю игру: сумка, экипировка и пояс рисуются
// этим же кодом. Тап ВЫБИРАЕТ — и только: раньше он одновременно
// использовал предмет и начинал его перенос.
void UiSystem::drawSlotGrid(player::Player& player,
                            const HudLayout::CellGrid& g,
                            u32 firstSlot, u32 count, Rect clip)
{
    auto* inv = player.inventory();
    if (!inv) return;

    // Ряд на краю области виден частью.
    //
    // Сперва отсекались лишь ячейки, ушедшие за край полностью, и
    // частично уехавший ряд рисовался весь — вылезал на заголовок
    // экрана, и нажать его можно было там, где его не видно. Потом,
    // пока графической обрезки не было, ряд либо был виден весь, либо
    // не виден вовсе и при прокрутке пропадал шагом. Теперь всё
    // обрезано по области (UiContext::setClip), а касание ловится
    // только видимой частью ячейки.
    const bool clipped = clip.h > 0.f;
    auto hidden = [&](const Rect& r) {
        return clipped && (r.y + r.h <= clip.y || r.y >= clip.y + clip.h);
    };
    auto visiblePart = [&](const Rect& r) {
        if (!clipped) return r;
        const f32 y0 = std::max(r.y, clip.y);
        const f32 y1 = std::min(r.y + r.h, clip.y + clip.h);
        return Rect{ r.x, y0, r.w, y1 - y0 };
    };
    if (clipped) ui_.setClip(clip);

    for (u32 i = 0; i < count; ++i) {
        const Rect r = g.at(i);
        if (hidden(r)) continue;
        const Rect hit = visiblePart(r);
        const u32 slot = firstSlot + i;

        const int idx = ui_.pushInteractiveRect(r, [this, slot]() {
            // Отпускание, завершающее перенос, — не тап: выбирать им
            // ячейку нельзя. Обработчик срабатывает раньше, чем
            // updateSlotDrag разберёт отпускание, поэтому drag.active
            // здесь ещё поднят.
            if (drag.active) return;
            selectedInvSlot = (selectedInvSlot == (i32)slot) ? -1 : (i32)slot;
        });
        const bool pressed  = ui_.isInteractivePressed(idx);
        const bool selected = (selectedInvSlot == (i32)slot);

        // Палец лёг на непустую ячейку — запоминаем её как возможное
        // начало переноса. Само решение принимается позже: по сдвигу
        // или по времени.
        if (!drag.active && dragPressSlot_ < 0 && ui_.hasActivePointer() &&
            hit.contains(ui_.pointerX(), ui_.pointerY()) &&
            !inv->at(slot).empty())
        {
            dragPressSlot_ = (i32)slot;
            dragPressPos_  = { ui_.pointerX(), ui_.pointerY() };
            dragPressTime_ = 0.f;
        }

        // Цель переноса. Активного тача в кадре отпускания уже нет,
        // но pointerX/Y хранят координаты именно события UP — то есть
        // точное место, где палец оторвали.
        if (drag.active && dragPointerWas_ && !ui_.hasActivePointer() &&
            hit.contains(ui_.pointerX(), ui_.pointerY()))
        {
            dragDropSlot_ = (i32)slot;
        }

        ui_.rect(r.x, r.y, r.w, r.h,
                 pressed ? theme::PanelRaised : theme::Panel);

        // Выбранное отличается не только цветом: рамка толще.
        ui_.rectOutline(r.x, r.y, r.w, r.h,
                        layout_.dp(selected ? theme::STROKE_SELECTED_DP
                                            : theme::STROKE_DP),
                        selected ? theme::Accent : theme::Stroke);

        // Во время переноса ячейка-источник показывает ОСТАТОК.
        // Предмет из неё не вынут — иначе выход из экрана посреди
        // переноса терял бы его, — поэтому остаток считается здесь.
        items::ItemStack st = inv->at(slot);
        if (drag.active && (i32)slot == (i32)drag.fromSlot) {
            if (st.count > drag.stack.count) st.count -= drag.stack.count;
            else                             st.clear();
        }
        if (!st.empty()) {
            const f32 pad = layout_.dp(theme::SPACE_XS_DP);
            drawItemIcon(st, r.x + pad, r.y + pad, r.w - pad * 2.f, selected);
        }

        // Активная ячейка пояса помечена уголком — признак помимо цвета.
        if (slot >= items::INV_HOTBAR_OFFSET &&
            slot <  items::INV_HOTBAR_OFFSET + items::INV_HOTBAR_SLOTS &&
            (slot - items::INV_HOTBAR_OFFSET) == (u32)inv->activeHotbar) {
            const f32 m = layout_.dp(theme::SPACE_S_DP);
            ui_.rect(r.x, r.y, m, m, theme::Accent);
        }
    }
    if (clipped) ui_.clearClip();
}

// ============================================================
// Перенос предмета пальцем
// ============================================================
//
// Модуль ui::DragDrop был написан целиком — захват, порог, деление
// стека долгим тапом, отмена — и его begin() не звал никто: drag.active
// не поднимался ни разу за всю жизнь программы. Вместе с ним без
// применения стояла половина API инвентаря.
//
// Перекладка — одним действием при отпускании (player::ScreenAction,
// DragItem): исполняет её такт. Пока палец в пути, в drag лежит только
// «что несём и откуда»: предмет остаётся в сумке, и выход из экрана
// посреди переноса ничего не теряет.

// ============================================================
// Прокрутка пальцем
// ============================================================
//
// `Scroll` умеет перетаскивание с самого своего появления, и не звал
// его никто: списки листались одними кнопками «вверх» и «вниз».
// Написанный и неподключённый жест — ровно та болезнь, которую в
// этом проекте уже лечили у квестовых уведомлений и у эликсиров.
void UiSystem::feedScrollDrag(Scroll& sc, const Rect& area, bool blocked) {
    const bool ptr = ui_.hasActivePointer();

    // Отпускание несёт своё положение: по нему досчитывается след
    // пальца, и бросок получает ту скорость, с которой палец ушёл.
    if (!ptr) { sc.endDrag(sc.touchId, ui_.pointerY()); return; }

    const i32 id = ui_.activePointerId();
    const f32 y  = ui_.pointerY();

    if (sc.dragging) {
        sc.updateDrag(id, y);
        // Палец поехал — это прокрутка, а не нажатие: строка, с
        // которой начали листать, при отпускании не срабатывает.
        if (std::fabs(y - sc.dragStartY) > layout_.dp(theme::SPACE_S_DP)) ui_.cancelPress();
        return;
    }
    if (blocked) return;
    if (sc.maxOffset <= 0.f) return;          // листать нечего
    if (!area.contains(ui_.pointerX(), y)) return;
    sc.beginDrag(id, y);
}

void UiSystem::updateSlotDrag(items::Inventory& inv) {
    const bool ptr = ui_.hasActivePointer();

    // ---- Отпускание ----
    if (dragPointerWas_ && !ptr) {
        if (drag.active) {
            if (dragDropSlot_ >= 0) {
                player::ScreenAction a; a.kind = player::ScreenActionKind::DragItem;
                a.slot = drag.fromSlot; a.dst = dragDropSlot_; a.count = drag.stack.count;
                act(a);
            }
            // Мимо ячеек — предмет просто остаётся на месте: он из
            // сумки и не уходил.
            drag.end();
        }
        dragPressSlot_ = -1;
        dragPressTime_ = 0.f;
        dragDropSlot_  = -1;
        dragPointerWas_ = false;
        return;
    }
    dragPointerWas_ = ptr;

    if (!ptr) { dragPressSlot_ = -1; dragPressTime_ = 0.f; return; }
    if (drag.active || dragPressSlot_ < 0) return;

    const items::ItemStack& src = inv.at((u32)dragPressSlot_);
    if (src.empty()) { dragPressSlot_ = -1; return; }

    dragPressTime_ += uiDt_;

    const glm::vec2 now{ ui_.pointerX(), ui_.pointerY() };
    const glm::vec2 d = now - dragPressPos_;
    const bool moved = glm::dot(d, d) >=
                       DragDrop::DRAG_THRESHOLD * DragDrop::DRAG_THRESHOLD;
    const bool longTap = dragPressTime_ >= DragDrop::LONG_TAP_TIME;
    if (!moved && !longTap) return;

    // Сдвинулся — несём стек целиком. Простоял на месте — половину:
    // делить стек больше нечем, отдельной кнопки для этого нет.
    items::ItemStack carried = src;
    const bool split = (!moved && longTap && src.count >= 2);
    if (split) carried.count = (u16)(src.count / 2);

    drag.begin(ui_.activePointerId(), (u32)dragPressSlot_, now, carried);
    drag.isSplit = split;
    // Выделение снимаем: сведения справа относятся к ячейке, из
    // которой предмет вот-вот уедет.
    selectedInvSlot = -1;
}

// ============================================================
// Settings
// ============================================================
// ============================================================
// Сведения о выбранном предмете
// ============================================================
//
// Их не было нигде: игрок не мог узнать, что это, сколько у него и
// можно ли этим воспользоваться. При этом тап по ячейке сразу
// использовал предмет — то есть узнать можно было только выпив.
//
// Не стена текста: название, редкость, количество и ровно те
// действия, которые к предмету применимы.
void UiSystem::drawItemDetails(player::Player& player) {
    auto* inv = player.inventory();

    // Ничего не выбрано — панели НЕТ вовсе.
    //
    // Она стояла всегда, занимая треть экрана под одной надписью
    // «нажми, чтобы использовать». Подсказку эту игрок прочтёт один
    // раз в жизни, а ячейки, которых из-за неё не помещалось,
    // нужны ему каждый раз.
    if (!inv || selectedInvSlot < 0 ||
        selectedInvSlot >= (i32)items::INV_TOTAL_SLOTS ||
        inv->at((u32)selectedInvSlot).empty()) {
        return;
    }

    const Rect d = layout_.invDetails();
    ui_.rect(d.x, d.y, d.w, d.h, theme::Panel);
    ui_.rectOutline(d.x, d.y, d.w, d.h, layout_.dp(theme::STROKE_DP),
                    theme::Stroke);

    const f32 pad = layout_.dp(theme::PANEL_PAD_DP);

    const u32 slot = (u32)selectedInvSlot;
    auto& st = inv->at(slot);
    const auto& def = items::items().get(st.itemId);

    f32 y = d.y + pad;

    // Сам предмет — крупно, в углу панели.
    {
        const f32 big = layout_.dp(theme::SPACE_XXL_DP) * 1.5f;
        itemIcon(ui_, st.itemId, d.x + d.w - pad - big, d.y + pad, big, COL_WHITE);
    }

    // Две колонки над рядом кнопок. Слева — что это: имя, редкость и
    // число; справа — в каком оно виде и что даёт: прочность, защита,
    // чары. Столбцом в одну колонку пять строк не помещались в панель
    // над кнопками, и нижние — как раз защита и прочность — уходили
    // под них.
    const f32 capH = ui_.textHeight(theme::TEXT_CAPTION);
    const f32 rowGap = layout_.dp(theme::SPACE_M_DP);

    // Название цветом редкости — и рядом словом, потому что одним
    // цветом ценность передавать нельзя.
    if (def.name) {
        ui_.text(items::items().name(st.itemId), d.x + pad, y, theme::TEXT_BODY,
                 items::rarityColor(def.rarity));
        y += layout_.dp(theme::SPACE_M_DP) + ui_.textHeight(theme::TEXT_BODY);
    }
    {
        // Редкость и число — одной строкой.
        char info[96];
        const char* rn = items::rarityName(def.rarity);
        std::snprintf(info, sizeof(info), "%s   x%u", rn ? rn : "", (unsigned)st.count);
        ui_.text(info, d.x + pad, y, theme::TEXT_CAPTION, theme::TextSecondary);
    }

    f32 ry = d.y + pad;
    const f32 rx = d.x + d.w * 0.5f;

    // Прочность — числом: полоса на значке говорит «сколько примерно»,
    // а здесь решают, хватит ли кирки до конца пещеры.
    if (st.wears()) {
        char dur[64];
        if (st.broken())
            std::snprintf(dur, sizeof(dur), "%s", cfg::tr("Broken — repair it first"));
        else
            std::snprintf(dur, sizeof(dur), cfg::tr("Durability %u / %u"),
                          (unsigned)st.durability(), (unsigned)def.maxDurability);
        ui_.text(dur, rx, ry, theme::TEXT_CAPTION,
                 st.broken() ? theme::Danger : theme::TextSecondary);
        ry += rowGap + capH;
    }

    // Что даёт надетое — числами: выбирая между кожей и железом,
    // сравнивают проценты, а не цвет рамки.
    if (def.category == items::ItemCategory::Armor) {
        const items::EquipBonus& e = def.equip;
        char line[160];
        usize n = 0;
        auto add = [&](const char* fmt, f32 v) {
            if (v <= 0.f || n >= sizeof(line)) return;
            if (n > 0) n += (usize)std::snprintf(line + n, sizeof(line) - n, ", ");
            if (n < sizeof(line))
                n += (usize)std::snprintf(line + n, sizeof(line) - n, fmt, v);
        };
        line[0] = '\0';
        add(cfg::tr("Armor %.0f%%"),        e.physical * 100.f);
        add(cfg::tr("Magic %.0f%%"),        e.magic * 100.f);
        add(cfg::tr("Crit +%.0f%%"),        e.crit * 100.f);
        add(cfg::tr("Dodge +%.0f%%"),       e.dodge * 100.f);
        add(cfg::tr("Health +%.0f"),        e.maxHealth);
        add(cfg::tr("Mana +%.1f/s"),        e.manaRegen);
        if (n > 0) {
            ui_.text(line, rx, ry, theme::TEXT_CAPTION, theme::TextPrimary);
            ry += rowGap + capH;
        }
    }

    if (st.enchant.id != combat::EnchantmentId::None) {
        if (const char* en = combat::enchantmentName(st.enchant.id))
            ui_.text(en, rx, ry, theme::TEXT_CAPTION, theme::Xp);
    }

    // ---- Действия ----
    //
    // Каждое — отдельной кнопкой. Одно касание делает ровно одно.
    const bool inHotbar = slot >= items::INV_HOTBAR_OFFSET &&
                          slot <  items::INV_HOTBAR_OFFSET + items::INV_HOTBAR_SLOTS;

    struct Action { const char* label; bool danger; std::function<void()> run; };
    std::vector<Action> acts;

    // Броню «надевают» и «снимают»: «использовать» о шлеме не
    // говорит, что он окажется на голове.
    const bool armor = def.category == items::ItemCategory::Armor;
    const StrKey useKey = !armor ? StrKey::Inv_Use
                        : items::isEquipSlot(slot) ? StrKey::Inv_TakeOff
                        : StrKey::Inv_Wear;
    acts.push_back({ T(useKey), false, [this, slot]() {
        player::ScreenAction a; a.kind = player::ScreenActionKind::UseItem; a.slot = slot;
        act(a);
    }});

    if (inHotbar) {
        acts.push_back({ T(StrKey::Inv_Equipped), false, [this, slot]() {
            player::ScreenAction a; a.kind = player::ScreenActionKind::EquipHotbar; a.slot = slot;
            act(a);
        }});
    } else {
        acts.push_back({ T(StrKey::Inv_Hotbar), false, [this, inv, slot]() {
            // В первую свободную ячейку пояса, иначе в активную.
            u32 dst = items::INV_HOTBAR_OFFSET + inv->activeHotbar;
            for (u32 i = 0; i < items::INV_HOTBAR_SLOTS; ++i) {
                if (!inv->at(items::INV_HOTBAR_OFFSET + i).empty()) continue;
                dst = items::INV_HOTBAR_OFFSET + i;
                break;
            }
            player::ScreenAction a; a.kind = player::ScreenActionKind::MoveItem;
            a.slot = slot; a.dst = (i32)dst;
            act(a);
            selectedInvSlot = -1;
        }});
    }

    // Выбросить необратимо — поэтому с вопросом и в опасном виде.
    acts.push_back({ T(StrKey::Inv_Drop), true, [this, slot]() {
        askConfirm(T(StrKey::Inv_Drop), T(StrKey::Inv_Drop), [this, slot]() {
            player::ScreenAction a; a.kind = player::ScreenActionKind::DropItem; a.slot = slot;
            act(a);
            selectedInvSlot = -1;
        });
    }});

    for (u32 i = 0; i < (u32)acts.size(); ++i) {
        const Rect r = layout_.invAction(i, (u32)acts.size());
        const int idx = ui_.pushInteractiveRect(r, acts[i].run);
        const bool pressed = ui_.isInteractivePressed(idx);
        const UiColor accent = acts[i].danger ? theme::Danger : theme::Stroke;

        ui_.rect(r.x, r.y, r.w, r.h,
                 pressed ? accent : theme::PanelRaised);
        ui_.rectOutline(r.x, r.y, r.w, r.h,
                        layout_.dp(acts[i].danger ? theme::STROKE_SELECTED_DP
                                                  : theme::STROKE_DP),
                        accent);
        const f32 tw = ui_.textWidth(acts[i].label, theme::TEXT_BODY);
        ui_.text(acts[i].label, r.x + (r.w - tw) * 0.5f,
                 r.y + (r.h - ui_.textHeight(theme::TEXT_BODY)) * 0.5f,
                 theme::TEXT_BODY,
                 pressed ? theme::TextPrimary
                         : (acts[i].danger ? theme::Danger : theme::TextPrimary));
    }
}

// Вкладки стояли по постоянным пикселям — (40 + 186·i, 84), 180 на 48
// — и не знали ни о плотности, ни о заголовке: на телефоне ряд
// вкладок ложился прямо на слово «НАСТРОЙКИ». Теперь их отмеряет
// раскладка, как вкладки торговли.
// ============================================================
// Редактор раскладки кнопок
// ============================================================
void UiSystem::openButtonLayout() {
    const auto& s = cfg::settingsConst();
    for (u32 i = 0; i < cfg::Settings::BUTTON_SLOTS; ++i) {
        layoutOrig.offX[i] = s.buttonOffsetX[i];
        layoutOrig.offY[i] = s.buttonOffsetY[i];
        layoutOrig.size[i] = s.buttonSize[i];
    }
    layoutEdit = layoutOrig;
    layoutSelSlot = -1;
    layoutSelId = 0;
    ++layoutVersion;
    openScreen(Screen::ButtonLayout);
}

void UiSystem::layoutPicked(u32 slot, u32 id, f32 offX, f32 offY) {
    if (slot >= cfg::Settings::BUTTON_SLOTS) return;
    layoutEdit.offX[slot] = offX;
    layoutEdit.offY[slot] = offY;
    layoutSelSlot = (i32)slot;
    layoutSelId = id;
}

void UiSystem::layoutApply() {
    auto& s = cfg::settings();
    for (u32 i = 0; i < cfg::Settings::BUTTON_SLOTS; ++i) {
        s.buttonOffsetX[i] = layoutEdit.offX[i];
        s.buttonOffsetY[i] = layoutEdit.offY[i];
        s.buttonSize[i]    = layoutEdit.size[i];
    }
    s.clamp();
    // Сохраняет тот же обработчик, что и любую настройку: в тот же
    // settings.cfg, где лежат все остальные.
    notifySettingsChanged();
    layoutSelSlot = -1;
    layoutSelId = 0;
    // И сразу в игру — не обратно в настройки.
    resetTo(baseScreen());
}

void UiSystem::layoutRevert() {
    layoutEdit = layoutOrig;
    ++layoutVersion;
}

void UiSystem::layoutDefaults() {
    layoutEdit.offX.fill(0.f);
    layoutEdit.offY.fill(0.f);
    layoutEdit.size.fill(1.f);
    ++layoutVersion;
}

void UiSystem::layoutResize(i32 dir) {
    if (layoutSelSlot < 0) return;
    f32& v = layoutEdit.size[(u32)layoutSelSlot];
    // Шаг — ровно десятая: копится без хвостов, 0.1 + 0.1 + … не
    // уходит в 0.9999, и проценты на кнопке всегда круглые.
    const i32 tenths = (i32)std::lround(v * 10.f) + (dir > 0 ? 1 : -1);
    v = std::clamp((f32)tenths / 10.f, input::BUTTON_SIZE_MIN, input::BUTTON_SIZE_MAX);
    ++layoutVersion;
}

ButtonLayoutUi UiSystem::buttonLayoutUi() const {
    ButtonLayoutUi L;
    const f32 h    = layout_.dp(theme::TOUCH_REGULAR_DP);
    const f32 gap  = layout_.dp(theme::SPACE_S_DP);
    const f32 pad  = layout_.dp(theme::SPACE_S_DP);
    const f32 edge = layout_.dp(theme::SPACE_M_DP);

    // Полоса сверху между столбцом ресурсов и столбцом навигации: там
    // у HUD пусто. Столбцы меняются местами у левши — считаем, что
    // где стоит.
    f32 lo = (f32)0 + edge, hi = (f32)screenW_ - edge;
    {
        const Rect c = layout_.hudLeftColumn();
        if (c.x + c.w * 0.5f < (f32)screenW_ * 0.5f) lo = std::max(lo, c.x + c.w + edge);
        else                                         hi = std::min(hi, c.x - edge);
        const Rect n = layout_.navButton(0);
        if (n.x + n.w * 0.5f > (f32)screenW_ * 0.5f) hi = std::min(hi, n.x - edge);
        else                                         lo = std::max(lo, n.x + n.w + edge);
        if (hi - lo < h * 4.f) { lo = edge; hi = (f32)screenW_ - edge; }
    }
    const f32 band = hi - lo;

    // Кнопка с подписью — по подписи и полям, но не уже цели касания.
    auto textW = [&](const char* t) {
        return std::max(h * 1.5f, ui_.textWidth(t, theme::TEXT_BODY) +
                                  layout_.dp(theme::SPACE_XL_DP) * 2.f);
    };
    f32 wReset = textW(T(StrKey::Reset));
    f32 wDef   = textW(T(StrKey::Settings_ResetLayout));
    f32 wApply = textW(T(StrKey::Apply));
    const f32 wValue = ui_.textWidth("160%", theme::TEXT_BODY) +
                       layout_.dp(theme::SPACE_L_DP) * 2.f;
    const f32 wSize  = h + gap + wValue + gap + h;
    const f32 sep    = layout_.dp(theme::SPACE_XL_DP);   // между группами

    const f32 oneRow = pad + wReset + gap + wDef + sep + wSize + sep + wApply + pad;
    L.twoRows = oneRow > band;
    if (L.twoRows) {
        // Ряд действий уже полосы — кнопки сужаются поровну, подпись
        // ужимает drawButton.
        const f32 wAct = wReset + gap + wDef + gap + wApply;
        const f32 room = band - pad * 2.f;
        if (wAct > room) {
            const f32 k = (room - gap * 2.f) / (wReset + wDef + wApply);
            wReset *= k; wDef *= k; wApply *= k;
        }
    }
    const f32 wAct = wReset + gap + wDef + gap + wApply;
    const f32 panelW = L.twoRows ? std::min(band, pad * 2.f + std::max(wAct, wSize))
                                 : oneRow;
    const f32 panelH = L.twoRows ? pad * 2.f + h * 2.f + gap : pad * 2.f + h;
    // Где встать по высоте. Первое место — сверху, под строкой уровня
    // и опыта (она у HUD сверху справа, и панель у самого края
    // ложилась на неё). Но на узком экране штатные кнопки стоят и там,
    // поэтому есть ещё середина и место над поясом — берётся то, где
    // панель закрывает меньше всего кнопок.
    const Rect xp = layout_.xpBar();
    const f32 hintH = ui_.textHeight(theme::TEXT_LABEL) + gap;
    const f32 tops[3] = {
        xp.y + xp.h + layout_.dp(theme::SPACE_XS_DP) + ui_.textHeight(theme::TEXT_BODY) + edge,
        ((f32)screenH_ - panelH) * 0.5f,
        layout_.hotbar().y - ui_.textHeight(theme::TEXT_LABEL) - edge - panelH,
    };
    auto covered = [&](u32 i) {
        if (!touch_) return 0.f;
        const Rect p{ lo + (band - panelW) * 0.5f, tops[i] - (i == 2 ? hintH : 0.f),
                      panelW, panelH + hintH };
        f32 area = 0.f;
        for (const auto& b : touch_->buttons()) {
            if (!b.visible) continue;
            const glm::vec2 c = touch_->buttonCenterPx(b.id);
            const f32 r = touch_->buttonRadiusPx(b.id);
            const f32 w = std::min(p.x + p.w, c.x + r) - std::max(p.x, c.x - r);
            const f32 hh = std::min(p.y + p.h, c.y + r) - std::max(p.y, c.y - r);
            if (w > 0.f && hh > 0.f) area += w * hh;
        }
        return area;
    };
    u32 best = 0;
    f32 bestArea = covered(0);
    for (u32 i = 1; i < 3; ++i) {
        const f32 a = covered(i);
        // Чуть лучше — не повод уезжать с привычного места.
        if (a < bestArea * 0.8f) { best = i; bestArea = a; }
    }
    L.panel = { lo + (band - panelW) * 0.5f, tops[best], panelW, panelH };
    L.hintAbove = best == 2;

    f32 x = L.panel.x + pad;
    f32 y = L.panel.y + pad;
    auto place = [&](Rect& r, f32 w) { r = { x, y, w, h }; x += w + gap; };
    if (!L.twoRows) {
        place(L.reset, wReset);
        place(L.defaults, wDef);
        x += sep - gap;
        place(L.minus, h);
        place(L.value, wValue);
        place(L.plus, h);
        x += sep - gap;
        place(L.apply, wApply);
    } else {
        // Верхний ряд — действия, нижний — размер; оба по середине.
        x = L.panel.x + (L.panel.w - wAct) * 0.5f;
        place(L.reset, wReset);
        place(L.defaults, wDef);
        place(L.apply, wApply);
        x = L.panel.x + (L.panel.w - wSize) * 0.5f;
        y += h + gap;
        place(L.minus, h);
        place(L.value, wValue);
        place(L.plus, h);
    }
    L.hint = { L.panel.x,
               L.hintAbove ? L.panel.y - hintH : L.panel.y + L.panel.h + gap,
               L.panel.w, ui_.textHeight(theme::TEXT_LABEL) };
    return L;
}

void UiSystem::drawButtonLayoutEditor() {
    // Пока кнопку тащат, панели нет: палец может вести кнопку куда
    // угодно, в том числе туда, где панель стоит.
    const bool dragging = touch_ && touch_->layoutDragging();

    // Каждая кнопка в рамке: так видно, что её можно взять. Выбранная
    // — в рамке акцента, как выбранное везде в интерфейсе.
    if (touch_) {
        for (const auto& b : touch_->buttons()) {
            if (!b.visible) continue;
            const glm::vec2 c = touch_->buttonCenterPx(b.id);
            const f32 r = touch_->buttonRadiusPx(b.id);
            if (r <= 0.f) continue;
            const bool sel = b.id == layoutSelId && layoutSelSlot >= 0;
            const f32 w = layout_.dp(sel ? theme::STROKE_SELECTED_DP : theme::STROKE_DP);
            ui_.ring(c.x, c.y, r, r + w, sel ? theme::Accent : theme::Stroke);
        }
    }

    if (dragging) { drawTouchControls(); return; }

    const ButtonLayoutUi L = buttonLayoutUi();
    ui_.rect(L.panel.x, L.panel.y, L.panel.w, L.panel.h,
             withAlpha(theme::Panel, theme::ALPHA_PANEL));
    ui_.rectOutline(L.panel.x, L.panel.y, L.panel.w, L.panel.h,
                    layout_.dp(theme::STROKE_DP), theme::Stroke);

    auto same = [](const ButtonLayoutDraft& a, const ButtonLayoutDraft& b) {
        return a.offX == b.offX && a.offY == b.offY && a.size == b.size;
    };
    const ButtonLayoutDraft factory;

    drawButton(L.reset, T(StrKey::Reset), ButtonTone::Normal,
               !same(layoutEdit, layoutOrig), [this]() { layoutRevert(); });
    drawButton(L.defaults, T(StrKey::Settings_ResetLayout), ButtonTone::Normal,
               !same(layoutEdit, factory), [this]() { layoutDefaults(); });

    const bool sel = layoutSelSlot >= 0;
    const f32 size = sel ? layoutEdit.size[(u32)layoutSelSlot] : 1.f;
    drawButton(L.minus, "-", ButtonTone::Normal,
               sel && size > input::BUTTON_SIZE_MIN + 1e-3f,
               [this]() { layoutResize(-1); });
    drawButton(L.plus, "+", ButtonTone::Normal,
               sel && size < input::BUTTON_SIZE_MAX - 1e-3f,
               [this]() { layoutResize(+1); });
    // Размер выбранной; пока не выбрана ни одна — пусто, а объясняет
    // подсказка под панелью.
    if (sel) {
        char v[16];
        std::snprintf(v, sizeof(v), "%d%%", (int)std::lround(size * 100.f));
        const f32 tw = ui_.textWidth(v, theme::TEXT_BODY);
        ui_.text(v, L.value.x + (L.value.w - tw) * 0.5f,
                 L.value.y + (L.value.h - ui_.textHeight(theme::TEXT_BODY)) * 0.5f,
                 theme::TEXT_BODY, theme::TextPrimary);
    }

    drawButton(L.apply, T(StrKey::Apply), ButtonTone::Primary, true,
               [this]() { layoutApply(); });

    // Подсказка — пока ни одной кнопки не взяли: дальше она мешает.
    if (!sel) {
        const char* h = T(StrKey::Settings_LayoutHint);
        const f32 hs = ui_.fitScale(h, L.hint.w, theme::TEXT_LABEL);
        const f32 tw = ui_.textWidth(h, hs);
        ui_.text(h, L.hint.x + (L.hint.w - tw) * 0.5f, L.hint.y, hs,
                 theme::TextPrimary);
    }
    // Экранные кнопки — поверх панели: на узком экране им некуда
    // деться из верхней полосы, и спрятанную под панель кнопку не
    // было бы видно.
    drawTouchControls();
}

Rect UiSystem::settingsTabRect(u32 index) const {
    return layout_.menuTab(index, (u32)SettingsTab::Count);
}

u32 settingsRowCount(SettingsTab tab) {
    switch (tab) {
        // Чувствительность, две инверсии, левша, радиус, мёртвая зона,
        // прозрачность стика, размер и прозрачность кнопок, вход в
        // редактор раскладки.
        case SettingsTab::Input:  return 10u;
        // Масштаб, прозрачность, кадры в секунду, координаты; в сборке
        // с инструментами разработчика — ещё вход в окно отладки.
        case SettingsTab::Ui:     return VOXEL_DEV_TOOLS ? 5u : 4u;
        case SettingsTab::Audio:  return 3u;
        // Язык, автосейв, его интервал, журнал; снимок мира, слои
        // генерации и правовая информация — кнопками. Было пять при
        // шести строках: последняя не входила в высоту прокрутки и в
        // перебор строк проверкой настроек.
        case SettingsTab::Game:   return 7u;
        case SettingsTab::Render: return (u32)GfxRow::Count;
        default:                  return 0u;
    }
}

SettingsLayout UiSystem::settingsLayout() const {
    SettingsLayout L;
    // Под вкладками — панель строк; кнопка сброса — в строке
    // заголовка, слева от закрытия. Она стояла в пикселях от низа
    // экрана (высота − 90) и садилась на нижнюю рамку панели, а
    // внизу под ней отнимала у строк целый ряд высоты — на 1280x720
    // в колонку помещалось две строки, и колонок выходило шесть,
    // по сто восемьдесят точек: подписи ложились на ползунки.
    //
    // Ширина — не меньше подписи: на 640x360 «RESET TO DEFAULTS» в
    // 220 точках ужималась до пикселя шрифта, семи пикселей высотой.
    // Больше половины строки заголовка titleAction всё равно не даст.
    const f32 resetNeedDp =
        (ui_.textWidth(T(StrKey::Settings_ResetAll), theme::TEXT_BODY)
         + layout_.dp(theme::SPACE_M_DP) * 2.f) / layout_.dp(1.f);
    L.resetAll = layout_.titleAction(std::max(RESET_W_DP, resetNeedDp));
    L.panel  = layout_.menuBelowTabs();
    L.rowH   = layout_.dp(theme::TOUCH_REGULAR_DP);
    L.rowGap = layout_.dp(theme::SPACE_S_DP);
    L.pad    = layout_.dp(theme::PANEL_PAD_DP);
    L.colGap = layout_.dp(theme::SPACE_L_DP);

    // Вкладка «Управление» содержит двенадцать строк: в один столбец
    // это 938 точек, а дно панели на экране 1280x720 — 680. Последние
    // четыре настройки были недостижимы, прокрутки у настроек нет.
    // Колонок столько, сколько нужно, чтобы всё поместилось.
    const f32 availH = L.panel.h - L.pad * 2.f;
    const f32 innerW = L.panel.w - L.pad * 2.f;
    const u32 fitRows = std::max(1u, (u32)((availH + L.rowGap) / (L.rowH + L.rowGap)));

    // Ширина колонки зависит от их числа, а оно — от вкладки; берём
    // худший случай, чтобы колонки не прыгали между вкладками.
    //
    // Колонок столько, чтобы всё встало без прокрутки, — но не уже
    // SETTINGS_COL_MIN_DP. Не хватило ширины — колонки длиннее
    // панели, и они листаются.
    const u32 maxRows   = settingsRowCount(SettingsTab::Input);
    const f32 minColW   = layout_.dp(SETTINGS_COL_MIN_DP);
    const u32 widthCols = std::max(1u, (u32)((innerW + L.colGap) / (minColW + L.colGap)));
    const u32 needCols  = (maxRows + fitRows - 1) / fitRows;
    const u32 colCount  = std::max(1u, std::min(needCols, widthCols));
    L.perCol = (maxRows + colCount - 1) / colCount;
    L.colW = (innerW - L.colGap * (f32)(colCount - 1)) / (f32)colCount;
    L.view = { L.panel.x + L.pad, L.panel.y + L.pad, innerW, availH };
    L.scroll = settingsScroll.offset;

    return L;
}

void UiSystem::drawSettingsScreen(player::Player& /*player*/) {
    drawMenuBackdrop(T(StrKey::Settings_Title));

    drawCloseButton([this]() { closeToPrevious(); });

    // Табы
    const char* tabNames[(u32)SettingsTab::Count] = {
        T(StrKey::Settings_Input),
        T(StrKey::Settings_Ui),
        T(StrKey::Settings_Audio),
        T(StrKey::Settings_Game),
        T(StrKey::Settings_Render),
    };

    for (u32 i = 0; i < (u32)SettingsTab::Count; ++i) {
        const Rect r = settingsTabRect(i);
        const bool active = ((u32)settingsTab == i);
        const int idx = ui_.pushInteractiveRect(r, [this, i]() {
            settingsTab = (SettingsTab)i;
        });
        const bool pressed = ui_.isInteractivePressed(idx);
        ui_.rect(r.x, r.y, r.w, r.h,
                 pressed ? theme::Accent
                         : (active ? theme::PanelRaised : theme::Panel));
        ui_.rectOutline(r.x, r.y, r.w, r.h,
                        layout_.dp(active ? theme::STROKE_SELECTED_DP
                                          : theme::STROKE_DP),
                        active ? theme::Accent : theme::Stroke);
        // Подпись вкладки — основным текстом: мелкие подписи
        // настроек и были главной жалобой на читаемость. Узкая
        // вкладка ужимает её, а не выпускает за рамку.
        const f32 ts = ui_.fitScale(tabNames[i], r.w - layout_.dp(theme::SPACE_S_DP) * 2.f,
                                    theme::TEXT_BODY);
        const f32 tw = ui_.textWidth(tabNames[i], ts);
        ui_.text(tabNames[i], r.x + (r.w - tw) * 0.5f,
                 r.y + (r.h - ui_.textHeight(ts)) * 0.5f,
                 ts, pressed ? theme::Ink : theme::TextPrimary);
    }

    auto& s = cfg::settings();

    const SettingsLayout L = settingsLayout();
    const Rect panel = L.panel;

    ui_.rect(panel.x, panel.y, panel.w, panel.h, theme::Panel);
    ui_.rectOutline(panel.x, panel.y, panel.w, panel.h,
                    layout_.dp(theme::STROKE_DP), theme::Stroke);

    // Одна ступень на все подписи настроек — самая крупная, при
    // которой каждая встаёт в колонку. Каждая строка ужималась сама
    // по себе, и в одной колонке соседствовали подписи двух размеров:
    // «ЧУВСТВИТЕЛЬНОСТЬ КАМЕРЫ» мелко, «РАДИУС ДЖОЙСТИКА» крупно.
    // Считается по подписям всех вкладок: при переключении вкладки
    // размер не прыгает.
    {
        static constexpr StrKey LABELS[] = {
            StrKey::Settings_CameraSens,   StrKey::Settings_InvertX,
            StrKey::Settings_InvertY,      StrKey::Settings_JoystickLeft,
            StrKey::Settings_JoystickRadius, StrKey::Settings_JoystickDeadzone,
            StrKey::Settings_JoystickOpacity, StrKey::Settings_ButtonScale,
            StrKey::Settings_ButtonOpacity, StrKey::Settings_ButtonLayout,
            StrKey::Settings_UiScale,      StrKey::Settings_UiOpacity,
            StrKey::Settings_ShowFps,      StrKey::Settings_ShowCoordinates,
            StrKey::Settings_Master,       StrKey::Settings_Music,
            StrKey::Settings_Sfx,          StrKey::Settings_Language,
            StrKey::Settings_Autosave,     StrKey::Settings_AutosaveInterval,
            StrKey::Settings_Logging,      StrKey::Settings_ViewDistance,
            StrKey::Gfx_Preset,            StrKey::Gfx_Fov,
            StrKey::Gfx_RenderScale,       StrKey::Gfx_FrameRate,
            StrKey::Gfx_Brightness,        StrKey::Gfx_DynamicRes,
            StrKey::Gfx_Vegetation,        StrKey::Gfx_VegetationAnim,
            StrKey::Gfx_Water,             StrKey::Gfx_Sky,
            StrKey::Gfx_Particles,         StrKey::Gfx_Ao,
            StrKey::Gfx_Lights,            StrKey::Gfx_Shadows,
            StrKey::Gfx_AntiAliasing,      StrKey::Gfx_EntityDistance,
            StrKey::Gfx_ObjectDetail,
        };
        const f32 labelW = L.colW - layout_.dp(theme::SPACE_M_DP) * 2.f;
        f32 ls = theme::TEXT_BODY;
        for (StrKey k : LABELS) ls = std::min(ls, ui_.fitScale(T(k), labelW, ls));
        ui_.setWidgetTextScale(ls);
    }

    // Не поместившееся по высоте листается пальцем — кроме касаний
    // ползунков: там палец тянет бегунок, а не список.
    settingsScroll.setContentHeight(
        settingsTab == SettingsTab::Render ? graphicsTabLayout().contentH
                                           : L.contentHeight(settingsRowCount(settingsTab)),
        L.view.h);
    std::vector<Rect> sliderRows;

    // Строка видна — рисуется; нет — пропускается, но место за ней
    // сохраняется: номер строки растёт в любом случае.
    u32 rowIdx = 0;
    auto nextRow = [&L, &rowIdx](Rect& out) -> bool {
        out = L.row(rowIdx++);
        return L.shown(out);
    };

    ui_.setClip(L.view);
    switch (settingsTab) {
        case SettingsTab::Input: {
            // Sensitivity
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &cfg::settings().cameraSensitivity,
                             0.1f, 5.0f, T(StrKey::Settings_CameraSens),
                             0.05f, [this](float){ notifySettingsChanged(); });
            }
            // Invert X
            if (Rect r; nextRow(r)) {
                const int idx = ui_.pushInteractiveRect(r, [this]() {
                    cfg::settings().invertX = !cfg::settings().invertX; notifySettingsChanged();
                });
                toggleWidget(ui_, r, idx, &s.invertX, T(StrKey::Settings_InvertX));
            }
            // Invert Y
            if (Rect r; nextRow(r)) {
                const int idx = ui_.pushInteractiveRect(r, [this]() {
                    cfg::settings().invertY = !cfg::settings().invertY; notifySettingsChanged();
                });
                toggleWidget(ui_, r, idx, &s.invertY, T(StrKey::Settings_InvertY));
            }
            // Joystick left
            if (Rect r; nextRow(r)) {
                int idx = ui_.pushInteractiveRect(r, [this]() {
                    cfg::settings().joystickLeftHanded = !cfg::settings().joystickLeftHanded; notifySettingsChanged();
                });
                toggleWidget(ui_, r, idx, &s.joystickLeftHanded,
                             T(StrKey::Settings_JoystickLeft));
            }
            // Joystick radius
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.joystickRadius,
                             80.f, 220.f, T(StrKey::Settings_JoystickRadius),
                             5.f, [this](float){ notifySettingsChanged(); });
            }
            // Deadzone
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.joystickDeadzone,
                             0.05f, 0.40f, T(StrKey::Settings_JoystickDeadzone),
                             0.01f, [this](float){ notifySettingsChanged(); });
            }
            // Прозрачность джойстика
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.joystickOpacity,
                             0.2f, 1.0f, T(StrKey::Settings_JoystickOpacity),
                             0.05f, [this](float){ notifySettingsChanged(); });
            }
            // Размер кнопок
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.buttonScale,
                             0.6f, 1.6f, T(StrKey::Settings_ButtonScale),
                             0.05f, [this](float){ notifySettingsChanged(); });
            }
            // Прозрачность кнопок
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.buttonOpacity,
                             0.2f, 1.0f, T(StrKey::Settings_ButtonOpacity),
                             0.05f, [this](float){ notifySettingsChanged(); });
            }
            // Раскладка кнопок (ТЗ 5.2): нажал — и сразу видишь HUD,
            // по которому раскладываешь. Тумблер «режим перемещения»
            // заставлял выходить из настроек, чтобы увидеть, что вышло.
            if (Rect r; nextRow(r)) {
                drawButton(r, T(StrKey::Settings_ButtonLayout), ButtonTone::Normal,
                           true, [this]() { openButtonLayout(); });
            }
            break;
        }

        case SettingsTab::Ui: {
            if (Rect r; nextRow(r)) {
                // Пределы — те же, что у Metrics: ползунок шёл от 0.75
                // до 1.5, а масштаб молча упирался в 0.85 и 1.30, и
                // крайние четверти ползунка не делали ничего.
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.uiScale, theme::USER_SCALE_MIN,
                             theme::USER_SCALE_MAX,
                             T(StrKey::Settings_UiScale), 0.05f,
                             [this](float){ notifySettingsChanged(); });
            }
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.uiOpacity, 0.4f, 1.0f,
                             T(StrKey::Settings_UiOpacity), 0.05f,
                             [this](float){ notifySettingsChanged(); });
            }
            if (Rect r; nextRow(r)) {
                int idx = ui_.pushInteractiveRect(r, [this]() {
                    cfg::settings().showFps = !cfg::settings().showFps; notifySettingsChanged();
                });
                toggleWidget(ui_, r, idx, &s.showFps, T(StrKey::Settings_ShowFps));
            }
            if (Rect r; nextRow(r)) {
                int idx = ui_.pushInteractiveRect(r, [this]() {
                    cfg::settings().showCoordinates = !cfg::settings().showCoordinates;
                    notifySettingsChanged();
                });
                toggleWidget(ui_, r, idx, &s.showCoordinates, T(StrKey::Settings_ShowCoordinates));
            }
#if VOXEL_DEV_TOOLS
            // Окно отладки — рядом с остальной служебной информацией.
            // В выпуске его нет (VOXEL_DEV_TOOLS=0, план защиты, 2.6).
            if (Rect r; nextRow(r)) {
                drawButton(r, T(StrKey::Debug_Open), ButtonTone::Normal, true,
                           [this]() { openDebugWindow(); });
            }
#endif
            break;
        }

        case SettingsTab::Audio: {
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.masterVolume, 0.f, 1.f,
                             T(StrKey::Settings_Master), 0.05f,
                             [this](float){ notifySettingsChanged(); });
            }
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.musicVolume, 0.f, 1.f,
                             T(StrKey::Settings_Music), 0.05f,
                             [this](float){ notifySettingsChanged(); });
            }
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.sfxVolume, 0.f, 1.f,
                             T(StrKey::Settings_Sfx), 0.05f,
                             [this](float){ notifySettingsChanged(); });
            }
            break;
        }

        case SettingsTab::Game: {
            // Language cycle
            if (Rect r; nextRow(r)) {
                const char* opts[(u32)cfg::Language::Count] = {
                    cfg::languageName(cfg::Language::English),
                    cfg::languageName(cfg::Language::Russian),
                };
                u32 cur = (u32)s.language;
                int idx = ui_.pushInteractiveRect(r, [this]() {
                    u32 n = (u32)cfg::settings().language + 1;
                    if (n >= (u32)cfg::Language::Count) n = 0;
                    cfg::settings().language = (cfg::Language)n;
                    cfg::L().setLanguage(cfg::settings().language);
                    notifySettingsChanged();
                });
                cycleWidget(ui_, r, idx, T(StrKey::Settings_Language), opts,
                            (u32)cfg::Language::Count, &cur);
            }
            if (Rect r; nextRow(r)) {
                int idx = ui_.pushInteractiveRect(r, [this]() {
                    cfg::settings().autosaveEnabled = !cfg::settings().autosaveEnabled; notifySettingsChanged();
                });
                toggleWidget(ui_, r, idx, &s.autosaveEnabled,
                             T(StrKey::Settings_Autosave));
            }
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.autosaveInterval, 60.f, 900.f,
                             T(StrKey::Settings_AutosaveInterval), 30.f,
                             [this](float){ notifySettingsChanged(); });
            }
            // Журнал: выключается целиком, вместе с logcat. Отчёт о
            // падении пишется всё равно — см. core/crashlog.h.
            if (Rect r; nextRow(r)) {
                int idx = ui_.pushInteractiveRect(r, [this]() {
                    cfg::settings().logEnabled = !cfg::settings().logEnabled;
                    notifySettingsChanged();
                });
                toggleWidget(ui_, r, idx, &s.logEnabled,
                             T(StrKey::Settings_Logging));
            }
            // Изометрический снимок мира — не настройка, а действие,
            // поэтому кнопка, а не переключатель.
            if (Rect r; nextRow(r)) {
                drawButton(r, T(StrKey::Iso_Open), ButtonTone::Normal, true, [this]() {
                    openScreen(Screen::IsoSnapshot);
                    if (onIsoParamsChanged) onIsoParamsChanged();
                });
            }
            // Слои генерации — рядом со снимком: тоже взгляд на мир
            // сверху, только по звеньям генератора, а не рендером.
            if (Rect r; nextRow(r)) {
                drawButton(r, T(StrKey::GenL_Open), ButtonTone::Normal, true, [this]() {
                    openScreen(Screen::GenLayers);
                });
            }
            // Правовая информация — справка, а не настройка: чья
            // программа, что с данными игрока, чьи библиотеки внутри.
            // Здесь, а не в главном меню: настройки открываются и из
            // меню, и из паузы, и меню не теряет места под игру.
            if (Rect r; nextRow(r)) {
                drawButton(r, T(StrKey::Legal_Open), ButtonTone::Normal, true, [this]() {
                    openScreen(Screen::Legal);
                });
            }
            break;
        }

        case SettingsTab::Render:
            // Своя раскладка: группы с заголовками, см. settings_graphics.cpp.
            drawGraphicsTab(sliderRows);
            break;

        default: break;
    }
    ui_.clearClip();

    // «Сбросить всё» — обычной кнопкой и с вопросом. Красная плашка
    // была единственной такой кнопкой в игре и кричала громче
    // заголовка; об опасности говорит подтверждение, как у удаления
    // сохранения и выхода.
    drawButton(L.resetAll, T(StrKey::Settings_ResetAll), ButtonTone::Normal, true,
               [this]() {
        askConfirm(T(StrKey::Settings_ResetAll), T(StrKey::Reset), [this]() {
            cfg::Settings def{};
            // Пресет по умолчанию — Auto, и он начинает со своего
            // уровня, а не с полей по умолчанию.
            cfg::applyPreset(def.graphics);
            cfg::settings() = def;
            cfg::L().setLanguage(cfg::settings().language);
            // Через общий путь: он пересобирает раскладку. Сброс звал
            // игру напрямую, и сброшенный масштаб интерфейса вступал
            // в силу только со следующим ползунком — посреди его
            // перетаскивания.
            notifySettingsChanged();
        });
    });
    ui_.setWidgetTextScale(theme::TEXT_BODY);

    bool onSlider = false;
    if (ui_.hasActivePointer())
        for (const Rect& r : sliderRows)
            if (r.contains(ui_.pointerX(), ui_.pointerY())) onSlider = true;
    feedScrollDrag(settingsScroll, L.view, onSlider);
    // Полоса прокрутки: видно, что вниз есть ещё.
    if (settingsScroll.maxOffset > 0.f) {
        const f32 bw = layout_.dp(theme::SPACE_XS_DP);
        const f32 content = L.view.h + settingsScroll.maxOffset;
        const f32 bh = std::max(layout_.dp(theme::SPACE_L_DP), L.view.h * L.view.h / content);
        const f32 by = L.view.y + (L.view.h - bh) * (settingsScroll.offset / settingsScroll.maxOffset);
        ui_.rect(panel.x + panel.w - bw * 2.f, by, bw, bh, theme::Stroke);
    }
}

// ============================================================
// Skill Tree
// ============================================================
void UiSystem::drawSkillTreeScreen(player::Player& player) {
    drawMenuBackdrop(cfg::tr("TREE OF KNOWLEDGE"));

    auto* tree = player.skillTree();
    if (!tree) return;

    drawCloseButton([this]() { closeToPrevious(); });

    // Сколько очков осталось — в строке заголовка, слева от кнопки
    // закрытия.
    //
    // Стояло это по `screenW_ - 340.f` от верха, то есть на кнопке
    // закрытия при узком экране и в пустоте при широком.
    {
        const Rect r = layout_.titleAction(POINTS_LABEL_W_DP);
        char ptsBuf[64];
        std::snprintf(ptsBuf, sizeof(ptsBuf), cfg::tr("Skill Points: %d"),
                      tree->unspentPoints);
        const f32 tw = ui_.textWidth(ptsBuf, theme::TEXT_LABEL);
        ui_.text(ptsBuf, r.x + r.w - tw,
                 r.y + (r.h - ui_.textHeight(theme::TEXT_LABEL)) * 0.5f,
                 theme::TEXT_LABEL,
                 tree->unspentPoints > 0 ? theme::Accent : theme::TextPrimary);
    }

    // Три столбца ветвей.
    //
    // Раньше столбцы считались от ширины экрана и начинались с
    // постоянных 150 точек сверху: на 1280x720 шапки ветвей
    // ложились на заголовок экрана, а третий столбец накрывал
    // кнопку закрытия — экран нельзя было закрыть.
    const Rect area = layout_.menuArea();
    const f32 gap   = layout_.dp(theme::SPACE_M_DP);
    const f32 colW  = (area.w - gap * 2.f) / 3.f;
    const f32 headH = layout_.dp(theme::SPACE_XXL_DP);

    const SkillBranch branches[3] = {
        SkillBranch::Strength, SkillBranch::Agility, SkillBranch::Wisdom,
    };
    const char* branchNames[3] = { cfg::tr("STRENGTH"), cfg::tr("AGILITY"),
                                   cfg::tr("WISDOM") };
    // Цвет ветви — тот же, что у характеристики на экране атрибутов:
    // сила — цвет здоровья, ловкость — выносливости, мудрость — маны.
    const UiColor branchColors[3] = { theme::Hp, theme::Sp, theme::Mp };

    // Сколько узлов в самой длинной ветви — столько рядов и считаем.
    u16 maxNodes = 1;
    for (int b = 0; b < 3; ++b) {
        u16 n = 0;
        skillTree().nodesInBranch(branches[b], n);
        if (n > maxNodes) maxNodes = n;
    }

    // Восемь узлов в столбце не помещаются ни на один телефон в
    // портретной высоте 720: ряд ниже цели касания делать нельзя, а
    // восемь целей касания — это 384 точки при 200 доступных.
    // Поэтому столбцы прокручиваются, все три разом: это
    // параллельные списки одной длины.
    const Rect rows{ area.x, area.y + headH + gap,
                     area.w, area.h - headH - gap };
    const auto grid = layout_.cardGrid(rows, 3, theme::TOUCH_MIN_DP);

    // Окно — вся область рядов: ряд на краю режется, а не пропадает.
    skillScroll.setContentHeight((f32)maxNodes * grid.rowStride() - grid.gap,
                                 rows.h);
    feedScrollDrag(skillScroll, rows);

    for (int b = 0; b < 3; ++b) {
        const f32 cx = area.x + (f32)b * (colW + gap);

        // Шапка ветви — плашкой темы с цветной полосой снизу, как
        // полоса слева у строки атрибута: цвет опознаёт, но не
        // заливает.
        ui_.rect(cx, area.y, colW, headH, theme::PanelRaised);
        ui_.rect(cx, area.y + headH - layout_.dp(4.f), colW, layout_.dp(4.f),
                 branchColors[b]);
        const f32 tw = ui_.textWidth(branchNames[b], theme::TEXT_LABEL);
        ui_.text(branchNames[b], cx + (colW - tw) * 0.5f,
                 area.y + (headH - ui_.textHeight(theme::TEXT_LABEL)) * 0.5f,
                 theme::TEXT_LABEL, theme::TextPrimary);

        u16 nodeCount = 0;
        const auto* nodes = skillTree().nodesInBranch(branches[b], nodeCount);

        // Ряды обрезаны по своей области: на краю узел виден частью и
        // нажимается только там, где виден, — ни на шапку ветви, ни
        // на пояс он не ложится.
        ui_.setClip(rows);
        for (u16 i = 0; i < nodeCount; ++i) {
            const auto& def = nodes[i];
            Rect nr = grid.at((u32)b, (u32)i);
            nr.y -= skillScroll.offset;
            if (nr.y + nr.h <= rows.y) continue;
            if (nr.y >= rows.y + rows.h) break;

            bool maxed   = tree->rank(def.id) >= def.maxRank;
            bool canOpen = tree->canUnlock(def.id);
            u8   rank    = tree->rank(def.id);

            int ni = ui_.pushInteractiveRect(nr, [this, id = def.id]() {
                player::ScreenAction a; a.kind = player::ScreenActionKind::UnlockSkill; a.recipe = (u32)id;
                act(a);
            });
            const bool pressed = ui_.isInteractivePressed(ni);

            // Узел — плашкой темы, как любая кнопка. Взятый до конца —
            // рамкой и подписью акцента, как выбранное; закрытый —
            // утоплен и приглушён, как выключенное.
            const UiColor bg = pressed ? theme::Accent
                             : (canOpen || maxed) ? theme::PanelRaised
                             : withAlpha(theme::Panel, theme::ALPHA_DISABLED);
            ui_.rect(nr.x, nr.y, nr.w, nr.h, bg);
            ui_.rectOutline(nr.x, nr.y, nr.w, nr.h,
                            layout_.dp(maxed ? theme::STROKE_SELECTED_DP : theme::STROKE_DP),
                            pressed ? theme::AccentPressed
                                    : (maxed ? theme::Accent : theme::Stroke));

            char label[96];
            std::snprintf(label, sizeof(label), "%s  [%u/%u]",
                          cfg::tr(def.name), (unsigned)rank,
                          (unsigned)def.maxRank);
            ui_.text(label, nr.x + layout_.dp(theme::SPACE_S_DP),
                     nr.y + (nr.h - ui_.textHeight(theme::TEXT_LABEL)) * 0.5f,
                     theme::TEXT_LABEL,
                     pressed ? theme::Ink
                             : maxed ? theme::Accent
                             : canOpen ? theme::TextPrimary : theme::TextDisabled);
        }
        ui_.clearClip();
    }
}

// ============================================================
// Attributes
// ============================================================
void UiSystem::commitAttrDraft() {
    // Вкладывает такт: черновик уходит действием, а здесь забывается.
    // Проверяет его исполнение — очков могло стать меньше, пока экран
    // был открыт (player::perform).
    player::ScreenAction a;
    a.kind = player::ScreenActionKind::SpendAttributes;
    for (u32 i = 0; i < 4; ++i) a.attrs[i] = (i8)std::clamp(attrDraft[i], 0, 127);
    attrDraft = {};
    act(a);
}

void UiSystem::drawAttributesScreen(player::Player& player) {
    drawMenuBackdrop(T(StrKey::Menu_Attributes));

    auto* prog = player.progression();
    auto* attr = player.attributes();
    if (!prog || !attr) return;
    auto* reg = player.registryHandle();
    const auto* buffs = reg
        ? reg->get<progression::AttributeBuffs>(player.entity()) : nullptr;

    const Rect title = layout_.menuTitle();
    // Закрыть — значит отказаться от черновика: вложение идёт только
    // через «Применить».
    drawCloseButton([this]() { attrDraft = {}; closeToPrevious(); });

    i32 drafted = 0;
    for (i32 d : attrDraft) drafted += std::max(0, d);
    const i32 left = std::max(0, prog->availableAttrPoints - drafted);

    // ---- Применить ----
    const Rect apply = attrApplyButton();
    drawButton(apply, T(StrKey::Apply), ButtonTone::Primary, drafted > 0,
               [this]() { commitAttrDraft(); });

    // Свободные очки — то, ради чего сюда заходят. Подпись — «очки»:
    // здесь стояло «УР», и свободное очко, возвращённое кнопкой «−»,
    // читалось как поднятый уровень.
    //
    // Место между заголовком и «Применить» на узком экране — на одно
    // число: тогда подпись опускается, число остаётся.
    char pts[64];
    std::snprintf(pts, sizeof(pts), cfg::tr("POINTS %d"), left);
    {
        const char* head = T(StrKey::Menu_Attributes);
        const f32 hs = ui_.fitScale(head, title.w, theme::TEXT_TITLE);
        const f32 from = title.x + ui_.textWidth(head, hs) + layout_.dp(theme::SPACE_L_DP);
        const f32 room = apply.x - layout_.dp(theme::SPACE_L_DP) - from;
        if (ui_.textWidth(pts, theme::TEXT_BODY) > room)
            std::snprintf(pts, sizeof(pts), "%d", left);
    }
    const f32 pw = ui_.textWidth(pts, theme::TEXT_BODY);
    ui_.text(pts, apply.x - layout_.dp(theme::SPACE_L_DP) - pw,
             title.y + (title.h - ui_.textHeight(theme::TEXT_BODY)) * 0.5f,
             theme::TEXT_BODY, left > 0 ? theme::Accent : theme::TextSecondary);

    struct AttrRow { const char* label; const char* desc; i32 value; UiColor color; };
    const AttrRow rows[4] = {
        { cfg::tr("STRENGTH"),     cfg::tr("+MELEE DAMAGE, +CRIT DAMAGE"),
          attr->strength,     theme::Hp },
        { cfg::tr("AGILITY"),      cfg::tr("+ATTACK SPEED, +CRIT, +MOVE"),
          attr->agility,      theme::Sp },
        { cfg::tr("INTELLIGENCE"), cfg::tr("+MANA, +SPELL POWER"),
          attr->intelligence, theme::Mp },
        { cfg::tr("ENDURANCE"),    cfg::tr("+HEALTH, +RESIST, +STAMINA"),
          attr->endurance,    theme::Accent },
    };

    for (u32 i = 0; i < 4; ++i) {
        const Rect r = layout_.attrRow(i);
        ui_.rect(r.x, r.y, r.w, r.h, theme::PanelRaised);
        ui_.rectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::STROKE_DP),
                        theme::Stroke);
        // Цветная полоса слева — опознавательный знак характеристики.
        ui_.rect(r.x, r.y, layout_.dp(6.f), r.h, rows[i].color);

        const f32 tx = r.x + layout_.dp(theme::SPACE_L_DP);
        ui_.text(rows[i].label, tx, r.y + layout_.dp(theme::SPACE_M_DP),
                 theme::TEXT_BODY, theme::TextPrimary);
        ui_.text(rows[i].desc, tx,
                 r.y + r.h - layout_.dp(theme::SPACE_M_DP)
                     - ui_.textHeight(theme::TEXT_CAPTION),
                 theme::TEXT_CAPTION, theme::TextSecondary);

        // Число — вложенное вместе с черновиком. Черновик виден
        // акцентом и прибавкой «+N»: это ещё не вложено.
        const i32 draft = std::max(0, attrDraft[i]);
        // Действующий эликсир показан прибавкой рядом с числом. Иначе
        // выпитый эликсир никак себя не обнаруживает: очки те же, а
        // считается игра по другим.
        const i32 bonus = buffs ? buffs->add[i] : 0;

        char val[16];
        std::snprintf(val, sizeof(val), "%d", rows[i].value + draft);
        const Rect minus = layout_.attrButton(i, false);
        const f32 vw = ui_.textWidth(val, theme::TEXT_TITLE);
        const f32 vx = minus.x - layout_.dp(theme::SPACE_L_DP) - vw;
        ui_.text(val, vx, r.y + (r.h - ui_.textHeight(theme::TEXT_TITLE)) * 0.5f,
                 theme::TEXT_TITLE, draft > 0 ? theme::Accent : theme::TextPrimary);
        char add[32] = "";
        if (draft > 0 && bonus > 0)
            std::snprintf(add, sizeof(add), "+%d  %+d", draft, bonus);
        else if (draft > 0)
            std::snprintf(add, sizeof(add), "+%d", draft);
        else if (bonus > 0)
            std::snprintf(add, sizeof(add), "%+d", bonus);
        if (add[0]) {
            const f32 aw = ui_.textWidth(add, theme::TEXT_CAPTION);
            ui_.text(add, vx - layout_.dp(theme::SPACE_S_DP) - aw,
                     r.y + (r.h - ui_.textHeight(theme::TEXT_CAPTION)) * 0.5f,
                     theme::TEXT_CAPTION, theme::Accent);
        }

        // ---- убавить: только из черновика ----
        const bool canSub = draft > 0;
        {
            const int idx = ui_.pushInteractiveRect(minus, [this, i]() {
                if (attrDraft[i] > 0) attrDraft[i] -= 1;
            });
            drawStepper(minus, "-", ui_.isInteractivePressed(idx) && canSub, canSub);
        }

        // ---- прибавить: в черновик ----
        const bool canAdd = left > 0 &&
                            rows[i].value + draft < progression::ATTR_MAX;
        {
            const Rect pr = layout_.attrButton(i, true);
            const int idx = ui_.pushInteractiveRect(pr, [this, i, canAdd]() {
                if (canAdd) attrDraft[i] += 1;
            });
            drawStepper(pr, "+", ui_.isInteractivePressed(idx) && canAdd, canAdd);
        }
    }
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
    ui_.rect(r.x, r.y, r.w, r.h, fill);
    ui_.rectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::STROKE_DP), edge);
    if (label && label[0]) {
        const f32 ls = ui_.fitScale(label, r.w - layout_.dp(theme::SPACE_S_DP) * 2.f,
                                    theme::TEXT_BODY);
        const f32 tw = ui_.textWidth(label, ls);
        ui_.text(label, r.x + (r.w - tw) * 0.5f,
                 r.y + (r.h - ui_.textHeight(ls)) * 0.5f, ls,
                 !enabled ? theme::TextDisabled
                          : (pressed || primary ? theme::Ink : theme::TextPrimary));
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
    ui_.rect(r.x, r.y, r.w, r.h, fill);
    ui_.rectOutline(r.x, r.y, r.w, r.h,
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
// Dialogue
// ============================================================
DialogueLayout UiSystem::dialogueLayout(const std::string& text, u32 choiceCount,
                                        bool hasName) const {
    DialogueLayout D;
    const f32 pad = layout_.dp(theme::PANEL_PAD_DP);
    const f32 full = layout_.dialoguePanelFor(0.f).w;
    D.textW = full - pad * 2.f;

    const f32 nameH = hasName ? ui_.textHeight(theme::TEXT_LABEL)
                              + layout_.dp(theme::SPACE_M_DP)
                              : 0.f;
    const f32 textH = ui_.wrappedHeight(text, D.textW, theme::TEXT_BODY);
    const f32 above = pad + nameH + textH + layout_.dp(theme::SPACE_L_DP);

    // Колонок столько, чтобы ответы поместились: в одну — пока влезает,
    // иначе в две, в три. Ширины у ответов в избытке, высоты — нет.
    const f32 maxH = layout_.dialoguePanelMaxH();
    D.cols = 1;
    while (D.cols < HudLayout::DIALOGUE_MAX_COLS &&
           above + layout_.dialogueChoicesH(choiceCount, D.cols) + pad > maxH)
        ++D.cols;

    D.panel = layout_.dialoguePanelFor(
        above + layout_.dialogueChoicesH(choiceCount, D.cols) + pad);
    D.textX = D.panel.x + pad;
    D.nameY = D.panel.y + pad;
    D.textY = D.nameY + nameH;

    const f32 choicesY = D.panel.y + above;
    for (u32 i = 0; i < choiceCount; ++i) {
        const Rect r = layout_.dialogueChoice(D.panel, choicesY, i, D.cols);
        if (r.y + r.h > D.panel.y + D.panel.h - pad + 0.5f) break;   // не влезло
        D.choices.push_back(r);
    }
    return D;
}

void UiSystem::drawDialogueScreen(player::Player& player,
                                  world::ChunkManager& world) {
    auto* dlg = player.activeDialogue();
    if (!dlg || !dlg->active) { resetTo(Screen::Hud); return; }

    npc::DialogueNode* node = dlg->findNode(dlg->currentNodeId);
    if (!node) { resetTo(Screen::Hud); return; }

    // Затемняем мир слабее, чем под меню: разговор идёт В мире, а не
    // поверх него, и собеседника должно быть видно.
    ui_.rect(0, 0, (f32)screenW_, (f32)screenH_,
             withAlpha(theme::Ink, (u8)(theme::ALPHA_SCRIM / 2)));

    // Кто говорит: имя собеседника. Его не было — реплика висела в
    // пустоте, и понять, с кем идёт разговор, можно было только по
    // тому, на кого смотришь.
    const char* speaker = nullptr;
    if (auto* reg = player.registryHandle()) {
        if (auto* tag = reg->get<npc::NpcTag>(dlg->npcEntity)) {
            if (npc::npcRegistry().get(tag->id).name)
                speaker = npc::npcRegistry().name(tag->id);
        }
    }

    const DialogueLayout D = dialogueLayout(node->text,
                                            (u32)node->choices.size(),
                                            speaker != nullptr);
    const Rect panel = D.panel;
    ui_.rect(panel.x, panel.y, panel.w, panel.h,
             withAlpha(theme::Panel, theme::ALPHA_PANEL));
    ui_.rectOutline(panel.x, panel.y, panel.w, panel.h,
                    layout_.dp(theme::STROKE_SELECTED_DP), theme::Accent);

    if (speaker)
        ui_.text(speaker, D.textX, D.nameY, theme::TEXT_LABEL, theme::Accent);

    // ---- Реплика ----
    //
    // С переносом по словам: раньше длинная строка уходила за панель.
    ui_.textWrapped(node->text, D.textX, D.textY, D.textW,
                    theme::TEXT_BODY, theme::TextPrimary);

    // ---- Варианты ----
    //
    // Раскладка отдаёт только те, что помещаются целиком: вариант за
    // краем панели не рисуется и не ловит касаний.
    for (usize i = 0; i < node->choices.size(); ++i) {
        if (i >= D.choices.size()) break;
        const Rect cr = D.choices[i];

        // Игрока берём указателем, а не ссылкой на ссылку: обработчик
        // переживает кадр, а ссылочная переменная — нет.
        // Выбор — действием: ответ исполняет такт. С ним уходят
        // собеседник (устойчивым номером) и узел, на который отвечали:
        // пришедший позже выбор к другой реплике не применится.
        const int idx = ui_.pushInteractiveRect(cr, [this, pl = &player, i]() {
            auto* d = pl->activeDialogue();
            auto* reg = pl->registryHandle();
            if (!d || !d->active || !reg) return;
            player::ScreenAction a;
            a.kind = player::ScreenActionKind::DialogueChoice;
            a.slot = (u32)i;
            a.dst = (i32)d->currentNodeId;
            a.target = reg->stableId((ecs::Entity)d->npcEntity);
            act(a);
        });
        const bool pressed = ui_.isInteractivePressed(idx);

        ui_.rect(cr.x, cr.y, cr.w, cr.h,
                 pressed ? theme::Accent : theme::PanelRaised);
        ui_.rectOutline(cr.x, cr.y, cr.w, cr.h,
                        layout_.dp(pressed ? theme::STROKE_SELECTED_DP
                                           : theme::STROKE_DP),
                        pressed ? theme::AccentPressed : theme::Stroke);

        char line[256];
        std::snprintf(line, sizeof(line), "%d. %s",
                      (int)(i + 1), node->choices[i].text.c_str());
        ui_.text(line, cr.x + layout_.dp(theme::SPACE_M_DP),
                 cr.y + (cr.h - ui_.textHeight(theme::TEXT_BODY)) * 0.5f,
                 theme::TEXT_BODY, pressed ? theme::Ink : theme::TextPrimary);
    }
}

// ============================================================
// Quest Log
// ============================================================
void UiSystem::drawQuestLogScreen(player::Player& player) {
    drawMenuBackdrop(T(StrKey::Quest_Title));
    drawCloseButton([this]() { closeToPrevious(); });

    auto* log = player.questLog();
    auto* reg = player.registryHandle();
    if (!log || !reg) return;

    // ---- Список ----
    //
    // Раньше здесь для активных заданий печаталось ТОЛЬКО ИХ ЧИСЛО:
    // игрок с тремя заданиями видел «3». Ни названий, ни целей, ни
    // прогресса — то есть главный вопрос «что мне делать сейчас»
    // журнал не отвечал вовсе.
    // Список ПРОКРУЧИВАЕТСЯ, а не обрывается на первых строках.
    //
    // Строк помещается мало: на 1280x720 — две, на 2400x1080 — три.
    // Всё, что дальше, просто не рисовалось: игрок с пятью заданиями
    // видел два и не мог добраться до остальных. Ровно то же было у
    // ячеек сумки, и лечится оно тем же — прокруткой.
    const Rect listArea = layout_.questList();
    u32 row = 0;

    auto rowButton = [&](const std::string& label, f32 pct, bool done,
                         i32 questIdx) {
        const Rect base = layout_.questRow(row++);
        const Rect r{ base.x, base.y - questScroll.offset, base.w, base.h };

        // Строка на краю видна частью: список обрезан по своей
        // области (UiContext::setClip), и поверх заголовка ничего не
        // ляжет. Пропускается только целиком невидимая.
        if (r.y >= listArea.y + listArea.h || r.y + r.h <= listArea.y) return;

        const int idx = ui_.pushInteractiveRect(r, [this, questIdx]() {
            selectedQuest = (selectedQuest == questIdx) ? -1 : questIdx;
        });
        const bool pressed  = ui_.isInteractivePressed(idx);
        const bool selected = (questIdx >= 0 && selectedQuest == questIdx);

        ui_.rect(r.x, r.y, r.w, r.h,
                 pressed ? theme::Accent : theme::PanelRaised);
        ui_.rectOutline(r.x, r.y, r.w, r.h,
                        layout_.dp(selected ? theme::STROKE_SELECTED_DP
                                            : theme::STROKE_DP),
                        selected ? theme::Accent : theme::Stroke);

        ui_.text(label, r.x + layout_.dp(theme::SPACE_M_DP),
                 r.y + layout_.dp(theme::SPACE_S_DP),
                 theme::TEXT_BODY,
                 pressed ? theme::Ink
                         : (done ? theme::TextSecondary : theme::TextPrimary));

        // Полоса прогресса прямо в строке: сколько осталось, видно
        // не открывая подробности.
        const f32 bh = layout_.dp(4.f);
        const f32 by = r.y + r.h - bh - layout_.dp(theme::SPACE_S_DP);
        const f32 bx = r.x + layout_.dp(theme::SPACE_M_DP);
        const f32 bw = r.w - layout_.dp(theme::SPACE_M_DP) * 2.f;
        ui_.rect(bx, by, bw, bh, theme::XpBed);
        ui_.rect(bx, by, bw * pct, bh, done ? theme::Success : theme::Accent);
    };

    // Активные — первыми: они и есть ответ на «что делать сейчас».
    ui_.text(T(StrKey::Quest_Active), layout_.questList().x,
             layout_.questList().y - layout_.dp(theme::SPACE_M_DP)
                 - ui_.textHeight(theme::TEXT_LABEL),
             theme::TEXT_LABEL, theme::Accent);

    ui_.setClip(listArea);
    if (log->activeQuests.empty()) {
        const Rect r = layout_.questRow(row++);
        ui_.text(T(StrKey::Quest_None), r.x + layout_.dp(theme::SPACE_M_DP),
                 r.y + (r.h - ui_.textHeight(theme::TEXT_BODY)) * 0.5f,
                 theme::TEXT_BODY, theme::TextDisabled);
    }

    for (usize i = 0; i < log->activeQuests.size(); ++i) {
        auto* q = reg->get<quests::Quest>(log->activeQuests[i]);
        if (!q) continue;
        rowButton(quests::questTitle(*q), q->progressPct(),
                  q->isComplete(), (i32)i);
    }

    // Выполненные — ниже и приглушённо.
    for (usize i = 0; i < log->history.size(); ++i) {
        const auto& h = log->history[log->history.size() - 1 - i];
        rowButton(quests::questTitle(h), 1.f, true, -1);
    }
    ui_.clearClip();

    // Сколько строк вышло — столько и прокручивается.
    {
        const Rect probe = layout_.questRow(0);
        const f32 step = layout_.questRow(1).y - probe.y;
        questScroll.setContentHeight((f32)row * step, listArea.h);
        feedScrollDrag(questScroll, listArea);
    }

    drawQuestDetails(player);
}

// ============================================================
// Подробности задания
// ============================================================
void UiSystem::drawQuestDetails(player::Player& player) {
    const Rect d = layout_.questDetails();
    ui_.rect(d.x, d.y, d.w, d.h, theme::Panel);
    ui_.rectOutline(d.x, d.y, d.w, d.h, layout_.dp(theme::STROKE_DP),
                    theme::Stroke);

    auto* log = player.questLog();
    auto* reg = player.registryHandle();
    const f32 pad = layout_.dp(theme::PANEL_PAD_DP);

    if (!log || !reg || selectedQuest < 0 ||
        selectedQuest >= (i32)log->activeQuests.size()) {
        ui_.text(T(StrKey::Quest_None), d.x + pad, d.y + pad,
                 theme::TEXT_LABEL, theme::TextDisabled);
        return;
    }

    auto* q = reg->get<quests::Quest>(log->activeQuests[(usize)selectedQuest]);
    if (!q) return;

    const f32 tw = d.w - pad * 2.f;
    f32 y = d.y + pad;

    const std::string title = quests::questTitle(*q);
    if (!title.empty()) {
        y += ui_.textWrapped(title, d.x + pad, y, tw,
                             theme::TEXT_BODY, theme::TextPrimary);
        y += layout_.dp(theme::SPACE_M_DP);
    }
    const std::string desc = quests::questDescription(*q);
    if (!desc.empty()) {
        y += ui_.textWrapped(desc, d.x + pad, y, tw,
                             theme::TEXT_LABEL, theme::TextSecondary);
        y += layout_.dp(theme::SPACE_L_DP);
    }

    // ---- Сколько сделано ----
    char prog[64];
    std::snprintf(prog, sizeof(prog), "%d / %d",
                  (int)q->progress, (int)q->tmpl.requiredCount);
    ui_.text(prog, d.x + pad, y, theme::TEXT_BODY,
             q->isComplete() ? theme::Success : theme::TextPrimary);
    y += ui_.textHeight(theme::TEXT_BODY) + layout_.dp(theme::SPACE_S_DP);

    const f32 bh = layout_.dp(6.f);
    ui_.rect(d.x + pad, y, tw, bh, theme::XpBed);
    ui_.rect(d.x + pad, y, tw * q->progressPct(), bh,
             q->isComplete() ? theme::Success : theme::Accent);
    y += bh + layout_.dp(theme::SPACE_L_DP);

    // ---- За что ----
    ui_.text(T(StrKey::Quest_Rewards), d.x + pad, y,
             theme::TEXT_LABEL, theme::Accent);
    y += ui_.textHeight(theme::TEXT_LABEL) + layout_.dp(theme::SPACE_S_DP);

    char rew[96];
    if (q->rewards.xp) {
        std::snprintf(rew, sizeof(rew), "%s +%llu", T(StrKey::Hud_Xp),
                      (unsigned long long)q->rewards.xp);
        ui_.text(rew, d.x + pad, y, theme::TEXT_LABEL, theme::Xp);
        y += ui_.textHeight(theme::TEXT_LABEL) + layout_.dp(theme::SPACE_XS_DP);
    }
    if (q->rewards.gold) {
        std::snprintf(rew, sizeof(rew), "%s +%u", T(StrKey::Hud_Gold),
                      (unsigned)q->rewards.gold);
        ui_.text(rew, d.x + pad, y, theme::TEXT_LABEL, theme::Accent);
        y += ui_.textHeight(theme::TEXT_LABEL) + layout_.dp(theme::SPACE_XS_DP);
    }
    if (q->rewards.itemCount) {
        // «x3» без названия — не обещание, а загадка. Номер здесь
        // блочный, имя спрашивается у реестра предметов ровно тем
        // же переводом, каким награда и выдаётся (grantRewards).
        const u16 itemId = items::items().blockToItem(q->rewards.itemBlockId);
        if (itemId != items::ITEM_NONE) {
            std::snprintf(rew, sizeof(rew), "%s x%u",
                          items::items().name(itemId),
                          (unsigned)q->rewards.itemCount);
            ui_.text(rew, d.x + pad, y, theme::TEXT_LABEL, theme::TextSecondary);
        }
    }
}

// ============================================================
// Текущая цель на HUD
// ============================================================
//
// Чтобы узнать, что делать, приходилось открывать журнал — а журнал
// показывал только ЧИСЛО активных заданий. Строка на HUD отвечает на
// этот вопрос, не прерывая игру.
// ============================================================
// Откуда бьют
// ============================================================
//
// Полоса цели отвечает на вопрос «кого бью я». На «кто бьёт меня»
// не отвечало ничто: обзор на телефоне узкий, и удар со спины игрок
// читал только по убывающей полоске здоровья — то есть узнавал о
// нём последним и не знал, куда повернуться.
//
// Дуга по краю свободного центра, а не стрелка и не мигание всего
// экрана: направление читается мгновенно, место занято ровно то,
// которое игра и так держит пустым, а сила удара видна по толщине и
// яркости — слабый укус и удар в половину здоровья обязаны
// различаться.
/// Куда идти за оставленным на месте гибели.
///
/// В воксельном мире ночью место гибели не найти: примет нет, а
/// узелок размером с блок. Поэтому — указатель на краю круга, тем
/// же углом, каким считается направление удара.
///
/// Отдельного поля «где я умер» нет: узелок и есть эта память.
/// Ищется он по признаку «ждёт» — истлевающие выпавшие предметы
/// таким не помечены, и указатель на них не наводится.
void UiSystem::drawLostGoldMark(player::Player& player) {
    auto* reg = player.registryHandle();
    if (!reg) return;
    const auto* tf = reg->get<ecs::Transform>(player.entity());
    if (!tf) return;

    // Ждущий узелок один: новая смерть сжигает прежний (DeathCost).
    // Ищется всё же ближайший — так указателю не важно, сколько их.
    const glm::vec3* best = nullptr;
    f32 bestD2 = 0.f;
    auto& pool = reg->pool<items::ItemPickup>();
    for (usize i = 0; i < pool.size(); ++i) {
        const ecs::Entity e = pool.entityAt((u32)i);
        const auto* pk = pool.get(e);
        if (!pk || !pk->waits) continue;
        const auto* ptf = reg->get<ecs::Transform>(e);
        if (!ptf) continue;
        const glm::vec3 d = ptf->position - tf->position;
        const f32 d2 = glm::dot(d, d);
        if (!best || d2 < bestD2) { best = &ptf->position; bestD2 = d2; }
    }
    if (!best) return;

    // Пришёл — указатель не нужен: узелок виден глазами и вот-вот
    // подберётся сам.
    if (bestD2 < 4.f) return;

    const f32 cx = (f32)screenW_ * 0.5f;
    const f32 cy = (f32)screenH_ * 0.5f;
    const f32 radius = layout_.hurtRingRadius();
    const f32 size   = layout_.hurtRingThickness();

    const f32 a = combat::hurtAngle(tf->position, viewYaw_, *best);
    const f32 px = cx + std::sin(a) * radius;
    const f32 py = cy - std::cos(a) * radius;

    ui_.rect(px - size * 0.5f, py - size * 0.5f, size, size,
             rgba(255, 220, 100, 210));
}

void UiSystem::drawHurtMarks(player::Player& player) {
    auto* reg = player.registryHandle();
    if (!reg) return;
    const auto* hm = reg->get<combat::HurtMarks>(player.entity());
    const auto* tf = reg->get<ecs::Transform>(player.entity());
    if (!hm || !tf) return;

    const f32 cx = (f32)screenW_ * 0.5f;
    const f32 cy = (f32)screenH_ * 0.5f;
    const f32 radius = layout_.hurtRingRadius();
    const f32 thick  = layout_.hurtRingThickness();

    for (const combat::HurtMark& m : hm->marks) {
        if (m.life <= 0.f) continue;

        const f32 fade = m.life / combat::HurtMarks::LIFETIME;
        const f32 a = combat::hurtAngle(tf->position, viewYaw_, m.from);

        // Дуга набирается короткими отрезками: своего примитива для
        // дуги у этого интерфейса нет, а заводить его ради одного
        // места — лишняя сущность.
        // Сегментов столько, чтобы квадраты перекрывались: при
        // семи между ними оставались просветы, и дуга читалась как
        // пунктир. Дуга должна быть дугой.
        constexpr u32 SEGMENTS = 13;
        const f32 half = ui::HudLayout::HURT_ARC_HALF;
        const f32 step = (half * 2.f) / (f32)SEGMENTS;
        const f32 grow = thick * (0.6f + 0.8f * m.weight);

        for (u32 i = 0; i < SEGMENTS; ++i) {
            const f32 ang = a - half + step * ((f32)i + 0.5f);
            // Экранные координаты: угол ноль — вверх (прямо перед
            // игроком), вправо — положительный.
            const f32 px = cx + std::sin(ang) * radius;
            const f32 py = cy - std::cos(ang) * radius;
            // К краям дуга сходит на нет — так она читается как
            // направление, а не как отрезок стены.
            const f32 w = grow * (0.45f + 0.55f * std::cos(
                              (ang - a) / half * 1.5707963f));
            const u8 alpha = (u8)(255.f * fade *
                                  (0.45f + 0.55f * m.weight));
            ui_.rect(px - w * 0.5f, py - w * 0.5f, w, w,
                     withAlpha(theme::Danger, alpha));
        }
    }
}

void UiSystem::drawQuestTracker(player::Player& player) {
    // Блок текущего задания — он же вход в журнал: касание открывает
    // журнал. Отдельной большой кнопки у журнала нет: цель задания и
    // так на экране, и ткнуть в неё — самый короткий путь к деталям.
    const Rect r = questTrackerRect();
    const f32 pad = layout_.dp(theme::SPACE_S_DP);

    const quests::Quest* q = nullptr;
    auto* log = player.questLog();
    auto* reg = player.registryHandle();
    if (log && reg) {
        for (auto e : log->activeQuests) {
            if (auto* c = reg->get<quests::Quest>(e)) { q = c; break; }
        }
    }
    const std::string title = q ? quests::questTitle(*q) : std::string();

    // Заданий нет — остаётся короткая подпись «журнал»: журнал хранит
    // и сданные задания, и без неё он был бы недостижим до первого
    // нового. Ширина — по подписи, а не по столбцу: пустое место не
    // должно ловить касания, предназначенные джойстику.
    Rect hit = r;
    if (title.empty()) {
        const char* lbl = T(StrKey::Menu_Quests);
        hit.w = std::min(r.w, std::max(ui_.textWidth(lbl, theme::TEXT_LABEL) + pad * 2.f,
                                       layout_.dp(theme::TOUCH_REGULAR_DP) * 1.5f));
    }

    const int idx = ui_.pushInteractiveRect(hit, [this]() {
        openScreen(Screen::QuestLog);
    });
    const bool pressed = ui_.isInteractivePressed(idx);

    // Подложка — чтобы блок читался нажимаемым, но тише полос: это
    // подсказка, а не кнопка меню.
    ui_.rect(hit.x, hit.y, hit.w, hit.h,
             hudTint(withAlpha(pressed ? theme::Accent : theme::Panel,
                               pressed ? theme::ALPHA_HUD : QUEST_BLOCK_ALPHA)));
    ui_.rect(hit.x, hit.y, layout_.dp(theme::STROKE_SELECTED_DP), hit.h,
             hudTint(theme::Accent));

    const f32 tx = hit.x + pad;
    if (title.empty()) {
        const f32 es = ui_.fitScale(T(StrKey::Menu_Quests), hit.w - pad * 2.f,
                                    theme::TEXT_LABEL, hit.h - pad * 2.f);
        ui_.text(T(StrKey::Menu_Quests), tx,
                 hit.y + (hit.h - ui_.textHeight(es)) * 0.5f, es,
                 hudTint(pressed ? theme::Ink : theme::TextSecondary));
        return;
    }

    // Две строки — название и счёт — самой крупной ступенью до
    // подписи, что встаёт в блок: блок в 40 dp высотой носил две
    // строки по 5 dp, а читать его приходится на ходу. Длинное
    // название ужимается, а не вылезает из блока, и в крайнем случае
    // сокращается.
    const f32 lineGap = layout_.dp(theme::SPACE_XS_DP);
    const f32 textW = hit.x + hit.w - pad - tx;
    const f32 lineMaxH = (hit.h - lineGap - pad) * 0.5f;
    const f32 ts = ui_.fitScale(title, textW, theme::TEXT_LABEL, lineMaxH);
    const f32 lineH = ui_.textHeight(ts);
    const f32 ty = hit.y + (hit.h - lineH * 2.f - lineGap) * 0.5f;
    ui_.text(fitText(title, textW, ts), tx, ty, ts,
             hudTint(pressed ? theme::Ink
                             : (q->isComplete() ? theme::Success : theme::TextPrimary)));

    char prog[48];
    std::snprintf(prog, sizeof(prog), "%d / %d",
                  (int)q->progress, (int)q->tmpl.requiredCount);
    ui_.text(prog, tx, ty + lineH + lineGap, ts,
             hudTint(pressed ? theme::Ink : theme::TextSecondary));
}

// ============================================================
// Reputation
// ============================================================
void UiSystem::drawReputationScreen(player::Player& player) {
    drawMenuBackdrop(T(StrKey::Rep_Title));

    auto* rep = player.reputation();
    if (!rep) return;

    drawCloseButton([this]() { closeToPrevious(); });

    // Ряды фракций — в области меню, а не от постоянных 80 и 150
    // точек: пять рядов по 56 dp плюс отступы не помещались в
    // высоту 720 и уезжали на пояс и за край.
    const Rect area = layout_.menuArea();
    const auto grid = layout_.cardGrid(area, 1, REP_ROW_H_DP);

    using factions::FactionId;
    FactionId facs[] = {
        FactionId::Villagers, FactionId::Traders, FactionId::Mages,
        FactionId::Bandits,   FactionId::Wildlings,
    };

    auto colorFor = [](factions::ReputationTier t) -> UiColor {
        using factions::ReputationTier;
        switch (t) {
            // Тона — из палитры темы: вражда — цветом опасности,
            // безразличие — вторичным текстом, почёт — акцентом.
            case ReputationTier::Hated:      return theme::Danger;
            case ReputationTier::Hostile:    return theme::Danger;
            case ReputationTier::Unfriendly: return theme::Hp;
            case ReputationTier::Neutral:    return theme::TextSecondary;
            case ReputationTier::Friendly:   return theme::Sp;
            case ReputationTier::Honored:    return theme::Mp;
            case ReputationTier::Exalted:    return theme::Accent;
        }
        return theme::TextPrimary;
    };

    const f32 pad    = layout_.dp(theme::SPACE_L_DP);
    const f32 stroke = layout_.dp(theme::STROKE_DP);

    u32 i = 0;
    for (factions::FactionId f : facs) {
        const Rect r = grid.at(0, i++);
        // Ряд, не поместившийся целиком, не рисуется: фракций пять,
        // и на самом тесном экране видно не все. Лучше четыре
        // целых, чем пятая половиной поверх пояса.
        if (r.y + r.h > area.y + area.h + 0.5f) break;

        i32 v = rep->get(f);
        auto tier = rep->tier(f);

        ui_.rect(r.x, r.y, r.w, r.h, theme::PanelRaised);
        ui_.rectOutline(r.x, r.y, r.w, r.h, stroke, theme::Stroke);

        const f32 tx = r.x + pad;
        f32 ty = r.y + pad;
        ui_.text(factions::factionName(f), tx, ty, theme::TEXT_BODY,
                 theme::TextPrimary);
        ty += ui_.textHeight(theme::TEXT_BODY)
            + layout_.dp(theme::SPACE_S_DP);

        char valueBuf[64];
        std::snprintf(valueBuf, sizeof(valueBuf), "%d  (%s)",
                      v, factions::tierName(tier));
        ui_.text(valueBuf, tx, ty, theme::TEXT_LABEL, colorFor(tier));

        f32 norm = ((f32)v + 1000.f) / 2000.f;
        if (norm < 0.f) norm = 0.f;
        if (norm > 1.f) norm = 1.f;

        const f32 barW = r.w * 0.40f;
        const f32 barH = layout_.dp(theme::SPACE_L_DP);
        const f32 barX = r.x + r.w - pad - barW;
        const f32 barY = r.y + (r.h - barH) * 0.5f;

        ui_.rect(barX - stroke, barY - stroke,
                 barW + stroke * 2.f, barH + stroke * 2.f, theme::Stroke);
        ui_.rect(barX, barY, barW, barH, theme::Ink);
        ui_.rect(barX, barY, barW * norm, barH, colorFor(tier));
    }
}

// ============================================================
// Save / Load
// ============================================================
void UiSystem::drawSaveLoadScreen(player::Player& player) {
    (void)player;
    const char* title = (saveLoadMode == SaveLoadMode::Save)
        ? cfg::tr("SAVE GAME") : cfg::tr("LOAD GAME");
    drawMenuBackdrop(title);

    drawCloseButton([this]() { closeToPrevious(); });

    // Переключатель режима — в строке заголовка, слева от кнопки
    // закрытия.
    //
    // Стоял он по постоянным (40, 74) — то есть ровно на полосах
    // здоровья и маны, которые считаются от плотности экрана и
    // кончаются кто где. Под вкладкой ему тоже не место: единственная
    // кнопка съедала бы целый ряд, а на 1280x720 это ряд карточек.
    {
        const Rect r = layout_.titleAction(MODE_BUTTON_W_DP);
        const char* label = (saveLoadMode == SaveLoadMode::Save)
            ? cfg::tr("MODE: SAVE") : cfg::tr("MODE: LOAD");
        drawButton(r, label, ButtonTone::Normal, true, [this]() {
            saveLoadMode = (saveLoadMode == SaveLoadMode::Save)
                ? SaveLoadMode::Load : SaveLoadMode::Save;
        });
    }

    const u32 P = save::SaveSlotManager::NUM_PROFILES;
    const u32 S = save::SaveSlotManager::NUM_SLOTS;

    // Сетка считается от области под вкладками, а не от постоянных
    // чисел: девять ячеек обязаны быть достижимы на любом экране.
    //
    // Достижимы — не значит «видны разом». На 1280x720 три ряда
    // карточек в полный рост не помещаются, и раньше нижний ряд
    // просто уходил за край экрана: три сохранения из девяти
    // достать было нельзя. Теперь ряды прокручиваются, а ряд, не
    // поместившийся целиком, не рисуется и не ловит касаний.
    const Rect area = layout_.menuArea();
    const auto grid = layout_.cardGrid(area, S, ui::HudLayout::SAVE_CARD_H_DP);
    const f32 pad = layout_.dp(theme::SPACE_M_DP);
    const f32 line = ui_.textHeight(theme::TEXT_LABEL)
                   + layout_.dp(theme::SPACE_XS_DP);

    // Окно — вся область: карточки на краю режутся, а не пропадают.
    saveScroll.setContentHeight((f32)P * grid.rowStride() - grid.gap, area.h);
    feedScrollDrag(saveScroll, area);

    ui_.setClip(area);
    for (u32 p = 0; p < P; ++p) {
        for (u32 s = 0; s < S; ++s) {
            const auto& meta = slotMeta[p][s];
            Rect cell = grid.at(s, p);
            cell.y -= saveScroll.offset;
            if (cell.y + cell.h <= area.y) continue;
            if (cell.y >= area.y + area.h) continue;

            int idx = ui_.pushInteractiveRect(cell, [this, p, s]() {
                if (saveLoadMode == SaveLoadMode::Save) {
                    if (onSaveRequested) onSaveRequested(p, s);
                } else {
                    if (onLoadRequested) onLoadRequested(p, s);
                }
            });

            // Карточка — как любая плашка интерфейса: занятая поднята,
            // пустая — утоплена. Зелёные и красные карточки были
            // единственными такими в игре.
            bool pressed = ui_.isInteractivePressed(idx);
            const UiColor bg = pressed ? theme::Accent
                             : (meta.exists ? theme::PanelRaised : theme::Panel);
            ui_.rect(cell.x, cell.y, cell.w, cell.h, bg);
            ui_.rectOutline(cell.x, cell.y, cell.w, cell.h,
                            layout_.dp(theme::STROKE_DP),
                            pressed ? theme::AccentPressed : theme::Stroke);
            const UiColor primary   = pressed ? theme::Ink : theme::TextPrimary;
            const UiColor secondary = pressed ? theme::Ink : theme::TextSecondary;

            const f32 tx = cell.x + pad;
            f32 y = cell.y + pad;

            char hdr[48];
            std::snprintf(hdr, sizeof(hdr), cfg::tr("P%u  S%u"), p + 1, s + 1);
            ui_.text(hdr, tx, y, theme::TEXT_LABEL, secondary);
            y += line;

            if (meta.exists) {
                ui_.text(meta.worldName, tx, y, theme::TEXT_LABEL, primary);
                y += line;

                // Время — часами и минутами, как в паузе: семь тысяч
                // секунд не читаются как «два часа».
                char tbuf[32], buf[64];
                formatPlaytime(meta.playtimeSec, tbuf, sizeof(tbuf));
                std::snprintf(buf, sizeof(buf), cfg::tr("Lv %u  |  %s"),
                              meta.playerLevel, tbuf);
                ui_.text(buf, tx, y, theme::TEXT_CAPTION, secondary);
                y += line;

                time_t ts = (time_t)(meta.timestampMs / 1000ULL);
                struct tm* tmv = std::localtime(&ts);
                if (tmv) {
                    char dateBuf[64];
                    std::snprintf(dateBuf, sizeof(dateBuf),
                                  "%02d %s %04d  %02d:%02d",
                                  tmv->tm_mday,
                                  cfg::tr(gMonthNames[tmv->tm_mon % 12]),
                                  tmv->tm_year + 1900,
                                  tmv->tm_hour, tmv->tm_min);
                    ui_.text(dateBuf, tx, y, theme::TEXT_CAPTION, secondary);
                }

                // Кнопка удаления — цель касания обычного размера, а
                // не 36 точек, и прижата к правому нижнему углу
                // ячейки.
                const f32 delW = layout_.dp(theme::TOUCH_PRIMARY_DP);
                const f32 delH = layout_.dp(theme::TOUCH_MIN_DP);
                Rect del{ cell.x + cell.w - delW - pad,
                          cell.y + cell.h - delH - pad, delW, delH };
                // Удаление — с вопросом: сохранение не вернуть.
                drawButton(del, cfg::tr("DEL"), ButtonTone::Normal, true, [this, p, s]() {
                    askConfirm(T(StrKey::World_DeleteAsk), T(StrKey::Delete), [this, p, s]() {
                        if (onDeleteRequested) onDeleteRequested(p, s);
                    });
                });
            } else {
                ui_.text(cfg::tr("Empty"), tx, y, theme::TEXT_BODY,
                         pressed ? theme::Ink : theme::TextDisabled);
            }
        }
    }
    ui_.clearClip();
}

namespace {

/// Кнопка с подписью. Одна на весь раздел: три разных вида кнопок на
/// одном экране читаются как три разных по важности действия.
struct BtnStyle {
    UiColor fill, fillPressed, stroke;
};

const BtnStyle BTN_NORMAL { theme::PanelRaised, theme::Accent, theme::Stroke };
const BtnStyle BTN_PRIMARY{ theme::Accent, theme::AccentPressed, theme::Accent };
const BtnStyle BTN_DANGER { theme::Danger, theme::AccentPressed, theme::Danger };
/// Тихая: выход из главного меню. Нужен, но не главный.
const BtnStyle BTN_QUIET  { theme::Panel, theme::Accent, theme::Stroke };

} // namespace

// ============================================================
// Главное меню
// ============================================================
//
// Игра начиналась сразу в мире, а миры выбирались из паузы — то есть
// изнутри другого мира. Теперь с меню игра начинается и в него же
// выходят из паузы. Своей сцены у меню нет: фоном идёт тот же мир
// тем же рендером (main.cpp, updateMainMenu), и интерфейс занимает
// только левую полосу — справа виден сам мир.

MainMenuLayout UiSystem::mainMenuLayout() const {
    MainMenuLayout L;
    const f32 W = (f32)screenW_, H = (f32)screenH_;
    const f32 pad = layout_.dp(theme::SPACE_XL_DP);
    const f32 gap = layout_.dp(theme::SPACE_M_DP);
    const f32 x = layout_.left() + pad;
    const f32 btnW = std::max(0.f, std::min(layout_.dp(MAIN_MENU_BUTTON_W_DP),
                                            W - x - pad));
    L.panel = { 0.f, 0.f, std::min(W, x + btnW + pad), H };

    const f32 titleH = ui_.textHeight(MAIN_MENU_TITLE_SCALE);
    L.title = { x, layout_.top() + pad, btnW, titleH };

    const f32 capH = ui_.textHeight(theme::TEXT_CAPTION)
                   + layout_.dp(theme::SPACE_S_DP);
    const f32 top = L.title.y + titleH + pad;
    const f32 avail = layout_.bottom() - pad - top;
    const u32 N = MainMenuLayout::BUTTONS;

    // Столбцом, пока влезает хотя бы с рядами на палец. Иначе — на
    // низком экране, 640x360 — главная кнопка остаётся во всю ширину,
    // а остальные встают под ней парами: рядов три вместо пяти, и
    // «выход» не уезжает за нижний край.
    const f32 minH = layout_.minCellH();
    const bool pairs = minH * (f32)N + gap * (f32)(N - 1) + capH > avail;
    const u32 rows = pairs ? 1u + (N - 1u + 1u) / 2u : N;

    // Ряд обычной высоты, пока влезает; на низком экране — ниже, но
    // не мельче цели касания.
    f32 rowH = layout_.dp(theme::TOUCH_REGULAR_DP);
    const f32 need = rowH * (f32)rows + gap * (f32)(rows - 1) + capH;
    if (need > avail) {
        rowH = std::max(minH, (avail - capH - gap * (f32)(rows - 1)) / (f32)rows);
    }
    const f32 blockH = rowH * (f32)rows + gap * (f32)(rows - 1) + capH;

    // Кнопки — посередине оставшейся высоты: сверху название, снизу
    // пусто, и столбец, прижатый к названию, оставлял бы низ голым.
    f32 y = top + std::max(0.f, (avail - blockH) * 0.5f);
    L.buttons[0] = { x, y, btnW, rowH };
    y += rowH + gap;
    L.caption = { x, y - gap + layout_.dp(theme::SPACE_XS_DP), btnW, capH };
    y += capH;
    const f32 half = (btnW - gap) * 0.5f;
    for (u32 i = 1; i < N; ++i) {
        if (pairs) {
            const u32 k = i - 1;
            L.buttons[i] = { x + (f32)(k % 2) * (half + gap),
                             y + (f32)(k / 2) * (rowH + gap), half, rowH };
        } else {
            L.buttons[i] = { x, y, btnW, rowH };
            y += rowH + gap;
        }
    }
    return L;
}

void UiSystem::drawMainMenu() {
    const MainMenuLayout L = mainMenuLayout();
    const f32 H = (f32)screenH_;

    // ---- Полоса слева: темнее к краю, прозрачнее к миру ----
    //
    // Затемнение во весь экран, как у остальных меню, спрятало бы
    // единственное, ради чего у меню живой фон. Поэтому тёмная только
    // полоса под кнопками, а к миру она гаснет ступенями — ровно
    // ступенями, как и всё в этом мире.
    ui_.rect(L.panel.x, L.panel.y, L.panel.w, L.panel.h,
             withAlpha(theme::Ink, MAIN_MENU_PANEL_ALPHA));
    {
        const f32 fadeW = layout_.dp(MAIN_MENU_FADE_DP);
        constexpr u32 STEPS = 6;
        const f32 stepW = fadeW / (f32)STEPS;
        for (u32 i = 0; i < STEPS; ++i) {
            const f32 k = 1.f - (f32)(i + 1) / (f32)(STEPS + 1);
            ui_.rect(L.panel.x + L.panel.w + stepW * (f32)i, 0.f, stepW, H,
                     withAlpha(theme::Ink,
                               (u8)((f32)MAIN_MENU_PANEL_ALPHA * k)));
        }
    }

    // ---- Название: тем же пиксельным шрифтом, со ступенькой тени ----
    {
        const char* title = T(StrKey::Menu_GameTitle);
        const f32 off = std::max(2.f, layout_.dp(2.f));
        ui_.text(title, L.title.x + off, L.title.y + off,
                 MAIN_MENU_TITLE_SCALE, withAlpha(theme::Accent, 160));
        ui_.text(title, L.title.x, L.title.y,
                 MAIN_MENU_TITLE_SCALE, theme::TextPrimary);
        const f32 barH = std::max(2.f, layout_.dp(3.f));
        const f32 barW = std::min(L.title.w,
                                  ui_.textWidth(title, MAIN_MENU_TITLE_SCALE));
        ui_.rect(L.title.x, L.title.y + L.title.h + layout_.dp(theme::SPACE_S_DP),
                 barW * 0.35f, barH, theme::Accent);
    }

    // Продолжить есть что, если мир в памяти лежит в каком-то слоте.
    // Иначе это свежий мир, в котором ещё не играли: «играть».
    bool saved = false;
    for (const auto& row : slotMeta)
        for (const auto& m : row)
            if (m.exists && m.seed == currentWorldSeed) saved = true;

    struct Item { StrKey label; const BtnStyle* style; std::function<void()> act; };
    const Item items[MainMenuLayout::BUTTONS] = {
        { saved ? StrKey::Menu_Continue : StrKey::Menu_Play, &BTN_PRIMARY,
          [this]() { if (onContinue) onContinue(); } },
        { StrKey::Menu_Worlds,   &BTN_NORMAL, [this]() { openScreen(Screen::Worlds); } },
        // Ролик строит движок, увидев открытый экран: интерфейсу
        // достаточно его открыть (см. main.cpp, updatePresentation).
        { StrKey::Menu_Presentation, &BTN_NORMAL,
          [this]() {
              presentation = PresentationView{};
              presentationPicker = false;
              openScreen(Screen::Presentation);
          } },
        { StrKey::Menu_Settings, &BTN_NORMAL, [this]() { openScreen(Screen::Settings); } },
        { StrKey::Menu_Quit,     &BTN_QUIET,  [this]() { askQuit(); } },
    };

    for (u32 i = 0; i < MainMenuLayout::BUTTONS; ++i) {
        const Rect r = L.buttons[i];
        const BtnStyle& st = *items[i].style;
        const int idx = ui_.pushInteractiveRect(r, items[i].act);
        const bool pressed = ui_.isInteractivePressed(idx);
        ui_.rect(r.x, r.y, r.w, r.h, pressed ? st.fillPressed : st.fill);
        ui_.rectOutline(r.x, r.y, r.w, r.h,
                        layout_.dp(i == 0 ? theme::STROKE_SELECTED_DP
                                          : theme::STROKE_DP),
                        st.stroke);
        const char* lbl = T(items[i].label);
        // На низком экране кнопки стоят парами, вдвое уже: подпись
        // мельчает, но в кнопку помещается.
        const f32 ls = ui_.fitScale(lbl, r.w - layout_.dp(theme::SPACE_S_DP) * 2.f,
                                    theme::TEXT_BODY);
        const f32 tw = ui_.textWidth(lbl, ls);
        const UiColor fg = pressed || &st == &BTN_PRIMARY ? theme::Ink
                         : (&st == &BTN_QUIET ? theme::TextSecondary
                                              : theme::TextPrimary);
        ui_.text(lbl, r.x + (r.w - tw) * 0.5f,
                 r.y + (r.h - ui_.textHeight(ls)) * 0.5f,
                 ls, fg);
    }

    // Что продолжится — названием мира.
    if (!currentWorldName.empty()) {
        const Rect c = L.caption;
        const f32 tw = ui_.textWidth(currentWorldName, theme::TEXT_CAPTION);
        ui_.text(currentWorldName, c.x + (c.w - tw) * 0.5f, c.y,
                 theme::TEXT_CAPTION, theme::TextSecondary);
    }
}

// ============================================================
// Презентация
// ============================================================
//
// Экран — рамка вокруг ролика, а не меню: мир ролика и есть то, что
// показывают. Поэтому всё прижато к краям и сделано кинополосами:
// сверху номер кадра и кнопки, снизу ход ролика, над ним — заголовок и
// рассказ. Начало и конец ролика — заголовком посередине, крупно.

PresentationLayout UiSystem::presentationLayout() const {
    PresentationLayout L;
    const f32 W = (f32)screenW_, H = (f32)screenH_;
    const f32 pad = layout_.dp(theme::SPACE_L_DP);
    const f32 gap = layout_.dp(theme::SPACE_S_DP);
    const f32 btn = layout_.dp(theme::TOUCH_MIN_DP);

    // Верх: ряд кнопок под вырезом экрана.
    const f32 rowY = layout_.top() + gap;
    L.barTop = { 0.f, 0.f, W, rowY + btn + gap };
    L.close  = { layout_.right() - pad - btn, rowY, btn, btn };
    const f32 nextW = std::max(btn * 2.f,
                               ui_.textWidth(T(StrKey::Present_Next), theme::TEXT_BODY)
                               + layout_.dp(theme::SPACE_XL_DP) * 2.f);
    L.next    = { L.close.x - gap - nextW, rowY, nextW, btn };
    const f32 stagesW = std::max(btn * 2.f,
                                 ui_.textWidth(T(StrKey::Present_Stages), theme::TEXT_BODY)
                                 + layout_.dp(theme::SPACE_XL_DP) * 2.f);
    L.stages  = { L.next.x - gap - stagesW, rowY, stagesW, btn };
    L.chapter = { layout_.left() + pad, rowY, std::max(0.f, L.stages.x - gap - layout_.left() - pad), btn };

    // Низ: тонкая полоса хода в своей кинополосе.
    const f32 progH = std::max(2.f, layout_.dp(4.f));
    const f32 barH  = (H - layout_.bottom()) + pad * 2.f + progH;
    L.barBottom = { 0.f, H - barH, W, barH };
    L.progress  = { layout_.left() + pad, L.barBottom.y + pad,
                    std::max(0.f, layout_.right() - layout_.left() - pad * 2.f), progH };

    // Рассказ — слева над нижней полосой: широкая строка читается
    // хуже, поэтому не шире 720 dp и не больше двух третей экрана.
    const f32 textW = std::min(layout_.dp(720.f), (layout_.right() - layout_.left()) * 0.66f);
    const f32 textTop = L.barTop.y + L.barTop.h + pad;
    const f32 textBottom = L.barBottom.y - pad;
    L.text = { layout_.left() + pad, textTop, textW, std::max(0.f, textBottom - textTop) };

    // Заголовок посередине — между полосами, во всю ширину с полями.
    L.headline = { layout_.left() + pad, textTop,
                   std::max(0.f, layout_.right() - layout_.left() - pad * 2.f),
                   std::max(0.f, textBottom - textTop) };

    // ---- Выбор этапа: сетка кнопок посередине ----
    //
    // Столбцов — сколько нужно, чтобы сетка встала между полосами:
    // четыре на обычном экране, шесть и двенадцать — на низком. Ряд
    // не ниже цели касания.
    const u32 n = std::min<u32>(presentation.markCount, PresentationLayout::MAX_STAGES);
    L.stageCount = n;
    if (n > 0) {
        const f32 availW = std::min(layout_.dp(760.f), L.headline.w);
        const f32 availH = L.headline.h;
        u32 cols = 4;
        for (const u32 c : { 4u, 6u, 12u }) {
            cols = std::min(c, n);
            const u32 rows = (n + cols - 1) / cols;
            if ((f32)rows * btn + (f32)(rows - 1) * gap + pad * 2.f <= availH) break;
        }
        const u32 rows = (n + cols - 1) / cols;
        const f32 panelH = (f32)rows * btn + (f32)(rows - 1) * gap + pad * 2.f;
        L.stagePanel = { layout_.left() + (layout_.right() - layout_.left() - availW) * 0.5f,
                         L.headline.y + std::max(0.f, (availH - panelH) * 0.5f),
                         availW, panelH };
        const f32 cellW = (availW - pad * 2.f - gap * (f32)(cols - 1)) / (f32)cols;
        for (u32 i = 0; i < n; ++i)
            L.stageCells[i] = { L.stagePanel.x + pad + (f32)(i % cols) * (cellW + gap),
                                L.stagePanel.y + pad + (f32)(i / cols) * (btn + gap),
                                cellW, btn };
    }
    return L;
}

void UiSystem::drawPresentation() {
    const PresentationLayout L = presentationLayout();
    const PresentationView& v = presentation;
    const f32 W = (f32)screenW_, H = (f32)screenH_;
    const f32 pad = layout_.dp(theme::SPACE_L_DP);

    // Выйти можно всегда — и пока мир строится тоже.
    auto closeButton = [&]() {
        const Rect r = L.close;
        const int idx = ui_.pushInteractiveRect(r, [this]() {
            audio::events().uiBack();
            closeToPrevious();
        });
        const bool pressed = ui_.isInteractivePressed(idx);
        ui_.rect(r.x, r.y, r.w, r.h, pressed ? theme::Danger : withAlpha(theme::PanelRaised, 220));
        ui_.rectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::STROKE_DP),
                        pressed ? theme::Danger : theme::Stroke);
        const f32 xs = theme::TEXT_BODY;
        const f32 tw = ui_.textWidth("X", xs) - ui_.glyphPx(xs);
        ui_.text("X", r.x + (r.w - tw) * 0.5f, r.y + (r.h - ui_.textHeight(xs)) * 0.5f,
                 xs, theme::TextPrimary);
    };

    // ---- Мир ещё строится ----
    //
    // Мир ролика нарастает чанк за чанком, и смотреть на это незачем:
    // экран закрыт, пока не построено то, что видно в первом кадре.
    if (v.loading) {
        ui_.rect(0.f, 0.f, W, H, theme::Ink);
        const char* title = T(StrKey::Menu_GameTitle);
        const f32 ts = ui_.fitScale(title, W - pad * 2.f, MAIN_MENU_TITLE_SCALE);
        const f32 tw = ui_.textWidth(title, ts);
        const f32 th = ui_.textHeight(ts);
        const f32 barW = std::min(W - pad * 2.f, layout_.dp(420.f));
        const f32 barH = layout_.dp(theme::SPACE_S_DP);
        const f32 lblH = ui_.textHeight(theme::TEXT_LABEL);
        const f32 blockH = th + pad * 2.f + lblH + layout_.dp(theme::SPACE_S_DP) + barH;
        const f32 y0 = (H - blockH) * 0.5f;
        ui_.text(title, (W - tw) * 0.5f, y0, ts, theme::TextPrimary);

        const char* lbl = T(StrKey::Present_Loading);
        const f32 lw = ui_.textWidth(lbl, theme::TEXT_LABEL);
        const f32 ly = y0 + th + pad * 2.f;
        ui_.text(lbl, (W - lw) * 0.5f, ly, theme::TEXT_LABEL, theme::TextSecondary);

        const f32 p = std::clamp(v.loadProgress, 0.f, 1.f);
        const f32 bx = (W - barW) * 0.5f;
        const f32 by = ly + lblH + layout_.dp(theme::SPACE_S_DP);
        ui_.rect(bx, by, barW, barH, theme::Panel);
        if (p > 0.f) ui_.rect(bx, by, barW * p, barH, theme::Accent);
        closeButton();
        return;
    }

    // ---- Кинополосы ----
    ui_.rect(L.barTop.x, L.barTop.y, L.barTop.w, L.barTop.h, withAlpha(theme::Ink, 200));
    ui_.rect(L.barBottom.x, L.barBottom.y, L.barBottom.w, L.barBottom.h,
             withAlpha(theme::Ink, 200));

    // Номер кадра.
    {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%u / %u", (unsigned)(v.shot + 1),
                      (unsigned)std::max(1u, v.shots));
        const Rect c = L.chapter;
        ui_.text(buf, c.x, c.y + (c.h - ui_.textHeight(theme::TEXT_LABEL)) * 0.5f,
                 theme::TEXT_LABEL, theme::TextSecondary);
    }

    // Кнопки строки: «этапы» и «далее» — одна отрисовка на обе.
    auto barButton = [&](Rect r, StrKey label, bool lit, std::function<void()> onTap) {
        const int idx = ui_.pushInteractiveRect(r, [tap = std::move(onTap)]() {
            audio::events().uiClick();
            tap();
        });
        const bool pressed = ui_.isInteractivePressed(idx);
        ui_.rect(r.x, r.y, r.w, r.h, pressed ? theme::AccentPressed
                                   : (lit ? theme::Accent : withAlpha(theme::PanelRaised, 220)));
        ui_.rectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::STROKE_DP),
                        pressed || lit ? theme::Accent : theme::Stroke);
        const char* lbl = T(label);
        const f32 ls = ui_.fitScale(lbl, r.w - layout_.dp(theme::SPACE_S_DP) * 2.f, theme::TEXT_BODY);
        const f32 lw = ui_.textWidth(lbl, ls);
        ui_.text(lbl, r.x + (r.w - lw) * 0.5f, r.y + (r.h - ui_.textHeight(ls)) * 0.5f,
                 ls, pressed || lit ? theme::Ink : theme::TextPrimary);
    };
    barButton(L.stages, StrKey::Present_Stages, presentationPicker,
              [this]() { presentationPicker = !presentationPicker; });
    barButton(L.next, StrKey::Present_Next, false, [this]() {
        presentationPicker = false;
        if (onPresentationNext) onPresentationNext();
    });
    closeButton();

    // Ход ролика: полоса с отметками начала кадров.
    {
        const Rect r = L.progress;
        ui_.rect(r.x, r.y, r.w, r.h, withAlpha(theme::Stroke, 200));
        ui_.rect(r.x, r.y, r.w * std::clamp(v.progress, 0.f, 1.f), r.h, theme::Accent);
        const f32 mw = std::max(2.f, layout_.dp(2.f));
        for (u32 i = 0; i < v.markCount && i < PresentationView::MAX_MARKS; ++i) {
            const f32 x = r.x + r.w * std::clamp(v.marks[i], 0.f, 1.f);
            ui_.rect(x - mw * 0.5f, r.y - mw, mw, r.h + mw * 2.f, theme::Ink);
        }
    }

    // ---- Выбор этапа ----
    //
    // Поверх ролика, между полосами: мимо панели — закрыть, по кнопке
    // — перейти к этапу. Ролик под сеткой идёт дальше; рассказ на это
    // время прячется — сетка и есть то, что сейчас читают.
    if (presentationPicker && L.stageCount > 0) {
        const f32 midY = L.barTop.y + L.barTop.h;
        const f32 midH = std::max(0.f, L.barBottom.y - midY);
        ui_.pushInteractiveRect({ 0.f, midY, W, midH }, [this]() { presentationPicker = false; });
        ui_.rect(0.f, midY, W, midH, withAlpha(theme::Ink, 150));
        const Rect pn = L.stagePanel;
        ui_.pushInteractiveRect(pn, []() {});   // касание по самой панели не закрывает её
        ui_.rect(pn.x, pn.y, pn.w, pn.h, withAlpha(theme::Panel, 235));
        ui_.rectOutline(pn.x, pn.y, pn.w, pn.h, layout_.dp(theme::STROKE_DP), theme::Stroke);
        for (u32 i = 0; i < L.stageCount; ++i) {
            const Rect r = L.stageCells[i];
            const bool current = i == v.shot;
            const int idx = ui_.pushInteractiveRect(r, [this, i]() {
                audio::events().uiClick();
                presentationPicker = false;
                if (onPresentationGoto) onPresentationGoto(i);
            });
            const bool pressed = ui_.isInteractivePressed(idx);
            ui_.rect(r.x, r.y, r.w, r.h, pressed ? theme::AccentPressed
                                       : (current ? theme::Accent : theme::PanelRaised));
            ui_.rectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::STROKE_DP),
                            current || pressed ? theme::Accent : theme::Stroke);
            const char* tag = v.tags[i] ? config::tr(v.tags[i]) : "";
            const f32 ls = ui_.fitScale(tag, r.w - layout_.dp(theme::SPACE_S_DP) * 2.f,
                                        theme::TEXT_LABEL, r.h);
            const f32 lw = ui_.textWidth(tag, ls);
            ui_.text(tag, r.x + (r.w - lw) * 0.5f, r.y + (r.h - ui_.textHeight(ls)) * 0.5f,
                     ls, current || pressed ? theme::Ink : theme::TextPrimary);
        }
        return;
    }

    // ---- Заголовок и рассказ ----
    const f32 a = std::clamp(v.textAlpha, 0.f, 1.f);
    if (a <= 0.01f || !v.title) return;
    const u8 alpha = (u8)(a * 255.f + 0.5f);
    const char* title = config::tr(v.title);
    const char* body  = v.body ? config::tr(v.body) : "";

    if (v.headline) {
        // Посередине: название игры, под ним — заголовок кадра и
        // рассказ. Строки — по центру, каждая своя.
        const Rect h = L.headline;
        const char* game = T(StrKey::Menu_GameTitle);
        const f32 gs = ui_.fitScale(game, h.w, MAIN_MENU_TITLE_SCALE);
        const f32 ts = ui_.fitScale(title, h.w, theme::TEXT_DISPLAY);
        const f32 bodyW = std::min(h.w, layout_.dp(760.f));
        const auto lines = ui_.wrappedLines(body, bodyW, theme::TEXT_BODY);
        const f32 step = ui_.lineStep(theme::TEXT_BODY);
        const f32 gap = layout_.dp(theme::SPACE_M_DP);
        const f32 blockH = ui_.textHeight(gs) + gap * 2.f + ui_.textHeight(ts) + gap
                         + step * (f32)lines.size();
        f32 y = h.y + std::max(0.f, (h.h - blockH) * 0.5f);
        const f32 cx = h.x + h.w * 0.5f;
        const f32 off = std::max(2.f, layout_.dp(2.f));
        ui_.text(game, cx - ui_.textWidth(game, gs) * 0.5f + off, y + off, gs,
                 withAlpha(theme::Accent, (u8)(alpha * 0.6f)));
        ui_.text(game, cx - ui_.textWidth(game, gs) * 0.5f, y, gs,
                 withAlpha(theme::TextPrimary, alpha));
        y += ui_.textHeight(gs) + gap * 2.f;
        ui_.text(title, cx - ui_.textWidth(title, ts) * 0.5f, y, ts,
                 withAlpha(theme::Accent, alpha));
        y += ui_.textHeight(ts) + gap;
        for (const std::string& line : lines) {
            ui_.text(line, cx - ui_.textWidth(line, theme::TEXT_BODY) * 0.5f, y,
                     theme::TEXT_BODY, withAlpha(theme::TextPrimary, alpha));
            y += step;
        }
        return;
    }

    // Слева над нижней полосой: подложка, акцентная черта, заголовок,
    // рассказ. Подложка — под текст, а не во всю высоту места.
    const Rect t = L.text;
    const f32 in = layout_.dp(theme::SPACE_M_DP);
    const f32 accentW = std::max(3.f, layout_.dp(4.f));
    const f32 innerW = std::max(0.f, t.w - in * 2.f - accentW);
    const f32 ts = ui_.fitScale(title, innerW, theme::TEXT_TITLE);
    const f32 bodyH = ui_.wrappedHeight(body, innerW, theme::TEXT_BODY);
    const f32 gap = layout_.dp(theme::SPACE_S_DP);
    const f32 boxH = std::min(t.h, in * 2.f + ui_.textHeight(ts) + gap + bodyH);
    const f32 boxY = t.y + t.h - boxH;
    ui_.rect(t.x, boxY, t.w, boxH, withAlpha(theme::Ink, (u8)(170.f * a)));
    ui_.rect(t.x, boxY, accentW, boxH, withAlpha(theme::Accent, alpha));
    const f32 tx = t.x + accentW + in;
    ui_.text(title, tx, boxY + in, ts, withAlpha(theme::Accent, alpha));
    ui_.textWrapped(body, tx, boxY + in + ui_.textHeight(ts) + gap, innerW,
                    theme::TEXT_BODY, withAlpha(theme::TextPrimary, alpha));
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

void UiSystem::drawWorldsScreen() {
    drawMenuBackdrop(T(StrKey::World_Title));
    drawCloseButton([this]() { closeToPrevious(); });

    auto textButton = [&](Rect r, const char* label, const BtnStyle& st,
                          f32 size, std::function<void()> onClick)
    {
        const int idx = ui_.pushInteractiveRect(r, std::move(onClick));
        const bool pressed = ui_.isInteractivePressed(idx);
        ui_.rect(r.x, r.y, r.w, r.h, pressed ? st.fillPressed : st.fill);
        ui_.rectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::STROKE_DP),
                        st.stroke);
        // Подпись — не крупнее, чем встаёт в кнопку с полями.
        const f32 fs = ui_.fitScale(label, r.w - layout_.dp(theme::SPACE_S_DP) * 2.f,
                                    size, r.h - layout_.dp(theme::SPACE_XS_DP) * 2.f);
        const f32 tw = ui_.textWidth(label, fs);
        ui_.text(label, r.x + (r.w - tw) * 0.5f,
                 r.y + (r.h - ui_.textHeight(fs)) * 0.5f, fs,
                 pressed || &st == &BTN_PRIMARY ? theme::Ink : theme::TextPrimary);
    };

    // ---- Новый мир — в строке заголовка ----
    //
    // Он занимал целый ряд во всю ширину, то есть четверть экрана, а
    // карточкам с превью нужна именно высота.
    textButton(worldsNewButton(), T(StrKey::World_New),
               BTN_PRIMARY, theme::TEXT_BODY, [this]() { openNewWorld(); });

    constexpr u32 COLS = 3;
    const u32 P = save::SaveSlotManager::NUM_PROFILES;
    const u32 S = save::SaveSlotManager::NUM_SLOTS;

    const f32 pad = layout_.dp(theme::SPACE_S_DP);
    const f32 lineGap = layout_.dp(theme::SPACE_XS_DP);
    // Строки карточки — подписью, если название и три строки под ним
    // встают над кнопками; на тесном экране — ступенью мельче.
    f32 small = theme::TEXT_LABEL;
    {
        const Rect c0 = layout_.menuCell(0, 0, COLS, P);
        const f32 room = c0.h - pad * 3.f - layout_.dp(theme::TOUCH_MIN_DP) * 0.7f;
        const f32 need = ui_.textHeight(theme::TEXT_LABEL)
                       + (ui_.textHeight(small) + lineGap) * 3.f;
        if (need > room) small = theme::TEXT_CAPTION;
    }

    for (u32 p = 0; p < P; ++p) {
        for (u32 s = 0; s < S; ++s) {
            const Rect cell = layout_.menuCell(s, p, COLS, P);
            const auto& meta = slotMeta[p][s];
            const PreviewCell& pv = worldPreview[p][s];

            const bool current = meta.exists && meta.seed == currentWorldSeed;

            // Ссылку на meta в обработчик не кладём: он переживает
            // кадр, а список слотов между кадрами перечитывается.
            const bool exists = meta.exists;
            const int idx = ui_.pushInteractiveRect(cell, [this, p, s, exists]() {
                if (exists && onLoadRequested) onLoadRequested(p, s);
            });
            const bool pressed = ui_.isInteractivePressed(idx) && exists;

            ui_.rect(cell.x, cell.y, cell.w, cell.h,
                     pressed ? theme::Accent
                             : (meta.exists ? theme::PanelRaised : theme::Panel));
            ui_.rectOutline(cell.x, cell.y, cell.w, cell.h,
                            layout_.dp(current ? theme::STROKE_SELECTED_DP
                                               : theme::STROKE_DP),
                            current ? theme::Accent : theme::Stroke);

            // ---- Превью: слева, во всю высоту карточки ----
            //
            // Окно одной формы у всех карточек — ряд читается ровным,
            // а снимок вписывается в окно с сохранением пропорций.
            Rect box{ cell.x + pad, cell.y + pad, 0.f, cell.h - pad * 2.f };
            if (meta.exists) {
                box.w = std::min(box.h * WORLD_PREVIEW_ASPECT, cell.w * 0.48f);
                ui_.rect(box.x, box.y, box.w, box.h,
                         rgba(PreviewAtlas::BG_R, PreviewAtlas::BG_G,
                              PreviewAtlas::BG_B, 255));
                if (pv.has && ui_.hasImage(ImageSlot::WorldPreviews)) {
                    const f32 sc = std::min(box.w / pv.aspect, box.h);
                    const f32 iw = sc * pv.aspect, ih = sc;
                    ui_.imageQuad(ImageSlot::WorldPreviews,
                                  box.x + (box.w - iw) * 0.5f,
                                  box.y + (box.h - ih) * 0.5f, iw, ih,
                                  COL_WHITE, pv.u0, pv.v0, pv.u1, pv.v1);
                }
                ui_.rectOutline(box.x, box.y, box.w, box.h,
                                layout_.dp(theme::STROKE_DP), theme::Stroke);
            }

            // ---- Текст и кнопки: справа от превью ----
            const f32 tx = meta.exists ? box.x + box.w + pad : cell.x + pad;
            const f32 tw = cell.x + cell.w - pad - tx;
            const f32 btnH = layout_.dp(theme::TOUCH_MIN_DP) * 0.7f;
            const f32 btnW = (tw - pad) * 0.5f;
            const Rect bLeft { tx, cell.y + cell.h - pad - btnH, btnW, btnH };
            const Rect bRight{ tx + btnW + pad, bLeft.y, btnW, btnH };

            f32 ty = cell.y + pad;
            if (!meta.exists) {
                ui_.text(T(StrKey::World_Empty), tx, ty, small,
                         theme::TextDisabled);
                // В пустой мир можно ПРИНЕСТИ файл — это единственное,
                // что с пустой ячейкой вообще можно сделать.
                textButton(bRight, T(StrKey::World_Import), BTN_NORMAL, theme::TEXT_BODY,
                           [this, p, s]() {
                               if (onImportRequested) onImportRequested(p, s);
                           });
                continue;
            }

            ui_.text(fitText(meta.worldName, tw, theme::TEXT_LABEL), tx, ty,
                     theme::TEXT_LABEL, pressed ? theme::Ink : theme::TextPrimary);
            ty += ui_.textHeight(theme::TEXT_LABEL) + lineGap;

            char buf[96];
            std::snprintf(buf, sizeof(buf), "%s %llu", T(StrKey::World_Seed),
                          (unsigned long long)meta.seed);
            ui_.text(fitText(buf, tw, small), tx, ty, small, theme::TextSecondary);
            ty += ui_.textHeight(small) + lineGap;

            std::snprintf(buf, sizeof(buf), "%s %u   %u:%02u",
                          T(StrKey::Hud_Level), meta.playerLevel,
                          meta.playtimeSec / 3600u,
                          (meta.playtimeSec / 60u) % 60u);
            ui_.text(fitText(buf, tw, small), tx, ty, small, theme::TextSecondary);
            ty += ui_.textHeight(small) + lineGap;

            if (current && ty + ui_.textHeight(small) <= bLeft.y)
                ui_.text(T(StrKey::World_Current), tx, ty, small, theme::Accent);

            textButton(bLeft, T(StrKey::World_Export), BTN_NORMAL, theme::TEXT_BODY,
                       [this, p, s]() {
                           if (onExportRequested) onExportRequested(p, s);
                       });
            // Удаление спрашивает: мир, которого не вернуть, не
            // удаляют одним касанием по тесной кнопке.
            textButton(bRight, T(StrKey::Delete), BTN_DANGER, theme::TEXT_BODY,
                       [this, p, s]() {
                           askConfirm(T(StrKey::World_DeleteAsk),
                                      T(StrKey::Delete), [this, p, s]() {
                                          if (onDeleteRequested)
                                              onDeleteRequested(p, s);
                                      });
                       });
        }
    }
}

NewWorldLayout UiSystem::newWorldLayout() const {
    NewWorldLayout out;
    const Rect area = layout_.menuArea();
    const f32 gap = layout_.dp(theme::SPACE_M_DP);
    const f32 rowH = layout_.dp(theme::TOUCH_REGULAR_DP);

    // Всё в один ряд, а не столбиком. Столбиком поля с кнопкой
    // занимали столько, что клавиатуре оставалось меньше высоты
    // одной клавиши: она вылезала за экран и накрывала «создать»,
    // и нажать его было нельзя вовсе.
    const f32 w = area.w - gap * 3.f;
    const f32 nameW   = w * 0.34f;
    const f32 seedW   = w * 0.34f;
    const f32 randW   = w * 0.14f;
    const f32 createW = w - nameW - seedW - randW;

    out.name   = { area.x, area.y, nameW, rowH };
    out.seed   = { out.name.x + nameW + gap, area.y, seedW, rowH };
    out.random = { out.seed.x + seedW + gap, area.y, randW, rowH };
    out.create = { out.random.x + randW + gap, area.y, createW, rowH };

    // Клавиатуре — вся оставшаяся высота и вся ширина: ряд из
    // одиннадцати клавиш узок и в полную ширину экрана.
    const f32 kbTop = area.y + rowH + gap;
    out.keyboard = { area.x, kbTop, area.w, area.y + area.h - kbTop };
    return out;
}

// ============================================================
// Изометрический снимок мира
// ============================================================
//
// Экран ничего не рисует сам и ничего не считает: размер и сторону
// выбирает игрок, всё остальное делает render::IsoSnapshot, а сюда
// приходит только его состояние. Предпросмотр — настоящая картинка
// того же рендера, положенная в текстуру; своей приблизительной
// отрисовки здесь нет и быть не должно, иначе игрок выбирал бы по
// одному изображению, а получал другое.
void UiSystem::setPreviewImage(VkImageView view, VkSampler sampler) {
    ui_.setImage(ImageSlot::IsoPreview, view, sampler);
}

void UiSystem::setWorldPreviewImage(VkImageView view, VkSampler sampler) {
    ui_.setImage(ImageSlot::WorldPreviews, view, sampler);
}

void UiSystem::setGenLayerImage(VkImageView view, VkSampler sampler) {
    ui_.setImage(ImageSlot::GenLayers, view, sampler);
}

// ============================================================
// Слои генерации мира
// ============================================================
//
// Карта вокруг игрока по звеньям цепочки генерации — то, что на хосте
// рисует tools/worldmap. Считает её игра в фоне (main.cpp,
// tickGenLayers): экран только выбирает слой и масштаб и показывает
// готовую картинку. Смена слоя — перекраска уже посчитанных колонок,
// мгновенно; смена масштаба и «вокруг меня» — новый расчёт.
UiSystem::GenLayersLayout UiSystem::genLayersLayout() const {
    GenLayersLayout L;
    const Rect panel = layout_.menuArea();
    const f32 pad = layout_.dp(theme::PANEL_PAD_DP);
    const f32 gap = layout_.dp(theme::SPACE_M_DP);
    const f32 colGap = layout_.dp(theme::SPACE_L_DP);
    const f32 infoH = ui_.textHeight(theme::TEXT_LABEL) * 2.f + layout_.dp(theme::SPACE_XS_DP);

    // Карта — квадрат слева, насколько позволяет высота и чуть больше
    // половины ширины: справа нужно место под три ряда кнопок.
    const f32 side = std::max(0.f, std::min(panel.h - pad * 2.f,
                                            (panel.w - pad * 2.f - colGap) * 0.55f));
    L.map = { panel.x + pad, panel.y + pad, side, side };

    const f32 x = L.map.x + side + colGap;
    const f32 w = std::max(0.f, panel.x + panel.w - pad - x);
    // Ряд — обычной высоты, пока влезают три ряда и строка сведений;
    // иначе ужимается, но не ниже цели касания.
    const f32 room = (panel.h - pad * 2.f - infoH - gap * 3.f) / 3.f;
    const f32 rowH = std::clamp(room, layout_.dp(theme::TOUCH_MIN_DP),
                                layout_.dp(theme::TOUCH_REGULAR_DP));
    f32 y = panel.y + pad;
    L.prev = { x, y, rowH, rowH };
    L.next = { x + w - rowH, y, rowH, rowH };
    L.name = { x + rowH + gap, y, std::max(0.f, w - rowH * 2.f - gap * 2.f), rowH };
    y += rowH + gap;
    L.info = { x, y, w, infoH };
    y += infoH + gap;
    const f32 bw = (w - gap * (f32)(GEN_SCALE_COUNT - 1)) / (f32)GEN_SCALE_COUNT;
    for (u32 i = 0; i < GEN_SCALE_COUNT; ++i)
        L.scales[i] = { x + (f32)i * (bw + gap), y, std::max(0.f, bw), rowH };
    y += rowH + gap;
    L.around = { x, y, w, rowH };
    return L;
}

// ============================================================
// Правовая информация
// ============================================================
//
// Чья это программа, что игра делает с данными игрока и чьи
// библиотеки в ней. Лицензии MIT и Apache требуют, чтобы уведомление
// шло вместе с программой: файл лежит в APK, а экран показывает его
// игроку тем же текстом, без пересказа. Данных игра не отправляет: у
// пакета нет разрешения на сеть (AndroidManifest.xml).

void UiSystem::loadLegalNotices(const platform::Assets& assets) {
    std::vector<u8> bytes;
    legalNotices_.clear();
    if (assets.read(LEGAL_NOTICES_FILE, bytes))
        legalNotices_.assign(bytes.begin(), bytes.end());
    legalWrapW_ = -1.f;   // перенести заново
}

void UiSystem::drawLegalScreen() {
    drawMenuBackdrop(T(StrKey::Legal_Title));
    drawCloseButton([this]() { closeToPrevious(); });

    const Rect panel = layout_.menuArea();
    ui_.rect(panel.x, panel.y, panel.w, panel.h, theme::Panel);
    ui_.rectOutline(panel.x, panel.y, panel.w, panel.h,
                    layout_.dp(theme::STROKE_DP), theme::Stroke);
    const f32 pad = layout_.dp(theme::PANEL_PAD_DP);
    const Rect view{ panel.x + pad, panel.y + pad,
                     panel.w - pad * 2.f, panel.h - pad * 2.f };

    // Перенос — когда меняются ширина, размер букв или язык, а не
    // каждый кадр: уведомления — сотни строк.
    const f32 glyph = ui_.glyphPx(theme::TEXT_LABEL);
    const u32 lang  = (u32)config::L().language();
    if (view.w != legalWrapW_ || glyph != legalWrapGlyph_ || lang != legalWrapLang_) {
        legalLines_.clear();
        auto add = [&](const std::string& s, f32 scale, UiColor c) {
            for (std::string& l : ui_.wrappedLines(s, view.w, scale))
                legalLines_.push_back({ std::move(l), scale, c });
        };
        auto gap = [&]() { legalLines_.push_back({ std::string(), theme::TEXT_LABEL, theme::TextSecondary }); };

        add(T(StrKey::Legal_Copyright), theme::TEXT_BODY, theme::TextPrimary);
        add(T(StrKey::Legal_Rights), theme::TEXT_LABEL, theme::TextSecondary);
        gap();
        add(T(StrKey::Legal_PrivacyHead), theme::TEXT_BODY, theme::Accent);
        add(T(StrKey::Legal_Privacy), theme::TEXT_LABEL, theme::TextPrimary);
        gap();
        add(T(StrKey::Legal_ThirdParty), theme::TEXT_BODY, theme::Accent);
        if (legalNotices_.empty()) {
            add(T(StrKey::Legal_NoNotices), theme::TEXT_LABEL, theme::Danger);
        } else {
            // Обратной кавычки в шрифте нет (в нём ASCII до «_»,
            // строчные — заглавными): в тексте лицензий она ставится
            // вокруг имён, и апостроф читается так же. Возврат каретки
            // — не символ, его нечем и незачем рисовать.
            std::string text;
            text.reserve(legalNotices_.size());
            for (char ch : legalNotices_) {
                if (ch == '\r') continue;
                text += (ch == '`') ? '\'' : ch;
            }
            add(text, theme::TEXT_LABEL, theme::TextSecondary);
        }
        legalWrapW_ = view.w;
        legalWrapGlyph_ = glyph;
        legalWrapLang_ = lang;
    }

    f32 contentH = 0.f;
    for (const LegalLine& l : legalLines_) contentH += ui_.lineStep(l.scale);
    legalScroll.setContentHeight(contentH, view.h);
    feedScrollDrag(legalScroll, view);

    // Рисуются только видимые строки: остальные лишь сдвигают место.
    ui_.setClip(view);
    f32 y = view.y - legalScroll.offset;
    for (const LegalLine& l : legalLines_) {
        const f32 step = ui_.lineStep(l.scale);
        if (!l.text.empty() && y + step > view.y && y < view.y + view.h)
            ui_.text(l.text, view.x, y, l.scale, l.color);
        y += step;
    }
    ui_.clearClip();
}

void UiSystem::drawGenLayersScreen() {
    drawMenuBackdrop(T(StrKey::GenL_Title));
    drawCloseButton([this]() { closeToPrevious(); });

    const GenLayersLayout L = genLayersLayout();
    const Rect panel = layout_.menuArea();
    ui_.rect(panel.x, panel.y, panel.w, panel.h, theme::Panel);
    ui_.rectOutline(panel.x, panel.y, panel.w, panel.h,
                    layout_.dp(theme::STROKE_DP), theme::Stroke);

    GenLayerView& v = genView;
    const u32 count = world::GEN_LAYER_COUNT;
    if (v.layer >= count) v.layer = 0;
    if (v.scaleIdx >= GEN_SCALE_COUNT) v.scaleIdx = 1;

    // ---- Карта ----
    const Rect m = L.map;
    ui_.rect(m.x, m.y, m.w, m.h, theme::Ink);
    if (v.ready && ui_.hasImage(ImageSlot::GenLayers)) {
        ui_.imageQuad(ImageSlot::GenLayers, m.x, m.y, m.w, m.h, COL_WHITE);
        // Где игрок сейчас: карта посчитана вокруг места, где он стоял,
        // а он мог и уйти. Ушёл за край — метки нет, есть «вокруг меня».
        const f32 span = (f32)(v.px * v.scale);
        if (span > 0.f) {
            const f32 fx = (v.playerX - ((f32)v.cx - span * 0.5f)) / span;
            const f32 fz = (v.playerZ - ((f32)v.cz - span * 0.5f)) / span;
            if (fx >= 0.f && fx <= 1.f && fz >= 0.f && fz <= 1.f) {
                const f32 px = m.x + fx * m.w, pz = m.y + fz * m.h;
                const f32 r = layout_.dp(4.f), t = layout_.dp(2.f);
                ui_.rect(px - r - t, pz - t * 1.5f, (r + t) * 2.f, t * 3.f, theme::Ink);
                ui_.rect(px - t * 1.5f, pz - r - t, t * 3.f, (r + t) * 2.f, theme::Ink);
                ui_.rect(px - r, pz - t * 0.5f, r * 2.f, t, theme::Danger);
                ui_.rect(px - t * 0.5f, pz - r, t, r * 2.f, theme::Danger);
            }
        }
    }
    ui_.rectOutline(m.x, m.y, m.w, m.h, layout_.dp(theme::STROKE_DP), theme::Stroke);
    if (v.busy) {
        // Считается: подпись и полоса поверх прежней карты (или пустоты).
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%s %d%%", T(StrKey::GenL_Busy),
                      (int)(v.progress * 100.f + 0.5f));
        const f32 ts = ui_.fitScale(buf, m.w - layout_.dp(theme::SPACE_M_DP) * 2.f,
                                    theme::TEXT_LABEL);
        const f32 tw = ui_.textWidth(buf, ts), th = ui_.textHeight(ts);
        const f32 pad = layout_.dp(theme::SPACE_S_DP);
        const f32 bx = m.x + (m.w - tw) * 0.5f - pad, by = m.y + (m.h - th) * 0.5f - pad;
        ui_.rect(bx, by, tw + pad * 2.f, th + pad * 2.f, withAlpha(theme::Panel, 230));
        ui_.text(buf, m.x + (m.w - tw) * 0.5f, m.y + (m.h - th) * 0.5f, ts, theme::TextPrimary);
        const f32 barH = layout_.dp(4.f);
        ui_.rect(m.x, m.y + m.h - barH, m.w * std::clamp(v.progress, 0.f, 1.f), barH,
                 theme::Accent);
    }

    // ---- Слой: назад, имя, вперёд ----
    drawButton(L.prev, "<", ButtonTone::Normal, true, [this]() {
        genView.layer = (genView.layer + count - 1) % count;
    });
    drawButton(L.next, ">", ButtonTone::Normal, true, [this]() {
        genView.layer = (genView.layer + 1) % count;
    });
    {
        const char* name = cfg::tr(world::genLayerTitle((world::GenLayer)v.layer));
        const f32 ns = ui_.fitScale(name, L.name.w, theme::TEXT_BODY, L.name.h);
        const f32 nw = ui_.textWidth(name, ns);
        ui_.text(name, L.name.x + (L.name.w - nw) * 0.5f,
                 L.name.y + (L.name.h - ui_.textHeight(ns)) * 0.5f, ns, theme::TextPrimary);
    }

    // ---- Сведения: масштаб и охват ----
    {
        const i32 scale = GEN_SCALES[v.scaleIdx];
        char line1[96], line2[96];
        std::snprintf(line1, sizeof(line1), "%s: %d", T(StrKey::GenL_Scale), scale);
        const i32 span = v.px > 0 ? v.px * v.scale : 0;
        if (span > 0) std::snprintf(line2, sizeof(line2), cfg::tr("%d x %d blocks"), span, span);
        else          line2[0] = '\0';
        const f32 s1 = ui_.fitScale(line1, L.info.w, theme::TEXT_LABEL);
        ui_.text(line1, L.info.x, L.info.y, s1, theme::TextSecondary);
        if (line2[0]) {
            const f32 s2 = ui_.fitScale(line2, L.info.w, theme::TEXT_LABEL);
            ui_.text(line2, L.info.x,
                     L.info.y + ui_.textHeight(theme::TEXT_LABEL) + layout_.dp(theme::SPACE_XS_DP),
                     s2, theme::TextDisabled);
        }
    }

    // ---- Масштаб: блоков на пиксель ----
    for (u32 i = 0; i < GEN_SCALE_COUNT; ++i) {
        char lbl[8];
        std::snprintf(lbl, sizeof(lbl), "%d", GEN_SCALES[i]);
        drawButton(L.scales[i], lbl, i == v.scaleIdx ? ButtonTone::Primary : ButtonTone::Normal,
                   true, [this, i]() { genView.scaleIdx = i; });
    }

    drawButton(L.around, T(StrKey::GenL_Around), ButtonTone::Normal, true,
               [this]() { ++genView.recenter; });
}

void UiSystem::drawIsoSnapshotScreen() {
    ui_.rect(0, 0, (f32)screenW_, (f32)screenH_,
             withAlpha(theme::Ink, theme::ALPHA_SCRIM));

    const Rect title = layout_.menuTitle();
    ui_.text(T(StrKey::Iso_Title), title.x,
             title.y + (title.h - ui_.textHeight(theme::TEXT_TITLE)) * 0.5f,
             theme::TEXT_TITLE, theme::TextPrimary);

    const bool busy = iso.capturing &&
                      (iso.stage == 1 || iso.stage == 2 || iso.stage == 3);

    drawCloseButton([this]() {
        if (onIsoCancel) onIsoCancel();
        closeToPrevious();
    });

    const Rect panel = layout_.menuArea();
    ui_.rect(panel.x, panel.y, panel.w, panel.h, theme::Panel);
    ui_.rectOutline(panel.x, panel.y, panel.w, panel.h,
                    layout_.dp(theme::STROKE_DP), theme::Stroke);

    const f32 pad  = layout_.dp(theme::PANEL_PAD_DP);
    const f32 gap  = layout_.dp(theme::SPACE_M_DP);
    const f32 rowH = layout_.dp(theme::TOUCH_REGULAR_DP);

    auto textButton = [&](Rect r, const char* label, const BtnStyle& st,
                          f32 size, bool enabled, std::function<void()> onClick)
    {
        const int idx = enabled
            ? ui_.pushInteractiveRect(r, std::move(onClick)) : -1;
        const bool pressed = enabled && ui_.isInteractivePressed(idx);
        ui_.rect(r.x, r.y, r.w, r.h,
                 enabled ? (pressed ? st.fillPressed : st.fill) : theme::Panel);
        ui_.rectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::STROKE_DP),
                        enabled ? st.stroke : theme::Stroke);
        const f32 tw = ui_.textWidth(label, size);
        ui_.text(label, r.x + (r.w - tw) * 0.5f,
                 r.y + (r.h - ui_.textHeight(size)) * 0.5f, size,
                 !enabled ? theme::TextDisabled
                          : (pressed ? theme::Ink : theme::TextPrimary));
    };

    // ---- Левая колонка: настройки. Правая: предпросмотр. ----
    const f32 colGap = layout_.dp(theme::SPACE_L_DP);
    const f32 leftW  = (panel.w - pad * 2.f - colGap) * 0.42f;
    const f32 leftX  = panel.x + pad;
    const f32 rightX = leftX + leftW + colGap;
    const f32 rightW = panel.w - pad * 2.f - leftW - colGap;
    f32 y = panel.y + pad;

    // ---- Центр области ----
    {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "%s: %d, %d",
                      T(StrKey::Iso_Center), iso.centerX, iso.centerZ);
        ui_.text(buf, leftX, y, theme::TEXT_LABEL, theme::TextSecondary);
        y += ui_.textHeight(theme::TEXT_LABEL) + gap;
    }

    // ---- Размер области ----
    {
        ui_.text(T(StrKey::Iso_Size), leftX, y, theme::TEXT_LABEL,
                 theme::TextSecondary);
        y += ui_.textHeight(theme::TEXT_LABEL) + layout_.dp(theme::SPACE_XS_DP);

        // Шаг ступенями: 16..512 удваивается не всегда, поэтому
        // список фиксированный — так игрок не подбирает число
        // колесом, а выбирает из осмысленных.
        static constexpr i32 STEPS[] = { 32, 64, 100, 160, 256, 384, 512 };
        constexpr int STEP_COUNT = (int)(sizeof(STEPS) / sizeof(STEPS[0]));

        const f32 bw = (leftW - gap * 2.f) / 3.f;
        const Rect minus{ leftX, y, bw, rowH };
        const Rect value{ leftX + bw + gap, y, bw, rowH };
        const Rect plus { leftX + (bw + gap) * 2.f, y, bw, rowH };

        auto stepIndex = [&]() {
            int best = 0;
            for (int i = 0; i < STEP_COUNT; ++i)
                if (STEPS[i] <= iso.size) best = i;
            return best;
        };

        textButton(minus, "-", BTN_NORMAL, theme::TEXT_BODY,
                   !busy && iso.size > STEPS[0], [this, stepIndex]() {
            static constexpr i32 S[] = { 32, 64, 100, 160, 256, 384, 512 };
            const int i = stepIndex();
            iso.size = S[i > 0 ? i - 1 : 0];
            if (onIsoParamsChanged) onIsoParamsChanged();
        });

        char buf[64];
        std::snprintf(buf, sizeof(buf), "%d x %d", iso.size, iso.size);
        ui_.rect(value.x, value.y, value.w, value.h, theme::PanelRaised);
        ui_.rectOutline(value.x, value.y, value.w, value.h,
                        layout_.dp(theme::STROKE_DP), theme::Stroke);
        const f32 tw = ui_.textWidth(buf, theme::TEXT_BODY);
        ui_.text(buf, value.x + (value.w - tw) * 0.5f,
                 value.y + (value.h - ui_.textHeight(theme::TEXT_BODY)) * 0.5f,
                 theme::TEXT_BODY, theme::TextPrimary);

        textButton(plus, "+", BTN_NORMAL, theme::TEXT_BODY,
                   !busy && iso.size < STEPS[STEP_COUNT - 1],
                   [this, stepIndex]() {
            static constexpr i32 S[] = { 32, 64, 100, 160, 256, 384, 512 };
            constexpr int N = (int)(sizeof(S) / sizeof(S[0]));
            const int i = stepIndex();
            iso.size = S[i + 1 < N ? i + 1 : N - 1];
            if (onIsoParamsChanged) onIsoParamsChanged();
        });
        y += rowH + gap;
    }

    // ---- Сторона обзора ----
    {
        ui_.text(T(StrKey::Iso_View), leftX, y, theme::TEXT_LABEL,
                 theme::TextSecondary);
        y += ui_.textHeight(theme::TEXT_LABEL) + layout_.dp(theme::SPACE_XS_DP);

        const config::StrKey names[4] = {
            StrKey::Iso_North, StrKey::Iso_East,
            StrKey::Iso_South, StrKey::Iso_West,
        };
        const f32 bw = (leftW - gap * 3.f) / 4.f;
        for (u32 i = 0; i < 4; ++i) {
            const Rect r{ leftX + (bw + gap) * (f32)i, y, bw, rowH };
            const bool active = (iso.view == i);
            const int idx = busy ? -1 : ui_.pushInteractiveRect(r, [this, i]() {
                iso.view = i;
                if (onIsoParamsChanged) onIsoParamsChanged();
            });
            const bool pressed = !busy && ui_.isInteractivePressed(idx);
            ui_.rect(r.x, r.y, r.w, r.h,
                     active ? theme::Accent
                            : (pressed ? theme::PanelRaised : theme::Panel));
            ui_.rectOutline(r.x, r.y, r.w, r.h,
                            layout_.dp(active ? theme::STROKE_SELECTED_DP
                                              : theme::STROKE_DP),
                            active ? theme::AccentPressed : theme::Stroke);
            const char* nm = T(names[i]);
            const f32 tw = ui_.textWidth(nm, theme::TEXT_LABEL);
            ui_.text(nm, r.x + (r.w - tw) * 0.5f,
                     r.y + (r.h - ui_.textHeight(theme::TEXT_LABEL)) * 0.5f,
                     theme::TEXT_LABEL,
                     active ? theme::Ink : theme::TextPrimary);
        }
        y += rowH + gap;
    }

    // ---- Состояние: что сейчас происходит ----
    {
        const char* msg = nullptr;
        UiColor col = theme::TextSecondary;
        if (iso.stage == 5) {
            switch (iso.error) {
                case 1: msg = T(StrKey::Iso_ErrMemory);     break;
                case 2: msg = T(StrKey::Iso_ErrGeneration); break;
                case 3: msg = T(StrKey::Iso_ErrTarget);     break;
                default: msg = T(StrKey::Iso_ErrSave);      break;
            }
            col = theme::Danger;
        } else if (iso.capturing && iso.stage == 3) {
            msg = T(StrKey::Iso_Rendering);
        } else if (iso.capturing && (iso.stage == 1 || iso.stage == 2)) {
            msg = T(StrKey::Iso_Preparing);
        } else if (!iso.savedPath.empty()) {
            msg = T(StrKey::Iso_Saved);
            col = theme::Success;
        }
        if (msg) {
            ui_.text(msg, leftX, y, theme::TEXT_BODY, col);
            y += ui_.textHeight(theme::TEXT_BODY) + layout_.dp(theme::SPACE_XS_DP);
        }

        if (busy) {
            const f32 barH = layout_.dp(theme::SPACE_S_DP);
            ui_.rect(leftX, y, leftW, barH, theme::Ink);
            const f32 p = iso.progress < 0.f ? 0.f
                        : (iso.progress > 1.f ? 1.f : iso.progress);
            if (p > 0.f) ui_.rect(leftX, y, leftW * p, barH, theme::Success);
            y += barH + layout_.dp(theme::SPACE_XS_DP);
        }

        // Путь показываем целиком: без него «сохранено» не отвечает
        // на единственный вопрос, который у игрока остался.
        if (!iso.savedPath.empty() && iso.stage != 5) {
            char buf[256];
            std::snprintf(buf, sizeof(buf), "%ux%u", iso.outW, iso.outH);
            ui_.text(buf, leftX, y, theme::TEXT_CAPTION, theme::TextSecondary);
            y += ui_.textHeight(theme::TEXT_CAPTION) + layout_.dp(theme::SPACE_XS_DP);
            ui_.text(iso.savedPath, leftX, y, theme::TEXT_CAPTION,
                     theme::TextSecondary);
            y += ui_.textHeight(theme::TEXT_CAPTION) + gap;
        }
    }

    // ---- Предпросмотр: настоящая картинка того же рендера ----
    {
        const f32 previewH = panel.h - pad * 2.f - rowH - gap;
        const Rect pv{ rightX, panel.y + pad, rightW, previewH };
        ui_.rect(pv.x, pv.y, pv.w, pv.h, theme::Ink);
        ui_.rectOutline(pv.x, pv.y, pv.w, pv.h,
                        layout_.dp(theme::STROKE_DP), theme::Stroke);

        if (ui_.hasImage(ImageSlot::IsoPreview) && iso.outW > 0 && iso.outH > 0) {
            // Вписываем картинку целиком, сохраняя пропорции: снимок
            // почти никогда не той же формы, что окно предпросмотра,
            // а растянутая изометрия — уже не изометрия.
            const f32 sx = pv.w / (f32)iso.outW;
            const f32 sy = pv.h / (f32)iso.outH;
            const f32 sc = sx < sy ? sx : sy;
            const f32 iw = (f32)iso.outW * sc;
            const f32 ih = (f32)iso.outH * sc;
            ui_.imageQuad(ImageSlot::IsoPreview, pv.x + (pv.w - iw) * 0.5f,
                          pv.y + (pv.h - ih) * 0.5f, iw, ih, COL_WHITE);
        } else {
            const char* wait = T(StrKey::Iso_PreviewWait);
            const f32 tw = ui_.textWidth(wait, theme::TEXT_LABEL);
            ui_.text(wait, pv.x + (pv.w - tw) * 0.5f,
                     pv.y + (pv.h - ui_.textHeight(theme::TEXT_LABEL)) * 0.5f,
                     theme::TEXT_LABEL, theme::TextDisabled);
        }

        // ---- Готово / Отмена ----
        const f32 bw = (rightW - gap) * 0.5f;
        const f32 by = pv.y + pv.h + gap;
        textButton({ rightX, by, bw, rowH }, T(StrKey::Cancel),
                   BTN_NORMAL, theme::TEXT_BODY, true, [this]() {
            if (onIsoCancel) onIsoCancel();
            openScreen(Screen::Settings);
        });
        textButton({ rightX + bw + gap, by, bw, rowH }, T(StrKey::Iso_Done),
                   BTN_PRIMARY, theme::TEXT_BODY, !busy, [this]() {
            if (onIsoCapture) onIsoCapture();
        });
    }
}

void UiSystem::drawNewWorldScreen() {
    ui_.rect(0, 0, (f32)screenW_, (f32)screenH_,
             withAlpha(theme::Ink, theme::ALPHA_SCRIM));

    const Rect title = layout_.menuTitle();
    ui_.text(T(StrKey::World_New), title.x,
             title.y + (title.h - ui_.textHeight(theme::TEXT_TITLE)) * 0.5f,
             theme::TEXT_TITLE, theme::TextPrimary);

    drawCloseButton([this]() { closeToPrevious(); });

    const NewWorldLayout NW = newWorldLayout();
    const f32 pad = layout_.dp(theme::SPACE_M_DP);
    const f32 small = theme::TEXT_CAPTION;

    auto textButton = [&](Rect r, const char* label, const BtnStyle& st,
                          f32 size, std::function<void()> onClick)
    {
        const int idx = ui_.pushInteractiveRect(r, std::move(onClick));
        const bool pressed = ui_.isInteractivePressed(idx);
        ui_.rect(r.x, r.y, r.w, r.h, pressed ? st.fillPressed : st.fill);
        ui_.rectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::STROKE_DP),
                        st.stroke);
        const f32 tw = ui_.textWidth(label, size);
        ui_.text(label, r.x + (r.w - tw) * 0.5f,
                 r.y + (r.h - ui_.textHeight(size)) * 0.5f, size,
                 pressed ? theme::Ink : theme::TextPrimary);
    };

    // ---- Поле: подпись слева, набранное внутри рамки ----
    auto field = [&](Rect r, const char* label, TextEntry& te, WorldField which,
                     const char* hint)
    {
        const bool focused = (newWorldField == which);
        const int idx = ui_.pushInteractiveRect(r, [this, which]() {
            newWorldField = which;
        });
        (void)idx;
        ui_.rect(r.x, r.y, r.w, r.h, theme::Panel);
        ui_.rectOutline(r.x, r.y, r.w, r.h,
                        layout_.dp(focused ? theme::STROKE_SELECTED_DP
                                           : theme::STROKE_DP),
                        focused ? theme::Accent : theme::Stroke);

        ui_.text(label, r.x + pad, r.y + layout_.dp(theme::SPACE_XS_DP),
                 small, theme::TextSecondary);

        const f32 ty = r.y + r.h - pad - ui_.textHeight(theme::TEXT_BODY);
        if (te.empty()) {
            // Подсказка серым: пустое поле без неё не объясняет, что
            // будет, если ничего не набирать.
            ui_.text(hint, r.x + pad, ty, theme::TEXT_BODY, theme::TextDisabled);
        } else {
            ui_.text(te.text(), r.x + pad, ty, theme::TEXT_BODY,
                     theme::TextPrimary);
        }
        // Курсор виден только у того поля, которое набирают.
        if (focused) {
            const f32 tw = te.empty() ? 0.f : ui_.textWidth(te.text(), theme::TEXT_BODY);
            ui_.rect(r.x + pad + tw + layout_.dp(theme::SPACE_XS_DP), ty,
                     layout_.dp(theme::STROKE_SELECTED_DP),
                     ui_.textHeight(theme::TEXT_BODY), theme::Accent);
        }
    };

    // Подсказка в пустом поле имени — не «пусто», а то, КАК мир
    // будет называться, если имя не набирать. Пока зерно не задано,
    // сказать нечего: оно будет случайным.
    char nameHint[world::WORLD_NAME_CAP];
    if (newWorldSeed.empty()) {
        std::snprintf(nameHint, sizeof(nameHint), "%s",
                      T(StrKey::World_RandomSeed));
    } else {
        world::defaultWorldName(nameHint, sizeof(nameHint),
                                world::seedFromText(newWorldSeed.text()));
    }

    field(NW.name, T(StrKey::World_Name), newWorldName, WorldField::Name,
          nameHint);
    field(NW.seed, T(StrKey::World_Seed), newWorldSeed, WorldField::Seed,
          T(StrKey::World_RandomSeed));

    // Кнопка «случайно» рядом с полем зерна: она именно про него.
    textButton(NW.random,
               T(StrKey::World_RandomSeed), BTN_NORMAL, small, [this]() {
                   char buf[24];
                   std::snprintf(buf, sizeof(buf), "%llu",
                                 (unsigned long long)
                                 (world::randomWorldSeed() % 1000000000ull));
                   newWorldSeed.setText(buf);
                   newWorldField = WorldField::Seed;
               });

    // ---- Создать ----
    textButton(NW.create, T(StrKey::World_Create), BTN_PRIMARY,
               theme::TEXT_BODY, [this]() {
                   if (onCreateWorld)
                       onCreateWorld(newWorldName.text(), newWorldSeed.text());
               });

    // ---- Клавиатура: всё, что осталось между полями и кнопкой ----
    drawKeyboard(NW.keyboard);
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
        ui_.rect(r.x, r.y, r.w, r.h,
                 pressed ? theme::Accent
                         : (service ? theme::Panel : theme::PanelRaised));
        ui_.rectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::STROKE_DP),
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
    keyCap(L.spaceRect(), "___", true,
           [this]() { activeField().insert((u32)' '); });
    keyCap(L.backspaceRect(), "<-", true,
           [this]() { activeField().backspace(); });
}

// ============================================================
// Crafting
// ============================================================
void UiSystem::drawCraftingScreen(player::Player& player) {
    // Без станка заголовок говорит «на ходу», а не прочерк: прочерк
    // читается как ошибка, а не как «руками и на костре».
    const char* stName = nearbyStation == crafting::StationType::None
                       ? T(StrKey::Craft_ByHand)
                       : crafting::stationName(nearbyStation);
    char title[96];
    std::snprintf(title, sizeof(title), "%s — %s",
                  T(StrKey::Craft_Title), stName);
    drawMenuBackdrop(title);

    drawCloseButton([this]() { closeToPrevious(); });

    auto* inv = player.inventory();
    auto* tree = player.skillTree();
    auto* prog = player.progression();
    if (!inv) return;

    crafting::CraftContext ctx{};
    ctx.inventory     = inv;
    ctx.skillTree     = tree;
    ctx.playerLevel   = prog ? prog->level : 1;
    ctx.nearbyStation = nearbyStation;
    ctx.craftTierBonus = player.derived().craftTierBonus;
    if (auto* reg = player.registryHandle())
        ctx.hand = reg->get<combat::EquippedWeapon>(player.entity());

    std::vector<crafting::AvailableRecipe> available;
    crafting::gatherAvailable(ctx, available);

    // Починка — в том же списке, первыми строками: поношенное видно
    // сразу, как открыл ремесло, и отдельной вкладки искать не надо.
    // Пустым списком починки не мешает: целое в нём не значится.
    std::vector<crafting::RepairOption> repairs;
    crafting::gatherRepairs(ctx, repairs);
    const i32 nRep = (i32)repairs.size();

    // Список слева, подробности справа — та самая форма, ради
    // которой в раскладке есть paneLeft/paneRight/paneRow. Написаны
    // они были давно и не звались ни одним экраном: ремесло считало
    // своё место само, от постоянных 40 и 130 точек и доли ширины
    // экрана. На 1280x720 первая строка ложилась на полосы
    // ресурсов, правая панель накрывала кнопку закрытия, а список и
    // панель заходили на пояс.
    const Rect listArea = layout_.paneLeft();
    const Rect pane     = layout_.paneRight();
    const f32 rowH   = layout_.dp(theme::TOUCH_REGULAR_DP);
    const f32 rowGap = layout_.dp(theme::SPACE_S_DP);
    const f32 pad    = layout_.dp(theme::PANEL_PAD_DP);

    const i32 total = nRep + (i32)available.size();

    // Окно прокрутки — вся область списка, а не целое число строк в
    // ней: строки режутся по краю (UiContext::setClip), и в конце
    // списка последняя встаёт к самому низу области.
    craftScroll.setContentHeight((f32)total * (rowH + rowGap) - rowGap,
                                 listArea.h);

    // Список листается и пальцем, а не одними кнопками «вверх» и
    // «вниз»: перетаскивание у Scroll написано с самого начала и не
    // вызывалось отсюда ни разу.
    feedScrollDrag(craftScroll, listArea);

    i32 start = (i32)(craftScroll.offset / (rowH + rowGap));

    // Строка списка: значок, название, строка стоимости и причина,
    // если сейчас нельзя.
    auto drawRow = [&](const Rect& rr, i32 idx, u16 icon, const char* name,
                       const char* costLine, crafting::CraftStatus status) {
        const bool canNow = (status == crafting::CraftStatus::Ok);
        const bool isSel  = (selectedRecipeIdx == idx);

        int ri = ui_.pushInteractiveRect(rr, [this, idx]() {
            selectedRecipeIdx = idx;
        });
        const bool pressed = ui_.isInteractivePressed(ri);

        // Строка — плашкой темы, как любая кнопка: выбранная — рамкой
        // акцента, недоступная — утоплена.
        const UiColor bg = pressed ? theme::Accent
                         : canNow ? theme::PanelRaised
                         : withAlpha(theme::Panel, theme::ALPHA_DISABLED);
        ui_.rect(rr.x, rr.y, rr.w, rr.h, bg);
        ui_.rectOutline(rr.x, rr.y, rr.w, rr.h,
                        layout_.dp(isSel ? theme::STROKE_SELECTED_DP : theme::STROKE_DP),
                        isSel ? theme::Accent : theme::Stroke);
        const UiColor main = pressed ? theme::Ink
                           : (canNow ? theme::TextPrimary : theme::TextDisabled);
        const UiColor sub  = pressed ? theme::Ink : theme::TextSecondary;

        // Значок того, что получится (или чинится), — слева во всю
        // высоту строки.
        const f32 iconS = rr.h - layout_.dp(theme::SPACE_XS_DP) * 2.f;
        itemIcon(ui_, icon, rr.x + layout_.dp(theme::SPACE_XS_DP),
                     rr.y + layout_.dp(theme::SPACE_XS_DP), iconS, COL_WHITE);
        const f32 tx = rr.x + iconS + layout_.dp(theme::SPACE_M_DP);
        f32 ty = rr.y + layout_.dp(theme::SPACE_XS_DP);
        ui_.text(name, tx, ty, theme::TEXT_LABEL, main);
        ty += ui_.textHeight(theme::TEXT_LABEL) + layout_.dp(theme::SPACE_XS_DP);
        ui_.text(costLine, tx, ty, theme::TEXT_CAPTION, sub);
        ty += ui_.textHeight(theme::TEXT_CAPTION)
            + layout_.dp(theme::SPACE_XS_DP);
        if (!canNow) {
            ui_.text(crafting::statusString(status), tx, ty,
                     theme::TEXT_CAPTION, pressed ? theme::Ink : theme::Danger);
        }
    };

    // Строки на краях видны частью: сверху — уезжающая под заголовок,
    // снизу — въезжающая. Раньше обрезки не было, и верхняя ложилась
    // на заголовок и полосы здоровья, а нижняя, не влезшая целиком,
    // не рисовалась вовсе — под списком зияла дыра в строку.
    ui_.setClip(listArea);
    for (i32 i = 0; (start + i) < total; ++i) {
        const i32 idx = start + i;

        Rect rr = layout_.paneRow((u32)i);
        rr.y -= (craftScroll.offset - (f32)start * (rowH + rowGap));
        if (rr.y >= listArea.y + listArea.h) break;

        if (idx < nRep) {
            const auto& o = repairs[(usize)idx];
            char name[96], cost[128];
            std::snprintf(name, sizeof(name), cfg::tr("Repair: %s"),
                          items::items().name(o.itemId));
            const u16 maxD = items::items().get(o.itemId).maxDurability;
            const u32 pct = maxD ? (u32)(maxD - std::min(o.wear, maxD)) * 100u / maxD : 0u;
            std::snprintf(cost, sizeof(cost), "%s x%u   %u%%",
                          items::items().name(o.material), (unsigned)o.cost, (unsigned)pct);
            drawRow(rr, idx, o.itemId, name, cost, o.status);
            continue;
        }

        const auto& ar = available[(usize)(idx - nRep)];
        const auto& r = *ar.recipe;
        char costLine[256] = {};
        for (usize k = 0; k < r.inputs.size(); ++k) {
            const auto& in = r.inputs[k];
            char piece[64];
            std::snprintf(piece, sizeof(piece), "%s x%u  ",
                          items::items().name(in.itemId),
                          (unsigned)in.count);
            std::strncat(costLine, piece,
                         sizeof(costLine) - std::strlen(costLine) - 1);
        }
        // Сколько выйдет — рядом с названием: «Палка» из полена — это
        // четыре палки, и узнавать это по сумке после крафта поздно.
        char outName[96];
        if (r.output.count > 1)
            std::snprintf(outName, sizeof(outName), "%s x%u",
                          items::items().name(r.output.itemId), (unsigned)r.output.count);
        else
            std::snprintf(outName, sizeof(outName), "%s", items::items().name(r.output.itemId));
        drawRow(rr, idx, r.output.itemId, outName, costLine, ar.status);
    }
    ui_.clearClip();

    // Строка материала в правой панели: значок, имя, «есть / нужно».
    const Rect act = layout_.primaryAction();
    auto materialLine = [&](f32 px, f32& py, u16 itemId, u32 need) {
        // Ниже кнопки действия материалы не пишем: она стоит на своём
        // месте у низа панели, и список, доехав до неё, уходил бы под
        // неё.
        if (py + ui_.textHeight(theme::TEXT_LABEL) > act.y) return;
        const u32 have = inv->countOf(itemId);
        char line[128];
        std::snprintf(line, sizeof(line), "%s  %u / %u",
                      items::items().name(itemId), (unsigned)have, (unsigned)need);
        const f32 smallS = ui_.textHeight(theme::TEXT_LABEL) * 1.4f;
        itemIcon(ui_, itemId, px + layout_.dp(theme::SPACE_S_DP),
                     py - (smallS - ui_.textHeight(theme::TEXT_LABEL)) * 0.5f,
                     smallS, COL_WHITE);
        ui_.text(line, px + layout_.dp(theme::SPACE_S_DP) * 2.f + smallS, py,
                 theme::TEXT_LABEL, have >= need ? theme::TextPrimary : theme::Danger);
        py += ui_.textHeight(theme::TEXT_LABEL) + layout_.dp(theme::SPACE_S_DP);
    };
    // Заголовок панели: значок в две высоты строки и название рядом.
    auto paneTitle = [&](f32 px, f32& py, u16 itemId, const char* name) {
        const f32 bigS = ui_.textHeight(theme::TEXT_TITLE) * 2.f;
        itemIcon(ui_, itemId, px, py, bigS, COL_WHITE);
        const f32 room = pane.x + pane.w - pad - (px + bigS + layout_.dp(theme::SPACE_S_DP));
        const f32 ts = ui_.fitScale(name, room, theme::TEXT_TITLE);
        ui_.text(name, px + bigS + layout_.dp(theme::SPACE_S_DP),
                 py + (bigS - ui_.textHeight(ts)) * 0.5f, ts, theme::TextPrimary);
        py += bigS + layout_.dp(theme::SPACE_M_DP);
    };

    // Правая панель — подробности выбранного.
    {
        ui_.rect(pane.x, pane.y, pane.w, pane.h, theme::Panel);
        ui_.rectOutline(pane.x, pane.y, pane.w, pane.h,
                        layout_.dp(theme::STROKE_DP), theme::Stroke);

        const f32 px = pane.x + pad;
        f32 py = pane.y + pad;

        if (selectedRecipeIdx >= 0 && selectedRecipeIdx < nRep) {
            // ---- Починка ----
            const auto& o = repairs[(usize)selectedRecipeIdx];
            paneTitle(px, py, o.itemId, items::items().name(o.itemId));

            const u16 maxD = items::items().get(o.itemId).maxDurability;
            char dur[96];
            std::snprintf(dur, sizeof(dur), cfg::tr("Durability %u / %u"),
                          (unsigned)(maxD - std::min(o.wear, maxD)), (unsigned)maxD);
            ui_.text(dur, px, py, theme::TEXT_CAPTION,
                     o.wear >= maxD ? theme::Danger : theme::TextSecondary);
            py += ui_.textHeight(theme::TEXT_CAPTION) + layout_.dp(theme::SPACE_S_DP);
            if (o.slot == crafting::REPAIR_HAND) {
                ui_.text(cfg::tr("In hand"), px, py, theme::TEXT_CAPTION, theme::TextSecondary);
                py += ui_.textHeight(theme::TEXT_CAPTION) + layout_.dp(theme::SPACE_S_DP);
            }
            if (o.station != crafting::StationType::None) {
                char where[96];
                std::snprintf(where, sizeof(where), cfg::tr("At: %s"),
                              crafting::stationName(o.station));
                ui_.text(where, px, py, theme::TEXT_CAPTION,
                         o.status == crafting::CraftStatus::MissingStation
                             ? theme::Danger : theme::TextSecondary);
                py += ui_.textHeight(theme::TEXT_CAPTION) + layout_.dp(theme::SPACE_S_DP);
            }
            py += layout_.dp(theme::SPACE_S_DP);
            ui_.text(T(StrKey::Craft_Ingredients), px, py, theme::TEXT_LABEL,
                     theme::TextSecondary);
            py += ui_.textHeight(theme::TEXT_LABEL) + layout_.dp(theme::SPACE_M_DP);
            materialLine(px, py, o.material, o.cost);

            const i32 slot = o.slot;
            if (o.status == crafting::CraftStatus::Ok) {
                drawButton(act, cfg::tr("Repair"), ButtonTone::Primary, true,
                           [this, slot]() {
                               player::ScreenAction a;
                               a.kind = player::ScreenActionKind::Repair;
                               a.dst = slot; a.item = (u16)nearbyStation;
                               this->act(a);
                               selectedRecipeIdx = -1;
                           });
            } else {
                drawButton(act, crafting::statusString(o.status),
                           ButtonTone::Primary, false, nullptr);
            }
        } else if (selectedRecipeIdx >= nRep && selectedRecipeIdx < total) {
            auto& ar = available[(usize)(selectedRecipeIdx - nRep)];
            const auto& r = *ar.recipe;

            char outName[96];
            if (r.output.count > 1)
                std::snprintf(outName, sizeof(outName), "%s x%u",
                              items::items().name(r.output.itemId), (unsigned)r.output.count);
            else
                std::snprintf(outName, sizeof(outName), "%s",
                              items::items().name(r.output.itemId));
            paneTitle(px, py, r.output.itemId, outName);

            char lvlBuf[64];
            std::snprintf(lvlBuf, sizeof(lvlBuf), cfg::tr("Level %u"),
                          (unsigned)r.requiredLevel);
            ui_.text(lvlBuf, px, py, theme::TEXT_CAPTION, theme::TextSecondary);
            py += ui_.textHeight(theme::TEXT_CAPTION) + layout_.dp(theme::SPACE_S_DP);

            // Чем работают: инструмент не тратится, но без него никак.
            if (r.tool != world::Tool::None) {
                char toolBuf[128];
                std::snprintf(toolBuf, sizeof(toolBuf), cfg::tr("Tool: %s or better"),
                              items::items().name(items::simplestTool(r.tool, r.toolTier)));
                ui_.text(toolBuf, px, py, theme::TEXT_CAPTION,
                         ar.status == crafting::CraftStatus::MissingTool
                             ? theme::Danger : theme::TextSecondary);
                py += ui_.textHeight(theme::TEXT_CAPTION) + layout_.dp(theme::SPACE_S_DP);
            }
            // Что умеет инструмент — прямо в рецепте: делая кирку,
            // хочется знать, возьмёт ли она руду.
            const items::ItemDef& od = items::items().get(r.output.itemId);
            if (od.maxDurability > 0) {
                char dur[64];
                std::snprintf(dur, sizeof(dur), cfg::tr("Durability: %u"),
                              (unsigned)od.maxDurability);
                ui_.text(dur, px, py, theme::TEXT_CAPTION, theme::TextSecondary);
                py += ui_.textHeight(theme::TEXT_CAPTION) + layout_.dp(theme::SPACE_S_DP);
            }
            py += layout_.dp(theme::SPACE_S_DP);

            ui_.text(T(StrKey::Craft_Ingredients), px, py, theme::TEXT_LABEL,
                     theme::TextSecondary);
            py += ui_.textHeight(theme::TEXT_LABEL)
                + layout_.dp(theme::SPACE_M_DP);

            for (const auto& in : r.inputs) materialLine(px, py, in.itemId, in.count);

            // Главное действие экрана — главной кнопкой; нельзя —
            // выключенной, с причиной вместо подписи.
            if (ar.status == crafting::CraftStatus::Ok) {
                drawButton(act, T(StrKey::Craft_Button), ButtonTone::Primary, true,
                           [this, r]() {
                               player::ScreenAction a;
                               a.kind = player::ScreenActionKind::Craft;
                               a.recipe = r.id; a.item = (u16)nearbyStation;
                               this->act(a);
                           });
            } else {
                drawButton(act, crafting::statusString(ar.status),
                           ButtonTone::Primary, false, nullptr);
            }
        } else {
            ui_.text(T(StrKey::Craft_Select), px, py, theme::TEXT_BODY,
                     theme::TextSecondary);
        }
    }
}

// ============================================================
// Trade
// ============================================================
void UiSystem::drawTradeScreen(player::Player& player) {
    drawMenuBackdrop(T(StrKey::Trade_Title));

    auto* inv = player.inventory();
    auto* wal = player.wallet();
    if (!inv || !wal) return;

    drawCloseButton([this]() { closeToPrevious(); });

    // Вкладки «купить» и «продать».
    //
    // Стояли по (40, 74) в пикселях — то есть ровно на полосах
    // здоровья и маны, и это было видно на снимке. Теперь ряд
    // вкладок отмеряет раскладка, которая про столбец HUD знает.
    {
        const char* names[2] = { T(StrKey::Trade_Buy), T(StrKey::Trade_Sell) };
        for (u32 t = 0; t < 2; ++t) {
            const Rect r = layout_.menuTab(t, 2);
            const int id = ui_.pushInteractiveRect(
                r, [this, t]() { tradeCtx.tab = (int)t; });
            const bool pressed  = ui_.isInteractivePressed(id);
            const bool selected = ((u32)tradeCtx.tab == t);
            ui_.rect(r.x, r.y, r.w, r.h,
                     pressed ? theme::Accent
                             : (selected ? theme::PanelRaised : theme::Panel));
            ui_.rectOutline(r.x, r.y, r.w, r.h,
                            layout_.dp(selected ? theme::STROKE_SELECTED_DP
                                                : theme::STROKE_DP),
                            selected ? theme::Accent : theme::Stroke);
            const f32 tw = ui_.textWidth(names[t], theme::TEXT_BODY);
            ui_.text(names[t], r.x + (r.w - tw) * 0.5f,
                     r.y + (r.h - ui_.textHeight(theme::TEXT_BODY)) * 0.5f,
                     theme::TEXT_BODY,
                     pressed ? theme::Ink : theme::TextPrimary);
        }
    }

    // Золото здесь не печатается: оно уже стоит в столбце HUD, а тот
    // виден и из меню. Две одинаковые цифры в разных углах — не
    // забота, а лишний вопрос «почему их две».

    const Rect listArea = layout_.menuBelowTabs();

    auto* reg = player.registryHandle();
    auto* tinv = reg
        ? reg->get<trade::TradeInventory>((ecs::Entity)tradeCtx.traderEntity)
        : nullptr;

    // Одна сетка на обе вкладки.
    //
    // Здесь стояли числа `cellW = 140`, `cellH = 90`, `cols = 6` — в
    // сырых пикселях, то есть 840 точек ширины независимо от экрана.
    // На узком телефоне последние столбцы уходили за край, на
    // планшете половина ширины пустовала. Оба списка показывают одно
    // и то же — предмет, количество и цену, — и мерить их разными
    // числами незачем.
    const u32 cols = layout_.colsForWidth(listArea,
                                          HudLayout::TRADE_CARD_W_DP);
    const auto grid = layout_.cardGrid(listArea, cols,
                                       HudLayout::TRADE_CARD_H_DP);

    // Карточка сделки.
    //
    // Отказ рисуется тускло и С ПРИЧИНОЙ. Нажатие, которое ничего не
    // делает, читается как поломка игры, а не как «этого он не
    // берёт»; причину берём у самой сделки, чтобы экран и касса
    // говорили одно и то же.
    auto drawCard = [&](const Rect& rr, u16 itemId, u32 count,
                        const trade::Quote& q, bool pressed) {
        const bool ok = (q.result == trade::TradeResult::Ok);

        ui_.rect(rr.x, rr.y, rr.w, rr.h,
                 !ok ? theme::Panel
                     : (pressed ? theme::Accent : theme::PanelRaised));
        ui_.rectOutline(rr.x, rr.y, rr.w, rr.h,
                        layout_.dp(theme::STROKE_DP), theme::Stroke);

        // Значок в полвысоты, а не во всю: во всю он отнимал у имени
        // столько ширины, что оно обрезалось.
        const f32 pad  = layout_.dp(theme::SPACE_S_DP);
        const f32 icon = rr.h * 0.5f;
        itemIcon(ui_, itemId, rr.x + rr.w - pad - icon,
                     rr.y + (rr.h - icon) * 0.5f, icon,
                     ok ? theme::TextPrimary : theme::TextDisabled);

        const f32 textW = rr.w - pad * 3.f - icon;

        char lbl[96];
        std::snprintf(lbl, sizeof(lbl), "%s x%u",
                      cfg::tr(items::items().name(itemId)), (unsigned)count);
        ui_.text(fitText(lbl, textW, theme::TEXT_LABEL),
                 rr.x + pad, rr.y + pad, theme::TEXT_LABEL,
                 pressed ? theme::Ink
                         : (ok ? theme::TextPrimary : theme::TextDisabled));

        // Вторая строка: цена, если сделка возможна, иначе причина
        // отказа. Цена без сделки — обещание, которого не будет.
        const f32 line2 = rr.y + rr.h - pad
                        - ui_.textHeight(theme::TEXT_CAPTION);
        const std::string line = ok
            ? std::string(cfg::trf("%u gold", (unsigned)q.unitPrice))
            : std::string(trade::statusString(q.result));
        ui_.text(fitText(line, textW, theme::TEXT_CAPTION),
                 rr.x + pad, line2, theme::TEXT_CAPTION,
                 ok ? (pressed ? theme::Ink : theme::Accent)
                    : theme::TextDisabled);
    };

    // Сколько рядов вышло — столько и прокручивается. Ряд на краю
    // виден частью: карточки обрезаны по области списка
    // (UiContext::setClip) и на вкладки и пояс не ложатся.
    u32 shown = 0;
    auto place = [&](u32 index, Rect& out) {
        const u32 c = cols ? (index % cols) : 0;
        const u32 r = cols ? (index / cols) : 0;
        out = grid.at(c, r);
        out.y -= tradeScroll.offset;
        return out.y < listArea.y + listArea.h && out.y + out.h > listArea.y;
    };

    ui_.setClip(listArea);
    if (tradeCtx.tab == 0) {
        // ---- Ассортимент торговца ----
        //
        // Здесь стояла строка-заглушка «(BUY list from trader)»:
        // купить было физически не за что нажать, хотя и цены, и
        // запас, и обработчик покупки уже были написаны.
        if (!tinv || tinv->entries.empty()) {
            ui_.clearClip();
            ui_.text(T(StrKey::Trade_NothingToBuy), listArea.x, listArea.y,
                     theme::TEXT_BODY, theme::TextSecondary);
            return;
        }

        for (const auto& e : tinv->entries) {
            // Сколько есть — склад деревни сверх её запаса (trade.h).
            const u32 stock = e.isBuyable
                ? trade::available(*reg, (ecs::Entity)tradeCtx.traderEntity, e.itemId) : 0;
            if (stock == 0) continue;

            Rect rr{};
            const bool visible = place(shown, rr);
            ++shown;
            if (!visible) continue;

            const u16 itemId = e.itemId;
            const auto q = trade::quoteBuy(*reg, player.entity(),
                                           (ecs::Entity)tradeCtx.traderEntity,
                                           itemId, 1);

            const bool ok = (q.result == trade::TradeResult::Ok);
            const int ri = ui_.pushInteractiveRect(rr, [this, itemId, ok]() {
                tradeCtx.selectedIdx = (i32)itemId;
                tradeCtx.selCount = 1;
                if (ok) act(tradeAction(player::ScreenActionKind::TradeBuy, itemId, 1));
            });
            drawCard(rr, itemId, stock, q, ui_.isInteractivePressed(ri));
        }

        if (shown == 0) {
            ui_.text(T(StrKey::Trade_NothingToBuy), listArea.x, listArea.y,
                     theme::TEXT_BODY, theme::TextSecondary);
        }
    } else {
        // ---- Что несёт игрок ----
        //
        // ВСЁ, что несёт: раньше рисовались четыре ряда по шесть, то
        // есть двадцать четыре ячейки из двадцати семи, — последние
        // три предмета сумки продать было нельзя вовсе. Пояс тоже
        // предлагается: добыча часто едет именно там, и отказывать ей
        // молча незачем.
        for (u32 i = 0; i < items::INV_MAIN_SLOTS + items::INV_HOTBAR_SLOTS; ++i) {
            const u32 slotIdx = (i < items::INV_MAIN_SLOTS)
                ? items::INV_MAIN_OFFSET + i
                : items::INV_HOTBAR_OFFSET + (i - items::INV_MAIN_SLOTS);
            const auto& s = inv->at(slotIdx);
            if (s.empty()) continue;

            Rect rr{};
            const bool visible = place(shown, rr);
            ++shown;
            if (!visible) continue;

            const u16 itemId = s.itemId;
            const u32 have   = s.count;
            const auto q = reg
                ? trade::quoteSell(*reg, player.entity(),
                                   (ecs::Entity)tradeCtx.traderEntity,
                                   itemId, 1)
                : trade::Quote{};

            const bool ok = (q.result == trade::TradeResult::Ok);
            const int ri = ui_.pushInteractiveRect(rr, [this, itemId, ok]() {
                tradeCtx.selectedIdx = (i32)itemId;
                tradeCtx.selCount = 1;
                if (ok) act(tradeAction(player::ScreenActionKind::TradeSell, itemId, 1));
            });
            drawCard(rr, itemId, have, q, ui_.isInteractivePressed(ri));
        }

        if (shown == 0) {
            ui_.text(cfg::tr("Nothing to sell"), listArea.x, listArea.y,
                     theme::TEXT_BODY, theme::TextSecondary);
        }
    }

    ui_.clearClip();

    const u32 rows = cols ? (shown + cols - 1) / cols : 0;
    tradeScroll.setContentHeight(rows ? (f32)rows * grid.rowStride() - grid.gap : 0.f,
                                 listArea.h);
    feedScrollDrag(tradeScroll, listArea);
}

// ============================================================
// Enchant Altar
// ============================================================
void UiSystem::drawEnchantScreen(player::Player& player) {
    drawMenuBackdrop(cfg::tr("ENCHANT ALTAR"));

    drawCloseButton([this]() { closeToPrevious(); });

    auto* inv = player.inventory();
    auto* wal = player.wallet();
    if (!inv) return;

    const Rect body     = layout_.menuBelowTabs();
    const Rect listArea = layout_.paneLeftIn(body);
    const Rect pane     = layout_.paneRightIn(body);
    const f32 rowH   = layout_.dp(theme::TOUCH_REGULAR_DP);
    const f32 rowGap = layout_.dp(theme::SPACE_S_DP);
    const f32 pad    = layout_.dp(theme::PANEL_PAD_DP);

    // Что в руках и сколько золота — одной строкой над панелями, а
    // не по постоянным (40, 110) и (screenW - 40, 24): там они
    // ложились на полосы ресурсов и на кнопку закрытия. Одной, а не
    // двумя половинами: правая половина приходится ровно на столбец
    // навигации.
    {
        const Rect r = layout_.menuTab(0, 1);
        const f32 ty = r.y + (r.h - ui_.textHeight(theme::TEXT_LABEL)) * 0.5f;
        const auto& wdef = combat::weapons().get(player.equipped.weaponId);

        char line[192];
        int at = std::snprintf(line, sizeof(line), "%s %s",
                               cfg::tr("Equipped:"),
                               wdef.name ? cfg::tr(wdef.name) : "-");
        if (player.equipped.enchant.id != combat::EnchantmentId::None) {
            char ench[64];
            std::snprintf(ench, sizeof(ench), cfg::tr("Enchant: %s Lv%u"),
                          combat::enchantmentName(player.equipped.enchant.id),
                          player.equipped.enchant.level);
            at += std::snprintf(line + at, sizeof(line) - (usize)at,
                                "   %s", ench);
        }
        if (wal) {
            char gbuf[32];
            wal->format(gbuf, sizeof(gbuf));
            std::snprintf(line + at, sizeof(line) - (usize)at, "   %s", gbuf);
        }
        ui_.text(line, r.x, ty, theme::TEXT_LABEL, theme::TextPrimary);
    }

    const auto& recipes = world::enchantRecipes().all();
    const i32 total = (i32)recipes.size();
    // Как у ремесла: окно — вся область, края строк режутся.
    enchantScroll.setContentHeight((f32)total * (rowH + rowGap) - rowGap,
                                   listArea.h);
    feedScrollDrag(enchantScroll, listArea);

    const i32 start = (i32)(enchantScroll.offset / (rowH + rowGap));

    ui_.setClip(listArea);
    for (i32 i = 0; (start + i) < total; ++i) {
        const i32 idxR = start + i;
        const auto& r = recipes[(usize)idxR];

        Rect rr = layout_.paneRowIn(listArea, (u32)i);
        rr.y -= (enchantScroll.offset - (f32)start * (rowH + rowGap));
        if (rr.y >= listArea.y + listArea.h) break;

        const bool isSel = (enchantCtx.selectedIdx == idxR);
        int idx = ui_.pushInteractiveRect(rr, [this, idxR]() {
            enchantCtx.selectedIdx = idxR;
        });
        const bool pressed = ui_.isInteractivePressed(idx);

        // Как строка ремесла: плашка темы, выбранная — рамкой акцента.
        ui_.rect(rr.x, rr.y, rr.w, rr.h, pressed ? theme::Accent : theme::PanelRaised);
        ui_.rectOutline(rr.x, rr.y, rr.w, rr.h,
                        layout_.dp(isSel ? theme::STROKE_SELECTED_DP : theme::STROKE_DP),
                        isSel ? theme::Accent : theme::Stroke);
        const UiColor main = pressed ? theme::Ink : theme::TextPrimary;
        const UiColor sub  = pressed ? theme::Ink : theme::TextSecondary;

        const f32 tx = rr.x + layout_.dp(theme::SPACE_M_DP);
        f32 ty = rr.y + layout_.dp(theme::SPACE_XS_DP);

        ui_.text(r.name ? cfg::tr(r.name) : "?", tx, ty, theme::TEXT_LABEL, main);
        ty += ui_.textHeight(theme::TEXT_LABEL) + layout_.dp(theme::SPACE_XS_DP);

        char cost[64];
        std::snprintf(cost, sizeof(cost), cfg::tr("%u gold"), r.goldCost);
        ui_.text(cost, tx, ty, theme::TEXT_CAPTION, pressed ? theme::Ink : theme::Accent);
        ty += ui_.textHeight(theme::TEXT_CAPTION)
            + layout_.dp(theme::SPACE_XS_DP);

        char mats[192] = {};
        for (usize k = 0; k < r.materials.size(); ++k) {
            const auto& m = r.materials[k];
            char piece[64];
            std::snprintf(piece, sizeof(piece), "%sx%u ",
                          items::items().name(m.itemId), (unsigned)m.count);
            std::strncat(mats, piece, sizeof(mats) - std::strlen(mats) - 1);
        }
        ui_.text(mats, tx, ty, theme::TEXT_CAPTION, sub);
    }
    ui_.clearClip();

    // Правая панель — что выбрано и кнопка «зачаровать».
    {
        ui_.rect(pane.x, pane.y, pane.w, pane.h, theme::Panel);
        ui_.rectOutline(pane.x, pane.y, pane.w, pane.h,
                        layout_.dp(theme::STROKE_DP), theme::Stroke);

        const f32 px = pane.x + pad;
        const f32 py = pane.y + pad;

        if (enchantCtx.selectedIdx >= 0 &&
            enchantCtx.selectedIdx < total)
        {
            const auto& r = recipes[(usize)enchantCtx.selectedIdx];
            ui_.text(r.name ? cfg::tr(r.name) : "?", px, py,
                     theme::TEXT_TITLE, theme::TextPrimary);

            // Зачарование необратимо: оно тратит предмет и золото и
            // насовсем меняет оружие. Такое спрашивает.
            const Rect cr = layout_.primaryActionIn(pane);
            const char* label = r.name ? cfg::tr(r.name) : cfg::tr("ENCHANT");
            drawButton(cr, cfg::tr("ENCHANT"), ButtonTone::Primary, true,
                       [this, i = enchantCtx.selectedIdx, label]() {
                           askConfirm(label, label, [this, i]() {
                               player::ScreenAction a;
                               a.kind = player::ScreenActionKind::Enchant; a.recipe = (u32)i;
                               act(a);
                           });
                       });
        } else {
            ui_.text(cfg::tr("Select a recipe"), px, py, theme::TEXT_BODY,
                     theme::TextSecondary);
        }
    }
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
    const Rect r = layout_.closeButton();
    // Открытие экрана щёлкало, закрытие — нет: uiBack() был написан и
    // ни разу не позван. Здесь единственная кнопка закрытия на все
    // экраны, поэтому звук ставится один раз и на все сразу.
    const int idx = ui_.pushInteractiveRect(
        r, [close = std::move(onClose)]() {
            audio::events().uiBack();
            if (close) close();
        });
    const bool pressed = ui_.isInteractivePressed(idx);

    ui_.rect(r.x, r.y, r.w, r.h, pressed ? theme::Danger : theme::PanelRaised);
    ui_.rectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::STROKE_DP),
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
    askConfirm(T(StrKey::Menu_Quit), T(StrKey::Menu_Quit),
               [this]() { if (onQuit) onQuit(); });
}

void UiSystem::drawConfirm() {
    if (!confirm.active) return;

    ui_.rect(0, 0, (f32)screenW_, (f32)screenH_,
             withAlpha(theme::Ink, theme::ALPHA_SCRIM));
    ui_.pushInteractiveRect({ 0.f, 0.f, (f32)screenW_, (f32)screenH_ },
                            [](){});   // глушитель, намеренно пустой

    const Rect p = layout_.confirmPanel();
    ui_.rect(p.x, p.y, p.w, p.h, theme::Panel);
    ui_.rectOutline(p.x, p.y, p.w, p.h,
                    layout_.dp(theme::STROKE_SELECTED_DP), theme::Danger);

    if (confirm.question) {
        const f32 tw = ui_.textWidth(confirm.question, theme::TEXT_TITLE);
        ui_.text(confirm.question, p.x + (p.w - tw) * 0.5f,
                 p.y + layout_.dp(theme::PANEL_PAD_DP),
                 theme::TEXT_TITLE, theme::TextPrimary);
    }

    struct Btn { const char* label; bool danger; };
    const Btn btns[2] = {
        { T(StrKey::Cancel), false },
        { confirm.yesLabel ? confirm.yesLabel : T(StrKey::Ok), true },
    };

    for (u32 i = 0; i < 2; ++i) {
        const Rect r = layout_.confirmButton(i);
        const bool isYes = (i == 1);
        const int idx = ui_.pushInteractiveRect(r, [this, isYes]() {
            auto act = confirm.onYes;
            confirm = Confirm{};
            if (isYes && act) act();
        });
        const bool pressed = ui_.isInteractivePressed(idx);

        const UiColor accent = btns[i].danger ? theme::Danger : theme::Stroke;
        ui_.rect(r.x, r.y, r.w, r.h,
                 pressed ? accent : theme::PanelRaised);
        ui_.rectOutline(r.x, r.y, r.w, r.h,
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

void UiSystem::drawStatusToast() {
    if (notices_.empty()) return;

    const u32 shown = (u32)std::min<usize>(notices_.size(),
                                           theme::NOTIFY_MAX_VISIBLE);
    for (u32 i = 0; i < shown; ++i) {
        const Notice& n = notices_[i];
        const bool high = (n.priority == theme::NotifyPriority::High);

        // Важное — по центру и крупнее, рядовое — снизу. Отличаются
        // не только цветом: место, кегль и длительность.
        const f32 scale = high ? theme::TEXT_DISPLAY
                               : (n.priority == theme::NotifyPriority::Low
                                      ? theme::TEXT_CAPTION : theme::TEXT_BODY);
        const Rect r = layout_.notice(i, high, ui_.textWidth(n.text, scale));

        // Вход и выход — сдвигом и затуханием, в пределах потолка.
        f32 k = 1.f;
        if (n.age < theme::ANIM_TOAST_IN_S)
            k = n.age / theme::ANIM_TOAST_IN_S;
        else if (n.timeLeft < theme::ANIM_TOAST_OUT_S)
            k = n.timeLeft / theme::ANIM_TOAST_OUT_S;
        if (k < 0.f) k = 0.f;
        if (k > 1.f) k = 1.f;

        const f32 slide = (1.f - k) * layout_.dp(12.f);
        const u8  a     = (u8)(255.f * k);

        ui_.rect(r.x, r.y + slide, r.w, r.h,
                 withAlpha(theme::Panel, (u8)(a * 0.94f)));
        ui_.rectOutline(r.x, r.y + slide, r.w, r.h,
                        layout_.dp(high ? theme::STROKE_SELECTED_DP
                                        : theme::STROKE_DP),
                        withAlpha(high ? theme::Accent : theme::Stroke, a));

        const f32 tw = ui_.textWidth(n.text, scale);
        ui_.text(n.text, r.x + (r.w - tw) * 0.5f,
                 r.y + slide + (r.h - ui_.textHeight(scale)) * 0.5f,
                 scale, withAlpha(high ? theme::Accent : theme::TextPrimary, a));
    }
}

void UiSystem::destroy() {
    renderer_.destroy();
}

} // namespace ui
