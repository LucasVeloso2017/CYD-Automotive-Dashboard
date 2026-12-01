#ifndef RECON_STORE_H
#define RECON_STORE_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Arquivos do reconhecimento na flash do CYD (LittleFS, a particao de 1 MB do
 * esquema "Huge APP"): um por VIN, em /recon/<VIN>.txt. Assim o levantamento
 * feito no carro, longe do computador, chega inteiro ao Mac depois — pelo
 * comando "recon" no Serial Monitor (ver o .ino). */

/** Monta a particao; formata na primeira vez (alguns segundos, uma vez so). */
bool recon_store_init(void);
/** Ja existe reconhecimento para este VIN? */
bool recon_store_has(const char *vin);

/** Abre (e zera) o arquivo do VIN para escrita. */
bool recon_store_open(const char *vin);
/** Uma linha (sem o \n). */
void recon_store_write(const char *line);
void recon_store_close(void);

/** Imprime todos os arquivos no Serial, cada um entre marcadores. */
void recon_store_dump(void);
/** Apaga todos: a proxima conexao reconhece de novo. */
void recon_store_clear(void);

#ifdef __cplusplus
}
#endif

#endif
