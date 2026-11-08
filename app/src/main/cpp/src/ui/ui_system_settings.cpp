/**
 * @file ui_system_settings.cpp
 * @brief Интерфейс, UiSystem: настройки: вкладки и строки.
 */
#include "ui_system_internal.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace ui {

namespace {

/// Подписи строк всех вкладок настроек: по ним — одна ступень шрифта
/// на все (drawSettingsScreen) и самая узкая колонка (settingsLayout).
constexpr StrKey SETTINGS_LABELS[] = {
    StrKey::Settings_CameraSens,   StrKey::Settings_InvertX,
    StrKey::Settings_InvertY,      StrKey::Settings_JoystickLeft,
    StrKey::Settings_JoystickRadius, StrKey::Settings_JoystickDeadzone,
    StrKey::Settings_JoystickOpacity, StrKey::Settings_ButtonScale,
    StrKey::Settings_ButtonOpacity, StrKey::Settings_ButtonLayout,
    StrKey::Binds_Title,
    StrKey::Settings_UiScale,      StrKey::Settings_UiOpacity,
    StrKey::Settings_ShowFps,      StrKey::Settings_ShowCoordinates,
    StrKey::Settings_ShowTargetOutline, StrKey::Settings_Fullscreen,
    StrKey::Settings_Minimap,
    StrKey::Settings_Master,       StrKey::Settings_Music,
    StrKey::Settings_Sfx,          StrKey::Settings_Language,
    StrKey::Settings_Autosave,     StrKey::Settings_AutosaveInterval,
    StrKey::Settings_Logging,      StrKey::Settings_ViewDistance,
    StrKey::Gfx_Preset,            StrKey::Gfx_AutoTune,
    StrKey::Gfx_Fov,
    StrKey::Gfx_RenderScale,       StrKey::Gfx_Vsync,
    StrKey::Gfx_Brightness,        StrKey::Gfx_DynamicRes,
    StrKey::Gfx_Vegetation,        StrKey::Gfx_VegetationAnim,
    StrKey::Gfx_Sky,               StrKey::Gfx_Particles,
    StrKey::Gfx_Ao,                StrKey::Gfx_Lights,
    StrKey::Gfx_Shadows,           StrKey::Gfx_AntiAliasing,
    StrKey::Gfx_EntityDistance,    StrKey::Gfx_ObjectDetail,
    StrKey::Gfx_FloraFar,          StrKey::Gfx_ShadowFlora,
    StrKey::Gfx_LodDistance,       StrKey::Gfx_HeavyLoad,
    StrKey::Gfx_HeavyLoadOn,       StrKey::Gfx_HeavyFarView,
    StrKey::Gfx_HeavyFullDetail,   StrKey::Gfx_HeavyLiveWater,
    StrKey::Gfx_HeavyWideWorld,
};

} // namespace

Rect UiSystem::settingsTabRect(u32 index) const {
    return layout_.menuTab(index, (u32)SettingsTab::Count);
}

u32 settingsRowCount(SettingsTab tab, bool desktop) {
    switch (tab) {
        // Чувствительность, две инверсии, левша, радиус, мёртвая зона,
        // прозрачность стика, размер и прозрачность кнопок, вход в
        // редактор раскладки и в «Клавиши и кнопки» (К5, W4).
        case SettingsTab::Input:  return 11u;
        // Масштаб, прозрачность, кадры в секунду, координаты, рамка
        // цели (3.3.5), миникарта (3.3.9), вход в окно отладки; на
        // компьютере — ещё полный экран (К5, W5).
        case SettingsTab::Ui:     return 7u + (desktop ? 1u : 0u);
        case SettingsTab::Audio:  return 3u;
        // Язык, тряска камеры, автосейв, его интервал, журнал; снимок
        // мира и слои генерации — кнопками. Правовая информация — в
        // главном меню.
        case SettingsTab::Game:   return 7u;
        case SettingsTab::Render: return (u32)GfxRow::Count;
        default:                  return 0u;
    }
}

