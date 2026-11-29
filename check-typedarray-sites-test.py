#!/usr/bin/env python3
# Tests check-typedarray-sites.py: the current patch passes, a raw use in a patch or a port file
# fails, and an emptied allowlist fails.

import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
CHECK = os.path.join(HERE, 'check-typedarray-sites.py')
PATCH = os.path.join(HERE, 'webkitty.patch')
ALLOW = os.path.join(HERE, 'typedarray-sites-allow.txt')

failures = 0


def expect(label, ok):
    global failures
    print(('ok   ' if ok else 'FAIL ') + label)
    failures += 0 if ok else 1


def run(*args):
    p = subprocess.run([sys.executable, CHECK, *args], capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w') as f:
        f.write(text)


def patch_with(line):
    return ('--- a/Source/WebCore/Modules/webaudio/Fixture.cpp\n'
            '+++ b/Source/WebCore/Modules/webaudio/Fixture.cpp\n'
            '@@ -1,1 +1,2 @@\n'
            ' int a;\n'
            '+' + line + '\n')


code, out = run()
expect('the current patch and port pass', code == 0)

with tempfile.TemporaryDirectory() as tmp:
    empty = os.path.join(tmp, 'allow.txt')
    write(empty, '# nothing allowed\n')
    code, out = run('--allow', empty)
    expect('an emptied allowlist fails', code == 1)
    expect('the failure names a file and line', 'AtomicsObject.cpp:' in out and 'raw typed array access' in out)

    patch = os.path.join(tmp, 'raw.patch')
    write(patch, patch_with('    float x = array->typedSpan()[0];'))
    code, out = run('--patch', patch, '--allow', ALLOW)
    expect('a raw typedSpan( in an added line fails', code == 1 and 'Fixture.cpp:5' in out)

    write(patch, patch_with('    auto* p = array->typedVector() + i;'))
    code, out = run('--patch', patch, '--allow', ALLOW)
    expect('a raw typedVector( fails', code == 1)

    write(patch, patch_with('    auto s = array->typedMutableSpan();'))
    code, out = run('--patch', patch, '--allow', ALLOW)
    expect('a raw typedMutableSpan fails', code == 1)

    write(patch, patch_with('    copyToTypedArrayStorage(array->typedMutableSpan(), native, swapped);'))
    code, out = run('--patch', patch, '--allow', ALLOW)
    expect('a use on a line with a swapping helper passes', code == 0)

    write(patch, patch_with('    // typedSpan() is the storage as it is'))
    code, out = run('--patch', patch, '--allow', ALLOW)
    expect('a comment passes', code == 0)

    write(patch, '--- a/x.cpp\n+++ b/x.cpp\n@@ -1,2 +1,1 @@\n-auto s = a->typedSpan();\n int a;\n')
    code, out = run('--patch', patch, '--allow', ALLOW)
    expect('a removed line is not a use, and a patch with no added lines exits 2', code == 2)

    write(patch, patch_with('    auto s = a->typedSpan();'))
    allow = os.path.join(tmp, 'allow2.txt')
    write(allow, 'Source/WebCore/Modules/webaudio/Fixture.cpp\ta->typedSpan()\n')
    code, out = run('--patch', patch, '--allow', allow)
    expect('an allowlist entry for that file and fragment passes it', code == 0)
    write(allow, 'Source/WebCore/Other.cpp\ta->typedSpan()\n')
    code, out = run('--patch', patch, '--allow', allow)
    expect('an entry for another file does not', code == 1)

    port = os.path.join(tmp, 'port')
    write(os.path.join(port, 'Source/WebCore/platform/wiiu/Raw.cpp'), 'float f(F& a) { return a.typedSpan()[0]; }\n')
    code, out = run('--port', port)
    expect('a raw use in a port file fails', code == 1 and 'platform/wiiu/Raw.cpp:1' in out)
    write(os.path.join(port, 'Source/WebCore/platform/wiiu/Raw.cpp'), 'float f(F& a) { return loadTypedArrayElement(a.typedVector()); }\n')
    code, out = run('--port', port)
    expect('the same file with a swapping helper passes', code == 0)

sys.exit(1 if failures else 0)
