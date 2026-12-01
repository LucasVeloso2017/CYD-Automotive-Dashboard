// Teste do reconhecimento de carro (obd_recon) no PC, sem hardware.
//
//   cd preview && make -f test_recon.mk
//
// Um carro de mentira com duas centrais em broadcast (motor 7E8, cambio 7E9),
// respostas no formato do ELM327 com ATH1/ATS1: id, PCI e dados. O VIN vem em
// tres quadros (first frame + 2 consecutivos), como num VW de verdade.

#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "Arduino.h"
#include "elm327_link.h"
#include "obd_frames.h"
#include "obd_pids.h"
#include "obd_recon.h"
#include "vehicle_profile.h"

SerialStub Serial;
static unsigned long g_ms = 1000;
unsigned long millis(void) { return g_ms += 13; }
void delay(unsigned long) {}

extern std::vector<std::string> g_recon_lines;
extern bool g_recon_exists;

static std::map<std::string, std::string> g_script;
static std::vector<std::string> g_cmds;
static std::string g_resp;

extern "C" {
bool elm327_xfer(const char *cmd, unsigned long) {
    g_cmds.push_back(cmd);
    auto it = g_script.find(cmd);
    g_resp = (it != g_script.end()) ? it->second : (std::string(cmd).rfind("AT", 0) == 0 ? "OK\r\r>" : "NO DATA\r\r>");
    return true;
}
const char *elm327_response(void) { return g_resp.c_str(); }
bool elm327_response_error(void) { return g_resp.find("NO DATA") != std::string::npos; }
}

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { g_fail++; printf("  FALHOU: " __VA_ARGS__); printf("\n"); } } while (0)

static bool has_line(const std::string &prefix)
{
    for (auto &l : g_recon_lines) if (l.rfind(prefix, 0) == 0) return true;
    return false;
}

static const char *VIN_ATH1 =
    "7E8 10 14 49 02 01 39 42 57\r"
    "7E8 21 41 47 34 31 32 39 4C\r"
    "7E8 22 54 30 30 30 30 30 31\r\r>";

