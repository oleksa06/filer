import QtQuick
import Filer.Preview

// The path as text. Enter goes there, Esc gives the crumbs back.
Rectangle {
    id: root
    required property Browser browser
    property bool open: false
    signal closed()

    // Selected as a whole, or with the cursor at the end.
    function start(selected) {
        open = true
        input.text = browser.locationText
        if (selected) input.selectAll()
        else {
            input.cursorPosition = input.length
            second.restart()
        }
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
        objectName: "pathInput"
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
    // The first click of a double click opened the field, the second lands here.
    MouseArea {
        anchors.fill: parent
        enabled: second.running
        cursorShape: Qt.IBeamCursor
        onPressed: { second.stop(); input.selectAll() }
    }
    Timer { id: second; interval: Application.styleHints.mouseDoubleClickInterval }
    Connections {
        target: root.browser
        function onTextAccepted() { root.finish() }
    }
}
