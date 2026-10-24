/**
 * @file hud_layout.h
 * @brief Раскладка HUD — единственный источник геометрии интерфейса.
 */
#pragma once
#include "../core/types.h"
#include "ui_types.h"
#include "ui_theme.h"
#include <algorithm>
#include <cmath>

namespace ui {

/// Безопасная зона: отступы от краёв экрана в точках, по физическим
/// сторонам экрана — вырез камеры (platform::Window::safeArea). С
/// targetSdk 35 окно всегда заходит под вырез, и отступы приходят из
/// системы (UiSystem::setSafeInsets); элементы HUD отступают от них
/// здесь, остальные — от физических краёв HudLayout::safeLeft и
/// соседей.
struct SafeInsets {
    f32 left = 0.f, top = 0.f, right = 0.f, bottom = 0.f;
};

/// К какому углу экрана привязана круглая кнопка.
enum class PadAnchor : u8 { BottomLeft, BottomRight, TopRight };

/// Круглая кнопка по умолчанию: отступ от угла и диаметр, всё в dp.
///
/// Порядок обязан совпадать с config::ButtonSlot — по нему
/// раскладываются сохранённые пользовательские сдвиги.
struct PadDef {
    PadAnchor   anchor;
    f32         dx, dy;
    f32         diameter;
    const char* label;
};

/// Места подобраны счётом, а не на глаз: проверка перебирает шесть
/// разрешений и требует ноль пересечений с HUD и между собой.
/// Диаметры — не меньше 48 dp, ниже палец промахивается; прежние
/// ITM и CAM были 44 dp.
inline constexpr PadDef PAD_BUTTONS[] = {
    { PadAnchor::BottomRight, 150.f, 150.f, 84.f, "ATK" },
    { PadAnchor::BottomRight, 140.f, 236.f, 52.f, "FIN" },
    { PadAnchor::BottomRight, 238.f, 104.f, 60.f, "JMP" },
    // Здесь была RUN, 64 dp на левой половине. Бег переехал на
    // двойное нажатие джойстика, и место освободилось — левая
    // половина экрана и так тесная.
    { PadAnchor::BottomRight, 252.f, 192.f, 52.f, "DIG" },
    { PadAnchor::BottomLeft,   56.f, 226.f, 52.f, "PUT" },
    { PadAnchor::BottomLeft,  150.f, 196.f, 52.f, "USE" },
    { PadAnchor::BottomLeft,  152.f, 116.f, 52.f, "ITM" },
    { PadAnchor::TopRight,     42.f, 212.f, 52.f, "CAM" },
    // Рывок — на левой половине, у большого пальца, которым и
    // держат направление: рвутся ТУДА, КУДА ИДУТ, и тянуться за
    // этим через весь экран нечем.
    { PadAnchor::BottomLeft,  246.f, 132.f, 56.f, "DSH" },
    // Защита — на той же руке, что и атака: блок и удар чередуют
    // одним пальцем, и тянуться за защитой через весь экран нельзя.
    // Левая половина для неё не годится вовсе: под щитом надо ещё и
    // отступать, а там лежит джойстик.
    //
    // Место не выбрано на глаз: перебором по всем семи проверяемым
    // экранам и обоим зеркалам оно даёт 12 dp запаса при требуемых
    // шести — и это ближайшая к «ATK» точка, у которой такой запас
    // есть. Ближе к большому пальцу свободных мест уже нет.
    //
    // Последней в списке, а не по смыслу рядом с «ATK»: порядок
    // здесь обязан совпадать с config::ButtonSlot, а тот — порядок
    // хранения раскладки в settings.cfg.
    { PadAnchor::BottomRight, 206.f, 244.f, 56.f, "BLK" },
};
constexpr u32 PAD_BUTTON_COUNT =
    (u32)(sizeof(PAD_BUTTONS) / sizeof(PAD_BUTTONS[0]));

/// Геометрия HUD.
///
/// И отрисовка, и проверка касания берут прямоугольники ОТСЮДА.
///
/// Раньше модель жила здесь, а отрисовка HUD считала свои числа
/// заново и без общего масштаба. На 1280x720 расхождение
/// доходило до 191 точки, четыре кнопки реально накрывали HUD, а
/// проверка наложений рапортовала «ни одного»: она сверяла модель с
/// моделью. При высоте 1080 расхождение было ровно ноль — на таком
/// телефоне игру и смотрели.
///
/// Все размеры заданы в dp и переводятся через настоящую плотность
/// экрана (ui_theme.h, раздел 1). Прежний hudScale = screenH / 1080
/// считал от числа пикселей и давал на двух телефонах одного размера
/// кнопки, различающиеся в полтора раза.
class HudLayout {
public:
    HudLayout() = default;
    /// si — по физическим сторонам экрана, так и хранятся. Раскладка
    /// левши строится как обычная и отражается в конце (flip), поэтому
    /// края для расчёта до отражения (закрытые left()/right()) берут
    /// отступы переставленными: иначе вырез слева доставался бы правому
    /// краю, а кнопки отражались бы ровно под камеру.
    HudLayout(f32 screenW, f32 screenH, theme::Metrics m, SafeInsets si,
              bool mirrored = false)
        : w_(screenW), h_(screenH), m_(m.fittedTo(screenW, screenH)), si_(si),
          mirror_(mirrored) {}

    /// Раскладка для левши: зеркалится ВЕСЬ экран, а не одни кнопки.
    ///
    /// Раньше отражалось только управление, а столбец навигации
    /// оставался справа — и кнопки левши приезжали ровно
    /// под него. На 1280x720 «PUT» попадала под навигацию. Ловить это
    /// подбором координат бессмысленно: если зеркалить всё, зеркальный
    /// случай устроен точно так же, как обычный, и проверять его
    /// достаточно один раз.
    bool mirrored() const { return mirror_; }

    f32 width()  const { return w_; }
    f32 height() const { return h_; }
    const theme::Metrics& metrics() const { return m_; }

    f32 dp(f32 v) const { return m_.dp(v); }

private:
    /// Отражение по горизонтали. Применяется в самом конце, ко всему
    /// одинаково, — поэтому зеркальная раскладка не может разойтись с
    /// обычной.
    Rect flip(Rect r) const {
        if (mirror_) r.x = w_ - (r.x + r.w);
        return r;
    }
    f32 flipX(f32 x) const { return mirror_ ? w_ - x : x; }

    // ---- края рабочей области — до отражения ----
    //
    // Только для расчёта внутри раскладки: прямоугольник строится от
    // этих краёв как у правши и отражается flip. У левши левый и правый
    // отступ здесь переставлены — после отражения вырез окажется там,
    // где он на самом деле. Снаружи края читаются физическими —
    // safeLeft() и соседи.
    f32 left()   const { return mirror_ ? si_.right : si_.left; }
    f32 top()    const { return si_.top; }
    f32 right()  const { return w_ - (mirror_ ? si_.left : si_.right); }
    f32 bottom() const { return h_ - si_.bottom; }

public:

    // ---- края рабочей области на экране ----
    /// Физические края области вне выреза, в точках экрана, — для всех,
    /// кто кладёт что-то у края сам (подсказки, пузыри).
    f32 safeLeft()   const { return si_.left; }
    f32 safeTop()    const { return si_.top; }
    f32 safeRight()  const { return w_ - si_.right; }
    f32 safeBottom() const { return h_ - si_.bottom; }

    // ---- полоса опыта: во всю рабочую ширину, вверху ----
    Rect xpBar() const {
        return flip({ left(), top() + dp(theme::SPACE_XS_DP),
                      right() - left(), dp(XP_BAR_H_DP) });
    }
    /// Полоса строки «уровень и опыт» под полосой опыта
    /// (UiSystem::drawXpBar): по высоте — строка подписи, по ширине —
    /// как полоса (сама строка — у столбца навигации). Значки состояний
    /// встают под ней, а не на неё.
    Rect xpLine() const {
        const Rect xb = xpBar();
        return { xb.x, xb.y + xb.h + dp(theme::SPACE_XS_DP), xb.w,
                 textPx(theme::TEXT_LABEL) };
    }

    // ---- плашка подгрузки: сверху по центру ----
    //
    // Раньше на время генерации мира весь экран затемнялся плотной
    // заливкой. Мир при этом уже нарисован и уже играбелен: чанки
    // подгружаются вокруг игрока, ближние готовы первыми. Гасить всё
    // ради полосы прогресса — значит прятать от игрока ровно то, ради
    // чего он ждёт.
    //
    // Верх по центру свободен: слева полосы ресурсов, справа столбец
    // навигации, а между ними ничего нет.
    Rect loadingPanel() const {
        const f32 wdt = dp(LOADING_W_DP);
        const f32 hgt = dp(LOADING_H_DP);
        const Rect xb = xpBar();
        // По центру рабочей области — через flip, как всё остальное:
        // у левши отступы выреза переставлены (left/right до
        // отражения), и середина между ними без отражения съехала бы
        // к вырезу.
        return flip({ left() + (right() - left() - wdt) * 0.5f,
                      xb.y + xb.h + dp(theme::SPACE_M_DP), wdt, hgt });
    }

    // ---- полоса цели: сверху по центру, под плашкой подгрузки ----
    //
    // Сверху и по центру, потому что это единственное место, куда
    // игрок смотрит не отрываясь от боя: по краям сидят джойстик,
    // кнопки и свои полосы, а середина верха пуста.
    //
    // Под плашкой подгрузки, а не на её месте: чанки подтягиваются и
    // посреди драки, и две надписи, наехавшие друг на друга, хуже
    // одной, стоящей чуть ниже. Место для плашки считается всегда —
    // тогда полоса не прыгает, когда та появляется и исчезает.
    // ---- полоса цели: сверху по центру, В ТОЙ ЖЕ полосе высоты,
    //      что и плашка подгрузки ----
    //
    // Делят они её не по небрежности. Верхняя середина узкого экрана
    // (640 dp в ширину, 360 в высоту — это и 1280x720, и 960x540)
    // занята целиком: полоса опыта сверху, полосы ресурсов слева,
    // столбец навигации справа, служебные строки под ними, а с 88-й
    // точки снизу подпирают экранные кнопки. Свободного места под
    // ВТОРУЮ постоянную плашку там просто нет — это показала
    // проверка раскладки, а не глазомер.
    //
    // Зато делить его можно: плашка подгрузки — временный слой
    // поверх игры (см. выше), а полоса цели живёт в бою. Совпасть
    // они могут, но тогда плашка честно перекрывает полосу, как и
    // положено слою поверх.
    //
    // Имя цели — ВНУТРИ полосы, а не строкой над ней: отдельная
    // строка стоила бы ещё двадцати точек высоты, которых нет.
    Rect targetBar() const {
        const f32 wdt = dp(TARGET_W_DP);
        const Rect xb = xpBar();
        // Через flip: середина между отступами выреза, а они у левши
        // переставлены (см. loadingPanel).
        return flip({ left() + (right() - left() - wdt) * 0.5f,
                      xb.y + xb.h + dp(theme::SPACE_M_DP), wdt, dp(TARGET_H_DP) });
    }

    // ---- полосы ресурсов: слева под опытом ----
    static constexpr u32 RES_BARS = 3;   ///< здоровье, мана, выносливость
    Rect resourceBar(u32 i) const {
        const f32 h = resBarH(), gap = dp(theme::SPACE_XS_DP);
        const Rect xb = xpBar();
        return flip({ left() + dp(theme::SPACE_L_DP),
                      xb.y + xb.h + dp(theme::SPACE_M_DP) + (f32)i * (h + gap),
                      dp(RES_BAR_W_DP), h });
    }

