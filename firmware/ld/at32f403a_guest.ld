/*
 * Linker script for OpenScope 2C53T guest firmware under the factory IAP
 *
 * Flash layout:
 *   0x08000000 - 0x08006FFF  Factory IAP, calibration and update flag
 *   0x08007000 - 0x080FF7FF  Guest application (CDC installer caps at 0x080C0000)
 *   0x080FF800 - 0x080FFFFF  Startup on Boot (2 KiB)
 *
 * RAM: 224KB with EOPB0=0xFE
 * Note: 0x20037FF0 is reserved for bootloader magic word
 */

ENTRY(Reset_Handler)

PROVIDE(_estack = 0x20037FE0);    /* leave top 32 bytes for DFU magic at 0x20037FE0 */

_Min_Heap_Size = 0x200;
_Min_Stack_Size = 0x400;

MEMORY
{
  FLASH (rx)      : ORIGIN = DEFINED(_resident_base) ? _resident_base : 0x08007000, LENGTH = DEFINED(_resident_size) ? _resident_size : 994K
  RAM (xrw)       : ORIGIN = 0x20000000, LENGTH = 224K
  /* SPIM is UNREACHABLE on 2C53T hardware — do not place anything here.
   * 0x08400000 is the AT32 XIP window for an external SPI NOR chip, but the
   * SPIM peripheral has only two fixed pin maps and both collide with pins
   * this board has already spent — including PA11/PA12, which are USB D-/D+.
   * Our W25Q128 is on SPI2 (PB12/13/14/15) and is read by streaming, not by
   * memory mapping. This region is inherited Artery boilerplate; .spim is
   * 0 bytes and must stay that way. See docs/roadmap.md. */
  SPIM (rx)       : ORIGIN = 0x08400000, LENGTH = 16384K
}

