#!/usr/bin/env python3
"""Unit tests for check-log-urls.py on small source strings and one fixture tree, no toolchain needed.

  python3 test-check-log-urls.py
"""
import importlib.util
import os
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "check-log-urls.py")
spec = importlib.util.spec_from_file_location("check_log_urls", SCRIPT)
check = importlib.util.module_from_spec(spec)
spec.loader.exec_module(check)


class CheckLogUrls(unittest.TestCase):
    def fails(self, src, allowed=()):
        return len(check.check_source("a.cpp", src, allowed)) == 1

    def test_raw_url_fails(self):
        self.assertTrue(self.fails('logLine("load %s", url.c_str());'))
        self.assertTrue(self.fails('OSReport("get %s\\n", request.url().string().utf8().data());'))
        self.assertTrue(self.fails('m_log("go %s", urlString);'))

    def test_plain_url_variable_fails(self):
        self.assertTrue(self.fails('log("opening %s", url);'))
        self.assertTrue(self.fails('log("router: " + url + " failed");'))
        self.assertTrue(self.fails('log(url);'))

    def test_url_inside_another_call_passes(self):
        self.assertFalse(self.fails('log("opening %s", urlForLog(url).c_str());'))
        self.assertFalse(self.fails('log("router: " + pathOf(url) + " failed");'))

    def test_split_over_lines_fails(self):
        self.assertTrue(self.fails('log("a %s",\n    page.url.c_str());'))

    def test_host_and_path_pass(self):
        self.assertFalse(self.fails('logLine("host %s", host.c_str());'))
        self.assertFalse(self.fails('OSReport("path %s\\n", url.path().utf8().data());'))

    def test_url_in_text_passes(self):
        self.assertFalse(self.fails('logLine("bad url.c_str() in the text");'))

    def test_not_a_log_call_passes(self):
        self.assertFalse(self.fails('fetch(url.c_str());'))

    def test_allowlist(self):
        stmt = 'logLine("load %s", url.c_str())'
        self.assertFalse(self.fails(stmt + ";", {("a.cpp", stmt)}))

    def test_fixture_tree_fails_and_allowlist_clears_it(self):
        with tempfile.TemporaryDirectory() as root:
            os.makedirs(os.path.join(root, "wiiu/SpotifyConnectU/src"))
            with open(os.path.join(root, "wiiu/SpotifyConnectU/src/x.cpp"), "w") as f:
                f.write('void f(const std::string& url) {\n    logLine("go %s", url.c_str());\n}\n')
            none = os.path.join(root, "none.txt")
            run = lambda *a: subprocess.run([sys.executable, SCRIPT, root, "--allowlist", none, *a], capture_output=True, text=True)
            self.assertEqual(run().returncode, 1)
            allow = os.path.join(root, "allow.txt")
            with open(allow, "w") as f:
                f.write('wiiu/SpotifyConnectU/src/x.cpp\tlogLine("go %s", url.c_str())\tfixed local page\n')
            self.assertEqual(run("--allowlist", allow).returncode, 0)


if __name__ == "__main__":
    unittest.main()
