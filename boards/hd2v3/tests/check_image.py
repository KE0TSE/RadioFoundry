# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 MM ComTech
"""Check the finished full image (make -C boards/hd2v3 image-check): where it lies, what it may not contain, who may
write the RF chip, and its sizes against the radio's limits. Usage: check_image.py CSKY_PREFIX ELF BIN [off|on|aprs|air] [FEATURE...], the
image's HD2_TX, then what else it has (hotspot sfr ars emergency trunk net): each of those must be there if named and absent if not. off has no transmitter, on the code of tx_full.c, the shared DMR transmitter behind the board's gate and the codec's
encoder. aprs is on with HD2_APRS_TX=on: the packet's key-up and the modem's FM transmitter too. air adds continuous digital voice."""
import re
import subprocess
import sys
from pathlib import Path

ENTRY, CHIP_END = 0x0300D000, 0x03200000
RAM, RAM_END = 0x00010000, 0x00058000
TESTED_END = 0x030EC000  # the end of the area written and restored on the radio (spec 7.13)
STOCK_BYTES = 909708  # the stock application, the largest image the bootloader is known to have taken


def require(condition, message):
    if not condition:
        raise SystemExit(f'image check: {message}')


prefix, elf, image = sys.argv[1], sys.argv[2], Path(sys.argv[3]).read_bytes()
profile = sys.argv[4] if len(sys.argv) > 4 else 'off'
require(profile in ('off', 'on', 'aprs', 'air'), f'profile {profile}')
transmit = profile != 'off'
air = profile == 'air'
features = set(sys.argv[5:])
require(features <= {'hotspot', 'sfr', 'ars', 'emergency', 'trunk', 'net'}, f'features {features}')
packets = air or profile == 'aprs'


def tool(name, *args):
    return subprocess.run([prefix + name, *args, elf], check=True, capture_output=True, text=True).stdout


symbols = {}
for line in tool('nm').splitlines():
    fields = line.split()
    if len(fields) == 3:
        symbols.setdefault(fields[2], []).append(int(fields[0], 16))


def at(name):
    require(len(symbols.get(name, ())) == 1, f'{name}: expected once, found {len(symbols.get(name, ()))}')
    return symbols[name][0]


# Place: every loaded byte in our part of the flash, every run address there or in main RAM
require(at('Reset_Handler') == ENTRY, 'the entry is not the first byte of the application')
loaded = 0
for m in re.finditer(r'^\s*LOAD\s+(\S+) (\S+) (\S+) (\S+) (\S+)', tool('readelf', '-lW'), re.M):
    _, run, load, stored, size = (int(x, 16) for x in m.groups())
    if stored:
        require(ENTRY <= load and load + stored <= CHIP_END, f'load address {load:#x}')
        loaded = max(loaded, load + stored - ENTRY)
    if size:
        require(ENTRY <= run and run + size <= CHIP_END or RAM <= run and run + size <= RAM_END, f'run address {run:#x}')
require(len(image) == at('__image_end') - ENTRY == loaded, 'the .bin is not the loaded image')
require(len(image) <= STOCK_BYTES, f'{len(image)} bytes: larger than the stock application')
require(image[:4] != b'\xff' * 4, 'no code at the entry')
require(RAM <= at('board_rf_safe') < RAM_END and RAM <= at('hrc_clock_init') < RAM_END, 'code that must run from RAM')
require(at('__stack_top') < RAM_END, 'stack')

# DMR receive is there. Nothing that transmits, drives DAC channel B, opens the program flash or takes register commands
# from the cable. The codec's host is there, without its encoder and without a codec
for name in ('hrc7000_dmr_isr_sys', 'hrc7000_dmr_isr_timeslot', 'hrc7000_dmr_enter', 'hrc_dmr', 'hd2_rf_tune_dmr', 'hd2_diag_line',
             'hrc_vocoder', 'hd2_vocoder', 'hd2_pcm'):
    at(name)
