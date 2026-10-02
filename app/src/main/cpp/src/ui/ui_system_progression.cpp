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
        // Что даёт характеристика — то, ради чего её вкладывают: не
        // мельче Label (§9; И10), в ширину до числа.
        {
            const f32 descW = layout_.attrButton(i, false).x - layout_.dp(theme::SPACE_XXL_DP) * 2.f - tx;
            ui_.text(rows[i].desc, tx,
                     r.y + r.h - layout_.dp(theme::SPACE_M_DP)
                         - ui_.textHeight(theme::TEXT_LABEL),
                     ui_.fitScale(rows[i].desc, descW, theme::TEXT_LABEL),
                     theme::TextSecondary);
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
