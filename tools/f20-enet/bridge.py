#!/usr/bin/env python3
"""Leitor do BMW F20 pelo cabo ENET: bridge HSFZ + pagina web.

    python3 tools/f20-enet/bridge.py          # abre http://127.0.0.1:8020

O navegador nao abre TCP/UDP, entao este processo fala com o gateway (ZGW) e
serve a pagina. So precisa de Python 3.8+.

O que o ENET entrega: diagnostico por pergunta e resposta. O gateway nao repassa
o trafego do barramento CAN (0 frames em 10 s de escuta, medido em 2026-11-04).

So leitura: Hsfz.request() recusa tudo fora de READ_ONLY. Nao ha rota que envie
bytes arbitrarios ao carro.
"""

import argparse
import json
import re
import select
import socket
import struct
import subprocess
import threading
import time
import webbrowser
from collections import deque
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

HERE = Path(__file__).resolve().parent
TESTER = 0xF4
HSFZ_DIAG_PORT = 6801
HSFZ_IDENT_PORT = 6811
CTL_DIAG, CTL_ACK, CTL_IDENT, CTL_BAD_TARGET = 0x0001, 0x0002, 0x0011, 0x0043

# Abaixo disso a varredura para: com o motor parado ela so consome bateria.
MIN_BATTERY_V = 11.8
# 0xDF-0xEC sao apelidos (respondem com a origem de outra central) e 0xF0 nega tudo.
ECU_SCAN = range(0x01, 0xDF)
IDENT_RANGE = (0xF100, 0xF1FF)
MULTI_PID_MAX = 6  # a DME responde ate 6 PIDs num pedido (docs/pids-f20.md)

# Nomes habituais da serie F. So 0x12 e 0x18 foram confirmados no carro (modo 09);
# os outros a pagina mostra como provaveis.
ECU_NAMES = {
    0x01: "ACSM (airbag)", 0x10: "ZGW (gateway)", 0x12: "DME (motor)",
    0x17: "EKPS (bomba de combustível)", 0x18: "EGS (câmbio)", 0x1C: "ICM (dinâmica)",
    0x29: "DSC (freios)", 0x30: "EPS (direção)", 0x40: "FEM/BDC (carroceria)",
    0x56: "FZD (teto)", 0x60: "KOMBI (painel)", 0x63: "HU (multimídia)",
    0x72: "REM/FRM (carroceria)", 0x78: "IHKA (ar-condicionado)",
}
DID_NAMES = {
    0xF101: "SVK (versões de software)", 0xF150: "Índice SGBD",
    0xF186: "Sessão de diagnóstico ativa", 0xF18A: "Fornecedor",
    0xF18B: "Data de fabricação", 0xF18C: "Número de série", 0xF190: "VIN",
}
NRC_NAMES = {
    0x11: "serviço não suportado", 0x12: "sub-função não suportada",
    0x13: "formato inválido", 0x22: "condições não atendidas",
    0x31: "fora da faixa", 0x33: "acesso negado", 0x7E: "não disponível nesta sessão",
    0x7F: "não disponível nesta sessão",
}
M09_NAMES = {
    0x02: "VIN", 0x04: "Calibração", 0x06: "CVN", 0x08: "Contadores de desempenho",
    0x0A: "Nome da central", 0x0B: "Contadores de desempenho",
}
PID_NAMES = {
    0x01: "Status dos monitores (MIL, DTCs)", 0x03: "Status do sistema de combustível",
    0x04: "Carga calculada", 0x05: "Temperatura da água", 0x06: "Trim curto, banco 1",
    0x07: "Trim longo, banco 1", 0x08: "Trim curto, banco 2", 0x09: "Trim longo, banco 2",
    0x0A: "Pressão de combustível (baixa)", 0x0B: "Pressão no coletor (MAP)",
    0x0C: "Rotação", 0x0D: "Velocidade", 0x0E: "Avanço de ignição",
    0x0F: "Temperatura de admissão (IAT)", 0x10: "Fluxo de ar (MAF)", 0x11: "Borboleta",
    0x13: "Sondas O2 presentes", 0x1C: "Norma OBD do veículo", 0x1F: "Tempo desde a partida",
    0x21: "Distância com MIL acesa", 0x22: "Pressão do rail (relativa ao coletor)",
    0x23: "Pressão do rail (injeção direta)", 0x2C: "EGR comandada",
    0x2E: "Purga do cânister", 0x2F: "Nível de combustível",
    0x30: "Aquecimentos desde o apagamento", 0x31: "Distância desde o apagamento",
    0x33: "Pressão barométrica", 0x41: "Status dos monitores neste ciclo",
    0x42: "Tensão do módulo", 0x43: "Carga absoluta", 0x44: "Lambda comandado",
    0x45: "Borboleta relativa", 0x46: "Temperatura ambiente", 0x47: "Borboleta absoluta B",
    0x48: "Borboleta absoluta C", 0x49: "Pedal do acelerador D", 0x4A: "Pedal do acelerador E",
    0x4B: "Pedal do acelerador F", 0x4C: "Atuador da borboleta comandado",
    0x4D: "Tempo com MIL acesa", 0x4E: "Tempo desde o apagamento",
    0x51: "Tipo de combustível", 0x52: "Etanol no combustível",
    0x59: "Pressão do rail (absoluta)", 0x5A: "Pedal relativo", 0x5C: "Temperatura do óleo",
    0x5D: "Ponto de injeção", 0x5E: "Consumo", 0x61: "Torque pedido pelo motorista",
    0x62: "Torque real", 0x63: "Torque de referência", 0x67: "Sensores de temperatura da água",
    0x68: "Sensores de temperatura de admissão", 0x70: "Pressão de turbo (comandada/real)",
    0x77: "Temperatura pós-intercooler", 0x84: "Temperatura da superfície do coletor",
    0x8E: "Torque de atrito", 0xA4: "Marcha engatada", 0xA6: "Hodômetro",
}
PID_NAMES.update({
    0x55: "Trim secundário curto, banco 1", 0x56: "Trim secundário longo, banco 1",
    0x57: "Trim secundário curto, banco 2", 0x58: "Trim secundário longo, banco 2",
})
for _p in range(0x14, 0x1C):
    PID_NAMES[_p] = f"Sonda O2 banda estreita {_p - 0x13}"
