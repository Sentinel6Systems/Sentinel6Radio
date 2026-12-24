# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Channels from a list file of a repeater directory.

Two CSV forms are read, told apart by their column names:

  RepeaterBook   Output Freq, Input Freq, Uplink Tone, Downlink Tone, Call,
                 Location, Modes, Digital Access
  CHIRP          Name, Frequency, Duplex, Offset, Tone, rToneFreq, cToneFreq,
                 DtcsCode, DtcsPolarity, Mode, Comment, RxDtcsCode, CrossMode
                 (a CHIRP file marks every digital repeater "DIG" and has no
                 Color Code, so only its FM lines can become channels)

Each line becomes a row: a dict with the values of a channel as the Template
keeps them (name, mode "FM" / "DMR", rx_mhz, tx_mhz, rx_tone, tx_tone, wide,
colour_code, rx_only) and "note": None, or the reason that the line cannot
become a channel. Nothing here knows a radio: the limits of a radio (bands,
free channel numbers) are examined where the rows go into a codeplug.

The directions are those of the radio: it receives on the output frequency of
a repeater and transmits on its input frequency; the uplink tone is the one
the radio sends (TX Tone), the downlink tone the one it listens for.
"""

import csv
import io
from pathlib import Path

NAME_SIZE = 16


class ImportProblem(Exception):
    """The file cannot be used. The text says why."""


def _text(path):
    data = Path(path).read_bytes()
    for encoding in ("utf-8-sig", "latin-1"):
        try:
            return data.decode(encoding)
        except UnicodeDecodeError:
            continue
    raise ImportProblem("The file cannot be read as text.")


def name16(*parts):
    """A channel name from the parts: English keyboard characters only, 16 at most."""
    text = " ".join(p for p in parts if p)
    text = "".join(c if 0x20 <= ord(c) <= 0x7E else " " for c in text)
    return " ".join(text.split())[:NAME_SIZE].strip()


def tone(text):
    """'' / 'CSQ' to None, '141.3' to '141.3 Hz', 'D411' to 'DCS 411N'. Raises ValueError."""
    text = (text or "").strip().upper()
    if text in ("", "CSQ", "NONE", "OFF"):
        return None
    if text.startswith("D"):
        code, inverted = text[1:].rstrip("NIR"), text.endswith(("I", "R"))
        if len(code) != 3 or any(c not in "01234567" for c in code):
            raise ValueError(text)
        return "DCS %s%s" % (code, "I" if inverted else "N")
    value = float(text.replace("HZ", ""))
    if not 60 <= value <= 260:
        raise ValueError(text)
    return "%.1f Hz" % value


def _row(name):
    return {"name": name, "mode": "FM", "rx_mhz": None, "tx_mhz": None, "rx_tone": None, "tx_tone": None,
            "wide": True, "colour_code": 1, "rx_only": False, "note": None, "remark": None}


def _mhz(text):
    return round(float(text.strip()), 5)


def _repeaterbook(line):
    row = _row(name16(line.get("Call"), line.get("Location")))
    try:
        row["rx_mhz"] = _mhz(line["Output Freq"])
        row["tx_mhz"] = _mhz(line.get("Input Freq") or line["Output Freq"])
    except (ValueError, AttributeError):
        row["note"] = "The frequency is not a number."
        return row
    modes = (line.get("Modes") or "").upper().split()
    if "FM" in modes:
        try:
            row["tx_tone"], row["rx_tone"] = tone(line.get("Uplink Tone")), tone(line.get("Downlink Tone"))
        except ValueError:
            row["note"] = "The tone is not a CTCSS frequency or a DCS code."
    elif "DMR" in modes:
        row["mode"] = "DMR"
        access = (line.get("Digital Access") or "").strip()
        if access.isdigit() and int(access) <= 15:
            row["colour_code"] = int(access)
        else:
            row["note"] = "The file gives no Color Code."
    else:
        row["mode"] = None
        row["note"] = "%s: the radio has only FM and DMR." % (" ".join(modes) or "No mode")
    return row


def _chirp(line):
    row = _row(name16(line.get("Name"), line.get("Comment")))
    try:
        row["rx_mhz"] = _mhz(line["Frequency"])
        duplex = (line.get("Duplex") or "").strip().lower()
        offset = float((line.get("Offset") or "0").strip() or 0)
        row["tx_mhz"] = round({"+": row["rx_mhz"] + offset, "-": row["rx_mhz"] - offset,
                               "split": offset}.get(duplex, row["rx_mhz"]), 5)
        row["rx_only"] = duplex == "off"
    except (ValueError, AttributeError):
        row["note"] = "The frequency is not a number."
        return row
    mode = (line.get("Mode") or "FM").strip().upper()
    if mode in ("FM", "NFM"):
        row["wide"] = mode == "FM"
        kind = (line.get("Tone") or "").strip().upper()
        try:
            if kind == "TONE":
                row["tx_tone"] = tone(line.get("rToneFreq"))
            elif kind == "TSQL":
                row["tx_tone"] = row["rx_tone"] = tone(line.get("cToneFreq"))
            elif kind == "DTCS":
                polarity = ((line.get("DtcsPolarity") or "NN").strip().upper() + "NN")[:2]
                code = (line.get("DtcsCode") or "").strip().zfill(3)
                row["tx_tone"], row["rx_tone"] = tone("D" + code + polarity[0]), tone("D" + code + polarity[1])
            elif kind == "CROSS":               # "Tone->DTCS": what the radio sends -> what it listens for
                polarity = ((line.get("DtcsPolarity") or "NN").strip().upper() + "NN")[:2]
                sends, _, hears = (line.get("CrossMode") or "").strip().upper().partition("->")
                dcs = lambda column, way: tone("D" + (line.get(column) or "").strip().zfill(3) + way)
                row["tx_tone"] = {"TONE": lambda: tone(line.get("rToneFreq")),
                                  "DTCS": lambda: dcs("DtcsCode", polarity[0]), "": lambda: None}[sends]()
                row["rx_tone"] = {"TONE": lambda: tone(line.get("cToneFreq")),
                                  "DTCS": lambda: dcs("RxDtcsCode" if line.get("RxDtcsCode") else "DtcsCode",
                                                      polarity[1]), "": lambda: None}[hears]()
            elif kind not in ("", "OFF"):
                row["note"] = "Tone mode %s: the radio does not have it." % kind
        except (ValueError, KeyError):
            row["note"] = "The tone is not a CTCSS frequency or a DCS code."
    elif mode == "DMR":
        row["mode"] = "DMR"                 # a CHIRP file has no column for the Color Code
        row["remark"] = "The file gives no Color Code. Color Code 1 is used. Set the correct Color Code."
    elif mode == "DIG":
        row["mode"] = None
        row["note"] = "The file does not say which digital mode or Color Code. Use the RepeaterBook CSV file."
    else:
        row["mode"] = None
        row["note"] = "%s: the radio has only FM and DMR." % mode
    return row


FORMS = (("RepeaterBook", ("Output Freq", "Call", "Modes"), _repeaterbook),
         ("CHIRP", ("Frequency", "Name", "Duplex"), _chirp))


def rows_of(text):
    """(name of the form, rows) for the text of a CSV file. Raises ImportProblem."""
    lines = csv.DictReader(io.StringIO(text))
    columns = [c.strip() for c in (lines.fieldnames or [])]
    lines.fieldnames = columns
    for name, needed, make in FORMS:
        if all(c in columns for c in needed):
            rows = [make(line) for line in lines if any((v or "").strip() for v in line.values() if isinstance(v, str))]
            if not rows:
                raise ImportProblem("The file has no channels.")
            for row in rows:
                if not row["name"] and not row["note"]:
                    row["name"] = ("%.4f" % row["rx_mhz"])[:NAME_SIZE]
            return name, rows
    raise ImportProblem("The columns of the file are not those of a RepeaterBook CSV file or a CHIRP CSV file.")


def rows(path):
    try:
        return rows_of(_text(path))
    except OSError as e:
        raise ImportProblem("The file cannot be opened: %s" % e)
    except csv.Error:
        raise ImportProblem("The file is not a CSV file.")
