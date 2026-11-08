/**
 * @file ui_system_inventory.cpp
 * @brief Интерфейс, UiSystem: инвентарь: сетка ячеек, перетаскивание, подробности предмета.
 */
#include "ui_system_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace ui {

void UiSystem::askDrop(u32 slot, const items::ItemStack& st) {
    // Вопрос называет вещь и сколько (GAPUI-002): прежде окно повторяло
    // «Выбросить» и в вопросе, и на кнопке.
    char q[160];
    if (st.count > 1)
        std::snprintf(q, sizeof(q), cfg::tr("Drop %s x%u?"), items::items().name(st.itemId), (unsigned)st.count);
    else
        std::snprintf(q, sizeof(q), cfg::tr("Drop %s?"), items::items().name(st.itemId));
    askConfirm(q, T(StrKey::Inv_Drop), [this, slot, id = st.itemId]() {
        // Мир не стоит: пока окно открыто, в ячейку могло лечь другое —
        // выбрасывается только то, о чём спросили.
        if (actor_ && actor_->inventory() && actor_->inventory()->at(slot).itemId != id) return;
        player::ScreenAction a;
        a.kind = player::ScreenActionKind::DropItem;
        a.slot = slot;
        act(a);
        selectedInvSlot = -1;
    });
}

// ============================================================
// Inventory
// ============================================================
HudLayout::InvLayout UiSystem::inventoryLayout() const {
    // Сортировке не хватило строки заголовка — она последней строкой
    // под поясом, и содержимое на неё длиннее.
    const f32 tail = inventorySortButton().w > 0.f
        ? 0.f : layout_.dp(theme::SPACE_M_DP) + layout_.dp(theme::TOUCH_MIN_DP);
    return layout_.invLayout(items::INV_MAIN_SLOTS,
                             items::INV_ARMOR_SLOTS + items::INV_ACC_SLOTS,
                             items::INV_HOTBAR_SLOTS, tail);
}

