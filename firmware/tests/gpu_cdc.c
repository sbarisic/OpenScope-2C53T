// Called only in the emulator. USB SRAM and the endpoint registers are
// ordinary mapped memory here. The handler and vendor code are the actual
// instructions from the guest. The fixture supplies the peripheral state.
#include "at32f403a_407.h"
#include "usbd_core.h"
#include "cdc_class.h"
#include "usb_debug.h"
#define CHECK(expr) do { if (!(expr)) return __LINE__; } while(0)

struct hooks {
    usb_sts_type (*setup)(void *,usb_setup_type *);
    usb_sts_type (*event)(void *,usbd_event_type);
};

unsigned cdc_fixture(usbd_core_type *dev,volatile uint32_t *tick,unsigned n,const struct hooks *hooks)
{
    uint8_t received[66];
    const unsigned ep=USBD_CDC_BULK_OUT_EPT;
    volatile uint32_t *reg=&USB->ept[ep];
    usb_ept_info *out=&dev->ept_out[ep];
    dev->conn_state=USB_CONN_STATE_CONFIGURED;
    dev->class_handler=&cdc_class_handler;
    cdc_struct_type *cdc=dev->class_handler->pdata;
    CHECK(n>0 && n<=sizeof cdc->g_rx_buff);
    // Session ownership follows DTR changes and bus reset. No repeated
    // session changes on duplicate setup calls or normal suspend.
    usb_setup_type setup={.bmRequestType=0x21,.bRequest=0x22,.wValue=1};
    unsigned serial=usb_debug_raw_session();
    hooks->setup(dev,&setup);
    hooks->setup(dev,&setup);
    CHECK(usb_debug_raw_session()==serial+1);
    setup.wValue=2;
    hooks->setup(dev,&setup);
    setup.wValue=3;
    hooks->setup(dev,&setup);
    hooks->event(dev,USBD_SUSPEND_EVENT);
    CHECK(usb_debug_raw_session()==serial+3);
    hooks->event(dev,USBD_RESET_EVENT);
    CHECK(usb_debug_raw_session()==serial+4);
    cdc->g_tx_completed=1;
    CHECK(usb_debug_raw_drain());
    dev->conn_state=USB_CONN_STATE_SUSPENDED;
    CHECK(!usb_debug_raw_drain());
    dev->conn_state=USB_CONN_STATE_CONFIGURED;
    cdc->g_rx_completed=0;
    out->maxpacket=sizeof cdc->g_rx_buff;
    out->trans_buf=cdc->g_rx_buff;
    out->trans_len=0;
    out->rx_addr=EPT1_RX_ADDR;
    uint32_t lost,stalls,heals,base;
    usb_debug_raw_counters(&base,&stalls,&heals);
    // Each halfword occupies its own 32-bit word in the packet RAM.
    for (unsigned i=0;i<n;i+=2)
        *(volatile uint32_t *)(g_usb_packet_address+2*(EPT1_RX_ADDR+i))=
            0x2100+((i>>1)<<8)+(0x40+(i>>1));
    *GET_RX_LEN_ADDR(ep)=n;
    for (unsigned i=0;i<sizeof received;i++) received[i]=0xdf;
    *tick=100;
    *reg=USB_RX_NAK|USB_RXTC|ep;
    CHECK(!usb_debug_raw_read(received+1));
    *tick+=30;
    CHECK(!usb_debug_raw_read(received+1));
    *reg=USB_RX_NAK|ep;
    CHECK(!usb_debug_raw_read(received+1));
    *reg=USB_RX_VALID|ep;
    *tick+=2;
    CHECK(!usb_debug_raw_read(received+1));
    // Lost completion, including an RTOS tick wrap.
    *reg=USB_RX_NAK|ep;
    *tick=0xfffffffb;
    CHECK(!usb_debug_raw_read(received+1));
    *tick+=9;
    CHECK(!usb_debug_raw_read(received+1));
    *tick+=1;
    CHECK(usb_debug_raw_read(received+1)==n);
    CHECK(received[0]==0xdf && received[n+1]==0xdf);
    for (unsigned i=0;i<n;i++)
        CHECK(received[i+1]==((i&1)?0x21:0x40)+(i>>1));
    CHECK(!cdc->g_rx_completed && out->trans_len==0 && out->trans_buf==cdc->g_rx_buff);
    // The device toggles RX status by writing the changed bits.
    CHECK((*reg&USB_RXSTS)==(USB_RX_VALID^USB_RX_NAK));
    *reg=USB_RX_VALID|ep;
    *tick+=30;
    CHECK(!usb_debug_raw_read(received+1));
    usb_debug_raw_counters(&lost,&stalls,&heals);
    CHECK(lost==base+1);
    // A normal completion must be left alone, even if a suspect was seen.
    *reg=USB_RX_NAK|ep;
    CHECK(!usb_debug_raw_read(received+1));
    cdc->g_rx_buff[0]='?';
    cdc->g_rxlen=1;
    cdc->g_rx_completed=1;
    *tick+=20;
    CHECK(usb_debug_raw_read(received+1)==1 && received[1]=='?');
    usb_debug_raw_counters(&lost,&stalls,&heals);
    CHECK(lost==base+1);
    return 0;
}
