// Teste do polling multi-PID do elm327_gateway no PC, sem hardware.
//
//   cd preview && make -f test_poll.mk
//
// As respostas seguem o formato do ELM327 com ATE0/ATL0/ATS0/ATH0. Os bytes
// sao os que a DME do F20 devolveu pelo ENET para o mesmo pedido
// (docs/pids-f20.md); so o enquadramento (linha de tamanho e "N:") e do ELM.

#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "Arduino.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "bt_gateway.h"
#include "elm327_gateway.h"
#include "vehicle_data.h"
#include "vehicle_profile.h"

uint8_t elm327_test_parse(const char *resp, bool *truncated);   /* linkage C++, como no .cpp */
void    elm327_test_set_plan(const uint8_t *fast, uint8_t n_fast,
                             const uint8_t *slow, uint8_t n_slow, int mode);
bool    elm327_test_poll(void);
bool    elm327_test_init(void);
bool    elm327_test_physical(void);
bool    elm327_test_filtered(void);
void    elm327_test_dtc_bus(bool on);
void    elm327_test_step(void);
int     elm327_test_count(void);
void    elm327_test_start_learning(void);
uint8_t elm327_test_parse_msgs(const char *resp);
int     elm327_test_mode(void);

enum { MULTI_COUNT = 0, MULTI = 1, PACKED = 2, SINGLE = 3 };
void    elm327_test_set_count(int count);
/* 2 mudos de 6 bytes encolhem o orcamento para 5, e o que sobra ja nao chega a 7. */
#define OBD2_SHRINK_EXPECTED 2

/* ---- stubs de Arduino / FreeRTOS / BT --------------------------------- */
SerialStub Serial;
static unsigned long g_ms = 100000;
unsigned long millis(void) { return g_ms += 7; }
void delay(unsigned long) {}
void vTaskDelay(uint32_t) {}
int xTaskCreate(void (*)(void *), const char *, uint32_t, void *, int, TaskHandle_t *) { return pdPASS; }
void vTaskDelete(TaskHandle_t) {}
extern "C" {
bt_device_state_t bt_state = {};
bool bt_is_connected(void) { return true; }
}

static std::map<std::string, std::string> g_script;   /* comando -> resposta */
/* Respostas quando o cabecalho e 7E0 (vazio = o gateway do carro ignora o
 * pedido direto, que e o bug que deixou o painel em zero). */
static std::map<std::string, std::string> g_script_7e0;
/* Respostas com o filtro ATCRA7E8 ligado (vazio = o adaptador nao filtra direito). */
static std::map<std::string, std::string> g_script_7e8;
static bool g_filter = false;
static std::string g_any_poll;                         /* resposta para comando fora do script */
/* Carro em que resposta a partir deste tamanho (com o 0x41) fica muda, sem nem o
 * prompt: o F20 pela tomada OBD. 0 = desligado. */
static unsigned g_mute_from = 0;

static unsigned response_size(const std::string &cmd)
{
    std::string hex = cmd.substr(0, cmd.find('\r'));
    if (hex.size() % 2) hex.pop_back();              /* digito de contagem */
    unsigned bytes = 1;
    for (size_t i = 2; i + 1 < hex.size(); i += 2)
        bytes += 1u + vp_pid_data_len((uint8_t)strtoul(hex.substr(i, 2).c_str(), NULL, 16));
    return bytes;
}
static std::string g_header = "7DF";
static std::string g_last_cmd;
static std::string g_all_cmds;                         /* todos os comandos, em ordem */
static std::string g_rx;
static size_t g_rx_pos = 0;

