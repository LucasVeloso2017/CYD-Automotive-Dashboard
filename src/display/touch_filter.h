#ifndef TOUCH_FILTER_H
#define TOUCH_FILTER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Filtro do toque resistivo, entre o XPT2046 e o LVGL.
 *
 * Sem isto o LVGL ve o painel cru, e o painel oscila:
 *   - a pressao cai por um instante com o dedo parado: viraria um "soltou" no
 *     meio do toque, e o gesto se perde;
 *   - a primeira amostra de um toque ainda tem pouca pressao e a coordenada
 *     pode sair longe do dedo: um toque no meio da tela cairia na borda e
 *     trocaria de tela.
 * Por isso o toque so comeca depois de TOUCH_PRESS_READS leituras seguidas com
 * pressao (usando a coordenada ja assentada) e so termina depois de
 * TOUCH_RELEASE_READS seguidas sem. */
#define TOUCH_PRESS_READS    2
#define TOUCH_RELEASE_READS  3

typedef struct {
    uint8_t on;      /* leituras seguidas com pressao, antes de valer */
    uint8_t off;     /* leituras seguidas sem pressao, antes de soltar */
    bool    pressed;
    int16_t x, y;    /* ultima coordenada que valeu */
} touch_filter_t;

/** Uma leitura do painel. Devolve se o toque esta valendo; a coordenada fica em f->x, f->y. */
bool touch_filter_step(touch_filter_t *f, bool touched, int16_t x, int16_t y);

#ifdef __cplusplus
}
#endif

#endif
