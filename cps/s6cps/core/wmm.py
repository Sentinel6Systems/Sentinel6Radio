# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The World Magnetic Model for the radio's Magnetic bearing (firmware 1.3.56, CPS-CONTRACT "Magnetic model").

The model is NOAA NCEI / BGS's coefficient file (WMM.COF) and its official test values, both
public domain. WMM2025 comes with this software (data/wmm). A newer model that this software
got from the Internet or from a file is kept in <data folder>/wmm and used if it passes the
same checks. The radio gets the model as one 4 KB sector (sector()), in one of two flash
sectors; a Write sends it only to a radio whose model in use is different (plan()).

A model is used only if:
  - the coefficient file has its form: an epoch, a name, degree 12, 90 rows;
  - its test values give the three test points the radio checks (test_points());
  - this software's own calculation (field()) agrees with every official test value in the
    model's life (agrees()).
From the Internet, a newer model is taken only when 2 sites give the same coefficients and the
same test values.

The calculation is this software's own, from the equations of the WMM technical report
(spherical harmonics with Schmidt semi-normalised Legendre functions, WGS 84).
"""

import datetime
import io
import json
import math
import re
import struct
import urllib.parse
import zipfile
import zlib
from dataclasses import dataclass, field as _field
from pathlib import Path

from . import codec, paths

DATA = Path(__file__).resolve().parent.parent / "data"
BUILT_IN = DATA / "wmm"
SOURCES = DATA / "wmm_sources.json"
DEGREE = 12
ROWS = 90                           # n = 1..12, m = 0..n
LIFE = 5.0                          # years: a model is valid from its epoch for 5 years
SECTOR = 4096
USED = 1568                         # bytes of the sector the radio reads; the rest is 0xFF
ADDRESSES = (0x803000, 0x804000)    # the two model sectors (s6_wmm.h)
FIRMWARE = (1, 3, 56)               # the first firmware that takes a model
SOURCE_TEXT = b"NOAA/BGS coefficient file"
FILE_MAX = 2 * 1024 * 1024          # one page or file from the Internet
LINKS_MAX = 8                       # files followed from one page

# The agreement of this software's calculation with an official test value (the file gives
# 0.1 nT and 0.01 degrees).
NT_TOLERANCE = 0.5
DEG_TOLERANCE = 0.02

WGS84_A = 6378.137                  # km
WGS84_F = 1 / 298.257223563
REFERENCE_RADIUS = 6371.2           # km, the model's reference radius


class WmmError(Exception):
    pass


@dataclass
class Model:
    name: str                       # "WMM2025"
    epoch: float                    # 2025.0
    rows: list                      # 90 rows (g, h, g dot, h dot), in the order n = 1..12, m = 0..n
    tests: list = _field(default_factory=list)      # the official test values (TestValue), in the file's order
    cof: str = ""                   # the coefficient file, as it was read
    test_text: str = ""             # the test value file, as it was read

    @property
    def valid_until(self):
        """The last day of the model's life: 31 December 2029 for WMM2025."""
        return datetime.date(int(self.epoch + LIFE) - 1, 12, 31)

    def expired(self, today=None):
        return (today or datetime.date.today()) > self.valid_until

    def key(self):
        """What two copies of the same model have in common: the decoded coefficients."""
        return (self.name, self.epoch, tuple(tuple(r) for r in self.rows))


@dataclass
class TestValue:
    year: float
    height: float                   # km
    lat: float
    lon: float
    x: float
    y: float
    z: float
    h: float
    f: float
    incl: float
    decl: float


# -- reading NOAA's files --------------------------------------------------------------

def parse_cof(text):
    """A Model from the text of a coefficient file. Raises WmmError if it does not have its form."""
    lines = [ln for ln in str(text).splitlines() if ln.strip()]
    if not lines:
        raise WmmError("empty")
    head = lines[0].split()
    try:
        epoch = float(head[0])
        name = head[1].replace("-", "")
    except (IndexError, ValueError):
        raise WmmError("no epoch and name")
    if not re.fullmatch(r"[A-Za-z]{2,8}\d{4}", name) or not 2000 <= epoch <= 2100:
        raise WmmError("no epoch and name")
    rows = {}
    for ln in lines[1:]:
        words = ln.split()
        if words[0].startswith("9999"):
            break
        try:
            n, m = int(words[0]), int(words[1])
            values = tuple(float(v) for v in words[2:6])
        except (IndexError, ValueError):
            raise WmmError("a row is not correct")
        if len(values) != 4 or not all(math.isfinite(v) and abs(v) <= 100000 for v in values):
            raise WmmError("a row is not correct")
        if (n, m) in rows:
            raise WmmError("a row is there 2 times")
        rows[(n, m)] = values
    order = [(n, m) for n in range(1, DEGREE + 1) for m in range(n + 1)]
    if sorted(rows) != order:
        raise WmmError("not degree 12")
    return Model(name, epoch, [rows[k] for k in order], cof=str(text))


