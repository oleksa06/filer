import QtQuick
import Filer.Preview

// A new cloud or server. Clouds sign in in the browser, and Filer never sees
// that password; the one of a server is asked for again every time.
Prompt {
    id: root
    readonly property var kinds: [
        { id: "onedrive", name: "OneDrive", cloud: true, ready: true, about: qsTr("Your browser opens to sign in, also with the account of a school or company. Those can forbid it.") },
        { id: "drive", name: "Google Drive", cloud: true, ready: true, about: qsTr("Your browser opens to sign in.") },
        { id: "dropbox", name: "Dropbox", cloud: true, ready: true, about: qsTr("Your browser opens to sign in.") },
        { id: "sftp", name: "SSH", called: "Server", cloud: false, ready: true, hint: "server.example:22", about: qsTr("Any computer you can reach with ssh. Without a password your SSH key is used.") },
        { id: "smb", name: "Windows, NAS", called: "NAS", cloud: false, ready: true, hint: "192.168.1.10", about: qsTr("Shared folders of Windows, a NAS or Samba. The password is not stored.") },
        { id: "webdav", name: "WebDAV", cloud: false, ready: true, hint: "https://cloud.example/remote.php/dav/files/me", about: qsTr("Nextcloud and others. The password is not stored.") }
    ]
    readonly property var kind: kinds[chips.chosen]
    readonly property bool complete: name.text.trim() !== "" && (kind.cloud || address.text.trim() !== "")
    property bool working: false
    property bool named: false  // by the user: not changed any more
    property alias problem: complaint.text
    signal cloudWanted(name: string, type: string)
    signal serverWanted(name: string, type: string, address: string, user: string, password: string)
    signal cancelled()  // while the browser was open
    signal closed()
    property var freeName: (wanted) => wanted

    onKindChanged: { if (!named) name.text = freeName(kind.called ?? kind.name); problem = "" }

    function ask() {
        working = false
        named = false
        problem = ""
        address.clear()
        user.clear()
        password.clear()
        name.text = freeName(kind.called ?? kind.name)
        opened = true
        chips.children[chips.chosen].forceActiveFocus()
    }
    function refuse(text) {
        if (!opened) return
        working = false
        problem = text
        name.focusInput()
    }
    function close() {
        if (!opened) return
        opened = false
        password.clear()
        closed()
    }
    function giveUp() {
        if (working) cancelled()
        close()
    }
    function send() {
        if (!opened || working || !complete) return
        working = true
        problem = ""
        if (kind.cloud) cloudWanted(name.text.trim(), kind.id)
        else serverWanted(name.text.trim(), kind.id, address.text.trim(), user.text.trim(), password.text)
        password.clear()
    }

    glyph: "cloud"
    title: qsTr("Connect to a cloud or server")
    cardWidth: Theme.promptWidth
    onDismissed: giveUp()

    ChipGrid {
        id: chips
        objectName: "connectKinds"
        columns: 3
        options: root.kinds
        enabled: !root.working
        onAccepted: if (root.kind.cloud) root.send(); else address.focusInput()
    }
    Field { id: address; objectName: "connectAddress"; visible: !root.kind.cloud; enabled: !root.working; hint: qsTr("Address, like %1").arg(root.kind.hint ?? ""); onAccepted: user.focusInput() }
    Field { id: user; objectName: "connectUser"; visible: !root.kind.cloud; enabled: !root.working; hint: qsTr("User name"); onAccepted: password.focusInput() }
    Field { id: password; objectName: "connectSecret"; visible: !root.kind.cloud; enabled: !root.working; secret: true; hint: qsTr("Password"); onAccepted: root.send() }
    Field { id: name; objectName: "connectName"; enabled: !root.working; hint: qsTr("Name in the sidebar"); input.onTextEdited: root.named = true; onAccepted: root.send() }
    Text {
        width: parent.width
        text: root.working && root.kind.cloud ? qsTr("Sign in in your browser and allow the access. This window waits for it.") : root.kind.about
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        color: root.working ? Theme.text : Theme.muted
        font { family: Theme.font; pixelSize: Theme.fontSmall }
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
        TextButton { text: qsTr("Cancel"); onClicked: root.giveUp() },
        TextButton { objectName: "connectGo"; text: root.working ? qsTr("Waiting…") : qsTr("Connect"); strong: true; enabled: root.complete && !root.working; onClicked: root.send() }
    ]
}
