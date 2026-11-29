#!/bin/sh
# The as wrapper on three files: a stwcx. that gets its dcbst inline, a conditional branch that
# goes out of reach once the dcbst is in and takes the stub path, and a bad opcode that has to
# stay an error.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=${1:?an out dir}
ppc=${DEVKITPRO:-/opt/devkitpro}/devkitPPC/bin/powerpc-eabi-
mkdir -p "$out"
failed=0
pass() { echo "pass: $1"; }
fail() { echo "FAIL: $1"; failed=1; }

printf '\tstwcx. 3,0,4\n\tblr\n' > "$out/plain.s"
sh "$here/as" -o "$out/plain.o" "$out/plain.s"
"${ppc}objdump" -d "$out/plain.o" > "$out/plain.txt"
grep -q 'dcbst' "$out/plain.txt" && grep -q 'stwcx\.' "$out/plain.txt" && pass "inline dcbst" || fail "inline dcbst"

# bne at 0, stwcx. at 4, the target 32764 bytes on: the farthest a bc reaches, until the dcbst adds four.
printf '\tbne 1f\n\tstwcx. 3,0,4\n\t.space 32756\n1:\tblr\n' > "$out/far.s"
if "${ppc}as" -o "$out/far-direct.o" "$out/far.s" 2> /dev/null; then
    pass "the file fits without the wrapper"
else
    fail "the test file doesn't fit before the dcbst"
fi
printf '\tbne 1f\n\tdcbst 0,4\n\tstwcx. 3,0,4\n\t.space 32756\n1:\tblr\n' > "$out/far-inline.s"
if "${ppc}as" -o "$out/far-inline.o" "$out/far-inline.s" 2> /dev/null; then
    fail "the file still fits with the dcbst, so the stub path isn't reached"
else
    pass "the file is out of reach with the dcbst inline"
fi
if sh "$here/as" -o "$out/far.o" "$out/far.s" 2> "$out/far.err"; then
    "${ppc}objdump" -dr "$out/far.o" > "$out/far.txt"
    grep -q 'dcbst' "$out/far.txt" && grep -q 'stwcx\.' "$out/far.txt" && pass "stub path assembles with dcbst and stwcx." || fail "stub path lost the dcbst or stwcx."
else
    fail "stub path: $(head -2 "$out/far.err")"
fi

printf '\tnotanopcode 1,2\n' > "$out/bad.s"
if sh "$here/as" -o "$out/bad.o" "$out/bad.s" 2> /dev/null; then fail "a bad opcode assembled"; else pass "a bad opcode stays an error"; fi
exit "$failed"
