/**
 * @file ladder_look.h
 * @brief Рендер: заметность ступеней лестницы графики — насколько
 *        меняется кадр от каждой.
 */
#pragma once
#include "../config/graphics.h"
#include "../core/types.h"
#include <string>
#include <utility>
#include <vector>

namespace render {

/// Развёртка заметности (ROADMAP 3.5.2, шаг 1; ответы автора 24 октября
/// 2026, DECISIONS.md, история): насколько меняет кадр каждая ступень
/// лестницы автонастройки (config::tuneLadder).
///
/// Зачем. Лестница снимает сперва то, что глаз почти не видит. Цену
/// ступени хост мерит неверно — это цена на процессоре (lavapipe), её
/// даёт развёртка цены (render::LadderSweep) на телефоне. Заметность от
/// видеокарты не зависит: это разница самих кадров, и её можно мерить
/// здесь.
///
/// Как. Несколько сцен — их ставит игра (час, погода, место; main.cpp),
/// развёртка только говорит, что сцена началась (takeSceneStart). В
/// сцене мир сперва идёт WARM_SEC — дождь набирает капли, — потом стоит
/// (часы, ветер, вода, жители), и снимаются кадры выбранной графики и
/// выбранной графики со ступенью — каждой отдельно, а не накопленной
/// глубиной: заметность ступени тогда не зависит от её места в
/// лестнице. Ступени одного параметра идут цепочкой (тени Medium, затем
/// Low с Medium под ней): заметность звена — разница с предыдущим. Перед
/// снимком — кадры покоя: мир не догружается, конвейеры собраны.
/// Интерфейс не рисуется, автонастройка и страж молчат. Контрольный
/// повтор выбранной графики проверяет, что стоящий мир даёт тот же кадр.
/// Цепочка частиц — после повтора: убавленные капли рождаются заново в
/// других местах, и кадр выбранной графики после неё уже другой.
///
/// Заметность — доля точек кадра, у которых хоть один канал сдвинулся
/// на DELTA и больше из 255. Вторая мера, «на глаз», — та же доля после
/// размытия окном BLUR: сдвиг края на точку в ней гаснет.
class LadderLook {
public:
    /// Порог «заметно изменилась» для канала точки, из 255.
    static constexpr u32 DELTA = 8;
    /// Окно размытия «на глаз», точек (нечётное).
    static constexpr u32 BLUR = 3;
    /// Кадров покоя перед снимком: мир не догружается, и столько же
    /// после смены настроек — конвейеры и тени собраны.
    static constexpr u32 QUIET_FRAMES = 6;
    /// Сколько мир идёт в начале сцены, прежде чем встать, секунд
    /// настоящего времени: дождь набирает капли, свет и погода — свой
    /// час.
    static constexpr f32 WARM_SEC = 4.f;
    /// Снимок не ждёт дольше: мир, который не перестаёт догружаться,
    /// снимается как есть, и ступень помечается.
    static constexpr f32 SHOT_MAX_SEC = 60.f;
    /// Цепочка показа со снимками пересоздаётся (vk::Context::
    /// setFrameCapture) — столько кадров подряд без снимка значат, что
    /// она их не даёт вовсе.
    static constexpr u32 NO_CAPTURE_FRAMES = 120;
    /// Шум: контрольный повтор выбранной графики меняет не больше этой
    /// доли точек, %. Мир стоит, рендер детерминирован — повтор
    /// совпадает точка в точку; допуск — на редкие точки по краям.
    static constexpr f32 NOISE_PCT = 0.05f;
    /// Ступень, меняющая меньше, в сцене не видна (частицы без дождя,
    /// свет днём): о её заметности кадр этой сцены ничего не говорит.
    static constexpr f32 UNSEEN_PCT = 0.10f;
    /// Порядок: ранняя ступень заметнее поздней «однозначно», если во
    /// ВСЕХ сценах она заметнее сверх доли и процентов точек.
    static constexpr f32 ORDER_SLACK_FRAC = 0.25f;
    static constexpr f32 ORDER_SLACK_PCT  = 0.50f;
    static constexpr u32 SCENES_MAX = 8;

