#!/bin/sh
# Cross-builds the libraries the engine needs that devkitPro doesn't package, from the tarballs
# fetch.sh got, into build/deps-wiiu, after libwiiucompat, which fills in what wut leaves out:
#
#   deps/build.sh               all of them, in order
#   deps/build.sh curl ...      just those
#
# zlib comes from devkitPro's ppc portlibs and ICU from build/icu-wiiu-install.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
top=$(dirname "$here")
src="$top/src"
work="$top/build/deps"
prefix="$top/build/deps-wiiu"
icu="$top/build/icu-wiiu-install"

DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
export DEVKITPRO
export PATH="$DEVKITPRO/devkitPPC/bin:$DEVKITPRO/tools/bin:$PATH"
jobs=${JOBS:-4}

# The same flags devkitPro's wiiu portlibs are built with, with this prefix searched first,
# espresso/as for the assembler, which puts a dcbst in front of every stwcx., and strict alignment,
# since Espresso stops the app on a float or double load or store that isn't aligned.
cc=powerpc-eabi-gcc
cxx=powerpc-eabi-g++
ar=powerpc-eabi-gcc-ar
ranlib=powerpc-eabi-gcc-ranlib
cflags="-mcpu=750 -meabi -mhard-float -O2 -ffunction-sections -fdata-sections -B$top/espresso/ -mstrict-align"
# No unwind tables: nothing on the console unwinds through them, and their relocations take room
# in the loader's code area. UNWIND_TABLES=1 keeps them.
[ "${UNWIND_TABLES:-0}" = 1 ] || cflags="$cflags -fno-asynchronous-unwind-tables -fno-unwind-tables"
# DEPS_TRIM=0 builds OpenSSL and sqlite with everything, without the options in openssl-cuts.txt
# and sqlite-cuts.txt.
trim=${DEPS_TRIM:-1}
options_in() {
    grep -v '^#' "$1" | tr '\n' ' '
}
cppflags="-DESPRESSO -D__WIIU__ -D__WUT__ -I$prefix/include -I$DEVKITPRO/portlibs/wiiu/include -I$DEVKITPRO/portlibs/ppc/include -I$DEVKITPRO/wut/include"
ldflags="-L$prefix/lib -L$DEVKITPRO/portlibs/wiiu/lib -L$DEVKITPRO/portlibs/ppc/lib -L$DEVKITPRO/wut/lib -specs=$DEVKITPRO/wut/share/wut.specs"
libs="-lwiiucompat -lwut -lm"

# ccache, when it's on PATH, in front of every compile below, with paths inside the checkout
# hashed relative to it, so another checkout's build of the same library is a hit. FFmpeg's isn't:
# its configure line, install prefix and all, goes into a header all of its files include.
# CCACHE= turns it off.
ccache=${CCACHE-$(command -v ccache || true)}
if [ -n "$ccache" ]; then
    CCACHE_BASEDIR=$(cd "$top/.." && pwd)
    CCACHE_EXTRAFILES="$top/espresso/as"
    export CCACHE_BASEDIR CCACHE_EXTRAFILES
fi
compile="${ccache:+$ccache }$cc"
launcher="-DCMAKE_C_COMPILER_LAUNCHER=$ccache -DCMAKE_CXX_COMPILER_LAUNCHER=$ccache"

mkdir -p "$work/bin" "$prefix/include" "$prefix/lib/pkgconfig"

pkgconfig="$work/bin/powerpc-eabi-pkg-config"
cat > "$pkgconfig" <<EOF
#!/bin/sh
[ "\${1:-}" = --version ] && exec pkg-config --version
PKG_CONFIG_PATH= PKG_CONFIG_SYSROOT_DIR= \\
PKG_CONFIG_LIBDIR="$prefix/lib/pkgconfig:$icu/lib/pkgconfig:$DEVKITPRO/portlibs/wiiu/lib/pkgconfig:$DEVKITPRO/portlibs/ppc/lib/pkgconfig" \\
    exec pkg-config --static "\$@"
EOF
chmod +x "$pkgconfig"

# Quotes each word of a flag string for a meson list.
meson_list() {
    printf '%s\n' "$@" | sed "s/.*/'&'/" | paste -sd, -
}

crossfile="$work/cross.txt"
# shellcheck disable=SC2086
cat > "$crossfile" <<EOF
[binaries]
c = [$(meson_list $ccache "$(command -v $cc)")]
cpp = [$(meson_list $ccache "$(command -v $cxx)")]
ar = '$(command -v $ar)'
strip = '$(command -v powerpc-eabi-strip)'
pkg-config = '$pkgconfig'

