/**
 * @file ui_system_craft.cpp
 * @brief Интерфейс, UiSystem: ремесло, торговля, зачарование.
 */
#include "ui_system_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace ui {

/// Сколько строк дела вещи-итога пишет панель ремесла (UIC-005).
constexpr usize CRAFT_STAT_LINES = 2;

namespace {
/// Клетка сетки ремесла: значок вещи, которую можно сделать.
constexpr f32 CRAFT_CELL_DP = 64.f;
} // namespace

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

    // В сетке — только то, что можно сделать прямо сейчас: материалы,
    // станок рядом, уровень, инструмент — всё есть; починка — так же
    // (решение автора 13 октября 2026). Что из чего делают — в книге
    // рецептов (books/book.h), а не здесь.
    std::vector<crafting::AvailableRecipe> available;
    crafting::gatherAvailable(ctx, available);
    available.erase(std::remove_if(available.begin(), available.end(),
                                   [](const crafting::AvailableRecipe& a) {
                                       return a.status != crafting::CraftStatus::Ok;
                                   }),
                    available.end());
    // У станка его рецепты — первыми: подошёл к наковальне — видишь,
    // что на ней делают (docs/audits/UI_UX_AUDIT_V1.md, И24). Порядок
    // внутри — прежний.
    if (nearbyStation != crafting::StationType::None)
        std::stable_partition(available.begin(), available.end(),
                              [this](const crafting::AvailableRecipe& a) {
                                  return a.recipe->station == nearbyStation;
                              });

    // Починка — в той же сетке, первыми клетками: поношенное видно
    // сразу, как открыл ремесло, и отдельной вкладки искать не надо.
    std::vector<crafting::RepairOption> repairs;
    crafting::gatherRepairs(ctx, repairs);
    repairs.erase(std::remove_if(repairs.begin(), repairs.end(),
                                 [](const crafting::RepairOption& o) {
                                     return o.status != crafting::CraftStatus::Ok;
                                 }),
                  repairs.end());
    const i32 nRep = (i32)repairs.size();
    const i32 total = nRep + (i32)available.size();

    // Выбор держится за вещью: сделали последнее — клетка ушла, и
    // выбор не перескакивает на соседнюю.
    auto pickOf = [&](i32 idx) -> u32 {
        if (idx < 0 || idx >= total) return 0u;
        if (idx < nRep) return CRAFT_PICK_REPAIR | (u32)(repairs[(usize)idx].slot + 2);
        return (u32)available[(usize)(idx - nRep)].recipe->id;
    };
    if (craftPick_ != 0) {
        selectedRecipeIdx = -1;
        for (i32 i = 0; i < total; ++i)
            if (pickOf(i) == craftPick_) { selectedRecipeIdx = i; break; }
        if (selectedRecipeIdx < 0) craftPick_ = 0;
    } else if (selectedRecipeIdx >= total) {
        selectedRecipeIdx = -1;
    }

    // ---- Книга рецептов ----
    //
    // Есть она — открыть её можно и отсюда: на полке — сразу, в сумке —
    // прочитать (и она уйдёт на полку).
    craftBook_ = Rect{};
    auto* reg = player.registryHandle();
    const u16 bookItem = books::bookRegistry().get(books::BOOK_RECIPES).item;
    const auto* lib = reg ? reg->get<books::Library>(player.entity()) : nullptr;
    const bool onShelf = lib && lib->has(books::BOOK_RECIPES);
    const i32 bagSlot = (!onShelf && bookItem) ? inv->findItem(bookItem) : -1;
    const bool haveBook = onShelf || bagSlot >= 0;
    auto openRecipes = [this, onShelf, bagSlot]() {
        if (onShelf) { openBook(books::BOOK_RECIPES); return; }
        if (bagSlot < 0) return;
        player::ScreenAction a;
        a.kind = player::ScreenActionKind::UseItem;
        a.slot = (u32)bagSlot;
        act(a);
    };
    if (haveBook) {
        const Rect c = layout_.closeButton();
        craftBook_ = { c.x - c.w - layout_.dp(theme::SPACE_S_DP), c.y, c.w, c.h };
        drawButton(craftBook_, "", ButtonTone::Normal, true, openRecipes);
        const f32 s = craftBook_.h * 0.72f;
        itemIcon(ui_, bookItem, craftBook_.x + (craftBook_.w - s) * 0.5f,
                 craftBook_.y + (craftBook_.h - s) * 0.5f, s, COL_WHITE);
    }

    // Сетка слева, подробности справа — список сменила сетка (поручение
    // автора 13 октября 2026), правая панель осталась.
    const Rect listArea = layout_.paneLeft();
    const Rect pane     = layout_.paneRight();
    const f32 pad = layout_.dp(theme::PANEL_PAD_DP);
    const f32 gap = layout_.dp(theme::SPACE_S_DP);
    const f32 want = layout_.dp(CRAFT_CELL_DP);
    const u32 cols = (u32)std::max(1.f, std::floor((listArea.w + gap) / (want + gap)));
    const f32 cell = (listArea.w - gap * (f32)(cols - 1)) / (f32)cols;
    const u32 rows = ((u32)total + cols - 1u) / cols;
    craftScroll.setContentHeight(rows ? (f32)rows * (cell + gap) - gap : 0.f, listArea.h);
    // Сетка листается и пальцем: перетаскивание у Scroll.
    feedScrollDrag(craftScroll, listArea);

    craftCells_.assign((usize)total, Rect{});
    ui_.setClip(listArea);
    for (i32 i = 0; i < total; ++i) {
        const u32 c = (u32)i % cols, r = (u32)i / cols;
        const Rect rr{ listArea.x + (f32)c * (cell + gap),
                       listArea.y + (f32)r * (cell + gap) - craftScroll.offset, cell, cell };
        craftCells_[(usize)i] = rr;
        // На краях клетки видны частью; целиком невидимые — мимо.
        if (rr.y >= listArea.y + listArea.h || rr.y + rr.h <= listArea.y) continue;

        const bool isSel = selectedRecipeIdx == i;
        const u32 pick = pickOf(i);
        const int ri = ui_.pushInteractiveRect(rr, [this, i, pick]() {
            selectedRecipeIdx = i;
            craftPick_ = pick;
        });
        const bool pressed = ui_.isInteractivePressed(ri);
        const f32 cut = layout_.dp(theme::CHAMFER_CELL_DP);
        ui_.cutRect(rr.x, rr.y, rr.w, rr.h, cut, pressed ? theme::Accent : theme::PanelRaised);
        ui_.cutRectOutline(rr.x, rr.y, rr.w, rr.h, cut,
                           layout_.dp(isSel ? theme::STROKE_SELECTED_DP : theme::STROKE_DP),
                           isSel ? theme::Accent : theme::Stroke);

        const u16 icon = i < nRep ? repairs[(usize)i].itemId
                                  : available[(usize)(i - nRep)].recipe->output.itemId;
        const f32 is = cell * 0.66f;
        itemIcon(ui_, icon, rr.x + (cell - is) * 0.5f, rr.y + (cell - is) * 0.5f, is, COL_WHITE);

        const f32 inset = layout_.dp(theme::SPACE_XS_DP);
        if (i < nRep) {
            // Починка — полосой износа внизу клетки: что её ждёт, видно
            // без подписи.
            const auto& o = repairs[(usize)i];
            const u16 maxD = items::items().get(o.itemId).maxDurability;
            const f32 left = maxD ? (f32)(maxD - std::min(o.wear, maxD)) / (f32)maxD : 0.f;
            const f32 bh = layout_.dp(3.f);
            const f32 by = rr.y + rr.h - bh - inset;
            ui_.rect(rr.x + inset, by, rr.w - inset * 2.f, bh, theme::Ink);
            ui_.rect(rr.x + inset, by, (rr.w - inset * 2.f) * left, bh, theme::Danger);
        } else {
            // Сколько выйдет — в углу: из полена выходят четыре палки.
            const auto& r = *available[(usize)(i - nRep)].recipe;
            if (r.output.count > 1) {
                char n[16];
                std::snprintf(n, sizeof(n), "x%u", (unsigned)r.output.count);
                const f32 nw = ui_.textWidth(n, theme::TEXT_CAPTION);
                ui_.text(n, rr.x + rr.w - inset - nw,
                         rr.y + rr.h - inset - ui_.textHeight(theme::TEXT_CAPTION),
                         theme::TEXT_CAPTION, pressed ? theme::Ink : theme::TextPrimary);
            }
            // Рецепт станка, у которого стоишь, — уголком акцента.
            if (r.station != crafting::StationType::None && r.station == nearbyStation)
                ui_.rect(rr.x + inset, rr.y + inset, layout_.dp(6.f), layout_.dp(6.f),
                         theme::Accent);
        }
    }
    ui_.clearClip();

    // Пусто — не «список пуст», а что делать: книга рецептов скажет,
    // что из чего делают, и где её взять.
    if (total == 0) {
        const char* hint = haveBook
            ? cfg::tr("Nothing to make right now. The Book of Recipes tells what is made of what.")
            : cfg::tr("Nothing to make right now. The Book of Recipes tells what is made of what: "
                      "any village elder sells it.");
        f32 y = listArea.y;
        y += ui_.textWrapped(hint, listArea.x, y, listArea.w, theme::TEXT_BODY,
                             theme::TextSecondary);
        if (haveBook) {
            y += layout_.dp(theme::SPACE_M_DP);
            const Rect btn{ listArea.x, y, std::min(listArea.w, layout_.dp(320.f)),
                            layout_.dp(theme::TOUCH_REGULAR_DP) };
            drawButton(btn, cfg::tr("BOOK OF RECIPES"), ButtonTone::Primary, true, openRecipes);
        }
    }

    // Строка материала в правой панели: значок, имя, «нужно N, есть M».
    //
    // Было «Дерево 12 / 1»: какое число — сколько есть, а какое —
    // сколько нужно, приходилось угадывать (docs/audits/UI_UX_AUDIT_V1.md,
    // И23). Теперь оба названы словами; не влезает — переносится.
    const Rect act = layout_.primaryAction();
    // Есть — вместе с тем, что идёт за материал наравне с ним
    // (crafting::ingredientCount), и подпись называет и его: «Камень
    // (или застывшая лава)» — иначе лава в счёте была бы загадкой.
    auto materialLine = [&](f32 px, f32& py, u16 itemId, u32 need) {
        // Ниже кнопки действия материалы не пишем: она стоит на своём
        // месте у низа панели, и список, доехав до неё, уходил бы под
        // неё.
        if (py + ui_.textHeight(theme::TEXT_LABEL) > act.y) return;
        const u32 have = crafting::ingredientCount(*inv, itemId);
        char line[160];
        std::snprintf(line, sizeof(line), cfg::tr("%s: need %u, have %u"),
                      crafting::ingredientLabel(itemId).c_str(), (unsigned)need, (unsigned)have);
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
            // Что вещь-итог даёт в деле — главное из строк карточки сумки
            // (UIC-005): выбирая, что ковать, сравнивают урон и ступень, а
            // не названия. Две первые — урон с темпом и досягаемость,
            // ступень инструмента, что возвращает; остальное — в карточке:
            // на 640×360 больше строк вытеснили бы «Создать».
            const std::vector<std::string> stats = itemStatLines(od);
            for (usize i = 0; i < stats.size() && i < CRAFT_STAT_LINES; ++i)
                paneLine(stats[i].c_str(), theme::TextSecondary);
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
        } else if (total > 0) {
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

    // Кошелёк — в строке заголовка, слева от кнопки закрытия, как в
    // сумке (VIS-003): золото HUD под меню не рисуется, и торговля без
    // этой строки не говорила, на что хватает. Не влезает между
    // заголовком и кнопкой — мельче; совсем тесно — не рисуется, но
    // карточка без денег всё равно скажет «не хватает золота».
    {
        char gold[32];
        wal->format(gold, sizeof(gold));
        const Rect t = layout_.menuTitle();
        const Rect c = layout_.closeButton();
        const f32 gap = layout_.dp(theme::SPACE_M_DP);
        const f32 x0 = (titleTextRight_ >= 0.f ? titleTextRight_ : t.x) + gap;
        const f32 room = c.x - gap - x0;
        const f32 gs = ui_.fitScale(gold, room, theme::TEXT_BODY);
        const f32 tw = ui_.textWidth(gold, gs);
        if (room > 0.f && tw <= room) {
            ui_.text(gold, c.x - gap - tw, t.y + (t.h - ui_.textHeight(gs)) * 0.5f, gs, theme::Accent);
            takeTitleRow({ c.x - gap - tw, t.y, tw, t.h });
        }
    }

    Rect listArea = layout_.menuBelowTabs();

    auto* reg = player.registryHandle();
    auto* tinv = reg
        ? reg->get<trade::TradeInventory>(reg->fromId(tradeCtx.traderEntity))
        : nullptr;

    // Отношение — там, где оно действует (UXF-008): наценка за неприязнь
    // без причины читалась как «дорогой торговец». Строкой над товаром,
    // когда цены из-за него выше.
    if (reg) {
        // Фракция прилавка — тем же правилом, что цена (trade::tierOf).
        const factions::ReputationTier tier =
            trade::tierOf(*reg, player.entity(), reg->fromId(tradeCtx.traderEntity));
        const f32 mult = factions::modifiersFor(tier).priceMult;
        if (mult > 1.001f) {
            // Покупка — дороже на (mult − 1), продажа — дешевле: торговец
            // платит base·0,5/mult, на (1 − 1/mult) меньше (trade.cpp).
            const std::string line = tradeCtx.tab == 0
                ? cfg::trf("Relation: %s — prices %.0f%% higher", factions::tierName(tier),
                           (double)((mult - 1.f) * 100.f))
                : cfg::trf("Relation: %s — pays %.0f%% less", factions::tierName(tier),
                           (double)((1.f - 1.f / mult) * 100.f));
            // Не мельче Label (§9): не влезает — переносом.
            std::vector<std::string> lines = ui_.wrappedLines(line, listArea.w, theme::TEXT_LABEL);
            if (lines.size() > 2) lines.resize(2);
            f32 used = layout_.dp(theme::SPACE_S_DP);
            for (const std::string& l : lines) {
                ui_.text(l, listArea.x, listArea.y + used - layout_.dp(theme::SPACE_S_DP), theme::TEXT_LABEL,
                         theme::Danger);
                used += ui_.textHeight(theme::TEXT_LABEL) + layout_.dp(2.f);
            }
            listArea.y += used;
            listArea.h -= used;
        }
    }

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
        const UiColor nameTone = pressed ? theme::Ink : (ok ? theme::TextPrimary : theme::TextDisabled);

        // Число — своим полем у правого края, имя — в остаток (VIS-004):
        // «ЖЕЛЕЗНЫЙ СЛИТОК xN» обрезалось целиком, и многоточие съедало
        // число, а у покупки это запас склада.
        char cnt[16];
        std::snprintf(cnt, sizeof(cnt), "x%u", (unsigned)count);
        const f32 cw = ui_.textWidth(cnt, theme::TEXT_LABEL);
        const f32 nameW = textW - cw - pad;
        ui_.text(cnt, rr.x + pad + textW - cw, rr.y + pad, theme::TEXT_LABEL, nameTone);
        if (nameW > 0.f)
            ui_.text(fitText(cfg::tr(items::items().name(itemId)), nameW, theme::TEXT_LABEL),
                     rr.x + pad, rr.y + pad, theme::TEXT_LABEL, nameTone);

        // Вторая строка: цена, если сделка возможна, иначе причина
        // отказа. Цена без сделки — обещание, которого не будет. Кроме
        // покупки, на которую не хватает: цена — тоном «нельзя» (VIS-003),
        // кошелёк — в шапке, и видно, сколько недостаёт.
        const f32 line2 = rr.y + rr.h - pad
                        - ui_.textHeight(theme::TEXT_LABEL);
        const bool shortOfGold = tradeCtx.tab == 0 && q.result == trade::TradeResult::NotEnoughGold;
        const std::string line = ok || shortOfGold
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
                ? trade::available(*reg, reg->fromId(tradeCtx.traderEntity), e.itemId) : 0;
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
                                           reg->fromId(tradeCtx.traderEntity),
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
            // Цена и сделка — этой ячейки (INTEG-006): изношенная вещь в
            // сумке дешевле новой на поясе, и уходит именно она.
            const auto q = reg
                ? trade::quoteSell(*reg, player.entity(),
                                   reg->fromId(tradeCtx.traderEntity),
                                   itemId, 1, slotIdx)
                : trade::Quote{};

            const bool ok = (q.result == trade::TradeResult::Ok);
            const int ri = ui_.pushInteractiveRect(rr, [this, itemId, slotIdx, ok]() {
                tradeCtx.selectedIdx = (i32)itemId;
                tradeCtx.selCount = 1;
                if (!ok) return;
                player::ScreenAction a = tradeAction(player::ScreenActionKind::TradeSell, itemId, 1);
                a.dst = (i32)slotIdx;
                act(a);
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
void UiSystem::askEnchant(i32 idx) {
    const auto& recipes = world::enchantRecipes().all();
    if (idx < 0 || (usize)idx >= recipes.size()) return;
    const auto& r = recipes[(usize)idx];
    // Зачарование необратимо: тратит предмет и золото и насовсем меняет
    // оружие. Вопрос — что будет и почём (GAPUI-002): имя, цена и
    // состав, как в строке списка; кнопка — глагол. Прежде окно
    // повторяло имя рецепта и в вопросе, и на кнопке.
    char mats[192] = {};
    for (usize k = 0; k < r.materials.size() && k < 8; ++k) {
        char piece[64];
        std::snprintf(piece, sizeof(piece), "%s%s x%u", k ? ", " : "",
                      items::items().name(r.materials[k].itemId), (unsigned)r.materials[k].count);
        std::strncat(mats, piece, sizeof(mats) - std::strlen(mats) - 1);
    }
    char question[320];
    const char* nm = r.name ? cfg::tr(r.name) : "?";
    if (mats[0])
        std::snprintf(question, sizeof(question), cfg::tr("Enchant: %s? %u gold, %s"), nm, r.goldCost, mats);
    else
        std::snprintf(question, sizeof(question), cfg::tr("Enchant: %s? %u gold"), nm, r.goldCost);
    askConfirm(question, cfg::tr("ENCHANT"), [this, idx]() {
        player::ScreenAction a;
        a.kind = player::ScreenActionKind::Enchant;
        a.recipe = (u32)idx;
        act(a);
    });
}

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
        // Цена и состав — не мельче Label (И10), в ширину строки. На что
        // не хватает — тоном «нельзя», как у торговли и ремесла (VIS-006):
        // при пустом кошельке все цены стояли одним цветом.
        const f32 rowTextW = rr.x + rr.w - tx - layout_.dp(theme::SPACE_S_DP);
        const bool goldOk = wal && wal->gold >= r.goldCost;
        ui_.text(cost, tx, ty, ui_.fitScale(cost, rowTextW, theme::TEXT_LABEL),
                 pressed ? theme::Ink : (goldOk ? theme::Accent : theme::TextDisabled));
        ty += ui_.textHeight(theme::TEXT_LABEL)
            + layout_.dp(theme::SPACE_XS_DP);

        // Состав — как у торговли и ремесла: «имя x2», через запятую.
        // Склеенное «СЛИТОКx2 ДЕРЕВОx3» читалось одной фразой (VIS-005).
        // Каждое — своим тоном: недостающее гаснет (VIS-006).
        char mats[192] = {};
        char pieces[8][64] = {};
        bool have[8] = {};
        const usize np = std::min<usize>(r.materials.size(), 8);
        for (usize k = 0; k < np; ++k) {
            const auto& m = r.materials[k];
            std::snprintf(pieces[k], sizeof(pieces[k]), "%s%s x%u", k ? ", " : "",
                          items::items().name(m.itemId), (unsigned)m.count);
            std::strncat(mats, pieces[k], sizeof(mats) - std::strlen(mats) - 1);
            have[k] = inv->countOf(m.itemId) >= m.count;
        }
        const f32 ms = ui_.fitScale(mats, rowTextW, theme::TEXT_LABEL);
        f32 mx = tx;
        for (usize k = 0; k < np; ++k) {
            ui_.text(pieces[k], mx, ty, ms, pressed || have[k] ? sub : theme::TextDisabled);
            mx += ui_.textWidth(pieces[k], ms);
        }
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
            drawButton(cr, cfg::tr("ENCHANT"), ButtonTone::Primary, true,
                       [this, i = enchantCtx.selectedIdx]() { askEnchant(i); });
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
