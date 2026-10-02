/**
 * @file loading_screen.cpp
 * @brief Интерфейс VoxelRPG: экран загрузки при запуске игры.
 */
#include "loading_screen.h"
#include "ui_context.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace ui {

using config::StrKey;

namespace {

/// Цена этапов — по замеру запуска на хосте (2 октября 2026, мс):
/// устройство и интерфейс 130, мир 350, конвейеры с снимком мира 310,
/// банк звуков 230 (в фоне), окрестности — сколько чанков догенерится.
/// На телефоне всё медленнее в разы, но в тех же долях; сохранение —
/// по размеру мира, здесь оценка.
constexpr f32 WEIGHT[BOOT_STAGE_COUNT] = { 13.f, 35.f, 32.f, 23.f, 12.f, 30.f };

constexpr StrKey STAGE_NAME[BOOT_STAGE_COUNT] = {
    StrKey::Boot_Graphics, StrKey::Boot_World, StrKey::Boot_Shaders,
    StrKey::Boot_Sounds, StrKey::Boot_SavedGame, StrKey::Boot_Surroundings,
};

constexpr StrKey TIP[LOADING_TIP_COUNT] = {
    StrKey::Tip_Parry, StrKey::Tip_Momentum, StrKey::Tip_Well, StrKey::Tip_Gold,
    StrKey::Tip_Mining, StrKey::Tip_FirstTools, StrKey::Tip_Wear, StrKey::Tip_Prices,
    StrKey::Tip_Caravans, StrKey::Tip_Routine, StrKey::Tip_Stamina, StrKey::Tip_Lairs,
};

f32 clamp01(f32 v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }

/// Тот же цвет, непрозрачность — долей k от своей.
UiColor faded(UiColor c, f32 k) {
    return withAlpha(c, (u8)((f32)(c & 0xFFu) * clamp01(k) + 0.5f));
}

/// Изометрический куб 2:1. (cx, top) — верхняя вершина ромба верхней
/// грани, s — его полуширина, h — высота боковых граней.
void isoCube(UiContext& ui, f32 cx, f32 top, f32 s, f32 h,
             UiColor up, UiColor left, UiColor right) {
    const f32 mid = top + s * 0.5f;
    const f32 bot = top + s;
    ui.quad(cx, top, cx + s, mid, cx, bot, cx - s, mid, up);
    ui.quad(cx - s, mid, cx, bot, cx, bot + h, cx - s, mid + h, left);
    ui.quad(cx, bot, cx + s, mid, cx + s, mid + h, cx, bot + h, right);
}

/// Отрезок толщиной th — для галочки.
void stroke(UiContext& ui, f32 x0, f32 y0, f32 x1, f32 y1, f32 th, UiColor c) {
    const f32 dx = x1 - x0, dy = y1 - y0;
    const f32 len = std::sqrt(dx * dx + dy * dy);
    if (len <= 0.f) return;
    const f32 nx = -dy / len * th * 0.5f, ny = dx / len * th * 0.5f;
    ui.quad(x0 + nx, y0 + ny, x1 + nx, y1 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny, c);
}

// ------------------------------------------------------------
// Эмблема — временная, до названия и логотипа (AAA-ROADMAP, К3):
// каменный столб из трёх вокселей с огнём наверху — путеводный огонь,
// как фонарь сторожевой башни среза. Своя, а не блок травы со значка
// приложения. После К3 меняется здесь одной функцией.
//
// Огонь дышит, искра поднимается и гаснет — экран живой, даже когда
// этап держит кадр долго: игрок видит, что игра не зависла.
// ------------------------------------------------------------
/// Высота эмблемы в долях s (полуширины камня): три камня по s со
/// щелями, ромб верха, огонь и подъём искры.
constexpr f32 EMBLEM_H_S = 7.0f;
/// Щель между камнями: без неё три вокселя сливаются в один брусок.
constexpr f32 EMBLEM_GAP_S = 0.12f;

void drawEmblem(UiContext& ui, f32 cx, f32 top, f32 s, f32 t, f32 k) {
    const UiColor stoneUp    = faded(theme::TextDisabled, k);
    const UiColor stoneLeft  = faded(theme::Stroke, k);
    const UiColor stoneRight = faded(theme::PanelRaised, k);

    // Столб — снизу вверх, камни через щель.
    const f32 h = s;
    const f32 pitch = h + EMBLEM_GAP_S * s;
    const f32 base = top + EMBLEM_H_S * s - (s + h);   // верхняя вершина нижнего камня
    for (int i = 0; i < 3; ++i)
        isoCube(ui, cx, base - (f32)i * pitch, s, h, stoneUp, stoneLeft, stoneRight);

    // Огонь стоит на середине верхней грани верхнего камня.
    const f32 seat = base - 2.f * pitch + s * 0.5f;
    const f32 fs = s * 0.6f;
    const f32 breath = 1.f + 0.16f * std::sin(t * 7.1f) + 0.07f * std::sin(t * 12.7f + 1.f);
    const f32 fh = fs * 1.15f * breath;
    isoCube(ui, cx, seat - fh - fs * 0.5f, fs, fh,
            faded(theme::AccentPressed, k), faded(theme::Accent, k),
            faded(theme::Accent, k * 0.62f));

    // Искра: поднимается от огня и гаснет, раз в 1,2 с.
    const f32 phase = std::fmod(t, 1.2f) / 1.2f;
    const f32 ss = s * 0.2f;
    const f32 sy = seat - fh - fs - s * 0.2f - phase * s * 1.4f;
    const f32 sa = k * (1.f - phase);
    isoCube(ui, cx + s * 0.18f * std::sin(t * 3.f), sy, ss, ss,
            faded(theme::AccentPressed, sa), faded(theme::Accent, sa),
            faded(theme::Accent, sa * 0.62f));
}

/// Галочка в квадрате b×b с левым верхним углом (x, y).
void drawCheck(UiContext& ui, f32 x, f32 y, f32 b, UiColor c) {
    const f32 th = b * 0.16f;
    stroke(ui, x + b * 0.22f, y + b * 0.52f, x + b * 0.43f, y + b * 0.73f, th, c);
    stroke(ui, x + b * 0.43f, y + b * 0.73f, x + b * 0.80f, y + b * 0.28f, th, c);
}

} // namespace