SECTIONS
{
  .isr_vector :
  {
    . = ALIGN(4);
    KEEP(*(.isr_vector))
    . = ALIGN(4);
  } >FLASH

  /* Empty in normal builds. Paired guests advertise their role at +512. */
  .app_pair (DEFINED(running_app) ? ORIGIN(FLASH) + 512 : .) :
  {
    KEEP(*(.app_pair))
  } >FLASH

  /* Zero-wait window (EXP-95, 2026-12-16). The AT32F403A at EOPB0=0xFE serves
   * flash below 0x08020000 with no wait states; above it a data read costs
   * 100-150 cycles a word against <=5 below (`ui flashbench`). The app starts at
   * 0x08007000, so ~100 KB of it is fast, and .text fills that in link order:
   * whatever links late runs slow. .fast goes first and pins code the display
   * and acquisition paths run constantly:
   *   font.o  the glyph renderer (it linked at 0x0803072C)
   *   fpga.o  the acquisition task, already inside the window; pinned so
   *           what goes ahead of it cannot push it out
   *   lcd.o, button_scan.o (the 500 Hz TMR3 ISR), scope_ui.o, scope_strip.o,
   *   main.o (the display task's loop, scope_render)
   *   fft.o and the CMSIS-DSP transform objects it runs per frame (EXP-98).
   *           Their twiddle and bit-reversal tables (~40 KB at FFT_SIZE
   *           4096) stay in slow flash: too big for the window
   *           per-pixel and per-frame paths. They were already inside the
   *           window by link order; pinned here so growth elsewhere cannot
   *           push them out (the "layout lottery", EXP-95)
   *   .text.fast*  code that asks for it by section name (`ui flashbench`'s
   *           timed loop, which must not fetch from slow flash)
   * scripts/test_firmware_build.py names the hot functions and fails the gate
   * if any links at or above 0x08020000; the ASSERT below fails the link if
   * .fast itself outgrows the window.
   * Keep it small: everything here evicts the same amount from the end of
   * the window. Moving the 20.6 KB of glyph tables in (EXP-95 variant A)
   * pushed out the TMR3 ISR and the input handler and made every view
   * slower. */
  .fast :
  {
    . = ALIGN(4);
    *radio_app.o(.text .text.*)
    *receiver.o(.text .text.*)
    *als162.o(.text .text.*)
    *font.o(.text .text.*)
    *fpga.o(.text .text.*)
    /* Every 512 source samples need 8-9 CDC IN completions. Keep the
     * complete ISR-to-PMA refill path in the zero-wait window. Leave
     * the shell, control requests and descriptors in ordinary .text. */
    *stream.o(.text .text.*)
    *can_listen.o(.text .text.*)
    *usb_debug.o(.text.USBFS_L_CAN1_RX0_IRQHandler .text.usb_debug_connected .text.stream_usb_*)
    *usbd_int.o(.text.usbd_irq_handler .text.usbd_ept*_handler)
    *usbd_core.o(.text.usbd_core_in_handler .text.usbd_ept_send)
    *cdc_class.o(.text.class_in_handler .text.usb_vcp_send_data)
    *at32f403a_407_usb.o(.text.usb_write_packet)
    /* The reader blocks on RX completion once per bank. */
    *tasks.o(.text.xTaskGetTickCount* .text.xTaskGetCurrentTaskHandle .text.vTaskSwitchContext
             .text.ulTaskGenericNotifyTake .text.vTaskGenericNotifyGiveFromISR
             .text.prvAddCurrentTaskToDelayedList .text.prvResetNextTaskUnblockTime)
    *list.o(.text.uxListRemove .text.vListInsertEnd)
    *port.o(.text.PendSV_Handler .text.vPortEnterCritical .text.vPortExitCritical)
    *lcd.o(.text .text.*)
    *button_scan.o(.text .text.*)
    *scope_ui.o(.text .text.*)
    *scope_strip.o(.text .text.*)
    /* Full-record reductions and the background spectral estimator were
     * above 0x08020000 in the streaming guest. Keep the existing ASSERT. */
    *scope_measure.o(.text .text.*)
    *scope_freq.o(.text .text.*)
    *main.o(.text .text.*)
    *fft.o(.text .text.*)
    *arm_rfft_fast_f32.o(.text .text.*)
    *arm_cfft_f32.o(.text .text.*)
    *arm_cfft_radix8_f32.o(.text .text.*)
    *arm_cmplx_mag_f32.o(.text .text.*)
    *arm_scale_f32.o(.text .text.*)
    /* A 4096-sample CAN bank arrives every 327.68 us. The DMA driver
     * alone cannot keep up if the per-edge decoder runs in slow flash. */
    *can_rx.o(.text .text.* .rodata .rodata.*)
    *can_monitor.o(.text.cm_store .text.cm_match)
    /* ARC3 only. Keep the row encoder, car, mixer and SPI pipeline
     * together below 0x08020000. The large textures stay in .rodata.
     * Moving the encoder past this boundary caused audio starvation. */
    *arcade/raster.o(.text.wire_crc .text.compact* .text.span .text.polygon*
                     .text.triangle .text.rect .text.encode_line .text.bar
                     .text.tint .text.viewport .text.scene_begin .text.glyph .rodata*)
    *arcade/bus.o(.text.* .rodata.t.*)
    *arcade/engine.o(.text.*)
    *arcade/*.o(.text.TMR6_GLOBAL_IRQHandler .text.SysTick_Handler
                .text.xTaskIncrementTick* .text.advance_to*)
    *arcade/race.o(.text.* .rodata .rodata.*.[0-9]* .rodata.stages
                   .rodata.garage .rodata.friction .rodata.ratio
                   .rodata.hud_font_index .rodata.hud_font_micro
                   .rodata.hud_font_small .rodata.hud_font_large .rodata.hud_font_step_*)
    *arcade/city.o(.text.city_column .text.city_background* .text.foreground* .text.city_pair .text.pavement .text.part .text.actor)
    *(.text.fast .text.fast.*)
    . = ALIGN(4);
    _efast = .;
  } >FLASH
  ASSERT(DEFINED(_radio) || _efast <= 0x08020000, "the .fast section must end inside the zero-wait window")

  .text :
  {
    . = ALIGN(4);
    *(.text)
    *(.text*)
    *(.glue_7)
    *(.glue_7t)
    *(.eh_frame)
    KEEP (*(.init))
    KEEP (*(.fini))
    . = ALIGN(4);
    _etext = .;
  } >FLASH

  .rodata :
  {
    . = ALIGN(4);
    *(.rodata)
    *(.rodata*)
    . = ALIGN(4);
  } >FLASH

  .ARM.extab   : { *(.ARM.extab* .gnu.linkonce.armextab.*) } >FLASH
  .ARM : {
    __exidx_start = .;
    *(.ARM.exidx*)
    __exidx_end = .;
  } >FLASH

  .preinit_array :
  {
    PROVIDE_HIDDEN (__preinit_array_start = .);
    KEEP (*(.preinit_array*))
    PROVIDE_HIDDEN (__preinit_array_end = .);
  } >FLASH
  .init_array :
  {
    PROVIDE_HIDDEN (__init_array_start = .);
    KEEP (*(SORT(.init_array.*)))
    KEEP (*(.init_array*))
    PROVIDE_HIDDEN (__init_array_end = .);
  } >FLASH
  .fini_array :
  {
    PROVIDE_HIDDEN (__fini_array_start = .);
    KEEP (*(SORT(.fini_array.*)))
    KEEP (*(.fini_array*))
    PROVIDE_HIDDEN (__fini_array_end = .);
  } >FLASH

  _sidata = LOADADDR(.data);

  .data :
  {
    . = ALIGN(4);
    _sdata = .;
    *(.data)
    *(.data*)
    . = ALIGN(4);
    *(.sdr_hot)
    . = ALIGN(4);
    _edata = .;
  } >RAM AT> FLASH

  _spim_init_base = LOADADDR(.spim);
  _spim_init_length = SIZEOF(.spim);

  .spim :
  {
    . = ALIGN(4);
    _spim_start = .;
    *(.spim)
    *(.spim*)
    . = ALIGN(4);
    _spim_end = .;
  } >SPIM

  . = ALIGN(4);
  .bss :
  {
    _sbss = .;
    __bss_start__ = _sbss;
    *(.bss)
    *(.bss*)
    *(COMMON)
    . = ALIGN(4);
    _ebss = .;
    __bss_end__ = _ebss;
  } >RAM

  /* Preserved across reset — not zeroed by startup code */
  .noinit (NOLOAD) :
  {
    . = ALIGN(4);
    *(.noinit)
    . = ALIGN(4);
  } >RAM

  ._user_heap_stack :
  {
    . = ALIGN(8);
    PROVIDE ( end = . );
    PROVIDE ( _end = . );
    . = . + _Min_Heap_Size;
    . = . + _Min_Stack_Size;
    . = ALIGN(8);
  } >RAM

  ASSERT(. <= _estack, "stack collides with handoff")
  /DISCARD/ :
  {
    libc.a ( * )
    libm.a ( * )
    libgcc.a ( * )
  }

  .ARM.attributes 0 : { *(.ARM.attributes) }
}
