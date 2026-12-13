<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->

# Paging: two-tone and QCII

Two-tone sequential paging on a channel the radio is listening to, and sending a page from the radio. Optional and
off by default: nothing pages until a channel is programmed in the CPS.

Code: `core/radio/pager.c` (the plan, the record, the decoder, the alert), `core/radio/pager.h`, host test
`tests/host/pagerTest.c`.

**Built:** everything, end to end. The plan, the record, the decoder, the alert's timing and the steps a page is keyed
with; the decoder fed from the DMR/NXDN and P25 voice paths (2.1) and, on an FM channel, from the receiver's own audio
through the board's FM receive path (2.2, `core/radio/fm_audio.c`); the CPS's **Paging** tab with the channel's Pager
row and the alert sound (3); the two minute flashing screen (5); and the menu's page send with its two confirmations
(6), with the radio's Pager entry always in the menu. **Next:** the digital paging standards that ride a mode's own
signalling (2.3).

## 1. What a page is

A paging tone is a single audio tone of a fixed pitch, sent for a measured time, in sequence: tone A, then tone B.
A pager opens on the pair, and on the timing. The scheme is the same one Motorola's Minitor and every two-tone
pager on a fire or EMS channel uses, so a page the radio hears is a page a pager beside it hears.

| | |
|---|---|
| Tone A | 0.25 s to about 2 s, most often 1.0 s |
| Gap | none (the two tones follow) |
| Tone B | 3.0 s for an individual page, 8 s for a group call |
| Pitches | 288.5 Hz to 2468.2 Hz, from the QCII plan (4) |

A page is heard inside a transmission: the tones are the first thing said, and the voice follows. So the decoder
watches the channel's received audio the whole time the channel is open, not only its start.

## 2. Where the decoder gets its audio

The tones live in the voice band, so there is one decoder and every mode feeds it the audio it already produces:

| Mode | Where the block comes from | State |
|---|---|---|
| DMR | `ambeVoiceAudioBlock` (`core/dmr/ambe/ambeVoice.c`), the 20 ms block the vocoder decoded for the speaker | built |
| NXDN | the same function (NXDN voice is the DMR vocoder's) | built |
| P25 | `p25VoiceAudioBlock` (`core/p25/p25Voice.c`) | built |
| FM | the receiver's demodulated audio, where the board gives the CPU a copy of it (2.2) | built |

Each path calls `pager_audio()` only when `pager_on()`: a channel with no pager costs one branch per block.

The decoder measures each tone over 40 of its own cycles (7): long enough to tell the plan's closest tones apart
(group 3: 288.5 and 296.5 Hz, 2.7 % apart), short enough to forgive a sender that is up to 2 % off.

The length a pager was programmed with is what **this** radio sends, not what the radio that sent the page must send:
a Kenwood, a Minitor, another DM-32 or a console sends its own lengths, and 1.0 s of tone A then 2.0 s of tone B is as
common as the standard 1 s plus 3 s. So a tone counts once it has run half of its programmed length, and never less
than `PAGER_MIN_TONE_MS` (250 ms): a 3.0 s tone B that arrives as 2.0 s is still that page, while a syllable of voice
still is not. Waiting for the whole programmed length, which an earlier build did, meant a page from a radio that
sends shorter tones never completed.

### 2.1 A page in a digital call

The tones ride the call's voice. That is how a page works today on a digital channel: the radio keys the channel it
would talk on, sends the tones as the first 1-4 s of audio, and every pager and radio on the channel decodes them
from the audio it hears. No protocol work is involved, and it works across a repeater, a hotspot or the vocoder's
own gain changes, because the decoder measures a share of the block's energy rather than a level.

The vocoder does not pass a tone through: it rebuilds it from harmonics of the pitch it sends, and the pitch wanders a
few percent from one 20 ms frame to the next (a P25 Phase 1 console page measured 1754 Hz +-4 %). The tone is in its
1 % bins only part of the time. So a tone keeps running through a dropout shorter than `PAGER_RESET_MS` (300 ms); a
dropout longer than that restarts the sequence, as on FM. A tone 6 % off is still not the page (`pagerTest`'s
`test_vocoded`).

### 2.2 FM, on the DM-32

The demodulated audio reaches the CPU down one road: the HR_C7000 writes the FM audio it demodulates into two halves of
its RX RAM (0x160004E0..0x160008DF, 256 samples each) and raises system interrupt bit 14 as each fills.
`platform/hrc7000/fm_rx_audio.c` copies those halves into a ring the CPU reads with `hrc_fm_rx_read()`: 8 kHz, 16 bit,
the same audio APRS demodulates.

Paging and MDC use that path through `core/radio/fm_audio.c`, which the radio task services every poll: while the
channel is FM and has a pager or an MDC burst mode, it starts the board's FM receive audio (`board.afsk->rx_start`,
the same entry APRS uses, which also routes the FD6818's demodulated audio into the HR_C7000's ADC), drains it and
hands each block to the pager's decoder and, when built, the MDC decoder. One drain serves both decoders, so a channel
that pages and carries MDC costs one audio path.

