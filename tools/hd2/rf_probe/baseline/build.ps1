# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
$ErrorActionPreference = 'Stop'
$src = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..\..')).Path
$out = Join-Path $PSScriptRoot 'build'
New-Item -ItemType Directory -Path $out -Force | Out-Null
$image = 'sha256:3e889f4f393914899acc634732a4c609a9e216272acc6923eb879afc14089055'
$command = @'
set -eu
p=platform/hrc7000
b=boards/hd2/bringup
rtos=third_party/FreeRTOS-Kernel
csky-elf-gcc -mcpu=ck803s -mlittle-endian -mno-high-registers -msoft-float -Os -ffreestanding -std=gnu11 -Wall -Wextra -Wshadow -Werror -ffunction-sections -fdata-sections -nostdlib -Wl,--gc-sections,--no-warn-rwx-segments -Iboards/hd2 -Ihal -Icore -Idrivers -I$p -I$p/freertos -I$rtos/include -DHRC_HOST_UART=0 -DHRC_LOADER_CPU_HZ=24000000u -T $b/probe.ld -Wl,-Map,/out/probe.map -o /out/probe.elf /probe.c $p/crt0.S $p/clock.c $p/gpio.c $p/uart.c boards/hd2/receiver.c drivers/bus/i2c_gpio/i2c_gpio.c drivers/rf/at1846s/at1846s.c drivers/rf/subaudio/subaudio.c -lgcc
csky-elf-objcopy -O binary -j .text -j .data /out/probe.elf /out/probe.bin
csky-elf-size /out/probe.elf
csky-elf-nm /out/probe.elf |grep -E '(__bss_end|__stack_top|Reset_Handler| main)$'
sha256sum /out/probe.bin
'@
docker run --rm --network none --read-only --tmpfs /tmp --mount "type=bind,src=$src,dst=/src,readonly" --mount "type=bind,src=$PSScriptRoot\probe.c,dst=/probe.c,readonly" --mount "type=bind,src=$out,dst=/out" --workdir /src --entrypoint sh $image -c ($command.Replace("`r",""))
if ($LASTEXITCODE -ne 0) {throw 'Probe build failed'}
