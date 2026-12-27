<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Joseph Bay (KE0TSE). Original: https://github.com/KE0TSE/RadioFoundry -->

# MM Mesh (beta) · DMR messaging setup

**Three radios, one relay.** A sends a text through B to C. C can send back through B to A.
Both endpoints ignore direct Mesh copies. Leave B on the Mesh channel for the entire exchange.

This beta is for one licensed US amateur supervising all three radios on an isolated simplex channel.
Use a frequency suitable for amateur data in your area. Check your privileges, local band plan and station
identification requirements. Keep these test IDs off networks, hotspots and repeaters. Messages are readable
over the air and receipts are unauthenticated. Do not rely on Mesh for emergencies.

## 1. Install on all three radios

Back up each radio first. In the [web flasher](https://ke0tse.github.io/RadioFoundry/flash/index.html),
select the correct model and power variant. Under **Build**, customize the features.
Enable **DMR**, **Text messages** and **DMR data > MM Mesh (beta)**. Older builds may say **MM Mesh (alpha)**.
Update all three radios to the beta for their model. Mesh is off by default.

## 2. Give each radio its own channel ID

In the [codeplug editor](https://ke0tse.github.io/RadioFoundry/codeplug/index.html), read each radio separately.
Set the **DMR ID on the Mesh channel** using the table. Leave your normal radio ID alone.

| Role | Channel DMR ID | Tested radio |
| --- | --- | --- |
| A · Send and receive | 990001 | Baofeng DM-32UV |
| B · Automatic relay | 990002 | TYT MD-UV380 |
| C · Send and receive | 990003 | TYT MD-UV390 10W |

## 3. Match these settings on all three

| Setting | Value |
| --- | --- |
| Contact | Group call **990099**. Select it as the channel's transmit contact. |
| Channel name | `MM KE0TSE` with **your own callsign** replacing KE0TSE on all three. Use one space after MM and 3–9 uppercase letters and digits including at least one of each. |
| Channel type | Conventional DMR memory, simplex, identical RX and TX frequencies. No offset or trunking. Leave Force DMO off for this setup. |
| Color code and slot | Match all three. For example, color code 1 and time slot 2. |
| Turn off | Receive only, privacy/encryption, scanning and dual watch. |

The firmware checks for 144.110–147.990 MHz or 430.010–449.990 MHz. These are software limits.
They do not tell you which frequencies are appropriate for data.

Add the memory to a zone, write each radio's codeplug and select that memory on all three.
**B forwards automatically.** To stop forwarding, switch B to another channel.

## 4. Send your first text

1. On A, open **Messages > New DMR message > Current group**. Verify **990099**. No prior voice call is needed.
2. Choose **Write...**, enter `TEST A1` and send. Use 1–60 printable ASCII characters. Leave all three radios on the channel and avoid PTT.
3. Check C's inbox for `TEST A1`. On A, look for **MM delivered via B** within 30 seconds. **Sent** alone confirms only the first transmission.
4. Once the exchange finishes, send `TEST C1` from C and check A's inbox and C's receipt.

## If a message is missing

- **Only APRS appears.** Check that the selected memory is DMR and that the build includes DMR text messages and Mesh.
- **No relay activity.** Check B's channel ID **990002**, the exact channel name and the group contact on all three radios. Manual dial sends a private message outside Mesh.
- **B transmits but the far end is silent.** Check the receiving radio's channel ID, slot, color code and simplex settings. Voice reception alone does not confirm data reception.
- **No receipt.** Check the far inbox before retrying. The reply may have been lost. There is no automatic retry. Wait 30 seconds before sending a new test.
- **Fails after sitting idle.** Before changing channels, record the three build IDs, direction, idle time, relay activity and which inboxes received a message. Then retune and try a different test text.

For a repeatable idle check, leave all three untouched for 15 minutes, send a fresh text, then repeat after 45 minutes.
