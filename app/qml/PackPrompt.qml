import QtQuick
import Filer.Preview

// What to call an archive, of which kind it is, and whether it gets a password.
Prompt {
    id: root
    readonly property var kinds: Operations.packKinds
    property alias chosen: chips.chosen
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
    ChipGrid {
        id: chips
        options: root.kinds.map((k) => ({ id: k.end, name: k.name, ready: k.ready }))
        onAccepted: root.send()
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
