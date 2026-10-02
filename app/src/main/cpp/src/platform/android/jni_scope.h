/**
 * @file jni_scope.h
 * @brief Платформа Android: присоединение потока к виртуальной машине
 * Java на время вызовов JNI.
 */
#pragma once
#include <android/native_activity.h>
#include <jni.h>

namespace sys {

/// Держатель присоединения к виртуальной машине.
///
/// android_main крутится в СВОЁМ потоке, а не в том, где живёт Java, а
/// снимок памяти для окна отладки — и вовсе на воркере планировщика.
/// Звать JNI оттуда можно только присоединившись; отсоединяться
/// обязаны мы же и ровно в том случае, если присоединялись сами —
/// иначе отвалится поток, который нам не принадлежит.
///
/// Один на буфер обмена, выбор файла и память: копии расходились бы.
class JniScope {
public:
    explicit JniScope(ANativeActivity* activity) {
        if (!activity || !activity->vm) return;
        vm_ = activity->vm;
        const jint got = vm_->GetEnv(reinterpret_cast<void**>(&env_), JNI_VERSION_1_6);
        if (got == JNI_EDETACHED) {
            if (vm_->AttachCurrentThread(&env_, nullptr) != JNI_OK) {
                env_ = nullptr;
                return;
            }
            attached_ = true;
        } else if (got != JNI_OK) {
            env_ = nullptr;
        }
    }
    ~JniScope() {
        if (attached_ && vm_) vm_->DetachCurrentThread();
    }
    JniScope(const JniScope&)            = delete;
    JniScope& operator=(const JniScope&) = delete;

    JNIEnv* env() const { return env_; }

private:
    JavaVM* vm_       = nullptr;
    JNIEnv* env_      = nullptr;
    bool    attached_ = false;
};

} // namespace sys
