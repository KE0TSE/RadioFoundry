<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Joseph Bay (KE0TSE). Original: https://github.com/KE0TSE/RadioFoundry -->

# Ailunce HD2 V3: First-Time Install

These steps put MM ComTech firmware on an Ailunce HD2 **V3** for the first time. This is beta firmware, so read every step
before you start.

## Back up your stock firmware. Do not skip this.

**Your backup is your way back to the original Ailunce firmware.** The flasher saves it before it changes anything on the
radio.

- The file is named **HD2-program-memory-PRIVATE.bin** and goes to your Downloads folder.
- **Before you click Install, open Downloads and make sure the file is there.**
- Copy it to a second place, such as a USB drive.
- Make a separate backup for every radio. Add the radio's name to each copy so you don't mix them up.
- Don't post it or share it. It contains Ailunce's firmware.

The backup holds the firmware only, **not your channels**. Read the radio with the Ailunce programming software and save that
file too.

## What you need

- An Ailunce HD2 **V3**. This firmware is not for the V1.
- Stock firmware **V3.2.1** on the radio. If yours is older, update it with Ailunce's own tool first.
- A fully charged battery
- The USB programming cable
- A computer with Chrome or Edge
- A dummy load for your first transmit test

Close the Ailunce programming software and anything else that uses the cable. Set the computer so it won't go to sleep.

## Install the firmware

1. Plug the programming cable into the computer and the radio's speaker-microphone jack. Push the plug all the way in.
2. Open the [MM ComTech web flasher](https://ke0tse.github.io/RadioFoundry/flash/index.html) in Chrome or Edge. Read the beta
   notice and continue.
3. Click **Install**, not Update.
4. Select **Ailunce / Retevis HD2 V3** and click **Next**.
5. If you see **Extra features**, leave every box unticked and click **Next**.
6. Click **Choose Cable** and pick your cable from the list.
7. When the page asks, turn the radio **off**. Leave the cable plugged in and click **Radio Is Off**.
8. Turn the radio **on**. The screen stays dark, which is normal. The page should find the radio within a few seconds. If it
   doesn't, see [DFU mode](#if-the-flasher-doesnt-recognize-the-radio-dfu-mode).
9. Click **Back Up**. This takes about 4 minutes. Leave the radio and cable alone.
10. **Stop and check Downloads for HD2-program-memory-PRIVATE.bin.** If it isn't there, click **Save the File Again**. Copy it
    to a second place, then click **Continue**.
11. Click **Install**. It takes several minutes. Keep the page open and in front, and don't touch the radio or cable.
12. The radio restarts by itself. Wait for **MM ComTech is running**, then click **Finish**.

If the install stops partway, leave the radio on, check the cable and click **Try Again**. The radio may not start normally
until the install finishes.

## If the flasher doesn't recognize the radio: DFU mode

If the flasher can't find your radio, put the radio in DFU mode first, then start the install again from the beginning.

1. Turn the radio off. Plug the programming cable into the radio, then into your computer.
2. Press and hold **PTT** and **SK1** (the key just below PTT). Keep holding both while you turn the radio on.
3. Look for a **red light** on top of the radio. The screen stays dark. The radio is now in DFU mode, so let go of both keys. If
   the radio starts up normally instead, turn it off and repeat step 2.
4. On the web flasher page, click **Install**, select **Ailunce / Retevis HD2 V3** and click **Next**. If you see **Extra
   features**, leave the boxes unticked and click **Next**.
5. Click **Choose Cable** and select the COM port your radio is connected to.
6. When the flasher asks, turn the radio off. Once it is off, click **Radio Is Off**.
7. When the flasher asks, turn the radio on **normally**. Do not press any other buttons this time.
8. The flasher recognizes the radio. The screen stays dark, and the light on top flashes while the flasher reads the radio.
9. On a first install, click **Back Up**. Make sure the backup file is in Downloads, then click **Continue**.
10. Click **Install** when the button appears at the bottom right. Leave the radio and cable alone until the flasher says it is
    finished.

If the flasher still doesn't find the radio at step 7, turn the radio off and on again while the page is listening.

Still not found? Check these in order:

- The cable plug is pushed all the way into the radio.
- You picked the right cable. Unplug it from the computer and see which entry disappears from the list.
- The Ailunce programming software is closed.
- The battery is fully charged.
- Another USB port or another cable works.

**"Stub block 0 not acknowledged":** the radio's chip is restarting before the flasher can load anything. Nothing was written to
the radio. Turn the radio off, unplug the cable from the radio and wait 10 seconds. Use a fully charged battery. Plug the cable back in,
start again, and turn the radio on right after you click **Radio Is Off**.

To leave DFU mode, turn the radio off, then on without holding any buttons.

## After the install

1. Your old channels won't show up in MM ComTech. Add your DMR ID, channels and zones with the
   [Codeplug Editor](https://ke0tse.github.io/RadioFoundry/codeplug/index.html).
2. Check the frequency and power level of each channel before you transmit. The radio transmits on 144–148 and 420–450 MHz.
3. Make your first transmission into a dummy load at low power.

For later versions, use **Update** in the flasher. It keeps your MM ComTech channels and settings.

## Go back to the stock firmware

1. Open the web flasher and click **Restore**.
2. Select the backup file you saved **from this radio**.
3. Connect the radio the same way you did for the install.
4. Click **Put Original Back** and wait for it to finish.
