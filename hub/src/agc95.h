// Apollo AGC: the Apollo 11 guidance computer in a Windows 95 window. The
// yaAGC CPU core (github.com/eliel9012/tab5-agc, core/) runs in a FreeRTOS
// task paced to the real AGC clock while the window is open; the window is the
// DSKY (lamp panel, EL display, touch keypad). Ropes come from the SD card:
// /sd/agc/Luminary099.bin (Lunar Module) and /sd/agc/Comanche055.bin
// (Command Module), 73728 bytes each, as yaYUL writes them.
#pragma once
#include <Arduino.h>

namespace agc95 {

void open(void (*on_close)());
void close(bool notify = true);  // stops the CPU; notify = false: the caller draws next
bool isOpen();

void touch(int x, int y, int phase);  // 0 down, 1 move, 2 up
void key(const char *name);
void tick();

// Serial "agc <args>": open, close, keys <VNECRK+-0-9P>, pro [ms], dsky, speed,
// time, rope lm|cm, restart, status. Every reply ends with OK or ERR.
void command(char *args, Print &out);

}  // namespace agc95
