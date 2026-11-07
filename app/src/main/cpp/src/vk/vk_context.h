/**
 * @file vk_context.h
 * @brief Тонкая обёртка над Vulkan: контекст, буферы, текстуры, пайплайны.
 */
#pragma once
#include "../core/types.h"
#include "vk_buffer.h"
#include "vk_scene_target.h"
#include "../platform/window.h"
#include <vulkan/vulkan.h>
#include <functional>
#include <vector>

namespace vk {

/// Проход рендера мира — одно описание на игру и на проверку.
///
/// Вынесено из Context затем, что офлайн-проверка графики
/// (tools/vkcheck) обязана строить ТОТ ЖЕ проход: зависимости
/// подпрохода, операции загрузки и раскладки вложений — это ровно то
/// место, где ошибка видна только на устройстве. Пока числа жили
/// внутри Context, проверить их было нечем: Context требует окна
/// и цепочки показа, а проверка идёт без экрана.
///
/// finalColorLayout — единственное, чем два случая отличаются: игра
/// отдаёт изображение показу, проверка — копированию.
bool createVoxelRenderPass(VkDevice dev, VkFormat color, VkFormat depth,
                           VkImageLayout finalColorLayout, VkRenderPass* out,
                           bool clearColor = true);

/// Сколько ошибок назвал слой проверки за весь запуск (0, если слоя
/// нет) и имя первой. Автоматический прогон кадра по ним и решает,
/// чистый ли кадр, — журнал может быть выключен настройкой.
u32 validationErrorCount();
const char* firstValidationError();

/// Зависимости подпрохода — одни на все проходы: кадр экрана
/// (createVoxelRenderPass, createFinalRenderPass) и своя картинка сцены
/// (createSceneRenderPass). Совместимость проходов рендера требует их
/// полного совпадения, а конвейеры сцены собираются один раз и рисуют
/// и туда и туда: разойдись зависимости — и каждый вызов рисования
/// в картинку сцены нарушает правило (VUID-vkCmdDraw-renderPass-02684,
/// видно только со слоем проверки).
void frameDependencies(VkSubpassDependency (&dep)[2]);

/// Проход кадра экрана для сведения сцены и интерфейса: те же вложения,
/// что у createVoxelRenderPass (конвейеры, собранные под него, годятся
/// и сюда), но цвет не очищается — сведение закрашивает весь кадр.
bool createFinalRenderPass(VkDevice dev, VkFormat color, VkFormat depth, VkRenderPass* out);

/// Вес подходящего устройства при выборе: побеждает больший. Тип решает
/// всё — дискретная, встроенная, виртуальная, процессор, прочее, — а
/// наибольший размер картинки только разводит устройства одного типа.
/// Прежде дискретной прибавлялась 1000, а размер картинки (16384–32768)
/// прибавлялся ко всем: встроенная с 32768 обходила дискретную с 16384,
/// и верный выбор держался на совпадении.
i64 deviceScore(VkPhysicalDeviceType type, u32 maxImageDimension2D);

/// Формат цепочки показа. Шейдеры пишут цвет уже в гамме sRGB (сведение,
/// интерфейс), поэтому картинке нужен формат UNORM в пространстве
/// SRGB_NONLINEAR: формат *_SRGB закодировал бы гамму второй раз —
/// блёклая картинка, а формат HDR (плавающий, PQ) — пересвеченная.
/// Порядок: R8G8B8A8_UNORM (телефон), B8G8R8A8_UNORM (Windows: у
/// NVIDIA порядка RGBA нет), другой UNORM в SRGB_NONLINEAR — 8 бит, 10,
/// потом 16-битный 565, — и только потом первый в списке. Список из
/// одного VK_FORMAT_UNDEFINED — «любой»: R8G8B8A8_UNORM. Прежде за
/// R8G8B8A8_UNORM сразу шёл первый в списке — какой драйвер первым
/// поставит, тот и брался (docs/audits/WINDOWS_PRODUCT_AUDIT.md, Н8).
VkSurfaceFormatKHR chooseSurfaceFormat(const VkSurfaceFormatKHR* formats, u32 count);
/// Годится ли формат без оговорок — так, как его выбрала бы
/// chooseSurfaceFormat первыми тремя ступенями.
bool surfaceFormatIsGammaUnorm(VkSurfaceFormatKHR f);

/// Когда просить слой проверки (VK_LAYER_KHRONOS_validation).
enum class Validation : u8 {
    /// Есть в системе — включён: телефон (слой кладут только в
    /// отладочный APK), прогон без окна и полигон — на нём стоят
    /// проверки «0 ошибок слоя».
    IfPresent,
    /// Только по просьбе — переменной окружения VALIDATION_ENV = 1:
    /// компьютер игрока. Слой есть у любого с Vulkan SDK, и игра шла бы
    /// с ним в разы медленнее, с потоком сообщений в журнале
    /// (docs/audits/WINDOWS_PRODUCT_AUDIT.md, Н7).
    OnRequest,
};
constexpr const char* VALIDATION_ENV = "VOXEL_VK_VALIDATION";

/// Включать ли слой: present — он есть в системе, env — значение
/// VALIDATION_ENV (nullptr — не задана). Просьба — «1»; «0» выключает
/// слой и там, где он включался бы сам.
bool wantValidation(Validation policy, bool present, const char* env);

/// Годится ли цепочка показа размера swap, собранная при повороте экрана
/// shownTransform, поверхности такой, какая она сейчас (caps): тот же
/// размер и тот же поворот. Поверхность, которая размера не знает
/// (currentExtent = 0xFFFFFFFF: Wayland, без экрана), получает размер
/// окна в пределах, которые она разрешает, — его и сравниваем. Окно
/// нулевого размера не годится ничему.
bool swapchainFitsSurface(const VkSurfaceCapabilitiesKHR& caps, VkExtent2D window,
                          VkExtent2D swap, VkSurfaceTransformFlagBitsKHR shownTransform);

class Context {
public:
    bool init(const platform::Window& window);
    void shutdown();
    /// Пересобрать цепочку показа: её попросили пересоздать (поворот,
    /// показ ответил «устарела», смена синхронизации) или кадр не
    /// начался. Причина — в строке журнала «Swapchain пересоздан».
    void onResize();
    /// Окно сообщило о смене размера (Android: APP_CMD_WINDOW_RESIZED и
    /// APP_CMD_CONFIG_CHANGED, компьютер — SDL); w x h — его размер в
    /// пикселях. Цепочка пересобирается, только если поверхность стала
    /// другой — размер или поворот (swapchainFitsSurface): Android шлёт
    /// эти команды и тому же окну — на каждом запуске и возвращении, — а
    /// пересборка стоит vkDeviceWaitIdle, цепочки, глубины и картинки
    /// сцены. true — пересобрана.
    bool onWindowChanged(u32 w, u32 h);
    /// Размер цепочки задаёт окно: поверхность своего не знает (Wayland,
    /// без экрана).
    bool extentFromWindow() const { return extentFromWindow_; }
    /// Цепочку попросили пересоздать (смена синхронизации, снимок кадра,
    /// ответ показа), и просьба ещё не исполнена.
    bool resizePending() const { return needsResize_; }

