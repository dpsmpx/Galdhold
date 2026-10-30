/**
 * @file ui_theme.h
 * @brief Дизайн-система интерфейса: единицы, цвет, шрифт, размеры.
 *
 * Исполняемая половина docs/UI_DESIGN_SYSTEM.md. Числа здесь и там
 * обязаны совпадать — за этим следит проверка на хосте.
 *
 * Правило одно: ни один экран не заводит собственный цвет, отступ или
 * масштаб текста. До этого файла в ui_system.cpp было 193 литерала
 * rgba со 131 уникальным цветом и десять ступеней шрифта.
 */
#pragma once
#include "ui_types.h"

namespace ui::theme {

// ============================================================
// 1. Единица длины: dp, а не пиксель
// ============================================================
//
// Размер цели касания задаёт палец, а он одного размера на любом
// экране. Значит переводить надо через ПЛОТНОСТЬ, а не через число
// пикселей.
//
// Прежний hudScale = screenH / 1080 считал именно от числа пикселей.
// Два телефона одного физического размера, 1080 и 720 по высоте,
// получали кнопки, различающиеся в полтора раза. На рабочем телефоне
// (2306x1080, ~397 ppi) это дало цели по 20..36 dp при норме 48:
// кнопка меню HUD — 3.2 мм при подушечке пальца 8..10 мм.

constexpr f32 DENSITY_BASE_DPI  = 160.f;   ///< dp определён при 160 dpi
constexpr f32 DENSITY_FALLBACK  = 2.0f;    ///< xhdpi, если система молчит
constexpr f32 USER_SCALE_MIN    = 0.85f;
constexpr f32 USER_SCALE_MAX    = 1.30f;

/// Общий масштаб интерфейса относительно размеров в dp.
///
/// Все размеры в этом файле и в раскладке записаны по меркам Android
/// — цель касания 48 dp, ряд 56, главная кнопка 72. На телефоне в
/// руках они выходили громоздкими: ряд меню занимал седьмую часть
/// высоты экрана, окна не помещали и половины того, что могли бы, и
/// кнопки упирались в пояс. Мерки оставлены прежними — по ним
/// считаются все соотношения, — а на экран они идут с этим
/// множителем: цель касания — около 38 dp, это по-прежнему шесть
/// миллиметров, палец попадает.
constexpr f32 UI_BASE_SCALE = 0.80f;

/// Опорный холст (Р16, решение автора 3 октября 2026): интерфейс
/// размечается один раз на 960 x 540 точек и целиком масштабируется под
/// экран так, чтобы холст влез. На телефоне, мониторе и планшете — одна
/// раскладка: одно число рядов и колонок, одно расположение.
///
/// Прежде точка шла от плотности экрана, на мониторе — с подгонкой до
/// 540 по короткой стороне: телефону доставалось 450–514 точек, монитору
/// 540, планшету около 1140, и окна перестраивались по месту — у каждого
/// устройства выходил свой интерфейс.
constexpr f32 CANVAS_W_DP = 960.f;
constexpr f32 CANVAS_H_DP = 540.f;

/// Нижняя граница точки — от обычной по плотности (UI_BASE_SCALE).
/// Мельче цели касания не становятся: холст, который при ней не влезает
/// (маленький плотный экран, крупный масштаб интерфейса), не ужимается
/// дальше — содержимое листается (исключение Р16).
constexpr f32 FIT_MIN = 0.75f;

// Предела ширины полосы меню (MENU_MAX_ASPECT) больше нет: меню стоит
// в холсте CANVAS_W_DP по ширине на любом экране (Р16), и строка
// настроек через весь монитор 32:9 не тянется.

/// Перевод dp в пиксели экрана.
///
/// Множителей ровно три, и каждый назван: плотность экрана, настройка
/// игрока uiScale и масштаб под экран (`fit`: холст 960 x 540 влезает
/// целиком, но точка не мельче нижней границы по плотности). Других
/// общих множителей быть не должно: каждый следующий делает размер на
/// экране непредсказуемым.
struct Metrics {
    f32 pxPerDp   = DENSITY_FALLBACK;
    f32 userScale = 1.f;
    f32 fit       = UI_BASE_SCALE;

