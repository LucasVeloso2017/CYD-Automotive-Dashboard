// Teste da busca ativa pelo dongle no PC, sem hardware.
//
//   cd preview && make -f test_bt.mk
//
// bt_gateway.cpp real contra uma BluetoothSerial falsa (host_stubs_bt), que
// reproduz a regra da biblioteca que travava a busca depois de uma falha.

#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "Arduino.h"
#include "BluetoothSerial.h"
#include "Preferences.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "bt_gateway.h"
#include "bt_match.h"
#include "elm327_gateway.h"

void bt_test_reboot(void);
BluetoothSerial &bt_test_serial(void);
const char *bt_test_target(void);

SerialStub Serial;
std::map<std::string, std::string> g_nvs;
static unsigned long g_ms = 1000;
unsigned long millis(void) { return g_ms; }
void delay(unsigned long ms) { g_ms += ms; }
void vTaskDelay(uint32_t) {}
/* A task de conexao roda inteira na hora: o que interessa e a sequencia. */
int xTaskCreate(void (*fn)(void *), const char *, uint32_t, void *arg, int, TaskHandle_t *out) {
    if (out) *out = (TaskHandle_t)1;
    fn(arg);
    return pdPASS;
}
void vTaskDelete(TaskHandle_t) {}

static int g_sessions = 0;
void elm327_init_session(void) { g_sessions++; }
void elm327_reset_session(void) {}
void elm327_loop(void) {}

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { g_fail++; printf("  FALHOU: " __VA_ARGS__); printf("\n"); } } while (0)

static const char *DONGLE = "aa:bb:cc:dd:ee:01";

static void run(unsigned long ms)
{
    for (unsigned long t = 0; t < ms; t += 50) {
        g_ms += 50;
        bt_loop();
    }
}

static void found(const char *name, const char *addr)
{
    BluetoothSerial &s = bt_test_serial();
    if (!s.cb) return;
    BTAdvertisedDevice d;
    d.name = name;
    d.addr = addr;
    s.cb(&d);
}

static void boot(void)
{
    bt_test_reboot();
    bt_test_serial() = BluetoothSerial();
    bt_init();
    bt_autoconnect_start();
}

