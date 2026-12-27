# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The radio settings of the Sentinel6 firmware: the options of the radio's
own menus (Display, Sound, Radio, General), as the radio keeps them in the
codeplug at 0x604B.

The layout is that of one firmware version: the first 4 bytes are its mark.
Settings are read and written only if the mark is KNOWN_LAYOUT. Each setting
is one place in the record (a byte, part of a byte, 2 bytes or one bit of the
option bits); every other byte of the record stays as the radio has it.

Not here, by intent: the state of the radio (current zone and channel, VFO
data), location, the option that makes a 5 W radio use the 10 W power table,
and calibration. Bytes the firmware does not read (97, 98 and others)
are reserved: a Write keeps them as the radio has them.

A set of settings is {"write": bool, name: value, ...}. A Write sends the
settings only if "write" is true."""

import struct

ADDR = 0x604B
SIZE = 0x74
# What the firmware keeps in front of its settings: "LUCZ" and the table of the last-used
# channel of each zone, from 0x6000. The firmware does not check
# it at a start: without "LUCZ" the table starts empty. The first Write after an install
# keeps it with the settings (0x6000-0x60BE). The CPS edits only the part from ADDR.
RECORD_START = 0x6000
RECORD_END = ADDR + SIZE
KNOWN_LAYOUT = 0x4781
BITS = 36                       # the option bits, 4 bytes

# The groups, each a view of its own in the window.
GROUPS = ("Display", "Sound", "Transmit and Receive", "Scan", "Time and Location", "Power and Battery",
          "Buttons and Keypad")
# A long group is divided into parts, each with a frame and a heading in the window.
PARTS = {"Display": (
    ("Screen", ("large_text", "screen_inverted", "display_mode", "welcome_1", "welcome_2")),
    ("Backlight", ("backlight_mode", "backlight_timeout", "brightness_day", "brightness_night", "brightness_min")),
    ("Indicators and Calls", ("volume_indicator", "volume_color", "leds", "contact_order", "last_talker_time")))}
NEEDS = {"volume_color": "volume_indicator"}        # a setting with no effect while the other one is off: dimmed

# The table at 0x7560, outside the settings record: one byte for each press (Up/Down Keys at 0x7568-0x7569,
# firmware 1.3.19), then the Talk Permit Delay at 0x756A (firmware 1.3.20).
# A byte that is not a valid value (0xFF in a codeplug that was never written) is the standard of its press.
ADDR_BUTTONS = 0x7560
_PRESS = [(0, "Unassigned"), (2, "Scan On/Off"), (3, "Talkaround On/Off"), (4, "Keypad Lock"), (5, "Display Mode"),
          (7, "GPS On/Off"), (8, "VFO/Channel Mode"),
          (9, "Backlight")]     # firmware before UV390 1.5.2 reads 9 as the standard of the press
PRESS_RESERVED = 6                                      # was VOX On/Off: the radio does nothing, as Unassigned
_LONG = [_PRESS[0], (1, "Monitor")] + _PRESS[1:]       # Monitor: only a Long Press of a side button
_KNOB = [(0, "Unassigned"), (1, "Zone"), (2, "TX Power")]
KNOB_REMOVED = 3                                        # was Talkgroup: Unassigned now (rule C3c)
_UPDOWN_SHORT = [(0, "Unassigned"), (1, "Zone Up/Down")]
UPDOWN_REMOVED = 2                                      # was Talkgroup / Squelch: reads as the standard, Zone Up/Down
_UPDOWN_LONG = [(0, "Unassigned"), (1, "Squelch Up/Down")]           # repeats while the key is held
BUTTON_STANDARD = {"sb1_short": 2, "sb1_long": 0, "sb2_short": 0, "sb2_long": 1, "sb1_knob": 2, "sb2_knob": 0,
                   "star_long": 4, "hash_long": 0, "updown_short": 1, "updown_long": 1}
ADDR_TALK_PERMIT_DELAY = 0x756A
_DELAYS = [(0, "0 ms"), (1, "250 ms"), (2, "500 ms"), (3, "750 ms"), (4, "1 s"), (5, "1.5 s")]
STANDARD = dict(BUTTON_STANDARD, talk_permit_delay=0)       # a byte of the table that is not valid reads as this

ON_OFF = ("Off", "On")


def _seconds(low, high, step=1):
    return [(v, "%d s" % v) for v in range(low, high + 1, step)]


SCAN_STEPS = range(2, 16)       # 90 to 480 ms; any other byte, also the old 6 to 60 ms, is Standard; a Write puts the 0 in the radio


def _scan_steps():
    """Standard: the radio's own time, 75 or 100 ms. A shorter value does nothing, so it is not offered."""
    return [(0, "Standard")] + [(v, "%d ms" % (30 * (v + 1))) for v in SCAN_STEPS]