def parse_tests(text):
    """The test values in the text of a test value file (lines of 11 or more numbers)."""
    out = []
    for ln in str(text).splitlines():
        if not ln.strip() or ln.lstrip().startswith("#"):
            continue
        words = ln.split()
        try:
            v = [float(w) for w in words[:11]]
        except ValueError:
            continue
        if len(v) == 11 and all(math.isfinite(x) for x in v):
            out.append(TestValue(*v))
    return out


def with_tests(model, text):
    """The model with its test values. Raises WmmError if they are not the model's."""
    tests = [t for t in parse_tests(text) if model.epoch <= t.year < model.epoch + LIFE]
    if not tests:
        raise WmmError("no test values for %s" % model.name)
    model.tests, model.test_text = tests, str(text)
    test_points(model)
    if not agrees(model):
        raise WmmError("the test values do not agree with %s" % model.name)
    return model


# -- the field -----------------------------------------------------------------------

def field(model, year, lat, lon, height=0.0):
    """The field at a place and time: (X, Y, Z) in nT, north, east and down, on the WGS 84
    ellipsoid. `lat`, `lon` in degrees, `height` in km above the ellipsoid."""
    dt = year - model.epoch
    phi, lam = math.radians(lat), math.radians(lon)
    # geodetic to geocentric
    e2 = WGS84_F * (2 - WGS84_F)
    rc = WGS84_A / math.sqrt(1 - e2 * math.sin(phi) ** 2)
    p = (rc + height) * math.cos(phi)
    z = (rc * (1 - e2) + height) * math.sin(phi)
    r = math.hypot(p, z)
    phic = math.asin(z / r)
    c, s = math.sin(phic), math.cos(phic)           # cos and sin of the colatitude
    s = max(s, 1e-12)
    # Schmidt semi-normalised P(n, m) and dP/dtheta, rows n = 0..12
    P = [[0.0] * (DEGREE + 1) for _ in range(DEGREE + 1)]
    D = [[0.0] * (DEGREE + 1) for _ in range(DEGREE + 1)]
    P[0][0] = 1.0
    for n in range(1, DEGREE + 1):
        k = 1.0 if n == 1 else math.sqrt((2 * n - 1) / (2 * n))
        P[n][n] = k * s * P[n - 1][n - 1]
        D[n][n] = k * (c * P[n - 1][n - 1] + s * D[n - 1][n - 1])
        for m in range(n):
            a = math.sqrt(n * n - m * m)
            b = math.sqrt((n - 1) ** 2 - m * m) if n - 1 > m else 0.0
            p2 = P[n - 2][m] if n >= 2 else 0.0
            d2 = D[n - 2][m] if n >= 2 else 0.0
            P[n][m] = ((2 * n - 1) * c * P[n - 1][m] - b * p2) / a
            D[n][m] = ((2 * n - 1) * (c * D[n - 1][m] - s * P[n - 1][m]) - b * d2) / a
    x = y = zz = 0.0
    i = 0
    for n in range(1, DEGREE + 1):
        ratio = (REFERENCE_RADIUS / r) ** (n + 2)
        for m in range(n + 1):
            g0, h0, gd, hd = model.rows[i]
            i += 1
            g, h = g0 + dt * gd, h0 + dt * hd
            cm, sm = math.cos(m * lam), math.sin(m * lam)
            x += ratio * (g * cm + h * sm) * D[n][m]
            y += ratio * m * (g * sm - h * cm) * P[n][m] / s
            zz -= ratio * (n + 1) * (g * cm + h * sm) * P[n][m]
    psi = phic - phi                                # back to the ellipsoid
    return (x * math.cos(psi) - zz * math.sin(psi), y, x * math.sin(psi) + zz * math.cos(psi))