    // ---- кошелёк: сразу под полосами ----
    /// Золото — строкой под Резонансом: он занял слот, где она была.
    Rect goldLine() const {
        const Rect rb = resonanceBar();
        return { rb.x, rb.y + rb.h + dp(theme::SPACE_XS_DP),
                 dp(RES_BAR_W_DP), dp(GOLD_LINE_H_DP) };
    }

    // ---- воздух: показывается только под водой ----
    Rect airBar() const {
        const Rect gl = goldLine();
        return { gl.x, gl.y + gl.h + dp(theme::SPACE_XS_DP),
                 dp(RES_BAR_W_DP), dp(RES_BAR_H_DP) * 0.6f };
    }

    /// Служебные показания: частота кадров и координаты.
    ///
    /// Стояли по постоянным 180 и 204 точкам от верха экрана — а
    /// полосы ресурсов считаются от плотности: на 420 dpi они кончают
    /// ся на 194-й точке, на 480 — на 222-й. Счётчик кадров лежал
    /// прямо на полосе выносливости, а на плотном экране накрывал все
    /// три полосы разом.
    ///
    /// Сам столбец полос занят целиком — от опыта до круглых кнопок,
    /// — и двух строк в нём нет ни на одном размере. Зато СПРАВА от
    /// него, в той же полосе высоты, пусто: полосы кончаются на своей
    /// ширине, плашка подгрузки висит выше, столбец навигации — у
    /// правого края. Туда показания и уходят: слева, сразу за
    /// полосами, и ничего не закрывая.
    ///
    /// Раньше они стояли по центру верха. Это было не плохо, но
    /// середина — место важных уведомлений, и делить её со счётчиком
    /// кадров незачем.
    static constexpr u32 DEBUG_LINES = 2;   ///< кадры, координаты
    /// Строка служебного блока (кадры, координаты): блок — элемент
    /// «Раскладки интерфейса» (item, ITEM_DEBUG), строки делят его
    /// поровну.
    Rect debugLine(u32 i) const {
        const Rect b = item(ITEM_DEBUG);
        const f32 h = b.h / (f32)DEBUG_LINES;
        return { b.x, b.y + (f32)i * h, b.w, h };
    }
    /// Служебные строки — к ближнему краю экрана: у правого края
    /// текст прижат вправо, к кнопкам меню и сумки.
    bool debugAlignRight() const {
        const Rect b = item(ITEM_DEBUG);
        return b.x + b.w * 0.5f > w_ * 0.5f;
    }

    /// Нижняя граница служебных строк. Важные уведомления всплывают
    /// в той же середине и обязаны начинаться ниже.
    f32 debugBottom() const {
        const Rect last = debugLine(DEBUG_LINES - 1);
        return last.y + last.h;
    }

    // ---- элементы «Раскладки интерфейса» (ROADMAP 3.3.9) ----
    //
    // Миникарта и служебная строка (счётчик кадров, координаты) стоят
    // у столбца навигации — рядом с кнопками меню и сумки, под значками
    // состояний (решение автора 19 октября 2026), а игрок двигает их и
    // меняет им размер на экране раскладки, как экранные кнопки. Сдвиг —
    // в точках холста от места по умолчанию и как у правши: у левши он
    // отражается вместе со всем HUD, и одно и то же место выходит на
    // любом экране (Р16). Элемент целиком в безопасной области: за край
    // его не утащить.
    //
    // Номера — те же, что cfg::HudItemSlot (порядок хранения в
    // settings.cfg).
    static constexpr u32 ITEM_MINIMAP = 0;
    static constexpr u32 ITEM_DEBUG   = 1;
    static constexpr u32 ITEMS        = 2;
    struct ItemPlace { f32 dx = 0.f, dy = 0.f, size = 1.f; };
    void setItemPlace(u32 i, ItemPlace p) { if (i < ITEMS) items_[i] = p; }
    ItemPlace itemPlace(u32 i) const { return i < ITEMS ? items_[i] : ItemPlace{}; }

    /// Сторона значка состояния — она же высота их ряда.
    f32 statusIconSize() const {
        // Не уже подписи при самом мелком шрифте: на маленьком экране у
        // нижней границы масштаба (Р16) пиксель шрифта не мельчает
        // дальше одного пикселя экрана, а значок в 24 точки — мельчает,
        // и «FIRE» вылезал за рамку.
        const f32 label = (f32)STATUS_LABEL_CHARS * 6.f * glyphPx(theme::TEXT_CAPTION)
                        + dp(2.f) * 2.f;
        return std::max(dp(STATUS_ICON_DP), label);
    }

    /// Места элементов по умолчанию при штатном размере — ещё не
    /// отражённые (как у правши).
    ///
    /// Служебная строка — у столбца навигации, под рядом значков
    /// состояний; в ширину — не дальше плашки подгрузки (на тесном
    /// экране середина верха ей не отдаётся). Не уже DEBUG_MIN_W_DP:
    /// столько рядом с плашкой нет (крупный интерфейс, вырез) — строка
    /// под серединой верха: плашкой подгрузки, полосой цели и строкой
    /// задания, когда та наверху. Миникарта — под строкой у того же
    /// края. Если там круглые кнопки (тесный экран — они поднимаются к
    /// верху), миникарта встаёт на место строки, меньше — сколько есть
    /// до кнопок, но не меньше MINIMAP_MIN_DP, а строка — левее неё.
    struct ItemHomes { Rect debug, minimap; };
    ItemHomes itemHomes() const {
        const f32 gap = dp(theme::SPACE_S_DP);
        const f32 navLeft = right() - dp(theme::SPACE_L_DP) - dp(theme::TOUCH_REGULAR_DP);
        const f32 edge = navLeft - gap;
        const Rect xl = xpLine();
        const f32 top = xl.y + xl.h + dp(theme::SPACE_XS_DP) + statusIconSize() + gap;
        const f32 dh = dp(DEBUG_LINE_H_DP) * (f32)DEBUG_LINES;
        // Правый край плашки подгрузки, как у правши: она по середине.
        const f32 lpRight = left() + (right() - left() + dp(LOADING_W_DP)) * 0.5f + gap;
        const Rect lp = loadingPanel(), tb = targetBar();
        f32 midBottom = std::max(lp.y + lp.h, tb.y + tb.h);
        if (questOnTop()) {
            const Rect qt = questTracker();
            midBottom = std::max(midBottom, qt.y + qt.h);
        }
        midBottom = std::max(top, midBottom + gap);
        auto debugTo = [&](f32 rightEdge) {
            const f32 room = rightEdge - lpRight;
            const f32 w = std::clamp(room, dp(DEBUG_MIN_W_DP), dp(DEBUG_W_DP));
            return Rect{ rightEdge - w, room < dp(DEBUG_MIN_W_DP) ? midBottom : top, w, dh };
        };
        // Самый высокий верх круглой кнопки в полосе [x0, x1] ниже y0.
        auto padTop = [&](f32 x0, f32 x1, f32 y0) {
            f32 t = h_;
            for (u32 i = 0; padOnHud_ && i < PAD_BUTTON_COUNT; ++i) {
                const PadCircle c = padButton(i);
                const f32 cx = mirror_ ? w_ - c.cx : c.cx;   // как у правши
                if (cx + c.r <= x0 || cx - c.r >= x1 || c.cy + c.r <= y0) continue;
                t = std::min(t, c.cy - c.r);
            }
            return t - dp(PAD_CLEAR_DP);
        };
        const f32 d0 = dp(MINIMAP_DP);
        ItemHomes h;
        h.debug = debugTo(edge);
        const f32 under = h.debug.y + dh + gap;
        if (padTop(edge - d0, edge, under) >= under + d0) {
            h.minimap = { edge - d0, under, d0, d0 };
            return h;
        }
        const f32 d = std::clamp(padTop(edge - d0, edge, top) - top, dp(MINIMAP_MIN_DP), d0);
        h.minimap = { edge - d, top, d, d };
        h.debug = debugTo(h.minimap.x - gap);
        return h;
    }

    /// Место элемента по умолчанию при размере `size` — уже отражённое.
    /// Размер растёт от угла у столбца навигации: правый верхний у
    /// правши остаётся на месте.
    Rect itemHome(u32 i, f32 size) const {
        const ItemHomes hs = itemHomes();
        const Rect b = i == ITEM_DEBUG ? hs.debug : hs.minimap;
        const f32 w = b.w * size, hh = b.h * size;
        return flip({ b.x + b.w - w, b.y, w, hh });
    }

    /// Где элемент стоит: место по умолчанию, сдвиг и размер игрока, в
    /// пределах безопасной области.
    Rect item(u32 i) const {
        const ItemPlace p = itemPlace(i);
        Rect r = itemHome(i, p.size);
        r.x += dp(mirror_ ? -p.dx : p.dx);
        r.y += dp(p.dy);
        r.x = std::clamp(r.x, safeLeft(), std::max(safeLeft(), safeRight() - r.w));
        r.y = std::clamp(r.y, safeTop(), std::max(safeTop(), safeBottom() - r.h));
        return r;
    }
    /// Сдвиг (как у правши, в точках холста), при котором элемент
    /// размера `size` встанет левым верхним углом в (x, y) экрана.
    ItemPlace itemPlaceAt(u32 i, f32 size, f32 x, f32 y) const {
        const Rect h = itemHome(i, size);
        const f32 one = dp(1.f);
        ItemPlace p;
        p.dx = (mirror_ ? h.x - x : x - h.x) / one;
        p.dy = (y - h.y) / one;
        p.size = size;
        return p;
    }

    /// Миникарта — круг, вписанный в свой квадрат.
    Rect minimap() const { return item(ITEM_MINIMAP); }

    // ---- две кнопки навигации справа вверху ----
    //
    // Их было семь. При нормальном размере касания столбец из семи
    // занял бы 78 % высоты экрана — раскладка была несовместима с
    // размером пальца. Остальное живёт в паузе, куда ведёт первая же
    // кнопка.
    Rect navButton(u32 i) const {
        const f32 s = dp(theme::TOUCH_REGULAR_DP);
        return flip({ right() - dp(theme::SPACE_L_DP) - s,
                      top() + dp(theme::SPACE_L_DP)
                          + (f32)i * (s + dp(theme::TOUCH_GAP_DP)),
                      s, s });
    }
    static constexpr u32 NAV_COUNT = 2;   ///< пауза, инвентарь

    /// Нижняя граница столбца навигации: ниже правый край свободен.
    f32 navBottom() const {
        const Rect r = navButton(NAV_COUNT - 1);
        return r.y + r.h;
    }

    // ---- пояс предметов: по центру нижнего края ----
    //
    // Число ВИДИМЫХ ячеек подбирается под ширину. Девять ячеек по
    // 56 dp занимают 60 % ширины рабочего телефона и 86 % бюджетного
    // 1280x720 — там они налезают на круглые кнопки. Уменьшать
    // ячейку нельзя: ниже 48 dp палец промахивается. Значит на узком
    // экране ячеек показывается меньше.
    //
    // В ДАННЫХ их по-прежнему девять: число лежит в формате
    // сохранения и меняться не должно. Видимость и ёмкость — разные
    // вещи, и доступ к остальным ячейкам даёт инвентарь.
    //
    // Форма — своя (docs/audits/UI_UX_AUDIT_V1.md, И15, решение
    // автора): ряд пронумерованных квадратов вплотную с толстой рамкой
    // выбранного узнаваемо повторял чужую игру. Теперь ячейки идут с
    // зазором пологой дугой — крайние ниже средних; выбранная поднята
    // и крупнее, под ней полоска акцента, а не рамка; номер — мелкой
    // подписью над ячейкой, а не в её углу.
    //
    // Над поясом для этого нужно около 40 dp. На узком экране, где
    // играют пальцем (800 dp, бюджетный 1280x720), их нет: «JMP»
    // висит в шести точках над правыми ячейками. Там пояс плоский —
    // ячейки с тем же зазором, выбранная подчёркнута по нижней
    // стороне, как вкладка, номеров нет: пальцем клавиш 1–9 не
    // нажать. Девять ячеек остаются (hotbarRaised).
    f32 hotbarSlotSize() const { return dp(theme::TOUCH_REGULAR_DP); }
    f32 hotbarGap()      const { return dp(HOTBAR_GAP_DP); }
    /// Низ ячеек; в дуге — крайних, самых низких.
    f32 hotbarRowBottom() const { return bottom() - dp(theme::SPACE_M_DP); }
    /// Сколько поднятому поясу нужно над ячейкой без подъёма: дуга,
    /// подъём и рост выбранной, подпись номера над ней.
    f32 hotbarRaisedHeadroom() const {
        return dp(HOTBAR_ARC_DP + HOTBAR_LIFT_DP + HOTBAR_GROW_DP * 2.f
                  + theme::SPACE_XS_DP)
             + textPx(theme::TEXT_CAPTION);
    }
    f32 hotbarHeadroom() const { return hotbarRaised() ? hotbarRaisedHeadroom() : 0.f; }

