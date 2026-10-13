/**
 * @file ui_system_craft.cpp
 * @brief Интерфейс, UiSystem: ремесло, торговля, зачарование.
 */
#include "ui_system_internal.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace ui {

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
    // У станка его рецепты — первыми: подошёл к наковальне — видишь,
    // что на ней делают, а не тот же список, что на ходу
    // (docs/audits/UI_UX_AUDIT_V1.md, И24). Порядок внутри — прежний.
    if (nearbyStation != crafting::StationType::None)
        std::stable_partition(available.begin(), available.end(),
                              [this](const crafting::AvailableRecipe& a) {
                                  return a.recipe->station == nearbyStation;
                              });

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
    //
    // `station` — станок рецепта: его имя меткой справа в строке
    // названия, акцентом — если игрок у этого станка. Без метки рецепты
    // станков не отличались от ручных, и что даёт подход к станку,
    // видно не было (И24).
    auto drawRow = [&](const Rect& rr, i32 idx, u16 icon, const char* name,
                       const char* costLine, crafting::CraftStatus status,
                       crafting::StationType station = crafting::StationType::None) {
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
        ui_.cutRect(rr.x, rr.y, rr.w, rr.h, layout_.dp(theme::CHAMFER_CELL_DP), bg);
        if (!canNow && !pressed) hatchDisabled(rr, theme::CHAMFER_CELL_DP);
        ui_.cutRectOutline(rr.x, rr.y, rr.w, rr.h, layout_.dp(theme::CHAMFER_CELL_DP),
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
        // Состав и причина отказа — то, что игрок обязан прочесть:
        // не мельче Label (§9; docs/audits/UI_UX_AUDIT_V1.md, И10).
        const f32 textW = rr.x + rr.w - tx - layout_.dp(theme::SPACE_S_DP);
        f32 nameW = textW;
        if (station != crafting::StationType::None) {
            const char* tag = crafting::stationName(station);
            const f32 tw = ui_.textWidth(tag, theme::TEXT_LABEL);
            const bool here = station == nearbyStation;
            ui_.text(tag, rr.x + rr.w - layout_.dp(theme::SPACE_S_DP) - tw, ty,
                     theme::TEXT_LABEL, pressed ? theme::Ink
                                       : here ? theme::Accent : theme::TextSecondary);
            nameW = std::max(0.f, textW - tw - layout_.dp(theme::SPACE_M_DP));
        }
        ui_.text(name, tx, ty, ui_.fitScale(name, nameW, theme::TEXT_LABEL), main);
        ty += ui_.textHeight(theme::TEXT_LABEL) + layout_.dp(theme::SPACE_XS_DP);
        ui_.text(costLine, tx, ty, ui_.fitScale(costLine, textW, theme::TEXT_LABEL), sub);
        ty += ui_.textHeight(theme::TEXT_LABEL)
            + layout_.dp(theme::SPACE_XS_DP);
        if (!canNow) {
            // «Нужен станок» — с его именем: какой, иначе не узнать.
            char whyBuf[96];
            const char* why = crafting::statusString(status);
            if (status == crafting::CraftStatus::MissingStation &&
                station != crafting::StationType::None) {
                std::snprintf(whyBuf, sizeof(whyBuf), cfg::tr("Requires station: %s"),
                              crafting::stationName(station));
                why = whyBuf;
            }
            ui_.text(why, tx, ty, ui_.fitScale(why, textW, theme::TEXT_LABEL),
                     pressed ? theme::Ink : theme::Danger);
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
        drawRow(rr, idx, r.output.itemId, outName, costLine, ar.status, r.station);
    }
    ui_.clearClip();

    // Строка материала в правой панели: значок, имя, «нужно N, есть M».
    //
    // Было «Дерево 12 / 1»: какое число — сколько есть, а какое —
    // сколько нужно, приходилось угадывать (docs/audits/UI_UX_AUDIT_V1.md,
    // И23). Теперь оба названы словами; не влезает — переносится.
    const Rect act = layout_.primaryAction();
    auto materialLine = [&](f32 px, f32& py, u16 itemId, u32 need) {
        // Ниже кнопки действия материалы не пишем: она стоит на своём
        // месте у низа панели, и список, доехав до неё, уходил бы под
        // неё.
        if (py + ui_.textHeight(theme::TEXT_LABEL) > act.y) return;
        const u32 have = inv->countOf(itemId);
        char line[160];
        std::snprintf(line, sizeof(line), cfg::tr("%s: need %u, have %u"),
                      items::items().name(itemId), (unsigned)need, (unsigned)have);
        const f32 smallS = ui_.textHeight(theme::TEXT_LABEL) * 1.4f;
        itemIcon(ui_, itemId, px + layout_.dp(theme::SPACE_S_DP),
                     py - (smallS - ui_.textHeight(theme::TEXT_LABEL)) * 0.5f,
                     smallS, COL_WHITE);
        const f32 tx = px + layout_.dp(theme::SPACE_S_DP) * 2.f + smallS;
        const f32 h = ui_.textWrapped(line, tx, py, pane.x + pane.w - pad - tx,
                                      theme::TEXT_LABEL,
                                      have >= need ? theme::TextPrimary : theme::Danger);
        py += h + layout_.dp(theme::SPACE_S_DP);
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
        ui_.cutRect(pane.x, pane.y, pane.w, pane.h, layout_.dp(theme::CHAMFER_PANEL_DP), theme::Panel);
        ui_.cutRectOutline(pane.x, pane.y, pane.w, pane.h, layout_.dp(theme::CHAMFER_PANEL_DP),
                        layout_.dp(theme::STROKE_DP), theme::Stroke);

        const f32 px = pane.x + pad;
        f32 py = pane.y + pad;
        // Строки сведений — Label в ширину панели, с переносом по
        // словам: игрок обязан их прочесть (§9), а «Инструмент: … или
        // лучше» на 1280x720 уходила за рамку, сжатая же до пикселя
        // шрифта — не читалась (docs/audits/UI_UX_AUDIT_V1.md, И10).
        const f32 lineW = pane.x + pane.w - pad - px;
        auto paneLine = [&](const char* s, UiColor c) {
            py += ui_.textWrapped(s, px, py, lineW, theme::TEXT_LABEL, c)
                + layout_.dp(theme::SPACE_S_DP);
        };

        if (selectedRecipeIdx >= 0 && selectedRecipeIdx < nRep) {
            // ---- Починка ----
            const auto& o = repairs[(usize)selectedRecipeIdx];
            paneTitle(px, py, o.itemId, items::items().name(o.itemId));

            const u16 maxD = items::items().get(o.itemId).maxDurability;
            char dur[96];
            std::snprintf(dur, sizeof(dur), cfg::tr("Durability %u / %u"),
                          (unsigned)(maxD - std::min(o.wear, maxD)), (unsigned)maxD);
            paneLine(dur, o.wear >= maxD ? theme::Danger : theme::TextSecondary);
            if (o.slot == crafting::REPAIR_HAND)
                paneLine(cfg::tr("In hand"), theme::TextSecondary);
            if (o.station != crafting::StationType::None) {
                char where[96];
                std::snprintf(where, sizeof(where), cfg::tr("At: %s"),
                              crafting::stationName(o.station));
                paneLine(where, o.status == crafting::CraftStatus::MissingStation
                                    ? theme::Danger : theme::TextSecondary);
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
            paneLine(lvlBuf, theme::TextSecondary);

            // Где делают — если не руками.
            if (r.station != crafting::StationType::None) {
                char stBuf[96];
                std::snprintf(stBuf, sizeof(stBuf), cfg::tr("Station: %s"),
                              crafting::stationName(r.station));
                paneLine(stBuf, ar.status == crafting::CraftStatus::MissingStation
                                    ? theme::Danger : theme::TextSecondary);
            }

            // Чем работают: инструмент не тратится, но без него никак.
            if (r.tool != world::Tool::None) {
                char toolBuf[128];
                std::snprintf(toolBuf, sizeof(toolBuf), cfg::tr("Tool: %s or better"),
                              items::items().name(items::simplestTool(r.tool, r.toolTier)));
                paneLine(toolBuf, ar.status == crafting::CraftStatus::MissingTool
                                      ? theme::Danger : theme::TextSecondary);
            }
            // Что умеет инструмент — прямо в рецепте: делая кирку,
            // хочется знать, возьмёт ли она руду.
            const items::ItemDef& od = items::items().get(r.output.itemId);
            if (od.maxDurability > 0) {
                char dur[64];
                std::snprintf(dur, sizeof(dur), cfg::tr("Durability: %u"),
                              (unsigned)od.maxDurability);
                paneLine(dur, theme::TextSecondary);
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
            ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
                     pressed ? theme::Accent
                             : (selected ? theme::PanelRaised : theme::Panel));
            ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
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

        ui_.cutRect(rr.x, rr.y, rr.w, rr.h, layout_.dp(theme::CHAMFER_CELL_DP),
                 !ok ? theme::Panel
                     : (pressed ? theme::Accent : theme::PanelRaised));
        ui_.cutRectOutline(rr.x, rr.y, rr.w, rr.h, layout_.dp(theme::CHAMFER_CELL_DP),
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
                        - ui_.textHeight(theme::TEXT_LABEL);
        const std::string line = ok
            ? std::string(cfg::trf("%u gold", (unsigned)q.unitPrice))
            : std::string(trade::statusString(q.result));
        ui_.text(fitText(line, textW, theme::TEXT_LABEL),
                 rr.x + pad, line2, theme::TEXT_LABEL,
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
            // Книгу, которая уже есть, не предлагают вовсе: карточка
            // «уже есть» была бы лишней строкой на каждый заход.
            if (!e.fromStock) {
                const books::BookId b = books::bookRegistry().byItem(e.itemId);
                if (b != books::BOOK_NONE && books::owns(*reg, player.entity(), b)) continue;
            }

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
        ui_.cutRect(rr.x, rr.y, rr.w, rr.h, layout_.dp(theme::CHAMFER_CELL_DP), pressed ? theme::Accent : theme::PanelRaised);
        ui_.cutRectOutline(rr.x, rr.y, rr.w, rr.h, layout_.dp(theme::CHAMFER_CELL_DP),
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
        // Цена и состав — не мельче Label (И10), в ширину строки.
        const f32 rowTextW = rr.x + rr.w - tx - layout_.dp(theme::SPACE_S_DP);
        ui_.text(cost, tx, ty, ui_.fitScale(cost, rowTextW, theme::TEXT_LABEL),
                 pressed ? theme::Ink : theme::Accent);
        ty += ui_.textHeight(theme::TEXT_LABEL)
            + layout_.dp(theme::SPACE_XS_DP);

        char mats[192] = {};
        for (usize k = 0; k < r.materials.size(); ++k) {
            const auto& m = r.materials[k];
            char piece[64];
            std::snprintf(piece, sizeof(piece), "%sx%u ",
                          items::items().name(m.itemId), (unsigned)m.count);
            std::strncat(mats, piece, sizeof(mats) - std::strlen(mats) - 1);
        }
        ui_.text(mats, tx, ty, ui_.fitScale(mats, rowTextW, theme::TEXT_LABEL), sub);
    }
    ui_.clearClip();

    // Правая панель — что выбрано и кнопка «зачаровать».
    {
        ui_.cutRect(pane.x, pane.y, pane.w, pane.h, layout_.dp(theme::CHAMFER_PANEL_DP), theme::Panel);
        ui_.cutRectOutline(pane.x, pane.y, pane.w, pane.h, layout_.dp(theme::CHAMFER_PANEL_DP),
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
            // Подсказка — в ширину панели: «Выберите зачарование» длиннее
            // прежнего «рецепта», и на 640x360 уходила за край.
            const char* hint = cfg::tr("Select an enchantment");
            ui_.text(hint, px, py,
                     ui_.fitScale(hint, pane.x + pane.w - px - pad, theme::TEXT_BODY),
                     theme::TextSecondary);
        }
    }
}

} // namespace ui
