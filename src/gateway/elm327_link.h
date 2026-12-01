#ifndef ELM327_LINK_H
#define ELM327_LINK_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Troca crua com o ELM327, para quem roda dentro da task do gateway (o
 * reconhecimento, obd_recon). Fora dela a serial nao e de ninguem mais: nao
 * chame do loop do Arduino nem da UI. */

/** Manda `cmd` (com o \r) e espera o '>' por ate `timeout_ms`. */
bool        elm327_xfer(const char *cmd, unsigned long timeout_ms);
/** Texto da ultima resposta, ate o '>'. */
const char *elm327_response(void);
/** A ultima resposta foi NO DATA / ERROR / UNABLE TO CONNECT? */
bool        elm327_response_error(void);

#ifdef __cplusplus
}
#endif

#endif
