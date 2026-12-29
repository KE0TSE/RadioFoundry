# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Package and test both verified local images without accessing a radio or network."""
from pathlib import Path
import argparse
import hashlib
import zipfile
from verify_backup import verify


def package(folder):
    hashes = verify(folder)
    paths = ['program.bin', 'program.json', 'data.bin', 'data.json']
    paths += ['verify_backup.py', 'README.md', 'SHA256SUMS.txt']
    for name in ('verify_backup.py','README.md'):
        src = Path(__file__).resolve().with_name(name)
        with (folder / name).open('xb') as f:
            f.write(src.read_bytes())
    with (folder / 'SHA256SUMS.txt').open('x', encoding='ascii') as f:
        f.write('\n'.join(hashes)+'\n')
    bundle = folder / 'HD2-V2-GPS-stock-arrays.zip'
    with zipfile.ZipFile(bundle, 'x', compression=zipfile.ZIP_DEFLATED, compresslevel=8) as archive:
        for name in paths:
            archive.write(folder/name, name)
    with zipfile.ZipFile(bundle) as archive:
        if archive.namelist()!=paths or archive.testzip() is not None:
            raise IOError('Archive validation failed')
        for name in paths:
            if archive.read(name)!=(folder/name).read_bytes():
                raise IOError('Archive differs for '+name)
    print(*hashes,sep='\n')
    print('ZIP',bundle.stat().st_size,hashlib.sha256(bundle.read_bytes()).hexdigest())


if __name__ == '__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('folder', type=Path)
    package(p.parse_args().folder)