    // ---- Окно ушло и вернулось ----
    //
    // Сворачивание забирает у приложения окно, а с ним поверхность, но
    // не устройство. Прежде при каждом сворачивании разбиралось всё —
    // устройство, буферы, конвейеры, текстуры, — а вместе с ними и мир,
    // и звук: без устройства держать меши чанков было не на чем.
    // Теперь уходит только то, что привязано к окну.

    /// Окно уходит: отпустить поверхность и цепочку показа. Устройство
    /// и всё, что на нём создано, остаются.
    void releaseSurface();
    /// Окно вернулось: новая поверхность и цепочка на прежнем
    /// устройстве. false — не вышло (очередь не умеет показывать в эту
    /// поверхность или формат цепочки стал другим, и проходы под него
    /// не годятся); тогда нужна полная разборка и init.
    bool recreateSurface(const platform::Window& window);
    bool hasDevice() const  { return device_ != VK_NULL_HANDLE; }
    bool hasSurface() const { return surface_ != VK_NULL_HANDLE; }
    /// Сколько раз окно возвращалось на то же устройство.
    u64  surfaceReturns() const { return surfaceReturns_; }

    /// Кадр: ожидание слота, захват картинки, начало записи команд.
    /// Прохода рендера beginFrame НЕ открывает: до сцены в кадре бывает
    /// проход теней, а после — сведение на экран. Проходы открывает
    /// render::RenderSystem (beginScenePass / beginFinalPass).
    bool beginFrame();
    void endFrame();

