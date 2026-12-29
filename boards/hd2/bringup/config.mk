# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# FM keeps the normal UI and radio core built. The board leaves the RF path idle.
override CONFIG_FM := y
override CONFIG_DMR := n
override CONFIG_SUBTONE := n
override CONFIG_DTMF := n
override CONFIG_APRS := n
override CONFIG_BCAST_FM := n
override CONFIG_GPS := y
override CONFIG_HOSTLINK := y
override CONFIG_CPS_OPENFW := n
override CONFIG_CPS_FAST := n
override CONFIG_STUB_ENTRY := n
override CONFIG_DEBUG_MEM := n
override CONFIG_CRASH_LOG := n
override CONFIG_SATELLITE_TLE := n
