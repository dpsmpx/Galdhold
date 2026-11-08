/**
 * @file ui_system_hud.cpp
 * @brief Интерфейс, UiSystem: HUD: полосы, прицел, подбор, сенсорные кнопки, хотбар, метки.
 */
#include "ui_system_internal.h"
#include "../map/known_map.h"
#include "../map/place_words.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace ui {

void UiSystem::drawHud(player::Player& player,
                       world::ChunkManager& /*world*/,
                       f32 fps)
{
    const auto& st = player.controller.state();

    // Первым: всё прочее HUD ложится поверх затемнения краёв.
    drawLowHealthEdges();

    navPressed_[0] = navPressed_[1] = false;
    auto drawMenuButton = [&](Rect r, ControlIcon icon, u32 nav,
                              std::function<void()> onClick)
    {
        int idx = ui_.pushInteractiveRect(r, std::move(onClick));
        bool pressed = ui_.isInteractivePressed(idx);
        navPressed_[nav] = pressed;   // подпись по удержанию (И19)
        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
                 hudTint(pressed ? theme::Accent : theme::Panel));
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), layout_.dp(theme::STROKE_DP),
                        hudTint(pressed ? theme::AccentPressed : theme::Stroke));
        // Значок, а не слово: те же пиксельные значки, что на круглых
        // кнопках, и так же в целом масштабе.
        float uv[4];
        controlIconUv(icon, uv);
        const u32 k = pixelArtScale(std::min(r.w, r.h) * NAV_ICON_FRACTION,
                                    CONTROL_ICON_PX);
        const f32 is = (f32)(k * CONTROL_ICON_PX);
        ui_.atlasQuad(uv, std::round(r.x + (r.w - is) * 0.5f),
                      std::round(r.y + (r.h - is) * 0.5f), is, is,
                      pressed ? rgba(40, 44, 54, 255) : hudTint(COL_WHITE));
    };

    // Кнопок было семь. При нормальном размере касания столбец из
    // семи занял бы 78 % высоты экрана: раскладка была несовместима
    // с размером пальца. Осталось две — пауза и инвентарь, самый
    // частый экран. Всё прочее живёт в паузе, куда ведёт первая.
    //
    // Только на чистом HUD. Под меню они рисовались и ловили касания
    // — а содержимое меню уходит под столбец навигации и ложится на
    // них: правая ячейка сумки накрывала кнопку «сумка», и касание
    // решало, чья она, по порядку в списке. У меню своя кнопка
    // закрытия, навигация под ним не нужна.
    //
    // Подписаны они значками (ui/control_icons.h): словом «МЕНЮ» и
    // «СУМКА» они выбивались из круглых кнопок, у которых подписи
    // тоже стали значками.
    if (!layout_.hudCompact()) {
        drawMenuButton(layout_.navButton(0), ControlIcon::Menu, 0,
                       [this]() { openScreen(Screen::PauseMenu); });
        drawMenuButton(layout_.navButton(1), ControlIcon::Bag, 1,
                       [this]() { openInventory(); });
        // Полная сумка, а рядом добытое (UXF-009): знак в углу кнопки —
        // ромб «опасно» в тёмной кайме, видно и без цвета, пока так.
        if (bagFull_) {
            const Rect b = layout_.navButton(1);
            const f32 h = std::max(layout_.dp(5.f), b.w * 0.14f), rim = layout_.dp(2.f);
            const f32 cx = b.x + b.w - h * 0.6f, cy = b.y + h * 0.6f;
            auto diamond = [&](f32 r, UiColor c) { ui_.quad(cx, cy - r, cx + r, cy, cx, cy + r, cx - r, cy, c); };
            diamond(h + rim * 1.4f, hudTint(theme::Ink));
            diamond(h, hudTint(theme::Danger));
        }
    }

    drawXpBar(player);
    // Мёртвому целиться не во что: полоса цели, прицел и отметки ударов
    // уходят на время кадра смерти (UXF-002) — по центру его слова.
    if (!player.dead) drawTargetBar();
    drawHudResources(player);
    drawResonanceBar(player);
    drawStatusIcons(player);
    // Миникарта (ROADMAP 3.3.9) — опциональная; на экране раскладки
    // её рисует редактор, в своей рамке.
    if (cfg::settingsConst().showMinimap && !layout_.hudCompact() &&
        screen != Screen::ButtonLayout)
        drawMinimap(player);
    // Где меню заняло место пояса (пауза), пояса нет: тусклые ячейки
    // под кнопками меню читались как часть меню.
    if (!layout_.menuOverHotbar()) drawHotbar(player);
    drawPadPlayHints();

    // Счётчик кадров и координаты — по месту из раскладки, а не по
    // постоянным 180 и 204 точкам от верха: полосы ресурсов считаются
    // от плотности экрана и кончаются кто где, а эти два числа не
    // считались ни от чего и лежали прямо на полосе выносливости.
    // В редакторе раскладки служебной строки нет: она не часть HUD,
    // который раскладывают, а панель редактора встаёт как раз там.
    if (showFps && screen != Screen::ButtonLayout) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "FPS %d", (int)fps);
        drawDebugLine(0, buf, theme::TEXT_BODY, COL_YELLOW);
    }

    // Прицел — только на чистом HUD: под меню целиться не во что.
    if (screen == Screen::Hud && !player.dead) drawCrosshair(player);

    if (!player.dead) drawHurtMarks(player);
    drawLostGoldMark(player);

    // Строка задания — только на чистом HUD: под меню её место
    // отдано самому меню, а цель задания там и так открыта в журнале.
    // В редакторе раскладки её тоже нет: её не раскладывают, а касание
    // под панелью редактора открывало бы журнал.
    //
    // На низком экране строка стоит наверху, в полосе цели и плашки
    // подгрузки (HudLayout::questOnTop), и уступает её обеим: в драке
    // нужна полоса цели, при подгрузке — плашка.
    const bool bandBusy = layout_.questOnTop() &&
                          (loading() || ((target.dead || target.fill > 0.f) && target.alpha > 0.f));
    questTrackerW_ = 0.f;
    if (!layout_.hudCompact() && !bandBusy && screen != Screen::ButtonLayout) drawQuestTracker(player);
    // Подсказка «Использовать: наковальня» — тоже только на чистом HUD.
    // Под открытым ремеслом она звала открыть то, что уже открыто, и
    // просвечивала сквозь полупрозрачные строки недоступных рецептов.
    if (screen == Screen::Hud) drawInteractPrompt();

    // Координаты — своей настройкой, не частью отладочного блока: X/Y/Z
    // мира (блоки), чанк и блок внутри чанка — то, что называют, когда
    // сообщают о месте ошибки.
    if (cfg::settingsConst().showCoordinates) {
        const glm::vec3 p = st.position;
        const glm::ivec3 b{ (i32)std::floor(p.x), (i32)std::floor(p.y), (i32)std::floor(p.z) };
        // Деление вниз: блок -1 — в чанке -1, а не 0.
        auto chunkOf = [](i32 v) {
            return v >= 0 ? v / world::CHUNK_SIZE : -((-v - 1) / world::CHUNK_SIZE) - 1;
        };
        const glm::ivec3 c{ chunkOf(b.x), chunkOf(b.y), chunkOf(b.z) };
        char line[128];
        std::snprintf(line, sizeof(line), "XYZ %.1f %.1f %.1f  CHUNK %d %d %d  IN %d %d %d",
                      p.x, p.y, p.z, c.x, c.y, c.z,
                      b.x - c.x * world::CHUNK_SIZE, b.y - c.y * world::CHUNK_SIZE,
                      b.z - c.z * world::CHUNK_SIZE);
        drawDebugLine(1, line, theme::TEXT_LABEL, COL_WHITE);
    }
}

// ============================================================
// Прицел и удар по блоку
// ============================================================
//
// Прицел был только от первого лица, а обводка блока от третьего
// ставилась по лучу из глаз — не туда, куда смотрит экран. Теперь луч
// один и тот же (Player::aimOrigin), и прицел есть в обоих видах:
// от третьего лица он тоньше и прозрачнее — под ним фигура героя.
//
// Под прицелом — удар по блоку: полоса набитого и значок того, чем
// бьют. Держать кнопку, не видя, сколько осталось, — стоять и ждать.
void UiSystem::drawCrosshair(player::Player& player) {
    const bool fp = player.cameraMode == player::CameraMode::FirstPerson;
    // От третьего лица — выше середины (player::CROSSHAIR_RAISE): там
    // его не закрывает персонаж; при взгляде почти отвесно вниз — ниже,
    // до середины. Луч прицела идёт через это же место.
    const f32 cx = std::round(screenW_ * 0.5f);
    const f32 cy = std::round(screenH_ * 0.5f * (1.f - player.crosshairRaiseNow()));
    const f32 arm = std::round(layout_.dp(fp ? 8.f : 6.f));
    const f32 th  = std::max(2.f, std::round(layout_.dp(fp ? 1.5f : 1.25f)));
    const u8  a   = fp ? 235 : 170;
    // Тёмная подложка на пиксель шире: белый крест пропадал на снегу
    // и на облачном небе.
    const UiColor under = withAlpha(theme::Ink, (u8)(a / 2));
    ui_.rect(cx - arm - 1.f, cy - th * 0.5f - 1.f, arm * 2.f + 2.f, th + 2.f, under);
    ui_.rect(cx - th * 0.5f - 1.f, cy - arm - 1.f, th + 2.f, arm * 2.f + 2.f, under);
    ui_.rect(cx - arm, cy - th * 0.5f, arm * 2.f, th, withAlpha(COL_WHITE, a));
    ui_.rect(cx - th * 0.5f, cy - arm, th, arm * 2.f, withAlpha(COL_WHITE, a));

    const player::Mining& m = player.mining;
    if (m.progress <= 0.f || m.blockType == 0) return;

    // Отпущенный блок помнит набитое (MINE_FORGET) — полоса при этом
    // тускнеет, чтобы было видно: удар прерван, но не потерян.
    const f32 k = m.active ? 1.f : 0.55f;
    const f32 bw = std::round(layout_.dp(52.f));
    const f32 bh = std::max(3.f, std::round(layout_.dp(5.f)));
    const f32 bx = cx - bw * 0.5f;
    const f32 by = cy + arm + layout_.dp(theme::SPACE_M_DP);
    ui_.rect(bx - 1.f, by - 1.f, bw + 2.f, bh + 2.f, withAlpha(theme::Ink, (u8)(200 * k)));
    ui_.rect(bx, by, bw * std::min(1.f, m.progress), bh,
             withAlpha(theme::Accent, (u8)(255 * k)));

    // Чем бьют: значок справа от полосы. Рукой — ничего: пустой значок
    // читался бы как «инструмент не найден».
    if (m.toolItem != items::ITEM_NONE) {
        const f32 is = layout_.dp(22.f);
        itemIcon(ui_, m.toolItem, bx + bw + layout_.dp(theme::SPACE_S_DP),
                     by + bh * 0.5f - is * 0.5f, is, withAlpha(COL_WHITE, (u8)(255 * k)));
    }
}