def _percent(low):
    """The brightness steps of the radio's menu: 1 % below 10 %, then 10 %."""
    return [(v, "%d %%" % v) for v in list(range(low, 10)) + list(range(10, 101, 10))]


def _named(*names):
    return list(enumerate(names))


# Channel Power is a channel field: see tyt_og_codeplug.POWER_LEVELS. Settings byte 70 (the
# radio-wide TX Power) is not used from firmware 1.3.23: the CPS leaves it as it is.

# (name, group, label, kind, where, choices or range)
#   "byte":   one byte at `where`; choices [(value, text)] or range (low, high, unit)
#   "signed": one signed byte
#   "word":   2 bytes, low first
#   "part":   where = (offset, mask): the bits of `mask` in one byte
#   "bit":    where = bit number in the option bits; value True if set
#   "clear":  as "bit", but value True if the bit is clear
#   "text":   where = the address in the codeplug (not in the record); the
#             last item is the number of characters. Padded with 0xFF.
#   "table":  where = the address of one byte of the table at 0x7560 (not in the record)
#   "choice": one byte; a value that is not one of the choices reads as the first choice, as
#             the radio reads it. The byte is written only if what the radio reads changes.
FIELDS = (
    # Option bit 15 (was Auto Night Display) is not used from firmware 1.5.1: the CPS leaves it as it is.
    ("display_mode", "Display", "Display Mode", "mode", None, [(1, "Day"), (2, "Night")]),
    ("brightness_day", "Display", "Day Brightness", "signed", 78, _percent(1)),
    ("brightness_night", "Display", "Night Brightness", "signed", 79, _percent(1)),
    ("brightness_min", "Display", "Timeout Brightness", "signed", 80, _percent(0)),
    ("backlight_mode", "Display", "Backlight Mode", "byte", 75, [(0, "Auto"), (3, "Buttons"), (4, "None")]),
    # Squelch (1) and Manual (2) are gone: see settings_of()
    ("backlight_timeout", "Display", "Backlight Timeout", "byte", 76,
     [(0, "No timeout")] + _seconds(5, 120, 5)),
    ("screen_inverted", "Display", "Screen", "bit", 0, [(False, "Normal"), (True, "Inverted")]),
    ("large_text", "Display", "Text Size", "bit", 28, [(False, "1"), (True, "2")]),
    # Option bit 20 (was Main Screen, New or Classic) is not read by the firmware: the CPS leaves it as it is.
    # Firmware 1.3.23: Off or TS only. The radio reads 2 as Off and 3 as TS: the low bit.
    ("volume_indicator", "Display", "Volume Indicator", "clear", 10, None),
    ("volume_color", "Display", "Volume Indicator Color", "clear", 22, None),
    ("leds", "Display", "LED Indicator", "clear", 6, None),
    ("contact_order", "Display", "Contact Display Order", "byte", 95,
     _named("Contact, Database, Talker Alias", "Database, Contact, Talker Alias",
            "Talker Alias, Contact, Database", "Talker Alias, Database, Contact")),
    ("last_talker_time", "Display", "Last Talker Time", "byte", 112, [(0, "Off")] + _seconds(1, 30)),
    ("welcome_1", "Display", "Welcome Text, Line 1", "text", 0x7540, 16),
    ("welcome_2", "Display", "Welcome Text, Line 2", "text", 0x7550, 16),

    ("key_beep", "Sound", "Key Beep", "clear", 18, None),
    # Each step halves the level: 6 dB (the radio's menu shows the same).
    # Prompt (byte 99) is gone: firmware 1.3.47 does not read it, and the byte is left as it is.
    ("beep_volume", "Sound", "Beep Volume", "byte", 72, [(v, "%d dB" % (-6 * v)) for v in range(11)]),
    ("timeout_beep", "Sound", "TOT Beep", "byte", 71, [(0, "Off")] + [(v, "%d s" % (v * 5)) for v in range(1, 5)]),
    ("tx_beep", "Sound", "TX Beep", "part", (13, 0x03), _named("None", "Start", "Stop", "Start and Stop")),
    ("rx_beep", "Sound", "RX Beep", "part", (13, 0x0C),
     [(0, "None"), (4, "Carrier"), (8, "Talker"), (12, "Carrier and Talker")]),
    ("talker_beep", "Sound", "Talker Beep", "part", (13, 0x10), [(0, "End only"), (0x10, "Start and End")]),
    ("talk_permit_delay", "Sound", "Talk Permit Delay", "table", ADDR_TALK_PERMIT_DELAY, _DELAYS),
    ("mic_gain_dmr", "Sound", "DMR Mic Gain", "byte", 73, [(v, "%+d dB" % ((v - 5) * 3)) for v in range(16)]),
    ("mic_gain_fm", "Sound", "Analog Mic Gain", "byte", 74, [(v, "%+d dB" % ((v - 4) * 3)) for v in range(16)]),
    ("rx_agc", "Sound", "DMR RX AGC", "byte", 86,
     [(0, "Off")] + [(v, "%d dB" % ((v - 1) * 3)) for v in range(1, 9)]),

    ("tx_inhibit", "Transmit and Receive", "TX Inhibit", "bit", 25, None),
    ("ptt_latch", "Transmit and Receive", "PTT Latch", "bit", 1, None),
    ("private_calls", "Transmit and Receive", "Private Calls", "byte", 94, _named("Off", "On", "PTT")),
    ("squelch_vhf", "Transmit and Receive", "VHF Squelch", "byte", 102, [(v, "%d %%" % ((v - 1) * 5)) for v in range(1, 22)]),
    ("squelch_uhf", "Transmit and Receive", "UHF Squelch", "byte", 104, [(v, "%d %%" % ((v - 1) * 5)) for v in range(1, 22)]),
    # Byte 90 (the old DMR Filter) is reserved: the firmware does not read it. The RX Group
    # List always filters, as on a Motorola radio.
    ("cc_filter", "Transmit and Receive", "CC Filter", "part", (92, 0x01), [(0, "Off"), (1, "On")]),
    ("ts_filter", "Transmit and Receive", "TS Filter", "part", (92, 0x02), [(0, "Off"), (2, "On")]),
    ("analog_filter", "Transmit and Receive", "Analog Filter", "byte", 93, _named("None", "CTCSS and DCS")),
    ("filter_time", "Transmit and Receive", "DMR Filter Time", "byte", 91, _seconds(2, 90)),
    ("crc_ignored", "Transmit and Receive", "DMR CRC Check", "clear", 12, None),

    ("scan_mode", "Scan", "Scan Mode", "byte", 84, _named("Hold", "Pause", "Stop")),
    ("scan_delay", "Scan", "Scan Delay", "byte", 85, _seconds(1, 30)),
    ("scan_step", "Scan", "Scan Dwell Time", "byte", 88, _scan_steps()),
    ("scan_on_boot", "Scan", "Scan at Power-On", "bit", 7, None),

    # No clock on the radio's screen: Time in Header (option bit 26), Time Zone and Local Time (byte 12)
    # are gone. The CPS leaves them as they are.
    ("gps", "Time and Location", "GPS", "part", (111, 0x0F), _named("Not Detected", "Off", "On", "On, NMEA Output")),
    ("units", "Time and Location", "Units", "bit", 8, [(False, "Feet, mph"), (True, "Meters, km/h")]),
    # Firmware 1.3.56: byte 83 (was txFreqLimited) and byte 82
    # (was extendedInfosOnScreen), neither read by the firmware before. Bearing is shown in the
    # order True / Magnetic / Grid; the radio's numbers are 0 True, 1 Grid, 2 Magnetic.
    ("coordinate_format", "Time and Location", "Coordinate Format", "choice", 83, _named("Decimal Degrees", "MGRS", "UTM", "DMS")),
    ("bearing", "Time and Location", "Bearing", "choice", 82, [(0, "True"), (2, "Magnetic"), (1, "Grid")]),
    # Firmware 1.3.5: the byte that was the Hotspot type. 0xD0 is Off, each other value is On.
    ("dmr_position", "Time and Location", "Send Position on DMR", "unless", (87, 0xD0), None),

    ("auto_power_off", "Power and Battery", "Auto Power Off", "byte", 106,
     [(0, "Off")] + [(v, "%.1f h" % (v / 2)) for v in range(1, 25)]),
    ("apo_with_rf", "Power and Battery", "Auto Power Off, RX Resets Time", "bit", 13, None),
    # Off or On. The radio reads each value other than 0 as On: see settings_of().
    ("eco_level", "Power and Battery", "Batt Saver", "byte", 105, [(0, "Off"), (1, "On")]),
    ("voltage_offset", "Power and Battery", "Battery Voltage Correction", "part", (101, 0x0F),
     [(v, "%+.1f V" % ((v - 5) / 10)) for v in range(11)]),
    ("temperature_offset", "Power and Battery", "Temperature Correction", "signed", 100,
     [(v, "%+.1f °C" % (v / 2)) for v in range(-20, 21)]),

    ("sb1_short", "Buttons and Keypad", "Side Button 1, Short Press", "table", ADDR_BUTTONS + 0, _PRESS),
    ("sb1_long", "Buttons and Keypad", "Side Button 1, Long Press", "table", ADDR_BUTTONS + 1, _LONG),
    ("sb1_knob", "Buttons and Keypad", "Side Button 1, Hold + Knob", "table", ADDR_BUTTONS + 4, _KNOB),
    ("sb2_short", "Buttons and Keypad", "Side Button 2, Short Press", "table", ADDR_BUTTONS + 2, _PRESS),
    ("sb2_long", "Buttons and Keypad", "Side Button 2, Long Press", "table", ADDR_BUTTONS + 3, _LONG),
    ("sb2_knob", "Buttons and Keypad", "Side Button 2, Hold + Knob", "table", ADDR_BUTTONS + 5, _KNOB),
    ("star_long", "Buttons and Keypad", "* Key, Long Press", "table", ADDR_BUTTONS + 6, _PRESS),
    ("hash_long", "Buttons and Keypad", "# Key, Long Press", "table", ADDR_BUTTONS + 7, _PRESS),
    ("updown_short", "Buttons and Keypad", "Up/Down Keys, Short Press", "table", ADDR_BUTTONS + 8, _UPDOWN_SHORT),
    ("updown_long", "Buttons and Keypad", "Up/Down Keys, Long Press", "table", ADDR_BUTTONS + 9, _UPDOWN_LONG),
    ("auto_lock", "Buttons and Keypad", "Keypad Auto Lock", "byte", 109, [(0, "Off")] + [(v, "%g min" % (v / 2)) for v in range(1, 31)]),
    # Firmware 1.3.46, option bit 29 (BIT_KNOB_FREE_WHEN_LOCKED); clear = the knob locks, as before.
    ("knob_when_locked", "Buttons and Keypad", "Channel Knob When Locked", "bit", 29, [(False, "Locked"), (True, "Free")]),
    ("key_long", "Buttons and Keypad", "Key Long Press Time", "byte", 107, [(v, "%.1f s" % (v / 10)) for v in range(1, 91)]),
    ("key_repeat", "Buttons and Keypad", "Key Repeat Time", "byte", 108, [(v, "%.1f s" % (v / 10)) for v in range(1, 91)]),
    ("channels_read_only", "Buttons and Keypad", "Channels Read Only", "bit", 27, None),
)

