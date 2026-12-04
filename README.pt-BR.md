# tab5-agc

[English](README.md) · **Português**

![Teste das lâmpadas (V35E) no Tab5](docs/lamp_test.png)

O computador de bordo da Apollo 11 (Apollo Guidance Computer, AGC) rodando no
[M5Stack Tab5](https://docs.m5stack.com/en/core/Tab5) (ESP32-P4), com um DSKY
de toque.

O software de voo é o código original do MIT/Instrumentation Lab que o
[chrislgarry/Apollo-11](https://github.com/chrislgarry/Apollo-11) deixou
famoso: **Comanche055** (Módulo de Comando) e **Luminary099** (Módulo Lunar).
O emulador da CPU vem do projeto
[Virtual AGC](https://github.com/virtualagc/virtualagc) (yaAGC).

| | |
|---|---|
| ![V16N36E, relógio da missão](docs/mission_clock.png) | ![Comanche055, Módulo de Comando](docs/comanche.png) |
| `V16N36E`: o relógio da missão conta em R3 (Luminary099) | o mesmo no Comanche055 |
| ![Menu Ajuda](docs/menu.png) | ![Sobre](docs/about.png) |
| menu Ajuda | Sobre |

Capturas tiradas do próprio framebuffer do Tab5 pela serial USB.

## Começo rápido

1. Rode `./scripts/phase1.sh` num Mac ou Linux: ele monta as ropes em
   `build/` (`Luminary099.bin`, `Comanche055.bin`, 73.728 bytes cada).
2. Copie as duas para o cartão SD do Tab5 como `/agc/Luminary099.bin` e
   `/agc/Comanche055.bin`.
3. No Tab5 Hub, abra **Apollo AGC** e digite `VERB 3 5 ENTR` (teste das
   lâmpadas) ou `VERB 1 6 NOUN 3 6 ENTR` (relógio da missão).

Sem o hub, `firmware/` é um app avulso com as duas ropes embutidas (veja a
fase 2).

## Situação

| Fase | O quê | Situação |
|---|---|---|
| 1 | Compilar yaYUL + yaAGC no Mac, montar as duas ropes, conferir, teste do DSKY sem tela | pronta |
| 2 | Portar o núcleo da CPU do yaAGC (`agc_engine.c`) para um app do Tab5, canais de E/S como chamadas diretas | pronta |
| 3 | Ritmo em tempo real no FreeRTOS (ciclo de memória de 11,7 µs, TIME3–TIME6, interrupções) | pronta |
| 4 | Janela do DSKY no estilo Windows 95 para o Tab5 Hub, teclado de toque, lâmpadas | pronta |
| 5 | Ropes no cartão SD (`/sd/agc/`), escolha CM/LM | pronta (na janela do hub) |
| 6 | Teste no aparelho: V35E, V16N36E, P00 | pronta: serial, teclado de toque, menus |

## Fase 1

```bash
./scripts/phase1.sh
```

Precisa de git, um compilador C, make e Python 3. O script:

1. Baixa commits fixos do Virtual AGC (esparso: `yaYUL`, `yaAGC`, `Tools`,
   `Comanche055`, `Luminary099`) e do chrislgarry/Apollo-11 em
   `third_party/` (fora do repositório).
2. Compila o montador yaYUL, o emulador yaAGC e o `oct2bin`.
3. Monta Comanche055 e Luminary099 e compara cada rope, byte a byte, com a
   imagem refeita a partir do dump octal da core rope física
   (`*.binsource`). As duas batem.
4. Roda `tools/dsky_test.py`, um DSKY sem tela que fala o protocolo de socket
   do yaAGC: inicia a rope, digita `V35E` (teste das lâmpadas, todo dígito
   tem de mostrar 8) e `V16N36E` (relógio da missão, R3 tem de avançar).
5. Grava `build/diff-*.txt`, comparando o código do chrislgarry/Apollo-11 com
   o fonte revisado do Virtual AGC (veja abaixo).

Resultado no macOS (Apple clang 21):

```
== Comanche055
rope matches physical dump: 2ba31de9291cd10fb351a64d261bae8514a1cb75b4651bfa6a135dfa821a2d79
PASS V35E shows 88 in PROG/VERB/NOUN
PASS V35E shows +88888 in R1-R3
PASS V16N36E selected
PASS clock R3 (centiseconds) advances
== Luminary099
rope matches physical dump: 1f5326e038de5b741b2f27b01ec949dbd688cf1906994e997402587c8628f40e
PASS V35E shows 88 in PROG/VERB/NOUN
PASS V35E shows +88888 in R1-R3
PASS V16N36E selected
PASS clock R3 (centiseconds) advances
```

### Qual fonte é montado

O fonte do chrislgarry/Apollo-11 **não** monta como está. É uma cópia antiga
da transcrição do Virtual AGC:

- O `MAIN.agc` do Luminary099 inclui `LAMBERT_AIMPOINT_GUIDANCE.agc` e
  `TRIM_GIMBAL_CNTROL_SYSTEM.agc`, que não existem no repositório com esses
  nomes; o yaYUL acusa uns 2.500 erros fatais.
- O Comanche055 falha num símbolo definido mais de uma vez.
- Sem contar comentários, o código difere da transcrição revisada em 86
  pontos (Comanche055) e 100 pontos (Luminary099). Exemplos: `POOHCHK` x
  `P00HCHK`, `DELTATOK` x `DELTAOK`, `CA 0` x `CAF 0`.

Por isso as ropes saem da cópia do Virtual AGC dos mesmos programas, que dá
imagens idênticas, bit a bit, às core ropes que voaram. O repositório
Apollo-11 fica como referência e `tools/codediff.py` documenta cada diferença.

## Fase 2

O núcleo da CPU do yaAGC roda sem o servidor de socket. `core/` tem:

- `yaAGC/agc_engine.c`, `agc_engine.h`, `yaAGC.h`: sem mudanças em relação
  ao Virtual AGC (commit fixo, veja `scripts/phase1.sh`).
- `agc_port.c`: os ganchos de periféricos que o yaAGC espera
  (`ChannelOutput`, `ChannelInput`, ...) como chamadas diretas. Carrega uma
  imagem de rope, faz um início limpo como `yaAGC --no-resume`, espelha o
  superbanco no canal 7, enfileira teclas do DSKY e as entrega como
  KEYRUPT1, e segura o PRO no canal 032.
- `dsky.c`: remonta o DSKY (PROG, VERB, NOUN, R1–R3, lâmpadas) a partir dos
  canais de saída 010, 011 e 0163.

Teste no computador (depois da fase 1):

```bash
./scripts/phase2_host.sh
```

Nas duas ropes ele digita `V35E` (todo dígito 8, lâmpadas acesas), `RSET`,
`V16N36E` (o relógio em R3 tem de avançar 300 cs em 3 s de tempo do AGC) e
`V37E00E` (PROG 00). Tudo passa; o Mac roda o núcleo umas 500 vezes mais
rápido que o AGC de verdade.

### Firmware do Tab5

`firmware/` é um app PlatformIO para o Tab5 Hub, compilado como os outros
apps do hub (pioarduino 55.03.35, M5GFX, M5Unified). As duas ropes são
embutidas a partir de `build/` na compilação.

```bash
cd firmware
pio run            # precisa de Python 3.10–3.13; com 3.14: uvx --python 3.12 --from platformio --with pyyaml pio run
```

Copie `.pio/build/tab5/firmware.bin` para o cartão do hub como
`/firmwares/agc.bin`, ou grave direto em `ota_0` para desenvolvimento:

```bash
esptool.py --chip esp32p4 write_flash 0x710000 .pio/build/tab5/firmware.bin
```

(e aponte o `otadata` para `ota_0`; para voltar ao hub, apague o `otadata`).

A CPU roda numa tarefa própria do FreeRTOS, no ritmo do relógio do AGC
(85.333 ciclos de memória por segundo). A tela mostra o DSKY: painel de
lâmpadas, display EL com dígitos de 7 segmentos e o teclado de 19 teclas (o
PRO fica pressionado enquanto se toca). O mesmo DSKY está na serial USB
(115200 baud):

| Serial | Ação |
|---|---|
| `V N E C R K + - 0`–`9` | VERB, NOUN, ENTR, CLR, RSET, KEY REL, teclas |
| `P` | PRO pressionado por 0,5 s |
| `Z` | PRO pressionado por 3 s (liga/desliga o standby, quando o P06 deixa) |
| `?` | imprime o DSKY |
| `S` | desde o último `S`: velocidade, CPU ocupada, maior intervalo entre passos, maior passo, atrasos |
| `T` | relógio da missão (TIME2:TIME1, centésimos) e o uptime do Tab5 |
| `!L` / `!C` | reinicia com Luminary099 (LM) / Comanche055 (CM) |
| `q` | volta ao hub |

Cada mudança no display sai como uma linha `DSKY ...`.

No Tab5 (04/12/2026, Luminary099): sem freio, o núcleo roda 6,8 vezes mais
rápido que o AGC real, então a tarefa no ritmo certo fica ocupada uns 15% do
tempo. Pela serial, `V35E` acende todas as lâmpadas e dígitos, `V16N36E`
conta R3 em 100 centésimos por segundo de relógio, `V37E00E` escolhe o P00 e
`S` mostra 1,000x tempo real, sem atrasos.

## Fase 3

A tarefa da CPU acorda a cada tick do FreeRTOS (1 ms, `vTaskDelayUntil`) e
roda os ciclos de memória devidos desde o último passo, uns 85 por passo. A
conta segue o `esp_timer`, não o tick, então um passo atrasado só deixa o
seguinte mais longo; se o núcleo ficar mais de 250 ms para trás, ele pula
adiante e conta um atraso. Os timers do AGC (TIME1–TIME6), interrupções, o
pisca do DSKY e o tempo das teclas saem todos da contagem de ciclos, então
seguem o mesmo relógio.

Em standby o painel EL apaga (canal 0163, bit 10) e só o STBY fica aceso.

Medido no Tab5 (Luminary099), pela serial:

- Passos: maior intervalo entre dois passos 1,01 ms, maior passo
  0,16–0,31 ms, tarefa ocupada 12–15%, sem atrasos.
- Pisca de V/N: `V37E` pisca o VERB com período de 1,29 s, uns 0,33 s
  apagado (o AGC usa 1,28 s, 75% aceso).
- Standby: `V37E06E` (P06), depois `Z`: STBY aceso, EL apagado; outro `Z`
  acorda.
- Relógio: em 900 s de relógio do Mac o relógio da missão (`T`) avançou
  900,02 s, exatamente o uptime do Tab5; os 16 ppm que sobram são o cristal
  do Tab5 contra o relógio do Mac. Tarefa ocupada 15%, maior passo 0,16 ms,
  nenhum atraso em 15 minutos.

## Fase 4: a janela no Tab5 Hub

`hub/` tem a parte do hub: `src/agc95.cpp` e `agc95.h` (a janela),
`src/icons95_agc.h` (ícones do DSKY, desenhados por
`tools/make_agc_icon.py`). Compilam dentro do Tab5 Hub, cujo kit Windows 95
(`gfx.h`, `win95.h`, `ui95.h`) eles usam; o hub puxa o núcleo da CPU deste
repositório como biblioteca PlatformIO (`library.json` na raiz):

```ini
lib_deps = https://github.com/eliel9012/tab5-agc.git#<commit>
```

O "Apollo AGC" abre pelo lançador ou pelo menu Iniciar. A janela é o DSKY:
painel de lâmpadas, display EL, teclado de toque de 19 teclas (PRO
pressionado enquanto se toca), menus Arquivo (Reiniciar, Sair), AGC
(Luminary099 / Comanche055, teste das lâmpadas `V35E`, relógio da missão
`V16N36E`) e Ajuda (Sobre), e uma barra de status com a rope, o tempo da
missão, a velocidade, a carga da CPU e os atrasos. O teclado físico também
digita teclas do DSKY (`V N E C R K + -` e dígitos, Enter = ENTR).

O núcleo fica na PSRAM (uns 100 KB), não na RAM interna: o hub precisa dela
para o DMA do cartão SD e do Wi-Fi. Ele só roda com a janela aberta, numa
tarefa no núcleo 0 com o ritmo da fase 3.

As ropes vêm do cartão SD, 73.728 bytes cada, como a fase 1 monta:

```
/sd/agc/Luminary099.bin    Módulo Lunar (padrão)
/sd/agc/Comanche055.bin    Módulo de Comando
```

Sem o arquivo, a janela diz qual copiar. Serial (`agc ...`, toda resposta
termina em `OK` ou `ERR`):

| Comando | Ação |
|---|---|
| `agc open` / `agc close` | abre ou fecha a janela |
| `agc keys <VNECRK+-0-9P>` | digita teclas do DSKY (`P` = PRO por 0,5 s) |
| `agc pro [ms]` | segura o PRO |
| `agc dsky` | imprime o DSKY |
| `agc time` | relógio da missão e uptime |
| `agc speed` | velocidade, CPU ocupada, maior intervalo e passo, atrasos |
| `agc rope lm` / `agc rope cm` | reinicia com a outra rope |
| `agc restart`, `agc status` | início limpo; estado da janela, rope, CPU e memória |

No Tab5 (04/12/2026), numa sessão serial: `V35E` acende todas as lâmpadas e
dígitos, `V37E00E` mostra PROG 00, `V16N36E` conta R3 em 100 cs por segundo,
`agc speed` em 10 s mostra 1,0000x, tarefa ocupada 15,4%, maior passo
615 µs, sem atrasos; `agc rope cm` reinicia no Comanche055 (núcleo na PSRAM).
Toques enviados pela serial (`tap x y`, o mesmo caminho de toque do hub)
digitam `VERB 3 5 ENTR` no teclado e abrem Ajuda > Sobre.

## Replay do pouso

`replay/` traz a descida motorizada da Apollo 11 para o replay da janela do
hub (AGC > Pouso da Apollo 11, F5, ou `agc replay` pela serial):

- `apollo11_landing.mp3`: 6 min 8 s, mono 64 kbit/s, de "go for PDI" até
  "you got a bunch of guys about to turn blue". Cortado do Apollo 11 Mission
  Audio, Day 5 da NASA ([archive.org](https://archive.org/details/nasa_tv-Apollo_11_Mission_Audio_-_Day_5)), uma edição, então o trecho não
  é tempo real. Áudio da NASA, domínio público.
- `apollo11_landing.txt`: a linha do tempo em segundos do trecho, posta a
  partir dos timestamps por palavra do Whisper: âncoras de GET, quadros de
  altitude e razão de descida tirados das falas da tripulação, P63 / P64 /
  P66 / P68 com seus nouns, os alarmes 1202 (lâmpada PROG, V05N09), as luzes
  ALT/VEL, legendas. Os registradores são aproximados; a CPU fica parada
  durante o replay.

Copie os dois para `/agc/` no cartão SD. Sem o MP3 o replay roda no relógio,
mudo.

## Estrutura

```
scripts/phase1.sh       baixa, compila, monta, confere, testa
tools/dsky_test.py      DSKY sem tela pelo protocolo de socket do yaAGC
tools/codediff.py       diff só de código entre duas árvores de fonte do AGC
scripts/phase2_host.sh  compilação e teste do DSKY no computador, sem socket
core/                   núcleo da CPU do yaAGC, ganchos de periféricos, decodificador do DSKY
tests/host_dsky.c       teste do DSKY no computador
firmware/               app avulso do Tab5 (PlatformIO)
hub/                    janela do DSKY para o Tab5 Hub
library.json            o núcleo como biblioteca PlatformIO
docs/                   capturas de tela
replay/                 áudio e linha do tempo do pouso da Apollo 11
```

## Licença

GPL-2.0-or-later, como o yaAGC, cujo núcleo de CPU este projeto carrega. O
software de voo do AGC é de domínio público.

Copyright © 2026 Eliel Felipe Junior. Virtual AGC © Ronald S. Burkey e
colaboradores.