// Подобранное: над поясом строкой — значок и «+3 Камень» на каждый
// вид, свежее слева. Не влезает — сперва мельчает шрифт, потом
// пропадают имена: число и значок понятны и без них, — потом уходят
// старые виды.
//
// Ряд — между экранными кнопками, что стоят на его высоте: на тесном
// телефоне «+6 Дерево» уходило под кнопку прыжка
// (docs/audits/UI_UX_AUDIT_V1.md, И13).
void UiSystem::drawPickupFeed() {
    u32 shown = (u32)std::min<usize>(pickups_.size(), PICKUP_LINES_MAX);
    if (shown == 0) return;
    const f32 pad = layout_.dp(theme::SPACE_XS_DP);
    const f32 gap = layout_.dp(theme::SPACE_S_DP);
    const Rect row = clearOfTouchButtons(layout_.pickupRow(), gap);
    const f32 is  = row.h - pad * 2.f;

    char text[PICKUP_LINES_MAX][96];
    auto measure = [&](bool names, f32 scale) {
        f32 w = 0.f;
        for (u32 i = 0; i < shown; ++i) {
            const PickupLine& l = pickups_[i];
            if (names)
                std::snprintf(text[i], sizeof(text[i]), "+%u %s", (unsigned)l.count,
                              items::items().name(l.itemId));
            else
                std::snprintf(text[i], sizeof(text[i]), "+%u", (unsigned)l.count);
            w += is + pad * 3.f + ui_.textWidth(text[i], scale) + (i ? gap : 0.f);
        }
        return w;
    };
    const f32 maxW = row.w;
    f32 scale = theme::TEXT_LABEL;
    bool names = true;
    f32 total = measure(names, scale);
    if (total > maxW) { scale = theme::TEXT_CAPTION; total = measure(names, scale); }
    if (total > maxW) { names = false;               total = measure(names, scale); }
    while (total > maxW && shown > 1) { --shown; total = measure(names, scale); }
    if (total > maxW) return;

    f32 x = row.x + (row.w - total) * 0.5f;
    pickupFeedRect_ = { x, row.y, total, row.h };
    pickupFeedShown_ = shown;
    for (u32 i = 0; i < shown; ++i) {
        const PickupLine& l = pickups_[i];
        f32 k = 1.f;
        if (l.age < theme::ANIM_TOAST_IN_S)            k = l.age / theme::ANIM_TOAST_IN_S;
        else if (l.timeLeft < theme::ANIM_TOAST_OUT_S) k = l.timeLeft / theme::ANIM_TOAST_OUT_S;
        k = std::clamp(k, 0.f, 1.f);
        const u8 a = (u8)(255.f * k);
        const f32 tw = ui_.textWidth(text[i], scale);
        const f32 cw = is + pad * 3.f + tw;
        // Вход — снизу вверх, из пояса: предмет «ложится» туда.
        const f32 rise = (1.f - k) * layout_.dp(8.f);
        // Подложка — прозрачностью HUD из настроек, как у всех плашек.
        ui_.rect(x, row.y + rise, cw, row.h, hudTint(withAlpha(theme::Panel, (u8)(a * 0.88f))));
        itemIcon(ui_, l.itemId, x + pad, row.y + rise + pad, is, withAlpha(COL_WHITE, a));
        ui_.text(text[i], x + is + pad * 2.f,
                 row.y + rise + (row.h - ui_.textHeight(scale)) * 0.5f,
                 scale, withAlpha(theme::TextPrimary, a));
        x += cw + gap;
    }
}

// ============================================================
// Экранное управление
// ============================================================
void UiSystem::drawTouchControls() {
    if (!touch_) return;

    const auto& s = cfg::settingsConst();
    const u8 alpha = (u8)std::clamp(s.buttonOpacity * 255.f, 0.f, 255.f);

    // --- кнопки ---
    for (const auto& b : touch_->buttons()) {
        if (!b.visible) continue;
        const glm::vec2 c = touch_->buttonCenterPx(b.id);
        const float     r = touch_->buttonRadiusPx(b.id);
        if (r <= 0.f) continue;

        // Подложка — ступенчатый диск из атласа (ui/control_icons.h)
        // ровно в зону касания; значок — посередине, в целое число
        // пикселей экрана на пиксель рисунка: дробный шаг размазал бы
        // ступени значка, а подложке с её крупными ступенями он не
        // заметен.
        float uv[4];
        padDiscUv(b.pressed, uv);
        const float d = std::round(r * 2.f);
        const float x0 = std::round(c.x - d * 0.5f), y0 = std::round(c.y - d * 0.5f);
        ui_.atlasQuad(uv, x0, y0, d, d, rgba(255, 255, 255, alpha));

        if (b.icon >= 0 && b.icon < (i16)CONTROL_ICON_COUNT) {
            const u32 k = pixelArtScale(d * PAD_ICON_FRACTION, CONTROL_ICON_PX);
            const float is = (float)(k * CONTROL_ICON_PX);
            controlIconUv((ControlIcon)b.icon, uv);
            // Нажатая кнопка светлая — значок на ней тёмный.
            ui_.atlasQuad(uv, std::round(c.x - is * 0.5f), std::round(c.y - is * 0.5f),
                          is, is, b.pressed ? rgba(40, 44, 54, alpha)
                                            : rgba(255, 255, 255, alpha));
        } else if (b.label) {
            const float tw = ui_.textWidth(b.label, theme::TEXT_LABEL);
            const float th = ui_.textHeight(theme::TEXT_LABEL);
            ui_.text(b.label, c.x - tw * 0.5f, c.y - th * 0.5f, theme::TEXT_LABEL,
                     b.pressed ? COL_BLACK : rgba(235, 235, 245, alpha));
        }
    }

    // --- джойстик ---
    // Он появляется под пальцем, поэтому рисуется только пока активен.
    const auto& j = touch_->joystick();
    if (j.active) {
        const u8 ja = (u8)std::clamp(j.opacity * 255.f, 0.f, 255.f);
        ui_.ring(j.center.x, j.center.y, j.radius - 4.f, j.radius,
                 rgba(220, 220, 230, ja));
        ui_.circle(j.center.x, j.center.y, j.radius * 0.12f,
                   rgba(220, 220, 230, (u8)(ja * 0.5f)));

        // Ручку держим внутри круга: палец уходит дальше, чем радиус.
        glm::vec2 d = j.current - j.center;
        const float len = glm::length(d);
        if (len > j.radius) d *= j.radius / len;
        ui_.circle(j.center.x + d.x, j.center.y + d.y,
                   j.radius * 0.34f, rgba(245, 245, 250, ja));
    }
}

// ============================================================
// Кнопки HUD объясняют себя (docs/audits/UI_UX_AUDIT_V1.md, И19)
// ============================================================
//
// На кнопках — значки без подписей: что делают «щит» или «две
// стрелки», игрок узнавал, только нажав. Теперь у каждой кнопки одна
// подсказка при первом появлении — у самой кнопки, по одной за раз,
// — и её имя, пока кнопку держат (мышью — пока курсор на ней).
// Показанное помнят настройки (Settings::hudHintsSeen): подсказка
// одна на игрока, а не на каждый запуск.