[built-in options]
c_args = [$(meson_list $cppflags $cflags)]
cpp_args = [$(meson_list $cppflags $cflags)]
c_link_args = [$(meson_list $ldflags $libs)]
cpp_link_args = [$(meson_list $ldflags $libs)]

[host_machine]
system = 'bare'
cpu_family = 'ppc'
cpu = 'ppc750'
endian = 'big'
EOF

# Unpacks a tarball from src/ into a clean folder under build/deps and prints the folder.
unpack() {
    dir="$work/$1"
    rm -rf "$dir"
    mkdir -p "$dir"
    tar -xf "$src/$2" -C "$dir" --strip-components=1
    echo "$dir"
}

# Meson builds static libraries position-independent unless told not to, and the Cafe OS loader
# takes no GOT or PLT relocations.
meson_build() {
    dir=$1
    shift
    meson setup "$dir/build" "$dir" --cross-file "$crossfile" --buildtype=release \
        --default-library=static -Db_staticpic=false --prefix="$prefix" --libdir=lib "$@"
    ninja -C "$dir/build" -j"$jobs" install
}

cmake_build() {
    dir=$1
    shift
    # shellcheck disable=SC2086
    cmake -G Ninja -S "$dir" -B "$dir/build" -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/WiiU.cmake" \
        -DCMAKE_USER_MAKE_RULES_OVERRIDE="$here/no-pic.cmake" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_PREFIX_PATH="$prefix" -DBUILD_SHARED_LIBS=OFF $launcher "$@"
    ninja -C "$dir/build" -j"$jobs" install
}