void UiSystem::drawInventory(player::Player& player) {
    // Окно — по содержимому, если оно влезает целиком: рамка как у
    // паузы и атрибутов. Листается — подложка во всю область.
    const HudLayout::InvLayout IL = inventoryLayout();
    drawMenuBackdrop(T(StrKey::Inv_Title), IL.fits ? &IL.block : nullptr);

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
        ui_.cutRect(craft.x, craft.y, craft.w, craft.h, layout_.dp(theme::CHAMFER_PANEL_DP),
                 pressed ? theme::Accent : theme::PanelRaised);
        ui_.cutRectOutline(craft.x, craft.y, craft.w, craft.h, layout_.dp(theme::CHAMFER_PANEL_DP),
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
        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), pressed ? theme::Accent : theme::PanelRaised);
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), layout_.dp(theme::STROKE_DP),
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
        if (tw <= room) {
            ui_.text(gold, sort.x - gap - tw,
                     title.y + (title.h - ui_.textHeight(gs)) * 0.5f,
                     gs, theme::Accent);
            takeTitleRow({ sort.x - gap - tw, title.y, tw, title.h });
        }
    }

    // Содержимое едет целиком: сумка, экипировка и пояс — один
    // столбец, и прокручивается он как один.
    //
    // 27 + 6 + 9 ячеек требуют около 320 точек, а на 640x360 под
    // содержимое остаётся 232 даже со сжатым столбцом HUD. Это не
    // лечится раскладкой — пробовал: отнятая у сумки высота делала
    // недоступными все двадцать семь ячеек вместо тринадцати.
    const Rect view = IL.view;
    const f32 off = invScroll.offset;
    const auto scrolled = [off](HudLayout::CellGrid g) { g.area.y -= off; return g; };

    // ---- Сумка: ВСЕ 27 ячеек ----
    //
    // Рисовалось 6x4 = 24 из 27. Три ячейки не были видны вовсе, а
    // sortMain() вправе положить предмет в любую — в том числе в
    // невидимую, откуда его не достать. Брони и аксессуаров не было
    // в интерфейсе тоже: игрок видел 33 ячейки из 42.
    const HudLayout::CellGrid main = scrolled(IL.bag);
    drawSlotGrid(player, main, items::INV_MAIN_OFFSET,
                 items::INV_MAIN_SLOTS, view);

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

    // ---- Экипировка: броня и аксессуары ----
    const u32 eqCount = items::INV_ARMOR_SLOTS + items::INV_ACC_SLOTS;
    const HudLayout::CellGrid eq = scrolled(IL.equip);
    stripLabel(StrKey::Inv_Equipped, eq.area);
    drawSlotGrid(player, eq, items::INV_ARMOR_OFFSET, eqCount, view);

    // ---- Пояс: здесь видны все девять ----
    //
    // Он есть и на HUD, но убрать его отсюда нельзя: перенос
    // предмета пальцем работает по сеткам ЭТОГО экрана, и без сетки
    // пояса положить в пояс стало бы нечем. Проверка на это есть, и
    // она поймала попытку.
    const HudLayout::CellGrid hb = scrolled(IL.belt);
    stripLabel(StrKey::Inv_Hotbar, hb.area);
    drawSlotGrid(player, hb, items::INV_HOTBAR_OFFSET,
                 items::INV_HOTBAR_SLOTS, view);

    // ---- Сортировка под поясом, если строке заголовка не хватило ----
    //
    // Кнопка обязана быть на любом экране. Под поясом она едет вместе
    // со столбцом; нажать её можно, только когда она целиком на виду —
    // половина кнопки из-под края области ловила бы касания, которых
    // не видно.
    const Rect hbb = hb.bounds();
    if (sort.w <= 0.f) {
        const f32 th = layout_.dp(theme::TOUCH_MIN_DP);
        const Rect row = IL.packed()
            ? Rect{ view.x, hbb.y + hbb.h + layout_.dp(theme::SPACE_M_DP), view.w, th }
            : Rect{ hbb.x, hbb.y + hbb.h + layout_.dp(theme::SPACE_M_DP), hbb.w, th };
        if (row.y >= view.y - 0.5f && row.y + row.h <= view.y + view.h + 0.5f) {
            drawSort(row);
            invSortTarget_ = row;
        }
    }

    // Сколько всего вышло содержимого — столько и прокручивается.
    // Считает раскладка — та же, по которой лежат сетки: сетки сами
    // решают, во сколько рядов лечь, и повторять это решение здесь
    // значило бы держать те же правила в двух местах.
    invScroll.setContentHeight(IL.contentH, view.h);

    // Ячейка выбранного — на экране, с прокруткой: карточка встаёт
    // рядом с ней.
    Rect selCell{};
    auto pick = [&](const HudLayout::CellGrid& g, u32 first, u32 count) {
        if (selectedInvSlot >= (i32)first && selectedInvSlot < (i32)(first + count))
            selCell = g.at((u32)selectedInvSlot - first);
    };
    pick(main, items::INV_MAIN_OFFSET, items::INV_MAIN_SLOTS);
    pick(eq, items::INV_ARMOR_OFFSET, eqCount);
    pick(hb, items::INV_HOTBAR_OFFSET, items::INV_HOTBAR_SLOTS);
    // Карточка — в подложке. У окна по содержимому — в его блоке и в
    // поле подложки вокруг, не до самой рамки; у столбца во всю ширину
    // — в блоке (подложка обжата по низу содержимого); у листаемого —
    // в окне прокрутки.
    Rect cardArea = view;
    if (IL.fits) {
        cardArea = IL.block;
        if (IL.packed()) {
            const f32 m = layout_.dp(theme::PANEL_PAD_DP) - layout_.dp(theme::SPACE_S_DP);
            cardArea = { IL.block.x - m, IL.block.y - m, IL.block.w + m * 2.f, IL.block.h + m * 2.f };
        }
    }
    drawItemDetails(player, selCell, cardArea);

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
    // С карточки сумка не листается: палец на ней — для её кнопок.
    const bool onCard = invCard_.w > 0.f &&
                        invCard_.contains(ui_.pointerX(), ui_.pointerY());
    feedScrollDrag(invScroll, view, carrying || onCard);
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
            // Несут с геймпада — эта ячейка и есть цель; та же — отмена.
            if (padCarry_.on) {
                if (slot != padCarry_.from) {
                    player::ScreenAction a; a.kind = player::ScreenActionKind::DragItem;
                    a.slot = padCarry_.from; a.dst = (i32)slot; a.count = padCarry_.count;
                    act(a);
                } else {
                    audio::events().uiBack();
                }
                padCarry_.on = false;
                selectedInvSlot = -1;
                return;
            }
            selectedInvSlot = (selectedInvSlot == (i32)slot) ? -1 : (i32)slot;
        });
        const bool pressed  = ui_.isInteractivePressed(idx);
        const bool selected = (selectedInvSlot == (i32)slot);

        // Палец лёг на непустую ячейку — запоминаем её как возможное
        // начало переноса. Само решение принимается позже: по сдвигу
        // или по времени.
        // Ячейку под карточкой пальцем не взять: её не видно, и палец
        // там нажимает карточку (её крышка — после сетки).
        if (!drag.active && dragPressSlot_ < 0 && ui_.hasActivePointer() &&
            hit.contains(ui_.pointerX(), ui_.pointerY()) &&
            !invCard_.contains(ui_.pointerX(), ui_.pointerY()) &&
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

        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
                 pressed ? theme::PanelRaised : theme::Panel);

        // Выбранное отличается не только цветом: рамка толще.
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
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
        if (padCarry_.on && slot == padCarry_.from) {
            if (st.count > padCarry_.count) st.count -= padCarry_.count;
            else                            st.clear();
            // Откуда несут — в рамке акцента пунктиром не нарисуешь:
            // кольцом снаружи.
            ui_.cutRectOutline(r.x - layout_.dp(2.f), r.y - layout_.dp(2.f), r.w + layout_.dp(4.f),
                               r.h + layout_.dp(4.f), layout_.dp(theme::CHAMFER_CELL_DP),
                               layout_.dp(theme::STROKE_DP), theme::Accent);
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
    {
        bool known = false;
        for (auto& m : scrollMarks_)
            if (m.scroll == &sc) { m.view = area; known = true; }
        if (!known) scrollMarks_.push_back({ &sc, area, Rect{} });
    }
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

// Полоса прокрутки — одна на все списки.
//
// Была только у настроек. В журнале было видно пять заданий из восьми,
// и список обрывался ровно по границе строки: о скрытых ничего не
// говорило; у навыков, ремесла, миров — тоже
// (docs/audits/UI_UX_AUDIT_V1.md, И18, И26). Теперь любой список,
// который листается пальцем (feedScrollDrag), получает полосу:
// дорожка `Stroke` во всю высоту окна, бегунок `TextSecondary` — доля
// видимого и место в списке. Стоит сразу справа за окном, в поле
// панели или в зазоре до соседней, — строки и числа у правого края
// она не закрывает; если там кнопка, край экрана или вырез камеры
// (HudLayout::safeRight) — внутри окна у правого края. Карточку,
// лёгшую поверх (крышка pushCover), полоса не пересекает.
void UiSystem::drawScrollbars() {
    if (scrollMarks_.empty()) return;
    const std::vector<Rect> zones = ui_.interactiveRects();
    const std::vector<bool> covers = ui_.interactiveCovers();
    const f32 bw   = layout_.dp(theme::SPACE_XS_DP);
    const f32 off  = layout_.dp(2.f);
    const f32 minH = layout_.dp(theme::SPACE_L_DP);
    auto hits = [&](const Rect& r, bool coversOnly) {
        for (usize k = 0; k < zones.size() && k < covers.size(); ++k) {
            if (coversOnly && !covers[k]) continue;
            const Rect& z = zones[k];
            if (z.x < r.x + r.w && r.x < z.x + z.w && z.y < r.y + r.h && r.y < z.y + z.h)
                return true;
        }
        return false;
    };
    for (auto& m : scrollMarks_) {
        const Scroll& sc = *m.scroll;
        const Rect& v = m.view;
        if (sc.maxOffset < 0.5f || v.w <= bw * 2.f || v.h <= minH) continue;
        Rect track{ v.x + v.w + off, v.y, bw, v.h };
        if (track.x + track.w > layout_.safeRight() - off || hits(track, false))
            track.x = v.x + v.w - bw;
        if (hits(track, true)) continue;
        const f32 content = v.h + sc.maxOffset;
        const f32 th = std::max(minH, v.h * v.h / content);
        const f32 t  = std::clamp(sc.offset / sc.maxOffset, 0.f, 1.f);
        ui_.rect(track.x, track.y, track.w, track.h, theme::Stroke);
        ui_.rect(track.x, track.y + (track.h - th) * t, track.w, th, theme::TextSecondary);
        m.track = track;
    }
}

// Под свободным курсором мыши — светлая рамка внутри своей: видно, что
// нажмётся (К5, W3). Одна на все кнопки, строки, ячейки и вкладки —
// по зоне касания, верхней под курсором (UiContext::hoveredRect).
// Крышки и большие области (фон под окном, поле закрытия) — не
// элементы: их не обводят.
bool UiSystem::wheelScroll(f32 dy) {
    if (!hoverOn_) return false;
    if (mapWheel(dy)) return true;
    for (auto& m : scrollMarks_) {
        if (!m.scroll || !m.view.contains(hoverX_, hoverY_)) continue;
        if (m.scroll->maxOffset < 0.5f) return false;
        // Щелчок колеса — строка касания: от себя — вверх по списку.
        m.scroll->offset -= dy * layout_.dp(theme::TOUCH_MIN_DP);
        m.scroll->velocity = 0.f;
        m.scroll->clampOffset();
        return true;
    }
    return false;
}

void UiSystem::drawHoverMark() {
    Rect r{};
    bool cover = false;
    if (!ui_.hoveredRect(r, cover) || cover) return;
    if (r.w * r.h > (f32)screenW_ * (f32)screenH_ * 0.25f) return;
    const f32 t = layout_.dp(theme::STROKE_DP);
    if (r.w <= t * 4.f || r.h <= t * 4.f) return;
    const f32 cut = std::max(0.f, layout_.dp(theme::CHAMFER_CELL_DP) - t * 0.4142f);
    ui_.cutRectOutline(r.x + t, r.y + t, r.w - t * 2.f, r.h - t * 2.f, cut, t,
                       theme::TextSecondary);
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
// Сведения о выбранном предмете — карточкой рядом с ним
// ============================================================
//
// Их не было нигде: игрок не мог узнать, что это, сколько у него и
// можно ли этим воспользоваться. Потом они всплывали панелью во всю
// ширину внизу сумки — и накрывали ряд экипировки, а на 1280x720 ещё
// и второй ряд сумки (docs/audits/UI_UX_AUDIT_V1.md, И6).
//
// Теперь — постановка автора (ROADMAP, «Улучшение визуальной
// читаемости и удобства интерфейсов»): компактная карточка у самой
// ячейки, сбоку и не поверх неё; предмет в левой половине — карточка
// справа, в правой — слева; всё видно без прокрутки; слегка
// прозрачная, чтобы были видны соседние ячейки, а текст читался.
//
// Не стена текста: название, редкость и число, что даёт предмет, и
// ровно те действия, которые к нему применимы.
UiSystem::SideCard UiSystem::sideCardWidth(const Rect& cell, const Rect& area, f32 wantW) const {
    const f32 gap = layout_.dp(theme::SPACE_S_DP);
    const f32 roomRight = (area.x + area.w) - (cell.x + cell.w) - gap;
    const f32 roomLeft  = (cell.x - area.x) - gap;
    // Сторона — по половине области, в которой ячейка. Не встаёт с той
    // стороны — с другой, если там просторнее.
    bool right = (cell.x + cell.w * 0.5f) < (area.x + area.w * 0.5f);
    if (right && roomRight < wantW && roomLeft > roomRight) right = false;
    if (!right && roomLeft < wantW && roomRight > roomLeft) right = true;
    return { right, std::max(0.f, std::min(wantW, right ? roomRight : roomLeft)) };
}

Rect UiSystem::sideCardRect(const Rect& cell, const Rect& area, const SideCard& s, f32 h) const {
    const f32 gap = layout_.dp(theme::SPACE_S_DP);
    Rect d;
    d.w = s.w;
    d.h = std::min(h, area.h);
    d.x = s.right ? cell.x + cell.w + gap : cell.x - gap - s.w;
    // По высоте — от верха ячейки, но целиком в области.
    d.y = std::max(area.y, std::min(cell.y, area.y + area.h - d.h));
    return d;
}

std::vector<std::string> itemStatLines(const items::ItemDef& def) {
    std::vector<std::string> out;
    char line[160];
    auto add = [&]() { out.emplace_back(line); };
    if (def.category == items::ItemCategory::Weapon && def.payload.weaponId != 0) {
        const combat::WeaponDef& w = combat::weapons().get(def.payload.weaponId);
        using combat::AttackStyle;
        // Струя бьёт, пока держат кнопку: урон и мана у неё — в секунду
        // (weapons.toml), ударов нет.
        const bool stream = w.style == AttackStyle::Stream;
        if (w.style != AttackStyle::Buff && w.baseDamage > 0.f) {
            if (stream)
                std::snprintf(line, sizeof(line), cfg::tr("Damage %.0f per second"), (double)w.baseDamage);
            else
                std::snprintf(line, sizeof(line), cfg::tr("Damage %.0f, %.1f hits per second"),
                              (double)w.baseDamage, (double)combat::attacksPerSecond(w));
            add();
        }
        // Чем достаёт: клинок — досягаемостью, выстрел — скоростью полёта;
        // у усиления досягаемости нет.
        if (w.projectileSpeed > 0.f &&
            (w.style == AttackStyle::Ranged || w.style == AttackStyle::Magic)) {
            std::snprintf(line, sizeof(line), cfg::tr("Shot flies %.0f m/s"), (double)w.projectileSpeed);
            add();
        } else if (w.reach > 0.f && w.style != AttackStyle::Buff) {
            std::snprintf(line, sizeof(line), cfg::tr("Reach %.1f m"), (double)w.reach);
            add();
        }
        if (w.manaCost > 0.f) {
            std::snprintf(line, sizeof(line), cfg::tr(stream ? "Costs %.0f mana per second" : "Costs %.0f mana"),
                          (double)w.manaCost);
            add();
        }
        if (w.staminaCost > 0.f) {
            std::snprintf(line, sizeof(line), cfg::tr("Costs %.0f stamina"), (double)w.staminaCost);
            add();
        }
        if (w.critChance > 0.f) {
            std::snprintf(line, sizeof(line), cfg::tr("Crit chance %.0f%%"), (double)(w.critChance * 100.f));
            add();
        }
        // Третья грань оружия после урона и дуги: кинжалом отбиваться
        // нечем, меч держит лучше всех клинков, наруч — для того и есть.
        // Держит поднятая защита с любым оружием в руке (guard.cpp).
        if (w.guardFraction > 0.f) {
            std::snprintf(line, sizeof(line), cfg::tr("Guard holds %.0f%% of a blow"),
                          (double)(w.guardFraction * 100.f));
            add();
        }
        // Удар из засады (нож охотника, ROADMAP 3.2.11) — числом.
        if (w.ambushMult > 1.f) {
            std::snprintf(line, sizeof(line), cfg::tr("Strike from hiding: damage x%.0f"), (double)w.ambushMult);
            add();
        }
    }
    // Инструмент — что берёт и во сколько раз быстрее руки; железный
    // топор — оружие и инструмент сразу.
    if (def.toolKind != world::Tool::None && def.toolTier > 0) {
        const char* fmt = def.toolKind == world::Tool::Pickaxe ? "Stone and ore: x%.0f faster than a hand, tier %u"
                        : def.toolKind == world::Tool::Axe     ? "Wood: x%.0f faster than a hand, tier %u"
                                                               : "Earth and sand: x%.0f faster than a hand, tier %u";
        std::snprintf(line, sizeof(line), cfg::tr(fmt), (double)items::toolSpeed(def.toolTier),
                      (unsigned)def.toolTier);
        add();
    }
    // Еда и эликсиры — что возвращают и что прибавляют.
    if (def.restoreHealth > 0.f) {
        std::snprintf(line, sizeof(line), cfg::tr("Restores %.0f health"), (double)def.restoreHealth);
        add();
    }
    if (def.restoreMana > 0.f) {
        std::snprintf(line, sizeof(line), cfg::tr("Restores %.0f mana"), (double)def.restoreMana);
        add();
    }
    if (def.restoreStamina > 0.f) {
        std::snprintf(line, sizeof(line), cfg::tr("Restores %.0f stamina"), (double)def.restoreStamina);
        add();
    }
    if (def.buffAttr != items::BuffAttr::None && def.buffAmount != 0 && def.effectDuration > 0.f) {
        const char* fmt = def.buffAttr == items::BuffAttr::Strength     ? "Strength %+d for %.0f s"
                        : def.buffAttr == items::BuffAttr::Agility      ? "Agility %+d for %.0f s"
                        : def.buffAttr == items::BuffAttr::Intelligence ? "Intelligence %+d for %.0f s"
                                                                        : "Endurance %+d for %.0f s";
        std::snprintf(line, sizeof(line), cfg::tr(fmt), def.buffAmount, (double)def.effectDuration);
        add();
    }
    return out;
}

void UiSystem::drawItemDetails(player::Player& player, const Rect& cell, const Rect& view) {
    auto* inv = player.inventory();
    invCard_ = Rect{};
    invCardButtons_.clear();
    invSelCell_ = cell;

    // Ничего не выбрано — карточки НЕТ вовсе.
    if (!inv || selectedInvSlot < 0 ||
        selectedInvSlot >= (i32)items::INV_TOTAL_SLOTS ||
        inv->at((u32)selectedInvSlot).empty() || cell.w <= 0.f) {
        return;
    }

    const u32 slot = (u32)selectedInvSlot;
    auto& st = inv->at(slot);
    const auto& def = items::items().get(st.itemId);

    // ---- Что писать ----
    //
    // Всё, что игрок обязан прочесть, — не мельче Label (§9): строки
    // сведений были ступенью Caption.
    struct Line { std::string s; f32 scale; UiColor color; };
    std::vector<Line> lines;
    if (def.name)
        lines.push_back({ items::items().name(st.itemId), theme::TEXT_BODY,
                          items::rarityColor(def.rarity) });
    {
        // Название — цветом редкости, и рядом словом: одним цветом
        // ценность передавать нельзя.
        char info[96];
        const char* rn = items::rarityName(def.rarity);
        std::snprintf(info, sizeof(info), "%s   x%u", rn ? rn : "", (unsigned)st.count);
        lines.push_back({ info, theme::TEXT_LABEL, theme::TextSecondary });
    }
    // Что это за вещь — словами (ROADMAP 3.3.2, решение автора 28
    // октября 2026): по словам в ширину карточки, а не одной строкой,
    // растягивающей её.
    if (def.about && def.about[0])
        for (std::string& part : ui_.wrappedLines(cfg::tr(def.about),
                                                  layout_.dp(INV_CARD_MIN_W_DP - theme::SPACE_M_DP * 2.f),
                                                  theme::TEXT_LABEL))
            lines.push_back({ std::move(part), theme::TEXT_LABEL, theme::TextPrimary });
    // Прочность — числом: полоса на значке говорит «сколько примерно»,
    // а здесь решают, хватит ли кирки до конца пещеры.
    if (st.wears()) {
        char dur[64];
        if (st.broken())
            std::snprintf(dur, sizeof(dur), "%s", cfg::tr("Broken — repair it first"));
        else
            std::snprintf(dur, sizeof(dur), cfg::tr("Durability %u / %u"),
                          (unsigned)st.durability(), (unsigned)def.maxDurability);
        lines.push_back({ dur, theme::TEXT_LABEL,
                          st.broken() ? theme::Danger : theme::TextSecondary });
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
        add(cfg::tr("Resonance holds +%.0f s"), e.resonanceHold);
        if (n > 0) lines.push_back({ line, theme::TEXT_LABEL, theme::TextPrimary });
        // Фонарь смотрителя (ROADMAP 3.2.11): чем он особенный, видно
        // в карточке, а не только в темноте.
        if (def.lightBlock) lines.push_back({ cfg::tr("Glows while worn"), theme::TEXT_LABEL, theme::TextPrimary });
    }
    // Что вещь даёт в деле — числами (UIC-005): урон, скорость,
    // досягаемость, ступень, что возвращает.
    for (std::string& s : itemStatLines(def)) lines.push_back({ std::move(s), theme::TEXT_LABEL, theme::TextPrimary });
    // Идёт в рецептах и починке за другой предмет (ROADMAP 3.5.9):
    // «В рецептах идёт за камень» — так игрок узнаёт, зачем ему лава.
    if (def.craftAs != items::ITEM_NONE) {
        char line[128];
        std::snprintf(line, sizeof(line), cfg::tr("Counts as %s in recipes"),
                      cfg::lowercase(items::items().name(def.craftAs)).c_str());
        lines.push_back({ line, theme::TEXT_LABEL, theme::TextSecondary });
    }
    // История предмета — строками, как записана (предметы с историей,
    // ROADMAP 3.2.10): длинная строка растянула бы карточку на весь экран.
    if (def.description && def.description[0]) {
        const std::string story = cfg::tr(def.description);
        usize from = 0;
        while (from <= story.size()) {
            const usize nl = story.find('\n', from);
            const std::string part = story.substr(from, nl == std::string::npos ? std::string::npos : nl - from);
            if (!part.empty()) lines.push_back({ part, theme::TEXT_LABEL, theme::TextSecondary });
            if (nl == std::string::npos) break;
            from = nl + 1;
        }
    }
    if (st.enchant.id != combat::EnchantmentId::None) {
        if (const char* en = combat::enchantmentName(st.enchant.id))
            lines.push_back({ en, theme::TEXT_LABEL, theme::Xp });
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
    // Книгу «читают»: прочитанная уходит на полку паузы.
    const char* useLabel = def.category == items::ItemCategory::Book ? cfg::tr("READ")
                                                                     : T(useKey);
    acts.push_back({ useLabel, false, [this, slot]() {
        player::ScreenAction a; a.kind = player::ScreenActionKind::UseItem; a.slot = slot;
        act(a);
    }});

    // Подписи — действием: «Экипировано» на кнопке называло состояние,
    // а «Хотбар» — чужое слово (docs/audits/UI_UX_AUDIT_V1.md, И20).
    if (inHotbar) {
        acts.push_back({ cfg::tr("TAKE IN HAND"), false, [this, slot]() {
            player::ScreenAction a; a.kind = player::ScreenActionKind::EquipHotbar; a.slot = slot;
            act(a);
        }});
    } else {
        acts.push_back({ cfg::tr("TO BELT"), false, [this, inv, slot]() {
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

    // С клавиатуры и геймпада — переложить и разделить: пальцем и
    // мышью это делает перенос (3.5.6, ответ автора 28 октября 2026 —
    // вся игра с геймпада).
    if (pressSource_ == PressSource::Pad || pressSource_ == PressSource::Keys) {
        const u16 count = inv->at(slot).count;
        acts.push_back({ cfg::tr("MOVE"), false, [this, slot, count]() {
            padCarry_ = { true, slot, count };
            selectedInvSlot = -1;
            audio::events().uiClick();
        }});
        if (count >= 2)
            acts.push_back({ cfg::tr("SPLIT"), false, [this, slot, count]() {
                padCarry_ = { true, slot, (u16)(count / 2) };
                selectedInvSlot = -1;
                audio::events().uiClick();
            }});
    }

    // Выбросить необратимо — поэтому с вопросом и в опасном виде.
    // Привязанное (книги, руны навыков) не бросается
    // (items::dropItemFromSlot) — и кнопки у него нет: прежде после
    // подтверждения звучал бросок, а вещь оставалась в сумке.
    if (!def.bound) {
        const items::ItemStack st = inv->at(slot);
        acts.push_back({ T(StrKey::Inv_Drop), true, [this, slot, st]() { askDrop(slot, st); }});
    }

    // ---- Размер: по содержимому ----
    const f32 pad  = layout_.dp(theme::SPACE_M_DP);
    const f32 gap  = layout_.dp(theme::SPACE_S_DP);
    const f32 btnH = layout_.dp(theme::TOUCH_REGULAR_DP);
    const f32 btnPad = layout_.dp(theme::SPACE_S_DP);
    const u32 nActs = (u32)acts.size();

    f32 textW = 0.f;
    for (const Line& l : lines) textW = std::max(textW, ui_.textWidth(l.s, l.scale));
    // Кнопки равной ширины — по самой длинной подписи, иначе она
    // ужимает все три.
    f32 labelW = 0.f;
    for (const Action& a : acts) labelW = std::max(labelW, ui_.textWidth(a.label, theme::TEXT_BODY));
    const f32 rowW = (labelW + btnPad * 2.f) * (f32)nActs + gap * (f32)(nActs - 1);
    const f32 minW = layout_.dp(INV_CARD_MIN_W_DP) - pad * 2.f;
    const f32 wantW = std::max({ textW, rowW, minW }) + pad * 2.f;

    // Кнопки — в ряд по низу карточки. Не хватает места сбоку от
    // ячейки — столбиком: карточка уже и выше, но не выходит за
    // подложку и не мельчит подписи. У компактного окна сумки так
    // бывает у средних ячеек (HudLayout::invLayout, Square).
    SideCard side = sideCardWidth(cell, view, wantW);
    const bool stacked = side.w + 0.5f < wantW && nActs > 1;
    if (stacked)
        side = sideCardWidth(cell, view,
                             std::max({ textW, labelW + btnPad * 2.f, minW }) + pad * 2.f);
    const f32 btnsH = stacked ? btnH * (f32)nActs + gap * (f32)(nActs - 1) : btnH;
    f32 textH = 0.f;
    for (const Line& l : lines) textH += ui_.textHeight(l.scale) + gap;
    const Rect d = sideCardRect(cell, view, side, pad * 2.f + textH + btnsH);
    invCard_ = d;

    // ---- Рисование ----
    //
    // Крышка — до кнопок: касание по карточке не проваливается в
    // ячейки под ней, а кнопки, положенные после, забирают своё.
    ui_.pushCover(d);
    ui_.cutRect(d.x, d.y, d.w, d.h, layout_.dp(theme::CHAMFER_PANEL_DP), withAlpha(theme::Panel, theme::ALPHA_CARD));
    ui_.cutRectOutline(d.x, d.y, d.w, d.h, layout_.dp(theme::CHAMFER_PANEL_DP), layout_.dp(theme::STROKE_DP), theme::Stroke);

    const f32 innerW = d.w - pad * 2.f;
    f32 y = d.y + pad;
    for (const Line& l : lines) {
        const f32 s = ui_.fitScale(l.s, innerW + 0.5f, l.scale);
        ui_.text(l.s, d.x + pad, y, s, l.color);
        y += ui_.textHeight(l.scale) + gap;
    }

    // Кнопки — в ряд по низу карточки или столбиком, подписи одной
    // ступенью.
    const f32 bw = stacked ? innerW : (innerW - gap * (f32)(nActs - 1)) / (f32)nActs;
    // Полпикселя запаса: ширина кнопки посчитана ровно по самой
    // длинной подписи, и на округлении та падала на ступень мельче —
    // на планшете вдвое (проверка компактного окна сумки).
    f32 ls = theme::TEXT_BODY;
    for (const Action& a : acts)
        ls = std::min(ls, ui_.fitScale(a.label, bw - btnPad * 2.f + 0.5f, theme::TEXT_BODY));
    for (u32 i = 0; i < nActs; ++i) {
        const Rect r = stacked
            ? Rect{ d.x + pad, d.y + d.h - pad - btnsH + (f32)i * (btnH + gap), bw, btnH }
            : Rect{ d.x + pad + (f32)i * (bw + gap), d.y + d.h - pad - btnH, bw, btnH };
        const int idx = ui_.pushInteractiveRect(r, acts[i].run);
        invCardButtons_.push_back({ acts[i].label, r });
        const bool pressed = ui_.isInteractivePressed(idx);
        const UiColor accent = acts[i].danger ? theme::Danger : theme::Stroke;

        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
                 pressed ? accent : theme::PanelRaised);
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
                        layout_.dp(acts[i].danger ? theme::STROKE_SELECTED_DP
                                                  : theme::STROKE_DP),
                        accent);
        const f32 tw = ui_.textWidth(acts[i].label, ls);
        ui_.text(acts[i].label, r.x + (r.w - tw) * 0.5f,
                 r.y + (r.h - ui_.textHeight(ls)) * 0.5f, ls,
                 pressed ? theme::TextPrimary
                         : (acts[i].danger ? theme::Danger : theme::TextPrimary));
    }
}

} // namespace ui
