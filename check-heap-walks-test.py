#!/usr/bin/env python3
# Tests check-heap-walks.py against a synthetic tree: a planted mallinfo( fails, and what's allowed passes.

import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
CHECK = os.path.join(HERE, 'check-heap-walks.py')

failures = 0


def expect(label, ok):
    global failures
    print(('ok   ' if ok else 'FAIL ') + label)
    failures += 0 if ok else 1


def run(tree):
    p = subprocess.run([sys.executable, CHECK, '--root', tree], capture_output=True, text=True)
    return p.returncode, p.stdout


def write(tree, rel, text):
    path = os.path.join(tree, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w') as f:
        f.write(text)


CLEAN = '''
#include <wiiucompat.h>
// mallinfo() is what this replaced.
/* malloc_stats() */
double inUse() { return wiiu_malloc_in_use() / 1048576.0; }
int x = 1; // not mallinfo()
struct mallinfo heap;
int survey(struct wiiu_malloc_survey* s) { return wiiu_malloc_survey(s); }
'''

with tempfile.TemporaryDirectory() as tree:
    write(tree, 'app/main.cpp', CLEAN)
    code, out = run(tree)
    expect('a tree with counters, comments and a struct name passes', code == 0)

    write(tree, 'app/EngineThread.cpp', 'void f() { struct mallinfo heap = mallinfo(); }\n')
    code, out = run(tree)
    expect('a planted mallinfo( fails', code == 1)
    expect('the failure names file and line', 'app/EngineThread.cpp:1: mallinfo()' in out)
    os.remove(os.path.join(tree, 'app/EngineThread.cpp'))

    for name in ('malloc_stats', 'malloc_info', 'mspace_mallinfo', 'dlmalloc_stats', 'mallinfo2'):
        write(tree, 'app/walk.c', 'void f(void) { %s (); }\n' % name)
        code, out = run(tree)
        expect('%s ( fails, with a space before the paren' % name, code == 1 and name + '()' in out)
    os.remove(os.path.join(tree, 'app/walk.c'))

    write(tree, 'app/names.c', 'void f(void) { my_mallinfo(1); mallinfo_total(2); }\n')
    code, out = run(tree)
    expect('longer names that contain one pass', code == 0)
    os.remove(os.path.join(tree, 'app/names.c'))

    write(tree, 'webkit/deps/compat/malloc.c', 'struct mallinfo mallinfo(void) { return dlmallinfo(); }\n')
    write(tree, 'webkit/deps/compat/test/malloc-count-test.c', 'size_t a = t_mallinfo().uordblks; mallinfo();\n')
    write(tree, 'webkit/media/test/watchdog.cpp', 'auto h = mallinfo();\n')
    write(tree, 'webkit/media/memory-watchdog-test.cpp', 'auto h = mallinfo();\n')
    code, out = run(tree)
    expect('malloc.c and the Mac tests may call it', code == 0)

    write(tree, 'webkit/deps/compat/other.c', 'auto h = mallinfo();\n')
    code, out = run(tree)
    expect('another file in the same directory still fails', code == 1)
    os.remove(os.path.join(tree, 'webkit/deps/compat/other.c'))

    write(tree, 'deps/x.patch', '+++ b/f.c\n@@ -1 +1 @@\n-  mallinfo();\n context mallinfo();\n')
    code, out = run(tree)
    expect('a patch line it removes or leaves alone passes', code == 0)
    write(tree, 'deps/x.patch', '+++ b/f.c\n@@ -1 +1 @@\n+  mallinfo();\n')
    code, out = run(tree)
    expect('a patch line it adds fails', code == 1)

with tempfile.TemporaryDirectory() as empty:
    code, out = run(empty)
    expect('a root with no sources fails instead of passing', code == 2)

sys.exit(1 if failures else 0)
