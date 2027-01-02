// ESP32 SPI3 QIO receive-only. The sole output is GPIO18 during a test.
// run MHz blocks mode drive work [gap_us]  (work 0 raw check, 1 pack + check, 2 LUT pack + check)
#include <Arduino.h>
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_rom_gpio.h"
#include "soc/gpio_sig_map.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_rom_sys.h"
#include "pack.h"

constexpr int N=16384, Skip=4, Packed=(N-Skip)*3/4;
constexpr gpio_num_t CLK=GPIO_NUM_18;
constexpr gpio_num_t pins[]={GPIO_NUM_23,GPIO_NUM_19,GPIO_NUM_26,CLK};
constexpr uint32_t seeds[]={0x362c5b,0x5a7369,0x6e8531};
static uint8_t *rx[2],*expected,*out,*packedRef;
static uint16_t *table;
static void park(){
  for(auto p:pins){
    gpio_reset_pin(p);
    gpio_set_direction(p,GPIO_MODE_INPUT);
    gpio_set_pull_mode(p,GPIO_FLOATING);
  }
}
static int faults(bool active){
  int bad=0;
  for(auto p:pins){
    if(active && p==CLK)continue;
    gpio_io_config_t io={};
    gpio_get_io_config(p,&io);
    if(io.oe||io.oe_ctrl_by_periph||!io.ie||io.pu||io.pd)bad|=1<<(int(p)-18);
  }
  return bad;
}
static uint32_t step(uint32_t s){
  return ((s<<1)&0x7fffff)|(((s>>22)^(s>>17))&1);
}
// Train once per run. Reject a weak or changing lane alignment.
static int alignLane(int lane,int &score){
  int best=-99;
  score=999;
  for(int lag=-7;lag<=12;lag++){
    int diff=0;
    uint32_t v=seeds[lane];
    for(int i=0;i<512;i++,v=step(v)){
      if(i<24)continue;
      int k=i+lag;
      diff+=((rx[0][k/2]>>((k&1?0:4)+lane))^(v>>22))&1;
    }
    if(diff<score){score=diff;best=lag;}
  }
  return best;
}
static void fill(int lane,int lag){
  uint32_t v=seeds[lane];
  for(int i=0;i<2*N+8;i++,v=step(v)){
    int k=i+lag;
    if(k>=2*Skip && k<2*N)expected[k/2]|=(v>>22)<<((k&1?0:4)+lane);
  }
}
// Independent scalar packing reference: first symbol in low three bits.
static void scalar(){
  for(int i=Skip,j=0;i<N;i+=4,j+=3){
    uint32_t a=0;
    for(int k=0;k<4;k++){
      uint8_t v=expected[i+k];
      a|=uint32_t(((v>>4)&7)|((v&7)<<3))<<(6*k);
    }
    memcpy(packedRef+j,&a,3);
  }
}
static void run(int mhz,int blocks,int mode,int drive,int work,int gap){
  if(mhz<5||mhz>80||blocks<2||blocks>4096||(mode!=0&&mode!=3)||
     drive<0||drive>3||work<0||work>2||gap<3||gap>100||faults(false)){
    Serial.println("ERR args"); return;
  }
  if(work==2 && !table){
    table=(uint16_t*)heap_caps_malloc(65536,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    if(!table){Serial.println("ERR table");return;}
    initTable(table);
  }
  spi_bus_config_t b={};
  b.sclk_io_num=CLK; b.miso_io_num=-1; b.mosi_io_num=-1;
  b.quadwp_io_num=b.quadhd_io_num=-1;
  b.data4_io_num=b.data5_io_num=b.data6_io_num=b.data7_io_num=-1;
  b.max_transfer_sz=N;
  b.flags=SPICOMMON_BUSFLAG_GPIO_PINS;
  spi_device_interface_config_t dev={};
  dev.clock_speed_hz=mhz*1000000; dev.spics_io_num=-1; dev.queue_size=1;
  dev.mode=mode; dev.duty_cycle_pos=128;
  dev.flags=SPI_DEVICE_HALFDUPLEX|SPI_DEVICE_NO_DUMMY;
  spi_device_handle_t h=nullptr;
  esp_err_t err=spi_bus_initialize(SPI3_HOST,&b,SPI_DMA_CH_AUTO);
  bool bus=err==ESP_OK,locked=false;
  if(!err)err=spi_bus_add_device(SPI3_HOST,&dev,&h);
  if(!err){
    // Use input routes only. Do not assign MOSI, WP or HD output pins.
    esp_rom_gpio_connect_in_signal(23,VSPID_IN_IDX,false);
    esp_rom_gpio_connect_in_signal(19,VSPIQ_IN_IDX,false);
    esp_rom_gpio_connect_in_signal(26,VSPIWP_IN_IDX,false);
    esp_rom_gpio_connect_in_signal(0x30,VSPIHD_IN_IDX,false);
    err=gpio_set_drive_capability(CLK,(gpio_drive_cap_t)drive);
    if(!err && faults(true))err=0x1000+faults(true);
    if(!err)err=spi_device_acquire_bus(h,portMAX_DELAY);
    locked=!err;
  }
  int khz=0;
  if(!err)err=spi_device_get_actual_freq(h,&khz);
  spi_transaction_t t={};
  t.rxlength=N*8; t.flags=SPI_TRANS_MODE_QIO;
  auto start=[&](int i){
    t.rx_buffer=rx[i&1];
    esp_rom_delay_us(gap);
    return spi_device_polling_start(h,&t,portMAX_DELAY);
  };
  auto finish=[&](){return spi_device_polling_end(h,portMAX_DELAY);};
  int lag[3]={},score[3]={},done=0,bad=0,first=-1;
  uint32_t errors=0;
  auto compare=[&](int i){
    auto buf=rx[i&1]+Skip;
    auto ref=expected+Skip;
    int len=N-Skip;
    if(work){
      if(work==2)packFast((const uint32_t*)buf,(uint32_t*)out,(N-Skip)/4,table);
      else pack3((const uint32_t*)buf,(uint32_t*)out,(N-Skip)/4);
      buf=out; ref=packedRef; len=Packed;
    }
    if(memcmp(buf,ref,len)){
      bad++;
      for(int j=0;j<len;j++)if(buf[j]!=ref[j]){
        if(first<0)first=j;
        errors+=__builtin_popcount(buf[j]^ref[j]);
      }
    }
  };
  if(!err)err=start(0);
  if(!err)err=finish();
  if(!err){
    memset(expected,0,N);
    for(int i=0;i<3;i++){lag[i]=alignLane(i,score[i]);fill(i,lag[i]);}
    if(work)scalar();
  }
  int64_t begin=esp_timer_get_time();
  for(int i=0;!err && i<blocks;i++){
    err=start(i);
    if(err)break;
    if(i)compare(i-1);
    err=finish();
    if(err)break;
    done++;
    if(bad>=2 || esp_timer_get_time()-begin>1800000)break;
  }
  if(done)compare(done-1);
  int us=esp_timer_get_time()-begin;
  if(locked)spi_device_release_bus(h);
  if(h)spi_bus_remove_device(h);
  if(bus)spi_bus_free(SPI3_HOST);
  park();
  Serial.printf("TRI khz=%d mode=%d drive=%d work=%d gap=%d lag0=%d lag1=%d lag2=%d train=%d blocks=%d bytes=%u us=%d bad=%d errors=%u first=%d err=%d head=",
    khz,mode,drive,work,gap,lag[0],lag[1],lag[2],score[0]+score[1]+score[2],
    done,done*Packed,us,bad,errors,first,err);
  if(done)for(int i=0;i<16;i++)Serial.printf("%02x",rx[0][i]);
  if(first>=0 && first<N-12){Serial.print(" near=");for(int i=first;i<first+12;i++)Serial.printf("%02x",rx[0][i]);}
  Serial.println();
}
void setup(){
  park();
  Serial.begin(115200);
  for(auto &p:rx)p=(uint8_t*)heap_caps_malloc(N,MALLOC_CAP_DMA);
  expected=(uint8_t*)malloc(N);
  out=(uint8_t*)malloc(Packed+4);
  packedRef=(uint8_t*)malloc(Packed);
}
void loop(){
  if(!Serial.available()){delay(1);return;}
  String cmd=Serial.readStringUntil('\n');
  cmd.trim();
  int m,n,p,d,w,g=4;
  if(!rx[0]||!rx[1]||!expected||!out||!packedRef)Serial.println("ERR ram");
  else if(cmd=="status")Serial.printf("TRI1 idle faults=%d\n",faults(false));
  else if(sscanf(cmd.c_str(),"run %d %d %d %d %d %d",&m,&n,&p,&d,&w,&g)>=5)run(m,n,p,d,w,g);
  else Serial.println("ERR command");
}