SettingsLayout UiSystem::settingsLayout() const {
    SettingsLayout L;
    // Под вкладками — панель строк; кнопка сброса — в строке
    // заголовка, слева от закрытия. Она стояла в пикселях от низа
    // экрана (высота − 90) и садилась на нижнюю рамку панели, а
    // внизу под ней отнимала у строк целый ряд высоты — на 1280x720
    // в колонку помещалось две строки, и колонок выходило шесть,
    // по сто восемьдесят точек: подписи ложились на ползунки.
    //
    // Ширина — не меньше подписи: на 640x360 «RESET TO DEFAULTS» в
    // 220 точках ужималась до пикселя шрифта, семи пикселей высотой.
    // Больше половины строки заголовка titleAction всё равно не даст.
    const f32 resetNeedDp =
        (ui_.textWidth(T(StrKey::Settings_ResetAll), theme::TEXT_BODY)
         + layout_.dp(theme::SPACE_M_DP) * 2.f) / layout_.dp(1.f);
    L.resetAll = layout_.titleAction(std::max(RESET_W_DP, resetNeedDp));
    L.panel  = layout_.menuBelowTabs();
    L.rowH   = layout_.dp(theme::TOUCH_REGULAR_DP);
    L.rowGap = layout_.dp(theme::SPACE_S_DP);
    L.pad    = layout_.dp(theme::PANEL_PAD_DP);
    L.colGap = layout_.dp(theme::SPACE_L_DP);

    // Вкладка «Управление» содержит двенадцать строк: в один столбец
    // это 938 точек, а дно панели на экране 1280x720 — 680. Последние
    // четыре настройки были недостижимы, прокрутки у настроек нет.
    // Колонок столько, сколько нужно, чтобы всё поместилось.
    const f32 availH = L.panel.h - L.pad * 2.f;
    const f32 innerW = L.panel.w - L.pad * 2.f;
    const u32 fitRows = std::max(1u, (u32)((availH + L.rowGap) / (L.rowH + L.rowGap)));

    // Ширина колонки зависит от их числа, а оно — от вкладки; берём
    // худший случай, чтобы колонки не прыгали между вкладками.
    //
    // Колонок столько, чтобы всё встало без прокрутки, — но не уже
    // SETTINGS_COL_MIN_DP. Не хватило ширины — колонки длиннее
    // панели, и они листаются.
    //
    // И не шире SETTINGS_COL_MAX_DP: где места много (планшет,
    // монитор), колонок больше, а не строки длиннее — подпись и её
    // значение стоят рядом, а не по краям экрана.
    //
    // И не уже самой длинной подписи на ступени Label: подписи настроек
    // обязательны к чтению, и мельче Label их не ужимать (UI_DESIGN_SYSTEM.md,
    // §9). При крупном интерфейсе строк по высоте влезало меньше,
    // колонок выходило больше, и подписи всех вкладок мельчали — мельче,
    // чем без увеличения (ROADMAP 4.2). Лучше листать.
    f32 labelNeed = 0.f;
    for (StrKey k : SETTINGS_LABELS)
        labelNeed = std::max(labelNeed, ui_.textWidth(T(k), theme::TEXT_LABEL));
    const u32 maxRows   = settingsRowCount(SettingsTab::Input);
    const f32 minColW   = std::max(layout_.dp(SETTINGS_COL_MIN_DP),
                                   labelNeed + layout_.dp(theme::SPACE_M_DP) * 2.f);
    const f32 maxColW   = layout_.dp(SETTINGS_COL_MAX_DP);
    const u32 widthCols = std::max(1u, (u32)((innerW + L.colGap) / (minColW + L.colGap)));
    const u32 needCols  = (maxRows + fitRows - 1) / fitRows;
    const u32 wideCols  = (u32)std::ceil((innerW + L.colGap) / (maxColW + L.colGap));
    const u32 colCount  = std::max(1u, std::min(std::max(needCols, wideCols), widthCols));
    L.perCol = (maxRows + colCount - 1) / colCount;
    L.colW = (innerW - L.colGap * (f32)(colCount - 1)) / (f32)colCount;
    L.view = { L.panel.x + L.pad, L.panel.y + L.pad, innerW, availH };
    L.scroll = settingsScroll.offset;

    // Высота — по самой высокой вкладке, если все влезают: на
    // планшете и мониторе строки занимали верхнюю треть панели, а
    // под ними до низа экрана стоял пустой лист. Одна высота на все
    // вкладки — окно не прыгает, когда их листают.
    {
        SettingsLayout probe = L;
        probe.scroll = 0.f;
        const GraphicsTabLayout G = graphicsTabLayoutFor(probe);
        const f32 need = std::max(L.contentHeight(maxRows), G.contentH + G.fixedH);
        if (need < availH) {
            L.panel.h = need + L.pad * 2.f;
            L.view.h  = need;
        }
    }

    return L;
}