NAMES = tuple(f[0] for f in FIELDS)

# The settings that a Radio Type does not use. The window
# does not show them, and a Write leaves their bytes as the radio has them, so a codeplug can go
# from one Radio Type to the other and back.
_NO_EFFECT = ("last_talker_time", "large_text")     # on no radio: the firmware does nothing with them
_DM32_NO_EFFECT = _NO_EFFECT + (
    "temperature_offset",       # no temperature sensor is known
    "mic_gain_fm",
    "volume_indicator", "volume_color",     # no volume bar
)
NOT_USED = {
    "5w": frozenset(_NO_EFFECT),
    "10w": frozenset(_NO_EFFECT),
    "dm32": frozenset(_DM32_NO_EFFECT),
    "db25": frozenset(NAMES),   # its firmware does not read the settings record yet
}


# A radio with no GPS receiver does not use these. Not here: Coordinate Format and Units, because such a
# radio still shows the position of a caller.
GPS_ON, GPS_NMEA = 2, 3
GPS_ONLY = frozenset(("gps", "bearing", "dmr_position"))


def used(name, variant, gps=None):
    """True: a radio of this Radio Type ("5w", "dm32", ...) uses this setting. `gps`: model.Identity.gps;
    only a clear "none" (False) counts."""
    return name not in NOT_USED.get(variant, ()) and not (gps is False and name in GPS_ONLY)


