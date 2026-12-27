# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""The cable link to the DM32 and the DB25, against a simulated radio (cable_sim.py). No serial
port is opened."""

import no_radio        # noqa: F401  first: no test reaches a real radio
import os
import sys
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from cable_sim import BLOCK, CableRadio                                       # noqa: E402
from s6cps import detect                                                      # noqa: E402
from s6cps.core import cablelink, gate, model, oglink, usbscan                # noqa: E402
from s6cps.devices import cable_radio, tyt_og                                         # noqa: E402

NAME_AND_ID = b"TEST\xff\xff\xff\xff" + bytes.fromhex("00001102")


def link_to(radio):
    return cablelink.CableLink("sim", connection=radio)


def cable(where, socket, serial=None):
    return model.Detected(model.CABLE, where, 0x1A86, 0x7523, port=where, product="USB Serial", serial=serial,
                          usb_port=socket)


def uv390(where="COM4", socket="1-9"):
    return model.Detected(model.OUR_FIRMWARE, where, 0x1FC9, 0x0094, port=where, usb_port=socket)


class WhoAreYou(unittest.TestCase):
    def test_the_question(self):
        """One short read, one time, with no byte before it."""
        radio = CableRadio()
        info = link_to(radio).ask()
        self.assertEqual(radio.requests, [bytes.fromhex("5209000000000040")])
        self.assertEqual((info.radio.key, info.locked, info.written), ("dm32", False, False))
        self.assertEqual(link_to(CableRadio("db25")).ask().radio.key, "db25")

    def test_other_answers_get_no_second_question(self):
        for mode, error in (("off", cablelink.NoAnswer), ("update", cablelink.UpdateMode),
                            ("other", cablelink.NotRecognized)):
            radio = CableRadio(mode=mode)
            with self.assertRaises(error):
                link_to(radio).ask()
            self.assertEqual(len(radio.requests), 1, mode)

    def test_a_radio_without_sentinel6_firmware(self):
        for radio in (CableRadio(number=6), CableRadio(info_version=3)):
            with self.assertRaises(cablelink.NotRecognized):
                link_to(radio).ask()

    def test_nothing_is_read_or_written_before_the_answer(self):
        radio = CableRadio()
        link = link_to(radio)
        with self.assertRaises(oglink.LinkError):
            link.read(oglink.AREA_FLASH, 0, 16)
        with self.assertRaises(oglink.LinkError):
            link.write_block(0, bytes(BLOCK))
        self.assertEqual(radio.requests, [])

    def test_hardware_id(self):
        self.assertEqual({cablelink.unit_of(bytes([n]) * 16) for n in range(256)}, {None})  # 16 equal bytes: no ID
        self.assertEqual(len({cablelink.unit_of(bytes(15) + bytes([n])) for n in range(1, 256)}), 255)
        self.assertEqual(len(cablelink.unit_of(bytes(range(16)))), 12)


class Identify(unittest.TestCase):
    def test_both_radios(self):
        for key, number in (("dm32", 0x5332), ("db25", 0x5325)):
            radio = CableRadio(key)
            radio.put(0xE0, NAME_AND_ID)
            ident = cable_radio.identify(link_to(radio))
            self.assertEqual((ident.variant_firmware, ident.platform_code, ident.radio_id, ident.radio_name),
                             (key, number, 1102, "TEST"))
            self.assertEqual((ident.firmware_version, ident.settings_layout), ("1.3.70", tyt_og.NO_MARK))
            self.assertEqual(ident.problems, [])

    def test_a_wiped_radio_and_one_with_no_hardware_id(self):
        radio = CableRadio(mode="locked", hardware_id=bytes(16))
        ident = cable_radio.identify(link_to(radio))
        self.assertTrue(ident.locked)
        self.assertIsNone(ident.unit)
        self.assertEqual(len(radio.requests), 1)        # nothing is read from a wiped radio

    def test_the_status(self):
        scan = model.ScanResult(devices=[cable("COM5", "1-2")])
        for mode, headline, advice in (
                ("off", "The radio does not answer", cablelink.NO_ANSWER[1]),
                ("other", "Radio not recognized", cablelink.NOT_RECOGNIZED[1]),
                ("update", "Radio in Firmware Update mode", cablelink.UPDATE_MODE[1])):
            st = detect.describe(scan, open_cable=lambda port, mode=mode: link_to(CableRadio(mode=mode)))
            self.assertEqual((st.headline, st.advice), (headline, advice))
            self.assertIsNone(st.identity)
        radio = CableRadio()
        radio.put(0xE0, NAME_AND_ID)
        st = detect.describe(scan, open_cable=lambda port: link_to(radio))
        self.assertEqual(st.identity.radio_id, 1102)
        self.assertTrue(radio.closed)


class ComesAndGoes(unittest.TestCase):
    """A cable stays on USB when its radio is off: the question that finds that."""

    def setUp(self):
        self.scan = model.ScanResult(devices=[cable("COM5", "1-2")])
        self.addCleanup(cablelink.let_go)

    def radio(self, **how):
        radio = CableRadio(**how)
        radio.put(0xE0, NAME_AND_ID)
        return radio

    def status(self, radio):
        return detect.describe(self.scan, open_cable=lambda port: link_to(radio))

    def ask(self, st, radio):
        radio.requests.clear()
        cablelink.let_go()
        return detect.has_changed(st, open_cable=lambda port: link_to(radio))

    def test_the_question(self):
        on, off = self.status(self.radio()), self.status(self.radio(mode="off"))
        same = self.radio()
        self.assertFalse(self.ask(on, same))
        self.assertEqual(same.requests, [cablelink.QUESTION])           # nothing more is sent
        self.assertTrue(self.ask(off, self.radio()))                    # turned on
        gone = self.radio(mode="off")
        self.assertTrue(self.ask(on, gone))                             # turned off: asked two times
        self.assertEqual(gone.requests, [cablelink.QUESTION] * 2)
        gone = self.radio(mode="off")
        self.assertFalse(self.ask(off, gone))                           # still off
        self.assertEqual(gone.requests, [cablelink.QUESTION, b"PSEARCH"])       # can have its maker's firmware now
        self.assertTrue(self.ask(off, self.radio(mode="maker")))
        self.assertTrue(self.ask(on, self.radio(hardware_id=bytes(range(16, 32)))))     # a different radio
        self.assertTrue(self.ask(on, self.radio(mode="update")))

    def test_the_cable_stays_open_until_a_command_or_another_program_needs_it(self):
        on, opened, radio = self.status(self.radio()), [], self.radio()

        def link(port):
            opened.append(port)
            return link_to(radio)
        for _ in range(5):
            self.assertFalse(detect.has_changed(on, open_cable=link))
        self.assertEqual((opened, radio.closed), (["COM5"], False))     # opened one time
        with self.assertRaises(oglink.LinkError):
            cablelink.open_port("no such port", pause=lambda s: None)   # a command opens the cable: ours is closed first
        self.assertTrue(radio.closed)
        radio.closed = False
        detect.has_changed(on, open_cable=link)
        with detect.RADIO_LOCK:
            detect.let_go()                                             # a command has the cable: not touched
            self.assertFalse(radio.closed)
        detect.let_go()
        self.assertTrue(radio.closed)
        detect.has_changed(on, open_cable=link)
        radio.pulled = True
        self.assertFalse(detect.has_changed(on, open_cable=link))       # the cable is out: closed, and USB shows it
        self.assertTrue(radio.closed)

    def test_no_question_while_something_still_comes_in(self):
        on, order = self.status(self.radio()), []

        class Talking(CableRadio):
            """It sends a part that is not an answer, and more after it."""
            def write(self, data):
                order.append("question")
                self.out = bytearray(b"\x00" + b"noise" * 20)

            def read(self, n):
                got = super().read(n)
                order.append("quiet" if not got else "data")
                return got
        self.assertTrue(self.ask(on, Talking()))
        second = order.index("question", 1)
        self.assertEqual(order[second - 1], "quiet")

    def test_a_cable_that_is_in_use(self):
        on = self.status(self.radio())
        cablelink.let_go()
        with detect.RADIO_LOCK:                                         # a command runs
            self.assertFalse(detect.has_changed(on, open_cable=lambda port: self.fail("opened")))

        def busy(port):
            raise oglink.LinkError("Unable to open")
        self.assertFalse(detect.has_changed(on, open_cable=busy))
        self.assertFalse(detect.RADIO_LOCK.locked())

    def test_who_is_asked(self):
        for mode, asked in (("ok", True), ("off", True), ("other", True), ("update", True)):
            radio = self.radio() if mode == "ok" else self.radio(mode=mode)
            self.assertEqual(detect.can_change(self.status(radio)), asked, mode)
        maker = detect.Status(device=self.scan.devices[0], headline="Radio with Baofeng firmware", maker_firmware="dm32")
        self.assertTrue(detect.can_change(maker))
        for st in (maker, self.status(self.radio(mode="update"))):      # only listened to
            radio = self.radio(mode="maker")
            self.assertFalse(self.ask(st, radio))
            self.assertEqual(radio.requests, [])
        self.assertFalse(detect.can_change(detect.Status()))

    def test_only_with_the_window_in_front(self):
        try:
            from s6cps.ui import app
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        on, strange = self.status(self.radio()), self.status(self.radio(mode="other"))
        now, asked = [100.0], []
        with mock.patch.object(app.time, "monotonic", lambda: now[0]), \
                mock.patch.object(app.detect, "has_changed", lambda st, canceled: asked.append(now[0]) or False):
            watcher = app.Watcher()
            watcher.ask_cable(on)
            self.assertEqual(asked, [])                                 # behind
            watcher.set_front(True)
            for _ in range(8):                                          # a look every 1.5 s
                watcher.ask_cable(on)
                now[0] += 1.5
            self.assertEqual(asked, [100.0, 106.0])
            watcher.set_front(False)
            now[0] += 60
            watcher.ask_cable(on)
            self.assertEqual(len(asked), 2)
            watcher.set_front(True)
            watcher.ask_cable(on)
            self.assertEqual(len(asked), 3)
            for _ in range(9):
                now[0] += 10
                watcher.ask_cable(strange)
            self.assertEqual(len(asked), 3 + app.STRANGE_MOST)


class TurnedOnLate(unittest.TestCase):
    """The window with one cable that stays connected, and a radio that is turned off and on."""

    def setUp(self):
        try:
            from s6cps.ui import app
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.scan = model.ScanResult(devices=[cable("COM5", "1-2")])
        self.radio = CableRadio(mode="off")
        self.radio.put(0xE0, NAME_AND_ID)
        self.addCleanup(cablelink.let_go)
        patch = mock.patch.object(app.time, "monotonic", lambda: self.radio.now)
        patch.start()
        self.addCleanup(patch.stop)
        self.watcher = app.Watcher()
        self.watcher.set_front(True)
        real = detect.has_changed
        patch = mock.patch.object(detect, "has_changed", lambda st, canceled: real(st, open_cable=self.link))
        patch.start()
        self.addCleanup(patch.stop)
        self.look()

    def link(self, port):
        self.radio.out.clear()                      # what came in while the port was closed is lost
        return link_to(self.radio)

    def look(self):
        self.st = detect.describe(self.scan, open_cable=self.link)

    def run_for(self, seconds):
        """As Watcher.run(): a look every 1.5 s. Returns what was sent."""
        self.radio.requests.clear()
        end = self.radio.now + seconds
        while self.radio.now < end:
            found = self.watcher.ask_cable(self.st)
            if found == detect.UPDATE:
                self.st = detect.in_update_mode(self.st)
            elif found:
                self.look()
            self.radio.sleep(1.5)
        return list(self.radio.requests)

    def turn(self, mode):
        """Off, or on with this firmware. The chip greets at each power-on; then the firmware starts."""
        self.radio.mode, self.radio.programming, self.radio.written = mode, False, False
        if mode != "off":
            self.radio.power_cycle()

    def test_with_its_makers_firmware(self):
        self.assertEqual(self.st.headline, cablelink.NO_ANSWER[0])
        self.run_for(60)
        self.assertEqual(self.st.headline, cablelink.NO_ANSWER[0])
        self.turn("maker")
        self.run_for(20)
        self.assertEqual((self.st.headline, self.st.maker_firmware), ("Radio with Baofeng firmware", "dm32"))
        self.assertEqual(self.run_for(120), [])                         # found: nothing more is sent
        self.assertEqual(self.st.maker_firmware, "dm32")

    def test_off_and_on_again_with_each_firmware(self):
        """Each way from one state to the next, with no Refresh and no change on USB."""
        shown = {"maker": "Radio with Baofeng firmware", "update": cablelink.UPDATE_MODE[0], "normal": "DM32 8W"}
        with mock.patch.dict(model.RADIO_TYPE, {"dm32": "DM32 8W"}):
            for first in shown:
                for then in shown:
                    self.turn(first)
                    self.look()
                    self.run_for(20)
                    self.assertEqual(self.st.headline, shown[first])
                    self.turn("off")
                    self.run_for(20)
                    self.turn(then)
                    self.run_for(25)
                    self.assertEqual(self.st.headline, shown[then], (first, then))

    def test_one_lost_answer_is_not_no_radio(self):
        """Measured: the first request after the port opens can be lost, and false bytes come after an answer."""
        for mode, lost, headline in (("maker", 0, "Radio with Baofeng firmware"), ("maker", 1, "Radio with Baofeng firmware"),
                                     ("maker", 2, "Radio with Baofeng firmware"), ("off", 0, cablelink.NO_ANSWER[0])):
            self.radio = CableRadio(mode=mode)
            self.radio.lost = lost
            self.look()
            self.assertEqual(self.st.headline, headline, (mode, lost))
        self.assertLess(self.radio.now, 9)                              # the longest look: no radio

    def test_update_mode_is_found_with_one_question(self):
        """It answers one time for each power-on, also to the R in the search word."""
        self.turn("update")
        self.radio.sleep(5)
        self.radio.out.clear()
        self.assertEqual(self.run_for(120), [cablelink.QUESTION])
        self.assertEqual(self.st.headline, cablelink.UPDATE_MODE[0])
        for mode in ("off", "update"):              # the radio starts the mode between the question and the word
            self.radio.mode = mode
        link = link_to(self.radio)
        self.radio.loader_used = False
        with self.assertRaises(cablelink.UpdateMode):
            link.maker_answers()

    def test_nothing_is_sent_while_the_radio_starts(self):
        self.run_for(20)
        real, seen = self.radio.write, []

        def write(data):
            seen.append(self.radio.now)
            return real(data)
        for mode in ("maker", "update", "normal"):
            self.turn("maker")
            self.look()
            self.run_for(20)
            self.assertEqual(self.st.maker_firmware, "dm32")
            seen.clear()
            with mock.patch.object(self.radio, "write", write):
                self.turn(mode)
                start = self.radio.now
                self.run_for(25)
            self.assertGreaterEqual(seen[0] - start, cablelink.RESTART_SECONDS)

    def test_a_late_answer(self):
        """Something comes in after the question: the search word is not sent into it."""
        link, real = link_to(self.radio), self.radio.read
        self.radio.requests.clear()
        late = [b"", b"R\x00"]
        self.radio.read = lambda n: late.pop(0) if late else real(n)
        with self.assertRaises(cablelink.NoAnswer):
            link.find()
        self.assertEqual(self.radio.requests, [cablelink.QUESTION, cablelink.QUESTION, b"PSEARCH"])

    def test_an_answer_that_is_not_complete(self):
        for answer in (b"-", b"\x06DP570", b"DP570UV", b"\x06\x06"):
            self.radio.maker_task = lambda req, a=answer: a if req == b"PSEARCH" else b""
            self.radio.mode = "maker"
            self.assertIsNone(link_to(self.radio).maker_firmware(), answer)

    def test_no_question_while_a_step_window_is_open(self):
        """The cable is taken out and put in while the operator starts the update mode."""
        from s6cps.ui import app
        watcher, looks, turns = app.Watcher(), [], []

        def describe(scan, **_):
            looks.append(watcher._steps)
            return detect.Status(scan=scan)

        def scan():
            turns.append(1)
            n = len(turns)
            watcher.set_steps(2 <= n <= 5)
            if n == 8:
                watcher._stop.set()
            return model.ScanResult(devices=[cable("COM5", "1-2")] if n != 3 else [cable("COM6", "1-3")])
        with mock.patch.object(app.usbscan, "scan", scan), mock.patch.object(app.detect, "describe", describe), \
                mock.patch.object(app.detect, "load_roster", lambda: ({}, None)), mock.patch.object(app, "POLL_SECONDS", 0):
            watcher.check_again()
            watcher.run()
        self.assertEqual(looks, [False])

    def test_false_bytes_before_the_answer(self):
        self.radio = CableRadio(mode="maker")
        real = self.radio.maker_task
        self.radio.maker_task = lambda req: b"\x90\xfe" + real(req) if req == b"PSEARCH" else b""
        self.look()
        self.assertEqual(self.st.maker_firmware, "dm32")

    def test_a_command_or_the_end_of_the_window_stops_the_search(self):
        link, sent = link_to(self.radio), self.radio.requests
        sent.clear()
        link.canceled = lambda: bool(sent)
        with self.assertRaises(cablelink.NoAnswer):
            link.find()
        self.assertEqual(sent, [cablelink.QUESTION])

    def test_the_status_bar_and_the_badge(self):
        from s6cps.ui import words
        for mode, badge, text in (("maker", "BAOFENG FIRMWARE", "Radio with Baofeng firmware"),
                                  ("update", "FIRMWARE UPDATE MODE", cablelink.UPDATE_MODE[0]),
                                  ("off", "NOT RECOGNIZED", cablelink.NO_ANSWER[0]),
                                  ("other", "NOT RECOGNIZED", cablelink.NOT_RECOGNIZED[0])):
            self.radio = CableRadio(mode=mode)
            self.look()
            self.assertEqual(words.cable_badge(self.st), badge)
            line = words.status_line(self.st, "#fff")
            self.assertIn(text, line)
            self.assertNotIn("Programming cable", line)
        self.radio = CableRadio()
        self.radio.put(0xE0, NAME_AND_ID)
        self.look()
        self.assertEqual(words.cable_badge(self.st), "NORMAL MODE")
        self.assertIn("Radio ID 1102", words.status_line(self.st, "#fff"))

    def test_a_sentinel6_radio_never_gets_the_search_word(self):
        self.turn("normal")
        self.radio.sleep(4)
        self.look()
        self.assertEqual(set(self.run_for(120)), {cablelink.QUESTION})
        self.assertIsNotNone(self.st.identity)

    def test_the_window_is_behind(self):
        self.watcher.set_front(False)
        self.assertEqual(self.run_for(60), [])

    def test_the_words_are_too_short_for_the_ptt_line(self):
        """The data line is also the PTT line. All that one look sends keeps it busy for less than 2 ms, with a
        pause of a second between the two words; one zero byte is the longest low level."""
        sent = self.run_for(5)
        self.assertEqual(sent, [cablelink.QUESTION, b"PSEARCH"])
        self.assertLess(sum(map(len, sent)) * 10 / 115200, 0.002)


class WriteAndRestart(unittest.TestCase):
    def session(self, key="dm32"):
        radio = CableRadio(key)
        link = link_to(radio)
        link.ask()
        link.start_session()
        return radio, link

    def test_a_block(self):
        data = bytes(i * 7 % 251 for i in range(BLOCK))
        for key, first in (("dm32", 0x7A0), ("db25", 0xA0)):
            radio, link = self.session(key)
            link.write_block(0xA0000, data)
            self.assertEqual(list(radio.memory), [first])           # in the radio: with its offset
            self.assertEqual(link.read(oglink.AREA_FLASH, 0xA0000, BLOCK), data)
            pieces = [r for r in radio.requests if r[:2] == b"X\x02"]
            self.assertEqual([len(p) for p in pieces], [8 + 1024] * 4)

    def test_a_block_that_the_radio_refuses(self):
        radio, link = self.session()
        with self.assertRaises(oglink.LinkError):
            link.write_block(0x11000, bytes(BLOCK))                 # the radio's own settings
        self.assertEqual(radio.memory, {})

    def test_lost_data_is_found_by_the_read_back(self):
        radio, link = self.session()
        radio.drop_piece = 0x700000 + 5
        link.write_block(0, bytes(BLOCK))
        self.assertNotEqual(link.read(oglink.AREA_FLASH, 0, BLOCK), bytes(BLOCK))

    def test_restart(self):
        radio, link = self.session()
        link.write_block(0, bytes(BLOCK))
        self.assertTrue(radio.written)
        sent = len(radio.requests)
        info = link.restart_and_wait(pause=radio.sleep)
        self.assertEqual((radio.restarts, info.written), (1, False))
        self.assertEqual(len(radio.requests), sent + 2)             # the restart and one question
        self.assertGreaterEqual(radio.now, 3.0)

    def test_a_slow_start(self):
        radio, link = self.session()
        with mock.patch("cable_sim.START_SECONDS", 9.0):
            link.restart_and_wait(pause=radio.sleep)
        self.assertEqual(radio.restarts, 1)

    def test_a_radio_that_did_not_restart(self):
        radio, link = self.session()
        link.write_block(0, bytes(BLOCK))
        radio.does_restart = False
        with self.assertRaises(gate.GateError) as e:
            link.restart_and_wait(pause=radio.sleep)
        self.assertIn("does not answer after the reset", str(e.exception))

    def test_a_different_radio_after_the_restart(self):
        radio, link = self.session()

        def swap(seconds):
            radio.sleep(seconds)
            radio.hardware_id = b"another radio..."
        with self.assertRaises(gate.GateError) as e:
            link.restart_and_wait(pause=swap)
        self.assertIn("a different radio answered", str(e.exception))

    def test_the_cable_is_pulled_or_the_power_fails(self):
        """At each request of a Write of 2 blocks: an error, and each block is old or new, never half."""
        old, new = b"\x11" * BLOCK, b"\x22" * BLOCK
        for how in ("pull", "power"):
            for n in range(3, 15):                      # 1 question, 2 programming screen, then 2 x 6 requests
                radio = CableRadio()
                radio.put(0, old * 2)
                radio.fail_at = (n, how)
                link = link_to(radio)
                link.ask()
                link.start_session()
                with self.assertRaises(oglink.LinkError, msg="%s at request %d" % (how, n)):
                    link.write_block(0, new)
                    link.write_block(BLOCK, new)
                for block in (radio.get(0, BLOCK), radio.get(BLOCK, BLOCK)):
                    self.assertIn(block, (old, new))


class OneRadio(unittest.TestCase):
    """More than one cable: the operator selects, and the program never guesses."""

    def setUp(self):
        self.choice = usbscan.Choice()
        self.a, self.b = cable("COM5", "1-2"), cable("COM6", "1-3")

    def seen(self, *devices):
        result = model.ScanResult(devices=list(devices))
        self.choice.apply(result)
        return result.devices

    def test_no_choice_no_radio_is_opened(self):
        for devices in ([self.a, self.b], [self.a, uv390()]):
            self.assertEqual(self.seen(*devices), devices)
            st = detect.describe(model.ScanResult(devices=devices), open_link=lambda port: self.fail("opened"),
                                 open_cable=lambda port: self.fail("opened"))
            self.assertEqual((st.headline, st.advice, st.choices),
                             (detect.CABLES_HEADLINE, detect.CABLES_ADVICE, devices))

    def test_the_choice_holds_while_the_same_cables_stay(self):
        self.choice.choose(self.b, [self.a, self.b])
        self.assertEqual(self.seen(self.a, self.b), [self.b])
        self.assertEqual(self.seen(self.b, self.a), [self.b])

    def test_a_change_of_the_cables_ends_the_choice(self):
        new = cable("COM7", "1-4")
        for now in ([self.b], [self.a], [self.a, self.b, new], [self.b, new],
                    [self.b, cable("COM5", "1-2", serial="another")]):
            self.choice.choose(self.b, [self.a, self.b])
            self.assertEqual(self.seen(*now), now)
            self.assertIsNone(self.choice.chosen)

    def test_a_restart_during_a_command(self):
        """A UV390 leaves USB for its restart, and comes back in another mode with the same socket."""
        radio = uv390()
        self.choice.choose(radio, [radio, self.a])
        self.choice.held = True
        self.assertEqual(self.seen(self.a), [])
        update_mode = model.Detected(model.TYT_DOWNLOAD, "bus 1 port 9", 0x0483, 0xDF11, usb_port="1-9")
        self.assertEqual(self.seen(self.a, update_mode), [update_mode])
        self.assertEqual(self.seen(self.a, radio), [radio])
        self.choice.held = False
        self.assertEqual(self.seen(self.a), [self.a])

    def test_serial_adapters_are_looked_at_since_the_dm32_is_offered(self):
        self.assertTrue(usbscan.CABLES)
        port = mock.Mock(vid=0x1A86, pid=0x7523, device="COM5", location="1-2", serial_number=None)
        with mock.patch("serial.tools.list_ports.comports", return_value=[port]):
            result = model.ScanResult()
            with mock.patch.object(usbscan, "CABLES", False):       # no radio with a programming cable offered
                usbscan._serial_radios(result)
            self.assertEqual(result.devices, [])
            usbscan._serial_radios(result)
        self.assertEqual([(d.kind, d.port) for d in result.devices], [(model.CABLE, "COM5")])


class Window(unittest.TestCase):
    def setUp(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from s6cps.ui.qt import QtWidgets
            from s6cps.ui.cable_window import CableDialog
        except ImportError:
            self.skipTest("Qt (PySide6 or PyQt6) is not installed")
        self.qt = QtWidgets.QApplication.instance() or QtWidgets.QApplication([])
        self.a, self.b, self.c = cable("COM5", "1-2"), cable("COM6", "1-3"), uv390()
        self.box = CableDialog(None, [self.a, self.b])
        self.addCleanup(self.box.deleteLater)

    def rows(self):
        return [self.box.list.item(n).text() for n in range(self.box.list.count())]

    def test_nothing_is_selected_for_the_operator(self):
        self.assertEqual(self.rows(), ["COM5: USB Serial", "COM6: USB Serial"])
        self.assertFalse(self.box.select.isEnabled())
        self.box.accept()
        self.assertIsNone(self.box.selected)
        self.box.list.setCurrentRow(1)
        self.assertTrue(self.box.select.isEnabled())
        self.box.accept()
        self.assertIs(self.box.selected, self.b)

    def test_the_list_follows_the_cables(self):
        self.box.list.setCurrentRow(1)
        self.box.show_devices([self.c, self.a, self.b])
        self.assertEqual(self.rows(), ["COM4: UV390", "COM5: USB Serial", "COM6: USB Serial"])
        self.assertEqual(self.box.row(), 2)             # the same cable stays selected
        self.box.show_devices([self.c, self.a])
        self.assertFalse(self.box.select.isEnabled())               # it is gone: nothing is selected

    def test_one_cable_left(self):
        self.box.show()
        self.box.show_devices([self.a])
        self.assertFalse(self.box.isVisible())
        self.assertIsNone(self.box.selected)


if __name__ == "__main__":
    unittest.main()
