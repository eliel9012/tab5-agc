# tab5-agc

**English** · [Português](README.pt-BR.md)

![V35E lamp test on the Tab5](docs/lamp_test.png)

The Apollo Guidance Computer from Apollo 11, running on the
[M5Stack Tab5](https://docs.m5stack.com/en/core/Tab5) (ESP32-P4) with a
touch DSKY.

The flight software is the original MIT/Instrumentation Lab code that
[chrislgarry/Apollo-11](https://github.com/chrislgarry/Apollo-11) made famous:
**Comanche055** (Command Module) and **Luminary099** (Lunar Module). The CPU
emulator comes from the [Virtual AGC](https://github.com/virtualagc/virtualagc)
project (yaAGC).

| | |
|---|---|
| ![V16N36E, mission clock](docs/mission_clock.png) | ![Comanche055, Command Module](docs/comanche.png) |
| `V16N36E`: the mission clock counts in R3 (Luminary099) | the same on Comanche055 |
| ![AGC menu](docs/menu.png) | ![About dialog](docs/about.png) |
| Ajuda menu | About |

Screenshots taken from the Tab5's own framebuffer over USB serial.

## Quick start

1. Run `./scripts/phase1.sh` on a Mac or Linux box: it builds the ropes in
   `build/` (`Luminary099.bin`, `Comanche055.bin`, 73,728 bytes each).
2. Copy both to the Tab5's SD card as `/agc/Luminary099.bin` and
   `/agc/Comanche055.bin`.
3. In the Tab5 Hub, open **Apollo AGC** and key `VERB 3 5 ENTR` (lamp test)
   or `VERB 1 6 NOUN 3 6 ENTR` (mission clock).

Without the hub, `firmware/` is a standalone app with both ropes built in
(see phase 2).

## Status

| Phase | What | State |
|---|---|---|
| 1 | Build yaYUL + yaAGC on the Mac, assemble both ropes, verify them, headless DSKY test | done |
| 2 | Port the yaAGC CPU core (`agc_engine.c`) into a Tab5 app, I/O channels as direct calls | done |
| 3 | Real-time pacing on FreeRTOS (11.7 µs memory cycle, TIME3–TIME6, interrupts) | done |
| 4 | Win95-style DSKY window for the Tab5 Hub, touch keypad, status lamps | done |
| 5 | Ropes on the SD card (`/sd/agc/`), CM/LM selection | done (in the hub window) |
| 6 | On-device test over serial: V35E, V16N36E, P00 | done: serial, touch keypad, menus |

## Phase 1

```bash
./scripts/phase1.sh
```

Needs git, a C compiler, make and Python 3. The script:

1. Fetches pinned commits of Virtual AGC (sparse: `yaYUL`, `yaAGC`, `Tools`,
   `Comanche055`, `Luminary099`) and of chrislgarry/Apollo-11 into
   `third_party/` (not committed).
2. Builds the yaYUL assembler, the yaAGC emulator and `oct2bin`.
3. Assembles Comanche055 and Luminary099 and compares each rope, byte for
   byte, with the image rebuilt from the octal dump of the physical core rope
   (`*.binsource`). Both match.
4. Runs `tools/dsky_test.py`, a headless DSKY that speaks yaAGC's socket
   protocol: it boots the rope, keys `V35E` (lamp test, every digit must show
   8) and `V16N36E` (mission clock, R3 must advance).
5. Writes `build/diff-*.txt`, comparing the code of chrislgarry/Apollo-11 with
   the proofed Virtual AGC source (see below).

Result on macOS (Apple clang 21):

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

### Which source is assembled

The source in chrislgarry/Apollo-11 does **not** assemble as it is. It is an
older snapshot of the Virtual AGC transcription:

- Luminary099 `MAIN.agc` includes `LAMBERT_AIMPOINT_GUIDANCE.agc` and
  `TRIM_GIMBAL_CNTROL_SYSTEM.agc`, which are not in the repository under those
  names, so yaYUL reports about 2,500 fatal errors.
- Comanche055 fails on a multiply-defined symbol.
- Ignoring comments, the code differs from the proofed transcription in 86
  places (Comanche055) and 100 places (Luminary099). Examples: `POOHCHK` vs
  `P00HCHK`, `DELTATOK` vs `DELTAOK`, `CA 0` vs `CAF 0`.

So the ropes are built from the Virtual AGC copy of the same programs, which
yields bit-exact images of the flown core ropes. The Apollo-11 repository is
kept as the reference and `tools/codediff.py` documents every difference.

## Phase 2

The yaAGC CPU core runs without its socket server. `core/` has:

- `yaAGC/agc_engine.c`, `agc_engine.h`, `yaAGC.h`: unmodified from Virtual AGC
  (pinned commit, see `scripts/phase1.sh`).
- `agc_port.c`: the peripheral hooks yaAGC expects (`ChannelOutput`,
  `ChannelInput`, ...) as direct calls. It loads a rope image, does a fresh
  start like `yaAGC --no-resume`, mirrors the superbank on channel 7, queues
  DSKY keys and feeds them as KEYRUPT1, and holds PRO on channel 032.
- `dsky.c`: rebuilds the DSKY (PROG, VERB, NOUN, R1–R3, lamps) from output
  channels 010, 011 and 0163.

Host check (after phase 1):

```bash
./scripts/phase2_host.sh
```

For both ropes it keys `V35E` (every digit 8, lamps lit), `RSET`, `V16N36E`
(the mission clock in R3 must advance 300 cs in 3 s of AGC time) and
`V37E00E` (PROG 00). All pass; the Mac runs the core about 500 times faster
than the real AGC.

### Tab5 firmware

`firmware/` is a PlatformIO app for the Tab5 Hub, built like the hub's other
apps (pioarduino 55.03.35, M5GFX, M5Unified). Both ropes are embedded from
`build/` at build time.

```bash
cd firmware
pio run            # needs Python 3.10–3.13; with 3.14: uvx --python 3.12 --from platformio --with pyyaml pio run
```

Copy `.pio/build/tab5/firmware.bin` to the hub's SD card as `/firmwares/agc.bin`,
or flash it straight into `ota_0` for development:

```bash
esptool.py --chip esp32p4 write_flash 0x710000 .pio/build/tab5/firmware.bin
```

(and point `otadata` at `ota_0`; going back to the hub erases `otadata`).

The CPU runs in its own FreeRTOS task, paced to the AGC clock (85,333 memory
cycles a second). The screen shows the DSKY: lamp panel, EL display with
7-segment digits and the 19-key keypad (PRO is held while touched). The same
DSKY is on the USB serial port (115200 baud):

| Serial | Action |
|---|---|
| `V N E C R K + - 0`–`9` | VERB, NOUN, ENTR, CLR, RSET, KEY REL, keys |
| `P` | PRO held for 0.5 s |
| `Z` | PRO held for 3 s (standby on or off, once P06 allows it) |
| `?` | print the DSKY |
| `S` | since the last `S`: paced speed, CPU busy, longest gap between steps, longest step, slips |
| `T` | mission clock (TIME2:TIME1, centiseconds) and the Tab5's uptime |
| `!L` / `!C` | restart with Luminary099 (LM) / Comanche055 (CM) |
| `q` | back to the hub |

Every display change is printed as a `DSKY ...` line.

On the Tab5 (2026-12-04, Luminary099): the core runs 6.8 times faster than
the real AGC flat out, so the paced task is busy about 15% of the time.
Over serial, `V35E` lights every lamp and digit, `V16N36E` counts R3 up by
100 centiseconds a second against wall time, `V37E00E` selects P00, and `S`
reports 1.000x real time with no slips.

## Phase 3

The CPU task wakes on every FreeRTOS tick (1 ms, `vTaskDelayUntil`) and runs
the memory cycles owed since the last step, about 85 a step. The count is tied
to `esp_timer`, not to the tick, so a late step only makes the next one
longer; if the core falls more than 250 ms behind it skips ahead and counts a
slip. AGC timers (TIME1–TIME6), interrupts, the DSKY flash and key timing all
come from the cycle count, so they follow the same clock.

In standby the EL panel goes dark (channel 0163 bit 10) and only STBY stays
lit.

Measured on the Tab5 (Luminary099), over serial:

- Steps: longest gap between two steps 1.01 ms, longest step 0.16–0.31 ms,
  task busy 12–15%, no slips.
- V/N flash: `V37E` flashes VERB with a 1.29 s period, about 0.33 s dark
  (the AGC's 1.28 s, 75% duty).
- Standby: `V37E06E` (P06), then `Z`: STBY lit, EL dark; `Z` again wakes it.
- Clock: over 900 s of Mac wall time the mission clock (`T`) advanced
  900.02 s, exactly the Tab5's own uptime; the 16 ppm left is the Tab5
  crystal against the Mac clock. Task busy 15%, longest step 0.16 ms, no
  slips in the 15 minutes.

## Phase 4: the Tab5 Hub window

`hub/` holds the hub side: `src/agc95.cpp` and `agc95.h` (the window),
`src/icons95_agc.h` (DSKY icons, drawn by `tools/make_agc_icon.py`). They
build inside the Tab5 Hub, whose Windows 95 toolkit (`gfx.h`, `win95.h`,
`ui95.h`) they use; the hub pulls the CPU core from this repository as a
PlatformIO library (`library.json` at the root):

```ini
lib_deps = https://github.com/eliel9012/tab5-agc.git#<commit>
```

"Apollo AGC" opens from the launcher or the Start menu. The window is the
DSKY: lamp panel, EL display, 19-key touch keypad (PRO held while touched),
menus Arquivo (Reiniciar, Sair), AGC (Luminary099 / Comanche055, lamp test
`V35E`, mission clock `V16N36E`) and Ajuda (Sobre), and a status bar with the
rope, the mission time and the speed, CPU load and slips. The keyboard types
DSKY keys too (`V N E C R K + -` and digits, Enter = ENTR).

The core lives in PSRAM (about 100 KB), not internal RAM: the hub needs that
for SD card and Wi-Fi DMA. It runs only while the window is open, in a task
on core 0 paced as in phase 3.

Ropes come from the SD card, 73,728 bytes each, as phase 1 builds them:

```
/sd/agc/Luminary099.bin    Lunar Module (default)
/sd/agc/Comanche055.bin    Command Module
```

Without the file the window says which one to copy. Serial (`agc ...`,
each reply ends with `OK` or `ERR`):

| Command | Action |
|---|---|
| `agc open` / `agc close` | open or close the window |
| `agc keys <VNECRK+-0-9P>` | type DSKY keys (`P` = PRO for 0.5 s) |
| `agc pro [ms]` | hold PRO |
| `agc dsky` | print the DSKY |
| `agc time` | mission clock and uptime |
| `agc speed` | paced speed, CPU busy, longest gap and step, slips |
| `agc rope lm` / `agc rope cm` | restart with the other rope |
| `agc restart`, `agc status` | fresh start; window, rope, CPU and memory state |

On the Tab5 (2026-12-04), in one serial session: `V35E` lights every lamp
and digit, `V37E00E` shows PROG 00, `V16N36E` counts R3 up 100 cs a second,
`agc speed` over 10 s reports 1.0000x, task busy 15.4%, longest step 615 µs,
no slips; `agc rope cm` restarts on Comanche055 (core in PSRAM). Touch
taps sent over serial (`tap x y`, the hub's own touch path) key
`VERB 3 5 ENTR` on the keypad and open Ajuda > Sobre.

## Landing replay

`replay/` holds the Apollo 11 powered descent for the hub window's replay
(AGC > Pouso da Apollo 11, F5, or `agc replay` over serial):

- `apollo11_landing.mp3`: 6 min 8 s, mono 64 kbit/s, from "go for PDI" to
  "you got a bunch of guys about to turn blue". Cut from NASA's Apollo 11
  Mission Audio, Day 5 ([archive.org](https://archive.org/details/nasa_tv-Apollo_11_Mission_Audio_-_Day_5)), an edited reel, so the clip
  is not real time. NASA audio, public domain.
- `apollo11_landing.txt`: the timeline in clip seconds, placed from Whisper
  word timestamps of the clip: GET anchors, altitude and rate keyframes from
  the crew call-outs, P63 / P64 / P66 / P68 with their nouns, the 1202
  alarms (PROG lamp, V05N09), the ALT/VEL lights, captions. Register values
  are approximate; the CPU is stopped while the replay runs.

Copy both to `/agc/` on the SD card. Without the MP3 the replay runs on the
wall clock, silent.

## Layout

```
scripts/phase1.sh     fetch, build, assemble, verify, test
tools/dsky_test.py    headless DSKY over the yaAGC socket protocol
tools/codediff.py     code-only diff of two AGC source trees
scripts/phase2_host.sh  host build and DSKY test of the socket-free core
core/                 yaAGC CPU core, peripheral hooks, DSKY decoder
tests/host_dsky.c     host DSKY test
firmware/             standalone Tab5 app (PlatformIO)
hub/                  DSKY window for the Tab5 Hub
library.json          the core as a PlatformIO library
docs/                 screenshots
replay/               Apollo 11 landing audio and timeline
```

## Licence

GPL-2.0-or-later, like yaAGC, whose CPU core this project carries. The AGC flight software is in the public domain.

Copyright © 2026 Eliel Felipe Junior. Virtual AGC © Ronald S. Burkey and
contributors.