banned = re.compile(r'^(hrc7000_fm_tx|hrc7000_dmr_(tx_|set_embedded|set_burst)|hrc7000_air_tx|hrc7000_bs_|'
                    r'hrc7000_codec_dac_to_tx|hrc_dac_b_power|hrc_modem_analog_init|hrc_audio_pcm_tx_gate|'
                    r'apc_|at1846s_set_tx_tone|at1846s_tx_tail|enter_stub|stub_|debuglink_|dl_mem|enc_start$|encode_run$|imbe_enc|mbe_est|'
                    r'hrc_rfburst|hrc_afsk|hotspot_(init|task|poll)|i2c_gpio_recover|hd2_weather|hd2_v3_)')
# The transmitting build's own, and the tone selector
TRANSMITTER = {'hd2_tx_start', 'hd2_tx_stop', 'hd2_tx_poll', 'hd2_tx_power_off', 'hd2_rf_carrier', 'hd2_rf_transmitting', 'hd2_cal_power',
           'pa_drive', 'pa_power', 'raise', 'guard', 'kill', 'ramp'}
if transmit:
    for name in TRANSMITTER - {'raise', 'ramp', 'kill', 'guard'}:
        at(name)
else:
    require(not any(n in symbols for n in TRANSMITTER) and not any(n.startswith('hd2_tx') for n in symbols),
            'transmitter code in the image')
DMR_TX = re.compile(r'hrc7000_dmr_(tx_|set_embedded|set_burst)|hrc_rfburst|hrc_audio_pcm_tx_gate$|enc_start$|encode_run$')
DMR_GATE = {'hd2_tx_start_dmr', 'hd2_tx_may_begin', 'hd2_dmr', 'hd2_burst', 'hd2_rf_dmr_begin', 'hd2_rf_burst_on', 'hd2_rf_burst_off',
            'hd2_dmr_levels', 'gate_begin', 'gate_queue', 'hd2_rf_voice_words', 'hd2_dmr_by_user'}
if transmit:
    for name in DMR_GATE | {'hrc_rfburst_arm', 'enc_flags'}:
        at(name)
else:
    require(not DMR_GATE & set(symbols), 'the DMR transmitter in the image')
# The packet's own: only in its profile, and there each once
PACKET = {'hd2_tx_start_packet', 'hd2_key_packet', 'hd2_rf_packet', 'hd2_packet_modem_on', 'hd2_packet_modem_off', 'tones_route', 'tones_key',
          'tones_start', 'hrc_afsk', 'hrc_afsk_attach', 'hrc_afsk_modem_tx', 'hrc7000_fm_tx', 'hrc7000_codec_dac_to_tx'}
# Tones within an FM voice transmission, on the packet's route: the same profile only
TONES = {'hrc_afsk_tone', 'hd2_tx_tone', 'hd2_tx_tone_ready', 'hd2_rf_voice_deviation', 'hd2_tx_burst', 'hd2_tx_burst_stop', 'hd2_tx_tail', 'hd2_rf_voice_tail'}
PACKET_MORE = {'hrc_afsk_modem_fm', 'hrc7000_fm_tx_dev_coef'}	# may be there
if packets:
    for name in PACKET | TONES:
        at(name)
    # A tone never keys: no call from its code to a key-up, the drive or the chip's transmit state
    for name in ('hd2_tx_tone', 'hrc_afsk_tone', 'hd2_rf_voice_deviation', 'hd2_tx_burst', 'hd2_tx_tail', 'hd2_rf_voice_tail'):
        calls = set(re.findall(r'<([\w.]+)>\s*$', tool('objdump', '-d', '--no-show-raw-insn', f'--disassemble={name}'), re.M))
        require(not calls & {'attempt', 'key_up', 'ramp', 'pa_drive', 'pa_power', 'hd2_tx_start', 'hd2_key_packet', 'hd2_tx_start_packet',
                             'hd2_rf_carrier', 'hd2_rf_packet', 'hd2_rf_burst_on', 'at1846s_set_state'}, f'{name} can key: {calls}')