    /// Проход сцены: в промежуточную картинку, если она включена
    /// (configureScene), иначе — прямо в кадр экрана, как раньше.
    void beginScenePass();
    /// Проход кадра экрана после промежуточной картинки: сведение сцены
    /// и интерфейс в родном разрешении. Без промежуточной картинки не
    /// нужен: интерфейс рисуется в том же проходе, что и сцена.
    void beginFinalPass();
    void endPass();
    bool passOpen() const { return passOpen_; }

    /// Промежуточная картинка сцены (vk/vk_scene_target.h). offscreen =
    /// false — картинки нет, сцена идёт прямо в кадр экрана. true —
    /// поменялось число отсчётов MSAA: конвейеры сцены надо пересобрать
    /// под sceneRenderPass(). Ждёт простоя GPU, если что-то меняет.
    bool configureScene(bool offscreen, u32 samples, u32 maxScalePct);
    /// Масштаб кадра сцены, %, не выше maxScalePct: картинка не
    /// пересоздаётся, рисуется её часть (динамическое разрешение).
    void setSceneScale(u32 pct);
    u32  sceneScale() const { return sceneScale_; }
    bool sceneOffscreen() const { return scene_.valid(); }
    const SceneTarget& scene() const { return scene_; }
    /// Проход, под который собираются конвейеры сцены.
    VkRenderPass sceneRenderPass() const { return scene_.valid() ? scene_.renderPass() : renderPass_; }
    u32  sceneSamples() const { return scene_.valid() ? scene_.samples() : 1u; }
    /// Сколько точек рисует сцена в этом кадре.
    VkExtent2D sceneExtent() const {
        return scene_.valid() ? scene_.extentFor(sceneScale_) : swapExtent_;
    }

    /// ---- Accessors ----
    VkDevice         device()        const { return device_; }
    VkPhysicalDevice physicalDevice()const { return physical_; }
    /// Картинок в цепочке показа (окно отладки).
    u32 swapchainImageCount() const { return (u32)swapImages_.size(); }
    VkRenderPass     renderPass()    const { return renderPass_; }
    VkCommandBuffer  currentCmd()    const { return cmdBuffers_[currentFrame_]; }
    VkExtent2D       extent()        const { return swapExtent_; }

    /// Вьюпорт и ножницы во весь кадр — для ТЕКУЩЕГО командного буфера.
    ///
    /// Оба объявлены динамическим состоянием у каждого конвейера
    /// (vk_pipeline.cpp), а динамическое состояние НЕ наследуется
    /// между командными буферами и не имеет значения по умолчанию:
    /// рисовать, не задав его в этом буфере, — неопределённое
    /// поведение. Задавали его не все проходы: вода и контур
    /// блока пользовались тем, что оставил предыдущий. Держалось это
    /// только на их порядке, а с выключателем проходов
    /// (render_passes) порядок перестал быть постоянным: сняв
    /// ландшафт, сущности и небо, оставшиеся проходы рисовали вовсе
    /// без вьюпорта. Слоя проверки на устройстве нет, и сказать об
    /// этом было некому.
    ///
    /// Поэтому зовёт её КАЖДЫЙ проход, и определение одно на всех.
    ///
    /// «Весь кадр» — это область ОТКРЫТОГО прохода: в проходе сцены с
    /// пониженным разрешением это её часть картинки, в проходе экрана —
    /// весь экран.
    void setFullViewport(VkCommandBuffer cmd) const {
        VkViewport vp{};
        vp.x = 0.f; vp.y = 0.f;
        vp.width  = (f32)passExtent_.width;
        vp.height = (f32)passExtent_.height;
        vp.minDepth = 0.f; vp.maxDepth = 1.f;
        vkCmdSetViewport(cmd, 0, 1, &vp);

        VkRect2D sc{}; sc.extent = passExtent_;
        vkCmdSetScissor(cmd, 0, 1, &sc);
    }
    /// Область открытого прохода.
    VkExtent2D passExtent() const { return passExtent_; }
    VkFormat         colorFormat()   const { return swapFormat_; }
    VkFormat         depthFormat()   const { return depthFormat_; }
    VkQueue          gfxQueue()      const { return gfxQueue_; }
    u32              gfxFamily()     const { return gfxFamily_; }
    u32              imageIndex()    const { return imgIdx_; }
    u32              frameInFlight() const { return currentFrame_; }

