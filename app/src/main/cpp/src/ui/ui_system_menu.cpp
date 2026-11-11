/**
 * @file ui_system_menu.cpp
 * @brief Интерфейс, UiSystem: главное меню, сохранения, миры, правовая информация, слои и снимки мира.
 */
#include "ui_system_internal.h"
#include <cstring>
#include <algorithm>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace ui {

static const char* gMonthNames[12] = {
    "Jan","Feb","Mar","Apr","May","Jun",
    "Jul","Aug","Sep","Oct","Nov","Dec"
};

// ============================================================
// Save / Load
// ============================================================
namespace {
/// Сколько столбцов карточек сохранения: три, пока карточка не уже
/// SAVE_CARD_MIN_W_DP, иначе меньше.
u32 saveCardCols(const HudLayout& L, const Rect& area) {
    const u32 most = save::SaveSlotManager::NUM_SLOTS;
    const f32 gap = L.dp(theme::SPACE_M_DP);
    const f32 minW = L.dp(HudLayout::SAVE_CARD_MIN_W_DP);
    u32 cols = most;
    while (cols > 1 && (area.w - gap * (f32)(cols - 1)) / (f32)cols < minW) --cols;
    return cols;
}

/// Путь файла — строками не шире maxW: перенос после «/» или «\», а
/// кусок без них шире строки — по буквам, не разрывая букву UTF-8.
/// Путь печатался одной строкой и на телефоне в сотню знаков вылезал из
/// колонки (аудит AA-готовности, GAP-UI §7.3). Перенос по словам
/// (wrappedLines) рвал бы его где придётся: в пути нет пробелов, и он —
/// одно «слово»; здесь — по папкам.
std::vector<std::string> pathLines(const UiContext& ui, const std::string& path, f32 maxW, f32 scale) {
    std::vector<std::string> out;
    std::string line;
    usize i = 0;
    while (i < path.size()) {
        usize j = path.find_first_of("/\\", i);
        j = j == std::string::npos ? path.size() : j + 1;
        std::string piece = path.substr(i, j - i);
        i = j;
        if (!line.empty() && ui.textWidth(line + piece, scale) > maxW) {
            out.push_back(line);
            line.clear();
        }
        // Кусок шире строки — по буквам: начало буквы UTF-8 — байт не
        // вида 10xxxxxx.
        while (line.empty() && piece.size() > 1 && ui.textWidth(piece, scale) > maxW) {
            usize cut = 0;
            for (usize k = 1; k <= piece.size(); ++k) {
                if (k < piece.size() && ((u8)piece[k] & 0xC0u) == 0x80u) continue;
                if (ui.textWidth(piece.substr(0, k), scale) > maxW) break;
                cut = k;
            }
            if (cut == 0) {   // и одна буква не влезает — она одна в строке
                cut = 1;
                while (cut < piece.size() && ((u8)piece[cut] & 0xC0u) == 0x80u) ++cut;
            }
            out.push_back(piece.substr(0, cut));
            piece.erase(0, cut);
        }
        line += piece;
    }
    if (!line.empty()) out.push_back(line);
    return out;
}
} // namespace

