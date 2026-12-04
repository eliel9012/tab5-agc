// agc_port: the yaAGC peripheral interface (ChannelOutput, ChannelInput, ...)
// implemented with direct calls instead of yaAGC's socket server. Modelled on
// yaAGC's NullAPI.c and agc_engine_init.c.
//
// Copyright (C) 2026 Eliel Felipe Junior. GPL-2.0-or-later.
#include "agc_port.h"

#include <string.h>

#include "yaAGC/yaAGC.h"
#include "yaAGC/agc_engine.h"

#define KEYQ 32

struct agc_port {
  agc_t s;
  agc_output_fn out;
  void *ctx;
  volatile uint8_t q[KEYQ];
  volatile unsigned qhead, qtail;   // written by the producer / the CPU loop
  volatile int pro;                 // PRO key held
  int pro_seen;
  uint32_t key_gap;                 // cycles before the next queued key
};

// agc_engine.c calls these with the agc_t, which is the first member.
static agc_port_t *port_of(agc_t *s) { return (agc_port_t *)s; }

size_t agc_port_size(void) { return sizeof(agc_port_t); }

static void fresh_start(agc_t *s) {
  int i, j;
  for (i = 0; i < NUM_CHANNELS; i++) s->InputChannel[i] = 0;
  s->InputChannel[030] = 037777;
  s->InputChannel[031] = 077777;
  s->InputChannel[032] = 077777;
  s->InputChannel[033] = 077777;
  for (i = 0; i < 8; i++)
    for (j = 0; j < 0400; j++) s->Erasable[i][j] = 0;
  s->Erasable[0][RegZ] = 04000;  // GOJAM starts at 4000
  s->CycleCounter = 0;
  s->ExtraCode = 0;
  s->AllowInterrupt = 1;
  s->PendFlag = s->PendDelay = s->ExtraDelay = 0;
  s->OutputChannel7 = 0;
  for (j = 0; j < 16; j++) s->OutputChannel10[j] = 0;
  s->IndexValue = 0;
  for (j = 0; j < 1 + NUM_INTERRUPT_TYPES; j++) s->InterruptRequests[j] = 0;
  s->InIsr = 0;
  s->SubstituteInstruction = 0;
  s->DownruptTimeValid = 1;
  s->DownruptTime = 0;
  s->Downlink = 0;
  s->NightWatchman = s->NightWatchmanTripped = 0;
  s->RuptLock = s->NoRupt = s->TCTrap = s->NoTC = s->ParityFail = 0;
  s->WarningFilter = s->GeneratedWarning = 0;
  s->RestartLight = s->Standby = s->SbyPressed = s->SbyStillPressed = 0;
  s->NextZ = 0;
  s->ScalerCounter = 0;
  s->ChannelRoutineCount = 0;
  s->DskyTimer = s->DskyFlash = s->DskyChannel163 = 0;
  s->TookBZF = s->TookBZMF = 0;
  s->Trap31A = s->Trap31B = s->Trap32 = 0;
  s->RadarGateCounter = 0;
}

int agc_port_init(agc_port_t *p, const uint8_t *rope, size_t len,
                  agc_output_fn out, void *ctx) {
  agc_t *s = &p->s;
  size_t i, n = len / 2;
  int bank = 2, j = 0;

  if (len & 1 || n > 36 * 02000) return 2;
  memset(p, 0, sizeof *p);
  p->out = out;
  p->ctx = ctx;

  for (i = 0; i < n; i++) {
    uint16_t raw = (uint16_t)(rope[2 * i] << 8 | rope[2 * i + 1]);
    s->Fixed[bank][j] = raw >> 1;
    s->Parities[(bank * 02000 + j) / 32] |= (uint32_t)(raw & 1) << (j % 32);
    if (raw & 1) s->CheckParity = 1;
    if (++j == 02000) {
      j = 0;
      bank = bank == 2 ? 3 : bank == 3 ? 0 : bank == 0 ? 1 : bank == 1 ? 4 : bank + 1;
    }
  }
  fresh_start(s);
  return 0;
}