namespace {

constexpr StrKey HUD_BTN_NAME[UiSystem::HUD_HINT_COUNT] = {
    StrKey::HudBtn_Attack, StrKey::HudBtn_Finisher, StrKey::HudBtn_Jump,
    StrKey::HudBtn_Break, StrKey::HudBtn_Place, StrKey::HudBtn_Interact,
    StrKey::HudBtn_UseItem, StrKey::HudBtn_Camera, StrKey::HudBtn_Dash,
    StrKey::HudBtn_Block, StrKey::HudBtn_Menu, StrKey::HudBtn_Bag,
};
constexpr StrKey HUD_BTN_TIP[UiSystem::HUD_HINT_COUNT] = {
    StrKey::HudTip_Attack, StrKey::HudTip_Finisher, StrKey::HudTip_Jump,
    StrKey::HudTip_Break, StrKey::HudTip_Place, StrKey::HudTip_Interact,
    StrKey::HudTip_UseItem, StrKey::HudTip_Camera, StrKey::HudTip_Dash,
    StrKey::HudTip_Block, StrKey::HudTip_Menu, StrKey::HudTip_Bag,
};
static_assert(cfg::Btn_SlotCount == 10 && UiSystem::HUD_HINT_COUNT == 12,
              "имена и пояснения — по кнопке на слот и две навигации");

/// Порядок знакомства: сначала бой и движение — с ними игрок
/// сталкивается первым, — потом мир, потом навигация.
constexpr u32 HUD_HINT_ORDER[UiSystem::HUD_HINT_COUNT] = {
    cfg::Btn_Attack, cfg::Btn_Block, cfg::Btn_Dash, cfg::Btn_Jump,
    cfg::Btn_Break, cfg::Btn_Place, cfg::Btn_Interact, cfg::Btn_UseItem,
    cfg::Btn_Finisher, cfg::Btn_Camera, UiSystem::HUD_HINT_MENU, UiSystem::HUD_HINT_BAG,
};

f32 overlapArea(const Rect& a, const Rect& b) {
    const f32 w = std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x);
    const f32 h = std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y);
    return (w > 0.f && h > 0.f) ? w * h : 0.f;
}

} // namespace

bool UiSystem::hudButtonBox(u32 i, Rect& out) const {
    if (screen != Screen::Hud) return false;
    if (i < HUD_HINT_MENU) {
        if (!touch_) return false;
        for (const auto& b : touch_->buttons()) {
            if (!b.visible || b.icon != (i16)padIcon(i)) continue;
            const glm::vec2 c = touch_->buttonCenterPx(b.id);
            const f32 r = touch_->buttonRadiusPx(b.id);
            if (r <= 0.f) return false;
            out = { c.x - r, c.y - r, r * 2.f, r * 2.f };
            return true;
        }
        return false;
    }
    if (i >= HUD_HINT_COUNT || layout_.hudCompact()) return false;
    out = layout_.navButton(i - HUD_HINT_MENU);
    return true;
}

Rect UiSystem::drawHudBubble(const Rect& box, bool round, const std::string& name,
                             const std::string& tip) {
    const f32 pad = layout_.dp(theme::SPACE_S_DP);
    const f32 gap = layout_.dp(theme::SPACE_M_DP);
    const f32 maxW = std::min(layout_.dp(HUD_BUBBLE_W_DP),
                              (layout_.safeRight() - layout_.safeLeft()) * 0.45f);
    // Ширина — по самой длинной строке, а не всегда предельная:
    // «Меню» в пузыре на полэкрана читалось бы как заголовок.
    f32 textW = ui_.textWidth(name, theme::TEXT_BODY);
    std::vector<std::string> lines;
    if (!tip.empty()) {
        lines = ui_.wrappedLines(tip, maxW - pad * 2.f, theme::TEXT_LABEL);
        for (const auto& l : lines) textW = std::max(textW, ui_.textWidth(l, theme::TEXT_LABEL));
    }
    const f32 nameH = ui_.textHeight(theme::TEXT_BODY);
    const f32 step  = ui_.lineStep(theme::TEXT_LABEL);
    const f32 w = std::min(maxW, textW) + pad * 2.f;
    const f32 h = pad * 2.f + nameH
                + (lines.empty() ? 0.f : layout_.dp(theme::SPACE_XS_DP) + step * (f32)lines.size());

    // Место: ближайшее к кнопке, где пузырь не ложится на соседние
    // кнопки, пояс с подписью над ним и столбец полос. Круглые кнопки
    // стоят гроздью, и место рядом с кнопкой в её середине всегда
    // занято: пузырь отъезжает от неё внутрь экрана — на высоте
    // кнопки, над ней или под ней, — пока не найдёт свободное. Нет
    // свободного — наименее закрывающее.
    std::vector<Rect> busy;
    for (u32 k = 0; k < HUD_HINT_COUNT; ++k) {
        Rect o;
        if (hudButtonBox(k, o) && !(o.x == box.x && o.y == box.y)) busy.push_back(o);
    }
    busy.push_back(layout_.hotbar());
    busy.push_back(layout_.pickupRow());
    busy.push_back(layout_.hudLeftColumn());
    busy.push_back(questTrackerRect());
    const f32 cx = box.x + box.w * 0.5f, cy = box.y + box.h * 0.5f;
    const f32 midX = (layout_.safeLeft() + layout_.safeRight()) * 0.5f;
    const bool inLeft = cx > midX;
    const f32 x0 = layout_.safeLeft() + pad, x1 = layout_.safeRight() - pad;
    const f32 y0 = layout_.safeTop() + pad, y1 = layout_.safeBottom() - pad;
    const f32 ys[] = { cy - h * 0.5f, box.y - gap - h, box.y + box.h + gap,
                       box.y + box.h - h, box.y, box.y - gap - h * 2.f,
                       box.y - gap * 2.f - h * 3.f };
    const f32 stepX = layout_.dp(theme::SPACE_L_DP);
    Rect best{};
    f32 bestScore = 1e30f;
    // Центр экрана пузырю открыт (решение автора, 3 октября 2026;
    // docs/UI_DESIGN_SYSTEM.md, §6): он временный, как уведомление, и
    // ближе к своей кнопке читается лучше, чем в стороне от неё.
    auto consider = [&](Rect c) {
        c.x = std::clamp(c.x, x0, std::max(x0, x1 - c.w));
        c.y = std::clamp(c.y, y0, std::max(y0, y1 - c.h));
        f32 cover = overlapArea(c, box) * 4.f;   // свою кнопку — тем более
        for (const Rect& o : busy) cover += overlapArea(c, o);
        const f32 dx = (c.x + c.w * 0.5f) - cx, dy = (c.y + c.h * 0.5f) - cy;
        const f32 score = cover > 0.f ? 1e12f + cover : std::sqrt(dx * dx + dy * dy);
        if (score < bestScore) { bestScore = score; best = c; }
    };
    for (const f32 y : ys) {
        // Внутрь — до середины экрана; и над кнопкой — тоже, от её
        // внешнего края.
        const f32 reach = std::fabs(cx - midX) + w;
        for (f32 d = 0.f; d <= reach; d += stepX) {
            consider({ inLeft ? box.x - gap - w - d : box.x + box.w + gap + d, y, w, h });
            consider({ inLeft ? box.x + box.w - w - d : box.x + d, y, w, h });
        }
    }
    consider({ cx - w * 0.5f, box.y - gap - h, w, h });
    consider({ inLeft ? box.x + box.w + gap : box.x - gap - w, cy - h * 0.5f, w, h });

    // Какая кнопка объясняется — видно по кольцу вокруг неё.
    const f32 ringIn = layout_.dp(theme::SPACE_XS_DP) * 0.5f;
    const f32 ringW  = layout_.dp(theme::STROKE_SELECTED_DP);
    if (round)
        ui_.ring(cx, cy, box.w * 0.5f + ringIn, box.w * 0.5f + ringIn + ringW, theme::Accent);
    else
        ui_.cutRectOutline(box.x - ringIn - ringW, box.y - ringIn - ringW,
                           box.w + (ringIn + ringW) * 2.f, box.h + (ringIn + ringW) * 2.f,
                           layout_.dp(theme::CHAMFER_CELL_DP), ringW, theme::Accent);

    const f32 cut = layout_.dp(theme::CHAMFER_CELL_DP);
    ui_.cutRect(best.x, best.y, best.w, best.h, cut, theme::PanelRaised);
    ui_.cutRectOutline(best.x, best.y, best.w, best.h, cut,
                       layout_.dp(theme::STROKE_DP), theme::Accent);
    const f32 nameScale = ui_.fitScale(name, best.w - pad * 2.f, theme::TEXT_BODY);
    ui_.text(name, best.x + pad, best.y + pad, nameScale, theme::Accent);
    f32 y = best.y + pad + nameH + layout_.dp(theme::SPACE_XS_DP);
    for (const auto& l : lines) {
        ui_.text(l, best.x + pad, y, theme::TEXT_LABEL, theme::TextPrimary);
        y += step;
    }
    return best;
}

void UiSystem::drawHudHints() {
    hudHintRect_ = Rect{};
    hudLabelCur_ = -1;
    if (screen != Screen::Hud || atMainMenu || loading()) {
        for (f32& t : hudHold_) t = 0.f;
        return;
    }
    const f32 dt = uiDt_;
    u32& seen = cfg::settings().hudHintsSeen;
    auto mark = [&](u32 i) {
        const u32 bit = 1u << i;
        if (!(seen & bit)) { seen |= bit; hudHintsChanged_ = true; }
    };

    // Где кнопки и какие из них держат. Мышью кнопку «держит»
    // курсор над ней: нажать её, чтобы прочесть имя, значило бы
    // открыть меню.
    Rect box[HUD_HINT_COUNT];
    bool on[HUD_HINT_COUNT] = {}, pressed[HUD_HINT_COUNT] = {};
    Rect hov{};
    bool hovCover = false;
    const bool hovered = ui_.hoveredRect(hov, hovCover);
    for (u32 i = 0; i < HUD_HINT_COUNT; ++i) {
        on[i] = hudButtonBox(i, box[i]);
        bool held = false;
        if (on[i] && i < HUD_HINT_MENU) {
            for (const auto& b : touch_->buttons())
                if (b.visible && b.icon == (i16)padIcon(i)) pressed[i] = b.pressed;
            held = pressed[i];
        } else if (on[i]) {
            pressed[i] = navPressed_[i - HUD_HINT_MENU];
            held = pressed[i] || (hovered && hov.x == box[i].x && hov.y == box[i].y
                                  && hov.w == box[i].w && hov.h == box[i].h);
        }
        hudHold_[i] = held ? hudHold_[i] + dt : 0.f;
        // Нашёл кнопку сам — объяснять её уже незачем.
        if (pressed[i]) mark(i);
    }

    // Одноразовые — по одной, в порядке знакомства.
    if (hudHintCur_ >= 0) {
        hudHintT_ += dt;
        const u32 c = (u32)hudHintCur_;
        if (!on[c] || pressed[c] || hudHintT_ >= HUD_HINT_SHOW_S) {
            hudHintCur_ = -1;
            hudHintWait_ = HUD_HINT_GAP_S;
        }
    } else {
        hudHintWait_ -= dt;
        if (hudHintWait_ <= 0.f) {
            hudHintWait_ = 0.f;
            for (u32 k : HUD_HINT_ORDER)
                if (on[k] && !(seen & (1u << k))) {
                    hudHintCur_ = (i32)k;
                    hudHintT_ = 0.f;
                    mark(k);
                    break;
                }
        }
    }
    if (hudHintCur_ >= 0) {
        const u32 c = (u32)hudHintCur_;
        hudHintRect_ = drawHudBubble(box[c], c < HUD_HINT_MENU,
                                     T(HUD_BTN_NAME[c]), T(HUD_BTN_TIP[c]));
    }

    // Имя по удержанию — поверх, у той кнопки, что держат.
    for (u32 i = 0; i < HUD_HINT_COUNT; ++i) {
        if (!on[i] || hudHold_[i] < HUD_LABEL_HOLD_S || (i32)i == hudHintCur_) continue;
        hudLabelCur_ = (i32)i;
        mark(i);
        hudHintRect_ = drawHudBubble(box[i], i < HUD_HINT_MENU, T(HUD_BTN_NAME[i]), {});
        break;
    }
}

