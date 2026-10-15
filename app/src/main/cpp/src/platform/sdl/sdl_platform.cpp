/**
 * @file sdl_platform.cpp
 * @brief Платформа SDL3: окно, звук, службы и цикл на компьютере.
 */
#include "sdl_platform.h"
#include "../desktop_input.h"
#include "../../core/crashlog.h"
#include "../../core/file_io.h"
#include "../../core/job_system.h"
#include "../../core/log.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <cmath>
#include <mutex>
#include <string>
#include <vector>

namespace platform {

// ============================================================
// Окно
// ============================================================

i32 SdlWindow::width() const {
    int w = 0, h = 0;
    if (window_) SDL_GetWindowSizeInPixels(window_, &w, &h);
    return w;
}

i32 SdlWindow::height() const {
    int w = 0, h = 0;
    if (window_) SDL_GetWindowSizeInPixels(window_, &w, &h);
    return h;
}

void SdlWindow::vulkanExtensions(std::vector<const char*>& out) const {
    Uint32 n = 0;
    const char* const* exts = SDL_Vulkan_GetInstanceExtensions(&n);
    for (Uint32 i = 0; exts && i < n; ++i) out.push_back(exts[i]);
}

void SdlWindow::setMouseCaptured(bool on) {
    if (!window_ || on == captured_) return;
    if (!SDL_SetWindowRelativeMouseMode(window_, on)) {
        LOGW("SDL: захват курсора: %s", SDL_GetError());
        return;
    }
    captured_ = on;
}

void SdlWindow::setTextInput(bool on) {
    if (!window_ || on == textInput_) return;
    const bool ok = on ? SDL_StartTextInput(window_) : SDL_StopTextInput(window_);
    if (!ok) { LOGW("SDL: ввод текста: %s", SDL_GetError()); return; }
    textInput_ = on;
}

bool SdlWindow::setFullscreen(bool on) {
    if (!window_) return false;
    if (on == fullscreen()) return true;
    // Без режима экрана SDL3 делает «полный экран на рабочем столе»:
    // окно без рамки во весь монитор, разрешение не меняется, и
    // Alt+Tab не перестраивает экран.
    if (!SDL_SetWindowFullscreenMode(window_, nullptr) ||
        !SDL_SetWindowFullscreen(window_, on)) {
        LOGW("SDL: полный экран: %s", SDL_GetError());
        return false;
    }
    return true;
}

bool SdlWindow::fullscreen() const {
    return window_ && (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) != 0;
}

bool SdlWindow::windowedSize(i32& w, i32& h) const {
    if (!window_ || fullscreen()) return false;
    int ww = 0, hh = 0;
    if (!SDL_GetWindowSize(window_, &ww, &hh) || ww <= 0 || hh <= 0) return false;
    w = ww; h = hh;
    return true;
}

void SdlWindow::setWindowedSize(i32 w, i32 h) {
    if (!window_ || w <= 0 || h <= 0) return;
    // Не больше рабочей области экрана, на котором окно, с рамкой:
    // сохранённый размер бывает с другого монитора (облако Steam), а
    // первый запуск на ноутбуке 1366×768 уводил низ окна под панель
    // задач (WINDOWS_PRODUCT_AUDIT.md, Н10).
    SDL_Rect area{};
    const SDL_DisplayID display = SDL_GetDisplayForWindow(window_);
    if (!display || !SDL_GetDisplayUsableBounds(display, &area)) area = SDL_Rect{};
    int top = 0, left = 0, bottom = 0, right = 0;
    if (!SDL_GetWindowBordersSize(window_, &top, &left, &bottom, &right))
        top = left = bottom = right = 0;
    const WindowFit fit = fitWindow(w, h, area.w, area.h, left + right, top + bottom,
                                    MIN_WINDOW_W, MIN_WINDOW_H);
    if (fit.w != w || fit.h != h)
        LOGI("SDL: окно %dx%d не влезает в рабочую область %dx%d — %dx%d",
             (int)w, (int)h, area.w, area.h, (int)fit.w, (int)fit.h);
    if (!SDL_SetWindowSize(window_, fit.w, fit.h)) {
        LOGW("SDL: размер окна: %s", SDL_GetError());
        return;
    }
    SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
}

f32 SdlWindow::refreshRate() const {
    if (!window_) return 0.f;
    const SDL_DisplayID display = SDL_GetDisplayForWindow(window_);
    if (!display) return 0.f;
    // 0 в refresh_rate — SDL частоты не знает.
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(display);
    return mode && mode->refresh_rate > 0.f ? mode->refresh_rate : 0.f;
}

bool SdlWindow::setIcon(const IconImage* images, u32 count) {
    if (!window_ || !images || count == 0) return false;
    // Картинки не копируются: SDL берёт пиксели на время вызова и
    // делает из них значок системы сам.
    auto surfaceOf = [](const IconImage& im) -> SDL_Surface* {
        if (!im.rgba || im.w <= 0 || im.h <= 0) return nullptr;
        return SDL_CreateSurfaceFrom(im.w, im.h, SDL_PIXELFORMAT_RGBA32,
                                     const_cast<u8*>(im.rgba), im.w * 4);
    };
    SDL_Surface* base = surfaceOf(images[0]);
    if (!base) return false;
    for (u32 i = 1; i < count; ++i) {
        if (SDL_Surface* alt = surfaceOf(images[i])) {
            if (!SDL_AddSurfaceAlternateImage(base, alt))
                LOGW("SDL: значок %dx%d не добавлен: %s", images[i].w, images[i].h, SDL_GetError());
            SDL_DestroySurface(alt);   // у основной — своя ссылка
        }
    }
    const bool ok = SDL_SetWindowIcon(window_, base);
    if (ok) LOGI("окно: значок %dx%d (картинок %u) — из вектора логотипа", images[0].w, images[0].h, count);
    else    LOGW("SDL_SetWindowIcon: %s", SDL_GetError());
    SDL_DestroySurface(base);
    return ok;
}

bool SdlWindow::createSurface(VkInstance instance, VkSurfaceKHR* out) const {
    if (!window_) return false;
    if (!SDL_Vulkan_CreateSurface(window_, instance, nullptr, out)) {
        LOGE("SDL_Vulkan_CreateSurface: %s", SDL_GetError());
        return false;
    }
    return true;
}

// ============================================================
// Звук
// ============================================================

namespace {
void SDLCALL onAudio(void* user, SDL_AudioStream* stream, int additional, int /*total*/) {
    static_cast<SdlAudioOutput*>(user)->feed(stream, additional);
}
} // namespace

bool SdlAudioOutput::available() const {
    return SDL_WasInit(SDL_INIT_AUDIO) != 0;
}

bool SdlAudioOutput::open(u32 rate, Fill fill, Lost /*lost*/, void* user) {
    close();
    if (!available()) return false;
    fill_ = fill;
    user_ = user;
    rate_ = rate;
    // Поток сам переводит наш формат в формат устройства и переезжает на
    // новое устройство по умолчанию: потерь потока, как у AAudio, нет.
    SDL_AudioSpec spec{ SDL_AUDIO_F32, 2, (int)rate };
    stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, onAudio, this);
    if (!stream_) {
        LOGE("SDL: звуковой поток не открыт: %s", SDL_GetError());
        return false;
    }
    LOGI("SDL: звуковой поток открыт, %u Гц, 2 канала", rate);
    return true;
}