The board's path is a single owner: APRS drains the same audio while it listens, so the radio core keeps this off while
an APRS job has the receiver (`sm->aprs_phase != APRS_RF_OFF`), and the pager's decode waits until the job is done.
That is only for the APRS frequency; an ordinary paging channel is not one APRS listens on.

The consequence of the route is the one APRS has: the receiver's analog audio path is the modem's while it is on, so an
FM channel with a pager hears the page through the HR_C7000's own FM playback, which is how the page reaches the
speaker too. A channel the operator also talks on is best left without a pager, which is why the CPS keeps paging on its
own channel.

The share of the audio the decoder wants is flat, not de-emphasized: `AUDIO_TAP_FM_RX_RAW`'s point on the boards that
have the tap (uv380, md9600). On the DM-32 the halves are the modem's own pre-de-emphasis copy, which is what QCII's
high tones want. The alternative for a future board revision is sampling the FD6818's audio output on an MCU ADC, as
`boards/md380/subtone_md380.c` does for CTCSS.

### 2.3 What this build pages, and what is paused

Two-tone sequential and QCII over the **voice path**: FM (2.2), and the digital voice paths above. On a digital channel a
page is ordinary in-band audio, so it needs no protocol work and no standard of its own.

The paging standards that ride a mode's own signalling are paused, by the project owner's decision: DMR's (a call type
and a message in the CSBK/LC), P25's (the two-tone page as a P25 data message) and NXDN's. They are a later stage; an FM
channel that pages is what this build aims to get right first.

### 2.4 Which channel's pagers listen

The decoder runs with the pagers of the channel the radio is on (`radio_sm.c`'s `pager_load`). A page set up for one
channel never opens on another channel's audio.

A P25 trunked channel hears more than its own talk group: its RX group list's, every call, and a talk group scan's.
The radio stays on that channel the whole time. So for a call on another talk group the decoder takes the pagers of
the zone's (or its scan list's) channel of the same system on that group, and no pagers when no such channel exists
(`pager_channel`). Between calls it holds the channel's own. An alert up keeps its codes: loading another group's
would end it before its two minutes (section 5).

## 3. The CPS: the Paging tab, and the channel given one

A pager is built once and given to as many channels as page with it: a fire and an EMS channel can share a
department's tone pair, and changing the pair changes every channel that uses it. So the codeplug holds a list of
pagers, not one per channel.

### 3.1 The pager records