void UiSystem::drawSaveLoadScreen(player::Player& player) {
    (void)player;
    const char* title = (saveLoadMode == SaveLoadMode::Save)
        ? cfg::tr("SAVE GAME") : cfg::tr("LOAD GAME");
    // Девять карточек влезают — подложка по ним: на планшете три ряда
    // занимали верх листа, а под ними до пояса стоял пустой.
    {
        const Rect a = layout_.menuArea();
        const u32 c = saveCardCols(layout_, a);
        const auto g = layout_.cardGrid(a, c, saveCardHeightDp());
        const u32 n = save::SaveSlotManager::NUM_PROFILES * save::SaveSlotManager::NUM_SLOTS;
        const f32 h = (f32)((n + c - 1) / c) * g.rowStride() - g.gap;
        const Rect fit{ a.x, a.y, a.w, h };
        drawMenuBackdrop(title, h < a.h - 0.5f ? &fit : nullptr);
    }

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
    const u32 cols = saveCardCols(layout_, area);
    const auto grid = layout_.cardGrid(area, cols, saveCardHeightDp());
    const u32 rows = (P * S + cols - 1) / cols;
    const f32 pad = layout_.dp(theme::SPACE_M_DP);
    const f32 line = ui_.textHeight(theme::TEXT_LABEL)
                   + layout_.dp(theme::SPACE_XS_DP);

    // Окно — вся область: карточки на краю режутся, а не пропадают.
    saveScroll.setContentHeight((f32)rows * grid.rowStride() - grid.gap, area.h);
    feedScrollDrag(saveScroll, area);

    ui_.setClip(area);
    for (u32 p = 0; p < P; ++p) {
        for (u32 s = 0; s < S; ++s) {
            const auto& meta = slotMeta[p][s];
            const Rect cell = saveCardRect(p, s);
            if (cell.y + cell.h <= area.y) continue;
            if (cell.y >= area.y + area.h) continue;

            int idx = ui_.pushInteractiveRect(cell, [this, p, s]() {
                saveSlotTapped(p, s);
            });

            // Карточка — как любая плашка интерфейса: занятая поднята,
            // пустая — утоплена. Зелёные и красные карточки были
            // единственными такими в игре.
            bool pressed = ui_.isInteractivePressed(idx);
            const UiColor bg = pressed ? theme::Accent
                             : (meta.exists ? theme::PanelRaised : theme::Panel);
            ui_.cutRect(cell.x, cell.y, cell.w, cell.h, layout_.dp(theme::CHAMFER_CELL_DP), bg);
            ui_.cutRectOutline(cell.x, cell.y, cell.w, cell.h, layout_.dp(theme::CHAMFER_CELL_DP),
                            layout_.dp(theme::STROKE_DP),
                            pressed ? theme::AccentPressed : theme::Stroke);
            const UiColor primary   = pressed ? theme::Ink : theme::TextPrimary;
            const UiColor secondary = pressed ? theme::Ink : theme::TextSecondary;

            const f32 tx = cell.x + pad;
            f32 y = cell.y + pad;

            // Заголовок — какой это слот для игрока: «П1 С1» не читалось
            // (И9). Слот открытого мира назван так же, как на экране
            // миров, остальные — номером по порядку.
            const bool home = (i32)p == homeProfile && (i32)s == homeSlot;
            char hdr[48];
            if (home) std::snprintf(hdr, sizeof(hdr), "%s", T(StrKey::World_Current));
            else      std::snprintf(hdr, sizeof(hdr), cfg::tr("Slot %u"), p * S + s + 1);
            ui_.text(hdr, tx, y, theme::TEXT_LABEL,
                     pressed ? theme::Ink : (home ? theme::Accent : theme::TextSecondary));
            y += line;

            // Кнопка удаления — цель касания обычного размера, а не 36
            // точек, и прижата к правому нижнему углу ячейки.
            auto drawDelete = [&]() {
                const f32 delW = layout_.dp(theme::TOUCH_PRIMARY_DP);
                const f32 delH = layout_.dp(theme::TOUCH_MIN_DP);
                Rect del{ cell.x + cell.w - delW - pad,
                          cell.y + cell.h - delH - pad, delW, delH };
                // Удаление — с вопросом: сохранение не вернуть.
                drawButton(del, T(StrKey::Delete), ButtonTone::Normal, true, [this, p, s]() {
                    askConfirm(T(StrKey::World_DeleteAsk), T(StrKey::Delete), [this, p, s]() {
                        if (onDeleteRequested) onDeleteRequested(p, s);
                    });
                });
            };

            if (meta.exists) {
                // Строки — левее кнопки удаления: на 1280x720 время
                // уходило под неё. Не влезает — мельче, как любая
                // подпись, а не под кнопку.
                const f32 textW = cell.w - pad * 3.f - layout_.dp(theme::TOUCH_PRIMARY_DP);
                auto line1 = [&](const char* str, f32 scale, UiColor c) {
                    ui_.text(str, tx, y, ui_.fitScale(str, textW, scale), c);
                };
                line1(meta.worldName, theme::TEXT_LABEL, primary);
                y += line;

                // Время — часами и минутами, как в паузе: семь тысяч
                // секунд не читаются как «два часа».
                char tbuf[32], buf[64];
                formatPlaytime(meta.playtimeSec, tbuf, sizeof(tbuf));
                std::snprintf(buf, sizeof(buf), cfg::tr("Lv %u  |  %s"),
                              meta.playerLevel, tbuf);
                line1(buf, theme::TEXT_LABEL, secondary);
                y += line;

                time_t ts = (time_t)(meta.timestampMs / 1000ULL);
                struct tm* tmv = std::localtime(&ts);
                if (!meta.openable()) {
                    // Вместо даты — почему не откроется: дата мира,
                    // который не открыть, игроку ничего не даёт.
                    line1(T(StrKey::World_OtherVersion), theme::TEXT_LABEL,
                          pressed ? theme::Ink : theme::Danger);
                } else if (tmv) {
                    char dateBuf[64];
                    std::snprintf(dateBuf, sizeof(dateBuf),
                                  "%02d %s %04d  %02d:%02d",
                                  tmv->tm_mday,
                                  cfg::tr(gMonthNames[tmv->tm_mon % 12]),
                                  tmv->tm_year + 1900,
                                  tmv->tm_hour, tmv->tm_min);
                    line1(dateBuf, theme::TEXT_LABEL, secondary);
                }

                drawDelete();
            } else if (meta.state == save::SlotState::Damaged ||
                       meta.state == save::SlotState::OtherVersion) {
                // Повреждённый мир убирается только явным удалением —
                // тем же, что и целый. Мир с манифестом другой версии
                // (SAVE-007) — без имени: его метаданных не разобрать.
                const char* why = T(meta.state == save::SlotState::OtherVersion
                                        ? StrKey::World_OtherVersion : StrKey::World_Damaged);
                ui_.text(why, tx, y, ui_.fitScale(why, cell.w - pad * 3.f - layout_.dp(theme::TOUCH_PRIMARY_DP),
                                                  theme::TEXT_BODY),
                         pressed ? theme::Ink : theme::Danger);
                drawDelete();
            } else {
                ui_.text(cfg::tr("Empty"), tx, y, theme::TEXT_BODY,
                         pressed ? theme::Ink : theme::TextDisabled);
            }
        }
    }
    ui_.clearClip();
}

