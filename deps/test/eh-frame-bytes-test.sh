#!/bin/sh
# eh-frame-bytes.sh against objects devkitPPC builds with and without unwind tables: 0 for C and
# for C++ without exceptions built the way deps/build.sh and icu/build.sh build them, more than 0
# for the same code with the tables, and 0 for a file that isn't there.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
deps=$(dirname "$here")
out=${1:?an out dir}
ppc=${DEVKITPRO:-/opt/devkitpro}/devkitPPC/bin/powerpc-eabi-
mkdir -p "$out"
printf 'void g(int);\nint f(int x) { g(x); return x + 1; }\n' > "$out/call.c"
printf 'struct A { ~A(); };\nvoid g(int);\nint f(int x) { A a; g(x); return x + 1; }\n' > "$out/call.cpp"
off="-fno-asynchronous-unwind-tables -fno-unwind-tables"
"${ppc}gcc" -O2 -mcpu=750 -c "$out/call.c" -o "$out/c-tables.o"
"${ppc}gcc" -O2 -mcpu=750 $off -c "$out/call.c" -o "$out/c-none.o"
"${ppc}g++" -O2 -mcpu=750 $off -c "$out/call.cpp" -o "$out/cpp-exceptions.o"
"${ppc}g++" -O2 -mcpu=750 $off -fno-exceptions -c "$out/call.cpp" -o "$out/cpp-none.o"
rm -f "$out/none.a"
"${ppc}ar" rcs "$out/none.a" "$out/c-none.o" "$out/cpp-none.o"

failed=0
expect() {
    got=$(sh "$deps/eh-frame-bytes.sh" "$@")
    case $expected in
    0) [ "$got" = 0 ] ;;
    *) [ "$got" -gt 0 ] ;;
    esac && echo "pass: $* -> $got" || { echo "FAIL: $* -> $got, wanted $expected"; failed=1; }
}
expected=0 expect "$out/c-none.o"
expected=0 expect "$out/cpp-none.o"
expected=0 expect "$out/none.a"
expected=0 expect "$out/missing.a"
expected=some expect "$out/c-tables.o"
expected=some expect "$out/cpp-exceptions.o"
expected=some expect "$out/none.a" "$out/c-tables.o"
# A missing size tool is an error with no count, not a 0.
got=$(DEVKITPRO="$out/no-devkitpro" sh "$deps/eh-frame-bytes.sh" "$out/c-tables.o" 2> /dev/null) && rc=0 || rc=$?
if [ "$rc" != 0 ] && [ -z "$got" ]; then echo "pass: no size tool -> exit $rc"; else echo "FAIL: no size tool -> exit $rc, printed '$got'"; failed=1; fi
# A file the tool can't read is an error too.
printf 'not an object\n' > "$out/bad.o"
got=$(sh "$deps/eh-frame-bytes.sh" "$out/bad.o" 2> /dev/null) && rc=0 || rc=$?
if [ "$rc" != 0 ] && [ -z "$got" ]; then echo "pass: unreadable object -> exit $rc"; else echo "FAIL: unreadable object -> exit $rc, printed '$got'"; failed=1; fi
exit "$failed"