extern "C" {
int bt_serial_available(void) { return (int)(g_rx.size() - g_rx_pos); }
int bt_serial_read(void) { return g_rx_pos < g_rx.size() ? (unsigned char)g_rx[g_rx_pos++] : -1; }
void bt_serial_print(const char *cmd) {
    g_last_cmd = cmd;
    g_all_cmds += cmd;
    std::string c = cmd;
    if (c.rfind("ATSH", 0) == 0) { g_header = c.substr(4, 3); g_rx = "OK\r\r>"; g_rx_pos = 0; return; }
    if (c == "ATCRA7E8\r") g_filter = true;
    if (c == "ATAR\r" || c == "ATZ\r") g_filter = false;
    if (c == "ATZ\r") g_header = "7DF";
    if (c.rfind("AT", 0) == 0) { g_rx = (c == "ATDPN\r") ? "A6\r\r>" : "OK\r\r>"; g_rx_pos = 0; return; }
    if (g_mute_from && c.rfind("01", 0) == 0 && response_size(c) >= g_mute_from) { g_rx.clear(); g_rx_pos = 0; return; }
    const auto &m = (g_header == "7E0") ? g_script_7e0 : g_filter ? g_script_7e8 : g_script;
    auto it = m.find(cmd);
    g_rx = (it != m.end()) ? it->second : !g_any_poll.empty() ? g_any_poll : "NO DATA\r\r>";
    g_rx_pos = 0;
}
}

/* ---- harness ----------------------------------------------------------- */
static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { g_fail++; printf("  FALHOU: " __VA_ARGS__); printf("\n"); } } while (0)
static bool near(float a, float b, float tol) { return std::fabs(a - b) <= tol; }

/* 0B 23 34 0F 42 05 do F20: 18 bytes, tres quadros, o ultimo com enchimento. */
static const char *F20_MULTI =
    "012\r0:410B64230488\r1:3485A080070F47\r2:42327805720000\r\r>";

