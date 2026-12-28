/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 The RadioFoundry Authors */
/* Copyright (c) 2026 MM ComTech */
/* Ailunce HD2 V3, HR_C7000 (CK803S), application behind the stock bootloader (docs/spec/hardware-hd2v3.md 1, 7.7).
 *
 * Program flash (XIP, 2 MB at 0x03000000): the bootloader 0x03000000..0x0300CFFF (never written), then the application
 * from 0x0300D000 (board.mk APP_BASE), where the bootloader starts it.
 *
 * SRAM: 288 KB at 0x10000, all of it ours. No DMR and no codec in this build, so the codec's slot and windows are
 * empty, at the ends of their memories, and the cold state is ordinary RAM. The layout is the platform's
 * (platform/hrc7000/common.ld). */

__codec_slot = 0x03200000;
__codec_slot_end = 0x03200000;
__codec_run_lo = 0x00058000;
__codec_run_hi = 0x00058000;
__codec_tab_lo = 0x18000140;
__codec_tab_hi = 0x18000140;

MEMORY
{
	FLASH  (rx)  : ORIGIN = __app_start, LENGTH = __codec_slot - __app_start
	RAM    (rwx) : ORIGIN = 0x00010000, LENGTH = __codec_run_lo - 0x00010000
}
REGION_ALIAS("MODEM_BSS", RAM);

INCLUDE common.ld

ASSERT(Reset_Handler == 0x0300D000, "the bootloader starts the application at 0x0300D000")