def choices(field, variant):
    """The values that the window offers for this Radio Type. A DM32 has no USB: no NMEA output."""
    return [v for v in allowed(field) if not (field[0] == "gps" and variant == "dm32" and v == GPS_NMEA)]


def shown(name, value, variant):
    """The value that the window shows. The codeplug keeps its own value until the user changes it."""
    return GPS_ON if name == "gps" and variant == "dm32" and value == GPS_NMEA else value


def hint(name, variant):
    return "The GPS receiver." if name == "gps" and variant == "dm32" else HINTS[name]


def for_radio(settings, variant, gps=None):
    """The settings without those that this radio does not use; None if none are left."""
    if settings is None or (variant not in NOT_USED and gps is not False):
        return settings
    left = {name: value for name, value in settings.items() if used(name, variant, gps)}
    return left if any(name in NAMES for name in left) else None

# What each setting does: the hint that the window shows at the pointer.
HINTS = {
    'display_mode':
        'Day colors or Night colors.',
    'brightness_day':
        'Display brightness when the Day colors are in use.',
    'brightness_night':
        'Display brightness when the Night colors are in use.',
    'brightness_min':
        'Display brightness after the backlight times out. 0 % turns the backlight off. Must be lower than the Day Brightness and the Night Brightness.',
    'backlight_mode':
        'What turns the backlight on. Auto: keys, buttons, knobs and received calls. Buttons: keys and side buttons only. None: only a button with the function Backlight.',
    'backlight_timeout':
        'The length of time the backlight remains on.',
    'screen_inverted':
        'Inverted swaps the light and dark colors.',
    'large_text':
        "2 shows the radio's messages in large text.",
    'contact_order':
        "Where a caller's name is looked up first: the Contacts, the ID database, or the Talker Alias the caller sends.",
    'last_talker_time':
        "The length of time the last caller's name remains on the display.",
    'volume_indicator':
        'Display a volume bar when the volume knob is turned.',
    'volume_color':
        'Display the volume bar in color.',
    'leds':
        'The TX/RX LED on the top of the radio.',
    'key_beep':
        'A tone each time a key is pressed.',
    'beep_volume':
        'How loud the tones are, compared with speech.',
    'timeout_beep':
        'A warning tone before the transmission times out (see Time-Out Timer in the channel).',
    'tx_beep':
        'A tone at the start of a transmission, at its end, or both. For digital and analog channels.',
    'talk_permit_delay':
        'How long after you push the PTT button the radio gives the start tone. The radio transmits from the push. '
        'Start to talk at the tone: then a radio that scans has time to find the call. Only when TX Beep is Start '
        'or Start and Stop.',
    'rx_beep':
        'Beeps when a signal starts and ends (Carrier), or when a caller starts and stops (Talker).',
    'talker_beep':
        'Beeps when a caller stops, or when a caller starts and stops.',
    'mic_gain_dmr':
        'Microphone level on digital channels. 0 dB is normal.',
    'mic_gain_fm':
        'Microphone level on analog channels. 0 dB is normal.',
    'rx_agc':
        'Evens out the volume of received DMR speech, so quiet and loud callers sound alike.',
    'tx_inhibit':
        'Receive only. The radio does not transmit.',
    'squelch_vhf':
        'Squelch for analog VHF channels that have Squelch set to From Radio.',
    'squelch_uhf':
        'Squelch for analog UHF channels that have Squelch set to From Radio.',
    'private_calls':
        'Off ignores Private Calls. On lets you accept or reject each one. PTT answers a Private Call when you press PTT.',
    'cc_filter':
        "Hear only calls that match the channel's Color Code.",
    'ts_filter':
        "Hear only calls that are on the channel's Time Slot.",
    'analog_filter':
        'An analog channel opens only for its CTCSS tone or DCS code. None lets every signal through.',
    'filter_time':
        'How long the radio stays on a talkgroup after a call ends.',
    'crc_ignored':
        'Off accepts DMR data that contains errors. For testing only.',
    'ptt_latch':
        'Press PTT once to start transmitting and again to stop.',
    'scan_mode':
        'What the VFO scan does when it finds a signal. Hold: stay until the signal ends, then wait for the Scan Delay. Pause: stay for the Scan Delay. Stop: end the scan there. The zone scan does not use this setting.',
    'scan_delay':
        'How long the VFO scan stays on a frequency that has a signal. The zone scan does not use this setting.',
    'scan_step':
        'How long a scan listens on each channel.',
    'scan_on_boot':
        'Start scanning when the radio is turned on.',
    'welcome_1':
        "The first line of text shown when the radio is turned on. Leave empty for no text. Other DMR radios also see the 2 lines as this radio's name.",
    'welcome_2':
        'The second line of text shown when the radio is turned on.',
    'units':
        'Units for distance, altitude and speed on the radio.',
    'channels_read_only':
        'Changes made to a channel on the radio are not kept.',
    'gps':
        'The GPS receiver. NMEA output also sends the GPS data to the USB port.',
    'coordinate_format':
        'How the radio shows positions. DMS is degrees, minutes and seconds.',
    'bearing':
        'The north that the radio uses for bearings. Magnetic uses the World Magnetic Model.',
    'auto_lock':
        'Lock the keypad after this long with no key press.',
    'knob_when_locked':
        'With Free, a turn of the channel knob still changes the channel while the keypad is locked.',
    'key_long':
        'How long a key must be held to count as a long press.',
    'key_repeat':
        'How quickly a key repeats while it is held.',
    'auto_power_off':
        'Turn the radio off after this long with no key press.',
    'apo_with_rf':
        'A received signal also resets the Auto Power Off time.',
    'eco_level':
        'On: after 30 seconds with no call and no key press, the receiver switches off and on again and again. This '
        'saves battery, but the first part of a call can be missed. Off: the receiver is always on.',
    'dmr_position':
        'Position shared on DMR channels.',
    'temperature_offset':
        'Corrects the temperature the radio shows.',
    'voltage_offset':
        'Corrects the battery voltage the radio shows.',
    'sb1_short':
        'What a short press of Side Button 1 (the upper side button) does on the channel screen and on the VFO screen.',
    'sb1_long':
        'What a long press of Side Button 1 does. Monitor opens the squelch while you hold the button.',
    'sb1_knob':
        'What the channel knob changes while you hold Side Button 1. Unassigned: the knob changes the channel. '
        'TX Power changes the Channel Power of the selected channel.',
    'sb2_short':
        'What a short press of Side Button 2 (the lower side button) does on the channel screen and on the VFO screen.',
    'sb2_long':
        'What a long press of Side Button 2 does. Monitor opens the squelch while you hold the button.',
    'sb2_knob':
        'What the channel knob changes while you hold Side Button 2. Unassigned: the knob changes the channel. '
        'TX Power changes the Channel Power of the selected channel.',
    'star_long':
        'What a long press of the * key does, on the channel screen and on the VFO screen. Keypad Lock locks '
        'the keypad only; the PTT button still works. To unlock, hold the key for 4 seconds. '
        'With Unassigned, a long press gives an error tone.',
    'hash_long':
        'What a long press of the # key does, on the channel screen and on the VFO screen. With Keypad Lock, '
        'hold the key for 4 seconds to unlock. With Unassigned, a long press gives an error tone.',
    'updown_short':
        'What a short press of the Up key or the Down key does on the channel screen. Zone Up/Down selects the '
        'next or the previous zone.',
    'updown_long':
        'What the Up key or the Down key does while you hold it. Squelch Up/Down changes the squelch of an analog '
        'channel one step at a time until you release the key.',
}


