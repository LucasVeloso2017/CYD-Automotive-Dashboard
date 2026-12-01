#include "obd_recon.h"

#include "elm327_link.h"
#include "obd_frames.h"
#include "obd_pids.h"
#include "recon_store.h"

#include <Arduino.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Uma resposta de broadcast raramente passa de 3 centrais (motor, cambio,
 * ABS em alguns carros); 8 da folga. */
#define RECON_MAX_ECUS     8
#define RECON_MAX_MSGS     8
#define RECON_TIMEOUT_MS   1500

static volatile bool    _active = false;
static volatile bool    _requested = false;
static volatile uint8_t _done = 0, _total = 0;

/* Estaticos, e nao na pilha: a task do gateway tem 4 kB. */
static obd_msg_t _msgs[RECON_MAX_MSGS];
static struct {
    uint32_t id;
    uint8_t  bm[8][4];               /* bitmaps 0x00, 0x20, ... 0xE0 */
} _ecus[RECON_MAX_ECUS];
static uint8_t _n_ecus = 0;
static char    _line[3 * 0xE0 + 32];   /* a linha "ecu;" com todas as PIDs de uma central */

static void emit(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(_line, sizeof(_line), fmt, ap);
    va_end(ap);
    Serial.printf("[RECON] %s\n", _line);
    recon_store_write(_line);
}

static void hex_of(const uint8_t *d, uint8_t n, char *out, size_t cap)
{
    size_t k = 0;
    for (uint8_t i = 0; i < n && k + 3 < cap; i++) k += (size_t)snprintf(out + k, cap - k, "%02X", d[i]);
    out[k] = '\0';
}

static uint8_t ask(const char *cmd, uint8_t id_hex)
{
    if (!elm327_xfer(cmd, RECON_TIMEOUT_MS) || elm327_response_error()) return 0;
    return obd_collect(elm327_response(), id_hex, _msgs, RECON_MAX_MSGS);
}

static int ecu_index(uint32_t id)
{
    for (uint8_t i = 0; i < _n_ecus; i++) if (_ecus[i].id == id) return i;
    if (_n_ecus >= RECON_MAX_ECUS) return -1;
    memset(&_ecus[_n_ecus], 0, sizeof(_ecus[0]));
    _ecus[_n_ecus].id = id;
    return _n_ecus++;
}

static bool ecu_supports(uint8_t e, uint8_t pid)
{
    if (pid == 0) return false;
    const uint8_t block = (uint8_t)((pid - 1) / 0x20), off = (uint8_t)((pid - 1) % 0x20);
    if (block >= 8) return false;
    return (_ecus[e].bm[block][off / 8] >> (7 - off % 8)) & 1;
}

bool obd_recon_should_run(const char *vin)
{
    if (_requested) return true;
    return !recon_store_has(vin && *vin ? vin : "SEM_VIN");
}

void obd_recon_request(void) { _requested = true; }
bool obd_recon_pending(void) { return _requested; }
bool obd_recon_active(void)  { return _active; }

void obd_recon_progress(uint8_t *done, uint8_t *total)
{
    if (done) *done = _done;
    if (total) *total = _total;
}

