// ESP32 VSPI read-only bench. GPIO23 connects ONLY to the peripheral input.
// Commands: status | run <MHz> <lanes> <blocks> <mode> <matrix> <duty> [clock drive 0..3]
#include <Arduino.h>
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_rom_gpio.h"
#include "soc/gpio_sig_map.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"

static constexpr int N=16384;
static constexpr gpio_num_t CS=GPIO_NUM_26, CLK=GPIO_NUM_18;
static uint8_t *rx[2], *expected;
static void park() {
  gpio_set_level(CS,1);
  for(auto p:{GPIO_NUM_19,GPIO_NUM_23,CLK,CS}) {
    gpio_reset_pin(p);
    gpio_set_direction(p,GPIO_MODE_INPUT);
    gpio_set_pull_mode(p,p==CS?GPIO_PULLUP_ONLY:GPIO_FLOATING);
  }
}
static uint32_t step(uint32_t s) {
  return ((s<<1)&0x7fffff)|(((s>>22)^(s>>17))&1);
}
// Find fixed integer cycle latency on each lane using only the training block.
// Discard 4 prefix bytes. The rest of every block must then match exactly.
static int alignLane(int lanes,int lane,uint32_t seed) {
  int best=-100, score=999;
  for(int skew=-6;skew<=6;skew++) {
    int diff=0;
    uint32_t v=seed;
    for(int i=0;i<256;i++,v=step(v)) {
      int pos=(i+skew)*lanes+lane;
      if(i>=16) diff+=((rx[0][pos/8]>>(7-(pos%8)))^(v>>22))&1;
    }
    if(diff<score) {score=diff;best=skew;}
  }
  return best;
}
static void fill(int lanes,int lane,int skew,uint32_t seed) {
  for(int i=0;i<N*8/lanes+8;i++,seed=step(seed)) {
    int bit=(i+skew)*lanes+lane;
    if(bit>=32 && bit<N*8) expected[bit/8]|=(seed>>22)<<(7-(bit%8));
  }
}
static void run(int mhz,int lanes,int blocks,int mode,int matrix,int duty,int drive) {
  if(mhz<1 || mhz>80 || (lanes!=1 && lanes!=2) || blocks<1 || blocks>4096 ||
     mode<0 || mode>3 || matrix<0 || matrix>1 || duty<32 || duty>224 || drive<0 || drive>3) {
    Serial.println("ERR args"); return;
  }
  gpio_set_level(CS,1);
  gpio_set_direction(CS,GPIO_MODE_OUTPUT);
  spi_bus_config_t b={};
  b.sclk_io_num=CLK; b.miso_io_num=19; b.mosi_io_num=-1;
  b.quadwp_io_num=b.quadhd_io_num=-1;
  b.data4_io_num=b.data5_io_num=b.data6_io_num=b.data7_io_num=-1;
  b.max_transfer_sz=N;
  if(matrix) b.flags=SPICOMMON_BUSFLAG_GPIO_PINS;
  spi_device_interface_config_t dev={};
  dev.clock_speed_hz=mhz*1000000; dev.spics_io_num=-1; dev.queue_size=1;
  dev.mode=mode; dev.duty_cycle_pos=duty;
  dev.flags=SPI_DEVICE_HALFDUPLEX|SPI_DEVICE_NO_DUMMY;
  spi_device_handle_t h=nullptr;
  esp_err_t err=spi_bus_initialize(SPI3_HOST,&b,SPI_DMA_CH_AUTO);
  bool bus=err==ESP_OK, locked=false;
  if(!err) err=spi_bus_add_device(SPI3_HOST,&dev,&h);
  if(!err) {
    // No MOSI output configured, even between receive transactions.
    esp_rom_gpio_connect_in_signal(23,VSPID_IN_IDX,false);
    err=gpio_set_drive_capability(CLK,(gpio_drive_cap_t)drive);
    if(!err) err=gpio_set_drive_capability(CS,GPIO_DRIVE_CAP_3);
    if(!err) err=spi_device_acquire_bus(h,portMAX_DELAY);
    locked=!err;
  }
  int khz=0;
  if(!err) err=spi_device_get_actual_freq(h,&khz);
  spi_transaction_t t={};
  t.rxlength=N*8;
  t.flags=lanes==2?SPI_TRANS_MODE_DIO:0;
  auto start=[&](int i) {
    t.rx_buffer=rx[i&1];
    gpio_set_level(CS,0);
    esp_err_t rc=spi_device_polling_start(h,&t,portMAX_DELAY);
    if(rc) gpio_set_level(CS,1);
    return rc;
  };
  auto finish=[&]() {
    esp_err_t rc=spi_device_polling_end(h,portMAX_DELAY);
    gpio_set_level(CS,1);
    return rc;
  };
  int s1=0,s0=0,done=0,bad=0,first=-1;
  uint32_t errors=0;
  auto compare=[&](int i) {
    auto buf=rx[i&1];
    if(memcmp(buf+4,expected+4,N-4)) {
      bad++;
      for(int j=4;j<N;j++) if(buf[j]!=expected[j]) {
        if(first<0) first=j;
        errors+=__builtin_popcount(buf[j]^expected[j]);
      }
    }
  };
  if(!err) err=start(0);
  if(!err) err=finish();
  if(!err) {
    s1=alignLane(lanes,0,0x5a7369);
    if(lanes==2) s0=alignLane(lanes,1,0x362c5b);
    memset(expected,0,N);
    fill(lanes,0,s1,0x5a7369);
    if(lanes==2) fill(lanes,1,s0,0x362c5b);
  }
  int64_t begin=esp_timer_get_time();
  for(int i=0;!err && i<blocks;i++) {
    err=start(i);
    if(err) break;
    if(i) compare(i-1);
    err=finish();
    if(err) break;
    done++;
    if(bad>=2 || esp_timer_get_time()-begin>1800000) break;
  }
  if(done) compare(done-1);
  int us=esp_timer_get_time()-begin;
  if(locked) spi_device_release_bus(h);
  if(h) spi_bus_remove_device(h);
  if(bus) spi_bus_free(SPI3_HOST);
  park();
  Serial.printf("RATE khz=%d lanes=%d mode=%d matrix=%d duty=%d drive=%d lag1=%d lag0=%d blocks=%d bytes=%u us=%d bad=%d errors=%u first=%d err=%d head=",
    khz,lanes,mode,matrix,duty,drive,s1,s0,done,done*(N-4),us,bad,errors,first,err);
  if(done) for(int i=0;i<12;i++) Serial.printf("%02x",rx[0][i]);
  Serial.println();
}
void setup() {
  park();
  Serial.begin(115200);
  rx[0]=(uint8_t*)heap_caps_malloc(N,MALLOC_CAP_DMA);
  rx[1]=(uint8_t*)heap_caps_malloc(N,MALLOC_CAP_DMA);
  expected=(uint8_t*)malloc(N);
}
void loop() {
  if(!Serial.available()) {delay(1);return;}
  String cmd=Serial.readStringUntil('\n');
  cmd.trim();
  int m,l,n,p,g,d,drive=2;
  if(!rx[0]||!rx[1]||!expected) Serial.println("ERR ram");
  else if(cmd=="status") {
    int oe=0;
    for(auto pin:{GPIO_NUM_18,GPIO_NUM_19,GPIO_NUM_23,GPIO_NUM_26}) {
      gpio_io_config_t io={};
      gpio_get_io_config(pin,&io);
      if(io.oe||io.oe_ctrl_by_periph||!io.ie) oe++;
    }
    Serial.printf("LINK1 idle faults=%d\n",oe);
  } else if(sscanf(cmd.c_str(),"run %d %d %d %d %d %d %d",&m,&l,&n,&p,&g,&d,&drive)>=6) run(m,l,n,p,g,d,drive);
  else Serial.println("ERR command");
}
