/**
 * @file ui_system_map.cpp
 * @brief Интерфейс, UiSystem: миникарта и карта крупно (ROADMAP 3.3.9).
 *
 * Карта показывает только то, что участник знает (map::KnownMap):
 * исследованную землю и открытые места. Существ, жителей, предметов и
 * тайников на ней нет — она помогает ориентироваться, а не подсказывает
 * (поручение автора 19 октября 2026).
 *
 * Земля рисуется четырёхугольниками интерфейса, а не текстурой: прежняя
 * миникарта перерисовывала текстуру с ожиданием видеокарты, и кадр
 * проваливался раз в секунду (docs/CHANGELOG.md, «Миникарта убрана»).
 * Ячейки одного цвета в ряду сливаются в один четырёхугольник — их
 * сотни, а не тысячи.
 */
#include "ui_system_internal.h"
#include "../world/features.h"
#include "../npc/npc_def.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace ui {

namespace {

/// Сколько блоков от середины до края миникарты — при любом её размере:
/// крупнее миникарта — крупнее земля, а не дальше обзор.
constexpr f32 MINIMAP_RANGE = 48.f;
/// Карта крупно: сколько блоков от середины до верхнего края — не
/// ближе и не дальше этого; дальше держит и рамка исследованного.
constexpr f32 MAP_RANGE_MIN = 24.f;
constexpr f32 MAP_RANGE_MAX = 1024.f;
/// Отдалённая до упора — рамка исследованного целиком и поле вокруг.
constexpr f32 MAP_FIT_MARGIN = 1.1f;
/// Щелчок колеса — во столько раз ближе или дальше; кнопки «+» и «−» —
/// вдвое.
constexpr f32 MAP_WHEEL_STEP = 1.25f;
/// Стик на карте крупно: доля ширины карты в секунду при полном наклоне
/// и во сколько раз за секунду меняется масштаб.
constexpr f32 MAP_STICK_SPEED = 0.6f;
constexpr f32 MAP_STICK_ZOOM = 2.f;
constexpr f32 MAP_BUTTON_STEP = 2.f;
/// Описание места не шире: дальше строки переносятся.
constexpr f32 MAP_INFO_MAX_W_DP = 240.f;

UiColor colorOf565(u16 c, f32 alpha) {
    const u32 r = ((c >> 11) & 31u) * 255u / 31u;
    const u32 g = ((c >> 5) & 63u) * 255u / 63u;
    const u32 b = (c & 31u) * 255u / 31u;
    return rgba((u8)r, (u8)g, (u8)b, (u8)std::lround(255.f * alpha));
}

UiColor mapMarkColor(map::PlaceCategory c) {
    switch (c) {
        case map::PlaceCategory::Quest:    return theme::MapQuest;
        case map::PlaceCategory::Hostile:  return theme::MapHostile;
        case map::PlaceCategory::Friendly: return theme::MapFriendly;
        case map::PlaceCategory::Landmark:
        case map::PlaceCategory::Count:    break;
    }
    return theme::MapLandmark;
}

bool samePlace(const map::Place& a, const map::Place& b) {
    return a.kind == b.kind && a.at.x == b.at.x && a.at.z == b.at.z;
}

/// Название места на языке игрока.
std::string placeTitle(const map::Place& p) { return cfg::tr(map::placeName(p)); }

/// Подпись: у области — «где-то здесь», у метки — название.
std::string markLabel(const map::Place& p, bool area) {
    if (!area) return placeTitle(p);
    char buf[128];
    std::snprintf(buf, sizeof(buf), cfg::tr("%s (somewhere here)"), placeTitle(p).c_str());
    return buf;
}

/// Откуда известно о месте, которого участник не видел: из задания (по
/// названию), со слов жителя (по имени; имени нет — от местных) или
/// из задания без названия.
std::string knownFrom(u8 how, u16 toldBy, const std::string& questTitle) {
    char buf[160];
    if (!questTitle.empty()) {
        std::snprintf(buf, sizeof(buf), cfg::tr("From the task \"%s\""), questTitle.c_str());
        return buf;
    }
    if (how & map::KNOWN_HEARD) {
        if (toldBy == 0) return cfg::tr("Heard from the locals");
        std::snprintf(buf, sizeof(buf), cfg::tr("Told by: %s"), npc::npcRegistry().name(toldBy));
        return buf;
    }
    return cfg::tr("Known from a task");
}

/// Строки описания: что за место, чем оно для игрока, откуда о нём
/// известно и где оно. Только то, что видно глазами или сказано в
/// задании и жителем: о кладе под руиной — ни слова. У области
/// (видел — нет) расстояние и сторона — до её середины, а не до места:
/// точку описание не выдаёт (решение автора 21 октября 2026).
std::vector<std::string> placeLines(const map::Place& p, u8 how, u16 toldBy, bool quest,
                                    const std::string& questTitle, const glm::vec3& feet) {
    std::vector<std::string> out;
    const bool area = (how & map::KNOWN_SEEN) == 0;
    if (p.kind == map::PlaceKind::Village && !area)
        out.push_back(cfg::tr(world::villageStyleName((world::VillageStyle)p.detail)));
    const map::PlaceCategory cat = quest ? map::PlaceCategory::Quest : map::categoryOf(p.kind);
    switch (cat) {
        case map::PlaceCategory::Quest:    out.push_back(cfg::tr("Quest goal")); break;
        case map::PlaceCategory::Hostile:  out.push_back(cfg::tr("Hostile: expect a fight")); break;
        case map::PlaceCategory::Friendly: out.push_back(cfg::tr("Friendly: people, trade, tasks")); break;
        case map::PlaceCategory::Landmark:
        case map::PlaceCategory::Count:    out.push_back(cfg::tr("Landmark: easy to spot from afar")); break;
    }
    char buf[160];
    out.push_back(area ? knownFrom(how, toldBy, questTitle) : std::string(cfg::tr("You have been here")));
    glm::vec2 to{ (f32)p.at.x + 0.5f, (f32)p.at.z + 0.5f };
    if (area) to = map::areaCenter(p);
    const f32 dx = to.x - feet.x, dz = to.y - feet.z;
    const f32 dist = std::sqrt(dx * dx + dz * dz);
    if (area && dist < (f32)map::AREA_RADIUS) {
        out.push_back(cfg::tr("You are in this area"));
    } else if (!area && dist < 8.f) {
        out.push_back(cfg::tr("You are here"));
    } else {
        // У области — круглее: середина и так не место.
        const i32 step = area ? 10 : 5;
        std::snprintf(buf, sizeof(buf), cfg::tr(area ? "About %d m %s" : "%d m %s"),
                      (int)(std::lround(dist / (f32)step) * step), cfg::tr(map::compassDir(dx, dz)));
        out.push_back(buf);
    }
    if (area) out.push_back(cfg::tr("Come closer to find the exact place"));
    return out;
}

} // namespace

