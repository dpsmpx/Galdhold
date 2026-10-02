/**
 * @file log.h
 * @brief Ядро движка: базовые типы, математика, планировщик задач, аллокаторы.
 */
#pragma once
#include <cstdio>

#include "crashlog.h"

// Тег системного журнала — имя приложения (crash::init): игра и
// полигон на одном телефоне пишут в logcat каждый под своим.
#define LOG_TAG crash::appName()

// Системный журнал платформы: на Android — logcat, на компьютере —
// поток ошибок. lvl — буква уровня: 'I', 'W', 'E', 'D'.
#if defined(__ANDROID__)
#include <android/log.h>
#define VOXEL_SYSLOG(lvl, ...)                                              \
    __android_log_print((lvl) == 'E' ? ANDROID_LOG_ERROR :                 \
                        (lvl) == 'W' ? ANDROID_LOG_WARN  :                 \
                        (lvl) == 'D' ? ANDROID_LOG_DEBUG : ANDROID_LOG_INFO, \
                        LOG_TAG, __VA_ARGS__)
#else
#define VOXEL_SYSLOG(lvl, ...)                                              \
    (std::fprintf(stderr, "[%c] ", (char)(lvl)),                           \
     std::fprintf(stderr, __VA_ARGS__), std::fputc('\n', stderr))
#endif

// Каждая строка уходит и в logcat, и в файл. На телефоне без отладчика
// logcat приложения другим программам недоступен, а файл уходит наружу
// через буфер обмена — иначе причину падения не узнать вообще.
//
// Журнал можно выключить целиком (настройка «Вести журнал»), и тогда
// не пишется НИ ОДНА из двух половин: строка, отданная в logcat, — это
// тоже системный вызов, и «выключено» обязано означать выключено.
//
// Проверка стоит ПЕРЕД форматированием: аргументы LOG* сплошь и рядом
// считаются на месте — позиции, счётчики, имена из реестров, — и при
// выключенном журнале за них не платят ничего.
#define VOXEL_LOG(lvl, ...)                                         \
    do {                                                            \
        if (crash::enabled()) {                                     \
            VOXEL_SYSLOG(lvl, __VA_ARGS__);                         \
            crash::write(lvl, __VA_ARGS__);                         \
        }                                                           \
    } while (0)

#define LOGI(...) VOXEL_LOG('I', __VA_ARGS__)
#define LOGW(...) VOXEL_LOG('W', __VA_ARGS__)
#define LOGE(...) VOXEL_LOG('E', __VA_ARGS__)
#define LOGD(...) VOXEL_LOG('D', __VA_ARGS__)

// Предсмертная записка идёт МИМО выключателя.
//
// Ассерт — это не «ведение журнала», а объяснение, почему процесса
// больше нет. Выключенный журнал не должен забирать единственную
// строку, которая называет причину: следом идёт __builtin_trap, и
// после него писать уже некому.
#define ASSERT_MSG(cond, msg)                                              \
    do {                                                                   \
        if (!(cond)) {                                                     \
            VOXEL_SYSLOG('E', "Assert failed: %s (%s:%d)",                 \
                         msg, __FILE__, __LINE__);                         \
            crash::writeFatal("Assert failed: %s (%s:%d)",                 \
                              msg, __FILE__, __LINE__);                    \
            __builtin_trap();                                              \
        }                                                                  \
    } while (0)
#define ASSERT(cond) ASSERT_MSG(cond, #cond)
