import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.impl
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1180
    height: 760
    minimumWidth: 340
    minimumHeight: 480
    visible: true
    title: "Qroku Calmnote"
    font.family: "Roboto"
    font.pixelSize: sp(14)
    function sp(n) { return Math.round(n * look.textScale) }

    // Three panes, two with the notebooks in a drawer, or one at a time (phones).
    readonly property bool wide: width >= 1000
    readonly property bool narrow: width < 680

    // Android draws the keyboard over the window: keep the editor above it.
    readonly property real keyboard: Qt.platform.os === "android" && Qt.inputMethod.visible
                                     ? Qt.inputMethod.keyboardRectangle.height / Screen.devicePixelRatio : 0
    bottomPadding: Math.max(SafeArea.margins.bottom, keyboard)

    // ------------------------------------------------------------ state
    property string view: "all" // "all", "trash" or a notebook's id
    property var folders: []
    property var notes: []
    property var note: ({})     // the open note, without the edits not saved yet
    readonly property bool open: note.id !== undefined
    property bool dirty: false
    property bool loading: false
    property string freshId: "" // a note just made: dropped again if left empty
    property bool closeAnyway: false
    readonly property string viewTitle: search.text.trim() ? qsTr("Search results")
                                      : view === "all" ? qsTr("All notes") : view === "trash" ? qsTr("Trash")
                                                                                              : folderTitle(view)

    function folderTitle(id) { return folders.find(f => f.id === id)?.title ?? "" }

    function reload() {
        folders = store.folders()
        if (view !== "all" && view !== "trash" && !folders.some(f => f.id === view)) view = "all"
        const y = noteList.contentY
        notes = store.notes(view, search.text, look.sort)
        noteList.contentY = Math.max(0, Math.min(y, noteList.contentHeight - noteList.height))
    }
    function show(v) {
        search.clear()
        view = v
        drawer.close()
        reload()
        noteList.positionViewAtBeginning()
    }

    // Writes the edits. False: they are still only in the editor.
    function flush() {
        saveTimer.stop()
        if (!dirty) return true
        if (!store.saveNote(note.id, titleField.text, body.text)) return false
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
        loading = true
        titleField.text = n.title
        body.text = n.body
        body.cursorPosition = 0
        loading = false
        dirty = false
        note = n
    }
    function refreshNote() { if (open) note = store.note(note.id) }
    function create(todo) {
        if (!leave()) return
        let folder = view !== "all" && view !== "trash" ? view : look.lastFolder
        if (!folders.some(f => f.id === folder)) folder = folders[0]?.id ?? store.newFolder(qsTr("My notes"))
        if (!folder) return
        look.lastFolder = folder
        search.clear()
        if (view === "trash") view = "all"
        const id = store.newNote(folder, todo)
        if (!id) return
        openNote(id)
        freshId = id
        if (look.mode === "view") look.mode = "edit"
        titleField.forceActiveFocus()
    }
    function toggleDone(id, done) {
        if (id === note.id && !flush()) return
        if (store.setDone(id, done)) refreshNote()
    }

    function toast(msg) {
        snackLabel.text = msg
        snack.open()
        snackTimer.restart()
    }

    Connections {
        target: store
        function onChanged() { Qt.callLater(win.reload) }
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
        enabled: Qt.platform.os === "android" && (drawer.visible || (win.narrow && win.open) || search.text !== "")
        onActivated: drawer.visible ? drawer.close() : win.narrow && win.open ? win.leave() : search.clear()
    }
    onClosing: (close) => {
        if (!leave() && !closeAnyway) {
            closeAnyway = true // toast() told why; a second try gets out
            close.accepted = false
        }
    }
    Component.onCompleted: {
        if (store.ready) reload()
        else broken.open()
    }

    Shortcut { sequences: [StandardKey.New]; onActivated: win.create(false) }
    Shortcut { sequence: "Ctrl+T"; onActivated: win.create(true) }
    Shortcut { sequences: [StandardKey.Find]; onActivated: { if (!win.narrow || win.leave()) search.forceActiveFocus() } }
    Shortcut { sequence: "Ctrl+E"; enabled: win.open; onActivated: win.nextMode() }
    Shortcut { sequences: [StandardKey.Bold]; enabled: body.activeFocus; onActivated: win.wrap("**") }
    Shortcut { sequences: [StandardKey.Italic]; enabled: body.activeFocus; onActivated: win.wrap("*") }

    // ------------------------------------------------------------ editing
    readonly property string mode: note.trashed ? "view" : look.mode === "split" && !splitFits ? "edit" : look.mode
    readonly property bool splitFits: editorPane.width >= 560
    function nextMode() {
        look.mode = mode === "edit" ? (splitFits ? "split" : "view") : mode === "split" ? "view" : "edit"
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
        property string theme: "system" // dark | light | system
        property string accent: "#C3B1F0"
        property real textScale: 1
        property string sort: "updated" // updated | created | title
        property string mode: "edit"    // edit | split | view
        property string lastFolder: ""
    }
    readonly property bool dark: look.theme === "system" ? Application.styleHints.colorScheme === Qt.Dark : look.theme === "dark"
    readonly property real hue: Math.max(0, Qt.color(look.accent).hslHue)

    // Material 3 style scheme from the accent's hue, as in Suzune and Koemori.
    // "xInk" = M3 "on-x" (QML reserves on* names).
    function tone(s, l) { return Qt.hsla(win.hue, s, l, 1) }
    readonly property QtObject m3: QtObject {
        readonly property color primary: win.dark ? win.tone(0.50, 0.76) : win.tone(0.45, 0.33)
        readonly property color primaryInk: win.dark ? win.tone(0.60, 0.14) : "#FFFFFF"
        readonly property color primaryContainer: win.dark ? win.tone(0.40, 0.28) : win.tone(0.75, 0.88)
        readonly property color primaryContainerInk: win.dark ? win.tone(0.75, 0.90) : win.tone(0.80, 0.14)
        readonly property color secondaryContainer: win.dark ? win.tone(0.15, 0.27) : win.tone(0.35, 0.87)
        readonly property color secondaryContainerInk: win.dark ? win.tone(0.30, 0.88) : win.tone(0.30, 0.14)
        readonly property color surface: win.dark ? win.tone(0.14, 0.07) : win.tone(0.40, 0.98)
        readonly property color surfaceContainerLow: win.dark ? win.tone(0.12, 0.10) : win.tone(0.30, 0.96)
        readonly property color surfaceContainerHigh: win.dark ? win.tone(0.07, 0.16) : win.tone(0.20, 0.92)
        readonly property color surfaceInk: win.dark ? win.tone(0.10, 0.90) : win.tone(0.10, 0.10)
        readonly property color surfaceVariantInk: win.dark ? win.tone(0.08, 0.77) : win.tone(0.08, 0.28)
        readonly property color outline: win.dark ? win.tone(0.05, 0.56) : win.tone(0.05, 0.45)
        readonly property color outlineVariant: win.dark ? win.tone(0.07, 0.25) : win.tone(0.10, 0.84)
        readonly property color error: win.dark ? "#F2B8B5" : "#B3261E"
        readonly property color inverseSurface: win.dark ? win.tone(0.10, 0.88) : win.tone(0.07, 0.19)
        readonly property color inverseSurfaceInk: win.dark ? win.tone(0.07, 0.19) : win.tone(0.10, 0.93)
    }
    function alpha(c, a) { return Qt.rgba(c.r, c.g, c.b, a) }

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
        radius: parent.radius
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
        readonly property bool current: target !== "" && win.view === target && !search.text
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
        NavItem { text: qsTr("Settings"); name: "settings"; Layout.fillWidth: true; onClicked: { drawer.close(); settings.open() } }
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

        // ---- list of notes
        Item {
            id: listPane
            visible: !win.narrow || !win.open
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
                                    text: win.view === "all" || search.text ? when + " · " + row.modelData.folder : when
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

        Rectangle { visible: !win.narrow; Layout.preferredWidth: 1; Layout.fillHeight: true; color: win.m3.outlineVariant }

        // ---- editor
        Item {
            id: editorPane
            visible: !win.narrow || win.open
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
                        onTextChanged: if (!win.loading) { win.dirty = true; saveTimer.restart() }
                        onAccepted: body.forceActiveFocus()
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
                        visible: !win.note.trashed
                        name: win.mode === "edit" ? (win.splitFits ? "vertical_split" : "visibility") : win.mode === "split" ? "visibility" : "edit"
                        tip: win.mode === "edit" ? (win.splitFits ? qsTr("Editor and preview (Ctrl+E)") : qsTr("Preview (Ctrl+E)"))
                                                 : win.mode === "split" ? qsTr("Preview (Ctrl+E)") : qsTr("Edit (Ctrl+E)")
                        onClicked: { Qt.inputMethod.commit(); win.nextMode() }
                    }
                    IconButton {
                        name: "restore_from_trash"
                        tip: qsTr("Restore")
                        visible: win.note.trashed ?? false
                        onClicked: if (store.restoreNote(win.note.id)) { win.refreshNote(); win.toast(qsTr("Note restored")) }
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
                        id: editor
                        visible: win.mode !== "view"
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
                            onTextChanged: if (!win.loading) { win.dirty = true; saveTimer.restart() }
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
                        visible: win.mode !== "edit"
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
                        Tool { name: "undo"; tip: qsTr("Undo"); enabled: body.canUndo; onClicked: body.undo() }
                        Tool { name: "redo"; tip: qsTr("Redo"); enabled: body.canRedo; onClicked: body.redo() }
                        Tool { name: "format_bold"; tip: qsTr("Bold (Ctrl+B)"); onClicked: win.wrap("**") }
                        Tool { name: "format_italic"; tip: qsTr("Italic (Ctrl+I)"); onClicked: win.wrap("*") }
                        Tool { name: "title"; tip: qsTr("Heading"); onClicked: win.prefix("## ") }
                        Tool { name: "format_list_bulleted"; tip: qsTr("List"); onClicked: win.prefix("- ") }
                        Tool { name: "checklist"; tip: qsTr("Checklist"); onClicked: win.prefix("- [ ] ") }
                        Tool { name: "code"; tip: qsTr("Code"); onClicked: win.wrap("`") }
                        Tool { name: "link"; tip: qsTr("Link"); onClicked: win.wrap("[", "](https://)") }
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
        footer: DialogButtonBox {
            Button { flat: true; text: qsTr("Cancel"); onClicked: folderDialog.close() }
            Button { flat: true; text: qsTr("Save"); enabled: folderName.text.trim() || folderName.preeditText; onClicked: folderDialog.done() }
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
        footer: DialogButtonBox { Button { flat: true; text: qsTr("Cancel"); onClicked: moveDialog.close() } }
    }
    ModalDialog {
        id: confirm
        property var action
        function ask(heading, text, button, then) { title = heading; confirmText.text = text; confirmButton.text = button; action = then; open() }
        contentItem: Label { id: confirmText; wrapMode: Text.WordWrap }
        footer: DialogButtonBox {
            Button { flat: true; text: qsTr("Cancel"); onClicked: confirm.close() }
            Button { id: confirmButton; flat: true; Material.foreground: win.m3.error; onClicked: { confirm.close(); confirm.action() } }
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
        footer: DialogButtonBox { Button { flat: true; text: qsTr("Quit"); onClicked: Qt.exit(1) } }
    }
    ModalDialog {
        id: settings
        title: qsTr("Settings")
        ColumnLayout {
            width: parent.width
            spacing: 12
            Label { text: qsTr("Theme"); color: win.m3.primary; font.weight: Font.Medium }
            ComboBox {
                Layout.fillWidth: true
                Accessible.name: qsTr("Theme")
                readonly property var keys: ["system", "light", "dark"]
                model: [qsTr("Like the system"), qsTr("Light"), qsTr("Dark")]
                currentIndex: keys.indexOf(look.theme)
                onActivated: (i) => look.theme = keys[i]
            }
            Label { text: qsTr("Accent colour"); color: win.m3.primary; font.weight: Font.Medium }
            Flow {
                Layout.fillWidth: true
                spacing: 8
                Repeater {
                    model: [["#C3B1F0", qsTr("Lavender")], ["#8BD8A8", qsTr("Green")], ["#8FB4E8", qsTr("Blue")], ["#F0A8C0", qsTr("Pink")], ["#F0C080", qsTr("Amber")]]
                    AbstractButton {
                        id: swatch
                        required property var modelData
                        implicitWidth: win.sp(44); implicitHeight: win.sp(44)
                        Accessible.name: modelData[1]
                        Accessible.role: Accessible.RadioButton
                        onClicked: look.accent = modelData[0]
                        background: Rectangle {
                            radius: height / 2
                            color: swatch.modelData[0]
                            FocusRing { control: swatch }
                            IconImage {
                                anchors.centerIn: parent
                                visible: look.accent === swatch.modelData[0]
                                source: "data/icons/check.svg"
                                color: "#1C1B1F"
                            }
                        }
                    }
                }
            }
            Label { text: qsTr("Text size: %1%").arg(Math.round(look.textScale * 100)); color: win.m3.primary; font.weight: Font.Medium }
            Slider {
                Layout.fillWidth: true
                Accessible.name: qsTr("Text size")
                from: 0.8; to: 1.6; stepSize: 0.1; snapMode: Slider.SnapAlways
                value: look.textScale
                onPressedChanged: if (!pressed) look.textScale = value // on release: the slider itself resizes
                onMoved: if (!pressed) look.textScale = value          // keyboard
            }
            Label { text: "Qroku Calmnote " + Application.version + " · GPL-3.0-or-later"; color: win.m3.surfaceVariantInk; font.pixelSize: win.sp(12) }
        }
        footer: DialogButtonBox { Button { flat: true; text: qsTr("Close"); onClicked: settings.close() } }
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
