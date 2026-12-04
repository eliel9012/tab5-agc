// Apollo Guidance Computer for the M5Stack Tab5.
//
// The yaAGC CPU core (core/) runs in its own FreeRTOS task, paced to the real
// AGC clock (85333 memory cycles a second). Its output channels rebuild the
// DSKY, drawn full screen with a touch keypad. The same DSKY is on the USB
// serial port: type V N E C R K + - 0-9 for the keys, P for PRO (Z holds it
// 3 s, for standby), T for the mission clock, ? to print
// the display, S for speed, !L / !C to restart with the LM / CM rope, q to go
// back to the hub.
//
// Copyright (C) 2026 Eliel Felipe Junior. GPL-2.0-or-later.
#include <M5Unified.h>
#include <Wire.h>
#include <esp_partition.h>
#include <esp_timer.h>

#include "agc_port.h"
#include "dsky.h"

extern "C" {
extern const uint8_t rope_Comanche055[], rope_Luminary099[];
extern const size_t rope_Comanche055_len, rope_Luminary099_len;
}

namespace {

constexpr int W = 1280, H = 720;

// ---------------------------------------------------------------- AGC task

agc_port_t *g_agc;
dsky_t g_dsky;                     // written by the AGC task under g_mux
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
volatile int g_rope = 1;           // 0 = Comanche055 (CM), 1 = Luminary099 (LM)
volatile int g_reload = -1;        // rope to restart with, -1 = none
volatile uint32_t g_slips = 0;     // times the core fell >250 ms behind
volatile uint64_t g_cycles = 0;
volatile int64_t g_run_us = 0;     // time spent inside agc_port_run
volatile uint32_t g_gap_max_us = 0;  // longest time between two steps (since S)
volatile uint32_t g_run_max_us = 0;  // longest single step (since S)

const char *rope_name(int r) { return r ? "Luminary099 (LM)" : "Comanche055 (CM)"; }

void on_output(void *, int channel, int value) {
  portENTER_CRITICAL(&g_mux);
  dsky_feed(&g_dsky, channel, value);
  portEXIT_CRITICAL(&g_mux);
}

void load_rope(int r) {
  const uint8_t *rope = r ? rope_Luminary099 : rope_Comanche055;
  size_t len = r ? rope_Luminary099_len : rope_Comanche055_len;
  portENTER_CRITICAL(&g_mux);
  dsky_reset(&g_dsky);
  portEXIT_CRITICAL(&g_mux);
  agc_port_init(g_agc, rope, len, on_output, nullptr);
  g_rope = r;
}

// Runs the CPU in 1 ms steps on the FreeRTOS tick (85-86 memory cycles a
// step), so keys, counters and the DSKY move smoothly. The cycle count is
// tied to esp_timer, not the tick, so a late step only makes the next one
// longer; falling more than 250 ms behind skips ahead and counts a slip.
void agc_task(void *) {
  constexpr double kRate = AGC_MCT_PER_SECOND / 1e6;  // cycles per microsecond
  constexpr uint64_t kSlip = 85333 / 4;
  int64_t t0 = esp_timer_get_time(), prev = t0;
  uint64_t done = 0;
  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    vTaskDelayUntil(&wake, 1);
    if (g_reload >= 0) {
      load_rope(g_reload);
      g_reload = -1;
      t0 = prev = esp_timer_get_time();
      done = 0;
      wake = xTaskGetTickCount();
      continue;
    }
    int64_t now = esp_timer_get_time();
    uint32_t gap = (uint32_t)(now - prev);
    prev = now;
    if (gap > g_gap_max_us) g_gap_max_us = gap;
    uint64_t target = (uint64_t)((now - t0) * kRate);
    if (target <= done) continue;
    uint64_t n = target - done;
    if (n > kSlip) {  // too far behind: skip ahead rather than race
      g_slips++;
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
}

// How many times real time the core runs flat out (measured once at boot,
// on a scratch copy so the real one starts fresh).
double bench() {
  agc_port_t *s = (agc_port_t *)heap_caps_malloc(agc_port_size(), MALLOC_CAP_8BIT);
  if (!s) return 0;
  agc_port_init(s, rope_Luminary099, rope_Luminary099_len, nullptr, nullptr);
  int64_t a = esp_timer_get_time();
  agc_port_run(s, 85333);
  int64_t us = esp_timer_get_time() - a;
  heap_caps_free(s);
  return 1e6 / (double)us;
}

void key(int code) {
  if (code >= 0) agc_port_key(g_agc, code);
}

// ---------------------------------------------------------------- leaving

[[noreturn]] void backToHub() {
  M5.Display.fillScreen(TFT_BLACK);
  const esp_partition_t *od =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, nullptr);
  if (od) esp_partition_erase_range(od, 0, od->size);
  esp_restart();
  for (;;) {}
}

// ---------------------------------------------------------------- drawing

auto &D = M5.Display;
uint16_t C_BODY, C_PANEL, C_EL, C_EL_DIM, C_KEY, C_KEY_ON, C_LAMP_OFF, C_WHITE_ON,
    C_AMBER_ON, C_LABEL;

constexpr float DIG = 1.25f;          // Font7 scale: 40 x 60 px digits
constexpr int DW = 40, DH = 60;

// Lamp panel: two columns, as on the real DSKY.
struct Lamp { int id; bool amber; };
const Lamp kLamps[7][2] = {
    {{DSKY_L_UPLINK, false}, {DSKY_L_TEMP, true}},
    {{DSKY_L_NO_ATT, false}, {DSKY_L_GIMBAL_LOCK, true}},
    {{DSKY_L_STBY, false}, {DSKY_L_PROG, true}},
    {{DSKY_L_KEY_REL, false}, {DSKY_L_RESTART, true}},
    {{DSKY_L_OPR_ERR, false}, {DSKY_L_TRACKER, true}},
    {{DSKY_L_PRIO_DISP, false}, {DSKY_L_ALT, true}},
    {{DSKY_L_NO_DAP, false}, {DSKY_L_VEL, true}},
};
constexpr int LX = 24, LY = 16, LW = 236, LH = 46, LGAP = 6;

void drawLamp(int row, int col, bool on) {
  const Lamp &l = kLamps[row][col];
  int x = LX + col * (LW + 12), y = LY + row * (LH + LGAP);
  uint16_t bg = on ? (l.amber ? C_AMBER_ON : C_WHITE_ON) : C_LAMP_OFF;
  D.fillRoundRect(x, y, LW, LH, 4, bg);
  D.setFont(&fonts::FreeSansBold9pt7b);
  D.setTextSize(1);
  D.setTextDatum(middle_center);
  D.setTextColor(on ? TFT_BLACK : C_LABEL);
  D.drawString(dsky_lamp_name(l.id), x + LW / 2, y + LH / 2);
}

// EL display panel.
constexpr int EX = 560, EY = 12, EW = 700, EH = 404;
constexpr int PAIR_W = 2 * DW;

void drawDigits(const char *s, int x, int y) {
  int n = strlen(s);
  D.fillRect(x, y, n * DW, DH, TFT_BLACK);
  D.setFont(&fonts::Font7);
  D.setTextSize(DIG);
  D.setTextDatum(top_left);
  for (int i = 0; i < n; i++) {
    D.setTextColor(C_EL_DIM);
    D.drawChar('8', x + i * DW, y);
    if (s[i] != ' ') {
      D.setTextColor(C_EL);
      D.drawChar(s[i], x + i * DW, y);
    }
  }
}

void drawSign(char sign, int x, int y) {
  D.fillRect(x, y, DW, DH, TFT_BLACK);
  int cx = x + DW / 2, cy = y + DH / 2;
  auto bar = [&](bool lit, bool vertical) {
    uint16_t c = lit ? C_EL : C_EL_DIM;
    if (vertical) D.fillRect(cx - 3, cy - 15, 6, 30, c);
    else D.fillRect(cx - 15, cy - 3, 30, 6, c);
  };
  bar(sign == '+' || sign == '-', false);
  bar(sign == '+', true);
}

void drawLabel(const char *s, int x, int y, int w, bool lit) {
  D.fillRect(x, y, w, 22, lit ? C_EL : C_PANEL);
  D.setFont(&fonts::FreeSansBold9pt7b);
  D.setTextSize(1);
  D.setTextDatum(middle_center);
  D.setTextColor(lit ? TFT_BLACK : C_EL);
  D.drawString(s, x + w / 2, y + 11);
}

// Field positions.
constexpr int COMP_X = EX + 40, COMP_Y = EY + 20, COMP_W = 120, COMP_H = 80;
constexpr int PROG_X = EX + EW - 40 - PAIR_W, PROG_Y = EY + 46;
constexpr int VERB_X = EX + 40, NOUN_X = PROG_X, VN_Y = EY + 142;
constexpr int REG_X = EX + EW - 40 - 6 * DW, REG_Y0 = EY + 222, REG_DY = 62;

void drawCompActy(bool on) {
  D.fillRoundRect(COMP_X, COMP_Y, COMP_W, COMP_H, 4, on ? C_EL : C_PANEL);
  D.setFont(&fonts::FreeSansBold9pt7b);
  D.setTextSize(1);
  D.setTextColor(on ? TFT_BLACK : C_EL_DIM);
  D.setTextDatum(middle_center);
  D.drawString("COMP", COMP_X + COMP_W / 2, COMP_Y + COMP_H / 2 - 11);
  D.drawString("ACTY", COMP_X + COMP_W / 2, COMP_Y + COMP_H / 2 + 11);
}

void drawPanelStatic() {
  D.fillScreen(C_BODY);
  for (int r = 0; r < 7; r++)
    for (int c = 0; c < 2; c++) drawLamp(r, c, false);
  D.fillRoundRect(EX - 8, EY - 4, EW + 16, EH + 8, 8, C_PANEL);
  drawLabel("PROG", PROG_X, PROG_Y - 26, PAIR_W, true);
  drawLabel("VERB", VERB_X, VN_Y - 26, PAIR_W, true);
  drawLabel("NOUN", NOUN_X, VN_Y - 26, PAIR_W, true);
  for (int i = 0; i < 3; i++)
    D.fillRect(REG_X - 4, REG_Y0 + i * REG_DY - 4, 6 * DW + 8, 3, C_EL);
  drawCompActy(false);

  D.setFont(&fonts::FreeSans9pt7b);
  D.setTextSize(1);
  D.setTextDatum(top_left);
  D.setTextColor(C_LABEL);
  D.drawString("(C) 2026 Eliel Felipe Junior - Virtual AGC (C) Ronald S. Burkey", LX, 386);
}

// ---------------------------------------------------------------- keypad

struct Key { const char *top, *bottom; int code; int x, y; };
constexpr int KX0 = 18, KY0 = 436, KW = 170, KH = 84, KGX = 8, KGY = 8;
constexpr int col_x(int c) { return KX0 + c * (KW + KGX); }
constexpr int row_y(int r) { return KY0 + r * (KH + KGY); }
constexpr int half_y(int r) { return KY0 + (KH + KGY) / 2 + r * (KH + KGY); }
constexpr int PRO = -2;

const Key kKeys[] = {
    {"VERB", nullptr, AGC_KEY_VERB, col_x(0), half_y(0)},
    {"NOUN", nullptr, AGC_KEY_NOUN, col_x(0), half_y(1)},
    {"+", nullptr, AGC_KEY_PLUS, col_x(1), row_y(0)},
    {"-", nullptr, AGC_KEY_MINUS, col_x(1), row_y(1)},
    {"0", nullptr, AGC_KEY_0, col_x(1), row_y(2)},
    {"7", nullptr, AGC_KEY_7, col_x(2), row_y(0)},
    {"4", nullptr, AGC_KEY_4, col_x(2), row_y(1)},
    {"1", nullptr, AGC_KEY_1, col_x(2), row_y(2)},
    {"8", nullptr, AGC_KEY_8, col_x(3), row_y(0)},
    {"5", nullptr, AGC_KEY_5, col_x(3), row_y(1)},
    {"2", nullptr, AGC_KEY_2, col_x(3), row_y(2)},
    {"9", nullptr, AGC_KEY_9, col_x(4), row_y(0)},
    {"6", nullptr, AGC_KEY_6, col_x(4), row_y(1)},
    {"3", nullptr, AGC_KEY_3, col_x(4), row_y(2)},
    {"CLR", nullptr, AGC_KEY_CLR, col_x(5), row_y(0)},
    {"PRO", nullptr, PRO, col_x(5), row_y(1)},
    {"KEY", "REL", AGC_KEY_KREL, col_x(5), row_y(2)},
    {"ENTR", nullptr, AGC_KEY_ENTR, col_x(6), half_y(0)},
    {"RSET", nullptr, AGC_KEY_RSET, col_x(6), half_y(1)},
};
constexpr int NKEYS = sizeof kKeys / sizeof kKeys[0];

void drawKey(int i, bool down) {
  const Key &k = kKeys[i];
  D.fillRoundRect(k.x, k.y, KW, KH, 6, down ? C_KEY_ON : C_KEY);
  D.drawRoundRect(k.x, k.y, KW, KH, 6, TFT_BLACK);
  bool digit = k.top[0] >= '0' && k.top[0] <= '9' || !strcmp(k.top, "+") || !strcmp(k.top, "-");
  D.setFont(digit ? &fonts::FreeSansBold24pt7b : &fonts::FreeSansBold12pt7b);
  D.setTextSize(1);
  D.setTextDatum(middle_center);
  D.setTextColor(TFT_WHITE);
  if (k.bottom) {
    D.drawString(k.top, k.x + KW / 2, k.y + KH / 2 - 14);
    D.drawString(k.bottom, k.x + KW / 2, k.y + KH / 2 + 14);
  } else {
    D.drawString(k.top, k.x + KW / 2, k.y + KH / 2);
  }
}

int keyAt(int x, int y) {
  for (int i = 0; i < NKEYS; i++)
    if (x >= kKeys[i].x && x < kKeys[i].x + KW && y >= kKeys[i].y && y < kKeys[i].y + KH)
      return i;
  return -1;
}

// ---------------------------------------------------------------- refresh

dsky_view_t g_shown;
bool g_shown_valid = false;
uint32_t g_serial_seen = 0;

void snapshot(dsky_view_t *v, uint32_t *serial) {
  dsky_t d;
  portENTER_CRITICAL(&g_mux);
  d = g_dsky;
  portEXIT_CRITICAL(&g_mux);
  dsky_view(&d, v);
  if (serial) *serial = d.serial;
}

void refresh(const dsky_view_t &v) {
  const dsky_view_t &o = g_shown;
  bool all = !g_shown_valid;
  if (all || o.lamp[DSKY_L_COMP_ACTY] != v.lamp[DSKY_L_COMP_ACTY])
    drawCompActy(v.lamp[DSKY_L_COMP_ACTY]);
  if (all || strcmp(o.prog, v.prog)) drawDigits(v.prog, PROG_X, PROG_Y);
  if (all || strcmp(o.verb, v.verb)) drawDigits(v.verb, VERB_X, VN_Y);
  if (all || strcmp(o.noun, v.noun)) drawDigits(v.noun, NOUN_X, VN_Y);
  for (int i = 0; i < 3; i++) {
    if (!all && !strcmp(o.r[i], v.r[i])) continue;
    int y = REG_Y0 + i * REG_DY;
    if (all || o.r[i][0] != v.r[i][0]) drawSign(v.r[i][0], REG_X, y);
    drawDigits(v.r[i] + 1, REG_X + DW, y);
  }
  for (int r = 0; r < 7; r++)
    for (int c = 0; c < 2; c++) {
      int id = kLamps[r][c].id;
      if (all || o.lamp[id] != v.lamp[id]) drawLamp(r, c, v.lamp[id]);
    }
  g_shown = v;
  g_shown_valid = true;
}

void printDsky(const dsky_view_t &v) {
  Serial.printf("DSKY PROG %s VERB %s NOUN %s R1 %s R2 %s R3 %s |", v.prog, v.verb, v.noun,
                v.r[0], v.r[1], v.r[2]);
  for (int i = 0; i < DSKY_L_COUNT; i++)
    if (v.lamp[i] && i != DSKY_L_COMP_ACTY) Serial.printf(" [%s]", dsky_lamp_name(i));
  Serial.println();
}

void printSpeed() {
  static uint64_t c0;
  static int64_t t0, r0;
  int64_t now = esp_timer_get_time(), run = g_run_us;
  uint64_t c = g_cycles;
  if (t0 && now > t0) {
    double secs = (now - t0) / 1e6;
    double paced = (c - c0) / secs / AGC_MCT_PER_SECOND;
    double busy = (run - r0) / 1e6 / secs;
    Serial.printf("SPEED %.4fx real time, AGC task busy %.1f%%, step gap max %u us, "
                  "step max %u us, slips %u, %s\n", paced, busy * 100,
                  (unsigned)g_gap_max_us, (unsigned)g_run_max_us, (unsigned)g_slips,
                  rope_name(g_rope));
  }
  g_gap_max_us = g_run_max_us = 0;
  c0 = c;
  t0 = now;
  r0 = run;
}

// ---------------------------------------------------------------- input

uint32_t g_pro_release_ms = 0;  // serial 'P': PRO held until this time

void serialInput() {
  static bool bang = false;
  dsky_view_t v;
  while (Serial.available()) {
    char c = Serial.read();
    if (bang) {
      bang = false;
      if (c == 'L' || c == 'l' || c == 'C' || c == 'c') {
        int r = (c == 'L' || c == 'l') ? 1 : 0;
        Serial.printf("RESTART %s\n", rope_name(r));
        g_shown_valid = false;
        g_reload = r;
      }
      continue;
    }
    if (c == '!') bang = true;
    else if (c == '?') { snapshot(&v, nullptr); printDsky(v); }
    else if (c == 'S' || c == 's') printSpeed();
    else if (c == 'T' || c == 't')
      Serial.printf("TIME %lu cs, uptime %lld us\n", (unsigned long)agc_port_time_cs(g_agc),
                    (long long)esp_timer_get_time());
    else if (c == 'P' || c == 'p') { agc_port_pro(g_agc, 1); g_pro_release_ms = millis() + 500; }
    else if (c == 'Z' || c == 'z') { agc_port_pro(g_agc, 1); g_pro_release_ms = millis() + 3000; }
    else if (c == 'q') backToHub();
    else key(agc_key_from_char(c));
  }
  if (g_pro_release_ms && (int32_t)(millis() - g_pro_release_ms) >= 0) {
    agc_port_pro(g_agc, 0);
    g_pro_release_ms = 0;
  }
}

int g_down = -1;  // key under the finger

void touchInput() {
  bool pro = false;
  int now = -1;
  for (int i = 0; i < M5.Touch.getCount(); i++) {
    auto t = M5.Touch.getDetail(i);
    if (!t.isPressed()) continue;
    int k = keyAt(t.x, t.y);
    if (k < 0) continue;
    if (kKeys[k].code == PRO) pro = true;
    if (t.wasPressed() && kKeys[k].code >= 0) key(kKeys[k].code);
    now = k;
  }
  if (!g_pro_release_ms) agc_port_pro(g_agc, pro);
  if (now != g_down) {
    if (g_down >= 0) drawKey(g_down, false);
    if (now >= 0) drawKey(now, true);
    g_down = now;
  }
}

// ---------------------------------------------------------------- boot

bool ioexp(uint8_t reg, uint8_t v) {
  Wire.beginTransmission(0x43);
  Wire.write(reg);
  Wire.write(v);
  return Wire.endTransmission() == 0;
}

// Same panel and touch reset as the hub: after its software restart they keep
// their old state.
void warmResetPanel() {
  if (!Wire.begin(31, 32, 100000)) return;
  pinMode(23, OUTPUT);
  digitalWrite(23, HIGH);
  ioexp(0x03, 0x7f);
  ioexp(0x07, 0x00);
  ioexp(0x0d, 0x7f);
  ioexp(0x0b, 0x7f);
  ioexp(0x05, 0x46);
  delay(500);
  ioexp(0x05, 0x76);
  delay(500);
  pinMode(23, INPUT);
  Wire.end();
}

}  // namespace

