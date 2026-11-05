package voxel.engine;

import android.app.NativeActivity;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageManager;
import android.graphics.Rect;
import android.hardware.display.DisplayManager;
import android.hardware.input.InputManager;
import android.os.Build;
import android.os.Bundle;
import android.view.Display;
import android.view.DisplayCutout;
import android.view.InputDevice;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.window.OnBackInvokedCallback;
import android.window.OnBackInvokedDispatcher;

/**
 * Активность движка на Android: NativeActivity во весь экран.
 *
 * Её берут оба приложения: игра — через свою активность
 * (com.dpsmpx.galdhold.MainActivity, выбор файла), APK полигона — как
 * есть. Сделать то же из нативного кода нельзя: окном распоряжаются
 * только из главного потока, а игровой цикл крутится в своём.
 */
public class EngineActivity extends NativeActivity {

    /**
     * «Назад» с Android 13 — обратным вызовом (android_runner.cpp).
     * false — игра сейчас ввод не принимает (загрузка): нажатие её.
     */
    private static native boolean nativeBack();
    /** Безопасные отступы от выреза камеры, пиксели окна (android_window.cpp). */
    private static native void nativeSafeInsets(int left, int top, int right, int bottom);
    /** Частота экрана, Гц (android_window.cpp): по ней цель частоты кадров. */
    private static native void nativeScreenRefresh(float hz);
    /** Запас по теплу (android_window.cpp): по нему предел кадров (PERF-011). */
    private static native void nativeThermalHeadroom(float headroom);
    /** Геймпад отключился (android_runner.cpp): отпустить нажатое, сказать приложению. */
    private static native void nativePadRemoved();

    private OnBackInvokedCallback backCallback;
    private DisplayManager.DisplayListener displayListener;
    private InputManager.InputDeviceListener inputListener;
    /** Геймпады, подключённые сейчас (номера устройств ввода). */
    private final java.util.HashSet<Integer> pads = new java.util.HashSet<>();
    /**
     * Высота нижней части боковых полос жестов, которую игра просит
     * себе (reserveEdgeGestures): Android уважает не больше 200 dp на
     * край, остальное отбрасывает.
     */
    private static final int EDGE_EXCLUSION_DP = 200;
    /** Ширина полос системных жестов у левого и правого края, пиксели окна. */
    private int gestureLeft, gestureRight;
    /**
     * Запас по теплу — раз в THERMAL_POLL_MS, с прогнозом на
     * THERMAL_FORECAST_S (getThermalHeadroom чаще раза в секунду отвечает
     * NaN). Опрос — на главном потоке: вызов дешёвый.
     */
    private static final long THERMAL_POLL_MS = 10_000L;
    private static final int THERMAL_FORECAST_S = 10;
    private android.os.Handler thermalHandler;
    private Runnable thermalPoll;

    @Override
    protected void onCreate(Bundle state) {
        loadNativeLibrary();
        super.onCreate(state);
        useWholeScreen();
        hideSystemBars();
        watchCutout();
        watchEdgeGestures();
        watchRefreshRate();
        watchThermal();
        watchInputDevices();
        handleBack();
    }

    /** Опрос тепла — только пока активность на экране: в фоне он ни к чему. */
    @Override
    protected void onResume() {
        super.onResume();
        if (thermalHandler != null) {
            thermalHandler.removeCallbacks(thermalPoll);
            thermalHandler.post(thermalPoll);
        }
    }

    @Override
    protected void onPause() {
        if (thermalHandler != null) thermalHandler.removeCallbacks(thermalPoll);
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        if (Build.VERSION.SDK_INT >= 33 && backCallback != null)
            getOnBackInvokedDispatcher().unregisterOnBackInvokedCallback(backCallback);
        if (displayListener != null) {
            DisplayManager dm = (DisplayManager) getSystemService(DISPLAY_SERVICE);
            if (dm != null) dm.unregisterDisplayListener(displayListener);
        }
        if (inputListener != null) {
            InputManager im = (InputManager) getSystemService(INPUT_SERVICE);
            if (im != null) im.unregisterInputDeviceListener(inputListener);
        }
        if (thermalHandler != null) thermalHandler.removeCallbacks(thermalPoll);
        super.onDestroy();
    }

    /**
     * Библиотека игры — ещё и через System.loadLibrary, до super.onCreate.
     *
     * NativeActivity открывает её своим загрузчиком в обход
     * System.loadLibrary, а ART ищет функции Java_* (nativeSafeInsets,
     * nativeBack, выбор файла у игры) только в библиотеках, загруженных
     * через него: без этой строки первый же вызов из Java —
     * UnsatisfiedLinkError и падение при запуске. Имя — то же, что берёт
     * NativeActivity (meta-data android.app.lib_name); библиотека одна и
     * открывается один раз.
     */
    private void loadNativeLibrary() {
        String lib = "main";
        try {
            ActivityInfo ai = getPackageManager().getActivityInfo(
                    getIntent().getComponent(), PackageManager.GET_META_DATA);
            if (ai.metaData != null) {
                String name = ai.metaData.getString(META_DATA_LIB_NAME);
                if (name != null) lib = name;
            }
        } catch (PackageManager.NameNotFoundException e) {
            throw new RuntimeException("активность движка не нашла себя", e);
        }
        System.loadLibrary(lib);
    }

