/* ARC3 packages contain the game and matching FPGA image. Only the
 * manager ever writes flash. There is no GPU1 SRAM installer here. */
#include "image_crc.h"
__attribute__((section(".app_pair"),used))
const rs_header running_app={.magic=RS_MAGIC,.board=0x2c53,.layout=3,.abi=RS_ABI_0,.base=RS_BASE_0};

/* Keep the common session dispatcher free of pending upload state. */
static const struct { unsigned staged; } rx={0};
static const unsigned last_update=0;
static void cancel_update(void) {}

static void arcade_reset(unsigned request) __attribute__((noreturn));
static void arcade_reset(unsigned request)
{
    power_latch_on();
    __disable_irq();
    if (request==RS_PASSED) RS3_STATE->answer=RS3_STATE->challenge;
    RS3_TOKEN[2]=image_crc((const uint8_t *)RS3_STATE,sizeof *RS3_STATE)^request;
    RS3_TOKEN[1]=~(RS3_COOKIE+request);
    RS3_TOKEN[0]=RS3_COOKIE+request;
    __DSB();
    NVIC_SystemReset();
}

static void arcade_trial(void)
{
    /* A bad FPGA image can still shift in without an error. Verify
     * known pixels via SPI3 DMA before publishing a good generation. */
    run.path=RAM_CHECK;
    run.br=4;
    run.pattern=6;  /* coordinate pattern catches shifts and repeated rows */
    run.hz=HZ;
    bool ok=!fault && begin_bus();
    if (ok) {
        extern bool gpu_v2_probe(void);
        ok=gpu_v2_probe() && draw(76800);
        release_bus();
    }
    unsigned start=xTaskGetTickCount();
    while (ok && key_scans<=30 && xTaskGetTickCount()-start<pdMS_TO_TICKS(500))
        vTaskDelay(1);
    arcade_reset(ok && !run.error && key_scans>30 ? RS_PASSED : RS_NORMAL);
}

static void update_command(const char *s)
{
    if (!strcmp(s,"info")) {
        const volatile rs_header *h=(const volatile void *)(RS_BASE_0+512);
        unsigned size=h->size;
        if (size<8192 || size>RS_SIZE_0) { answer("ERR\n"); return; }
        snprintf(reply,sizeof reply,"ARC3 %u %08x %u\n",size,
                 image_crc((const uint8_t *)RS_BASE_0,size),RS_SIZE_0);
        answer(reply);
        return;
    }
    if (!strcmp(s,"service") && usb_debug_connected() && !mask && !synthetic &&
        !battery_is_critical() && battery_read_mv()>=3500 &&
        !((DMA1_CHANNEL1->ctrl|DMA1_CHANNEL2->ctrl|DMA2_CHANNEL1->ctrl)&1)) {
        if (!usb_debug_raw_write((const uint8_t *)"SERVICE\n",8) ||
            !usb_debug_raw_drain()) return;
        vTaskDelay(pdMS_TO_TICKS(100));
        if (usb_debug_connected()) arcade_reset(RS_SERVICE);
        return;
    }
    answer("ERR\n");
}
