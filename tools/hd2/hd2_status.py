# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 jonmead
"""Read the running HD2 bench app. No boot commands, key events or settings changes."""
import argparse
import json
import sys
import time
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import rfoundry_debug as rd

# Keep positions, call contents and station identifiers out of reports.
FIELDS = {
    'board','uptime_ms','display','ms','state','screen','mode','tx','rx','tasks.heap_min_free',
    'board.fm_policy','board.fm_gain','board.fm_step',
    'dmr.built','dmr.active','dmr.codec','dmr.modem_voice','dmr.killed','voice.rx_frames',
    'dmr.hear_all','dmr.hear_all_latch','voice.rx_in','voice.rx_concealed','voice.rx_silence',
    'dmr.modem_stalls','dmr.modem_fault','dmr.modem_recovers','call.rx_calls','call.rx_calls_played',
    'call.rx_voice_bursts','call.rx_lost_frames','voice.rx_bad','voice.rx_lost','voice.rx_underruns',
    'p25.built','p25.on','p25.fit','p25.rx','p25.played','p25.rx_nac','p25.run.rx_nac',
    'p25.begins','p25.begin_fails','p25.mem_lent','p25.rx_chunks','p25.units','p25.rx_calls',
    'p25.voice','p25.voice_bad','p25v.built','p25v.in','p25v.frames','p25v.bad','p25v.concealed',
    'p25v.calls','p25v.overflows','p25v.underruns','p25.rx_work_us','p25.rx_span_us',
    'pos.gps_present','pos.gps_on','pos.gps_nmea','pos.gps_baud','pos.gps_heard','pos.gps_fix',
    'pos.gps_sats','pos.age_s','pos.src','input.encoder_total',
}
SECTIONS = ('core','link','board','dmr','dmr_stats','p25','aprs_set','aprs','tasks')


def sample(debug):
    data = debug.version()
    if data.get('board') != 'HD2-V2-GPS':
        raise ValueError('Expected HD2-V2-GPS. No further requests sent.')
    missed = []
    for section in SECTIONS:
        try:
            data.update(debug.view([section]))
        except rd.DebugLinkError:
            missed.append(section)
    report = {k:v for k,v in data.items() if k in FIELDS or k.startswith(('board.rf_', 'board.audio_',
              'board.gps_', 'board.dmr_', 'board.tx_', 'board.rx_', 'board.battery_adc', 'input.enc_'))}
    if missed:
        report['unavailable'] = missed
    return report


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--read',action='store_true',help='Read the running radio, otherwise show usage only')
    p.add_argument('--port',default='COM4',help='CH340 serial port (default: %(default)s)')
    p.add_argument('--seconds',type=int,default=0,choices=range(0,601),metavar='0..600')
    p.add_argument('--save',type=Path,help='Create a new JSON lines file')
    a = p.parse_args()
    if not a.read:
        p.print_help()
        return
    if rd.serial is None:
        p.error('Install pyserial to read the radio')
    if not any((d.device,d.vid,d.pid)==(a.port,0x1a86,0x7523) for d in rd.list_ports.comports()):
        p.error(f'Expected CH340 on {a.port}')
    port = rd.serial.Serial(baudrate=115200,timeout=.05,write_timeout=.5)
    port.dtr=port.rts=False
    port.port=a.port
    output = a.save.open('x',encoding='utf8') if a.save else None
    try:
        with port:
            debug=rd.DebugLink(a.port,timeout=1.25,s=port)
            end=time.monotonic()+a.seconds
            while True:
                row=json.dumps(sample(debug),sort_keys=True)
                print(row,flush=True)
                if output:
                    print(row,file=output,flush=True)
                remaining=end-time.monotonic()
                if remaining<=0:
                    break
                time.sleep(min(2,remaining))
    finally:
        if output:
            output.close()


if __name__=='__main__':
    main()
