// Classic ESP32 I2S0 parallel camera RX. All four breakout pins remain inputs.
// No pin is a frame gate: SPI3 on the scope controls the FPGA clock lease.
#include <Arduino.h>
#include "driver/gpio.h"
#include "esp_private/periph_ctrl.h"
#include "esp_rom_gpio.h"
#include "esp_timer.h"
#include "soc/i2s_struct.h"
#include "soc/gpio_sig_map.h"
#include "soc/lldesc.h"
#include "esp_heap_caps.h"

static constexpr int Count=32, Words=512, Bytes=Words*4, Samples=Words*2;
static constexpr int Pins[4]={23,19,26,18};
static constexpr uint32_t FaultBits=(1u<<10)|(1u<<13)|(1u<<15);
static lldesc_t *ring;
static uint32_t *buffer[Count];
static uint8_t sampleRef[4096];
static uint16_t stateIndex[4096];
static uint32_t pairs[2][2048+Words];

static uint32_t single[4096+Words];
static void reference(int fmt,int fifo) {
  unsigned s=0x5a7;
  for(unsigned i=0;i<4096;i++){
    stateIndex[s]=i;
    sampleRef[i]=((s>>3)&1)|((s>>6)&2)|((s>>9)&4);
    s=((s<<1)&4095)|(((s>>11)^(s>>10)^(s>>9)^(s>>3)^((s&2047)==0))&1);
  }
  if(fifo!=1) {
    for(int i=0;i<4096+Words;i++)
      single[i]=(sampleRef[i&4095]<<16) | (fifo==0 ? sampleRef[(i+1)&4095] : 0);
    return;
  }
  for(int p=0;p<2;p++) for(int i=0;i<2048+Words;i++){
    unsigned a=sampleRef[(2*i+p)&4095], b=sampleRef[(2*i+p+1)&4095];
    pairs[p][i]=((fmt&1)? (b<<16)|a : (a<<16)|b)<<((fmt&2)?8:0);
  }
}

static int faults() {
  int n=0;
  for(int pin:Pins) {
    gpio_io_config_t io={};
    gpio_get_io_config((gpio_num_t)pin,&io);
    if(!io.ie || io.oe || io.oe_ctrl_by_periph || io.pu || io.pd) n++;
  }
  return n;
}
static void resetRX() {
  I2S0.conf.rx_start=0;
  I2S0.in_link.stop=1;
  I2S0.conf.rx_reset=1; I2S0.conf.rx_reset=0;
  I2S0.conf.rx_fifo_reset=1; I2S0.conf.rx_fifo_reset=0;
  I2S0.lc_conf.in_rst=1; I2S0.lc_conf.in_rst=0;
  I2S0.lc_conf.ahbm_fifo_rst=1; I2S0.lc_conf.ahbm_fifo_rst=0;
  I2S0.lc_conf.ahbm_rst=1; I2S0.lc_conf.ahbm_rst=0;
  I2S0.int_ena.val=0;
  I2S0.int_clr.val=0xffffffff;
}

static void startRX(int edge,int fifo,int sync,int dsync) {
  resetRX();
  for(int i=0;i<Count;i++){
    auto &d=ring[i];
    memset(&d,0,sizeof d);
    d.size=Bytes;
    d.buf=(uint8_t*)buffer[i];
    d.qe.stqe_next=&ring[(i+1)%Count];
    d.owner=1;
  }
  esp_rom_gpio_connect_in_signal(18,I2S0I_WS_IN_IDX,edge);
  esp_rom_gpio_connect_in_signal(0x30,I2S0I_V_SYNC_IDX,sync&1);
  esp_rom_gpio_connect_in_signal(0x38,I2S0I_H_SYNC_IDX,(sync>>1)&1);
  esp_rom_gpio_connect_in_signal(0x38,I2S0I_H_ENABLE_IDX,(sync>>2)&1);
  for(int i=0;i<8;i++) esp_rom_gpio_connect_in_signal(i<3?Pins[i]:0x30,I2S0I_DATA_IN0_IDX+i,false);
  I2S0.conf.rx_slave_mod=1;
  I2S0.conf.rx_right_first=0;
  I2S0.conf.rx_msb_right=0;
  I2S0.conf.rx_msb_shift=0;
  I2S0.conf.rx_mono=0;
  I2S0.conf.rx_short_sync=0;
  I2S0.conf2.lcd_en=1;
  I2S0.conf2.camera_en=1;
  I2S0.clkm_conf.clkm_div_a=0;
  I2S0.clkm_conf.clkm_div_b=0;
  I2S0.clkm_conf.clkm_div_num=2;
  I2S0.fifo_conf.dscr_en=1;
  I2S0.fifo_conf.rx_fifo_mod=fifo;
  I2S0.fifo_conf.rx_fifo_mod_force_en=1;
  I2S0.conf_chan.rx_chan_mod=1;
  I2S0.sample_rate_conf.rx_bits_mod=0;
  I2S0.timing.val=0;
  I2S0.timing.rx_dsync_sw=dsync&1;
  I2S0.timing.rx_ws_in_delay=(dsync>>1)&3;
  I2S0.timing.rx_sd_in_delay=(dsync>>3)&3;
  I2S0.lc_conf.check_owner=1;
  I2S0.rx_eof_num=Words;
  I2S0.in_link.addr=((uint32_t)ring)&0xfffff;
  I2S0.int_clr.val=0xffffffff;
  I2S0.in_link.start=1;
  I2S0.conf.rx_start=1;
}