void UiSystem::drawSettingsScreen(player::Player& /*player*/) {
    // Подложка — по вкладкам и панели: панель бывает ниже области.
    {
        const Rect a = layout_.menuArea();
        const SettingsLayout S = settingsLayout();
        const Rect fit{ a.x, a.y, a.w, S.panel.y + S.panel.h - a.y };
        drawMenuBackdrop(T(StrKey::Settings_Title), &fit);
    }

    drawCloseButton([this]() { closeToPrevious(); });

    // Табы
    const char* tabNames[(u32)SettingsTab::Count] = {
        T(StrKey::Settings_Input),
        T(StrKey::Settings_Ui),
        T(StrKey::Settings_Audio),
        T(StrKey::Settings_Game),
        T(StrKey::Settings_Render),
    };

    for (u32 i = 0; i < (u32)SettingsTab::Count; ++i) {
        const Rect r = settingsTabRect(i);
        const bool active = ((u32)settingsTab == i);
        const int idx = ui_.pushInteractiveRect(r, [this, i]() {
            settingsTab = (SettingsTab)i;
        });
        const bool pressed = ui_.isInteractivePressed(idx);
        ui_.cutRect(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP),
                 pressed ? theme::Accent
                         : (active ? theme::PanelRaised : theme::Panel));
        // Активная — подчёркиванием `Accent` 3 dp, как велит
        // дизайн-система (§7), а не толстой рамкой акцента: ею же
        // показан включённый переключатель, и на вкладке «Управление»
        // выбранная вкладка и «Джойстик слева: вкл» выглядели одинаково
        // (docs/audits/UI_UX_AUDIT_V1.md, И25).
        ui_.cutRectOutline(r.x, r.y, r.w, r.h, layout_.dp(theme::CHAMFER_CELL_DP), layout_.dp(theme::STROKE_DP), theme::Stroke);
        if (active && !pressed) {
            // По нижней прямой стороне — между срезами углов.
            const f32 u = layout_.dp(theme::STROKE_SELECTED_DP);
            const f32 cut = layout_.dp(theme::CHAMFER_CELL_DP);
            ui_.rect(r.x + cut, r.y + r.h - u, r.w - cut * 2.f, u, theme::Accent);
        }
        // Подпись вкладки — основным текстом: мелкие подписи
        // настроек и были главной жалобой на читаемость. Узкая
        // вкладка ужимает её, а не выпускает за рамку.
        const f32 ts = ui_.fitScale(tabNames[i], r.w - layout_.dp(theme::SPACE_S_DP) * 2.f,
                                    theme::TEXT_BODY);
        const f32 tw = ui_.textWidth(tabNames[i], ts);
        ui_.text(tabNames[i], r.x + (r.w - tw) * 0.5f,
                 r.y + (r.h - ui_.textHeight(ts)) * 0.5f,
                 ts, pressed ? theme::Ink : (active ? theme::TextPrimary : theme::TextSecondary));
    }

    auto& s = cfg::settings();

    const SettingsLayout L = settingsLayout();
    const Rect panel = L.panel;

    ui_.cutRect(panel.x, panel.y, panel.w, panel.h, layout_.dp(theme::CHAMFER_PANEL_DP), theme::Panel);
    ui_.cutRectOutline(panel.x, panel.y, panel.w, panel.h, layout_.dp(theme::CHAMFER_PANEL_DP),
                    layout_.dp(theme::STROKE_DP), theme::Stroke);

    // Одна ступень на все подписи настроек — самая крупная, при
    // которой каждая встаёт в колонку. Каждая строка ужималась сама
    // по себе, и в одной колонке соседствовали подписи двух размеров:
    // «ЧУВСТВИТЕЛЬНОСТЬ КАМЕРЫ» мелко, «РАДИУС ДЖОЙСТИКА» крупно.
    // Считается по подписям всех вкладок: при переключении вкладки
    // размер не прыгает.
    {
        const f32 labelW = L.colW - layout_.dp(theme::SPACE_M_DP) * 2.f;
        f32 ls = theme::TEXT_BODY;
        for (StrKey k : SETTINGS_LABELS) ls = std::min(ls, ui_.fitScale(T(k), labelW, ls));
        ui_.setWidgetTextScale(ls);
    }

    // Не поместившееся по высоте листается пальцем — кроме касаний
    // ползунков: там палец тянет бегунок, а не список.
    // У «Графики» над строками — неподвижная плашка оценки: листается
    // только то, что под ней.
    const bool gfx = settingsTab == SettingsTab::Render;
    const GraphicsTabLayout GL = gfx ? graphicsTabLayout() : GraphicsTabLayout{};
    const Rect view = gfx ? GL.view : L.view;
    settingsScroll.setContentHeight(
        gfx ? GL.contentH : L.contentHeight(settingsRowCount(settingsTab, desktop_)), view.h);
    if (gfx) {
        drawGraphicsScore(GL.score);
        drawGraphicsCostLegend(GL);
    }
    std::vector<Rect> sliderRows;

    // Строка видна — рисуется; нет — пропускается, но место за ней
    // сохраняется: номер строки растёт в любом случае.
    u32 rowIdx = 0;
    auto nextRow = [&L, &rowIdx](Rect& out) -> bool {
        out = L.row(rowIdx++);
        return L.shown(out);
    };

    // У «Графики» квадраты цены — слева от строк, в отступе панели:
    // окно рисования шире окна строк на этот отступ.
    ui_.setClip(gfx ? Rect{ view.x - L.pad, view.y, view.w + L.pad * 2.f, view.h } : view);
    switch (settingsTab) {
        case SettingsTab::Input: {
            // Sensitivity
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &cfg::settings().cameraSensitivity,
                             0.1f, 5.0f, T(StrKey::Settings_CameraSens),
                             0.05f, [this](float v){ cfg::settings().cameraSensitivity = v; notifySettingsChanged(); }, SliderUnit::Percent);
            }
            // Invert X
            if (Rect r; nextRow(r)) {
                const int idx = ui_.pushInteractiveRect(r, [this]() {
                    cfg::settings().invertX = !cfg::settings().invertX; notifySettingsChanged();
                });
                toggleWidget(ui_, r, idx, &s.invertX, T(StrKey::Settings_InvertX));
            }
            // Invert Y
            if (Rect r; nextRow(r)) {
                const int idx = ui_.pushInteractiveRect(r, [this]() {
                    cfg::settings().invertY = !cfg::settings().invertY; notifySettingsChanged();
                });
                toggleWidget(ui_, r, idx, &s.invertY, T(StrKey::Settings_InvertY));
            }
            // Joystick left
            if (Rect r; nextRow(r)) {
                int idx = ui_.pushInteractiveRect(r, [this]() {
                    cfg::settings().joystickLeftHanded = !cfg::settings().joystickLeftHanded; notifySettingsChanged();
                });
                toggleWidget(ui_, r, idx, &s.joystickLeftHanded,
                             T(StrKey::Settings_JoystickLeft));
            }
            // Joystick radius
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.joystickRadius,
                             80.f, 220.f, T(StrKey::Settings_JoystickRadius),
                             5.f, [this](float v){ cfg::settings().joystickRadius = v; notifySettingsChanged(); }, SliderUnit::PercentOf, cfg::Settings{}.joystickRadius);
            }
            // Deadzone
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.joystickDeadzone,
                             0.05f, 0.40f, T(StrKey::Settings_JoystickDeadzone),
                             0.01f, [this](float v){ cfg::settings().joystickDeadzone = v; notifySettingsChanged(); }, SliderUnit::Percent);
            }
            // Прозрачность джойстика
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.joystickOpacity,
                             0.2f, 1.0f, T(StrKey::Settings_JoystickOpacity),
                             0.05f, [this](float v){ cfg::settings().joystickOpacity = v; notifySettingsChanged(); }, SliderUnit::Percent);
            }
            // Размер кнопок
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.buttonScale,
                             0.6f, 1.6f, T(StrKey::Settings_ButtonScale),
                             0.05f, [this](float v){ cfg::settings().buttonScale = v; notifySettingsChanged(); }, SliderUnit::Percent);
            }
            // Прозрачность кнопок
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.buttonOpacity,
                             0.2f, 1.0f, T(StrKey::Settings_ButtonOpacity),
                             0.05f, [this](float v){ cfg::settings().buttonOpacity = v; notifySettingsChanged(); }, SliderUnit::Percent);
            }
            // Раскладка интерфейса (ТЗ 5.2; было «Раскладка кнопок»,
            // ROADMAP 3.3.9): нажал — и сразу видишь HUD, по которому
            // раскладываешь: кнопки, миникарту и служебную строку. Тумблер «режим перемещения»
            // заставлял выходить из настроек, чтобы увидеть, что вышло.
            if (Rect r; nextRow(r)) {
                drawButton(r, T(StrKey::Settings_ButtonLayout), ButtonTone::Normal,
                           true, [this]() { openButtonLayout(); });
            }
            // Клавиши и кнопки геймпада (К5, W4).
            if (Rect r; nextRow(r)) {
                drawButton(r, T(StrKey::Binds_Title), ButtonTone::Normal, true, [this]() {
                    bindCapture_ = BindCapture{};
                    bindsScroll.offset = 0.f;
                    openScreen(Screen::InputBinds);
                });
            }
            break;
        }

        case SettingsTab::Ui: {
            if (Rect r; nextRow(r)) {
                // Пределы — те же, что у Metrics: ползунок шёл от 0.75
                // до 1.5, а масштаб молча упирался в 0.85 и 1.30, и
                // крайние четверти ползунка не делали ничего.
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.uiScale, theme::USER_SCALE_MIN,
                             theme::USER_SCALE_MAX,
                             T(StrKey::Settings_UiScale), 0.05f,
                             [this](float v){ cfg::settings().uiScale = v; notifySettingsChanged(); }, SliderUnit::Percent);
            }
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.uiOpacity, 0.4f, 1.0f,
                             T(StrKey::Settings_UiOpacity), 0.05f,
                             [this](float v){ cfg::settings().uiOpacity = v; notifySettingsChanged(); }, SliderUnit::Percent);
            }
            if (Rect r; nextRow(r)) {
                int idx = ui_.pushInteractiveRect(r, [this]() {
                    cfg::settings().showFps = !cfg::settings().showFps; notifySettingsChanged();
                });
                toggleWidget(ui_, r, idx, &s.showFps, T(StrKey::Settings_ShowFps));
            }
            if (Rect r; nextRow(r)) {
                int idx = ui_.pushInteractiveRect(r, [this]() {
                    cfg::settings().showCoordinates = !cfg::settings().showCoordinates;
                    notifySettingsChanged();
                });
                toggleWidget(ui_, r, idx, &s.showCoordinates, T(StrKey::Settings_ShowCoordinates));
            }
            // Рамка цели под прицелом — опцией (3.3.5), по умолчанию
            // включена.
            if (Rect r; nextRow(r)) {
                int idx = ui_.pushInteractiveRect(r, [this]() {
                    cfg::settings().showTargetOutline = !cfg::settings().showTargetOutline;
                    notifySettingsChanged();
                });
                toggleWidget(ui_, r, idx, &s.showTargetOutline, T(StrKey::Settings_ShowTargetOutline));
            }
            // Окно или полный экран — только там, где есть окна.
            if (desktop_) {
                if (Rect r; nextRow(r)) {
                    int idx = ui_.pushInteractiveRect(r, [this]() {
                        cfg::settings().fullscreen = !cfg::settings().fullscreen;
                        notifySettingsChanged();
                    });
                    toggleWidget(ui_, r, idx, &s.fullscreen, T(StrKey::Settings_Fullscreen));
                }
            }
            // Миникарта (3.3.9) — опциональная, по умолчанию включена;
            // где она и какого размера — в «Раскладке интерфейса».
            if (Rect r; nextRow(r)) {
                int idx = ui_.pushInteractiveRect(r, [this]() {
                    cfg::settings().showMinimap = !cfg::settings().showMinimap;
                    notifySettingsChanged();
                });
                toggleWidget(ui_, r, idx, &s.showMinimap, T(StrKey::Settings_Minimap));
            }
            // Окно отладки — рядом с остальной служебной информацией.
            // Есть в любой сборке, выпуск тоже: это функция игры
            // (решение автора 3 октября 2026).
            if (Rect r; nextRow(r)) {
                drawButton(r, T(StrKey::Debug_Open), ButtonTone::Normal, true,
                           [this]() { openDebugWindow(); });
            }
            break;
        }

        case SettingsTab::Audio: {
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.masterVolume, 0.f, 1.f,
                             T(StrKey::Settings_Master), 0.05f,
                             [this](float v){ cfg::settings().masterVolume = v; notifySettingsChanged(); }, SliderUnit::Percent);
            }
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.musicVolume, 0.f, 1.f,
                             T(StrKey::Settings_Music), 0.05f,
                             [this](float v){ cfg::settings().musicVolume = v; notifySettingsChanged(); }, SliderUnit::Percent);
            }
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.sfxVolume, 0.f, 1.f,
                             T(StrKey::Settings_Sfx), 0.05f,
                             [this](float v){ cfg::settings().sfxVolume = v; notifySettingsChanged(); }, SliderUnit::Percent);
            }
            break;
        }

        case SettingsTab::Game: {
            // Language cycle
            if (Rect r; nextRow(r)) {
                const char* opts[(u32)cfg::Language::Count] = {
                    cfg::languageName(cfg::Language::English),
                    cfg::languageName(cfg::Language::Russian),
                };
                u32 cur = (u32)s.language;
                int idx = ui_.pushInteractiveRect(r, [this]() {
                    u32 n = (u32)cfg::settings().language + 1;
                    if (n >= (u32)cfg::Language::Count) n = 0;
                    cfg::settings().language = (cfg::Language)n;
                    cfg::L().setLanguage(cfg::settings().language);
                    notifySettingsChanged();
                });
                // Языков два: шаг в любую сторону — другой (К5, W6).
                ui_.setAdjust(idx, [this](int dir) {
                    constexpr u32 N = (u32)cfg::Language::Count;
                    const u32 n = ((u32)cfg::settings().language + N + (dir < 0 ? N - 1u : 1u)) % N;
                    cfg::settings().language = (cfg::Language)n;
                    cfg::L().setLanguage(cfg::settings().language);
                    notifySettingsChanged();
                });
                cycleWidget(ui_, r, idx, T(StrKey::Settings_Language), opts,
                            (u32)cfg::Language::Count, &cur);
            }
            // Тряска камеры от ударов — ослабить или убрать (доступность
            // версии 1, ответ автора В4; UXF-005).
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.cameraShake, 0.f, 1.f,
                             T(StrKey::Settings_CameraShake), 0.1f,
                             [this](float v){ cfg::settings().cameraShake = v; notifySettingsChanged(); }, SliderUnit::Percent);
            }
            if (Rect r; nextRow(r)) {
                int idx = ui_.pushInteractiveRect(r, [this]() {
                    cfg::settings().autosaveEnabled = !cfg::settings().autosaveEnabled; notifySettingsChanged();
                });
                toggleWidget(ui_, r, idx, &s.autosaveEnabled,
                             T(StrKey::Settings_Autosave));
            }
            if (Rect r; nextRow(r)) {
                sliderRows.push_back(r);
                sliderWidget(ui_, r, &s.autosaveInterval, 60.f, 900.f,
                             T(StrKey::Settings_AutosaveInterval), 30.f,
                             [this](float v){ cfg::settings().autosaveInterval = v; notifySettingsChanged(); }, SliderUnit::Minutes);
            }
            // Журнал: выключается целиком, вместе с logcat. Отчёт о
            // падении пишется всё равно — см. core/crashlog.h.
            if (Rect r; nextRow(r)) {
                int idx = ui_.pushInteractiveRect(r, [this]() {
                    cfg::settings().logEnabled = !cfg::settings().logEnabled;
                    notifySettingsChanged();
                });
                toggleWidget(ui_, r, idx, &s.logEnabled,
                             T(StrKey::Settings_Logging));
            }
            // Изометрический снимок мира — не настройка, а действие,
            // поэтому кнопка, а не переключатель.
            if (Rect r; nextRow(r)) {
                drawButton(r, T(StrKey::Iso_Open), ButtonTone::Normal, true, [this]() {
                    openScreen(Screen::IsoSnapshot);
                    if (onIsoParamsChanged) onIsoParamsChanged();
                });
            }
            // Слои генерации — рядом со снимком: тоже взгляд на мир
            // сверху, только по звеньям генератора, а не рендером.
            if (Rect r; nextRow(r)) {
                drawButton(r, T(StrKey::GenL_Open), ButtonTone::Normal, true, [this]() {
                    openScreen(Screen::GenLayers);
                });
            }
            // Правовая информация — не здесь, а в главном меню (решение
            // автора, 3 октября 2026): справка, а не настройка.
            break;
        }

        case SettingsTab::Render:
            // Своя раскладка: группы с заголовками, см. settings_graphics.cpp.
            drawGraphicsTab(sliderRows);
            break;

        default: break;
    }
    ui_.clearClip();

    // «Сбросить всё» — обычной кнопкой и с вопросом. Красная плашка
    // была единственной такой кнопкой в игре и кричала громче
    // заголовка; об опасности говорит подтверждение, как у удаления
    // сохранения и выхода.
    drawButton(L.resetAll, T(StrKey::Settings_ResetAll), ButtonTone::Normal, true,
               [this]() {
        askConfirm(T(StrKey::Settings_ResetAll), T(StrKey::Reset), [this]() {
            cfg::Settings def{};
            // Пресет по умолчанию — Auto, и он начинает со своего
            // уровня, а не с полей по умолчанию.
            cfg::applyPreset(def.graphics);
            // Объяснённые кнопки — пройденное, а не настройка (И19).
            def.hudHintsSeen = cfg::settingsConst().hudHintsSeen;
            // Итог мини-замера — знание об устройстве, а не выбор
            // игрока: сброс его не трогает.
            def.graphics.viewDistanceLimit = cfg::settingsConst().graphics.viewDistanceLimit;
            def.graphics.worldMemoryMb     = cfg::settingsConst().graphics.worldMemoryMb;
            def.graphics.viewDistanceFarLimit = cfg::settingsConst().graphics.viewDistanceFarLimit;
            def.graphics.worldMemoryFarMb  = cfg::settingsConst().graphics.worldMemoryFarMb;
            // Какой мир продолжать — тоже не выбор: сброшенный, он до
            // ближайшего сохранения отдавал падению случайный новый мир
            // вместо прошлого (проверяющий 24 октября 2026).
            def.lastProfile = cfg::settingsConst().lastProfile;
            def.lastSlot    = cfg::settingsConst().lastSlot;
            cfg::settings() = def;
            cfg::L().setLanguage(cfg::settings().language);
            // Через общий путь: он пересобирает раскладку. Сброс звал
            // игру напрямую, и сброшенный масштаб интерфейса вступал
            // в силу только со следующим ползунком — посреди его
            // перетаскивания.
            notifySettingsChanged();
        });
    });
    ui_.setWidgetTextScale(theme::TEXT_BODY);

    bool onSlider = false;
    if (ui_.hasActivePointer())
        for (const Rect& r : sliderRows)
            if (r.contains(ui_.pointerX(), ui_.pointerY())) onSlider = true;
    // Полосу прокрутки рисует drawScrollbars — как у всех списков.
    feedScrollDrag(settingsScroll, view, onSlider);
}