Pager *i* (i from 0) is a record in the codeplug's settings area
([codeplug-settings.md](codeplug-settings.md) 3) at key `0x0B00 + i`, 26 bytes (version 4; a version 3 record was
twenty-two, without the encode pair, a version 2 record was fourteen, its tones C and D running tone B's length, and a
version 1 record was ten and reads as a two-tone page):

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | Flags: bit 0 on, bits 1-2 the kind (0 off, 1 two-tone, 2 QCII) |
| 1 | 1 | Tones past A minus 2: 0 = A and B, 1 = A, B and C, 2 = A, B, C and D; the other bits 0 |
| 2 | 2 | Cap code (u16): a QCII cap code 100-899; 0 = the tones in bytes 4-13. A two-tone page has none: a code found there is a leftover and is ignored (the tones win) |
| 4 | 2 | Tone A (u16, Hz x 10); 0 = no tone A (a group call: tone B alone) |
| 6 | 2 | Tone B (u16, Hz x 10) |
| 8 | 1 | Tone A length in `PAGER_LEN_UNIT` (100 ms), 25.5 s at most; 0 = the standard, 1.0 s |
| 9 | 1 | Tone B length in 100 ms; 0 = the standard, 3.0 s |
| 10 | 2 | Tone C (u16, Hz x 10), when byte 1 says the page has it |
| 12 | 2 | Tone D (u16, Hz x 10), when it says four |
| 14 | 2 | Tone A length (u16, 100 ms); 0 = byte 8's, or the standard |
| 16 | 2 | Tone B length (u16, 100 ms); 0 = byte 9's, or the standard |
| 18 | 2 | Tone C length (u16, 100 ms); 0 = tone B's length |
| 20 | 2 | Tone D length (u16, 100 ms); 0 = tone B's length |
| 22 | 2 | Encode tone 1 (u16, Hz x 10); 0 = tone A |
| 24 | 2 | Encode tone 2 (u16, Hz x 10); 0 = tone B |

**The encode pair.** A page is decoded on its tones A to D and sent with a pair of its own: bytes 22-25, added in
version 4 so a department can send one pair and listen for another, as a Kenwood's KPG splits its Encode and Decode
sections. A 0 sends the tone it stands for, so a record without them (version 3 and older) pages with the pair it
listens for, and a QCII page sends the plan's two tones for its cap code unless the pair is set.

**Each tone's length.** Every tone of a page has its own duration, 0 to 60 s (`pager.h PAGER_LEN_MAX_MS`), and the
decoder waits that long for each one in turn. The sixteen bit lengths past byte 13 are what carry a duration past the
25.5 s a single byte can: bytes 8 and 9 keep the same length in what an older firmware reads, so a codeplug still
loads there, and the editor writes both. A version 2 record has no bytes 14-21, so its tones C and D run tone B's
length, which is what a 0 in their own bytes means too.

**Two, three or four tones.** A page is a pair of tones, as a two-tone sequential page has always been, and may go on
to a third and a fourth: three tones (A-B-C) or four (A-B-D... A-B-C-D), the sequences a four-tone decoder like a
Kenwood's **Decode(2-tone 3)** and **Decode(2-tone 4)** page listens for. The radio hears them in the order the record
names them, and only that order; a page that stops early, or that reaches a tone it does not have, is not a page. What
a page *sends* stays its first two tones (section 6): the extra tones are the decoder's, and the tab gives each of the
four its duration beside the two a page keys (3.2).

The list is contiguous: the first absent record (or one whose bit 0 is clear) ends it, and the CPS keeps every key
past the list deleted. A record with a tone outside 200.0 to 3000.0 Hz, a kind this firmware does not know, or a cap
code that is not one of the plan's reads as no pager rather than as something the radio guesses at.

The names are key `0x8044`: a count of pagers, then for each a length byte and its UTF-8 name. And the channel that
uses a pager is key `0x8045`: byte n - 1 is the pager's index + 1, and 0 (or no byte) is no pager at all. A channel
whose byte names a pager the list no longer has reads as no pager, so deleting a pager in the CPS clears it
everywhere.