    /// Поднятый пояс помещается: над ячейками нет круглых кнопок —
    /// их не видно (играют не пальцем) или они стоят в стороне.
    bool hotbarRaised() const {
        if (!padOnHud_) return true;
        const f32 s = hotbarSlotSize(), g = hotbarGap();
        const f32 gr = dp(HOTBAR_GROW_DP);
        const f32 total = (f32)hotbarVisibleSlots() * (s + g) - g;
        const f32 x0 = (w_ - total) * 0.5f - gr, x1 = x0 + total + gr * 2.f;
        const f32 bot = hotbarRowBottom(), top = bot - s - hotbarRaisedHeadroom();
        // Круг — кругом, а не описанным квадратом: на рабочем телефоне
        // «DSH» проходит мимо угла полосы с запасом, а квадрат его
        // задевал бы.
        const f32 gap = dp(theme::TOUCH_GAP_DP);
        for (u32 i = 0; i < PAD_BUTTON_COUNT; ++i) {
            const PadCircle c = padButton(i);
            const f32 nx = std::clamp(c.cx, x0, x1), ny = std::clamp(c.cy, top, bot);
            const f32 d = c.r + gap;
            if ((nx - c.cx) * (nx - c.cx) + (ny - c.cy) * (ny - c.cy) < d * d) return false;
        }
        return true;
    }

    /// Видны ли на HUD круглые кнопки: играют пальцем. Мышью,
    /// клавиатурой и геймпадом они спрятаны (controls::padButtonsShown),
    /// и пояс их не обходит.
    void setPadOnHud(bool v) { padOnHud_ = v; }
    bool padOnHud() const { return padOnHud_; }

    /// Сколько ячеек помещается между зонами управления.
    ///
    /// Пояс стоит по центру, поэтому ограничение симметрично: он не
    /// должен заходить за круглые кнопки ни по одну сторону, ни по
    /// другую. Сколько ячеек помещается — прямое следствие того, что
    /// ячейку нельзя сделать мельче 48 dp, а углы заняты управлением.
    u32 hotbarVisibleSlots() const {
        const f32 s = hotbarSlotSize(), g = hotbarGap();
        const f32 gap = dp(theme::TOUCH_GAP_DP);

        // Сторону определяем по фактическому положению, а не по
        // якорю: при зеркальной раскладке «правая» кнопка стоит
        // слева, и якорь сказал бы неправду.
        const f32 mid = w_ * 0.5f;
        const f32 rowBot = hotbarRowBottom();
        const f32 rowTop = rowBot - s;

        f32 rlim = w_, llim = 0.f;
        auto consider = [&](f32 cx, f32 cL, f32 cR, f32 top, f32 bot) {
            // Мешает только то, что стоит на высоте пояса.
            if (bot <= rowTop || top >= rowBot) return;
            if (cx > mid) { if (cL < rlim) rlim = cL; }
            else          { if (cR > llim) llim = cR; }
        };

        for (u32 i = 0; padOnHud_ && i < PAD_BUTTON_COUNT; ++i) {
            const PadCircle c = padButton(i);
            consider(c.cx, c.cx - c.r, c.cx + c.r, c.cy - c.r, c.cy + c.r);
        }
        rlim -= gap;
        llim += gap;

        // Симметрично относительно центра: узкая сторона и решает.
        const f32 half = (rlim - w_ * 0.5f) < (w_ * 0.5f - llim)
                       ? (rlim - w_ * 0.5f) : (w_ * 0.5f - llim);
        const f32 avail = half * 2.f;
        if (avail <= s) return HOTBAR_MIN_VISIBLE;
        f32 n = (avail + g) / (s + g);
        u32 k = n <= 0.f ? 0u : (u32)n;
        if (k > HOTBAR_SLOTS) k = HOTBAR_SLOTS;
        if (k < HOTBAR_MIN_VISIBLE) k = HOTBAR_MIN_VISIBLE;
        return k;
    }

    /// Всё, что занимает пояс: ячейки с дугой, поднятая выбранная,
    /// номера над ними. Над этой полосой стоит то, что пояс обходит
    /// (подпись, подобранное, подсказка действия, низ меню).
    Rect hotbar() const {
        const f32 s = hotbarSlotSize(), g = hotbarGap();
        const f32 gr = hotbarRaised() ? dp(HOTBAR_GROW_DP) : 0.f;
        const f32 total = (f32)hotbarVisibleSlots() * (s + g) - g;
        const f32 bot = hotbarRowBottom();
        const f32 top = bot - s - hotbarHeadroom();
        return { (w_ - total) * 0.5f - gr, top, total + gr * 2.f, bot - top };
    }

    /// Строка подобранного: над поясом, на месте его подписи.
    ///
    /// Подобранное ложится в сумку — над поясом ему и место. Столбиком
    /// под полосами ресурсов его на телефоне не поставить: там левые
    /// круглые кнопки; сверху — уведомления и полоса цели. Строка
    /// над поясом ни с чем не спорит: подпись выбранной ячейки на
    /// пару секунд уступает ей место.
    Rect pickupRow() const {
        const Rect hb = hotbar();
        const f32 h = dp(PICKUP_ROW_H_DP);
        // Через flip: от отступа до отступа, а они у левши переставлены.
        return flip({ left(), hb.y - dp(theme::SPACE_XS_DP) - h, right() - left(), h });
    }
    static constexpr f32 PICKUP_ROW_H_DP = 26.f;

    /// Ячейка i пояса; `active` — выбранная: поднята и крупнее
    /// (в плоском поясе — на своём месте).
    Rect hotbarSlot(u32 i, bool active = false) const {
        const f32 s = hotbarSlotSize(), g = hotbarGap();
        const u32 n = hotbarVisibleSlots();
        const f32 total = (f32)n * (s + g) - g;
        const f32 x = (w_ - total) * 0.5f + (f32)i * (s + g);
        if (!hotbarRaised()) return { x, hotbarRowBottom() - s, s, s };
        // Дуга — парабола: середина выше краёв на HOTBAR_ARC_DP.
        const f32 half = (f32)(n - 1) * 0.5f;
        const f32 t = half > 0.f ? ((f32)i - half) / half : 0.f;
        const f32 y = hotbarRowBottom() - s - dp(HOTBAR_ARC_DP) * (1.f - t * t);
        if (!active) return { x, y, s, s };
        const f32 gr = dp(HOTBAR_GROW_DP);
        return { x - gr, y - dp(HOTBAR_LIFT_DP) - gr * 2.f, s + gr * 2.f, s + gr * 2.f };
    }
    /// Полоска акцента под выбранной ячейкой — посередине просвета,
    /// который оставил подъём; в плоском поясе — по нижней стороне
    /// внутри, как у вкладки. По прямой стороне, между срезами углов.
    Rect hotbarActiveMark(u32 i) const {
        const Rect base = hotbarSlot(i), r = hotbarSlot(i, true);
        const f32 u = dp(theme::STROKE_SELECTED_DP);
        const f32 cut = dp(theme::CHAMFER_CELL_DP);
        const f32 y = hotbarRaised()
            ? r.y + r.h + ((base.y + base.h) - (r.y + r.h) - u) * 0.5f
            : r.y + r.h - u;
        return { r.x + cut, y, r.w - cut * 2.f, u };
    }
    /// Где ячейка ловит касание: со своей половиной зазора с каждой
    /// стороны и во всю высоту пояса — палец шире ячейки, и промах в
    /// зазор или в номер не должен проваливаться в джойстик.
    Rect hotbarHit(u32 i) const {
        const Rect hb = hotbar(), r = hotbarSlot(i);
        const f32 g = hotbarGap();
        return { r.x - g * 0.5f, hb.y, r.w + g, hb.h };
    }

    // ---- полоса Резонанса: четвёртой в столбце ресурсов ----
    //
    // Раньше она считалась в ПИКСЕЛЯХ: 260 на 14 от точки (24,
    // высота−176). Ровно та же болезнь, от которой уже вылечили
    // счётчик кадров, и с тем же исходом. На 1920×1080 полоса
    // оказывалась ВПРИТЫК к первой ячейке пояса — два пикселя
    // зазора, — а на 1280×720 висела в полуэкране над ним: пояс
    // считается от плотности, а она не считалась ни от чего.
    //
    // Место выбрано не «где было», а по смыслу: Резонанс — такой же
    // ресурс игрока, как здоровье и выносливость, и читать его
    // полагается там же, одним взглядом. Над поясом для него места
    // нет вовсе: на узком экране туда дотягиваются экранные кнопки.
    //
    // Видно это стало ровно тогда, когда на HUD впервые посмотрели.
    Rect resonanceBar() const {
        const f32 h = resBarH(), gap = dp(theme::SPACE_XS_DP);
        const Rect xb = xpBar();
        return flip({ left() + dp(theme::SPACE_L_DP),
                      xb.y + xb.h + dp(theme::SPACE_M_DP)
                          + (f32)RES_BARS * (h + gap),
                      dp(RES_BAR_W_DP), h });
    }

    // ---- значки состояний: вверху справа, левее навигации ----
    //
    // И здесь были пиксели: (ширина−300, 440) с шагом 46. На экране
    // высотой 720 значок «горишь» оказывался ровно посреди кадра.
    //
    // Привязка к столбцу навигации, а не к правому краю: столбец
    // стоит от края на своём отступе, и значки, отмеренные от края
    // отдельно, на плотном экране наезжали прямо на него.
    static constexpr u32 STATUS_ICONS = 4;   ///< огонь, холод, оглушение, яд
    /// Подпись значка — до четырёх букв («FIRE», «COLD»).
    static constexpr u32 STATUS_LABEL_CHARS = 4;
    Rect statusIcon(u32 i) const {
        const f32 s = statusIconSize(), g = dp(theme::SPACE_XS_DP);
        // Под строкой уровня, а не на ней: прежде значки стояли сразу
        // под полосой опыта и закрывали «УР 1 ОПЫТ 0 / 150».
        const Rect xl = xpLine();
        const f32 navLeft = right() - dp(theme::SPACE_L_DP)
                          - dp(theme::TOUCH_REGULAR_DP);
        return flip({ navLeft - dp(theme::SPACE_S_DP) - s - (f32)i * (s + g),
                      xl.y + xl.h + dp(theme::SPACE_XS_DP), s, s });
    }

