# tab5-agc

The Apollo Guidance Computer from Apollo 11, running on the
[M5Stack Tab5](https://docs.m5stack.com/en/core/Tab5) (ESP32-P4) with a
touch DSKY.

The flight software is the original MIT/Instrumentation Lab code that
[chrislgarry/Apollo-11](https://github.com/chrislgarry/Apollo-11) made famous:
**Comanche055** (Command Module) and **Luminary099** (Lunar Module). The CPU
emulator comes from the [Virtual AGC](https://github.com/virtualagc/virtualagc)
project (yaAGC).

## Status

| Phase | What | State |
|---|---|---|
| 1 | Build yaYUL + yaAGC on the Mac, assemble both ropes, verify them, headless DSKY test | done |
| 2 | Port the yaAGC CPU core (`agc_engine.c`) into a Tab5 app, I/O channels as direct calls | next |
| 3 | Real-time pacing on FreeRTOS (11.7 µs memory cycle, TIME3–TIME6, interrupts) | |
| 4 | Win95-style DSKY window for the Tab5 Hub, touch keypad, status lamps | |
| 5 | Ropes on the SD card (`/sd/agc/`), CM/LM selection | |
| 6 | On-device test over serial: V35E, V16N36E, P00 | |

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

## Layout

```
scripts/phase1.sh     fetch, build, assemble, verify, test
tools/dsky_test.py    headless DSKY over the yaAGC socket protocol
tools/codediff.py     code-only diff of two AGC source trees
```

## Licence

GPL-2.0-or-later, like yaAGC, whose CPU core this project will carry from
phase 2 on. The AGC flight software is in the public domain.

Copyright © 2026 Eliel Felipe Junior. Virtual AGC © Ronald S. Burkey and
contributors.
