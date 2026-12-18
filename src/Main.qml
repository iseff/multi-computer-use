import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick.Controls.Basic as Basic

ApplicationWindow {
    id: win
    title: "Deskchoir"
    visible: true
    width: 1080
    height: 740
    minimumWidth: 790
    minimumHeight: 570
    color: theme.background
    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property color subtle: Qt.alpha(theme.foreground, .72)
    readonly property color line: Qt.alpha(theme.foreground, .16)
    readonly property color surface: Qt.alpha(theme.foreground, .045)
    readonly property bool rtl: Qt.application.layoutDirection === Qt.RightToLeft
    property string target: "alpha"
    property bool blocked: false
    function address(name) {
        target = name
        blocked = false
        command.forceActiveFocus()
    }
    function send() {
        blocked = !backend.submit(target, command.text)
        if (!blocked) command.clear()
    }
    Shortcut { sequence: "Ctrl+1"; onActivated: win.address("alpha") }
    Shortcut { sequence: "Ctrl+2"; onActivated: win.address("beta") }
    Shortcut { sequence: "Ctrl+3"; onActivated: win.address("both") }
    Shortcut { sequence: "Ctrl+Return"; onActivated: backend.start() }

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

    component Sheet: Rectangle {
        id: sheet
        required property var lane
        required property string title
        required property color tint
        Layout.fillHeight: true
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        color: win.surface
        radius: Math.max(8, theme.radius)
        border.color: editor.activeFocus || task.activeFocus ? sheet.tint : win.line
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 18
            spacing: 12
            RowLayout {
                spacing: 10
                Rectangle { implicitHeight: 12; implicitWidth: 12; radius: 6; color: sheet.tint }
                Label { text: sheet.title; font.pixelSize: 20; font.bold: true }
                Item { Layout.fillWidth: true }
                Label { color: sheet.lane.busy || sheet.lane.question ? sheet.tint : win.subtle
                    text: sheet.lane.state; font.pixelSize: 13; elide: Text.ElideRight; Layout.fillWidth: true
                    horizontalAlignment: Text.AlignRight }
                Action {
                    text: sheet.lane.busy ? (sheet.lane.paused ? qsTr("Resume") : qsTr("Pause"))
                          : sheet.lane.question ? qsTr("Reply") : qsTr("Run")
                    enabled: sheet.lane.busy || task.text.trim().length > 0
                    onClicked: {
                        if (sheet.lane.busy) sheet.lane.pause()
                        else if (sheet.lane.question) win.address(sheet.lane.name)
                        else backend.submit(sheet.lane.name, "Continue the task.")
                    }
                }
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
                placeholderText: qsTr("What should this worker draft?")
                textFormat: TextEdit.PlainText
                wrapMode: TextEdit.Wrap
                selectByMouse: true
                padding: 10
                clip: true
                background: Rectangle { color: theme.background; radius: 6; border.color: task.activeFocus ? sheet.tint : win.line }
                Component.onCompleted: text = sheet.lane.task
                readOnly: sheet.lane.busy
                onTextChanged: {
                    if (sheet.lane.task !== text) {
                        sheet.lane.task = text
                        sheet.lane.question = ""
                    }
                }
            }
            RowLayout {
                Label { text: qsTr("SHARED DRAFT"); font.pixelSize: 11; font.letterSpacing: 1.4; color: win.subtle; font.bold: true }
                Item { Layout.fillWidth: true }
                Action {
                    text: qsTr("Copy")
                    implicitHeight: 28
                    enabled: editor.length > 0
                    onClicked: sheet.lane.copy()
                }
            }
            ScrollView {
                id: scroll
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
                    Component.onCompleted: text = sheet.lane.draft
                    onTextChanged: sheet.lane.draft = text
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
                visible: sheet.lane.busy && !sheet.lane.paused
                indeterminate: visible
                Material.accent: sheet.tint
            }
            Label {
                Layout.fillWidth: true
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
                    text: sheet.lane.question
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    font.pixelSize: 15
                }
                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: win.address(sheet.lane.name) }
            }
        }
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rtl
        LayoutMirroring.childrenInherit: true
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 24
            spacing: 18
            RowLayout {
                spacing: 14
                Image { source: "qrc:/deskchoir.svg"; sourceSize.width: 36; sourceSize.height: 36 }
                Label { text: "Deskchoir"; font.pixelSize: 28; font.bold: true }
                Item { Layout.fillWidth: true }
                Label { text: backend.ready ? qsTr("Two inputs connected") : qsTr("Local desktop")
                    color: backend.ready ? theme.colors.green : win.subtle; font.pixelSize: 13 }
                Label { text: "qwen3:8b"; font.family: "monospace"; color: win.subtle; font.pixelSize: 13 }
                Action {
                    objectName: "start"
                    text: qsTr("Start both")
                    primary: true
                    enabled: !backend.alpha.busy && !backend.beta.busy && !backend.alpha.question && !backend.beta.question
                          && backend.alpha.task.trim().length > 0 && backend.beta.task.trim().length > 0
                    onClicked: backend.start()
                }
            }
            Label { Layout.fillWidth: true; text: backend.warning; visible: text.length > 0
                color: theme.colors.red; wrapMode: Text.Wrap; textFormat: Text.PlainText }
            RowLayout {
                spacing: 16
                Sheet { lane: backend.alpha; title: "Alpha"; tint: theme.colors.cyan }
                Sheet { lane: backend.beta; title: "Beta"; tint: theme.colors.magenta }
            }
            RowLayout {
                spacing: 8
                Repeater {
                    model: ["alpha", "beta", "both"]
                    delegate: Action {
                        required property string modelData
                        text: modelData === "alpha" ? "Alpha" : modelData === "beta" ? "Beta" : qsTr("Both")
                        selected: win.target === modelData
                        tint: modelData === "alpha" ? theme.colors.cyan : modelData === "beta" ? theme.colors.magenta : theme.accent
                        onClicked: win.address(modelData)
                    }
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
                    onTextEdited: win.blocked = false
                }
                Action { text: qsTr("Send"); enabled: command.text.trim().length > 0; primary: true; onClicked: win.send() }
            }
            Label {
                Layout.fillWidth: true
                text: win.blocked ? qsTr("That worker is busy. Your message is still here.")
                     : qsTr("Alt+Space to dictate  ·  Ctrl+1 / 2 / 3 to address Alpha, Beta or both  ·  Drafts saved locally")
                color: win.blocked ? theme.colors.yellow : win.subtle
                font.pixelSize: 13
                wrapMode: Text.Wrap
            }
        }
    }
}
