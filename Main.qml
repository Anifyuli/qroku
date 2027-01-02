import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.impl
import QtQuick.Controls.Material
import QtQuick.Dialogs
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1180
    height: 760
    minimumWidth: 340
    minimumHeight: 480
    visible: true
    title: "Qroku Calmnote"
    font.family: shell.systemFont ? shell.systemFontFamily : "Roboto"
    font.pixelSize: sp(14)
    // Text, icons and the boxes that hold them follow the system's font size.
    function sp(n) { return Math.round(n * shell.fontScale) }

    // Three panes, two with the notebooks in a drawer, or one at a time (phones).
    readonly property bool wide: width >= 1000
    readonly property bool narrow: width < 680
    readonly property bool phone: Qt.platform.os === "android" // where apps see documents, not folders

    // Android draws the keyboard over the window: keep the editor above it.
    readonly property real keyboard: Qt.platform.os === "android" && Qt.inputMethod.visible
                                     ? Qt.inputMethod.keyboardRectangle.height / Screen.devicePixelRatio : 0
    bottomPadding: Math.max(SafeArea.margins.bottom, keyboard)

    // ------------------------------------------------------------ state
    property string view: "all" // "all", "trash", "tag:<id>" or a notebook's id
    property var folders: []
    property var tags: []
    property var notes: []
    property var note: ({})     // the open note, without the edits not saved yet
    readonly property bool open: note.id !== undefined
    property bool settingsOpen: false // the page in place of the notes; the open note stays open
    property bool dirty: false
    property string savedTitle: "" // the open note's text as it was last read or written
    property string savedBody: ""
    property bool loading: false
    property var boards: []     // the whiteboards in the open note: {id, url}
    property var stale: []      // attachments this note has replaced; dropped once it is left
    property var folds: []      // lines of <details> folded or unfolded in the preview
    readonly property var style: note.style ?? ({}) // the open note's own look
    property string freshId: "" // a note just made: dropped again if left empty
    property bool closeAnyway: false
    readonly property string viewTitle: search.text.trim() ? qsTr("Search results")
                                      : view === "all" ? qsTr("All notes") : view === "trash" ? qsTr("Trash")
                                      : view.startsWith("tag:") ? "#" + (tags.find(t => "tag:" + t.id === view)?.title ?? "")
                                      : folderTitle(view)

    // ---- several notes at once
    property var chosen: []      // ids
    property string chosenLast: "" // where Shift goes on from
    readonly property bool choosing: chosen.length > 0
    readonly property bool inTrash: view === "trash" && !search.text.trim()
    function choose(id) { chosen = chosen.includes(id) ? chosen.filter(c => c !== id) : chosen.concat(id); chosenLast = id }
    function chooseTo(id) {
        const ids = notes.map(n => n.id), a = ids.indexOf(chosenLast || note.id), b = ids.indexOf(id)
        if (a < 0) { choose(id); return }
        chosen = chosen.concat(ids.slice(Math.min(a, b), Math.max(a, b) + 1).filter(i => !chosen.includes(i)))
    }
    function trashChosen() {
        const ids = chosen
        if (ids.includes(note.id) && !leave() || !store.trashNotes(ids)) return
        chosen = []
        toast(qsTr("Moved to the trash: %1").arg(ids.length))
    }
    function deleteChosen() {
        const ids = chosen
        confirm.ask(qsTr("Delete these notes?"), qsTr("They are gone for good: %1.").arg(ids.length), qsTr("Delete"),
                    () => { if ((!ids.includes(note.id) || leave()) && store.deleteNotes(ids)) chosen = [] })
    }

    function folderTitle(id) { return folders.find(f => f.id === id)?.title ?? "" }

    function reload() {
        folders = store.folders()
        tags = store.tags()
        if (view !== "all" && view !== "trash" && !folders.some(f => f.id === view) && !tags.some(t => "tag:" + t.id === view)) view = "all"
        const y = noteList.contentY
        notes = store.notes(view, search.text, look.sort)
        if (choosing) chosen = chosen.filter(id => notes.some(n => n.id === id))
        noteList.contentY = Math.max(0, Math.min(y, noteList.contentHeight - noteList.height))
    }
    function brief(title) { return title.length > 50 ? title.slice(0, 49).trim() + "…" : title }
    function openSettings() {
        Qt.inputMethod.commit()
        flush()
        drawer.close()
        settingsOpen = true
    }
    function show(v) {
        settingsOpen = false
        chosen = []
        search.clear()
        view = v
        drawer.close()
        reload()
        noteList.positionViewAtBeginning()
    }

    // Writes the edits. False: they are still only in the editor.
    function flush() {
        saveTimer.stop()
        richSave()
        if (!dirty) return true
        if (!store.saveEdited(note.id, titleField.text, body.text, savedTitle, savedBody, qsTr("Conflicts"))) return false
        savedTitle = titleField.text
        savedBody = body.text
        dirty = false
        return true
    }
    // Leaves the open note; false if its edits could not be saved.
    function leave() {
        Qt.inputMethod.commit() // the word still being composed on a phone's keyboard
        if (!flush()) return false
        const id = note.id
        const empty = open && id === freshId && !titleField.text.trim() && !body.text.trim()
        note = {}
        freshId = ""
        if (empty) store.deleteNote(id)
        if (stale.length) store.dropUnused(stale)
        stale = []
        return true
    }
    function openNote(id) {
        if (id === note.id) return
        if (!leave()) return
        const n = store.note(id)
        if (n.id === undefined) return
        fill(n)
    }
    function fill(n, cursor = 0) {
        loading = true
        titleField.text = savedTitle = n.title
        titleField.cursorPosition = 0
        body.text = savedBody = n.body
        body.cursorPosition = Math.min(cursor, body.length)
        vi.reset()
        loading = false
        dirty = false
        if (note.id !== n.id) folds = []
        note = n
        boards = store.boards(n.body)
        if (mode === "rich") richLoad()
        preview.draw()
    }

    // ---- synchronising
    readonly property bool syncing: store.busy === "sync"
    property string syncError: ""
    property var syncMoved: null // [sent, received] by the last run
    readonly property string syncSaid: { // how the last good run went, and when
        if (!syncSet.last) return ""
        const at = new Date(syncSet.last), when = at.toDateString() === new Date().toDateString() ? at.toLocaleTimeString(Qt.locale(), Locale.ShortFormat) : at.toLocaleString(Qt.locale(), Locale.ShortFormat)
        return syncMoved && syncMoved[0] + syncMoved[1] ? qsTr("%1 · %2 sent, %3 received").arg(when).arg(syncMoved[0]).arg(syncMoved[1]) : qsTr("%1 · Up to date").arg(when)
    }
    property bool syncAsked: false // by hand, so say how it went
    function sync(asked) {
        if (!syncSet.folder || !store.ready) return
        if (store.busy) { syncTimer.restart(); return }
        flush()
        syncTimer.stop()
        syncAsked = asked
        store.sync(syncSet.folder, qsTr("Conflicts"), encryptionAsked)
    }
    property string encryptionAsked // "on" or "off", until the target is
    property int unreadable: 0
    function encrypt(state) { encryptionAsked = state; sync(true) }
    function chooseSyncFolder() {
        pick({mode: "folder", title: qsTr("Choose the sync folder"), then: (url) => syncWith(String(url))})
    }
    function syncWith(where) {
        store.resetSync(where)
        syncSet.last = 0
        syncMoved = null
        syncError = ""
        encryptionAsked = ""
        syncSet.encrypted = false
        syncSet.folder = where
        sync(true)
    }
    readonly property bool onOneDrive: syncSet.folder.startsWith("onedrive:")
    readonly property bool onDropbox: syncSet.folder.startsWith("dropbox:")
    readonly property string driveFolder: syncSet.folder.replace(/^(onedrive|dropbox):/, "")
    readonly property bool onWebDav: syncSet.folder.startsWith("webdav:")
    readonly property bool onServer: syncSet.folder.startsWith("joplin:")
    readonly property bool onS3: syncSet.folder.startsWith("s3:")
    property string signInTo // whose page is open in the browser
    function signIn(server) { signInTo = server === "cloud" ? "Joplin Cloud" : server === "dropbox" ? "Dropbox" : server ? "Joplin Server" : "OneDrive"; store.signIn(server) }
    readonly property string syncName: onOneDrive ? "OneDrive" : onDropbox ? "Dropbox" : onS3 ? "S3" : onServer ? (syncSet.folder.endsWith("//api.joplincloud.com") ? "Joplin Cloud" : "Joplin Server") : !onWebDav ? qsTr("Sync folder") : syncSet.folder.includes("/remote.php/") ? "Nextcloud" : "WebDAV"
    function chooseOneDrive() { if (store.oneDrive) oneDriveDialog.show([]); else signIn("") }
    function chooseDropbox() { if (store.dropbox) oneDriveDialog.show([], true); else signIn("dropbox") }
    function stopSync() {
        store.signOut()
        syncSet.folder = ""
        encryptionAsked = ""
        syncSet.encrypted = false
        syncError = ""
    }
    // A sync may have changed the open note, or removed it.
    function pull() {
        if (!open || !flush()) return
        const n = store.note(note.id)
        if (n.id === undefined) { note = {}; freshId = ""; toast(qsTr("The open note was deleted on another device")) }
        else if (n.title !== titleField.text || n.body !== body.text) fill(n, body.cursorPosition)
        else note = n
    }
    Settings {
        id: syncSet
        category: "sync"
        property string folder: "" // an address of a folder here, "onedrive:" or "dropbox:" and a path there, or "webdav:", "joplin:" or "s3:" and an address
        property double last: 0 // ms since the epoch
        property bool encrypted: false // the target was, the last time
        property int minutes: 30 // between two in the background, on Android; 0 for never
        property bool wifi: false // only there
        property string conflicts: qsTr("Conflicts") // for main.cpp, which has no translations then
    }
    function scheduleSync() { shell.scheduleSync(syncSet.folder ? syncSet.minutes : 0, syncSet.wifi) }
    Connections {
        target: syncSet
        function onFolderChanged() { win.scheduleSync() }
        function onMinutesChanged() { win.scheduleSync() }
        function onWifiChanged() { win.scheduleSync() }
    }
    Connections { // back on the phone's screen: the background job may have changed something
        target: Qt.application
        enabled: win.phone
        function onStateChanged() {
            if (Qt.application.state !== Qt.ApplicationActive || !store.ready) return
            syncSet.sync()
            syncSet.last = Number(syncSet.value("last", syncSet.last))
            if (!store.busy) win.pull()
            win.reload()
            win.setAlarms()
            win.receive()
        }
    }
    Timer { id: syncTimer; interval: 5000; onTriggered: win.sync(false) } // a moment after the last change
    Timer { interval: 300000; repeat: true; running: syncSet.folder !== ""; onTriggered: win.sync(false) }
    function refreshNote() { if (open) note = store.note(note.id) }
    function create(todo, title = "", text = "", board = false) {
        if (!leave()) return
        chosen = []
        settingsOpen = false
        let folder = folders.some(f => f.id === view) ? view : look.lastFolder
        if (!folders.some(f => f.id === folder)) folder = folders[0]?.id ?? store.newFolder(qsTr("My notes"))
        if (!folder) return
        look.lastFolder = folder
        search.clear()
        if (view === "trash" || view.startsWith("tag:")) view = "all"
        const id = store.newNote(folder, todo)
        if (!id || ((title || text) && !store.saveNote(id, title, text))) return
        openNote(id)
        freshId = id
        if (title || text) return
        if (look.mode === "view") setMode("edit")
        if (board) openBoard(); else titleField.forceActiveFocus() // which calls up a phone's keyboard
    }
    // What another Android app shares becomes a new note.
    function receive() {
        const s = shell.takeShared()
        if (!s.text && !s.files) return
        if (boardView.visible) boardView.leave()
        const parts = s.text ? [s.text] : []
        let named = ""
        for (const url of s.files ?? []) {
            const f = store.addFile(url)
            if (!f.id) continue
            named = named || f.title
            parts.push((f.picture ? "!" : "") + linkTo(f.title, f.id))
        }
        if (parts.length) create(false, s.title || (s.text ? "" : named), parts.join("\n\n"))
    }
    function setAlarms() { shell.setAlarms(store.alarms().map(a => Object.assign(a, {title: a.title || qsTr("Untitled")}))) }
    function when(ms) { return new Date(ms).toLocaleString(Qt.locale(), Locale.ShortFormat) }
    function toggleDone(id, done) {
        if (id === note.id && !flush()) return
        if (store.setDone(id, done)) refreshNote()
    }

    // Asks for a file or a folder, in the desktop's dialog or Qroku's own. o: {mode: "open", "save" or "folder",
    // title, filters: [[label, [patterns]]…], name and suffix for "save", then: called with the URL}
    function pick(o) {
        if (look.fileChooser === "qroku" && !phone) { chooser.ask(o); return }
        const native_ = o.mode === "folder" ? folderPicker : filePicker
        native_.title = o.title
        native_.then = o.then
        if (o.mode !== "folder") {
            filePicker.fileMode = o.mode === "save" ? FileDialog.SaveFile : FileDialog.OpenFile
            filePicker.defaultSuffix = o.suffix ?? ""
            // Android knows no type for .jex and would grey the files out.
            filePicker.nameFilters = phone && !o.typed ? [] : o.filters.map(f => f[0] + " (" + f[1].join(" ") + ")")
            if (o.folder !== undefined) filePicker.currentFolder = StandardPaths.writableLocation(o.folder)
            if (o.name) filePicker.selectedFile = StandardPaths.writableLocation(StandardPaths.DocumentsLocation) + "/" + encodeURIComponent(o.name)
        }
        native_.open()
    }
    function importFrom(mode) {
        pick({mode: mode, title: mode === "folder" ? qsTr("Import a folder") : qsTr("Import a file"),
              filters: [[qsTr("Notes"), ["*.jex", "*.tar", "*.enex", "*.md", "*.markdown", "*.html", "*.htm", "*.txt"]], [qsTr("All files"), ["*"]]],
              then: (url) => store.importNotes(url, qsTr("Imported"))})
    }
    function exportAll(format, ids = []) {
        if (!flush()) return
        pick({mode: format === "jex" ? "save" : "folder", title: format === "jex" ? qsTr("Export a JEX file") : qsTr("Export to a folder"),
              name: "qroku-" + new Date().toLocaleDateString(Qt.locale("C"), "yyyy-MM-dd") + ".jex", suffix: "jex", filters: [[qsTr("Joplin archives"), ["*.jex"]]],
              then: (url) => { store.exportNotes(url, format, ids); chosen = [] }})
    }
    function exportNote(format) {
        if (!flush()) return
        const id = note.id, name = (titleField.text.trim() || qsTr("Untitled")).replace(/[\x00-\x1f<>:"\/\\|?*]+/g, "_").replace(/^[. ]+|[. ]+$/g, "").slice(0, 60)
        pick({mode: "save", title: ({pdf: qsTr("Save as PDF"), html: qsTr("Save as HTML"), md: qsTr("Save as Markdown")})[format], name: (name || qsTr("Untitled")) + "." + format, suffix: format,
              filters: [[format === "md" ? "Markdown" : format.toUpperCase(), ["*." + format]]], then: (url) => store.exportNotes(url, format, [id])})
    }

    function toast(msg) {
        snackLabel.text = msg
        snack.open()
        snackTimer.restart()
    }

    Connections {
        target: store
        function onChanged() { Qt.callLater(win.reload); Qt.callLater(win.setAlarms); if (win.reading.length) readTimer.restart(); if (syncSet.folder) syncTimer.restart() }
        function onChangedOutside() { onChanged(); win.pull() }
        function onSynced(r) {
            win.syncError = r.error
            if (r.encrypted >= 0) syncSet.encrypted = r.encrypted === 1
            const on = win.encryptionAsked === "on"
            if (r.locked || r.encrypted === (on ? 1 : 0)) win.encryptionAsked = ""
            if (!r.error) win.unreadable = r.unreadable
            if (r.locked && win.syncAsked) passwordDialog.show(on)
            if (!r.error) { win.syncMoved = [r.uploaded + r.removedThere, r.downloaded + r.removedHere]; syncSet.last = Date.now() }
            if (r.changed) win.pull()
            if (r.conflicts) win.toast(qsTr("Changed on two devices: %1. The version from here is in “%2”.").arg(r.conflicts).arg(qsTr("Conflicts")))
            else if (win.syncAsked) win.toast(r.error ? qsTr("Not synchronised: %1").arg(r.error) : qsTr("Synchronised: %1 sent, %2 received").arg(r.uploaded + r.removedThere).arg(r.downloaded + r.removedHere))
        }
        function onSignedIn(r) {
            win.raise()
            if (!r.error && r.where) win.syncWith(r.where)
            else if (!r.error) oneDriveDialog.show(r.folders, r.dropbox ?? false)
            else if (!r.stopped) report.show(qsTr("Not signed in"), r.error)
        }
        function onImported(r) {
            if (r.error) { report.show(qsTr("Nothing was imported"), r.error); return }
            const lines = [qsTr("Notes: %1").arg(r.notes), qsTr("Notebooks: %1").arg(r.folders), qsTr("Tags: %1").arg(r.tags), qsTr("Attachments: %1").arg(r.resources)]
            if (r.kept) lines.push("", qsTr("Already here and left as they are: %1").arg(r.kept))
            if (r.missing) lines.push("", qsTr("Attachments whose file is not in the archive: %1").arg(r.missing))
            if (r.skipped) lines.push("", qsTr("Skipped, because they are locked, encrypted or damaged: %1. Keep the original.").arg(r.skipped))
            report.show(qsTr("Import finished"), lines.join("\n"))
        }
        function onExported(r) {
            if (r.error) { report.show(qsTr("Nothing was exported"), r.error); return }
            const lines = [qsTr("Notes: %1").arg(r.notes), qsTr("Notebooks: %1").arg(r.folders), qsTr("Tags: %1").arg(r.tags), qsTr("Attachments: %1").arg(r.resources)]
            if (r.missing) lines.push("", qsTr("Attachments whose file is missing: %1").arg(r.missing))
            if (r.where) lines.push("", r.where)
            else if (r.notes === 1 && !r.folders && !r.missing) { win.toast(qsTr("Note saved")); return }
            report.show(qsTr("Export finished"), lines.join("\n"))
        }
        function onFailed(message) { win.toast(qsTr("Could not reach your notes: %1").arg(message)) }
    }
    Timer { id: saveTimer; interval: 700; onTriggered: win.flush() }
    // A phone may end the app at any time once it is in the background.
    Connections {
        target: Qt.application
        function onStateChanged() {
            if (Qt.application.state === Qt.ApplicationActive) return
            Qt.inputMethod.commit()
            boardView.save()
            win.flush()
        }
    }
    // Android's Back: one step up. At the top it is off, and Qt puts the app in the background.
    Shortcut {
        sequences: ["Back"]
        enabled: Qt.platform.os === "android" && (boardView.visible || drawer.visible || win.settingsOpen || win.choosing || (win.narrow && win.open) || search.text !== "")
        onActivated: boardView.visible ? boardView.leave() : drawer.visible ? drawer.close() : win.settingsOpen ? win.settingsOpen = false : toolPull.opened && toolPull.visible ? toolPull.settle(false) : win.narrow && win.open ? win.leave() : win.choosing ? win.chosen = [] : search.clear()
    }
    // Closing goes to the tray, where there is one.
    onClosing: (close) => {
        close.accepted = false
        if (!shell.tray || !shell.trayAvailable || !store.ready) quit()
        else hideWindow()
    }
    function hideWindow() { if (flushOrGiveUp()) win.visible = false }
    function flushOrGiveUp() {
        Qt.inputMethod.commit()
        boardView.save()
        if (flush() || closeAnyway) return true
        closeAnyway = true // toast() told why; a second try gets out
        return false
    }
    function quit() {
        if (flushOrGiveUp()) { leave(); Qt.exit(0) }
        else present()
    }
    function restart() { // for the update
        if (flushOrGiveUp()) { leave(); Qt.exit(shell.restarts ? 77 : 0) } // Shell::Restart
        else present()
    }
    function present() {
        if (visibility === Window.Minimized) showNormal()
        else visible = true
        raise()
        requestActivate()
    }
    Connections {
        target: shell
        function onShowRequested() { win.present() }
        function onToggleRequested() { if (win.visible && win.active) win.hideWindow(); else win.present() }
        function onPhotoTaken(file) { win.addPhoto(store.addPicture(file)); shell.dropPhoto() }
        function onCreateRequested(todo) { win.present(); win.create(todo) }
        function onNoteRequested(id) { if (id === "update" && shell.restarts) { win.restart(); return } win.present(); if (store.note(id).id) win.goTo(id) }
        function onAlarmsRefused() { win.toast(qsTr("No alarms: allow Qroku's notifications in the system's settings")) }
        function onQuitRequested() { win.quit() }
        function onRestartRequested() { win.restart() }
    }
    Component.onCompleted: {
        // Linux and macOS fit a window that is too large to the screen; Windows hides its end behind the taskbar.
        if (Qt.platform.os === "windows" && Screen.desktopAvailableHeight < height + 40) {
            height = Screen.desktopAvailableHeight - 40
            width = Math.min(width, Screen.desktopAvailableWidth - 16)
            x = (Screen.desktopAvailableWidth - width) / 2
            y = 32 // below its title bar
        }
        if (store.ready) { syncSet.conflicts = qsTr("Conflicts"); scheduleSync(); reload(); setAlarms(); receive(); sync(false) }
        else broken.open()
    }

    Shortcut { sequences: [StandardKey.New]; onActivated: win.create(false) }
    Shortcut { sequence: "Ctrl+T"; onActivated: win.create(true) }
    Shortcut { sequence: "Ctrl+S"; enabled: syncSet.folder !== ""; onActivated: win.sync(true) }
    Shortcut { sequences: [StandardKey.Find]; onActivated: { win.settingsOpen = false; if (!win.narrow || win.leave()) search.forceActiveFocus() } }
    Shortcut { sequence: "Ctrl+E"; enabled: win.open && !win.settingsOpen; onActivated: win.nextMode() }
    Shortcut { sequences: [StandardKey.Bold]; enabled: win.writer.activeFocus; onActivated: win.format("bold") }
    Shortcut { sequences: [StandardKey.Italic]; enabled: win.writer.activeFocus; onActivated: win.format("italic") }
    Shortcut { sequence: "Ctrl+Shift+X"; enabled: win.writer.activeFocus; onActivated: win.format("strike") }
    Shortcut { sequence: "Ctrl+K"; enabled: win.writer.activeFocus; onActivated: win.format("link") }
    Shortcut { sequence: "Ctrl+P"; onActivated: goDialog.show("open") }
    Shortcut { sequences: ["F1", "Ctrl+/"]; enabled: !win.phone; onActivated: keysDialog.show(false) }
    Shortcut { sequence: "Ctrl+Shift+H"; enabled: win.writer.activeFocus; onActivated: win.format("mark") }

    // ------------------------------------------------------------ editing
    readonly property string mode: note.trashed ? "view" : look.mode === "split" && !splitFits ? "edit" : look.mode
    readonly property var modes: splitFits ? ["edit", "rich", "split", "view"] : ["edit", "rich", "view"]
    readonly property bool splitFits: editorPane.width >= 560
    readonly property Item writer: mode === "rich" ? rich : body // where the format bar works
    property bool richDirty: false // edits that are not in body.text yet
    function setMode(m) {
        Qt.inputMethod.commit()
        richSave()
        look.mode = m
    }
    function nextMode() { setMode(modes[(modes.indexOf(mode) + 1) % modes.length]) }
    onModeChanged: if (mode === "rich") richLoad()
    function richLoad() {
        loading = true
        richText.load(rich.textDocument, body.text)
        rich.cursorPosition = 0
        loading = false
        richDirty = false
        rich.before = rich.length
    }
    function richSave() {
        if (!richDirty) return
        const text = richText.markdown(rich.textDocument)
        loading = true
        if (text !== body.text) body.text = text
        loading = false
        richDirty = false
    }
    function edited() { if (!loading) { dirty = true; saveTimer.restart(); boardsTimer.restart() } }
    Timer { id: boardsTimer; interval: 400; onTriggered: win.boards = store.boards(body.text) }
    // ------------------------------------------------------------ spelling
    readonly property var dictionaries: phone ? [] : richText.spellingLanguages() // a phone's keyboard checks by itself
    readonly property var spellingIn: {
        const there = dictionaries.map(d => d.id), chosen = look.spellingIn.split(",").filter(id => there.includes(id))
        return chosen.length ? chosen : there.length ? richText.usualSpelling() : []
    }
    readonly property var spellingWords: look.spellingWords.split("\n").filter(w => w)
    readonly property var spelling: [look.spelling ? spellingIn : [], spellingWords, m3.error]
    onSpellingChanged: Qt.callLater(spell)
    function spell() { richText.spell(body.textDocument, rich.textDocument, spelling[0], spelling[1], spelling[2]) }
    // The format bar: marks in the source, or formats in the rich text.
    readonly property var marks: ({bold: ["**"], italic: ["*"], strike: ["~~"], code: ["`"], mark: ["=="], underline: ["<u>", "</u>"],
                                   sub: ["~"], sup: ["^"], link: ["[", "](https://)"]})
    readonly property var prefixes: ({heading: "## ", h1: "# ", h2: "## ", h3: "### ", list: "- ", checklist: "- [ ] ", quote: "> "})
    readonly property var blocks: ({table: "| " + qsTr("Column") + " 1 | " + qsTr("Column") + " 2 |\n|---|---|\n|  |  |", rule: "---",
                                    codeblock: "```\n\n```", callout: "> [!NOTE]\n> ", math: "$$\nE = mc^2\n$$",
                                    details: "<details>\n<summary>" + qsTr("Title") + "</summary>\n\n" + qsTr("Text") + "\n\n</details>", toc: "[TOC]"})
    function format(what) {
        if (blocks[what]) { insertBlock(blocks[what]); return }
        if (what === "footnote") { footnote(); return }
        if (mode !== "rich") {
            if (what === "numbers") number()
            else if (prefixes[what]) prefix(prefixes[what])
            else wrap(marks[what][0], marks[what][1])
            return
        }
        if (["mark", "underline", "sub", "sup"].includes(what)) { // no such format there: its source
            const a = rich.selectionStart, b = rich.selectionEnd
            if (a === b) return
            viaSource([[b, marks[what][1] ?? marks[what][0]], [a, marks[what][0]]])
            return
        }
        const a = rich.selectionStart, b = rich.selectionEnd
        if (what === "link") { linkDialog.ask(a, b); return }
        richText.toggle(rich.textDocument, a, b, what)
        rich.forceActiveFocus()
    }
    // Enter, Tab and the like in a list. what: enter, in, out or restart. False if there is no list.
    // Vi's turn first. Of the keys with Ctrl it gets only R, D, U and [: all others stay what they are in Qroku.
    readonly property bool viOn: look.viKeys && !phone
    onViOnChanged: vi.reset()
    function viKey(e) {
        if (!viOn) return false
        const typing = vi.mode === "insert" || vi.mode === "replace", mac = Qt.platform.os === "osx" // whose Ctrl is Qt's Meta
        const ctrl = e.modifiers & (mac ? Qt.MetaModifier : Qt.ControlModifier), other = e.modifiers & (mac ? Qt.ControlModifier : Qt.MetaModifier), alt = e.modifiers & Qt.AltModifier
        const moves = {[Qt.Key_Delete]: "x", [Qt.Key_Left]: "h", [Qt.Key_Right]: "l", [Qt.Key_Up]: "k", [Qt.Key_Down]: "j", [Qt.Key_Home]: "0", [Qt.Key_End]: "$"}[e.key]
        if (other || (alt && !ctrl && !mac) || e.key === Qt.Key_Tab || e.key === Qt.Key_Backtab || (moves && typing)) return false
        if (moves && /[/?:]/.test(vi.pending)) return true // no letters for what is being sought
        let k = moves ?? {[Qt.Key_Escape]: "\x1b", [Qt.Key_Return]: "\r", [Qt.Key_Enter]: "\r", [Qt.Key_Backspace]: "\b"}[e.key] ?? e.text
        if (ctrl && !alt) k = (typing ? {[Qt.Key_BracketLeft]: "\x1b", [Qt.Key_H]: "\x7f", [Qt.Key_W]: "\x17", [Qt.Key_J]: "\n"}
                                      : {[Qt.Key_BracketLeft]: "\x1b", [Qt.Key_R]: "\x12", [Qt.Key_D]: "\x04", [Qt.Key_U]: "\x15"})[e.key] ?? "" // both: AltGr, for letters
        if (!k || vi.mode === "insert" && !"\x1b\x7f\x17\n".includes(k)) return false
        const line = (y) => richText.lineOf(body.textDocument, body.positionAt(body.leftPadding, y)) - 1
        let did = false
        for (const c of k.split("")) { // an emoji is two
            const at = body.selectionStart === body.cursorPosition ? body.selectionEnd : body.selectionStart
            const r = vi.key(body.textDocument, at, body.cursorPosition, c, line(editor.contentY + numbers.row / 2), line(editor.contentY + editor.height - numbers.row))
            if (!r.handled) break
            did = true
            body.select(r.anchor, r.cursor)
            if (r.said) viSaid(r.said)
        }
        return did
    }
    function viSaid(what) {
        const [verb, rest] = [what.split(" ", 1)[0], what.slice(what.indexOf(" ") + 1)]
        if (["top", "middle", "bottom"].includes(verb)) {
            const r = body.positionToRectangle(body.cursorPosition), room = editor.height - r.height
            editor.contentY = Math.max(0, Math.min(editor.contentHeight - editor.height, r.y - (verb === "top" ? 0 : verb === "middle" ? room / 2 : room)))
        } else if (verb === "write") flush()
        else if (verb === "quit") { if (narrow) leave(); else if (flush()) noteList.forceActiveFocus() }
        else if (verb === "help") keysDialog.show(true)
        else if (verb === "replaced") toast(qsTr("Replaced: %1").arg(rest))
        else if (verb === "missing") toast(qsTr("Not found: %1").arg(rest))
        else toast(qsTr("Vi in Qroku does not know :%1").arg(rest))
    }
    function listKey(what) {
        if (mode === "rich") {
            const a = rich.selectionStart, b = rich.selectionEnd
            return what === "restart" ? richText.restart(rich.textDocument, b) : richText.indent(rich.textDocument, a, b, what === "in" ? 1 : -1)
        }
        const e = richText.listEdit(body.text, body.selectionStart, body.selectionEnd, what)
        if (!e.handled) return false
        if (e.length) body.remove(e.from, e.from + e.length)
        if (e.text) body.insert(e.from, e.text)
        body.select(e.anchor, e.cursor)
        return true
    }
    function listTool(what) {
        if (!listKey(what)) toast(what === "restart" ? qsTr("Put the cursor in a numbered list first") : qsTr("Put the cursor in a list first"))
        writer.forceActiveFocus()
    }
    function margin(width) { return look.editorWidth ? Math.max(16, (width - win.sp(look.editorWidth)) / 2) : 16 }
    // Brackets and quotation marks come in pairs; true if the key was dealt with.
    function pair(e) {
        if (!look.autoPair || e.modifiers & (Qt.ControlModifier | Qt.AltModifier)) return false
        const a = body.selectionStart, b = body.selectionEnd, before = body.getText(a - 1, a), after = body.getText(b, b + 1)
        const closing = {"(": ")", "[": "]", "{": "}", "\"": "\"", "`": "`"}
        if (e.key === Qt.Key_Backspace) { // both go while nothing is between them
            if (a !== b || !before || closing[before] !== after) return false
            body.remove(a - 1, a + 1)
            return true
        }
        const end = closing[e.text]
        if (a === b && after === e.text && Object.values(closing).includes(e.text)) { body.cursorPosition = a + 1; return true } // over the one that is there
        if (!end) return false
        if (a === b && (/[\w\\]/.test(after) || (e.text === end && /[\w`"\\]/.test(before)))) return false // in front of or behind a word: a single one
        body.insert(b, end)
        body.insert(a, e.text)
        body.select(a + 1, b + 1)
        return true
    }
    // Puts marks around the selection, or takes them off again.
    function wrap(mark, end) {
        end = end ?? mark
        const a = body.selectionStart, b = body.selectionEnd, t = body.selectedText.replace(/\u2029/g, "\n")
        if (body.getText(a - mark.length, a) === mark && body.getText(b, b + end.length) === end) {
            body.remove(b, b + end.length)
            body.remove(a - mark.length, a)
            body.select(a - mark.length, b - mark.length)
        } else {
            body.insert(b, end)
            body.insert(a, mark)
            body.select(a + mark.length, b + mark.length)
        }
        body.forceActiveFocus()
    }
    // Puts Markdown into the text behind the rich text, at positions in it from the last to the first.
    function viaSource(parts) {
        const keys = parts.map((p, i) => "qrokuhere" + i + "x")
        parts.forEach((p, i) => rich.insert(p[0], keys[i]))
        richDirty = true
        richSave()
        loading = true
        let text = body.text
        parts.forEach((p, i) => text = text.replace(keys[i], () => p[1]))
        body.text = text
        loading = false
        edited()
        richLoad()
    }
    // A picture, a table and so on, in a paragraph of its own.
    function insertBlock(text) {
        if (mode === "rich") { viaSource([[rich.cursorPosition, "\n\n" + text + "\n\n"]]); return }
        const at = mode === "view" ? body.length : body.selectionEnd, before = body.text.slice(0, at), after = body.text.slice(at)
        const lead = !before || before.endsWith("\n\n") ? "" : before.endsWith("\n") ? "\n" : "\n\n"
        const tail = after.startsWith("\n\n") ? "" : after.startsWith("\n") ? "\n" : "\n\n"
        body.insert(at, lead + text + tail)
        body.cursorPosition = at + lead.length + (text.startsWith("```") ? 4 : text.length)
        if (mode !== "view") body.forceActiveFocus()
    }
    function footnote() {
        richSave()
        let n = 1
        while (body.text.includes("[^" + n + "]")) ++n
        const ref = "[^" + n + "]"
        if (mode === "rich") viaSource([[rich.cursorPosition, ref]])
        else body.insert(body.selectionEnd, ref)
        body.insert(body.length, (body.text.endsWith("\n") ? "\n" : "\n\n") + ref + ": ")
        if (mode === "rich") richLoad()
        else { body.cursorPosition = body.length; body.forceActiveFocus() }
    }
    // ---- photos
    function addPhoto(id) { if (id) insertBlock("![" + qsTr("Photo") + "](:/" + id + ")") }
    function pickPhoto() {
        const id = note.id
        pick({mode: "open", title: qsTr("Add a photo"), typed: true, folder: StandardPaths.PicturesLocation,
              filters: [[qsTr("Pictures"), ["*.jpg", "*.jpeg", "*.png", "*.webp", "*.gif", "*.svg", "*.bmp"]], [qsTr("All files"), ["*"]]],
              then: (url) => { if (note.id === id) addPhoto(store.addPicture(url)) }})
    }
    function attachFile(url) {
        const f = store.addFile(url)
        if (!f.id) return
        if (f.picture) addPhoto(f.id)
        else insertInline(linkTo(f.title, f.id) + " ")
    }
    function pickFile() {
        const id = note.id
        pick({mode: "open", title: qsTr("Attach a file"), typed: true, folder: StandardPaths.DocumentsLocation, filters: [[qsTr("All files"), ["*"]]],
              then: (url) => { if (note.id === id) attachFile(url) }})
    }
    function linkTo(title, id) { return "[" + title.replace(/[\\\[\]]/g, "\\$&") + "](:/" + id + ")" }
    function insertInline(text) {
        if (mode === "rich") viaSource([[rich.cursorPosition, text]])
        else { body.insert(mode === "view" ? body.length : body.selectionEnd, text); if (mode !== "view") body.forceActiveFocus() }
    }
    // True if the clipboard had a picture and no text.
    function pastePhoto() {
        if (!store.pictureCopied()) return false
        addPhoto(store.pastePicture())
        return true
    }
    // ---- whiteboards
    function openBoard(id) {
        const b = id ? boards.find(b => b.id === id) : null
        if ((id && !b) || !flush()) return
        boardView.show(id ?? "", b ? b.url : "")
    }
    function createBoard() { create(false, "", "", true) }
    // Attachments never change: an edited whiteboard is a new one in the old one's place, which any sync gets right.
    function saveBoard(old, svg) {
        const id = store.addBoard(svg, qsTr("Whiteboard"))
        if (!id) return ""
        richSave()
        if (old && body.text.includes(":/" + old)) {
            loading = true
            body.text = body.text.split(":/" + old).join(":/" + id)
            loading = false
            stale = stale.concat(old)
            edited()
            if (mode === "rich") richLoad()
        } else insertBlock("![" + qsTr("Whiteboard") + "](:/" + id + ")")
        richSave()
        flush()
        boards = store.boards(body.text)
        preview.draw()
        return id
    }
    // Opens a note wherever it is.
    function goTo(id) {
        if (!leave()) return
        settingsOpen = false
        search.clear()
        const n = store.note(id)
        view = n.trashed ? "trash" : "all"
        reload()
        openNote(id)
        noteList.positionViewAtIndex(notes.findIndex(x => x.id === id), ListView.Contain)
    }
    // ---- the note's own look
    function setStyle(change) {
        if (flush() && store.setStyle(note.id, Object.assign({}, style, change))) refreshNote()
    }
    function emojiFile(e) {
        const code = []
        for (let i = 0, c; i < e.length; i += c > 0xffff ? 2 : 1) if ((c = e.codePointAt(i)) !== 0xfe0f) code.push(c.toString(16))
        return "data/emoji/" + code.join("-") + ".png"
    }
    // A colour laid over a surface, thin enough that the text on it stays readable.
    function tint(surface, colour, much) {
        for (let t = much; t > 0; t -= 0.04) if (contrast(mix(surface, Qt.color(colour), t), m3.surfaceVariantInk) >= 4.5) return mix(surface, Qt.color(colour), t)
        return surface
    }
    // Puts a mark before every selected line, or takes it off if they all have it.
    function prefix(mark) {
        const all = body.text, from = all.lastIndexOf("\n", body.selectionStart - 1) + 1
        let to = all.indexOf("\n", body.selectionEnd)
        if (to < 0) to = all.length
        const lines = all.slice(from, to).split("\n")
        const skip = l => lines.length > 1 && !l.trim() // blank lines between
        const off = lines.every(l => skip(l) || l.startsWith(mark))
        const out = lines.map(l => skip(l) ? l : off ? l.slice(mark.length) : mark + l).join("\n")
        body.remove(from, to)
        body.insert(from, out)
        body.cursorPosition = from + out.length
        body.forceActiveFocus()
    }
    // "1. ", "2. " … before the selected lines, or off again.
    function number() {
        const all = body.text, from = all.lastIndexOf("\n", body.selectionStart - 1) + 1
        let to = all.indexOf("\n", body.selectionEnd)
        if (to < 0) to = all.length
        const lines = all.slice(from, to).split("\n"), off = lines.every(l => !l.trim() || /^\d+\. /.test(l))
        let n = 0
        const out = lines.map(l => !l.trim() && lines.length > 1 ? l : off ? l.replace(/^\d+\. /, "") : ++n + ". " + l).join("\n")
        body.remove(from, to)
        body.insert(from, out)
        body.cursorPosition = from + out.length
        body.forceActiveFocus()
    }
    function openLink(link) {
        const check = /^qroku-check:(\d+)$/.exec(link), fold = /^qroku-fold:(\d+)$/.exec(link), board = /^qroku-board:(\w+)$/.exec(link)
        if (fold) {
            const line = parseInt(fold[1])
            folds = folds.includes(line) ? folds.filter(f => f !== line) : folds.concat(line)
            preview.draw()
        } else if (link.startsWith("qroku-abbr:")) {
            toast(decodeURIComponent(link.slice(11)))
        } else if (link.startsWith("#")) {
            const at = richText.anchor(rendered.textDocument, decodeURIComponent(link.slice(1)))
            if (at >= 0) preview.contentY = Math.max(0, Math.min(rendered.positionToRectangle(at).y - 8, preview.contentHeight - preview.height))
        } else if (check) {
            if (note.trashed) return
            const at = preview.contentY
            const pos = body.cursorPosition
            body.text = store.toggleCheckbox(body.text, parseInt(check[1]))
            body.cursorPosition = pos
            preview.draw()
            preview.contentY = at
        } else if (/^(?::\/|joplin:\/\/x-callback-url\/openNote\?id=)[0-9a-f]{32}/i.test(link)) { // another note, or an attachment
            const id = /[0-9a-f]{32}/i.exec(link)[0].toLowerCase(), n = store.note(id), file = store.attachment(id)
            if (n.id) goTo(id)
            else if (file.title) attachmentDialog.show(id, file)
            else toast(qsTr("What this links to is not here"))
        } else if (/^(https?|mailto):/i.test(link)) { // notes may come from others: nothing local
            Qt.openUrlExternally(link)
        } else {
            toast(qsTr("Qroku does not open this kind of link: %1").arg(link))
        }
    }

    // ------------------------------------------------------------ appearance
    Settings { // read by "qroku --mcp", a process of its own: nothing of it runs in here
        id: aiSet
        category: "ai"
        property bool on: true
        property bool write: false
    }
    Settings {
        id: pictureSet
        category: "pictures"
        property bool read: false // look for text in them
        property string languages: "" // of Tesseract, with commas between them; empty for the system's
    }
    readonly property var readers: !phone && (pictureSet.read || settingsOpen) ? store.readerLanguages() : [] // not before somebody asks: loading the reader takes a moment
    readonly property var readingIn: {
        const there = readers.map(r => r.id), chosen = pictureSet.languages.split(",").filter(id => there.includes(id))
        if (chosen.length || !there.length) return chosen
        const usual = store.usualReading()
        return usual.length ? usual : there.slice(0, 1)
    }
    readonly property var reading: pictureSet.read ? readingIn : []
    onReadingChanged: if (reading.length) readTimer.restart(); else store.readPictures([])
    Timer { id: readTimer; interval: 5000; onTriggered: store.readPictures(win.reading) } // a moment after the last change
    Settings {
        id: clipSet
        category: "clipper"
        property bool on: false
    }
    Binding { target: clipper; property: "on"; value: clipSet.on && !win.phone }
    Connections {
        target: clipper
        function onAsked() { win.present(); clipAsk.open() }
        function onClipped(id) { win.reload(); win.toast(qsTr("Saved from the browser: %1").arg(win.brief(store.note(id).title || qsTr("Untitled")))) }
    }
    Settings {
        id: look
        category: "appearance"
        property string theme: "system"   // dark | light | system | desktop (its whole colour scheme)
        property string accent: "#A88CD9" // a colour, or "system" for the desktop's accent
        property string sort: "updated" // updated | created | title
        property string mode: "edit"    // edit (Markdown) | rich | split | view
        property string lastFolder: ""
        property bool whiteboards: true
        property int editorSize: 16
        property bool editorMono: false // Markdown in a monospace font
        property bool lineNumbers: false // beside Markdown
        property bool viKeys: false // in Markdown
        property int editorWidth: 0 // the text's greatest width, 0 for all there is
        property bool autoPair: true
        property bool spelling: true
        property string spellingIn: "" // the dictionaries, with commas between them; empty for those of the system's languages
        property string spellingWords: "" // the user's own, one a line
        property string fileChooser: "system" // the desktop's dialog, or "qroku" for its own
    }
    SystemPalette { id: sysPalette; colorGroup: SystemPalette.Active }
    readonly property bool desktopColors: look.theme === "desktop"
    readonly property bool dark: desktopColors ? luminance(sysPalette.window) < 0.18
                               : look.theme === "system" ? Application.styleHints.colorScheme === Qt.Dark
                                                         : look.theme !== "light"
    readonly property color seed: look.accent === "system" ? sysPalette.highlight : look.accent
    readonly property real hue: Math.max(0, seed.hslHue) // grey seeds have hue -1

    // Material 3 style scheme from the accent's hue, as in Suzune and Koemori.
    // "xInk" = M3 "on-x" (QML reserves on* names).
    function tone(s, l) { return Qt.hsla(win.hue, s, l, 1) }
    readonly property QtObject m3: desktopColors ? desktopScheme : accentScheme
    readonly property QtObject accentScheme: QtObject {
        readonly property color primary: win.dark ? win.tone(0.50, 0.70) : win.tone(1.0, 0.24)
        readonly property color primaryInk: win.dark ? win.tone(1.0, 0.11) : "#FFFFFF"
        readonly property color primaryContainer: win.dark ? win.tone(1.0, 0.16) : win.tone(0.75, 0.86)
        readonly property color primaryContainerInk: win.dark ? win.tone(0.75, 0.81) : win.tone(1.0, 0.10)
        readonly property color secondaryContainer: win.dark ? win.tone(0.15, 0.25) : win.tone(0.35, 0.86)
        readonly property color secondaryContainerInk: win.dark ? win.tone(0.30, 0.86) : win.tone(0.30, 0.12)
        readonly property color surface: win.dark ? win.tone(0.17, 0.07) : win.tone(0.30, 0.97)
        readonly property color surfaceContainerLow: win.dark ? win.tone(0.12, 0.10) : win.tone(0.25, 0.95)
        readonly property color surfaceContainer: win.dark ? win.tone(0.10, 0.12) : win.tone(0.20, 0.93)
        readonly property color surfaceContainerHigh: win.dark ? win.tone(0.07, 0.16) : win.tone(0.15, 0.91)
        readonly property color surfaceContainerHighest: win.dark ? win.tone(0.05, 0.20) : win.tone(0.12, 0.88)
        readonly property color surfaceInk: win.dark ? win.tone(0.10, 0.88) : win.tone(0.10, 0.10)
        readonly property color surfaceVariantInk: win.dark ? win.tone(0.08, 0.77) : win.tone(0.08, 0.28)
        readonly property color outline: win.dark ? win.tone(0.05, 0.56) : win.tone(0.05, 0.45)
        // M3 error roles (fixed red, not from the accent): destructive actions.
        readonly property color error: win.dark ? "#F2B8B5" : "#B3261E"
        readonly property color errorInk: win.dark ? "#601410" : "#FFFFFF"
        readonly property color outlineVariant: win.dark ? win.tone(0.07, 0.27) : win.tone(0.08, 0.78)
        readonly property color inverseSurface: win.dark ? win.tone(0.10, 0.88) : win.tone(0.07, 0.19)
        readonly property color inverseSurfaceInk: win.dark ? win.tone(0.07, 0.19) : win.tone(0.10, 0.93)
    }
    // The same roles from the desktop's own colours. Those come in any contrast, so what has
    // to be read is moved towards the text colour until it can be.
    readonly property QtObject desktopScheme: QtObject {
        readonly property color ink: sysPalette.windowText
        readonly property color primary: win.legible(sysPalette.highlight, surfaceContainerHighest, ink)
        readonly property color primaryInk: win.contrast(primary, "#FFFFFF") >= win.contrast(primary, "#000000") ? "#FFFFFF" : "#000000"
        readonly property color primaryContainer: win.mix(surfaceContainerLow, sysPalette.highlight, 0.3)
        readonly property color primaryContainerInk: win.legible(ink, primaryContainer, primaryContainerEnd)
        readonly property color primaryContainerEnd: win.dark ? "#FFFFFF" : "#000000"
        readonly property color secondaryContainer: win.mix(sysPalette.window, sysPalette.highlight, 0.22)
        readonly property color secondaryContainerInk: win.legible(ink, secondaryContainer, primaryContainerEnd)
        readonly property color surface: sysPalette.window
        // Many schemes use one colour for windows and lists: the pane still has to show.
        readonly property color surfaceContainerLow: win.contrast(sysPalette.base, sysPalette.window) > 1.04 ? sysPalette.base : win.mix(sysPalette.window, ink, 0.03)
        readonly property color surfaceContainer: win.mix(surfaceContainerLow, ink, 0.04)
        readonly property color surfaceContainerHigh: win.mix(surfaceContainerLow, ink, 0.07)
        readonly property color surfaceContainerHighest: win.mix(surfaceContainerLow, ink, 0.1)
        readonly property color surfaceInk: ink
        readonly property color surfaceVariantInk: win.legible(win.mix(ink, sysPalette.window, 0.3), surfaceContainerHighest, ink)
        readonly property color outline: win.mix(sysPalette.window, ink, 0.5)
        readonly property color outlineVariant: win.mix(sysPalette.window, ink, 0.2)
        readonly property color error: win.accentScheme.error
        readonly property color errorInk: win.accentScheme.errorInk
        readonly property color inverseSurface: ink
        readonly property color inverseSurfaceInk: sysPalette.window
    }
    function alpha(c, a) { return Qt.rgba(c.r, c.g, c.b, a) }
    function mix(a, b, t) { return Qt.rgba(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1) }
    function luminance(c) { // WCAG
        const f = (v) => v <= 0.03928 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4)
        return 0.2126 * f(c.r) + 0.7152 * f(c.g) + 0.0722 * f(c.b)
    }
    function contrast(a, b) {
        const x = luminance(Qt.color(a)), y = luminance(Qt.color(b))
        return (Math.max(x, y) + 0.05) / (Math.min(x, y) + 0.05)
    }
    function legible(c, back, end) {
        for (let t = 0; t < 1; t += 0.1) if (contrast(mix(c, end, t), back) >= 4.5) return mix(c, end, t)
        return end
    }

    Material.theme: dark ? Material.Dark : Material.Light
    Material.background: m3.surface
    Material.primary: m3.primary
    Material.accent: m3.primary
    Material.foreground: m3.surfaceInk
    Material.containerStyle: Material.Outlined
    color: m3.surface
    readonly property int tipDelay: 1000

    // ------------------------------------------------------------ parts
    component IconButton: ToolButton {
        id: iconButton
        property string name
        property string tip
        implicitWidth: win.sp(48)
        implicitHeight: win.sp(48)
        icon.source: "data/icons/" + name + ".svg"
        icon.width: win.sp(24); icon.height: win.sp(24)
        icon.color: enabled ? win.m3.surfaceVariantInk : win.alpha(win.m3.surfaceInk, 0.3)
        Accessible.name: tip
        ToolTip.visible: (hovered || visualFocus) && tip !== ""
        ToolTip.delay: win.tipDelay
        ToolTip.text: tip
    }
    // As wide as its longest entry, in any language; Material's own is 200 px and cuts them off.
    component FitMenu: Menu {
        id: fit
        width: {
            let w = win.sp(200)
            for (let i = 0; i < count; ++i) w = Math.max(w, Math.ceil(itemAt(i)?.implicitWidth ?? 0))
            return Math.min(w + leftPadding + rightPadding, win.width - 16)
        }
        margins: 8
        Material.background: win.m3.surfaceContainer
        Material.roundedScale: Material.SmallScale
    }
    component Group: MenuSeparator { height: visible ? implicitHeight : 0; contentItem: Rectangle { implicitHeight: 1; color: win.m3.outlineVariant } }
    component Action: MenuItem {
        id: entry
        property string name
        background: Rectangle { implicitHeight: win.sp(48); color: win.alpha(win.m3.surfaceInk, entry.down ? 0.12 : entry.highlighted ? 0.08 : 0) } // one row at a time
        icon.source: name ? "data/icons/" + name + ".svg" : ""
        icon.color: win.m3.surfaceVariantInk
        height: visible ? implicitHeight : 0 // hidden entries leave no gap
    }
    component ModalDialog: Dialog {
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(win.width - 32, win.sp(420))
        modal: true
        Material.background: win.m3.surfaceContainerHigh
        Overlay.modal: Rectangle {
            color: Qt.rgba(0, 0, 0, win.dark ? 0.6 : 0.4)
            Behavior on opacity { NumberAnimation { duration: 150 } }
        }
    }
    // Rows of a list end this far from its edge, so that its scroll bar stands clear of them.
    function gutter(list) { return list && list.visibleArea.heightRatio < 1 ? 16 : 0 }
    component ThinBar: ScrollBar {
        id: bar
        padding: 2
        minimumSize: 0.08
        background: Item {}
        contentItem: Rectangle {
            implicitWidth: 4; implicitHeight: 4
            radius: 2
            visible: bar.size < 1
            color: win.alpha(win.m3.surfaceInk, bar.pressed ? 0.6 : bar.hovered ? 0.45 : 0.25)
        }
    }
    component FocusRing: Rectangle {
        required property Item control
        anchors.fill: parent
        radius: parent.radius ?? height / 2
        visible: control.visualFocus
        color: "transparent"
        border { color: win.m3.primary; width: 2 }
    }
    component NavItem: ItemDelegate {
        id: nav
        property string target
        property string name: "folder"
        property string mark // an emoji in the icon's place
        property bool busy: false // turns the icon
        property string detail // a second line
        property real done: -1 // 0 to 1: a bar below the text
        property bool bad: false
        property int depth: 0
        property int count: -1
        property bool current: target !== "" && win.view === target && !search.text && !win.settingsOpen
        width: ListView.view ? ListView.view.width - win.gutter(ListView.view) : implicitWidth
        implicitHeight: win.sp(detail ? 60 : 48)
        leftPadding: 16 + Math.min(depth, 6) * 16
        rightPadding: 16
        focusPolicy: Qt.StrongFocus
        onClicked: if (target) win.show(target)
        Accessible.role: Accessible.PageTab
        Accessible.name: detail ? text + ". " + detail : text
        Accessible.selected: current
        readonly property color ink: bad ? win.m3.error : current ? win.m3.secondaryContainerInk : win.m3.surfaceVariantInk
        background: Rectangle {
            radius: height / 2
            color: nav.current ? win.m3.secondaryContainer : nav.hovered ? win.alpha(win.m3.surfaceInk, 0.08) : "transparent"
            FocusRing { control: nav }
        }
        contentItem: RowLayout {
            spacing: 12
            IconImage {
                id: navIcon
                visible: !nav.mark
                source: "data/icons/" + nav.name + ".svg"; sourceSize: Qt.size(win.sp(22), win.sp(22)); color: nav.ink
                // Whole turns, so that even a sync of a moment is seen.
                RotationAnimation on rotation { id: turn; running: false; from: 0; to: -360; duration: 900; onFinished: if (nav.busy) start() }
                Connections { target: nav; function onBusyChanged() { if (nav.busy && !turn.running) turn.start() } }
            }
            Marker { mark: nav.mark; size: win.sp(22) }
            ColumnLayout {
                spacing: 2
                Label { text: nav.text; color: nav.ink; font.weight: Font.Medium; elide: Text.ElideRight; Layout.fillWidth: true }
                Label { text: nav.detail; visible: text !== ""; color: nav.ink; textFormat: Text.PlainText; font.pixelSize: win.sp(12); elide: Text.ElideRight; Layout.fillWidth: true }
                Rectangle {
                    visible: nav.done >= 0
                    Layout.fillWidth: true
                    implicitHeight: 3; radius: 1.5
                    color: win.m3.outlineVariant
                    Rectangle { height: parent.height; radius: 1.5; color: win.m3.primary; width: parent.width * Math.min(1, nav.done) }
                }
            }
            Label { text: nav.count; visible: nav.count > 0; color: nav.ink; font.pixelSize: win.sp(12) }
        }
    }

    // From Suzune: M3 tonal / outline / danger pill, setting row, segmented buttons.
    component ActionButton: Button {
        id: action
        property string tip
        ToolTip.visible: hovered && tip !== ""
        ToolTip.delay: win.tipDelay
        ToolTip.text: tip
        Accessible.description: tip
        property string kind: "tonal" // tonal | filled | outline | danger
        readonly property color ink: kind === "filled" ? win.m3.primaryInk : kind === "tonal" ? win.m3.primaryContainerInk : kind === "danger" ? win.m3.errorInk : win.m3.primary
        icon.width: win.sp(18); icon.height: win.sp(18)
        icon.color: enabled ? ink : Material.hintTextColor
        leftPadding: icon.source.toString() ? 16 : 24
        rightPadding: 24
        // Not through Material.foreground: a dialog's button box puts its own over it when
        // the theme changes, which left green on red.
        contentItem: IconLabel {
            spacing: action.spacing
            mirrored: action.mirrored
            display: action.display
            icon: action.icon
            text: action.text
            font: action.font
            color: action.icon.color
        }
        background: Rectangle {
            implicitWidth: 64
            implicitHeight: win.sp(action.Material.buttonHeight)
            radius: height / 2
            color: action.kind === "outline" ? "transparent"
                 : !action.enabled ? win.alpha(win.m3.surfaceInk, 0.12)
                 : action.kind === "danger" ? win.m3.error : action.kind === "filled" ? win.m3.primary : win.m3.primaryContainer
            border.width: action.kind === "outline" ? 1 : 0
            border.color: action.enabled ? win.m3.outline : win.alpha(win.m3.surfaceInk, 0.12)
            Rectangle { // hover, keyboard focus, press
                anchors.fill: parent
                radius: parent.radius
                color: action.ink
                opacity: action.down ? 0.16 : action.visualFocus ? 0.12 : action.hovered ? 0.08 : 0
                Behavior on opacity { NumberAnimation { duration: 100 } }
            }
        }
    }
    // A dialog's buttons, as in Kryu: the accepting one filled, the others outlined.
    component Options: DialogButtonBox {
        alignment: Qt.AlignRight
        background: null
        padding: 16
        spacing: 8
    }
    component SettingRow: GridLayout {
        property string title
        property string subtitle
        default property alias control: holder.data
        Component.onCompleted: { // a screen reader says the row's title for its switch or list
            const c = holder.children[0]
            if (!c || c.text || c instanceof Row) return
            c.Accessible.name = Qt.binding(() => title)
            c.Accessible.description = Qt.binding(() => subtitle)
        }
        Layout.fillWidth: true
        // A wide control goes below its text when the window is too narrow for both.
        // Of the room there is, not of its own width: that never gets smaller than what is in the row.
        columns: options.room - holder.implicitWidth < win.sp(160) ? 1 : 2
        columnSpacing: 16
        rowSpacing: 8
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            Label { text: title; font.pixelSize: win.sp(16); Layout.fillWidth: true; wrapMode: Text.WordWrap }
            Label { text: subtitle; visible: text; color: win.m3.surfaceVariantInk; font.pixelSize: win.sp(14); Layout.fillWidth: true; wrapMode: Text.WordWrap }
        }
        Item { id: holder; implicitWidth: childrenRect.width; implicitHeight: childrenRect.height }
    }
    component Segmented: Item {
        id: seg
        property var options: []
        property var tips: [] // one per option
        property int current: 0
        property bool fill: false // share the whole width
        signal picked(int index)
        Accessible.role: Accessible.Grouping
        implicitHeight: win.sp(40)
        implicitWidth: segRowAll.implicitWidth

        Row {
            id: segRowAll
            Repeater {
                model: seg.options
                delegate: AbstractButton {
                    id: segBtn
                    required property string modelData
                    required property int index
                    readonly property bool on: seg.current === index
                    // Opaque colour + layer opacity: the three shapes below overlap, and a
                    // translucent colour would double up where they do (a darker square on hover).
                    readonly property color fill: on ? win.m3.secondaryContainer : win.m3.surfaceInk
                    readonly property real fillOpacity: on ? 1 : hovered ? 0.08 : 0
                    implicitHeight: win.sp(40)
                    width: seg.fill ? seg.width / seg.options.length : implicitWidth
                    implicitWidth: Math.max(win.sp(108), segRow.implicitWidth + 32)
                    onClicked: seg.picked(index)
                    ToolTip.visible: hovered
                    ToolTip.delay: win.tipDelay
                    ToolTip.text: seg.tips[index] ?? ""
                    Accessible.description: ToolTip.text
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: modelData
                    Accessible.checkable: true
                    Accessible.checked: on
                    background: Item {
                        // Pill fill, squared off on the inner edges.
                        opacity: segBtn.fillOpacity
                        layer.enabled: opacity > 0 && opacity < 1
                        Rectangle { anchors.fill: parent; radius: height / 2; color: segBtn.fill }
                        Rectangle { visible: segBtn.index > 0; width: parent.width / 2; height: parent.height; color: segBtn.fill }
                        Rectangle { visible: segBtn.index < seg.options.length - 1; x: parent.width / 2; width: parent.width / 2; height: parent.height; color: segBtn.fill }
                    }
                    FocusRing { control: segBtn }
                    Rectangle { visible: segBtn.index > 0; width: 1; height: parent.height; color: win.m3.outline } // divider, outside the fill's opacity
                    contentItem: Item {
                        Row {
                            id: segRow
                            anchors.centerIn: parent
                            spacing: 8
                            IconImage {
                                visible: segBtn.on && segBtn.width >= segLabel.implicitWidth + win.sp(26) + 16 // no room: the fill says it
                                anchors.verticalCenter: parent.verticalCenter
                                source: "data/icons/check.svg"
                                sourceSize: Qt.size(win.sp(18), win.sp(18))
                                color: win.m3.secondaryContainerInk
                            }
                            Label {
                                id: segLabel
                                text: segBtn.modelData
                                width: Math.min(implicitWidth, segBtn.width - 12)
                                elide: Text.ElideRight
                                font.pixelSize: win.sp(14)
                                font.weight: Font.Medium
                                color: segBtn.on ? win.m3.secondaryContainerInk : win.m3.surfaceInk
                            }
                        }
                    }
                }
            }
        }
        Rectangle { anchors.fill: parent; radius: height / 2; color: "transparent"; border.color: win.m3.outline }
    }

    // A note's emoji: the 3D picture, or the letter itself where there is none.
    component Marker: Item {
        property string mark
        property real size: win.sp(32)
        visible: mark !== ""
        implicitWidth: size; implicitHeight: size
        Image { id: markPicture; anchors.fill: parent; source: parent.mark.startsWith("data:") ? parent.mark : parent.mark ? win.emojiFile(parent.mark) : ""; fillMode: Image.PreserveAspectFit; mipmap: true; asynchronous: true }
        Text { anchors.centerIn: parent; visible: markPicture.status === Image.Error; text: parent.mark; font.pixelSize: parent.size * 0.75 }
    }
    component EmojiGrid: ColumnLayout { // the 3D icons by subject: what a note or a notebook is about
        id: emojis
        property string current
        signal picked(string emoji)
        readonly property var groups: [
            [qsTr("Notes and books"), "📝 📓 📔 📒 📕 📗 📘 📙 📚 📖 🔖 📑 📄 📃 📜 📰 🗞️ 📋 🗒️ ✏️ 🖊️ 🖋️ ✒️ 🖍️ 📌 📍 📎 🖇️ 🏷️ 📁 📂 🗂️ 🗃️ 🗄️ 📦 ✉️ 📩 📬 💬 💭 💡"],
            [qsTr("Study and science"), "🎓 🏫 🎒 📐 📏 🧮 ✂️ 🔬 🔭 🧪 🧫 🧬 ⚗️ ⚛️ 🧲 🧠 🌍 🌏 🌎 🗺️ 🧭 🔢 🔤 🈶 ♾️ ➗ 🏛️ 🏺 ⚖️ 🗣️ 🔍 🛰️ 🪐 🌋 🦴"],
            [qsTr("Work and plans"), "💼 🚀 📅 📆 🗓️ ⏰ ⏱️ ⏳ ⌛ 🕰️ 📊 📈 📉 🎯 ✅ ☑️ 🏢 🏭 🤝 👥 👤 📢 📣 🔔 📞 ☎️ 📠 🖨️ 📇 📥 📤 🗳️ 🪪 🔗 🚩 🏁 🏗️ 👔 🗑️"],
            [qsTr("Money and shopping"), "💰 💵 💶 💳 🪙 💸 💹 🧾 🏦 🏧 🛒 🛍️ 🏪 🏬 🎁 💎 👕 👖 👗 👟 👠 👜 🧢 👓 🕶️ ⌚ 💍 💄 🎫"],
            [qsTr("Home and family"), "🏠 🏡 🔑 🗝️ 🚪 🛋️ 🛏️ 🪑 🛁 🚿 🧹 🧺 🧼 🧽 🪣 🧴 🕯️ 🪞 🖼️ 🧸 🍼 🍳 🔪 🪴 🔌 🔦 🧯 🪛 🧵 🪡 🧶 ❤️ 💌"],
            [qsTr("Food and drink"), "🍽️ 🍴 ☕ 🍵 🫖 🧋 🥤 🧃 🥛 💧 🍚 🍛 🍜 🍝 🍲 🍱 🍣 🥟 🍢 🍕 🍔 🍟 🌮 🥪 🥗 🍞 🥐 🧀 🥚 🥩 🍗 🐟 🍤 🥑 🥕 🌽 🍅 🥔 🌶️ 🧄 🧅 🥦 🍄 🍎 🍌 🍊 🍋 🍉 🍇 🍓 🍒 🥭 🍍 🥥 🍰 🎂 🧁 🍪 🍩 🍫 🍦 🍯 🧂"],
            [qsTr("Health and sport"), "🏥 🩺 💊 💉 🩹 🩸 🌡️ 🦷 👁️ 🫀 🫁 🦠 😷 🚑 ♿ ⚽ 🏀 🏐 🏈 ⚾ 🎾 🏸 🏓 🥊 🥋 🎳 ⛳ 🎣 🛹 ⛸️ 🏆 🥇 🥈 🥉 🏅"],
            [qsTr("Travel and places"), "✈️ 🧳 🚗 🚕 🚌 🚆 🚇 🚲 🛵 🏍️ 🚚 🚢 ⛵ 🚁 ⛽ 🚦 🅿️ 🏨 🏖️ 🏝️ 🏕️ ⛺ ⛰️ 🏔️ 🗻 🏞️ 🏙️ 🌉 🕌 🕋 ⛪ 🛕 ⛩️ 🏰 🏯 🗼 🗽 🎡 🎢 ⛲ 🗿 ⚓"],
            [qsTr("Nature and weather"), "☀️ 🌤️ ⛅ ☁️ 🌧️ ⛈️ ⚡ ❄️ ⛄ ☔ 🌈 🌬️ 🌪️ 🌊 🔥 🌙 🌕 ⭐ 🌟 ✨ ☄️ 🌌 🌅 🌱 🌿 🍀 🍃 🍂 🍁 🌾 🌳 🌲 🌴 🌵 🌸 🌻 🌹 🌷 🌺 🪷 💐 🪨 ♻️"],
            [qsTr("Animals"), "🐱 🐶 🐰 🐹 🐭 🐼 🐻 🐨 🦊 🐯 🦁 🐮 🐷 🐸 🐵 🐔 🐧 🐦 🦉 🦜 🦆 🐴 🦄 🐘 🦒 🐑 🐐 🐢 🐍 🦖 🐙 🐠 🐬 🐳 🦈 🦋 🐝 🐞 🐌 🐾"],
            [qsTr("Art, music and games"), "🎨 🖌️ 🎭 🎬 🎞️ 🎥 📷 📸 📺 📻 🎵 🎶 🎼 🎧 🎤 🎸 🎹 🎻 🎺 🥁 🎷 🎮 🕹️ 🎲 🧩 ♟️ 🃏 🪁 🔮 🪄 🎉 🎊 🎈 🎀 🎄 🎆 🏮 🌃"],
            [qsTr("Technology and tools"), "💻 🖥️ 📱 ⌨️ 🖱️ 💾 💿 🔋 📡 🛜 🤖 ⚙️ 🛠️ 🔧 🔨 🪚 🔩 🪜 🧱 🧰 🔒 🔓 🔐 🛡️ 🐛 💣 🧊 👾 🛸"],
            [qsTr("Signs and colours"), "❌ ❓ ❗ ⚠️ 🚫 ⛔ ℹ️ 🆕 🆗 🆘 💯 ➕ ➖ 🔄 🔴 🟠 🟡 🟢 🔵 🟣 🟤 ⚫ ⚪ 🟥 🟧 🟨 🟩 🟦 🟪 🟫 🧡 💛 💚 💙 💜 🤎 🖤 🤍 💔 👑 🕊️ ☪️ ✝️ 🕉️ ☸️ ☯️ 📿"],
            [qsTr("Faces"), "😀 😊 😍 😎 🤔 🥳 😴 😢 😡 😱 🤯 🤓 🤩 😇 👻 👽 💀 👀"]
        ].map(g => ({name: g[0], all: g[1].split(" ")}))
        readonly property var shown: group < 0 ? [].concat(...groups.map(g => g.all)) : groups[group].all
        property int group: -1 // -1: all of them
        property bool whole: false // all rows, for a page that scrolls itself
        function find() { group = -1; Qt.callLater(() => grid.positionViewAtIndex(Math.max(0, grid.all.indexOf(current)), GridView.Center)) }
        onVisibleChanged: if (visible) find()
        spacing: 8
        Flow {
            Layout.fillWidth: true
            Layout.rightMargin: emojis.whole ? 0 : 16
            spacing: 4
            Repeater {
                model: [{name: qsTr("All")}].concat(emojis.groups)
                delegate: AbstractButton {
                    id: tab
                    required property var modelData
                    required property int index
                    readonly property bool on: emojis.group === index - 1
                    implicitWidth: index ? win.sp(40) : allName.implicitWidth + win.sp(28); implicitHeight: win.sp(40)
                    text: modelData.name
                    Accessible.role: Accessible.RadioButton
                    Accessible.checkable: true
                    Accessible.checked: on
                    ToolTip.visible: hovered
                    ToolTip.delay: win.tipDelay
                    ToolTip.text: text
                    onClicked: { emojis.group = index - 1; grid.positionViewAtBeginning() }
                    background: Rectangle { radius: height / 2; color: tab.on ? win.m3.secondaryContainer : tab.hovered ? win.alpha(win.m3.surfaceInk, 0.08) : "transparent"; border { width: tab.on || tab.visualFocus ? 2 : 1; color: tab.on || tab.visualFocus ? win.m3.primary : win.m3.outlineVariant } }
                    Marker { anchors.centerIn: parent; mark: tab.modelData.all?.[0] ?? ""; size: win.sp(24) }
                    Label { id: allName; anchors.centerIn: parent; visible: !tab.index; text: tab.text; font.weight: Font.Medium }
                }
            }
        }
        Label { text: (emojis.group < 0 ? qsTr("All") : emojis.groups[emojis.group].name) + " · " + emojis.shown.length; color: win.m3.primary; font.weight: Font.Medium }
        GridView {
            id: grid
            readonly property var all: [""].concat(emojis.shown) // "" first: none
            readonly property real room: emojis.whole ? width : width - 16
            readonly property int across: Math.max(1, Math.floor(room / win.sp(48)))
            Layout.fillWidth: true
            Layout.fillHeight: !emojis.whole
            implicitHeight: win.sp(48) * (emojis.whole ? Math.ceil(all.length / across) : 5)
            interactive: !emojis.whole
            cellWidth: room / across; cellHeight: win.sp(48)
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ThinBar {}
            model: visible ? all : [] // no pictures loaded before they are asked for
            delegate: AbstractButton {
                id: emoji
                required property string modelData
                readonly property bool on: emojis.current === modelData
                width: grid.cellWidth; height: grid.cellHeight
                text: modelData || qsTr("Reset icon")
                ToolTip.visible: hovered && !modelData
                ToolTip.delay: win.tipDelay
                ToolTip.text: text
                onClicked: emojis.picked(modelData)
                background: Rectangle { radius: 12; color: emoji.on ? win.m3.secondaryContainer : emoji.hovered ? win.alpha(win.m3.surfaceInk, 0.08) : "transparent"; border { width: emoji.on || emoji.visualFocus ? 2 : 0; color: win.m3.primary } }
                Marker { anchors.centerIn: parent; mark: emoji.modelData; size: win.sp(34) }
                IconImage { anchors.centerIn: parent; visible: !emoji.modelData; source: "data/icons/close.svg"; sourceSize: Qt.size(win.sp(24), win.sp(24)); color: win.m3.surfaceVariantInk }
            }
        }
    }
    // A note's ground: a tint and a pattern, "" for none.
    component Paper: Rectangle {
        id: paper
        property string back
        property string pattern
        property int step: win.sp(28)
        color: back ? win.tint(win.m3.surface, back, 0.42) : win.m3.surface
        Image {
            readonly property string stroke: String(win.mix(paper.color, win.m3.surfaceInk, 0.16))
            readonly property var shapes: ({lines: "<path d='M0 %1.5H%2' stroke='%3'/>", grid: "<path d='M0 .5H%2M.5 0V%2' stroke='%3' fill='none'/>", dots: "<circle cx='3' cy='3' r='1.5' fill='%3'/>"})
            anchors.fill: parent
            anchors.margins: paper.border.width
            fillMode: Image.Tile
            horizontalAlignment: Image.AlignLeft
            verticalAlignment: Image.AlignTop
            source: paper.pattern ? "data:image/svg+xml," + encodeURIComponent("<svg xmlns='http://www.w3.org/2000/svg' width='" + paper.step + "' height='" + paper.step + "'>"
                    + shapes[paper.pattern].replace("%1", paper.step - 1).replace(/%2/g, paper.step).replace("%3", stroke) + "</svg>") : ""
        }
    }
    // Round colours to choose from; "" is none.
    component Swatches: Flow {
        id: swatches
        property string current
        signal picked(string color)
        spacing: 8
        Repeater {
            model: ["", "#e57373", "#ffb74d", "#fff176", "#81c784", "#4db6ac", "#64b5f6", "#7986cb", "#ba68c8", "#f06292", "#a1887f"]
            delegate: AbstractButton {
                id: dot
                required property string modelData
                required property int index
                readonly property bool on: swatches.current === modelData
                implicitWidth: win.sp(36); implicitHeight: win.sp(36)
                text: [qsTr("None"), qsTr("Red"), qsTr("Orange"), qsTr("Yellow"), qsTr("Green"), qsTr("Teal"), qsTr("Blue"), qsTr("Indigo"), qsTr("Purple"), qsTr("Pink"), qsTr("Brown")][index]
                Accessible.role: Accessible.RadioButton
                Accessible.checkable: true
                Accessible.checked: on
                ToolTip.visible: hovered
                ToolTip.delay: win.tipDelay
                ToolTip.text: text
                onClicked: swatches.picked(modelData)
                background: Rectangle {
                    radius: width / 2
                    color: dot.modelData || win.m3.surface
                    border { width: dot.on || dot.visualFocus ? 3 : 1; color: dot.on || dot.visualFocus ? win.m3.primary : win.m3.outline }
                    IconImage { anchors.centerIn: parent; visible: !dot.modelData; source: "data/icons/close.svg"; sourceSize: Qt.size(win.sp(18), win.sp(18)); color: win.m3.surfaceVariantInk }
                }
            }
        }
        AbstractButton {
            id: other
            readonly property bool on: swatches.current !== "" && !["#e57373", "#ffb74d", "#fff176", "#81c784", "#4db6ac", "#64b5f6", "#7986cb", "#ba68c8", "#f06292", "#a1887f"].includes(swatches.current)
            implicitWidth: win.sp(36); implicitHeight: win.sp(36)
            text: qsTr("Another colour…")
            ToolTip.visible: hovered
            ToolTip.delay: win.tipDelay
            ToolTip.text: text
            onClicked: { otherDialog.selectedColor = swatches.current || win.m3.primary; otherDialog.open() }
            background: Rectangle {
                radius: width / 2
                color: other.on ? swatches.current : win.m3.surface
                border { width: other.on || other.visualFocus ? 3 : 1; color: other.on || other.visualFocus ? win.m3.primary : win.m3.outline }
                IconImage { anchors.centerIn: parent; source: "data/icons/palette.svg"; sourceSize: Qt.size(win.sp(18), win.sp(18)); color: win.m3.surfaceVariantInk; visible: !other.on }
            }
            ColorDialog { id: otherDialog; title: qsTr("Another colour"); onAccepted: swatches.picked(String(Qt.rgba(selectedColor.r, selectedColor.g, selectedColor.b, 1))) }
        }
    }

    component Card: Pane {
        Layout.fillWidth: true
        padding: 16
        Material.background: win.m3.surfaceContainer
        Material.elevation: 0
        Material.roundedScale: Material.MediumScale
    }
    component SectionLabel: RowLayout {
        id: section
        property string text
        property string name // of its icon
        spacing: 10
        Layout.topMargin: 12
        Layout.leftMargin: 4
        IconImage { source: "data/icons/" + section.name + ".svg"; sourceSize: Qt.size(win.sp(22), win.sp(22)); color: win.m3.primary }
        Label { text: section.text; Accessible.role: Accessible.Heading; color: win.m3.primary; font.pixelSize: win.sp(16); font.weight: Font.Medium }
    }

    component Tagline: Item {
        id: tag
        property font font
        font.family: "serif" // book lettering, whatever the interface font is
        font.italic: true
        Accessible.role: Accessible.StaticText
        Accessible.name: quill.line
        implicitWidth: metrics.advanceWidth(quill.line)
        implicitHeight: metrics.height
        FontMetrics { id: metrics; font: tag.font }
        Repeater {
            model: Array.from(quill.line)
            delegate: Label {
                required property string modelData
                required property int index
                readonly property real ink: quill.ink(index)
                text: modelData
                x: metrics.advanceWidth(quill.line.slice(0, index)) // as spaced in the whole line
                font: tag.font
                color: win.m3.primary
                opacity: ink
                transform: Translate { y: (quill.leaving ? -7 : 7) * (1 - ink) } // up from below, off upwards
                Accessible.ignored: true
            }
        }
    }

    component Sidebar: ColumnLayout {
        spacing: 4
        Label {
            text: "Qroku Calmnote"
            font.pixelSize: win.sp(22)
            font.weight: Font.DemiBold
            Layout.margins: 16
            Layout.bottomMargin: 0
        }
        Item { // a long line shrinks, and does not widen the pane
            Layout.leftMargin: 16
            Layout.bottomMargin: 12
            Layout.fillWidth: true
            implicitHeight: motto.implicitHeight
            Tagline { id: motto; font.pixelSize: win.sp(13); transformOrigin: Item.Left; scale: Math.min(1, parent.width / implicitWidth) }
        }
        NavItem { text: qsTr("All notes"); target: "all"; name: "notes"; Layout.fillWidth: true }
        RowLayout {
            Layout.leftMargin: 16
            Label { text: qsTr("Notebooks"); color: win.m3.primary; font.weight: Font.Medium; Layout.fillWidth: true; Accessible.role: Accessible.Heading }
            IconButton { name: "create_new_folder"; tip: qsTr("New notebook"); onClicked: folderDialog.create("") }
        }
        ListView {
            id: folderList
            property real gap: 0 // set afterwards: the footer's width and the list's height hang together
            function measure() { gap = win.gutter(folderList) }
            onContentHeightChanged: Qt.callLater(measure)
            onHeightChanged: Qt.callLater(measure)
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 4 // the pills never touch
            model: win.folders
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ThinBar {}
            footer: ColumnLayout {
                width: folderList.width - folderList.gap
                spacing: 4
                visible: win.tags.length > 0
                Label {
                    text: qsTr("Tags"); color: win.m3.primary; font.weight: Font.Medium
                    Layout.margins: 16; Layout.bottomMargin: 8
                    Accessible.role: Accessible.Heading
                }
                Repeater {
                    model: win.tags
                    NavItem {
                        required property var modelData
                        Layout.fillWidth: true
                        text: modelData.title
                        target: "tag:" + modelData.id
                        name: "label"
                        count: modelData.count
                    }
                }
            }
            delegate: NavItem {
                required property var modelData
                text: modelData.title
                target: modelData.id
                depth: modelData.depth
                mark: modelData.icon
                count: modelData.count
                onPressAndHold: folderMenu.show(modelData, this)
                TapHandler { acceptedButtons: Qt.RightButton; acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad; onTapped: folderMenu.show(modelData, parent) }
                Keys.onMenuPressed: folderMenu.show(modelData, this)
            }
        }
        NavItem { text: qsTr("Trash"); target: "trash"; name: "delete"; Layout.fillWidth: true }
        NavItem {
            visible: syncSet.folder !== ""
            text: win.syncing ? qsTr("Synchronising…") : win.syncError ? qsTr("Not synchronised") : qsTr("Synchronise")
            name: "sync"
            busy: win.syncing
            bad: !win.syncing && win.syncError !== ""
            done: win.syncing && store.total > 0 ? store.done / store.total : -1
            detail: win.syncing ? store.total > 0 ? qsTr("%1% (%2 of %3)").arg(Math.floor(100 * store.done / store.total)).arg(store.done).arg(store.total) : qsTr("Comparing…") : win.syncError || win.syncSaid
            ToolTip.visible: hovered && bad
            ToolTip.delay: win.tipDelay
            ToolTip.text: win.syncError
            Layout.fillWidth: true
            onClicked: win.sync(true)
        }
        NavItem { visible: shell.updated; text: shell.restarts ? qsTr("Restart for the update") : qsTr("Quit for the update"); name: "restart_alt"; Layout.fillWidth: true; onClicked: win.restart() }
        NavItem { text: qsTr("Settings"); name: win.settingsOpen ? "settings_fill" : "settings"; current: win.settingsOpen; Layout.fillWidth: true; onClicked: win.openSettings() }
    }

    // Every "ToolTip.text" shares one tooltip: dress it in the accent colour, as in Suzune.
    Item {
        id: tipStyle
        readonly property ToolTip shared: ToolTip.toolTip
        Component.onCompleted: {
            const popup = shared.background.parent // the item that moves with the tooltip: both parts live in it
            shared.background = tipBack.createObject(popup)
            shared.contentItem = tipText.createObject(popup)
        }
        Component { id: tipBack; Rectangle { implicitHeight: 32; radius: 8; color: win.m3.primary } }
        Component {
            id: tipText
            Text {
                text: tipStyle.shared.text
                font.family: win.font.family
                font.pixelSize: win.sp(12)
                font.weight: Font.Medium
                color: win.m3.primaryInk
                wrapMode: Text.WordWrap
                verticalAlignment: Text.AlignVCenter
            }
        }
    }

    // The tagline, penned letter by letter; after a while the letters drift off the same way
    // and the next line is written. Every Tagline shows this one state.
    QtObject {
        id: quill
        readonly property var lines: [
            // Victorian-flavoured phrases (no full stops: taglines, not sentences)
            qsTr("Thy thoughts, most finely penned"),
            qsTr("A quiet page for a restless mind"),
            qsTr("Every fancy, faithfully kept"),
            qsTr("Pray, set down thy musings here"),
            qsTr("Naught shall be forgotten, I daresay"),
            qsTr("Ink most obliging, paper most serene"),
            qsTr("A most tranquil contrivance, upon my word")
        ]
        property int index: 0
        readonly property string line: lines[index]
        readonly property int trail: 6 // letters on the move at once
        readonly property int span: Math.max(...lines.map(l => l.length)) + trail
        property real pen: 0           // how far along the line it is, in letters
        property bool leaving: false
        // 0 = not written yet (or gone again), 1 = in place
        function ink(i) {
            const p = Math.max(0, Math.min(1, (pen - i) / trail)), e = p * p * (3 - 2 * p)
            return leaving ? 1 - e : e
        }
    }
    SequentialAnimation {
        running: win.visible && Qt.application.state === Qt.ApplicationActive && (win.wide || drawer.visible || win.settingsOpen) // only while one is on show
        loops: Animation.Infinite
        ScriptAction { script: { quill.pen = 0; quill.leaving = false } }
        NumberAnimation { target: quill; property: "pen"; from: 0; to: quill.span; duration: quill.span * 38 } // 38 ms a letter
        PauseAnimation { duration: 6000 }
        ScriptAction { script: { quill.pen = 0; quill.leaving = true } }
        NumberAnimation { target: quill; property: "pen"; from: 0; to: quill.span; duration: quill.span * 16 }
        ScriptAction { script: { quill.pen = 0; quill.index = (quill.index + 1) % quill.lines.length; quill.leaving = false } }
    }

    // ------------------------------------------------------------ layout
    Drawer {
        id: drawer
        width: Math.min(win.width * 0.85, win.sp(320))
        height: win.height
        interactive: !win.wide && !(win.narrow && win.open)
        Material.background: win.m3.surfaceContainerLow
        Loader {
            anchors.fill: parent
            anchors.margins: 12
            active: !win.wide
            sourceComponent: Sidebar {}
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            visible: win.wide
            Layout.preferredWidth: win.sp(256)
            Layout.fillHeight: true
            color: win.m3.surfaceContainerLow
            Loader { anchors.fill: parent; anchors.margins: 12; active: win.wide; sourceComponent: Sidebar {} }
        }

        // ---- settings: a page of cards, as in Suzune
        Item {
            id: settingsPane
            visible: win.settingsOpen
            Layout.fillWidth: true
            Layout.fillHeight: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 0
                RowLayout {
                    Layout.margins: 8
                    Layout.bottomMargin: 0
                    spacing: 0
                    IconButton { name: "arrow_back"; tip: qsTr("Back"); visible: !win.wide; onClicked: win.settingsOpen = false }
                    Label {
                        text: qsTr("Settings")
                        font.pixelSize: win.sp(20)
                        Layout.preferredHeight: win.sp(48)
                        Layout.leftMargin: win.wide ? 16 : 8
                        verticalAlignment: Text.AlignVCenter
                        Accessible.role: Accessible.Heading
                    }
                }
                Flickable {
                    id: page
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    contentHeight: options.implicitHeight + 24
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ThinBar {}
                    ColumnLayout {
                        id: options
                        readonly property real room: width - 32 // inside a card
                        x: 16
                        width: page.width - 32
                        spacing: 12
                        SectionLabel { name: "palette"; text: qsTr("Appearance") }
                        Card {
                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 20
                                SettingRow {
                                    title: qsTr("Language")
                                    ComboBox {
                                        width: Math.min(win.sp(280), options.room)
                                        textRole: "label"
                                        valueRole: "code"
                                        model: [{label: qsTr("Same as the system"), code: "system"}, {label: "English", code: "en"}, {label: "Bahasa Indonesia", code: "id"},
                                                {label: "日本語", code: "ja"}, {label: "简体中文", code: "zh_CN"}, {label: "繁體中文", code: "zh_HK"}, {label: "繁體中文（台灣）", code: "zh_TW"}]
                                        currentIndex: Math.max(0, model.findIndex(l => l.code === shell.language))
                                        onActivated: shell.language = currentValue
                                    }
                                }
                                SettingRow {
                                    title: qsTr("Font")
                                    subtitle: shell.systemFont ? qsTr("Using your system font (%1).").arg(shell.systemFontFamily)
                                                               : qsTr("Roboto, the Material default.")
                                    Segmented {
                                        options: [qsTr("Roboto"), qsTr("System")]
                                        tips: [qsTr("The font that comes with Qroku"), qsTr("The font your system uses")]
                                        current: shell.systemFont ? 1 : 0
                                        onPicked: (i) => shell.systemFont = i === 1
                                    }
                                }
                                SettingRow {
                                    title: qsTr("File chooser")
                                    visible: Qt.platform.os !== "android" && Qt.platform.os !== "windows" // Qroku's own knows no drive letters
                                    subtitle: look.fileChooser === "qroku" ? qsTr("Qroku's own dialog, matching the app's look.") : qsTr("Your desktop's own dialog.")
                                    Segmented {
                                        options: [qsTr("System"), "Qroku"]
                                        current: look.fileChooser === "qroku" ? 1 : 0
                                        onPicked: (i) => look.fileChooser = i === 1 ? "qroku" : "system"
                                    }
                                }
                                SettingRow {
                                    title: qsTr("Theme")
                                    subtitle: win.desktopColors ? qsTr("Uses your desktop's colour scheme: background, text and accent.")
                                            : look.theme === "system" ? qsTr("Follows your system's light or dark setting.")
                                                                      : qsTr("Colours are built from the accent below.")
                                    Segmented {
                                        // A phone has no desktop colour scheme.
                                        readonly property int first: Qt.platform.os === "android" ? 1 : 0
                                        readonly property var values: ["desktop", "system", "light", "dark"].slice(first)
                                        fill: win.narrow
                                        width: fill ? options.room : implicitWidth
                                        options: [fill ? qsTr("Desktop") : qsTr("Desktop colours"), qsTr("System"), qsTr("Light"), qsTr("Dark")].slice(first)
                                        tips: [qsTr("Uses your desktop's colour scheme: background, text and accent."),
                                               qsTr("Follows your system's light or dark setting."), qsTr("Always light"), qsTr("Always dark")].slice(first)
                                        current: values.indexOf(look.theme)
                                        onPicked: (i) => look.theme = values[i]
                                    }
                                }
                                ColumnLayout {
                                    visible: !win.desktopColors // it has its own
                                    Layout.fillWidth: true
                                    spacing: 10
                                    Label { text: qsTr("Accent colour"); font.pixelSize: win.sp(16) }
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.WordWrap
                                        text: qsTr("The whole palette follows its hue; brightness is tuned for readable contrast.")
                                        color: win.m3.surfaceVariantInk
                                        font.pixelSize: win.sp(12)
                                    }
                                    Flow {
                                        Layout.fillWidth: true
                                        spacing: 10
                                        // "system" = the desktop accent; the rest are hues (stored as colours).
                                        Repeater {
                                            id: swatches
                                            model: ["system", 143, 175, 205, 230, 262, 295, 330, 355, 22, 45]
                                            readonly property var names: ({143: qsTr("Green"), 175: qsTr("Teal"), 205: qsTr("Light blue"), 230: qsTr("Blue"),
                                                262: qsTr("Violet"), 295: qsTr("Purple"), 330: qsTr("Pink"), 355: qsTr("Red"), 22: qsTr("Orange"), 45: qsTr("Yellow")})
                                            delegate: AbstractButton {
                                                id: sw
                                                required property var modelData
                                                readonly property bool isSystem: modelData === "system"
                                                readonly property color swatch: isSystem ? sysPalette.highlight : Qt.hsla(modelData / 360, 0.5, 0.7, 1)
                                                readonly property bool picked: isSystem ? look.accent === "system"
                                                    : look.accent !== "system" && Math.abs(Qt.color(look.accent).hslHue * 360 - modelData) < 1
                                                // Same 48 px row height as the Material "Custom…" button (36 px + insets),
                                                // so the circles and the button share a centre line in the Flow.
                                                implicitWidth: win.sp(36); implicitHeight: win.sp(36) + 12
                                                topInset: 6; bottomInset: 6
                                                onClicked: look.accent = isSystem ? "system" : String(swatch)
                                                ToolTip.visible: hovered
                                                ToolTip.delay: win.tipDelay
                                                ToolTip.text: isSystem ? qsTr("System accent") : swatches.names[modelData]
                                                Accessible.role: Accessible.RadioButton
                                                Accessible.name: ToolTip.text
                                                Accessible.checkable: true
                                                Accessible.checked: picked
                                                contentItem: Item {}
                                                background: Rectangle {
                                                    radius: width / 2
                                                    color: sw.swatch
                                                    border.color: sw.picked ? win.m3.surfaceInk : (sw.isSystem ? win.m3.outline : "transparent")
                                                    border.width: sw.picked ? 3 : 1
                                                    FocusRing { control: sw; anchors.margins: -4 }
                                                    Label { // marks the desktop-accent swatch
                                                        anchors.centerIn: parent
                                                        visible: sw.isSystem
                                                        text: "A"
                                                        font.pixelSize: win.sp(14)
                                                        font.weight: Font.Bold
                                                        color: sw.swatch.hslLightness > 0.6 ? "#000000" : "#FFFFFF"
                                                    }
                                                }
                                            }
                                        }
                                        ActionButton {
                                            kind: "outline"
                                            text: qsTr("Custom…")
                                            tip: qsTr("Pick any accent colour")
                                            onClicked: { accentDialog.selectedColor = win.seed; accentDialog.open() }
                                        }
                                    }
                                    ColorDialog {
                                        id: accentDialog
                                        title: qsTr("Accent colour")
                                        onAccepted: look.accent = String(selectedColor)
                                    }
                                }
                            }
                        }
                        SectionLabel { name: "desktop_windows"; text: qsTr("Window"); visible: trayCard.visible }
                        Card {
                            id: trayCard
                            visible: Qt.platform.os !== "android"
                            SettingRow {
                                width: parent.width
                                title: qsTr("Keep running in the system tray")
                                subtitle: shell.trayAvailable ? qsTr("Closing the window keeps Qroku at hand in the tray.")
                                                              : qsTr("No system tray found on this desktop.")
                                Switch { enabled: shell.trayAvailable; checked: shell.tray; onToggled: shell.tray = checked; Accessible.name: qsTr("Keep running in the system tray") }
                            }
                        }
                        SectionLabel { name: "edit"; text: qsTr("Editor") }
                        Card {
                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 20
                                SettingRow {
                                    title: qsTr("Text size")
                                    SpinBox { from: 10; to: 32; value: look.editorSize; onValueModified: look.editorSize = value }
                                }
                                SettingRow {
                                    title: qsTr("Text width")
                                    subtitle: qsTr("Long lines are hard to read in a wide window.")
                                    ComboBox {
                                        readonly property var widths: [0, 560, 720, 960]
                                        model: [qsTr("Full"), qsTr("Narrow"), qsTr("Medium"), qsTr("Wide")]
                                        currentIndex: Math.max(0, widths.indexOf(look.editorWidth))
                                        onActivated: (i) => look.editorWidth = widths[i]
                                    }
                                }
                                SettingRow {
                                    title: qsTr("Monospace font for Markdown")
                                    Switch { checked: look.editorMono; onToggled: look.editorMono = checked }
                                }
                                SettingRow {
                                    visible: !win.phone
                                    title: qsTr("Line numbers")
                                    subtitle: qsTr("Beside the text, in Markdown.")
                                    Switch { checked: look.lineNumbers; onToggled: look.lineNumbers = checked; Accessible.name: qsTr("Line numbers") }
                                }
                                SettingRow {
                                    visible: !win.phone
                                    title: qsTr("Keyboard shortcuts")
                                    subtitle: qsTr("F1 shows them anywhere.")
                                    ActionButton { kind: "outline"; text: qsTr("Show…"); onClicked: keysDialog.show(false) }
                                }
                                SettingRow {
                                    visible: !win.phone
                                    title: qsTr("Vi keys")
                                    subtitle: qsTr("Normal, insert and visual mode, in Markdown. If you do not know Vi, leave it off.")
                                    Switch { checked: look.viKeys; onToggled: look.viKeys = checked; Accessible.name: qsTr("Vi keys") }
                                }
                                SettingRow {
                                    title: qsTr("Close brackets and quotation marks")
                                    subtitle: qsTr("Typing one adds its other half. In Markdown.")
                                    Switch { checked: look.autoPair; onToggled: look.autoPair = checked }
                                }
                                SettingRow {
                                    visible: !win.phone
                                    title: qsTr("Check the spelling")
                                    subtitle: !win.dictionaries.length ? qsTr("No dictionaries found. On Linux they come with Hunspell, in your system's packages.")
                                            : !win.spellingIn.length ? qsTr("Choose the languages you write in.")
                                            : win.dictionaries.filter(d => win.spellingIn.includes(d.id)).map(d => d.name).join(", ")
                                    Row {
                                        spacing: 8
                                        ActionButton { text: qsTr("Languages…"); kind: "outline"; anchors.verticalCenter: parent.verticalCenter; visible: look.spelling && win.dictionaries.length > 0; onClicked: spellingDialog.open() }
                                        Switch { enabled: win.dictionaries.length > 0; anchors.verticalCenter: parent.verticalCenter; checked: look.spelling && enabled; onToggled: look.spelling = checked; Accessible.name: qsTr("Check the spelling") }
                                    }
                                }
                            }
                        }
                        SectionLabel { name: "image"; text: qsTr("Pictures"); visible: !win.phone }
                        Card {
                            visible: !win.phone
                            SettingRow {
                                width: parent.width
                                title: qsTr("Find text in pictures")
                                subtitle: !win.readers.length ? (Qt.platform.os === "windows" ? qsTr("Needs a language with text recognition, from the language settings of Windows.") : qsTr("Needs Tesseract and its data for your language, from your system's packages."))
                                        : store.unread ? qsTr("Reading: %1 to go").arg(store.unread)
                                        : qsTr("The search finds what is written in photos, screenshots and whiteboards. They are read on this device, in the background.")
                                Row {
                                    spacing: 8
                                    ActionButton { text: qsTr("Languages…"); kind: "outline"; anchors.verticalCenter: parent.verticalCenter; visible: pictureSet.read && win.readers.length > 1; onClicked: readingDialog.open() }
                                    Switch { enabled: win.readers.length > 0; anchors.verticalCenter: parent.verticalCenter; checked: pictureSet.read && enabled; onToggled: pictureSet.read = checked; Accessible.name: qsTr("Find text in pictures") }
                                }
                            }
                        }
                        SectionLabel { name: "draw"; text: qsTr("Whiteboard") }
                        Card {
                            SettingRow {
                                width: parent.width
                                title: qsTr("Whiteboards")
                                subtitle: qsTr("Draw, write and stick notes on endless paper inside a note. Switched off, the ones you have stay as pictures.")
                                Switch { checked: look.whiteboards; onToggled: look.whiteboards = checked; Accessible.name: qsTr("Whiteboards") }
                            }
                        }
                        SectionLabel { name: "sync"; text: qsTr("Synchronisation") }
                        Card {
                                                        ColumnLayout {
                                anchors.fill: parent
                                spacing: 20
                                SettingRow {
                                    title: syncSet.folder ? win.syncName : qsTr("Synchronise with")
                                    subtitle: win.onOneDrive || win.onDropbox ? win.driveFolder + "\n" + (win.onDropbox ? store.dropbox : store.oneDrive)
                                            : win.onServer ? (win.syncName === "Joplin Cloud" ? "" : decodeURI(syncSet.folder.slice(7)) + "\n") + store.serverUser()
                                            : win.onS3 ? decodeURI(syncSet.folder.slice(3))
                                            : win.onWebDav ? decodeURI(syncSet.folder.slice(7)) + "\n" + store.webDavUser()
                                            : syncSet.folder ? shell.toPath(syncSet.folder)
                                            : qsTr("A place that Joplin and other devices use too. The notes on both sides are merged.")
                                    Row {
                                        spacing: 8
                                        ActionButton { visible: syncSet.folder !== ""; kind: "outline"; text: qsTr("Stop"); enabled: !win.syncing; onClicked: win.stopSync() }
                                        ActionButton {
                                            id: targetButton
                                            text: qsTr("Choose…")
                                            enabled: store.ready && !store.busy
                                            onClicked: targetMenu.popup(this, 0, height)
                                            FitMenu {
                                                id: targetMenu
                                                Action { text: "OneDrive…"; visible: store.canSignIn; onTriggered: win.chooseOneDrive() }
                                                Action { text: "Dropbox…"; visible: store.canSignIn; onTriggered: win.chooseDropbox() }
                                                Action { text: "Nextcloud…"; onTriggered: webDavDialog.show(true) }
                                                Action { text: "WebDAV…"; onTriggered: webDavDialog.show(false) }
                                                Action { text: "S3…"; onTriggered: s3Dialog.show() }
                                                Action { text: "Joplin Cloud…"; visible: store.canSignIn; onTriggered: win.signIn("cloud") }
                                                Action { text: "Joplin Server…"; onTriggered: serverDialog.show() }
                                                Action { text: qsTr("Folder…"); visible: !win.phone; onTriggered: win.chooseSyncFolder() }
                                            }
                                        }
                                    }
                                }
                                SettingRow {
                                    visible: syncSet.folder !== ""
                                    title: win.syncing ? qsTr("Synchronising…") : win.syncError ? qsTr("Not synchronised") : qsTr("Synchronised")
                                    subtitle: win.syncError || (syncSet.last ? qsTr("Last time: %1").arg(new Date(syncSet.last).toLocaleString(Qt.locale(), Locale.ShortFormat)) + ". " : "") + qsTr("Runs after every change and every 5 minutes.")
                                    ActionButton { text: qsTr("Synchronise"); enabled: store.ready && !store.busy; onClicked: win.sync(true) }
                                }
                                SettingRow {
                                    visible: win.phone && syncSet.folder !== ""
                                    title: qsTr("With Qroku closed")
                                    subtitle: qsTr("Android chooses the moment, and waits longer to save the battery.")
                                    ComboBox {
                                        readonly property var every: [0, 15, 30, 60, 180]
                                        model: [qsTr("Never"), qsTr("Every 15 minutes"), qsTr("Every 30 minutes"), qsTr("Every hour"), qsTr("Every 3 hours")]
                                        width: Math.min(win.sp(220), options.room)
                                        currentIndex: Math.max(0, every.indexOf(syncSet.minutes))
                                        onActivated: (i) => syncSet.minutes = every[i]
                                    }
                                }
                                SettingRow {
                                    visible: win.phone && syncSet.folder !== "" && syncSet.minutes > 0
                                    title: qsTr("Only over Wi-Fi with Qroku closed")
                                    Switch { checked: syncSet.wifi; onToggled: syncSet.wifi = checked }
                                }
                                SettingRow {
                                    visible: syncSet.folder !== ""
                                    title: qsTr("End-to-end encryption")
                                    subtitle: (syncSet.encrypted ? qsTr("On: only your devices can read what is on the target.") : qsTr("Off: whoever gets at the target can read the notes. The same encryption as in Joplin."))
                                            + (win.unreadable ? "\n" + qsTr("Cannot be decrypted here: %1. They stay as they are.").arg(win.unreadable) : "")
                                    ActionButton {
                                        kind: "outline"
                                        text: syncSet.encrypted ? qsTr("Switch off…") : qsTr("Switch on…")
                                        enabled: store.ready && !store.busy
                                        onClicked: {
                                            if (!syncSet.encrypted) passwordDialog.show(true)
                                            else confirm.ask(qsTr("Switch encryption off?"), qsTr("All notes are sent again, readable for whoever gets at the target. Switch it off on your other devices too, one after the other."), qsTr("Switch off"), () => win.encrypt("off"))
                                        }
                                    }
                                }
                            }
                        }
                        SectionLabel { name: "content_cut"; text: qsTr("Web clipper"); visible: !win.phone }
                        Card {
                            visible: !win.phone
                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 20
                                SettingRow {
                                    title: qsTr("Save web pages from the browser")
                                    subtitle: !clipper.on ? qsTr("With Joplin's own browser extension. Qroku has to be open or in the tray.")
                                            : !clipper.port ? qsTr("Not working: other programs use all the addresses for it.")
                                            : clipper.second ? qsTr("Another program is found first, most likely Joplin. Close it, or switch its web clipper off, and then switch this off and on.")
                                            : qsTr("Ready. Open a page and click the extension in the browser.")
                                    Switch { checked: clipper.on; onToggled: clipSet.on = checked }
                                }
                                SettingRow {
                                    visible: clipper.on
                                    title: qsTr("The extension")
                                    subtitle: qsTr("“Joplin Web Clipper”, by the makers of Joplin. Qroku asks you when it connects for the first time.")
                                    Row {
                                        spacing: 8
                                        ActionButton { kind: "outline"; text: "Firefox"; onClicked: Qt.openUrlExternally("https://addons.mozilla.org/firefox/addon/joplin-web-clipper/") }
                                        ActionButton { kind: "outline"; text: "Chrome"; onClicked: Qt.openUrlExternally("https://chromewebstore.google.com/detail/joplin-web-clipper/alofnhikmmkdbbbgpnglcpdollgjjfek") }
                                    }
                                }
                                SettingRow {
                                    visible: clipper.trusting
                                    title: qsTr("Allowed browsers")
                                    subtitle: qsTr("They can see the names of your notebooks and tags, and add notes.")
                                    ActionButton { kind: "outline"; text: qsTr("Forget"); onClicked: { clipper.forget(); win.toast(qsTr("Browsers have to ask again")) } }
                                }
                            }
                        }
                        SectionLabel { name: "smart_toy"; text: qsTr("AI apps"); visible: !win.phone }
                        Card {
                            visible: !win.phone
                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 20
                                SettingRow {
                                    title: qsTr("Let AI apps use the notes")
                                    subtitle: aiSet.on ? qsTr("Over MCP, for Claude, Cursor, VS Code and others. Only an app that you set up yourself gets in. What it reads goes to the company behind its AI.")
                                            : qsTr("Off: no AI app gets in, and nothing of it runs.")
                                    Switch { checked: aiSet.on; onToggled: aiSet.on = checked }
                                }
                                SettingRow {
                                    visible: aiSet.on
                                    title: qsTr("Let them write too")
                                    subtitle: qsTr("New notes, changes, and moving to the trash. The history keeps the versions before. Start the AI app anew after a change here.")
                                    Switch { checked: aiSet.write; onToggled: aiSet.write = checked }
                                }
                                SettingRow {
                                    visible: aiSet.on
                                    title: qsTr("Set up an AI app")
                                    subtitle: qsTr("Paste the configuration into the app's MCP settings, or run the command for Claude Code in a terminal.")
                                    Row {
                                        spacing: 8
                                        ActionButton { kind: "outline"; text: qsTr("Configuration"); onClicked: { shell.copy(JSON.stringify({mcpServers: {qroku: {command: shell.aiCommand[0], args: shell.aiCommand.slice(1)}}}, null, 2)); win.toast(qsTr("Copied")) } }
                                        ActionButton { kind: "outline"; text: "Claude Code"; onClicked: { shell.copy("claude mcp add --scope user qroku -- " + shell.aiCommand.map(a => /[^\w\/.:-]/.test(a) ? '"' + a + '"' : a).join(" ")); win.toast(qsTr("Copied")) } }
                                    }
                                }
                            }
                        }
                        SectionLabel { name: "drive_file_move"; text: qsTr("Import and export") }
                        Card {
                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 20
                                SettingRow {
                                    title: qsTr("Import")
                                    subtitle: win.phone ? qsTr("From Joplin (JEX), Evernote (ENEX), Markdown, HTML or plain text.")
                                                    : qsTr("From Joplin (JEX or RAW), Evernote (ENEX), Obsidian, Markdown with or without front matter, HTML or plain text. A folder's subfolders become notebooks.")
                                    Row {
                                        spacing: 8
                                        ActionButton { text: qsTr("File…"); enabled: store.ready && !store.busy; onClicked: win.importFrom("open") }
                                        ActionButton { text: qsTr("Folder…"); visible: !win.phone; enabled: store.ready && !store.busy; onClicked: win.importFrom("folder") }
                                    }
                                }
                                SettingRow {
                                    title: qsTr("Export everything")
                                    subtitle: (exportFormat.currentValue === "jex" ? qsTr("All of it in one file, for Joplin or to keep safe.") : qsTr("Goes to a new folder in the one you choose."))
                                              + " " + qsTr("The trash is left out.") + (win.phone ? "" : " " + qsTr("A single note: its ⋮ menu."))
                                    Row {
                                        spacing: 8
                                        ComboBox {
                                            id: exportFormat
                                            visible: !win.phone
                                            width: win.sp(win.narrow ? 184 : 220)
                                            anchors.verticalCenter: parent.verticalCenter
                                            textRole: "label"
                                            valueRole: "code"
                                            Accessible.name: qsTr("Format")
                                            model: [{label: "PDF", code: "pdf"}, {label: "HTML", code: "html"}, {label: "Markdown", code: "md"}, {label: "Markdown + front matter", code: "frontmatter"},
                                                    {label: "JEX (Joplin)", code: "jex"}, {label: "RAW (Joplin)", code: "raw"}]
                                            Component.onCompleted: if (win.phone) currentIndex = 4
                                        }
                                        ActionButton { text: qsTr("Export…"); anchors.verticalCenter: parent.verticalCenter; enabled: store.ready && !store.busy; onClicked: win.exportAll(exportFormat.currentValue) }
                                    }
                                }
                            }
                        }
                        SectionLabel { name: "info"; text: qsTr("About") }
                        Card { // as in Suzune: everything centred
                            ColumnLayout {
                                anchors { left: parent.left; right: parent.right }
                                spacing: 6
                                Image { Layout.alignment: Qt.AlignHCenter; Layout.topMargin: 8; source: "data/qroku.svg"; sourceSize: Qt.size(win.sp(96), win.sp(96)) }
                                Label { Layout.alignment: Qt.AlignHCenter; Layout.topMargin: 6; text: "Qroku Calmnote"; font.pixelSize: win.sp(28); font.weight: Font.DemiBold }
                                Tagline { Layout.alignment: Qt.AlignHCenter; font.pixelSize: win.sp(15) }
                                Rectangle {
                                    Layout.alignment: Qt.AlignHCenter
                                    Layout.topMargin: 6
                                    implicitWidth: versionLabel.implicitWidth + 24
                                    implicitHeight: win.sp(28)
                                    radius: height / 2
                                    color: win.m3.secondaryContainer
                                    Label { id: versionLabel; anchors.centerIn: parent; text: qsTr("Version %1").arg(Application.version); color: win.m3.secondaryContainerInk; font.pixelSize: win.sp(13); font.weight: Font.Medium }
                                }
                                Label {
                                    Layout.fillWidth: true
                                    Layout.topMargin: 8
                                    Layout.leftMargin: 24
                                    Layout.rightMargin: 24
                                    horizontalAlignment: Text.AlignHCenter
                                    wrapMode: Text.WordWrap
                                    text: qsTr("A notes app for desktop and mobile: Markdown, rich text and whiteboards, synchronised together with Joplin.")
                                    color: win.m3.surfaceVariantInk
                                    font.pixelSize: win.sp(14)
                                }
                                Label { Layout.alignment: Qt.AlignHCenter; Layout.topMargin: 4; text: qsTr("Developed by <b>%1</b>").arg("Anifyuli"); textFormat: Text.StyledText; font.pixelSize: win.sp(14) }
                                Label { Layout.alignment: Qt.AlignHCenter; Layout.bottomMargin: 8; text: qsTr("Built with Qt %1").arg(shell.techStack[0].version); color: win.m3.surfaceVariantInk; font.pixelSize: win.sp(12) }
                                ActionButton {
                                    Layout.alignment: Qt.AlignHCenter
                                    Layout.bottomMargin: 8
                                    kind: "outline"
                                    text: "GitHub"
                                    icon.source: "data/icons/github.svg"
                                    tip: "github.com/Anifyuli/qroku"
                                    onClicked: Qt.openUrlExternally("https://github.com/Anifyuli/qroku")
                                }
                            }
                        }
                        SectionLabel { name: "hard_drive"; text: qsTr("System") }
                        Card {
                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 16
                                SettingRow { visible: !win.phone; title: qsTr("Notes on this device"); subtitle: shell.notesFolder }
                                SettingRow {
                                    title: qsTr("Technical details")
                                    subtitle: qsTr("Versions of Qt, OpenSSL, the compiler and your system, to paste into a bug report.")
                                    ActionButton {
                                        kind: "outline"
                                        text: qsTr("Copy")
                                        tip: qsTr("Copy the versions to the clipboard")
                                        onClicked: {
                                            shell.copy(["Qroku Calmnote " + Application.version].concat(shell.techStack.map(i => i.name + ": " + i.version)).join("\n"))
                                            win.toast(qsTr("Technical details copied"))
                                        }
                                    }
                                }
                            }
                        }
                        SectionLabel { name: "star"; text: qsTr("Credits") }
                        Card {
                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 16
                                SettingRow { title: qsTr("Inspired by"); subtitle: qsTr("Joplin, whose notes and synchronisation Qroku shares. Qroku is not part of the Joplin project.") }
                                SettingRow { title: qsTr("Icons"); subtitle: qsTr("Material Symbols by Google — Apache License 2.0") }
                                SettingRow { title: qsTr("3D emoji"); subtitle: qsTr("Fluent Emoji by Microsoft — MIT License") }
                                SettingRow { title: qsTr("Diagrams"); subtitle: "beautiful-mermaid — MIT, elkjs — GPL-3.0-or-later" }
                                SettingRow { title: qsTr("Font"); subtitle: qsTr("Roboto — SIL Open Font License 1.1") }
                                SettingRow { title: qsTr("License"); subtitle: "GPL-3.0-or-later" }
                            }
                        }
                    }
                }
            }
        }

        // ---- list of notes
        Item {
            id: listPane
            visible: !win.settingsOpen && (!win.narrow || !win.open)
            Layout.fillWidth: win.narrow
            Layout.preferredWidth: win.sp(320)
            Layout.fillHeight: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 0
                RowLayout {
                    visible: win.choosing
                    Layout.margins: 8
                    Layout.bottomMargin: 0
                    spacing: 0
                    IconButton { name: "close"; tip: qsTr("Choose none"); onClicked: win.chosen = [] }
                    Label {
                        text: win.chosen.length
                        font.pixelSize: win.sp(20)
                        Layout.fillWidth: true
                        Layout.leftMargin: 8
                        Accessible.role: Accessible.Heading
                        Accessible.name: qsTr("Chosen: %1").arg(text)
                    }
                    IconButton { name: "select_all"; tip: qsTr("Choose all"); onClicked: win.chosen = win.notes.map(n => n.id) }
                    IconButton { visible: !win.inTrash; name: "drive_file_move"; tip: qsTr("Move to a notebook…"); onClicked: if (win.flush()) moveDialog.show(null, win.chosen) }
                    IconButton { visible: !win.inTrash; name: "delete"; tip: qsTr("Move to the trash"); onClicked: win.trashChosen() }
                    IconButton { name: "more_vert"; tip: qsTr("More"); onClicked: chosenMenu.popup(this, width - chosenMenu.width, height) }
                }
                FitMenu {
                    id: chosenMenu
                    Action { visible: !win.inTrash; text: qsTr("Move to a notebook…"); name: "drive_file_move"; onTriggered: if (win.flush()) moveDialog.show(null, win.chosen) }
                    Action { visible: !win.inTrash; text: qsTr("Tags…"); name: "sell"; onTriggered: tagDialog.show(win.chosen) }
                    Group { visible: !win.inTrash }
                    Repeater {
                        model: win.phone ? [["jex", "JEX"]] : [["pdf", "PDF"], ["html", "HTML"], ["md", "Markdown"], ["jex", "JEX"]] // a phone gives files, not folders
                        Action {
                            required property var modelData
                            visible: !win.inTrash
                            enabled: !store.busy
                            text: qsTr("Export as %1…").arg(modelData[1])
                            name: "download"
                            onTriggered: win.exportAll(modelData[0], win.chosen)
                        }
                    }
                    Group { visible: !win.inTrash }
                    Action { visible: !win.inTrash; text: qsTr("Move to the trash"); name: "delete"; onTriggered: win.trashChosen() }
                    Action { visible: win.inTrash; text: qsTr("Restore"); name: "restore_from_trash"; onTriggered: if (store.restoreNotes(win.chosen)) { win.chosen = []; win.refreshNote() } }
                    Action { visible: win.inTrash; text: qsTr("Delete for good…"); name: "delete_forever"; onTriggered: win.deleteChosen() }
                }
                RowLayout {
                    visible: !win.choosing
                    Layout.margins: 8
                    Layout.bottomMargin: 0
                    spacing: 0
                    IconButton { name: "menu"; tip: qsTr("Notebooks"); visible: !win.wide; onClicked: drawer.open() }
                    Label {
                        text: win.viewTitle
                        font.pixelSize: win.sp(20)
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                        Layout.leftMargin: 8
                        Accessible.role: Accessible.Heading
                    }
                    IconButton {
                        name: "delete_forever"
                        tip: qsTr("Empty the trash")
                        visible: win.view === "trash" && !search.text && win.notes.length > 0
                        onClicked: confirm.ask(qsTr("Empty the trash?"), qsTr("Its notes and notebooks are gone for good."), qsTr("Empty"),
                                               () => { if (win.note.trashed) win.leave(); store.emptyTrash() })
                    }
                    IconButton {
                        name: "sort"
                        tip: qsTr("Sort")
                        onClicked: sortMenu.popup(this, 0, height)
                        FitMenu {
                            id: sortMenu
                            Repeater {
                                model: [["updated", qsTr("Last changed")], ["created", qsTr("Newest")], ["title", qsTr("Title")]]
                                Action {
                                    required property var modelData
                                    text: modelData[1]
                                    checkable: true
                                    checked: look.sort === modelData[0]
                                    onTriggered: { look.sort = modelData[0]; win.reload() }
                                }
                            }
                        }
                    }
                }
                TextField {
                    id: search
                    Layout.fillWidth: true
                    Layout.margins: 12
                    Layout.topMargin: 4
                    implicitHeight: win.sp(48)
                    leftPadding: win.sp(48)
                    rightPadding: win.sp(48)
                    inputMethodHints: Qt.ImhNoPredictiveText
                    Accessible.name: qsTr("Search all notes")
                    onTextChanged: searchTimer.restart()
                    Keys.onEscapePressed: clear()
                    Timer { id: searchTimer; interval: 150; onTriggered: win.reload() }
                    background: Rectangle {
                        radius: height / 2
                        color: win.m3.surfaceContainerHigh
                        border { width: search.activeFocus ? 2 : 0; color: win.m3.primary }
                    }
                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        x: parent.leftPadding
                        text: parent.Accessible.name
                        color: win.m3.surfaceVariantInk
                        visible: !parent.text && !parent.preeditText
                    }
                    IconImage {
                        anchors.verticalCenter: parent.verticalCenter
                        x: win.sp(14)
                        source: "data/icons/search.svg"
                        sourceSize: Qt.size(win.sp(22), win.sp(22))
                        color: win.m3.surfaceVariantInk
                    }
                    IconButton { anchors.right: parent.right; name: "close"; tip: qsTr("Clear"); visible: search.text; onClicked: search.clear() }
                }
                ListView {
                    id: noteList
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.leftMargin: 8
                    clip: true
                    spacing: 4
                    bottomMargin: win.sp(88) // clear of the button
                    model: win.notes
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ThinBar {}
                    delegate: ItemDelegate {
                        id: row
                        required property var modelData
                        readonly property bool current: modelData.id === win.note.id
                        readonly property bool picked: win.chosen.includes(modelData.id)
                        width: ListView.view.width - Math.max(8, win.gutter(ListView.view))
                        height: win.sp(64)
                        leftPadding: modelData.todo && !win.choosing ? 4 : 16
                        rightPadding: 16
                        topPadding: 0; bottomPadding: 0
                        focusPolicy: Qt.StrongFocus
                        Accessible.name: title.text
                        Accessible.checkable: win.choosing
                        Accessible.checked: picked
                        function menu() { if (!picked) { win.chosen = []; win.choose(modelData.id) } chosenMenu.popup() }
                        onClicked: {
                            const keys = shell.modifiers()
                            if (keys & Qt.ShiftModifier) win.chooseTo(modelData.id)
                            else if (win.choosing || keys & Qt.ControlModifier) win.choose(modelData.id)
                            else win.openNote(modelData.id)
                        }
                        onPressAndHold: win.choose(modelData.id)
                        TapHandler { acceptedButtons: Qt.RightButton; acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad; onTapped: row.menu() }
                        Keys.onMenuPressed: menu()
                        Keys.onPressed: (e) => {
                            if (e.matches(StandardKey.SelectAll)) win.chosen = win.notes.map(n => n.id)
                            else if (win.choosing && e.key === Qt.Key_Escape) win.chosen = []
                            else if (win.choosing && e.key === Qt.Key_Delete) { if (win.inTrash) win.deleteChosen(); else win.trashChosen() }
                            else return
                            e.accepted = true
                        }
                        background: Rectangle {
                            radius: 16
                            readonly property string own: row.modelData.style.card ?? ""
                            color: row.picked ? win.m3.primaryContainer : own ? win.tint(win.m3.surface, own, 0.42) : row.current ? win.m3.secondaryContainer : row.hovered ? win.alpha(win.m3.surfaceInk, 0.06) : "transparent"
                            border { width: own && row.current ? 2 : 0; color: win.m3.primary }
                            Rectangle { anchors.fill: parent; radius: 16; visible: parent.own && row.hovered; color: win.alpha(win.m3.surfaceInk, 0.06) }
                            FocusRing { control: row }
                        }
                        contentItem: RowLayout {
                            spacing: 4
                            Rectangle {
                                visible: win.choosing
                                implicitWidth: win.sp(22); implicitHeight: implicitWidth; radius: width / 2
                                color: row.picked ? win.m3.primary : "transparent"
                                border { width: row.picked ? 0 : 2; color: win.m3.outline }
                                Layout.rightMargin: 8
                                IconImage { anchors.centerIn: parent; visible: row.picked; source: "data/icons/check.svg"; sourceSize: Qt.size(win.sp(16), win.sp(16)); color: win.m3.primaryInk }
                            }
                            IconButton {
                                visible: row.modelData.todo && !win.choosing
                                name: row.modelData.done ? "check_box" : "check_box_outline_blank"
                                tip: row.modelData.done ? qsTr("Mark as not done") : qsTr("Mark as done")
                                enabled: win.view !== "trash" || search.text
                                onClicked: win.toggleDone(row.modelData.id, !row.modelData.done)
                            }
                            Marker { mark: row.modelData.style.icon ?? ""; size: win.sp(32); Layout.rightMargin: 8 }
                            ColumnLayout {
                                spacing: 2
                                Label {
                                    id: title
                                    text: row.modelData.title || qsTr("Untitled")
                                    textFormat: Text.PlainText
                                    font.pixelSize: win.sp(15)
                                    font.weight: Font.Medium
                                    font.strikeout: row.modelData.done
                                    opacity: row.modelData.done ? 0.6 : 1
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                                Label {
                                    visible: row.modelData.todo && !row.modelData.done && row.modelData.due > 0
                                    text: visible ? qsTr("Alarm: %1").arg(win.when(row.modelData.due)) : ""
                                    color: visible && row.modelData.due < Date.now() ? win.m3.error : win.m3.primary
                                    font.pixelSize: win.sp(12)
                                    font.weight: Font.Medium
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                                Label {
                                    readonly property string when: row.modelData.updated.toLocaleString(Qt.locale(), Locale.ShortFormat)
                                    text: win.view === "all" || win.view.startsWith("tag:") || search.text ? when + " · " + row.modelData.folder : when
                                    textFormat: Text.PlainText
                                    color: win.m3.surfaceVariantInk
                                    font.pixelSize: win.sp(12)
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                            }
                        }
                    }
                    Label {
                        anchors.centerIn: parent
                        width: parent.width - 32
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        visible: noteList.count === 0
                        color: win.m3.surfaceVariantInk
                        text: search.text ? qsTr("Nothing found") : win.view === "trash" ? qsTr("The trash is empty") : qsTr("No notes here yet")
                    }
                }
            }
            RoundButton {
                id: fab
                anchors { right: parent.right; bottom: parent.bottom; margins: 16 }
                visible: !win.choosing && (win.view !== "trash" || search.text)
                implicitWidth: win.sp(56); implicitHeight: win.sp(56)
                icon.source: "data/icons/add.svg"
                icon.color: win.m3.primaryContainerInk
                Accessible.name: qsTr("New")
                background: Rectangle {
                    radius: 16
                    color: win.m3.primaryContainer
                    Rectangle { anchors.fill: parent; radius: 16; color: win.m3.primaryContainerInk; opacity: fab.down ? 0.16 : fab.hovered ? 0.08 : 0 }
                    FocusRing { control: fab }
                }
                onClicked: addMenu.popup(fab, fab.width - addMenu.width, -addMenu.height - 8)
                FitMenu {
                    id: addMenu
                    Action { text: qsTr("New note"); name: "description"; onTriggered: win.create(false) }
                    Action { text: qsTr("New to-do"); name: "check_box"; onTriggered: win.create(true) }
                    Action { text: qsTr("New whiteboard"); name: "draw"; visible: look.whiteboards; onTriggered: win.createBoard() }
                }
            }
        }

        Rectangle { visible: !win.narrow && !win.settingsOpen; Layout.preferredWidth: 1; Layout.fillHeight: true; color: win.m3.outlineVariant }

        // ---- editor
        Item {
            id: editorPane
            visible: !win.settingsOpen && (!win.narrow || win.open)
            Layout.fillWidth: true
            Layout.fillHeight: true
            Paper { // the note's own ground
                id: ground
                anchors.fill: parent
                visible: win.open && (back || pattern) ? true : false
                back: win.style.back ?? ""
                pattern: win.style.pattern ?? ""
            }
            DropArea { // files from a file manager
                anchors.fill: parent
                enabled: win.open && !win.note.trashed && win.mode !== "view"
                keys: ["text/uri-list"]
                onDropped: (drop) => { for (const url of drop.urls) win.attachFile(url); drop.accept(Qt.CopyAction) }
            }
            Label {
                anchors.centerIn: parent
                visible: !win.open
                text: qsTr("Pick a note, or write a new one")
                color: win.m3.surfaceVariantInk
            }
            ColumnLayout {
                anchors.fill: parent
                spacing: 0
                visible: win.open
                RowLayout {
                    Layout.margins: 8
                    spacing: 0
                    IconButton { name: "arrow_back"; tip: qsTr("Back"); visible: win.narrow; onClicked: win.leave() }
                    IconButton {
                        visible: win.note.todo ?? false
                        enabled: !win.note.trashed
                        name: win.note.done ? "check_box" : "check_box_outline_blank"
                        tip: win.note.done ? qsTr("Mark as not done") : qsTr("Mark as done")
                        onClicked: win.toggleDone(win.note.id, !win.note.done)
                    }
                    AbstractButton { // the note's emoji; opens its look
                        visible: titleMark.mark !== ""
                        enabled: !win.note.trashed
                        implicitWidth: win.sp(48); implicitHeight: win.sp(48)
                        text: qsTr("Look of this note")
                        onClicked: styleDialog.open()
                        contentItem: Item { Marker { id: titleMark; anchors.centerIn: parent; mark: win.style.icon ?? ""; size: win.sp(36) } }
                    }
                    TextField {
                        id: titleField
                        Layout.fillWidth: true
                        font.pixelSize: win.sp(win.narrow ? 16 : 18)
                        font.weight: Font.Medium
                        leftPadding: 8
                        background: Item {}
                        readOnly: win.note.trashed ?? false
                        Accessible.name: qsTr("Title")
                        onTextChanged: { win.edited(); if (!activeFocus) cursorPosition = 0 }
                        onAccepted: win.writer.forceActiveFocus()
                        onActiveFocusChanged: if (!activeFocus) cursorPosition = 0 // a long title shows its start
                        Label {
                            anchors.verticalCenter: parent.verticalCenter
                            x: 8
                            text: qsTr("Title")
                            font: parent.font
                            color: win.m3.surfaceVariantInk
                            opacity: 0.6
                            visible: !parent.text && !parent.preeditText
                        }
                    }
                    IconButton {
                        name: "restore_from_trash"
                        tip: qsTr("Restore")
                        visible: win.note.trashed ?? false
                        onClicked: if (store.restoreNote(win.note.id)) { win.refreshNote(); win.toast(qsTr("Note restored")) }
                    }
                    IconButton {
                        name: "alarm"
                        visible: !win.narrow && win.note.todo && !win.note.trashed ? true : false
                        tip: win.note.due > 0 ? qsTr("Alarm: %1").arg(win.when(win.note.due)) : qsTr("Set an alarm")
                        icon.color: win.note.due > 0 ? win.m3.primary : win.m3.surfaceVariantInk
                        onClicked: alarmDialog.show()
                    }
                    ToolButton { // how the note is shown; each press goes on to the next way
                        id: modeButton
                        readonly property var kinds: ({edit: ["code", qsTr("Markdown"), qsTr("The Markdown source")],
                                                       rich: ["description", qsTr("Rich text"), qsTr("Formatted text, as in a word processor")],
                                                       split: ["vertical_split", qsTr("Side by side"), qsTr("Markdown with its preview")],
                                                       view: ["visibility", qsTr("Preview"), qsTr("Only read")]})
                        readonly property var kind: kinds[win.mode] ?? kinds.edit // the mode is still empty while the window is being made
                        readonly property color ink: win.m3.secondaryContainerInk
                        visible: !win.note.trashed
                        text: kind[1]
                        icon.source: "data/icons/" + kind[0] + ".svg"
                        icon.width: win.sp(18); icon.height: win.sp(18)
                        icon.color: ink
                        Material.foreground: ink
                        display: editorPane.width < win.sp(400) ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon // leave room for the title
                        font.pixelSize: win.sp(14)
                        font.weight: Font.Medium
                        spacing: 6
                        padding: 0; leftPadding: 12; rightPadding: 14
                        topInset: 4; bottomInset: 4 // a 40 px pill, 48 px to touch
                        implicitWidth: implicitContentWidth + leftPadding + rightPadding
                        implicitHeight: win.sp(48)
                        background: Rectangle {
                            radius: height / 2
                            color: win.m3.secondaryContainer
                            Rectangle { anchors.fill: parent; radius: parent.radius; color: win.alpha(modeButton.ink, modeButton.down ? 0.16 : modeButton.hovered || modeButton.visualFocus ? 0.08 : 0) }
                        }
                        Accessible.name: qsTr("Editor mode") + ": " + text
                        ToolTip.visible: hovered
                        ToolTip.delay: win.tipDelay
                        ToolTip.text: kind[2] + " (Ctrl+E)"
                        onClicked: win.nextMode()
                    }
                    IconButton {
                        name: "more_vert"
                        tip: qsTr("More")
                        onClicked: noteMenu.popup(this, width - noteMenu.width, height)
                        FitMenu {
                            id: noteMenu
                            Action {
                                text: win.note.todo ? qsTr("Turn into a note") : qsTr("Turn into a to-do")
                                name: win.note.todo ? "description" : "check_box"
                                visible: !win.note.trashed
                                onTriggered: if (win.flush() && store.setTodo(win.note.id, !win.note.todo)) win.refreshNote()
                            }
                            Action { text: win.note.due > 0 ? qsTr("Change the alarm…") : qsTr("Set an alarm…"); name: "alarm"; visible: win.note.todo && !win.note.trashed ? true : false; onTriggered: alarmDialog.show() }
                            Action { text: qsTr("Look of this note…"); name: "palette"; visible: !win.note.trashed; onTriggered: styleDialog.open() }
                            Action { text: qsTr("History…"); name: "history"; onTriggered: historyDialog.show() }
                            Action { text: qsTr("Move to a notebook…"); name: "drive_file_move"; visible: !win.note.trashed; onTriggered: moveDialog.show(null) }
                            Action {
                                text: qsTr("Duplicate"); name: "file_copy"; visible: !win.note.trashed
                                onTriggered: { const id = win.flush() ? store.duplicateNote(win.note.id) : ""; if (id) { win.goTo(id); win.toast(qsTr("This is the copy")) } }
                            }
                            Action { text: qsTr("Copy the text"); name: "content_copy"; onTriggered: { win.richSave(); shell.copy(body.text); win.toast(qsTr("Copied")) } }
                            Action { text: qsTr("Copy a link to this note"); name: "link"; onTriggered: { shell.copy(win.linkTo(titleField.text.trim() || qsTr("Untitled"), win.note.id)); win.toast(qsTr("Copied")) } }
                            Action { text: qsTr("Tags…"); name: "sell"; visible: !win.note.trashed; onTriggered: tagDialog.show() }
                            Action { text: qsTr("Links to this note…"); name: "link_2"; onTriggered: if (win.flush()) goDialog.show("back") }
                            Action { text: qsTr("Open the web page"); name: "north_east"; visible: /^https?:/.test(win.note.source ?? ""); onTriggered: Qt.openUrlExternally(win.note.source) }
                            Group { visible: !win.note.trashed }
                            Action { text: qsTr("Save as PDF…"); name: "download"; visible: !win.note.trashed; onTriggered: win.exportNote("pdf") }
                            Action { text: qsTr("Save as HTML…"); name: "download"; visible: !win.note.trashed; onTriggered: win.exportNote("html") }
                            Action { text: qsTr("Save as Markdown…"); name: "download"; visible: !win.note.trashed; onTriggered: win.exportNote("md") }
                            Group { visible: !win.note.trashed }
                            Action {
                                text: qsTr("Move to the trash")
                                name: "delete"
                                visible: !win.note.trashed
                                onTriggered: {
                                    const id = win.note.id
                                    if (win.leave() && store.trashNote(id)) win.toast(qsTr("Note moved to the trash"))
                                }
                            }
                            Action {
                                text: qsTr("Delete for good…")
                                name: "delete_forever"
                                visible: win.note.trashed ?? false
                                onTriggered: confirm.ask(qsTr("Delete this note?"), qsTr("It is gone for good."), qsTr("Delete"),
                                                         () => { const id = win.note.id; if (win.leave()) store.deleteNote(id) })
                            }
                        }
                    }
                }
                ListView { // the whiteboards in the note
                    visible: look.whiteboards && count > 0 && !win.note.trashed
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.bottomMargin: 8
                    implicitHeight: win.sp(84)
                    orientation: ListView.Horizontal
                    spacing: 8
                    clip: true
                    model: win.boards
                    delegate: AbstractButton {
                        id: boardCard
                        required property var modelData
                        width: win.sp(132); height: win.sp(84)
                        text: qsTr("Edit the whiteboard")
                        ToolTip.visible: hovered
                        ToolTip.delay: win.tipDelay
                        ToolTip.text: text
                        onClicked: win.openBoard(modelData.id)
                        background: Rectangle { radius: 12; color: "#ffffff"; border { width: boardCard.visualFocus ? 2 : 1; color: boardCard.visualFocus ? win.m3.primary : win.m3.outlineVariant } }
                        contentItem: Image { source: boardCard.modelData.url; sourceSize: Qt.size(width * Screen.devicePixelRatio, height * Screen.devicePixelRatio); fillMode: Image.PreserveAspectFit; asynchronous: true }
                        padding: 4
                        IconImage { anchors { right: parent.right; bottom: parent.bottom; margins: 6 } source: "data/icons/draw.svg"; sourceSize: Qt.size(win.sp(18), win.sp(18)); color: "#444444" }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 0
                    Flickable {
                        visible: win.mode === "rich"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ThinBar {}
                        TextArea.flickable: TextArea {
                            id: rich
                            property int before: 0 // the length when autoformat() last looked
                            wrapMode: TextEdit.Wrap
                            textFormat: TextEdit.RichText
                            font.pixelSize: win.sp(look.editorSize)
                            leftPadding: win.margin(width); rightPadding: leftPadding; topPadding: 8; bottomPadding: 24
                            background: Item {}
                            Accessible.name: qsTr("Note text, formatted")
                            ContextMenu.menu: win.phone ? null : textMenu
                            ContextMenu.onRequested: (at) => textMenu.ready(this, at)
                            onCursorPositionChanged: if (!win.loading) richText.cursorAt(textDocument, cursorPosition)
                            onTextChanged: {
                                if (win.loading || richText.colouring) return
                                win.richDirty = true
                                win.edited()
                                Qt.callLater(autoformat)
                            }
                            function autoformat() {
                                const added = length - before
                                before = length
                                if (added > 0) richText.autoformat(textDocument, cursorPosition, added)
                            }
                            Keys.onPressed: (e) => { if (e.matches(StandardKey.Paste)) e.accepted = win.pastePhoto() }
                            Keys.onReturnPressed: (e) => newLine(e)
                            Keys.onEnterPressed: (e) => newLine(e)
                            Keys.onTabPressed: (e) => e.accepted = win.listKey("in")
                            Keys.onBacktabPressed: (e) => e.accepted = win.listKey("out")
                            function newLine(e) {
                                e.accepted = !(e.modifiers & Qt.ShiftModifier)
                                if (e.accepted) richText.newLine(textDocument, selectionStart, selectionEnd)
                            }
                            Label {
                                x: parent.leftPadding; y: 8
                                text: qsTr("Write…")
                                font: parent.font
                                color: win.m3.surfaceVariantInk
                                opacity: 0.6
                                visible: parent.length === 0 && !parent.preeditText
                            }
                        }
                    }
                    Flickable {
                        id: editor
                        visible: win.mode === "edit" || win.mode === "split"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.preferredWidth: 1
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ThinBar {}
                        Rectangle { // Vi's mode, and the command so far
                            parent: editor
                            z: 1
                            anchors { right: parent.right; bottom: parent.bottom; rightMargin: 20; bottomMargin: 8 }
                            visible: win.viOn
                            width: viSays.width + 20; height: viSays.height + 8; radius: 8
                            color: vi.mode === "normal" ? win.m3.surfaceContainerHighest : win.m3.primary
                            Label {
                                id: viSays
                                anchors.centerIn: parent
                                text: (vi.pending ? vi.pending + "   " : "") + (vi.recording ? "● @" + vi.recording + "   " : "") + (vi.mode === "line" ? "V-LINE" : vi.mode.toUpperCase())
                                textFormat: Text.PlainText
                                font.pixelSize: win.sp(12); font.weight: Font.Medium
                                color: vi.mode === "normal" ? win.m3.surfaceInk : win.m3.primaryInk
                            }
                        }
                        TextArea.flickable: TextArea {
                            id: body
                            font.family: look.editorMono ? "monospace" : win.font.family
                            wrapMode: TextEdit.Wrap
                            textFormat: TextEdit.PlainText
                            font.pixelSize: win.sp(look.editorSize)
                            leftPadding: Math.max(rightPadding, numbers.visible ? numbers.width : 0); rightPadding: win.margin(width); topPadding: 8; bottomPadding: 24
                            onLeftPaddingChanged: Qt.callLater(() => { // Qt leaves the cursor where the text was
                                const p = cursorPosition
                                if (!length || selectedText) return
                                cursorPosition = p ? p - 1 : 1
                                cursorPosition = p
                            })
                            background: Item {}
                            Accessible.name: qsTr("Note text, in Markdown")
                            Rectangle { // Vi's cursor lies on a letter
                                readonly property rect at: body.cursorRectangle
                                readonly property rect next: body.positionToRectangle(Math.min(body.length, body.cursorPosition + 1))
                                visible: win.viOn && vi.mode === "normal" && body.activeFocus
                                x: at.x; y: at.y; height: at.height
                                width: next.y === at.y && next.x > at.x ? next.x - at.x : digit.advanceWidth
                                color: win.alpha(win.m3.primary, 0.35)
                            }
                            Item { // one number for each line of the source, and only for those in sight
                                id: numbers
                                property var lines: []
                                property int current: 1
                                readonly property var sight: [visible, editor.contentY, editor.height, parent.contentHeight, parent.width, parent.lineCount, parent.font]
                                onSightChanged: Qt.callLater(tell)
                                function tell() {
                                    if (!visible) return
                                    lines = richText.lines(body.textDocument, editor.contentY - body.topPadding, editor.contentY + editor.height)
                                    current = richText.lineOf(body.textDocument, body.cursorPosition)
                                }
                                Connections { target: body; enabled: numbers.visible; function onTextChanged() { Qt.callLater(numbers.tell) } function onCursorPositionChanged() { Qt.callLater(numbers.tell) } }
                                visible: look.lineNumbers && !win.phone
                                width: 28 + digit.advanceWidth * Math.max(2, String(digit.count).length)
                                x: parent.leftPadding - width
                                readonly property real row: Math.max(8, body.cursorRectangle.height)
                                TextMetrics { id: digit; readonly property int count: numbers.visible ? richText.lineOf(body.textDocument, body.length) : 1; font: body.font; text: "0" }
                                Repeater {
                                    model: numbers.lines.length // a number: scrolling keeps the labels and only tells them new lines
                                    Label {
                                        required property int index
                                        readonly property var line: numbers.lines[index] ?? { n: 0, y: 0, height: 0 }
                                        width: numbers.width - 12; height: line.height
                                        y: body.topPadding + line.y
                                        horizontalAlignment: Text.AlignRight
                                        verticalAlignment: Text.AlignVCenter
                                        font.family: body.font.family; font.pixelSize: body.font.pixelSize * 0.85
                                        text: line.n
                                        color: line.n === numbers.current ? win.m3.primary : win.alpha(win.m3.surfaceVariantInk, 0.7)
                                        Accessible.ignored: true
                                    }
                                }
                            }
                            ContextMenu.menu: win.phone ? null : textMenu
                            ContextMenu.onRequested: (at) => textMenu.ready(this, at)
                            onCursorPositionChanged: if (!win.loading) richText.cursorAt(textDocument, cursorPosition)
                            Keys.onPressed: (e) => { if (win.viKey(e)) e.accepted = true; else if (e.matches(StandardKey.Paste)) e.accepted = win.pastePhoto(); else if (win.pair(e)) e.accepted = true }
                            Keys.onReturnPressed: (e) => e.accepted = win.viKey(e) || !(e.modifiers & Qt.ShiftModifier) && win.listKey("enter")
                            Keys.onEnterPressed: (e) => e.accepted = win.viKey(e) || !(e.modifiers & Qt.ShiftModifier) && win.listKey("enter")
                            Keys.onTabPressed: (e) => e.accepted = win.listKey("in")
                            Keys.onBacktabPressed: (e) => e.accepted = win.listKey("out")
                            property string before: "" // colouring the text counts as a change, too
                            onTextChanged: if (text !== before) { before = text; win.edited(); if (preview.visible) drawTimer.restart() }
                            readonly property var colors: [win.m3.primary, win.m3.surfaceVariantInk, win.m3.surfaceVariantInk]
                            onColorsChanged: richText.highlight(textDocument, colors[0], win.alpha(colors[1], 0.7), colors[2])
                            Component.onCompleted: colorsChanged()
                            Label {
                                x: parent.leftPadding; y: 8
                                text: qsTr("Write in Markdown…")
                                font: parent.font
                                color: win.m3.surfaceVariantInk
                                opacity: 0.6
                                visible: !parent.text && !parent.preeditText
                            }
                        }
                    }
                    Rectangle { visible: win.mode === "split"; Layout.preferredWidth: 1; Layout.fillHeight: true; color: win.m3.outlineVariant }
                    Flickable {
                        id: preview
                        readonly property var colors: [win.m3.surfaceInk, win.m3.surfaceVariantInk, win.m3.outlineVariant, win.m3.surfaceContainerHighest, win.m3.primary]
                        function draw() {
                            drawTimer.stop()
                            if (visible) richText.show(rendered.textDocument, body.text, width - 2 * win.margin(width) - 2, win.dark, colors, win.folds, ground.visible ? ground.color : win.m3.surface)
                            Qt.callLater(layGrounds)
                        }
                        property var grounds: []
                        function layGrounds() { grounds = visible ? richText.grounds(rendered.textDocument) : [] }
                        onVisibleChanged: draw()
                        onColorsChanged: drawTimer.restart()
                        Connections { target: richText; function onDiagramsDrawn() { if (preview.visible) preview.draw() } }
                        onWidthChanged: if (visible) drawTimer.restart() // pictures fit the pane
                        Timer { id: drawTimer; interval: 60; onTriggered: preview.draw() } // a moment after typing
                        visible: win.mode === "split" || win.mode === "view"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.preferredWidth: 1
                        contentHeight: rendered.height
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ThinBar {}
                        Repeater { // behind code, quotes and callouts
                            model: preview.grounds
                            Rectangle {
                                required property var modelData
                                x: modelData.quote ? 24 : 16
                                y: rendered.topPadding + modelData.y - (modelData.color.a > 0 ? 4 : 0)
                                width: preview.width - x - 16
                                height: modelData.height + (modelData.color.a > 0 ? 6 : 0)
                                radius: 8
                                color: modelData.color
                                Rectangle { visible: parent.modelData.quote; width: 4; height: parent.height; radius: 2; color: parent.modelData.bar.a > 0 ? parent.modelData.bar : win.m3.outlineVariant }
                            }
                        }
                        TextEdit {
                            id: rendered
                            onContentSizeChanged: Qt.callLater(preview.layGrounds)
                            width: preview.width
                            leftPadding: win.margin(width); rightPadding: leftPadding; topPadding: 8; bottomPadding: 24
                            readOnly: true
                            selectByMouse: true
                            wrapMode: TextEdit.Wrap
                            textFormat: TextEdit.RichText
                            font.family: win.font.family
                            font.pixelSize: win.sp(look.editorSize)
                            color: win.m3.surfaceInk
                            selectionColor: win.m3.primary
                            selectedTextColor: win.m3.primaryInk
                            Accessible.name: qsTr("Preview")
                            onLinkActivated: (link) => win.openLink(link)
                            ToolTip.visible: hoveredLink.startsWith("qroku-abbr:")
                            ToolTip.text: ToolTip.visible ? decodeURIComponent(hoveredLink.slice(11)) : ""
                            HoverHandler { cursorShape: rendered.hoveredLink ? Qt.PointingHandCursor : Qt.IBeamCursor }
                        }
                    }
                }
                AbstractButton { // in a narrow window the formatting bar can be pulled up, to show all of its buttons
                    id: toolPull
                    property real pulled: 0 // 0: one row, 1: all of them
                    property bool opened: false
                    readonly property bool spread: win.narrow && (pulled > 0 || pullHandle.active || pullBar.active)
                    readonly property real full: Math.min(tools.implicitHeight, Math.max(win.sp(120), parent.height * 0.45)) // leaves room for the text above a phone's keyboard
                    function settle(open) { opened = open; settling.to = open ? 1 : 0; settling.restart() }
                    component Pull: DragHandler {
                        property real from: 0
                        target: null
                        xAxis.enabled: false
                        onActiveChanged: {
                            if (active) { settling.stop(); from = toolPull.pulled; return }
                            const v = centroid.velocity.y
                            toolPull.settle(Math.abs(v) > 300 ? v < 0 : toolPull.pulled > 0.5)
                        }
                        onActiveTranslationChanged: if (active) toolPull.pulled = Math.max(0, Math.min(1, from - activeTranslation.y / Math.max(win.sp(48), toolPull.full - toolBar.low)))
                    }
                    visible: win.narrow && win.mode !== "view"
                    Layout.fillWidth: true
                    implicitHeight: win.sp(24)
                    focusPolicy: Qt.NoFocus // keeps the phone's keyboard up
                    onClicked: settle(!opened)
                    Accessible.name: opened ? qsTr("Show one row of tools") : qsTr("Show all tools")
                    HoverHandler { cursorShape: Qt.SizeVerCursor }
                    Pull { id: pullHandle }
                    NumberAnimation { id: settling; target: toolPull; property: "pulled"; duration: 200; easing.type: Easing.OutCubic }
                    contentItem: Item { Rectangle { anchors.centerIn: parent; width: win.sp(32); height: 4; radius: 2; color: toolPull.down || pullHandle.active ? win.m3.primary : win.m3.outline } }
                }
                Flickable { // formatting bar
                    id: toolBar
                    readonly property real low: !win.narrow ? tools.implicitHeight : win.sp(48) + (tools.implicitWidth > width || toolPull.spread ? 10 : 0) // the scroll bar goes below the buttons
                    readonly property bool tall: toolPull.spread && tools.implicitHeight > toolPull.full
                    visible: win.mode !== "view"
                    Layout.fillWidth: true
                    implicitHeight: toolPull.spread ? low + (toolPull.full - low) * toolPull.pulled : low
                    contentWidth: toolPull.spread || !win.narrow ? width : tools.width
                    contentHeight: toolPull.spread ? tools.height : height
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    flickableDirection: toolPull.spread ? Flickable.VerticalFlick : Flickable.HorizontalFlick
                    interactive: win.narrow && !toolPull.spread || (tall && toolPull.pulled === 1)
                    Connections { target: toolPull; function onSpreadChanged() { toolBar.contentX = 0; toolBar.contentY = 0 } }
                    Pull { id: pullBar; parent: toolBar; enabled: win.narrow && !(toolBar.tall && toolPull.opened) } // what is taller scrolls
                    WheelHandler { enabled: win.narrow && !toolPull.spread; orientation: Qt.Vertical; onWheel: (e) => parent.contentX = Math.max(0, Math.min(parent.contentWidth - parent.width, parent.contentX - e.angleDelta.y / 2)) }
                    ScrollBar.horizontal: ThinBar { visible: win.narrow && !toolPull.spread }
                    ScrollBar.vertical: ThinBar { visible: toolBar.tall }
                    Flow {
                        id: tools
                        readonly property int columns: Math.max(1, Math.floor((toolBar.width - 24) / win.sp(48)))
                        leftPadding: toolPull.spread ? Math.floor((toolBar.width - columns * win.sp(48)) / 2) : 8
                        width: toolPull.spread ? leftPadding + columns * win.sp(48) + 1 : win.narrow ? undefined : toolBar.width // without a width: one row. A wide window shows all, in a second row if need be
                        component Tool: IconButton { focusPolicy: Qt.NoFocus; implicitWidth: win.sp(win.narrow ? 48 : 36); implicitHeight: win.sp(win.narrow ? 48 : 40); icon.width: win.sp(win.narrow ? 24 : 20); icon.height: win.sp(win.narrow ? 24 : 20) } // no focus: keeps the phone's keyboard up
                        component Split: Item { visible: !toolPull.spread; width: 9; height: win.sp(win.narrow ? 48 : 40); Rectangle { anchors.centerIn: parent; width: 1; height: win.sp(24); color: win.m3.outlineVariant } }
                        Tool { name: "undo"; tip: qsTr("Undo"); enabled: win.writer.canUndo; onClicked: win.writer.undo() }
                        Tool { name: "redo"; tip: qsTr("Redo"); enabled: win.writer.canRedo; onClicked: win.writer.redo() }
                        Tool { name: "add_photo_alternate"; tip: qsTr("Add a photo"); onClicked: win.phone ? photoMenu.popup(this, 0, -photoMenu.height) : win.pickPhoto()
                            FitMenu {
                                id: photoMenu
                                Action { text: qsTr("Take a photo"); name: "photo_camera"; onTriggered: if (!shell.takePhoto()) win.toast(qsTr("No camera app found")) }
                                Action { text: qsTr("Choose a picture"); name: "image"; onTriggered: win.pickPhoto() }
                            }
                        }
                        Tool { name: "attach_file"; tip: qsTr("Attach a file"); onClicked: win.pickFile() }
                        Tool { name: "draw"; tip: qsTr("Add a whiteboard"); visible: look.whiteboards; onClicked: win.openBoard() }
                        Split {}
                        Tool { name: "title"; tip: qsTr("Heading"); onClicked: headingMenu.popup(this, 0, -headingMenu.height)
                            FitMenu {
                                id: headingMenu
                                Action { text: qsTr("Heading 1"); font.pixelSize: win.sp(20); onTriggered: win.format("h1") }
                                Action { text: qsTr("Heading 2"); font.pixelSize: win.sp(17); onTriggered: win.format("h2") }
                                Action { text: qsTr("Heading 3"); font.pixelSize: win.sp(15); onTriggered: win.format("h3") }
                            }
                        }
                        Tool { name: "format_bold"; tip: qsTr("Bold (Ctrl+B)"); onClicked: win.format("bold") }
                        Tool { name: "format_italic"; tip: qsTr("Italic (Ctrl+I)"); onClicked: win.format("italic") }
                        Tool { name: "format_underlined"; tip: qsTr("Underline"); onClicked: win.format("underline") }
                        Tool { name: "format_strikethrough"; tip: qsTr("Strike out (Ctrl+Shift+X)"); onClicked: win.format("strike") }
                        Tool { name: "ink_highlighter"; tip: qsTr("Highlight (Ctrl+Shift+H)"); onClicked: win.format("mark") }
                        Split {}
                        Tool { name: "format_list_bulleted"; tip: qsTr("List"); onClicked: win.format("list") }
                        Tool { name: "format_list_numbered"; tip: qsTr("Numbered list"); onClicked: win.format("numbers") }
                        Tool { name: "checklist"; tip: qsTr("Checklist"); onClicked: win.format("checklist") }
                        Tool { name: "format_indent_increase"; tip: qsTr("One level in (Tab)"); onClicked: win.listTool("in") }
                        Tool { name: "format_indent_decrease"; tip: qsTr("One level out (Shift+Tab)"); onClicked: win.listTool("out") }
                        Tool { name: "restart_alt"; tip: qsTr("Restart the numbering here, or go on again"); onClicked: win.listTool("restart") }
                        Tool { name: "format_quote"; tip: qsTr("Quote"); onClicked: win.format("quote") }
                        Split {}
                        Tool { name: "link"; tip: qsTr("Link (Ctrl+K)"); onClicked: win.format("link") }
                        Tool { name: "code"; tip: qsTr("Code"); onClicked: win.format("code") }
                        Tool { name: "data_object"; tip: qsTr("Code block"); onClicked: win.format("codeblock") }
                        Tool { name: "table"; tip: qsTr("Table"); onClicked: win.format("table") }
                        Tool { name: "horizontal_rule"; tip: qsTr("Line across"); onClicked: win.format("rule") }
                        Tool { name: "add"; tip: qsTr("More to insert"); onClicked: moreMenu.popup(this, 0, -moreMenu.height)
                            FitMenu {
                                id: moreMenu
                                Action { text: qsTr("Link to a note…"); onTriggered: goDialog.show("link") }
                                Action { text: qsTr("Callout"); onTriggered: win.format("callout") }
                                Action { text: qsTr("Fold-out"); onTriggered: win.format("details") }
                                Action { text: qsTr("Footnote"); onTriggered: win.format("footnote") }
                                Action { text: qsTr("Formula"); onTriggered: win.format("math") }
                                Action { text: qsTr("Table of contents"); onTriggered: win.format("toc") }
                                Action { text: qsTr("Raised text"); onTriggered: win.format("sup") }
                                Action { text: qsTr("Lowered text"); onTriggered: win.format("sub") }
                            }
                        }
                    }
                }
            }
        }
    }

    // ------------------------------------------------------------ menus and dialogs
    FitMenu { // of a right click in the note's text
        id: textMenu
        property Item area: body
        property var wrong: ({})
        function ready(a, at) {
            area = a
            const i = a.positionAt(at.x, at.y)
            wrong = richText.misspelt(a.textDocument, i)
            if (i < a.selectionStart || i > a.selectionEnd || a.selectionStart === a.selectionEnd) a.cursorPosition = i
        }
        Repeater {
            model: 6 // as many as there can be: entries that come later would go to the end
            Action {
                required property int index
                readonly property string word: textMenu.wrong.suggestions?.[index] ?? ""
                visible: word !== ""
                text: word
                font.weight: Font.DemiBold
                onTriggered: richText.replace(textMenu.area.textDocument, textMenu.wrong.from, textMenu.wrong.length, word)
            }
        }
        Action { visible: textMenu.wrong.suggestions?.length === 0; enabled: false; text: qsTr("No suggestions") }
        Action { visible: !!textMenu.wrong.word; text: qsTr("Add “%1” to the dictionary").arg(textMenu.wrong.word ?? ""); onTriggered: look.spellingWords = win.spellingWords.concat(textMenu.wrong.word).join("\n") }
        Group { visible: !!textMenu.wrong.word }
        Action { text: qsTr("Undo"); enabled: textMenu.area.canUndo; onTriggered: textMenu.area.undo() }
        Action { text: qsTr("Redo"); enabled: textMenu.area.canRedo; onTriggered: textMenu.area.redo() }
        Group {}
        Action { text: qsTr("Cut"); enabled: textMenu.area.selectedText !== ""; onTriggered: textMenu.area.cut() }
        Action { text: qsTr("Copy"); enabled: textMenu.area.selectedText !== ""; onTriggered: textMenu.area.copy() }
        Action { text: qsTr("Paste"); onTriggered: if (!win.pastePhoto()) textMenu.area.paste() }
        Action { text: qsTr("Select all"); enabled: textMenu.area.length > 0; onTriggered: textMenu.area.selectAll() }
    }
    component LanguageDialog: ModalDialog {
        id: languages
        property string hint
        property var all: []    // {id, name}
        property var chosen: [] // ids, one at least
        signal choose(var ids)
        contentItem: ColumnLayout {
            spacing: 12
            Label { text: languages.hint; color: win.m3.surfaceVariantInk; wrapMode: Text.Wrap; Layout.fillWidth: true }
            ListView {
                Layout.fillWidth: true
                implicitHeight: Math.min(contentHeight, win.height - win.sp(260))
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: languages.all
                ScrollBar.vertical: ThinBar {}
                delegate: CheckDelegate {
                    required property var modelData
                    width: ListView.view.width - win.gutter(ListView.view)
                    text: modelData.name.replace(/&/g, "&&")
                    checked: languages.chosen.includes(modelData.id)
                    onToggled: {
                        const now = checked ? languages.chosen.concat(modelData.id) : languages.chosen.filter(id => id !== modelData.id)
                        if (now.length) languages.choose(now)
                        checked = Qt.binding(() => languages.chosen.includes(modelData.id))
                    }
                }
            }
        }
        footer: Options { ActionButton { kind: "filled"; text: qsTr("Close"); onClicked: languages.close() } }
    }
    LanguageDialog {
        id: spellingDialog
        title: qsTr("Languages you write in")
        hint: qsTr("A word is right if one of them knows it.")
        all: win.dictionaries
        chosen: win.spellingIn
        onChoose: (ids) => look.spellingIn = ids.join(",")
    }
    LanguageDialog {
        id: readingDialog
        title: qsTr("Languages in your pictures")
        hint: qsTr("The fewer, the faster and the more exact.")
        all: win.readers
        chosen: win.readingIn
        onChoose: (ids) => pictureSet.languages = ids.join(",")
    }
    FitMenu {
        id: folderMenu
        property var folder: ({})
        function show(f, item) { folder = f; popup(item, 24, item.height) }
        Action { text: qsTr("New notebook inside…"); name: "create_new_folder"; onTriggered: folderDialog.create(folderMenu.folder.id) }
        Action { text: qsTr("Rename…"); name: "edit"; onTriggered: folderDialog.rename(folderMenu.folder) }
        Action { text: qsTr("Icon…"); name: "mood"; onTriggered: iconDialog.show(folderMenu.folder) }
        Action { text: qsTr("Move to a notebook…"); name: "drive_file_move"; onTriggered: moveDialog.show(folderMenu.folder) }
        Action {
            text: qsTr("Move to the trash")
            name: "delete"
            onTriggered: confirm.ask(qsTr("Move “%1” to the trash?").arg(folderMenu.folder.title), qsTr("The notes and notebooks in it go along. Restoring a note brings its notebook back."),
                                     qsTr("Move"), () => { if (win.leave()) store.trashFolder(folderMenu.folder.id) })
        }
    }
    ModalDialog {
        id: folderDialog
        property string folderId
        property string parentId
        function create(parentFolder) { folderId = ""; parentId = parentFolder; folderName.text = ""; open() }
        function rename(f) { folderId = f.id; folderName.text = f.title; open() }
        title: folderId ? qsTr("Rename notebook") : qsTr("New notebook")
        onOpened: { folderName.forceActiveFocus(); folderName.selectAll() }
        TextField {
            id: folderName
            width: parent.width
            placeholderText: qsTr("Name")
            onAccepted: folderDialog.done()
        }
        function done() {
            Qt.inputMethod.commit()
            const name = folderName.text.trim()
            if (!name) return
            if (folderId ? store.renameFolder(folderId, name) : store.newFolder(name, parentId)) close()
        }
        footer: Options {
            ActionButton { kind: "outline"; text: qsTr("Cancel"); onClicked: folderDialog.close() }
            ActionButton { kind: "filled"; text: qsTr("Save"); enabled: folderName.text.trim() || folderName.preeditText; onClicked: folderDialog.done() }
        }
    }
    ModalDialog {
        id: moveDialog
        rightPadding: 8 // the scroll bar goes in the margin
        title: qsTr("Move to a notebook")
        property var folder: null // the notebook to move, or null for notes
        property var ids: []
        property string from: "" // where they are, if they are in one place
        property var places: []
        function show(f, notes = [win.note.id]) {
            folder = f
            ids = notes
            from = notes.map(id => store.note(id).folder ?? "").reduce((a, b) => a === b ? a : "")
            places = win.folders
            if (f) { // not into itself or what is in it
                const at = win.folders.findIndex(x => x.id === f.id)
                let end = at + 1
                while (end < win.folders.length && win.folders[end].depth > win.folders[at].depth) ++end
                places = [{id: "", title: qsTr("At the top"), depth: 0}].concat(win.folders.slice(0, at), win.folders.slice(end))
            }
            open()
        }
        ListView {
            width: parent.width
            implicitHeight: Math.min(moveDialog.places.length * win.sp(48), win.height * 0.6)
            clip: true
            model: moveDialog.places
            ScrollBar.vertical: ThinBar {}
            delegate: ItemDelegate {
                required property var modelData
                width: ListView.view.width - 16
                height: win.sp(48)
                leftPadding: 16 + Math.min(modelData.depth, 6) * 16
                text: modelData.title
                highlighted: !moveDialog.folder && modelData.id === moveDialog.from
                onClicked: {
                    if (moveDialog.folder) store.moveFolder(moveDialog.folder.id, modelData.id)
                    else if (store.moveNotes(moveDialog.ids, modelData.id)) { win.refreshNote(); win.chosen = [] }
                    moveDialog.close()
                }
            }
        }
        footer: Options { ActionButton { kind: "outline"; text: qsTr("Cancel"); onClicked: moveDialog.close() } }
    }
    ModalDialog {
        id: alarmDialog
        title: qsTr("Alarm")
        rightPadding: 8 // the scroll bar goes in the margin
        property date day // at 0:00
        readonly property date due: new Date(day.getFullYear(), day.getMonth(), day.getDate(), hour.shown, minute.shown)
        function show() {
            let d = new Date(win.note.due)
            if (!(win.note.due > 0)) { d = new Date(); d.setDate(d.getDate() + 1); d.setHours(9, 0) }
            day = new Date(d.getFullYear(), d.getMonth(), d.getDate())
            hour.value = d.getHours(); minute.value = d.getMinutes()
            month.year = d.getFullYear(); month.month = d.getMonth()
            open()
        }
        function turn(n) { const d = new Date(month.year, month.month + n, 1); month.year = d.getFullYear(); month.month = d.getMonth() }
        function save(ms) { if (win.flush() && store.setDue(win.note.id, ms)) { win.refreshNote(); close() } }
        component Clock: SpinBox {
            id: clock
            editable: true
            wrap: true
            readonly property int shown: Math.min(to, parseInt(contentItem.text, 10) || 0) // also while it is being typed
            inputMethodHints: Qt.ImhDigitsOnly
            leftPadding: down.indicator.width * 0.75; rightPadding: up.indicator.width * 0.75 // room for large digits on small screens
            textFromValue: (v) => String(v).padStart(2, "0")
            valueFromText: (t) => parseInt(t, 10) || 0
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Material.accent: win.m3.primary
        }
        contentItem: Flickable { // a phone on its side is lower than this
            implicitHeight: Math.min(alarmForm.implicitHeight, win.height - win.sp(180))
            contentHeight: alarmForm.implicitHeight
            clip: true
            ScrollBar.vertical: ThinBar {}
            ColumnLayout {
                id: alarmForm
                width: parent.width - 16
                spacing: 4
                RowLayout {
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        readonly property bool late: alarmDialog.visible && alarmDialog.due.getTime() <= Date.now()
                        text: late ? qsTr("That time has passed") : win.when(alarmDialog.due.getTime())
                        color: late ? win.m3.error : win.m3.surfaceVariantInk
                    }
                    IconButton { name: "delete"; tip: qsTr("Remove the alarm"); visible: win.note.due > 0 ? true : false; onClicked: alarmDialog.save(0) }
                }
                RowLayout {
                    spacing: 8
                    Clock { id: hour; to: 23; Accessible.name: qsTr("Hour") }
                    Label { text: ":"; font.pixelSize: win.sp(20) }
                    Clock { id: minute; to: 59; Accessible.name: qsTr("Minute") }
                }
                RowLayout {
                    IconButton { name: "chevron_right"; rotation: 180; tip: qsTr("Month before"); onClicked: alarmDialog.turn(-1) }
                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        text: new Date(month.year, month.month, 1).toLocaleDateString(Qt.locale(), "MMMM yyyy")
                        font.pixelSize: win.sp(16); font.weight: Font.Medium
                    }
                    IconButton { name: "chevron_right"; tip: qsTr("Next month"); onClicked: alarmDialog.turn(1) }
                }
                DayOfWeekRow {
                    locale: month.locale
                    Layout.fillWidth: true
                    delegate: Label {
                        required property string narrowName
                        text: narrowName
                        color: win.m3.surfaceVariantInk
                        font.pixelSize: win.sp(12)
                        horizontalAlignment: Text.AlignHCenter
                    }
                }
                MonthGrid {
                    id: month
                    locale: Qt.locale()
                    spacing: 0
                    Layout.fillWidth: true
                    implicitHeight: win.sp(240)
                    delegate: AbstractButton {
                        id: dayButton
                        required property var model
                        readonly property date at: new Date(model.year, model.month, model.day)
                        readonly property bool chosen: at.getTime() === alarmDialog.day.getTime()
                        enabled: at >= new Date(new Date().setHours(0, 0, 0, 0))
                        text: at.toLocaleDateString(Qt.locale(), Locale.LongFormat)
                        opacity: model.month === month.month ? 1 : 0.5
                        onClicked: alarmDialog.day = at
                        Accessible.name: text
                        Accessible.checkable: true
                        Accessible.checked: chosen
                        contentItem: Label {
                            text: dayButton.model.day
                            horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                            color: dayButton.chosen ? win.m3.primaryInk : dayButton.model.today ? win.m3.primary : win.m3.surfaceInk
                            opacity: dayButton.enabled ? 1 : 0.38
                        }
                        background: Item {
                            Rectangle {
                                anchors.centerIn: parent
                                width: Math.min(parent.width, parent.height); height: width; radius: width / 2
                                color: dayButton.chosen ? win.m3.primary : win.alpha(win.m3.surfaceInk, dayButton.down ? 0.12 : dayButton.hovered ? 0.08 : 0)
                                border { width: dayButton.visualFocus ? 2 : dayButton.model.today ? 1 : 0; color: dayButton.visualFocus ? win.m3.surfaceInk : win.m3.primary }
                            }
                        }
                    }
                }
            }
        }
        footer: Options {
            ActionButton { kind: "outline"; text: qsTr("Cancel"); onClicked: alarmDialog.close() }
            ActionButton { kind: "filled"; text: qsTr("Save"); enabled: alarmDialog.visible && alarmDialog.due.getTime() > Date.now(); onClicked: alarmDialog.save(alarmDialog.due.getTime()) }
        }
    }
    ModalDialog {
        id: broken
        title: qsTr("Your notes could not be opened")
        closePolicy: Popup.NoAutoClose
        contentItem: Label {
            wrapMode: Text.WordWrap
            text: broken.visible ? qsTr("The file is damaged, not readable, or from a newer version of Qroku. Nothing in it was changed.") : "" // laid out only when needed
        }
        footer: Options { ActionButton { kind: "outline"; text: qsTr("Quit"); onClicked: Qt.exit(1) } }
    }

    FileDialog { id: filePicker; property var then; onAccepted: then(selectedFile) }
    FolderDialog { id: folderPicker; property var then; onAccepted: then(selectedFolder) }
    // Qroku's own file chooser for JEX files, after the one in Kryu.
    ModalDialog {
        id: chooser
        property var job: ({mode: "open", filters: [["", ["*"]]]}) // what pick() was given
        readonly property bool saving: job.mode === "save"
        readonly property bool folders: job.mode === "folder"
        property bool showHidden: false
        property string path // what the field says: a full path, or a name in the folder shown
        property string folder: "/"
        // Not Qt's FolderListModel: it cannot enter folders with a # or ? in their names.
        readonly property var entries: visible ? shell.files(folder, job.filters?.[filter.currentIndex]?.[1] ?? ["*"], showHidden).filter(f => f.dir || !folders) : []
        readonly property bool roomy: width >= win.sp(640)
        readonly property var crumbs: folder.split("/").filter(p => p).reduce((l, p) => l.concat({label: p, path: l[l.length - 1].path.replace(/\/$/, "") + "/" + p}), [{label: "/", path: "/"}])
        readonly property var places: [[StandardPaths.HomeLocation, qsTr("Home"), "home"], [StandardPaths.DesktopLocation, qsTr("Desktop"), "desktop_windows"],
            [StandardPaths.DocumentsLocation, qsTr("Documents"), "description"], [StandardPaths.DownloadLocation, qsTr("Downloads"), "download"],
            [StandardPaths.PicturesLocation, qsTr("Pictures"), "image"]].map(p => ({path: shell.toPath(StandardPaths.writableLocation(p[0])), label: p[1], icon: p[2]}))
            .concat({path: "/", label: qsTr("File system"), icon: "hard_drive"})
        function go(p) { folder = p; if (!saving) path = "" }
        function ask(o) {
            job = o
            filter.currentIndex = 0
            path = o.name && saving ? o.name : ""
            folder = places[saving ? 2 : 0].path
            open()
        }
        function done() {
            const then = (p) => { close(); job.then(shell.toUrl(p)) }
            if (folders) { then(folder); return }
            let p = path.trim()
            if (!p || p.endsWith("/")) return
            if (!p.startsWith("/")) p = folder.replace(/\/$/, "") + "/" + p
            if (saving && job.suffix && !p.toLowerCase().endsWith("." + job.suffix)) p += "." + job.suffix
            if (saving && shell.exists(p)) confirm.ask(qsTr("Replace “%1”?").arg(p.split("/").pop()), qsTr("The file that is there now is lost."), qsTr("Replace"), () => then(p))
            else then(p)
        }
        title: job.title ?? ""
        width: Math.min(win.width - 32, win.sp(900))
        height: Math.min(win.height - 32, win.sp(620))
        contentItem: ColumnLayout {
            spacing: 8
            RowLayout {
                spacing: 4
                IconButton { name: "arrow_upward"; tip: qsTr("Parent folder"); enabled: chooser.folder !== "/"; onClicked: chooser.go(chooser.crumbs[chooser.crumbs.length - 2].path) }
                Rectangle { // the path: one bar, its middle folded into "…" when it is too long
                    id: pathBar
                    Layout.fillWidth: true
                    implicitHeight: win.sp(40)
                    radius: height / 2
                    color: win.m3.surfaceContainerHighest
                    readonly property var shown: {
                        const all = chooser.crumbs, room = width - 16
                        const need = c => (c.path === "/" ? win.sp(20) : Math.min(pathFont.advanceWidth(c.label), win.sp(200))) + 20 + win.sp(18)
                        let used = need(all[0]), from = all.length
                        while (from > 1 && (from === all.length || used + need(all[from - 1]) + (from > 2 ? win.sp(52) : 0) <= room)) used += need(all[--from])
                        return from > 1 ? [all[0], {label: "…", path: all[from - 1].path}].concat(all.slice(from)) : all
                    }
                    FontMetrics { id: pathFont; font.family: win.font.family; font.pixelSize: win.sp(14); font.weight: Font.Medium }
                    Row {
                        x: 8
                        height: parent.height
                        Repeater {
                            model: pathBar.shown
                            Row {
                                id: crumb
                                required property var modelData
                                required property int index
                                readonly property bool last: index === pathBar.shown.length - 1
                                height: pathBar.height
                                IconImage { visible: crumb.index > 0; anchors.verticalCenter: parent.verticalCenter; source: "data/icons/chevron_right.svg"; sourceSize: Qt.size(win.sp(18), win.sp(18)); color: win.m3.outline }
                                AbstractButton {
                                    id: step
                                    readonly property bool root: crumb.modelData.path === "/"
                                    readonly property color ink: crumb.last ? win.m3.primary : win.m3.surfaceVariantInk
                                    anchors.verticalCenter: parent.verticalCenter
                                    height: win.sp(32)
                                    leftPadding: 10; rightPadding: 10
                                    text: crumb.modelData.label
                                    Accessible.name: root ? qsTr("File system") : text
                                    onClicked: chooser.go(crumb.modelData.path)
                                    contentItem: Item {
                                        implicitWidth: step.root ? win.sp(20) : Math.min(stepText.implicitWidth, win.sp(200))
                                        IconImage { visible: step.root; anchors.centerIn: parent; source: "data/icons/hard_drive.svg"; sourceSize: Qt.size(win.sp(20), win.sp(20)); color: step.ink }
                                        Label { id: stepText; visible: !step.root; anchors.verticalCenter: parent.verticalCenter; width: parent.width; text: step.text; textFormat: Text.PlainText; elide: Text.ElideMiddle; color: step.ink; font: pathFont.font }
                                    }
                                    background: Rectangle { radius: height / 2; color: win.alpha(step.ink, step.down ? 0.16 : step.visualFocus ? 0.12 : step.hovered ? 0.08 : 0) }
                                }
                            }
                        }
                    }
                }
                IconButton { name: "visibility"; tip: chooser.showHidden ? qsTr("Hide hidden files") : qsTr("Show hidden files"); checkable: true; checked: chooser.showHidden; onToggled: chooser.showHidden = checked }
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: win.m3.outlineVariant }
            RowLayout {
                spacing: 8
                Column {
                    visible: chooser.roomy
                    Layout.alignment: Qt.AlignTop
                    Repeater {
                        model: chooser.places
                        ItemDelegate {
                            required property var modelData
                            width: win.sp(176); height: win.sp(40)
                            text: modelData.label
                            icon.source: "data/icons/" + modelData.icon + ".svg"
                            icon.color: win.m3.surfaceVariantInk
                            icon.width: win.sp(20); icon.height: win.sp(20)
                            highlighted: chooser.folder === modelData.path
                            onClicked: chooser.go(modelData.path)
                        }
                    }
                }
                Rectangle { visible: chooser.roomy; Layout.fillHeight: true; implicitWidth: 1; color: win.m3.outlineVariant }
                ListView {
                    id: fileView
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    model: chooser.entries
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ThinBar {}
                    delegate: ItemDelegate {
                        id: file
                        required property var modelData
                        readonly property bool isDir: modelData.dir
                        width: ListView.view.width - win.gutter(ListView.view)
                        height: win.sp(40)
                        highlighted: !isDir && (chooser.path === modelData.path || chooser.path === modelData.name)
                        Accessible.name: modelData.name
                        function use() { if (isDir) chooser.go(modelData.path); else chooser.path = chooser.saving ? modelData.name : modelData.path }
                        onClicked: if (!isDir) use()
                        onDoubleClicked: if (isDir) use(); else { use(); chooser.done() }
                        Keys.onReturnPressed: use()
                        contentItem: RowLayout {
                            spacing: 12
                            IconImage { source: "data/icons/" + (file.isDir ? "folder" : "description") + ".svg"; sourceSize: Qt.size(win.sp(20), win.sp(20)); color: win.m3.surfaceVariantInk }
                            Label { text: file.modelData.name; textFormat: Text.PlainText; elide: Text.ElideMiddle; Layout.fillWidth: true }
                            Label { visible: !file.isDir; text: Qt.locale().formattedDataSize(file.modelData.size); color: win.m3.surfaceVariantInk; font.pixelSize: win.sp(12) }
                            Label { visible: chooser.roomy; text: file.modelData.modified.toLocaleString(Qt.locale(), Locale.ShortFormat); color: win.m3.surfaceVariantInk; font.pixelSize: win.sp(12); Layout.preferredWidth: win.sp(120); horizontalAlignment: Text.AlignRight }
                        }
                    }
                    Label { anchors.centerIn: parent; visible: fileView.count === 0; text: chooser.folders ? qsTr("No folders in here") : qsTr("No matching files"); color: win.m3.surfaceVariantInk }
                }
            }
            Rectangle { visible: !chooser.folders; Layout.fillWidth: true; implicitHeight: 1; color: win.m3.outlineVariant }
            RowLayout {
                visible: !chooser.folders
                spacing: 8
                TextField { Layout.fillWidth: true; Layout.topMargin: 6; text: chooser.path; placeholderText: qsTr("File"); onTextEdited: chooser.path = text; onAccepted: chooser.done() }
                ComboBox { id: filter; visible: chooser.job.mode === "open" && chooser.roomy; Layout.topMargin: 6; implicitWidth: win.sp(220); model: (chooser.job.filters ?? []).map(f => f[0]) }
            }
        }
        footer: Options {
            ActionButton { kind: "outline"; text: qsTr("Cancel"); onClicked: chooser.close() }
            ActionButton { kind: "filled"; text: chooser.folders ? qsTr("Choose this folder") : chooser.saving ? qsTr("Save") : qsTr("Open"); enabled: chooser.folders || chooser.path.trim() !== ""; onClicked: chooser.done() }
        }
    }
    ModalDialog {
        id: confirm
        topPadding: 24
        property var action
        function ask(heading, text, button, then) { title = heading; confirmText.text = text; confirmButton.text = button; action = then; open() }
        header: null
        contentItem: RowLayout {
            spacing: 14
            Rectangle {
                Layout.alignment: Qt.AlignTop
                implicitWidth: win.sp(44); implicitHeight: implicitWidth; radius: 14
                color: win.alpha(win.m3.error, 0.16)
                IconImage { anchors.centerIn: parent; source: "data/icons/delete.svg"; sourceSize: Qt.size(win.sp(24), win.sp(24)); color: win.m3.error }
            }
            ColumnLayout {
                spacing: 6
                Label { text: confirm.title; font.pixelSize: win.sp(20); font.weight: Font.Medium; wrapMode: Text.Wrap; textFormat: Text.PlainText; Layout.fillWidth: true; Accessible.role: Accessible.Heading }
                Label { id: confirmText; color: win.m3.surfaceVariantInk; wrapMode: Text.WordWrap; Layout.fillWidth: true }
            }
        }
        footer: Options {
            ActionButton { kind: "outline"; text: qsTr("Cancel"); onClicked: confirm.close() }
            ActionButton { id: confirmButton; kind: "danger"; onClicked: { confirm.close(); confirm.action() } }
        }
    }
    ModalDialog { // a notebook's icon
        id: iconDialog
        property string folderId
        property string mark
        rightPadding: 8 // the scroll bar goes in the margin
        function show(folder) { folderId = folder.id; mark = folder.icon; title = folder.title; open() }
        contentItem: EmojiGrid { current: iconDialog.mark; onPicked: (e) => iconDialog.mark = e }
        footer: Options {
            ActionButton { kind: "outline"; text: qsTr("Cancel"); onClicked: iconDialog.close() }
            ActionButton { kind: "filled"; text: qsTr("Apply"); onClicked: { if (store.setFolderIcon(iconDialog.folderId, iconDialog.mark)) iconDialog.close() } }
        }
    }
    ModalDialog { // the note's own look
        id: styleDialog
        property var draft: ({}) // what was picked, until it is applied
        function pick(part) { draft = Object.assign({}, draft, part) }
        onAboutToShow: draft = Object.assign({}, win.style)
        width: Math.min(win.width - 32, win.sp(520))
        title: qsTr("Look of this note")
        topMargin: 16; bottomMargin: 16
        rightPadding: 8 // the scroll bar goes in the margin
        contentItem: Flickable {
            implicitHeight: Math.min(styleRows.implicitHeight, win.height - win.sp(220))
            contentHeight: styleRows.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ThinBar {}
            ColumnLayout {
                id: styleRows
                width: parent.width - 16
                spacing: 12
                Rectangle { // how it will look in the list
                    Layout.fillWidth: true
                    implicitHeight: win.sp(64)
                    radius: 16
                    color: styleDialog.draft.card ? win.tint(win.m3.surface, styleDialog.draft.card, 0.42) : win.m3.surface
                    RowLayout {
                        anchors { fill: parent; leftMargin: 16; rightMargin: 16 }
                        spacing: 12
                        Marker { mark: styleDialog.draft.icon ?? "" }
                        Label { text: titleField.text.trim() || qsTr("Untitled"); textFormat: Text.PlainText; font.weight: Font.Medium; elide: Text.ElideRight; Layout.fillWidth: true }
                    }
                }
                Label { text: qsTr("Card colour"); color: win.m3.primary; font.weight: Font.Medium }
                Swatches { Layout.fillWidth: true; current: styleDialog.draft.card ?? ""; onPicked: (c) => styleDialog.pick({card: c}) }
                Label { text: qsTr("Background"); color: win.m3.primary; font.weight: Font.Medium }
                Swatches { Layout.fillWidth: true; current: styleDialog.draft.back ?? ""; onPicked: (c) => styleDialog.pick({back: c}) }
                RowLayout { // the patterns, as they will look
                    Layout.fillWidth: true
                    spacing: 8
                    Repeater {
                        model: [["", qsTr("Plain")], ["lines", qsTr("Lines")], ["grid", qsTr("Grid")], ["dots", qsTr("Dots")]]
                        delegate: AbstractButton {
                            id: sheet
                            required property var modelData
                            readonly property bool on: (styleDialog.draft.pattern ?? "") === modelData[0]
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            text: modelData[1]
                            Accessible.role: Accessible.RadioButton
                            Accessible.checkable: true
                            Accessible.checked: on
                            onClicked: styleDialog.pick({pattern: modelData[0]})
                            contentItem: ColumnLayout {
                                spacing: 4
                                Paper {
                                    Layout.fillWidth: true
                                    implicitHeight: win.sp(56)
                                    step: win.sp(12)
                                    back: styleDialog.draft.back ?? ""
                                    pattern: sheet.modelData[0]
                                    border { width: sheet.on || sheet.visualFocus ? 2 : 1; color: sheet.on || sheet.visualFocus ? win.m3.primary : sheet.hovered ? win.m3.outline : win.m3.outlineVariant }
                                }
                                Label { text: sheet.text; elide: Text.ElideRight; horizontalAlignment: Text.AlignHCenter; Layout.fillWidth: true; font.pixelSize: win.sp(12); color: sheet.on ? win.m3.primary : win.m3.surfaceVariantInk }
                            }
                        }
                    }
                }
                Label { text: qsTr("Marker"); color: win.m3.primary; font.weight: Font.Medium }
                EmojiGrid { Layout.fillWidth: true; whole: true; current: styleDialog.draft.icon ?? ""; onPicked: (e) => styleDialog.pick({icon: e}) }
            }
        }
        footer: Options {
            ActionButton { kind: "outline"; text: qsTr("Cancel"); onClicked: styleDialog.close() }
            ActionButton { kind: "filled"; text: qsTr("Apply"); onClicked: { win.setStyle(styleDialog.draft); styleDialog.close() } }
        }
    }
    // The whiteboard, over the whole window.
    Popup {
        id: boardView
        focus: true // or the keys go to the note below
        onOpened: Qt.inputMethod.hide() // a phone's keyboard, if the note was being written
        property string boardId // "": not saved yet
        function show(id, url) {
            boardId = id
            canvas.tool = "pen"
            canvas.ink = "#1e1e1e"
            canvas.nib = 3
            open()
            if (!canvas.load(url)) { close(); win.toast(qsTr("This whiteboard cannot be edited here")) }
        }
        function save() {
            if (!visible || !canvas.dirty || (canvas.empty && !boardId)) return true
            const id = win.saveBoard(boardId, canvas.svg())
            if (!id) return false
            boardId = id
            canvas.saved()
            return true
        }
        function leave() { boardText.close(); if (save()) close() }
        parent: win.contentItem // clear of the status bar, the gesture bar and the keyboard
        width: parent.width; height: parent.height
        modal: true
        Overlay.modal: Item {}
        padding: 0
        closePolicy: Popup.NoAutoClose
        background: Rectangle { color: win.m3.surface }
        Timer { interval: 60000; repeat: true; running: boardView.visible && canvas.dirty; onTriggered: boardView.save() }
        contentItem: ColumnLayout {
            spacing: 0
            Keys.onEscapePressed: boardView.leave()
            Keys.onBackPressed: boardView.leave() // Android's; a modal popup shuts out the window's own shortcut
            Keys.onDeletePressed: canvas.removeSelected()
            focus: true
            Shortcut { sequences: [StandardKey.Undo]; enabled: boardView.visible; onActivated: canvas.undo() }
            Shortcut { sequences: [StandardKey.Redo]; enabled: boardView.visible; onActivated: canvas.redo() }
            RowLayout {
                Layout.margins: 8
                spacing: 0
                IconButton { name: "arrow_back"; tip: qsTr("Save and go back"); onClicked: boardView.leave() }
                Label { text: qsTr("Whiteboard"); font.pixelSize: win.sp(20); elide: Text.ElideRight; Layout.fillWidth: true; Layout.leftMargin: 8 }
                IconButton { name: "delete"; tip: qsTr("Delete what is selected"); visible: canvas.selected; onClicked: canvas.removeSelected() }
                IconButton { name: "undo"; tip: qsTr("Undo"); enabled: canvas.canUndo; onClicked: canvas.undo() }
                IconButton { name: "redo"; tip: qsTr("Redo"); enabled: canvas.canRedo; onClicked: canvas.redo() }
                IconButton { name: "fit_screen"; tip: qsTr("Show all of it"); onClicked: canvas.fit() }
                IconButton {
                    readonly property var kinds: ["plain", "dots", "grid"]
                    name: "grid_on"; tip: qsTr("Paper: plain, dots or grid")
                    onClicked: canvas.paper = kinds[(kinds.indexOf(canvas.paper) + 1) % 3]
                }
            }
            BoardCanvas { id: canvas; Layout.fillWidth: true; Layout.fillHeight: true; onTextWanted: (t) => boardText.ask(t) }
            component Bar: Flickable {
                default property alias content: line.data
                Layout.fillWidth: true
                implicitHeight: win.sp(48)
                contentWidth: line.width
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                Row { id: line; leftPadding: 8; rightPadding: 8; x: Math.max(0, (parent.width - width) / 2) }
            }
            Bar {
                Repeater {
                    model: [["select", "arrow_selector_tool", qsTr("Select and move")], ["hand", "pan_tool", qsTr("Move the paper")], ["pen", "draw", qsTr("Pen")], ["marker", "ink_highlighter", qsTr("Highlighter")],
                            ["eraser", "ink_eraser", qsTr("Eraser")], ["line", "horizontal_rule", qsTr("Line")], ["arrow", "north_east", qsTr("Arrow")], ["rect", "rectangle", qsTr("Rectangle")],
                            ["ellipse", "circle", qsTr("Ellipse")], ["text", "text_fields", qsTr("Text")], ["note", "sticky_note_2", qsTr("Sticky note")]]
                    delegate: IconButton {
                        id: tool
                        required property var modelData
                        readonly property bool on: canvas.tool === modelData[0]
                        name: modelData[1]; tip: modelData[2]
                        icon.color: on ? win.m3.secondaryContainerInk : win.m3.surfaceVariantInk
                        Accessible.checkable: true
                        Accessible.checked: on
                        background: Rectangle { anchors.fill: parent; anchors.margins: 4; radius: height / 2; color: tool.on ? win.m3.secondaryContainer : tool.hovered || tool.visualFocus ? win.alpha(win.m3.surfaceInk, 0.08) : "transparent" }
                        onClicked: {
                            canvas.tool = modelData[0]
                            // Black notes hide their text, pale ink hides itself.
                            if (modelData[0] === "note" && canvas.ink.hslLightness < 0.6) canvas.ink = "#fff176"
                            else if (["pen", "text", "line", "arrow", "rect", "ellipse"].includes(modelData[0]) && canvas.ink.hslLightness > 0.68) canvas.ink = "#1e1e1e"
                        }
                    }
                }
            }
            Bar {
                Repeater {
                    model: ["#1e1e1e", "#e03131", "#f08c00", "#2f9e44", "#1971c2", "#7048e8", "#c2255c", "#868e96", "#fff176", "#b2f2bb", "#a5d8ff", "#ffc9c9"]
                    delegate: AbstractButton {
                        id: inkDot
                        required property string modelData
                        readonly property bool on: Qt.colorEqual(canvas.ink, modelData)
                        implicitWidth: win.sp(40); implicitHeight: win.sp(48)
                        text: qsTr("Colour %1").arg(modelData)
                        Accessible.checkable: true
                        Accessible.checked: on
                        onClicked: canvas.ink = modelData
                        background: Item { Rectangle { anchors.centerIn: parent; width: win.sp(28); height: width; radius: width / 2; color: inkDot.modelData; border { width: inkDot.on || inkDot.visualFocus ? 3 : 1; color: inkDot.on || inkDot.visualFocus ? win.m3.primary : win.m3.outline } } }
                    }
                }
                Item { width: 16; height: 1 }
                Repeater {
                    model: [2, 3, 6, 10]
                    delegate: AbstractButton {
                        id: nibDot
                        required property int modelData
                        readonly property bool on: canvas.nib === modelData
                        implicitWidth: win.sp(40); implicitHeight: win.sp(48)
                        text: qsTr("Width %1").arg(modelData)
                        Accessible.checkable: true
                        Accessible.checked: on
                        onClicked: canvas.nib = modelData
                        background: Item {
                            Rectangle { anchors.centerIn: parent; width: win.sp(36); height: width; radius: width / 2; color: nibDot.on ? win.m3.secondaryContainer : nibDot.hovered || nibDot.visualFocus ? win.alpha(win.m3.surfaceInk, 0.08) : "transparent" }
                            Rectangle { anchors.centerIn: parent; width: win.sp(4 + nibDot.modelData * 1.6); height: width; radius: width / 2; color: win.m3.surfaceInk }
                        }
                    }
                }
            }
        }
    }
    ModalDialog {
        id: boardText
        property bool answered
        function ask(t) { answered = false; boardWords.text = t; open() }
        function answer(t) { if (!answered) { answered = true; canvas.setText(t) } }
        property string was
        title: qsTr("Text")
        onOpened: { was = boardWords.text; boardWords.forceActiveFocus() }
        onClosed: { answer(was); boardView.contentItem.forceActiveFocus() }
        ScrollView {
            width: parent.width
            height: win.sp(140)
            TextArea { id: boardWords; wrapMode: TextEdit.Wrap; placeholderText: qsTr("Write…"); Accessible.name: qsTr("Text") }
        }
        footer: Options {
            ActionButton { kind: "outline"; text: qsTr("Cancel"); onClicked: boardText.close() }
            ActionButton { kind: "filled"; text: qsTr("Done"); onClicked: { Qt.inputMethod.commit(); boardText.answer(boardWords.text); boardText.close() } }
        }
    }
    ModalDialog {
        id: linkDialog
        property int from
        property int to
        function ask(a, b) { from = a; to = b; address.text = "https://"; open() }
        title: qsTr("Link")
        onOpened: address.forceActiveFocus()
        TextField { id: address; width: parent.width; placeholderText: qsTr("Address"); inputMethodHints: Qt.ImhUrlCharactersOnly; onAccepted: linkDialog.done() }
        function done() {
            Qt.inputMethod.commit()
            if (!address.text.trim()) return
            richText.link(rich.textDocument, from, to, address.text.trim())
            close()
            rich.forceActiveFocus()
        }
        footer: Options {
            ActionButton { kind: "outline"; text: qsTr("Cancel"); onClicked: linkDialog.close() }
            ActionButton { kind: "filled"; text: qsTr("Insert"); onClicked: linkDialog.done() }
        }
    }
    ModalDialog { // a browser's extension wants to be allowed
        id: clipAsk
        property bool allowed
        title: qsTr("Allow the web clipper?")
        closePolicy: Popup.NoAutoClose
        onAboutToShow: allowed = false
        onClosed: clipper.answer(allowed)
        contentItem: ColumnLayout { Label { Layout.fillWidth: true; wrapMode: Text.Wrap; text: qsTr("An extension in your browser wants to save pages to Qroku. It will see the names of your notebooks and tags, not your notes. Allow it only if you have just opened the web clipper.") } }
        footer: Options {
            ActionButton { kind: "outline"; text: qsTr("Refuse"); onClicked: clipAsk.close() }
            ActionButton { kind: "filled"; text: qsTr("Allow"); onClicked: { clipAsk.allowed = true; clipAsk.close() } }
        }
    }
    ModalDialog {
        visible: store.busy === "import" || store.busy === "export"
        title: store.busy === "export" ? qsTr("Exporting…") : qsTr("Importing…")
        closePolicy: Popup.NoAutoClose
        contentItem: ProgressBar { indeterminate: true }
    }
    ModalDialog {
        visible: store.busy === "signin"
        title: qsTr("Sign in to %1").arg(win.signInTo)
        closePolicy: Popup.NoAutoClose
        contentItem: ColumnLayout {
            spacing: 16
            Label { text: win.signInTo === "OneDrive" ? qsTr("Go on in your browser. Microsoft asks there whether Qroku may use your files.") : qsTr("Go on in your browser. %1 asks there whether an application may use your notes: that is Qroku. Then come back here.").arg(win.signInTo); wrapMode: Text.Wrap; Layout.fillWidth: true }
            ProgressBar { indeterminate: true; Layout.fillWidth: true }
        }
        footer: Options { ActionButton { kind: "outline"; text: qsTr("Cancel"); onClicked: store.stop() } }
    }
    ModalDialog {
        id: oneDriveDialog
        property string found
        property bool dropbox // or OneDrive
        function show(folders, onDropbox = false) {
            dropbox = onDropbox
            found = folders[0] ?? ""
            oneDriveFolder.text = found || ((dropbox ? win.onDropbox : win.onOneDrive) ? win.driveFolder : "Apps/Joplin")
            open()
        }
        readonly property string folder: oneDriveFolder.text.split("/").map(s => s.trim()).filter(s => s).join("/")
        function done() {
            Qt.inputMethod.commit()
            if (!folder || !oneDriveFolder.acceptableInput) return
            close()
            win.syncWith((dropbox ? "dropbox:" : "onedrive:") + folder)
        }
        title: qsTr("Folder on %1").arg(dropbox ? "Dropbox" : "OneDrive")
        onOpened: oneDriveFolder.forceActiveFocus()
        contentItem: ColumnLayout {
            spacing: 12
            RowLayout {
                spacing: 8
                Label { text: oneDriveDialog.dropbox ? store.dropbox : store.oneDrive; color: win.m3.surfaceVariantInk; elide: Text.ElideRight; Layout.fillWidth: true }
                ActionButton { kind: "outline"; text: qsTr("Other account…"); onClicked: { oneDriveDialog.close(); win.signIn(oneDriveDialog.dropbox ? "dropbox" : "") } }
            }
            TextField {
                id: oneDriveFolder
                Layout.fillWidth: true
                placeholderText: qsTr("Folder")
                validator: RegularExpressionValidator { regularExpression: /[^"*:<>?|\\]+/ } // what they allow
                onAccepted: oneDriveDialog.done()
            }
            Label {
                text: (oneDriveDialog.found ? qsTr("Joplin's folder was found.") : qsTr("Joplin's is “Apps/Joplin”, with “Apps” in the language of your account.")) + " "
                    + qsTr("The notes there and here are merged. A folder that does not exist is made.")
                color: win.m3.surfaceVariantInk; font.pixelSize: win.sp(14); wrapMode: Text.Wrap; Layout.fillWidth: true
            }
        }
        footer: Options {
            ActionButton { kind: "outline"; text: qsTr("Cancel"); onClicked: oneDriveDialog.close() }
            ActionButton { kind: "filled"; text: qsTr("Synchronise"); enabled: oneDriveDialog.folder && oneDriveFolder.acceptableInput; onClicked: oneDriveDialog.done() }
        }
    }
    component HttpWarning: Label {
        property string address
        visible: /^\s*http:/i.test(address)
        text: qsTr("With http:// anyone on the way can read your password and notes. Use https:// outside your own network.")
        color: win.m3.error; font.pixelSize: win.sp(14); wrapMode: Text.Wrap; Layout.fillWidth: true
    }
    ModalDialog { // the master password, of Joplin's encryption
        id: passwordDialog
        property bool fresh // to switch encryption on; otherwise the target is encrypted already
        function show(on) { fresh = on; masterPassword.clear(); masterAgain.clear(); open() }
        readonly property bool ready: masterPassword.text !== "" && (!fresh || masterAgain.text === masterPassword.text)
        function done() {
            Qt.inputMethod.commit()
            if (!ready) { if (fresh && masterAgain.text) win.toast(qsTr("The two passwords are not the same")); return }
            if (!store.setMasterPassword(masterPassword.text)) return
            close()
            win.encrypt(fresh ? "on" : win.encryptionAsked)
        }
        title: qsTr("End-to-end encryption")
        onOpened: masterPassword.forceActiveFocus()
        onClosed: { masterPassword.clear(); masterAgain.clear() }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                text: passwordDialog.fresh ? qsTr("Choose a master password. Your other devices, with Joplin or Qroku, will ask for it. If encryption was on here before, use the same one.")
                                           : qsTr("The notes on the target are encrypted. Give the master password that you chose in Joplin or Qroku.")
                wrapMode: Text.Wrap; Layout.fillWidth: true
            }
            TextField { id: masterPassword; Layout.fillWidth: true; placeholderText: qsTr("Master password"); echoMode: TextInput.Password; inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase; onAccepted: passwordDialog.fresh ? masterAgain.forceActiveFocus() : passwordDialog.done() }
            TextField { id: masterAgain; visible: passwordDialog.fresh; Layout.fillWidth: true; placeholderText: qsTr("Once more"); echoMode: TextInput.Password; inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase; onAccepted: passwordDialog.done() }
            Label {
                visible: passwordDialog.fresh
                text: qsTr("Nobody can recover this password. Write it down in a safe place. All notes are sent again now; let that finish before you go on with another device. On this device the notes stay unencrypted.")
                color: win.m3.surfaceVariantInk; font.pixelSize: win.sp(14); wrapMode: Text.Wrap; Layout.fillWidth: true
            }
        }
        footer: Options {
            ActionButton { kind: "outline"; text: qsTr("Cancel"); onClicked: passwordDialog.close() }
            ActionButton { kind: "filled"; text: passwordDialog.fresh ? qsTr("Switch on") : qsTr("Synchronise"); enabled: passwordDialog.ready || masterPassword.preeditText !== "" || masterAgain.preeditText !== ""; onClicked: passwordDialog.done() }
        }
    }
    ModalDialog {
        id: serverDialog
        function show() { serverAddress.text = win.syncName === "Joplin Server" ? decodeURI(syncSet.folder.slice(7)) : ""; open() }
        function done() {
            Qt.inputMethod.commit()
            if (!store.isAddress(serverAddress.text)) { win.toast(qsTr("This is not an address that Qroku can use")); return }
            close()
            win.signIn(serverAddress.text)
        }
        title: "Joplin Server"
        onOpened: serverAddress.forceActiveFocus()
        contentItem: ColumnLayout {
            spacing: 12
            TextField { id: serverAddress; Layout.fillWidth: true; placeholderText: qsTr("Address of your server"); inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase; onAccepted: serverDialog.done() }
            HttpWarning { address: serverAddress.text }
            Label {
                text: qsTr("You sign in on the server's own page, so Qroku never sees your password.") + " " + qsTr("The notes there and here are merged.")
                color: win.m3.surfaceVariantInk; font.pixelSize: win.sp(14); wrapMode: Text.Wrap; Layout.fillWidth: true
            }
        }
        footer: Options {
            ActionButton { kind: "outline"; text: qsTr("Cancel"); onClicked: serverDialog.close() }
            ActionButton { kind: "filled"; text: qsTr("Sign in"); enabled: serverAddress.text.trim() !== "" || serverAddress.preeditText !== ""; onClicked: serverDialog.done() }
        }
    }
    ModalDialog {
        id: s3Dialog
        function show() {
            const had = win.onS3 ? store.s3() : {}
            s3Address.text = had.address ?? ""
            s3Bucket.text = had.bucket ?? ""
            s3Region.text = had.region ?? ""
            s3Key.text = had.key ?? ""
            s3Path.checked = had.pathStyle ?? false
            s3Secret.clear()
            open()
        }
        readonly property bool ready: [s3Address, s3Bucket, s3Key].every(f => f.text.trim() !== "") && (s3Secret.text !== "" || win.onS3)
        function done() {
            Qt.inputMethod.commit()
            if (!ready) return
            const where = store.setS3(s3Address.text, s3Bucket.text.trim(), s3Region.text.trim(), s3Key.text.trim(), s3Secret.text.trim(), s3Path.checked)
            if (!where) { win.toast(qsTr("This is not an address and bucket that Qroku can use")); return }
            s3Secret.clear()
            close()
            win.syncWith(where)
        }
        title: "S3"
        onOpened: s3Address.forceActiveFocus()
        contentItem: ColumnLayout {
            spacing: 12
            TextField { id: s3Address; Layout.fillWidth: true; placeholderText: qsTr("Address, such as s3.eu-west-1.amazonaws.com"); inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase; onAccepted: s3Bucket.forceActiveFocus() }
            HttpWarning { address: s3Address.text }
            RowLayout {
                spacing: 12
                TextField { id: s3Bucket; Layout.fillWidth: true; Layout.preferredWidth: 1; placeholderText: qsTr("Bucket"); inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText; onAccepted: s3Region.forceActiveFocus() }
                TextField { id: s3Region; Layout.fillWidth: true; Layout.preferredWidth: 1; placeholderText: qsTr("Region (may be empty)"); inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText; onAccepted: s3Key.forceActiveFocus() }
            }
            TextField { id: s3Key; Layout.fillWidth: true; placeholderText: qsTr("Access key"); inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText; onAccepted: s3Secret.forceActiveFocus() }
            TextField { id: s3Secret; Layout.fillWidth: true; placeholderText: win.onS3 ? qsTr("Secret key (empty: as before)") : qsTr("Secret key"); echoMode: TextInput.Password; inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase; onAccepted: s3Dialog.done() }
            Switch { id: s3Path; text: qsTr("Force path style"); Layout.fillWidth: true }
            Label {
                text: qsTr("The same settings as in Joplin. The bucket has to exist, for these notes only.") + " " + qsTr("The notes there and here are merged.")
                color: win.m3.surfaceVariantInk; font.pixelSize: win.sp(14); wrapMode: Text.Wrap; Layout.fillWidth: true
            }
        }
        footer: Options {
            ActionButton { kind: "outline"; text: qsTr("Cancel"); onClicked: { s3Secret.clear(); s3Dialog.close() } }
            ActionButton { kind: "filled"; text: qsTr("Synchronise"); enabled: s3Dialog.ready || s3Secret.preeditText !== ""; onClicked: s3Dialog.done() }
        }
    }
    ModalDialog {
        id: webDavDialog
        property bool cloud: true // Nextcloud, or any other WebDAV server
        readonly property bool again: win.onWebDav && cloud === (win.syncName === "Nextcloud") // set up already: the password may stay empty
        function show(nextcloud) {
            cloud = nextcloud
            const url = again ? decodeURI(syncSet.folder.slice(7)) : "", at = url.lastIndexOf("/")
            davAddress.text = cloud ? url.slice(0, Math.max(0, at)) : url
            davFolder.text = cloud && url ? url.slice(at + 1) : "Joplin"
            davUser.text = again ? store.webDavUser() : ""
            davPassword.clear()
            open()
        }
        readonly property bool ready: davAddress.text.trim() !== "" && davUser.text.trim() !== "" && (davPassword.text !== "" || again)
        function done() {
            Qt.inputMethod.commit()
            if (!ready) return
            const folder = davFolder.text.split("/").map(s => s.trim()).filter(s => s).join("/")
            const where = store.setWebDav(davAddress.text, cloud, folder, davUser.text.trim(), davPassword.text)
            if (!where) { win.toast(qsTr("This is not an address that Qroku can use")); return }
            davPassword.clear()
            close()
            win.syncWith(where)
        }
        title: cloud ? "Nextcloud" : "WebDAV"
        onOpened: davAddress.forceActiveFocus()
        contentItem: ColumnLayout {
            spacing: 12
            TextField { id: davAddress; Layout.fillWidth: true; placeholderText: webDavDialog.cloud ? qsTr("Address of your Nextcloud") : qsTr("Address of the folder"); inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase; onAccepted: davUser.forceActiveFocus() }
            HttpWarning { address: davAddress.text }
            TextField { id: davUser; Layout.fillWidth: true; placeholderText: qsTr("User name"); inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText; onAccepted: davPassword.forceActiveFocus() }
            TextField { id: davPassword; Layout.fillWidth: true; placeholderText: webDavDialog.again ? qsTr("Password (empty: as before)") : qsTr("Password"); echoMode: TextInput.Password; inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase; onAccepted: webDavDialog.done() }
            TextField { id: davFolder; visible: webDavDialog.cloud; Layout.fillWidth: true; placeholderText: qsTr("Folder"); onAccepted: webDavDialog.done() }
            Label {
                text: (webDavDialog.cloud ? qsTr("Best with an app password, from Nextcloud's settings under Security. With two-factor sign-in it needs one.") : qsTr("The same address as in Joplin.")) + " "
                    + qsTr("The notes there and here are merged. A folder that does not exist is made.")
                color: win.m3.surfaceVariantInk; font.pixelSize: win.sp(14); wrapMode: Text.Wrap; Layout.fillWidth: true
            }
        }
        footer: Options {
            ActionButton { kind: "outline"; text: qsTr("Cancel"); onClicked: { davPassword.clear(); webDavDialog.close() } }
            ActionButton { kind: "filled"; text: qsTr("Synchronise"); enabled: webDavDialog.ready || davPassword.preeditText !== ""; onClicked: webDavDialog.done() }
        }
    }
    ModalDialog { // goes to a note, links to one, or lists those that link here
        id: goDialog
        property string job: "open" // open | link | back
        property var found: []
        function show(what) {
            if (what !== "open" && !win.open) return
            job = what
            goText.clear()
            seek()
            open()
        }
        function seek() {
            const t = goText.text.trim()
            found = job === "back" ? store.linksTo(win.note.id)
                  : t.startsWith("#") ? win.tags.filter(x => x.title.includes(t.slice(1).toLowerCase())).map(x => ({view: "tag:" + x.id, title: "#" + x.title, folder: ""}))
                  : t.startsWith("@") ? win.folders.filter(x => x.title.toLowerCase().includes(t.slice(1).toLowerCase())).map(x => ({view: x.id, title: x.title, folder: ""}))
                  : store.find(t).filter(n => job !== "link" || n.id !== win.note.id)
            goList.currentIndex = found.length ? 0 : -1
        }
        function use(x) {
            if (!x) return
            close()
            if (job === "link") { if (x.id) win.insertInline(win.linkTo(x.title, x.id)) }
            else if (x.view) { if (win.leave()) win.show(x.view) }
            else win.goTo(x.id)
        }
        rightPadding: 8 // the scroll bar goes in the margin
        title: job === "link" ? qsTr("Link to a note") : job === "back" ? qsTr("Links to this note") : qsTr("Go to")
        width: Math.min(win.width - 32, win.sp(520))
        height: Math.min(win.height - 32, win.sp(520))
        onOpened: if (job !== "back") goText.forceActiveFocus()
        contentItem: ColumnLayout {
            spacing: 12
            TextField {
                id: goText
                visible: goDialog.job !== "back"
                Layout.fillWidth: true
                Layout.rightMargin: 16
                placeholderText: goDialog.job === "link" ? qsTr("Title") : qsTr("Title, #tag or @notebook")
                onTextChanged: goDialog?.seek() // null while the window closes
                onAccepted: goDialog.use(goDialog.found[goList.currentIndex])
                Keys.onDownPressed: goList.incrementCurrentIndex()
                Keys.onUpPressed: goList.decrementCurrentIndex()
            }
            ListView {
                id: goList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: goDialog.found
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ThinBar {}
                delegate: ItemDelegate {
                    required property var modelData
                    required property int index
                    width: ListView.view.width - 16
                    height: win.sp(modelData.folder ? 56 : 48)
                    highlighted: goDialog.job !== "back" && ListView.isCurrentItem
                    onClicked: goDialog.use(modelData)
                    Accessible.name: modelData.title
                    contentItem: ColumnLayout {
                        spacing: 0
                        Label { text: modelData.title || qsTr("Untitled"); textFormat: Text.PlainText; elide: Text.ElideRight; Layout.fillWidth: true }
                        Label { text: modelData.folder; visible: text; textFormat: Text.PlainText; color: win.m3.surfaceVariantInk; font.pixelSize: win.sp(12); elide: Text.ElideRight; Layout.fillWidth: true }
                    }
                }
                Label { anchors.centerIn: parent; visible: goList.count === 0; text: goDialog.job === "back" ? qsTr("No note links here") : qsTr("Nothing found"); color: win.m3.surfaceVariantInk }
            }
        }
        footer: Options { ActionButton { kind: "outline"; text: qsTr("Close"); onClicked: goDialog.close() } }
    }
    ModalDialog {
        id: keysDialog
        function show(vim) {
            if (opened) return
            keysText.clear()
            open()
            keysList.positionViewAtIndex(vim ? Math.max(0, all.findIndex(k => k[0].startsWith("Vi"))) : 0, ListView.Beginning)
        }
        // [section, keys with spaces between them, what they do]
        readonly property var own: [
            [qsTr("Anywhere"), "Ctrl+N", qsTr("New note")], [qsTr("Anywhere"), "Ctrl+T", qsTr("New to-do")],
            [qsTr("Anywhere"), "Ctrl+P", qsTr("Go to a note, a tag or a notebook")], [qsTr("Anywhere"), "Ctrl+F", qsTr("Search")],
            [qsTr("Anywhere"), "Ctrl+E", qsTr("Next editor mode")], [qsTr("Anywhere"), "Ctrl+S", qsTr("Synchronise")],
            [qsTr("Anywhere"), "F1 Ctrl+/", qsTr("This window")],
            [qsTr("Writing"), "Ctrl+B Ctrl+I", qsTr("Bold, italic")], [qsTr("Writing"), "Ctrl+Shift+X Ctrl+Shift+H", qsTr("Strike out, highlight")],
            [qsTr("Writing"), "Ctrl+K", qsTr("Link")], [qsTr("Writing"), "Ctrl+Z Ctrl+Shift+Z", qsTr("Undo, redo")],
            [qsTr("Writing"), "Tab Shift+Tab", qsTr("List item one level in or out")], [qsTr("Writing"), "Shift+Enter", qsTr("New line in the same list item")],
            [qsTr("List of notes"), "Ctrl+Click Shift+Click", qsTr("Choose one more, or all up to there")], [qsTr("List of notes"), "Ctrl+A Esc", qsTr("Choose all, or none")],
            [qsTr("List of notes"), "Del", qsTr("Move the chosen ones to the trash")],
            [qsTr("Whiteboard"), "Ctrl+Z Ctrl+Shift+Z", qsTr("Undo, redo")], [qsTr("Whiteboard"), "Del", qsTr("Delete what is selected")], [qsTr("Whiteboard"), "Esc", qsTr("Back to the note")]
        ]
        readonly property var vim: [
            ["Vi · " + qsTr("Modes"), "i a", qsTr("Insert before or after the cursor")], ["Vi · " + qsTr("Modes"), "I A", qsTr("Insert at the start or the end of the line")],
            ["Vi · " + qsTr("Modes"), "o O", qsTr("New line below or above")], ["Vi · " + qsTr("Modes"), "R", qsTr("Write over the text")],
            ["Vi · " + qsTr("Modes"), "v V", qsTr("Select letters or lines")], ["Vi · " + qsTr("Modes"), "Esc Ctrl+[", qsTr("Back to normal mode")],
            ["Vi · " + qsTr("Modes"), "Ctrl+W Ctrl+H", qsTr("While inserting: delete the word or the letter before")],
            ["Vi · " + qsTr("Movement"), "h j k l", qsTr("Left, down, up, right")], ["Vi · " + qsTr("Movement"), "gj gk", qsTr("Down and up within wrapped lines")],
            ["Vi · " + qsTr("Movement"), "w b", qsTr("Next word, word before")], ["Vi · " + qsTr("Movement"), "e ge", qsTr("End of the word, or of the one before")],
            ["Vi · " + qsTr("Movement"), "0 ^", qsTr("Start of the line, its first letter")], ["Vi · " + qsTr("Movement"), "$ g_", qsTr("End of the line, its last letter")],
            ["Vi · " + qsTr("Movement"), "gg G 5G", qsTr("First line, last line, line 5")], ["Vi · " + qsTr("Movement"), "H M L", qsTr("Top, middle and bottom of the view")],
            ["Vi · " + qsTr("Movement"), "{ }", qsTr("Paragraph before, next paragraph")], ["Vi · " + qsTr("Movement"), "%", qsTr("The matching bracket")],
            ["Vi · " + qsTr("Movement"), "fx tx Fx Tx", qsTr("To the next x in the line, or just before it; capitals go back")], ["Vi · " + qsTr("Movement"), "; ,", qsTr("The same again, or the other way")],
            ["Vi · " + qsTr("Movement"), "Ctrl+D Ctrl+U", qsTr("Half a page down or up")], ["Vi · " + qsTr("Movement"), "zt zz zb", qsTr("Bring this line to the top, the middle or the bottom")],
            ["Vi · " + qsTr("Editing"), "3w 2dd", qsTr("A number in front repeats")], ["Vi · " + qsTr("Editing"), "d c y", qsTr("Delete, change or copy up to a movement, as in dw or c$")],
            ["Vi · " + qsTr("Editing"), "dd cc yy", qsTr("The same with whole lines")], ["Vi · " + qsTr("Editing"), "iw ip i\" i( it", qsTr("In a word, paragraph, quotes, brackets or tags, as in ciw; with a instead of i, all of it")],
            ["Vi · " + qsTr("Editing"), "x r", qsTr("Delete or replace a letter")], ["Vi · " + qsTr("Editing"), "~ gu gU", qsTr("Switch the case, small letters, capitals")],
            ["Vi · " + qsTr("Editing"), "J gJ", qsTr("Join lines, with or without a space")], ["Vi · " + qsTr("Editing"), ">> <<", qsTr("Indent more or less")],
            ["Vi · " + qsTr("Editing"), "u Ctrl+R", qsTr("Undo, redo")], ["Vi · " + qsTr("Editing"), ".", qsTr("Repeat the last change")],
            ["Vi · " + qsTr("Editing"), "p P", qsTr("Paste after or before the cursor")], ["Vi · " + qsTr("Editing"), "\"ayy \"ap", qsTr("Copy into register a, paste from it")],
            ["Vi · " + qsTr("Editing"), "\"+p", qsTr("Paste from the clipboard")],
            ["Vi · " + qsTr("Searching and replacing"), "/abc ?abc", qsTr("Search onwards or backwards")], ["Vi · " + qsTr("Searching and replacing"), "n N *", qsTr("Next, the one before, the word under the cursor")],
            ["Vi · " + qsTr("Searching and replacing"), ":s/a/b/g :%s/a/b/g", qsTr("Replace in this line, or everywhere")], ["Vi · " + qsTr("Searching and replacing"), ":g/a/d :v/a/d", qsTr("Delete the lines with this text, or without it")],
            ["Vi · " + qsTr("Searching and replacing"), ":12 :2,5d", qsTr("Go to line 12, delete lines 2 to 5")],
            ["Vi · " + qsTr("Marks and macros"), "ma `a 'a", qsTr("Mark this place, go there, or to its line")], ["Vi · " + qsTr("Marks and macros"), "``", qsTr("Back to where you jumped from")],
            ["Vi · " + qsTr("Marks and macros"), "qa q", qsTr("Record macro a, stop recording")], ["Vi · " + qsTr("Marks and macros"), "@a @@", qsTr("Run macro a, run it again")],
            ["Vi · " + qsTr("Note"), ":w :q ZZ", qsTr("Save, or save and leave the note")], ["Vi · " + qsTr("Note"), ":h", qsTr("This window")]
        ]
        readonly property var all: win.viOn ? own.concat(vim) : own
        readonly property var found: {
            const t = keysText.text.trim().toLowerCase()
            return t ? all.filter(k => k.some(x => x.toLowerCase().includes(t))) : all
        }
        readonly property bool mac: Qt.platform.os === "osx"
        function named(key, vim) { return !mac ? key : vim ? key.replace("Ctrl+", "⌃") : key.replace("Ctrl+", "⌘").replace("Shift+", "⇧") }
        rightPadding: 8 // the scroll bar goes in the margin
        title: qsTr("Keyboard shortcuts")
        width: Math.min(win.width - 32, win.sp(640))
        height: Math.min(win.height - 32, win.sp(640))
        onOpened: keysText.forceActiveFocus()
        contentItem: ColumnLayout {
            spacing: 12
            TextField { id: keysText; Layout.fillWidth: true; Layout.rightMargin: 16; placeholderText: qsTr("Key or what it does") }
            ListView {
                id: keysList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: keysDialog.found
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ThinBar {}
                delegate: Column {
                    id: keyRow
                    required property var modelData
                    required property int index
                    readonly property bool first: index === 0 || keysDialog.found[index - 1]?.[0] !== modelData[0]
                    width: ListView.view.width - 16
                    Label { visible: keyRow.first; text: keyRow.modelData[0]; topPadding: keyRow.index ? 16 : 0; bottomPadding: 4; color: win.m3.primary; font.weight: Font.Medium }
                    RowLayout {
                        width: parent.width
                        spacing: 12
                        Flow {
                            Layout.preferredWidth: Math.min(win.sp(220), keyRow.width * 0.45)
                            Layout.topMargin: 4; Layout.bottomMargin: 4
                            spacing: 4
                            Repeater {
                                model: keyRow.modelData[1].split(" ")
                                Rectangle {
                                    required property string modelData
                                    width: Math.max(height, cap.implicitWidth + 14); height: win.sp(26); radius: 6
                                    color: win.m3.surfaceContainerHighest
                                    border.color: win.m3.outlineVariant
                                    Label { id: cap; anchors.centerIn: parent; text: keysDialog.named(parent.modelData, keyRow.modelData[0].startsWith("Vi")); textFormat: Text.PlainText; font.family: "monospace"; font.pixelSize: win.sp(13) }
                                }
                            }
                        }
                        Label { text: keyRow.modelData[2]; textFormat: Text.PlainText; wrapMode: Text.Wrap; Layout.fillWidth: true }
                    }
                }
                Label { anchors.centerIn: parent; visible: keysList.count === 0; text: qsTr("Nothing found"); color: win.m3.surfaceVariantInk }
            }
        }
        footer: Options { ActionButton { kind: "filled"; text: qsTr("Close"); onClicked: keysDialog.close() } }
    }
    ModalDialog {
        id: tagDialog
        property var ids: []
        property var chosen: [] // the tags that all of them have
        function show(notes = [win.note.id]) { ids = notes; read(); tagText.clear(); open() }
        function read() { chosen = ids.map(id => store.tagsOf(id)).reduce((a, b) => a.filter(t => b.includes(t))) }
        function add(title) { Qt.inputMethod.commit(); if (store.tagNotes(ids, title.split(","), [])) read(); tagText.clear() }
        function remove(title) { if (store.tagNotes(ids, [], [title])) read() }
        readonly property var others: win.tags.filter(t => !chosen.includes(t.title) && t.title.includes(tagText.text.trim().toLowerCase())).slice(0, 12)
        component Chip: AbstractButton {
            id: chip
            property bool on: false
            padding: 12
            implicitHeight: win.sp(40)
            contentItem: RowLayout {
                spacing: 6
                Label { text: chip.text; textFormat: Text.PlainText; color: chip.on ? win.m3.secondaryContainerInk : win.m3.surfaceVariantInk; elide: Text.ElideRight; Layout.maximumWidth: win.sp(220) }
                IconImage { visible: chip.on; source: "data/icons/close.svg"; sourceSize: Qt.size(win.sp(16), win.sp(16)); color: win.m3.secondaryContainerInk }
            }
            background: Rectangle {
                radius: 8
                color: chip.on ? win.m3.secondaryContainer : chip.hovered ? win.alpha(win.m3.surfaceInk, 0.08) : "transparent"
                border { width: chip.on ? 0 : 1; color: win.m3.outlineVariant }
                FocusRing { control: chip }
            }
        }
        title: qsTr("Tags")
        onOpened: tagText.forceActiveFocus()
        contentItem: ColumnLayout {
            spacing: 12
            TextField { id: tagText; Layout.fillWidth: true; placeholderText: qsTr("New tag"); onAccepted: if (text.trim()) tagDialog.add(text) }
            Flow {
                Layout.fillWidth: true
                spacing: 8
                visible: tagDialog.chosen.length > 0
                Repeater { model: tagDialog.chosen; Chip { required property string modelData; on: true; text: modelData; Accessible.name: qsTr("Remove %1").arg(modelData); onClicked: tagDialog.remove(modelData) } }
            }
            Label { visible: tagDialog.others.length > 0; text: qsTr("Used before"); color: win.m3.primary; font.weight: Font.Medium }
            Flow {
                Layout.fillWidth: true
                spacing: 8
                Repeater { model: tagDialog.others; Chip { required property var modelData; text: modelData.title; onClicked: tagDialog.add(modelData.title) } }
            }
        }
        footer: Options {
            ActionButton { kind: "outline"; text: qsTr("Add"); enabled: tagText.text.trim() !== "" || tagText.preeditText !== ""; onClicked: tagDialog.add(tagText.text) }
            ActionButton { kind: "filled"; text: qsTr("Done"); onClicked: { if (tagText.text.trim()) tagDialog.add(tagText.text); tagDialog.close() } }
        }
    }
    ModalDialog {
        id: attachmentDialog
        property string file
        property bool safe: true
        function show(id, a) { file = id; title = a.title; safe = a.safe; open() }
        contentItem: Label {
            wrapMode: Text.Wrap
            text: attachmentDialog.safe ? qsTr("Another app shows a copy. What you change there does not come back to the note.")
                                        : qsTr("This kind of file can start programs. Open it only if you trust where the note came from.")
            color: attachmentDialog.safe ? win.m3.surfaceVariantInk : win.m3.error
        }
        footer: Options {
            ActionButton { kind: "outline"; text: qsTr("Cancel"); onClicked: attachmentDialog.close() }
            ActionButton {
                kind: "outline"; text: qsTr("Save as…")
                onClicked: { const id = attachmentDialog.file; attachmentDialog.close(); win.pick({mode: "save", title: qsTr("Save as…"), name: attachmentDialog.title, folder: StandardPaths.DocumentsLocation, filters: [[qsTr("All files"), ["*"]]], then: (url) => { if (store.saveAttachment(id, url)) win.toast(qsTr("Saved")) }}) }
            }
            ActionButton { kind: attachmentDialog.safe ? "filled" : "danger"; text: qsTr("Open"); onClicked: { attachmentDialog.close(); if (!store.openAttachment(attachmentDialog.file)) win.toast(qsTr("No app opened it")) } }
        }
    }
    ModalDialog {
        id: historyDialog
        property var versions: []
        property var lines: []
        property int shown: 0
        readonly property bool since: historyMode.current === 1
        readonly property color green: win.dark ? "#66bb6a" : "#2e7d32"
        readonly property color red: win.dark ? "#ef5350" : "#c62828"
        onGreenChanged: if (opened) compare()
        function show() {
            if (!win.flush()) return
            versions = store.history(win.note.id)
            shown = 0
            historyMode.current = 0
            compare()
            open()
        }
        // One step, from the version before to this one; or all that came after this one.
        function compare() {
            const v = versions[shown]
            if (!v) return
            const from = since ? v.id : versions[shown + 1]?.id ?? -1, to = since ? 0 : v.id
            lines = store.changes(win.note.id, from, to, String(win.alpha(green, 0.4)), String(win.alpha(red, 0.4)))
            changeList.positionViewAtBeginning()
        }
        function when(v) { return v.id ? v.time.toLocaleString(Qt.locale(), Locale.ShortFormat) : qsTr("Now") }
        title: qsTr("History")
        width: Math.min(win.width - 32, win.sp(860))
        height: Math.min(win.height - 32, win.sp(720))
        contentItem: ColumnLayout {
            spacing: 12
            GridLayout {
                columns: historyDialog.width < win.sp(560) ? 1 : 2
                columnSpacing: 12
                Layout.fillWidth: true
                ComboBox {
                    id: versionBox
                    Layout.fillWidth: true
                    model: historyDialog.versions.map(v => historyDialog.when(v) + "   +" + v.added + " −" + v.removed)
                    currentIndex: historyDialog.shown
                    onActivated: (i) => { historyDialog.shown = i; historyDialog.compare() }
                    Accessible.name: qsTr("Version")
                }
                Segmented {
                    id: historyMode
                    options: [qsTr("This change"), qsTr("Since then")]
                    onPicked: (i) => { current = i; historyDialog.compare() }
                }
            }
            ListView {
                id: changeList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: historyDialog.lines
                ScrollBar.vertical: ThinBar {}
                delegate: Rectangle {
                    id: change
                    required property var modelData
                    readonly property string kind: modelData.kind
                    width: ListView.view.width - win.gutter(ListView.view)
                    height: changeText.implicitHeight + (kind === "@" ? 12 : 6)
                    color: kind === "+" ? win.alpha(historyDialog.green, 0.18) : kind === "-" ? win.alpha(historyDialog.red, 0.18) : "transparent"
                    Label { // the line's number where it is, and the sign
                        id: changeSign
                        width: win.sp(56)
                        y: 3
                        horizontalAlignment: Text.AlignRight
                        text: change.kind === "@" ? "⋯" : ((change.kind === "-" ? change.modelData.before : change.modelData.after) || "") + (change.kind === " " ? "   " : change.kind === "-" ? " −" : " +")
                        color: win.m3.surfaceVariantInk
                        font.family: "monospace"
                        font.pixelSize: win.sp(12)
                    }
                    Label {
                        id: changeText
                        x: changeSign.width + 10; y: change.kind === "@" ? 6 : 3
                        width: parent.width - x - 6
                        text: change.kind === "@" ? qsTr("%1 unchanged lines").arg(change.modelData.before) : "<span style='white-space:pre-wrap'>" + change.modelData.text + "</span>"
                        textFormat: change.kind === "@" ? Text.PlainText : Text.RichText
                        color: change.kind === "@" ? win.m3.surfaceVariantInk : win.m3.surfaceInk
                        font.pixelSize: win.sp(change.kind === "@" ? 12 : 14)
                        wrapMode: Text.Wrap
                        Accessible.name: (change.kind === "+" ? qsTr("Added") + ": " : change.kind === "-" ? qsTr("Removed") + ": " : "") + text.replace(/<[^>]*>/g, "")
                    }
                }
                Label {
                    anchors.centerIn: parent
                    width: parent.width - 32
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    visible: changeList.count === 0
                    text: qsTr("Nothing changed")
                    color: win.m3.surfaceVariantInk
                }
            }
            Label {
                text: qsTr("Versions stay on this device for 90 days.")
                color: win.m3.surfaceVariantInk; font.pixelSize: win.sp(12); wrapMode: Text.Wrap; Layout.fillWidth: true
            }
        }
        footer: Options {
            ActionButton { kind: "outline"; text: qsTr("Close"); onClicked: historyDialog.close() }
            ActionButton {
                kind: "filled"
                text: qsTr("Restore this version")
                visible: !win.note.trashed
                enabled: (historyDialog.versions[historyDialog.shown]?.id ?? 0) > 0
                onClicked: {
                    if (!store.restoreVersion(win.note.id, historyDialog.versions[historyDialog.shown].id)) return
                    win.pull()
                    historyDialog.close()
                    win.toast(qsTr("Version restored. The one before is in the history."))
                }
            }
        }
    }
    ModalDialog {
        id: report
        function show(heading, text) { title = heading; reportText.text = text; open() }
        contentItem: Label { id: reportText; wrapMode: Text.Wrap; textFormat: Text.PlainText }
        footer: Options { ActionButton { kind: "outline"; text: qsTr("Close"); onClicked: report.close() } }
    }

    Popup {
        id: snack
        parent: Overlay.overlay
        x: (parent.width - width) / 2
        y: parent.height - height - win.sp(88)
        width: Math.min(implicitWidth, win.width - 32)
        closePolicy: Popup.NoAutoClose
        padding: 14
        background: Rectangle { radius: 8; color: win.m3.inverseSurface }
        contentItem: Label { id: snackLabel; color: win.m3.inverseSurfaceInk; wrapMode: Text.Wrap; textFormat: Text.PlainText }
        Timer { id: snackTimer; interval: 4000; onTriggered: snack.close() }
    }
}
