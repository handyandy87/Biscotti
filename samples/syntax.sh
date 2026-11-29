# Each sample's main source through devkitPPC's compiler with wut's headers and the core's include
# folders. -fsyntax-only: nothing is linked and nothing runs, and no deps prefix is needed, since
# the sample headers don't reach cairo or FFmpeg. sdl2sample is checked only when the SDL2 port is
# installed.
# usage: sh samples/syntax.sh   (DEVKITPRO defaults to /opt/devkitpro)
set -e
cd "$(dirname "$0")/.."
DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
CXX="$DEVKITPRO/devkitPPC/bin/powerpc-eabi-g++"
CC="$DEVKITPRO/devkitPPC/bin/powerpc-eabi-gcc"
MACHINE="-mcpu=750 -meabi -mhard-float -O0 -Wall -Wextra -Werror -D__WIIU__ -D__WUT__"
FLAGS="$MACHINE -isystem $DEVKITPRO/wut/include -isystem $DEVKITPRO/wut/usr/include -isystem $DEVKITPRO/portlibs/ppc/include \
 -Ipresent -Imedia -Ideps/compat -Iport/Source/WebKitLegacy/wiiu"
[ -x "$CXX" ] || { echo "no $CXX"; exit 1; }
err=$(mktemp)
failed=0
for main in samples/*/main.cpp; do
    if "$CXX" -std=gnu++20 $FLAGS -fsyntax-only "$main" 2>"$err"; then
        echo "ok   $main"
    else
        echo "FAIL $main"
        head -30 "$err"
        failed=1
    fi
done
SDL="$DEVKITPRO/portlibs/wiiu/include/SDL2"
for main in samples/*/main.c; do
    if [ ! -d "$SDL" ]; then
        echo "skip $main, no SDL2 port"
    elif "$CC" -std=gnu11 $MACHINE -isystem "$DEVKITPRO/wut/include" -I"$SDL" -I"$DEVKITPRO/portlibs/wiiu/include" -fsyntax-only "$main" 2>"$err"; then
        echo "ok   $main"
    else
        echo "FAIL $main"
        head -30 "$err"
        failed=1
    fi
done
rm -f "$err"
exit $failed
