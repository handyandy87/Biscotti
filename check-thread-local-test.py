#!/usr/bin/env python3
"""Tests for check-thread-local.py on small sources.

  python3 check-thread-local-test.py
"""
import importlib.util
import os
import unittest

here = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("check_thread_local", os.path.join(here, "check-thread-local.py"))
check = importlib.util.module_from_spec(spec)
spec.loader.exec_module(check)


def found(text, path="present/A.cpp"):
    return check.check_text(text, path)


class Bare(unittest.TestCase):
    def test_thread_local(self):
        self.assertEqual(found("int f() {\n    thread_local int x;\n    return x;\n}\n"), [(2, "thread_local")])

    def test_other_spellings(self):
        self.assertEqual(found("static __thread int a;\n_Thread_local int b;\n"), [(1, "__thread"), (2, "_Thread_local")])

    def test_inside_unrelated_guard(self):
        self.assertEqual(found("#ifdef DEBUG\nthread_local int x;\n#endif\n"), [(2, "thread_local")])

    def test_console_branch(self):
        self.assertEqual(found("#ifdef __WIIU__\nthread_local int x;\n#else\nint y;\n#endif\n"), [(2, "thread_local")])

    def test_after_guard_closes(self):
        self.assertEqual(found("#ifndef __WIIU__\n#endif\nthread_local int x;\n"), [(3, "thread_local")])


class Mac(unittest.TestCase):
    def test_ifndef(self):
        self.assertEqual(found("#ifndef __WIIU__\nthread_local int x;\n#endif\n"), [])

    def test_not_defined(self):
        self.assertEqual(found("#if !defined(__WIIU__)\nthread_local int x;\n#endif\n"), [])

    def test_else_of_ifdef(self):
        self.assertEqual(found("#ifdef __WIIU__\nint y;\n#else\nthread_local int x;\n#endif\n"), [])

    def test_else_of_defined(self):
        self.assertEqual(found("#if defined(__WIIU__)\nint y;\n#else\nthread_local int x;\n#endif\n"), [])

    def test_nested(self):
        self.assertEqual(found("#ifndef __WIIU__\n#ifdef DEBUG\nthread_local int x;\n#endif\n#endif\n"), [])

    def test_test_paths(self):
        for path in ("media/test/fakes/ax.cpp", "atomictest/soak-test.cpp", "jsctest/codegen-pool-stand-in/coreinit/stand-in.h", "a/foo_test.cpp"):
            self.assertEqual(found("thread_local int x;\n", path), [], path)

    def test_lookalike_paths_are_checked(self):
        for path in ("present/latest.cpp", "present/contest.h"):
            self.assertEqual(found("thread_local int x;\n", path), [(1, "thread_local")], path)


class Ignored(unittest.TestCase):
    def test_line_comment(self):
        self.assertEqual(found("// thread_local is out\nint x; // __thread\n"), [])

    def test_block_comment(self):
        self.assertEqual(found("/* a\n thread_local\n b */ int x;\n"), [])

    def test_string(self):
        self.assertEqual(found('const char* s = "thread_local";\n'), [])

    def test_longer_names(self):
        self.assertEqual(found("int my_thread_local_count; int thread_local_x;\n"), [])

    def test_marker(self):
        self.assertEqual(found("thread_local int x; // thread-local-ok: host tool only\n"), [])

    def test_marker_needs_reason(self):
        self.assertEqual(found("thread_local int x; // thread-local-ok:\n"), [(1, "thread_local")])


if __name__ == "__main__":
    unittest.main()
