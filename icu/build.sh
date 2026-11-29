#!/bin/sh
# Builds ICU from src/icu, statically, into build/icu-<target>-install.
#   icu/build.sh host   for the Mac; the console build runs its tools
#   icu/build.sh wiiu   for the console with devkitPPC and wut
# The console build packs its data as icudt70b.dat, a big-endian archive the app loads from
# the SD card at run time, so the RPX doesn't carry the tables. The host build makes the data
# from the sources in src/icu/source/data, cut down by filter.json, and the console build packs
# that.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
top=$(dirname "$here")
src="$top/src/icu/source"
target=${1:?host or wiiu}
out="$top/build/icu-$target"
prefix="$top/build/icu-$target-install"
jobs=$(sysctl -n hw.ncpu 2>/dev/null || nproc)

# ccache, when it's on PATH, in front of the compilers, with paths inside the checkout hashed
# relative to it, so another checkout's build of ICU is a hit. CCACHE= turns it off.
ccache=${CCACHE-$(command -v ccache || true)}
if [ -n "$ccache" ]; then
    CCACHE_BASEDIR=$(cd "$top/.." && pwd)
    CCACHE_EXTRAFILES="$top/espresso/as"
    export CCACHE_BASEDIR CCACHE_EXTRAFILES
fi

common_args="--prefix=$prefix --enable-static --disable-shared --disable-tests --disable-samples"

# configure writes the data build's rules from the filter, so a changed filter means running
# this again.
[ -f "$src/data/locales/root.txt" ] || { echo "src/icu has no data sources, run fetch.sh" >&2; exit 1; }
ICU_DATA_FILTER_FILE="$here/filter.json"
export ICU_DATA_FILTER_FILE
make_args=

mkdir -p "$out"
cd "$out"

case "$target" in
host)
    # The tools here only pack data, so the library can go without it.
    "$src/configure" $common_args --with-data-packaging=archive \
        CC="${ccache:+$ccache }cc" CXX="${ccache:+$ccache }c++" CFLAGS="-O2" CXXFLAGS="-O2 -std=c++17"
    ;;
wiiu)
    [ -x "$top/build/icu-host/bin/icupkg" ] || { echo "build the host ICU first" >&2; exit 1; }
    # The host tools can't build data from source into the big-endian package, so this build
    # unpacks the host's archive and packs it again under the console's name.
    make_args="ICUDATA_SOURCE_ARCHIVE=$top/build/icu-host-install/share/icu/70.1/icudt70l.dat"
    dkp=${DEVKITPRO:-/opt/devkitpro}
    ppc="$dkp/devkitPPC/bin/powerpc-eabi-"
    # configure has no fragment for powerpc-eabi and falls back to mh-unknown, which only
    # prints an error; this one is mh-linux without the shared library bits.
    cp "$here/mh-wiiu" "$src/config/mh-unknown"
    # espresso/as puts a dcbst in front of every stwcx., and alignment is strict, as for the rest
    # of the engine.
    arch="-mcpu=750 -meabi -mhard-float -ffunction-sections -fdata-sections -B$top/espresso/ -mstrict-align"
    # No unwind tables, as in deps/build.sh. ICU throws nothing, so its C++ builds without
    # exceptions too, or every function that calls another keeps an .eh_frame entry. UNWIND_TABLES=1
    # keeps them.
    cxxarch=
    [ "${UNWIND_TABLES:-0}" = 1 ] || { arch="$arch -fno-asynchronous-unwind-tables -fno-unwind-tables"; cxxarch=-fno-exceptions; }
    defs="-DESPRESSO -D__WIIU__ -D__WUT__ -isystem $dkp/wut/include"
    # newlib has no mmap, popen, dlopen or nl_langinfo worth using, and everything here is UTF-8.
    icudefs="-DU_HAVE_MMAP=0 -DU_HAVE_POPEN=0 -DU_ENABLE_DYLOAD=0 -DU_HAVE_NL_LANGINFO_CODESET=0 -DU_CHARSET_IS_UTF8=1"
    "$src/configure" $common_args --host=powerpc-eabi --with-cross-build="$top/build/icu-host" \
        --disable-tools --disable-extras --disable-icuio --disable-layoutex --disable-dyload \
        --with-data-packaging=archive \
        CC="${ccache:+$ccache }${ppc}gcc" CXX="${ccache:+$ccache }${ppc}g++" AR="${ppc}ar" RANLIB="${ppc}ranlib" \
        CPPFLAGS="$defs $icudefs" CFLAGS="$arch -O2" CXXFLAGS="$arch $cxxarch -O2 -std=c++17" \
        LDFLAGS="-specs=$dkp/wut/share/wut.specs -L$dkp/wut/lib" LIBS="-lwut"
    ;;
*)
    echo "unknown target $target" >&2
    exit 1
    ;;
esac

make -j"$jobs" $make_args
make install $make_args

if [ "$target" = wiiu ]; then
    # The cross build packs the data in the Mac's byte order under the big-endian name, which
    # udata_setCommonData refuses with U_INVALID_FORMAT_ERROR, so icupkg swaps the installed copy.
    # It only writes names ending in .dat, and the name is also the package's. make takes
    # libicuuc.a to mean this script finished, so that goes if the swap doesn't.
    dat="$prefix/share/icu/70.1/icudt70b.dat"
    mkdir -p "$out/swapped"
    if ! "$top/build/icu-host/bin/icupkg" -tb "$dat" "$out/swapped/icudt70b.dat"; then
        rm -f "$prefix/lib/libicuuc.a"
        exit 1
    fi
    mv "$out/swapped/icudt70b.dat" "$dat"
    # The lean copy goes without the trees in lean.txt. icupkg names a package after its file, so
    # it's written as icudt70b.dat in a folder of its own and renamed.
    trees=$(grep -v '^#' "$here/lean.txt" | paste -sd '|' -)
    mkdir -p "$out/lean"
    "$top/build/icu-host/bin/icupkg" -l "$dat" | grep -E "^($trees)/" > "$out/lean/remove.txt"
    if ! "$top/build/icu-host/bin/icupkg" -r "$out/lean/remove.txt" "$dat" "$out/lean/icudt70b.dat"; then
        rm -f "$prefix/lib/libicuuc.a"
        exit 1
    fi
    mv "$out/lean/icudt70b.dat" "$prefix/share/icu/70.1/icudt70b-lean.dat"
fi
