/**
 * @file ui_context.h
 * @brief Интерфейс: immediate-mode UI поверх Vulkan, HUD, меню.
 */
#pragma once
#include "../core/types.h"
#include "../vk/vk_context.h"
#include "ui_types.h"
#include "ui_renderer.h"
#include <functional>
#include <vector>
#include <string>
#include <utility>

namespace ui {

constexpr UiColor COL_WHITE  = rgba(255,255,255,255);
constexpr UiColor COL_BLACK  = rgba(  0,  0,  0,255);
constexpr UiColor COL_RED    = rgba(220, 50, 50,255);
constexpr UiColor COL_GREEN  = rgba( 80,200, 80,255);
constexpr UiColor COL_BLUE   = rgba( 60,120,220,255);
constexpr UiColor COL_PURPLE = rgba(160, 80,220,255);
constexpr UiColor COL_YELLOW = rgba(240,220, 60,255);
constexpr UiColor COL_GRAY   = rgba(140,140,140,255);

class UiContext {
public:
    void init(UiRenderer* r, i32 screenW, i32 screenH);
    void setScreen(i32 w, i32 h) { screenW_ = w; screenH_ = h; }

    void beginFrame();
    void endFrame();

    /// Обрезка по прямоугольнику в пикселях: рисунок и нажимаемые
    /// области не выходят за него до `clearClip()`. Прокручиваемый
    /// список ставит её на свою область — строка на краю видна
    /// частью и нажимается только там, где видна. Вложенной обрезки
    /// нет: новая заменяет прежнюю. Кадр начинается без неё.
    void setClip(Rect r);
    void clearClip();

    /// Сколько вершин положено в этом кадре; затухание и масштаб
    /// положенных (UiRenderer::fadeScale).
    usize vertexCount() const { return r_ ? r_->vertexCount() : 0; }
    void fadeScale(usize from, usize to, float scale, float alpha) {
        if (r_) r_->fadeScale(from, to, scale, alpha);
    }

    /// ---- Примитивы ----
    void rect(float x, float y, float w, float h, UiColor c);
    void rectOutline(float x, float y, float w, float h, float thickness, UiColor c);
    /// Прямоугольник со срезанными под 45° углами (дизайн-система, §1):
    /// три прямоугольника и четыре треугольника. cut — катет среза в
    /// пикселях; ноль — обычный прямоугольник.
    void cutRect(float x, float y, float w, float h, float cut, UiColor c);
    /// Его рамка: четыре прямые и четыре косые полосы толщиной t.
    void cutRectOutline(float x, float y, float w, float h, float cut,
                        float t, UiColor c);
    /// Штриховка: косые полосы «/» шириной width через каждые step
    /// пикселей, обрезанные по прямоугольнику со срезом cut. Признак
    /// недоступного помимо цвета (дизайн-система, §9).
    void hatch(float x, float y, float w, float h, float cut,
               float step, float width, UiColor c);
    /// Прямоугольник с картинкой снаружи (см. UiRenderer::setImage).
    /// Без установленной картинки рисует заливку цветом c.
    /// u0..v1 — какая часть картинки: по умолчанию вся.
    void imageQuad(ImageSlot slot, float x, float y, float w, float h,
                   UiColor c, float u0 = 0.f, float v0 = 0.f,
                   float u1 = 1.f, float v1 = 1.f);
    /// Значок предмета из атласа — квадрат со стороной size.
    /// false — значка у предмета нет (номер пуст), ничего не нарисовано.
    /// Прямоугольник, закрашенный куском атласа интерфейса:
    /// значок кнопки, подложка. uv — [u0, v0, u1, v1].
    void atlasQuad(const float uv[4], float x, float y, float w, float h, UiColor c);
    /// Есть ли что показывать в imageQuad.
    bool hasImage(ImageSlot slot) const;
    /// Картинка для imageQuad; владеет ею вызывающий.
    void setImage(ImageSlot slot, VkImageView view, VkSampler sampler);
    void text(const std::string& s, float x, float y, float scale, UiColor c);

