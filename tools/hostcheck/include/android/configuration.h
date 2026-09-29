#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct AConfiguration AConfiguration;
/* Плотность экрана: платформа отдаёт её игре (platform::Services),
   а HUD считает размеры в dp. */
int32_t AConfiguration_getDensity(AConfiguration* config);
#ifdef __cplusplus
}
#endif