// ============================================================
// Состояние
// ============================================================

void LoadingScreen::start(bool hasSave, u32 tipSeed) {
    for (u32 i = 0; i < BOOT_STAGE_COUNT; ++i) stages_[i] = Stage{ WEIGHT[i] };
    stages_[(u32)BootStage::SavedGame].used = hasSave;
    active_  = true;
    time_    = 0.f;
    shown_   = 0.f;
    fadeAt_  = -1.f;
    tipSeed_ = tipSeed;
}

void LoadingScreen::setProgress(BootStage s, f32 p) {
    Stage& st = stages_[(u32)s];
    if (st.doneAt >= 0.f) return;
    p = clamp01(p);
    if (p > st.progress) st.progress = p;
}

void LoadingScreen::finish(BootStage s) {
    Stage& st = stages_[(u32)s];
    if (st.doneAt >= 0.f) return;
    st.progress = 1.f;
    st.doneAt = time_;
}

BootStage LoadingScreen::current() const {
    for (u32 i = 0; i < BOOT_STAGE_COUNT; ++i)
        if (stages_[i].used && stages_[i].doneAt < 0.f) return (BootStage)i;
    return BootStage::Count;
}

f32 LoadingScreen::progress() const {
    f32 all = 0.f, done = 0.f;
    for (const Stage& st : stages_) {
        if (!st.used) continue;
        all  += st.weight;
        done += st.weight * st.progress;
    }
    return all > 0.f ? clamp01(done / all) : 1.f;
}

void LoadingScreen::beginFade() {
    if (fadeAt_ < 0.f) fadeAt_ = time_;
}

f32 LoadingScreen::cover() const {
    if (!active_) return 0.f;
    if (fadeAt_ < 0.f) return 1.f;
    return 1.f - clamp01((time_ - fadeAt_) / theme::ANIM_MAX_S);
}

void LoadingScreen::tick(f32 dt) {
    if (!active_) return;
    if (dt < 0.f) dt = 0.f;
    time_ += dt;
    // Полоса догоняет сделанное за ANIM_BAR_S, а назад не ходит.
    const f32 target = progress();
    if (shown_ < target) {
        shown_ += (target - shown_) * clamp01(dt / theme::ANIM_BAR_S);
        if (target - shown_ < 0.002f) shown_ = target;
    }
    if (fadeAt_ >= 0.f && cover() <= 0.f) active_ = false;
}

f32 LoadingScreen::doneAge(BootStage s) const {
    const f32 at = stages_[(u32)s].doneAt;
    return at < 0.f ? -1.f : time_ - at;
}

u32 LoadingScreen::tip() const {
    return (tipSeed_ + (u32)(time_ / LOADING_TIP_S)) % LOADING_TIP_COUNT;
}

f32 LoadingScreen::tipAlpha() const {
    const f32 phase = std::fmod(time_, LOADING_TIP_S);
    return clamp01(std::fmin(phase, LOADING_TIP_S - phase) / theme::ANIM_MAX_S);
}

StrKey LoadingScreen::stageName(BootStage s) {
    return (u32)s < BOOT_STAGE_COUNT ? STAGE_NAME[(u32)s] : StrKey::None;
}

StrKey LoadingScreen::tipText(u32 i) {
    return TIP[i % LOADING_TIP_COUNT];
}

