#ifndef OBD_RECON_H
#define OBD_RECON_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Reconhecimento de um carro: o levantamento que foi feito a mao no F20 pelo
 * ENET (docs/pids-f20.md), agora pelo ELM327 e sozinho.
 *
 * Em broadcast e com cabecalhos ligados (ATH1), para saber qual central
 * responde cada coisa:
 *   - modo 09: VIN, calibracao, nome das centrais;
 *   - modo 01: todos os bitmaps de suporte (0x00 a 0xE0), por central;
 *   - cada PID suportada lida uma vez, crua e decodificada (obd_pids).
 * Cada linha sai no serial com "[RECON] " e vai para /recon/<VIN>.txt
 * (recon_store). Roda dentro da task do gateway, entre o init e o polling.
 *
 * Formato do arquivo, uma linha por fato, campos separados por ';':
 *   vin;<VIN>                       perfil;<nome>            protocolo;<ATDPN>
 *   m09;<PID>;<id>;<hex>;<ascii>    resposta do modo 09
 *   ecu;<id>;<PIDs suportadas>      do bitmap dessa central
 *   pid;<PID>;<id>;<hex>;<nome>;<valor decodificado>
 *   fim;<PIDs lidas>;<ms>
 * O preview/recon_report.py transforma isso num documento como o do F20. */

/** Precisa rodar? Pedido manual pendente, ou VIN ainda sem arquivo. */
bool obd_recon_should_run(const char *vin);

/** Pede um reconhecimento na proxima oportunidade, mesmo de VIN conhecido. */
void obd_recon_request(void);
/** Ha pedido manual pendente? (barato: nao consulta a flash) */
bool obd_recon_pending(void);

/**
 * Faz o reconhecimento. Bloqueia a task do gateway por ~5-15 s.
 *
 * @param vin       VIN lido no init ("" quando o carro nao tem modo 09).
 * @param protocol  Digito do ATDPN (6..9 = CAN). Em K-line so o modo 09 e os
 *                  bitmaps saem, sem o id de cada central.
 * @param profile   Nome do perfil escolhido, so para o registro.
 */
void obd_recon_run(const char *vin, char protocol, const char *profile);

/** Em andamento (para a UI mostrar o progresso). */
bool obd_recon_active(void);
/** PIDs lidas e total a ler; total 0 enquanto ainda descobre o suporte. */
void obd_recon_progress(uint8_t *done, uint8_t *total);

#ifdef __cplusplus
}
#endif

#endif