**A channel's several codes.** A dispatch channel pages a department's stations one after another — engine 1, medic 3,
chief 9 — and each station opens on a code of its own, so a channel may carry up to ten (`PAGER_CODES_MAX` in
`core/radio/pager.h`, and the CPS's limit too). The list is a *group*: key `0x8060 + g` (0x8060-0x809F, 64 of them, 11
bytes at `CODEPLUG_PAGER_GROUP_LEN`): a count of 1 to 10, then that many pager indexes + 1, the unused slots 0. The
channel that uses a group is key `0x804B`: byte n - 1 is the group + 1, and 0 (or no byte) leaves the channel on the
single code 0x8045 names. A group wins over 0x8045, so a channel with two codes needs no byte there; the CPS writes a
channel's one code to 0x8045 exactly as before, and two or more to a group, one group shared by the channels that carry
the same list.

The radio decodes every code of the group at once: one decoder per code, each with its own bins, all fed the same audio
(`core/radio/pager.c`). Ten codes of the plan's tones at 8 kHz are 1.4 KB of RAM and a few million multiplies a second,
which the radio task's FM audio drain carries; a code this firmware can't resolve is not armed at all, so the cost
follows the codes a channel actually has. The alert names the code that opened it, by its own pager name, because the
bank keeps the codeplug index each code was read from.

Two kinds, because the two ways people know their code:

- **Two-tone**: the two frequencies are typed in. This is what a system that publishes its tones uses.
- **QCII**: a three-digit cap code, and the plan picks both tones from it (4). This is what a Minitor is programmed
  with, so a radio and its pager are given the same number.

### 3.2 The tab

The **Paging** tab is in the CPS (`TABS` in `site/static/js/editor/app.js`), and the channel's **Pager** row is in
Mode/Channel's Channel Information for an analog (FM) channel.

**Paging** (`site/static/js/editor/paging.js`) is a tab of its own, beside Zone/Channel (2), and hidden with the
other advanced tabs, laid out as the 2-tone (Analog) page of a Kenwood's KPG is — the shape of the page, ours:

- **The pages**, on the left: No., Single Tone (a group call, one tone and no tone A), the name (16 characters),
  the 1st and 2nd tone in Hz, and 3rd and 4th where any page has them. Add, Copy and Delete under the table.