void UiSystem::tellUnopenable(const save::SlotMeta& meta) {
    notify(T(meta.state == save::SlotState::OtherVersion ? StrKey::Save_LoadOtherVersion
                                                         : StrKey::Save_LoadDamaged),
           theme::NoticeKind::Danger);
}

// Высота карточки сохранения — от её четырёх строк: заголовок слота,
// имя мира, уровень и время, дата. С заголовком слота (И1, И9) строк
// стало четыре, а высота осталась прежней — дата ложилась на нижнюю
// рамку (docs/audits/UI_UX_AUDIT_V1.md, И22).
//
// Считается в точках и одна на любом экране (Р16): строка — с запасом
// на округление пикселя шрифта (до полупикселя на строку пикселей при
// точке от пикселя), а не по округлённой на этом экране. По
// округлённой карточка на 4:3 выходила на десять точек выше, и в окно
// влезало другое число рядов.
f32 UiSystem::saveCardHeightDp() const {
    const f32 line = ui_.textHeightBound(theme::TEXT_LABEL) / layout_.dp(1.f) + theme::SPACE_XS_DP;
    const f32 dp = theme::SPACE_M_DP * 2.f + line * 4.f - theme::SPACE_XS_DP;
    return std::max(ui::HudLayout::SAVE_CARD_H_DP, dp);
}

Rect UiSystem::saveCardRect(u32 p, u32 s) const {
    const Rect area = layout_.menuArea();
    const u32 cols = saveCardCols(layout_, area);
    const auto grid = layout_.cardGrid(area, cols, saveCardHeightDp());
    const u32 i = p * save::SaveSlotManager::NUM_SLOTS + s;
    Rect cell = grid.at(i % cols, i / cols);
    cell.y -= saveScroll.offset;
    return cell;
}

namespace {
u32 worldCardCols(const HudLayout& L, const Rect& area) {
    const f32 gap = L.dp(theme::SPACE_M_DP);
    const f32 minW = L.dp(HudLayout::WORLD_CARD_MIN_W_DP);
    u32 cols = 3;
    while (cols > 1 && (area.w - gap * (f32)(cols - 1)) / (f32)cols < minW) --cols;
    return cols;
}
} // namespace

Rect UiSystem::worldCardRect(u32 p, u32 s) const {
    const Rect area = layout_.menuArea();
    const u32 cols = worldCardCols(layout_, area);
    // Рост и зазоры — как в сетке три на три: карточке нужны превью,
    // три строки и кнопки; что не влезло — прокруткой.
    const Rect c0 = layout_.menuCell(0, 0, 3, 3);
    const Rect c1 = layout_.menuCell(1, 1, 3, 3);
    const f32 gapX = c1.x - (c0.x + c0.w), gapY = c1.y - (c0.y + c0.h);
    const f32 w = (area.w - gapX * (f32)(cols - 1)) / (f32)cols;
    const u32 i = p * save::SaveSlotManager::NUM_SLOTS + s;
    return { area.x + (f32)(i % cols) * (w + gapX),
             area.y + (f32)(i / cols) * (c0.h + gapY) - worldsScroll.offset,
             w, c0.h };
}

void UiSystem::saveSlotTapped(u32 p, u32 s) {
    const u32 P = save::SaveSlotManager::NUM_PROFILES;
    const u32 S = save::SaveSlotManager::NUM_SLOTS;
    if (p >= P || s >= S) return;
    const save::SlotMeta& meta = slotMeta[p][s];
    const bool home = (i32)p == homeProfile && (i32)s == homeSlot;

    if (saveLoadMode == SaveLoadMode::Save) {
        auto save = [this, p, s]() { if (onSaveRequested) onSaveRequested(p, s); };
        // Свой слот и пустой ничего не теряют. Слот другого мира —
        // тот же, что на экране миров: запись в него стирает тот мир,
        // и повреждённый тоже — его файлы ещё можно выгрузить и спасти.
        if (meta.empty() || home) { save(); return; }
        char q[128];
        if (meta.exists && meta.worldName[0])
            std::snprintf(q, sizeof(q), cfg::tr("Replace the world \"%s\"?"), meta.worldName);
        else
            std::snprintf(q, sizeof(q), "%s", cfg::tr("Replace this world?"));
        askConfirm(q, T(StrKey::World_Replace), save);
        return;
    }

    if (meta.empty()) return;   // открывать нечего
    // Не откроется — сказать сразу, не трогая открытый мир.
    if (!meta.openable()) { tellUnopenable(meta); return; }
    auto load = [this, p, s]() { if (onLoadRequested) onLoadRequested(p, s); };
    if (home) {
        // Тот же мир с диска — это откат: сделанное после сохранения
        // пропадёт.
        askConfirm(cfg::tr("Go back to the last save?"), cfg::tr("GO BACK"), load);
        return;
    }
    // Другой мир: открытый сперва ложится в свой слот, как при выходе
    // в меню, — иначе всё после последнего сохранения терялось молча.
    if (homeProfile >= 0 && onSave) onSave();
    load();
}

