# BiscottiApp.h through devkitPPC's compiler with wut's headers, ProcUI's side included, and
# webtest's main.cpp, which runs on it. -fsyntax-only: nothing is linked and nothing runs. usage:
# [DEPS_PREFIX=<built deps>] sh present/biscottiapp-syntax.sh (DEVKITPRO defaults to /opt/devkitpro)
# webtest's main.cpp needs cairo's and FreeType's headers, so it's checked only with DEPS_PREFIX
# set.
set -e
cd "$(dirname "$0")/.."
DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
CXX="$DEVKITPRO/devkitPPC/bin/powerpc-eabi-g++"
FLAGS="-std=gnu++20 -mcpu=750 -meabi -mhard-float -O0 -Wall -Wextra -Werror -D__WIIU__ -D__WUT__ \
 -isystem $DEVKITPRO/wut/include -isystem $DEVKITPRO/wut/usr/include -isystem $DEVKITPRO/portlibs/ppc/include \
 -Ipresent -Ideps/compat -Iport/Source/WebKitLegacy/wiiu"
[ -x "$CXX" ] || { echo "no $CXX"; exit 1; }
err=$(mktemp)
failed=0
if printf '#include "BiscottiApp.h"\nint main() { return Biscotti::App("syntax", { }).run(); }\n' |
    "$CXX" $FLAGS -fsyntax-only -x c++ - 2>"$err"; then
    echo "ok   present/BiscottiApp.h"
else
    echo "FAIL present/BiscottiApp.h"
    head -30 "$err"
    failed=1
fi
if [ -n "$DEPS_PREFIX" ]; then
    if "$CXX" $FLAGS -Imedia -isystem "$DEPS_PREFIX/include/cairo" -isystem "$DEPS_PREFIX/include/freetype2" \
        -isystem "$DEPS_PREFIX/include" -fsyntax-only webtest/main.cpp 2>"$err"; then
        echo "ok   webtest/main.cpp"
    else
        echo "FAIL webtest/main.cpp"
        head -30 "$err"
        failed=1
    fi
else
    echo "skip webtest/main.cpp, no DEPS_PREFIX"
fi
rm -f "$err"
exit $failed