    constexpr f32 dp(f32 v) const { return v * pxPerDp * userScale * fit; }

    /// AConfiguration_getDensity возвращает dpi, либо 0 (не сообщает),
    /// либо ACONFIGURATION_DENSITY_ANY (0xFFFE). Оба служебных
    /// значения означают «не знаю» — берём запасное.
    static constexpr Metrics fromDensityDpi(i32 dpi, f32 userScale = 1.f) {
        const f32 s = userScale < USER_SCALE_MIN ? USER_SCALE_MIN
                    : (userScale > USER_SCALE_MAX ? USER_SCALE_MAX : userScale);
        const bool known = dpi > 0 && dpi < 0xFFFE;
        return Metrics{ known ? (f32)dpi / DENSITY_BASE_DPI : DENSITY_FALLBACK, s,
                        UI_BASE_SCALE };
    }

    /// Те же мерки под экран w×h пикселей: точка — столько пикселей,
    /// чтобы холст CANVAS_W_DP x CANVAS_H_DP влез целиком (Р16), но не
    /// меньше FIT_MIN от обычной по плотности. На любом устройстве — одно
    /// правило: монитор, телефон и планшет одной пропорции получают одну
    /// и ту же раскладку. Окно выше, чем шире, вписывает холст по ширине
    /// — своя раскладка для него — исключение Р16, пока не сделанное.
    /// Масштаб игрока (userScale) в эту подгонку не входит и действует
    /// поверх: крупный интерфейс не влезает в холст и листается.
    constexpr Metrics fittedTo(f32 w, f32 h) const {
        Metrics m = *this;
        if (w <= 0.f || h <= 0.f || pxPerDp <= 0.f) return m;
        const f32 byW = w / CANVAS_W_DP, byH = h / CANVAS_H_DP;
        const f32 canvas = byW < byH ? byW : byH;
        const f32 floor = pxPerDp * UI_BASE_SCALE * FIT_MIN;
        m.fit = (canvas > floor ? canvas : floor) / pxPerDp;
        return m;
    }
};

// ============================================================
// 2. Размеры касания
// ============================================================
//
// TOUCH_MIN — не рекомендация, а нижняя граница: всё, что нажимается,
// не может быть меньше. Проверяется автоматически.

constexpr f32 TOUCH_MIN_DP      = 48.f;  ///< ниже палец промахивается
constexpr f32 TOUCH_REGULAR_DP  = 56.f;  ///< ряд, кнопка меню, ячейка
constexpr f32 TOUCH_PRIMARY_DP  = 72.f;  ///< главное действие экрана
constexpr f32 TOUCH_GAP_DP      =  8.f;  ///< зазор между соседними зонами

// Круглые кнопки поверх мира.
constexpr f32 PAD_BUTTON_MIN_DP = 64.f;
constexpr f32 PAD_BUTTON_MAX_DP = 96.f;

// ============================================================
// 3. Отступы: сетка 4 dp
// ============================================================
constexpr f32 SPACE_XS_DP  =  4.f;
constexpr f32 SPACE_S_DP   =  8.f;
constexpr f32 SPACE_M_DP   = 12.f;
constexpr f32 SPACE_L_DP   = 16.f;
constexpr f32 SPACE_XL_DP  = 24.f;
constexpr f32 SPACE_XXL_DP = 32.f;

/// Внутренний отступ панели и положение её заголовка.
constexpr f32 PANEL_PAD_DP = SPACE_L_DP;

// ============================================================
// 4. Форма: срез угла, а не скругление
// ============================================================
//
// Дуга стоит десяток треугольников на угол, срез — ровно один. И он
// гранёный, как сам мир: не прямой угол Minecraft и не полное
// скругление обычной мобильной игры.
constexpr f32 CHAMFER_PANEL_DP = 6.f;
constexpr f32 CHAMFER_CELL_DP  = 4.f;
constexpr f32 CHAMFER_NONE_DP  = 0.f;   ///< полосы, разделители

/// Штриховка недоступного (§9): косые полосы `Stroke` прозрачностью
/// HATCH_ALPHA — заметны на приглушённой плашке, но не спорят с её
/// текстом.
constexpr f32 HATCH_STEP_DP  = 8.f;
constexpr f32 HATCH_WIDTH_DP = 1.5f;
constexpr u8  HATCH_ALPHA    = 150;

/// Толщина рамок.
constexpr f32 STROKE_DP          = 2.f;
constexpr f32 STROKE_SELECTED_DP = 3.f;  ///< выбранное толще — признак помимо цвета

// ============================================================
// 5. Цвет
// ============================================================
//
// Контраст измерен по WCAG и закреплён проверкой. Пороги: основной
// текст >= 4.5, вторичный и недоступный >= 3.0.

// -- основа --
constexpr UiColor Ink         = rgba(0x0E, 0x12, 0x19, 255);
constexpr UiColor Panel       = rgba(0x1B, 0x21, 0x2C, 255);
constexpr UiColor PanelRaised = rgba(0x27, 0x30, 0x3F, 255);
constexpr UiColor Stroke      = rgba(0x3C, 0x46, 0x57, 255);

// -- текст --
constexpr UiColor TextPrimary   = rgba(0xF2, 0xF5, 0xFA, 255);
constexpr UiColor TextSecondary = rgba(0xAA, 0xB4, 0xC6, 255);
// #626C7C давал на PanelRaised 2.5 и был отвергнут: недоступное всё
// равно надо прочитать.
constexpr UiColor TextDisabled  = rgba(0x72, 0x7C, 0x8C, 255);

// -- акцент и смысл --
constexpr UiColor Accent        = rgba(0xF2, 0xB3, 0x3D, 255);
constexpr UiColor AccentPressed = rgba(0xFF, 0xD4, 0x78, 255);
constexpr UiColor Danger        = rgba(0xC4, 0x44, 0x3C, 255);
constexpr UiColor Success       = rgba(0x4F, 0xA8, 0x4A, 255);
/// Метки карты по категориям (ROADMAP 3.3.9): светлые, чтобы читались
/// поверх земли, и с тёмной обводкой.
constexpr UiColor MapQuest      = rgba(0xF2, 0xB3, 0x3D, 255);   ///< цель задания — акцент
constexpr UiColor MapHostile    = rgba(0xF2, 0x6B, 0x5E, 255);
constexpr UiColor MapFriendly   = rgba(0x7F, 0xD9, 0x74, 255);
constexpr UiColor MapLandmark   = rgba(0xE8, 0xEC, 0xF2, 255);
/// Свои метки игрока (ROADMAP 3.3.11): палитра из восьми, первый —
/// белый, стандартный (ответ автора 25 октября 2026). Порядок — номер
/// цвета в сохранении (map::Marker::color): новые — только в конец.
constexpr UiColor MarkerPalette[8] = {
    rgba(0xF2, 0xF4, 0xF7, 255),   // белый
    rgba(0xE5, 0x53, 0x4B, 255),   // красный
    rgba(0xF2, 0x9A, 0x38, 255),   // оранжевый
    rgba(0xF2, 0xD2, 0x4B, 255),   // жёлтый
    rgba(0x6C, 0xCB, 0x5F, 255),   // зелёный
    rgba(0x4F, 0xC3, 0xD9, 255),   // бирюзовый
    rgba(0x5A, 0x8D, 0xEE, 255),   // синий
    rgba(0xB5, 0x7B, 0xE8, 255),   // фиолетовый
};

// -- журнал событий (3.3.5): вид события — тоном строки --
// Красное — опасное и плохое, зелёное — хорошее, синее — рядовое
// (постановка 3.3.5). Тона светлые: строка — текст на панели HUD, и
// каждый проходит порог основного текста (>= 4.5).
constexpr UiColor JournalInfo   = rgba(0x8D, 0xB8, 0xF2, 255);
constexpr UiColor JournalGood   = rgba(0x8F, 0xD6, 0x8A, 255);
constexpr UiColor JournalDanger = rgba(0xF2, 0x8B, 0x82, 255);

// -- оценка производительности (окно отладки): пять ступеней --
// Шкала от зелёного к красному; каждая ступень отличается и тоном, и
// подписью рядом, так что цвет — не единственный признак.
constexpr UiColor PerfExcellent = rgba(0x3F, 0xC9, 0x8A, 255);
constexpr UiColor PerfGood      = rgba(0x9C, 0xCB, 0x4E, 255);
constexpr UiColor PerfNormal    = rgba(0xE6, 0xD0, 0x4F, 255);
constexpr UiColor PerfBad       = rgba(0xF0, 0x8A, 0x3C, 255);
constexpr UiColor PerfCritical  = rgba(0xEE, 0x5A, 0x4F, 255);

// -- ресурсы: заливка и своё тёмное ложе того же тона --
constexpr UiColor Hp    = rgba(0xD9, 0x48, 0x3F, 255);
constexpr UiColor HpBed = rgba(0x2A, 0x14, 0x14, 255);
constexpr UiColor Mp    = rgba(0x3D, 0x7F, 0xD9, 255);
constexpr UiColor MpBed = rgba(0x14, 0x1E, 0x2E, 255);
constexpr UiColor Sp    = rgba(0x5F, 0xB8, 0x4A, 255);
constexpr UiColor SpBed = rgba(0x16, 0x2A, 0x16, 255);
constexpr UiColor Xp    = rgba(0xA8, 0x68, 0xE0, 255);
constexpr UiColor XpBed = rgba(0x24, 0x16, 0x34, 255);

// -- книга (ui_system_book.cpp): развёрнутая книга, а не ещё одно окно --
// Переплёт кожи, страницы бумаги, текст чернилами. Контраст чернил к
// странице — как у текста к панели (проверка темы).
constexpr UiColor BookCover     = rgba(0x5B, 0x36, 0x24, 255);
constexpr UiColor BookCoverEdge = rgba(0x3B, 0x22, 0x16, 255);
constexpr UiColor BookPage      = rgba(0xEA, 0xDF, 0xC4, 255);
constexpr UiColor BookPageShade = rgba(0xD2, 0xC4, 0xA2, 255);  ///< у корешка и обрез
constexpr UiColor BookInk       = rgba(0x2B, 0x22, 0x19, 255);  ///< основной текст
constexpr UiColor BookInkSoft   = rgba(0x5C, 0x4B, 0x3A, 255);  ///< подписи, номера страниц
constexpr UiColor BookInkAccent = rgba(0x7A, 0x2E, 0x1F, 255);  ///< заголовки глав

// -- прозрачность --
constexpr u8 ALPHA_SCRIM    = 184;  ///< 0.72 — затемнение под модальным
constexpr u8 ALPHA_PANEL    = 240;  ///< 0.94 — панель поверх мира
constexpr u8 ALPHA_HUD      = 219;  ///< 0.86 — HUD поверх мира
/// 0.88 — карточка поверх сетки (сведения о предмете в сумке): сквозь
/// неё чуть видны соседние ячейки, а текст читается.
constexpr u8 ALPHA_CARD     = 224;
constexpr u8 ALPHA_DISABLED = 115;  ///< 0.45 — выключенный элемент

// ============================================================
// 6. Типографика
// ============================================================
//
// Шрифт растровый 5x7, латиница и кириллица заглавными. Ступеней
// ровно пять; промежуточных значений нет.
//
// Ступень — не пиксели экрана, а единицы по TEXT_DP_PER_UNIT dp: на
// экран она идёт через UiContext::glyphPx, округлённой до целого
// числа пикселей экрана на пиксель шрифта. Раньше ступень и была
// пикселями: на плотном телефоне основной текст выходил в 14
// пикселей, подписи настроек — в 11, а дробные 1.3 и 1.6 рисовали
// столбцы одной буквы разной ширины.
//
// Не влезает — сначала на пиксель шрифта мельче (UiContext::fitScale),
// и только потом сокращается текст (fitText).
constexpr f32 TEXT_DP_PER_UNIT = 0.8f;

constexpr f32 TEXT_DISPLAY = 3.6f;  ///< событие во весь экран
constexpr f32 TEXT_TITLE   = 2.6f;  ///< заголовок экрана
constexpr f32 TEXT_BODY    = 2.0f;  ///< кнопки, ряды, основной текст
constexpr f32 TEXT_LABEL   = 1.6f;  ///< подписи, вкладки
constexpr f32 TEXT_CAPTION = 1.3f;  ///< число в ячейке, служебное

constexpr f32 TEXT_SCALES[] = {
    TEXT_CAPTION, TEXT_LABEL, TEXT_BODY, TEXT_TITLE, TEXT_DISPLAY
};
constexpr u32 TEXT_SCALE_COUNT =
    (u32)(sizeof(TEXT_SCALES) / sizeof(TEXT_SCALES[0]));

/// Высота глифа в единицах ступени (без округления до пикселей —
/// его делает UiContext::textHeight).
constexpr f32 textHeight(f32 scale) { return 7.f * scale; }
/// Межстрочное расстояние — 1.4 от высоты ступени.
constexpr f32 lineHeight(f32 scale) { return textHeight(scale) * 1.4f; }

// ============================================================
// 7. Движение
// ============================================================
//
// Ввод никогда не ждёт анимации: действие происходит сразу, движение
// только показывает результат. Дольше 250 мс — ничего.
constexpr f32 ANIM_PRESS_S     = 0.f;    ///< нажатие видно в том же кадре
constexpr f32 ANIM_PANEL_IN_S  = 0.12f;
constexpr f32 ANIM_PANEL_OUT_S = 0.10f;
constexpr f32 ANIM_TOAST_IN_S  = 0.15f;
constexpr f32 ANIM_TOAST_OUT_S = 0.25f;
constexpr f32 ANIM_BAR_S       = 0.20f;  ///< полоса догоняет значение
constexpr f32 ANIM_SELECT_S    = 0.08f;
constexpr f32 ANIM_MAX_S       = 0.25f;  ///< потолок для любой анимации

constexpr f32 PANEL_IN_SCALE_FROM = 0.96f;

// ============================================================
// 8. Журнал событий (3.3.5)
// ============================================================
//
// Решение автора 16 октября 2026 (DECISIONS.md, история): всё — в
// журнал, важное (тайник, ловушка, задание) тоже; вид события — тоном
// строки, а не крупной надписью по центру. Строка — одно событие;
// новое встаёт снизу, старое уезжает вверх. Таймер у журнала общий:
// новое событие заводит его заново, истёк — уходит верхняя (старая)
// строка, и таймер заводится снова для оставшихся.
enum class NoticeKind : u8 { Info = 0, Good, Danger };

constexpr f32 JOURNAL_TIMER_S   = 4.0f;
/// Постановка 3.3.5: журнал показывает не меньше двух строк сразу.
constexpr u32 JOURNAL_LINES_MIN = 2;
/// Больше — старшая уходит сразу, не дожидаясь таймера.
constexpr u32 JOURNAL_LINES_MAX = 4;

constexpr UiColor noticeColor(NoticeKind k) {
    return k == NoticeKind::Danger ? JournalDanger
         : k == NoticeKind::Good   ? JournalGood
                                   : JournalInfo;
}

// ============================================================
// 9. Свободный центр экрана
// ============================================================
//
// Прямоугольник по центру, который не занимает ничто постоянное, кроме
// прицела и подсказки взаимодействия. Временному — уведомлениям,
// подсказкам кнопок — центр открыт (docs/UI_DESIGN_SYSTEM.md, §6).
constexpr f32 HUD_CLEAR_W_FRAC = 0.60f;
constexpr f32 HUD_CLEAR_H_FRAC = 0.50f;

} // namespace ui::theme
