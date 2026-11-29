# The embedding headers on their own, public only and with BISCOTTI_WITH_INTERNAL, and BISCOTTI_DEPRECATED,
# through the Mac's compiler and devkitPPC's, with -fsyntax-only. Nothing is linked and nothing runs.
# usage: sh sdkheaders/syntax.sh   (DEVKITPRO defaults to /opt/devkitpro)
set -e
cd "$(dirname "$0")/.."
DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
PPC="$DEVKITPRO/devkitPPC/bin/powerpc-eabi-g++"
WARN="-Wall -Wextra -Werror -Iport/Source/WebKitLegacy/wiiu"
err=$(mktemp)
failed=0
check() {
    name=$1
    shift
    if "$@" 2>"$err"; then
        echo "ok   $name"
    else
        echo "FAIL $name"
        head -30 "$err"
        failed=1
    fi
}
# The same, with a build that has to fail: a use of a BISCOTTI_DEPRECATED declaration warns.
refused() {
    name=$1
    shift
    if "$@" 2>"$err"; then
        echo "FAIL $name: built with no warning"
        failed=1
    elif grep -q "use newCall" "$err"; then
        echo "ok   $name"
    else
        echo "FAIL $name"
        head -30 "$err"
        failed=1
    fi
}
for file in sdkheaders/public-only.cpp sdkheaders/forwarding.cpp sdkheaders/deprecated.cpp; do
    check "mac $file" c++ -std=c++17 $WARN -fsyntax-only "$file"
    if [ -x "$PPC" ]; then
        check "ppc $file" "$PPC" -std=gnu++20 -mcpu=750 -meabi -mhard-float $WARN -fsyntax-only "$file"
    else
        echo "skip ppc $file: no $PPC"
    fi
done
file=sdkheaders/deprecated.cpp
refused "mac $file, deprecated call" c++ -std=c++17 $WARN -DBISCOTTI_USE_DEPRECATED -fsyntax-only "$file"
if [ -x "$PPC" ]; then
    refused "ppc $file, deprecated call" "$PPC" -std=gnu++20 -mcpu=750 -meabi -mhard-float $WARN -DBISCOTTI_USE_DEPRECATED -fsyntax-only "$file"
fi
rm -f "$err"
exit $failed