- **Encode**, on the right: the **1st and 2nd tone [Hz] the page is sent with** (the record's encode pair, bytes 22-25),
  empty sending the tones it listens for, so a page that only hears a department's pair is not made to type it twice;
  then the duration of the 1st tone [s] and of the 2nd [s] — the record's two lengths, empty being the standard 1.0 s
  and 3.0 s — with a one-tone page's single duration in place of the 2nd (KPG's "Duration of Single Tone"). A page of
  three or four tones
  has the duration of the 3rd and of the 4th beside them, 0 to 60 s each (3.1), an empty one being the 2nd tone's.
  Then the **gap time [ms]**,
  the silence between the tones, and the **first tone delay time [ms]**, the silence before the first: both are the
  radio's, keys 0x8048 and 0x8049, and every page keys with them. The lead-in is never shorter than
  `PAGER_LEAD_MS` (400 ms, `core/radio/pager.h`) even when the delay is set to 0: a page that starts its first tone
  the instant the carrier appears loses the head of tone A to the far receiver's mute opening, and a decoder that
  measures tone A (a Kenwood's 2-tone decode does) then never opens. Finally the page's **sidetone** (key 0x804A): the
  page played through the speaker as it goes out.
- **Decode**: the page's name and kind, then either the QCII cap code or the tones — how many (2, 3 or 4) and A, B, C
  and D in Hz. These are the tones the radio listens for; the two a page sends are A and B.
- The alert sound (section 5.2) and the channels that use the page.

The box under it lists the channels that use it, so a pager nobody pages with is visible as such.

The channel's own row is in Mode/Channel's Channel Information, **Pager** in its Paging group, on a channel of any
mode or kind (FM, DMR, P25, NXDN, a trunked talk group; section 2): None, one of
the tab's pagers by name, or the count of the codes it carries. It opens the list to add pagers to the channel or
take them off, ten at most, and stores only their indexes. Deleting a pager clears it from every channel that had
it, and copying one leaves those channels on the copy.

## 4. QCII: the plan

The Quik-Call II one-plus-one plan: eight tone groups of ten tones, in Hz.

| Group | Tones 1-10 |
|---|---|
| 1 | 349.0 368.5 389.0 410.8 433.7 457.9 483.5 510.5 539.0 330.5 |
| 2 | 600.9 634.5 669.9 707.3 746.8 788.5 832.5 879.0 928.1 569.1 |
| 3 | 288.5 296.5 304.7 313.0 953.7 979.9 1006.9 1034.7 1063.2 1092.4 |
| 4 | 339.6 358.6 378.6 399.8 422.1 445.7 470.5 496.8 524.6 321.7 |
| 5 | 584.8 617.4 651.9 688.3 726.8 767.4 810.2 855.5 903.2 553.9 |
| 6 | 1153.4 1185.2 1217.8 1251.4 1285.8 1321.2 1357.6 1395.0 1433.4 1122.5 |
| 10 | 1513.5 1555.2 1598.0 1642.0 1687.2 1733.7 1781.5 1830.5 1881.0 1472.9 |
| 11 | 1989.0 2043.8 2094.5 2155.6 2212.2 2271.7 2334.6 2401.0 2468.2 1930.2 |

A cap code's three digits: the first picks which group tone A and tone B come from, the second is tone A's number,
the third is tone B's number (0 is the group's tenth tone).

| First digit | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 0 |
|---|---|---|---|---|---|---|---|---|---|---|
| Tone A group | 1 | 2 | 1 | 4 | 5 | 2 | 4 | 5 | 2 | 4 |
| Tone B group | 1 | 2 | 2 | 4 | 5 | 1 | 5 | 4 | 4 | 2 |

For example 123 is group 1 both tones: 368.5 Hz then 389.0 Hz. 265 is 788.5 Hz then 746.8 Hz. 111 is 349.0 Hz
twice, which the decoder hears as one tone whose total length is A plus B.

**Group call**: tone B alone for 8 s, which a channel gets by clearing tone A. **All call** is the same thing with
tone B set to the group's tone; a pager that has that tone as its A or B opens on it.

## 5. The alert

When the pair is heard:

- The beep alert plays: three 1000 Hz beeps (180 ms each, 120 ms between), the Minitor's beep. Repeated while the
  screen flashes.
- The screen flashes red and white for **two minutes**. OKAY, or the home/clear key, ends it sooner. So does the
  radio leaving the channel (a channel change, or a scan stop that does not come back to it).
