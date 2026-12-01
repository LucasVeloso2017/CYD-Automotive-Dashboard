# Car Dashboard Remastered

Digital car dashboard for **ESP32 CYD** (Cheap Yellow Display) with **LVGL 9.x**, Bluetooth Classic (SPP) and **ELM327** OBD2 live data.

Gauges stay at `00` until an ELM327 adapter is connected. After connection, values update in near real time from the vehicle ECU.

## Features

- Splash screen with fade-in animation (currently **out of the build**, see *Splash*)
- One-tap navigation between views on the sides of the screen, instant and pushed to the display by DMA
- Active search for the `OBDII` Bluetooth dongle at power-on, remembered in NVS, reconnecting by itself
- **Nanomode** — lambda, coolant (water) temperature, battery voltage
- **Trackmode** — boost, fuel rail pressure, IAT, oil temperature, lambda, battery, plus session max values (lambda has no max block: its peak is not a useful figure)
- **BLE list** — scan and connect to Bluetooth Classic OBD2 adapters (ELM327)
- **DTC** — read, list and clear diagnostic trouble codes through the ELM327, with a structural description of each code
- **Phone access** (currently **out of the build**, `UI_ENABLE_WEB 0`) — a second board, a **Wemos D1 mini**, runs the Wi-Fi access point and serves a web page with the gauge summary, a chart of the session history and DTC clearing; the CYD feeds it over a 3-wire serial link and shows the QR code (see *Phone access*)
- **Status bar** — Bluetooth icon while the ELM327 is connected
- OBD2 polling on a FreeRTOS background task (UI stays responsive), with a per-metric cadence so boost and fuel rail are not held up by coolant and oil
- Gauge readings eased between samples, so the panel reads continuously instead of stepping
- Session max values that only increase while connected
- Serial logs of live and max gauge values

## Hardware

| Item | Notes |
| --- | --- |
| Board | ESP32 CYD (ESP32-D0WD, 4 MB flash, 320×240 TFT) |
| Display | ILI9341 via TFT_eSPI |
| Touch | XPT2046 resistive |
| OBD2 | ELM327 Bluetooth Classic (SPP), default PIN `1234` |
| Phone portal (optional) | Wemos D1 mini (ESP8266), wired to the CYD's CN1 connector — see *Phone access* |
| Battery (optional) | 1S Li-ion 3.7 V (target: JYH LIP103450, 1800 mAh) + TP4056 USB-C charger, sensed on GPIO 35 through a divider |

Touch pins used in the sketch:

| Signal | GPIO |
| --- | --- |
| CS | 33 |
| IRQ | 36 |
| CLK | 25 |
| MISO | 39 |
| MOSI | 32 |

### Battery

The CYD has no battery sensing of its own. `src/power/battery.*` reads the cell through a voltage divider on **GPIO 35** (ADC1_CH7, input-only). The percentage is **not shown on screen** for now — the status bar carries only the Bluetooth icon — but the module keeps sampling and logging on the serial monitor, ready to be displayed again once the divider is mounted:

```
B+ (cell) ──[100 kΩ 1%]──┬──[100 kΩ 1%]── GND
                         │
                      GPIO 35  ──[100 nF]── GND        (GND common with the CYD)
```

**Without the divider there is nothing to read.** GPIO 35 floats (GPIOs 34–39 have no internal pulls) and reads noise near 0 V. The firmware detects that — `battery_valid()` returns false instead of reporting a fake `0%` — and the serial monitor says so once: `[BAT] sensor ausente: monte o divisor 100k/100k no GPIO 35`. Mount the divider and the reading starts working on its own; nothing to change in code. Presence uses hysteresis far from the noise floor: a Li-ion cell never puts less than ~1.25 V on the pin (2.5 V protection cutoff ÷ 2), so the sensor appears above 1000 mV and disappears below 600 mV.

The divider halves the cell voltage (4.2 V → 2.1 V), inside the ADC's linear range at 11 dB attenuation, and draws ~21 µA. `src/power/battery.*` averages 16 calibrated readings (`analogReadMilliVolts`) once a second, filters them, and maps voltage to charge with a Li-ion discharge curve rather than a straight line — a 3.0–4.2 V line would report ~60 % when ~20 % is left. A `[BAT] pino … -> celula … -> …%` line every 10 s helps calibrating: compare with a multimeter and set `BATTERY_CAL` in `battery.h` (voltage measured ÷ voltage read) to absorb resistor tolerance.

