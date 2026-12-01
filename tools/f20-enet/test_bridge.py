#!/usr/bin/env python3
"""Testes do bridge contra um gateway HSFZ falso: python3 tools/f20-enet/test_bridge.py"""

import socket
import struct
import tempfile
import threading
import time
import unittest
from pathlib import Path

import bridge as B


class FakeGateway:
    """DME (0x12) com OBD, EGS (0x18) sem multi-PID e 0x29 que pede mais tempo."""

    def __init__(self):
        self.srv = socket.create_server(("127.0.0.1", 0))
        self.port = self.srv.getsockname()[1]
        self.seen = []
        self.volts = b"\x30\x98"  # 12,44 V
        self.lose_once = set()
        self.lose_obd_once = set()
        threading.Thread(target=self._serve, daemon=True).start()

    def _serve(self):
        conn, _ = self.srv.accept()
        self.conn = conn
        buf = b""
        while True:
            try:
                chunk = conn.recv(4096)
            except OSError:
                return
            if not chunk:
                return
            buf += chunk
            while len(buf) >= 6 and len(buf) >= 6 + struct.unpack(">I", buf[:4])[0]:
                n = struct.unpack(">I", buf[:4])[0]
                self._handle(conn, buf[6:6 + n])
                buf = buf[6 + n:]

    def _send(self, conn, ctl, payload):
        conn.sendall(struct.pack(">IH", len(payload), ctl) + payload)

    def _handle(self, conn, p):
        tgt, data = p[1], p[2:]
        self.seen.append((tgt, bytes(data)))
        self._send(conn, 2, p)
        if tgt in self.lose_once:  # pedido perdido, como a DME em rajada
            self.lose_once.remove(tgt)
            return
        if data[0] == 0x01 and tgt in self.lose_obd_once:
            self.lose_obd_once.remove(tgt)
            return
        if tgt not in (0x12, 0x18, 0x29):
            if tgt < 0x08:
                return  # rota existe, ninguem responde
            self._send(conn, 0x43, bytes([0xF4, tgt]))
            return
        for body in self._answers(tgt, data):
            self._send(conn, 1, bytes([tgt, 0xF4]) + body)

    def _answers(self, tgt, d):
        sid = d[0]
        if sid == 0x22:
            did = d[1] << 8 | d[2]
            if tgt == 0x29 and did == 0xF190:
                return [b"\x7f\x22\x78", b"\x62\xf1\x90" + b"0" * 17]
            if did == 0xF190:
                return [b"\x62\xf1\x90" + b"98M1U9000G4A23085"]
            if did == 0xF18B:
                return [b"\x62\xf1\x8b\x15\x04\x22"]
            if did == 0xF150:
                return [b"\x7f\x22\x33"]
            return [b"\x7f\x22\x31"]
        if sid == 0x01 and tgt != 0x29:
            pids = list(d[1:])
            if pids == [0x00]:
                # 0x05, 0x0C, 0x42 nao cabe aqui; 0x20 continua na pagina seguinte
                return [b"\x41\x00" + (1 << 27 | 1 << 20 | 1).to_bytes(4, "big")]
            if pids == [0x20]:
                return [b"\x41\x20\x00\x00\x00\x01"]
            if pids == [0x40]:
                return [b"\x41\x40" + (1 << 30).to_bytes(4, "big")]
            if tgt == 0x18 and len(pids) > 1:
                return [b"\x41\x05\x61"]  # responde so o primeiro
            data = {0x05: b"\x61", 0x0C: b"\x0c\x80", 0x42: self.volts}
            return [b"\x41" + b"".join(bytes([x]) + data[x] for x in pids)]
        if sid == 0x09 and tgt != 0x29:
            if d[1] == 0:
                return [b"\x49\x00" + (1 << 22).to_bytes(4, "big")]
            if d[1] == 0x0A:
                return [b"\x49\x0a\x01ECM\x00-EngineControl"]
        if sid == 0x19 and tgt == 0x12:
            return [b"\x59\x02\xff\x80\x12\x34\x09\x80\x56\x78\x08"]
        return [bytes([0x7F, sid, 0x11])]


def run_until(bridge, cond, limit=20):
    """Roda o laco do bridge ate `cond()`; falha se nao chegar la."""
    end = time.time() + limit
    while not cond():
        if time.time() > end:
            raise AssertionError("não terminou a tempo")
        bridge.step()