int main(void)
{
    printf("== nomes ==\n");
    CHECK(bt_name_matches("OBDII", "OBDII"), "exato");
    CHECK(bt_name_matches("obd-ii", "OBDII") && bt_name_matches("OBD II", "OBDII") &&
          bt_name_matches("OBD2", "OBDII") && bt_name_matches("OBDII_A1B2", "OBDII"), "grafias do mesmo dongle");
    CHECK(!bt_name_matches("JBL Wave", "OBDII") && !bt_name_matches("", "OBDII"), "outro dispositivo nao");
    CHECK(bt_name_matches("Vgate iCar", "Vgate") && !bt_name_matches("OBDII", "Vgate"), "alvo salvo vale igual");
    CHECK(!bt_name_is_real("Device 3") && !bt_name_is_real("") && bt_name_is_real("OBDII"), "nome de verdade");

    printf("== primeiro boot: acha pelo nome, conecta e guarda ==\n");
    {
        g_nvs.clear();
        boot();
        CHECK(!strcmp(bt_test_target(), "OBDII"), "sem nada salvo, procura OBDII: %s", bt_test_target());
        BluetoothSerial &s = bt_test_serial();
        run(100);
        CHECK(s.scans == 1, "sem endereco salvo, comeca buscando (%d)", s.scans);
        s.reachable = DONGLE;
        found("JBL Wave", "11:22:33:44:55:66");
        run(100);
        CHECK(!bt_is_connected(), "outro dispositivo nao conecta");
        found("OBDII", DONGLE);
        run(1000);
        CHECK(bt_is_connected(), "achou OBDII: conecta sozinho");
        CHECK(s.by_name == 0, "nunca por nome: falhar por nome trava a busca seguinte");
        CHECK(g_nvs["addr"] == DONGLE && g_nvs["name"] == "OBDII", "guardou %s / %s", g_nvs["addr"].c_str(), g_nvs["name"].c_str());
    }

    printf("== reinicio: conecta direto, sem busca ==\n");
    {
        boot();
        BluetoothSerial &s = bt_test_serial();
        s.reachable = DONGLE;
        run(500);
        CHECK(bt_is_connected() && s.scans == 0, "endereco salvo dispensa a busca (buscas %d)", s.scans);
        CHECK(s.last_connect == DONGLE, "no endereco salvo: %s", s.last_connect.c_str());
    }

    printf("== dongle ainda sem energia: insiste ate conseguir ==\n");
    {
        boot();
        BluetoothSerial &s = bt_test_serial();
        run(500);
        CHECK(!bt_is_connected() && s.connects == 1, "tentou o endereco e falhou (%d)", s.connects);
        run(2000);
        CHECK(s.scans == 1, "depois da falha a busca tem que rodar (%d): era aqui que travava", s.scans);
        run(30000);
        CHECK(s.scans >= 2 && s.connects >= 2, "segue alternando (buscas %d, conexoes %d)", s.scans, s.connects);
        CHECK(!bt_is_connected(), "sem dongle, sem conexao");

        s.reachable = DONGLE;         /* carro ligou */
        run(30000);
        CHECK(bt_is_connected(), "dongle voltou: conecta sem reiniciar");
    }

    printf("== conexao cai: volta sozinho ==\n");
    {
        BluetoothSerial &s = bt_test_serial();
        const int before = g_sessions;
        s.link = false;
        s.reachable.clear();
        run(100);
        CHECK(!bt_is_connected(), "percebeu a queda");
        run(3000);
        CHECK(s.scans >= 1, "buscando de novo (a biblioteca so libera depois de um connect que falha)");
        s.reachable = DONGLE;
        s.scans = 0;
        run(30000);
        CHECK(bt_is_connected() && g_sessions > before, "reconectou e reiniciou o ELM327");
    }

    printf("== lista cheia nao esconde o dongle ==\n");
    {
        g_nvs.clear();
        boot();
        BluetoothSerial &s = bt_test_serial();
        run(100);
        char addr[18];
        for (int i = 0; i < BT_MAX_SCAN_RESULTS + 2; i++) {
            snprintf(addr, sizeof(addr), "22:00:00:00:00:%02x", i);
            found("Vizinho", addr);
        }
        CHECK(bt_state.count == BT_MAX_SCAN_RESULTS, "lista no teto: %u", (unsigned)bt_state.count);
        s.reachable = DONGLE;
        found("OBDII", DONGLE);
        run(1000);
        CHECK(bt_is_connected() && s.last_connect == DONGLE, "achou com a lista cheia");
    }

    printf("== lista cheia e tentativa direta: nao herda o nome do vizinho ==\n");
    {
        g_nvs.clear();
        g_nvs["addr"] = DONGLE;
        g_nvs["name"] = "OBDII";
        boot();
        BluetoothSerial &s = bt_test_serial();
        run(2000);                    /* direto falhou, a busca esta rodando */
        CHECK(s.scanning, "buscando");
        char addr[18];
        for (int i = 0; i < BT_MAX_SCAN_RESULTS + 1; i++) {
            snprintf(addr, sizeof(addr), "66:00:00:00:00:%02x", i);
            found("Vizinho", addr);
        }
        s.reachable = DONGLE;
        run(16000);                   /* acabou a busca: nova tentativa direta */
        CHECK(bt_is_connected() && s.last_connect == DONGLE, "conectou direto com a lista cheia");
        CHECK(g_nvs["name"] == "OBDII", "o alvo salvo continua OBDII, veio %s", g_nvs["name"].c_str());
        CHECK(!strcmp(bt_state.connected_name, "OBDII"), "conectado com o nome certo: %s", bt_state.connected_name);
    }

    printf("== a busca de novo nao mexe nos indices da lista ==\n");
    {
        g_nvs.clear();
        boot();
        run(100);
        found("Vizinho", "33:00:00:00:00:01");
        found("Outro", "33:00:00:00:00:02");
        run(20000);                   /* acabou uma busca, comecou outra */
        CHECK(bt_test_serial().scans >= 2, "buscou de novo (%d)", bt_test_serial().scans);
        CHECK(bt_state.count == 2 && !strcmp(bt_state.results[1].name, "Outro"), "lista mantida");
        found("Outro", "33:00:00:00:00:02");
        CHECK(bt_state.count == 2, "dispositivo repetido nao duplica");
    }

    printf("== dispositivo sem nome: placeholder nao vira alvo ==\n");
    {
        g_nvs.clear();
        boot();
        BluetoothSerial &s = bt_test_serial();
        run(100);
        s.reachable = "44:00:00:00:00:01";
        found("", "44:00:00:00:00:01");
        CHECK(!strncmp(bt_state.results[0].name, "Device", 6), "sem nome aparece como Device N");
        bt_connect(0);                /* toque na lista */
        run(1000);
        CHECK(bt_is_connected(), "conectou pelo toque");
        CHECK(g_nvs["addr"] == "44:00:00:00:00:01", "guarda o endereco");
        CHECK(g_nvs.find("name") == g_nvs.end(), "nao guarda o nome inventado");
        CHECK(!strcmp(bt_test_target(), "OBDII"), "continua procurando OBDII: %s", bt_test_target());
    }

    printf("== outro dongle escolhido na lista vira o alvo ==\n");
    {
        g_nvs.clear();
        boot();
        BluetoothSerial &s = bt_test_serial();
        run(100);
        s.reachable = "55:00:00:00:00:01";
        found("Vgate iCar", "55:00:00:00:00:01");
        bt_connect(0);
        run(1000);
        CHECK(bt_is_connected() && g_nvs["name"] == "Vgate iCar", "guardou o nome escolhido");
        boot();
        CHECK(!strcmp(bt_test_target(), "Vgate iCar"), "proximo boot procura esse nome: %s", bt_test_target());
    }

    printf(g_fail == 0 ? "\nTODOS OS TESTES PASSARAM\n" : "\n%d FALHA(S)\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
