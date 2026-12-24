# Sentinel6 firmware for the TYT MD-UV390

Firmware for the TYT MD-UV390 Plus (5 W) and the MD-UV390 10 W. It replaces the
firmware of the manufacturer.

The radios are programmed with Sentinel6 CPS (the folder `cps`).

## What it does

- DMR and FM, with zones, contacts and RX group lists.
- **SPDR**: encrypted digital voice with the open voice codec Codec 2. Only
  radios with Sentinel6 firmware can receive it.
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
