# Changelog

## 0.5.1 · 2 January 2027

### New
- When Qroku is updated while it runs, in the tray too, a notification says so and restarts it on a click. Also in the tray's menu and the sidebar

### Fixed
- In a wide window the formatting bar shows all of its buttons, in a second row if need be, and no longer scrolls
- Preview: bold, italic and struck text that ends in a bracket, colon or full stop at the end of a line no longer shows its `**`
- Notebooks, tags and notes in the lists no longer touch each other when one is chosen and the next one is pointed at

## 0.5.0 · 2 January 2027

### New
- Line numbers beside Markdown, if you switch them on. Settings → Editor → Line numbers
- Vi keys for Markdown on the desktop, if you switch them on: modes, text objects, registers, marks, macros, `:%s/old/new/g` and more. Settings → Editor → Vi keys
- F1 shows all keyboard shortcuts
- In a narrow window, as on a phone, the formatting bar pulls up to show all of its buttons

## 0.4.0 · 2 January 2027

### New
- Synchronising with Dropbox, in the folder that Joplin uses too
- Mermaid diagrams in the preview and in PDF and HTML: flowcharts, sequences, states, classes, entities, and bar and line charts
- The search finds text in pictures, if you switch it on (Linux with Tesseract, Windows and macOS with their own reader). Joplin and Qroku share what they have read
- Spell checking while you write, in several languages at once, with suggestions and your own words on a right click

## 0.3.0 · 2 January 2027

### New
- AI apps such as Claude, Cursor and VS Code can search and read the notes, over MCP. Writing has to be allowed first. Settings → AI apps switches it off entirely
- Web clipper: save pages, selections and screenshots from Firefox or Chrome, with Joplin's own browser extension. Settings → Web clipper
- A note from the web remembers its page: ⋮ → Open the web page

### Fixed
- The icon picker shows all icons at once; the subjects above it filter them
- Importing long HTML files is many times faster, and links around headings or pictures stay whole
- Tables in imported pages: headings, lists, quotes and `|` in a cell no longer break the table or what follows it. Rows that hold code become paragraphs
- Keys pressed in a new whiteboard, such as Delete and Escape, no longer go to the note below. On Android its keyboard stays away, and Back leads to the note, not out of Qroku
- A note without a title that begins with a picture or a link is listed by its name, not as `![Whiteboard](:/…)`
- The preview of a note with pictures is laid out once instead of twice

## 0.2.1 · 1 January 2027

### New
- 532 3D icons for notes and notebooks instead of 149, sorted by what they are about: study, work, money, home, food, health, travel and more
- Several notes at once: Ctrl or Shift and a click, a right click, or a long press on a phone. Move, tag, export or delete them together
- Android: share text, links, pictures and files from another app to Qroku. They become a new note

### Fixed
- A picture whose name has brackets, such as `Photo [1].jpg`, shows as a picture
- The tray icon follows the desktop's light or dark panel on KDE

## 0.2.0 · 1 January 2027

### New
- Alarms for to-dos: a notification at the time you choose, on the desktop and on Android. Joplin shares them
- Android: synchronises with Qroku closed too, every 30 minutes unless you choose otherwise, and only over Wi-Fi if you like

### Fixed
- Android: everything was drawn almost half as large again as it should be
- Long titles show their beginning, and keep more room on a phone

## 0.1.2 · 1 January 2027

### New
- Windows 10 and 11, and macOS 13 and newer: an installer and a disk image. Both are a first try, and not signed

### Fixed
- Import on Windows and macOS: hidden folders stay out, such as Obsidian's `.trash`

Nothing changes on Linux and Android.

## 0.1.1 · 1 January 2027

### New
- Packages for Fedora, openSUSE, Debian, Ubuntu and Arch Linux
- The APK for Android, signed with the key that all later versions will have

## 0.1.0 · 1 January 2027

The first release: Markdown and rich text notes, to-dos and whiteboards, that synchronise together with Joplin.