    // ---- подсказка взаимодействия: над поясом, по центру ----
    //
    // Её не было вовсе, и это стоило игроку трёх экранов: близость
    // станка и алтаря игра считает каждый кадр, а показать было нечем.
    //
    // Над строкой подобранного, а не на ней: стоя над самым поясом,
    // она закрывала середину «+2 палки» — подобрал у жителя или у
    // указателя, а что подобрал, не видно (аудит новых экранов, Н1).
    Rect interactPrompt() const {
        const f32 wdt = dp(PROMPT_W_DP), hgt = dp(theme::TOUCH_PRIMARY_DP);
        return { (w_ - wdt) * 0.5f,
                 pickupRow().y - dp(theme::SPACE_S_DP) - hgt, wdt, hgt };
    }

    // ============================================================
    // Меню на весь экран: пауза и её разделы
    // ============================================================
    //
    // Пауза была столбцом из восьми кнопок, каждая своего цвета, без
    // группировки. В альбомной ориентации столбец — худшая из форм:
    // по вертикали места меньше всего, а по горизонтали оно пустует.
    // Поэтому сетка.

    /// Весь левый столбец HUD одним прямоугольником: от полосы опыта
    /// до полосы воздуха.
    ///
    /// Нужен он затем, что **HUD рисуется и под полноэкранными
    /// экранами**, и это не небрежность: `paused()` гасит только ввод
    /// и музыку, мир продолжает жить. Пока игрок перекладывает
    /// предметы, его бьют — и полоса здоровья ему нужна ровно тогда.
    ///
    /// А значит, меню обязано знать, где столбец стоит, и обходить
    /// его. Не знало: заголовок «INVENTORY» рисовался поверх полосы
    /// маны, «BUY»/«SELL» — поверх здоровья и выносливости. Видно
    /// это стало на снимках `tools/uishot`.
    ///
    /// Прямоугольник уже зеркальный: у левши столбец справа, и меню
    /// отступает в другую сторону, ничего об этом не зная.
    /// Рисуется ли под текущим экраном HUD.
    ///
    /// Выставляет `UiSystem::buildFrame` — тот же список, по которому
    /// он решает, звать ли `drawHud`. Без этого раскладка обходила бы
    /// столбец и там, где столбца нет: экран создания мира рисуется
    /// на чистом фоне, и отнятые у него 120 точек высоты стоили ему
    /// экранной клавиатуры.
    void setHudBehind(bool v) { hudBehind_ = v; }
    bool hudBehind() const { return hudBehind_; }

    /// Показывать ли столбец СЖАТО — тонкими полосками без подписей.
    ///
    /// Под полноэкранным экраном игроку нужен факт «сколько
    /// осталось», а не полноразмерный столбец: подписи «HP/MP/SP» он
    /// и так помнит, а золото, воздух и строку задания читать в
    /// инвентаре незачем — золото там своё, воздух показывается
    /// только под водой, задание стоит в журнале.
    ///
    /// Разница не косметическая. В полном виде столбец занимает
    /// около 180 точек из 360 — половину бюджетного экрана, — и
    /// из-за этого на пяти экранах из шести сумка показывала не все
    /// ячейки: на 1280x720 недоступными оказывались 13 из 27, а
    /// экипировка и пояс не помещались вовсе. Сжатый столбец
    /// занимает около 70 и возвращает меню больше сотни точек.
    void setHudCompact(bool v) { hudCompact_ = v; }

    /// Можно ли меню занять место пояса.
    ///
    /// Обычно нельзя: мир под меню живёт, и пояс игроку нужен, не
    /// выходя из сумки. Пауза — исключение и единственное: там игра
    /// стоит, нажимать пояс незачем, а высоты не хватает. Без этого
    /// на 1280x720 в паузе помещалось два ряда из трёх, и «выход»
    /// приходилось прокручивать.
    void setMenuOverHotbar(bool v) { menuOverHotbar_ = v; }
    bool menuOverHotbar() const { return menuOverHotbar_; }
    bool hudCompact() const { return hudCompact_; }

    /// Высота полосы ресурса — своя в каждом из двух видов столбца.
    /// Тонкие полосы — и под меню, и на HUD низкого экрана (hudTight).
    f32 resBarH() const {
        return dp(barsThin() ? RES_BAR_COMPACT_H_DP : RES_BAR_H_DP);
    }

    // ---- столбец HUD на низком экране ----
    //
    // Полный столбец — четыре полосы, золото, воздух и строка
    // задания — занимает около 180 точек, а бюджетный экран в высоту
    // 360; круглые кнопки «PUT» и «USE» стоят на 108..160 и ложились
    // на его низ. Подвинуть их некуда: место каждой подбиралось
    // перебором с запасом в шесть точек. Поэтому решено, ЧТО
    // показывать, и решено по месту, а не по списку устройств:
    //
    //   1. Строка задания не помещается над кнопками — она уходит
    //      наверх, в середину, в ту же полосу, что делят плашка
    //      подгрузки и полоса цели. Строка — справка, а не бой: в
    //      драке место отдаётся полосе цели, при подгрузке — плашке
    //      (UiSystem::drawHud), и строка возвращается, как только
    //      они уходят.
    //   2. Не помещаются и золото с воздухом — полосы становятся
    //      тонкими, без подписей, как под меню: цвет и длина говорят
    //      то же, что «HP», а золото и воздух остаются на месте.
    //
    // Сверяется со штатной раскладкой кнопок (PAD_BUTTONS): свою
    // игрок двигает сам в редакторе, но штатная обязана быть годной
    // без него.

    /// Верх самой высокой круглой кнопки, стоящей в ширину столбца;
    /// низ рабочей области, если таких нет.
    f32 columnPadTop() const {
        // В незеркальных координатах: flipX — сам себе обратный.
        const f32 x0 = left() + dp(theme::SPACE_L_DP), x1 = x0 + dp(RES_BAR_W_DP);
        f32 top = bottom();
        for (u32 i = 0; i < PAD_BUTTON_COUNT; ++i) {
            const PadCircle c = padButton(i);
            const f32 cx = flipX(c.cx);
            if (cx + c.r < x0 || cx - c.r > x1) continue;
            top = std::min(top, c.cy - c.r);
        }
        return top;
    }

    /// Низ полного столбца (полосы с подписями), со строкой задания
    /// или без неё. Считается из постоянных, а не через resourceBar:
    /// тот сам зависит от ответа (resBarH).
    f32 fullColumnBottom(bool withTracker) const {
        const f32 h = dp(RES_BAR_H_DP), xs = dp(theme::SPACE_XS_DP);
        const Rect xb = xpBar();
        f32 y = xb.y + xb.h + dp(theme::SPACE_M_DP)
              + (f32)RES_BARS * (h + xs) + h;                 // Резонанс
        y += xs + dp(GOLD_LINE_H_DP);                         // золото
        y += xs + dp(RES_BAR_H_DP) * 0.6f;                    // воздух
        if (withTracker)                                      // задание
            y += dp(theme::SPACE_M_DP) +
                 std::max(dp(TRACKER_H_DP), dp(theme::TOUCH_MIN_DP));
        return y;
    }

    /// Строка задания — наверху, в середине (см. выше, пункт 1).
    bool questOnTop() const {
        return fullColumnBottom(true) + dp(PAD_CLEAR_DP) > columnPadTop();
    }
    /// Полосы HUD тонкие: иначе золото и воздух легли бы на кнопки.
    bool hudTight() const {
        return fullColumnBottom(false) + dp(PAD_CLEAR_DP) > columnPadTop();
    }
    /// Полосы без подписей: под меню или на низком экране.
    bool barsThin() const { return hudCompact_ || hudTight(); }

    Rect hudLeftColumn() const {
        const Rect first = resourceBar(0);
        // В сжатом виде столбец кончается на Резонансе: золото,
        // воздух и строка задания под экраном меню не рисуются, и
        // резервировать под них место незачем. Строка задания,
        // ушедшая наверх, — тоже не столбец.
        const Rect last  = hudCompact_ ? resonanceBar()
                         : questOnTop() ? airBar() : questTracker();
        const f32 x = std::min(first.x, last.x);
        const f32 wdt = std::max(first.x + first.w, last.x + last.w) - x;
        return { x, first.y, wdt, (last.y + last.h) - first.y };
    }

    // ---- холст меню (Р16, решение автора 3 октября 2026) ----
    //
    // Окна меню стоят в холсте theme::CANVAS_W_DP x CANVAS_H_DP
    // посередине рабочей области; HUD — у краёв экрана. Холст больше
    // рабочей области (нижняя граница масштаба, крупный масштаб игрока)
    // — во всю неё, и содержимое листается.
    Rect canvas() const {
        const f32 sw = right() - left(), sh = bottom() - top();
        const f32 cw = std::min(dp(theme::CANVAS_W_DP), sw);
        const f32 ch = std::min(dp(theme::CANVAS_H_DP), sh);
        // Через flip: середина между отступами выреза, у левши они
        // переставлены (left/right до отражения); x — по целому пикселю
        // и после отражения.
        Rect r = flip({ left() + std::floor((sw - cw) * 0.5f), top() + std::floor((sh - ch) * 0.5f), cw, ch });
        r.x = std::floor(r.x);
        return r;
    }

    /// Тот же HUD на опорном холсте: та же точка и те же признаки,
    /// размер — холст 960 x 540, без вырезов. По нему меню считает то,
    /// что обходит, — столбец ресурсов и пояс: на настоящем экране они
    /// зависят от его пропорции (на 20:9 пояс поднят, на 16:10 у
    /// столбца больше места), а окно меню от неё зависеть не должно.
    HudLayout canvasHud() const {
        HudLayout r = *this;
        r.w_ = dp(theme::CANVAS_W_DP);
        r.h_ = dp(theme::CANVAS_H_DP);
        r.si_ = SafeInsets{};
        return r;
    }

    /// Столбец HUD — в мерках холста: на том месте холста, где он стоял
    /// бы на экране ровно в холст. Меню обходит его так на любом
    /// экране, а сам столбец остаётся у края экрана.
    Rect menuColumn() const {
        const HudLayout ref = canvasHud();
        const Rect c = ref.hudLeftColumn(), k = canvas();
        const bool atLeft = c.x <= ref.left() + dp(theme::SPACE_L_DP) + 1.f;
        const f32 x = atLeft ? k.x + c.x : k.x + k.w - (ref.right() - c.x);
        return { x, k.y + c.y, c.w, c.h };
    }
    /// Верх пояса — в мерках холста, по тому же правилу, и всегда как у
    /// поднятого: плоский он или поднятый, решают круглые кнопки у краёв
    /// экрана (на 20:9 он поднят, на 16:9 — нет), а окно меню одно и не
    /// ложится на пояс ни в каком из видов.
    f32 menuHotbarTop() const {
        const HudLayout ref = canvasHud();
        const Rect k = canvas();
        const f32 top = ref.hotbarRowBottom() - ref.hotbarSlotSize() - ref.hotbarRaisedHeadroom();
        return k.y + k.h - (ref.bottom() - top);
    }

    /// С какой стороны и насколько меню отступает от столбца HUD.
    ///
    /// Уводить меню ВНИЗ нельзя: столбец занимает около 120 точек из
    /// 540 высоты холста — под содержимое осталось бы мало. Зато по
    /// ширине столбец узок, и вбок места хватает.
    f32 menuLeft() const {
        const f32 pad = dp(theme::SPACE_XL_DP);
        if (!columnInMenuBand()) return menuBandLeft() + pad;
        const Rect c = menuColumn();
        // Столбец слева — начинаем за ним; справа (левша) — от края.
        return c.x <= canvas().x + dp(theme::SPACE_L_DP) + 1.f
                   ? c.x + c.w + pad
                   : menuBandLeft() + pad;
    }
    f32 menuRight() const {
        const f32 pad = dp(theme::SPACE_XL_DP);
        if (!columnInMenuBand()) return menuBandRight() - pad;
        const Rect c = menuColumn();
        return c.x > canvas().x + dp(theme::SPACE_L_DP) + 1.f
                   ? c.x - pad
                   : menuBandRight() - pad;
    }

