// Apollo AGC window. See agc95.h.
//
// The CPU task wakes on every FreeRTOS tick (1 ms) and runs the memory cycles
// owed since it started, counted on esp_timer (85333 a second); more than
// 250 ms behind, it skips ahead and counts a slip. Its output channels feed a
// dsky_t under a spinlock; tick() snapshots it 30 times a second and redraws
// only the fields that changed.
#include "agc95.h"

#include <M5Unified.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <stdio.h>
#include <string.h>

#include "agc_port.h"
#include "dsky.h"
#include "gfx.h"
#include "icons95_agc.h"
#include "ui95.h"
#include "win95.h"

namespace agc95 {

using namespace ui95;
UI95_USING_COLORS

namespace {

// ---------------------------------------------------------------- ropes

constexpr size_t ROPE_LEN = 73728;
struct Rope {
  const char *file, *name, *craft;
};
const Rope ROPES[2] = {
    {"/sd/agc/Comanche055.bin", "Comanche055", "CM"},
    {"/sd/agc/Luminary099.bin", "Luminary099", "LM"},
};

// ---------------------------------------------------------------- CPU task

agc_port_t *g_agc = nullptr;
dsky_t g_dsky;
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
int g_rope = 1;                     // index into ROPES
bool g_loaded = false;              // a rope is in the core
TaskHandle_t g_task = nullptr;
SemaphoreHandle_t g_done = nullptr;
volatile bool g_run = false;
volatile uint32_t g_slips = 0;
volatile uint64_t g_cycles = 0;
volatile int64_t g_run_us = 0;
volatile uint32_t g_gap_max_us = 0, g_run_max_us = 0;

void onOutput(void *, int channel, int value) {
  portENTER_CRITICAL(&g_mux);
  dsky_feed(&g_dsky, channel, value);
  portEXIT_CRITICAL(&g_mux);
}

void cpuTask(void *) {
  constexpr double kRate = AGC_MCT_PER_SECOND / 1e6;  // cycles per microsecond
  constexpr uint64_t kSlip = 85333 / 4;
  int64_t t0 = esp_timer_get_time(), prev = t0;
  uint64_t done = 0;
  TickType_t wake = xTaskGetTickCount();
  while (g_run) {
    vTaskDelayUntil(&wake, 1);
    int64_t now = esp_timer_get_time();
    uint32_t gap = (uint32_t)(now - prev);
    prev = now;
    if (gap > g_gap_max_us) g_gap_max_us = gap;
    uint64_t target = (uint64_t)((now - t0) * kRate);
    if (target <= done) continue;
    uint64_t n = target - done;
    if (n > kSlip) {  // too far behind: skip ahead rather than race
      g_slips = g_slips + 1;
      t0 = now - (int64_t)(done / kRate);
      continue;
    }
    agc_port_run(g_agc, (uint32_t)n);
    uint32_t run = (uint32_t)(esp_timer_get_time() - now);
    g_run_us += run;
    if (run > g_run_max_us) g_run_max_us = run;
    done += n;
    g_cycles = agc_port_cycles(g_agc);
  }
  xSemaphoreGive(g_done);
  vTaskDelete(nullptr);
}

void stopCpu() {
  if (!g_task) return;
  g_run = false;
  xSemaphoreTake(g_done, pdMS_TO_TICKS(500));
  g_task = nullptr;
}

bool startCpu() {
  if (g_task || !g_loaded) return g_task != nullptr;
  if (!g_done) g_done = xSemaphoreCreateBinary();
  g_run = true;
  g_slips = 0;
  if (xTaskCreatePinnedToCore(cpuTask, "agc", 8192, nullptr, 5, &g_task, 0) != pdPASS) {
    g_run = false;
    g_task = nullptr;
    return false;
  }
  return true;
}

// Reads ROPES[r] from the card and does a fresh start. The CPU must be stopped.
// Returns nullptr or the reason it failed.
const char *loadRope(int r) {
  if (!g_agc) {
    // PSRAM: the hub's internal RAM is needed by the SD card and Wi-Fi DMA (the core
    // still runs 6x faster than the real AGC from PSRAM).
    g_agc = (agc_port_t *)heap_caps_malloc(agc_port_size(), MALLOC_CAP_SPIRAM);
    if (!g_agc) return "Memória insuficiente para o AGC.";
  }
  FILE *f = fopen(ROPES[r].file, "rb");
  if (!f) return "rope";
  uint8_t *buf = (uint8_t *)heap_caps_malloc(ROPE_LEN, MALLOC_CAP_SPIRAM);
  if (!buf) {
    fclose(f);
    return "Memória insuficiente para o AGC.";
  }
  size_t n = fread(buf, 1, ROPE_LEN, f);
  fclose(f);
  const char *err = nullptr;
  if (n != ROPE_LEN) err = "size";
  else {
    portENTER_CRITICAL(&g_mux);
    dsky_reset(&g_dsky);
    portEXIT_CRITICAL(&g_mux);
    if (agc_port_init(g_agc, buf, ROPE_LEN, onOutput, nullptr)) err = "size";
  }
  heap_caps_free(buf);
  g_loaded = !err;
  if (!err) g_rope = r;
  return err;
}

void freeCore() {
  stopCpu();
  if (g_agc) heap_caps_free(g_agc);
  g_agc = nullptr;
  g_loaded = false;
}

void snapshot(dsky_view_t *v, uint32_t *serial = nullptr) {
  dsky_t d;
  portENTER_CRITICAL(&g_mux);
  d = g_dsky;
  portEXIT_CRITICAL(&g_mux);
  dsky_view(&d, v);
  if (serial) *serial = d.serial;
}

void agcKey(int code) {
  if (code >= 0 && g_loaded) agc_port_key(g_agc, code);
}
void agcPro(bool on) {
  if (g_loaded) agc_port_pro(g_agc, on);
}

// ---------------------------------------------------------------- layout (200 %)

constexpr int WW = 940, WH = 664, WX = (gfx::W - WW) / 2, WY = (672 - WH) / 2;
constexpr int MB_Y = WY + 8 + TITLE_H + 2, MB_H = 36;
constexpr int CX = WX + 8, CW = WW - 16;
constexpr int SB_H = 32, SB_Y = WY + WH - 8 - SB_H - 2;
constexpr int BX = CX + 4, BY = MB_Y + MB_H + 4, BW = CW - 8, BH = SB_Y - 6 - BY;

// lamp panel (left) and EL display (right), as on the real DSKY
constexpr int LW = 150, LH = 38, LGAP = 6, TOP_H = 7 * (LH + LGAP) - LGAP;
constexpr int EW = 400, EH = TOP_H, TOP_W = 2 * LW + 10 + 30 + EW;
constexpr int TY = BY + 12, LX = BX + (BW - TOP_W) / 2, EX = LX + 2 * LW + 10 + 30, EY = TY;

constexpr float DIG = 0.875f;  // Font7 (32 x 48) scaled: 28 x 42 digits
constexpr int DW = 28, DH = 42;
constexpr int COMP_X = EX + 20, COMP_Y = EY + 14, COMP_W = 100, COMP_H = 64;
constexpr int PROG_X = EX + EW - 24 - 2 * DW, PROG_Y = EY + 32;
constexpr int VERB_X = EX + 24, NOUN_X = PROG_X, VN_Y = EY + 108;
constexpr int REG_X = EX + EW - 24 - 6 * DW, REG_Y0 = EY + 162, REG_DY = 46;

// keypad
constexpr int KW = 112, KH = 58, KGX = 8, KGY = 8;
constexpr int KX0 = BX + (BW - (7 * KW + 6 * KGX)) / 2, KY0 = TY + TOP_H + 16;
constexpr int colX(int c) { return KX0 + c * (KW + KGX); }
constexpr int rowY(int r) { return KY0 + r * (KH + KGY); }
constexpr int halfY(int r) { return KY0 + (KH + KGY) / 2 + r * (KH + KGY); }
constexpr int PRO = -2;

struct Key {
  const char *top, *bottom;
  int code, x, y;
};
const Key KEYS[] = {
    {"VERB", nullptr, AGC_KEY_VERB, colX(0), halfY(0)}, {"NOUN", nullptr, AGC_KEY_NOUN, colX(0), halfY(1)},
    {"+", nullptr, AGC_KEY_PLUS, colX(1), rowY(0)},     {"-", nullptr, AGC_KEY_MINUS, colX(1), rowY(1)},
    {"0", nullptr, AGC_KEY_0, colX(1), rowY(2)},        {"7", nullptr, AGC_KEY_7, colX(2), rowY(0)},
    {"4", nullptr, AGC_KEY_4, colX(2), rowY(1)},        {"1", nullptr, AGC_KEY_1, colX(2), rowY(2)},
    {"8", nullptr, AGC_KEY_8, colX(3), rowY(0)},        {"5", nullptr, AGC_KEY_5, colX(3), rowY(1)},
    {"2", nullptr, AGC_KEY_2, colX(3), rowY(2)},        {"9", nullptr, AGC_KEY_9, colX(4), rowY(0)},
    {"6", nullptr, AGC_KEY_6, colX(4), rowY(1)},        {"3", nullptr, AGC_KEY_3, colX(4), rowY(2)},
    {"CLR", nullptr, AGC_KEY_CLR, colX(5), rowY(0)},    {"PRO", nullptr, PRO, colX(5), rowY(1)},
    {"KEY", "REL", AGC_KEY_KREL, colX(5), rowY(2)},     {"ENTR", nullptr, AGC_KEY_ENTR, colX(6), halfY(0)},
    {"RSET", nullptr, AGC_KEY_RSET, colX(6), halfY(1)},
};
constexpr int NKEYS = sizeof KEYS / sizeof KEYS[0];

struct Lamp {
  int id;
  bool amber;
};
const Lamp LAMPS[7][2] = {
    {{DSKY_L_UPLINK, false}, {DSKY_L_TEMP, true}},     {{DSKY_L_NO_ATT, false}, {DSKY_L_GIMBAL_LOCK, true}},
    {{DSKY_L_STBY, false}, {DSKY_L_PROG, true}},       {{DSKY_L_KEY_REL, false}, {DSKY_L_RESTART, true}},
    {{DSKY_L_OPR_ERR, false}, {DSKY_L_TRACKER, true}}, {{DSKY_L_PRIO_DISP, false}, {DSKY_L_ALT, true}},
    {{DSKY_L_NO_DAP, false}, {DSKY_L_VEL, true}},
};

// status bar panels
constexpr int SP0_X = CX + 4, SP0_W = 300, SP1_X = SP0_X + SP0_W + 4, SP1_W = 300;
constexpr int SP2_X = SP1_X + SP1_W + 4, SP2_W = CX + CW - 4 - SP2_X;

uint16_t C_BODY, C_PANEL, C_EL, C_EL_DIM, C_KEY, C_KEY_ON, C_LAMP_OFF, C_WHITE_ON, C_AMBER_ON, C_LABEL;
void initColours() {
  C_BODY = c(0x585a5c);
  C_PANEL = c(0x121412);
  C_EL = c(0x78ff6e);
  C_EL_DIM = c(0x102210);
  C_KEY = c(0x282a2c);
  C_KEY_ON = c(0x6e7074);
  C_LAMP_OFF = c(0x96968c);
  C_WHITE_ON = c(0xfafaeb);
  C_AMBER_ON = c(0xffbe28);
  C_LABEL = c(0x3c3c3a);
}

// ---------------------------------------------------------------- menus

enum Cmd : uint8_t { C_SEP, C_RESTART, C_EXIT, C_CM, C_LM, C_LAMPS, C_CLOCK, C_ABOUT };
struct MItem {
  const char *label;  // '&' marks the underlined letter
  const char *accel;
  Cmd cmd;
};
constexpr int N_MENUS = 3, MAX_ITEMS = 6;
const char *const MENUS[N_MENUS] = {"&Arquivo", "A&GC", "Aj&uda"};
const MItem ITEMS[N_MENUS][MAX_ITEMS] = {
    {{"&Reiniciar", "Ctrl+R", C_RESTART}, {"-", nullptr, C_SEP}, {"Sai&r", "Ctrl+W", C_EXIT}},
    {{"&Luminary099 (Módulo Lunar)", nullptr, C_LM}, {"&Comanche055 (Módulo de Comando)", nullptr, C_CM},
     {"-", nullptr, C_SEP}, {"&Teste das lâmpadas (V35E)", nullptr, C_LAMPS},
     {"&Relógio da missão (V16N36E)", nullptr, C_CLOCK}},
    {{"&Sobre o Apollo AGC", nullptr, C_ABOUT}},
};
constexpr int MI_H = 36, SEP_H = 16;

inline bool isSep(const MItem &it) { return it.label && it.label[0] == '-'; }
int itemCount(int m) {
  int n = 0;
  while (n < MAX_ITEMS && ITEMS[m][n].label) n++;
  return n;
}

void plain(const char *s, char *out, int cap, int *ul) {
  int j = 0;
  *ul = -1;
  for (; *s && j < cap - 1; s++) {
    if (*s == '&' && s[1]) {
      *ul = j;
      continue;
    }
    out[j++] = *s;
  }
  out[j] = 0;
}

int textAcc(const char *label, int x, int y, uint16_t col) {
  char t[64];
  int ul;
  plain(label, t, sizeof t, &ul);
  int w = text(t, x, y, col);
  if (ul >= 0) {
    char pre[64], ch[8];
    memcpy(pre, t, ul);
    pre[ul] = 0;
    int n = 1;
    while ((t[ul + n] & 0xc0) == 0x80) n++;  // UTF-8 continuation
    memcpy(ch, t + ul, n);
    ch[n] = 0;
    cv().fillRect(x + textWidth(pre), y + ASCENT + 2, textWidth(ch), S, col);
  }
  return w;
}
int accWidth(const char *label) {
  char t[64];
  int ul;
  plain(label, t, sizeof t, &ul);
  return textWidth(t);
}

// ---------------------------------------------------------------- UI state

bool s_open = false;
void (*s_on_close)() = nullptr;

enum Dlg : uint8_t { D_NONE, D_MENU, D_MSG, D_ABOUT };
Dlg s_dlg = D_NONE;
int s_menu = -1, s_msel = -1;
bool s_ctrl = false, s_alt = false;
int s_down = -1;                 // key under the finger
uint32_t s_pro_release_ms = 0;   // serial "pro": PRO held until then
MsgBox s_mb;
char s_msg[200] = "";

dsky_view_t s_shown;
bool s_shown_valid = false;
uint32_t s_last_draw = 0, s_last_status = 0;
char s_status[3][64];
// for the status bar's speed: cycles and run time at the last update
uint64_t s_sb_c0 = 0;
int64_t s_sb_t0 = 0, s_sb_r0 = 0;

bool enabled(Cmd c) {
  switch (c) {
    case C_RESTART: case C_LAMPS: case C_CLOCK: return g_loaded;
    default: return true;
  }
}
bool checked(Cmd c) { return (c == C_LM && g_rope == 1) || (c == C_CM && g_rope == 0); }

// ---------------------------------------------------------------- drawing

inline void present(bool p, int x, int y, int w, int h) {
  if (p) gfx::present(x, y, w, h);
}

void drawTitle(bool p) {
  char t[64];
  snprintf(t, sizeof t, "%s - Apollo AGC", ROPES[g_rope].name);
  titleBar(WX + 8, WY + 8, WW - 16, t, ICO95_AGC_16);
  present(p, WX + 8, WY + 8, WW - 16, TITLE_H);
}

int menuX(int i) {
  int x = CX + 4;
  for (int t = 0; t < i; t++) x += accWidth(MENUS[t]) + 24;
  return x;
}

void drawMenuBar(bool p) {
  auto &k = cv();
  k.fillRect(CX, MB_Y, CW, MB_H, FACE);
  for (int i = 0; i < N_MENUS; i++) {
    int x = menuX(i), w = accWidth(MENUS[i]) + 24;
    int o = s_menu == i ? S : 0;
    if (s_menu == i) frame(x, MB_Y + 2, w, MB_H - 4, SHADOW, HI);
    textAcc(MENUS[i], x + 12 + o, centreY(MB_Y, MB_H) + o, INK);
  }
  present(p, CX, MB_Y, CW, MB_H);
}

int ddWidth(int m) {
  int w = 0, n = itemCount(m);
  for (int i = 0; i < n; i++) {
    const MItem &it = ITEMS[m][i];
    if (isSep(it)) continue;
    int iw = accWidth(it.label) + (it.accel ? textWidth(it.accel) + 48 : 0);
    if (iw > w) w = iw;
  }
  return w + 40 + 36 + 8;
}
int ddHeight(int m) {
  int h = 8, n = itemCount(m);
  for (int i = 0; i < n; i++) h += !isSep(ITEMS[m][i]) ? MI_H : SEP_H;
  return h;
}
int ddItemY(int m, int i) {
  int y = MB_Y + MB_H + 4;
  for (int j = 0; j < i; j++) y += !isSep(ITEMS[m][j]) ? MI_H : SEP_H;
  return y;
}

void drawDropdown() {
  if (s_menu < 0) return;
  auto &k = cv();
  int m = s_menu, n = itemCount(m), x = menuX(m), y = MB_Y + MB_H, w = ddWidth(m), h = ddHeight(m);
  k.fillRect(x, y, w, h, FACE);
  raised(x, y, w, h);
  for (int i = 0; i < n; i++) {
    const MItem &it = ITEMS[m][i];
    int iy = ddItemY(m, i);
    if (isSep(it)) {
      k.fillRect(x + 6, iy + SEP_H / 2 - 2, w - 12, S, SHADOW);
      k.fillRect(x + 6, iy + SEP_H / 2, w - 12, S, HI);
      continue;
    }
    bool en = enabled(it.cmd), sel = i == s_msel;
    if (sel) k.fillRect(x + 6, iy, w - 12, MI_H, NAVY);
    int ty = centreY(iy, MI_H);
    uint16_t col = sel ? (en ? WHITE : GREYTXT) : INK;
    if (checked(it.cmd)) k.fillCircle(x + 22, iy + MI_H / 2, 5, col);  // radio item bullet
    if (!en && !sel) {
      textAcc(it.label, x + 40 + S, ty + S, HI);
      if (it.accel) text(it.accel, x + w - 36 + S, ty + S, HI, false, top_right);
      col = GREYTXT;
    }
    textAcc(it.label, x + 40, ty, col);
    if (it.accel) text(it.accel, x + w - 36, ty, col, false, top_right);
  }
  gfx::present(x, y, w, h);
}

// --- DSKY

void lampRect(int row, int col, int &x, int &y) {
  x = LX + col * (LW + 10);
  y = TY + row * (LH + LGAP);
}

void drawLamp(int row, int col, bool on, bool p) {
  auto &k = cv();
  const Lamp &l = LAMPS[row][col];
  int x, y;
  lampRect(row, col, x, y);
  k.fillRect(x, y, LW, LH, C_BODY);
  k.fillRoundRect(x, y, LW, LH, 4, on ? (l.amber ? C_AMBER_ON : C_WHITE_ON) : C_LAMP_OFF);
  k.setFont(&fonts::FreeSansBold9pt7b);
  k.setTextSize(1);
  k.setTextDatum(middle_center);
  k.setTextColor(on ? TFT_BLACK : C_LABEL);
  k.drawString(dsky_lamp_name(l.id), x + LW / 2, y + LH / 2);
  present(p, x, y, LW, LH);
}

void drawDigits(const char *s, int x, int y, bool p) {
  auto &k = cv();
  int n = strlen(s);
  k.fillRect(x, y, n * DW, DH, C_PANEL);
  k.setFont(&fonts::Font7);
  k.setTextSize(DIG);
  k.setTextDatum(top_left);
  for (int i = 0; i < n; i++) {
    k.setTextColor(C_EL_DIM);
    k.drawChar('8', x + i * DW, y);
    if (s[i] != ' ') {
      k.setTextColor(C_EL);
      k.drawChar(s[i], x + i * DW, y);
    }
  }
  present(p, x, y, n * DW, DH);
}

void drawSign(char sign, int x, int y, bool p) {
  auto &k = cv();
  k.fillRect(x, y, DW, DH, C_PANEL);
  int cx = x + DW / 2, cy = y + DH / 2;
  k.fillRect(cx - 11, cy - 2, 22, 5, sign == '+' || sign == '-' ? C_EL : C_EL_DIM);
  k.fillRect(cx - 2, cy - 11, 5, 22, sign == '+' ? C_EL : C_EL_DIM);
  present(p, x, y, DW, DH);
}

void drawLabel(const char *s, int x, int y, int w) {
  auto &k = cv();
  k.fillRect(x, y, w, 20, C_EL);
  k.setFont(&fonts::FreeSansBold9pt7b);
  k.setTextSize(1);
  k.setTextDatum(middle_center);
  k.setTextColor(TFT_BLACK);
  k.drawString(s, x + w / 2, y + 10);
}

void drawCompActy(bool on, bool p) {
  auto &k = cv();
  k.fillRoundRect(COMP_X, COMP_Y, COMP_W, COMP_H, 4, on ? C_EL : C_PANEL);
  if (!on) k.drawRoundRect(COMP_X, COMP_Y, COMP_W, COMP_H, 4, C_EL_DIM);
  k.setFont(&fonts::FreeSansBold9pt7b);
  k.setTextSize(1);
  k.setTextDatum(middle_center);
  k.setTextColor(on ? TFT_BLACK : C_EL_DIM);
  k.drawString("COMP", COMP_X + COMP_W / 2, COMP_Y + COMP_H / 2 - 10);
  k.drawString("ACTY", COMP_X + COMP_W / 2, COMP_Y + COMP_H / 2 + 10);
  present(p, COMP_X, COMP_Y, COMP_W, COMP_H);
}

void drawKey(int i, bool down, bool p) {
  auto &k = cv();
  const Key &key = KEYS[i];
  k.fillRect(key.x, key.y, KW, KH, C_BODY);
  k.fillRoundRect(key.x, key.y, KW, KH, 6, down ? C_KEY_ON : C_KEY);
  k.drawRoundRect(key.x, key.y, KW, KH, 6, TFT_BLACK);
  bool big = (key.top[0] >= '0' && key.top[0] <= '9') || !strcmp(key.top, "+") || !strcmp(key.top, "-");
  k.setFont(big ? &fonts::FreeSansBold18pt7b : &fonts::FreeSansBold12pt7b);
  k.setTextSize(1);
  k.setTextDatum(middle_center);
  k.setTextColor(TFT_WHITE);
  int cx = key.x + KW / 2, cy = key.y + KH / 2;
  if (key.bottom) {
    k.drawString(key.top, cx, cy - 12);
    k.drawString(key.bottom, cx, cy + 12);
  } else {
    k.drawString(key.top, cx, cy);
  }
  present(p, key.x, key.y, KW, KH);
}

int keyAt(int x, int y) {
  for (int i = 0; i < NKEYS; i++)
    if (inside(x, y, KEYS[i].x, KEYS[i].y, KW, KH)) return i;
  return -1;
}

void refreshDsky(const dsky_view_t &v, bool p) {
  const dsky_view_t &o = s_shown;
  bool all = !s_shown_valid;
  if (all || o.lamp[DSKY_L_COMP_ACTY] != v.lamp[DSKY_L_COMP_ACTY]) drawCompActy(v.lamp[DSKY_L_COMP_ACTY], p);
  if (all || strcmp(o.prog, v.prog)) drawDigits(v.prog, PROG_X, PROG_Y, p);
  if (all || strcmp(o.verb, v.verb)) drawDigits(v.verb, VERB_X, VN_Y, p);
  if (all || strcmp(o.noun, v.noun)) drawDigits(v.noun, NOUN_X, VN_Y, p);
  for (int i = 0; i < 3; i++) {
    if (!all && !strcmp(o.r[i], v.r[i])) continue;
    int y = REG_Y0 + i * REG_DY;
    if (all || o.r[i][0] != v.r[i][0]) drawSign(v.r[i][0], REG_X, y, p);
    drawDigits(v.r[i] + 1, REG_X + DW, y, p);
  }
  for (int r = 0; r < 7; r++)
    for (int c = 0; c < 2; c++) {
      int id = LAMPS[r][c].id;
      if (all || o.lamp[id] != v.lamp[id]) drawLamp(r, c, v.lamp[id], p);
    }
  s_shown = v;
  s_shown_valid = true;
}

void drawBody() {
  auto &k = cv();
  sunken(BX, BY, BW, BH);
  k.fillRect(BX + 4, BY + 4, BW - 8, BH - 8, C_BODY);
  k.fillRoundRect(EX - 8, EY - 4, EW + 16, EH + 8, 8, C_PANEL);
  drawLabel("PROG", PROG_X, PROG_Y - 22, 2 * DW);
  drawLabel("VERB", VERB_X, VN_Y - 22, 2 * DW);
  drawLabel("NOUN", NOUN_X, VN_Y - 22, 2 * DW);
  for (int i = 0; i < 3; i++) k.fillRect(REG_X - 4, REG_Y0 + i * REG_DY - 4, 6 * DW + 8, 2, C_EL);
  for (int i = 0; i < NKEYS; i++) drawKey(i, i == s_down, false);
  s_shown_valid = false;
  dsky_view_t v;
  snapshot(&v);
  refreshDsky(v, false);
}

// mission time, speed since the last update, slips
void statusText() {
  snprintf(s_status[0], sizeof s_status[0], "%s (%s)", ROPES[g_rope].name, ROPES[g_rope].craft);
  if (!g_loaded) {
    snprintf(s_status[1], sizeof s_status[1], "Parado");
    s_status[2][0] = 0;
    return;
  }
  uint32_t cs = agc_port_time_cs(g_agc), s = cs / 100;
  snprintf(s_status[1], sizeof s_status[1], "Tempo da missão %03u:%02u:%02u", (unsigned)(s / 3600),
           (unsigned)(s / 60 % 60), (unsigned)(s % 60));
  int64_t now = esp_timer_get_time(), run = g_run_us;
  uint64_t cyc = g_cycles;
  if (s_sb_t0 && now > s_sb_t0 && g_task) {
    double secs = (now - s_sb_t0) / 1e6;
    double speed = (cyc - s_sb_c0) / secs / AGC_MCT_PER_SECOND;
    int busy = (int)((run - s_sb_r0) / 1e4 / secs + 0.5);
    unsigned m = (unsigned)(speed * 1000 + 0.5);
    snprintf(s_status[2], sizeof s_status[2], "%u,%03ux · CPU %d%% · %u atraso%s", m / 1000, m % 1000, busy,
             (unsigned)g_slips, g_slips == 1 ? "" : "s");
  } else if (!g_task) {
    snprintf(s_status[2], sizeof s_status[2], "Parado");
  } else {
    s_status[2][0] = 0;
  }
  s_sb_t0 = now;
  s_sb_c0 = cyc;
  s_sb_r0 = run;
}

void drawStatus(bool p) {
  auto &k = cv();
  k.fillRect(CX, SB_Y, CW, SB_H, FACE);
  const int xs[3] = {SP0_X, SP1_X, SP2_X}, ws[3] = {SP0_W, SP1_W, SP2_W};
  for (int i = 0; i < 3; i++) {
    frame(xs[i], SB_Y, ws[i], SB_H, SHADOW, HI);
    k.setClipRect(xs[i] + 4, SB_Y, ws[i] - 8, SB_H);
    text(s_status[i], xs[i] + 8, centreY(SB_Y, SB_H), INK);
    k.clearClipRect();
  }
  present(p, CX, SB_Y, CW, SB_H);
}

void drawWindow() {
  window(WX, WY, WW, WH, "", ICO95_AGC_16);
  drawTitle(false);
  drawMenuBar(false);
  drawBody();
  drawStatus(false);
}

constexpr int AB_W = 720, AB_H = 340, AB_X = (gfx::W - AB_W) / 2, AB_Y = (672 - AB_H) / 2, AB_BY = AB_Y + AB_H - 70;
void drawAbout() {
  auto &k = cv();
  window(AB_X, AB_Y, AB_W, AB_H, "Sobre o Apollo AGC", ICO95_AGC_16);
  drawIcon95(k, ICO95_AGC_32, AB_X + 28, AB_Y + 66, 2);
  text("Apollo AGC", AB_X + 120, AB_Y + 64, INK, true);
  text("O computador de bordo da Apollo 11, em tempo real.", AB_X + 120, AB_Y + 98, INK);
  text("Luminary099 (LM) e Comanche055 (CM), MIT/IL, 1969.", AB_X + 120, AB_Y + 128, INK);
  text("CPU: yaAGC, Virtual AGC (GPL) © Ronald S. Burkey.", AB_X + 120, AB_Y + 158, INK);
  k.fillRect(AB_X + 120, AB_Y + 200, AB_W - 144, S, SHADOW);
  k.fillRect(AB_X + 120, AB_Y + 200 + S, AB_W - 144, S, HI);
  text("© 2026 Eliel Felipe Junior", AB_X + 24, AB_BY + 10, INK);
  defButton(AB_X + AB_W - 174, AB_BY, 150, 44, "OK", true);
  gfx::present(AB_X, AB_Y, AB_W, AB_H);
}

void drawAll() {
  drawWindow();
  gfx::present(0, 0, gfx::W, 672);
  switch (s_dlg) {
    case D_MENU: drawDropdown(); break;
    case D_MSG: s_mb = msgbox("Apollo AGC", s_msg, "OK"); break;
    case D_ABOUT: drawAbout(); break;
    default: break;
  }
}

void showMsg(const char *m) {
  snprintf(s_msg, sizeof s_msg, "%s", m);
  s_dlg = D_MSG;
  s_menu = -1;
  if (s_open) drawAll();
}

// Loads rope r and starts the CPU; a message box says what is missing.
bool boot(int r) {
  stopCpu();
  const char *err = loadRope(r);
  if (err) {
    char m[200];
    if (!strcmp(err, "rope") || !strcmp(err, "size"))
      snprintf(m, sizeof m, "%s %s. Copie a rope montada pelo tab5-agc (73.728 bytes) para %s no cartão.",
               ROPES[r].file + 3, !strcmp(err, "rope") ? "não foi encontrado" : "tem o tamanho errado",
               "/agc");
    else
      snprintf(m, sizeof m, "%s", err);
    g_rope = r;
    statusText();
    showMsg(m);
    return false;
  }
  startCpu();
  s_sb_t0 = 0;
  statusText();
  if (s_open && s_dlg == D_NONE) drawAll();
  return true;
}

void typeKeys(const char *s) {
  for (; *s; s++) agcKey(agc_key_from_char(*s));
}

void run(Cmd c) {
  switch (c) {
    case C_RESTART: boot(g_rope); break;
    case C_EXIT: close(true); break;
    case C_LM: boot(1); break;
    case C_CM: boot(0); break;
    case C_LAMPS: typeKeys("V35E"); break;
    case C_CLOCK: typeKeys("V16N36E"); break;
    case C_ABOUT:
      s_dlg = D_ABOUT;
      drawAbout();
      break;
    default: break;
  }
}

void openMenu(int m) {
  bool was = s_dlg == D_MENU;
  s_dlg = D_MENU;
  s_menu = m;
  s_msel = -1;
  if (was) drawAll();
  else {
    drawMenuBar(true);
    drawDropdown();
  }
}

void closeMenu() {
  s_dlg = D_NONE;
  s_menu = -1;
  drawAll();
}

void pickMenu(int m, int i) {
  const MItem &it = ITEMS[m][i];
  if (isSep(it) || !enabled(it.cmd)) return;
  s_dlg = D_NONE;
  s_menu = -1;
  drawAll();
  run(it.cmd);
}

void closeDialog() {
  s_dlg = D_NONE;
  drawAll();
}

void printDsky(Print &out) {
  dsky_view_t v;
  snapshot(&v);
  out.printf("DSKY PROG %s VERB %s NOUN %s R1 %s R2 %s R3 %s |", v.prog, v.verb, v.noun, v.r[0], v.r[1], v.r[2]);
  for (int i = 0; i < DSKY_L_COUNT; i++)
    if (v.lamp[i] && i != DSKY_L_COMP_ACTY) out.printf(" [%s]", dsky_lamp_name(i));
  out.println();
}

}  // namespace

// ---------------------------------------------------------------- public API

void open(void (*on_close)()) {
  s_on_close = on_close;
  if (!s_open) {
    initColours();
    s_open = true;
    s_dlg = D_NONE;
    s_menu = -1;
    s_down = -1;
    s_ctrl = s_alt = false;
    statusText();
    drawAll();
    boot(g_rope);
    return;
  }
  drawAll();
}

void close(bool notify) {
  if (!s_open) return;
  freeCore();
  s_open = false;
  s_dlg = D_NONE;
  s_menu = -1;
  s_pro_release_ms = 0;
  if (notify && s_on_close) s_on_close();
}

bool isOpen() { return s_open; }

void touch(int x, int y, int phase) {
  if (!s_open) return;
  switch (s_dlg) {
    case D_MENU: {
      if (phase != 0) return;
      int m = s_menu, w = ddWidth(m), mx = menuX(m);
      if (inside(x, y, mx, MB_Y + MB_H, w, ddHeight(m))) {
        int n = itemCount(m);
        for (int i = 0; i < n; i++) {
          int iy = ddItemY(m, i), ih = !isSep(ITEMS[m][i]) ? MI_H : SEP_H;
          if (y >= iy && y < iy + ih) {
            if (!isSep(ITEMS[m][i]) && enabled(ITEMS[m][i].cmd)) pickMenu(m, i);
            return;
          }
        }
        return;
      }
      if (inside(x, y, CX, MB_Y, CW, MB_H)) {
        for (int i = 0; i < N_MENUS; i++)
          if (inside(x, y, menuX(i), MB_Y, accWidth(MENUS[i]) + 24, MB_H)) {
            if (i == m) return closeMenu();
            return openMenu(i);
          }
      }
      return closeMenu();
    }
    case D_MSG:
      if (phase == 0 && (inside(x, y, s_mb.bx[0], s_mb.by, s_mb.bw, s_mb.bh) ||
                         hitClose(x, y, s_mb.x + 8, s_mb.y + 8, s_mb.w - 16)))
        closeDialog();
      return;
    case D_ABOUT:
      if (phase == 0 && (inside(x, y, AB_X + AB_W - 174, AB_BY, 150, 44) || hitClose(x, y, AB_X + 8, AB_Y + 8, AB_W - 16)))
        closeDialog();
      return;
    default: break;
  }
  // main window: keys go down on touch, PRO is held until the finger lifts
  if (phase == 2) {
    if (s_down >= 0) {
      if (KEYS[s_down].code == PRO && !s_pro_release_ms) agcPro(false);
      drawKey(s_down, false, true);
      s_down = -1;
    }
    return;
  }
  if (phase != 0) return;
  if (hitClose(x, y, WX + 8, WY + 8, WW - 16)) return run(C_EXIT);
  if (inside(x, y, CX, MB_Y, CW, MB_H)) {
    for (int i = 0; i < N_MENUS; i++)
      if (inside(x, y, menuX(i), MB_Y, accWidth(MENUS[i]) + 24, MB_H)) return openMenu(i);
    return;
  }
  int k = keyAt(x, y);
  if (k < 0) return;
  if (s_down >= 0) drawKey(s_down, false, true);
  s_down = k;
  drawKey(k, true, true);
  if (KEYS[k].code == PRO) agcPro(true);
  else agcKey(KEYS[k].code);
}

void key(const char *k) {
  if (!s_open) return;
  if (!strcmp(k, "Ctrl")) {
    s_ctrl = !s_ctrl;
    s_alt = false;
    return;
  }
  if (!strcmp(k, "Alt")) {
    if (s_dlg == D_MENU) return closeMenu();
    s_alt = !s_alt;
    s_ctrl = false;
    return;
  }
  bool ctrl = s_ctrl, alt = s_alt;
  s_ctrl = s_alt = false;
  char ch = k[0] && !k[1] ? (char)tolower((unsigned char)k[0]) : 0;
  switch (s_dlg) {
    case D_MENU: {
      int m = s_menu, n = itemCount(m);
      if (!strcmp(k, "Esc")) return closeMenu();
      if (!strcmp(k, "Left")) return openMenu((m + N_MENUS - 1) % N_MENUS);
      if (!strcmp(k, "Right")) return openMenu((m + 1) % N_MENUS);
      if (!strcmp(k, "Up") || !strcmp(k, "Down")) {
        int d = !strcmp(k, "Up") ? -1 : 1, i = s_msel;
        for (int t = 0; t < n; t++) {
          i = ((i < 0 ? (d > 0 ? -1 : 0) : i) + d + n) % n;
          if (!isSep(ITEMS[m][i])) break;
        }
        s_msel = i;
        drawDropdown();
        return;
      }
      if ((!strcmp(k, "Enter") || !strcmp(k, "Space")) && s_msel >= 0) return pickMenu(m, s_msel);
      if (ch)
        for (int i = 0; i < n; i++) {
          const char *a = ITEMS[m][i].label ? strchr(ITEMS[m][i].label, '&') : nullptr;
          if (a && tolower((unsigned char)a[1]) == ch && enabled(ITEMS[m][i].cmd)) return pickMenu(m, i);
        }
      return;
    }
    case D_MSG:
    case D_ABOUT:
      if (!strcmp(k, "Esc") || !strcmp(k, "Enter") || !strcmp(k, "Space")) closeDialog();
      return;
    default: break;
  }
  if (ctrl && ch) {
    if (ch == 'r') run(C_RESTART);
    else if (ch == 'w') run(C_EXIT);
    return;
  }
  if (alt && ch) {
    for (int i = 0; i < N_MENUS; i++) {
      const char *a = strchr(MENUS[i], '&');
      if (a && tolower((unsigned char)a[1]) == ch) return openMenu(i);
    }
    return;
  }
  if (!strcmp(k, "Enter")) return agcKey(AGC_KEY_ENTR);
  if (ch) agcKey(agc_key_from_char(ch));
}

void tick() {
  if (!s_open) return;
  uint32_t ms = millis();
  if (s_pro_release_ms && (int32_t)(ms - s_pro_release_ms) >= 0) {
    agcPro(false);
    s_pro_release_ms = 0;
  }
  if (s_dlg != D_NONE) return;
  if (ms - s_last_draw >= 33) {
    s_last_draw = ms;
    dsky_view_t v;
    snapshot(&v);
    refreshDsky(v, true);
  }
  if (ms - s_last_status >= 1000) {
    s_last_status = ms;
    statusText();
    drawStatus(true);
  }
}

void command(char *args, Print &out) {
  char *verb = strtok(args, " ");
  char *rest = strtok(nullptr, "");
  if (!verb || !strcmp(verb, "status")) {
    out.printf("agc %s, %s, cpu %s, core in %s\n", s_open ? "open" : "closed", ROPES[g_rope].name,
               g_task ? "running" : "stopped", g_agc ? "PSRAM" : "none");
    out.println("OK");
    return;
  }
  if (!strcmp(verb, "open")) {
    out.println("OK");  // apps::command opened it
    return;
  }
  if (!strcmp(verb, "close")) {
    close(true);
    out.println("OK");
    return;
  }
  if (!s_open || !g_loaded) {
    out.println("not running");
    out.println("ERR");
    return;
  }
  if (!strcmp(verb, "keys") && rest) {
    for (char *p = rest; *p; p++) {
      if (*p == 'P' || *p == 'p') {
        agcPro(true);
        s_pro_release_ms = millis() + 500;
      } else {
        agcKey(agc_key_from_char(*p));
      }
    }
    out.println("OK");
  } else if (!strcmp(verb, "pro")) {
    int ms = rest ? atoi(rest) : 500;
    agcPro(true);
    s_pro_release_ms = millis() + (ms > 0 ? ms : 500);
    out.println("OK");
  } else if (!strcmp(verb, "dsky")) {
    printDsky(out);
    out.println("OK");
  } else if (!strcmp(verb, "time")) {
    out.printf("TIME %lu cs, uptime %lld us\n", (unsigned long)agc_port_time_cs(g_agc),
               (long long)esp_timer_get_time());
    out.println("OK");
  } else if (!strcmp(verb, "speed")) {
    static uint64_t c0;
    static int64_t t0, r0;
    int64_t now = esp_timer_get_time(), run = g_run_us;
    uint64_t cyc = g_cycles;
    if (t0 && now > t0) {
      double secs = (now - t0) / 1e6;
      out.printf("SPEED %.4fx real time, AGC task busy %.1f%%, step gap max %u us, step max %u us, slips %u\n",
                 (cyc - c0) / secs / AGC_MCT_PER_SECOND, (run - r0) / 1e4 / secs, (unsigned)g_gap_max_us,
                 (unsigned)g_run_max_us, (unsigned)g_slips);
    }
    g_gap_max_us = 0;
    g_run_max_us = 0;
    c0 = cyc;
    t0 = now;
    r0 = run;
    out.println("OK");
  } else if (!strcmp(verb, "rope") && rest) {
    int r = !strcasecmp(rest, "cm") ? 0 : !strcasecmp(rest, "lm") ? 1 : -1;
    if (r < 0) return (void)out.println("ERR");
    out.println(boot(r) ? "OK" : "ERR");
  } else if (!strcmp(verb, "restart")) {
    out.println(boot(g_rope) ? "OK" : "ERR");
  } else {
    out.println("ERR");
  }
}

}  // namespace agc95
