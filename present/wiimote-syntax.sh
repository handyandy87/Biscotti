# The reader's console file, the UI sounds', the apps' remotes and the probe app through devkitPPC's compiler with -fsyntax-only.
# Nothing is linked and nothing runs.
# usage: sh present/wiimote-syntax.sh   (DEVKITPRO defaults to /opt/devkitpro)
set -e
cd "$(dirname "$0")/.."
DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
CXX="$DEVKITPRO/devkitPPC/bin/powerpc-eabi-g++"
FLAGS="-std=gnu++20 -mcpu=750 -meabi -mhard-float -ffunction-sections -fdata-sections -O0 -Wall -Wextra -Werror \
 -D__WIIU__ -D__WUT__ -isystem $DEVKITPRO/wut/include -isystem $DEVKITPRO/wut/usr/include -isystem $DEVKITPRO/portlibs/ppc/include -Ipresent -Ideps/compat"
[ -x "$CXX" ] || { echo "no $CXX"; exit 1; }
err=$(mktemp)
failed=0
for file in present/Heartbeat.cpp present/WiimoteInput.cpp present/WiimoteCursorLayer.cpp wiimotetest/main.cpp; do
    if "$CXX" $FLAGS -fsyntax-only "$file" 2>"$err"; then
        echo "ok   $file"
    else
        echo "FAIL $file"
        head -30 "$err"
        failed=1
    fi
done
for file in present/UiSoundBank.cpp present/AppSounds.cpp wiimotetest/main.cpp present/AppRemotes.cpp; do
    if "$CXX" $FLAGS -std=gnu++20 -Imedia -Iport/Source/WebKitLegacy/wiiu -isystem $DEVKITPRO/wut/usr/include -fsyntax-only "$file" 2>"$err"; then
        echo "ok   $file"
    else
        echo "FAIL $file"
        head -30 "$err"
        failed=1
    fi
done
rm -f "$err"
exit $failed
