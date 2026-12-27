# The OpenScope web simulator. See README.md.
#   make         the browser version, into build/site/ (needs Emscripten)
#   make native  the same code as a PC program that writes screenshots
#   make test    native, then check every demo screen
#   make serve   build and serve on http://localhost:8253
FW    = ../../firmware
SRC   = $(FW)/src
B     = build

# Everything that draws, measures or handles keys is the firmware's own file.
# Hardware drivers are replaced by sim_hw.c; list a new UI source here if the
# link says it is missing.
FW_C  = $(filter-out %/charge_screen.c,$(wildcard $(SRC)/ui/*.c)) \
        $(filter-out %/font.c,$(wildcard $(SRC)/fonts/*.c)) $(wildcard $(SRC)/dsp/*.c) $(wildcard $(SRC)/tasks/*.c) \
        $(SRC)/util/auto_off.c \
        $(addprefix $(SRC)/drivers/,audio_service.c buzzer_pwm.c meter_data.c meter_auto.c meter_autoselect.c fpga_meter_plan.c)
SIM_C = sim_main.c sim_rtos.c sim_lcd.c sim_text.c sim_hw.c

# The release image's flags (guest-coldtrace in firmware/Makefile), plus
# FPGA_METER_SUBMODES so every meter function can be looked at.
DEFS  = -DFEATURE_FFT -DGUEST_BUILD -DFPGA_WARM_HANDOFF_TEST=1 -DFPGA_USART_SILENT_SCOPE=1 \
        -DFPGA_CONFIG_B=1 -DFPGA_CONFIG_B_ARM=1 -DFPGA_METER_SUBMODES=1
INC   = -Ishim -I. -I$(B) -I$(FW)/include -I$(SRC) \
        $(addprefix -I$(SRC)/,ui drivers dsp tasks util decode modules fonts)
CF    = -std=gnu11 -O2 -Wall -Wno-unused -include sim_text.h $(DEFS) $(INC)
LIBS  = -lm
ifeq ($(shell uname -s),Linux)
# The native UI harness does not link the board-only generator drivers.
CF += -ffunction-sections -fdata-sections
LIBS += -Wl,--gc-sections
endif

WEB_O    = $(addprefix $(B)/web/,$(notdir $(FW_C:.c=.o) $(SIM_C:.c=.o)))
NATIVE_O = $(addprefix $(B)/native/,$(notdir $(FW_C:.c=.o) $(SIM_C:.c=.o) shots.o))
vpath %.c $(sort $(dir $(FW_C)))

LANGS = $(wildcard ../../translations/*.json)
all: $(addprefix $(B)/site/,sim.js index.html lang.js screens.json texts.json version.txt) \
     $(LANGS:../../translations/%=$(B)/site/lang/%)

$(B)/main_ui.c: $(SRC)/main.c Makefile | $(B)/web $(B)/native
	@grep -q '^int main(void)[[:space:]]*$$' $< || { echo "main() not found in $<"; exit 1; }
	sed '/^int main(void)[[:space:]]*$$/,$$d' $< > $@

$(B)/native/utah_teapot.o $(B)/web/utah_teapot.o: $(B)/teapot_packed.h
$(B)/teapot_packed.h: $(SRC)/ui/teapot_mesh.inc ../../scripts/pack_teapot.py | $(B)/native
	python3 ../../scripts/pack_teapot.py $< $@

$(B)/web/%.o: %.c $(B)/main_ui.c Makefile
	emcc -c $(CF) -MMD $< -o $@
$(B)/native/buzzer_pwm.o $(B)/web/buzzer_pwm.o: CF += -DEMULATOR_BUILD

$(B)/native/%.o: %.c $(B)/main_ui.c Makefile
	$(CC) -c $(CF) -g -MMD $< -o $@

$(B)/site/sim.js: $(WEB_O) | $(B)/site
	emcc -O2 $(WEB_O) $(LIBS) -o $@ -sASYNCIFY -sMODULARIZE -sEXPORT_ES6 -sENVIRONMENT=web,worker,node \
	  -sALLOW_MEMORY_GROWTH -sSTACK_SIZE=262144 -sEXPORTED_RUNTIME_METHODS=HEAPU8
$(B)/site/%: % | $(B)/site
	cp $< $@
$(B)/site/lang/%: ../../translations/% | $(B)/site
	cp $< $@
$(B)/site/texts.json: $(B)/shots find_texts.py | $(B)/site
	python3 find_texts.py $@
$(B)/site/version.txt: FORCE | $(B)/site
	git describe --always --dirty --exclude='*' > $@
FORCE:

native: $(B)/shots
$(B)/shots: $(NATIVE_O)
	$(CC) $(NATIVE_O) $(LIBS) -o $@

$(B)/routing: $(filter-out $(B)/native/shots.o,$(NATIVE_O)) $(B)/native/test_routing.o
	$(CC) $^ $(LIBS) -o $@

$(B)/meter_refresh: $(filter-out $(B)/native/shots.o,$(NATIVE_O)) $(B)/native/test_meter_refresh.o
	$(CC) $^ $(LIBS) -o $@

$(B)/continuity_fast: $(B)/native/test_continuity_fast.o
	$(CC) $^ $(LIBS) -o $@

$(B)/meter_picker: $(filter-out $(B)/native/shots.o,$(NATIVE_O)) $(B)/native/test_meter_picker.o
	$(CC) $^ $(LIBS) -o $@

$(B)/instrument_menu: $(filter-out $(B)/native/shots.o,$(NATIVE_O)) $(B)/native/test_instrument_menu.o
	$(CC) $^ $(LIBS) -o $@

# Only these units need the optional destinations for the input test.
TOOL_PARTS = instrument_menu input_handler scope_strip scope_softkey status_bar
TOOL_O = $(addprefix $(B)/native/tool_,$(addsuffix .o,$(TOOL_PARTS) test_tool_picker))
$(B)/native/tool_%.o: %.c $(B)/main_ui.c Makefile
	$(CC) -c $(CF) -g -MMD -DCH1_STREAM -DCAN_LISTEN $< -o $@

$(B)/tool_picker: $(filter-out $(B)/native/shots.o $(addprefix $(B)/native/,$(addsuffix .o,$(TOOL_PARTS))),$(NATIVE_O)) $(TOOL_O)
	$(CC) $^ $(LIBS) -o $@

# Exercise just the production time-view renderer against the simulated
# panel. Hardware acquisition and DMA remain emulated by the harness.
$(B)/native/scope_pipeline.o: $(SRC)/ui/scope_ui.c $(B)/main_ui.c Makefile
	$(CC) -c $(CF) -g -MMD -DDISPLAY_PIPELINE '-D__DMB()=((void)0)' $< -o $@

$(B)/native/strip_pipeline.o: $(SRC)/ui/scope_strip.c $(B)/main_ui.c Makefile
	$(CC) -c $(CF) -g -MMD -DDISPLAY_PIPELINE $< -o $@

$(B)/native/test_trace_present.o: test_trace_present.c $(B)/main_ui.c Makefile
	$(CC) -c $(CF) -g -MMD -DDISPLAY_PIPELINE $< -o $@

$(B)/trace_present: $(filter-out $(B)/native/shots.o $(B)/native/scope_ui.o $(B)/native/scope_strip.o,$(NATIVE_O)) $(B)/native/strip_pipeline.o $(B)/native/scope_pipeline.o $(B)/native/test_trace_present.o
	$(CC) $^ $(LIBS) -Wl,--wrap=fpga_acq_frame_generation,--wrap=xTaskGetTickCount,--wrap=fft_process -o $@

$(B)/keys_ui: $(filter-out $(B)/native/shots.o,$(NATIVE_O)) $(B)/native/test_keys_ui.o
	$(CC) $^ $(LIBS) -o $@

$(B)/audio: $(B)/native/test_audio.o $(B)/native/audio_service.o
	$(CC) $^ $(LIBS) -o $@

test: $(B)/audio $(B)/keys_ui $(B)/trace_present native $(B)/routing $(B)/meter_refresh $(B)/continuity_fast $(B)/meter_picker $(B)/instrument_menu $(B)/tool_picker
	$(B)/audio
	$(B)/tool_picker
	$(B)/instrument_menu
	$(B)/keys_ui
	$(B)/meter_picker
	$(B)/continuity_fast
	$(B)/routing
	$(B)/meter_refresh
	$(B)/trace_present
	python3 test_sim.py
	@if [ -f $(B)/site/sim.js ]; then node check_translations.mjs; \
	else echo "translations NOT CHECKED: no browser build"; fi
serve: all
	python3 -m http.server -b 127.0.0.1 -d $(B)/site 8253

$(B)/web $(B)/native $(B)/site:
	mkdir -p $@ $(B)/site/lang
clean:
	rm -rf $(B)
.PHONY: all native test serve clean FORCE
-include $(WEB_O:.o=.d) $(NATIVE_O:.o=.d)
