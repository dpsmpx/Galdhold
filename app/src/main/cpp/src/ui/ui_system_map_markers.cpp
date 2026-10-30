/**
 * @file ui_system_map_markers.cpp
 * @brief Интерфейс, UiSystem: свои метки игрока на карте (ROADMAP 3.3.11).
 *
 * Поручение автора 25 октября 2026: игрок нажимает кнопку — на карте
 * выделяются все его метки; меток нет — подсказка «Нажмите в любое место
 * для добавления своей метки»; касание пустого места — новая метка
 * (название и цвет), касание метки — простой редактор (название, цвет,
 * координаты). «Создать» без названия — стандартное «М<номер>» и белый.
 * На миникарте метка — на своём месте, за краем — на ободе в её сторону,
 * как метка севера, чуть меньше её. Ответ автора 27 октября: на карте
 * крупно метки видны всегда, приглушённо, кнопка их выделяет.
 *
 * Метки — в знании участника (map::KnownMap), меняются действием
 * участника (player::ScreenActionKind::AddMarker и др., Р3): экран
 * только говорит, что сделать.
 */
#include "ui_system_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace ui {

namespace {

/// Знак метки на карте крупно — радиус, dp.
constexpr f32 MARKER_BIG_DP = 7.f;
/// На миникарте — доля размера метки севера: «чуть меньше» (поручение).
constexpr f32 MARKER_MINI_OF_NORTH = 0.8f;
/// Вне режима меток — приглушённо (ответ автора 27 октября 2026).
constexpr f32 MARKER_DIM_ALPHA = 0.55f;
/// Редактор не шире, dp.
constexpr f32 MARKER_EDIT_MAX_W_DP = 420.f;

} // namespace

std::string UiSystem::markerDefaultName(u32 number) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), cfg::tr("M%u"), (unsigned)number);
    return buf;
}

std::string UiSystem::markerTitle(const map::Marker& m) {
    return m.name.empty() ? markerDefaultName(m.number) : m.name;
}

std::vector<UiSystem::PlayerMarkView> UiSystem::playerMarks(bool big) const {
    return big ? bigMapPlayerMarks_ : minimapPlayerMarks_;
}

Rect UiSystem::mapMarkersButton() const {
    const Rect a = mapScreenArea();
    const f32 h = layout_.dp(theme::TOUCH_REGULAR_DP), g = layout_.dp(theme::SPACE_S_DP);
    const f32 w = std::max(h * 2.f, ui_.textWidth(T(StrKey::Map_Markers), theme::TEXT_BODY) +
                                        layout_.dp(theme::SPACE_M_DP) * 2.f);
    return { a.x + g, a.y + a.h - g - h, w, h };
}

i64 UiSystem::playerMarkAt(f32 x, f32 y) const {
    i64 best = -1;
    f32 bestD = 0.f;
    for (const PlayerMarkView& m : bigMapPlayerMarks_) {
        const f32 reach = std::max(m.r, layout_.dp(theme::TOUCH_MIN_DP) * 0.5f);
        const f32 d = glm::length(glm::vec2(x - m.x, y - m.y));
        if (d > reach || (best >= 0 && d >= bestD)) continue;
        best = m.number;
        bestD = d;
    }
    return best;
}

void UiSystem::openMarkerCreate(glm::ivec2 at) {
    markerEdit_ = MarkerEditor{};
    markerEdit_.on = true;
    markerEdit_.create = true;
    markerEdit_.at = at;
    // Номер — тот, что метка получит: подсказка поля — её стандартное имя.
    if (auto* reg = actor_ ? actor_->registryHandle() : nullptr)
        if (const auto* km = reg->get<map::KnownMap>(actor_->entity())) markerEdit_.number = km->nextMarker;
    markerEdit_.keyboard = pressSource_ == PressSource::Touch || pressSource_ == PressSource::Pad;
    audio::events().uiClick();
}

void UiSystem::openMarkerEdit(const map::Marker& m) {
    markerEdit_ = MarkerEditor{};
    markerEdit_.on = true;
    markerEdit_.create = false;
    markerEdit_.number = m.number;
    markerEdit_.at = m.at;
    markerEdit_.color = m.color;
    markerEdit_.name.setText(m.name.c_str());
    audio::events().uiClick();
}

void UiSystem::markerEditorConfirm() {
    if (!markerEdit_.on) return;
    player::ScreenAction a;
    a.kind = markerEdit_.create ? player::ScreenActionKind::AddMarker : player::ScreenActionKind::EditMarker;
    a.marker = markerEdit_.number;
    a.at = markerEdit_.at;
    a.text = markerEdit_.name.text();
    a.color = markerEdit_.color;
    markerEditorClose();
    act(a);
}

