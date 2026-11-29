#!/usr/bin/env python3
"""Tests for check-ffmpeg-license.py on fixtures, and a run against this repo.

  python3 check-ffmpeg-license-test.py
"""
import importlib.util
import os
import sys
import tempfile
import unittest

here = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("check_ffmpeg_license", os.path.join(here, "check-ffmpeg-license.py"))
cfl = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cfl)

CLEAN_CONFIG_H = "#define CONFIG_GPL 0\n#define CONFIG_VERSION3 0\n#define CONFIG_NONFREE 0\n#define CONFIG_LIBX264 0\n"
BUILD = 'build_ffmpeg() {\n    ./configure --prefix=/x --disable-everything %s --enable-avformat --enable-static\n'
FLAGS = ["--enable-gpl", "--enable-version3", "--enable-nonfree", "--enable-libx264", "--enable-libfdk-aac"]
DEFINES = ["CONFIG_GPL", "CONFIG_VERSION3", "CONFIG_NONFREE", "CONFIG_LIBX264", "CONFIG_LIBFDK_AAC"]


class Guard(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, name, text):
        path = os.path.join(self.tmp.name, name)
        with open(path, "w") as f:
            f.write(text)
        return path

    def test_this_repo_passes(self):
        self.assertEqual(cfl.main([]), 0)

    def test_clean_config_h_passes(self):
        self.assertEqual(cfl.check([self.write("config.h", CLEAN_CONFIG_H)], [], None, None), [])

    def test_clean_build_passes(self):
        path = self.write("build.sh", BUILD % "--enable-decoder=aac")
        self.assertEqual(cfl.check([], [], path, "--enable-decoder=aac,mp3float"), [])

    def test_each_flag_fails_in_build_script(self):
        for flag in FLAGS:
            path = self.write("build.sh", BUILD % flag)
            self.assertEqual(len(cfl.check([], [], path, None)), 1, flag)

    def test_other_packages_flags_are_ignored(self):
        path = self.write("build.sh", "build_psl() {\n ./configure --enable-lib-only\n}\n" + BUILD % "--enable-decoder=aac")
        self.assertEqual(cfl.check([], [], path, None), [])

    def test_flag_after_continuation_fails(self):
        path = self.write("build.sh", 'build_ffmpeg() {\n ./configure --prefix=/x \\\n    --enable-gpl\n')
        self.assertEqual(len(cfl.check([], [], path, None)), 1)

    def test_each_flag_fails_in_set_flags(self):
        for flag in FLAGS:
            self.assertEqual(len(cfl.check([], [], None, "--enable-decoder=aac " + flag)), 1, flag)

    def test_each_define_fails_in_config_h(self):
        for name in DEFINES:
            path = self.write("config.h", CLEAN_CONFIG_H + "#define %s 1\n" % name)
            self.assertEqual(len(cfl.check([path], [], None, None)), 1, name)

    def test_each_flag_fails_in_configure_line(self):
        for flag in FLAGS:
            path = self.write("line.txt", "configuration: --arch=ppc " + flag + " --disable-doc\n")
            self.assertEqual(len(cfl.check([], [path], None, None)), 1, flag)

    def test_main_exit_codes(self):
        bad = self.write("config.h", "#define CONFIG_GPL 1\n")
        good = self.write("good.h", CLEAN_CONFIG_H)
        self.assertEqual(cfl.main(["--config-h", bad]), 1)
        self.assertEqual(cfl.main(["--config-h", good]), 0)

    def test_similar_names_pass(self):
        path = self.write("ok.sh", BUILD % "--enable-bsf=aac_adtstoasc --enable-gpl-free-name-no")
        self.assertEqual(cfl.check([], [], path, None), [])


if __name__ == "__main__":
    unittest.main()