def layout(image):
    """The mark of the settings layout in a codeplug."""
    return struct.unpack_from("<L", image, ADDR)[0]


def known(image):
    return layout(image) == KNOWN_LAYOUT


def _text(raw):
    return raw.split(b"\x00")[0].split(b"\xff")[0].decode("ascii", "replace").strip()


def _table_byte(name, values, byte):
    """One byte of the table at 0x7560 as the radio reads it."""
    good = [v for v, _ in values]
    if byte == 1 and 1 not in good:             # Monitor where it is not possible: the radio reads Unassigned
        return 0
    if byte == PRESS_RESERVED and values in (_PRESS, _LONG) or byte == KNOB_REMOVED and values is _KNOB:
        return 0
    return byte if byte in good else STANDARD[name]


def _get(record, kind, where, values=None):
    if kind == "choice":
        return record[where] if record[where] in [v for v, _ in values] else values[0][0]
    if kind == "mode":
        bits = struct.unpack_from("<L", record, BITS)[0]
        return 2 if bits & (1 << 16) and bits & (1 << 17) else 1        # bit 16 clear: no choice made, Day
    if kind == "byte":
        return record[where]
    if kind == "signed":
        return struct.unpack_from("<b", record, where)[0]
    if kind == "word":
        return struct.unpack_from("<H", record, where)[0]
    if kind == "part":
        return record[where[0]] & where[1]
    if kind == "unless":
        return record[where[0]] != where[1]
    is_set = bool(struct.unpack_from("<L", record, BITS)[0] & (1 << where))
    return is_set if kind == "bit" else not is_set


