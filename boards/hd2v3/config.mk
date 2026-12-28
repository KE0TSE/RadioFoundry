# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 MM ComTech
# HD2 V3 feature defaults: FM receive, the menus, stored settings and channels, and the CPS on the programming cable.
# No transmitter (radio_full.c refuses every key-up), no DMR and no codec in this build
CONFIG_DMR ?= n
CONFIG_APRS ?= n
# Neither the RAM stub, which can write the program flash, nor the debug link, whose register and pin commands could
# reach the transmitter's pins
CONFIG_STUB_ENTRY ?= n
CONFIG_DEBUGLINK ?= n
CONFIG_FM_TX_TONES ?= n
CONFIG_DTMF ?= n
CONFIG_REF_TRIM ?= n
# Beeps go through the tone hook (tone_full.c): the platform's PCM stream is built with DMR only
BOARD_NO_PCM := y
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
