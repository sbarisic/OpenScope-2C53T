// Private SPI3 adapter for sdr_top.v. Only the acquisition task owns CS.
// Keep the mode-3 edges, byte order and DMA body used by stream_hw_read.
#include "receiver.h"
static bool wide_capable;
bool radio_wide(void) {return wide_capable;}
bool radio_configure(unsigned range)
{
    for(unsigned n=0;n<2;n++) {
        // D0 byte 5 was 01 on the 100 kIQ/s receiver. Require the new
        // capability before requesting mode 5, even after an FPGA rollback.
        uint8_t m[6];
        SPI3_CS_ASSERT();
        for(unsigned i=0;i<6;i++) m[i]=spi3_xfer(i?0:0xd0);
        SPI3_CS_DEASSERT();
        if(m[1]!=0xc3 || m[2]!=0xd0 || m[3]!=0x51 || m[4]!=1) return false;
        wide_capable=m[5]==FM_MODE;
    }
    zero_stream=true;
    zero_range[0]=range;
    fpga_set_channel_mask(1);
    if(!fpga_apply_vdiv(1,range)||!fpga_apply_coupling(0,COUPLING_AC)) return false;
    vTaskDelay(pdMS_TO_TICKS(100));
    return true;
}
bool radio_tune(unsigned hz,unsigned generation,unsigned mode)
{
    if(hz>6250000 || (mode>2 && !(mode==FM_MODE && wide_capable))) return false;
    uint32_t err=fpga.spi3_hw_timeouts;
    uint32_t step=(((uint64_t)hz<<32)+6250000)/12500000;
    SPI3_CS_ASSERT();
    spi3_xfer(0xd1);
    for(int s=24;s>=0;s-=8) spi3_xfer(step>>s);
    spi3_xfer(generation);
    spi3_xfer(mode);
    SPI3_CS_DEASSERT();
    return err==fpga.spi3_hw_timeouts;
}
bool radio_read(radio_block *block)
{
    if(GPIOC->idt & 1u) return false;
    uint8_t h[4];
    SPI3_CS_ASSERT();
    for(unsigned i=0;i<4;i++) h[i]=spi3_xfer(i?0:0xd2);
    bool ok=h[1]==0xc3 && h[2]==0xd2 && h[3]==0xd4 &&
        spi3_receive_body((uint8_t*)block,sizeof *block);
    SPI3_CS_DEASSERT();
    return ok;
}
