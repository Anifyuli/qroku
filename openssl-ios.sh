#!/bin/bash
# Builds OpenSSL's libcrypto for iOS, which Qroku needs to encrypt. On a Mac with Xcode:
#   ./openssl-ios.sh iphoneos        for devices (arm64)
#   ./openssl-ios.sh iphonesimulator for the simulator (x86_64, like Qt's own libraries)
# It goes to build/openssl/<sdk>, where CMakeLists.txt looks for it.
# VERSION and SHA256: as in openssl-android.sh.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
eval "$(grep -E '^(VERSION|SHA256)=' "$here/openssl-android.sh")"
case ${1:-} in iphoneos) target=ios64-xcrun ;; iphonesimulator) target=iossimulator-x86_64-xcrun ;; *) echo "usage: $0 iphoneos|iphonesimulator" >&2; exit 1 ;; esac
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
curl -fsSL -o "$work/openssl.tar.gz" "https://github.com/openssl/openssl/releases/download/openssl-$VERSION/openssl-$VERSION.tar.gz"
echo "$SHA256  $work/openssl.tar.gz" | shasum -a 256 -c -
mkdir "$work/src"; tar xf "$work/openssl.tar.gz" -C "$work/src" --strip-components=1
cd "$work/src"
./Configure "$target" no-shared no-tests no-apps no-docs no-engine no-module -mios-version-min=18.0 >configure.log
make -s -j"$(sysctl -n hw.ncpu)" build_generated libcrypto.a >make.log 2>&1 || { tail -30 make.log >&2; exit 1; }
out="$here/build/openssl/$1"; mkdir -p "$out"
cp libcrypto.a "$out/"; cp -R include "$out/"
echo "$out"