bool SdlAudioOutput::start() {
    if (!stream_) return false;
    if (!SDL_ResumeAudioStreamDevice(stream_)) {
        LOGE("SDL: звуковой поток не запущен: %s", SDL_GetError());
        close();
        return false;
    }
    return true;
}

void SdlAudioOutput::close() {
    if (!stream_) return;
    SDL_DestroyAudioStream(stream_);
    stream_ = nullptr;
}

void SdlAudioOutput::feed(SDL_AudioStream* stream, int bytes) {
    if (bytes <= 0 || !fill_) return;
    const u32 frames = (u32)bytes / (u32)(sizeof(f32) * 2);
    if (frames == 0) return;
    buf_.resize((usize)frames * 2);
    fill_(user_, buf_.data(), frames);
    SDL_PutAudioStreamData(stream, buf_.data(), (int)(frames * sizeof(f32) * 2));
}

// ============================================================
// Службы
// ============================================================

i32 SdlServices::densityDpi() const {
    // Android считает dp от 160 точек на дюйм; масштаб экрана SDL — то
    // же отношение.
    if (!window_) return 0;
    const float scale = SDL_GetWindowDisplayScale(window_);
    return scale > 0.f ? (i32)std::lround(scale * 160.f) : 0;
}

bool SdlServices::copyToClipboard(const char* text) {
    if (!text) return false;
    if (!SDL_SetClipboardText(text)) {
        LOGW("буфер обмена: %s", SDL_GetError());
        return false;
    }
    return true;
}

