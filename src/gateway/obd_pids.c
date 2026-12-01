#include "obd_pids.h"

#include <stdio.h>

/* Formulas do SAE J1979 (as mesmas da Wikipedia "OBD-II PIDs"). A, B, C, D
 * sao os bytes de dado na ordem. */

const char *obd_pid_name(uint8_t pid)
{
    switch (pid) {
    case 0x01: return "Status dos monitores (MIL, DTCs)";
    case 0x03: return "Status do sistema de combustivel";
    case 0x04: return "Carga calculada";
    case 0x05: return "Temperatura da agua";
    case 0x06: return "Trim curto, banco 1";
    case 0x07: return "Trim longo, banco 1";
    case 0x08: return "Trim curto, banco 2";
    case 0x09: return "Trim longo, banco 2";
    case 0x0A: return "Pressao de combustivel (baixa)";
    case 0x0B: return "Pressao no coletor (MAP)";
    case 0x0C: return "Rotacao";
    case 0x0D: return "Velocidade";
    case 0x0E: return "Avanco de ignicao";
    case 0x0F: return "Temperatura de admissao (IAT)";
    case 0x10: return "Fluxo de ar (MAF)";
    case 0x11: return "Borboleta";
    case 0x13: return "Sondas O2 presentes";
    case 0x14: case 0x15: case 0x16: case 0x17:
    case 0x18: case 0x19: case 0x1A: case 0x1B: return "Sonda O2 banda estreita";
    case 0x1C: return "Norma OBD do veiculo";
    case 0x1F: return "Tempo desde a partida";
    case 0x21: return "Distancia com MIL acesa";
    case 0x22: return "Pressao do rail (relativa ao coletor)";
    case 0x23: return "Pressao do rail (injecao direta)";
    case 0x24: case 0x25: case 0x26: case 0x27:
    case 0x28: case 0x29: case 0x2A: case 0x2B: return "Sonda O2 banda larga (tensao)";
    case 0x2C: return "EGR comandada";
    case 0x2E: return "Purga do canister";
    case 0x2F: return "Nivel de combustivel";
    case 0x30: return "Aquecimentos desde o apagamento";
    case 0x31: return "Distancia desde o apagamento";
    case 0x33: return "Pressao barometrica";
    case 0x34: case 0x35: case 0x36: case 0x37:
    case 0x38: case 0x39: case 0x3A: case 0x3B: return "Sonda O2 banda larga (lambda)";
    case 0x3C: case 0x3D: case 0x3E: case 0x3F: return "Temperatura do catalisador";
    case 0x41: return "Status dos monitores neste ciclo";
    case 0x42: return "Tensao do modulo";
    case 0x43: return "Carga absoluta";
    case 0x44: return "Lambda comandado";
    case 0x45: return "Borboleta relativa";
    case 0x46: return "Temperatura ambiente";
    case 0x47: case 0x48: return "Borboleta absoluta B/C";
    case 0x49: case 0x4A: case 0x4B: return "Pedal do acelerador D/E/F";
    case 0x4C: return "Atuador da borboleta comandado";
    case 0x4D: return "Tempo com MIL acesa";
    case 0x4E: return "Tempo desde o apagamento";
    case 0x51: return "Tipo de combustivel";
    case 0x52: return "Etanol no combustivel";
    case 0x59: return "Pressao do rail (absoluta)";
    case 0x5A: return "Pedal relativo";
    case 0x5C: return "Temperatura do oleo";
    case 0x5D: return "Ponto de injecao";
    case 0x5E: return "Consumo";
    case 0x61: return "Torque pedido pelo motorista";
    case 0x62: return "Torque real";
    case 0x63: return "Torque de referencia";
    case 0x67: return "Sensores de temperatura da agua";
    case 0x68: return "Sensores de temperatura de admissao";
    case 0x70: return "Pressao de turbo (comandada/real)";
    case 0x77: return "Temperatura pos-intercooler";
    case 0x84: return "Temperatura da superficie do coletor";
    case 0x8E: return "Torque de atrito";
    case 0xA4: return "Marcha engatada";
    case 0xA6: return "Hodometro";
    default:   return NULL;
    }
}

static unsigned u16(const uint8_t *d) { return ((unsigned)d[0] << 8) | d[1]; }

