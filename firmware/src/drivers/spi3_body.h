#pragma once
#include "at32f403a_407_dma.h"

/* SPI3 in mode 3, PB6 already asserted by the caller. DMA1 mux is
 * controller-wide. Never borrow active channels or touch DMA2 (LCD/DAC).
 * RX completion, not a PC0 interrupt, releases the destination buffer. */
static bool spi3_receive_body(volatile uint8_t *dst, unsigned count)
{
    static uint8_t dummy=0xff;
    dma_channel_type *rx=DMA1_CHANNEL1, *tx=DMA1_CHANNEL2;
    crm_periph_clock_enable(CRM_DMA1_PERIPH_CLOCK,TRUE);
    if (!count || count>1024 || ((rx->ctrl | tx->ctrl | DMA1_CHANNEL3->ctrl |
         DMA1_CHANNEL4->ctrl | DMA1_CHANNEL5->ctrl | DMA1_CHANNEL6->ctrl |
         DMA1_CHANNEL7->ctrl)&1u)) return false;
    uint32_t src0=DMA1->src_sel0, src1=DMA1->src_sel1;
    DMA1->src_sel0_bit.ch1_src=DMA_FLEXIBLE_SPI3_RX;
    DMA1->src_sel0_bit.ch2_src=DMA_FLEXIBLE_SPI3_TX;
    DMA1->src_sel1_bit.dma_flex_en=1;
    DMA1->clr=0xff;
    rx->paddr=tx->paddr=(uintptr_t)&SPI3->dt;
    rx->maddr=(uintptr_t)dst;
    tx->maddr=(uintptr_t)&dummy;
    rx->dtcnt=tx->dtcnt=count;
    __DMB();
    rx->ctrl=(3u<<12)|(1u<<7)|1u;
    tx->ctrl=(2u<<12)|(1u<<4)|1u;
    SPI3->ctrl2 |= 3u;
    unsigned wait=120000;
    while (rx->dtcnt && --wait) {}
    SPI3->ctrl2 &= ~3u;
    rx->ctrl=tx->ctrl=0;
    while (wait && (SPI3->sts & SPI_I2S_BF_FLAG)) --wait;
    bool ok=wait && !(DMA1->sts & 0x88u);
    DMA1->clr=0xff;
    DMA1->src_sel0=src0;
    DMA1->src_sel1=src1;
    __DMB();
    return ok;
}
