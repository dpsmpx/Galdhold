/**
 * @file ui_system_progression.cpp
 * @brief Интерфейс, UiSystem: развитие: древо навыков и атрибуты.
 */
#include "ui_system_internal.h"
#include <algorithm>
#include <cstdio>

namespace ui {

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
        takeTitleRow({ r.x + r.w - tw, r.y, tw, r.h });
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

    Rect selCell{};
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

            // Касание ВЫБИРАЕТ узел, а не тратит очко: что даёт навык и
            // чего он требует, видно в карточке до покупки, изучают —
            // её кнопкой (docs/audits/UI_UX_AUDIT_V1.md, И11).
            int ni = ui_.pushInteractiveRect(nr, [this, id = def.id]() {
                selectedSkill = (selectedSkill == (i32)id) ? -1 : (i32)id;
            });
            const bool pressed  = ui_.isInteractivePressed(ni);
            const bool selected = selectedSkill == (i32)def.id;
            if (selected) selCell = nr;

            // Узел — плашкой темы, как любая кнопка. Выбранный — рамкой
            // акцента и толще; взятый до конца — подписью акцента;
            // закрытый — утоплен и приглушён, как выключенное.
            const UiColor bg = pressed ? theme::Accent
                             : (canOpen || maxed) ? theme::PanelRaised
                             : withAlpha(theme::Panel, theme::ALPHA_DISABLED);
            ui_.cutRect(nr.x, nr.y, nr.w, nr.h, layout_.dp(theme::CHAMFER_CELL_DP), bg);
            if (!canOpen && !maxed && !pressed) hatchDisabled(nr, theme::CHAMFER_CELL_DP);
            ui_.cutRectOutline(nr.x, nr.y, nr.w, nr.h, layout_.dp(theme::CHAMFER_CELL_DP),
                            layout_.dp(selected ? theme::STROKE_SELECTED_DP : theme::STROKE_DP),
                            pressed ? theme::AccentPressed
                                    : (selected ? theme::Accent : theme::Stroke));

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

    drawSkillCard(*tree, selCell, rows);
}

Rect UiSystem::skillNodeRect(u32 branch, u32 index) const {
    const Rect area = layout_.menuArea();
    const f32 gap  = layout_.dp(theme::SPACE_M_DP);
    const f32 headH = layout_.dp(theme::SPACE_XXL_DP);
    const Rect rows{ area.x, area.y + headH + gap, area.w, area.h - headH - gap };
    Rect r = layout_.cardGrid(rows, 3, theme::TOUCH_MIN_DP).at(branch, index);
    r.y -= skillScroll.offset;
    return r;
}

