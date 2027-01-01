# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 MM ComTech
# HD2 V3 feature defaults: FM and DMR receive, the menus, stored settings and channels, and the CPS on the programming
# cable. No transmitter by default (HD2_TX below) and no voice codec in this build: DMR
# calls show on the screen and stay silent until the owner's own codec is merged into its slot (memory.ld)
CONFIG_DMR ?= y
HD2_APRS_TX ?= off
# Hotspot over the programming cable and single-frequency repeater: in the published profile. Each starts only when the user runs
# the host program or picks a channel with a repeater role (README "Hotspot and repeater")
CONFIG_HOTSPOT ?= $(if $(filter on,$(HD2_APRS_TX)),y,n)
CONFIG_SFR ?= $(if $(filter on,$(HD2_APRS_TX)),y,n)
CONFIG_HOTSPOT_SPLIT ?= n
# Build options, off: features that transmit by themselves or let a computer do it. Alone or together, with HD2_APRS_TX=on.
# The board's gate (full/dmr_full.c) passes each one's bursts by name, only where it is built. Without its option it is refused
HD2_OPT_ARS ?= off	# ARS registration, LRRP position answers, positions in calls
HD2_OPT_EMERGENCY ?= off	# the emergency alarm, and the hot mic
HD2_OPT_TRUNK ?= off	# Tier III registration, calls and services
HD2_OPT_NET ?= off	# PPP on the cable, the IP gateway, its network services, the APRS iGate
HD2_OPTS := ARS EMERGENCY TRUNK NET
$(foreach o,$(HD2_OPTS),$(if $(filter off on,$(HD2_OPT_$(o))),,$(error HD2_OPT_$(o) is off or on, not $(HD2_OPT_$(o)))))
HD2_OPTS_ON := $(strip $(foreach o,$(HD2_OPTS),$(if $(filter on,$(HD2_OPT_$(o))),$(o))))
$(if $(HD2_OPTS_ON),$(if $(filter on,$(HD2_APRS_TX)),,$(error HD2_OPT_$(firstword $(HD2_OPTS_ON))=on requires HD2_APRS_TX=on)))
MCU_DEFS += $(foreach o,$(HD2_OPTS_ON),-DHD2_OPT_$(o)=1)
CONFIG_DMR_ARS ?= $(if $(filter on,$(HD2_OPT_ARS)),y,n)
CONFIG_DMR_LRRP ?= $(if $(filter on,$(HD2_OPT_ARS)),y,n)
# A position answer has a list name of its own for the gate, and is off until the user turns it on
MCU_DEFS += -DDMR_DATA_LRRP_NAMED=1 -DDMR_LRRP_REPLY_DEFAULT=0
CONFIG_DMR_TRUNK_TX ?= $(if $(filter on,$(HD2_OPT_TRUNK)),y,n)
ifeq ($(HD2_OPT_NET),on)
CONFIG_NET_PPP ?= y
CONFIG_APRS_IGATE ?= y
# More than the cable's 115200 baud carries
CONFIG_NET_USRP ?= n
# These don't fit beside the rest: 38 KB for the web page and its live control, 9 KB for TFTP, 6 KB for SNMP
CONFIG_NET_HTTP ?= n
CONFIG_SNMP ?= n
CONFIG_TFTP ?= n
# With trunking neither do these, so that every combination of the options builds
ifeq ($(HD2_OPT_TRUNK),on)
CONFIG_MDC ?= n
CONFIG_RSSI_GRAPH ?= n
CONFIG_MDNS ?= n
CONFIG_NET_RIGCTL ?= n
endif
endif
# The trial shares zones: only what the user sends, as confirmed data like a text (PARITY.md)
CONFIG_ZONE_SHARE ?= $(if $(filter on,$(HD2_APRS_TX)),y,n)
# The IP gateway, and the network services over it
CONFIG_NET_PPP ?= n
# The transmitter (full/tx_full.c, spec 7.16): off refuses everything, on sends FM and DMR at four power levels
HD2_TX ?= off
HD2_GPS_TEST ?= off
ifeq ($(HD2_GPS_TEST),on)
ifneq ($(HD2_TX),off)
$(error HD2_GPS_TEST requires HD2_TX=off)
endif
CONFIG_DUAL_WATCH ?= n
MCU_DEFS += -DHD2_GPS_TEST=1
else ifneq ($(HD2_GPS_TEST),off)
$(error HD2_GPS_TEST must be off or on)
endif
# Private FM bench profile only. No profile in the repository or normal builds.
HD2_FM_BENCH ?= off
ifeq ($(HD2_FM_BENCH),on)
ifneq ($(HD2_TX),on)
$(error HD2_FM_BENCH=on requires HD2_TX=on)
endif
MCU_DEFS += -DHD2_FM_BENCH=1
else ifneq ($(HD2_FM_BENCH),off)
$(error HD2_FM_BENCH must be off or on)
endif
# Settings > Advanced > Power trim VHF and UHF (full/tx_full.c): wherever the transmitter is built. The bench build ignores it
CONFIG_POWER_TRIM ?= $(if $(filter on,$(HD2_TX)),y,n)
$(if $(filter off on,$(HD2_TX)),,$(error HD2_TX is off or on, not $(HD2_TX)))
# Without a transmitter no text is answered, so opening one selects no channel
MCU_DEFS += $(if $(filter on,$(HD2_TX)),,-DUI_DUAL_TEXT_SIDE=0)
MCU_DEFS += -DHD2_TRANSMIT=$(if $(filter on,$(HD2_TX)),1,0)
# Outside the continuous voice trial only the DMR glue and codec override RX_ONLY. The data service names a TMS ACK a reply, so the
# board can tell it from the user's own text (dmr_full.c)
MCU_DEFS += $(if $(filter on,$(HD2_TX)),-DHRC_DMR_RX_ONLY=0 -DDMR_DATA_TMS_ACK_IS_REPLY=1)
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
# The APRS transmit trial (docs/spec/hardware-hd2v3.md 7.20), unproven on the air: GPS, APRS both ways, FM and DMR in one image.
# Named in full or not built: make HD2_TX=on CONFIG_GPS=y CONFIG_APRS=y HD2_APRS_TX=on
# One combined trial in the existing full web build. HD2_AIR_TX=off restores the previous profile.
HD2_AIR_TX ?= $(HD2_APRS_TX)
ifeq ($(HD2_AIR_TX),on)
ifneq ($(HD2_APRS_TX),on)
$(error HD2_AIR_TX=on requires HD2_APRS_TX=on)
endif
CONFIG_DSTAR ?= y
BOARD_RX_ONLY := n
MCU_DEFS += -DHD2_AIR_TX=1
else ifneq ($(HD2_AIR_TX),off)
$(error HD2_AIR_TX is off or on)
endif
$(if $(filter off on,$(HD2_APRS_TX)),,$(error HD2_APRS_TX is off or on, not $(HD2_APRS_TX)))
ifeq ($(HD2_APRS_TX),on)
ifneq ($(HD2_TX):$(CONFIG_GPS):$(CONFIG_APRS):$(CONFIG_DMR):$(HD2_GPS_TEST):$(HD2_FM_BENCH),on:y:y:y:off:off)
$(error HD2_APRS_TX=on requires HD2_TX=on CONFIG_GPS=y CONFIG_APRS=y CONFIG_DMR=y, without HD2_GPS_TEST and HD2_FM_BENCH)
endif
# APRDFH on the air. The board stays out of the registry
BOARD_APRS_TOCALL := H
BOARD_AFSK_KEY := y
# The tones' peak a step of the APRS level (0 to 100, 50 to start with). 55 gave 3 kHz at 50 on another board by this route.
# About half of it here, until the deviation is measured on this radio
HD2_APRS_AMP ?= 28
$(if $(filter $(HD2_APRS_AMP),$(shell seq 1 55)),,$(error HD2_APRS_AMP is 1 to 55, not $(HD2_APRS_AMP)))
# The tones run on TIMER_PA, which this board's DMR never arms: TIMER_AFSK is the transmission's guard (tx_full.c).
# Packets start at the 0.5 W level. APRS settings saved by another build, which could hold automatic beacons or a higher
# power nobody chose for a radio that transmits, aren't taken over: a mark of their own
# The trial also answers by itself what is sent to our own DMR ID (spec 7.21)
MCU_DEFS += -DHD2_AUTO_REPLY=1
CONFIG_MM_MESH ?= y
# Alternating dual watch on the one receiver (spec 7.18), ahead of the GPS and APRS defaults below that leave it out
CONFIG_DUAL_WATCH ?= y
# The Bluetooth module's headset sound (spec 7.22), off for the user until set
CONFIG_BT_AUDIO ?= y
MCU_DEFS += -DHD2_APRS_TX=1 -DHD2_APRS_AMP=$(HD2_APRS_AMP) -DHRC_AFSK_TIMER=3 -DAPRS_POWER_DEFAULT=1 -DSETTINGS_APRS_STORED=2
endif
ifeq ($(CONFIG_BT_AUDIO):$(filter on,$(HD2_APRS_TX)),y:)
$(error CONFIG_BT_AUDIO=y is for HD2_APRS_TX=on only)
endif
ifeq ($(CONFIG_APRS),y)
ifneq ($(HD2_APRS_TX),on)
ifneq ($(HD2_TX):$(HD2_GPS_TEST):$(CONFIG_DMR),off:off:y)
$(error HD2 APRS requires HD2_TX=off HD2_GPS_TEST=off CONFIG_DMR=y, or HD2_APRS_TX=on)
endif
BOARD_APRS_LISTEN_ONLY := y
endif
CONFIG_APRS_MAP ?= y
CONFIG_DUAL_WATCH ?= n
CONFIG_APRS_IGATE ?= n
endif
# Neither the RAM stub, which can write the program flash, nor the debug link's register, memory and pin writes, which could
# reach the transmitter's pins. The trial has the debug link without those writes, and with it the satellite screen, the
# fast codeplug transfer and the task table. A PTT it injects keys nothing: voice needs the real key
CONFIG_STUB_ENTRY ?= n
CONFIG_DEBUG_MEM ?= n
ifeq ($(HD2_APRS_TX),on)
ifeq ($(CONFIG_DEBUG_MEM),y)
$(error HD2_APRS_TX=on does not take CONFIG_DEBUG_MEM=y)
endif
MCU_DEFS += -DHRC_REG_READ_ONLY=1
CONFIG_DEBUGLINK ?= y
endif
CONFIG_DEBUGLINK ?= n
# The 1750 Hz burst, the roger beep and DTMF go out on the packets' route, within a voice transmission (full/tx_full.c), so only
# with it. Paging stays off
CONFIG_FM_TX_TONES ?= $(if $(filter on,$(HD2_APRS_TX)),y,n)
CONFIG_DTMF ?= $(if $(filter on,$(HD2_APRS_TX)),y,n)
CONFIG_PAGER ?= n
# Settings > Advanced > Freq trim: every synthesizer frequency, receive and transmit
CONFIG_REF_TRIM ?= $(if $(filter on,$(HD2_APRS_TX)),y,n)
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
# Normal GPS and the UART diagnostic are exclusive. Keep the trial receive-only.
CONFIG_GPS ?= n
ifeq ($(CONFIG_GPS),y)
# Keep alternating dual watch out of the receive-only GPS trial.
CONFIG_DUAL_WATCH ?= n
ifneq ($(HD2_APRS_TX),on)
ifneq ($(HD2_TX):$(HD2_GPS_TEST),off:off)
$(error Normal GPS requires HD2_TX=off and HD2_GPS_TEST=off, or HD2_APRS_TX=on)
endif
endif
endif
BOARD_NOT_WRITTEN += AM_RX	# the RF driver receives FM only
BOARD_NOT_WRITTEN += RX_EXT	# the synthesizer's edges aren't measured
BOARD_NOT_WRITTEN += VOX	# no transmitter
# KE0TSE's build: the tactical themes and the RSSI graph in Tools, as on the MD-UV380 family
# Speaker EQ, Mic EQ and Receive sensitivity (core/radio/voice_audio.h) for the digital voice modes
CONFIG_W2_AUDIO ?= $(CONFIG_DMR)
# NOAA weather alerts (docs/spec/noaa-alert.md): the FM receive audio is the APRS decoder's (hd2_afsk)
CONFIG_NOAA_ALERT ?= $(if $(filter on,$(HD2_APRS_TX)),y,n)
CONFIG_FIELD_THEMES ?= y
# Broadcast FM, 76 to 108 MHz, on the receiver of its own (full/bcast_full.c, spec 7.23). Not beside the network option, for the room
CONFIG_BCAST_FM ?= $(if $(filter on,$(HD2_APRS_TX)),$(if $(filter on,$(HD2_OPT_NET)),n,y),n)
# Tools > Frequency search, by sweeping with the scope's hooks. No tone readout: every standard CTCSS tone is tried, at once. Not
# beside the network option, for the room
CONFIG_FREQ_SEARCH ?= $(if $(filter on,$(HD2_APRS_TX)),$(if $(filter on,$(HD2_OPT_NET)),n,y),n)
MCU_DEFS += -DFS_TONE_MS=1u -DFS_PROBE_FROM=0u -DFS_ROUND_HZ=50u
# MDC-1200 (docs/spec/mdc1200.md): its burst goes out within FM voice as the tones do, at the packets' peak, never over it
CONFIG_MDC ?= $(if $(filter on,$(HD2_APRS_TX)),y,n)
ifeq ($(HD2_APRS_TX),on)
MCU_DEFS += -DMDC_FM_AMP=$(shell expr 50 '*' $(HD2_APRS_AMP))
endif
MCU_DEFS += -DUI_PRO2_SHARP=1 -DUI_PRO_TALL_ONLY=1 -DUI_BLACKOUT_LIME=1
CONFIG_RSSI_GRAPH ?= y
# Tools > Spectrum scope: the RF chip's receiver swept, silent
CONFIG_SPECTRUM_SCOPE ?= y