// ============================================================
// Клавиши и кнопки (К5, W4)
// ============================================================
//
// Раскладку игрока (controls::Bindings) уже читали игра и файл
// настроек, а поменять её можно было только правкой settings.cfg.
// Экран — строка на действие: имя, клавиша, кнопка геймпада. Касание
// ячейки — «нажмите клавишу», и следующая клавиша встаёт на место.
// Занятая другим действием переходит обменом (Bindings::bindKey): ни
// одно действие не остаётся без клавиши. Закреплённые — Esc, F3, F11,
// Start и «Назад» — не встают никуда.

std::string keyLabel(platform::KeyCode k) {
    using K = platform::KeyCode;
    if (k >= K::Num0 && k <= K::Num9) return std::string(1, (char)('0' + ((u32)k - (u32)K::Num0)));
    switch (k) {
        case K::Unknown:   return "—";
        case K::Escape:    return "Esc";
        case K::Up:        return "↑";
        case K::Down:      return "↓";
        case K::Left:      return "←";
        case K::Right:     return "→";
        case K::Space:     return T(StrKey::Key_Space);
        case K::Backspace: return T(StrKey::Key_Backspace);
        case K::Delete:    return T(StrKey::Key_Delete);
        case K::Tab:       return T(StrKey::Key_Tab);
        case K::Enter:     return T(StrKey::Key_Enter);
        case K::LShift:    return T(StrKey::Key_LShift);
        case K::RShift:    return T(StrKey::Key_RShift);
        case K::LCtrl:     return T(StrKey::Key_LCtrl);
        case K::RCtrl:     return T(StrKey::Key_RCtrl);
        case K::LAlt:      return T(StrKey::Key_LAlt);
        case K::RAlt:      return T(StrKey::Key_RAlt);
        default:           return platform::keyCodeName(k);   // буквы, F1–F12
    }
}