for _p in range(0x24, 0x2C):
    PID_NAMES[_p] = f"Sonda O2 banda larga {_p - 0x23} (tensão)"
for _p in range(0x34, 0x3C):
    PID_NAMES[_p] = f"Sonda O2 banda larga {_p - 0x33} (lambda)"
for _p in range(0x3C, 0x40):
    PID_NAMES[_p] = f"Temperatura do catalisador {_p - 0x3B}"

# Tamanho da resposta de cada PID (J1979), para separar respostas multi-PID.
PID_LEN = {
    0x01: 4, 0x03: 2, 0x0C: 2, 0x10: 2, 0x1F: 2, 0x21: 2, 0x22: 2, 0x23: 2, 0x31: 2, 0x32: 2,
    0x41: 4, 0x42: 2, 0x43: 2, 0x44: 2, 0x4D: 2, 0x4E: 2, 0x4F: 4, 0x50: 4, 0x53: 2, 0x54: 2,
    0x59: 2, 0x5D: 2, 0x5E: 2,
}  # 0x55-0x58 ficam de fora: 1 ou 2 bytes conforme o carro (1 na DME do F20), vao um a um
for _p in range(0x14, 0x1C):
    PID_LEN[_p] = 2
for _p in list(range(0x24, 0x2C)) + list(range(0x34, 0x3C)):
    PID_LEN[_p] = 4
for _p in range(0x3C, 0x40):
    PID_LEN[_p] = 2
for _p in (0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0D, 0x0E, 0x0F, 0x11, 0x12, 0x13,
           0x1C, 0x1D, 0x1E, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x33, 0x45, 0x46, 0x47, 0x48, 0x49,
           0x4A, 0x4B, 0x4C, 0x51, 0x52, 0x5A, 0x5B, 0x5C, 0x5F):
    PID_LEN[_p] = 1


def format_pid(pid, d):
    """Mesmas formulas de src/gateway/obd_pids.c. None se nao houver formula."""
    if not d:
        return None
    a = d[0]
    u16 = (d[0] << 8 | d[1]) if len(d) >= 2 else None
    if pid == 0x01:
        return f"MIL {'acesa' if a & 0x80 else 'apagada'}, {a & 0x7F} DTC(s)"
    if pid in (0x04, 0x11, 0x2C, 0x2E, 0x2F, 0x45, 0x47, 0x48, 0x49, 0x4A, 0x4B, 0x4C, 0x52, 0x5A):
        return f"{a * 100 / 255:.1f} %"
    if pid in (0x05, 0x0F, 0x46, 0x5C, 0x84):
        return f"{a - 40} °C"
    if 0x06 <= pid <= 0x09 or 0x55 <= pid <= 0x58:
        return f"{(a - 128) * 100 / 128:.1f} %"
    if pid == 0x0A:
        return f"{a * 3} kPa"
    if pid in (0x0B, 0x33):
        return f"{a} kPa"
    if pid == 0x0D:
        return f"{a} km/h"
    if pid == 0x0E:
        return f"{a / 2 - 64:.1f}°"
    if pid == 0x1C:
        return f"código {a}"
    if pid == 0x30:
        return str(a)
    if pid == 0x51:
        return f"código {a}" + {1: " (gasolina)", 8: " (etanol)"}.get(a, "")
    if pid in (0x61, 0x62, 0x8E):
        return f"{a - 125} %"
    if u16 is None:
        return None
    if pid == 0x0C:
        return f"{u16 / 4:.0f} rpm"
    if pid == 0x10:
        return f"{u16 / 100:.2f} g/s"
    if 0x14 <= pid <= 0x1B:
        return f"{a / 200:.3f} V, trim {(d[1] - 128) * 100 / 128:.1f} %"
    if pid == 0x1F:
        return f"{u16} s"
    if pid in (0x21, 0x31):
        return f"{u16} km"
    if pid == 0x22:
        return f"{u16 * 0.079:.1f} kPa"
    if pid in (0x23, 0x59):
        return f"{u16 / 10:.1f} bar"
    if 0x24 <= pid <= 0x2B and len(d) >= 4:
        return f"λ {u16 * 2 / 65536:.3f}, {(d[2] << 8 | d[3]) * 8 / 65536:.2f} V"
    if 0x34 <= pid <= 0x3B and len(d) >= 4:
        return f"λ {u16 * 2 / 65536:.3f}, {(d[2] << 8 | d[3]) / 256 - 128:.2f} mA"
    if 0x3C <= pid <= 0x3F:
        return f"{u16 / 10 - 40:.1f} °C"
    if pid == 0x42:
        return f"{u16 / 1000:.3f} V"
    if pid == 0x43:
        return f"{u16 * 100 / 255:.1f} %"
    if pid == 0x44:
        return f"λ {u16 * 2 / 65536:.3f}"
    if pid in (0x4D, 0x4E):
        return f"{u16} min"
    if pid == 0x5D:
        return f"{u16 / 128 - 210:.2f}°"
    if pid == 0x5E:
        return f"{u16 / 20:.2f} L/h"
    if pid == 0x63:
        return f"{u16} Nm"
    if pid in (0x67, 0x68) and len(d) >= 3:
        return f"sensor 1 {d[1] - 40} °C, sensor 2 {d[2] - 40} °C"
    if pid == 0x70 and len(d) >= 5:
        return f"comandada {u16 / 32:.1f} kPa, real {(d[3] << 8 | d[4]) / 32:.1f} kPa"
    if pid == 0x77 and len(d) >= 3:
        return f"banco 1 {d[1] - 40} °C, banco 2 {d[2] - 40} °C"
    if pid == 0xA4:
        return f"marcha {d[1] >> 4}"
    if pid == 0xA6 and len(d) >= 4:
        return f"{int.from_bytes(d[:4], 'big') / 10:.1f} km"
    return None


