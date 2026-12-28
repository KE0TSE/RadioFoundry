/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 The RadioFoundry Authors */
/* Copyright (c) 2026 MM ComTech */
/* Ailunce HD2 V3, HR_C7000 (CK803S), application behind the stock bootloader (docs/spec/hardware-hd2v3.md 1, 7.7).
 *
 * Program flash (XIP, 2 MB at 0x03000000): the bootloader 0x03000000..0x0300CFFF (never written), then the application
 * from 0x0300D000 (board.mk APP_BASE), where the bootloader starts it.
 *
 * This build has no codec, but leaves room for one (7.13), as the other radios with this SoC do: the slot
 * 0x030E8000..0x03100000 that the owner's codec is merged into on their machine, the RAM window 0x44E00..0x58000
 * (78,336 B) it runs in and its table window in the modem SRAM. This radio's codec isn't mapped yet, so all three may still
 * move. The application ends below the slot, which is inside the stock application's size (909,708 B, to 0x030EB18C): an
 * image without the codec is never larger than what the bootloader is known to take.
 *
 * SRAM: 288 KB at 0x10000, ours up to the codec's window. The cold state is ordinary RAM. The layout is the platform's
 * (platform/hrc7000/common.ld). */

__codec_slot = 0x030E8000;
__codec_slot_end = 0x03100000;
__codec_run_lo = 0x00044E00;
__codec_run_hi = 0x00058000;
__codec_tab_lo = 0x180010B4;
__codec_tab_hi = 0x18004360;

MEMORY
{
	FLASH  (rx)  : ORIGIN = __app_start, LENGTH = __codec_slot - __app_start
	RAM    (rwx) : ORIGIN = 0x00010000, LENGTH = __codec_run_lo - 0x00010000
}
REGION_ALIAS("MODEM_BSS", RAM);

INCLUDE common.ld

ASSERT(Reset_Handler == 0x0300D000, "the bootloader starts the application at 0x0300D000")
