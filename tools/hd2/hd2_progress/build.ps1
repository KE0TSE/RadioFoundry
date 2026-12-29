# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
$ErrorActionPreference = 'Stop'
$src = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$out = Join-Path $PSScriptRoot '..\verified\hd2-progress'
New-Item -ItemType Directory -Path $out -Force | Out-Null
$out = (Resolve-Path $out).Path
$image = 'sha256:3e889f4f393914899acc634732a4c609a9e216272acc6923eb879afc14089055'
$command = @'
set -eu
p=platform/hrc7000
rtos=third_party/FreeRTOS-Kernel
csky-elf-gcc -mcpu=ck803s -mlittle-endian -mno-high-registers -msoft-float -Os -ffreestanding -std=gnu11 -Wall -Wextra -Wshadow -Werror -ffunction-sections -fdata-sections -nostdlib -Wl,--gc-sections,--no-warn-rwx-segments -Iboards/hd2 -Ihal -Icore -Idrivers -I$p -I$p/freertos -I$rtos/include -DHRC_HOST_UART=0 -DHRC_LOADER_CPU_HZ=72000000u -T /panel/screen.ld -Wl,-Map,/out/screen.map -o /out/screen.elf /panel/screen.c boards/hd2/ui_io.c $p/gpio.c $p/lcdc.c $p/backlight.c drivers/display/st7735/st7735.c -lgcc
csky-elf-objcopy -O binary -j .text /out/screen.elf /out/screen.bin
csky-elf-size /out/screen.elf
csky-elf-readelf -l /out/screen.elf
sha256sum /out/screen.bin
'@
docker run --rm --network none --read-only --tmpfs /tmp --mount "type=bind,src=$src,dst=/src,readonly" --mount "type=bind,src=$PSScriptRoot,dst=/panel,readonly" --mount "type=bind,src=$out,dst=/out" --workdir /src --entrypoint sh $image -c $command
if ($LASTEXITCODE -ne 0) { throw 'Progress screen build failed' }