    /// Сколько кадров реально ушло на экран. Ноль при работающем цикле
    /// означает, что показывать нечего или показ отвергается.
    u64              framesPresented() const { return framesPresented_; }

    /// Сколько миллисекунд GPU РИСОВАЛ последний измеренный кадр.
    ///
    /// Без этого числа журнал с устройства не отвечает на главный
    /// вопрос. Время «рисование» в сводке меряется вокруг
    /// beginFrame/endFrame, а внутри beginFrame стоит ожидание забора
    /// и vkAcquireNextImageKHR — то есть ожидание вертикальной
    /// синхронизации. В одну величину слиты «GPU занят» и «мы ждём
    /// экран», а лечатся они противоположным.
    ///
    /// Считается метками времени самого GPU вокруг командного буфера
    /// кадра. Ноль означает, что устройство меток не умеет.
    f32              lastGpuMs() const { return lastGpuMs_; }
    bool             gpuTimingAvailable() const { return timestampPeriod_ > 0.f; }

    /// Проходы кадра — в том порядке, в каком они записываются.
    ///
    /// Порядок ОБЯЗАН совпадать с RenderSystem::render: длительность
    /// прохода считается как разность между его меткой и меткой
    /// предыдущего, а первый отсчитывается от начала кадра.
    enum class GpuPass : u8 {
        Terrain = 0,   ///< непрозрачный ландшафт
        Entities,      ///< NPC, мобы, снаряды, предметы
        Sky,           ///< небо, полноэкранный треугольник
        Water,         ///< полупрозрачное: прозрачные модели, вода, затем осадки, осколки, свечение
        Overlay,       ///< контур выделенного блока
        Ui,            ///< интерфейс
        Count
    };
    static constexpr u32 GPU_PASSES = (u32)GpuPass::Count;
    static const char*   passName(GpuPass p);

    /// Ставит метку «всё, что записано до этой точки, GPU закончил».
    ///
    /// Зовётся ПОСЛЕ команд прохода. Метка нижняя (BOTTOM_OF_PIPE):
    /// верхняя сработала бы, едва команда дошла до начала конвейера,
    /// то есть не дождавшись собственно рисования.
    ///
    /// ОГОВОРКА, без которой числа врут. Мобильный GPU — плиточный: он
    /// сначала раскладывает всю геометрию прохода рендера по плиткам и
    /// только потом красит плитку за плиткой. Фрагментная работа всех
    /// проходов при этом перемешана, и метка внутри прохода рендера
    /// показывает не «сколько красили небо», а «когда GPU добрался до
    /// этой точки в потоке команд». Числам можно верить как порядку
    /// величин и как относительному сдвигу между сборками, но не как
    /// раздельной стоимости.
    ///
    /// Честный способ — выключить проход целиком (render_passes в
    /// settings.cfg) и посмотреть на ПОЛНОЕ время кадра. Разность и
    /// есть цена прохода. См. docs/GRAPHICS_SETTINGS.md, «Диагностика».
    void markPass(GpuPass p);

    /// Включить или выключить метки внутри прохода рендера.
    ///
    /// Они не бесплатны: на устройстве (Adreno, 2306x1080) та же
    /// диагностическая сцена шла 10.8..11.3 мс без них и 12.7..13.3 мс
    /// с ними. Поэтому по умолчанию их нет, а время всего кадра
    /// меряется всегда — оно стоит вокруг командного буфера и тайлер
    /// ему не мешает.
    void setPassTiming(bool on) { passTiming_ = on; }
    bool passTiming() const     { return passTiming_; }
    /// Длительность прохода в последнем измеренном кадре, мс.
    f32  passMs(GpuPass p) const {
        return (u32)p < GPU_PASSES ? passMs_[(u32)p] : 0.f;
    }