def declination(model, year, lat, lon, height=0.0):
    x, y, _ = field(model, year, lat, lon, height)
    return math.degrees(math.atan2(y, x))


def agrees(model):
    """True if this software's calculation agrees with every official test value of the model."""
    for t in model.tests:
        x, y, z = field(model, t.year, t.lat, t.lon, t.height)
        h = math.hypot(x, y)
        incl = math.degrees(math.atan2(z, h))
        decl = math.degrees(math.atan2(y, x))
        if max(abs(x - t.x), abs(y - t.y), abs(z - t.z), abs(h - t.h)) > NT_TOLERANCE:
            return False
        if max(abs(incl - t.incl), abs(decl - t.decl)) > DEG_TOLERANCE:
            return False
    return True


# -- the sector the radio takes ---------------------------------------------------------

def test_points(model):
    """The three test points the radio checks (firmware tools/wmm_sector.py): at height 0, the first
    epoch value at 80 N 0 E, and the last values at the equator 120 E and at 80 S 240 E."""
    first = min(t.year for t in model.tests)
    last = max(t.year for t in model.tests)
    out = []
    for year, lat, lon in ((first, 80.0, 0.0), (last, 0.0, 120.0), (last, -80.0, 240.0)):
        found = [t for t in model.tests if t.height == 0 and (t.year, t.lat, t.lon) == (year, lat, lon)]
        if len(found) != 1:
            raise WmmError("the test values do not have the three test points")
        out.append(found[0])
    return out


def sector(model, sequence):
    """The 4 KB sector for the radio (layout: firmware s6_wmm.h)."""
    body = bytearray(b"S6WM") + bytes([1, DEGREE]) + struct.pack("<HI", ROWS, sequence & 0xFFFFFFFF)
    body += model.name.encode("ascii")[:15].ljust(16, b"\0")
    body += struct.pack("<ff", model.epoch, model.epoch + LIFE)
    body += SOURCE_TEXT[:27].ljust(28, b"\0")
    for row in model.rows:
        body += struct.pack("<4f", *row)
    for t in test_points(model):
        body += struct.pack("<4fi", t.year, t.lat, t.lon, t.height, int(round(t.decl * 100)))
    body += struct.pack("<I", zlib.crc32(bytes(body)) & 0xFFFFFFFF)
    assert len(body) == USED
    return bytes(body) + b"\xff" * (SECTOR - USED)


@dataclass
class Held:
    """What one of the radio's two sectors holds."""
    state: str                      # "empty", "model" or "other" (not a model the radio would use)
    sequence: int = 0
    epoch: float = 0.0


def held(raw):
    """Look at a sector read from the radio: its header, its CRC and its dates, as the radio does
    (the radio also checks the test points; a sector this software did not write is "other")."""
    raw = bytes(raw[:SECTOR])
    if len(raw) < USED:
        return Held("other")
    if all(b == 0xFF for b in raw[:USED]):
        return Held("empty")
    if raw[:6] != b"S6WM\x01" + bytes([DEGREE]) or struct.unpack_from("<H", raw, 6)[0] != ROWS or raw[27] != 0:
        return Held("other")
    if zlib.crc32(raw[:USED - 4]) & 0xFFFFFFFF != struct.unpack_from("<I", raw, USED - 4)[0]:
        return Held("other")
    epoch, until = struct.unpack_from("<ff", raw, 28)
    if not (2000 <= epoch <= 2100 and epoch < until <= epoch + 6):
        return Held("other")
    return Held("model", struct.unpack_from("<I", raw, 8)[0], epoch)


def plan(model, sectors):
    """What a Write sends: (address, 4 KB) or None. `sectors`: the two sectors as read from the
    radio. Nothing is sent when the model the radio uses is this one, or a later one."""
    a, b = (held(s) for s in sectors)
    models = [(i, h) for i, h in enumerate((a, b)) if h.state == "model"]
    if len(models) == 2:
        newer = ((b.sequence - a.sequence) & 0xFFFFFFFF)
        use = 1 if 0 < newer < 0x80000000 else 0    # the higher sequence, as the radio picks it
    elif models:
        use = models[0][0]
    else:
        return ADDRESSES[0], sector(model, 1)
    in_use = (a, b)[use]
    if in_use.epoch > model.epoch:
        return None                                 # the radio has a later model: it is kept
    if bytes(sectors[use][:SECTOR]) == sector(model, in_use.sequence):
        return None
    return ADDRESSES[1 - use], sector(model, in_use.sequence + 1)


