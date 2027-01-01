#!/bin/bash
# Builds OpenSSL's libcrypto for macOS, for Intel and Apple processors in one file. On a Mac with Xcode:
#   ./openssl-macos.sh     then configure with -DOPENSSL_ROOT_DIR=$PWD/build/openssl/macos
# VERSION and SHA256: as in openssl-android.sh.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
eval "$(grep -E '^(VERSION|SHA256)=' "$here/openssl-android.sh")"
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
curl -fsSL -o "$work/openssl.tar.gz" "https://github.com/openssl/openssl/releases/download/openssl-$VERSION/openssl-$VERSION.tar.gz"
echo "$SHA256  $work/openssl.tar.gz" | shasum -a 256 -c -
for arch in arm64 x86_64; do
    mkdir "$work/$arch"; tar xf "$work/openssl.tar.gz" -C "$work/$arch" --strip-components=1
    (
        cd "$work/$arch"
        ./Configure "darwin64-$arch-cc" no-shared no-tests no-apps no-docs no-engine no-module -mmacosx-version-min=13.0 >configure.log
        make -s -j"$(sysctl -n hw.ncpu)" build_generated libcrypto.a >make.log 2>&1 || { tail -30 make.log >&2; exit 1; }
    )
done
out="$here/build/openssl/macos"; mkdir -p "$out/lib"
lipo -create "$work"/{arm64,x86_64}/libcrypto.a -output "$out/lib/libcrypto.a"
cp -R "$work/arm64/include" "$out/"
echo "$out"