namespace {
void SDLCALL onPicked(void* user, const char* const* files, int /*filter*/) {
    auto* s = static_cast<SdlServices*>(user);
    if (!files) {
        LOGW("выбор файла: %s", SDL_GetError());
        s->picked(nullptr);
        return;
    }
    s->picked(files[0]);   // nullptr — выбор отменён
}
} // namespace

bool SdlServices::openFilePicker() {
    {
        std::lock_guard<std::mutex> lk(pickMutex_);
        pending_ = true;
        picked_.clear();
    }
    SDL_ShowOpenFileDialog(onPicked, this, window_, nullptr, 0, nullptr, false);
    return true;
}

void SdlServices::picked(const char* path) {
    std::lock_guard<std::mutex> lk(pickMutex_);
    pending_ = false;
    picked_ = path ? path : "";
    if (path) LOGI("выбор файла: %s", path);
    else      LOGI("выбор файла: отменён");
}

std::string SdlServices::takePickedFile() {
    std::lock_guard<std::mutex> lk(pickMutex_);
    std::string out;
    out.swap(picked_);
    return out;
}

bool SdlServices::filePickerPending() const {
    std::lock_guard<std::mutex> lk(pickMutex_);
    return pending_;
}

bool SdlServices::showFatalError(const char* title, const char* text) {
    // Окна может не быть вовсе (оно и не открылось) — тогда без
    // родителя. SDL показывает такое окно и до SDL_Init.
    if (!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, text, window_)) {
        LOGW("окно ошибки не показано: %s", SDL_GetError());
        return false;
    }
    return true;
}

// ============================================================
// Платформа
// ============================================================

SdlPlatform::~SdlPlatform() {
    audio.close();
    if (window.native()) SDL_DestroyWindow(window.native());
    window.reset(nullptr);
    services.setWindow(nullptr);
    if (vulkanLoaded_) SDL_Vulkan_UnloadLibrary();
    SDL_Quit();
}

