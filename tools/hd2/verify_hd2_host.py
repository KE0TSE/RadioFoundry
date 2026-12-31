# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Native tests in a temporary directory on Linux or WSL. Inputs are read-only."""
import argparse
import os
import pathlib
import shutil
import subprocess
import tempfile


TESTS = 'quadratureTest inputTest at1846sTest subaudioTest nmeaLineTest gpsRxTest gpsBaudTest gpsSetupTest gpsPowerTest dmrCallTest dmrRxChainTest stubEntryTest stubLinkTest hrc7000RxChainTest hrc7000DmrTest hrc7000PcmTest hrc7000IrqStallTest aprsRadioTest dmrDataChainTest dmrDataTest dmrDataServiceTest debuglinkDmrDataTest uiFlowTest spiNorTest settingsTest codeplugTest'.split()
TESTS += ('hrc7000AirTest airSoftmodemTest airFramerTest imbeVoiceTest p25Test '
          'p25EngineTest radioCoreTestP25 ambeVoiceTest ambeFecTest').split()
SRC = pathlib.Path(__file__).resolve().parent


REPO = SRC.parents[1]


def unpack():
    for folder in ('boards','config','core','drivers','hal','platform','tools','LICENSES','docs','tests','third_party','stub'):
        shutil.copytree(REPO/folder,folder,ignore=shutil.ignore_patterns('.git','__pycache__','verified','logs','build','*.pyc'))
    for file in ('AUTHORS','CONTRIBUTORS','LICENSE','Makefile'):
        shutil.copyfile(REPO/file,file)
    for script in pathlib.Path('tools').glob('*.sh'):
        script.chmod(0o755)


def verify(backup):
    board='boards/hd2'
    flags = ['gcc','-std=gnu11','-Wall','-Wextra','-Wshadow','-Werror','-fsanitize=undefined,address',
             '-no-pie','-O1','-g','-Iboards/hd2','-Idrivers','-Icore','-Ihal','-Iplatform/hrc7000']
    sqlflags = [w for w in (REPO/'boards/hd2/bringup/board.mk').read_text().split()
                if w.startswith(('-DRADIO_SQL_', '-DRADIO_SQUELCH_'))]
    native = dict(switchTest=[],quietTest=sqlflags,receiverTest=['boards/hd2/receiver.c','drivers/rf/at1846s/at1846s.c',
                               'drivers/rf/subaudio/subaudio.c','drivers/input/quadrature/quadrature.c'],
                  flashAddressTest=['drivers/flash/spi_nor/spi_nor.c'],stockSlotTest=[])
    native['fmBenchTest']=native['receiverTest']+['boards/hd2/fm_tx.c']
    native['sessionPowerTest']=['-DBUILTIN_SESSION_POWER=1','-DBUILTIN_FM_HZ=462637500u',
        '-DBUILTIN_FM_LABEL="FM 462.6375"', '-Wno-unused-parameter', 'core/codeplug/codeplug.c',
        'core/codeplug/codeplug_kv.c','core/codeplug/codeplug_tag.c','core/codeplug/dmr_iddb.c',
        'core/storage/storage.c','-lm']
    if not backup:
        del native['stockSlotTest']
        print('Skipping stockSlotTest without private inputs',flush=True)
    for name,extra in native.items():
        if name=='fmBenchTest':
            for version in (16,17,18,19):
                subprocess.run(flags+[f'{board}/tests/{name}.c',*extra,f'-DHD2_TEST{version}=1','-o',name],check=True)
                subprocess.run(['./'+name],check=True)
            continue
        if name == 'sessionPowerTest':
            subprocess.run(flags+[f'{board}/tests/{name}.c', '-DBUILTIN_DMR_ID=11235', *extra, '-o', name], check=True)
            subprocess.run(['./'+name], check=True)
        subprocess.run(flags+[f'{board}/tests/{name}.c',*extra,'-o',name],check=True)
        if name=='stockSlotTest':
            for filename in ['application-only.bin','storage-offline.bin']:
                print('Checking',filename,flush=True)
                subprocess.run(['./'+name,backup,SRC/'verified/hd2-layout'/filename],check=True)
        else:
            subprocess.run(['./'+name],check=True)
    path=pathlib.Path('tests/host')
    result=subprocess.run(['make','-j6',*TESTS],cwd=path,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    if result.returncode:
        raise RuntimeError(result.stdout.decode(errors='replace')[-1800:])
    for name in TESTS:
        result=subprocess.run(['./'+name],cwd=path,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        if result.returncode:
            raise RuntimeError(name+' failed\n'+result.stdout.decode(errors='replace')[-1500:])
        print('PASS',name,flush=True)
    print(len(TESTS),'upstream suites and',len(native),'HD2 suites passed')


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--program-backup',type=pathlib.Path)
    a=p.parse_args()
    backup=a.program_backup.resolve(strict=True) if a.program_backup else None
    with tempfile.TemporaryDirectory(prefix='hd2-host-') as tmp:
        before=pathlib.Path.cwd()
        try:
            os.chdir(tmp)
            unpack()
            verify(backup)
        finally:
            os.chdir(before)
