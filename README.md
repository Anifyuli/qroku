<div align="center">
<img src="data/qroku.svg" alt="Qroku Calmnote logo" width="128">

# Qroku Calmnote

Markdown notes and to-dos for Linux and Android, in the spirit of Joplin,
built with Qt Quick and Material 3.
</div>

Early days: see [TODO.md](TODO.md) for what works and what comes next. Not affiliated with Joplin.

## Build

Desktop (Qt 6.9 or newer):

```sh
cmake -S . -B build -GNinja && ninja -C build && ctest --test-dir build
./build/qroku
```

Android (Qt for Android in the same version as the desktop Qt, NDK 30, JDK 21):

```sh
uvx --from aqtinstall aqt install-qt all_os android 6.12.1 android_arm64_v8a -O ~/Qt
~/Qt/6.12.1/android_arm64_v8a/bin/qt-cmake -S . -B build/android-arm64 -GNinja -DCMAKE_BUILD_TYPE=Release \
    -DQT_HOST_PATH=/usr -DANDROID_SDK_ROOT=$ANDROID_HOME -DANDROID_NDK_ROOT=$ANDROID_HOME/ndk/30.0.16248370
cmake --build build/android-arm64 --target apk
```

Notes live in `~/.local/share/Qroku/Calmnote/qroku.sqlite`; on Android in the app's private storage.

## License

GPL-3.0-or-later. Icons: Apache-2.0 ([details](data/icons/LICENSE.md)). Roboto: [OFL](data/fonts/OFL.txt).
