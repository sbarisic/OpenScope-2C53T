// Temporary ESP32 transmitter. Only the USB host can arm a timed transfer.
// Build with the sibling triple directory on the C++ include path for pack.h.
#include <Arduino.h>
#include <WiFi.h>
#include "esp_wifi.h"
#include "esp_timer.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_rom_gpio.h"
#include "esp_rom_sys.h"
#include "soc/gpio_sig_map.h"
#include "lwip/sockets.h"
#include "pack.h"

constexpr int Payload=1440, Batch=8, Packed=Payload*Batch, Skip=4;
constexpr int N=Packed*4/3+Skip;
constexpr gpio_num_t CLK=GPIO_NUM_18;
constexpr gpio_num_t pins[]={GPIO_NUM_23,GPIO_NUM_19,GPIO_NUM_26,CLK};
static uint8_t *rx,*reference,*dataBuf;
static spi_device_handle_t spi;
static bool bus,locked;
static void park(){
  for(auto p:pins){
    gpio_reset_pin(p);
    gpio_set_direction(p,GPIO_MODE_INPUT);
    gpio_set_pull_mode(p,GPIO_FLOATING);
  }
}
static bool inputs(bool active){
  for(auto p:pins){
    if(active && p==CLK)continue;
    gpio_io_config_t io={};
    if(gpio_get_io_config(p,&io)!=ESP_OK || io.oe || io.oe_ctrl_by_periph ||
       !io.ie || io.pu || io.pd)return false;
  }
  return true;
}

// The BA image reseeds after a clock gap. Compare every nibble (including
// the unused zero bit) against the three-cycle lag measured in triple/bench.csv.
// The initial four bytes include pipeline fill and never enter the payload.
static void makeReference(){
  uint32_t v[]={0x362c5b,0x5a7369,0x6e8531};
  memset(reference,0,N);
  for(int i=3;i<2*N;i++){
    for(int lane=0;lane<3;lane++){
      uint32_t s=v[lane];
      reference[i/2]|=(s>>22)<<((i&1?0:4)+lane);
      v[lane]=((s<<1)&0x7fffff)|(((s>>22)^(s>>17))&1);
    }
  }
}
static int drive=2,mode=3;
static bool openBus(){
  // Same routing as triple. Configure the clock alone as an output.
  // Connecting IO0..2 via the input matrix avoids QIO output contention.
  spi_bus_config_t b={};
  b.sclk_io_num=CLK; b.miso_io_num=b.mosi_io_num=-1;
  b.quadwp_io_num=b.quadhd_io_num=-1;
  b.data4_io_num=b.data5_io_num=b.data6_io_num=b.data7_io_num=-1;
  b.max_transfer_sz=N;
  b.flags=SPICOMMON_BUSFLAG_GPIO_PINS;
  spi_device_interface_config_t dev={};
  dev.clock_speed_hz=80000000; dev.spics_io_num=-1; dev.queue_size=1;
  dev.mode=mode; dev.duty_cycle_pos=128;
  dev.flags=SPI_DEVICE_HALFDUPLEX|SPI_DEVICE_NO_DUMMY;
  bus=spi_bus_initialize(SPI3_HOST,&b,SPI_DMA_CH_AUTO)==ESP_OK;
  if(!bus || spi_bus_add_device(SPI3_HOST,&dev,&spi)!=ESP_OK)return false;
  esp_rom_gpio_connect_in_signal(23,VSPID_IN_IDX,false);
  esp_rom_gpio_connect_in_signal(19,VSPIQ_IN_IDX,false);
  esp_rom_gpio_connect_in_signal(26,VSPIWP_IN_IDX,false);
  esp_rom_gpio_connect_in_signal(0x30,VSPIHD_IN_IDX,false);
  int khz=0;
  if(gpio_set_drive_capability(CLK,(gpio_drive_cap_t)drive)!=ESP_OK || !inputs(true) ||
     spi_device_get_actual_freq(spi,&khz)!=ESP_OK || khz!=80000)return false;
  locked=spi_device_acquire_bus(spi,portMAX_DELAY)==ESP_OK;
  return locked;
}
static void closeBus(){
  if(locked)spi_device_release_bus(spi);
  if(spi)spi_bus_remove_device(spi);
  if(bus)spi_bus_free(SPI3_HOST);
  spi=nullptr; bus=locked=false;
  park();
}
static unsigned badPos, dmaError;

