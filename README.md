<div align="center">

<img src="data/qroku.svg" alt="Qroku Calmnote logo" width="128">

# Qroku Calmnote

*Thy thoughts, most finely penned*

Markdown notes, to-dos and whiteboards for desktop and mobile,
that can share their notes with Joplin.

**Qroku** is said *kiroku* (**きろく**), like the Japanese word 記録: a record, something written down.

[![Latest release](https://img.shields.io/github/v/release/Anifyuli/qroku?color=00696d)](https://github.com/Anifyuli/qroku/releases/latest)
[![License: GPL-3.0-or-later](https://img.shields.io/badge/license-GPL--3.0--or--later-00696d)](LICENSE)
![Runs on Linux, Android, Windows and macOS](https://img.shields.io/badge/runs_on-Linux_·_Android_·_Windows_·_macOS-00696d)

**[Install](#-install)** · **[Features](#-features)** · **[What works where](#%EF%B8%8F-what-works-where)** · **[Synchronisation](#-synchronisation)** · **[Moving from Joplin](#-moving-from-joplin)** · **[Build](#-build)**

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
- 📊 **Mermaid diagrams**: flowcharts, sequences, states, classes, entities and charts, in your theme's colours. New
- 🧰 **A full toolbar**, so nobody has to know Markdown
- 🔢 **Lists as in a word processor**: Enter goes on, Tab nests (1, a, i), and numbering can start anew
- 📷 **Photos** from a file, the clipboard, by dropping them, or with the phone's camera
- 🎨 **Whiteboards** inside a note: pen, highlighter, shapes, text and sticky notes on endless paper. You can switch them off

**Keep order**

- 📚 Notebooks in notebooks, to-dos, a trash, and search with `"phrases"` and `-exclusions`
- ☑️ **Several notes at once**: move, tag, export or delete them together
- ✂️ **Web clipper**: save web pages from Firefox or Chrome with Joplin's browser extension, which talks to Qroku just as well
- 🤖 **For AI apps, if you like**: Claude, Cursor, VS Code and others can [use your notes over MCP](#-ai-apps)
- 📥 **Share to Qroku** on Android: text, links, pictures and files from other apps become notes
- ⏰ **Alarms for to-dos**, shared with Joplin. On a computer they need Qroku open or in the tray; Android shows them by itself
- 🚀 **A look for every note**: card colour, background, paper pattern and a 3D icon, from over 500 sorted by subject. Notebooks have icons too
- 📝 **Spell checking** in several languages at once, with [your system's dictionaries](#dictionaries-for-the-spell-checker). New
- 🌏 **Speaks your language**: English, Indonesian, Japanese, Simplified and Traditional Chinese (incl. Taiwan)
- 🌗 Light, dark or your desktop's own colours, with any accent colour

**Yours to keep**

- 🕰️ **History like `git diff`**: see what changed in a note, word by word, and bring an older version back
- 🔗 **Links between notes**, both ways, attachments of any kind, tags, and Ctrl+P to go anywhere
- ⌨️ **For those at home in code editors**: line numbers and Vi keys for Markdown, with registers, marks and macros, on the desktop. Both off until you switch them on. **F1** lists all keyboard shortcuts. New
- 🔎 **Joplin's search filters**: `tag:`, `notebook:`, `type:todo`, `created:day-7`, `-not`…
- 🖼️ **Finds text in pictures**: photos, screenshots and whiteboards, [read on your device](#text-in-pictures). Off until you switch it on. New
- 💾 **Offline first**: all notes are on your device, no account needed
- 🔄 **Synchronises** with [the same places as Joplin](#-synchronisation), at the same time as Joplin, with its progress in the sidebar
- 🔐 **End-to-end encryption**, the same as Joplin's: with your master password both read each other's notes, and the target cannot
- 📤 **Export** everything as PDF, HTML, Markdown, JEX or RAW, or a single note as PDF, HTML or Markdown
- 📥 **Import** from Joplin, Evernote, Obsidian, Markdown, HTML and plain text

## 🖥️ What works where

It is one program everywhere. Some things need help from the system, and that differs:

| | 🐧 Linux | 🪟 Windows | 💻 macOS | 🤖 Android |
| --- | :---: | :---: | :---: | :---: |
| Notes, whiteboards, history, search, export | ✅ | ✅ | ✅ | ✅ |
| Synchronisation and encryption | ✅ | ✅ | ✅ | ✅ |
| …with a folder on the device | ✅ | ✅ | ✅ | ❌ |
| …while the window is closed | in the tray | in the tray | in the menu bar | ✅ |
| Alarms for to-dos | open or in the tray | open or in the tray | open or in the menu bar | ✅ |
| Spell checking | Hunspell | Windows' own | macOS' own | your keyboard's |
| Text in pictures | Tesseract | Windows' own | macOS' own | ❌ |
| Web clipper, AI apps | ✅ | ✅ | ✅ | ❌ |
| Camera, sharing from other apps | ❌ | ❌ | ❌ | ✅ |
| **How far it has been tried** | by hand and by tests | tests only | tests only | on an emulator |

If you use it on Windows, a Mac or a phone, [tell us how it goes](https://github.com/Anifyuli/qroku/issues): that helps most.
For the iPhone see [its status](#iphone-and-ipad).

## 🔄 Synchronisation

Choose one under **Settings → Synchronisation**. All of them keep the notes as Joplin does, so Qroku and Joplin can share one:

| Target | You need | Tried with |
| --- | --- | --- |
| **OneDrive** | a Microsoft account | the real OneDrive, a personal account |
| **Dropbox** (new) | a Dropbox account | the real Dropbox |
| **Nextcloud** | its address and an app password | Nextcloud 35, in turns with Joplin |
| **WebDAV** | address, name and password | Apache, wsgidav |
| **S3** | bucket and keys | SeaweedFS, in turns with Joplin; Versity. Not yet Amazon |
| **Joplin Server** | its address and an account | Joplin Server 3.8, in turns with Joplin |
| **Joplin Cloud** | an account | not yet with a real account |
| **Folder**, also one that Syncthing or the like carries on | nothing | in turns with Joplin |

> [!WARNING]
> Qroku is young. Keep a JEX export of your notes before you let it synchronise with them.

## 🚚 Moving from Joplin

- **Once:** in Joplin, export everything as JEX. In Qroku, open **Settings → Import and export → File…**
- **Both side by side (desktop):** in Joplin, synchronise with **File system** and a folder. In Qroku, choose the same folder in
  **Settings → Synchronisation**. If a note was changed in both, no text is lost: the other version goes to a "Conflicts" notebook

Whiteboards and photos show up in Joplin as pictures, and so do notebook icons. The look of a note is kept there, but Joplin does not show it.

## 🚧 Not there yet

- Properly set formulas (shown as one line of text), and some kinds of Mermaid diagram: pie, gantt, mindmap (shown as their source)
- An iOS version ([status](#iphone-and-ipad))

The whole plan is in [TODO.md](TODO.md).

## 📦 Install

Find your system, then follow its steps below.

| Your system | Versions | Processor | Get it from | Updates by itself |
| --- | --- | --- | --- | :---: |
| 🎩 [Fedora](#fedora) | 43 and newer | x86-64, ARM64 | Copr | ✅ |
| 🦎 [openSUSE](#opensuse) | Tumbleweed, Slowroll | x86-64 | OBS | ✅ |
| 🍥 [Debian, Ubuntu](#debian-and-ubuntu) | testing and unstable, 26.04 and newer | x86-64 | OBS | ✅ |
| 🏔️ [Arch Linux](#arch-linux) | current | x86-64 | Releases | ❌ |
| 🧩 [Flatpak](#flatpak) | any distro | x86-64 | FlatPark | ✅ |
| 📦 [AppImage](#appimage) | most distros since 2022 | x86-64 | Releases | ❌ |
| 🤖 [Android](#android) | 9 and newer | ARM64 | Releases | ❌ |
| 🪟 [Windows](#windows) | 10 (1809 and newer), 11 | x86-64 | Releases | ❌ |
| 💻 [macOS](#macos) | 13 and newer | Intel, Apple | Releases | ❌ |
| 🍎 [iPhone and iPad](#iphone-and-ipad) | | | not yet | |

**Releases** is [the page with the latest files](https://github.com/Anifyuli/qroku/releases/latest). Where Qroku does not update by itself,
install the new file over the old version. Your notes stay, also when you remove Qroku, except on Android: there they go with the app.

### Fedora

```console
$ sudo dnf copr enable anifyuliansyah/qroku
$ sudo dnf install qroku
```

To remove it: `sudo dnf remove qroku`

### openSUSE

On **Slowroll**, put `openSUSE_Slowroll` in place of `openSUSE_Tumbleweed`.

```console
$ sudo zypper addrepo https://download.opensuse.org/repositories/home:shukaku/openSUSE_Tumbleweed/home:shukaku.repo
$ sudo zypper refresh
$ sudo zypper install qroku
```

`zypper refresh` asks once whether to trust the repository's key: answer `a` (always).
To remove it: `sudo zypper remove qroku`

### Debian and Ubuntu

Put your system in the first line: `xUbuntu_26.04`, `xUbuntu_26.10`, `Debian_Testing` or `Debian_Unstable`.

```console
$ REPO=xUbuntu_26.04
$ sudo mkdir -p /etc/apt/keyrings
$ curl -fsSL "https://download.opensuse.org/repositories/home:/shukaku/$REPO/Release.key" | sudo gpg --dearmor -o /etc/apt/keyrings/home_shukaku.gpg
$ echo "deb [signed-by=/etc/apt/keyrings/home_shukaku.gpg] https://download.opensuse.org/repositories/home:/shukaku/$REPO/ /" | sudo tee /etc/apt/sources.list.d/home_shukaku.list
$ sudo apt update
$ sudo apt install qroku
```

To remove it: `sudo apt remove qroku`

> [!TIP]
> Debian 13 and Ubuntu 24.04 have a Qt that is too old for these packages (Qroku needs 6.9). Use the [AppImage](#appimage) or the [Flatpak](#flatpak) there.

### Arch Linux

Qroku isn't on the AUR. Download the `.pkg.tar.zst` from [Releases](https://github.com/Anifyuli/qroku/releases/latest), then:

```console
$ sudo pacman -U ./qroku-*-x86_64.pkg.tar.zst
```

Or put the `PKGBUILD` from the same page in an empty folder and run `makepkg -si` there (not as root).
To remove it: `sudo pacman -R qroku`

### Flatpak

From [FlatPark](https://flatpark.org), a Flatpak repository that repackages the AppImage:

```console
$ flatpak remote-add --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
$ flatpak remote-add --if-not-exists flatpark https://dl.flatpark.org/flatpark.flatpakrepo
$ flatpak install flatpark io.github.anifyuli.qroku
```

It keeps its notes in its own folder, `~/.var/app/io.github.anifyuli.qroku`: notes of a Qroku you installed another way do not show up by themselves.
To remove it: `flatpak uninstall io.github.anifyuli.qroku`

### AppImage

One file, for Debian 12, Ubuntu 22.04 and most distros from 2022 on. It needs no root and no installation.
Download it from [Releases](https://github.com/Anifyuli/qroku/releases/latest), then:

```console
$ chmod +x Qroku_Calmnote-*-x86_64.AppImage
$ ./Qroku_Calmnote-*-x86_64.AppImage
```

[AppImageUpdate](https://github.com/AppImageCommunity/AppImageUpdate) can update it, and fetches only what changed. To remove it, delete the file.

### Dictionaries for the spell checker

On Linux they are packages of your distro, one for each language. For English:

| Distro | Command |
| --- | --- |
| Fedora | `sudo dnf install hunspell-en-US` |
| Debian, Ubuntu | `sudo apt install hunspell-en-us` |
| Arch Linux | `sudo pacman -S hunspell hunspell-en_us` |

Then start Qroku anew and choose your languages under **Settings → Editor → Check the spelling**. Windows and macOS bring theirs along:
more languages are in the system's own settings.

### Text in pictures

Windows and macOS read them with what they have. In Windows, a language needs its text recognition installed, under **Time & language → Language & region**. On Linux, Tesseract does it. It too needs a package for each language, here for English:

| Distro | Command |
| --- | --- |
| Fedora | `sudo dnf install tesseract-langpack-eng` |
| Debian, Ubuntu | `sudo apt install tesseract-ocr-eng libtesseract5` |
| Arch Linux | `sudo pacman -S tesseract tesseract-data-eng` |

Then start Qroku anew and switch on **Settings → Pictures → Find text in pictures**.

### Android

Download the `.apk` from [Releases](https://github.com/Anifyuli/qroku/releases/latest) on a phone with Android 9 or newer and open it.
Android asks once whether your browser may install apps. A new version installs over the old one and keeps your notes.

Every APK is signed with the same certificate. Its SHA-256 is
`f77193154c8e0a1e7fc7cad758c51155004f05c9173bc936f14c5082a68a4fee`; `apksigner verify --print-certs` shows it.

### Windows

Download `Qroku_Calmnote-…-x64-setup.exe` from [Releases](https://github.com/Anifyuli/qroku/releases/latest) and open it. It installs for you alone and needs no administrator.
The installer is not signed, as a certificate costs money, so Windows warns about an unknown publisher: choose **More info**, then **Run anyway**.
Your notes are in `%LOCALAPPDATA%\Qroku\Calmnote`, and stay there when you uninstall Qroku.

### macOS

Download `Qroku_Calmnote-…-macos.dmg` from [Releases](https://github.com/Anifyuli/qroku/releases/latest), open it and drag Qroku into Applications. It runs on Intel and Apple processors.
Apple has not checked the app, as that takes a paid account, so macOS refuses it the first time. Then go to **System Settings → Privacy & Security** and choose **Open Anyway**.

> [!NOTE]
> The Windows and macOS versions pass the same tests as the others, but few people have used them yet.
> Keep a JEX export of your notes, and [tell us](https://github.com/Anifyuli/qroku/issues) what is wrong.

### iPhone and iPad

The iOS version is being prepared on the [`ios` branch](https://github.com/Anifyuli/qroku/tree/ios) and is **not part of a release yet**:

- **Not in the App Store, nor on TestFlight.** Both need a paid Apple Developer account, which the project does not have.
- What GitHub builds there is an **unsigned** `.ipa`. iOS refuses it as it is: it has to be signed with your own Apple ID first,
  for example with AltStore or Sideloadly. With a free Apple ID that lasts 7 days, then it has to be signed again.
- It has never run on a real iPhone. Signing in to OneDrive may fail there, as iOS can put Qroku to sleep while the browser is open.

## 🤖 AI apps

Qroku has no AI in it. It lets an AI app of your choice search and read your notes, through the
[Model Context Protocol](https://modelcontextprotocol.io). **Settings → AI apps** copies what the app needs. For Claude Code:

```console
$ claude mcp add --scope user qroku -- qroku --mcp
```

For others, in their MCP settings:

```json
{ "mcpServers": { "qroku": { "command": "qroku", "args": ["--mcp"] } } }
```

- **Only reading**, until you allow writing in the settings. Then it can add, change and trash notes, but delete nothing for good.
- What an AI app reads **goes to the company behind its AI**. Nothing is sent before you set up such an app.
- **Switched off, nothing of it is left**: no app gets in, and Qroku uses no more memory. It is a process of its own that the AI app starts, and never part of Qroku's window.

## 🔧 Build

**Desktop**, with Qt 6.9 or newer:

```console
$ cmake -S . -B build -GNinja && ninja -C build && ctest --test-dir build
$ ./build/qroku
```

On Linux, `tests/robot/run.sh` also clicks and types through the whole app, in a hidden desktop of its own ([what it needs](tests/robot/run.sh)).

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
3D emoji: Fluent Emoji by Microsoft, MIT ([details](data/emoji/LICENSE.md)).
Diagrams: beautiful-mermaid, MIT, and elkjs, used under the GPL-3.0-or-later ([details](data/mermaid/LICENSE.md)). Roboto: [OFL](data/fonts/OFL.txt).