    /**
     * Окно — во весь экран, и под вырезом камеры тоже.
     *
     * С targetSdk 35 Android так делает сам, и отказаться нельзя: любой
     * режим выреза считается ALWAYS. Здесь то же просится явно и на
     * Android 9–14 — одно поведение на всех телефонах, а интерфейс
     * отступает от выреза по безопасной области (watchCutout).
     */
    private void useWholeScreen() {
        if (Build.VERSION.SDK_INT < 28) return;
        WindowManager.LayoutParams lp = getWindow().getAttributes();
        lp.layoutInDisplayCutoutMode = Build.VERSION.SDK_INT >= 30
                ? WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
                : WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        getWindow().setAttributes(lp);
    }

    /**
     * Безопасная область — в нативный код при каждой смене отступов
     * окна: при запуске, повороте на 180° (вырез на другой стороне) и
     * смене режима окна. Мир рисуется под вырезом, HUD — нет.
     */
    private void watchCutout() {
        if (Build.VERSION.SDK_INT < 28) return;
        getWindow().getDecorView().setOnApplyWindowInsetsListener(
                new View.OnApplyWindowInsetsListener() {
                    @Override
                    public WindowInsets onApplyWindowInsets(View v, WindowInsets insets) {
                        DisplayCutout c = insets.getDisplayCutout();
                        if (c != null)
                            nativeSafeInsets(c.getSafeInsetLeft(), c.getSafeInsetTop(),
                                             c.getSafeInsetRight(), c.getSafeInsetBottom());
                        else
                            nativeSafeInsets(0, 0, 0, 0);
                        if (Build.VERSION.SDK_INT >= 29) {
                            android.graphics.Insets g = insets.getSystemGestureInsets();
                            gestureLeft = g.left;
                            gestureRight = g.right;
                            reserveEdgeGestures(v);
                        }
                        return v.onApplyWindowInsets(insets);
                    }
                });
    }

    /**
     * Запас по теплу (PERF-011, ответ автора 5 ноября 2026): телефон,
     * нагретый долгой игрой, сам снижает частоты, и графика спускалась
     * до конца сессии. По запасу игра заранее опускает предел кадров, а
     * остывший — возвращает (config::thermalFpsCap). Android 11+.
     */
    private void watchThermal() {
        if (Build.VERSION.SDK_INT < 30) return;
        final android.os.PowerManager pm =
                (android.os.PowerManager) getSystemService(POWER_SERVICE);
        if (pm == null) return;
        thermalHandler = new android.os.Handler(android.os.Looper.getMainLooper());
        thermalPoll = new Runnable() {
            @Override
            public void run() {
                final float h = pm.getThermalHeadroom(THERMAL_FORECAST_S);
                if (!Float.isNaN(h)) nativeThermalHeadroom(h);
                thermalHandler.postDelayed(this, THERMAL_POLL_MS);
            }
        };
        thermalHandler.post(thermalPoll);
    }

    /**
     * Частота экрана — в нативный код при запуске и при каждой смене
     * режима экрана (другое разрешение, другой экран у складного).
     */
    private void watchRefreshRate() {
        reportRefreshRate();
        DisplayManager dm = (DisplayManager) getSystemService(DISPLAY_SERVICE);
        if (dm == null) return;
        displayListener = new DisplayManager.DisplayListener() {
            @Override public void onDisplayAdded(int displayId) {}
            @Override public void onDisplayRemoved(int displayId) {}
            @Override public void onDisplayChanged(int displayId) { reportRefreshRate(); }
        };
        dm.registerDisplayListener(displayListener, null);
    }

    /**
     * Отключение геймпада — в нативный код. Геймпад, севший или ушедший
     * из Bluetooth, последнего положения стика не сбрасывает: система при
     * отключении в ноль его не возвращает, и наклон держался бы до
     * переподключения; что делать дальше, решает приложение
     * (App::onPadRemoved). Поэтому — только геймпады: клавиатура или
     * гарнитура (её кнопки — тоже устройство ввода), ушедшие из
     * Bluetooth, не в счёт.
     */
    private void watchInputDevices() {
        InputManager im = (InputManager) getSystemService(INPUT_SERVICE);
        if (im == null) return;
        for (int id : InputDevice.getDeviceIds())
            if (isPad(id)) pads.add(id);
        inputListener = new InputManager.InputDeviceListener() {
            @Override public void onInputDeviceAdded(int deviceId) {
                if (isPad(deviceId)) pads.add(deviceId);
            }
            @Override public void onInputDeviceRemoved(int deviceId) {
                if (pads.remove(deviceId)) nativePadRemoved();
            }
            @Override public void onInputDeviceChanged(int deviceId) {
                if (isPad(deviceId)) pads.add(deviceId);
            }
        };
        im.registerInputDeviceListener(inputListener, null);
    }

