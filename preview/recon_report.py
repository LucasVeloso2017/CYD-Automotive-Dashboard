#!/usr/bin/env python3
"""Relatorio do reconhecimento de um carro, no formato de docs/pids-f20.md.

    # no Serial Monitor (ou screen/arduino-cli monitor), com o CYD no USB:
    #   recon            -> copie a saida para um arquivo
    python3 preview/recon_report.py captura.txt            # grava docs/pids-<VIN>.md
    python3 preview/recon_report.py captura.txt --stdout   # so imprime

Aceita a saida do comando "recon" (blocos entre "===== RECON" e "===== FIM"),
o log ao vivo da primeira conexao (linhas "[RECON] ...") ou o arquivo cru da
flash. Varios carros no mesmo arquivo viram varios documentos.
"""

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# Grandezas do painel e as fontes que o perfil aceita, na ordem de preferencia
# (src/gateway/vehicle_profile.c). Mantenha em sincronia com BMW_F20_LCI_METRICS.
PANEL = [
    ("Sonda lambda", ["34", "24"]),
    ("Temperatura da agua", ["05"]),
    ("Tensao da bateria", ["42"]),
    ("Pressao do turbo (MAP - baro)", ["0B"]),
    ("Pressao barometrica", ["33"]),
    ("Pressao de combustivel", ["23", "59"]),
    ("Temperatura de admissao", ["0F"]),
    ("Temperatura do oleo", ["5C"]),
    ("Etanol no combustivel", ["52"]),
]
# Fontes que o firmware ainda nao usa, mas valem ser notadas se aparecerem.
EXTRAS = {
    "70": "Pressao de turbo dedicada (comandada/real, sem o teto de 255 kPa da 0x0B)",
    "44": "Lambda comandado (alvo da central, nao leitura da sonda)",
    "15": "Sonda pos-catalisador",
    "A6": "Hodometro",
    "A4": "Marcha engatada",
}
ECU_NAMES = {"7E8": "motor", "7E9": "cambio", "7EA": "central 3", "7EB": "central 4"}


def records(text):
    """Separa os carros: cada um comeca numa linha "vin;"."""
    cars, cur = [], None
    for raw in text.splitlines():
        line = raw.strip()
        line = re.sub(r"^\[RECON\]\s*", "", line)
        if not line or line.startswith("=====") or ";" not in line:
            continue
        kind = line.split(";", 1)[0]
        if kind == "vin":
            cur = {"vin": line.split(";", 1)[1], "lines": []}
            cars.append(cur)
        if cur is not None:
            cur["lines"].append(line)
    return cars


def parse(car):
    info = {"vin": car["vin"], "perfil": "", "protocolo": "", "m09": [], "ecus": {}, "pids": [], "fim": None}
    for line in car["lines"]:
        f = line.split(";")
        k = f[0]
        if k in ("perfil", "protocolo"):
            info[k] = f[1] if len(f) > 1 else ""
        elif k == "m09" and len(f) >= 5:
            info["m09"].append({"pid": f[1], "ecu": f[2], "hex": f[3], "ascii": f[4]})
        elif k == "ecu" and len(f) >= 3:
            info["ecus"][f[1]] = f[2].split() if f[2] else []
        elif k == "pid" and len(f) >= 6:
            info["pids"].append({"pid": f[1], "ecu": f[2], "hex": f[3], "nome": f[4], "valor": ";".join(f[5:])})
        elif k == "fim" and len(f) >= 3:
            info["fim"] = {"n": f[1], "ms": f[2]}
    return info


def ecu_label(ecu):
    return f"`{ecu}` ({ECU_NAMES[ecu]})" if ecu in ECU_NAMES else f"`{ecu}`" if ecu else "—"


