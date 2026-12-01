#include "bt_gateway.h"
#include "bt_match.h"
#include "elm327_gateway.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <BluetoothSerial.h>
#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <string.h>

extern "C" {
    bt_device_state_t bt_state = {};
}

static BluetoothSerial SerialBT;
static bool _initialized = false;
static bool _scanning = false;
static bool _connecting = false;
static int8_t _pending_connect = -1;
static TaskHandle_t _connect_task = NULL;
static unsigned long _scan_started_at = 0;

#define BT_SCAN_TIMEOUT_MS  12800

/* Busca ativa (bt_autoconnect_start): enquanto nao houver conexao, alterna
 *
 *   conectar direto no ultimo endereco -> busca de 12,8 s pelo nome -> de novo...
 *
 * sem prazo para acabar. O CYD liga junto com o carro, e o dongle pode ganhar
 * energia depois; a conexao tambem pode cair com o carro andando.
 *
 * O callback da busca roda na task do Bluetooth: ele so marca o indice achado, e
 * quem conecta e o bt_loop, no loop do Arduino, pelo mesmo caminho do toque na
 * lista. */
#define BT_AUTO_RETRY_MS  1000     /* folga entre tentativas, para o radio assentar */

static bool             _auto_on = false;
static volatile int8_t  _auto_found = -1;
static bool             _auto_direct_next = false;
static unsigned long    _auto_next_ms = 0;

/* Na NVS: o nome procurado e o ultimo endereco. Conectar direto no endereco nao
 * depende de busca (que leva de 1 a 5 s para achar o dongle) e o nome vale para
 * qualquer dongle novo com o mesmo nome. Sem nada salvo, procura BT_DEFAULT_TARGET;
 * conectar pela lista em outro dispositivo faz dele o novo alvo. */
#define BT_NVS_NS    "bt"
#define BT_NVS_ADDR  "addr"
#define BT_NVS_NAME  "name"

static char _target[BT_DEVICE_NAME_LEN] = BT_DEFAULT_TARGET;
static char _last_addr[BT_ADDR_LEN] = "";

static void load_saved(void)
{
    Preferences p;
    if (!p.begin(BT_NVS_NS, true)) return;
    String a = p.getString(BT_NVS_ADDR, ""), n = p.getString(BT_NVS_NAME, "");
    p.end();
    if (a.length() == BT_ADDR_LEN - 1) strncpy(_last_addr, a.c_str(), BT_ADDR_LEN - 1);
    if (bt_name_is_real(n.c_str())) {
        strncpy(_target, n.c_str(), BT_DEVICE_NAME_LEN - 1);
        _target[BT_DEVICE_NAME_LEN - 1] = '\0';
    }
}

static void save_last(const bt_scan_result_t *r)
{
    strncpy(_last_addr, r->addr, BT_ADDR_LEN - 1);
    _last_addr[BT_ADDR_LEN - 1] = '\0';
    const bool real = bt_name_is_real(r->name);
    if (real) {
        strncpy(_target, r->name, BT_DEVICE_NAME_LEN - 1);
        _target[BT_DEVICE_NAME_LEN - 1] = '\0';
    }

    Preferences p;
    if (!p.begin(BT_NVS_NS, false)) return;
    if (p.getString(BT_NVS_ADDR, "") != r->addr) p.putString(BT_NVS_ADDR, r->addr);
    if (real && p.getString(BT_NVS_NAME, "") != r->name) p.putString(BT_NVS_NAME, r->name);
    p.end();
}

/* Indice do endereco na lista, ou -1. */
static int find_in_list(const char *addr)
{
    for (uint8_t i = 0; i < bt_state.count; i++)
        if (strncmp(bt_state.results[i].addr, addr, BT_ADDR_LEN) == 0) return i;
    return -1;
}

/* Lugar para um dispositivo na lista, ou -1. Cheia, `force` toma o ultimo lugar:
 * num estacionamento cheio de Bluetooth o dongle procurado nao pode ficar de fora. */