void setup() {
  if (esp_reset_reason() != ESP_RST_POWERON) {
    delay(300);
    warmResetPanel();
  }
  auto cfg = M5.config();
  cfg.serial_baudrate = 115200;
  M5.begin(cfg);
  D.setRotation(3);  // upright with the keyboard docked (1 is upside down here)
  D.setBrightness(160);

  C_BODY = D.color565(88, 90, 92);
  C_PANEL = D.color565(18, 20, 18);
  C_EL = D.color565(120, 255, 110);
  C_EL_DIM = D.color565(16, 34, 16);
  C_KEY = D.color565(40, 42, 44);
  C_KEY_ON = D.color565(110, 112, 116);
  C_LAMP_OFF = D.color565(150, 150, 140);
  C_WHITE_ON = D.color565(250, 250, 235);
  C_AMBER_ON = D.color565(255, 190, 40);
  C_LABEL = D.color565(60, 60, 58);

  drawPanelStatic();
  for (int i = 0; i < NKEYS; i++) drawKey(i, false);

  g_agc = (agc_port_t *)heap_caps_malloc(agc_port_size(), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  bool internal = g_agc != nullptr;
  if (!g_agc) g_agc = (agc_port_t *)heap_caps_malloc(agc_port_size(), MALLOC_CAP_SPIRAM);
  Serial.printf("AGC state %u bytes in %s RAM\n", (unsigned)agc_port_size(),
                internal ? "internal" : "PSRAM");
  Serial.printf("AGC bench: %.2fx real time flat out\n", bench());
  load_rope(g_rope);
  Serial.printf("AGC running %s. Keys: V N E C R K + - 0-9, P=PRO, Z=PRO 3 s, ?=DSKY, S=speed, T=clock, "
                "!L/!C=rope, q=hub\n", rope_name(g_rope));
  xTaskCreatePinnedToCore(agc_task, "agc", 8192, nullptr, 5, nullptr, 0);
}

void loop() {
  M5.update();
  serialInput();
  touchInput();

  static uint32_t last_draw, last_print;
  uint32_t ms = millis();
  if (ms - last_draw >= 33) {
    last_draw = ms;
    dsky_view_t v;
    uint32_t serial;
    snapshot(&v, &serial);
    refresh(v);
    if (serial != g_serial_seen && ms - last_print >= 200) {
      g_serial_seen = serial;
      last_print = ms;
      // Changes of COMP ACTY alone are too frequent to print.
      static dsky_view_t printed;
      printed.lamp[DSKY_L_COMP_ACTY] = v.lamp[DSKY_L_COMP_ACTY];
      if (memcmp(&printed, &v, sizeof v)) {
        printed = v;
        printDsky(v);
      }
    }
  }
  delay(1);
}
