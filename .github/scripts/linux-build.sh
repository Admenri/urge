#!/usr/bin/env bash
# Run inside the manylinux container from the checked-out repository root.
set -euo pipefail

test "$(uname -m)" = x86_64
test "$(getconf GNU_LIBC_VERSION)" = 'glibc 2.28'
export CC=gcc CXX=g++ PATH="/opt/python/cp312-cp312/bin:$PATH"
gcc --version
cmake --version
# The bind mount belongs to the runner. Allow WriteBuildInfo to read HEAD.
git config --global --add safe.directory "$PWD"

echo "::group::Install build dependencies"
dnf install -y nasm pkgconf-pkg-config perl-core \
  zlib-devel alsa-lib-devel pulseaudio-libs-devel libX11-devel \
  libXcursor-devel libXext-devel libXi-devel libXrandr-devel \
  libXScrnSaver-devel libXtst-devel wayland-devel libxkbcommon-devel \
  libdrm-devel mesa-libgbm-devel mesa-libEGL-devel mesa-libGL
python -m pip install --disable-pip-version-check ninja
echo "::endgroup::"

echo "::group::Build static image libraries and OpenSSL"
work=$(mktemp -d)
prefix="$work/prefix"
bash .github/scripts/linux-image-deps.sh "$PWD" "$work/images" "$prefix"
python .github/scripts/linux-openssl-deps.py "$PWD" "$work/openssl" "$prefix"
export CMAKE_PREFIX_PATH="$prefix"
export PKG_CONFIG_PATH="$prefix/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
echo "::endgroup::"

echo "::group::Configure Linux"
cmake --preset linux-amd64 -DSDLIMAGE_DEPS_SHARED=OFF \
  -DSDLIMAGE_PNG_SHARED=OFF -DSDLIMAGE_TIF_SHARED=OFF \
  -DSDLIMAGE_AVIF_SHARED=OFF -DSDLIMAGE_STRICT=ON \
  -DOPENSSL_USE_STATIC_LIBS=ON \
  -DOPENSSL_INCLUDE_DIR="$prefix/include" \
  -DOPENSSL_SSL_LIBRARY="$prefix/lib/libssl.a" \
  -DOPENSSL_CRYPTO_LIBRARY="$prefix/lib/libcrypto.a" \
  -DZLIB_INCLUDE_DIR="$prefix/include" \
  -DZLIB_LIBRARY_RELEASE="$prefix/lib/libz.a" \
  -DTIFF_DIR="$prefix/lib/cmake/tiff" \
  -DCURL_DISABLE_OPENSSL_AUTO_LOAD_CONFIG=ON \
  -DCURL_CA_BUNDLE=none -DCURL_CA_PATH=none -DCURL_CA_FALLBACK=ON \
  -DURGE_CI_STATIC_DEPS_PREFIX="$prefix" \
  -DCMAKE_PROJECT_TOP_LEVEL_INCLUDES="$PWD/.github/scripts/linux-static-link.cmake"
echo "::endgroup::"

cmake --build --preset linux-amd64

native=build/linux-amd64
package=dist/urge-linux-amd64
mkdir -p "$package/licenses"
install -m 755 "$native/app/Game" "$package/Game"
# Strip the distribution copy only; preserve build-tree debug info.
strip --strip-unneeded "$package/Game"
cp LICENSE.txt "$package/"
cp app/platform/linux/README.md "$package/README.md"
cp "$native/app/audio-codec-licenses.txt" "$package/licenses/"
cp "$native/app/ruby-encoding-licenses.txt" "$package/licenses/"
cp -R "$native/app/dawn-licenses" "$package/licenses/"
for item in \
  'third_party/SDL/LICENSE.txt:sdl.txt' \
  'third_party/SDL_image/LICENSE.txt:sdl-image.txt' \
  'third_party/SDL/src/video/yuv2rgb/LICENSE:sdl-yuv.txt' \
  'third_party/miniaudio/LICENSE:miniaudio.txt' \
  'third_party/SDL_image/external/libwebp/COPYING:webp.txt' \
  'third_party/SDL_ttf/external/freetype/LICENSE.TXT:freetype-license.txt' \
  'third_party/SDL_ttf/external/freetype/docs/FTL.TXT:freetype.txt' \
  'third_party/SDL_ttf/external/freetype/docs/GPLv2.TXT:freetype-gpl.txt' \
  'third_party/physfs/LICENSE.txt:physfs.txt' \
  'third_party/ruby/COPYING:ruby.txt' \
  'third_party/ruby/BSDL:ruby-bsd.txt' \
  'third_party/imgui/LICENSE.txt:imgui.txt' \
  'third_party/glm/copying.txt:glm.txt' \
  'third_party/zlib/LICENSE:zlib.txt' \
  'third_party/curl/COPYING:curl.txt' \
  'third_party/dav1d/COPYING:dav1d.txt' \
  'third_party/webm/LICENSE.TXT:webm.txt' \
  'third_party/monocypher/monocypher.h:monocypher.txt'; do
  cp "${item%%:*}" "$package/licenses/${item#*:}"
done
cp "$prefix/licenses/"* "$package/licenses/"
gcc_doc=/usr/share/licenses/gcc
cp "$gcc_doc/COPYING3" "$package/licenses/gcc-gpl.txt"
cp "$gcc_doc/COPYING.RUNTIME" "$package/licenses/gcc-runtime-exception.txt"
tar -czf dist/urge-linux-amd64.tar.gz -C dist urge-linux-amd64

file "$package/Game"
# Inspect the artifact as well as the build host: no newer glibc
# symbol may enter through a compiler or a prebuilt dependency.
readelf --version-info "$package/Game" \
  | grep -oE 'GLIBC_[0-9]+(\.[0-9]+)+' | sort -Vu \
  | tee build/linux-glibc-versions.txt
newest="$(sed 's/^GLIBC_//' build/linux-glibc-versions.txt | sort -V | tail -n1)"
test -n "$newest"
test "$(printf '%s\n' "$newest" 2.28 | sort -V | tail -n1)" = 2.28
# Checking only in the builder can hide accidentally shared dependencies.
# Only glibc's DSOs and Ruby's system crypt implementation are permitted.
readelf -d "$package/Game" | sed -n 's/.*Shared library: \[\(.*\)\].*/\1/p' \
  | tee build/linux-needed-libraries.txt
while read -r library; do
  case "$library" in
    libc.so.6|libm.so.6|libpthread.so.0|libdl.so.2|librt.so.1|libutil.so.1|libcrypt.so.1|ld-linux-x86-64.so.2) ;;
    *) echo "Unexpected shared dependency: $library" >&2; exit 1 ;;
  esac
done < build/linux-needed-libraries.txt
ldd "$package/Game" | tee build/linux-runtime-libraries.txt
if grep -q 'not found' build/linux-runtime-libraries.txt; then exit 1; fi