    /// Полоса экранов меню по ширине — холст. Поля по бокам — SPACE_XL
    /// внутри него.
    f32 menuBandLeft() const { return canvas().x; }
    f32 menuBandRight() const { const Rect k = canvas(); return k.x + k.w; }

    /// Столбец HUD под меню — в холсте всегда (menuColumn), и меню его
    /// обходит, пока HUD под меню рисуется.
    bool columnInMenuBand() const { return hudBehind_; }

    /// Область, отведённая содержимому полноэкранного меню.
    ///
    /// Вбок отступает только ЗАГОЛОВОК: он стоит в той же полосе
    /// высоты, что столбец HUD, и иначе ложится ему на полосы.
    /// Содержимое отступать вбок не может — у него и так тесно: на
    /// 640x360 отнять 176 точек ширины значит не вместить ни сетку
    /// сумки, ни строки характеристик. Поэтому оно уходит НИЖЕ
    /// столбца и берёт всю ширину: ниже столбца пусто.
    ///
    /// Считается от низа заголовка, а не от `top() + MENU_TITLE_DP`:
    /// прежняя формула забывала, что заголовок сам начинается с
    /// отступа, и содержимое прилипало к нему вплотную.
    Rect menuArea() const {
        const f32 pad = dp(theme::SPACE_XL_DP);
        const Rect t = menuTitle();
        const Rect k = canvas();
        const f32 cb = k.y + k.h;
        const f32 below = columnInMenuBand()
            ? menuColumn().y + menuColumn().h : 0.f;
        const f32 y = std::max(t.y + t.h, below) + pad;
        const f32 x = menuBandLeft() + pad;
        // Снизу меню обходит ПОЯС — по той же причине, по какой
        // сверху обходит столбец ресурсов: HUD под ним рисуется, и
        // класть содержимое на пояс значит закрыть игроку то, чем он
        // пользуется не выходя из меню. Видно это стало на снимке
        // инвентаря: нижний ряд ячеек лёг ровно на пояс.
        f32 floorY = (hudBehind_ && !menuOverHotbar_)
            ? std::min(cb - pad, menuHotbarTop() - pad)
            : cb - pad;

        // ...но только пока после этого что-то остаётся.
        //
        // На 640x360 обход столбца сверху и пояса снизу оставлял
        // меню 87 точек из 360: ни одна карточка сохранения туда не
        // влезала, и экран выходил пустым. Пояс полезен, но не
        // ценой экрана, на котором нечего показать, — поэтому ниже
        // трёх целей касания меню забирает и его место.
        const f32 MIN_USEFUL = dp(theme::TOUCH_MIN_DP) * 3.f;
        if (floorY - y < MIN_USEFUL) floorY = cb - pad;

        return { x, y, (menuBandRight() - pad) - x, floorY - y };
    }

    /// Подложка экрана меню: область содержимого с полями. Панель
    /// поверх мира — под строками и подписями, чтобы сквозь них не
    /// шёл мир (docs/audits/UI_UX_AUDIT_V1.md, И4).
    Rect menuSheet() const {
        const Rect a = menuArea(), k = canvas();
        const f32 m = dp(theme::SPACE_S_DP);
        const f32 x0 = std::max(k.x, a.x - m), y0 = std::max(k.y, a.y - m);
        const f32 x1 = std::min(k.x + k.w, a.x + a.w + m);
        const f32 y1 = std::min(k.y + k.h, a.y + a.h + m);
        return { x0, y0, std::max(0.f, x1 - x0), std::max(0.f, y1 - y0) };
    }

    /// Подложка по содержимому — у экрана, где его мало (пауза,
    /// атрибуты, репутация). Лист во всю область вокруг четырёх строк
    /// читался пустым полем, а на планшете и мониторе — пустым на
    /// три четверти. Поля — отступ панели; край содержимого, что
    /// стоит на краю области, получает край полной подложки — у
    /// окна во всю ширину бока те же, что у прочих экранов.
    Rect menuSheetAround(const Rect& content) const {
        const Rect a = menuArea(), full = menuSheet();
        const f32 m = dp(theme::PANEL_PAD_DP);
        const f32 x0 = content.x <= a.x + 0.5f ? full.x : std::max(full.x, content.x - m);
        const f32 y0 = content.y <= a.y + 0.5f ? full.y : std::max(full.y, content.y - m);
        const f32 x1 = content.x + content.w >= a.x + a.w - 0.5f
            ? full.x + full.w : std::min(full.x + full.w, content.x + content.w + m);
        const f32 y1 = content.y + content.h >= a.y + a.h - 0.5f
            ? full.y + full.h : std::min(full.y + full.h, content.y + content.h + m);
        return { x0, y0, std::max(0.f, x1 - x0), std::max(0.f, y1 - y0) };
    }

    /// Заголовок меню — над областью содержимого.
    Rect menuTitle() const {
        const f32 pad = dp(theme::SPACE_XL_DP);
        const f32 x = menuLeft();
        return { x, canvas().y + pad, menuRight() - x, dp(MENU_TITLE_DP) };
    }

    /// Ряд вкладок под заголовком экрана.
    ///
    /// Был у торговли и настроек — у каждой свой и в пикселях: у
    /// торговли вкладки стояли по (40, 74), то есть ровно на полосах
    /// здоровья и маны.
    ///
    /// Вкладка не шире MENU_TAB_MAX_W_DP: у торговли их две, и каждая
    /// шла на полэкрана под одно слово. Ряд тогда короче области и
    /// начинается у её левого края, как заголовок. Одна «вкладка» на
    /// всю ширину — строка над панелями, её потолок не трогает.
    Rect menuTab(u32 i, u32 count) const {
        const Rect a = menuArea();
        const f32 gap = dp(theme::SPACE_S_DP);
        const f32 h = dp(theme::TOUCH_REGULAR_DP);
        f32 wdt = count ? (a.w - gap * (f32)(count - 1)) / (f32)count : a.w;
        if (count > 1) wdt = std::min(wdt, dp(MENU_TAB_MAX_W_DP));
        return { a.x + (f32)i * (wdt + gap), a.y, wdt, h };
    }
    static constexpr f32 MENU_TAB_MAX_W_DP = 240.f;

    /// Содержимое экрана — под рядом вкладок.
    Rect menuBelowTabs() const {
        const Rect a = menuArea();
        const f32 top = dp(theme::TOUCH_REGULAR_DP) + dp(theme::SPACE_M_DP);
        return { a.x, a.y + top, a.w, a.h - top };
    }

    /// Ячейка сетки меню. Ряды считаются сверху, колонки слева.
    ///
    /// Высота ячейки не опускается ниже обычной цели касания: если
    /// рядов столько, что не помещаются, виновата не ячейка, а
    /// количество пунктов — их и надо группировать.
    Rect menuCell(u32 col, u32 row, u32 cols, u32 rows) const {
        return cellIn(menuArea(), col, row, cols, rows);
    }

    /// Сетка прямоугольных ячеек заданного роста в области.
    ///
    /// От `cellIn` отличается тем, что рост ячейки задан, а не
    /// поделён поровну: карточке сохранения нужны четыре строки
    /// текста, и делить на три ряда что осталось — значит либо
    /// обрезать текст, либо уехать за край экрана. Что не влезло по
    /// высоте, достаётся прокруткой; ряд, не поместившийся целиком,
    /// не рисуется вовсе — то же правило, что у сумки и журнала.
    struct CardGrid {
        Rect area;
        f32  cellW = 0.f, cellH = 0.f, gap = 0.f;
        u32  cols = 1;

        u32 rowsVisible() const {
            if (cellH <= 0.f) return 0;
            const f32 n = (area.h + gap) / (cellH + gap);
            return n < 1.f ? 0u : (u32)n;
        }
        f32 rowStride() const { return cellH + gap; }
        Rect at(u32 col, u32 row) const {
            return { area.x + (f32)col * (cellW + gap),
                     area.y + (f32)row * (cellH + gap), cellW, cellH };
        }
    };

    CardGrid cardGrid(const Rect& a, u32 cols, f32 cellHDp) const {
        CardGrid g;
        g.area = a;
        g.cols = cols ? cols : 1;
        g.gap  = dp(theme::SPACE_M_DP);
        g.cellW = (a.w - g.gap * (f32)(g.cols - 1)) / (f32)g.cols;
        const f32 minH = minCellH();
        g.cellH = dp(cellHDp);
        // Ячейка выше отведённой области — это ноль видимых рядов,
        // то есть пустой экран. Лучше ряд пониже: пока он не мельче
        // цели касания, он работает.
        if (g.cellH > a.h && a.h >= minH) g.cellH = a.h;
        if (g.cellH < minH) g.cellH = minH;
        return g;
    }

    /// Карточка сохранения: четыре строки и кнопка удаления.
    static constexpr f32 SAVE_CARD_H_DP = 64.f;
    /// Уже — строки «уровень и время» и дата не встают левее кнопки
    /// удаления: на 1280x720 в три столбца время уходило под кнопку.
    /// Тогда столбцов меньше, а ряды прокручиваются.
    static constexpr f32 SAVE_CARD_MIN_W_DP = 300.f;
    /// Карточка мира не уже: превью, три строки и две кнопки с
    /// подписями. В три столбца на 1280x720 подписи кнопок ужимались до
    /// пикселя шрифта (docs/audits/UI_UX_AUDIT_V1.md, И10).
    static constexpr f32 WORLD_CARD_MIN_W_DP = 300.f;

    /// Карточка товара: название с количеством, цена и значок.
    ///
    /// Ширина — не украшение: на 132 dp значок и отступы съедали
    /// столько, что «Iron Ingot x2» обрезалось до «Iron Ing…», и
    /// карточка перестала отвечать на вопрос «что это». Проверка,
    /// требующая имя предмета целиком, на этом и поймала.
    static constexpr f32 TRADE_CARD_W_DP = 180.f;
    static constexpr f32 TRADE_CARD_H_DP = 56.f;

    /// Сколько столбцов карточек шириной около `cellWDp` уложится.
    ///
    /// `cardGrid` делит ширину на заданное число столбцов; здесь
    /// решается само это число. Экран торговли брал его постоянным —
    /// шесть столбцов по 140 пикселей, то есть 840 точек ширины
    /// независимо от экрана: на узком телефоне три карточки из шести
    /// оказывались за краем, на планшете половина ширины пустовала.
    /// Ширина в dp значит одно и то же на любой плотности, а сколько
    /// их влезет — считается здесь, один раз.
    u32 colsForWidth(const Rect& a, f32 cellWDp) const {
        const f32 gap  = dp(theme::SPACE_M_DP);
        const f32 want = dp(cellWDp);
        if (want <= 0.f) return 1;
        const f32 fit = (a.w + gap) / (want + gap);
        return fit < 1.f ? 1u : (u32)fit;
    }

    /// Та же сетка, но в заданной области.
    ///
    /// Нужна там, где над сеткой есть ещё что-то: ряд вкладок,
    /// кнопка режима. Экран сохранений считал такую сетку сам —
    /// `gridY = 150.f`, `cellH = 180.f`, — и на 1280x720 нижний ряд
    /// из девяти ячеек уходил за край экрана: три сохранения были
    /// недостижимы.
    Rect cellIn(const Rect& a, u32 col, u32 row, u32 cols, u32 rows) const {
        const f32 gap = dp(theme::SPACE_M_DP);
        const f32 cw = cols ? (a.w - gap * (f32)(cols - 1)) / (f32)cols : a.w;
        f32 ch = rows ? (a.h - gap * (f32)(rows - 1)) / (f32)rows : a.h;
        const f32 minH = minCellH();
        if (ch < minH) ch = minH;
        return { a.x + (f32)col * (cw + gap),
                 a.y + (f32)row * (ch + gap), cw, ch };
    }

