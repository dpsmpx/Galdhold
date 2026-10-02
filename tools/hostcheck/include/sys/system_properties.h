#pragma once
/* Заглушка свойств системы Android для host-сборки: код под __ANDROID__
 * компилируется и здесь (модель устройства и версия Android для шапки
 * окна отладки — platform/system_info.cpp). На хосте свойства пусты. */
#ifdef __cplusplus
extern "C" {
#endif
#define PROP_VALUE_MAX 92
int __system_property_get(const char* name, char* value);
#ifdef __cplusplus
}
#endif