    /// Куда складывать всё, что вышло на экран буквами.
    ///
    /// Спросить «что написано на экране» иначе нечем: интерфейс
    /// собирается в вершины, и по ним строку обратно не прочесть.
    /// Проверка языка, спрашивавшая вместо экрана словарь, ровно на
    /// этом и промахнулась: перевод существовал, а место показа
    /// звало имя напрямую и об этом никто не знал.
    ///
    /// В игре указатель нулевой, и цена — одна проверка на строку.
    void setTextSink(std::vector<std::string>* sink) { textSink_ = sink; }
    /// Круг и кольцо в пикселях экрана. Экранные кнопки и джойстик
    /// круглые: из прямоугольников они выглядят как лесенка.
    void circle(float cx, float cy, float r, UiColor c, int segments = 24);
    /// Четырёхугольник по вершинам в пикселях экрана, по кругу (обход —
    /// любой: отсечения граней у интерфейса нет). Грань изометрического
    /// куба — параллелограмм, прямоугольником её не нарисовать.
    void quad(float x0, float y0, float x1, float y1,
              float x2, float y2, float x3, float y3, UiColor c);
    void ring(float cx, float cy, float rInner, float rOuter, UiColor c,
              int segments = 24);
    float textWidth(const std::string& s, float scale) const;
    /// Текст с переносом по словам. Возвращает занятую высоту.
    ///
    /// Реплика NPC рисовалась одной строкой и уходила за панель.
    /// Перенос по словам, а не по символам: рвать слово посреди —
    /// хуже, чем перенести его целиком.
    float textWrapped(const std::string& s, float x, float y,
                      float maxWidth, float scale, UiColor c);
    /// Сколько места займёт такой текст, ничего не рисуя.
    float wrappedHeight(const std::string& s, float maxWidth, float scale) const;
    /// Та же высота с запасом: перенос и шаг строки — по пикселю шрифта
    /// с запасом на округление (glyphPxBound), а не по округлённому на
    /// этом экране. В точках она одна на любом экране (Р16) и не меньше
    /// wrappedHeight: по более широкой букве строк не меньше. По ней —
    /// форма раскладки, которая зависит от высоты текста (колонки
    /// ответов разговора): по настоящей она на разных экранах выходила
    /// разной.
    float wrappedHeightBound(const std::string& s, float maxWidth, float scale) const;
    /// Те же строки, что нарисует textWrapped, — для текста, который
    /// выравнивают иначе, чем по левому краю (заголовок посередине).
    std::vector<std::string> wrappedLines(const std::string& s, float maxWidth,
                                          float scale) const;
    float textHeight(float scale) const { return 7.f * glyphPx(scale); }
    /// Высота строки с запасом на округление пикселя шрифта
    /// (glyphPxBound): в точках одна на любом экране (Р16). Ряды под
    /// строками текста — по ней: по округлённой на 4:3 подпись в точках
    /// на 37,5 % мельче, чем на телефоне, основной текст — на 25 %
    /// крупнее, и ряды под ними съезжали на десяток точек.
    float textHeightBound(float scale) const { return 7.f * glyphPxBound(scale); }
    /// Шаг строки с запасом — как lineStep, по glyphPxBound.
    float lineStepBound(float scale) const { return 9.f * glyphPxBound(scale); }
    /// Шаг строки при переносе: высота глифа и два пикселя шрифта.
    float lineStep(float scale) const { return 9.f * glyphPx(scale); }

