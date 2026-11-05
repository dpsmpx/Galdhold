package android.app;
import android.content.Intent;
import android.content.ContentResolver;
import android.os.Bundle;
import android.view.Window;
import java.io.File;
public class NativeActivity {
    public static final int RESULT_OK = -1;
    public static final String META_DATA_LIB_NAME = "android.app.lib_name";
    public static final String DISPLAY_SERVICE = "display";
    public static final String INPUT_SERVICE = "input";
    public static final String POWER_SERVICE = "power";
    protected void onCreate(Bundle b) {}
    public android.content.pm.PackageManager getPackageManager() { return null; }
    public Intent getIntent() { return null; }
    public boolean moveTaskToBack(boolean nonRoot) { return false; }
    protected void onDestroy() {}
    protected void onResume() {}
    protected void onPause() {}
    public android.window.OnBackInvokedDispatcher getOnBackInvokedDispatcher() { return null; }
    protected void onActivityResult(int a, int b, Intent c) {}
    public void startActivityForResult(Intent i, int r) {}
    public void runOnUiThread(Runnable r) {}
    public ContentResolver getContentResolver() { return null; }
    public File getFilesDir() { return null; }
    public File getCacheDir() { return null; }
    public void onWindowFocusChanged(boolean hasFocus) {}
    public Window getWindow() { return null; }
    public Object getSystemService(String name) { return null; }
    public android.view.WindowManager getWindowManager() { return null; }
    public android.view.Display getDisplay() { return null; }
    public android.content.res.Resources getResources() { return null; }
}