void UiSystem::markerEditorRemove() {
    if (!markerEdit_.on || markerEdit_.create) return;
    player::ScreenAction a;
    a.kind = player::ScreenActionKind::RemoveMarker;
    a.marker = markerEdit_.number;
    markerEditorClose();
    act(a);
}

void UiSystem::drawPlayerMarker(f32 x, f32 y, f32 r, UiColor c) {
    // Кружок своего цвета в тёмной кайме: на снегу и на траве читается
    // одинаково, а от крестика места отличается формой.
    const u8 alpha = (u8)(c & 0xFFu);
    ui_.circle(x, y, r + layout_.dp(1.5f), withAlpha(theme::Ink, alpha), 20);
    ui_.circle(x, y, r, c, 20);
    ui_.circle(x, y, std::max(layout_.dp(1.f), r * 0.32f), withAlpha(theme::Ink, (u8)(alpha * 4 / 5)), 12);
}

void UiSystem::drawBigMapPlayerMarks(const map::KnownMap* km, const MapView& v, const Rect& a) {
    bigMapPlayerMarks_.clear();
    mapMarkersHint_ = false;
    if (km)
        for (const map::Marker& m : km->markers) {
            const glm::vec2 at = v.toScreen((f32)m.at.x + 0.5f, (f32)m.at.y + 0.5f);
            const f32 r = layout_.dp(MARKER_BIG_DP);
            if (at.x < a.x - r || at.x > a.x + a.w + r || at.y < a.y - r || at.y > a.y + a.h + r) continue;
            const UiColor base = theme::MarkerPalette[m.color % map::MARKER_COLORS];
            const f32 alpha = mapMarkers_ ? 1.f : MARKER_DIM_ALPHA;
            if (mapMarkers_)
                ui_.ring(at.x, at.y, r + layout_.dp(3.f), r + layout_.dp(5.f), theme::Accent, 24);
            drawPlayerMarker(at.x, at.y, r, withAlpha(base, (u8)std::lround(255.f * alpha)));
            // Название — в режиме меток и у выбранной: вне режима карта не
            // пестрит подписями.
            if (mapMarkers_ || markerPick_ == (i64)m.number) {
                const std::string t = markerTitle(m);
                const f32 ts = theme::TEXT_LABEL;
                const f32 tx = at.x + r + layout_.dp(theme::SPACE_XS_DP);
                const f32 ty = at.y - ui_.textHeight(ts) * 0.5f;
                const f32 pad = layout_.dp(2.f);
                ui_.rect(tx - pad, ty - pad, ui_.textWidth(t, ts) + pad * 2.f, ui_.textHeight(ts) + pad * 2.f,
                         withAlpha(theme::Ink, 200));
                ui_.text(t, tx, ty, ts, theme::TextPrimary);
            }
            bigMapPlayerMarks_.push_back({ m.number, at.x, at.y, r, false });
        }
    // Меток нет — подсказка, как поставить первую (поручение автора).
    if (mapMarkers_ && (!km || km->markers.empty()) && !markerEdit_.on) {
        const char* hint = T(StrKey::Map_MarkersHint);
        const f32 ts = ui_.fitScale(hint, a.w - layout_.dp(theme::SPACE_M_DP) * 2.f, theme::TEXT_BODY);
        const f32 tw = ui_.textWidth(hint, ts), th = ui_.textHeight(ts);
        const f32 pad = layout_.dp(theme::SPACE_S_DP);
        const f32 x = a.x + (a.w - tw) * 0.5f;
        const f32 y = a.y + layout_.dp(theme::TOUCH_REGULAR_DP) + pad;
        ui_.cutRect(x - pad, y - pad, tw + pad * 2.f, th + pad * 2.f, layout_.dp(theme::CHAMFER_CELL_DP),
                    withAlpha(theme::Ink, 225));
        ui_.text(hint, x, y, ts, theme::TextPrimary);
        mapMarkersHint_ = true;
    }
}