static int list_slot(const char *addr, bool force)
{
    int idx = find_in_list(addr);
    if (idx >= 0) return idx;
    if (bt_state.count < BT_MAX_SCAN_RESULTS) return bt_state.count;
    return force ? BT_MAX_SCAN_RESULTS - 1 : -1;
}

/* A tela le a lista no outro nucleo e so redesenha quando a contagem muda: o item
 * novo so entra depois de preenchido, senao uma linha em branco ficaria la. */
static void list_commit(int idx)
{
    if (idx >= bt_state.count) bt_state.count = (uint8_t)(idx + 1);
}

static void perform_connect(uint8_t scan_index);

static void connect_task(void *param)
{
    uint8_t idx = (uint8_t)(uintptr_t)param;
    perform_connect(idx);
    Serial.printf("[BT] pilha da conexao: sobra minima %u B de 4096\n",
                  (unsigned)uxTaskGetStackHighWaterMark(NULL));
    _connect_task = NULL;
    vTaskDelete(NULL);
}

static void bt_scan_callback(BTAdvertisedDevice *dev)
{
    if (!dev) return;

    String addr = dev->getAddress().toString();
    std::string devName = dev->getName();
    const bool named = devName.length() > 0;
    const bool target = named && bt_name_matches(devName.c_str(), _target);

    const bool known = find_in_list(addr.c_str()) >= 0;
    const int idx = list_slot(addr.c_str(), target);
    if (idx < 0) return;

    bt_scan_result_t *r = &bt_state.results[idx];
    if (named) {
        strncpy(r->name, devName.c_str(), BT_DEVICE_NAME_LEN - 1);
        r->name[BT_DEVICE_NAME_LEN - 1] = '\0';
    } else if (!known) {
        snprintf(r->name, BT_DEVICE_NAME_LEN, "Device %d", idx + 1);
    }
    strncpy(r->addr, addr.c_str(), BT_ADDR_LEN - 1);
    r->addr[BT_ADDR_LEN - 1] = '\0';
    r->rssi = dev->getRSSI();
    list_commit(idx);
    Serial.printf("[BT] Found: %s (%s) %ddBm\n", r->name, r->addr, r->rssi);

    if (_auto_on && target && _auto_found < 0) {
        _auto_found = (int8_t)idx;
        Serial.printf("[BT] Achei %s na busca ativa\n", r->name);
    }
}

/* So pelo endereco. O SerialBT.connect(nome) nao serve aqui: quando ele falha, o
 * nome fica guardado na biblioteca e todo discoverAsync seguinte e recusado, ate
 * o proximo connect por endereco. Depois de uma falha assim a busca nunca mais
 * voltava, e alem disso ele segura a task por ate 32 s. */
static bool connect_to_device(const bt_scan_result_t *r)
{
    uint8_t addr[6];
    if (sscanf(r->addr, "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx",
               &addr[0], &addr[1], &addr[2], &addr[3], &addr[4], &addr[5]) != 6) {
        Serial.println("[BT] Invalid address format");
        return false;
    }
    return SerialBT.connect(addr);
}