const char* padLabel(platform::Key k) {
    using P = platform::Key;
    switch (k) {
        case P::PadA: return "A";
        case P::PadB: return "B";
        case P::PadX: return "X";
        case P::PadY: return "Y";
        case P::PadL1: return "L1";
        case P::PadR1: return "R1";
        case P::PadL2: return "L2";
        case P::PadR2: return "R2";
        case P::PadThumbL: return "L3";
        case P::PadThumbR: return "R3";
        default: return "—";
    }
}

const char* mouseLabel(platform::MouseButton b) {
    using M = platform::MouseButton;
    switch (b) {
        case M::Left:   return T(StrKey::Mouse_Left);
        case M::Right:  return T(StrKey::Mouse_Right);
        case M::Middle: return T(StrKey::Mouse_Middle);
        case M::X1:     return T(StrKey::Mouse_X1);
        case M::X2:     return T(StrKey::Mouse_X2);
    }
    return "—";
}

std::string UiSystem::controlLabel(controls::Action a) const {
    const u32 i = (u32)a;
    if (i >= controls::ACTION_COUNT) return {};
    const controls::Bindings b = controls::Bindings::from(cfg::settingsConst());
    if (navSource_ == NavSource::Pad) return b.hasPad[i] ? padLabel(b.pad[i]) : std::string();
    if (b.hasMouse[i]) return mouseLabel(b.mouse[i]);
    return b.key[i] != platform::KeyCode::Unknown ? keyLabel(b.key[i]) : std::string();
}

