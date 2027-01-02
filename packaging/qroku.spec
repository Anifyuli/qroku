Name:           qroku
Version:        0.5.1
Release:        1%{?snap}%{?dist}
Summary:        Markdown notes, to-dos and whiteboards
# Code GPL-3.0-or-later; bundled Material icons Apache-2.0; Fluent Emoji, beautiful-mermaid and the GitHub mark MIT; elkjs GPL-3.0-or-later; Roboto OFL-1.1
License:        GPL-3.0-or-later AND Apache-2.0 AND MIT AND OFL-1.1
URL:            https://github.com/Anifyuli/qroku
Source0:        %{url}/archive/v%{version}/%{name}-%{version}.tar.gz

BuildRequires:  cmake >= 3.21
BuildRequires:  gcc-c++
BuildRequires:  cmake(Qt6Quick) >= 6.9
BuildRequires:  cmake(Qt6QuickControls2)
BuildRequires:  cmake(Qt6Network)
BuildRequires:  cmake(Qt6Sql)
BuildRequires:  cmake(Qt6Svg)
BuildRequires:  cmake(Qt6Widgets)
BuildRequires:  cmake(Qt6DBus)
BuildRequires:  cmake(Qt6LinguistTools)
BuildRequires:  pkgconfig(libcrypto) >= 3
BuildRequires:  desktop-file-utils
BuildRequires:  hicolor-icon-theme
%if 0%{?suse_version}
# for the tests
BuildRequires:  qt6-sql-sqlite
BuildRequires:  qt6-network-tls
%endif

%if 0%{?suse_version}
Requires:       qt6-declarative-imports
Requires:       qt6-sql-sqlite
Requires:       qt6-network-tls
Requires:       libQt6Svg6
%else
Requires:       qt6-qtdeclarative
Requires:       qt6-qtsvg
Requires:       hicolor-icon-theme
%endif
# Spell checking: loaded while running, if it is there
Recommends:     hunspell
# The same for text in pictures, which is off until switched on
Suggests:       tesseract

%description
Qroku Calmnote keeps your notes in notebooks on your own device: Markdown or
rich text, to-dos, photos and whiteboards. It is inspired by Joplin and can
share its notes with it, over OneDrive, Nextcloud, WebDAV, S3, Joplin Server
or a folder, end-to-end encrypted if you like.

%prep
%autosetup -n %{name}-%{version}

%build
%cmake -DCMAKE_BUILD_TYPE=Release -DCMAKE_SKIP_INSTALL_RPATH=ON
%cmake_build

%install
%cmake_install

%check
desktop-file-validate %{buildroot}%{_datadir}/applications/qroku.desktop
%ctest

%files
%license LICENSE data/icons/LICENSE.md data/fonts/OFL.txt
%doc README.md CHANGELOG.md
%{_bindir}/qroku
%{_datadir}/applications/qroku.desktop
%{_datadir}/metainfo/io.github.anifyuli.qroku.metainfo.xml
%{_datadir}/icons/hicolor/scalable/apps/qroku.svg
%{_datadir}/icons/hicolor/symbolic/apps/qroku-symbolic.svg

%changelog
* Sat Jan 02 2027 Anifyuli - 0.5.1-1
- When Qroku is updated while it runs, in the tray too, a notification offers to restart it
- In a wide window the formatting bar shows all of its buttons and no longer scrolls
- Preview: bold text that ends in a bracket or colon at the end of a line shows without its asterisks
- Notebooks, tags and notes in the lists no longer touch each other

* Sat Jan 02 2027 Anifyuli - 0.5.0-1
- Line numbers beside Markdown, if switched on
- Vi keys for Markdown on the desktop, if switched on: registers, marks, macros, replacing and more
- F1 shows all keyboard shortcuts
- On a phone the formatting bar pulls up to show all of its buttons

* Sat Jan 02 2027 Anifyuli - 0.4.0-1
- Synchronising with Dropbox, in the folder that Joplin uses too
- Spell checking while you write, in several languages at once
- Mermaid diagrams in the preview, PDF and HTML
- The search finds text in pictures, if switched on

* Sat Jan 02 2027 Anifyuli - 0.3.0-1
- Web clipper: save web pages with Joplin's browser extension
- AI apps can use the notes over MCP; can be switched off
- Tables with headings, lists or code in imported pages stay whole

* Fri Jan 01 2027 Anifyuli - 0.2.1-1
- Several notes at once: move, tag, export or delete them
- 532 3D icons, sorted by subject
- The tray icon follows the panel's colours on KDE

* Fri Jan 01 2027 Anifyuli - 0.2.0-1
- Alarms for to-dos

* Fri Jan 01 2027 Anifyuli - 0.1.2-1
- No change for Linux: a release for Windows and macOS

* Fri Jan 01 2027 Anifyuli - 0.1.1-1
- Packages for Fedora, openSUSE, Debian, Ubuntu and Arch Linux
