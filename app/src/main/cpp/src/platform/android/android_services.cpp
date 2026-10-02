/**
 * @file android_services.cpp
 * @brief Платформа Android: службы системы через активность и JNI.
 */
#include "android_services.h"
#include "android_clipboard.h"
#include "android_file_picker.h"
#include "jni_scope.h"
#include "../../core/log.h"
#include <android/configuration.h>
#include <android/native_activity.h>
#include <atomic>
#include <string>

namespace platform {

std::string AndroidServices::dataDir() const {
    return activity_ && activity_->internalDataPath ? activity_->internalDataPath : "/tmp";
}

std::string AndroidServices::sharedDir() const {
    return activity_ && activity_->externalDataPath ? activity_->externalDataPath : "";
}

i32 AndroidServices::densityDpi() const {
    return config_ ? AConfiguration_getDensity(config_) : 0;
}

bool AndroidServices::copyToClipboard(const char* text) {
    return sys::copyToClipboard(activity_, text);
}

bool AndroidServices::openFilePicker() {
    return sys::openWorldPicker(activity_);
}

std::string AndroidServices::takePickedFile() {
    return sys::takePickedFile();
}

bool AndroidServices::filePickerPending() const {
    return sys::pickerPending();
}

namespace {

/// Исключение Java гасится сразу: непогашенное роняет процесс при
/// следующем вызове JNI. Причину пишем один раз, а не раз в секунду.
bool jniFailed(JNIEnv* env, const char* what) {
    if (!env->ExceptionCheck()) return false;
    env->ExceptionClear();
    static std::atomic<bool> told{false};
    if (!told.exchange(true))
        LOGW("память устройства: %s — исключение Java, окно отладки покажет N/A", what);
    return true;
}

} // namespace

void AndroidServices::sampleMemory(MemoryInfo& out) {
    // /proc — всегда: RSS, PSS, куча malloc, и MemAvailable на случай,
    // если ActivityManager не ответит.
    readOsMemory(out);

    ANativeActivity* act = memActivity_.load(std::memory_order_acquire);
    if (!act) return;
    sys::JniScope scope(act);
    JNIEnv* env = scope.env();
    if (!env) return;
    if (env->PushLocalFrame(16) != JNI_OK) return;
    struct FramePop {
        JNIEnv* e;
        ~FramePop() { e->PopLocalFrame(nullptr); }
    } pop{ env };

    // ---- ActivityManager.MemoryInfo ----
    //
    // availMem — не «свободная» память ядра и не сумма свободной с
    // кэшем, а то, что сама система считает доступным приложениям; по
    // нему и по threshold она решает, когда убивать фоновые процессы.
    jclass actCls = env->GetObjectClass(act->clazz);
    if (!actCls || jniFailed(env, "класс активности")) return;
    jmethodID getService = env->GetMethodID(
        actCls, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;");
    if (!getService || jniFailed(env, "getSystemService")) return;
    jstring svcName = env->NewStringUTF("activity");
    if (!svcName || jniFailed(env, "имя службы")) return;
    jobject am = env->CallObjectMethod(act->clazz, getService, svcName);
    if (jniFailed(env, "служба ActivityManager") || !am) return;

    jclass miCls = env->FindClass("android/app/ActivityManager$MemoryInfo");
    if (!miCls || jniFailed(env, "класс MemoryInfo")) return;
    jmethodID ctor = env->GetMethodID(miCls, "<init>", "()V");
    if (!ctor || jniFailed(env, "конструктор MemoryInfo")) return;
    jobject mi = env->NewObject(miCls, ctor);
    if (!mi || jniFailed(env, "MemoryInfo")) return;

    jclass amCls = env->GetObjectClass(am);
    if (!amCls || jniFailed(env, "класс ActivityManager")) return;
    jmethodID getMi = env->GetMethodID(
        amCls, "getMemoryInfo", "(Landroid/app/ActivityManager$MemoryInfo;)V");
    if (!getMi || jniFailed(env, "getMemoryInfo")) return;
    env->CallVoidMethod(am, getMi, mi);
    if (jniFailed(env, "вызов getMemoryInfo")) return;

    jfieldID fAvail = env->GetFieldID(miCls, "availMem", "J");
    jfieldID fTotal = env->GetFieldID(miCls, "totalMem", "J");
    jfieldID fThr   = env->GetFieldID(miCls, "threshold", "J");
    jfieldID fLow   = env->GetFieldID(miCls, "lowMemory", "Z");
    if (jniFailed(env, "поля MemoryInfo") || !fAvail || !fTotal || !fThr || !fLow) return;
    out.availBytes     = (i64)env->GetLongField(mi, fAvail);
    out.totalBytes     = (i64)env->GetLongField(mi, fTotal);
    out.thresholdBytes = (i64)env->GetLongField(mi, fThr);
    out.lowMemory      = env->GetBooleanField(mi, fLow) ? 1 : 0;
    out.availSource    = "ActivityManager";

    // ---- Куча Java: Runtime.totalMemory − freeMemory ----
    jclass rtCls = env->FindClass("java/lang/Runtime");
    if (!rtCls || jniFailed(env, "класс Runtime")) return;
    jmethodID getRt = env->GetStaticMethodID(rtCls, "getRuntime", "()Ljava/lang/Runtime;");
    jmethodID totalM = env->GetMethodID(rtCls, "totalMemory", "()J");
    jmethodID freeM  = env->GetMethodID(rtCls, "freeMemory", "()J");
    if (jniFailed(env, "методы Runtime") || !getRt || !totalM || !freeM) return;
    jobject rt = env->CallStaticObjectMethod(rtCls, getRt);
    if (jniFailed(env, "Runtime.getRuntime") || !rt) return;
    const jlong total = env->CallLongMethod(rt, totalM);
    const jlong freeB = env->CallLongMethod(rt, freeM);
    if (jniFailed(env, "куча Java")) return;
    out.javaHeapBytes = (i64)(total - freeB);
}

} // namespace platform