    // ---- сетка ячеек фиксированного размера ----
    //
    // Ячейка не может быть мельче цели касания, поэтому под данное
    // количество подбирается не размер, а число столбцов. Сумка из
    // 27 ячеек в девять столбцов занимает 552 dp — на узком экране их
    // просто меньше, а рядов больше.
    struct CellGrid {
        Rect area;
        f32  cell = 0.f, gap = 0.f;
        u32  cols = 1, rows = 1;
        u32  total = 0;      ///< сколько ячеек просили разместить

        /// Сколько рядов помещается в отведённую высоту целиком.
        u32 rowsVisible() const {
            if (cell <= 0.f) return 0;
            const f32 n = (area.h + gap) / (cell + gap);
            return n < 1.f ? 0u : (u32)n;
        }
        /// Сколько ячеек НЕ поместилось. Ноль — всё видно.
        u32 overflow() const {
            const u32 fits = rowsVisible() * cols;
            return total > fits ? total - fits : 0u;
        }

        Rect at(u32 i) const {
            const u32 c = cols ? (i % cols) : 0;
            const u32 r = cols ? (i / cols) : 0;
            return { area.x + (f32)c * (cell + gap),
                     area.y + (f32)r * (cell + gap), cell, cell };
        }
        /// Сколько места сетка занимает на самом деле.
        Rect bounds() const {
            return { area.x, area.y,
                     (f32)cols * (cell + gap) - gap,
                     (f32)rows * (cell + gap) - gap };
        }
    };

    /// Сетка ячеек под `count` штук внутри `area`.
    ///
    /// Раньше считалась только ШИРИНА: столбцов брали сколько влезет,
    /// ряды получались сколько выйдет — и сумка из 27 ячеек уезжала
    /// за нижний край экрана. На снимке `uishot` нижний ряд обрезан
    /// ровно поэтому.
    ///
    /// Теперь высота тоже считается. Не влезает при обычной ячейке —
    /// пробуем наименьшую, какую ещё можно нажать пальцем
    /// (`TOUCH_MIN_DP`); мельче нельзя, это не украшение, а нижняя
    /// граница попадания. Если не помогает и она, `overflow()`
    /// говорит, сколько ячеек не поместилось: рисующий обязан не
    /// делать вид, что их нет, а показать их другим способом. Молча
    /// рисовать за краем — худший из вариантов: предмет туда попасть
    /// может, а палец нет.
    CellGrid cellGrid(Rect area, u32 count) const {
        CellGrid g;
        g.area = area;
        g.gap  = dp(theme::SPACE_S_DP);
        g.total = count;
        if (count == 0) { g.cols = g.rows = 0; g.cell = dp(theme::TOUCH_REGULAR_DP); return g; }

        auto layOut = [&](f32 cell) {
            g.cell = cell;
            const f32 fit = (area.w + g.gap) / (cell + g.gap);
            g.cols = fit < 1.f ? 1u : (u32)fit;
            if (g.cols > count) g.cols = count;
            g.rows = (count + g.cols - 1) / g.cols;
            return (f32)g.rows * (cell + g.gap) - g.gap <= area.h;
        };

        if (!layOut(dp(theme::TOUCH_REGULAR_DP)))
            layOut(dp(theme::TOUCH_MIN_DP));
        return g;
    }

    // ---- журнал заданий: список слева, подробности справа ----
    Rect questList() const {
        const Rect a = menuArea();
        return { a.x, a.y, a.w * (1.f - QUEST_DETAILS_FRAC)
                            - dp(theme::SPACE_L_DP), a.h };
    }
    Rect questDetails() const {
        const Rect a = menuArea();
        const f32 wdt = a.w * QUEST_DETAILS_FRAC;
        return { a.x + a.w - wdt, a.y, wdt, a.h };
    }
    /// Строка списка. Высота — обычная цель касания плюс место под
    /// полосу прогресса.
    Rect questRow(u32 i) const {
        const Rect l = questList();
        const f32 h = dp(theme::TOUCH_REGULAR_DP);
        const f32 g = dp(theme::SPACE_S_DP);
        return { l.x, l.y + (f32)i * (h + g), l.w, h };
    }
    u32 questRowsVisible() const {
        const Rect l = questList();
        const f32 h = dp(theme::TOUCH_REGULAR_DP) + dp(theme::SPACE_S_DP);
        const f32 n = h > 0.f ? l.h / h : 0.f;
        return n < 1.f ? 1u : (u32)n;
    }

    /// Строка текущей цели на HUD — под полосой опыта, слева.
    ///
    /// Её не было: чтобы узнать, что делать, приходилось открывать
    /// журнал, а журнал показывал только ЧИСЛО активных заданий.
    /// Строка текущего задания — под всем столбцом ресурсов.
    ///
    /// Отмерялась от ПОСЛЕДНЕЙ ПОЛОСЫ РЕСУРСОВ — а ниже неё с шестой
    /// итерации стоят Резонанс, золото и воздух. Строка ложилась
    /// прямо на золото: на снимке «WOOD FOR THE PALISADE» читалось
    /// поверх «100 G». Считать надо от низа столбца, а не от того,
    /// что когда-то было его низом.
    /// Она же — по ширине СТОЛБЦА, а не своей.
    ///
    /// Своя ширина была 220 точек против 160 у столбца, и зеркало к
    /// ней не применялось: у левши столбец уезжает вправо, а строка
    /// вылезала за край экрана. Увидеть это было нечем — строки не
    /// было в списке проверяемых прямоугольников.
    Rect questTracker() const {
        // На низком экране — в полосе цели, по середине (questOnTop).
        if (questOnTop()) {
            const f32 wdt = dp(TRACKER_W_DP);
            return flip({ left() + (right() - left() - wdt) * 0.5f, targetBar().y,
                          wdt, dp(TRACKER_H_DP) });
        }
        const Rect air = airBar();
        return { air.x, air.y + air.h + dp(theme::SPACE_M_DP),
                 air.w, dp(TRACKER_H_DP) };
    }

    /// Самый широкий блок цели (аудит новых экранов, Н4). В ширину
    /// столбца строка «Сбор: дерево — 5/8» на тесном телефоне
    /// сокращалась до «Сбор: де..», хотя до середины экрана было пусто:
    /// блок растёт по строке в сторону экрана — до полутора ширин
    /// столбца, не заходя в свободный центр. Наверху (questOnTop) он
    /// делит полосу с целью и подгрузкой — там своей ширины.
    Rect questTrackerReach() const {
        const Rect q = questTracker();
        if (questOnTop()) return q;
        const Rect c = clearCenter();
        const f32 gap = dp(theme::SPACE_S_DP);
        const f32 room = mirror_ ? (q.x + q.w) - (c.x + c.w) - gap : c.x - gap - q.x;
        const f32 w = std::clamp(room, q.w, q.w * TRACKER_REACH);
        return { mirror_ ? q.x + q.w - w : q.x, q.y, w, q.h };
    }

    static constexpr f32 QUEST_DETAILS_FRAC = 0.40f;
    static constexpr f32 TRACKER_REACH = 1.5f;
    static constexpr f32 TRACKER_W_DP = 220.f;
    static constexpr f32 TRACKER_H_DP =  40.f;


    // ---- общее для полноэкранных экранов ----
    //
    // Кнопка закрытия была написана пятью одинаковыми копиями
    // `Rect close{ screenW - 90, 74, 80, 50 }` — 20 dp по высоте при
    // норме 48. Один компонент — одно место, где он задан.
    Rect closeButton() const {
        const Rect t = menuTitle();
        const f32 sz = dp(theme::TOUCH_REGULAR_DP);
        return { t.x + t.w - sz, t.y + (t.h - sz) * 0.5f, sz, sz };
    }

    /// Ниже этого ряд делать нельзя: палец промахивается.
    ///
    /// Одно место на все сетки меню. Их было два, и в одном стояла
    /// «удобная» TOUCH_REGULAR вместо нижней границы: ряды
    /// поднимали до 56 dp каждый, и меню паузы из пяти рядов
    /// уезжало за нижний край экрана на 1280x720, хотя места было
    /// на 23 dp ряд. Порознь их и меняли, порознь и забывали.
    f32 minCellH() const { return dp(theme::TOUCH_MIN_DP); }

    /// Сколько столбцов взять, чтобы всё поместилось.
    ///
    /// `count` кнопок плюс `extraRows` служебных рядов (у паузы это
    /// «продолжить» сверху и «выход» снизу). Столбцов берём
    /// наименьшее число, при котором ряд ещё не мельче цели
    /// касания: три столбца в девять кнопок дают пять рядов, а в
    /// высоту 1280x720 помещается три.
    ///
    /// То же правило, что у сетки сумки: подбирается не размер
    /// ячейки, а число столбцов.
    u32 menuColsFor(u32 count, u32 extraRows, u32 maxCols = 4) const {
        const Rect a = menuArea();
        const f32 gap = dp(theme::SPACE_M_DP);
        const f32 minH = minCellH();
        for (u32 cols = 1; cols < maxCols; ++cols) {
            const u32 rows = extraRows + (count + cols - 1) / cols;
            if (rows == 0) return cols;
            const f32 ch = (a.h - gap * (f32)(rows - 1)) / (f32)rows;
            if (ch >= minH) return cols;
        }
        return maxCols;
    }

    /// Действие в строке заголовка — слева от кнопки закрытия.
    ///
    /// Строка заголовка высотой в цель касания и занята одним
    /// словом; отдавать под единственную кнопку («режим: сохранить»)
    /// целый ряд вкладок — значит отнять у содержимого полторы сотни
    /// точек высоты. На бюджетном экране это ряд карточек.
    Rect titleAction(f32 widthDp) const {
        const Rect c = closeButton();
        const Rect t = menuTitle();
        const f32 gap = dp(theme::SPACE_M_DP);
        // Не больше половины строки заголовка: на 640x360 кнопка
        // шириной 160 dp начиналась левее самого заголовка и
        // закрывала его собой.
        const f32 maxW = (c.x - t.x) * 0.5f;
        f32 wdt = dp(widthDp);
        if (wdt > maxW) wdt = maxW;
        if (wdt < 0.f) wdt = 0.f;
        return { c.x - gap - wdt, c.y, wdt, c.h };
    }

    /// Две панели: список слева, подробности справа.
    ///
    /// Форма с заданной областью нужна экранам, у которых над
    /// панелями есть ещё строка: алтарь зачарования пишет там, что
    /// в руках и сколько золота. Без неё панели начинались ровно
    /// там же, где эта строка, и ложились на неё.
    Rect paneLeftIn(const Rect& a) const {
        return { a.x, a.y, a.w * (1.f - PANE_RIGHT_FRAC)
                            - dp(theme::SPACE_L_DP), a.h };
    }
    Rect paneRightIn(const Rect& a) const {
        const f32 wdt = a.w * PANE_RIGHT_FRAC;
        return { a.x + a.w - wdt, a.y, wdt, a.h };
    }
    Rect paneLeft()  const { return paneLeftIn(menuArea()); }
    Rect paneRight() const { return paneRightIn(menuArea()); }

