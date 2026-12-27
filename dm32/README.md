# Sentinel6 firmware for the Baofeng DM-32UV

Firmware for the Baofeng DM-32UV. It replaces the firmware of the manufacturer.

The radios are programmed with Sentinel6 CPS (the folder `cps`).

## What it does

- DMR and FM, with zones, contacts and RX group lists.
- **SPDR**: a more private form of DMR voice. It encrypts the voice, the source and
  destination IDs, the call type and the GPS position with AES-256. The Color Code,
  the time slot and the SPDR mark are sent in clear. It uses the open voice codec
  Codec 2 at 1200, 1600, 2400 or 3200 bits per second; 1600 is the standard. At 3200
  a call uses both time slots, and the screen shows SPDR+. The source is in this
  repository, so other firmware can add it.
- **AES-256** encryption for DMR and SPDR, with 12 key slots.
- **Zone scan** with a priority channel.
- **Location**: GPS position, and the distance and bearing to the caller.
- **Last Heard**, also after the radio was off.

The screens, the names and the tones are the same as on the TYT MD-UV390 with
Sentinel6 firmware.

## Install

Use Sentinel6 CPS and the update package (`.s6fw`) for the DM32. Never put a
package on another type of radio.

This folder has the source only. It has no firmware image and no voice codec
for DMR. Sentinel6 CPS takes that codec from the radio itself when it installs the
firmware.

## Build

See `BUILD.md`.

## Licence

The firmware is made from RadioFoundry (radiofoundry.org), which has the MIT
licence: see `LICENSE`. The parts that Sentinel6 Systems wrote or changed have the
licence GPL-3.0-or-later. The first lines of each file tell which licence it has.
See `THIRD-PARTY-NOTICES.md` and the folder `LICENSES`.

You are responsible for the correct use of your radio. Transmit only on
frequencies, and with encryption, that you have permission to use.