# -- the models this software has ------------------------------------------------------

def folder():
    return paths.home() / "wmm"


def _from_folder(where):
    out = []
    try:
        files = sorted(Path(where).glob("*.COF"))
    except OSError:
        return out
    for cof in files:
        try:
            tests = cof.with_name(cof.stem + "_TEST_VALUES.txt")
            out.append(with_tests(parse_cof(cof.read_text(encoding="ascii")), tests.read_text(encoding="ascii")))
        except (OSError, UnicodeError, WmmError):
            continue                                # a file that changed or is not complete is not used
    return out


def built_in():
    return _from_folder(BUILT_IN)[0]


def current(where=None):
    """The model to send to the radios: the latest one that passes the checks."""
    found = _from_folder(BUILT_IN) + _from_folder(where or folder())
    return max(found, key=lambda m: m.epoch)


def keep(model, where=None):
    """Keep a newer model in the data folder."""
    try:
        where = Path(paths.make_private_dir(where or folder()))
        for name, text in ((model.name + ".COF", model.cof), (model.name + "_TEST_VALUES.txt", model.test_text)):
            (where / name).unlink(missing_ok=True)
            paths.write_private(where / name, text.encode("ascii"))
    except (OSError, UnicodeError):
        raise WmmError("Unable to keep the World Magnetic Model in the data folder. Make sure that the data "
                       "folder is not full and that you can write to it.")
    return model


# -- a newer model ---------------------------------------------------------------------

NOT_KNOWN = "This file is not a World Magnetic Model that Sentinel6 CPS knows."


def _text(data):
    try:
        return data.decode("ascii")
    except UnicodeError:
        return None


# -- GeographicLib's layout --
# From its public page (geographiclib.sourceforge.io/C++/doc/magnetic.html): NAME.wmm is text,
# "KEY value" lines after a first line "WMMF-<version>"; NAME.wmm.cof is binary, little end first:
# the 8-byte ID of the .wmm, then NumModels + 1 + NumConstants sets, each: N and M (4-byte signed),
# C(n, m) in m-major order from C00, (M+1)(2N-M+2)/2 doubles, then S(n, m) in m-major order from
# m = 1, M(2N-M+1)/2 doubles. For a WMM: one set for the epoch, one for the change a year.
# The page does not give the unit: a file in tesla is read as nT (a g(1,0) under 1 is not nT).

def to_cof(name, epoch, rows):
    """NOAA's text layout for decoded coefficients (what keep() writes for a model from GeographicLib)."""
    lines = ["    %.1f            %s-%s" % (epoch, name[:-4], name[-4:])]
    i = 0
    for n in range(1, DEGREE + 1):
        for m in range(n + 1):
            lines.append("%3d%3d%10.1f%10.1f%11.1f%11.1f" % ((n, m) + tuple(rows[i])))
            i += 1
    return "\n".join(lines + ["9" * 48, "9" * 48]) + "\n"