static void perform_connect(uint8_t scan_index)
{
    if (scan_index >= bt_state.count) {
        _connecting = false;
        bt_state.connecting = false;
        return;
    }

    _connecting = true;
    bt_state.connecting = true;

    bt_stop_scan();
    delay(300);

    if (bt_state.connected) {
        SerialBT.disconnect();
        bt_state.connected = false;
        bt_state.connected_index = -1;
        bt_state.connected_name[0] = '\0';
        bt_state.connected_addr[0] = '\0';
        delay(200);
    }

    bt_scan_result_t *r = &bt_state.results[scan_index];
    Serial.printf("[BT] Connecting to %s (%s)\n", r->name, r->addr);

    if (connect_to_device(r)) {
        bt_state.connected = true;
        bt_state.connected_index = (int8_t)scan_index;
        strncpy(bt_state.connected_name, r->name, BT_DEVICE_NAME_LEN - 1);
        bt_state.connected_name[BT_DEVICE_NAME_LEN - 1] = '\0';
        strncpy(bt_state.connected_addr, r->addr, BT_ADDR_LEN - 1);
        bt_state.connected_addr[BT_ADDR_LEN - 1] = '\0';
        Serial.printf("[BT] Connected to %s\n", r->name);
        save_last(r);
        /* O link SPP aberto aloca filas e buffers proprios: este e o pior
         * momento de heap do firmware, e e nele que o portal web tenta subir. */
        Serial.printf("[HEAP] %-22s livre %6u  maior bloco %6u\n", "com SPP conectado",
                      (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                      (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        elm327_init_session();
    } else {
        bt_state.connected = false;
        bt_state.connected_index = -1;
        Serial.println("[BT] Connection failed");
    }

    _auto_next_ms = millis() + BT_AUTO_RETRY_MS;
    _connecting = false;
    bt_state.connecting = false;
}

void bt_init(void)
{
    if (_initialized) return;

    /* O terceiro argumento e disableBLE. Com ele o core sobe o controlador em
     * ESP_BT_MODE_CLASSIC_BT e chama btMemRelease(BT_MODE_BLE), devolvendo ao
     * heap a memoria que o modo dual reservava para o BLE. Este projeto so usa
     * SPP Classic (os dongles ELM327 baratos sao Classic), entao essa memoria
     * nunca seria usada — e ela faz falta na hora de subir o WiFi do portal,
     * que divide o mesmo heap. */
    if (!SerialBT.begin("CarDash", true, true)) {
        Serial.println("[BT] Init failed");
        return;
    }

    SerialBT.setPin("1234", 4);
    _initialized = true;
    Serial.println("[BT] Ready (Classic SPP master)");
}

/* Nao limpa a lista: a busca volta a cada ciclo, e o indice de um item nao pode
 * mudar com a pessoa prestes a tocar nele. */
void bt_start_scan(void)
{
    if (!_initialized || _connecting || bt_state.connected) return;
    if (_scanning || bt_state.scanning) return;

    bt_state.scanning = true;
    _scanning = true;

    Serial.printf("[BT] Scanning, procurando %s...\n", _target);
    _scan_started_at = millis();
    if (!SerialBT.discoverAsync(bt_scan_callback, BT_SCAN_TIMEOUT_MS)) {
        Serial.println("[BT] Scan start failed");
        _scanning = false;
        bt_state.scanning = false;
    }
}

void bt_stop_scan(void)
{
    if (_scanning || bt_state.scanning) {
        SerialBT.discoverAsyncStop();
        _scanning = false;
        bt_state.scanning = false;
        Serial.printf("[BT] Scan done, %d device(s)\n", bt_state.count);
    }
}

void bt_connect(uint8_t scan_index)
{
    if (scan_index >= bt_state.count || _connecting || _connect_task) return;
    if (bt_state.connected &&
        strncmp(bt_state.connected_addr, bt_state.results[scan_index].addr, BT_ADDR_LEN) == 0) {
        return;
    }
    _pending_connect = (int8_t)scan_index;
    bt_state.connecting = true;
}

void bt_disconnect(void)
{
    if (bt_state.connected) {
        SerialBT.disconnect();
    }
    elm327_reset_session();
    bt_state.connected = false;
    bt_state.connected_index = -1;
    bt_state.connected_name[0] = '\0';
    bt_state.connected_addr[0] = '\0';
}

void bt_autoconnect_start(void)
{
    if (!_initialized || _auto_on) return;
    load_saved();
    _auto_on = true;
    _auto_found = -1;
    _auto_direct_next = _last_addr[0] != '\0';
    _auto_next_ms = millis();
    Serial.printf("[BT] Busca ativa por %s%s%s\n", _target, _auto_direct_next ? ", ultimo endereco " : "", _last_addr);
}

/* Uma passada da busca ativa, no loop do Arduino. */
static void auto_step(void)
{
    if (!_auto_on || bt_state.connected || _connecting || _connect_task || _pending_connect >= 0) return;

    if (_auto_found >= 0) {
        const int8_t idx = _auto_found;
        _auto_found = -1;
        _auto_direct_next = true;       /* se falhar, a proxima tentativa nao espera outra busca */
        bt_connect((uint8_t)idx);       /* para a busca e conecta, como um toque na lista */
        return;
    }
    if (_scanning || (long)(millis() - _auto_next_ms) < 0) return;

    if (_auto_direct_next && _last_addr[0]) {
        _auto_direct_next = false;
        const bool known = find_in_list(_last_addr) >= 0;
        const int idx = list_slot(_last_addr, true);
        bt_scan_result_t *r = &bt_state.results[idx];
        /* Lugar tomado de outro: o nome dele iria para a NVS ao conectar. */
        if (!known || !bt_name_is_real(r->name)) {
            strncpy(r->name, _target, BT_DEVICE_NAME_LEN - 1);
            r->name[BT_DEVICE_NAME_LEN - 1] = '\0';
        }
        strncpy(r->addr, _last_addr, BT_ADDR_LEN - 1);
        r->addr[BT_ADDR_LEN - 1] = '\0';
        list_commit(idx);
        bt_connect((uint8_t)idx);
        return;
    }

    _auto_direct_next = true;
    _auto_next_ms = millis() + BT_AUTO_RETRY_MS;   /* vale se a busca nem comecar */
    bt_start_scan();
}

bool bt_is_connected(void) { return bt_state.connected; }
bool bt_is_scanning(void) { return bt_state.scanning; }
bool bt_is_connecting(void) { return bt_state.connecting; }

int bt_serial_available(void)
{
    return SerialBT.available();
}

int bt_serial_read(void)
{
    return SerialBT.read();
}

void bt_serial_print(const char *data)
{
    if (data) SerialBT.print(data);
}

void bt_loop(void)
{
    if (!_initialized) return;

    if (_scanning && (millis() - _scan_started_at >= BT_SCAN_TIMEOUT_MS)) {
        bt_stop_scan();
        _auto_next_ms = millis() + BT_AUTO_RETRY_MS;
    }

    if (bt_state.connected && !SerialBT.connected()) {
        Serial.println("[BT] Connection lost");
        elm327_reset_session();
        bt_state.connected = false;
        bt_state.connected_index = -1;
        bt_state.connected_name[0] = '\0';
        bt_state.connected_addr[0] = '\0';
        /* Primeiro o endereco. Depois de uma conexao que deu certo, a biblioteca
         * recusa discoverAsync ate um connect por endereco terminar em falha. */
        _auto_direct_next = true;
        _auto_next_ms = millis() + BT_AUTO_RETRY_MS;
    } else if (!bt_state.connected && !_connecting && SerialBT.connected()) {
        bt_state.connected = true;
        elm327_init_session();
    }

    elm327_loop();

    auto_step();

    if (_pending_connect >= 0 && !_connecting && _connect_task == NULL) {
        uint8_t idx = (uint8_t)_pending_connect;
        _pending_connect = -1;
        /* 4 kB: a task so espera o SerialBT.connect() e imprime; com o portal no ar
         * os 8 kB de antes nem sempre existiam livres na hora de conectar. */
        if (xTaskCreate(connect_task, "bt_conn", 4096, (void *)(uintptr_t)idx, 1, &_connect_task) != pdPASS) {
            bt_state.connecting = false;
            Serial.println("[BT] Failed to start connect task");
        }
    }
}

#ifdef BT_HOST_TEST
BluetoothSerial &bt_test_serial(void) { return SerialBT; }
const char *bt_test_target(void) { return _target; }

/* preview/test_bt.cpp: comeca de novo, como um boot. A NVS fica. */
void bt_test_reboot(void)
{
    bt_state = {};
    _initialized = _scanning = _connecting = _auto_on = _auto_direct_next = false;
    _pending_connect = -1;
    _connect_task = NULL;
    _auto_found = -1;
    _auto_next_ms = 0;
    strncpy(_target, BT_DEFAULT_TARGET, BT_DEVICE_NAME_LEN);
    _last_addr[0] = '\0';
}
#endif