else:
    require(not (PACKET | TONES | {'hrc_audio_pcm_ring_tones'}) & set(symbols), 'the packet transmitter in the image')
if air:
    for name in ('hd2_air', 'voice_begin', 'hd2_tx_air_ready', 'hrc7000_air_tx_begin', 'hrc7000_air_tx_queue'):
        at(name)
    at('imbe_enc_frame')
else:
    require('hd2_air' not in symbols, 'continuous voice in another profile')
# What transmits by itself, by the code that only it brings
FEATURES = {'hotspot': ('hotspot_poll', 'hotspot_init', 'radio_hs_ops'), 'sfr': ('radio_sfr_start', 'sfrRunnerPoll'),
            'ars': ('lrrpDecodeRequest',), 'trunk': ('radio_trunk_sending',), 'net': ('hostlink_ppp_begin', 'kiss_tcp_start', 'aprsis_start', 'aprs_igate_is_to_rf')}
# emergency has none: the alert that is heard and the user's settings are in every image. test_full.c covers its gate
for feature, names in FEATURES.items():
    for name in names:
        require((name in symbols) == (feature in features), f"{name}: {'missing' if feature in features else 'in an image without ' + feature}")
roles = features & {'hotspot', 'sfr'}
for name in ('hd2_tx_arm', 'hd2_tx_role_begin', 'hd2_tx_role_start'):
    require((name in symbols) == bool(roles), f'{name} does not fit {features}')
found = sorted(n for n in symbols if banned.match(n) and not ('hotspot' in features and re.match(r'hotspot_(init|poll)$', n)) and
               not (air and n.startswith(('hrc7000_air_tx', 'imbe_enc', 'mbe_est'))) and not (transmit and (n == 'at1846s_set_tx_tone' or DMR_TX.match(n))) and
               not (packets and (n in PACKET | PACKET_MORE | TONES or n.startswith('debuglink_') or n == 'dl_mem_allowed')))	# READ_MEM's windows
require(not found, 'must not be in the image: ' + ', '.join(found))
# The trial's debug link reads the chip's registers and pins and never writes them: no memory or pin commands, and the
# register hook stores once, the value read
if packets:
    require('debuglink_cmd_mem' not in symbols, 'memory and pin writes')
    hook = tool('objdump', '-d', '--no-show-raw-insn', '--disassemble=reg')
    require(len(symbols.get('reg', ())) == 1 and len(re.findall(r'\tst\.\w+\s+\w+, \((?!r14|sp)', hook)) == 1, 'the register hook writes')
# The tocall names a radio only where one is sent
require((b'APRDFH' in image) == packets and (b'APRDF0' not in image or not packets), 'the APRS tocall')
# The transmission's guard is timer 4 (tx_full.c). The platform's symbol timer would take its interrupt
require('hrc_symbol_timer_start' not in symbols, 'a second user of the guard timer')
SLOT, SLOT_END, RUN, RUN_END = (at(f'__codec_{n}') for n in ('slot', 'slot_end', 'run_lo', 'run_hi'))
require(ENTRY + len(image) <= SLOT < SLOT_END <= TESTED_END, 'the image reaches into the codec slot')
require(SLOT_END - SLOT >= 0x156B4 and RUN_END - RUN >= 0x1294C, 'the codec does not fit (spec 7.13)')
require(at('__stack_top') <= RUN < RUN_END <= RAM_END, "memory reaches into the codec's window")
CODEC_SIG = bytes.fromhex('d8142515cd76c774')  # how every build of this codec starts (tools/hrc7000_codec.py)
# The host compares its codec's first two words with the signature: that one copy sits in its own code, and no more
signed = [ENTRY + m.start() for m in re.finditer(re.escape(CODEC_SIG), image)]
# Local names can repeat, e.g. the GPS presence flag and the codec presence function.
owners = [max((a, n) for n, addresses in symbols.items() for a in addresses
              if a <= i and not n.startswith('$'))[1] for i in signed]
require(owners in ([], ['present'], ['load']), f'codec bytes in the image: {owners}')
# Nor a finished slot: its header's magic, then version 2
require(bytes.fromhex('4444524302000000') not in image, 'a codec slot in the image')


