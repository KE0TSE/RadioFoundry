# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Validate this HD2's saved files offline. Uses only Python's standard library."""
import argparse
import hashlib
import json
from pathlib import Path


def verify_capture(folder, *, program_only=False):
    """Validate acquisition integrity independently of the version found in the capture."""
    checks = [('program', 'c84015', 2 << 20), ('data', 'ef4020', 64 << 20)]
    if program_only:
        checks = checks[:1]
    results = []
    for name, chip, size in checks:
        path = folder / (name+'.bin')
        meta = json.loads(path.with_suffix('.json').read_text(encoding='utf-8'))
        if meta['chip'] != chip or meta['size'] != size or path.stat().st_size != size:
            raise ValueError(f'Incorrect chip or file length for {name}')
        digest = hashlib.sha256()
        quarters = []
        with path.open('rb') as fp:
            for _ in range(4):
                part = fp.read(size//4)
                digest.update(part)
                quarters.append(hashlib.sha256(part).hexdigest())
        if meta['sha256'] != digest.hexdigest() or quarters != meta['quarter_hashes']:
            raise ValueError(f'File checks failed for {name}')
        if quarters[:2] == quarters[2:] or meta['distinct_block_crcs'] < 4:
            raise ValueError(f'Unexpected repetition in {name}')
        results.append(f'{digest.hexdigest()}  {path.name}')
    return results


def verify(folder):
    results = verify_capture(folder)
    content = (folder / 'program.bin').read_bytes()
    if content[:8] != bytes.fromhex('7468640c00100003'):
        raise ValueError('Unknown boot header')
    if not content[0xc008:].startswith(b'HD-GPS-HD2PA-C7000-V2.1.3-GPS.bin'):
        raise ValueError('Unexpected firmware version')
    return results


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('folder', type=Path, nargs='?', default=Path(__file__).resolve().parent)
    for line in verify(p.parse_args().folder):
        print(line)
