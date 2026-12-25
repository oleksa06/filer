import QtQuick
import Filer.Preview

// Asks for the password of an encrypted disk. It is handed to the disk service
// and forgotten: not stored, not logged.
Item {
    id: root
    property string title
    property bool opened: false
    property bool working: false
    property alias problem: complaint.text
    signal accepted(password: string)
    signal closed()

    function ask(title) {
        root.title = title
        working = false
        complaint.text = ""
        input.clear()
        opened = true
        input.forceActiveFocus()
    }
    function refuse(text) {
        if (!opened) return
        working = false
        complaint.text = text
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
        complaint.text = ""
        const password = input.text
        input.clear()
        accepted(password)
    }

    visible: opacity > 0
    opacity: opened ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: Theme.quick } }

    Rectangle {
        anchors.fill: parent
        color: Theme.scrim
        MouseArea { anchors.fill: parent; enabled: root.opened; hoverEnabled: true; acceptedButtons: Qt.AllButtons; onClicked: root.close(); onWheel: (e) => { e.accepted = true } }
    }
    Rectangle {
        anchors.centerIn: parent
        width: Math.min(parent.width - 2 * Theme.gapL, Theme.noteWidth)
        height: column.height + 2 * Theme.gapL
        radius: Theme.radiusL
        color: Theme.raised
        border { width: Theme.hairline; color: Theme.line }
        MouseArea { anchors.fill: parent }

        Column {
            id: column
            x: Theme.gapL
            y: Theme.gapL
            width: parent.width - 2 * Theme.gapL
            spacing: Theme.gapM
            Row {
                width: parent.width
                spacing: Theme.gapS
                Icon { id: lock; name: "lock"; anchors.verticalCenter: parent.verticalCenter }
                Text {
                    width: parent.width - lock.width - parent.spacing
                    text: qsTr("Unlock “%1”").arg(root.title)
                    textFormat: Text.PlainText
                    elide: Text.ElideMiddle
                    color: Theme.text
                    font { family: Theme.font; pixelSize: Theme.fontTitle; weight: Font.DemiBold }
                }
            }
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
            Row {
                anchors.right: parent.right
                spacing: Theme.gapS
                TextButton { text: qsTr("Cancel"); onClicked: root.close() }
                TextButton { text: qsTr("Unlock"); strong: true; enabled: input.text !== "" && !root.working; onClicked: root.send() }
            }
        }
    }
    Keys.onEscapePressed: close()
}
