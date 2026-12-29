// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
#include "power_hd2.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
	hd2_switch_t k = hd2_switch_init(0x2003,0x2000);
	assert(k.permitted);
	for (unsigned i = 0; i < 5; ++i)
		assert(hd2_switch_sample(&k,true));
	assert(hd2_switch_sample(&k,false));
	assert(hd2_switch_sample(&k,true));
	assert(hd2_switch_sample(&k,true));
	assert(hd2_switch_sample(&k,false));
	assert(hd2_switch_sample(&k,true));
	assert(hd2_switch_sample(&k,true));
	assert(!hd2_switch_sample(&k,true));
	assert(!hd2_switch_sample(&k,true));
	assert(hd2_switch_sample(&k,false));
	assert(!hd2_switch_init(0x3003,0x2000).permitted);
	assert(!hd2_switch_init(0x2003,0).permitted);
	k = hd2_switch_init(3,0x2000);
	assert(hd2_switch_sample(&k,false));
	for (unsigned i = 0; i < 10; ++i)
		assert(hd2_switch_sample(&k,true));
	puts("HD2 power switch, startup, bounce, off and latch guards passed");
}
