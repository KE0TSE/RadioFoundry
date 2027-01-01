# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# MD-UV380 feature defaults (config/features.mk lists them all). 720 KB for code and read-only data: flash sectors 3-9;
# the codec sectors 10 and 11 are never linked into (boards/mduv380/memory.ld, docs/spec/codec-placement.md).
# 160x128 display, every row visible. The fault trace, the large font and LTO follow the platform
# (platform/stm32f4/config.mk)
# APRS receive takes the HR_C6000's FM receive audio from the I2S stream (docs/spec/aprs.md 5.3). The iGate (RF to
# APRS-IS through tools/aprs_gate.py, 1.9 KB) is off by default
CONFIG_APRS_IGATE ?= n
# SNMP (about 7 KB), rig control over the network (rigctld, about 4 KB) and the split duplex repeater (about 18 KB) are
# off by default: since P25 trunking and Phase 2 came in, the app region holds YSF, the soft modem's receive options and
# the single frequency repeater only without them. Web control stays. A build that wants one turns it on and makes room
# elsewhere, CONFIG_YSF=n or CONFIG_LANG_ES=n (docs/user/23-radios.md)
CONFIG_SNMP ?= n
CONFIG_NET_RIGCTL ?= n
CONFIG_HOTSPOT_SPLIT ?= n
MAXIMAL_VARS := LTO=1
# Left out of tools/ci.sh's maximal configuration: PPP stands in for the USB network adapter on UART-only radios
# (docs/spec/ppp.md), and this one has the adapter; the APRS iGate is off by default (above); French, off by default,
# and Italian, off by default too, for YSF and the soft modem's options (about 20 KB; the HR_C7000 radios' maximal
# builds keep Italian); Chinese stays out too (its glyph table does not fit beside the rest); SNMP, rig control and
# split duplex, off by default (above), stay out as well
MAXIMAL_SKIP := NET_PPP APRS_IGATE LANG_FR LANG_IT LANG_DEFAULT_IT LANG_ZH LANG_DEFAULT_ZH SNMP NET_RIGCTL HOTSPOT_SPLIT

# What the radio's hardware can't do, one switch per line with the reason (tools/boards.py checks there is one;
# docs/build-config.md, "Unsupported, not written, unconfirmed"): ci's maximal configuration leaves these off
BOARD_UNSUPPORTED += FONT_XL	# the 160x128 panel is too small for the large font (it is for 240 px and wider)
BOARD_UNSUPPORTED += FONT_BIG	# the 9x18 font is drawn only on panels 220 px and wider; this one is 160x128
CONFIG_AM_RX ?= n
BOARD_UNSUPPORTED += AM_RX	# no air band receiver: the AT1846S is FM only (docs/spec/airband-and-broadcast.md)
CONFIG_BCAST_FM ?= n
BOARD_UNSUPPORTED += BCAST_FM	# no broadcast receiver (docs/spec/airband-and-broadcast.md)
BOARD_UNSUPPORTED += NAND_STORAGE	# the data flash is a 16 MB SPI NOR (docs/spec/hardware-mduv380.md, the overview)
BOARD_UNSUPPORTED += VIBRATE	# no vibration motor (docs/user/23-radios.md, What the MD-UV380 lacks)
BOARD_UNSUPPORTED += SPEAKER_SELECT	# no speaker besides the one in the radio
BOARD_UNSUPPORTED += BT_PTT	# no Bluetooth module
BOARD_UNSUPPORTED += FAULT_TRACE	# needs a host UART: the host port is USB, and the one UART is the G models' GPS line

# Chinese (CONFIG_LANG_ZH): a 160x128 panel is the 160 px class, whose layout moves its words up to the 8x16 font while
# a wide language is in use (core/ui/ui_screens.c, docs/spec/ui.md 2.5), so a 16 px CJK glyph fits; Home then has no
# zone line and a list shows 5 rows instead of 7. Off by default like on every radio. Its glyph table (about 27 KB,
# docs/feature-matrix.md) is far smaller than the old GB2312 one: the `chinese` CI extra builds it beside the default build

# KE0TSE's build: Spanish off, its 28 KB for the RadioWorks features (the EQ styles and receive sensitivity, the
# pager, Auto timeslot, PTT tones A and B); English only
CONFIG_LANG_ES ?= n
# RadioWorks (W2WFP) audio: the EQ styles on DMR, P25 and NXDN and the receive sensitivity gate (radio/voice_audio.h)
CONFIG_W2_AUDIO ?= y
# The APRS map (docs/spec/aprs-map.md): the radar of the stations heard, tracking on the APRS frequency
CONFIG_APRS_MAP ?= $(CONFIG_APRS_RX)
# D-STAR DV (docs/spec/dstar.md): receive through the soft modem on the FM copy (the chip's correlator doesn't lock at
# D-STAR's 1200 Hz), transmit through the chip with its own pulse (AIR_FIT_SHAPE_APPROX); voice on the MCU's codec
# On with DMR and P25 (it needs both): a build without either leaves it out, as a sub-feature
CONFIG_DSTAR ?= $(if $(filter y,$(CONFIG_DMR)),$(CONFIG_P25),n)
# RadioWorks (W2WFP) paging: two-tone and QCII pages heard on FM (the APRS tap's audio), DMR, P25 and NXDN, the alert
# and the Pager menu's page (docs/spec/paging.md). Left out where D-STAR is built: its codec and engine take the
# flash it held (about 14 KB with 13 KB free before). CONFIG_DSTAR=n CONFIG_PAGER=y builds it back
CONFIG_PAGER ?= $(if $(filter y,$(CONFIG_DSTAR)),n,y)

# KE0TSE's build: the tactical themes (docs/spec/ui.md 8.1)
CONFIG_FIELD_THEMES ?= y
# KE0TSE's build: the spectrum scope and the RSSI graph in Tools
CONFIG_SPECTRUM_SCOPE ?= y
CONFIG_RSSI_GRAPH ?= y
# KE0TSE's build: NOAA weather alerts (docs/spec/noaa-alert.md) and MDC-1200 unit IDs (docs/spec/mdc1200.md), read from the FM copy
# that APRS uses; MDC is sent with the RF chip's tone generator, as APRS is. Neither has run on a radio
CONFIG_NOAA_ALERT ?= $(CONFIG_APRS_RX)
CONFIG_MDC ?= $(CONFIG_APRS_AFSK)
# Tools > Frequency search by sweeping with the scope's tune (the AT1846S has no known frequency counter): a box in the web
# flasher's custom build. No tone readout: every standard CTCSS tone is tried, at once
CONFIG_FREQ_SEARCH ?= n
# And the microphone's level on the transmit card, another box
CONFIG_MIC_METER ?= n
# The Blackout Lime tactical theme (core/ui/field_themes.inc)
MCU_DEFS += -DUI_BLACKOUT_LIME=1
# The caller and transmit cards fill the 160x128 screen (docs/spec/ui.md 8.2)
MCU_DEFS += -DUI_FULL_CALLER=1
MCU_DEFS += -DFS_TONE_MS=1u -DFS_PROBE_FROM=0u -DFS_ROUND_HZ=50u
# Room for them. Out: DMR Tier III trunking (about
# 39 KB; ham DMR doesn't use it, and P25 trunking stays), satellite tracking (about 27 KB) and zone and channel sharing
# (about 16 KB). CONFIG_<name>=y on the make line brings one back
CONFIG_DMR_TRUNK ?= n
CONFIG_SATELLITE_TLE ?= n
CONFIG_ZONE_SHARE ?= n