def _set_bit(record, number, on):
    bits = struct.unpack_from("<L", record, BITS)[0]
    struct.pack_into("<L", record, BITS, bits | (1 << number) if on else bits & ~(1 << number))


def _put(record, kind, where, value):
    if kind == "mode":
        _set_bit(record, 16, True)
        _set_bit(record, 17, value == 2)
    elif kind in ("byte", "choice"):
        record[where] = value
    elif kind == "signed":
        struct.pack_into("<b", record, where, value)
    elif kind == "word":
        struct.pack_into("<H", record, where, value)
    elif kind == "part":
        record[where[0]] = (record[where[0]] & ~where[1] & 0xFF) | value
    elif kind == "unless":
        if not value:
            record[where[0]] = where[1]
        elif record[where[0]] == where[1]:      # On: a value that is already On stays
            record[where[0]] = 0
    else:
        _set_bit(record, where, bool(value) if kind == "bit" else not value)


BACKLIGHT_MODES = (0, 3, 4)     # any other byte, also the old Squelch (1) and Manual (2), is Auto; a Write puts the 0 in the radio

def with_record(image):
    """The codeplug of a radio on a cable with a settings record. Such a radio works without one, with its standard
    values, and makes none by itself. This is the same record (s6_settings_default_rec in the firmware of the DM32),
    so the radio works as before. Only where the place is empty: a UV390 makes its own."""
    if layout(image) != 0xFFFFFFFF:
        return image
    record = bytearray(SIZE)
    record[0:4] = struct.pack("<L", KNOWN_LAYOUT)
    for at, value in ((7, 0x7F), (12, 64), (13, 3), (71, 2), (72, 4), (73, 5), (74, 4), (78, 100), (79, 100), (85, 5),
                      (91, 10), (92, 3), (93, 1), (101, 0x75), (102, 10), (103, 10), (104, 10), (105, 1), (107, 5),
                      (108, 3)):
        record[at] = value
    return image[:ADDR] + bytes(record) + image[ADDR + SIZE:]