std::vector<controls::Action> UiSystem::bindRows() const {
    std::vector<controls::Action> rows;
    for (u32 i = 0; i < controls::ACTION_COUNT; ++i) {
        const auto a = (controls::Action)i;
        if (desktop_ || controls::padBindable(a)) rows.push_back(a);
    }
    return rows;
}

BindsLayout UiSystem::bindsLayout() const {
    BindsLayout L;
    const f32 needDp = (ui_.textWidth(T(StrKey::Settings_ResetLayout), theme::TEXT_BODY)
                        + layout_.dp(theme::SPACE_M_DP) * 2.f) / layout_.dp(1.f);
    L.resetBtn = layout_.titleAction(std::max(BINDS_RESET_W_DP, needDp));
    L.panel = layout_.menuArea();
    const f32 pad = layout_.dp(theme::PANEL_PAD_DP);
    const f32 gap = layout_.dp(theme::SPACE_M_DP);
    // Строки шапки и состояния — в точках, с запасом на округление
    // пикселя шрифта: одни на любом экране (Р16). По округлённой на
    // этом экране таблица на 4:3 съезжала на дюжину точек.
    const f32 lineH = ui_.lineStepBound(theme::TEXT_LABEL);
    L.keys = desktop_;

    // Таблица — по содержимому, а не во всю область: имя действия
    // слева и его клавиша справа стояли через полэкрана, а в ячейке
    // шириной 210 dp была одна буква. Колонка имён — по самому
    // длинному имени, ячейки — BINDS_CELL_MAX_DP; панель по центру.
    // На компьютере ячеек три — клавиша, мышь, геймпад, на телефоне одна.
    const f32 cells = L.keys ? 3.f : 1.f;
    bool narrowed = false;
    {
        f32 nameNeed = 0.f;
        for (controls::Action a : bindRows())
            nameNeed = std::max(nameNeed, ui_.textWidth(cfg::tr(controls::actionTitle(a)),
                                                        theme::TEXT_BODY));
        nameNeed += layout_.dp(theme::SPACE_L_DP);
        const f32 cell = layout_.dp(BINDS_CELL_MAX_DP);
        const f32 tableW = nameNeed + (cell + gap) * cells;
        const f32 panelW = tableW + pad * 2.f;
        if (panelW < L.panel.w) {
            L.panel.x += (L.panel.w - panelW) * 0.5f;
            L.panel.w = panelW;
            narrowed = true;
        }
    }
    const f32 x = L.panel.x + pad, w = L.panel.w - pad * 2.f;
    L.head   = { x, L.panel.y + pad, w, lineH };
    L.status = { x, L.panel.y + L.panel.h - pad - lineH, w, lineH };
    const f32 top = L.head.y + L.head.h + layout_.dp(theme::SPACE_S_DP);
    L.view = { x, top, w, std::max(0.f, L.status.y - layout_.dp(theme::SPACE_S_DP) - top) };
    L.rowH   = layout_.dp(theme::TOUCH_REGULAR_DP);
    L.rowGap = layout_.dp(theme::SPACE_S_DP);
    L.scroll = bindsScroll.offset;
    // Все строки влезают — панель по ним, строка состояния сразу под
    // ними: на планшете девять строк геймпада стояли наверху листа во
    // всю высоту.
    {
        const f32 need = L.contentHeight((u32)bindRows().size());
        if (need < L.view.h - 0.5f) {
            L.view.h   = need;
            L.status.y = L.view.y + L.view.h + layout_.dp(theme::SPACE_S_DP);
            L.panel.h  = L.status.y + L.status.h + pad - L.panel.y;
        }
    }
    // Колонки: имя — что осталось; клавиша и кнопки — по доле, но не
    // уже цели касания с подписью «Левый Shift» и не шире потолка.
    const f32 cellW = narrowed ? layout_.dp(BINDS_CELL_MAX_DP)
                               : std::clamp(w * (L.keys ? 0.2f : 0.34f), layout_.dp(BINDS_CELL_MIN_DP),
                                            layout_.dp(BINDS_CELL_MAX_DP));
    L.padW = cellW;
    L.padX = x + w - cellW;
    if (L.keys) {
        L.mouseW = cellW;
        L.mouseX = L.padX - gap - cellW;
        L.keyW = cellW;
        L.keyX = L.mouseX - gap - cellW;
    }
    L.nameX = x;
    L.nameW = std::max(0.f, (L.keys ? L.keyX : L.padX) - gap - x);
    return L;
}

