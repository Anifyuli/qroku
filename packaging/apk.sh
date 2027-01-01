#!/bin/bash
# Builds the APK for phones (arm64) and signs it with the release key.
#   packaging/apk.sh        needs ANDROID_HOME, Qt for Android in ~/Qt and ./openssl-android.sh arm64-v8a
# The key is no part of the repository: QROKU_SIGNING names its folder, with qroku-release.p12 and password.
# Every release has to be signed with that same key, or Android refuses to install it as an update.
set -euo pipefail
cd "$(dirname "$0")/.."
: "${ANDROID_HOME:?set it to the SDK\'s folder}"
key=${QROKU_SIGNING:-$HOME/.local/share/qroku-signing}
qt=${QT_ANDROID:-$HOME/Qt/6.12.1/android_arm64_v8a}
tools=$(ls -d "$ANDROID_HOME"/build-tools/* | grep -v rc | sort -V | tail -1)
version=$(sed -n 's/^project(.* VERSION \([0-9.]*\) .*/\1/p' CMakeLists.txt)
out=out/Qroku_Calmnote-$version-arm64.apk
"$qt/bin/qt-cmake" -S . -B build/android-arm64 -GNinja -DCMAKE_BUILD_TYPE=Release -DQT_HOST_PATH="${QT_HOST_PATH:-/usr}" \
    -DANDROID_SDK_ROOT="$ANDROID_HOME" -DANDROID_NDK_ROOT="${ANDROID_NDK_ROOT:-$ANDROID_HOME/ndk/30.0.16248370}"
cmake --build build/android-arm64 --target apk
mkdir -p out
"$tools/zipalign" -f -P 16 4 build/android-arm64/android-build/build/outputs/apk/release/android-build-release-unsigned.apk "$out"
"$tools/apksigner" sign --ks "$key/qroku-release.p12" --ks-pass "file:$key/password" "$out"
"$tools/apksigner" verify --print-certs "$out"
"$tools/aapt2" dump badging "$out" | sed -n 1,3p
ls -l "$out"
