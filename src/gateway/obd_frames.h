#ifndef OBD_FRAMES_H
#define OBD_FRAMES_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Mensagens de uma resposta do ELM327 em CAN, ja remontadas (ISO-TP).
 *
 * Dois formatos de texto, conforme o ATH:
 *   ATH0  "490201394257" (single frame, sem PCI)
 *         "014" / "0:490201394257" / "1:..." (multi-frame: tamanho e pedacos)
 *   ATH1  "7E8064100BE3FA813" (id + PCI + dados)
 *         "7E8101449020139..." / "7E821..." (first frame / consecutivos)
 * Com ATH1 cada mensagem sai com o id de quem respondeu — e o que diz qual
 * central (motor, cambio...) publica o que. Espacos (ATS1) sao ignorados. */

#define OBD_MSG_MAX  64      /* bytes de uma mensagem: VIN (20) e bitmaps cabem com folga */

typedef struct {
    uint32_t id;             /* id CAN de quem respondeu; 0 com ATH0 */
    uint8_t  len;            /* bytes ja montados em d[] */
    uint8_t  want;           /* tamanho declarado (multi-frame); 0 = single frame */
    bool     done;           /* mensagem completa */
    uint8_t  d[OBD_MSG_MAX];
} obd_msg_t;

/**
 * Remonta as mensagens de uma resposta.
 *
 * @param resp    Texto cru do ELM327 (ate o '>').
 * @param id_hex  Digitos do id CAN no inicio da linha: 0 com ATH0, 3 em CAN
 *                11 bit, 8 em CAN 29 bit.
 * @param msgs    Saida.
 * @param cap     Capacidade de `msgs`.
 * @return Quantas mensagens (completas ou nao: veja `done`).
 */
uint8_t obd_collect(const char *resp, uint8_t id_hex, obd_msg_t *msgs, uint8_t cap);

/**
 * VIN de uma resposta ao 0902 ("49 02 01" + 17 caracteres).
 *
 * @param out  17 caracteres + '\0'.
 * @return `true` com um VIN de 17 caracteres imprimiveis.
 */
bool obd_parse_vin(const obd_msg_t *m, char out[18]);

#ifdef __cplusplus
}
#endif

#endif