# One way to the RF chip: only locked_write sends to it, and only read_reg reads it. The broadcast receiver on the same bus has
# two functions of its own, tuner_write and tuner_read. They can name no other address than its 0x11, and the RF chip's isn't in them
callers = {'i2c_gpio_write': set(), 'i2c_gpio_write_read': set()}
literals = {}
bias_code = {'af_bias_on': [], 'af_bias_off': []}
pa_code = {'pa_drive': [], 'pa_power': []}
dac_users = set()  # the DACs' block, 0x140F0000: named by the upper half of its address
function = None
for line in tool('objdump', '-d', '--no-show-raw-insn').splitlines():
    head = re.match(r'^[0-9a-f]+ <([^>]+)>:$', line)
    if head:
        function = head.group(1)
        continue
    if re.search(r'\bmovih\s+\w+, 5135\b|0x140f[0-9a-f]{4}\b', line):
        dac_users.add(function)
    for code in (bias_code, pa_code):
        if function in code and '\t' in line:
            code[function].append(re.sub(r'\s+', ' ', line.split('\t', 1)[1].split('//')[0].strip()))
    for name in callers:
        if re.search(r'<%s>' % name, line) and function != name:
            callers[name].add(function)
# A call through a literal shows as its address: count those too
for name, users in callers.items():
    word = at(name).to_bytes(4, 'little')
    literals[name] = [i for i in range(0, len(image) - 3, 4) if image[i:i + 4] == word]
tuner = {'tuner_write', 'tuner_read'} & set(symbols)
require(tuner in (set(), {'tuner_write', 'tuner_read'}), f'half a broadcast receiver: {tuner}')
for name in tuner:
    code = re.sub(r'[ \t]+', ' ', tool('objdump', '-d', '--no-show-raw-insn', f'--disassemble={name}'))
    require(len(re.findall(r'\bmovi r1, 17\b', code)) == 1 and not re.search(r'\b(movi|mov|lsli|addi) r1, (?!17\b)', code) and
            len(re.findall(r'<i2c_gpio_write(_read)?>', code)) == 1, f'{name}: the address is not the broadcast receiver\'s alone')
require(callers['i2c_gpio_write'] - tuner <= {'locked_write'}, f"RF writes from {callers['i2c_gpio_write']}")
require(callers['i2c_gpio_write_read'] - tuner <= {'read_reg'}, f"RF reads from {callers['i2c_gpio_write_read']}")
for name, only in (('i2c_gpio_write', 'locked_write'), ('i2c_gpio_write_read', 'read_reg')):
    require(callers[name] or literals[name], f'{name}: no caller found')
    for i in literals[name]:
        address = ENTRY + i
        owner = max((a[0], n) for n, a in symbols.items() if a[0] <= address and not n.startswith('$'))[1]
        require(owner == only or (owner in tuner and name == {'tuner_write': 'i2c_gpio_write', 'tuner_read': 'i2c_gpio_write_read'}[owner]),
                f'{name} is reachable from {owner}')

# The PA drive is DAC channel B. Only the safe state, which switches it off, and the modem's bias on channel C touch the DACs
require(dac_users == {'board_rf_safe', 'af_bias_on', 'af_bias_off'} | (set(pa_code) if transmit else set()),
        f'the DACs are used by {dac_users}')
