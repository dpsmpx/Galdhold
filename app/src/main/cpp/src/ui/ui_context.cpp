/**
 * @file ui_context.cpp
 * @brief Интерфейс: immediate-mode UI поверх Vulkan, HUD, меню.
 */
#include "ui_context.h"
#include "font_data.h"
#include "../core/log.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#include <utility>

namespace ui {

void UiContext::init(UiRenderer* r, i32 w, i32 h) {
    r_ = r;
    screenW_ = w;
    screenH_ = h;
    interactives_.reserve(128);
    pendingTaps_.reserve(8);
}

// Один и тот же прямоугольник на соседних кадрах. Числа приходят из
// одних и тех же выражений, поэтому совпадают побитно; допуск нужен
// только на случай, когда размер экрана поменялся между кадрами.
bool UiContext::sameRect(const Rect& a, const Rect& b) {
    auto eq = [](float p, float q) { return std::fabs(p - q) < 0.5f; };
    return eq(a.x, b.x) && eq(a.y, b.y) && eq(a.w, b.w) && eq(a.h, b.h);
}

void UiContext::beginFrame() {
    interactives_.clear();
    pendingTaps_.clear();
    clipOn_ = false;
    if (r_) r_->beginFrame();
}

void UiContext::endFrame() {
    resolveFocus();
    // Наведение — по зонам законченного кадра: верхняя под курсором.
    hoverHit_ = false;
    if (hoverOn_)
        for (int i = (int)interactives_.size() - 1; i >= 0; --i) {
            const auto& it = interactives_[(usize)i];
            if (!it.rect.contains(hoverX_, hoverY_)) continue;
            hoverHit_ = true;
            hoverRect_ = it.rect;
            hoverCover_ = it.cover;
            break;
        }
    if (r_) r_->endFrame();
}

// --- NDC-конверсия ---
// Экранные координаты в координаты отсечения.
//
// В Vulkan ось Y направлена вниз: верх экрана это -1, низ +1. Здесь был
// перевод по правилам OpenGL (верх +1), из-за чего весь интерфейс
// оказывался отражён по вертикали, а всё прижатое к низу — джойстик,
// кнопки, пояс предметов — уезжало за верхний край экрана. Касания при
// этом обрабатывались по настоящим пиксельным координатам, и нажимать
// приходилось туда, где ничего не нарисовано.
static inline float toNdcX(float px, i32 W) { return (px / (float)W) * 2.f - 1.f; }
static inline float toNdcY(float py, i32 H) { return (py / (float)H) * 2.f - 1.f; }
static inline float toNdcW(float w,  i32 W) { return (w / (float)W) * 2.f; }
static inline float toNdcH(float h,  i32 H) { return (h / (float)H) * 2.f; }

void UiContext::setClip(Rect r) {
    clipOn_   = true;
    clipRect_ = r;
    if (r_) r_->setClip({ toNdcX(r.x, screenW_),       toNdcY(r.y, screenH_) },
                        { toNdcX(r.x + r.w, screenW_), toNdcY(r.y + r.h, screenH_) });
}

void UiContext::clearClip() {
    clipOn_ = false;
    if (r_) r_->clearClip();
}

void UiContext::rect(float x, float y, float w, float h, UiColor c) {
    if (!r_) return;
    float nx = toNdcX(x, screenW_);
    float ny = toNdcY(y, screenH_);
    float nw = toNdcW(w, screenW_);
    float nh = toNdcH(h, screenH_);
    // -1 — признак сплошной заливки, см. shaders/ui.frag: текстура
    // для неё не нужна вовсе.
    r_->pushQuad({ nx, ny }, { nw, nh }, -1.f, -1.f, -1.f, -1.f, c);
}

void UiContext::atlasQuad(const float uv[4], float x, float y, float w, float h,
                          UiColor c) {
    if (!r_) return;
    r_->pushQuad({ toNdcX(x, screenW_), toNdcY(y, screenH_) },
                 { toNdcW(w, screenW_), toNdcH(h, screenH_) },
                 uv[0], uv[1], uv[2], uv[3], c);
}

void UiContext::imageQuad(ImageSlot slot, float x, float y, float w, float h,
                          UiColor c, float u0, float v0, float u1, float v1) {
    if (!r_) return;
    r_->pushImageQuad(slot, { toNdcX(x, screenW_), toNdcY(y, screenH_) },
                      { toNdcW(w, screenW_), toNdcH(h, screenH_) },
                      u0, v0, u1, v1, c);
}

bool UiContext::hasImage(ImageSlot slot) const {
    return r_ && r_->hasImage(slot);
}

void UiContext::setImage(ImageSlot slot, VkImageView view, VkSampler sampler) {
    if (r_) r_->setImage(slot, view, sampler);
}

void UiContext::rectOutline(float x, float y, float w, float h, float th, UiColor c) {
    rect(x, y, w, th, c);
    rect(x, y + h - th, w, th, c);
    rect(x, y, th, h, c);
    rect(x + w - th, y, th, h, c);
}

void UiContext::cutRect(float x, float y, float w, float h, float cut, UiColor c) {
    cut = std::min(cut, std::min(w, h) * 0.5f);
    if (cut <= 0.5f) { rect(x, y, w, h, c); return; }
    // Средняя полоса во всю высоту, две боковые — между срезами.
    rect(x + cut, y, w - cut * 2.f, h, c);
    rect(x, y + cut, cut, h - cut * 2.f, c);
    rect(x + w - cut, y + cut, cut, h - cut * 2.f, c);
    if (!r_) return;
    auto tri = [&](float ax, float ay, float bx, float by, float cx, float cy) {
        r_->pushTri({ toNdcX(ax, screenW_), toNdcY(ay, screenH_) },
                    { toNdcX(bx, screenW_), toNdcY(by, screenH_) },
                    { toNdcX(cx, screenW_), toNdcY(cy, screenH_) }, c);
    };
    const float x1 = x + w, y1 = y + h;
    tri(x, y + cut,  x + cut, y,       x + cut, y + cut);
    tri(x1 - cut, y, x1, y + cut,      x1 - cut, y + cut);
    tri(x1, y1 - cut, x1 - cut, y1,    x1 - cut, y1 - cut);
    tri(x + cut, y1, x, y1 - cut,      x + cut, y1 - cut);
}

void UiContext::cutRectOutline(float x, float y, float w, float h, float cut,
                               float t, UiColor c) {
    cut = std::min(cut, std::min(w, h) * 0.5f);
    if (cut <= 0.5f) { rectOutline(x, y, w, h, t, c); return; }
    // Прямые стороны — между срезами.
    rect(x + cut, y, w - cut * 2.f, t, c);
    rect(x + cut, y + h - t, w - cut * 2.f, t, c);
    rect(x, y + cut, t, h - cut * 2.f, c);
    rect(x + w - t, y + cut, t, h - cut * 2.f, c);
    // Косые — полосой между срезом и его копией, сдвинутой внутрь на t:
    // внутренний край встречает внутренние края прямых сторон.
    const float d = t * (1.41421356f - 1.f);
    const float x1 = x + w, y1 = y + h;
    quad(x, y + cut,       x + cut, y,           x + cut + d, y + t,      x + t, y + cut + d, c);
    quad(x1 - cut, y,      x1, y + cut,          x1 - t, y + cut + d,     x1 - cut - d, y + t, c);
    quad(x1, y1 - cut,     x1 - cut, y1,         x1 - cut - d, y1 - t,    x1 - t, y1 - cut - d, c);
    quad(x + cut, y1,      x, y1 - cut,          x + t, y1 - cut - d,     x + cut + d, y1 - t, c);
}

void UiContext::hatch(float x, float y, float w, float h, float cut,
                      float step, float width, UiColor c) {
    if (!r_ || w <= 0.f || h <= 0.f || step <= 0.f || width <= 0.f) return;
    cut = std::max(0.f, std::min(cut, std::min(w, h) * 0.5f));
    // Плашка — выпуклый восьмиугольник (или прямоугольник без среза).
    std::vector<glm::vec2> shape;
    const float x1 = x + w, y1 = y + h;
    if (cut > 0.5f)
        shape = { { x + cut, y }, { x1 - cut, y }, { x1, y + cut }, { x1, y1 - cut },
                  { x1 - cut, y1 }, { x + cut, y1 }, { x, y1 - cut }, { x, y + cut } };
    else
        shape = { { x, y }, { x1, y }, { x1, y1 }, { x, y1 } };
    // Отсечь многоугольник полуплоскостью s * (px + py) >= s * k.
    auto clip = [](const std::vector<glm::vec2>& in, float k, float s) {
        std::vector<glm::vec2> out;
        for (usize i = 0; i < in.size(); ++i) {
            const glm::vec2 a = in[i], b = in[(i + 1) % in.size()];
            const float da = s * (a.x + a.y - k), db = s * (b.x + b.y - k);
            if (da >= 0.f) out.push_back(a);
            if ((da >= 0.f) != (db >= 0.f)) out.push_back(a + (b - a) * (da / (da - db)));
        }
        return out;
    };
    // Полоса — между прямыми x + y = u и x + y = u + width·√2.
    const float band = width * 1.41421356f;
    const float u0 = x + y, u1 = x1 + y1;
    for (float u = u0 + step * 0.5f; u < u1; u += step) {
        std::vector<glm::vec2> p = clip(clip(shape, u, 1.f), u + band, -1.f);
        for (usize i = 1; i + 1 < p.size(); ++i)
            r_->pushTri({ toNdcX(p[0].x, screenW_), toNdcY(p[0].y, screenH_) },
                        { toNdcX(p[i].x, screenW_), toNdcY(p[i].y, screenH_) },
                        { toNdcX(p[i + 1].x, screenW_), toNdcY(p[i + 1].y, screenH_) }, c);
    }
}

float UiContext::glyphPx(float scale) const {
    const float g = std::floor(scale * textUnitPx_ + 0.5f);
    return g < 1.f ? 1.f : g;
}

float UiContext::glyphPxBound(float scale) const {
    return std::max(scale * textUnitPx_ + dp(0.5f), glyphPx(scale));
}

float UiContext::fitScale(const std::string& s, float maxW, float scale,
                          float maxH) const {
    float g = glyphPx(scale);
    // Ширина линейна по пикселю шрифта: ширина при одном пикселе,
    // умноженная на число пикселей.
    const float unitW = textWidth(s, 1.f / textUnitPx_);
    while (g > 1.f && (unitW * g > maxW || 7.f * g > maxH)) g -= 1.f;
    // Ступень, которая даёт ровно g: середина отрезка округления,
    // чтобы накопленная ошибка деления не уронила её на соседнюю.
    return g == glyphPx(scale) ? scale : g / textUnitPx_;
}

float UiContext::fitWrappedScale(const std::string& s, float maxW, float maxH, float scale,
                                 float floor) const {
    const float top = glyphPx(scale), low = glyphPx(floor);
    for (float g = top; g >= low; g -= 1.f) {
        const float k = g == top ? scale : g / textUnitPx_;
        if (wrappedHeight(s, maxW, k) > maxH) continue;
        // Слово длиннее строки перенос рвёт сам (wrapLines), и строки
        // всегда в ширину: годится только ступень, при которой каждое
        // слово встаёт целиком (проверяющий 24 октября 2026).
        bool fits = true;
        for (usize at = 0; fits && at <= s.size();) {
            usize end = s.find_first_of(" \n", at);
            if (end == std::string::npos) end = s.size();
            fits = textWidth(s.substr(at, end - at), k) <= maxW;
            at = end + 1;
        }
        if (fits) return k;
    }
    return floor;
}

void UiContext::text(const std::string& s, float x, float y, float scale, UiColor c) {
    const float g = glyphPx(scale);
    // Строка начинается с целого пикселя: иначе при ровном размере
    // пикселя шрифта его граница ляжет между пикселями экрана, и
    // столбцы глифа снова выйдут разной ширины.
    x = std::round(x);
    y = std::round(y);
    if (runSink_ || textSink_) {
        usize n = 0, lines = 1, longest = 0;
        for (usize i = 0; i < s.size(); ) {
            const u32 cp = utf8Next(s.data(), s.size(), i);
            if (cp == (u32)'\n') { ++lines; longest = std::max(longest, n); n = 0; }
            else ++n;
        }
        longest = std::max(longest, n);
        // Ширина — до последнего закрашенного столбца: пустой
        // межбуквенный столбец за последней буквой никуда не лезет.
        float rx = x, ry = y;
        float rw = longest ? ((float)longest * 6.f - 1.f) * g : 0.f;
        float rh = (float)(lines - 1) * 9.f * g + 7.f * g;
        // Под обрезкой на экран выходит только видимая часть строки —
        // её и записываем; целиком обрезанной на экране нет вовсе.
        bool seen = true;
        if (clipOn_) {
            const float x0 = std::max(rx, clipRect_.x);
            const float y0 = std::max(ry, clipRect_.y);
            const float x1 = std::min(rx + rw, clipRect_.x + clipRect_.w);
            const float y1 = std::min(ry + rh, clipRect_.y + clipRect_.h);
            seen = x0 < x1 && y0 < y1;
            rx = x0; ry = y0; rw = x1 - x0; rh = y1 - y0;
        }
        if (seen && textSink_) textSink_->push_back(s);
        if (seen && runSink_)  runSink_->push_back({ s, rx, ry, rw, rh, g });
    }
    if (!r_) return;
    float cx = x;
    const float cw = 6.f * g;

    // Строка читается ПО СИМВОЛАМ, а не по байтам.
    //
    // Кириллица в UTF-8 двухбайтовая, и побайтное чтение давало на
    // каждую букву два пробела: русский язык стирал интерфейс, а
    // ширина строки выходила вдвое больше настоящей.
    for (usize i = 0; i < s.size(); ) {
        const u32 cp = utf8Next(s.data(), s.size(), i);
        if (cp == (u32)'\n') {
            y += 9.f * g;
            cx = x;
            continue;
        }
        int idx = glyphIndex(cp);
        if (idx < 0) idx = (int)' ' - FONT_FIRST;   // нечем рисовать

        int col = idx % 16, row = idx / 16;
        const float aw = (float)UI_ATLAS_W, ah = (float)UI_ATLAS_H;
        float u0 = (float)(col * 6)      / aw;
        float v0 = (float)(row * 8)      / ah;
        float u1 = (float)(col * 6 + 5)  / aw;
        float v1 = (float)(row * 8 + 7)  / ah;

        float nx = toNdcX(cx, screenW_);
        float ny = toNdcY(y,  screenH_);
        float nw = toNdcW(5.f * g, screenW_);
        float nh = toNdcH(7.f * g, screenH_);
        r_->pushQuad({ nx, ny }, { nw, nh }, u0, v0, u1, v1, c);
        cx += cw;
    }
}

void UiContext::circle(float cx, float cy, float r, UiColor c, int segments) {
    if (!r_ || r <= 0.f) return;
    if (segments < 6) segments = 6;
    if (segments > 64) segments = 64;
    const glm::vec2 mid{ toNdcX(cx, screenW_), toNdcY(cy, screenH_) };
    const float rx = toNdcW(r, screenW_);
    const float ry = toNdcH(r, screenH_);
    glm::vec2 prev{ mid.x + rx, mid.y };
    for (int i = 1; i <= segments; ++i) {
        const float a = 6.28318530718f * (float)i / (float)segments;
        const glm::vec2 cur{ mid.x + rx * std::cos(a), mid.y + ry * std::sin(a) };
        r_->pushTri(mid, prev, cur, c);
        prev = cur;
    }
}

void UiContext::quad(float x0, float y0, float x1, float y1,
                     float x2, float y2, float x3, float y3, UiColor c) {
    if (!r_) return;
    const glm::vec2 a{ toNdcX(x0, screenW_), toNdcY(y0, screenH_) };
    const glm::vec2 b{ toNdcX(x1, screenW_), toNdcY(y1, screenH_) };
    const glm::vec2 d{ toNdcX(x2, screenW_), toNdcY(y2, screenH_) };
    const glm::vec2 e{ toNdcX(x3, screenW_), toNdcY(y3, screenH_) };
    r_->pushTri(a, b, d, c);
    r_->pushTri(a, d, e, c);
}

void UiContext::ring(float cx, float cy, float rInner, float rOuter,
                     UiColor c, int segments)
{
    if (!r_ || rOuter <= rInner) return;
    if (segments < 6) segments = 6;
    if (segments > 64) segments = 64;
    const glm::vec2 mid{ toNdcX(cx, screenW_), toNdcY(cy, screenH_) };
    const float ix = toNdcW(rInner, screenW_);
    const float iy = toNdcH(rInner, screenH_);
    const float ox = toNdcW(rOuter, screenW_);
    const float oy = toNdcH(rOuter, screenH_);
    glm::vec2 pi{ mid.x + ix, mid.y }, po{ mid.x + ox, mid.y };
    for (int i = 1; i <= segments; ++i) {
        const float a = 6.28318530718f * (float)i / (float)segments;
        const float ca = std::cos(a), sa = std::sin(a);
        const glm::vec2 ci{ mid.x + ix * ca, mid.y + iy * sa };
        const glm::vec2 co{ mid.x + ox * ca, mid.y + oy * sa };
        r_->pushTri(pi, po, co, c);
        r_->pushTri(pi, co, ci, c);
        pi = ci; po = co;
    }
}

float UiContext::textWidth(const std::string& s, float scale) const {
    // Считаем СИМВОЛЫ, а не байты: «ПРОДОЛЖИТЬ» это десять знаков и
    // двадцать байт, и по байтам центрирование уезжало вдвое.
    usize n = 0;
    for (usize i = 0; i < s.size(); ) { utf8Next(s.data(), s.size(), i); ++n; }
    return (float)n * 6.f * glyphPx(scale);
}

// Разбивка на строки по словам.
//
// Ширина считается в СИМВОЛАХ: после перевода шрифта на UTF-8 байты
// и символы больше не одно и то же, и по байтам русская реплика
// переносилась бы вдвое раньше, чем нужно.
static std::vector<std::string> wrapLines(const std::string& s,
                                          float maxWidth, float glyph)
{
    std::vector<std::string> out;
    const float cw = 6.f * glyph;
    const usize perLine = (cw > 0.f && maxWidth > cw)
                        ? (usize)(maxWidth / cw) : (usize)1;

    std::string line, word;
    usize lineLen = 0, wordLen = 0;

    auto flushWord = [&]() {
        if (word.empty()) return;
        if (lineLen != 0 && lineLen + 1 + wordLen > perLine) {
            out.push_back(line);
            line.clear(); lineLen = 0;
        }
        if (lineLen != 0) { line += ' '; ++lineLen; }
        line += word; lineLen += wordLen;
        word.clear(); wordLen = 0;
    };

    for (usize i = 0; i < s.size(); ) {
        const usize at = i;
        const u32 cp = utf8Next(s.data(), s.size(), i);
        if (cp == (u32)'\n') {
            flushWord();
            out.push_back(line);
            line.clear(); lineLen = 0;
            continue;
        }
        if (cp == (u32)' ') { flushWord(); continue; }
        word.append(s, at, i - at);
        ++wordLen;
        // Слово длиннее строки рвём принудительно, иначе оно уедет.
        if (wordLen >= perLine) flushWord();
    }
    flushWord();
    if (!line.empty() || out.empty()) out.push_back(line);
    return out;
}

float UiContext::textWrapped(const std::string& s, float x, float y,
                             float maxWidth, float scale, UiColor c)
{
    if (textSink_) textSink_->push_back(s);
    const auto lines = wrapLines(s, maxWidth, glyphPx(scale));
    const float step = lineStep(scale);
    for (usize i = 0; i < lines.size(); ++i)
        text(lines[i], x, y + (float)i * step, scale, c);
    return (float)lines.size() * step;
}

float UiContext::wrappedHeight(const std::string& s, float maxWidth,
                               float scale) const
{
    return (float)wrapLines(s, maxWidth, glyphPx(scale)).size() * lineStep(scale);
}

float UiContext::wrappedHeightBound(const std::string& s, float maxWidth,
                                    float scale) const
{
    const float g = glyphPxBound(scale);
    // Шаг строки — как lineStep: высота глифа и два пикселя шрифта.
    return (float)wrapLines(s, maxWidth, g).size() * 9.f * g;
}

std::vector<std::string> UiContext::wrappedLines(const std::string& s, float maxWidth,
                                                float scale) const
{
    return wrapLines(s, maxWidth, glyphPx(scale));
}

int UiContext::pushCover(Rect r) {
    const int idx = pushInteractiveRect(r, []() {});
    interactives_[(usize)idx].cover = true;
    return idx;
}

int UiContext::pushInteractiveRect(Rect r, std::function<void()> onTap) {
    int idx = (int)interactives_.size();
    const Rect full = r;
    // Под обрезкой нажимается только видимая часть: строка списка,
    // уехавшая под заголовок, не перехватывает касание у заголовка.
    // Целиком невидимая остаётся в списке пустой — номер области
    // вызывающему всё равно нужен.
    bool clipped = false;
    if (clipOn_) {
        const float x0 = std::max(r.x, clipRect_.x);
        const float y0 = std::max(r.y, clipRect_.y);
        const float x1 = std::min(r.x + r.w, clipRect_.x + clipRect_.w);
        const float y1 = std::min(r.y + r.h, clipRect_.y + clipRect_.h);
        clipped = x0 > r.x || y0 > r.y || x1 < r.x + r.w || y1 < r.y + r.h;
        r = (x0 < x1 && y0 < y1) ? Rect{ x0, y0, x1 - x0, y1 - y0 }
                                 : Rect{ r.x, r.y, 0.f, 0.f };
    }
    Interactive it;
    it.full = full;
    it.rect = r;
    it.clipped = clipped;
    it.onTap = std::move(onTap);
    // Нажатие началось на прошлом кадре, а список с тех пор собран
    // заново. Восстанавливаем подсветку по геометрии: прямоугольник
    // одной и той же кнопки от кадра к кадру не меняется.
    if (capture_.active && sameRect(capture_.rect, r)) {
        it.ownerTouch = capture_.touchId;
        it.pressed    = capture_.inside;
    }
    interactives_.push_back(std::move(it));
    return idx;
}

bool UiContext::button(const std::string& label, Rect r, int interactiveIdx,
                       UiColor bg, UiColor fg)
{
    bool pressed = false;
    if (interactiveIdx >= 0 && interactiveIdx < (int)interactives_.size()) {
        pressed = interactives_[interactiveIdx].pressed;
    }

    UiColor fill = pressed ? rgba(180,180,180,255) : bg;
    rect(r.x, r.y, r.w, r.h, fill);
    rectOutline(r.x, r.y, r.w, r.h,
                std::max(1.f, std::round(dp(buttonStyle_.strokeDp))), COL_BLACK);

    // Подпись — основным текстом; длинная ужимается до ширины кнопки
    // за вычетом полей, а не вылезает за рамку.
    const float s = fitScale(label, r.w - dp(buttonStyle_.padDp) * 2.f,
                             buttonStyle_.textScale);
    float tw = textWidth(label, s);
    float th = textHeight(s);
    text(label, r.x + (r.w - tw) * 0.5f, r.y + (r.h - th) * 0.5f, s, fg);

    for (auto& t : pendingTaps_) {
        if (!t.done && r.contains(t.px, t.py)) {
            t.done = true;
            return true;
        }
    }
    return false;
}

bool UiContext::isInteractivePressed(int idx) const {
    if (idx < 0 || idx >= (int)interactives_.size()) return false;
    return interactives_[idx].pressed;
}

void UiContext::cancelPress() {
    if (!capture_.active) return;
    for (auto& it : interactives_)
        if (sameRect(it.rect, capture_.rect)) { it.pressed = false; it.ownerTouch = -1; }
    capture_ = Capture{};
}

// ============================================================
// Фокус (К5, W6)
// ============================================================

bool UiContext::focusable(usize i) const {
    if (i >= interactives_.size()) return false;
    const Interactive& it = interactives_[i];
    if (it.cover || it.rect.w <= 0.5f || it.rect.h <= 0.5f) return false;
    // Накрыта крышкой, положенной позже, — под окном вопроса или
    // карточкой предмета: туда фокусу нельзя, как и пальцу.
    const float cx = it.rect.x + it.rect.w * 0.5f, cy = it.rect.y + it.rect.h * 0.5f;
    for (usize k = i + 1; k < interactives_.size(); ++k)
        if (interactives_[k].cover && interactives_[k].rect.contains(cx, cy)) return false;
    return true;
}

int UiContext::focusIdx() const {
    if (!focusOn_) return -1;
    for (int i = (int)interactives_.size() - 1; i >= 0; --i)
        if (sameRect(interactives_[(usize)i].rect, focusRect_) && focusable((usize)i)) return i;
    return -1;
}

void UiContext::resolveFocus() {
    if (!focusOn_) return;
    if (focusIdx() >= 0) return;
    // Кнопки на прежнем месте нет — ближайшая к нему.
    const float fx = focusRect_.x + focusRect_.w * 0.5f, fy = focusRect_.y + focusRect_.h * 0.5f;
    int best = -1;
    float bestD = 0.f;
    for (usize i = 0; i < interactives_.size(); ++i) {
        if (!focusable(i)) continue;
        const Rect& r = interactives_[i].rect;
        const float dx = r.x + r.w * 0.5f - fx, dy = r.y + r.h * 0.5f - fy;
        const float d = dx * dx + dy * dy;
        if (best < 0 || d < bestD) { best = (int)i; bestD = d; }
    }
    if (best < 0) { focusOn_ = false; return; }
    focusRect_ = interactives_[(usize)best].rect;
}

bool UiContext::moveFocus(NavDir d) {
    const int cur = focusIdx();
    if (cur < 0) return false;
    const Rect f = interactives_[(usize)cur].rect;
    const float fcx = f.x + f.w * 0.5f, fcy = f.y + f.h * 0.5f;
    const bool horiz = d == NavDir::Left || d == NavDir::Right;
    int best = -1;
    float bestScore = 0.f;
    for (usize i = 0; i < interactives_.size(); ++i) {
        if ((int)i == cur || !focusable(i)) continue;
        const Rect& r = interactives_[i].rect;
        const float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
        // Только то, что лежит в эту сторону: центр дальше нашего, а
        // ближний край — не позади нашего центра.
        float along = 0.f;
        switch (d) {
            case NavDir::Right: if (cx <= fcx + 0.5f || r.x + r.w <= fcx) continue; along = r.x - (f.x + f.w); break;
            case NavDir::Left:  if (cx >= fcx - 0.5f || r.x >= fcx)       continue; along = f.x - (r.x + r.w); break;
            case NavDir::Down:  if (cy <= fcy + 0.5f || r.y + r.h <= fcy) continue; along = r.y - (f.y + f.h); break;
            case NavDir::Up:    if (cy >= fcy - 0.5f || r.y >= fcy)       continue; along = f.y - (r.y + r.h); break;
        }
        along = std::max(0.f, along);
        // Поперёк — насколько разъехались: перекрываются по поперечной
        // оси — ноль, иначе зазор. Он весит вдвое: соседняя строка в
        // том же столбце ближе, чем строка наискосок через экран.
        const float a0 = horiz ? f.y : f.x, a1 = horiz ? f.y + f.h : f.x + f.w;
        const float b0 = horiz ? r.y : r.x, b1 = horiz ? r.y + r.h : r.x + r.w;
        const float across = std::max(0.f, std::max(b0 - a1, a0 - b1));
        const float centre = std::fabs(horiz ? cy - fcy : cx - fcx);
        const float score = along + across * 2.f + centre * 0.1f;
        if (best < 0 || score < bestScore) { best = (int)i; bestScore = score; }
    }
    if (best < 0) return false;
    focusRect_ = interactives_[(usize)best].rect;
    return true;
}

bool UiContext::activateFocus() {
    const int cur = focusIdx();
    if (cur < 0) return false;
    auto onTap = interactives_[(usize)cur].onTap;
    if (!onTap) return false;
    onTap();
    return true;
}

void UiContext::setAdjust(int idx, std::function<void(int)> adjust) {
    if (idx >= 0 && idx < (int)interactives_.size())
        interactives_[(usize)idx].adjust = std::move(adjust);
}

bool UiContext::adjustFocus(int dir) {
    const int cur = focusIdx();
    if (cur < 0 || !interactives_[(usize)cur].adjust) return false;
    interactives_[(usize)cur].adjust(dir);
    return true;
}

bool UiContext::focusAdjustable() const {
    const int cur = focusIdx();
    return cur >= 0 && (bool)interactives_[(usize)cur].adjust;
}

bool UiContext::focusClipped(Rect& full) const {
    const int cur = focusIdx();
    if (cur < 0 || !interactives_[(usize)cur].clipped) return false;
    full = interactives_[(usize)cur].full;
    return true;
}

bool UiContext::handleTouch(i32 id, float px, float py, int phase) {
    // Обновляем активный указатель.
    if (phase == 0) {  // DOWN
        if (!pointerActive_) {
            pointerActive_ = true;
            activePointerId_ = id;
            pointerX_ = px;
            pointerY_ = py;
        }
    } else if (phase == 2) {  // MOVE
        if (pointerActive_ && activePointerId_ == id) {
            pointerX_ = px;
            pointerY_ = py;
        }
    } else if (phase == 1) {  // UP
        if (pointerActive_ && activePointerId_ == id) {
            pointerX_ = px;
            pointerY_ = py;
            pointerActive_ = false;
            activePointerId_ = -1;
        }
    }

    // Логика интерактивных прямоугольников.
    //
    // Нажатое запоминаем в capture_, а не в самом списке: список
    // пересобирается каждым кадром, а палец держат дольше кадра.
    if (phase == 0) {
        if (capture_.active) return false;   // одно нажатие за раз
        for (int i = (int)interactives_.size() - 1; i >= 0; --i) {
            auto& it = interactives_[i];
            if (!it.rect.contains(px, py)) continue;
            it.ownerTouch   = id;
            it.pressed      = true;
            capture_.active  = true;
            capture_.touchId = id;
            capture_.rect    = it.rect;
            capture_.onTap   = it.onTap;
            capture_.inside  = true;
            return true;
        }
        return false;
    }

    if (phase == 2) {
        if (!capture_.active || capture_.touchId != id) return false;
        capture_.inside = capture_.rect.contains(px, py);
        for (auto& it : interactives_)
            if (sameRect(it.rect, capture_.rect)) it.pressed = capture_.inside;
        return true;
    }

    if (phase == 1) {
        if (!capture_.active || capture_.touchId != id) return false;
        const bool inside = capture_.rect.contains(px, py);
        auto onTap = std::move(capture_.onTap);
        for (auto& it : interactives_)
            if (sameRect(it.rect, capture_.rect)) { it.pressed = false; it.ownerTouch = -1; }
        capture_ = Capture{};
        if (inside) {
            pendingTaps_.push_back({ px, py, false });
            if (onTap) onTap();
        }
        return true;
    }

    return false;
}

} // namespace ui