void obd_recon_run(const char *vin, char protocol, const char *profile)
{
    _requested = false;
    _active = true;
    _done = _total = 0;
    _n_ecus = 0;
    const unsigned long t0 = millis();
    const char *key = (vin && *vin) ? vin : "SEM_VIN";

    const bool can = protocol >= '6' && protocol <= '9';
    const uint8_t id_hex = !can ? 0 : (protocol == '7' || protocol == '9') ? 8 : 3;

    recon_store_open(key);
    emit("vin;%s", key);
    emit("perfil;%s", profile ? profile : "");
    emit("protocolo;%c", protocol ? protocol : '?');

    /* Broadcast com cabecalhos: cada resposta diz de quem veio. Timeout fixo e
     * folgado, porque o cambio e outras centrais respondem depois do motor. */
    if (can) {
        elm327_xfer("ATH1\r", 800);
        if (id_hex == 3) elm327_xfer("ATSH7DF\r", 800);
    }
    /* Timeout fixo (ATAT0): o adaptativo aprende o tempo das respostas rapidas
     * e corta as mais lentas — no up! TSI ficaram 10 PIDs suportadas "sem
     * resposta" assim, e responderam depois no polling. */
    elm327_xfer("ATAT0\r", 800);
    elm327_xfer("ATST64\r", 800);            /* 0x64 x 4 ms = 400 ms */

    /* ---- modo 09: VIN, calibracao, nome das centrais ---- */
    static const uint8_t M09[] = { 0x00, 0x02, 0x04, 0x0A };
    for (uint8_t i = 0; i < sizeof(M09); i++) {
        char cmd[8];
        snprintf(cmd, sizeof(cmd), "09%02X\r", M09[i]);
        const uint8_t n = ask(cmd, id_hex);
        for (uint8_t k = 0; k < n; k++) {
            const obd_msg_t *m = &_msgs[k];
            if (m->len < 2 || m->d[0] != 0x49 || m->d[1] != M09[i]) continue;
            char hex[2 * OBD_MSG_MAX + 1], ascii[OBD_MSG_MAX + 1];
            hex_of(m->d + 2, (uint8_t)(m->len - 2), hex, sizeof(hex));
            uint8_t a = 0;
            for (uint8_t j = 2; j < m->len; j++)
                if (m->d[j] >= 0x20 && m->d[j] <= 0x7E) ascii[a++] = (char)m->d[j];
            ascii[a] = '\0';
            emit("m09;%02X;%03lX;%s;%s", M09[i], (unsigned long)m->id, hex, M09[i] == 0x00 ? "" : ascii);
        }
    }

    /* ---- modo 01: bitmaps de suporte, por central ---- */
    for (uint8_t block = 0; block < 8; block++) {
        const uint8_t base = (uint8_t)(block * 0x20);
        char cmd[8];
        snprintf(cmd, sizeof(cmd), "01%02X\r", base);
        const uint8_t n = ask(cmd, id_hex);
        bool more = false;
        for (uint8_t k = 0; k < n; k++) {
            const obd_msg_t *m = &_msgs[k];
            if (m->len < 6 || m->d[0] != 0x41 || m->d[1] != base) continue;
            const int e = ecu_index(m->id);
            if (e < 0) continue;
            memcpy(_ecus[e].bm[block], m->d + 2, 4);
            if (m->d[5] & 0x01) more = true;      /* bit D0: ha bloco seguinte */
        }
        if (!more) break;
    }

    /* Uniao das PIDs de todas as centrais, sem as de bitmap. */
    static uint8_t todo[0xE0];
    uint8_t n_todo = 0;
    for (unsigned pid = 1; pid < 0x100 && n_todo < sizeof(todo); pid++) {
        if ((pid % 0x20) == 0) continue;
        for (uint8_t e = 0; e < _n_ecus; e++) {
            if (ecu_supports(e, (uint8_t)pid)) { todo[n_todo++] = (uint8_t)pid; break; }
        }
    }
    for (uint8_t e = 0; e < _n_ecus; e++) {
        static char list[3 * 0xE0 + 1];
        size_t k = 0;
        for (uint8_t i = 0; i < n_todo; i++)
            if (ecu_supports(e, todo[i])) k += (size_t)snprintf(list + k, sizeof(list) - k, "%s%02X", k ? " " : "", todo[i]);
        list[k] = '\0';
        emit("ecu;%03lX;%s", (unsigned long)_ecus[e].id, list);
    }
    _total = n_todo;

    /* ---- cada PID, uma vez ---- */
    for (uint8_t i = 0; i < n_todo; i++) {
        const uint8_t pid = todo[i];
        char cmd[8];
        snprintf(cmd, sizeof(cmd), "01%02X\r", pid);
        uint8_t n = ask(cmd, id_hex);
        if (n == 0) n = ask(cmd, id_hex);         /* uma segunda chance: central ocupada */
        bool any = false;
        for (uint8_t k = 0; k < n; k++) {
            const obd_msg_t *m = &_msgs[k];
            if (m->len < 2 || m->d[0] != 0x41 || m->d[1] != pid) continue;
            char hex[2 * OBD_MSG_MAX + 1], val[64];
            hex_of(m->d + 2, (uint8_t)(m->len - 2), hex, sizeof(hex));
            obd_pid_format(pid, m->d + 2, (uint8_t)(m->len - 2), val, sizeof(val));
            const char *name = obd_pid_name(pid);
            emit("pid;%02X;%03lX;%s;%s;%s", pid, (unsigned long)m->id, hex, name ? name : "", val);
            any = true;
        }
        if (!any) emit("pid;%02X;;;%s;sem resposta", pid, obd_pid_name(pid) ? obd_pid_name(pid) : "");
        _done = (uint8_t)(i + 1);
    }

    /* Volta ao estado do polling; o cabecalho fica com o gateway. */
    if (can) elm327_xfer("ATH0\r", 800);
    elm327_xfer("ATST32\r", 800);
    elm327_xfer("ATAT1\r", 800);

    emit("fim;%u;%lu", (unsigned)n_todo, (unsigned long)(millis() - t0));
    recon_store_close();
    _active = false;
}