def report(info):
    vin = info["vin"]
    supported = {p for lst in info["ecus"].values() for p in lst}
    by_pid = {}
    for p in info["pids"]:
        by_pid.setdefault(p["pid"], []).append(p)

    out = [f"# PIDs OBD-II — {info['perfil'] or 'carro'} ({vin})", ""]
    out.append("Levantamento automatico do CYD pelo ELM327 (`src/gateway/obd_recon.cpp`): broadcast, "
               "cabecalhos ligados, cada PID suportada lida uma vez.")
    out.append("")
    out.append(f"- **VIN:** `{vin}`")
    out.append(f"- **Perfil escolhido:** {info['perfil'] or '—'}")
    out.append(f"- **Protocolo (ATDPN):** {info['protocolo'] or '—'}")
    if info["fim"]:
        out.append(f"- **Duracao:** {int(info['fim']['ms']) / 1000:.1f} s, {info['fim']['n']} PIDs")
    names = [m for m in info["m09"] if m["pid"] == "0A" and m["ascii"]]
    for m in names:
        out.append(f"- **Central {ecu_label(m['ecu'])}:** {m['ascii'].strip()}")
    calids = [m for m in info["m09"] if m["pid"] == "04" and m["ascii"]]
    for m in calids:
        out.append(f"- **Calibracao {ecu_label(m['ecu'])}:** `{m['ascii'].strip()}`")
    out.append("")

    out.append("## Centrais que responderam")
    out.append("")
    out.append("| Central | PIDs suportadas |")
    out.append("|---|---|")
    for ecu, lst in info["ecus"].items():
        out.append(f"| {ecu_label(ecu)} | {len(lst)}: {' '.join(lst)} |")
    out.append("")

    out.append("## Para o painel")
    out.append("")
    out.append("| Gauge | PID que o carro oferece | Valor lido |")
    out.append("|---|---|---|")
    for name, sources in PANEL:
        src = next((s for s in sources if s in supported), None)
        if not src:
            out.append(f"| {name} | **nao publicada** (procurada: {', '.join('0x' + s for s in sources)}) | — |")
            continue
        vals = [p for p in by_pid.get(src, []) if p["hex"]]
        val = vals[0]["valor"] if vals else "sem resposta"
        out.append(f"| {name} | `0x{src}` | {val} |")
    extras = [(pid, why) for pid, why in EXTRAS.items() if pid in supported]
    if extras:
        out.append("")
        out.append("Tambem publicadas, ainda sem uso no firmware:")
        out.append("")
        for pid, why in extras:
            vals = [p for p in by_pid.get(pid, []) if p["hex"]]
            out.append(f"- `0x{pid}` — {why}: {vals[0]['valor'] if vals else 'sem resposta'}")
    out.append("")

    out.append("## Todas as PIDs")
    out.append("")
    out.append("| PID | Central | Nome | Valor | Bytes |")
    out.append("|---|---|---|---|---|")
    for p in info["pids"]:
        out.append(f"| `0x{p['pid']}` | {ecu_label(p['ecu'])} | {p['nome'] or '—'} | {p['valor'] or '—'} | "
                   f"{('`' + p['hex'] + '`') if p['hex'] else '—'} |")
    out.append("")
    return "\n".join(out)


def main():
    ap = argparse.ArgumentParser(description="Relatorio do reconhecimento OBD2 do CYD")
    ap.add_argument("captura", help="saida do comando 'recon' ou log do serial")
    ap.add_argument("--stdout", action="store_true", help="imprime em vez de gravar em docs/")
    args = ap.parse_args()

    cars = records(Path(args.captura).read_text(encoding="utf-8", errors="replace"))
    if not cars:
        sys.exit("nenhum reconhecimento no arquivo (procure linhas 'vin;...')")
    for car in cars:
        md = report(parse(car))
        if args.stdout:
            print(md)
            continue
        dest = ROOT / "docs" / f"pids-{re.sub(r'[^A-Za-z0-9]', '_', car['vin'])}.md"
        dest.write_text(md, encoding="utf-8")
        print(f"gravado: {dest.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