// ============================================================
// Подсказка взаимодействия
// ============================================================
//
// Что под прицелом и в досягаемости — станок, алтарь, житель или
// растение, которое рвут рукой (main.cpp: Player::lookTarget), —
// подсказка называет и открывает касанием. Поиска по радиусу нет:
// взаимодействие — только с тем, на что смотрят (решение автора
// 13 октября 2026).
void UiSystem::drawInteractPrompt() {
    const bool station = nearbyStation != crafting::StationType::None;
    const bool altar   = nearbyAltar;
    const bool talk    = !station && !altar && !lookTalk.empty();
    const bool gather  = !station && !altar && !talk && !lookGather.empty();
    // Житель не станет говорить (UXF-008) — его имя и причина, без
    // нажатия: «Поговорить» у того, кто не станет, читалось поломкой.
    if (!station && !altar && !talk && !gather && !lookTalkRefused.empty()) {
        drawPromptCaption(lookTalkName.c_str(), lookTalkRefused);
        return;
    }
    // Указатель у дороги — подпись без нажатия (3.3.4, шаг 7.1).
    if (!station && !altar && !talk && !gather && !lookSign.empty()) { drawSignCaption(); return; }
    if (!station && !altar && !talk && !gather) return;

    const char* verb = talk ? T(StrKey::Hud_Talk) : gather ? T(StrKey::Hud_Gather) : T(StrKey::Hud_Use);
    const char* what = station ? crafting::stationName(nearbyStation)
                     : altar   ? T(StrKey::Ench_Altar)
                     : talk    ? lookTalk.c_str()
                               : lookGather.c_str();

    const Rect r = layout_.interactPrompt();
    const int idx = ui_.pushInteractiveRect(r, [this, station, talk, gather]() {
        if (station) openCrafting(nearbyStation);
        else if (talk || gather) { if (onInteract) onInteract(); }
        else if (nearbyAltar) openEnchant();
    });
    const bool pressed = ui_.isInteractivePressed(idx);

    ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
             pressed ? theme::Accent : theme::Panel);
    ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
                    layout_.dp(theme::STROKE_SELECTED_DP),
                    pressed ? theme::AccentPressed : theme::Accent);

    const UiColor fg = pressed ? theme::Ink : theme::TextPrimary;
    const f32 lw = ui_.textWidth(verb, theme::TEXT_LABEL);
    ui_.text(verb, r.x + (r.w - lw) * 0.5f,
             r.y + layout_.dp(theme::SPACE_S_DP),
             theme::TEXT_LABEL, pressed ? theme::Ink : theme::Accent);

    const f32 ns = ui_.fitScale(what, r.w - layout_.dp(theme::SPACE_S_DP) * 2.f, theme::TEXT_BODY);
    const f32 nw = ui_.textWidth(what, ns);
    ui_.text(what, r.x + (r.w - nw) * 0.5f,
             r.y + r.h - layout_.dp(theme::SPACE_S_DP)
                 - ui_.textHeight(ns),
             ns, fg);
}

void UiSystem::drawXpBar(player::Player& player) {
    auto* prog = player.progression();
    if (!prog) return;

    const Rect r = layout_.xpBar();
    ui_.rect(r.x, r.y - layout_.dp(2.f), r.w, r.h + layout_.dp(4.f),
             hudTint(theme::Ink));
    ui_.rect(r.x, r.y, r.w, r.h, hudTint(theme::XpBed));
    ui_.rect(r.x, r.y, r.w * prog->levelProgress(), r.h, hudTint(theme::Xp));

    // Уровень и опыт — одной строкой под полосой, со стороны столбца
    // навигации, перед ним. Раньше уровень стоял в левом конце, над
    // полосами ресурсов, и места ему там было 12 dp: крупные буквы
    // легли на рамку полос. Со стороны столбца между полосой опыта и
    // кнопкой «меню» свободно. У левши столбец слева — строка тоже.
    char lv[32];
    std::snprintf(lv, sizeof(lv), cfg::tr("LV %u"), prog->level);
    // Опыт — с подписью: голые «0 / 150» рядом с уровнем не говорили,
    // что это (docs/audits/UI_UX_AUDIT_V1.md, И9).
    char xpText[64];
    std::snprintf(xpText, sizeof(xpText), "%s %llu / %llu", T(StrKey::Hud_Xp),
                  (unsigned long long)prog->xpWithinLevel(),
                  (unsigned long long)prog->xpForNextLevel());
    const f32 gap = layout_.dp(theme::SPACE_S_DP);
    const f32 sc  = theme::TEXT_LABEL;
    const f32 lw  = ui_.textWidth(lv, sc);
    const f32 xw  = ui_.textWidth(xpText, sc);
    const f32 y   = layout_.xpLine().y;
    // Под меню строки нет: там справа сверху кнопка закрытия, а
    // слева — сжатый столбец HUD, и строке негде встать ни там, ни
    // там. Уровень и опыт видны на самом экране игры.
    if (layout_.hudCompact()) return;
    const bool atLeft = layout_.mirrored();
    f32 x;
    if (atLeft) {
        const Rect nav = layout_.navButton(0);
        x = std::max(r.x + gap, nav.x + nav.w + gap);
    } else {
        const f32 right = std::min(r.x + r.w - gap, layout_.navButton(0).x - gap);
        x = right - lw - gap - xw;
    }
    ui_.text(lv, x, y, sc, theme::TextPrimary);
    ui_.text(xpText, x + lw + gap, y, sc, theme::TextSecondary);
}

std::vector<std::string> UiSystem::deathLines(const player::DeathNote& n) {
    std::vector<std::string> out;
    out.emplace_back(T(StrKey::Notif_Died));
    using C = player::DeathNote::Cause;
    const char* what = nullptr;
    switch (n.cause) {
        case C::Creature:  break;
        case C::Fall:      what = cfg::tr("a fall"); break;
        case C::Drowning:  what = cfg::tr("drowning"); break;
        case C::Fire:      what = cfg::tr("fire"); break;
        case C::Frost:     what = cfg::tr("frost"); break;
        case C::Lightning: what = cfg::tr("lightning"); break;
        case C::Poison:    what = cfg::tr("poison"); break;
        case C::Arcane:    what = cfg::tr("magic"); break;
        case C::Unknown:   break;
    }
    if (n.cause == C::Creature && !n.who.empty()) what = n.who.c_str();
    if (what) out.push_back(cfg::trf("Cause: %s", what));
    // Цена — те же слова, что в журнале: молча отнятое читается
    // поломкой, а не правилом игры.
    const auto gold = (unsigned long long)n.gold, xp = (unsigned long long)n.xp;
    if (gold > 0 && xp > 0)
        out.push_back(cfg::trf("Lost %llu gold and %llu XP — the gold waits where you fell", gold, xp));
    else if (gold > 0)
        out.push_back(cfg::trf("Lost %llu gold — it waits where you fell", gold));
    else if (xp > 0)
        out.push_back(cfg::trf("Lost %llu XP", xp));
    else
        out.emplace_back(cfg::tr("Nothing lost"));
    if (n.burned > 0)
        out.push_back(cfg::trf("The %llu gold left at your last death is gone", (unsigned long long)n.burned));
    // Куда вернёт — по точке возвращения, а не всегда «колодец» (UXF-004).
    out.emplace_back(n.back == world::ReturnPlace::StartCairn ? cfg::tr("You will return to the cairn where the path began")
                     : n.back == world::ReturnPlace::StartWell ? cfg::tr("You will return to the well where the path began")
                                                               : cfg::tr("You will return to the well"));
    return out;
}

std::string UiSystem::talkRefusalText(npc::TalkRefusal r, factions::ReputationTier tier) {
    switch (r) {
        case npc::TalkRefusal::Relation:
        case npc::TalkRefusal::Attacks:
            return cfg::trf("Won't talk: %s", factions::tierName(tier));
        case npc::TalkRefusal::Assault:
            return cfg::tr("Won't talk today: a villager here was struck by you");
        case npc::TalkRefusal::None:
            break;
    }
    return {};
}