void UiSystem::startBindCapture(controls::Action a, BindColumn column) {
    // То же касание по той же ячейке — передумал.
    if (bindCapture_.active && bindCapture_.action == a && bindCapture_.column == column) {
        bindCapture_ = BindCapture{};
        return;
    }
    bindCapture_ = BindCapture{};
    bindCapture_.active = true;
    bindCapture_.column = column;
    bindCapture_.action = a;
}

bool UiSystem::captureKey(platform::KeyCode k) {
    if (!bindCaptureActive()) return false;
    // Ждут кнопку мыши — Esc отменяет и её: мышь сама отменить не
    // может, у неё любая кнопка встаёт.
    if (bindCapture_.column == BindColumn::Mouse && k == platform::KeyCode::Escape) {
        bindCapture_ = BindCapture{};
        return true;
    }
    if (bindCapture_.column != BindColumn::Key) return false;
    if (k == platform::KeyCode::Escape) { bindCapture_ = BindCapture{}; return true; }
    controls::Bindings b = controls::Bindings::from(cfg::settingsConst());
    if (!b.bindKey(bindCapture_.action, k)) {
        bindCapture_.deniedT = BINDS_DENIED_S;
        return true;
    }
    b.storeTo(cfg::settings());
    bindCapture_ = BindCapture{};
    notifySettingsChanged();
    return true;
}

bool UiSystem::capturePad(platform::Key k) {
    if (!bindCaptureActive()) return false;
    if (k == platform::Key::Back || k == platform::Key::PadSelect) { bindCapture_ = BindCapture{}; return true; }
    if (bindCapture_.column != BindColumn::Pad) return true;   // ждут не её — мимо
    controls::Bindings b = controls::Bindings::from(cfg::settingsConst());
    if (!controls::padButton(k) || !b.bindPad(bindCapture_.action, k)) {
        bindCapture_.deniedT = BINDS_DENIED_S;
        return true;
    }
    b.storeTo(cfg::settings());
    bindCapture_ = BindCapture{};
    notifySettingsChanged();
    return true;
}

bool UiSystem::captureMouse(platform::MouseButton b) {
    if (!bindCaptureActive() || bindCapture_.column != BindColumn::Mouse) return false;
    controls::Bindings bs = controls::Bindings::from(cfg::settingsConst());
    if (!bs.bindMouse(bindCapture_.action, b)) {
        bindCapture_.deniedT = BINDS_DENIED_S;
        return true;
    }
    bs.storeTo(cfg::settings());
    bindCapture_ = BindCapture{};
    notifySettingsChanged();
    return true;
}

