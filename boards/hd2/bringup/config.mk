# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
# Receive-only bench build. No transmitter or gateway. Storage is a separate build.
override CONFIG_FM := y
CONFIG_DMR ?= y
override CONFIG_SUBTONE := y
override CONFIG_AM_RX := n
ifeq ($(HD2_TEST19),y)
# Conventional Phase 1 and DMR share the HR_C7000 and voice workspace.
override CONFIG_DMR := y
override CONFIG_P25 := y
override CONFIG_P25_TRUNK := n
override CONFIG_P25_PHASE2 := n
LTO := 1
else
override CONFIG_P25 := n
endif
override CONFIG_NXDN := n
override CONFIG_YSF := n
override CONFIG_DMR_PRIVACY := n
override CONFIG_DMR_ARS := n
override CONFIG_DMR_LRRP := n
override CONFIG_DMR_EMERGENCY := n
override CONFIG_DMR_ROAMING := n
override CONFIG_DMR_TRUNK := n
override CONFIG_HOTSPOT := n
override CONFIG_SFR := n
override CONFIG_ZONE_SHARE := n
override CONFIG_NET_PPP := n
override CONFIG_IDDB_COMPACT := n
override CONFIG_VOX := n
override CONFIG_DTMF := n
override CONFIG_APRS := n
override CONFIG_BCAST_FM := n
override CONFIG_GPS := y
override CONFIG_HOSTLINK := y
override CONFIG_CPS_OPENFW := n
override CONFIG_CPS_FAST := n
override CONFIG_STUB_ENTRY := y
override CONFIG_DEBUG_MEM := n
override CONFIG_CRASH_LOG := n
override CONFIG_SATELLITE_TLE := n
