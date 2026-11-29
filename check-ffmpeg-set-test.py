#!/usr/bin/env python3
"""Tests for check-ffmpeg-set.py on hand-written nm listings and a stand-in nm.

  python3 check-ffmpeg-set-test.py
"""
import contextlib
import importlib.util
import io
import os
import stat
import sys
import tempfile
import unittest

here = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("check_ffmpeg_set", os.path.join(here, "check-ffmpeg-set.py"))
cfs = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cfs)

SETS = """\
# comment
web decoder: aac mp3float demuxer: mov aac mp3 parser: aac mpegaudio

today decoder: aac mp3float ac3 demuxer: mov aac mp3 ac3 parser: aac mpegaudio ac3
"""

WEB_NM = """\
02001000 T main
10100000 D ff_aac_decoder
10100040 D ff_mp3float_decoder
10100080 D ff_mov_demuxer
101000c0 D ff_aac_demuxer
10100100 D ff_mp3_demuxer
10100140 d ff_aac_parser
10100180 d ff_mpegaudio_parser
10100200 D ff_aac_decoder_extra
02001100 T ff_find_decoder
         U ff_ac3_decoder
"""


class Parse(unittest.TestCase):
    def test_sets(self):
        sets = cfs.parse_sets(SETS)
        self.assertEqual(sorted(sets), ["today", "web"])
        self.assertEqual(sets["web"]["decoder"], {"aac", "mp3float"})
        self.assertEqual(sets["today"]["parser"], {"aac", "mpegaudio", "ac3"})

    def test_name_before_kind(self):
        with self.assertRaises(ValueError):
            cfs.parse_sets("web aac decoder: aac\n")

    def test_linked_skips_undefined_and_other_names(self):
        found = cfs.linked(WEB_NM)
        self.assertEqual(found["decoder"], {"aac", "mp3float"})
        self.assertEqual(found["demuxer"], {"mov", "aac", "mp3"})
        self.assertEqual(found["parser"], {"aac", "mpegaudio"})

    def test_linked_skips_functions(self):
        self.assertNotIn("find", cfs.linked(WEB_NM)["decoder"])

    def test_a_kind_with_nothing_linked_passes(self):
        decoders_only = "".join(l + "\n" for l in WEB_NM.splitlines() if "_decoder" in l)
        self.assertEqual(cfs.differences(cfs.linked(decoders_only), cfs.parse_sets(SETS)["web"]), [])

    def test_exact_match_has_no_differences(self):
        self.assertEqual(cfs.differences(cfs.linked(WEB_NM), cfs.parse_sets(SETS)["web"]), [])

    def test_extra_and_missing(self):
        diff = cfs.differences(cfs.linked(WEB_NM), cfs.parse_sets(SETS)["today"])
        self.assertEqual(diff, [("decoder", "ac3", "missing"), ("demuxer", "ac3", "missing"),
                                ("parser", "ac3", "missing")])
        extra = cfs.linked(WEB_NM + "10100300 D ff_ac3_decoder\n")
        self.assertEqual(cfs.differences(extra, cfs.parse_sets(SETS)["web"]), [("decoder", "ac3", "extra")])


class Main(unittest.TestCase):
    def run_check(self, nm_text, name, fail_nm=False):
        with tempfile.TemporaryDirectory() as tmp:
            elf = os.path.join(tmp, "app.elf")
            sets = os.path.join(tmp, "ffmpeg-sets.txt")
            nm = os.path.join(tmp, "nm")
            open(elf, "w").write("x")
            open(sets, "w").write(SETS)
            open(os.path.join(tmp, "listing"), "w").write(nm_text)
            open(nm, "w").write("#!/bin/sh\n%scat '%s/listing'\n" % ("exit 1\n" if fail_nm else "", tmp))
            os.chmod(nm, os.stat(nm).st_mode | stat.S_IEXEC)
            old = os.environ.get("NM")
            os.environ["NM"] = nm
            out = io.StringIO()
            try:
                with contextlib.redirect_stdout(out):
                    code = cfs.main(["check-ffmpeg-set.py", elf, name, sets])
            finally:
                if old is None:
                    del os.environ["NM"]
                else:
                    os.environ["NM"] = old
            return out.getvalue(), code, os.path.exists(elf)

    def test_matching_set_passes_and_keeps_the_elf(self):
        out, code, kept = self.run_check(WEB_NM, "web")
        self.assertEqual((code, kept), (0, True))
        self.assertIn("matches web", out)

    def test_missing_codec_fails_and_deletes_the_elf(self):
        out, code, kept = self.run_check(WEB_NM, "today")
        self.assertEqual((code, kept), (1, False))
        self.assertIn("decoder ac3 is missing against set today", out)

    def test_extra_codec_fails_and_deletes_the_elf(self):
        out, code, kept = self.run_check(WEB_NM + "10100300 D ff_ac3_decoder\n", "web")
        self.assertEqual((code, kept), (1, False))
        self.assertIn("decoder ac3 is extra against set web", out)

    def test_unknown_set_fails(self):
        out, code, kept = self.run_check(WEB_NM, "nope")
        self.assertEqual((code, kept), (1, True))

    def test_nm_failure_fails(self):
        self.assertEqual(self.run_check(WEB_NM, "web", fail_nm=True)[1], 1)


if __name__ == "__main__":
    unittest.main()