static bool capture(bool warm=false){
  spi_transaction_t t={};
  t.rx_buffer=rx; t.rxlength=N*8; t.flags=SPI_TRANS_MODE_QIO;
  esp_rom_delay_us(3);
  dmaError=spi_device_polling_transmit(spi,&t);
  if(dmaError)return false;
  if(warm)return true;
  if(memcmp(rx+Skip,reference+Skip,N-Skip)){
    for(badPos=Skip;badPos<N && rx[badPos]==reference[badPos];badPos++){}
    return false;
  }
  pack3((const uint32_t*)(rx+Skip),(uint32_t*)dataBuf,(N-Skip)/4);
  return true;
}
static void diag(int blocks){
  if(blocks<1||blocks>1000||!inputs(false)){Serial.println("ERR probe");return;}
  bool ok=openBus() && capture(true);
  unsigned good=0,bad=0;
  for(int i=0;ok && i<blocks;i++){
    if(capture())good++;
    else {
      bad++;
      if(bad==1){
        Serial.printf("MIS pos=%u dma=%u head=",badPos,dmaError);
        for(int j=0;j<20;j++)Serial.printf("%02x",rx[j]);
        if(badPos<N)Serial.printf(" rx=%02x ref=%02x",rx[badPos],reference[badPos]);
        Serial.println();
      }
    }
  }
  closeBus();
  Serial.printf("DMA ok=%d good=%u bad=%u mode=%d drive=%d pins=%d\n",ok,good,bad,mode,drive,inputs(false));
}
static void status(){
  int8_t power=0;
  wifi_ps_type_t ps=WIFI_PS_NONE;
  wifi_bandwidth_t bw=WIFI_BW_HT20;
  esp_wifi_get_max_tx_power(&power);
  esp_wifi_get_ps(&ps);
  esp_wifi_get_bandwidth(WIFI_IF_STA,&bw);
  Serial.printf("WB1 idle pins=%d net=%d ip=%s rssi=%d heap=%u channel=%d power=%d ps=%d bw=%d\n",inputs(false),
    WiFi.status()==WL_CONNECTED,WiFi.localIP().toString().c_str(),WiFi.RSSI(),ESP.getFreeHeap(),WiFi.channel(),power,ps,bw);
}
static void join(){
  // Length-prefixed binary data on USB only. No echo, serial text logging
  // or NVS credential storage. Stop before connect if RAM storage fails.
  uint8_t len[2]={};
  wifi_config_t cfg={};
  if(Serial.readBytes(len,2)!=2 || !len[0] || len[0]>32 || len[1]>63 ||
     Serial.readBytes(cfg.sta.ssid,len[0])!=len[0] ||
     Serial.readBytes(cfg.sta.password,len[1])!=len[1]){
    Serial.println("ERR join");return;
  }
  WiFi.persistent(false);
  // Arduino reapplies its saved power mode on station start.
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(false);
  bool ok=WiFi.mode(WIFI_STA) && esp_wifi_set_storage(WIFI_STORAGE_RAM)==ESP_OK &&
          esp_wifi_set_ps(WIFI_PS_NONE)==ESP_OK;
  if(ok){
    esp_wifi_disconnect();
    cfg.sta.scan_method=WIFI_ALL_CHANNEL_SCAN;
    cfg.sta.sort_method=WIFI_CONNECT_AP_BY_SIGNAL;
    esp_wifi_set_bandwidth(WIFI_IF_STA,WIFI_BW_HT20);
    esp_wifi_set_max_tx_power(60);
    ok=esp_wifi_set_config(WIFI_IF_STA,&cfg)==ESP_OK && esp_wifi_connect()==ESP_OK;
  }
  memset(&cfg,0,sizeof(cfg));
  for(int i=0;ok && i<160 && WiFi.status()!=WL_CONNECTED;i++)delay(100);
  if(!ok || WiFi.status()!=WL_CONNECTED || esp_wifi_set_ps(WIFI_PS_NONE)!=ESP_OK)Serial.println("ERR connect");
  else status();
}
static bool waitRead(int fd){
  fd_set fds;FD_ZERO(&fds);FD_SET(fd,&fds);
  timeval tv={4,0};
  return select(fd+1,&fds,nullptr,nullptr,&tv)==1;
}
struct Packet {uint32_t token,seq;uint8_t payload[Payload];};
static Packet packet;
static void run(int tcp,int source,int kbps,int ms,uint32_t token,const char *ip){
  const bool fpga=source==1, held=source==2;
  if((unsigned)tcp>1 || (unsigned)source>2 || kbps<0 || kbps>60000 ||
     ms<100 || ms>60000 || !token || !inputs(false) || WiFi.status()!=WL_CONNECTED){
    Serial.println("ERR args"); return;
  }
  // The host opens the flow, avoiding an inbound firewall exception. Limit
  // replies to the address and unpredictable run token supplied over USB.
  int server=socket(AF_INET,tcp?SOCK_STREAM:SOCK_DGRAM,0);
  sockaddr_in local={},peer={};
  local.sin_family=AF_INET; local.sin_port=htons(49170);
  local.sin_addr.s_addr=INADDR_ANY;
  socklen_t plen=sizeof(peer);
  int one=1;
  if(server>=0)setsockopt(server,SOL_SOCKET,SO_REUSEADDR,&one,sizeof(one));
  if(server<0 || bind(server,(sockaddr*)&local,sizeof(local))<0 || (tcp && listen(server,1)<0)){
    if(server>=0)close(server);
    Serial.println("ERR bind");return;
  }
  Serial.println("READY");
  int fd=-1;
  uint32_t hello=0;
  if(waitRead(server)){
    if(tcp){
      fd=accept(server,(sockaddr*)&peer,&plen);
      if(fd>=0 && (!waitRead(fd) || recv(fd,&hello,4,0)!=4))hello=0;
    }else{
      fd=server;
      if(recvfrom(fd,&hello,4,0,(sockaddr*)&peer,&plen)!=4)hello=0;
    }
  }
  if(fd<0 || hello!=token || peer.sin_addr.s_addr!=inet_addr(ip)){
    if(fd>=0 && tcp)close(fd);
    close(server); Serial.println("ERR peer");return;
  }
  timeval timeout={1,0};
  setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout));
  int err=0,retries=0,blocks=0;
  uint32_t seq=0,late=0,maxGap=0;
  // The held control configures the same bus without clocking any data.
  if((fpga || held) && !openBus())err=1;
  if(!err && fpga && (!capture(true) || !capture()))err=1;
  if(!fpga)pack3((const uint32_t*)(reference+Skip),(uint32_t*)dataBuf,(N-Skip)/4);
  int64_t start=esp_timer_get_time(),last=start;
  packet.token=token;
  while(!err && esp_timer_get_time()-start<int64_t(ms)*1000){
    if(seq%Batch==0 && fpga){
      if(!capture()){err=2;break;}
      blocks++;
    }
    // Absolute deadlines avoid accumulating one sleep error per datagram.
    if(kbps){
      int64_t due=start+int64_t(seq)*Payload*8000/kbps;
      int wait=due-esp_timer_get_time();
      if(wait>2000)delay((wait-1000)/1000);
      wait=due-esp_timer_get_time();
      if(wait>0)esp_rom_delay_us(wait);
      else if(wait < -20000)late++;
    }
    packet.seq=seq;
    memcpy(packet.payload,dataBuf+(seq%Batch)*Payload,Payload);
    int sent=0;
    while(sent<(int)sizeof(packet)){
      int n=tcp?send(fd,((uint8_t*)&packet)+sent,sizeof(packet)-sent,0):
        sendto(fd,&packet,sizeof(packet),0,(sockaddr*)&peer,plen);
      if(n>0 && (tcp || n==sizeof(packet))){sent+=n;continue;}
      if(n<0 && (errno==ENOMEM || errno==ENOBUFS || errno==EAGAIN) &&
         esp_timer_get_time()-last<1000000){retries++;delay(1);continue;}
      err=3;break;
    }
    if(!err){
      seq++;
      int64_t now=esp_timer_get_time();
      if(now-last>maxGap)maxGap=now-last;
      last=now;
    }
  }
  uint32_t us=esp_timer_get_time()-start;
  if(fpga || held)closeBus();
  if(tcp)close(fd);
  close(server);
  Serial.printf("END sent=%u us=%u blocks=%d err=%d retries=%d late=%u pause=%u pins=%d rssi=%d source_id=%d\n",
    seq,us,blocks,err,retries,late,maxGap,inputs(false),WiFi.RSSI(),source);
}
void setup(){
  park();Serial.begin(115200);Serial.setTimeout(1500);
  rx=(uint8_t*)heap_caps_malloc(N,MALLOC_CAP_DMA);
  dataBuf=(uint8_t*)malloc(Packed+4);
  reference=(uint8_t*)malloc(N);
  if(rx&&dataBuf&&reference)makeReference();
}
void loop(){
  if(!Serial.available()){delay(1);return;}
  String line=Serial.readStringUntil('\n');
  line.trim();
  int tcp,fpga,kbps,ms;
  unsigned token;
  char ip[16];
  if(!rx||!dataBuf||!reference)Serial.println("ERR memory");
  else if(line=="status")status();
  else if(line=="join")join();
  else if(sscanf(line.c_str(),"probe %d %d %d",&tcp,&fpga,&ms)==3 &&
          (tcp==0 || tcp==3) && fpga>=0 && fpga<=3){
    mode=tcp;drive=fpga;diag(ms);
  }
  else if(sscanf(line.c_str(),"sleep %d",&ms)==1 && (ms==0||ms==1)){
    esp_wifi_set_ps(ms?WIFI_PS_MIN_MODEM:WIFI_PS_NONE);status();
  }
  else if(sscanf(line.c_str(),"tx %d",&ms)==1 && ms>=8 && ms<=78){
    esp_wifi_set_max_tx_power(ms);status();
  }
  else if(sscanf(line.c_str(),"phy %d",&ms)==1 && ms>=1 && ms<=3){
    esp_wifi_disconnect();delay(300);
    esp_wifi_set_protocol(WIFI_IF_STA,ms==1?WIFI_PROTOCOL_11B:ms==2?
        WIFI_PROTOCOL_11B|WIFI_PROTOCOL_11G:WIFI_PROTOCOL_11B|WIFI_PROTOCOL_11G|WIFI_PROTOCOL_11N);
    esp_wifi_connect();
    for(int i=0;i<120 && WiFi.status()!=WL_CONNECTED;i++)delay(100);
    status();
  }
  else if(line=="leave"){WiFi.disconnect(true,false);park();Serial.println("OFF");}
  else if(sscanf(line.c_str(),"run %d %d %d %d %u %15s",&tcp,&fpga,&kbps,&ms,&token,ip)==6)
    run(tcp,fpga,kbps,ms,token,ip);
  else Serial.println("ERR command");
}
