# PIDs OBD-II — VW up! TSI (EA211)

Primeiro levantamento automatico do CYD pelo ELM327 (`src/gateway/obd_recon.cpp`),
em 2026-10-29: broadcast, cabecalhos ligados, cada PID suportada lida uma vez,
motor em marcha lenta e quente. As tabelas abaixo sao do `preview/recon_report.py`.

- **VIN:** nao lido (ver "Adaptador" abaixo). O arquivo saiu como `SEM_VIN` e o
  firmware ficou no perfil padrao (BMW); o perfil aqui foi corrigido a mao.
- **Protocolo:** 6 (ISO 15765-4, CAN 11 bit 500 kbps).
- **Centrais:** so o motor (`7E8`) responde em broadcast. Enderecado direto (`7E0`),
  nem ele: o init caiu para broadcast.
- **Duracao:** 6,1 s, 37 PIDs.

## O que o polling ao vivo mostrou (mesmo dia)

| Grandeza | PID | Faixa vista | Observacao |
|---|---|---|---|
| Sonda lambda | `0x34` | 0,92 a 1,84 | acima de 1 nas desaceleracoes; 0xFFFF (corte) e descartado |
| Turbo | `0x0B` − `0x33` | −0,76 a **1,54 bar** | **1,54 e o teto do `0x0B`** (255 kPa absolutos): o carro passa disso e a leitura trava |
| Pressao de combustivel | `0x23` | 80 a 255 bar | injecao direta; ~82 bar em marcha lenta |
| Agua | `0x05` | 90 a 99 C | |
| Admissao | `0x0F` | 47 a 58 C | |
| Bateria | `0x42` | 12,8 a 13,9 V | "sem resposta" no levantamento, mas responde no polling |
| Etanol | `0x52` | 100 % | bate com o tipo de combustivel `0x51` = 3 (etanol) |
| Oleo | — | — | **nao publicado** (`0x5C` fora do bitmap) |

- **Turbo acima de 1,54 bar:** a `0x70` (pressao de turbo dedicada, 2 bytes) nao e
  publicada. O caminho que sobra sao os blocos de medicao da VW (UDS `0x22` na
  central do motor), fora do OBD2 padrao.
- **Oleo:** mesmo caso: so pelos canais proprios da VW, se existir.
- **"Sem resposta" no levantamento** (`04`, `06`, `0C`, `15`, `42`, `43`, `49`,
  `4A`, `4C`, `52`): o timeout adaptativo cortava respostas lentas. `42` e `52`
  responderam no polling. O reconhecimento agora usa timeout fixo e uma segunda
  tentativa.

## Adaptador

O ELM327 usado nao recebe resposta em varios quadros CAN (ISO-TP multi-frame):
os pedidos multi-PID e o VIN (`0902`) voltaram vazios. O polling desceu para
"agrupado" (resposta de um quadro so) e depois "um por vez", a ~7 pedidos/s.
O firmware agora tenta o flow control manual (`ATFCSM1`) quando o VIN falha e
usa a contagem de respostas tambem nesses modos (so o `7E8` responde).

## Centrais que responderam

| Central | PIDs suportadas |
|---|---|
| `7E8` (motor) | 37: 01 03 04 05 06 07 0B 0C 0D 0E 0F 11 13 15 1C 1F 21 23 2E 2F 30 31 33 34 3C 41 42 43 44 45 46 47 49 4A 4C 51 52 |

## Para o painel

| Gauge | PID que o carro oferece | Valor lido |
|---|---|---|
| Sonda lambda | `0x34` | 1.000 lambda, -0.01 mA |
| Temperatura da agua | `0x05` | 90 C |
| Tensao da bateria | `0x42` | sem resposta |
| Pressao do turbo (MAP - baro) | `0x0B` | 32 kPa |
| Pressao barometrica | `0x33` | 101 kPa |
| Pressao de combustivel | `0x23` | 81.3 bar |
| Temperatura de admissao | `0x0F` | 47 C |
| Temperatura do oleo | **nao publicada** (procurada: 0x5C) | — |
| Etanol no combustivel | `0x52` | sem resposta |