def _u16(d):
    return d[0] << 8 | d[1]


def _pct(d):
    return d[0] * 100 / 255


def _temp(d):
    return d[0] - 40


def _lambda(d):
    return _u16(d) * 2 / 65536


def _byte(d):
    return d[0]


# PID -> (minimo, maximo, unidade, casas, leitura, origem do arco). As escalas sao
# para leitura de um F20, mais estreitas que as do J1979 quando o extremo da norma
# nao acontece no carro (agua ate 215 C, por exemplo). Sem entrada aqui (contadores,
# codigos) a pagina mostra um numero, sem mostrador.
GAUGES = {}
for _p in (0x04, 0x11, 0x2C, 0x2E, 0x2F, 0x45, 0x47, 0x48, 0x49, 0x4A, 0x4B, 0x4C, 0x52, 0x5A):
    GAUGES[_p] = (0, 100, "%", 1, _pct, 0)
for _p in (0x06, 0x07, 0x08, 0x09, 0x55, 0x56, 0x57, 0x58):
    GAUGES[_p] = (-100, 100, "%", 1, lambda d: (d[0] - 128) * 100 / 128, 0)
for _p in range(0x14, 0x1C):
    GAUGES[_p] = (0, 1.275, "V", 3, lambda d: d[0] / 200, 0)
for _p in range(0x24, 0x2C):
    GAUGES[_p] = (0, 2, "λ", 3, _lambda, 1)
for _p in range(0x34, 0x3C):
    GAUGES[_p] = (0.5, 1.5, "λ", 3, _lambda, 1)
for _p in range(0x3C, 0x40):
    GAUGES[_p] = (-40, 1000, "°C", 0, lambda d: _u16(d) / 10 - 40, -40)
for _p in (0x61, 0x62, 0x8E):
    GAUGES[_p] = (-125, 130, "%", 0, lambda d: d[0] - 125, 0)
for _p in (0x23, 0x59):
    GAUGES[_p] = (0, 300, "bar", 1, lambda d: _u16(d) / 10, 0)
for _p in (0x67, 0x68, 0x77):
    GAUGES[_p] = (-40, 130, "°C", 0, lambda d: d[1] - 40, -40)
GAUGES.update({
    0x05: (-40, 130, "°C", 0, _temp, -40), 0x0F: (-40, 80, "°C", 0, _temp, -40),
    0x46: (-40, 60, "°C", 0, _temp, -40), 0x5C: (-40, 160, "°C", 0, _temp, -40),
    0x84: (-40, 215, "°C", 0, _temp, -40),
    0x0A: (0, 765, "kPa", 0, lambda d: d[0] * 3, 0), 0x0B: (0, 255, "kPa", 0, _byte, 0),
    0x33: (60, 110, "kPa", 0, _byte, 60),
    0x0C: (0, 7000, "rpm", 0, lambda d: _u16(d) / 4, 0), 0x0D: (0, 260, "km/h", 0, _byte, 0),
    0x0E: (-64, 64, "°", 1, lambda d: d[0] / 2 - 64, 0),
    0x10: (0, 300, "g/s", 1, lambda d: _u16(d) / 100, 0),
    0x22: (0, 5177, "kPa", 0, lambda d: _u16(d) * 0.079, 0),
    0x42: (8, 16, "V", 2, lambda d: _u16(d) / 1000, 8),
    0x43: (0, 200, "%", 1, lambda d: _u16(d) * 100 / 255, 0),
    0x44: (0.5, 1.5, "λ", 3, _lambda, 1),
    0x5D: (-210, 302, "°", 1, lambda d: _u16(d) / 128 - 210, 0),
    0x5E: (0, 40, "L/h", 1, lambda d: _u16(d) / 20, 0),
    0x70: (0, 300, "kPa", 1, lambda d: (d[3] << 8 | d[4]) / 32, 0),
    0xA4: (0, 8, "marcha", 0, lambda d: d[1] >> 4, 0),
})


