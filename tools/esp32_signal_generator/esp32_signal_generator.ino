// Four independent logic-level square waves for the FNIRSI's scope inputs.
// Target: classic ESP32, Arduino-ESP32 3.3.5. Boot with all outputs released.
#include <Arduino.h>
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/pulse_cnt.h"
#include "esp_timer.h"

static constexpr gpio_num_t pins[] = {GPIO_NUM_18, GPIO_NUM_19, GPIO_NUM_23, GPIO_NUM_26};
static constexpr int N = sizeof(pins) / sizeof(pins[0]);
static constexpr ledc_mode_t speed = LEDC_HIGH_SPEED_MODE;
static pcnt_unit_handle_t counters[N];
static uint32_t hz[N], dutyTicks[N], periodTicks[N];

// ESP-IDF 5.5 gpio_config selects digital GPIO (including RTC-capable IO26)
// and takes output-enable control away from the LEDC peripheral. Stopping a
// timer alone would still drive its idle level. Leave PCNT's input route intact.
static void releasePins(uint64_t mask) {
  gpio_config_t cfg = {};
  cfg.pin_bit_mask = mask;
  cfg.mode = GPIO_MODE_INPUT;
  cfg.pull_up_en = GPIO_PULLUP_DISABLE;
  cfg.pull_down_en = GPIO_PULLDOWN_DISABLE;
  cfg.intr_type = GPIO_INTR_DISABLE;
  ESP_ERROR_CHECK(gpio_config(&cfg));
}

static void disableOutput(int i) {
  releasePins(1ULL << pins[i]);
  if (hz[i]) ledc_stop(speed, (ledc_channel_t)i, 0);
  hz[i] = 0;
}

// PCNT's edge_gpio_num enables a pull-up during channel allocation. Only
// allocate on the first explicit drive request, then remove that pull again.
static void initCounter(int i) {
  pcnt_unit_config_t u = {};
  u.low_limit = -30000;
  u.high_limit = 30000;
  ESP_ERROR_CHECK(pcnt_new_unit(&u, &counters[i]));
  pcnt_chan_config_t c = {};
  c.edge_gpio_num = pins[i];
  c.level_gpio_num = -1;
  pcnt_channel_handle_t chan;
  ESP_ERROR_CHECK(pcnt_new_channel(counters[i], &c, &chan));
  ESP_ERROR_CHECK(pcnt_channel_set_edge_action(chan, PCNT_CHANNEL_EDGE_ACTION_INCREASE,
                                               PCNT_CHANNEL_EDGE_ACTION_HOLD));
  ESP_ERROR_CHECK(pcnt_unit_enable(counters[i]));
  disableOutput(i);
}

// The ESP32 divider has 8 fractional bits. Starting at the finest duty
// resolution, look for a more accurate frequency with nearly the same duty.
// Keep the finest setting on ties. For example, 1 kHz needs 15 bits or less
// for an exact 625/256 divider or an integer multiple of that divider.
static unsigned chooseBits(uint32_t freq, unsigned pct) {
  constexpr uint64_t clock256 = 80000000ULL * 256;
  uint64_t bestError = UINT64_MAX;
  unsigned best = 0;
  for (unsigned bits = 20; bits; --bits) {
    const uint32_t period = 1u << bits;
    const uint64_t target = uint64_t(freq) * period;
    const uint64_t divider = (clock256 + target/2) / target;
    if (divider < 256 || divider > 0x3ffff) continue;
    const uint32_t duty = (period * pct + 50u) / 100u;
    if (!duty || duty == period) continue;
    const int dutyError = abs(int(duty * 100u) - int(period * pct));
    if (best && unsigned(dutyError)*10u > period) continue;
    const uint64_t product = divider * target;
    const uint64_t error = product > clock256 ? product-clock256 : clock256-product;
    if (error < bestError) {
      bestError = error;
      best = bits;
      if (!error) break;
    }
  }
  return best;
}

static bool configureOutput(int i, uint32_t freq, unsigned pct) {
  const uint32_t bits = chooseBits(freq, pct);
  if (!bits || bits > 20) return false;
  const uint32_t period = 1u << bits;
  const uint32_t duty = (period * pct + 50u) / 100u;
  if (!duty || duty >= period) return false;
  if (!counters[i]) initCounter(i);
  ledc_timer_config_t t = {};
  t.speed_mode = speed;
  t.timer_num = (ledc_timer_t)i;
  t.duty_resolution = (ledc_timer_bit_t)bits;
  t.freq_hz = freq;
  t.clk_cfg = LEDC_USE_APB_CLK;
  ledc_channel_config_t c = {};
  c.gpio_num = pins[i];
  c.speed_mode = speed;
  c.channel = (ledc_channel_t)i;
  c.timer_sel = t.timer_num;
  c.duty = duty;
  disableOutput(i);
  if (ledc_timer_config(&t) != ESP_OK || ledc_channel_config(&c) != ESP_OK ||
      gpio_input_enable(pins[i]) != ESP_OK) {
    disableOutput(i);
    return false;
  }
  hz[i] = ledc_get_freq(speed, t.timer_num);
  if (!hz[i]) {
    disableOutput(i);
    return false;
  }
  periodTicks[i] = period;
  dutyTicks[i] = duty;
  return true;
}