int main(void)
{
    const uint8_t fast[] = { 0x0B, 0x23, 0x34 };
    const uint8_t slow[] = { 0x0F, 0x42, 0x05 };
    bool trunc = false;

    printf("== multi-frame com varios PIDs ==\n");
    memset(&vehicle.gauges, 0, sizeof(vehicle.gauges));
    CHECK(elm327_test_parse(F20_MULTI, &trunc) == 6, "esperava 6 PIDs");
    CHECK(!trunc, "mensagem completa nao e truncada");
    const vehicle_gauge_data_t &g = vehicle.gauges;
    CHECK(near(g.comb_pressure_bar, 116.0f, 0.01f), "rampa %.2f, esperava 116.0", g.comb_pressure_bar);
    CHECK(near(g.lambda, 1.0440f, 0.001f), "lambda %.4f, esperava 1.0440", g.lambda);
    CHECK(near(g.iat_c, 31.0f, 0.01f), "admissao %.1f, esperava 31", g.iat_c);
    CHECK(near(g.battery_v, 12.92f, 0.001f), "bateria %.3f, esperava 12.920", g.battery_v);
    CHECK(near(g.water_temp_c, 74.0f, 0.01f), "agua %.1f, esperava 74 (enchimento lido como PID?)", g.water_temp_c);

    printf("== etanol, oleo e barometro ==\n");
    CHECK(elm327_test_parse("00A\r0:415C63524B33\r1:6400000000000000\r\r>", &trunc) == 3,
          "esperava 3 PIDs");
    CHECK(near(g.oil_temp_c, 59.0f, 0.01f), "oleo %.1f, esperava 59", g.oil_temp_c);
    CHECK(near(g.ethanol_pct, 29.41f, 0.01f), "etanol %.2f, esperava 29.41", g.ethanol_pct);
    /* barometro de 100 kPa vale para o proximo 0x0B */
    CHECK(elm327_test_parse("410B64\r\r>", &trunc) == 1, "MAP sozinho");
    CHECK(near(g.boost_bar, 0.0f, 0.001f), "100 kPa com baro 100 = 0 bar, veio %.3f", g.boost_bar);

    printf("== single frame e varias ECUs ==\n");
    CHECK(elm327_test_parse("4105610F44\r\r>", &trunc) == 2, "single frame com 2 PIDs");
    CHECK(near(g.water_temp_c, 57.0f, 0.01f) && near(g.iat_c, 28.0f, 0.01f), "valores do single frame");
    CHECK(elm327_test_parse("SEARCHING...\r41055A\r410560\r\r>", &trunc) == 2,
          "uma mensagem por ECU no broadcast");

    printf("== lambda fora de faixa ==\n");
    vehicle.gauges.lambda = 1.0f;
    elm327_test_parse("4134FFFF8000\r\r>", &trunc);
    CHECK(near(g.lambda, 1.0f, 0.0001f), "0xFFFF (corte) nao pode virar lambda, veio %.3f", g.lambda);

    printf("== truncado ==\n");
    CHECK(elm327_test_parse("012\r0:410B64230488\r\r>", &trunc) == 2, "o que chegou ainda vale");
    CHECK(trunc, "faltou quadro: tem que acusar truncado");
    CHECK(elm327_test_parse("NO DATA\r\r>", &trunc) == 0, "NO DATA nao rende PID");

    printf("== pedido montado ==\n");
    elm327_test_set_plan(fast, 3, slow, 3, MULTI_COUNT);
    g_header = "7DF";
    /* 18 bytes de resposta = 3 quadros: o digito e 3. Com "1" o ELM327 devolve so
     * o primeiro quadro, e o firmware desistia da contagem para sempre. */
    g_script = { { "010B23340F42053\r", F20_MULTI } };
    const uint32_t rev = vehicle.gauges.data_rev;
    CHECK(elm327_test_poll(), "pedido com resposta valida");
    CHECK(g_last_cmd == "010B23340F42053\r", "comando: %s", g_last_cmd.c_str());
    CHECK(vehicle.gauges.data_rev == rev + 1, "uma notificacao por resposta, nao por PID");
    CHECK(elm327_test_count() == 1, "resposta completa mantem a contagem");

    printf("== contagem acompanha o tamanho do pedido ==\n");
    {
        const uint8_t only_lambda[] = { 0x34 };
        elm327_test_set_plan(only_lambda, 1, NULL, 0, MULTI_COUNT);
        g_script = { { "01341\r", "413485A08007\r\r>" } };
        CHECK(elm327_test_poll() && g_last_cmd == "01341\r", "lambda sozinha cabe num quadro: %s", g_last_cmd.c_str());
        const uint8_t two[] = { 0x34, 0x05, 0x42 };   /* 11 bytes: dois quadros */
        elm327_test_set_plan(two, 3, NULL, 0, MULTI_COUNT);
        g_script = { { "013405422\r", "00B\r0:413485A08007\r1:0561423278000000\r\r>" } };
        CHECK(elm327_test_poll() && g_last_cmd == "013405422\r", "dois quadros: %s", g_last_cmd.c_str());
        CHECK(near(vehicle.gauges.water_temp_c, 57.0f, 0.01f), "agua do segundo quadro: %.1f", vehicle.gauges.water_temp_c);
    }

    printf("== escada de modos ==\n");
    elm327_test_set_plan(fast, 3, slow, 3, MULTI_COUNT);
    g_script = { { "010B23340F42053\r", "012\r0:410B64230488\r\r>" } };   /* adaptador corta o multi-frame */
    for (int i = 0; i < 3; i++) elm327_test_poll();
    CHECK(elm327_test_mode() == MULTI, "3 truncados seguidos: tira a contagem (modo %d)", elm327_test_mode());
    g_script = { { "010B23340F4205\r", F20_MULTI } };
    CHECK(elm327_test_poll() && g_last_cmd == "010B23340F4205\r", "sem o digito de contagem: %s",
          g_last_cmd.c_str());
    CHECK(elm327_test_mode() == MULTI, "resposta boa nao desce de modo");

    g_script.clear();                                                       /* tudo NO DATA */
    g_script_7e8.clear();
    g_all_cmds.clear();
    for (int i = 0; i < 3; i++) elm327_test_poll();
    CHECK(g_all_cmds.find("ATSH7DF\r") != std::string::npos,
          "DME muda em 7E0: antes de desistir do multi, tenta o broadcast");
    CHECK(g_all_cmds.find("ATCRA7E8\r") != std::string::npos, "o broadcast comeca so com a resposta da DME");
    CHECK(elm327_test_filtered() && elm327_test_mode() == MULTI_COUNT && elm327_test_count() == 1,
          "uma central so: volta a ter contagem (modo %d, contagem %d)", elm327_test_mode(), elm327_test_count());
    for (int i = 0; i < 3; i++) elm327_test_poll();
    CHECK(elm327_test_filtered() && elm327_test_mode() == MULTI, "falhou: tira a contagem, mantem o filtro (modo %d)",
          elm327_test_mode());
    for (int i = 0; i < 3; i++) elm327_test_poll();
    CHECK(elm327_test_filtered() && elm327_test_mode() == PACKED && elm327_test_count() == 1,
          "resposta longa nao vem: agrupado, ainda so com a DME (modo %d, contagem %d)", elm327_test_mode(), elm327_test_count());
    for (int i = 0; i < 3; i++) elm327_test_poll();
    CHECK(elm327_test_filtered() && elm327_test_mode() == PACKED && elm327_test_count() == 0,
          "falhou: tira a contagem, mantem o filtro (modo %d, contagem %d)", elm327_test_mode(), elm327_test_count());
    g_all_cmds.clear();
    for (int i = 0; i < 3; i++) elm327_test_poll();
    CHECK(!elm327_test_filtered() && g_all_cmds.find("ATAR\r") != std::string::npos,
          "nem curta com filtro: aceita todas as centrais");
    CHECK(elm327_test_mode() == PACKED, "sem filtro continua agrupando (modo %d)", elm327_test_mode());
    for (int i = 0; i < 3; i++) elm327_test_poll();
    CHECK(elm327_test_mode() == SINGLE, "nem agrupado: um PID por vez (modo %d)", elm327_test_mode());
    g_script = { { "010B\r", "410B64\r\r>" } };
    CHECK(elm327_test_poll() && g_last_cmd == "010B\r", "um PID por pedido: %s", g_last_cmd.c_str());
    for (int i = 0; i < 5; i++) elm327_test_poll();
    CHECK(elm327_test_mode() == SINGLE, "ultimo degrau nao tem para onde descer");

    printf("== agrupado: cada resposta num quadro CAN ==\n");
    {
        const uint8_t fast_l[] = { 0x34, 0x0B, 0x23 };
        elm327_test_set_plan(fast_l, 3, slow, 3, PACKED);
        g_script = {
            { "0134\r",     "4134859880 07\r\r>" },
            { "010B23\r",   "410B64230488\r\r>" },
            { "010F42\r",   "410F4742327 8\r\r>" },
        };
        vehicle.gauges.lambda = 0.0f;
        CHECK(elm327_test_poll() && g_last_cmd == "0134\r", "lambda sozinha: %s", g_last_cmd.c_str());
        CHECK(near(vehicle.gauges.lambda, 1.0440f, 0.001f), "lambda do pedido agrupado: %.4f", vehicle.gauges.lambda);
        CHECK(elm327_test_poll() && g_last_cmd == "010B23\r", "turbo + rampa: %s", g_last_cmd.c_str());
        CHECK(elm327_test_poll() && g_last_cmd == "010F42\r", "lentas que cabem num quadro: %s", g_last_cmd.c_str());
        CHECK(elm327_test_mode() == PACKED, "respostas boas nao descem de modo");
    }

    printf("== agrupado em broadcast: contagem sem trocar de modo ==\n");
    {
        /* O bug do up! TSI: o aprendizado terminava no agrupado e jogava o
         * polling de volta para o multi, que o adaptador nao aguenta. */
        const uint8_t fast_l[] = { 0x34, 0x0B, 0x23 };
        elm327_test_set_plan(fast_l, 3, slow, 3, PACKED);    /* broadcast, sem contagem */
        elm327_test_start_learning();
        g_script = {
            { "0134\r",   "4134859880 07\r\r>" },  { "01341\r",   "4134859880 07\r\r>" },
            { "010B23\r", "410B64230488\r\r>" },   { "010B231\r", "410B64230488\r\r>" },
            { "010F42\r", "410F474232 78\r\r>" },  { "010F421\r", "410F474232 78\r\r>" },
            { "0105\r",   "410561\r\r>" },          { "01051\r",   "410561\r\r>" },
            { "010F\r",   "410F47\r\r>" },          { "010F1\r",   "410F47\r\r>" },
            { "014205\r", "41423278 0561\r\r>" },   { "0142051\r", "41423278 0561\r\r>" },
        };
        for (int i = 0; i < 12 && elm327_test_count() == 0; i++) elm327_test_poll();
        CHECK(elm327_test_mode() == PACKED, "aprender no agrupado nao muda o modo (modo %d)", elm327_test_mode());
        CHECK(elm327_test_count() == 1, "uma central respondendo: contagem 1 (veio %d)", elm327_test_count());
        elm327_test_poll();
        CHECK(g_last_cmd.size() >= 2 && g_last_cmd[g_last_cmd.size() - 2] == '1', "pedido agrupado com contagem: %s",
              g_last_cmd.c_str());

        /* contagem que falha sai antes de o modo descer */
        g_script.clear();
        for (int i = 0; i < 3; i++) elm327_test_poll();
        CHECK(elm327_test_mode() == PACKED && elm327_test_count() == 0,
              "falhou com contagem: tira a contagem e fica no agrupado (modo %d, contagem %d)",
              elm327_test_mode(), elm327_test_count());
        for (int i = 0; i < 3; i++) elm327_test_poll();
        CHECK(elm327_test_mode() == SINGLE, "falhou sem contagem: desce (modo %d)", elm327_test_mode());
    }

    printf("== lambda no primeiro quadro ==\n");
    {
        /* adaptador que corta o multi-frame no primeiro quadro: com a lambda na
         * frente do pedido, ela chega mesmo assim */
        vehicle.gauges.lambda = 0.0f;
        CHECK(elm327_test_parse("012\r0:413485A08007\r\r>", &trunc) == 1 && trunc, "so o primeiro quadro");
        CHECK(near(vehicle.gauges.lambda, 1.0440f, 0.001f), "lambda do primeiro quadro: %.4f", vehicle.gauges.lambda);
    }

    printf("== init: gateway ignora 7E0 ==\n");
    {
        /* Duas ECUs em broadcast (DME e cambio), cada uma com seu bitmap. */
        g_script = {
            { "0100\r", "4100BE3FA813\r410080000001\r\r>" },
            { "0120\r", "4120A007B011\r\r>" },
            { "0140\r", "4140FED0C410\r\r>" },
        };
        g_script_7e0.clear();
        g_script_7e8.clear();
        g_header = "7DF";
        CHECK(elm327_test_init(), "init tem que fechar mesmo sem resposta em 7E0");
        CHECK(!elm327_test_physical(), "sem resposta em 7E0 o polling tem que ficar em broadcast");
        CHECK(!elm327_test_filtered(), "filtro sem resposta nao pode ficar ligado");
        CHECK(g_header == "7DF", "cabecalho final %s, esperava 7DF", g_header.c_str());
        CHECK(elm327_test_mode() == MULTI, "broadcast nao leva contagem de respostas (modo %d)", elm327_test_mode());

        g_script["01340B2305420F\r"] = F20_MULTI;   /* rapidas + as 3 primeiras lentas do plano */
        CHECK(elm327_test_poll(), "em broadcast a leitura tem que chegar: %s", g_last_cmd.c_str());
        CHECK(g_last_cmd == "01340B2305420F\r", "broadcast sem digito de contagem: %s", g_last_cmd.c_str());

        /* Aprendizado: o cambio tambem responde quando o pedido leva o 0x5C.
         * Duas voltas do rodizio (4 pedidos) e a contagem vira 2. */
        g_script["01340B235C5233\r"] = std::string(F20_MULTI).insert(0, "415C50\r");
        CHECK(elm327_test_parse_msgs(g_script["01340B235C5233\r"].c_str()) == 2, "duas ECUs, duas mensagens");
        for (int i = 0; i < 3; i++) elm327_test_poll();
        CHECK(elm327_test_mode() == MULTI_COUNT && elm327_test_count() == 2,
              "aprendeu 2 ECUs: modo %d, contagem %d", elm327_test_mode(), elm327_test_count());
        g_script["01340B2305420F2\r"] = F20_MULTI;
        CHECK(elm327_test_poll() && g_last_cmd == "01340B2305420F2\r",
              "pedido com contagem aprendida: %s", g_last_cmd.c_str());
    }

    printf("== init: 7E0 ignorado, broadcast filtrado na DME ==\n");
    {
        const std::map<std::string, std::string> dme = {
            { "0100\r", "4100BE3FA813\r\r>" },
            { "0120\r", "4120A007B011\r\r>" },
            { "0140\r", "4140FED0C410\r\r>" },
            { "01340B2305420F3\r", F20_MULTI },
        };
        g_script_7e0.clear();
        g_script_7e8 = dme;
        g_header = "7DF";
        CHECK(elm327_test_init(), "init com filtro");
        CHECK(!elm327_test_physical() && elm327_test_filtered(), "broadcast com a resposta so da DME");
        CHECK(elm327_test_mode() == MULTI_COUNT, "uma central: contagem de respostas (modo %d)", elm327_test_mode());
        CHECK(elm327_test_poll() && g_last_cmd == "01340B2305420F3\r", "pedido com os quadros da resposta: %s",
              g_last_cmd.c_str());

        g_all_cmds.clear();
        elm327_test_dtc_bus(true);
        CHECK(!g_filter && g_all_cmds.find("ATAR\r") != std::string::npos,
              "DTC tem que ouvir todas as centrais, nao so a DME");
        elm327_test_dtc_bus(false);
        CHECK(g_filter, "polling volta a ouvir so a DME");
    }

    printf("== o que esta na tela vai em todo pedido ==\n");
    {
        const std::map<std::string, std::string> dme = {
            { "0100\r", "4100BE3FA813\r\r>" },
            { "0120\r", "4120A007B011\r\r>" },
            { "0140\r", "4140FED0C410\r\r>" },
        };
        g_script_7e0 = dme;
        g_script_7e8.clear();
        g_header = "7DF";
        const uint16_t nano = (1u << VP_METRIC_LAMBDA) | (1u << VP_METRIC_WATER_TEMP) | (1u << VP_METRIC_BATTERY);
        elm327_set_screen_metrics(nano);
        CHECK(elm327_test_init(), "init");
        g_any_poll = "410561\r\r>";      /* qualquer pedido de modo 01 rende uma leitura */
        for (int i = 0; i < 6; i++) {
            elm327_test_poll();
            CHECK(g_last_cmd.rfind("01340542", 0) == 0, "nanomode: lambda, agua e tensao em todo pedido: %s",
                  g_last_cmd.c_str());
        }
        /* trocou de tela: vale no proximo pedido */
        elm327_set_screen_metrics(1u << VP_METRIC_ETHANOL);
        elm327_test_poll();
        CHECK(g_last_cmd.rfind("0152", 0) == 0, "etanol abre o pedido da tela de etanol: %s", g_last_cmd.c_str());
        /* sem gauge na tela o polling continua, para os maximos nao pararem */
        elm327_set_screen_metrics(0);
        elm327_test_poll();
        CHECK(g_last_cmd.rfind("01", 0) == 0 && g_last_cmd.size() > 4, "sem nada na tela o rodizio segue: %s",
              g_last_cmd.c_str());
        /* devolve o padrao para os proximos blocos */
        g_any_poll.clear();
        elm327_set_screen_metrics((1u << VP_METRIC_LAMBDA) | (1u << VP_METRIC_MAP) | (1u << VP_METRIC_FUEL_RAIL));
    }

    printf("== carro sem responder na conexao: tenta de novo sozinho ==\n");
    {
        const std::map<std::string, std::string> dme = {
            { "0100\r", "4100BE3FA813\r\r>" },
            { "0120\r", "4120A007B011\r\r>" },
            { "0140\r", "4140FED0C410\r\r>" },
        };
        g_script.clear();
        g_script_7e0.clear();
        g_script_7e8.clear();
        g_any_poll.clear();
        g_header = "7DF";
        elm327_init_session();
        elm327_test_step();
        CHECK(!elm327_is_ready() && elm327_init_failed(), "ignicao desligada: sem sessao, e a tela sabe");

        /* a primeira espera e de 2 s: antes disso, nada de bater no barramento */
        g_all_cmds.clear();
        elm327_test_step();
        elm327_test_step();
        CHECK(g_all_cmds.empty(), "ainda esperando: %s", g_all_cmds.c_str());
        g_ms += 2100;
        elm327_test_step();          /* venceu a espera */
        elm327_test_step();          /* tentou e falhou de novo */
        CHECK(g_all_cmds.find("ATZ\r") != std::string::npos, "tentou de novo depois da espera");
        CHECK(elm327_init_failed(), "segue sem resposta");
        g_ms += 3000;                /* a segunda espera dobrou: 3 s nao bastam */
        g_all_cmds.clear();
        elm327_test_step();
        elm327_test_step();
        CHECK(g_all_cmds.empty(), "intervalo dobrou: %s", g_all_cmds.c_str());

        g_script = g_script_7e0 = dme;   /* ligou a ignicao */
        g_any_poll = "410561\r\r>";
        g_ms += 5100;
        elm327_test_step();
        elm327_test_step();
        CHECK(elm327_is_ready() && !elm327_init_failed(), "carro respondeu: sessao de pe, sem reiniciar o CYD");
        CHECK(elm327_test_mode() == MULTI_COUNT, "no modo mais rapido (modo %d)", elm327_test_mode());
    }

    printf("== carro cala com a sessao de pe: partida ou ignicao ==\n");
    {
        for (int i = 0; i < 12; i++) elm327_test_step();    /* prova o modo */
        CHECK(elm327_is_ready() && elm327_test_physical(), "polling normal");
        std::map<std::string, std::string> dme = g_script_7e0;
        const std::string any = g_any_poll;
        g_script.clear();
        g_script_7e0.clear();
        g_any_poll.clear();

        for (int i = 0; i < 20; i++) { elm327_test_step(); g_ms += 50; }   /* ~1 s de silencio */
        CHECK(elm327_test_mode() == MULTI_COUNT && elm327_test_physical() && elm327_test_count() == 1,
              "silencio nao desce a escada (modo %d, contagem %d)", elm327_test_mode(), elm327_test_count());
        CHECK(elm327_is_ready(), "1 s de silencio nao derruba a sessao");

        g_ms += 5000;
        elm327_test_step();
        CHECK(!elm327_is_ready(), "5 s sem leitura: reinicia a sessao");
        elm327_test_step();
        CHECK(elm327_init_failed(), "carro ainda calado");

        g_script = g_script_7e0 = dme;
        g_any_poll = any;
        g_ms += 2100;
        elm327_test_step();
        elm327_test_step();
        CHECK(elm327_is_ready() && elm327_test_mode() == MULTI_COUNT, "voltou no modo mais rapido (modo %d)", elm327_test_mode());
        elm327_test_step();
        CHECK(vehicle.gauges.valid, "dados chegando de novo");
        g_any_poll.clear();
    }

    printf("== nenhum modo provado: pedidos mudos descem a escada inteira antes de reiniciar ==\n");
    {
        elm327_test_set_plan(fast, 3, slow, 3, MULTI_COUNT);
        g_script.clear();
        g_script_7e0.clear();
        g_script_7e8.clear();
        g_any_poll.clear();
        bool reached_single = false;
        int steps = 0;
        for (; steps < 40 && elm327_is_ready(); steps++) {
            elm327_test_step();
            g_ms += 1200;                /* o custo real de um pedido sem resposta */
            if (elm327_test_mode() == SINGLE) reached_single = true;
        }
        CHECK(reached_single, "chegou ao ultimo degrau sem ser interrompido (%d pedidos)", steps);
        CHECK(!elm327_is_ready(), "com a escada no fim, reinicia a sessao");
    }

    printf("== F20 pela tomada OBD: 7E0 ignorado, resposta longa muda, filtro funciona ==\n");
    {
        elm327_set_screen_metrics((1u << VP_METRIC_LAMBDA) | (1u << VP_METRIC_MAP) | (1u << VP_METRIC_FUEL_RAIL));
        g_script_7e0.clear();
        g_script = g_script_7e8 = {
            { "0100\r", "4100BE3FA813\r\r>" },
            { "0120\r", "4120A007B011\r\r>" },
            { "0140\r", "4140FED0C410\r\r>" },
        };
        g_any_poll = "410561\r\r>";
        g_header = "7DF";
        g_mute_from = 8;                 /* so o multi-frame fica mudo */
        CHECK(elm327_test_init(), "init");
        CHECK(elm327_test_filtered() && elm327_test_mode() == PACKED && elm327_test_count() == 1,
              "sai do init no agrupado, filtrado e com contagem (modo %d, contagem %d)", elm327_test_mode(), elm327_test_count());
        CHECK(g_filter, "filtro ligado no ELM327");

        g_mute_from = 7;                 /* o quadro cheio tambem, como no log do carro */
        int muted = 0;
        for (int i = 0; i < 40; i++) {
            elm327_test_poll();
            if (response_size(g_last_cmd) >= 7) muted++;
        }
        CHECK(muted == OBD2_SHRINK_EXPECTED, "pedidos que travam param depois de encolher (%d mudos)", muted);
        g_all_cmds.clear();
        for (int i = 0; i < 24; i++) {
            elm327_test_poll();
            CHECK(response_size(g_last_cmd) < 7, "nao volta ao tamanho que trava: %s", g_last_cmd.c_str());
            CHECK(g_last_cmd.size() >= 2 && g_last_cmd[g_last_cmd.size() - 2] == '1', "contagem 1: %s", g_last_cmd.c_str());
        }
        CHECK(g_all_cmds.find("52") != std::string::npos, "etanol segue no rodizio: %s", g_all_cmds.c_str());
        CHECK(elm327_test_mode() == PACKED && elm327_test_filtered(), "continua no agrupado filtrado (modo %d)", elm327_test_mode());
        g_mute_from = 0;
        g_any_poll.clear();
    }

    printf("== contagem de varias centrais sai no primeiro pedido mudo ==\n");
    {
        elm327_test_set_plan(fast, 3, slow, 3, PACKED);
        g_script.clear();
        g_any_poll = "410561\r\r>\r410562\r\r>";
        elm327_test_set_count(2);
        for (int i = 0; i < 12; i++) elm327_test_poll();      /* prova o modo */
        CHECK(elm327_test_count() == 2, "contagem aprendida (veio %d)", elm327_test_count());
        g_mute_from = 1;
        elm327_test_poll();
        g_mute_from = 0;
        CHECK(elm327_test_count() == 0, "primeiro mudo tira a contagem, mesmo com o modo provado (veio %d)", elm327_test_count());
        g_any_poll.clear();
    }

    printf("== modo ainda nao provado continua descendo ==\n");
    {
        elm327_test_set_plan(fast, 3, slow, 3, PACKED);
        g_script.clear();
        for (int i = 0; i < 3; i++) elm327_test_poll();
        CHECK(elm327_test_mode() == SINGLE, "adaptador que nunca respondeu neste modo: desce (modo %d)", elm327_test_mode());
    }

    printf("== init: DME responde em 7E0 ==\n");
    {
        g_script = g_script_7e0 = {
            { "0100\r", "4100BE3FA813\r\r>" },
            { "0120\r", "4120A007B011\r\r>" },
            { "0140\r", "4140FED0C410\r\r>" },
        };
        g_header = "7DF";
        CHECK(elm327_test_init(), "init");
        CHECK(elm327_test_physical() && g_header == "7E0", "com resposta em 7E0 fica so na DME");
        CHECK(!elm327_test_filtered(), "enderecado direto nao precisa de filtro");
        CHECK(elm327_test_mode() == MULTI_COUNT, "so a DME: contagem de respostas (modo %d)", elm327_test_mode());
    }

    printf(g_fail == 0 ? "\nTODOS OS TESTES PASSARAM\n" : "\n%d FALHA(S)\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
