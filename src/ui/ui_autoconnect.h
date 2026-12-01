#ifndef UI_AUTOCONNECT_H
#define UI_AUTOCONNECT_H

#ifdef __cplusplus
extern "C" {
#endif

/* Liga a busca ativa pelo dongle (bt_autoconnect_start) e a camada de progresso
 * do reconhecimento de carro novo. A busca nao tem prazo, entao nao ha camada
 * cobrindo a tela enquanto ela roda: a barra de status (ui_statusbar) mostra o
 * que esta acontecendo e o toque continua livre. */
void ui_autoconnect_init(void);

#ifdef __cplusplus
} /*extern "C"*/
#endif

#endif
