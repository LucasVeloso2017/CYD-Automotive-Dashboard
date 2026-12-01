#include "obd_frames.h"

#include <ctype.h>
#include <string.h>

static int hexv(char c)
{
    return isdigit((unsigned char)c) ? c - '0' : (toupper((unsigned char)c) - 'A' + 10);
}

static uint8_t hexb(const char *p)
{
    return (uint8_t)((hexv(p[0]) << 4) | hexv(p[1]));
}

static void append(obd_msg_t *m, const char *h, size_t hl)
{
    for (size_t k = 0; k + 1 < hl && m->len < OBD_MSG_MAX; k += 2) {
        if (m->want && m->len >= m->want) break;    /* enchimento depois do fim */
        m->d[m->len++] = hexb(h + k);
    }
    if (m->want && m->len >= m->want) m->done = true;
}

static obd_msg_t *open_msg(obd_msg_t *msgs, uint8_t *n, uint8_t cap, uint32_t id, uint8_t want)
{
    if (*n >= cap) return NULL;
    obd_msg_t *m = &msgs[(*n)++];
    memset(m, 0, sizeof(*m));
    m->id = id;
    m->want = want;
    return m;
}

uint8_t obd_collect(const char *resp, uint8_t id_hex, obd_msg_t *msgs, uint8_t cap)
{
    uint8_t n = 0;
    size_t next_declared = 0;
    obd_msg_t *cur = NULL;               /* multi-frame aberto, no formato ATH0 */

    const char *line = resp;
    while (line && *line) {
        const char *end = line;
        while (*end && *end != '\r' && *end != '\n') end++;

        char buf[100];
        size_t bl = 0;
        for (const char *c = line; c < end && bl < sizeof(buf) - 1; c++)
            if (!isspace((unsigned char)*c) && *c != '>') buf[bl++] = *c;
        buf[bl] = '\0';
        line = *end ? end + 1 : end;

        if (id_hex == 0) {
            /* ---- ATH0 ---- */
            if (bl >= 2 && isxdigit((unsigned char)buf[0]) && buf[1] == ':') {
                if (hexv(buf[0]) == 0) {
                    cur = open_msg(msgs, &n, cap, 0, (uint8_t)(next_declared > OBD_MSG_MAX ? OBD_MSG_MAX : next_declared));
                    next_declared = 0;
                }
                if (cur) {
                    append(cur, buf + 2, bl - 2);
                    if (!cur->want) cur->done = true;    /* sem a linha de tamanho: vale o que veio */
                }
                continue;
            }
            bool all_hex = bl > 0;
            for (size_t i = 0; i < bl; i++) if (!isxdigit((unsigned char)buf[i])) { all_hex = false; break; }
            if (!all_hex) continue;
            if (bl == 3) {                               /* tamanho do multi-frame que vem */
                next_declared = 0;
                for (size_t i = 0; i < 3; i++) next_declared = next_declared * 16 + (size_t)hexv(buf[i]);
                cur = NULL;
                continue;
            }
            if (bl >= 2 && (bl % 2) == 0) {
                obd_msg_t *m = open_msg(msgs, &n, cap, 0, 0);
                if (m) { append(m, buf, bl); m->done = true; }
                cur = NULL;
            }
            continue;
        }

        /* ---- ATH1: id + PCI + dados ---- */
        if (bl < (size_t)id_hex + 2) continue;
        bool all_hex = true;
        for (size_t i = 0; i < bl; i++) if (!isxdigit((unsigned char)buf[i])) { all_hex = false; break; }
        if (!all_hex) continue;

        uint32_t id = 0;
        for (uint8_t i = 0; i < id_hex; i++) id = (id << 4) | (uint32_t)hexv(buf[i]);
        const char *p = buf + id_hex;
        const size_t pl = bl - id_hex;
        const uint8_t pci = hexb(p);

        switch (pci >> 4) {
        case 0x0: {                                       /* single frame */
            obd_msg_t *m = open_msg(msgs, &n, cap, id, (uint8_t)(pci & 0x0F));
            if (m) { append(m, p + 2, pl - 2); m->done = true; }
            break;
        }
        case 0x1: {                                       /* first frame: 12 bits de tamanho */
            if (pl < 4) break;
            size_t want = ((size_t)(pci & 0x0F) << 8) | hexb(p + 2);
            obd_msg_t *m = open_msg(msgs, &n, cap, id, (uint8_t)(want > OBD_MSG_MAX ? OBD_MSG_MAX : want));
            if (m) append(m, p + 4, pl - 4);
            break;
        }
        case 0x2: {                                       /* consecutivo: vai na aberta desse id */
            for (int i = (int)n - 1; i >= 0; i--) {
                if (msgs[i].id == id && !msgs[i].done && msgs[i].want) { append(&msgs[i], p + 2, pl - 2); break; }
            }
            break;
        }
        default:                                          /* flow control e afins */
            break;
        }
    }
    return n;
}

bool obd_parse_vin(const obd_msg_t *m, char out[18])
{
    out[0] = '\0';
    if (!m || m->len < 3 + 17 || m->d[0] != 0x49 || m->d[1] != 0x02) return false;
    /* Os 17 ultimos bytes: em CAN vem "49 02 01 <17>"; ha ECUs que enchem a
     * frente com zeros, entao conta de tras para a frente. */
    const uint8_t *v = &m->d[m->len - 17];
    for (int i = 0; i < 17; i++) {
        if (v[i] < 0x20 || v[i] > 0x7E) { out[0] = '\0'; return false; }
        out[i] = (char)v[i];
    }
    out[17] = '\0';
    return true;
}