if transmit:
    # pa_drive stores to channel B once, right after the ceiling: 2129 is 52 % of 4095, and the smaller of the two is stored
    code = pa_code['pa_drive']
    stores = [i for i, op in enumerate(code) if op.startswith('st.')]
    require(len(stores) == 1, f'pa_drive: {len(stores)} stores')
    last = ' ; '.join(code[stores[0] - 4:stores[0] + 1])
    require(re.fullmatch(r'movi (r\d+), 2129 ; cmphs \1, (r\d+) ; incf \2, \1, 0 ; movih (r\d+), 5135 ; st\.w \2, \(\3, 0xc\)', last),
            f'pa_drive: the ceiling is not where it was: {last}')
    # and nothing jumps past it
    targets = [int(op.split()[-1], 16) for op in code if re.match(r'(b|j)\w* .*0x', op)]
    start = at('pa_drive')
    lines = [int(m[1], 16) for m in re.finditer(r'^\s*([0-9a-f]+):\t', tool('objdump', '-d', '--no-show-raw-insn', '--disassemble=pa_drive'), re.M)]
    place = lines[stores[0]]
    require(all(t > place for t in targets), 'pa_drive: a jump to the store')
    # pa_power never touches channel B's level
    require(not any(re.match(r'st\.w .*, 0xc\)', op) for op in pa_code['pa_power']), "pa_power writes channel B's level")
# Follow the constants in the bias code's registers: every store to the DACs is a known one. PD_CTRL (0) always with channel B's
# power-down bit, PD_MODE_EN (4), channel C's level (0x10). Channel B's level (0xc) never
for function, code in bias_code.items():
    known, stores = {}, []
    for op in code:
        m = re.match(r'([a-z][\w.]*)(?:\s+(\w+)(?:, \(?(\w+)(?:, (\w+)\))?)?)?', op)
        if not m or m[1] in ('rts', 'psrclr', 'mtcr'):
            continue
        name, reg, source, offset = m.groups()
        require(re.match(r'(b|j)', name) is None or name in ('bclri', 'bseti', 'bic'), f'{function} branches: {op}')
        if name.startswith('st'):
            base = known.get(source)
            require(name.startswith('st.') and offset is not None and base is not None, f'{function}: {op}')
            if base >> 16 == 0x140F:
                stores.append(base + int(offset, 16) - 0x140F0000)
                require(name == 'st.w' and stores[-1] in (0, 4, 0x10), f'{function} writes DAC register {stores[-1]:#x}')
                require(stores[-1] != 0 or (known.get(reg) or 0) & 2, f'{function} powers channel B')
        elif name in ('movi', 'movih', 'lrw') and re.match(r'(0x[0-9a-f]+|\d+)$', source):
            known[reg] = int(source, 0) << (16 if name == 'movih' else 0)
        elif name == 'lsli' and known.get(source) is not None:
            known[reg] = known[source] << int(op.split(',')[2], 0)
        else:
            known[reg] = None
    require(sorted(stores) == ([0, 4, 0x10] if function == 'af_bias_on' else [0, 0x10]), f'{function}: DAC stores {stores}')
# Two instructions side by side can look like one: "bnez; addi r14, r14, 60" does. Literals show as .long
starts = {int(m[1], 16) for m in re.finditer(r'^\s*([0-9a-f]+):\t(?!\.long)', tool('objdump', '-d', '--no-show-raw-insn'), re.M)}
require(not any(image[i + 2:i + 4] == b'\x0f\x14' and image[i + 1] == 0 and ENTRY + i + 2 not in starts
                for i in range(0, len(image) - 3, 4)), "a DAC register's address in a table")

# The Bluetooth module's supply, key and sound (spec 7.22): only in the APRS trial
require(packets or not any(n.startswith('hd2_bt') for n in symbols), 'the Bluetooth module')

ram = at('__rtos_heap_end') - RAM
print(f'Full image: {len(image)} bytes at {ENTRY:#010x} ({len(image) * 100 // STOCK_BYTES} % of the stock '
      f'application), {ram} of {RUN - RAM} bytes of RAM. '
      f'{SLOT - ENTRY - len(image)} free before the codec slot. DMR, P25, NXDN and YSF receive, codec host, one RF write path, {"FM AND DMR TRANSMITTER, up to 52 % drive, codec encoder" if transmit else "no transmitter, no encoder"}, '
      f'{"P25, YSF and NXDN voice TX, " if air else ""}{"APRS PACKETS ON FM, debug link without register writes, no codec bytes or stub" if packets else "no codec bytes, stub or debug link"}, features: {" ".join(sorted(features)) or "none"}')