def gauge_of(pid, d):
    """Valor e escala do mostrador do PID; None se ele nao tiver um."""
    entry = GAUGES.get(pid)
    if entry is None:
        return None
    lo, hi, unit, dec, read, origin = entry
    try:
        return {"value": read(d), "min": lo, "max": hi, "unit": unit, "dec": dec, "origin": origin}
    except IndexError:
        return None


def ascii_of(data):
    return "".join(chr(b) if 32 <= b < 127 else "." for b in data)


def decode_did(did, d):
    """Texto legivel de um DID conhecido; "" quando nao ha o que acrescentar ao hex."""
    if did == 0xF18B and len(d) == 3:
        return f"20{d[0]:02x}-{d[1]:02x}-{d[2]:02x}"
    if d and all(32 <= b < 127 for b in d):
        return d.decode("ascii")
    return ""


def split_multi_pid(data, pids):
    """Separa `41 pid dados pid dados...`. None se nao bater com o pedido."""
    if not data or data[0] != 0x41:
        return None
    out, i = {}, 1
    while i < len(data):
        pid = data[i]
        n = PID_LEN.get(pid)
        if pid not in pids or n is None or i + 1 + n > len(data):
            return None
        out[pid] = data[i + 1:i + 1 + n]
        i += 1 + n
    return out if set(out) == set(pids) else None


def parse_dtcs(data):
    """`59 02 <mascara> (DTC3 status)...` -> lista de falhas."""
    out = []
    for i in range(3, len(data) - 3, 4):
        st = data[i + 3]
        out.append({
            "code": data[i:i + 3].hex().upper(), "status": f"{st:02X}",
            "active": bool(st & 0x01), "pending": bool(st & 0x04), "confirmed": bool(st & 0x08),
        })
    return out


class Hsfz:
    """Conexao de diagnostico com o gateway. Uma pergunta por vez."""

    READ_ONLY = {0x01, 0x09, 0x22}  # e 0x19 02, ver request()

    def __init__(self, host, port=HSFZ_DIAG_PORT):
        self.sock = socket.create_connection((host, port), timeout=3)
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.buf = b""
        self.count = 0

    def close(self):
        self.sock.close()

    def _frames(self, timeout):
        """Devolve os frames completos que chegarem em ate `timeout` segundos."""
        ready, _, _ = select.select([self.sock], [], [], timeout)
        if ready:
            chunk = self.sock.recv(65536)
            if not chunk:
                raise ConnectionError("gateway fechou a conexão")
            self.buf += chunk
        out = []
        while len(self.buf) >= 6:
            n, ctl = struct.unpack(">IH", self.buf[:6])
            if len(self.buf) < 6 + n:
                break
            out.append((ctl, self.buf[6:6 + n]))
            self.buf = self.buf[6 + n:]
        return out

    def request(self, target, data, timeout=1.0):
        """Devolve ("ok", dados), ("nrc", codigo), ("none", None) ou ("noroute", None)."""
        sid = data[0]
        if sid not in self.READ_ONLY and not (sid == 0x19 and data[1:2] == b"\x02"):
            raise ValueError(f"serviço 0x{sid:02X} bloqueado: este leitor só lê")
        payload = bytes([TESTER, target]) + data
        self.sock.sendall(struct.pack(">IH", len(payload), CTL_DIAG) + payload)
        self.count += 1
        echo = data[:3] if sid == 0x22 else data[:2]
        deadline = time.monotonic() + timeout
        while True:
            left = deadline - time.monotonic()
            if left <= 0:
                return "none", None
            for ctl, p in self._frames(left):
                if ctl == CTL_BAD_TARGET and p[1:2] == bytes([target]):
                    return "noroute", None
                if ctl != CTL_DIAG or len(p) < 3 or p[0] != target or p[1] != TESTER:
                    continue
                body = p[2:]
                if body[0] == 0x7F and len(body) >= 3 and body[1] == sid:
                    if body[2] == 0x78:  # central pediu mais tempo
                        deadline = time.monotonic() + 5.0
                        continue
                    return "nrc", body[2]
                # Resposta atrasada de um pedido anterior nao conta como esta.
                if body[0] == sid + 0x40 and body[1:len(echo)] == echo[1:]:
                    return "ok", body


def discover(timeout=2.0):
    """Anuncia nas interfaces link-local e devolve {host, vin, mac, local} do carro."""
    text = subprocess.run(["ifconfig"], capture_output=True, text=True).stdout
    for local in re.findall(r"inet (169\.254\.\d+\.\d+)", text):
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
            sock.bind((local, 0))
            sock.settimeout(timeout)
            sock.sendto(struct.pack(">IH", 0, CTL_IDENT), ("169.254.255.255", HSFZ_IDENT_PORT))
            data, addr = sock.recvfrom(2048)
        except OSError:
            continue
        finally:
            sock.close()
        text = data[6:].decode("ascii", "replace")
        vin = re.search(r"BMWVIN(\w{17})", text)
        mac = re.search(r"BMWMAC(\w{12})", text)
        return {"host": addr[0], "local": local, "vin": vin and vin[1], "mac": mac and mac[1]}
    return None


