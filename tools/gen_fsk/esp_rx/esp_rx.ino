#include <Arduino.h>
#include "hal/adc_ll.h"
#include "driver/gpio.h"
#include "esp_adc/adc_continuous.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"

// Classic ESP32: IO18 -> 400 ohm -> IO33 -> 400 ohm -> GND.
// No output on reset. Bias and test output only during bounded commands.
constexpr gpio_num_t supply=GPIO_NUM_18;
constexpr adc_channel_t input=ADC_CHANNEL_5;
constexpr int block=1024;
static volatile unsigned losses;
static uint16_t frame[block];
static int16_t table[1024];
static bool IRAM_ATTR overflow(adc_continuous_handle_t,const adc_continuous_evt_data_t*,void*) {
  ++losses;
  return false;
}
static void releaseBias() { gpio_reset_pin(supply); gpio_set_pull_mode(supply,GPIO_FLOATING); }
#include "beacon.h"
#include "fsk.h"
static int readMV(adc_oneshot_unit_handle_t unit,adc_cali_handle_t cal) {
  int sum=0,mv=0;
  for (int i=0;i<64;i++){
    int val;
    if (adc_oneshot_read(unit,input,&val)!=ESP_OK) return -1;
    sum+=val;
    delayMicroseconds(80);
  }
  return adc_cali_raw_to_voltage(cal,(sum+32)/64,&mv)==ESP_OK ? mv : -1;
}
static bool bias() {
  releaseBias();
  adc_oneshot_unit_init_cfg_t uc={};uc.unit_id=ADC_UNIT_1;
  adc_oneshot_unit_handle_t unit=nullptr;
  adc_oneshot_chan_cfg_t cc={};cc.bitwidth=ADC_BITWIDTH_12;cc.atten=ADC_ATTEN_DB_12;
  adc_cali_line_fitting_config_t lc={};lc.unit_id=ADC_UNIT_1;lc.atten=cc.atten;lc.bitwidth=cc.bitwidth;lc.default_vref=1100;
  adc_cali_handle_t cal=nullptr;
  int off=-1,on=-1;
  if (adc_oneshot_new_unit(&uc,&unit)==ESP_OK && adc_oneshot_config_channel(unit,input,&cc)==ESP_OK &&
      adc_cali_create_scheme_line_fitting(&lc,&cal)==ESP_OK) {
    delay(5);off=readMV(unit,cal);
    if (off>=0 && off<450) {
      gpio_set_level(supply,1);
      gpio_set_direction(supply,GPIO_MODE_INPUT_OUTPUT);
      delayMicroseconds(200);
      if (gpio_get_level(supply)) {delay(3);on=readMV(unit,cal);}
    }
  }
  if (cal) adc_cali_delete_scheme_line_fitting(cal);
  if (unit) adc_oneshot_del_unit(unit);
  bool ok=on>=1300 && on<=1950;
  if(!ok) releaseBias();
  Serial.printf("BIAS off=%d on=%d ok=%d\n",off,on,int(ok));
  return ok;
}
struct CIC {
  uint64_t a=0,b=0,c=0,d=0,e=0,f=0;
  inline void add(int v){a+=v; b+=a; c+=b;}
  inline int16_t out(unsigned shift){
    uint64_t u=c-d;d=c;uint64_t w=u-e;e=u;int64_t h=int64_t(w-f);f=w;
    // Retain fractional ADC counts on the narrowband link. CIC3 gain
    // is 100^3, NCO full scale 32767, giving ~488 IQ units per ADC
    // count of sinusoid peak. Limit only the IQ output, never the sums.
    if(shift) return constrain((h+(1LL<<(shift-1)))>>shift,-32767LL,32767LL);
    return constrain(h/1000000000LL,-32767LL,32767LL);
  }
};
static void capture(unsigned rate,unsigned hz,unsigned sec,unsigned link=0) {
  // 65536-sample raw snapshots, or a complex 5 kS/s stream from 500 kS/s.
  const bool iq=hz!=0;
  // Sum groups of two or four centered readings before mixing. This
  // cuts the 2 MS/s cost to 500k complex operations/s. A four-point
  // boxcar at 2 MHz attenuates a 25 kHz input by less than 0.03 dB.
  const unsigned group=link?rate/500000:1;
  const unsigned shift=!link?0:rate==2000000?27:rate==1000000?26:25;
  unsigned left=100;
  int midpoint=2048;
  if(!bias()) return;
  adc_continuous_handle_cfg_t hc={};
  hc.max_store_buf_size=32768;hc.conv_frame_size=sizeof(frame);
  adc_continuous_handle_t h=nullptr;
  adc_digi_pattern_config_t pat={};pat.atten=link==6?ADC_ATTEN_DB_6:ADC_ATTEN_DB_12;pat.channel=input;pat.unit=ADC_UNIT_1;pat.bit_width=12;
  adc_continuous_config_t conf={};conf.sample_freq_hz=rate;conf.conv_mode=ADC_CONV_SINGLE_UNIT_1;
  conf.format=ADC_DIGI_OUTPUT_FORMAT_TYPE1;conf.pattern_num=1;conf.adc_pattern=&pat;
  adc_continuous_evt_cbs_t cb={};cb.on_pool_ovf=overflow;
  uint16_t *raw[4]={};
  losses=0;
  esp_err_t err=adc_continuous_new_handle(&hc,&h);
  if(!iq && !err){
    for(auto &ptr:raw){
      ptr=static_cast<uint16_t*>(malloc(32768));
      if(!ptr){err=ESP_ERR_NO_MEM;break;}
    }
  }
  if(!err)err=adc_continuous_config(h,&conf);
  if(!err)err=adc_continuous_register_event_callbacks(h,&cb,nullptr);
  if(!err)err=adc_continuous_start(h);
  bool started=!err;
  // The ESP32 IDF defaults clock the SAR slower than the I2S FIFO.
  // Change only the digital controller and discard startup conversions.
  if(started){
    unsigned div=rate<=100000?16:rate==500000?6:rate==1000000?3:2;
    adc_ll_digi_set_clk_div(div);
    adc_ll_digi_set_fsm_time(8,div,100);
  }
  uint32_t count=0,phase=0,crc=0,bad=0,rail=0;
  unsigned step=uint32_t((uint64_t(hz)<<32)/rate);
  int16_t out[32];
  CIC i,q;
  unsigned sent=0,goal=iq?sec*rate:65536;
  int64_t start=0,end=0,deadline=esp_timer_get_time()+(sec+2)*1000000LL;
  if(!err)Serial.printf("BEGIN %u %u %u\n",rate,hz,iq?sec*20000:131072);
  while (!err && count<goal && esp_timer_get_time()<deadline){
    uint32_t got=0;
    err=adc_continuous_read(h,(uint8_t*)frame,sizeof(frame),&got,100);
    if(err || got!=sizeof(frame)) {if(!err)err=ESP_ERR_INVALID_SIZE;break;}
    if(!start){
      start=esp_timer_get_time();
      if(link){
        int sum=0;
        for(int k=0;k<block;k++) sum+=frame[k]&4095;
        midpoint=sum/block;
      }
      continue;
    }
    end=esp_timer_get_time();
    unsigned idx=0;
    if(group>1) {
      for (int k=0;k<block && count<goal;) {
        int acc=0;
        for(unsigned j=0;j<group;j++){
          unsigned w=frame[k++];
          bad+=(w>>12)!=input;
          int v=w&4095;
          rail+=v==0||v==4095;
          acc+=v-midpoint;
        }
        unsigned angle=phase>>22;
        i.add(acc*table[(angle+256)&1023]);
        q.add(-acc*table[angle]);
        phase+=step*group;
        if(!--left){left=100;out[idx++]=i.out(shift);out[idx++]=q.out(shift);}
        count+=group;
      }
    } else for(int k=0;k<block && count<goal;k++){
      uint16_t w=frame[k];
      bad+=(w>>12)!=input;
      int v=w&4095;
      rail+=v==0||v==4095;
      if (!iq)raw[count>>14][count&16383]=v;
      else{
        unsigned angle=phase>>22;
        i.add((v-midpoint)*table[(angle+256)&1023]);
        q.add((midpoint-v)*table[angle]);
        phase+=step;
        if(!--left){left=100;out[idx++]=i.out(shift);out[idx++]=q.out(shift);}
      }
      ++count;
    }
    if(iq&&idx){
      crc=esp_rom_crc32_le(crc,(uint8_t*)out,idx*2);
      sent+=Serial.write((uint8_t*)out,idx*2);
    }
    if(losses||bad)break;
  }
  releaseBias();
  if(started){
    adc_continuous_stop(h);
    adc_ll_digi_set_clk_div(ADC_LL_DIGI_SAR_CLK_DIV_DEFAULT);
    adc_ll_digi_set_fsm_time(8,ADC_LL_FSM_START_WAIT_DEFAULT,100);
  }
  if(h)adc_continuous_deinit(h);
  if(!iq){
    for(unsigned pos=0;pos<count;pos+=16384){
      unsigned bytes=min<unsigned>(16384u,count-pos)*2;
      uint8_t *src=(uint8_t*)raw[pos>>14];
      crc=esp_rom_crc32_le(crc,src,bytes);
      sent+=Serial.write(src,bytes);
    }
    for(auto ptr:raw)free(ptr);
  }
  Serial.printf("END count=%u bytes=%u us=%lld lost=%u bad=%u rail=%u err=%d crc=%08x\n",count,sent,(long long)(end-start),losses,bad,rail,int(err),crc);
}
static void diagnose() {
  releaseBias();
  gpio_set_direction(supply,GPIO_MODE_INPUT);
  gpio_set_pull_mode(supply,GPIO_PULLUP_ONLY);
  delay(6);
  int up=gpio_get_level(supply);
  releaseBias();
  Serial.printf("weak pullup GPIO18=%d\n",up);
  for (int p : {32,33,26,25,27}) {
    pinMode(p,INPUT_PULLUP);
    delay(5);
    int pu=digitalRead(p);
    pinMode(p,INPUT_PULLDOWN);
    delay(5);
    int pd=digitalRead(p);
    pinMode(p,INPUT);
    Serial.printf("weak GPIO%d up=%d down=%d\n",p,pu,pd);
  }
  for(int j=0;j<2;j++){
    adc_oneshot_unit_init_cfg_t uc={};uc.unit_id=adc_unit_t(j);
    adc_oneshot_unit_handle_t unit=nullptr;
    adc_oneshot_chan_cfg_t cc={};cc.bitwidth=ADC_BITWIDTH_12;cc.atten=ADC_ATTEN_DB_12;
    adc_cali_line_fitting_config_t lc={};lc.unit_id=uc.unit_id;lc.atten=cc.atten;lc.bitwidth=cc.bitwidth;lc.default_vref=1100;
    adc_cali_handle_t cal=nullptr;
    if(adc_oneshot_new_unit(&uc,&unit)!=ESP_OK)continue;
    if(adc_cali_create_scheme_line_fitting(&lc,&cal)!=ESP_OK){adc_oneshot_del_unit(unit);continue;}
    const int pins[]={32,33,34,35,36,39,26,25,27};
    int mv[3][9]={};
    for(int k=0;k<3;k++){
      if(k==1){
        gpio_set_level(supply,1);gpio_set_direction(supply,GPIO_MODE_INPUT_OUTPUT);
        delayMicroseconds(200);
        if(!gpio_get_level(supply)){releaseBias();Serial.println("ERR GPIO18 low");break;}
      }else releaseBias();
      delay(5);
      for(int n=j?6:0;n<(j?9:6);n++){
        adc_unit_t u;adc_channel_t ch;
        if(adc_oneshot_io_to_channel(pins[n],&u,&ch)!=ESP_OK||u!=uc.unit_id||adc_oneshot_config_channel(unit,ch,&cc)!=ESP_OK)continue;
        int sum=0;
        for(int i=0;i<32;i++){
          int v=0;
          adc_oneshot_read(unit,ch,&v);
          sum+=v;
          delayMicroseconds(30);
        }
        adc_cali_raw_to_voltage(cal,(sum+16)/32,&mv[k][n]);
      }
    }
    releaseBias();
    for(int n=j?6:0;n<(j?9:6);n++)Serial.printf("GPIO%d mV %d -> %d -> %d\n",pins[n],mv[0][n],mv[1][n],mv[2][n]);
    adc_cali_delete_scheme_line_fitting(cal);adc_oneshot_del_unit(unit);
  }
  Serial.println("DONE");
}