void UiSystem::drawDeathLayer(const player::Player& player) {
    if (!player.dead) return;
    // Проявляется за ANIM_TOAST_IN_S от смерти, а не вспыхивает, — но
    // виден с первого кадра (приёмка UXF-002: без слоя — ни одного).
    const f32 since = player::DEATH_DELAY - player.deathTimer;
    const f32 k = std::clamp(0.3f + since / std::max(0.01f, theme::ANIM_TOAST_IN_S), 0.f, 1.f);
    const u8 a = (u8)(255.f * k);
    const f32 sw = (f32)screenW_, sh = (f32)screenH_;
    // Затемнение — во весь экран, но не чёрное: мир идёт, и его видно.
    ui_.rect(0.f, 0.f, sw, sh, withAlpha(theme::Ink, (u8)(160.f * k)));

    const std::vector<std::string> lines = deathLines(player.deathNote);
    const f32 maxW = sw * 0.8f;
    const f32 gap = layout_.dp(theme::SPACE_S_DP);
    // Высота блока — заголовок, промежуток и строки: по центру экрана,
    // чуть выше середины (свободный центр открыт временному, §6).
    f32 total = ui_.textHeight(theme::TEXT_TITLE) + gap * 2.f;
    for (usize i = 1; i < lines.size(); ++i) total += ui_.textHeight(theme::TEXT_BODY) + gap;
    f32 y = std::max(gap, sh * 0.42f - total * 0.5f);
    for (usize i = 0; i < lines.size(); ++i) {
        const bool title = i == 0;
        const f32 scale = title ? theme::TEXT_TITLE : theme::TEXT_BODY;
        const std::string s = fitText(lines[i], maxW, scale);
        const f32 x = (sw - ui_.textWidth(s, scale)) * 0.5f;
        const UiColor c = title ? theme::Danger : (i + 1 == lines.size() ? theme::TextPrimary : theme::TextSecondary);
        ui_.text(s, x, y, scale, withAlpha(c, a));
        y += ui_.textHeight(scale) + (title ? gap * 2.f : gap);
    }
}

void UiSystem::drawTargetBar() {
    if (!target.dead && target.fill <= 0.f) return;
    if (target.alpha <= 0.f) return;

    const Rect r = layout_.targetBar();
    const f32 a = target.alpha < 0.f ? 0.f : (target.alpha > 1.f ? 1.f : target.alpha);

    // Затухание полосы — поверх настройки прозрачности HUD, а не
    // вместо неё: уходящая полоса обязана уходить и у того, кто
    // выкрутил прозрачность.
    auto tint = [&](UiColor c) {
        const UiColor h = hudTint(c);
        return withAlpha(h, (u8)((f32)(h & 0xFFu) * a + 0.5f));
    };

    ui_.rect(r.x - layout_.dp(2.f), r.y - layout_.dp(2.f),
             r.w + layout_.dp(4.f), r.h + layout_.dp(4.f), tint(theme::Ink));
    ui_.rect(r.x, r.y, r.w, r.h, tint(theme::HpBed));

    // След последнего урона — ПОД основной заливкой и шире её. Он и
    // отвечает на вопрос «сколько снял этот удар»: разница между
    // двумя краями и есть размер удара.
    if (target.ghost > target.fill)
        ui_.rect(r.x, r.y, r.w * target.ghost, r.h, tint(theme::Accent));

    ui_.rect(r.x, r.y, r.w * target.fill, r.h,
             tint(target.fill < 0.3f ? theme::Danger : theme::Hp));

    // Деления фаз — на настоящих порогах, тех же, по которым босс
    // меняет поведение. Считать их «на глаз равными долями» нельзя:
    // разойдясь с bossPhaseFor, они начнут врать ровно в тот момент,
    // когда игрок на них и смотрит.
    for (u8 i = 1; i < target.phases; ++i) {
        const f32 at = (f32)(target.phases - i) / (f32)target.phases;
        ui_.rect(r.x + r.w * at - layout_.dp(1.f), r.y,
                 layout_.dp(2.f), r.h, tint(theme::Ink));
    }

    ui_.rectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::STROKE_DP),
                    tint(theme::Stroke));

    // Имя — внутри полосы, но ПРИЖАТО К ЛЕВОМУ КРАЮ, а не по центру.
    //
    // По центру оно и стояло, пока на HUD не посмотрели. Середина
    // полосы — самое содержательное её место: там граница заливки и
    // следа, то есть ровно размер последнего удара, и там же стоят
    // деления фаз босса. Подложка под именем накрывала и то и
    // другое.
    //
    // Слева она не накрывает ничего: левый край полосы полон, пока
    // цель жива, и имя ложится на ровную заливку.
    if (target.name && target.name[0]) {
        const f32 th = ui_.textHeight(theme::TEXT_LABEL);
        const f32 pad = layout_.dp(theme::SPACE_XS_DP);
        const f32 tx = r.x + pad * 2.f;
        const f32 ty = r.y + (r.h - th) * 0.5f;

        // Тень, а не подложка. Подложка — это непрозрачный
        // прямоугольник, и при низком здоровье цели она снова
        // накрыла бы границу заливки и следа: имя-то не короче, а
        // заливка ужалась. Тень в один пиксель читается так же, но
        // не закрывает собой ничего.
        const f32 off = layout_.dp(1.f);
        ui_.text(target.name, tx + off, ty + off, theme::TEXT_LABEL,
                 tint(withAlpha(theme::Ink, 220)));
        ui_.text(target.name, tx, ty, theme::TEXT_LABEL,
                 tint(theme::TextPrimary));
    }
}

void UiSystem::drawLowHealthEdges() {
    const f32 level = lowHealthLevel(cachedHpPct);
    if (level <= 0.f) return;
    // Три полосы к центру, каждая прозрачнее: ступенчатое затемнение
    // краёв без нового вызова отрисовки — те же прямоугольники интерфейса.
    // Не шире восьмой части меньшей стороны: центр, где идёт бой, свободен.
    // Прозрачность HUD (настройка) его не гасит: это предупреждение.
    const f32 W = (f32)screenW_, H = (f32)screenH_;
    const f32 band = std::min(W, H) * 0.125f;
    const f32 step = band / 3.f;
    static constexpr u8 ALPHA[3] = { 165, 105, 50 };
    for (u32 k = 0; k < 3; ++k) {
        const UiColor c = rgba(0x2A, 0x04, 0x04, (u8)((f32)ALPHA[k] * level + 0.5f));
        const f32 o = step * (f32)k;
        ui_.rect(0.f, o, W, step, c);                       // верх
        ui_.rect(0.f, H - o - step, W, step, c);            // низ
        ui_.rect(o, o + step, step, H - 2.f * (o + step), c);           // лево
        ui_.rect(W - o - step, o + step, step, H - 2.f * (o + step), c); // право
    }
}

void UiSystem::drawHudResources(player::Player& player) {
    struct Bar { f32 pct; UiColor fill; UiColor bed; StrKey label; };
    const Bar bars[3] = {
        { cachedHpPct, cachedHpPct < LOW_HP ? theme::Danger : theme::Hp,
          theme::HpBed, StrKey::Hud_Health },
        { cachedMpPct, theme::Mp, theme::MpBed, StrKey::Hud_Mana },
        { cachedSpPct, theme::Sp, theme::SpBed, StrKey::Hud_Stamina },
    };

    const bool compact = layout_.hudCompact();
    // Подписи — только у полных полос: под меню и на низком экране
    // полосы тонкие (HudLayout::barsThin).
    const bool thin = layout_.barsThin();

    for (u32 i = 0; i < 3; ++i) {
        const Rect r = layout_.resourceBar(i);
        const f32 o = layout_.dp(2.f);
        // Рамка полосы здоровья при малом здоровье — светлая (UXF-003):
        // «опасный» цвет заливки отличался от обычного одним оттенком
        // красного; светлая рамка на тёмном ложе читается и без него.
        const bool lowHp = i == 0 && lowHealthLevel(cachedHpPct) > 0.f;
        ui_.rect(r.x - o, r.y - o, r.w + o * 2.f, r.h + o * 2.f,
                 lowHp ? theme::TextPrimary : hudTint(theme::Ink));
        ui_.rect(r.x, r.y, r.w, r.h, hudTint(bars[i].bed));
        ui_.rect(r.x, r.y, r.w * bars[i].pct, r.h, hudTint(bars[i].fill));
        // Утомление: отрезанный хвост полоски выносливости. Без него
        // полоска просто переставала бы наполняться доверху, и игрок
        // читал бы это как поломку, а не как «ты вымотан».
        if (i == 2 && cachedSpCeil < 0.999f) {
            const f32 cx = r.x + r.w * cachedSpCeil;
            ui_.rect(cx, r.y, r.x + r.w - cx, r.h, hudTint(theme::Ink));
        }
        // Подпись — только в полном столбце: в полоску высотой в
        // восемь точек она не поместится, а цвет и длина говорят то
        // же самое. Читать «HP» игрок, открывший инвентарь, не
        // нанимался.
        // Ступень — самая крупная, что встаёт в высоту полосы с
        // пикселем воздуха сверху и снизу.
        if (!thin) {
            const char* bl = T(bars[i].label);
            const f32 bs = ui_.fitScale(bl, r.w, theme::TEXT_LABEL,
                                        r.h - layout_.dp(2.f));
            ui_.text(bl, r.x + layout_.dp(theme::SPACE_XS_DP),
                     r.y + (r.h - ui_.textHeight(bs)) * 0.5f,
                     bs, theme::TextPrimary);
        }
    }

    // ---- Воздух ----
    //
    // Показывается только под водой: полной полоске на экране делать
    // нечего, а пустеющая — единственное, что скажет игроку, зачем
    // всплывать.
    if (cachedAirPct < 0.999f && !compact) {
        const Rect r = layout_.airBar();
        const f32 o = layout_.dp(2.f);
        ui_.rect(r.x - o, r.y - o, r.w + o * 2.f, r.h + o * 2.f,
                 hudTint(theme::Ink));
        ui_.rect(r.x, r.y, r.w, r.h, hudTint(theme::MpBed));
        ui_.rect(r.x, r.y, r.w * cachedAirPct, r.h,
                 hudTint(cachedAirPct < 0.25f ? theme::Danger : theme::Mp));
        const f32 as = ui_.fitScale(T(StrKey::Hud_Air), r.w, theme::TEXT_LABEL,
                                    r.h - layout_.dp(2.f));
        ui_.text(T(StrKey::Hud_Air), r.x + layout_.dp(theme::SPACE_XS_DP),
                 r.y + (r.h - ui_.textHeight(as)) * 0.5f,
                 as, theme::TextPrimary);
    }

    // Золото под меню не печатается: инвентарь и торговля показывают
    // его сами, и две одинаковые цифры в разных углах — лишний
    // вопрос «почему их две».
    if (auto* wal = compact ? nullptr : player.wallet()) {
        char goldBuf[32];
        wal->format(goldBuf, sizeof(goldBuf));
        const Rect g = layout_.goldLine();
        ui_.text(goldBuf, g.x,
                 g.y + (g.h - ui_.textHeight(theme::TEXT_LABEL)) * 0.5f,
                 theme::TEXT_LABEL, theme::Accent);
    }
}

