#include "ui.h"
#include "ui_statusbar.h"
#include "../gateway/bt_gateway.h"
#include "../gateway/elm327_gateway.h"

#include <string.h>

/* Geometria e cores. O preview le estes #define por regex (ui_parse.py), entao
 * mantenha o formato "#define NOME valor".
 *
 * Icone de Bluetooth no canto superior direito de todas as telas: sozinho com o
 * ELM327 pronto e, antes disso, com o que a busca ativa esta fazendo. Sem fundo:
 * o topo das telas e preto (a faixa em gradiente saiu do nanomode). Margem 0: a
 * tinta do simbolo em Montserrat 12 vai ate a linha 13, e os digitos do gauge
 * superior direito do trackmode, em Montserrat 28, comecam na 15 -- medido nos
 * glifos do LVGL. */
#define STATUSBAR_ALIGN       LV_ALIGN_TOP_RIGHT
#define STATUSBAR_MARGIN_X    4      /* distancia da borda direita */
#define STATUSBAR_MARGIN_Y    0      /* distancia do topo; 0 para parar antes da linha 15 */
#define STATUSBAR_REFRESH_MS  500

#define STATUSBAR_COLOR_BT    0x4AA3FF
#define STATUSBAR_COLOR_WAIT  0x8B96A5

static lv_obj_t *bt_lbl;
static lv_timer_t *timer;

/* Texto da barra. So o icone com tudo pronto, para nao disputar espaco com os
 * gauges; antes disso, uma palavra: com o nome do dongle, o texto passaria por
 * cima do titulo da lista Bluetooth. */
static const char *status_text(bool *ready)
{
    *ready = bt_is_connected() && elm327_is_ready();
    if (*ready)              return LV_SYMBOL_BLUETOOTH;
    if (bt_is_connected())   return elm327_init_failed() ? "Sem resposta " LV_SYMBOL_BLUETOOTH
                                                         : "Iniciando " LV_SYMBOL_BLUETOOTH;
    if (bt_is_connecting())  return "Conectando " LV_SYMBOL_BLUETOOTH;
    return "Buscando " LV_SYMBOL_BLUETOOTH;
}

static void refresh(void)
{
#if UI_ENABLE_SPLASH
    if (ui_splash && lv_screen_active() == ui_splash) {     /* no splash fica fora */
        lv_obj_add_flag(bt_lbl, LV_OBJ_FLAG_HIDDEN);
        return;
    }
#endif
    lv_obj_remove_flag(bt_lbl, LV_OBJ_FLAG_HIDDEN);

    bool ready;
    const char *text = status_text(&ready);
    if (strcmp(lv_label_get_text(bt_lbl), text) == 0) return;   /* set_text invalida mesmo igual */
    lv_label_set_text(bt_lbl, text);
    lv_obj_set_style_text_color(bt_lbl, lv_color_hex(ready ? STATUSBAR_COLOR_BT : STATUSBAR_COLOR_WAIT),
                                LV_PART_MAIN | LV_STATE_DEFAULT);
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    refresh();
}

void ui_statusbar_init(void)
{
    /* lv_layer_top() ja nasce nao-clicavel; o label tambem nao pode capturar
     * toque, senao a zona de navegacao morre embaixo dele. */
    bt_lbl = lv_label_create(lv_layer_top());
    lv_label_set_text(bt_lbl, LV_SYMBOL_BLUETOOTH);
    lv_obj_set_style_text_font(bt_lbl, &lv_font_montserrat_12, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_color(bt_lbl, lv_color_hex(STATUSBAR_COLOR_BT), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_remove_flag(bt_lbl, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(bt_lbl, STATUSBAR_ALIGN, -STATUSBAR_MARGIN_X, STATUSBAR_MARGIN_Y);

    refresh();
    timer = lv_timer_create(timer_cb, STATUSBAR_REFRESH_MS, NULL);
}