std::vector<UiSystem::MapMarkView> UiSystem::mapMarks(bool big) const {
    std::vector<MapMarkView> out;
    for (const MapMarkHit& m : big ? bigMapMarks_ : minimapMarks_)
        out.push_back({ m.place, m.quest, m.at.x, m.at.y, m.area });
    return out;
}

const UiSystem::MapMarkHit* UiSystem::mapMarkAt(const std::vector<MapMarkHit>& marks,
                                                f32 x, f32 y) const {
    // Метка меньше пальца: берётся ближайшая в пределах половины цели
    // касания, а не та, в чей крестик попали точно. Метка — раньше
    // области: внутри круга области может стоять и знакомое место.
    for (const bool areas : { false, true }) {
        const MapMarkHit* best = nullptr;
        f32 bestD = 0.f;
        for (const MapMarkHit& m : marks) {
            if (m.area != areas) continue;
            const f32 reach = std::max(m.r, layout_.dp(theme::TOUCH_MIN_DP) * 0.5f);
            const f32 d = glm::length(glm::vec2(x, y) - m.at);
            if (d > reach || (best && d >= bestD)) continue;
            best = &m;
            bestD = d;
        }
        if (best) return best;
    }
    return nullptr;
}

void UiSystem::mapTap(bool big, f32 x, f32 y, bool click) {
    // Свои метки (3.3.11): в режиме меток касание метки — её редактор,
    // мимо — новая метка там, куда коснулись; геймпадом — в середине
    // карты, куда её подвёл стик. Вне режима касание метки — её подпись.
    // Геймпад и клавиатура жмут карту кнопкой: цель — её середина, куда
    // её подвёл стик (там — прицел, drawMapScreen).
    if (big && (pressSource_ == PressSource::Pad || pressSource_ == PressSource::Keys)) {
        const Rect a = mapScreenArea();
        x = a.x + a.w * 0.5f;
        y = a.y + a.h * 0.5f;
    }
    if (big) {
        const i64 own = playerMarkAt(x, y);
        if (mapMarkers_) {
            auto* reg = actor_ ? actor_->registryHandle() : nullptr;
            const map::KnownMap* km = reg ? reg->get<map::KnownMap>(actor_->entity()) : nullptr;
            if (const map::Marker* mk = own >= 0 && km ? km->marker((u32)own) : nullptr) {
                openMarkerEdit(*mk);
                return;
            }
            const Rect a = mapScreenArea();
            const glm::vec2 p{ x, y };
            const glm::vec2 w = mapOrigin_ + (p - glm::vec2(a.x + a.w * 0.5f, a.y + a.h * 0.5f)) / mapScale();
            openMarkerCreate({ (i32)std::floor(w.x), (i32)std::floor(w.y) });
            return;
        }
        if (own >= 0) {
            markerPick_ = markerPick_ == own ? -1 : own;
            mapPick_.on = false;
            audio::events().uiClick();
            return;
        }
        markerPick_ = -1;
    }
    const MapMarkHit* m = mapMarkAt(big ? bigMapMarks_ : minimapMarks_, x, y);
    if (m) {
        const bool same = mapPick_.on && mapPick_.big == big && samePlace(mapPick_.place, m->place);
        // Касание — подпись, второе по той же метке — описание; щелчок
        // мыши — сразу описание: подпись мышь уже показала наведением.
        mapPick_.details = click || same;
        mapPick_.on = true;
        mapPick_.big = big;
        mapPick_.place = m->place;
        mapPick_.age = 0.f;
        audio::events().uiClick();
        return;
    }
    mapPick_.on = false;
    // Мимо меток на миникарте — карта крупно (ответ автора 19 октября
    // 2026: на телефоне так, на компьютере — ещё и клавишей M).
    if (!big && screen == Screen::Hud) openScreen(Screen::Map);
}