class Bridge:
    """Estado do carro e a thread que fala com ele.

    As tarefas sao geradores: cada `yield` e um pedido feito. Assim o ao vivo e as
    varreduras se revezam na mesma conexao, sem disputar o socket.
    """

    def __init__(self, gateway=None, capture_dir=HERE / "captures"):
        self.fixed_gateway = gateway  # (host, port): pula o anuncio UDP
        self.capture_dir = capture_dir
        self.lock = threading.RLock()
        self.conn = None
        self.jobs = deque()
        self.cancel = threading.Event()
        self.poll_index = 0
        self.dirty = False
        self.last_save = time.monotonic()
        self.rate_mark = (time.monotonic(), 0)
        self.sent_total = 0
        self.state = {
            "status": "searching", "gateway": None, "local": None, "vin": None, "mac": None,
            "live": True, "job": None, "rps": 0, "rev": 0, "ecus": {}, "log": [], "capture": None,
        }

    # ---- estado -------------------------------------------------------------

    def log(self, msg):
        with self.lock:
            self.state["log"].append({"at": time.time(), "msg": msg})
            del self.state["log"][:-200]
            self.state["rev"] += 1

    def _touch(self):
        self.state["rev"] += 1
        self.dirty = True

    def _ecu(self, addr):
        key = f"{addr:02X}"
        with self.lock:
            ecus = self.state["ecus"]
            if key not in ecus:
                ecus[key] = {
                    "addr": key, "name": ECU_NAMES.get(addr, "Desconhecida"), "confirmed": False,
                    "dids": {}, "denied": {}, "pids": {}, "m09": {}, "dtc": None, "watch": [],
                    "multi": True, "rev": 0,
                }
                self.state["ecus"] = dict(sorted(ecus.items()))
                self._touch()
            return self.state["ecus"][key]

    def _progress(self, label, done, total):
        with self.lock:
            self.state["job"] = {"label": label, "done": done, "total": total}

    def _store_did(self, ecu, did, data):
        key, now, hexa = f"{did:04X}", time.time(), data.hex().upper()
        with self.lock:
            row = ecu["dids"].get(key)
            if row is None:
                ecu["dids"][key] = {
                    "name": DID_NAMES.get(did, ""), "hex": hexa, "ascii": ascii_of(data),
                    "text": decode_did(did, data), "at": now, "changes": 0, "changed_at": None,
                }
            else:
                if row["hex"] != hexa:
                    row.update(hex=hexa, ascii=ascii_of(data), text=decode_did(did, data),
                               changes=row["changes"] + 1, changed_at=now)
                row["at"] = now
            ecu["rev"] += 1
            self._touch()

    def _store_pid(self, ecu, pid, data):
        with self.lock:
            ecu["pids"][f"{pid:02X}"] = {
                "name": PID_NAMES.get(pid, ""), "hex": data.hex().upper(),
                "text": format_pid(pid, data), "gauge": gauge_of(pid, data), "at": time.time(),
            }
            ecu["rev"] += 1
            self.state["rev"] += 1

    def summary(self):
        with self.lock:
            s = dict(self.state)
            s["now"] = time.time()
            s["ecus"] = [{
                "addr": e["addr"], "name": e["name"], "confirmed": e["confirmed"],
                "dids": len(e["dids"]), "pids": len(e["pids"]), "rev": e["rev"],
                "dtc": e["dtc"] and {"state": e["dtc"]["state"], "n": len(e["dtc"]["codes"])},
            } for e in self.state["ecus"].values()]
            s["obd"] = [{"addr": e["addr"], "name": e["name"],
                         "pids": {k: dict(v) for k, v in e["pids"].items()}}
                        for e in self.state["ecus"].values() if e["pids"]]
            s["log"] = list(self.state["log"])
            battery = self.state["ecus"].get("12", {}).get("pids", {}).get("42")
            s["battery"] = battery and battery["gauge"] and {
                "volts": battery["gauge"]["value"], "at": battery["at"]}
            return s

    def detail(self, key):
        with self.lock:
            e = self.state["ecus"].get(key)
            return e and json.loads(json.dumps(e))

    def export(self):
        with self.lock:
            return json.dumps({k: self.state[k] for k in ("vin", "mac", "gateway", "ecus")},
                              indent=1, ensure_ascii=False)

    # ---- comandos da pagina -------------------------------------------------

    def _targets(self, key):
        if key != "all":
            return [int(key, 16)]
        with self.lock:
            return [int(k, 16) for k in self.state["ecus"]]

    def cmd_read_all(self):
        self.jobs.append(self._job_read_all())

    def cmd_scan(self, ecu, start, end):
        if not 0 <= start <= end <= 0xFFFF:
            raise ValueError("faixa de DIDs inválida")
        self.jobs.append(self._job_scan(self._targets(ecu), start, end))

    def cmd_reread(self, key):
        self.jobs.append(self._job_reread(int(key, 16)))

    def cmd_dtc(self, key):
        """So a partir do botao Ler: nenhuma outra rota dispara leitura de falhas."""
        self.jobs.appendleft(self._job_dtc(self._targets(key)))

    def cmd_stop(self):
        self.cancel.set()

    def cmd_live(self, on):
        with self.lock:
            self.state["live"] = bool(on)
            self.state["rev"] += 1

    def cmd_watch(self, key, did, on):
        with self.lock:
            e = self.state["ecus"][key]
            if on and did not in e["watch"]:
                e["watch"].append(did)
            elif not on and did in e["watch"]:
                e["watch"].remove(did)
            e["rev"] += 1
            self.state["rev"] += 1

    # ---- tarefas ------------------------------------------------------------

    def _job_read_all(self):
        yield from self._job_find_ecus()
        addrs = self._targets("all")
        unanswered = []
        for addr in addrs:
            if (yield from self._read_obd(addr)):
                unanswered.append(addr)
        yield from self._job_scan(addrs, *IDENT_RANGE)
        # Centrais somem por alguns segundos num ciclo de ignicao (visto no carro).
        for addr in unanswered:
            if (yield from self._read_obd(addr)):
                self.log(f"Central {addr:02X} não respondeu ao OBD. Clique em Ler tudo de novo "
                         "com a ignição ligada.")

    def _job_find_ecus(self):
        # Pedidos em rajada as vezes se perdem: a DME fica muda depois de 10->11->12
        # e responde sozinha em 30 ms (medido no carro). Quem ficou mudo tem uma
        # segunda chance, com a espera de cada endereco separando os pedidos.
        total, found, silent = len(ECU_SCAN), 0, []
        for i, addr in enumerate(ECU_SCAN):
            self._progress("Procurando centrais", i, total)
            kind, _ = self.conn.request(addr, bytes([0x22, 0xF1, 0x90]), timeout=0.15)
            if kind in ("ok", "nrc"):
                self._ecu(addr)
                found += 1
            elif kind == "none":
                silent.append(addr)
            yield
        for i, addr in enumerate(silent):
            self._progress("Confirmando centrais que não responderam", i, len(silent))
            kind, _ = self.conn.request(addr, bytes([0x22, 0xF1, 0x90]), timeout=0.4)
            if kind in ("ok", "nrc"):
                self._ecu(addr)
                found += 1
            yield
        self.log(f"{found} centrais responderam")

    def _read_obd(self, addr):
        """Modos 09 e 01: so as centrais com OBD respondem (no F20, DME e EGS).

        Devolve True se a central ficou muda, o que nao e o mesmo que nao ter OBD:
        sem OBD ela nega o servico (NRC 11).
        """
        ecu = self._ecu(addr)
        self._progress(f"Lendo OBD da central {addr:02X}", 0, 0)
        kind, data = self.conn.request(addr, bytes([0x09, 0x00]), timeout=0.5)
        yield
        if kind == "ok" and len(data) >= 6:
            bits = int.from_bytes(data[2:6], "big")
            for pid in range(1, 0x20):
                if bits >> (32 - pid) & 1:
                    kind, d = self.conn.request(addr, bytes([0x09, pid]), timeout=1.0)
                    yield
                    if kind == "ok":
                        with self.lock:
                            ecu["m09"][f"{pid:02X}"] = {
                                "name": M09_NAMES.get(pid, ""), "hex": d[2:].hex().upper(),
                                "ascii": ascii_of(d[3:]),
                            }
                            ecu["rev"] += 1
                            self._touch()
                        if pid == 0x0A:
                            label = ascii_of(d[3:]).replace(".", " ").split()
                            if label:
                                with self.lock:
                                    ecu["name"] = f"{ECU_NAMES.get(addr, '')} · {label[0]}".strip(" ·")
                                    ecu["confirmed"] = True
        pids, base, mute = [], 0, False
        while base <= 0xE0:
            kind, data = self.conn.request(addr, bytes([0x01, base]), timeout=0.5)
            yield
            mute = kind == "none"
            if kind != "ok" or len(data) < 6:
                break
            bits = int.from_bytes(data[2:6], "big")
            pids += [base + i for i in range(1, 32) if bits >> (32 - i) & 1]
            if not bits & 1:
                break
            base += 0x20
        with self.lock:
            for pid in pids:
                ecu["pids"].setdefault(f"{pid:02X}", {
                    "name": PID_NAMES.get(pid, ""), "hex": None, "text": None,
                    "gauge": None, "at": None})
            ecu["rev"] += 1
            self._touch()
        if pids:
            self.log(f"Central {addr:02X}: {len(pids)} PIDs OBD")
        return mute

    def _battery_low(self):
        """Tensao pela DME; None se a DME nao responder."""
        kind, data = self.conn.request(0x12, bytes([0x01, 0x42]), timeout=0.5)
        if kind == "ok" and len(data) >= 4:
            volts = (data[2] << 8 | data[3]) / 1000
            return volts if volts < MIN_BATTERY_V else None
        return None

    def _job_scan(self, addrs, start, end):
        total = (end - start + 1) * len(addrs)
        done = 0
        for addr in addrs:
            ecu = self._ecu(addr)
            before = len(ecu["dids"])
            silent = 0
            for did in range(start, end + 1):
                self._progress(f"Central {addr:02X}: DID {did:04X}", done, total)
                done += 1
                if done % 200 == 0:
                    volts = self._battery_low()
                    if volts is not None:
                        self.log(f"Varredura parada em {addr:02X}/{did:04X}: bateria em "
                                 f"{volts:.2f} V, abaixo de {MIN_BATTERY_V} V. Ligue o motor e retome.")
                        return
                kind, val = self.conn.request(addr, bytes([0x22, did >> 8, did & 0xFF]), timeout=0.5)
                if kind == "none":  # pedido perdido nao pode virar DID inexistente
                    kind, val = self.conn.request(addr, bytes([0x22, did >> 8, did & 0xFF]), timeout=0.5)
                silent = silent + 1 if kind == "none" else 0
                if kind == "ok":
                    self._store_did(ecu, did, val[3:])
                elif kind == "nrc" and val not in (0x31, 0x11):
                    with self.lock:
                        ecu["denied"][f"{did:04X}"] = NRC_NAMES.get(val, f"NRC {val:02X}")
                        ecu["rev"] += 1
                yield
                if silent >= 20:
                    self.log(f"Central {addr:02X} parou de responder em {did:04X}; pulei para a próxima")
                    done += end - did
                    break
            self.log(f"Central {addr:02X}: {start:04X}–{end:04X} lida, "
                     f"{len(ecu['dids']) - before} DIDs novos, {len(ecu['dids'])} no total")

    def _job_reread(self, addr):
        ecu = self._ecu(addr)
        keys = list(ecu["dids"])
        for i, key in enumerate(keys):
            self._progress(f"Relendo central {addr:02X}", i, len(keys))
            did = int(key, 16)
            kind, val = self.conn.request(addr, bytes([0x22, did >> 8, did & 0xFF]), timeout=0.5)
            if kind == "ok":
                self._store_did(ecu, did, val[3:])
            yield

    def _job_dtc(self, addrs):
        for i, addr in enumerate(addrs):
            ecu = self._ecu(addr)
            self._progress(f"Lendo falhas da central {addr:02X}", i, len(addrs))
            kind, val = self.conn.request(addr, bytes([0x19, 0x02, 0xFF]), timeout=2.0)
            result = {"at": time.time(), "state": "ok", "codes": [], "error": None}
            if kind == "ok":
                result["codes"] = parse_dtcs(val)
            else:
                result["state"] = "error"
                result["error"] = (NRC_NAMES.get(val, f"NRC {val:02X}") if kind == "nrc"
                                   else "a central não respondeu")
            with self.lock:
                ecu["dtc"] = result
                ecu["rev"] += 1
                self._touch()
            yield

    # ---- ao vivo ------------------------------------------------------------

    def _poll_items(self):
        with self.lock:
            items = []
            for e in self.state["ecus"].values():
                addr = int(e["addr"], 16)
                multi, single = [], []
                for k in e["pids"]:
                    pid = int(k, 16)
                    (multi if e["multi"] and pid in PID_LEN else single).append(pid)
                for i in range(0, len(multi), MULTI_PID_MAX):
                    items.append(("pids", addr, multi[i:i + MULTI_PID_MAX]))
                items += [("pids", addr, [pid]) for pid in single]
                items += [("did", addr, int(d, 16)) for d in e["watch"]]
            return items

    def _poll_one(self):
        items = self._poll_items()
        if not items:
            return False
        self.poll_index = (self.poll_index + 1) % len(items)
        kind, addr, what = items[self.poll_index]
        ecu = self._ecu(addr)
        if kind == "did":
            res, val = self.conn.request(addr, bytes([0x22, what >> 8, what & 0xFF]), timeout=0.5)
            if res == "ok":
                self._store_did(ecu, what, val[3:])
            return True
        res, val = self.conn.request(addr, bytes([0x01] + what), timeout=0.5)
        if res != "ok":
            return True
        if len(what) == 1:
            self._store_pid(ecu, what[0], val[2:])
            return True
        parsed = split_multi_pid(val, what)
        if parsed is None:
            with self.lock:
                ecu["multi"] = False  # central nao aceita varios PIDs: pede um a um
            self.log(f"Central {addr:02X} não aceitou vários PIDs por pedido; lendo um a um")
            return True
        for pid, d in parsed.items():
            self._store_pid(ecu, pid, d)
        return True

    # ---- laco principal -----------------------------------------------------

    def _connect(self):
        with self.lock:
            self.state["status"] = "searching"
            self.state["rev"] += 1
        if self.fixed_gateway:
            found = {"host": self.fixed_gateway[0], "port": self.fixed_gateway[1],
                     "local": None, "vin": None, "mac": None}
        else:
            found = discover()
        if not found:
            return False
        self.conn = Hsfz(found["host"], found.get("port", HSFZ_DIAG_PORT))
        with self.lock:
            self.state.update(status="connected", gateway=found["host"], local=found["local"],
                              vin=found["vin"] or self.state["vin"], mac=found["mac"])
            self.state["rev"] += 1
        self.log(f"Conectado ao gateway {found['host']}")
        return True

    def _autosave(self):
        if not self.dirty or time.monotonic() - self.last_save < 30:
            return
        self.last_save = time.monotonic()
        self.dirty = False
        self.capture_dir.mkdir(exist_ok=True)
        path = self.capture_dir / f"{self.state['vin'] or 'carro'}.json"
        path.write_text(self.export())
        with self.lock:
            self.state["capture"] = str(path)

    def _update_rate(self):
        then, sent = self.rate_mark
        now = time.monotonic()
        if now - then >= 1:
            total = self.sent_total + (self.conn.count if self.conn else 0)
            with self.lock:
                self.state["rps"] = round((total - sent) / (now - then))
            self.rate_mark = (now, total)

    def step(self):
        """Uma volta: um pedido do ao vivo e um da tarefa atual."""
        if self.cancel.is_set():
            self.cancel.clear()
            if self.jobs:
                self.jobs.clear()
                self.log("Tarefa interrompida")
        busy = False
        if self.state["live"]:
            busy = self._poll_one()
        if self.jobs:
            busy = True
            job = self.jobs[0]
            try:
                next(job)
            except StopIteration:
                self.jobs.remove(job)  # um clique em Ler pode ter entrado na frente
        if not self.jobs:
            with self.lock:
                self.state["job"] = None
        return busy

    def run(self):
        while True:
            try:
                if self.conn is None and not self._connect():
                    time.sleep(1)
                    continue
                if not self.step():
                    time.sleep(0.05)
                self._update_rate()
                self._autosave()
            except OSError as exc:
                if self.conn:
                    self.sent_total += self.conn.count
                    self.conn.close()
                    self.conn = None
                    self.log(f"Conexão perdida ({exc}). Tarefas em andamento foram interrompidas.")
                self.jobs.clear()
                with self.lock:
                    self.state["job"] = None
                time.sleep(1)


