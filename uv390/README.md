# Sentinel6 firmware for the TYT MD-UV390

Firmware for the TYT MD-UV390 Plus (5 W) and the MD-UV390 10 W. It replaces the
firmware of the manufacturer.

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

## Install

Use Sentinel6 CPS and an update package (`.s6fw`). There is one package for the
5 W radio and one for the 10 W radio. Never put a package on the other type.

This folder has the source only. It has no firmware image and no voice codec
for DMR. Sentinel6 CPS takes that codec from a firmware file of the radio
manufacturer when it installs the firmware.

## Build

See `BUILD.md`.

## Licence

The firmware is made from OpenGD77 and has its licence: BSD 3-clause with a
clause that forbids commercial use. See `LICENSE`. Parts from other projects keep
their own licences: see `THIRD-PARTY-NOTICES.md` and the folder `licenses`.

You are responsible for the correct use of your radio. Transmit only on
frequencies, and with encryption, that you have permission to use.
