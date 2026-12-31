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
    property string freshId: "" // a note just made: dropped again if left empty
    property bool closeAnyway: false
    readonly property string viewTitle: search.text.trim() ? qsTr("Search results")
                                      : view === "all" ? qsTr("All notes") : view === "trash" ? qsTr("Trash")
                                      : view.startsWith("tag:") ? "#" + (tags.find(t => "tag:" + t.id === view)?.title ?? "")
                                      : folderTitle(view)

    function folderTitle(id) { return folders.find(f => f.id === id)?.title ?? "" }

    function reload() {
        folders = store.folders()
        tags = store.tags()
        if (view !== "all" && view !== "trash" && !folders.some(f => f.id === view) && !tags.some(t => "tag:" + t.id === view)) view = "all"
        const y = noteList.contentY
        notes = store.notes(view, search.text, look.sort)
        noteList.contentY = Math.max(0, Math.min(y, noteList.contentHeight - noteList.height))
    }
    function openSettings() {
        Qt.inputMethod.commit()
        flush()
        drawer.close()
        settingsOpen = true
    }
    function show(v) {
        settingsOpen = false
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
        body.text = savedBody = n.body
        body.cursorPosition = Math.min(cursor, body.length)
        loading = false
        dirty = false
        note = n
        if (mode === "rich") richLoad()
    }

    // ---- synchronising
    readonly property bool syncing: store.busy === "sync"
    property string syncError: ""
    property bool syncAsked: false // by hand, so say how it went
    function sync(asked) {
        if (!syncSet.folder || !store.ready) return
        if (store.busy) { syncTimer.restart(); return }
        flush()
        syncTimer.stop()
        syncAsked = asked
        store.sync(syncSet.folder, qsTr("Conflicts"))
    }
    function chooseSyncFolder() {
        pick({mode: "folder", title: qsTr("Choose the sync folder"), then: (url) => { store.resetSync(url); syncSet.last = 0; syncSet.folder = url; sync(true) }})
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
        property string folder: ""
        property double last: 0 // ms since the epoch
    }
    Timer { id: syncTimer; interval: 5000; onTriggered: win.sync(false) } // a moment after the last change
    Timer { interval: 300000; repeat: true; running: syncSet.folder !== ""; onTriggered: win.sync(false) }
    function refreshNote() { if (open) note = store.note(note.id) }
    function create(todo) {
        if (!leave()) return
        settingsOpen = false
        let folder = folders.some(f => f.id === view) ? view : look.lastFolder
        if (!folders.some(f => f.id === folder)) folder = folders[0]?.id ?? store.newFolder(qsTr("My notes"))
        if (!folder) return
        look.lastFolder = folder
        search.clear()
        if (view === "trash" || view.startsWith("tag:")) view = "all"
        const id = store.newNote(folder, todo)
        if (!id) return
        openNote(id)
        freshId = id
        if (look.mode === "view") setMode("edit")
        titleField.forceActiveFocus()
    }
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
            filePicker.nameFilters = phone ? [] : o.filters.map(f => f[0] + " (" + f[1].join(" ") + ")")
            if (o.name) filePicker.selectedFile = StandardPaths.writableLocation(StandardPaths.DocumentsLocation) + "/" + encodeURIComponent(o.name)
        }
        native_.open()
    }
    function importFrom(mode) {
        pick({mode: mode, title: mode === "folder" ? qsTr("Import a folder") : qsTr("Import a file"),
              filters: [[qsTr("Notes"), ["*.jex", "*.tar", "*.enex", "*.md", "*.markdown", "*.html", "*.htm", "*.txt"]], [qsTr("All files"), ["*"]]],
              then: (url) => store.importNotes(url, qsTr("Imported"))})
    }
    function exportAll(format) {
        if (!flush()) return
        pick({mode: format === "jex" ? "save" : "folder", title: format === "jex" ? qsTr("Export a JEX file") : qsTr("Export to a folder"),
              name: "qroku-" + new Date().toLocaleDateString(Qt.locale("C"), "yyyy-MM-dd") + ".jex", suffix: "jex", filters: [[qsTr("Joplin archives"), ["*.jex"]]],
              then: (url) => store.exportNotes(url, format)})
    }
    function exportNote(format) {
        if (!flush()) return
        const id = note.id, name = (titleField.text.trim() || qsTr("Untitled")).replace(/[\x00-\x1f<>:"\/\\|?*]+/g, "_").replace(/^[. ]+|[. ]+$/g, "").slice(0, 60)
        pick({mode: "save", title: format === "pdf" ? qsTr("Save as PDF") : qsTr("Save as HTML"), name: (name || qsTr("Untitled")) + "." + format, suffix: format,
              filters: [[format.toUpperCase(), ["*." + format]]], then: (url) => store.exportNotes(url, format, id)})
    }

    function toast(msg) {
        snackLabel.text = msg
        snack.open()
        snackTimer.restart()
    }

    Connections {
        target: store
        function onChanged() { Qt.callLater(win.reload); if (syncSet.folder) syncTimer.restart() }
        function onSynced(r) {
            win.syncError = r.error
            if (!r.error) syncSet.last = Date.now()
            if (r.changed) win.pull()
            if (r.conflicts) win.toast(qsTr("Changed on two devices: %1. The version from here is in “%2”.").arg(r.conflicts).arg(qsTr("Conflicts")))
            else if (win.syncAsked) win.toast(r.error ? qsTr("Not synchronised: %1").arg(r.error) : qsTr("Synchronised: %1 sent, %2 received").arg(r.uploaded + r.removedThere).arg(r.downloaded + r.removedHere))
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
            win.flush()
        }
    }
    // Android's Back: one step up. At the top it is off, and Qt puts the app in the background.
    Shortcut {
        sequences: ["Back"]
        enabled: Qt.platform.os === "android" && (drawer.visible || win.settingsOpen || (win.narrow && win.open) || search.text !== "")
        onActivated: drawer.visible ? drawer.close() : win.settingsOpen ? win.settingsOpen = false : win.narrow && win.open ? win.leave() : search.clear()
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
        if (flush() || closeAnyway) return true
        closeAnyway = true // toast() told why; a second try gets out
        return false
    }
    function quit() {
        if (flushOrGiveUp()) { leave(); Qt.exit(0) }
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
        function onCreateRequested(todo) { win.present(); win.create(todo) }
        function onQuitRequested() { win.quit() }
    }
    Component.onCompleted: {
        if (store.ready) { reload(); sync(false) }
        else broken.open()
    }

    Shortcut { sequences: [StandardKey.New]; onActivated: win.create(false) }
    Shortcut { sequence: "Ctrl+T"; onActivated: win.create(true) }
    Shortcut { sequence: "Ctrl+S"; enabled: syncSet.folder !== ""; onActivated: win.sync(true) }
    Shortcut { sequences: [StandardKey.Find]; onActivated: { win.settingsOpen = false; if (!win.narrow || win.leave()) search.forceActiveFocus() } }
    Shortcut { sequence: "Ctrl+E"; enabled: win.open && !win.settingsOpen; onActivated: win.nextMode() }
    Shortcut { sequences: [StandardKey.Bold]; enabled: win.writer.activeFocus; onActivated: win.format("bold") }
    Shortcut { sequences: [StandardKey.Italic]; enabled: win.writer.activeFocus; onActivated: win.format("italic") }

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
    function edited() { if (!loading) { dirty = true; saveTimer.restart() } }
    // The format bar: marks in the source, or formats in the rich text.
    function format(what) {
        if (mode !== "rich") {
            ({bold: () => wrap("**"), italic: () => wrap("*"), code: () => wrap("`"), link: () => wrap("[", "](https://)"),
              heading: () => prefix("## "), list: () => prefix("- "), checklist: () => prefix("- [ ] ")})[what]()
            return
        }
        const a = rich.selectionStart, b = rich.selectionEnd
        if (what === "link") { linkDialog.ask(a, b); return }
        richText.toggle(rich.textDocument, a, b, what)
        rich.forceActiveFocus()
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
    function openLink(link) {
        const check = /^qroku-check:(\d+)$/.exec(link)
        if (check) {
            if (note.trashed) return
            const at = preview.contentY
            const pos = body.cursorPosition
            body.text = store.toggleCheckbox(body.text, parseInt(check[1]))
            body.cursorPosition = pos
            preview.contentY = at
        } else if (/^(https?|mailto):/i.test(link)) { // notes may come from others: nothing local
            Qt.openUrlExternally(link)
        } else {
            toast(qsTr("Qroku does not open this kind of link: %1").arg(link))
        }
    }

    // ------------------------------------------------------------ appearance
    Settings {
        id: look
        category: "appearance"
        property string theme: "system"   // dark | light | system | desktop (its whole colour scheme)
        property string accent: "#A88CD9" // a colour, or "system" for the desktop's accent
        property string sort: "updated" // updated | created | title
        property string mode: "edit"    // edit (Markdown) | rich | split | view
        property string lastFolder: ""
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
    component Action: MenuItem {
        property string name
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
        property int depth: 0
        property int count: -1
        property bool current: target !== "" && win.view === target && !search.text && !win.settingsOpen
        width: ListView.view ? ListView.view.width : implicitWidth
        implicitHeight: win.sp(48)
        leftPadding: 16 + Math.min(depth, 6) * 16
        rightPadding: 16
        focusPolicy: Qt.StrongFocus
        onClicked: if (target) win.show(target)
        Accessible.role: Accessible.PageTab
        Accessible.name: text
        Accessible.selected: current
        readonly property color ink: current ? win.m3.secondaryContainerInk : win.m3.surfaceVariantInk
        background: Rectangle {
            radius: height / 2
            color: nav.current ? win.m3.secondaryContainer : nav.hovered ? win.alpha(win.m3.surfaceInk, 0.08) : "transparent"
            FocusRing { control: nav }
        }
        contentItem: RowLayout {
            spacing: 12
            IconImage { source: "data/icons/" + nav.name + ".svg"; sourceSize: Qt.size(win.sp(22), win.sp(22)); color: nav.ink }
            Label { text: nav.text; color: nav.ink; font.weight: Font.Medium; elide: Text.ElideRight; Layout.fillWidth: true }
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
                                visible: segBtn.on
                                anchors.verticalCenter: parent.verticalCenter
                                source: "data/icons/check.svg"
                                sourceSize: Qt.size(win.sp(18), win.sp(18))
                                color: win.m3.secondaryContainerInk
                            }
                            Label {
                                text: segBtn.modelData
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

    component Card: Pane {
        Layout.fillWidth: true
        padding: 16
        Material.background: win.m3.surfaceContainer
        Material.elevation: 0
        Material.roundedScale: Material.MediumScale
    }
    component SectionLabel: Label {
        Accessible.role: Accessible.Heading
        Layout.topMargin: 8
        Layout.leftMargin: 4
        color: win.m3.primary
        font.pixelSize: win.sp(14)
        font.weight: Font.Medium
    }

    component Sidebar: ColumnLayout {
        spacing: 4
        Label {
            text: "Qroku Calmnote"
            font.pixelSize: win.sp(20)
            font.weight: Font.DemiBold
            Layout.margins: 16
        }
        NavItem { text: qsTr("All notes"); target: "all"; name: "notes"; Layout.fillWidth: true }
        RowLayout {
            Layout.leftMargin: 16
            Label { text: qsTr("Notebooks"); color: win.m3.primary; font.weight: Font.Medium; Layout.fillWidth: true; Accessible.role: Accessible.Heading }
            IconButton { name: "create_new_folder"; tip: qsTr("New notebook"); onClicked: folderDialog.create("") }
        }
        ListView {
            id: folderList
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: win.folders
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ThinBar {}
            footer: ColumnLayout {
                width: ListView.view.width
                spacing: 0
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
                count: modelData.count
                onPressAndHold: folderMenu.show(modelData, this)
                TapHandler { acceptedButtons: Qt.RightButton; onTapped: folderMenu.show(modelData, parent) }
                Keys.onMenuPressed: folderMenu.show(modelData, this)
            }
        }
        NavItem { text: qsTr("Trash"); target: "trash"; name: "delete"; Layout.fillWidth: true }
        NavItem {
            visible: syncSet.folder !== ""
            text: win.syncing ? qsTr("Synchronising…") : win.syncError ? qsTr("Not synchronised") : qsTr("Synchronise")
            name: "sync"
            Layout.fillWidth: true
            onClicked: win.sync(true)
        }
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
            anchors.topMargin: 12 + win.contentItem.y
            anchors.bottomMargin: 12 + win.bottomPadding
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
                        SectionLabel { text: qsTr("Appearance") }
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
                                        model: [{label: qsTr("Same as the system"), code: "system"}, {label: "English", code: "en"}, {label: "Bahasa Indonesia", code: "id"}]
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
                                    visible: Qt.platform.os !== "android"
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
                        SectionLabel { text: qsTr("Window"); visible: trayCard.visible }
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
                        SectionLabel { text: qsTr("Synchronisation"); visible: !win.phone }
                        Card {
                            visible: !win.phone // apps cannot reach shared folders there
                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 20
                                SettingRow {
                                    title: qsTr("Sync folder")
                                    subtitle: syncSet.folder ? shell.toPath(syncSet.folder)
                                                           : qsTr("A folder that Joplin (“File system”) and other devices use too. The notes on both sides are merged.")
                                    Row {
                                        spacing: 8
                                        ActionButton { visible: syncSet.folder !== ""; kind: "outline"; text: qsTr("Stop"); enabled: !win.syncing; onClicked: { syncSet.folder = ""; win.syncError = "" } }
                                        ActionButton { text: qsTr("Choose…"); enabled: store.ready && !store.busy; onClicked: win.chooseSyncFolder() }
                                    }
                                }
                                SettingRow {
                                    visible: syncSet.folder !== ""
                                    title: win.syncing ? qsTr("Synchronising…") : win.syncError ? qsTr("Not synchronised") : qsTr("Synchronised")
                                    subtitle: win.syncError || (syncSet.last ? qsTr("Last time: %1").arg(new Date(syncSet.last).toLocaleString(Qt.locale(), Locale.ShortFormat)) + ". " : "") + qsTr("Runs after every change and every 5 minutes.")
                                    ActionButton { text: qsTr("Synchronise"); enabled: store.ready && !store.busy; onClicked: win.sync(true) }
                                }
                            }
                        }
                        SectionLabel { text: qsTr("Import and export") }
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
                        Label {
                            Layout.leftMargin: 4
                            text: "Qroku Calmnote " + Application.version + " · GPL-3.0-or-later"
                            color: win.m3.surfaceVariantInk
                            font.pixelSize: win.sp(12)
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
                        Menu {
                            id: sortMenu
                            Repeater {
                                model: [["updated", qsTr("Last changed")], ["created", qsTr("Newest")], ["title", qsTr("Title")]]
                                MenuItem {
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
                    Layout.rightMargin: 8
                    clip: true
                    spacing: 2
                    bottomMargin: win.sp(88) // clear of the button
                    model: win.notes
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ThinBar {}
                    delegate: ItemDelegate {
                        id: row
                        required property var modelData
                        readonly property bool current: modelData.id === win.note.id
                        width: ListView.view.width
                        height: win.sp(64)
                        leftPadding: modelData.todo ? 4 : 16
                        rightPadding: 16
                        topPadding: 0; bottomPadding: 0
                        focusPolicy: Qt.StrongFocus
                        Accessible.name: title.text
                        onClicked: win.openNote(modelData.id)
                        background: Rectangle {
                            radius: 16
                            color: row.current ? win.m3.secondaryContainer : row.hovered ? win.alpha(win.m3.surfaceInk, 0.06) : "transparent"
                            FocusRing { control: row }
                        }
                        contentItem: RowLayout {
                            spacing: 4
                            IconButton {
                                visible: row.modelData.todo
                                name: row.modelData.done ? "check_box" : "check_box_outline_blank"
                                tip: row.modelData.done ? qsTr("Mark as not done") : qsTr("Mark as done")
                                enabled: win.view !== "trash" || search.text
                                onClicked: win.toggleDone(row.modelData.id, !row.modelData.done)
                            }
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
                visible: win.view !== "trash" || search.text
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
                Menu {
                    id: addMenu
                    Action { text: qsTr("New note"); name: "description"; onTriggered: win.create(false) }
                    Action { text: qsTr("New to-do"); name: "check_box"; onTriggered: win.create(true) }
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
                    TextField {
                        id: titleField
                        Layout.fillWidth: true
                        font.pixelSize: win.sp(20)
                        font.weight: Font.Medium
                        leftPadding: 8
                        background: Item {}
                        readOnly: win.note.trashed ?? false
                        Accessible.name: qsTr("Title")
                        onTextChanged: win.edited()
                        onAccepted: win.writer.forceActiveFocus()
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
                    ToolButton { // how the note is shown; each press goes on to the next way
                        id: modeButton
                        readonly property var kinds: ({edit: ["code", qsTr("Markdown"), qsTr("The Markdown source")],
                                                       rich: ["description", qsTr("Rich text"), qsTr("Formatted text, as in a word processor")],
                                                       split: ["vertical_split", qsTr("Side by side"), qsTr("Markdown with its preview")],
                                                       view: ["visibility", qsTr("Preview"), qsTr("Only read")]})
                        readonly property color ink: win.m3.secondaryContainerInk
                        visible: !win.note.trashed
                        text: kinds[win.mode][1]
                        icon.source: "data/icons/" + kinds[win.mode][0] + ".svg"
                        icon.width: win.sp(18); icon.height: win.sp(18)
                        icon.color: ink
                        Material.foreground: ink
                        display: AbstractButton.TextBesideIcon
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
                        ToolTip.text: kinds[win.mode][2] + " (Ctrl+E)"
                        onClicked: win.nextMode()
                    }
                    IconButton {
                        name: "more_vert"
                        tip: qsTr("More")
                        onClicked: noteMenu.popup(this, width - noteMenu.width, height)
                        Menu {
                            id: noteMenu
                            Action {
                                text: win.note.todo ? qsTr("Turn into a note") : qsTr("Turn into a to-do")
                                name: win.note.todo ? "description" : "check_box"
                                visible: !win.note.trashed
                                onTriggered: if (win.flush() && store.setTodo(win.note.id, !win.note.todo)) win.refreshNote()
                            }
                            Action { text: qsTr("Move to a notebook…"); name: "drive_file_move"; visible: !win.note.trashed; onTriggered: moveDialog.open() }
                            Action { text: qsTr("Save as PDF…"); name: "download"; visible: !win.note.trashed; onTriggered: win.exportNote("pdf") }
                            Action { text: qsTr("Save as HTML…"); name: "download"; visible: !win.note.trashed; onTriggered: win.exportNote("html") }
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
                            font.pixelSize: win.sp(16)
                            leftPadding: 16; rightPadding: 16; topPadding: 8; bottomPadding: 24
                            background: Item {}
                            Accessible.name: qsTr("Note text, formatted")
                            onTextChanged: {
                                if (win.loading) return
                                win.richDirty = true
                                win.edited()
                                Qt.callLater(autoformat)
                            }
                            function autoformat() {
                                const added = length - before
                                before = length
                                if (added > 0) richText.autoformat(textDocument, cursorPosition, added)
                            }
                            Keys.onReturnPressed: (e) => newLine(e)
                            Keys.onEnterPressed: (e) => newLine(e)
                            function newLine(e) {
                                e.accepted = !(e.modifiers & Qt.ShiftModifier)
                                if (e.accepted) richText.newLine(textDocument, selectionStart, selectionEnd)
                            }
                            Label {
                                x: 16; y: 8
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
                        TextArea.flickable: TextArea {
                            id: body
                            wrapMode: TextEdit.Wrap
                            textFormat: TextEdit.PlainText
                            font.pixelSize: win.sp(16)
                            leftPadding: 16; rightPadding: 16; topPadding: 8; bottomPadding: 24
                            background: Item {}
                            Accessible.name: qsTr("Note text, in Markdown")
                            property string before: "" // colouring the text counts as a change, too
                            onTextChanged: if (text !== before) { before = text; win.edited() }
                            readonly property var colors: [win.m3.primary, win.m3.surfaceVariantInk, win.m3.surfaceVariantInk]
                            onColorsChanged: richText.highlight(textDocument, colors[0], win.alpha(colors[1], 0.7), colors[2])
                            Component.onCompleted: colorsChanged()
                            Label {
                                x: 16; y: 8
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
                        visible: win.mode === "split" || win.mode === "view"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.preferredWidth: 1
                        contentHeight: rendered.height
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ThinBar {}
                        TextEdit {
                            id: rendered
                            width: preview.width
                            leftPadding: 16; rightPadding: 16; topPadding: 8; bottomPadding: 24
                            readOnly: true
                            selectByMouse: true
                            wrapMode: TextEdit.Wrap
                            textFormat: TextEdit.MarkdownText
                            text: {
                                shell.setLinkColor(win.m3.primary) // read here, so a new colour renders again
                                return preview.visible ? store.preview(body.text) : ""
                            }
                            font.family: win.font.family
                            font.pixelSize: win.sp(16)
                            color: win.m3.surfaceInk
                            selectionColor: win.m3.primary
                            selectedTextColor: win.m3.primaryInk
                            Accessible.name: qsTr("Preview")
                            onLinkActivated: (link) => win.openLink(link)
                            HoverHandler { cursorShape: rendered.hoveredLink ? Qt.PointingHandCursor : Qt.IBeamCursor }
                        }
                    }
                }
                Flickable { // formatting bar
                    visible: win.mode !== "view"
                    Layout.fillWidth: true
                    implicitHeight: win.sp(48)
                    contentWidth: tools.width
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    flickableDirection: Flickable.HorizontalFlick
                    Row {
                        id: tools
                        leftPadding: 8
                        component Tool: IconButton { focusPolicy: Qt.NoFocus } // keeps the phone's keyboard up
                        Tool { name: "undo"; tip: qsTr("Undo"); enabled: win.writer.canUndo; onClicked: win.writer.undo() }
                        Tool { name: "redo"; tip: qsTr("Redo"); enabled: win.writer.canRedo; onClicked: win.writer.redo() }
                        Tool { name: "format_bold"; tip: qsTr("Bold (Ctrl+B)"); onClicked: win.format("bold") }
                        Tool { name: "format_italic"; tip: qsTr("Italic (Ctrl+I)"); onClicked: win.format("italic") }
                        Tool { name: "title"; tip: qsTr("Heading"); onClicked: win.format("heading") }
                        Tool { name: "format_list_bulleted"; tip: qsTr("List"); onClicked: win.format("list") }
                        Tool { name: "checklist"; tip: qsTr("Checklist"); onClicked: win.format("checklist") }
                        Tool { name: "code"; tip: qsTr("Code"); onClicked: win.format("code") }
                        Tool { name: "link"; tip: qsTr("Link"); onClicked: win.format("link") }
                    }
                }
            }
        }
    }

    // ------------------------------------------------------------ menus and dialogs
    Menu {
        id: folderMenu
        property var folder: ({})
        function show(f, item) { folder = f; popup(item, 24, item.height) }
        Action { text: qsTr("New notebook inside"); name: "create_new_folder"; onTriggered: folderDialog.create(folderMenu.folder.id) }
        Action { text: qsTr("Rename"); name: "edit"; onTriggered: folderDialog.rename(folderMenu.folder) }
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
        title: qsTr("Move to a notebook")
        ListView {
            width: parent.width
            implicitHeight: Math.min(win.folders.length * win.sp(48), win.height * 0.6)
            clip: true
            model: win.folders
            ScrollBar.vertical: ThinBar {}
            delegate: ItemDelegate {
                required property var modelData
                width: ListView.view.width
                height: win.sp(48)
                leftPadding: 16 + Math.min(modelData.depth, 6) * 16
                text: modelData.title
                highlighted: modelData.id === win.note.folder
                onClicked: {
                    if (store.moveNote(win.note.id, modelData.id)) win.refreshNote()
                    moveDialog.close()
                }
            }
        }
        footer: Options { ActionButton { kind: "outline"; text: qsTr("Cancel"); onClicked: moveDialog.close() } }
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
            if (saving && !p.toLowerCase().endsWith("." + job.suffix)) p += "." + job.suffix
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
                        width: ListView.view.width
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
    ModalDialog {
        visible: store.busy !== ""
        title: store.busy === "export" ? qsTr("Exporting…") : qsTr("Importing…")
        closePolicy: Popup.NoAutoClose
        contentItem: ProgressBar { indeterminate: true }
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
