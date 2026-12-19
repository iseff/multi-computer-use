import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick.Controls.Basic as Basic

ApplicationWindow {
    id: win
    title: "Deskchoir"
    visible: true
    width: 1210
    height: 780
    minimumWidth: 790
    minimumHeight: 630
    color: theme.background
    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property color subtle: Qt.alpha(theme.foreground, .72)
    readonly property color line: Qt.alpha(theme.foreground, .16)
    readonly property color surface: Qt.alpha(theme.foreground, .045)
    readonly property bool rtl: Qt.application.layoutDirection === Qt.RightToLeft
    property bool inboxOpen: false
    property bool broadcast: false
    readonly property string target: broadcast ? "all" : backend.selected.name
    readonly property var colors: [theme.colors.cyan, theme.colors.magenta, theme.colors.green, theme.accent, theme.colors.orange]
    function choose(lane, focusCommand) {
        if (!lane) return
        broadcast = false
        inboxOpen = false
        backend.select(lane)
        const idx = backend.lanes.indexOf(lane)
        if (idx >= 0) {
            tiles.positionViewAtIndex(idx, GridView.Contain)
            sidebar.positionViewAtIndex(idx, ListView.Contain)
        }
        if (focusCommand) command.forceActiveFocus()
    }
    function send() {
        if (/^open inbox[.!]?$/i.test(command.text.trim())) {
            inboxOpen = true
            command.clear()
            return
        }
        const opening = /^open /i.test(command.text.trim())
        const previous = backend.selected
        if (backend.submit(target,command.text)) {
            command.clear()
            if (previous !== backend.selected || opening) choose(backend.selected, true)
        }
    }
    function showEditor(lane) {
        form.existing = lane
        form.error = ""
        nameInput.text = lane ? lane.name : ""
        taskInput.text = ""
        provider.currentIndex = lane ? provider.find(lane.provider) : 0
        budget.value = lane ? lane.budget : 100
        form.open()
    }
    Shortcut { sequence: "Ctrl+Shift+D"; onActivated: { backend.examples(); win.choose(backend.selected, false) } }
    Shortcut { sequence: "Ctrl+N"; onActivated: win.showEditor(null) }
    Shortcut { sequence: "Ctrl+Space"; enabled: !form.visible; onActivated: backend.dictate() }
    Connections {
        target: backend
        function onTranscript(text) {
            command.text = (command.text + " " + text).trim()
            command.forceActiveFocus()
        }
    }
    Shortcut { sequence: "Ctrl+I"; onActivated: win.inboxOpen = !win.inboxOpen }
    Shortcut { sequence: "Ctrl+0"; onActivated: { win.broadcast = true; command.forceActiveFocus() } }
    Shortcut { sequence: "Ctrl+Return"; onActivated: backend.start() }
    Shortcut { sequence: "Ctrl+L"; onActivated: command.forceActiveFocus() }
    Repeater {
        model: 9
        delegate: Item {
            id: shortcutHost
            required property int index
            Shortcut {
                sequence: "Ctrl+" + (shortcutHost.index + 1)
                enabled: shortcutHost.index < backend.lanes.length
                onActivated: win.choose(backend.lanes[shortcutHost.index], true)
            }
        }
    }

    component Action: Button {
        id: control
        property bool primary: false
        property bool selected: false
        property color tint: theme.accent
        topInset: 0
        bottomInset: 0
        implicitHeight: 38
        implicitWidth: label.implicitWidth + 30
        opacity: enabled ? 1 : .46
        background: Rectangle {
            radius: Math.max(5, theme.radius)
            color: control.primary ? theme.accent : control.selected || control.hovered
                   ? Qt.alpha(control.tint,.17) : "transparent"
            border.width: control.primary ? 0 : 1
            border.color: control.activeFocus || control.selected ? control.tint : win.line
            opacity: control.down ? .65 : 1
        }
        contentItem: Label {
            id: label
            color: control.primary ? theme.accentForeground : control.selected ? control.tint : theme.foreground
            text: control.text
            font.pixelSize: 14
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }

    // Data URLs load asynchronously. Keep the previous texture until the
    // replacement has decoded, including when the same lane has two views.
    component DesktopImage: Image {
        cache: false
        retainWhileLoading: true
        fillMode: Image.PreserveAspectFit
        Layout.fillHeight: true
        Layout.fillWidth: true
        Layout.minimumHeight: 0
        Layout.minimumWidth: 0
    }

    Component {
        id: viewer
        ApplicationWindow {
            id: remote
            required property var lane
            visible: true
            width: 1150
            height: 775
            minimumWidth: 520
            minimumHeight: 380
            color: theme.background
            title: lane ? lane.name + " · Deskchoir" : "Deskchoir"
            Component.onCompleted: { lane.view(true); picture.forceActiveFocus() }
            onClosing: { if (lane) lane.view(false); destroy() }
            Connections {
                target: remote.lane
                function onChanged() { if (!remote.lane.running) remote.close() }
            }
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 10
                RowLayout {
                    Label {
                        Layout.fillWidth: true
                        color: theme.foreground
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        text: remote.lane ? remote.lane.preview || remote.lane.problem || remote.lane.state : ""
                    }
                    Action {
                        visible: remote.lane && remote.lane.busy
                        text: remote.lane && remote.lane.paused ? qsTr("Resume") : qsTr("Hold agent")
                        onClicked: {
                            backend.submit(remote.lane.name, remote.lane.paused ? "resume" : "sleep")
                            picture.forceActiveFocus()
                        }
                    }
                    Action {
                        visible: remote.lane && remote.lane.approval.length > 0
                        text: qsTr("Review in inbox")
                        onClicked: { win.inboxOpen = true; win.raise(); win.requestActivate() }
                    }
                    Action { text: qsTr("Leave"); onClicked: remote.close() }
                }
                DesktopImage {
                    id: picture
                    objectName: "joinedDesktop"
                    source: remote.lane ? remote.lane.screen : ""
                    focus: true
                    Keys.onShortcutOverride: event => event.accepted = true
                    Keys.onPressed: event => {
                        event.accepted = true
                        const specials = { [Qt.Key_Return]: "Return", [Qt.Key_Enter]: "Return",
                            [Qt.Key_Tab]: "Tab", [Qt.Key_Backtab]: "Tab", [Qt.Key_Escape]: "Escape",
                            [Qt.Key_Backspace]: "BackSpace", [Qt.Key_Delete]: "Delete",
                            [Qt.Key_PageUp]: "Page_Up", [Qt.Key_PageDown]: "Page_Down",
                            [Qt.Key_Home]: "Home", [Qt.Key_End]: "End", [Qt.Key_Left]: "Left",
                            [Qt.Key_Right]: "Right", [Qt.Key_Up]: "Up", [Qt.Key_Down]: "Down" }
                        let key = specials[event.key]
                        const mods = event.modifiers
                        if (!key && event.key >= Qt.Key_F1 && event.key <= Qt.Key_F12)
                            key = "F" + (1 + event.key - Qt.Key_F1)
                        if (!key && !(mods & (Qt.ControlModifier | Qt.AltModifier))) {
                            if (event.text.length) remote.lane.input({"text": event.text})
                            return
                        }
                        if (!key && event.key >= 48 && event.key <= 90) key = String.fromCharCode(event.key).toLowerCase()
                        if (!key) return
                        if (mods & Qt.ShiftModifier) key = "shift+" + key
                        if (mods & Qt.AltModifier) key = "alt+" + key
                        if (mods & Qt.ControlModifier) key = "ctrl+" + key
                        remote.lane.input({"key": key})
                    }
                    MouseArea {
                        anchors.centerIn: parent
                        width: picture.paintedWidth
                        height: picture.paintedHeight
                        onClicked: mouse => {
                            picture.forceActiveFocus()
                            remote.lane.input({"click": [mouse.x / width, mouse.y / height]})
                        }
                        onWheel: wheel => remote.lane.input({"key": wheel.angleDelta.y < 0 ? "Down" : "Up"})
                    }
                }
            }
        }
    }

    component Sheet: Rectangle {
        id: sheet
        required property var lane
        readonly property string title: lane.name
        readonly property bool computer: lane.app !== "Draft"
        function join() {
            if (!lane.joined && lane.screen.length) viewer.createObject(win, {lane: sheet.lane})
        }
        required property color tint
        color: win.surface
        radius: Math.max(8, theme.radius)
        border.color: backend.selected === lane && !win.broadcast ? Qt.alpha(sheet.tint,.68) : win.line
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 18
            spacing: 12
            RowLayout {
                spacing: 10
                Rectangle { implicitHeight: 12; implicitWidth: 12; radius: 6; color: sheet.tint }
                Label {
                    text: sheet.title
                    textFormat: Text.PlainText
                    font.pixelSize: 19
                    font.bold: true
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                    MouseArea { anchors.fill: parent; onClicked: win.choose(sheet.lane, true) }
                }
                Action {
                    text: sheet.lane.approval ? qsTr("Review") : sheet.lane.paused ? qsTr("Resume") : sheet.lane.busy ? qsTr("Sleep")
                          : sheet.lane.waiting ? qsTr("Reply") : qsTr("Run")
                    enabled: sheet.lane.paused || sheet.lane.busy || sheet.lane.waiting || task.text.trim().length > 0
                    onClicked: {
                        if (sheet.lane.approval) win.inboxOpen = true
                        else if (sheet.lane.waiting && !sheet.lane.paused) win.choose(sheet.lane, true)
                        else backend.submit(sheet.title, sheet.lane.paused ? "resume" : sheet.lane.busy ? "sleep" : "run")
                    }
                }
                Action {
                    text: "•••"
                    implicitWidth: 40
                    Accessible.name: qsTr("Manage workspace")
                    onClicked: win.showEditor(sheet.lane)
                }
            }
            Label {
                Layout.fillWidth: true
                elide: Text.ElideRight
                textFormat: Text.PlainText
                text: (sheet.lane.provider === "Local" ? "" : sheet.lane.provider + "   ·   ")
                      + (sheet.computer && !sheet.lane.choosing ? sheet.lane.app + "   ·   " : "") + sheet.lane.state
                color: sheet.lane.busy || sheet.lane.waiting ? sheet.tint : win.subtle
                font.pixelSize: 13
            }
            Basic.TextArea {
                id: task
                placeholderTextColor: win.subtle
                objectName: sheet.lane.name + "Task"
                Layout.fillWidth: true
                Layout.preferredHeight: 72
                font.pixelSize: 15
                font.weight: Font.Medium
                color: theme.foreground
                placeholderText: qsTr("What should this worker do?")
                textFormat: TextEdit.PlainText
                wrapMode: TextEdit.Wrap
                selectByMouse: true
                padding: 10
                clip: true
                background: Rectangle { color: theme.background; radius: 6; border.color: task.activeFocus ? sheet.tint : win.line }
                property bool loaded: false
                Component.onCompleted: { text = sheet.lane.task; loaded = true }
                onActiveFocusChanged: if (activeFocus) { win.broadcast = false; backend.select(sheet.lane) }
                readOnly: sheet.lane.busy
                onTextChanged: {
                    if (loaded && sheet.lane.task !== text) {
                        sheet.lane.task = text
                        sheet.lane.question = ""
                    }
                }
            }
            RowLayout {
                Action {
                    text: qsTr("Folder")
                    implicitHeight: 28
                    onClicked: sheet.lane.showFolder()
                }
                Action {
                    visible: sheet.computer && !sheet.lane.choosing && sheet.lane.running
                    enabled: sheet.lane.screen.length > 0 && !sheet.lane.joined
                    objectName: sheet.title + "Join"
                    text: qsTr("Join")
                    implicitHeight: 28
                    selected: true
                    tint: sheet.tint
                    onClicked: sheet.join()
                }
                Action {
                    visible: sheet.lane.choosing || (sheet.computer && (sheet.lane.running || sheet.lane.busy))
                    text: qsTr("Stop")
                    implicitHeight: 28
                    onClicked: sheet.lane.stop()
                }
                Label { visible: !sheet.computer && !sheet.lane.choosing; text: qsTr("SHARED DRAFT"); font.pixelSize: 11; font.letterSpacing: 1.4; color: win.subtle; font.bold: true }
                Item { Layout.fillWidth: true }
                Action {
                    text: qsTr("Copy")
                    implicitHeight: 28
                    visible: !sheet.computer || sheet.lane.report.length > 0
                    enabled: sheet.computer || editor.length > 0
                    onClicked: sheet.lane.copy()
                }
            }
            DesktopImage {
                objectName: sheet.title + "Desktop"
                visible: sheet.computer && sheet.lane.screen.length > 0
                Layout.preferredHeight: 270
                Layout.preferredWidth: 300
                source: sheet.lane.screen
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: sheet.join()
                }
            }
            Item { visible: (sheet.computer || sheet.lane.choosing) && !sheet.lane.screen.length; Layout.fillHeight: true }
            Label {
                visible: sheet.computer && text.length > 0
                Layout.fillWidth: true
                textFormat: Text.PlainText
                text: sheet.lane.report
                color: theme.foreground
                maximumLineCount: 5
                elide: Text.ElideRight
                wrapMode: Text.Wrap
            }
            ScrollView {
                id: scroll
                visible: !sheet.computer && !sheet.lane.choosing
                Layout.fillHeight: true
                Layout.fillWidth: true
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                Basic.TextArea {
                    id: editor
                    objectName: sheet.lane.name + "Editor"
                    padding: 2
                    font.pixelSize: 16
                    color: theme.foreground
                    placeholderText: qsTr("Write here while the worker adds paragraphs.")
                    placeholderTextColor: win.subtle
                    wrapMode: TextEdit.Wrap
                    selectByMouse: true
                    textFormat: TextEdit.PlainText
                    background: Item {}
                    property bool loaded: false
                    Component.onCompleted: { text = sheet.lane.draft; loaded = true }
                    onActiveFocusChanged: if (activeFocus) { win.broadcast = false; backend.select(sheet.lane) }
                    onTextChanged: if (loaded && sheet.lane.draft !== text) sheet.lane.draft = text
                    Connections {
                        target: sheet.lane
                        function onAppend(paragraph) {
                            const start = editor.selectionStart
                            const end = editor.selectionEnd
                            const pos = editor.cursorPosition
                            editor.insert(editor.length, (editor.length ? "\n\n" : "") + paragraph)
                            if (editor.activeFocus) {
                                if (start === end) editor.cursorPosition = pos
                                else editor.select(pos === start ? end : start, pos)
                            } else editor.cursorPosition = editor.length
                        }
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                color: sheet.tint
                font.pixelSize: 14
                text: sheet.lane.preview
                textFormat: Text.PlainText
                elide: Text.ElideLeft
                visible: text.length > 0
            }
            ProgressBar {
                Layout.fillWidth: true
                visible: sheet.lane.running && sheet.lane.busy && !sheet.lane.paused
                indeterminate: visible
                Material.accent: sheet.tint
            }
            Label {
                Layout.fillWidth: true
                maximumLineCount: 3
                elide: Text.ElideRight
                text: sheet.lane.problem
                color: theme.colors.red
                visible: text.length > 0
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
            }
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: question.implicitHeight + 25
                visible: sheet.lane.question.length > 0 && !sheet.lane.busy
                radius: 6
                color: Qt.alpha(sheet.tint, .12)
                Label {
                    id: question
                    anchors.centerIn: parent
                    width: parent.width - 24
                    maximumLineCount: 3
                    elide: Text.ElideRight
                    text: sheet.lane.question
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    font.pixelSize: 15
                }
                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: {
                    if (sheet.lane.paused) backend.submit(sheet.title, "resume")
                    win.choose(sheet.lane, true)
                } }
            }
        }
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rtl
        LayoutMirroring.childrenInherit: true
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 20
            spacing: 14
            RowLayout {
                spacing: 12
                Image { source: "qrc:/deskchoir.svg"; sourceSize.width: 36; sourceSize.height: 36 }
                Label { text: "Deskchoir"; font.pixelSize: 25; font.bold: true }
                Item { Layout.fillWidth: true }
                Label {
                    text: qsTr("%1 of %2 active  ·  %3 queued").arg(backend.active).arg(backend.capacity).arg(backend.queued)
                    color: win.subtle
                    font.pixelSize: 13
                }
                Action {
                    text: qsTr("Try 3 desktops")
                    onClicked: { backend.examples(); win.choose(backend.selected, false) }
                }
                Action { text: qsTr("Run all"); onClicked: backend.start() }
                Action {
                    objectName: "newWorkspace"
                    text: qsTr("+ New workspace")
                    primary: true
                    onClicked: win.showEditor(null)
                }
            }
            Label { Layout.fillWidth: true; wrapMode: Text.Wrap; textFormat: Text.PlainText
                visible: text.length > 0; text: backend.warning; color: theme.colors.red }
            RowLayout {
                Layout.fillHeight: true
                Layout.fillWidth: true
                spacing: 14
                ColumnLayout {
                    Layout.preferredWidth: 202
                    Layout.maximumWidth: 202
                    Layout.fillHeight: true
                    spacing: 12
                    Action {
                        objectName: "inbox"
                        Layout.fillWidth: true
                        selected: win.inboxOpen
                        text: qsTr("Inbox  ·  %1").arg(backend.inbox.length)
                        onClicked: win.inboxOpen = !win.inboxOpen
                    }
                    Label {
                        text: qsTr("WORKSPACES  ·  %1").arg(backend.lanes.length)
                        font.pixelSize: 11
                        font.letterSpacing: 1.3
                        font.bold: true
                        color: win.subtle
                    }
                    ListView {
                        id: sidebar
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        spacing: 4
                        clip: true
                        model: backend.lanes
                        ScrollBar.vertical: ScrollBar {}
                        delegate: Rectangle {
                            id: nav
                            required property int index
                            required property var modelData
                            width: ListView.view.width - 6
                            height: 59
                            radius: 7
                            color: modelData === backend.selected && !win.inboxOpen ? Qt.alpha(theme.accent,.16)
                                : navMouse.containsMouse ? win.surface : "transparent"
                            RowLayout {
                                anchors.fill: parent
                                anchors.margins: 10
                                spacing: 10
                                Rectangle { implicitHeight: 9; implicitWidth: 9; radius: 5; color: win.colors[nav.index % win.colors.length] }
                                ColumnLayout {
                                    spacing: 2
                                    Label { Layout.fillWidth: true; text: nav.modelData.name; textFormat: Text.PlainText
                                        elide: Text.ElideRight; font.pixelSize: 15; font.bold: true }
                                    Label { Layout.fillWidth: true; text: nav.modelData.state; font.pixelSize: 12
                                        color: nav.modelData.waiting ? theme.colors.yellow : win.subtle; elide: Text.ElideRight }
                                }
                            }
                            MouseArea { id: navMouse; anchors.fill: parent; hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor; onClicked: win.choose(nav.modelData, true) }
                        }
                    }
                    Label { text: backend.selected.provider === "Local" ? "qwen3:8b" : backend.selected.provider; font.family: "monospace"; color: win.subtle; font.pixelSize: 13 }
                    Action {
                        Layout.fillWidth: true
                        text: qsTr("Sleep all")
                        onClicked: backend.submit("all","sleep")
                    }
                    Action {
                        Layout.fillWidth: true
                        text: qsTr("Resume all")
                        onClicked: backend.submit("all","resume")
                    }
                }
                GridView {
                    id: tiles
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    visible: !win.inboxOpen
                    clip: true
                    model: backend.lanes
                    readonly property int columns: Math.max(1, Math.min(count, Math.floor(width/395)))
                    cellWidth: Math.floor(width/columns)
                    cellHeight: Math.max(446,height)
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Item {
                        required property int index
                        required property var modelData
                        width: tiles.cellWidth
                        height: tiles.cellHeight
                        Sheet {
                            anchors.fill: parent
                            anchors.rightMargin: 12
                            anchors.bottomMargin: 6
                            tint: win.colors[parent.index % win.colors.length]
                            lane: parent.modelData
                        }
                    }
                }
                ColumnLayout {
                    visible: win.inboxOpen
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Label { text: qsTr("Questions for you"); font.bold: true; font.pixelSize: 22 }
                    Label { visible: backend.inbox.length === 0; text: qsTr("No questions waiting."); color: win.subtle }
                    ListView {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 10
                        model: backend.inbox
                        ScrollBar.vertical: ScrollBar {}
                        delegate: Rectangle {
                            id: item
                            required property var modelData
                            width: ListView.view.width - 12
                            height: inboxRow.implicitHeight + 32
                            color: win.surface
                            border.color: win.line
                            radius: 8
                            RowLayout {
                                id: inboxRow
                                anchors.fill: parent
                                anchors.margins: 16
                                spacing: 20
                                ColumnLayout {
                                    Label { text: item.modelData.name; font.bold: true; font.pixelSize: 16
                                        color: theme.accent; textFormat: Text.PlainText; Layout.fillWidth: true; elide: Text.ElideRight }
                                    Label { text: item.modelData.approval || item.modelData.question; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true; textFormat: Text.PlainText }
                                }
                                Action {
                                    visible: item.modelData.approval.length > 0 && !item.modelData.paused
                                    text: qsTr("Decline")
                                    onClicked: item.modelData.confirm(false)
                                }
                                Action {
                                    visible: item.modelData.approval.length > 0 && !item.modelData.paused
                                    text: qsTr("Allow once")
                                    onClicked: item.modelData.confirm(true)
                                }
                                Action { visible: !item.modelData.approval || item.modelData.paused
                                    text: item.modelData.paused ? qsTr("Resume") : qsTr("Reply"); onClicked: {
                                    if (item.modelData.paused) backend.submit(item.modelData.name, "resume")
                                    win.choose(item.modelData, true)
                                }}
                            }
                        }
                    }
                }
            }
            RowLayout {
                spacing: 10
                Action {
                    implicitWidth: Math.min(205, Math.max(105,contentItem.implicitWidth + 30))
                    text: backend.selected.name
                    contentItem: Label { text: backend.selected.name; elide: Text.ElideRight; textFormat: Text.PlainText
                        horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                    selected: !win.broadcast
                    onClicked: win.choose(backend.selected, true)
                }
                Action {
                    text: qsTr("All")
                    selected: win.broadcast
                    onClicked: { win.broadcast = true; command.forceActiveFocus() }
                }
                Basic.TextField {
                    id: command
                    padding: 12
                    color: theme.foreground
                    placeholderTextColor: win.subtle
                    objectName: "command"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 42
                    placeholderText: qsTr("Answer or give a new instruction")
                    font.pixelSize: 15
                    selectByMouse: true
                    background: Rectangle { radius: 6; color: win.surface; border.color: command.activeFocus ? theme.accent : win.line }
                    onAccepted: if (text.trim().length) win.send()
                }
                Action {
                    text: backend.recording ? qsTr("Finish") : backend.transcribing ? qsTr("Working") : qsTr("Mic")
                    selected: backend.recording
                    enabled: !backend.transcribing
                    onClicked: backend.dictate()
                }
                Action { text: qsTr("Send"); enabled: command.text.trim().length > 0; primary: true; onClicked: win.send() }
            }
            Label {
                Layout.fillWidth: true
                text: backend.recording ? qsTr("Recording · Ctrl+Space to finish and review")
                      : backend.transcribing ? qsTr("Transcribing with Superwhisper…")
                      : backend.feedback || qsTr("Alt+Space to dictate   ·   Ctrl+L to reply   ·   Ctrl+I for inbox   ·   Ctrl+N for a new workspace")
                color: backend.feedback ? theme.colors.yellow : win.subtle
                font.pixelSize: 13
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
            }
        }
    }
    Dialog {
        id: form
        property var existing: null
        property string error
        anchors.centerIn: Overlay.overlay
        width: 460
        focus: true
        modal: true
        title: existing ? qsTr("Manage workspace") : qsTr("New workspace")
        onOpened: { nameInput.forceActiveFocus(); nameInput.selectAll() }
        background: Rectangle { color: theme.background; border.color: win.line; radius: 10 }
        function apply() {
            const ok = existing ? backend.rename(existing, nameInput.text) : backend.create(nameInput.text,taskInput.text)
            if (!ok) { error = backend.feedback; return }
            const lane = existing || backend.selected
            if (!lane.busy && !lane.joined && !lane.running) {
                lane.provider = provider.currentText
                lane.budget = budget.value
            }
            close()
            win.choose(lane, true)
        }
        contentItem: ColumnLayout {
            LayoutMirroring.enabled: win.rtl
            LayoutMirroring.childrenInherit: true
            spacing: 14
            TextField {
                id: nameInput
                objectName: "nameInput"
                Layout.fillWidth: true
                placeholderText: qsTr("Workspace name")
                maximumLength: 48
                onAccepted: form.apply()
            }
            TextField {
                id: taskInput
                Layout.fillWidth: true
                visible: !form.existing
                placeholderText: qsTr("What should this worker do? (optional)")
                onAccepted: form.apply()
            }
            RowLayout {
                enabled: !form.existing || (!form.existing.busy && !form.existing.joined && !form.existing.running)
                Label { text: qsTr("Computer use"); Layout.fillWidth: true }
                ComboBox {
                    id: provider
                    objectName: "provider"
                    model: ["Local", "OpenAI", "Anthropic", "Gemini"]
                    Layout.preferredWidth: 180
                }
            }
            Label {
                visible: provider.currentIndex > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: theme.colors.yellow
                text: qsTr("Running sends tasks, replies, installed app names and screenshots (including your edits) to %1. Review each proposed input in the inbox.").arg(provider.currentText)
            }
            RowLayout {
                visible: provider.currentIndex > 0
                enabled: provider.enabled
                Label { text: qsTr("Estimated budget (US cents)"); Layout.fillWidth: true }
                SpinBox { id: budget; from: 20; to: 500; stepSize: 10; value: 100 }
            }
            Label {
                visible: provider.currentIndex > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("%1 requests per run at an estimated 10¢ each. Actual charges vary. Set a billing limit with your provider.").arg(Math.floor(budget.value / 10))
            }
            Action {
                visible: !!form.existing
                text: form.existing && form.existing.paused ? qsTr("Resume") : qsTr("Sleep")
                onClicked: {
                    backend.submit(form.existing.name, form.existing.paused ? "resume" : "sleep")
                    form.close()
                }
            }
            Label {
                visible: !!form.existing && !provider.enabled
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Stop this desktop before changing providers.")
            }
            Label { text: form.error; visible: text.length > 0; Layout.fillWidth: true; wrapMode: Text.Wrap; color: theme.colors.red }
            RowLayout {
                Action {
                    visible: !!form.existing
                    enabled: form.existing && !form.existing.busy && !form.existing.joined && backend.lanes.length > 1
                    text: qsTr("Remove")
                    onClicked: confirmRemoval.open()
                }
                Item { Layout.fillWidth: true }
                Action { text: qsTr("Cancel"); onClicked: form.close() }
                Action { text: form.existing ? qsTr("Save") : qsTr("Create"); primary: true; onClicked: form.apply() }
            }
        }
    }
    Dialog {
        id: confirmRemoval
        anchors.centerIn: Overlay.overlay
        focus: true
        modal: true
        width: 420
        title: qsTr("Remove workspace and draft?")
        background: Rectangle { color: theme.background; border.color: win.line; radius: 10 }
        standardButtons: Dialog.Yes | Dialog.Cancel
        onAccepted: { form.close(); backend.remove(form.existing); form.existing = null }
    }
    Component.onCompleted: Qt.callLater(function() { win.choose(backend.selected, false) })
}