    /// Вертикальная синхронизация: ждать ли экран при показе кадра (Р15,
    /// config::framePacing).
    ///
    /// С ней — FIFO: кадр не чаще частоты экрана. Без неё — MAILBOX:
    /// кадр не ждёт экран и не рвётся, частоту держит программный
    /// предел (core::FramePacer); где MAILBOX нет — IMMEDIATE, с
    /// разрывом кадра, как у любой игры без синхронизации. maxRate —
    /// для замеров (полигон): IMMEDIATE первым, только он показывает,
    /// сколько кадров машина выдаёт на самом деле, — а без этого числа
    /// нельзя понять, упёрлись мы в GPU или просто ждём экран.
    ///
    /// Смена вступает в силу пересозданием цепочки: режим показа —
    /// её свойство, менять его на лету нельзя.
    void setVsync(bool on, bool maxRate = false);
    /// Когда просить слой проверки — до init() (Validation).
    void setValidation(Validation v) { validation_ = v; }
    bool vsync() const { return vsyncWanted_; }
    /// Какой режим показа выбран на самом деле. Устройство может не
    /// уметь того, что мы просим.
    VkPresentModeKHR presentMode() const { return presentMode_; }
    /// Ответ последнего vkQueuePresentKHR словами — для сводки кадров.
    /// Число из журнала (1000001003) читать приходилось по заголовкам
    /// Vulkan, и ожидаемый ответ выглядел поломкой.
    const char*      lastPresentName() const;

    // ---- Потеря устройства ----
    //
    // VK_ERROR_DEVICE_LOST — сброс или обновление драйвера, переключение
    // видеокарты, зависание GPU: всё, что на устройстве, пропало, и
    // ни один кадр больше не пройдёт. Контекст запоминает это при первом
    // же ответе (ожидание забора, взятие картинки, отправка, показ) и
    // больше кадров не начинает и цепочку не пересоздаёт: прежде он
    // пересоздавал её каждый кадр, а игрок видел замершую картинку
    // (WINDOWS_PRODUCT_AUDIT.md, Н14). Что делать — решает приложение:
    // shutdown() и init() заново. shutdown() состояние снимает.
    bool deviceLost() const { return deviceLost_; }
    /// Для проверки восстановления: вести себя так, будто устройство
    /// потеряно (hostcheck, прогон игры без окна).
    void simulateDeviceLoss() { noteResult(VK_ERROR_DEVICE_LOST, "проверка"); }
    /// Сколько раз пересоздавалась цепочка показа. Здоровое число —
    /// единицы за сеанс: по одному на поворот экрана. Если оно растёт
    /// вместе с кадрами, значит ответ показа снова принимают за приказ
    /// пересоздавать, и половина кадров не доходит до экрана.
    u64              swapchainRebuilds() const { return swapchainRebuilds_; }
    static constexpr u32 MAX_FRAMES = 2;

    /// Пакет передачи больше не ждёт GPU на процессоре, поэтому его
    /// командный буфер нельзя ни освободить, ни перезаписать сразу.
    /// Кольцо из нескольких слотов: к моменту, когда очередь снова
    /// доходит до слота, его работа давно закончена. Столько же
    /// пакетов держатся занятыми staging-буферы, см. vk::StagingPool.
    static constexpr u32 TRANSFER_SLOTS = MAX_FRAMES + 1;

    // ---- Одиночная передача ----
    /// Выполняет fn(cmd) в отдельном командном буфере и ждёт завершения.
    /// Полная остановка конвейера, поэтому годится только для редких
    /// операций на старте (layout-переходы текстур). Для потоковой
    /// загрузки чанков используйте пакет beginTransferBatch/end.
    void submitOneShot(const std::function<void(VkCommandBuffer)>& fn);

    // ---- Пакетная передача ----
    /// Открывает командный буфер, куда можно сложить произвольное
    /// число копий. Возвращает VK_NULL_HANDLE при ошибке.
    /// Вложенные вызовы запрещены.
    VkCommandBuffer beginTransferBatch();

    /// Отправляет накопленный пакет и ждёт его завершения — один
    /// vkQueueSubmit и одно ожидание на любое количество копий.
    void endTransferBatch();

    bool transferBatchOpen() const { return transferCmd_ != VK_NULL_HANDLE; }

