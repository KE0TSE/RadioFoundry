# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 MM ComTech
# Isolated host checks and target objects only. No firmware, flash or release rule.
ROOT := ../..
OUT := $(ROOT)/build/hd2v3-bringup
QUAD := $(ROOT)/drivers/input/quadrature
LCD := $(ROOT)/drivers/display/st7735
KEYS := $(ROOT)/drivers/input/keymatrix
BUS := panel_guard.c panel_bus.c $(ROOT)/platform/hrc7000/lcdc.c
PANEL := startup.c $(ROOT)/core/ui/fonts.c display_hd2v3.c matrix_hd2v3.c $(LCD)/st7735.c $(KEYS)/keymatrix.c
ID_SRC := rf_id.c $(ROOT)/drivers/bus/i2c_gpio/i2c_gpio.c
RF := $(ROOT)/drivers/rf
GPS := $(ROOT)/drivers/gps
RX := radio_hd2v3.c power_hd2v3.c $(RF)/at1846s/at1846s.c $(RF)/subaudio/subaudio.c
GPS_RX := $(GPS)/gps_rx/gps_rx.c $(GPS)/nmea_line/nmea_line.c
# Force PLL setup even on a locked loader clock. Actual loader rate unknown.
FLAGS := -DHRC_LOADER_CPU_HZ=72000000u -I$(ROOT)/drivers -I$(LCD) -I$(KEYS) -std=c11 -O2 -Wall -Wextra -Werror -I. -I$(ROOT)/hal -I$(ROOT)/core -I$(ROOT)/platform/hrc7000 -I$(QUAD)
INPUT := input_hd2v3.c $(QUAD)/quadrature.c
CSKY_PREFIX ?= csky-elf-
CSKY_CC ?= $(CSKY_PREFIX)gcc
CPUFLAGS := -mcpu=ck803s -mlittle-endian -mno-high-registers -msoft-float
TARGET_FLAGS := $(FLAGS) $(CPUFLAGS) -ffreestanding -fdata-sections -ffunction-sections -fstack-usage
PANEL_OBJS := $(addprefix $(OUT)/,$(notdir $(patsubst %.c,%.o,board.c $(INPUT) $(PANEL) $(BUS))))
.PHONY: test startup-check objects target-check
test:
	python3 -B tests/test_image_info.py
	python3 -B tests/test_recovery_check.py
	mkdir -p $(OUT)
	$(CC) $(FLAGS) board.c $(INPUT) tests/test_board.c -o $(OUT)/test_board
	$(OUT)/test_board
	$(CC) $(FLAGS) $(PANEL) $(INPUT) tests/test_panel.c -o $(OUT)/test_panel
	$(OUT)/test_panel
	$(CC) $(FLAGS) $(PANEL) $(INPUT) panel_bus.c tests/test_bus.c -o $(OUT)/test_bus
	$(OUT)/test_bus
	$(CC) $(FLAGS) board.c $(PANEL) $(INPUT) $(filter-out panel_guard.c,$(BUS)) handoff.c tests/test_guard.c -o $(OUT)/test_guard
	$(OUT)/test_guard
	$(CC) $(FLAGS) board.c $(PANEL) $(INPUT) panel_guard.c panel_bus.c rf_id.c weather.c $(RX) tests/test_v3.c -o $(OUT)/test_v3
	$(OUT)/test_v3
	$(CC) $(FLAGS) tests/test_rf_id.c $(ROOT)/drivers/bus/i2c_gpio/i2c_gpio.c -o $(OUT)/test_rf_id
	$(OUT)/test_rf_id
	$(CC) $(FLAGS) $(RX) tests/test_weather.c -o $(OUT)/test_weather
	$(OUT)/test_weather
	$(CC) $(FLAGS) $(RX) tests/test_receive.c -o $(OUT)/test_receive
	$(OUT)/test_receive
	$(CC) $(FLAGS) $(GPS_RX) $(GPS)/gps_rx/gps_power.c tests/test_gps.c -o $(OUT)/test_gps
	$(OUT)/test_gps
	$(CC) $(FLAGS) $(GPS_RX) $(ROOT)/core/position/nmea.c tests/gps_replay.c -o $(OUT)/gps_replay
	python3 -B tests/test_replay.py $(OUT)/gps_replay
	$(CC) $(FLAGS) $(INPUT) tests/identify.c -o $(OUT)/identify
	$(OUT)/identify 0 0 A80 0 0 880 0 0 A80 | grep 'PTB9, held low'
	rc=0; $(OUT)/identify 0 0 A80 0 0 800 0 0 A80 || rc=$$?; test $$rc = 1
	$(MAKE) --no-print-directory full-test
	rc=0; $(OUT)/identify 0 0 A80 0 0 100000000 0 0 A80 || rc=$$?; test $$rc = 2

# The full image's board files (full/) with the switches its build has, on a model of the radio.
# $(shell) doesn't get what was given on make's command line
FULL_DEFS = $(shell $(if $(CONFIG_BT_AUDIO),CONFIG_BT_AUDIO=$(CONFIG_BT_AUDIO)) $(if $(CONFIG_APRS),CONFIG_APRS=$(CONFIG_APRS)) $(if $(CONFIG_GPS),CONFIG_GPS=$(CONFIG_GPS)) $(if $(HD2_GPS_TEST),HD2_GPS_TEST=$(HD2_GPS_TEST)) $(if $(HD2_FM_BENCH),HD2_FM_BENCH=$(HD2_FM_BENCH)) $(if $(HD2_TX),HD2_TX=$(HD2_TX)) $(if $(HD2_APRS_TX),HD2_APRS_TX=$(HD2_APRS_TX)) $(if $(HD2_AIR_TX),HD2_AIR_TX=$(HD2_AIR_TX)) $(foreach o,CONFIG_HOTSPOT CONFIG_SFR HD2_OPT_ARS HD2_OPT_EMERGENCY HD2_OPT_TRUNK HD2_OPT_NET,$(if $($(o)),$(o)=$($(o)))) $(if $(HD2_APRS_AMP),HD2_APRS_AMP=$(HD2_APRS_AMP)) $(if $(HD2_DMR_WORDS),HD2_DMR_WORDS=$(HD2_DMR_WORDS)) $(MAKE) -s --no-print-directory -C $(ROOT) BOARD=hd2v3 print-vars \
	VARS="MCU_DEFS FEATURE_DEFS" | sed 's/^[A-Z_]*DEFS=//')
