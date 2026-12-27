<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Joseph Bay (KE0TSE). Original: https://github.com/KE0TSE/RadioFoundry -->

# MM Mesh (beta) · DMR messaging setup

**Every radio can send, read and relay group texts.** Use **Client + relay** on a radio that needs to do both jobs. Start with one such radio and two clients to keep traffic low.

This beta is for one licensed US amateur supervising the radios on an isolated simplex channel.
Use a frequency suitable for amateur data in your area. Check your privileges, local band plan and station
identification requirements. Keep these test IDs off networks, hotspots and repeaters. Messages are readable
over the air and receipts are unauthenticated. Do not rely on Mesh for emergencies.

## 1. Install on each radio

Back up each radio first. In the [web flasher](https://ke0tse.github.io/RadioFoundry/flash/index.html),
select the correct model and power variant. Under **Build**, customize the features.
Enable **DMR**, **Text messages** and **DMR data > MM Mesh (beta)**. Older builds may say **MM Mesh (alpha)**.
Update every radio to a build with **Settings > Mesh** and keep the Settings menu enabled. Mesh is off by default.

## 2. Give each radio its own channel ID

In the [codeplug editor](https://ke0tse.github.io/RadioFoundry/codeplug/index.html), read each radio separately.
Set the **DMR ID on the Mesh channel** to a unique number from **990001 to 990032**. The table is an example. Leave your normal radio ID alone.

| Suggested role | Channel DMR ID | Example radio |
| --- | --- | --- |
| A · Client only | 990001 | Baofeng DM-32UV |
| B · Client + relay | 990002 | TYT MD-UV380 |
| C · Client only | 990003 | TYT MD-UV390 10W |

## 3. Choose a role on every radio

Open **Settings > Mesh > Role**. Press **OK** to cycle to the desired setting. It applies to the radio's Mesh channels.

| Setting | Send and read | Forward |
| --- | --- | --- |
| Client only | Yes | No |
| Relay only | No | Yes |
| Client + relay | Yes | Yes |

Clients accept direct messages and messages forwarded once. Several radios can use **Client + relay**. Each waits briefly before forwarding and drops duplicate copies. Extra relays can still compete for airtime. To stop forwarding, choose **Client only** or leave the Mesh channel.

**Hub/Spoke** is the default and uses the original fixed route. It only talks to other Hub/Spoke radios. Select one of the three roles above on **every radio** for group use. If the menu is missing, check the build and feature selection.

## 4. Match these settings on every radio

| Setting | Value |
| --- | --- |
| Contact | Group call **990099**. Select it as the channel's transmit contact. |
| Channel name | `MM KE0TSE` with **your own callsign** replacing KE0TSE on every radio. Use one space after MM and 3–9 uppercase letters and digits including at least one of each. |
| Channel type | Conventional DMR memory, simplex, identical RX and TX frequencies. No offset or trunking. Leave Force DMO off for this setup. |
| Color code and slot | Match every radio. For example, color code 1 and time slot 2. |
| Turn off | Receive only, privacy/encryption, scanning and dual watch. |

The firmware checks for 144.110–147.990 MHz or 430.010–449.990 MHz. These are software limits.
They do not tell you which frequencies are appropriate for data.

Add the memory to a zone, write each radio's codeplug and select that memory on every radio.


## 5. Send your first text

1. On A, open **Messages > New DMR message > Current group**. Verify **990099**. No prior voice call is needed.
2. Choose **Write...**, enter `TEST A1` and send. Use 1–60 printable ASCII characters. Leave all three radios on the channel and avoid PTT.
3. Check the inboxes on B and C. Each should display the message once. **Sent** means your radio transmitted. Group mode has no delivery receipts or automatic retries.
4. Let forwarding finish, then send `TEST B1` from B to confirm it can also originate a message. To verify forwarding separately, test with A and C outside direct range but both within reach of B.

## Fall back to Hub/Spoke without reflashing

Open **Settings > Mesh > Role** and choose **Hub/Spoke** on all three radios. This is a manual fallback. Use exactly the IDs in the example. Only **990002** forwards automatically in this mode and cannot send its own Mesh messages. A and C ignore direct copies and expect **MM delivered via B** within 30 seconds. The 15- and 45-minute idle checks were performed in this mode.

## If a message is missing

- **Only APRS appears.** Check that the selected memory is DMR and that the build includes DMR text messages and Mesh.
- **No relay activity.** Check B's role and unique channel ID, the exact channel name and the group contact on every radio radios. Manual dial sends a private message outside Mesh.
- **B transmits but the far end is silent.** Check the receiving radio's channel ID, slot, color code and simplex settings. Voice reception alone does not confirm data reception.
- **No receipt in Hub/Spoke mode.** Check the far inbox before retrying. The reply may have been lost. There is no automatic retry. Wait 30 seconds before sending a new test.
- **Fails after sitting idle.** Before changing channels, record the three build IDs, direction, idle time, relay activity and which inboxes received a message. Then retune and try a different test text.

For a repeatable idle check, leave all three untouched for 15 minutes, send a fresh text, then repeat after 45 minutes.