def settings_of(image):
    """The settings of a codeplug, with the option off. None if the layout
    of the settings is not known."""
    if not known(image):
        return None
    record = image[ADDR:ADDR + SIZE]
    out = {"write": False}
    for name, _, _, kind, where, size in FIELDS:
        out[name] = (_text(image[where:where + size]) if kind == "text" else
                     _table_byte(name, size, image[where]) if kind == "table" else _get(record, kind, where, size))
    out["eco_level"] = 1 if out["eco_level"] else 0     # Batt Saver: the old Low, Med and High are On
    if out["backlight_mode"] not in BACKLIGHT_MODES:
        out["backlight_mode"] = 0
    if out["scan_step"] not in SCAN_STEPS:
        out["scan_step"] = 0
    return out


def allowed(field):
    """The values that a setting can have: a list, or (low, high) for a range."""
    name, _, _, kind, _, values = field
    if kind == "text":
        return [""]
    if values is None:
        return [False, True]
    if isinstance(values, tuple):
        return values[0], values[1]
    return [v for v, _ in values]


def value_text(field, value):
    """A value as the window and the listing show it."""
    values = field[5]
    if field[3] == "text":
        return value
    if values is None:
        return ON_OFF[bool(value)]
    if isinstance(values, tuple):
        return ("%s %s" % (value, values[2])).strip()
    return next((text for v, text in values if v == value), "Unknown (%s)" % (value,))


