#pragma once
#include "driver/dac_continuous.h"
#include "driver/rtc_io.h"

// Local, short-range electric field pickup test. No output at boot or in RX.
// A single command generates just one symbol. No serial traffic while playing.
static void idle26() {
  rtc_gpio_deinit(GPIO_NUM_26);
  gpio_reset_pin(GPIO_NUM_26);
  gpio_set_pull_mode(GPIO_NUM_26, GPIO_FLOATING);
  gpio_set_direction(GPIO_NUM_26,GPIO_MODE_INPUT);
}
static void sendSymbol(unsigned cycles, unsigned level) {
  releaseBias();
  static uint8_t wave[512];
  // 128000 samples/s, 4 ms buffer. 25/29 complete periods.
  for (unsigned k=0;k<sizeof(wave);++k)
    wave[k] = uint8_t(128+lround(level*sin((2*PI/512)*cycles*k)));
  dac_continuous_config_t conf={};
  conf.chan_mask=DAC_CHANNEL_MASK_CH1; // classic ESP32 GPIO26
  conf.desc_num=6;conf.buf_size=1024;
  conf.freq_hz=128000;
  conf.clk_src=DAC_DIGI_CLK_SRC_DEFAULT;
  conf.chan_mode=DAC_CHANNEL_MODE_SIMUL;
  dac_continuous_handle_t h=nullptr;
  esp_err_t err=dac_continuous_new_channels(&conf,&h);
  if(!err)err=dac_continuous_enable(h);
  bool enabled=err==ESP_OK;
  size_t loaded=0;
  if(enabled)err=dac_continuous_write_cyclically(h,wave,sizeof(wave),&loaded);
  if(!err)delay(800);
  if(enabled){
    esp_err_t e=dac_continuous_disable(h);
    if(!err)err=e;
  }
  if(h){
    esp_err_t e=dac_continuous_del_channels(h);
    if(!err)err=e;
  }
  idle26();
  Serial.printf("TX hz=%u level=%u loaded=%u err=%d idle\n",cycles*250,level,unsigned(loaded),int(err));
}
