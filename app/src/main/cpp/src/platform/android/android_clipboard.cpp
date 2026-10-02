/**
 * @file android_clipboard.cpp
 * @brief Платформа Android: буфер обмена из нативного кода (JNI).
 */
#include "android_clipboard.h"
#include "../../core/log.h"

#include <android/native_activity.h>
#include <jni.h>
#include "jni_scope.h"

#include <cstdio>
#include <string>

namespace sys {

namespace {

/// Проверяет и ГАСИТ исключение Java.
///
/// Оставить его висеть нельзя: следующий же вызов JNI с непогашенным
/// исключением — это аварийное завершение процесса. А случиться оно
/// здесь может буднично, от TransactionTooLargeException до отказа
/// прошивки писать в буфер из фона.
bool failed(JNIEnv* env, const char* what) {
    if (!env->ExceptionCheck()) return false;
    env->ExceptionClear();
    LOGW("буфер обмена: %s — исключение Java", what);
    return true;
}

} // namespace

bool copyToClipboard(ANativeActivity* activity, const char* text) {
    if (!activity || !text) return false;

    JniScope scope(activity);
    JNIEnv* env = scope.env();
    if (!env) { LOGW("буфер обмена: нет доступа к виртуальной машине"); return false; }

    // Локальных ссылок по умолчанию отводится немного; здесь их
    // десяток, и просить кадр — дешевле, чем считать их руками.
    if (env->PushLocalFrame(16) != JNI_OK) {
        LOGW("буфер обмена: не отвести кадр локальных ссылок");
        return false;
    }
    struct FramePop {
        JNIEnv* e;
        ~FramePop() { e->PopLocalFrame(nullptr); }
    } pop{ env };

    // activity.getSystemService(Context.CLIPBOARD_SERVICE)
    jclass actCls = env->GetObjectClass(activity->clazz);
    if (!actCls || failed(env, "класс активности")) return false;
    jmethodID getService = env->GetMethodID(
        actCls, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;");
    if (!getService || failed(env, "getSystemService")) return false;

    jstring svcName = env->NewStringUTF("clipboard");
    if (!svcName || failed(env, "имя службы")) return false;
    jobject clipboard = env->CallObjectMethod(activity->clazz, getService, svcName);
    if (failed(env, "получение службы буфера") || !clipboard) {
        LOGW("буфер обмена: служба недоступна");
        return false;
    }

    // ClipData.newPlainText(label, text)
    jclass clipDataCls = env->FindClass("android/content/ClipData");
    if (!clipDataCls || failed(env, "класс ClipData")) return false;
    jmethodID newPlainText = env->GetStaticMethodID(
        clipDataCls, "newPlainText",
        "(Ljava/lang/CharSequence;Ljava/lang/CharSequence;)Landroid/content/ClipData;");
    if (!newPlainText || failed(env, "newPlainText")) return false;

    char labelText[64];
    std::snprintf(labelText, sizeof(labelText), "%s log", crash::appName());
    jstring label = env->NewStringUTF(labelText);
    if (!label || failed(env, "подпись")) return false;
    // NewStringUTF ждёт модифицированный UTF-8. Наш журнал — ASCII и
    // кириллица, то есть один и два байта; расхождение начинается с
    // четырёхбайтных символов, которых мы не пишем.
    jstring payload = env->NewStringUTF(text);
    if (!payload || failed(env, "текст")) {
        LOGW("буфер обмена: текст не преобразовался в строку Java");
        return false;
    }

    jobject clipData = env->CallStaticObjectMethod(clipDataCls, newPlainText,
                                                   label, payload);
    if (failed(env, "создание ClipData") || !clipData) return false;

    // clipboard.setPrimaryClip(clipData)
    jclass cmCls = env->GetObjectClass(clipboard);
    if (!cmCls || failed(env, "класс ClipboardManager")) return false;
    jmethodID setPrimaryClip = env->GetMethodID(
        cmCls, "setPrimaryClip", "(Landroid/content/ClipData;)V");
    if (!setPrimaryClip || failed(env, "setPrimaryClip")) return false;

    env->CallVoidMethod(clipboard, setPrimaryClip, clipData);
    if (failed(env, "запись в буфер")) return false;

    return true;
}

} // namespace sys