Tambem publicadas, ainda sem uso no firmware:

- `0x44` — Lambda comandado (alvo da central, nao leitura da sonda): 1.000 lambda
- `0x15` — Sonda pos-catalisador: sem resposta

## Todas as PIDs

| PID | Central | Nome | Valor | Bytes |
|---|---|---|---|---|
| `0x01` | `7E8` (motor) | Status dos monitores (MIL, DTCs) | MIL apagada, 0 DTC(s) | `00070000` |
| `0x03` | `7E8` (motor) | Status do sistema de combustivel | — | `0200` |
| `0x04` | — | Carga calculada | sem resposta | — |
| `0x05` | `7E8` (motor) | Temperatura da agua | 90 C | `82` |
| `0x06` | — | Trim curto, banco 1 | sem resposta | — |
| `0x07` | `7E8` (motor) | Trim longo, banco 1 | -2.3 % | `7D` |
| `0x0B` | `7E8` (motor) | Pressao no coletor (MAP) | 32 kPa | `20` |
| `0x0C` | — | Rotacao | sem resposta | — |
| `0x0D` | `7E8` (motor) | Velocidade | 0 km/h | `00` |
| `0x0E` | `7E8` (motor) | Avanco de ignicao | 3.5 graus | `87` |
| `0x0F` | `7E8` (motor) | Temperatura de admissao (IAT) | 47 C | `57` |
| `0x11` | `7E8` (motor) | Borboleta | 11.0 % | `1C` |
| `0x13` | `7E8` (motor) | Sondas O2 presentes | — | `03` |
| `0x15` | — | Sonda O2 banda estreita | sem resposta | — |
| `0x1C` | `7E8` (motor) | Norma OBD do veiculo | codigo 29 | `1D` |
| `0x1F` | `7E8` (motor) | Tempo desde a partida | 1074 s | `0432` |
| `0x21` | `7E8` (motor) | Distancia com MIL acesa | 0 km | `0000` |
| `0x23` | `7E8` (motor) | Pressao do rail (injecao direta) | 81.3 bar | `032D` |
| `0x2E` | `7E8` (motor) | Purga do canister | 4.3 % | `0B` |
| `0x2F` | `7E8` (motor) | Nivel de combustivel | 13.3 % | `22` |
| `0x30` | `7E8` (motor) | Aquecimentos desde o apagamento | 22 | `16` |
| `0x31` | `7E8` (motor) | Distancia desde o apagamento | 156 km | `009C` |
| `0x33` | `7E8` (motor) | Pressao barometrica | 101 kPa | `65` |
| `0x34` | `7E8` (motor) | Sonda O2 banda larga (lambda) | 1.000 lambda, -0.01 mA | `7FFF7FFD` |
| `0x3C` | `7E8` (motor) | Temperatura do catalisador | 277.8 C | `0C6A` |
| `0x41` | `7E8` (motor) | Status dos monitores neste ciclo | — | `00070000` |
| `0x42` | — | Tensao do modulo | sem resposta | — |
| `0x43` | — | Carga absoluta | sem resposta | — |
| `0x44` | `7E8` (motor) | Lambda comandado | 1.000 lambda | `8000` |
| `0x45` | `7E8` (motor) | Borboleta relativa | 0.4 % | `01` |
| `0x46` | `7E8` (motor) | Temperatura ambiente | 25 C | `41` |
| `0x47` | `7E8` (motor) | Borboleta absoluta B/C | 11.0 % | `1C` |
| `0x49` | — | Pedal do acelerador D/E/F | sem resposta | — |
| `0x4A` | — | Pedal do acelerador D/E/F | sem resposta | — |
| `0x4C` | — | Atuador da borboleta comandado | sem resposta | — |
| `0x51` | `7E8` (motor) | Tipo de combustivel | codigo 3 | `03` |
| `0x52` | — | Etanol no combustivel | sem resposta | — |

