// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#include "board.h"
#include "platform.h"
#include "pins.h"
#include "hd2v3.h"

// First-stage board support only. No board registration, startup image, TX or storage path.
// Interrupts off. Zero channel 1, disable the TX switch and PA, then power down the drive.
// V3 section 4 gives active-high PTB22 and PTB3. Do not modify the band or unknown mux bits.
// Then silence both sound outputs (sections 5 and 7.12), amplifiers before their source and
// the receiver. The output select stays as it is.
HRC_RAMFUNC void board_rf_safe(void)
{
	DAC_DATA_B = 0;
	hrc_pin_force(HD2_TX_ON, false);
	hrc_pin_force(HD2_PA_EN, false);
	hrc_pin_force(HD2_SPEAKER_AMP, true);
	hrc_pin_force(HD2_ACCESSORY_AMP, true);
#if CONFIG_BT_AUDIO
	hrc_pin_force(HD2_BT_MIC, false);
	REG32(GPIOB_BASE + GPIO_DDR) &= ~(1u << (HD2_ACCESSORY_DETECT & 31));	// an input again (bt_full.c)
	hrc_pin_force(HD2_BT_SPEAKER, false);	// its supply stays: a headset outlives a transmission's end and an RF fault
#endif
	hrc_pin_force(HD2_FM_AUDIO, false);
	hrc_pin_force(HD2_RX_EN, false);
	DAC_PD_CTRL |= DAC_B_OFF;
}

// Capture only when the GPIO bank and system registers are accessible. No changes to
// pin direction or pulls, no interrupt acknowledgement, no scan of shared LCD lines.
void hd2_capture(hd2_sample_t *s)
{
	s->mux[0] = IO_DIPLEX0;
	s->mux[1] = IO_DIPLEX1;
	s->mux[2] = IO_DIPLEX2;
	s->direction_b = REG32(GPIOB_BASE + GPIO_DDR);
	s->latch_b = REG32(GPIOB_BASE + GPIO_DR);
	s->levels_b = REG32(GPIOB_BASE + GPIO_EXT);
}