void UiSystem::drawMinimapPlayerMarks(const map::KnownMap* km, const MapView& v, f32 cx, f32 cy,
                                      f32 edge, f32 rimR, f32 northR) {
    minimapPlayerMarks_.clear();
    if (!km) return;
    const f32 size = northR * MARKER_MINI_OF_NORTH;
    // Своё место — пока знак целиком внутри круга.
    const f32 inner = edge - size;
    for (const map::Marker& m : km->markers) {
        glm::vec2 d = glm::vec2((f32)m.at.x + 0.5f, (f32)m.at.y + 0.5f) - v.origin;
        const f32 dist = glm::length(d) * v.scale;
        glm::vec2 at = v.toScreen(v.origin.x + d.x, v.origin.y + d.y);
        bool rim = false;
        if (dist > inner) {
            // За краем — на ободе в её сторону, как север.
            const glm::vec2 dir = (at - glm::vec2(cx, cy)) / std::max(dist, 0.001f);
            at = glm::vec2(cx, cy) + dir * rimR;
            rim = true;
        }
        drawPlayerMarker(at.x, at.y, size, hudTint(theme::MarkerPalette[m.color % map::MARKER_COLORS]));
        minimapPlayerMarks_.push_back({ m.number, at.x, at.y, size, rim });
    }
}

UiSystem::MarkerEditLayout UiSystem::markerEditLayout() const {
    MarkerEditLayout L;
    const Rect a = mapScreenArea();
    const f32 g = layout_.dp(theme::SPACE_S_DP), pad = layout_.dp(theme::SPACE_M_DP);
    const f32 btn = layout_.dp(theme::TOUCH_REGULAR_DP), dot = layout_.dp(theme::TOUCH_MIN_DP);
    const f32 w = std::min(a.w - g * 2.f, layout_.dp(MARKER_EDIT_MAX_W_DP));
    const f32 x = a.x + (a.w - w) * 0.5f;
    const f32 titleH = ui_.lineStep(theme::TEXT_BODY);
    L.keyboardShown = markerEdit_.keyboard;
    if (L.keyboardShown) {
        // С клавиатурой — только поле и «готово» сверху, клавиатура под
        // ними: на телефоне лёжа иначе не помещается.
        L.panel = { x, a.y + g, w, pad * 2.f + btn };
        L.name = { x + pad, L.panel.y + pad, w - pad * 3.f - btn * 2.f, btn };
        L.ok = { L.name.x + L.name.w + pad, L.name.y, btn * 2.f, btn };
        L.keyboard = { a.x + g, L.panel.y + L.panel.h + g, a.w - g * 2.f,
                       a.y + a.h - (L.panel.y + L.panel.h + g) - g };
        return L;
    }
    const f32 colorsW = (f32)map::MARKER_COLORS * dot;
    const f32 h = pad + titleH + g + btn + g + dot + g + ui_.lineStep(theme::TEXT_LABEL) + g + btn + pad;
    L.panel = { x, a.y + std::max(g, (a.h - h) * 0.5f), w, h };
    f32 y = L.panel.y + pad + titleH + g;
    L.name = { x + pad, y, w - pad * 2.f, btn };
    y += btn + g;
    const f32 step = std::min(dot, (w - pad * 2.f) / (f32)map::MARKER_COLORS);
    const f32 cx0 = x + (w - std::min(colorsW, step * (f32)map::MARKER_COLORS)) * 0.5f;
    for (u32 i = 0; i < map::MARKER_COLORS; ++i) L.colors[i] = { cx0 + step * (f32)i, y, step, dot };
    y += dot + g + ui_.lineStep(theme::TEXT_LABEL) + g;
    // Кнопки: «Создать»/«Сохранить», у правки — «Удалить», «Отмена».
    const u32 n = markerEdit_.create ? 2u : 3u;
    const f32 bw = (w - pad * 2.f - g * (f32)(n - 1)) / (f32)n;
    L.ok = { x + pad, y, bw, btn };
    if (!markerEdit_.create) L.remove = { x + pad + (bw + g), y, bw, btn };
    L.cancel = { x + pad + (bw + g) * (f32)(n - 1), y, bw, btn };
    return L;
}