- **A scan holds still while the alert is up** (`radio_sm.c`'s `scan_service`): the page stopped the scan on its
  channel, and the two minutes are not cut short by the next stop's channel change. The stop's own timers are
  left as they are, so the sweep goes on from there when the alert ends or is cleared.
- A page heard while an alert is already up does not restart the clock: the screen is already flashing, and the
  count of those is kept (`pager_stats`' dropped).

Timing (`pager_poll` in the radio task): the alert starts the moment the radio task takes the match, and ends
`PAGER_ALERT_MS` (120 s) after it.

### 5.1 The screen

`SCR_PAGER` holds the display for the whole two minutes whatever the radio was showing:

- **Red and white, every 400 ms**, the colours fixed rather than the theme's (`ui_draw_pager`, `core/ui/ui_screens.c`):
  a dark, light or night theme flashes the same red and white. On a one bit panel the whole screen inverts instead, so
  the words on it say what it is: **PAGE** and the pager's name. The tones that opened it and the seconds left are not
  shown: which pair a pager opens on is the system's business and not the operator's, and a countdown pulls the eye off
  the words that say what the screen is.
- **OKAY, or Back (the home / clear key), clears it at once** (`ui_pager_key`, `core/ui/ui_app.c`); the two minutes
  running out clears it by itself, and so does the radio leaving the channel.
- It is pushed and popped by `ui_app_tick`, which also asks for a frame every 400 ms for the flash, so nothing else has
  to know about it.
- The alert sound plays once when the page is taken. A page heard while the alert is up does not restart the clock.

### 5.2 The alert sound

Programmed in the CPS's Paging tab and stored at `CODEPLUG_KEY_W2_PAGER_ALERT` 0x8046: a count of 1 to 3 tones, then
each tone's frequency (u16 LE, Hz) and length (u16 LE, ms), `PAGER_ALERT_REC_LEN` bytes at most. A frequency of 200 to
3000 Hz, a length of 50 to 1500 ms and 2.5 s for the three together. An absent record, or one this firmware can't play,
is the build's own three beeps (1000 Hz and 1200 Hz, as `pager_alert_steps`). One sound for the radio, not one per
pager: it is the radio's alert, not the pager's.

## 6. Sending a page

The hub's last entry is **Pager** (option 8 on a radio with seven, 9 where Last caller is): the pagers the Paging tab
built, each with its tones, one sent on the channel the radio is on.

**Two presses before anything goes out** (`ps_select`, `core/ui/ui_menus.c`): the first OK picks the pager and the
row changes to "OK again to send", the second keys the transmitter and sends it — the screen's own hint ("OK twice to
send") says the same. Moving the selection or leaving the screen drops it back to the first step.

**A channel that receives only never sends** (`ui_svc_pager_send`): `ch.rx_only` is checked before the request, and the
screen answers "Receive only: no page" instead of a page. The radio asks the same questions again in `page_start`
(`core/radio/radio_sm.c`) — receive only, TX inhibited, a digital channel, a board with no FM tone path — and beeps an
error rather than keying. The two tones go out one after the other through the FM modulator (`tx_tone`), the
transmitter keyed by the page exactly as the 1750 Hz tone burst keys it, and unkeyed again when the last tone has run.

The radio's menu gets a **Page** entry on a channel whose pager is on, and in the Contacts-style list for a
talkgroup. Two confirmations, in this order:

1. **Send page?** — the tones the channel will send, the channel name, OKAY / BACK.
2. **Are you sure?** — *This sends a page now. It cannot be recalled.* OKAY / BACK.

Only the second OKAY keys the radio. Anything else, including a key press of any other kind, and nothing goes out.
Two steps because a page is an alarm to other people: one press in a pocket is a false turnout.

What goes on air, per mode:

| Mode | How the tones go out | State |
|---|---|---|
| FM | the tones as PCM through the modem's prompt FIFO (`hal_afsk.h` `tx_gen_start`, the path APRS and the MDC burst use), at about 60 % of the channel's rated deviation: `PAGER_FM_AMP` at 25 kHz, `PAGER_FM_AMP_NARROW` at 12.5 kHz (the samples are the deviation on this path, so the wide value fills a narrow channel twice over). The modem's own tone generator stops near 1.5 kHz of deviation, short of what a page goes out at | built |
| DMR, NXDN, P25 | the tones as the call's first frames, through the voice encoder (`beep_gen_t` into the AMBE/IMBE path, as `sigtone.c`'s air copy does) | next |
| all | the tones on the speaker too, so the operator hears what was sent | next |

`pager_page_steps()` gives the radio the steps to send: the lead-in silence (`delay`, key 0x8049, and no less than
`PAGER_LEAD_MS`), the page's encode
tone 1 for its length (tone A where the record has no pair of its own), the gap (0x8048), then its encode tone 2 — or
the lead-in and the second tone alone for a group call. It is the same `beep_seg_t`
chain the beep engine and the signaling tones use, so the transmit side needs no new generator, and a silent step is a
keyed carrier without a tone. `radio_sm.c`'s `page_start` adds the lead-in and the gap from the settings, because they
are the radio's and not the page's. With the page's **sidetone** on (0x804A) the page's tones and gap (not the lead-in's
silence) play through the speaker once the carrier is down and the radio is back to receive (`page_side_play`), so the
operator hears what went out. Not while keyed: a board may close its speaker path while it transmits (the DM-32UV
does), and a sidetone played then is lost (1.9.11 and before). Test: `radioFeaturesTest` test_page_sidetone.

## 7. The decoder

Each tone the page has (two, three or four) has its own window of `PAGER_CYCLES` (40) of its cycles, and three
Goertzel bins over it: on the tone and `PAGER_SPREAD_PPM` (1 %) either side, plus the window's total energy. A tone is
**present** when its best bin holds at least 30 % of the window's energy (`PAGER_SHARE_Q16`): a page is one loud tone,
so a bin that does not dominate is speech or noise. That share is what makes the decoder independent of the level,
which matters on a digital channel where the vocoder's gain moves. The sequence below is decided every 50 ms
(`PAGER_TICK_MS`) from each tone's last full window.

| Tone off its programmed frequency | Heard |
|---|---|
| up to 2 % (an encoder's error, a console, a figure rounded in a CPS) | yes, with noise 3 dB under it too |
| 3.5 % or more (another tone of the plan) | no |

Until 1.9.10 a tone had one bin over a fixed 200 ms window: 5 Hz wide, so a tone 0.5 % off fell in the bin's null and
real pages went unheard (`pagerTest` test_tolerance has the pairs).

| State | Leaves it when |
|---|---|
| idle | the page's first tone present: to A. (Its second tone alone, on a page with no first tone: to B — a group call) |
| A | the tone being listened for has run its length and the next tone of the page is present: to the next tone, or to B when that was the page's last |
| B | the page's last tone has run its length: matched. No tone for 300 ms: back to idle. Between two tones: 2 s once the one being waited on has run its length (`PAGER_AB_WINDOW_MS`) |
| matched | `pager_rx_take` (the radio task's), and the alert starts |

Each tone's length is taken 50 ms short, because no sender's timing is exact and a page one window short of its
nominal length is still a page. A tone present for less than its length is not. The tone being listened for keeps
counting while the next one is waited for, so a page whose tones are a window apart still matches, and a page that
stops before its last tone never does.

A tone B alone is only a page on a channel with no tone A. On a channel with both, a lone B is a group call's second
tone or nothing, and the decoder will not open on it: otherwise a page cut short, and then its second tone alone,
would page twice.

## 8. Build switch

`CONFIG_PAGER`, on by default wherever `CONFIG_BEEP` is on (`config/features.mk`); a build without the beep engine
has nothing to play the alert with. Nothing else is conditional: a channel with no pager costs one branch per audio
block and one record read at the channel change.

## 9. Limits

- Up to ten page codes per channel (3.1), and one channel at a time: the radio decodes the channel it is on, plus
  wherever a zone scan stops long enough, because the decoders are fed by the voice path that is playing.
- A page carries two, three or four tones (`PAGER_TONES_MAX`); what it sends is its first two, so a page is sent with
  the lead-in, the gap and the two tones, at most eight steps (`PAGER_STEPS_MAX`, inside the beep engine's ten).
- The decode is on the audio, so it is as good as that audio: a heavily compressed digital call with a low-bit-rate
  vocoder can smear a tone pair that is 8 Hz apart. The plan's other groups (20 Hz apart and more) are unaffected.
- A gap between the tones up to `PAGER_AB_WINDOW_MS` (2 s) still pages once the first tone has run: a console's Delay, and this radio's own gap key 0x8048, are inside that window.
