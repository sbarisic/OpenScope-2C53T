# Separate Cortex-M4 guest. Reuse OpenScope's HAL paths and compile switches.
FEATURES :=
include Makefile
DOOM_SRC ?= build/engine/src
DOBJ := build/doom
ifeq ($(GPU),1)
ifeq ($(LINK),1)
DOBJ := build/doom-link
CFLAGS += -DDOOM_GPU -DDOOM_LINK -I../fpga/out/link
$(DOBJ)/gpu_bus.o: ../fpga/out/link/doom_image.h
else
DOBJ := build/doom-gpu
CFLAGS += -DDOOM_GPU -I../fpga/out/doom
$(DOBJ)/gpu_bus.o: ../fpga/out/doom/doom_image.h
endif
$(DOBJ)/gpu.o $(DOBJ)/gpu_display.o $(DOBJ)/gpu_bus.o $(DOBJ)/packed_game.o: CFLAGS += -O3
endif
ENGINE := $(DOOM_SRC)/doom
HAL_C := $(filter at32f403a_lib/% FreeRTOS/%,$(C_SOURCES))
BOARD := $(addprefix src/drivers/,button_scan.c lcd.c power.c watchdog.c flash_fs.c \
         flash_regions.c flash_regions_w25q.c fw_loader.c usb_debug.c fault.c rtt.c dfu_boot.c)
GAME := $(wildcard $(ENGINE)/source/*.c) $(DOOM_SRC)/drivers/pwm_audio.c
FILES := $(HAL_C) $(BOARD) src/at32f403a_407_clock.c src/tasks/keys.c $(wildcard src/doom/*.c) $(GAME)
OBJS := $(addprefix $(DOBJ)/,$(notdir $(FILES:.c=.o))) $(DOBJ)/startup.o
# The board updater matches the embedded build stamp after reboot.
# Refresh it when any renderer object or the layout changes.
$(DOBJ)/platform.o: $(filter-out $(DOBJ)/platform.o,$(OBJS)) ld/at32f403a_guest.ld
vpath %.c $(sort $(dir $(FILES)))
# Restoring runs G_Ticker outside TryRunTics. Its stack-local intercept
# pointers cannot survive a return, especially across a cold boot.
DFLAGS = -DNO_DEMO_LOOP=1 -DSTATIC_INTERCEPTS=1 -DGUEST_BUILD -DDOOM_GUEST -DENABLE_MUSIC=1 -Isrc/doom $(CFLAGS) \
         -I$(ENGINE)/include -I$(DOOM_SRC)/drivers -fno-strict-aliasing -MMD -MP
$(addprefix $(DOBJ)/,flash_fs.o i_audio.o r_fast_stuff.o i_video.o doom_iwad.o \
                   r_draw.o r_plane.o r_things.o r_patch.o v_video.o opl2.o mus.o): CFLAGS += -O3
$(DOBJ):
	mkdir -p $@
$(DOBJ)/%.o: %.c doom.mk | $(DOBJ)
	$(CC) $(DFLAGS) -c $< -o $@
$(DOBJ)/startup.o: $(firstword $(ASM_SOURCES)) | $(DOBJ)
	$(AS) $(ASFLAGS) -c $< -o $@
$(DOBJ)/guest-doom.elf: $(OBJS) ld/at32f403a_guest.ld
	$(CC) $(MCU) $(NANO_SPECS) -Wl,--gc-sections,-Map=$@.map -Tld/at32f403a_guest.ld \
	    $(OBJS) -Wl,--start-group -lc -lm -lnosys -Wl,--end-group -o $@
	$(SZ) $@
	$(PREFIX)nm --defined-only $@ > $@.symbols
	! grep -E ' [A-Za-z] (fpga_|meter_|can_monitor|ch1_stream|signal_gen|screenshot_|acquisition_|scope_task)' $@.symbols
$(DOBJ)/guest-doom.bin: $(DOBJ)/guest-doom.elf
	$(CP) -O binary --gap-fill 0xFF $< $@.tmp
	test "$$(wc -c < $@.tmp)" -le 495616
	python3 ../scripts/test_ramfunc_isolated.py --check-bin $@.tmp
	mv $@.tmp $@
.PHONY: doom-image
doom-image: $(DOBJ)/guest-doom.bin
-include $(OBJS:.o=.d)
