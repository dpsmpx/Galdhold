/**
 * @file slider.cpp
 * @brief Интерфейс: immediate-mode UI поверх Vulkan, HUD, меню.
 */
#include "slider.h"
#include "ui_theme.h"
#include "../config/localization.h"
#include "../core/log.h"
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <functional>
#include <string>

namespace ui {

namespace {
/// Подпись слева и значение справа — в одну строку, пока они не
/// налезают друг на друга; иначе подпись сверху, значение снизу
/// справа. Узкая колонка настроек укладывала «ИНВЕРСИЯ ПО X» поверх
/// «ВЫКЛ».
///
/// Размеры — в dp и ступенях темы, а не в пикселях: подписи
/// настроек писались ступенью 1.6 пикселя и на плотном экране
/// выходили в 11 пикселей высотой в строке на 112.
void labelAndValue(UiContext& ui, Rect r, const std::string& label,
                   const char* value, UiColor valueColor) {
    const float pad = ui.dp(theme::SPACE_M_DP);
    const float body = ui.widgetTextScale();
    const float lw = label.empty() ? 0.f : ui.textWidth(label, body);
    const float vw = ui.textWidth(value, body);
    const bool stacked = lw + vw + pad * 3.f > r.w;
    if (stacked) {
        // Две строки. Подпись шире строки — мельче, пока не влезет.
        const float ls = ui.fitScale(label, r.w - pad * 2.f, body);
        const float vs = ui.fitScale(value, r.w - pad * 2.f, body);
        // И по высоте обе строки обязаны поместиться.
        float lh = ui.textHeight(ls), vh = ui.textHeight(vs);
        const float gapY = std::max(0.f, (r.h - lh - vh) / 3.f);
        if (!label.empty()) ui.text(label, r.x + pad, r.y + gapY, ls, theme::TextPrimary);
        ui.text(value, r.x + r.w - ui.textWidth(value, vs) - pad,
                r.y + gapY * 2.f + lh, vs, valueColor);
    } else {
        const float y = r.y + (r.h - ui.textHeight(body)) * 0.5f;
        if (!label.empty()) ui.text(label, r.x + pad, y, body, theme::TextPrimary);
        ui.text(value, r.x + r.w - vw - pad, y, body, valueColor);
    }
}
} // namespace

std::string sliderValueText(float v, float step, SliderUnit unit, float base) {
    char buf[48];
    switch (unit) {
        case SliderUnit::Percent:
            std::snprintf(buf, sizeof(buf), "%d%%", (int)std::lround(v * 100.f));
            break;
        case SliderUnit::PercentInt:
            std::snprintf(buf, sizeof(buf), "%d%%", (int)std::lround(v));
            break;
        case SliderUnit::PercentOf:
            std::snprintf(buf, sizeof(buf), "%d%%",
                          (int)std::lround(v / (base > 0.f ? base : 1.f) * 100.f));
            break;
        case SliderUnit::Degrees:
            std::snprintf(buf, sizeof(buf), "%d\xC2\xB0", (int)std::lround(v));
            break;
        case SliderUnit::Minutes: {
            const int s = (int)std::lround(v);
            if (s % 60 == 0)
                std::snprintf(buf, sizeof(buf), config::tr("%d min"), s / 60);
            else
                std::snprintf(buf, sizeof(buf), config::tr("%d min %d s"), s / 60, s % 60);
            break;
        }
        case SliderUnit::Meters:
            std::snprintf(buf, sizeof(buf), config::tr("%d m"), (int)std::lround(v * base));
            break;
        case SliderUnit::Plain:
        default:
            if (step >= 1.f) std::snprintf(buf, sizeof(buf), "%d", (int)(v + 0.5f));
            else             std::snprintf(buf, sizeof(buf), "%.2f", v);
            break;
    }
    return buf;
}

bool sliderWidget(UiContext& ui,
                  Rect r,
                  float* value,
                  float minV,
                  float maxV,
                  const std::string& label,
                  float step,
                  std::function<void(float)> onChanged,
                  SliderUnit unit,
                  float base)
{
    if (!value) return false;

    float range = maxV - minV;
    if (range < 0.0001f) range = 1.f;

    float norm = (*value - minV) / range;
    if (norm < 0.f) norm = 0.f;
    if (norm > 1.f) norm = 1.f;

    // Подпись с числом — строкой над дорожкой, дорожка — во всю
    // ширину под ними. Раньше подпись стояла слева от дорожки, пока
    // та оставалась дорожкой, а в узкой колонке вставала сверху: в
    // одной колонке настроек выходили ползунки двух видов, и с
    // крупными буквами «сверху» стало почти всегда — пусть будет
    // всегда. Длиннее и дорожка: она больше не делит строку с
    // подписью.
    char valBuf[48];
    std::snprintf(valBuf, sizeof(valBuf), "%s", sliderValueText(*value, step, unit, base).c_str());
    const float valueScale = ui.widgetTextScale();
    const float valW = ui.textWidth(valBuf, valueScale);

    float labelScale = ui.widgetTextScale();
    float labelW = label.empty() ? 0.f : ui.textWidth(label, labelScale);
    const float gap = ui.dp(theme::SPACE_M_DP);
    const float trackH = std::round(ui.dp(6.f));
    float trackX = r.x + labelW + (label.empty() ? 0.f : gap);
    float trackW = r.w - labelW - (label.empty() ? 0.f : gap) - valW - gap;
    float trackY = std::round(r.y + (r.h - trackH) * 0.5f);
    const bool stacked = !label.empty();
    if (stacked) {
        // Подпись — во всю ширину колонки, число — в конце дорожки:
        // так подписи достаётся вся строка, и длинная русская
        // («МЁРТВАЯ ЗОНА ДЖОЙСТИКА») остаётся крупной. Шире строки —
        // мельче, пока не влезет: иначе она уходит в соседнюю колонку.
        labelScale = ui.fitScale(label, r.w, labelScale);
        trackX = r.x;
        trackW = r.w - valW - gap;
        trackY = std::round(r.y + r.h - trackH - ui.dp(theme::SPACE_M_DP));
    }
    if (trackW < ui.dp(20.f)) trackW = ui.dp(20.f);

    // Касание ловит вся часть строки от начала дорожки до правого края
    // (при подписи сверху — вся строка): палец, уехавший на число за
    // концом дорожки, продолжает тянуть бегунок, а не теряет его.
    const Rect hit = stacked ? r
                             : Rect{ trackX, r.y, r.x + r.w - trackX, r.h };
    int idx = ui.pushInteractiveRect(hit, nullptr);
    bool pressed = ui.isInteractivePressed(idx);
    // С клавиатуры и геймпада — шагом влево-вправо (К5, W6): шаг
    // ползунка, а у плавного — двадцатая часть хода. Значение берётся
    // нынешнее: шаг приходит между кадрами, а указатель на значение
    // живёт только в этом.
    {
        const float cur = *value, lo = minV, hi = maxV;
        const float stepV = step > 0.f ? step : range / 20.f;
        ui.setAdjust(idx, [cur, lo, hi, stepV, onChanged](int dir) {
            float nv = cur + (float)dir * stepV;
            nv = nv < lo ? lo : (nv > hi ? hi : nv);
            if (nv != cur && onChanged) onChanged(nv);
        });
    }

    bool changed = false;

    // Обработка drag: если палец на слайдере — считаем значение.
    if (pressed && ui.hasActivePointer()) {
        float px = ui.pointerX();
        float local = (px - trackX) / trackW;
        if (local < 0.f) local = 0.f;
        if (local > 1.f) local = 1.f;

        float newV = minV + local * range;
        if (step > 0.f) {
            newV = minV + std::round((newV - minV) / step) * step;
            if (newV > maxV) newV = maxV;
            if (newV < minV) newV = minV;
        }
        if (newV != *value) {
            *value = newV;
            changed = true;
            if (onChanged) onChanged(newV);
        }
        norm = (*value - minV) / range;
        if (norm < 0.f) norm = 0.f;
        if (norm > 1.f) norm = 1.f;
    }

    // ---- Рендер ----
    const float stroke = std::max(1.f, std::round(ui.dp(theme::STROKE_DP)));
    // Палитра — темы, как у всего интерфейса: дорожка — ложе панели,
    // заполненная часть и бегунок — акцент. Голубая дорожка и серый
    // бегунок были единственными такими элементами в игре.
    ui.rect(trackX, trackY, trackW, trackH, theme::Ink);
    ui.rectOutline(trackX, trackY, trackW, trackH, stroke, theme::Stroke);

    float fillW = trackW * norm;
    ui.rect(trackX, trackY, fillW, trackH, theme::Accent);

    const float thumbW = std::round(ui.dp(10.f));
    const float thumbOver = std::round(ui.dp(4.f));
    float thumbX = trackX + fillW - thumbW * 0.5f;
    if (thumbX < trackX - thumbW * 0.5f) thumbX = trackX - thumbW * 0.5f;
    if (thumbX > trackX + trackW - thumbW * 0.5f)
        thumbX = trackX + trackW - thumbW * 0.5f;

    ui.rect(thumbX, trackY - thumbOver, thumbW, trackH + thumbOver * 2.f,
            pressed ? theme::AccentPressed : theme::TextPrimary);
    ui.rectOutline(thumbX, trackY - thumbOver, thumbW, trackH + thumbOver * 2.f,
                   stroke, theme::Ink);

    // Значение — справа: в строку с подписью, если та встала над
    // дорожкой, иначе в конце дорожки. Число считалось заново уже
    // ПОСЛЕ перетаскивания — берём то же, что показывает бегунок.
    std::snprintf(valBuf, sizeof(valBuf), "%s", sliderValueText(*value, step, unit, base).c_str());
    // Над дорожкой строке — место от верха строки до бегунка.
    const float aboveTrack = trackY - thumbOver - r.y;
    const float lineY = stacked
        ? r.y + std::max(0.f, (aboveTrack - ui.textHeight(labelScale)) * 0.5f)
        : r.y + (r.h - ui.textHeight(labelScale)) * 0.5f;
    if (!label.empty()) ui.text(label, r.x, lineY, labelScale, theme::TextPrimary);
    // Число — в конце дорожки, по её середине, но не ниже строки.
    const float valueY = std::min(trackY + (trackH - ui.textHeight(valueScale)) * 0.5f,
                                  r.y + r.h - ui.textHeight(valueScale));
    ui.text(valBuf, r.x + r.w - ui.textWidth(valBuf, valueScale), valueY,
            valueScale, theme::TextSecondary);

    return changed;
}

void toggleWidget(UiContext& ui,
                  Rect r,
                  int interactiveIdx,
                  const bool* value,
                  const std::string& label)
{
    if (!value) return;

    const bool pressed = ui.isInteractivePressed(interactiveIdx);

    // Как любая кнопка игры: плашка и рамка темы, нажатая — акцентом.
    // Зелёный и серый тумблеры были единственными такими плашками в
    // интерфейсе. Включённое показывала толстая рамка акцента — тем
    // же признаком, что выбранную вкладку, и рядом их было не
    // различить (docs/audits/UI_UX_AUDIT_V1.md, И25). Теперь у
    // переключателя свой признак: маленький тумблер справа — у
    // включённого дорожка акцентом и бегунок справа, у выключенного
    // дорожка тёмная и бегунок слева, — и значение словом рядом.
    const UiColor bg = pressed ? theme::Accent : theme::PanelRaised;
    ui.cutRect(r.x, r.y, r.w, r.h, ui.dp(theme::CHAMFER_CELL_DP), bg);
    const float stroke = std::max(1.f, std::round(ui.dp(theme::STROKE_DP)));
    ui.cutRectOutline(r.x, r.y, r.w, r.h, ui.dp(theme::CHAMFER_CELL_DP), stroke,
                   pressed ? theme::AccentPressed : theme::Stroke);

    const float pad = ui.dp(theme::SPACE_M_DP);
    const float sw = std::round(ui.dp(TOGGLE_SWITCH_W_DP));
    const float sh = std::round(ui.dp(TOGGLE_SWITCH_H_DP));
    const float sx = r.x + r.w - pad - sw;
    const float sy = std::round(r.y + (r.h - sh) * 0.5f);
    ui.rect(sx, sy, sw, sh, *value ? theme::Accent : theme::Ink);
    ui.rectOutline(sx, sy, sw, sh, stroke, pressed ? theme::Ink
                                           : (*value ? theme::Accent : theme::Stroke));
    const float in = std::max(stroke, std::round(ui.dp(3.f)));
    const float k = sh - in * 2.f;
    ui.rect(*value ? sx + sw - in - k : sx + in, sy + in, k, k,
            *value ? theme::Ink : theme::TextSecondary);

    // Ключи On и Off в таблице строк были с самого начала и не
    // звались ни разу: тумблеры настроек писали «ON» и «OFF»
    // литералом, и русский экран настроек был наполовину
    // английским.
    const char* stateStr = config::T(*value ? config::StrKey::On
                                            : config::StrKey::Off);
    Rect text = r;
    text.w = std::max(0.f, sx - r.x);
    labelAndValue(ui, text, label, stateStr,
                  pressed ? theme::Ink : (*value ? theme::Accent : theme::TextSecondary));
}

void cycleWidget(UiContext& ui,
                 Rect r,
                 int interactiveIdx,
                 const std::string& label,
                 const char* const* options,
                 u32 count,
                 const u32* index)
{
    if (!index || !options || count == 0) return;
    const u32 cur = *index < count ? *index : 0;

    const bool pressed = ui.isInteractivePressed(interactiveIdx);

    ui.cutRect(r.x, r.y, r.w, r.h, ui.dp(theme::CHAMFER_CELL_DP), pressed ? theme::Accent : theme::PanelRaised);
    ui.cutRectOutline(r.x, r.y, r.w, r.h, ui.dp(theme::CHAMFER_CELL_DP),
                   std::max(1.f, std::round(ui.dp(theme::STROKE_DP))),
                   pressed ? theme::AccentPressed : theme::Stroke);

    labelAndValue(ui, r, label, options[cur], pressed ? theme::Ink : theme::Accent);
}

} // namespace ui