void UiSystem::drawMapInfo(player::Player& player, const std::vector<MapMarkHit>& marks,
                           bool big, const Rect& bounds) {
    // Наведённая мышью метка — подпись, пока над ней курсор; выбранная —
    // подпись или описание.
    const MapMarkHit* hover = nullptr;
    if (ui_.hovering() && bounds.contains(ui_.hoverX(), ui_.hoverY()))
        hover = mapMarkAt(marks, ui_.hoverX(), ui_.hoverY());
    const MapMarkHit* pick = nullptr;
    if (mapPick_.on && mapPick_.big == big)
        for (const MapMarkHit& m : marks)
            if (samePlace(m.place, mapPick_.place)) { pick = &m; break; }
    const f32 pad = layout_.dp(theme::SPACE_S_DP);
    const f32 sw = (f32)screenW_, sh = (f32)screenH_;
    auto clampToScreen = [&](Rect r) {
        r.x = std::clamp(r.x, layout_.safeLeft(), std::max(layout_.safeLeft(), layout_.safeRight() - r.w));
        r.y = std::clamp(r.y, 0.f, std::max(0.f, sh - r.h));
        return r;
    };

    // Название задания, из которого известно о месте; нет — пусто.
    auto questTitleOf = [&](const map::Place& p) {
        if (auto* reg = player.registryHandle())
            if (const quests::Quest* q = map::questFor(*reg, player.entity(), p))
                return quests::questTitle(*q);
        return std::string();
    };

    // ---- Подпись ----
    // У области — что там и откуда известно, второй строкой (решение
    // автора 21 октября 2026).
    const MapMarkHit* labelOf = (pick && !mapPick_.details) ? pick : hover;
    if (labelOf && !(pick && mapPick_.details && labelOf == pick)) {
        const std::string t = markLabel(labelOf->place, labelOf->area);
        const std::string from = labelOf->area
            ? knownFrom(labelOf->how, labelOf->toldBy, questTitleOf(labelOf->place)) : std::string();
        const f32 ts = theme::TEXT_LABEL, step = ui_.lineStep(ts);
        const f32 w = std::max(ui_.textWidth(t, ts), ui_.textWidth(from, ts)) + pad * 2.f;
        const f32 h = ui_.textHeight(ts) + (from.empty() ? 0.f : step) + pad * 2.f;
        const Rect r = clampToScreen({ labelOf->at.x - w * 0.5f, labelOf->at.y - labelOf->r - h - pad, w, h });
        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), withAlpha(theme::Ink, 235));
        ui_.text(t, r.x + pad, r.y + pad, ts, theme::TextPrimary);
        if (!from.empty()) ui_.text(from, r.x + pad, r.y + pad + step, ts, theme::TextSecondary);
    }

    // ---- Описание ----
    if (!pick || !mapPick_.details) return;
    const glm::vec3 feet = player.controller.state().position;
    // Заголовок — название: что это область, говорит последняя строка, а
    // «(где-то здесь)» мельчило бы заголовок по ширине панели.
    const std::string title = placeTitle(pick->place);
    const std::string questTitle = questTitleOf(pick->place);
    const f32 ts = theme::TEXT_BODY, ls = theme::TEXT_LABEL;
    // Длинная строка переносится по словам, а не мельчает: панель не
    // шире maxW.
    const f32 maxW = layout_.dp(MAP_INFO_MAX_W_DP);
    std::vector<std::string> lines;
    for (const std::string& l : placeLines(pick->place, pick->how, pick->toldBy, pick->quest,
                                           questTitle, feet))
        for (std::string& part : ui_.wrappedLines(l, maxW - pad * 2.f, ls))
            lines.push_back(std::move(part));
    f32 w = ui_.textWidth(title, ts);
    for (const std::string& l : lines) w = std::max(w, ui_.textWidth(l, ls));
    w = std::min(w + pad * 2.f, maxW);
    const f32 h = pad * 2.f + ui_.lineStep(ts) + (f32)lines.size() * ui_.lineStep(ls);
    // У миникарты — рядом с ней, к середине экрана; на карте крупно — у
    // метки.
    Rect r;
    if (!big) {
        const bool rightSide = bounds.x + bounds.w * 0.5f > sw * 0.5f;
        r = { rightSide ? bounds.x - pad - w : bounds.x + bounds.w + pad, bounds.y, w, h };
    } else {
        // У области — у её середины, а не за кругом: крупно круг шире
        // экрана, и описание ушло бы от касания.
        const f32 off = pick->area ? 0.f : pick->r;
        r = { pick->at.x + off + pad, pick->at.y - h * 0.5f, w, h };
        if (r.x + r.w > bounds.x + bounds.w) r.x = pick->at.x - off - pad - w;
        r.y = std::clamp(r.y, bounds.y, std::max(bounds.y, bounds.y + bounds.h - h));
    }
    r = clampToScreen(r);
    const map::PlaceCategory cat = pick->quest ? map::PlaceCategory::Quest
                                               : map::categoryOf(pick->place.kind);
    ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_PANEL_DP), withAlpha(theme::Panel, theme::ALPHA_PANEL));
    ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_PANEL_DP),
                       layout_.dp(theme::STROKE_DP), mapMarkColor(cat));
    f32 y = r.y + pad;
    const f32 tsFit = ui_.fitScale(title, r.w - pad * 2.f, ts);
    ui_.text(title, r.x + pad, y, tsFit, mapMarkColor(cat));
    y += ui_.lineStep(ts);
    for (const std::string& l : lines) {
        ui_.text(l, r.x + pad, y, ls, theme::TextSecondary);
        y += ui_.lineStep(ls);
    }
}