static int findPhase(uint32_t *buf,int fmt,int fifo) {
  unsigned s=0;
  for(int i=0;i<12;i++){
    int shift=(((i^fmt)&1)?0:16)+((fmt&2)?8:0);
    s=(s<<1)|((fifo==1 ? (buf[i/2]>>(shift+2)) : (buf[i]>>18))&1);
  }
  return stateIndex[s];
}
static void bench(int blocks,int edge,int fifo,int sync,int dsync,int fmt) {
  if(blocks<2||blocks>50000||edge<0||edge>1||(fifo!=0&&fifo!=1&&fifo!=3)||sync<0||sync>7||
     dsync<0||dsync>31||fmt<0||fmt>3||faults()) {Serial.println("ERR args"); return;}
  reference(fmt,fifo);
  uint32_t head[8]={};
  int phase=-1,done=0,reason=0,first=-1,firstWord=0;
  int64_t start=0,end=0,begin=esp_timer_get_time();
  startRX(edge,fifo,sync,dsync);
  uint32_t status=0;
  // Discard the first descriptor, then lock once for the entire transfer.
  while(done<blocks){
    int i=(done+1)%Count;
    if(!start) i=0;
    volatile lldesc_t *desc=&ring[i];
    while(desc->owner) {
      status=I2S0.int_raw.val;
      if(status&FaultBits) { reason=1; break; }
      if(esp_timer_get_time()-begin>800000) { reason=2; break; }
    }
    if(reason) break;
    if(desc->length!=Bytes) { reason=3; break; }
    if(!start) start=esp_timer_get_time();
    else {
      auto buf=buffer[i];
      if(!done) {
        memcpy(head,buf,sizeof head);
        phase=findPhase(buf,fmt,fifo);
      }
      const uint32_t *expect=fifo!=1 ? &single[phase] : &pairs[phase&1][phase/2];
      if(memcmp(buf,expect,Bytes)){
        for(int j=0;j<Words;j++) if(buf[j]!=expect[j]) {
          first=j;firstWord=buf[j];break;
        }
        reason=4;break;
      }
      phase=(phase+(fifo==1?Samples:Words))&4095;
      done++;
    }
    desc->length=0;
    desc->eof=0;
    asm volatile("memw" ::: "memory");
    desc->owner=1;
    if((done&31)==0 && esp_timer_get_time()-begin>800000) {reason=2;break;}
  }
  end=esp_timer_get_time();
  status=I2S0.int_raw.val;
  const unsigned length=ring[0].length;
  I2S0.conf.rx_start=0;
  I2S0.in_link.stop=1;
  if(!reason && (status&FaultBits)) reason=1;
  Serial.printf("CAM blocks=%d us=%u reason=%d status=%x length=%u first=%d word=%08x phase=%d head=",
    done,(unsigned)(end-(start?start:begin)),reason,status,length,first,firstWord,phase);
  for(int k=0;k<8;k++) Serial.printf("%08x",head[k]);
  Serial.println();
}
void setup(){
  for(int i:Pins) {
    gpio_num_t pin=(gpio_num_t)i;
    gpio_reset_pin(pin);
    gpio_set_direction(pin,GPIO_MODE_INPUT);
    gpio_set_pull_mode(pin,GPIO_FLOATING);
  }
  Serial.begin(115200);
  periph_module_enable(PERIPH_I2S0_MODULE);
  ring=(lldesc_t*)heap_caps_calloc(Count,sizeof(lldesc_t),MALLOC_CAP_DMA);
  for(int i=0;i<Count;i++) buffer[i]=(uint32_t*)heap_caps_malloc(Bytes,MALLOC_CAP_DMA);
}
void loop(){
  if(!Serial.available()){delay(1);return;}
  String line=Serial.readStringUntil('\n');
  line.trim();
  int n,e,f,s,d,x;
  if(!ring) {Serial.println("ERR ring");return;}
  for(auto b:buffer) if(!b){Serial.println("ERR RAM");return;}
  if(line=="status") Serial.printf("CAM1 idle faults=%d\n",faults());
  else if(sscanf(line.c_str(),"run %d %d %d %d %d %d",&n,&e,&f,&s,&d,&x)==6) bench(n,e,f,s,d,x);
  else Serial.println("ERR command");
}
