// agc_port: runs the yaAGC CPU core without sockets. Output channels go to a
// callback, DSKY keys come from a small queue.
//
// Copyright (C) 2026 Eliel Felipe Junior. GPL-2.0-or-later.
#ifndef AGC_PORT_H
#define AGC_PORT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// One AGC memory cycle (MCT) is 12 / 1.024 MHz = 11.71875 us.
#define AGC_MCT_PER_SECOND 85333.3333

typedef struct agc_port agc_port_t;
typedef void (*agc_output_fn)(void *ctx, int channel, int value);

// Size of the state block; the caller provides the memory (about 100 KB),
// so it can live in internal RAM or PSRAM.
size_t agc_port_size(void);

// Loads a 73728-byte rope image (yaYUL .bin layout: banks 2, 3, 0, 1, 4..35)
// and does a fresh start, like yaAGC --no-resume. Returns 0 on success.
int agc_port_init(agc_port_t *p, const uint8_t *rope, size_t len,
                  agc_output_fn out, void *ctx);

// Runs n memory cycles.
void agc_port_run(agc_port_t *p, uint32_t cycles);

// DSKY keyboard code for input channel 015 (see AGC_KEY_*), queued and fed to
// the CPU as KEYRUPT1 one at a time.
void agc_port_key(agc_port_t *p, int keycode);

// PRO (standby) key: held while pressed, on input channel 032 bit 14.
void agc_port_pro(agc_port_t *p, int pressed);

uint64_t agc_port_cycles(const agc_port_t *p);

// AGC mission clock (TIME2:TIME1) in centiseconds.
uint32_t agc_port_time_cs(const agc_port_t *p);

enum {
  AGC_KEY_0 = 020, AGC_KEY_1 = 1, AGC_KEY_2, AGC_KEY_3, AGC_KEY_4, AGC_KEY_5,
  AGC_KEY_6, AGC_KEY_7, AGC_KEY_8, AGC_KEY_9,
  AGC_KEY_VERB = 021, AGC_KEY_RSET = 022, AGC_KEY_KREL = 031,
  AGC_KEY_PLUS = 032, AGC_KEY_MINUS = 033, AGC_KEY_ENTR = 034,
  AGC_KEY_CLR = 036, AGC_KEY_NOUN = 037,
};

// Maps V N E C R K + - 0-9 (case-insensitive) to a key code, -1 otherwise.
int agc_key_from_char(char c);

#ifdef __cplusplus
}
#endif
#endif