void UiSystem::drawMapTerrain(const map::KnownMap& km, const MapView& v,
                              f32 rangeX, f32 rangeZ, bool circle, f32 alpha) {
    const i32 C = map::CELL;
    // Мелко — берётся каждая k-я ячейка (шаг — не меньше двух точек
    // экрана): карта крупно на ±1024 блоках иначе спрашивала бы
    // полмиллиона ячеек за кадр, а различить их всё равно нельзя.
    i32 k = 1;
    while (k < 16 && v.scale * (f32)(C * k) < 2.f) k *= 2;
    auto floorTo = [k](i32 c) { return c >= 0 ? c / k * k : -((-c + k - 1) / k) * k; };
    auto sample = [&](i32 cx, i32 cz) { return km.cell(cx + k / 2, cz + k / 2); };
    const f32 R = rangeZ;
    const i32 cz0 = floorTo(map::cellOf((i32)std::floor(v.origin.y - R)));
    const i32 cz1 = map::cellOf((i32)std::floor(v.origin.y + R));
    for (i32 cz = cz0; cz <= cz1; cz += k) {
        f32 z0 = (f32)(cz * C), z1 = z0 + (f32)(C * k);
        // Полуширина ряда: у круга — хорда по дальнему от середины краю
        // ряда (тогда ряд целиком в круге, и уголки ячеек не торчат за
        // обод), у прямоугольника — вся.
        f32 half = rangeX;
        if (circle) {
            const f32 zf = std::max(std::fabs(z0 - v.origin.y), std::fabs(z1 - v.origin.y));
            if (zf >= R) continue;
            half = std::sqrt(R * R - zf * zf);
        } else {
            z0 = std::max(z0, v.origin.y - R);
            z1 = std::min(z1, v.origin.y + R);
            if (z1 <= z0) continue;
        }
        const f32 xa = v.origin.x - half, xb = v.origin.x + half;
        const i32 cx0 = floorTo(map::cellOf((i32)std::floor(xa)));
        const i32 cx1 = map::cellOf((i32)std::floor(xb));
        auto flush = [&](i32 from, i32 to, u16 color) {
            if (!color) return;
            const f32 x0 = std::max((f32)(from * C), xa);
            const f32 x1 = std::min((f32)((to + k) * C), xb);
            if (x1 <= x0) return;
            const glm::vec2 a = v.toScreen(x0, z0), b = v.toScreen(x1, z0);
            const glm::vec2 c = v.toScreen(x1, z1), d = v.toScreen(x0, z1);
            ui_.quad(a.x, a.y, b.x, b.y, c.x, c.y, d.x, d.y, colorOf565(color, alpha));
        };
        i32 start = cx0;
        u16 run = sample(cx0, cz);
        i32 cx = cx0 + k;
        for (; cx <= cx1; cx += k) {
            const u16 c = sample(cx, cz);
            if (c == run) continue;
            flush(start, cx - k, run);
            start = cx;
            run = c;
        }
        flush(start, cx - k, run);
    }
}

void UiSystem::drawMapMark(f32 x, f32 y, f32 s, map::PlaceCategory cat) {
    // Под каждой фигурой — такая же, темнее и шире: светлая метка
    // читается и на снегу, и на траве. Фигура — по категории, не только
    // цвет: в сером и при неразличении цветов вид места виден (UXF-005).
    const UiColor c = mapMarkColor(cat);
    const f32 rim = layout_.dp(2.f);
    switch (cat) {
        case map::PlaceCategory::Hostile: {
            // Перекрестие — двумя косыми полосами.
            auto bars = [&](f32 h, f32 t, UiColor col) {
                const f32 k = t * 0.7071f;
                ui_.quad(x - h - k, y - h + k, x - h + k, y - h - k,
                         x + h + k, y + h - k, x + h - k, y + h + k, col);
                ui_.quad(x + h - k, y - h - k, x + h + k, y - h + k,
                         x - h + k, y + h + k, x - h - k, y + h - k, col);
            };
            const f32 t = std::max(layout_.dp(1.5f), s * 0.42f);
            bars(s + t * 0.45f, t + rim, hudTint(theme::Ink));
            bars(s, t, hudTint(c));
            break;
        }
        case map::PlaceCategory::Quest: {
            // Ромб — крупнее прочих: к нему и идут.
            auto diamond = [&](f32 h, UiColor col) { ui_.quad(x, y - h, x + h, y, x, y + h, x - h, y, col); };
            const f32 h = s * 1.3f;
            diamond(h + rim * 1.4f, hudTint(theme::Ink));
            diamond(h, hudTint(c));
            break;
        }
        case map::PlaceCategory::Friendly: {
            const f32 h = s * 0.85f;
            ui_.rect(x - h - rim, y - h - rim, (h + rim) * 2.f, (h + rim) * 2.f, hudTint(theme::Ink));
            ui_.rect(x - h, y - h, h * 2.f, h * 2.f, hudTint(c));
            break;
        }
        case map::PlaceCategory::Landmark:
        case map::PlaceCategory::Count: {
            // Треугольник вершиной вверх: середина фигуры — на месте.
            auto tri = [&](f32 h, UiColor col) {
                ui_.quad(x, y - h * 1.1f, x + h, y + h * 0.75f, x - h, y + h * 0.75f, x - h, y + h * 0.75f, col);
            };
            tri(s * 1.1f + rim * 1.6f, hudTint(theme::Ink));
            tri(s * 1.1f, hudTint(c));
            break;
        }
    }
}

void UiSystem::drawMapArea(f32 x, f32 y, f32 r, UiColor c, bool fill, glm::vec2 clipC, f32 clipR) {
    if (fill) ui_.circle(x, y, r, withAlpha(c, 46), 48);
    // Контур — отрезками: у миникарты обрезки нет, и отрезок вне её
    // круга просто не рисуется.
    constexpr i32 N = 64;
    const f32 t = std::max(layout_.dp(1.5f), layout_.dp(theme::STROKE_DP));
    const UiColor line = withAlpha(c, 210);
    for (i32 i = 0; i < N; ++i) {
        const f32 a0 = 6.2831853f * (f32)i / (f32)N, a1 = 6.2831853f * (f32)(i + 1) / (f32)N;
        const glm::vec2 o0{ x + std::cos(a0) * r, y + std::sin(a0) * r };
        const glm::vec2 o1{ x + std::cos(a1) * r, y + std::sin(a1) * r };
        if (clipR > 0.f && (glm::length(o0 - clipC) > clipR || glm::length(o1 - clipC) > clipR)) continue;
        const glm::vec2 i0{ x + std::cos(a0) * (r - t), y + std::sin(a0) * (r - t) };
        const glm::vec2 i1{ x + std::cos(a1) * (r - t), y + std::sin(a1) * (r - t) };
        ui_.quad(o0.x, o0.y, o1.x, o1.y, i1.x, i1.y, i0.x, i0.y, line);
    }
}