    /// Насколько композитор повернёт наш кадр при выводе, в градусах.
    /// Мы обещали ему это через preTransform, значит обязаны повернуть
    /// содержимое сами — в проекции камеры и в интерфейсе.
    u32 surfaceRotationDegrees() const {
        switch (surfaceTransform_) {
            case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR:  return 90;
            case VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR: return 180;
            case VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR: return 270;
            default: return 0;
        }
    }
    /// Меняются ли местами ширина и высота при выводе.
    bool surfaceSwapsAxes() const {
        const u32 d = surfaceRotationDegrees();
        return d == 90 || d == 270;
    }

    void waitIdle() const { if (device_) vkDeviceWaitIdle(device_); }

    // ---- Снимок показанного кадра ----
    //
    // То, что ушло на экран, — точками в памяти процессора. Без этого
    // «по краю кадра кайма и обрывки старых кадров» проверялось только
    // глазами на устройстве: слой проверки молчит, когда сведение
    // просто не дотягивается до края, — это не ошибка API, а картинка.
    //
    // Картинкам цепочки нужно копирование (TRANSFER_SRC и
    // TRANSFER_DST). Его просят только после setFrameCapture(true): на
    // мобильном GPU лишняя возможность картинки может стоить её
    // сжатия, и замер шёл бы не на той цепочке, что у игры.

    /// Разрешить снимки. Смена пересоздаёт цепочку тем же путём, что
    /// поворот экрана: beginFrame вернёт false.
    void setFrameCapture(bool on);
    /// Цепочка отдаёт кадры: снимки разрешены, поверхность дала
    /// копирование, формат — восемь бит на канал.
    bool frameCaptureAvailable() const { return captureUsable_; }

    struct FrameCapture {
        u32 width = 0, height = 0;
        /// По четыре байта на точку — R, G, B, A, — строки сверху вниз.
        std::vector<u8> rgba;
        /// Номер показа этого кадра, считая с нуля (framesPresented
        /// перед ним).
        u64 present = 0;
        /// Чем картинка была залита до кадра (requestFrameCapture).
        bool prefilled = false;
        u8   fill[4] = {};
    };
    /// Снять следующий кадр: копия картинки цепочки после всех
    /// проходов, перед показом.
    ///
    /// prefillRgba — сначала залить картинку этим цветом. Проход
    /// экрана после картинки сцены цвет не очищает (сведение
    /// закрашивает весь кадр), поэтому точки, до которых кадр не
    /// дотянулся, хранят прошлый кадр той же картинки цепочки — а в
    /// неподвижной сцене он неотличим от нынешнего. Залитые точки
    /// отличимы всегда: что осталось цвета заливки, кадр не закрасил.
    /// false — цепочка снимков не умеет.
    bool requestFrameCapture(const u8* prefillRgba = nullptr);
    /// Забрать снятый кадр; ждёт, пока GPU его дорисует. false —
    /// снимка не просили или кадр со снимком ещё не записан.
    bool takeFrameCapture(FrameCapture& out);

private:
    VkSurfaceTransformFlagBitsKHR surfaceTransform_ =
        VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;

    bool createInstance(const platform::Window& window);
    bool createSurface(const platform::Window& w);
    bool pickPhysicalDevice();
    bool createLogicalDevice();
    /// Режим показа по vsyncWanted_ и maxRateWanted_; заодно запоминает,
    /// что получилось, в presentMode_.
    VkPresentModeKHR choosePresentMode();
    bool createSwapchain();
    bool createImageViews();
    bool createDepthResources();
    bool createRenderPass();
    bool createFramebuffers();
    bool createCommandPool();
    bool createCommandBuffers();
    bool createSyncObjects();
    /// Семафоры и отметки занятости, привязанные к изображениям цепочки.
    bool createSwapchainSync();
    void destroySwapchainSync();
    void destroySwapchain();
    /// Изменился ли размер окна с момента создания цепочки.
    bool surfaceExtentChanged() const;
    /// Разбирает кадр, который захватил изображение, но не дошёл до
    /// показа: подаёт забор слота и забирает семафор изображения.
    void discardAcquiredFrame();

