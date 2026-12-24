import QtQuick

// The path as text. Enter goes there, Esc gives the crumbs back.
Rectangle {
    id: root
    required property Browser browser
    property bool open: false
    signal closed()

    function start() {
        open = true
        input.text = browser.locationText
        input.selectAll()
        input.forceActiveFocus()
    }
    function finish() {
        if (!open) return
        open = false
        closed()
    }

    visible: open
    height: Theme.control
    radius: Theme.radiusM
    color: Theme.raised
    border { width: Theme.hairline; color: Theme.line }

    TextInput {
        id: input
        anchors { fill: parent; leftMargin: Theme.gapS; rightMargin: Theme.gapS }
        verticalAlignment: TextInput.AlignVCenter
        clip: true
        selectByMouse: true
        color: Theme.text
        selectionColor: Theme.accent
        selectedTextColor: Theme.accentInk
        font { family: Theme.font; pixelSize: Theme.fontBody }
        Accessible.name: qsTr("Path")
        onAccepted: root.browser.openText(text)
        Keys.onEscapePressed: root.finish()
        onActiveFocusChanged: if (!activeFocus) root.finish()
    }
    Connections {
        target: root.browser
        function onTextAccepted() { root.finish() }
    }
}
