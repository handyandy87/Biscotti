#!/usr/bin/env python3
# Tests check-env-docs.py against a synthetic tree: a source file and a README.

import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
CHECK = os.path.join(HERE, 'check-env-docs.py')

SOURCE = '''
const char* a = getenv("APP_ONE");
double b = AudioLimits::environmentNumber("APP_TWO");
if (key == "APP_THREE") {}
// getenv("APP_IN_COMMENT_ONLY_NOT_A_CALL")
const char* c = getenv(name);
const char* d = getenv("lowercase_name");
'''


def run(tree, allowlist='', write=True):
    with open(os.path.join(tree, 'allow.txt'), 'w') as f:
        f.write(allowlist)
    args = [sys.executable, CHECK, '--root', tree, '--allowlist', os.path.join(tree, 'allow.txt'),
            '--header', os.path.join(tree, 'names.h'), '--defaults', os.path.join(tree, 'defaults.txt')]
    if write:
        subprocess.run(args + ['--write-names'], capture_output=True, text=True)
    p = subprocess.run(args, capture_output=True, text=True)
    return p.returncode, p.stdout


def write(tree, name, text):
    os.makedirs(os.path.dirname(os.path.join(tree, name)), exist_ok=True)
    with open(os.path.join(tree, name), 'w') as f:
        f.write(text)


failures = 0


def expect(label, ok):
    global failures
    print(('ok   ' if ok else 'FAIL ') + label)
    failures += 0 if ok else 1


with tempfile.TemporaryDirectory() as tree:
    write(tree, 'app.cpp', SOURCE)
    write(tree, 'README.md', '`APP_ONE=1` does a thing. APP_TWO_EXTRA is another.\n')

    code, out = run(tree)
    expect('undocumented switches fail', code == 1)
    expect('APP_TWO is listed, its prefix alone documents nothing', 'APP_TWO:' in out)
    expect('APP_THREE is listed', 'APP_THREE:' in out)
    expect('a documented switch is not listed', 'APP_ONE:' not in out)
    expect('a name in a comment is not a read', 'APP_IN_COMMENT' not in out)
    expect('a lowercase name is not a switch', 'lowercase' not in out)

    code, out = run(tree, '# why\nAPP_TWO  test only\nAPP_THREE  internal\n')
    expect('the allowlist clears them', code == 0)

    write(tree, 'README.md', 'APP_ONE APP_TWO APP_THREE\n')
    code, out = run(tree)
    expect('documenting them clears them', code == 0)

    write(tree, 'README.md', 'APP_ONE\n')
    write(tree, 'docs/sdk/env.md', 'APP_TWO APP_THREE\n')
    code, out = run(tree)
    expect('a page under docs documents them too', code == 0)
    write(tree, 'notes/env.md', 'APP_TWO APP_THREE\n')
    os.remove(os.path.join(tree, 'docs/sdk/env.md'))
    code, out = run(tree)
    expect('a page outside docs does not', code == 1)
    write(tree, 'README.md', 'APP_ONE APP_TWO APP_THREE\n')

    write(tree, 'fix.patch', '--- a\n+++ b\n-getenv("OLD_SWITCH")\n+getenv("NEW_SWITCH")\n context getenv("CONTEXT_SWITCH")\n')
    code, out = run(tree)
    expect('a patch counts only its added lines',
           code == 1 and 'NEW_SWITCH:' in out and 'OLD_SWITCH' not in out and 'CONTEXT_SWITCH' not in out)

with tempfile.TemporaryDirectory() as tree:
    write(tree, 'app.cpp', 'const char* a = getenv("APP_ONE");\n')
    write(tree, 'README.md', '`APP_ONE=1` and `APP_SHOWN=2` are switches.\n')
    write(tree, 'defaults.txt', '# why\nAPP_ONE 1\n')
    code, out = run(tree)
    expect('a current names header passes', code == 0)
    with open(os.path.join(tree, 'names.h')) as f:
        header = f.read()
    expect('a switch read is in the header with its default', '{ "APP_ONE", "1" }' in header)
    expect('a switch a README shows is in the header', '{ "APP_SHOWN", NULL }' in header)
    write(tree, 'app.cpp', 'const char* a = getenv("APP_ONE");\nconst char* b = getenv("APP_NEW");\n')
    write(tree, 'README.md', '`APP_ONE=1` `APP_NEW=1` `APP_SHOWN=2`\n')
    code, out = run(tree, write=False)
    expect('a stale names header fails', code == 1 and 'out of date' in out)