    VkInstance       instance_ = VK_NULL_HANDLE;
    /// Обработчик сообщений слоя проверки. Живёт, только если слой
    /// нашёлся на устройстве; иначе VK_NULL_HANDLE и ноль накладных.
    VkDebugUtilsMessengerEXT debugMessenger_ = VK_NULL_HANDLE;
    VkSurfaceKHR     surface_  = VK_NULL_HANDLE;
    VkPhysicalDevice physical_ = VK_NULL_HANDLE;
    VkDevice         device_   = VK_NULL_HANDLE;
    VkQueue          gfxQueue_ = VK_NULL_HANDLE;
    u32              gfxFamily_ = 0;

    VkSwapchainKHR           swapchain_ = VK_NULL_HANDLE;
    VkFormat                 swapFormat_ = VK_FORMAT_UNDEFINED;
    VkExtent2D               swapExtent_{};
    /// Размер окна — при создании поверхности и с каждым сообщением
    /// окна (onWindowChanged): им задаётся цепочка, если поверхность
    /// размера не знает (Wayland, без экрана).
    VkExtent2D               windowExtent_{};
    bool                     extentFromWindow_ = false;
    std::vector<VkImage>     swapImages_;
    std::vector<VkImageView> swapViews_;

    VkFormat       depthFormat_ = VK_FORMAT_UNDEFINED;
    VkImage        depthImage_ = VK_NULL_HANDLE;
    VkDeviceMemory depthMem_   = VK_NULL_HANDLE;
    VkImageView    depthView_  = VK_NULL_HANDLE;

    VkRenderPass               renderPass_ = VK_NULL_HANDLE;
    /// Совместим с renderPass_ (те же вложения), но цвет не очищает:
    /// проход после промежуточной картинки.
    VkRenderPass               finalPass_ = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> framebuffers_;

    SceneTarget                scene_;
    bool                       sceneWanted_ = false;
    u32                        sceneSamplesWanted_ = 1;
    u32                        sceneMaxScale_ = 100;
    u32                        sceneScale_ = 100;
    bool                       passOpen_ = false;
    VkExtent2D                 passExtent_{};
    bool                       rebuildScene();

    VkCommandPool                cmdPool_ = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> cmdBuffers_;

    /// По одному на кадр в работе: ими распоряжается сам кадр.
    std::vector<VkSemaphore> imgAvailable_;
    std::vector<VkFence>     inFlight_;
    /// Обещал ли кто-нибудь подать забор слота. Отправка в очередь
    /// может быть отвергнута, и тогда забор не подадут никогда —
    /// а ожидание на нём бессрочное.
    bool                     framePending_[MAX_FRAMES] = {};

    /// А эти — ПО ОДНОМУ НА ИЗОБРАЖЕНИЕ ЦЕПОЧКИ, и это принципиально.
    ///
    /// renderFinished_ ждёт vkQueuePresentKHR, а показ асинхронный: он
    /// может быть ещё не выполнен, когда очередь кадров снова дойдёт до
    /// того же слота. Раньше семафор выбирался по номеру кадра в
    /// работе, и тогда мы подавали сигнал на семафор, которого кто-то
    /// ещё ждёт. Драйвер вправе перепутать, какой сигнал чей: на экран
    /// попадает недорисованное изображение, а то и два кадра разом.
    ///
    /// imagesInFlight_ — чей забор сейчас держит это изображение.
    /// Забор кадра говорит только про слот кадра; про то, свободна ли
    /// картинка, которую вернул vkAcquireNextImageKHR, он не знает
    /// ничего, а вернуть он может любую.
    ///
    /// Оба массива живут ровно столько же, сколько сама цепочка:
    /// число изображений при пересоздании может измениться.
    std::vector<VkSemaphore> renderFinished_;
    std::vector<VkFence>     imagesInFlight_;   ///< чужие заборы, не наши
    u32                      currentFrame_ = 0;
    u64                      framesPresented_ = 0;

    /// Просим ли ограничение по экрану и что получилось на самом деле.
    bool                     vsyncWanted_ = true;
    bool                     maxRateWanted_ = false;
    Validation               validation_  = Validation::IfPresent;
    VkPresentModeKHR         presentMode_ = VK_PRESENT_MODE_FIFO_KHR;