void UiSystem::drawResonanceBar(player::Player& player) {
    const auto& res = player.resonance;
    const Rect r = layout_.resonanceBar();
    const float bw = r.w;
    const float bh = r.h;
    const float bx = r.x;
    const float by = r.y;
    const float pad = layout_.dp(2.f);

    ui_.rect(bx - pad, by - pad, bw + pad * 2.f, bh + pad * 2.f,
             hudTint(COL_BLACK));
    ui_.rect(bx, by, bw, bh, hudTint(rgba(40,20,60,255)));

    UiColor fillColor = rgba(140, 90, 220, 255);
    if (res.stack >= combat::RESONANCE_MAX_STACKS)
        fillColor = rgba(255, 200, 60, 255);
    else if (res.stack >= 3)
        fillColor = rgba(200, 100, 240, 255);

    ui_.rect(bx, by, bw * res.fill(), bh, hudTint(fillColor));
    // Удар, поднявший шкалу, — вспышкой её заполненной части (ROADMAP
    // 3.4.1, раздел 10): шкала откликается на каждый удар, а не только
    // на новую ступень.
    if (res.recentHitFlash > 0.f) {
        const f32 k = std::clamp(res.recentHitFlash / combat::RESONANCE_HIT_FLASH_S, 0.f, 1.f);
        ui_.rect(bx, by, bw * res.fill(), bh, hudTint(withAlpha(COL_WHITE, (u8)(k * 120.f))));
    }

    // Деления — на АБСОЛЮТНЫХ отметках ступеней, а не на равных долях
    // полосы. У игрока с «Resonance Master» потолок выше, ступени
    // остаются там же, и хвост за пятым делением — это запас: он
    // утекает первым и держит ступень дольше.
    const f32 perStack = combat::RESONANCE_MAX /
                         (f32)combat::RESONANCE_MAX_STACKS;
    const f32 span = std::max(1.f, res.maxValue);
    for (i32 i = 1; i <= combat::RESONANCE_MAX_STACKS; ++i) {
        const f32 at = perStack * (f32)i / span;
        if (at >= 0.999f) continue;
        ui_.rect(bx + bw * at - layout_.dp(1.f), by, layout_.dp(2.f), bh,
                 hudTint(COL_BLACK));
    }
    // Подпись — как и у остальных полос, только в полном столбце: в
    // полоску высотой в восемь точек она не помещается и лезет
    // наружу, а делений Резонанса и так достаточно, чтобы прочитать
    // его одним взглядом.
    //
    // Под подписью — полупрозрачная подложка (VIS-008): подпись шире
    // первого деления, и чёрная черта второго шла прямо по буквам.
    // Заполнение сквозь подложку видно, только темнее.
    if (!layout_.hudCompact()) {
        const char* lbl = T(StrKey::Hud_Resonance);
        const f32 lx = bx + layout_.dp(theme::SPACE_XS_DP);
        const f32 rs = ui_.fitScale(lbl, bw - (lx - bx) * 2.f, theme::TEXT_LABEL,
                                    bh - layout_.dp(2.f));
        const f32 lw = ui_.textWidth(lbl, rs);
        const f32 lp = layout_.dp(2.f);
        ui_.rect(lx - lp, by, std::min(lw + lp * 2.f, bx + bw - (lx - lp)), bh,
                 hudTint(withAlpha(COL_BLACK, 150)));
        ui_.text(lbl, lx, by + (bh - ui_.textHeight(rs)) * 0.5f, rs, hudTint(COL_WHITE));
    }

    // «Финишер готов» — тому, кто его получил: в первом бою шкала
    // наполняется, а финишера ещё нет («Первые пять минут»), и подпись
    // звала бы к кнопке, которой нет. Золото полной шкалы остаётся —
    // оно про шкалу, а не про кнопку.
    auto* reg = player.registryHandle();
    const auto* ab = reg ? reg->get<progression::Abilities>(player.entity()) : nullptr;
    if (res.finisherReady && ab && ab->has(progression::ABILITY_FINISHER)) {
        // Экранной кнопки нет (компьютер, геймпад) — подпись называет,
        // чем бить: иначе финишер там не найти (поручение автора 19
        // октября 2026).
        std::string txt = T(StrKey::Hud_FinisherReady);
        if (!padOnHud_) {
            const std::string how = controlLabel(controls::Action::Finisher);
            if (!how.empty()) txt += " — " + how;
        }
        const float tw = ui_.textWidth(txt.c_str(), theme::TEXT_LABEL);
        ui_.text(txt.c_str(), bx + bw - tw, by - layout_.dp(theme::SPACE_L_DP),
                 theme::TEXT_LABEL, hudTint(rgba(255, 220, 60, 255)));
    }
}

void UiSystem::drawStatusIcons(player::Player& player) {
    const auto& se = player.statuses;
    u32 slot = 0;

    auto icon = [&](UiColor c, const char* label) {
        if (slot >= HudLayout::STATUS_ICONS) return;
        const Rect r = layout_.statusIcon(slot++);
        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), hudTint(c));
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), layout_.dp(theme::STROKE_DP),
                        hudTint(COL_BLACK));
        // Четыре буквы в квадрате 24 dp: подпись ужимается под него,
        // иначе «FROST» с крупным шрифтом вылезает за рамку.
        const f32 fs = ui_.fitScale(label, r.w - layout_.dp(2.f) * 2.f,
                                    theme::TEXT_CAPTION);
        const float tw = ui_.textWidth(label, fs);
        const float th = ui_.textHeight(fs);
        ui_.text(label, r.x + (r.w - tw) * 0.5f, r.y + (r.h - th) * 0.5f,
                 fs, hudTint(COL_WHITE));
    };

    if (se.burnTime > 0.f)   icon(rgba(220, 100, 40, 220), cfg::tr("FIRE"));
    // Подписи — не длиннее четырёх букв на обоих языках: на 640x360
    // квадрат значка — 24 пикселя, и пять букв даже пикселем шрифта
    // (29 пикселей) в него не входят. «FROST», «ОГОНЬ», «МОРОЗ» и
    // «ОГЛУШ» вылезали за рамку.
    // Замедляет игрока удар слизня (3.2.7) — «клей», а не холод.
    if (se.slowTime > 0.f)   icon(rgba(110, 170, 150, 220), cfg::tr("GLUE"));
    if (se.stunTime > 0.f)   icon(rgba(240, 220, 80, 220), cfg::tr("STUN"));
    if (se.poisonTime > 0.f) icon(rgba(120, 220, 80, 220), cfg::tr("POIS"));
}