void UiSystem::drawMinimap(player::Player& player) {
    minimapMarks_.clear();
    auto* reg = player.registryHandle();
    if (!reg) return;
    const map::KnownMap* km = reg->get<map::KnownMap>(player.entity());

    const Rect r = layout_.minimap();
    const f32 rad = r.w * 0.5f;
    const f32 cx = r.x + rad, cy = r.y + rad;

    // ---- Куда смотрит игрок ----
    //
    // Миникарта поворачивается за взглядом (ответ автора 19 октября
    // 2026): вперёд — всегда вверх. Взгляд прямо вниз направления не
    // даёт — держится прежнее.
    {
        const glm::vec3 look = player.lookDir();
        const glm::vec2 f{ look.x, look.z };
        const f32 len = glm::length(f);
        if (len > 0.05f) mapHeading_ = f / len;
    }
    MapView v;
    const glm::vec3 feet = player.controller.state().position;
    v.origin = { feet.x, feet.z };
    v.center = { cx, cy };
    v.scale = rad / MINIMAP_RANGE;
    v.fw = mapHeading_;
    v.right = { -mapHeading_.y, mapHeading_.x };

    // ---- Подложка, земля, обод ----
    ui_.circle(cx, cy, rad, hudTint(withAlpha(theme::Ink, 215)), 48);
    if (km) drawMapTerrain(*km, v, MINIMAP_RANGE, MINIMAP_RANGE, true, 1.f);
    // Обод — в ячейку шириной: ступеньки рядов по краю круга уходят под
    // него.
    const f32 rim = std::max(layout_.dp(3.f), v.scale * (f32)map::CELL);
    ui_.ring(cx, cy, rad - rim, rad, hudTint(theme::Panel), 48);
    ui_.ring(cx, cy, rad - layout_.dp(theme::STROKE_DP), rad, hudTint(theme::Stroke), 48);

    // ---- Метки ----
    //
    // Открытые места в круге; цель задания — и дальше, на ободе: в её
    // сторону и идут.
    const f32 ms = std::max(layout_.dp(4.f), rad * 0.075f);
    if (km) {
        for (const map::KnownPlace& k : km->places) {
            const bool quest = map::isQuestTarget(*reg, player.entity(), k.place);
            const map::PlaceCategory cat = quest ? map::PlaceCategory::Quest
                                                 : map::categoryOf(k.place.kind);
            const bool area = k.areaOnly();
            // Область — от своей середины, а не от места (3.3.9, шаг 10).
            const glm::vec2 c = area ? map::areaCenter(k.place)
                                     : glm::vec2((f32)k.place.at.x + 0.5f, (f32)k.place.at.z + 0.5f);
            glm::vec2 d = c - v.origin;
            const f32 dist = glm::length(d);
            const f32 inner = MINIMAP_RANGE - (rim + ms) / v.scale;
            if (area) {
                // Круг области шире миникарты: на ней — только контур, что
                // попал в круг; касание его не ловит (стоишь внутри — и
                // каждое касание миникарты брало бы его), выбирают его на
                // карте крупно. Не видно контура, потому что область
                // далеко, — у цели задания знак у обода, в её сторону;
                // стоишь глубоко в ней — знака нет: цель здесь, а не за
                // краем.
                const glm::vec2 at = v.toScreen(c.x, c.y);
                const f32 ar = (f32)map::AREA_RADIUS * v.scale;
                const f32 dPx = dist * v.scale, inPx = rad - rim;
                // Точки контура — от |dPx − ar| до dPx + ar от середины
                // миникарты: виден, если ближняя — внутри.
                if (std::fabs(dPx - ar) < inPx)
                    drawMapArea(at.x, at.y, ar, hudTint(mapMarkColor(cat)), false, { cx, cy }, inPx);
                else if (quest && dPx > ar) {
                    d *= inner / std::max(dist, 0.001f);
                    const glm::vec2 rimAt = v.toScreen(v.origin.x + d.x, v.origin.y + d.y);
                    drawMapArea(rimAt.x, rimAt.y, ms, hudTint(mapMarkColor(cat)), true);
                    minimapMarks_.push_back({ k.place, k.how, quest, rimAt, ms * 2.f, true, k.toldBy });
                }
                continue;
            }
            if (dist > inner) {
                if (!quest) continue;
                d *= inner / dist;
            }
            const glm::vec2 at = v.toScreen(v.origin.x + d.x, v.origin.y + d.y);
            drawMapMark(at.x, at.y, ms, cat);
            minimapMarks_.push_back({ k.place, k.how, quest, at, ms * 2.f, false, k.toldBy });
        }
    }

    // ---- Свои метки (3.3.11): на своём месте, за краем — на ободе в
    // её сторону, как север, чуть меньше его ----
    {
        const f32 ts = theme::TEXT_LABEL;
        const char* north = T(StrKey::Map_North);
        const f32 northR = std::max(ui_.textWidth(north, ts), ui_.textHeight(ts)) * 0.5f + layout_.dp(2.f);
        drawMinimapPlayerMarks(km, v, cx, cy, rad - rim, rad - northR, northR);
    }

    // Касание и щелчок — только на чистом HUD: под меню миникарту не
    // трогают, а в «Раскладке интерфейса» её тащат.
    // Зона — квадрат вокруг круга, а сама карта — круг: касание в углу
    // квадрата, мимо круга, карту не открывает.
    if (screen == Screen::Hud) {
        ui_.pushInteractiveRect(r, [this, cx, cy, rad]() {
            const f32 dx = ui_.pointerX() - cx, dy = ui_.pointerY() - cy;
            if (dx * dx + dy * dy > rad * rad) return;
            mapTap(false, ui_.pointerX(), ui_.pointerY(), pressSource_ == PressSource::Mouse);
        });
    }

    // ---- Игрок — стрелка в середине, всегда вверх ----
    {
        const f32 a = std::max(layout_.dp(5.f), rad * 0.11f);
        auto arrow = [&](f32 s, UiColor c) {
            ui_.quad(cx, cy - s, cx - s * 0.72f, cy + s * 0.72f,
                     cx, cy + s * 0.32f, cx + s * 0.72f, cy + s * 0.72f, c);
        };
        arrow(a + layout_.dp(2.f), hudTint(theme::Ink));
        arrow(a, hudTint(theme::TextPrimary));
    }

    // ---- Север — буквой на ободе ----
    {
        const glm::vec2 n{ 0.f, -1.f };   // север — к −Z (юг — +Z, slice.h)
        const glm::vec2 dir{ glm::dot(n, v.right), -glm::dot(n, v.fw) };
        const char* north = T(StrKey::Map_North);
        const f32 ts = theme::TEXT_LABEL;
        const f32 tw = ui_.textWidth(north, ts), th = ui_.textHeight(ts);
        const f32 br = std::max(tw, th) * 0.5f + layout_.dp(2.f);
        const glm::vec2 at = glm::vec2(cx, cy) + dir * (rad - br);
        ui_.circle(at.x, at.y, br, hudTint(theme::Ink), 16);
        ui_.text(north, at.x - tw * 0.5f, at.y - th * 0.5f, ts, hudTint(theme::Accent));
    }

    if (screen == Screen::Hud) drawMapInfo(player, minimapMarks_, false, r);
}