namespace {

/// Кнопка с подписью. Одна на весь раздел: три разных вида кнопок на
/// одном экране читаются как три разных по важности действия.
struct BtnStyle {
    UiColor fill, fillPressed, stroke;
};

const BtnStyle BTN_NORMAL { theme::PanelRaised, theme::Accent, theme::Stroke };
const BtnStyle BTN_PRIMARY{ theme::Accent, theme::AccentPressed, theme::Accent };
/// Опасное — рамкой и подписью Danger на панели, а не заливкой: по
/// дизайн-системе (§7, §9) красная заливка — это нажатие, а не вид.
const BtnStyle BTN_DANGER { theme::Panel, theme::Danger, theme::Danger };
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
    // Кнопки — в холсте меню (Р16): на любом экране одно место и один
    // размер. Тёмная полоса под ними — от края экрана: на экране шире
    // холста она шире, а кнопки те же.
    const Rect k = layout_.canvas();
    const f32 x = k.x + pad;
    const f32 btnW = std::max(0.f, std::min(layout_.dp(MAIN_MENU_BUTTON_W_DP),
                                            k.x + k.w - x - pad));
    L.panel = { 0.f, 0.f, std::min(W, x + btnW + pad), H };

    const f32 titleH = ui_.textHeight(MAIN_MENU_TITLE_SCALE);
    L.title = { x, k.y + pad, btnW, titleH };

    // Под «Продолжить» — имя мира: что именно продолжится, читать
    // обязательно — ступенью Label (И10).
    const f32 capH = ui_.textHeight(theme::TEXT_LABEL)
                   + layout_.dp(theme::SPACE_S_DP);
    const f32 top = L.title.y + titleH + pad;
    const u32 N = MainMenuLayout::BUTTONS;

    // Правовая информация — справка, а не шаг игры (решение автора,
    // 3 октября 2026: из настроек — в главное меню). Шестой кнопкой
    // столбца она на низком экране сгоняла его в пары, и надпись в
    // полкнопки мельчала до нечитаемой. Поэтому — отдельно, внизу
    // полосы, тихой кнопкой по ширине надписи: видна до первой игры
    // и не спорит с «Продолжить».
    {
        const f32 h = layout_.minCellH();
        const f32 w = std::min(btnW, ui_.textWidth(T(StrKey::Legal_Open), theme::TEXT_BODY)
                                     + layout_.dp(theme::SPACE_M_DP) * 2.f);
        L.legal = { x, k.y + k.h - pad - h, w, h };
        // Версия — в том же ряду, у правого края холста, над миром: в
        // столбце рядом с правовой кнопкой на низком экране (640x360)
        // она не влезала, а справа от полосы свободно всегда.
        const f32 vx = L.panel.w + pad;
        L.version = { vx, L.legal.y, std::max(0.f, k.x + k.w - pad - vx), h };
    }
    const f32 avail = L.legal.y - gap - top;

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
        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), pressed ? st.fillPressed : st.fill);
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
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

    {
        const Rect r = L.legal;
        const int idx = ui_.pushInteractiveRect(r, [this]() { openScreen(Screen::Legal); });
        const bool pressed = ui_.isInteractivePressed(idx);
        const f32 cut = layout_.dp(theme::CHAMFER_CELL_DP);
        ui_.cutRect(r.x, r.y, r.w, r.h, cut, pressed ? BTN_QUIET.fillPressed : BTN_QUIET.fill);
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, cut, layout_.dp(theme::STROKE_DP), BTN_QUIET.stroke);
        const char* lbl = T(StrKey::Legal_Open);
        const f32 ls = ui_.fitScale(lbl, r.w - layout_.dp(theme::SPACE_S_DP) * 2.f, theme::TEXT_BODY);
        ui_.text(lbl, r.x + (r.w - ui_.textWidth(lbl, ls)) * 0.5f,
                 r.y + (r.h - ui_.textHeight(ls)) * 0.5f, ls,
                 pressed ? theme::Ink : theme::TextSecondary);
    }

    // Версия — мелко и тихо: для отчёта об ошибке, а не для игры. Под
    // ней мир, а не полоса, — со ступенькой тени, как у названия.
    if (!gameVersion.empty() && L.version.w > 0.f) {
        const Rect v = L.version;
        const f32 vs = ui_.fitScale(gameVersion, v.w, theme::TEXT_CAPTION);
        const f32 tx = v.x + v.w - ui_.textWidth(gameVersion, vs);
        const f32 ty = v.y + (v.h - ui_.textHeight(vs)) * 0.5f;
        const f32 off = std::max(1.f, layout_.dp(1.f));
        ui_.text(gameVersion, tx + off, ty + off, vs, withAlpha(theme::Ink, 200));
        ui_.text(gameVersion, tx, ty, vs, theme::TextSecondary);
    }

    // Что продолжится — названием мира.
    if (!currentWorldName.empty()) {
        const Rect c = L.caption;
        const f32 cs = ui_.fitScale(currentWorldName, c.w, theme::TEXT_LABEL);
        const f32 tw = ui_.textWidth(currentWorldName, cs);
        ui_.text(currentWorldName, c.x + (c.w - tw) * 0.5f, c.y, cs, theme::TextSecondary);
    }
}

