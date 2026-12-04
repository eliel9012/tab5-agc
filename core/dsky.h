// dsky: rebuilds the DSKY display from AGC output channels 010, 011 and 0163.
//
// Copyright (C) 2026 Eliel Felipe Junior. GPL-2.0-or-later.
#ifndef DSKY_H
#define DSKY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum dsky_lamp {
  // indicator lamps (left panel)
  DSKY_L_UPLINK, DSKY_L_NO_ATT, DSKY_L_STBY, DSKY_L_KEY_REL, DSKY_L_OPR_ERR,
  DSKY_L_PRIO_DISP, DSKY_L_NO_DAP, DSKY_L_TEMP, DSKY_L_GIMBAL_LOCK,
  DSKY_L_PROG, DSKY_L_RESTART, DSKY_L_TRACKER, DSKY_L_ALT, DSKY_L_VEL,
  // COMP ACTY, next to PROG
  DSKY_L_COMP_ACTY,
  DSKY_L_COUNT
};

typedef struct {
  uint8_t relay[13][3];   // per row 1..12: bit 11, left code, right code
  uint16_t ch11, ch163;
  uint32_t serial;        // bumped on every change
} dsky_t;

typedef struct {
  char prog[3], verb[3], noun[3];
  char r[3][7];           // sign + 5 digits, ' ' when blank
  uint8_t lamp[DSKY_L_COUNT];
} dsky_view_t;

void dsky_reset(dsky_t *d);
// Feed every ChannelOutput. Returns 1 if the display changed.
int dsky_feed(dsky_t *d, int channel, int value);
void dsky_view(const dsky_t *d, dsky_view_t *v);
const char *dsky_lamp_name(int lamp);

#ifdef __cplusplus
}
#endif
#endif