def problems(settings):
    """Why the settings cannot be written. Empty if the option is off or the
    data is good."""
    out = []
    if not settings or not settings.get("write"):
        return out
    for field in FIELDS:
        name, label = field[0], field[2]
        if name not in settings:
            continue                                    # this setting stays as the radio has it
        value, good = settings[name], allowed(field)
        if field[3] == "text":
            if not isinstance(value, str) or len(value) > field[5] or not value.isascii() or not value.isprintable():
                out.append("The %s must have a maximum of %d characters, with no special characters."
                           % (label, field[5]))
            continue
        if isinstance(good, tuple):
            ok = isinstance(value, int) and not isinstance(value, bool) and good[0] <= value <= good[1]
        else:
            ok = any(value == g and type(value) is type(g) for g in good)
        if not ok:
            out.append("The value of the setting %s is not permitted." % label)
    low = settings.get("brightness_min")
    if not out and isinstance(low, int) and low and any(
            low >= settings[n] for n in ("brightness_day", "brightness_night") if isinstance(settings.get(n), int)):
        out.append("The Timeout Brightness must be less than the Day Brightness and the Night Brightness.")
    return out


# "Settings Updated": when the firmware restores its default
# settings it sets this bit and saves it; at each start the bit shows the box, and only OK
# on the radio clears it, in RAM only. A Write ends with a restart without a save, so a
# Write that keeps the radio's settings bytes keeps the bit too: the box at every start.
NOTICE_AT = 0x606F
NOTICE_BIT = 0x10


def without_notice(image):
    """The image without the "Settings Updated" bit. Other bytes stay."""
    if not known(image) or not image[NOTICE_AT] & NOTICE_BIT:
        return image
    out = bytearray(image)
    out[NOTICE_AT] &= ~NOTICE_BIT & 0xFF
    return bytes(out)


def apply_settings(settings, image):
    """The codeplug `image` with the settings in it, if the option is on.
    Every other byte stays."""
    if not settings or not settings.get("write"):
        return image
    found = problems(settings)
    if found:
        raise ValueError(found[0])
    if not known(image):
        raise ValueError("The radio has settings of an unknown layout (0x%04X). The settings cannot be written."
                         % layout(image))
    record = bytearray(image[ADDR:ADDR + SIZE])
    out = bytearray(image)
    for name, _, _, kind, where, size in FIELDS:
        if name not in settings:
            continue
        if kind == "table":
            # The same function: the byte stays. Not where firmware before UV390 1.5.2 reads a talkgroup function:
            # a knob that is Unassigned (3, or an empty byte of Side Button 2), and the old Up/Down Short Press.
            old = (size is _KNOB and settings[name] == 0) or (size is _UPDOWN_SHORT and image[where] == UPDOWN_REMOVED)
            if old or settings[name] != _table_byte(name, size, image[where]):
                out[where] = settings[name]
        elif kind == "choice":
            if settings[name] != _get(record, kind, where, size):          # the radio reads the same: the byte stays
                _put(record, kind, where, settings[name])
        elif kind != "text":
            _put(record, kind, where, settings[name])
        elif settings[name] != _text(image[where:where + size]):        # the same text: the bytes stay
            out[where:where + size] = settings[name].encode("ascii").ljust(size, b"\xff")
    out[ADDR:ADDR + SIZE] = record
    return bytes(out)


def same(a, b):
    """True if 2 sets of settings have the same values (the option is not a value)."""
    a, b = a or {}, b or {}
    return all(a.get(n) == b.get(n) for n in NAMES)