int main(void)
{
    obd_msg_t m[8];

    printf("== obd_collect: ATH1 ==\n");
    uint8_t n = obd_collect(VIN_ATH1, 3, m, 8);
    CHECK(n == 1 && m[0].id == 0x7E8 && m[0].done && m[0].len == 20, "VIN em 3 quadros: n=%u len=%u", n, m[0].len);
    char vin[18];
    CHECK(obd_parse_vin(&m[0], vin) && strcmp(vin, "9BWAG4129LT000001") == 0, "VIN: %s", vin);
    n = obd_collect("7E8064100BE3FA813\r7E9064100800000 01\r\r>", 3, m, 8);
    CHECK(n == 2 && m[0].id == 0x7E8 && m[1].id == 0x7E9 && m[1].len == 6 && m[1].d[5] == 0x01,
          "duas centrais, cada uma com seu id");

    printf("== obd_collect: ATH0 ==\n");
    n = obd_collect("014\r0:4902013942 57\r1:41473431323 94C\r2:54303030303031\r\r>", 0, m, 8);
    CHECK(n == 1 && m[0].done && m[0].len == 20 && obd_parse_vin(&m[0], vin) && strcmp(vin, "9BWAG4129LT000001") == 0,
          "VIN sem cabecalhos: %s", vin);
    n = obd_collect("SEARCHING...\r410B5F\r\r>", 0, m, 8);
    CHECK(n == 1 && m[0].len == 3 && m[0].d[2] == 0x5F, "single frame sem cabecalho");

    printf("== obd_pid_format ==\n");
    char v[64];
    const uint8_t rpm[] = { 0x0C, 0xEE }, lam[] = { 0x85, 0xA0, 0x80, 0x07 }, boost[] = { 0x1F, 0x19, 0x00, 0x1A, 0x40 };
    CHECK(obd_pid_format(0x0C, rpm, 2, v, sizeof(v)) && strstr(v, "rpm"), "rotacao: %s", v);
    CHECK(obd_pid_format(0x34, lam, 4, v, sizeof(v)) && strncmp(v, "1.044", 5) == 0, "lambda: %s", v);
    CHECK(obd_pid_format(0x70, boost, 5, v, sizeof(v)) && strstr(v, "200.0") && strstr(v, "210.0"),
          "0x70 passa do teto de 255 kPa do 0x0B: %s", v);
    CHECK(!obd_pid_format(0xEE, rpm, 2, v, sizeof(v)) && v[0] == '\0', "PID desconhecida fica sem valor");
    CHECK(obd_pid_name(0x52) && !obd_pid_name(0xEE), "nomes");

    printf("== reconhecimento completo ==\n");
    g_script = {
        { "0900\r", "7E8 06 49 00 55 40 00 00\r\r>" },
        { "0902\r", VIN_ATH1 },
        { "0100\r", "7E8 06 41 00 08 38 00 01\r7E9 06 41 00 08 00 00 00\r\r>" },
        { "0120\r", "7E8 06 41 20 00 00 00 01\r\r>" },
        { "0140\r", "7E8 06 41 40 00 00 00 10\r\r>" },
        { "0105\r", "7E8 03 41 05 7B\r7E9 03 41 05 7A\r\r>" },
        { "010B\r", "7E8 03 41 0B 64\r\r>" },
        { "010C\r", "7E8 04 41 0C 0C EE\r\r>" },
        { "015C\r", "7E8 03 41 5C 69\r\r>" },
    };
    g_recon_exists = false;
    CHECK(obd_recon_should_run("9BWAG4129LT000001"), "VIN sem arquivo: tem que reconhecer");
    obd_recon_run("9BWAG4129LT000001", '6', "VW TSI (EA211)");
    CHECK(!obd_recon_active(), "terminou");
    uint8_t done = 0, total = 0;
    obd_recon_progress(&done, &total);
    CHECK(total == 5 && done == 5, "05 0B 0C 0D 5C: %u/%u", done, total);
    CHECK(has_line("vin;9BWAG4129LT000001") && has_line("perfil;VW TSI") && has_line("protocolo;6"), "cabecalho do arquivo");
    CHECK(has_line("m09;02;7E8;") , "VIN no modo 09");
    CHECK(has_line("ecu;7E8;05 0B 0C 0D 5C"), "suporte do motor");
    CHECK(has_line("ecu;7E9;05"), "suporte do cambio");
    CHECK(has_line("pid;05;7E8;7B;Temperatura da agua;83 C") && has_line("pid;05;7E9;7A;"),
          "a mesma PID respondida pelas duas centrais");
    CHECK(has_line("pid;0B;7E8;64;Pressao no coletor (MAP);100 kPa"), "MAP decodificado");
    CHECK(has_line("pid;0D;;;Velocidade;sem resposta"), "PID suportada que nao respondeu tambem fica registrada");
    CHECK(has_line("pid;5C;7E8;69;Temperatura do oleo;65 C"), "oleo");
    CHECK(has_line("fim;5;"), "fim");
    bool h1 = false, h0 = false, bc = false;
    for (auto &c : g_cmds) { if (c == "ATH1\r") h1 = true; if (c == "ATH0\r") h0 = true; if (c == "ATSH7DF\r") bc = true; }
    CHECK(h1 && h0 && bc, "liga cabecalhos e broadcast, e desliga os cabecalhos no fim");
    for (auto &l : g_recon_lines) printf("    %s\n", l.c_str());

    printf("== quando roda ==\n");
    g_recon_exists = true;
    CHECK(!obd_recon_should_run("9BWAG4129LT000001"), "VIN com arquivo nao reconhece de novo");
    obd_recon_request();
    CHECK(obd_recon_should_run("9BWAG4129LT000001") && obd_recon_pending(), "'recon refazer' forca");

    printf("== perfil pelo VIN ==\n");
    CHECK(strstr(vp_select_for_vin("9BWAG4129LT000001")->name, "VW"), "9BW -> VW");
    CHECK(strstr(vp_select_for_vin("98M1U9000G4A23085")->name, "BMW"), "98M -> BMW");
    CHECK(strstr(vp_select_for_vin("JTDKB20U793500000")->name, "Generico"), "montadora sem perfil -> generico");
    CHECK(strstr(vp_select_for_vin("")->name, "Generico"), "sem VIN: fica o que estava");

    printf(g_fail == 0 ? "\nTODOS OS TESTES PASSARAM\n" : "\n%d FALHA(S)\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
