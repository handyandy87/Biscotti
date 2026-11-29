#!/usr/bin/env python3
"""Unit tests for check-app-remotes.py on small source strings, no toolchain needed.

  python3 test-check-app-remotes.py
"""
import importlib.util
import os
import sys
import unittest

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("check_app_remotes", os.path.join(HERE, "check-app-remotes.py"))
check = importlib.util.module_from_spec(spec)
spec.loader.exec_module(check)

INC = '#include "IdleScreen.h"\n'


class CheckAppRemotes(unittest.TestCase):
    def test_null_idle_fails(self):
        self.assertEqual(len(check.check_source("a.cpp", INC + 'm_remotes.attach(tab.view(), "x", nullptr);\n')), 1)

    def test_start_with_null_fails(self):
        self.assertEqual(len(check.check_source("a.cpp", INC + 'm_remotes.start("x", nullptr);\n')), 1)

    def test_shared_idle_passes(self):
        src = INC + 'm_remotes.attach(tab.view(), "x", Present::IdleScreen::shared());\n'
        self.assertEqual(check.check_source("a.cpp", src), [])

    def test_app_without_idle_screen_passes(self):
        self.assertEqual(check.check_source("a.cpp", 'm_remotes.attach(tab.view(), "x", nullptr);\n'), [])

    def test_other_attach_ignored(self):
        self.assertEqual(check.check_source("a.cpp", INC + 'm_pad.attach(tab.view(), getenv, "x");\n'), [])


if __name__ == "__main__":
    unittest.main()
