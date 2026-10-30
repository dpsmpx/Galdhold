/**
 * @file android_file_picker.cpp
 * @brief Платформа Android: системный выбор файла через активность.
 */
#include "android_file_picker.h"
#include "../../core/log.h"

#include <android/native_activity.h>
#include <jni.h>
#include "jni_scope.h"

#include <mutex>
#include <string>

namespace sys {

namespace {

/// Что выбрал игрок.
///
/// Ответ приходит из потока Java, а забирают его из игрового цикла:
/// это два разных потока, и между ними нужен замок. Без него
/// строка читалась бы наполовину записанной.
std::mutex  gPickMutex;
std::string gPickedPath;
bool        gPending = false;

/// Проверяет и ГАСИТ исключение Java: непогашенное роняет процесс
/// при следующем же вызове JNI.
bool failed(JNIEnv* env, const char* what) {
    if (!env->ExceptionCheck()) return false;
    env->ExceptionClear();
    LOGW("выбор файла: %s — исключение Java", what);
    return true;
}

} // namespace

bool openWorldPicker(ANativeActivity* activity) {
    if (!activity || !activity->clazz) {
        LOGW("выбор файла: активности нет");
        return false;
    }

    JniScope scope(activity);
    JNIEnv* env = scope.env();
    if (!env) {
        LOGW("выбор файла: не вышло присоединиться к виртуальной машине");
        return false;
    }

    jclass cls = env->GetObjectClass(activity->clazz);
    if (failed(env, "класс активности") || !cls) return false;

    jmethodID m = env->GetMethodID(cls, "openWorldPicker", "()V");
    if (failed(env, "метод openWorldPicker") || !m) {
        // Так бывает при запуске поверх активности без выбора файла
        // (активность движка у полигона): приложение работает, а
        // выбора файла в нём нет. Это не падение.
        env->DeleteLocalRef(cls);
        return false;
    }

    env->CallVoidMethod(activity->clazz, m);
    const bool bad = failed(env, "вызов openWorldPicker");
    env->DeleteLocalRef(cls);
    if (bad) return false;

    {
        std::lock_guard<std::mutex> lk(gPickMutex);
        gPending = true;
        gPickedPath.clear();
    }
    return true;
}

std::string takePickedFile() {
    std::lock_guard<std::mutex> lk(gPickMutex);
    std::string out;
    out.swap(gPickedPath);
    return out;
}

bool pickerPending() {
    std::lock_guard<std::mutex> lk(gPickMutex);
    return gPending;
}

// ============================================================
// Ответ из Java
// ============================================================

void onFilePicked(const char* path) {
    std::lock_guard<std::mutex> lk(gPickMutex);
    // Ответ без запроса этого процесса — от выбора, начатого прошлым
    // запуском (система пересоздала активность или убила процесс, пока
    // был открыт диалог). Куда его класть, этот запуск не знает: прежде
    // он ложился в слот П1С1 и стирал мир в нём (SAVE-014).
    if (!gPending) {
        LOGW("выбор файла: ответ без запроса этого запуска — не загружаем");
        return;
    }
    gPending = false;
    gPickedPath.clear();
    if (!path) {
        LOGI("выбор файла: отменён");
        return;
    }
    gPickedPath = path;
    LOGI("выбор файла: %s", gPickedPath.c_str());
}

} // namespace sys