// ============================================================
// Отрисовка
// ============================================================

void drawLoadingScreen(UiContext& ui, const theme::Metrics& m, f32 W, f32 H,
                       const LoadingScreen& s) {
    const f32 k = s.cover();
    if (k <= 0.f) return;
    const f32 t = s.time();
    auto dp = [&](f32 v) { return m.dp(v); };

    // Фон — на весь экран и непрозрачный: под ним либо ничего (кадр без
    // мира не очищается), либо меню, которое ещё не готово.
    ui.rect(0.f, 0.f, W, H, faded(theme::Ink, k));

    // ---- Холмы: вырастают по столбцу вместе с полосой ----
    //
    // Не украшение ради украшения: это та же полоса, сказанная миром, —
    // столбцы встают слева направо по мере загрузки.
    const f32 col = dp(10.f);
    const f32 hillsH = dp(44.f);
    const u32 n = (u32)std::ceil(W / col);
    const f32 step = dp(4.f);
    for (u32 i = 0; i < n; ++i) {
        const f32 x = (f32)i;
        const f32 wave = 0.55f * std::sin(x * 0.21f + 1.3f) +
                         0.30f * std::sin(x * 0.53f + 0.4f) +
                         0.15f * std::sin(x * 1.37f);
        f32 h = dp(12.f) + (hillsH - dp(12.f)) * (0.5f + 0.5f * wave);
        h = std::round(h / step) * step;
        const f32 grow = clamp01(s.shown() * (f32)n - x);
        if (grow <= 0.f) break;
        const f32 hh = h * grow;
        // Полпикселя внахлёст — чтобы между столбцами не светились
        // щели; последний — по край экрана.
        const f32 cwid = std::fmin(col + 0.5f, W - x * col);
        ui.rect(x * col, H - hh, cwid, hh, faded(theme::Panel, k));
        ui.rect(x * col, H - hh, cwid, std::fmin(step, hh), faded(theme::Stroke, k));
    }

    // ---- Колонка по центру ----
    const f32 cw = std::fmin(W - dp(48.f), dp(440.f));
    const f32 cx = W * 0.5f;
    const f32 left = cx - cw * 0.5f;

    const f32 es = dp(15.f);                       // полуширина камня
    const f32 emblemH = EMBLEM_H_S * es;
    const f32 titleH = ui.textHeight(theme::TEXT_DISPLAY);
    const f32 labelH = ui.textHeight(theme::TEXT_LABEL);
    const f32 capH = ui.textHeight(theme::TEXT_CAPTION);
    const f32 barH = dp(theme::SPACE_S_DP);
    const f32 box = dp(10.f);
    const f32 rowH = std::fmax(box, capH);

    // Этапы — строкой, а не столбцом: экран телефона лежит, высоты мало.
    // Не влезли в ширину колонки — в две строки поровну.
    struct Item { BootStage st; f32 w; };
    std::vector<Item> items;
    f32 rowW = 0.f;
    const f32 itemGap = dp(16.f), boxGap = dp(6.f);
    for (u32 i = 0; i < BOOT_STAGE_COUNT; ++i) {
        const BootStage st = (BootStage)i;
        if (!s.used(st)) continue;
        const f32 w = box + boxGap +
                      ui.textWidth(config::T(LoadingScreen::stageName(st)), theme::TEXT_CAPTION);
        rowW += (items.empty() ? 0.f : itemGap) + w;
        items.push_back({ st, w });
    }
    const u32 rows = rowW > cw ? 2u : 1u;
    const f32 chipsH = rows * rowH + (rows - 1) * dp(theme::SPACE_S_DP);

    const f32 g1 = dp(theme::SPACE_M_DP), g2 = dp(theme::SPACE_XL_DP);
    const f32 g3 = dp(theme::SPACE_S_DP), g4 = dp(theme::SPACE_L_DP);
    const f32 blockH = emblemH + g1 + titleH + g2 + labelH + g3 + barH + g4 + chipsH;

    // Совет — над холмами; колонка — по центру того, что осталось.
    const f32 tipLines = 2.f;
    const f32 tipH = capH + dp(theme::SPACE_XS_DP) + tipLines * ui.lineStep(theme::TEXT_LABEL);
    const f32 tipTop = H - hillsH - dp(theme::SPACE_L_DP) - tipH;
    f32 y = std::fmax(dp(theme::SPACE_L_DP), (tipTop - blockH) * 0.45f);

    drawEmblem(ui, cx, y, es, t, k);
    y += emblemH + g1;

    const std::string title = config::T(StrKey::Menu_GameTitle);
    ui.text(title, cx - ui.textWidth(title, theme::TEXT_DISPLAY) * 0.5f, y,
            theme::TEXT_DISPLAY, faded(theme::TextPrimary, k));
    y += titleH + g2;

    // ---- Строка состояния и полоса ----
    const f32 shown = s.shown();
    const BootStage cur = s.current();
    if (cur != BootStage::Count)
        ui.text(config::T(LoadingScreen::stageName(cur)), left, y, theme::TEXT_LABEL,
                faded(theme::TextSecondary, k));
    char pct[8];
    std::snprintf(pct, sizeof(pct), "%d%%", (int)(shown * 100.f + 0.5f));
    ui.text(pct, left + cw - ui.textWidth(pct, theme::TEXT_LABEL), y, theme::TEXT_LABEL,
            faded(theme::TextPrimary, k));
    y += labelH + g3;

    // Ложе своего тона, заливка — акцент, деления Ink по границам этапов
    // (дизайн-система, «Полоса прогресса»).
    ui.rect(left, y, cw, barH, faded(theme::Panel, k));
    if (shown > 0.f) ui.rect(left, y, cw * shown, barH, faded(theme::Accent, k));
    {
        f32 all = 0.f;
        for (u32 i = 0; i < BOOT_STAGE_COUNT; ++i)
            if (s.used((BootStage)i)) all += WEIGHT[i];
        f32 acc = 0.f;
        const f32 tick = dp(theme::STROKE_DP);
        for (u32 i = 0; i + 1 < BOOT_STAGE_COUNT && all > 0.f; ++i) {
            if (!s.used((BootStage)i)) continue;
            acc += WEIGHT[i];
            if (acc >= all) break;
            ui.rect(left + cw * (acc / all) - tick * 0.5f, y, tick, barH, faded(theme::Ink, k));
        }
    }
    y += barH + g4;

    // ---- Этапы ----
    const u32 perRow = rows == 1 ? (u32)items.size() : (u32)(items.size() + 1) / 2;
    for (u32 r = 0; r < rows; ++r) {
        const u32 from = r * perRow;
        const u32 to = std::min((u32)items.size(), from + perRow);
        f32 w = 0.f;
        for (u32 i = from; i < to; ++i) w += (i > from ? itemGap : 0.f) + items[i].w;
        f32 x = cx - w * 0.5f;
        const f32 ry = y + r * (rowH + dp(theme::SPACE_S_DP));
        for (u32 i = from; i < to; ++i) {
            const BootStage st = items[i].st;
            const f32 by = ry + (rowH - box) * 0.5f;
            const f32 age = s.doneAge(st);
            UiColor label = faded(theme::TextDisabled, k);
            if (age >= 0.f) {
                // Готово: заливка «успеха» с галочкой, появляется за
                // ANIM_TOAST_IN_S из уменьшенной.
                const f32 pop = 0.6f + 0.4f * clamp01(age / theme::ANIM_TOAST_IN_S);
                const f32 b = box * pop, o = (box - b) * 0.5f;
                ui.rect(x + o, by + o, b, b, faded(theme::Success, k));
                drawCheck(ui, x + o, by + o, b, faded(theme::Ink, k));
                label = faded(theme::TextSecondary, k);
            } else if (st == cur) {
                // Идёт сейчас: рамка акцента и заливка, которая дышит.
                const f32 pulse = 0.30f + 0.35f * (0.5f + 0.5f * std::sin(t * 4.f));
                ui.rect(x, by, box, box, faded(theme::Accent, k * pulse));
                ui.rectOutline(x, by, box, box, dp(theme::STROKE_DP), faded(theme::Accent, k));
                label = faded(theme::TextPrimary, k);
            } else {
                ui.rectOutline(x, by, box, box, dp(theme::STROKE_DP), faded(theme::Stroke, k));
            }
            ui.text(config::T(LoadingScreen::stageName(st)), x + box + boxGap,
                    ry + (rowH - capH) * 0.5f, theme::TEXT_CAPTION, label);
            x += items[i].w + itemGap;
        }
    }

    // ---- Совет ----
    const f32 ta = k * s.tipAlpha();
    if (ta > 0.f) {
        f32 ty = tipTop;
        const std::string head = config::T(StrKey::Boot_Tip);
        ui.text(head, cx - ui.textWidth(head, theme::TEXT_CAPTION) * 0.5f, ty,
                theme::TEXT_CAPTION, faded(theme::Accent, ta));
        ty += capH + dp(theme::SPACE_XS_DP);
        const auto lines = ui.wrappedLines(config::T(LoadingScreen::tipText(s.tip())),
                                           cw, theme::TEXT_LABEL);
        for (usize i = 0; i < lines.size() && i < (usize)tipLines; ++i) {
            ui.text(lines[i], cx - ui.textWidth(lines[i], theme::TEXT_LABEL) * 0.5f, ty,
                    theme::TEXT_LABEL, faded(theme::TextSecondary, ta));
            ty += ui.lineStep(theme::TEXT_LABEL);
        }
    }
}

} // namespace ui