    /// ---- Размер букв ----
    ///
    /// Ступень шрифта (у Galdhold — theme::TEXT_*) — не пиксели экрана. Раньше она
    /// ими была: «BODY = 2» значило два пикселя экрана на пиксель
    /// шрифта на любом телефоне, и на плотном экране 2400x1080 текст
    /// выходил в 14 пикселей — меньше трёх миллиметров, в строке
    /// настроек высотой 112. Дробные ступени (1.3, 1.6) к тому же
    /// рисовали буквы неровно: часть столбцов глифа в один пиксель,
    /// часть в два, и «B» с «8» сливались.
    ///
    /// Теперь ступень умножается на `textUnitPx` — сколько пикселей
    /// экрана в единице ступени при этой плотности и масштабе
    /// интерфейса (theme::TEXT_DP_PER_UNIT) — и округляется до целого:
    /// пиксель шрифта всегда целый квадрат пикселей экрана. Без
    /// UiSystem (в проверках самого контекста) единица — один пиксель.
    void  setTextUnitPx(float px) { textUnitPx_ = px > 0.f ? px : 1.f; }
    float textUnitPx() const { return textUnitPx_; }
    /// Пикселей экрана на пиксель шрифта при ступени `scale`: целое,
    /// не меньше одного.
    float glyphPx(float scale) const;
    /// Пиксель шрифта с запасом на округление: ступень по единице без
    /// округления и полточки сверху — в точках одна величина на любом
    /// экране; не меньше glyphPx и там, где точка мельче пикселя (там
    /// полточки округления не покрывают).
    float glyphPxBound(float scale) const;
    /// Крупнейшая ступень не больше `scale`, при которой строка
    /// помещается в `maxW`. Мельче одного пикселя шрифт не бывает:
    /// что не влезло и так, обрезает вызывающий (fitText).
    /// `maxH` — то же по высоте глифа: подпись внутри полосы.
    float fitScale(const std::string& s, float maxW, float scale,
                   float maxH = 1e9f) const;
    /// Крупнейшая ступень от `scale` вниз до `floor`, при которой текст,
    /// перенесённый по словам (textWrapped), встаёт в рамку maxW x maxH.
    /// Не встал и на `floor` — `floor`: мельче предела подпись не
    /// ужимается (UI_DESIGN_SYSTEM.md, §9), лишнее обрезает рисующий.
    /// Там, где подпись можно перенести, — вместо fitScale: одна строка,
    /// ужатая по ширине, мельчала до пикселя шрифта (ROADMAP 4.2).
    float fitWrappedScale(const std::string& s, float maxW, float maxH, float scale,
                          float floor) const;
    /// Ступень подписей виджетов (ползунок, тумблер, выбор из
    /// списка). Экран, где их много в одной сетке, задаёт одну на
    /// всех — самую крупную, при которой встаёт каждая подпись, —
    /// чтобы соседние строки не были написаны разным размером, и
    /// возвращает обычную после себя. По умолчанию — основной текст.
    void  setWidgetTextScale(float s) { widgetScale_ = s; }
    float widgetTextScale() const { return widgetScale_; }
    /// Точки интерфейса (dp) в пиксели экрана — для виджетов, которым
    /// не передаётся раскладка. Задаёт UiSystem вместе с размером букв.
    void  setDpPx(float px) { dpPx_ = px > 0.f ? px : 1.f; }
    float dp(float v) const { return v * dpPx_; }

    /// Где на экране легла каждая строка — для проверок: текст не
    /// вылезает из своей кнопки и не наезжает на соседний.
    struct TextRun {
        std::string s;
        float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
        /// Пиксель шрифта, пикселей экрана: по нему — не мельче ли
        /// строка минимального кегля (h у обрезанной строки — видимая
        /// часть, по нему кегль не судят).
        float g = 0.f;
    };
    void setTextRunSink(std::vector<TextRun>* sink) { runSink_ = sink; }
    /// Прямоугольники нажимаемых областей этого кадра — для тех же
    /// проверок.
    std::vector<Rect> interactiveRects() const {
        std::vector<Rect> out;
        out.reserve(interactives_.size());
        for (const Interactive& it : interactives_) out.push_back(it.rect);
        return out;
    }
    /// Какие из них — крышки (pushCover): их назначение — накрыть то,
    /// что под ними.
    std::vector<bool> interactiveCovers() const {
        std::vector<bool> out;
        out.reserve(interactives_.size());
        for (const Interactive& it : interactives_) out.push_back(it.cover);
        return out;
    }
    /// Какие из них урезаны окном прокрутки: строка списка у края видна
    /// частью, и её зона законно меньше нормы касания.
    std::vector<bool> interactiveClipped() const {
        std::vector<bool> out;
        out.reserve(interactives_.size());
        for (const Interactive& it : interactives_) out.push_back(it.clipped);
        return out;
    }

    /// Как рисуется button(): толщина рамки и поля по бокам — в dp,
    /// подпись — ступенью шрифта. Числа задаёт игра (её оформление);
    /// до того кнопка рисуется этими.
    struct ButtonStyle {
        float strokeDp  = 2.f;
        float padDp     = 12.f;
        float textScale = 2.f;
    };
    void setButtonStyle(const ButtonStyle& s) { buttonStyle_ = s; }
    const ButtonStyle& buttonStyle() const { return buttonStyle_; }

    /// ---- Кнопка ----
    bool button(const std::string& label, Rect r, int interactiveIdx,
                UiColor bg, UiColor fg);

