import QtQuick
import Filer.Preview

// Asks for the password of an encrypted disk or archive. It is handed on and
// forgotten: not stored, not logged.
Prompt {
    id: root
    property string disk
    property bool server: false  // to connect to, and not to unlock
    property bool working: false
    property alias problem: complaint.text
    signal accepted(password: string)
    signal closed()

    function ask(title, isServer) {
        server = !!isServer
        disk = title
        working = false
        problem = ""
        input.clear()
        opened = true
        input.focusInput()
    }
    function refuse(text) {
        if (!opened) return
        working = false
        problem = text
        input.focusInput()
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
    title: (server ? qsTr("Password for “%1”") : qsTr("Unlock “%1”")).arg(disk)
    onDismissed: close()

    Field {
        id: input
        input.objectName: "passwordInput"
        secret: true
        enabled: !root.working
        hint: root.working ? (root.server ? qsTr("Connecting…") : qsTr("Unlocking…")) : qsTr("Password")
        onAccepted: root.send()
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
        TextButton { text: root.server ? qsTr("Connect") : qsTr("Unlock"); strong: true; enabled: input.text !== "" && !root.working; onClicked: root.send() }
    ]
}
