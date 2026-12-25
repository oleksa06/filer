import QtQuick
import Filer.Preview

// Narrows the folder while one types. Stays as long as there is something in it;
// every tab has its own search.
Rectangle {
    id: root
    required property Browser browser
    property bool open: false
    signal closed()
    signal listWanted()

    function start() {
        open = true
        input.selectAll()
        input.forceActiveFocus()
    }
    function finish() {
        if (!open) return
        browser.filter = ""
        open = false
        closed()
    }
    // Another tab or folder, or a way back to a search.
    function follow() {
        if (input.text !== browser.filter) input.text = browser.filter
        if (browser.filter) open = true
        else if (!input.activeFocus) open = false
    }
    onBrowserChanged: { open = false; follow() }
    Connections {
        target: root.browser
        function onFilterChanged() { root.follow() }
        function onLocationChanged() { if (!root.browser.filter && root.open) { root.open = false; root.closed() } }
    }

    visible: open
    height: Theme.control
    radius: Theme.radiusM
    color: Theme.raised
    border { width: Theme.hairline; color: Theme.line }

    Icon {
        id: glyph
        x: Theme.gapS
        anchors.verticalCenter: parent.verticalCenter
        name: root.browser.model.searching ? "spinner" : "search"
        color: Theme.muted
        rotation: 0
        RotationAnimation on rotation {
            running: root.visible && root.browser.model.searching
            from: 0; to: 360
            duration: Theme.spin
            loops: Animation.Infinite
            onStopped: glyph.rotation = 0
        }
    }
    Text {
        anchors.fill: input
        visible: !input.text
        verticalAlignment: Text.AlignVCenter
        text: qsTr("Search in “%1”").arg(root.browser.title)
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: Theme.muted
        font: input.font
    }
    TextInput {
        id: input
        objectName: "searchInput"
        anchors { left: glyph.right; leftMargin: Theme.gapS; right: clear.left; top: parent.top; bottom: parent.bottom }
        verticalAlignment: TextInput.AlignVCenter
        clip: true
        selectByMouse: true
        color: Theme.text
        selectionColor: Theme.accent
        selectedTextColor: Theme.accentInk
        font { family: Theme.font; pixelSize: Theme.fontBody }
        Accessible.name: qsTr("Search")
        onTextEdited: root.browser.filter = text
        onAccepted: root.browser.openFound()
        Keys.onEscapePressed: root.finish()
        Keys.onDownPressed: root.listWanted()
        Keys.onTabPressed: root.listWanted()
        onActiveFocusChanged: if (!activeFocus && !text) root.finish()
    }
    IconButton {
        id: clear
        anchors { right: parent.right; verticalCenter: parent.verticalCenter }
        icon: "close"
        glyphSize: Theme.compactIcon
        label: qsTr("Close Search")
        onClicked: root.finish()
    }
}
