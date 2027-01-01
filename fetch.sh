#!/bin/sh
# Gets webkitty, ICU and the libraries in deps/ at the versions the port is written against into
# src/, then lays the port over webkitty: port/ copied in, webkitty.patch applied. Run it again to
# start from a clean tree; anything changed in src/ that sync-port.sh hasn't saved is lost.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
src="$here/src"

# webkitty's morphos_2.50.4 branch, 2026-06-30, the WebKitGTK 2.50.4 tree Wayfarer ships.
webkitty_url=https://github.com/jacadcaps/webkitty.git
webkitty_commit=ee0cb38b6d5a5af4a37ca845cb785b3d770ae923

mkdir -p "$src"

# Downloads a tarball into src/ unless a copy with the right checksum is already there, under the
# URL's own file name or the one given third.
fetch() {
    file="$src/${3:-$(basename "$1")}"
    if [ ! -f "$file" ] || [ "$(shasum -a 256 "$file" | cut -d' ' -f1)" != "$2" ]; then
        curl -fsSL -o "$file" "$1"
    fi
    if [ "$(shasum -a 256 "$file" | cut -d' ' -f1)" != "$2" ]; then
        echo "$(basename "$file") doesn't match its checksum" >&2
        exit 1
    fi
}

rm -rf "$src/webkitty"
git init -q "$src/webkitty"
git -C "$src/webkitty" remote add origin "$webkitty_url"
# Only what the engine builds from; the whole tree is over a gigabyte.
git -C "$src/webkitty" sparse-checkout set Source/cmake Source/WTF Source/JavaScriptCore Source/bmalloc \
    Source/WebCore Source/WebKitLegacy \
    Source/ThirdParty/unifdef Source/ThirdParty/capstone Source/ThirdParty/gtest
git -C "$src/webkitty" fetch -q --depth 1 --filter=blob:none origin "$webkitty_commit"
git -C "$src/webkitty" checkout -q FETCH_HEAD
cp -R "$here/port/." "$src/webkitty/"
git -C "$src/webkitty" apply "$here/webkitty.patch"

fetch https://github.com/unicode-org/icu/releases/download/release-70-1/icu4c-70_1-src.tgz \
    8d205428c17bf13bb535300669ed28b338a157b1c01ae66d31d0d3e2d47c3fd5
fetch https://github.com/unicode-org/icu/releases/download/release-70-1/icu4c-70_1-data.zip \
    c72723ddba3300ffb231d6b09e2a728ea6e89de10ed5927f74bacbd77042336e
rm -rf "$src/icu"
tar -xzf "$src/icu4c-70_1-src.tgz" -C "$src"
# The data sources replace the prebuilt icudt70l.dat, which ICU would use as is, ignoring
# icu/filter.json.
unzip -q -o "$src/icu4c-70_1-data.zip" -d "$src/icu/source"
rm "$src/icu/source/data/in/icudt70l.dat"

# Mozilla's root certificates as curl publishes them, dated, for apps to ship as their bundle.
fetch https://curl.se/ca/cacert-2026-12-03.pem \
    e356a5219f234da64b8589947e3a6f1ed9fc0906358c8d354d804bf3c0ff2f12

# dlmalloc, which libwiiucompat builds as the malloc every app links in place of newlib's.
fetch https://gee.cs.oswego.edu/pub/misc/malloc-2.8.6.c \
    103602c3fcbe200d5e257cdd7353d84bcc033d887bea3b245321319bf5401f47

# The libraries deps/build.sh cross-builds. It unpacks them itself.
fetch https://sqlite.org/src/tarball/sqlite-3.53.7.tar.gz?r=version-3.53.7 \
    90bd4009183c1ef0889e8ca68dfb664b22871053ead30039a14a16b96432cd87 sqlite-3.53.7.tar.gz
fetch https://download.gnome.org/sources/libxml2/2.14/libxml2-2.14.6.tar.xz \
    7ce458a0affeb83f0b55f1f4f9e0e55735dbfc1a9de124ee86fb4a66b597203a
fetch https://download.sourceforge.net/libpng/libpng-1.6.59.tar.xz \
    d80dd2a38a37f803cb9b6ac7b14bd6e74ddc3b654780a8380bdf93523fdb4389
fetch https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.1.4.1/libjpeg-turbo-3.1.4.1.tar.gz \
    ecae8008e2cc9ade2f2c1bb9d5e6d4fb73e7c433866a056bd82980741571a022
fetch https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.6.0.tar.gz \
    e4ab7009bf0629fd11982d4c2aa83964cf244cffba7347ecd39019a9e38c4564
fetch https://download.savannah.gnu.org/releases/freetype/freetype-2.14.3.tar.xz \
    36bc4f1cc413335368ee656c42afca65c5a3987e8768cc28cf11ba775e785a5f
fetch https://cairographics.org/releases/pixman-0.46.4.tar.xz \
    a098c33924754ad43f981b740f6d576c70f9ed1006e12221b1845431ebce1239
fetch https://gitlab.freedesktop.org/api/v4/projects/890/packages/generic/fontconfig/2.17.1/fontconfig-2.17.1.tar.xz \
    9f5cae93f4fffc1fbc05ae99cdfc708cd60dfd6612ffc0512827025c026fa541
fetch https://github.com/harfbuzz/harfbuzz/releases/download/12.3.2/harfbuzz-12.3.2.tar.xz \
    6f6db164359a2da5a84ef826615b448b33e6306067ad829d85d5b0bf936f1bb8
fetch https://cairographics.org/releases/cairo-1.18.6.tar.xz \
    1c767308174337a74694da0f3ec069c271452163a1ef4540964c50c301f157d4
fetch https://github.com/openssl/openssl/releases/download/openssl-3.5.10/openssl-3.5.10.tar.gz \
    809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03
fetch https://github.com/rockdaboot/libpsl/releases/download/0.23.3/libpsl-0.23.3.tar.gz \
    93941f85a1e7bd593fa94f299233cb5dfc91cd144fd9a78a6ceb75001c5b03be
# brotli for curl's br and for WOFF2, which is brotli inside. Neither project puts a tarball of its
# own on a release, so these are GitHub's archives of the tags.
fetch https://github.com/google/brotli/archive/refs/tags/v1.2.1.tar.gz \
    98d35d11a78dc453aebb7d10c3748f3f73ff78c8267c0dc697b8631f67bf7e8f brotli-1.2.1.tar.gz
fetch https://github.com/google/woff2/archive/refs/tags/v1.0.3.tar.gz \
    d57762026a77a83f85f6fac7b73fbf431e3258305cdfd8497447bad5b36f36c3 woff2-1.0.3.tar.gz
fetch https://github.com/nghttp2/nghttp2/releases/download/v1.72.0/nghttp2-1.72.0.tar.xz \
    19c0d906518f5bdd83d15a682380c5feada51af719ba80060d0d8b770ee7ef6e
fetch https://github.com/curl/curl/releases/download/curl-8_24_0/curl-8.24.0.tar.xz \
    fc2186817a3966cc99567da5d7284bcd5ed0538d654a634f666ebeeeebe4b174
# The release FFmpeg signs with key FCF986EA15E6E293A5644F10B4322F04D67658D8.
fetch https://ffmpeg.org/releases/ffmpeg-9.0.3.tar.xz \
    ca9648b3add91f598ae8fecdddc18d8e58adc210efff22fd14a3ed39664aa7da

echo "webkitty $webkitty_commit with the port, ICU 70.1 and the deps tarballs, in $src"
