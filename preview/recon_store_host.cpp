// recon_store em memoria, para os testes no PC (no CYD e LittleFS).
#include <string>
#include <vector>

#include "recon_store.h"

std::vector<std::string> g_recon_lines;   /* o que foi gravado */
bool g_recon_exists = true;               /* recon_store_has: true = ninguem reconhece por acaso */
std::string g_recon_vin;

extern "C" {
bool recon_store_init(void) { return true; }
bool recon_store_has(const char *) { return g_recon_exists; }
bool recon_store_open(const char *vin) { g_recon_vin = vin; g_recon_lines.clear(); return true; }
void recon_store_write(const char *line) { g_recon_lines.push_back(line); }
void recon_store_close(void) {}
void recon_store_dump(void) {}
void recon_store_clear(void) {}
}