class BridgeTest(unittest.TestCase):
    def setUp(self):
        self.gw = FakeGateway()
        self.b = B.Bridge(("127.0.0.1", self.gw.port), Path(tempfile.mkdtemp()))
        self.assertTrue(self.b._connect())
        self.addCleanup(self.b.conn.close)

    def read_all(self):
        self.b.cmd_read_all()
        run_until(self.b, lambda: not self.b.jobs)

    def test_read_all_finds_ecus_and_data(self):
        self.read_all()
        ecus = self.b.state["ecus"]
        self.assertEqual(sorted(ecus), ["12", "18", "29"])
        dme = ecus["12"]
        self.assertEqual(dme["dids"]["F190"]["text"], "98M1U9000G4A23085")
        self.assertEqual(dme["dids"]["F18B"]["text"], "2015-04-22")
        self.assertEqual(dme["denied"], {"F150": "acesso negado"})
        self.assertEqual(sorted(dme["pids"]), ["05", "0C", "42"])
        self.assertTrue(dme["confirmed"])
        self.assertIn("ECM", dme["name"])

    def test_lost_request_does_not_hide_ecu(self):
        self.gw.lose_once = {0x12}
        self.read_all()
        self.assertIn("12", self.b.state["ecus"])

    def test_lost_request_does_not_hide_did(self):
        ecu = self.b._ecu(0x12)
        self.b.cmd_live(False)
        self.gw.lose_once = {0x12}
        self.b.cmd_scan("12", 0xF190, 0xF190)
        run_until(self.b, lambda: not self.b.jobs)
        self.assertIn("F190", ecu["dids"])

    def test_obd_retried_after_ecu_was_mute(self):
        self.gw.lose_obd_once = {0x12}
        self.read_all()
        self.assertEqual(sorted(self.b.state["ecus"]["12"]["pids"]), ["05", "0C", "42"])

    def test_gauge_values_match_text_formulas(self):
        self.assertEqual(B.gauge_of(0x0C, b"\x0c\x80")["value"], 800)
        self.assertEqual(B.gauge_of(0x05, b"\x61")["value"], 57)
        self.assertAlmostEqual(B.gauge_of(0x42, b"\x30\x98")["value"], 12.44)
        self.assertEqual(B.gauge_of(0x06, b"\x80")["value"], 0)
        self.assertEqual(B.gauge_of(0x06, b"\x80")["origin"], 0)
        self.assertAlmostEqual(B.gauge_of(0x34, b"\x80\x00\x80\x00")["value"], 1.0)
        self.assertEqual(B.gauge_of(0x56, b"\x80")["value"], 0)
        self.assertNotIn(0x56, B.PID_LEN, "1 ou 2 bytes conforme o carro: não pode ir em bloco")
        self.assertIsNone(B.gauge_of(0x1F, b"\x00\x10"), "contador não tem mostrador")
        self.assertIsNone(B.gauge_of(0x70, b"\x01"), "resposta curta não quebra")

    def test_summary_lists_obd_with_gauge(self):
        self.read_all()
        run_until(self.b, lambda: self.b.state["ecus"]["12"]["pids"]["42"]["at"])
        s = self.b.summary()
        self.assertEqual([e["addr"] for e in s["obd"]], ["12", "18"])
        self.assertAlmostEqual(s["battery"]["volts"], 12.44)

    def test_pending_response_waits_for_final(self):
        self.read_all()
        self.assertEqual(self.b.state["ecus"]["29"]["dids"]["F190"]["text"], "0" * 17)

    def test_live_decodes_multi_pid_and_falls_back(self):
        self.read_all()
        run_until(self.b, lambda: self.b.state["ecus"]["12"]["pids"]["0C"]["text"]
                  and self.b.state["ecus"]["18"]["pids"]["42"]["text"])
        dme = self.b.state["ecus"]["12"]["pids"]
        self.assertEqual(dme["0C"]["text"], "800 rpm")
        self.assertEqual(dme["05"]["text"], "57 °C")
        self.assertEqual(dme["42"]["text"], "12.440 V")
        self.assertFalse(self.b.state["ecus"]["18"]["multi"])
        self.assertTrue(self.b.state["ecus"]["12"]["multi"])

    def test_dtc_only_on_request(self):
        self.read_all()
        for _ in range(50):
            self.b.step()
        self.assertFalse([d for _, d in self.gw.seen if d[0] in (0x19, 0x03, 0x07, 0x0A)])
        self.b.cmd_dtc("12")
        run_until(self.b, lambda: self.b.state["ecus"]["12"]["dtc"])
        dtc = self.b.state["ecus"]["12"]["dtc"]
        self.assertEqual([c["code"] for c in dtc["codes"]], ["801234", "805678"])
        self.assertTrue(dtc["codes"][0]["active"])
        self.assertTrue(dtc["codes"][1]["confirmed"])
        self.assertFalse(dtc["codes"][1]["active"])

    def test_writes_are_blocked(self):
        for data in (b"\x14\xff\xff\xff", b"\x2e\xf1\x90\x00", b"\x10\x03", b"\x11\x01",
                     b"\x31\x01\x00\x00", b"\x04", b"\x19\x06\x00"):
            with self.assertRaises(ValueError):
                self.b.conn.request(0x12, data)
        self.assertEqual(self.gw.seen, [])

    def test_low_battery_stops_scan(self):
        self.gw.volts = b"\x2d\x50"  # 11,6 V
        self.b._ecu(0x12)
        self.b.cmd_live(False)
        self.b.cmd_scan("12", 0xF000, 0xF3FF)
        run_until(self.b, lambda: not self.b.jobs)
        self.assertTrue(any("bateria" in x["msg"] for x in self.b.state["log"]))
        self.assertLess(sum(1 for _, d in self.gw.seen if d[0] == 0x22), 300)

    def test_stop_cancels_job(self):
        self.b._ecu(0x12)
        self.b.cmd_scan("12", 0x0000, 0xFFFF)
        self.b.step()
        self.b.cmd_stop()
        self.b.step()
        self.assertFalse(self.b.jobs)

    def test_lost_connection_raises_for_reconnect(self):
        self.b._ecu(0x12)
        self.b.cmd_scan("12", 0x0000, 0xFFFF)
        self.b.step()
        self.gw.conn.close()
        with self.assertRaises(OSError):
            for _ in range(5):
                self.b.step()


if __name__ == "__main__":
    unittest.main()