def parse_geographiclib(header, data):
    """A Model from GeographicLib's NAME.wmm (text) and NAME.wmm.cof (bytes). Raises WmmError."""
    lines = str(header).splitlines()
    if not lines or not re.fullmatch(r"WMMF-\d+", lines[0].strip()):
        raise WmmError("not a GeographicLib magnetic model")
    keys = {}
    for ln in lines[1:]:
        words = ln.split("#")[0].split(None, 1)
        if len(words) == 2:
            keys[words[0]] = words[1].strip()
    try:
        epoch = float(keys["Epoch"])
        name = next((v for v in (keys.get("Name", ""), keys.get("ID", "")[:7]) if re.fullmatch(r"wmm\d{4}", v, re.I)), "")
        if not name or int(name[3:]) != epoch:
            raise WmmError("not a World Magnetic Model")
        if (int(keys.get("NumModels", 1)), int(keys.get("NumConstants", 0))) != (1, 0) or \
                keys.get("Normalization", "schmidt").lower() != "schmidt" or \
                keys.get("ByteOrder", "little").lower() != "little" or keys.get("Type", "linear") != "linear":
            raise WmmError("not a World Magnetic Model")
        ident = keys["ID"].encode("ascii")
    except (KeyError, ValueError, UnicodeError):
        raise WmmError("not a World Magnetic Model")
    if len(ident) != 8 or data[:8] != ident:
        raise WmmError("the files do not agree")
    at, sets = 8, []
    for _ in range(2):
        try:
            big_n, big_m = struct.unpack_from("<ii", data, at)
        except struct.error:
            raise WmmError("too short")
        if (big_n, big_m) != (DEGREE, DEGREE):
            raise WmmError("not degree 12")
        nc, ns = (big_m + 1) * (2 * big_n - big_m + 2) // 2, big_m * (2 * big_n - big_m + 1) // 2
        try:
            values = struct.unpack_from("<%dd" % (nc + ns), data, at + 8)
        except struct.error:
            raise WmmError("too short")
        at += 8 + 8 * (nc + ns)
        c, sn = {}, {}
        i = 0
        for m in range(big_m + 1):
            for n in range(m, big_n + 1):
                c[(n, m)] = values[i]
                i += 1
        for m in range(1, big_m + 1):
            for n in range(m, big_n + 1):
                sn[(n, m)] = values[i]
                i += 1
        sets.append((c, sn))
    if at != len(data):
        raise WmmError("not degree 12")
    scale = 1.0 if abs(sets[0][0][(1, 0)]) >= 1 else 1e9
    rows = []
    for n in range(1, DEGREE + 1):
        for m in range(n + 1):
            row = (sets[0][0][(n, m)], sets[0][1].get((n, m), 0.0), sets[1][0][(n, m)], sets[1][1].get((n, m), 0.0))
            rows.append(tuple(round(v * scale, 1) + 0.0 for v in row))
    if not all(math.isfinite(v) and abs(v) <= 100000 for row in rows for v in row):
        raise WmmError("a row is not correct")
    name = "WMM%d" % epoch
    return Model(name, epoch, rows, cof=to_cof(name, epoch, rows))


def _found_in(name, data, models, tests):
    """Sort one file: a coefficient file, a test value file, or a zip with them (NOAA's or
    GeographicLib's: NAME.wmm with NAME.wmm.cof)."""
    if data[:2] == b"PK":
        try:
            with zipfile.ZipFile(io.BytesIO(data)) as z:
                files = {info.filename: z.read(info) for info in z.infolist()
                         if not info.is_dir() and 0 < info.file_size <= FILE_MAX}
        except (zipfile.BadZipFile, OSError, ValueError, RuntimeError, NotImplementedError):
            return
        for member, got in files.items():
            if member.lower().endswith(".wmm") and member + ".cof" in files:
                try:
                    models.append(parse_geographiclib(got.decode("ascii"), files[member + ".cof"]))
                except (UnicodeError, WmmError):
                    pass
            elif not member.lower().endswith(".wmm.cof"):
                _found_in(member, got, models, tests)
        return
    text = _text(data)
    if text is None:
        return
    try:
        models.append(parse_cof(text))
        return
    except WmmError:
        pass
    if len(parse_tests(text)) >= 3:
        tests.append(text)


def _links(page, base):
    """The addresses on a page that look like a coefficient file or a test value file."""
    out, geographiclib = [], []
    for href in re.findall(r"""href\s*=\s*["']([^"'#]+)""", page, re.I):
        url = urllib.parse.urljoin(base, href.strip())
        low = urllib.parse.urlparse(url).path.lower()
        if not url.startswith("https://"):
            continue
        year = re.search(r"/wmm(\d{4})\.zip(/download)?$", low)     # GeographicLib's list: wmm2025.zip
        if year and not low.endswith("cof.zip"):
            if url not in [u for _, u in geographiclib]:
                geographiclib.append((int(year.group(1)), url))
        elif low.endswith("cof.zip") or low.endswith(".cof") or re.search(r"test_?values?\.txt$", low):
            if url not in out:
                out.append(url)
    newest = [u for _, u in sorted(geographiclib, reverse=True)[:2]]     # the 2 latest models of its list
    return (out + newest)[:LINKS_MAX]