# A library tree: PINS beside the script makes its own folder the root, and the header only has to
# name what the library reads, since the repo it came from has more apps.
with tempfile.TemporaryDirectory() as lib:
    shutil.copy(CHECK, os.path.join(lib, 'check-env-docs.py'))
    write(lib, 'PINS', 'tarball x.tar.gz 00 https://example.invalid/x.tar.gz\n')
    write(lib, 'env-docs-allowlist.txt', '')
    write(lib, 'env-defaults.txt', '')
    write(lib, 'present/a.cpp', 'const char* a = getenv("LIB_ONE");\n')
    write(lib, 'README.md', 'LIB_ONE\n')
    write(lib, 'src/webkitty/b.cpp', 'const char* b = getenv("FETCHED_ONLY");\n')
    write(lib, 'deps/compat/envnames.h', '    { "APP_ELSEWHERE", NULL },\n    { "LIB_ONE", NULL },\n')
    lib_check = [sys.executable, os.path.join(lib, 'check-env-docs.py')]
    p = subprocess.run(lib_check, capture_output=True, text=True)
    expect('a library tree with a wider header passes', p.returncode == 0 and 'FETCHED_ONLY' not in p.stdout)
    write(lib, 'present/a.cpp', 'const char* a = getenv("LIB_ONE");\nconst char* c = getenv("LIB_NEW");\n')
    write(lib, 'README.md', 'LIB_ONE LIB_NEW\n')
    p = subprocess.run(lib_check, capture_output=True, text=True)
    expect('a library switch missing from the header fails', p.returncode == 1 and 'LIB_NEW: read at' in p.stdout)

with tempfile.TemporaryDirectory() as tree:
    write(tree, 'app.cpp', 'bool a = Present::flag("APP_FLAG", true);\nbool b = flag("APP_OTHER_FLAG", false);\nbool c = flag(name, true);\n')
    write(tree, 'README.md', 'nothing\n')
    code, out = run(tree)
    expect('a flag read is a switch read', code == 1 and 'APP_FLAG:' in out and 'APP_OTHER_FLAG:' in out)
    write(tree, 'README.md', 'APP_FLAG APP_OTHER_FLAG\n')
    code, out = run(tree)
    expect('documenting flag reads clears them', code == 0)

with tempfile.TemporaryDirectory() as tree:
    write(tree, 'app.cpp', 'auto ui = readUiPageOptions(getenv, "APP_SCALE", "APP_LAYOUT");\n'
                           '    { "APP_TABLE", &switches.table, "what it does" },\n'
                           '    { "APP_THREAD", "a thread\'s row", 0 },\n'
                           'if (!on("APP_HISTORY"))\n    number("APP_MIB", config.mib);\n'
                           'auto layout = context.env("APP_CONTEXT");\n'
                           '// readUiPageOptions(getenv, "APP_COMMENTED", "APP_COMMENTED_TOO")\n')
    write(tree, 'README.md', 'nothing\n')
    code, out = run(tree)
    expect('names passed next to getenv are reads', code == 1 and 'APP_SCALE:' in out and 'APP_LAYOUT:' in out)
    expect('a switch table row is a read, another table row is not', 'APP_TABLE:' in out and 'APP_THREAD' not in out)
    expect('on(), number() and env() are reads', all(n in out for n in ('APP_HISTORY:', 'APP_MIB:', 'APP_CONTEXT:')))
    expect('a commented call reads nothing', 'APP_COMMENTED' not in out)
    with open(os.path.join(tree, 'names.h')) as f:
        header = f.read()
    expect('they are all in the header', all('"%s"' % n in header for n in ('APP_SCALE', 'APP_LAYOUT', 'APP_TABLE', 'APP_HISTORY', 'APP_MIB', 'APP_CONTEXT')))

sys.exit(1 if failures else 0)
