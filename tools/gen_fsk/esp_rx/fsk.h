#pragma once
#include <inttypes.h>

// No restart between bits or frames. One finite train per command.
namespace cp {
constexpr uint32_t fs=128000, frameBits=96, chunk=2048;
static uint8_t wave[chunk];
static uint16_t crc(const uint8_t* d, int len){
  uint16_t v=0xffff;
  while(len--){
    v^=uint16_t(*d++)<<8;
    for(int k=0;k<8;++k)v=(v&0x8000)?(v<<1)^0x1021:v<<1;
  }
  return v;
}
static void makeFrame(uint8_t* b, unsigned seq, uint64_t payload){
  b[0]=0xd3;b[1]=0x91;b[2]=0xda;b[3]=seq;
  payload+=seq*UINT64_C(0x9e3779b97f4b);
  for(int k=0;k<6;k++)b[4+k]=payload>>(40-8*k);
  uint16_t check=crc(b+3,7);
  b[10]=check>>8;b[11]=check;
}
static void send(const String& command){
  unsigned fc,rate,amp,count;
  char hex[13]={},extra;
  if(sscanf(command.c_str(),"fsk %u %u %u %u %12[0-9a-fA-F]%c",&fc,&rate,&amp,&count,hex,&extra)!=5 ||
     strlen(hex)!=12 || fc<6000 || fc>8000 || rate<25 || rate>4000 ||
     !amp || amp>96 || !count || count>255 || count*frameBits>rate*14){
    Serial.println("ERR fsk");return;
  }
  // MSK for the faster modes. These rates make the tone spacing exactly baud/2.
  const bool msk=rate>=1600;
  const unsigned deviation=msk?rate/4:500;
  if((msk && rate%4) || fc+deviation>8600){ Serial.println("ERR tones");return; }
  const uint64_t payload=strtoull(hex,nullptr,16);
  releaseBias();
  dac_continuous_config_t conf={};
  conf.chan_mask=DAC_CHANNEL_MASK_CH1;
  conf.desc_num=6;conf.buf_size=2048;
  conf.freq_hz=fs;
  conf.clk_src=DAC_DIGI_CLK_SRC_DEFAULT;
  conf.chan_mode=DAC_CHANNEL_MODE_SIMUL;
  dac_continuous_handle_t h=nullptr;
  esp_err_t err=dac_continuous_new_channels(&conf,&h);
  if(!err)err=dac_continuous_enable(h);
  bool enabled=!err;
  uint8_t b[12];
  makeFrame(b,0,payload);
  uint32_t nbits=count*frameBits;
  uint32_t samples=(uint64_t(nbits)*fs+rate-1)/rate;
  const uint32_t guard=512, total=samples+2*guard;
  const uint32_t padded=(total+chunk-1)/chunk*chunk;
  uint32_t phase=0, clock=0, bit=0, written=0;
  auto start=millis();
  while(!err && written<padded){
    if(millis()-start>15000){err=ESP_ERR_TIMEOUT;break;}
    for(unsigned i=0;i<chunk;i++){
      uint32_t n=written+i;
      if(n>=total){wave[i]=128; continue;}
      unsigned j=bit%frameBits;
      bool data=n>=guard && n<guard+samples;
      bool hi=data && (b[j/8]&(128>>(j%8)));
      // Short edge taper at the two ends of the train only.
      int gain=amp;
      if(n<128)gain=gain*n/128;
      if(total-n<=128)gain=gain*(total-n-1)/128;
      wave[i]=128+((gain*table[phase/125])>>15);
      phase+=hi?fc+deviation:fc-deviation;
      if(phase>=fs)phase-=fs;
      if(!data)continue;
      clock+=rate;
      if(clock>=fs){
        clock-=fs;
        ++bit;
        if(j==frameBits-1 && bit<nbits)makeFrame(b,bit/frameBits,payload);
        // Apply the new slope for the fraction of this sample past the boundary.
        // For MSK the frequency difference is rate/2, in phase units per sample.
        if(msk && clock){
          unsigned next=bit%frameBits;
          bool after=bit<nbits && (b[next/8]&(128>>(next%8)));
          if(after!=hi)phase=(phase+fs+(after?int(clock/2):-int(clock/2)))%fs;
        }
      }
    }
    size_t loaded=0;
    err=dac_continuous_write(h,wave,sizeof wave,&loaded,300);
    if(!err && loaded!=sizeof wave)err=ESP_FAIL;
    written+=loaded;
  }
  if(enabled){
    delay(60); // six 1024-sample DMA buffers at 128 kS/s
    esp_err_t e=dac_continuous_disable(h);
    if(!err)err=e;
  }
  if(h){
    esp_err_t e=dac_continuous_del_channels(h);
    if(!err)err=e;
  }
  idle26();
  Serial.printf("FSK fc=%u rate=%u amp=%u frames=%u bits=%u written=%u ms=%u err=%d idle\n",
                fc,rate,amp,count,bit,written,unsigned(millis()-start),int(err));
}
}
