package android.view;
public interface WindowManager {
    Display getDefaultDisplay();
    class LayoutParams {
        public static final int LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES = 1;
        public static final int LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS = 3;
        public int layoutInDisplayCutoutMode;
    }
}
