#!/usr/bin/env python3
"""Tests for check-osreport-format.py on small sources and patches.

  python3 check-osreport-format-test.py
"""
import importlib.util
import os
import unittest

here = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("check_osreport_format", os.path.join(here, "check-osreport-format.py"))
check = importlib.util.module_from_spec(spec)
spec.loader.exec_module(check)


def found(text, is_patch=False):
    return [(number, conversion) for number, _name, conversion in check.check_text(text, is_patch)]


class Conversions(unittest.TestCase):
    def test_z_j_and_t(self):
        self.assertEqual(check.bad_conversions("%zu %zd %jx %td"), ["%zu", "%zd", "%jx", "%td"])

    def test_width_precision_and_flags(self):
        self.assertEqual(check.bad_conversions("%08zx %-5zu %*zu %.3zd"), ["%08zx", "%-5zu", "%*zu", "%.3zd"])

    def test_what_osreport_knows(self):
        self.assertEqual(check.bad_conversions("%u %llu %lld %hhx %lu %s %.1f %p %c"), [])

    def test_percent_sign(self):
        self.assertEqual(check.bad_conversions("100%% %%zu %%%zu"), ["%zu"])


class Calls(unittest.TestCase):
    def test_osreport(self):
        self.assertEqual(found('OSReport("audio: stopped %zu voices\\n", size);'), [(1, "%zu")])

    def test_right_casts_pass(self):
        self.assertEqual(found('OSReport("audio: stopped %u voices\\n", static_cast<unsigned>(size));'), [])

    def test_literal_over_lines(self):
        text = 'OSReport("writer: logs %u KiB, "\n    "dropped %zu KiB\\n", a, b);'
        self.assertEqual(found(text), [(1, "%zu")])

    def test_pri_macros_between_literals(self):
        self.assertEqual(found('OSReport("%" PRIu64 " and %zu\\n", a, b);'), [(1, "%zu")])

    def test_wrapper_macro(self):
        text = "#define report(...) OSReport(__VA_ARGS__)\nvoid f() { report(\"%zu\\n\", n); }"
        self.assertEqual(found(text), [(2, "%zu")])

    def test_vsnprintf_helpers_pass(self):
        text = "void logLine(const char* fmt, ...) { vsnprintf(b, n, fmt, a); OSReport(\"x: %s\\n\", b); }\nlogLine(\"%zu\", n);"
        self.assertEqual(found(text), [])

    def test_other_functions_pass(self):
        self.assertEqual(found('snprintf(line, sizeof line, "%zu", n); fprintf(stderr, "%zu", n);'), [])

    def test_comments_and_characters(self):
        text = '// OSReport("%zu", n);\n/* OSReport("%zu", n); */\nchar c = \'"\'; OSReport("%u", n);'
        self.assertEqual(found(text), [])

    def test_format_that_isnt_a_literal(self):
        self.assertEqual(found('OSReport(format, n); OSReport(ok ? "%zu" : "%u", n);'), [])

    def test_escaped_quote(self):
        self.assertEqual(found('OSReport("a \\"%zu\\" b", n);'), [(1, "%zu")])


class Patches(unittest.TestCase):
    def test_added_lines_only(self):
        text = "\n".join([
            "diff --git a/x.cpp b/x.cpp",
            "--- a/x.cpp",
            "+++ b/x.cpp",
            "@@ -1,2 +1,2 @@",
            '-    OSReport("old %zu\\n", n);',
            '+    OSReport("new %zu\\n", n);',
            '     OSReport("context %zu\\n", n);',
        ])
        self.assertEqual(found(text, True), [(6, "%zu")])


if __name__ == "__main__":
    unittest.main()
