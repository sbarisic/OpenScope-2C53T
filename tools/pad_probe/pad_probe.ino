// ESP32 bench stimulus. No output mode, waveform generator or retained settings.
#include <Arduino.h>
#include "driver/gpio.h"

static constexpr gpio_num_t pins[] = {GPIO_NUM_18, GPIO_NUM_19, GPIO_NUM_23, GPIO_NUM_26};
static int mask = -1;
static uint32_t started;
static constexpr uint32_t timeoutMs = 3000;

static void configure(int next) {
  gpio_config_t cfg = {};
  cfg.mode = GPIO_MODE_INPUT;
  cfg.intr_type = GPIO_INTR_DISABLE;
  for (int i=0; i<4; ++i) {
    cfg.pin_bit_mask = 1ULL << pins[i];
    cfg.pull_up_en = next >= 0 && (next & (1<<i)) ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
    cfg.pull_down_en = next >= 0 && !(next & (1<<i)) ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE;
    ESP_ERROR_CHECK(gpio_config(&cfg));
  }
  mask = next;
  started = millis();
}

static void report() {
  int levels=0, up=0, down=0, faults=0;
  for (int i=0; i<4; ++i) {
    gpio_io_config_t io = {};
    if (gpio_get_io_config(pins[i], &io) != ESP_OK || !io.ie || io.oe ||
        io.oe_ctrl_by_periph || io.oe_inv) faults |= 1<<i;
    if (io.pu) up |= 1<<i;
    if (io.pd) down |= 1<<i;
    if (gpio_get_level(pins[i])) levels |= 1<<i;
  }
  if (up != (mask<0 ? 0 : mask) || down != (mask<0 ? 0 : (mask^15))) faults |= 16;
  if (faults) configure(-1);
  Serial.printf("PAD1 mask=%d up=%d down=%d levels=%d faults=%d\n",mask,up,down,levels,faults);
}

void setup() {
  configure(-1);
  Serial.begin(115200);
  report();
}

void loop() {
  static char line[16];
  static unsigned used;
  static bool invalid;
  if (mask >= 0 && millis()-started >= timeoutMs) configure(-1);
  if (!Serial.available()) { delay(1); return; }
  int c=Serial.read();
  if (c=='\r') return;
  if (c!='\n') {
    if (c<32 || c>126 || used==sizeof(line)-1) invalid=true;
    else line[used++]=char(c);
    return;
  }
  line[used]=0;
  const char *hex="0123456789ABCDEF";
  const char *digit=(!invalid && used==6 && !strncmp(line,"pull ",5)) ? strchr(hex,line[5]) : nullptr;
  if (digit) configure(digit-hex);
  else if (invalid || strcmp(line,"status")) configure(-1); // off and unknown commands
  delay(3);
  report();
  used=0;
  invalid=false;
}