    /// Строка списка в левой панели.
    ///
    /// Форма с заданной областью — для экранов, у которых список
    /// начинается ниже обычного (алтарь пишет над ним, что в руках).
    /// Алтарь брал строки от обычной панели, а панель справа — от
    /// своей, пониженной: первая строка списка ложилась на строку
    /// «в руках», и правая панель стояла на ряд ниже левой.
    Rect paneRowIn(const Rect& l, u32 i) const {
        const f32 h = dp(theme::TOUCH_REGULAR_DP);
        const f32 g = dp(theme::SPACE_S_DP);
        return { l.x, l.y + (f32)i * (h + g), l.w, h };
    }
    u32 paneRowsVisibleIn(const Rect& l) const {
        const f32 h = dp(theme::TOUCH_REGULAR_DP) + dp(theme::SPACE_S_DP);
        const f32 n = h > 0.f ? l.h / h : 0.f;
        return n < 1.f ? 1u : (u32)n;
    }
    Rect paneRow(u32 i) const { return paneRowIn(paneLeft(), i); }
    u32 paneRowsVisible() const { return paneRowsVisibleIn(paneLeft()); }

    /// Главное действие экрана — внизу правой панели.
    Rect primaryActionIn(const Rect& pane) const {
        const f32 pad = dp(theme::PANEL_PAD_DP);
        const f32 h = dp(theme::TOUCH_PRIMARY_DP);
        return { pane.x + pad, pane.y + pane.h - pad - h,
                 pane.w - pad * 2.f, h };
    }
    Rect primaryAction() const {
        const Rect r = paneRight();
        const f32 pad = dp(theme::PANEL_PAD_DP);
        const f32 h = dp(theme::TOUCH_PRIMARY_DP);
        return { r.x + pad, r.y + r.h - pad - h, r.w - pad * 2.f, h };
    }

    static constexpr f32 PANE_RIGHT_FRAC = 0.38f;

    // ---- характеристики: строка и кнопки прибавить/убавить ----
    //
    // Кнопки были 50 точек — на рабочем телефоне это 20 dp при норме
    // 48, то есть 3.2 мм. Ровно тот же дефект, что и везде: размер
    // задавался в пикселях и не зависел от плотности.
    Rect attrRow(u32 i) const {
        const Rect a = menuArea();
        const f32 minH = dp(theme::TOUCH_REGULAR_DP);
        const f32 maxH = dp(ATTR_ROW_H_DP);

        // Высота подстраивается под область, а не задаётся числом:
        // четыре строки по 88 dp не помещались ни на один экран,
        // кроме планшета. Ниже цели касания строка не опускается —
        // в ней стоят кнопки. Если при обычном зазоре ряды всё же не
        // влезают, ужимается ЗАЗОР, а не строка: расстояние между
        // рядами можно потерять, нажимаемость — нет.
        // Если и с ужатым зазором строка выходит ниже цели касания,
        // ужимать больше нечего — и столбец надо разбить НАДВОЕ.
        // Экран альбомный: по высоте места мало всегда, по ширине
        // оно пустует. Раньше этой развилки не было, строка просто
        // ставилась в minH и уезжала за нижний край области —
        // четвёртая характеристика оказывалась там, куда не попасть
        // пальцем.
        u32 cols = 1;
        f32 g = dp(theme::SPACE_M_DP);
        auto rowHeight = [&](u32 c, f32 gap) {
            const u32 rows = (ATTR_COUNT + c - 1) / c;
            return (a.h - gap * (f32)(rows - 1)) / (f32)rows;
        };

        f32 h = rowHeight(cols, g);
        if (h < minH) { g = dp(theme::SPACE_XS_DP); h = rowHeight(cols, g); }
        if (h < minH) {
            cols = 2;
            g = dp(theme::SPACE_M_DP);
            h = rowHeight(cols, g);
            if (h < minH) { g = dp(theme::SPACE_XS_DP); h = rowHeight(cols, g); }
        }
        if (h > maxH) h = maxH;
        if (h < minH) h = minH;

        const f32 colGap = cols > 1 ? dp(theme::SPACE_L_DP) : 0.f;
        const f32 colW = (a.w - colGap * (f32)(cols - 1)) / (f32)cols;
        const f32 wdt = colW < dp(ATTR_ROW_MAX_W_DP) ? colW
                                                     : dp(ATTR_ROW_MAX_W_DP);
        const u32 col = cols > 1 ? (i % cols) : 0;
        const u32 row = cols > 1 ? (i / cols) : i;
        const f32 colX = a.x + (f32)col * (colW + colGap);
        return { colX + (colW - wdt) * 0.5f, a.y + (f32)row * (h + g),
                 wdt, h };
    }

    /// i — номер строки, plus — прибавить (иначе убавить).
    Rect attrButton(u32 i, bool plus) const {
        const Rect r = attrRow(i);
        const f32 sz = dp(theme::TOUCH_REGULAR_DP);
        const f32 pad = dp(theme::SPACE_M_DP);
        const f32 gap = dp(theme::TOUCH_GAP_DP);
        const f32 px = r.x + r.w - pad - sz;
        return { plus ? px : px - sz - gap,
                 r.y + (r.h - sz) * 0.5f, sz, sz };
    }

    static constexpr u32 ATTR_COUNT        =   4;
    static constexpr f32 ATTR_ROW_H_DP     =  88.f;   ///< потолок
    static constexpr f32 ATTR_ROW_MAX_W_DP = 520.f;

    // ---- журнал событий (3.3.5) ----
    //
    // Решение автора 16 октября 2026: всё — в журнал, сбоку над
    // джойстиком — одно место для глаз (у левши — справа, вместе с
    // джойстиком: flip). Ширина — полоса строк; верх — под столбцом
    // полос; низ — нижняя строка: на ней встаёт новое, старое уезжает
    // вверх. Низ — над кругом большого пальца (JOURNAL_THUMB_DP от низа
    // рабочей области); не помещаются и две строки высотой rowH — журнал
    // опускается ниже, в зону пальца: читаемость важнее.
    Rect journal(f32 rowH) const {
        const Rect col = hudLeftColumn();
        const f32 gap = dp(theme::SPACE_XS_DP);
        const f32 y0  = col.y + col.h + dp(theme::SPACE_L_DP);
        const f32 need = (f32)theme::JOURNAL_LINES_MIN * (rowH + gap);
        const f32 y1  = std::max(bottom() - dp(JOURNAL_THUMB_DP), y0 + need);
        const f32 wdt = std::min(dp(JOURNAL_W_DP), (right() - left()) * JOURNAL_W_FRAC);
        return flip({ left() + dp(theme::SPACE_L_DP), y0, wdt, y1 - y0 });
    }
    static constexpr f32 JOURNAL_W_DP     = 320.f;
    static constexpr f32 JOURNAL_W_FRAC   = 0.42f;
    static constexpr f32 JOURNAL_THUMB_DP = 150.f;

    // ---- диалог: панель у нижнего края ----
    //
    // Разговор идёт В мире, поэтому панель не занимает экран целиком:
    // собеседника должно быть видно.
    //
    // Высота — по содержимому, а не постоянная доля экрана. Доля была
    // 45 %, и у старосты с заданием из четырёх ответов на телефоне
    // помещались два: «до свидания» уходило за край панели, и выйти
    // из разговора было нечем. Теперь панель растёт под реплику и
    // ответы — до места под столбцом ресурсов, — а ответы, которым и
    // так тесно, встают в две-три колонки.
    //
    // Ширина — не больше maxW, по середине полосы меню: короткие
    // ответы в панели во всю ширину стояли строками с пустым хвостом
    // в две трети.
    Rect dialoguePanelFor(f32 contentH, f32 maxW = 1e9f) const {
        const f32 pad = dp(theme::SPACE_XL_DP);
        const Rect k = canvas();
        const f32 floorY = k.y + k.h - pad;
        f32 topY = k.y + pad;
        if (columnInMenuBand()) {
            const Rect c = menuColumn();
            topY = std::max(topY, c.y + c.h + pad);
        }
        const f32 maxH = std::max(0.f, floorY - topY);
        const f32 minH = std::min(maxH, k.h * DIALOGUE_MIN_FRAC);
        const f32 hgt = std::clamp(contentH, minH, maxH);
        const f32 avail = (menuBandRight() - menuBandLeft()) - pad * 2.f;
        const f32 wdt = std::min(avail, maxW);
        return { menuBandLeft() + pad + (avail - wdt) * 0.5f, floorY - hgt, wdt, hgt };
    }
    /// Выше этого панель не бывает: вся высота под столбцом ресурсов.
    f32 dialoguePanelMaxH() const { return dialoguePanelFor(1e9f).h; }

    /// Вариант ответа i в панели p. Ряды начинаются с y, ответы идут
    /// по строкам слева направо в cols колонок.
    Rect dialogueChoice(const Rect& p, f32 y, u32 i, u32 cols) const {
        const f32 pad = dp(theme::PANEL_PAD_DP);
        const f32 h = dp(theme::TOUCH_REGULAR_DP);
        const f32 g = dp(theme::SPACE_S_DP);
        const u32 c = cols ? cols : 1u;
        const f32 w = (p.w - pad * 2.f - g * (f32)(c - 1)) / (f32)c;
        return { p.x + pad + (f32)(i % c) * (w + g),
                 y + (f32)(i / c) * (h + g), w, h };
    }
    /// Сколько места займут n ответов в cols колонок.
    f32 dialogueChoicesH(u32 n, u32 cols) const {
        if (n == 0) return 0.f;
        const u32 c = cols ? cols : 1u;
        const u32 rows = (n + c - 1) / c;
        return (f32)rows * dp(theme::TOUCH_REGULAR_DP)
             + (f32)(rows - 1) * dp(theme::SPACE_S_DP);
    }

    static constexpr f32 DIALOGUE_MIN_FRAC = 0.30f;
    static constexpr u32 DIALOGUE_MAX_COLS = 3;
    /// Разговор не шире, пока ответы идут одной колонкой: реплика —
    /// строками по шестьдесят–семьдесят знаков, ответ — рядом с ней.
    static constexpr f32 DIALOGUE_MAX_W_DP = 720.f;

    /// Окно подтверждения: по центру, не шире семидесяти процентов.
    ///
    /// needW — ширина, которой хватает вопросу: окно по ней, но не уже
    /// CONFIRM_MIN_W_DP (две кнопки) и не шире семидесяти процентов.
    /// На планшете «Удалить этот мир?» с двумя кнопками стоял в окне
    /// на 930 dp. Без needW — во все семьдесят процентов.
    Rect confirmPanel(f32 needW = 0.f) const {
        const f32 most = (menuBandRight() - menuBandLeft()) * CONFIRM_W_FRAC;
        const f32 wdt = needW > 0.f ? std::clamp(needW, std::min(most, dp(CONFIRM_MIN_W_DP)), most)
                                    : most;
        const f32 hgt = dp(CONFIRM_H_DP);
        return { (w_ - wdt) * 0.5f, (h_ - hgt) * 0.5f, wdt, hgt };
    }

    /// Две кнопки внизу окна: отмена слева, подтверждение справа.
    Rect confirmButton(u32 i, f32 needW = 0.f) const {
        const Rect p = confirmPanel(needW);
        const f32 pad = dp(theme::PANEL_PAD_DP);
        const f32 gap = dp(theme::SPACE_M_DP);
        const f32 bh = dp(theme::TOUCH_PRIMARY_DP);
        const f32 bw = (p.w - pad * 2.f - gap) * 0.5f;
        return { p.x + pad + (f32)i * (bw + gap),
                 p.y + p.h - pad - bh, bw, bh };
    }