bool SdlPlatform::init(const char* title, i32 width, i32 height,
                       const char* org, const char* app, const char* instanceLock) {
    // Касание сенсорного экрана — пальцем, и только им: по умолчанию SDL
    // делает из него ещё и мышь, и каждое касание доходило бы дважды
    // (WINDOWS_PRODUCT_AUDIT.md, Н12). Мышь из касаний ниже отсекается и
    // по SDL_TOUCH_MOUSEID — на случай, если подсказку не примут.
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        LOGE("SDL_Init: %s", SDL_GetError());
        return false;
    }
    // Звук — не условие запуска: без него игра идёт молча.
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
        LOGW("SDL: звука нет: %s", SDL_GetError());

    if (char* pref = SDL_GetPrefPath(org, app)) {
        std::string dir = pref;
        SDL_free(pref);
        // На Windows путь кончается на «\», на остальных — на «/».
        if (!dir.empty() && (dir.back() == '/' || dir.back() == '\\')) dir.pop_back();
        services.setDataDir(dir);
    }

    // Одна копия на каталог данных — до окна: вторая копия не открывает
    // окна, а говорит, что программа уже запущена (WINDOWS_PRODUCT_AUDIT.md,
    // Н15). Замок не взять (нет прав) — не причина не играть.
    if (instanceLock && *instanceLock && !services.dataDir().empty()) {
        const std::string lock = services.dataDir() + "/" + instanceLock;
        switch (sys::holdExclusive(lock.c_str())) {
            case sys::Hold::Held: break;
            case sys::Hold::Busy:
                LOGW("SDL: замок %s держит другая копия программы", lock.c_str());
                alreadyRunning_ = true;
                return false;
            case sys::Hold::Failed:
                LOGW("SDL: замок %s не взят — две копии не отличить", lock.c_str());
                break;
        }
    }

    // Vulkan — до окна, отдельным вопросом: окно с Vulkan без него тоже
    // не откроется, но причину тогда не отличить от любой другой. SDL
    // грузит загрузчик и спрашивает, умеет ли он окна (VK_KHR_surface).
    // На Windows vulkan-1.dll ставит драйвер видеокарты, а программа
    // берёт её отложенно (tools/desktop/CMakeLists.txt): без драйвера она
    // запускается и доходит досюда, а не падает до main с системным
    // окном «не найден vulkan-1.dll».
    if (!SDL_Vulkan_LoadLibrary(nullptr)) {
        LOGE("Vulkan: недоступен: %s", SDL_GetError());
        vulkanMissing_ = true;
        return false;
    }
    vulkanLoaded_ = true;

    SDL_Window* w = SDL_CreateWindow(title, width, height,
        SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!w) {
        LOGE("SDL_CreateWindow: %s", SDL_GetError());
        return false;
    }
    window.reset(w);
    services.setWindow(w);
    // Меньше этого опорный холст интерфейса не читается (Н10).
    if (!SDL_SetWindowMinimumSize(w, MIN_WINDOW_W, MIN_WINDOW_H))
        LOGW("SDL: наименьший размер окна: %s", SDL_GetError());
    // Первое окно — тоже в рабочей области: 1280×720 с рамкой на
    // ноутбуке 1366×768 выше неё.
    window.setWindowedSize(width, height);
    return true;
}

std::string programDir() {
    const char* base = SDL_GetBasePath();   // строка SDL, освобождать не нужно
    if (!base || !*base) return {};
    std::string dir = base;
    if (dir.back() == '/' || dir.back() == '\\') dir.pop_back();
    return dir;
}

// ============================================================
// Цикл
// ============================================================

namespace {

/// Клавиша по месту (scancode), а не по букве раскладки: на русской
/// раскладке буква на месте W — «ц», и по букве WASD не работали бы.
KeyCode keyCode(SDL_Scancode s) {
    if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z)
        return (KeyCode)((u16)KeyCode::A + (u16)(s - SDL_SCANCODE_A));
    if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_9)
        return (KeyCode)((u16)KeyCode::Num1 + (u16)(s - SDL_SCANCODE_1));
    if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F12)
        return (KeyCode)((u16)KeyCode::F1 + (u16)(s - SDL_SCANCODE_F1));
    switch (s) {
        case SDL_SCANCODE_0:         return KeyCode::Num0;
        case SDL_SCANCODE_ESCAPE:    return KeyCode::Escape;
        case SDL_SCANCODE_TAB:       return KeyCode::Tab;
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER:  return KeyCode::Enter;
        case SDL_SCANCODE_BACKSPACE: return KeyCode::Backspace;
        case SDL_SCANCODE_SPACE:     return KeyCode::Space;
        case SDL_SCANCODE_DELETE:    return KeyCode::Delete;
        case SDL_SCANCODE_LSHIFT:    return KeyCode::LShift;
        case SDL_SCANCODE_RSHIFT:    return KeyCode::RShift;
        case SDL_SCANCODE_LCTRL:     return KeyCode::LCtrl;
        case SDL_SCANCODE_RCTRL:     return KeyCode::RCtrl;
        case SDL_SCANCODE_LALT:      return KeyCode::LAlt;
        case SDL_SCANCODE_RALT:      return KeyCode::RAlt;
        case SDL_SCANCODE_UP:        return KeyCode::Up;
        case SDL_SCANCODE_DOWN:      return KeyCode::Down;
        case SDL_SCANCODE_LEFT:      return KeyCode::Left;
        case SDL_SCANCODE_RIGHT:     return KeyCode::Right;
        default:                     return KeyCode::Unknown;
    }
}

