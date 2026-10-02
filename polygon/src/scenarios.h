/**
 * @file scenarios.h
 * @brief Полигон: автоматический режим — сценарии и их проверки.
 *
 * Сценарии покрывают только то, что движок уже умеет (DECISIONS Р5):
 * свою палитру блоков и три тестовых мира, два тела на физике движка с
 * командами на такт, подгрузку мира вокруг обоих, правки мира и их
 * сохранение, микшер звука, каркас интерфейса и — когда есть
 * поверхность — кадр движка на каждом мире и на каждом уровне графики
 * со слоем проверки Vulkan.
 */
#pragma once
#include "app.h"
#include "shots.h"

namespace polygon {

/// Итог прогона.
struct AutoResult {
    u32 checks = 0;
    u32 failed = 0;
    u32 skipped = 0;   ///< проверок кадра без поверхности
};

/// Сценарий автоматического режима: ставится в приложение
/// (PolygonApp::setScript) и сам кончает прогон.
class AutoScript final : public Script {
public:
    void before(PolygonApp& app, u32 frame) override;
    bool after(PolygonApp& app, u32 frame) override;
    std::string summary() const override;

    /// Строки проверок — ещё и в журнал. На телефоне у программы нет
    /// ни терминала, ни stdout: читается только файл журнала.
    void setJournal(bool on) { journal_ = on; }

    /// Путь телефона после проверок (PolygonApp::onScriptDone при
    /// --phone): полигон отдан человеку — касания и кнопки на месте,
    /// экран — окна, итог и журнал отданы, MEASURE запускает замер.
    void afterOnPhone(PolygonApp& app);

    const AutoResult& result() const { return result_; }
    /// Сколько кадров нужно прогону (с запасом): для runHeadless.
    static constexpr u32 MAX_FRAMES = 2000;

private:
    void logic(PolygonApp& app);
    bool gpuStep(PolygonApp& app);
    /// Шаги «картинка числами»: снимок показанного кадра и счёт по нему.
    /// Идут после шагов кадра, на одном и том же неподвижном мире.
    void shotBefore(PolygonApp& app);
    bool shotAfter(PolygonApp& app);

    AutoResult result_;
    bool       journal_ = false;
    bool       logicDone_ = false;
    u32        step_ = 0;       ///< шаг проверок кадра
    u32        stepFrames_ = 0;
    bool       stepStarted_ = false;

    u32        shot_ = 0;        ///< шаг снимков
    u32        shotFrames_ = 0;
    bool       shotStarted_ = false;
    bool       shotAsked_ = false;
    bool       shotsDone_ = false;
    /// Шаг снимает кадр дважды: при дневном небе и при вечернем. Второй
    /// отвечает, что кадр рисуется заново весь, а не местами.
    u32        shotTake_ = 0;
    ShotStats  day_;
    /// Опорный кадр: первый шаг — родное разрешение без сглаживания.
    /// С ним сравниваются плитки остальных.
    ShotStats  reference_;
};

} // namespace polygon