// ============================================================
// Карта крупно
// ============================================================

Rect UiSystem::mapScreenArea() const { return layout_.menuArea(); }

Rect UiSystem::mapZoomButton(bool in) const {
    const Rect a = mapScreenArea();
    const f32 s = layout_.dp(theme::TOUCH_REGULAR_DP), g = layout_.dp(theme::SPACE_S_DP);
    return { a.x + a.w - s - g, a.y + a.h - g - s - (in ? s + g : 0.f), s, s };
}

f32 UiSystem::mapRangeNow() const {
    return std::clamp(mapRange_, MAP_RANGE_MIN, std::max(MAP_RANGE_MIN, mapRangeMax_));
}

f32 UiSystem::mapScale() const {
    return mapScreenArea().h * 0.5f / mapRangeNow();
}

void UiSystem::mapZoomAt(f32 k, f32 x, f32 y) {
    if (!mapCamSet_ || !(k > 0.f)) return;
    // Точка мира под (x, y) остаётся под ним: приближают туда, куда
    // смотрят, а не в середину.
    const Rect a = mapScreenArea();
    const glm::vec2 c{ a.x + a.w * 0.5f, a.y + a.h * 0.5f }, p{ x, y };
    const glm::vec2 w = mapOrigin_ + (p - c) / mapScale();
    mapRange_ = std::clamp(mapRangeNow() * k, MAP_RANGE_MIN, std::max(MAP_RANGE_MIN, mapRangeMax_));
    mapOrigin_ = w - (p - c) / mapScale();
}

void UiSystem::mapPan(f32 dx, f32 dy) {
    if (!mapCamSet_) return;
    // Север вверху: вправо по экрану — +X мира, вниз — +Z.
    mapOrigin_ -= glm::vec2(dx, dy) / mapScale();
}

void UiSystem::mapStick(f32 x, f32 y, f32 zoom, f32 dt) {
    if (screen != Screen::Map || dt <= 0.f) return;
    const Rect a = mapScreenArea();
    // Полный наклон — больше половины ширины карты в секунду: через всю
    // за пару секунд, а наклон чуть-чуть — точно к метке.
    const f32 v = a.w * MAP_STICK_SPEED * dt;
    if (x != 0.f || y != 0.f) mapPan(-x * v, y * v);
    if (zoom != 0.f) mapZoomAt(std::pow(MAP_STICK_ZOOM, zoom * dt), a.x + a.w * 0.5f, a.y + a.h * 0.5f);
}

bool UiSystem::mapWheel(f32 dy) {
    if (screen != Screen::Map || !hoverOn_ || !mapScreenArea().contains(hoverX_, hoverY_))
        return false;
    // От себя — ближе (поручение автора 19 октября 2026: «масштабироваться
    // по ролику мыши»).
    mapZoomAt(std::pow(MAP_WHEEL_STEP, -dy), hoverX_, hoverY_);
    return true;
}

