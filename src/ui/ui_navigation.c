#include "ui.h"
#include "ui_navigation.h"

/* Troca de tela por toque nas laterais, sem gesto.
 *
 * Swipe num painel resistivo pede dedo firme durante todo o arraste: a pressao
 * oscila, o toque "solta" no meio e o deslocamento nao chega ao limiar. Aqui um
 * toque basta: vale no instante em que o dedo encosta, sem depender de como ele
 * sai, e a tela troca sem animacao (400 ms de slide eram 400 ms esperando).
 *
 * Telas so de leitura (nav_gauge_screens): nao ha nada para tocar nelas, entao a
 * tela inteira e botao, metade esquerda volta e metade direita avanca. Da para
 * acertar sem olhar, com o carro andando.
 *
 * Telas com controles (lista, botoes, slider): so uma faixa em cada lateral,
 * acima da linha dos botoes da tela DTC. A borda da moldura guia o dedo.
 *
 * As telas dao a volta: da ultima, avancar leva para a primeira.
 *
 * As zonas ficam na lv_layer_top, sobre todas as telas. Camadas modais criadas
 * depois (confirmacao de apagar DTC, reconhecimento de carro) ficam por cima
 * delas e bloqueiam o toque.
 *
 * O preview le NAV_EDGE_W, NAV_EDGE_H e as duas listas abaixo por regex (um &ui_*
 * por linha) e respeita os #if de flag de ui.h; mantenha o formato. */
#define NAV_EDGE_W        36      /* cerca de 6 mm no painel de 2,8" */
#define NAV_EDGE_H        196     /* os botoes da tela DTC comecam na linha 202 */
#define NAV_HALF_W        160
#define NAV_FULL_H        240
#define NAV_REPEAT_MS     180     /* dois toques em menos que isto sao o painel oscilando */

#define NAV_ARROW_Y       (NAV_EDGE_H / 2 - 8)
#define NAV_ARROW_MARGIN  3
#define NAV_ARROW_COLOR   0xFFFFFF
#define NAV_ARROW_OPA     LV_OPA_40

/* Todas as telas nascem no boot (ui_init) e vivem o tempo todo: trocar de tela
 * so desenha, sem montar dezenas de objetos no instante do toque. */
static lv_obj_t **const nav_screens[] = {
    &ui_nanomode,
    &ui_trackmode,
    &ui_etanol,
    &ui_blelist,
    &ui_dtc,
#if UI_ENABLE_WEB
    &ui_qr,
#endif
    &ui_config,
};
static const int nav_screen_count = sizeof(nav_screens) / sizeof(nav_screens[0]);

static lv_obj_t **const nav_gauge_screens[] = {
    &ui_nanomode,
    &ui_trackmode,
    &ui_etanol,
};

static int current_idx = 0;
static uint32_t last_nav_ms = 0;
static lv_obj_t *zone_prev, *zone_next;

static bool is_gauge_screen(lv_obj_t *scr)
{
    for (size_t i = 0; i < sizeof(nav_gauge_screens) / sizeof(nav_gauge_screens[0]); i++)
        if (*nav_gauge_screens[i] == scr) return true;
    return false;
}

static void fit_zones(lv_obj_t *scr)
{
    const bool wide = is_gauge_screen(scr);
    const int32_t w = wide ? NAV_HALF_W : NAV_EDGE_W;
    const int32_t h = wide ? NAV_FULL_H : NAV_EDGE_H;
    lv_obj_set_size(zone_prev, w, h);
    lv_obj_set_size(zone_next, w, h);
}

static void nav_goto(int idx)
{
    current_idx = idx;
    lv_obj_t *scr = *nav_screens[idx];
    lv_screen_load(scr);
    fit_zones(scr);
}

static void zone_pressed_cb(lv_event_t *e)
{
    const uint32_t now = lv_tick_get();
    if (last_nav_ms != 0 && now - last_nav_ms < NAV_REPEAT_MS) return;
    last_nav_ms = now;

    const int dir = (int)(intptr_t)lv_event_get_user_data(e);
    nav_goto((current_idx + dir + nav_screen_count) % nav_screen_count);
}

static lv_obj_t *make_zone(lv_align_t align, const char *symbol, int dir)
{
    lv_obj_t *z = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(z);
    lv_obj_align(z, align, 0, 0);
    lv_obj_add_flag(z, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(z, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(z, zone_pressed_cb, LV_EVENT_PRESSED, (void *)(intptr_t)dir);

    lv_obj_t *arrow = lv_label_create(z);
    lv_label_set_text(arrow, symbol);
    lv_obj_set_style_text_font(arrow, &lv_font_montserrat_16, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_color(arrow, lv_color_hex(NAV_ARROW_COLOR), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_opa(arrow, NAV_ARROW_OPA, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_align(arrow, align, dir < 0 ? NAV_ARROW_MARGIN : -NAV_ARROW_MARGIN, NAV_ARROW_Y);
    return z;
}

#if UI_ENABLE_SPLASH
static void splash_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    current_idx = 0;
    lv_screen_load_anim(*nav_screens[0], LV_SCR_LOAD_ANIM_FADE_ON, SCREEN_TRANSITION_MS, 0, false);
    fit_zones(*nav_screens[0]);
    lv_obj_remove_flag(zone_prev, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(zone_next, LV_OBJ_FLAG_HIDDEN);
}
#endif

void ui_navigation_init(void)
{
    zone_prev = make_zone(LV_ALIGN_TOP_LEFT, LV_SYMBOL_LEFT, -1);
    zone_next = make_zone(LV_ALIGN_TOP_RIGHT, LV_SYMBOL_RIGHT, 1);
    fit_zones(*nav_screens[0]);

#if UI_ENABLE_SPLASH
    lv_obj_add_flag(zone_prev, LV_OBJ_FLAG_HIDDEN);     /* sem navegar por cima do splash */
    lv_obj_add_flag(zone_next, LV_OBJ_FLAG_HIDDEN);
    splash_Animation(ui_Image2, 0);

    lv_timer_t *t = lv_timer_create(splash_timer_cb, SPLASH_DURATION_MS, NULL);
    lv_timer_set_repeat_count(t, 1);
#endif
}