void UiSystem::drawHotbar(player::Player& player) {
    // Ячеек В ДАННЫХ девять — это формат сохранения. На экране их
    // столько, сколько помещается при размере касания не ниже 48 dp:
    // на телефоне пять, на планшете все девять. Остальные достаются
    // из инвентаря.
    const u32 shown = layout_.hotbarVisibleSlots();

    auto* inv = player.inventory();
    const u8 active = inv ? inv->activeHotbar : 0;

    // Форма пояса — своя (И15): дуга, выбранная поднята и крупнее,
    // под ней полоска акцента, номер — над ячейкой; на узком экране
    // под пальцем — плоский ряд (HudLayout::hotbarRaised).
    // Выбранная рисуется последней: подросшая, она не уходит под
    // соседей.
    auto drawSlot = [&](u32 i) {
        const bool isActive = (i == (u32)active);
        const Rect r = layout_.hotbarSlot(i, isActive);

        // Ячейка — кнопка, но только поверх чистого HUD: под меню пояс
        // лишь виден.
        bool pressed = false;
        if (screen == Screen::Hud) {
            const int idx = ui_.pushInteractiveRect(layout_.hotbarHit(i), [this, i]() {
                player::ScreenAction a; a.kind = player::ScreenActionKind::TapHotbar; a.slot = i;
                act(a);
            });
            pressed = ui_.isInteractivePressed(idx);
        }

        const f32 cut = layout_.dp(theme::CHAMFER_CELL_DP);
        ui_.cutRect(r.x, r.y, r.w, r.h, cut,
                 hudTint(pressed ? theme::AccentPressed
                                 : (isActive ? theme::PanelRaised : theme::Panel)));
        // Выбранная отличается не только цветом: поднята, крупнее и
        // подчёркнута — признак формой, а не толщиной рамки.
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, cut, layout_.dp(theme::STROKE_DP),
                           hudTint(theme::Stroke));
        if (isActive) {
            const Rect m = layout_.hotbarActiveMark(i);
            ui_.rect(m.x, m.y, m.w, m.h, hudTint(theme::Accent));
        }

        if (inv) {
            auto& st = inv->at(items::INV_HOTBAR_OFFSET + i);
            if (!st.empty()) {
                const f32 pad = layout_.dp(theme::SPACE_XS_DP);
                drawItemIcon(st, r.x + pad, r.y + pad, r.w - pad * 2.f, false);
            }
        }

        // Номер — над ячейкой; в плоском поясе его нет: там играют
        // пальцем, и клавиш 1–9 под рукой нет.
        if (!layout_.hotbarRaised()) return;
        char num[4];
        std::snprintf(num, sizeof(num), "%u", (unsigned)(i + 1));
        const f32 nh = ui_.textHeight(theme::TEXT_CAPTION);
        const f32 nw = ui_.textWidth(num, theme::TEXT_CAPTION);
        ui_.text(num, r.x + (r.w - nw) * 0.5f,
                 r.y - layout_.dp(theme::SPACE_XS_DP) - nh,
                 theme::TEXT_CAPTION, isActive ? theme::Accent : theme::TextSecondary);
    };
    for (u32 i = 0; i < shown; ++i)
        if (i != (u32)active) drawSlot(i);
    if ((u32)active < shown) drawSlot(active);

    // Пока идёт подбор — над поясом подобранное, подпись подождёт.
    pickupFeedRect_ = Rect{};
    pickupFeedShown_ = 0;
    if (!pickups_.empty() && !layout_.hudCompact()) {
        drawPickupFeed();
        return;
    }
    const Rect hb = layout_.hotbar();
    if (const char* caption = hotbarCaption(inv, player.equipped)) {
        const f32 tw = ui_.textWidth(caption, theme::TEXT_LABEL);
        ui_.text(caption, hb.x + hb.w * 0.5f - tw * 0.5f,
                 hb.y - layout_.dp(theme::SPACE_L_DP),
                 theme::TEXT_LABEL, theme::TextPrimary);
    }
}

// Подпись над поясом — имя предмета в выбранной ячейке: её значок
// подсвечен, и имя обязано быть его.
//
// Прежде здесь стояло имя оружия в руке. Взяв кирку или хлеб, игрок
// читал над ними «Iron Sword», а после смены оружия подсвеченная
// ячейка показывала прежний клинок под именем нового: взятое оружие
// уходит в руку, прежнее ложится на его место.
const char* hotbarCaption(const items::Inventory* inv,
                          const combat::EquippedWeapon& hand) {
    if (inv) {
        const auto& st = inv->activeSlot();
        if (!st.empty() && items::items().get(st.itemId).name)
            return items::items().name(st.itemId);
    }
    // Пустая рука подписи не заслуживает: «Кулаки» над пустым поясом
    // висели бы всё начало игры и не говорили бы ничего.
    if (hand.weaponId == combat::WEAPON_NONE) return nullptr;
    const auto& wdef = combat::weapons().get(hand.weaponId);
    return wdef.name ? cfg::tr(wdef.name) : nullptr;
}

// ============================================================
// Текущая цель на HUD
// ============================================================
//
// Чтобы узнать, что делать, приходилось открывать журнал — а журнал
// показывал только ЧИСЛО активных заданий. Строка на HUD отвечает на
// этот вопрос, не прерывая игру.
// ============================================================
// Откуда бьют
// ============================================================
//
// Полоса цели отвечает на вопрос «кого бью я». На «кто бьёт меня»
// не отвечало ничто: обзор на телефоне узкий, и удар со спины игрок
// читал только по убывающей полоске здоровья — то есть узнавал о
// нём последним и не знал, куда повернуться.
//
// Дуга по краю свободного центра, а не стрелка и не мигание всего
// экрана: направление читается мгновенно, место занято ровно то,
// которое игра и так держит пустым, а сила удара видна по толщине и
// яркости — слабый укус и удар в половину здоровья обязаны
// различаться.
/// Куда идти за оставленным на месте гибели.
///
/// В воксельном мире ночью место гибели не найти: примет нет, а
/// узелок размером с блок. Поэтому — указатель на краю круга, тем
/// же углом, каким считается направление удара.
///
/// Отдельного поля «где я умер» нет: узелок и есть эта память.
/// Ищется он по признаку «ждёт» — истлевающие выпавшие предметы
/// таким не помечены, и указатель на них не наводится.
void UiSystem::drawLostGoldMark(player::Player& player) {
    auto* reg = player.registryHandle();
    if (!reg) return;
    const auto* tf = reg->get<ecs::Transform>(player.entity());
    if (!tf) return;

    // Свой узелок один: новая смерть сжигает прежний (DeathCost). Ищется
    // всё же ближайший — так указателю не важно, сколько их. Добыча
    // босса и клад тоже ждут, но указатель ведёт к узелку, и к своему
    // (INTEG-005).
    const u64 self = reg->stableId(player.entity());
    const glm::vec3* best = nullptr;
    f32 bestD2 = 0.f;
    auto& pool = reg->pool<items::ItemPickup>();
    for (usize i = 0; i < pool.size(); ++i) {
        const ecs::Entity e = pool.entityAt((u32)i);
        const auto* pk = pool.get(e);
        if (!pk || pk->deathOf == 0 || pk->deathOf != self) continue;
        const auto* ptf = reg->get<ecs::Transform>(e);
        if (!ptf) continue;
        const glm::vec3 d = ptf->position - tf->position;
        const f32 d2 = glm::dot(d, d);
        if (!best || d2 < bestD2) { best = &ptf->position; bestD2 = d2; }
    }
    if (!best) return;

    // Пришёл — указатель не нужен: узелок виден глазами и вот-вот
    // подберётся сам.
    if (bestD2 < 4.f) return;

    const f32 cx = (f32)screenW_ * 0.5f;
    const f32 cy = (f32)screenH_ * 0.5f;
    const f32 radius = layout_.hurtRingRadius();
    const f32 size   = layout_.hurtRingThickness();

    const f32 a = combat::hurtAngle(tf->position, viewYaw_, *best);
    const f32 px = cx + std::sin(a) * radius;
    const f32 py = cy - std::cos(a) * radius;

    ui_.rect(px - size * 0.5f, py - size * 0.5f, size, size,
             rgba(255, 220, 100, 210));
}

void UiSystem::drawHurtMarks(player::Player& player) {
    auto* reg = player.registryHandle();
    if (!reg) return;
    const auto* hm = reg->get<combat::HurtMarks>(player.entity());
    const auto* tf = reg->get<ecs::Transform>(player.entity());
    if (!hm || !tf) return;

    const f32 cx = (f32)screenW_ * 0.5f;
    const f32 cy = (f32)screenH_ * 0.5f;
    const f32 radius = layout_.hurtRingRadius();
    const f32 thick  = layout_.hurtRingThickness();

    for (const combat::HurtMark& m : hm->marks) {
        if (m.life <= 0.f) continue;

        const f32 fade = m.life / combat::HurtMarks::LIFETIME;
        const f32 a = combat::hurtAngle(tf->position, viewYaw_, m.from);

        // Дуга набирается короткими отрезками: своего примитива для
        // дуги у этого интерфейса нет, а заводить его ради одного
        // места — лишняя сущность.
        // Сегментов столько, чтобы квадраты перекрывались: при
        // семи между ними оставались просветы, и дуга читалась как
        // пунктир. Дуга должна быть дугой.
        constexpr u32 SEGMENTS = 13;
        const f32 half = ui::HudLayout::HURT_ARC_HALF;
        const f32 step = (half * 2.f) / (f32)SEGMENTS;
        const f32 grow = thick * (0.6f + 0.8f * m.weight);

        for (u32 i = 0; i < SEGMENTS; ++i) {
            const f32 ang = a - half + step * ((f32)i + 0.5f);
            // Экранные координаты: угол ноль — вверх (прямо перед
            // игроком), вправо — положительный.
            const f32 px = cx + std::sin(ang) * radius;
            const f32 py = cy - std::cos(ang) * radius;
            // К краям дуга сходит на нет — так она читается как
            // направление, а не как отрезок стены.
            const f32 w = grow * (0.45f + 0.55f * std::cos(
                              (ang - a) / half * 1.5707963f));
            const u8 alpha = (u8)(255.f * fade *
                                  (0.45f + 0.55f * m.weight));
            ui_.rect(px - w * 0.5f, py - w * 0.5f, w, w,
                     withAlpha(theme::Danger, alpha));
        }
    }
}