bool UiSystem::mapGestureTouch(i32 id, f32 px, f32 py, int phase) {
    MapGesture& g = mapGesture_;
    i32 slot = g.id[0] == id ? 0 : g.id[1] == id ? 1 : -1;
    const glm::vec2 p{ px, py };
    // Открыт редактор метки — карта под ним не ведётся.
    if (markerEdit_.on) return false;
    if (phase == 0) {
        if (slot >= 0) return true;
        // Кнопки масштаба и меток жмут, а не тащат.
        if (!mapScreenArea().contains(px, py) || mapZoomButton(true).contains(px, py) ||
            mapZoomButton(false).contains(px, py) || mapMarkersButton().contains(px, py))
            return false;
        slot = g.id[0] < 0 ? 0 : g.id[1] < 0 ? 1 : -1;
        if (slot < 0) return false;
        g.id[slot] = id;
        g.at[slot] = p;
        if (g.id[1 - slot] >= 0) {
            // Второй палец — щипок: первый уже не нажмёт метку.
            g.moved = true;
            ui_.cancelPress();
        } else {
            g.start = p;
            g.moved = false;
        }
        return true;
    }
    if (slot < 0) return false;
    if (phase == 1) {   // отпустили
        g.id[slot] = -1;
        return true;
    }
    const i32 other = 1 - slot;
    if (g.id[other] >= 0) {
        // Два пальца: середина между ними ведёт карту, расстояние —
        // масштаб (ответ автора 19 октября 2026: ведение и щипок).
        const glm::vec2 q = g.at[other];
        const glm::vec2 m0 = (g.at[slot] + q) * 0.5f, m1 = (p + q) * 0.5f;
        const f32 d0 = glm::length(g.at[slot] - q), d1 = glm::length(p - q);
        mapPan(m1.x - m0.x, m1.y - m0.y);
        if (d0 > 1.f && d1 > 1.f) mapZoomAt(d0 / d1, m1.x, m1.y);
    } else if (!g.moved) {
        // Повели дальше касания — карту тащат, и метка под пальцем при
        // отпускании не нажимается.
        if (glm::length(p - g.start) > layout_.dp(theme::SPACE_S_DP)) {
            g.moved = true;
            ui_.cancelPress();
            mapPan(p.x - g.start.x, p.y - g.start.y);
        }
    } else {
        mapPan(p.x - g.at[slot].x, p.y - g.at[slot].y);
    }
    g.at[slot] = p;
    return true;
}

void UiSystem::clampMapCam(const map::KnownMap* km, const glm::vec2& feet) {
    const Rect a = mapScreenArea();
    const f32 aspect = a.h > 0.f ? a.w / a.h : 1.f;
    // Рамка исследованного, блоков; не открыто ничего — точка игрока.
    glm::vec2 lo = feet, hi = feet;
    if (km && km->bounds.any) {
        // Во float: рамка — из сохранения, и целое здесь не нужно.
        lo = { (f32)km->bounds.cx0 * (f32)map::CELL, (f32)km->bounds.cz0 * (f32)map::CELL };
        hi = { ((f32)km->bounds.cx1 + 1.f) * (f32)map::CELL, ((f32)km->bounds.cz1 + 1.f) * (f32)map::CELL };
    }
    // Отдаление — пока рамка не поместится вся, с полем; не листают
    // пустоту (поручение автора 19 октября 2026).
    const f32 fit = std::max((hi.y - lo.y) * 0.5f, (hi.x - lo.x) * 0.5f / aspect) * MAP_FIT_MARGIN;
    mapRangeMax_ = std::clamp(fit, MAP_RANGE_MIN, MAP_RANGE_MAX);
    // Край окна — в рамке; окно шире рамки — рамка посередине.
    const f32 hz = mapRangeNow(), hx = hz * aspect;
    auto axis = [](f32 o, f32 l, f32 h, f32 half) {
        return h - l <= half * 2.f ? (l + h) * 0.5f : std::clamp(o, l + half, h - half);
    };
    mapOrigin_.x = axis(mapOrigin_.x, lo.x, hi.x, hx);
    mapOrigin_.y = axis(mapOrigin_.y, lo.y, hi.y, hz);
}

