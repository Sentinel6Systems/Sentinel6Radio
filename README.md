# Sentinel6 Radio

## What it is

Sentinel6 is replacement firmware for hand-held DMR radios, together with the
software that programs them. It adds the ability to have encrypted voice with
AES-256, a private digital mode called SPDR, location sharing between radios,
and a programming software that checks everything it writes.

## How it is meant to be used

Sentinel6 follows the way commercial land mobile radios (FCC Part 90) are used,
more than the way amateur radios are used. A radio is programmed once with the
CPS and then just works: fixed channels and zones, simple controls, a fleet that
all carries the same codeplug, and encryption for private traffic. It can be used
for amateur radio as well.

![Sentinel6 CPS with the channel list](cps/pictures/channels.png)

## Features

**On the radio**

- DMR and FM, with zones, contacts and RX group lists.
- **SPDR**: a more private form of DMR voice. It encrypts the voice, the source and
  destination IDs, the call type and the GPS position with AES-256. The Color Code,
  the time slot and the SPDR mark are sent in clear. It uses the open voice codec
  Codec 2 at 1200, 1600, 2400 or 3200 bits per second; 1600 is the standard. At 3200
  a call uses both time slots, and the screen shows SPDR+. The source is in this
  repository, so other firmware can add it.
- **AES-256** encryption for DMR and SPDR, with 12 key slots.
- **Location**: the distance and bearing to the caller, on the screen during the
  call. The location is always encrypted on SPDR and never encrypted on DMR. You
  can turn it off for DMR.
- **Last Heard**: the list of callers stays when the radio is turned off.
- **Zone scan** with a priority channel.

**In Sentinel6 CPS** (the programming software for Linux and Windows)

- **Read** and **Write** the codeplug. Each block that is written is read back and
  compared.
- **Install and update the firmware** in the same program. The Sentinel6 firmware
  comes with it.
- **Backup** and **Restore**, also back to the firmware of the manufacturer.
- **Fleet**: the saved codeplug and the firmware of each radio, in one list.
- **Encryption Keys**: write them to the radios, and keep them in a file that is
  protected with a passphrase.
- **Import** channels from TYT CPS, RepeaterBook and CHIRP files.
- **Radio Screen Preview**: the selected channel as the radio shows it.

## Supported radios

| Radio | Status |
|---|---|
| TYT MD-UV390 Plus, 5 W and 10 W | Available now |
| Baofeng DM-32UV | Available now |

More radios are planned: see the road map.

## Get started

1. Get Sentinel6 CPS for Linux or Windows from the Releases page of this repository.
2. Start it, and select **Help > Set Up This Computer**.
3. Turn on the radio and connect the programming cable.
4. Select **Radio > Install Sentinel6 Firmware** and obey the steps in the window.

The firmware also needs the voice codec from a firmware file of the radio
manufacturer. Sentinel6 CPS asks for that file the first time, and can get it from
the Internet for you.

More information: [Sentinel6 CPS](cps/README.md) and
[the firmware for the UV390](uv390/README.md).

## Next release: Sentinel6 CPS 1.5.2

These are plans. They can change.

- New firmware for the UV390 and the DM-32UV, with improvements to the scan.
- A stand-alone repeater mode for the DM-32UV, for a radio on a hilltop.
- **Channel Lock**: lock a channel, so that its settings cannot be changed on
  the radio.
- A PIN for the radio, and No Beep for a channel.
- Basic and Advanced mode.
- **Check for New Firmware** in the Help menu: get the newest firmware for all
  supported radios without a radio connected.

## After that: Sentinel6 CPS 1.5.3

Target date: January 13, 2027. This date can change.

- Support for the Radioddity DB25-D PRO, a mobile radio.

## Road map

These are plans. They can change.

| Plan | Version |
|---|---|
| Text messages | Later |

## Safety and trust

- The Sentinel6 firmware is signed by Sentinel6 Systems. Sentinel6 CPS refuses a
  firmware package without a correct signature.
- A backup of the radio is taken before each installation and each update.
- You can put the firmware of the manufacturer back on the radio. For a UV390 you
  need the firmware file of the manufacturer. For a DM-32UV, the firmware comes from
  the backup of the radio.

## Licences and responsibility

The software and the firmware are separate works. Each folder has its own
`LICENSE` and `THIRD-PARTY-NOTICES.md`. The licence of each folder tells if
commercial use is permitted.

You are responsible for the correct use of your radio.
