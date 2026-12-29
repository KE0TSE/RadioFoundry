# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
param([switch]$CheckVariants, [switch]$Draft, [switch]$Test15, [switch]$Test16, [switch]$Test17, [switch]$Test18, [switch]$Test19)
$ErrorActionPreference = 'Stop'
$source = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$benchCount = [int]$Test15.IsPresent + [int]$Test16.IsPresent + [int]$Test17.IsPresent + [int]$Test18.IsPresent + [int]$Test19.IsPresent
if ($benchCount -gt 1 -or ($benchCount -and ($Draft -or $CheckVariants))) { throw 'Select one bench application at a time.' }
$out = Join-Path $PSScriptRoot $(if ($Test19) { 'verified/hd2-test19' } elseif ($Test18) { 'verified/hd2-test18' } elseif ($Test17) { 'verified/hd2-test17' } elseif ($Test16) { 'verified/hd2-test16' } elseif ($Test15) { 'verified/hd2-test15' } elseif ($Draft) { 'verified\hd2-draft' } else { 'verified\hd2-layout' })
New-Item -ItemType Directory -Path $out -Force | Out-Null
$image = 'sha256:3e889f4f393914899acc634732a4c609a9e216272acc6923eb879afc14089055'
$command = @'
set -eu
cd /work
for item in boards config core drivers hal platform AUTHORS CONTRIBUTORS LICENSE Makefile LICENSES docs; do
    cp -R "/src/$item" .
done
mkdir -p third_party
cp -R /src/third_party/FreeRTOS-Kernel third_party/
mkdir tools
for item in /src/tools/*; do
    [ "$item" = /src/tools/hd2 ] || cp -R "$item" tools/
done
chmod +x tools/*.sh
export PYTHONDONTWRITEBYTECODE=1
for t in first-stage candidate; do
    if make -C boards/hd2/bringup "$t" >"$t.log" 2>&1; then exit 1; fi
    grep -F 'overlaps factory recovery' "$t.log"
done
if [ "$HD2_MATRIX" = 1 ]; then
    # Link-check the TX adapter only. No measured PA profile has been supplied.
    # A zero fixture cannot key. Only export for draft recovery tests.
    printf '%s\n' '// SPDX-License-Identifier: MIT' '// Copyright (c) 2026 The RadioFoundry Authors' '#include "fm_tx.h"' 'const hd2_fm_cal_t hd2_fm_cal = {0};' >boards/hd2/check_profile.c
    make -j6 BOARD=hd2 BOARD_DIR=boards/hd2/bringup HD2_TX_BENCH=y BUILD=build/hd2-tx build/hd2-tx/rfoundry_hd2.elf > /out/tx-check.log 2>&1 || { tail -12 /out/tx-check.log; exit 1; }
    if grep -i 'warning:' /out/tx-check.log; then exit 1; fi
    csky-elf-nm build/hd2-tx/rfoundry_hd2.elf | grep ' T hd2_fm_begin$'
    python3 boards/hd2/bringup/check_layout.py build/hd2-tx/rfoundry_hd2.elf >/out/tx-layout.json
    csky-elf-objcopy -O binary build/hd2-tx/rfoundry_hd2.elf /out/tx-zero-profile.fixture
    echo 'Bench TX adapter linked with zero profile'
    rm boards/hd2/check_profile.c
    make -j6 BOARD=hd2 BOARD_DIR=boards/hd2/bringup CONFIG_DMR=n BUILD=build/hd2-fm build/hd2-fm/rfoundry_hd2.elf > /out/fm-only.log 2>&1 || { tail -12 /out/fm-only.log; exit 1; }
    python3 boards/hd2/bringup/check_layout.py build/hd2-fm/rfoundry_hd2.elf >/out/fm-layout.json
    if grep -i 'warning:' /out/fm-only.log; then exit 1; fi
    echo 'FM-only variant OK'
    make -j6 BOARD=hd2 BOARD_DIR=boards/hd2/bringup HD2_STORAGE=y BUILD=build/hd2-storage build/hd2-storage/rfoundry_hd2.elf > /out/storage.log 2>&1 || { tail -12 /out/storage.log; exit 1; }
    python3 boards/hd2/bringup/check_layout.py build/hd2-storage/rfoundry_hd2.elf > /out/storage-layout.json
    if grep -i 'warning:' /out/storage.log; then exit 1; fi
    cp build/hd2-storage/rfoundry_hd2.elf /out/hd2-storage.elf
    csky-elf-objcopy -O binary /out/hd2-storage.elf /out/storage-offline.bin
    echo 'Storage variant OK'
fi
make -j6 -C boards/hd2/bringup HD2_TEST15="$HD2_TEST15" HD2_TEST16="$HD2_TEST16" HD2_TEST17="$HD2_TEST17" HD2_TEST18="$HD2_TEST18" HD2_TEST19="$HD2_TEST19" check-layout > /out/build.log 2>&1 || { tail -30 /out/build.log; exit 1; }
if grep -i 'warning:' /out/build.log; then exit 1; fi
sed -n '/^Memory region/,$p' /out/build.log
python3 boards/hd2/bringup/check_layout.py build/hd2/rfoundry_hd2.elf > /out/layout.json
cp build/hd2/rfoundry_hd2.elf build/hd2/rfoundry_hd2.map /out/
csky-elf-objcopy -O binary /out/rfoundry_hd2.elf /out/application-only.bin
sha256sum /out/application-only.bin
# Absorb the final carriage return added by Windows PowerShell.
'@
$command.Replace("`r", "") | docker run --rm -i -e "HD2_TEST19=$(if ($Test19) { 'y' } else { 'n' })" -e "HD2_TEST18=$(if ($Test18) { 'y' } else { 'n' })" -e "HD2_TEST17=$(if ($Test17) { 'y' } else { 'n' })" -e "HD2_TEST16=$(if ($Test16) { 'y' } else { 'n' })" -e "HD2_TEST15=$(if ($Test15) { 'y' } else { 'n' })" -e "HD2_MATRIX=$([int]$CheckVariants.IsPresent)" --network none --read-only --tmpfs /tmp --tmpfs /work:exec,size=1500m --mount "type=bind,src=$source,dst=/src,readonly" --mount "type=bind,src=$out,dst=/out" --entrypoint sh $image -s
if ($LASTEXITCODE -ne 0) { throw 'Offline application build failed' }
