/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 The RadioFoundry Authors */
/* GPS V2 application entry from fenfir/hd2_infodump, Developer Handbook ch. 2.
 * The tested vendor package spans up to 0x03096000. Keep the linker inside
 * that limit. No space is allocated for a proprietary codec or data flash. */
__codec_slot = 0x03096000;
__codec_tab_hi = 0;	/* no modem SRAM is assigned to codec tables */

MEMORY
{
	FLASH (rx)  : ORIGIN = __app_start, LENGTH = __codec_slot - __app_start
	RAM   (rwx) : ORIGIN = 0x00010000, LENGTH = 192K
}

REGION_ALIAS("MODEM_BSS", RAM)

INCLUDE common.ld