build_compat() {
    dir="$work/compat"
    rm -rf "$dir"
    mkdir -p "$dir"
    for file in "$here"/compat/*.c; do
        # shellcheck disable=SC2086
        $compile $cflags $cppflags -I"$src" -std=gnu11 -Wall -c "$file" -o "$dir/$(basename "$file" .c).o"
    done
    rm -f "$prefix/lib/libwiiucompat.a"
    $ar rcs "$prefix/lib/libwiiucompat.a" "$dir"/*.o
    cp "$here/compat/wiiucompat.h" "$prefix/include/"
}

build_sqlite() {
    dir=$(unpack sqlite sqlite-3.53.7.tar.gz)
    # SQLite's generic makefile builds the host tools that generate the amalgamation.
    make -C "$dir" -f Makefile.linux-generic CC=cc -j"$jobs" sqlite3.c
    # No WAL and no memory mapping: Cafe OS can't map files. Only this app opens its databases, so
    # the embedding picks the unix-none VFS, which takes no file locks.
    # shellcheck disable=SC2086
    omit=
    [ "$trim" = 1 ] && omit=$(options_in "$here/sqlite-cuts.txt")
    # shellcheck disable=SC2086
    $compile $cflags $cppflags -DSQLITE_THREADSAFE=1 -DSQLITE_OMIT_WAL -DSQLITE_MAX_MMAP_SIZE=0 \
        -DSQLITE_OMIT_LOAD_EXTENSION -DHAVE_USLEEP=1 $omit -c "$dir/sqlite3.c" -o "$dir/sqlite3.o"
    rm -f "$prefix/lib/libsqlite3.a"
    $ar rcs "$prefix/lib/libsqlite3.a" "$dir/sqlite3.o"
    cp "$dir/sqlite3.h" "$dir/sqlite3ext.h" "$prefix/include/"
    cat > "$prefix/lib/pkgconfig/sqlite3.pc" <<EOF
prefix=$prefix
libdir=\${prefix}/lib
includedir=\${prefix}/include

Name: SQLite
Description: SQL database engine
Version: 3.53.7
Libs: -L\${libdir} -lsqlite3
Cflags: -I\${includedir}
EOF
}

build_libxml2() {
    dir=$(unpack libxml2 libxml2-2.14.6.tar.xz)
    # WebCore hands libxml2 UTF-8 and UTF-16, which it decodes itself, so no iconv or ICU.
    cmake_build "$dir" -DLIBXML2_WITH_ICONV=OFF -DLIBXML2_WITH_ICU=OFF -DLIBXML2_WITH_LZMA=OFF \
        -DLIBXML2_WITH_ZLIB=OFF -DLIBXML2_WITH_PYTHON=OFF -DLIBXML2_WITH_PROGRAMS=OFF \
        -DLIBXML2_WITH_TESTS=OFF -DLIBXML2_WITH_HTTP=OFF -DLIBXML2_WITH_MODULES=OFF
}

build_libpng() {
    dir=$(unpack libpng libpng-1.6.59.tar.xz)
    cmake_build "$dir" -DPNG_SHARED=OFF -DPNG_STATIC=ON -DPNG_TESTS=OFF -DPNG_TOOLS=OFF \
        -DPNG_HARDWARE_OPTIMIZATIONS=OFF
    # libpng's CMake names the library the Windows way on anything it doesn't count as UNIX, but
    # its pkg-config file asks for png16.
    ln -sf liblibpng16_static.a "$prefix/lib/libpng16.a"
}

build_libjpeg() {
    dir=$(unpack libjpeg libjpeg-turbo-3.1.4.1.tar.gz)
    # Its SIMD code is for AltiVec on PowerPC, which Espresso doesn't have.
    cmake_build "$dir" -DENABLE_SHARED=OFF -DENABLE_STATIC=ON -DWITH_SIMD=OFF -DWITH_TURBOJPEG=OFF \
        -DWITH_TOOLS=OFF -DWITH_TESTS=OFF
}

build_libwebp() {
    dir=$(unpack libwebp libwebp-1.6.0.tar.gz)
    cmake_build "$dir" -DWEBP_ENABLE_SIMD=OFF -DWEBP_BUILD_ANIM_UTILS=OFF -DWEBP_BUILD_CWEBP=OFF \
        -DWEBP_BUILD_DWEBP=OFF -DWEBP_BUILD_GIF2WEBP=OFF -DWEBP_BUILD_IMG2WEBP=OFF \
        -DWEBP_BUILD_VWEBP=OFF -DWEBP_BUILD_WEBPINFO=OFF -DWEBP_BUILD_WEBPMUX=OFF \
        -DWEBP_BUILD_EXTRAS=OFF -DWEBP_BUILD_LIBWEBPMUX=ON
}

build_freetype() {
    dir=$(unpack freetype freetype-2.14.3.tar.xz)
    # FreeType's stdio system layer reads a font off the SD card a few bytes at a time for every
    # glyph, so freetype/ftsystem.c goes in its place.
    cp "$here/freetype/ftsystem.c" "$dir/src/base/ftsystem.c"
    # PNG for color emoji fonts; the compressed font formats and HarfBuzz's autohinter stay out.
    cmake_build "$dir" -DFT_REQUIRE_PNG=ON -DFT_REQUIRE_ZLIB=ON -DFT_DISABLE_BZIP2=ON \
        -DFT_DISABLE_BROTLI=ON -DFT_DISABLE_HARFBUZZ=ON
}

build_pixman() {
    dir=$(unpack pixman pixman-0.46.4.tar.xz)
    # Espresso has no AltiVec, so pixman's VMX paths stay off. The loader takes no thread-local
    # relocations either, so its fast path cache goes through pthread keys.
    meson_build "$dir" -Dvmx=disabled -Dopenmp=disabled -Dgtk=disabled -Dlibpng=disabled \
        -Dtls=disabled -Dtests=disabled -Ddemos=disabled
}

build_harfbuzz() {
    dir=$(unpack harfbuzz harfbuzz-12.3.2.tar.xz)
    # A web font could make the stretching of Syriac abbreviation marks write past its buffer.
    patch -F 0 -d "$dir" -p1 < "$here/harfbuzz/stch.patch"
    # devkitPro's harfbuzz has no ICU part, which WebKit's FreeType text code needs. It throws
    # nothing, so with no unwind tables it builds without exceptions, which takes its .eh_frame too.
    eh=
    [ "${UNWIND_TABLES:-0}" = 1 ] || eh=-Dcpp_eh=none
    # shellcheck disable=SC2086
    meson_build "$dir" $eh -Dicu=enabled -Dfreetype=enabled -Dglib=disabled -Dgobject=disabled \
        -Dcairo=disabled -Dchafa=disabled -Dgraphite2=disabled -Dintrospection=disabled \
        -Dtests=disabled -Ddocs=disabled -Dutilities=disabled
}

build_fontconfig() {
    dir=$(unpack fontconfig fontconfig-2.17.1.tar.xz)
    # libxml2 parses the config, since it's here anyway. The console has no font cache to build.
    meson_build "$dir" -Dxml-backend=libxml2 -Ddoc=disabled -Dnls=disabled -Dtests=disabled \
        -Dtools=disabled -Dcache-build=disabled -Diconv=disabled
}

build_cairo() {
    dir=$(unpack cairo cairo-1.18.6.tar.xz)
    # WEBKIT_GRANULE_PAD=ON puts each freed pool, which paint workers on three cores take from and
    # give back to, on 128 bytes of its own, with its top off its slots' granules.
    if [ "${WEBKIT_GRANULE_PAD:-OFF}" = ON ]; then
        patch -F 0 -d "$dir" -p1 < "$here/cairo/freed-pool-granules.patch"
    fi
    # Making a face checks its font file is there, every time. libwiiucompat keeps the answers.
    patch -F 0 -d "$dir" -p1 < "$here/cairo/font-file-check.patch"
    # WebKit only paints into image surfaces. Without zlib, cairo leaves out its PDF, PostScript
    # and script backends, which don't build against newlib anyway.
    meson_build "$dir" -Dfreetype=enabled -Dfontconfig=enabled -Dpng=enabled -Dzlib=disabled \
        -Dxlib=disabled -Dxcb=disabled -Dquartz=disabled -Ddwrite=disabled -Dtee=disabled \
        -Dglib=disabled -Dspectre=disabled -Dsymbol-lookup=disabled -Dlzo=disabled \
        -Dtests=disabled -Dgtk_doc=false
}

build_openssl() {
    dir=$(unpack openssl openssl-3.5.10.tar.gz)
    # A target of its own: 32-bit big-endian PowerPC, no assembly, static only. Seeding goes through
    # getentropy, which libwiiucompat provides; OpenSSL only takes it as a weak symbol, so whatever
    # links this links with -Wl,--require-defined=getentropy too.
    cat > "$dir/wiiu.conf" <<EOF
my %targets = (
    "wiiu" => {
        inherit_from => [ "BASE_unix" ],
        CC => "$compile",
        AR => "$ar",
        RANLIB => "$ranlib",
        CFLAGS => "$cflags",
        cppflags => "$cppflags",
        lib_cppflags => "-DB_ENDIAN -DNO_SYSLOG",
        bn_ops => "BN_LLONG RC4_CHAR",
        thread_scheme => "pthreads",
        dso_scheme => "none",
        perlasm_scheme => "void",
        ex_libs => "",
    },
);
EOF
    cuts=
    [ "$trim" = 1 ] && cuts=$(options_in "$here/openssl-cuts.txt")
    # enable-weak-ssl-ciphers and zlib are for Safari's TLS hello: the three 3DES suites and
    # compress_certificate. The weak set also has RC4, so the engine only ever names the 3DES ones.
    # Whatever links libcrypto links devkitPro's libz too.
    # shellcheck disable=SC2086
    (cd "$dir" && ./Configure wiiu --config="$dir/wiiu.conf" --prefix="$prefix" --libdir=lib \
        --with-rand-seed=getrandom no-asm no-shared no-dso no-engine no-async no-afalgeng \
        no-secure-memory no-quic no-tests no-apps no-docs no-ui-console no-autoload-config \
        $cuts enable-weak-ssl-ciphers zlib --with-zlib-include="$DEVKITPRO/portlibs/ppc/include" \
        --with-zlib-lib="$DEVKITPRO/portlibs/ppc/lib")
    make -C "$dir" -j"$jobs" build_libs
    make -C "$dir" install_dev
}

build_libpsl() {
    dir=$(unpack libpsl libpsl-0.23.3.tar.gz)
    # The public suffix list goes into the library, so nothing reads it off the SD card.
    meson_build "$dir" -Druntime=no -Dbuiltin=true -Dtests=false -Ddocs=false
}

build_brotli() {
    dir=$(unpack brotli brotli-1.2.1.tar.gz)
    cmake_build "$dir" -DBROTLI_BUILD_TOOLS=OFF -DBROTLI_DISABLE_TESTS=ON
}

build_woff2() {
    dir=$(unpack woff2 woff2-1.0.3.tar.gz)
    # Build only the two decoder libraries. The tools do not link against wut, so install by hand.
    # shellcheck disable=SC2086
    cmake -G Ninja -S "$dir" -B "$dir/build" -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/WiiU.cmake" \
        -DCMAKE_USER_MAKE_RULES_OVERRIDE="$here/no-pic.cmake" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_PREFIX_PATH="$prefix" -DBUILD_SHARED_LIBS=OFF \
        -DNOISY_LOGGING=OFF -DCANONICAL_PREFIXES=ON $launcher
    ninja -C "$dir/build" -j"$jobs" woff2common woff2dec
    mkdir -p "$prefix/include/woff2"
    cp "$dir"/include/woff2/*.h "$prefix/include/woff2/"
    cp "$dir/build/libwoff2common.a" "$dir/build/libwoff2dec.a" "$prefix/lib/"
    cp "$dir/build/libwoff2common.pc" "$dir/build/libwoff2dec.pc" "$prefix/lib/pkgconfig/"
}

build_nghttp2() {
    dir=$(unpack nghttp2 nghttp2-1.72.0.tar.xz)
    # nghttp2 1.72 drops the priority a request is submitted with. nghttp2/priority.patch puts one
    # that isn't the default into the request's HEADERS, which curl/http2.patch asks for.
    patch -F 0 -d "$dir" -p1 < "$here/nghttp2/priority.patch"
    (cd "$dir" && ./configure --host=powerpc-eabi --prefix="$prefix" --disable-shared --enable-static \
        --enable-lib-only CC="$compile" AR="$ar" RANLIB="$ranlib" CFLAGS="$cflags" CPPFLAGS="$cppflags" \
        LDFLAGS="$ldflags" LIBS="$libs" PKG_CONFIG="$pkgconfig")
    make -C "$dir/lib" -j"$jobs"
    make -C "$dir/lib" install
}

build_curl() {
    dir=$(unpack curl curl-8.24.0.tar.xz)
    # curl/http2.patch makes its HTTP/2 client open a connection with the SETTINGS, connection
    # WINDOW_UPDATE and HEADERS priority Safari sends. WEBKIT_HTTP2=0 keeps the engine on
    # HTTP/1.1.
    patch -F 0 -d "$dir" -p1 < "$here/curl/http2.patch"
    # The switches devkitPro's wiiu-curl uses, with OpenSSL for WebKit's TLS code in place of
    # mbedTLS. No CA bundle or path: the engine brings its own.
    (cd "$dir" && ./configure --host=powerpc-eabi --prefix="$prefix" --disable-shared --enable-static \
        --disable-ipv6 --disable-unix-sockets --disable-threaded-resolver \
        --disable-socketpair --enable-websockets --disable-manual --disable-docs \
        --disable-ldap --disable-rtsp --disable-dict --disable-telnet --disable-tftp --disable-pop3 \
        --disable-imap --disable-smtp --disable-gopher --disable-mqtt \
        --with-openssl="$prefix" --with-libpsl --with-zlib --with-brotli="$prefix" --without-zstd \
        --without-libidn2 --with-nghttp2="$prefix" --without-ca-bundle --without-ca-path \
        CC="$compile" AR="$ar" RANLIB="$ranlib" CFLAGS="$cflags" CPPFLAGS="$cppflags" \
        LDFLAGS="$ldflags" LIBS="$libs" PKG_CONFIG="$pkgconfig")
    # curl sets close-on-exec on every socket it opens with fcntl(F_SETFD) and gives up on the
    # connection when that fails, which wut's fcntl always does for a socket. Nothing on the console
    # can exec, so HAVE_FCNTL goes. HAVE_FCNTL_O_NONBLOCK, how curl makes a socket non-blocking,
    # stays.
    config="$dir/lib/curl_config.h"
    grep -v '^#define HAVE_FCNTL 1$' "$config" > "$config.new"
    mv "$config.new" "$config"
    if grep -q '^#define HAVE_FCNTL 1$' "$config" || ! grep -q '^#define HAVE_FCNTL_O_NONBLOCK 1$' "$config"; then
        echo "curl_config.h doesn't look the way build_curl expects" >&2
        exit 1
    fi
    make -C "$dir/lib" -j"$jobs"
    make -C "$dir/lib" install
    make -C "$dir/include" install
    cp "$dir/libcurl.pc" "$prefix/lib/pkgconfig/"
}

build_ffmpeg() {
    dir=$(unpack ffmpeg ffmpeg-9.0.3.tar.xz)
    # The decoders, demuxers and parsers of the full set in ffmpeg-sets.txt, the two bitstream
    # filters and swresample for VOD segments and progressive MP4. No protocols: the engine feeds
    # avformat through its own AVIOContext.
    # Video goes through the console's own H.264 decoder, and TS through the engine's TsDemuxer.
    # Espresso has no AltiVec, and FFmpeg's threads would only help codecs this build leaves out.
    # configure puts its own -O3 after --extra-cflags, so --optflags is what sets the level, and
    # this builds at -O2.
    enable=$(sh "$here/ffmpeg-sets.sh" configure)
    (cd "$dir" && ./configure --prefix="$prefix" --enable-cross-compile --cross-prefix=powerpc-eabi- --cc="$compile" \
        --arch=ppc --cpu=750 --target-os=none --disable-altivec --disable-vsx --disable-power8 --optflags=-O2 \
        --disable-everything --disable-autodetect $enable \
        --enable-bsf=h264_mp4toannexb,aac_adtstoasc --disable-iamf --disable-programs \
        --disable-doc --disable-avdevice --enable-avformat --disable-swscale --enable-swresample --disable-avfilter --disable-network \
        --disable-pthreads --disable-debug --enable-static --disable-shared --pkg-config="$pkgconfig" \
        --extra-cflags="$cflags $cppflags" --extra-ldflags="$ldflags" --extra-libs="$libs")
    # Stops here if the configured tree turned on GPL, version 3, nonfree or an external library.
    python3 "$here/../check-ffmpeg-license.py" --config-h "$dir/config.h"
    make -C "$dir" -j"$jobs"
    make -C "$dir" install
    # libavcodec.a is the marker the Makefile checks, so it goes back last, after the set objects.
    mv -f "$prefix/lib/libavcodec.a" "$prefix/lib/libavcodec.a.pending"

    # FFmpeg registers what its codec, parser and demuxer lists point at, and those lists are
    # #included into allcodecs.o, parsers.o and allformats.o. Per set, those three get compiled
    # again with FFmpeg's own flags and the set's lists ahead of the tree's on the include path, into
    # lib/ffmpeg-sets/<set>/. An app that links them ahead of the libraries registers only the set.
    # The bitstream filter list stays whole.
    ffcc=$(printf 'print:\n\t@echo $(CC)\n' | make -s --no-print-directory -C "$dir" -f ffbuild/config.mak -f - print)
    ffflags=$(printf 'print:\n\t@echo $(CPPFLAGS) $(CFLAGS)\n' | make -s --no-print-directory -C "$dir" -f ffbuild/config.mak -f - print)
    rm -rf "$dir/sets" "$prefix/lib/ffmpeg-sets"
    for codecs in $(sh "$here/ffmpeg-sets.sh" sets); do
        out="$dir/sets/$codecs"
        mkdir -p "$out/libavcodec" "$out/libavformat" "$prefix/lib/ffmpeg-sets/$codecs"
        set_list "$dir" "$codecs" decoder libavcodec/codec_list.c
        set_list "$dir" "$codecs" parser libavcodec/parser_list.c
        set_list "$dir" "$codecs" demuxer libavformat/demuxer_list.c
        for file in libavcodec/allcodecs libavcodec/parsers libavformat/allformats; do
            obj="$out/$(basename "$file").o"
            (cd "$dir" && $ffcc -I"$out" -I. $ffflags -DHAVE_AV_CONFIG_H -c -o "$obj" "$file.c")
            cp "$obj" "$prefix/lib/ffmpeg-sets/$codecs/"
        done
    done
    mv -f "$prefix/lib/libavcodec.a.pending" "$prefix/lib/libavcodec.a"
}

# Writes one of FFmpeg's generated component lists for a set: configure's own lines for the set's
# names, in configure's order. Fails on a name configure didn't enable.
set_list() {
    names=$(sh "$here/ffmpeg-sets.sh" names "$2" "$3")
    awk -v names=",$names," -v kind="$3" '
        NR == 1 || /NULL/ { print; next }
        {
            name = $0
            sub(/^ *&ff_/, "", name)
            sub("_" kind ",$", "", name)
            if (index(names, "," name ","))
                print
        }' "$1/$4" > "$1/sets/$2/$4"
    want=$(printf '%s' "$names" | tr , '\n' | grep -c . || true)
    got=$(grep -c '&ff_' "$1/sets/$2/$4" || true)
    if [ "$want" -ne "$got" ]; then
        echo "set $2 names $3s the FFmpeg build doesn't have: $names" >&2
        exit 1
    fi
}

all="compat sqlite libxml2 libpng libjpeg libwebp freetype pixman harfbuzz fontconfig cairo openssl libpsl brotli woff2 nghttp2 curl ffmpeg"
for name in ${*:-$all}; do
    case " $all " in
    *" $name "*) ;;
    *) echo "unknown library $name, not one of: $all" >&2; exit 1 ;;
    esac
    echo "== $name"
    "build_$name"
done
