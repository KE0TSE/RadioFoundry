/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 The RadioFoundry Authors */
/* Copyright (c) 2026 jonmead */
/* The entry and upper bound constrain the offline link only. They do not
 * define which sectors the stock updater protects or modifies. */
/* V2.1.3 GPS. Only a 140-byte slot descriptor goes in the application.
 * Stock tables and code stay at their original XIP offsets, outside every write. */
__codec_slot_end = 0x0309DE1C;
__codec_run_lo = 0x00043A00;
__codec_run_hi = 0x00058000;
__codec_tab_lo = 0x18001068;
__codec_tab_hi = 0x18003DB8;

MEMORY
{
	FLASH (rx)  : ORIGIN = __app_start, LENGTH = 0x0306F000 - __app_start
	RAM   (rwx) : ORIGIN = 0x00010000, LENGTH = 192K
}

REGION_ALIAS("MODEM_BSS", RAM)

INCLUDE common.ld

/* codec_slot.h v2. The CRC covers stock code, stock tables, then the three
 * relocation offsets below. hd2_codec.py checks these against the owner's dump. */
__codec_slot = __data_load + SIZEOF(.data);
SECTIONS
{
	.hd2_slot __codec_slot :
	{
		LONG(0x43524444) LONG(2)
		LONG(0x0308AE20 - __codec_slot) LONG(77820) LONG(0x1C64C)
		LONG(0x0306F5D8 - __codec_slot) LONG(11600) LONG(__codec_tab_lo)
		LONG(0) LONG(0x294) LONG(0xE8) LONG(0xA4) LONG(0x400) LONG(0x32C) LONG(0x1CD0)
		LONG(213) LONG(0xE1A3545F) LONG(128) LONG(3)
		. = . + 52;
		LONG(0x1BAC) LONG(0x1BB0) LONG(0x32CC)
	} >FLASH
}
__image_end = __codec_slot + SIZEOF(.hd2_slot);
ASSERT(SIZEOF(.hd2_slot) == 140 && __image_end <= 0x0306F000,
       "Keep every stock table and codec sector untouched")
ASSERT(__codec_run_lo >= ORIGIN(RAM) + LENGTH(RAM) && __codec_run_lo + 77820 <= __codec_run_hi,
       "Codec overlaps the application or exceeds SRAM")
ASSERT(__codec_tab_lo >= __modem_pcm_end && __codec_tab_hi <= __modem_crash_lo,
       "Codec tables overlap modem buffers")

ASSERT(__app_base == 0x0300D000 && __app_start == 0x0300D000,
       "HD2 application entry differs from the board layout")
ASSERT(LOADADDR(.text) == 0x0300D000 && __image_end <= 0x0306F000,
       "HD2 image exceeds the application window")
