# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Model only. No physical port or install mode. Rehearse the larger application boundary."""
from pathlib import Path
import json
from unittest.mock import patch
import hd2_app as app
from test_hd2_app import Application

def main():
    draft = Path(__file__).resolve().parent / 'verified/hd2-draft'
    image = (draft / 'tx-zero-profile.fixture').read_bytes()
    meta = json.loads((draft / 'tx-layout.json').read_bytes())
    assert app.layout.BASE + app.APP + len(image) == int(meta['end_exclusive'], 16)
    end = (app.APP + len(image) + app.S - 1) // app.S * app.S
    assert app.APP < end <= 0x6f000
    bench = Application()
    bench.setUp()
    assert isinstance(bench.device.images, dict)
    bench.data = image
    app.hd2_codec.audit(bench.stock, image)
    sectors = range(app.APP, end, app.S)
    with patch.multiple(app, SIZE=len(image), END=end, DIGEST=app.digest(image),
                        ALL=sectors, BODY=sectors[1:]):
        bench.run_mode('install')
        raw = bench.device.images[app.MEM]
        assert raw[:app.APP] == bench.stock[:app.APP]
        assert raw[app.APP:end] == image.ljust(end-app.APP, b'\xff')
        assert raw[end:] == bench.stock[end:]
        bench.run_mode('restore')
        assert bench.device.images[app.MEM] == bench.stock
    print(f'{len(sectors)} sectors, first untouched {end:#x}, simulated install and exact restore passed')

if __name__ == '__main__':
    main()