// ------------------------------------------------------------
// Карточка навыка: что даёт, какой ранг, что нужно, — и «Изучить».
//
// Узел был именем и «[0/3]», а касание сразу тратило очко: что
// покупаешь, узнавали после покупки (docs/audits/UI_UX_AUDIT_V1.md,
// И11). Описания навыков в данных были всегда — экран их не показывал.
// Вид — как у карточки предмета в сумке: рядом с узлом, не поверх.
// ------------------------------------------------------------
void UiSystem::drawSkillCard(progression::SkillTree& tree, const Rect& cell, const Rect& area) {
    skillCard_ = Rect{};
    skillLearn_ = Rect{};
    if (selectedSkill < 0 || selectedSkill >= (i32)progression::SKILL_NODE_COUNT ||
        cell.w <= 0.f) return;

    const auto id = (progression::SkillNodeId)selectedSkill;
    const auto& def = skillTree().get(id);
    const u8 rank = tree.rank(id);
    const bool maxed = rank >= def.maxRank;
    const bool parentMissing = def.parent != progression::SkillNodeId::None &&
                               tree.rank(def.parent) == 0;
    const bool noPoints = !maxed && tree.unspentPoints < (i32)def.costPerRank;
    const bool can = tree.canUnlock(id);

    const f32 pad  = layout_.dp(theme::SPACE_M_DP);
    const f32 gap  = layout_.dp(theme::SPACE_S_DP);
    const f32 btnH = layout_.dp(theme::TOUCH_REGULAR_DP);

    char rankLine[64];
    std::snprintf(rankLine, sizeof(rankLine), cfg::tr("Rank %u of %u"),
                  (unsigned)rank, (unsigned)def.maxRank);
    char need[96] = "";
    if (parentMissing)
        std::snprintf(need, sizeof(need), cfg::tr("First: %s"),
                      cfg::tr(skillTree().get(def.parent).name));
    const char* desc = def.description ? cfg::tr(def.description) : "";

    const SideCard side = sideCardWidth(cell, area, layout_.dp(SKILL_CARD_W_DP));
    const f32 innerW = side.w - pad * 2.f;
    f32 h = pad * 2.f + ui_.textHeight(theme::TEXT_BODY) + gap
          + ui_.textHeight(theme::TEXT_LABEL) + gap
          + ui_.wrappedHeight(desc, innerW, theme::TEXT_LABEL) + gap + btnH;
    if (parentMissing) h += ui_.wrappedHeight(need, innerW, theme::TEXT_LABEL) + gap;
    if (noPoints)      h += ui_.textHeight(theme::TEXT_LABEL) + gap;
    const Rect d = sideCardRect(cell, area, side, h);
    skillCard_ = d;

    // Крышка — до кнопки: касание по карточке не уходит в узлы под ней.
    // Непрозрачна, в отличие от карточки предмета: под ней — подписи
    // соседних узлов, и сквозь 0.88 они ложились бы в её собственный
    // текст.
    ui_.pushCover(d);
    ui_.cutRect(d.x, d.y, d.w, d.h, layout_.dp(theme::CHAMFER_PANEL_DP), theme::Panel);
    ui_.cutRectOutline(d.x, d.y, d.w, d.h, layout_.dp(theme::CHAMFER_PANEL_DP), layout_.dp(theme::STROKE_DP), theme::Stroke);

    f32 y = d.y + pad;
    const char* name = cfg::tr(def.name);
    ui_.text(name, d.x + pad, y, ui_.fitScale(name, innerW, theme::TEXT_BODY),
             maxed ? theme::Accent : theme::TextPrimary);
    y += ui_.textHeight(theme::TEXT_BODY) + gap;
    ui_.text(rankLine, d.x + pad, y, theme::TEXT_LABEL, theme::TextSecondary);
    y += ui_.textHeight(theme::TEXT_LABEL) + gap;
    y += ui_.textWrapped(desc, d.x + pad, y, innerW, theme::TEXT_LABEL, theme::TextPrimary) + gap;
    if (parentMissing)
        y += ui_.textWrapped(need, d.x + pad, y, innerW, theme::TEXT_LABEL, theme::Danger) + gap;
    if (noPoints) {
        ui_.text(cfg::tr("No skill points"), d.x + pad, y, theme::TEXT_LABEL, theme::Danger);
        y += ui_.textHeight(theme::TEXT_LABEL) + gap;
    }

    const Rect b{ d.x + pad, d.y + d.h - pad - btnH, innerW, btnH };
    skillLearn_ = b;
    const char* label = maxed ? cfg::tr("LEARNED")
                      : rank == 0 ? cfg::tr("LEARN") : cfg::tr("RAISE RANK");
    drawButton(b, label, ButtonTone::Primary, can, [this, id]() {
        player::ScreenAction a; a.kind = player::ScreenActionKind::UnlockSkill; a.recipe = (u32)id;
        act(a);
    });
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
    // Окно — по четырём строкам, а не во всю область: строки не шире
    // ATTR_ROW_MAX_W_DP, и лист вокруг них пустовал на две трети.
    {
        Rect fit = layout_.attrRow(0);
        for (u32 i = 1; i < HudLayout::ATTR_COUNT; ++i) {
            const Rect r = layout_.attrRow(i);
            const f32 x1 = std::max(fit.x + fit.w, r.x + r.w), y1 = std::max(fit.y + fit.h, r.y + r.h);
            fit.x = std::min(fit.x, r.x); fit.y = std::min(fit.y, r.y);
            fit.w = x1 - fit.x; fit.h = y1 - fit.y;
        }
        drawMenuBackdrop(T(StrKey::Menu_Attributes), &fit);
    }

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
    takeTitleRow({ apply.x - layout_.dp(theme::SPACE_L_DP) - pw, title.y, pw, title.h });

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
        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), theme::PanelRaised);
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), layout_.dp(theme::STROKE_DP),
                        theme::Stroke);
        // Цветная полоса слева — опознавательный знак характеристики.
        ui_.rect(r.x, r.y, layout_.dp(6.f), r.h, rows[i].color);

        const f32 tx = r.x + layout_.dp(theme::SPACE_L_DP);
        ui_.text(rows[i].label, tx, r.y + layout_.dp(theme::SPACE_M_DP),
                 theme::TEXT_BODY, theme::TextPrimary);
        // Что даёт характеристика — то, ради чего её вкладывают: Label,
        // в ширину до числа, под именем; не встаёт в строку — переносом,
        // и только потом мельче, но не мельче Caption (§9; И10). Строка,
        // ужатая по ширине, на узкой колонке при крупном интерфейсе
        // мельчала до пикселя шрифта (ROADMAP 4.2).
        {
            const f32 descW = layout_.attrButton(i, false).x - layout_.dp(theme::SPACE_XXL_DP) * 2.f - tx;
            const f32 top = r.y + layout_.dp(theme::SPACE_M_DP) + ui_.textHeight(theme::TEXT_BODY) +
                            layout_.dp(theme::SPACE_S_DP);
            const f32 bottom = r.y + r.h - layout_.dp(theme::SPACE_M_DP);
            const f32 ds = ui_.fitWrappedScale(rows[i].desc, descW, bottom - top, theme::TEXT_LABEL,
                                               theme::TEXT_CAPTION);
            ui_.textWrapped(rows[i].desc, tx, bottom - ui_.wrappedHeight(rows[i].desc, descW, ds), descW,
                            ds, theme::TextSecondary);
        }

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
            const f32 aw = ui_.textWidth(add, theme::TEXT_LABEL);
            ui_.text(add, vx - layout_.dp(theme::SPACE_S_DP) - aw,
                     r.y + (r.h - ui_.textHeight(theme::TEXT_LABEL)) * 0.5f,
                     theme::TEXT_LABEL, theme::Accent);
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

} // namespace ui