    /// Начать по лестнице выбранной графики: `scenes` сцен.
    void start(const std::vector<config::TuneStep>& ladder, u32 scenes);
    void stop() { active_ = false; }
    bool active() const   { return active_; }
    bool finished() const { return finished_; }

    /// Сцена, которая идёт, и сколько их.
    u32  scene() const  { return scene_; }
    u32  scenes() const { return scenes_; }
    /// Началась новая сцена — её ставит игра; true один раз.
    bool takeSceneStart() { const bool s = sceneStart_; sceneStart_ = false; return s; }
    /// Мир стоит: снимаются кадры. false — сцена ещё идёт (WARM_SEC).
    bool worldFrozen() const { return active_ && !warming_; }

    /// Настройки, которыми рисовать этот кадр.
    config::GraphicsSettings settings(const config::GraphicsSettings& chosen) const;

    /// Кадр прошёл: `dt` — настоящее время кадра, `busy` — мир
    /// догружается. true — снять этот кадр (vk::Context::
    /// requestFrameCapture).
    bool wantShot(f32 dt, bool busy);
    /// Снимок пришёл: RGBA, строки сверху вниз. true — развёртка
    /// закончена.
    bool addShot(const std::vector<u8>& rgba, u32 w, u32 h);
    /// Снимок не удался (цепочка не умеет копирования) — конец с
    /// провалом.
    void fail(const char* why);

    /// Номер снимка в сцене: 0 — выбранная графика, дальше — ступени по
    /// параметрам, контрольный повтор, частицы.
    u32 shot() const { return shot_; }
    u32 shotsPerScene() const { return (u32)plan_.size(); }
    /// Подпись снимка — для имени файла: «s1-00-chosen»,
    /// «s2-07-shadows-low».
    std::string shotName() const;

    /// Доля заметно изменившихся точек от ступени `rung` в сцене `s`,
    /// %; < 0 — не снята. eyePct — то же «на глаз».
    f32 changedPct(u32 s, u32 rung) const;
    f32 eyePct(u32 s, u32 rung) const;
    /// Наибольшая по сценам — сводка «насколько заметна ступень».
    f32 maxPct(u32 rung) const;
    /// Ступень в сцене снималась в догрузку мира (SHOT_MAX_SEC).
    bool unsettled(u32 s, u32 rung) const;
    /// Контрольный повтор сцены: доля изменившихся точек, %.
    f32 noisePct(u32 s) const { return s < noise_.size() ? noise_[s] : -1.f; }
    /// Пары (раньше, позже) ступеней разных параметров, где ранняя во
    /// всех сценах заметнее поздней сверх допуска.
    std::vector<std::pair<u32, u32>> misordered() const;
    /// Итог: снято всё, повторы не шумят, порядок — однозначно от
    /// незаметного.
    bool passed() const;
    /// Таблица и итог — в журнал.
    void report() const;

private:
    struct Shot {
        i32 rung   = -1;   ///< ступень лестницы; -1 — выбранная графика, -2 — повтор
        i32 before = -1;   ///< снимок, с которым сравнивать; -1 — нет
    };
    bool seenIn(u32 s, u32 rung) const;
    void beginScene();

    bool active_   = false;
    bool finished_ = false;
    bool failed_   = false;
    std::vector<config::TuneStep> ladder_;
    std::vector<Shot> plan_;
    u32  scenes_  = 1;
    u32  scene_   = 0;
    bool sceneStart_ = false;
    bool warming_ = false;
    f32  warmT_   = 0.f;
    u32  shot_    = 0;
    u32  frames_  = 0;     ///< кадров с начала снимка
    u32  quiet_   = 0;     ///< кадров без догрузки подряд
    f32  shotT_   = 0.f;
    bool hurried_ = false; ///< снят по SHOT_MAX_SEC
    /// Точки RGB снимков, с которыми ещё сравнивать: выбранная графика и
    /// последнее звено цепочки параметра.
    std::vector<u8> base_, prev_;
    u32  w_ = 0, h_ = 0;
    /// По сценам, по ступеням.
    std::vector<std::vector<f32>>  changed_, eye_;
    std::vector<std::vector<bool>> unsettled_;
    std::vector<f32> noise_;
};

} // namespace render
