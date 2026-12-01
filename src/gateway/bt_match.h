#ifndef BT_MATCH_H
#define BT_MATCH_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Nome que a busca ativa procura enquanto nada foi conectado neste CYD. */
#define BT_DEFAULT_TARGET  "OBDII"

/**
 * O nome achado na busca e o dispositivo procurado?
 *
 * Ignora caixa, espacos, hifen e sublinhado, e aceita sufixo depois ("OBDII",
 * "OBD-II", "obdii_a1b2"). OBDII e OBD2 sao o mesmo dongle com grafias diferentes.
 */
bool bt_name_matches(const char *found, const char *target);

/**
 * Nome de verdade, que vale guardar na NVS?
 *
 * Dispositivo sem nome na busca aparece na lista como "Device N". Guardar isso
 * faria a busca procurar para sempre um nome que nao existe.
 */
bool bt_name_is_real(const char *name);

#ifdef __cplusplus
}
#endif

#endif
