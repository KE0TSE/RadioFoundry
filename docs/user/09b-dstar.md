<!-- SPDX-License-Identifier: MIT -->

# Important D-STAR Programming Information

Every D-STAR transmission carries your callsign. A radio without one in its codeplug **receives D-STAR but will not
transmit it**. Set the **Radio Name** to your callsign before you key up on a D-STAR channel.

This applies to D-STAR on the TYT MD-UV380/MD-UV390 and Retevis RT3S, and on the Baofeng DM-32UV.

D-STAR is a registered trademark of Icom Incorporated. This firmware is not affiliated with or endorsed by Icom.

## How your callsign is sent

Each time you key up, the radio sends a **header** before your voice. The header holds five fields:

| Field | Length | What it holds | Where it comes from |
| --- | --- | --- | --- |
| MY | 8 characters | Your callsign | Codeplug Editor: **Radio** tab, **Radio Name** |
| MY suffix | 4 characters | An optional tag after your callsign, such as the radio model | DM-32UV: **Settings → D-STAR → MY suffix**. TYT: blank |
| UR | 8 characters | Who the call is for: `CQCQCQ` for everyone | The D-STAR channel: **UR** |
| RPT1 | 8 characters | The hotspot or repeater you transmit through, with its module | The D-STAR channel: **RPT1** |
| RPT2 | 8 characters | That hotspot or repeater's gateway | The D-STAR channel: **RPT2** |

The header is sent with error correction. Hotspots, repeaters and the D-STAR network read your callsign from it.

The same header is repeated in the **slow data** for the rest of the transmission. A station that misses the start
of your call still learns who you are. Your text message, if you set one, travels in the slow data too.

## Set your callsign

1. Open the **Codeplug Editor** and read your radio.
2. On the **Radio** tab, set **Radio Name** to your callsign alone, for example `KE0TSE`.
3. Write the codeplug to the radio.

Get these right:

- **Callsign only, 8 characters at most.** Write `KE0TSE`, not `Joe KE0TSE`. The radio sends it in capitals either
  way.
- **The same field is your DMR talker alias.** The radio sends the Radio Name as your talker alias on DMR as well.
- **A blank or invalid Radio Name blocks D-STAR transmit.** The radio refuses PTT on a D-STAR channel instead of
  sending a call with no callsign. Receive still works.
- **TYT and Retevis: write the codeplug with the Codeplug Editor.** A codeplug left from the stock TYT software does not
  give the firmware a callsign, so D-STAR receives only.

## Program a D-STAR channel

In the Codeplug Editor, add a channel and choose **D-STAR** as its mode. The editor offers D-STAR only for a radio
whose firmware supports it.

### Through a hotspot (Pi-Star, WPSD, MMDVM)

| Field | Set it to | Example |
| --- | --- | --- |
| Frequency | Your hotspot's D-STAR frequency | 438.800 MHz |
| UR | `CQCQCQ` (or leave it blank) | `CQCQCQ` |
| RPT1 | The hotspot's callsign, then its module letter in the eighth place | `KE0TSE B` |
| RPT2 | The hotspot's callsign, then `G` in the eighth place | `KE0TSE G` |

The hotspot's callsign is the one set in Pi-Star or WPSD, usually your own. The module letter must match the
hotspot's D-STAR module setting, which is usually **B**.

Set **UR** to `E` to use the hotspot's echo test (parrot), if your hotspot software offers it.

### Through a D-STAR repeater

Set **RPT1** to the repeater's callsign and module (`B` is usually 440 MHz, `C` usually 2 m) and **RPT2** to the
repeater's callsign with `G`. The repeater's operator or its listing gives the exact values.

### Simplex, radio to radio

Leave **RPT1** and **RPT2** blank. The radio sends `DIRECT` in both.

## On the network

Your hotspot or repeater passes your callsign to the D-STAR network. Some reflectors, the **REF** (DPlus) ones in
particular, only accept callsigns registered with the D-STAR network (the US Trust or ircDDB). That registration is
done once, outside the radio, and any D-STAR radio you use needs it.

## What you see when receiving

The Home screen shows the caller's callsign and their text message. On the TYT and Retevis radios the caller reads
**MY/suffix → UR**, for example `W1AW/D75 → CQCQCQ`. A call joined part way through shows **D-STAR** until the slow
data brings the caller's callsign.

## If D-STAR will not transmit

| What happens | Check |
| --- | --- |
| PTT does nothing on a D-STAR channel | The **Radio Name** holds a valid callsign, and the codeplug was written with the Codeplug Editor |
| The hotspot shows nothing | The frequency, and that the hotspot has D-STAR mode on |
| The hotspot hears you but your call does not reach the network | **RPT1** and **RPT2** match the hotspot's callsign and module exactly, with the module letter in the eighth place |
| A reflector refuses your connection | Your callsign's D-STAR registration |

## Status

D-STAR on these radios is new. Receive and transmit pass the firmware's tests, but on-air testing is still under
way. The TYT and Retevis radios transmit with the radio chip's own pulse shape rather than D-STAR's exact GMSK filter.
Most hotspots should decode it, but report a radio and hotspot pair that does not.