    // ---- Интерактивные области ----
    int  pushInteractiveRect(Rect r, std::function<void()> onTap);
    /// Крышка: зона, которая только забирает касания у того, что под
    /// ней, — всплывающая карточка поверх сетки. Сама ничего не делает.
    /// Кладётся после того, что накрывает, и до своих кнопок.
    int  pushCover(Rect r);
    /// Сколько областей положено в этом кадре.
    usize interactiveCount() const { return interactives_.size(); }
    /// Забыть области, положенные после `count`-й: нарисованное
    /// остаётся на экране, но не нажимается. Так редактор раскладки
    /// показывает HUD как в игре, не отдавая ему касаний, — они
    /// нужны кнопкам, которые игрок тащит.
    void dropInteractives(usize count) {
        if (count < interactives_.size()) interactives_.resize(count);
    }
    bool isInteractivePressed(int idx) const;

    /// ---- Наведение (мышь, К5: W3) ----
    /// Где свободный курсор; clearHover — курсора нет (палец, захват).
    void setHover(float x, float y) { hoverOn_ = true; hoverX_ = x; hoverY_ = y; }
    void clearHover() { hoverOn_ = false; hoverHit_ = false; }
    /// Где указатель мыши без нажатия, если он есть (метки карты:
    /// наведение — подпись, ROADMAP 3.3.9).
    bool  hovering() const { return hoverOn_; }
    float hoverX() const   { return hoverX_; }
    float hoverY() const   { return hoverY_; }
    /// Зона под курсором в прошлом кадре — верхняя, тем же правилом, что
    /// касание; крышка накрывает то, что под ней. false — ничего (или
    /// идёт нажатие: под пальцем подсвечивать нечего).
    bool hoveredRect(Rect& out, bool& cover) const {
        if (!hoverOn_ || !hoverHit_ || capture_.active) return false;
        out = hoverRect_; cover = hoverCover_;
        return true;
    }
    /// Отменить начатое нажатие: палец не отпустят как «тап». Зовёт
    /// прокрутка, когда палец поехал: иначе список, который листали,
    /// начав с тумблера, переключал этот тумблер при отпускании.
    void cancelPress();

    /// ---- Маршрутизация тача ----
    bool handleTouch(i32 id, float px, float py, int phase);

    // ---- Фокус: клавиатура и геймпад (К5, W6) ----
    //
    // Зон, по которым ходит фокус, отдельно никто не заводит: это те же
    // нажимаемые области кадра. Фокус помнит прямоугольник, а не номер:
    // список собирается заново каждый кадр, и номера плывут, а место
    // кнопки — нет. Уехала кнопка (прокрутка) — фокус берёт ближайшую
    // к прежнему месту.
    enum class NavDir : u8 { Up, Down, Left, Right };
    /// Фокус виден, пока последним вводом были клавиши или кнопки;
    /// касание и мышь его прячут, но место помнится.
    void setFocusVisible(bool on) { focusVisible_ = on; }
    bool focusVisible() const { return focusVisible_; }
    bool hasFocus() const { return focusOn_; }
    Rect focusRect() const { return focusRect_; }
    void setFocus(Rect r) { focusOn_ = true; focusRect_ = r; }
    void clearFocus() { focusOn_ = false; }
    /// Сверить фокус с зонами этого кадра: та же зона или ближайшая к
    /// прежнему месту; зон нет — фокуса нет. Зовётся в endFrame.
    void resolveFocus();
    /// Ближайшая зона в сторону d от фокуса. false — в ту сторону зон
    /// нет (или фокуса нет).
    bool moveFocus(NavDir d);
    /// Нажать зону под фокусом — тем же обработчиком, что касание.
    bool activateFocus();
    /// Шаг влево-вправо: ползунок и выбор из списка меняют значение, а
    /// не отдают фокус соседу. Задаёт виджет для своей зоны.
    void setAdjust(int idx, std::function<void(int)> adjust);
    /// Сделать шаг у зоны под фокусом; false — у неё шага нет.
    bool adjustFocus(int dir);
    /// Есть ли у зоны под фокусом шаг влево-вправо (подсказка «Изменить»).
    bool focusAdjustable() const;
    /// Зона под фокусом обрезана окном прокрутки — видна не целиком.
    /// full — её прямоугольник до обрезки.
    bool focusClipped(Rect& full) const;
    /// Можно ли встать на зону i этого кадра: видна, не крышка и не
    /// накрыта крышкой, положенной после неё.
    bool focusable(usize i) const;

