import QtQuick
import Filer.Preview

// Asks for the password of an encrypted disk. It is handed to the disk service
// and forgotten: not stored, not logged.
Prompt {
    id: root
    property string disk
    property bool working: false
    property alias problem: complaint.text
    signal accepted(password: string)
    signal closed()

    function ask(title) {
        disk = title
        working = false
        problem = ""
        input.clear()
        opened = true
        input.forceActiveFocus()
    }
    function refuse(text) {
        if (!opened) return
        working = false
        problem = text
        input.forceActiveFocus()
    }
    function close() {
        if (!opened) return
        opened = false
        input.clear()
        closed()
    }
    function send() {
        if (working || !input.text) return
        working = true
        problem = ""
        const password = input.text
        input.clear()
        accepted(password)
    }

    glyph: "lock"
    title: qsTr("Unlock “%1”").arg(disk)
    onDismissed: close()

    Rectangle {
        width: parent.width
        height: Theme.control
        radius: Theme.radiusM
        color: Theme.bg
        border { width: Theme.hairline; color: Theme.line }
        Text {
            anchors.fill: input
            visible: !input.text
            verticalAlignment: Text.AlignVCenter
            text: root.working ? qsTr("Unlocking…") : qsTr("Password")
            color: Theme.muted
            font: input.font
        }
        TextInput {
            id: input
            objectName: "passwordInput"
            anchors { fill: parent; leftMargin: Theme.gapS; rightMargin: Theme.gapS }
            verticalAlignment: TextInput.AlignVCenter
            clip: true
            enabled: !root.working
            activeFocusOnTab: true
            echoMode: TextInput.Password
            inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
            color: Theme.text
            selectionColor: Theme.accent
            selectedTextColor: Theme.accentInk
            font { family: Theme.font; pixelSize: Theme.fontBody }
            Accessible.name: qsTr("Password")
            onAccepted: root.send()
        }
    }
    Text {
        id: complaint
        width: parent.width
        visible: text !== ""
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        color: Theme.danger
        font { family: Theme.font; pixelSize: Theme.fontSmall }
    }
    buttons: [
        TextButton { text: qsTr("Cancel"); onClicked: root.close() },
        TextButton { text: qsTr("Unlock"); strong: true; enabled: input.text !== "" && !root.working; onClicked: root.send() }
    ]
}