void UiSystem::drawWorldsScreen() {
    drawMenuBackdrop(T(StrKey::World_Title));
    drawCloseButton([this]() { closeToPrevious(); });

    auto textButton = [&](Rect r, const char* label, const BtnStyle& st,
                          f32 size, std::function<void()> onClick)
    {
        const int idx = ui_.pushInteractiveRect(r, std::move(onClick));
        const bool pressed = ui_.isInteractivePressed(idx);
        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), pressed ? st.fillPressed : st.fill);
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), layout_.dp(theme::STROKE_DP),
                        st.stroke);
        // Подпись — не крупнее, чем встаёт в кнопку с полями.
        const f32 fs = ui_.fitScale(label, r.w - layout_.dp(theme::SPACE_S_DP) * 2.f,
                                    size, r.h - layout_.dp(theme::SPACE_XS_DP) * 2.f);
        const f32 tw = ui_.textWidth(label, fs);
        const bool danger = &st == &BTN_DANGER;
        const UiColor fg = pressed ? (danger ? theme::TextPrimary : theme::Ink)
                         : (&st == &BTN_PRIMARY ? theme::Ink
                         : (danger ? theme::Danger : theme::TextPrimary));
        ui_.text(label, r.x + (r.w - tw) * 0.5f,
                 r.y + (r.h - ui_.textHeight(fs)) * 0.5f, fs, fg);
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
        const f32 room = c0.h - pad * 3.f - layout_.dp(theme::TOUCH_MIN_DP);
        const f32 need = ui_.textHeight(theme::TEXT_LABEL)
                       + (ui_.textHeight(small) + lineGap) * 3.f;
        if (need > room) small = theme::TEXT_CAPTION;
    }

    // Прокрутка — когда столбцов меньше трёх (узкий экран).
    const Rect area = layout_.menuArea();
    {
        const Rect last = worldCardRect(P - 1, S - 1);
        worldsScroll.setContentHeight(last.y + worldsScroll.offset + last.h - area.y, area.h);
        feedScrollDrag(worldsScroll, area);
    }
    ui_.setClip(area);
    for (u32 p = 0; p < P; ++p) {
        for (u32 s = 0; s < S; ++s) {
            const Rect cell = worldCardRect(p, s);
            if (cell.y + cell.h <= area.y || cell.y >= area.y + area.h) continue;
            const auto& meta = slotMeta[p][s];
            const PreviewCell& pv = worldPreview[p][s];

            const bool current = meta.exists && meta.seed == currentWorldSeed;

            // Ссылку на meta в обработчик не кладём: он переживает
            // кадр, а список слотов между кадрами перечитывается.
            const bool exists = meta.exists;
            const save::SlotMeta copy = meta;
            const int idx = ui_.pushInteractiveRect(cell, [this, p, s, copy]() {
                if (copy.empty()) return;
                // Мир, который не откроется, сразу говорит почему, а не
                // после попытки (DECISIONS Р19).
                if (!copy.openable()) { tellUnopenable(copy); return; }
                if (onLoadRequested) onLoadRequested(p, s);
            });
            const bool pressed = ui_.isInteractivePressed(idx) && exists;

            ui_.cutRect(cell.x, cell.y, cell.w, cell.h, layout_.dp(theme::CHAMFER_CELL_DP),
                     pressed ? theme::Accent
                             : (meta.exists ? theme::PanelRaised : theme::Panel));
            ui_.cutRectOutline(cell.x, cell.y, cell.w, cell.h, layout_.dp(theme::CHAMFER_CELL_DP),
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
                ui_.cutRect(box.x, box.y, box.w, box.h, layout_.dp(theme::CHAMFER_CELL_DP),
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
                ui_.cutRectOutline(box.x, box.y, box.w, box.h, layout_.dp(theme::CHAMFER_CELL_DP),
                                layout_.dp(theme::STROKE_DP), theme::Stroke);
            }

            // ---- Текст и кнопки: справа от превью ----
            const f32 tx = meta.exists ? box.x + box.w + pad : cell.x + pad;
            const f32 tw = cell.x + cell.w - pad - tx;
            // Кнопки — во всю цель касания: урезанные до 0.7 (34 dp)
            // были мельче нормы (docs/audits/UI_UX_AUDIT_V1.md, И7).
            const f32 btnH = layout_.dp(theme::TOUCH_MIN_DP);
            const f32 btnW = (tw - pad) * 0.5f;
            const Rect bLeft { tx, cell.y + cell.h - pad - btnH, btnW, btnH };
            const Rect bRight{ tx + btnW + pad, bLeft.y, btnW, btnH };
            // Подписи пары — одной ступенью: «Выгрузить» ужималась
            // сама по себе и выходила мельче соседней «Удалить».
            const f32 btnText = std::min(
                ui_.fitScale(T(StrKey::World_Export), btnW - pad * 2.f, theme::TEXT_BODY,
                             btnH - lineGap * 2.f),
                ui_.fitScale(T(StrKey::Delete), btnW - pad * 2.f, theme::TEXT_BODY,
                             btnH - lineGap * 2.f));

            f32 ty = cell.y + pad;
            if (meta.state == save::SlotState::Damaged ||
                (!meta.exists && meta.state == save::SlotState::OtherVersion)) {
                // В слоте лежит мир, которого не собрать, или мир с
                // манифестом другой версии игры (SAVE-007). Пустым его не
                // показать: запись или загрузка файла туда стёрли бы его
                // без вопроса. Убрать — только явным удалением.
                const char* why = T(meta.state == save::SlotState::OtherVersion
                                        ? StrKey::World_OtherVersion : StrKey::World_Damaged);
                ui_.text(fitText(why, tw, theme::TEXT_LABEL), tx, ty, theme::TEXT_LABEL, theme::Danger);
                textButton(bRight, T(StrKey::Delete), BTN_DANGER, btnText,
                           [this, p, s]() {
                               askConfirm(T(StrKey::World_DeleteAsk),
                                          T(StrKey::Delete), [this, p, s]() {
                                              if (onDeleteRequested)
                                                  onDeleteRequested(p, s);
                                          });
                           });
                continue;
            }
            if (!meta.exists) {
                ui_.text(T(StrKey::World_Empty), tx, ty, small,
                         theme::TextDisabled);
                // В пустой мир можно ПРИНЕСТИ файл — это единственное,
                // что с пустой ячейкой вообще можно сделать.
                textButton(bRight, T(StrKey::World_Import), BTN_NORMAL, btnText,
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

            // Время — часами и минутами словами, как у сохранений:
            // «0:30» не говорило, полчаса это или полминуты (И9).
            char tbuf[32];
            formatPlaytime(meta.playtimeSec, tbuf, sizeof(tbuf));
            std::snprintf(buf, sizeof(buf), "%s %u   %s",
                          T(StrKey::Hud_Level), meta.playerLevel, tbuf);
            ui_.text(fitText(buf, tw, small), tx, ty, small, theme::TextSecondary);
            ty += ui_.textHeight(small) + lineGap;

            if (!meta.openable() && ty + ui_.textHeight(small) <= bLeft.y)
                ui_.text(fitText(T(StrKey::World_OtherVersion), tw, small), tx, ty,
                         small, theme::Danger);
            else if (current && ty + ui_.textHeight(small) <= bLeft.y)
                ui_.text(T(StrKey::World_Current), tx, ty, small, theme::Accent);

            textButton(bLeft, T(StrKey::World_Export), BTN_NORMAL, btnText,
                       [this, p, s]() {
                           if (onExportRequested) onExportRequested(p, s);
                       });
            // Удаление спрашивает: мир, которого не вернуть, не
            // удаляют одним касанием по тесной кнопке.
            textButton(bRight, T(StrKey::Delete), BTN_DANGER, btnText,
                       [this, p, s]() {
                           askConfirm(T(StrKey::World_DeleteAsk),
                                      T(StrKey::Delete), [this, p, s]() {
                                          if (onDeleteRequested)
                                              onDeleteRequested(p, s);
                                      });
                       });
        }
    }
    ui_.clearClip();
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
    const f32 infoH = ui_.textHeightBound(theme::TEXT_LABEL) * 2.f + layout_.dp(theme::SPACE_XS_DP);

    // Карта — квадрат слева, насколько позволяет высота и чуть больше
    // половины ширины: справа нужно место под три ряда кнопок.
    const f32 side = std::max(0.f, std::min(panel.h - pad * 2.f,
                                            (panel.w - pad * 2.f - colGap) * 0.55f));
    L.map = { panel.x + pad, panel.y + pad, side, side };

    f32 x = L.map.x + side + colGap;
    const f32 w = std::min(std::max(0.f, panel.x + panel.w - pad - x),
                           layout_.dp(GEN_CONTROLS_MAX_W_DP));
    // Карта и столбец — одним блоком по середине: столбец уже
    // остатка ширины, и прижатый влево блок оставлял справа пустую
    // полосу.
    const f32 shift = std::max(0.f, (panel.w - pad * 2.f - (side + colGap + w)) * 0.5f);
    L.map.x += shift;
    x += shift;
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
    const f32 contentH = std::max(side, L.around.y + L.around.h - L.map.y);
    L.panel = { L.map.x - pad, panel.y, side + colGap + w + pad * 2.f, contentH + pad * 2.f };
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
    // Текст — не шире LEGAL_MAX_W_DP и по середине: строка лицензии во
    // всю ширину монитора — больше ста знаков, и глаз терял начало
    // следующей. Подложка — по панели.
    Rect panel = layout_.menuArea();
    {
        const f32 w = std::min(panel.w, layout_.dp(LEGAL_MAX_W_DP)
                                        + layout_.dp(theme::PANEL_PAD_DP) * 2.f);
        panel.x += (panel.w - w) * 0.5f;
        panel.w = w;
    }
    drawMenuBackdrop(T(StrKey::Legal_Title), &panel);
    drawCloseButton([this]() { closeToPrevious(); });

    ui_.cutRect(panel.x, panel.y, panel.w, panel.h, layout_.dp(theme::CHAMFER_PANEL_DP), theme::Panel);
    ui_.cutRectOutline(panel.x, panel.y, panel.w, panel.h, layout_.dp(theme::CHAMFER_PANEL_DP),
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
    const GenLayersLayout L = genLayersLayout();
    drawMenuBackdrop(T(StrKey::GenL_Title), &L.panel);
    drawCloseButton([this]() { closeToPrevious(); });

    const Rect panel = L.panel;
    ui_.cutRect(panel.x, panel.y, panel.w, panel.h, layout_.dp(theme::CHAMFER_PANEL_DP), theme::Panel);
    ui_.cutRectOutline(panel.x, panel.y, panel.w, panel.h, layout_.dp(theme::CHAMFER_PANEL_DP),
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
    drawButton(L.prev, "\xE2\x86\x90", ButtonTone::Normal, true, [this]() {
        genView.layer = (genView.layer + count - 1) % count;
    });
    drawButton(L.next, "\xE2\x86\x92", ButtonTone::Normal, true, [this]() {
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
    drawScreenScrim(theme::ALPHA_SCRIM);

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
    ui_.cutRect(panel.x, panel.y, panel.w, panel.h, layout_.dp(theme::CHAMFER_PANEL_DP), theme::Panel);
    ui_.cutRectOutline(panel.x, panel.y, panel.w, panel.h, layout_.dp(theme::CHAMFER_PANEL_DP),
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
        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
                 enabled ? (pressed ? st.fillPressed : st.fill) : theme::Panel);
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), layout_.dp(theme::STROKE_DP),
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
        y += ui_.textHeightBound(theme::TEXT_LABEL) + gap;
    }

    // ---- Размер области ----
    {
        ui_.text(T(StrKey::Iso_Size), leftX, y, theme::TEXT_LABEL,
                 theme::TextSecondary);
        y += ui_.textHeightBound(theme::TEXT_LABEL) + layout_.dp(theme::SPACE_XS_DP);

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
        ui_.cutRect(value.x, value.y, value.w, value.h, layout_.dp(theme::CHAMFER_CELL_DP), theme::PanelRaised);
        ui_.cutRectOutline(value.x, value.y, value.w, value.h, layout_.dp(theme::CHAMFER_CELL_DP),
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
        y += ui_.textHeightBound(theme::TEXT_LABEL) + layout_.dp(theme::SPACE_XS_DP);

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
            ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
                     active ? theme::Accent
                            : (pressed ? theme::PanelRaised : theme::Panel));
            ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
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
            y += ui_.textHeightBound(theme::TEXT_BODY) + layout_.dp(theme::SPACE_XS_DP);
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
            y += ui_.textHeightBound(theme::TEXT_CAPTION) + layout_.dp(theme::SPACE_XS_DP);
            for (const std::string& line : pathLines(ui_, iso.savedPath, leftW, theme::TEXT_CAPTION)) {
                ui_.text(line, leftX, y, theme::TEXT_CAPTION, theme::TextSecondary);
                y += ui_.textHeightBound(theme::TEXT_CAPTION);
            }
            y += gap;
        }
    }

    // ---- Предпросмотр: настоящая картинка того же рендера ----
    {
        const f32 previewH = panel.h - pad * 2.f - rowH - gap;
        const Rect pv{ rightX, panel.y + pad, rightW, previewH };
        ui_.cutRect(pv.x, pv.y, pv.w, pv.h, layout_.dp(theme::CHAMFER_CELL_DP), theme::Ink);
        ui_.cutRectOutline(pv.x, pv.y, pv.w, pv.h, layout_.dp(theme::CHAMFER_CELL_DP),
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
    drawScreenScrim(theme::ALPHA_SCRIM);

    const Rect title = layout_.menuTitle();
    ui_.text(T(StrKey::World_New), title.x,
             title.y + (title.h - ui_.textHeight(theme::TEXT_TITLE)) * 0.5f,
             theme::TEXT_TITLE, theme::TextPrimary);

    drawCloseButton([this]() { closeToPrevious(); });

    const NewWorldLayout NW = newWorldLayout();
    const f32 pad = layout_.dp(theme::SPACE_M_DP);
    // Подписи полей — Label: «название» и «зерно» читать обязательно
    // (И10).
    const f32 small = theme::TEXT_LABEL;

    auto textButton = [&](Rect r, const char* label, const BtnStyle& st,
                          f32 size, std::function<void()> onClick)
    {
        const int idx = ui_.pushInteractiveRect(r, std::move(onClick));
        const bool pressed = ui_.isInteractivePressed(idx);
        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), pressed ? st.fillPressed : st.fill);
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), layout_.dp(theme::STROKE_DP),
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
            // Клавиатура — пальцу и геймпаду; мышью и клавиатурой
            // компьютера печатают клавишами (решение автора 3 октября).
            if (pressSource_ == PressSource::Touch || pressSource_ == PressSource::Pad)
                newWorldKeyboard = true;
        });
        (void)idx;
        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), theme::Panel);
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
                        layout_.dp(focused ? theme::STROKE_SELECTED_DP
                                           : theme::STROKE_DP),
                        focused ? theme::Accent : theme::Stroke);

        ui_.text(label, r.x + pad, r.y + layout_.dp(theme::SPACE_XS_DP),
                 small, theme::TextSecondary);

        const f32 ty = r.y + r.h - pad - ui_.textHeight(theme::TEXT_BODY);
        const f32 caretW = layout_.dp(theme::STROKE_SELECTED_DP);
        const f32 caretGap = layout_.dp(theme::SPACE_XS_DP);
        if (te.empty()) {
            // Подсказка серым: пустое поле без неё не объясняет, что
            // будет, если ничего не набирать. У набираемого поля она —
            // правее курсора: курсор стоял поверх её первой буквы
            // (docs/audits/UI_UX_AUDIT_V1.md, И22).
            const f32 hx = r.x + pad + (focused ? caretW + caretGap : 0.f);
            ui_.text(hint, hx, ty, ui_.fitScale(hint, r.x + r.w - pad - hx, theme::TEXT_BODY),
                     theme::TextDisabled);
        } else {
            ui_.text(te.text(), r.x + pad, ty, theme::TEXT_BODY,
                     theme::TextPrimary);
        }
        // Курсор виден только у того поля, которое набирают: после
        // набранного, а в пустом — в самом начале.
        if (focused) {
            const f32 cx = te.empty() ? r.x + pad
                         : r.x + pad + ui_.textWidth(te.text(), theme::TEXT_BODY) + caretGap;
            ui_.rect(cx, ty, caretW, ui_.textHeight(theme::TEXT_BODY), theme::Accent);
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
    // Спрятана — на её месте одна строка о том, как набрать.
    if (newWorldKeyboard) {
        drawKeyboard(NW.keyboard);
    } else {
        // Подсказка — тем, чем сейчас ходят: геймпадом — выбрать поле,
        // на компьютере — печатать, пальцем — нажать на поле.
        const bool pad = ui_.focusVisible() && navSource_ == NavSource::Pad;
        const char* how = T(pad ? StrKey::World_SelectToType
                            : desktop_ ? StrKey::World_TypeOnKeys : StrKey::World_TapToType);
        const f32 hs = ui_.fitScale(how, NW.keyboard.w, theme::TEXT_LABEL);
        ui_.text(how, NW.keyboard.x + (NW.keyboard.w - ui_.textWidth(how, hs)) * 0.5f,
                 NW.keyboard.y + layout_.dp(theme::SPACE_XL_DP), hs, theme::TextSecondary);
    }
}