**Power path matters.** The TP4056's B+ is the *cell* voltage (3.0–4.2 V). The CYD makes its 3.3 V with an AMS1117 fed from the 5 V rail, which needs ≥ 4.4 V at its input — a bare cell on USB-C/VIN will brown out. Put a 5 V **boost** between the cell and the CYD (MT3608 set to 5.0–5.2 V *before* connecting it, or a TP4056 module with a built-in boost output). With the boost, the 5 V rail stays fixed regardless of charge, which is why the cell has to be measured directly. The TP4056's `CHRG`/`STDBY` pins are not wired, so the bar cannot tell "charging" from "full".

## Dependencies

Install via Arduino Library Manager (or your usual ESP32 Arduino setup):

- [lvgl](https://github.com/lvgl/lvgl) **9.x**
- [TFT_eSPI](https://github.com/Bodmer/TFT_eSPI) (configured for your CYD)
- [XPT2046_Touchscreen](https://github.com/PaulStoffregen/XPT2046_Touchscreen)

Bluetooth uses the built-in **BluetoothSerial** library from the ESP32 Arduino core (no NimBLE).

The Wemos sketch (`wemos-portal/`) needs only the **ESP8266 Arduino core** (`esp8266:esp8266`,
board *LOLIN(WEMOS) D1 R2 & mini*); `ESP8266WiFi`, `ESP8266WebServer` and `WiFiUdp` come with it.

Bluetooth is started with `SerialBT.begin("CarDash", true, true)` — the third argument is
`disableBLE`. With it the core brings the controller up in `ESP_BT_MODE_CLASSIC_BT` and calls
`btMemRelease(BT_MODE_BLE)`, which returns both the controller and the host BLE memory to the heap.
This project only ever speaks Classic SPP (`esp_bt_gap_start_discovery` inquiry, Classic dongles).

### Why the Wi-Fi lives on a second board

The first version ran the web portal on the CYD itself. The CYD has no PSRAM, so Bluedroid, LVGL and
the Wi-Fi driver share ~320 KB of DRAM, and Wi-Fi and Bluetooth Classic share one 2.4 GHz radio.
Measured on the board, step by step:

1. The core's `WiFi.mode()` failed inside `esp_wifi_init()` with ~37 KB free (`Expected to init 4 rx
   buffer, actual is 0`), and every failed attempt leaked ~17 KB.
2. Bringing Wi-Fi up through ESP-IDF with a minimal config (no `arduino_events` / `async_udp` tasks,
   full teardown on failure, history in RTC memory) got it up — with **5.8 KB** left, too little for a
   phone to associate.
3. Screens created on demand, smaller task stacks and draw buffer brought that to **24.5 KB**: phones
   connected, but the link stayed intermittent with the ELM327 polling on the same radio.

So the radio moved to a chip that has nothing else to do. The ESP8266 on the Wemos has no Bluetooth
at all; the CYD keeps Bluetooth, gauges and polling and sends the data over a wire.

With the Wi-Fi gone from the CYD, most of the memory squeezing was undone in favour of smooth
transitions (see *Screens and navigation*): the screens are created at boot again, the backgrounds
are RGB565 again, and the display gets two 16-line DMA buffers. What stays is what costs nothing:
Classic-only Bluetooth and 4 KB stacks for the polling and connect tasks (both print their minimum
free stack on serial). With the web page out of the build: static DRAM 46.2 KB, flash 66 %.

`setup()` prints free heap and largest block at boot, after `bt_init`, after `ui_init` and at the
end, and the Bluetooth gateway prints it the moment SPP connects.

## Arduino IDE settings (CYD)

| Option | Value |
| --- | --- |
| Board | ESP32 Dev Module |
| Partition Scheme | **Huge APP (3MB No OTA / 1MB SPIFFS)** |
| Flash Size | **4MB** |
| Flash Mode | QIO |
| Upload Speed | **115200** (921600 often fails on CH340 CYD boards) |

Sketch size is large because of UI image assets (~66% of a 3 MB app partition). The default 1.3 MB partition will not fit.

### Upload tips

1. Close Serial Monitor before uploading.
2. Use Upload Speed **115200**.
3. If connect fails: hold **BOOT**, click Upload, release BOOT when `Connecting...` appears.
4. Prefer a data-capable USB cable and a direct USB 2.0 port.

## Project structure

```
car-dashboard-remastered/
├── car-dashboard-remastered.ino   # Bootstrap: display, touch, LVGL, BT
├── wemos-portal/                  # Second sketch, for the Wemos D1 mini (ESP8266)
│   ├── wemos-portal.ino           # AP, captive DNS, web server, serial link to the CYD
│   └── src/                       # web_page.h, history.*, captive_dns.*, link_proto.h
├── preview/                       # Preview das telas no navegador (python3 preview/preview.py)
└── src/
    ├── power/
    │   └── battery.*             # Li-ion sense on GPIO 35: ADC, presence, % curve
    ├── gateway/
    │   ├── bt_gateway.*          # Bluetooth Classic scan / connect / SPP I/O
    │   ├── bt_device_data.h      # Scan results and connection state
    │   ├── elm327_gateway.*      # ELM327 init, OBD2 PID polling, DTC read/clear
    │   ├── dtc_data.h            # DTC snapshot and operation state
    │   ├── dtc_describe.*        # Structural description of a DTC (SAE J2012)
    │   ├── vehicle_profile.*     # Per-car PIDs, poll cadence, boost maths
    │   └── vehicle_data.h        # Shared live gauge values
    ├── net/
    │   ├── link.*                # Serial link to the Wemos: sends state, takes DTC requests
    │   └── link_proto.h          # Wire protocol (identical copy in wemos-portal/src/)
    └── ui/
        ├── ui.c / ui.h           # UI init, UI_ENABLE_SPLASH, splash animation
        ├── ui_navigation.*       # Tap zones on the sides of the screen
        ├── ui_mock_data.*        # Gauge rendering, smoothing, max tracking, serial log
        ├── ui_statusbar.*        # Bluetooth icon and search status on lv_layer_top()
        ├── views/
        │   ├── ui_splash.*       # out of the build while UI_ENABLE_SPLASH is 0
        │   ├── ui_nanomode.*
        │   ├── ui_trackmode.*
        │   ├── ui_blelist.*
        │   ├── ui_dtc.*          # read / list / clear trouble codes
        │   └── ui_qr.*           # QR code with the Wemos network (out of the build: UI_ENABLE_WEB 0)
        └── assets/               # Backgrounds and splash, RGB565 (LVGL 9)
```

## Preview no PC

Antes de gravar no CYD dá para ver as telas no navegador:

```sh
python3 preview/preview.py
```

O preview decodifica os assets de `src/ui/assets/` e lê coordenadas, fontes e
formatações direto dos `.c` das views — detalhes em [`preview/README.md`](preview/README.md).
Ele respeita o `UI_ENABLE_SPLASH`, troca de tela pelas mesmas zonas de toque do
firmware, e na tela DTC encena a leitura e o apagamento com dados de exemplo.

O parser de DTC, o polling multi-PID, o perfil de veículo e o histórico da sessão têm teste no PC,
sem hardware:

```sh
cd preview && make -f test_dtc.mk
cd preview && make -f test_poll.mk         # respostas multi-PID do ELM327 e a escada de modos
cd preview && make -f test_recon.mk        # reconhecimento de carro novo (VIN, suporte por central, cada PID)
cd preview && make -f test_profile.mk      # plano por tela, quadros da resposta, agendador
cd preview && make -f test_bt.mk           # busca ativa: boot, dongle sem energia, queda, lista cheia
cd preview && make -f test_touch.mk        # filtro do toque resistivo
cd preview && make -f test_history.mk
cd preview && make -f test_dns.mk          # ./dist/test_dns serve 5399  +  dig @127.0.0.1 -p 5399 x.y
cd preview && make -f test_link.mk         # protocolo, e as duas copias de link_proto.h iguais
cd preview && make -f test_wire.mk         # src/net/link.cpp real contra uma serial falsa
```

## Reconhecimento de carro novo

Na primeira conexao com um carro (VIN sem arquivo na flash), o CYD faz sozinho o
levantamento que foi feito a mao no F20 (`docs/pids-f20.md`), pelo ELM327:
VIN, calibracao e nome das centrais (modo 09), os bitmaps de suporte de cada
central (`0100` a `01E0`, em broadcast com `ATH1`, para saber quem responde o
que) e cada PID suportada lida uma vez, crua e decodificada. A tela mostra o
progresso; leva de 5 a 15 s e so acontece uma vez por carro.

O VIN tambem escolhe o perfil pelo fabricante (`vp_select_for_vin`): `98M`/`WBA`
-> BMW, `9BW`/`WVW` -> VW TSI, outro -> generico.

O resultado fica em `/recon/<VIN>.txt` (LittleFS, a particao de 1 MB do "Huge
APP") e sai no serial com `[RECON]`. Para levar ao Mac, no Serial Monitor
(115200, "Nova linha"):

```
recon            imprime todos os reconhecimentos salvos
recon refazer    reconhece de novo (agora, se conectado)
recon apagar     apaga todos
```

Copie a saida para um arquivo e gere o documento:

```sh
python3 preview/recon_report.py captura.txt     # grava docs/pids-<VIN>.md
```

## Screens and navigation

```
nanomode → trackmode → etanol → blelist → dtc → (qr) → config → back to nanomode
              tap the right side: next · tap the left side: previous
```

`qr` only exists with `UI_ENABLE_WEB 1` (off while the Wemos board is out).

- **etanol** — ethanol percentage from PID `0x52`, with a 0–100 bar and the fuel class (GASOLINA / MISTURA / ETANOL).
- **config** — backlight brightness (PWM on `TFT_BL`, 5–100 %) and a switch that turns panel and touch 180° together, for a CYD mounted upside down. Both apply immediately and are kept in NVS (`src/display/display.cpp`); brightness is written on slider release, not on every step. Dragging a slider never changes screen.

### Touch and navigation

A swipe asks a resistive panel for firm pressure along the whole drag. Pressure wavers, the touch "lifts" halfway, and the distance never reaches the threshold, so swipe is gone. One tap changes screen, it counts the moment the finger lands, and the screen changes with no animation.

- **Gauge screens** (nanomode, trackmode, etanol) have nothing else to touch, so the whole screen is the button: left half goes back, right half goes forward. It can be hit without looking.
- **Screens with controls** (blelist, dtc, config) use a strip on each side, `NAV_EDGE_W` = 36 px wide, stopping above the DTC buttons (`NAV_EDGE_H`). The bezel guides the finger.
- The zones live on `lv_layer_top()`, above every screen. Modal layers created later (clear-DTC confirmation, car recognition) sit above them and block navigation until answered.

Two causes of lost touches were fixed underneath:

- **No IRQ pin.** With `tirqPin` set, `XPT2046_Touchscreen::update()` stops reading once pressure drops below 75 and only resumes on the next falling edge, which does not happen while the finger is still down. The touch vanished until the finger lifted and pressed again. The panel is now polled every `TOUCH_READ_MS` = 10 ms (LVGL's default is 33, long enough to miss a quick tap); its SPI bus is separate from the display's.
- **`touch_filter`** (`src/display/`). A touch starts after 2 consecutive readings with pressure, using the settled coordinate (the first sample can land far from the finger, and would hit a side zone), and ends after 3 without, so a pressure dip no longer reads as a release.

The display still uses **DMA with two 16-line buffers** (`LCD_USE_DMA` in the `.ino`): `pushPixelsDMA` returns at once and LVGL draws the next band into the other buffer while the SPI sends this one. `tft.dmaWait()` runs before `setAddrWindow`, since changing the address window mid-transfer would corrupt the screen; `tft.startWrite()` keeps the display's chip select low for good (touch is on the other SPI host). The refresh period is 16 ms instead of LVGL's default 33, set on the display's refresh timer in the `.ino` rather than in the shared `lv_conf.h`. If the panel ever shows bands or misplaced blocks, `LCD_USE_DMA 0` brings back the blocking single-buffer path. Backgrounds are **RGB565** (opaque: a straight line copy, never blended).

### Bluetooth search

At power-on, and whenever there is no connection, `bt_gateway` alternates with no time limit: connect straight to the last address, then a 12.8 s search by name, then again. The CYD powers up with the car and the dongle may get power later, and a link can drop on the road. The status bar shows `Buscando`, `Conectando`, `Iniciando` or `Sem resposta`, and only the icon once everything is up; the screen stays usable during the search.

The target name and the last address are kept in NVS. With nothing saved it looks for `OBDII`, accepting spellings such as `OBD-II`, `OBD II`, `OBD2` and suffixes like `OBDII_A1B2` (`bt_match.c`). Connecting to another device from **blelist** makes it the new target. A device that shows up without a name in the search (`Device N`) cannot be matched by name: tap it once and its address is what gets remembered.

A Bluetooth link does not mean the car is answering. If the ELM327 init fails (ignition just turned on, ECU waking up, engine cranking), the status bar shows `Sem resposta` and the init retries by itself, from every 2 s up to every 30 s, so a parked car's bus can still go to sleep. A session that was working and goes 5 s without a reading starts over. A poll mode that has proven itself (10 good replies in a row) does not step down on silence: only the first replies in a mode count as evidence against it.

The firmware never uses `SerialBT.connect(name)`. When it fails, the library keeps the name and refuses every later `discoverAsync` until a connect by address, so one failure at boot used to stop the search for good, on top of holding the connect task for up to 32 s.

On **blelist**, tap a device to connect. The active connection is highlighted in green.

### Splash

`#define UI_ENABLE_SPLASH 0` in `src/ui/ui.h` takes the splash out of the build: `ui_splash.c`, its image asset and the fade animation are wrapped in `#if UI_ENABLE_SPLASH`, so the code stays in the tree but nothing reaches the binary (verified: no splash symbols in the ELF). Boot goes straight to nanomode. Set it to `1` to bring it back; it can also be forced from the build with `-DUI_ENABLE_SPLASH=1`.

### Status bar

A single Bluetooth icon on LVGL's `lv_layer_top()` — drawn over every screen, never intercepting touch — shown top-right while the ELM327 is connected and hidden otherwise. No background: the top of every screen is black (the gradient strip was removed from the nanomode background). With margin 0 the Montserrat 12 symbol ink ends at row 13 and trackmode's top-right gauge digits (Montserrat 28) start at row 15, so they never overlap.

### DTC

The **dtc** screen reads, lists and clears diagnostic trouble codes. The ELM327 work happens in the polling task (it owns the serial link); the screen only requests and displays.

- **Read** (only when the user taps **Ler** — opening the screen never starts a read): MIL status and count (`01 01`), stored (`03`), pending (`07`) and permanent (`0A`) codes, plus the freeze frame (`02`) of the first stored code. The response parser handles CAN (count byte per ECU) and K-line (three pairs per line) — detected with `ATDPN` — and multi-frame answers.
- **Clear** (mode `04`) asks for confirmation first: it also wipes the freeze frame and the readiness monitors, and should be done with the ignition on and the engine off. The result is shown on screen — accepted (`44`), refused (`7F 04 xx`; NRC `0x22` usually means the engine is running) or no response — and the codes are read again right after. It is only enabled when there is something to clear; permanent codes do not go away with mode `04`.
- Each code gets a **structural description** from `dtc_describe.c` (SAE J2012): system, SAE-generic vs manufacturer-specific, powertrain subsystem, and the misfiring cylinder for `P0300`–`P0312`. There is no text table — the ELM327 only returns the code, and a table would cost 40–60 KB of flash.
- DTC reads are on demand only; there is no periodic read, to keep the radio quiet.

### Phone access

> **Out of the build.** `#define UI_ENABLE_WEB 0` in `src/ui/ui.h` takes the **qr** screen out of the
> navigation and the binary and leaves the serial link to the Wemos uninitialised; the code and the
> `wemos-portal/` sketch stay in the tree. Set it to `1` (or build with `-DUI_ENABLE_WEB=1`) to bring
> it back — both variants compile. The preview honours the flag.

```
 ELM327 ──Bluetooth──▶ CYD ──── serial 115200 ────▶ Wemos D1 mini ──Wi-Fi──▶ phone
                      gauges, polling              AP, web page, history
                      ◀──── read / clear DTC ─────
```

**Wiring** (3.3 V logic on both sides, no level shifter):

| CYD — connector CN1 | Wemos D1 mini |
| --- | --- |
| GPIO 27 (TX) | D7 / GPIO13 (RX) |
| GPIO 22 (RX) | D8 / GPIO15 (TX) |
| GND | GND |

GPIO 27 and 22 are the only free pins on the CYD: the display takes 2, 12–15 and 21, touch 25, 32,
33, 36 and 39, the battery sense 35, and Serial2's default pins would land on the RGB LED. Power the
Wemos from **5 V** (its 5V pin or USB), not from the CYD's 3.3 V: Wi-Fi draws 300–400 mA peaks and
would brown out the CYD's regulator. D8/GPIO15 must be low at the Wemos boot; its on-board 10 kΩ
pull-down wins over the ESP32's weak RX pull-up. The Wemos keeps its USB port for flashing: the serial
is moved to D7/D8 with `Serial.swap()` only after boot, and its debug log goes to D4 (`Serial1`).

**Protocol** (`link_proto.h`, the same file in both sketches; `test_link` checks they are identical).
One text line per frame, `<type><content>*<CC>\n`, `CC` = XOR of type+content in two upper-case hex
digits; a line that fails the check is dropped whole, so a flipped bit on the wire is a lost update,
never a wrong number on the phone (all 87 single-bit flips of a sample frame are caught).

| Frame | Direction | Content | When |
| --- | --- | --- | --- |
| `S` | CYD → Wemos | JSON of `/api/state`, served verbatim | every 250 ms |
| `G` | CYD → Wemos | sample for the history chart, integers at a fixed scale, `-` for no reading | every 250 ms |
| `D` | CYD → Wemos | JSON of `/api/dtc` | when it changes, every 15 s anyway (a frame lost on the wire is not lost for good), and when the Wemos (re)appears |
| `W` | Wemos → CYD | SSID, password, URL, phones connected | every 2 s |
| `R` / `X` | Wemos → CYD | read / clear trouble codes | on a button in the page |

`R` and `X` go through the same checks as the on-device DTC screen: only with the ELM327 ready and
idle, and clear only when there is a stored or pending code. Otherwise a request made with the
adapter disconnected would sit in the gateway and fire on the next connection — a clear included.
The CYD's frames are written as a stream, with the XOR computed piece by piece; `test_wire` compiles
the real `link.cpp` against a fake serial and checks every frame the way the Wemos does (checksum,
valid JSON, NaN as `null`, the DTC list sent only on change, the request guards, corrupted and
oversized lines ignored). A state frame is ~360 bytes and a worst-case DTC list (36 codes) ~4.6 KB,
within the Wemos buffers (1 KB and 5 KB).

**On the phone.** The **qr** screen shows the Wemos network as the Wemos announces it, as a QR code in
the standard `WIFI:T:WPA;S:…;P:…;;` form that Android and iPhone cameras read natively; with no `W`
for 3 s it says the Wemos is not answering and hides the code. The SSID and password are derived from
the Wemos MAC, so the QR stays valid across reboots. The Wemos answers every DNS `A` lookup with its
own address (`captive_dns.c`) and every unknown path with a 302 to the page, so the phone's
connectivity check opens the page by itself. The page is served from PROGMEM and is fully
self-contained (no CDN — the access point has no internet). If the CYD stops talking, `/api/state`
answers `"cyd":false` and the page shows *painel sem resposta* instead of stale numbers as if live.

The Wemos keeps its own history from the `G` frames — 300 samples × 2 s, packed as `int16` — and
starts it over when a new session begins on the CYD, but keeps it when the session ends: parked is
when you want to look back.

**One request at a time.** The web server serves one client at a time and closes every connection,
and its listen backlog is small. The page therefore never has more than one request open: it asks
for `/api/state` 350 ms after the previous answer arrived (the CYD sends a new state every 250 ms,
so the phone follows the panel at roughly 2–3 updates per second), fetches `/api/history` every
5 s in the same chain, and queues the DTC buttons into it. Every request has a timeout, failures back
off (up to 5 s), and *sem conexão* only appears after three failures in a row. Polling stops while
the phone screen is off. A queued DTC action that fails is retried, but anything older than 15 s is
dropped, so a confirmed *Apagar* can never run minutes later. Tested against a server that delays up
to 1.2 s and drops 15 % of requests: one open request at most, no false *sem conexão*, every click
delivered in 3–6 s.

**Flashing the Wemos:** open `wemos-portal/wemos-portal.ino`, board *LOLIN(WEMOS) D1 R2 & mini*, upload
over USB. Or: `arduino-cli compile -u -p <port> -b esp8266:esp8266:d1_mini wemos-portal`.

## OBD2 gauges

| Gauge | Views | PID | Conversion |
| --- | --- | --- | --- |
| Lambda | nano, track | `0x44` / `0x34` / `0x24` (fallback chain) | `(A×256+B) / 32768` |
| Water temp (°C) | nano | `0x05` | `A − 40` |
| Battery (V) | nano, track | `0x42` | `(A×256+B) / 1000` |
| Boost (bar) | track | `0x0B` (MAP) − `0x33` (baro) | `(MAP − baro) / 100` |
| Comb pressure (bar) | track | `0x23`, fallback `0x59` | `(A×256+B) / 10` |
| IAT (°C) | track | `0x0F` | `A − 40` |
| Oil temp (°C) | track | `0x5C` | `A − 40` (unavailable when the DME does not publish it) |

ELM327 init sequence: `ATZ`, `ATE0`, `ATL0`, `ATS0`, `ATH0`, protocol from the
vehicle profile, then `0100` to confirm ECU response, `ATDPN` and the supported
PID discovery.

### Poll cadence

What limits the refresh rate is the number of exchanges on the serial link, not the number of PIDs: measured on the F20 over ENET, 1 or 6 PIDs in one request both take ~30 ms at the DME. So:

- **What is on screen goes in every request.** The UI tells the gateway which metrics the active screen shows (`elm327_set_screen_metrics`, derived from the labels themselves), and `vp_split_for_screen` puts those PIDs in every request, lambda first. The rest shares the remaining slots in rotation, so trackmode's session maxima keep updating from other screens. Multi-PID keeps one slot free for that rotation.
- **The response count matches the response.** The ELM327 counts lines, and each frame of a multi-frame reply is a line, so the digit at the end of a request is the number of CAN frames that request returns (`vp_response_frames`). Asking for `1` on a 3-frame reply cut it at the first frame, and the firmware then gave up on the count for the session, waiting out the adapter's timeout on every request from then on.
- **Only the DME answers.** The gateway tries the physical header (`ATSH7E0`), then broadcast with a receive filter (`ATCRA7E8`), and only then broadcast from every ECU. The transmission also publishes coolant and voltage, and with headers off (`ATH0`) nothing tells the replies apart: the last one would end up on the gauge. DTC reads and car recognition drop the filter, since they need every ECU.

The polling task runs at FreeRTOS priority **2**, above the Arduino `loopTask`
(priority 1) that carries LVGL and, with the portal up, the HTTP serving. It
spends nearly all its time blocked in `vTaskDelay` inside `read_response`, so it
costs no CPU — it just stops waiting behind the UI to make the next exchange.

### Smoothing

A few readings per second written straight to the labels makes the panel step
from value to value and look stuck, even though it is showing everything the car
has to give. `ui_mock_data.c` eases each displayed value toward the last reading
on the 16 ms tick (`SMOOTH_ALPHA`, time constant ≈47 ms, 95 % of the way in ≈140 ms):
same information, continuous reading. The first sample of a session snaps instead of ramping, so a hot engine
does not spend seconds climbing from zero. Session maxima are **not** smoothed —
a peak is a moment that happened, not a quantity that varies. Because rendering
now runs at 60 Hz rather than only on new data, each label caches its last string
and skips `lv_label_set_text` when nothing changed.

## Vehicle profile

`src/gateway/vehicle_profile.{h,c}` holds what changes from car to car: the
ELM327 protocol command and, per gauge, the acceptable PID sources in order of
preference. The active profile is **BMW 120i F20 LCI (B48)**; build with
`-DVEHICLE_PROFILE_GENERIC` for the previous generic behaviour.

| Profile | Protocol | Notes |
| --- | --- | --- |
| BMW 120i F20 LCI (B48) | `ATSP6` — ISO 15765-4 CAN 11 bit, 500 kbps (OBD pins 6/14) | fixed protocol skips the `ATSP0` search, which costs seconds on F-series |
| Generic (OBD2) | `ATSP0` | lets the adapter probe |

At session start the gateway reads the supported-PID bitmaps (`0100`, `0120`,
`0140`) and polls **only** what the ECU declares. Two consequences:

- a PID the car does not publish no longer costs one round per cycle forever;
- oil temperature is no longer estimated from water temperature. The old
  `water + 10 °C` fallback put an invented number on the gauge; now the gauge
  stays empty, which is the truth. If your car does not answer `0x5C`, the value
  exists in BMW's UDS (header `6F1`, DME target `12`, service `0x22`) and the DID
  has to be discovered on the car itself — there is no guess in the code.

Boost uses barometric pressure (`0x33`) when the ECU publishes it, so the reading
stays honest at altitude; without it the firmware falls back to 101.325 kPa
(sea level), as before.

The serial log prints the decision on connect:

```
[ELM327] Perfil BMW 120i F20 LCI (B48): 6 PIDs, barometro lido
```

Polling runs in a FreeRTOS task. The UI reads `vehicle.gauges` and refreshes only when `data_rev` changes.

## Serial monitor

Baud rate: **115200**.

Example output:

```
[BT] Ready (Classic SPP master)
[BT] Found: OBDII (xx:xx:xx:xx:xx:xx) -45dBm
[BT] Connected to OBDII
[ELM327] Initializing...
[ELM327] Ready
[OBD2] Session started
[OBD2] boost=0.85 max=1.20 | comb=3.50 max=6.10 | iat=42 max=55 | oil=95 max=102 | lambda=0.987 max=1.050 | batt=13.8 max=14.1 | cool=90
```

Gauge logs print about once per second while a session is active.

## Usage

1. Flash the sketch with the settings above.
2. Power it up with the dongle in the car: it finds `OBDII` and connects by itself, and does the same at every restart.
3. Wait for the status text to clear (`[ELM327] Ready` on serial, a few seconds).
4. Tap the sides of the screen to change view; gauges update from live OBD2 data.

To use a dongle with another name, connect to it once from **blelist**.

Without a connection, all gauges show `00`. Max values reset when the Bluetooth session ends.

The phone page is out of the build (`UI_ENABLE_WEB 0` in `src/ui/ui.h`). With it set to `1` and the
Wemos wired and flashed, go to **qr**, point the camera at the code, and the page opens.

## Notes and limitations

- Uses **Bluetooth Classic SPP**, not BLE. Most cheap ELM327 dongles are Classic.
- Default pairing PIN is `1234` (`bt_gateway.cpp`). Change it if your adapter uses another PIN.
- One PID is requested at a time; update rate depends on the adapter and ECU, which is the real ceiling
  on how "live" the gauges can be — not the radio.
- The web page needs the Wemos D1 mini: on the CYD alone, Wi-Fi and Bluetooth Classic did not fit
  together in memory nor share the radio well enough (see *Why the Wi-Fi lives on a second board*).
- The two boards sit centimetres apart on 2.4 GHz. Bluetooth's frequency hopping normally steers
  around the Wi-Fi channel; if the link misbehaves, move the boards a few centimetres apart.
- Clearing trouble codes is reachable from the web page. The access point is WPA2 with a per-device
  password and is always on, so anyone with that password (or a photo of the QR) can reach it while
  the car is on; the CYD still only accepts a clear with the ELM327 ready and codes to clear.
- The CYD's audio amplifier (LTK8002D, SPEAK connector) is fed from GPIO 26. The project plays no
  sound, but `setup()` drives GPIO 26 LOW as its first step: left floating, the amplifier input picks
  up noise from the display SPI and Bluetooth, amplifies it continuously and gets hot. The amplifier
  stays powered (a few mA quiescent); if it still runs hot with GPIO 26 tied and nothing on SPEAK,
  the cause is in the hardware.
- Oil temperature PID `0x5C` is not supported on all vehicles (e.g. some VAG ECUs).
- UI assets are large; keep **Huge APP** partition selected.
- UI text is ASCII-only: LVGL's built-in Montserrat fonts have no accented glyphs.

## License

Add a license of your choice if you publish this repository.
