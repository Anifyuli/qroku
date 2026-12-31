#!/bin/bash
# Builds OpenSSL for the Android APK, which needs it to synchronise and to encrypt: Android has no OpenSSL for apps.
#   ./openssl-android.sh arm64-v8a [x86_64 …]     needs ANDROID_NDK_ROOT, perl, make and curl
# The libraries go to build/openssl/<ABI>, where CMakeLists.txt looks for them.
# Raise VERSION with every OpenSSL 3.5.x release (long-term support until April 2030), with its SHA256.
set -euo pipefail
VERSION=3.5.10
SHA256=809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03
OUT="$(cd "$(dirname "$0")" && pwd)/build/openssl"
: "${ANDROID_NDK_ROOT:?set it to the NDK\'s folder}"
[ $# -gt 0 ] || { echo "usage: $0 arm64-v8a|x86_64 …" >&2; exit 1; }
export ANDROID_NDK_ROOT PATH="$(echo "$ANDROID_NDK_ROOT"/toolchains/llvm/prebuilt/*/bin):$PATH"

work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
source=${OPENSSL_TARBALL:-$work/openssl.tar.gz}
[ -f "$source" ] || curl -fsSL -o "$source" "https://github.com/openssl/openssl/releases/download/openssl-$VERSION/openssl-$VERSION.tar.gz"
echo "$SHA256  $source" | sha256sum -c --quiet

for abi in "$@"; do
    case $abi in arm64-v8a) arch=arm64 ;; x86_64) arch=x86_64 ;; *) echo "unknown ABI $abi" >&2; exit 1 ;; esac
    mkdir -p "$work/$abi" "$OUT/$abi"
    tar xf "$source" -C "$work/$abi" --strip-components=1
    (
        cd "$work/$abi"
        # Qt looks for libssl_3.so and libcrypto_3.so.
        sed -i 's/^    "android" => {/&\n        shlib_variant => "_3",/' Configurations/15-android.conf
        grep -q 'shlib_variant => "_3"' Configurations/15-android.conf
        # 16384: Android's larger memory pages. 28: the oldest Android that Qt supports.
        ./Configure "android-$arch" shared no-tests no-apps no-docs -U__ANDROID_API__ -D__ANDROID_API__=28 -Wl,-z,max-page-size=16384 >configure.log
        make -s -j"${JOBS:-$(nproc)}" SHLIB_VERSION_NUMBER= build_libs >make.log 2>&1 || { tail -30 make.log >&2; exit 1; }
        llvm-strip --strip-all libcrypto_3.so libssl_3.so
        cp libcrypto_3.so libssl_3.so "$OUT/$abi/"
        cp -r include "$OUT/$abi/"
    )
    echo "$OUT/$abi"
done