def user_sources(file=None):
    """The operator's own sources (sources.txt): lines "wmm <https address>"."""
    codec.user_sources("", file)                    # makes the file with its notes if it is not there
    path = Path(file) if file is not None else codec.user_file()
    try:
        lines = path.read_text(encoding="utf-8").splitlines()
    except OSError:
        return []
    return [w[1] for w in (ln.split() for ln in lines) if len(w) >= 2 and w[0] == "wmm" and w[1].startswith("https://")]


def sources(file=SOURCES, user=None):
    """The addresses to try, in order: the operator's own, then those that come with the software."""
    try:
        built = [e["url"] for e in json.loads(Path(file).read_text(encoding="utf-8"))["sources"]
                 if str(e.get("url", "")).startswith("https://")]
    except (OSError, ValueError, KeyError, TypeError, AttributeError):
        built = []
    own = [] if user is False else user_sources(user)
    return own + [u for u in built if u not in own]


def _site(url):
    host = urllib.parse.urlparse(url).netloc.lower()
    return host[4:] if host.startswith("www.") else host


def _unable(tried, user):
    """The same form as for the voice codec file."""
    where = user if user else codec.user_file()
    return WmmError("Unable to get a newer World Magnetic Model from the Internet. %sSelect the file on this "
                    "computer, or add a source in %s." % ("".join(t + " " for t in tried), where))


def newer(now, get=codec.fetch, file=SOURCES, user=None):
    """A newer model than `now` from the Internet, checked, or None when the sources have no model
    later than `now`. Raises WmmError (with "site: reason" for each source)
    when no source gave a model, or when a later model did not pass the checks."""
    found = []                                      # (site, Model or test text)
    tried = []
    for url in sources(file, user):
        site = _site(url)
        try:
            data = get(url, FILE_MAX)
            models, tests = [], []
            _found_in(url, data, models, tests)
            page = _text(data) if not models and not tests else None
            for link in (_links(page, url) if page else []):
                try:
                    _found_in(link, get(link, FILE_MAX), models, tests)
                except codec.CodecError:
                    continue
            if not models and not tests:
                raise WmmError("No World Magnetic Model was found.")
            found += [(site, m) for m in models] + [(site, t) for t in tests]
        except (codec.CodecError, WmmError) as e:
            tried.append("%s: %s" % (site, e))
    models = [(s, m) for s, m in found if isinstance(m, Model)]
    if not models:
        raise _unable(tried, user)
    texts = [(s, t) for s, t in found if isinstance(t, str)]
    later = sorted({m.key(): m for s, m in models if m.epoch > now.epoch}.values(), key=lambda m: -m.epoch)
    for model in later:
        sites = {s for s, m in models if m.key() == model.key()}
        if len(sites) < 2:
            tried.append("%s: %s is on 1 site only." % (", ".join(sorted(sites)), model.name))
            continue
        agreed = {}
        for s, text in texts:
            mine = tuple((t.year, t.height, t.lat, t.lon, t.decl) for t in parse_tests(text)
                         if model.epoch <= t.year < model.epoch + LIFE)
            if mine:
                agreed.setdefault(mine, (set(), text))[0].add(s)
        for both, text in agreed.values():
            if len(both) >= 2:
                try:
                    return with_tests(Model(model.name, model.epoch, model.rows, cof=model.cof), text)
                except WmmError:
                    pass
        tried.append("%s: %s did not pass the checks." % (", ".join(sorted(sites)), model.name))
    if later:
        raise _unable(tried, user)
    return None


def from_file(path):
    """A model that the operator selected: NOAA's zip, or a .COF file with its test value file in the
    same folder. Raises WmmError (NOT_KNOWN) if it is not a model this software can check."""
    path = Path(path)
    models, tests = [], []
    try:
        if path.stat().st_size > FILE_MAX:
            raise WmmError(NOT_KNOWN)
        _found_in(path.name, path.read_bytes(), models, tests)
        if models and not tests:
            for other in sorted(path.parent.glob("*.txt")):
                if re.search(r"test_?values?", other.name, re.I) and other.stat().st_size <= FILE_MAX:
                    _found_in(other.name, other.read_bytes(), [], tests)
    except OSError:
        raise WmmError(NOT_KNOWN)
    for model in models:
        for text in tests:
            try:
                return with_tests(model, text)
            except WmmError:
                continue
    raise WmmError(NOT_KNOWN)