void setup(){
  idle26();
  releaseBias();
  for(unsigned k=0;k<1024;k++)table[k]=lround(32767*sin(2*PI*k/1024));
  Serial.setTxBufferSize(4096);
  Serial.begin(921600);
  Serial.setTimeout(150);
  Serial.println("ESP-RX ready");
}
void loop(){
  if(!Serial.available()){delay(2);return;}
  String line=Serial.readStringUntil('\n');line.trim();
  unsigned rate,hz,sec;
  if(line=="status") Serial.printf("ESP-RX ADC1 GPIO33 bias GPIO18 idle heap=%u\n",ESP.getFreeHeap());
  else if(line.startsWith("fsk "))cp::send(line);
  else if(line=="tx?")Serial.println("GPIO26 idle | burst A/B/N 800ms | fsk v3");
  else if(line=="burst A")sendSymbol(25,36);
  else if(line=="burst B")sendSymbol(29,36);
  else if(line=="burst N")sendSymbol(0,0);
  else if(line=="diag")diagnose();
  else if(line=="bias"){bias();releaseBias();}
  else if(sscanf(line.c_str(),"raw %u",&rate)==1 && (rate==100000||rate==500000||rate==1000000||rate==2000000)) capture(rate,0,1);
  else if(sscanf(line.c_str(),"fast%u %u %u",&rate,&hz,&sec)==3 && (rate==1||rate==2) && hz>=5000 && hz<=25000 && sec>=1 && sec<=30)capture(rate*1000000,hz,sec,6);
  else if(sscanf(line.c_str(),"link%u %u %u",&rate,&hz,&sec)==3 && (rate==6||rate==12) && hz>=5000 && hz<=245000 && sec>=1 && sec<=30)capture(500000,hz,sec,rate);
  else if(sscanf(line.c_str(),"iq %u %u",&hz,&sec)==2 && hz>=5000 && hz<=245000 && sec>=1 && sec<=30)capture(500000,hz,sec);
  else Serial.println("ERR command");
}