bool obd_pid_format(uint8_t pid, const uint8_t *d, uint8_t n, char *out, size_t cap)
{
    out[0] = '\0';
    if (!d || n == 0) return false;
    const unsigned A = d[0];

#define NEED(k) do { if (n < (k)) return false; } while (0)
#define OUT(...) do { snprintf(out, cap, __VA_ARGS__); return true; } while (0)

    switch (pid) {
    case 0x01: NEED(1); OUT("MIL %s, %u DTC(s)", (A & 0x80) ? "acesa" : "apagada", A & 0x7F);
    case 0x04: case 0x11: case 0x2C: case 0x2E: case 0x2F: case 0x45:
    case 0x47: case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x52: case 0x5A:
        OUT("%.1f %%", A * 100.0f / 255.0f);
    case 0x05: case 0x0F: case 0x46: case 0x5C: case 0x84:
        OUT("%d C", (int)A - 40);
    case 0x06: case 0x07: case 0x08: case 0x09:
        OUT("%.1f %%", ((int)A - 128) * 100.0f / 128.0f);
    case 0x0A: OUT("%u kPa", A * 3);
    case 0x0B: case 0x33: OUT("%u kPa", A);
    case 0x0C: NEED(2); OUT("%.0f rpm", u16(d) / 4.0f);
    case 0x0D: OUT("%u km/h", A);
    case 0x0E: OUT("%.1f graus", A / 2.0f - 64.0f);
    case 0x10: NEED(2); OUT("%.2f g/s", u16(d) / 100.0f);
    case 0x14: case 0x15: case 0x16: case 0x17:
    case 0x18: case 0x19: case 0x1A: case 0x1B:
        NEED(2); OUT("%.3f V, trim %.1f %%", A / 200.0f, ((int)d[1] - 128) * 100.0f / 128.0f);
    case 0x1C: OUT("codigo %u", A);
    case 0x1F: NEED(2); OUT("%u s", u16(d));
    case 0x21: case 0x31: NEED(2); OUT("%u km", u16(d));
    case 0x22: NEED(2); OUT("%.1f kPa", u16(d) * 0.079f);
    case 0x23: case 0x59: NEED(2); OUT("%.1f bar", u16(d) * 10 / 100.0f);
    case 0x24: case 0x25: case 0x26: case 0x27:
    case 0x28: case 0x29: case 0x2A: case 0x2B:
        NEED(4); OUT("%.3f lambda, %.2f V", u16(d) * 2.0f / 65536.0f, u16(d + 2) * 8.0f / 65536.0f);
    case 0x30: OUT("%u", A);
    case 0x34: case 0x35: case 0x36: case 0x37:
    case 0x38: case 0x39: case 0x3A: case 0x3B:
        NEED(4); OUT("%.3f lambda, %.2f mA", u16(d) * 2.0f / 65536.0f, u16(d + 2) / 256.0f - 128.0f);
    case 0x3C: case 0x3D: case 0x3E: case 0x3F: NEED(2); OUT("%.1f C", u16(d) / 10.0f - 40.0f);
    case 0x42: NEED(2); OUT("%.3f V", u16(d) / 1000.0f);
    case 0x43: NEED(2); OUT("%.1f %%", u16(d) * 100.0f / 255.0f);
    case 0x44: NEED(2); OUT("%.3f lambda", u16(d) * 2.0f / 65536.0f);
    case 0x4D: case 0x4E: NEED(2); OUT("%u min", u16(d));
    case 0x51: OUT("codigo %u%s", A, A == 1 ? " (gasolina)" : A == 8 ? " (etanol)" : "");
    case 0x5D: NEED(2); OUT("%.2f graus", u16(d) / 128.0f - 210.0f);
    case 0x5E: NEED(2); OUT("%.2f L/h", u16(d) / 20.0f);
    case 0x61: case 0x62: case 0x8E: OUT("%d %%", (int)A - 125);
    case 0x63: NEED(2); OUT("%u Nm", u16(d));
    case 0x67: case 0x68: NEED(3); OUT("sensor 1 %d C, sensor 2 %d C", (int)d[1] - 40, (int)d[2] - 40);
    case 0x70:
        /* A: quais valores existem; B C comandada A, D E real A (1/32 kPa). */
        NEED(5); OUT("comandada %.1f kPa, real %.1f kPa (abs)", u16(d + 1) / 32.0f, u16(d + 3) / 32.0f);
    case 0x77: NEED(3); OUT("banco 1 %d C, banco 2 %d C", (int)d[1] - 40, (int)d[2] - 40);
    case 0xA4: NEED(2); OUT("marcha %u", (unsigned)(d[1] >> 4));
    case 0xA6: NEED(4); OUT("%.1f km", (((unsigned long)d[0] << 24) | ((unsigned long)d[1] << 16) |
                                        ((unsigned long)d[2] << 8) | d[3]) / 10.0f);
    default:
        return false;
    }
#undef NEED
#undef OUT
}