    /** Геймпад ли устройство: кнопки геймпада или оси джойстика. */
    private static boolean isPad(int deviceId) {
        InputDevice d = InputDevice.getDevice(deviceId);
        if (d == null) return false;
        int s = d.getSources();
        return (s & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
            || (s & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
    }

    /**
     * Наибольшая частота из режимов экрана при нынешнем разрешении, а не
     * нынешняя: нынешнюю меняет и сама просьба игры о частоте
     * (ANativeWindow_setFrameRate), и цель кадра, посчитанная по ней,
     * качалась бы вслед за просьбой. Режимы с другим разрешением не в
     * счёт: телефон, у которого 120 Гц только в FHD, при WQHD их не даст.
     */
    private void reportRefreshRate() {
        Display d = Build.VERSION.SDK_INT >= 30 ? getDisplay()
                                                : getWindowManager().getDefaultDisplay();
        if (d == null) return;
        float best = d.getRefreshRate();
        Display.Mode cur = d.getMode();
        for (Display.Mode m : d.getSupportedModes())
            if (m.getPhysicalWidth() == cur.getPhysicalWidth()
                    && m.getPhysicalHeight() == cur.getPhysicalHeight())
                best = Math.max(best, m.getRefreshRate());
        nativeScreenRefresh(best);
    }

    /**
     * «Назад» с Android 13 — обратным вызовом.
     *
     * С targetSdk 36 система больше не шлёт KEYCODE_BACK и не зовёт
     * onBackPressed: без обратного вызова кнопка «Назад» в игре
     * перестала бы работать. Манифест включает его с Android 13
     * (enableOnBackInvokedCallback), чтобы путь был один; на 7–12 —
     * прежний AKEYCODE_BACK в очереди ввода.
     */
    private void handleBack() {
        if (Build.VERSION.SDK_INT < 33) return;
        backCallback = new OnBackInvokedCallback() {
            @Override
            public void onBackInvoked() {
                // Игра ввод не принимает (идёт загрузка) — как система
                // поступает с «Назад» сама: задача уходит в фон.
                if (!nativeBack()) moveTaskToBack(true);
            }
        };
        getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                OnBackInvokedDispatcher.PRIORITY_DEFAULT, backCallback);
    }

    /**
     * Фокус вернулся — прячем панели снова.
     *
     * Системный выбор файла, шторка уведомлений, диалог и вызов
     * панелей свайпом возвращают их на место, и после этого они так
     * и оставались бы поверх игры.
     */
    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) hideSystemBars();
    }

    /**
     * Полосы системных жестов у боковых краёв (GAPANDROID-001): свайп от
     * края при жестовой навигации — «Назад» системы, а у левого края
     * лежит кольцо джойстика, у правого — кнопки и обзор камеры. Игра
     * просит себе нижнюю часть обеих полос — там большие пальцы; верх
     * полос и нижняя полоса «Домой» остаются системе (обязательные
     * жесты не исключаются). Окно сменило размер — полосы заново.
     */
    private void watchEdgeGestures() {
        if (Build.VERSION.SDK_INT < 29) return;
        getWindow().getDecorView().addOnLayoutChangeListener(new View.OnLayoutChangeListener() {
            @Override
            public void onLayoutChange(View v, int l, int t, int r, int b,
                                       int ol, int ot, int or, int ob) {
                if (r - l != or - ol || b - t != ob - ot) reserveEdgeGestures(v);
            }
        });
    }

    private void reserveEdgeGestures(View v) {
        if (Build.VERSION.SDK_INT < 29) return;
        final int w = v.getWidth(), h = v.getHeight();
        if (w <= 0 || h <= 0) return;
        final float density = getResources().getDisplayMetrics().density;
        final int span = Math.min(h, Math.round(EDGE_EXCLUSION_DP * density));
        java.util.ArrayList<Rect> rects = new java.util.ArrayList<>(2);
        if (gestureLeft > 0) rects.add(new Rect(0, h - span, gestureLeft, h));
        if (gestureRight > 0) rects.add(new Rect(w - gestureRight, h - span, w, h));
        v.setSystemGestureExclusionRects(rects);
    }

    /**
     * Строка состояния и панель навигации — прочь, до свайпа от края.
     *
     * Тема Fullscreen прячет только строку состояния. Панель навигации
     * оставалась: на телефоне с кнопочной навигацией (Tecno Spark Go 2)
     * «назад», «домой» и «последние» стояли поверх правого края игры,
     * прямо на её кнопках.
     *
     * Свайп от края показывает панели на время и не меняет размер
     * окна: кадр под ними не перестраивается и цепочка показа не
     * пересоздаётся.
     */
    private void hideSystemBars() {
        if (Build.VERSION.SDK_INT >= 30) {
            getWindow().setDecorFitsSystemWindows(false);
            WindowInsetsController c = getWindow().getInsetsController();
            if (c != null) {
                c.hide(WindowInsets.Type.systemBars());
                c.setSystemBarsBehavior(
                        WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            }
        } else {
            getWindow().getDecorView().setSystemUiVisibility(
                    View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                    | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                    | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN);
        }
    }
}
