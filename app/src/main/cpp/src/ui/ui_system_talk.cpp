/**
 * @file ui_system_talk.cpp
 * @brief Интерфейс, UiSystem: разговор, журнал заданий, репутация.
 */
#include "ui_system_internal.h"
#include "../map/known_map.h"
#include "../map/place_words.h"
#include <algorithm>
#include <cstdio>
#include <string>

namespace ui {

// ============================================================
// Dialogue
// ============================================================
DialogueLayout UiSystem::dialogueLayout(const std::string& text, u32 choiceCount,
                                        bool hasName) const {
    // Не шире DIALOGUE_MAX_W_DP, пока ответы встают одной колонкой.
    // Не встали — во всю ширину: в узкой панели ответам в две-три
    // колонки не хватило бы места на подпись.
    const f32 full = layout_.dialoguePanelFor(0.f).w;
    const f32 narrow = std::min(full, layout_.dp(HudLayout::DIALOGUE_MAX_W_DP));
    DialogueLayout D = dialogueLayoutAt(narrow, text, choiceCount, hasName);
    if (D.cols > 1 && narrow < full - 0.5f) D = dialogueLayoutAt(full, text, choiceCount, hasName);
    return D;
}

DialogueLayout UiSystem::dialogueLayoutAt(f32 panelW, const std::string& text, u32 choiceCount,
                                          bool hasName) const {
    DialogueLayout D;
    const f32 pad = layout_.dp(theme::PANEL_PAD_DP);
    D.textW = panelW - pad * 2.f;

    const f32 nameH = hasName ? ui_.textHeight(theme::TEXT_LABEL)
                              + layout_.dp(theme::SPACE_M_DP)
                              : 0.f;
    const f32 textH = ui_.wrappedHeight(text, D.textW, theme::TEXT_BODY);
    const f32 above = pad + nameH + textH + layout_.dp(theme::SPACE_L_DP);

    // Колонок столько, чтобы ответы поместились: в одну — пока влезает,
    // иначе в две, в три. Ширины у ответов в избытке, высоты — нет.
    //
    // Решает реплика с запасом на округление пикселя шрифта, а не
    // настоящая: на 4:3 основной текст в точках на четверть крупнее,
    // чем на телефоне, длинная реплика выходила на строку-две длиннее,
    // ответы там уходили в две колонки, а панель — во всю ширину (Р16;
    // решение автора 24 октября 2026). Оценка не меньше настоящей: что
    // поместилось по ней, поместится и так.
    const f32 nameBound = hasName ? ui_.textHeightBound(theme::TEXT_LABEL)
                                    + layout_.dp(theme::SPACE_M_DP)
                                  : 0.f;
    const f32 aboveBound = pad + nameBound + ui_.wrappedHeightBound(text, D.textW, theme::TEXT_BODY)
                         + layout_.dp(theme::SPACE_L_DP);
    const f32 maxH = layout_.dialoguePanelMaxH();
    D.cols = 1;
    while (D.cols < HudLayout::DIALOGUE_MAX_COLS &&
           aboveBound + layout_.dialogueChoicesH(choiceCount, D.cols) + pad > maxH)
        ++D.cols;

    const f32 choicesH = layout_.dialogueChoicesH(choiceCount, D.cols);
    D.panel = layout_.dialoguePanelFor(above + choicesH + pad, panelW);
    D.textX = D.panel.x + pad;
    D.nameY = D.panel.y + pad;
    D.textY = D.nameY + nameH;

    // Ответы — от низа панели: низ у неё на любом экране один, а верх
    // идёт за настоящей репликой. Не влезло и в три колонки — ответы
    // под репликой, лишние отбрасываются ниже.
    const f32 choicesY = std::max(D.panel.y + above, D.panel.y + D.panel.h - pad - choicesH);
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
    drawScreenScrim((u8)(theme::ALPHA_SCRIM / 2));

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
    ui_.cutRect(panel.x, panel.y, panel.w, panel.h, layout_.dp(theme::CHAMFER_PANEL_DP),
             withAlpha(theme::Panel, theme::ALPHA_PANEL));
    ui_.cutRectOutline(panel.x, panel.y, panel.w, panel.h, layout_.dp(theme::CHAMFER_PANEL_DP),
                    layout_.dp(theme::STROKE_SELECTED_DP), theme::Accent);

    if (speaker) {
        ui_.text(speaker, D.textX, D.nameY, theme::TEXT_LABEL, theme::Accent);
        // Строка заголовка у разговора нет — строка состояния окна
        // встаёт в ряд имени, правее него (drawWindowStatus): новый
        // уровень за сданное задание виден, пока идёт разговор.
        const f32 gap = layout_.dp(theme::SPACE_L_DP);
        const f32 x0 = D.textX + ui_.textWidth(speaker, theme::TEXT_LABEL) + gap;
        const f32 pad = layout_.dp(theme::SPACE_XS_DP);
        const f32 rowH = ui_.lineStep(theme::TEXT_LABEL) + pad * 2.f;
        statusBand_ = { x0, D.nameY - pad, panel.x + panel.w - layout_.dp(theme::PANEL_PAD_DP) - x0,
                        rowH };
    }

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
            a.target = reg->stableId(reg->fromId(d->npcEntity));
            act(a);
        });
        const bool pressed = ui_.isInteractivePressed(idx);

        ui_.cutRect(cr.x, cr.y, cr.w, cr.h, layout_.dp(theme::CHAMFER_CELL_DP),
                 pressed ? theme::Accent : theme::PanelRaised);
        ui_.cutRectOutline(cr.x, cr.y, cr.w, cr.h, layout_.dp(theme::CHAMFER_CELL_DP),
                        layout_.dp(pressed ? theme::STROKE_SELECTED_DP
                                           : theme::STROKE_DP),
                        pressed ? theme::AccentPressed : theme::Stroke);

        char line[256];
        std::snprintf(line, sizeof(line), "%d. %s",
                      (int)(i + 1), node->choices[i].text.c_str());
        // Ответ — в свою ячейку: в колонке длинный ответ уходил за рамку.
        const f32 ls = ui_.fitScale(line, cr.w - layout_.dp(theme::SPACE_M_DP) * 2.f,
                                    theme::TEXT_BODY);
        ui_.text(line, cr.x + layout_.dp(theme::SPACE_M_DP),
                 cr.y + (cr.h - ui_.textHeight(ls)) * 0.5f,
                 ls, pressed ? theme::Ink : theme::TextPrimary);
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

        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
                 pressed ? theme::Accent : theme::PanelRaised);
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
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
    ui_.cutRect(d.x, d.y, d.w, d.h, layout_.dp(theme::CHAMFER_PANEL_DP), theme::Panel);
    ui_.cutRectOutline(d.x, d.y, d.w, d.h, layout_.dp(theme::CHAMFER_PANEL_DP), layout_.dp(theme::STROKE_DP),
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

    // Прокручивается, если не встаёт (рассказ с причиной, путь словами,
    // награда): обрезано по панели, листается пальцем, как список слева.
    if (questDetailOf_ != selectedQuest) {
        questDetailScroll = Scroll{};
        questDetailOf_ = selectedQuest;
    }
    const f32 inset = layout_.dp(theme::STROKE_DP);
    const Rect view{ d.x + inset, d.y + inset, d.w - inset * 2.f, d.h - inset * 2.f };
    ui_.setClip(view);
    const f32 tw = d.w - pad * 2.f;
    const f32 top = d.y + pad - questDetailScroll.offset;
    f32 y = top;

    const std::string title = quests::questTitle(*q);
    if (!title.empty()) {
        y += ui_.textWrapped(title, d.x + pad, y, tw,
                             theme::TEXT_BODY, theme::TextPrimary);
        y += layout_.dp(theme::SPACE_M_DP);
    }
    // Где — словами от того места, где игрок стоит сейчас (сторона и
    // даль меняются на ходу), без координат (map::questWay).
    std::string desc = quests::questDescription(*q);
    if (world_) {
        const std::string way = map::questWay(*q, reg->get<map::KnownMap>(player.entity()),
                                              player.controller.state().position,
                                              world_->seed(), world_->generator());
        if (!way.empty()) desc += (desc.empty() ? "" : "\n") + way;
    }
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
            y += ui_.textHeight(theme::TEXT_LABEL);
        }
    }
    ui_.clearClip();
    questDetailScroll.setContentHeight(y - top + pad * 2.f, d.h);
    feedScrollDrag(questDetailScroll, d);
}

