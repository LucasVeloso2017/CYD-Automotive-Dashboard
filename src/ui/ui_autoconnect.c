#include "ui.h"
#include "ui_autoconnect.h"
#include "../gateway/bt_gateway.h"
#include "../gateway/obd_recon.h"

#include <stdio.h>

#define AC_COLOR_BG             0x000000
#define AC_COLOR_TEXT           0xFFFFFF
#define AC_COLOR_ACCENT         0xFF9B00

/* Reconhecimento de carro novo (obd_recon): uma camada, enquanto durar. */
#define RECON_TICK_MS  150
static lv_obj_t *recon_overlay, *recon_lbl;

/* Camada de cima, cobrindo a tela e o toque. */
static lv_obj_t *make_overlay(const char *text, lv_obj_t **lbl)
{
    lv_obj_t *o = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(o, lv_color_hex(AC_COLOR_BG), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(o, LV_OPA_80, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *sp = lv_spinner_create(o);
    lv_obj_set_size(sp, 54, 54);
    lv_obj_align(sp, LV_ALIGN_CENTER, 0, -18);
    lv_obj_set_style_arc_color(sp, lv_color_hex(AC_COLOR_ACCENT), LV_PART_INDICATOR | LV_STATE_DEFAULT);
    lv_obj_set_style_arc_color(sp, lv_color_hex(0x333333), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_arc_width(sp, 6, LV_PART_INDICATOR | LV_STATE_DEFAULT);
    lv_obj_set_style_arc_width(sp, 6, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_clear_flag(sp, LV_OBJ_FLAG_CLICKABLE);

    *lbl = lv_label_create(o);
    lv_label_set_text(*lbl, text);
    lv_obj_set_style_text_font(*lbl, &lv_font_montserrat_16, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_color(*lbl, lv_color_hex(AC_COLOR_TEXT), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_align(*lbl, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_align(*lbl, LV_ALIGN_CENTER, 0, 40);
    return o;
}

static void recon_tick_cb(lv_timer_t *t)
{
    (void)t;
    if (!obd_recon_active()) {
        if (recon_overlay) {
            lv_obj_delete(recon_overlay);
            recon_overlay = recon_lbl = NULL;
        }
        return;
    }
    if (!recon_overlay) recon_overlay = make_overlay("", &recon_lbl);
    uint8_t done = 0, total = 0;
    obd_recon_progress(&done, &total);
    char b[64];
    if (total == 0) snprintf(b, sizeof(b), "Reconhecendo o carro\nlendo o suporte das centrais...");
    else            snprintf(b, sizeof(b), "Reconhecendo o carro\n%u / %u PIDs", (unsigned)done, (unsigned)total);
    lv_label_set_text(recon_lbl, b);
}

void ui_autoconnect_init(void)
{
    lv_timer_create(recon_tick_cb, RECON_TICK_MS, NULL);   /* reconhecimento: vale a sessao toda */
    bt_autoconnect_start();
}
