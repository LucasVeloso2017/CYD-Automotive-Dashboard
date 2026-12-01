#include "recon_store.h"

#include <Arduino.h>
#include <LittleFS.h>

#define RECON_DIR  "/recon"

static bool _mounted = false;
static File _file;

static String path_for(const char *vin)
{
    String p = RECON_DIR "/";
    for (const char *c = vin; *c; c++) p += isalnum((unsigned char)*c) ? *c : '_';
    p += ".txt";
    return p;
}

bool recon_store_init(void)
{
    /* true = formata se a particao nunca foi usada. A particao do esquema
     * "Huge APP" se chama "spiffs", que e o rotulo padrao do LittleFS aqui. */
    _mounted = LittleFS.begin(true);
    if (!_mounted) {
        Serial.println("[RECON] Flash: LittleFS nao montou; o reconhecimento so sai no serial");
        return false;
    }
    if (!LittleFS.exists(RECON_DIR)) LittleFS.mkdir(RECON_DIR);
    Serial.printf("[RECON] Flash: %u de %u kB usados\n",
                  (unsigned)(LittleFS.usedBytes() / 1024), (unsigned)(LittleFS.totalBytes() / 1024));
    return true;
}

bool recon_store_has(const char *vin)
{
    return _mounted && vin && *vin && LittleFS.exists(path_for(vin));
}

bool recon_store_open(const char *vin)
{
    if (!_mounted || !vin || !*vin) return false;
    if (_file) _file.close();
    _file = LittleFS.open(path_for(vin), "w");
    return (bool)_file;
}

void recon_store_write(const char *line)
{
    if (!_file) return;
    _file.print(line);
    _file.print('\n');
}

void recon_store_close(void)
{
    if (_file) _file.close();
}

void recon_store_dump(void)
{
    if (!_mounted) {
        Serial.println("[RECON] Flash nao montada");
        return;
    }
    File dir = LittleFS.open(RECON_DIR);
    if (!dir || !dir.isDirectory()) {
        Serial.println("[RECON] Nenhum reconhecimento salvo");
        return;
    }
    unsigned n = 0;
    for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
        Serial.printf("===== RECON %s =====\n", f.name());
        while (f.available()) Serial.write(f.read());
        Serial.printf("===== FIM %s =====\n", f.name());
        f.close();
        n++;
    }
    if (n == 0) Serial.println("[RECON] Nenhum reconhecimento salvo");
}

void recon_store_clear(void)
{
    if (!_mounted) return;
    File dir = LittleFS.open(RECON_DIR);
    if (!dir) return;
    String names[16];
    unsigned n = 0;
    for (File f = dir.openNextFile(); f && n < 16; f = dir.openNextFile()) {
        names[n++] = String(RECON_DIR "/") + f.name();
        f.close();
    }
    dir.close();
    for (unsigned i = 0; i < n; i++) LittleFS.remove(names[i]);
    Serial.printf("[RECON] %u reconhecimento(s) apagado(s)\n", n);
}
