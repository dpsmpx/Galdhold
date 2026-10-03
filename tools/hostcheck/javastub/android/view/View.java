package android.view;
public class View {
    public static final int SYSTEM_UI_FLAG_LOW_PROFILE = 0x1;
    public static final int SYSTEM_UI_FLAG_HIDE_NAVIGATION = 0x2;
    public static final int SYSTEM_UI_FLAG_FULLSCREEN = 0x4;
    public static final int SYSTEM_UI_FLAG_LAYOUT_STABLE = 0x100;
    public static final int SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION = 0x200;
    public static final int SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN = 0x400;
    public static final int SYSTEM_UI_FLAG_IMMERSIVE_STICKY = 0x1000;
    public void setSystemUiVisibility(int visibility) {}
    public interface OnApplyWindowInsetsListener {
        WindowInsets onApplyWindowInsets(View v, WindowInsets insets);
    }
    public void setOnApplyWindowInsetsListener(OnApplyWindowInsetsListener l) {}
    public WindowInsets onApplyWindowInsets(WindowInsets insets) { return insets; }
}
