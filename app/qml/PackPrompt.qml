pragma ComponentBehavior: Bound
import QtQuick
import Filer.Preview

// What to call an archive, of which kind it is, and whether it gets a password.
Prompt {
    id: root
    readonly property var kinds: Operations.packKinds
    property int chosen: 0
    readonly property var kind: kinds[Math.min(chosen, kinds.length - 1)]
    readonly property bool named: name.text.trim() !== "" && !name.text.includes("/") && name.text.trim() !== "." && name.text.trim() !== ".."
    signal closed()
    // Dots that stay would look like protection.
    onKindChanged: if (!kind.locks) secret.clear()

    function ask(what, called) {
        title = what
        const last = kinds.findIndex((k) => k.end === Prefs.archiveKind && k.ready)
        chosen = Math.max(0, last)
        name.text = called
        secret.clear()
        opened = true
        name.focusInput()
        name.input.selectAll()
    }
    function close() {
        if (!opened) return
        opened = false
        secret.clear()
        closed()
    }
    function send() {
        if (!opened || !named || !kind.ready) return
        Prefs.archiveKind = kind.end
        Operations.pack(name.text.trim() + kind.end, kind.locks ? secret.text : "")
        close()
    }

    glyph: "archive"
    cardWidth: Theme.promptWidth
    onDismissed: close()

    Field {
        id: name
        objectName: "packName"
        hint: qsTr("Name")
        tail: root.kind.end
        onAccepted: root.send()
    }
    Row {
        id: row
        width: parent.width
        spacing: Theme.gapXs
        Repeater {
            model: root.kinds
            Rectangle {
                id: chip
                required property var modelData
                required property int index
                readonly property bool on: index === root.chosen
                objectName: "kind" + modelData.end
                activeFocusOnTab: true
                width: (row.width - (root.kinds.length - 1) * row.spacing) / root.kinds.length
                height: Theme.control
                radius: Theme.radiusM
                color: on ? Theme.selected : mouse.pressed ? Theme.pressed : mouse.containsMouse ? Theme.hover : Theme.clear
                border { width: activeFocus ? Theme.focusRing : Theme.hairline; color: activeFocus ? Theme.accent : Theme.line }
                Accessible.role: Accessible.RadioButton
                Accessible.name: modelData.name
                Accessible.checked: on
                Accessible.onPressAction: root.chosen = index
                Keys.onSpacePressed: root.chosen = index
                Keys.onReturnPressed: { root.chosen = index; root.send() }
                Keys.onEnterPressed: { root.chosen = index; root.send() }
                Text {
                    anchors.centerIn: parent
                    text: chip.modelData.name
                    textFormat: Text.PlainText
                    opacity: chip.modelData.ready ? 1 : Theme.disabled
                    color: Theme.text
                    font { family: Theme.font; pixelSize: Theme.fontBody; weight: chip.on ? Font.DemiBold : Font.Normal }
                }
                MouseArea { id: mouse; anchors.fill: parent; hoverEnabled: true; onClicked: root.chosen = chip.index }
            }
        }
    }
    Field {
        id: secret
        objectName: "packSecret"
        secret: true
        enabled: root.kind.locks && root.kind.ready
        hint: root.kind.locks ? qsTr("Password, if it needs one") : qsTr("No password with this kind")
        onAccepted: root.send()
    }
    Text {
        width: parent.width
        text: root.kind.about
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        color: Theme.muted
        font { family: Theme.font; pixelSize: Theme.fontSmall }
    }
    buttons: [
        TextButton { text: qsTr("Cancel"); onClicked: root.close() },
        TextButton { objectName: "packGo"; text: qsTr("Compress"); strong: true; enabled: root.named && root.kind.ready; onClicked: root.send() }
    ]
}