    // ---- Метки времени GPU ----
    // Пул на две метки (начало и конец) для каждого кадра в работе.
    // Читаем результат не сразу, а когда кадр гарантированно
    // завершился, — иначе vkGetQueryPoolResults либо заблокирует
    // процессор, либо вернёт «ещё не готово».
    VkQueryPool              timeQuery_ = VK_NULL_HANDLE;
    f32                      timestampPeriod_ = 0.f;   ///< нс на такт; 0 — меток нет
    bool                     timeQueryPending_[MAX_FRAMES] = {};
    f32                      lastGpuMs_ = 0.f;
    /// Меток на кадр: начало, конец и по одной на проход.
    static constexpr u32     STAMPS_PER_FRAME = 2 + GPU_PASSES;
    /// Сколько меток проходов уже записано в текущий командный буфер.
    /// Метка прохода, которую не записали, оставила бы в пуле
    /// неинициализированный запрос — vkGetQueryPoolResults вернул бы
    /// на нём мусор или VK_NOT_READY на всю выборку разом.
    u32                      passMarks_ = 0;
    f32                      passMs_[GPU_PASSES] = {};
    bool                     passTiming_ = false;
    /// Сколько меток кадра реально используется: две (начало и конец)
    /// или все. Сброшенный и ни разу не записанный запрос делает ВСЮ
    /// выборку «ещё не готовой», поэтому сбрасывать и читать надо
    /// ровно столько, сколько записываем.
    u32 stampsUsed() const { return passTiming_ ? STAMPS_PER_FRAME : 2; }
    u64                      swapchainRebuilds_ = 0;
    u64                      surfaceReturns_ = 0;
    VkResult                 lastPresent_ = VK_SUCCESS;
    bool                     deviceLost_  = false;
    /// Ответ Vulkan: VK_ERROR_DEVICE_LOST — запомнить и сказать в журнал
    /// (один раз).
    void noteResult(VkResult r, const char* where);
    bool                     needsResize_ = false;
    /// Почему цепочку пересоздают: кто попросил (needsResize_) или
    /// почему кадр не начался. Для строки журнала onResize.
    const char*              resizeWhy_ = nullptr;
    /// Поворот экрана, каким его видит драйвер (в отличие от того,
    /// какой мы просим через preTransform).
    VkSurfaceTransformFlagBitsKHR displayTransform_ =
        VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    /// Мы сами попросили preTransform, не совпадающий с поворотом
    /// экрана, — значит ответ SUBOPTIMAL на показе ожидаем и не
    /// является поводом пересоздавать цепочку.
    bool                     presentMayBeSuboptimal_ = false;
    u32                      suboptimalPresents_ = 0;
    /// Как часто перепроверять размер окна, пока показ отвечает
    /// SUBOPTIMAL: примерно раз в секунду при 60 кадрах.
    static constexpr u32     SUBOPTIMAL_RECHECK = 60;
    u32                      imgIdx_ = 0;
    bool                     frameStarted_ = false;

    /// Пакет передач: буфер и забор переиспользуются между кадрами.
    struct TransferSlot {
        VkCommandBuffer cmd   = VK_NULL_HANDLE;
        VkFence         fence = VK_NULL_HANDLE;
        bool            submitted = false;
    };
    TransferSlot             transfers_[TRANSFER_SLOTS];
    u32                      transferSlot_    = 0;
    u64                      transferBatchNo_ = 0;
    VkCommandBuffer          transferCmd_     = VK_NULL_HANDLE;

    // ---- Снимок кадра ----
    /// Заливка картинки цепочки до проходов кадра (beginFrame).
    void recordPrefill();
    /// Копия картинки цепочки в captureBuf_ после проходов (endFrame).
    bool recordCapture();
    enum class CaptureState : u8 { Idle, Requested, Recorded };
    bool                     captureWanted_ = false;
    bool                     captureUsable_ = false;
    CaptureState             captureState_  = CaptureState::Idle;
    bool                     captureFill_   = false;
    u8                       captureFillRgba_[4] = {};
    /// Слот кадра, в чьём командном буфере записана копия: его забор
    /// и говорит, что снимок готов.
    u32                      captureSlot_    = 0;
    u64                      capturePresent_ = 0;
    VkExtent2D               captureExtent_{};
    Buffer                   captureBuf_;
};

} // namespace vk