void UiSystem::drawInputBindsScreen() {
    const BindsLayout L = bindsLayout();
    drawMenuBackdrop(T(StrKey::Binds_Title), &L.panel);
    drawCloseButton([this]() { bindCapture_ = BindCapture{}; closeToPrevious(); });

    drawButton(L.resetBtn, T(StrKey::Settings_ResetLayout), ButtonTone::Normal, true, [this]() {
        bindCapture_ = BindCapture{};
        askConfirm(T(StrKey::Binds_ResetAsk), T(StrKey::Settings_ResetLayout), [this]() {
            controls::Bindings::defaults().storeTo(cfg::settings());
            notifySettingsChanged();
        });
    });

    const Rect panel = L.panel;
    ui_.cutRect(panel.x, panel.y, panel.w, panel.h, layout_.dp(theme::CHAMFER_PANEL_DP), theme::Panel);
    ui_.cutRectOutline(panel.x, panel.y, panel.w, panel.h, layout_.dp(theme::CHAMFER_PANEL_DP),
                       layout_.dp(theme::STROKE_DP), theme::Stroke);

    // Подписи колонок.
    const f32 hs = theme::TEXT_LABEL;
    auto head = [&](const char* s, f32 x, f32 w) {
        const f32 sc = ui_.fitScale(s, w, hs);
        ui_.text(s, x, L.head.y, sc, theme::TextSecondary);
    };
    head(T(StrKey::Binds_Action), L.nameX, L.nameW);
    if (L.keys) {
        head(T(StrKey::Binds_Key), L.keyX, L.keyW);
        head(T(StrKey::Binds_Mouse), L.mouseX, L.mouseW);
    }
    head(T(StrKey::Binds_Pad), L.padX, L.padW);

    const controls::Bindings b = controls::Bindings::from(cfg::settingsConst());
    const std::vector<controls::Action> rows = bindRows();
    bindsScroll.setContentHeight(L.contentHeight((u32)rows.size()), L.view.h);

    // Одна ступень на все имена — самая крупная, при которой встаёт
    // каждое: соседние строки одного размера.
    f32 ns = theme::TEXT_BODY;
    for (controls::Action a : rows)
        ns = std::min(ns, ui_.fitScale(cfg::tr(controls::actionTitle(a)), L.nameW, ns));

    ui_.setClip(L.view);
    for (u32 i = 0; i < (u32)rows.size(); ++i) {
        const Rect r = L.row(i);
        if (!L.shown(r)) continue;
        const controls::Action a = rows[i];
        const char* name = cfg::tr(controls::actionTitle(a));
        ui_.text(name, L.nameX, r.y + (r.h - ui_.textHeight(ns)) * 0.5f, ns, theme::TextPrimary);

        auto cell = [&](const Rect& c, BindColumn col, const std::string& label) {
            const bool waiting = bindCapture_.active && bindCapture_.action == a
                              && bindCapture_.column == col;
            const StrKey press = col == BindColumn::Pad   ? StrKey::Binds_PressPad
                               : col == BindColumn::Mouse ? StrKey::Binds_PressMouse
                                                          : StrKey::Binds_PressKey;
            drawButton(c, waiting ? T(press) : label.c_str(),
                       waiting ? ButtonTone::Primary : ButtonTone::Normal, true,
                       [this, a, col]() { startBindCapture(a, col); });
        };
        // Кнопки у действия нет — ячейка не делает вид, что есть.
        auto none = [&](const Rect& c) {
            const char* dash = "—";
            ui_.text(dash, c.x + (c.w - ui_.textWidth(dash, ns)) * 0.5f,
                     c.y + (c.h - ui_.textHeight(ns)) * 0.5f, ns, theme::TextDisabled);
        };
        if (L.keys) {
            cell(L.keyCell(i), BindColumn::Key, keyLabel(b.key[(u32)a]));
            // Взгляд — у самой мыши.
            if (controls::mouseBindable(a)) {
                cell(L.mouseCell(i), BindColumn::Mouse,
                     b.hasMouse[(u32)a] ? std::string(mouseLabel(b.mouse[(u32)a]))
                                        : std::string("—"));
            } else {
                none(L.mouseCell(i));
            }
        }
        // Движение и взгляд — на стиках, экраны и пояс — в меню.
        if (controls::padBindable(a)) {
            cell(L.padCell(i), BindColumn::Pad,
                 b.hasPad[(u32)a] ? std::string(padLabel(b.pad[(u32)a])) : std::string("—"));
        } else {
            none(L.padCell(i));
        }
    }
    ui_.clearClip();
    feedScrollDrag(bindsScroll, L.view);

    // Строка состояния: чего экран ждёт и как передумать.
    const char* status = nullptr;
    UiColor color = theme::TextSecondary;
    if (bindCapture_.deniedT > 0.f) {
        status = T(StrKey::Binds_Reserved);
        color = theme::Danger;
    } else if (bindCaptureActive()) {
        // Кнопку мыши, как и клавишу, отменяет Esc.
        status = T(bindCapture_.column == BindColumn::Pad ? StrKey::Binds_CancelPad
                                                          : StrKey::Binds_CancelKey);
        color = theme::Accent;
    }
    if (status) {
        const f32 sc = ui_.fitScale(status, L.status.w, theme::TEXT_LABEL);
        ui_.text(status, L.status.x, L.status.y, sc, color);
    }
}

} // namespace ui