// Read the pad configuration rather than inferring impedance from hz[].
// A peripheral can override GPIO_ENABLE. A floating input level is arbitrary.
static void pinReport(int i) {
  gpio_io_config_t io = {};
  if (gpio_get_io_config(pins[i], &io) != ESP_OK) {
    Serial.printf("CH%d GPIO%d ERR readback\n", i+1, pins[i]);
    return;
  }
  const bool floating = io.ie && !io.oe && !io.oe_ctrl_by_periph &&
                        !io.oe_inv && !io.pu && !io.pd;
  Serial.printf("CH%d GPIO%d %s in=%d oe=%d peripheral=%d invert=%d up=%d down=%d level=%d\n",
                i+1, pins[i], floating ? "HI-Z" : "NOT-HI-Z", io.ie, io.oe,
                io.oe_ctrl_by_periph, io.oe_inv, io.pu, io.pd, gpio_get_level(pins[i]));
}

static void status(int i) {
  Serial.printf("CH%d GPIO%d ", i+1, int(pins[i]));
  if (!hz[i]) Serial.println("OFF");
  else Serial.printf("%lu Hz %.3f%%\n", (unsigned long)hz[i],
                     100.0 * dutyTicks[i] / periodTicks[i]);
}

static void defaults() {
  for (int i=0; i<N; i++) {
    if (!configureOutput(i, 1000u << i, 50)) Serial.println("ERR timer");
    status(i);
  }
}

// Count input edges on the driven GPIO. Both peripherals share the board's
// clock, so this detects routing/config errors, not absolute clock accuracy.
static void measure(int i) {
  if (!hz[i]) { status(i); return; }
  const uint32_t us = min(uint32_t(250000), uint32_t(18000000000ULL / hz[i]));
  int count = 0;
  ESP_ERROR_CHECK(pcnt_unit_clear_count(counters[i]));
  int64_t start = esp_timer_get_time();
  ESP_ERROR_CHECK(pcnt_unit_start(counters[i]));
  if (us >= 20000) delay(us / 1000);
  else delayMicroseconds(us);
  ESP_ERROR_CHECK(pcnt_unit_stop(counters[i]));
  int64_t elapsed = esp_timer_get_time() - start;
  ESP_ERROR_CHECK(pcnt_unit_get_count(counters[i], &count));
  Serial.printf("CH%d GPIO%d %d edges in %lld us, %.2f Hz\n",
                i+1, int(pins[i]), count, (long long)elapsed, count * 1e6 / elapsed);
}

static bool number(const char *s, unsigned lo, unsigned hi, unsigned &n) {
  if (!s || !*s) return false;
  n = 0;
  while (*s) {
    if (*s < '0' || *s > '9') return false;
    n = 10*n + (*s++ - '0');
    if (n > hi) return false;
  }
  return n >= lo;
}

static void command(char *s) {
  char *save = nullptr;
  char *cmd = strtok_r(s, " \t", &save);
  if (!cmd) return;
  char *a = strtok_r(nullptr, " \t", &save);
  char *b = strtok_r(nullptr, " \t", &save);
  char *c = strtok_r(nullptr, " \t", &save);
  unsigned ch, freq, pct = 50;
  if (!strcasecmp(cmd, "set") && number(a,1,N,ch) && number(b,10,10000000,freq)
      && (!c || number(c,1,99,pct)) && !strtok_r(nullptr," \t",&save)) {
    if (configureOutput(ch-1,freq,pct)) status(ch-1);
    else Serial.println("ERR unsupported frequency/duty");
  } else if (!strcasecmp(cmd, "off") && !b && (!a || number(a,1,N,ch))) {
    for (int i=0; i<N; i++) if (!a || ch==unsigned(i+1)) {
      disableOutput(i);
      status(i);
    }
  } else if (!strcasecmp(cmd, "status") && !a) {
    for (int i=0; i<N; i++) status(i);
  } else if (!strcasecmp(cmd, "pins") && !a) {
    for (int i=0; i<N; i++) pinReport(i);
  } else if (!strcasecmp(cmd, "check") && !a) {
    for (int i=0; i<N; i++) measure(i);
  } else if (!strcasecmp(cmd, "defaults") && !a) {
    defaults();
  } else {
    if (strcasecmp(cmd,"help") || a) Serial.println("ERR command");
    Serial.println("set CH HZ [DUTY%] | off [CH] | defaults (drives all) | pins | status | check | help");
    Serial.println("CH 1..4, HZ 10..10000000, DUTY 1..99 (default 50)");
  }
}

void setup() {
  uint64_t mask = 0;
  for (auto pin : pins) mask |= 1ULL << pin;
  releasePins(mask);
  Serial.begin(115200);
  Serial.println("D1 Mini ESP32 signal generator - outputs off");
  for (int i=0; i<N; i++) pinReport(i);
}

void loop() {
  static char line[64];
  static unsigned pos = 0;
  static bool invalid = false;
  while (Serial.available()) {
    int b = Serial.read();
    if (b == '\r' || b == '\n') {
      line[pos] = 0;
      if (invalid) Serial.println("ERR line");
      else if (pos) command(line);
      pos = 0;
      invalid = false;
    } else if ((b < 32 && b != '\t') || b > 126 || pos >= sizeof(line)-1) {
      invalid = true;
    } else line[pos++] = (char)b;
  }
  delay(1);
}