    // ============================================================
    // Инвентарь
    // ============================================================
    //
    // Сумка, экипировка и пояс — компактным окном по содержимому
    // (invLayout); сведения о выбранном предмете — карточкой рядом с
    // его ячейкой (UiSystem::drawItemDetails): игрок должен понимать,
    // что это и можно ли с этим что-то сделать, не гадая по цвету
    // рамки.
    /// Высота строки текста ступени `scale` в пикселях — как её
    /// считает UiContext::textHeight: буквы идут по TEXT_DP_PER_UNIT
    /// точек на единицу ступени, с округлением пикселя шрифта.
    f32 textPx(f32 scale) const { return 7.f * glyphPx(scale); }
    /// Пиксель шрифта ступени `scale` — как UiContext::glyphPx: не
    /// меньше одного пикселя экрана.
    f32 glyphPx(f32 scale) const {
        const f32 g = std::floor(scale * dp(theme::TEXT_DP_PER_UNIT) + 0.5f);
        return g < 1.f ? 1.f : g;
    }

    /// Форма сумки.
    enum class InvShape : u8 {
        Column,   ///< исключение: холст уже окна (крупный масштаб) — столбец во всю ширину
        Square,   ///< окно: сумка рядами по поясу, справа экипировка, под сумкой пояс
    };

    /// Где лежат сетки сумки.
    struct InvLayout {
        InvShape shape = InvShape::Column;
        Rect view;             ///< окно прокрутки: сетки рисуются в нём
        Rect block;            ///< содержимое целиком, без прокрутки
        bool fits = false;     ///< всё влезает без прокрутки
        CellGrid bag, equip, belt;   ///< при нулевой прокрутке
        f32 contentH = 0.f;    ///< высота содержимого вместе с хвостом
        bool packed() const { return shape != InvShape::Column; }
    };

    /// Сумка — окном по содержимому, одной формой на любом экране (Р16).
    ///
    /// Число ячеек постоянное, и окно — по ним: сумка рядами по ширине
    /// пояса (9 x 3), справа экипировка столбцами той же высоты (2 x 3),
    /// под сумкой пояс; ячейки обычного размера, окно посередине области,
    /// подложка — по нему (`menuSheetAround`). Холст на любом экране один
    /// (canvas), и форма одна: прежние «рядами по 16 на телефоне» и
    /// «столбцом на узком экране» сняты решением автора 3 октября 2026.
    ///
    /// Исключения (Р16) — когда холст не влез при нижней границе
    /// масштаба или при крупном масштабе игрока: окно выше области —
    /// листается (`UiSystem::invScroll`), а не отнимает места у ячеек;
    /// уже области — прежний столбец во всю ширину, тоже с прокруткой.
    ///
    /// Карточка предмета встаёт у ячейки в пределах окна
    /// (UiSystem::drawItemDetails); у средних ячеек ей мало места сбоку
    /// для кнопок в ряд, и она ставит их столбиком. `tailH` — высота
    /// того, что идёт под поясом (кнопка сортировки, если ей не хватило
    /// строки заголовка).
    InvLayout invLayout(u32 bagN, u32 equipN, u32 beltN, f32 tailH = 0.f) const {
        const Rect a = menuArea();
        const f32 cell = dp(theme::TOUCH_REGULAR_DP);
        const f32 gap = dp(theme::SPACE_S_DP);
        // Между сетками — место под подпись. Высота подписи — в точках,
        // без округления до пикселя шрифта: иначе окно сумки на разной
        // плотности выходило бы на 3–4 точки разным (Р16). Округлённая
        // строка бывает выше на полпикселя шрифта на строку пикселей —
        // её поднимает в зазор SPACE_S над подписью, на ячейки она не
        // ложится.
        const f32 stripGap = dp(7.f * theme::TEXT_LABEL * theme::TEXT_DP_PER_UNIT) + gap * 2.f;
        const auto span = [&](u32 n) { return (f32)n * (cell + gap) - gap; };
        // Полпикселя запаса: область ровно в N ячеек не должна терять
        // столбец или ряд на округлении.
        const f32 slack = 0.5f;
        const auto grid = [&](f32 x, f32 y, u32 cols, u32 rows, u32 n) {
            return cellGrid({ x, y, span(cols) + slack, span(rows) + slack }, n);
        };

        // ---- Square ----
        {
            const u32 cols = beltN ? beltN : 1;
            const u32 rows = (bagN + cols - 1) / cols;
            const u32 eqCols = rows ? (equipN + rows - 1) / rows : equipN;
            const f32 side = dp(theme::SPACE_XL_DP);
            const f32 w = span(cols) + side + span(eqCols);
            const f32 h = stripGap + span(rows) + stripGap + cell + tailH;
            if (w <= a.w + slack) {
                InvLayout L;
                L.shape = InvShape::Square;
                L.fits = h <= a.h + slack;
                const f32 x = a.x + std::floor((a.w - w) * 0.5f);
                const f32 y0 = L.fits ? a.y + std::floor((a.h - h) * 0.5f) : a.y;
                L.view = L.fits ? Rect{ x, y0, w, h } : Rect{ x, a.y, w, a.h };
                L.block = { x, y0, w, std::min(h, L.view.h) };
                L.contentH = h;
                const f32 y = y0 + stripGap;
                L.bag = grid(x, y, cols, rows, bagN);
                L.equip = grid(x + span(cols) + side, y, eqCols, rows, equipN);
                L.belt = grid(x, y + span(rows) + stripGap, cols, 1, beltN);
                return L;
            }
        }
        // ---- Column ----
        InvLayout L;
        L.view = a;
        L.bag = cellGrid(a, bagN);
        const Rect mb = L.bag.bounds();
        L.equip = cellGrid({ a.x, mb.y + mb.h + stripGap, a.w, cell }, equipN);
        const Rect eb = L.equip.bounds();
        L.belt = cellGrid({ a.x, eb.y + eb.h + stripGap, a.w, cell }, beltN);
        const Rect hb = L.belt.bounds();
        L.contentH = hb.y + hb.h + tailH - a.y;
        L.fits = L.contentH <= a.h + slack;
        L.block = { a.x, a.y, a.w, std::min(L.contentH, a.h) };
        return L;
    }


    // ---- отметки урона: дуги по краю свободного центра ----
    //
    // Не по самому краю экрана: там сидят полосы, столбец навигации
    // и круглые кнопки, и дуга легла бы на них. Свободный центр —
    // единственное место, которое игра держит пустым специально, и
    // отметка рисуется по его границе.
    //
    // Радиус берётся по меньшей стороне: на широком экране дуга
    // иначе уехала бы за кнопки, а на узком — в самый центр, под
    // прицел.
    f32 hurtRingRadius() const {
        const Rect c = clearCenter();
        return (c.w < c.h ? c.w : c.h) * 0.5f;
    }
    f32 hurtRingThickness() const { return dp(HURT_ARC_THICK_DP); }
    /// Половина углового размера дуги, в радианах.
    static constexpr f32 HURT_ARC_HALF = 0.30f;
    static constexpr f32 HURT_ARC_THICK_DP = 10.f;

    // ---- свободный центр: сюда не залезает ничто постоянное ----
    Rect clearCenter() const {
        const f32 cw = w_ * theme::HUD_CLEAR_W_FRAC;
        const f32 ch = h_ * theme::HUD_CLEAR_H_FRAC;
        return { (w_ - cw) * 0.5f, (h_ - ch) * 0.5f, cw, ch };
    }

    // ============================================================
    // Круглые кнопки поверх мира
    // ============================================================
    //
    // Раньше они жили в input/touch_layout.h, отдельно от HUD, и
    // каждая сторона знала только свои числа. Наложения были видны
    // только на устройстве. Теперь вся экранная геометрия в одном
    // файле — иначе «согласовать два набора» превращается в работу,
    // которую делают глазами.
    struct PadCircle {
        PadAnchor   anchor;
        f32         cx, cy, r;
        const char* label;
    };

    PadCircle padButton(u32 i) const {
        const PadDef& d = PAD_BUTTONS[i < PAD_BUTTON_COUNT ? i : 0];
        const f32 dx = dp(d.dx), dy = dp(d.dy), r = dp(d.diameter) * 0.5f;
        f32 cx = 0.f, cy = 0.f;
        switch (d.anchor) {
            case PadAnchor::BottomLeft:  cx = left()  + dx; cy = bottom() - dy; break;
            case PadAnchor::BottomRight: cx = right() - dx; cy = bottom() - dy; break;
            case PadAnchor::TopRight:    cx = right() - dx; cy = top()    + dy; break;
        }
        return { d.anchor, flipX(cx), cy, r, d.label };
    }

    // ---- размеры в dp ----
    static constexpr f32 XP_BAR_H_DP  =   8.f;
    /// Плашка подгрузки: полоса прогресса с подписью, сверху по центру.
    static constexpr f32 LOADING_W_DP = 220.f;
    static constexpr f32 LOADING_H_DP =  44.f;
    /// Полоса цели: кого игрок бьёт и сколько в нём осталось.
    /// Высота вмещает имя: оно пишется внутри полосы.
    static constexpr f32 TARGET_W_DP      = 260.f;
    static constexpr f32 TARGET_H_DP      =  20.f;
    static constexpr f32 RES_BAR_H_DP =  14.f;
    /// Полоска сжатого столбца: читается цветом и длиной, без подписи.
    static constexpr f32 RES_BAR_COMPACT_H_DP = 8.f;
    static constexpr f32 RES_BAR_W_DP = 160.f;
    static constexpr f32 GOLD_LINE_H_DP  = 12.f;
    /// Зазор между низом столбца HUD и круглой кнопкой под ним — тот
    /// же, с каким подбиралось место самих кнопок.
    static constexpr f32 PAD_CLEAR_DP    =  6.f;
    static constexpr f32 DEBUG_LINE_H_DP = 15.f;
    static constexpr f32 DEBUG_W_DP      = 200.f;
    /// Миникарта штатного размера: поперечник круга (ROADMAP 3.3.9).
    static constexpr f32 MINIMAP_DP      = 104.f;
    /// Меньше на тесном экране она не бывает: ниже не прочесть.
    static constexpr f32 MINIMAP_MIN_DP  =  64.f;
    /// Служебная строка уже — «FPS 60» ещё помещается.
    static constexpr f32 DEBUG_MIN_W_DP  =  90.f;
    static constexpr f32 HOTBAR_GAP_DP =  10.f;
    /// Дуга пояса: насколько середина выше краёв.
    static constexpr f32 HOTBAR_ARC_DP  =  6.f;
    /// Подъём выбранной ячейки над своим местом и рост с каждой стороны.
    static constexpr f32 HOTBAR_LIFT_DP =  8.f;
    static constexpr f32 HOTBAR_GROW_DP =  3.f;
    /// Значок состояния: квадрат с четырёхбуквенной подписью.
    static constexpr f32 STATUS_ICON_DP =  24.f;
    static constexpr f32 PROMPT_W_DP  = 260.f;
    /// Полоса заголовка вмещает цель касания: в ней стоит кнопка
    /// закрытия, и при 40 dp она вылезала за полосу.
    static constexpr f32 MENU_TITLE_DP   = theme::TOUCH_REGULAR_DP;
    static constexpr f32 CONFIRM_W_FRAC  = 0.70f;
    static constexpr f32 CONFIRM_MIN_W_DP = 360.f;
    static constexpr f32 CONFIRM_H_DP    = 220.f;
    static constexpr u32 HOTBAR_SLOTS =   9;   ///< в данных, всегда
    /// Ниже этого пояс не имеет смысла: одна-две ячейки не пояс.
    static constexpr u32 HOTBAR_MIN_VISIBLE = 5;

private:
    f32 w_ = 1920.f, h_ = 1080.f;
    theme::Metrics m_{};
    SafeInsets     si_{};
    bool           mirror_ = false;
    bool           hudBehind_ = false;
    bool           hudCompact_ = false;
    bool           menuOverHotbar_ = false;
    bool           padOnHud_ = true;
    ItemPlace      items_[ITEMS]{};
};

} // namespace ui
