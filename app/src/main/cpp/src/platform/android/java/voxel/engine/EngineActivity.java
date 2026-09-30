package voxel.engine;

import android.app.NativeActivity;
import android.os.Build;
import android.os.Bundle;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;

/**
 * Активность движка на Android: NativeActivity во весь экран.
 *
 * Её берут оба приложения: игра — через свою активность
 * (com.voxelrpg.game.MainActivity, выбор файла), APK полигона — как
 * есть. Сделать то же из нативного кода нельзя: окном распоряжаются
 * только из главного потока, а игровой цикл крутится в своём.
 */
public class EngineActivity extends NativeActivity {

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        hideSystemBars();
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
