// Wireless I/Q transmitter. Only the USB host can arm a timed transfer.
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
constexpr int N=1000;
constexpr gpio_num_t CLK=GPIO_NUM_18;
constexpr gpio_num_t pins[]={GPIO_NUM_23,GPIO_NUM_19,GPIO_NUM_26,CLK};
static uint8_t *rx;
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

static int drive=2,mode=3,mhz=40;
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
  dev.clock_speed_hz=mhz*1000000; dev.spics_io_num=-1; dev.queue_size=1;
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
     spi_device_get_actual_freq(spi,&khz)!=ESP_OK || khz!=mhz*1000)return false;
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
static void status(){
  int8_t power=0;
  wifi_ps_type_t ps=WIFI_PS_NONE;
  wifi_bandwidth_t bw=WIFI_BW_HT20;
  esp_wifi_get_max_tx_power(&power);
  esp_wifi_get_ps(&ps);
  esp_wifi_get_bandwidth(WIFI_IF_STA,&bw);
  Serial.printf("IQ1 idle pins=%d net=%d ip=%s rssi=%d heap=%u channel=%d power=%d ps=%d bw=%d\n",inputs(false),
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
  else {esp_wifi_set_max_tx_power(78);status();}
}
static bool waitRead(int fd){
  fd_set fds;FD_ZERO(&fds);FD_SET(fd,&fds);
  timeval tv={4,0};
  return select(fd+1,&fds,nullptr,nullptr,&tv)==1;
}

// Every packet carries three 240-sample blocks and their FPGA CRCs.
// The wire layout is little-endian, signed 8-bit I and then Q.
struct Packet {
  uint32_t token, id;
  uint16_t config, seq[3], crc[3], reserved;
  uint8_t iq[1440];
};
static_assert(sizeof(Packet)==1464);
constexpr int Slots=104;
static Packet *pool[Slots];
static QueueHandle_t available,queued;
static SemaphoreHandle_t finished;
static uint8_t unpack[256];
static uint16_t table[256];
static uint16_t words[245];
static unsigned dma,invalid,empty,crcErrors,slips,txDrops,sent,highwater,retries;
static int alignAt;
static int sockfd,sendCore=0;
static sockaddr_in peer;
static void tables(){
  for(int i=0;i<256;i++){
    int c=i;
    for(int j=0;j<8;j++)c=(c>>1)^((c&1)?0xa001:0);
    table[i]=c;
    int a=i>>4,b=i&15;
    unpack[i]=((0x69>>a)&(0x69>>b)&1) ? ((a&3)|((b&3)<<2)) : 0x80;
  }
}
static inline uint8_t nib(int i){return (rx[i/2]>>((i&1)?0:4))&15;}
static inline uint16_t decode(int i){
  uint16_t out=0;
  for(int j=0;j<8;j++){
    uint8_t n=nib(i+j);
    if(!(0x69&(1<<n)))return 0;
    out|=(n&3)<<(2*j);
  }
  return out;
}
// The input matrix adds several cycles. Locate the marker on every
// transaction and check lane parity before using a RAM word.
static int capture(){
  spi_transaction_t t={};
  t.rx_buffer=rx; t.rxlength=N*8; t.flags=SPI_TRANS_MODE_QIO;
  esp_rom_delay_us(3);
  if(spi_device_polling_transmit(spi,&t)){dma++;return -1;}
  int pos=alignAt;
  uint16_t marker=decode(pos);
  if(marker!=0xdce5 && marker!=0x315a){
    for(pos=16;pos<=23;pos++){
      marker=decode(pos);
      if(marker==0xdce5 || marker==0x315a)break;
    }
    if(pos>23){invalid++;return -1;}
    alignAt=pos;slips++;
  }
  if(marker==0x315a){empty++;return 0;}
  const uint8_t *p=rx+(pos+8)/2;
  uint8_t *out=(uint8_t*)words;
  unsigned parity=0;
  for(int j=0;j<488;j++,p+=2){
    unsigned a=pos&1 ? uint8_t((p[0]<<4)|(p[1]>>4)) : p[0];
    unsigned b=pos&1 ? uint8_t((p[1]<<4)|(p[2]>>4)) : p[1];
    unsigned lo=unpack[a],hi=unpack[b];
    parity|=lo|hi;
    out[j]=lo|(hi<<4);
  }
  if((parity&128) || (words[0]^words[1])!=65535){invalid++;return -1;}
  uint16_t crc=65535;
  for(int i=8;i<488;i++)crc=(crc>>8)^table[(crc^out[i])&255];
  if(crc!=words[3]){crcErrors++;return -1;}
  return 1;
}
static void dump(){
  Serial.print(" head=");
  for(int j=0;j<32;j++)Serial.printf("%02x",rx[j]);
}
static void probe(){
  dma=invalid=empty=crcErrors=slips=0;alignAt=17;
  unsigned good=0,gaps=0;uint16_t last=0;
  bool ok=openBus();
  int64_t end=esp_timer_get_time()+180000;
  while(ok && esp_timer_get_time()<end){
    int r=capture();
    if(r<0)break;
    if(!r){delay(1);continue;}
    if(good && uint16_t(words[0]-last)!=1)gaps++;
    last=words[0];good++;
  }
  closeBus();
  Serial.printf("PROBE ok=%d good=%u empty=%u gaps=%u invalid=%u crc=%u dma=%u align=%d cfg=%04x seq=%u pins=%d",
      ok,good,empty,gaps,invalid,crcErrors,dma,alignAt,words[2],last,inputs(false));
  dump();
  for(int j=0;j<20;j++)Serial.printf(" %04x",words[j]);
  Serial.println();
}
static void sender(void*){
  Packet *p;
  while(xQueueReceive(queued,&p,portMAX_DELAY)==pdTRUE && p){
    int64_t since=esp_timer_get_time();
    while(true){
      int n=sendto(sockfd,p,sizeof(*p),0,(sockaddr*)&peer,sizeof(peer));
      if(n==sizeof(*p)){sent++;break;}
      if(n<0 && (errno==ENOMEM||errno==ENOBUFS||errno==EAGAIN)
         && esp_timer_get_time()-since<100000){retries++;delay(1);continue;}
      txDrops++;break;
    }
    xQueueSend(available,&p,portMAX_DELAY);
    // Leave scheduling time for the Wi-Fi core's idle watchdog under
    // continuous load, even if the socket never reports backpressure.
    if(((sent+txDrops)&31)==0)delay(1);
  }
  xSemaphoreGive(finished);
  vTaskDelete(nullptr);
}
static void run(int cfg,int ms,uint32_t token,const char *ip){
  if((ms && ms<100)||ms>3600000||!token||!inputs(false)||WiFi.status()!=WL_CONNECTED ||
     (cfg&31)<10||(cfg&31)>25||!pool[Slots-1]){
    Serial.println("ERR args");return;
  }
  sockfd=socket(AF_INET,SOCK_DGRAM,0);
  sockaddr_in local={};
  local.sin_family=AF_INET;local.sin_port=htons(49170);local.sin_addr.s_addr=INADDR_ANY;
  if(sockfd<0||bind(sockfd,(sockaddr*)&local,sizeof(local))<0){
    if(sockfd>=0)close(sockfd);
    Serial.println("ERR bind");return;
  }
  Serial.println("READY");
  uint32_t hello=0;
  socklen_t plen=sizeof(peer);
  if(!waitRead(sockfd)||recvfrom(sockfd,&hello,4,0,(sockaddr*)&peer,&plen)!=4||
    hello!=token||peer.sin_addr.s_addr!=inet_addr(ip)){
    close(sockfd);Serial.println("ERR peer");return;
  }
  timeval timeout={0,50000};
  setsockopt(sockfd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout));
  dma=invalid=empty=crcErrors=slips=sent=txDrops=highwater=retries=0;
  alignAt=17;
  if(!openBus()||xTaskCreatePinnedToCore(sender,"udp",4096,nullptr,3,nullptr,sendCore)!=pdPASS){
    closeBus();close(sockfd);Serial.println("ERR init");return;
  }
  unsigned packets=0,miss=0,ring=0,old=0,part=0;
  Packet *p=nullptr;
  uint16_t last=0;
  int64_t start=0,until=esp_timer_get_time()+1500000;
  // Drain previous epochs and the backlog from the PC handshake. Begin
  // measuring on the first new bank after observing an empty FIFO.
  bool drained=false;
  while(esp_timer_get_time()<until){
    if(Serial.available()){
      int key=Serial.read();
      if(key=='!')break;
      if(key=='+' && !ms && start)until=esp_timer_get_time()+5000000;
    }
    int r=capture();
    if(r<0){if(dma || invalid+crcErrors>=8)break;continue;}
    if(!r){drained=true;delay(1);continue;}
    if(!drained || words[2]!=cfg){old++;continue;}
    if(!start){
      start=esp_timer_get_time();until=start+int64_t(ms?ms:5000)*1000;
    }else miss+=uint16_t(words[0]-last-1);
    last=words[0];
    if(!part){
      p=nullptr;
      if(xQueueReceive(available,&p,0)==pdTRUE){
        p->token=token;p->id=packets;p->config=cfg;p->reserved=0;
      }
    }
    if(p){
      p->seq[part]=last;p->crc[part]=words[3];
      memcpy(p->iq+part*480,words+4,480);
    }
    if(++part==3){
      if(p){
        xQueueSend(queued,&p,portMAX_DELAY);
        unsigned q=uxQueueMessagesWaiting(queued);if(q>highwater)highwater=q;
      }else ring++;
      packets++;part=0;p=nullptr;
    }
  }
  uint64_t elapsed=start ? esp_timer_get_time()-start : 0;
  closeBus();
  if(p)xQueueSend(available,&p,portMAX_DELAY);
  p=nullptr;xQueueSend(queued,&p,portMAX_DELAY);
  xSemaphoreTake(finished,portMAX_DELAY);
  close(sockfd);
  Serial.printf("END sent=%u frames=%u tail=%u us=%llu gaps=%u ring=%u drops=%u dma=%u invalid=%u crc=%u empty=%u old=%u align=%d slips=%u peak=%u retries=%u rssi=%d core=%d pins=%d\n",
    sent,packets,part,elapsed,miss,ring,txDrops,dma,invalid,crcErrors,empty,old,alignAt,slips,highwater,retries,WiFi.RSSI(),sendCore,inputs(false));
}
void setup(){
  park();Serial.begin(115200);Serial.setTimeout(1500);tables();
  rx=(uint8_t*)heap_caps_malloc(N,MALLOC_CAP_DMA);
  available=xQueueCreate(Slots,sizeof(Packet*));
  queued=xQueueCreate(Slots,sizeof(Packet*));
  finished=xSemaphoreCreateBinary();
  if(rx&&available&&queued&&finished)for(int j=0;j<Slots;j++){
    pool[j]=(Packet*)malloc(sizeof(Packet));
    if(!pool[j])break;
    xQueueSend(available,&pool[j],0);
  }
}
void loop(){
  if(!Serial.available()){delay(1);return;}
  String line=Serial.readStringUntil('\n');line.trim();
  int cfg,ms;unsigned token;char ip[16];
  if(!pool[Slots-1])Serial.println("ERR memory");
  else if(line=="status")status();
  else if(line=="join")join();
  else if(sscanf(line.c_str(),"sender %d",&cfg)==1 && (cfg==0||cfg==1)){
    sendCore=cfg;Serial.println("OK");
  }
  else if(sscanf(line.c_str(),"clock %d %d",&cfg,&ms)==2 &&
          (cfg==10||cfg==20||cfg==40) && (ms==0||ms==3)){
    mhz=cfg;mode=ms;Serial.println("OK");
  }
  else if(line=="probe" && inputs(false))probe();
  else if(line=="leave"){WiFi.disconnect(true,false);park();Serial.println("OFF");}
  else if(sscanf(line.c_str(),"stream %d %d %u %15s",&cfg,&ms,&token,ip)==4)run(cfg,ms,token,ip);
  else Serial.println("ERR command");
}