/// Клавиатура как геймпад — для приложения, которое клавиатуру само
/// не берёт (App::onKeyboard): кнопки — в кнопки, WASD и стрелки — в
/// стики. Что кнопка значит, решает приложение (App::onKey).
bool keyboardKey(KeyCode k, Key& out) {
    switch (k) {
        case KeyCode::Escape: out = Key::Back;      return true;
        case KeyCode::P:      out = Key::Start;     return true;
        case KeyCode::Space:  out = Key::PadA;      return true;
        case KeyCode::Q:      out = Key::PadB;      return true;
        case KeyCode::F:      out = Key::PadX;      return true;
        case KeyCode::E:      out = Key::PadY;      return true;
        case KeyCode::Z:      out = Key::PadL1;     return true;
        case KeyCode::C:      out = Key::PadR1;     return true;
        case KeyCode::LCtrl:  out = Key::PadL2;     return true;
        case KeyCode::R:      out = Key::PadR2;     return true;
        case KeyCode::LShift: out = Key::PadThumbL; return true;
        case KeyCode::F3:     out = Key::Debug;     return true;
        default:              return false;
    }
}

bool mouseButton(Uint8 b, MouseButton& out) {
    switch (b) {
        case SDL_BUTTON_LEFT:   out = MouseButton::Left;   return true;
        case SDL_BUTTON_RIGHT:  out = MouseButton::Right;  return true;
        case SDL_BUTTON_MIDDLE: out = MouseButton::Middle; return true;
        case SDL_BUTTON_X1:     out = MouseButton::X1;     return true;
        case SDL_BUTTON_X2:     out = MouseButton::X2;     return true;
        default:                return false;
    }
}

bool gamepadKey(Uint8 button, Key& out) {
    switch (button) {
        case SDL_GAMEPAD_BUTTON_SOUTH:          out = Key::PadA;      return true;
        case SDL_GAMEPAD_BUTTON_EAST:           out = Key::PadB;      return true;
        case SDL_GAMEPAD_BUTTON_WEST:           out = Key::PadX;      return true;
        case SDL_GAMEPAD_BUTTON_NORTH:          out = Key::PadY;      return true;
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:  out = Key::PadL1;     return true;
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: out = Key::PadR1;     return true;
        case SDL_GAMEPAD_BUTTON_LEFT_STICK:     out = Key::PadThumbL; return true;
        case SDL_GAMEPAD_BUTTON_RIGHT_STICK:    out = Key::PadThumbR; return true;
        case SDL_GAMEPAD_BUTTON_START:          out = Key::Start;     return true;
        case SDL_GAMEPAD_BUTTON_BACK:           out = Key::Back;      return true;
        case SDL_GAMEPAD_BUTTON_DPAD_UP:        out = Key::PadUp;     return true;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN:      out = Key::PadDown;   return true;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT:      out = Key::PadLeft;   return true;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:     out = Key::PadRight;  return true;
        default:                                return false;
    }
}

f32 axisValue(Sint16 v) { return v < 0 ? (f32)v / 32768.f : (f32)v / 32767.f; }

} // namespace

