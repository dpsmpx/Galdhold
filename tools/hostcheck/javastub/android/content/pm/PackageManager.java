package android.content.pm;
import android.content.ComponentName;
public abstract class PackageManager {
    public static final int GET_META_DATA = 0x80;
    public static class NameNotFoundException extends Exception {}
    public abstract ActivityInfo getActivityInfo(ComponentName c, int flags) throws NameNotFoundException;
}
