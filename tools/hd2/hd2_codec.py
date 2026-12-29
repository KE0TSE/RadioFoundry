# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Offline identity check for the HD2 V2.1.3 GPS stock voice windows. No codec output."""
import hashlib
import json
from pathlib import Path
import struct
import zlib

CODE, LENGTH, RUN = 0x8ae20, 77820, 0x1c64c
TABLE, TABLE_LEN, TABLE_RAM = 0x6f5d8, 11600, 0x18001068
CODE_HASH = '8e8108f5ab84ae2721bd0e6fa2df3439657ac1f2a24b6dba362acbf3badecd14'
REFERENCE = '3f3b8740df14c81b44f53f984e4e570a609ec467233341729157f5c176cc3c15'
TABLE_HASH = 'e1e435822471894c437048396f2ea96bea5803acc08446b8f1073714978e219e'
EXTRA = (0x16b0,0x16b4,0x19a4,0x1c9c,0x1de8,0x1dec,0x2678,0xa6fc,0xab78,0xab8c,0x1117c,0x12ff8)
ENTRIES = ('decode','encode','dec_init','dec_set','enc_init','enc_set','fec_init')
WINDOWS = ((TABLE, TABLE_LEN), (CODE, LENGTH))


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def audit(program, application):
    """Normalize a private RAM copy to the reference addresses and require exact identity."""
    m = json.loads((Path(__file__).resolve().parents[2]/'tools/rfoundry/rfoundry/codec_maps/rt10/rt10-112.json').read_bytes())
    require(m['profile']=='rt10-112' and m['code']['sha256']==REFERENCE, 'Wrong reference map')
    require(not m['islands'] and not m['outside_refs'], 'Unsupported reference layout')
    code = program[CODE:CODE+LENGTH]
    tables = program[TABLE:TABLE+TABLE_LEN]
    require(digest(code)==CODE_HASH and digest(tables)==TABLE_HASH, 'HD2 stock voice data changed')
    require(m['table_windows'][0]['sha256']==TABLE_HASH, 'Wrong reference table')
    work = bytearray(code)
    known = set()
    rels = []
    for group, field, here, old in [('self_refs','value',RUN,m['code']['run']),
                                     ('table_refs','target',TABLE_RAM,m['table_windows'][0]['run'])]:
        for ref in m[group]:
            off = int(ref['off'],0)
            require(ref['kind']=='word' and not off%4 and off not in known, 'Invalid map')
            known.add(off)
            value = int(ref[field],0)
            require(struct.unpack_from('<I',code,off)[0]==value+here-int(old,0), 'Inconsistent pointer')
            struct.pack_into('<I',work,off,value)
            if group=='self_refs':
                rels.append(off)
    require(len(rels)==3 and len(known)==72, 'Incomplete map')
    # Additional data pointers outside the reference map's reachable table sites.
    # Only used for identity checking. The live tables stay at the original HD2 RAM address.
    for off in EXTRA:
        val = struct.unpack_from('<I',code,off)[0]
        require(off not in known and TABLE_RAM<=val<TABLE_RAM+TABLE_LEN,'Invalid table word')
        struct.pack_into('<I',work,off,val-TABLE_RAM+int(m['table_windows'][0]['run'],0))
    require(digest(work)==REFERENCE,'HD2 differs from RT10 beyond relocation')
    start = 0xd000+len(application)-140
    require(((start+140+4095)&~4095) <= (TABLE&~4095), 'Write would touch stock tables')
    ep = [int(m['entries'][k],0) for k in ENTRIES]
    reloc = struct.pack('<3I',*rels)
    crc = zlib.crc32(reloc,zlib.crc32(tables,zlib.crc32(code)))
    expected = struct.pack('<19I52x',0x43524444,2,CODE-start,LENGTH,RUN,TABLE-start,TABLE_LEN,TABLE_RAM,
                           *ep,213,crc,128,len(rels))+reloc
    require(application[-140:]==expected, 'Bad linked slot metadata')
    return dict(profile='hd2-213', reference=m['profile'], normalized_sha256=REFERENCE,
                code_offset=hex(CODE), table_offset=hex(TABLE), table_bytes=TABLE_LEN,
                code_bytes=LENGTH, metadata_offset=hex(start), metadata_bytes=140,
                runtime_relocations=3, table_references=81, stock_bytes_in_application=0)


if __name__=='__main__':
    from hd2_trial_tool import inputs, root
    print(json.dumps(audit(inputs(False)[0], (root/'verified/hd2-layout/application-only.bin').read_bytes()),indent=2))