// ============================================================
// Reputation
// ============================================================
void UiSystem::drawReputationScreen(player::Player& player) {
    using factions::FactionId;
    FactionId facs[] = {
        FactionId::Villagers, FactionId::Traders, FactionId::Mages,
    };

    // Ряды фракций — в области меню, а не от постоянных 80 и 150
    // точек: пять рядов по 56 dp плюс отступы не помещались в
    // высоту 720 и уезжали на пояс и за край.
    //
    // И не шире REP_ROW_MAX_W_DP, по центру: во всю ширину имя
    // фракции стояло у левого края, полоса — у правого, а между ними
    // пустело полэкрана. Не влезают в высоту — встают в два столбца:
    // когда фракций было пять, на телефоне видно было три, на мониторе
    // — четыре, и прокрутки не было. Окно — по рядам.
    constexpr u32 FACS = (u32)(sizeof(facs) / sizeof(facs[0]));
    const Rect full = layout_.menuArea();
    const u32 fit1 = layout_.cardGrid(full, 1, REP_ROW_H_DP).rowsVisible();
    const f32 colGap = layout_.dp(theme::SPACE_M_DP);
    const bool two = fit1 < FACS && full.w >= layout_.dp(REP_ROW_MIN_W_DP) * 2.f + colGap;
    const u32 cols = two ? 2u : 1u;
    const f32 areaW = std::min(full.w, layout_.dp(REP_ROW_MAX_W_DP) * (f32)cols
                                       + colGap * (f32)(cols - 1));
    const Rect area{ full.x + (full.w - areaW) * 0.5f, full.y, areaW, full.h };
    const auto grid = layout_.cardGrid(area, cols, REP_ROW_H_DP);
    const u32 perCol = (FACS + cols - 1) / cols;
    auto cell = [&](u32 k) { return grid.at(k / perCol, k % perCol); };
    u32 shown = 0;
    for (u32 k = 0; k < FACS; ++k) {
        const Rect r = cell(k);
        if (r.y + r.h > area.y + area.h + 0.5f) continue;
        ++shown;
    }
    if (shown > 0) {
        const u32 rows = std::min(perCol, grid.rowsVisible());
        const Rect first = grid.at(0, 0), last = grid.at(cols - 1, rows - 1);
        const Rect fit{ first.x, first.y, last.x + last.w - first.x, last.y + last.h - first.y };
        drawMenuBackdrop(T(StrKey::Rep_Title), &fit);
    } else {
        drawMenuBackdrop(T(StrKey::Rep_Title));
    }

    auto* rep = player.reputation();
    if (!rep) return;

    drawCloseButton([this]() { closeToPrevious(); });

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
        const Rect r = cell(i++);
        // Ряд, не поместившийся целиком, не рисуется: на самом
        // тесном экране и в два столбца видно не все. Лучше четыре
        // целых, чем пятая половиной поверх пояса.
        if (r.y + r.h > area.y + area.h + 0.5f) continue;

        i32 v = rep->get(f);
        auto tier = rep->tier(f);

        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), theme::PanelRaised);
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), stroke, theme::Stroke);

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

        // Полоса — справа, но не на имени: в узком ряду «Торговая
        // гильдия» упиралась в неё.
        const f32 textR = tx + std::max(ui_.textWidth(factions::factionName(f), theme::TEXT_BODY),
                                        ui_.textWidth(valueBuf, theme::TEXT_LABEL)) + pad;
        const f32 barX = std::max(r.x + r.w - pad - r.w * 0.40f, textR);
        const f32 barW = std::max(0.f, r.x + r.w - pad - barX);
        const f32 barH = layout_.dp(theme::SPACE_L_DP);
        const f32 barY = r.y + (r.h - barH) * 0.5f;

        ui_.rect(barX - stroke, barY - stroke,
                 barW + stroke * 2.f, barH + stroke * 2.f, theme::Stroke);
        ui_.rect(barX, barY, barW, barH, theme::Ink);
        ui_.rect(barX, barY, barW * norm, barH, colorFor(tier));
    }
}

} // namespace ui
