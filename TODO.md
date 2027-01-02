# TODO: the road to replacing Joplin

Done in instalments; every stage has to be usable by itself. Behaviour follows
[laurent22/joplin](https://github.com/laurent22/joplin), see its `readme/` folder.

Ground rules:
- Follow Joplin's **data format** (column names, 32 hex digit ids, times in ms UTC), so that importing and syncing fit.
- Joplin is AGPL-3.0 and its name is a trademark: write our own code from its specification, copy no code, logo or icons.
- Every feature has to work on the desktop **and** on Android.

## Stage 1: taking notes (0.1)
- [x] SQLite storage, saved automatically
- [x] Nested notebooks: create, rename, trash
- [x] Notes and to-dos, move between notebooks, sort
- [x] Trash: restore, delete for good, empty
- [x] Search: words, `"phrases"`, `-exclusions`
- [x] Markdown editor, preview, side by side, checklists that can be ticked in the preview
- [x] File chooser: the desktop's own or Qroku's (Settings)
- [x] Material 3 with Suzune's appearance options: language (English, Indonesian, Japanese, Chinese: Simplified, Hong Kong, Taiwan), font, theme (desktop colours, system, light, dark), accent; layouts with 1, 2 or 3 panes
- [x] Android APK
- [x] Move a notebook into another one
- [x] Duplicate a note; copy its text, or a link to it
- [x] A format bar with everything Markdown has: headings, emphasis, highlight, lists, quotes, code, tables, callouts, footnotes…
- [x] A 3D emoji as a notebook's icon, in Joplin's own field; its picture icons show too
- [x] The look of a note: card colour, background, pattern, a 3D emoji as marker; kept in Joplin's `user_data`, so it syncs
- [ ] A picture of one's own as a note's background
- [x] Enter continues a list, Tab nests it, numbering restarts or goes on; letters as well (`a. `)
- [ ] The same tried with Android keyboards

## Stage 2: moving in from Joplin (0.2)
- [x] Read Joplin's item format; properties Qroku does not know are kept
- [x] Import JEX, with tags and attachments; ids are kept, so importing twice makes no duplicates
- [x] Browse by tag
- [x] Add and remove tags
- [x] Write Joplin's item format and export JEX, tested both ways with the real Joplin
- [x] Import and export a RAW folder
- [x] Import and export Markdown (+ front matter), files and folders; Obsidian vaults with `[[links]]`
- [x] Import HTML, plain text and Evernote (ENEX): text to Markdown, attachments, tags, times, location
- [x] Export to HTML and PDF: everything, or one note from its menu (that also as Markdown)
- [ ] Import OneNote (`.one`; until then through Joplin), Obsidian's inline `#tags`
- [ ] Android: import and export of folders (one file at a time works)
- [ ] Print
- [ ] Locked notes, and encrypted ones in an archive (skipped by the import for now, and counted)

## Stage 3: attachments (0.3)
- [x] `resources` table and files, filled by the import
- [x] Show `:/id` images in the preview, scaled to fit
- [x] Add photos: from a file, the clipboard, by dropping them, or with the camera on Android
- [x] Attach other files; open a copy of them, or save them (a warning first for kinds that can start programs)
- [ ] HEIC pictures, as some phones take them
- [x] Share to Qroku from other Android apps: text, links, pictures and files become a new note

## Stage 4: synchronisation compatible with Joplin (0.4)
**The main requirement of this project:** Qroku and the real Joplin can use the same sync target at the same time.
The targets are those of Joplin's README: OneDrive, Nextcloud, Dropbox and Joplin Cloud, with end-to-end encryption (stage 5).
Offline first: all notes are always on the device, and without a target Qroku does everything else.
See `readme/dev/spec/sync.md`, `sync_lock.md`, `server_delta_sync.md`.
- [x] Schema: `sync_items`; an entry without its item stands for a deletion
- [x] `info.json`: target version, `appMinVersion`, E2EE state; stop with a clear message if not supported yet
- [x] SYNC and EXCLUSIVE locks: only for Joplin Server and Cloud; Joplin 3.7 takes none on file targets
- [x] Local folder target ("File system"), tested in turns with the Joplin CLI
- [ ] **OneDrive / Microsoft 365, the main target.** Joplin keeps plain files in `/Apps/Joplin`; Qroku uses the same folder
  - [x] An app registration of its own at Microsoft (public client, scopes `Files.ReadWrite offline_access`); not Joplin's
  - [x] Sign in through the browser with OAuth 2 + PKCE; the refresh token in a file only the user can read
  - [ ] The refresh token in the desktop's keyring
  - [x] Microsoft Graph: list, read, write, delete; wait when throttled (429, `Retry-After`); tested against a server of our own
  - [x] Tried with the real OneDrive (personal account), in a trial folder: signing in, sending, sending a change, and nothing to do after that
  - [ ] In turns with Joplin on the real OneDrive
  - [ ] Several requests at a time, for the first sync of a large collection; attachments over 250 MB
  - [x] Android: OpenSSL 3.5 LTS in the APK, built by `openssl-android.sh`; tested on an emulator against a server of our own
  - [ ] Android with the real OneDrive, on a real phone
  - [x] Android: synchronise while the app is not open
  - [x] The folder can be chosen, and Joplin's is looked for, as "Apps" may be translated
  - [ ] Try both personal and work/school accounts
- [x] Nextcloud, and WebDAV in general; tested with Nextcloud 35 (also in turns with the Joplin CLI), Apache and wsgidav
  - [ ] Servers with a certificate of their own making
- [x] Joplin Server and Joplin Cloud: signing in on the server's page, `delta` with a cursor, locks. Tested with Joplin Server 3.8.1, also in turns with the Joplin CLI
  - [ ] Joplin Cloud with a real account
  - [ ] Many small notes at once through `api/batch_items`
  - [ ] New notes in a notebook that someone shares (`share_id`)
- [x] S3: Signature Version 4, conditional writes where the service knows them. Tested with SeaweedFS (also in turns with the Joplin CLI) and Versity
  - [ ] With a real account at Amazon or another provider
- [x] Dropbox, through its HTTP API and an app of our own there with access to the whole Dropbox: Joplin's folder `Apps/Joplin` belongs to Joplin's app. Tested against a server of our own
  - [x] With the real Dropbox
  - [ ] In turns with Joplin there
  - [ ] Production status at Dropbox: to apply for within two weeks once 50 people use it; 500 at most before that
  - [ ] Attachments over 150 MB
- [x] Attachments (`.resource/`)
- [x] Conflicts: a copy goes to a "Conflicts" notebook, no text is overwritten silently
- [x] Unknown items stay untouched on the target
- [x] Sync at intervals and after changes; progress, result and errors in the sidebar
- [ ] Passwords in secure storage (Keystore, Secret Service)
- [ ] Joplin Server with SAML: signing in happens on its page, so it may work already

## Stage 5: encryption and history (0.5)
- [x] E2EE compatible with Joplin (`readme/dev/spec/e2ee`), for every target: switch on and off, decrypt what older Joplins wrote (since 2020). Tested in turns with the Joplin CLI
  - [ ] Notes and keys that a Joplin from before 2020 encrypted (OCB2): left alone and counted; Joplin can upgrade such a key
  - [ ] Change the master password (until then in Joplin; Qroku then asks for the new one)
  - [ ] Notebooks shared with others: new notes in them get their own key (`master_key_id`)
- [x] Note history on this device, shown like `git diff`, with restoring
- [ ] Exchange the history with Joplin (its revisions)

## Stage 6: comfort (0.6)
- [x] Editor options as in Joplin: font size, monospace, maximum width
- [ ] Editor options: a font family of its own
- [x] Auto-pair braces, parentheses and quotation marks (Markdown mode)
- [ ] Rich text: switch for auto-formatting typed Markdown; keep or drop colours when pasting
- [x] Spell checking while writing, in Markdown and formatted text, in several languages at once: Hunspell with the system's dictionaries on Linux, and the checkers of Windows and macOS
  - [ ] Try it on a real Windows and Mac: there only the tests have run it
  - [ ] iOS: `UITextChecker`, once the branch `ios` is merged. Android leaves it to the keyboard
  - [ ] In titles and on whiteboards
- [ ] Markdown editor: show markup rendered on lines without the cursor; edit tables in place
- [x] Search filters: `tag:`, `notebook:`, `type:`, `iscompleted:`, `title:`, `body:`, `created:`, `updated:`, `any:`
- [ ] The rest of Joplin's filters: `due:`, `resource:`, `sourceurl:`, `latitude:`…; saying in the app which there are
- [ ] FTS5 index, once searching gets slow
- [x] Go to anything (Ctrl+P): notes, `#tags`, `@notebooks`
- [x] Markdown syntax highlighting in the editor
- [x] Rich text mode; untouched text keeps its Markdown source to the letter
- [ ] Rich text: edit tables, HTML and maths as more than their source
- [x] Monospace and a background for code in the preview
- [x] All text syntax of [markdown.org](https://markdown.org/): highlight, sub- and superscript, footnotes, callouts, definition lists, abbreviations, heading ids, `[TOC]`, emoji codes, front matter, `<details>`, HTML inline tags
- [x] To-do alarms (desktop and Android notifications), in Joplin's `todo_due`
  - [x] Alarms set on another device reach the phone with the background synchronisation
- [x] Select several notes: move, tag, delete or export them at once
- [ ] Edit a note in another editor
- [ ] Profiles: separate collections
- [x] Links between notes, and backlinks
- [ ] Formulas set properly (now one line of text: Greek, fractions, roots, raised and lowered parts)
- [x] Mermaid diagrams in the preview, PDF and HTML: flowcharts, sequences, states, classes, entities, bar and line charts, with beautiful-mermaid in Qt's own JavaScript engine (`data/mermaid`)
- [ ] Class and entity diagrams whose relations have no spaces around them, as in `A<|--B` (shown as their source)
  - [ ] The other kinds (pie, gantt, mindmap, timeline, git…) stay as their source
- [ ] Other diagrams: PlantUML, Graphviz, Vega-Lite (now shown as their source)
- [x] Whiteboards, can be switched off: pen, highlighter, eraser, shapes, text, sticky notes; stored as SVG attachments, so Joplin shows them
- [ ] Edit drawings made with Joplin's own drawing tool; pictures and several selected parts on a whiteboard

## Stage 7: release
- [x] System tray icon on the desktop
- [x] Updated while it runs: a notification offers to restart. Linux and macOS; Windows replaces no running program
  - [ ] Flatpak: only says so, tried on no real one yet
- [x] Adaptive Android icon
- [x] A signed APK
- [x] Japanese and Chinese, like Suzune and Koemori
- [x] Packages: AppImage, Copr, OBS (openSUSE, Debian, Ubuntu), Arch; AppStream metainfo
- [x] Flatpak, at FlatPark
- [x] CI on GitHub Actions
- [x] Windows and macOS: an installer and a disk image, unsigned
  - [ ] Used for real: typing, OneDrive, the tray, exporting
- [ ] iOS (branch `ios`)

## Not planned yet
Plugins, AI chat, sharing and publishing. To be looked at again after stage 6.

## Editor, after 0.4.0
Both off until switched on, for Markdown on the desktop.
- [x] Line numbers. One for each paragraph, at its first line when it wraps; only those in sight are drawn
- [x] Vi keys, after https://vim.rtorr.com as far as it makes sense for one note: modes, motions, text objects, registers, marks, macros, indenting, `:s`, `:g`, ranges. On Linux and Windows Ctrl stays Qroku's, but for R, D, U, [ and, while inserting, H, W, J
- [x] A window of all keyboard shortcuts: F1
- [ ] Vi, later, if somebody needs it: block mode, patterns in searches, `gw`, `=`, `.` after a visual change of several lines, Ctrl+O and Ctrl+I

## OCR
- [x] Find notes by the text in their pictures: Tesseract on Linux, the own readers of Windows and macOS, in the background, off until switched on
- [x] The text is kept in the resource as Joplin does (`ocr_text`, `ocr_status`), so that one of the two apps is enough
- [ ] Read the pictures again after choosing other languages
- [ ] PDFs; Android

## AI apps
- [x] MCP server (`qroku --mcp`): notebooks, search, read; create, edit and trash if allowed; can be switched off
- [ ] Attachments and pictures through MCP

## Web clipper
- [x] Joplin's browser extension saves to Qroku: simplified or complete page, selection, screenshot, address; notebooks and tags
- [ ] Complete page as HTML (becomes Markdown for now)
- [ ] The rest of Joplin's Data API, for other programs