void UiSystem::drawMapScreen(player::Player& player) {
    bigMapMarks_.clear();
    const Rect a = mapScreenArea();
    drawMenuBackdrop(T(StrKey::Map_Title), &a);
    drawCloseButton([this]() {
        mapPick_.on = false;
        mapMarkers_ = false;
        markerPick_ = -1;
        markerEditorClose();
        closeToPrevious();
    });

    auto* reg = player.registryHandle();
    const map::KnownMap* km = reg ? reg->get<map::KnownMap>(player.entity()) : nullptr;

    // Открыли — середина на игроке; дальше её ведут палец и мышь, а
    // рамка исследованного держит.
    const glm::vec3 feet = player.controller.state().position;
    if (!mapCamSet_) {
        mapOrigin_ = { feet.x, feet.z };
        mapCamSet_ = true;
    }
    clampMapCam(km, { feet.x, feet.z });

    MapView v;
    v.origin = mapOrigin_;
    v.center = { a.x + a.w * 0.5f, a.y + a.h * 0.5f };
    const f32 rz = mapRangeNow();
    v.scale = mapScale();
    const f32 rx = a.w * 0.5f / v.scale;

    ui_.setClip(a);
    ui_.rect(a.x, a.y, a.w, a.h, theme::Ink);
    // Касание мимо меток гасит выбранную; по метке — подпись и описание.
    // Повели — карту тащат (mapGestureTouch), и касание не срабатывает.
    ui_.pushInteractiveRect(a, [this]() {
        mapTap(true, ui_.pointerX(), ui_.pointerY(), pressSource_ == PressSource::Mouse);
    });
    if (km) drawMapTerrain(*km, v, rx, rz, false, 1.f);

    // ---- Метки ----
    const f32 ms = layout_.dp(7.f);
    if (km && reg) {
        // Сначала области, потом метки: метка поверх круга, а не под ним.
        for (const bool areas : { true, false })
        for (const map::KnownPlace& k : km->places) {
            const bool area = k.areaOnly();
            if (area != areas) continue;
            const bool quest = map::isQuestTarget(*reg, player.entity(), k.place);
            const map::PlaceCategory cat = quest ? map::PlaceCategory::Quest
                                                 : map::categoryOf(k.place.kind);
            const glm::vec2 c = area ? map::areaCenter(k.place)
                                     : glm::vec2((f32)k.place.at.x + 0.5f, (f32)k.place.at.z + 0.5f);
            glm::vec2 at = v.toScreen(c.x, c.y);
            const f32 ar = area ? (f32)map::AREA_RADIUS * v.scale : 0.f;
            const f32 in = ms * 1.5f;
            const bool inside = at.x >= a.x + in - ar && at.x <= a.x + a.w - in + ar &&
                                at.y >= a.y + in - ar && at.y <= a.y + a.h - in + ar;
            if (!inside) {
                if (!quest) continue;
                // Цель задания за краем — у края, в её сторону.
                at.x = std::clamp(at.x, a.x + in, a.x + a.w - in);
                at.y = std::clamp(at.y, a.y + in, a.y + a.h - in);
                if (area) {
                    drawMapArea(at.x, at.y, ms, mapMarkColor(cat), true);
                    bigMapMarks_.push_back({ k.place, k.how, quest, at, ms * 2.f, true, k.toldBy });
                    continue;
                }
            } else if (area) {
                // Область — круг на карте; обрезает его рамка карты.
                drawMapArea(at.x, at.y, ar, mapMarkColor(cat), true);
                bigMapMarks_.push_back({ k.place, k.how, quest, at, ar, true, k.toldBy });
                continue;
            }
            drawMapMark(at.x, at.y, ms, cat);
            bigMapMarks_.push_back({ k.place, k.how, quest, at, ms * 2.f, false, k.toldBy });
        }
    }

    // ---- Свои метки (3.3.11) ----
    drawBigMapPlayerMarks(km, v, a);

    // Ходят фокусом (геймпад, клавиатура) — прицел в середине: кнопка
    // жмёт карту там (mapTap).
    if (ui_.focusVisible()) {
        const f32 c = layout_.dp(10.f), t = layout_.dp(2.f);
        const glm::vec2 m = v.center;
        ui_.rect(m.x - c, m.y - t * 0.5f - t, c * 2.f, t * 2.f, theme::Ink);
        ui_.rect(m.x - t * 0.5f - t, m.y - c, t * 2.f, c * 2.f, theme::Ink);
        ui_.rect(m.x - c + t, m.y - t * 0.5f, c * 2.f - t * 2.f, t, theme::TextPrimary);
        ui_.rect(m.x - t * 0.5f, m.y - c + t, t, c * 2.f - t * 2.f, theme::TextPrimary);
    }

    // ---- Игрок — стрелкой по взгляду ----
    {
        const glm::vec3 look = player.lookDir();
        glm::vec2 f{ look.x, look.z };
        f = glm::length(f) > 0.05f ? glm::normalize(f) : mapHeading_;
        const glm::vec2 c = v.toScreen(feet.x, feet.z);
        const glm::vec2 fw{ f.x, f.y }, rt{ -f.y, f.x };   // экран: Y вниз, север вверху
        auto arrow = [&](f32 s, UiColor col) {
            const glm::vec2 tip = c + fw * s, l = c - fw * (s * 0.72f) - rt * (s * 0.72f);
            const glm::vec2 n = c - fw * (s * 0.32f), r = c - fw * (s * 0.72f) + rt * (s * 0.72f);
            ui_.quad(tip.x, tip.y, l.x, l.y, n.x, n.y, r.x, r.y, col);
        };
        const f32 s = layout_.dp(9.f);
        arrow(s + layout_.dp(2.f), theme::Ink);
        arrow(s, theme::TextPrimary);
    }
    ui_.clearClip();

    // ---- Север и масштаб ----
    {
        // «С» — у верхнего края посередине, на тёмном кружке, как на
        // миникарте: север здесь всегда вверху.
        const char* north = T(StrKey::Map_North);
        const f32 tw = ui_.textWidth(north, theme::TEXT_BODY), th = ui_.textHeight(theme::TEXT_BODY);
        const f32 br = std::max(tw, th) * 0.5f + layout_.dp(3.f);
        const f32 cx = a.x + a.w * 0.5f, cy = a.y + layout_.dp(theme::SPACE_S_DP) + br;
        ui_.circle(cx, cy, br, withAlpha(theme::Ink, 230), 16);
        ui_.ring(cx, cy, br - layout_.dp(theme::STROKE_DP), br, theme::Stroke, 16);
        ui_.text(north, cx - tw * 0.5f, cy - th * 0.5f, theme::TEXT_BODY, theme::Accent);
    }
    // «+» и «−» — вдвое к середине: пальцем без щипка и мышью без колеса.
    drawButton(mapZoomButton(true), "+", ButtonTone::Normal, rz > MAP_RANGE_MIN * 1.001f,
               [this, v]() { mapZoomAt(1.f / MAP_BUTTON_STEP, v.center.x, v.center.y); });
    drawButton(mapZoomButton(false), "-", ButtonTone::Normal, rz < mapRangeMax_ * 0.999f,
               [this, v]() { mapZoomAt(MAP_BUTTON_STEP, v.center.x, v.center.y); });
    // «Метки» — выделить свои и ставить их касанием (3.3.11).
    drawButton(mapMarkersButton(), T(StrKey::Map_Markers),
               mapMarkers_ ? ButtonTone::Primary : ButtonTone::Normal, true, [this]() {
                   mapMarkers_ = !mapMarkers_;
                   markerPick_ = -1;
                   mapPick_.on = false;
                   audio::events().uiClick();
               });

    drawMapInfo(player, bigMapMarks_, true, a);
    drawMarkerEditor();
}

} // namespace ui
