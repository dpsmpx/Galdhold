/**
 * @file loading_screen.h
 * @brief Интерфейс Galdhold: экран загрузки при запуске игры.
 *
 * При запуске игрок секунды смотрел в чёрный экран: всё — от
 * устройства Vulkan до банка звуков — строилось одним вызовом, а
 * первый кадр рисовался только после него. Теперь запуск идёт этапами
 * между кадрами (Engine в main.cpp), а этот экран показывает, где он:
 * эмблема и название, общая полоса, этапы с галочками, совет по игре и
 * воксельные холмы, которые вырастают вместе с полосой.
 *
 * Состояние — данные без Vulkan: его ведёт игра, рисует
 * drawLoadingScreen, снимает tools/uishot (`--screen loading`).
 */
#pragma once
#include "../core/types.h"
#include "../config/localization.h"
#include "ui_theme.h"

namespace ui {

class UiContext;

/// Этапы запуска, как их видит игрок, — в порядке выполнения.
enum class BootStage : u8 {
    Graphics,       ///< устройство Vulkan и интерфейс — до первого кадра
    World,          ///< мир: генератор и сетка чанков
    Shaders,        ///< конвейеры рендера и снимка мира
    Sounds,         ///< банк звуков (синтез идёт в фоне с самого начала)
    SavedGame,      ///< прошлый мир — только если его продолжают
    Surroundings,   ///< чанки вокруг: меню открывается не в пустоту
    Count
};
constexpr u32 BOOT_STAGE_COUNT = (u32)BootStage::Count;

/// Сколько советов и как долго каждый на экране.
constexpr u32 LOADING_TIP_COUNT = 12;
constexpr f32 LOADING_TIP_S     = 6.f;

class LoadingScreen {
public:
    /// Начать заново: всё ждёт. Сохранение — этап, только если есть
    /// что продолжать; совет начинается с tipSeed (у каждого запуска
    /// свой — запуск не симуляция, ключи тут ни при чём).
    void start(bool hasSave, u32 tipSeed);

    /// Экран на месте: закрывает собой всё, пока не растворится.
    bool active() const { return active_; }

    /// Доля внутри этапа, 0..1. Готовность — только finish().
    void setProgress(BootStage s, f32 p);
    void finish(BootStage s);
    bool finished(BootStage s) const { return stages_[(u32)s].doneAt >= 0.f; }
    bool used(BootStage s) const { return stages_[(u32)s].used; }

    /// Первый неготовый этап; Count — готово всё.
    BootStage current() const;
    /// Сколько сделано, 0..1: этапы весят по своей обычной цене.
    f32 progress() const;
    /// Что показывает полоса: догоняет progress() за ANIM_BAR_S и
    /// назад не ходит.
    f32 shown() const { return shown_; }

    /// Начать растворение: экран уходит за theme::ANIM_MAX_S.
    void beginFade();
    bool fading() const { return fadeAt_ >= 0.f; }
    /// Непрозрачность экрана: 1 — закрывает всё, 0 — ушёл.
    f32 cover() const;

    /// Шаг времени экрана: полоса, растворение, советы.
    void tick(f32 dt);
    /// Полоса — сразу на месте (снимки и проверки).
    void settle() { shown_ = progress(); }

    f32 time() const { return time_; }
    /// Сколько секунд этап готов (для появления галочки); < 0 — не готов.
    f32 doneAge(BootStage s) const;
    /// Совет на экране и его непрозрачность (смена — затуханием).
    u32 tip() const;
    f32 tipAlpha() const;

    static config::StrKey stageName(BootStage s);
    static config::StrKey tipText(u32 i);

private:
    struct Stage {
        f32  weight   = 1.f;
        f32  progress = 0.f;
        f32  doneAt   = -1.f;   ///< время готовности; < 0 — не готов
        bool used     = true;
    };
    Stage stages_[BOOT_STAGE_COUNT];
    bool  active_ = false;
    f32   time_   = 0.f;
    f32   shown_  = 0.f;
    f32   fadeAt_ = -1.f;
    u32   tipSeed_ = 0;
};

/// Экран загрузки поверх всего, на весь экран W×H пикселей; m — мерки
/// интерфейса (dp). Прозрачность — LoadingScreen::cover().
void drawLoadingScreen(UiContext& ui, const theme::Metrics& m, f32 W, f32 H,
                       const LoadingScreen& s);

} // namespace ui
