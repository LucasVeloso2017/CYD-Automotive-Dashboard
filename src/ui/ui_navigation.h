#ifndef UI_NAVIGATION_H
#define UI_NAVIGATION_H

#ifdef __cplusplus
extern "C" {
#endif

#include "lvgl.h"

#define SPLASH_DURATION_MS       2500
#define SCREEN_TRANSITION_MS     400   /* so o fade de saida do splash; entre as telas a troca e imediata */

void ui_navigation_init(void);

#ifdef __cplusplus
} /*extern "C"*/
#endif

#endif
