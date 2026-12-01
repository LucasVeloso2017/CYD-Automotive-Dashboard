#ifndef OBD_PIDS_H
#define OBD_PIDS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Nome, unidade e formula das PIDs do modo 01 (SAE J1979), para o
 * reconhecimento de um carro novo (obd_recon). Nao e o caminho do painel: os
 * gauges decodificam no gateway, so o que usam. Aqui vale a cobertura. */

/** Nome curto da PID, ou NULL se a tabela nao a conhece. */
const char *obd_pid_name(uint8_t pid);

/**
 * Decodifica os bytes de dado de uma PID (sem o 41 e sem o proprio PID).
 *
 * @param out   Texto do valor com a unidade ("95 kPa", "1.044 lambda,
 *              0.03 mA"). Vazio quando a PID nao tem formula aqui.
 * @return `true` quando decodificou.
 */
bool obd_pid_format(uint8_t pid, const uint8_t *d, uint8_t n, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif
