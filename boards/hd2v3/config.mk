# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 MM ComTech
# HD2 V3 feature defaults: FM and DMR receive, the menus, stored settings and channels, and the CPS on the programming
# cable. No transmitter (radio_full.c and HRC_DMR_RX_ONLY refuse every transmission) and no voice codec in this build: DMR
# calls show on the screen and stay silent until the owner's own codec is merged into its slot (memory.ld)
CONFIG_DMR ?= y
# DMR features that need a transmitter
CONFIG_HOTSPOT ?= n
CONFIG_SFR ?= n
CONFIG_DMR_ARS ?= n
CONFIG_DMR_LRRP ?= n
CONFIG_DMR_TRUNK_TX ?= n
CONFIG_ZONE_SHARE ?= n
# The IP gateway, and the network services over it
CONFIG_NET_PPP ?= n
# The transmitter: off refuses everything. carrier, for the bench with a dummy load and the owner's word, sends an
# unmodulated 0.5 W carrier for 2 s at most (full/tx_full.c, spec 7.16). fm sends FM voice at 0.5 W the same way, 30 s.
# dmr adds DMR voice calls to that
HD2_TX ?= off
$(if $(filter off carrier fm dmr,$(HD2_TX)),,$(error HD2_TX is off, carrier, fm or dmr, not $(HD2_TX)))
# HD2_TX_CARRIER: the key-up with its guards. HD2_TX_FM: with the microphone and sub-audio on it
MCU_DEFS += -DHD2_TX_CARRIER=$(if $(filter carrier fm dmr,$(HD2_TX)),1,0) -DHD2_TX_FM=$(if $(filter fm dmr,$(HD2_TX)),1,0)
MCU_DEFS += -DHD2_TX_DMR=$(if $(filter dmr,$(HD2_TX)),1,0)
# BOARD_RX_ONLY stays for everything but the DMR glue and the codec's encoder
MCU_DEFS += $(if $(filter dmr,$(HD2_TX)),-DHRC_DMR_RX_ONLY=0)
# Bench choices (docs/spec/hardware-hd2v3.md 7.14). The modem's receive mode word: make HD2_DMR_RF_MODE=0x...
# The RF chip's DMR registers: stock's words, which decode on the radio, or the shared driver's table, which didn't, with
# make HD2_DMR_WORDS=shared
ifneq ($(HD2_DMR_RF_MODE),)
MCU_DEFS += -DHD2_DMR_RF_MODE=$(HD2_DMR_RF_MODE)
endif
# The bias on the modem's audio input, DAC channel C, 0 to 4095: make HD2_DMR_AF_BIAS=N
ifneq ($(HD2_DMR_AF_BIAS),)
MCU_DEFS += -DHD2_DMR_AF_BIAS=$(HD2_DMR_AF_BIAS)
endif
HD2_DMR_WORDS ?= stock
$(if $(filter shared stock,$(HD2_DMR_WORDS)),,$(error HD2_DMR_WORDS is shared or stock, not $(HD2_DMR_WORDS)))
# The audio codec's start (7.15): stock's steps, then the shared driver's blocks out of reset (steps, the build that played
# on the radio) or stock's (full)
HD2_CODEC_START ?= steps
# Silence before a beep while the speaker is at rest, up to 200 ms: make HD2_BEEP_LEAD_MS=N
ifneq ($(HD2_BEEP_LEAD_MS),)
MCU_DEFS += -DHD2_BEEP_LEAD_MS=$(HD2_BEEP_LEAD_MS)
endif
$(if $(filter full steps,$(HD2_CODEC_START)),,$(error HD2_CODEC_START is full or steps, not $(HD2_CODEC_START)))
MCU_DEFS += -DHD2_CODEC_START_FULL=$(if $(filter full,$(HD2_CODEC_START)),1,0)
MCU_DEFS += -DHD2_DMR_STOCK_WORDS=$(if $(filter stock,$(HD2_DMR_WORDS)),1,0)
CONFIG_APRS ?= n
# Neither the RAM stub, which can write the program flash, nor the debug link, whose register and pin commands could
# reach the transmitter's pins
CONFIG_STUB_ENTRY ?= n
CONFIG_DEBUGLINK ?= n
CONFIG_FM_TX_TONES ?= n
CONFIG_DTMF ?= n
CONFIG_REF_TRIM ?= n
# Beeps and DMR voice share the platform's PCM stream (audio_full.c). An FM only build has none: the tone hook (tone_full.c)
ifneq ($(CONFIG_DMR),y)
BOARD_NO_PCM := y
endif
BOARD_UNSUPPORTED += FONT_XL	# the 160x128 panel is too small for the large font
BOARD_UNSUPPORTED += FONT_BIG	# the 9x18 font is drawn only on panels 220 px and wider
BOARD_UNSUPPORTED += LANG_ZH	# a Chinese line needs 16 px; this layout draws its words in a smaller font
BOARD_UNSUPPORTED += LANG_DEFAULT_ZH	# needs LANG_ZH
BOARD_UNSUPPORTED += NAND_STORAGE	# the data flash is SPI NOR
BOARD_UNSUPPORTED += SPEAKER_SELECT	# the accessory output is chosen by its detect pin
BOARD_NOT_WRITTEN += GPS	# fitted; its power pin and UART are only probable (hardware-hd2v3.md 3, 7.8)
BOARD_NOT_WRITTEN += BCAST_FM	# the RDA5807 answers on the RF bus, its audio path isn't known
BOARD_NOT_WRITTEN += AM_RX	# the RF driver receives FM only
BOARD_NOT_WRITTEN += RX_EXT	# the synthesizer's edges aren't measured
BOARD_NOT_WRITTEN += VOX	# no transmitter
# KE0TSE's build: the tactical themes and the RSSI graph in Tools, as on the MD-UV380 family
CONFIG_FIELD_THEMES ?= y
CONFIG_RSSI_GRAPH ?= y
BOARD_NOT_WRITTEN += SPECTRUM_SCOPE	# needs hal_radio_t.scope_tune, scope_level and scope_end
