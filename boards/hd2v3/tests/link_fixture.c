// SPDX-License-Identifier: MIT
// Copyright (c) 2026 MM ComTech
// Exercise the initialized data copy in the linker test. No hardware entry point.
static volatile unsigned sentinel = 0x12345678u;
int main(void)
{
	return sentinel != 0x12345678u;
}
