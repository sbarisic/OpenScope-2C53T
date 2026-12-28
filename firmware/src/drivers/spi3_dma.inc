/* AT32F403A peripheral library, dma.h flexible request IDs 0x0d/0x0e.
 * DMA2 also services the DAC. Reserve DMA1 channels 1/2 exclusively and
 * save the controller-wide request mux. SPI3 is already mode 3, 8 bit,
 * software CS PB6. In the 31 transaction only the first TX byte matters.
 * Use a constant TX address; RX completion is the ownership boundary.
 * EXINT0 and DMA both run at priority 6 so they cannot nest each other. */
#define RX DMA1_CHANNEL1
#define TX DMA1_CHANNEL2
static uint8_t opcode=0x31;

static bool reserve(void)
{
    crm_periph_clock_enable(CRM_DMA1_PERIPH_CLOCK,TRUE);
    if ((DMA1_CHANNEL1->ctrl|DMA1_CHANNEL2->ctrl|DMA1_CHANNEL3->ctrl|
         DMA1_CHANNEL4->ctrl|DMA1_CHANNEL5->ctrl|DMA1_CHANNEL6->ctrl|
         DMA1_CHANNEL7->ctrl)&1u) return false;
    src0=DMA1->src_sel0;
    src1=DMA1->src_sel1;
    DMA1->src_sel0_bit.ch1_src=DMA_FLEXIBLE_SPI3_RX;
    DMA1->src_sel0_bit.ch2_src=DMA_FLEXIBLE_SPI3_TX;
    DMA1->src_sel1_bit.dma_flex_en=1;
    RX->paddr=TX->paddr=(uintptr_t)&SPI3->dt;
    TX->maddr=(uintptr_t)&opcode;
    DMA1->clr=0xff;
    NVIC_ClearPendingIRQ(DMA1_Channel1_IRQn);
    nvic_irq_enable(DMA1_Channel1_IRQn,6,0);
    acquired=true;
    wr=rd=transfer=failed=0;
    return true;
}

static bool finish_bus(void)
{
    SPI3->ctrl2 &= ~3u;
    RX->ctrl=TX->ctrl=0;
    unsigned wait=2048;
    while ((SPI3->sts & SPI_I2S_BF_FLAG) && --wait) {}
    GPIOB->scr=1u<<6;
    DMA1->clr=0xff;
    return wait!=0;
}

static void restore_bus(void)
{
    NVIC_DisableIRQ(DMA1_Channel1_IRQn);
    finish_bus();
    transfer=0;
    NVIC_ClearPendingIRQ(DMA1_Channel1_IRQn);
    DMA1->src_sel0=src0;
    DMA1->src_sel1=src1;
    acquired=false;
}

/* The acquisition task is the sole SPI3 master. CAN owns both channels
 * for its whole run. For CH1 and scope the task has already clocked the
 * complete command preamble and holds PB6 low. During the body, DMA1
 * reads SPI3 into the unpublished buffer and transmits a constant dummy.
 * An EXINT0 notification can arrive before RX. Only RX completion or
 * the deadline releases ownership, never the wakeup by itself. */
static volatile bool body_active;
bool spi3_receive_body(volatile uint8_t *dst, unsigned count)
{
    static uint8_t dummy=0xff;
    taskENTER_CRITICAL();
    if (acquired || !reserve()) {
        taskEXIT_CRITICAL();
        return false;
    }
    reader=xTaskGetCurrentTaskHandle();
    body_active=true;
    transfer=1;
    RX->maddr=(uintptr_t)dst;
    TX->maddr=(uintptr_t)&dummy;
    RX->dtcnt=TX->dtcnt=count;
    __DMB();
    RX->ctrl=(3u<<12)|(1u<<7)|(1u<<3)|(1u<<1)|1u;
    TX->ctrl=(2u<<12)|(1u<<4)|1u;
    SPI3->ctrl2 |= 3u;
    taskEXIT_CRITICAL();
    TickType_t start=xTaskGetTickCount();
    while (transfer && xTaskGetTickCount()-start<2)
        (void)ulTaskNotifyTake(pdTRUE,1);
    taskENTER_CRITICAL();
    bool ok=!transfer && !failed;
    restore_bus();
    body_active=false;
    transfer=0;
    taskEXIT_CRITICAL();
    return ok;
}
