// Host test for core/: runs a rope with agc_port (no sockets), keys verbs on
// the DSKY through the key queue and checks the display. Time is AGC time
// (85333 memory cycles per second), so the run is deterministic.
//
// Copyright (C) 2026 Eliel Felipe Junior. GPL-2.0-or-later.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "agc_port.h"
#include "dsky.h"

static dsky_t g_dsky;
static int g_fail;

static void on_output(void *ctx, int ch, int val) { (void)ctx; dsky_feed(&g_dsky, ch, val); }

static void run_s(agc_port_t *p, double s) { agc_port_run(p, (uint32_t)(s * AGC_MCT_PER_SECOND)); }

static void keys(agc_port_t *p, const char *s) {
  for (; *s; s++) agc_port_key(p, agc_key_from_char(*s));
  run_s(p, 0.1 * strlen(s));
}

static void show(const char *title) {
  dsky_view_t v;
  int i;
  dsky_view(&g_dsky, &v);
  printf("-- %s\nPROG %s  VERB %s  NOUN %s\n  R1 %s\n  R2 %s\n  R3 %s\n  lamps", title,
         v.prog, v.verb, v.noun, v.r[0], v.r[1], v.r[2]);
  for (i = 0; i < DSKY_L_COUNT; i++)
    if (v.lamp[i]) printf(" [%s]", dsky_lamp_name(i));
  printf("\n");
}

static void check(const char *name, int ok) {
  printf("%s %s\n", ok ? "PASS" : "FAIL", name);
  if (!ok) g_fail++;
}

static long r3(void) {
  dsky_view_t v;
  dsky_view(&g_dsky, &v);
  return strtol(v.r[2] + 1, NULL, 10);
}

int main(int argc, char **argv) {
  FILE *f;
  static uint8_t rope[73728];
  agc_port_t *p;
  dsky_view_t v;
  clock_t t0;
  double secs;
  long a, b;

  if (argc < 2 || !(f = fopen(argv[1], "rb"))) {
    fprintf(stderr, "usage: host_dsky ROPE.bin\n");
    return 2;
  }
  if (fread(rope, 1, sizeof rope, f) != sizeof rope) return 2;
  fclose(f);

  { extern int ShowAlarms; if (getenv("AGC_SHOW_ALARMS")) ShowAlarms = 1; }
  p = malloc(agc_port_size());
  printf("state block: %zu bytes\n", agc_port_size());
  dsky_reset(&g_dsky);
  if (agc_port_init(p, rope, sizeof rope, on_output, NULL)) return 2;

  t0 = clock();
  run_s(p, 4);
  show("after boot");

  keys(p, "V35E");
  run_s(p, 1.5);
  show("V35E");
  dsky_view(&g_dsky, &v);
  check("V35E shows 88 in PROG/VERB/NOUN",
        !strcmp(v.prog, "88") && !strcmp(v.verb, "88") && !strcmp(v.noun, "88"));
  check("V35E shows +88888 in R1-R3", !strcmp(v.r[0], "+88888") &&
        !strcmp(v.r[1], "+88888") && !strcmp(v.r[2], "+88888"));
  check("V35E lights the lamps", v.lamp[DSKY_L_UPLINK] && v.lamp[DSKY_L_OPR_ERR]);
  run_s(p, 8);

  keys(p, "R");
  keys(p, "V16N36E");
  run_s(p, 1.5);
  a = r3();
  run_s(p, 3.0);  // the noun 36 display refreshes once a second
  b = r3();
  show("V16N36E");
  dsky_view(&g_dsky, &v);
  check("V16N36E selected", !strcmp(v.verb, "16") && !strcmp(v.noun, "36"));
  printf("R3 %ld -> %ld centiseconds over 3 s of AGC time\n", a, b);
  check("mission clock runs at AGC speed", b - a >= 290 && b - a <= 310);
  {
    uint32_t t0 = agc_port_time_cs(p);
    run_s(p, 60);
    uint32_t t1 = agc_port_time_cs(p);
    printf("TIME2:TIME1 %u -> %u over 60 s of AGC time\n", t0, t1);
    check("agc_port_time_cs counts 100 a second", t1 - t0 >= 5999 && t1 - t0 <= 6001);
  }

  keys(p, "V37E00E");  // back to P00
  run_s(p, 2);
  show("V37E 00E");
  dsky_view(&g_dsky, &v);
  check("V37E00E selects P00", !strcmp(v.prog, "00"));

  secs = (double)(clock() - t0) / CLOCKS_PER_SEC;
  printf("simulated %.0f s of AGC time in %.2f s: %.0fx real time\n",
         agc_port_cycles(p) / AGC_MCT_PER_SECOND, secs,
         agc_port_cycles(p) / AGC_MCT_PER_SECOND / secs);
  printf(g_fail ? "%d check(s) failed\n" : "OK\n", g_fail);
  return g_fail ? 1 : 0;
}