    /// ---- Доступ к активному тачу (Phase 13) ----
    /// Позволяет слайдерам и drag-and-drop читать текущую позицию.
    bool  hasActivePointer() const { return pointerActive_; }
    i32   activePointerId()  const { return activePointerId_; }
    float pointerX()         const { return pointerX_; }
    float pointerY()         const { return pointerY_; }
    bool  pointerInside(Rect r) const {
        return pointerActive_ && r.contains(pointerX_, pointerY_);
    }
    /// Касание id ушло мимо интерфейса: ни его ход, ни отпускание сюда
    /// не придут (input::TouchInput шлёт их только касаниям, взятым
    /// интерфейсом), и указатель, оставленный нажатым, вёл бы списки и
    /// перетаскивание сам. Чужое касание не трогает.
    void releasePointer(i32 id) {
        if (pointerActive_ && activePointerId_ == id) {
            pointerActive_ = false;
            activePointerId_ = -1;
        }
    }

    /// ---- Доступ к размеру ----
    i32 screenWidth()  const { return screenW_; }
    i32 screenHeight() const { return screenH_; }

private:
    static bool sameRect(const Rect& a, const Rect& b);

    bool  focusOn_ = false, focusVisible_ = false;
    Rect  focusRect_{0.f, 0.f, 0.f, 0.f};
    /// Зона под фокусом в этом кадре; -1 — нет.
    int   focusIdx() const;

    bool  hoverOn_ = false, hoverHit_ = false, hoverCover_ = false;
    float hoverX_ = 0.f, hoverY_ = 0.f;
    Rect  hoverRect_{0.f, 0.f, 0.f, 0.f};

    struct Interactive {
        Rect rect;
        Rect full;              ///< до обрезки окном
        bool clipped = false;   ///< обрезана окном (setClip)
        bool cover   = false;   ///< крышка (pushCover)
        std::function<void()> onTap;
        std::function<void(int)> adjust;   ///< шаг влево-вправо (фокус)
        i32 ownerTouch = -1;
        bool pressed = false;
    };

    struct PendingTap {
        float px = 0.f, py = 0.f;
        bool  done = false;
    };

    /// Начатое нажатие живёт ОТДЕЛЬНО от списка прямоугольников.
    ///
    /// Интерфейс здесь immediate-mode: interactives_ собирается заново
    /// на каждом кадре, а beginFrame() очищает его. Нажатие же длится
    /// сотню миллисекунд, то есть пять-семь кадров. Пометка «этот
    /// прямоугольник держит палец номер N» жила внутри списка — и
    /// стиралась первой же перерисовкой. К моменту отпускания искать
    /// было уже некого, и обработчик не вызывался НИКОГДА, кроме
    /// случая, когда палец успевал подняться в том же кадре.
    ///
    /// Поэтому при нажатии запоминаем сам прямоугольник и его
    /// обработчик здесь: перерисовка их не трогает.
    struct Capture {
        bool  active = false;
        i32   touchId = -1;
        Rect  rect{0.f, 0.f, 0.f, 0.f};
        std::function<void()> onTap;
        bool  inside = false;
    };

    UiRenderer* r_ = nullptr;
    std::vector<std::string>* textSink_ = nullptr;
    std::vector<TextRun>*     runSink_  = nullptr;
    float textUnitPx_ = 1.f;
    float dpPx_       = 1.f;
    float widgetScale_ = 2.f;
    ButtonStyle buttonStyle_{};
    i32 screenW_ = 1080;
    i32 screenH_ = 1920;

    std::vector<Interactive> interactives_;
    std::vector<PendingTap>  pendingTaps_;
    Capture                  capture_;

    bool clipOn_   = false;
    Rect clipRect_ { 0.f, 0.f, 0.f, 0.f };

    /// Активный тач — тот, который начал первое касание в этом кадре
    /// и ещё не завершился. Используется для слайдеров и drag.
    bool  pointerActive_ = false;
    i32   activePointerId_ = -1;
    float pointerX_ = 0.f;
    float pointerY_ = 0.f;
};

} // namespace ui