void agc_port_run(agc_port_t *p, uint32_t cycles) {
  while (cycles--) agc_engine(&p->s);
}

uint64_t agc_port_cycles(const agc_port_t *p) { return p->s.CycleCounter; }

// TIME2 (erasable 024) and TIME1 (025) count centiseconds; TIME1 overflows
// into TIME2 every 2^14. Read twice so a carry between the reads is caught.
uint32_t agc_port_time_cs(const agc_port_t *p) {
  const volatile int16_t *e = (const volatile int16_t *)p->s.Erasable[0];
  uint32_t a, b;
  do {
    a = ((uint32_t)(e[024] & 037777) << 14) | (e[025] & 037777);
    b = ((uint32_t)(e[024] & 037777) << 14) | (e[025] & 037777);
  } while (a != b);
  return a;
}

void agc_port_key(agc_port_t *p, int keycode) {
  unsigned next = (p->qhead + 1) % KEYQ;
  if (next == p->qtail) return;  // full: drop
  p->q[p->qhead] = (uint8_t)keycode;
  p->qhead = next;
}

void agc_port_pro(agc_port_t *p, int pressed) { p->pro = pressed; }

int agc_key_from_char(char c) {
  switch (c) {
    case 'V': case 'v': return AGC_KEY_VERB;
    case 'N': case 'n': return AGC_KEY_NOUN;
    case 'E': case 'e': return AGC_KEY_ENTR;
    case 'C': case 'c': return AGC_KEY_CLR;
    case 'R': case 'r': return AGC_KEY_RSET;
    case 'K': case 'k': return AGC_KEY_KREL;
    case '+': return AGC_KEY_PLUS;
    case '-': return AGC_KEY_MINUS;
    case '0': return AGC_KEY_0;
    default: return (c >= '1' && c <= '9') ? c - '0' : -1;
  }
}

// ---- yaAGC peripheral interface -------------------------------------------

void ChannelOutput(agc_t *s, int channel, int value) {
  agc_port_t *p = port_of(s);
  // As in yaAGC's SocketAPI.c: channel 7 is the superbank (FEB) register,
  // which the CPU reads back as input channel 7.
  if (channel == 7) {
    s->InputChannel[7] = s->OutputChannel7 = (value & 0160);
    return;
  }
  // RHC read request: yaAGC drops the last hand-controller deflections into
  // erasable 042-044 (always zero here: no hand controller yet).
  if (channel == 013 && (value & 0600) == 0600 && !CmOrLm) {
    s->Erasable[0][042] = 0;
    s->Erasable[0][043] = 0;
    s->Erasable[0][044] = 0;
  }
  if (p->out) p->out(p->ctx, channel, value);
}

int ChannelInput(agc_t *s) {
  agc_port_t *p = port_of(s);

  if (p->pro != p->pro_seen) {  // channel 032 bit 14 is 0 while PRO is held
    int v = ReadIO(s, 032);
    WriteIO(s, 032, p->pro ? (v & ~020000) : (v | 020000));
    p->pro_seen = p->pro;
  }

  // One key per ~50 ms of AGC time, the way a hand on a real DSKY would.
  if (p->key_gap) {
    p->key_gap--;
  } else if (p->qtail != p->qhead) {
    WriteIO(s, 015, p->q[p->qtail]);
    s->InterruptRequests[5] = 1;  // KEYRUPT1
    p->qtail = (p->qtail + 1) % KEYQ;
    p->key_gap = 4300;
  }
  return 0;
}

void ChannelRoutine(agc_t *s) { (void)s; }
void ShiftToDeda(agc_t *s, int data) { (void)s; (void)data; }
void RequestRadarData(agc_t *s) { (void)s; }
void BacktraceAdd(agc_t *s, int cause) { (void)s; (void)cause; }