FULL_SRC := $(ROOT)/core/app/watchdog.c $(if $(filter y,$(CONFIG_APRS)),$(ROOT)/platform/hrc7000/fm_rx_audio.c) $(if $(filter on,$(HD2_APRS_TX)),$(ROOT)/platform/hrc7000/hrc_afsk.c $(ROOT)/core/aprs/afsk.c $(ROOT)/core/mdc/mdc1200.c $(ROOT)/core/radio/freq_sweep.c $(ROOT)/drivers/bcast/rda5807m/rda5807m.c $(ROOT)/core/aprs/hdlc.c $(ROOT)/core/aprs/ax25.c \
	$(addprefix $(ROOT)/core/dmr/,call/dmr_call.c call/dmr_lc.c fec/dmrCach.c dmrData.c dmrLrrp.c dmr_emergency.c $(if $(filter n,$(CONFIG_SFR)),,sfr.c) zoneShare.c zoneShareSvc.c dmrAirQueue.c) tests/real_data.c) $(if $(filter y,$(CONFIG_GPS)),$(ROOT)/platform/hrc7000/gps_hrc.c $(GPS)/gps_rx/gps_power.c $(GPS)/gps_rx/gps_rx.c $(GPS)/nmea_line/nmea_line.c) $(wildcard full/*.c) $(if $(filter on,$(HD2_GPS_TEST)),$(ROOT)/core/position/nmea.c $(GPS)/gps_rx/gps_rx.c $(GPS)/nmea_line/nmea_line.c) board.c weather.c rf_id.c $(INPUT) matrix_hd2v3.c radio_hd2v3.c \
	$(ROOT)/core/input/input_engine.c $(ROOT)/core/input/keyassign.c \
	$(RF)/at1846s/at1846s.c $(RF)/subaudio/subaudio.c $(LCD)/st7735.c $(KEYS)/keymatrix.c \
	$(ROOT)/drivers/modem/hrc7000/hrc7000.c $(wildcard $(ROOT)/drivers/flash/spi_nor/*.c) \
	$(addprefix $(ROOT)/,drivers/modem/hrc7000/hrc7000_dmr.c drivers/modem/hrc7000/hrc7000_cach.c platform/hrc7000/dmr_glue.c platform/hrc7000/audio_pcm.c $(if $(filter on,$(HD2_TX)),platform/hrc7000/dmr_rfburst.c) platform/hrc7000/vocoder.c \
	core/dmr/fec/dmrFec.c core/dmr/fec/dmrSoftComb.c) \
	$(ROOT)/drivers/modem/hrc7000/hrc7000_air.c $(wildcard $(addprefix $(ROOT)/core/,air/air_softmodem.c \
	air/air_framer.c dstar/dstar_frame.c dstar/dstar_engine.c radio/tones.c dmr/ambe/ambeFec.c $(foreach m,p25 nxdn ysf,$(m)/$(m)_[!c]*.c $(m)/$(m)_call.c) fec/*.c)) $(ROOT)/platform/hrc7000/flash_spi0.c $(ROOT)/platform/hrc7000/backlight.c \
	$(addprefix $(ROOT)/core/,codeplug/dmr_iddb.c storage/storage.c cps/cps_fast.c cps/cps_lz4.c)
# The codec's slot and windows, where memory.ld puts them
CODEC_AT := $(shell sed -n 's/^\(__codec_[a-z_]*\) = \(0x[0-9A-Fa-f]*\);/-Wl,--defsym=\1=\2/p' memory.ld)
.PHONY: full-test
full-test:
	mkdir -p $(OUT)
	$(CC) $(FLAGS) -DHRC7000_DMR_TXQ_DEPTH=16 -ffunction-sections -fdata-sections -Wl,--gc-sections -no-pie $(CODEC_AT) -DRFOUNDRY_BOARD_ID=\"hd2v3\" -UHRC_LOADER_CPU_HZ $(FULL_DEFS) -Itests/rtos -include tests/full_host.h $(FULL_SRC) \
		tests/test_full.c -o $(OUT)/test_full
	set -e; for slot in "" good crc tables long version; do $(OUT)/test_full $$slot; done

# Check the shared CPU entry without choosing an HD2 memory map or producing a binary.
startup-check:
	mkdir -p $(OUT)
	$(CSKY_PREFIX)as --fatal-warnings -mcpu=ck803s -mlittle-endian -mfloat-abi=soft \
		-o $(OUT)/crt0.o $(ROOT)/platform/hrc7000/crt0.S
	$(CSKY_PREFIX)ld -r -o $(OUT)/entry-check.o $(OUT)/crt0.o
	$(CSKY_PREFIX)objdump -f $(OUT)/entry-check.o | grep -F 'elf32-csky-little'
	$(CSKY_PREFIX)objdump -t $(OUT)/entry-check.o | grep -E '^0+[[:space:]]+g[[:space:]]+F[[:space:]]+[.]entry[[:space:]].*Reset_Handler$$'
	$(CSKY_PREFIX)nm -u $(OUT)/entry-check.o | grep -E 'U __stack_top$$'
	$(CSKY_PREFIX)nm -u $(OUT)/entry-check.o | grep -E 'U main$$'
	$(CSKY_PREFIX)size -A $(OUT)/entry-check.o

objects:
	mkdir -p $(OUT)
	set -e; for src in weather.c $(ID_SRC) v3.c handoff.c board.c $(INPUT) $(PANEL) $(BUS) $(RX) $(GPS_RX) $(GPS)/gps_rx/gps_power.c $(ROOT)/core/position/nmea.c; do \
		$(CSKY_CC) $(TARGET_FLAGS) -c $$src -o $(OUT)/$$(basename $$src .c).o; \
	done

# A relocatable link with explicit roots keeps unrelated drivers out of the estimate.
target-check: startup-check objects
	$(CSKY_CC) $(CPUFLAGS) -nostdlib -r -o $(OUT)/handoff-check.o $(OUT)/handoff.o -lgcc
	$(CSKY_PREFIX)nm -u $(OUT)/handoff-check.o > $(OUT)/handoff-undefined.txt
	test ! -s $(OUT)/handoff-undefined.txt || { cat $(OUT)/handoff-undefined.txt; exit 1; }
	$(CSKY_CC) $(TARGET_FLAGS) -c tests/target_workspace.c -o $(OUT)/target_workspace.o
	$(CSKY_PREFIX)ld -r --gc-sections -u hd2_guard_start -u hd2_lcd_observe -u hd2_stop -u hd2_test_workspace \
		-o $(OUT)/panel-check.o $(PANEL_OBJS) $(OUT)/target_workspace.o
	$(CSKY_PREFIX)objdump -t $(OUT)/panel-check.o | grep -E '[.]ramfunc[[:space:]].*board_rf_safe$$'
	$(CSKY_PREFIX)nm -S --radix=d $(OUT)/panel-check.o | grep -E ' B hd2_test_workspace$$'
	$(CSKY_PREFIX)nm -u $(OUT)/panel-check.o > $(OUT)/panel-undefined.txt
	test ! -s $(OUT)/panel-undefined.txt || { cat $(OUT)/panel-undefined.txt; exit 1; }
	$(CSKY_PREFIX)size $(OUT)/panel-check.o

.PHONY: layout-check
layout-check: target-check
	$(CC) $(FLAGS) handoff.c tests/test_boot_check.c -o $(OUT)/test_boot_check
	$(CSKY_CC) $(TARGET_FLAGS) -c tests/link_fixture.c -o $(OUT)/link_fixture.o
	python3 -B tests/test_layout.py $(CSKY_PREFIX) $(OUT)

# Separate from the RAM-only fixture. No entry point, linker script or binary.
HRC := $(ROOT)/platform/hrc7000
KERNEL := $(ROOT)/third_party/FreeRTOS-Kernel
V3_PLATFORM := clock gpio backlight watchdog adc time
# Shutdown mutes the RF chip, so the V3 entry needs the receive objects.
RECEIVE_OBJS := $(addprefix $(OUT)/,weather.o rf_id.o i2c_gpio.o radio_hd2v3.o at1846s.o subaudio.o)
.PHONY: v3-check
v3-check: target-check
	set -e; for unit in $(V3_PLATFORM); do \
		$(CSKY_CC) $(TARGET_FLAGS) -I$(HRC)/freertos -I$(KERNEL)/include \
			-c $(HRC)/$$unit.c -o $(OUT)/v3-$$unit.o; \
	done
	$(CSKY_CC) $(CPUFLAGS) -nostdlib -r -Wl,--gc-sections,-u,hd2_v3_start,-u,hd2_v3_battery \
		-o $(OUT)/v3-check.o $(OUT)/v3.o $(PANEL_OBJS) $(RECEIVE_OBJS) \
		$(addprefix $(OUT)/v3-,$(addsuffix .o,$(V3_PLATFORM))) -lgcc
	$(CSKY_PREFIX)nm -u $(OUT)/v3-check.o > $(OUT)/v3-undefined.txt
	! grep -Ev ' U (hrc_irq_enable|hrc_irq_register|hrc_irq_stack_check|vPortTickHandler|vTaskDelay|xQueueCreateMutex|xQueueGenericSend|xQueueSemaphoreTake|xTaskGetSchedulerState)$$' $(OUT)/v3-undefined.txt
	$(CSKY_PREFIX)size $(OUT)/v3-check.o

# Offline ROM-entry diagnostic. No conversion, upload or persistent ELF.
.PHONY: ram-check
ram-check: v3-check
	$(CSKY_CC) $(TARGET_FLAGS) -c ram_main.c -o $(OUT)/ram_main.o
	$(CSKY_CC) $(TARGET_FLAGS) -UHRC_LOADER_CPU_HZ -DHRC_LOADER_CPU_HZ=24000000u -c $(HRC)/clock.c -o $(OUT)/ram_clock.o
	@set -eu; tmp=$$(mktemp -d); trap 'rm -rf "$$tmp"' EXIT; \
	$(CSKY_CC) $(CPUFLAGS) -nostdlib -Wl,--gc-sections,-T,ram.ld -o "$$tmp/panel.elf" \
		$(OUT)/crt0.o $(OUT)/ram_main.o $(OUT)/v3.o $(PANEL_OBJS) $(OUT)/ram_clock.o $(RECEIVE_OBJS) \
		$(OUT)/v3-gpio.o $(OUT)/v3-time.o $(OUT)/v3-backlight.o $(OUT)/v3-watchdog.o -lgcc; \
	$(CSKY_PREFIX)nm "$$tmp/panel.elf" > "$$tmp/symbols"; \
	grep -q ' T i2c_gpio_write_read$$' "$$tmp/symbols"; \
	for sym in locked_write i2c_gpio_write at1846s_init at1846s_read_signal hd2_weather_stop board_rf_safe; do grep -Eq " [Tt] $$sym$$" "$$tmp/symbols"; done; \
	if grep -Ei " [Tt] (i2c_gpio_recover|.*(tx_tone|tx_tail|set_tx|pa_enable|dac_|speaker|flash_|audio_init|codec|modem|beep|mic_|vox|pcm|i2s|tone_play).*)" "$$tmp/symbols"; then exit 1; fi; \
	python3 -B tests/check_ram.py "$$tmp/panel.elf"

# The full image, built and checked: HD2_TX=on for the one with a transmitter. Not in any release or flasher list, and nothing here sends it to a radio.
FULL_IMAGE := $(ROOT)/build/hd2v3/rfoundry_hd2v3
.PHONY: image-check
image-check:
	$(MAKE) -C $(ROOT) BOARD=hd2v3 all stack-check > $(OUT)/image.log 2>&1 || { tail -n 20 $(OUT)/image.log; exit 1; }
	! grep -E 'warning:' $(OUT)/image.log
	tail -n 1 $(OUT)/image.log
	python3 -B tests/check_image.py $(CSKY_PREFIX) $(FULL_IMAGE).elf $(FULL_IMAGE).bin $(if $(filter on,$(HD2_APRS_TX)),$(if $(filter off,$(HD2_AIR_TX)),aprs,air),$(or $(HD2_TX),off)) \
		$(if $(filter on,$(HD2_APRS_TX)),$(if $(filter n,$(CONFIG_HOTSPOT)),,hotspot) $(if $(filter n,$(CONFIG_SFR)),,sfr) \
		$(foreach o,ars emergency trunk net,$(if $(filter on,$(HD2_OPT_$(shell echo $(o) | tr a-z A-Z))),$(o))))
