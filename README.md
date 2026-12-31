<div align="center">

<img src="data/qroku.svg" alt="Qroku Calmnote logo" width="128">

# Qroku Calmnote

*Thy thoughts, most finely penned*

Markdown notes, to-dos and whiteboards for desktop and mobile,
that can share their notes with Joplin.

**Qroku** is said *kiroku* (**きろく**), like the Japanese word 記録: a record, something written down.

[![License: GPL-3.0-or-later](https://img.shields.io/badge/license-GPL--3.0--or--later-blue)](LICENSE)

**[Install](#-install)** · **[Features](#-features)** · **[Moving from Joplin](#-moving-from-joplin)** · **[Not there yet](#-not-there-yet)** · **[Build](#-build)**

<p><img src="data/screenshots/notes.png" alt="Notebooks, notes with colours and icons, and a note beside its preview" width="720"></p>

| <img src="data/screenshots/whiteboard.png" alt="A whiteboard with shapes, arrows and sticky notes" width="360"><br>**Whiteboards** | <img src="data/screenshots/look.png" alt="Choosing a note's colours, paper and icon" width="360"><br>**A look for every note** |
| :---: | :---: |

<p><img src="data/screenshots/phone.png" alt="The list, a note and the notebooks in a narrow window, in the dark theme" width="620"><br><b>Fits a phone</b></p>

</div>

## 💙 Inspired by Joplin

Qroku is inspired through and through by [Joplin](https://joplinapp.org/), the open source note-taking app
by Laurent Cozic and its contributors. Its way of working, its data format and its synchronisation are the
model that Qroku follows, and we are grateful for them.

What Qroku wants to add is a character of its own: a native app built with **Qt Quick** in Material 3,
one program for the desktop and the phone, with whiteboards, 3D icons and colours that make each note
easy to recognise.

It is a separate project, written from scratch: it contains no Joplin code, and it is neither made nor
endorsed by the Joplin project. "Joplin" is a trademark of its owner.

## ✨ Features

**Write**

- ✍️ **Four ways to edit**: Markdown with highlighting, rich text, side by side, or only reading
- 🧾 **The whole Markdown text syntax**: tables, checklists, callouts, footnotes, highlights, fold-outs, tables of contents and more
- 🧰 **A full toolbar**, so nobody has to know Markdown
- 🔢 **Lists as in a word processor**: Enter goes on, Tab nests (1, a, i), and numbering can start anew
- 📷 **Photos** from a file, the clipboard, by dropping them, or with the phone's camera
- 🎨 **Whiteboards** inside a note: pen, highlighter, shapes, text and sticky notes on endless paper. You can switch them off

**Keep order**

- 📚 Notebooks in notebooks, to-dos, a trash, and search with `"phrases"` and `-exclusions`
- 🚀 **A look for every note**: card colour, background, paper pattern and a 3D icon. Notebooks have icons too
- 🌏 **Speaks your language**: English, Indonesian, Japanese, Simplified and Traditional Chinese (incl. Taiwan)
- 🌗 Light, dark or your desktop's own colours, with any accent colour

**Yours to keep**

- 🕰️ **History like `git diff`**: see what changed in a note, word by word, and bring an older version back
- 🔗 **Links between notes**, both ways, attachments of any kind, tags, and Ctrl+P to go anywhere
- 🔎 **Joplin's search filters**: `tag:`, `notebook:`, `type:todo`, `created:day-7`, `-not`…
- 💾 **Offline first**: all notes are on your device, no account needed
- 🔄 **Synchronises with OneDrive, Nextcloud, WebDAV, S3, Joplin Server, Joplin Cloud or a folder** that Joplin uses at the same time, with its progress in the sidebar. All but the folder are new: keep a backup
- 🔐 **End-to-end encryption**, the same as Joplin's: with your master password both read each other's notes, and the target cannot. New as well
- 📤 **Export** everything as PDF, HTML, Markdown, JEX or RAW, or a single note as PDF, HTML or Markdown
- 📥 **Import** from Joplin, Evernote, Obsidian, Markdown, HTML and plain text

## 🚚 Moving from Joplin

- **Once:** in Joplin, export everything as JEX. In Qroku, open **Settings → Import and export → File…**
- **Both side by side (desktop):** in Joplin, synchronise with **File system** and a folder. In Qroku, choose the same folder in
  **Settings → Synchronisation**. If a note was changed in both, no text is lost: the other version goes to a "Conflicts" notebook

> [!WARNING]
> Qroku is young. Keep a JEX export of your notes before you let it synchronise with them.

Whiteboards and photos show up in Joplin as pictures, and so do notebook icons. The look of a note is kept there, but Joplin does not show it.

## 🚧 Not there yet

- Synchronising with Dropbox
- Synchronising on Android while the app is not open
- Diagrams such as Mermaid (shown as their source) and properly set formulas (shown as one line of text)
- Packages for each distro, a signed APK, and an iOS version ([status](#-install))

The whole plan is in [TODO.md](TODO.md).

## 📦 Install

| Your device | Package | Status |
| --- | --- | --- |
| 🐧 **Linux** (x86_64) | AppImage on [Releases](https://github.com/Anifyuli/qroku/releases/latest) | ✅ Ready |
| 🤖 **Android** 9 and newer | none yet: [build the APK](#-build) yourself | 🛠️ Works; the APK follows once it has its permanent signing key |
| 🍎 **iPhone and iPad** | none yet | 🧪 In preparation, see [below](#iphone-and-ipad) |
| Windows, macOS | none | ❌ Not planned yet |

### Linux: AppImage

It runs on Debian 12, Ubuntu 22.04, Fedora and most distros from 2022 on, and needs no root.
Download it from [Releases](https://github.com/Anifyuli/qroku/releases/latest), then:

```console
$ chmod +x Qroku_Calmnote-*-x86_64.AppImage
$ ./Qroku_Calmnote-*-x86_64.AppImage
```

It does not update by itself. [AppImageUpdate](https://github.com/AppImageCommunity/AppImageUpdate) can do it, and fetches only what changed.

### iPhone and iPad

The iOS version is being prepared on the [`ios` branch](https://github.com/Anifyuli/qroku/tree/ios) and is **not part of a release yet**:

- **Not in the App Store, nor on TestFlight.** Both need a paid Apple Developer account, which the project does not have.
- What GitHub builds there is an **unsigned** `.ipa`. iOS refuses it as it is: it has to be signed with your own Apple ID first,
  for example with AltStore or Sideloadly. With a free Apple ID that lasts 7 days, then it has to be signed again.
- It has never run on a real iPhone. Signing in to OneDrive may fail there, as iOS can put Qroku to sleep while the browser is open.

## 🔧 Build

**Desktop**, with Qt 6.9 or newer:

```console
$ cmake -S . -B build -GNinja && ninja -C build && ctest --test-dir build
$ ./build/qroku
```

**Android**, with Qt for Android in the same version as the desktop Qt, NDK 30 and JDK 21:

```console
$ uvx --from aqtinstall aqt install-qt all_os android 6.12.1 android_arm64_v8a -O ~/Qt
$ ANDROID_NDK_ROOT=$ANDROID_HOME/ndk/30.0.16248370 ./openssl-android.sh arm64-v8a   # to synchronise and to encrypt
$ ~/Qt/6.12.1/android_arm64_v8a/bin/qt-cmake -S . -B build/android-arm64 -GNinja -DCMAKE_BUILD_TYPE=Release \
      -DQT_HOST_PATH=/usr -DANDROID_SDK_ROOT=$ANDROID_HOME -DANDROID_NDK_ROOT=$ANDROID_HOME/ndk/30.0.16248370
$ cmake --build build/android-arm64 --target apk
```

The APK is not signed yet: sign it before you install it.

Notes are kept in `~/.local/share/Qroku/Calmnote/`, on Android in the app's private storage.

## 📄 License

[GPL-3.0-or-later](LICENSE). Icons: Material Symbols, Apache-2.0 ([details](data/icons/LICENSE.md)).
3D emoji: Fluent Emoji by Microsoft, MIT ([details](data/emoji/LICENSE.md)). Roboto: [OFL](data/fonts/OFL.txt).
