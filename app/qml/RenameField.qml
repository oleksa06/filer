import QtQuick
import Filer.Preview

// The name of a file, being typed over in its place. Enter or leaving it
// renames, Esc does not.
Rectangle {
    id: root
    required property Browser browser
    required property var pane
    readonly property var flick: pane ? pane.flick : null
    property var path: undefined
    property string before
    property bool open: false
    signal focusFreed()  // done, and the focus has nowhere to go

    function start(row) {
        const item = flick && row >= 0 ? flick.itemAtIndex(row) : null
        if (!item) return
        path = browser.rowPath(row)
        before = item.name
        input.text = before
        open = true
        place()
        const dot = item.isDir ? -1 : before.lastIndexOf(".")
        input.forceActiveFocus()
        // The part people want to change: without the extension.
        if (dot > 0) input.select(0, /\.tar\.[^.]+$/.test(before) ? before.lastIndexOf(".tar.") : dot)
        else input.selectAll()
    }
    // Rows move, the field goes with its file.
    function place() {
        if (!open) return
        const row = browser.rowNamed(path)
        if (row < 0) return finish(false)
        const item = flick.itemAtIndex(row)
        if (!item) return
        const at = item.nameItem.mapToItem(flick.contentItem, 0, 0)
        x = at.x - Theme.gapS
        y = at.y + (pane.centered ? 0 : item.nameItem.height / 2 - height / 2)
        width = item.nameItem.width + 2 * Theme.gapS
    }
    function finish(rename) {
        if (!open) return
        const focused = input.activeFocus
        const name = input.text
        open = false
        // Both keep the focus of their scope, or it comes back to the hidden field.
        input.focus = false
        if (flick) flick.focus = false
        if (rename && name !== "" && name !== before) Operations.rename(browser, path, name)
        if (focused) focusFreed()
    }

    parent: flick ? flick.contentItem : null
    z: 2
    visible: open
    height: Theme.compactRow
    radius: Theme.radiusS
    color: Theme.bg
    border { width: Theme.hairline; color: Theme.accent }
    onFlickChanged: finish(false)
    Keys.onPressed: (e) => { e.accepted = true }  // keys the field has no use for do not move the files

    TextInput {
        id: input
        objectName: "renameInput"
        anchors { fill: parent; leftMargin: Theme.gapS; rightMargin: Theme.gapS }
        verticalAlignment: TextInput.AlignVCenter
        horizontalAlignment: root.pane && root.pane.centered && contentWidth < width ? TextInput.AlignHCenter : TextInput.AlignLeft
        clip: true
        selectByMouse: true
        color: Theme.text
        selectionColor: Theme.accent
        selectedTextColor: Theme.accentInk
        font { family: Theme.font; pixelSize: Theme.fontBody }
        Accessible.name: qsTr("New name")
        onAccepted: root.finish(true)
        Keys.onEscapePressed: root.finish(false)
        onActiveFocusChanged: if (!activeFocus) root.finish(true)
    }
    Connections {
        target: root.browser.model
        function onRowsReplaced() { Qt.callLater(root.place) }
    }
    Connections {
        target: root.browser
        function onLocationChanged() { root.finish(false) }
    }
}
