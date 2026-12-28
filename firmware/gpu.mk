FEATURES :=
include Makefile
DOBJ := build/gpu
FPGA_OUT := ../fpga/out/gpu
INDEX_TEST ?= $(if $(filter 1,$(CLOCK_TEST)),0,1)
ifeq ($(INDEX_TEST),1)
ifneq ($(CLOCK_TEST),1)
DOBJ := build/gpu-index
FPGA_OUT := ../fpga/out/gpu-index
$(DOBJ)/platform.o $(DOBJ)/bus.o: EXTRA_INDEX := -DGPU_INDEX_TEST
else
$(error Choose either INDEX_TEST or CLOCK_TEST)
endif
endif
ifeq ($(CLOCK_TEST),1)
DOBJ := build/gpu-clock-test
$(DOBJ)/platform.o: EXTRA_CLOCK := -DGPU_CLOCK_PROBE
endif
ifneq (,$(filter arcade,$(MAKECMDGOALS)))
override MANAGED := 1
endif
ifeq ($(MANAGED),1)
ifneq ($(DOBJ),build/gpu-index)
$(error Arcade requires the production indexed FPGA)
endif
DOBJ := build/arcade
$(DOBJ)/platform.o $(DOBJ)/bus.o: EXTRA_INDEX := -DGPU_INDEX_TEST
$(DOBJ)/power.o: EXTRA_INDEX := -DRESIDENT -DRS3
DFLAGS_MANAGED := -DGPU_MANAGED -DRS3_ARCADE
endif
HAL_C := $(filter at32f403a_lib/% FreeRTOS/%,$(C_SOURCES))
BOARD := $(addprefix src/drivers/,buzzer_pwm.c button_scan.c lcd.c power.c watchdog.c battery.c boot_asset.c usb_debug.c fault.c rtt.c dfu_boot.c)
FILES := $(HAL_C) $(BOARD) src/at32f403a_407_clock.c src/tasks/keys.c $(wildcard src/gpu/*.c)
ifeq ($(MANAGED),1)
FILES := $(filter-out src/gpu/voxel.c,$(FILES))
endif
OBJS := $(addprefix $(DOBJ)/,$(notdir $(FILES:.c=.o))) $(DOBJ)/startup.o
vpath %.c $(sort $(dir $(FILES)))
# Keep the renderer, DMA path, interrupt handlers and timer loops fast.
# Use compact code for menus and the enlarged 3D race scene in every profile.
OPT := -O2
$(addprefix $(DOBJ)/,platform.o battery.o fault.o lcd.o race.o): OPT := -Os
# Keep the managed race code compact enough for the zero-wait window.
# hero_row has its own loop optimization in hero.inc.
ifeq ($(MANAGED),1)
$(DOBJ)/race.o: OPT := -O2
endif
DFLAGS = $(CFLAGS) $(DFLAGS_MANAGED) $(OPT) $(EXTRA_CLOCK) $(EXTRA_INDEX) -DGUEST_BUILD -DGPU_GUEST -I$(DOBJ) -I$(FPGA_OUT) -MMD -MP
$(DOBJ)/race.o: $(DOBJ)/gpu_road_art.inc
$(DOBJ)/gpu_road_art.inc: ../scripts/gpu_art.py ../scripts/gpu_routes.py ../assets/racer/chevron.mesh | $(DOBJ)
	python3 ../scripts/gpu_art.py --out $@
$(DOBJ)/lcd.o: $(DOBJ)/gpu_font_data.h
$(DOBJ)/gpu_font_data.h: src/fonts/can_font.h ../scripts/gpu_font.py | $(DOBJ)
	python3 ../scripts/gpu_font.py $< $@
$(DOBJ)/bus.o: $(FPGA_OUT)/gpu_image.h
$(DOBJ):
	mkdir -p $@
$(DOBJ)/%.o: %.c gpu.mk | $(DOBJ)
	$(CC) $(DFLAGS) -c $< -o $@
$(DOBJ)/startup.o: $(firstword $(ASM_SOURCES)) | $(DOBJ)
	$(AS) $(ASFLAGS) -c $< -o $@
ifeq ($(MANAGED),1)
.PHONY: arcade
arcade: $(DOBJ)/arcade.arc3
	$(MAKE) guest-instrument RESIDENT=1 DISPLAY_PIPELINE=1 CAN_LISTEN=1 RS3=manager ARCADE_MANAGER=1
	python3 ../scripts/gpu_arcade.py bootstrap

$(DOBJ)/arcade.elf: $(OBJS) ld/at32f403a_guest.ld ld/rs3_scope.ld
	$(CC) $(MCU) $(NANO_SPECS) -Wl,--gc-sections,-Map=$@.map -Tld/rs3_scope.ld -Tld/at32f403a_guest.ld \
	    $(OBJS) -Wl,--start-group -lc -lm -lnosys -Wl,--end-group -o $@
	$(SZ) $@
	$(PREFIX)nm --defined-only $@ > $@.symbols
	! grep -E ' [A-Za-z] (gpu_install|update_buffer|gpu_program|fw_loader_apply|flash_fs_)' $@.symbols
$(DOBJ)/arcade.arc3: $(DOBJ)/arcade.elf ../scripts/gpu_arcade.py
	$(CP) -O binary --gap-fill 0xFF $< $@.raw
	python3 ../scripts/gpu_arcade.py pack $@.raw $@
else
$(DOBJ)/guest-gpu.elf: $(OBJS) ld/at32f403a_guest.ld
	$(CC) $(MCU) $(NANO_SPECS) -Wl,--gc-sections,-Map=$@.map -Wl,--defsym=_resident_size=495616 -Tld/at32f403a_guest.ld \
	    $(OBJS) -Wl,--start-group -lc -lm -lnosys -Wl,--end-group -o $@
	$(SZ) $@
	$(PREFIX)nm --defined-only $@ > $@.symbols
	! grep -E ' [A-Za-z] (flash_fs_|meter_|can_monitor|ch1_stream|signal_gen|screenshot_|acquisition_|scope_task)' $@.symbols
$(DOBJ)/guest-gpu.bin: $(DOBJ)/guest-gpu.elf ../scripts/check_gpu.py
	$(CP) -O binary --gap-fill 0xFF $< $@.tmp
	test "$$(wc -c < $@.tmp)" -le 122880
	$(PREFIX)objdump -d -j .data $< > $<.ram
	python3 ../scripts/check_gpu.py $@.tmp $<.symbols $<.ram
	mv $@.tmp $@
.PHONY: gpu-image
gpu-image: $(DOBJ)/guest-gpu.bin
endif
-include $(OBJS:.o=.d)

# Host-only test harness. No target in gpu-image depends on it.
.PHONY: gpu-cdc-test
gpu-cdc-test: $(DOBJ)/guest-gpu.elf $(DOBJ)/guest-gpu.bin
	$(CC) $(CFLAGS) -Os -DGUEST_BUILD -DGPU_GUEST -nostdlib -Wl,--just-symbols=$<,-Ttext=0x08100000,-e,cdc_fixture \
	    tests/gpu_cdc.c -o $(DOBJ)/cdc.elf
	$(CP) -O binary -j .text -j .rodata $(DOBJ)/cdc.elf $(DOBJ)/cdc.shim
	$(PREFIX)nm --defined-only $(DOBJ)/cdc.elf | grep ' T cdc_fixture$$' > $(DOBJ)/cdc.entry
	cd $(DOBJ) && sha256sum guest-gpu.bin guest-gpu.elf.symbols cdc.entry cdc.shim > cdc.sha256