def make_handler(bridge, page):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def _send(self, body, ctype="application/json", code=200, extra=None):
            if isinstance(body, str):
                body = body.encode()
            self.send_response(code)
            self.send_header("Content-Type", f"{ctype}; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            for k, v in (extra or {}).items():
                self.send_header(k, v)
            self.end_headers()
            self.wfile.write(body)

        def _local_only(self):
            """Impede que outro site aberto no navegador use o bridge (VIN, comandos)."""
            host = self.headers.get("Host", "").split(":")[0]
            origin = self.headers.get("Origin")
            ok = host in ("127.0.0.1", "localhost") and (
                origin is None or re.match(r"^http://(127\.0\.0\.1|localhost)(:\d+)?$", origin))
            if not ok:
                self._send('{"error":"origem recusada"}', code=403)
            return ok

        def do_GET(self):
            if not self._local_only():
                return
            if self.path == "/":
                self._send(page.read_bytes(), "text/html")
            elif self.path == "/api/state":
                self._send(json.dumps(bridge.summary()))
            elif self.path.startswith("/api/ecu/"):
                d = bridge.detail(self.path.rsplit("/", 1)[1])
                self._send(json.dumps(d), code=200 if d else 404)
            elif self.path == "/api/export":
                name = f"f20-{bridge.state['vin'] or 'carro'}-{time.strftime('%Y%m%d-%H%M%S')}.json"
                self._send(bridge.export(), extra={"Content-Disposition": f'attachment; filename="{name}"'})
            else:
                self._send('{"error":"não encontrado"}', code=404)

        def do_POST(self):
            if not self._local_only():
                return
            n = int(self.headers.get("Content-Length") or 0)
            try:
                b = json.loads(self.rfile.read(n) or b"{}")
                route = self.path
                if route == "/api/read-all":
                    bridge.cmd_read_all()
                elif route == "/api/scan":
                    bridge.cmd_scan(b["ecu"], int(b["start"], 16), int(b["end"], 16))
                elif route == "/api/reread":
                    bridge.cmd_reread(b["ecu"])
                elif route == "/api/dtc":
                    bridge.cmd_dtc(b["ecu"])
                elif route == "/api/stop":
                    bridge.cmd_stop()
                elif route == "/api/live":
                    bridge.cmd_live(b["on"])
                elif route == "/api/watch":
                    bridge.cmd_watch(b["ecu"], b["did"], b["on"])
                else:
                    self._send('{"error":"não encontrado"}', code=404)
                    return
                self._send('{"ok":true}')
            except (KeyError, ValueError, TypeError) as exc:
                self._send(json.dumps({"error": str(exc)}), code=400)

    return Handler


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--port", type=int, default=8020)
    ap.add_argument("--gateway", help="host:porta, pula o anúncio UDP")
    ap.add_argument("--no-open", action="store_true", help="não abre o navegador")
    args = ap.parse_args()
    gateway = None
    if args.gateway:
        host, _, port = args.gateway.partition(":")
        gateway = (host, int(port or HSFZ_DIAG_PORT))
    bridge = Bridge(gateway)
    threading.Thread(target=bridge.run, daemon=True).start()
    server = ThreadingHTTPServer(("127.0.0.1", args.port), make_handler(bridge, HERE / "index.html"))
    url = f"http://127.0.0.1:{args.port}"
    print(f"Leitor F20 em {url} (Ctrl+C para sair)")
    if not args.no_open:
        webbrowser.open(url)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