void UiSystem::drawMarkerEditor() {
    if (!markerEdit_.on) return;
    const MarkerEditLayout L = markerEditLayout();
    const f32 pad = layout_.dp(theme::SPACE_M_DP);
    // Под редактором карта не нажимается: касание мимо панели — мимо
    // всего. Крышка, а не пустая область: под ней и фокус геймпада не
    // находит ни карты, ни «Меток», ни приближения (UiContext::focusable).
    {
        const Rect a = mapScreenArea();
        ui_.rect(a.x, a.y, a.w, a.h, withAlpha(theme::Ink, 120));
        ui_.pushCover(a);
    }
    ui_.cutRect(L.panel.x, L.panel.y, L.panel.w, L.panel.h, layout_.dp(theme::CHAMFER_PANEL_DP),
                withAlpha(theme::Panel, theme::ALPHA_PANEL));
    ui_.cutRectOutline(L.panel.x, L.panel.y, L.panel.w, L.panel.h, layout_.dp(theme::CHAMFER_PANEL_DP),
                       layout_.dp(theme::STROKE_DP), theme::MarkerPalette[markerEdit_.color]);
    const std::string def = markerDefaultName(markerEdit_.number);

    // ---- Поле названия: пусто — серым стандартное имя ----
    {
        const Rect r = L.name;
        ui_.pushInteractiveRect(r, [this]() {
            // Клавиатура игры — пальцу и геймпаду; мышью и клавиатурой
            // компьютера печатают клавишами (как имя мира).
            if (pressSource_ == PressSource::Touch || pressSource_ == PressSource::Pad)
                markerEdit_.keyboard = true;
        });
        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), theme::Panel);
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
                           layout_.dp(theme::STROKE_SELECTED_DP), theme::Accent);
        const f32 ty = r.y + (r.h - ui_.textHeight(theme::TEXT_BODY)) * 0.5f;
        const f32 caretW = layout_.dp(theme::STROKE_SELECTED_DP), caretGap = layout_.dp(theme::SPACE_XS_DP);
        const f32 tx = r.x + layout_.dp(theme::SPACE_S_DP);
        if (markerEdit_.name.empty())
            ui_.text(def, tx + caretW + caretGap, ty, theme::TEXT_BODY, theme::TextDisabled);
        else
            ui_.text(markerEdit_.name.text(), tx, ty,
                     ui_.fitScale(markerEdit_.name.text(), r.w - layout_.dp(theme::SPACE_M_DP) * 2.f, theme::TEXT_BODY),
                     theme::TextPrimary);
        const f32 caretX = markerEdit_.name.empty() ? tx
                         : tx + std::min(ui_.textWidth(markerEdit_.name.text(), theme::TEXT_BODY),
                                         r.w - layout_.dp(theme::SPACE_M_DP) * 2.f) + caretGap;
        ui_.rect(caretX, ty, caretW, ui_.textHeight(theme::TEXT_BODY), theme::Accent);
    }

    if (L.keyboardShown) {
        drawButton(L.ok, T(markerEdit_.create ? StrKey::Map_MarkerCreate : StrKey::Map_MarkerSave),
                   ButtonTone::Primary, true, [this]() { markerEditorConfirm(); });
        drawKeyboard(L.keyboard);
        return;
    }

    // ---- Заголовок ----
    {
        const std::string title = markerEdit_.create ? std::string(T(StrKey::Map_MarkerNew))
                                                     : markerDefaultName(markerEdit_.number);
        ui_.text(title, L.panel.x + pad, L.panel.y + pad, theme::TEXT_BODY, theme::TextPrimary);
    }

    // ---- Цвет: восемь кружков, выбранный — в рамке ----
    for (u32 i = 0; i < map::MARKER_COLORS; ++i) {
        const Rect r = L.colors[i];
        const int idx = ui_.pushInteractiveRect(r, [this, i]() {
            markerEdit_.color = (u8)i;
            audio::events().uiClick();
        });
        const f32 cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
        const f32 rr = std::min(r.w, r.h) * 0.32f;
        if (i == markerEdit_.color || ui_.isInteractivePressed(idx))
            ui_.ring(cx, cy, rr + layout_.dp(3.f), rr + layout_.dp(5.f), theme::Accent, 24);
        drawPlayerMarker(cx, cy, rr, theme::MarkerPalette[i]);
    }

    // ---- Координаты ----
    {
        char buf[64];
        std::snprintf(buf, sizeof(buf), cfg::tr("X %d, Z %d"), markerEdit_.at.x, markerEdit_.at.y);
        const f32 y = L.colors[0].y + L.colors[0].h + layout_.dp(theme::SPACE_S_DP);
        ui_.text(buf, L.panel.x + pad, y, theme::TEXT_LABEL, theme::TextSecondary);
    }

    // ---- Кнопки ----
    drawButton(L.ok, T(markerEdit_.create ? StrKey::Map_MarkerCreate : StrKey::Map_MarkerSave),
               ButtonTone::Primary, true, [this]() { markerEditorConfirm(); });
    if (!markerEdit_.create)
        drawButton(L.remove, T(StrKey::Map_MarkerDelete), ButtonTone::Normal, true,
                   [this]() { markerEditorRemove(); });
    drawButton(L.cancel, T(StrKey::Cancel), ButtonTone::Normal, true, [this]() {
        audio::events().uiBack();
        markerEditorClose();
    });
}

} // namespace ui
