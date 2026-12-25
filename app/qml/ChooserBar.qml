pragma ComponentBehavior: Bound
import QtQuick
import Filer.Preview

// The bottom of the window while another program waits for a file: the name to
// save under, which files are shown, and the answer.
Rectangle {
    id: root
    required property Browser browser
    readonly property bool saving: Chooser.mode === Chooser.Save
    readonly property bool can: Chooser.ready(browser, name.text, browser ? browser.selectionSerial : 0)
    signal cancelled()
    function submit() { if (can) Chooser.submit(browser, name.text) }
    function focusName() {
        name.focusInput()
        // The part people want to change: without the extension.
        const dot = name.text.lastIndexOf(".")
        if (dot > 0) name.input.select(0, /\.tar\.[^.]+$/.test(name.text) ? name.text.lastIndexOf(".tar.") : dot)
        else name.input.selectAll()
    }

    height: Theme.toolbarHeight
    color: Theme.side
    Rectangle { width: parent.width; height: Theme.hairline; color: Theme.line }

    Connections {
        target: root.browser
        // Saving over a file begins with choosing it.
        function onCurrentRowChanged() {
            if (!root.saving || root.browser.currentRow < 0) return
            const over = Chooser.nameOf(root.browser, root.browser.currentRow)
            if (over) name.text = over
        }
    }

    Text {
        anchors { left: parent.left; right: tools.left; leftMargin: Theme.gapL; rightMargin: Theme.gapM; verticalCenter: parent.verticalCenter }
        visible: !root.saving
        text: Chooser.title
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: Theme.text
        font { family: Theme.font; pixelSize: Theme.fontBody; weight: Font.Medium }
    }
    Field {
        id: name
        objectName: "chooserName"
        anchors { left: parent.left; right: tools.left; leftMargin: Theme.gapM; rightMargin: Theme.gapM; verticalCenter: parent.verticalCenter }
        width: undefined
        visible: root.saving
        text: Chooser.name
        hint: qsTr("Name")
        onAccepted: root.submit()
        Keys.onEscapePressed: root.cancelled()
    }
    Row {
        id: tools
        anchors { right: parent.right; rightMargin: Theme.gapM; verticalCenter: parent.verticalCenter }
        spacing: Theme.gapS
        TextButton {
            id: kinds
            objectName: "chooserFilter"
            visible: Chooser.filters.length > 0
            width: Math.min(implicitWidth, Theme.menuWidth)
            tail: "down"
            text: visible ? Chooser.filters[Chooser.filter] || qsTr("Files") : ""
            onClicked: menu.popup(kinds, 0, -menu.implicitHeight - Theme.gapXs)
            PopupMenu {
                id: menu
                Instantiator {
                    model: Chooser.filters
                    delegate: MenuRow {
                        required property int index
                        required property string modelData
                        text: modelData || qsTr("Files")
                        glyph: index === Chooser.filter ? "check" : ""
                        onTriggered: Chooser.filter = index
                    }
                    onObjectAdded: (i, item) => menu.insertItem(i, item)
                    onObjectRemoved: (i, item) => menu.removeItem(item)
                }
            }
        }
        IconButton {
            objectName: "chooserFolder"
            visible: Chooser.mode !== Chooser.Open
            enabled: !root.browser.inTrash
            icon: "folderplus"
            label: qsTr("New Folder")
            onClicked: Operations.newFolder(root.browser)
        }
        TextButton { objectName: "chooserCancel"; text: qsTr("Cancel"); onClicked: root.cancelled() }
        TextButton { objectName: "chooserGo"; text: Chooser.accept; strong: true; enabled: root.can; onClicked: root.submit() }
    }
}