void runSdl(SdlPlatform& platform, App& a) {
    crash::step("старт планировщика задач");
    jobs::gJobs.start();

    SDL_Window* win = platform.window.native();
    a.onWindowInit();

    PadState sticks;
    std::vector<Key> released;
    bool mouseDown = false;
    bool minimized = false;
    bool quit = false;

    auto pixelScale = [&]() -> f32 {
        const float d = win ? SDL_GetWindowPixelDensity(win) : 1.f;
        return d > 0.f ? d : 1.f;
    };
    auto sendSticks = [&]() { if (a.acceptsInput()) a.onPadAxes(sticks.sum()); };

    while (!quit) {
        SDL_Event e;
        bool sticksChanged = false;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
                case SDL_EVENT_QUIT:
                case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                    quit = true;
                    break;
                case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                // Окно ушло на монитор с другим масштабом: плотность
                // другая, и интерфейс перечитывает её вместе с размером
                // (Н13).
                case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
                    if (!minimized) a.onWindowResized();
                    break;
                case SDL_EVENT_WINDOW_FOCUS_GAINED: a.onFocus(true);  break;
                case SDL_EVENT_WINDOW_FOCUS_LOST:   a.onFocus(false); break;
                case SDL_EVENT_WINDOW_MINIMIZED:
                    // Свёрнутому окну рисовать некуда: как на телефоне,
                    // окно уходит и возвращается.
                    if (!minimized) { minimized = true; a.onWindowTerm(); }
                    break;
                case SDL_EVENT_WINDOW_RESTORED:
                    if (minimized) { minimized = false; a.onWindowInit(); }
                    break;
                case SDL_EVENT_LOW_MEMORY:
                    a.onLowMemory();
                    break;

                // ---- Мышь ----
                //
                // Сначала — приложению (App::onMouseButton). Не взяло —
                // левая кнопка становится пальцем: интерфейс жмут ею.
                // Отпускание доходит пальцем всегда, если палец был:
                // иначе касание, начатое в меню, повисло бы, когда меню
                // закроется под курсором.
                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                case SDL_EVENT_MOUSE_BUTTON_UP: {
                    if (!a.acceptsInput()) break;
                    if (e.button.which == SDL_TOUCH_MOUSEID) break;   // это палец (Н12)
                    const bool down = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                    const f32 k = pixelScale();
                    MouseButton mb;
                    const bool known = mouseButton(e.button.button, mb);
                    const bool took = known && a.onMouseButton(mb, down, e.button.x * k,
                                                                e.button.y * k);
                    if (e.button.button != SDL_BUTTON_LEFT) break;
                    if (down ? (took || mouseDown) : !mouseDown) break;
                    mouseDown = down;
                    TouchEvent t;
                    t.phase = down ? TouchPhase::Down : TouchPhase::Up;
                    t.pointerId = 1;
                    t.mouse = true;
                    t.x = e.button.x * k; t.y = e.button.y * k;
                    t.timeSec = (f32)SDL_GetTicks() / 1000.f;
                    a.onTouch(t);
                    break;
                }
                case SDL_EVENT_MOUSE_MOTION: {
                    if (!a.acceptsInput()) break;
                    if (e.motion.which == SDL_TOUCH_MOUSEID) break;   // это палец (Н12)
                    const f32 k = pixelScale();
                    a.onMouseMove(e.motion.x * k, e.motion.y * k,
                                  e.motion.xrel * k, e.motion.yrel * k);
                    if (mouseDown) {
                        TouchEvent t;
                        t.phase = TouchPhase::Move;
                        t.pointerId = 1;
                        t.mouse = true;
                        t.x = e.motion.x * k; t.y = e.motion.y * k;
                        t.timeSec = (f32)SDL_GetTicks() / 1000.f;
                        a.onTouch(t);
                    }
                    break;
                }
                case SDL_EVENT_MOUSE_WHEEL:
                    if (a.acceptsInput()) {
                        const f32 dy = e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED
                                     ? -e.wheel.y : e.wheel.y;
                        if (dy != 0.f) a.onMouseWheel(dy);
                    }
                    break;
                case SDL_EVENT_TEXT_INPUT:
                    if (a.acceptsInput() && e.text.text) a.onText(e.text.text);
                    break;

                // ---- Сенсорный экран ----
                case SDL_EVENT_FINGER_DOWN:
                case SDL_EVENT_FINGER_UP:
                case SDL_EVENT_FINGER_MOTION:
                case SDL_EVENT_FINGER_CANCELED:
                    if (a.acceptsInput()) {
                        TouchEvent t;
                        t.phase = e.type == SDL_EVENT_FINGER_DOWN ? TouchPhase::Down
                                : e.type == SDL_EVENT_FINGER_UP   ? TouchPhase::Up
                                : e.type == SDL_EVENT_FINGER_MOTION ? TouchPhase::Move
                                                                    : TouchPhase::Cancel;
                        // Пальцы — после мыши: у неё номер 1.
                        t.pointerId = 2 + (i32)(e.tfinger.fingerID & 0x3FFFFFFF);
                        t.x = e.tfinger.x * (f32)platform.window.width();
                        t.y = e.tfinger.y * (f32)platform.window.height();
                        t.timeSec = (f32)SDL_GetTicks() / 1000.f;
                        a.onTouch(t);
                    }
                    break;

                // ---- Клавиатура ----
                //
                // Сначала — приложению по месту клавиши (App::onKeyboard);
                // не взяло — клавиатура как геймпад. Повтор при
                // удержании нужен только стиранию в поле ввода.
                case SDL_EVENT_KEY_DOWN:
                case SDL_EVENT_KEY_UP: {
                    if (!a.acceptsInput()) break;
                    const bool down = e.type == SDL_EVENT_KEY_DOWN;
                    const KeyCode code = keyCode(e.key.scancode);
                    if (e.key.repeat) {
                        if (platform.window.textInput() && code == KeyCode::Backspace)
                            a.onKeyboard(code, true);
                        break;
                    }
                    if (code != KeyCode::Unknown && a.onKeyboard(code, down)) break;
                    if (sticks.key(code, down)) { sticksChanged = true; break; }
                    Key k;
                    if (keyboardKey(code, k)) a.onKey(k, down);
                    break;
                }

                // ---- Геймпад ----
                case SDL_EVENT_GAMEPAD_ADDED:
                    if (SDL_OpenGamepad(e.gdevice.which))
                        LOGI("SDL: геймпад подключён");
                    break;
                // Геймпад отключился (сел, ушёл из Bluetooth): закрыть,
                // стики — в ноль, нажатое — отпустить. Иначе персонаж шёл
                // бы, камера крутилась, а курок «держал» защиту до
                // переподключения (Н9).
                case SDL_EVENT_GAMEPAD_REMOVED:
                    if (SDL_Gamepad* pad = SDL_GetGamepadFromID(e.gdevice.which))
                        SDL_CloseGamepad(pad);
                    LOGI("SDL: геймпад отключён");
                    sticks.padRemoved(released);
                    for (Key k : released) a.onKey(k, false);
                    sticksChanged = true;
                    break;
                case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                case SDL_EVENT_GAMEPAD_BUTTON_UP: {
                    Key k;
                    if (!gamepadKey(e.gbutton.button, k)) break;
                    const bool down = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
                    // Отпускание помнится и тогда, когда приложение ввод
                    // не берёт: иначе отключение отпустило бы её второй раз.
                    sticks.button(k, down);
                    if (a.acceptsInput()) a.onKey(k, down);
                    break;
                }
                case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
                    const f32 v = axisValue(e.gaxis.value);
                    switch (e.gaxis.axis) {
                        case SDL_GAMEPAD_AXIS_LEFTX:  sticks.pad.lx = v; break;
                        case SDL_GAMEPAD_AXIS_LEFTY:  sticks.pad.ly = v; break;
                        case SDL_GAMEPAD_AXIS_RIGHTX: sticks.pad.rx = v; break;
                        case SDL_GAMEPAD_AXIS_RIGHTY: sticks.pad.ry = v; break;
                        case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
                        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: {
                            // Курок — кнопка: нажат, когда выжат наполовину.
                            const bool left = e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER;
                            if (sticks.trigger(left, v) && a.acceptsInput())
                                a.onKey(left ? Key::PadL2 : Key::PadR2, left ? sticks.l2 : sticks.r2);
                            break;
                        }
                        default: break;
                    }
                    sticksChanged = true;
                    break;
                }
                default:
                    break;
            }
        }

        if (sticksChanged || sticks.moving()) sendSticks();

        if (quit || a.wantsQuit()) break;
        if (a.wantsFrames()) a.frame();
        else SDL_Delay(16);
    }

    a.shutdown();
    jobs::gJobs.stop();
}

} // namespace platform