// ------------------------------------------------------------
// Клавиатура компьютера в полях ввода (К5, W3).
//
// Текст набирался только экранной клавиатурой игры: событий набора
// платформа не принимала. Теперь набранное приходит текстом (App::onText)
// — буквы любой раскладки, — а служебные клавиши — клавишами.
// ------------------------------------------------------------
void UiSystem::typeText(const char* utf8) {
    if (!utf8 || !textEntryActive()) return;
    const usize len = std::strlen(utf8);
    for (usize i = 0; i < len; ) {
        const u32 cp = utf8Next(utf8, len, i);
        if (cp >= 0x20) activeField().insert(cp);
    }
}

bool UiSystem::typeKey(platform::KeyCode k) {
    if (!textEntryActive()) return false;
    switch (k) {
        case platform::KeyCode::Backspace:
            activeField().backspace();
            return true;
        case platform::KeyCode::Tab:
            // У метки поле одно.
            if (markerEdit_.on) return true;
            newWorldField = newWorldField == WorldField::Name ? WorldField::Seed
                                                              : WorldField::Name;
            return true;
        case platform::KeyCode::Enter:
            if (markerEdit_.on) { markerEditorConfirm(); return true; }
            if (onCreateWorld) onCreateWorld(newWorldName.text(), newWorldSeed.text());
            return true;
        default:
            return false;
    }
}

} // namespace ui