void UiSystem::drawQuestTracker(player::Player& player) {
    // Блок текущего задания — он же вход в журнал: касание открывает
    // журнал. Отдельной большой кнопки у журнала нет: цель задания и
    // так на экране, и ткнуть в неё — самый короткий путь к деталям.
    questTrackerW_ = 0.f;
    const Rect r = questTrackerRect();
    const f32 pad = layout_.dp(theme::SPACE_S_DP);

    const quests::Quest* q = nullptr;
    auto* log = player.questLog();
    auto* reg = player.registryHandle();
    if (log && reg) {
        for (auto e : log->activeQuests) {
            if (auto* c = reg->get<quests::Quest>(e)) { q = c; break; }
        }
    }
    std::string title = q ? quests::questTitle(*q) : std::string();
    const std::string rest = q ? questTrackerLine(player, *q) : std::string();
    auto lineOf = [&](const std::string& t) { return rest.empty() ? t : t + " — " + rest; };
    std::string line = lineOf(title);

    // Заданий нет — остаётся короткая подпись «журнал»: журнал хранит
    // и сданные задания, и без неё он был бы недостижим до первого
    // нового. Ширина — по подписи, а не по столбцу: пустое место не
    // должно ловить касания, предназначенные джойстику.
    //
    // Есть задание — по строке цели, шире столбца, если ей там тесно:
    // до questTrackerReach и не на экранные кнопки (Н4). Строку читают
    // на ходу — сокращать её, когда рядом пусто, незачем. Не встаёт и
    // там — сперва уходит слово-тип: «Дерево — 5/8» вместо «Поставка:
    // Дерево — 5/8» (решение автора 23 октября 2026); полное название —
    // в журнале, куда ведёт касание.
    Rect hit = r;
    if (title.empty()) {
        const char* lbl = T(StrKey::Menu_Quests);
        hit.w = std::min(r.w, std::max(ui_.textWidth(lbl, theme::TEXT_LABEL) + pad * 2.f,
                                       layout_.dp(theme::TOUCH_REGULAR_DP) * 1.5f));
    } else {
        Rect reach = layout_.questTrackerReach();
        reach.h = r.h;
        const Rect free = clearOfTouchButtons(reach, pad);
        const f32 room = std::max(r.w, layout_.mirrored()
                                           ? (r.x + r.w) - std::min(r.x, free.x)
                                           : std::max(r.x + r.w, free.x + free.w) - r.x);
        // Пиксель запаса: ширина текста и поля складываются в дробях, и
        // впритык строка ужималась на ступень.
        auto need = [&](const std::string& l) {
            return ui_.textWidth(l, theme::TEXT_LABEL) + pad * 2.f + 1.f;
        };
        if (need(line) > room) {
            const std::string brief = quests::questShortTitle(*q);
            if (brief != title) { title = brief; line = lineOf(title); }
        }
        const f32 w = std::clamp(need(line), r.w, room);
        if (layout_.mirrored()) hit.x = r.x + r.w - w;
        hit.w = w;
        questTrackerW_ = w;
    }

    const int idx = ui_.pushInteractiveRect(hit, [this]() {
        openScreen(Screen::QuestLog);
    });
    const bool pressed = ui_.isInteractivePressed(idx);

    // Подложка — чтобы блок читался нажимаемым, но тише полос: это
    // подсказка, а не кнопка меню.
    ui_.rect(hit.x, hit.y, hit.w, hit.h,
             hudTint(withAlpha(pressed ? theme::Accent : theme::Panel,
                               pressed ? theme::ALPHA_HUD : QUEST_BLOCK_ALPHA)));
    ui_.rect(hit.x, hit.y, layout_.dp(theme::STROKE_SELECTED_DP), hit.h,
             hudTint(theme::Accent));

    const f32 tx = hit.x + pad;
    if (title.empty()) {
        const f32 es = ui_.fitScale(T(StrKey::Menu_Quests), hit.w - pad * 2.f,
                                    theme::TEXT_LABEL, hit.h - pad * 2.f);
        ui_.text(T(StrKey::Menu_Quests), tx,
                 hit.y + (hit.h - ui_.textHeight(es)) * 0.5f, es,
                 hudTint(pressed ? theme::Ink : theme::TextSecondary));
        return;
    }

    // Одна строка цели (3.3.4, шаг 6; решение автора 21 октября 2026,
    // две строки — отклонены): название, счёт, у задания с местом —
    // сторона света от игрока, на ходу. Самой крупной ступенью до
    // подписи, что встаёт в блок: читать её приходится на ходу. Мельче —
    // до служебного текста, но не мельче трёх пятых подписи: пиксельный
    // шрифт мельчает ступенями, и на низкой плотности ступень вниз —
    // вдвое, строка читалась бы с трудом. Не встаёт и так — ужимается
    // название: счёт и сторона нужнее на ходу, а полное название — в
    // журнале, куда ведёт касание.
    const f32 textW = hit.x + hit.w - pad - tx;
    const f32 maxH = hit.h - pad * 2.f;
    const UiColor main = hudTint(pressed ? theme::Ink
                                         : (q->isComplete() ? theme::Success : theme::TextPrimary));
    const f32 labelPx = ui_.glyphPx(theme::TEXT_LABEL);
    const f32 floorPx = std::max(ui_.glyphPx(theme::TEXT_CAPTION), std::ceil(labelPx * 0.6f));
    const f32 ts = ui_.fitScale(line, textW, theme::TEXT_LABEL, maxH);
    std::string shown = fitText(line, textW, ts);
    f32 s = ts;
    if (!rest.empty() && ui_.glyphPx(ts) < floorPx) {
        // Ступень, что даёт floorPx: доля подписи (ширина строки линейна
        // по пикселю шрифта).
        const f32 fs = ui_.fitScale(rest, textW, theme::TEXT_LABEL * floorPx / labelPx, maxH);
        const std::string tail = " — " + rest;
        const f32 tailW = ui_.textWidth(tail, fs);
        if (ui_.glyphPx(fs) >= floorPx && tailW < textW * 0.75f) {
            shown = fitText(title, textW - tailW, fs) + tail;
            s = fs;
        }
    }
    ui_.text(shown, tx, hit.y + (hit.h - ui_.textHeight(s)) * 0.5f, s, main);
}

void UiSystem::drawSignCaption() {
    // Тем же местом, что подсказка, но без нажатия: указатель читают,
    // с ним ничего не делают, и касание идёт в игру (3.3.4, шаг 7.1).
    drawPromptCaption(cfg::tr("Signpost"), lookSign);
}

void UiSystem::drawPromptCaption(const char* head, const std::string& body) {
    const Rect r = layout_.interactPrompt();
    ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
                withAlpha(theme::Panel, theme::ALPHA_HUD));
    const f32 hs = ui_.fitScale(head, r.w - layout_.dp(theme::SPACE_S_DP) * 2.f, theme::TEXT_LABEL);
    const f32 lw = ui_.textWidth(head, hs);
    ui_.text(head, r.x + (r.w - lw) * 0.5f, r.y + layout_.dp(theme::SPACE_S_DP),
             hs, theme::TextSecondary);
    // Влезает основным кеглем — одной строкой; нет — переносом кеглем
    // Label, не мельче (§9: что обязан прочесть — не мельче Label):
    // причина отказа длиннее названия указателя.
    const f32 avail = r.w - layout_.dp(theme::SPACE_S_DP) * 2.f;
    const f32 bottom = r.y + r.h - layout_.dp(theme::SPACE_S_DP);
    if (ui_.textWidth(body, theme::TEXT_BODY) <= avail) {
        const f32 nw = ui_.textWidth(body, theme::TEXT_BODY);
        ui_.text(body, r.x + (r.w - nw) * 0.5f, bottom - ui_.textHeight(theme::TEXT_BODY), theme::TEXT_BODY,
                 theme::TextPrimary);
        return;
    }
    std::vector<std::string> lines = ui_.wrappedLines(body, avail, theme::TEXT_LABEL);
    if (lines.size() > 2) lines.resize(2);
    const f32 step = ui_.textHeight(theme::TEXT_LABEL) + layout_.dp(2.f);
    f32 y = bottom - step * (f32)lines.size() + layout_.dp(2.f);
    for (const std::string& l : lines) {
        const f32 lw2 = ui_.textWidth(l, theme::TEXT_LABEL);
        ui_.text(l, r.x + (r.w - lw2) * 0.5f, y, theme::TEXT_LABEL, theme::TextPrimary);
        y += step;
    }
}

std::string UiSystem::questTrackerLine(player::Player& player, const quests::Quest& q) const {
    std::string line;
    // «Защити» в бою — сколько ещё держаться, а не куда идти: он и так
    // на месте.
    if (q.tmpl.type == quests::QuestType::Defend && q.isActive() &&
        q.defendStage == quests::DEFEND_UNDER_ATTACK)
        return cfg::trf("Beasts! Hold out: %d s.", (int)std::ceil(q.defendTimer));
    // Счёт — где есть что считать: у «дойди» и «откопай» он 0 / 1 и
    // ничего не говорит, у «отстой» — секунды, их видно в журнале.
    const bool counts = q.tmpl.type == quests::QuestType::Kill ||
                        q.tmpl.type == quests::QuestType::Collect;
    if (counts) {
        char prog[32];
        std::snprintf(prog, sizeof(prog), "%d/%d", (int)q.progress, (int)q.tmpl.requiredCount);
        line += prog;
    }
    if (!world_ || q.isComplete() || !map::questHasPlace(q)) return line;
    // Сторона — та же, что в журнале: пока места не видел — к середине
    // его области, в области — «где-то здесь» (map/place_words.h).
    auto* reg = player.registryHandle();
    const map::KnownMap* km = reg ? reg->get<map::KnownMap>(player.entity()) : nullptr;
    const glm::vec3 feet = player.controller.state().position;
    map::Place p{};
    const char* where = "";
    if (map::questPlace(q, world_->seed(), world_->generator(), p)) {
        where = map::placeHeading(p, km, feet);
        if (!*where) where = "around here";
    } else {
        const glm::ivec3 t = q.tmpl.targetLocation;
        where = map::compassDir((f32)t.x + 0.5f - feet.x, (f32)t.z + 0.5f - feet.z);
    }
    if (!line.empty()) line += ", ";
    line += cfg::tr(where);
    return line;
}

} // namespace ui
