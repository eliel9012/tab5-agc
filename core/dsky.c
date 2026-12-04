// dsky: DSKY display state from AGC output channels.
//
// Channel 010 carries relay words: bits 15-12 select a row, bit 11 drives a
// sign or lamp relay, bits 10-6 and 5-1 are the two digits of that row.
// Channel 011 has COMP ACTY, UPLINK, TEMP, KEY REL, V/N flash and OPR ERR;
// yaAGC's fictitious channel 0163 carries the lamps it times itself.
//
// Copyright (C) 2026 Eliel Felipe Junior. GPL-2.0-or-later.
#include "dsky.h"

#include <string.h>

static char digit(int code) {
  switch (code) {
    case 21: return '0'; case 3: return '1'; case 25: return '2';
    case 27: return '3'; case 15: return '4'; case 30: return '5';
    case 28: return '6'; case 19: return '7'; case 29: return '8';
    case 31: return '9'; default: return ' ';
  }
}

void dsky_reset(dsky_t *d) { memset(d, 0, sizeof *d); }

int dsky_feed(dsky_t *d, int channel, int value) {
  if (channel == 010) {
    int row = (value >> 11) & 017;
    uint8_t b = (value >> 10) & 1, l = (value >> 5) & 037, r = value & 037;
    if (row < 1 || row > 12) return 0;
    if (d->relay[row][0] == b && d->relay[row][1] == l && d->relay[row][2] == r) return 0;
    d->relay[row][0] = b; d->relay[row][1] = l; d->relay[row][2] = r;
  } else if (channel == 011) {
    if (d->ch11 == (uint16_t)value) return 0;
    d->ch11 = (uint16_t)value;
  } else if (channel == 0163) {
    if (d->ch163 == (uint16_t)value) return 0;
    d->ch163 = (uint16_t)value;
  } else {
    return 0;
  }
  d->serial++;
  return 1;
}

static void pair(const dsky_t *d, int row, char out[3]) {
  out[0] = digit(d->relay[row][1]);
  out[1] = digit(d->relay[row][2]);
  out[2] = 0;
}

static void reg(const dsky_t *d, int plus, int minus, const int rc[5][2], char out[7]) {
  int i;
  out[0] = d->relay[plus][0] ? '+' : d->relay[minus][0] ? '-' : ' ';
  for (i = 0; i < 5; i++) out[1 + i] = digit(d->relay[rc[i][0]][rc[i][1]]);
  out[6] = 0;
}

void dsky_view(const dsky_t *d, dsky_view_t *v) {
  static const int r1[5][2] = {{8, 2}, {7, 1}, {7, 2}, {6, 1}, {6, 2}};
  static const int r2[5][2] = {{5, 1}, {5, 2}, {4, 1}, {4, 2}, {3, 1}};
  static const int r3[5][2] = {{3, 2}, {2, 1}, {2, 2}, {1, 1}, {1, 2}};
  int lamps12 = (d->relay[12][1] << 5) | d->relay[12][2];
  uint16_t c11 = d->ch11, c163 = d->ch163;

  memset(v, 0, sizeof *v);
  pair(d, 11, v->prog);
  pair(d, 10, v->verb);
  pair(d, 9, v->noun);
  if (c163 & 040) {  // V/N flash, off phase
    strcpy(v->verb, "  ");
    strcpy(v->noun, "  ");
  }
  reg(d, 7, 6, r1, v->r[0]);
  reg(d, 5, 4, r2, v->r[1]);
  reg(d, 2, 1, r3, v->r[2]);
  if (c163 & 01000) {  // standby: EL panel off
    strcpy(v->prog, "  ");
    strcpy(v->verb, "  ");
    strcpy(v->noun, "  ");
    for (int i = 0; i < 3; i++) strcpy(v->r[i], "      ");
    c11 &= ~2;  // COMP ACTY is on the EL panel too
  }

  v->lamp[DSKY_L_COMP_ACTY] = (c11 >> 1) & 1;
  v->lamp[DSKY_L_UPLINK] = (c11 >> 2) & 1;
  v->lamp[DSKY_L_TEMP] = ((c11 >> 3) & 1) | ((c163 >> 3) & 1);
  v->lamp[DSKY_L_KEY_REL] = (c163 >> 4) & 1;
  v->lamp[DSKY_L_OPR_ERR] = (c163 >> 6) & 1;
  v->lamp[DSKY_L_RESTART] = (c163 >> 7) & 1;
  v->lamp[DSKY_L_STBY] = (c163 >> 8) & 1;
  v->lamp[DSKY_L_PRIO_DISP] = lamps12 & 1;
  v->lamp[DSKY_L_NO_DAP] = (lamps12 >> 1) & 1;
  v->lamp[DSKY_L_VEL] = (lamps12 >> 2) & 1;
  v->lamp[DSKY_L_NO_ATT] = (lamps12 >> 3) & 1;
  v->lamp[DSKY_L_ALT] = (lamps12 >> 4) & 1;
  v->lamp[DSKY_L_GIMBAL_LOCK] = (lamps12 >> 5) & 1;
  v->lamp[DSKY_L_TRACKER] = (lamps12 >> 7) & 1;
  v->lamp[DSKY_L_PROG] = (lamps12 >> 8) & 1;
}

const char *dsky_lamp_name(int lamp) {
  static const char *names[DSKY_L_COUNT] = {
    "UPLINK ACTY", "NO ATT", "STBY", "KEY REL", "OPR ERR", "PRIO DISP",
    "NO DAP", "TEMP", "GIMBAL LOCK", "PROG", "RESTART", "TRACKER", "ALT",
    "VEL", "COMP ACTY"};
  return lamp >= 0 && lamp < DSKY_L_COUNT ? names[lamp] : "?";
}
